#ifndef _TEXT_ENCODING_H_
#define _TEXT_ENCODING_H_

#include "GameText.h"
#include "TextFont.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace Landstalker::Charset
{
    struct Charsets;
}

// How one release encodes text - which character each of its character codes stands for - built
// from liblandstalker's charsets (a ROM's, or an assets archive's strings/charset.yaml).
//
// It converts the release's strings into GameText, and merges the release's fonts into the engine's.
class TextEncoding
{
public:
    // A code's character when its charset has none (or the character is already another code's):
    // U+E000 + code, so that the code's glyph can still be found
    static constexpr char32_t PRIVATE_USE_BASE = 0xE000;

    // space_advance: how far the dialogue's space moves the cursor (8, or 11 in the Japanese release)
    TextEncoding(const Landstalker::Charset::Charsets& charsets, int space_advance);

    // A string as liblandstalker decodes it - with the main charset, which it uses for every string
    // table the dialogue prints, item names and menu strings included - as text. Codes from the
    // string-begin marker up are control codes; liblandstalker's "{XX}" escapes are taken as code XX.
    // A character the charset doesn't have (only in an edited archive's strings) is kept as it is,
    // for the engine's fonts: their ASCII glyph, or the replacement box.
    GameText Decode(const std::wstring& str) const;
    GameText Decode(std::u32string_view str) const;

    // Merge a release's fonts into the engine's. A font of another size than the engine's (the French
    // and German menu fonts) resizes it, with the existing glyphs moved to line up with the new ones.
    void MergeMainFont(TextFont& font, const TileImages& glyphs) const;
    void MergeMenuFont(TextFont& font, const TileImages& glyphs) const;

    uint8_t GetStringBegin() const { return string_begin; }

private:
    // One charset (main or menu): code <-> characters
    struct CodePage
    {
        std::array<std::optional<char32_t>, 256> chars;    // Each code's character
        std::map<std::u32string, uint8_t> codes;             // Charset entry -> its (lowest) code
        std::size_t longest_entry = 1;
    };

    static CodePage MakeCodePage(const std::map<uint8_t, std::u32string>& entries);
    // Each piece of the string: one of the release's character codes, or a character its charset
    // doesn't have
    using EncodedChar = std::variant<uint8_t, char32_t>;
    std::vector<EncodedChar> Encode(std::u32string_view str, const CodePage& page) const;
    TextChar CodeToChar(uint8_t code) const;
    char32_t CharOf(const CodePage& page, uint8_t code) const;
    void Merge(TextFont& font, const CodePage& page, const TileImages& glyphs, bool main) const;
    void FitFont(TextFont& font, const CodePage& page, const TileImages& glyphs) const;
    std::optional<uint8_t> FindConstant(const char* name) const;

    CodePage main;
    CodePage menu;
    uint8_t string_begin;
    int space_advance;
    std::map<std::u32string, std::u32string> decompositions; // Composed kana -> mark + kana, as encoded
    std::vector<std::pair<std::string, int>> constants;      // CHR_* code constants
};

#endif // _TEXT_ENCODING_H_
