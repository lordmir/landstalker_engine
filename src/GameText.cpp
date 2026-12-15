#include "GameText.h"

namespace
{
    constexpr char32_t REPLACEMENT_CHARACTER = 0xFFFD;
}

GameText TextFromUtf8(std::string_view utf8)
{
    GameText out;
    for (const char32_t c : Utf8ToUtf32(utf8))
    {
        out.push_back(c == U'\n' ? TextChar::Ctrl(TextChar::Control::NEWLINE) : TextChar::Char(c));
    }
    return out;
}

std::u32string Utf8ToUtf32(std::string_view utf8)
{
    std::u32string out;
    std::size_t i = 0;
    while (i < utf8.size())
    {
        const auto lead = static_cast<unsigned char>(utf8[i]);
        int length = 0;
        char32_t c = 0;
        if (lead < 0x80)
        {
            length = 1;
            c = lead;
        }
        else if ((lead & 0xE0) == 0xC0)
        {
            length = 2;
            c = lead & 0x1F;
        }
        else if ((lead & 0xF0) == 0xE0)
        {
            length = 3;
            c = lead & 0x0F;
        }
        else if ((lead & 0xF8) == 0xF0)
        {
            length = 4;
            c = lead & 0x07;
        }
        bool valid = length > 0 && i + length <= utf8.size();
        for (int j = 1; valid && j < length; ++j)
        {
            const auto cont = static_cast<unsigned char>(utf8[i + j]);
            valid = (cont & 0xC0) == 0x80;
            c = (c << 6) | (cont & 0x3F);
        }
        // Reject overlong forms, surrogates and values past U+10FFFF
        static constexpr char32_t MIN_VALUE[] = {0, 0, 0x80, 0x800, 0x10000};
        if (valid && (c < MIN_VALUE[length] || (c >= 0xD800 && c <= 0xDFFF) || c > 0x10FFFF))
        {
            valid = false;
        }
        if (valid)
        {
            out.push_back(c);
            i += length;
        }
        else
        {
            out.push_back(REPLACEMENT_CHARACTER);
            ++i;
        }
    }
    return out;
}

std::string Utf32ToUtf8(std::u32string_view utf32)
{
    std::string out;
    for (char32_t c : utf32)
    {
        if ((c >= 0xD800 && c <= 0xDFFF) || c > 0x10FFFF)
        {
            c = REPLACEMENT_CHARACTER;
        }
        if (c < 0x80)
        {
            out.push_back(static_cast<char>(c));
        }
        else if (c < 0x800)
        {
            out.push_back(static_cast<char>(0xC0 | (c >> 6)));
            out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
        else if (c < 0x10000)
        {
            out.push_back(static_cast<char>(0xE0 | (c >> 12)));
            out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
        else
        {
            out.push_back(static_cast<char>(0xF0 | (c >> 18)));
            out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
    }
    return out;
}

std::u32string WideToUtf32(std::wstring_view wide)
{
    std::u32string out;
    if constexpr (sizeof(wchar_t) >= 4)
    {
        for (const wchar_t c : wide)
        {
            out.push_back(static_cast<char32_t>(c));
        }
    }
    else
    {
        // UTF-16 (Windows)
        for (std::size_t i = 0; i < wide.size(); ++i)
        {
            const auto unit = static_cast<char32_t>(static_cast<uint16_t>(wide[i]));
            if (unit >= 0xD800 && unit <= 0xDBFF && i + 1 < wide.size())
            {
                const auto low = static_cast<char32_t>(static_cast<uint16_t>(wide[i + 1]));
                if (low >= 0xDC00 && low <= 0xDFFF)
                {
                    out.push_back(0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00));
                    ++i;
                    continue;
                }
            }
            out.push_back((unit >= 0xD800 && unit <= 0xDFFF) ? REPLACEMENT_CHARACTER : unit);
        }
    }
    return out;
}
