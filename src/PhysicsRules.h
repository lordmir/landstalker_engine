#ifndef _PHYSICS_RULES_H_
#define _PHYSICS_RULES_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

// How the game's collision and gravity code works, which it keeps as its code's operands, a table
// in its code and build-time code variants (the disassembly's FIX_COLL_1 and FIX_COLL_2): from
// entities/physics.yaml (liblandstalker's SpriteData::GetPhysicsRulesYaml), read per release (the
// JP and beta releases' collision code differs from the others'). Sizes, heights and steps are in
// sixteenths of a cell, as the game's coordinates are.
struct PhysicsRules
{
    // The player's hitbox, as InitPlayerForRoom (mapload.asm) sets it: it spans
    // centre - player_size + 1 to centre + player_size - 1 along x and y (player_size is
    // RotationAndSize & $3E: even, 2-62), and z to z + player_height - 1
    uint8_t player_size = 0;
    uint8_t player_height = 0;
    // InitPlayerForRoom's TileSource reset (move.w #$439E,(a1)+, mapload.asm), read-only: the word
    // every room load gives the player, its bit 11 (the hflip) clear
    uint16_t player_tile_source = 0;

    // How far a falling sprite drops on each frame of its fall, by the frames it has fallen so far
    // (FallRate & $1F), the last step repeating from frame 16 on (FallAcceleration, ProcessGravity,
    // gravity.asm). Each 1-255.
    static constexpr std::size_t FALL_STEP_COUNT = 17;
    std::array<uint8_t, FALL_STEP_COUNT> fall_steps{};

    // A sprite drawn with this graphic (an id, as AssetSource::GetSprite takes it) has a flat top at
    // its base, HitBoxZEnd = Z, to stand on (CalcSpriteHitbox, loadroomsprites.asm)
    uint8_t flat_top_sprite = 0;

    // The test CollisionDetectNonHostile (collision.asm) makes ignores hostile sprites; with this
    // (FIX_COLL_1), a permanent hostile, one whose item drop chance is 1 and whose gold drop is 0
    // (trees, spiked balls), still blocks
    bool non_hostile_test_blocks_permanent = false;

    // How the player's moves are tested while it already overlaps a sprite (STATUS_COLLIDED): with
    // CollisionDetectNonHostile (FIX_COLL_2), or not at all, the move being committed untested
    // (_neCollide, _seCollide, _swCollide and _nwCollide, playermovement.asm)
    enum class OverlappingMoves : uint8_t
    {
        TEST_NON_HOSTILE,
        UNTESTED
    };
    OverlappingMoves overlapping_player_moves = OverlappingMoves::TEST_NON_HOSTILE;

    // The spiral staircase's floor (HandleNoleStaircase, floortypes.asm) takes the player half a
    // room up or down: up, facing south-west with their sub-position along y at sub_y (or
    // sub_y + 1), to x + x, y - y, z + z; down, facing north-east, to x - x, y + y, z - z (x and y
    // in cells, as bytes; z as a word). Their head moves with z, and the heightmap word of the cell
    // they're over (GroundHeight) has its high byte set to level, its floor type kept; the floor
    // under them (FloorHeight) is floor.
    struct StaircaseMove
    {
        uint8_t sub_y = 0;
        uint8_t x = 0;
        uint8_t y = 0;
        uint16_t z = 0;
        uint8_t level = 0;
        uint8_t floor = 0;
    };
    StaircaseMove staircase_up;
    StaircaseMove staircase_down;
    // The Goddess Statue's floor (HandleGoddessStatue): stepping onto it with less than full health
    // shows this visual effect (VisualEffect::Id, VisualFXTable's index: 0-10), gives this much health
    // (AddHealth) and plays this sound (a trap #0 command)
    uint8_t statue_effect = 0;
    uint16_t statue_health = 0;
    uint8_t statue_sound = 0;

    // The damage floors (HandleFloorSpikes, HandleFloorSwamp, HandleLava, floortypes.asm): standing
    // on a floor of type floor with no hurt timer running queues a hit of strength (_floorDamage),
    // unless the boots worn are item blocked_by (cmpi.b: a byte compare, 0 included; none where the
    // code has no compare: the swamp's)
    struct FloorDamage
    {
        uint8_t floor = 0xFF; // None until given (a floor type is GroundType & $3F)
        uint16_t strength = 0;
        std::optional<uint8_t> blocked_by;
    };
    FloorDamage spikes_damage;
    FloorDamage swamp_damage;
    FloorDamage lava_damage;

    // The ice floors (HandleIceNE, SE, SW and NW, floortypes.asm), in that order: on a floor of type
    // floor, at any height, with nothing played for them, the way's slide (InputPlaybackRules::ice)
    // starts, unless the boots worn are item blocked_by (as the damage floors')
    struct IceFloor
    {
        uint8_t floor = 0xFF; // None until given
        std::optional<uint8_t> blocked_by;
    };
    std::array<IceFloor, 4> ice;

    // How high the player arrives in the room a room change loads (SetPlayerArrivalZ, mapload.asm):
    // down a pit, pit_drop under the room's top (in a byte), falling at pit_fall_rate (its FallRate);
    // up a ladder, climb_lift (1-8) above the highest floor under them (in a byte), not falling;
    // carried up by a platform, elevator_lift more than their height above the last room's top,
    // over the floor of the cell they're in (in a byte)
    struct Arrival
    {
        uint8_t pit_drop = 0;
        uint8_t pit_fall_rate = 0;
        uint8_t climb_lift = 0;
        uint8_t elevator_lift = 0;
    };
    Arrival arrival;
};

#endif // _PHYSICS_RULES_H_
