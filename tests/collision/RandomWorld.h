#ifndef _TESTS_RANDOM_WORLD_H_
#define _TESTS_RANDOM_WORLD_H_

// Random sprite lists for the fuzz tests (design §9.6): boxes in a 64 x 64 window of sixteenths, so
// that overlaps and equal edges are frequent; z 0-80; sizes, heights, flags and links at random,
// the flat-top graphic, parked sprites; a small random heightmap under the window.

#include "ModelBridge.h"

#include <cstdint>
#include <random>

namespace fuzz
{
    class Gen
    {
    public:
        explicit Gen(uint64_t seed) : rng(seed) {}
        int Int(int low, int high) { return std::uniform_int_distribution<int>(low, high)(rng); }
        uint8_t Byte() { return static_cast<uint8_t>(Int(0, 0xFF)); }
        uint16_t Word() { return static_cast<uint16_t>(Int(0, 0xFFFF)); }
        bool Chance(int percent) { return Int(0, 99) < percent; }
        template <class T, std::size_t N> T Pick(const T (&values)[N]) { return values[Int(0, static_cast<int>(N) - 1)]; }

    private:
        std::mt19937_64 rng;
    };

    // The window: sixteenths 400-463 (cells 25-28) along x and y
    constexpr int WINDOW_FIRST = 400;
    constexpr int WINDOW_LAST = 463;

    inline void RandomHeightmap(Gen& gen, bridge::World& world)
    {
        constexpr uint8_t types[] = {0x00, 0x00, 0x00, 0x07, 0x0B, 0x0C, 0x0E, 0x0F, 0x11};
        for (int y = 22; y <= 33; ++y)
        {
            for (int x = 22; x <= 33; ++x)
            {
                uint8_t high = static_cast<uint8_t>(gen.Int(0, 5));
                if (gen.Chance(8))
                {
                    high |= 0x40; // Barrier to all
                }
                if (gen.Chance(8))
                {
                    high |= 0x20; // Barrier to sprites
                }
                if (gen.Chance(6))
                {
                    high |= 0x10; // Raft track
                }
                world.grid.set(x, y, high, gen.Pick(types));
            }
        }
    }

    // A body at a random place in the window, its box as CalcSpriteHitbox makes it, then perhaps
    // bent out of shape
    inline SpriteBody RandomBody(Gen& gen, const bridge::World& world, const CollisionRules& rules, bool player,
                                 int wide_percent)
    {
        SpriteBody body;
        const int cx = gen.Int(WINDOW_FIRST, WINDOW_LAST);
        const int cy = gen.Int(WINDOW_FIRST, WINDOW_LAST);
        body.size = gen.Chance(85) ? static_cast<uint8_t>(2 * gen.Int(1, 8)) : gen.Byte();
        body.height = static_cast<uint8_t>(gen.Int(0, 48));
        body.graphic = gen.Chance(15) ? rules.flat_top_sprite : static_cast<uint8_t>(gen.Int(0, 40));
        body.box.z = static_cast<uint16_t>(gen.Int(0, 80));
        if (player && gen.Chance(80))
        {
            body.size = rules.player_size;
            body.height = rules.player_height;
            body.graphic = 0;
        }
        CalcSpriteHitbox(body, cx >> 4, cy >> 4, cx & 15, cy & 15, world.Cells(), rules);
        if (gen.Chance(10))
        {
            body.box.z_end = gen.Chance(50) ? static_cast<uint16_t>(body.box.z - 1) : static_cast<uint16_t>(gen.Int(0, 100));
        }
        if (gen.Chance(wide_percent))
        {
            // A box no CalcSpriteHitbox makes: up to 24 cells wide, so that overlaps pass 255 and the
            // routines' byte compares differ from word compares
            body.box.x_start = static_cast<uint16_t>(gen.Int(WINDOW_FIRST - 0x100, WINDOW_FIRST));
            body.box.x_end = static_cast<uint16_t>(body.box.x_start + gen.Int(0, 0x180));
            body.box.y_start = static_cast<uint16_t>(gen.Int(WINDOW_FIRST - 0x100, WINDOW_FIRST));
            body.box.y_end = static_cast<uint16_t>(body.box.y_start + gen.Int(0, 0x180));
        }
        constexpr uint8_t flags[] = {0x01, 0x10, 0x20, 0x40, 0x41, 0x11};
        body.state_flags = gen.Chance(75) ? 0 : gen.Pick(flags);
        body.interact = static_cast<uint8_t>((gen.Chance(30) ? 0x80 : 0) | (gen.Chance(40) ? 0x20 : 0) |
                                             (gen.Chance(20) ? 0x10 : 0) | (gen.Chance(20) ? 0x01 : 0));
        if (player && gen.Chance(90))
        {
            body.state_flags = 0;
            body.interact = 0;
        }
        const int fall = gen.Int(0, 99);
        body.fall_rate = fall < 60 ? 0 : fall < 75 ? 0x80 : fall < 90 ? static_cast<uint8_t>(gen.Int(0, 0x1F)) : gen.Byte();
        const int jump = gen.Int(0, 99);
        body.jump_rate = jump < 85 ? 0
                         : jump < 90 ? 0x80
                         : jump < 96 ? static_cast<uint8_t>(gen.Int(1, 15))
                                     : static_cast<uint8_t>(0x80 | gen.Int(1, 15));
        const int moved = gen.Int(0, 99);
        body.moved_dir_flags = moved < 80 ? (player ? 0x0F : 0xFF) : moved < 90 ? 0x00 : 0xF0;
        body.floor_height = gen.Chance(80) ? static_cast<uint8_t>(16 * gen.Int(0, 6)) : gen.Byte();
        body.behaviour_param = gen.Chance(50) ? 0 : static_cast<uint16_t>(gen.Int(1, 0xFFFF));
        constexpr uint16_t actions[] = {0x0010, 0x0020, 0x0030, 0x4000, 0x2010, 0x0800, 0x0701};
        body.action = gen.Chance(50) ? 0 : gen.Chance(70) ? gen.Pick(actions) : gen.Word();
        constexpr uint16_t strengths[] = {0, 0, 0x0100, 0x0200, 0x0300};
        body.attack_strength = gen.Chance(90) ? gen.Pick(strengths) : gen.Word();
        return body;
    }

    // count bodies: the player, then count - 1 sprites
    inline bridge::World RandomWorld(Gen& gen, int count, const CollisionRules& rules)
    {
        bridge::World world;
        RandomHeightmap(gen, world);
        constexpr uint8_t heights[] = {0, 0, 16, 32, 0x20, 0x40};
        world.min_height = gen.Pick(heights);
        constexpr uint8_t tops[] = {0x10, 0x20, 0x40, 0xF0};
        world.max_height = gen.Pick(tops);
        world.fall_destination = gen.Chance(80);
        world.climb_destination = gen.Chance(80);
        // Now and then a world of mostly wide boxes
        const int wide_percent = gen.Chance(10) ? 60 : 3;
        for (int i = 0; i < count; ++i)
        {
            SpriteBody body = RandomBody(gen, world, rules, i == 0, wide_percent);
            bridge::Extra extra;
            constexpr uint16_t chances[] = {0, 1, 1, 2, 8};
            extra.drop_chance = gen.Pick(chances);
            extra.gold = gen.Chance(60) ? 0 : static_cast<uint8_t>(gen.Int(1, 3));
            body.permanent = extra.drop_chance == 1 && extra.gold == 0;
            if (gen.Chance(5))
            {
                extra.type = lsgm::SPR_MUMMY3;
                extra.ai_counter = static_cast<uint8_t>(gen.Int(0, 1));
            }
            else
            {
                extra.type = static_cast<uint8_t>(gen.Int(0, 0x24));
            }
            body.keep_attack_actions = extra.type == lsgm::SPR_MUMMY3 && extra.ai_counter != 0;
            if (i > 0 && gen.Chance(8))
            {
                HideSprite(body);
            }
            else if (i > 0 && gen.Chance(5))
            {
                // A load-hidden item: X $7F, its box never computed (ClearSpriteTable's zeros)
                body.parked = SpriteBody::Parked::X;
                body.centre_x = body.centre_y = 0;
                body.box = SpriteBox{0, 0, 0, 0, body.box.z, 0};
                body.ground = 0;
            }
            body.underneath = gen.Chance(60) ? -1 : gen.Int(0, count - 1);
            world.list.push_back(body);
            world.extra.push_back(extra);
        }
        // Stack some on others (z just over another's top), so that supports are frequent
        for (SpriteBody& body : world.list)
        {
            if (gen.Chance(25))
            {
                const SpriteBody& under = world.list[static_cast<std::size_t>(gen.Int(0, count - 1))];
                const auto rise = static_cast<uint16_t>(under.box.z_end + 1 - body.box.z);
                body.box.z = static_cast<uint16_t>(body.box.z + rise);
                body.box.z_end = static_cast<uint16_t>(body.box.z_end + rise);
            }
        }
        world.hit.pending = gen.Chance(20);
        world.hit.strength = gen.Chance(70) ? 0 : gen.Word();
        // Now and then the list ended at run time at a sprite (UnlockDoor's $FFFF over its X:Y): it
        // and the sprites after it keep their bytes, and every walk that tests for the end stops
        // before it (the model's natively, at the negative X byte)
        if (count >= 2 && gen.Chance(20))
        {
            world.list[static_cast<std::size_t>(gen.Int(1, count - 1))].list_end = true;
        }
        return world;
    }
}

#endif // _TESTS_RANDOM_WORLD_H_
