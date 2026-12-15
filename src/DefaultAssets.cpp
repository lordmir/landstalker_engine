#include "DefaultAssets.h"

#include "AssetFiles.h"

#include <landstalker/text/Charset.h>

#include <SDL3/SDL.h>

#include <stdexcept>
#include <string>

namespace
{
    constexpr int SPACE_ADVANCE = 8;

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
    DefaultAssets assets{TextFont(16, 15), TextFont(8, 8),
        std::make_shared<TextEncoding>(ReadCharsets(files, "strings/charset.yaml"), SPACE_ADVANCE)};
    assets.encoding->MergeMainFont(assets.main_font, ReadFont(files, "MainFont", 16, 15));
    assets.encoding->MergeMenuFont(assets.menu_font, ReadFont(files, "MenuFont", 8, 8));
    return assets;
}
