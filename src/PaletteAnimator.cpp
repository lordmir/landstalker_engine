#include "PaletteAnimator.h"

void PaletteAnimator::Reset(const RoomGraphics& room)
{
    base = room.palette;
    current = base;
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
    return changed;
}
