#ifndef _ASSET_SOURCE_H_
#define _ASSET_SOURCE_H_

#include "GameText.h"
#include "RoomGraphics.h"
#include "SpriteGraphics.h"
#include "TextEncoding.h"
#include "TileImages.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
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

// Transient input to the Cube driver. Both sources use liblandstalker's audio export format.
struct SoundBank
{
    std::string instruments, parameters, samples;
    std::vector<uint8_t> pcm0, pcm1;
    std::map<uint8_t, std::string> tracks; // Driver command -> music or SFX YAML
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
    virtual SoundBank GetSoundBank() const = 0;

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

    // Rooms, by index (0 to GetRoomCount() - 1). An assets archive without rooms has none, and so
    // does a source whose room list can't be read: the rest of it still works, and
    // GetRoomsError() says what went wrong.
    virtual std::size_t GetRoomCount() const = 0;
    const std::string& GetRoomsError() const { return rooms_error; }
    // Throws std::out_of_range for a bad index, or std::runtime_error, naming the file, if the
    // room's data can't be read
    virtual RoomGraphics GetRoom(uint16_t index) const = 0;

    // Sprite id's graphics (0 is Nigel), or nothing if the source has none, as an assets archive
    // made before sprites were added doesn't. Throws std::out_of_range for an id the source
    // doesn't have, or std::runtime_error, naming the file, if they can't be read.
    virtual std::optional<SpriteSheet> GetSprite(uint8_t id) const = 0;
    // Palette line 2 as the game sets it for the player (LoadPlayerPalette, then UpdateEquipPal
    // with nothing equipped): DefaultPlayerPal, with ArmourPalSwaps:0 in colours 11-12 and
    // SwordPalSwaps:0 in 13-14. Colour 0 is transparent. Nothing if the source has no player
    // palettes; throws std::runtime_error if they can't be read.
    virtual std::optional<std::array<uint16_t, 16>> GetPlayerPalette() const = 0;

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
    // Throws std::runtime_error, starting with where, if the room's map uses a block its blocksets
    // don't have, or a block the map uses has a tile its tileset doesn't have (no release does
    // either: it would mean, e.g., a truncated blockset file)
    static void CheckRoomReferences(const RoomGraphics& room, const std::string& where);

    std::unique_ptr<TextEncoding> encoding;
    Strings strings;
    std::string rooms_error;
};

// Open a ROM or an assets archive, telling them apart by their contents. Throws, with a message for
// the user, if the file is neither, or can't be used.
std::shared_ptr<const AssetSource> OpenAssetSource(const std::filesystem::path& path);

#endif // _ASSET_SOURCE_H_
