#ifndef _TESTS_SCENARIO_MODEL_DRIVER_H_
#define _TESTS_SCENARIO_MODEL_DRIVER_H_

// The reference model's side of a scenario: a room's sprites and heightmap as InitSprites and
// InitPlayerForRoom leave them (from a snapshot, snapshot.py), then step 1's frames in gameloop.asm's
// order (:24-:46), traced in the schema of Trace.h. Adapted from the reconcile's driver
// (hit2/reconcile/recon.h): the frame order, UpdateSpriteFrame's subset without behaviours
// (spriteanimation.asm:32-133, :172-195, :339-415) and MoveSpritesWithPlatforms' z half
// (spritebehaviours.asm:2338-2361, :2407-2422) are transliterated here, the rest is the model's.
//
// Snapshot format (text, one record a line):
//   R min_height max_height has_fall_destination has_climb_destination   (heights as z: level * 16)
//   H x y byte0 byte1                     a heightmap cell, map space, its two bytes
//   S slot X Y SubX SubY RotationAndSize Height Z StateFlags Speed SpriteGraphic InteractFlags
//     FallRate BehavCmd BehavParam AttackStrength ItemDropProbability GoldOrChestContents Dialogue
//     CombatFlags SpriteType AnimFlags AnimationIndex AnimationFrame HFlip
// (AnimationIndex and AnimationFrame in the game's units: 4 a step)

#include "Trace.h"
#include "game_model.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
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
            int v[25] = {};
        };
        std::vector<Row> rows;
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
                snapshot.rows.push_back(row);
            }
        }
        if (!room)
        {
            error = path + " has no R record";
            return false;
        }
        return true;
    }

    struct PlayerStart
    {
        int cx = 0, cy = 0, z = 0;
        uint8_t facing = DIR_NE;
    };

    // The model's world: not copyable (the RAM reads the heightmap through a reference)
    struct World
    {
        Ram r;
        Config config;
        Snapshot room;
        int count = 0; // the player and the room's sprites
        World() = default;
        World(const World&) = delete;
        World& operator=(const World&) = delete;
    };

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
    }

    // The RAM as InitSprites and InitPlayerForRoom leave it, the snapshot's sprites as they are (the
    // caller edits the snapshot first to override or add sprites). No ghost validation (design M4).
    inline void Make(World& w, const Config& config, const PlayerStart& p)
    {
        w.config = config;
        Ram& r = w.r;
        r = Ram{};
        r.ClearSpriteTable();
        int last = 0;
        for (const Snapshot::Row& row : w.room.rows)
        {
            PutSlot(r, row.v[0], row);
            last = std::max(last, row.v[0]);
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
        // after any step (design §7.1)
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
        const uint8_t facing = r.b(a + off::RotationAndSize) & DIR_MASK;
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
        if (d0 & 0x000F) { r.anomaly = true; return; } // walking: not without behaviours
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
    // MoveSpritesWithPlatforms, z half, with the RIDING bit set and cleared round each sprite
    inline void MoveSpritesWithPlatformsZ(Ram& r)
    {
        uint32_t a5 = kSprite1;
        for (int d7 = 0xE; d7 >= 0; --d7, a5 += SPRITE_SIZE)
        {
            const uint8_t x = r.b(a5);
            if (x & 0x80) return;
            if (x == 0x7F) continue;
            r.sb(a5 + off::QueuedAction, uint8_t(r.b(a5 + off::QueuedAction) | 0x08));
            const uint16_t su = r.w(a5 + off::SpriteUnderneath);
            if (!(su & 0x8000) && !btstb(r.b(a5 + off::StateFlags), SF_CARRIED) &&
                btstb(r.b(su + off::Action1), ACTB_JUMP))
            {
                const uint16_t d = uint16_t(r.w(su + off::HitBoxZEnd) - r.w(a5 + off::Z) + 1);
                if (d != 0)
                {
                    r.sw(a5 + off::Z, uint16_t(r.w(a5 + off::Z) + d));
                    r.sw(a5 + off::HitBoxZEnd, uint16_t(r.w(a5 + off::HitBoxZEnd) + d));
                }
            }
            r.sb(a5 + off::QueuedAction, uint8_t(r.b(a5 + off::QueuedAction) & ~0x08));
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
        Ram& r = w.r;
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
            ValidateSpritesUnderneath(r); // :38
            MoveWithPlatformZ(r);         // :39
            {
                const auto before = r.spr;
                const uint16_t speed = r.playerSpeed;
                MoveWithPlatform(r, w.config); // :40, a no-op without behaviours (design §5.6)
                if (before != r.spr || speed != r.playerSpeed)
                {
                    r.anomaly = true;
                    std::fprintf(stderr, "MoveWithPlatform changed RAM\n");
                }
            }
            MoveSpritesWithPlatformsZ(r);                                       // :41
            r.sw(kPlayer + off::PrevAction, r.w(kPlayer + off::QueuedAction)); // :43 (playeranim.asm:17-19)
            UpdateFrames(r);                                                    // :44
            LoadSpritesClearDirty(r);                                           // :46
        }
        out.log = r.log;
        return out;
    }

    inline trace::Frame Capture(const World& w, const FrameOut& out, int frame)
    {
        const Ram& r = w.r;
        trace::Frame t;
        t.frame = frame;
        const auto underneath = [](uint16_t word) { return (word & 0x8000) ? -1 : word / int(SPRITE_SIZE); };
        t.player = {r.w(off::CentreX), r.w(off::CentreY), r.w(off::Z), r.w(off::HitBoxZEnd),
                    r.b(off::RotationAndSize) & DIR_MASK, r.playerAction(), r.b(off::FallRate), r.b(off::JumpRate),
                    r.playerSpeed, btstb(r.playerStatus, STATUS_COLLIDED), underneath(r.w(off::SpriteUnderneath))};
        for (int slot = 1; slot < w.count && slot <= 15; ++slot)
        {
            const uint32_t a = uint32_t(slot) * SPRITE_SIZE;
            t.slots.push_back({r.w(a + off::Z), r.w(a + off::HitBoxZEnd), r.b(a + off::FallRate), r.w(a + off::QueuedAction),
                               underneath(r.w(a + off::SpriteUnderneath)), r.b(a + off::RotationAndSize) & DIR_MASK,
                               {r.w(a + off::AnimationIndex) / 4, r.b(a + off::AnimationFrame + 1) / 4,
                                (r.b(a + off::TileSource) >> 3) & 1}});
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
        }
        if (r.playerPendingHit)
        {
            t.pending_hit = trace::Hit{r.w(off::AttackStrength), attacker};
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
