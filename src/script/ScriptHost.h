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
    // every platform. The original game's only Lua is its stock enemy AI (API 10: the canonical
    // bodies, entities/enemy_ai/), which runs in this VM on the engine's own budget.
    // (API 10) How deep enemy AI calls and the ticks inside them nest ($2B's B routine, and OnTick,
    // inside an AI's OnTick): deeper, the game's stack would overflow; the call is refused
    constexpr int MAX_AI_DEPTH = 16;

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
                HELD,        // an enemy AI's tick whose on_tick a cutscene or a text holds (CallAi, ResumeAi)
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

        // (API 10) The enemy AI (docs/lua_api.md, Enemy AI): whether routine is defined (its body
        // loaded: a stock body, an edited one, or a module's ai.define), and whether it is a stock
        // body's
        bool HasAi(std::string_view routine) const;
        bool IsStockAi(std::string_view routine) const;
        // routine's tick (each frame, in the entity's place in UpdateEntities: RunEnemyAI) or its reset
        // (the behaviour command $2B's B routine) on world, self the entity's slot. MET when it ran
        // (a routine without a reset runs nothing); FAULT or UNSUPPORTED when it failed (its writes
        // rolled back: the world's Mark and RollBack), or nested more than MAX_AI_DEPTH deep; NOT_MET
        // (message: why) when a mod's routine found the frame's total spent, or ran out of it
        // (rolled back). A stock body's call runs on the engine's budget (STOCK_AI_INSTRUCTIONS,
        // outside the frame's total and the player's ceiling); a mod's (an edited body, a module's
        // ai.define) under limits.ai, within the frame's total. A call may run inside another (its
        // kit's OnTick reaching $2B): its own budget, the outer one's world given back after. Never
        // throws.
        //   A tick runs on a thread of the host's own (scripts never see it: coroutine.running gives
        // the main one there, coroutine.yield raises as on it), so that its e:on_tick() can wait: HELD
        // when the script's tick it ran is held by a cutscene or a text (World::OnTickHeld). What it
        // wrote stays (the player sees it), and ResumeAi goes on with it, once. One never resumed (its
        // room left) is let go at the next tick.
        enum class AiEntry : uint8_t
        {
            TICK,
            RESET,
        };
        Outcome CallAi(std::string_view routine, AiEntry entry, world::World& world, int self);
        // The held tick goes on from its e:on_tick(), which returns, up to its end (MET) or its next hold
        // (HELD): on world, on what its budget has left (the tick's in all), a mod's within a dispatch
        // of its own (as a body's segment), so that other Lua of the frame can't have spent it. FAULT,
        // UNSUPPORTED: what it wrote from here on is rolled back, the tick over. NOT_MET (message: why):
        // the frame's total stopped it (rolled back, over), or no tick is held. Never throws.
        Outcome ResumeAi(world::World& world);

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
        // (API 5) An item's Lua pass (items/use/ItemNNN.yaml's Pre: or Post: Lua:, the body of
        // function(item), item the item.* table, its id item.id) compiled once and kept by where
        // ("items/use/Item052.yaml Pre"). Throws ScriptError, as Condition.
        FunctionRef ItemPass(std::string_view where, std::string_view text);
        // What an item pass's item.* calls asked for, in order: its consumes (made at once, through
        // world::World::TakeItem: their frames are the runner's), texts (printed after the call, in
        // order, each waiting for its prompt) and its exit
        struct ItemCall
        {
            uint8_t item = 0;
            bool pre = true;
            struct Effect
            {
                enum class Kind : uint8_t { CONSUME, MESSAGE, SAY };
                Kind kind = Kind::CONSUME;
                int64_t value = 0;
                std::string text;
            };
            std::vector<Effect> effects;
            enum class Exit : uint8_t { SUCCEED, POST, FAIL };
            Exit exit = Exit::SUCCEED; // returning without one is succeed
        };
        // (An item pass runs as a body: StartBody with BodyKind::ITEM, its ItemCall in BodyInfo)
        // (API 12) Bodies run as coroutines (docs/lua_api.md, Lua cutscenes): a cutscene's Lua: body
        // (cutscenes/CutsceneNNN.yaml) and an item's Lua pass (which may now wait: cutscene.wait). The engine resumes a body once it
        // has done what the body's last segment asked for (its yield: a wait, a dialogue, a fade, a
        // room load...): each segment, from one resume to the next yield or the end, is one call, all
        // or nothing (its writes rolled back if it fails; the writes of the segments before it stay,
        // the player has seen them). Its budget: limits.cutscenes.<id> (a cutscene's),
        // limits.items.<id> (an item pass's), else limits.instructions; each segment is a dispatch of its own (a whole limits.dispatch,
        // then counted to the frame's total, as a one-shot hook's), and one the total stops faults:
        // a body can't be run again from its yield.
        enum class BodyKind : uint8_t
        {
            CUTSCENE,
            ITEM,
        };
        // A cutscene body (the body of function(), its chunk named after where:
        // "cutscenes/Cutscene274.yaml" is "Cutscene274.yaml (Lua)"), compiled once and kept by where.
        // Throws ScriptError (a syntax error, its line the text's), as Condition.
        FunctionRef CutsceneBody(std::string_view where, std::string_view text);
        // What a body is: its kind, its id (the cutscene's, the item's), the entity it runs for
        // (cutscene.self: a slot, or none off the behaviour path), and an item pass's ItemCall (its
        // item.* calls: the caller's, kept as long as the body)
        struct BodyInfo
        {
            BodyKind kind = BodyKind::CUTSCENE;
            int64_t id = 0;
            std::optional<int> self;
            ItemCall* item = nullptr;
        };
        // What one segment asked for: its non-blocking calls' effects, in order (the engine's to do
        // as the segment ends), then what it ended on (its yield, or the body's end)
        struct BodyCall
        {
            struct Effect
            {
                enum class Kind : uint8_t
                {
                    REDRAW, // cutscene.redraw(): LoadSprites
                    FRIDAY, // cutscene.friday{current = a, next = b}: (-1: not written)
                };
                Kind kind = Kind::REDRAW;
                int64_t a = 0;
                int64_t b = 0;
            };
            struct Request
            {
                enum class Kind : uint8_t
                {
                    END,       // the body returned (abandoned: cutscene.abandon())
                    WAIT,      // value frames (cutscene.wait; cutscene.wait_until's 1 a test)
                    DIALOGUE,  // cutscene.dialogue(value): resumed with its Yes/No
                    SAY,       // cutscene.say(text): resumed once it's answered (flag: (API 15) {keep = true})
                    FADE,      // cutscene.fade{out = text} (in: flag)
                    LOAD_ROOM, // cutscene.load_room{...} (fields: room, original_room, x, y; text: display)
                    RUN,       // cutscene.run(value)
                };
                Kind kind = Kind::END;
                int64_t value = 0;
                std::string text;
                bool flag = false; // END: abandoned; FADE: in
                std::vector<std::pair<std::string, int64_t>> fields;
            };
            std::vector<Effect> effects;
            Request request;
        };
        // Makes fn's coroutine (nothing of it runs yet): its id, or 0 if the VM has no room for it
        int StartBody(FunctionRef fn, const BodyInfo& info);
        // Runs body's next segment on world: MET when it ran (call.request says what it asked for, or
        // END), FAULT or UNSUPPORTED when it failed (its writes rolled back; the body is over: EndBody
        // it). answer: what the last request gives back (DIALOGUE's Yes/No). Never throws.
        Outcome ResumeBody(int body, world::World& world, BodyCall& call, std::optional<bool> answer = std::nullopt);
        // The body dropped (ended, failed, or its run lost): its coroutine let go
        void EndBody(int body);
        // The frames a body of kind may wait in all (limits.cutscene_frames, item_frames: nullopt
        // unlimited)
        Limit BodyFrames(BodyKind kind) const;
        // cutscene.start(id)'s requests since the engine last took them (the next ACTION point runs
        // them, in order; a failed call's are undone with it), and what cutscene.running reads (the
        // engine's: the cutscene running, if any)
        std::vector<int64_t> TakeStartedCutscenes();
        void SetRunningCutscene(std::optional<int64_t> id);
        // (API 15) The cutscene dialogues the archive has (dialogue/cutscene_dialogue.yaml's table:
        // cutscene.dialogue refuses an id past it), none when not known (0 to $FFFF then)
        void SetCutsceneDialogues(std::optional<int64_t> count);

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
