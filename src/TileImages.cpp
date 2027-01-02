#include "TileImages.h"

#include <stdexcept>
#include <string>

std::vector<uint8_t> TileImages::Pack() const
{
    if (colours != ImageColours::SLOTS)
    {
        throw std::logic_error("Can't pack rgb tiles");
    }
    const int bpp = PackedBpp();
    if ((bpp != 1 && bpp != 2 && bpp != 4 && bpp != 8) || width <= 0 || height <= 0 || (width * bpp) % 8 != 0)
    {
        throw std::logic_error("Can't pack " + std::to_string(width) + "x" + std::to_string(height) + " tiles of " +
            std::to_string(bpp) + "bpp");
    }
    const int pixels_per_byte = 8 / bpp;
    const int mask = (1 << bpp) - 1;
    const std::size_t tile_bytes = static_cast<std::size_t>(width) * height / pixels_per_byte;
    std::vector<uint8_t> out(tiles.size() * tile_bytes, 0);
    for (std::size_t t = 0; t < tiles.size(); ++t)
    {
        const auto& tile = tiles[t];
        if (tile.size() != static_cast<std::size_t>(width) * height)
        {
            throw std::logic_error("Tile " + std::to_string(t) + " is the wrong size");
        }
        for (std::size_t i = 0; i < tile.size(); ++i)
        {
            const int shift = 8 - bpp * (static_cast<int>(i % pixels_per_byte) + 1);
            out[t * tile_bytes + i / pixels_per_byte] |= static_cast<uint8_t>((tile[i] & mask) << shift);
        }
    }
    return out;
}
