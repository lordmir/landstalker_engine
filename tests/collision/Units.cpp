// Hand-made cases, each a rule of the asm stated in design_v3 (§7.1, §9.5, §9.7, minor issues), with
// the expected values worked out by hand: no archive, no model.

#include "Check.h"
#include "CollisionTests.h"
#include "ModelBridge.h"

#include <cstdio>

namespace
{
    const CollisionRules US = bridge::MakeRules(true, true);
    const CollisionRules JP = bridge::MakeRules(false, false);
    const CollisionRules BETA = bridge::MakeRules(true, false);

    // A heightmap of one level everywhere, with cells set by hand
    struct Map
    {
        bridge::World world;
        explicit Map(uint8_t level = 1)
        {
            world.grid.fill(0, 0, 73, 73, level);
        }
        HeightmapCells Cells() const { return world.Cells(); }
    };

    SpriteBody Body(const Map& map, int cx, int cy, int z, int size, int height, const CollisionRules& rules = US)
    {
        SpriteBody body;
        body.size = static_cast<uint8_t>(size);
        body.height = static_cast<uint8_t>(height);
        body.box.z = static_cast<uint16_t>(z);
        CalcSpriteHitbox(body, cx >> 4, cy >> 4, cx & 15, cy & 15, map.Cells(), rules);
        return body;
    }

    SpriteBody Player(const Map& map, int cx, int cy, int z, const CollisionRules& rules = US)
    {
        SpriteBody player;
        player.box.z = static_cast<uint16_t>(z);
        InitPlayerBody(player, rules);
        CalcSpriteHitbox(player, cx >> 4, cy >> 4, cx & 15, cy & 15, map.Cells(), rules);
        player.moved_dir_flags = 0x0F;
        return player;
    }

    void Hitbox()
    {
        const Map map;
        // The head as a word: z 230, height 31 gives 260, not the byte-wrapped 4 (§7.1, §9.7)
        const SpriteBody high = Player(map, 440, 440, 230);
        CHECK_EQ(high.box.z_end, 260);
        // Centre 440 (cell 27, sub 8), size 8: 433-447
        CHECK_EQ(high.box.x_start, 433);
        CHECK_EQ(high.box.x_end, 447);
        CHECK_EQ(high.centre_y, 440);
        CHECK_EQ(high.ground, 0x0100);
        // The flat-top graphic: top at the base
        SpriteBody mushroom;
        mushroom.graphic = US.flat_top_sprite;
        mushroom.height = 24;
        mushroom.box.z = 32;
        CalcSpriteHitbox(mushroom, 27, 27, 8, 8, map.Cells(), US);
        CHECK_EQ(mushroom.box.z_end, 32);
        // Height 0: the top under the base
        SpriteBody flat = Body(map, 440, 440, 32, 8, 0);
        CHECK_EQ(flat.box.z_end, 31);
        // Size bits only (RotationAndSize & $3E): $C9 is size 8
        SpriteBody rotated = Body(map, 440, 440, 0, 0xC9, 16);
        CHECK_EQ(rotated.box.x_start, 433);
        // HideSprite: X range and centres to $7Fxx, y range kept, hidden
        SpriteBody hidden = Body(map, 440, 440, 0, 8, 16);
        HideSprite(hidden);
        CHECK_EQ(hidden.box.x_start, 0x7F00 | (433 & 0xFF));
        CHECK_EQ(hidden.box.x_end, 0x7F00 | (447 & 0xFF));
        CHECK_EQ(hidden.centre_x, 0x7F00 | (440 & 0xFF));
        CHECK_EQ(hidden.box.y_start, 433);
        CHECK(hidden.parked == SpriteBody::Parked::XY && (hidden.state_flags & SpriteBody::SF_HIDDEN));
    }

    void Collisions()
    {
        const Map map;
        const SpriteBody player = Player(map, 440, 440, 16);
        // Boxes touching at an edge collide; one sixteenth apart they don't
        SpriteBody touching = Body(map, 440, 426, 16, 8, 16); // y 419-433
        SpriteBody apart = Body(map, 440, 425, 16, 8, 16);    // y 418-432
        CHECK_EQ(CheckForCollision(SpriteList{player, touching}, 0, player.box), 1);
        CHECK_EQ(CheckForCollision(SpriteList{player, apart}, 0, player.box), -1);
        // z: the player's top (46) against the other's base
        SpriteBody above = Body(map, 440, 440, 46, 8, 16), higher = Body(map, 440, 440, 47, 8, 16);
        CHECK_EQ(CheckForCollision(SpriteList{player, above}, 0, player.box), 1);
        CHECK_EQ(CheckForCollision(SpriteList{player, higher}, 0, player.box), -1);
        // Any state flag leaves a sprite out
        SpriteBody ghost = touching;
        ghost.state_flags = 0x10;
        CHECK_EQ(CheckForCollision(SpriteList{player, ghost}, 0, player.box), -1);
        // CollisionDetect leaves out a sprite standing on the mover; CheckForCollision doesn't
        SpriteBody rider = touching;
        rider.underneath = 0;
        CHECK_EQ(CollisionDetect(SpriteList{player, rider}, 0, player.box), -1);
        CHECK_EQ(CheckForCollision(SpriteList{player, rider}, 0, player.box), 1);
        // With no entities in the room, nothing collides
        CHECK_EQ(CollisionDetect(SpriteList{player}, 0, player.box), -1);
        CHECK_EQ(CollisionDetectNonHostile(SpriteList{player}, player.box, US), -1);
    }

    // Design A-S11: the player already overlapping a sprite, per release
    void OverlapRules()
    {
        const Map map;
        const SpriteBody player = Player(map, 392, 392, 32);
        SpriteBox probe = player.box; // one step south-east
        probe.x_start = static_cast<uint16_t>(probe.x_start + 2);
        probe.x_end = static_cast<uint16_t>(probe.x_end + 2);
        SpriteBody crate = Body(map, 392, 392, 32, 8, 16);
        crate.interact = SpriteBody::IF_LIFTABLE;
        SpriteBody enemy = crate;
        enemy.interact = SpriteBody::IF_HOSTILE;
        enemy.attack_strength = 0x0200;
        SpriteBody permanent = enemy;
        permanent.permanent = true;
        permanent.attack_strength = 0x0100;
        struct Case
        {
            const SpriteBody& sprite;
            const CollisionRules& rules;
            bool blocked;
            bool hit;
        };
        const Case cases[] = {
            {crate, US, true, false},       {crate, JP, false, false},      {crate, BETA, false, false},
            {enemy, US, false, false},      {enemy, JP, false, false},      {enemy, BETA, false, false},
            {permanent, US, true, true},    {permanent, JP, false, false},  {permanent, BETA, false, false},
        };
        for (const Case& c : cases)
        {
            const SpriteList list{player, c.sprite};
            CHECK_EQ(CheckForCollision(list, 0, player.box), 1); // STATUS_COLLIDED
            PendingHit hit;
            const int found = CheckPlayerStep(list, probe, false, true, c.rules, hit);
            CHECK_EQ(found >= 0, c.blocked);
            CHECK_EQ(hit.pending, c.hit);
        }
        // Not overlapping yet: every release blocks a hostile and is hit (design A-S4)
        for (const CollisionRules* rules : {&US, &JP, &BETA})
        {
            PendingHit hit;
            CHECK_EQ(CheckPlayerStep(SpriteList{player, enemy}, probe, false, false, *rules, hit), 1);
            CHECK(hit.pending && hit.strength == 0x0200 && hit.attacker == 1);
        }
        // A hit of strength 0 is recorded but isn't pending (QueueContactDamage's beq)
        SpriteBody harmless = enemy;
        harmless.attack_strength = 0;
        PendingHit hit;
        CHECK_EQ(CheckPlayerStep(SpriteList{player, harmless}, probe, false, false, US, hit), 1);
        CHECK(!hit.pending && hit.strength == 0 && hit.attacker == 1);
        // ...and a later one of 0 leaves the earlier one pending, at strength 0
        hit = {};
        QueueContactDamage(hit, SpriteList{player, enemy, harmless}, 1);
        QueueContactDamage(hit, SpriteList{player, enemy, harmless}, 2);
        CHECK(hit.pending && hit.strength == 0 && hit.attacker == 2);
    }

    void Floors()
    {
        Map map;
        map.world.grid.set(27, 28, 0x03); // level 3 in the cell south of (27, 27)
        map.world.grid.set(28, 27, 0x42); // level 2 and the barrier bit $40
        map.world.grid.set(26, 27, 0x25); // level 5 and the sprites' barrier bit $20
        SpriteList list{Player(map, 440, 440, 64)}; // cells 27 only
        FloorUnder floor = GetHighestFloorUnder(list, 0, map.Cells(), 0xFFFF);
        CHECK(floor.floor == 16 && !floor.barrier);
        list[0] = Player(map, 440, 447, 64); // y 440-454: cells (27, 27) and (27, 28)
        floor = GetHighestFloorUnder(list, 0, map.Cells(), 0xFFFF);
        CHECK(floor.floor == 48 && !floor.barrier);
        floor = GetHighestFloorUnder(list, 0, map.Cells(), 47); // not above the threshold
        CHECK(floor.floor == 16);
        list[0] = Player(map, 447, 440, 64); // cells (27, 27), (28, 27): the player's barrier
        CHECK(GetHighestFloorUnder(list, 0, map.Cells(), 0xFFFF).barrier);
        list[0] = Player(map, 433, 440, 64); // cells (26, 27), (27, 27): $20 isn't the player's
        CHECK(!GetHighestFloorUnder(list, 0, map.Cells(), 0xFFFF).barrier);
        list.push_back(Body(map, 433, 440, 64, 8, 16)); // ...but it is a sprite's
        CHECK(GetHighestFloorUnder(list, 1, map.Cells(), 0xFFFF).barrier);
        list[1].ground |= 0x1000; // and not on a raft track
        CHECK(!GetHighestFloorUnder(list, 1, map.Cells(), 0xFFFF).barrier);
        // The cached floor: unless it moved, GetDropDistance uses FloorHeight as it is
        SpriteList still{Player(map, 440, 440, 64)};
        still[0].moved_dir_flags = 0;
        still[0].floor_height = 48;
        CHECK_EQ(GetDropDistance(still, 0, map.Cells()), 16);
        still[0].moved_dir_flags = 0x0F;
        CHECK_EQ(GetDropDistance(still, 0, map.Cells()), 48);
        CHECK_EQ(still[0].floor_height, 16);
    }

    void Gravity()
    {
        const Map map;
        // A crate settling from 48 to the floor (16), as design A-S1: 47 46 45 43 41 39 37 34 31 28 24 20 16
        SpriteList list{Player(map, 616, 600, 16), Body(map, 440, 440, 48, 8, 16)};
        list[1].interact = SpriteBody::IF_LIFTABLE;
        const int expected[] = {47, 46, 45, 43, 41, 39, 37, 34, 31, 28, 24, 20, 16, 16};
        for (int frame = 0; frame < 14; ++frame)
        {
            ClearSpriteActions(list);
            ResetSpriteActions(list, map.Cells(), 0, US);
            CHECK_EQ(list[1].box.z, expected[frame]);
            CHECK_EQ(list[1].action, frame < 13 ? SpriteBody::ACT_FALL : 0);
        }
        CHECK_EQ(list[1].fall_rate, 0);
        // Not at the room's lowest floor, not with no gravity
        SpriteList low{Player(map, 616, 600, 16), Body(map, 440, 440, 48, 8, 16)};
        CHECK_EQ(ApplyGravity(low, 1, map.Cells(), 48, US), 0);
        low[1].fall_rate = 0x80;
        CHECK_EQ(ApplyGravity(low, 1, map.Cells(), 0, US), 0);
        // Parked sprites (by X, or X and Y) have no gravity, but their actions are cleared
        SpriteList parked{Player(map, 616, 600, 16), Body(map, 440, 440, 48, 8, 16), Body(map, 456, 440, 48, 8, 16)};
        parked[1].parked = SpriteBody::Parked::X;
        HideSprite(parked[2]);
        parked[1].action = parked[2].action = 0x0731;
        ResetSpriteActions(parked, map.Cells(), 0, US);
        CHECK(parked[1].box.z == 48 && parked[2].box.z == 48 && parked[1].action == 0 && parked[2].action == 0);
        // A reviving Mummy3 keeps its attack bits; :33's clear takes them anyway
        parked[1].keep_attack_actions = true;
        parked[1].action = 0x6731;
        ResetSpriteActions(parked, map.Cells(), 0, US);
        CHECK_EQ(parked[1].action, 0x6700);
        ClearSpriteActions(parked);
        CHECK_EQ(parked[1].action, 0x4000);
        CHECK_EQ(parked[0].action, 0); // not the player's
    }

    void Headroom()
    {
        const Map map;
        // Design A-S2: a crate resting on the head (46): its base 47, so no rise at all
        SpriteList list{Player(map, 552, 616, 16), Body(map, 552, 616, 47, 8, 16)};
        CHECK_EQ(GetClearanceAbove(list, 0), 0);
        list[0].fall_rate = 0x13;
        list[0].jump_rate = 0x40;
        const JumpRise rise = HandleJumpRise(list, 0, 0, US);
        CHECK(rise.apex && rise.rise == 0);
        CHECK(list[0].box.z == 16 && list[0].fall_rate == 0x00 && list[0].jump_rate == 0x40);
        // Nothing above: $FFFE less the head
        SpriteList alone{Player(map, 552, 616, 16)};
        CHECK_EQ(GetClearanceAbove(alone, 0), 0xFFFE - 46);
        // A base at $100 above a head at $50: subq.b takes $100 to $1FF, not $FF
        SpriteList over{Player(map, 552, 616, 0x50 - 30), Body(map, 552, 616, 0x100, 8, 16)};
        CHECK_EQ(GetClearanceAbove(over, 0), 0x1FF - 0x50);
        // A carried sprite above doesn't count
        list[1].state_flags = SpriteBody::SF_CARRIED;
        CHECK_EQ(GetClearanceAbove(list, 0), 0xFFFE - 46);
        // A jump's rise: 4 4 3 3 3 2 2 2 2 1 1 1, then the apex
        SpriteList jumper{Player(map, 552, 616, 16)};
        const int steps[] = {4, 4, 3, 3, 3, 2, 2, 2, 2, 1, 1, 1};
        uint16_t z = 16;
        for (int frame = 0; frame < 12; ++frame)
        {
            const JumpRise r = HandleJumpRise(jumper, 0, static_cast<uint8_t>(jumper[0].jump_rate & 0x1F), US);
            z = static_cast<uint16_t>(z + steps[frame]);
            CHECK(r.rise == steps[frame] && jumper[0].box.z == z && r.apex == (frame == 11));
        }
        CHECK(jumper[0].jump_rate == 0 && !(jumper[0].fall_rate & 0x80));
        // A sprite's jump starts only from JumpRate bit 7
        SpriteList sprite{Player(map, 552, 616, 16), Body(map, 440, 440, 16, 8, 16)};
        ProcessSpriteJump(sprite, 1, US);
        CHECK(sprite[1].box.z == 16 && sprite[1].action == 0);
        sprite[1].jump_rate = 0x80;
        ProcessSpriteJump(sprite, 1, US);
        CHECK(sprite[1].box.z == 20 && sprite[1].action == SpriteBody::ACT_JUMP && sprite[1].jump_rate == 1);
    }

    void Underneath()
    {
        const Map map;
        // FindSpriteUnderneath: an overlap of the size both ways wins at once, whatever comes later
        SpriteBody self = Body(map, 440, 440, 48, 8, 16); // 433-447
        SpriteBody edge = Body(map, 426, 440, 32, 8, 16); // 419-433: overlap 1 along x
        SpriteBody full = Body(map, 444, 444, 32, 8, 16); // 437-451: overlap 10 both ways
        CHECK_EQ(FindSpriteUnderneath(SpriteList{self, edge, full}, 0), 2);
        // Else the largest overlap (x + y), the first of equals: edge scores 0 + 14, near 4 + 14
        SpriteBody near = Body(map, 430, 440, 32, 8, 16); // 423-437
        CHECK_EQ(FindSpriteUnderneath(SpriteList{self, edge, near, near}, 0), 2);
        CHECK_EQ(FindSpriteUnderneath(SpriteList{self, near, edge, near}, 0), 1);
        // The "overlap" runs from one box's start to the other's end (:295-298): a size 2 sprite wholly
        // under self (439-441) counts 441 - 433 = 8 both ways, self's size: found at once
        SpriteBody small = Body(map, 440, 440, 32, 2, 16);
        CHECK_EQ(FindSpriteUnderneath(SpriteList{self, small}, 0), 1);
        // A top not exactly one under the feet isn't a support
        SpriteBody lower = Body(map, 440, 440, 31, 8, 16);
        CHECK_EQ(FindSpriteUnderneath(SpriteList{self, lower}, 0), -1);
        // Height 0 stands on itself (no self-skip, design R-3)
        SpriteBody flat = Body(map, 440, 440, 32, 8, 0);
        CHECK_EQ(FindSpriteUnderneath(SpriteList{flat}, 0), 0);

        // FindSpritesUnderneath: a hostile sprite standing on the player hits them if it can ride
        // (a behaviour or liftable); one that can't has no link at all (design A-S7)
        SpriteList list{Player(map, 344, 344, 32), Body(map, 344, 344, 63, 8, 16)};
        list[1].interact = SpriteBody::IF_HOSTILE;
        list[1].attack_strength = 0x0100;
        PendingHit hit;
        FindSpritesUnderneath(list, hit);
        CHECK(list[1].underneath == -1 && !hit.pending);
        list[1].behaviour_param = 0x10;
        FindSpritesUnderneath(list, hit);
        CHECK(list[1].underneath == 0 && hit.pending && hit.attacker == 1 && hit.strength == 0x0100);
        // Parked by X and Y: no link; by X alone it looks (with its box as left)
        list[1].parked = SpriteBody::Parked::XY;
        FindSpritesUnderneath(list, hit);
        CHECK_EQ(list[1].underneath, -1);
        list[1].parked = SpriteBody::Parked::X;
        FindSpritesUnderneath(list, hit);
        CHECK_EQ(list[1].underneath, 0);

        // ValidateSpritesUnderneath: the link goes once the boxes part along x or y; the player on a
        // hostile sprite is hit
        SpriteList ride{Player(map, 440, 440, 32), Body(map, 440, 440, 16, 8, 16)};
        ride[1].interact = SpriteBody::IF_HOSTILE;
        ride[1].attack_strength = 0x0300;
        ride[0].underneath = 1;
        hit = {};
        ValidateSpritesUnderneath(ride, hit);
        CHECK(ride[0].underneath == 1 && hit.pending && hit.strength == 0x0300);
        ride[0].box.x_start = 448;
        ride[0].box.x_end = 462;
        hit = {};
        ValidateSpritesUnderneath(ride, hit);
        CHECK(ride[0].underneath == -1 && !hit.pending);
    }

    void Platforms()
    {
        Map map;
        // MoveWithPlatformZ on a falling support: the drop's low byte under the distance's high byte
        // (playermovement.asm:60-67). Floor 3 (48) under the player, support's top $2F, player at $40:
        // the distance is $10, the drop 16: down 16.
        map.world.grid.set(27, 27, 0x03);
        SpriteList list{Player(map, 440, 440, 0x40), Body(map, 456, 440, 0x20, 8, 16)};
        list[1].box.z_end = 0x2F;
        list[0].underneath = 1;
        list[1].action = SpriteBody::ACT_FALL;
        CHECK_EQ(MoveWithPlatformZ(list, map.Cells()), -16);
        CHECK(list[0].box.z == 0x30 && list[0].box.z_end == 0x30 + 30);
        // Player at $140 over floor 4 (64), support's top $2F: the distance $110, the drop $100. The
        // drop's low byte is 0: no move at all.
        Map high;
        high.world.grid.set(27, 27, 0x04);
        SpriteList far{Player(high, 440, 440, 0x140), Body(high, 456, 440, 0x20, 8, 16)};
        far[1].box.z_end = 0x2F;
        far[0].underneath = 1;
        far[1].action = SpriteBody::ACT_FALL;
        CHECK_EQ(MoveWithPlatformZ(far, high.Cells()), 0);
        CHECK_EQ(far[0].box.z, 0x140);
        // Player at $150 over floor 4: the distance $120, the drop $110: down $110 (high byte of the
        // distance, low of the drop) to $40, the floor
        far[0].box.z = 0x150;
        far[0].box.z_end = 0x150 + 30;
        CHECK_EQ(MoveWithPlatformZ(far, high.Cells()), -0x110);
        CHECK_EQ(far[0].box.z, 0x40);
        // A jumping support: up to just above its top
        list[0].box.z = 0x30;
        list[1].action = SpriteBody::ACT_JUMP;
        list[1].box.z_end = 0x34;
        CHECK_EQ(MoveWithPlatformZ(list, map.Cells()), 5);
        CHECK_EQ(list[0].box.z, 0x35);
        // Neither: nothing; nothing underneath: nothing
        list[1].action = 0;
        CHECK_EQ(MoveWithPlatformZ(list, map.Cells()), 0);
        list[0].underneath = -1;
        list[1].action = SpriteBody::ACT_JUMP;
        CHECK_EQ(MoveWithPlatformZ(list, map.Cells()), 0);
        SpriteList empty;
        CHECK_EQ(MoveWithPlatformZ(empty, map.Cells()), 0);

        // MoveSpritesWithPlatformsZ: a sprite on the jumping player rises with them, unless carried
        // or parked; its RIDING bit ends clear
        SpriteList riders{Player(map, 440, 440, 20), Body(map, 440, 440, 47, 8, 16), Body(map, 440, 440, 47, 8, 16),
                          Body(map, 440, 440, 47, 8, 16)};
        riders[0].action = SpriteBody::ACT_JUMP; // head 50
        for (std::size_t i = 1; i < riders.size(); ++i)
        {
            riders[i].underneath = 0;
            riders[i].action = 0x0800;
        }
        riders[2].state_flags = SpriteBody::SF_CARRIED;
        riders[3].parked = SpriteBody::Parked::X;
        MoveSpritesWithPlatformsZ(riders);
        CHECK(riders[1].box.z == 51 && riders[1].box.z_end == 66 && riders[1].action == 0);
        CHECK(riders[2].box.z == 47 && riders[2].action == 0);
        CHECK(riders[3].box.z == 47 && riders[3].action == 0x0800);
    }

    void RidingFloors()
    {
        Map map;
        // The player standing on a pit cell's floor (level 2, type 7)
        map.world.grid.set(27, 27, 0x02, 0x07);
        SpriteList list{Player(map, 440, 440, 32), Body(map, 600, 600, 0, 8, 16)};
        CHECK(!IsRiding(list) && !IsRiding(SpriteList{}));
        RidingFloor floor = GetRidingFloor(list, map.Cells(), 0x40, true, true);
        CHECK(floor.kind == RidingFloor::Kind::PIT && floor.fall_sound);
        list[0].underneath = 1; // riding: no sound (floortypes.asm:298-301)
        floor = GetRidingFloor(list, map.Cells(), 0x40, true, true);
        CHECK(floor.kind == RidingFloor::Kind::PIT && !floor.fall_sound);
        CHECK(GetRidingFloor(list, map.Cells(), 0x40, false, true).kind == RidingFloor::Kind::NONE);
        // Above the pit's floor: the elevator's test, which needs riding and z above the top
        list[0].box.z = 0x50;
        CHECK(GetRidingFloor(list, map.Cells(), 0x40, true, true).kind == RidingFloor::Kind::ELEVATOR);
        CHECK(GetRidingFloor(list, map.Cells(), 0x50, true, true).kind == RidingFloor::Kind::NONE);
        CHECK(GetRidingFloor(list, map.Cells(), 0x40, true, false).kind == RidingFloor::Kind::NONE);
        list[0].underneath = -1;
        CHECK(GetRidingFloor(list, map.Cells(), 0x40, true, true).kind == RidingFloor::Kind::NONE);
        // A ladder at the bottom of a shaft (a pit in the next cell along x) is a pit
        map.world.grid.set(27, 27, 0x02, 0x0B);
        map.world.grid.set(28, 27, 0x02, 0x07);
        list[0] = Player(map, 440, 440, 32);
        floor = GetRidingFloor(list, map.Cells(), 0x40, true, true);
        CHECK(floor.kind == RidingFloor::Kind::PIT && floor.fall_sound);
        list[0].underneath = 1;
        CHECK(!GetRidingFloor(list, map.Cells(), 0x40, true, true).fall_sound);
        // ...and past the top, the climb (z's low byte)
        list[0].box.z = 0x150;
        CHECK(GetRidingFloor(list, map.Cells(), 0x40, true, true).kind == RidingFloor::Kind::CLIMB);
    }
}

int RunUnits()
{
    const int failed_before = check::failed;
    const int passed_before = check::passed;
    Hitbox();
    Collisions();
    OverlapRules();
    Floors();
    Gravity();
    Headroom();
    Underneath();
    Platforms();
    RidingFloors();
    std::printf("Units: %d checks, %d failed\n", check::passed - passed_before + check::failed - failed_before,
                check::failed - failed_before);
    return check::failed == failed_before ? 0 : 1;
}
