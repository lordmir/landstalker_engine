#include "SpriteGraphics.h"

#include <stdexcept>

void AddFrames(SpriteSheet& sheet, const TileImages& images, const std::string& what)
{
    if (images.colours == ImageColours::SLOTS && images.own.Empty() && images.bpp > 4)
    {
        throw std::runtime_error(what + " isn't 4bpp");
    }
    if (sheet.frames.empty())
    {
        sheet.frame_width = images.width;
        sheet.frame_height = images.height;
        sheet.colours = images.colours;
    }
    else if (images.width != sheet.frame_width || images.height != sheet.frame_height)
    {
        throw std::runtime_error(what + " isn't the size of the others");
    }
    else if (images.colours != sheet.colours)
    {
        throw std::runtime_error(what + " isn't of the others' kind: all of them colours: rgb, or none");
    }
    if (const auto value = sheet.own.Conflict(images.own))
    {
        throw std::runtime_error(what + " gives own colour " + std::to_string(*value) + " another colour than the others");
    }
    sheet.own.Overlay(images.own);
    sheet.frames.insert(sheet.frames.end(), images.tiles.begin(), images.tiles.end());
    sheet.rgba.insert(sheet.rgba.end(), images.rgba.begin(), images.rgba.end());
}

bool SpriteSheet::IsCompressed(const SpritePose& pose) const
{
    const auto frame = compressed_frames.empty() ? std::nullopt : ChooseSheetFrame(*this, pose);
    return frame && compressed_frames.count(static_cast<uint16_t>(frame->index)) != 0;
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
        // Past its end the game reads on into the frame lists after it, the sheet's next
        // animations' (SpriteAnimationFrames: each sprite's lists one after another, in its
        // animations' order)
        std::size_t past = pose.frame;
        for (std::size_t next = pose.animation; next + 1 < animations.size() && past >= animations[next].size(); ++next)
        {
            past -= animations[next].size();
            if (past < animations[next + 1].size() && valid(animations[next + 1][past]))
            {
                return SheetFrame{animations[next + 1][past], true};
            }
        }
        // Past the sheet's last (the next sprite's lists): a stand-in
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

GlobalPose ResolveGlobalPose(const SpriteSheetLookup& sheets, uint8_t graphic, const SpritePose& pose)
{
    const GlobalPose own{graphic, pose};
    if (!sheets)
    {
        return own;
    }
    // The animations left to pass, then the frames from the start of the list reached
    std::size_t animation = pose.animation;
    std::size_t frame = pose.frame;
    for (int id = graphic; id <= 0xFF; ++id)
    {
        const std::shared_ptr<const SpriteSheet> sheet = sheets(static_cast<uint8_t>(id));
        if (!sheet)
        {
            return own;
        }
        const auto& animations = sheet->animations;
        for (; animation < animations.size(); ++animation)
        {
            const auto& list = animations[animation];
            if (frame < list.size())
            {
                return list[frame] < sheet->frames.size() ? GlobalPose{static_cast<uint8_t>(id), {animation, frame, pose.hflip}} : own;
            }
            frame -= list.size();
        }
        animation -= animations.size();
    }
    return own;
}
