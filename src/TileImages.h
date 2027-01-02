#ifndef _TILE_IMAGES_H_
#define _TILE_IMAGES_H_

#include "PaletteOps.h"

#include <cstdint>
#include <vector>

// What a reader of images lets them use (docs/assets_format.md, Bitmaps): each where it is drawn
enum class AllowedColours : uint8_t
{
    SLOTS, // The code's colours alone (0-15)
    OWN,   // And own colours (64-254)
    RGB,   // And colours: rgb
};

// A set of same-sized images - a font's glyphs, or a tileset's tiles - one palette index per pixel.
// A tile made of several 8x8 hardware tiles (e.g. the 16x16 down arrow) is one whole image.
struct TileImages
{
    int width = 0;
    int height = 0;
    int bpp = 0;                              // Bits per pixel the code's colours fit in (1, 2, 4 or 8: the ROM's depth)
    // tiles[i]: width x height values, row-major. SLOTS: 0-15 (less than 2^bpp) and, where the reader
    // allows them (ReadTileImages), 64-254, each in own. RGB: 1 where rgba shows anything, else 0.
    std::vector<std::vector<uint8_t>> tiles;
    ImageColours colours = ImageColours::SLOTS;
    std::vector<std::vector<uint32_t>> rgba = {}; // RGB: each tile's pixels, 0xRRGGBBAA
    OwnColours own = {};                      // SLOTS: the own colours its pixels use, as its PNG gives them (the line's palette
                                              // files may give others)

    // The bits per pixel its values are packed in: 8 with own colours, else bpp
    int PackedBpp() const { return own.Empty() ? bpp : 8; }
    // The tiles one after another, each row packed most significant bits first at PackedBpp, as
    // Texture expects (width * PackedBpp must be a whole number of bytes). SLOTS alone.
    std::vector<uint8_t> Pack() const;
};

#endif // _TILE_IMAGES_H_
