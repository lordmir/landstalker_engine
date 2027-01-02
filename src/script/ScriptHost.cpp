#include "HostImpl.h"
#include "Storage.h"

// Lua's own state: the count hook's remaining instructions (L->hookcount) and a long string's size
// (sizelstring)
#include "lgc.h"
#include "lstate.h"
#include "lstring.h"

#include <algorithm>
#include <atomic>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace script
{
    namespace
    {
        std::atomic<uint64_t> constructed{0};
        std::atomic<uint64_t> alive{0};

        // The counting allocator: refuses to grow past the cap (limits.memory), which Lua turns into
        // a memory error ("not enough memory"), and charges the budget for the work of making what
        // grows (quietly: the allocator can't raise): a long string a call makes (when block is
        // null, old_size is the new object's type: a string longer than a short one's most) its
        // length, any other new block of 256 bytes or more (a table's hash part, which each rehash
        // makes anew and fills, a closure's, a userdata's) its size, and a block that grows to 256
        // bytes or more (a buffer's, a table's array part, a stack's) what it grew by, STRING_BYTES
        // an instruction. Small objects cost nothing more than the instruction that made them.
        void* Alloc(void* user, void* block, std::size_t old_size, std::size_t new_size)
        {
            auto* host = static_cast<ScriptHost::Impl*>(user);
            const std::size_t old = block ? old_size : 0;
            if (new_size == 0)
            {
                std::free(block);
                host->used -= old;
                return nullptr;
            }
            if (new_size > old && (new_size - old > host->cap || host->used > host->cap - (new_size - old)))
            {
                return nullptr;
            }
            void* grown = std::realloc(block, new_size);
            if (!grown)
            {
                return nullptr;
            }
            host->used = host->used - old + new_size;
            if (!block && old_size == LUA_TSTRING && new_size > sizelstring(LUAI_MAXSHORTLEN))
            {
                dds520_charge(nullptr, (new_size - sizelstring(0)) / STRING_BYTES);
            }
            else if (new_size > old && new_size >= 256)
            {
                dds520_charge(nullptr, (new_size - old) / STRING_BYTES);
            }
            return grown;
        }

        // Never reached: every entry into Lua is protected
        int Panic(lua_State* L)
        {
            const char* message = lua_tostring(L, -1);
            std::fprintf(stderr, "Lua panic: %s\n", message ? message : "(no message)");
            std::abort();
        }

        // Lua's own warnings (a __gc finalizer's error: "error in __gc"), pieces joined, to the log
        void Warning(void* user, const char* message, int to_continue)
        {
            auto* host = static_cast<ScriptHost::Impl*>(user);
            static thread_local std::string pending;
            if (pending.size() < MAX_MESSAGE)
            {
                pending += message;
            }
            if (!to_continue)
            {
                host->ScriptMessage("Lua warning: " + Capped(pending));
                pending.clear();
            }
        }

        [[noreturn]] void RaiseBudget(lua_State* L, lua_Debug* ar);

        void Hook(lua_State* L, lua_Debug* ar)
        {
            ScriptHost::Impl& host = HostOf(L);
            RaiseIfAborted(L);
            if (L != host.running)
            {
                // No known path: a thread the host didn't arm. Count it as the running one.
                if (!host.hook_thread_logged)
                {
                    host.hook_thread_logged = true;
                    host.LogOnce("Lua: the budget's hook ran on a thread the host hadn't armed");
                }
                host.running = L;
                dds520_running = L;
            }
            if (!host.limit)
            {
                lua_sethook(L, nullptr, 0, 0);
                return;
            }
            if (host.final_arm)
            {
                RaiseBudget(L, ar);
            }
            const uint64_t consumed = static_cast<uint64_t>(host.armed) + dds520_excess;
            dds520_excess = 0;
            if (consumed >= host.left)
            {
                host.left = 0;
                RaiseBudget(L, ar);
            }
            host.left -= consumed;
            host.Arm(L);
        }

        void RaiseBudget(lua_State* L, lua_Debug* ar)
        {
            ScriptHost::Impl& host = HostOf(L);
            std::string where;
            if (ar && lua_getinfo(L, "Sl", ar) && ar->currentline > 0)
            {
                where = std::string(ar->short_src) + " line " + std::to_string(ar->currentline) + ": ";
            }
            const std::string message = where + "ran past its " + std::to_string(host.shown_limit) +
                                        " instructions (lua.yaml " + host.limit_name + ")";
            host.left = 0; // all of it used, on whichever thread (a coroutine's Transfer hands back none)
            RaiseAbort(L, Abort::BUDGET, message);
        }

        // The traceback a fault's message ends with: at most 8 levels, Lua functions and C ones
        std::string Traceback(lua_State* L, int level)
        {
            std::string text;
            lua_Debug ar;
            for (int shown = 0; shown < 8 && lua_getstack(L, level, &ar); ++level)
            {
                if (!lua_getinfo(L, "Sln", &ar))
                {
                    break;
                }
                text += "\n\t" + std::string(ar.short_src);
                if (ar.currentline > 0)
                {
                    text += ":" + std::to_string(ar.currentline);
                }
                text += ar.name ? std::string(": in ") + (*ar.namewhat ? ar.namewhat : "function") + " '" + Shown(ar.name) + "'"
                       : *ar.what == 'm' ? std::string(": in the chunk")
                                         : std::string(": in a function");
                ++shown;
            }
            return text.empty() ? text : "stack traceback:" + text;
        }

        // A message ending "(global 'name')" for a global that isn't there: the closest global's name
        std::string GlobalHint(lua_State* L, const std::string& message)
        {
            const std::string marker = "(global '";
            const std::size_t at = message.rfind(marker);
            if (at == std::string::npos || message.size() < 2 || message.compare(message.size() - 2, 2, "')") != 0)
            {
                return {};
            }
            const std::string name = message.substr(at + marker.size(), message.size() - 2 - at - marker.size());
            std::vector<std::string> keys;
            const int top = lua_gettop(L);
            lua_pushglobaltable(L);
            lua_pushnil(L);
            for (int n = 0; n < 2000 && lua_next(L, -2); ++n)
            {
                if (lua_type(L, -2) == LUA_TSTRING)
                {
                    std::size_t length = 0;
                    const char* key = lua_tolstring(L, -2, &length);
                    if (length <= MAX_NAME)
                    {
                        keys.emplace_back(key, length);
                    }
                }
                lua_pop(L, 1);
            }
            lua_settop(L, top);
            std::vector<std::string_view> views(keys.begin(), keys.end());
            const std::string suggestion = Suggest(name, views);
            return suggestion.empty() ? std::string() : " (did you mean '" + suggestion + "'?)";
        }

        // The outermost call's error handler (inside the armed, protected call): the error object as
        // a message without addresses, its position as "where line N", a hint for a misspelt global,
        // a string the host reads; the traceback kept by the host (fault_traceback). It stays a
        // string because Lua also runs it for a runtime error inside load's parser (a C stack
        // overflow), whose message load then returns to the script.
        int MessageHandler(lua_State* L)
        {
            ScriptHost::Impl& host = HostOf(L);
            if (host.abort != Abort::NONE)
            {
                lua_pushlstring(L, host.abort_message.data(), host.abort_message.size());
                return 1;
            }
            std::size_t length = 0;
            const char* text = lua_type(L, 1) == LUA_TSTRING ? lua_tolstring(L, 1, &length) : ToString(L, 1);
            if (lua_type(L, 1) != LUA_TSTRING)
            {
                length = std::strlen(text);
            }
            std::string message(text, std::min(length, MAX_MESSAGE));
            message = ReadablePosition(Capped(message + GlobalHint(L, message), MAX_MESSAGE));
            host.fault_traceback = Capped(Traceback(L, 1), MAX_MESSAGE);
            lua_pushlstring(L, message.data(), message.size());
            return 1;
        }

        // The message and traceback of a protected call with MessageHandler (its string at the top,
        // or Lua's: "error in error handling", a memory error)
        void ReadFault(lua_State* L, int status, const ScriptHost::Impl& host, std::string& message, std::string& traceback)
        {
            if (host.abort != Abort::NONE)
            {
                message = host.abort_message;
            }
            else if (status == LUA_ERRMEM)
            {
                message = MemoryMessage(host);
            }
            else if (lua_type(L, -1) == LUA_TSTRING)
            {
                std::size_t length = 0;
                const char* text = lua_tolstring(L, -1, &length);
                message = Capped(std::string_view(text, length));
                if (status == LUA_ERRRUN)
                {
                    traceback = host.fault_traceback; // the handler's (an abort or LUA_ERRERR has none)
                }
            }
            if (message.empty())
            {
                message = "(an error without a message)";
            }
        }

        std::string FileName(std::string_view where)
        {
            const std::size_t slash = where.find_last_of('/');
            return std::string(slash == std::string_view::npos ? where : where.substr(slash + 1));
        }

        // Setup's part, protected: the libraries, the API and the host's registry entries
        int Setup(lua_State* L)
        {
            ScriptHost::Impl& host = HostOf(L);
            lua_newtable(L);
            host.handles_ref = luaL_ref(L, LUA_REGISTRYINDEX);
            lua_newtable(L);
            host.hooks_ref = luaL_ref(L, LUA_REGISTRYINDEX);
            OpenSandbox(L);
            OpenCoroutines(L);
            OpenPackage(L);
            OpenArchive(L);
            OpenDataFormats(L);
            OpenApi(L);
            OpenAi(L);
            OpenBodies(L);
            OpenStockEnv(L);
            if (host.options.random_seed)
            {
                lua_getglobal(L, "math");
                lua_getfield(L, -1, "randomseed");
                lua_pushinteger(L, *host.options.random_seed);
                lua_call(L, 1, 0);
                lua_pop(L, 1);
            }
            return 0;
        }

        int RunListed(lua_State* L)
        {
            const auto* module = static_cast<const ScriptLibrary::Module*>(lua_touserdata(L, 1));
            lua_pushboolean(L, LoadListedModule(L, *module));
            return 1;
        }

        struct ConditionArgs
        {
            std::string where, chunk, source;
            std::vector<Problem> problems;
            int ref = LUA_NOREF;
        };

        // A condition's or a lua: room action's body compiled (args->source: the function's whole
        // text), protected and armed
        int CompileCondition(lua_State* L)
        {
            auto* args = static_cast<ConditionArgs*>(lua_touserdata(L, 1));
            const std::string& source = args->source;
            Charge(L, ParseCost(source.size()));
            if (luaL_loadbufferx(L, source.data(), source.size(), args->chunk.c_str(), "t") != LUA_OK)
            {
                args->problems.push_back(ToProblem(lua_tostring(L, -1), args->where));
                return 0;
            }
            args->ref = luaL_ref(L, LUA_REGISTRYINDEX);
            return 0;
        }

        struct CallArgs
        {
            // (API 12) A body's segment: its coroutine resumed (with answer, a DIALOGUE's or ASK's)
            ScriptHost::Impl::Body* body = nullptr;
            std::optional<bool> answer;
            int ref = LUA_NOREF; // the function's reference, or (index set) its list's
            lua_Integer index = 0;
            int self = 0;
            std::string chunk;
            bool condition = true;
            std::span<const int64_t> args;
            bool with_self = false; // (not a condition) self's handle first: an enemy AI routine's call
            // An enemy AI's tick, on its own thread: ref started there, or (resumed) gone on with
            ScriptHost::Impl::AiTick* ai_tick = nullptr;
            bool resumed = false;
            // The limit a budget stop names, if the call runs on what is left of it
            std::optional<uint64_t> shown_limit;
        };

        std::string GlobalHint(lua_State* L, const std::string& message);
        std::string Traceback(lua_State* L, int level);

        // What an error in co's run gives CallFunction's caller: nil and its message (where it raised),
        // its traceback the host's
        int CoroutineFault(lua_State* L, lua_State* co)
        {
            std::size_t length = 0;
            const char* text = lua_type(co, -1) == LUA_TSTRING ? lua_tolstring(co, -1, &length) : ToString(co, -1);
            if (lua_type(co, -1) != LUA_TSTRING)
            {
                length = std::strlen(text);
            }
            std::string message(text, std::min(length, MAX_MESSAGE));
            message = ReadablePosition(Capped(message + GlobalHint(L, message), MAX_MESSAGE));
            HostOf(L).fault_traceback = Capped(Traceback(co, 0), MAX_MESSAGE);
            lua_pushnil(L);
            lua_pushlstring(L, message.data(), message.size());
            return 2;
        }

        // An enemy AI's tick's part in Lua (protected, armed): its function called on the tick's own
        // thread, or that thread resumed, up to its end or the yield of an e:on_tick() that is held
        // (AiApi.cpp, the only one there: coroutine.yield raises on it)
        int AiTickFunction(lua_State* L, const CallArgs& args)
        {
            ScriptHost::Impl::AiTick& tick = *args.ai_tick;
            lua_State* co = tick.thread;
            int narg = 0;
            if (!args.resumed)
            {
                lua_rawgeti(L, LUA_REGISTRYINDEX, args.ref);
                PushBody(L, args.self);
                lua_xmove(L, co, 2);
                narg = 1;
            }
            tick.held = false;
            int status = LUA_OK;
            int nres = 0;
            ResumeThread(L, co, narg, &status, &nres);
            if (status == LUA_YIELD || status == LUA_OK)
            {
                lua_pop(co, nres);
                lua_pushboolean(L, 1);
                return 1;
            }
            const int results = CoroutineFault(L, co);
            CloseThread(L, co);
            return results;
        }

        // (API 12) A body's segment's part in Lua (protected, armed): its coroutine resumed (the
        // budget carried into it, an abort raised again here) up to its next yield or its end: true;
        // an error in it: nil and its message (where it raised), its traceback the host's
        int ResumeBodyFunction(lua_State* L, const CallArgs& args)
        {
            ScriptHost::Impl& host = HostOf(L);
            ScriptHost::Impl::Body& body = *args.body;
            lua_State* co = body.thread;
            int narg = 0;
            if (!body.started)
            {
                // Its function is on the thread's stack (StartBody); an item pass gets the item
                body.started = true;
                if (body.info.kind == ScriptHost::BodyKind::ITEM)
                {
                    lua_pushinteger(co, body.info.id);
                    narg = 1;
                }
            }
            else if (args.answer)
            {
                lua_pushboolean(co, *args.answer);
                narg = 1;
            }
            int status = LUA_OK;
            int nres = 0;
            ResumeThread(L, co, narg, &status, &nres);
            if (status == LUA_YIELD || status == LUA_OK)
            {
                lua_pop(co, nres);
                if (status == LUA_OK)
                {
                    host.body_call->request = ScriptHost::BodyCall::Request{};
                }
                lua_pushboolean(L, 1);
                return 1;
            }
            return CoroutineFault(L, co);
        }

        // A call's part in Lua (protected, armed): fn(self) (a condition) or fn(args...) (a hook);
        // a condition's result turned into what the host reads (here, where a __tostring of it is
        // script code under the budget): true or false, or nil and a message
        int CallFunction(lua_State* L)
        {
            ScriptHost::Impl& host = HostOf(L);
            const auto* args = static_cast<const CallArgs*>(lua_touserdata(L, 1));
            if (host.options.gc_stress)
            {
                lua_gc(L, LUA_GCCOLLECT);
            }
            if (args->body)
            {
                return ResumeBodyFunction(L, *args);
            }
            if (args->ai_tick)
            {
                return AiTickFunction(L, *args);
            }
            lua_rawgeti(L, LUA_REGISTRYINDEX, args->ref);
            if (args->index > 0)
            {
                lua_rawgeti(L, -1, args->index);
                lua_remove(L, -2);
            }
            if (!args->condition)
            {
                if (args->with_self)
                {
                    PushBody(L, args->self);
                }
                for (const int64_t value : args->args)
                {
                    lua_pushinteger(L, value);
                }
                lua_call(L, static_cast<int>(args->args.size()) + (args->with_self ? 1 : 0), 0);
                lua_pushboolean(L, 1);
                return 1;
            }
            PushBody(L, args->self);
            lua_call(L, 1, 1);
            if (lua_isboolean(L, -1))
            {
                return 1;
            }
            const bool nil = lua_isnil(L, -1);
            std::size_t length = 0;
            const char* value = ToString(L, -1);
            length = std::strlen(value);
            const std::string message = args->chunk + ": returned " + Capped(std::string_view(value, length), 1024) +
                                        ": a condition returns true or false" + (nil ? " (did it end without 'return'?)" : "");
            lua_pushnil(L);
            lua_pushlstring(L, message.data(), message.size());
            return 2;
        }

        [[noreturn]] void Fail(std::string where, std::string message)
        {
            throw ScriptError({Problem{std::move(where), 0, std::move(message)}});
        }

        std::string LimitName(const char* base, const std::string& key)
        {
            return std::string(base) + (key.empty() ? "" : "." + key);
        }

        // One of the host's own steps outside a call that may make Lua objects (a hook's name, the
        // list of its functions), in a protected call: at the memory cap Lua raises a memory error,
        // which unprotected would be Lua's panic. step: a function object, (lua_State*) -> void,
        // that makes no C++ allocation (its exception would cross Lua). false if it raised.
        template <typename Step> bool Protected(lua_State* L, Step& step)
        {
            lua_pushcfunction(L, [](lua_State* T) {
                (*static_cast<Step*>(lua_touserdata(T, 1)))(T);
                return 0;
            });
            lua_pushlightuserdata(L, &step);
            if (lua_pcall(L, 1, 0, 0) != LUA_OK)
            {
                lua_pop(L, 1);
                return false;
            }
            return true;
        }

        // Pushes hooks[hook] (any value: nil if none)
        void PushHookList(lua_State* L, int hooks_ref, std::string_view hook)
        {
            lua_rawgeti(L, LUA_REGISTRYINDEX, hooks_ref);
            lua_pushlstring(L, hook.data(), hook.size());
            lua_rawget(L, -2);
            lua_remove(L, -2);
        }
    }

    // ----- The budget and the memory cap -----

    uint64_t ScriptHost::Impl::Left() const
    {
        if (!limit)
        {
            return UINT64_MAX;
        }
        if (!running || !(running->hookmask & LUA_MASKCOUNT))
        {
            return left;
        }
        const int64_t consumed = static_cast<int64_t>(armed) - running->hookcount + static_cast<int64_t>(dds520_excess);
        return consumed <= 0 ? left : static_cast<uint64_t>(consumed) >= left ? 0 : left - static_cast<uint64_t>(consumed);
    }

    void ScriptHost::Impl::Arm(lua_State* thread)
    {
        dds520_excess = 0;
        if (abort != Abort::NONE)
        {
            armed = 1;
            final_arm = true;
            lua_sethook(thread, Hook, LUA_MASKCOUNT, 1);
            return;
        }
        if (!limit)
        {
            lua_sethook(thread, nullptr, 0, 0);
            return;
        }
        if (left + 1 <= MAX_ARM)
        {
            armed = static_cast<int>(left + 1);
            final_arm = true;
        }
        else
        {
            armed = static_cast<int>(MAX_ARM);
            final_arm = false;
        }
        lua_sethook(thread, Hook, LUA_MASKCOUNT, armed);
    }

    Armed::Armed(ScriptHost::Impl& host_in, lua_State* thread, Limit limit, std::string limit_name,
                 std::optional<uint64_t> shown)
        : host(host_in)
    {
        saved_limit = host.limit;
        saved_shown = host.shown_limit;
        saved_name = std::move(host.limit_name);
        saved_left = host.depth > 0 ? host.Left() : 0;
        saved_running = host.running;
        saved_dds520 = dds520_running;
        if (host.depth == 0 && !host.script_stopped)
        {
            G(host.L)->gcstp &= static_cast<lu_byte>(~GCSTPUSR); // as LUA_GCRESTART, the collector's pace kept
        }
        ++host.depth;
        host.limit = limit;
        host.limit_name = std::move(limit_name);
        host.shown_limit = shown.value_or(limit.value_or(0));
        host.left = limit.value_or(0);
        host.running = thread;
        dds520_running = thread;
        host.Arm(thread);
    }

    uint64_t Armed::Used() const
    {
        if (!host.limit)
        {
            return 0;
        }
        const uint64_t left = host.Left();
        return *host.limit - std::min(left, *host.limit);
    }

    Armed::~Armed()
    {
        lua_State* thread = host.running;
        --host.depth;
        host.limit = saved_limit;
        host.shown_limit = saved_shown;
        host.limit_name = std::move(saved_name);
        host.left = saved_left;
        host.running = saved_running;
        dds520_running = saved_dds520;
        if (thread)
        {
            lua_sethook(thread, nullptr, 0, 0);
        }
        if (host.depth > 0 && host.running)
        {
            host.Arm(host.running);
            return;
        }
        host.running = nullptr;
        lua_sethook(host.L, nullptr, 0, 0);
        dds520_excess = 0;
        // Outside script calls nothing may run a finalizer: the collector waits for the next call
        G(host.L)->gcstp |= GCSTPUSR;
    }

    void Charge(lua_State* L, uint64_t cost)
    {
        if (cost == 0 || !(lua_gethookmask(L) & LUA_MASKCOUNT))
        {
            return;
        }
        ScriptHost::Impl& host = HostOf(L);
        RaiseIfAborted(L);
        if (cost < static_cast<uint64_t>(L->hookcount))
        {
            L->hookcount -= static_cast<int>(cost);
            return;
        }
        if (!host.limit)
        {
            return;
        }
        const uint64_t left = host.Left();
        if (cost > left)
        {
            // Past the budget: stopped as the hook stops it, at the line of the Lua function that called
            host.left = 0;
            lua_Debug ar;
            RaiseBudget(L, lua_getstack(L, 1, &ar) ? &ar : nullptr);
        }
        host.left = left - cost;
        host.Arm(L);
    }

    void RaiseAbort(lua_State* L, Abort kind, const std::string& message)
    {
        ScriptHost::Impl& host = HostOf(L);
        if (host.abort == Abort::NONE)
        {
            host.abort = kind;
            host.abort_message = message;
        }
        // What the call used so far kept (Used), then every further instruction raises again,
        // whatever catch point a script tried, budget or not
        if (host.limit && host.running)
        {
            host.left = host.Left();
        }
        dds520_excess = 0;
        host.armed = 1;
        host.final_arm = true;
        lua_sethook(L, Hook, LUA_MASKCOUNT, 1);
        if (host.running && host.running != L)
        {
            lua_sethook(host.running, Hook, LUA_MASKCOUNT, 1);
        }
        // No message handler runs for an abort: Lua calls it before unwinding, and when the count
        // hook raised (inside luaD_hook) hooks are off, so a script's xpcall handler (or one a load
        // reader's error reaches) would run unbounded. The protected call that catches the error
        // puts its caller's handler back. The host's own handler gives the abort's message anyway.
        L->errfunc = 0;
        lua_pushlstring(L, host.abort_message.data(), host.abort_message.size());
        lua_error(L);
        std::abort(); // lua_error doesn't return
    }

    void RaiseIfAborted(lua_State* L)
    {
        ScriptHost::Impl& host = HostOf(L);
        if (host.abort != Abort::NONE)
        {
            RaiseAbort(L, host.abort, host.abort_message);
        }
    }

    std::string MemoryMessage(const ScriptHost::Impl& host)
    {
        const Limit memory = host.library->limits.memory;
        return "ran out of the scripts' memory (lua.yaml limits.memory, " +
               (memory ? std::to_string(*memory) + " bytes" : std::string("unlimited: the machine's")) + ")";
    }

    HostBytes::HostBytes(lua_State* L, std::size_t bytes_in)
        : host(HostOf(L)), bytes(bytes_in)
    {
        if (bytes > host.cap || host.used > host.cap - bytes)
        {
            // As Lua's own emergency collection: the garbage may be what holds the room
            Charge(L, host.used / 64);
            lua_gc(L, LUA_GCCOLLECT);
            if (bytes > host.cap || host.used > host.cap - bytes)
            {
                bytes = 0;
                RaiseAbort(L, Abort::MEMORY, MemoryMessage(host));
            }
        }
        host.used += bytes;
    }

    HostBytes::~HostBytes()
    {
        host.used -= bytes;
    }

    bool ReserveForever(ScriptHost::Impl& host, std::size_t bytes)
    {
        if (bytes > host.cap || host.used > host.cap - bytes)
        {
            return false;
        }
        host.used += bytes;
        return true;
    }

    std::string Capped(std::string_view text, std::size_t limit)
    {
        if (text.size() <= limit)
        {
            return std::string(text);
        }
        return std::string(text.substr(0, limit)) + "... (" + std::to_string(text.size() - limit) + " more bytes)";
    }

    // ----- Messages -----

    void ScriptHost::Impl::LogOnce(const std::string& message)
    {
        if (!log || logged.size() > MAX_LOGGED)
        {
            return;
        }
        // FNV-1a: the set keeps 8 bytes a message, not the message
        uint64_t hash = 0xCBF29CE484222325ull;
        for (const char c : message)
        {
            hash = (hash ^ static_cast<uint8_t>(c)) * 0x100000001B3ull;
        }
        if (logged.count(hash))
        {
            return;
        }
        if (!ReserveForever(*this, LOGGED_BYTES))
        {
            log(Capped(message));
            return;
        }
        logged.insert(hash);
        if (logged.size() > MAX_LOGGED)
        {
            log("Lua: the scripts have logged " + std::to_string(MAX_LOGGED) +
                " different faults: this session logs no more of them");
            return;
        }
        log(Capped(message));
    }

    void ScriptHost::Impl::ScriptMessage(const std::string& message)
    {
        const ScriptLibrary::Limits& limits = library->limits;
        if (limits.log_messages && call_messages >= *limits.log_messages)
        {
            ++call_dropped;
            return;
        }
        ++call_messages;
        if (limits.log_per_second && window_messages >= *limits.log_per_second)
        {
            ++window_dropped;
            return;
        }
        ++window_messages;
        if (log)
        {
            log(message);
        }
    }

    void ScriptHost::Impl::EndCallMessages()
    {
        if (call_dropped && log)
        {
            log("Lua: " + std::to_string(call_dropped) + " more messages of the call dropped (lua.yaml limits.log.messages)");
        }
        call_messages = 0;
        call_dropped = 0;
    }

    void ScriptHost::Impl::FrameOverrun()
    {
        frame_overrun = true;
        if (overrun_logged || !log)
        {
            return;
        }
        overrun_logged = true;
        log("Lua: a frame's Lua calls ran past their " + std::to_string(library->limits.dispatch.value_or(0)) +
            " instructions together (lua.yaml limits.dispatch): for the rest of such a frame, its Lua conditions count as "
            "not met and its hook functions aren't called (logged again once a second of frames keeps within it)");
    }

    void ScriptHost::BeginFrame()
    {
        // The frame's total starts afresh; an overrun ends once FRAMES_QUIET frames in a row keep
        // within it
        impl->frames_quiet = impl->frame_overrun ? 0 : impl->frames_quiet + 1;
        if (impl->frames_quiet >= FRAMES_QUIET)
        {
            impl->overrun_logged = false;
        }
        impl->frame_overrun = false;
        impl->frame_spent = 0;
        if (++impl->frames % 60 != 0)
        {
            return;
        }
        if (impl->window_dropped && impl->log)
        {
            impl->log("Lua: " + std::to_string(impl->window_dropped) +
                      " messages dropped (lua.yaml limits.log.per_second)");
        }
        impl->window_messages = 0;
        impl->window_dropped = 0;
    }

    ScriptHost::Impl& HostOf(lua_State* L)
    {
        return **static_cast<ScriptHost::Impl**>(lua_getextraspace(L));
    }

    std::string ReadablePosition(const std::string& message)
    {
        // The first "name:12: " on the first line
        const std::size_t line_end = message.find('\n');
        for (std::size_t colon = message.find(':'); colon != std::string::npos && colon < line_end;
             colon = message.find(':', colon + 1))
        {
            std::size_t digits = colon + 1;
            while (digits < message.size() && message[digits] >= '0' && message[digits] <= '9')
            {
                ++digits;
            }
            if (colon > 0 && digits > colon + 1 && digits + 1 < message.size() && message[digits] == ':' &&
                message[digits + 1] == ' ')
            {
                return message.substr(0, colon) + " line " + message.substr(colon + 1, digits - colon - 1) +
                       message.substr(digits);
            }
        }
        return message;
    }

    Problem ToProblem(const std::string& message, const std::string& where)
    {
        Problem problem{where, 0, message};
        const std::size_t line_end = message.find('\n');
        for (std::size_t colon = message.find(':'); colon != std::string::npos && colon < line_end;
             colon = message.find(':', colon + 1))
        {
            std::size_t digits = colon + 1;
            while (digits < message.size() && message[digits] >= '0' && message[digits] <= '9')
            {
                ++digits;
            }
            if (colon > 0 && digits > colon + 1 && digits + 1 < message.size() && message[digits] == ':' &&
                message[digits + 1] == ' ')
            {
                problem.line = std::atoi(message.substr(colon + 1, digits - colon - 1).c_str());
                problem.message = message.substr(digits + 2);
                break;
            }
        }
        return problem;
    }

    std::string ConditionSource(std::string_view text)
    {
        return "local self = ... " + std::string(text);
    }

    std::string RoomActionSource(std::string_view text)
    {
        return "local room, original_room = ... " + std::string(text);
    }

    std::string ConditionChunk(std::string_view where)
    {
        return "=" + FileName(where) + " (Lua)";
    }

    // An item pass's source: its body with the item.* table as a local (one line before it: its
    // line numbers are the text's)
    constexpr std::string_view ITEM_PASS_PREFIX = "local item = item; ";
    std::string ItemPassSource(std::string_view text)
    {
        return std::string(ITEM_PASS_PREFIX) + std::string(text);
    }
    // (API 12) A cutscene body's source: its text, with the cutscene table as a local (one line: its
    // line numbers are the text's)
    constexpr std::string_view BODY_PREFIX = "local cutscene = cutscene; ";
    std::string BodySource(std::string_view text)
    {
        return std::string(BODY_PREFIX) + std::string(text);
    }

    std::string RoomActionChunkName(std::string_view name)
    {
        // A "=" chunk name is shown up to LUA_IDSIZE - 1 bytes
        constexpr std::string_view LUA = " (Lua)", CUT = "...";
        constexpr std::size_t ROOM = LUA_IDSIZE - 1 - LUA.size();
        std::string shown(name);
        if (shown.size() > ROOM)
        {
            shown = shown.substr(0, ROOM - CUT.size()) + std::string(CUT);
        }
        return shown + std::string(LUA);
    }

    // ----- The host -----

    ScriptHost::ScriptHost(std::shared_ptr<const ScriptLibrary> library, Log log, ScriptResources resources, Options options)
        : impl(std::make_unique<Impl>())
    {
        if (!library)
        {
            Fail("lua/lua.yaml", "no scripts");
        }
        if (library->api < 1 || library->api > API_LEVEL)
        {
            Fail("lua/lua.yaml", "api " + std::to_string(library->api) + ": this engine has API levels 1 to " +
                                     std::to_string(API_LEVEL));
        }
        impl->library = std::move(library);
        impl->log = std::move(log);
        impl->resources = std::move(resources);
        impl->options = options;
        const Limit memory = impl->library->limits.memory;
        impl->cap = memory ? static_cast<std::size_t>(std::min<uint64_t>(*memory, SIZE_MAX)) : SIZE_MAX;
        lua_State* L = lua_newstate(Alloc, impl.get());
        if (!L)
        {
            Fail("lua/lua.yaml", "the scripts' VM couldn't start within limits.memory (" +
                                     std::to_string(memory.value_or(0)) + " bytes)");
        }
        impl->L = L;
        ++constructed;
        ++alive;
        // Nothing collects outside the host's armed scopes (finalizers are script code)
        G(L)->gcstp |= GCSTPUSR;
        *static_cast<Impl**>(lua_getextraspace(L)) = impl.get();
        dds520_charge_raising = [](lua_State* T, size_t cost) { Charge(T, cost); };
        dds520_stopped = [](lua_State* T) { return HostOf(T).abort != Abort::NONE ? 1 : 0; };
        lua_atpanic(L, Panic);
        lua_setwarnf(L, Warning, impl.get());
        // The mod's storage area, if it names one
        if (!impl->library->id.empty() && impl->resources.open_storage)
        {
            try
            {
                impl->storage = impl->resources.open_storage(impl->library->id, impl->library->limits.storage_bytes,
                                                             impl->library->limits.storage_files);
            }
            catch (const std::exception& e)
            {
                impl->LogOnce(std::string("Lua: the storage area of ") + impl->library->id + " can't be opened: " + e.what());
            }
        }
        {
            Armed armed(*impl, L, impl->library->limits.load, "limits.load");
            lua_pushcfunction(L, Setup);
            const int status = lua_pcall(L, 0, 0, 0);
            if (status != LUA_OK)
            {
                const std::string message = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "(no message)";
                lua_settop(L, 0);
                Fail("lua/lua.yaml", status == LUA_ERRMEM ? "the scripts' VM couldn't start within limits.memory (" +
                                                                std::to_string(memory.value_or(0)) + " bytes)"
                                                          : "the scripts' VM couldn't start: " + message);
            }
        }
        // (API 10) The enemy AI's bodies (entities/enemy_ai/), before the mods' modules (which may
        // wrap them: ai.stock, ai.common), ai_common first, each top level run with its values (P)
        // and no world: a stock body on the engine's budget (STOCK_AI_LOAD), an edited one under
        // limits.load, liblandstalker's canonical text loaded too for ai.stock. One that fails is
        // logged: the entities whose AI it is stand.
        if (!impl->library->ai_error.empty())
        {
            impl->LogOnce("Lua: " + impl->library->ai_error + ": the entities whose enemy AI it is stand");
        }
        bool common_edited = false;
        for (const ScriptLibrary::AiBody& body : impl->library->ai_bodies)
        {
            common_edited = common_edited || (body.name == "ai_common" && !body.stock);
        }
        const auto load_body = [&](const ScriptLibrary::AiBody& body, bool canonical, bool stock) {
            impl->abort = Abort::NONE;
            impl->abort_message.clear();
            impl->fault_traceback.clear();
            impl->ai_loading = body.name;
            impl->ai_loading_canonical = canonical;
            impl->ai_loading_stock = stock;
            impl->loading = canonical ? "liblandstalker's " + body.name + ".lua" : body.path;
            {
                Armed armed(*impl, L, stock ? Limit{STOCK_AI_LOAD} : impl->library->limits.load,
                            stock ? "the stock enemy AI's load budget" : "limits.load");
                lua_pushcfunction(L, MessageHandler);
                lua_pushcfunction(L, RunAiBody);
                lua_pushlightuserdata(L, const_cast<ScriptLibrary::AiBody*>(&body));
                lua_pushboolean(L, canonical ? 1 : 0);
                const int status = lua_pcall(L, 2, 0, 1);
                if (status != LUA_OK)
                {
                    std::string message;
                    std::string traceback;
                    ReadFault(L, status, *impl, message, traceback);
                    impl->LogOnce("Lua: " + impl->loading + " didn't load: " + message + " (the entities whose enemy AI " +
                                  body.name + " is stand)");
                }
                lua_settop(L, 0);
            }
            impl->EndCallMessages();
            impl->ai_loading.clear();
            impl->ai_loading_canonical = false;
            impl->ai_loading_stock = false;
            impl->loading.clear();
        };
        for (const ScriptLibrary::AiBody& body : impl->library->ai_bodies)
        {
            if (!body.stock)
            {
                load_body(body, true, true);
                impl->LogOnce("Lua: " + body.path + " isn't liblandstalker's canonical body: it runs as mod Lua (limits.ai), " +
                              "and writing the archive back to a ROM or the disassembly refuses it");
            }
            load_body(body, false, body.stock && !common_edited);
        }
        impl->abort = Abort::NONE;
        impl->abort_message.clear();
        // The listed modules' top levels, in the library's order (require runs one sooner), each
        // under limits.load with no world. One that fails is marked failed; the others load.
        for (const ScriptLibrary::Module& module : impl->library->modules)
        {
            impl->abort = Abort::NONE;
            impl->abort_message.clear();
            impl->fault_traceback.clear();
            impl->loading = module.path;
            Armed armed(*impl, L, impl->library->limits.load, "limits.load");
            lua_pushcfunction(L, MessageHandler);
            lua_pushcfunction(L, RunListed);
            lua_pushlightuserdata(L, const_cast<ScriptLibrary::Module*>(&module));
            const int status = lua_pcall(L, 1, 1, 1);
            if (status != LUA_OK)
            {
                std::string message;
                std::string traceback;
                ReadFault(L, status, *impl, message, traceback);
                if (!impl->failed.count(module.name))
                {
                    impl->failed.emplace(module.name, message);
                }
                impl->LogOnce("Lua: " + module.path + " didn't load: " + message);
            }
            lua_settop(L, 0);
            impl->EndCallMessages();
        }
        impl->abort = Abort::NONE;
        impl->abort_message.clear();
        impl->loading.clear();
    }

    ScriptHost::~ScriptHost() = default;

    ScriptHost::Impl::~Impl()
    {
        if (!L)
        {
            return;
        }
        // Pending finalizers run as the state closes: under a budget (hooks are on in them), and
        // with no world (an API call raises). Once it runs out the rest aren't called (Lua's
        // finalizer calls check DDS520_STOPPED), and the state closes.
        world = nullptr;
        abort = Abort::NONE;
        const Limit instructions = library->limits.instructions;
        const Limit load = library->limits.load;
        limit = !instructions || !load ? Limit{} : std::max(*instructions, *load);
        limit_name = "limits.instructions";
        shown_limit = limit.value_or(0);
        left = limit.value_or(0);
        running = L;
        lua_State* const before = dds520_running;
        dds520_running = L;
        depth = 1;
        Arm(L);
        lua_close(L);
        L = nullptr;
        dds520_running = before;
        dds520_excess = 0;
        --alive;
    }

    const ScriptLibrary& ScriptHost::GetLibrary() const
    {
        return *impl->library;
    }

    ScriptHost::FunctionRef ScriptHost::Condition(std::string_view where, std::string_view text, std::optional<uint8_t> id)
    {
        return Compile(where, text, id, std::nullopt);
    }

    ScriptHost::FunctionRef ScriptHost::ItemPass(std::string_view where, std::string_view text)
    {
        // Compiled as a room action's body is (its chunk named after where), its source declaring
        // the item.* table as a local
        return Compile(where, ItemPassSource(text), std::nullopt, RoomActionChunkName(std::string(where)));
    }

    ScriptHost::FunctionRef ScriptHost::CutsceneBody(std::string_view where, std::string_view text)
    {
        return Compile(where, BodySource(text), std::nullopt, RoomActionChunkName(FileName(where)));
    }

    ScriptHost::FunctionRef ScriptHost::RoomAction(std::string_view where, std::string_view text, std::string_view name)
    {
        return Compile(where, text, std::nullopt, RoomActionChunkName(name.empty() ? FileName(where) : std::string(name)));
    }

    ScriptHost::FunctionRef ScriptHost::Compile(std::string_view where, std::string_view text, std::optional<uint8_t> id,
                                                const std::optional<std::string>& room_action)
    {
        if (const auto found = impl->conditions.find(where); found != impl->conditions.end())
        {
            if (found->second.text != text || found->second.room_action != room_action.has_value())
            {
                Fail(std::string(where), "compiled before with another text");
            }
            return FunctionRef{found->second.ref};
        }
        lua_State* L = impl->L;
        ConditionArgs args;
        // (A room action's problems name it as its runtime messages do: "<name> (Lua) line 2: ...")
        args.where = room_action ? *room_action : std::string(where);
        args.chunk = room_action ? "=" + *room_action : ConditionChunk(where);
        args.source = room_action ? (text.substr(0, ITEM_PASS_PREFIX.size()) == ITEM_PASS_PREFIX ||
                                             text.substr(0, BODY_PREFIX.size()) == BODY_PREFIX
                                         ? std::string(text)
                                         : RoomActionSource(text))
                                  : ConditionSource(text);
        int status = LUA_OK;
        {
            impl->abort = Abort::NONE;
            Armed armed(*impl, L, impl->library->limits.load, "limits.load");
            lua_pushcfunction(L, CompileCondition);
            lua_pushlightuserdata(L, &args);
            status = lua_pcall(L, 1, 0, 0);
            if (status != LUA_OK)
            {
                args.problems.push_back(Problem{args.where, 0,
                                                impl->abort != Abort::NONE ? impl->abort_message
                                                : status == LUA_ERRMEM     ? MemoryMessage(*impl)
                                                : lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1)
                                                                                 : "(no message)"});
            }
            lua_settop(L, 0);
        }
        impl->abort = Abort::NONE;
        if (!args.problems.empty())
        {
            throw ScriptError(std::move(args.problems));
        }
        impl->conditions.emplace(std::string(where), Impl::Compiled{args.ref, std::string(text), id, room_action.has_value()});
        return FunctionRef{args.ref};
    }

    namespace
    {
        // One call (a condition's or a hook function's): armed with limit, protected, rolled back if
        // it fails. The stack is left as it was.
        ScriptHost::Outcome Call(ScriptHost::Impl& host, CallArgs& args, world::World& world, Limit limit,
                                 const std::string& limit_name, Abort* aborted = nullptr)
        {
            // (API 10) A call inside a call (an enemy AI routine's, through its kit's OnTick and the
            // behaviour command $2B, or a Lua condition its OnTick reaches) runs on the thread the
            // outer one runs on, with its own budget (Armed: the outer one's put back after), and
            // gives the outer call its world back after; the outer call's record holds it
            const bool nested = host.depth > 0 && host.running;
            lua_State* L = nested ? host.running : host.L;
            ScriptHost::Outcome outcome;
            const int base = lua_gettop(L);
            if (!lua_checkstack(L, 8))
            {
                outcome.kind = ScriptHost::Outcome::Kind::FAULT;
                outcome.message = "the scripts' VM has no room to call";
                return outcome;
            }
            world::World* const outer_world = host.world;
            world::World* target = &world;
            if (!nested)
            {
                host.record.clear();
                if (host.options.record)
                {
                    host.recording.emplace(world, host.record);
                    target = &*host.recording;
                }
            }
            host.world = target;
            host.abort = Abort::NONE;
            host.abort_message.clear();
            host.fault_traceback.clear();
            host.missing = 0;
            const std::size_t mark = target->Mark();
            const std::size_t started = host.started_cutscenes.size();
            int status = LUA_OK;
            {
                Armed armed(host, L, limit, limit_name, args.shown_limit);
                lua_pushcfunction(L, MessageHandler);
                lua_pushcfunction(L, CallFunction);
                lua_pushlightuserdata(L, &args);
                status = lua_pcall(L, 1, 2, base + 1);
                outcome.instructions = armed.Used();
                if (status == LUA_OK && host.abort == Abort::NONE)
                {
                    if (lua_isboolean(L, -2))
                    {
                        outcome.kind = lua_toboolean(L, -2) ? ScriptHost::Outcome::Kind::MET : ScriptHost::Outcome::Kind::NOT_MET;
                    }
                    else
                    {
                        outcome.kind = ScriptHost::Outcome::Kind::FAULT;
                        outcome.message = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "(no result)";
                    }
                }
                else
                {
                    // An abort a script's catch point swallowed (its call then returned) is still one
                    ReadFault(L, status == LUA_OK ? LUA_ERRRUN : status, host, outcome.message, outcome.traceback);
                    outcome.kind = host.abort == Abort::UNSUPPORTED ? ScriptHost::Outcome::Kind::UNSUPPORTED
                                                                    : ScriptHost::Outcome::Kind::FAULT;
                    outcome.missing = host.missing;
                }
                lua_settop(L, base);
                if (status == LUA_ERRMEM || host.abort == Abort::MEMORY)
                {
                    // A call stopped by the cap: its garbage goes now. Lua's emergency collection ran
                    // while the call still held it, and paced the next cycle by that heap, so it
                    // would stay until the cap is met again. No finalizer runs (stopped: the next
                    // call's collection runs them).
                    host.abort = Abort::MEMORY;
                    lua_gc(L, LUA_GCCOLLECT);
                }
            }
            host.world = outer_world;
            if (aborted)
            {
                *aborted = host.abort;
            }
            host.abort = Abort::NONE;
            host.abort_message.clear();
            if (outcome.kind == ScriptHost::Outcome::Kind::FAULT || outcome.kind == ScriptHost::Outcome::Kind::UNSUPPORTED)
            {
                target->RollBack(mark);
                host.started_cutscenes.resize(std::min(host.started_cutscenes.size(), started));
                if (outcome.traceback.empty() && (args.body || args.ai_tick))
                {
                    outcome.traceback = host.fault_traceback; // (a body's, an AI's tick's: its coroutine's)
                }
            }
            if (!nested)
            {
                host.EndCallMessages();
                host.recording.reset();
            }
            return outcome;
        }
    }

    namespace
    {
        // What one of the frame's calls (a Lua condition, a hook's function) may run: its own
        // limit, or what is left of the frame's total (limits.dispatch) if that is less (by_total)
        struct FrameShare
        {
            Limit limit;
            std::string name;
            bool by_total = false;
        };
        // False once the frame's total is spent: the call isn't made (the overrun is logged)
        bool ShareOfFrame(ScriptHost::Impl& host, Limit own, const std::string& own_name, FrameShare& share)
        {
            share = FrameShare{own, own_name, false};
            const Limit total = host.library->limits.dispatch;
            if (!total)
            {
                return true;
            }
            const uint64_t left = *total - std::min(host.frame_spent, *total);
            if (left == 0)
            {
                host.FrameOverrun();
                return false;
            }
            if (!own || *own > left)
            {
                share.limit = left;
                share.name = "limits.dispatch";
                share.by_total = true;
            }
            return true;
        }
        // A call made on share has ended: its instructions counted to the frame's total. Whether
        // the total stopped it (its budget, run on what was left of the total, ran out), not its
        // own limit or an error
        bool StoppedByFrame(ScriptHost::Impl& host, const FrameShare& share, const ScriptHost::Outcome& outcome, Abort aborted)
        {
            host.frame_spent += outcome.instructions;
            const bool stopped = share.by_total && aborted == Abort::BUDGET && outcome.instructions >= share.limit.value_or(0);
            if (stopped)
            {
                host.FrameOverrun();
            }
            return stopped;
        }
    }

    ScriptHost::Outcome ScriptHost::CallCondition(FunctionRef fn, world::World& world, int self)
    {
        CallArgs args;
        args.ref = fn.ref;
        args.self = self;
        args.chunk = "?";
        std::optional<uint8_t> id;
        for (const auto& [where, compiled] : impl->conditions)
        {
            if (compiled.ref == fn.ref)
            {
                args.chunk = FileName(where) + " (Lua)";
                id = compiled.id;
            }
        }
        Limit limit = impl->library->limits.instructions;
        std::string name = "limits.instructions";
        if (id)
        {
            if (const auto found = impl->library->limits.conditions.find(*id); found != impl->library->limits.conditions.end())
            {
                limit = found->second;
                name = LimitName("limits.conditions", std::to_string(*id));
            }
        }
        // Its share of the frame's total: once that is spent, not met (and not called) for the
        // rest of the frame. One stopped by the total, not its own limit, has its writes undone and
        // isn't met either: it runs again next frame, its entity still waiting.
        FrameShare share;
        if (!ShareOfFrame(*impl, limit, name, share))
        {
            return Outcome{};
        }
        Abort aborted = Abort::NONE;
        Outcome outcome = Call(*impl, args, world, share.limit, share.name, &aborted);
        if (StoppedByFrame(*impl, share, outcome, aborted))
        {
            Outcome not_met;
            not_met.instructions = outcome.instructions;
            return not_met;
        }
        return outcome;
    }

    namespace
    {
        // An enemy AI's call on its budget: a stock body's the engine's, a mod's limits.ai (unset:
        // limits.instructions) within what is left of the frame's total. A tick's (args.ai_tick) is one
        // for all its parts: what those before its holds ran is taken off. HELD if its on_tick left it so;
        // its thread, unless held or ended well, isn't used again.
        ScriptHost::Outcome CallAiOnBudget(ScriptHost::Impl& host, CallArgs& args, std::string_view routine, bool stock,
                                           world::World& world)
        {
            ScriptHost::Impl::AiTick* const tick = args.ai_tick;
            const ScriptLibrary::Limits& limits = host.library->limits;
            Limit own = stock ? Limit{STOCK_AI_INSTRUCTIONS} : limits.ai.value_or(limits.instructions);
            const std::string name = stock ? "the stock enemy AI's budget" : limits.ai ? "limits.ai" : "limits.instructions";
            if (own && tick && tick->used > 0)
            {
                args.shown_limit = own;
                own = *own - std::min(tick->used, *own);
            }
            ScriptHost::Outcome outcome;
            if (tick)
            {
                tick->running = true;
            }
            if (stock)
            {
                outcome = Call(host, args, world, own, name);
            }
            else
            {
                FrameShare share;
                if (ShareOfFrame(host, own, name, share))
                {
                    if (share.by_total)
                    {
                        args.shown_limit.reset();
                    }
                    Abort aborted = Abort::NONE;
                    outcome = Call(host, args, world, share.limit, share.name, &aborted);
                    if (StoppedByFrame(host, share, outcome, aborted))
                    {
                        outcome = ScriptHost::Outcome{};
                        outcome.message = std::string(routine) + " ran out of the frame's total (limits.dispatch)";
                    }
                }
                else
                {
                    outcome.message = std::string(routine) + ": the frame's total (limits.dispatch) is spent";
                }
            }
            if (!tick)
            {
                return outcome;
            }
            tick->running = false;
            tick->used += outcome.instructions;
            if (outcome.kind != ScriptHost::Outcome::Kind::MET)
            {
                host.DropAiThread();
            }
            else if (tick->held)
            {
                outcome.kind = ScriptHost::Outcome::Kind::HELD;
            }
            return outcome;
        }
    }

    bool ScriptHost::HasAi(std::string_view routine) const
    {
        return impl->ai_routines.find(routine) != impl->ai_routines.end();
    }

    bool ScriptHost::IsStockAi(std::string_view routine) const
    {
        const auto found = impl->ai_routines.find(routine);
        return found != impl->ai_routines.end() && found->second.stock;
    }

    ScriptHost::Outcome ScriptHost::CallAi(std::string_view routine, AiEntry entry, world::World& world, int self)
    {
        Outcome outcome;
        const auto found = impl->ai_routines.find(routine);
        if (found == impl->ai_routines.end())
        {
            outcome.kind = Outcome::Kind::FAULT;
            outcome.message = "no enemy AI routine " + std::string(routine);
            return outcome;
        }
        const Impl::AiRoutine& defined = found->second;
        CallArgs args;
        args.ref = entry == AiEntry::TICK ? defined.tick : defined.reset;
        args.self = self;
        args.condition = false;
        args.with_self = true;
        args.chunk = defined.where;
        if (args.ref == LUA_NOREF)
        {
            outcome.kind = Outcome::Kind::MET; // no reset: nothing to run
            return outcome;
        }
        if (impl->ai_depth >= MAX_AI_DEPTH)
        {
            outcome.kind = Outcome::Kind::FAULT;
            outcome.message = std::string(routine) + ": enemy AI calls nest more than " + std::to_string(MAX_AI_DEPTH) +
                              " deep (its OnTick reaching $2B, RunSpecialAI, again): the game's stack would overflow";
            return outcome;
        }
        // (A tick inside a tick, which nothing of the engine's makes, runs as a plain call)
        Impl::AiTick& tick = impl->ai_tick;
        const bool on_thread = entry == AiEntry::TICK && !tick.running;
        if (on_thread)
        {
            if (tick.held)
            {
                impl->DropAiThread(); // its room was left: never resumed
            }
            if (!impl->MakeAiThread())
            {
                outcome.kind = Outcome::Kind::FAULT;
                outcome.message = std::string(routine) + ": " + MemoryMessage(*impl);
                return outcome;
            }
            tick.routine = routine;
            tick.stock = defined.stock;
            tick.used = 0;
            args.ai_tick = &tick;
        }
        ++impl->ai_depth;
        outcome = CallAiOnBudget(*impl, args, routine, defined.stock, world);
        --impl->ai_depth;
        return outcome;
    }

    ScriptHost::Outcome ScriptHost::ResumeAi(world::World& world)
    {
        Impl::AiTick& tick = impl->ai_tick;
        if (!tick.held || tick.running)
        {
            Outcome none;
            none.message = "no enemy AI's tick is held";
            return none;
        }
        CallArgs args;
        args.ai_tick = &tick;
        args.resumed = true;
        args.condition = false;
        const std::string routine = tick.routine;
        // The frames between were the cutscene's: a dispatch of its own, counted to the frame's total
        // after (as a body's segment)
        BeginOneShot();
        ++impl->ai_depth;
        Outcome outcome = CallAiOnBudget(*impl, args, routine, tick.stock, world);
        --impl->ai_depth;
        EndOneShot();
        return outcome;
    }

    bool ScriptHost::Impl::MakeAiThread()
    {
        if (ai_tick.thread)
        {
            return true;
        }
        struct Make
        {
            AiTick& tick;
            void operator()(lua_State* T)
            {
                lua_State* co = lua_newthread(T);
                // Armed as it is resumed (Transfer), not with its creator's count
                lua_sethook(co, nullptr, 0, 0);
                tick.ref = luaL_ref(T, LUA_REGISTRYINDEX);
                tick.thread = co;
            }
        } make{ai_tick};
        return Protected(L, make);
    }

    void ScriptHost::Impl::DropAiThread()
    {
        luaL_unref(L, LUA_REGISTRYINDEX, ai_tick.ref);
        ai_tick = AiTick{};
    }

    void PushHooks(lua_State* L, std::string_view name)
    {
        ScriptHost::Impl& host = HostOf(L);
        lua_rawgeti(L, LUA_REGISTRYINDEX, host.hooks_ref);
        lua_pushlstring(L, name.data(), name.size());
        if (lua_rawget(L, -2) != LUA_TTABLE)
        {
            lua_pop(L, 1);
            lua_newtable(L);
            lua_pushlstring(L, name.data(), name.size());
            lua_pushvalue(L, -2);
            lua_rawset(L, -4);
        }
        lua_remove(L, -2);
    }

    bool ScriptHost::HasHook(std::string_view hook) const
    {
        lua_State* L = impl->L;
        bool has = false;
        auto step = [&](lua_State* T) {
            PushHookList(T, impl->hooks_ref, hook);
            has = lua_type(T, -1) == LUA_TTABLE && lua_rawlen(T, -1) > 0;
            lua_pop(T, 1);
        };
        // Unprotected, the hook's name made at the memory cap would be Lua's panic. A name not
        // made is one no script registered.
        return Protected(L, step) && has;
    }

    ScriptHost::HookResult ScriptHost::CallHook(std::string_view hook, world::World& world, std::span<const int64_t> args)
    {
        HookResult result;
        if (!HasHook(hook))
        {
            return result;
        }
        lua_State* L = impl->L;
        // The functions registered now, copied to a list the host holds by one reference (a hook
        // may register or remove others: they take effect from the next dispatch). Made in a
        // protected step: at the memory cap this dispatch is skipped, and logged once.
        int list = LUA_NOREF;
        lua_Integer count = 0;
        auto snapshot = [&](lua_State* T) {
            PushHookList(T, impl->hooks_ref, hook);
            count = static_cast<lua_Integer>(lua_rawlen(T, -1));
            lua_createtable(T, static_cast<int>(std::min<lua_Integer>(count, INT_MAX)), 0);
            for (lua_Integer n = 1; n <= count; ++n)
            {
                lua_rawgeti(T, -2, n);
                lua_rawseti(T, -2, n);
            }
            list = luaL_ref(T, LUA_REGISTRYINDEX);
            lua_pop(T, 1);
        };
        if (!Protected(L, snapshot))
        {
            impl->LogOnce("Lua: the " + std::string(hook) + " hook's functions weren't called: " + MemoryMessage(*impl));
            return result;
        }
        Limit limit = impl->library->limits.instructions;
        std::string name = "limits.instructions";
        if (const auto found = impl->library->limits.hooks.find(hook); found != impl->library->limits.hooks.end())
        {
            limit = found->second;
            name = LimitName("limits.hooks", std::string(hook));
        }
        // The frame's total (limits.dispatch, shared with the frame's Lua conditions): each
        // function gets its own limit or what is left of the total, whichever is less; once it is
        // spent the rest aren't called this frame. A function stopped by the total, not by its own
        // limit, has its writes undone and is logged, but stays registered. A hook that isn't the
        // frame's (session_start, room_load, room_leave: an event that doesn't come again) has a
        // whole total of its own, so the frame's conditions can't starve it; what it ran then
        // counts to the frame's.
        // (Inside a one-shot dispatch already open, BeginOneShot's, its total is the one shared)
        const bool once = hook != "frame" && impl->one_shot == 0;
        const uint64_t frame_spent = impl->frame_spent;
        if (once)
        {
            impl->frame_spent = 0;
        }
        for (lua_Integer n = 1; n <= count; ++n)
        {
            FrameShare share;
            if (!ShareOfFrame(*impl, limit, name, share))
            {
                break;
            }
            CallArgs call;
            call.ref = list;
            call.index = n;
            call.condition = false;
            call.args = args;
            call.chunk = std::string(hook);
            Abort aborted = Abort::NONE;
            Outcome outcome = Call(*impl, call, world, share.limit, share.name, &aborted);
            ++result.called;
            if (StoppedByFrame(*impl, share, outcome, aborted))
            {
                impl->LogOnce("Lua: the " + std::string(hook) + " hook " + outcome.message + " (undone; called again next time)");
                result.faults.push_back(std::move(outcome));
                continue;
            }
            if (outcome.kind == Outcome::Kind::FAULT || outcome.kind == Outcome::Kind::UNSUPPORTED)
            {
                // Unregistered: the same function's every later run would fail the same way
                auto unregister = [&](lua_State* T) {
                    PushHookList(T, impl->hooks_ref, hook);
                    if (lua_type(T, -1) != LUA_TTABLE)
                    {
                        lua_pop(T, 1);
                        return;
                    }
                    const lua_Integer size = static_cast<lua_Integer>(lua_rawlen(T, -1));
                    lua_rawgeti(T, LUA_REGISTRYINDEX, list);
                    lua_rawgeti(T, -1, n);
                    lua_remove(T, -2);
                    for (lua_Integer m = 1; m <= size; ++m)
                    {
                        lua_rawgeti(T, -2, m);
                        const bool same = lua_rawequal(T, -1, -2);
                        lua_pop(T, 1);
                        if (same)
                        {
                            for (lua_Integer k = m; k < size; ++k)
                            {
                                lua_rawgeti(T, -2, k + 1);
                                lua_rawseti(T, -3, k);
                            }
                            lua_pushnil(T);
                            lua_rawseti(T, -3, size);
                            break;
                        }
                    }
                    lua_pop(T, 2);
                };
                Protected(L, unregister); // makes nothing: no Lua object is new
                impl->LogOnce("Lua: the " + std::string(hook) + " hook " + outcome.message +
                              (outcome.traceback.empty() ? "" : "\n" + outcome.traceback) + " (unregistered)");
                result.faults.push_back(std::move(outcome));
            }
        }
        if (once)
        {
            impl->frame_spent += frame_spent;
        }
        auto release = [&](lua_State* T) { luaL_unref(T, LUA_REGISTRYINDEX, list); };
        Protected(L, release);
        return result;
    }

    ScriptHost::Outcome ScriptHost::CallRoomAction(FunctionRef fn, world::World& world, std::span<const int64_t> args)
    {
        CallArgs call;
        call.ref = fn.ref;
        call.condition = false;
        call.args = args;
        // room_spawn's own budget: a lua: room action is room_spawn's API at the same point
        Limit limit = impl->library->limits.instructions;
        std::string name = "limits.instructions";
        if (const auto found = impl->library->limits.hooks.find("room_spawn"); found != impl->library->limits.hooks.end())
        {
            limit = found->second;
            name = LimitName("limits.hooks", "room_spawn");
        }
        FrameShare share;
        if (!ShareOfFrame(*impl, limit, name, share))
        {
            Outcome not_run;
            not_run.message = "wasn't run: its dispatch's limits.dispatch was spent";
            return not_run;
        }
        Abort aborted = Abort::NONE;
        Outcome outcome = Call(*impl, call, world, share.limit, share.name, &aborted);
        if (StoppedByFrame(*impl, share, outcome, aborted))
        {
            // Undone (Call rolled it back), not a fault: run again at the next load
            outcome.kind = Outcome::Kind::NOT_MET;
            return outcome;
        }
        if (outcome.kind == Outcome::Kind::NOT_MET)
        {
            outcome.kind = Outcome::Kind::MET; // ran to its end (CallFunction's true)
        }
        return outcome;
    }

    int ScriptHost::StartBody(FunctionRef fn, const BodyInfo& info)
    {
        struct Make
        {
            int fn = LUA_NOREF;
            int ref = LUA_NOREF;
            lua_State* thread = nullptr;
            void operator()(lua_State* T)
            {
                lua_State* co = lua_newthread(T);
                // Armed at each resume (Transfer), not with its creator's count
                lua_sethook(co, nullptr, 0, 0);
                lua_rawgeti(T, LUA_REGISTRYINDEX, fn);
                lua_xmove(T, co, 1);
                thread = co;
                ref = luaL_ref(T, LUA_REGISTRYINDEX);
            }
        } make{fn.ref};
        if (!Protected(impl->L, make))
        {
            return 0;
        }
        const int id = impl->next_body++;
        impl->bodies[id] = Impl::Body{make.ref, make.thread, info, false};
        return id;
    }

    ScriptHost::Outcome ScriptHost::ResumeBody(int id, world::World& world, BodyCall& call, std::optional<bool> answer)
    {
        call = BodyCall{};
        const auto found = impl->bodies.find(id);
        if (found == impl->bodies.end())
        {
            Outcome gone;
            gone.kind = Outcome::Kind::FAULT;
            gone.message = "the body has ended";
            return gone;
        }
        Impl::Body& body = found->second;
        const ScriptLibrary::Limits& limits = impl->library->limits;
        Limit limit = limits.instructions;
        std::string name = "limits.instructions";
        CallArgs args;
        args.body = &body;
        args.answer = answer;
        args.condition = false;
        switch (body.info.kind)
        {
        case BodyKind::CUTSCENE:
            if (const auto it = limits.cutscenes.find(static_cast<uint16_t>(body.info.id)); it != limits.cutscenes.end())
            {
                limit = it->second;
                name = LimitName("limits.cutscenes", std::to_string(body.info.id));
            }
            break;
        case BodyKind::ITEM:
            if (const auto it = limits.items.find(static_cast<uint8_t>(body.info.id)); it != limits.items.end())
            {
                limit = it->second;
                name = LimitName("limits.items", std::to_string(body.info.id));
            }
            break;
        }
        // Each segment a dispatch of its own (a frozen frame runs no other Lua), counted to the
        // frame's total after; the total stopping it is a fault (its yield can't be run again)
        struct OneShot
        {
            ScriptHost* host;
            ~OneShot() { host->EndOneShot(); }
        } one_shot{this};
        BeginOneShot();
        FrameShare share;
        if (!ShareOfFrame(*impl, limit, name, share))
        {
            Outcome spent;
            spent.kind = Outcome::Kind::FAULT;
            spent.message = "wasn't resumed: limits.dispatch is 0";
            return spent;
        }
        if (body.info.kind == BodyKind::ITEM && body.info.item)
        {
            lua_State* L = impl->L;
            lua_getglobal(L, "item");
            if (lua_istable(L, -1))
            {
                lua_pushinteger(L, body.info.id);
                lua_setfield(L, -2, "id");
            }
            lua_pop(L, 1);
            impl->item_call = body.info.item;
        }
        impl->body = &body;
        impl->body_call = &call;
        Abort aborted = Abort::NONE;
        Outcome outcome = Call(*impl, args, world, share.limit, share.name, &aborted);
        impl->body = nullptr;
        impl->body_call = nullptr;
        impl->item_call = nullptr;
        StoppedByFrame(*impl, share, outcome, aborted);
        if (outcome.kind == Outcome::Kind::NOT_MET)
        {
            outcome.kind = Outcome::Kind::MET;
        }
        if (outcome.kind != Outcome::Kind::MET)
        {
            call = BodyCall{}; // (its effects undone with its writes)
        }
        return outcome;
    }

    void ScriptHost::EndBody(int id)
    {
        const auto found = impl->bodies.find(id);
        if (found == impl->bodies.end())
        {
            return;
        }
        luaL_unref(impl->L, LUA_REGISTRYINDEX, found->second.ref);
        impl->bodies.erase(found);
    }

    Limit ScriptHost::BodyFrames(BodyKind kind) const
    {
        const ScriptLibrary::Limits& limits = impl->library->limits;
        switch (kind)
        {
        case BodyKind::CUTSCENE: return limits.cutscene_frames;
        case BodyKind::ITEM: return limits.item_frames;
        }
        return limits.cutscene_frames;
    }

    std::vector<int64_t> ScriptHost::TakeStartedCutscenes()
    {
        return std::exchange(impl->started_cutscenes, {});
    }

    void ScriptHost::SetRunningCutscene(std::optional<int64_t> id)
    {
        impl->running_cutscene = id;
    }

    void ScriptHost::SetCutsceneDialogues(std::optional<int64_t> count)
    {
        impl->cutscene_dialogues = count;
    }

    void ScriptHost::BeginOneShot()
    {
        if (impl->one_shot++ == 0)
        {
            impl->one_shot_saved = impl->frame_spent;
            impl->frame_spent = 0;
        }
    }

    void ScriptHost::EndOneShot()
    {
        if (impl->one_shot > 0 && --impl->one_shot == 0)
        {
            impl->frame_spent += impl->one_shot_saved;
        }
    }

    std::size_t ScriptHost::MemoryInUse() const
    {
        return impl->used;
    }

    std::vector<std::pair<std::string, std::string>> ScriptHost::FailedModules() const
    {
        return {impl->failed.begin(), impl->failed.end()};
    }

    const std::vector<std::string>& ScriptHost::LastRecord() const
    {
        return impl->record;
    }

    uint64_t ScriptHost::Constructed()
    {
        return constructed;
    }

    uint64_t ScriptHost::Alive()
    {
        return alive;
    }

    // ----- The session's host -----

    ScriptSession::ScriptSession(std::shared_ptr<const ScriptLibrary> library_in, ScriptHost::Log log_in,
                                 ScriptResources resources_in, ScriptHostOptions options_in)
        : library(std::move(library_in))
        , log(std::move(log_in))
        , resources(std::move(resources_in))
        , options(options_in)
    {
    }

    ScriptSession::~ScriptSession() = default;

    ScriptHost* ScriptSession::Get()
    {
        if (host || tried || !library)
        {
            return host.get();
        }
        tried = true;
        try
        {
            host = std::make_unique<ScriptHost>(library, log, resources, options);
        }
        catch (const std::exception& e)
        {
            error = std::string("the archive's Lua didn't start: ") + e.what();
            if (log)
            {
                log("Lua: " + error);
            }
        }
        return host.get();
    }

    bool ScriptSession::StartsAtFirstFrame() const
    {
        return library && !library->modules.empty();
    }

    void ScriptSession::Restart()
    {
        host.reset();
        tried = false;
        error.clear();
    }
}
