#include "TextEncoding.h"

#include <landstalker/text/Charset.h>

#include <algorithm>

namespace
{
    // Codes the dialogue's glyph renderer treats specially in every release (glyphrender.asm)
    constexpr uint8_t CODE_OVERLAY_1 = 0x7B;      // Accents (the Japanese voicing marks): drawn over the
    constexpr uint8_t CODE_OVERLAY_2 = 0x7C;      // next character, top four rows only, without advancing
    constexpr uint8_t CODE_FULL_WIDTH = 0x80;     // Always advances the full 12px (Japanese)
    constexpr int FULL_WIDTH_ADVANCE = 12;

    std::map<uint8_t, std::u32string> ToEntries(const Landstalker::LSString::CharacterSet& charset)
    {
        std::map<uint8_t, std::u32string> out;
        for (const auto& [code, str] : charset)
        {
            if (!str.empty())
            {
                out[code] = WideToUtf32(str);
            }
        }
        return out;
    }

    int HexDigit(char32_t c)
    {
        if (c >= U'0' && c <= U'9') return static_cast<int>(c - U'0');
        if (c >= U'A' && c <= U'F') return static_cast<int>(c - U'A' + 10);
        if (c >= U'a' && c <= U'f') return static_cast<int>(c - U'a' + 10);
        return -1;
    }
}

TextEncoding::TextEncoding(const Landstalker::Charset::Charsets& charsets, int space_advance)
    : main(MakeCodePage(ToEntries(charsets.main)))
    , menu(MakeCodePage(ToEntries(charsets.menu)))
    , string_begin(charsets.eos_marker)
    , space_advance(space_advance)
{
    // liblandstalker combines a voicing mark and the kana after it into one character (ApplyDiacritics),
    // so split them again to get back to the codes as stored
    for (const auto& [mark, combinations] : charsets.diacritics)
    {
        for (const auto& [base, composed] : combinations)
        {
            decompositions[WideToUtf32(composed)] = WideToUtf32(mark + base);
        }
    }
    for (const auto& constant : charsets.constants)
    {
        constants.emplace_back(constant.name, constant.value);
    }
}

TextEncoding::CodePage TextEncoding::MakeCodePage(const std::map<uint8_t, std::u32string>& entries)
{
    CodePage page;
    std::u32string claimed;
    for (const auto& [code, str] : entries)
    {
        // A character that two codes stand for (an edited charset could list one twice) belongs to the
        // first; the other code gets a private-use character, so each keeps its own glyph
        if (str.size() == 1 && claimed.find(str[0]) == std::u32string::npos)
        {
            page.chars[code] = str[0];
            claimed.push_back(str[0]);
        }
        page.codes.emplace(str, code); // Keeps the lowest code
        page.longest_entry = std::max(page.longest_entry, str.size());
    }
    return page;
}

char32_t TextEncoding::CharOf(const CodePage& page, uint8_t code) const
{
    return page.chars[code].value_or(PRIVATE_USE_BASE + code);
}

std::optional<uint8_t> TextEncoding::FindConstant(const char* name) const
{
    for (const auto& [constant, value] : constants)
    {
        if (constant == name && value >= 0 && value <= 0xFF)
        {
            return static_cast<uint8_t>(value);
        }
    }
    return std::nullopt;
}

// Back to character codes: escapes, then the longest charset entry that matches. The inverse of
// liblandstalker's decoding (LSString::DecodeChar, ApplyDiacritics).
std::vector<TextEncoding::EncodedChar> TextEncoding::Encode(std::u32string_view decoded, const CodePage& page) const
{
    std::u32string str;
    for (const char32_t c : decoded)
    {
        const std::u32string one(1, c);
        auto it = decompositions.find(one);
        if (it != decompositions.end() && page.codes.find(one) == page.codes.end())
        {
            str += it->second;
        }
        else
        {
            str.push_back(c);
        }
    }

    std::vector<EncodedChar> out;
    std::size_t i = 0;
    while (i < str.size())
    {
        if (str[i] == U'{' && i + 3 < str.size() && str[i + 3] == U'}' && HexDigit(str[i + 1]) >= 0 && HexDigit(str[i + 2]) >= 0)
        {
            out.push_back(EncodedChar(std::in_place_type<uint8_t>, static_cast<uint8_t>(HexDigit(str[i + 1]) * 16 + HexDigit(str[i + 2]))));
            i += 4;
            continue;
        }
        bool found = false;
        for (std::size_t len = std::min(page.longest_entry, str.size() - i); len > 0 && !found; --len)
        {
            const auto it = page.codes.find(std::u32string(str.substr(i, len)));
            if (it != page.codes.end())
            {
                out.push_back(EncodedChar(std::in_place_type<uint8_t>, it->second));
                i += len;
                found = true;
            }
        }
        if (!found)
        {
            // Not in the charset: liblandstalker never decodes to one of these, but an edited
            // archive's strings can have any character
            out.push_back(EncodedChar(std::in_place_type<char32_t>, str[i]));
            ++i;
        }
    }
    return out;
}

TextChar TextEncoding::CodeToChar(uint8_t code) const
{
    if (code >= string_begin)
    {
        return {true, static_cast<char32_t>(code - string_begin)};
    }
    return TextChar::Char(CharOf(main, code));
}

GameText TextEncoding::Decode(const std::wstring& str) const
{
    return Decode(WideToUtf32(str));
}

GameText TextEncoding::Decode(std::u32string_view str) const
{
    GameText out;
    for (const EncodedChar& piece : Encode(str, main))
    {
        if (const uint8_t* code = std::get_if<uint8_t>(&piece))
        {
            out.push_back(CodeToChar(*code));
        }
        else
        {
            out.push_back(TextChar::Char(std::get<char32_t>(piece)));
        }
    }
    return out;
}

void TextEncoding::MergeMainFont(TextFont& font, const TileImages& glyphs) const
{
    Merge(font, main, glyphs, true);
}

void TextEncoding::MergeMenuFont(TextFont& font, const TileImages& glyphs) const
{
    Merge(font, menu, glyphs, false);
}

// Resize the font to the glyphs' size, if they differ, lining the existing glyphs up with the new ones
// by the bottom of a character both have (the glyphs sit at different heights in their cells: the
// French and German menu fonts leave room above for accents)
void TextEncoding::FitFont(TextFont& font, const CodePage& page, const TileImages& glyphs) const
{
    if (glyphs.width == font.GetGlyphWidth() && glyphs.height == font.GetGlyphHeight())
    {
        return;
    }
    auto bottom_row = [](const std::vector<uint8_t>& pixels, int width) -> std::optional<int>
    {
        for (int i = static_cast<int>(pixels.size()) - 1; i >= 0; --i)
        {
            if (pixels[i])
            {
                return i / width;
            }
        }
        return std::nullopt;
    };
    int dy = (glyphs.height - font.GetGlyphHeight()) / 2;
    for (const char32_t reference : {U'A', U'0', U'?'})
    {
        const auto* existing = font.Find(reference);
        const auto code = page.codes.find(std::u32string(1, reference));
        if (!existing || code == page.codes.end() || code->second >= glyphs.tiles.size())
        {
            continue;
        }
        const auto from = bottom_row(existing->pixels, font.GetGlyphWidth());
        const auto to = bottom_row(glyphs.tiles[code->second], glyphs.width);
        if (from && to)
        {
            dy = *to - *from;
            break;
        }
    }
    font.Resize(glyphs.width, glyphs.height, 0, dy);
}

void TextEncoding::Merge(TextFont& font, const CodePage& page, const TileImages& font_glyphs, bool is_main) const
{
    FitFont(font, page, font_glyphs);
    const auto& glyphs = font_glyphs.tiles;
    const auto space = FindConstant("CHR_SPACE").value_or(0);
    const auto ellipsis_dot = FindConstant("CHR_ELLIPSIS_DOT");
    const auto begin_talk = FindConstant("CHR_BEGIN_TALK");
    const auto ss = FindConstant("CHR_SS");
    const auto uppercase_s = FindConstant("CHR_UPPERCASE_S");

    for (std::size_t i = 0; i < glyphs.size() && i < 256; ++i)
    {
        const auto code = static_cast<uint8_t>(i);
        // In the dialogue, codes from the string-begin marker up are control codes, never printed
        if (is_main && code >= string_begin)
        {
            break;
        }
        TextFont::Glyph glyph;
        glyph.pixels = glyphs[i];
        const char32_t c = CharOf(page, code);
        if (is_main)
        {
            if (code == space)
            {
                glyph.advance = space_advance;
                glyph.silent = true;
            }
            if (code == CODE_FULL_WIDTH)
            {
                glyph.advance = FULL_WIDTH_ADVANCE;
            }
            glyph.overlay = code == CODE_OVERLAY_1 || code == CODE_OVERLAY_2;
            glyph.silent = glyph.silent || code == ellipsis_dot;
            if (code == begin_talk)
            {
                glyph.begins_talk = true;
                font.SetTalkMarker(c);
            }
            if (code == ss && uppercase_s)
            {
                // The German main font is capitals only, so its ss prints as "SS"
                glyph.printed_as = std::u32string(2, CharOf(page, *uppercase_s));
            }
        }
        font.Set(c, std::move(glyph));
    }
}
