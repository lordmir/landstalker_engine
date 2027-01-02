#ifndef _SCRIPT_HOST_IMPL_H_
#define _SCRIPT_HOST_IMPL_H_

// The host's own state and the pieces its files share (ScriptHost.cpp, Sandbox.cpp, Coroutines.cpp,
// Package.cpp, LuaApi.cpp, ArchiveApi.cpp, DataFormats.cpp): not part of dds520_script's interface.
//
// Rules every file here keeps (docs/lua_api.md, The budget):
// - Every entry of the host into the VM that runs script code is inside an Armed scope (the
//   budget's count hook armed on the running thread, the collector running) and a protected call.
//   Outside one the collector is stopped, so no finalizer can run unbounded. The host's own steps
//   outside calls that may make a Lua object (HasHook's name, CallHook's list) are protected calls
//   too: at limits.memory an unprotected allocation would be Lua's panic.
// - After a protected call returns, the host reads only strings and booleans from the stack: it
//   never calls a metamethod (__tostring, __index...) outside the armed, protected call.
// - Every binding is Guarded (Binding.h): a C++ exception never crosses Lua; std::bad_alloc is the
//   memory abort.
// - The budget, the memory cap and UNSUPPORTED are aborts: once raised, every catch point (pcall,
//   xpcall, coroutine.resume/wrap/close, load's reader, require, a finalizer) re-raises them, and
//   the count hook raises again at the next instruction. No message handler runs for one
//   (RaiseAbort clears the thread's), and a thread is resumed or closed with its hooks on
//   (Transfer): Lua runs a handler before unwinding, and a dead coroutine's __close methods after
//   it, both with hooks off when the count hook raised.

#include "ScriptHost.h"
#include "world/RecordingWorld.h"

#include "lua.h"
#include "lauxlib.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace script
{
    // The budget's cost of work done in C (docs/lua_api.md, The budget): a long string a call makes,
    // or two compared, cost one instruction per STRING_BYTES (config/dds520_lua_user.h); a library
    // function one per element it walks (Charge's callers)
    constexpr uint64_t STRING_BYTES = DDS520_STRING_BYTES;
    // Lua text parsed (load, require, a module's top level, a condition's body): one instruction
    // per PARSE_BYTES (the parser costs about as much a byte as some instructions)
    constexpr uint64_t PARSE_BYTES = 1;
    inline uint64_t ParseCost(std::size_t bytes)
    {
        return bytes / PARSE_BYTES + 1;
    }
    // A thread's frames walked by a debug function (lua_getstack is O(level)): one instruction per
    constexpr uint64_t FRAMES_WALKED = 16;
    // os.date: each conversion ('%': a strftime call)
    constexpr uint64_t DATE_CONVERSION = 10;
    // A level of the data formats' C++ recursion (a JSON or YAML array or object): its share of an
    // error's unwinding through it (a C++ throw through 200 frames costs as much as many
    // instructions)
    constexpr uint64_t NEST_COST = 20;
    // string.format's %f, %e and %g of a number (upper case too): the digits a conversion writes
    // beyond FORMAT_FREE_DIGITS cost FORMAT_DIGIT_COST each (a %.99f of 1e308 writes 408 digits
    // through the C library's multi-precision path: some microseconds)
    constexpr uint64_t FORMAT_FREE_DIGITS = 32;
    constexpr uint64_t FORMAT_DIGIT_COST = 4;
    // A number json.encode writes as text (a float's shortest form: up to 3 formats and reads back)
    constexpr uint64_t FLOAT_TEXT_COST = 8;
    // The fixed costs of a storage call (file system calls: a path's checks, a temporary file and a
    // rename for a write), on top of its bytes
    constexpr uint64_t STORAGE_READ_COST = 1000;
    constexpr uint64_t STORAGE_WRITE_COST = 5000;
    // The longest fault message the host keeps (with its traceback), and the most different
    // messages one host logs once (LogOnce)
    constexpr std::size_t MAX_MESSAGE = 4096;
    constexpr std::size_t MAX_LOGGED = 1000;
    // The host's accounting of a LogOnce entry (its hash in a set)
    constexpr std::size_t LOGGED_BYTES = 64;
    // The longest name the host reads whole from a script's string (a field's, a flag's or a
    // variable's name), or suggests for: longer ones are none of them
    constexpr std::size_t MAX_NAME = 64;
    // How deep the data decoders and json.encode nest (C recursion: the web's stack)
    constexpr int MAX_DEPTH = 200;
    // The count hook's largest arm (Lua's count is an int)
    constexpr uint64_t MAX_ARM = uint64_t{1} << 30;
    // The frames in a row that must keep within limits.dispatch before an overrun of it is logged
    // again (a second: a mod over it every other frame logs once, not 30 times a second)
    constexpr uint64_t FRAMES_QUIET = 60;

    // Why the running call stops, which no catch point can swallow
    enum class Abort : uint8_t
    {
        NONE,
        BUDGET,      // the instruction limit ran out
        MEMORY,      // limits.memory
        UNSUPPORTED, // state the world doesn't keep
    };

    struct ScriptHost::Impl
    {
        std::shared_ptr<const ScriptLibrary> library;
        // The item pass running (a BodyKind::ITEM body's segment), whose item.* calls fill it; null outside one
        ScriptHost::ItemCall* item_call = nullptr;
        Log log;
        ScriptResources resources;
        Options options;
        std::shared_ptr<Storage> storage;
        lua_State* L = nullptr;
        // The counting allocator: bytes held (Lua's and the host's reservations), and the cap
        std::size_t used = 0;
        std::size_t cap = 0;

        // The budget of the armed scope (Armed): its limit (nullopt: unlimited) and name for
        // messages ("limits.instructions"), what was left when the running thread was last armed,
        // that arm's count, and whether it is the last (the hook then raises)
        Limit limit;
        std::string limit_name;
        // The limit a budget stop's message names: limit's, or a require's caller's whole budget
        // when the module ran on what was left of it
        uint64_t shown_limit = 0;
        uint64_t left = 0;
        int armed = 0;
        bool final_arm = false;
        lua_State* running = nullptr;
        int depth = 0; // nested Armed scopes
        // The abort under way, its message (raised again at each catch point) and the features an
        // UNSUPPORTED read missed
        Abort abort = Abort::NONE;
        std::string abort_message;
        // The traceback of the error the outermost handler last saw (the fault's)
        std::string fault_traceback;
        uint32_t missing = 0;
        bool hook_thread_logged = false;

        // The world of the call under way (nullptr outside one: while the modules load)
        world::World* world = nullptr;
        std::optional<world::RecordingWorld> recording;
        std::vector<std::string> record;
        // The module whose top level runs ("lua/lib/cells.lua"), for messages
        std::string loading;
        // The modules require is loading, in order (cycles are refused); those whose top level
        // failed, with why (require raises it again: not retried)
        std::vector<std::string> requiring;
        std::map<std::string, std::string, std::less<>> failed;
        // Registry references: package.loaded, the room's handle cache, the hooks (name: functions)
        int loaded_ref = LUA_NOREF;
        int handles_ref = LUA_NOREF;
        uint32_t handles_serial = 0;
        int hooks_ref = LUA_NOREF;
        // The condition bodies compiled, by where: their function, text and condition id
        struct Compiled
        {
            int ref = LUA_NOREF;
            std::string text;
            std::optional<uint8_t> id;
            bool room_action = false; // a lua: room action's body (RoomAction), not a condition's
        };
        std::map<std::string, Compiled, std::less<>> conditions;
        // The host's own messages, each once: their hashes (LogOnce)
        std::set<uint64_t> logged;
        // The scripts' messages (log, print, warn): this call's count and those it dropped; this
        // second's (60 frames: BeginFrame) and those it dropped
        uint64_t call_messages = 0;
        uint64_t call_dropped = 0;
        uint64_t window_messages = 0;
        uint64_t window_dropped = 0;
        uint64_t frames = 0;
        // The frame's total (limits.dispatch): the instructions the frame's calls (its Lua
        // conditions, its hooks' functions; a one-shot hook's dispatch counts from 0 on its own
        // total, then adds to it: CallHook) have run since BeginFrame; whether this frame ran out
        // of it; the frames since one last ran out; and whether this overrun (frames that run out,
        // with less than FRAMES_QUIET between them) has been logged
        uint64_t frame_spent = 0;
        // A one-shot dispatch open (BeginOneShot, nested: its depth), and the frame's total spent
        // before it, added back as it ends
        int one_shot = 0;
        uint64_t one_shot_saved = 0;
        bool frame_overrun = false;
        uint64_t frames_quiet = 0;
        bool overrun_logged = false;
        bool warnings_on = true;
        // collectgarbage("stop") by a script: the collector stays stopped in its calls too
        bool script_stopped = false;
        // (API 10) The enemy AI (AiApi.cpp, docs/lua_api.md's Enemy AI): each routine ai.define
        // registered, by name: its tick and reset functions (registry references; reset may be
        // none), whether it is a stock body's (its calls on STOCK_AI_INSTRUCTIONS, not limits.ai nor
        // the frame's total) and the file it came from, for messages
        struct AiRoutine
        {
            int tick = LUA_NOREF;
            int reset = LUA_NOREF;
            bool stock = false;
            std::string where;
        };
        std::map<std::string, AiRoutine, std::less<>> ai_routines;
        // The canonical bodies' definitions (ai.stock's tables), by name
        std::map<std::string, int, std::less<>> ai_stock;
        // The body loading now: its name ("" when none: ai.define is then a mod's), whether it is
        // the canonical text loaded for ai.stock alone, and whether it runs as stock
        std::string ai_loading;
        bool ai_loading_canonical = false;
        bool ai_loading_stock = false;
        // The enemy AI calls under way, nested through $2B (RunSpecialAI) and OnTick
        int ai_depth = 0;
        // The enemy AI's tick, run on a thread of its own (CallAi: kept from one tick to the next):
        // whether one runs now, whether its on_tick has left it HELD, and that one's routine, whether
        // it is a stock body's, and the instructions it has run
        struct AiTick
        {
            int ref = LUA_NOREF;
            lua_State* thread = nullptr;
            bool running = false;
            bool held = false;
            std::string routine;
            bool stock = false;
            uint64_t used = 0;
        };
        AiTick ai_tick;
        // ai_tick's thread made if there is none (false: no memory for it), and let go (held, or ended
        // in an error: its stack isn't one to start a call on)
        bool MakeAiThread();
        void DropAiThread();
        // The chunk names (lua_Debug's source, "=...") of the bodies loaded as stock (the canonical
        // texts, and the archive's bodies that are theirs): their functions run in the stock
        // environment (OpenStockEnv), and debug can't reach their upvalues or locals
        std::set<std::string, std::less<>> ai_stock_chunks;
        // (API 12) The bodies run as coroutines (StartBody), by id: the thread (its registry
        // reference: the coroutine lives as long as it does), what it is, and whether it has been
        // resumed yet (its first resume starts its function)
        struct Body
        {
            int ref = LUA_NOREF;
            lua_State* thread = nullptr;
            BodyInfo info;
            bool started = false;
        };
        std::map<int, Body> bodies;
        int next_body = 1;
        // The body whose segment runs now, and what its calls ask for (null outside one)
        Body* body = nullptr;
        BodyCall* body_call = nullptr;
        // cutscene.start's requests not taken yet (TakeStartedCutscenes), and cutscene.running's id
        std::vector<int64_t> started_cutscenes;
        std::optional<int64_t> running_cutscene;
        // (API 15) The cutscene dialogue table's size (SetCutsceneDialogues)
        std::optional<int64_t> cutscene_dialogues;

        ~Impl();
        // message to log, once (the host's own: kept to MAX_MESSAGE); after MAX_LOGGED different
        // ones, a last saying so
        void LogOnce(const std::string& message);
        // A script's message (log, print, warn): counted against limits.log (dropped past them)
        void ScriptMessage(const std::string& message);
        // A call's end: the note of the messages it dropped
        void EndCallMessages();
        // This frame has run out of limits.dispatch: logged once for the overrun
        void FrameOverrun();
        // The instructions left in the armed scope (UINT64_MAX: unlimited)
        uint64_t Left() const;
        // thread armed with what is left (or, unlimited, only when an abort needs the count hook)
        void Arm(lua_State* thread);
    };

    // The host of a state (lua_getextraspace)
    ScriptHost::Impl& HostOf(lua_State* L);

    // A scope in which the host runs script code (docs/lua_api.md, The budget): the count hook armed
    // on thread with limit, the collector running (unless a script stopped it). Nests (a require's
    // top level inside a call): the caller's budget is put back as it was when the scope ends.
    // shown: the limit a budget stop's message names (limit's if not given).
    class Armed
    {
    public:
        Armed(ScriptHost::Impl& host, lua_State* thread, Limit limit, std::string limit_name,
              std::optional<uint64_t> shown = std::nullopt);
        ~Armed();
        Armed(const Armed&) = delete;
        Armed& operator=(const Armed&) = delete;
        // The instructions run so far in this scope (its charges included)
        uint64_t Used() const;

    private:
        ScriptHost::Impl& host;
        Limit saved_limit;
        uint64_t saved_shown = 0;
        std::string saved_name;
        uint64_t saved_left = 0;
        lua_State* saved_running = nullptr;
        lua_State* saved_dds520 = nullptr;
    };

    // Takes cost from the running call's remaining instructions (none outside an armed scope);
    // past them, the call stops as at the budget, at the calling Lua function's line
    void Charge(lua_State* L, uint64_t cost);
    // Stops the call (never returns): kind's abort, raised again at every catch point
    [[noreturn]] void RaiseAbort(lua_State* L, Abort kind, const std::string& message);
    // An abort under way raised again (the catch points' check); returns if there is none
    void RaiseIfAborted(lua_State* L);
    // The memory error of limits.memory: "ran out of the scripts' memory (...)"
    std::string MemoryMessage(const ScriptHost::Impl& host);

    // Host memory made for a script (a log message's copy, a file read): counted against
    // limits.memory while held. Past the cap: one full collection (charged), then the memory abort.
    class HostBytes
    {
    public:
        HostBytes(lua_State* L, std::size_t bytes);
        ~HostBytes();
        HostBytes(const HostBytes&) = delete;
        HostBytes& operator=(const HostBytes&) = delete;

    private:
        ScriptHost::Impl& host;
        std::size_t bytes;
    };
    // Reserves bytes for the host's life (LogOnce's entries); false past the cap
    bool ReserveForever(ScriptHost::Impl& host, std::size_t bytes);

    // text, cut to limit bytes ("... (N more bytes)")
    std::string Capped(std::string_view text, std::size_t limit = MAX_MESSAGE);

    // Sandbox.cpp: the libraries (docs/lua_api.md, The language), the charging wrappers, pcall,
    // xpcall, load, print, log, warn, collectgarbage, the os and debug subsets
    void OpenSandbox(lua_State* L);
    // The host's tostring of the value at index (no addresses; __tostring and __name honoured),
    // pushed and returned. Script code: call it inside an armed, protected call only.
    const char* ToString(lua_State* L, int index);
    // Coroutines.cpp: coroutine, with the budget carried into each resumed coroutine
    void OpenCoroutines(lua_State* L);
    // Package.cpp: package (archive searchers only) and require
    void OpenPackage(lua_State* L);
    // Runs a listed module's top level (protected, at the session's start): false if it failed
    // (logged, and require raises it again)
    bool LoadListedModule(lua_State* L, const ScriptLibrary::Module& module);

    // LuaApi.cpp: API 2's globals (player, entity, game, vars, events...) in the globals table
    void OpenApi(lua_State* L);
    // AiApi.cpp (API 10): the ai table (define, stock, random; common once ai_common loads)
    void OpenAi(lua_State* L);
    // AiApi.cpp: the stock bodies' environment, made once the globals are (after the API's): its own
    // read-only copies of what a stock body may name (ai, with ai.common the stock ai_common's once
    // it loads; player; Lua's base functions and string, table, math and utf8), so no mod's global,
    // and no write to ai, ai.common or a library table, reaches the original game's AI
    void OpenStockEnv(lua_State* L);
    // Whether the Lua function at index (or a stack level's, ar after lua_getinfo "S") is a stock
    // body's (ai_stock_chunks): debug's upvalue and local functions refuse them
    bool IsStockAiFunction(lua_State* L, int index);
    bool IsStockAiSource(lua_State* L, const char* source);
    // BodyApi.cpp (API 12): the cutscene table (the bodies' blocking calls yield)
    void OpenBodies(lua_State* L);
    // Coroutines.cpp: co resumed from L with narg values from co's stack (the budget carried, an
    // abort raised again in L), as coroutine.resume's: Lua's status, nres values left on co's
    void ResumeThread(lua_State* L, lua_State* co, int narg, int* status, int* nres);
    // co, ended in an error, closed from L likewise: its pending to-be-closed variables' __close run (an
    // error in one is dropped: the first is the call's)
    void CloseThread(lua_State* L, lua_State* co);
    // An entity's kit method (on_tick, load_behaviour, player_in_range, try_hit_player), or null
    lua_CFunction AiMethod(std::string_view key);
    // (API 13, CB9) The player's kit method (load_behaviour: a drain's tail with a5 = Player_X), or null
    lua_CFunction AiPlayerMethod(std::string_view key);
    // The enemy AI's budgets: a stock body's call (its tick or reset, with what it runs inside: its
    // OnTick's Lua conditions run on their own), and each stock body's load. Engine constants: far
    // above what a routine runs (Orc1's tick: about 150 instructions), they stop only a runaway
    // engine bug. No player's ceiling and no frame total reach them.
    constexpr uint64_t STOCK_AI_INSTRUCTIONS = 1000000;
    constexpr uint64_t STOCK_AI_LOAD = 1000000;
    // Runs an AI body's chunk (protected, armed: the top of the stack is the ScriptLibrary::AiBody
    // as light userdata, then whether to run its canonical text) with its values as P
    int RunAiBody(lua_State* L);
    // Pushes the handle of body (cached for the room: the same object each call in it)
    void PushBody(lua_State* L, int body);
    // ArchiveApi.cpp: archive and storage; DataFormats.cpp: json and yaml
    void OpenArchive(lua_State* L);
    void OpenDataFormats(lua_State* L);
    // Whether path is an archive path, lexically: relative, '/'-separated, no '.', '..' or empty
    // segment (folder: empty, or one trailing '/'), no '\\', ':' or NUL, at most MAX_ARCHIVE_PATH
    // bytes and MAX_ARCHIVE_PARTS parts. archive.* and package's templates both.
    bool IsArchivePath(std::string_view path, bool folder);
    // An archive path checked (IsArchivePath): raises otherwise
    std::string CheckArchivePath(lua_State* L, int arg, bool folder);
    // The archive's file at path read, or nullopt (its size reserved against the cap first)
    std::optional<std::string> ReadArchiveFile(lua_State* L, const std::string& path);

    // The closest of names to name within an edit distance of 2, or "" (also for a name longer than
    // MAX_NAME)
    std::string Suggest(std::string_view name, std::span<const std::string_view> names);

    // "where:12: message" (Lua's error position) as "where line 12: message"; a problem of it
    std::string ReadablePosition(const std::string& message);
    Problem ToProblem(const std::string& message, const std::string& where);
    // A Lua condition's source (the body of function(self), self on its first line so its lines are
    // the text's) and chunk name ("=Condition200.yaml (Lua)")
    std::string ConditionSource(std::string_view text);
    std::string ConditionChunk(std::string_view where);
    // A lua: room action's source: the body of function(room, original_room), room on its first
    // line so its lines are the text's
    std::string RoomActionSource(std::string_view text);
    // Its chunk's shown name: "<name> (Lua)", name cut short ("...") to fit LUA_IDSIZE
    std::string RoomActionChunkName(std::string_view name);

    // Raises UNSUPPORTED (never returns): an exception from a binding, as Binding.h's Guarded
    [[noreturn]] void RaiseUnsupported(lua_State* L, const std::string& what, uint32_t missing);
    // A string argument a binding looks up by (a field's, a flag's, a module's name), charged
    // its length (STRING_BYTES an instruction); and a name as a message shows it (MAX_NAME bytes)
    std::string_view CheckName(lua_State* L, int arg);
    std::string Shown(std::string_view name);
    // Throws, unless a world is there: "player isn't available while lua/x.lua loads"
    world::World& NeedWorld(lua_State* L, const char* what);
    // Raises UNSUPPORTED for what, unless the world has every feature of needs
    world::World& NeedFeatures(lua_State* L, const char* what, uint32_t needs);
    // The hooks' registry: the functions registered for name, pushed (a table, perhaps empty)
    void PushHooks(lua_State* L, std::string_view name);
}

#endif // _SCRIPT_HOST_IMPL_H_
