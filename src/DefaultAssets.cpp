#include "DefaultAssets.h"

#include "AssetFiles.h"

#include <SDL3/SDL.h>

#include <stdexcept>
#include <string>

namespace
{
    constexpr int SPACE_ADVANCE = 8;
    // The ASCII fonts' glyphs, in order: the printable characters and DEL (shown for unknown ones)
    constexpr char32_t ASCII_FIRST = U' ';
    constexpr std::size_t ASCII_COUNT = TextFont::REPLACEMENT - ASCII_FIRST + 1;

    TileImages ReadFont(const AssetFiles& files, const std::string& name, int width, int height)
    {
        TileImages glyphs = ReadTileImages(files, "graphics/fonts/" + name);
        if (glyphs.width != width || glyphs.height != height || glyphs.bpp != 1 || glyphs.tiles.empty())
        {
            throw std::runtime_error("graphics/fonts/" + name + ".yaml in " + files.GetName() + " does not describe " +
                std::to_string(width) + "x" + std::to_string(height) + " 1bpp glyphs");
        }
        return glyphs;
    }

    // A glyph for every ASCII character, the font's starting point. Only the space needs telling
    // apart: the rest are measured as they are printed. (A ROM's font, merged over it, marks its
    // own release's special characters: the talk marker, the ellipsis dot and so on.)
    void SetAsciiGlyphs(TextFont& font, const AssetFiles& files, const std::string& name, bool main)
    {
        const TileImages glyphs = ReadFont(files, name, font.GetGlyphWidth(), font.GetGlyphHeight());
        if (glyphs.tiles.size() != ASCII_COUNT)
        {
            throw std::runtime_error("graphics/fonts/" + name + ".yaml in " + files.GetName() + " does not have " +
                std::to_string(ASCII_COUNT) + " glyphs, one for each character from U+0020 to U+007F");
        }
        for (std::size_t i = 0; i < ASCII_COUNT; ++i)
        {
            TextFont::Glyph glyph;
            glyph.pixels = glyphs.tiles[i];
            const char32_t c = ASCII_FIRST + static_cast<char32_t>(i);
            if (main && c == U' ')
            {
                glyph.advance = SPACE_ADVANCE;
                glyph.silent = true;
            }
            font.Set(c, std::move(glyph));
        }
    }
}

std::filesystem::path GetAssetsPath()
{
#ifdef __EMSCRIPTEN__
    return "/assets";
#else
    // SDL gives UTF-8, which a narrow std::filesystem::path would read in the ANSI code page on Windows
    const char* base = SDL_GetBasePath();
    const std::string utf8 = base ? base : "";
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end())) / "assets";
#endif
}

DefaultAssets LoadDefaultAssets(const std::filesystem::path& assets_path)
{
    // The same layout as an assets archive
    const FolderFiles files(assets_path);
    DefaultAssets assets{TextFont(16, 15), TextFont(8, 8)};
    SetAsciiGlyphs(assets.main_font, files, "MainFont_ASCII", true);
    SetAsciiGlyphs(assets.menu_font, files, "MenuFont_ASCII", false);
    return assets;
}
