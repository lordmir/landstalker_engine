#include "TileSwaps.h"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace
{
    enum class Buffer
    {
        FOREGROUND,
        BACKGROUND,
        HEIGHTMAP,
    };

    // Each cell the swap copies in the map's layers, in the game's order (DoMapTileSwap, MFC:162-215):
    // copy(buffer, to x, to y, from x, from y). (w + 1) and (h + 1) are the swap's width and height
    // (its d0 and d1, each a dbf's count).
    template <class Copy> void ForEachLayerCell(const RoomTileSwap& swap, const Copy& copy)
    {
        const RoomTileSwap::Copy& c = swap.map;
        switch (swap.mode)
        {
        case RoomTileSwap::Mode::FLOOR:
            // _m0Rows: rows down ($94), each from left to right, both layers alike
            for (int r = 0; r < c.height; ++r)
            {
                for (int i = 0; i < c.width; ++i)
                {
                    copy(Buffer::FOREGROUND, c.dst_x + i, c.dst_y + r, c.src_x + i, c.src_y + r);
                    copy(Buffer::BACKGROUND, c.dst_x + i, c.dst_y + r, c.src_x + i, c.src_y + r);
                }
            }
            break;
        case RoomTileSwap::Mode::WALL_NE:
            // _mode1: the foreground's start a cell on (addq.w #2 to a1 and a3), each row a cell along
            // as well as down ($96)
            for (int r = 0; r < c.height; ++r)
            {
                for (int i = 0; i < c.width; ++i)
                {
                    copy(Buffer::FOREGROUND, c.dst_x + 1 + r + i, c.dst_y + r, c.src_x + 1 + r + i, c.src_y + r);
                    copy(Buffer::BACKGROUND, c.dst_x + r + i, c.dst_y + r, c.src_x + r + i, c.src_y + r);
                }
            }
            break;
        case RoomTileSwap::Mode::WALL_NW:
            // _mode2: the background's start a row down ($94 to a2 and a4); columns (d1), each of d0
            // cells down a row at a time, each column a cell along and a row down ($96)
            for (int k = 0; k < c.height; ++k)
            {
                for (int i = 0; i < c.width; ++i)
                {
                    copy(Buffer::FOREGROUND, c.dst_x + k, c.dst_y + k + i, c.src_x + k, c.src_y + k + i);
                    copy(Buffer::BACKGROUND, c.dst_x + k, c.dst_y + 1 + k + i, c.src_x + k, c.src_y + 1 + k + i);
                }
            }
            break;
        }
    }

    // Each cell the swap copies in the heightmap (SwapHMTiles, MFC:227-240): rows down, each from
    // left to right
    template <class Copy> void ForEachHeightmapCell(const RoomTileSwap& swap, const Copy& copy)
    {
        const RoomTileSwap::Copy& c = swap.heightmap;
        for (int r = 0; r < c.height; ++r)
        {
            for (int i = 0; i < c.width; ++i)
            {
                copy(Buffer::HEIGHTMAP, c.dst_x + i, c.dst_y + r, c.src_x + i, c.src_y + r);
            }
        }
    }

    // The buffer's word at cell (x, y) of map space, or nullptr outside the map
    uint16_t* Cell(RoomMap& map, Buffer buffer, int x, int y)
    {
        if (buffer == Buffer::HEIGHTMAP)
        {
            const int hx = x - RoomMap::HEIGHTMAP_OFFSET;
            const int hy = y - RoomMap::HEIGHTMAP_OFFSET;
            if (hx < 0 || hy < 0 || hx >= map.heightmap_width || hy >= map.heightmap_height)
            {
                return nullptr;
            }
            return &map.heightmap[static_cast<std::size_t>(hy) * map.heightmap_width + hx];
        }
        const int lx = x - map.left;
        const int ly = y - map.top;
        if (lx < 0 || ly < 0 || lx >= map.width || ly >= map.height)
        {
            return nullptr;
        }
        std::vector<uint16_t>& layer = buffer == Buffer::FOREGROUND ? map.foreground : map.background;
        return &layer[static_cast<std::size_t>(ly) * map.width + lx];
    }

    // What the game's buffer holds outside the room's map
    uint16_t Outside(Buffer buffer)
    {
        return buffer == Buffer::HEIGHTMAP ? RoomMap::OUTSIDE_HEIGHTMAP : 0;
    }
}

void TileSwapJournal::Undo(std::size_t size)
{
    while (writes.size() > size)
    {
        const Write& write = writes.back();
        (*write.cells)[write.index] = write.before;
        writes.pop_back();
    }
}

const RoomTileSwap* FindTileSwap(const std::vector<RoomTileSwap>& swaps, uint8_t trigger)
{
    const auto found = std::find_if(swaps.begin(), swaps.end(), [trigger](const RoomTileSwap& swap) { return swap.trigger == trigger; });
    return found == swaps.end() ? nullptr : &*found;
}

void ApplyTileSwap(RoomMap& map, const RoomTileSwap& swap, TileSwapJournal* journal)
{
    const auto copy = [&](Buffer buffer, int to_x, int to_y, int from_x, int from_y)
    {
        const uint16_t* from = Cell(map, buffer, from_x, from_y);
        const uint16_t word = from ? *from : Outside(buffer);
        uint16_t* to = Cell(map, buffer, to_x, to_y);
        if (!to)
        {
            return; // Grown as the room loaded: never for a room's own swap
        }
        if (journal)
        {
            std::vector<uint16_t>& cells = buffer == Buffer::HEIGHTMAP ? map.heightmap
                                           : buffer == Buffer::FOREGROUND ? map.foreground
                                                                          : map.background;
            journal->writes.push_back({&cells, static_cast<std::size_t>(to - cells.data()), *to});
        }
        *to = word;
    };
    ForEachHeightmapCell(swap, copy);
    ForEachLayerCell(swap, copy);
}

void ForEachTileSwapLayerCell(const RoomTileSwap& swap,
    const std::function<void(bool foreground, int to_x, int to_y, int from_x, int from_y)>& visit)
{
    ForEachLayerCell(swap, [&visit](Buffer buffer, int to_x, int to_y, int from_x, int from_y)
    {
        visit(buffer == Buffer::FOREGROUND, to_x, to_y, from_x, from_y);
    });
}

void ForEachTileSwapHeightmapCell(const RoomTileSwap& swap, const std::function<void(int to_x, int to_y, int from_x, int from_y)>& visit)
{
    ForEachHeightmapCell(swap, [&visit](Buffer, int to_x, int to_y, int from_x, int from_y) { visit(to_x, to_y, from_x, from_y); });
}

void ApplyRoomLoadTileSwaps(RoomGraphics& room, const std::function<bool(uint16_t flag)>& is_set)
{
    const auto apply = [&room](uint8_t trigger)
    {
        if (const RoomTileSwap* swap = FindTileSwap(room.tile_swaps, trigger))
        {
            ApplyTileSwap(room.map, *swap);
        }
    };
    // CheckForGraphicSwapFlags (MFC:27-53) over RoomGfxSwapFlags, then LockedDoorGfxSwapFlags
    const RoomTileSwapFlags& flags = room.tile_swap_flags;
    for (const auto* table : {&flags.normal, &flags.locked_doors})
    {
        for (const RoomTileSwapFlags::Entry& entry : *table)
        {
            if (!entry.flag || is_set(*entry.flag))
            {
                apply(entry.trigger);
            }
        }
    }
    // CheckTreeWarpFlags (MFC:60-90): the flag and the next, with the warps open
    if (flags.tree_warp && is_set(flags.tree_warp->gate_flag) && is_set(flags.tree_warp->flag) &&
        is_set(static_cast<uint16_t>(flags.tree_warp->flag + 1)))
    {
        apply(flags.tree_warp->trigger);
    }
}

void GrowMapForTileSwaps(RoomMap& map, const std::vector<RoomTileSwap>& swaps)
{
    int left = map.left;
    int top = map.top;
    int right = map.left + map.width; // Past the last
    int bottom = map.top + map.height;
    int heightmap_right = RoomMap::HEIGHTMAP_OFFSET + map.heightmap_width;
    int heightmap_bottom = RoomMap::HEIGHTMAP_OFFSET + map.heightmap_height;
    for (const RoomTileSwap& swap : swaps)
    {
        const auto cover = [&](Buffer buffer, int x, int y, int, int)
        {
            if (buffer == Buffer::HEIGHTMAP)
            {
                if (x < RoomMap::HEIGHTMAP_OFFSET || y < RoomMap::HEIGHTMAP_OFFSET)
                {
                    throw std::runtime_error("tile swap " + std::to_string(swap.trigger) + " writes heightmap cell (" +
                        std::to_string(x) + ", " + std::to_string(y) + "), before the heightmap's first cell (" +
                        std::to_string(RoomMap::HEIGHTMAP_OFFSET) + ", " + std::to_string(RoomMap::HEIGHTMAP_OFFSET) + ")");
                }
                heightmap_right = std::max(heightmap_right, x + 1);
                heightmap_bottom = std::max(heightmap_bottom, y + 1);
                return;
            }
            left = std::min(left, x);
            top = std::min(top, y);
            right = std::max(right, x + 1);
            bottom = std::max(bottom, y + 1);
        };
        ForEachHeightmapCell(swap, cover);
        ForEachLayerCell(swap, cover);
    }
    if (left != map.left || top != map.top || right != map.left + map.width || bottom != map.top + map.height)
    {
        const int width = right - left;
        const int height = bottom - top;
        std::vector<uint16_t> foreground(static_cast<std::size_t>(width) * height, 0);
        std::vector<uint16_t> background(foreground.size(), 0);
        for (int y = 0; y < map.height; ++y)
        {
            for (int x = 0; x < map.width; ++x)
            {
                const std::size_t from = static_cast<std::size_t>(y) * map.width + x;
                const std::size_t to = static_cast<std::size_t>(y + map.top - top) * width + (x + map.left - left);
                foreground[to] = map.foreground[from];
                background[to] = map.background[from];
            }
        }
        map.left = left;
        map.top = top;
        map.width = width;
        map.height = height;
        map.foreground = std::move(foreground);
        map.background = std::move(background);
    }
    const int heightmap_width = heightmap_right - RoomMap::HEIGHTMAP_OFFSET;
    const int heightmap_height = heightmap_bottom - RoomMap::HEIGHTMAP_OFFSET;
    if (heightmap_width != map.heightmap_width || heightmap_height != map.heightmap_height)
    {
        std::vector<uint16_t> heightmap(static_cast<std::size_t>(heightmap_width) * heightmap_height, RoomMap::OUTSIDE_HEIGHTMAP);
        for (int y = 0; y < map.heightmap_height; ++y)
        {
            for (int x = 0; x < map.heightmap_width; ++x)
            {
                heightmap[static_cast<std::size_t>(y) * heightmap_width + x] =
                    map.heightmap[static_cast<std::size_t>(y) * map.heightmap_width + x];
            }
        }
        map.heightmap_width = heightmap_width;
        map.heightmap_height = heightmap_height;
        map.heightmap = std::move(heightmap);
    }
}
