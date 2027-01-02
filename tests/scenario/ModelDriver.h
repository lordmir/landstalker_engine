#ifndef _TESTS_SCENARIO_MODEL_DRIVER_H_
#define _TESTS_SCENARIO_MODEL_DRIVER_H_

// The reference model's side of a scenario: a room's sprites and heightmap as InitSprites and
// InitPlayerForRoom leave them (from a snapshot, snapshot.py), then the game's frames in gameloop.asm's
// order (:24-:46), traced in the schema of Trace.h. Adapted from the reconcile's driver
// (hit2/reconcile/recon.h): the frame order, UpdateSpriteFrame's subset (spriteanimation.asm:32-133,
// :172-301, :339-415, the walk path included), UpdateEntities (playerstats.asm:176-200, with
// RunEnemyAI's dispatch, enemyaidispatch.asm:7-29) and MoveSpritesWithPlatforms
// (spritebehaviours.asm:2338-2422) are transliterated here; the rest is the models' (game_model.h,
// behav_model.h).
//
// Harness policy, not the game (the engine's first behaviour step, design §0, decisions.md), marked
// "POLICY" below:
// - only the commands the engine runs run (EngineCommand); an entity that reaches any other stays on
//   it for good, its script stopped ("unsupported"), though OnTick's preamble (DespawnSpriteInPit,
//   UpdateCarriedSpritePos) still runs each tick, as the game's does;
// - a tick that would run any record more than loop_visits times with the same repeat count is
//   undone ("loop"): the game hangs there (a repeat block's rounds each have their own count);
// - an entity the game hands to enemy AI (initially hostile, of a type in EnemyTable, or parked)
//   stands: no AI runs.
//
// Snapshot format (text, one record a line):
//   R min_height max_height has_fall_destination has_climb_destination   (heights as z: level * 16)
//   H x y byte0 byte1                     a heightmap cell, map space, its two bytes
//   S slot X Y SubX SubY RotationAndSize Height Z StateFlags Speed SpriteGraphic InteractFlags
//     FallRate BehavCmd BehavParam AttackStrength ItemDropProbability GoldOrChestContents Dialogue
//     CombatFlags SpriteType AnimFlags AnimationIndex AnimationFrame HFlip BehaviourLUTIndex
//     ChestIndex (AIState: a chest's LookupChestContents index, an ambush's $10, else 0)
//   P address                             where the release's SpriteBehaviourOffsets is (its ROM)
//   B hex...                              SpriteBehaviourOffsets ++ SpriteBehaviourTable, in order
//   E type...                             EnemyTable's sprite ids, in order
//   T hex...                              EnemyStats' 6-byte records, without the $FF that ends them
//   I hex...                              InputPlayback (playbackinput.asm): the whole table
//   D x y size                            a DoorTable entry of the room (doors.asm): its X and Y,
//                                         map space, and its size (the DoorSizes pair it names)
//   M room track                          the room's index and the track it plays (RoomMusicLUT of
//                                         its music index, mapload.asm:305-307), for g_CurrentRoom
//                                         and g_BGM
//   G intro_byte intro_bit village village_byte village_bit village_plays overworld overworld_byte
//     overworld_bit overworld_plays nole_room tree_track
//                                         the code's operands: LoadRoomMusic's (mapload.asm:302-322:
//                                         TestFlag FLAG_INTRO_IN_PROGRESS, then each swap's track,
//                                         TestFlag and track played), _warpGo's ROOM_NOLE_WARP and
//                                         _padWarp's SND_MusicTreeWarp (floortypes.asm:231, :256)
//   L x y fg bg                           a cell of the room's map layers (g_ForegroundBlocks and
//                                         g_BackgroundBlocks), map space, its two words (0 if absent)
//   W hex                                 a TileSwaps entry (mapflagchanges.asm), 16 bytes: the
//                                         release's whole table, in order, to its end marker
//   Q table hex                           an entry (4 bytes) of RoomGfxSwapFlags (table 0),
//                                         LockedDoorGfxSwapFlags (1) or TreeWarpGfxSwapFlags (2), in
//                                         order, to its end marker
//   K byte bit                            CheckTreeWarpFlags' gate flag (its TestFlag's operands: the
//                                         g_Flags byte and the bit)
//   N graphic...                          the graphics whose frames' tiles are compressed
//   J type graphic size height flags      (CB10) what InitSpawnedSprite gives a spawned projectile of
//                                         that type (SpriteGfxIdxLookup, SpriteDimensionsLookup,
//                                         SpriteAnimFlags: the release's tables)
// (AnimationIndex and AnimationFrame in the game's units: 4 a step; BehavCmd and BehavParam as
// LoadSpriteBehaviour and the phase stagger leave them)

#include "Trace.h"
#include "behav_model.h"
#include "behav_state_model.h"
#include "damage_model.h"
#include "ram_story.h"
// The release's own DoCustomRoomActions, run as CheckFlags runs it (ROM bytes alone)
#include "../rooms/RoomActionOracle.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace scenario
{
    using namespace lsgm;

    // AnimFlags is kept at struct offset $6F (entity.inc's comment)
    constexpr uint32_t ANIM_FLAGS = 0x6F;
    // Joypad bits (controls.inc)
    constexpr uint8_t PAD_UP = 0x01, PAD_DOWN = 0x02, PAD_LEFT = 0x04, PAD_RIGHT = 0x08, PAD_B = 0x10, PAD_C = 0x20,
                      PAD_A = 0x40;

    struct Snapshot
    {
        GridHeightmap heightmap;
        uint16_t min_height = 0, max_height = 0;
        bool fall = false, climb = false;
        struct Row
        {
            int v[27] = {};
        };
        std::vector<Row> rows;
        uint32_t behaviour_address = 0;
        std::vector<uint8_t> behaviours; // SpriteBehaviourOffsets ++ SpriteBehaviourTable
        std::vector<uint16_t> enemy_types;
        std::set<int> compressed; // The graphics whose frames' tiles are compressed (N)
        std::vector<uint8_t> enemy_stats; // EnemyStats' 6-byte records (T), for MakeHostile
        std::vector<uint8_t> input_playback;           // InputPlayback's bytes (I)
        std::vector<std::array<int, 3>> doors;         // DoorTable's entries (D): X, Y, size
        int room = -1, track = -1;                     // M
        std::vector<int> code_operands;                // G
        std::vector<std::array<int, 4>> layers;        // L: x, y, foreground, background
        std::vector<std::array<uint8_t, 16>> tile_swaps;   // W
        std::array<lsbs::FlagTable, 3> swap_flags;     // Q
        int gate_byte = 0, gate_bit = 0;               // K
        Ram::RoomTables room_tables;                   // U
        std::map<int, std::array<int, 4>> spawn_looks; // J (CB10): a projectile type's graphic, size, height, AnimFlags
    };

    // Reads a snapshot, or says why it can't
    inline bool LoadSnapshot(const std::string& path, Snapshot& snapshot, std::string& error)
    {
        std::ifstream file(path);
        if (!file)
        {
            error = "can't read " + path;
            return false;
        }
        std::string line;
        bool room = false;
        while (std::getline(file, line))
        {
            std::istringstream in(line);
            char kind = 0;
            in >> kind;
            if (kind == 'R')
            {
                int a = 0, b = 0, c = 0, d = 0;
                in >> a >> b >> c >> d;
                snapshot.min_height = static_cast<uint16_t>(a);
                snapshot.max_height = static_cast<uint16_t>(b);
                snapshot.fall = c != 0;
                snapshot.climb = d != 0;
                room = true;
            }
            else if (kind == 'H')
            {
                int x = 0, y = 0, b0 = 0, b1 = 0;
                in >> x >> y >> b0 >> b1;
                snapshot.heightmap.set(x, y, static_cast<uint8_t>(b0), static_cast<uint8_t>(b1));
            }
            else if (kind == 'S')
            {
                Snapshot::Row row;
                for (int& value : row.v)
                {
                    in >> value;
                }
                if (!in)
                {
                    error = path + ": an S record short of its " + std::to_string(std::size(row.v)) + " values";
                    return false;
                }
                snapshot.rows.push_back(row);
            }
            else if (kind == 'P')
            {
                in >> snapshot.behaviour_address;
            }
            else if (kind == 'B')
            {
                std::string hex;
                in >> hex;
                for (std::size_t i = 0; i + 1 < hex.size(); i += 2)
                {
                    snapshot.behaviours.push_back(static_cast<uint8_t>(std::stoi(hex.substr(i, 2), nullptr, 16)));
                }
            }
            else if (kind == 'J')
            {
                int type = 0;
                std::array<int, 4> look{};
                in >> type >> look[0] >> look[1] >> look[2] >> look[3];
                snapshot.spawn_looks[type] = look;
            }
            else if (kind == 'E')
            {
                int type = 0;
                while (in >> type)
                {
                    snapshot.enemy_types.push_back(static_cast<uint16_t>(type));
                }
            }
            else if (kind == 'N')
            {
                int graphic = 0;
                while (in >> graphic)
                {
                    snapshot.compressed.insert(graphic);
                }
            }
            else if (kind == 'T' || kind == 'I')
            {
                std::string hex;
                in >> hex;
                std::vector<uint8_t>& bytes = kind == 'T' ? snapshot.enemy_stats : snapshot.input_playback;
                for (std::size_t i = 0; i + 1 < hex.size(); i += 2)
                {
                    bytes.push_back(static_cast<uint8_t>(std::stoi(hex.substr(i, 2), nullptr, 16)));
                }
            }
            else if (kind == 'D')
            {
                int x = 0, y = 0, size = 0;
                in >> x >> y >> size;
                snapshot.doors.push_back({x, y, size});
            }
            else if (kind == 'M')
            {
                in >> snapshot.room >> snapshot.track;
            }
            else if (kind == 'G')
            {
                int value = 0;
                while (in >> value)
                {
                    snapshot.code_operands.push_back(value);
                }
            }
            else if (kind == 'L')
            {
                std::array<int, 4> cell{};
                in >> cell[0] >> cell[1] >> cell[2] >> cell[3];
                snapshot.layers.push_back(cell);
            }
            else if (kind == 'W' || kind == 'Q')
            {
                int table = 0;
                if (kind == 'Q')
                {
                    in >> table;
                }
                std::string hex;
                in >> hex;
                const std::size_t size = kind == 'W' ? 16 : 4;
                if (hex.size() != size * 2 || table < 0 || table > 2)
                {
                    error = path + ": a " + std::string(1, kind) + " record that isn't " + std::to_string(size) + " bytes";
                    return false;
                }
                std::array<uint8_t, 16> bytes{};
                for (std::size_t i = 0; i < size; ++i)
                {
                    bytes[i] = static_cast<uint8_t>(std::stoi(hex.substr(i * 2, 2), nullptr, 16));
                }
                if (kind == 'W')
                {
                    snapshot.tile_swaps.push_back(bytes);
                }
                else
                {
                    snapshot.swap_flags[static_cast<std::size_t>(table)].push_back({bytes[0], bytes[1], bytes[2], bytes[3]});
                }
            }
            else if (kind == 'K')
            {
                in >> snapshot.gate_byte >> snapshot.gate_bit;
            }
            else if (kind == 'U')
            {
                int which = -1;
                std::string hex;
                in >> which >> hex;
                Ram::RoomTables& t = snapshot.room_tables;
                std::vector<uint8_t>* const tables[] = {&t.transitions, &t.fall, &t.climb, &t.exits};
                if (which < 0 || which > 3 || hex.size() % 2)
                {
                    error = path + ": a U record that isn't a table's bytes";
                    return false;
                }
                for (std::size_t i = 0; i + 1 < hex.size(); i += 2)
                {
                    tables[which]->push_back(static_cast<uint8_t>(std::stoi(hex.substr(i, 2), nullptr, 16)));
                }
            }
        }
        if (!room)
        {
            error = path + " has no R record";
            return false;
        }
        // The model reads the scripts where the game's ROM has them
        if (snapshot.behaviour_address != lsbm::kSpriteBehaviourOffsets || snapshot.behaviours.size() < 0x400)
        {
            error = path + ": no behaviour tables (P and B records) at the model's address";
            return false;
        }
        return true;
    }

    struct PlayerStart
    {
        int cx = 0, cy = 0, z = 0;
        uint8_t facing = DIR_NE;
        // LoadRoom_0's arrival mode (SetPlayerArrivalZ, with the room left as high as this one), or
        // none: Z as given
        std::optional<uint8_t> arrival_mode;
        // g_PlayerSpeed as frame 0 starts: the room before's (the game doesn't set it as a room
        // loads), which the caller gives as the engine's start has it
        uint16_t speed = 0;
    };

    // Why an entity's script no longer runs, or didn't finish its tick (POLICY: see the top)
    enum class Stop : uint8_t
    {
        NONE,
        UNSUPPORTED, // reached a command the engine doesn't run yet: for good
        LOOP,        // this frame's tick went round a loop, undone (cleared as each UpdateEntities starts)
        FAULT,       // a Lua condition failed (an error, its budget, no boolean): for good, its writes undone
    };

    // What the scenario's Lua hook made of a WaitForCondition ($36): NONE, not a Lua condition (the
    // command stays one the engine doesn't run); else the call's outcome
    enum class LuaResult : uint8_t
    {
        NONE,
        NOT_MET,
        MET,
        FAULT,
        UNSUPPORTED,
    };

    // The model's world: not copyable (the RAM reads the heightmap through a reference)
    struct World
    {
        lsbm::BRam r;
        Config config;
        Snapshot room;
        int count = 0; // the player and the room's sprites, to the end of the list as the room loaded
        // The entities whose slots ProjectAllSprites' d6 counts for the controller read, if not the
        // model's own table's (a model standing in for a larger room: scenario_test's model_slots)
        std::optional<std::size_t> read_slots;
        // :37 UpdateEntities runs (the scenario's behaviours: run), else it's skipped (frozen)
        bool behaviours = true;
        // POLICY: the most times a tick runs any one record (with the same RepeatCount) before it is
        // taken as a loop the game would never leave, and undone: the sprite table, g_RNG,
        // g_PlayerPendingHit and the log as they were before the tick's first command (the engine's
        // LOOP_VISITS, EntityBehaviours.cpp)
        int loop_visits = 4;
        std::array<Stop, 16> stop{}; // by slot
        std::set<std::string> notes; // what the model met that the engine logs once
        // The RAM the state commands reach (the flags, the map's buffers, the tile swaps), and the
        // buffers' trace hashes as the last frame left them
        lsbs::StateRam state;
        uint32_t heightmap_hash = 0, map_hash = 0;
        // The scenario's Lua conditions (scenario_test: the same host code as the engine's, on a
        // RamWorld over this RAM), by $36's param; and the story they read besides the flags
        std::function<LuaResult(World&, int slot, uint8_t id)> lua;
        // (API 10) The enemy AI (scenario_test: the release's own AI bank on the 68000 oracle,
        // tests/combat/AiRom.h, over this RAM, its OnTick this model's): for slot, RunEnemyAI's A
        // routine (b false) or RunEnemyAI_B (the behaviour command $2B). False where the engine
        // doesn't run the type's routine yet (POLICY: it stands, or its script stops at the $2B)
        std::function<bool(World&, int slot, bool b)> run_ai;
        // (CB9) RunEnemyAI's parked branch, CheckRespawnGhost (and FinishGhostRespawn's B routine),
        // for a parked slot that is initially hostile: unset, it does nothing
        std::function<void(World&, int slot)> respawn_ai;
        reference::Story story;
        // Slots a Lua condition stopped (FAULT or UNSUPPORTED): never run again, as the engine's
        std::array<bool, 16> lua_stopped{};
        // The sprite that last queued the player's pending hit (the log's last ContactDamage), which
        // stays pending, frame after frame, as g_PlayerPendingHit does: -1 none yet
        int hit_attacker = -1;
        // The player's damage (lsdm: the damage floors at :24, ProcessPlayerDamage at :42): the
        // defence, the boots worn and the paralysis count it reads
        lsdm::DamageRam damage;
        // (M0) The sword's RAM besides Ram's (g_SwordSwingFrame, g_SwordButtonMask, g_CarryPhase,
        // g_LockPlayerActions): what the action button (:31), HandleAttack (:33), ProcessDeadEnemies
        // (:34) and EB_Loot read and write (ram.inc), as the engine's state has them as the room loads
        struct SwordRam
        {
            uint8_t equippedSword = 0;      // g_EquippedSword $FF114E (an item id, 0 none)
            uint8_t equippedRing = 0;       // g_EquippedRing $FF1151
            uint16_t chargeMeter = 0;       // g_SwordChargeMeter $FF120A
            uint16_t chargedSwordW = 0;     // g_ChargedSwordW $FF12E4 (g_ChargedSword its low byte)
            uint16_t goldenStatueTimer = 0; // g_GoldenStatueTimer $FF12EC
            uint8_t gaiaAttackQueued = 0;   // g_GaiaAttackQueued $FF1157
        } sword;
        // (M0) The release's own code for :31 (ProcessActionButton), :33 (HandleAttack), :34
        // (ProcessDeadEnemies) and the loot's command $2D (EB_Loot), run on this RAM (scenario_test:
        // ModelCombat.h, the 68000 interpreter over the model's RAM, given --rom). Unset: the model
        // runs no action button, only HandleAttack's action clear, no deaths, and $2D isn't run
        std::function<void(World&)> action_button, handle_attack, process_dead_enemies;
        std::function<void(World&, int slot)> loot;
        World() = default;
        World(const World&) = delete;
        World& operator=(const World&) = delete;
    };

    // The room's 74x74 heightmap and map layers as the RAM holds them, hashed (trace::HashHeightmap,
    // HashLayers) into w's hashes
    inline void HashMap(World& w)
    {
        w.heightmap_hash = trace::HashHeightmap([&](int x, int y) {
            const std::size_t o = static_cast<std::size_t>(y * GridHeightmap::kStride + x * 2);
            return static_cast<uint16_t>(w.room.heightmap.bytes[o] << 8 | w.room.heightmap.bytes[o + 1]);
        });
        w.map_hash = trace::HashLayers([&](bool background, int x, int y) {
            return (background ? w.state.bg : w.state.fg)[static_cast<std::size_t>(y * lsbs::StateRam::kStrideCells + x)];
        });
    }

    // The commands the engine runs (POLICY): the first behaviour step's (design §1.5, challenge's
    // scope): Pause, MoveTimed, the turns and set-dirs, MoveRelative, GoToInstruction,
    // MoveUntilCollision, the random turns, the immediate turns, Freeze and SetSpeed*, the 180s,
    // Enable/DisableRotation, MoveRandomTime, MoveNoClip, UpdateSpriteFacing; and the vertical ones:
    // Jump, MoveUp/DownRelative, Enable/DisableGravity, MoveUp/DownTimed, MoveUp/DownAbsolute,
    // MoveUp/DownUntilCollision, MoveToXYPosImmediate, MoveToZPosImmediate, ResetToInitParams,
    // MoveUpToInitPos; and the carry's (ThrownObject, PutDownObject, Item, ThrownItem, PutDownItem,
    // SpecialAnimation: the model's action button (ModelCombat.h) stops at a pick-up or a carry,
    // an anomaly, so its Item never sees one)
    inline bool EngineCommand(uint8_t cmd)
    {
        using namespace lsbm;
        switch (cmd)
        {
        case BHV_JUMP:
        case BHV_MOVE_UP_RELATIVE:
        case BHV_MOVE_DOWN_RELATIVE:
        case BHV_ENABLE_GRAVITY:
        case BHV_DISABLE_GRAVITY:
        case BHV_MOVE_UP_TIMED:
        case BHV_MOVE_DOWN_TIMED:
        case BHV_MOVE_UP_ABSOLUTE:
        case BHV_MOVE_DOWN_ABSOLUTE:
        case BHV_MOVE_UP_UNTIL_COLLISION:
        case BHV_MOVE_DOWN_UNTIL_COLLISION:
        case BHV_MOVE_TO_XY_POS_IMM:
        case BHV_MOVE_TO_Z_POS_IMM:
        case BHV_RESET_TO_INIT_PARAMS:
        case BHV_MOVE_UP_TO_INIT_POS:
            return true;
        default:
            break;
        }
        return cmd <= 0x0D || cmd == 0x11 || cmd == 0x12 || cmd == 0x13 || cmd == 0x14 || cmd == 0x15 ||
               (cmd >= 0x17 && cmd <= 0x25) || cmd == 0x28 || cmd == 0x29 || cmd == 0x2A || cmd == 0x4F ||
               cmd == 0x58 ||
               // the second batch: MakeVisible/Invisible, the follows and flee, DespawnEntity, Hide,
               // ShowWhenCollisionClear, WaitSpriteNotHostile, SetEntitySpeed, Make(Non)Hostile,
               // Disable/EnableWalkBackwards, SetTargetPosition to PlaySound
               cmd == 0x0E || cmd == 0x0F || cmd == 0x26 || cmd == 0x2C || cmd == 0x33 || cmd == 0x3E ||
               cmd == 0x44 || cmd == 0x45 || cmd == 0x47 || cmd == 0x48 || cmd == 0x51 || cmd == 0x52 ||
               cmd == 0x53 || cmd == 0x54 || (cmd >= 0x5B && cmd <= 0x62) ||
               // the state's: SetFlag, WaitForFlagSet, ClearFlag, WaitForFlagClear, ActivateSwitch,
               // ResetSwitch, TriggerTileSwap
               cmd == 0x41 || cmd == 0x42 || cmd == 0x43 || cmd == 0x46 || cmd == 0x49 || cmd == 0x4A || cmd == 0x57 ||
               // the controller playback's: PlaybackInput, ResetPlayback, LockPlayerInput; RotatePlayer
               cmd == 0x34 || cmd == 0x35 || cmd == 0x37 || cmd == 0x50 ||
               // the carry's: ThrownObject, PutDownObject, Item, ThrownItem, PutDownItem, SpecialAnimation
               cmd == 0x10 || cmd == 0x16 || cmd == 0x2E || cmd == 0x2F || cmd == 0x32 || cmd == 0x55 ||
               // (CB10) the projectiles': ProjectileMove, ProjectileDiagRight, ProjectileDiagLeft,
               // ProjectileLevel
               cmd == 0x63 || cmd == 0x65 || cmd == 0x66 || cmd == 0x67;
    }

    // Where BehaviourLUTPtr is, as the trace gives it: the script whose bytes hold it (-1 past them all)
    // and the byte offset in it
    inline std::pair<int, int> LocateScript(const lsbm::BRam& r, uint32_t ptr)
    {
        if (ptr == 0)
        {
            return {-1, -1}; // (M0) cleared (clr.l BehaviourLUTPtr: the loot's, _dropFinish)
        }
        const int offset = static_cast<int>(ptr - lsbm::kSpriteBehaviourTable);
        int start = 0;
        for (int index = 0; index < 0x400; ++index)
        {
            const int length = r.rom.bytes[static_cast<std::size_t>(index)];
            if (offset >= start && offset < start + length)
            {
                return {index, offset - start};
            }
            start += length;
        }
        return {-1, offset - start};
    }

    // What the room's load reads besides the snapshot, the flags and the player: the inputs of
    // CheckFlags' DoCustomRoomActions (customroomactions1.asm and 2, loadroomsprites.asm:655-663),
    // which InitSprites runs after InitialiseSprites and before the flag tables; and where those
    // tables end the list (the model has no flag tables: the caller says, as for Make's hidden
    // list). The chain is the
    // release's own code, run on the model's RAM by the 68000 interpreter
    // (tests/rooms/RoomActionOracle.h: it reads the ROM's bytes alone, not the archive's
    // room_actions.yaml and not the engine), so the model needs no hand copy of its 36 branches.
    struct RoomLoad
    {
        // The release's chain; none: not run (the room loads as if it changed nothing)
        const room_action_oracle::Oracle* room_actions = nullptr;
        // g_BGM as the chain reads it: still the track the room before played (LoadRoomMusic runs
        // after InitSprites, mapload.asm:184), the tree-warp clearing's key; 0 before any has played
        uint8_t previous_bgm = 0;
        // g_OriginalRoom: the room asked for, before its story variant was chosen (a room change
        // writes it, ResolveStoryRoom); none: the room itself, as if entered by its own name
        std::optional<uint16_t> original_room;
        // g_Controller2State, the second pad (A+C+Start, $E0, keeps room 665's racers as they are);
        // held so from the load on
        uint8_t pad2 = 0;
        // g_ControllerPlayback as the room loads ($00FE: the new game's input lock, mapload.asm:149,
        // which room 751's entry releases)
        uint16_t playback = 0;
        // The slot whose X:Y CheckFlagsToHideMultipleSprites or CheckLockedDoorSpriteFlags
        // overwrites with $FFFF (the room's multiple hides or its opened locked door,
        // roomspriteflags.asm:170-195, after the hidden list's HideSprites), the first, which ends the
        // list there; none: the tables end nothing. The engine's (check_flags_oracle_test checks the
        // engine's passes against each ROM's own CheckFlags).
        std::optional<int> tables_end;
        // The later slots the other pass overwrites with $FFFF too; and whether _checkAndHide's
        // _hideLoop writes $FFFF over every slot after the end, to the 16th (FIX_SPRITE_HIDE:
        // spawn_rules.yaml's flag_hides_clear_later_slots), or the release keeps them behind the end,
        // as many slots as the room has (a spawn into the end slot brings them back)
        std::vector<int> later_ends;
        bool hide_clears_later = true;
        // The room's PermanentSwitchFlags entries (flags.permanent_switches): each a flag (byte * 8
        // + bit) and the slot (1-based) whose switch CheckPermanentSwitchFlags shows pressed when
        // the model's g_Flags has it set (roomspriteflags.asm:201-226, after the hides)
        std::vector<std::pair<uint16_t, int>> permanent_switches;
    };

    // CheckFlags' bsr.s DoCustomRoomActions (loadroomsprites.asm:655-663) on the model's RAM: the
    // sprite table from Player_X, g_Flags, g_CurrentRoom, g_OriginalRoom, g_BGM, the pads and
    // g_ControllerPlayback copied into the interpreter's RAM, the chain run with a5 = Sprite1_X, and
    // every byte it wrote put back. A write anywhere else is one the model doesn't keep: an error.
    inline void RunRoomActions(World& w, const RoomLoad& load)
    {
        namespace ram = cond_oracle::ram;
        namespace at = room_action_oracle::address;
        lsbm::BRam& r = w.r;
        cond_oracle::RamState state;
        for (std::size_t i = 0; i < r.spr.size(); ++i)
        {
            state.ram.SetU8(ram::PLAYER_X + static_cast<uint32_t>(i), r.spr[i]);
        }
        const std::size_t flag_bytes = std::min<std::size_t>(w.state.flagRam.size(), ram::FLAG_BYTES);
        for (std::size_t i = 0; i < flag_bytes; ++i)
        {
            state.ram.SetU8(ram::FLAGS + static_cast<uint32_t>(i), w.state.flagRam[i]);
        }
        state.ram.SetU16(at::CURRENT_ROOM, r.currentRoom);
        state.ram.SetU16(at::ORIGINAL_ROOM, r.originalRoom);
        state.ram.SetU8(at::BGM, load.previous_bgm);
        state.ram.SetU8(at::CONTROLLER1_STATE, r.controller1);
        state.ram.SetU8(at::CONTROLLER2_STATE, r.controller2);
        state.ram.SetU16(ram::CONTROLLER_PLAYBACK, r.controllerPlayback);
        const cond_oracle::Result result = load.room_actions->Run(state);
        for (const cond_oracle::RamWrite& write : result.writes)
        {
            for (int i = 0; i < write.size; ++i)
            {
                const uint32_t address = write.address + static_cast<uint32_t>(i);
                const uint8_t value = static_cast<uint8_t>(write.new_value >> (8 * (write.size - 1 - i)));
                if (address >= ram::PLAYER_X && address < ram::PLAYER_X + r.spr.size())
                {
                    r.spr[address - ram::PLAYER_X] = value;
                }
                else if (address >= ram::FLAGS && address < ram::FLAGS + flag_bytes)
                {
                    w.state.flagRam[address - ram::FLAGS] = value;
                }
                else if (address == ram::CONTROLLER_PLAYBACK || address == ram::CONTROLLER_PLAYBACK_TIMER)
                {
                    const int shift = address == ram::CONTROLLER_PLAYBACK ? 8 : 0;
                    r.controllerPlayback = static_cast<uint16_t>((r.controllerPlayback & ~(0xFF << shift)) | (value << shift));
                }
                else
                {
                    char where[64];
                    std::snprintf(where, sizeof(where), "$%06X (at $%06X)", address, write.pc);
                    throw std::runtime_error(std::string("the room actions wrote ") + where + ", which the model doesn't keep");
                }
            }
        }
    }

    inline void PutSlot(lsbm::BRam& r, int slot, const Snapshot::Row& row)
    {
        const int* v = row.v;
        const uint32_t a = static_cast<uint32_t>(slot) * SPRITE_SIZE;
        r.sb(a + off::X, uint8_t(v[1]));
        r.sb(a + off::Y, uint8_t(v[2]));
        r.sb(a + off::SubX, uint8_t(v[3]));
        r.sb(a + off::SubY, uint8_t(v[4]));
        r.sb(a + off::RotationAndSize, uint8_t(v[5]));
        r.sb(a + off::Height, uint8_t(v[6]));
        r.sw(a + off::Z, uint16_t(v[7]));
        r.sb(a + off::StateFlags, uint8_t(v[8]));
        r.sb(a + off::Speed, uint8_t(v[9]));
        r.sb(a + off::SpriteGraphic, uint8_t(v[10]));
        r.sb(a + off::InteractFlags, uint8_t(v[11]));
        r.sb(a + off::FallRate, uint8_t(v[12]));
        r.sb(a + off::BehavCmd, uint8_t(v[13]));
        r.sb(a + off::BehavParam, uint8_t(v[14]));
        r.sw(a + off::AttackStrength, uint16_t(v[15]));
        r.sw(a + off::ItemDropProbability, uint16_t(v[16]));
        r.sb(a + off::GoldOrChestContents, uint8_t(v[17]));
        r.sb(a + off::Dialogue, uint8_t(v[18]));
        r.sb(a + off::CombatFlags, uint8_t(v[19]));
        r.sb(a + off::SpriteType, uint8_t(v[20]));
        r.sb(a + ANIM_FLAGS, uint8_t(v[21]));
        r.sw(a + off::AnimationIndex, uint16_t(v[22]));
        r.sw(a + off::AnimationFrame, uint16_t(v[23]));
        r.sb(a + off::TileSource, uint8_t(v[24] ? 0x08 : 0x00));
        r.sb(a + off::AnimCtrl, 0x01);
        r.sb(a + off::MovedDirFlags, 0xFF);           // loadroomsprites.asm:414
        r.sw(a + off::SpriteUnderneath, 0xFFFF);      // :430
        r.sw(a + lsbm::boff::BehaviourLUTIndex, uint16_t(v[25]));
        r.sb(a + off::AIState, uint8_t(v[26]));
        // A hostile one's health, CurrentSubHealth, Defence and ItemDrop, which the snapshot hasn't
        // (GetEnemyStats, :455-459: the rest of what it writes is the snapshot's, which a scenario
        // may have changed)
        if (r.b(a + off::InteractFlags) & 0x80)
        {
            lsbm::BRam stats;
            stats.enemyStats = r.enemyStats;
            stats.sb(a + off::SpriteType, r.b(a + off::SpriteType));
            lsbm::GetEnemyStats(stats, a);
            for (const uint32_t o : {lsbm::boff::CurrentHealth, lsbm::boff::CurrentSubHealth, lsbm::boff::ItemDrop})
            {
                r.sb(a + o, stats.b(a + o));
            }
            r.sw(a + lsbm::boff::Defence, stats.w(a + lsbm::boff::Defence));
        }
        // _saveInitState (:524-537), before CheckFlags hides any: the spawn as the snapshot has it,
        // MaxHealth its CurrentHealth (0 for one that isn't hostile)
        r.sw(a + lsbm::boff::InitX, r.w(a + off::X));
        r.sw(a + lsbm::boff::InitSubX, r.w(a + off::SubX));
        r.sw(a + lsbm::boff::InitRotAndSize, r.w(a + off::RotationAndSize));
        r.sb(a + lsbm::boff::InitTileSource, r.b(a + off::TileSource));
        r.sw(a + lsbm::boff::InitAnimCtrl, r.w(a + off::AnimCtrl));
        r.sb(a + lsbm::boff::InitInteractFlags, uint8_t(v[11]));
        r.sw(a + lsbm::boff::InitZ, r.w(a + off::Z));
        r.sb(a + lsbm::boff::InitGoldOrChestCont, r.b(a + off::GoldOrChestContents));
        r.sb(a + lsbm::boff::InitCombatFlags, r.b(a + off::CombatFlags));
        r.sw(a + lsbm::boff::InitDialogue, r.w(a + off::Dialogue));
        r.sw(a + lsbm::boff::MaxHealth, r.w(a + lsbm::boff::CurrentHealth));
    }

    // The RAM as InitSprites and InitPlayerForRoom leave it, the snapshot's sprites as they are (the
    // caller edits the snapshot first to override or add sprites). hidden: the slots the room's flag
    // tables hide (the model has no flag tables: the caller says which), parked by HideSprite as
    // CheckFlags does, before InitSpritePositions (loadroomsprites.asm:9-10), which then skips them.
    // No ghost validation (design M4).
    // Each sprite's script loads as InitialiseSprites loads it (LoadSpriteBehaviour and the phase
    // stagger, loadroomsprites.asm:432-441, the model's SpawnLoadBehaviour), in room order; the
    // snapshot's BehavCmd and BehavParam (snapshot.py's, from the same asm) must be what it loads.
    // seed: g_RNG as the first frame starts. parked_x: the items InitialiseSprites parks as it goes
    // (the model has no game state: the caller says which), their X byte $7F (move.b #$7F,X(a1),
    // :162, :189), before _saveInitState captures it (InitX), and before CheckFlags. flags: the
    // first bytes of g_Flags as the room loads (the model has no game state: the caller says, after
    // LoadRoom_0's bookkeeping), which choose the tile swaps the room's flags apply as its map loads
    // (CheckRoomGfxFlags, before the player and the sprites are placed), which the room actions read
    // and write, and which the scripts read. load: the room actions' other inputs, and the chain,
    // run after the player is placed (InitPlayerForRoom, SetPlayerArrivalZ) and before the hidden
    // list's HideSprites (CheckFlags: DoCustomRoomActions, then the tables). The sprites the room
    // has are then those before the end of the list (X byte bit 7, which the chain's end_list
    // writes): every walk of the table stops there, the trace's too.
    inline void Make(World& w, const Config& config, const PlayerStart& p, const std::vector<int>& hidden = {},
                     uint16_t seed = 0, const std::vector<int>& parked_x = {}, const std::vector<uint8_t>& flags = {},
                     const RoomLoad& load = {})
    {
        w.config = config;
        lsbm::BRam& r = w.r;
        r = lsbm::BRam{};
        r.rom.bytes = w.room.behaviours;
        r.enemyStats = w.room.enemy_stats;
        r.config = config;
        r.rng = seed;
        w.stop.fill(Stop::NONE);
        w.lua_stopped.fill(false);
        w.notes.clear();
        r.ClearSpriteTable();
        w.hit_attacker = -1;
        int last = 0;
        for (const Snapshot::Row& row : w.room.rows)
        {
            PutSlot(r, row.v[0], row);
            last = std::max(last, row.v[0]);
            if (std::find(parked_x.begin(), parked_x.end(), row.v[0]) != parked_x.end())
            {
                const uint32_t a = static_cast<uint32_t>(row.v[0]) * SPRITE_SIZE;
                r.sb(a + off::X, 0x7F);
                r.sw(a + lsbm::boff::InitX, r.w(a + off::X));
            }
        }
        for (const Snapshot::Row& row : w.room.rows)
        {
            const uint32_t a = static_cast<uint32_t>(row.v[0]) * SPRITE_SIZE;
            const uint16_t index = r.w(a + lsbm::boff::BehaviourLUTIndex);
            lsbm::LoadSpriteBehaviour(r, a);
            if (index == 0x0001) // :436-441
            {
                r.sb(a + off::BehavParam, uint8_t(r.b(a + off::BehavParam) - r.behavPhaseStagger));
                r.behavPhaseStagger = uint8_t((r.behavPhaseStagger + 3) & 0x0F);
            }
            // (CB9) _saveInitState's :531 and :533 (after the load, :434: CheckRespawnGhost's
            // restore reads them)
            r.sw(a + lsbm::boff::InitBehavParam, r.w(a + off::BehavParam));
            lsbm::wl(r, a + lsbm::boff::InitBehaviourLUTPtr, lsbm::rl(r, a + off::BehaviourLUTPtr));
            if (r.b(a + off::BehavCmd) != row.v[13] || r.b(a + off::BehavParam) != row.v[14])
            {
                throw std::runtime_error("slot " + std::to_string(row.v[0]) + ": the snapshot's script start (" +
                                         std::to_string(row.v[13]) + ", " + std::to_string(row.v[14]) +
                                         ") isn't what the model loads (" + std::to_string(r.b(a + off::BehavCmd)) +
                                         ", " + std::to_string(r.b(a + off::BehavParam)) + ")");
            }
        }
        w.count = 1 + last;
        if (w.count <= 16)
        {
            r.Terminate(w.count);
        }
        r.roomMinHeight = uint8_t(w.room.min_height);
        r.roomMaxHeight = uint8_t(w.room.max_height);
        // The room as LoadRoom_0 leaves it (mapload.asm): g_CurrentRoom; g_OriginalRoom as the load
        // gives it, else as if it had been entered by its own name (a change into a variant would
        // have written the original's);
        // the warps (LoadAllWarps) and the pit's and ladder's rooms (LoadFallClimbDests), from the
        // ROM's tables, which the archive's must agree with; and g_Flags, which the changes read
        r.currentRoom = static_cast<uint16_t>(w.room.room);
        r.originalRoom = load.original_room.value_or(r.currentRoom);
        r.controller2 = load.pad2;
        r.controllerPlayback = load.playback;
        r.roomTables = &w.room.room_tables;
        r.flags = w.state.flagRam.data();
        lsgm::LoadAllWarps(r);
        lsgm::LoadFallClimbDests(r);
        if (!(r.roomFallDest & 0x8000) != w.room.fall || !(r.roomClimbDest & 0x8000) != w.room.climb)
        {
            throw std::runtime_error("the ROM's fall or climb destination (RoomFallDestination, RoomClimbDestination) "
                                     "isn't the archive's (the R record)");
        }
        // What the floors that lead to other rooms read (ProcessFloorType): InputPlayback,
        // DoorTable's entries for the room (CheckForDoorNE/NW's loop, doors.asm:78-94: up to $20,
        // X and Y in the low 6 bits of their bytes), g_CurrentRoom against ROOM_NOLE_WARP and g_BGM
        // against SND_MusicTreeWarp (the release's operands: G)
        r.inputPlayback = w.room.input_playback;
        r.inputPlaybackAddr = 0;
        r.doorAt = [&doors = w.room.doors](uint8_t x, uint8_t y)
        {
            for (std::size_t k = 0; k < doors.size() && k < 0x20; ++k)
            {
                if ((doors[k][0] & 0x3F) == x && (doors[k][1] & 0x3F) == y)
                {
                    return doors[k][2];
                }
            }
            return -1;
        };
        // The door's graphic cleared from the map's foreground (g_ForegroundBlocks: the state's)
        r.clearForegroundBlock = [&state = w.state](uint16_t offset)
        {
            if (offset / 2u < state.fg.size())
            {
                state.fg[offset / 2u] = 0;
            }
        };
        if (w.room.code_operands.size() != 12)
        {
            throw std::runtime_error("the snapshot has no G record of 12 operands");
        }
        const std::vector<int>& g = w.room.code_operands;
        // (g_Flags as the room loads: flags, which go into the state's below)
        const auto flag_set = [&flags](int byte, int bit)
        { return byte >= 0 && static_cast<std::size_t>(byte) < flags.size() && ((flags[byte] >> bit) & 1); };
        r.noleWarpRoom = w.room.room == g[10];
        // g_BGM as the room's load leaves it (LoadRoomMusic, mapload.asm:302-322): its track with the
        // story's swaps; while the intro's flag is set, the track before it, which the harness hasn't
        // (none plays: the engine's session starts with none either)
        int bgm = w.room.track;
        if (flag_set(g[0], g[1]))
        {
            bgm = -1;
        }
        else
        {
            if (bgm == g[2] && flag_set(g[3], g[4]))   // :308-312
            {
                bgm = g[5];
            }
            if (bgm == g[6] && flag_set(g[7], g[8]))   // :315-319
            {
                bgm = g[9];
            }
        }
        r.treeWarpMusic = bgm == g[11];
        // The player (InitPlayerForRoom: size 8, height $1F, nothing underneath); MovedDirFlags $0F as
        // after any step (design §7.1). An accepted deviation, the engine's too (MOVED_ALL_DIRECTIONS,
        // Player.cpp): after power-on the game's are 0 until the first step, and GetDropDistance uses
        // the cached FloorHeight until then. Both sides share it, so this harness can't see it; it
        // only matters if the floor under a player who has never walked changes.
        r.sb(off::X, uint8_t(p.cx >> 4));
        r.sb(off::Y, uint8_t(p.cy >> 4));
        r.sb(off::SubX, uint8_t(p.cx & 15));
        r.sb(off::SubY, uint8_t(p.cy & 15));
        r.sb(off::RotationAndSize, uint8_t(p.facing | 8));
        r.playerSpeed = p.speed;
        r.sb(off::Height, 0x1F);
        r.sw(off::Z, uint16_t(p.z));
        r.sw(off::SpriteUnderneath, 0xFFFF);
        r.sb(off::MovedDirFlags, 0x0F);
        // Player_AnimCtrl 0: InitLoadGameState clears the player's entry (mapload.asm:104-122), and
        // only a cutscene's transformation sets it ($8141, $814D: UpdatePlayerStatusEffects' $01
        // once LoadSprites clears AC_FRAME_DIRTY), which the model doesn't run
        r.sb(off::AnimCtrl, 0x00);
        r.heightmap = [&heightmap = w.room.heightmap](uint16_t rel) { return heightmap(rel); };
        // The state's RAM: g_Flags, the map layers (the snapshot's cells; 0 elsewhere, as ExtractMap
        // pads them) and the heightmap, g_CurrentRoom and the ROM's tile swaps; the room's flags'
        // swaps (LoadRoomParams' CheckRoomGfxFlags, mapload.asm:474); the commands through the hook
        w.state = lsbs::StateRam{};
        for (std::size_t i = 0; i < flags.size() && i < w.state.flagRam.size(); ++i)
        {
            w.state.flagRam[i] = flags[i];
        }
        for (const auto& cell : w.room.layers)
        {
            if (cell[0] >= 0 && cell[1] >= 0 && cell[0] < lsbs::StateRam::kStrideCells && cell[1] < lsbs::StateRam::kStrideCells)
            {
                const std::size_t at = static_cast<std::size_t>(cell[1] * lsbs::StateRam::kStrideCells + cell[0]);
                w.state.fg[at] = static_cast<uint16_t>(cell[2]);
                w.state.bg[at] = static_cast<uint16_t>(cell[3]);
            }
        }
        w.state.heightmap = &w.room.heightmap;
        w.state.currentRoom = static_cast<uint16_t>(w.room.room);
        w.state.tileSwaps = w.room.tile_swaps;
        lsbs::CheckRoomGfxFlags(w.state, w.room.swap_flags[0], w.room.swap_flags[1], w.room.swap_flags[2], w.room.gate_byte,
                                w.room.gate_bit);
        if (w.state.hung)
        {
            throw std::runtime_error("the room's flags apply a tile swap the room hasn't: the game hangs as it loads");
        }
        r.unmodelled = [&state = w.state](lsbm::BRam& m, uint32_t a5, uint8_t cmd) { return lsbs::Dispatch(m, state, a5, cmd); };
        // EB_PlaybackInput's and EB_LockPlayerInput's jsr PlaybackInput (the snapshot's I table)
        r.playbackInput = [](lsbm::BRam& m, uint8_t d0) { PlaybackInput(m, d0); };
        HashMap(w);
        if (p.arrival_mode)
        {
            // LoadRoom_0 (mapload.asm:167-170): the player's box where they were, then their arrival
            CalcSpriteHitbox(r, kPlayer);
            SetPlayerArrivalZ(r, *p.arrival_mode, r.roomMaxHeight);
        }
        // CheckFlags (loadroomsprites.asm:655-663): the room actions, then the tables' hides
        if (load.room_actions)
        {
            RunRoomActions(w, load);
        }
        for (const int slot : hidden)
        {
            if (slot >= 1 && slot < w.count)
            {
                HideSprite(r, static_cast<uint32_t>(slot) * SPRITE_SIZE);
            }
        }
        if (load.tables_end && *load.tables_end >= 1 && *load.tables_end <= 15)
        {
            r.Terminate(*load.tables_end);
            for (const int end : load.later_ends)
            {
                if (end > *load.tables_end && end <= 15)
                {
                    r.Terminate(end);
                }
            }
            for (int slot = *load.tables_end + 1; load.hide_clears_later && slot <= 16; ++slot)
            {
                r.Terminate(slot);
            }
        }
        // CheckPermanentSwitchFlags: facing SW, AnimationIndex 4, SF_HIDDEN cleared, the script's
        // word cleared (EB_NULL), RF_LAYOUT_DIRTY
        for (const auto& [flag, slot] : load.permanent_switches)
        {
            if (slot < 1 || slot > 15 || flag / 8u >= w.state.flagRam.size() || !((w.state.flagRam[flag / 8u] >> (flag & 7)) & 1))
            {
                continue;
            }
            const uint32_t a = static_cast<uint32_t>(slot) * SPRITE_SIZE;
            r.sb(a + off::RotationAndSize, static_cast<uint8_t>((r.b(a + off::RotationAndSize) & ~lsgm::DIR_MASK) | lsgm::DIR_SW));
            r.sw(a + off::AnimationIndex, 0x0004);
            r.sb(a + off::StateFlags, static_cast<uint8_t>(r.b(a + off::StateFlags) & ~(1u << lsgm::SF_HIDDEN)));
            r.sw(a + off::BehavParam, 0);
            r.sb(a + off::RenderFlags, static_cast<uint8_t>(r.b(a + off::RenderFlags) | (1u << lsbm::RF_LAYOUT_DIRTY)));
        }
        InitSpritePositions(r, config);
        // The slots there are: to the end of the list, or (a release that keeps the slots after a
        // flag pass's end) every one the room has, those behind the end as the load left them
        const bool kept = load.tables_end && !load.hide_clears_later;
        for (int slot = 1; !kept && slot < w.count && slot <= 15; ++slot)
        {
            if (r.b(static_cast<uint32_t>(slot) * SPRITE_SIZE + off::X) & 0x80)
            {
                w.count = slot;
                break;
            }
        }
        // InitRoomSpriteGfx (LoadRoom, mapload.asm:293), to the end of the list: _roomLoadSprite's bset
        // #IF_NO_ROTATE for a sprite whose tiles LoadSpriteTiles decompressed (spriterender.asm:285-288)
        for (int slot = 1; slot < w.count && slot <= 15; ++slot)
        {
            const uint32_t a = static_cast<uint32_t>(slot) * SPRITE_SIZE;
            if (r.b(a + off::X) & 0x80)
            {
                break;
            }
            if (w.room.compressed.count(r.b(a + off::SpriteGraphic)))
            {
                r.sb(a + off::InteractFlags, static_cast<uint8_t>(r.b(a + off::InteractFlags) | (1u << IF_NO_ROTATE)));
            }
        }
        // g_PrevGroundHeight as if they'd arrived on the cell they start on (the game's is the last
        // cell left, or the floor a warp latched: _doorEnter, HandleFloorWarpPad), so a warp pad or
        // an exit under them waits for them to leave it and come back (the engine's start too,
        // Player::Enter)
        r.prevGroundHeight = r.w(off::GroundHeight);
        // d6 as LoadRoom_0's LoadSprites leaves it (mapload.asm:179), which the first frame's
        // controller read adds into g_RNG (the game's fade-in after it, FadeInFromDarkness' dbf,
        // would leave $FFFF: the harness's load has none, as the engine's start)
        r.d6 = lsgm::ProjectAllSpritesD6(r);
    }

    // UpdateSpriteFrame without behaviours (spriteanimation.asm)
    inline void SetPose(Ram& r, uint32_t a, uint16_t index, bool flip)
    {
        r.sw(a + off::AnimationIndex, index);
        r.sb(a + off::TileSource, uint8_t((r.b(a + off::TileSource) & ~0x08) | (flip ? 0x08 : 0)));
    }
    inline void RotatedFrame(Ram& r, uint32_t a, uint16_t d1, uint8_t d3) // GetRotatedFrame :116-139
    {
        const uint8_t facing = r.b(a + off::RotationAndSize) & DIR_MASK;
        if ((d3 & 0x10) || facing == 0) return SetPose(r, a, d1, false);
        if (facing == DIR_SW) return SetPose(r, a, uint16_t(d1 + 4), false);
        if (facing > DIR_SW) return SetPose(r, a, d1, true);
        return SetPose(r, a, uint16_t(d1 + 4), true);
    }
    inline void RotatedAnimIdx(Ram& r, uint32_t a, uint16_t d2) // GetRotatedAnimIdx :339-364
    {
        // Walking backwards (CombatFlags bit 1) shows the facing turned round (:340-343): the jump pose
        // as the walk's
        constexpr uint8_t CF_WALK_BACKWARDS = 0x02;
        uint8_t facing = r.b(a + off::RotationAndSize);
        if (r.b(a + off::CombatFlags) & CF_WALK_BACKWARDS) facing ^= DIR_FLIP;
        facing &= DIR_MASK;
        if (facing == 0) return SetPose(r, a, d2, false);
        if (facing == DIR_SW) return SetPose(r, a, uint16_t(d2 + 4), false);
        if (facing > DIR_SW) return SetPose(r, a, d2, true);
        return SetPose(r, a, uint16_t(d2 + 4), true);
    }
    inline void ResetFrame(Ram& r, uint32_t a, uint8_t d3) // _resetFrame :94-114
    {
        r.sw(a + off::AnimationFrame, 0);
        uint16_t d1 = (r.b(a + off::CombatFlags) & 0x40) ? 8 : 0;
        if (d3 & 0x02) d1 = 8;
        RotatedFrame(r, a, d1, d3);
    }
    // LoadWalkAnimFrame :197-301: the walk cycle's phase steps by Speed (twice it for an eight-frame
    // walk; 2 or 4 at speed 0), and its frame on each pass of 7, at once on a change of direction
    inline void WalkFrame(Ram& r, uint32_t a, uint16_t d0, uint16_t d2, uint8_t d3)
    {
        constexpr uint8_t CF_WALK_BACKWARDS = 0x02, CF_ALT_ANIM_BANK = 0x40;
        const uint8_t combat = r.b(a + off::CombatFlags);
        const uint8_t d1 = uint8_t(d0 & 0x000F); // andi.w #ACT_WALK_MASK,d1
        uint8_t d5 = 0;
        uint16_t d4 = 0;
        uint8_t d7 = 0;
        const auto direction = [&] { // andi.b #$0F,d2; cmp.b d1,d2; beq; move.b #8,AnimPhase
            if (uint8_t(d2 & 0x0F) != d1) r.sb(a + off::AnimPhase, 0x08);
        };
        if (d3 & 0x40) // _walk8 :228-243
        {
            d5 = 0x1C;
            d4 = 0x0008;
            direction();
            d7 = uint8_t(r.b(a + off::Speed) * 2);
            if (d7 == 0) d7 = 4;
        }
        else
        {
            if (d3 & 0x08) // _walk2 :294-301
            {
                d5 = 0x04;
                d4 = (combat & CF_ALT_ANIM_BANK) ? 0x0008 : 0;
            }
            else // _walk4 :245-251
            {
                d5 = 0x0C;
                d4 = (combat & CF_ALT_ANIM_BANK) ? 0x0018 : 0;
            }
            direction(); // _walkPhase :253-257
            d7 = r.b(a + off::Speed); // _walkTick :259-264
            if (d7 == 0) d7 = 2;
        }
        const uint8_t old = r.b(a + off::AnimPhase); // _walkAdv :266-276
        uint8_t phase = (combat & CF_WALK_BACKWARDS) ? uint8_t(old - d7) : uint8_t(old + d7);
        phase &= uint8_t(-d7);
        r.sb(a + off::AnimPhase, phase);
        if (old > 0x07) // :277-286
        {
            r.sb(a + off::AnimPhase, uint8_t(old & 0x07));
            r.sb(a + off::AnimationFrame + 1, uint8_t((r.b(a + off::AnimationFrame + 1) + 4) & d5));
            r.sb(a + off::AnimCtrl, uint8_t(r.b(a + off::AnimCtrl) | 0x80));
        }
        uint8_t facing = r.b(a + off::RotationAndSize); // _walkFacing :288-292
        if (combat & CF_WALK_BACKWARDS) facing ^= DIR_FLIP;
        facing &= DIR_MASK;
        if ((d3 & 0x10) || facing == 0) return SetPose(r, a, d4, false); // _walkNoFlip
        if (facing == DIR_SW) return SetPose(r, a, uint16_t(d4 + 4), false); // _walkNEIdx
        if (facing > DIR_SW) return SetPose(r, a, d4, true); // _walkFlip
        return SetPose(r, a, uint16_t(d4 + 4), true);
    }
    inline void UpdateSpriteFrame(Ram& r, uint32_t a)
    {
        const uint16_t d2 = r.w(a + off::PrevAction);
        const uint16_t d0 = r.w(a + off::QueuedAction);
        r.sw(a + off::PrevAction, d0);
        // A hurt sprite (IF_HURT) without a hit effect showing flickers: bchg #IF_NO_DRAW (:36-41)
        if ((r.b(a + off::InteractFlags) & 0x02) && (r.b(a + off::RenderFlags) & 0x07) == 0)
        {
            r.sb(a + off::InteractFlags, uint8_t(r.b(a + off::InteractFlags) ^ 0x40));
        }
        if ((r.b(a + off::AnimCtrl) & 0x7F) == 0)
        {
            r.sb(a + off::AnimCtrl, uint8_t(r.b(a + off::AnimCtrl) & 0x7F));
            return;
        }
        const uint8_t d3 = r.b(a + ANIM_FLAGS);
        const auto changed = [&]() -> bool { // CheckAnimActionChanged :402-415
            if (d0 == d2) return false;
            r.sb(a + off::AnimCtrl, uint8_t(r.b(a + off::AnimCtrl) | 0x80));
            return true;
        };
        const auto damage = [&]() { // LoadDamageAnimFrame :380-396
            if (!(d3 & 0x20)) return;
            if (!changed()) return;
            r.sw(a + off::AnimationFrame, 0);
            RotatedAnimIdx(r, a, (d3 & 0x04) ? 0x20 : 0x18);
        };
        if ((d3 & 0x20) && (d0 & 0x2000)) return damage(); // :47-51
        const auto idle = [&]() { // LoadIdleAnimFrame :87-92
            if (!(d3 & 0x01)) // _idleCycle :172-195
            {
                const uint8_t p0 = r.b(a + off::AnimPhase);
                uint8_t s = r.b(a + off::Speed);
                if (!s) s = 1;
                uint8_t p1 = uint8_t(p0 + s);
                p1 &= uint8_t(-s);
                r.sb(a + off::AnimPhase, p1);
                if (p0 <= 0x3F) return;
                r.sb(a + off::AnimPhase, uint8_t(p0 & 0x3F));
                r.sb(a + off::AnimationFrame + 1, uint8_t((r.b(a + off::AnimationFrame + 1) + 4) & 4));
                r.sb(a + off::AnimCtrl, uint8_t(r.b(a + off::AnimCtrl) | 0x80));
                return;
            }
            if (r.b(a + off::InteractFlags) & 0x01) return;
            if (!changed()) return;
            ResetFrame(r, a, d3);
        };
        if (r.b(a + off::AnimCtrl) & 0x80) return ResetFrame(r, a, d3); // :55-56
        if ((d0 & 0xFF) == 0xFF) // _pickupFrame :145-170 (a ninja's stance)
        {
            if (r.b(a + off::InteractFlags) & 0x01) return;
            r.sw(a + off::PrevAction, 0);
            if (!changed()) return;
            const uint16_t bits = (d2 == 0xFFFF ? 0 : d2) & 0x07C0;
            if (bits == 0) // _pickupIdle
            {
                r.sw(a + off::AnimationFrame, 0);
                return RotatedFrame(r, a, (r.b(a + off::CombatFlags) & 0x40) ? 8 : 0, d3);
            }
            r.sw(a + off::AnimationFrame, uint16_t((bits - 0x40) >> 4));
            return RotatedFrame(r, a, (d3 & 0x02) ? 0x18 : 0x10, d3);
        }
        if (d0 == 0) return idle();
        if (r.b(a + off::InteractFlags) & 0x01) return; // :61-62
        if (d0 & 0x2000) return damage(); // :63-65
        if (d0 & 0x0700) // LoadAttackAnimFrame :308-337
        {
            if (!changed()) return;
            const uint16_t attack = d0 & 0x0700;
            r.sw(a + off::AnimationFrame, attack == 0x0700 ? 0x18 : uint16_t((attack - 0x0100) >> 6));
            return RotatedAnimIdx(r, a, (d3 & 0x40) ? 0x38 : 0x08);
        }
        if (d0 & 0x0030) // LoadJumpAnimFrame :366-378
        {
            if (!(d3 & 0x04)) return idle();
            if (!changed()) return;
            r.sw(a + off::AnimationFrame, 0);
            return RotatedAnimIdx(r, a, (d3 & 0x40) ? 0x20 : 0x10);
        }
        if (d0 & 0x000F) return WalkFrame(r, a, d0, d2, d3);
    }
    inline void UpdateFrames(Ram& r) // spriteanimation.asm:3-20
    {
        uint32_t a = kSprite1;
        for (int d7 = 0xE; d7 >= 0; --d7, a += SPRITE_SIZE)
        {
            const uint8_t x = r.b(a);
            if (x & 0x80) return;
            if (x == 0x7F) continue;
            UpdateSpriteFrame(r, a);
        }
    }
    // MoveSpriteWithPlatform, spritebehaviours.asm:2363-2405: a sprite standing on a moving one takes
    // a step in the carrier's walk direction (its Action1 walk bits) at its speed (MoveSpriteForward's
    // direction chunks), unless frictionless; RIDING (set by the caller) keeps its walk bits clear
    inline void MoveSpriteWithPlatform(lsbm::BRam& r, uint32_t a5)
    {
        constexpr uint8_t IF_FRICTIONLESS = 2;
        lsbm::UpdateCarriedSpritePos(r, a5);                               // :2364
        const uint16_t d0 = r.w(a5 + off::SpriteUnderneath);               // :2365-2366
        if (d0 & 0x8000) return;
        if (btstb(r.b(a5 + off::InteractFlags), IF_FRICTIONLESS)) return; // :2367-2368
        const uint32_t a0 = d0;                                            // :2369-2370
        const uint8_t speed = r.b(a0 + off::Speed) & 0x0F;                 // :2371-2373
        if (speed == 0) return;
        const uint8_t saved = r.b(a5 + off::Speed);                        // :2374-2375
        r.sb(a5 + off::Speed, speed);                                      // MoveSpriteInCarrierDir :2383
        const uint8_t d1 = r.b(a0 + off::Action1);                         // :2384
        if (d1 & 0x01) lsbm::detail::MoveDir(r, a5, false, true);          // :2385-2387 _moveNE
        else if (d1 & 0x02) lsbm::detail::MoveDir(r, a5, false, false);    // :2388-2390 _moveSW
        else if (d1 & 0x04) lsbm::detail::MoveDir(r, a5, true, true);      // :2391-2393 _moveNW
        else if (d1 & 0x08) lsbm::detail::MoveDir(r, a5, true, false);     // :2394-2396 _moveSE
        r.sb(a5 + off::Speed, saved);                                      // :2377-2378
    }
    // MoveSpriteWithPlatformZ, :2402-2422: up with a jumping carrier, unless carried
    inline void MoveSpriteWithPlatformZ(Ram& r, uint32_t a5)
    {
        const uint16_t su = r.w(a5 + off::SpriteUnderneath);
        if ((su & 0x8000) || btstb(r.b(a5 + off::StateFlags), SF_CARRIED) || !btstb(r.b(su + off::Action1), ACTB_JUMP))
        {
            return;
        }
        const uint16_t d = uint16_t(r.w(su + off::HitBoxZEnd) - r.w(a5 + off::Z) + 1);
        if (d != 0)
        {
            r.sw(a5 + off::Z, uint16_t(r.w(a5 + off::Z) + d));
            r.sw(a5 + off::HitBoxZEnd, uint16_t(r.w(a5 + off::HitBoxZEnd) + d));
        }
    }
    // MoveSpritesWithPlatforms, :2338-2361, with the RIDING bit set and cleared round each sprite
    inline void MoveSpritesWithPlatforms(lsbm::BRam& r)
    {
        uint32_t a5 = kSprite1;
        for (int d7 = 0xE; d7 >= 0; --d7, a5 += SPRITE_SIZE)
        {
            const uint8_t x = r.b(a5);
            if (x & 0x80) return;
            if (x == 0x7F) continue;
            r.sb(a5 + off::QueuedAction, uint8_t(r.b(a5 + off::QueuedAction) | 0x08));
            // A hostile rider carried into the player queues its hit (ApplyContactDamage): logged with
            // the sprite, as OnTick's are, for the trace
            const uint8_t pending = r.playerPendingHit;
            r.playerPendingHit = 0;
            MoveSpriteWithPlatform(r, a5);
            if (r.playerPendingHit != 0)
            {
                r.log.push_back("ContactDamage:" + std::to_string(a5 / SPRITE_SIZE));
            }
            else
            {
                r.playerPendingHit = pending;
            }
            MoveSpriteWithPlatformZ(r, a5);
            r.sb(a5 + off::QueuedAction, uint8_t(r.b(a5 + off::QueuedAction) & ~0x08));
        }
    }

    // OnTick (spritebehaviourjumptable.asm:7-16), but only the step-1 commands run (POLICY)
    inline void OnTick(World& w, int slot)
    {
        lsbm::BRam& m = w.r;
        const uint32_t a5 = static_cast<uint32_t>(slot) * SPRITE_SIZE;
        if (DespawnSpriteInPit(m, a5)) return; // :8 (pops OnTick's return)
        lsbm::UpdateCarriedSpritePos(m, a5);   // :9
        if (w.lua_stopped[static_cast<std::size_t>(slot)])
        {
            return; // a Lua condition stopped it for good (the engine's Tick returns at once)
        }
        // What a loop undoes (POLICY)
        const auto spr = m.spr;
        const uint16_t rng = m.rng;
        const uint8_t pending_before = m.playerPendingHit;
        const uint16_t playback_before = m.controllerPlayback;
        const uint16_t playback_addr_before = m.inputPlaybackAddr;
        const std::size_t log_size = m.log.size();
        // And the state's: the flags, the map's buffers (saved by the tick's first swap) and its log
        const auto flags_before = w.state.flagRam;
        const std::size_t state_log_size = w.state.log.size();
        // And the Lua conditions' declared values
        const reference::Story story_before = w.story;
        w.state.saved.reset();
        w.state.saveBeforeSwap = true;
        std::map<uint64_t, int> visits; // by record and repeat count (as the engine's LOOP_VISITS)
        for (;;)                               // ProcessNextCmd :11-15
        {
            const uint16_t word = m.w(a5 + off::BehavParam);
            if (word == 0) return; // EB_NULL
            const uint8_t cmd = uint8_t(word);
            const uint64_t visit = (uint64_t{lsbm::rl(m, a5 + off::BehaviourLUTPtr)} << 8) |
                                   m.b(a5 + lsbm::boff::RepeatCount);
            if (++visits[visit] > w.loop_visits)
            {
                m.spr = spr;
                m.rng = rng;
                m.playerPendingHit = pending_before;
                m.controllerPlayback = playback_before;
                m.inputPlaybackAddr = playback_addr_before;
                m.log.resize(log_size);
                w.state.flagRam = flags_before;
                w.state.log.resize(state_log_size);
                w.story = story_before;
                if (w.state.saved)
                {
                    w.state.fg = w.state.saved->fg;
                    w.state.bg = w.state.saved->bg;
                    w.state.heightmap->bytes = w.state.saved->heightmap;
                    w.state.saved.reset();
                }
                w.stop[static_cast<std::size_t>(slot)] = Stop::LOOP;
                w.notes.insert("slot " + std::to_string(slot) + ": a same-tick loop");
                return;
            }
            // $2B EB_RunSpecialAI (jmp j_RunEnemyAI_B): the type's B routine, then OnTick (twice
            // OnTick for a type without AI), which returns to OnTick's caller: the tick ends
            if (cmd == 0x2B && w.run_ai)
            {
                if (!w.run_ai(w, slot, true))
                {
                    // (POLICY, CB7's interim) A routine the engine doesn't run: its B routine isn't
                    // run, IF_HURT is cleared, and the tick ends on the record
                    m.sb(a5 + off::InteractFlags, uint8_t(m.b(a5 + off::InteractFlags) & ~0x02));
                    w.notes.insert("slot " + std::to_string(slot) + ": $2B of a routine the engine doesn't run");
                }
                return;
            }
            // $36 EB_WaitForCondition (spritebehaviours.asm:1735-1742) with a Lua condition: met, on 2
            // and the next command at once (bra.w ProcessNextCmdImmediately_2); not met, the tick ends
            // on the record (_wfcRts); a failure stops the sprite for good
            const LuaResult lua = cmd == 0x36 && w.lua ? w.lua(w, slot, uint8_t(word >> 8)) : LuaResult::NONE;
            if (lua == LuaResult::MET)
            {
                lsbm::LoadNextCmd(m, a5, 2);
                continue;
            }
            if (lua == LuaResult::FAULT || lua == LuaResult::UNSUPPORTED)
            {
                w.stop[static_cast<std::size_t>(slot)] = lua == LuaResult::FAULT ? Stop::FAULT : Stop::UNSUPPORTED;
                w.lua_stopped[static_cast<std::size_t>(slot)] = true;
                w.notes.insert("slot " + std::to_string(slot) + ": Lua condition " + std::to_string(word >> 8) +
                               (lua == LuaResult::FAULT ? " failed" : " needs what the engine doesn't keep"));
                break;
            }
            if (lua == LuaResult::NOT_MET)
            {
                break;
            }
            // (M0) $2D EB_Loot (spritebehaviours.asm:1324-1442): the release's own, which ends the
            // tick (its rts)
            if (cmd == 0x2D && w.loot)
            {
                w.loot(w, slot);
                break;
            }
            if (!EngineCommand(cmd))
            {
                w.state.saveBeforeSwap = false;
                w.stop[static_cast<std::size_t>(slot)] = Stop::UNSUPPORTED;
                w.notes.insert("slot " + std::to_string(slot) + ": command " + std::to_string(cmd) + " not run");
                return;
            }
            // A hostile mover's touch queues the player's hit (ApplyContactDamage): logged with the
            // sprite, as QueueContactDamage's are, for the trace
            const uint8_t pending = m.playerPendingHit;
            m.playerPendingHit = 0;
            const bool more = lsbm::Dispatch(m, a5, cmd);
            if (m.playerPendingHit != 0)
            {
                m.log.push_back("ContactDamage:" + std::to_string(slot));
            }
            else
            {
                m.playerPendingHit = pending;
            }
            if (!more) break;
        }
        w.state.saveBeforeSwap = false;
        w.state.saved.reset();
        if (w.state.hung)
        {
            w.notes.insert("slot " + std::to_string(slot) + ": a tile swap the room hasn't (the game hangs)");
            w.state.hung = false;
        }
    }

    // UpdateEntities, playerstats.asm:176-200, with RunEnemyAI's dispatch (enemyaidispatch.asm:7-29)
    inline void UpdateEntities(World& w)
    {
        lsbm::BRam& m = w.r;
        for (Stop& stop : w.stop)
        {
            stop = stop == Stop::LOOP ? Stop::NONE : stop;
        }
        for (int slot = 1; slot <= 15; ++slot) // :177-178 Sprite1, dbf $E
        {
            const uint32_t a5 = static_cast<uint32_t>(slot) * SPRITE_SIZE;
            const uint8_t x = m.b(a5 + off::X);   // :181
            if (x & 0x80) return;                 // :182
            if (m.b(a5 + lsbm::boff::InitInteractFlags) & 0x80) // :184-185 RunEnemyAI
            {
                if (x == 0x7F) // CheckRespawnGhost (CB9: the release's own code, respawn_ai)
                {
                    if (w.respawn_ai)
                    {
                        w.respawn_ai(w, slot);
                    }
                    continue;
                }
                const uint16_t type = m.w(a5 + off::Dialogue) & 0x03FF;
                if (std::find(w.room.enemy_types.begin(), w.room.enemy_types.end(), type) != w.room.enemy_types.end())
                {
                    // Its A routine (the release's own code, run_ai), unless the engine doesn't run
                    // the routine yet (POLICY: it stands)
                    if (w.stop[static_cast<std::size_t>(slot)] != Stop::FAULT && w.run_ai && w.run_ai(w, slot, false))
                    {
                        continue;
                    }
                    w.notes.insert("slot " + std::to_string(slot) + ": type " + std::to_string(type) + " has enemy AI");
                    // (POLICY, CB7's interim) Hurt, the A routines' shared start: OnTick (the
                    // knockback script the hit loaded)
                    if (w.stop[static_cast<std::size_t>(slot)] != Stop::FAULT && (m.b(a5 + off::InteractFlags) & 0x02))
                    {
                        OnTick(w, slot);
                    }
                    continue;
                }
                OnTick(w, slot); // a type not in EnemyTable: j_j_OnTick
                continue;
            }
            if (x == 0x7F) continue; // :186-187
            OnTick(w, slot);         // :188
        }
    }

    struct FrameOut
    {
        FloorTransitionResult floor;
        std::vector<std::string> log; // the model's sounds and hits, in order
        bool riding = false;          // at :24
        std::string flags;            // g_Flags' changes (trace::FlagChanges)
        std::vector<int> tile_swaps;  // the triggers of the frame's tile swaps, in order
        int vblanks = 0;              // the VBlanks the frame waited for besides its own (Ram::vblanks)
        // The hit :42 took (g_PlayerPendingHit, Player_AttackStrength as it found them) and its damage;
        // the slot is the trace's, from the log (hit_attacker)
        std::optional<std::pair<int, int>> taken; // code, strength
        int damage = 0;
    };

    // g_PlayerStatus' ailments (status.inc: STATUS_POISON to STATUS_NOHEAL), the trace's status
    constexpr uint8_t STATUS_AILMENTS = 0x1F;

    // One frame of step 1 (GameLoop, gameloop.asm:23-49; the action button :31, HandleAttack :33 and
    // ProcessDeadEnemies :34 only through World's hooks: the release's own code, ModelCombat.h)
    inline FrameOut Frame(World& w, uint8_t pad)
    {
        lsbm::BRam& r = w.r;
        FrameOut out;
        r.log.clear();
        w.state.log.clear();
        const auto flags_before = w.state.flagRam;
        out.riding = !(r.w(off::SpriteUnderneath) & 0x8000);
        // The last frame's :58 RestorePalette0 (after its Sleep: the flash shown for that frame),
        // and the VBlank it waits for after a flash (FlushDMACopyQueue), before this frame's code:
        // g_RNG and the frame count moved on
        const int restore_vblanks = lsdm::RestorePalette0(w.damage);
        r.rng = static_cast<uint16_t>(r.rng + restore_vblanks);
        r.vblankCounterLow = static_cast<uint8_t>(r.vblankCounterLow + restore_vblanks);
        // The player's health as the story has it (the goddess statue's heal reads and writes it)
        r.sw(off::CurrentHealth, static_cast<uint16_t>(w.story.health));
        r.sw(off::MaxHealth, static_cast<uint16_t>(w.story.max_health));
        // :24 (the damage and ice floors' handlers, else the rest of the dispatch)
        out.floor = lsdm::HandleDamageFloor(r, w.damage) || lsdm::HandleIce(r, w.damage) ? FloorTransitionResult{} : ProcessFloorType(r);
        w.story.health = r.w(off::CurrentHealth);
        // The VBlanks it waited for (the goddess statue's), each moving g_RNG and the frame count on
        // before the rest of the frame
        out.vblanks = restore_vblanks + r.vblanks;
        r.rng = static_cast<uint16_t>(r.rng + r.vblanks);
        r.vblankCounterLow = static_cast<uint8_t>(r.vblankCounterLow + r.vblanks);
        r.vblanks = 0;
        if (out.floor.kind == FloorTransition::None)
        {
            r.sw(off::QueuedAction, uint16_t(r.playerAction() & 0x1000)); // :25
            if (w.read_slots)
            {
                r.d6 = static_cast<uint16_t>(SPRITE_SIZE * (1 + std::min<std::size_t>(*w.read_slots, 15)));
            }
            ProcessControlScript(r, pad);                                 // :26
            r.rng = static_cast<uint16_t>(r.rng + r.rngAdded);            // (its reads' entropy)
            r.rngAdded = 0;
            ProcessJumpAndFall(r);                                        // :30
            if (w.action_button)
            {
                w.action_button(w);                                       // :31 ProcessActionButton
            }
            HandleDirectionalInput(r, w.config);                          // :32
            if (w.handle_attack)
            {
                w.handle_attack(w);                                       // :33 HandleAttack
            }
            else
            {
                for (uint32_t a = kSprite1; a < kEndOfSpriteTable; a += SPRITE_SIZE) // :33 (its clear)
                {
                    r.sw(a + off::QueuedAction, uint16_t(r.w(a + off::QueuedAction) & 0x4000));
                }
            }
            if (w.process_dead_enemies)
            {
                w.process_dead_enemies(w);                                // :34 ProcessDeadEnemies
            }
            FindSpritesUnderneath(r);     // :35
            ResetSpriteActions(r);        // :36
            if (w.behaviours)
            {
                // (CB9) The player's health as the story has it: the drainers' RemoveHealth
                r.sw(off::CurrentHealth, static_cast<uint16_t>(w.story.health));
                UpdateEntities(w);        // :37
                w.story.health = r.w(off::CurrentHealth);
            }
            ValidateSpritesUnderneath(r); // :38
            MoveWithPlatformZ(r);         // :39
            {
                const auto before = r.spr;
                const uint16_t speed = r.playerSpeed;
                MoveWithPlatform(r, w.config); // :40
                // Without behaviours nothing walks, so nothing carries the player (design §5.6)
                if (!w.behaviours && (before != r.spr || speed != r.playerSpeed))
                {
                    r.anomaly = true;
                    std::fprintf(stderr, "MoveWithPlatform changed RAM without behaviours\n");
                }
            }
            MoveSpritesWithPlatforms(r);                                        // :41
            r.sw(off::CurrentHealth, static_cast<uint16_t>(w.story.health));
            {
                const int code = r.playerPendingHit, strength = r.w(off::AttackStrength);
                const lsdm::DamageOut damage = lsdm::ProcessPlayerDamage(r, w.damage); // :42
                if (damage.hit || damage.died)
                {
                    out.taken = std::pair{code, strength};
                    out.damage = damage.damage;
                }
            }
            w.story.health = r.w(off::CurrentHealth);
            r.sw(kPlayer + off::PrevAction, r.w(kPlayer + off::QueuedAction)); // :43 (playeranim.asm:17-19)
            UpdateFrames(r);                                                    // :44
            {
                const auto flag = [&w](uint16_t id) {
                    return id / 8u < w.state.flagRam.size() && ((w.state.flagRam[id / 8u] >> (id & 7)) & 1) != 0;
                };
                if (lsdm::LoadPlayerSpecialAnimation(r, flag) == lsdm::Faint::END) // :45
                {
                    // The collapse's end (the duel's actions, the rescue, the revive, game over) is
                    // the engine's alone (model: false)
                    r.anomaly = true;
                    std::fprintf(stderr, "LoadPlayerSpecialAnimation's end: not modelled\n");
                }
            }
            {
                // :46: the player's entry built (ProjectSpriteToScreen lists them unless IF_NO_DRAW,
                // or with RF_LAYOUT_DIRTY; LoadSpriteFrames passes SF_HIDDEN over), its status icon
                const bool built = (!(r.b(off::InteractFlags) & (1 << lsdm::IF_NO_DRAW)) || (r.b(off::RenderFlags) & 0x80)) &&
                                   !btstb(r.b(off::StateFlags), SF_HIDDEN);
                LoadSpritesClearDirty(r);                                       // :46
                if (built)
                {
                    lsdm::LoadStatusGfx(r, w.damage);
                }
                const bool drawn = built && !(r.b(off::InteractFlags) & (1 << lsdm::IF_NO_DRAW));
                w.damage.iconShown = drawn && (r.playerStatus & 0x0F) && w.damage.a280 ? w.damage.a280 - 1 : -1;
            }
            r.sw(off::CurrentHealth, static_cast<uint16_t>(w.story.health));
            lsdm::UpdatePlayerStatusEffects(r, w.damage);                       // :48
            w.story.health = r.w(off::CurrentHealth);
        }
        out.log = r.log;
        for (const std::string& entry : out.log)
        {
            if (entry.rfind("ContactDamage:", 0) == 0)
            {
                w.hit_attacker = std::stoi(entry.substr(14));
            }
            else if (entry == "FloorDamage")
            {
                w.hit_attacker = -1;
            }
        }
        std::vector<uint16_t> set, cleared;
        for (std::size_t i = 0; i < w.state.flagRam.size(); ++i)
        {
            for (int bit = 0; bit < 8; ++bit)
            {
                const bool was = (flags_before[i] >> bit) & 1, is = (w.state.flagRam[i] >> bit) & 1;
                if (was != is)
                {
                    (is ? set : cleared).push_back(static_cast<uint16_t>(i * 8 + bit));
                }
            }
        }
        out.flags = trace::FlagChanges(set, cleared);
        for (const std::string& entry : w.state.log)
        {
            if (entry.rfind("TileSwap:", 0) == 0)
            {
                out.tile_swaps.push_back(std::stoi(entry.substr(9)));
            }
        }
        // Every frame, not only on a reported swap (as the engine side does)
        HashMap(w);
        ++r.rng; // VBlank (interrupts.asm): every frame, a room change's too
        return out;
    }

    inline trace::Frame Capture(const World& w, const FrameOut& out, int frame)
    {
        const lsbm::BRam& r = w.r;
        trace::Frame t;
        t.frame = frame;
        t.rng = r.rng;
        const auto underneath = [](uint16_t word) { return (word & 0x8000) ? -1 : word / int(SPRITE_SIZE); };
        t.player = {r.w(off::CentreX), r.w(off::CentreY), r.w(off::Z), r.w(off::HitBoxZEnd),
                    r.b(off::RotationAndSize) & DIR_MASK, r.playerAction(), r.b(off::FallRate), r.b(off::JumpRate),
                    r.playerSpeed, btstb(r.playerStatus, STATUS_COLLIDED), underneath(r.w(off::SpriteUnderneath)),
                    r.b(off::FloorHeight), r.w(off::GroundHeight)};
        for (int slot = 1; slot < w.count && slot <= 15; ++slot)
        {
            const uint32_t a = uint32_t(slot) * SPRITE_SIZE;
            trace::Slot s;
            s.z = r.w(a + off::Z);
            s.z_end = r.w(a + off::HitBoxZEnd);
            s.fall_rate = r.b(a + off::FallRate);
            s.action = r.w(a + off::QueuedAction);
            s.underneath = underneath(r.w(a + off::SpriteUnderneath));
            s.facing = r.b(a + off::RotationAndSize) & DIR_MASK;
            s.pose = {r.w(a + off::AnimationIndex) / 4, r.b(a + off::AnimationFrame + 1) / 4, (r.b(a + off::TileSource) >> 3) & 1};
            s.cx = r.w(a + off::CentreX);
            s.cy = r.w(a + off::CentreY);
            s.speed = r.b(a + off::Speed);
            s.no_rotate = r.b(a + off::InteractFlags) & 0x01;
            s.phase = r.b(a + off::AnimPhase);
            s.x = r.b(a + off::X);
            s.y = r.b(a + off::Y);
            s.jump_rate = r.b(a + off::JumpRate);
            s.state_flags = r.b(a + off::StateFlags);
            s.interact = r.b(a + off::InteractFlags);
            const auto [script, offset] = LocateScript(r, lsbm::rl(r, a + off::BehaviourLUTPtr));
            const Stop stop = w.stop[static_cast<std::size_t>(slot)];
            s.bhv = trace::Behaviour{script, offset, r.b(a + off::BehavCmd), r.b(a + off::BehavParam),
                                     stop == Stop::UNSUPPORTED ? "unsupported"
                                     : stop == Stop::LOOP      ? "loop"
                                     : stop == Stop::FAULT     ? "fault"
                                                               : ""};
            s.health = r.w(a + lsbm::boff::CurrentHealth);
            s.combat = r.b(a + off::CombatFlags);
            s.ai_state = r.b(a + off::AIState);
            s.ai_counter = r.b(a + off::AICounter);
            s.end = (r.b(a + off::X) & 0x80) ? 1 : 0;
            t.slots.push_back(s);
        }
        for (const std::string& entry : out.log)
        {
            if (entry.rfind("VFX:", 0) == 0)
            {
                t.effects.push_back(std::stoi(entry.substr(4)));
            }
            else if (entry == "SND_Jump")
            {
                t.sounds.push_back("jump");
            }
            else if (entry == "SND_LadderClimb")
            {
                t.sounds.push_back("land");
            }
            else if (entry == "SND_JumpLand")
            {
                t.sounds.push_back("climb");
            }
            else if (entry.rfind("Sound:", 0) == 0) // A script's PlaySound, by its id
            {
                char id[8];
                std::snprintf(id, sizeof(id), "$%02X", std::stoi(entry.substr(6)) & 0xFF);
                t.sounds.push_back(id);
            }
        }
        if (r.playerPendingHit)
        {
            t.pending_hit = trace::Hit{r.w(off::AttackStrength), w.hit_attacker, r.playerPendingHit};
        }
        if (out.taken)
        {
            t.hit_taken = trace::Hit{out.taken->second, w.hit_attacker, out.taken->first};
            t.hit_damage = out.damage;
        }
        t.health = static_cast<int>(w.story.health);
        t.hurt_timer = r.playerHurtTimer;
        t.special_animation = r.playerAnimation;
        t.status = r.playerStatus & STATUS_AILMENTS;
        t.player_flags = r.b(off::InteractFlags) & 0x43;
        t.hit_effect = r.b(off::RenderFlags) & 7; // (CB10)
        t.flags = out.flags;
        // g_Controller1State, and the controller playback (g_InputPlaybackAddr as the table's index)
        t.controls = r.controller1;
        t.playback = std::pair<int, int>{r.controllerPlayback, r.inputPlaybackAddr};
        t.tile_swaps = out.tile_swaps;
        t.heightmap_hash = w.heightmap_hash;
        t.map_hash = w.map_hash;
        if (out.floor.kind != FloorTransition::None)
        {
            const char* kind = out.floor.kind == FloorTransition::PitFall    ? "PIT"
                               : out.floor.kind == FloorTransition::Elevator ? "ELEVATOR"
                               : out.floor.kind == FloorTransition::Climb    ? "CLIMB"
                               : out.floor.kind == FloorTransition::Stairs   ? "STAIRS"
                               : out.floor.kind == FloorTransition::WarpPad  ? "WARP_PAD"
                                                                             : "DOOR";
            t.floor_event = trace::FloorEvent{kind, out.riding, out.floor.fallSound, out.floor.room,
                                              out.floor.original ? std::optional<int>(*out.floor.original) : std::nullopt};
        }
        return t;
    }
}

#endif // _TESTS_SCENARIO_MODEL_DRIVER_H_
