#ifndef _TESTS_MODEL_BRIDGE_H_
#define _TESTS_MODEL_BRIDGE_H_

// The same sprites on both sides: the engine's SpriteList, and the reference model's sprite table
// (lsgm::Ram, at most the player and 15 sprites). World holds what both read; ToModel writes it into
// the model's RAM as InitialiseSprites and the routines leave it; Compare says where the two differ.

#include "SpriteCollision.h"
#include "game_model.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace bridge
{
    // The model's table: the player and 15 sprites
    constexpr int MODEL_SLOTS = 16;

    // A release's rules on both sides. The values are the asm's (the model's constants, the same in
    // all six releases), with the release's FIX_COLL_1 and FIX_COLL_2 (design §4.2).
    struct Release
    {
        const char* name;
        lsgm::Config config;
        CollisionRules rules;
    };

    inline CollisionRules MakeRules(bool fix_coll_1, bool fix_coll_2)
    {
        CollisionRules rules;
        rules.player_size = 8;
        rules.player_height = 0x1F;
        for (std::size_t i = 0; i < rules.fall_steps.size(); ++i)
        {
            rules.fall_steps[i] = lsgm::kFallAcceleration[i];
        }
        rules.flat_top_sprite = lsgm::SpriteB_Mushroom;
        rules.non_hostile_test_blocks_permanent = fix_coll_1;
        rules.overlapping_player_moves = fix_coll_2 ? CollisionRules::OverlappingMoves::TEST_NON_HOSTILE
                                                    : CollisionRules::OverlappingMoves::UNTESTED;
        // The rise lasts 12 frames (cmpi.b #$0C,d0): the table's first 12 steps
        rules.rise_steps.assign(lsgm::kJumpAcceleration, lsgm::kJumpAcceleration + 12);
        return rules;
    }

    inline std::vector<Release> Releases()
    {
        // US, EUR, FR and DE are one; JP and the beta differ in the two flags
        return {{"US", lsgm::Config::US(), MakeRules(true, true)},
                {"JP", lsgm::Config::JP(), MakeRules(false, false)},
                {"BETA", lsgm::Config::BETA(), MakeRules(true, false)}};
    }

    // What the model keeps that the engine's body folds into one field
    struct Extra
    {
        uint16_t drop_chance = 0; // ItemDropProbability
        uint8_t gold = 0;         // GoldOrChestContents
        uint8_t type = 0;         // SpriteType
        uint8_t ai_counter = 0;   // AICounter
    };

    struct World
    {
        SpriteList list;
        std::vector<Extra> extra; // One per body
        PendingHit hit;
        lsgm::GridHeightmap grid;
        uint8_t min_height = 0; // g_RoomMinHeight
        uint8_t max_height = 0xF0;
        bool fall_destination = true;
        bool climb_destination = true;

        // The engine's view of the model's heightmap: cell (x, y) is the word at y * $94 + x * 2, with
        // the model's 16-bit address arithmetic, so the two agree even where a box runs off a row
        HeightmapCells Cells() const
        {
            return [this](int x, int y)
            {
                const auto rel = static_cast<uint16_t>(y * lsgm::GridHeightmap::kStride + x * 2);
                return static_cast<uint16_t>((grid(rel) << 8) | grid(static_cast<uint16_t>(rel + 1)));
            };
        }
    };

    // Model slot offset of a body index, and back
    inline uint32_t Address(int index)
    {
        return static_cast<uint32_t>(index) * lsgm::SPRITE_SIZE;
    }
    inline uint16_t UnderneathWord(int index)
    {
        return index < 0 ? 0xFFFF : static_cast<uint16_t>(Address(index));
    }
    inline int UnderneathIndex(uint16_t word)
    {
        return (word & 0x8000) ? -1 : word / lsgm::SPRITE_SIZE;
    }
    inline int Index(uint32_t address)
    {
        return static_cast<int>(address / lsgm::SPRITE_SIZE);
    }

    // The body's X and Y cell bytes, parked or not; $FF each where the list ends (UnlockDoor's $FFFF)
    inline uint8_t XByte(const SpriteBody& body)
    {
        return body.list_end ? 0xFF : body.parked == SpriteBody::Parked::NO ? static_cast<uint8_t>(body.centre_x >> 4) : 0x7F;
    }
    inline uint8_t YByte(const SpriteBody& body)
    {
        return body.list_end ? 0xFF : body.parked == SpriteBody::Parked::XY ? 0x7F : static_cast<uint8_t>(body.centre_y >> 4);
    }

    // The model's RAM for world (which must outlive it: the heightmap is read through it)
    inline void ToModel(const World& world, lsgm::Ram& r)
    {
        using namespace lsgm;
        const int count = static_cast<int>(world.list.size());
        for (int i = 0; i < count && i < MODEL_SLOTS; ++i)
        {
            const SpriteBody& b = world.list[static_cast<std::size_t>(i)];
            const Extra& e = world.extra[static_cast<std::size_t>(i)];
            const uint32_t a = Address(i);
            r.sb(a + off::X, XByte(b));
            r.sb(a + off::Y, YByte(b));
            r.sb(a + off::SubX, static_cast<uint8_t>(b.centre_x & 0x0F));
            r.sb(a + off::SubY, static_cast<uint8_t>(b.centre_y & 0x0F));
            r.sb(a + off::RotationAndSize, b.size);
            r.sb(a + off::Height, b.height);
            r.sb(a + off::StateFlags, b.state_flags);
            r.sb(a + off::SpriteGraphic, b.graphic);
            r.sb(a + off::InteractFlags, b.interact);
            r.sw(a + off::Z, b.box.z);
            r.sw(a + off::CentreX, b.centre_x);
            r.sw(a + off::CentreY, b.centre_y);
            r.sw(a + off::HitBoxXStart, b.box.x_start);
            r.sw(a + off::HitBoxXEnd, b.box.x_end);
            r.sw(a + off::HitBoxYStart, b.box.y_start);
            r.sw(a + off::HitBoxYEnd, b.box.y_end);
            r.sw(a + off::HitBoxZEnd, b.box.z_end);
            r.sb(a + off::FallRate, b.fall_rate);
            r.sb(a + off::JumpRate, b.jump_rate);
            r.sw(a + off::GroundHeight, b.ground);
            r.sb(a + off::FloorHeight, b.floor_height);
            r.sb(a + off::MovedDirFlags, b.moved_dir_flags);
            r.sw(a + off::BehavParam, b.behaviour_param);
            r.sw(a + off::QueuedAction, b.action);
            r.sw(a + off::SpriteUnderneath, UnderneathWord(b.underneath));
            r.sw(a + off::ItemDropProbability, e.drop_chance);
            r.sb(a + off::GoldOrChestContents, e.gold);
            r.sb(a + off::SpriteType, e.type);
            r.sb(a + off::AICounter, e.ai_counter);
            // The player's cell, for the ladder's pit test (kept by the game as the player walks)
            r.sw(a + off::HeightmapOffset,
                 static_cast<uint16_t>(kHeightMapLo + XByte(b) * 2 + YByte(b) * GridHeightmap::kStride));
            // The player's AttackStrength is Player_AttackStrength, the pending hit's
            r.sw(a + off::AttackStrength, i == 0 ? world.hit.strength : b.attack_strength);
        }
        if (count < MODEL_SLOTS + 1)
        {
            r.Terminate(count);
        }
        r.playerPendingHit = world.hit.pending ? 0x80 : 0;
        r.roomMinHeight = world.min_height;
        r.roomMaxHeight = world.max_height;
        r.roomFallDest = world.fall_destination ? 1 : 0xFFFF;
        r.roomClimbDest = world.climb_destination ? 1 : 0xFFFF;
        r.heightmap = [&grid = world.grid](uint16_t rel) { return grid(rel); };
    }

    // Where the model's RAM and the engine's list (and pending hit) differ, or empty
    inline std::string Compare(const lsgm::Ram& r, const SpriteList& list, const PendingHit& hit)
    {
        using namespace lsgm;
        std::string out;
        const auto field = [&](int slot, const char* name, long engine, long model)
        {
            if (engine != model && out.empty())
            {
                out = "slot " + std::to_string(slot) + " " + name + ": engine " + std::to_string(engine) + ", model " +
                      std::to_string(model);
            }
        };
        const int count = static_cast<int>(list.size());
        for (int i = 0; i < count && i < MODEL_SLOTS; ++i)
        {
            const SpriteBody& b = list[static_cast<std::size_t>(i)];
            const uint32_t a = Address(i);
            field(i, "x_start", b.box.x_start, r.w(a + off::HitBoxXStart));
            field(i, "x_end", b.box.x_end, r.w(a + off::HitBoxXEnd));
            field(i, "y_start", b.box.y_start, r.w(a + off::HitBoxYStart));
            field(i, "y_end", b.box.y_end, r.w(a + off::HitBoxYEnd));
            field(i, "z", b.box.z, r.w(a + off::Z));
            field(i, "z_end", b.box.z_end, r.w(a + off::HitBoxZEnd));
            field(i, "fall_rate", b.fall_rate, r.b(a + off::FallRate));
            field(i, "jump_rate", b.jump_rate, r.b(a + off::JumpRate));
            field(i, "floor_height", b.floor_height, r.b(a + off::FloorHeight));
            field(i, "action", b.action, r.w(a + off::QueuedAction));
            field(i, "underneath", b.underneath, UnderneathIndex(r.w(a + off::SpriteUnderneath)));
            field(i, "state_flags", b.state_flags, r.b(a + off::StateFlags));
        }
        field(0, "pending", hit.pending, r.playerPendingHit != 0);
        field(0, "strength", hit.strength, r.w(kPlayer + off::AttackStrength));
        return out;
    }
}

#endif // _TESTS_MODEL_BRIDGE_H_
