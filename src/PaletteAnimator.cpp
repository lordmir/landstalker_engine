#include "PaletteAnimator.h"

#include <utility>

void PaletteAnimator::Reset(const RoomGraphics& room)
{
    base = room.palette;
    current = base;
    active = base.words; // (CB12B)
    animations = room.palette_animations;
}

bool PaletteAnimator::OnTick(uint16_t frame_counter)
{
    bool changed = false;
    for (const auto& animation : animations)
    {
        const std::size_t count = animation.StepCount();
        if (animation.delay <= 0 || count == 0 || frame_counter % animation.delay != 0)
        {
            continue;
        }
        // (With the game's 8 steps every 16 frames, as the counter's bits 4-6: the same across its wrap)
        const std::size_t n = (frame_counter / animation.delay) % count;
        if (n < animation.steps.size())
        {
            const auto& step = animation.steps[n];
            for (std::size_t i = 0; i < animation.slots.size() && i < step.size(); ++i)
            {
                const int slot = animation.slots[i];
                if (slot >= 0 && slot < static_cast<int>(current.words.size()) && current.words[slot] != step[i])
                {
                    current.words[slot] = step[i];
                    changed = true;
                }
            }
        }
        if (n < animation.own_steps.size())
        {
            const auto& step = animation.own_steps[n];
            for (std::size_t i = 0; i < animation.own_slots.size() && i < step.size(); ++i)
            {
                const int slot = animation.own_slots[i];
                if (slot >= OwnColours::FIRST && slot <= OwnColours::LAST &&
                    (!current.own.Has(slot) || current.own.rgba[slot] != step[i]))
                {
                    current.own.Set(slot, step[i]);
                    changed = true;
                }
            }
        }
    }
    return changed;
}

bool PaletteAnimator::Restore()
{
    const bool changed = current != base;
    current = base;
    active = base.words; // (CB12B)
    return changed;
}

uint16_t PaletteAnimator::WriteCram(std::size_t slot, uint16_t colour)
{
    return std::exchange(current.words.at(slot), colour);
}

bool PaletteAnimator::SetBase(const PaletteLine& line)
{
    base = line;
    return Restore();
}

bool PaletteAnimator::Fill(uint16_t colour)
{
    const PaletteLine before = current;
    current.words.fill(colour);
    current.tone = FillTone(colour);
    const bool changed = current != before;
    active.fill(colour); // (CB12B)
    return changed;
}
