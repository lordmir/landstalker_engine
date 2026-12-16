#include "PlayerAnimation.h"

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

void PlayerAnimation::Stand(Facing facing)
{
    frame = 0;
    pose.animation = facing == Facing::SOUTH_EAST || facing == Facing::SOUTH_WEST ? 1 : 0;
    pose.frame = 0;
    pose.hflip = facing == Facing::SOUTH_EAST || facing == Facing::NORTH_WEST;
}

void PlayerAnimation::OnTick(uint16_t action, int speed, Facing facing)
{
    const uint16_t previous = previous_action;
    previous_action = action;
    if (action == 0)
    {
        Stand(facing);
        return;
    }
    const bool towards_camera = facing == Facing::SOUTH_EAST || facing == Facing::SOUTH_WEST;
    if (action & (JUMP | FALL))
    {
        // In the air, which outranks walking (PlayerJump): animation 8 facing away from the camera,
        // 9 towards it, mirrored as standing is; frame 0 going up, 1 coming down (and landing).
        // The jump's frame is the walk's too, and the phase restarts: walking on after landing
        // steps on from it at once.
        frame = (action & FALL) ? 1 : 0;
        phase = 0;
        pose.animation = towards_camera ? 9 : 8;
        pose.frame = frame;
        pose.hflip = facing == Facing::SOUTH_EAST || facing == Facing::NORTH_WEST;
        return;
    }
    if ((action & WALK_MASK) == 0)
    {
        // Something else the game animates (attacking, climbing...): not done yet
        return;
    }
    // A change of direction starts the step at once
    if ((previous & WALK_MASK) != (action & WALK_MASK))
    {
        phase = 0;
    }
    // The phase counts up by the speed (2 when it's 0), rounded down to a multiple of it, in a
    // byte; the frame steps when it was a multiple of 8: every 4 frames at walking speed
    const uint8_t step = static_cast<uint8_t>(speed) != 0 ? static_cast<uint8_t>(speed) : 2;
    const uint8_t old_phase = phase;
    phase = static_cast<uint8_t>((phase + step) & static_cast<uint8_t>(-step));
    if ((old_phase & 7) == 0)
    {
        frame = (frame + 1) & 7;
    }
    // Walking: animation 2 facing away from the camera, 3 towards it, mirrored as standing is
    pose.animation = towards_camera ? 3 : 2;
    pose.frame = frame;
    pose.hflip = facing == Facing::SOUTH_EAST || facing == Facing::NORTH_WEST;
}

const SpritePose& PlayerAnimation::GetPose() const
{
    return pose;
}

uint16_t PlayerAnimation::GetPreviousAction() const
{
    return previous_action;
}

std::optional<SheetFrame> ChooseSheetFrame(const SpriteSheet& sheet, const SpritePose& pose)
{
    const auto& animations = sheet.animations;
    const auto valid = [&sheet](std::size_t index) { return index < sheet.frames.size(); };
    if (pose.animation < animations.size() && !animations[pose.animation].empty())
    {
        const auto& animation = animations[pose.animation];
        if (pose.frame < animation.size() && valid(animation[pose.frame]))
        {
            return SheetFrame{animation[pose.frame], true};
        }
        if (pose.frame >= animation.size() && valid(animation[pose.frame % animation.size()]))
        {
            return SheetFrame{animation[pose.frame % animation.size()], false};
        }
    }
    for (const std::size_t standing : {pose.animation & 1, std::size_t{0}, std::size_t{1}})
    {
        if (standing < animations.size() && !animations[standing].empty() && valid(animations[standing].front()))
        {
            return SheetFrame{animations[standing].front(), false};
        }
    }
    return std::nullopt;
}
