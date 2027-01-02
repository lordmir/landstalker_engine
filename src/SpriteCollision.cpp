#include "SpriteCollision.h"

#include <algorithm>
#include <array>
#include <cstddef>

// Each routine follows the game's, compare for compare: the comments give the lines of the asm
// (code/ of the disassembly), and the arithmetic is the game's (uint16_t words, uint8_t where it
// works in bytes). Where the game walks its sprite table to the terminator, or for 15 or 16 slots,
// these walk the whole list (see SpriteCollision.h).

namespace
{
    // QueuedAction bits kept by the per-frame clears (actions.inc): ACT_REFRESH, ACT_DAMAGE and
    // ACT_ATTACK_MASK
    constexpr uint16_t ACT_REFRESH = 0x4000;
    constexpr uint16_t ACT_DAMAGE = 0x2000;
    constexpr uint16_t ACT_ATTACK_MASK = 0x0700;
    // QueuedAction's ACTBH_RIDING, which MoveSpritesWithPlatforms sets and clears round each sprite
    constexpr uint16_t ACT_RIDING = SpriteBody::ACT_RIDING;
    // FallRate bit 7: no gravity (and set while rising); bits 0-4: frames fallen, which index
    // FallAcceleration up to 16
    constexpr uint8_t FALL_RATE_NO_GRAVITY = SpriteBody::FALL_RATE_NO_GRAVITY;
    constexpr uint8_t RATE_COUNT_MASK = 0x1F;
    constexpr uint8_t FALL_COUNT_MAX = 0x10;
    // JumpRate bit 7: a jump to start (ProcessSpriteJump)
    constexpr uint8_t JUMP_RATE_START = 0x80;
    // What _jumpApex keeps (andi.w #$60E0,FallRate: FallRate & $60, JumpRate & $E0)
    constexpr uint8_t FALL_RATE_APEX_KEPT = 0x60;
    constexpr uint8_t JUMP_RATE_KEPT = 0xE0;
    // MovedDirFlags bits 0-3: moved NE, SW, NW, SE
    constexpr uint8_t MOVED_DIRECTIONS = 0x0F;
    // RotationAndSize's size bits
    constexpr uint8_t SIZE_MASK = 0x3E;
    // GroundHeight (the heightmap word's high byte): a raft track, where floors are no barrier, and
    // the barrier bits for the player and for other sprites (GetHighestFloorUnder, gravity.asm:97-103)
    constexpr uint16_t GROUND_RAFT_TRACK = 0x1000;
    constexpr uint8_t BARRIER_PLAYER = 0x40;
    constexpr uint8_t BARRIER_SPRITE = 0x60;
    // MoveSpriteOffscreen's X, Y and high bytes (enemyaicommon.asm:9-16)
    constexpr uint8_t OFFSCREEN_CELL = 0x7F;
    constexpr uint16_t OFFSCREEN_HIGH = 0x7F00;
    // A step's size: the StateFlags:Speed word & $000F (spritebehaviours.asm:124-125 etc.)
    constexpr uint16_t STEP_MASK = 0x000F;
    // The bit of a box's edge, or of a centre, whose change says it crossed into the next cell
    // (cmp.b after andi.b #8, spritebehaviours.asm:134-137, :171-174 etc.)
    constexpr uint8_t CELL_HALF = 0x08;
    // A heightmap cell's high byte & $6F: its level and the NPC and player barriers, which stop a
    // sprite's step if above its z >> 4 (CheckSpriteWall*, collision.asm:279, :320)
    constexpr uint8_t SPRITE_WALL_MASK = 0x6F;
    // Floor types (floors.inc) and their mask
    constexpr uint8_t FLOOR_TYPE_MASK = 0x3F;
    constexpr uint8_t FLOOR_PIT = 0x07;
    constexpr uint8_t FLOOR_LADDER_NW = 0x0B;
    constexpr uint8_t FLOOR_LADDER_NE = 0x0C;
    constexpr uint8_t FLOOR_ELEVATOR = 0x0F;

    // JumpAcceleration's steps that a jump's rise reads (playerjump.asm:57-59, cmpi.b #$0C,d0): the
    // engine's constant until physics.yaml has the table (design O-3). The same bytes in all six
    // releases.
    constexpr std::array<uint8_t, 12> JUMP_RISE_STEPS{4, 4, 3, 3, 3, 2, 2, 2, 2, 1, 1, 1};

    int Count(const SpriteList& list)
    {
        return static_cast<int>(list.size());
    }

    uint16_t SignExtend(uint8_t value)
    {
        return static_cast<uint16_t>(static_cast<int16_t>(static_cast<int8_t>(value)));
    }

    // The box overlap along x and y, edges included (cmp.w XEnd,d1; bhi / cmp.w XStart,d2; bcs and
    // likewise for y, e.g. collision.asm:23-30)
    bool OverlapXY(const SpriteBox& box, const SpriteBox& other)
    {
        return !(box.x_start > other.x_end) && !(box.x_end < other.x_start) && !(box.y_start > other.y_end) &&
               !(box.y_end < other.y_start);
    }

    // And along z: box's z to z_end against the other's (cmp.w ZEnd,d6; bhi / cmp.w Z,d5; bcs,
    // collision.asm:31-34)
    bool Overlap3(const SpriteBox& box, const SpriteBox& other)
    {
        return OverlapXY(box, other) && !(box.z > other.z_end) && !(box.z_end < other.z);
    }

    // _chkStandingOnFloor (floortypes.asm:534-545): the cell's level * 16, in a byte, against z
    bool IsStandingOnFloor(const SpriteBody& player)
    {
        const auto floor = static_cast<uint8_t>((player.ground >> 8) << 4);
        return floor == player.box.z;
    }
}

std::size_t ListEnd(const SpriteList& list)
{
    for (std::size_t i = 1; i < list.size(); ++i)
    {
        if (PastListEnd(list, i))
        {
            return i;
        }
    }
    return list.size();
}

void CloseListAfterSpawn(SpriteList& bodies, std::size_t slot)
{
    // InitSpawnedSprite (spritebehaviours.asm:2551-2554): tst.w SPRITE_SIZE(a1); bne; move.w
    // #$FFFF,SPRITE_SIZE(a1): the next slot's X:Y word zero (a cleared slot) becomes the list's end.
    // Past the bodies the list ends already; a body there has a word that isn't zero unless it
    // stands at cell (0, 0) (parked: $7F, the end: $FFFF), so a spawn into a run-time end slot
    // reopens the list, the bodies after it as they were.
    if (slot + 1 >= bodies.size())
    {
        return;
    }
    SpriteBody& next = bodies[slot + 1];
    if (!next.list_end && next.parked == SpriteBody::Parked::NO && (next.cell_x & 0xFF) == 0 && (next.cell_y & 0xFF) == 0)
    {
        next.list_end = true;
    }
}

void SetPlaceByX(SpriteBody& body, uint8_t x)
{
    body.list_end = (x & 0x80) != 0;
    body.parked = x == OFFSCREEN_CELL ? SpriteBody::Parked::X : SpriteBody::Parked::NO;
}

CollisionRules MakeCollisionRules(const PhysicsRules& physics)
{
    CollisionRules rules;
    static_cast<PhysicsRules&>(rules) = physics;
    rules.rise_steps.assign(JUMP_RISE_STEPS.begin(), JUMP_RISE_STEPS.end());
    return rules;
}

void CalcSpriteHitbox(SpriteBody& body, int x, int y, int sub_x, int sub_y, const HeightmapCells& heightmap,
                      const CollisionRules& rules)
{
    // The centre: X << 4, add.b SubX (:606-615)
    const auto centre_x = static_cast<uint16_t>(x * 16 + sub_x);
    const auto centre_y = static_cast<uint16_t>(y * 16 + sub_y);
    body.cell_x = x;
    body.cell_y = y;
    // GroundHeight, the word of the cell under the centre (:616-622)
    body.ground = heightmap(x, y);
    const uint16_t size = body.size & SIZE_MASK; // :623-624
    // The top: Z + Height - 1, or Z for the flat-top sprite (:625-635)
    uint16_t z_end = static_cast<uint16_t>(body.box.z + body.height - 1);
    if (body.graphic == rules.flat_top_sprite)
    {
        z_end = body.box.z;
    }
    body.box.z_end = z_end;
    body.centre_x = centre_x;
    body.centre_y = centre_y;
    // Centre - size + 1 to that + 2 * size - 2 (:638-651)
    body.box.x_start = static_cast<uint16_t>(centre_x - size + 1);
    body.box.x_end = static_cast<uint16_t>(body.box.x_start + size + size - 2);
    body.box.y_start = static_cast<uint16_t>(centre_y - size + 1);
    body.box.y_end = static_cast<uint16_t>(body.box.y_start + size + size - 2);
}

void MoveSpriteOffscreen(SpriteBody& body)
{
    // X, Y, and the high bytes of CentreX, CentreY, HitBoxXStart and HitBoxXEnd, at $7F
    // (enemyaicommon.asm:9-16). The box's y range, z and top are left as they were. Over the list's
    // run-time end ($FFFF) the $7F7F reopens the list to its next end, as the game's walks find it.
    body.parked = SpriteBody::Parked::XY;
    body.list_end = false;
    body.cell_x = OFFSCREEN_CELL;
    body.cell_y = OFFSCREEN_CELL;
    const auto offscreen = [](uint16_t value) { return static_cast<uint16_t>(OFFSCREEN_HIGH | (value & 0xFF)); };
    body.centre_x = offscreen(body.centre_x);
    body.centre_y = offscreen(body.centre_y);
    body.box.x_start = offscreen(body.box.x_start);
    body.box.x_end = offscreen(body.box.x_end);
}

void HideSprite(SpriteBody& body)
{
    // SF_HIDDEN (enemyaicommon.asm:20-22), then MoveSpriteOffscreen
    body.state_flags |= SpriteBody::SF_HIDDEN;
    MoveSpriteOffscreen(body);
}

void InitPlayerBody(SpriteBody& player, const CollisionRules& rules)
{
    // andi.b #$C1 / ori.b #size, move.b #height (mapload.asm:372-374); StateFlags cleared (:377);
    // SpriteUnderneath $FFFF (:394); CombatFlags cleared (:398), so walking backwards
    // (CF_WALK_BACKWARDS) ends with the room; and Speed (:377's word, the struct's own, not
    // g_PlayerSpeed: a form's idle cycle and walk step by it)
    player.parked = SpriteBody::Parked::NO;
    player.size = rules.player_size;
    player.height = rules.player_height;
    player.state_flags = 0;
    player.underneath = -1;
    player.combat_flags = 0;
    player.speed = 0;
}

int CollisionDetect(const SpriteList& list, int mover, const SpriteBox& box)
{
    // Every sprite but the mover (:19-20), in order; the first that overlaps (:23-34), is solid
    // (:36-37) and isn't standing on the mover (:38-39)
    for (int i = 0; i < Count(list); ++i)
    {
        if (i == mover)
        {
            continue;
        }
        if (PastListEnd(list, static_cast<std::size_t>(i))) // tst.w X(a0); bmi _cdEnd (collision.asm:21-22), after the mover's skip
        {
            break;
        }
        const SpriteBody& other = list[static_cast<std::size_t>(i)];
        if (Overlap3(box, other.box) && other.state_flags == 0 && other.underneath != mover)
        {
            return i;
        }
    }
    return -1;
}

int CheckForCollision(const SpriteList& list, int mover, const SpriteBox& box)
{
    // As CollisionDetect, without the rider exemption (:67-87)
    for (int i = 0; i < Count(list); ++i)
    {
        if (i == mover)
        {
            continue;
        }
        if (PastListEnd(list, static_cast<std::size_t>(i))) // tst.w (a0); bmi _cfEnd (collision.asm:69-70), after the mover's skip
        {
            break;
        }
        const SpriteBody& other = list[static_cast<std::size_t>(i)];
        if (Overlap3(box, other.box) && other.state_flags == 0)
        {
            return i;
        }
    }
    return -1;
}

int CollisionDetectNonHostile(const SpriteList& list, const SpriteBox& box, const CollisionRules& rules)
{
    // From the first sprite after the player (:114-116). A hostile one (:121-122) is passed over
    // (_cnHostile), unless FIX_COLL_1 and it's permanent (:144-149).
    for (int i = 1; i < Count(list); ++i)
    {
        if (PastListEnd(list, static_cast<std::size_t>(i))) // tst.w (a0); bmi _cnEnd (:119-120)
        {
            break;
        }
        const SpriteBody& other = list[static_cast<std::size_t>(i)];
        if ((other.interact & SpriteBody::IF_HOSTILE) && !(rules.non_hostile_test_blocks_permanent && other.permanent))
        {
            continue;
        }
        if (Overlap3(box, other.box) && other.state_flags == 0) // :124-141
        {
            return i;
        }
    }
    return -1;
}

void QueueContactDamage(PendingHit& hit, const SpriteList& list, int attacker)
{
    // move.w AttackStrength(a0),Player_AttackStrength; beq; move.b #$80,g_PlayerPendingHit. The
    // player's own AttackStrength is Player_AttackStrength, which hit holds.
    constexpr uint8_t CONTACT_HIT = 0x80;
    const uint16_t strength =
        attacker == 0 ? hit.strength : list.at(static_cast<std::size_t>(attacker)).attack_strength;
    hit.strength = strength;
    hit.attacker = attacker;
    if (strength != 0)
    {
        hit.pending = true;
        hit.code = CONTACT_HIT;
    }
}

int CheckPlayerStep(const SpriteList& list, const SpriteBox& probe, bool hurt, bool collided, const CollisionRules& rules,
                    PendingHit& hit)
{
    // _neClip etc.: hurt, the non-hostile test (_xxHurtPush); already overlapping, by FIX_COLL_2 the
    // non-hostile test or nothing (_xxCollide, bne _xxCommit); else CollisionDetect. A sprite found
    // (_xxCollRes) that is hostile hits (_xxTouch).
    int found = -1;
    if (hurt)
    {
        found = CollisionDetectNonHostile(list, probe, rules);
    }
    else if (collided)
    {
        if (rules.overlapping_player_moves == CollisionRules::OverlappingMoves::UNTESTED)
        {
            return -1;
        }
        found = CollisionDetectNonHostile(list, probe, rules);
    }
    else
    {
        found = CollisionDetect(list, 0, probe);
    }
    if (found >= 0 && (list[static_cast<std::size_t>(found)].interact & SpriteBody::IF_HOSTILE))
    {
        QueueContactDamage(hit, list, found);
    }
    return found;
}

FloorUnder GetHighestFloorUnder(const SpriteList& list, int self, const HeightmapCells& heightmap, uint16_t threshold)
{
    const SpriteBody& body = list.at(static_cast<std::size_t>(self));
    // The barrier bits: none on a raft track, else the player's or other sprites' (:97-103)
    uint8_t barrier_mask = 0;
    if (!(body.ground & GROUND_RAFT_TRACK))
    {
        barrier_mask = self == 0 ? BARRIER_PLAYER : BARRIER_SPRITE;
    }
    // Every cell from the box's first to its last, row by row (:107-153), counted as the game counts
    // them for dbf (words). A box that wraps round 0 would have the game count down from $FFFF
    // through memory past the heightmap: here it is its first cell alone, as the reference model has
    // it. No box in a room can.
    const int first_x = body.box.x_start >> 4;
    const int first_y = body.box.y_start >> 4;
    uint16_t columns = static_cast<uint16_t>((body.box.x_end >> 4) - (body.box.x_start >> 4));
    uint16_t rows = static_cast<uint16_t>((body.box.y_end >> 4) - (body.box.y_start >> 4));
    constexpr uint16_t WRAPPED = 0x100;
    if (columns > WRAPPED)
    {
        columns = 0;
    }
    if (rows > WRAPPED)
    {
        rows = 0;
    }
    FloorUnder result;
    for (int row = 0; row <= rows; ++row)
    {
        for (int column = 0; column <= columns; ++column)
        {
            const auto cell = static_cast<uint8_t>(heightmap(first_x + column, first_y + row) >> 8); // :133
            if (cell & barrier_mask)                                                                // :134-137
            {
                result.barrier = true;
            }
            // The level * 16 in a byte (andi.w #$F; lsl.b #4), the highest not above threshold
            // (:140-146)
            const auto floor = static_cast<uint16_t>(static_cast<uint8_t>((cell & 0x0F) << 4));
            if (floor > result.floor && floor <= threshold)
            {
                result.floor = floor;
            }
        }
    }
    return result;
}

uint16_t GetSpriteFloorUnder(const SpriteList& list, int self)
{
    const SpriteBox& box = list.at(static_cast<std::size_t>(self)).box;
    uint16_t floor = 0; // :165
    for (int i = 0; i < Count(list); ++i)
    {
        if (PastListEnd(list, static_cast<std::size_t>(i))) // tst.b (a1); dbmi (gravity.asm:189-192), before the self test
        {
            break;
        }
        if (i == self) // :170-171
        {
            continue;
        }
        const SpriteBody& other = list[static_cast<std::size_t>(i)];
        // Overlapping along x and y (:172-179), its top under self's z (bls, :180-181), not under the
        // floor found so far (bhi, :182-183), and solid (:184-185)
        if (OverlapXY(box, other.box) && box.z > other.box.z_end && !(floor > other.box.z_end) &&
            other.state_flags == 0)
        {
            floor = static_cast<uint16_t>(other.box.z_end + 1); // :186-187
        }
    }
    return floor;
}

uint16_t GetDropDistance(SpriteList& list, int self, const HeightmapCells& heightmap)
{
    SpriteBody& body = list.at(static_cast<std::size_t>(self));
    // The heightmap floor last found (:69-70), or found again under z if it has moved (:71-76)
    uint16_t floor = body.floor_height;
    if (body.moved_dir_flags & MOVED_DIRECTIONS)
    {
        floor = GetHighestFloorUnder(list, self, heightmap, body.box.z).floor;
        body.floor_height = static_cast<uint8_t>(floor);
    }
    // The higher of it and the sprite floor (:79-84)
    const uint16_t sprite_floor = GetSpriteFloorUnder(list, self);
    if (!(floor >= sprite_floor))
    {
        floor = sprite_floor;
    }
    return static_cast<uint16_t>(body.box.z - floor); // :87-88
}

namespace
{
    // ProcessGravity, gravity.asm:23-56
    void ProcessGravity(SpriteList& list, int self, const HeightmapCells& heightmap, uint8_t room_min_height,
                        const CollisionRules& rules)
    {
        SpriteBody& body = list.at(static_cast<std::size_t>(self));
        if (body.box.z == room_min_height) // :24-27
        {
            return;
        }
        if (body.fall_rate & FALL_RATE_NO_GRAVITY) // :28-29
        {
            return;
        }
        // The count, up to 16 (:30-34), cleared from FallRate (:37); this frame's step (:38-39); the
        // count on (:40)
        auto count = static_cast<uint8_t>(body.fall_rate & RATE_COUNT_MASK);
        count = std::min(count, FALL_COUNT_MAX);
        body.fall_rate &= static_cast<uint8_t>(~RATE_COUNT_MASK);
        uint16_t step = rules.fall_steps[count];
        count = static_cast<uint8_t>(count + 1);
        const uint16_t drop = GetDropDistance(list, self, heightmap); // :41
        // No further than the drop, which lands it and stops the count (:42-46)
        if (!(drop > step))
        {
            count = 0;
            step = drop;
            if (step == 0)
            {
                body.fall_rate |= count; // :53
                return;
            }
        }
        body.box.z = static_cast<uint16_t>(body.box.z - step);         // :49
        body.box.z_end = static_cast<uint16_t>(body.box.z_end - step); // :50
        body.fall_rate |= count;                                        // :53
    }
}

uint16_t ApplyGravity(SpriteList& list, int self, const HeightmapCells& heightmap, uint8_t room_min_height,
                      const CollisionRules& rules)
{
    // gravity.asm:9-17
    const uint16_t z = list.at(static_cast<std::size_t>(self)).box.z;
    ProcessGravity(list, self, heightmap, room_min_height, rules);
    SpriteBody& body = list[static_cast<std::size_t>(self)];
    const auto fallen = static_cast<uint16_t>(z - body.box.z);
    if (fallen != 0)
    {
        body.action |= SpriteBody::ACT_FALL;
    }
    return fallen;
}

uint16_t GetClearanceAbove(const SpriteList& list, int self)
{
    const SpriteBox& box = list.at(static_cast<std::size_t>(self)).box;
    uint16_t lowest = 0xFFFF; // :204
    for (int i = 0; i < Count(list); ++i)
    {
        if (PastListEnd(list, static_cast<std::size_t>(i))) // tst.b (a1); dbmi (gravity.asm:229-232), before the self test
        {
            break;
        }
        const SpriteBody& other = list[static_cast<std::size_t>(i)];
        // Not self (:209-210), not carried (:211-212), overlapping along x and y (:213-220), its base
        // above self's top (bcc, :221-222) and under the lowest so far (bls, :223-224), solid
        // (:225-226)
        if (i == self || (other.state_flags & SpriteBody::SF_CARRIED))
        {
            continue;
        }
        if (OverlapXY(box, other.box) && box.z_end < other.box.z && lowest > other.box.z && other.state_flags == 0)
        {
            lowest = other.box.z; // :227
        }
    }
    // subq.b #1,d5 (the low byte alone), then less the top (:233-234)
    lowest = static_cast<uint16_t>((lowest & 0xFF00) | static_cast<uint8_t>(lowest - 1));
    return static_cast<uint16_t>(lowest - box.z_end);
}

JumpRise HandleJumpRise(SpriteList& list, int self, uint8_t frame, const CollisionRules& rules)
{
    const uint16_t clearance = GetClearanceAbove(list, self); // :34
    SpriteBody& body = list[static_cast<std::size_t>(self)];
    // This frame's rise (:35-36)
    const std::size_t steps = rules.rise_steps.size();
    const uint8_t step = steps == 0 ? 0 : rules.rise_steps[std::min<std::size_t>(frame, steps - 1)];
    const uint16_t rise = SignExtend(step);
    JumpRise result;
    if (!(rise > clearance)) // :37-38 bhi _jumpApex
    {
        body.box.z = static_cast<uint16_t>(body.box.z + rise);         // :39
        body.box.z_end = static_cast<uint16_t>(body.box.z_end + rise); // :40
        body.jump_rate &= JUMP_RATE_KEPT;                              // :41
        result.rise = rise;
        const auto next = static_cast<uint8_t>(frame + 1); // :42
        if (next < steps)                                  // :43-44
        {
            body.jump_rate |= next;                 // :51
            body.fall_rate |= FALL_RATE_NO_GRAVITY; // :52
            return result;
        }
    }
    // _jumpApex (:47)
    body.fall_rate &= FALL_RATE_APEX_KEPT;
    body.jump_rate &= JUMP_RATE_KEPT;
    result.apex = true;
    return result;
}

void ProcessSpriteJump(SpriteList& list, int self, const CollisionRules& rules)
{
    SpriteBody& body = list.at(static_cast<std::size_t>(self));
    // The count so far (:2454-2456), or none and a jump to start (bclr #7, :2457-2458)
    const auto frame = static_cast<uint8_t>(body.jump_rate & RATE_COUNT_MASK);
    if (frame == 0)
    {
        const bool start = body.jump_rate & JUMP_RATE_START;
        body.jump_rate &= static_cast<uint8_t>(~JUMP_RATE_START);
        if (!start)
        {
            return;
        }
    }
    body.action |= SpriteBody::ACT_JUMP;    // :2461
    HandleJumpRise(list, self, frame, rules); // :2462
}

int FindSpriteUnderneath(const SpriteList& list, int self)
{
    const SpriteBox& box = list.at(static_cast<std::size_t>(self)).box;
    const auto size = static_cast<uint8_t>(list[static_cast<std::size_t>(self)].size & SIZE_MASK); // :312-313
    const auto feet = static_cast<uint16_t>(box.z - 1); // :274-275
    uint16_t best_score = 0; // g_Scratch1800 (:276)
    int best = -1;           // g_Scratch1804 (:277)
    // From the player on, self included (:273, :278-332)
    for (int i = 0; i < Count(list); ++i)
    {
        if (PastListEnd(list, static_cast<std::size_t>(i))) // tst.b (a0); dbmi (gravity.asm:329-332)
        {
            break;
        }
        const SpriteBox& other = list[static_cast<std::size_t>(i)].box;
        if (other.z_end != feet || !OverlapXY(box, other)) // :281-294
        {
            continue;
        }
        // The overlaps along x and y, each the smaller of the two ways round (:295-309)
        auto overlap_x = static_cast<uint16_t>(other.x_end - box.x_start);
        const auto other_way_x = static_cast<uint16_t>(box.x_end - other.x_start);
        if (!(other_way_x >= overlap_x))
        {
            overlap_x = other_way_x;
        }
        auto overlap_y = static_cast<uint16_t>(other.y_end - box.y_start);
        const auto other_way_y = static_cast<uint16_t>(box.y_end - other.y_start);
        if (!(other_way_y >= overlap_y))
        {
            overlap_y = other_way_y;
        }
        // At least the size both ways, in bytes: this one (:314-319)
        if (!(static_cast<uint8_t>(overlap_x) < size) && !(static_cast<uint8_t>(overlap_y) < size))
        {
            return i;
        }
        // Else the largest overlap so far, strictly (:323-327)
        const auto score = static_cast<uint16_t>(overlap_y + overlap_x);
        if (!(score <= best_score))
        {
            best_score = score;
            best = i;
        }
    }
    return best; // :333-342
}

void ClearSpriteActions(SpriteList& list)
{
    // and.w #ACT_REFRESH for each sprite after the player (combat.asm:9-24): fixed slots, so past the
    // list's end too (no end test)
    for (std::size_t i = 1; i < list.size(); ++i)
    {
        list[i].action &= ACT_REFRESH;
    }
}

void FindSpritesUnderneath(SpriteList& list, PendingHit& hit)
{
    for (int i = 0; i < Count(list); ++i)
    {
        if (PastListEnd(list, static_cast<std::size_t>(i))) // move.w (a5),d0; bmi _fsuDone (playermovement.asm:1161-1163)
        {
            break;
        }
        SpriteBody& body = list[static_cast<std::size_t>(i)];
        // The player always (:1142-1149). Each later sprite: parked by Y, none (:1166-1167); one with
        // a behaviour (:1168-1169) or liftable (:1170-1172) looks, any other has none.
        int underneath = -1;
        if (i == 0 || (body.parked != SpriteBody::Parked::XY &&
                       (body.behaviour_param != 0 || (body.interact & SpriteBody::IF_LIFTABLE))))
        {
            underneath = FindSpriteUnderneath(list, i);
        }
        body.underneath = underneath; // :1155
        // Standing on the player, and hostile: a hit (:1156-1160)
        if (underneath == 0 && (body.interact & SpriteBody::IF_HOSTILE))
        {
            QueueContactDamage(hit, list, i);
        }
    }
}

void ResetSpriteActions(SpriteList& list, const HeightmapCells& heightmap, uint8_t room_min_height,
                        const CollisionRules& rules)
{
    for (int i = 1; i < Count(list); ++i)
    {
        SpriteBody& body = list[static_cast<std::size_t>(i)];
        // The actions, but REFRESH and DAMAGE (and the attack bits of a reviving Mummy3) (:864-872)
        const uint16_t kept =
            body.keep_attack_actions ? (ACT_REFRESH | ACT_DAMAGE | ACT_ATTACK_MASK) : (ACT_REFRESH | ACT_DAMAGE);
        body.action &= kept;
        // _chkSprite: move.b (a0),d0; bmi _rsaDone (:874-876), after the end slot's QueuedAction is cleared
        if (PastListEnd(list, static_cast<std::size_t>(i)))
        {
            break;
        }
        // Parked by X: nothing more (:875-878)
        if (body.parked != SpriteBody::Parked::NO)
        {
            continue;
        }
        // Gravity; having fallen (in the low byte: tst.b d7) it falls, else its jump (:880-888)
        const uint16_t fallen = ApplyGravity(list, i, heightmap, room_min_height, rules);
        if (static_cast<uint8_t>(fallen) != 0)
        {
            list[static_cast<std::size_t>(i)].action |= SpriteBody::ACT_FALL;
        }
        else
        {
            ProcessSpriteJump(list, i, rules);
        }
    }
}

void ValidateSpritesUnderneath(SpriteList& list, PendingHit& hit)
{
    for (int i = 0; i < Count(list); ++i)
    {
        if (PastListEnd(list, static_cast<std::size_t>(i))) // move.w (a5),d0; bmi _vsuDone (playermovement.asm:1186-1187)
        {
            break;
        }
        SpriteBody& body = list[static_cast<std::size_t>(i)];
        // Standing on something, and not parked by Y (:1188-1191)
        if (body.underneath < 0 || body.parked == SpriteBody::Parked::XY)
        {
            continue;
        }
        const SpriteBody& support = list.at(static_cast<std::size_t>(body.underneath));
        // No longer overlapping along x and y: nothing underneath (:1200-1207, :1215-1216)
        if (!OverlapXY(body.box, support.box))
        {
            body.underneath = -1;
            continue;
        }
        // The player on something hostile: a hit (:1208-1212)
        if (i == 0 && (support.interact & SpriteBody::IF_HOSTILE))
        {
            QueueContactDamage(hit, list, body.underneath);
        }
    }
}

int MoveWithPlatformZ(SpriteList& list, const HeightmapCells& heightmap)
{
    if (list.empty() || list[0].underneath < 0) // :43-44
    {
        return 0;
    }
    const std::size_t support = static_cast<std::size_t>(list[0].underneath);
    const uint16_t support_top = list.at(support).box.z_end;
    const uint16_t support_action = list[support].action;
    const uint16_t z = list[0].box.z;
    uint16_t move = 0;
    if (support_action & SpriteBody::ACT_JUMP) // :47-48
    {
        // Up to just over its top (:49-54)
        move = static_cast<uint16_t>(support_top - z + 1);
        if (move == 0)
        {
            return 0;
        }
        list[0].box.z = static_cast<uint16_t>(z + move);
        list[0].box.z_end = static_cast<uint16_t>(list[0].box.z_end + move);
        return static_cast<int16_t>(move);
    }
    if (!(support_action & SpriteBody::ACT_FALL)) // :58-59
    {
        return 0;
    }
    // Down to just over its top, but no further than the player can drop: the drop's low byte, under
    // the high byte of the distance to its top (:60-67)
    move = static_cast<uint16_t>(z - support_top - 1);
    if (move == 0)
    {
        return 0;
    }
    const uint16_t drop = GetDropDistance(list, 0, heightmap);
    move = static_cast<uint16_t>((move & 0xFF00) | (drop & 0xFF));
    if ((move & 0xFF) == 0)
    {
        return 0;
    }
    list[0].box.z = static_cast<uint16_t>(z - move);                     // :68
    list[0].box.z_end = static_cast<uint16_t>(list[0].box.z_end - move); // :69
    return static_cast<int16_t>(static_cast<uint16_t>(list[0].box.z - z));
}

namespace
{
    // MoveSpriteWithPlatformZ (:2407-2422): standing on something, not carried, that is jumping: to
    // just over its top
    void MoveSpriteWithPlatformZ(SpriteList& list, int self)
    {
        SpriteBody& body = list[static_cast<std::size_t>(self)];
        if (body.underneath < 0 || (body.state_flags & SpriteBody::SF_CARRIED))
        {
            return;
        }
        const SpriteBody& support = list.at(static_cast<std::size_t>(body.underneath));
        if (!(support.action & SpriteBody::ACT_JUMP))
        {
            return;
        }
        const auto move = static_cast<uint16_t>(support.box.z_end - body.box.z + 1);
        if (move == 0)
        {
            return;
        }
        body.box.z = static_cast<uint16_t>(body.box.z + move);
        body.box.z_end = static_cast<uint16_t>(body.box.z_end + move);
    }

    // MoveSpriteWithPlatform (:2363-2405), its x/y step: what self stands on carries it, unless it is
    // frictionless (:2367-2368), at what it stands on's speed & $0F (:2371-2373), put in self's Speed
    // for the step and put back after (:2374-2381), the way that walked (MoveSpriteInCarrierDir: its
    // walk bits, NE, SW, NW, then SE first, :2383-2396). (UpdateCarriedSpritePos, :2364, which comes
    // first, is MoveSpritesWithPlatforms' call before this, for a sprite the player carries or grabs.)
    void MoveSpriteWithPlatform(SpriteList& list, int self, const HeightmapCells& heightmap, PendingHit& hit,
                                int passes_player_command, bool player_hurt)
    {
        SpriteBody& body = list[static_cast<std::size_t>(self)];
        if (body.underneath < 0 || (body.interact & SpriteBody::IF_FRICTIONLESS))
        {
            return;
        }
        const SpriteBody& support = list.at(static_cast<std::size_t>(body.underneath));
        const auto speed = static_cast<uint8_t>(support.speed & STEP_MASK);
        const uint16_t walk = support.action;
        if (speed == 0)
        {
            return;
        }
        uint8_t direction = 0;
        if (walk & SpriteBody::ACT_WALK_NE)
        {
            direction = SpriteBody::FACING_NE;
        }
        else if (walk & SpriteBody::ACT_WALK_SW)
        {
            direction = SpriteBody::FACING_SW;
        }
        else if (walk & SpriteBody::ACT_WALK_NW)
        {
            direction = SpriteBody::FACING_NW;
        }
        else if (walk & SpriteBody::ACT_WALK_SE)
        {
            direction = SpriteBody::FACING_SE;
        }
        else
        {
            return;
        }
        // ApplyContactDamage reads the rider's own command, whatever moves it (:232-238)
        SpriteStepOptions options;
        options.passes_player = passes_player_command >= 0 && (body.behaviour_param & 0xFF) == passes_player_command;
        options.player_hurt = player_hurt;
        const uint8_t saved = body.speed;
        body.speed = speed;
        MoveSprite(list, self, direction, heightmap, hit, options);
        list[static_cast<std::size_t>(self)].speed = saved;
    }
}

void MoveSpritesWithPlatformsZ(SpriteList& list)
{
    for (int i = 1; i < Count(list); ++i)
    {
        if (PastListEnd(list, static_cast<std::size_t>(i))) // move.b (a5),d0; bmi _mspRts (spritebehaviours.asm:2343-2344)
        {
            break;
        }
        SpriteBody& body = list[static_cast<std::size_t>(i)];
        // Parked by X: nothing (:2344-2345)
        if (body.parked != SpriteBody::Parked::NO)
        {
            continue;
        }
        // bset/bclr #ACTBH_RIDING round the sprite's move (:2346, :2353): it ends clear
        body.action &= static_cast<uint16_t>(~ACT_RIDING);
        MoveSpriteWithPlatformZ(list, i);
    }
}

void UpdateCarriedSpritePos(SpriteList& list, int self, int keeps_facing_graphic)
{
    SpriteBody& body = list.at(static_cast<std::size_t>(self));
    const SpriteBody& player = list.at(0);
    if (body.state_flags & SpriteBody::SF_CARRIED)
    {
        // HitBoxZEnd the head, Z = head - Height + 1 (words)
        body.box.z_end = player.box.z_end;
        body.box.z = static_cast<uint16_t>(player.box.z_end - body.height + 1);
        if (body.graphic != keeps_facing_graphic)
        {
            body.facing = static_cast<uint8_t>(player.facing & SpriteBody::FACING_MASK);
        }
        // X, Y, SubX, SubY; the centre; the box along x and y; GroundHeight; HeightmapOffset (the
        // cell's: the engine's cell) and SpriteUnderneath cleared: on the player
        body.cell_x = player.cell_x;
        body.cell_y = player.cell_y;
        body.centre_x = player.centre_x;
        body.centre_y = player.centre_y;
        body.box.x_start = player.box.x_start;
        body.box.x_end = player.box.x_end;
        body.box.y_start = player.box.y_start;
        body.box.y_end = player.box.y_end;
        body.ground = player.ground;
        body.underneath = 0;
        return;
    }
    if (body.state_flags & SpriteBody::SF_GRABBED)
    {
        body.underneath = player.underneath;
    }
}

void MoveSpritesWithPlatforms(SpriteList& list, const HeightmapCells& heightmap, PendingHit& hit, int passes_player_command,
                              int keeps_facing_graphic, bool player_hurt)
{
    for (int i = 1; i < Count(list); ++i)
    {
        if (PastListEnd(list, static_cast<std::size_t>(i))) // move.b (a5),d0; bmi _mspRts (spritebehaviours.asm:2343-2344)
        {
            break;
        }
        // Parked by X: nothing (:2344-2345)
        if (list[static_cast<std::size_t>(i)].parked != SpriteBody::Parked::NO)
        {
            continue;
        }
        // ACTBH_RIDING round the sprite's moves (:2346, :2353): its step walks it nowhere
        list[static_cast<std::size_t>(i)].action |= ACT_RIDING;
        // MoveSpriteWithPlatform's first call (:2367)
        UpdateCarriedSpritePos(list, i, keeps_facing_graphic);
        MoveSpriteWithPlatform(list, i, heightmap, hit, passes_player_command, player_hurt);
        MoveSpriteWithPlatformZ(list, i);
        list[static_cast<std::size_t>(i)].action &= static_cast<uint16_t>(~ACT_RIDING);
    }
}

bool CheckSpriteWall(const SpriteList& list, int self, uint8_t direction, const HeightmapCells& heightmap)
{
    return FindSpriteWall(list, self, direction, heightmap) >= 0;
}

int FindSpriteWall(const SpriteList& list, int self, uint8_t direction, const HeightmapCells& heightmap)
{
    const SpriteBody& body = list.at(static_cast<std::size_t>(self));
    // No wall on a raft track (btst #4,GroundHeight: :262-263, :305-306)
    if (body.ground & GROUND_RAFT_TRACK)
    {
        return -1;
    }
    // Along the box's edge that way: north-east and south-west a row of cells, from the box's first
    // column to its last (_swallProbeY, :264-290); south-east and north-west a column, from its first
    // row to its last (_swallProbeX, :307-329). The counts are words, as dbf takes them: a box that
    // wraps round 0 (no sprite in a room can) looks at its first cell alone, as the reference model has it.
    const bool along_x = direction == SpriteBody::FACING_SE || direction == SpriteBody::FACING_NW;
    const SpriteBox& box = body.box;
    int column = 0;
    int row = 0;
    uint16_t count = 0;
    if (along_x)
    {
        column = (direction == SpriteBody::FACING_NW ? box.x_start : box.x_end) >> 4;
        row = box.y_start >> 4;
        count = static_cast<uint16_t>((box.y_end >> 4) - (box.y_start >> 4));
    }
    else
    {
        row = (direction == SpriteBody::FACING_NE ? box.y_start : box.y_end) >> 4;
        column = box.x_start >> 4;
        count = static_cast<uint16_t>((box.x_end >> 4) - (box.x_start >> 4));
    }
    constexpr uint16_t WRAPPED = 0x100;
    if (count > WRAPPED)
    {
        count = 0;
    }
    // z >> 4 in a byte, against each cell's high byte & $6F (cmp.b d0,d3; bcs: :284-285, :325-326)
    const auto level = static_cast<uint8_t>(box.z >> 4);
    for (int n = 0; n <= count; ++n)
    {
        const uint16_t cell = along_x ? heightmap(column, row + n) : heightmap(column + n, row);
        const auto high = static_cast<uint8_t>((cell >> 8) & SPRITE_WALL_MASK);
        if (level < high)
        {
            return high;
        }
    }
    return -1;
}

bool ApplyContactDamage(const SpriteList& list, int mover, int other, PendingHit& hit, const SpriteStepOptions& options)
{
    const SpriteBody& body = list.at(static_cast<std::size_t>(mover));
    if (body.interact & SpriteBody::IF_HOSTILE) // :198-199
    {
        if (other == 0 && !options.player_hurt) // :200-203
        {
            // g_PlayerPendingHit = $40 | the mover's direction, Player_AttackStrength its strength, even
            // 0 (:204-208)
            constexpr uint8_t STEP_HIT = 0x40;
            hit.code = static_cast<uint8_t>(STEP_HIT | (body.facing >> 6));
            hit.strength = body.attack_strength;
            hit.attacker = mover;
            hit.pending = true;
            // A fireball's (SpriteType SPR_SMLFIREBALL, SPR_IFRITFIREBALL or SPR_GOLAFIREBALL):
            // bset #RF_HIT_MAGIC,(Player_RenderFlags) (:209-215)
            if (options.burn_types &&
                std::find(options.burn_types->begin(), options.burn_types->end(), body.sprite_type) != options.burn_types->end())
            {
                hit.render_bits = static_cast<uint8_t>(hit.render_bits | (1u << (options.burn_bit & 7)));
            }
        }
        else if (other != 0 && options.pass_type >= 0 && body.sprite_type == options.pass_type &&
                 list.at(static_cast<std::size_t>(other)).sprite_type == options.pass_type)
        {
            // _cdOther: a Gola fireball passes another (:223-227)
            return true;
        }
        return false; // _cdSolid (:219-222)
    }
    // Passive: through the player alone, on MoveToTargetPosition (:232-238)
    return other == 0 && options.passes_player;
}

SpriteStep MoveSprite(SpriteList& list, int self, uint8_t direction, const HeightmapCells& heightmap, PendingHit& hit,
                      const SpriteStepOptions& options)
{
    SpriteBody& body = list.at(static_cast<std::size_t>(self));
    // North-east (-y, :122-186), south-east (+x, :238-302), south-west (+y, :304-368), north-west
    // (-x, :370-436): the same code for each axis and way
    const bool along_x = direction == SpriteBody::FACING_SE || direction == SpriteBody::FACING_NW;
    const bool decreasing = direction == SpriteBody::FACING_NE || direction == SpriteBody::FACING_NW;
    uint16_t& start = along_x ? body.box.x_start : body.box.y_start;
    uint16_t& end = along_x ? body.box.x_end : body.box.y_end;
    uint16_t& lead = decreasing ? start : end;
    const uint16_t step = body.speed & STEP_MASK;
    const auto move_box = [&](bool forward)
    {
        const bool down = decreasing == forward;
        start = static_cast<uint16_t>(down ? start - step : start + step);
        end = static_cast<uint16_t>(down ? end - step : end + step);
    };
    // Bit 3 of a value before and after it moved: whether it crossed the way it moved (decreasing:
    // cmp.b d0,d1; bcc, set after clear; increasing: bls / bcc, clear after set)
    const auto crossed = [decreasing](uint16_t before, uint16_t after)
    {
        const auto was = static_cast<uint8_t>(before & CELL_HALF);
        const auto now = static_cast<uint8_t>(after & CELL_HALF);
        return decreasing ? was < now : now < was;
    };
    SpriteStep result;
    const uint16_t lead_before = lead;
    move_box(true);
    if (!options.no_clip)
    {
        // The wall where the leading edge crossed (:133-143), else the first sprite the box touches,
        // which may let it through (_xxCollide, _xxContact: :145-161)
        const int wall = crossed(lead_before, lead) ? FindSpriteWall(list, self, direction, heightmap) : -1;
        if (wall >= 0)
        {
            result.blocked = true;
            result.wall = static_cast<uint8_t>(wall);
        }
        else
        {
            const int other = CollisionDetect(list, self, body.box);
            if (other >= 0)
            {
                result.blocker = other;
                if (!ApplyContactDamage(list, self, other, hit, options))
                {
                    result.blocked = true;
                    result.by_sprite = true;
                }
            }
        }
        if (result.blocked) // _xxRevert (:149-155)
        {
            move_box(false);
            return result;
        }
    }
    // _xxApply (:163-179): the centre, and its cell and ground word as it crosses
    uint16_t& centre = along_x ? body.centre_x : body.centre_y;
    const uint16_t centre_before = centre;
    centre = static_cast<uint16_t>(decreasing ? centre - step : centre + step);
    if (crossed(centre_before, centre))
    {
        int& cell = along_x ? body.cell_x : body.cell_y;
        cell = decreasing ? cell - 1 : cell + 1;
        // HeightmapOffset moved by a cell (±2, ±$94), its word read again, at the cells
        // CalcSpriteHitbox reads it at
        body.ground = heightmap(body.cell_x, body.cell_y);
    }
    // _xxFlags (:181-185): the walk bit, unless riding
    if (!(body.action & ACT_RIDING))
    {
        const uint16_t bit = direction == SpriteBody::FACING_NE   ? SpriteBody::ACT_WALK_NE
                             : direction == SpriteBody::FACING_SE ? SpriteBody::ACT_WALK_SE
                             : direction == SpriteBody::FACING_SW ? SpriteBody::ACT_WALK_SW
                                                                  : SpriteBody::ACT_WALK_NW;
        body.action |= bit;
        body.moved_dir_flags |= static_cast<uint8_t>(bit);
    }
    return result;
}

SpriteStep MoveSpriteForward(SpriteList& list, int self, const HeightmapCells& heightmap, PendingHit& hit,
                             const SpriteStepOptions& options)
{
    // _moveFwd (:116-121): its facing's part
    const uint8_t direction = list.at(static_cast<std::size_t>(self)).facing & SpriteBody::FACING_MASK;
    return MoveSprite(list, self, direction, heightmap, hit, options);
}

bool DespawnSpriteInPit(SpriteList& list, int self)
{
    SpriteBody& body = list.at(static_cast<std::size_t>(self));
    // The floor type (GroundType, the word's low byte) a pit (:2430-2433), gravity (:2434-2435), and z
    // the level of its cell, as a byte (move.b GroundHeight,d0; lsl.b #4: :2436-2440)
    if ((body.ground & FLOOR_TYPE_MASK) != FLOOR_PIT || (body.fall_rate & FALL_RATE_NO_GRAVITY))
    {
        return false;
    }
    const auto level = static_cast<uint16_t>(static_cast<uint8_t>((body.ground >> 8) << 4));
    if (level != body.box.z)
    {
        return false;
    }
    MoveSpriteOffscreen(body); // :2446
    return true;
}

bool CheckZMoveCollision(const SpriteList& list, int self, PendingHit& hit, int pass_type)
{
    const SpriteBody& body = list.at(static_cast<std::size_t>(self));
    const int other = CollisionDetect(list, self, body.box); // :1583-1586
    if (other < 0)
    {
        return false;
    }
    // A hostile mover on the player: $80 and its strength, even 0 (:1587-1592)
    if ((body.interact & SpriteBody::IF_HOSTILE) && other == 0)
    {
        constexpr uint8_t CRUSH_HIT = 0x80;
        hit.code = CRUSH_HIT;
        hit.strength = body.attack_strength;
        hit.attacker = self;
        hit.pending = true;
    }
    // (CB12B) _zcFireball (:1599-1602): a hostile one of pass_type meeting another of it passes
    else if ((body.interact & SpriteBody::IF_HOSTILE) && pass_type >= 0 && body.sprite_type == pass_type &&
             list.at(static_cast<std::size_t>(other)).sprite_type == pass_type)
    {
        return false;
    }
    return true; // _zcBlocked (:1594-1596)
}

bool MoveSpriteDownToFloor(SpriteList& list, int self, const HeightmapCells& heightmap, PendingHit& hit, int pass_type)
{
    // The highest floor under the box, not above z (:1689-1691)
    const uint16_t floor = GetHighestFloorUnder(list, self, heightmap, list.at(static_cast<std::size_t>(self)).box.z).floor;
    SpriteBody& body = list[static_cast<std::size_t>(self)];
    const uint16_t step = body.speed; // :1692-1693
    const uint16_t z = body.box.z;
    body.box.z_end = static_cast<uint16_t>(body.box.z_end - step); // :1694
    body.box.z = static_cast<uint16_t>(z - step);                  // :1695
    // Below 0 (bcs, :1696), a sprite in the way (:1697-1700) or below the floor (cmp.w Z,d4; bhi,
    // :1708-1710): the step undone (_mdfLanded, UndoLowerSpriteZ: :1702-1705)
    const bool landed = z < step || CheckZMoveCollision(list, self, hit, pass_type) || floor > list[static_cast<std::size_t>(self)].box.z;
    SpriteBody& moved = list[static_cast<std::size_t>(self)];
    if (landed)
    {
        moved.box.z = static_cast<uint16_t>(moved.box.z + step);
        moved.box.z_end = static_cast<uint16_t>(moved.box.z_end + step);
        return true;
    }
    moved.action |= SpriteBody::ACT_FALL; // :1711
    return false;
}

bool ValidateSpritePosition(const SpriteList& list, int self, const HeightmapCells& heightmap)
{
    if (CheckForCollision(list, self, list.at(static_cast<std::size_t>(self)).box) >= 0) // :243-246
    {
        return false;
    }
    // :248-253: see the header for the threshold
    constexpr uint16_t EVERY_FLOOR = 0xFFFF;
    const FloorUnder under = GetHighestFloorUnder(list, self, heightmap, EVERY_FLOOR);
    return !under.barrier && !(under.floor > list[static_cast<std::size_t>(self)].box.z);
}

bool IsRiding(const SpriteList& list)
{
    return !list.empty() && list[0].underneath >= 0;
}

RidingFloor GetRidingFloor(const SpriteList& list, const HeightmapCells& heightmap, uint8_t room_max_height,
                           bool fall_destination, bool climb_destination)
{
    if (list.empty())
    {
        return {};
    }
    const SpriteBody& player = list[0];
    const bool riding = IsRiding(list);
    const auto z_low = static_cast<uint8_t>(player.box.z); // Player_Z+1
    // HandleFloorElevator (floortypes.asm:312-327): above the top, riding, with somewhere to go
    const auto elevator = [&]() -> RidingFloor
    {
        if (z_low <= room_max_height || !riding || !climb_destination)
        {
            return {};
        }
        return {RidingFloor::Kind::ELEVATOR, false};
    };
    // HandleFloorPit (:290-308): standing on its floor, else the elevator's test; the sound unless
    // riding (:298-301)
    const auto pit = [&]() -> RidingFloor
    {
        if (!IsStandingOnFloor(player))
        {
            return elevator();
        }
        if (!fall_destination)
        {
            return {};
        }
        return {RidingFloor::Kind::PIT, !riding};
    };
    const auto type = static_cast<uint8_t>(player.ground & FLOOR_TYPE_MASK);
    switch (type)
    {
    case FLOOR_PIT:
        return pit();
    case FLOOR_ELEVATOR:
        return elevator();
    case FLOOR_LADDER_NW:
    case FLOOR_LADDER_NE:
    {
        // HandleFloorLadder (:335-367): above the top, up; else a pit in the next cell along x, or
        // along y, makes this a pit (_ladderChkPit)
        if (z_low > room_max_height && climb_destination)
        {
            return {RidingFloor::Kind::CLIMB, false};
        }
        const int x = player.centre_x >> 4;
        const int y = player.centre_y >> 4;
        if ((heightmap(x + 1, y) & FLOOR_TYPE_MASK) == FLOOR_PIT || (heightmap(x, y + 1) & FLOOR_TYPE_MASK) == FLOOR_PIT)
        {
            return pit();
        }
        return {};
    }
    default:
        return {};
    }
}
