#include "dialogue/SpellBookEffect.h"

#include <cstddef>

namespace D = Landstalker::Dialogue;

namespace dialogue
{
namespace
{
    bool LinesShown(int64_t lines, const char* what, std::string& why)
    {
        if ((lines & ~static_cast<int64_t>(FLASH_LINES)) == 0)
        {
            return true;
        }
        why = std::string(what) + " flashes palette line 1 or 3, which the engine doesn't show";
        return false;
    }

    PaletteRun MakeRun(const auto& step, int64_t steps, int64_t sleep, int64_t lines, bool settle)
    {
        return {{static_cast<int>(step.red), static_cast<int>(step.green), static_cast<int>(step.blue)}, static_cast<int>(steps),
                static_cast<int>(sleep), static_cast<int>(lines), settle};
    }

    int16_t Low(int64_t value) { return static_cast<int16_t>(static_cast<uint16_t>(value)); }
    int32_t Long(int64_t value) { return static_cast<int32_t>(static_cast<uint32_t>(value)); }

    // _buildWaveTable's d1-d6: words and longs, wrapping as the registers do
    struct WaveRegisters
    {
        int16_t phase = 0, step = 0, step_growth = 0;
        int32_t amplitude = 0, amplitude_step = 0, amplitude_growth = 0;
    };
}

std::optional<std::vector<PaletteRun>> MakeCureRuns(const D::CurePalette& rules, std::string& why)
{
    if (const auto problem = D::CurePaletteProblem(rules))
    {
        why = *problem;
        return std::nullopt;
    }
    if (!LinesShown(rules.lines, "CurePalette", why))
    {
        return std::nullopt;
    }
    return std::vector<PaletteRun>{MakeRun(rules.first, rules.steps, rules.sleep, rules.lines, false),
                                   MakeRun(rules.second, rules.steps, rules.sleep, rules.lines, false),
                                   MakeRun(rules.settle, rules.steps, rules.sleep, rules.lines, true)};
}

std::optional<SpellBookEffect> SpellBookEffect::Make(const D::SpellBook& rules, const SineTable& sine, std::string& why)
{
    if (const auto problem = D::SpellBookProblem(rules))
    {
        why = *problem;
        return std::nullopt;
    }
    if (!LinesShown(rules.pulse.lines | rules.settle.lines, "SpellBook", why))
    {
        return std::nullopt;
    }
    SpellBookEffect effect;
    effect.runs = {MakeRun(rules.pulse, rules.pulse.steps, rules.pulse.sleep, rules.pulse.lines, false),
                   MakeRun(rules.settle, rules.settle.steps, rules.settle.sleep, rules.settle.lines, true)};
    effect.ripple_frame = 1 + effect.runs[0].Frames();
    effect.settle_frame = effect.ripple_frame + static_cast<int>(rules.frames);
    effect.first_line = static_cast<int>(rules.first_row);
    effect.rows = static_cast<int>(rules.rows);
    effect.shift = static_cast<int>(rules.shift);
    effect.buffer.assign(static_cast<std::size_t>(rules.clear), 0);
    // _buildWaveTable twice: ext.l d4-d6, then count + 1 entries each
    WaveRegisters d{Low(rules.first.phase), Low(rules.first.step), Low(rules.first.step_growth), Low(rules.first.amplitude),
                    Low(rules.first.amplitude_step), Low(rules.first.amplitude_growth)};
    std::size_t at = static_cast<std::size_t>(rules.wave);
    const auto build = [&](int64_t count) {
        d.amplitude = Low(d.amplitude);
        d.amplitude_step = Low(d.amplitude_step);
        d.amplitude_growth = Low(d.amplitude_growth);
        for (int64_t entry = 0; entry <= count; ++entry)
        {
            const int value = sine.Sine(sine.Sine(d.phase >> 8));
            effect.buffer[at++] = Low((value * Low(d.amplitude)) >> 8);
            d.phase = Low(int64_t{d.phase} + d.step);
            d.step = Low(int64_t{d.step} + d.step_growth);
            d.amplitude = Long(int64_t{d.amplitude} + d.amplitude_step);
            d.amplitude_step = Long(int64_t{d.amplitude_step} + d.amplitude_growth);
        }
    };
    build(rules.first.count);
    d.amplitude_step = Low(rules.second_amplitude_step); // movem.w (a1)+,d5/d7
    build(rules.second_count);
    return effect;
}

int SpellBookEffect::Steps(int frame) const
{
    if (frame < settle_frame)
    {
        return StepsOnFrame({runs.data(), 1}, frame - 1);
    }
    return runs[0].steps + StepsOnFrame({runs.data() + 1, 1}, frame - settle_frame);
}

std::array<uint16_t, 16> SpellBookEffect::Colours(int frame, int line, const std::array<uint16_t, 16>& saved) const
{
    return frame >= RestoreFrame() ? saved : RunColours(saved, runs, Steps(frame), line);
}

std::span<const int16_t> SpellBookEffect::Rows(int frame) const
{
    if (!Rippling(frame))
    {
        return {};
    }
    return std::span<const int16_t>(buffer).subspan(static_cast<std::size_t>(frame - ripple_frame), static_cast<std::size_t>(rows));
}

int16_t SpellBookEffect::Word(int frame, int line) const
{
    const int at = frame - ripple_frame + line - first_line;
    return Rippling(frame) && at >= 0 && at < static_cast<int>(buffer.size()) ? buffer[static_cast<std::size_t>(at)] : int16_t{0};
}

std::vector<float> ScreenWave::Offsets(int anchor_row, int rows) const
{
    constexpr int SCREEN_ANCHOR_Y = 104;
    std::vector<float> offsets;
    for (int row = 0; row < rows; ++row)
    {
        offsets.push_back(Offset(SCREEN_ANCHOR_Y + row - anchor_row));
    }
    return offsets;
}
} // namespace dialogue
