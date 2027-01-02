#include "screens/Fade.h"

#include <algorithm>
#include <cstdlib>

namespace screens
{
namespace
{
    // DarkenColour and BrightenColour: each channel down or up by the brightness (the blue's, 4 and 8
    // bits lower for green and red), and at limit's once it passes either end of its 3 bits
    uint16_t MoveChannels(uint16_t colour, uint16_t brightness, bool up, uint16_t limit)
    {
        int moved = 0;
        for (const int shift : {8, 4, 0})
        {
            const int by = brightness >> (8 - shift);
            const int channel = colour & 0xE << shift;
            const int value = (up ? channel + by : channel - by) & 0x1E << shift;
            moved |= value < 0x10 << shift ? value : limit & 0xE << shift;
        }
        return static_cast<uint16_t>(moved);
    }
}

Brightness Brightness::ToBlack(const FadeRules& rules)
{
    return {static_cast<uint16_t>(rules.brightness_start), static_cast<uint16_t>(rules.brightness_step)};
}

Brightness Brightness::FromBlack(const FadeRules& rules, int steps)
{
    return {static_cast<uint16_t>(steps * rules.brightness_step), static_cast<uint16_t>(-rules.brightness_step)};
}

int Brightness::GetLevel() const
{
    // (A fade from black goes on past 0, to -step)
    const int signed_current = static_cast<int16_t>(current);
    return std::clamp((signed_current + LEVEL - 1) / LEVEL, 0, BLACK_LEVEL);
}

uint16_t DarkenColour(uint16_t colour, uint16_t brightness)
{
    return MoveChannels(colour, brightness, false, 0);
}

uint16_t ShadeWord(uint16_t colour, int level)
{
    const auto brightness = static_cast<uint16_t>(std::min(std::abs(level), BLACK_LEVEL) * Brightness::LEVEL);
    return level < 0 ? MoveChannels(colour, brightness, true, 0xEEE) : DarkenColour(colour, brightness);
}

void DarkenPalette(RamPalette& palette, Brightness& brightness, int last)
{
    const auto level = static_cast<int8_t>(brightness.GetLevel());
    for (std::size_t slot = 0; slot <= static_cast<std::size_t>(last); ++slot)
    {
        palette.active[slot] = DarkenColour(palette.base[slot], brightness.current);
        palette.level[slot] = level;
    }
    brightness.current = static_cast<uint16_t>(brightness.current + brightness.step);
}

Fade::Fade(const FadeRules& rules, const FadeRules::Fade& fade, FadeDir dir, bool parks, bool room)
    : fade(fade), brightness(dir == FadeDir::TO_BLACK ? Brightness::ToBlack(rules) : Brightness::FromBlack(rules, fade.steps)),
      dir(dir), parks(parks), room(room)
{
}

Fade Fade::Darkness(const FadeRules& rules, FadeDir dir, bool room)
{
    return Fade(rules, rules.darkness, dir, true, room);
}

Fade Fade::Black(const FadeRules& rules, FadeDir dir)
{
    return Fade(rules, rules.black, dir, false, false);
}

bool Fade::Step(ScreenHost& host, RamPalette& palette, uint16_t& d6)
{
    if (returned)
    {
        return false;
    }
    if (sleep > 0)
    {
        --sleep;
        return true;
    }
    d6 = static_cast<uint16_t>(fade.steps - step); // move.w #steps, then dbf
    if (step > fade.steps)
    {
        if (parks && dir == FadeDir::TO_BLACK)
        {
            host.Blank(true);
        }
        returned = true;
        return false;
    }
    if (step == 0 && parks && dir == FadeDir::FROM_BLACK)
    {
        host.Blank(false);
    }
    const int level = brightness.GetLevel();
    DarkenPalette(palette, brightness, fade.colours);
    if (room)
    {
        host.RoomFade(dir, level);
    }
    ++step;
    sleep = fade.wait; // Sleep waits for one frame more, this one
    return true;
}

SessionShade MakeSessionShade(const FadeRules& rules, int level, bool whole)
{
    return {level, whole || level < 0 ? PALETTE_SLOTS : rules.darkness.colours + 1};
}

} // namespace screens
