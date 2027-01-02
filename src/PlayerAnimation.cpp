#include "PlayerAnimation.h"

#include <array>

uint16_t PlayerAnimation::GetWalkAction(Facing facing)
{
    switch (facing)
    {
    case Facing::NORTH_EAST: return WALK_NE;
    case Facing::SOUTH_EAST: return WALK_SE;
    case Facing::SOUTH_WEST: return WALK_SW;
    case Facing::NORTH_WEST: return WALK_NW;
    }
    return 0;
}

void PlayerAnimation::Reset(Facing facing)
{
    previous_action = 0;
    phase = 0;
    Stand(facing);
}

void PlayerAnimation::SetIdlePose(Facing facing)
{
    Stand(facing);
}

void PlayerAnimation::SetPose(std::size_t animation_index, std::size_t animation_frame)
{
    // move.w d0,AnimationIndex; move.w #n,AnimationFrame (TileSource's TS_HFLIP untouched)
    pose.animation = animation_index;
    pose.frame = animation_frame;
    frame = static_cast<uint8_t>(animation_frame);
}

void PlayerAnimation::Stand(Facing facing)
{
    frame = 0;
    pose.animation = facing == Facing::SOUTH_EAST || facing == Facing::SOUTH_WEST ? 1 : 0;
    pose.frame = 0;
    pose.hflip = facing == Facing::SOUTH_EAST || facing == Facing::NORTH_WEST;
}

void PlayerAnimation::SetFrame(const SpritePose& shown, uint8_t anim_phase, uint16_t previous)
{
    pose = shown;
    frame = static_cast<uint8_t>(shown.frame);
    phase = anim_phase;
    previous_action = previous;
}

bool PlayerAnimation::OnTick(uint16_t action, int speed, Facing facing, bool walk_backwards, bool frozen)
{
    const uint16_t previous = previous_action;
    previous_action = action;
    if (frozen)
    {
        return false;
    }
    const bool changed = action != previous; // _markFrameDirty
    if (action == 0)
    {
        Stand(facing);
        return changed;
    }
    const bool towards_camera = facing == Facing::SOUTH_EAST || facing == Facing::SOUTH_WEST;
    if (action & DAMAGE)
    {
        // Taking a hit, which outranks everything (PlayerTakeDamage): the walk's frame back to its
        // first (clr.w AnimationFrame), its phase kept; the away animation facing NE, mirrored NW,
        // the towards one facing SW, mirrored SE
        frame = 0;
        pose.animation = towards_camera ? damage_towards : damage_away;
        pose.frame = 0;
        pose.hflip = facing == Facing::SOUTH_EAST || facing == Facing::NORTH_WEST;
        return changed;
    }
    if (action & ATTACK_MASK)
    {
        Attack(action & ATTACK_MASK, facing);
        return changed;
    }
    if (action & (JUMP | FALL))
    {
        // In the air, which outranks walking (PlayerJump): animation 8 facing away from the camera,
        // 9 towards it, mirrored as standing is; frame 0 going up, 1 coming down (and landing).
        // The jump's frame is the walk's too, and the phase restarts: walking on after landing
        // steps on from it at once.
        // Carrying (the carry bits, PlayerJump's andi.b #$C0): both bits, animation 10 or 11, its
        // frame as the jump's; one, 12 or 13, frame 0 with $80 and 1 with $40
        frame = (action & FALL) ? 1 : 0;
        phase = 0;
        pose.animation = towards_camera ? 9 : 8;
        const uint16_t carry = action & CARRY_MASK;
        if (carry == CARRY_BOTH)
        {
            pose.animation = towards_camera ? 11 : 10;
        }
        else if (carry != 0)
        {
            frame = carry == CARRY_HIGH ? 0 : 1;
            pose.animation = towards_camera ? 13 : 12;
        }
        pose.frame = frame;
        pose.hflip = facing == Facing::SOUTH_EAST || facing == Facing::NORTH_WEST;
        return changed;
    }
    if ((action & WALK_MASK) == 0)
    {
        if (action & CARRY_MASK)
        {
            PickUp(action & CARRY_MASK, facing);
            return changed;
        }
        return (action & CLIMB) != 0 && Climb(facing);
    }
    // A change of direction starts the step at once
    if ((previous & WALK_MASK) != (action & WALK_MASK))
    {
        phase = 0;
    }
    // The phase counts up by the speed (2 when it's 0), rounded down to a multiple of it, in a
    // byte; the frame steps when it was a multiple of 8: every 4 frames at walking speed, back a
    // frame walking backwards (PlayerMove, playeranim.asm:142-171)
    const uint8_t step = static_cast<uint8_t>(speed) != 0 ? static_cast<uint8_t>(speed) : 2;
    const uint8_t old_phase = phase;
    phase = static_cast<uint8_t>((phase + step) & static_cast<uint8_t>(-step));
    const bool stepped = (old_phase & 7) == 0;
    if (stepped)
    {
        frame = (frame + (walk_backwards ? 7 : 1)) & 7;
    }
    // Walking: animation 2 facing away from the camera, 3 towards it, mirrored as standing is; and
    // walking backwards, as if they faced the other way (eori.b #DIR_FLIP, :173-177)
    const Facing shown = walk_backwards ? static_cast<Facing>((static_cast<int>(facing) + 2) & 3) : facing;
    const bool shown_towards_camera = shown == Facing::SOUTH_EAST || shown == Facing::SOUTH_WEST;
    pose.animation = shown_towards_camera ? 3 : 2;
    // Carrying, before the throw (the carry bits, g_CarryPhase below the hold): 6 or 7
    if ((action & CARRY_MASK) && carry_phase < carry_walk_end)
    {
        pose.animation = shown_towards_camera ? 7 : 6;
    }
    pose.frame = frame;
    pose.hflip = shown == Facing::SOUTH_EAST || shown == Facing::NORTH_WEST;
    return stepped;
}

void PlayerAnimation::SetAttackPose(const AttackPose& pose)
{
    attack_pose = pose;
}

void PlayerAnimation::Attack(uint16_t attack, Facing facing)
{
    // Swinging, which outranks jumping (PlayerAttack): ACT_ATTACK1's frame, 2's, 3's, and any other
    // attack's the fourth (cmpi.w #$100... / beq); the away animation facing NE, mirrored NW, the
    // towards one facing SW, mirrored SE. The walk's frame is the attack's (AnimationFrame), its
    // phase kept: walking on steps on from it.
    const std::size_t part = attack == ATTACK1 ? 0 : attack == ATTACK2 ? 1 : attack == ATTACK3 ? 2 : 3;
    const std::size_t shown = attack_pose.frames[part];
    frame = static_cast<uint8_t>(shown & 7);
    pose.animation = facing == Facing::SOUTH_EAST || facing == Facing::SOUTH_WEST ? attack_pose.towards : attack_pose.away;
    pose.frame = shown;
    pose.hflip = facing == Facing::SOUTH_EAST || facing == Facing::NORTH_WEST;
}

void PlayerAnimation::PickUp(uint16_t carry, Facing facing)
{
    // Standing with the carry bits (PlayerPickUp, playeranim.asm:76-110): frame 0 with both, 1
    // with $80, 2 with $40; animation 4 facing NE (NW mirrored), 5 facing SW (SE mirrored). The
    // phase is kept.
    frame = carry == CARRY_BOTH ? 0 : carry == CARRY_HIGH ? 1 : 2;
    pose.animation = facing == Facing::SOUTH_EAST || facing == Facing::SOUTH_WEST ? 5 : 4;
    pose.frame = frame;
    pose.hflip = facing == Facing::SOUTH_EAST || facing == Facing::NORTH_WEST;
}

bool PlayerAnimation::Climb(Facing facing)
{
    // On a ladder, which comes after everything else (PlayerClimb): animation 16, mirrored as
    // standing is, and a step of the climb every 4 frames, its frames going 0, 1, 0, 2. Between
    // them the frame stays as it was, so a grab from the air keeps the jump's frame until then.
    // (After a step off the top the walk steps on from it.)
    constexpr std::array<uint8_t, 4> CLIMB_FRAMES{0, 1, 0, 2};
    pose.animation = 16;
    pose.hflip = facing == Facing::SOUTH_EAST || facing == Facing::NORTH_WEST;
    const bool stepped = (phase & 3) == 0;
    if (stepped)
    {
        frame = CLIMB_FRAMES[(phase >> 2) & 3];
    }
    pose.frame = frame;
    return stepped;
}

void PlayerAnimation::StartClimb()
{
    // The phase's first step makes it 0, the first frame of the climb
    frame = 0;
    pose.frame = 0; // (AnimationFrame is the one word: seen where nothing poses them after, in a form)
    phase = 0xFF;
}

void PlayerAnimation::ClimbStep()
{
    phase = static_cast<uint8_t>(phase + 1);
}

const SpritePose& PlayerAnimation::GetPose() const
{
    return pose;
}

uint16_t PlayerAnimation::GetPreviousAction() const
{
    return previous_action;
}
