#ifndef _SCRIPT_HOST_H_
#define _SCRIPT_HOST_H_

#include "ScriptLibrary.h"
#include "world/World.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace script
{
    class Storage;

    // How a ScriptHost runs (ScriptHost::Options)
    struct ScriptHostOptions
    {
        bool gc_stress = false;              // a full collection at the start of every call (inside it)
        bool record = false;                 // RecordingWorld around each call: LastRecord()
        std::optional<uint32_t> random_seed; // math.random's seed (tests, the scenarios' two hosts);
                                             // otherwise stock Lua's (the time and an address)
    };

    // What the scripts reach besides the game (docs/lua_api.md, The archive, Storage): the archive's
    // files, read-only (archive.*, require of modules lua.yaml doesn't list), and the mod's storage
    // area. Each function may be empty: the scripts' calls then raise "isn't available here".
    struct ScriptResources
    {
        // A file's size, its bytes, and a folder's names (sorted, folders ending in '/'), by an
        // archive path the host has checked (relative, '/'-separated, no '.' or '..'); nullopt if
        // there is no such file or folder. They may throw std::exception (a message for the script).
        std::function<std::optional<std::size_t>(std::string_view path)> archive_size;
        std::function<std::optional<std::vector<uint8_t>>(std::string_view path)> archive_read;
        std::function<std::optional<std::vector<std::string>>(std::string_view folder)> archive_list;
        // The budget's charge for each of those calls beyond its bytes (instructions): a folder
        // archive's checks are file system calls (FOLDER_ARCHIVE_CALL_COST), a ZIP's a lookup
        uint64_t archive_call_cost = 1;
        // The storage area of a mod id (lua.yaml's id) with its limits, or null if there is none
        // (no place to keep it): opened once, as the host starts
        std::function<std::shared_ptr<Storage>(std::string_view id, Limit bytes, Limit files)> open_storage;
        // engine.platform: "native" or "web"
        std::string platform = "native";
        // engine.version
        std::string version;
    };

    // ScriptResources::archive_call_cost for an archive that is a folder: each call checks the path
    // part by part on the disk (symbolic links, devices) before it reads
    constexpr uint64_t FOLDER_ARCHIVE_CALL_COST = 2000;
    // The longest archive path a script may name, in bytes and in parts (the archive's own are
    // under 64 bytes and 5 parts): a folder archive's check of a path is a file system call a part
    constexpr std::size_t MAX_ARCHIVE_PATH = 1024;
    constexpr std::size_t MAX_ARCHIVE_PARTS = 32;

    // The archive's Lua (ScriptLibrary) in one sandboxed VM, for one game session (from a new game
    // or a load to its end; ScriptSession makes it when first needed): its listed modules' top
    // levels run as it starts, then it is called on a view of the game (world::World) for Lua
    // conditions and hooks. Globals, module state and tables persist across calls and rooms; they
    // aren't saved with the game, and aren't rolled back when a call faults (only its writes to the
    // world are). Each call runs under a budget of instructions that charges work done in C too, and
    // the VM under a memory cap (docs/lua_api.md, Limits), so a runaway mod halts with a logged
    // fault rather than freezing the game. Scripts get standard Lua 5.4 but io, files and the
    // process (docs/lua_api.md, The language); their results aren't promised to be the same on
    // every platform. The original game runs no Lua.
    class ScriptHost
    {
    public:
        using Options = ScriptHostOptions;
        // The engine's log: each message is passed as it comes (the scripts' within limits.log, the
        // host's own once)
        using Log = std::function<void(const std::string&)>;
        // Opens the sandbox and runs library's modules' top levels, in order, each under
        // limits.load: a module whose top level fails is logged and marked failed (require raises
        // it), the others still load. Throws ScriptError only if the VM can't start (within
        // limits.memory, or the library's api is outside this engine's).
        ScriptHost(std::shared_ptr<const ScriptLibrary> library, Log log, ScriptResources resources = {},
                   Options options = {});
        ~ScriptHost();
        ScriptHost(const ScriptHost&) = delete;
        ScriptHost& operator=(const ScriptHost&) = delete;

        const ScriptLibrary& GetLibrary() const;

        // A compiled function, the host's
        struct FunctionRef
        {
            int ref = 0;
        };
        // A condition's body (the Lua: text of the condition file where, the body of
        // function(self)) compiled once and kept by where; id its condition id (limits.conditions).
        // Throws ScriptError (though CheckLuaCondition accepted the text when the archive opened);
        // also if where was compiled with another text.
        FunctionRef Condition(std::string_view where, std::string_view text, std::optional<uint8_t> id = std::nullopt);
        // A lua: room action's body (rooms/room_actions.yaml's entry where: the body of
        // function(room, original_room)) compiled once and kept by where. name is its short name
        // ("room_actions.yaml: entry 3 (room Room601)"; where's file part if empty), which its
        // messages give: "<name> (Lua) line 2: ...", cut short to fit Lua's chunk names. Throws
        // ScriptError (a syntax error, its line the text's: where "<name> (Lua)"), as Condition.
        FunctionRef RoomAction(std::string_view where, std::string_view text, std::string_view name = {});

        struct Outcome
        {
            enum class Kind : uint8_t
            {
                MET,
                NOT_MET,
                FAULT,       // an error, the budget, the memory, or a result that isn't a boolean
                UNSUPPORTED, // it read state the world doesn't keep (missing)
            };
            Kind kind = Kind::NOT_MET;
            std::string message;       // FAULT, UNSUPPORTED: "Condition200.yaml (Lua) line 2: ...", at most 4096 bytes
            std::string traceback;     // FAULT: Lua's stack traceback where it raised (may be empty)
            uint32_t missing = 0;      // UNSUPPORTED: the world::Feature bits
            uint64_t instructions = 0; // VM instructions the call ran, with its charges
        };
        // fn(self) on world, self a body (world::PLAYER or a slot). A FAULT or UNSUPPORTED call's
        // writes are rolled back (world.RollBack of the world.Mark taken before it); its Lua state
        // (globals, tables) is kept. Its budget: limits.conditions.<id>, else limits.instructions,
        // but no more than what is left of the frame's total (limits.dispatch, shared with the
        // frame's hooks, from BeginFrame): once that is spent the call isn't made, and one stopped
        // by the total rather than its own limit is rolled back; either is NOT_MET (its entity
        // waits, and tries again next frame). Never throws.
        Outcome CallCondition(FunctionRef fn, world::World& world, int self);

        // Whether a script registered a function for hook (events.on)
        bool HasHook(std::string_view hook) const;
        // Each function registered for hook, in registration order, on world with args, each in its
        // own call (limits.hooks.<hook>, else limits.instructions, but no more than what is left of
        // limits.dispatch, the frame's total, shared with its Lua conditions: once it is spent the
        // rest aren't called). The frame hook shares the frame's total; the others (session_start,
        // room_load, room_leave: events that don't come again) each have a whole limits.dispatch
        // of their own, then count what they ran to the frame's. One that fails has its writes
        // rolled back, is logged once and is unregistered, unless what stopped it was the total.
        // Never throws.
        struct HookResult
        {
            int called = 0;
            std::vector<Outcome> faults;
        };
        HookResult CallHook(std::string_view hook, world::World& world, std::span<const int64_t> args = {});
        // A lua: room action (RoomAction's) called on world with args (room, original_room), as one
        // of room_spawn's functions: its budget limits.hooks.room_spawn, else limits.instructions,
        // but no more than what is left of the dispatch's total. MET when it ran to its end; FAULT
        // or UNSUPPORTED when it failed (its writes rolled back); NOT_MET, its writes rolled back
        // too, when the total was spent before it or stopped it (message: why). Never throws.
        Outcome CallRoomAction(FunctionRef fn, world::World& world, std::span<const int64_t> args);
        // The calls of one event that doesn't come again, dispatched together (a room load's lua:
        // room actions and its room_spawn hook): between BeginOneShot and EndOneShot they share a
        // whole limits.dispatch of their own, which the frame's conditions can't have spent (as each
        // one-shot hook's CallHook has: one inside shares this one), and what they ran then counts
        // to the frame's total. Nests.
        void BeginOneShot();
        void EndOneShot();

        // A game frame begins: its total of instructions (limits.dispatch, for its Lua conditions and
        // hooks together) starts afresh; and the scripts' log rate (limits.log.per_second) counts 60
        // frames to a second. A frame that runs out of the total is logged once for each overrun
        // (frames that run out with less than a second of frames between them).
        void BeginFrame();

        // The bytes the VM and the host's copies for it hold
        std::size_t MemoryInUse() const;
        // The modules whose top level failed, with why
        std::vector<std::pair<std::string, std::string>> FailedModules() const;
        // The last call's reads and writes (Options::record)
        const std::vector<std::string>& LastRecord() const;
        // How many hosts this process has made, and has now (tests: a stock archive makes none)
        static uint64_t Constructed();
        static uint64_t Alive();

        struct Impl;

    private:
        // (room_action: a room action's chunk name, RoomActionChunkName's; none for a condition)
        FunctionRef Compile(std::string_view where, std::string_view text, std::optional<uint8_t> id,
                            const std::optional<std::string>& room_action);
        std::unique_ptr<Impl> impl;
    };

    // ScriptHost's BeginOneShot to EndOneShot as a scope (nothing without a host)
    class OneShotDispatch
    {
    public:
        explicit OneShotDispatch(ScriptHost* host) : host(host)
        {
            if (host)
            {
                host->BeginOneShot();
            }
        }
        ~OneShotDispatch()
        {
            if (host)
            {
                host->EndOneShot();
            }
        }
        OneShotDispatch(const OneShotDispatch&) = delete;
        OneShotDispatch& operator=(const OneShotDispatch&) = delete;

    private:
        ScriptHost* host;
    };

    // The game session's host, made when first needed (docs/lua_api.md, State and lifetime): at the
    // session's first frame if the library has modules (Start), else at the first Lua condition
    // call; never when the archive has no user Lua. A host that couldn't start isn't tried again:
    // every Lua call then faults with Error(). Held by the session through a pointer (it moves).
    class ScriptSession
    {
    public:
        ScriptSession(std::shared_ptr<const ScriptLibrary> library, ScriptHost::Log log, ScriptResources resources = {},
                      ScriptHostOptions options = {});
        ~ScriptSession();
        ScriptSession(const ScriptSession&) = delete;
        ScriptSession& operator=(const ScriptSession&) = delete;

        // The host, made now if it isn't yet; nullptr if it couldn't start (Error())
        ScriptHost* Get();
        // The host if it has been made
        ScriptHost* Peek() const { return host.get(); }
        // Whether the session's first frame makes the host (the library lists modules)
        bool StartsAtFirstFrame() const;
        // Why the host couldn't start ("" if it hasn't failed)
        const std::string& Error() const { return error; }
        // A new game or a load: the host destroyed (pending finalizers run under the budget); the
        // next need makes a fresh one, the modules' top levels run again
        void Restart();
        const ScriptLibrary& GetLibrary() const { return *library; }

    private:
        std::shared_ptr<const ScriptLibrary> library;
        ScriptHost::Log log;
        ScriptResources resources;
        ScriptHostOptions options;
        std::unique_ptr<ScriptHost> host;
        bool tried = false;
        std::string error;
    };
}

#endif // _SCRIPT_HOST_H_
