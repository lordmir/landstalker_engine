#include "ViewMaskCheck.h"

#include "RoomLayers.h"
#include "TileSwaps.h"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace ViewMaskModel {

RoomCheck CheckRoom(const RoomGraphics& room, const OriginalView& view)
{
    RoomCheck out;
    const RoomMap& map = room.map;
    const int width = GetRoomPixelWidth(map);
    const int height = GetRoomPixelHeight(map);
    const std::size_t cells = static_cast<std::size_t>(std::max(0, map.width)) * std::max(0, map.height);
    if (width <= 0 || height <= 0 || cells == 0)
    {
        return out;
    }
    const std::vector<uint8_t> shown = FindShownPixels(room, view);
    const auto cell_of = [&map](int x, int y) -> std::ptrdiff_t // Map space to a layer's cell
    {
        const int lx = x - map.left;
        const int ly = y - map.top;
        return lx < 0 || ly < 0 || lx >= map.width || ly >= map.height ? -1 : static_cast<std::ptrdiff_t>(ly) * map.width + lx;
    };
    for (const RoomLayer layer : {RoomLayer::FOREGROUND, RoomLayer::BACKGROUND})
    {
        const bool foreground = layer == RoomLayer::FOREGROUND;
        const std::vector<uint16_t>& blocks = foreground ? map.foreground : map.background;
        const RoomLayerImage image = ComposeRoomLayer(room, layer, TilePriority::ALL);
        std::vector<uint8_t> masked(cells, 0), source(cells, 0), written(cells, 0);
        for (const RoomViewMask& mask : room.view_masks)
        {
            if (!(foreground ? mask.foreground : mask.background))
            {
                continue;
            }
            for (int y = mask.y; y < mask.y + mask.height; ++y)
            {
                for (int x = mask.x; x < mask.x + mask.width; ++x)
                {
                    if (const std::ptrdiff_t c = cell_of(x, y); c >= 0)
                    {
                        masked[static_cast<std::size_t>(c)] = 1;
                    }
                }
            }
        }
        for (const RoomTileSwap& swap : room.tile_swaps)
        {
            ForEachTileSwapLayerCell(swap, [&](bool fg, int to_x, int to_y, int from_x, int from_y)
            {
                if (fg != foreground)
                {
                    return;
                }
                if (const std::ptrdiff_t c = cell_of(to_x, to_y); c >= 0)
                {
                    written[static_cast<std::size_t>(c)] = 1;
                }
                if (const std::ptrdiff_t c = cell_of(from_x, from_y); c >= 0)
                {
                    source[static_cast<std::size_t>(c)] = 1;
                }
            });
        }
        // Beside a masked cell (any of the 8 round it), not masked itself
        const auto beside = [&](std::size_t c)
        {
            const int lx = static_cast<int>(c % static_cast<std::size_t>(map.width));
            const int ly = static_cast<int>(c / static_cast<std::size_t>(map.width));
            for (int dy = -1; dy <= 1; ++dy)
            {
                for (int dx = -1; dx <= 1; ++dx)
                {
                    const int x = lx + dx;
                    const int y = ly + dy;
                    if ((dx || dy) && x >= 0 && y >= 0 && x < map.width && y < map.height &&
                        masked[static_cast<std::size_t>(y) * map.width + x])
                    {
                        return true;
                    }
                }
            }
            return false;
        };
        for (std::size_t c = 0; c < cells; ++c)
        {
            const bool is_stash = source[c] && !written[c];
            const bool is_beside = !masked[c] && !is_stash && beside(c);
            if (!masked[c] && !is_stash && !is_beside)
            {
                continue;
            }
            // Any of its tiles animated: masked, any frame may draw anywhere in its square
            bool animated = false;
            if (blocks[c] < room.blocks.size())
            {
                for (const uint16_t word : room.blocks[blocks[c]].tiles)
                {
                    const int tile = word & RoomBlock::INDEX_MASK;
                    animated = animated || std::any_of(room.animations.begin(), room.animations.end(), [tile](const RoomTileAnimation& a)
                    {
                        return tile >= a.first_tile && tile < a.first_tile + a.tile_count;
                    });
                }
            }
            const int lx = static_cast<int>(c % static_cast<std::size_t>(map.width));
            const int ly = static_cast<int>(c / static_cast<std::size_t>(map.width));
            const int px = GetBlockPixelX(map, lx, ly, layer);
            const int py = GetBlockPixelY(map, lx, ly);
            bool draws = false;
            for (int y = std::max(py, 0); y < std::min(py + ROOM_BLOCK_PIXELS, height); ++y)
            {
                for (int x = std::max(px, 0); x < std::min(px + ROOM_BLOCK_PIXELS, width); ++x)
                {
                    const std::size_t p = static_cast<std::size_t>(y) * width + x;
                    if (image.pixels[p] == 0 && !(animated && masked[c]))
                    {
                        continue;
                    }
                    draws = true;
                    if (masked[c])
                    {
                        ++out.masked_pixels;
                        out.violations += shown[p] != 0;
                    }
                    else if (is_stash)
                    {
                        ++out.stash_pixels;
                        out.stash_pixels_never += shown[p] == 0;
                    }
                    else
                    {
                        ++out.beside_pixels;
                        out.beside_pixels_never += shown[p] == 0;
                    }
                }
            }
            out.masked_blocks += masked[c] && draws;
        }
    }
    return out;
}

} // namespace ViewMaskModel
