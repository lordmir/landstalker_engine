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
//
// --own-colours (T7) instead runs the engine alone, each scenario twice: on the archive as it is, and with
// own colours (engine only: docs/assets_format.md, Palettes) in every room palette, every low sprite
// palette and the player's, and five sprite sheets redrawn in one. What the game does must not see them: the
// two traces must be the same in every field but the colours drawn (watch: drawn.*), and so must the
// sheets but for their pixels. Needs no --snapshots or --rom.

#include "EngineHooks.h"
#include "ModelCombat.h"
#include "ModelDriver.h"
#include "Scenario.h"

#include "ArchiveOverlay.h"
#include "limits/ImageChanges.h"
#include "AssetSource.h"
#include "SessionDraw.h"
#include "DriverClock.h"
#include "NewGame.h"
#include "RoomSession.h"
#include "SessionSounds.h"
#include "TickJournal.h"
#include "dialogue/TextPrinter.h"
#include "conditions/ConditionEval.h"
#include "items/ItemUseRunner.h"
#include "items/MenuWorld.h"
#include "conditions/RamWorld.h"
#include "conditions/m68k/ConditionOracle.h"
#include "combat/AiRom.h"
#include "combat/EnemyDamage.h"
#include "combat/Spawn.h"
#include "lua/LuaConditionBinding.h"
#include "ram_world.h"
#include "script/ScriptHost.h"

#include <landstalker/enemy_ai/EnemyAi.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <memory>

namespace
{
    using scenario::Scenario;

    // An archive, opened once, and what the engine's rooms spawn their entities from
    struct EngineSource
    {
        std::shared_ptr<const AssetSource> assets;
        RoomEntities::Data data;
        // The archive's sound bank, for each run's MusicClock (DriverClock: the game's wait on the
        // driver, RestoreBGM's), read and parsed once
        std::shared_ptr<const ClockBank> clock_bank;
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
        // (EB fix-up) Files replaced whole, then the edits of the archive's text (or of a file above)
        for (const auto& [path, text] : s.files)
        {
            changes[path] = text;
        }
        for (const Scenario::Edit& edit : s.edits)
        {
            std::string text;
            if (const auto found = changes.find(edit.file); found != changes.end() && found->second)
            {
                text = *found->second;
            }
            else
            {
                const ArchiveOverlay original(archive, {});
                const auto bytes = original.Read(edit.file);
                if (!bytes)
                {
                    throw std::runtime_error(s.id + ": edits: the archive has no " + edit.file);
                }
                text.assign(bytes->begin(), bytes->end());
            }
            std::size_t replaced = 0;
            for (std::size_t at = text.find(edit.replace); at != std::string::npos; at = text.find(edit.replace, at + edit.with.size()))
            {
                text.replace(at, edit.replace.size(), edit.with);
                ++replaced;
            }
            if (replaced == 0)
            {
                throw std::runtime_error(s.id + ": edits: " + edit.file + " has no \"" + edit.replace + "\"");
            }
            changes[edit.file] = text;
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

    // (API 10) The release's enemy AI bank on the 68000 oracle (combat/AiRom.h) for the model's
    // enemy AI: its ROM kept with it; null without --rom
    struct AiRom
    {
        std::vector<uint8_t> rom;
        std::unique_ptr<ai_rom::Runner> runner;
    };
    ai_rom::Runner* AiRunnerFor(const std::string& release)
    {
        static std::map<std::string, std::unique_ptr<AiRom>> runners;
        auto& entry = runners[release];
        if (!entry)
        {
            const auto path = rom_paths.find(release);
            if (path == rom_paths.end())
            {
                return nullptr;
            }
            entry = std::make_unique<AiRom>();
            entry->rom = cond_oracle::LoadRom(path->second);
            entry->runner = std::make_unique<ai_rom::Runner>(entry->rom);
        }
        return entry->runner.get();
    }

    // (M0) The release's own action button, HandleAttack, ProcessDeadEnemies and EB_Loot for the
    // model (ModelCombat.h), its ROM analysed once; null without --rom
    model_combat::Machine* CombatFor(const std::string& release)
    {
        static std::map<std::string, std::unique_ptr<model_combat::Machine>> machines;
        auto& machine = machines[release];
        if (!machine)
        {
            const auto path = rom_paths.find(release);
            if (path == rom_paths.end())
            {
                return nullptr;
            }
            machine = std::make_unique<model_combat::Machine>(cond_oracle::LoadRom(path->second));
        }
        return machine.get();
    }

    // The model's RAM as the AI bank's code reads and writes it; its thunks the model's own OnTick
    // and LoadSpriteBehaviour, and a hit TryHitPlayer queues logged as the model's ContactDamage
    // (the trace's hit_attacker)
    class ModelAiMemory : public ai_rom::Memory
    {
    public:
        explicit ModelAiMemory(scenario::World& w) : w(w) {}
        uint8_t& Sprite(uint32_t offset) override { return w.r.spr.at(offset); }
        uint16_t& Rng() override { return w.r.rng; }
        uint8_t& HurtTimer() override { return w.r.playerHurtTimer; }
        uint8_t& PendingHit() override { return w.r.playerPendingHit; }
        void OnTick(uint32_t a5) override { scenario::OnTick(w, static_cast<int>(a5 / lsgm::SPRITE_SIZE)); }
        void LoadBehaviour(uint32_t a5) override { lsbm::LoadSpriteBehaviour(w.r, a5); }
        void PendingHitWritten(uint32_t a5) override { w.r.log.push_back("ContactDamage:" + std::to_string(a5 / lsgm::SPRITE_SIZE)); }
        // (CB9) The ambushers' and drainers' calls out of the bank: the model's own
        // ValidateSpritePosition, RemoveHealth (sub.w; bcc; clr.w: its HUD refresh draws nothing
        // here), AddStatusEffect and PlayerDeath (damage_model.h), and trap #0's sound
        uint8_t& PlayerAnimation() override { return w.r.playerAnimation; }
        bool ValidatePosition(uint32_t a5) override { return !lsgm::ValidateSpritePosition(w.r, w.r.config, a5).carry; }
        void RemoveHealth(uint32_t a5, uint16_t amount) override
        {
            const uint16_t health = w.r.w(a5 + lsgm::off::CurrentHealth);
            w.r.sw(a5 + lsgm::off::CurrentHealth, health > amount ? static_cast<uint16_t>(health - amount) : uint16_t{0});
        }
        void AddStatusEffect(uint8_t bit) override { lsdm::AddStatusEffect(w.r, w.damage, bit); }
        void PlayerDeath() override { lsdm::PlayerDeath(w.r); }
        void Sound(uint16_t id) override { lsgm::detail::LogSound(w.r, static_cast<uint8_t>(id)); }
        void CalcHitbox(uint32_t a1) override { lsgm::CalcSpriteHitbox(w.r, a1); }
        // (CB10) InitSpawnedSprite (spritebehaviours.asm:2535-2562) on the slot SpawnSmallProjectile's
        // FindFreeSpriteSlot (the ROM's, run on this RAM) found: StateFlags, InteractFlags, AnimCtrl 1,
        // SpriteType; the graphic, AnimFlags, size and height its tables give the type (the
        // snapshot's J, from the release's ROM); CalcSpriteHitbox, SetSpriteRotationAnimFlags,
        // RF_LAYOUT_DIRTY, the $FFFF end kept past it, LoadSpriteBehaviour. A slot past the list's
        // end is the list's now (UpdateEntities reaches it this frame).
        void InitSpawned(uint32_t a1, uint8_t type) override
        {
            lsbm::BRam& r = w.r;
            const auto look = w.room.spawn_looks.find(type);
            if (look == w.room.spawn_looks.end())
            {
                throw std::runtime_error("the snapshot has no look for spawned type " + std::to_string(type));
            }
            r.sb(a1 + lsgm::off::StateFlags, 0);
            r.sb(a1 + lsgm::off::InteractFlags, 0);
            r.sb(a1 + lsgm::off::AnimCtrl, 0x01);
            r.sb(a1 + lsgm::off::SpriteType, type);
            r.sb(a1 + lsgm::off::SpriteGraphic, static_cast<uint8_t>(look->second[0]));
            r.sb(a1 + lsbm::boff::AnimFlags, static_cast<uint8_t>(look->second[3]));
            r.sb(a1 + lsgm::off::RotationAndSize, static_cast<uint8_t>(r.b(a1 + lsgm::off::RotationAndSize) | look->second[1]));
            r.sb(a1 + lsgm::off::Height, static_cast<uint8_t>(look->second[2]));
            lsgm::CalcSpriteHitbox(r, a1);
            lsbm::SetSpriteRotationAnimFlags(r, a1, r.b(a1 + lsgm::off::RotationAndSize));
            r.sb(a1 + lsbm::boff::RenderFlags, static_cast<uint8_t>(r.b(a1 + lsbm::boff::RenderFlags) | 0x80));
            if (a1 + lsgm::SPRITE_SIZE < r.spr.size() && r.w(a1 + lsgm::SPRITE_SIZE) == 0)
            {
                r.sw(a1 + lsgm::SPRITE_SIZE, 0xFFFF);
            }
            lsbm::LoadSpriteBehaviour(r, a1);
            const int slot = static_cast<int>(a1 / lsgm::SPRITE_SIZE);
            if (slot >= w.count)
            {
                w.count = slot + 1;
            }
        }
        // LoadMagicSwordEffect and LoadProjectilePalette: VRAM and CRAM, which the model hasn't
        void LoadSwordEffect(uint32_t, uint8_t) override {}
        void LoadProjectilePalette(uint8_t) override {}
        // (CB12B) The bosses' calls: LoadPal3Low and Gola's CRAM writes (CRAM, which the model
        // hasn't); g_ControllerPlayback (Gola's dive waits for it to end) the model's own word. The
        // set pieces the model doesn't run (ScreenShake's 128 frozen frames, PlaybackInput's stun,
        // DoTileSwap's map): met, the model leaves (the engine's alone from there)
        void LoadPal3Low() override {}
        void WriteCram(uint8_t, uint16_t) override {}
        uint8_t& Playback(int byte) override { return reinterpret_cast<uint8_t*>(&playback)[byte]; }
        void ScreenShake() override { throw model_combat::Unmodelled("the AI's ScreenShake (128 frozen frames)"); }
        void PlaybackInput(uint8_t sequence) override
        {
            throw model_combat::Unmodelled("the AI's PlaybackInput " + std::to_string(sequence));
        }
        void TileSwap(uint8_t swap) override { throw model_combat::Unmodelled("the AI's DoTileSwap " + std::to_string(swap)); }

    private:
        scenario::World& w;
        // g_ControllerPlayback's bytes, big-endian, from the model's word (read only: the AI bank
        // only tests it)
        std::array<uint8_t, 2> playback{static_cast<uint8_t>(w.r.controllerPlayback >> 8), static_cast<uint8_t>(w.r.controllerPlayback)};
    };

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
    // g_Inventory, g_ControllerPlayback, and g_TriggerSprite2LastPos as $74's declared value), its writes
    // (sprite fields, flags, the memory) put back and its sounds logged as the model's PlaySound logs
    // them. Where the engine stops for what it doesn't keep (POLICY: its mask, a game state, declared
    // values and the playback), the model stops too, decided by the reference evaluator over the same
    // RAM (conditions/RamWorld.h: the condition file's terms in order, as the engine reads them), not
    // by the engine's code.
    // What the model keeps of what a condition reads (the engine's EngineWorld::Available with a game
    // state and the playback): the game state, the declared values, the playback, PrevAction (the
    // model's UpdateSpriteFrame and :43 keep it), the chests opened (the story's) and an entity's
    // health (CurrentHealth: the engine's enemy damage keeps it, CB7); and (M0) the action word's
    // attack bits and take-damage bit, which the model's :31, :33 and :42 now write (ModelCombat.h,
    // damage_model.h), as the engine's do. (A condition of the archive's also reads g_PlayerHurtTimer
    // and g_PlayerAnimation, PLAYER_STATUS: ModelCondition gives them)
    uint32_t ModelFeatures()
    {
        return world::GAME_STATE | world::MEMORY | world::PLAYBACK | world::PREV_ACTION | world::CHEST_INDEX | world::HEALTH |
               world::ATTACK_BITS | world::DAMAGE_BIT;
    }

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
        // g_ChestOpenFlags (the story's: the new game's)
        for (std::size_t i = 0; i < w.story.chests.size() && i < static_cast<std::size_t>(ram::CHEST_BYTES); ++i)
        {
            state.ram.SetU8(ram::CHEST_OPEN_FLAGS + static_cast<uint32_t>(i), w.story.chests[i]);
        }
        // g_ControllerPlayback, g_PlayerHurtTimer and g_PlayerAnimation ($8A's: :42 and :45 keep them)
        state.SetPlayback(w.r.controllerPlayback);
        state.SetPlayerHurtTimer(w.r.playerHurtTimer);
        state.SetPlayerAnimation(w.r.playerAnimation);
        state.self_entity = slot - 1;
        // POLICY: where the engine stops
        try
        {
            RamState scratch = state;
            ram_world::Run(condition, scratch, ModelFeatures() | world::PLAYER_STATUS);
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
        // The action button's values and the rooms' characters (PlayerActions: :31). The model runs
        // the release's own action button (ModelCombat.h), but not the pick-up, chest, talk or sign
        // it starts: a scenario that presses A or C at one of those is the engine's alone
        if (!assets->GetActionRulesError().empty())
        {
            throw std::runtime_error(path + ": " + assets->GetActionRulesError());
        }
        source.data.actions = std::shared_ptr<const ActionRules>(assets, &assets->GetActionRules());
        source.data.room_characters = [assets](uint16_t room) { return assets->GetRoomCharacters(room); };
        source.data.room_shop = [assets](uint16_t room) { return assets->GetShopRecord(room); };
        // The archive's sound bank parsed once, for its scenarios' own copies of it too (unless one
        // changes a sound file)
        static std::map<std::string, std::shared_ptr<const ClockBank>> clock_banks;
        const bool own_sound = std::any_of(changes.begin(), changes.end(), [](const auto& c) { return c.first.rfind("sound/", 0) == 0; });
        std::shared_ptr<const ClockBank> clock_bank = own_sound ? nullptr : clock_banks[path];
        if (!clock_bank)
        {
            clock_bank = ReadClockBank(assets->GetSoundBank());
            if (!own_sound)
            {
                clock_banks[path] = clock_bank;
            }
        }
        source.clock_bank = clock_bank;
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
        // The chests' indices and contents as AssetSource::GetRoom gives the room's own (and the
        // model's archive, with the entities in the room's file, does: _chkChest), so that a chest
        // injected or changed to one has them too: RoomChestOffsets' byte for the original room
        // plus the chests before it
        const AssetSource::ChestTable& chests = assets.GetChestTable();
        if (room.info.original < chests.offsets.size())
        {
            const EntityTypes& types = assets.GetEntityTypes();
            const EntitySpawnRules& rules = assets.GetEntitySpawnRules();
            uint8_t set_up = 0;
            for (RoomEntity& entity : room.entities)
            {
                const auto type = types.find(entity.type);
                entity.chest_index.reset();
                entity.chest_found.reset();
                if (entity.type >= rules.first_item_type || type == types.end() || type->second.sprite != rules.chest_sprite)
                {
                    continue;
                }
                const auto chest = static_cast<uint8_t>(chests.offsets[room.info.original] + set_up++);
                entity.chest_index = chest;
                if (chest < chests.contents.size())
                {
                    entity.chest_found = chests.contents[chest];
                }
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

    // g_PlayerStatus' ailments, the trace's status (STATUS_POISON to STATUS_NOHEAL, bits 0-4)
    constexpr uint8_t STATUS_AILMENTS = (1 << (GameState::STATUS_NOHEAL + 1)) - 1;

    // Sound effects as RoomSession queues them (its ids)
    constexpr uint8_t SND_JUMP = 0x53;
    constexpr uint8_t SND_FALL = 0x54;
    constexpr uint8_t SND_CLIMB = 0x5D;
    constexpr uint8_t SND_LAND = 0x5E;

    // (watch: drawn) Where each frame's render goes (--draw-shots), and the run's name in it
    std::string draw_shots_dir;
    std::string draw_shots_label;

    // What the engine draws of the watched sprites (watch: drawn): SessionDraw::Look
    void WatchDrawn(const scenario::Scenario& s, const RoomSession& session, SessionDraw& draw, int frame, trace::Frame& t)
    {
        draw.Show(session);
        for (const int id : s.watch_drawn)
        {
            const SessionDraw::Seen seen = draw.Look(session, id);
            const std::string name = "drawn." + std::to_string(id);
            t.watched[name] = seen.shown ? 1 : 0;
            t.watched[name + ".frame"] = seen.frame;
            t.watched[name + ".hflip"] = seen.hflip ? 1 : 0;
            t.watched[name + ".dx"] = seen.dx;
            t.watched[name + ".dy"] = seen.dy;
            t.watched[name + ".posed"] = seen.posed ? 1 : 0;
            t.watched[name + ".palette"] = seen.palette;
        }
        t.watched["drawn.missing"] = static_cast<int64_t>(draw.CountMissing());
        if (!draw_shots_dir.empty())
        {
            char name[32];
            std::snprintf(name, sizeof name, "_%04d.bmp", frame);
            draw.SaveBmp(draw_shots_dir + "/" + draw_shots_label + name);
        }
        // (watch: screen) The frame in its colours, the HUD over it: SessionDraw::LookAtScreen
        if (s.watch_screen)
        {
            std::string shot;
            if (!draw_shots_dir.empty())
            {
                char name[40];
                std::snprintf(name, sizeof name, "_%04d_screen.bmp", frame);
                shot = draw_shots_dir + "/" + draw_shots_label + name;
            }
            const SessionDraw::Screen screen = draw.LookAtScreen(session, shot);
            t.watched["drawn.backdrop"] = screen.backdrop;
            t.watched["drawn.flat"] = screen.backdrop >= 0 && screen.unflashed == 0 ? 1 : 0;
            t.watched["drawn.black"] = screen.black > 0 ? 1 : 0;
            t.watched["drawn.sprites.brightest"] = screen.sprite_brightest;
            t.watched["drawn.hud.brightest"] = screen.hud_brightest;
            t.watched["drawn.hud.darkest"] = screen.hud_darkest;
        }
    }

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

    // The Spell Book's ripple on the frame (watch: wave, the engine's alone), as the game's shift
    // leaves each line's word
    void WatchWave(const scenario::Scenario& s, const RoomSession& session, trace::Frame& t)
    {
        if (s.watch_wave.empty())
        {
            return;
        }
        const auto& wave = session.GetScreenWave();
        t.watched["wave"] = wave ? 1 : 0;
        for (const int line : s.watch_wave)
        {
            t.watched["wave." + std::to_string(line)] = wave ? wave->effect->Word(wave->frame, line) >> wave->effect->GetShift() : 0;
        }
    }

    // The action button's state after the frame (watch: action, the engine's alone)
    void WatchAction(const RoomSession& session, const GameState& state, trace::Frame& t)
    {
        const SpritePose& pose = session.GetPlayer().GetPose();
        t.watched["player.animation"] = static_cast<int64_t>(pose.animation);
        t.watched["player.frame"] = static_cast<int64_t>(pose.frame);
        t.watched["player.hflip"] = pose.hflip ? 1 : 0;
        const PlayerActions& actions = session.GetActions();
        t.watched["swing_frame"] = actions.SwingFrame();
        t.watched["sword_mask"] = actions.SwordButtonMask();
        t.watched["sword_charge"] = state.transient.sword_charge;
        t.watched["charged_sword"] = state.transient.combat.charged_sword;
        t.watched["golden_statue_timer"] = state.transient.combat.golden_statue_timer;
        const std::vector<TextRequest>& texts = session.GetEvents().texts;
        t.watched["texts"] = static_cast<int64_t>(texts.size());
        t.watched["text.speaker"] = texts.empty() || !texts[0].speaker ? -1 : *texts[0].speaker;
        t.watched["text.slot"] = texts.empty() ? -1 : texts[0].slot;
        t.watched["text.sign"] = !texts.empty() && texts[0].kind == TextRequest::Kind::SIGN ? 1 : 0;
        t.watched["text.string"] = texts.empty() || !texts[0].string_id ? -1 : *texts[0].string_id;
        // A shop's placeholder (TextRequest::Kind::SHOP): its item and price; g_ShopItemId; the gold;
        // the door's shop event checked (1 OnEnter, 2 OnLeave, 3 OnSteal; 0 none)
        t.watched["text.shop"] = !texts.empty() && texts[0].kind == TextRequest::Kind::SHOP ? 1 : 0;
        t.watched["text.item"] = texts.empty() || !texts[0].item ? -1 : *texts[0].item;
        t.watched["text.number"] = texts.empty() || !texts[0].number ? -1 : static_cast<int64_t>(*texts[0].number);
        t.watched["shop_item"] = actions.ShopItem();
        t.watched["gold"] = state.gold;
        const std::optional<std::string>& shop_event = session.GetEvents().shop_event;
        t.watched["shop_event"] = !shop_event ? 0 : *shop_event == "OnEnter" ? 1 : *shop_event == "OnLeave" ? 2 : *shop_event == "OnSteal" ? 3 : -1;
        t.watched["carry_phase"] = actions.CarryPhase();
        t.watched["carried"] = actions.Carried() ? *actions.Carried() : -1;
        // The room palette (line 0) as shown (a lit room's, the shops' NoMoneyDarken/Brighten, the
        // Spell Book's pulse) and the fades' darkness (0 none to 7 black)
        for (std::size_t slot = 0; slot < session.GetPalette().words.size(); ++slot)
        {
            t.watched["palette." + std::to_string(slot)] = session.GetPalette().words[slot];
        }
        t.watched["action.darkness"] = session.GetDarkness();
        t.watched["throw_behaviour"] = actions.ThrowBehaviour();
        const std::vector<uint8_t>& music = session.GetEvents().action_sounds;
        t.watched["action_sound"] = music.empty() ? -1 : music[0];
    }

    // (M0) The sword's state after the frame (watch: sword, both sides)
    void WatchSword(const RoomSession& session, const GameState& state, trace::Frame& t)
    {
        const PlayerActions& actions = session.GetActions();
        t.watched["swing_frame"] = actions.SwingFrame();
        t.watched["sword_mask"] = actions.SwordButtonMask();
        t.watched["sword_charge"] = state.transient.sword_charge;
        t.watched["charged_sword"] = state.transient.combat.charged_sword;
        t.watched["gold"] = state.gold;
    }

    // (CB11) The quake and the effect tiles after the frame (watch: quake, the engine's alone)
    void WatchQuake(const RoomSession& session, const GameState& state, trace::Frame& t)
    {
        const combat::QuakeDebris* debris = session.GetQuakeDebris();
        t.watched["quake"] = session.QuakeRunning() ? 1 : 0;
        int64_t pieces = 0;
        if (debris)
        {
            for (const auto& piece : debris->GetPieces())
            {
                pieces += piece.tile != 0;
            }
        }
        t.watched["quake.pieces"] = pieces;
        t.watched["quake.first"] = debris ? static_cast<int64_t>(debris->GetFirstEntry()) : -1;
        t.watched["quake.shake"] = session.GetPlaneShake();
        t.watched["quake.waves"] = debris ? debris->GetWaves() : 0;
        t.watched["vdp_entries"] = static_cast<int64_t>(session.GetVdpEntries());
        t.watched["effect.f180"] = static_cast<int64_t>(state.transient.combat.effect_tiles.f180);
        t.watched["effect.9880"] = static_cast<int64_t>(state.transient.combat.effect_tiles.x9880);
        const auto& sword = state.equipped[GameState::SWORD];
        t.watched["equipped_sword"] = sword ? *sword : 0;
        for (const RoomSession::ShownSprite& sprite : session.GetSprites())
        {
            const int64_t n = sprite.entity ? static_cast<int64_t>(*sprite.entity) + 1 : 0;
            t.watched["overlay." + std::to_string(n)] = sprite.burn_frame ? static_cast<int64_t>(*sprite.burn_frame) : -1;
        }
        const auto colours = session.GetPlayerPaletteFx(PaletteLine{});
        t.watched["palette2.13"] = colours && colours->words[13] != 0 ? colours->words[13] : -1;
    }

    // (CB12B) The bosses' set pieces after the frame (watch: boss, the engine's alone)
    void WatchBoss(const RoomSession& session, trace::Frame& t)
    {
        t.watched["shake"] = session.ShakeRunning() ? 1 : 0;
        t.watched["shake.offset"] = session.GetPlaneShake();
        t.watched["cram.0"] = session.GetPalette().words[0];
        t.watched["cram.15"] = session.GetPalette().words[15];
        const auto& low = session.GetEntities().GetLine3Low();
        t.watched["pal3.2"] = low ? static_cast<int64_t>((*low)[0]) : -1;
    }

    // (xf stage 5) The player's appearance after the frame (watch: look, the engine's alone)
    void WatchLook(const RoomSession& session, const GameState& state, trace::Frame& t)
    {
        const GameState::Transient& transient = state.transient;
        t.watched["player.graphic"] = transient.look.graphic;
        t.watched["player.anim_ctrl"] = transient.look.anim_ctrl;
        t.watched["player.sprite_type"] = transient.look.sprite_type;
        t.watched["player.anim_flags"] = transient.look.anim_flags;
        t.watched["player.no_draw"] = transient.combat.no_draw ? 1 : 0;
        t.watched["locks"] = (transient.pickup_locked ? 1 : 0) | (transient.attack_locked ? 2 : 0) | (transient.menu_locked ? 4 : 0);
        const RoomSession::ShownSprite* shown = session.GetPlayerSprite();
        t.watched["player.tiles_graphic"] = shown ? static_cast<int64_t>(shown->player_graphic) : -1;
        t.watched["player.palette_changed"] = session.GetEvents().player_palette_changed ? 1 : 0;
        t.watched["in_menu"] = session.InMenu() ? 1 : 0;
        t.watched["room"] = session.GetRoom() ? static_cast<int64_t>(session.GetRoom()->info.index) : -1;
    }

    // (EB fix-up) Each entity's enemy AI side after the frame (watch: ai, the engine's alone): what it
    // is drawn as (the room's lists), its SpriteType, and the AI's words the trace doesn't carry
    void WatchAi(const RoomSession& session, trace::Frame& t)
    {
        const auto& drawn = session.GetEntities().GetEntities();
        const auto& ai = session.GetBehaviours().GetEntities();
        const SpriteList& bodies = session.GetBodies();
        // The AI's own lists' lengths, the room's lists' aside (an undone spawn leaves none longer)
        t.watched["ai.bodies"] = static_cast<int64_t>(bodies.size()) - 1;
        t.watched["ai.entities"] = static_cast<int64_t>(ai.size());
        for (std::size_t i = 0; i < drawn.size(); ++i)
        {
            const std::string at = "ai." + std::to_string(i + 1) + ".";
            t.watched[at + "sprite"] = drawn[i].sprite;
            t.watched[at + "drawable"] = drawn[i].drawable ? 1 : 0;
            t.watched[at + "anim_flags"] = drawn[i].animation_flags;
            t.watched[at + "line"] = session.GetEntities().GetLine(i);
            // (xf stage 3) The tile slot it draws from and the priority its piece buffer holds
            t.watched[at + "tile_owner"] = static_cast<int64_t>(session.GetEntities().TileOwner(i)) + 1;
            t.watched[at + "priority"] = drawn[i].high_priority ? 1 : 0;
            if (i + 1 < bodies.size())
            {
                t.watched[at + "type"] = bodies[i + 1].sprite_type;
                t.watched[at + "anim_ctrl"] = bodies[i + 1].anim_ctrl;
            }
            if (i < ai.size())
            {
                t.watched[at + "frame_dirty"] = ai[i].ai_frame_dirty ? 1 : 0;
                // (xf stage 3) The scripts' type (Dialogue & $3FF: the AI dispatch's, Lua's type)
                t.watched[at + "script_type"] = ai[i].type;
                t.watched[at + "repeat_word"] = ai[i].ai_repeat_word;
                t.watched[at + "tile_source"] = ai[i].ai_tile_source ? static_cast<int64_t>(*ai[i].ai_tile_source) : -1;
            }
        }
    }

    // The status effects after the frame (watch: status, both sides)
    void WatchStatus(const RoomSession& session, const GameState& state, trace::Frame& t)
    {
        const GameState::Transient::Combat& combat = state.transient.combat;
        t.watched["status.poison_steps"] = combat.poison_steps;
        t.watched["status.poison_hits_left"] = combat.poison_hits_left;
        t.watched["status.paralysis_timer"] = combat.paralysis_timer;
        t.watched["status.boots_steps"] = combat.boots_steps;
        t.watched["status.icon_counter"] = combat.status_icon_counter;
        t.watched["status.icon"] = combat.effect_tiles.a280;
        int64_t shown = -1;
        for (const RoomSession::ShownSprite& sprite : session.GetSprites())
        {
            if (!sprite.entity && sprite.status_icon)
            {
                shown = static_cast<int64_t>(*sprite.status_icon);
            }
        }
        t.watched["status.icon_shown"] = shown;
        t.watched["status.palette0"] = session.GetPalette().words[0];
    }

    // Friday's animation after the frame, and what its step did (watch: friday, the engine's alone)
    void WatchFriday(const RoomSession& session, const GameState& state, trace::Frame& t)
    {
        const GameState::Transient::Friday& friday = state.transient.friday;
        t.watched["friday.current"] = friday.current;
        t.watched["friday.next"] = friday.next;
        t.watched["friday.framecount"] = friday.framecount;
        t.watched["friday.x"] = friday.x;
        t.watched["friday.y"] = friday.y;
        t.watched["friday.steps"] = friday.steps;
        const friday::Frame& step = session.GetFridayFrame();
        t.watched["friday.stepped"] = step.stepped ? 1 : 0;
        t.watched["friday.tiles"] = static_cast<int64_t>(step.tiles.size());
        t.watched["friday.frame"] = step.tiles.empty() ? -1 : step.tiles[0].frame;
        t.watched["friday.sound"] = step.sounds.empty() ? -1 : step.sounds[0];
        t.watched["friday.cram"] = static_cast<int64_t>(step.cram.size());
        t.watched["friday.colour"] = step.cram.empty() ? -1 : step.cram[0].colour;
        t.watched["friday.line0.0"] = session.GetPalette().words[0];
        t.watched["friday.line0.15"] = session.GetPalette().words[15];
        t.watched["blanked"] = session.IsScreenBlanked() ? 1 : 0;
    }

    // The collapse's end and what follows it, after the frame (watch: faint, the engine's alone):
    // faint.collapse, the end's branch the frame ran (combat::CollapseOutcome::Kind: 0 none, 1 the
    // count, 2 a pose, 3/4 the duel's, 5 the rescue, 6 the stall, 7 the revive, 8 game over; -1 the
    // call not run); faint.revived, the health healed (-1 none); faint.busy, the frame not over
    // (RoomSession::IsBusy); game_over; darkness (0 none to 7 black); the room shown; the player's pose
    // and the sound commands played
    void WatchFaint(const RoomSession& session, trace::Frame& t)
    {
        const RoomSession::Events& events = session.GetEvents();
        t.watched["faint.collapse"] = events.collapse ? static_cast<int64_t>(*events.collapse) : -1;
        t.watched["faint.revived"] = events.revived ? static_cast<int64_t>(*events.revived) : -1;
        t.watched["faint.busy"] = session.IsBusy() ? 1 : 0;
        t.watched["game_over"] = session.IsGameOver() ? 1 : 0;
        t.watched["darkness"] = session.GetDarkness();
        t.watched["room"] = session.GetRoomIndex();
        const SpritePose& pose = session.GetPlayer().GetPose();
        t.watched["player.animation"] = static_cast<int64_t>(pose.animation);
        t.watched["player.frame"] = static_cast<int64_t>(pose.frame);
        t.watched["player.hflip"] = pose.hflip ? 1 : 0;
        const std::vector<uint8_t>& music = events.action_sounds;
        t.watched["action_sound"] = music.empty() ? -1 : music[0];
    }

    // The cutscenes after the frame (watch: cutscene, the engine's alone)
    void WatchCutscene(const RoomSession& session, const GameState& state, trace::Frame& t)
    {
        const RoomSession::Events& events = session.GetEvents();
        const std::optional<uint16_t> running = session.GetCutsceneId();
        t.watched["cutscene"] = running ? static_cast<int64_t>(*running) : -1;
        t.watched["cutscene.started"] = events.cutscene_started ? static_cast<int64_t>(*events.cutscene_started) : -1;
        t.watched["cutscene.ended"] = events.cutscene_ended ? static_cast<int64_t>(events.cutscene_ended->first) : -1;
        t.watched["cutscene.abandoned"] = events.cutscene_ended && events.cutscene_ended->second ? 1 : 0;
        t.watched["darkness"] = session.GetDarkness();
        t.watched["blanked"] = session.IsScreenBlanked() ? 1 : 0;
        t.watched["room"] = session.GetRoomIndex();
        t.watched["original_room"] = state.original_room;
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
            slot.health = body.health;
            slot.combat = body.combat_flags;
            slot.ai_state = body.ai_state;
            slot.ai_counter = body.ai_counter;
            slot.end = body.list_end ? 1 : 0;
            t.slots.push_back(slot);
        }
        t.controls = hooks::Controls(session);
        t.playback = hooks::Playback(session);
        const RoomSession::Events& events = session.GetEvents();
        // Pending after the frame (the player's copy is the state's once :42 has run)
        if (const PendingHit& hit = player.GetPendingHit(); hit.pending)
        {
            t.pending_hit = trace::Hit{hit.strength, hit.attacker, hooks::HitCode(hit)};
        }
        // The hit :42 took, as it found it (RoomSession::Events::pending_hit)
        if (events.player_damage && events.pending_hit &&
            (events.player_damage->kind == combat::PlayerDamageOutcome::Kind::HIT ||
             events.player_damage->kind == combat::PlayerDamageOutcome::Kind::DEATH))
        {
            t.hit_taken = trace::Hit{events.pending_hit->strength, events.pending_hit->attacker, events.pending_hit->code};
            t.hit_damage = events.player_damage->damage;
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
        // The same map as the last time hashes the same: compared whole, so a change nothing reported still shows. (The
        // binding names every member: one added to RoomMap stops the compile here until it is compared too)
        static RoomMap last;
        static uint32_t last_height = 0, last_layers = 0;
        static bool kept = false;
        const auto members = [](const RoomMap& m) {
            const auto& [left, top, width, height, foreground, background, heightmap_width, heightmap_height, heightmap] = m;
            return std::tie(left, top, width, height, foreground, background, heightmap_width, heightmap_height, heightmap);
        };
        if (kept && members(last) == members(map))
        {
            t.heightmap_hash = last_height;
            t.map_hash = last_layers;
            return;
        }
        t.heightmap_hash = trace::HashHeightmap([&map](int x, int y) { return map.GetHeightmapCell(x, y); });
        t.map_hash = trace::HashLayers([&map](bool background, int x, int y) -> uint16_t {
            const int lx = x - map.left, ly = y - map.top;
            if (lx < 0 || ly < 0 || lx >= map.width || ly >= map.height)
            {
                return 0;
            }
            return (background ? map.background : map.foreground)[static_cast<std::size_t>(ly * map.width + lx)];
        });
        last = map;
        last_height = t.heightmap_hash;
        last_layers = t.map_hash;
        kept = true;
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
        // The later sprites (1-based) the other flag pass ended the list at too (its $FFFF), and
        // whether _checkAndHide clears every later slot (spawn_rules.yaml's
        // flag_hides_clear_later_slots: FIX_SPRITE_HIDE) or keeps them behind the end
        std::vector<int> later_ends;
        bool hide_clears_later = true;
        // The room's permanent switches (flags.permanent_switches: a flag and the sprite, 1-based),
        // which the model's CheckPermanentSwitchFlags tests against its own flags
        std::vector<std::pair<uint16_t, int>> permanent_switches;
        reference::Story story;
        // The player's walking speed as frame 0 starts (g_PlayerSpeed, which the game carries over
        // from the room before)
        int start_speed = 0;
        // What the model's damage reads (lsdm::DamageRam): Player_Defence for the armour worn, the
        // boots worn; and g_PlayerStatus
        uint16_t defence = 0x100;
        uint8_t boots = 0;
        uint8_t status = 0;
        // And the status effects' (the ring worn, the counts and the icon's as the load left them)
        uint8_t ring = 0;
        GameState::Transient::Combat counts;
        // The room's entities as it loaded (what the controller read's H counts: ControllerEntropy)
        std::size_t entities = 0;
        // (M0) The sword's RAM as the load left it, for the model's action button and HandleAttack:
        // g_EquippedSword, g_SwordChargeMeter, g_ChargedSwordW, g_GoldenStatueTimer and
        // g_LockPlayerActions (bit 0 no pick-up, bit 1 no attack)
        uint8_t sword = 0;
        uint16_t sword_charge = 0, charged_sword = 0, golden_statue_timer = 0;
        uint8_t lock_actions = 0;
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
        for (const int chest : s.chests)
        {
            for (std::size_t index = chest < 0 ? 0 : static_cast<std::size_t>(chest);
                 index < (chest < 0 ? state->chests.Count() : static_cast<std::size_t>(chest) + 1); ++index)
            {
                state->chests.Set(static_cast<uint16_t>(index));
            }
        }
        if (s.max_health)
        {
            state->max_health = static_cast<uint16_t>(*s.max_health);
        }
        if (s.health)
        {
            state->health = static_cast<uint16_t>(*s.health);
        }
        if (s.status)
        {
            state->status = static_cast<uint8_t>(*s.status);
        }
        if (s.equip_sword)
        {
            state->equipped[GameState::SWORD] = static_cast<uint16_t>(*s.equip_sword);
        }
        if (s.equip_ring)
        {
            state->equipped[GameState::RING] = static_cast<uint16_t>(*s.equip_ring);
        }
        if (s.equip_boots)
        {
            state->equipped[GameState::BOOTS] = static_cast<uint16_t>(*s.equip_boots);
        }
        if (s.equip_armour)
        {
            state->equipped[GameState::ARMOUR] = static_cast<uint16_t>(*s.equip_armour);
        }
        if (s.sword_charge)
        {
            state->transient.sword_charge = static_cast<uint16_t>(*s.sword_charge);
        }
        if (s.golden_statue_timer)
        {
            state->transient.combat.golden_statue_timer = static_cast<uint16_t>(*s.golden_statue_timer);
        }
        if (s.gold)
        {
            state->gold = static_cast<uint16_t>(*s.gold);
        }
        state->transient.pickup_locked = s.lock_pickup;
        state->transient.attack_locked = s.lock_attack;
        state->transient.menu_locked = s.lock_menu;
        RoomSession session([assets](uint16_t index) { return assets->GetRoom(index); }, assets->GetPhysicsRules(), assets->GetInputPlaybackRules(),
                            assets->GetRoomMusic(), source.data, state, assets->GetRoomTransitions());
        // item_use: the archive's handlers (items/use/), as the game's menu runs them; and the
        // revive's heal (the module's ekeeke_heal helper), whatever the scenario uses
        std::shared_ptr<items::ItemUseProgram> item_program;
        if (s.item_use || assets->GetItemUseError().empty())
        {
            item_program = std::make_shared<items::ItemUseProgram>();
            item_program->data = std::make_shared<const Landstalker::ItemUse::ItemUseData>(assets->GetItemUse());
            session.SetItemUse(item_program);
        }
        bool item_pending = s.item_use.has_value();
        int item_text = -1; // (item_use) The last string the use printed
        bool menu_pending = s.menu_frame.has_value(); // (xf stage 3) menu:
        session.SetPlaybackGuard(s.guard);
        // The sound driver as the game waits on it (RestoreBGM): the engine's own clock, as main has
        // it with sound or without (no text host: a text is a frame)
        const std::unique_ptr<MusicClock> music_clock = MakeDriverClock(*given.clock_bank);
        session.SetMusicClock(music_clock.get());
        session.SetViewSize(s.view_width, s.view_height);
        // Friday's animation at each frame's end, by the archive's rules
        session.SetFridayRules(&assets->GetFridayRules());
        // The cutscene actions the entities' scripts start (cutscenes/), as main runs them (unless
        // the scenario says none): their dialogue the archive's scripts in the script textbox below,
        // answered by the scenario's input as the player's pad answers it
        if (s.cutscenes && assets->GetCutscenesError().empty())
        {
            session.SetCutscenes(std::shared_ptr<const Landstalker::Cutscenes::CutsceneSet>(assets, &assets->GetCutscenes()));
        }
        // The talks', signs' and shops' scripts (dialogue/), as main runs them (unless the scenario
        // says none), printed in a headless TextPrinter of the archive's font
        std::unique_ptr<dialogue::TextPrinter> script_text;
        if (s.dialogue && assets->GetDialogueError().empty())
        {
            auto font = std::make_shared<TextFont>(16, 15);
            assets->GetTextEncoding().MergeMainFont(*font, assets->GetTileImages("MainFont"));
            script_text = std::make_unique<dialogue::TextPrinter>(assets, font, dialogue::TextLayout::DIALOGUE);
            session.SetDialogue(std::shared_ptr<const Landstalker::Dialogue::DialogueData>(assets, &assets->GetDialogue()),
                                dialogue::MakeGainItemRules(assets->GetActionRules().gain_item),
                                [assets](uint16_t id) { return assets->GetTalkSoundEffect(id); });
            session.SetScriptText(script_text.get());
            // A post-use's cutscene dialogue (the Short Cake's) runs with them, as main sets it
            if (item_program)
            {
                item_program->capabilities.set(static_cast<std::size_t>(items::Capability::CUTSCENE_DIALOGUE));
            }
        }
        // The player's damage at :42, health lost (the engine's "no player damage" off, as in every
        // test), by the archive's rules
        session.SetPlayerDamage(std::make_shared<const combat::PlayerDamageRules>(
                                    combat::MakePlayerDamageRules(assets->GetCombatRules(), assets->GetInputPlaybackRules())),
                                std::shared_ptr<const EquipmentRules>(assets, &assets->GetEquipmentRules()));
        // The enemies' damage, deaths and drops (:33, :34, EB_Loot, EB_ThrownObject), by the
        // archive's rules
        session.SetEnemyDamage(std::make_shared<const combat::EnemyDamageRules>(
            combat::MakeEnemyDamageRules(assets->GetCombatRules(), assets->GetActionRules())));
        // The collapse after a death and what ends it (:45), by the archive's rules
        session.SetFaintRules(std::make_shared<const combat::FaintRules>(
            combat::MakeFaintRules(assets->GetCombatRules(), assets->GetInputPlaybackRules())));
        // The status effects (:48, the icon, the pad's hold), by the archive's rules
        session.SetStatusRules(std::make_shared<const combat::StatusRules>(combat::MakeStatusRules(assets->GetCombatRules())));
        // (CB10) The enemy AI's spawns and teleports, the projectiles' colours and the fireballs' burn,
        // by the archive's rules
        session.SetSpawnRules(std::make_shared<const combat::SpawnRules>(
            combat::MakeSpawnRules(assets->GetCombatRules(), assets->GetProjectilePalettes(), assets->GetProjectilePalette2())));
        // (CB11) The Gaia Sword's quake, by the archive's rules
        session.SetQuakeRules(std::make_shared<const combat::QuakeRules>(combat::MakeQuakeRules(assets->GetCombatRules())));
        // The controller reads' entropy in g_RNG on the frames that read the pad, by the archive's
        // rules (the model's: lsgm::ProcessControlScript's UpdateControllerInputs)
        session.SetControllerEntropy(MakeControllerEntropy(assets->GetCombatRules()));
        load.defence = GameRules::PlayerDefence(*state, assets->GetEquipmentRules());
        load.boots = static_cast<uint8_t>(state->equipped[GameState::BOOTS].value_or(0));
        load.status = state->status;
        // (watch: sound) The game's sound queue, fed as main.cpp feeds it: each session tick's sounds
        // (QueueSessionSounds) and Friday's, then the tick's VBlank; sound_sent the commands the trace
        // frame's VBlanks sent the driver (0, nothing to the Z80, left out)
        SoundQueue sound_queue;
        std::vector<uint8_t> sound_sent;
        const auto sound_vblank = [&sound_queue, &sound_sent]
        {
            const SoundQueue::Sent sent = sound_queue.Vblank(true);
            if (sent.command && *sent.command != 0)
            {
                sound_sent.push_back(*sent.command);
            }
        };
        // The room before, whose track g_BGM still holds as this one's actions run (and the sound
        // queue's top: its music sent before frame 0)
        if (s.previous_room)
        {
            session.Enter(assets->GetRoom(static_cast<uint16_t>(*s.previous_room)));
            if (session.GetMusic().value_or(0) != *s.previous_music)
            {
                throw std::runtime_error("room " + std::to_string(*s.previous_room) + " plays track " +
                                         std::to_string(session.GetMusic().value_or(0)) + ", not previous_music " +
                                         std::to_string(*s.previous_music));
            }
            QueueSessionSounds(session.GetEvents(), sound_queue);
            sound_vblank();
            sound_sent.clear();
        }
        // g_OriginalRoom as the scenario gives it, else as if the room had been entered by its own
        // name (the model's too)
        state->original_room = static_cast<uint16_t>(s.original_room.value_or(s.room));
        const EntityPosition start{s.cx >> 4, s.cy >> 4, s.cx & 15, s.cy & 15, s.z, ToFacing(s.facing)};
        if (s.player_look)
        {
            state->transient.look = *s.player_look;
        }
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
        // Its load's sounds (its music) for frame 0's VBlank, as main.cpp's ShowRoom queues them
        QueueSessionSounds(session.GetEvents(), sound_queue);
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
        // The status effects' counts the scenario gives, as the load left the rest
        {
            GameState::Transient::Combat& combat = state->transient.combat;
            combat.poison_steps = static_cast<uint8_t>(s.poison_steps.value_or(combat.poison_steps));
            combat.poison_hits_left = static_cast<uint8_t>(s.poison_hits_left.value_or(combat.poison_hits_left));
            combat.paralysis_timer = static_cast<uint16_t>(s.paralysis_timer.value_or(combat.paralysis_timer));
            combat.boots_steps = static_cast<uint8_t>(s.boots_steps.value_or(combat.boots_steps));
            load.counts = combat;
            load.ring = static_cast<uint8_t>(state->equipped[GameState::RING].value_or(0));
            load.sword = static_cast<uint8_t>(state->equipped[GameState::SWORD].value_or(0));
            load.sword_charge = state->transient.sword_charge;
            load.charged_sword = combat.charged_sword;
            load.golden_statue_timer = combat.golden_statue_timer;
            load.lock_actions = static_cast<uint8_t>((state->transient.pickup_locked ? 1 : 0) | (state->transient.attack_locked ? 2 : 0));
        }
        // The scenario's controller playback, once the room has loaded (player.playback)
        if (s.player_playback != Scenario::Playback::NONE)
        {
            const hooks::PlaybackSetUp setup = s.player_playback == Scenario::Playback::OFF    ? hooks::PlaybackSetUp::OFF
                                               : s.player_playback == Scenario::Playback::LOCK ? hooks::PlaybackSetUp::LOCK
                                                                                               : hooks::PlaybackSetUp::SEQUENCE;
            if (!hooks::SetPlayback(session, setup, static_cast<std::size_t>(s.player_sequence)))
            {
                throw std::runtime_error("the engine can't set player.playback up (no hook 6, or no sequence " +
                                         std::to_string(s.player_sequence) + ")");
            }
        }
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
        story.chests.assign((state->chests.Count() + 7) / 8, 0);
        for (uint16_t chest = 0; chest < state->chests.Count(); ++chest)
        {
            story.chests[chest / 8u] |= static_cast<uint8_t>(state->chests.IsSet(chest) << (chest % 8));
        }
        for (const world::Lifetime lifetime : {world::Lifetime::SAVED, world::Lifetime::SESSION, world::Lifetime::ROOM})
        {
            story.values[static_cast<int>(lifetime)] = DeclaredValues(*state, lifetime);
        }
        load.start_speed = session.GetPlayer().GetState().speed;
        load.entities = session.GetEntities().GetEntities().size();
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
                if (!load.tables_end)
                {
                    load.tables_end = static_cast<int>(k) + 1;
                }
                else
                {
                    load.later_ends.push_back(static_cast<int>(k) + 1);
                }
            }
        }
        load.hide_clears_later = assets->GetEntitySpawnRules().flag_hides_clear_later_slots;
        for (const RoomEntityFlags::FlagEntity& entry : session.GetRoom()->entity_flags.permanent_switches)
        {
            load.permanent_switches.emplace_back(entry.flag, entry.entity + 1);
        }
        // (watch: drawn) The view main.cpp would show it in, the room as it has loaded
        std::unique_ptr<SessionDraw> draw;
        if (!s.watch_drawn.empty() || s.watch_screen)
        {
            draw = std::make_unique<SessionDraw>(*assets, state.get(), s.view_width, s.view_height);
            draw->Enter(session);
        }
        const auto tick = [&session, &draw, &sound_queue, &sound_vblank](const Joypad& pad) {
            session.OnTick(pad);
            if (draw)
            {
                draw->ApplyEvents(session);
            }
            QueueSessionSounds(session.GetEvents(), sound_queue);
            QueueFridaySounds(session.GetFridayFrame(), sound_queue);
            sound_vblank();
        };
        std::vector<trace::Frame> frames;
        for (int frame = 0; frame < s.frames; ++frame)
        {
            if (s.behaviours && frame == s.run_from && frame > 0)
            {
                hooks::SetFrozen(session, false);
            }
            sound_sent.clear();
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
            for (const scenario::ListEndEvent& event : s.list_end_events)
            {
                if (event.frame == frame)
                {
                    session.EndSpriteList(static_cast<std::size_t>(event.slot));
                }
            }
            for (const scenario::PlayerPlace& event : s.player_places)
            {
                // (Not in a cutscene, where nobody moves: the model runs none)
                if (frame < event.from || frame > event.to || session.GetCutsceneId())
                {
                    continue;
                }
                const auto place = [&session](int slot)
                {
                    const SpriteBody& body = session.GetBodies().at(static_cast<std::size_t>(slot));
                    return scenario::Place{body.centre_x, body.centre_y, body.box.z};
                };
                const scenario::Place to = scenario::PlacedAt(event, place(0), event.at ? std::optional(place(*event.at)) : std::nullopt);
                session.PlacePlayer({to.x >> 4, to.y >> 4, to.x & 15, to.y & 15, to.z,
                                     event.facing ? ToFacing(*event.facing) : session.GetPlayer().GetPosition().facing});
            }
            for (const scenario::FridayEvent& event : s.friday_events)
            {
                if (event.frame == frame)
                {
                    friday::State& friday = state->transient.friday;
                    friday::Start(friday, static_cast<uint8_t>(event.current.value_or(friday.current)),
                                  static_cast<uint8_t>(event.next.value_or(friday.next)));
                }
            }
            const FlagSet before = state->flags;
            // A frame the game stops part-way through for a goddess statue's heal is the engine's
            // ticks until the rest of it has run (each a VBlank, the pad the same): what they played
            // and the heal's effect, in order, are the frame's. (A warp pad's effect, which starts
            // as the room change does, isn't: the trace ends there, and the model doesn't show it.)
            Joypad pad = ToJoypad(s.pads[static_cast<std::size_t>(frame)]);
            if ((s.item_use && frame == s.item_use->frame) || (s.menu_frame && frame == *s.menu_frame))
            {
                pad.start = true;
            }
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
            // (hold: the frame counted as main's text holds it)
            const bool held = std::any_of(s.hold.begin(), s.hold.end(),
                                          [frame](const std::pair<int, int>& range) { return frame >= range.first && frame <= range.second; });
            // The last frame's RestorePalette0 VBlank (after a poison flash) is the game's, with no
            // game code: the engine's tick before this frame's, as the model's frame counts it first
            while (!held && session.IsRestoringPalette0())
            {
                tick(pad);
            }
            if (held)
            {
                session.Hold(pad);
                if (draw)
                {
                    draw->ApplyHeld(session); // main.cpp's held frames: the room's colours still go to the view
                }
                QueueFridaySounds(session.GetFridayFrame(), sound_queue); // (main.cpp's: Friday's alone)
                sound_vblank();
            }
            else
            {
                tick(pad);
            }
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
                tick(pad);
                note_effect();
            }
            frames.push_back(Capture(session, *assets, frame));
            trace::Frame& t = frames.back();
            t.sounds.insert(t.sounds.begin(), early_sounds.begin(), early_sounds.end());
            t.effects = effects;
            t.health = state->health;
            t.hurt_timer = state->transient.combat.hurt_timer;
            t.special_animation = state->transient.combat.special_animation;
            t.status = state->status & STATUS_AILMENTS;
            {
                const GameState::Transient::Combat& combat = state->transient.combat;
                t.player_flags = (combat.no_rotate ? 0x01 : 0) | (combat.hurt ? 0x02 : 0) | (combat.no_draw ? 0x40 : 0);
                t.hit_effect = combat.hit_effect & 7; // (CB10)
            }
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
            for (const int item : s.watch_items)
            {
                t.watched["item." + std::to_string(item)] = state->inventory.Quantity(static_cast<uint16_t>(item));
            }
            if (s.item_use)
            {
                t.watched["item_being_used"] = state->transient.item_being_used;
                t.watched["item_text"] = item_text;
            }
            WatchDraw(s, session, t);
            WatchWave(s, session, t);
            if (draw)
            {
                WatchDrawn(s, session, *draw, frame, t);
            }
            if (s.watch_action)
            {
                WatchAction(session, *state, t);
            }
            if (s.watch_sword)
            {
                WatchSword(session, *state, t);
            }
            if (s.watch_friday)
            {
                WatchFriday(session, *state, t);
            }
            if (s.watch_faint)
            {
                WatchFaint(session, t);
            }
            if (s.watch_cutscene)
            {
                WatchCutscene(session, *state, t);
            }
            if (s.watch_status)
            {
                WatchStatus(session, *state, t);
            }
            if (s.watch_quake)
            {
                WatchQuake(session, *state, t);
            }
            if (s.watch_ai)
            {
                WatchAi(session, t);
            }
            if (s.watch_boss)
            {
                WatchBoss(session, t);
            }
            if (s.watch_look)
            {
                WatchLook(session, *state, t);
            }
            if (s.watch_pose)
            {
                const SpritePose& pose = session.GetPlayer().GetPose();
                t.watched["player.animation"] = static_cast<int64_t>(pose.animation);
                t.watched["player.frame"] = static_cast<int64_t>(pose.frame);
                t.watched["player.hflip"] = pose.hflip ? 1 : 0;
            }
            // The menu shown: the item used as the menu does after its use string (each text
            // answered as it shows, its frames the menu's own, which the trace doesn't show), then
            // closed: the fade in, the sword's frame and any post-use pass are the next frames'
            // (xf stage 3) menu: shown, then closed with nothing used (menu_boots: those put on)
            if (menu_pending && session.InMenu())
            {
                menu_pending = false;
                if (s.menu_boots)
                {
                    auto equipped = state->equipped;
                    equipped[GameState::BOOTS] =
                        *s.menu_boots != 0 ? std::optional<uint16_t>(static_cast<uint16_t>(*s.menu_boots)) : std::nullopt;
                    GameRules::Equip(*state, equipped);
                }
                session.CloseMenu();
            }
            if (item_pending && session.InMenu())
            {
                item_pending = false;
                items::ItemUseMenu use(item_program, static_cast<uint8_t>(s.item_use->item));
                // (skip: B held as the extra text is answered; an item without one has nothing to skip)
                use.Skip(s.item_use->skip && use.GetExtraText().has_value());
                // The menu's world (InventoryMenu::TickUse's): the room's, every call forwarded (the
                // doors' and the inflict's included), its sounds the menu's (not traced)
                std::vector<int> menu_sounds;
                items::MenuWorld menu_world(session.GetItemWorld(), menu_sounds);
                for (int guard = 0;; ++guard)
                {
                    if (guard > 10000)
                    {
                        throw std::runtime_error("item " + std::to_string(s.item_use->item) + "'s use didn't end");
                    }
                    const std::size_t sounds_before = menu_sounds.size();
                    const auto status = use.Tick(*state, menu_world, session.GetRandom());
                    // Its sounds, then the menu frame's VBlank (main.cpp's menu ticks: the sounds
                    // the trace frame's)
                    for (std::size_t i = sounds_before; i < menu_sounds.size(); ++i)
                    {
                        sound_queue.Trap(static_cast<uint16_t>(menu_sounds[i]));
                    }
                    sound_vblank();
                    if (status == items::ItemUseMenu::Status::DONE)
                    {
                        break;
                    }
                    if (status == items::ItemUseMenu::Status::TEXT)
                    {
                        item_text = use.GetTextString() ? static_cast<int>(*use.GetTextString()) : -1;
                        use.TextDone();
                    }
                }
                session.CloseMenu(use.PostArmed());
            }
            if (s.watch_view)
            {
                const PixelPosition view = session.GetCameraAnchor();
                t.watched["view.x"] = view.x;
                t.watched["view.y"] = view.y;
            }
            if (s.watch_sound)
            {
                std::string sent;
                for (const uint8_t command : sound_sent)
                {
                    char hex[8];
                    std::snprintf(hex, sizeof(hex), "$%02X", command);
                    sent += (sent.empty() ? "" : " ") + std::string(hex);
                }
                t.watched_text["sound.sent"] = sent;
                t.watched["sound.top"] = sound_queue.Top();
                t.watched["music"] = session.GetMusic() ? *session.GetMusic() : -1;
            }
            if (session.GetEvents().room_change && !s.through_doors)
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
        for (const int end : engine.later_ends)
        {
            if (const int to = ToModelSlot(end, s.model_slots, model_slots); to >= 1)
            {
                load.later_ends.push_back(to);
            }
        }
        load.hide_clears_later = engine.hide_clears_later;
        for (const auto& [flag, slot] : engine.permanent_switches)
        {
            const int to = ToModelSlot(slot, s.model_slots, model_slots);
            if (to >= 1)
            {
                load.permanent_switches.emplace_back(flag, to);
            }
        }
        scenario::Make(world, ConfigFor(release), start, hidden, s.seed, to_model(engine_parked), flags, load);
        for (std::size_t i = 0; i < flags.size() && i < world.state.flagRam.size(); ++i)
        {
            loaded.flags.push_back(world.state.flagRam[i]);
        }
        loaded.playback = world.r.controllerPlayback;
        // The scenario's controller playback, once the room has loaded (player.playback):
        // ResetPlayback's clr.w, a cutscene's move.w #$FE, or PlaybackInput
        switch (s.player_playback)
        {
        case Scenario::Playback::NONE: break;
        case Scenario::Playback::OFF: world.r.controllerPlayback = 0; break;
        case Scenario::Playback::LOCK: world.r.controllerPlayback = 0x00FE; break;
        case Scenario::Playback::SEQUENCE: lsgm::PlaybackInput(world.r, static_cast<uint8_t>(s.player_sequence)); break;
        }
        // The scenario's Lua conditions: the same host code as the engine's, a host of its own, on a
        // view of the model's RAM; the engine's mask of what it keeps (a game state and the playback:
        // GAME_STATE, MEMORY, PLAYBACK)
        world.story = story;
        // A model standing in for a room it can't hold (model_snapshot, model_slots: the long
        // archive's 20 entities) reads the pad with the engine's room's d6, as the game's code would
        // leave it for that room (the table full past 15)
        if (s.model_snapshot || !s.model_slots.empty())
        {
            world.read_slots = engine.entities;
        }
        world.damage.defence = engine.defence;
        world.damage.equippedBoots = engine.boots;
        world.damage.equippedRing = engine.ring;
        world.damage.poisonStepCounter = engine.counts.poison_steps;
        world.damage.poisonHitsLeft = engine.counts.poison_hits_left;
        world.damage.paralysisTimer = engine.counts.paralysis_timer;
        world.damage.paralysisCheckCount = engine.counts.paralysis_checks;
        world.damage.stepCounter = engine.counts.boots_steps;
        world.damage.statusAnimCounter = engine.counts.status_icon_counter;
        world.damage.a280 = engine.counts.effect_tiles.a280;
        world.r.playerStatus = static_cast<uint8_t>((world.r.playerStatus & ~STATUS_AILMENTS) | (engine.status & STATUS_AILMENTS));
        // (M0) The sword's RAM, and the release's own :31, :33, :34 and EB_Loot on the model's RAM
        world.sword.equippedSword = engine.sword;
        world.sword.equippedRing = engine.ring;
        world.sword.chargeMeter = engine.sword_charge;
        world.sword.chargedSwordW = engine.charged_sword;
        world.sword.goldenStatueTimer = engine.golden_statue_timer;
        world.r.lockPlayerActions = engine.lock_actions;
        if (model_combat::Machine* machine = CombatFor(release))
        {
            world.action_button = [machine](scenario::World& w) { machine->ActionButton(w); };
            world.handle_attack = [machine](scenario::World& w) { machine->HandleAttack(w); };
            world.process_dead_enemies = [machine](scenario::World& w) { machine->ProcessDeadEnemies(w); };
            world.loot = [machine](scenario::World& w, int slot) { machine->Loot(w, slot); };
        }
        std::unique_ptr<script::ScriptHost> host;
        if (!s.lua_conditions.empty() && assets.GetScripts())
        {
            host = std::make_unique<script::ScriptHost>(assets.GetScripts(), [](const std::string&) {}, script::ScriptResources{},
                                                        script::ScriptHostOptions{lua_gc_stress, false, 1});
        }
        const int count = static_cast<int>(model_slots);
        const auto behaviour_data = assets.GetBehaviours();
        const cond_oracle::Oracle* oracle = OracleFor(release);
        // The enemy AI: the release's own A and B routines for the types whose routine the engine
        // runs (liblandstalker's ported routines: the archive's entities/enemy_ai/); the others
        // stand, as the engine's (POLICY)
        {
            std::set<uint16_t> ported;
            if (behaviour_data)
            {
                const auto& modules = Landstalker::EnemyAi::Modules();
                for (std::size_t i = 0; i < behaviour_data->enemy_ai_types.size() && i < behaviour_data->enemy_ai_routines.size(); ++i)
                {
                    if (std::find(modules.begin(), modules.end(), behaviour_data->enemy_ai_routines[i]) != modules.end())
                    {
                        ported.insert(behaviour_data->enemy_ai_types[i]);
                    }
                }
            }
            ai_rom::Runner* runner = AiRunnerFor(release);
            // (CB9) A parked hostile's RunEnemyAI: CheckRespawnGhost, the release's own
            world.respawn_ai = [runner](scenario::World& w, int slot) {
                if (runner)
                {
                    ModelAiMemory memory(w);
                    runner->RunEnemyAi(memory, static_cast<uint32_t>(slot) * lsgm::SPRITE_SIZE);
                }
            };
            world.run_ai = [runner, ported](scenario::World& w, int slot, bool b) -> bool {
                if (!runner)
                {
                    return false;
                }
                const uint32_t a5 = static_cast<uint32_t>(slot) * lsgm::SPRITE_SIZE;
                const uint16_t type = w.r.w(a5 + lsgm::off::Dialogue) & 0x03FF;
                const std::vector<uint16_t> types = runner->Types();
                if (std::find(types.begin(), types.end(), type) != types.end() && !ported.count(type))
                {
                    return false;
                }
                ModelAiMemory memory(w);
                if (b)
                {
                    runner->RunB(memory, a5);
                }
                else
                {
                    runner->RunA(memory, a5);
                }
                return true;
            };
        }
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
            w.story.playback = w.r.controllerPlayback;
            reference::RamWorld ram(std::span<uint8_t>(w.r.spr), count, std::span<uint8_t>(w.state.flagRam), w.story,
                                    w.r.rng, w.r.log, ModelFeatures());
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
            for (const scenario::ListEndEvent& event : s.list_end_events)
            {
                // UnlockDoor's move.w #$FFFF over the slot's X:Y (the engine's slot as the model's)
                const int to = event.frame == frame ? ToModelSlot(event.slot + 1, s.model_slots, model_slots) : -1;
                if (to >= 1 && to < world.count)
                {
                    world.r.Terminate(to);
                }
            }
            for (const scenario::PlayerPlace& event : s.player_places)
            {
                if (frame < event.from || frame > event.to)
                {
                    continue;
                }
                const auto struct_of = [&](int slot)
                {
                    const int to = ToModelSlot(slot, s.model_slots, model_slots);
                    if (to < 0)
                    {
                        throw std::runtime_error("player_places: the model has no slot " + std::to_string(slot));
                    }
                    return static_cast<uint32_t>(to) * lsgm::SPRITE_SIZE;
                };
                const auto place = [&world](uint32_t a)
                { return scenario::Place{world.r.w(a + lsgm::off::CentreX), world.r.w(a + lsgm::off::CentreY), world.r.w(a + lsgm::off::Z)}; };
                const scenario::Place to = scenario::PlacedAt(event, place(lsgm::kPlayer),
                                                              event.at ? std::optional(place(struct_of(*event.at))) : std::nullopt);
                world.r.sb(lsgm::off::X, static_cast<uint8_t>(to.x >> 4));
                world.r.sb(lsgm::off::Y, static_cast<uint8_t>(to.y >> 4));
                world.r.sb(lsgm::off::SubX, static_cast<uint8_t>(to.x & 15));
                world.r.sb(lsgm::off::SubY, static_cast<uint8_t>(to.y & 15));
                world.r.sw(lsgm::off::Z, static_cast<uint16_t>(to.z));
                if (event.facing)
                {
                    world.r.sb(lsgm::off::RotationAndSize, static_cast<uint8_t>((world.r.b(lsgm::off::RotationAndSize) & ~lsgm::DIR_MASK) |
                                                                                scenario::FacingByte(*event.facing)));
                }
                lsgm::CalcSpriteHitbox(world.r, lsgm::kPlayer);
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
            if (s.watch_status)
            {
                const lsdm::DamageRam& d = world.damage;
                t.watched["status.poison_steps"] = d.poisonStepCounter;
                t.watched["status.poison_hits_left"] = d.poisonHitsLeft;
                t.watched["status.paralysis_timer"] = d.paralysisTimer;
                t.watched["status.boots_steps"] = d.stepCounter;
                t.watched["status.icon_counter"] = d.statusAnimCounter;
                t.watched["status.icon"] = d.a280;
                t.watched["status.icon_shown"] = d.iconShown;
                t.watched["status.palette0"] = d.pal0Active0;
            }
            if (s.watch_sword)
            {
                t.watched["swing_frame"] = world.r.swordSwingFrame;
                t.watched["sword_mask"] = world.r.swordButtonMask;
                t.watched["sword_charge"] = world.sword.chargeMeter;
                t.watched["charged_sword"] = world.sword.chargedSwordW & 0xFF;
                t.watched["gold"] = world.story.gold;
            }
            if (s.watch_pose)
            {
                t.watched["player.animation"] = world.r.w(lsgm::kPlayer + lsgm::off::AnimationIndex) / 4;
                t.watched["player.frame"] = world.r.w(lsgm::kPlayer + lsgm::off::AnimationFrame) / 4;
                t.watched["player.hflip"] = (world.r.b(lsgm::kPlayer + lsgm::off::TileSource) >> lsbm::TS_HFLIP) & 1;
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
            if (f.hit_taken)
            {
                f.hit_taken->slot = map(f.hit_taken->slot);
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

    // (--own-colours) Own colours added to the archive, over a scenario's own changes of it
    constexpr std::size_t OWN_SHEETS = 5;
    ArchiveOverlay::Changes WithOwnColours(const std::string& archive, ArchiveOverlay::Changes changes)
    {
        using namespace image_changes;
        const ArchiveOverlay files(archive, changes);
        int rooms = 0, types = 0;
        const std::string folder = "graphics/palettes/";
        for (const std::string& name : files.List("graphics/palettes").value_or(std::vector<std::string>{}))
        {
            const bool room = name.starts_with("RoomPal"), type = name.starts_with("LowSpritePal");
            if (!room && !type && name != "DefaultPlayerPal.yaml")
            {
                continue;
            }
            const auto text = files.ReadRequired(folder + name);
            changes[folder + name] = With(std::string(text.begin(), text.end()), "own_slots: [64, " + std::to_string(OWN) + "]\nown_colours: [\"#123456\", \"#D7428C80\"]");
            rooms += room;
            types += type;
        }
        for (std::size_t i = 0; i < OWN_SHEETS; ++i)
        {
            char path[64];
            std::snprintf(path, sizeof(path), "graphics/sprites/SpriteGfx%03zu/sheet.png", i);
            const IndexedPng image = DecodeIndexedPng(files.ReadRequired(path), path);
            std::array<std::size_t, 16> counts{};
            for (const uint8_t value : image.pixels)
            {
                counts[value & 15] += value != 0;
            }
            const auto most = std::max_element(counts.begin(), counts.end()) - counts.begin();
            changes[path] = Indexed(Redrawn(image, static_cast<uint8_t>(most), OWN));
        }
        if (rooms < 10 || types < 10)
        {
            throw std::runtime_error("--own-colours: only " + std::to_string(rooms) + " room palettes and " + std::to_string(types) + " sprite palettes");
        }
        return changes;
    }

    // The five sheets of both archives: the same but for the pixels, and the second's in own colours
    std::vector<std::string> CompareSheets(const AssetSource& plain, const AssetSource& own)
    {
        std::vector<std::string> problems;
        for (std::size_t i = 0; i < OWN_SHEETS; ++i)
        {
            const SpriteSheet a = plain.GetSprite(static_cast<uint8_t>(i)), b = own.GetSprite(static_cast<uint8_t>(i));
            if (a.size != b.size || a.height != b.height || a.animation_flags != b.animation_flags || a.animations != b.animations ||
                a.frame_width != b.frame_width || a.frame_height != b.frame_height || a.origin_x != b.origin_x || a.origin_y != b.origin_y ||
                a.frames.size() != b.frames.size() || a.pieces != b.pieces)
            {
                problems.push_back("sheet " + std::to_string(i) + " differs besides its pixels");
            }
            if (a.frames == b.frames || !a.own.Empty() || b.own.Empty())
            {
                problems.push_back("sheet " + std::to_string(i) + " isn't redrawn in own colours");
            }
        }
        if (own.GetPlayerPalette().own.Empty() || own.GetPlayerPalette().words != plain.GetPlayerPalette().words)
        {
            problems.push_back("the player's palette has no own colours, or other words");
        }
        return problems;
    }

    // One scenario both ways; prints how it went, and returns whether they were the same
    bool RunOwnColours(const Scenario& s, const std::string& release, const std::string& archive)
    {
        std::vector<std::string> problems;
        std::size_t frames = 0;
        try
        {
            const ArchiveOverlay::Changes changes = ScriptFiles(s, archive);
            const EngineSource plain = OpenSource(archive, changes), own = OpenSource(archive, WithOwnColours(archive, changes));
            problems = CompareSheets(*plain.assets, *own.assets);
            SetLuaConditions(s);
            const auto run = [&s](const EngineSource& source)
            {
                EngineLoad load;
                std::vector<std::string> traced;
                for (trace::Frame& frame : RunEngine(s, source, load))
                {
                    std::erase_if(frame.watched, [](const auto& watched) { return watched.first.starts_with("drawn.") && watched.first != "drawn.missing"; });
                    traced.push_back(trace::ToJson(frame));
                }
                return std::tuple(std::move(traced), load.loaded_flags, load.loaded_playback);
            };
            const auto [a, a_flags, a_playback] = run(plain);
            const auto [b, b_flags, b_playback] = run(own);
            frames = a.size();
            if (a_flags != b_flags || a_playback != b_playback)
            {
                problems.push_back("the load differs with own colours");
            }
            if (a.empty() || a.size() != b.size())
            {
                problems.push_back(std::to_string(a.size()) + " frames, with own colours " + std::to_string(b.size()));
            }
            for (std::size_t n = 0; n < std::min(a.size(), b.size()); ++n)
            {
                if (a[n] != b[n])
                {
                    problems.insert(problems.end(), {"the run with own colours differs from frame " + std::to_string(n), "without: " + a[n], "with:    " + b[n]});
                    break;
                }
            }
        }
        catch (const std::exception& e)
        {
            problems.push_back(e.what());
        }
        std::printf("%s %s %s: %zu frames, without own colours and with them\n", problems.empty() ? "ok  " : "FAIL", s.id.c_str(), release.c_str(), frames);
        for (const std::string& problem : problems)
        {
            std::printf("     %s\n", problem.c_str());
        }
        return problems.empty();
    }

    int Usage(const char* program)
    {
        std::fprintf(stderr,
                     "usage: %s --archive NAME=ARCHIVE.zip... [--rom RELEASE=ROM...] --snapshots DIR [--traces DIR] "
                     "[--model-frozen] [--lua-gc-stress] [--draw-shots DIR] [--own-colours] SCENARIO.yaml...\n",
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
    bool own_colours = false;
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
        else if (arg == "--own-colours")
        {
            own_colours = true;
        }
        else if (arg == "--draw-shots" && i + 1 < argc)
        {
            draw_shots_dir = argv[++i];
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
        const std::vector<scenario::FlagEvent> every_release_flag_events = s.flag_events;
        const std::vector<scenario::PlayerPlace> every_release_player_places = s.player_places;
        for (const std::string& release : s.releases)
        {
            if (own_colours && !archive_paths.count(s.archive.value_or(release)))
            {
                continue; // (A process of the data checks has one release's archive)
            }
            ++runs;
            const std::string label = s.id + " " + release;
            // (Input runs, flag events, player places and item_use with a release) the release's own
            if (const auto own = s.release_pads.find(release); own != s.release_pads.end())
            {
                s.pads = own->second;
            }
            s.flag_events = every_release_flag_events;
            if (const auto own = s.release_flag_events.find(release); own != s.release_flag_events.end())
            {
                s.flag_events.insert(s.flag_events.end(), own->second.begin(), own->second.end());
            }
            s.player_places = every_release_player_places;
            std::erase_if(s.player_places, [&release](const scenario::PlayerPlace& event) { return event.release && *event.release != release; });
            if (!s.release_item_use.empty())
            {
                const auto own = s.release_item_use.find(release);
                s.item_use = own != s.release_item_use.end() ? std::optional(own->second) : std::nullopt;
            }
            if (own_colours)
            {
                failed += !RunOwnColours(s, release, archive_paths[s.archive.value_or(release)]);
                continue;
            }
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
                const bool overlaid = !s.scripts.empty() || !s.lua.empty() || !s.lua_conditions.empty() || !s.files.empty() ||
                                      !s.edits.empty();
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
                draw_shots_label = s.id + "_" + release;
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
