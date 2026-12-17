#include "TileAnimator.h"

#include <algorithm>

void TileAnimator::Reset(const RoomGraphics& room)
{
    slots.clear();
    frames.clear();
    for (const auto& animation : room.animations)
    {
        Slot slot;
        slot.delay = std::max(animation.delay, 1);
        slot.frame_count = std::max(animation.frame_count, 1);
        slots.push_back(slot);
        frames.push_back(0);
    }
}

bool TileAnimator::OnTick()
{
    bool changed = false;
    for (std::size_t i = 0; i < slots.size(); ++i)
    {
        Slot& slot = slots[i];
        // The frame changes on the delay'th frame it has shown for (the tick counts from 0)
        if (slot.tick + 1 < slot.delay)
        {
            ++slot.tick;
            continue;
        }
        slot.tick = 0;
        const int next = frames[i] + 1 < slot.frame_count ? frames[i] + 1 : 0;
        // (The game copies the frame over the tiles even when it's the same one: one frame only)
        changed = changed || next != frames[i];
        frames[i] = next;
    }
    return changed;
}

const std::vector<int>& TileAnimator::GetFrames() const
{
    return frames;
}
