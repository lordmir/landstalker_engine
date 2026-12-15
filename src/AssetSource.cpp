#include "AssetSource.h"
#include "ArchiveAssets.h"
#include "AssetFiles.h"
#include "RomAssets.h"

#include <landstalker/2d_maps/Tilemap2DRLE.h>

#include <stdexcept>

static constexpr uint16_t SPECIAL_CHARACTER_BASE = 1000;
static constexpr uint16_t MENU_STRING_BASE = 0x40;

GameText AssetSource::GetMainString(std::size_t index) const
{
    if (index >= strings.main.size())
    {
        throw std::out_of_range("Main string " + std::to_string(index) + " does not exist");
    }
    return strings.main[index];
}

GameText AssetSource::GetCharacterName(uint16_t id) const
{
    if (id >= SPECIAL_CHARACTER_BASE)
    {
        const std::size_t special = id - SPECIAL_CHARACTER_BASE;
        if (special < strings.special_names.size())
        {
            return strings.special_names[special];
        }
    }
    else if (id < strings.character_names.size())
    {
        return strings.character_names[id];
    }
    return strings.default_name;
}

GameText AssetSource::GetItemOrMenuString(uint16_t id) const
{
    if (id < MENU_STRING_BASE)
    {
        return id < strings.item_names.size() ? strings.item_names[id] : GameText{};
    }
    const std::size_t menu = id - MENU_STRING_BASE;
    return menu < strings.menu.size() ? strings.menu[menu] : GameText{};
}

uint8_t AssetSource::GetTalkSoundEffect(uint16_t id) const
{
    if (id >= SPECIAL_CHARACTER_BASE && id - SPECIAL_CHARACTER_BASE < strings.talk_sfx.size())
    {
        return strings.talk_sfx[id - SPECIAL_CHARACTER_BASE];
    }
    // Other characters' voices depend on their sprite (SpriteIdToTalkSfx), not yet extracted
    return 0;
}

TilemapData AssetSource::ToTilemapData(const Landstalker::Tilemap2D& map)
{
    TilemapData out;
    out.width = map.GetWidth();
    out.height = map.GetHeight();
    out.base = static_cast<uint16_t>(map.GetBase());
    for (std::size_t y = 0; y < out.height; ++y)
    {
        for (std::size_t x = 0; x < out.width; ++x)
        {
            // liblandstalker stores indices relative to the base, modulo the 11-bit tile index
            const auto tile = map.GetTile(x, y);
            uint16_t value = (tile.GetIndex() + out.base) & TilemapData::INDEX_MASK;
            if (tile.Attributes().getAttribute(Landstalker::TileAttributes::Attribute::ATTR_HFLIP))
            {
                value |= TilemapData::HFLIP;
            }
            if (tile.Attributes().getAttribute(Landstalker::TileAttributes::Attribute::ATTR_VFLIP))
            {
                value |= TilemapData::VFLIP;
            }
            out.tiles.push_back(value);
        }
    }
    return out;
}

std::shared_ptr<const AssetSource> OpenAssetSource(const std::filesystem::path& path)
{
    if (ZipFiles::IsZipFile(path))
    {
        return std::make_shared<ArchiveAssets>(path);
    }
    return std::make_shared<RomAssets>(path);
}
