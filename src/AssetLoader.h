#ifndef _ASSET_LOADER_H_
#define _ASSET_LOADER_H_

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace Landstalker
{
    class Rom;
    class GraphicsData;
    class StringData;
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

// Extracts game assets from a Landstalker ROM, by their liblandstalker name (e.g. "MainFont").
class AssetLoader
{
public:
    explicit AssetLoader(const std::filesystem::path& rom_path);
    ~AssetLoader();

    std::string GetRomDescription() const;
    // True for the English-language (US/UK) releases, the only ones the text engine supports so far
    bool IsEnglish() const;

    // Raw tile data as stored in the ROM, decompressed: for 8px-wide tiles, the packed
    // MSB-first layout Texture expects
    std::vector<uint8_t> GetTilesetPixels(const std::string& name) const;
    // Genesis-format (0BGR) colours
    std::vector<uint16_t> GetPalette(const std::string& name) const;
    TilemapData GetTextboxTilemap(const std::string& name) const;

    // Text, as the game's character codes: glyph indices below the control-code range, and
    // control codes from it, exactly as stored in the ROM (without the end-of-string marker).
    std::size_t GetMainStringCount() const;
    std::vector<uint16_t> GetMainString(std::size_t index) const;
    // Name of character id: 1000+ are the special characters (Nigel, Friday...), the rest index
    // the character name table, with out-of-range ids getting the default name (cf. GetChrName)
    std::vector<uint16_t> GetCharacterName(uint16_t id) const;
    // Item name for ids below $40, menu string (id - $40) otherwise (cf. LoadUncompressedString)
    std::vector<uint16_t> GetItemOrMenuString(uint16_t id) const;
    // Voice blip sound effect of special character id (1000+), 0 if none
    uint8_t GetTalkSoundEffect(uint16_t id) const;

private:
    std::vector<uint16_t> ToCharacterCodes(const std::wstring& str) const;

    std::unique_ptr<Landstalker::Rom> rom;
    std::unique_ptr<Landstalker::GraphicsData> graphics_data;
    std::unique_ptr<Landstalker::StringData> string_data;
};

#endif // _ASSET_LOADER_H_
