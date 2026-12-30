// sprite_order_tests: the order the sprites are drawn in (SortSpritesByDepth, src/SpriteOrder), on
// hand-made boxes and through RoomSession on a hand-made room: the game's two passes
// (spriterender.asm), the boxes' (_overlapOrderFix) and then what stands on what (_riderOrderFix).
// Needs no ROM or archive.
#include "Check.h"
#include "PlaybackFixture.h"
#include "RoomSession.h"
#include "SpriteOrder.h"

#include <algorithm>
#include <cstdio>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

namespace
{
    SpriteHitbox Box(uint16_t x_start, uint16_t x_end, uint16_t y_start, uint16_t y_end, uint16_t z, int underneath = -1)
    {
        SpriteHitbox box;
        box.x_start = x_start;
        box.x_end = x_end;
        box.y_start = y_start;
        box.y_end = y_end;
        box.z = z;
        box.underneath = underneath;
        return box;
    }

    std::vector<std::size_t> Sorted(std::vector<std::size_t> front_first, const std::vector<SpriteHitbox>& boxes)
    {
        SortSpritesByDepth(front_first, boxes);
        return front_first;
    }

    std::vector<std::size_t> InSlotOrder(std::size_t count)
    {
        std::vector<std::size_t> list(count);
        std::iota(list.begin(), list.end(), std::size_t{0});
        return list;
    }

    // A sprite standing on the edge of another drawn in front of it: their boxes say the one stood
    // on is nearer the camera (the rider's y end is the platform's y start), but the rider is
    // drawn over it. The US release's room 142, the player on its platform, after 30 frames.
    void CheckRiderOnEdge()
    {
        const std::vector<SpriteHitbox> boxes{Box(801, 815, 257, 271, 8, 1), Box(801, 831, 271, 301, 0)};
        CHECK(Sorted({0, 1}, boxes) == (std::vector<std::size_t>{0, 1}));
        CHECK(Sorted({1, 0}, boxes) == (std::vector<std::size_t>{0, 1}));
        // With nothing stood on, the boxes alone decide
        std::vector<SpriteHitbox> apart = boxes;
        apart[0].underneath = -1;
        CHECK(Sorted({0, 1}, apart) == (std::vector<std::size_t>{1, 0}));
    }

    // Five sprites standing on one (2, 4, 5, 6, 7 on 3), as in the US release's room 815 (a
    // prisoner's cage, its pieces on its base): 2 comes after 3 from the boxes, and goes before it
    void CheckRidersOnOne()
    {
        const std::vector<SpriteHitbox> boxes{
            Box(337, 351, 433, 447, 95),      Box(305, 335, 433, 463, 96),     Box(363, 373, 435, 445, 40, 3),
            Box(365, 387, 445, 467, 32),      Box(363, 373, 443, 453, 40, 3),  Box(363, 373, 443, 453, 40, 3),
            Box(363, 373, 443, 453, 40, 3),   Box(363, 373, 443, 453, 40, 3),  Box(363, 373, 443, 453, 40)};
        CHECK(Sorted(InSlotOrder(9), boxes) == (std::vector<std::size_t>{4, 5, 6, 7, 8, 2, 3, 0, 1}));
    }

    // Boxes far apart, each wholly behind the one before (so the first pass keeps the order): the
    // platform 0, then 1, then 2, which stands on 0. 0 goes back to 2's place, and as 1 (now first)
    // stands on nothing, it goes back there too; then 2, now first, does stand on something. With 1
    // standing on a sprite that isn't in the list, it stays first.
    void CheckRiderRotation()
    {
        std::vector<SpriteHitbox> boxes{Box(100, 110, 100, 110, 0), Box(80, 90, 80, 90, 0), Box(60, 70, 60, 70, 0, 0)};
        CHECK(Sorted({0, 1, 2}, boxes) == (std::vector<std::size_t>{2, 0, 1}));
        boxes[1].underneath = 3; // Past the boxes' end
        CHECK(Sorted({0, 1, 2}, boxes) == (std::vector<std::size_t>{1, 2, 0}));
        // Only the list's sprites count: with 0 out of it, nothing moves
        CHECK(Sorted({1, 2}, boxes) == (std::vector<std::size_t>{1, 2}));
        // Two standing on each other, which would hang the game: it ends, with each still listed
        boxes[0].underneath = 2;
        std::vector<std::size_t> ring = Sorted({0, 1, 2}, boxes);
        std::sort(ring.begin(), ring.end());
        CHECK(ring == (std::vector<std::size_t>{0, 1, 2}));
    }

    // Room 179 (Waterfall Shrine's moving platform room, the same in every release), 46 frames after
    // its round switch (slot 6) raised the two yellow platforms (slots 7 and 8) to z 112, the player
    // standing at (28.10, 27.10) z 80, in a 640x360 view. The game lists the player and slots 1-5 and
    // 8 (ProjectSpriteToScreen, spriterender.asm:126-182: Y8's anchor 192 pixels left of the player's,
    // Y7's 208); the view shows 6, 7 and the locked door (9) too. Y8's box is wholly nearer the camera
    // than Y7's along x (Y8's x start is Y7's x end), so the game, listing both, always draws Y8 in
    // front (_overlapOrderFix, :898-912). Sorting all ten moves the platform (2) to the back (it is
    // swapped with the door, :904-906); putting the game's seven back in those places in the game's
    // order then left Y8 behind Y7: drawn 5 3 9 2 4 1 6 0 7 8, the platforms the wrong way round.
    void CheckRoom179Platforms()
    {
        const std::vector<SpriteHitbox> boxes{
            Box(451, 465, 435, 449, 80),  // 0: the player
            Box(321, 335, 449, 463, 80),  // 1: a bubble
            Box(465, 495, 353, 383, 72),  // 2: the large wood platform
            Box(369, 383, 513, 527, 80),  // 3, 4, 5: bubbles
            Box(433, 447, 449, 463, 80),  //
            Box(497, 511, 513, 527, 80),  //
            Box(289, 303, 545, 559, 48),  // 6: the round switch
            Box(289, 303, 481, 495, 112), // 7: a small yellow platform (Y7)
            Box(305, 319, 481, 495, 112), // 8: the other (Y8)
            Box(689, 719, 385, 415, 16)}; // 9: the locked door
        // The game's own order (the ROM's SortSpritesByDepth gives the same)
        const std::vector<std::size_t> game = Sorted({0, 1, 2, 3, 4, 5, 8}, boxes);
        CHECK(game == (std::vector<std::size_t>{5, 3, 2, 4, 1, 0, 8}));
        CHECK(IsDrawnInFront(8, 7, boxes));
        CHECK(!IsDrawnInFront(7, 8, boxes));
        CHECK(Sorted({7, 8}, boxes) == (std::vector<std::size_t>{8, 7}));
        CHECK(Sorted({8, 7}, boxes) == (std::vector<std::size_t>{8, 7}));
        // The door is nearer the camera along x than the wood platform, and diagonal from the rest
        CHECK(IsDrawnInFront(9, 2, boxes));
        CHECK(!IsDrawnInFront(9, 0, boxes) && !IsDrawnInFront(0, 9, boxes));
        // A sort of them all, which the old way took the others' places from
        CHECK(Sorted(InSlotOrder(10), boxes) == (std::vector<std::size_t>{5, 3, 9, 4, 1, 0, 6, 8, 7, 2}));
        // The game's seven in its order, Y7 behind Y8, the door in front of the wood platform, the
        // switch where the sort of them all puts it
        CHECK(OrderWithUnlisted(game, InSlotOrder(10), boxes) == (std::vector<std::size_t>{5, 3, 9, 2, 4, 1, 6, 0, 8, 7}));
        // Further right, where the game lists neither platform and the view shows both, the boxes
        // decide between those two too (the player, diagonal from both, may go either side)
        CHECK(OrderWithUnlisted(Sorted({0, 1, 2, 3, 4, 5}, boxes), InSlotOrder(10), boxes) ==
              (std::vector<std::size_t>{5, 3, 9, 2, 4, 1, 6, 8, 7, 0}));
    }

    // _riderOrderFix (spriterender.asm:938-972) on g_SpriteDrawList's words: list, the sprites'
    // entries front first, then the word after them; underneath, each sprite's SpriteUnderneath (as
    // an index, -1 for none). The scan for a rider reads up to the first negative word, the word
    // after a full list's 16 included ($FF11FE).
    std::vector<int> GameRiderOrderFix(std::vector<int> list, const std::vector<int>& underneath)
    {
        std::size_t a3 = 0;
        while (list[a3] >= 0) // _roNext: tst.w (a3); bpl.s _roLoop
        {
            int d0 = list[a3]; // _roLoop: movea.l a3,a0; tst.w (a3)+; move.w (a0)+,d0
            ++a3;
            std::size_t a0 = a3;
            bool found = false;
            while (list[a0] >= 0) // _roScan: move.w (a0)+,d1; bmi.s _roNext
            {
                const int d1 = list[a0++];
                if (underneath[static_cast<std::size_t>(d1)] == d0)
                {
                    found = true;
                    break;
                }
            }
            if (!found)
            {
                continue;
            }
            std::size_t a2 = a3; // movea.l a0,a2 at _roLoop: a3's place, after the platform
            for (;;)
            {
                // _roShift: each entry from a2 up one place, to a0's; the platform to the place before a0
                while (a2 != a0)
                {
                    list[a2 - 1] = list[a2];
                    ++a2;
                }
                list[a2 - 1] = d0; // move.w d0,-$2(a2)
                // The entry come to the platform's place (move.w -$2(a3),d0): stands on something?
                d0 = list[a3 - 1];
                if (underneath[static_cast<std::size_t>(d0)] >= 0)
                {
                    --a3; // _roBack: tst.w -(a3)
                    break;
                }
                a2 = a3; // movea.l a3,a2; bra.s _roShift: it goes back to the rider's place too
            }
        }
        return list;
    }

    // A full list, the game's 16 (the player and 15): each a box nearer the camera along x than every
    // one after it, so _overlapOrderFix keeps them as listed, and _riderOrderFix decides alone. The
    // scan for a rider then reads the word after the list, which the engine takes as the list's end:
    // so does the game when it's negative ($FFFF, as InitRoomSpriteGfx writes it after a room's full
    // list, spriterender.asm:31-40; ResetVdpSprites, :78-87, clears only the list's 16 words)
    void CheckSixteenListed()
    {
        constexpr std::size_t FULL = 16;
        const auto make = [](const std::vector<std::pair<std::size_t, int>>& riders)
        {
            std::vector<SpriteHitbox> boxes;
            for (std::size_t k = 0; k < FULL; ++k)
            {
                const auto at = static_cast<uint16_t>(1000 - 40 * k);
                boxes.push_back(Box(at, static_cast<uint16_t>(at + 15), at, static_cast<uint16_t>(at + 15), 0));
            }
            for (const auto& [rider, platform] : riders)
            {
                boxes[rider].underneath = platform;
            }
            return boxes;
        };
        CHECK(Sorted(InSlotOrder(FULL), make({})) == InSlotOrder(FULL));
        // The last on the first; the last on one in the middle; the last on the one before it; the
        // one before the last on the last (a platform with nothing after it: the scan reaches the
        // word after the list); two on one, and one on a rider
        const std::vector<std::vector<std::pair<std::size_t, int>>> cases{
            {{15, 0}}, {{15, 7}}, {{15, 14}}, {{14, 15}}, {{15, 3}, {9, 3}}, {{15, 9}, {9, 2}}};
        for (const auto& riders : cases)
        {
            const std::vector<SpriteHitbox> boxes = make(riders);
            std::vector<int> list(FULL + 1, 0xFFFF);
            std::vector<int> underneath(FULL);
            for (std::size_t k = 0; k < FULL; ++k)
            {
                list[k] = static_cast<int>(k);
                underneath[k] = boxes[k].underneath;
            }
            list[FULL] = -1; // $FFFF, as a signed word
            const std::vector<int> game = GameRiderOrderFix(list, underneath);
            const std::vector<std::size_t> engine = Sorted(InSlotOrder(FULL), boxes);
            std::vector<int> engine_words(engine.begin(), engine.end());
            engine_words.push_back(-1);
            CHECK_MSG(engine_words == game, "16 listed, the rider " + std::to_string(riders.front().first) + " on " +
                                                std::to_string(riders.front().second) + ": the engine's order is the game's");
            // and every rider after (in front of) what it stands on
            for (const auto& [rider, platform] : riders)
            {
                const auto at = [&](std::size_t index) { return std::find(engine.begin(), engine.end(), index) - engine.begin(); };
                CHECK(at(rider) < at(static_cast<std::size_t>(platform)));
            }
        }
        // Pinned: the last on the first comes to the front, the rest after it as they were
        std::vector<std::size_t> expected{15};
        for (std::size_t k = 0; k < 15; ++k)
        {
            expected.push_back(k);
        }
        CHECK(Sorted(InSlotOrder(FULL), make({{15, 0}})) == expected);
    }

    // What one stands on decides, the boxes not: a rider the game lists on a platform it doesn't
    // (its box nearer the camera than the rider's: the rider on its edge, as in CheckRiderOnEdge),
    // and the other way round
    void CheckUnlistedRiders()
    {
        // 2 is nearer the camera than both along x, further along y: drawn either way round
        const std::vector<SpriteHitbox> boxes{Box(801, 815, 257, 271, 8, 1), Box(801, 831, 271, 301, 0), Box(900, 910, 100, 110, 0)};
        CHECK(IsDrawnInFront(0, 1, boxes) && !IsDrawnInFront(1, 0, boxes));
        CHECK(IsDrawnInFront(1, 0, std::vector<SpriteHitbox>{Box(801, 815, 257, 271, 8), boxes[1]})); // Not riding
        for (const std::size_t a : {0, 1})
        {
            CHECK(!IsDrawnInFront(a, 2, boxes) && !IsDrawnInFront(2, a, boxes));
        }
        CHECK(OrderWithUnlisted(Sorted({0, 2}, boxes), InSlotOrder(3), boxes) == (std::vector<std::size_t>{0, 1, 2}));
        CHECK(OrderWithUnlisted(Sorted({2, 0}, boxes), InSlotOrder(3), boxes) == (std::vector<std::size_t>{2, 0, 1}));
        CHECK(OrderWithUnlisted(Sorted({1, 2}, boxes), InSlotOrder(3), boxes) == (std::vector<std::size_t>{0, 1, 2}));
        CHECK(OrderWithUnlisted(Sorted({2, 1}, boxes), InSlotOrder(3), boxes) == (std::vector<std::size_t>{0, 2, 1}));
    }

    // A ring: the game draws 0 in front of 2 (its order), 2 must be in front of 1 (which it doesn't
    // list), and 1 in front of 0. 3, which it doesn't list either (standing on 4), is out of the
    // ring: 1 and 2 must be in front of it, and it in front of 4. Breaking the ring must not break
    // those: taking the first of all that the sort of them all puts first (3, which waits on the
    // ring) drew 3 over 1 and 2.
    void CheckUnlistedRing()
    {
        const std::vector<SpriteHitbox> boxes{Box(32, 57, 9, 10, 64, 2), Box(32, 61, 38, 46, 0), Box(13, 42, 39, 49, 80),
                                              Box(3, 6, 11, 21, 32, 4), Box(19, 33, 8, 24, 80)};
        const std::vector<std::size_t> game = Sorted({0, 2, 4}, boxes);
        CHECK(game == (std::vector<std::size_t>{0, 2, 4}));
        CHECK(IsDrawnInFront(2, 1, boxes) && IsDrawnInFront(1, 0, boxes));
        CHECK(IsDrawnInFront(1, 3, boxes) && IsDrawnInFront(2, 3, boxes) && IsDrawnInFront(3, 4, boxes));
        const std::vector<std::size_t> order = OrderWithUnlisted(game, InSlotOrder(5), boxes);
        // The ring broken between 1 and 0, the rest kept
        CHECK(order == (std::vector<std::size_t>{0, 2, 1, 3, 4}));
    }

    // A ring broken only where the game's order lets it be: the one to come next may be one the
    // game lists only if it is the game's next. Here the game lists 0, 3 and 5 (in the order 3, 0,
    // 5); once every sprite left waits on another, the first whose every one it waits on is in its
    // ring is 0, but the game's next is 3 (taking 0 drew it over 3). (Found by a search of 3M
    // random rounds: CheckUnlistedRandom's never reach it.)
    void CheckUnlistedRingGameOrder()
    {
        const std::vector<SpriteHitbox> boxes{Box(245, 257, 225, 237, 48), Box(222, 244, 244, 266, 0),
                                              Box(248, 264, 236, 252, 48), Box(225, 231, 215, 221, 0, 0),
                                              Box(238, 258, 204, 224, 32), Box(232, 240, 206, 214, 32),
                                              Box(204, 216, 244, 256, 32, 2)};
        const std::vector<std::size_t> game = Sorted({0, 3, 5}, boxes);
        CHECK(game == (std::vector<std::size_t>{3, 0, 5}));
        const std::vector<std::size_t> order = OrderWithUnlisted(game, InSlotOrder(7), boxes);
        std::vector<std::size_t> games_in_order;
        for (const std::size_t index : order)
        {
            if (index == 0 || index == 3 || index == 5)
            {
                games_in_order.push_back(index);
            }
        }
        CHECK(games_in_order == game);
    }

    // On boxes made up at random (a fixed sequence): the game's sprites always keep the game's order
    // among themselves, and every other one is drawn on the right side of every sprite it must be
    // in front of or behind, wherever an order can be (what must be in front of what, with the
    // game's order, isn't a ring)
    void CheckUnlistedRandom()
    {
        uint32_t seed = 12345;
        const auto next = [&seed](uint32_t below) {
            seed = seed * 1103515245u + 12345u;
            return (seed >> 16) % below;
        };
        int kept = 0, rounds = 0, possible = 0, right = 0, rings = 0, rings_right = 0;
        for (int round = 0; round < 4000; ++round)
        {
            const std::size_t count = 2 + next(15);
            std::vector<SpriteHitbox> boxes;
            for (std::size_t k = 0; k < count; ++k)
            {
                const auto x = static_cast<uint16_t>(200 + next(160));
                const auto y = static_cast<uint16_t>(200 + next(160));
                const auto half = static_cast<uint16_t>(4 + 2 * next(8));
                const int underneath = next(6) == 0 ? static_cast<int>(next(static_cast<uint32_t>(count))) : -1;
                boxes.push_back(Box(x, static_cast<uint16_t>(x + half), y, static_cast<uint16_t>(y + half),
                                    static_cast<uint16_t>(16 * next(6)), underneath == static_cast<int>(k) ? -1 : underneath));
            }
            std::vector<std::size_t> game;
            std::vector<bool> is_game(count);
            for (std::size_t k = 0; k < count; ++k)
            {
                if (k == 0 || next(3) != 0)
                {
                    game.push_back(k);
                    is_game[k] = true;
                }
            }
            const std::vector<std::size_t> game_order = Sorted(game, boxes);
            const std::vector<std::size_t> order = OrderWithUnlisted(game_order, InSlotOrder(count), boxes);
            ++rounds;
            std::vector<std::size_t> sorted_order = order;
            std::sort(sorted_order.begin(), sorted_order.end());
            CHECK(sorted_order == InSlotOrder(count));
            std::vector<std::size_t> games_in_order;
            for (const std::size_t index : order)
            {
                if (is_game[index])
                {
                    games_in_order.push_back(index);
                }
            }
            kept += games_in_order == game_order;
            // What must be in front of what, and all that follows from it
            std::vector<std::vector<bool>> before(count, std::vector<bool>(count, false));
            for (std::size_t g = 1; g < game_order.size(); ++g)
            {
                before[game_order[g - 1]][game_order[g]] = true;
            }
            for (std::size_t a = 0; a < count; ++a)
            {
                for (std::size_t b = 0; b < count; ++b)
                {
                    before[a][b] = before[a][b] || (a != b && !(is_game[a] && is_game[b]) && IsDrawnInFront(a, b, boxes));
                }
            }
            std::vector<std::vector<bool>> reaches = before;
            for (std::size_t k = 0; k < count; ++k)
            {
                for (std::size_t a = 0; a < count; ++a)
                {
                    for (std::size_t b = 0; b < count; ++b)
                    {
                        reaches[a][b] = reaches[a][b] || (reaches[a][k] && reaches[k][b]);
                    }
                }
            }
            bool ring = false;
            for (std::size_t a = 0; a < count; ++a)
            {
                ring = ring || reaches[a][a];
            }
            // Where there is a ring, only pairs in one go the wrong way round (the one drawn in front
            // must be in front of the other, at one remove or more)
            bool all_right = true;
            bool only_rings = true;
            for (std::size_t i = 0; i < count; ++i)
            {
                for (std::size_t j = i + 1; j < count; ++j)
                {
                    all_right = all_right && !before[order[j]][order[i]];
                    only_rings = only_rings && (!before[order[j]][order[i]] || reaches[order[i]][order[j]]);
                }
            }
            if (ring)
            {
                ++rings;
                rings_right += only_rings;
                continue;
            }
            ++possible;
            right += all_right;
        }
        CHECK_EQ(kept, rounds);
        CHECK_EQ(right, possible);
        CHECK_EQ(rings_right, rings);
        CHECK(possible > rounds / 2);
        CHECK(rings > rounds / 20);
        std::printf("random: %d rounds, %d with an order possible, %d with a ring\n", rounds, possible, rings);
    }

    // Through RoomSession: the player standing on the north-west edge of a crate in a flat room is
    // drawn over it, as the game draws them, frame after frame
    constexpr uint8_t CRATE_TYPE = 1;
    constexpr uint8_t CRATE_SPRITE = 1;

    PhysicsRules MakePhysics()
    {
        // The US release's (its entities/physics.yaml), as a fixture of this test
        PhysicsRules physics;
        physics.player_size = 8;
        physics.player_height = 31;
        physics.fall_steps = {1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
        physics.flat_top_sprite = 28;
        physics.non_hostile_test_blocks_permanent = true;
        physics.overlapping_player_moves = PhysicsRules::OverlappingMoves::TEST_NON_HOSTILE;
        return physics;
    }

    RoomEntities::Data MakeEntityData()
    {
        auto types = std::make_shared<EntityTypes>();
        (*types)[CRATE_TYPE] = EntityType{"Crate", CRATE_SPRITE, {}, {}, 0, {}, {}};
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->first_item_type = 0xC0;
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = 16;
        sheet->origin_x = sheet->origin_y = 8;
        sheet->frames = {std::vector<uint8_t>(256, 1)};
        sheet->animations.assign(8, {0});
        // One script, which halts at once (Pause 0): the crate stands
        BehaviourProgram::Commands commands;
        commands[0] = BehaviourProgram::Command{"Pause", 2, 0};
        RoomEntities::Data data;
        data.behaviours = std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram({2}, {0, 0}, commands), {}, {}});
        data.types = types;
        data.rules = rules;
        data.sheets = [sheet](uint8_t id) { return id == CRATE_SPRITE ? sheet : nullptr; };
        return data;
    }

    void CheckPlayerOnCrate()
    {
        // A flat room of 9x9 cells (map cells 12-20), a crate in the middle cell
        RoomGraphics room;
        room.info.index = room.info.original = 100;
        room.map.heightmap_width = room.map.heightmap_height = 9;
        room.map.heightmap.assign(81, 8);
        RoomEntity crate;
        crate.type = CRATE_TYPE;
        crate.position = EntityPosition{16, 16};
        room.entities.push_back(crate);
        RoomSession session([&](uint16_t) { return room; }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData());
        // As on an elevator arrival, the player's feet start inside the new sprite.
        // The room load puts them on top before the first tick finds their support.
        session.Enter(room, EntityPosition{16, 16, 8, 8, 0});
        CHECK_EQ(session.GetPlayer().GetPosition().z, 16);
        CHECK_EQ(session.GetPlayer().GetState().head, 46);
        CHECK_EQ(session.GetBodies()[0].box.z, 16);
        session.OnTick({});
        CHECK_EQ(session.GetBodies()[0].underneath, 1);

        // The player on its top, 14 sixteenths of a cell to its north-west: the player's box ends
        // where the crate's starts along y, so the boxes put the crate in front
        session.Enter(room, EntityPosition{16, 15, 8, 10, 16});
        for (int frame = 0; frame < 30; ++frame)
        {
            session.OnTick({});
            const SpriteList& bodies = session.GetBodies();
            CHECK_EQ(bodies[0].underneath, 1);
            CHECK_EQ(bodies[0].box.y_end, bodies[1].box.y_start);
            const auto& sprites = session.GetSprites();
            CHECK(sprites.size() == 2 && !sprites[0].entity && sprites[1].entity == std::size_t{0});
        }
    }

    // RF_LAYOUT_DIRTY: a sprite the game culls or hides is listed all the same on a frame it turns
    // (RefreshSpriteFacing sets the bit, spritebehaviours.asm:479-486; _offScreen lists the sprite
    // and clears it, spriterender.asm:177-182), so it is sorted with the others that frame and can
    // change their order, though it isn't shown. A and B, near the player, can be drawn either way
    // round (A nearer the camera along x, B along y), so the game keeps them in the order it lists
    // them, A first; but C, wholly nearer the camera than A along x, is swapped with A when listed,
    // and A then comes after B: B, A, the player on that frame alone.
    enum TurnCmd : uint8_t
    {
        TURN_PAUSE = 0x00,
        TURN_HALF = 0x01,
        TURN_INVISIBLE = 0x02,
        TURN_HIDE = 0x03,
        TURN_DESPAWN = 0x04,
        TURN_SPIN = 0x05,
    };
    enum TurnScript : uint16_t
    {
        STAND,          // Pause 0
        TURN_LATER,     // Pause 3, Turn180Immediate, Pause 0
        INVISIBLE_TURN, // MakeInvisible, Pause 3, Turn180Immediate, Pause 0
        HIDDEN_TURN,    // Hide, Pause 3, Turn180Immediate, Pause 0
        TURN_GONE,      // Pause 3, Turn180Immediate, DespawnEntity
        SPIN,           // FlashSpinAppear 0, Pause 0: a quarter turn each tick, for a while
        TURN_SCRIPTS,
    };
    constexpr uint8_t TURN_TYPE = 1;
    constexpr uint8_t TURN_SPRITE = 1;

    RoomEntities::Data MakeTurnData()
    {
        auto types = std::make_shared<EntityTypes>();
        (*types)[TURN_TYPE] = EntityType{"Turner", TURN_SPRITE, {}, {}, 0, {}, {}};
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->first_item_type = 0xC0;
        rules->speeds = {0, 1, 2, 4, 8, 0, 0, 0};
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = 16;
        sheet->origin_x = sheet->origin_y = 8;
        sheet->size = 8;
        sheet->height = 16;
        sheet->animation_flags = 0; // Two idle frames: an idle cycle
        sheet->frames = {std::vector<uint8_t>(256, 1)};
        sheet->animations.assign(10, {0, 0});
        BehaviourProgram::Commands commands;
        commands[TURN_PAUSE] = BehaviourProgram::Command{"Pause", 2, 0};
        commands[TURN_HALF] = BehaviourProgram::Command{"Turn180Immediate", 1, 0};
        commands[TURN_INVISIBLE] = BehaviourProgram::Command{"MakeInvisible", 1, 0};
        commands[TURN_HIDE] = BehaviourProgram::Command{"Hide", 1, 0};
        commands[TURN_DESPAWN] = BehaviourProgram::Command{"DespawnEntity", 1, 0};
        commands[TURN_SPIN] = BehaviourProgram::Command{"FlashSpinAppear", 2, 0};
        std::vector<std::vector<uint8_t>> scripts(TURN_SCRIPTS);
        scripts[STAND] = {TURN_PAUSE, 0};
        scripts[TURN_LATER] = {TURN_PAUSE, 3, TURN_HALF, TURN_PAUSE, 0};
        scripts[INVISIBLE_TURN] = {TURN_INVISIBLE, TURN_PAUSE, 3, TURN_HALF, TURN_PAUSE, 0};
        scripts[HIDDEN_TURN] = {TURN_HIDE, TURN_PAUSE, 3, TURN_HALF, TURN_PAUSE, 0};
        scripts[TURN_GONE] = {TURN_PAUSE, 3, TURN_HALF, TURN_DESPAWN};
        scripts[SPIN] = {TURN_SPIN, 0, TURN_PAUSE, 0};
        std::vector<std::size_t> lengths;
        std::vector<uint8_t> bytes;
        for (const auto& script : scripts)
        {
            lengths.push_back(script.size());
            bytes.insert(bytes.end(), script.begin(), script.end());
        }
        BehaviourSpawnRules spawn;
        spawn.stagger_behaviour = TURN_SCRIPTS; // None
        RoomEntities::Data data;
        data.behaviours = std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram(lengths, bytes, commands), spawn, {}});
        data.types = types;
        data.rules = rules;
        data.sheets = [sheet](uint8_t id) { return id == TURN_SPRITE ? sheet : nullptr; };
        return data;
    }

    RoomEntity MakeTurner(int x, int y, uint16_t behaviour)
    {
        RoomEntity entity;
        entity.type = TURN_TYPE;
        entity.position = EntityPosition{x, y, 8, 8, 0};
        entity.behaviour = behaviour;
        entity.speed = 1;
        entity.no_pickup = true;
        entity.no_gravity = true;
        return entity;
    }

    // The room: flat, 40x40 cells (map cells 12-51); the player at (32, 32), A (entity 0) at (35,
    // 32), B (1) at (33, 35), and C (2) at (x, 32) running script
    const EntityPosition TURN_PLAYER{32, 32, 8, 8, 0};
    RoomGraphics MakeTurnRoom(int c_x, uint16_t c_script)
    {
        RoomGraphics room;
        room.info.index = room.info.original = 100;
        room.map.heightmap_width = room.map.heightmap_height = 40;
        room.map.heightmap.assign(40 * 40, 0);
        room.entities = {MakeTurner(35, 32, STAND), MakeTurner(33, 35, STAND), MakeTurner(c_x, 32, c_script)};
        return room;
    }

    // The sprites shown, front first: each entity's index, -1 the player
    std::vector<int> ShownOrder(const RoomSession& session)
    {
        std::vector<int> shown;
        for (const auto& sprite : session.GetSprites())
        {
            shown.push_back(sprite.entity ? static_cast<int>(*sprite.entity) : -1);
        }
        return shown;
    }

    // C culled (19 cells along x from the player: 304 pixels right of the player's anchor), hidden
    // (IF_NO_DRAW or SF_HIDDEN, 8 cells along: on the game's screen), or parked out of the room in
    // the tick it turns (DespawnEntity, 19 cells the other way, culled: sorted by its box at X $7F,
    // nearer the camera than all, not by where it was, further than all); turning once, or turning
    // on every frame (FlashSpinAppear's quarter turns, which set the bit too, :2310)
    void CheckLayoutDirtyListing(int c_x, uint16_t c_script, bool parks, int turns_wanted, const char* name)
    {
        const RoomGraphics room = MakeTurnRoom(c_x, c_script);
        RoomSession session([&](uint16_t) { return room; }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeTurnData());
        session.Enter(room, TURN_PLAYER);
        // (MoveSpriteOffscreen: the box's x high byte $7F)
        const auto c_start = static_cast<uint16_t>(c_x * 16 + 1);
        const auto c_sorted = static_cast<uint16_t>(parks ? 0x7F00 | (c_start & 0xFF) : c_start);
        const std::vector<SpriteHitbox> boxes{Box(513, 527, 513, 527, 0), Box(561, 575, 513, 527, 0), Box(529, 543, 561, 575, 0),
                                              Box(c_sorted, static_cast<uint16_t>(c_sorted + 14), 513, 527, 0),
                                              Box(c_start, static_cast<uint16_t>(c_start + 14), 513, 527, 0)};
        CHECK(Sorted({0, 1, 2}, boxes) == (std::vector<std::size_t>{1, 2, 0}));
        CHECK(Sorted({0, 1, 2, 3}, boxes) == (std::vector<std::size_t>{3, 2, 1, 0}));
        if (parks)
        {
            CHECK(Sorted({0, 1, 2, 4}, boxes) == (std::vector<std::size_t>{1, 2, 0, 4}));
        }
        int turns = 0;
        const int failed_before = check::failed;
        uint8_t facing = session.GetBodies()[3].facing;
        for (int frame = 0; frame < 12; ++frame)
        {
            session.OnTick({});
            const bool turned = session.GetBodies()[3].facing != facing;
            facing = session.GetBodies()[3].facing;
            turns += turned;
            const std::vector<int> shown = ShownOrder(session);
            if (turned)
            {
                CHECK(shown == (std::vector<int>{1, 0, -1}));
            }
            else
            {
                CHECK(shown == (std::vector<int>{0, 1, -1}));
            }
            for (const SpriteBody& body : session.GetBodies())
            {
                CHECK(!body.layout_dirty);
            }
            if (check::failed != failed_before)
            {
                std::printf("%s: frame %d, turned %d:", name, frame, turned);
                for (const int index : shown)
                {
                    std::printf(" %d", index);
                }
                std::printf("\n");
                break;
            }
        }
        CHECK_EQ(turns, turns_wanted);
    }

    // AC_FRAME_DIRTY outlives LoadSprites for a hidden sprite (SF_HIDDEN) the bit lists: _offScreen
    // leaves it (spriterender.asm:180-182) and LoadSpriteFrames skips the sprite (:197-198), so its
    // pose is reset again on the next frame (UpdateSpriteFrame, spriteanimation.asm:46-47), and its
    // idle cycle doesn't step on that frame. Shown (IF_NO_DRAW alone), LoadSpriteFrames clears it.
    void CheckLayoutDirtyKeepsHiddenPoseMark()
    {
        for (const bool sf_hidden : {true, false})
        {
            const RoomGraphics room = MakeTurnRoom(40, sf_hidden ? HIDDEN_TURN : INVISIBLE_TURN);
            RoomSession session([&](uint16_t) { return room; }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeTurnData());
            session.Enter(room, TURN_PLAYER);
            const auto& c = session.GetEntities().GetEntities()[2];
            uint8_t facing = session.GetBodies()[3].facing;
            bool turned = false;
            for (int frame = 0; frame < 12 && !turned; ++frame)
            {
                session.OnTick({});
                turned = session.GetBodies()[3].facing != facing;
                CHECK_EQ(c.frame_dirty, turned && sf_hidden);
            }
            CHECK(turned);
            const uint8_t phase = c.phase;
            session.OnTick({});
            CHECK(!c.frame_dirty);
            CHECK_EQ(c.phase == phase, sf_hidden);
        }
    }
}

int main()
{
    CheckRiderOnEdge();
    CheckRidersOnOne();
    CheckRiderRotation();
    CheckRoom179Platforms();
    CheckUnlistedRiders();
    CheckSixteenListed();
    CheckUnlistedRing();
    CheckUnlistedRingGameOrder();
    CheckUnlistedRandom();
    CheckPlayerOnCrate();
    CheckLayoutDirtyListing(51, TURN_LATER, false, 1, "culled");
    CheckLayoutDirtyListing(40, INVISIBLE_TURN, false, 1, "invisible");
    CheckLayoutDirtyListing(40, HIDDEN_TURN, false, 1, "hidden");
    CheckLayoutDirtyListing(13, TURN_GONE, true, 1, "parked");
    CheckLayoutDirtyListing(51, SPIN, false, 12, "spinning");
    CheckLayoutDirtyKeepsHiddenPoseMark();
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
