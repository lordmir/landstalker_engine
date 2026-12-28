// Routine fuzz (design §9.6): every function of src/SpriteCollision against the reference model
// (tests/reference/game_model.h) on random lists of the player and up to 15 sprites, for each
// release's rules, and whole frames of the sprites' steps (gameloop.asm :33-:41).

#include "Check.h"
#include "CollisionTests.h"
#include "ModelBridge.h"
#include "RandomWorld.h"

#include <cstdio>
#include <map>
#include <string>

namespace
{
    using bridge::Address;
    using bridge::Index;
    using bridge::World;
    namespace off = lsgm::off;

    // Counts of cases run and of the ones where something happened (a hit, a fall...)
    struct Tally
    {
        long cases = 0;
        long eventful = 0;
        long mismatches = 0;
    };
    std::map<std::string, Tally> tallies;

    void Record(const std::string& routine, bool eventful, const std::string& mismatch, uint64_t seed)
    {
        Tally& tally = tallies[routine];
        ++tally.cases;
        tally.eventful += eventful ? 1 : 0;
        if (!mismatch.empty())
        {
            ++tally.mismatches;
            CHECK_MSG(false, routine + " (seed " + std::to_string(seed) + "): " + mismatch);
        }
        else
        {
            CHECK(true);
        }
    }

    std::string Differ(const char* what, long engine, long model)
    {
        if (engine == model)
        {
            return {};
        }
        return std::string(what) + ": engine " + std::to_string(engine) + ", model " + std::to_string(model);
    }

    int ModelCollider(const lsgm::CollResult& result)
    {
        return result.carry ? Index(result.a0) : -1;
    }

    // The harness's transliteration of the parts of the frame the model leaves to its driver
    // (hit2/reconcile/recon.h): HandleAttack's clear (combat.asm:6-24, 15 fixed slots), and
    // MoveSpritesWithPlatforms' z half with its RIDING bset/bclr (spritebehaviours.asm:2338-2361,
    // :2407-2422)
    void ModelClearSpriteActions(lsgm::Ram& r)
    {
        for (int slot = 1; slot <= 15; ++slot)
        {
            const uint32_t a = Address(slot) + off::QueuedAction;
            r.sw(a, static_cast<uint16_t>(r.w(a) & 0x4000));
        }
    }

    void ModelMoveSpritesWithPlatformsZ(lsgm::Ram& r)
    {
        uint32_t a5 = lsgm::kSprite1;
        for (int d7 = 0xE; d7 >= 0; --d7, a5 += lsgm::SPRITE_SIZE)
        {
            const uint8_t x = r.b(a5);
            if (x & 0x80)
            {
                return;
            }
            if (x == 0x7F)
            {
                continue;
            }
            r.sb(a5 + off::QueuedAction, static_cast<uint8_t>(r.b(a5 + off::QueuedAction) | 0x08));
            const uint16_t su = r.w(a5 + off::SpriteUnderneath);
            if (!(su & 0x8000) && !lsgm::btstb(r.b(a5 + off::StateFlags), lsgm::SF_CARRIED))
            {
                const uint32_t a0 = su;
                if (lsgm::btstb(r.b(a0 + off::Action1), lsgm::ACTB_JUMP))
                {
                    const auto d7z = static_cast<uint16_t>(r.w(a0 + off::HitBoxZEnd) - r.w(a5 + off::Z) + 1);
                    if (d7z != 0)
                    {
                        r.sw(a5 + off::Z, static_cast<uint16_t>(r.w(a5 + off::Z) + d7z));
                        r.sw(a5 + off::HitBoxZEnd, static_cast<uint16_t>(r.w(a5 + off::HitBoxZEnd) + d7z));
                    }
                }
            }
            r.sb(a5 + off::QueuedAction, static_cast<uint8_t>(r.b(a5 + off::QueuedAction) & ~0x08));
        }
    }

    // One case: a random world, every routine on it
    void RunCase(uint64_t seed, const bridge::Release& release)
    {
        fuzz::Gen gen(seed);
        const CollisionRules& rules = release.rules;
        const lsgm::Config& config = release.config;
        const int count = gen.Int(1, bridge::MODEL_SLOTS);
        const World world = fuzz::RandomWorld(gen, count, rules);
        const HeightmapCells cells = world.Cells();
        const int self = gen.Int(0, count - 1);

        // Fresh copies of the world on both sides
        SpriteList list;
        PendingHit hit;
        lsgm::Ram r;
        const auto reset = [&]
        {
            list = world.list;
            hit = world.hit;
            r = lsgm::Ram{};
            bridge::ToModel(world, r);
        };

        // CalcSpriteHitbox, for each unparked body, from its centre
        {
            reset();
            std::string mismatch;
            for (int i = 0; i < count && mismatch.empty(); ++i)
            {
                SpriteBody body = list[static_cast<std::size_t>(i)];
                // (Not the list's end either: its X:Y is $FFFF, and nothing places it)
                if (body.parked != SpriteBody::Parked::NO || body.list_end)
                {
                    continue;
                }
                CalcSpriteHitbox(body, body.centre_x >> 4, body.centre_y >> 4, body.centre_x & 15, body.centre_y & 15,
                                 cells, rules);
                const uint32_t a = Address(i);
                lsgm::CalcSpriteHitbox(r, a);
                mismatch = Differ("x_start", body.box.x_start, r.w(a + off::HitBoxXStart)) +
                           Differ("x_end", body.box.x_end, r.w(a + off::HitBoxXEnd)) +
                           Differ("y_start", body.box.y_start, r.w(a + off::HitBoxYStart)) +
                           Differ("y_end", body.box.y_end, r.w(a + off::HitBoxYEnd)) +
                           Differ("z_end", body.box.z_end, r.w(a + off::HitBoxZEnd)) +
                           Differ("centre_x", body.centre_x, r.w(a + off::CentreX)) +
                           Differ("centre_y", body.centre_y, r.w(a + off::CentreY)) +
                           Differ("ground", body.ground, r.w(a + off::GroundHeight));
            }
            Record("CalcSpriteHitbox", true, mismatch, seed);
        }

        // CollisionDetect and CheckForCollision, for a random mover with its own box
        {
            reset();
            const int engine = CollisionDetect(list, self, list[static_cast<std::size_t>(self)].box);
            const int model = ModelCollider(lsgm::CollisionDetect(r, static_cast<uint16_t>(Address(self))));
            Record("CollisionDetect", engine >= 0, Differ("collider", engine, model), seed);
        }
        {
            reset();
            const int engine = CheckForCollision(list, self, list[static_cast<std::size_t>(self)].box);
            const int model = ModelCollider(lsgm::CheckForCollision(r, static_cast<uint16_t>(Address(self))));
            Record("CheckForCollision", engine >= 0, Differ("collider", engine, model), seed);
        }
        {
            reset();
            const int engine = CollisionDetectNonHostile(list, list[0].box, rules);
            const int model = ModelCollider(lsgm::CollisionDetectNonHostile(r, config));
            Record(std::string("CollisionDetectNonHostile ") + release.name, engine >= 0, Differ("collider", engine, model),
                   seed);
        }

        // The player's step: their box moved 1 or 2 along an axis, hurt or not, already overlapping or not
        {
            World stepped_world = world;
            SpriteBox& probe = stepped_world.list[0].box;
            const int step = gen.Int(1, 2) * (gen.Chance(50) ? 1 : -1);
            const bool along_x = gen.Chance(50);
            const auto move = [step](uint16_t& value) { value = static_cast<uint16_t>(value + step); };
            if (along_x)
            {
                move(probe.x_start);
                move(probe.x_end);
            }
            else
            {
                move(probe.y_start);
                move(probe.y_end);
            }
            const bool hurt = gen.Chance(20);
            const bool collided = gen.Chance(40);
            list = stepped_world.list;
            hit = stepped_world.hit;
            r = lsgm::Ram{};
            bridge::ToModel(stepped_world, r);
            r.playerHurtTimer = hurt ? 1 : 0;
            r.playerStatus = static_cast<uint8_t>(collided ? (1 << lsgm::STATUS_COLLIDED) : 0);
            const int engine = CheckPlayerStep(list, list[0].box, hurt, collided, rules, hit);
            const bool blocked = lsgm::detail::ClipCollide(r, config);
            Record(std::string("CheckPlayerStep ") + release.name, engine >= 0,
                   Differ("blocked", engine >= 0, blocked) + bridge::Compare(r, list, hit), seed);
        }

        // GetHighestFloorUnder, with the thresholds ValidateSpritePosition and gravity use
        {
            reset();
            const uint16_t thresholds[] = {0x00C8, 0x00C2, 0x0100, 0xFFFF, list[static_cast<std::size_t>(self)].box.z,
                                           gen.Word()};
            const uint16_t threshold = thresholds[gen.Int(0, 5)];
            const FloorUnder engine = GetHighestFloorUnder(list, self, cells, threshold);
            const lsgm::FloorResult model = lsgm::GetHighestFloorUnder(r, Address(self), threshold);
            Record("GetHighestFloorUnder", engine.barrier,
                   Differ("floor", engine.floor, model.d4) + Differ("barrier", engine.barrier, model.d1 != 0), seed);
        }
        {
            reset();
            const uint16_t engine = GetSpriteFloorUnder(list, self);
            const uint16_t model = lsgm::GetSpriteFloorUnder(r, Address(self));
            Record("GetSpriteFloorUnder", engine != 0, Differ("floor", engine, model), seed);
        }
        {
            reset();
            const uint16_t engine = GetDropDistance(list, self, cells);
            const uint16_t model = lsgm::GetDropDistance(r, Address(self));
            Record("GetDropDistance", engine != 0, Differ("drop", engine, model) + bridge::Compare(r, list, hit), seed);
        }
        {
            reset();
            const uint16_t engine = ApplyGravity(list, self, cells, world.min_height, rules);
            const uint16_t model = lsgm::ApplyGravity(r, Address(self));
            Record("ApplyGravity", engine != 0, Differ("fallen", engine, model) + bridge::Compare(r, list, hit), seed);
        }
        {
            reset();
            const uint16_t engine = GetClearanceAbove(list, self);
            const uint16_t model = lsgm::GetClearanceAbove(r, Address(self));
            Record("GetClearanceAbove", engine != static_cast<uint16_t>(0xFFFE - list[static_cast<std::size_t>(self)].box.z_end),
                   Differ("clearance", engine, model), seed);
        }
        {
            reset();
            const auto frame = static_cast<uint8_t>(gen.Int(0, 15));
            const JumpRise engine = HandleJumpRise(list, self, frame, rules);
            lsgm::HandleJumpRise(r, Address(self), frame);
            Record("HandleJumpRise", engine.apex, bridge::Compare(r, list, hit), seed);
        }
        {
            reset();
            ProcessSpriteJump(list, self, rules);
            lsgm::ProcessSpriteJump(r, Address(self));
            Record("ProcessSpriteJump", (list[static_cast<std::size_t>(self)].action & SpriteBody::ACT_JUMP) != 0,
                   bridge::Compare(r, list, hit), seed);
        }
        {
            reset();
            const int engine = FindSpriteUnderneath(list, self);
            const int model = bridge::UnderneathIndex(lsgm::FindSpriteUnderneath(r, Address(self)));
            Record("FindSpriteUnderneath", engine >= 0, Differ("underneath", engine, model), seed);
        }

        // The frame's steps, each from the same world
        {
            reset();
            ClearSpriteActions(list);
            ModelClearSpriteActions(r);
            Record("ClearSpriteActions", true, bridge::Compare(r, list, hit), seed);
        }
        {
            reset();
            FindSpritesUnderneath(list, hit);
            lsgm::FindSpritesUnderneath(r);
            bool linked = false;
            for (const SpriteBody& body : list)
            {
                linked = linked || body.underneath >= 0;
            }
            Record("FindSpritesUnderneath", linked, bridge::Compare(r, list, hit), seed);
        }
        {
            reset();
            ResetSpriteActions(list, cells, world.min_height, rules);
            lsgm::ResetSpriteActions(r);
            bool fell = false;
            for (std::size_t i = 1; i < list.size(); ++i)
            {
                fell = fell || list[i].box.z != world.list[i].box.z;
            }
            Record("ResetSpriteActions", fell, bridge::Compare(r, list, hit), seed);
        }
        {
            reset();
            ValidateSpritesUnderneath(list, hit);
            lsgm::ValidateSpritesUnderneath(r);
            bool dropped = hit.pending != world.hit.pending;
            for (std::size_t i = 0; i < list.size(); ++i)
            {
                dropped = dropped || list[i].underneath != world.list[i].underneath;
            }
            Record("ValidateSpritesUnderneath", dropped, bridge::Compare(r, list, hit), seed);
        }
        {
            reset();
            const int engine = MoveWithPlatformZ(list, cells);
            lsgm::MoveWithPlatformZ(r);
            Record("MoveWithPlatformZ", engine != 0, bridge::Compare(r, list, hit), seed);
        }
        {
            reset();
            MoveSpritesWithPlatformsZ(list);
            ModelMoveSpritesWithPlatformsZ(r);
            bool moved = false;
            for (std::size_t i = 1; i < list.size(); ++i)
            {
                moved = moved || list[i].box.z != world.list[i].box.z;
            }
            Record("MoveSpritesWithPlatformsZ", moved, bridge::Compare(r, list, hit), seed);
        }

        // The floors that depend on riding, with the player on a pit, ladder or platform cell, on its
        // floor or not
        {
            World floor_world = world;
            SpriteBody& player = floor_world.list[0];
            constexpr uint8_t types[] = {0x07, 0x0B, 0x0C, 0x0F, 0x00};
            const uint8_t level = static_cast<uint8_t>(gen.Int(0, 15));
            player.ground = static_cast<uint16_t>((level << 8) | gen.Pick(types));
            if (gen.Chance(60))
            {
                player.box.z = static_cast<uint16_t>(level * 16);
            }
            else if (gen.Chance(50))
            {
                player.box.z = static_cast<uint16_t>(gen.Int(0, 0x120));
            }
            else
            {
                // The floor's level in z's low byte, a level 256 higher (a word compare: not on it)
                player.box.z = static_cast<uint16_t>(0x100 | (level * 16));
            }
            list = floor_world.list;
            r = lsgm::Ram{};
            bridge::ToModel(floor_world, r);
            const RidingFloor engine = GetRidingFloor(list, floor_world.Cells(), floor_world.max_height,
                                                      floor_world.fall_destination, floor_world.climb_destination);
            const lsgm::FloorTransitionResult model = lsgm::ProcessFloorTypeRiding(r);
            const auto kind = [](lsgm::FloorTransition transition)
            {
                switch (transition)
                {
                case lsgm::FloorTransition::PitFall: return RidingFloor::Kind::PIT;
                case lsgm::FloorTransition::Elevator: return RidingFloor::Kind::ELEVATOR;
                case lsgm::FloorTransition::Climb: return RidingFloor::Kind::CLIMB;
                default: return RidingFloor::Kind::NONE;
                }
            };
            Record("GetRidingFloor", engine.kind != RidingFloor::Kind::NONE,
                   Differ("kind", static_cast<int>(engine.kind), static_cast<int>(kind(model.kind))) +
                       Differ("fall_sound", engine.fall_sound, model.fallSound),
                   seed);
        }

        // Whole frames of the sprites' part of the game loop (:33-:41), with the player's gravity or a
        // rise of their jump at :30, the pending hit cleared each frame on both sides, so that each
        // frame's comparison sees that frame's hits (the game keeps it until ProcessPlayerDamage takes
        // it at :42, which the clear stands in for)
        {
            reset();
            std::string mismatch;
            bool eventful = false;
            const int frames = gen.Int(1, 12);
            for (int frame = 0; frame < frames && mismatch.empty(); ++frame)
            {
                hit = {};
                r.playerPendingHit = 0;
                r.sw(off::AttackStrength, 0);
                const int jump = gen.Int(0, 99);
                list[0].action &= 0x1000; // :25
                r.sw(off::QueuedAction, list[0].action);
                if (jump < 30)
                {
                    const auto rise_frame = static_cast<uint8_t>(gen.Int(0, 11));
                    const JumpRise rise = HandleJumpRise(list, 0, rise_frame, rules);
                    lsgm::HandleJumpRise(r, lsgm::kPlayer, rise_frame);
                    if (rise.rise != 0)
                    {
                        list[0].action |= SpriteBody::ACT_JUMP;
                        r.sw(off::QueuedAction, static_cast<uint16_t>(r.w(off::QueuedAction) | SpriteBody::ACT_JUMP));
                    }
                }
                else if (jump < 80)
                {
                    ApplyGravity(list, 0, cells, world.min_height, rules);
                    lsgm::ApplyGravityPlayer(r);
                }
                ClearSpriteActions(list);
                ModelClearSpriteActions(r);
                FindSpritesUnderneath(list, hit);
                lsgm::FindSpritesUnderneath(r);
                ResetSpriteActions(list, cells, world.min_height, rules);
                lsgm::ResetSpriteActions(r);
                ValidateSpritesUnderneath(list, hit);
                lsgm::ValidateSpritesUnderneath(r);
                MoveWithPlatformZ(list, cells);
                lsgm::MoveWithPlatformZ(r);
                MoveSpritesWithPlatformsZ(list);
                ModelMoveSpritesWithPlatformsZ(r);
                mismatch = bridge::Compare(r, list, hit);
                if (!mismatch.empty())
                {
                    mismatch = "frame " + std::to_string(frame) + ": " + mismatch;
                }
                eventful = eventful || hit.pending || list[0].underneath >= 0;
            }
            Record("Frames", eventful, mismatch, seed);
        }
    }
}

int RunFuzz(long cases, uint64_t seed)
{
    const auto releases = bridge::Releases();
    for (long n = 0; n < cases; ++n)
    {
        const uint64_t case_seed = seed + static_cast<uint64_t>(n);
        RunCase(case_seed, releases[static_cast<std::size_t>(n % static_cast<long>(releases.size()))]);
    }
    long mismatches = 0;
    std::printf("Routine fuzz against the reference model (%ld cases from seed %llu; lists of 1-16 bodies):\n", cases,
                static_cast<unsigned long long>(seed));
    for (const auto& [routine, tally] : tallies)
    {
        std::printf("  %-36s %8ld cases %8ld eventful %6ld mismatches\n", routine.c_str(), tally.cases, tally.eventful,
                    tally.mismatches);
        mismatches += tally.mismatches;
    }
    return mismatches == 0 ? 0 : 1;
}
