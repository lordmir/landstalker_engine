#include "PaletteOps.h"

uint16_t SubOne(uint16_t colour)
{
    uint16_t out = 0;
    for (int shift = 0; shift <= 8; shift += 4)
    {
        const int c = (colour >> shift) & 0xF;
        out = static_cast<uint16_t>(out | (std::max(c - 1, 0) << shift));
    }
    return out;
}

uint16_t AddOneBounded(uint16_t colour, uint16_t bound)
{
    uint16_t out = 0;
    for (int shift = 0; shift <= 8; shift += 4)
    {
        const int c = std::min((colour >> shift & 0xF) + 1, 0xE);
        out = static_cast<uint16_t>(out | (std::min(c, bound >> shift & 0xF) << shift));
    }
    return out;
}

uint16_t AddClampE(uint16_t colour, const ChannelSteps& step)
{
    uint16_t out = 0;
    for (int k = 0; k < 3; ++k)
    {
        const int c = std::clamp(((colour >> (4 * k)) & 0xF) + step[static_cast<std::size_t>(k)], 0, 0xE);
        out = static_cast<uint16_t>(out | (c << (4 * k)));
    }
    return out;
}

uint16_t SubToSaved(uint16_t colour, const ChannelSteps& step, uint16_t saved)
{
    uint16_t out = 0;
    for (int k = 0; k < 3; ++k)
    {
        const int c =
            std::max(std::clamp(((colour >> (4 * k)) & 0xF) - step[static_cast<std::size_t>(k)], 0, 0xF), (saved >> (4 * k)) & 0xF);
        out = static_cast<uint16_t>(out | (c << (4 * k)));
    }
    return out;
}

uint16_t EquipDimWord(uint16_t colour)
{
    // Blue down a step (not below 0); red and green from the high bits of each: ((colour & $FF) >> 3)
    // & $22
    const int blue = std::max(0, (colour & 0xE00) - 0x200);
    return static_cast<uint16_t>(blue | (((colour & 255) >> 3) & 0x22));
}

int CountSteps(std::span<const PaletteRun> runs)
{
    int steps = 0;
    for (const PaletteRun& run : runs)
    {
        steps += run.steps;
    }
    return steps;
}

int StepsOnFrame(std::span<const PaletteRun> runs, int frame)
{
    int steps = 0;
    for (const PaletteRun& run : runs)
    {
        if (frame < run.Frames())
        {
            return steps + (frame < 0 ? 0 : frame / (run.sleep + 1) + 1);
        }
        steps += run.steps;
        frame -= run.Frames();
    }
    return steps;
}

namespace
{
    // op on each of the runs' steps that is done and on the line
    template <class Op> void EachStep(std::span<const PaletteRun> runs, int steps, int line, Op op)
    {
        for (const PaletteRun& run : runs)
        {
            for (int step = 0; step < std::min(steps, run.steps) && (run.lines >> line & 1) != 0; ++step)
            {
                op(run);
            }
            steps -= run.steps;
        }
    }
}

std::array<uint16_t, 16> RunColours(const std::array<uint16_t, 16>& saved, std::span<const PaletteRun> runs, int steps, int line)
{
    std::array<uint16_t, 16> colours = saved;
    EachStep(runs, steps, line, [&](const PaletteRun& run) {
        for (std::size_t i = 1; i < 15; ++i)
        {
            colours[i] = run.settle ? SubToSaved(colours[i], run.step, saved[i]) : AddClampE(colours[i], run.step);
        }
    });
    return colours;
}

namespace
{
    template <class Op> LineTone EachRampWord(const LineTone& tone, Op op)
    {
        LineTone out = tone;
        for (std::size_t c = 0; c < out.ramp.size(); ++c)
        {
            out.ramp[c] = op(tone.ramp[c], c);
        }
        return out;
    }
}

LineTone NoMoneyTone(const LineTone& tone, bool darken, const LineTone& stash)
{
    return EachRampWord(tone, [&](uint16_t word, std::size_t c) { return darken ? SubOne(word) : AddOneBounded(word, stash.ramp[c]); });
}

LineTone RunTone(const LineTone& saved, std::span<const PaletteRun> runs, int steps, int line)
{
    LineTone tone = saved;
    EachStep(runs, steps, line, [&](const PaletteRun& run) {
        tone = run.settle ? SubToSavedTone(tone, run.step, saved) : AddClampETone(tone, run.step);
    });
    return tone;
}

PaletteLine RunLine(const PaletteLine& saved, std::span<const PaletteRun> runs, int steps, int line)
{
    return PaletteLine{RunColours(saved.words, runs, steps, line), saved.own, RunTone(saved.tone, runs, steps, line)};
}

PaletteLine NoMoneyStep(const PaletteLine& line, bool darken, const PaletteLine& stash)
{
    PaletteLine out = line;
    for (std::size_t i = 1; i < 15; ++i)
    {
        out.words[i] = darken ? SubOne(line.words[i]) : AddOneBounded(line.words[i], stash.words[i]);
    }
    out.tone = NoMoneyTone(line.tone, darken, stash.tone);
    return out;
}

LineTone AddClampETone(const LineTone& tone, const ChannelSteps& step)
{
    return EachRampWord(tone, [&](uint16_t word, std::size_t) { return AddClampE(word, step); });
}

LineTone SubToSavedTone(const LineTone& tone, const ChannelSteps& step, const LineTone& saved)
{
    return EachRampWord(tone, [&](uint16_t word, std::size_t c) { return SubToSaved(word, step, saved.ramp[c]); });
}

LineTone FillTone(uint16_t colour)
{
    LineTone tone;
    tone.ramp.fill(colour);
    tone.replaced = true;
    return tone;
}

LineTone EquipDimTone()
{
    return EachRampWord(LineTone{}, [](uint16_t word, std::size_t) { return EquipDimWord(word); });
}

namespace
{
    // A channel (shift: 24 red, 16 green, 8 blue) of a word's display colour
    int Channel(uint16_t word, int shift)
    {
        return static_cast<int>((GenesisToRgb(word) >> shift) & 0xFF);
    }

    uint32_t EachChannel(uint32_t rgba, int (*map)(int v, int shift, const void* data), const void* data)
    {
        uint32_t out = AlphaOf(rgba);
        for (const int shift : {24, 16, 8})
        {
            out |= static_cast<uint32_t>(std::clamp(map(static_cast<int>((rgba >> shift) & 0xFF), shift, data), 0, 255)) << shift;
        }
        return out;
    }
}

uint32_t ToneRgb(uint32_t rgba, const LineTone& tone)
{
    if (tone.Identity())
    {
        return rgba;
    }
    return EachChannel(
        rgba,
        [](int v, int shift, const void* data) {
            const LineTone& tone = *static_cast<const LineTone*>(data);
            const int c = std::min((v + COLOUR_STEP / 2) / COLOUR_STEP, 7);
            const int residual = v - COLOUR_STEP * c;
            const int d0 = COLOUR_STEP * c;
            const int shown = Channel(tone.ramp[static_cast<std::size_t>(c)], shift);
            if (tone.replaced)
            {
                return shown;
            }
            if (shown == d0)
            {
                return v;
            }
            if (shown == 0)
            {
                return 0;
            }
            if (shown == COLOUR_WHITE && COLOUR_WHITE > d0)
            {
                return COLOUR_WHITE;
            }
            return shown + residual;
        },
        &tone);
}

uint32_t ShadeRgb(uint32_t rgba, int level)
{
    if (level == 0)
    {
        return rgba;
    }
    return EachChannel(
        rgba,
        [](int v, int, const void* data) {
            const int k = *static_cast<const int*>(data);
            if (k > 0)
            {
                return k >= 7 ? 0 : std::max(v - k * COLOUR_STEP, 0);
            }
            return -k >= 7 ? std::max(v, COLOUR_WHITE) : std::min(v - k * COLOUR_STEP, std::max(v, COLOUR_WHITE));
        },
        &level);
}

uint32_t BrightenRgb(uint32_t rgba, int steps)
{
    return ShadeRgb(rgba, -steps);
}

LineTone EffectTone(const VisualEffect& effect, VisualEffect::Line line)
{
    return EachRampWord(LineTone{}, [&](uint16_t word, std::size_t) { return effect.Colour(word, line); });
}

uint32_t EffectRgb(const VisualEffect& effect, uint32_t rgba, VisualEffect::Line line)
{
    if (effect.MixesChannels(line))
    {
        // The grey and white flashes (their dim and brightness first, inside Colour)
        return (GenesisToRgb(effect.Colour(NearestWord(rgba), line)) & 0xFFFFFF00u) | AlphaOf(rgba);
    }
    return ToneRgb(rgba, EffectTone(effect, line));
}

uint32_t GreyRgb(uint32_t rgba)
{
    static const VisualEffect GREY = VisualEffect::WithColours(VisualEffect::Id::BLACK, 0, 0, 1);
    return EffectRgb(GREY, rgba, VisualEffect::Line::OTHER);
}

uint32_t ShowOwn(uint32_t rgba, const LineTone& tone, int level, bool shaded, const VisualEffect& effect, VisualEffect::Line line)
{
    uint32_t shown = ToneRgb(rgba, tone);
    if (shaded)
    {
        shown = ShadeRgb(shown, level);
    }
    return EffectRgb(effect, shown, line);
}

ToneLut MakeToneLut(const LineTone& tone, int level, bool shaded, const VisualEffect& effect, VisualEffect::Line line)
{
    ToneLut lut;
    for (int v = 0; v < 256; ++v)
    {
        const auto value = static_cast<uint8_t>(v);
        const uint32_t shown = ShowOwn(Rgba(value, value, value), tone, level, shaded, effect, line);
        lut.red[static_cast<std::size_t>(v)] = RedOf(shown);
        lut.green[static_cast<std::size_t>(v)] = GreenOf(shown);
        lut.blue[static_cast<std::size_t>(v)] = BlueOf(shown);
    }
    return lut;
}
