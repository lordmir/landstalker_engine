#include "RoomLayers.h"

namespace
{
    constexpr int TILE_SIZE = 8;

    // Draw tile (TILE_SIZE square) with its top-left at (px, py), flipped as word says. Its colour 0
    // is transparent, or clears what's there if clear.
    void BlitTile(RoomLayerImage& image, const std::vector<uint8_t>& tile, uint16_t word, int px, int py, bool clear)
    {
        if (tile.size() < static_cast<std::size_t>(TILE_SIZE * TILE_SIZE))
        {
            return;
        }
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
                if ((colour != 0 || clear) && dx >= 0 && dx < image.width)
                {
                    image.pixels[static_cast<std::size_t>(dy) * image.width + dx] = colour;
                }
            }
        }
    }

    void DrawTile(RoomLayerImage& image, const TileImages& tileset, uint16_t word, int px, int py)
    {
        const std::size_t index = word & RoomBlock::INDEX_MASK;
        if (index >= tileset.tiles.size() || tileset.width != TILE_SIZE || tileset.height != TILE_SIZE)
        {
            return;
        }
        BlitTile(image, tileset.tiles[index], word, px, py, false);
    }

    // Call visit(word, x, y) for each tile of the layer with the given priority, at its top-left in
    // the layer's image
    template <typename Visit>
    void ForEachLayerTile(const RoomGraphics& room, RoomLayer layer, TilePriority priority, Visit visit)
    {
        const RoomMap& map = room.map;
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
                    visit(block.tiles[t], px + (t % 2) * TILE_SIZE, py + (t / 2) * TILE_SIZE);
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
    ForEachLayerTile(room, layer, priority, [&](uint16_t word, int x, int y)
    {
        DrawTile(image, room.tileset, word, x, y);
    });
    return image;
}

RoomLayerImage ComposeRoomBlock(const RoomGraphics& room, RoomLayer layer, TilePriority priority, int x, int y)
{
    RoomLayerImage image;
    image.width = image.height = ROOM_BLOCK_PIXELS;
    image.pixels.assign(static_cast<std::size_t>(image.width) * image.height, 0);
    const RoomMap& map = room.map;
    const auto& cells = layer == RoomLayer::FOREGROUND ? map.foreground : map.background;
    const std::size_t cell = static_cast<std::size_t>(y) * map.width + x;
    if (x < 0 || y < 0 || x >= map.width || y >= map.height || cell >= cells.size() || cells[cell] == 0 ||
        cells[cell] >= room.blocks.size())
    {
        return image;
    }
    const RoomBlock& block = room.blocks[cells[cell]];
    for (int t = 0; t < 4; ++t)
    {
        const bool high = (block.tiles[t] & RoomBlock::PRIORITY) != 0;
        if ((priority == TilePriority::LOW && high) || (priority == TilePriority::HIGH && !high))
        {
            continue;
        }
        DrawTile(image, room.tileset, block.tiles[t], (t % 2) * TILE_SIZE, (t / 2) * TILE_SIZE);
    }
    return image;
}

std::vector<RoomTilePlacement> FindRoomLayerTiles(const RoomGraphics& room, RoomLayer layer, TilePriority priority,
    int first_tile, int tile_count)
{
    std::vector<RoomTilePlacement> out;
    ForEachLayerTile(room, layer, priority, [&](uint16_t word, int x, int y)
    {
        const int index = word & RoomBlock::INDEX_MASK;
        if (index >= first_tile && index < first_tile + tile_count)
        {
            out.push_back({x, y, word});
        }
    });
    return out;
}

void RedrawRoomTile(RoomLayerImage& image, const std::vector<uint8_t>& tile, const RoomTilePlacement& placement)
{
    BlitTile(image, tile, placement.word, placement.x, placement.y, true);
}
