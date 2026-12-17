#include "VisualEffect.h"

#include <algorithm>
#include <cmath>

namespace
{
    int Sine(int angle)
    {
        return static_cast<int>(std::round(256 * std::sin((angle & 255) * 6.283185307179586 / 256)));
    }
}

int VisualEffect::BandEnd(int tick, int band)
{
    const int phase = std::max(tick - 24 + 6 * band, 0);
    const int row = phase * phase / 16;
    return row >= 183 ? 223 : row;
}

int VisualEffect::LineOffset(int y) const
{
    const int counter = (id == Id::TREE_OUT ? 255 : 127) - (frame - 1);
    const int amplitude = std::min(127, std::min(counter, 256 - counter));
    return (Sine(counter * 6 + y * 8) * amplitude) >> 10;
}

uint16_t VisualEffect::Colour(uint16_t colour) const
{
    if (brightness || dim)
    {
        int result = 0;
        for (int shift = 1; shift <= 9; shift += 4)
        {
            result |= std::clamp(std::max(0, ((colour >> shift) & 7) - dim) + brightness, 0, 7) << shift;
        }
        colour = static_cast<uint16_t>(result);
    }
    if (flash == 3)
    {
        // RedFlash shifts each byte separately. The remaining blue bit is below
        // the DAC precision and the shifted low byte never reaches bit 5.
        return colour & 14;
    }
    if (flash)
    {
        const int grey = ((colour & 14) + ((colour >> 4) & 14) + ((colour >> 8) & 14)) / 3;
        return ((flash == 2 ? ~grey : grey) & 14) * 0x111;
    }
    return colour;
}

uint16_t VisualEffect::StarColour(uint16_t colour) const
{
    // Kazalt writes its two cycling colours after applying the strobe.
    if (id == Id::NOLE_OUT || id == Id::ALT_OUT)
    {
        return brightness ? Colour(colour) : colour;
    }
    return Colour(colour);
}

int VisualEffect::Random(int range)
{
    return std::uniform_int_distribution<int>(0, range - 1)(rng);
}

void VisualEffect::Animate(int number)
{
    count = std::min(number, 40);
    for (int i = 0; i < count; ++i)
    {
        Star& star = stars[i];
        if (star.age >= 160)
        {
            star = {24 + Random(8), Random(256), 0, 3 + Random(2)};
        }
        star.radius = std::max(16, star.radius - 2);
        star.age += star.speed;
        const int a = (Sine(star.angle) * star.radius) >> 8;
        const int b = (Sine(star.angle + 64) * star.radius) >> 8;
        star.x = a - b + (id >= Id::ALT_OUT ? 16 : 0);
        star.y = ((a + b) >> 1) - star.age - (id >= Id::ALT_OUT ? 40 : 0);
    }
}

void VisualEffect::Start(Id effect)
{
    *this = VisualEffect{};
    id = effect;
    frame = 0;
    if (id == Id::NOLE_IN || id == Id::ALT_IN)
    {
        // Pre-roll the fountain before its first visible frame.
        for (int i = 0; i < 60; ++i)
        {
            Animate(40);
        }
    }
}

int VisualEffect::Tick()
{
    if (!Active())
    {
        return 0;
    }
    const bool incoming = id == Id::NOLE_IN || id == Id::ALT_IN;
    constexpr int lead = NOLE_LEAD;
    constexpr int tail = NOLE_TAIL_START;
    if (++frame > Duration(id))
    {
        *this = VisualEffect{};
        return 0;
    }
    const int f = frame - 1;
    if (id <= Id::PAD_ALT)
    {
        return f == 0 ? 0x4D : 0;
    }
    if (Waves())
    {
        brightness = id == Id::TREE_OUT ? -std::clamp((f - 95) / 4, 0, 7) :
                                          std::min(0, (f + 1) / 4 - 7);
    }
    else if (id <= Id::RED)
    {
        flash = static_cast<int>(id) - static_cast<int>(Id::BLACK) + 1;
    }
    else if (incoming)
    {
        Animate(f <= 300 ? 40 : 0);
        dim = f <= tail ? 3 : 2 - (f - tail - 1) / 19;
        brightness = std::max(0, 7 - (f + 1) / 4);
    }
    else if (f < lead)
    {
        dim = std::clamp((f - 41) / 19, 0, 3);
    }
    else
    {
        const int t = f - lead;
        const int timer = t + std::max(0, t - 419);
        Animate(timer < 60 ? 0 : 1 + (t - 60) / 8);
        cycle = (timer >> 2) & 7;
        // CMP timer,threshold followed by BCS branches to whitening when timer > threshold.
        if (timer <= 0x23A)
        {
            flash = timer >= 0x172 && (timer & 15) < 4 ? 2 : 0;
            return (timer & 30) == 0 ? 0x6B : 0;
        }
        flash = 0;
        const int elapsed = t - 495;
        brightness = std::min(7, (elapsed + 1) / 4);
        return elapsed == 0 ? 0x4D : 0;
    }
    return 0;
}
