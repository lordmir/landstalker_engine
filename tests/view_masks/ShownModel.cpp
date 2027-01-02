#include "ShownModel.h"

#include "RetailSine.h"
#include "RoomLayers.h"
#include "TileSwaps.h"
#include "VisualEffect.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <deque>

namespace ViewMaskModel {

namespace
{
    // Heightmap property bit: nothing can stand on the cell (RoomMap::heightmap)
    constexpr uint16_t IMPASSABLE = 0x4000;
    constexpr int LEVEL_HEIGHT = 16; // z per heightmap level
    constexpr int SUBCELL_LAST = 15; // The last position within a cell along x and y
    // The game's map can sit a pixel off its sprites' projection: the vertical scroll moves every
    // other step (its half-pixel parity), and InitScrollRegs (roominit.asm) clears bit 0 of the
    // camera's sub-positions without the fine camera
    constexpr int SCROLL_ROUNDING = 1;
}

OriginalView GameView(int wave_reach, int jump_rise)
{
    OriginalView view;
    view.width = GAME_WIDTH;
    view.wave_reach = wave_reach;
    view.jump_rise = jump_rise;
    view.map_above = GAME_ANCHOR_LINE - GAME_MAP_FIRST_LINE;
    view.map_below = GAME_MAP_END_LINE - GAME_ANCHOR_LINE + QUAKE_SHAKE_LINES;
    return view;
}

int FindWaveReach()
{
    const SineTable sine = RetailSine();
    int most = 0;
    for (const VisualEffect::Id id : {VisualEffect::Id::TREE_OUT, VisualEffect::Id::TREE_IN})
    {
        VisualEffect effect;
        GameRandom random;
        effect.Start(id);
        for (int frame = 0; frame <= VisualEffect::Duration(id) && (frame == 0 || effect.Active()); ++frame)
        {
            effect.Tick(random);
            if (!effect.Waves())
            {
                continue;
            }
            for (int line = 0; line < 224; ++line)
            {
                most = std::max(most, std::abs(effect.LineOffset(line, sine)));
            }
        }
    }
    return most;
}

int FindJumpRise(const CollisionRules& rules)
{
    int rise = 0;
    for (const uint8_t step : rules.rise_steps)
    {
        rise += step;
    }
    return rise;
}

bool Footing::Add(const Footing& other)
{
    if (!other.passable)
    {
        return false;
    }
    const Footing before = *this;
    passable = true;
    lowest = std::min(lowest, other.lowest);
    highest = std::max(highest, other.highest);
    return before.lowest != lowest || before.highest != highest || !before.passable;
}

// Each heightmap cell as it is, or as any of the swaps can leave it (each copying what the cell
// it reads can be, repeated until nothing more can be added)
std::vector<Footing> FindFootings(const RoomMap& map, const std::vector<RoomTileSwap>& swaps)
{
    const int w = map.heightmap_width;
    const int h = map.heightmap_height;
    std::vector<Footing> footings(static_cast<std::size_t>(w) * h);
    for (std::size_t i = 0; i < footings.size() && i < map.heightmap.size(); ++i)
    {
        const uint16_t word = map.heightmap[i];
        if ((word & IMPASSABLE) == 0)
        {
            footings[i] = {true, RoomMap::GetCellHeight(word), RoomMap::GetCellHeight(word)};
        }
    }
    const auto index = [w, h](int x, int y) -> std::ptrdiff_t
    {
        const int hx = x - RoomMap::HEIGHTMAP_OFFSET;
        const int hy = y - RoomMap::HEIGHTMAP_OFFSET;
        return hx < 0 || hy < 0 || hx >= w || hy >= h ? -1 : static_cast<std::ptrdiff_t>(hy) * w + hx;
    };
    // Each pass adds at least one cell's floor, and there are finitely many: but bound it anyway
    for (std::size_t pass = 0; pass <= footings.size(); ++pass)
    {
        bool changed = false;
        for (const RoomTileSwap& swap : swaps)
        {
            ForEachTileSwapHeightmapCell(swap, [&](int to_x, int to_y, int from_x, int from_y)
            {
                const std::ptrdiff_t to = index(to_x, to_y);
                const std::ptrdiff_t from = index(from_x, from_y);
                if (to >= 0 && from >= 0)
                {
                    changed = footings[static_cast<std::size_t>(to)].Add(footings[static_cast<std::size_t>(from)]) || changed;
                }
            });
        }
        if (!changed)
        {
            break;
        }
    }
    return footings;
}

// Where the player can stand (ShownModel.h): cells of map space, each once
std::vector<MapCell> FindReach(const RoomGraphics& room, const std::vector<Footing>& footings)
{
    const RoomMap& map = room.map;
    const int w = map.heightmap_width;
    const int h = map.heightmap_height;
    std::vector<uint8_t> reached(footings.size(), 0);
    std::vector<MapCell> out;
    std::deque<MapCell> queue;
    const auto index = [w, h](int x, int y) -> std::ptrdiff_t
    {
        const int hx = x - RoomMap::HEIGHTMAP_OFFSET;
        const int hy = y - RoomMap::HEIGHTMAP_OFFSET;
        return hx < 0 || hy < 0 || hx >= w || hy >= h ? -1 : static_cast<std::ptrdiff_t>(hy) * w + hx;
    };
    // A seed is somewhere the player is put, passable or not
    const auto seed = [&](int x, int y)
    {
        const std::ptrdiff_t i = index(x, y);
        if (i < 0)
        {
            const bool known = std::any_of(out.begin(), out.end(), [x, y](const MapCell& c) { return c.x == x && c.y == y; });
            if (!known)
            {
                out.push_back({x, y});
            }
            return;
        }
        if (!reached[static_cast<std::size_t>(i)])
        {
            reached[static_cast<std::size_t>(i)] = 1;
            out.push_back({x, y});
            queue.push_back({x, y});
        }
    };
    for (const RoomWarp& warp : room.warps)
    {
        // A doorway of both sizes over 1 is one cell, as the game takes it
        const bool single = warp.width > 1 && warp.height > 1;
        for (int j = 0; j < (single ? 1 : std::max(1, warp.height)); ++j)
        {
            for (int i = 0; i < (single ? 1 : std::max(1, warp.width)); ++i)
            {
                seed(warp.x + i, warp.y + j);
            }
        }
    }
    for (const RoomEntity& entity : room.entities)
    {
        seed(entity.position.x, entity.position.y);
    }
    while (!queue.empty())
    {
        const MapCell cell = queue.front();
        queue.pop_front();
        for (const MapCell step : {MapCell{1, 0}, MapCell{-1, 0}, MapCell{0, 1}, MapCell{0, -1}})
        {
            const int x = cell.x + step.x;
            const int y = cell.y + step.y;
            const std::ptrdiff_t i = index(x, y);
            if (i >= 0 && !reached[static_cast<std::size_t>(i)] && footings[static_cast<std::size_t>(i)].passable)
            {
                reached[static_cast<std::size_t>(i)] = 1;
                out.push_back({x, y});
                queue.push_back({x, y});
            }
        }
    }
    const bool stands = std::any_of(out.begin(), out.end(), [&](const MapCell& cell)
    {
        const std::ptrdiff_t i = index(cell.x, cell.y);
        return i >= 0 && footings[static_cast<std::size_t>(i)].passable;
    });
    if (!stands)
    {
        // Nowhere the player is put can they stand (no warp or entity, or each on and among
        // impassable cells: a script puts the player in the room): wherever they could
        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x)
            {
                if (footings[static_cast<std::size_t>(y) * w + x].passable)
                {
                    out.push_back({x + RoomMap::HEIGHTMAP_OFFSET, y + RoomMap::HEIGHTMAP_OFFSET});
                }
            }
        }
    }
    return out;
}

// Per pixel of the layer images: 1 where the original can show the room (ShownModel.h)
// (above and below: how far the window reaches over and under the anchor)
std::vector<uint8_t> FindShown(const RoomGraphics& room, const OriginalView& view, const std::vector<Footing>& footings,
                               const std::vector<MapCell>& reach, int width, int height, int above, int below)
{
    const RoomMap& map = room.map;
    // The heights the player can be at
    int lowest = room.info.min_level;
    int highest = room.info.max_level;
    int highest_floor = INT_MIN;
    for (const MapCell& cell : reach)
    {
        const int hx = cell.x - RoomMap::HEIGHTMAP_OFFSET;
        const int hy = cell.y - RoomMap::HEIGHTMAP_OFFSET;
        if (hx < 0 || hy < 0 || hx >= map.heightmap_width || hy >= map.heightmap_height)
        {
            continue;
        }
        const Footing& footing = footings[static_cast<std::size_t>(hy) * map.heightmap_width + hx];
        const int floor = RoomMap::GetCellHeight(map.heightmap[static_cast<std::size_t>(hy) * map.heightmap_width + hx]);
        lowest = std::min({lowest, floor, footing.passable ? footing.lowest : floor});
        highest_floor = std::max({highest_floor, floor, footing.passable ? footing.highest : floor});
    }
    const int z_low = lowest * LEVEL_HEIGHT;
    const int z_high = std::max(highest * LEVEL_HEIGHT,
                                highest_floor == INT_MIN ? INT_MIN : highest_floor * LEVEL_HEIGHT + view.jump_rise);
    const bool waves = room.info.has_warp_tree || room.tile_swap_flags.tree_warp.has_value();
    const int side = SCROLL_ROUNDING + (waves ? view.wave_reach : 0);
    // The windows' union, by a sum over a grid one bigger each way
    const int grid_w = width + 1;
    std::vector<int> sums(static_cast<std::size_t>(grid_w) * (height + 1), 0);
    for (const MapCell& cell : reach)
    {
        const auto anchor = [&](int sub_x, int sub_y, int z)
        {
            EntityPosition position;
            position.x = cell.x;
            position.y = cell.y;
            position.sub_x = sub_x;
            position.sub_y = sub_y;
            position.z = z;
            return GetEntityAnchor(map, position);
        };
        // The anchor's extremes over the cell's sub-positions and the heights: x is cx - cy, y
        // (cx + cy) / 2 - z
        const int left = anchor(0, SUBCELL_LAST, 0).x - view.width / 2 - side;
        const int right = anchor(SUBCELL_LAST, 0, 0).x + (view.width - view.width / 2) + side; // Past the last
        const int top = anchor(0, 0, z_high).y - above - SCROLL_ROUNDING;
        const int bottom = anchor(SUBCELL_LAST, SUBCELL_LAST, z_low).y + below + SCROLL_ROUNDING;
        const int x0 = std::clamp(left, 0, width);
        const int x1 = std::clamp(right, 0, width);
        const int y0 = std::clamp(top, 0, height);
        const int y1 = std::clamp(bottom, 0, height);
        if (x0 >= x1 || y0 >= y1)
        {
            continue;
        }
        sums[static_cast<std::size_t>(y0) * grid_w + x0] += 1;
        sums[static_cast<std::size_t>(y0) * grid_w + x1] -= 1;
        sums[static_cast<std::size_t>(y1) * grid_w + x0] -= 1;
        sums[static_cast<std::size_t>(y1) * grid_w + x1] += 1;
    }
    std::vector<uint8_t> shown(static_cast<std::size_t>(width) * height, 0);
    for (int y = 0; y < height; ++y)
    {
        for (int x = 0; x < width; ++x)
        {
            const std::size_t i = static_cast<std::size_t>(y) * grid_w + x;
            if (x > 0)
            {
                sums[i] += sums[i - 1];
            }
            if (y > 0)
            {
                sums[i] += sums[i - grid_w];
            }
            if (x > 0 && y > 0)
            {
                sums[i] -= sums[i - grid_w - 1];
            }
            shown[static_cast<std::size_t>(y) * width + x] = sums[i] > 0 ? 1 : 0;
        }
    }
    return shown;
}

// Whether a block draws nothing: block 0, one out of range, or one whose tiles are all

std::vector<uint8_t> FindShownPixels(const RoomGraphics& room, const OriginalView& view)
{
    const int width = GetRoomPixelWidth(room.map);
    const int height = GetRoomPixelHeight(room.map);
    const std::vector<Footing> footings = FindFootings(room.map, room.tile_swaps);
    const std::vector<MapCell> reach = FindReach(room, footings);
    if (reach.empty())
    {
        return std::vector<uint8_t>(static_cast<std::size_t>(std::max(0, width)) * std::max(0, height), 1);
    }
    return FindShown(room, view, footings, reach, width, height, view.map_above, view.map_below);
}

} // namespace ViewMaskModel
