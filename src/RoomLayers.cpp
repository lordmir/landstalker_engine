#include "RoomLayers.h"

namespace
{
    constexpr int TILE_SIZE = 8;

    void DrawTile(RoomLayerImage& image, const TileImages& tileset, uint16_t word, int px, int py)
    {
        const std::size_t index = word & RoomBlock::INDEX_MASK;
        if (index >= tileset.tiles.size() || tileset.width != TILE_SIZE || tileset.height != TILE_SIZE)
        {
            return;
        }
        const auto& tile = tileset.tiles[index];
        const bool hflip = (word & RoomBlock::HFLIP) != 0;
        const bool vflip = (word & RoomBlock::VFLIP) != 0;
        for (int y = 0; y < TILE_SIZE; ++y)
        {
            const int dy = py + y;
            if (dy < 0 || dy >= image.height)
            {
                continue;
            }
            const int sy = vflip ? TILE_SIZE - 1 - y : y;
            for (int x = 0; x < TILE_SIZE; ++x)
            {
                const int dx = px + x;
                const int sx = hflip ? TILE_SIZE - 1 - x : x;
                const uint8_t colour = tile[sy * TILE_SIZE + sx] & 0x0F;
                if (colour != 0 && dx >= 0 && dx < image.width)
                {
                    image.pixels[static_cast<std::size_t>(dy) * image.width + dx] = colour;
                }
            }
        }
    }
}

int GetRoomPixelWidth(const RoomMap& map)
{
    return (map.width + map.height + map.left) * 2 * TILE_SIZE;
}

int GetRoomPixelHeight(const RoomMap& map)
{
    return (map.width + map.height + map.top + 1) * TILE_SIZE;
}

int GetBlockPixelX(const RoomMap& map, int x, int y, RoomLayer layer)
{
    return ((x - y + (map.height - 1)) * 2 + map.left + (layer == RoomLayer::BACKGROUND ? 2 : 0)) * TILE_SIZE;
}

int GetBlockPixelY(const RoomMap& map, int x, int y)
{
    return (x + y + map.top) * TILE_SIZE;
}

RoomLayerImage ComposeRoomLayer(const RoomGraphics& room, RoomLayer layer, TilePriority priority)
{
    const RoomMap& map = room.map;
    RoomLayerImage image;
    image.width = GetRoomPixelWidth(map);
    image.height = GetRoomPixelHeight(map);
    image.pixels.assign(static_cast<std::size_t>(image.width) * image.height, 0);

    const auto& cells = layer == RoomLayer::FOREGROUND ? map.foreground : map.background;
    for (int y = 0; y < map.height; ++y)
    {
        for (int x = 0; x < map.width; ++x)
        {
            const std::size_t cell = static_cast<std::size_t>(y) * map.width + x;
            if (cell >= cells.size() || cells[cell] == 0 || cells[cell] >= room.blocks.size())
            {
                continue; // Block 0 is blank
            }
            const RoomBlock& block = room.blocks[cells[cell]];
            const int px = GetBlockPixelX(map, x, y, layer);
            const int py = GetBlockPixelY(map, x, y);
            for (int t = 0; t < 4; ++t)
            {
                const bool high = (block.tiles[t] & RoomBlock::PRIORITY) != 0;
                if ((priority == TilePriority::LOW && high) || (priority == TilePriority::HIGH && !high))
                {
                    continue;
                }
                DrawTile(image, room.tileset, block.tiles[t], px + (t % 2) * TILE_SIZE, py + (t / 2) * TILE_SIZE);
            }
        }
    }
    return image;
}
