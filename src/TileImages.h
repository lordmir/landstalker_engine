#ifndef _TILE_IMAGES_H_
#define _TILE_IMAGES_H_

#include <cstdint>
#include <vector>

// A set of same-sized images - a font's glyphs, or a tileset's tiles - one palette index per pixel.
// A tile made of several 8x8 hardware tiles (e.g. the 16x16 down arrow) is one whole image.
struct TileImages
{
    int width = 0;
    int height = 0;
    int bpp = 0;                              // Bits per pixel the values fit in (1, 2, 4 or 8)
    std::vector<std::vector<uint8_t>> tiles;  // tiles[i]: width x height values, row-major

    // The tiles one after another, each row packed most significant bits first, as Texture expects
    // (width * bpp must be a whole number of bytes)
    std::vector<uint8_t> Pack() const;
};

#endif // _TILE_IMAGES_H_
