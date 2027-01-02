#ifndef _TESTS_IMAGE_CHANGES_H_
#define _TESTS_IMAGE_CHANGES_H_

// An archive's images redrawn in own colours and in true colour, as PNG files for an ArchiveOverlay

#include "Check.h"

#include "IndexedPng.h"
#include "Palette.h"
#include "PaletteOps.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <string>
#include <vector>

namespace image_changes
{
    // The own colour the images are redrawn with, as value OWN: a third of the way between the code's
    // steps, so that a colour rounded to them shows
    inline constexpr int OWN = 70;
    inline constexpr uint32_t OWN_COLOUR = Rgba(0x64, 0x9B, 0xF2);

    // A PNG as SDL writes it: 8-bit indexed, its palette the colours' (as many), or RGBA
    inline std::string EncodePng(std::size_t width, std::size_t height, void* pixels, const std::vector<uint32_t>& palette)
    {
        const bool indexed = !palette.empty();
        SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height),
                                                     indexed ? SDL_PIXELFORMAT_INDEX8 : SDL_PIXELFORMAT_RGBA32, pixels,
                                                     static_cast<int>(width * (indexed ? 1 : 4)));
        if (indexed)
        {
            SDL_Palette* colours = SDL_CreatePalette(static_cast<int>(palette.size()));
            std::vector<SDL_Color> entries;
            for (const uint32_t colour : palette)
            {
                entries.push_back(Palette::RgbaToSdl(colour));
            }
            SDL_SetPaletteColors(colours, entries.data(), 0, static_cast<int>(entries.size()));
            SDL_SetSurfacePalette(surface, colours);
            SDL_DestroyPalette(colours);
        }
        SDL_IOStream* stream = SDL_IOFromDynamicMem();
        std::string out;
        if (SDL_SavePNG_IO(surface, stream, false))
        {
            out.resize(static_cast<std::size_t>(SDL_TellIO(stream)));
            SDL_SeekIO(stream, 0, SDL_IO_SEEK_SET);
            out.resize(SDL_ReadIO(stream, out.data(), out.size()));
        }
        SDL_CloseIO(stream);
        SDL_DestroySurface(surface);
        CHECK_MSG(!out.empty(), std::string("a PNG written: ") + SDL_GetError());
        return out;
    }

    inline std::string Indexed(IndexedPng image, int entries = 256)
    {
        std::vector<uint32_t> palette(static_cast<std::size_t>(entries), Rgba(255, 0, 255));
        if (entries > OWN)
        {
            palette[OWN] = OWN_COLOUR;
        }
        return EncodePng(image.width, image.height, image.pixels.data(), palette);
    }

    // The image with every pixel of one value another
    inline IndexedPng Redrawn(IndexedPng image, uint8_t from, uint8_t to)
    {
        std::replace(image.pixels.begin(), image.pixels.end(), from, to);
        return image;
    }

    // The image in true colour: each value the colour's display colour (0 transparent), from_value's OWN_COLOUR
    inline std::string InRgb(const IndexedPng& image, const std::vector<uint16_t>& words, uint8_t from)
    {
        std::vector<uint8_t> channels;
        for (const uint8_t value : image.pixels)
        {
            const uint32_t colour = value == 0 ? 0 : value == from ? OWN_COLOUR : GenesisToRgb(words.at(value));
            channels.insert(channels.end(), {RedOf(colour), GreenOf(colour), BlueOf(colour), AlphaOf(colour)});
        }
        return EncodePng(image.width, image.height, channels.data(), {});
    }

    inline std::string With(std::string text, const std::string& lines)
    {
        return text + (text.empty() || text.back() == '\n' ? "" : "\n") + lines + "\n";
    }
}

#endif // _TESTS_IMAGE_CHANGES_H_
