#ifndef _PALETTE_H_
#define _PALETTE_H_

#include "PaletteOps.h"

#include <SDL3/SDL_pixels.h>
#include <cstdint>
#include <functional>
#include <vector>

// A palette line as something drawn in it shows it now (Texture::Show)
struct ShownLine
{
    std::vector<SDL_Color> code; // The code's colours, by number (0 transparent)
    OwnColours own;              // The line's own colours, as shown
    // An image's own colour the line doesn't have, or an rgb image's pixel (0xRRGGBBAA), as shown
    // (none: as it is)
    std::function<uint32_t(uint32_t)> shade;
};

// A palette line the UI is drawn in: the code's words and its own colours. The colours shown are
// worked out from them, never the other way round. Colour 0 is transparent.
class Palette
{
public:
    // The words of the line's slots first to last (its palette file's), the others as every room and
    // sprite line has them (colour 1 $CCC, the rest black), and the line's own colours
    explicit Palette(const PaletteLine& line, int first = 0, int last = 15);
    // Words from colour begin up, the others likewise (as many as they need, 16 at least)
    explicit Palette(const std::vector<uint16_t>& words, unsigned int begin = 0U);

    // The code's colours, as shown at full brightness
    const std::vector<SDL_Color>& GetSdlColours() const { return colours; }
    const std::vector<uint16_t>& GetGenesisColours() const { return words; }
    std::size_t GetColourCount() const { return words.size(); }
    const OwnColours& GetOwn() const { return own; }
    // The line at full brightness
    ShownLine Shown() const { return ShownLine{colours, own, {}}; }

    // Colour idx (transparent black, and 0, past the last)
    SDL_Color GetSdlColour(unsigned int idx) const;
    uint16_t GetGenesisColour(unsigned int idx) const;
    void SetGenesisColour(unsigned int idx, uint16_t colour);

    // D(w): GenesisToRgb (PaletteOps.h) as an SDL colour
    static constexpr SDL_Color GenesisToSdlColour(uint16_t gen_colour)
    {
        return RgbaToSdl(GenesisToRgb(gen_colour));
    }
    static constexpr SDL_Color RgbaToSdl(uint32_t rgba)
    {
        return SDL_Color{RedOf(rgba), GreenOf(rgba), BlueOf(rgba), AlphaOf(rgba)};
    }

    // A colour a fade's level darker or brighter (RoomView::SetColourState's level): each of its three
    // components down by level (of 7), stopping at 0 (DarkenColour, palette.asm); below 0, up by
    // -level, stopping at the top (BrightenColour)
    static constexpr uint16_t Shade(uint16_t genesis, int level)
    {
        if (level == 0)
        {
            return genesis;
        }
        uint16_t colour = 0;
        for (int shift = 0; shift < 12; shift += 4)
        {
            const int component = (genesis >> (shift + 1)) & 7;
            const int shaded = level > 0 ? (component > level ? component - level : 0) : (component - level < 7 ? component - level : 7);
            colour |= static_cast<uint16_t>(shaded << (shift + 1));
        }
        return colour;
    }

    static constexpr uint16_t SdlColourToGenesis(SDL_Color sdl_colour)
    {
        return static_cast<uint16_t>
        (
            (((sdl_colour.b / 15) & 0x0E) << 8) |
            (((sdl_colour.g / 15) & 0x0E) << 4) |
            ((sdl_colour.r / 15) & 0x0E)
        );
    }
private:
    std::vector<uint16_t> words;
    OwnColours own;
    std::vector<SDL_Color> colours; // The words' (GenesisToSdlColour), colour 0 transparent
};

#endif // _PALETTE_H_
