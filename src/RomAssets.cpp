#include "RomAssets.h"
#include "RomValidation.h"
#include "Utils.h"

#include <landstalker/main/GraphicsData.h>
#include <landstalker/main/Rom.h>
#include <landstalker/main/StringData.h>

#include <stdexcept>

RomAssets::RomAssets(const std::filesystem::path& rom_path)
{
    ValidateLandstalkerRom(rom_path);
    rom = std::make_unique<Landstalker::Rom>(rom_path.string());
    graphics_data = std::make_unique<Landstalker::GraphicsData>(*rom);
    string_data = std::make_unique<Landstalker::StringData>(*rom);
    encoding = std::make_unique<TextEncoding>(string_data->GetCharsets(),
        GetSpaceAdvance(rom->get_region() == Landstalker::RomOffsets::Region::JP));

    // liblandstalker decodes every one of these tables with the main charset
    const auto& sd = *string_data;
    for (std::size_t i = 0; i < sd.GetMainStringCount(); ++i)
    {
        strings.main.push_back(encoding->Decode(sd.GetMainString(i)));
    }
    for (std::size_t i = 0; i < sd.GetCharNameCount(); ++i)
    {
        strings.character_names.push_back(encoding->Decode(sd.GetCharName(i)));
    }
    for (std::size_t i = 0; i < sd.GetSpecialCharNameCount(); ++i)
    {
        strings.special_names.push_back(encoding->Decode(sd.GetSpecialCharName(i)));
        strings.talk_sfx.push_back(sd.GetSpecialCharTalkSfx(i));
    }
    strings.default_name = encoding->Decode(sd.GetDefaultCharName());
    for (std::size_t i = 0; i < sd.GetItemNameCount(); ++i)
    {
        strings.item_names.push_back(encoding->Decode(sd.GetItemName(i)));
    }
    for (std::size_t i = 0; i < sd.GetMenuStrCount(); ++i)
    {
        strings.menu.push_back(encoding->Decode(sd.GetMenuStr(i)));
    }
}

RomAssets::~RomAssets() = default;

std::string RomAssets::GetDescription() const
{
    return rom->get_description();
}

bool RomAssets::IsEnglish() const
{
    const auto region = rom->get_region();
    return region == Landstalker::RomOffsets::Region::US || region == Landstalker::RomOffsets::Region::UK;
}

TileImages RomAssets::GetTileImages(const std::string& name) const
{
    // The fonts the text system uses belong to StringData (MainFont) or GraphicsData (MenuFont), as
    // does everything else
    for (const auto& tilesets : {string_data->GetAllTilesets(), graphics_data->GetAllTilesets()})
    {
        const auto it = tilesets.find(name);
        if (it == tilesets.end())
        {
            continue;
        }
        const auto tileset = it->second->GetData();
        TileImages images;
        images.width = static_cast<int>(tileset->GetTileWidth());
        images.height = static_cast<int>(tileset->GetTileHeight());
        images.bpp = static_cast<int>(tileset->GetTileBitDepth());
        for (std::size_t i = 0; i < tileset->GetTileCount(); ++i)
        {
            images.tiles.push_back(tileset->GetTilePixels(static_cast<int>(i)));
        }
        return images;
    }
    throw std::runtime_error("Tileset \"" + name + "\" not found in ROM");
}

std::vector<uint16_t> RomAssets::GetPalette(const std::string& name) const
{
    const auto palettes = graphics_data->GetAllPalettes();
    auto it = palettes.find(name);
    if (it == palettes.end())
    {
        throw std::runtime_error("Palette \"" + name + "\" not found in ROM");
    }
    return unpack_vec<uint16_t>(*it->second->GetBytes());
}

TilemapData RomAssets::GetTextboxTilemap(const std::string& name) const
{
    for (const auto& entry : string_data->GetTextboxMaps())
    {
        if (entry->GetName() == name)
        {
            return ToTilemapData(*entry->GetData());
        }
    }
    throw std::runtime_error("Tilemap \"" + name + "\" not found in ROM");
}
