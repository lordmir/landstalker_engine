#ifndef _SCRIPT_LIBRARY_H_
#define _SCRIPT_LIBRARY_H_

#include "world/World.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// The archive's Lua (lua/: docs/lua_api.md, docs/assets_format.md): engine-only logic the game
// keeps as 68000 code or doesn't have at all (custom conditions and hooks now; custom commands,
// cutscenes, shops and room actions later), and mods, run in a sandboxed VM (ScriptHost) on a
// view of the game (world::World); and (API 10) the stock enemy AI's bodies (entities/enemy_ai/),
// which run in the same VM. Never written to a ROM or the disassembly. The original game runs no mod
// Lua: an archive without user Lua starts the VM at its first enemy AI tick, for the stock bodies.
namespace script
{
    // The API this engine has (docs/lua_api.md's changes list): lua.yaml's api may not exceed it.
    // Level 1 (the integer-only draft, never released) is read as level 2, and an archive asking for
    // an earlier level than this engine's gets its language and API.
    constexpr int API_LEVEL = 15;
    // The most problems one ScriptError lists (bounds a load message: not behaviour)
    constexpr std::size_t MAX_PROBLEMS = 50;

    // The hooks a script may register (events.on): the session's start (after the modules load,
    // with a world), each room's load (after its entities spawn, before their behaviours run) and
    // leave, each game frame (after the entities' behaviours), and (API 3) each room's entities as
    // they spawn (after the room actions, before the flag tables: room_spawn)
    // (API 5) each item use, observe-only: item_use after the menu's part (item, result: the
    // item.* result codes) and item_post_use after the post-use pass (item); (API 7) each hit the
    // player takes, observe-only: player_hit after :42's ProcessPlayerDamage (damage, strength,
    // code, attacker, died); (API 8) the faint, observe-only: player_death as the collapse starts
    // (cause), faint_end at its end's branch (branch), revive as the revive ends (item, healed),
    // game_over as its wait ends
    // (API 10) each enemy AI tick, observe-only: enemy_tick after an entity's AI routine has run its
    // tick (slot)
    // (API 12) the cutscenes and the dialogue scripts, observe-only: cutscene as one starts (id, the
    // caller's slot or -1), cutscene_end as it ends (id, abandoned), dialogue as a script entry
    // starts (kind 0 talk, 1 sign, 2 shop, 3 GainItem; the character, room or item), talk
    // (character, slot, entity), sign (character, slot) and shop (event, item, room) with it
    constexpr std::array<std::string_view, 19> HOOK_NAMES = {"session_start", "room_spawn", "room_load",     "room_leave",
                                                             "frame",         "item_use",   "item_post_use", "player_hit",
                                                             "player_death",  "faint_end",  "revive",        "game_over",
                                                             "enemy_tick",    "cutscene",   "cutscene_end",  "dialogue",
                                                             "talk",          "sign",       "shop"};
    // HOOK_NAMES for messages
    constexpr const char* HOOK_LIST = "session_start, room_spawn, room_load, room_leave, frame, item_use, item_post_use, player_hit, "
                                      "player_death, faint_end, revive, game_over, enemy_tick, cutscene, cutscene_end, dialogue, "
                                      "talk, sign, shop";

    // A limit: a count, or nullopt for unlimited
    using Limit = std::optional<uint64_t>;

    // lua/ as the archive has it (src/assets/ScriptFiles.h reads it from lua/lua.yaml)
    struct ScriptLibrary
    {
        // What the scripts may use (lua.yaml's limits: docs/lua_api.md, Limits), each nullopt for
        // unlimited. The defaults are generous: a runaway mod halts its entity (or loses its hook)
        // with a logged error rather than freezing the game.
        struct Limits
        {
            // VM instructions (and their work in C) one call may run (a Lua condition, a hook)
            Limit instructions = 10000000;
            // The instructions all of one frame's calls may run together (from
            // ScriptHost::BeginFrame: its Lua conditions, every entity's, and its frame hook's
            // functions, each call within its own limit too): bounds a frame's time however many
            // entities wait on a Lua condition and whatever functions are registered. Each dispatch
            // of a one-shot hook (session_start, room_load, room_leave) has a whole total of its own,
            // then counts to the frame's.
            Limit dispatch = 20000000;
            // Each module's top level, at the session's start or when first required
            Limit load = 100000000;
            // The bytes the session's Lua heap and the host's copies made for it may hold
            Limit memory = 0x10000000;
            // The mod's storage area: bytes and files
            Limit storage_bytes = 0x1000000;
            Limit storage_files = 4096;
            // A log message's bytes, the messages one call may log, and the messages a second (60
            // game frames) all calls together may log
            Limit log_bytes = 4096;
            Limit log_messages = 200;
            Limit log_per_second = 1000;
            // Per Lua condition id, and per hook name: their calls' instructions
            std::map<uint8_t, Limit> conditions;
            std::map<std::string, Limit, std::less<>> hooks;
            // Per item id: its Lua passes' instructions, each call (the item-use design's budget)
            std::map<uint8_t, Limit> items;
            // (API 10) An enemy AI routine's call (its tick or reset) when it is a mod's: one a lua/
            // module defines, or an edited entities/enemy_ai/<Routine>.lua (a stock body runs on the
            // engine's own budget, STOCK_AI_INSTRUCTIONS, which no limit here reaches). Unset:
            // limits.instructions'
            std::optional<Limit> ai;
            // (API 12) The bodies run as coroutines (ScriptHost::StartBody): each segment's
            // instructions (between two waits) per Lua cutscene id (unset: limits.instructions; an
            // item pass's: limits.items'), and the frames a body may wait in all (its cutscene.wait
            // and wait_until frames: a box waiting for the player's button isn't counted), per kind
            std::map<uint16_t, Limit> cutscenes;
            Limit cutscene_frames = 36000;
            Limit item_frames = 36000;
        };
        // A module: "lib.cells", from "lua/lib/cells.lua"
        struct Module
        {
            std::string name, path, text;
        };
        // A value the scripts keep in the game state (vars.<name>), by its key "lua.<name>"
        struct Variable
        {
            enum class Type : uint8_t { BOOL, U8, U16, U32, I8, I16, I32, F64 };
            std::string name;
            Type type = Type::U8;
            world::Lifetime lifetime = world::Lifetime::SESSION;
            // The value as the game state keeps it: an integer, or an F64's bit pattern
            int64_t initial = 0;
        };
        int api = 0;
        // The mod's id (lua.yaml's id): names its storage area; empty for none
        std::string id;
        Limits limits;
        // The modules loaded as the session starts, in lua.yaml's order (others load on require)
        std::vector<Module> modules;
        std::vector<Variable> variables; // lua.yaml's order
        // state/flag_names.yaml's, for flag("NAME")
        std::map<std::string, uint16_t, std::less<>> flag_names;
        // The archive's release, its manifest.yaml's source region ("USA", "Japanese"...: engine.release), empty if unknown
        std::string release;
        // (API 10) The enemy AI's Lua (entities/enemy_ai/: docs/lua_api.md, Enemy AI), in load order
        // (ai_common first): each module's body as the archive has it, whether that is
        // liblandstalker's canonical body (stock: it runs on the engine's budget; else it is a mod's,
        // under limits.ai, and ai.stock runs the canonical one), the canonical text, and its values (P:
        // entities/enemy_ai/<Module>.yaml's, by their dotted names, in its order). Their names are
        // the stock routines': a lua/ module can't ai.define one (an edited <Routine>.lua replaces it)
        struct AiBody
        {
            std::string name;
            std::string path;
            std::string text;
            bool stock = true;
            std::string canonical;
            std::vector<std::pair<std::string, int64_t>> params;
        };
        std::vector<AiBody> ai_bodies;
        // Why the archive's enemy AI bodies can't be read ("" if they could): then ai_bodies is
        // empty and the entities whose AI they are stand (logged once)
        std::string ai_error;

        const Variable* FindVariable(std::string_view name) const;
    };
    // The player's ceiling over the limits a mod's lua.yaml asks for (docs/lua_api.md, The
    // player's ceiling): the engine's settings (a settings file, command-line options, the web
    // page's address), never the archive's. Each nullopt for unlimited (the player lifts it). A
    // limit asked for above its ceiling, or unlimited under a ceiling, is the ceiling. The defaults
    // are generous, ten to sixteen times lua.yaml's own (memory four times: 1 GiB, which the web
    // build's 2 GiB heap still holds), so a mod may raise its limits that far without the player.
    // instructions also bounds each of limits.conditions, limits.hooks and limits.items: they are a call's
    // instructions too.
    struct Ceiling
    {
        Limit instructions = 100000000;
        Limit dispatch = 200000000;
        Limit load = 1000000000;
        Limit memory = 0x40000000; // 1 GiB
        Limit storage_bytes = 0x10000000; // 256 MiB
        Limit storage_files = 65536;
        Limit log_bytes = 65536;
        Limit log_messages = 2000;
        Limit log_per_second = 10000;
        // (API 12) The frames a body may wait in all (limits.cutscene_frames and item_frames each):
        // an hour
        Limit frames = 216000;
    };
    // The settings' names of the ceiling's limits ("instructions", "storage.bytes", "log.per_second"),
    // each with its member, in lua.yaml's order (limit null: a ceiling over several of lua.yaml's
    // limits, as frames over limits.cutscene_frames and item_frames)
    struct CeilingKey
    {
        std::string_view name;
        Limit Ceiling::*ceiling;
        Limit ScriptLibrary::Limits::*limit;
    };
    constexpr CeilingKey CEILING_KEYS[] = {
        {"instructions", &Ceiling::instructions, &ScriptLibrary::Limits::instructions},
        {"dispatch", &Ceiling::dispatch, &ScriptLibrary::Limits::dispatch},
        {"load", &Ceiling::load, &ScriptLibrary::Limits::load},
        {"memory", &Ceiling::memory, &ScriptLibrary::Limits::memory},
        {"log.bytes", &Ceiling::log_bytes, &ScriptLibrary::Limits::log_bytes},
        {"log.messages", &Ceiling::log_messages, &ScriptLibrary::Limits::log_messages},
        {"log.per_second", &Ceiling::log_per_second, &ScriptLibrary::Limits::log_per_second},
        {"storage.bytes", &Ceiling::storage_bytes, &ScriptLibrary::Limits::storage_bytes},
        {"storage.files", &Ceiling::storage_files, &ScriptLibrary::Limits::storage_files},
        {"frames", &Ceiling::frames, nullptr},
    };
    // limits each clamped to ceiling's (limits.conditions', limits.hooks', limits.items',
    // limits.cutscenes' to its instructions, the frames limits to its frames):
    // a message for each limit clamped, naming lua.yaml's key, what it asked for (or the default,
    // if it asked for nothing) and the ceiling ("Lua: limits.memory is unlimited (lua.yaml's, or its
    // default), above the player's ceiling of 1073741824 (memory): it is 1073741824")
    std::vector<std::string> ApplyCeiling(ScriptLibrary::Limits& limits, const Ceiling& ceiling);
    // A message for each of ceiling's limits above its default (Ceiling{}), or lifted: the player's
    // settings did that, or a link to the web page with ?lua-limit= did ("Lua: the player's
    // settings raise the ceiling of memory (lua.yaml's limits.memory) from 1073741824 to
    // unlimited")
    std::vector<std::string> RaisedCeilings(const Ceiling& ceiling);

    // A variable type's name in lua.yaml ("u8"), its range (an integer type's), and the type of a name
    std::string_view TypeName(ScriptLibrary::Variable::Type type);
    bool TypeRange(ScriptLibrary::Variable::Type type, int64_t& minimum, int64_t& maximum);
    bool FindType(std::string_view name, ScriptLibrary::Variable::Type& type);
    // An F64 variable's value as the game state keeps it (its bit pattern), and back
    int64_t FloatBits(double value);
    double BitsFloat(int64_t bits);
    // The key a variable's value has in the game state's values ("lua.<name>")
    std::string VariableKey(std::string_view name);
    // Names later API levels plan to add as globals (docs/lua_api.md, Reserved names). Advisory:
    // nothing is refused for them (a mod's own global of the name shadows the API's for its own
    // scripts, and the engine never looks a global up); archive_check warns of a module setting one.
    constexpr std::string_view RESERVED_NAMES[] = {
        "room", "tiles", "palette", "spawn", "warp", "dialogue", "textbox", "talk", "sign", "shop",
        "church", "item", "inventory", "equipment", "sword", "combat", "enemy", "ai", "cutscene", "wait",
        "effect", "fade", "screen", "camera", "music", "input", "pad", "menu", "debug_menu", "save", "ui",
        "hud", "sprite"};
    // Why name can't be a variable's, or "" if it can: it must be a Lua identifier and not a keyword
    // (variables live in vars.<name>, their own namespace)
    std::string VariableNameProblem(std::string_view name);

    // A problem in a script, where it is: "lua/lib/cells.lua", line 12 (0: no line)
    struct Problem
    {
        std::string where;
        int line = 0;
        std::string message;
        // "lua/lib/cells.lua line 12: message"
        std::string Text() const;
    };
    // Scripts that can't be loaded: each problem (what() has one a line)
    struct ScriptError : std::runtime_error
    {
        explicit ScriptError(std::vector<Problem> problems);
        std::vector<Problem> problems;
    };

    // The library's own checks (no script runs): api 1 to API_LEVEL; variable names, types and
    // initial values; no module or variable twice; hook limits naming hooks; then every listed
    // module compiled (a syntax error, with its line), within limits.memory under ceiling's (the
    // archive is read before the player's settings: the default ceiling's). Throws ScriptError
    // with every problem (up to MAX_PROBLEMS).
    void Check(const ScriptLibrary& library, const Ceiling& ceiling = {});
    // A Lua condition's text (Condition<NNN>.yaml's Lua:, the body of function(self)) and where it
    // is, for messages ("entities/behaviours/conditions/Condition200.yaml")
    struct ConditionText
    {
        std::string where;
        std::string text;
    };
    // Lua conditions' texts compiled (as a host compiles them: "local self = ... " + text; nothing
    // runs), for the condition reader's refusals: their problems (each naming its condition's
    // where), in the conditions' order; none if every one compiles. One parse-only Lua state for
    // them all, within limits.memory under ceiling's (as Check).
    std::vector<Problem> CheckLuaConditions(const ScriptLibrary& library, std::span<const ConditionText> conditions,
                                            const Ceiling& ceiling = {});
    // One condition's (CheckLuaConditions)
    std::vector<Problem> CheckLuaCondition(const ScriptLibrary& library, std::string_view where, std::string_view text,
                                           const Ceiling& ceiling = {});
    // A lua: room action's text (rooms/room_actions.yaml's, the body of function(room,
    // original_room)), where it is for messages, and its chunk's name (RoomAct::Entry::name)
    struct RoomActionText
    {
        std::string where;
        std::string name;
        std::string text;
    };
    // lua: room actions' texts compiled as the host compiles them (ScriptHost::RoomAction; nothing
    // runs), for the room actions' refusal as the archive opens: their problems (each naming its
    // entry's where), in the chain's order; none if every one compiles. One parse-only Lua state
    // for them all, within limits.memory under ceiling's (as Check).
    std::vector<Problem> CheckLuaRoomActions(const ScriptLibrary& library, std::span<const RoomActionText> actions,
                                             const Ceiling& ceiling = {});
    // A Lua text compiled (nothing runs): its problems, under where (archive_check's look at the
    // archive's other lua/ files)
    std::vector<Problem> CheckChunk(std::string_view where, std::string_view text);
}

#endif // _SCRIPT_LIBRARY_H_
