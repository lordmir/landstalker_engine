#ifndef _PHYSICS_RULES_H_
#define _PHYSICS_RULES_H_

#include <array>
#include <cstddef>
#include <cstdint>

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
};

#endif // _PHYSICS_RULES_H_
