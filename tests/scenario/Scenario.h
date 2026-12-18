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
//   seed: 0x1234                      # optional: g_RNG as frame 0 starts (default 0), both sides
//   scripts:                          # optional: behaviour scripts in place of the archive's, by
//     14: [Jump, {MoveTimed: {Ticks: 32}}]   # index, as entities/behaviours/ writes them (the
//                                     # engine reads them from the archive, the model from
//                                     # snapshot.py's encoding)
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
//
// Fields (Fields()): frames (the trace's length, compared once), rng, player.<cx|cy|z|head|facing|
// action|fall_rate|jump_rate|speed|collided|underneath>, slot<N>.<z|z_end|fall_rate|action|underneath|
// facing|animation|frame|hflip|cx|cy|speed|no_rotate|phase|jump_rate|state_flags|interact|x|y|script|
// offset|cmd|param|stop> (N the list index: 1 the room's first entity), pending_hit (none or
// strength/slot), pending_hit.strength, pending_hit.slot, pending_hit.code, floor_event (none or its
// kind), floor_event.riding, floor_event.fall_sound, sounds (space-separated). Numbers compare as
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

    struct Expect
    {
        std::optional<std::string> release;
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
        std::map<int, YAML::Node> scripts;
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
        for (const auto& entry : root["scripts"])
        {
            const int index = entry.first.as<int>();
            if (index < 0 || index > 0x3FF || !entry.second.IsSequence())
            {
                throw std::runtime_error(path + ": scripts: " + std::to_string(index) + " is not a script index and list");
            }
            s.scripts[index] = entry.second;
        }
        s.model = root["model"].as<bool>(true);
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
        }
        std::string sounds;
        for (const std::string& sound : f.sounds)
        {
            sounds += (sounds.empty() ? "" : " ") + sound;
        }
        out["sounds"] = sounds;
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

    // The expectations' failures on a release's trace, each a line
    inline std::vector<std::string> CheckExpectations(const Scenario& s, const std::string& release,
                                                      const std::vector<trace::Frame>& frames)
    {
        std::vector<std::string> failures;
        for (const Expect& e : s.expect)
        {
            if (e.release && *e.release != release)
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
