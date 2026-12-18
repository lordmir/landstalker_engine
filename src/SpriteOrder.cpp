#include "SpriteOrder.h"

#include <algorithm>
#include <utility>

SpriteHitbox GetSpriteHitbox(const EntityPosition& position, int size)
{
    // Centre: the cell times 16 plus the position in it. Then the box's sides, each size - 1 from it.
    const auto centre_x = static_cast<uint16_t>(position.x * 16 + position.sub_x);
    const auto centre_y = static_cast<uint16_t>(position.y * 16 + position.sub_y);
    const auto half = static_cast<uint16_t>(size);
    SpriteHitbox box;
    box.x_start = static_cast<uint16_t>(centre_x - half + 1);
    box.x_end = static_cast<uint16_t>(box.x_start + half + half - 2);
    box.y_start = static_cast<uint16_t>(centre_y - half + 1);
    box.y_end = static_cast<uint16_t>(box.y_start + half + half - 2);
    box.z = static_cast<uint16_t>(position.z);
    return box;
}

void SortSpritesByDepth(std::vector<std::size_t>& front_first, const std::vector<SpriteHitbox>& boxes)
{
    // The game's list ends at 16 sprites (the player and 15 more), and is compared up to its end; the
    // same here for a list of any length. (The game also gives up on a sprite whose X is negative,
    // one taken out of the room; but those never get into the list.)
    const std::size_t count = front_first.size();
    for (std::size_t i = 0; i + 1 < count; ++i)
    {
        for (std::size_t j = i + 1; j < count; ++j)
        {
            // A is the sprite at i now: after a swap, the one swapped in
            const SpriteHitbox& a = boxes[front_first[i]];
            const SpriteHitbox& b = boxes[front_first[j]];
            bool swap = false;
            if (a.x_start >= b.x_end || a.y_start >= b.y_end)
            {
                swap = false; // A is nearer the camera than B, along x or y
            }
            else if (a.x_end <= b.x_start || a.y_end <= b.y_start)
            {
                swap = true; // B is nearer the camera than A
            }
            else
            {
                swap = a.z < b.z; // They overlap: the lower drawn behind
            }
            if (swap)
            {
                std::swap(front_first[i], front_first[j]);
            }
        }
    }

    // _riderOrderFix: p is a3's place, the platform the one there (d0)
    const auto stands_on_something = [&](std::size_t index) { return boxes[index].underneath >= 0; };
    std::size_t moves = count * count * count;
    for (std::size_t p = 0; p + 1 < count;)
    {
        // The first after it that stands on it (_roScan)
        const auto platform = static_cast<int>(front_first[p]);
        std::size_t rider = p + 1;
        while (rider < count && boxes[front_first[rider]].underneath != platform)
        {
            ++rider;
        }
        if (rider == count)
        {
            ++p; // _roNext
            continue;
        }
        // _roShift: the one at p to the rider's place, those after it up one; again while the one
        // come to p stands on nothing. The rider comes to p in time, so it ends.
        do
        {
            std::rotate(front_first.begin() + p, front_first.begin() + p + 1, front_first.begin() + rider + 1);
        } while (!stands_on_something(front_first[p]));
        if (moves-- == 0)
        {
            break;
        }
        // _roBack: p again
    }
}
