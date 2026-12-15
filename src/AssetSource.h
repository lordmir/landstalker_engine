#ifndef _ASSET_SOURCE_H_
#define _ASSET_SOURCE_H_

#include "GameText.h"
#include "TextEncoding.h"
#include "TileImages.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace Landstalker
{
    class Tilemap2D;
}

// A 2D tilemap as the VDP sees it: each entry holds the absolute tile index (bits 0-10)
// plus the horizontal (bit 11) and vertical (bit 12) flip flags.
struct TilemapData
{
    static constexpr uint16_t INDEX_MASK = 0x07FF;
    static constexpr uint16_t HFLIP = 0x0800;
    static constexpr uint16_t VFLIP = 0x1000;

    std::size_t width = 0;
    std::size_t height = 0;
    uint16_t base = 0; // VRAM tile the map's own tileset is loaded at
    std::vector<uint16_t> tiles;
};

// Where the game's assets come from: a Landstalker ROM (RomAssets), or an assets archive made from
// one by extract_assets (ArchiveAssets). Assets are looked up by their liblandstalker names, e.g.
// "MainFont", the same whatever the source.
class AssetSource
{
public:
    virtual ~AssetSource() = default;

    virtual std::string GetDescription() const = 0;
    // True for the English-language (US/UK) releases, whose string ids the demo script uses
    virtual bool IsEnglish() const = 0;

    // A tileset or font, one image per tile
    virtual TileImages GetTileImages(const std::string& name) const = 0;
    // Genesis-format (0BGR) colours
    virtual std::vector<uint16_t> GetPalette(const std::string& name) const = 0;
    virtual TilemapData GetTextboxTilemap(const std::string& name) const = 0;

    // How the source's release encodes text, for merging its fonts into the engine's
    const TextEncoding& GetTextEncoding() const { return *encoding; }

    // Text, converted from the release's character codes (see GameText), without the end-of-string marker
    std::size_t GetMainStringCount() const { return strings.main.size(); }
    GameText GetMainString(std::size_t index) const;
    // Name of character id: 1000+ are the special characters (Nigel, Friday...), the rest index
    // the character name table, with out-of-range ids getting the default name (cf. GetChrName)
    GameText GetCharacterName(uint16_t id) const;
    // Item name for ids below $40, menu string (id - $40) otherwise (cf. LoadUncompressedString)
    GameText GetItemOrMenuString(uint16_t id) const;
    // Voice blip sound effect of special character id (1000+), 0 if none
    uint8_t GetTalkSoundEffect(uint16_t id) const;

protected:
    // The string tables the dialogue uses, all converted when the source is opened
    struct Strings
    {
        std::vector<GameText> main;
        std::vector<GameText> character_names;
        std::vector<GameText> special_names;
        GameText default_name;
        std::vector<GameText> item_names;
        std::vector<GameText> menu;
        std::vector<uint8_t> talk_sfx; // For each special character
    };

    // How far the dialogue's space moves the cursor: wider in the Japanese release (glyphrender.asm)
    static int GetSpaceAdvance(bool japanese) { return japanese ? 11 : 8; }
    static TilemapData ToTilemapData(const Landstalker::Tilemap2D& map);

    std::unique_ptr<TextEncoding> encoding;
    Strings strings;
};

// Open a ROM or an assets archive, telling them apart by their contents. Throws, with a message for
// the user, if the file is neither, or can't be used.
std::shared_ptr<const AssetSource> OpenAssetSource(const std::filesystem::path& path);

#endif // _ASSET_SOURCE_H_
