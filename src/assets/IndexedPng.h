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
};

// Decodes an indexed PNG from memory. Throws, naming `what`, if it isn't one.
IndexedPng DecodeIndexedPng(const std::vector<uint8_t>& data, const std::string& what);

// Encodes an image as a palette (colour type 3) PNG. `pixels` holds one palette index per pixel,
// row-major; `palette` the colours as 0xRRGGBB, at most 2^bit_depth of them. bit_depth is 1, 2, 4
// or 8. Index 0 is marked fully transparent. Throws std::runtime_error on failure.
std::vector<uint8_t> EncodeIndexedPng(std::size_t width, std::size_t height, const std::vector<uint8_t>& pixels,
    const std::vector<uint32_t>& palette, int bit_depth);

#endif // _INDEXED_PNG_H_
