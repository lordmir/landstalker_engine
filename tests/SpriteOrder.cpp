// sprite_order_tests: the order the sprites are drawn in (SortSpritesByDepth, src/SpriteOrder), on
// hand-made boxes and through RoomSession on a hand-made room: the game's two passes
// (spriterender.asm), the boxes' (_overlapOrderFix) and then what stands on what (_riderOrderFix).
// Needs no ROM or archive.
#include "Check.h"
#include "RoomSession.h"
#include "SpriteOrder.h"

#include <algorithm>
#include <cstdio>
#include <numeric>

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
        RoomSession session([&](uint16_t) { return room; }, MakePhysics(), RoomMusic{}, MakeEntityData());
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
}

int main()
{
    CheckRiderOnEdge();
    CheckRidersOnOne();
    CheckRiderRotation();
    CheckPlayerOnCrate();
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
