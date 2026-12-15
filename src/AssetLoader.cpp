#include "AssetLoader.h"
#include "Utils.h"

#include <cwchar>
#include <stdexcept>
#include <system_error>
#include <unordered_map>

#include <landstalker/main/Rom.h>
#include <landstalker/main/GraphicsData.h>
#include <landstalker/main/StringData.h>
#include <landstalker/text/Charset.h>

static constexpr uint16_t SPECIAL_CHARACTER_BASE = 1000;
static constexpr uint16_t MENU_STRING_BASE = 0x40;

AssetLoader::AssetLoader(const std::filesystem::path& rom_path)
{
    using Landstalker::RomOffsets;
    std::error_code ec;
    const auto size = std::filesystem::file_size(rom_path, ec);
    if (!ec && size < RomOffsets::EXPECTED_SIZE)
    {
        throw std::runtime_error("This file is too small to be a Landstalker ROM (" + std::to_string(size) +
            " bytes, expected " + std::to_string(RomOffsets::EXPECTED_SIZE) + ").");
    }
    rom = std::make_unique<Landstalker::Rom>(rom_path.string());
    // liblandstalker parses any file of the right size and can crash on one that isn't Landstalker,
    // so insist on the build date of a known release (or a build of the disassembly) first
    const auto build_date = rom->read_array<char>(RomOffsets::BUILD_DATE_BEGIN, RomOffsets::BUILD_DATE_LENGTH);
    if (!RomOffsets::GetRegionFromReleaseDate(std::string(build_date.begin(), build_date.end())))
    {
        throw std::runtime_error("This is not a Landstalker ROM, or not a release this engine recognises.");
    }
    graphics_data = std::make_unique<Landstalker::GraphicsData>(*rom);
    string_data = std::make_unique<Landstalker::StringData>(*rom);
}

AssetLoader::~AssetLoader() = default;

std::string AssetLoader::GetRomDescription() const
{
    return rom->get_description();
}

bool AssetLoader::IsEnglish() const
{
    const auto region = rom->get_region();
    return region == Landstalker::RomOffsets::Region::US || region == Landstalker::RomOffsets::Region::UK;
}

std::vector<uint8_t> AssetLoader::GetTilesetPixels(const std::string& name) const
{
    // Fonts used by the text system are owned by StringData, everything else by GraphicsData
    for (const auto& tilesets : {string_data->GetAllTilesets(), graphics_data->GetAllTilesets()})
    {
        auto it = tilesets.find(name);
        if (it != tilesets.end())
        {
            return it->second->GetData()->GetBits(false);
        }
    }
    throw std::runtime_error("Tileset \"" + name + "\" not found in ROM");
}

std::vector<uint16_t> AssetLoader::GetPalette(const std::string& name) const
{
    const auto palettes = graphics_data->GetAllPalettes();
    auto it = palettes.find(name);
    if (it == palettes.end())
    {
        throw std::runtime_error("Palette \"" + name + "\" not found in ROM");
    }
    return unpack_vec<uint16_t>(*it->second->GetBytes());
}

TilemapData AssetLoader::GetTextboxTilemap(const std::string& name) const
{
    for (const auto& entry : string_data->GetTextboxMaps())
    {
        if (entry->GetName() != name)
        {
            continue;
        }
        const auto map = entry->GetData();
        TilemapData out;
        out.width = map->GetWidth();
        out.height = map->GetHeight();
        out.base = static_cast<uint16_t>(map->GetBase());
        for (std::size_t y = 0; y < out.height; ++y)
        {
            for (std::size_t x = 0; x < out.width; ++x)
            {
                // liblandstalker stores indices relative to the base, modulo the 11-bit tile index
                const auto tile = map->GetTile(x, y);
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
    throw std::runtime_error("Tilemap \"" + name + "\" not found in ROM");
}

std::size_t AssetLoader::GetMainStringCount() const
{
    return string_data->GetMainStringCount();
}

std::vector<uint16_t> AssetLoader::GetMainString(std::size_t index) const
{
    if (index >= GetMainStringCount())
    {
        throw std::out_of_range("Main string " + std::to_string(index) + " does not exist");
    }
    return ToCharacterCodes(string_data->GetMainString(index));
}

std::vector<uint16_t> AssetLoader::GetCharacterName(uint16_t id) const
{
    if (id >= SPECIAL_CHARACTER_BASE)
    {
        const std::size_t special = id - SPECIAL_CHARACTER_BASE;
        if (special < string_data->GetSpecialCharNameCount())
        {
            return ToCharacterCodes(string_data->GetSpecialCharName(special));
        }
    }
    else if (id < string_data->GetCharNameCount())
    {
        return ToCharacterCodes(string_data->GetCharName(id));
    }
    return ToCharacterCodes(string_data->GetDefaultCharName());
}

std::vector<uint16_t> AssetLoader::GetItemOrMenuString(uint16_t id) const
{
    if (id < MENU_STRING_BASE)
    {
        return id < string_data->GetItemNameCount() ? ToCharacterCodes(string_data->GetItemName(id)) : std::vector<uint16_t>{};
    }
    const std::size_t menu = id - MENU_STRING_BASE;
    return menu < string_data->GetMenuStrCount() ? ToCharacterCodes(string_data->GetMenuStr(menu)) : std::vector<uint16_t>{};
}

uint8_t AssetLoader::GetTalkSoundEffect(uint16_t id) const
{
    if (id >= SPECIAL_CHARACTER_BASE && id - SPECIAL_CHARACTER_BASE < string_data->GetSpecialCharNameCount())
    {
        return string_data->GetSpecialCharTalkSfx(id - SPECIAL_CHARACTER_BASE);
    }
    // Other characters' voices depend on their sprite (SpriteIdToTalkSfx), not yet extracted
    return 0;
}

// Inverse of liblandstalker's string decoding: printable characters map back to their glyph
// index in the region's charset, and "{XX}" escapes to the raw character code XX.
std::vector<uint16_t> AssetLoader::ToCharacterCodes(const std::wstring& str) const
{
    std::unordered_map<wchar_t, uint16_t> glyphs;
    for (const auto& [glyph, chr] : Landstalker::Charset::GetDefaultCharset(rom->get_region()))
    {
        if (chr.size() == 1)
        {
            glyphs[chr[0]] = glyph;
        }
    }

    std::vector<uint16_t> out;
    for (std::size_t i = 0; i < str.size(); ++i)
    {
        if (str[i] == L'{')
        {
            const auto end = str.find(L'}', i);
            if (end == std::wstring::npos)
            {
                break;
            }
            wchar_t* parsed_end = nullptr;
            const auto code = std::wcstoul(str.c_str() + i + 1, &parsed_end, 16);
            if (parsed_end == str.c_str() + end)
            {
                out.push_back(static_cast<uint16_t>(code));
            }
            i = end;
        }
        else if (auto it = glyphs.find(str[i]); it != glyphs.end())
        {
            out.push_back(it->second);
        }
    }
    return out;
}
