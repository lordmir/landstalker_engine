#ifndef _ARCHIVE_ASSETS_H_
#define _ARCHIVE_ASSETS_H_

#include "AssetSource.h"

class AssetFiles;

namespace YAML
{
    class Node;
}

// Assets read from an assets archive: the ZIP file extract_assets makes from a ROM or the
// disassembly (docs/assets_format.md), which can be edited and loaded in its place
class ArchiveAssets : public AssetSource
{
public:
    // The newest archive format version this reads
    static constexpr int FORMAT_VERSION = 1;

    // Throws if the file isn't an assets archive this can read, or lacks a file the engine needs
    explicit ArchiveAssets(const std::filesystem::path& zip_path);
    // The same, from files already open (e.g. a folder laid out like an archive)
    explicit ArchiveAssets(std::unique_ptr<AssetFiles> files);
    ~ArchiveAssets() override;

    std::string GetDescription() const override;
    bool IsEnglish() const override;
    SoundBank GetSoundBank() const override;
    TileImages GetTileImages(const std::string& name) const override;
    std::vector<uint16_t> GetPalette(const std::string& name) const override;
    TilemapData GetTextboxTilemap(const std::string& name) const override;
    std::size_t GetRoomCount() const override;
    RoomGraphics GetRoom(uint16_t index) const override;
    std::optional<SpriteSheet> GetSprite(uint8_t id) const override;
    std::optional<std::array<uint16_t, 16>> GetPlayerPalette() const override;

private:
    std::vector<GameText> ReadStrings(const std::string& path) const;
    std::vector<uint8_t> ReadTalkSfx() const;
    // nullopt if the archive has no such list
    std::optional<std::vector<std::string>> ReadNames(const std::string& path, const char* kind, std::size_t max_count) const;
    std::vector<RoomBlock> ReadBlockset(const std::string& name) const;
    void ReadPaletteSlots(const std::string& name, int first_slot, int last_slot, const char* kind,
        std::array<uint16_t, 16>& palette) const;
    std::array<uint16_t, 16> ReadRoomPalette(const std::string& name) const;
    RoomMap ReadRoomMap(const std::string& name) const;
    // The warps of room index, from its YAML; map is its map (loaded first), which tells which end
    // of a stairway it is in an archive whose warps have no direction
    std::vector<RoomWarp> ReadRoomWarps(const YAML::Node& room, uint16_t index, const RoomMap& map, const std::string& where) const;
    std::vector<RoomDoor> ReadRoomDoors(const YAML::Node& room, const std::string& where) const;
    // A room's fall_destination or climb_destination (key) from its YAML: nullopt for none
    std::optional<uint16_t> ReadRoomDestination(const YAML::Node& room, const char* key, const std::string& where) const;
    // The room a variant room stands in for, or the room's own index if it isn't one
    uint16_t ReadOriginalRoom(const YAML::Node& room, uint16_t index, const std::string& where) const;

    std::unique_ptr<AssetFiles> files;
    std::string description;
    bool english = false;
    std::vector<std::string> room_names; // From rooms/rooms.yaml, in room index order
    // From graphics/sprites/sprites.yaml, in sprite id order: nullopt if the archive has no sprites
    std::optional<std::vector<std::string>> sprite_names;
    std::string sprites_error; // Why sprites.yaml couldn't be read
};

#endif // _ARCHIVE_ASSETS_H_
