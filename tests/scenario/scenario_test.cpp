// scenario_test: runs scenarios (Scenario.h, scenarios/*.yaml) on the engine, through RoomSession
// with the user's archives, and on the reference model (ModelDriver.h), with snapshots of the same
// archives and the releases' ROMs (snapshot.py); compares the two traces frame by frame (the first
// frame and field that differ), checks each scenario's expectations on the engine's trace and on the
// model's (the hand-derived expectations and the model must agree: the model side's own check), and
// that the engine's trace is the same on a second run. The archives, ROMs and snapshots are the
// user's and are never part of the repository: their paths are arguments.
//
//   scenario_test --archive NAME=ARCHIVE.zip... --snapshots DIR [--traces DIR] [--model-frozen]
//                 SCENARIO.yaml...
//
// NAME is a release (US, EUR, DE, FR, JP, BETA) or a scenario's archive key. DIR/<RELEASE>/<id>.txt are
// the snapshots: snapshot.py RELEASE.zip DISASM RELEASE DIR/<RELEASE> SCENARIO.yaml... With --traces,
// each run's traces are written there as <id>.<RELEASE>.engine.jsonl and .model.jsonl. A scenario's
// scripts (scripts:) replace the archive's files of them (entities/behaviours/BehaviourNNN.yaml) in
// memory. --model-frozen runs the model without behaviour scripts (:37 skipped) whatever the scenario
// says, the engine's missing hooks left out: where the engine runs no scripts yet, the traces then
// agree, which shows a scenario fails only for the scripts (its expectations, which need them, still
// fail on the engine's trace, and the failing run notes that the model agrees; the model's own check
// of them is left out). The engine's hooks for behaviours are EngineHooks.h's. Exits 1 if any run
// fails.

#include "EngineHooks.h"
#include "ModelDriver.h"
#include "Scenario.h"

#include "ArchiveOverlay.h"
#include "AssetSource.h"
#include "NewGame.h"
#include "RoomSession.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <memory>

namespace
{
    using scenario::Scenario;

    // An archive, opened once, and what the engine's rooms spawn their entities from
    struct EngineSource
    {
        std::shared_ptr<const AssetSource> assets;
        RoomEntities::Data data;
    };

    // A scenario's scripts as the archive's files of them (entities/behaviours/BehaviourNNN.yaml, in
    // liblandstalker's BehaviourYamlConverter format: Index, a quoted Name, Script)
    ArchiveOverlay::Changes ScriptFiles(const Scenario& s)
    {
        ArchiveOverlay::Changes changes;
        for (const auto& [index, script] : s.scripts)
        {
            char name[16];
            std::snprintf(name, sizeof(name), "Behaviour%03d", index);
            YAML::Emitter out;
            out << YAML::BeginMap << YAML::Key << "Index" << YAML::Value << index << YAML::Key << "Name" << YAML::Value
                << YAML::DoubleQuoted << name << YAML::Key << "Script" << YAML::Value << script << YAML::EndMap;
            changes["entities/behaviours/" + std::string(name) + ".yaml"] = std::string(out.c_str()) + "\n";
        }
        return changes;
    }

    EngineSource OpenSource(const std::string& path, const ArchiveOverlay::Changes& changes = {})
    {
        EngineSource source;
        source.assets = changes.empty() ? OpenAssetSource(path) : ArchiveOverlay::Open(path, changes);
        const auto& assets = source.assets;
        if (!assets->GetEntitiesError().empty())
        {
            throw std::runtime_error(path + ": " + assets->GetEntitiesError());
        }
        source.data.types = std::shared_ptr<const EntityTypes>(assets, &assets->GetEntityTypes());
        source.data.rules = std::shared_ptr<const EntitySpawnRules>(assets, &assets->GetEntitySpawnRules());
        source.data.behaviours = assets->GetBehaviours();
        source.data.status_bar = assets->GetStatusBarPalette();
        auto sheets = std::make_shared<std::map<uint8_t, std::shared_ptr<const SpriteSheet>>>();
        source.data.sheets = [assets, sheets](uint8_t id) -> std::shared_ptr<const SpriteSheet>
        {
            auto& sheet = (*sheets)[id];
            if (!sheet)
            {
                sheet = std::make_shared<const SpriteSheet>(assets->GetSprite(id));
            }
            return sheet;
        };
        source.data.log = [](const std::string& message) { std::printf("  engine: %s\n", message.c_str()); };
        return source;
    }

    Facing ToFacing(const std::string& facing)
    {
        switch (scenario::FacingByte(facing))
        {
        case 0x00: return Facing::NORTH_EAST;
        case 0x40: return Facing::SOUTH_EAST;
        case 0x80: return Facing::SOUTH_WEST;
        default: return Facing::NORTH_WEST;
        }
    }

    int FacingByte(Facing facing)
    {
        switch (facing)
        {
        case Facing::NORTH_EAST: return 0x00;
        case Facing::SOUTH_EAST: return 0x40;
        case Facing::SOUTH_WEST: return 0x80;
        default: return 0xC0;
        }
    }

    void Apply(RoomEntity& entity, const scenario::EntityChange& change)
    {
        if (change.type) entity.type = static_cast<uint16_t>(*change.type);
        if (change.x)
        {
            entity.position.x = *change.x >> 4;
            entity.position.sub_x = *change.x & 15;
        }
        if (change.y)
        {
            entity.position.y = *change.y >> 4;
            entity.position.sub_y = *change.y & 15;
        }
        if (change.z) entity.position.z = *change.z;
        if (change.facing) entity.position.facing = ToFacing(*change.facing);
        if (change.speed) entity.speed = *change.speed;
        if (change.behaviour) entity.behaviour = static_cast<uint16_t>(*change.behaviour);
        if (change.dialogue) entity.dialogue = *change.dialogue;
        if (change.palette) entity.palette = *change.palette;
        const std::map<std::string, bool RoomEntity::*> flags = {
            {"hostile", &RoomEntity::hostile},         {"no_rotate", &RoomEntity::no_rotate},
            {"no_pickup", &RoomEntity::no_pickup},     {"has_dialogue", &RoomEntity::has_dialogue},
            {"invisible", &RoomEntity::invisible},     {"not_solid", &RoomEntity::not_solid},
            {"no_gravity", &RoomEntity::no_gravity},   {"no_friction", &RoomEntity::no_friction},
            {"reserved", &RoomEntity::reserved},       {"tile_copy", &RoomEntity::tile_copy}};
        for (const auto& [name, value] : change.flags)
        {
            const auto found = flags.find(name);
            if (found == flags.end())
            {
                throw std::runtime_error("unknown flag " + name);
            }
            entity.*(found->second) = value;
        }
    }

    // The room as the scenario changes it
    RoomGraphics MakeRoom(const Scenario& s, const AssetSource& assets)
    {
        RoomGraphics room = assets.GetRoom(s.room);
        for (const scenario::EntityChange& change : s.entities)
        {
            if (change.slot == 0)
            {
                RoomEntity entity;
                entity.position.facing = Facing::NORTH_EAST;
                Apply(entity, change);
                room.entities.push_back(entity);
            }
            else
            {
                Apply(room.entities.at(static_cast<std::size_t>(change.slot - 1)), change);
            }
        }
        RoomMap& map = room.map;
        for (const scenario::CellChange& cell : s.cells)
        {
            const int hx = cell.x - RoomMap::HEIGHTMAP_OFFSET;
            const int hy = cell.y - RoomMap::HEIGHTMAP_OFFSET;
            if (hx < 0 || hy < 0 || hx >= map.heightmap_width || hy >= map.heightmap_height)
            {
                throw std::runtime_error("cell outside the heightmap");
            }
            map.heightmap[static_cast<std::size_t>(hy) * map.heightmap_width + hx] = cell.word;
        }
        return room;
    }

    Joypad ToJoypad(uint8_t pad)
    {
        Joypad joypad;
        joypad.up = pad & scenario::BUTTON_UP;
        joypad.down = pad & scenario::BUTTON_DOWN;
        joypad.left = pad & scenario::BUTTON_LEFT;
        joypad.right = pad & scenario::BUTTON_RIGHT;
        joypad.a = pad & scenario::BUTTON_A;
        joypad.b = pad & scenario::BUTTON_B;
        joypad.c = pad & scenario::BUTTON_C;
        return joypad;
    }

    // Sound effects as RoomSession queues them (its ids)
    constexpr uint8_t SND_JUMP = 0x53;
    constexpr uint8_t SND_FALL = 0x54;
    constexpr uint8_t SND_CLIMB = 0x5D;
    constexpr uint8_t SND_LAND = 0x5E;

    trace::Frame Capture(const RoomSession& session, const AssetSource& assets, int frame)
    {
        trace::Frame t;
        t.frame = frame;
        t.rng = session.GetRandom().GetSeed();
        const Player& player = session.GetPlayer();
        const Player::State& state = player.GetState();
        const EntityPosition& p = player.GetPosition();
        const SpriteList& bodies = session.GetBodies();
        t.player = {p.x * 16 + p.sub_x, p.y * 16 + p.sub_y, p.z, state.head, FacingByte(p.facing), state.action,
                    state.fall_rate, state.jump_rate, state.speed, state.collided, bodies.at(0).underneath};
        const auto& entities = session.GetEntities().GetEntities();
        for (std::size_t k = 0; k < entities.size(); ++k)
        {
            const SpriteBody& body = bodies.at(k + 1);
            const RoomEntities::Entity& entity = entities[k];
            trace::Slot slot;
            slot.z = body.box.z;
            slot.z_end = body.box.z_end;
            slot.fall_rate = body.fall_rate;
            slot.action = body.action;
            slot.underneath = body.underneath;
            slot.facing = FacingByte(entity.position.facing);
            slot.pose = {static_cast<int>(entity.pose.animation), static_cast<int>(entity.pose.frame),
                         entity.pose.hflip ? 1 : 0};
            slot.cx = body.centre_x;
            slot.cy = body.centre_y;
            slot.speed = entity.speed;
            slot.no_rotate = entity.no_rotate;
            slot.phase = entity.phase;
            slot.jump_rate = body.jump_rate;
            slot.state_flags = body.state_flags;
            slot.interact = body.interact;
            slot.x = hooks::CellX(body);
            slot.y = hooks::CellY(body);
            slot.bhv = hooks::Behaviour(session, assets, k);
            t.slots.push_back(slot);
        }
        const RoomSession::Events& events = session.GetEvents();
        if (events.pending_hit)
        {
            t.pending_hit = trace::Hit{events.pending_hit->strength, events.pending_hit->attacker,
                                       hooks::HitCode(*events.pending_hit)};
        }
        bool fall_sound = false;
        for (std::size_t i = 0; i < events.sounds.size(); ++i)
        {
            const uint8_t sound = events.sounds[i];
            switch (hooks::ScriptSound(events, i) ? 0x100 : sound) // A script's by its id
            {
            case SND_JUMP: t.sounds.push_back("jump"); break;
            case SND_LAND: t.sounds.push_back("land"); break;
            case SND_CLIMB: t.sounds.push_back("climb"); break;
            case SND_FALL: fall_sound = true; break;
            default:
            {
                char name[8];
                std::snprintf(name, sizeof(name), "$%02X", sound);
                t.sounds.push_back(name);
            }
            }
        }
        if (events.room_change)
        {
            const FloorEvent& change = *events.room_change;
            const char* kind = change.kind == FloorEvent::Kind::FALL       ? "PIT"
                               : change.kind == FloorEvent::Kind::ELEVATOR ? "ELEVATOR"
                               : change.kind == FloorEvent::Kind::CLIMB    ? "CLIMB"
                                                                           : "DOOR";
            // The link ProcessFloorType saw: the last frame's (this frame's steps didn't run)
            t.floor_event = trace::FloorEvent{kind, IsRiding(bodies), fall_sound};
        }
        return t;
    }

    // The engine's run, in a new game (MakeNewGame: the archive's, after the intro), as the engine
    // starts one; hidden: the sprites (GetBodies' indices) the room's flag tables hid as it loaded;
    // parked: those the item rules hid (parked by X) that the flag tables didn't
    std::vector<trace::Frame> RunEngine(const Scenario& s, const EngineSource& source, std::vector<int>& hidden,
                                        std::vector<int>& parked)
    {
        const auto assets = source.assets;
        RoomSession session([assets](uint16_t index) { return assets->GetRoom(index); }, assets->GetPhysicsRules(),
                            assets->GetRoomMusic(), source.data, MakeNewGame(*assets));
        const EntityPosition start{s.cx >> 4, s.cy >> 4, s.cx & 15, s.cy & 15, s.z, ToFacing(s.facing)};
        session.Enter(MakeRoom(s, *assets), start);
        session.SetFrameCounter(0);
        session.GetRandom().SetSeed(s.seed);
        // Frozen scripts (behaviours: frozen, or before run_from): the engine's freeze, if it has one
        // (EngineHooks.h); an engine without one runs no scripts
        hooks::SetFrozen(session, !s.behaviours || s.run_from > 0);
        const auto& spawned = session.GetEntities().GetEntities();
        for (std::size_t k = 0; k < spawned.size(); ++k)
        {
            if (spawned[k].hidden_by_flags)
            {
                hidden.push_back(static_cast<int>(k) + 1);
            }
            else if (spawned[k].hidden_by_items)
            {
                parked.push_back(static_cast<int>(k) + 1);
            }
        }
        std::vector<trace::Frame> frames;
        for (int frame = 0; frame < s.frames; ++frame)
        {
            if (s.behaviours && frame == s.run_from && frame > 0)
            {
                hooks::SetFrozen(session, false);
            }
            session.OnTick(ToJoypad(s.pads[static_cast<std::size_t>(frame)]));
            frames.push_back(Capture(session, *assets, frame));
            if (session.GetEvents().room_change)
            {
                break;
            }
        }
        // Leaving the room (as a room that fails to load does) leaves the player's body alone in the
        // list, its links all to sprites that are still there: none
        session.Leave();
        const SpriteList& left = session.GetBodies();
        if (left.size() != 1 || left[0].underneath != -1)
        {
            throw std::runtime_error("after Leave, " + std::to_string(left.size()) + " bodies, the player's on " +
                                     std::to_string(left.empty() ? -1 : left[0].underneath));
        }
        return frames;
    }

    lsgm::Config ConfigFor(const std::string& release)
    {
        if (release == "JP")
        {
            return lsgm::Config::JP();
        }
        if (release == "BETA")
        {
            return lsgm::Config::BETA();
        }
        if (release == "US" || release == "EUR" || release == "DE" || release == "FR")
        {
            return lsgm::Config::US();
        }
        throw std::runtime_error("unknown release " + release);
    }

    // An engine sprite as the model's slot (Scenario::model_slots): an engine sprite named there
    // stands for that model slot; one not named is the model's slot of its own index unless a named
    // one stands for that; the rest are left out, -2. The player (0) and no sprite (-1) are as they
    // are.
    int ToModelSlot(int index, const std::map<int, int>& slots, std::size_t model_slots)
    {
        if (index <= 0 || slots.empty())
        {
            return index;
        }
        const auto found = slots.find(index);
        if (found != slots.end())
        {
            return found->second;
        }
        for (const auto& [from, to] : slots)
        {
            if (to == index)
            {
                return -2;
            }
        }
        return index > static_cast<int>(model_slots) ? -2 : index;
    }

    // The model's run, the engine's flag-hidden sprites and the items it parked (RunEngine) parked in
    // its slots
    std::vector<trace::Frame> RunModel(const Scenario& s, const std::string& snapshot, const std::string& release,
                                       const std::vector<int>& engine_hidden, const std::vector<int>& engine_parked,
                                       bool behaviours)
    {
        scenario::World world;
        std::string error;
        if (!scenario::LoadSnapshot(snapshot, world.room, error))
        {
            throw std::runtime_error(error);
        }
        std::size_t model_slots = 0;
        for (const scenario::Snapshot::Row& row : world.room.rows)
        {
            model_slots = std::max(model_slots, static_cast<std::size_t>(row.v[0]));
        }
        const auto to_model = [&](const std::vector<int>& engine_slots)
        {
            std::vector<int> slots;
            for (const int slot : engine_slots)
            {
                const int to = ToModelSlot(slot, s.model_slots, model_slots);
                if (to >= 1)
                {
                    slots.push_back(to);
                }
            }
            return slots;
        };
        const std::vector<int> hidden = to_model(engine_hidden);
        scenario::PlayerStart start;
        start.cx = s.cx;
        start.cy = s.cy;
        start.z = s.z;
        start.facing = scenario::FacingByte(s.facing);
        scenario::Make(world, ConfigFor(release), start, hidden, s.seed, to_model(engine_parked));
        std::vector<trace::Frame> frames;
        for (int frame = 0; frame < s.frames; ++frame)
        {
            // The frame count the engine's session starts at 0 (a ladder's sound every 4th frame)
            world.r.vblankCounterLow = static_cast<uint8_t>(frame);
            world.behaviours = behaviours && frame >= s.run_from;
            const scenario::FrameOut out = scenario::Frame(world, s.pads[static_cast<std::size_t>(frame)]);
            frames.push_back(scenario::Capture(world, out, frame));
            if (out.floor.kind != lsgm::FloorTransition::None)
            {
                break;
            }
        }
        if (world.r.anomaly)
        {
            throw std::runtime_error("the model left what it models (an anomaly)");
        }
        return frames;
    }

    // The engine's trace with its sprites as the model's slots (ToModelSlot); a link to a sprite left
    // out is -2
    std::vector<trace::Frame> Remap(const std::vector<trace::Frame>& engine, const std::map<int, int>& slots,
                                    std::size_t model_slots)
    {
        if (slots.empty())
        {
            return engine;
        }
        const auto map = [&](int index) { return ToModelSlot(index, slots, model_slots); };
        std::vector<trace::Frame> out;
        for (const trace::Frame& e : engine)
        {
            trace::Frame f = e;
            f.player.underneath = map(e.player.underneath);
            f.slots.assign(model_slots, trace::Slot{});
            for (std::size_t k = 0; k < e.slots.size(); ++k)
            {
                const int to = map(static_cast<int>(k) + 1);
                if (to >= 1)
                {
                    trace::Slot slot = e.slots[k];
                    slot.underneath = map(slot.underneath);
                    f.slots[static_cast<std::size_t>(to - 1)] = slot;
                }
            }
            if (f.pending_hit)
            {
                f.pending_hit->slot = map(f.pending_hit->slot);
            }
            out.push_back(f);
        }
        return out;
    }

    void WriteTrace(const std::string& path, const std::vector<trace::Frame>& frames)
    {
        std::ofstream file(path);
        for (const trace::Frame& frame : frames)
        {
            file << trace::ToJson(frame) << '\n';
        }
    }

    int Usage(const char* program)
    {
        std::fprintf(stderr,
                     "usage: %s --archive NAME=ARCHIVE.zip... --snapshots DIR [--traces DIR] [--model-frozen] "
                     "SCENARIO.yaml...\n",
                     program);
        return 2;
    }
}

int main(int argc, char** argv)
{
    std::map<std::string, std::string> archive_paths;
    std::string snapshots;
    std::string traces;
    std::vector<std::string> files;
    bool model_frozen = false;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--model-frozen")
        {
            model_frozen = true;
        }
        else if ((arg == "--archive" || arg == "--snapshots" || arg == "--traces") && i + 1 < argc)
        {
            const std::string value = argv[++i];
            if (arg == "--archive")
            {
                const auto equals = value.find('=');
                if (equals == std::string::npos)
                {
                    return Usage(argv[0]);
                }
                archive_paths[value.substr(0, equals)] = value.substr(equals + 1);
            }
            else
            {
                (arg == "--snapshots" ? snapshots : traces) = value;
            }
        }
        else if (arg.rfind("--", 0) == 0)
        {
            return Usage(argv[0]);
        }
        else
        {
            files.push_back(arg);
        }
    }
    if (files.empty() || archive_paths.empty())
    {
        return Usage(argv[0]);
    }
    std::map<std::string, EngineSource> sources;
    int runs = 0;
    int failed = 0;
    for (const std::string& file : files)
    {
        Scenario s;
        try
        {
            s = scenario::ReadScenario(file);
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL %s: %s\n", file.c_str(), e.what());
            ++failed;
            continue;
        }
        for (const std::string& release : s.releases)
        {
            ++runs;
            const std::string label = s.id + " " + release;
            std::vector<std::string> problems;
            std::size_t engine_frames = 0;
            std::string model_note = "no model run";
            bool model_agrees = false;
            try
            {
                const std::string archive = s.archive.value_or(release);
                if (!archive_paths.count(archive))
                {
                    throw std::runtime_error("no --archive " + archive);
                }
                // A scenario's own scripts: its archive changed for it alone
                EngineSource own;
                if (!s.scripts.empty())
                {
                    own = OpenSource(archive_paths[archive], ScriptFiles(s));
                }
                else if (!sources.count(archive))
                {
                    sources[archive] = OpenSource(archive_paths[archive]);
                }
                const EngineSource& source = s.scripts.empty() ? sources[archive] : own;
                std::vector<int> hidden;
                std::vector<int> parked;
                const std::vector<trace::Frame> engine = RunEngine(s, source, hidden, parked);
                engine_frames = engine.size();
                for (const std::string& failure : scenario::CheckExpectations(s, release, engine))
                {
                    problems.push_back("expected: " + failure);
                }
                // The same run again gives the same trace (behaviour design §9.3 D1)
                {
                    std::vector<int> again_hidden;
                    std::vector<int> again_parked;
                    const std::vector<trace::Frame> again = RunEngine(s, source, again_hidden, again_parked);
                    for (std::size_t n = 0; n < std::max(engine.size(), again.size()); ++n)
                    {
                        if (n >= engine.size() || n >= again.size() || trace::ToJson(engine[n]) != trace::ToJson(again[n]))
                        {
                            problems.push_back("the engine's second run differs from frame " + std::to_string(n));
                            break;
                        }
                    }
                }
                if (!traces.empty())
                {
                    WriteTrace(traces + "/" + s.id + "." + release + ".engine.jsonl", engine);
                }
                if (s.model)
                {
                    if (snapshots.empty())
                    {
                        throw std::runtime_error("no --snapshots for the model");
                    }
                    const std::string snapshot = snapshots + "/" + release + "/" + s.model_snapshot.value_or(s.id) + ".txt";
                    const bool behaviours = s.behaviours && !model_frozen;
                    const std::vector<trace::Frame> model = RunModel(s, snapshot, release, hidden, parked, behaviours);
                    if (!traces.empty())
                    {
                        WriteTrace(traces + "/" + s.id + "." + release + ".model.jsonl", model);
                    }
                    // The model's own check: the hand-derived expectations hold on its trace too (where
                    // its slots are the engine's)
                    if (s.model_slots.empty() && !s.model_snapshot && behaviours == s.behaviours)
                    {
                        for (const std::string& failure : scenario::CheckExpectations(s, release, model))
                        {
                            problems.push_back("model: expected: " + failure);
                        }
                    }
                    const std::size_t model_slots = model.empty() ? 0 : model.front().slots.size();
                    if (const auto d =
                            trace::FirstDivergence(Remap(engine, s.model_slots, model_slots), model, behaviours))
                    {
                        problems.push_back("the model differs from frame " + std::to_string(d->frame) + ", " + d->field +
                                           ": engine " + d->engine + ", model " + d->model);
                    }
                    else
                    {
                        model_agrees = true;
                        model_note = std::string(behaviours ? "" : "without scripts, ") + "the model agrees on all " +
                                     std::to_string(model.size()) + " frames" +
                                     (s.model_slots.empty() ? "" : " (through model_slots)");
                    }
                }
            }
            catch (const std::exception& e)
            {
                problems.push_back(e.what());
            }
            if (problems.empty())
            {
                std::printf("ok   %-10s %3zu frames, %zu expectations, %s: %s\n", label.c_str(), engine_frames, s.expect.size(),
                            model_note.c_str(), s.name.c_str());
            }
            else
            {
                ++failed;
                std::printf("FAIL %-10s %s\n", label.c_str(), s.name.c_str());
                for (const std::string& problem : problems)
                {
                    std::printf("     %s\n", problem.c_str());
                }
                if (model_agrees)
                {
                    // the failures are the expectations' alone (with --model-frozen: what the scripts
                    // would have changed)
                    std::printf("     (%s)\n", model_note.c_str());
                }
            }
        }
    }
    std::printf("%d runs, %d failed\n", runs, failed);
    return failed ? 1 : 0;
}
