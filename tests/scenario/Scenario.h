#ifndef _TESTS_SCENARIO_SCENARIO_H_
#define _TESTS_SCENARIO_SCENARIO_H_

// A scenario file (scenarios/*.yaml, design §9.4): a room of the user's archive, changed as the
// scenario says, the player placed in it, and the joypad for each frame; what the engine's trace
// must show (expect), which the model's must show too (scenario_test checks both); and how the
// reference model runs it. Read with yaml-cpp.
//
//   id: A-S2                          # the snapshot's name (snapshot.py writes <id>.txt)
//   name: A crate on the head (without behaviours)
//   releases: [US]                    # each needs --archive RELEASE=...; the model's Config by
//                                     # release (EUR, DE and FR are US's)
//   archive: LONG                     # optional: the archive's name, if not the release's
//   room: 22
//   player: {x: 552, y: 616, z: 16, facing: SW}   # centre in sixteenths, z
//   entities:                         # optional: by 1-based slot, fields to change; or inject one
//     - {slot: 1, z: 96, behaviour: 1}
//     - {inject: {type: 22, x: 456, y: 536, z: 31, facing: NE, speed: 0, flags: {no_gravity: true}}}
//   cells:                            # optional: heightmap words, map space
//     - {x: 34, y: 35, word: 0x0200}
//   frames: 16                        # the trace ends sooner at a room change
//   input:                            # runs of frames; buttons up/down/left/right/a/b/c; the last
//     - {frames: 3, buttons: []}      # run lasts to the end
//     - {frames: 1, buttons: [b]}
//     - {frames: 12, buttons: [down, right]}
//   behaviours: run                   # optional: the entities' behaviour scripts run (gameloop.asm:37
//                                     # UpdateEntities, the default), or frozen: :37 is skipped, the
//                                     # rest of the frame as it is (RoomSession::SetBehavioursFrozen)
//   run_from: 30                      # optional, with run: frozen before this frame, run from it on
//   enter: debug                      # optional: how the engine enters the room (RoomSession::
//                                     # EnterMode): game (the default: LoadRoom_0's bookkeeping on
//                                     # the state), or debug (Page Up and Down's browse: the
//                                     # scratch flags cleared, not the story's bookkeeping)
//   arrival: pit                      # optional: the player comes in as a room change brings them,
//                                     # from the player's x/y/z (where they were in the room left):
//                                     # pit, down a pit (LoadRoom_0's mode 1: SetPlayerArrivalZ,
//                                     # then InitSprites; RoomSession::Enter with a FALL); none (the
//                                     # default): standing at the player's z
//   seed: 0x1234                      # optional: g_RNG as frame 0 starts (default 0), both sides
//   previous_room: 810                # optional, with previous_music: the room the player was in
//   previous_music: 0x1D              # before (the engine enters it first, at its start, in a game
//                                     # load) and the track it played, which must be the engine's
//                                     # then: g_BGM as this room's actions read it, the model's input
//                                     # (LoadRoomMusic runs after them). Without them both read 0
//   original_room: 630                # optional: g_OriginalRoom as the room loads, both sides
//                                     # (default the room: entered by its own name)
//   pad2: 0xE0                        # optional: the second pad held from the load on
//                                     # (g_Controller2State), the model's alone: the engine never
//                                     # holds it (decisions: no second pad)
//   playback: 0x00FE                  # optional: g_ControllerPlayback as the room loads, the
//                                     # model's alone: the engine's load starts none (it skips the
//                                     # intro, whose input lock is $00FE). With pad2 or playback the
//                                     # two sides load different rooms: their traces aren't
//                                     # compared, and an expectation is one side's (side:)
//   room_actions: false               # optional: the room loads without its room actions on both
//                                     # sides (rooms/room_actions.yaml, the ROM's chain): a load the
//                                     # game never makes, for a scenario about something else in a
//                                     # room whose actions take away the sprites it uses
//   flags: [0x139, 0x127]             # optional: the game's flags set in the new game before the
//                                     # room loads (its tile swaps and the scripts read them); the
//                                     # model takes g_Flags as the engine's state has it then
//   items: {0x1D: 1}                  # optional: items carried in the new game (id: count; 0: carried
//                                     # once and used up) before the room loads; the model takes
//                                     # g_Inventory as the engine's state has it then
//   health: 0x100                     # optional: the player's health in the new game (else its
//                                     # own), both sides (a goddess statue heals only below the
//                                     # maximum)
//   flag_events:                      # optional: flags set or cleared before a frame's tick, on both
//     - {frame: 10, set: [8], clear: []}   # sides, standing in for what sets them in the game (a
//                                     # cutscene, WaitForCondition's AI): not in that frame's flags
//   scripts:                          # optional: behaviour scripts in place of the archive's, by
//     14: [Jump, {MoveTimed: {Ticks: 32}}]   # index, as entities/behaviours/ writes them (the
//                                     # engine reads them from the archive, the model from
//                                     # snapshot.py's encoding)
//   lua:                              # optional: files under lua/ laid over the archive's (lua.yaml
//     lua.yaml: |                     # and modules), on both sides (docs/lua_api.md)
//       api: 1
//       ...
//   lua_conditions:                   # optional: Lua conditions by id, which the harness's
//     200:                            # WaitForCondition binding runs (tests/lua/LuaConditionBinding.h)
//       name: ViewProbe               # on both sides, until the condition files reach the engine (the
//       lua: |                        # WaitForCondition step); any other id stays a command the
//         return false                # engine doesn't run
//   watch:                            # optional: trace fields compared frame by frame, for expect:
//     flags: [0x3F0]                  # flag.<id> (0/1, the id as written here)
//     vars: [n]                       # var.<name> (a lua.yaml variable)
//     draw: [0, 7, 8]                 # draw.<N>: where sprite N (0 the player, else the 1-based slot)
//                                     # is drawn among these, 0 in front of the others; -1 not drawn
//                                     # (RoomSession::GetSprites). The engine's alone (model: false):
//                                     # the model doesn't project or sort sprites
//   view: {width: 640, height: 360}   # optional: the view the sprites are listed for (default the
//                                     # game's screen, 320x224: RoomSession::SetViewSize)
//   model: true                       # false: the engine alone
//   model_snapshot: A-S2              # optional: the model runs that scenario's snapshot...
//   model_slots: {20: 5}              # ...the engine's sprite 20 standing for the model's slot 5
//                                     # (sprites not named are the model's own slots; those the
//                                     # model hasn't are left out of the comparison)
//   expect:                           # on the engine's trace, from frame `from` on: equals for
//     - {field: slot5.z, from: 0, values: [47, 47, 47]}   # each frame to `to` (from by default),
//     - {field: slot5.underneath, from: 1, to: 10, equals: 0}   # or values frame by frame;
//     - {release: JP, field: pending_hit, from: 0, equals: none}   # optionally one release's only;
//     - {field: player.action, mask: 0x1000, from: 0, to: 5, equals: 0}   # mask: the bits compared
//     - {side: model, field: slot2.facing, from: 0, equals: 0xC0}   # side: engine or model, that
//                                     # side's trace alone (by default both)
//
// Fields (Fields()): frames (the trace's length, compared once), slots (the room's sprites before the
// end of the list), rng, player.<cx|cy|z|head|facing|
// action|fall_rate|jump_rate|speed|collided|underneath|floor|ground>, slot<N>.<z|z_end|fall_rate|action|underneath|
// facing|animation|frame|hflip|cx|cy|speed|no_rotate|phase|jump_rate|state_flags|interact|x|y|script|
// offset|cmd|param|stop> (N the list index: 1 the room's first entity), pending_hit (none or
// strength/slot), pending_hit.strength, pending_hit.slot, pending_hit.code, floor_event (none or its
// kind), floor_event.riding, floor_event.fall_sound, floor_event.room, floor_event.original (none
// if the change wrote none), sounds (space-separated), flags ("+313 -41"),
// tile_swaps (space-separated), heightmap_hash, map_hash, and the watched flag.<id>, var.<name> and draw.<N>. Numbers compare as
// numbers (0x0200 equals 512).
// A field from an engine hook the engine hasn't (Trace.h) reads trace::HOOK_MISSING; stop's "" reads
// "none".

#include "Trace.h"

#include <yaml-cpp/yaml.h>

#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace scenario
{
    // Joypad bits (controls.inc), as the model takes them
    constexpr uint8_t BUTTON_UP = 0x01, BUTTON_DOWN = 0x02, BUTTON_LEFT = 0x04, BUTTON_RIGHT = 0x08, BUTTON_B = 0x10,
                      BUTTON_C = 0x20, BUTTON_A = 0x40;

    struct EntityChange
    {
        int slot = 0; // 1-based; 0 for an injected entity, which goes after the room's
        std::optional<int> type, x, y, z, speed, behaviour, dialogue, palette;
        std::optional<std::string> facing; // NE, SE, SW, NW
        std::map<std::string, bool> flags;
    };

    struct CellChange
    {
        int x = 0, y = 0;
        uint16_t word = 0;
    };

    struct FlagEvent
    {
        int frame = 0;
        std::vector<int> set, clear;
    };

    struct Expect
    {
        std::optional<std::string> release;
        std::optional<std::string> side; // engine or model
        std::string field;
        int from = 0;
        std::optional<int> to;
        std::optional<long> mask;
        std::optional<std::string> equals;
        std::vector<std::string> values;
    };

    struct Scenario
    {
        std::string path;
        std::string id;
        std::string name;
        std::vector<std::string> releases;
        std::optional<std::string> archive;
        uint16_t room = 0;
        int cx = 0, cy = 0, z = 0;
        std::string facing = "NE";
        std::vector<EntityChange> entities;
        std::vector<CellChange> cells;
        int frames = 0;
        std::vector<uint8_t> pads; // One per frame
        bool behaviours = true;    // behaviours: run (else frozen)
        int run_from = 0;          // with run: the first frame the scripts run on
        uint16_t seed = 0;
        bool debug_enter = false;  // enter: debug (else game)
        std::optional<int> previous_room, previous_music;
        std::optional<int> original_room;
        uint8_t pad2 = 0;
        uint16_t playback = 0;
        bool room_actions = true;
        bool pit_arrival = false;  // arrival: pit (else none)
        std::vector<int> flags;
        std::map<int, int> items;          // item id: count
        std::optional<int> health;
        std::vector<FlagEvent> flag_events;
        std::map<int, YAML::Node> scripts;
        std::map<std::string, std::string> lua;   // lua/<path>: its text
        struct LuaCondition
        {
            std::string name, text;
        };
        std::map<int, LuaCondition> lua_conditions;
        std::vector<std::string> watch_flags;     // as written ("0x3F0")
        std::vector<std::string> watch_vars;
        std::vector<int> watch_draw;              // 0 the player, else 1-based slots
        int view_width = 320, view_height = 224;  // RoomSession::GAME_SCREEN_*
        bool model = true;
        std::optional<std::string> model_snapshot;
        std::map<int, int> model_slots;
        std::vector<Expect> expect;
    };

    inline uint8_t FacingByte(const std::string& facing)
    {
        if (facing == "NE")
        {
            return 0x00;
        }
        if (facing == "SE")
        {
            return 0x40;
        }
        if (facing == "SW")
        {
            return 0x80;
        }
        if (facing == "NW")
        {
            return 0xC0;
        }
        throw std::runtime_error("unknown facing " + facing);
    }

    inline EntityChange ReadEntityChange(const YAML::Node& node)
    {
        EntityChange change;
        static const char* const ints[] = {"type", "x", "y", "z", "speed", "behaviour", "dialogue", "palette"};
        std::optional<int>* const fields[] = {&change.type,  &change.x,        &change.y,        &change.z,
                                              &change.speed, &change.behaviour, &change.dialogue, &change.palette};
        for (const auto& entry : node)
        {
            const std::string key = entry.first.as<std::string>();
            bool known = key == "slot" || key == "facing" || key == "flags";
            for (std::size_t i = 0; i < std::size(ints); ++i)
            {
                if (key == ints[i])
                {
                    *fields[i] = entry.second.as<int>();
                    known = true;
                }
            }
            if (!known)
            {
                throw std::runtime_error("unknown entity field " + key);
            }
        }
        if (node["slot"])
        {
            change.slot = node["slot"].as<int>();
        }
        if (node["facing"])
        {
            change.facing = node["facing"].as<std::string>();
            FacingByte(*change.facing);
        }
        for (const auto& flag : node["flags"])
        {
            change.flags[flag.first.as<std::string>()] = flag.second.as<bool>();
        }
        return change;
    }

    inline uint8_t ReadButtons(const YAML::Node& list)
    {
        static const std::map<std::string, uint8_t> names = {{"up", BUTTON_UP}, {"down", BUTTON_DOWN}, {"left", BUTTON_LEFT},
                                                            {"right", BUTTON_RIGHT}, {"a", BUTTON_A}, {"b", BUTTON_B},
                                                            {"c", BUTTON_C}};
        uint8_t pad = 0;
        for (const auto& button : list)
        {
            const auto found = names.find(button.as<std::string>());
            if (found == names.end())
            {
                throw std::runtime_error("unknown button " + button.as<std::string>());
            }
            pad = static_cast<uint8_t>(pad | found->second);
        }
        return pad;
    }

    inline Scenario ReadScenario(const std::string& path)
    {
        const YAML::Node root = YAML::LoadFile(path);
        Scenario s;
        s.path = path;
        s.id = root["id"].as<std::string>();
        s.name = root["name"].as<std::string>("");
        for (const auto& release : root["releases"])
        {
            s.releases.push_back(release.as<std::string>());
        }
        if (s.releases.empty())
        {
            throw std::runtime_error(path + ": no releases");
        }
        if (root["archive"])
        {
            s.archive = root["archive"].as<std::string>();
        }
        s.room = root["room"].as<uint16_t>();
        const YAML::Node player = root["player"];
        s.cx = player["x"].as<int>();
        s.cy = player["y"].as<int>();
        s.z = player["z"].as<int>();
        s.facing = player["facing"].as<std::string>("NE");
        FacingByte(s.facing);
        for (const auto& node : root["entities"])
        {
            if (node["inject"])
            {
                s.entities.push_back(ReadEntityChange(node["inject"]));
                s.entities.back().slot = 0;
            }
            else
            {
                s.entities.push_back(ReadEntityChange(node));
                if (s.entities.back().slot < 1)
                {
                    throw std::runtime_error(path + ": an entity change needs a slot from 1, or inject");
                }
            }
        }
        for (const auto& node : root["cells"])
        {
            s.cells.push_back({node["x"].as<int>(), node["y"].as<int>(), static_cast<uint16_t>(node["word"].as<int>())});
        }
        s.frames = root["frames"].as<int>();
        uint8_t last = 0;
        for (const auto& run : root["input"])
        {
            last = ReadButtons(run["buttons"]);
            s.pads.insert(s.pads.end(), static_cast<std::size_t>(run["frames"].as<int>()), last);
        }
        s.pads.resize(static_cast<std::size_t>(s.frames), last);
        const std::string behaviours = root["behaviours"].as<std::string>("run");
        if (behaviours != "run" && behaviours != "frozen")
        {
            throw std::runtime_error(path + ": behaviours is run or frozen");
        }
        s.behaviours = behaviours == "run";
        s.run_from = root["run_from"].as<int>(0);
        if (s.run_from < 0 || (s.run_from > 0 && !s.behaviours))
        {
            throw std::runtime_error(path + ": run_from is a frame from 0, with behaviours: run");
        }
        s.seed = static_cast<uint16_t>(root["seed"].as<int>(0));
        const std::string enter = root["enter"].as<std::string>("game");
        if (enter != "game" && enter != "debug")
        {
            throw std::runtime_error(path + ": enter is game or debug");
        }
        s.debug_enter = enter == "debug";
        const std::string arrival = root["arrival"].as<std::string>("none");
        if (arrival != "none" && arrival != "pit")
        {
            throw std::runtime_error(path + ": arrival is none or pit");
        }
        s.pit_arrival = arrival == "pit";
        if (root["previous_room"].IsDefined() != root["previous_music"].IsDefined())
        {
            throw std::runtime_error(path + ": previous_room and previous_music go together");
        }
        if (root["previous_room"])
        {
            s.previous_room = root["previous_room"].as<int>();
            s.previous_music = root["previous_music"].as<int>();
            if (*s.previous_music < 0 || *s.previous_music > 0xFF)
            {
                throw std::runtime_error(path + ": previous_music is a byte");
            }
        }
        if (root["original_room"])
        {
            s.original_room = root["original_room"].as<int>();
        }
        const int pad2 = root["pad2"].as<int>(0), playback = root["playback"].as<int>(0);
        if (pad2 < 0 || pad2 > 0xFF || playback < 0 || playback > 0xFFFF)
        {
            throw std::runtime_error(path + ": pad2 is a byte, playback a word");
        }
        s.pad2 = static_cast<uint8_t>(pad2);
        s.playback = static_cast<uint16_t>(playback);
        s.room_actions = root["room_actions"].as<bool>(true);
        for (const auto& flag : root["flags"])
        {
            s.flags.push_back(flag.as<int>());
        }
        for (const auto& item : root["items"])
        {
            s.items[item.first.as<int>()] = item.second.as<int>();
        }
        if (root["health"])
        {
            s.health = root["health"].as<int>();
            if (*s.health < 0 || *s.health > 0xFFFF)
            {
                throw std::runtime_error(path + ": health is a word");
            }
        }
        for (const auto& node : root["flag_events"])
        {
            FlagEvent event;
            event.frame = node["frame"].as<int>();
            for (const auto& flag : node["set"])
            {
                event.set.push_back(flag.as<int>());
            }
            for (const auto& flag : node["clear"])
            {
                event.clear.push_back(flag.as<int>());
            }
            s.flag_events.push_back(event);
        }
        for (const auto& entry : root["scripts"])
        {
            const int index = entry.first.as<int>();
            if (index < 0 || index > 0x3FF || !entry.second.IsSequence())
            {
                throw std::runtime_error(path + ": scripts: " + std::to_string(index) + " is not a script index and list");
            }
            s.scripts[index] = entry.second;
        }
        for (const auto& entry : root["lua"])
        {
            s.lua[entry.first.as<std::string>()] = entry.second.as<std::string>();
        }
        for (const auto& entry : root["lua_conditions"])
        {
            const int id = entry.first.as<int>();
            if (id < 0 || id > 255 || !entry.second["name"] || !entry.second["lua"])
            {
                throw std::runtime_error(path + ": lua_conditions: " + std::to_string(id) + " needs an id 0-255, name and lua");
            }
            s.lua_conditions[id] = {entry.second["name"].as<std::string>(), entry.second["lua"].as<std::string>()};
        }
        // (A scenario without watch: has none: indexing the missing node would throw)
        const YAML::Node watch = root["watch"] ? root["watch"] : YAML::Node(YAML::NodeType::Map);
        for (const auto& flag : watch["flags"])
        {
            s.watch_flags.push_back(flag.as<std::string>());
        }
        for (const auto& var : watch["vars"])
        {
            s.watch_vars.push_back(var.as<std::string>());
        }
        for (const auto& sprite : watch["draw"])
        {
            s.watch_draw.push_back(sprite.as<int>());
        }
        if (root["view"])
        {
            s.view_width = root["view"]["width"].as<int>();
            s.view_height = root["view"]["height"].as<int>();
        }
        s.model = root["model"].as<bool>(true);
        if (s.model && !s.watch_draw.empty())
        {
            throw std::runtime_error(path + ": watch: draw needs model: false (the model doesn't sort sprites)");
        }
        if (root["model_snapshot"])
        {
            s.model_snapshot = root["model_snapshot"].as<std::string>();
        }
        for (const auto& entry : root["model_slots"])
        {
            s.model_slots[entry.first.as<int>()] = entry.second.as<int>();
        }
        for (const auto& node : root["expect"])
        {
            Expect e;
            if (node["release"])
            {
                e.release = node["release"].as<std::string>();
            }
            if (node["side"])
            {
                e.side = node["side"].as<std::string>();
                if (*e.side != "engine" && *e.side != "model")
                {
                    throw std::runtime_error(path + ": expect side is engine or model");
                }
            }
            e.field = node["field"].as<std::string>();
            e.from = node["from"].as<int>(0);
            if (node["to"])
            {
                e.to = node["to"].as<int>();
            }
            if (node["mask"])
            {
                e.mask = node["mask"].as<long>();
            }
            if (node["equals"])
            {
                e.equals = node["equals"].as<std::string>();
            }
            for (const auto& value : node["values"])
            {
                e.values.push_back(value.as<std::string>());
            }
            if (e.equals.has_value() == !e.values.empty())
            {
                throw std::runtime_error(path + ": expect " + e.field + " needs equals or values");
            }
            s.expect.push_back(e);
        }
        return s;
    }

    // A frame of a trace as named fields (see the top)
    inline std::map<std::string, std::string> Fields(const trace::Frame& f)
    {
        std::map<std::string, std::string> out;
        const auto num = [](int v) { return std::to_string(v); };
        const auto hook = [&](const std::optional<int>& v) { return v ? num(*v) : trace::HOOK_MISSING; };
        out["rng"] = num(f.rng);
        out["slots"] = num(static_cast<int>(f.slots.size()));
        const trace::Player& p = f.player;
        out["player.cx"] = num(p.cx);
        out["player.cy"] = num(p.cy);
        out["player.z"] = num(p.z);
        out["player.head"] = num(p.head);
        out["player.facing"] = num(p.facing);
        out["player.action"] = num(p.action);
        out["player.fall_rate"] = num(p.fall_rate);
        out["player.jump_rate"] = num(p.jump_rate);
        out["player.speed"] = num(p.speed);
        out["player.collided"] = trace::Bool(p.collided);
        out["player.underneath"] = num(p.underneath);
        out["player.floor"] = num(p.floor);
        out["player.ground"] = num(p.ground);
        for (std::size_t k = 0; k < f.slots.size(); ++k)
        {
            const trace::Slot& t = f.slots[k];
            const std::string at = "slot" + std::to_string(k + 1) + ".";
            out[at + "z"] = num(t.z);
            out[at + "z_end"] = num(t.z_end);
            out[at + "fall_rate"] = num(t.fall_rate);
            out[at + "action"] = num(t.action);
            out[at + "underneath"] = num(t.underneath);
            out[at + "facing"] = num(t.facing);
            out[at + "animation"] = num(t.pose[0]);
            out[at + "frame"] = num(t.pose[1]);
            out[at + "hflip"] = num(t.pose[2]);
            out[at + "cx"] = num(t.cx);
            out[at + "cy"] = num(t.cy);
            out[at + "speed"] = num(t.speed);
            out[at + "no_rotate"] = trace::Bool(t.no_rotate);
            out[at + "phase"] = num(t.phase);
            out[at + "jump_rate"] = num(t.jump_rate);
            out[at + "state_flags"] = num(t.state_flags);
            out[at + "interact"] = num(t.interact);
            out[at + "x"] = hook(t.x);
            out[at + "y"] = hook(t.y);
            const auto bhv = [&](int trace::Behaviour::*field)
            { return t.bhv ? num((*t.bhv).*field) : trace::HOOK_MISSING; };
            out[at + "script"] = bhv(&trace::Behaviour::script);
            out[at + "offset"] = bhv(&trace::Behaviour::offset);
            out[at + "cmd"] = bhv(&trace::Behaviour::cmd);
            out[at + "param"] = bhv(&trace::Behaviour::param);
            out[at + "stop"] = t.bhv ? (t.bhv->stop.empty() ? "none" : t.bhv->stop) : trace::HOOK_MISSING;
        }
        out["pending_hit"] = f.pending_hit ? num(f.pending_hit->strength) + "/" + num(f.pending_hit->slot) : "none";
        if (f.pending_hit)
        {
            out["pending_hit.strength"] = num(f.pending_hit->strength);
            out["pending_hit.slot"] = num(f.pending_hit->slot);
            out["pending_hit.code"] = hook(f.pending_hit->code);
        }
        out["floor_event"] = f.floor_event ? f.floor_event->kind : "none";
        if (f.floor_event)
        {
            out["floor_event.riding"] = trace::Bool(f.floor_event->riding);
            out["floor_event.fall_sound"] = trace::Bool(f.floor_event->fall_sound);
            out["floor_event.room"] = num(f.floor_event->room);
            out["floor_event.original"] = f.floor_event->original ? num(*f.floor_event->original) : "none";
        }
        std::string sounds;
        for (const std::string& sound : f.sounds)
        {
            sounds += (sounds.empty() ? "" : " ") + sound;
        }
        out["sounds"] = sounds;
        out["effects"] = trace::Join(f.effects);
        out["health"] = num(f.health);
        out["flags"] = f.flags;
        out["tile_swaps"] = trace::Join(f.tile_swaps);
        out["heightmap_hash"] = std::to_string(f.heightmap_hash);
        out["map_hash"] = std::to_string(f.map_hash);
        for (const auto& [name, value] : f.watched)
        {
            out[name] = std::to_string(value);
        }
        return out;
    }

    inline std::optional<long> Number(const std::string& text)
    {
        if (text.empty())
        {
            return std::nullopt;
        }
        std::size_t used = 0;
        try
        {
            const long value = std::stol(text, &used, 0);
            return used == text.size() ? std::optional<long>(value) : std::nullopt;
        }
        catch (const std::exception&)
        {
            return std::nullopt;
        }
    }

    // Whether an expected value matches: as numbers if both are (the got value masked, if a mask is
    // given), else as text
    inline bool Matches(const std::string& want, const std::string& got, std::optional<long> mask = std::nullopt)
    {
        const auto a = Number(want);
        const auto b = Number(got);
        if (a && b)
        {
            return *a == (mask ? (*b & *mask) : *b);
        }
        return want == got;
    }

    // Whether the two sides load the room differently: an input the engine has no way to give
    // (pad2, playback), so their traces aren't compared
    inline bool ModelOnlyLoad(const Scenario& s) { return s.pad2 != 0 || s.playback != 0; }

    // The expectations' failures on a release's trace (side's: engine or model), each a line
    inline std::vector<std::string> CheckExpectations(const Scenario& s, const std::string& release,
                                                      const std::vector<trace::Frame>& frames,
                                                      const std::string& side = "engine")
    {
        std::vector<std::string> failures;
        for (const Expect& e : s.expect)
        {
            if ((e.release && *e.release != release) || (e.side && *e.side != side))
            {
                continue;
            }
            if (e.field == "frames")
            {
                if (!Matches(e.equals.value_or(""), std::to_string(frames.size())))
                {
                    failures.push_back("frames: " + std::to_string(frames.size()) + ", expected " + e.equals.value_or(""));
                }
                continue;
            }
            const int last = e.equals ? e.to.value_or(e.from) : e.from + static_cast<int>(e.values.size()) - 1;
            for (int frame = e.from; frame <= last; ++frame)
            {
                const std::string want = e.equals ? *e.equals : e.values[static_cast<std::size_t>(frame - e.from)];
                if (frame >= static_cast<int>(frames.size()))
                {
                    failures.push_back(e.field + " at frame " + std::to_string(frame) + ": the trace ended at frame " +
                                       std::to_string(frames.size()));
                    break;
                }
                const auto fields = Fields(frames[static_cast<std::size_t>(frame)]);
                const auto found = fields.find(e.field);
                const std::string got = found == fields.end() ? "(no such field)" : found->second;
                if (!Matches(want, got, e.mask))
                {
                    const std::string masked = e.mask ? " (masked " + std::to_string(*e.mask) + ")" : "";
                    failures.push_back(e.field + masked + " at frame " + std::to_string(frame) + ": " + got + ", expected " +
                                       want);
                }
            }
        }
        return failures;
    }
}

#endif // _TESTS_SCENARIO_SCENARIO_H_
