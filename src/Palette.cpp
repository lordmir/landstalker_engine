#include "Palette.h"

#include <algorithm>

namespace
{
    constexpr std::size_t LINE_COLOURS = 16;
    // Colour 1 of every room and sprite line: LoadRoomPalette's (mapload.asm) and InitPalettes' (screeninit.asm)
    constexpr std::size_t FIXED_COLOUR = 1;
    constexpr uint16_t FIXED_COLOUR_WORD = 0x0CCC;

    std::vector<uint16_t> LineWords(const std::vector<uint16_t>& given, std::size_t begin)
    {
        std::vector<uint16_t> words(std::max(LINE_COLOURS, begin + given.size()), 0);
        words[FIXED_COLOUR] = FIXED_COLOUR_WORD;
        std::copy(given.begin(), given.end(), words.begin() + static_cast<std::ptrdiff_t>(begin));
        return words;
    }
}

Palette::Palette(const PaletteLine& line, int first, int last)
    : Palette(std::vector<uint16_t>(line.words.begin() + first, line.words.begin() + last + 1), static_cast<unsigned int>(first))
{
    own = line.own;
}

Palette::Palette(const std::vector<uint16_t>& given, unsigned int begin)
    : words(LineWords(given, begin))
{
    colours.reserve(words.size());
    for (const uint16_t word : words)
    {
        colours.push_back(GenesisToSdlColour(word));
    }
    colours[0].a = 0x00;
}

SDL_Color Palette::GetSdlColour(unsigned int idx) const
{
    return idx < colours.size() ? colours[idx] : SDL_Color{0, 0, 0, 0};
}

uint16_t Palette::GetGenesisColour(unsigned int idx) const
{
    return idx < words.size() ? words[idx] : uint16_t{0};
}

void Palette::SetGenesisColour(unsigned int idx, uint16_t colour)
{
    if (idx < words.size())
    {
        words[idx] = colour;
        colours[idx] = GenesisToSdlColour(colour);
        if (idx == 0)
        {
            colours[0].a = 0x00;
        }
    }
}
