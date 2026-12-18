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
//   P address                             where the release's SpriteBehaviourOffsets is (its ROM)
//   B hex...                              SpriteBehaviourOffsets ++ SpriteBehaviourTable, in order
//   E type...                             EnemyTable's sprite ids, in order
//   T hex...                              EnemyStats' 6-byte records, without the $FF that ends them
// (AnimationIndex and AnimationFrame in the game's units: 4 a step; BehavCmd and BehavParam as
// LoadSpriteBehaviour and the phase stagger leave them)

#include "Trace.h"
#include "behav_model.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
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
            int v[26] = {};
        };
        std::vector<Row> rows;
        uint32_t behaviour_address = 0;
        std::vector<uint8_t> behaviours; // SpriteBehaviourOffsets ++ SpriteBehaviourTable
        std::vector<uint16_t> enemy_types;
        std::vector<uint8_t> enemy_stats; // EnemyStats' 6-byte records (T), for MakeHostile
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
            else if (kind == 'E')
            {
                int type = 0;
                while (in >> type)
                {
                    snapshot.enemy_types.push_back(static_cast<uint16_t>(type));
                }
            }
            else if (kind == 'T')
            {
                std::string hex;
                in >> hex;
                for (std::size_t i = 0; i + 1 < hex.size(); i += 2)
                {
                    snapshot.enemy_stats.push_back(static_cast<uint8_t>(std::stoi(hex.substr(i, 2), nullptr, 16)));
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
    };

    // Why an entity's script no longer runs, or didn't finish its tick (POLICY: see the top)
    enum class Stop : uint8_t
    {
        NONE,
        UNSUPPORTED, // reached a command the engine doesn't run yet: for good
        LOOP,        // this frame's tick went round a loop, undone (cleared as each UpdateEntities starts)
    };

    // The model's world: not copyable (the RAM reads the heightmap through a reference)
    struct World
    {
        lsbm::BRam r;
        Config config;
        Snapshot room;
        int count = 0; // the player and the room's sprites
        // :37 UpdateEntities runs (the scenario's behaviours: run), else it's skipped (frozen)
        bool behaviours = true;
        // POLICY: the most times a tick runs any one record (with the same RepeatCount) before it is
        // taken as a loop the game would never leave, and undone: the sprite table, g_RNG,
        // g_PlayerPendingHit and the log as they were before the tick's first command (the engine's
        // LOOP_VISITS, EntityBehaviours.cpp)
        int loop_visits = 4;
        std::array<Stop, 16> stop{}; // by slot
        std::set<std::string> notes; // what the model met that the engine logs once
        World() = default;
        World(const World&) = delete;
        World& operator=(const World&) = delete;
    };

    // The commands the engine runs (POLICY): the first behaviour step's (design §1.5, challenge's
    // scope): Pause, MoveTimed, the turns and set-dirs, MoveRelative, GoToInstruction,
    // MoveUntilCollision, the random turns, the immediate turns, Freeze and SetSpeed*, the 180s,
    // Enable/DisableRotation, MoveRandomTime, MoveNoClip, UpdateSpriteFacing; and the vertical ones:
    // Jump, MoveUp/DownRelative, Enable/DisableGravity, MoveUp/DownTimed, MoveUp/DownAbsolute,
    // MoveUp/DownUntilCollision, MoveToXYPosImmediate, MoveToZPosImmediate, ResetToInitParams,
    // MoveUpToInitPos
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
               cmd == 0x53 || cmd == 0x54 || (cmd >= 0x5B && cmd <= 0x62);
    }

    // Where BehaviourLUTPtr is, as the trace gives it: the script whose bytes hold it (-1 past them all)
    // and the byte offset in it
    inline std::pair<int, int> LocateScript(const lsbm::BRam& r, uint32_t ptr)
    {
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

    inline void PutSlot(Ram& r, int slot, const Snapshot::Row& row)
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
        // _saveInitState (:524-537), before CheckFlags hides any: the spawn as the snapshot has it
        // (CurrentHealth, so MaxHealth, isn't in the snapshot: 0)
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
    // :162, :189), before _saveInitState captures it (InitX), and before CheckFlags.
    inline void Make(World& w, const Config& config, const PlayerStart& p, const std::vector<int>& hidden = {},
                     uint16_t seed = 0, const std::vector<int>& parked_x = {})
    {
        w.config = config;
        lsbm::BRam& r = w.r;
        r = lsbm::BRam{};
        r.rom.bytes = w.room.behaviours;
        r.enemyStats = w.room.enemy_stats;
        r.config = config;
        r.rng = seed;
        w.stop.fill(Stop::NONE);
        w.notes.clear();
        r.ClearSpriteTable();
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
        r.roomFallDest = w.room.fall ? 1 : 0xFFFF;
        r.roomClimbDest = w.room.climb ? 1 : 0xFFFF;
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
        r.sb(off::Height, 0x1F);
        r.sw(off::Z, uint16_t(p.z));
        r.sw(off::SpriteUnderneath, 0xFFFF);
        r.sb(off::MovedDirFlags, 0x0F);
        r.sb(off::AnimCtrl, 0x01);
        r.heightmap = [&heightmap = w.room.heightmap](uint16_t rel) { return heightmap(rel); };
        for (const int slot : hidden)
        {
            if (slot >= 1 && slot < w.count)
            {
                HideSprite(r, static_cast<uint32_t>(slot) * SPRITE_SIZE);
            }
        }
        InitSpritePositions(r, config);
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
        if ((r.b(a + off::AnimCtrl) & 0x7F) == 0)
        {
            r.sb(a + off::AnimCtrl, uint8_t(r.b(a + off::AnimCtrl) & 0x7F));
            return;
        }
        const uint8_t d3 = r.b(a + ANIM_FLAGS);
        if ((d3 & 0x20) && (d0 & 0x2000)) { r.anomaly = true; return; } // damage: not without behaviours
        const auto changed = [&]() -> bool { // CheckAnimActionChanged :402-415
            if (d0 == d2) return false;
            r.sb(a + off::AnimCtrl, uint8_t(r.b(a + off::AnimCtrl) | 0x80));
            return true;
        };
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
        if ((d0 & 0xFF) == 0xFF) { r.anomaly = true; return; }           // pick-up pose: not in step 1
        if (d0 == 0) return idle();
        if (r.b(a + off::InteractFlags) & 0x01) return; // :61-62
        if (d0 & 0x0700) { r.anomaly = true; return; }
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
        // What a loop undoes (POLICY)
        const auto spr = m.spr;
        const uint16_t rng = m.rng;
        const uint8_t pending_before = m.playerPendingHit;
        const std::size_t log_size = m.log.size();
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
                m.log.resize(log_size);
                w.stop[static_cast<std::size_t>(slot)] = Stop::LOOP;
                w.notes.insert("slot " + std::to_string(slot) + ": a same-tick loop");
                return;
            }
            if (!EngineCommand(cmd))
            {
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
            if (!more) return;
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
                if (x == 0x7F) continue; // CheckRespawnGhost: AI (POLICY: not run)
                const uint16_t type = m.w(a5 + off::Dialogue) & 0x03FF;
                if (std::find(w.room.enemy_types.begin(), w.room.enemy_types.end(), type) != w.room.enemy_types.end())
                {
                    w.notes.insert("slot " + std::to_string(slot) + ": type " + std::to_string(type) + " has enemy AI");
                    continue; // its AI pair (POLICY: not run, it stands)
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
    };

    // One frame of step 1 (GameLoop, gameloop.asm:23-49, without the action button :31)
    inline FrameOut Frame(World& w, uint8_t pad)
    {
        lsbm::BRam& r = w.r;
        FrameOut out;
        r.playerPendingHit = 0; // the engine's per-frame rule (design minor 8)
        r.sw(off::AttackStrength, 0);
        r.log.clear();
        out.riding = !(r.w(off::SpriteUnderneath) & 0x8000);
        out.floor = ProcessFloorTypeRiding(r); // :24
        if (out.floor.kind == FloorTransition::None)
        {
            r.sw(off::QueuedAction, uint16_t(r.playerAction() & 0x1000)); // :25
            r.controller1 = pad;                                          // :26
            ProcessJumpAndFall(r);                                        // :30
            HandleDirectionalInput(r, w.config);                          // :32
            for (uint32_t a = kSprite1; a < kEndOfSpriteTable; a += SPRITE_SIZE) // :33 HandleAttack
            {
                r.sw(a + off::QueuedAction, uint16_t(r.w(a + off::QueuedAction) & 0x4000));
            }
            FindSpritesUnderneath(r);     // :35
            ResetSpriteActions(r);        // :36
            if (w.behaviours)
            {
                UpdateEntities(w);        // :37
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
            r.sw(kPlayer + off::PrevAction, r.w(kPlayer + off::QueuedAction)); // :43 (playeranim.asm:17-19)
            UpdateFrames(r);                                                    // :44
            LoadSpritesClearDirty(r);                                           // :46
        }
        out.log = r.log;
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
                    r.playerSpeed, btstb(r.playerStatus, STATUS_COLLIDED), underneath(r.w(off::SpriteUnderneath))};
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
                                     stop == Stop::UNSUPPORTED ? "unsupported" : stop == Stop::LOOP ? "loop" : ""};
            t.slots.push_back(s);
        }
        int attacker = -1;
        for (const std::string& entry : out.log)
        {
            if (entry.rfind("ContactDamage:", 0) == 0)
            {
                attacker = std::stoi(entry.substr(14));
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
            t.pending_hit = trace::Hit{r.w(off::AttackStrength), attacker, r.playerPendingHit};
        }
        if (out.floor.kind != FloorTransition::None)
        {
            const char* kind = out.floor.kind == FloorTransition::PitFall    ? "PIT"
                               : out.floor.kind == FloorTransition::Elevator ? "ELEVATOR"
                                                                             : "CLIMB";
            t.floor_event = trace::FloorEvent{kind, out.riding, out.floor.fallSound};
        }
        return t;
    }
}

#endif // _TESTS_SCENARIO_MODEL_DRIVER_H_
