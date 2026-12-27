#include "PaletteAnimator.h"

#include <utility>

void PaletteAnimator::Reset(const RoomGraphics& room)
{
    base = room.palette;
    current = base;
    active = base; // (CB12B)
    animations = room.palette_animations;
}

bool PaletteAnimator::OnTick(uint16_t frame_counter)
{
    bool changed = false;
    for (const auto& animation : animations)
    {
        if (animation.delay <= 0 || animation.steps.empty() || frame_counter % animation.delay != 0)
        {
            continue;
        }
        // (With the game's 8 steps every 16 frames, as the counter's bits 4-6: the same across its wrap)
        const auto& step = animation.steps[(frame_counter / animation.delay) % animation.steps.size()];
        for (std::size_t i = 0; i < animation.slots.size() && i < step.size(); ++i)
        {
            const int slot = animation.slots[i];
            if (slot >= 0 && slot < static_cast<int>(current.size()) && current[slot] != step[i])
            {
                current[slot] = step[i];
                changed = true;
            }
        }
    }
    return changed;
}

bool PaletteAnimator::Restore()
{
    const bool changed = current != base;
    current = base;
    active = base; // (CB12B)
    return changed;
}

uint16_t PaletteAnimator::WriteCram(std::size_t slot, uint16_t colour)
{
    return std::exchange(current.at(slot), colour);
}

bool PaletteAnimator::SetBase(const std::array<uint16_t, 16>& colours)
{
    base = colours;
    return Restore();
}

bool PaletteAnimator::Fill(uint16_t colour)
{
    bool changed = false;
    for (uint16_t& c : current)
    {
        changed = changed || c != colour;
        c = colour;
    }
    active.fill(colour); // (CB12B)
    return changed;
}
