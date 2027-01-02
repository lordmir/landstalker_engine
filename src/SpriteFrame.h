#ifndef _SPRITE_FRAME_H_
#define _SPRITE_FRAME_H_

#include "RoomGraphics.h" // Facing
#include "SpriteGraphics.h"

#include <cstddef>
#include <cstdint>

// UpdateSpriteFrame (spriteanimation.asm:32-415): the pose a sprite shows for what it did this frame
// and the last, by its animation flags, and the steps of its idle and walk cycles. Every room entity's
// (RoomEntities::OnTick, as UpdateFrames runs it), and written to serve the player too while their
// graphic isn't their own (UpdatePlayerSprite; their own frames are PlayerAnimation's). Code, the same
// in every release, but for the one value given to Update.
namespace sprite_frame
{
    // PrevAction as ResetToInitParams leaves it (move.w #$FFFF): no action's
    constexpr uint16_t ACTION_NONE = 0xFFFF;

    // The struct's fields UpdateSpriteFrame reads and writes, whoever keeps them
    struct AnimatedSprite
    {
        // Written:
        SpritePose pose;           // AnimationIndex and AnimationFrame (/ 4), TileSource's TS_HFLIP
        uint8_t phase = 0;         // AnimPhase: the idle and walk cycles' count
        uint16_t previous = 0;     // PrevAction: the last frame's action; this one's after it, or 0 (the pick-up pose)
        bool frame_dirty = false;  // AnimCtrl bit 7 (AC_FRAME_DIRTY): set, the pose is reset; left set by a new one
        bool no_draw = false;      // InteractFlags' IF_NO_DRAW: flips each frame while it is hurt
        // Read:
        uint16_t action = 0;       // QueuedAction
        uint8_t speed = 0;         // Speed: how fast the cycles go
        uint8_t flags = 0;         // AnimFlags (SpriteSheet::ANIM_*)
        Facing facing = Facing::NORTH_EAST; // RotationAndSize bits 6-7
        bool animates = true;      // AnimCtrl's low 7 bits aren't 0; else its pose stays as it was written
        bool no_rotate = false;    // InteractFlags' IF_NO_ROTATE: its pose stays but for a reset and the idle cycle
        bool hurt = false;         // InteractFlags' IF_HURT
        bool alt_bank = false;     // CombatFlags' CF_ALT_ANIM_BANK: the second bank's idle and walk poses
        bool walk_backwards = false; // CombatFlags' CF_WALK_BACKWARDS
        uint8_t render_flags = 0;  // RenderFlags: which hit effect shows (SpriteBody::RF_HIT_EFFECT)
    };

    // A frame of it. hurt_flicker_mask: no flicker while RenderFlags & this isn't 0 (the archive's
    // ActionRules::Sprite::hurt_flicker_mask)
    void Update(AnimatedSprite& sprite, uint8_t hurt_flicker_mask);

    // Whether a sprite with these animation flags steps an idle cycle (_idleCycle), rather than having
    // one idle frame
    constexpr bool HasIdleCycle(uint8_t flags)
    {
        return (flags & SpriteSheet::ANIM_ONE_IDLE_FRAME) == 0;
    }

    // The game's facing byte (RotationAndSize bits 6-7): bit 6 set facing south-east or north-west,
    // which mirrors a sprite; and towards the camera, south-east or south-west
    constexpr bool IsMirroredFacing(Facing facing)
    {
        return facing == Facing::SOUTH_EAST || facing == Facing::NORTH_WEST;
    }
    constexpr bool IsFacingCamera(Facing facing)
    {
        return facing == Facing::SOUTH_EAST || facing == Facing::SOUTH_WEST;
    }
}

#endif // _SPRITE_FRAME_H_
