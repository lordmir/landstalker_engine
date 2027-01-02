#ifndef _INDEXED_PNG_H_
#define _INDEXED_PNG_H_

#include <cstdint>
#include <string>
#include <vector>

// A colour-indexed (palette) PNG, decoded to one palette index per pixel
struct IndexedPng
{
    std::size_t width = 0;
    std::size_t height = 0;
    int bit_depth = 0;            // 1, 2, 4 or 8
    std::vector<uint8_t> pixels;  // Row-major
    // Its PLTE, as 0xRRGGBBAA: alpha from its tRNS (0xFF where tRNS gives none)
    std::vector<uint32_t> palette;
};

// Decodes an indexed PNG from memory. Throws, naming `what`, if it isn't one.
IndexedPng DecodeIndexedPng(const std::vector<uint8_t>& data, const std::string& what);

// Any PNG, decoded to 8-bit RGBA
struct RgbaPng
{
    std::size_t width = 0;
    std::size_t height = 0;
    std::vector<uint32_t> pixels; // Row-major, 0xRRGGBBAA
    // Its colour type as stored (PNG_COLOR_TYPE_*: 0 grey, 2 RGB, 3 indexed, 4 grey + alpha, 6 RGBA)
    // and bit depth
    int colour_type = 0;
    int bit_depth = 0;
};

// Decodes a PNG of any type from memory to RGBA (a palette's tRNS and a grey or RGB image's tRNS
// colour applied, 16-bit channels to 8). Throws, naming `what`, if it isn't a PNG.
RgbaPng DecodePng(const std::vector<uint8_t>& data, const std::string& what);

#endif // _INDEXED_PNG_H_
