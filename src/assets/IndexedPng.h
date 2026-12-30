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

#endif // _INDEXED_PNG_H_
