#ifndef _TEXT_FONT_H_
#define _TEXT_FONT_H_

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "TileImages.h"

// One of the game's 1bpp fonts - the dialogue's MainFont or the menus' MenuFont - with its glyphs
// looked up by character rather than by a ROM's character code.
//
// The engine starts from its own ASCII font (DefaultAssets, the assets folder), then merges in a
// ROM's font: the ROM's glyph replaces the default one for each character its charset has, and the
// characters only it has are added. Characters the ROM lacks keep the ASCII glyph, so English text
// written for the engine still prints with, say, the Japanese ROM loaded. A character no font has
// prints as REPLACEMENT's glyph (U+007F's box).
class TextFont
{
public:
    // The character whose glyph is shown for a character the font has none for
    static constexpr char32_t REPLACEMENT = U'\x7F';

    struct Glyph
    {
        std::vector<uint8_t> pixels;  // width x height, row-major: non-zero where the glyph is set
        // How the dialogue's text engine treats the character (unused by the menu font)
        std::optional<int> advance;   // Fixed cursor advance, instead of measuring the glyph
        bool overlay = false;         // Accent drawn over the next character: top rows only, no advance
        bool silent = false;          // Makes no voice blip: the space and the ellipsis dot
        bool begins_talk = false;     // Switches talk mode on when printed (the colon after a speaker name)
        std::u32string printed_as;    // Printed as these characters instead (the German ss)
    };

    TextFont(int glyph_width, int glyph_height);

    int GetGlyphWidth() const { return glyph_width; }
    int GetGlyphHeight() const { return glyph_height; }

    // Change the glyph size, moving every glyph by (dx, dy) within the new size, cropping if need be
    // (the French and German menu fonts are 8x16, the others 8x8)
    void Resize(int new_width, int new_height, int dx, int dy);

    // nullptr if the font has no glyph for the character
    const Glyph* Find(char32_t c) const;
    // The character's glyph, or REPLACEMENT's if it has none (nullptr if neither has one)
    const Glyph* FindOrReplacement(char32_t c) const;
    // Add the glyph, or replace the character's existing one
    void Set(char32_t c, Glyph glyph);
    // Every character with a glyph, in the order first added
    const std::u32string& GetCharacters() const { return characters; }
    std::size_t GetGlyphCount() const { return characters.size(); }

    // The character the text engine prints after a speaker's name to begin their speech
    char32_t GetTalkMarker() const { return talk_marker; }
    void SetTalkMarker(char32_t c) { talk_marker = c; }

    // The glyphs as tiles for a Texture, in GetCharacters() order: 1bpp, each row packed MSB first
    // (glyph_width must be a multiple of 8)
    std::vector<uint8_t> PackTiles() const;

private:
    int glyph_width;
    int glyph_height;
    std::u32string characters;
    std::unordered_map<char32_t, Glyph> glyphs;
    char32_t talk_marker = U':';
};

#endif // _TEXT_FONT_H_
