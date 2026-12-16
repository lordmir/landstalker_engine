#ifndef _ROM_ASSETS_H_
#define _ROM_ASSETS_H_

#include "AssetSource.h"

namespace Landstalker
{
    class Rom;
    class GraphicsData;
    class RoomData;
    class SpriteData;
    class StringData;
}

// Assets extracted at runtime from a Landstalker ROM, with liblandstalker
class RomAssets : public AssetSource
{
public:
    // Throws if the file isn't a ROM liblandstalker can read (see ValidateLandstalkerRom)
    explicit RomAssets(const std::filesystem::path& rom_path);
    ~RomAssets() override;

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
    std::unique_ptr<Landstalker::Rom> rom;
    std::unique_ptr<Landstalker::GraphicsData> graphics_data;
    std::unique_ptr<Landstalker::StringData> string_data;
    std::unique_ptr<Landstalker::RoomData> room_data;
    std::unique_ptr<Landstalker::SpriteData> sprite_data;
    std::string sprites_error; // Why sprite_data couldn't be read
    unsigned int sprite_count = 0;
};

#endif // _ROM_ASSETS_H_
