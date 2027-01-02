#ifndef _IMAGE_PIXELS_H_
#define _IMAGE_PIXELS_H_

// A line-relative image's PNG (a sprite sheet's or a bitmap's: docs/assets_format.md, Bitmaps), read
// whole, for its reader to cut into frames or tiles

#include "AssetFiles.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class ImagePixels
{
public:
    // png_path's pixels, of the kind the image's YAML says: key its "colours" (none: slots; else
    // slots or rgb), where the YAML for errors. Throws, naming the file, if key is neither or isn't
    // allowed, or if the PNG isn't of that kind (slots: indexed; rgb: 8-bit RGB or RGBA).
    ImagePixels(const AssetFiles& files, const std::string& png_path, const std::optional<std::string>& key, const std::string& where,
                AllowedColours allowed);

    std::size_t GetWidth() const { return width; }
    std::size_t GetHeight() const { return height; }
    ImageColours GetColours() const { return colours; }

    // A cell of w x h at (x0, y0), row-major: into values (RGB: 1 where rgba shows anything, else 0)
    // and rgba (RGB alone). Each SLOTS value is one of the code's (less than code_values) or an own
    // colour, which goes into own as the PNG's PLTE has it. Throws, naming the file, for any other: a
    // value from code_values to 63 or 255, one with no PLTE entry, or any own colour where they aren't
    // allowed (the message then ends in rule).
    struct Cell
    {
        std::vector<uint8_t> values;
        std::vector<uint32_t> rgba;
    };
    Cell GetCell(std::size_t x0, std::size_t y0, std::size_t w, std::size_t h, int code_values, const std::string& rule, OwnColours& own) const;

private:
    std::string name;
    AllowedColours allowed;
    std::size_t width = 0;
    std::size_t height = 0;
    ImageColours colours = ImageColours::SLOTS;
    std::vector<uint8_t> values;
    std::vector<uint32_t> rgba;
    std::vector<uint32_t> palette;
};

#endif // _IMAGE_PIXELS_H_
