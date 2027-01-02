#ifndef _DIALOGUE_GLYPH_PLOTTER_H_
#define _DIALOGUE_GLYPH_PLOTTER_H_

// How the game's text code places the main font's glyphs (DrawTextGlyph, PrintChar: glyphrender.asm):
// which glyphs a character prints, which of their pixels are drawn, and how far each moves the cursor.
// Where the pixels go is the caller's: the textbox's buffer (TextPrinter), or the island map's label
// (screens/IslandMapLabel).

#include "TextFont.h"

#include <cstddef>

namespace dialogue
{
    // MainFont: 16x15 glyphs, of which the leftmost 12 pixels are drawn
    constexpr int GLYPH_WIDTH = 16;
    constexpr int GLYPH_HEIGHT = 15;
    constexpr int GLYPH_COLUMNS = 12;
    constexpr int OVERLAY_ROWS = 4; // An accent's rows (_dgOverlay)

    // Throws std::runtime_error unless the font's glyphs are this size
    void CheckGlyphSize(const TextFont& font);

    // How far a glyph moves the cursor: as far as its character always does (the space), else its
    // measured width; not at all for an accent, which goes over the next character (_dgOverlay takes
    // back what PrintChar added)
    int GetGlyphAdvance(const TextFont::Glyph& glyph);

    // plot(x, y) for each pixel the glyph draws with the cursor at (x, y): its set ones, in an accent's
    // top rows only
    template <typename Plot>
    void PlotGlyph(const TextFont::Glyph& glyph, int x, int y, Plot&& plot)
    {
        const int rows = glyph.overlay ? OVERLAY_ROWS : GLYPH_HEIGHT;
        for (int row = 0; row < rows; ++row)
        {
            for (int col = 0; col < GLYPH_COLUMNS; ++col)
            {
                if (glyph.pixels[static_cast<std::size_t>(row * GLYPH_WIDTH + col)])
                {
                    plot(x + col, y + row);
                }
            }
        }
    }

    // print(glyph) for each glyph a character prints, in turn: its own; those of the characters it is
    // printed as (the German ss: two capital S); the replacement (U+007F's box) for one no font has; or
    // none without even that
    template <typename Print>
    void ForEachGlyph(const TextFont& font, char32_t c, Print&& print)
    {
        const TextFont::Glyph* glyph = font.FindOrReplacement(c);
        if (!glyph)
        {
            return;
        }
        if (glyph->printed_as.empty())
        {
            print(*glyph);
            return;
        }
        for (const char32_t replacement : glyph->printed_as)
        {
            if (replacement != c)
            {
                ForEachGlyph(font, replacement, print);
            }
        }
    }
}

#endif // _DIALOGUE_GLYPH_PLOTTER_H_
