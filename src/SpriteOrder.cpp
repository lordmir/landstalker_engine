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

namespace
{
    // _overlapOrderFix's test (spriterender.asm:898-912), a at the earlier place and b at the later:
    // whether it swaps them. Unsigned 16-bit, in this order.
    bool SwapsPlaces(const SpriteHitbox& a, const SpriteHitbox& b)
    {
        if (a.x_start >= b.x_end || a.y_start >= b.y_end)
        {
            return false; // A is nearer the camera than B, along x or y (:898-903)
        }
        if (a.x_end <= b.x_start || a.y_end <= b.y_start)
        {
            return true; // B is nearer the camera than A (:904-909)
        }
        return a.z < b.z; // They overlap: the lower drawn behind (:910-912)
    }
}

bool IsDrawnInFront(std::size_t a, std::size_t b, const std::vector<SpriteHitbox>& boxes)
{
    // A rider in front of what it stands on (_riderOrderFix), whatever the boxes say
    if (boxes[a].underneath == static_cast<int>(b))
    {
        return true;
    }
    if (boxes[b].underneath == static_cast<int>(a))
    {
        return false;
    }
    return SwapsPlaces(boxes[b], boxes[a]) && !SwapsPlaces(boxes[a], boxes[b]);
}

std::vector<std::size_t> OrderWithUnlisted(const std::vector<std::size_t>& game_order, const std::vector<std::size_t>& all,
                                           const std::vector<SpriteHitbox>& boxes)
{
    // The order wanted where nothing says otherwise: a sort of them all, the places it gives the
    // game's sprites taken by those in the game's order
    std::vector<std::size_t> wanted = all;
    SortSpritesByDepth(wanted, boxes);
    std::vector<bool> is_game(boxes.size(), false);
    for (const std::size_t index : game_order)
    {
        is_game.at(index) = true;
    }
    auto next_game = game_order.begin();
    for (std::size_t& index : wanted)
    {
        if (is_game[index])
        {
            index = *next_game++;
        }
    }
    // What must be drawn in front of what: each of the game's in front of the next in its order,
    // and each pair with one of the others in it that IsDrawnInFront says (but not two of the
    // game's: its order decides those). Then from the front, each time the first in wanted that
    // has nothing left to be drawn in front of it.
    const std::size_t count = wanted.size();
    std::vector<std::vector<bool>> in_front(count, std::vector<bool>(count, false)); // [i][j]: wanted[i] before wanted[j]
    std::vector<std::size_t> place_of(boxes.size());
    for (std::size_t i = 0; i < count; ++i)
    {
        place_of[wanted[i]] = i;
    }
    for (std::size_t g = 1; g < game_order.size(); ++g)
    {
        in_front[place_of[game_order[g - 1]]][place_of[game_order[g]]] = true;
    }
    for (std::size_t i = 0; i < count; ++i)
    {
        for (std::size_t j = 0; j < count; ++j)
        {
            if (i != j && !(is_game[wanted[i]] && is_game[wanted[j]]) && IsDrawnInFront(wanted[i], wanted[j], boxes))
            {
                in_front[i][j] = true;
            }
        }
    }
    std::vector<std::size_t> waiting(count, 0); // How many not yet placed must be in front of each
    for (std::size_t i = 0; i < count; ++i)
    {
        for (std::size_t j = 0; j < count; ++j)
        {
            waiting[j] += in_front[i][j];
        }
    }
    std::vector<bool> placed(count, false);
    std::vector<std::size_t> order;
    order.reserve(count);
    std::size_t games_placed = 0;
    // Which of those not yet placed one not yet placed must be in front of, at one remove or more
    const auto reaches = [&](std::size_t from)
    {
        std::vector<bool> reached(count, false);
        std::vector<std::size_t> next{from};
        while (!next.empty())
        {
            const std::size_t i = next.back();
            next.pop_back();
            for (std::size_t j = 0; j < count; ++j)
            {
                if (in_front[i][j] && !placed[j] && !reached[j])
                {
                    reached[j] = true;
                    next.push_back(j);
                }
            }
        }
        return reached;
    };
    while (order.size() < count)
    {
        std::size_t pick = count;
        for (std::size_t i = 0; i < count && pick == count; ++i)
        {
            if (!placed[i] && waiting[i] == 0)
            {
                pick = i;
            }
        }
        if (pick == count)
        {
            // Every one left must be behind another left: they say one must be in front of another
            // and that one in front of it again (in a ring). The first that the game's order lets
            // come next whose every one left that must be in front of it is in a ring with it
            // (it must be in front of that one too, at one remove or more) breaks it: only pairs
            // in a ring go the wrong way round. (In a ring that nothing outside it must be in front of, every one
            // is such, the game's next among them if any.)
            for (std::size_t i = 0; i < count && pick == count; ++i)
            {
                if (placed[i] || (is_game[wanted[i]] && wanted[i] != game_order[games_placed]))
                {
                    continue;
                }
                // Everything left that must be in front of it is in its ring
                const std::vector<bool> reached = reaches(i);
                bool source = true;
                for (std::size_t j = 0; j < count && source; ++j)
                {
                    source = placed[j] || !in_front[j][i] || reached[j];
                }
                if (source)
                {
                    pick = i;
                }
            }
        }
        placed[pick] = true;
        games_placed += is_game[wanted[pick]];
        order.push_back(wanted[pick]);
        for (std::size_t j = 0; j < count; ++j)
        {
            waiting[j] -= in_front[pick][j];
        }
    }
    return order;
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
            if (SwapsPlaces(boxes[front_first[i]], boxes[front_first[j]]))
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
