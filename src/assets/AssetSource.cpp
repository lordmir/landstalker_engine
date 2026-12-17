#include "AssetSource.h"
#include "AssetFiles.h"
#include "IndexedPng.h"
#include "RomFiles.h"

#include <landstalker/2d_maps/Tilemap2DRLE.h>
#include <landstalker/blockset/BlocksetCmp.h>
#include <landstalker/palettes/Palette.h>
#include <landstalker/text/Charset.h>

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <utility>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <type_traits>

namespace
{
    YAML::Node ParseYamlText(const std::string& text, const AssetFiles& files, const std::string& path)
    {
        try
        {
            return YAML::Load(text);
        }
        catch (const YAML::Exception& e)
        {
            throw std::runtime_error(path + " in " + files.GetName() + " is not valid YAML: " + e.what());
        }
    }

    YAML::Node ParseYaml(const AssetFiles& files, const std::string& path)
    {
        return ParseYamlText(files.ReadText(path), files, path);
    }

    std::string GetString(const YAML::Node& node, const char* key)
    {
        try
        {
            return node[key] ? node[key].as<std::string>() : std::string{};
        }
        catch (const YAML::Exception&)
        {
            return {};
        }
    }

    // A file's lines, without line endings or a UTF-8 byte order mark
    std::vector<std::string> SplitLines(const std::string& text)
    {
        std::vector<std::string> lines;
        std::size_t pos = text.rfind("\xEF\xBB\xBF", 0) == 0 ? 3 : 0;
        while (pos < text.size())
        {
            std::size_t end = text.find('\n', pos);
            if (end == std::string::npos)
            {
                end = text.size();
            }
            std::string line = text.substr(pos, end - pos);
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            lines.push_back(std::move(line));
            pos = end + 1;
        }
        return lines;
    }

    // Names from the archive's YAML files become paths within it: keep them to a single file name
    bool IsAssetName(const std::string& name)
    {
        if (name.empty() || name.front() == '.')
        {
            return false;
        }
        for (const char c : name)
        {
            const bool alnum = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
            if (!alnum && c != '_' && c != '-' && c != '.')
            {
                return false;
            }
        }
        return true;
    }

    std::string_view Trim(std::string_view text)
    {
        const auto first = text.find_first_not_of(" \t");
        if (first == std::string_view::npos)
        {
            return {};
        }
        return text.substr(first, text.find_last_not_of(" \t") - first + 1);
    }

    std::optional<uint16_t> ParseDigits(std::string_view digits, int base)
    {
        if (digits.empty())
        {
            return std::nullopt;
        }
        uint32_t value = 0;
        for (const char c : digits)
        {
            int digit = -1;
            if (c >= '0' && c <= '9')
            {
                digit = c - '0';
            }
            else if (base == 16 && c >= 'a' && c <= 'f')
            {
                digit = c - 'a' + 10;
            }
            else if (base == 16 && c >= 'A' && c <= 'F')
            {
                digit = c - 'A' + 10;
            }
            if (digit < 0 || digit >= base)
            {
                return std::nullopt;
            }
            value = value * base + digit;
            if (value > std::numeric_limits<uint16_t>::max())
            {
                return std::nullopt;
            }
        }
        return static_cast<uint16_t>(value);
    }

    bool HasHexPrefix(std::string_view text)
    {
        return text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
    }

    // A 16-bit number in a room map CSV, always hexadecimal (Tilemap3D::FromCsv reads them with
    // stoul(..., 16), so it also takes a 0x prefix)
    std::optional<uint16_t> ParseHex(std::string_view text)
    {
        return ParseDigits(HasHexPrefix(text) ? text.substr(2) : text, 16);
    }

    struct CsvRow
    {
        std::size_t line = 0; // In the file, counting from 1, for error messages
        std::vector<uint16_t> cells;
    };

    // A room map CSV file's rows of hex numbers, skipping blank lines (as Tilemap3D::FromCsv does,
    // so a final newline doesn't read as an empty row)
    std::vector<CsvRow> ReadHexCsv(const AssetFiles& files, const std::string& path)
    {
        std::vector<CsvRow> rows;
        const auto lines = SplitLines(files.ReadText(path));
        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            if (Trim(lines[i]).empty())
            {
                continue;
            }
            auto& csv_row = rows.emplace_back();
            csv_row.line = i + 1;
            auto& row = csv_row.cells;
            std::string_view rest = lines[i];
            while (true)
            {
                const auto comma = rest.find(',');
                const std::string_view cell = Trim(rest.substr(0, comma));
                const auto value = ParseHex(cell);
                if (!value)
                {
                    throw std::runtime_error(path + " in " + files.GetName() + ", line " + std::to_string(i + 1) + ": \"" +
                        std::string(cell) + "\" is not a 16-bit hexadecimal number");
                }
                row.push_back(*value);
                if (comma == std::string_view::npos)
                {
                    break;
                }
                rest.remove_prefix(comma + 1);
            }
        }
        return rows;
    }

    // A colour as "#RRGGBB", converted to the Mega Drive's colour steps
    uint16_t ReadColour(const AssetFiles& files, const std::string& path, const YAML::Node& node)
    {
        const std::string text = node.IsScalar() ? node.Scalar() : std::string{};
        if (text.size() != 7 || text[0] != '#' || text.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos)
        {
            throw std::runtime_error(path + " in " + files.GetName() + " has a colour that isn't \"#RRGGBB\": \"" + text + "\"");
        }
        Landstalker::Palette::Colour colour;
        colour.FromRGB(static_cast<uint32_t>(std::stoul(text.substr(1), nullptr, 16)));
        return colour.GetGenesis();
    }

    // A whole number from minimum to maximum (decimal, or hexadecimal with 0x), or nullopt
    std::optional<int> GetInt(const YAML::Node& node, int minimum, int maximum)
    {
        if (!node || !node.IsScalar())
        {
            return std::nullopt;
        }
        try
        {
            const long long value = node.as<long long>();
            if (value < minimum || value > maximum)
            {
                return std::nullopt;
            }
            return static_cast<int>(value);
        }
        catch (const YAML::Exception&)
        {
            return std::nullopt;
        }
    }

    // node[key] as GetInt reads it, throwing "<where>: <key> must be a number from minimum to maximum" if it isn't one
    int RequireInt(const YAML::Node& node, const std::string& key, int minimum, int maximum, const std::string& where)
    {
        const auto value = node.IsMap() ? GetInt(node[key], minimum, maximum) : std::nullopt;
        if (!value)
        {
            throw std::runtime_error(where + ": " + key + " must be a number from " + std::to_string(minimum) +
                " to " + std::to_string(maximum));
        }
        return *value;
    }

    // node[key], which must be a map, throwing "<where>: <key> must be a map" if it isn't
    YAML::Node RequireMap(const YAML::Node& node, const std::string& key, const std::string& where)
    {
        YAML::Node value = node.IsMap() ? node[key] : YAML::Node();
        if (!value || !value.IsMap()) // (A missing key's node throws if asked its type)
        {
            throw std::runtime_error(where + ": " + key + " must be a map");
        }
        return value;
    }

    // Throws "<where> has a key this engine doesn't know: <key>" if map node has a key not in keys
    void CheckKeys(const YAML::Node& node, std::initializer_list<std::string_view> keys, const std::string& where)
    {
        for (const auto& entry : node)
        {
            const std::string key = entry.first.IsScalar() ? entry.first.Scalar() : std::string{};
            if (std::find(keys.begin(), keys.end(), key) == keys.end())
            {
                throw std::runtime_error(where + " has a key this engine doesn't know: " + key);
            }
        }
    }

    // node[key], true or false, throwing "<where>: <key> must be true or false" if it isn't
    bool RequireBool(const YAML::Node& node, const std::string& key, const std::string& where)
    {
        const YAML::Node value = node.IsMap() ? node[key] : YAML::Node();
        bool out = false;
        if (!value || !value.IsScalar() || !YAML::convert<bool>::decode(value, out))
        {
            throw std::runtime_error(where + ": " + key + " must be true or false");
        }
        return out;
    }

    // node[key]: a number of whole 1/steps, from minimum / steps to maximum / steps (e.g. a room
    // entity's x, in half cells), as that many 1/steps. Throws "<where>: <key> must be a multiple of
    // 1/<steps> from <minimum> to <maximum>" if it isn't one.
    int RequireSteps(const YAML::Node& node, const std::string& key, int steps, int minimum, int maximum, const std::string& where)
    {
        const YAML::Node value = node.IsMap() ? node[key] : YAML::Node();
        double number = 0;
        if (value && value.IsScalar() && YAML::convert<double>::decode(value, number))
        {
            const double scaled = number * steps;
            const double rounded = std::round(scaled);
            if (std::abs(scaled - rounded) < 1e-6 && rounded >= minimum && rounded <= maximum)
            {
                return static_cast<int>(rounded);
            }
        }
        std::ostringstream limits;
        limits << static_cast<double>(minimum) / steps << " to " << static_cast<double>(maximum) / steps;
        throw std::runtime_error(where + ": " + key + " must be a multiple of 1/" + std::to_string(steps) + " from " + limits.str());
    }

    // node[key], which must be a list, throwing "<where>: <key> must be a list" if it isn't. If
    // the key may be missing (may_be_missing), an empty list when it is.
    YAML::Node RequireList(const YAML::Node& node, const std::string& key, const std::string& where, bool may_be_missing = false)
    {
        const YAML::Node list = node.IsMap() ? node[key] : YAML::Node();
        if (!list && may_be_missing)
        {
            return YAML::Node(YAML::NodeType::Sequence);
        }
        if (!list || !list.IsSequence()) // (A missing key's node throws if asked its type)
        {
            throw std::runtime_error(where + ": " + key + " must be a list");
        }
        return list;
    }

    // How far the dialogue's space moves the cursor: wider in the Japanese release (glyphrender.asm)
    int GetSpaceAdvance(bool japanese)
    {
        return japanese ? 11 : 8;
    }

    TilemapData ToTilemapData(const Landstalker::Tilemap2D& map)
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

    // Throws std::runtime_error, starting with where, if the room's map uses a block its blocksets
    // don't have, or a block the map uses has a tile its tileset doesn't have (no release does
    // either: it would mean, e.g., a truncated blockset file); or if one of its tileset's
    // animations is over tiles the tileset hasn't got, or is short of tiles for its frames
    void CheckRoomReferences(const RoomGraphics& room, const std::string& where)
    {
        for (const auto* layer : {&room.map.foreground, &room.map.background})
        {
            const auto highest = std::max_element(layer->begin(), layer->end());
            if (highest != layer->end() && *highest >= room.blocks.size())
            {
                throw std::runtime_error(where + ": its map " + room.info.map + " uses block " + std::to_string(*highest) +
                    ", but its blocksets " + room.info.primary_blockset + " and " + room.info.secondary_blockset + " have " +
                    std::to_string(room.blocks.size()) + " blocks");
            }
        }
        // Only the blocks the map uses: a bad block nothing draws shouldn't stop every room sharing its
        // blockset from showing
        std::vector<bool> used(room.blocks.size());
        for (const auto* layer : {&room.map.foreground, &room.map.background})
        {
            for (const uint16_t cell : *layer)
            {
                used[cell] = true;
            }
        }
        for (std::size_t b = 0; b < room.blocks.size(); ++b)
        {
            if (!used[b])
            {
                continue;
            }
            for (const uint16_t word : room.blocks[b].tiles)
            {
                const std::size_t tile = word & RoomBlock::INDEX_MASK;
                if (tile >= room.tileset.tiles.size())
                {
                    throw std::runtime_error(where + ": block " + std::to_string(b) + " of its blocksets, used by its map, uses tile " +
                        std::to_string(tile) + ", but its tileset " + room.info.tileset + " has " +
                        std::to_string(room.tileset.tiles.size()) + " tiles");
                }
            }
        }
        for (const auto& animation : room.animations)
        {
            const std::string what = where + ": its tileset " + room.info.tileset + "'s animation " + animation.name;
            if (animation.tile_count <= 0 || animation.frame_count <= 0 || animation.delay <= 0)
            {
                throw std::runtime_error(what + " needs at least one tile, one frame and a delay of a frame");
            }
            if (animation.first_tile < 0 || static_cast<std::size_t>(animation.first_tile) + animation.tile_count > room.tileset.tiles.size())
            {
                throw std::runtime_error(what + " is over tiles " + std::to_string(animation.first_tile) + " to " +
                    std::to_string(animation.first_tile + animation.tile_count - 1) + ", but the tileset has " +
                    std::to_string(room.tileset.tiles.size()) + " tiles");
            }
            if (animation.frames.width != 8 || animation.frames.height != 8 || animation.frames.bpp > 4)
            {
                throw std::runtime_error(what + " is not 8x8 4bpp tiles, as a room tileset's are");
            }
            const std::size_t needed = static_cast<std::size_t>(animation.frame_count) * animation.tile_count;
            if (animation.frames.tiles.size() < needed)
            {
                throw std::runtime_error(what + " has " + std::to_string(animation.frames.tiles.size()) + " tiles, but its " +
                    std::to_string(animation.frame_count) + " frames of " + std::to_string(animation.tile_count) + " need " +
                    std::to_string(needed));
            }
        }
    }
}

AssetSource::AssetSource(std::unique_ptr<AssetFiles> archive_files, std::optional<std::string> description_override)
    : files(std::move(archive_files))
{
    if (!files->Read("manifest.yaml"))
    {
        throw std::runtime_error("This ZIP file is not a Landstalker assets archive: it has no manifest.yaml");
    }
    const YAML::Node manifest = ParseYaml(*files, "manifest.yaml");
    if (!manifest.IsMap() || GetString(manifest, "format") != "landstalker-assets")
    {
        throw std::runtime_error("This ZIP file is not a Landstalker assets archive: its manifest.yaml is not for one");
    }
    int version = 0;
    try
    {
        version = manifest["version"].as<int>();
    }
    catch (const YAML::Exception&)
    {
        throw std::runtime_error("The archive's manifest.yaml has no format version");
    }
    if (version < 1 || version > FORMAT_VERSION)
    {
        throw std::runtime_error("This is a version " + std::to_string(version) +
            " assets archive: this engine reads up to version " + std::to_string(FORMAT_VERSION));
    }

    language = GetString(manifest, "language");
    const YAML::Node source = manifest["source"];
    const std::string region = source && source.IsMap() ? GetString(source, "region") : std::string{};
    const std::string source_type = source && source.IsMap() ? GetString(source, "type") : std::string{};
    const std::string build_date = source && source.IsMap() ? GetString(source, "build_date") : std::string{};
    // The demo's string ids are the US release's, which the UK release shares
    english = language == "en" && (region == "USA" || region == "UK");
    description = "Assets archive (" + (region.empty() ? std::string("unknown") : region) + " release";
    if (source_type == "rom" && !build_date.empty())
    {
        description += ", from the ROM built " + build_date;
    }
    else if (source_type == "disassembly")
    {
        description += ", from the disassembly";
    }
    description += ")";
    if (description_override)
    {
        description = *description_override;
    }

    encoding = std::make_unique<TextEncoding>(ReadCharsets(*files, "strings/charset.yaml"), GetSpaceAdvance(language == "jp"));
    strings.main = ReadStrings("strings/main.txt");
    strings.character_names = ReadStrings("strings/character_names.txt");
    strings.special_names = ReadStrings("strings/special_character_names.txt");
    const auto default_name = ReadStrings("strings/default_name.txt");
    if (!default_name.empty())
    {
        strings.default_name = default_name.front();
    }
    strings.item_names = ReadStrings("strings/item_names.txt");
    strings.menu = ReadStrings("strings/menu.txt");
    strings.talk_sfx = ReadTalkSfx();
    // A source whose rooms or sprites can't be read (e.g. a damaged ROM) loads without them, saying
    // why: the text and HUD still work
    try
    {
        // Rooms are looked up by a 16-bit index
        room_names = ReadNames("rooms/rooms.yaml", "room", std::numeric_limits<uint16_t>::max() + std::size_t{1});
        ReadRoomEffects();
    }
    catch (const std::exception& e)
    {
        room_names.clear();
        room_effects.clear();
        rooms_error = e.what();
    }
    try
    {
        // And sprites by an 8-bit id
        sprite_names = ReadNames("graphics/sprites/sprites.yaml", "sprite", std::numeric_limits<uint8_t>::max() + std::size_t{1});
    }
    catch (const std::exception& e)
    {
        sprites_error = e.what();
    }
    // The entities are drawn with the sprites, which they name: without those, they can't be read
    try
    {
        if (!sprites_error.empty())
        {
            throw std::runtime_error(sprites_error);
        }
        spawn_rules = ReadEntitySpawnRules();
        entity_types = ReadEntityTypes(*spawn_rules);
    }
    catch (const std::exception& e)
    {
        spawn_rules.reset();
        entity_types.reset();
        entities_error = e.what();
    }
    // The physics rules name a sprite too. They have their own error: the player needs them even
    // where the entities can't be read.
    try
    {
        if (!sprites_error.empty())
        {
            throw std::runtime_error(sprites_error);
        }
        physics_rules = ReadPhysicsRules();
    }
    catch (const std::exception& e)
    {
        physics_rules.reset();
        physics_error = e.what();
    }
}

AssetSource::~AssetSource() = default;

std::vector<uint8_t> AssetSource::MakeArchive() const
{
    return files->MakeArchive();
}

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

std::vector<uint8_t> AssetSource::GetInventoryItems() const
{
    // Older archives predate the inventory table. Use the standard menu order for those.
    auto items = files->Read("entities/inventory.bin").value_or(std::vector<uint8_t>{
        0, 45, 18, 28, 21, 46, 20, 19, 50, 49, 51, 53, 25, 24, 31, 32,
        30, 22, 27, 26, 47, 23, 44, 48, 54, 41, 36, 39, 43, 55, 56, 57, 40, 42
    });
    std::erase_if(items, [](uint8_t id) { return id >= 0x40; });
    return items;
}

std::array<uint8_t, 20> AssetSource::GetEquipInventoryLayout() const
{
    // Original layout for archives made before the table was exported.
    std::array<uint8_t, 20> layout{
        0xBA, 1, 3, 2, 4, 0xBB, 9, 10, 11, 12,
        0xBC, 7, 5, 6, 8, 0xBD, 15, 13, 14, 16
    };
    if (const auto data = files->Read("entities/equip_inventory.bin"))
    {
        if (data->size() != layout.size() ||
            std::any_of(data->begin(), data->end(), [](uint8_t value) { return (value & 0x7F) >= 64; }))
        {
            throw std::runtime_error("Invalid equipment layout in entities/equip_inventory.bin");
        }
        std::copy(data->begin(), data->end(), layout.begin());
    }
    return layout;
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

std::shared_ptr<const AssetSource> OpenAssetSource(const std::filesystem::path& path)
{
    if (ZipFiles::IsZipFile(path))
    {
        return std::make_shared<AssetSource>(std::make_unique<ZipFiles>(path));
    }
    // A ROM (or the disassembly): read as the archive extract_assets would make from it
    auto rom = std::make_unique<RomFiles>(path);
    std::string description = rom->GetDescription();
    return std::make_shared<AssetSource>(std::move(rom), std::move(description));
}

std::vector<GameText> AssetSource::ReadStrings(const std::string& path) const
{
    // One string per line, in liblandstalker's text form for the archive's charset
    std::vector<GameText> out;
    for (const auto& line : SplitLines(files->ReadText(path)))
    {
        out.push_back(encoding->Decode(Utf8ToUtf32(line)));
    }
    return out;
}

std::vector<uint8_t> AssetSource::ReadTalkSfx() const
{
    // SpecialCharTalkSfx: special character index -> sound effect (StringData::ExportSpecialCharTalkSfxYaml)
    const std::string path = "strings/talk_sfx.yaml";
    std::vector<uint8_t> out(strings.special_names.size(), 0);
    const YAML::Node table = ParseYaml(*files, path)["SpecialCharTalkSfx"];
    if (!table || !table.IsMap())
    {
        throw std::runtime_error(path + " in " + files->GetName() + " has no SpecialCharTalkSfx table");
    }
    for (const auto& entry : table)
    {
        try
        {
            const int index = entry.first.as<int>();
            const int sfx = entry.second.as<int>();
            if (index >= 0 && static_cast<std::size_t>(index) < out.size() && sfx >= 0 && sfx <= 0xFF)
            {
                out[index] = static_cast<uint8_t>(sfx);
            }
        }
        catch (const YAML::Exception&)
        {
            throw std::runtime_error(path + " in " + files->GetName() + " has an entry that isn't a number");
        }
    }
    return out;
}

TileImages AssetSource::GetTileImages(const std::string& name) const
{
    for (const char* folder : {"graphics/fonts/", "graphics/tilesets/"})
    {
        const std::string base = folder + name;
        if (files->Read(base + ".yaml"))
        {
            return ReadTileImages(*files, base);
        }
    }
    throw std::runtime_error("There is no " + name + " in " + files->GetName() + " (graphics/fonts/ or graphics/tilesets/" + name + ".png)");
}

std::vector<uint16_t> AssetSource::GetPalette(const std::string& name) const
{
    // The colours of the palette's slots, as "#RRGGBB", in the Mega Drive's colour steps
    const std::string path = "graphics/palettes/" + name + ".yaml";
    const YAML::Node colours = ParseYaml(*files, path)["colours"];
    if (!colours || !colours.IsSequence())
    {
        throw std::runtime_error(path + " in " + files->GetName() + " has no colours");
    }
    std::vector<uint16_t> out;
    for (const auto& node : colours)
    {
        out.push_back(ReadColour(*files, path, node));
    }
    return out;
}

TilemapData AssetSource::GetTextboxTilemap(const std::string& name) const
{
    const std::string path = "graphics/tilemaps/" + name + ".csv";
    const std::string csv = files->ReadText(path);
    try
    {
        return ToTilemapData(Landstalker::Tilemap2D::FromCsv(csv));
    }
    catch (const std::exception& e)
    {
        throw std::runtime_error(path + " in " + files->GetName() + " is not a valid tilemap: " + e.what());
    }
}

std::vector<std::string> AssetSource::ReadNames(const std::string& path, const char* kind, std::size_t max_count) const
{
    // { rooms: [Room000, Room001, ...] }, the names in index order (kind "room" -> key "rooms")
    const auto bytes = files->Read(path);
    if (!bytes)
    {
        throw std::runtime_error("There is no " + path + " in " + files->GetName());
    }
    const std::string key = std::string(kind) + "s";
    const YAML::Node yaml = ParseYamlText(std::string(bytes->begin(), bytes->end()), *files, path);
    const YAML::Node list = yaml.IsMap() ? yaml[key] : YAML::Node();
    if (!list || !list.IsSequence())
    {
        throw std::runtime_error(path + " in " + files->GetName() + " has no " + key + " list");
    }
    if (list.size() > max_count)
    {
        throw std::runtime_error(path + " in " + files->GetName() + " lists too many " + key);
    }
    std::vector<std::string> names;
    std::set<std::string> seen;
    for (const auto& node : list)
    {
        const std::string name = node.IsScalar() ? node.Scalar() : std::string{};
        if (!IsAssetName(name))
        {
            throw std::runtime_error(path + " in " + files->GetName() + " has a " + kind + " name that can't be a file name: \"" + name + "\"");
        }
        if (!seen.insert(name).second)
        {
            throw std::runtime_error(path + " in " + files->GetName() + " lists " + name + " twice");
        }
        names.push_back(name);
    }
    return names;
}

std::vector<RoomBlock> AssetSource::ReadBlockset(const std::string& name) const
{
    // The Landstalker Editor's blockset export format (BlocksetCmp::ToCsv): one row per block, its
    // four tiles top-left, top-right, bottom-left, bottom-right
    const std::string path = "graphics/blocksets/" + name + ".csv";
    std::string csv = files->ReadText(path);
    if (csv.rfind("\xEF\xBB\xBF", 0) == 0)
    {
        csv.erase(0, 3); // A UTF-8 byte order mark, as an editor may add
    }
    Landstalker::Blockset blockset;
    try
    {
        blockset = Landstalker::BlocksetCmp::FromCsv(csv);
    }
    catch (const std::exception& e)
    {
        throw std::runtime_error(path + " in " + files->GetName() + ": " + e.what());
    }
    std::vector<RoomBlock> blocks;
    blocks.reserve(blockset.size());
    for (const auto& block : blockset)
    {
        auto& tiles = blocks.emplace_back().tiles;
        for (std::size_t t = 0; t < tiles.size(); ++t)
        {
            tiles[t] = block.GetTile(t).GetTileValue();
        }
    }
    return blocks;
}

void AssetSource::ReadPaletteSlots(const std::string& name, int first_slot, int last_slot, const char* kind,
    std::array<uint16_t, 16>& palette) const
{
    // A palette file's colours go to the slots it lists, which must be first_slot to last_slot (in
    // any order), or to those slots in order if it lists none
    const std::string path = "graphics/palettes/" + name + ".yaml";
    const YAML::Node yaml = ParseYaml(*files, path);
    if (!yaml.IsMap())
    {
        throw std::runtime_error(path + " in " + files->GetName() + " is not a map");
    }
    CheckKeys(yaml, {"slots", "colours"}, path + " in " + files->GetName());
    const YAML::Node colours = yaml["colours"];
    if (!colours || !colours.IsSequence())
    {
        throw std::runtime_error(path + " in " + files->GetName() + " has no colours");
    }
    std::vector<int> slots;
    const YAML::Node slot_list = yaml["slots"];
    if (!slot_list)
    {
        for (int slot = first_slot; slot <= last_slot; ++slot)
        {
            slots.push_back(slot);
        }
    }
    else
    {
        try
        {
            slots = slot_list.as<std::vector<int>>();
        }
        catch (const YAML::Exception&)
        {
            throw std::runtime_error(path + " in " + files->GetName() + " has slots that aren't a list of numbers");
        }
    }
    std::set<int> distinct(slots.begin(), slots.end());
    if (slots.size() != static_cast<std::size_t>(last_slot - first_slot + 1) || distinct.size() != slots.size() ||
        *distinct.begin() != first_slot || *distinct.rbegin() != last_slot)
    {
        throw std::runtime_error(path + " in " + files->GetName() + " is not " + kind + ": its slots must be " +
            std::to_string(first_slot) + " to " + std::to_string(last_slot));
    }
    if (colours.size() != slots.size())
    {
        throw std::runtime_error(path + " in " + files->GetName() + " has " + std::to_string(colours.size()) +
            " colours for " + std::to_string(slots.size()) + " slots");
    }
    for (std::size_t i = 0; i < slots.size(); ++i)
    {
        palette[slots[i]] = ReadColour(*files, path, colours[i]);
    }
}

std::array<uint16_t, 16> AssetSource::ReadRoomPalette(const std::string& name) const
{
    // The room's own colours, in slots 2-14. The rest are the same in every room, as SetRoomPal
    // (mapload.asm) sets them: 0 transparent, 1 0x0CCC and 15 black.
    std::array<uint16_t, 16> palette{};
    palette[1] = 0x0CCC;
    ReadPaletteSlots(name, 2, 14, "a room palette", palette);
    return palette;
}

RoomMap AssetSource::ReadRoomMap(const std::string& name) const
{
    // Tilemap3D::ToCsv's three layers, with FromCsv's limits
    constexpr std::size_t MAX_SIZE = 64;
    constexpr int MAX_POSITION = 63;
    constexpr uint16_t MAX_BLOCK = 0x3FF; // Map cells are 10 bits
    const std::string folder = "rooms/maps/" + name + "/";
    const std::string fg_path = folder + "foreground.csv";
    const std::string bg_path = folder + "background.csv";
    const std::string hm_path = folder + "heightmap.csv";
    const auto fg_rows = ReadHexCsv(*files, fg_path);
    const auto bg_rows = ReadHexCsv(*files, bg_path);
    const auto hm_rows = ReadHexCsv(*files, hm_path);

    const std::size_t width = fg_rows.empty() ? 0 : fg_rows.front().cells.size();
    const std::size_t height = fg_rows.size();
    if (width == 0 || width > MAX_SIZE || height > MAX_SIZE)
    {
        throw std::runtime_error(fg_path + " in " + files->GetName() + " is not 1 to 64 rows of 1 to 64 blocks");
    }
    if (bg_rows.size() != height)
    {
        throw std::runtime_error(bg_path + " in " + files->GetName() + " has " + std::to_string(bg_rows.size()) +
            " rows, not " + std::to_string(height) + " like foreground.csv");
    }
    RoomMap map;
    map.width = static_cast<int>(width);
    map.height = static_cast<int>(height);
    const auto read_layer = [&](const std::vector<CsvRow>& rows, const std::string& path)
    {
        std::vector<uint16_t> layer;
        layer.reserve(width * height);
        for (std::size_t y = 0; y < height; ++y)
        {
            if (rows[y].cells.size() != width)
            {
                throw std::runtime_error(path + " in " + files->GetName() + ", line " + std::to_string(rows[y].line) + ": " +
                    std::to_string(rows[y].cells.size()) + " blocks, not " + std::to_string(width) + " like the first row");
            }
            for (const uint16_t block : rows[y].cells)
            {
                if (block > MAX_BLOCK)
                {
                    throw std::runtime_error(path + " in " + files->GetName() + ", line " + std::to_string(rows[y].line) +
                        ": a block index over 3FF");
                }
                layer.push_back(block);
            }
        }
        return layer;
    };
    map.foreground = read_layer(fg_rows, fg_path);
    map.background = read_layer(bg_rows, bg_path);

    // Check the heightmap as Tilemap3D::FromCsv would, so what loads here loads in liblandstalker too
    const std::size_t hm_width = hm_rows.size() < 2 ? 0 : hm_rows[1].cells.size();
    if (hm_rows.size() < 2 || hm_rows[0].cells.size() != 2 || hm_rows[0].cells[0] > MAX_POSITION || hm_rows[0].cells[1] > MAX_POSITION ||
        hm_width == 0 || hm_width > MAX_SIZE || hm_rows.size() - 1 > MAX_SIZE)
    {
        throw std::runtime_error(hm_path + " in " + files->GetName() +
            " needs a \"left,top\" row (each up to 3F), then 1 to 64 rows of 1 to 64 heightmap cells");
    }
    for (std::size_t y = 1; y < hm_rows.size(); ++y)
    {
        if (hm_rows[y].cells.size() != hm_width)
        {
            throw std::runtime_error(hm_path + " in " + files->GetName() + ", line " + std::to_string(hm_rows[y].line) + ": " +
                std::to_string(hm_rows[y].cells.size()) + " cells, not " + std::to_string(hm_width) + " like the first heightmap row");
        }
    }
    map.left = hm_rows[0].cells[0];
    map.top = hm_rows[0].cells[1];
    map.heightmap_width = static_cast<int>(hm_width);
    map.heightmap_height = static_cast<int>(hm_rows.size() - 1);
    map.heightmap.reserve(hm_width * (hm_rows.size() - 1));
    for (std::size_t y = 1; y < hm_rows.size(); ++y)
    {
        map.heightmap.insert(map.heightmap.end(), hm_rows[y].cells.begin(), hm_rows[y].cells.end());
    }
    return map;
}

std::vector<RoomTileAnimation> AssetSource::ReadTileAnimations(const std::string& tileset) const
{
    // The tileset's YAML lists them, in the game's order; a tileset without the key doesn't animate
    const std::string tileset_path = "graphics/tilesets/" + tileset + ".yaml";
    const YAML::Node list = ParseYaml(*files, tileset_path)["animations"];
    std::vector<RoomTileAnimation> out;
    if (!list)
    {
        return out;
    }
    if (!list.IsSequence())
    {
        throw std::runtime_error(tileset_path + " in " + files->GetName() + ": animations must be a list of names");
    }
    for (const auto& item : list)
    {
        // The game loads only the first MAX_TILE_ANIMATIONS: it has that many slots
        if (out.size() == MAX_TILE_ANIMATIONS)
        {
            break;
        }
        const std::string name = item.IsScalar() ? item.Scalar() : std::string{};
        if (!IsAssetName(name))
        {
            throw std::runtime_error(tileset_path + " in " + files->GetName() + ": animations has \"" + name +
                "\", which can't be a file name");
        }
        const std::string base = "graphics/tilesets/" + name;
        const std::string where = base + ".yaml in " + files->GetName();
        const YAML::Node animation = RequireMap(ParseYaml(*files, base + ".yaml"), "animation", where);
        RoomTileAnimation& added = out.emplace_back();
        added.name = name;
        added.first_tile = RequireInt(animation, "first_tile", 0, 0x7FF, where + ": animation");
        added.tile_count = RequireInt(animation, "frame_tiles", 1, 0x800, where + ": animation");
        added.frame_count = RequireInt(animation, "frame_count", 1, 0xFF, where + ": animation");
        added.delay = RequireInt(animation, "frame_delay", 1, 0xFF, where + ": animation");
        added.frames = ReadTileImages(*files, base);
    }
    return out;
}

SoundBank AssetSource::GetSoundBank() const
{
    SoundBank bank;
    // ExportSound combines YM patches and instrument parameters in one document.
    bank.instruments = files->ReadText("sound/instruments.yaml");
    bank.parameters = bank.instruments;
    if (auto samples = files->Read("sound/pcm/samples.yaml"))
    {
        bank.samples.assign(samples->begin(), samples->end());
        if (auto first = files->Read("sound/pcm/pcmbank0.bin"))
        {
            bank.pcm0 = std::move(*first);
        }
        if (auto second = files->Read("sound/pcm/pcmbank1.bin"))
        {
            bank.pcm1 = std::move(*second);
        }
    }
    const auto mapping = ParseYaml(*files, "sound/bank_mapping.yaml");
    for (bool sfx : {false, true})
    {
        const auto slots = mapping[sfx ? "sfx_slots" : "music_slots"];
        if (!slots)
        {
            continue;
        }
        if (!slots.IsMap())
        {
            throw std::runtime_error("Invalid sound/bank_mapping.yaml");
        }
        for (const auto& entry : slots)
        {
            const int id = entry.first.as<uint8_t>() + (sfx ? 0 : 1);
            const auto name = entry.second.as<std::string>();
            if (id < (sfx ? 0x41 : 1) || id > (sfx ? 0x7A : 0x40) || !IsAssetName(name))
            {
                throw std::runtime_error("Invalid sound slot in sound/bank_mapping.yaml");
            }
            const auto path = (sfx ? "sound/sfx/" : "sound/music/") + name + ".yaml";
            if (auto bytes = files->Read(path))
            {
                bank.tracks[id].assign(bytes->begin(), bytes->end());
            }
        }
    }
    return bank;
}

RoomGraphics AssetSource::GetRoom(uint16_t index) const
{
    if (index >= room_names.size())
    {
        throw std::out_of_range("There is no room " + std::to_string(index) + " in " + files->GetName() + " (it has " +
            std::to_string(room_names.size()) + ")");
    }
    // RoomToYaml's output: { <name>: { map: Map189, tileset: Tileset10, ... } }
    const std::string& name = room_names[index];
    const std::string path = "rooms/" + name + ".yaml";
    const YAML::Node yaml = ParseYaml(*files, path);
    const YAML::Node room = yaml.IsMap() ? yaml[name] : YAML::Node();
    if (!room || !room.IsMap())
    {
        throw std::runtime_error(path + " in " + files->GetName() + " has no " + name);
    }
    const auto get_name = [&](const char* key)
    {
        const YAML::Node node = room[key];
        if (node && !node.IsScalar())
        {
            throw std::runtime_error(path + " in " + files->GetName() + ": " + std::string(key) + " is not a name");
        }
        const std::string value = node ? node.Scalar() : std::string{};
        if (!IsAssetName(value))
        {
            throw std::runtime_error(path + " in " + files->GetName() + (value.empty() ? " has no " + std::string(key) :
                ": " + std::string(key) + " \"" + value + "\" can't be a file name"));
        }
        return value;
    };

    RoomGraphics out;
    out.info.index = index;
    out.info.bgm = room["bgm"].as<uint8_t>(0xFF);
    out.info.name = name;
    // Just for showing, so anything readable will do
    const YAML::Node display_name = room["display_name"];
    out.info.display_name = display_name && display_name.IsScalar() && !display_name.Scalar().empty() ? display_name.Scalar() : name;
    out.info.map = get_name("map");
    out.info.tileset = get_name("tileset");
    out.info.primary_blockset = get_name("pri_blockset");
    out.info.secondary_blockset = get_name("sec_blockset");
    out.info.palette = get_name("room_palette");
    // As liblandstalker reads it (RoomToYaml): a level, 0-15. Archives always have it, but it's
    // only needed for gravity, so a room without it still shows
    if (room["room_z_begin"])
    {
        out.info.min_level = RequireInt(room, "room_z_begin", 0, 0x0F, path + " in " + files->GetName());
    }
    // Likewise: only needed for pits and ladders. (Without it, the highest level there is.)
    if (room["room_z_end"])
    {
        out.info.max_level = RequireInt(room, "room_z_end", 0, 0x0F, path + " in " + files->GetName());
    }

    const std::string tileset_base = "graphics/tilesets/" + out.info.tileset;
    out.tileset = ReadTileImages(*files, tileset_base);
    if (out.tileset.width != 8 || out.tileset.height != 8 || out.tileset.bpp != 4)
    {
        throw std::runtime_error(tileset_base + ".yaml in " + files->GetName() + " is not 8x8 4bpp tiles, as a room tileset must be");
    }
    out.animations = ReadTileAnimations(out.info.tileset);
    const auto effects = room_effects.find(index);
    if (effects != room_effects.end())
    {
        // The game sets each animation's frame count to this one when the room loads (LoadAnimTiles)
        if (effects->second.tile_animation_frame_count)
        {
            for (auto& animation : out.animations)
            {
                animation.frame_count = *effects->second.tile_animation_frame_count;
            }
        }
        if (effects->second.palette_animation)
        {
            RoomPaletteAnimation animation = *effects->second.palette_animation;
            animation.steps = ReadPaletteAnimationSteps(animation.name, animation.slots.size());
            out.palette_animations.push_back(std::move(animation));
        }
    }
    // The map's block indices count through the primary blockset, then the secondary
    out.blocks = ReadBlockset(out.info.primary_blockset);
    const auto secondary = ReadBlockset(out.info.secondary_blockset);
    out.blocks.insert(out.blocks.end(), secondary.begin(), secondary.end());
    out.palette = ReadRoomPalette(out.info.palette);
    out.map = ReadRoomMap(out.info.map);
    CheckRoomReferences(out, path + " in " + files->GetName());
    out.warps = ReadRoomWarps(room, index, path + " in " + files->GetName());
    out.doors = ReadRoomDoors(room, path + " in " + files->GetName());
    out.entities = ReadRoomEntities(room, path + " in " + files->GetName());
    out.entity_flags = ReadRoomEntityFlags(room, path + " in " + files->GetName());
    // A room that stands in for another as the story goes on (a variant) has its own warps, then
    // the other room's, its "original" (LoadAllWarps, roomwarps.asm): the destination of the last
    // of its room_transitions with on_flag_set: false, the entries for the rooms it is the variant
    // of (GetOriginalRoomNum's lookup, from this room's side)
    const uint16_t original = ReadOriginalRoom(room, index, path + " in " + files->GetName());
    out.info.original = original;
    if (original == index)
    {
        out.info.fall_destination = ReadRoomDestination(room, "fall_destination", path + " in " + files->GetName());
        out.info.climb_destination = ReadRoomDestination(room, "climb_destination", path + " in " + files->GetName());
    }
    else
    {
        const std::string& original_name = room_names[original];
        const std::string original_path = "rooms/" + original_name + ".yaml";
        try
        {
            const YAML::Node original_yaml = ParseYaml(*files, original_path);
            const YAML::Node original_room = original_yaml.IsMap() ? original_yaml[original_name] : YAML::Node();
            if (!original_room || !original_room.IsMap())
            {
                throw std::runtime_error(original_path + " in " + files->GetName() + " has no " + original_name);
            }
            const auto original_warps = ReadRoomWarps(original_room, original, original_path + " in " + files->GetName());
            out.warps.insert(out.warps.end(), original_warps.begin(), original_warps.end());
            // Where its pits and ladders lead are the original's too (LoadFallClimbDests looks them
            // up for GetOriginalRoomNum's room): the variant's own keys are never used. (In the
            // game's data, several variants have none where their original has one.)
            out.info.fall_destination = ReadRoomDestination(original_room, "fall_destination", original_path + " in " + files->GetName());
            out.info.climb_destination = ReadRoomDestination(original_room, "climb_destination", original_path + " in " + files->GetName());
        }
        catch (const std::exception& e)
        {
            throw std::runtime_error(std::string(e.what()) + " (needed for " + name + ", which stands in for " + original_name + ")");
        }
    }
    return out;
}

void AssetSource::ReadRoomEffects()
{
    // { Room524: { palette_animation: { palette: LavaPaletteRotation, slots: [8, 9], frame_delay: 16 } },
    //   Room493: { tile_animation_frame_count: 2 } }
    const std::string path = "rooms/room_effects.yaml";
    const std::string where = path + " in " + files->GetName();
    const YAML::Node root = ParseYaml(*files, path);
    if (!root || root.IsNull())
    {
        return;
    }
    if (!root.IsMap())
    {
        throw std::runtime_error(where + " is not a map of rooms to their effects");
    }
    std::map<std::string, uint16_t> indices;
    for (std::size_t i = 0; i < room_names.size(); ++i)
    {
        indices.emplace(room_names[i], static_cast<uint16_t>(i));
    }
    for (const auto& entry : root)
    {
        const std::string room = entry.first.IsScalar() ? entry.first.Scalar() : std::string{};
        const auto index = indices.find(room);
        if (index == indices.end())
        {
            throw std::runtime_error(where + ": \"" + room + "\" is not a room in rooms/rooms.yaml");
        }
        const std::string room_where = where + ": " + room;
        if (!entry.second.IsMap())
        {
            throw std::runtime_error(room_where + " is not a map of effects");
        }
        RoomEffects& effects = room_effects[index->second];
        for (const auto& effect : entry.second)
        {
            const std::string key = effect.first.IsScalar() ? effect.first.Scalar() : std::string{};
            if (key == "tile_animation_frame_count")
            {
                effects.tile_animation_frame_count = RequireInt(entry.second, "tile_animation_frame_count", 1, 0xFF, room_where);
            }
            else if (key == "palette_animation")
            {
                const YAML::Node node = RequireMap(entry.second, "palette_animation", room_where);
                const std::string effect_where = room_where + ": palette_animation";
                for (const auto& field : node)
                {
                    const std::string name = field.first.Scalar();
                    if (name != "palette" && name != "slots" && name != "frame_delay")
                    {
                        throw std::runtime_error(effect_where + " has a key this engine doesn't know: " + name);
                    }
                }
                RoomPaletteAnimation animation;
                const YAML::Node palette = node["palette"];
                animation.name = palette && palette.IsScalar() ? palette.Scalar() : std::string{};
                if (!IsAssetName(animation.name))
                {
                    throw std::runtime_error(effect_where + ": palette \"" + animation.name + "\" can't be a file name");
                }
                const YAML::Node slots = node["slots"];
                if (!slots || !slots.IsSequence() || slots.size() == 0)
                {
                    throw std::runtime_error(effect_where + ": slots must be a list of colours (palette line * 16 + colour, 0-63)");
                }
                for (const auto& slot : slots)
                {
                    const auto value = GetInt(slot, 0, 63);
                    if (!value || std::find(animation.slots.begin(), animation.slots.end(), *value) != animation.slots.end())
                    {
                        throw std::runtime_error(effect_where + ": slots must be different colours, each palette line * 16 + colour (0-63)");
                    }
                    animation.slots.push_back(*value);
                }
                animation.delay = RequireInt(node, "frame_delay", 1, 0xFFFF, effect_where);
                effects.palette_animation = std::move(animation);
            }
            else
            {
                throw std::runtime_error(room_where + " has an effect this engine doesn't know: " + key);
            }
        }
    }
}

std::vector<std::vector<uint16_t>> AssetSource::ReadPaletteAnimationSteps(const std::string& name, std::size_t slots) const
{
    // { steps: [ ["#B40000", "#FC9000"], ... ] }: a colour for each of the animation's slots
    const std::string path = "graphics/palettes/" + name + ".yaml";
    const YAML::Node list = ParseYaml(*files, path)["steps"];
    if (!list || !list.IsSequence() || list.size() == 0 || list.size() > 0x100)
    {
        throw std::runtime_error(path + " in " + files->GetName() + " has no steps (a list of 1 to 256 lists of colours)");
    }
    std::vector<std::vector<uint16_t>> steps;
    for (const auto& step : list)
    {
        if (!step.IsSequence() || step.size() != slots)
        {
            throw std::runtime_error(path + " in " + files->GetName() + ": each step must have " + std::to_string(slots) +
                " colours, one for each slot its animation writes");
        }
        auto& colours = steps.emplace_back();
        for (const auto& colour : step)
        {
            colours.push_back(ReadColour(*files, path, colour));
        }
    }
    return steps;
}

uint16_t AssetSource::ReadOriginalRoom(const YAML::Node& room, uint16_t index, const std::string& where) const
{
    // RoomToYaml's flags.room_transitions, each { flag: 3, on_flag_set: false, destination: Room185 }
    const YAML::Node flags = room["flags"];
    const YAML::Node list = flags && flags.IsMap() ? flags["room_transitions"] : YAML::Node();
    uint16_t original = index;
    if (!list || !list.IsSequence())
    {
        return original;
    }
    for (std::size_t i = 0; i < list.size(); ++i)
    {
        const YAML::Node entry = list[i];
        const std::string context = where + ": flags.room_transitions[" + std::to_string(i) + "]";
        if (!entry.IsMap() || !entry["on_flag_set"] || !entry["destination"] || !entry["destination"].IsScalar())
        {
            throw std::runtime_error(context + " needs on_flag_set and destination");
        }
        bool on_flag_set = true;
        if (!YAML::convert<bool>::decode(entry["on_flag_set"], on_flag_set))
        {
            throw std::runtime_error(context + ".on_flag_set is not true or false");
        }
        if (on_flag_set)
        {
            continue;
        }
        const auto destination = std::find(room_names.begin(), room_names.end(), entry["destination"].Scalar());
        if (destination == room_names.end())
        {
            throw std::runtime_error(context + ".destination \"" + entry["destination"].Scalar() + "\" is not a room in rooms/rooms.yaml");
        }
        original = static_cast<uint16_t>(destination - room_names.begin());
    }
    return original;
}

std::optional<uint16_t> AssetSource::ReadRoomDestination(const YAML::Node& room, const char* key, const std::string& where) const
{
    // RoomToYaml's fall_destination and climb_destination: none, or a room's name, resolved as
    // RoomToYaml::ImportFromYaml resolves them. The engine is more lenient than that import: a
    // missing key (which the import takes as "leave the value alone") and a null both mean none.
    const YAML::Node node = room[key];
    if (!node || node.IsNull())
    {
        return std::nullopt;
    }
    const std::string name = node.IsScalar() ? node.Scalar() : std::string{};
    if (name == "none")
    {
        return std::nullopt;
    }
    const auto found = std::find(room_names.begin(), room_names.end(), name);
    if (found == room_names.end())
    {
        throw std::runtime_error(where + ": " + key + " \"" + name + "\" is not a room in rooms/rooms.yaml");
    }
    return static_cast<uint16_t>(found - room_names.begin());
}

std::vector<RoomWarp> AssetSource::ReadRoomWarps(const YAML::Node& room, uint16_t index, const std::string& where) const
{
    // RoomToYaml's warps, each { type: 0, direction: forward, size: {width: 1, height: 1},
    // target: Room233, source: {x: 40, y: 26}, destination: {x: 19, y: 19} }, source being this
    // room's doorway cell. direction says which room comes first in the game's table: forward,
    // this one; reverse, the target. Checked as RoomToYaml::ImportFromYaml checks them, so what
    // loads here loads in liblandstalker too.
    std::vector<RoomWarp> warps;
    const YAML::Node list = room["warps"];
    if (!list || list.IsNull())
    {
        return warps;
    }
    if (!list.IsSequence())
    {
        throw std::runtime_error(where + ": warps is not a list");
    }
    for (std::size_t i = 0; i < list.size(); ++i)
    {
        const YAML::Node node = list[i];
        const std::string context = where + ": warps[" + std::to_string(i) + "]";
        if (!node.IsMap())
        {
            throw std::runtime_error(context + " is not a map");
        }
        RoomWarp& warp = warps.emplace_back();
        warp.type = static_cast<RoomWarp::Type>(RequireInt(node, "type", 0, 3, context));
        const YAML::Node size = RequireMap(node, "size", context);
        warp.width = RequireInt(size, "width", 1, 3, context + ".size");
        warp.height = RequireInt(size, "height", 1, 3, context + ".size");
        if (warp.width * warp.height == 6)
        {
            throw std::runtime_error(context + ".size can't be 2x3 or 3x2: the game can't hold that size");
        }
        const YAML::Node source = RequireMap(node, "source", context);
        warp.x = RequireInt(source, "x", 0, 0xFF, context + ".source");
        warp.y = RequireInt(source, "y", 0, 0xFF, context + ".source");
        const YAML::Node destination = RequireMap(node, "destination", context);
        warp.target_x = RequireInt(destination, "x", 0, 0xFF, context + ".destination");
        warp.target_y = RequireInt(destination, "y", 0, 0xFF, context + ".destination");
        const YAML::Node direction = node["direction"];
        const std::string value = direction && direction.IsScalar() ? direction.Scalar() : std::string{};
        if (value != "forward" && value != "reverse")
        {
            throw std::runtime_error(context + ".direction \"" + value + "\" is not forward or reverse");
        }
        warp.first = value == "forward";
        const YAML::Node target = node["target"];
        const std::string target_name = target && target.IsScalar() ? target.Scalar() : std::string{};
        const auto found = std::find(room_names.begin(), room_names.end(), target_name);
        if (found == room_names.end())
        {
            throw std::runtime_error(context + ".target \"" + target_name + "\" is not a room in rooms/rooms.yaml");
        }
        warp.target = static_cast<uint16_t>(found - room_names.begin());
        if (warp.target == index && !warp.first)
        {
            // A warp within one room runs only from the first cell to the second (roomwarps.asm
            // matches room1 first): written from the second's end, it leads back to the source
            std::swap(warp.x, warp.target_x);
            std::swap(warp.y, warp.target_y);
            warp.first = true;
        }
    }
    return warps;
}

std::vector<RoomDoor> AssetSource::ReadRoomDoors(const YAML::Node& room, const std::string& where) const
{
    // RoomToYaml's doors, each { x: 12, y: 6, size: 0 }, in heightmap cells
    std::vector<RoomDoor> doors;
    const YAML::Node list = room["doors"];
    if (!list || list.IsNull())
    {
        return doors;
    }
    if (!list.IsSequence())
    {
        throw std::runtime_error(where + ": doors is not a list");
    }
    for (std::size_t i = 0; i < list.size(); ++i)
    {
        const YAML::Node node = list[i];
        const std::string context = where + ": doors[" + std::to_string(i) + "]";
        if (!node.IsMap())
        {
            throw std::runtime_error(context + " is not a map");
        }
        RoomDoor& door = doors.emplace_back();
        door.x = RequireInt(node, "x", 0, 0x3F, context) + RoomMap::HEIGHTMAP_OFFSET;
        door.y = RequireInt(node, "y", 0, 0x3F, context) + RoomMap::HEIGHTMAP_OFFSET;
        door.size = static_cast<uint8_t>(RequireInt(node, "size", 0, 3, context));
    }
    return doors;
}

SpriteSheet AssetSource::GetSprite(uint8_t id) const
{
    if (!sprites_error.empty())
    {
        throw std::runtime_error(sprites_error);
    }
    if (!sprite_names)
    {
        throw std::logic_error("No sprite names, and no error saying why");
    }
    if (id >= sprite_names->size())
    {
        throw std::out_of_range("There is no sprite " + std::to_string(id) + " in " + files->GetName() + " (it has " +
            std::to_string(sprite_names->size()) + ")");
    }
    // SpriteData::WriteSpriteSheet's files: the frames in a grid of equal cells, and a YAML file
    // holding GetSpriteMetadataYaml's block ({ <name>: { sprite_id: 0, frame_count: 71,
    // animations: {...}, ... } }) and the grid's layout ({ spritesheet: { columns: 8, rows: 9,
    // cell_width: 96, cell_height: 80, origin: [56, 48] } })
    const std::string folder = "graphics/sprites/" + (*sprite_names)[id] + "/";
    const std::string yaml_path = folder + "sheet.yaml";
    const std::string png_path = folder + "sheet.png";
    const std::string where = yaml_path + " in " + files->GetName();
    const YAML::Node yaml = ParseYaml(*files, yaml_path);
    if (!yaml.IsMap())
    {
        throw std::runtime_error(where + " is not a sprite sheet");
    }
    // Generous limits, just to keep the numbers sensible
    constexpr int MAX_CELL_SIZE = 1024;
    constexpr int MAX_GRID_SIZE = 1024;
    const YAML::Node grid = RequireMap(yaml, "spritesheet", where);
    const std::string grid_where = where + ": spritesheet";
    const int columns = RequireInt(grid, "columns", 1, MAX_GRID_SIZE, grid_where);
    const int rows = RequireInt(grid, "rows", 1, MAX_GRID_SIZE, grid_where);
    SpriteSheet out;
    out.frame_width = RequireInt(grid, "cell_width", 1, MAX_CELL_SIZE, grid_where);
    out.frame_height = RequireInt(grid, "cell_height", 1, MAX_CELL_SIZE, grid_where);
    const YAML::Node origin = grid["origin"];
    const auto origin_x = origin && origin.IsSequence() && origin.size() == 2 ? GetInt(origin[0], -MAX_CELL_SIZE, MAX_CELL_SIZE) : std::nullopt;
    const auto origin_y = origin && origin.IsSequence() && origin.size() == 2 ? GetInt(origin[1], -MAX_CELL_SIZE, MAX_CELL_SIZE) : std::nullopt;
    if (!origin_x || !origin_y)
    {
        throw std::runtime_error(grid_where + ": origin must be [x, y]");
    }
    out.origin_x = *origin_x;
    out.origin_y = *origin_y;

    // The sprite's block is the one with a sprite_id, as the Landstalker Editor's
    // SpriteData::ReadSpriteSheetInfo finds it
    std::optional<YAML::Node> sprite;
    for (const auto& entry : yaml)
    {
        if (entry.second.IsMap() && entry.second["sprite_id"])
        {
            if (sprite)
            {
                throw std::runtime_error(where + " has more than one sprite (blocks with a sprite_id)");
            }
            sprite.emplace(entry.second);
        }
    }
    if (!sprite)
    {
        throw std::runtime_error(where + " has no sprite (a block with a sprite_id)");
    }
    // Its size, from SpriteDimensionsLookup, as GetSpriteMetadataYaml scales it: base in eighths
    // and height in sixteenths (the game's bytes, 0-255)
    const YAML::Node hitbox = RequireMap(*sprite, "hitbox", where);
    CheckKeys(hitbox, {"base", "height"}, where + ": hitbox");
    out.size = RequireSteps(hitbox, "base", 8, 0, 0xFF, where + ": hitbox");
    out.height = RequireSteps(hitbox, "height", 16, 0, 0xFF, where + ": hitbox");
    // Its animation flags, packed as the game keeps them (liblandstalker's AnimationFlags::Pack)
    const YAML::Node flags = RequireMap(*sprite, "animation_flags", where);
    const std::string flags_where = where + ": animation_flags";
    CheckKeys(flags, {"idle_frame_count", "dedicated_idle_frames", "dedicated_jump_frames", "walk_frame_count",
        "dedicated_damage_frames", "no_rotate", "full_animations"}, flags_where);
    const int idle_frames = RequireInt(flags, "idle_frame_count", 1, 2, flags_where);
    const int walk_frames = RequireInt(flags, "walk_frame_count", 2, 4, flags_where);
    if (walk_frames == 3)
    {
        throw std::runtime_error(flags_where + ": walk_frame_count must be 2 or 4");
    }
    out.animation_flags = static_cast<uint8_t>(
        (idle_frames == 1 ? SpriteSheet::ANIM_ONE_IDLE_FRAME : 0) |
        (RequireBool(flags, "dedicated_idle_frames", flags_where) ? SpriteSheet::ANIM_DEDICATED_IDLE_FRAMES : 0) |
        (RequireBool(flags, "dedicated_jump_frames", flags_where) ? SpriteSheet::ANIM_DEDICATED_JUMP_FRAMES : 0) |
        (walk_frames == 2 ? SpriteSheet::ANIM_TWO_WALK_FRAMES : 0) |
        (RequireBool(flags, "no_rotate", flags_where) ? SpriteSheet::ANIM_NO_ROTATE : 0) |
        (RequireBool(flags, "dedicated_damage_frames", flags_where) ? SpriteSheet::ANIM_DEDICATED_DAMAGE_FRAMES : 0) |
        (RequireBool(flags, "full_animations", flags_where) ? SpriteSheet::ANIM_FULL_ANIMATIONS : 0));

    // Frame indices are 16-bit
    const int cells = columns * rows;
    const int frame_count = RequireInt(*sprite, "frame_count", 0, std::min(cells, 0x10000), where);
    const YAML::Node animations = RequireMap(*sprite, "animations", where);
    std::set<std::string> animation_names;
    // In the file's order, which is the game's
    for (const auto& entry : animations)
    {
        const std::string name = entry.first.IsScalar() ? entry.first.Scalar() : std::string{};
        if (name.empty() || !animation_names.insert(name).second)
        {
            throw std::runtime_error(where + ": animation \"" + name + "\" is " + (name.empty() ? "not a name" : "listed twice"));
        }
        if (!entry.second.IsSequence())
        {
            throw std::runtime_error(where + ": animation " + name + " is not a list of frames");
        }
        auto& animation = out.animations.emplace_back();
        for (const auto& frame : entry.second)
        {
            const auto index = GetInt(frame, 0, frame_count - 1);
            if (!index)
            {
                throw std::runtime_error(where + ": animation " + name + " has a frame that isn't a number from 0 to " +
                    std::to_string(frame_count - 1) + " (frame_count is " + std::to_string(frame_count) + ")");
            }
            animation.push_back(static_cast<uint16_t>(*index));
        }
    }

    const IndexedPng image = DecodeIndexedPng(files->ReadRequired(png_path), png_path + " in " + files->GetName());
    const std::size_t width = static_cast<std::size_t>(columns) * out.frame_width;
    const std::size_t height = static_cast<std::size_t>(rows) * out.frame_height;
    if (image.width != width || image.height != height)
    {
        throw std::runtime_error(png_path + " in " + files->GetName() + " is " + std::to_string(image.width) + "x" +
            std::to_string(image.height) + ", not " + std::to_string(width) + "x" + std::to_string(height) + " (" +
            std::to_string(columns) + "x" + std::to_string(rows) + " cells of " + std::to_string(out.frame_width) + "x" +
            std::to_string(out.frame_height) + ", as sheet.yaml says)");
    }
    out.frames.reserve(frame_count);
    for (int k = 0; k < frame_count; ++k)
    {
        const std::size_t x0 = static_cast<std::size_t>(k % columns) * out.frame_width;
        const std::size_t y0 = static_cast<std::size_t>(k / columns) * out.frame_height;
        auto& frame = out.frames.emplace_back();
        frame.reserve(static_cast<std::size_t>(out.frame_width) * out.frame_height);
        for (int y = 0; y < out.frame_height; ++y)
        {
            const auto row = image.pixels.begin() + static_cast<std::ptrdiff_t>((y0 + y) * image.width + x0);
            frame.insert(frame.end(), row, row + out.frame_width);
        }
        for (const uint8_t value : frame)
        {
            if (value > 15)
            {
                throw std::runtime_error(png_path + " in " + files->GetName() + " uses colour " + std::to_string(value) +
                    ": sprites have 16 colours (0-15)");
            }
        }
    }
    return out;
}

std::array<uint16_t, 16> AssetSource::GetPlayerPalette(uint8_t sword, uint8_t armour) const
{
    // EquipmentPaletteSwap: the thunder and ice sword colours are in reverse item-id order.
    constexpr std::array<int, 5> sword_indices{0, 1, 3, 2, 4};
    const int sword_index = sword < sword_indices.size() ? sword_indices[sword] : 0;
    const int armour_index = armour >= 9 && armour <= 12 ? armour - 8 : 0;
    std::array<uint16_t, 16> palette{};
    ReadPaletteSlots("DefaultPlayerPal", 0, 15, "the player's palette", palette);
    ReadPaletteSlots("ArmourPalSwaps_" + std::to_string(armour_index), 11, 12, "an armour palette", palette);
    ReadPaletteSlots("SwordPalSwaps_" + std::to_string(sword_index), 13, 14, "a sword palette", palette);
    palette[0] = 0; // Transparent
    return palette;
}

std::array<uint16_t, 16> AssetSource::GetStatusBarPalette() const
{
    // InitPalettes (screeninit.asm) copies StatusBarPal's 5 colours to line 3's colours 10-14
    std::array<uint16_t, 16> palette{};
    ReadPaletteSlots("StatusBarPal", 10, 14, "the status bar's palette", palette);
    return palette;
}

const EntityTypes& AssetSource::GetEntityTypes() const
{
    if (!entity_types)
    {
        throw std::runtime_error(entities_error);
    }
    return *entity_types;
}

const EntitySpawnRules& AssetSource::GetEntitySpawnRules() const
{
    if (!spawn_rules)
    {
        throw std::runtime_error(entities_error);
    }
    return *spawn_rules;
}

const PhysicsRules& AssetSource::GetPhysicsRules() const
{
    if (!physics_rules)
    {
        throw std::runtime_error(physics_error);
    }
    return *physics_rules;
}

uint8_t AssetSource::FindSprite(const YAML::Node& node, const std::string& key, const std::string& where) const
{
    const std::string name = node && node.IsScalar() ? node.Scalar() : std::string{};
    const auto found = std::find(sprite_names->begin(), sprite_names->end(), name);
    if (found == sprite_names->end())
    {
        throw std::runtime_error(where + ": " + key + " \"" + name + "\" is not a sprite in graphics/sprites/sprites.yaml");
    }
    return static_cast<uint8_t>(found - sprite_names->begin());
}

EntitySpawnRules AssetSource::ReadEntitySpawnRules() const
{
    // SpriteData::GetEntitySpawnRulesYaml, every key required: { speeds: [0, 1, 2, 4, 8, 0, 74, 18],
    // first_item_type: 192, item: { sprite: SpriteGfx035, animation_mask: 0x38, animation_shift: 3,
    // frame_mask: 0x7 }, chest: { sprite: SpriteGfx036, opened_frame: 3, opened_size: 8,
    // opened_height: 24 }, wide_sprite_centring: {min_size: 12, offset: 8},
    // animation_flags_offset: {animation_flags: 3, offset: 2},
    // spawn_poses: { SpriteGfx024: {animation: 2, frame: 0, flip_with_facing: true}, ... },
    // item_drop_chances: [64, 128, 256, 512, 1024, 2048, 0, 1] }
    const std::string path = "entities/spawn_rules.yaml";
    const std::string where = path + " in " + files->GetName();
    const YAML::Node root = ParseYaml(*files, path);
    if (!root.IsMap() || root.size() == 0)
    {
        throw std::runtime_error(where + " has no spawn rules");
    }
    CheckKeys(root, {"speeds", "first_item_type", "item", "chest", "wide_sprite_centring", "animation_flags_offset",
        "spawn_poses", "item_drop_chances"}, where);
    EntitySpawnRules rules;
    const auto read_list = [&](const char* key, auto& out, int maximum)
    {
        const YAML::Node list = root[key];
        const std::string error = where + ": " + key + " must be a list of " + std::to_string(out.size()) +
            " numbers from 0 to " + std::to_string(maximum);
        if (!list || !list.IsSequence() || list.size() != out.size())
        {
            throw std::runtime_error(error);
        }
        for (std::size_t i = 0; i < out.size(); ++i)
        {
            const auto value = GetInt(list[i], 0, maximum);
            if (!value)
            {
                throw std::runtime_error(error);
            }
            out[i] = static_cast<std::remove_reference_t<decltype(out[i])>>(*value);
        }
    };
    read_list("speeds", rules.speeds, 0xFF);
    rules.first_item_type = static_cast<uint16_t>(RequireInt(root, "first_item_type", 0, 0xFF, where));

    const YAML::Node item = RequireMap(root, "item", where);
    const std::string item_where = where + ": item";
    CheckKeys(item, {"sprite", "animation_mask", "animation_shift", "frame_mask"}, item_where);
    rules.item_sprite = FindSprite(item["sprite"], "sprite", item_where);
    rules.item_animation_mask = static_cast<uint8_t>(RequireInt(item, "animation_mask", 0, 0xFF, item_where));
    rules.item_animation_shift = RequireInt(item, "animation_shift", 0, 15, item_where);
    rules.item_frame_mask = static_cast<uint8_t>(RequireInt(item, "frame_mask", 0, 0xFF, item_where));

    const YAML::Node chest = RequireMap(root, "chest", where);
    const std::string chest_where = where + ": chest";
    CheckKeys(chest, {"sprite", "opened_frame", "opened_size", "opened_height"}, chest_where);
    rules.chest_sprite = FindSprite(chest["sprite"], "sprite", chest_where);
    rules.chest_opened_frame = static_cast<uint8_t>(RequireInt(chest, "opened_frame", 0, 0xFF, chest_where));
    rules.chest_opened_size = static_cast<uint8_t>(RequireInt(chest, "opened_size", 0, 0xFF, chest_where));
    rules.chest_opened_height = static_cast<uint8_t>(RequireInt(chest, "opened_height", 0, 0xFF, chest_where));

    const YAML::Node wide = RequireMap(root, "wide_sprite_centring", where);
    const std::string wide_where = where + ": wide_sprite_centring";
    CheckKeys(wide, {"min_size", "offset"}, wide_where);
    rules.wide_min_size = static_cast<uint8_t>(RequireInt(wide, "min_size", 0, 0xFF, wide_where));
    rules.wide_offset = static_cast<uint8_t>(RequireInt(wide, "offset", 0, 15, wide_where));

    const YAML::Node offset = RequireMap(root, "animation_flags_offset", where);
    const std::string offset_where = where + ": animation_flags_offset";
    CheckKeys(offset, {"animation_flags", "offset"}, offset_where);
    rules.animation_offset_flags = static_cast<uint8_t>(RequireInt(offset, "animation_flags", 0, 0xFF, offset_where));
    rules.animation_offset = static_cast<uint8_t>(RequireInt(offset, "offset", 0, 0xFF, offset_where));

    for (const auto& entry : RequireMap(root, "spawn_poses", where))
    {
        const uint8_t sprite = FindSprite(entry.first, "spawn_poses", where);
        const std::string pose_where = where + ": spawn_poses: " + entry.first.Scalar();
        if (!entry.second.IsMap())
        {
            throw std::runtime_error(pose_where + " is not a map");
        }
        CheckKeys(entry.second, {"animation", "frame", "flip_with_facing"}, pose_where);
        EntitySpawnRules::SpawnPose pose;
        pose.animation = static_cast<uint8_t>(RequireInt(entry.second, "animation", 0, 0xFF, pose_where));
        pose.frame = static_cast<uint8_t>(RequireInt(entry.second, "frame", 0, 0xFF, pose_where));
        pose.flip_with_facing = RequireBool(entry.second, "flip_with_facing", pose_where);
        if (!rules.spawn_poses.emplace(sprite, pose).second)
        {
            throw std::runtime_error(pose_where + " is given twice");
        }
    }
    read_list("item_drop_chances", rules.item_drop_chances, 0xFFFF);
    return rules;
}

PhysicsRules AssetSource::ReadPhysicsRules() const
{
    // SpriteData::GetPhysicsRulesYaml, every key required: { player: { size: 8, height: 31 },
    // gravity: { fall_steps: [1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8] },
    // hitbox: { flat_top_sprite: SpriteGfx028 }, collision: { non_hostile_test_blocks_permanent: true,
    // overlapping_player_moves: test_non_hostile } }
    const std::string path = "entities/physics.yaml";
    const std::string where = path + " in " + files->GetName();
    const YAML::Node root = ParseYaml(*files, path);
    if (!root.IsMap() || root.size() == 0)
    {
        throw std::runtime_error(where + " has no physics rules");
    }
    // Every key is required, and no other is known
    const auto require_keys = [](const YAML::Node& node, std::initializer_list<std::string_view> keys, const std::string& at)
    {
        CheckKeys(node, keys, at);
        for (const auto key : keys)
        {
            if (!node[std::string(key)])
            {
                throw std::runtime_error(at + " lacks " + std::string(key));
            }
        }
    };
    require_keys(root, {"player", "gravity", "hitbox", "collision"}, where);
    PhysicsRules rules;

    const YAML::Node player = RequireMap(root, "player", where);
    const std::string player_where = where + ": player";
    require_keys(player, {"size", "height"}, player_where);
    rules.player_size = static_cast<uint8_t>(RequireInt(player, "size", 2, 0x3E, player_where));
    if (rules.player_size % 2 != 0)
    {
        throw std::runtime_error(player_where + ": size must be even (RotationAndSize's bits 1-5)");
    }
    rules.player_height = static_cast<uint8_t>(RequireInt(player, "height", 1, 0xFF, player_where));

    const YAML::Node gravity = RequireMap(root, "gravity", where);
    const std::string gravity_where = where + ": gravity";
    require_keys(gravity, {"fall_steps"}, gravity_where);
    const YAML::Node steps = RequireList(gravity, "fall_steps", gravity_where);
    const std::string steps_error = gravity_where + ": fall_steps must be a list of " +
        std::to_string(rules.fall_steps.size()) + " numbers from 1 to 255";
    if (steps.size() != rules.fall_steps.size())
    {
        throw std::runtime_error(steps_error);
    }
    for (std::size_t i = 0; i < rules.fall_steps.size(); ++i)
    {
        const auto step = GetInt(steps[i], 1, 0xFF);
        if (!step)
        {
            throw std::runtime_error(steps_error);
        }
        rules.fall_steps[i] = static_cast<uint8_t>(*step);
    }

    const YAML::Node hitbox = RequireMap(root, "hitbox", where);
    const std::string hitbox_where = where + ": hitbox";
    require_keys(hitbox, {"flat_top_sprite"}, hitbox_where);
    rules.flat_top_sprite = FindSprite(hitbox["flat_top_sprite"], "flat_top_sprite", hitbox_where);

    const YAML::Node collision = RequireMap(root, "collision", where);
    const std::string collision_where = where + ": collision";
    require_keys(collision, {"non_hostile_test_blocks_permanent", "overlapping_player_moves"}, collision_where);
    rules.non_hostile_test_blocks_permanent = RequireBool(collision, "non_hostile_test_blocks_permanent", collision_where);
    const std::string moves = GetString(collision, "overlapping_player_moves");
    if (moves == "test_non_hostile")
    {
        rules.overlapping_player_moves = PhysicsRules::OverlappingMoves::TEST_NON_HOSTILE;
    }
    else if (moves == "untested")
    {
        rules.overlapping_player_moves = PhysicsRules::OverlappingMoves::UNTESTED;
    }
    else
    {
        throw std::runtime_error(collision_where + ": overlapping_player_moves must be test_non_hostile or untested");
    }
    return rules;
}

EntityTypes AssetSource::ReadEntityTypes(const EntitySpawnRules& rules) const
{
    // SpriteData::GetEntitiesMetadataYaml: a list, each element the type's name (which needn't be
    // unique) mapped to its block, e.g. { entities: [ { Orc 1: { entity_id: 4, sprite: SpriteGfx019,
    // low_palette: LowSpritePal003, enemy_stats: { health: 4, attack: 2, defence: 5, gold_drop: 2,
    // item_drop: 0, item_drop_probability: 0 } } }, ... ] }. A palette, talk_sfx or enemy_stats left
    // out means none; an item (entity_id from first_item_type up) has item_properties, and only an item.
    const std::string path = "entities/entities.yaml";
    const std::string where = path + " in " + files->GetName();
    const YAML::Node root = ParseYaml(*files, path);
    if (!root.IsMap())
    {
        throw std::runtime_error(where + " is not a map holding the entities list");
    }
    CheckKeys(root, {"entities"}, where);
    const YAML::Node list = root["entities"];
    if (!list || !list.IsSequence())
    {
        throw std::runtime_error(where + ": entities must be a list");
    }
    // Types share palettes: read each file once
    std::map<std::string, std::array<uint16_t, 16>> palettes[2];
    const auto read_palette = [&](const YAML::Node& node, bool high, const std::string& context) -> const std::array<uint16_t, 16>&
    {
        const char* key = high ? "high_palette" : "low_palette";
        const std::string name = node.IsScalar() ? node.Scalar() : std::string{};
        if (!IsAssetName(name))
        {
            throw std::runtime_error(context + ": " + key + " \"" + name + "\" can't be a file name");
        }
        auto& cache = palettes[high ? 1 : 0];
        auto found = cache.find(name);
        if (found == cache.end())
        {
            std::array<uint16_t, 16> colours{};
            try
            {
                if (high)
                {
                    ReadPaletteSlots(name, EntityType::HIGH_PALETTE_FIRST_SLOT, EntityType::HIGH_PALETTE_FIRST_SLOT + 6,
                        "a high sprite palette", colours);
                }
                else
                {
                    ReadPaletteSlots(name, EntityType::LOW_PALETTE_FIRST_SLOT, EntityType::LOW_PALETTE_FIRST_SLOT + 5,
                        "a low sprite palette", colours);
                }
            }
            catch (const std::exception& e)
            {
                throw std::runtime_error(std::string(e.what()) + " (" + context + "'s " + key + ")");
            }
            found = cache.emplace(name, colours).first;
        }
        return found->second;
    };

    EntityTypes types;
    for (std::size_t i = 0; i < list.size(); ++i)
    {
        const YAML::Node element = list[i];
        const std::string context = where + ": entities[" + std::to_string(i) + "]";
        if (!element.IsMap() || element.size() != 1 || !element.begin()->first.IsScalar() || !element.begin()->second.IsMap())
        {
            throw std::runtime_error(context + " is not a map of a type's name to its block");
        }
        EntityType type;
        type.name = element.begin()->first.Scalar();
        const YAML::Node body = element.begin()->second;
        const std::string type_where = context + " (" + type.name + ")";
        CheckKeys(body, {"entity_id", "sprite", "low_palette", "high_palette", "talk_sfx", "item_properties", "enemy_stats"}, type_where);
        const int id = RequireInt(body, "entity_id", 0, 0xFF, type_where);
        type.sprite = FindSprite(body["sprite"], "sprite", type_where);
        if (body["low_palette"])
        {
            const auto& colours = read_palette(body["low_palette"], false, type_where);
            type.low_palette.emplace();
            std::copy_n(colours.begin() + EntityType::LOW_PALETTE_FIRST_SLOT, type.low_palette->size(), type.low_palette->begin());
        }
        if (body["high_palette"])
        {
            const auto& colours = read_palette(body["high_palette"], true, type_where);
            type.high_palette.emplace();
            std::copy_n(colours.begin() + EntityType::HIGH_PALETTE_FIRST_SLOT, type.high_palette->size(), type.high_palette->begin());
        }
        if (body["talk_sfx"])
        {
            type.talk_sfx = static_cast<uint8_t>(RequireInt(body, "talk_sfx", 0, 0xFF, type_where));
        }
        const bool item = id >= rules.first_item_type;
        if (body["item_properties"])
        {
            if (!item)
            {
                throw std::runtime_error(type_where + " has item_properties, but isn't an item (those are types " +
                    std::to_string(rules.first_item_type) + " up: entities/spawn_rules.yaml's first_item_type)");
            }
            const YAML::Node node = RequireMap(body, "item_properties", type_where);
            const std::string item_where = type_where + ": item_properties";
            CheckKeys(node, {"use_verb", "equipment_index", "max_quantity", "price"}, item_where);
            auto& properties = type.item_properties.emplace();
            properties.use_verb = static_cast<uint16_t>(RequireInt(node, "use_verb", 12, 27, item_where));
            properties.equipment_index = static_cast<uint8_t>(RequireInt(node, "equipment_index", 0, 0xFF, item_where));
            properties.max_quantity = RequireInt(node, "max_quantity", 0, 15, item_where);
            properties.price = static_cast<uint16_t>(RequireInt(node, "price", 0, 0xFFFF, item_where));
        }
        else if (item)
        {
            throw std::runtime_error(type_where + " is an item (types " + std::to_string(rules.first_item_type) +
                " up are: entities/spawn_rules.yaml's first_item_type), so it needs item_properties");
        }
        if (body["enemy_stats"])
        {
            const YAML::Node node = RequireMap(body, "enemy_stats", type_where);
            const std::string enemy_where = type_where + ": enemy_stats";
            CheckKeys(node, {"health", "attack", "defence", "gold_drop", "item_drop", "item_drop_probability"}, enemy_where);
            auto& stats = type.enemy_stats.emplace();
            stats.health = static_cast<uint8_t>(RequireInt(node, "health", 0, 0xFF, enemy_where));
            stats.attack = RequireInt(node, "attack", 0, 0x7F, enemy_where);
            stats.defence = static_cast<uint8_t>(RequireInt(node, "defence", 0, 0xFF, enemy_where));
            stats.gold_drop = static_cast<uint8_t>(RequireInt(node, "gold_drop", 0, 0xFF, enemy_where));
            stats.item_drop = RequireInt(node, "item_drop", 0, 0x3F, enemy_where);
            stats.item_drop_probability = RequireInt(node, "item_drop_probability", 0, 7, enemy_where);
        }
        if (!types.emplace(static_cast<uint16_t>(id), std::move(type)).second)
        {
            throw std::runtime_error(type_where + ": entity_id " + std::to_string(id) + " is listed twice");
        }
    }
    return types;
}

std::vector<RoomEntity> AssetSource::ReadRoomEntities(const YAML::Node& room, const std::string& where) const
{
    // RoomToYaml's entities, each { type: 4, position: {x: 28.5, y: 42.5, z: 2}, orientation: SW,
    // palette: 1, speed: 1, behaviour: 1, dialogue: 0, flags: { hostile: true, no_rotate: false, ... },
    // copy_source: 0 }, and a chest's chest_contents: 50. Checked as RoomToYaml::ImportFromYaml checks
    // them, but for its limit of 15 entities (the game's slots). Required, but for a source whose
    // sprites can't be read: RoomToYaml leaves the key out when the ROM's sprite data can't be
    // read, which leaves sprites.yaml unreadable too, and a room then still shows, with none.
    std::vector<RoomEntity> entities;
    const YAML::Node list = RequireList(room, "entities", where, !sprites_error.empty());
    for (std::size_t i = 0; i < list.size(); ++i)
    {
        const YAML::Node node = list[i];
        const std::string context = where + ": entities[" + std::to_string(i) + "]";
        if (!node.IsMap())
        {
            throw std::runtime_error(context + " is not a map");
        }
        CheckKeys(node, {"type", "position", "orientation", "palette", "speed", "behaviour", "dialogue", "flags",
            "copy_source", "chest_contents"}, context);
        RoomEntity& entity = entities.emplace_back();
        entity.type = static_cast<uint16_t>(RequireInt(node, "type", 0, 0xFF, context));

        // x and y in half cells from 0.5 to 64, which InitialiseSprites makes a cell and a SubX of 0
        // or 8 (_chkHalfX); z in half levels from 0 to 15.5, 8 to the half level (_readZ)
        const YAML::Node position = RequireMap(node, "position", context);
        const std::string position_where = context + ".position";
        CheckKeys(position, {"x", "y", "z"}, position_where);
        const int x = RequireSteps(position, "x", 2, 1, 128, position_where) * 8;
        const int y = RequireSteps(position, "y", 2, 1, 128, position_where) * 8;
        entity.position.x = x / 16;
        entity.position.sub_x = x % 16;
        entity.position.y = y / 16;
        entity.position.sub_y = y % 16;
        entity.position.z = RequireSteps(position, "z", 2, 0, 31, position_where) * 8;
        const YAML::Node orientation = node["orientation"];
        const std::string facing = orientation && orientation.IsScalar() ? orientation.Scalar() : std::string{};
        if (facing == "NE")
        {
            entity.position.facing = Facing::NORTH_EAST;
        }
        else if (facing == "SE")
        {
            entity.position.facing = Facing::SOUTH_EAST;
        }
        else if (facing == "SW")
        {
            entity.position.facing = Facing::SOUTH_WEST;
        }
        else if (facing == "NW")
        {
            entity.position.facing = Facing::NORTH_WEST;
        }
        else
        {
            throw std::runtime_error(context + ".orientation \"" + facing + "\" is not NE, SE, SW or NW");
        }

        entity.palette = RequireInt(node, "palette", 0, 3, context);
        entity.speed = RequireInt(node, "speed", 0, 7, context);
        entity.behaviour = static_cast<uint16_t>(RequireInt(node, "behaviour", 0, 0x3FF, context));
        entity.dialogue = RequireInt(node, "dialogue", 0, 0x3F, context);
        entity.copy_source = RequireInt(node, "copy_source", 0, 0x0F, context);
        if (node["chest_contents"])
        {
            entity.chest_contents = static_cast<uint8_t>(RequireInt(node, "chest_contents", 0, 0xFF, context));
        }

        const YAML::Node flags = RequireMap(node, "flags", context);
        const std::string flags_where = context + ".flags";
        CheckKeys(flags, {"hostile", "no_rotate", "no_pickup", "has_dialogue", "no_friction", "invisible", "not_solid",
            "no_gravity", "reserved", "tile_copy"}, flags_where);
        entity.hostile = RequireBool(flags, "hostile", flags_where);
        entity.no_rotate = RequireBool(flags, "no_rotate", flags_where);
        entity.no_pickup = RequireBool(flags, "no_pickup", flags_where);
        entity.has_dialogue = RequireBool(flags, "has_dialogue", flags_where);
        entity.no_friction = RequireBool(flags, "no_friction", flags_where);
        entity.invisible = RequireBool(flags, "invisible", flags_where);
        entity.not_solid = RequireBool(flags, "not_solid", flags_where);
        entity.no_gravity = RequireBool(flags, "no_gravity", flags_where);
        entity.reserved = RequireBool(flags, "reserved", flags_where);
        entity.tile_copy = RequireBool(flags, "tile_copy", flags_where);
    }
    return entities;
}

RoomEntityFlags AssetSource::ReadRoomEntityFlags(const YAML::Node& room, const std::string& where) const
{
    // RoomToYaml's flags: entity_visibility, each {flag: 341, entity: 0, hide_on_flag_set: false};
    // one_time_events, each {on_flag, on_flag_set, off_flag, off_flag_set, entity};
    // multiple_entity_hides {flag, min_entity}, locked_doors {flag, door_entity}, sacred_trees
    // {flag}, permanent_switches {flag, switch_entity}. Checked as RoomToYaml::ImportFromYaml checks
    // them. flags also holds the room's other flag tables, which RoomToYaml always writes (some
    // read by ReadRoomWarps, the rest not yet): no other key is allowed. Each of these six is
    // required, but for a source whose sprites can't be read (as entities, in ReadRoomEntities).
    RoomEntityFlags out;
    const YAML::Node flags = RequireMap(room, "flags", where);
    CheckKeys(flags, {"entity_visibility", "one_time_events", "multiple_entity_hides", "locked_doors", "sacred_trees",
        "permanent_switches", "room_transitions", "tileswaps", "locked_door_tileswaps", "tree_warps"}, where + ": flags");
    const bool may_be_missing = !sprites_error.empty();
    const auto read = [&](const char* key, std::initializer_list<std::string_view> keys, const auto& read_entry)
    {
        const YAML::Node list = RequireList(flags, key, where + ": flags", may_be_missing);
        for (std::size_t i = 0; i < list.size(); ++i)
        {
            const YAML::Node entry = list[i];
            const std::string context = where + ": flags." + key + "[" + std::to_string(i) + "]";
            if (!entry.IsMap())
            {
                throw std::runtime_error(context + " is not a map");
            }
            CheckKeys(entry, keys, context);
            read_entry(entry, context);
        }
    };
    // A flag is a byte * 8 + a bit: in these two tables, bit 7 of the byte is the condition's sense
    constexpr int MAX_SENSED_FLAG = 0x3FF;
    constexpr int MAX_FLAG = 0x7FF;
    constexpr int MAX_ENTITY = 0x1F;
    read("entity_visibility", {"flag", "entity", "hide_on_flag_set"}, [&](const YAML::Node& entry, const std::string& context)
    {
        auto& visibility = out.visibility.emplace_back();
        visibility.flag = static_cast<uint16_t>(RequireInt(entry, "flag", 0, MAX_SENSED_FLAG, context));
        visibility.entity = RequireInt(entry, "entity", 0, MAX_ENTITY, context);
        visibility.hide_on_flag_set = RequireBool(entry, "hide_on_flag_set", context);
    });
    read("one_time_events", {"on_flag", "on_flag_set", "off_flag", "off_flag_set", "entity"},
        [&](const YAML::Node& entry, const std::string& context)
    {
        auto& event = out.one_time_events.emplace_back();
        event.on_flag = static_cast<uint16_t>(RequireInt(entry, "on_flag", 0, MAX_SENSED_FLAG, context));
        event.on_flag_set = RequireBool(entry, "on_flag_set", context);
        event.off_flag = static_cast<uint16_t>(RequireInt(entry, "off_flag", 0, MAX_SENSED_FLAG, context));
        event.off_flag_set = RequireBool(entry, "off_flag_set", context);
        event.entity = RequireInt(entry, "entity", 0, MAX_ENTITY, context);
    });
    for (const auto& [key, entity_key, table] : {
        std::tuple{"multiple_entity_hides", "min_entity", &out.multiple_entity_hides},
        std::tuple{"locked_doors", "door_entity", &out.locked_doors},
        std::tuple{"permanent_switches", "switch_entity", &out.permanent_switches} })
    {
        read(key, {"flag", entity_key}, [&](const YAML::Node& entry, const std::string& context)
        {
            auto& added = table->emplace_back();
            added.flag = static_cast<uint16_t>(RequireInt(entry, "flag", 0, MAX_FLAG, context));
            added.entity = RequireInt(entry, entity_key, 0, MAX_ENTITY, context);
        });
    }
    read("sacred_trees", {"flag"}, [&](const YAML::Node& entry, const std::string& context)
    {
        out.sacred_trees.push_back(static_cast<uint16_t>(RequireInt(entry, "flag", 0, MAX_FLAG, context)));
    });
    return out;
}
