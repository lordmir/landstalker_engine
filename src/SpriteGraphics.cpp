#include "SpriteGraphics.h"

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
