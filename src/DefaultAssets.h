#ifndef _DEFAULT_ASSETS_H_
#define _DEFAULT_ASSETS_H_

#include "TextEncoding.h"
#include "TextFont.h"

#include <filesystem>
#include <memory>

// The engine's own assets, shipped with it in the assets folder (in the assets archive layout,
// docs/assets_format.md): the English main and menu fonts and the English charset. They are what text
// is printed with until a ROM is loaded, and where the ROM's fonts have no glyph for a character.
struct DefaultAssets
{
    TextFont main_font;
    TextFont menu_font;
    std::shared_ptr<const TextEncoding> encoding; // The English charset
};

// The assets folder: next to the executable, or /assets in the web build's virtual file system
std::filesystem::path GetAssetsPath();

// Throws if a file is missing or unreadable
DefaultAssets LoadDefaultAssets(const std::filesystem::path& assets_path);

#endif // _DEFAULT_ASSETS_H_
