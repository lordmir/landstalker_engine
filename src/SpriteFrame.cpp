#include "SpriteFrame.h"

#include "SpriteCollision.h" // SpriteBody: QueuedAction's bits

namespace
{
    using sprite_frame::ACTION_NONE;
    using sprite_frame::AnimatedSprite;
    using sprite_frame::IsFacingCamera;
    using sprite_frame::IsMirroredFacing;

    // _idleCycle's count (AnimPhase) flips the frame once it has passed this, going back to its
    // bits under it
    constexpr uint8_t IDLE_PHASE_MASK = 0x3F;

    // The poses, as SpritePose counts animations: the idle pose's (_resetFrame: 0, or 2 for the second
    // bank or a sprite with dedicated idle frames, AnimationIndex $08), and the jump's
    // (LoadJumpAnimFrame: 4, or 8 with full animations, AnimationIndex $10 and $20), each the first of
    // a pair, the second facing the camera
    constexpr std::size_t IDLE_ANIMATION = 0;
    constexpr std::size_t IDLE_ANIMATION_ALT = 2;
    constexpr std::size_t JUMP_ANIMATION = 4;
    constexpr std::size_t JUMP_ANIMATION_FULL = 8;
    // The attack poses (LoadAttackAnimFrame: AnimationIndex $08, or $38 with full animations) and
    // the damage pose (LoadDamageAnimFrame: $18, or $20 with dedicated jump frames), likewise; an
    // attack's frame is its ACT_ATTACK1-7 number less 1 (AnimationFrame 0 to $18)
    constexpr std::size_t ATTACK_ANIMATION = 2;
    constexpr std::size_t ATTACK_ANIMATION_FULL = 14;
    constexpr std::size_t DAMAGE_ANIMATION = 6;
    constexpr std::size_t DAMAGE_ANIMATION_ALT = 8;
    // The pick-up pose (_pickupFrame, :149-170: AnimationIndex $10, or $18 with a second idle bank),
    // which QueuedAction's low byte $FF asks for; its frame from PrevAction's carry and attack bits
    // ($07C0), the first ($40) frame 0
    constexpr std::size_t PICKUP_ANIMATION = 4;
    constexpr std::size_t PICKUP_ANIMATION_ALT = 6;
    constexpr uint8_t PICKUP_ACTION = 0xFF;
    constexpr uint16_t PICKUP_POSE_MASK = 0x07C0;
    constexpr uint16_t PICKUP_POSE_FIRST = 0x40;
    // QueuedAction's bits (actions.inc): attacking (ACT_ATTACK_MASK, its first, ACT_ATTACK1), being hurt
    // (ACT_DAMAGE), walking, and falling or jumping (ACT_AIR_MASK)
    constexpr uint16_t ACT_ATTACK_MASK = 0x0700;
    constexpr uint16_t ACT_ATTACK1 = 0x0100;
    constexpr uint16_t ACT_DAMAGE = 0x2000;
    constexpr uint16_t ACT_WALK_MASK = SpriteBody::ACT_WALK_MASK;
    constexpr uint16_t ACT_AIR_MASK = SpriteBody::ACT_FALL | SpriteBody::ACT_JUMP;
    // The walk cycles (LoadWalkAnimFrame, :197-301): the first animation of the pair (AnimationIndex /
    // 4: _walk8's $0008; _walk4's $0018 and _walk2's $0008 in the other bank, CF_ALT_ANIM_BANK), the
    // frame mask (as AnimationFrame * 4 has it: 8, 4 or 2 frames), and the step a sprite with no speed
    // takes (twice a speed, for eight frames)
    constexpr std::size_t WALK_ANIMATION_FULL = 2;
    constexpr std::size_t WALK_ANIMATION_ALT = 6;
    constexpr std::size_t WALK_ANIMATION_TWO_ALT = 2;
    constexpr uint8_t WALK_FRAMES_FULL = 0x1C;
    constexpr uint8_t WALK_FRAMES_FOUR = 0x0C;
    constexpr uint8_t WALK_FRAMES_TWO = 0x04;
    constexpr uint8_t WALK_STEP_FULL = 4;
    constexpr uint8_t WALK_STEP = 2;
    // Its phase starts again here on a change of direction, and the frame steps on each time it
    // has passed this
    constexpr uint8_t WALK_PHASE_START = 0x08;
    constexpr uint8_t WALK_PHASE_MASK = 0x07;

    // The way its walk, jump, attack and damage poses show: walking backwards, its facing turned round
    // (eori.b #DIR_FLIP)
    Facing ShownFacing(const AnimatedSprite& sprite)
    {
        constexpr int FACINGS = 4;
        return sprite.walk_backwards ? static_cast<Facing>((static_cast<int>(sprite.facing) + FACINGS / 2) % FACINGS) : sprite.facing;
    }

    // The first or the second of a pair of animations, mirrored or not, for a facing
    // (GetRotatedAnimIdx): north-east the first, south-west the second; south-east the second and
    // north-west the first, mirrored
    void SetRotatedPose(SpritePose& pose, std::size_t first, Facing facing)
    {
        pose.animation = IsFacingCamera(facing) ? first + 1 : first;
        pose.hflip = IsMirroredFacing(facing);
    }

    // The same (GetRotatedFrame, _walkFacing), unless its sprite never rotates: the first, not mirrored
    void SetFacingPose(AnimatedSprite& sprite, std::size_t first, Facing facing)
    {
        if (sprite.flags & SpriteSheet::ANIM_NO_ROTATE)
        {
            sprite.pose.animation = first;
            sprite.pose.hflip = false;
            return;
        }
        SetRotatedPose(sprite.pose, first, facing);
    }

    // _resetFrame: the idle pose, frame 0, for its facing
    void ResetFrame(AnimatedSprite& sprite)
    {
        sprite.pose.frame = 0;
        const bool second_bank = sprite.alt_bank || (sprite.flags & SpriteSheet::ANIM_DEDICATED_IDLE_FRAMES);
        SetFacingPose(sprite, second_bank ? IDLE_ANIMATION_ALT : IDLE_ANIMATION, sprite.facing);
    }

    // CheckAnimActionChanged: a different action from the last frame's marks the pose as new (its
    // $FFFF fix-up only matters for the pick-up pose)
    bool ActionChanged(AnimatedSprite& sprite, uint16_t previous)
    {
        if (sprite.action == previous)
        {
            return false;
        }
        sprite.frame_dirty = true;
        return true;
    }

    // LoadIdleAnimFrame: the idle cycle (_idleCycle): the count goes up by the speed (1 for none),
    // rounded down to a multiple of it (as a byte), and once it has passed $3F it goes back to its low
    // 6 bits and the frame flips between 0 and 1 (frame 3 goes to 0, as the game toggles its bit 2). A
    // speed of 1 so flips every 65 frames, 2 every 33, 4 every 17, 8 every 9. A sprite with one idle
    // frame resets to it when its action changes, unless it keeps to one orientation.
    void Idle(AnimatedSprite& sprite, uint16_t previous)
    {
        if (sprite_frame::HasIdleCycle(sprite.flags))
        {
            const uint8_t step = sprite.speed != 0 ? sprite.speed : 1;
            const uint8_t phase = sprite.phase;
            sprite.phase = static_cast<uint8_t>((phase + step) & static_cast<uint8_t>(-step));
            if (phase > IDLE_PHASE_MASK)
            {
                sprite.phase = static_cast<uint8_t>(phase & IDLE_PHASE_MASK);
                sprite.pose.frame = (sprite.pose.frame + 1) & 1;
                sprite.frame_dirty = true;
            }
            return;
        }
        if (!sprite.no_rotate && ActionChanged(sprite, previous))
        {
            ResetFrame(sprite);
        }
    }

    // _pickupFrame (:149-170; a ninja's stance): unless it keeps to one orientation, PrevAction
    // cleared, and as the action changes from PrevAction as it was ($FFFF read as 0), the pick-up pose
    // for its facing at the frame PrevAction's carry and attack bits give ((bits - $40) >> 4 as
    // AnimationFrame), or with none the idle pose's frame 0 (the second bank's for CF_ALT_ANIM_BANK)
    void PickUp(AnimatedSprite& sprite, uint16_t previous)
    {
        if (sprite.no_rotate)
        {
            return;
        }
        sprite.previous = 0;
        if (!ActionChanged(sprite, previous))
        {
            return;
        }
        const uint16_t bits = previous == ACTION_NONE ? uint16_t{0} : static_cast<uint16_t>(previous & PICKUP_POSE_MASK);
        if (bits == 0)
        {
            sprite.pose.frame = 0;
            SetFacingPose(sprite, sprite.alt_bank ? IDLE_ANIMATION_ALT : IDLE_ANIMATION, sprite.facing);
            return;
        }
        sprite.pose.frame = static_cast<std::size_t>((bits - PICKUP_POSE_FIRST) >> 6);
        SetFacingPose(sprite, (sprite.flags & SpriteSheet::ANIM_DEDICATED_IDLE_FRAMES) ? PICKUP_ANIMATION_ALT : PICKUP_ANIMATION,
                      sprite.facing);
    }

    // LoadDamageAnimFrame: a sprite with damage frames, as the action changes: frame 0 of the damage
    // pose for its facing
    void Damage(AnimatedSprite& sprite, uint16_t previous)
    {
        if ((sprite.flags & SpriteSheet::ANIM_DEDICATED_DAMAGE_FRAMES) && ActionChanged(sprite, previous))
        {
            sprite.pose.frame = 0;
            SetRotatedPose(sprite.pose, (sprite.flags & SpriteSheet::ANIM_DEDICATED_JUMP_FRAMES) ? DAMAGE_ANIMATION_ALT : DAMAGE_ANIMATION,
                           ShownFacing(sprite));
        }
    }

    // LoadAttackAnimFrame (:308-337), as the action changes: the attack pose for its facing, its frame
    // the attack's number less 1
    void Attack(AnimatedSprite& sprite, uint16_t previous)
    {
        if (ActionChanged(sprite, previous))
        {
            sprite.pose.frame = static_cast<std::size_t>(((sprite.action & ACT_ATTACK_MASK) - ACT_ATTACK1) >> 8);
            SetRotatedPose(sprite.pose, (sprite.flags & SpriteSheet::ANIM_FULL_ANIMATIONS) ? ATTACK_ANIMATION_FULL : ATTACK_ANIMATION,
                           ShownFacing(sprite));
        }
    }

    // LoadJumpAnimFrame: the jump pose, frame 0, for its facing, as it starts to fall or jump; a sprite
    // with no jump frames goes on as idle
    void Jump(AnimatedSprite& sprite, uint16_t previous)
    {
        if (!(sprite.flags & SpriteSheet::ANIM_DEDICATED_JUMP_FRAMES))
        {
            Idle(sprite, previous);
        }
        else if (ActionChanged(sprite, previous))
        {
            sprite.pose.frame = 0;
            SetRotatedPose(sprite.pose, (sprite.flags & SpriteSheet::ANIM_FULL_ANIMATIONS) ? JUMP_ANIMATION_FULL : JUMP_ANIMATION,
                           ShownFacing(sprite));
        }
    }

    // LoadWalkAnimFrame (:197-301): a step of the walk cycle
    void Walk(AnimatedSprite& sprite, uint16_t previous)
    {
        std::size_t first = 0;
        uint8_t frames = 0;
        uint8_t step = 0;
        if (sprite.flags & SpriteSheet::ANIM_FULL_ANIMATIONS)
        {
            // _walk8 (:228-243): eight frames, at twice its speed
            first = WALK_ANIMATION_FULL;
            frames = WALK_FRAMES_FULL;
            step = static_cast<uint8_t>(sprite.speed * 2);
            if (step == 0)
            {
                step = WALK_STEP_FULL;
            }
        }
        else
        {
            // _walk2 (:294-301), _walk4 (:245-251), then _walkTick (:259-264)
            const bool two = sprite.flags & SpriteSheet::ANIM_TWO_WALK_FRAMES;
            frames = two ? WALK_FRAMES_TWO : WALK_FRAMES_FOUR;
            first = sprite.alt_bank ? (two ? WALK_ANIMATION_TWO_ALT : WALK_ANIMATION_ALT) : 0;
            step = sprite.speed != 0 ? sprite.speed : WALK_STEP;
        }
        // A new direction starts the cycle's count over (_walkPhase, :253-257)
        if ((previous & ACT_WALK_MASK) != (sprite.action & ACT_WALK_MASK))
        {
            sprite.phase = WALK_PHASE_START;
        }
        // _walkAdv (:266-286): the count goes up by the step (down, walking backwards), rounded down to
        // a multiple of it (as a byte); once it has passed 7 it goes back to its low 3 bits and the
        // frame steps on (on, either way)
        const uint8_t phase = sprite.phase;
        const uint8_t next = sprite.walk_backwards ? static_cast<uint8_t>(phase - step) : static_cast<uint8_t>(phase + step);
        sprite.phase = static_cast<uint8_t>(next & static_cast<uint8_t>(-step));
        if (phase > WALK_PHASE_MASK)
        {
            sprite.phase = static_cast<uint8_t>(phase & WALK_PHASE_MASK);
            sprite.pose.frame = static_cast<std::size_t>(((sprite.pose.frame * 4 + 4) & frames) / 4);
            sprite.frame_dirty = true;
        }
        SetFacingPose(sprite, first, ShownFacing(sprite));
    }
}

void sprite_frame::Update(AnimatedSprite& sprite, uint8_t hurt_flicker_mask)
{
    const uint16_t previous = sprite.previous;
    const uint16_t action = sprite.action;
    sprite.previous = action;
    // A hurt one without a hit effect showing flickers (bchg #IF_NO_DRAW)
    if (sprite.hurt && (sprite.render_flags & hurt_flicker_mask) == 0)
    {
        sprite.no_draw = !sprite.no_draw;
    }
    // _chkAnim: AnimCtrl's low bits 0 (Mir's hover), the pose as it stands, its mark cleared
    // (_clrForce), its cycles' count untouched
    if (!sprite.animates)
    {
        sprite.frame_dirty = false;
        return;
    }
    if ((sprite.flags & SpriteSheet::ANIM_DEDICATED_DAMAGE_FRAMES) && (action & ACT_DAMAGE))
    {
        Damage(sprite, previous); // Before the reset
    }
    else if (sprite.frame_dirty)
    {
        ResetFrame(sprite);
    }
    else if ((action & 0xFF) == PICKUP_ACTION)
    {
        PickUp(sprite, previous);
    }
    else if (action == 0)
    {
        Idle(sprite, previous);
    }
    else if (sprite.no_rotate)
    {
        // Keeps its pose, its idle cycle paused
    }
    else if (action & ACT_DAMAGE)
    {
        Damage(sprite, previous); // (None: its flags have no damage frames, so its pose stays)
    }
    else if (action & ACT_ATTACK_MASK)
    {
        Attack(sprite, previous);
    }
    else if (action & ACT_AIR_MASK)
    {
        Jump(sprite, previous);
    }
    else if (action & ACT_WALK_MASK)
    {
        Walk(sprite, previous);
    }
}
