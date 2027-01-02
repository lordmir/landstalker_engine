#include "ImagePixels.h"
#include "IndexedPng.h"

#include <stdexcept>
#include <utility>

ImagePixels::ImagePixels(const AssetFiles& files, const std::string& png_path, const std::optional<std::string>& key,
                         const std::string& where, AllowedColours allowed)
    : name(png_path + " in " + files.GetName()), allowed(allowed)
{
    if (key && *key != "slots" && *key != "rgb")
    {
        throw std::runtime_error(where + ": colours is \"" + *key + "\", not slots or rgb");
    }
    if (!key || *key == "slots")
    {
        IndexedPng image = DecodeIndexedPng(files.ReadRequired(png_path), name);
        width = image.width;
        height = image.height;
        values = std::move(image.pixels);
        palette = std::move(image.palette);
        return;
    }
    if (allowed != AllowedColours::RGB)
    {
        throw std::runtime_error(where + ": colours: rgb isn't allowed for this image (docs/assets_format.md, Bitmaps)");
    }
    constexpr int PNG_RGB = 2, PNG_RGBA = 6;
    RgbaPng image = DecodePng(files.ReadRequired(png_path), name);
    if ((image.colour_type != PNG_RGB && image.colour_type != PNG_RGBA) || image.bit_depth != 8)
    {
        throw std::runtime_error(name + " is not an RGB or RGBA PNG of 8 bits a channel, as its colours: rgb says");
    }
    colours = ImageColours::RGB;
    width = image.width;
    height = image.height;
    rgba = std::move(image.pixels);
}

ImagePixels::Cell ImagePixels::GetCell(std::size_t x0, std::size_t y0, std::size_t w, std::size_t h, int code_values,
                                       const std::string& rule, OwnColours& own) const
{
    Cell cell;
    cell.values.reserve(w * h);
    if (colours == ImageColours::RGB)
    {
        cell.rgba.reserve(w * h);
    }
    for (std::size_t y = y0; y < y0 + h; ++y)
    {
        for (std::size_t x = x0; x < x0 + w; ++x)
        {
            const std::size_t i = y * width + x;
            if (colours == ImageColours::RGB)
            {
                cell.rgba.push_back(rgba[i]);
                cell.values.push_back(AlphaOf(rgba[i]) != 0);
                continue;
            }
            const uint8_t value = values[i];
            if (value >= code_values && !own.Has(value))
            {
                const std::string uses = name + " uses colour " + std::to_string(value);
                if (allowed == AllowedColours::SLOTS)
                {
                    throw std::runtime_error(uses + rule);
                }
                if (value < OwnColours::FIRST || value > OwnColours::LAST)
                {
                    throw std::runtime_error(uses + ": this image's colours are 0-" + std::to_string(code_values - 1) +
                        " (the game's) and " + std::to_string(OwnColours::FIRST) + "-" + std::to_string(OwnColours::LAST) + " (own colours)");
                }
                if (value >= palette.size())
                {
                    throw std::runtime_error(uses + ", an own colour its PNG palette doesn't have");
                }
                own.Set(value, palette[value]);
            }
            cell.values.push_back(value);
        }
    }
    return cell;
}
