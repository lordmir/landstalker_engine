#ifndef _DEFAULT_ASSETS_H_
#define _DEFAULT_ASSETS_H_

#include "TextFont.h"

#include <filesystem>

// The engine's own assets, shipped with it in the assets folder (in the assets archive layout,
// docs/assets_format.md): ASCII main and menu fonts (MainFont_ASCII, MenuFont_ASCII: a glyph for each
// of the 96 characters from U+0020 to U+007F, U+007F being the one shown for a character no font
// has). A ROM's fonts are merged over them, through its charset; they are what's printed for any
// character the ROM's fonts lack.
struct DefaultAssets
{
    TextFont main_font;
    TextFont menu_font;
};

// The assets folder: next to the executable, or /assets in the web build's virtual file system
std::filesystem::path GetAssetsPath();

// Throws if a file is missing or unreadable
DefaultAssets LoadDefaultAssets(const std::filesystem::path& assets_path);

#endif // _DEFAULT_ASSETS_H_
