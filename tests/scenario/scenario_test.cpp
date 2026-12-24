// scenario_test: runs scenarios (Scenario.h, scenarios/*.yaml) on the engine, through RoomSession
// with the user's archives, and on the reference model (ModelDriver.h), with snapshots of the same
// archives and the releases' ROMs (snapshot.py); compares the two traces frame by frame (the first
// frame and field that differ), checks each scenario's expectations on the engine's trace and on the
// model's (the hand-derived expectations and the model must agree: the model side's own check), and
// that the engine's trace is the same on a second run. The archives, ROMs and snapshots are the
// user's and are never part of the repository: their paths are arguments.
//
//   scenario_test --archive NAME=ARCHIVE.zip... [--rom RELEASE=ROM...] --snapshots DIR [--traces DIR] [--model-frozen]
//                 [--lua-gc-stress] SCENARIO.yaml...
//
// NAME is a release (US, EUR, DE, FR, JP, BETA) or a scenario's archive key. DIR/<RELEASE>/<id>.txt are
// the snapshots: snapshot.py RELEASE.zip DISASM RELEASE DIR/<RELEASE> SCENARIO.yaml... With --traces,
// each run's traces are written there as <id>.<RELEASE>.engine.jsonl and .model.jsonl. A scenario's
// scripts (scripts:) replace the archive's files of them (entities/behaviours/BehaviourNNN.yaml) in
// memory. --model-frozen runs the model without behaviour scripts (:37 skipped) whatever the scenario
// says, the engine's missing hooks left out: where the engine runs no scripts yet, the traces then
// agree, which shows a scenario fails only for the scripts (its expectations, which need them, still
// fail on the engine's trace, and the failing run notes that the model agrees; the model's own check
// of them is left out). The engine's hooks for behaviours are EngineHooks.h's. A scenario's Lua
// (lua:) is laid over the archive's lua/ files likewise, and its Lua conditions (lua_conditions:,
// tests/lua/LuaConditionBinding.h's table) replace the archive's conditions of their ids: the engine's
// WaitForCondition runs them, and the model through a host of its own over its RAM
// (reference/ram_world.h); --lua-gc-stress runs both hosts with a full collection before every call
// (the traces must not change). The archive's other conditions run on the model as the release's own
// trigger handlers, on its RAM (ModelCondition: the 68000 oracle, given the ROMs by --rom). Each room
// load runs the room actions on both sides: the engine its archive's rooms/room_actions.yaml, the
// model the release's own DoCustomRoomActions on its RAM (ModelDriver.h's RoomLoad: the 68000
// interpreter again, so the model needs --rom), from the same inputs: g_Flags as the engine's state
// had them before the actions, the room before's track, g_OriginalRoom, and (the model's alone) the
// second pad and the playback word. The flags and the playback word the two loads leave must agree
// too, before the first frame. Exits 1 if any run fails.

#include "EngineHooks.h"
#include "ModelDriver.h"
#include "Scenario.h"

#include "ArchiveOverlay.h"
#include "AssetSource.h"
#include "NewGame.h"
#include "RoomSession.h"
#include "TickJournal.h"
#include "conditions/ConditionEval.h"
#include "conditions/RamWorld.h"
#include "conditions/m68k/ConditionOracle.h"
#include "lua/LuaConditionBinding.h"
#include "ram_world.h"
#include "script/ScriptHost.h"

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
    ArchiveOverlay::Changes ScriptFiles(const Scenario& s, const std::string& archive)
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
        for (const auto& [path, text] : s.lua)
        {
            changes["lua/" + path] = text;
        }
        // Its Lua conditions as the archive's condition files (Index, Name, Lua: liblandstalker's
        // Conditions), which the archive's reader checks each WaitForCondition against
        for (const auto& [id, condition] : s.lua_conditions)
        {
            char name[24];
            std::snprintf(name, sizeof(name), "Condition%03d", id);
            YAML::Emitter out;
            out << YAML::BeginMap << YAML::Key << "Index" << YAML::Value << id << YAML::Key << "Name" << YAML::Value
                << condition.name << YAML::Key << "Lua" << YAML::Value << YAML::Literal << condition.text << YAML::EndMap;
            changes["entities/behaviours/conditions/" + std::string(name) + ".yaml"] = std::string(out.c_str()) + "\n";
        }
        // and listed in the archive's index of them
        if (!s.lua_conditions.empty())
        {
            const ArchiveOverlay original(archive, {});
            const std::string index_path = "entities/behaviours/conditions/conditions.yaml";
            const auto bytes = original.Read(index_path);
            YAML::Node index = bytes ? YAML::Load(std::string(bytes->begin(), bytes->end())) : YAML::Node();
            std::vector<std::string> names;
            for (const auto& name : index["conditions"])
            {
                names.push_back(name.as<std::string>());
            }
            for (const auto& [id, condition] : s.lua_conditions)
            {
                char name[24];
                std::snprintf(name, sizeof(name), "Condition%03d", id);
                if (std::find(names.begin(), names.end(), name) == names.end())
                {
                    names.push_back(name);
                }
            }
            YAML::Emitter out;
            out << YAML::BeginMap << YAML::Key << "conditions" << YAML::Value << names << YAML::EndMap;
            changes[index_path] = std::string(out.c_str()) + "\n";
        }
        return changes;
    }

    // --lua-gc-stress
    bool lua_gc_stress = false;

    // --rom RELEASE=ROM: each release's ROM, whose own trigger handlers the model runs for a
    // WaitForCondition (the 68000 oracle, conditions/m68k/ConditionOracle.h), analysed once
    std::map<std::string, std::string> rom_paths;
    const cond_oracle::Oracle* OracleFor(const std::string& release)
    {
        static std::map<std::string, std::unique_ptr<const cond_oracle::Oracle>> oracles;
        const auto found = oracles.find(release);
        if (found != oracles.end())
        {
            return found->second.get();
        }
        const auto path = rom_paths.find(release);
        std::unique_ptr<const cond_oracle::Oracle> oracle;
        if (path != rom_paths.end())
        {
            oracle = std::make_unique<const cond_oracle::Oracle>(cond_oracle::LoadRom(path->second), release);
        }
        return (oracles[release] = std::move(oracle)).get();
    }

    // The release's DoCustomRoomActions for the model's room loads (tests/rooms/RoomActionOracle.h),
    // analysed once from its ROM (--rom)
    const room_action_oracle::Oracle& RoomActionsFor(const std::string& release)
    {
        static std::map<std::string, std::unique_ptr<const room_action_oracle::Oracle>> oracles;
        auto& oracle = oracles[release];
        if (!oracle)
        {
            const auto path = rom_paths.find(release);
            if (path == rom_paths.end())
            {
                throw std::runtime_error("no --rom " + release + ": the model runs the release's own room actions");
            }
            oracle = std::make_unique<const room_action_oracle::Oracle>(cond_oracle::LoadRom(path->second), release);
        }
        return *oracle;
    }

    // The model's WaitForCondition ($36 EB_WaitForCondition, spritebehaviours.asm:1735-1742) on a
    // condition of the archive's that isn't Lua: the release's own handler (ProcessTriggerAction,
    // triggeractions.asm) run by the oracle on the model's RAM (its sprite table, g_Flags, the story's
    // g_Inventory, and g_TriggerSprite2LastPos as $74's declared value), its writes (sprite fields,
    // flags, the memory) put back and its sounds logged as the model's PlaySound logs them. Where the
    // engine stops for what it doesn't keep (POLICY: its mask, a game state and declared values), the
    // model stops too, decided by the reference evaluator over the same RAM (conditions/RamWorld.h:
    // the condition file's terms in order, as the engine reads them), not by the engine's code.
    scenario::LuaResult ModelCondition(scenario::World& w, int slot, uint8_t id, const Cond::Condition& condition,
                                       const cond_oracle::Oracle* oracle)
    {
        using cond_oracle::RamState;
        namespace ram = cond_oracle::ram;
        if (!oracle || id >= 0x8C)
        {
            w.notes.insert("WaitForCondition " + std::to_string(id) + ": no ROM handler for the model (--rom)");
            return scenario::LuaResult::UNSUPPORTED;
        }
        RamState state;
        for (std::size_t i = 0; i < w.r.spr.size(); ++i)
        {
            state.ram.SetU8(ram::PLAYER_X + static_cast<uint32_t>(i), w.r.spr[i]);
        }
        for (int i = 0; i < ram::FLAG_BYTES; ++i)
        {
            state.ram.SetU8(ram::FLAGS + static_cast<uint32_t>(i), w.state.flagRam.at(static_cast<std::size_t>(i)));
        }
        for (std::size_t i = 0; i < w.story.inventory.size() && i < ram::INVENTORY_BYTES; ++i)
        {
            state.ram.SetU8(ram::INVENTORY + static_cast<uint32_t>(i), w.story.inventory[i]);
        }
        const std::string key = cond::MemoryKey(0x74, "last_pos");
        auto& session = w.story.values[static_cast<int>(world::Lifetime::SESSION)];
        if (const auto found = session.find(key); found != session.end())
        {
            int64_t x = 0, y = 0;
            cond::UnpackCell(found->second, x, y);
            state.ram.SetU8(ram::TRIGGER_SPRITE2_LAST_POS, static_cast<uint8_t>(x));
            state.ram.SetU8(ram::TRIGGER_SPRITE2_LAST_POS + 1, static_cast<uint8_t>(y));
        }
        state.self_entity = slot - 1;
        // POLICY: where the engine stops
        try
        {
            RamState scratch = state;
            ram_world::Run(condition, scratch, world::GAME_STATE | world::MEMORY);
        }
        catch (const world::Unsupported& unsupported)
        {
            w.notes.insert("WaitForCondition " + std::to_string(id) + " reads " + world::FeatureNames(unsupported.missing));
            return scenario::LuaResult::UNSUPPORTED;
        }
        catch (const ram_world::Unrepresentable& e)
        {
            w.notes.insert("WaitForCondition " + std::to_string(id) + ": " + e.what());
            return scenario::LuaResult::UNSUPPORTED;
        }
        const cond_oracle::Result r = oracle->Run(id, state);
        const uint16_t last_before = state.ram.U16(ram::TRIGGER_SPRITE2_LAST_POS);
        for (const cond_oracle::RamWrite& write : r.writes)
        {
            if (!write.by_sound_trap)
            {
                for (int i = 0; i < write.size; ++i)
                {
                    state.ram.SetU8(write.address + static_cast<uint32_t>(i),
                                    static_cast<uint8_t>(write.new_value >> (8 * (write.size - 1 - i))));
                }
            }
        }
        for (std::size_t i = 0; i < w.r.spr.size(); ++i)
        {
            w.r.spr[i] = state.ram.U8(ram::PLAYER_X + static_cast<uint32_t>(i));
        }
        for (int i = 0; i < ram::FLAG_BYTES; ++i)
        {
            w.state.flagRam.at(static_cast<std::size_t>(i)) = state.ram.U8(ram::FLAGS + static_cast<uint32_t>(i));
        }
        if (state.ram.U16(ram::TRIGGER_SPRITE2_LAST_POS) != last_before)
        {
            session[key] = cond::PackCell(state.ram.U8(ram::TRIGGER_SPRITE2_LAST_POS), state.ram.U8(ram::TRIGGER_SPRITE2_LAST_POS + 1));
        }
        for (const cond_oracle::QueuedSound& sound : r.sounds)
        {
            w.r.log.push_back("Sound:" + std::to_string(sound.id));
        }
        return r.met ? scenario::LuaResult::MET : scenario::LuaResult::NOT_MET;
    }

    // The scenario's Lua conditions in the tests' binding's table (both sides read them)
    void SetLuaConditions(const Scenario& s)
    {
        lua_test::Conditions().clear();
        for (const auto& [id, condition] : s.lua_conditions)
        {
            lua_test::AddCondition(static_cast<uint8_t>(id), condition.name, condition.text);
        }
    }

    // A watched flag's id ("0x3F0")
    uint16_t WatchedFlag(const std::string& text) { return static_cast<uint16_t>(std::stoi(text, nullptr, 0)); }

    // A watched variable's value in a lifetime's values, or its initial value while unset
    int64_t WatchedVar(const AssetSource& assets, const std::string& name,
                       const std::function<const std::map<std::string, int64_t, std::less<>>&(world::Lifetime)>& values)
    {
        const auto scripts = assets.GetScripts();
        const script::ScriptLibrary::Variable* variable = scripts ? scripts->FindVariable(name) : nullptr;
        if (!variable)
        {
            throw std::runtime_error("watch: vars: " + name + " isn't a lua.yaml variable");
        }
        const auto& map = values(variable->lifetime);
        const auto found = map.find(script::VariableKey(name));
        return found == map.end() ? variable->initial : found->second;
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
        if (!source.data.behaviours)
        {
            throw std::runtime_error(path + ": " + assets->GetBehavioursError());
        }
        source.data.status_bar = assets->GetStatusBarPalette();
        // The room actions, which the engine runs as each room loads (RoomSession::RunRoomActions)
        if (!assets->GetRoomActionsError().empty())
        {
            throw std::runtime_error(path + ": " + assets->GetRoomActionsError());
        }
        source.data.room_actions = std::shared_ptr<const RoomAct::RoomActionList>(assets, &assets->GetRoomActions());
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
        // The archive's Lua (absent from an archive exported before lua/: then the behaviours, with
        // a Lua condition, don't load), which the engine's WaitForCondition runs Lua conditions on
        source.data.scripts = assets->GetScripts();
        source.data.script_options.gc_stress = lua_gc_stress;
        // math.random the same in the engine's host and the model's
        source.data.script_options.random_seed = 1;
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

    // The most ticks RunEngine runs a frame's goddess statue pause for before calling it a failure
    // (its effect, the room's colours and the rest of the frame are 3; a pause that never ends would
    // otherwise hang the test)
    constexpr int MAX_STATUE_TICKS = 300;

    // Sound effects as RoomSession queues them (its ids)
    constexpr uint8_t SND_JUMP = 0x53;
    constexpr uint8_t SND_FALL = 0x54;
    constexpr uint8_t SND_CLIMB = 0x5D;
    constexpr uint8_t SND_LAND = 0x5E;

    // The watched sprites' places in the drawn list, among themselves (watch: draw): 0 the one in
    // front of the others, -1 one not drawn
    void WatchDraw(const scenario::Scenario& s, const RoomSession& session, trace::Frame& t)
    {
        std::vector<int> drawn; // The watched ones, front first
        for (const RoomSession::ShownSprite& sprite : session.GetSprites())
        {
            const int id = sprite.entity ? static_cast<int>(*sprite.entity) + 1 : 0;
            if (std::find(s.watch_draw.begin(), s.watch_draw.end(), id) != s.watch_draw.end())
            {
                drawn.push_back(id);
            }
        }
        for (const int id : s.watch_draw)
        {
            const auto found = std::find(drawn.begin(), drawn.end(), id);
            t.watched["draw." + std::to_string(id)] = found == drawn.end() ? -1 : found - drawn.begin();
        }
    }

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
                    state.fall_rate, state.jump_rate, state.speed, state.collided, bodies.at(0).underneath,
                    state.floor, state.ground};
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
                               : change.kind == FloorEvent::Kind::STAIRS   ? "STAIRS"
                               : change.kind == FloorEvent::Kind::WARP_PAD ? "WARP_PAD"
                                                                           : "DOOR";
            // The link ProcessFloorType saw: the last frame's (this frame's steps didn't run)
            t.floor_event = trace::FloorEvent{kind, IsRiding(bodies), fall_sound, change.room,
                                              change.original ? std::optional<int>(*change.original) : std::nullopt};
        }
        return t;
    }

    // The room's map as the game's 74x74 buffers hold it, hashed (trace::HashHeightmap, HashLayers)
    void HashMap(const RoomMap& map, trace::Frame& t)
    {
        t.heightmap_hash = trace::HashHeightmap([&map](int x, int y) { return map.GetHeightmapCell(x, y); });
        t.map_hash = trace::HashLayers([&map](bool background, int x, int y) -> uint16_t {
            const int lx = x - map.left, ly = y - map.top;
            if (lx < 0 || ly < 0 || lx >= map.width || ly >= map.height)
            {
                return 0;
            }
            return (background ? map.background : map.foreground)[static_cast<std::size_t>(ly * map.width + lx)];
        });
    }

    // What the engine's room load gives the model, and what it left
    struct EngineLoad
    {
        // The sprites (GetBodies' indices) the room's flag tables hid as it loaded (the room
        // actions' own hides are the model's to make); those the item rules hid (parked by X) that
        // the flag tables didn't
        std::vector<int> hidden, parked;
        // g_Flags' bytes as the room actions read them (after LoadRoom_0's bookkeeping), and as the
        // load left them
        std::vector<uint8_t> flags, loaded_flags;
        uint16_t loaded_playback = 0; // g_ControllerPlayback as the load left it
        // The sprite (1-based) the flag tables' multiple hides ended the list at, if they did
        std::optional<int> tables_end;
        reference::Story story;
        // The player's walking speed as frame 0 starts (g_PlayerSpeed, which the game carries over
        // from the room before)
        int start_speed = 0;
    };

    // The engine's run, in a new game (MakeNewGame: the archive's, after the intro), as the engine
    // starts one, with the scenario's flags set and items carried, the room before entered first
    // if it names one
    std::vector<trace::Frame> RunEngine(const Scenario& s, const EngineSource& given, EngineLoad& load)
    {
        // (room_actions: false, the source without them)
        EngineSource source = given;
        if (!s.room_actions)
        {
            source.data.room_actions.reset();
        }
        std::vector<int>& hidden = load.hidden;
        std::vector<int>& parked = load.parked;
        reference::Story& story = load.story;
        const auto assets = source.assets;
        const std::shared_ptr<GameState> state = MakeNewGame(*assets);
        for (const int flag : s.flags)
        {
            state->flags.Set(static_cast<uint16_t>(flag));
        }
        for (const auto& [item, count] : s.items)
        {
            state->inventory.SetQuantity(static_cast<uint16_t>(item), count);
        }
        if (s.health)
        {
            state->health = static_cast<uint16_t>(*s.health);
        }
        RoomSession session([assets](uint16_t index) { return assets->GetRoom(index); }, assets->GetPhysicsRules(),
                            assets->GetRoomMusic(), source.data, state, assets->GetRoomTransitions());
        session.SetViewSize(s.view_width, s.view_height);
        // The room before, whose track g_BGM still holds as this one's actions run
        if (s.previous_room)
        {
            session.Enter(assets->GetRoom(static_cast<uint16_t>(*s.previous_room)));
            if (session.GetMusic().value_or(0) != *s.previous_music)
            {
                throw std::runtime_error("room " + std::to_string(*s.previous_room) + " plays track " +
                                         std::to_string(session.GetMusic().value_or(0)) + ", not previous_music " +
                                         std::to_string(*s.previous_music));
            }
        }
        // g_OriginalRoom as the scenario gives it, else as if the room had been entered by its own
        // name (the model's too)
        state->original_room = static_cast<uint16_t>(s.original_room.value_or(s.room));
        const EntityPosition start{s.cx >> 4, s.cy >> 4, s.cx & 15, s.cy & 15, s.z, ToFacing(s.facing)};
        const RoomSession::EnterMode mode = s.debug_enter ? RoomSession::EnterMode::DEBUG : RoomSession::EnterMode::GAME;
        if (s.pit_arrival)
        {
            FloorEvent pit;
            pit.kind = FloorEvent::Kind::FALL;
            pit.room = static_cast<uint16_t>(s.room);
            session.Enter(MakeRoom(s, *assets), start, pit, mode);
        }
        else
        {
            session.Enter(MakeRoom(s, *assets), start, mode);
        }
        // The flags as the room actions read them, and as the load left them
        const RoomSession::RoomActionLoad& actions = session.GetRoomActionLoad();
        if (actions.ran != s.room_actions || (actions.ran && !actions.flags))
        {
            throw std::runtime_error(std::string("the engine ") + (actions.ran ? "ran" : "didn't run") +
                                     " room actions as the room loaded");
        }
        for (std::size_t i = 0; i < state->flags.ByteCount(); ++i)
        {
            load.flags.push_back(actions.ran ? actions.flags->Byte(i) : state->flags.Byte(i));
            load.loaded_flags.push_back(state->flags.Byte(i));
        }
        load.loaded_playback = session.GetPlayer().GetPlaybackWord();
        // The rest of the story a Lua condition reads, for the model (an input: the new game's)
        story = reference::Story{};
        story.flag_count = static_cast<uint32_t>(state->flags.Count());
        story.item_count = static_cast<uint32_t>(state->inventory.Count());
        story.gold = state->gold;
        story.health = state->health;
        story.max_health = state->max_health;
        story.room = s.room;
        story.inventory.assign((state->inventory.Count() + 1) / 2, 0);
        for (uint16_t item = 0; item < state->inventory.Count(); ++item)
        {
            story.inventory[item / 2u] |= static_cast<uint8_t>(state->inventory.Stored(item) << ((item & 1) * 4));
        }
        for (const world::Lifetime lifetime : {world::Lifetime::SAVED, world::Lifetime::SESSION, world::Lifetime::ROOM})
        {
            story.values[static_cast<int>(lifetime)] = DeclaredValues(*state, lifetime);
        }
        load.start_speed = session.GetPlayer().GetState().speed;
        trace::Frame hashes;
        HashMap(session.GetRoom()->map, hashes);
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
                // One the room actions hid is the model's chain's to hide (the tables' HideSprite
                // again changes nothing)
                if (k >= actions.after.size() || !actions.after[k].hidden_by_flags)
                {
                    hidden.push_back(static_cast<int>(k) + 1);
                }
            }
            else if (spawned[k].hidden_by_items)
            {
                parked.push_back(static_cast<int>(k) + 1);
            }
        }
        // Where the tables ended the list: a record that ends it now and didn't before them (after
        // the actions; without them, only an item the spawn parked ends it: _centreWide's $80)
        const std::vector<SpawnRecord>& records = session.GetEntities().GetRecords();
        for (std::size_t k = 0; k < records.size(); ++k)
        {
            const bool ended_before = actions.ran ? k < actions.after.size() && actions.after[k].ends_list
                                                  : records[k].hidden_by_items;
            if (records[k].ends_list && !ended_before)
            {
                load.tables_end = static_cast<int>(k) + 1;
                break;
            }
        }
        std::vector<trace::Frame> frames;
        for (int frame = 0; frame < s.frames; ++frame)
        {
            if (s.behaviours && frame == s.run_from && frame > 0)
            {
                hooks::SetFrozen(session, false);
            }
            for (const scenario::FlagEvent& event : s.flag_events)
            {
                if (event.frame == frame)
                {
                    for (const int flag : event.set)
                    {
                        state->flags.Set(static_cast<uint16_t>(flag));
                    }
                    for (const int flag : event.clear)
                    {
                        state->flags.Clear(static_cast<uint16_t>(flag));
                    }
                }
            }
            const FlagSet before = state->flags;
            // A frame the game stops part-way through for a goddess statue's heal is the engine's
            // ticks until the rest of it has run (each a VBlank, the pad the same): what they played
            // and the heal's effect, in order, are the frame's. (A warp pad's effect, which starts
            // as the room change does, isn't: the trace ends there, and the model doesn't show it.)
            const Joypad pad = ToJoypad(s.pads[static_cast<std::size_t>(frame)]);
            std::vector<std::string> early_sounds;
            std::vector<int> effects;
            bool effect_showing = session.GetTransition().Active();
            const auto note_effect = [&]
            {
                if (!effect_showing && session.GetTransition().Active() && session.IsStatueHealing())
                {
                    effects.push_back(static_cast<int>(session.GetTransition().GetId()));
                }
                effect_showing = session.GetTransition().Active();
            };
            session.OnTick(pad);
            note_effect();
            // (A pause that never ends is a failure, not a hang: the statue's is 3 ticks)
            int paused_ticks = 0;
            while (session.IsStatueHealing() && !session.GetEvents().room_change)
            {
                if (++paused_ticks > MAX_STATUE_TICKS)
                {
                    throw std::runtime_error("frame " + std::to_string(frame) + ": the goddess statue's pause didn't end within " +
                                             std::to_string(MAX_STATUE_TICKS) + " ticks");
                }
                const std::vector<std::string> sounds = Capture(session, *assets, frame).sounds;
                early_sounds.insert(early_sounds.end(), sounds.begin(), sounds.end());
                session.OnTick(pad);
                note_effect();
            }
            frames.push_back(Capture(session, *assets, frame));
            trace::Frame& t = frames.back();
            t.sounds.insert(t.sounds.begin(), early_sounds.begin(), early_sounds.end());
            t.effects = effects;
            t.health = state->health;
            std::vector<uint16_t> set, cleared;
            for (uint16_t flag = 0; flag < state->flags.Count(); ++flag)
            {
                if (before.IsSet(flag) != state->flags.IsSet(flag))
                {
                    (state->flags.IsSet(flag) ? set : cleared).push_back(flag);
                }
            }
            t.flags = trace::FlagChanges(set, cleared);
            const RoomSession::Events& events = session.GetEvents();
            t.tile_swaps.assign(events.tile_swaps.begin(), events.tile_swaps.end());
            // Every frame, not only on a reported swap: a map change nothing reported (an undo gone
            // wrong, a swap the events missed) must still show against the model
            if (session.GetRoom())
            {
                HashMap(session.GetRoom()->map, hashes);
            }
            t.heightmap_hash = hashes.heightmap_hash;
            t.map_hash = hashes.map_hash;
            for (const std::string& flag : s.watch_flags)
            {
                t.watched["flag." + flag] = state->flags.IsSet(WatchedFlag(flag)) ? 1 : 0;
            }
            for (const std::string& var : s.watch_vars)
            {
                t.watched["var." + var] = WatchedVar(*assets, var, [&state](world::Lifetime lifetime) -> const GameState::Values& {
                    return DeclaredValues(*state, lifetime);
                });
            }
            WatchDraw(s, session, t);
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

    // What the model's room load left: g_Flags' first bytes (as many as the engine's) and
    // g_ControllerPlayback
    struct ModelLoad
    {
        std::vector<uint8_t> flags;
        uint16_t playback = 0;
    };

    // The model's run, the engine's flag-hidden sprites and the items it parked (RunEngine) parked in
    // its slots, its room actions the release's own (RoomActionsFor) on the scenario's inputs
    std::vector<trace::Frame> RunModel(const Scenario& s, const std::string& snapshot, const std::string& release,
                                       const EngineLoad& engine, bool behaviours, const AssetSource& assets,
                                       ModelLoad& loaded)
    {
        const std::vector<int>& engine_hidden = engine.hidden;
        const std::vector<int>& engine_parked = engine.parked;
        const std::vector<uint8_t>& flags = engine.flags;
        const reference::Story& story = engine.story;
        const int start_speed = engine.start_speed;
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
        start.speed = static_cast<uint16_t>(start_speed);
        if (s.pit_arrival)
        {
            start.arrival_mode = 1; // HandleFloorPit's (floortypes.asm:305)
        }
        scenario::RoomLoad load;
        load.room_actions = s.room_actions ? &RoomActionsFor(release) : nullptr;
        load.previous_bgm = static_cast<uint8_t>(s.previous_music.value_or(0));
        load.original_room = static_cast<uint16_t>(s.original_room.value_or(s.room));
        load.pad2 = s.pad2;
        load.playback = s.playback;
        if (engine.tables_end)
        {
            const int to = ToModelSlot(*engine.tables_end, s.model_slots, model_slots);
            if (to >= 1)
            {
                load.tables_end = to;
            }
        }
        scenario::Make(world, ConfigFor(release), start, hidden, s.seed, to_model(engine_parked), flags, load);
        for (std::size_t i = 0; i < flags.size() && i < world.state.flagRam.size(); ++i)
        {
            loaded.flags.push_back(world.state.flagRam[i]);
        }
        loaded.playback = world.r.controllerPlayback;
        // The scenario's Lua conditions: the same host code as the engine's, a host of its own, on a
        // view of the model's RAM; the engine's mask of what it keeps (a game state: GAME_STATE, MEMORY)
        world.story = story;
        std::unique_ptr<script::ScriptHost> host;
        if (!s.lua_conditions.empty() && assets.GetScripts())
        {
            host = std::make_unique<script::ScriptHost>(assets.GetScripts(), [](const std::string&) {}, script::ScriptResources{},
                                                        script::ScriptHostOptions{lua_gc_stress, false, 1});
        }
        const int count = static_cast<int>(model_slots);
        const auto behaviour_data = assets.GetBehaviours();
        const cond_oracle::Oracle* oracle = OracleFor(release);
        world.lua = [&host, count, behaviour_data, oracle](scenario::World& w, int slot, uint8_t id) -> scenario::LuaResult {
            const auto found = lua_test::Conditions().find(id);
            if (found == lua_test::Conditions().end())
            {
                // The archive's conditions: the release's own handler
                const Cond::Condition* condition = behaviour_data ? behaviour_data->conditions.Find(id) : nullptr;
                if (!condition || condition->lua)
                {
                    return scenario::LuaResult::NONE;
                }
                return ModelCondition(w, slot, id, *condition, oracle);
            }
            if (!host)
            {
                return scenario::LuaResult::FAULT; // the archive's Lua didn't load
            }
            script::ScriptHost::FunctionRef function;
            try
            {
                function = host->Condition(found->second.where, found->second.text, id);
            }
            catch (const std::exception&)
            {
                return scenario::LuaResult::FAULT;
            }
            reference::RamWorld ram(std::span<uint8_t>(w.r.spr), count, std::span<uint8_t>(w.state.flagRam), w.story,
                                    w.r.rng, w.r.log, world::GAME_STATE | world::MEMORY);
            using Kind = script::ScriptHost::Outcome::Kind;
            switch (host->CallCondition(function, ram, slot - 1).kind)
            {
            case Kind::MET: return scenario::LuaResult::MET;
            case Kind::NOT_MET: return scenario::LuaResult::NOT_MET;
            case Kind::UNSUPPORTED: return scenario::LuaResult::UNSUPPORTED;
            case Kind::FAULT: break;
            }
            return scenario::LuaResult::FAULT;
        };
        std::vector<trace::Frame> frames;
        int extra_vblanks = 0; // the frames' VBlanks besides their own (FrameOut::vblanks)
        for (int frame = 0; frame < s.frames; ++frame)
        {
            // The frame count the engine's session starts at 0 (a ladder's sound every 4th frame)
            world.r.vblankCounterLow = static_cast<uint8_t>(frame + extra_vblanks);
            world.behaviours = behaviours && frame >= s.run_from;
            for (const scenario::FlagEvent& event : s.flag_events)
            {
                if (event.frame == frame)
                {
                    for (const int flag : event.set)
                    {
                        world.state.flagRam.at(static_cast<std::size_t>(flag >> 3)) |= static_cast<uint8_t>(1u << (flag & 7));
                    }
                    for (const int flag : event.clear)
                    {
                        world.state.flagRam.at(static_cast<std::size_t>(flag >> 3)) &= static_cast<uint8_t>(~(1u << (flag & 7)));
                    }
                }
            }
            // A frame for the model's host too (its Lua conditions' total, limits.dispatch), as the
            // engine's session begins one each frame
            if (host)
            {
                host->BeginFrame();
            }
            const scenario::FrameOut out = scenario::Frame(world, s.pads[static_cast<std::size_t>(frame)]);
            extra_vblanks += out.vblanks;
            frames.push_back(scenario::Capture(world, out, frame));
            trace::Frame& t = frames.back();
            for (const std::string& flag : s.watch_flags)
            {
                const uint16_t id = WatchedFlag(flag);
                t.watched["flag." + flag] = (world.state.flagRam.at(id >> 3) >> (id & 7)) & 1;
            }
            for (const std::string& var : s.watch_vars)
            {
                t.watched["var." + var] = WatchedVar(assets, var, [&world](world::Lifetime lifetime) -> const auto& {
                    return world.story.values[static_cast<int>(lifetime)];
                });
            }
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
                     "usage: %s --archive NAME=ARCHIVE.zip... [--rom RELEASE=ROM...] --snapshots DIR [--traces DIR] "
                     "[--model-frozen] [--lua-gc-stress] SCENARIO.yaml...\n",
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
        else if (arg == "--lua-gc-stress")
        {
            lua_gc_stress = true;
        }
        else if ((arg == "--archive" || arg == "--rom" || arg == "--snapshots" || arg == "--traces") && i + 1 < argc)
        {
            const std::string value = argv[++i];
            if (arg == "--archive" || arg == "--rom")
            {
                const auto equals = value.find('=');
                if (equals == std::string::npos)
                {
                    return Usage(argv[0]);
                }
                (arg == "--archive" ? archive_paths : rom_paths)[value.substr(0, equals)] = value.substr(equals + 1);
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
                const bool overlaid = !s.scripts.empty() || !s.lua.empty() || !s.lua_conditions.empty();
                if (overlaid)
                {
                    own = OpenSource(archive_paths[archive], ScriptFiles(s, archive_paths[archive]));
                }
                else if (!sources.count(archive))
                {
                    sources[archive] = OpenSource(archive_paths[archive]);
                }
                const EngineSource& source = overlaid ? own : sources[archive];
                SetLuaConditions(s);
                if (!s.lua_conditions.empty() && !source.assets->GetScripts())
                {
                    throw std::runtime_error(source.assets->GetScriptsError());
                }
                EngineLoad engine_load;
                const std::vector<trace::Frame> engine = RunEngine(s, source, engine_load);
                engine_frames = engine.size();
                for (const std::string& failure : scenario::CheckExpectations(s, release, engine, "engine"))
                {
                    problems.push_back("expected: " + failure);
                }
                // The same run again gives the same trace (behaviour design §9.3 D1)
                {
                    EngineLoad again_load;
                    const std::vector<trace::Frame> again = RunEngine(s, source, again_load);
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
                    ModelLoad model_load;
                    const std::vector<trace::Frame> model =
                        RunModel(s, snapshot, release, engine_load, behaviours, *source.assets, model_load);
                    if (!traces.empty())
                    {
                        WriteTrace(traces + "/" + s.id + "." + release + ".model.jsonl", model);
                    }
                    // The model's own check: the hand-derived expectations hold on its trace too (where
                    // its slots are the engine's)
                    if (s.model_slots.empty() && !s.model_snapshot && behaviours == s.behaviours)
                    {
                        for (const std::string& failure : scenario::CheckExpectations(s, release, model, "model"))
                        {
                            problems.push_back("model: expected: " + failure);
                        }
                    }
                    if (scenario::ModelOnlyLoad(s))
                    {
                        // The engine can't give the model's inputs (pad2, playback): each side has
                        // its own expectations, and the traces aren't compared
                        model_note = "the model alone loads with the second pad or a playback word";
                    }
                    else
                    {
                        // The load's flags and playback word, which the trace shows only as they
                        // change (the room actions write them before the first frame)
                        for (std::size_t i = 0; i < model_load.flags.size() && i < engine_load.loaded_flags.size(); ++i)
                        {
                            if (model_load.flags[i] != engine_load.loaded_flags[i])
                            {
                                char text[96];
                                std::snprintf(text, sizeof(text), "the load left g_Flags+$%02zX: engine $%02X, model $%02X", i,
                                              engine_load.loaded_flags[i], model_load.flags[i]);
                                problems.push_back(text);
                            }
                        }
                        if (model_load.playback != engine_load.loaded_playback)
                        {
                            problems.push_back("the load left g_ControllerPlayback: engine " +
                                               std::to_string(engine_load.loaded_playback) + ", model " +
                                               std::to_string(model_load.playback));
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
