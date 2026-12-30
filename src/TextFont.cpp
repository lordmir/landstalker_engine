#include "TextFont.h"

#include <stdexcept>

TextFont::TextFont(int glyph_width, int glyph_height)
    : glyph_width(glyph_width)
    , glyph_height(glyph_height)
{
    if (glyph_width <= 0 || glyph_height <= 0)
    {
        throw std::invalid_argument("Bad glyph size");
    }
}

void TextFont::Resize(int new_width, int new_height, int dx, int dy)
{
    if (new_width <= 0 || new_height <= 0)
    {
        throw std::invalid_argument("Bad glyph size");
    }
    for (auto& [c, glyph] : glyphs)
    {
        std::vector<uint8_t> pixels(new_width * new_height, 0);
        for (int y = 0; y < glyph_height; ++y)
        {
            for (int x = 0; x < glyph_width; ++x)
            {
                const int nx = x + dx;
                const int ny = y + dy;
                if (nx >= 0 && nx < new_width && ny >= 0 && ny < new_height)
                {
                    pixels[ny * new_width + nx] = glyph.pixels[y * glyph_width + x];
                }
            }
        }
        glyph.pixels = std::move(pixels);
    }
    glyph_width = new_width;
    glyph_height = new_height;
}

const TextFont::Glyph* TextFont::Find(char32_t c) const
{
    const auto it = glyphs.find(c);
    return it == glyphs.end() ? nullptr : &it->second;
}

const TextFont::Glyph* TextFont::FindOrReplacement(char32_t c) const
{
    const Glyph* glyph = Find(c);
    return glyph ? glyph : Find(REPLACEMENT);
}

void TextFont::Set(char32_t c, Glyph glyph)
{
    if (glyph.pixels.size() != static_cast<std::size_t>(glyph_width * glyph_height))
    {
        throw std::invalid_argument("Glyph is not " + std::to_string(glyph_width) + "x" + std::to_string(glyph_height));
    }
    if (glyphs.find(c) == glyphs.end())
    {
        characters.push_back(c);
    }
    glyphs[c] = std::move(glyph);
}

std::vector<uint8_t> TextFont::PackTiles() const
{
    if (glyph_width % 8 != 0)
    {
        throw std::logic_error("Only fonts a whole number of bytes wide can be packed");
    }
    const int row_bytes = glyph_width / 8;
    std::vector<uint8_t> out(characters.size() * row_bytes * glyph_height, 0);
    std::size_t pos = 0;
    for (const char32_t c : characters)
    {
        const auto& pixels = glyphs.at(c).pixels;
        for (int y = 0; y < glyph_height; ++y)
        {
            for (int x = 0; x < glyph_width; ++x)
            {
                if (pixels[y * glyph_width + x])
                {
                    out[pos + y * row_bytes + x / 8] |= static_cast<uint8_t>(0x80 >> (x % 8));
                }
            }
        }
        pos += row_bytes * glyph_height;
    }
    return out;
}
