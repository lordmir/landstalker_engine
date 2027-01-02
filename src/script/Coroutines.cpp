// coroutine (docs/lua_api.md, The language): stock, but each resume carries the call's budget into
// the coroutine and back (Lua's count hook is per thread, and a new thread copies its creator's
// count: a coroutine kept in a global and resumed in a later call would run on a stale one), and
// resume, wrap and close can't swallow an abort. An enemy AI's tick runs on a thread of the host's
// (ScriptHost::CallAi) that only its e:on_tick() may leave: yield, running and isyieldable read there
// as on the main thread, and status shows that one running, so a script can neither leave its tick half
// done nor hold the thread. create is stock.

#include "Binding.h"

#include "lualib.h"

// A thread's 'allowhook' (Transfer)
#include "lstate.h"

namespace script
{
    namespace
    {
        // The budget moved onto co while it runs, and back onto from (what it used taken off). co's
        // hooks are turned back on: a coroutine the count hook killed keeps them off (the hook
        // raised inside luaD_hook, and nothing resets its 'allowhook' when it dies), so the
        // __close methods lua_closethread runs in it (coroutine.close, a dead wrap called again)
        // would run unbounded. No hook of the host's is running when a script resumes or closes one.
        class Transfer
        {
        public:
            Transfer(lua_State* from_in, lua_State* co_in)
                : host(HostOf(from_in)), from(from_in), co(co_in)
            {
                co->allowhook = 1;
                const uint64_t left = host.Left();
                host.running = co;
                dds520_running = co;
                host.left = left;
                host.Arm(co);
            }
            ~Transfer()
            {
                const uint64_t left = host.Left();
                lua_sethook(co, nullptr, 0, 0);
                host.running = from;
                dds520_running = from;
                host.left = left;
                host.Arm(from);
            }
            Transfer(const Transfer&) = delete;
            Transfer& operator=(const Transfer&) = delete;

        private:
            ScriptHost::Impl& host;
            lua_State* from;
            lua_State* co;
        };

        lua_State* CheckCoroutine(lua_State* L)
        {
            lua_State* co = lua_tothread(L, 1);
            luaL_argexpected(L, co, 1, "thread");
            return co;
        }

        // A memory error or an abort in the coroutine ends the caller's call too
        void PassAbort(lua_State* L, int status)
        {
            if (status == LUA_ERRMEM)
            {
                RaiseAbort(L, Abort::MEMORY, MemoryMessage(HostOf(L)));
            }
            RaiseIfAborted(L);
        }

        // lcorolib.c's auxresume, the budget carried
        int AuxResume(lua_State* L, lua_State* co, int narg)
        {
            if (!lua_checkstack(co, narg))
            {
                lua_pushliteral(L, "too many arguments to resume");
                return -1;
            }
            lua_xmove(L, co, narg);
            int status = LUA_OK;
            int nres = 0;
            {
                Transfer transfer(L, co);
                status = lua_resume(co, L, narg, &nres);
            }
            PassAbort(L, status);
            if (status == LUA_OK || status == LUA_YIELD)
            {
                if (!lua_checkstack(L, nres + 1))
                {
                    lua_pop(co, nres);
                    lua_pushliteral(L, "too many results to resume");
                    return -1;
                }
                lua_xmove(co, L, nres);
                return nres;
            }
            lua_xmove(co, L, 1);
            return -1;
        }

        int Create(lua_State* L)
        {
            luaL_checktype(L, 1, LUA_TFUNCTION);
            lua_State* co = lua_newthread(L);
            // Armed at each resume, not with its creator's count
            lua_sethook(co, nullptr, 0, 0);
            lua_pushvalue(L, 1);
            lua_xmove(L, co, 1);
            return 1;
        }

        int Resume(lua_State* L)
        {
            lua_State* co = CheckCoroutine(L);
            const int r = AuxResume(L, co, lua_gettop(L) - 1);
            if (r < 0)
            {
                lua_pushboolean(L, 0);
                lua_insert(L, -2);
                return 2;
            }
            lua_pushboolean(L, 1);
            lua_insert(L, -(r + 1));
            return r + 1;
        }

        int AuxWrap(lua_State* L)
        {
            lua_State* co = lua_tothread(L, lua_upvalueindex(1));
            const int r = AuxResume(L, co, lua_gettop(L));
            if (r >= 0)
            {
                return r;
            }
            int status = lua_status(co);
            if (status != LUA_OK && status != LUA_YIELD)
            {
                {
                    Transfer transfer(L, co);
                    status = lua_closethread(co, L);
                }
                PassAbort(L, status);
                lua_xmove(co, L, 1);
            }
            if (status != LUA_ERRMEM && lua_type(L, -1) == LUA_TSTRING)
            {
                luaL_where(L, 1);
                lua_insert(L, -2);
                lua_concat(L, 2);
            }
            return lua_error(L);
        }

        int Wrap(lua_State* L)
        {
            Create(L);
            lua_pushcclosure(L, AuxWrap, 1);
            return 1;
        }

        // Whether L is the thread of the enemy AI's tick, which scripts are shown as the main one
        bool IsAiThread(lua_State* L)
        {
            return L == HostOf(L).ai_tick.thread;
        }

        // lcorolib.c's yield; the AI's tick can't (lua_yieldk's own message on the main thread)
        int Yield(lua_State* L)
        {
            if (IsAiThread(L))
            {
                lua_pushliteral(L, "attempt to yield from outside a coroutine");
                return lua_error(L);
            }
            return lua_yield(L, lua_gettop(L));
        }

        // lcorolib.c's running and isyieldable
        int Running(lua_State* L)
        {
            if (IsAiThread(L))
            {
                lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_MAINTHREAD);
                lua_pushboolean(L, 1);
                return 2;
            }
            lua_pushboolean(L, lua_pushthread(L));
            return 2;
        }

        int IsYieldable(lua_State* L)
        {
            lua_State* co = lua_isnone(L, 1) ? L : CheckCoroutine(L);
            lua_pushboolean(L, !IsAiThread(co) && lua_isyieldable(co));
            return 1;
        }

        bool IsMain(lua_State* L, lua_State* co)
        {
            lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_RIDX_MAINTHREAD);
            const bool main = lua_tothread(L, -1) == co;
            lua_pop(L, 1);
            return main;
        }

        enum class Status : uint8_t { RUNNING, DEAD, SUSPENDED, NORMAL };

        Status StatusOf(lua_State* L, lua_State* co)
        {
            if (L == co || (IsAiThread(L) && IsMain(L, co)))
            {
                return Status::RUNNING;
            }
            switch (lua_status(co))
            {
            case LUA_YIELD:
                return Status::SUSPENDED;
            case LUA_OK:
            {
                lua_Debug ar;
                if (lua_getstack(co, 0, &ar))
                {
                    return Status::NORMAL;
                }
                return lua_gettop(co) == 0 ? Status::DEAD : Status::SUSPENDED;
            }
            default:
                return Status::DEAD;
            }
        }

        // lcorolib.c's status
        int StatusName(lua_State* L)
        {
            static constexpr const char* NAMES[] = {"running", "dead", "suspended", "normal"};
            lua_pushstring(L, NAMES[static_cast<int>(StatusOf(L, CheckCoroutine(L)))]);
            return 1;
        }

        int Close(lua_State* L)
        {
            lua_State* co = CheckCoroutine(L);
            const Status status = StatusOf(L, co);
            if (status != Status::DEAD && status != Status::SUSPENDED)
            {
                return luaL_error(L, "cannot close a %s coroutine", status == Status::RUNNING ? "running" : "normal");
            }
            int result = LUA_OK;
            {
                Transfer transfer(L, co);
                result = lua_closethread(co, L);
            }
            PassAbort(L, result);
            if (result == LUA_OK)
            {
                lua_pushboolean(L, 1);
                return 1;
            }
            lua_pushboolean(L, 0);
            lua_xmove(co, L, 1);
            return 2;
        }
    }

    void ResumeThread(lua_State* L, lua_State* co, int narg, int* status, int* nres)
    {
        *nres = 0;
        {
            Transfer transfer(L, co);
            *status = lua_resume(co, L, narg, nres);
        }
        PassAbort(L, *status);
    }

    void CloseThread(lua_State* L, lua_State* co)
    {
        int status = LUA_OK;
        {
            Transfer transfer(L, co);
            status = lua_closethread(co, L);
        }
        PassAbort(L, status);
    }

    void OpenCoroutines(lua_State* L)
    {
        luaL_requiref(L, LUA_COLIBNAME, luaopen_coroutine, 1);
        const luaL_Reg replaced[] = {{"create", Create}, {"resume", Resume}, {"wrap", Wrap}, {"close", Close},
                                     {"yield", Yield},   {"running", Running}, {"isyieldable", IsYieldable},
                                     {"status", StatusName}, {nullptr, nullptr}};
        luaL_setfuncs(L, replaced, 0);
        lua_pop(L, 1);
    }
}
