#ifndef _GAME_TEXT_H_
#define _GAME_TEXT_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// A character of game text, independent of any ROM's character codes: either a printable
// character (a Unicode code point, looked up in a TextFont by character), or a control code.
//
// Each release numbers its characters differently (the Japanese font has kana where the English one
// has lower case, the German one has no lower case at all...), so text from a ROM is converted from
// its character codes to characters when it is loaded. Text written for the engine itself can then be
// printed with any ROM's font, and a ROM's text with the engine's own font where the ROM lacks a glyph.
struct TextChar
{
    // Control codes, numbered from the string-begin (end of string) marker, as they are in every
    // release (liblandstalker's CONTROL_CHAR_OFFSETS): code = the release's CHR_STR_BEGIN + offset
    enum class Control : uint8_t
    {
        STRING_BEGIN = 0,      // Ends the string
        SELECTION_POINT,       // No-op down arrow; continues the current line at the start of a string
        NEWLINE_IF_NEEDED,
        NEWLINE,
        PAUSE_1S_NO_SKIP,
        INSERT_NUMBER,
        INSERT_SPEAKER_NAME,
        NOOP_1,
        NOOP_2,
        WAIT_FOR_INPUT,
        INSERT_ITEM_NAME,
        POP_NAME,
        SET_COLOUR_ALT_1,
        CONTINUE_PROMPT,
        NEWLINE_AND_PROMPT,
        PAUSE_1S_SKIPPABLE,
        PAUSE_1_5S_SKIPPABLE,
        PAUSE_2S_SKIPPABLE,
        SET_COLOUR_ALT_2,
        SET_COLOUR,
        HYPHENATION_POINT,     // Word-wrap hints, found in item and character names
        BREAKING_SPACE,
        BREAK_POINT,
        COUNT
    };

    bool control = false;
    char32_t value = 0; // The character, or the Control

    static TextChar Char(char32_t c) { return {false, c}; }
    static TextChar Ctrl(Control code) { return {true, static_cast<char32_t>(code)}; }
    Control GetControl() const { return static_cast<Control>(value); }
    bool Is(Control code) const { return control && value == static_cast<char32_t>(code); }
    bool Is(char32_t c) const { return !control && value == c; }
    bool operator==(const TextChar& rhs) const = default;
};

using GameText = std::vector<TextChar>;

// Text written for the engine, in UTF-8: each character printed as it is, except that a line feed is
// the NEWLINE control code
GameText TextFromUtf8(std::string_view utf8);

// The same, with the text format's control codes in braces (liblandstalker's names, as Control's:
// {NEWLINE}, {WAIT_FOR_INPUT}, {INSERT_SPEAKER_NAME}...): the engine's own texts, and a Lua
// cutscene's say. A brace that names no code is printed as it is.
GameText TextFromCodes(std::string_view utf8);
// The text format's name of a control code ("" past COUNT)
std::string_view ControlName(TextChar::Control code);

// UTF-8 conversions. Malformed UTF-8 decodes to U+FFFD.
std::u32string Utf8ToUtf32(std::string_view utf8);
std::string Utf32ToUtf8(std::u32string_view utf32);
std::u32string WideToUtf32(std::wstring_view wide);

#endif // _GAME_TEXT_H_
