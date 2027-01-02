#include "dialogue/GlyphPlotter.h"

#include <algorithm>
#include <stdexcept>

namespace dialogue
{
namespace
{
    // PrintChar/_measureRowWidth: for each row, the rightmost set pixel's column + 2 (1 for an empty
    // row); the widest row + 1
    int MeasureAdvance(const TextFont::Glyph& glyph)
    {
        int widest = 0;
        for (int row = 0; row < GLYPH_HEIGHT; ++row)
        {
            int row_width = 1;
            for (int col = GLYPH_COLUMNS - 1; col >= 0; --col)
            {
                if (glyph.pixels[static_cast<std::size_t>(row * GLYPH_WIDTH + col)])
                {
                    row_width = col + 2;
                    break;
                }
            }
            widest = std::max(widest, row_width);
        }
        return widest + 1;
    }
}

void CheckGlyphSize(const TextFont& font)
{
    if (font.GetGlyphWidth() != GLYPH_WIDTH || font.GetGlyphHeight() != GLYPH_HEIGHT)
    {
        throw std::runtime_error("The dialogue needs a 16x15 font");
    }
}

int GetGlyphAdvance(const TextFont::Glyph& glyph)
{
    return glyph.overlay ? 0 : glyph.advance ? *glyph.advance : MeasureAdvance(glyph);
}

} // namespace dialogue
