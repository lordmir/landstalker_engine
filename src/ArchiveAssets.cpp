#include "ArchiveAssets.h"
#include "AssetFiles.h"
#include "PngReader.h"

#include <landstalker/2d_maps/Tilemap2DRLE.h>
#include <landstalker/blockset/BlocksetCmp.h>
#include <landstalker/palettes/Palette.h>
#include <landstalker/text/Charset.h>

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <utility>
#include <cstdlib>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>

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
}

ArchiveAssets::ArchiveAssets(const std::filesystem::path& zip_path)
    : ArchiveAssets(std::make_unique<ZipFiles>(zip_path))
{
}

ArchiveAssets::ArchiveAssets(std::unique_ptr<AssetFiles> archive_files)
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

    const std::string language = GetString(manifest, "language");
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
    // Rooms and sprites came later than the rest of the archive's contents: one without them just
    // has none. One whose list can't be read loads without them, too: the text and HUD still work.
    try
    {
        // Rooms are looked up by a 16-bit index
        room_names = ReadNames("rooms/rooms.yaml", "room", std::numeric_limits<uint16_t>::max() + std::size_t{1}).value_or(
            std::vector<std::string>{});
    }
    catch (const std::exception& e)
    {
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
}

ArchiveAssets::~ArchiveAssets() = default;

std::vector<GameText> ArchiveAssets::ReadStrings(const std::string& path) const
{
    // One string per line, in liblandstalker's text form for the archive's charset
    std::vector<GameText> out;
    for (const auto& line : SplitLines(files->ReadText(path)))
    {
        out.push_back(encoding->Decode(Utf8ToUtf32(line)));
    }
    return out;
}

std::vector<uint8_t> ArchiveAssets::ReadTalkSfx() const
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

std::string ArchiveAssets::GetDescription() const
{
    return description;
}

bool ArchiveAssets::IsEnglish() const
{
    return english;
}

TileImages ArchiveAssets::GetTileImages(const std::string& name) const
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

std::vector<uint16_t> ArchiveAssets::GetPalette(const std::string& name) const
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

TilemapData ArchiveAssets::GetTextboxTilemap(const std::string& name) const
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

std::optional<std::vector<std::string>> ArchiveAssets::ReadNames(const std::string& path, const char* kind, std::size_t max_count) const
{
    // { rooms: [Room000, Room001, ...] }, the names in index order (kind "room" -> key "rooms")
    const auto bytes = files->Read(path);
    if (!bytes)
    {
        return std::nullopt;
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

std::vector<RoomBlock> ArchiveAssets::ReadBlockset(const std::string& name) const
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

void ArchiveAssets::ReadPaletteSlots(const std::string& name, int first_slot, int last_slot, const char* kind,
    std::array<uint16_t, 16>& palette) const
{
    // A palette file's colours go to the slots it lists, which must be first_slot to last_slot (in
    // any order), or to those slots in order if it lists none
    const std::string path = "graphics/palettes/" + name + ".yaml";
    const YAML::Node yaml = ParseYaml(*files, path);
    const YAML::Node colours = yaml.IsMap() ? yaml["colours"] : YAML::Node();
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

std::array<uint16_t, 16> ArchiveAssets::ReadRoomPalette(const std::string& name) const
{
    // The room's own colours, in slots 2-14. The rest are the same in every room, as SetRoomPal
    // (mapload.asm) sets them: 0 transparent, 1 0x0CCC and 15 black.
    std::array<uint16_t, 16> palette{};
    palette[1] = 0x0CCC;
    ReadPaletteSlots(name, 2, 14, "a room palette", palette);
    return palette;
}

RoomMap ArchiveAssets::ReadRoomMap(const std::string& name) const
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

std::size_t ArchiveAssets::GetRoomCount() const
{
    return room_names.size();
}

SoundBank ArchiveAssets::GetSoundBank() const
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

RoomGraphics ArchiveAssets::GetRoom(uint16_t index) const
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
    // The map's block indices count through the primary blockset, then the secondary
    out.blocks = ReadBlockset(out.info.primary_blockset);
    const auto secondary = ReadBlockset(out.info.secondary_blockset);
    out.blocks.insert(out.blocks.end(), secondary.begin(), secondary.end());
    out.palette = ReadRoomPalette(out.info.palette);
    out.map = ReadRoomMap(out.info.map);
    CheckRoomReferences(out, path + " in " + files->GetName());
    out.warps = ReadRoomWarps(room, index, out.map, path + " in " + files->GetName());
    out.doors = ReadRoomDoors(room, path + " in " + files->GetName());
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
            const YAML::Node original_map = original_room["map"];
            if (!original_map || !original_map.IsScalar() || !IsAssetName(original_map.Scalar()))
            {
                throw std::runtime_error(original_path + " in " + files->GetName() + " has no map");
            }
            const auto original_warps = ReadRoomWarps(original_room, original, ReadRoomMap(original_map.Scalar()), original_path + " in " + files->GetName());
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

uint16_t ArchiveAssets::ReadOriginalRoom(const YAML::Node& room, uint16_t index, const std::string& where) const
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

std::optional<uint16_t> ArchiveAssets::ReadRoomDestination(const YAML::Node& room, const char* key, const std::string& where) const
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

std::vector<RoomWarp> ArchiveAssets::ReadRoomWarps(const YAML::Node& room, uint16_t index, const RoomMap& map, const std::string& where) const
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
        if (direction)
        {
            const std::string value = direction.IsScalar() ? direction.Scalar() : std::string{};
            if (value != "forward" && value != "reverse")
            {
                throw std::runtime_error(context + ".direction \"" + value + "\" is not forward or reverse");
            }
            warp.first = value == "forward";
        }
        // Which end of the game's table entry this room is matters only for stairs. An archive
        // made before the direction key doesn't say (RoomToYaml wrote this room's doorway as the
        // source whichever end it was), but it shows in the map: in the second room, the player
        // arrives from the first on the cells just before the stairway (along the axis the arrival
        // moves), so those are floor a level or so from the stairs; in the first room, the stairs
        // climb from a wall or a drop. Room 358 (one wall, one floor cell beside its stairway) and
        // room 369 (one wall, one floor cell five levels below) need both tests. This gives every
        // release's table, as LoadAllWarps builds it, for all 241 stairways.
        else if (warp.type == RoomWarp::Type::STAIRS_SOUTH_EAST || warp.type == RoomWarp::Type::STAIRS_SOUTH_WEST)
        {
            const bool along_y = warp.type == RoomWarp::Type::STAIRS_SOUTH_EAST;
            // The game takes a doorway that's over one cell both ways as one cell
            const int across = warp.width > 1 && warp.height > 1 ? 1 : along_y ? warp.width : warp.height;
            constexpr uint16_t IMPASSABLE = 0x4000;
            constexpr int REACH = 1; // Levels between a stairs cell and the floor that leads onto it
            warp.first = true;
            for (int i = 0; i < across; ++i)
            {
                const int x = along_y ? warp.x + i : warp.x;
                const int y = along_y ? warp.y : warp.y + i;
                const uint16_t stairs = map.GetHeightmapCell(x, y);
                const uint16_t before = map.GetHeightmapCell(x - (along_y ? 0 : 1), y - (along_y ? 1 : 0));
                if ((before & IMPASSABLE) == 0 && std::abs(RoomMap::GetCellHeight(before) - RoomMap::GetCellHeight(stairs)) <= REACH)
                {
                    warp.first = false;
                }
            }
        }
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

std::vector<RoomDoor> ArchiveAssets::ReadRoomDoors(const YAML::Node& room, const std::string& where) const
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

std::optional<SpriteSheet> ArchiveAssets::GetSprite(uint8_t id) const
{
    if (!sprites_error.empty())
    {
        throw std::runtime_error(sprites_error);
    }
    if (!sprite_names)
    {
        return std::nullopt;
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

std::optional<std::array<uint16_t, 16>> ArchiveAssets::GetPlayerPalette() const
{
    // Player palettes came later than the rest of the archive's contents: one without them has no
    // player palette
    if (!files->Read("graphics/palettes/DefaultPlayerPal.yaml"))
    {
        return std::nullopt;
    }
    // Palette line 2 as LoadPlayerPalette (screeninit.asm) loads it, then as UpdateEquipPal
    // (equipmentpaletteswap.asm) sets the armour's and sword's colours with nothing equipped
    std::array<uint16_t, 16> palette{};
    ReadPaletteSlots("DefaultPlayerPal", 0, 15, "the player's palette", palette);
    ReadPaletteSlots("ArmourPalSwaps_0", 11, 12, "an armour palette", palette);
    ReadPaletteSlots("SwordPalSwaps_0", 13, 14, "a sword palette", palette);
    palette[0] = 0; // Transparent
    return palette;
}
