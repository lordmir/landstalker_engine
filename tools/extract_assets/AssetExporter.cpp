#include "AssetExporter.h"
#include "IndexedPng.h"
#include "RomValidation.h"

#include <landstalker/2d_maps/Tilemap2DRLE.h>
#include <landstalker/3d_maps/RoomToYaml.h>
#include <landstalker/3d_maps/Tilemap3D.h>
#include <landstalker/audio/AudioTablesYaml.h>
#include <landstalker/blockset/BlocksetCmp.h>
#include <landstalker/audio/InstrumentParamsYaml.h>
#include <landstalker/audio/SoundEventYaml.h>
#include <landstalker/audio/YmInstrumentYaml.h>
#include <landstalker/main/AudioData.h>
#include <landstalker/main/GameData.h>
#include <landstalker/main/GraphicsData.h>
#include <landstalker/main/MusicData.h>
#include <landstalker/main/Rom.h>
#include <landstalker/main/RomLabels.h>
#include <landstalker/main/RomOffsets.h>
#include <landstalker/main/RoomData.h>
#include <landstalker/main/SpriteData.h>
#include <landstalker/main/StringData.h>
#include <landstalker/misc/Labels.h>
#include <landstalker/misc/Utils.h>
#include <landstalker/rooms/Room.h>
#include <landstalker/text/Charset.h>

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>

using namespace Landstalker;

namespace
{
    std::vector<uint8_t> ToBytes(const std::string& text)
    {
        return std::vector<uint8_t>(text.begin(), text.end());
    }

    std::string WithNewline(std::string text)
    {
        if (!text.empty() && text.back() != '\n')
        {
            text += '\n';
        }
        return text;
    }

    std::string EmitterText(const YAML::Emitter& out)
    {
        if (!out.good())
        {
            throw std::runtime_error(std::string("Unable to build YAML: ") + out.GetLastError());
        }
        return WithNewline(out.c_str());
    }

    std::string HexColour(const Palette::Colour& c)
    {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", c.GetR(), c.GetG(), c.GetB());
        return buf;
    }

    // The charset language the string tables use, as in the disassembly's metadata/charset_<lang>.yaml
    // A build option from the ";; BUILDOPTS = ..." comment at the top of a disassembly entry point
    // (e.g. landstalker_us.asm), which records the options its ROM is assembled with, e.g.
    // "REGION=0;NTSC=1;EXPANDED=0;REGION_CHECK=1;..."
    std::optional<int> ReadBuildOption(const std::filesystem::path& asm_path, const std::string& option)
    {
        std::ifstream file(asm_path);
        std::string line;
        for (int i = 0; i < 50 && std::getline(file, line); ++i)
        {
            if (line.rfind(";; BUILDOPTS", 0) != 0)
            {
                continue;
            }
            for (std::size_t pos = line.find(option + '='); pos != std::string::npos; pos = line.find(option + '=', pos + 1))
            {
                // A whole option name, not the end of a longer one (REGION in REGION_CHECK is fine: '=' follows)
                const char before = pos == 0 ? ' ' : line[pos - 1];
                if (before != ' ' && before != ';')
                {
                    continue;
                }
                try
                {
                    return std::stoi(line.substr(pos + option.size() + 1));
                }
                catch (const std::exception&)
                {
                    return std::nullopt;
                }
            }
            return std::nullopt;
        }
        return std::nullopt;
    }

    // The disassembly's REGION build option (code/include/macros.inc; 5 is the US beta)
    std::optional<RomOffsets::Region> RegionFromBuildOption(int value)
    {
        switch (value)
        {
        case 0: return RomOffsets::Region::US;
        case 1: return RomOffsets::Region::JP;
        case 2: return RomOffsets::Region::UK;
        case 3: return RomOffsets::Region::FR;
        case 4: return RomOffsets::Region::DE;
        case 5: return RomOffsets::Region::US_BETA;
        default: return std::nullopt;
        }
    }

    std::string LanguageOf(RomOffsets::Region region)
    {
        switch (region)
        {
        case RomOffsets::Region::JP: return "jp";
        case RomOffsets::Region::FR: return "fr";
        case RomOffsets::Region::DE: return "de";
        default:                     return "en";
        }
    }

    std::shared_ptr<TilesetEntry> FindTileset(const GameData& gd, const std::string& name)
    {
        // Fonts used by the text system are owned by StringData, everything else by GraphicsData
        for (const auto& tilesets : { gd.GetStringData()->GetAllTilesets(), gd.GetGraphicsData()->GetAllTilesets() })
        {
            const auto it = tilesets.find(name);
            if (it != tilesets.end())
            {
                return it->second;
            }
        }
        throw std::runtime_error("Tileset " + name + " not found");
    }

    std::shared_ptr<Palette> FindPalette(const GameData& gd, const std::string& name)
    {
        const auto palettes = gd.GetGraphicsData()->GetAllPalettes();
        const auto it = palettes.find(name);
        if (it == palettes.end())
        {
            throw std::runtime_error("Palette " + name + " not found");
        }
        return it->second->GetData();
    }

    // The graphics in the archive so far: the ones the engine uses (see docs/assets_format.md,
    // "First version"). The preview palette is only written into the PNG, for viewing it.
    struct BitmapAsset
    {
        const char* name;
        const char* folder;
        const char* preview_palette; // nullptr: black and white
    };
    const BitmapAsset BITMAPS[] = {
        { "MainFont", "fonts", nullptr },
        { "MenuFont", "fonts", nullptr },
        { "StatusBarGfx", "tilesets", "StatusBarPal" },
        { "DownArrowGfx", "tilesets", "StatusBarPal" },
    };
    const char* const PALETTES[] = { "StatusBarPal" };

    constexpr std::size_t TILES_PER_ROW = 16;

    // Writes a tileset as <base>.png, its tiles in a grid, and <base>.yaml, the grid's layout.
    // The preview palette (nullptr: black and white) is only written into the PNG, for viewing it.
    void ExportBitmap(const AssetExporter::FileSink& sink, const std::string& base, Tileset& tileset,
        const Palette* preview_palette, const std::string& preview_name)
    {
        const std::size_t tile_w = tileset.GetTileWidth();
        const std::size_t tile_h = tileset.GetTileHeight();
        const std::size_t count = tileset.GetTileCount();
        const int bpp = static_cast<int>(tileset.GetTileBitDepth());
        const std::size_t columns = std::min(count, TILES_PER_ROW);
        const std::size_t rows = (count + columns - 1) / columns;

        // Tiles in a grid, left to right then top to bottom; pixels are the tiles' own values
        const std::size_t width = columns * tile_w;
        std::vector<uint8_t> pixels(width * rows * tile_h, 0);
        for (std::size_t t = 0; t < count; ++t)
        {
            const auto& tile = tileset.GetTilePixels(static_cast<int>(t));
            const std::size_t x0 = (t % columns) * tile_w;
            const std::size_t y0 = (t / columns) * tile_h;
            for (std::size_t y = 0; y < tile_h; ++y)
            {
                std::copy_n(tile.begin() + y * tile_w, tile_w, pixels.begin() + (y0 + y) * width + x0);
            }
        }

        // A tileset may map its pixel values onto other palette slots
        std::vector<uint8_t> colour_indices = tileset.GetColourIndicies();
        const bool remapped = !colour_indices.empty() && colour_indices != tileset.GetDefaultColourIndicies();
        if (colour_indices.empty())
        {
            colour_indices = tileset.GetDefaultColourIndicies();
        }
        std::vector<uint32_t> preview;
        if (preview_palette)
        {
            for (const uint8_t slot : colour_indices)
            {
                preview.push_back(preview_palette->GetColour(slot).GetRGB(false));
            }
        }
        else
        {
            for (std::size_t i = 0; i < colour_indices.size(); ++i)
            {
                const uint32_t level = static_cast<uint32_t>(255 * i / (colour_indices.size() - 1));
                preview.push_back(level << 16 | level << 8 | level);
            }
        }
        const int png_depth = (bpp == 1 || bpp == 2 || bpp == 4) ? bpp : 8;
        sink(base + ".png", EncodeIndexedPng(width, rows * tile_h, pixels, preview, png_depth));

        YAML::Emitter out;
        out << YAML::BeginMap;
        out << YAML::Key << "tile_width" << YAML::Value << tile_w;
        out << YAML::Key << "tile_height" << YAML::Value << tile_h;
        out << YAML::Key << "bpp" << YAML::Value << bpp;
        out << YAML::Key << "tiles" << YAML::Value << count;
        out << YAML::Key << "tiles_per_row" << YAML::Value << columns;
        if (tileset.GetTileBlockType() != Tileset::BlockType::NORMAL)
        {
            // How the Mega Drive stores each tile: as a block of 8x8 tiles, column by column
            out << YAML::Key << "block_layout" << YAML::Value << Tileset::BLOCKTYPE_STRINGS.at(tileset.GetTileBlockType());
        }
        if (remapped)
        {
            out << YAML::Key << "colour_indices" << YAML::Value << YAML::Flow << YAML::BeginSeq;
            for (const uint8_t slot : colour_indices)
            {
                out << static_cast<int>(slot);
            }
            out << YAML::EndSeq;
        }
        if (preview_palette)
        {
            out << YAML::Key << "preview_palette" << YAML::Value << preview_name;
        }
        out << YAML::EndMap;
        sink(base + ".yaml", ToBytes(EmitterText(out)));
    }

    // Writes graphics/palettes/<name>.yaml: the palette's own colours, and the slots of the
    // 16-colour line they fill
    void ExportPalette(const AssetExporter::FileSink& sink, const std::string& name, const Palette& pal)
    {
        std::vector<int> slots;
        for (int i = 0; i < 16; ++i)
        {
            if (pal.ColourEditable(static_cast<uint8_t>(i)))
            {
                slots.push_back(i);
            }
        }
        if (static_cast<int>(slots.size()) != pal.GetSize())
        {
            throw std::runtime_error("Unexpected layout for palette " + name);
        }
        YAML::Emitter out;
        out << YAML::BeginMap;
        out << YAML::Key << "slots" << YAML::Value << YAML::Flow << slots;
        out << YAML::Key << "colours" << YAML::Value << YAML::Flow << YAML::BeginSeq;
        for (const int slot : slots)
        {
            out << YAML::DoubleQuoted << HexColour(pal.GetColour(static_cast<uint8_t>(slot)));
        }
        out << YAML::EndSeq;
        out << YAML::EndMap;
        sink("graphics/palettes/" + name + ".yaml", ToBytes(EmitterText(out)));
    }

    // A room data name used as a file or folder name. liblandstalker's own names (e.g. Room240,
    // Map327, BT05_10) are safe, but from the disassembly a label can replace a room's name, and
    // nothing checks those. Letters, digits and '_' are safe on every file system.
    std::string FileName(const char* kind, const std::string& name)
    {
        const bool safe_chars = !name.empty() && name.size() <= 64 && std::all_of(name.begin(), name.end(), [](char c)
        {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        });
        // Windows reserves its device names, whatever the case
        std::string upper = name;
        std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        const bool device = upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL" ||
            (upper.size() == 4 && (upper.rfind("COM", 0) == 0 || upper.rfind("LPT", 0) == 0) && std::isdigit(static_cast<unsigned char>(upper[3])));
        if (!safe_chars || device)
        {
            throw std::runtime_error(std::string(kind) + " name \"" + name + "\" can't be used as a file name "
                "(use letters, digits and '_')");
        }
        return name;
    }

    // Palettes liblandstalker names <base>:0, <base>:1, ..., in that order. They come in a
    // std::map, whose name order would put <base>:10 before <base>:2.
    std::vector<std::shared_ptr<PaletteEntry>> NumberedPalettes(
        const std::map<std::string, std::shared_ptr<PaletteEntry>>& palettes, const std::string& base)
    {
        std::vector<std::shared_ptr<PaletteEntry>> numbered;
        for (;;)
        {
            const auto it = palettes.find(base + ":" + std::to_string(numbered.size()));
            if (it == palettes.end())
            {
                break;
            }
            numbered.push_back(it->second);
        }
        if (numbered.empty() || numbered.size() != palettes.size())
        {
            throw std::runtime_error("The " + base + " palettes aren't numbered " + base + ":0 onwards");
        }
        return numbered;
    }

    // Palette line 2 as the game sets it for the player with nothing equipped (LoadPlayerPalette,
    // then UpdateEquipPal): DefaultPlayerPal, with the first armour's colours in slots 11-12 and
    // the first sword's in 13-14, as 0xRRGGBB
    std::vector<uint32_t> PlayerLine(const GraphicsData& gd)
    {
        const auto player = gd.GetPlayerPalette()->GetData();
        const auto armour = NumberedPalettes(gd.GetArmourPalettes(), RomLabels::Graphics::ARMOUR_PAL_SWAPS).front()->GetData();
        const auto sword = NumberedPalettes(gd.GetSwordPalettes(), RomLabels::Graphics::SWORD_PAL_SWAPS).front()->GetData();
        std::vector<uint32_t> line;
        for (uint8_t slot = 0; slot < 16; ++slot)
        {
            const Palette& from = (slot == 11 || slot == 12) ? *armour : (slot == 13 || slot == 14) ? *sword : *player;
            line.push_back(from.GetColour(slot).GetRGB(false));
        }
        return line;
    }

    // A sprite sheet's columns, as the Landstalker Editor's sprite sheet export lays them out
    // (WriteSpriteSheet's default)
    constexpr int SPRITE_SHEET_COLUMNS = 8;

    // sheet.yaml: the sprite's metadata (GetSpriteMetadataYaml) and the sheet's grid, as
    // WriteSpriteSheet writes them, so the Landstalker Editor can import the sheet
    // (ReadSpriteSheetInfo)
    std::string SpriteSheetYaml(const SpriteData& spd, uint8_t id, const SpriteData::SpriteSheet& sheet)
    {
        const std::string name = spd.GetSpriteName(id);
        // GetSpriteMetadataYaml lists the animations in name order (it holds them in a std::map).
        // That is the game's order only while their names sort that way, as the ROM's zero-padded
        // SpriteGfx000Anim00, Anim01... do, but a disassembly label can rename one. The engine finds
        // an animation by its position, so put them back in the game's order.
        YAML::Node root = YAML::Load(spd.GetSpriteMetadataYaml(id));
        if (!root.IsMap() || root.size() != 1 || !root.begin()->second.IsMap())
        {
            throw std::runtime_error("Unexpected metadata for sprite " + name);
        }
        YAML::Node body = root.begin()->second;
        const YAML::Node by_name = body["animations"];
        const auto animations = spd.GetSpriteAnimations(id);
        if (!by_name.IsMap() || by_name.size() != animations.size())
        {
            throw std::runtime_error("Unexpected animations in sprite " + name + "'s metadata");
        }
        YAML::Node in_order(YAML::NodeType::Map);
        for (const std::string& animation : animations)
        {
            const YAML::Node frames = by_name[animation];
            if (!frames)
            {
                throw std::runtime_error("Animation " + animation + " is missing from sprite " + name + "'s metadata");
            }
            in_order[animation] = frames;
        }
        body["animations"] = in_order;
        YAML::Emitter out;
        out << root;
        std::string text = EmitterText(out);

        // The grid, so an animation's frame index can be found in the sheet: frame k is in cell
        // (k % columns, k / columns)
        text += "spritesheet:\n";
        text += "  image: sheet.png\n";
        text += "  columns: " + std::to_string(sheet.columns) + "\n";
        text += "  rows: " + std::to_string(sheet.rows) + "\n";
        text += "  cell_width: " + std::to_string(sheet.cell_width) + "\n";
        text += "  cell_height: " + std::to_string(sheet.cell_height) + "\n";
        text += "  origin: [" + std::to_string(sheet.origin.x) + ", " + std::to_string(sheet.origin.y) + "]\n";
        return text;
    }
}

AssetExporter::AssetExporter(const std::filesystem::path& input_path)
{
    // liblandstalker's built-in labels, which start out empty, give the room YAML its display_name
    // and the names in its comments (e.g. "Verla Mine/B1F/240 Revolving Spiked Ball Room")
    Landstalker::Labels::InitDefaults();
    // liblandstalker finds a disassembly's other files relative to the .asm file's folder, and
    // fails ("Read failed") when given a bare file name, whose folder is empty
    const std::filesystem::path input = std::filesystem::absolute(input_path);
    std::string ext = input.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext == ".asm")
    {
        if (!std::filesystem::exists(input))
        {
            throw std::runtime_error("Unable to open " + input.string());
        }
        game_data = std::make_shared<GameData>(input);
    }
    else
    {
        try
        {
            ValidateLandstalkerRom(input);
        }
        catch (const RomValidationError& e)
        {
            if (e.reason == RomValidationError::Reason::EXPANDED)
            {
                // Expanded builds only come from the disassembly, which can be read instead
                throw std::runtime_error(input.string() + ": this ROM is larger than a standard Landstalker ROM, so it "
                    "looks like an expanded build of the disassembly, which can't be read. Use the disassembly's "
                    ".asm file instead (e.g. landstalker_us_expanded.asm), which gives the same assets.");
            }
            throw std::runtime_error(input.string() + ": " + e.what());
        }
        Rom rom(input.string());
        const auto date = rom.read_array<char>(RomOffsets::BUILD_DATE_BEGIN, RomOffsets::BUILD_DATE_LENGTH);
        build_date = std::string(date.begin(), date.end());
        game_data = std::make_shared<GameData>(rom);
        from_rom = true;
    }
    if (!game_data->GetStringData() || !game_data->GetGraphicsData() || !game_data->GetMusicData() || !game_data->GetAudioData())
    {
        throw std::runtime_error("Unable to load the game data from " + input.string());
    }
    // The region decides the language and whether there's a region-lockout screen (whose strings
    // are the system strings): the Japanese release and the US beta have none. For a ROM,
    // liblandstalker knows the region from its build date. For the disassembly it guesses it from
    // the character set, which can't tell the beta from the US release, and it finds the lockout
    // strings in the source shared by every region, so trust the entry point's build options.
    region = game_data->GetStringData()->GetRegion();
    if (!from_rom)
    {
        if (const auto value = ReadBuildOption(input, "REGION"))
        {
            region = RegionFromBuildOption(*value).value_or(region);
        }
    }
    has_region_check = region != RomOffsets::Region::JP && region != RomOffsets::Region::US_BETA;
    if (!from_rom)
    {
        if (const auto value = ReadBuildOption(input, "REGION_CHECK"))
        {
            has_region_check = *value != 0;
        }
    }

    const auto region_name = RomOffsets::GetRegionName(region).value_or("Unknown");
    description = from_rom
        ? region_name + " Release ROM (Build Date: " + *build_date + ")"
        : region_name + " disassembly (" + input.filename().string() + ")";
}

AssetExporter::~AssetExporter() = default;

void AssetExporter::Export(const FileSink& output) const
{
    // An archive unpacked on Windows or macOS can't hold two paths that differ only in case, and
    // the room data's names come from the input
    std::map<std::string, std::string> paths; // Lower case path -> path
    const FileSink sink = [&](const std::string& path, const std::vector<uint8_t>& data)
    {
        std::string key = path;
        std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const auto [it, added] = paths.emplace(key, path);
        if (!added)
        {
            throw std::runtime_error(it->second == path
                ? "Two files of the archive have the same path, " + path
                : "The archive can't hold both " + it->second + " and " + path + ", whose paths differ only in case");
        }
        output(path, data);
    };

    ExportManifest(sink);
    ExportStrings(sink);
    ExportGraphics(sink);
    ExportRoomGraphics(sink);
    ExportSprites(sink);
    ExportPlayerPalettes(sink);
    ExportRooms(sink);
    ExportSound(sink);
}

void AssetExporter::ExportManifest(const FileSink& sink) const
{
    YAML::Emitter out;
    out << YAML::BeginMap;
    out << YAML::Key << "format" << YAML::Value << "landstalker-assets";
    out << YAML::Key << "version" << YAML::Value << FORMAT_VERSION;
    out << YAML::Key << "language" << YAML::Value << LanguageOf(region);
    out << YAML::Key << "source" << YAML::Value << YAML::BeginMap;
    out << YAML::Key << "type" << YAML::Value << (from_rom ? "rom" : "disassembly");
    out << YAML::Key << "region" << YAML::Value << RomOffsets::GetRegionName(region).value_or("Unknown");
    if (build_date)
    {
        out << YAML::Key << "build_date" << YAML::Value << YAML::DoubleQuoted << *build_date;
    }
    out << YAML::EndMap;
    out << YAML::Key << "generator" << YAML::Value << "extract_assets";
    out << YAML::EndMap;
    sink("manifest.yaml", ToBytes(EmitterText(out)));
}

void AssetExporter::ExportStrings(const FileSink& sink) const
{
    const auto sd = game_data->GetStringData();

    // The Landstalker Editor's string export format: one string per line, in table order
    const std::pair<StringData::Type, const char*> TABLES[] = {
        { StringData::Type::MAIN, "main" },
        { StringData::Type::NAMES, "character_names" },
        { StringData::Type::SPECIAL_NAMES, "special_character_names" },
        { StringData::Type::DEFAULT_NAME, "default_name" },
        { StringData::Type::ITEM_NAMES, "item_names" },
        { StringData::Type::MENU, "menu" },
        { StringData::Type::SYSTEM, "system" },
    };
    // The system strings are the region-lockout screen's: none in a game without it (see the constructor)
    for (const auto& [type, name] : TABLES)
    {
        std::string text;
        const std::size_t count = (type == StringData::Type::SYSTEM && !has_region_check) ? 0 : sd->GetStringCount(type);
        for (std::size_t i = 0; i < count; ++i)
        {
            const std::string line = wstr_to_utf8(sd->GetString(type, i));
            // A blank line or a line break would shift every later string's id
            if (line.empty() || line.find_first_of("\r\n") != std::string::npos)
            {
                throw std::runtime_error(std::string("String ") + std::to_string(i) + " of " + name +
                    " is empty or contains a line break, which the string file format can't hold.");
            }
            text += line + '\n';
        }
        sink(std::string("strings/") + name + ".txt", ToBytes(text));
    }

    // Intro and end credits: a header row, then each string's position fields and text
    {
        std::string text;
        if (sd->GetIntroStringCount() > 0)
        {
            text = wstr_to_utf8(sd->GetIntroString(0).GetHeaderRow()) + '\n';
        }
        for (std::size_t i = 0; i < sd->GetIntroStringCount(); ++i)
        {
            text += wstr_to_utf8(sd->GetIntroString(i).Serialise()) + '\n';
        }
        sink("strings/intro.txt", ToBytes(text));
    }
    {
        std::string text;
        if (sd->GetEndCreditStringCount() > 0)
        {
            text = wstr_to_utf8(sd->GetEndCreditString(0).GetHeaderRow()) + '\n';
        }
        for (std::size_t i = 0; i < sd->GetEndCreditStringCount(); ++i)
        {
            text += wstr_to_utf8(sd->GetEndCreditString(i).Serialise()) + '\n';
        }
        sink("strings/end_credits.txt", ToBytes(text));
    }

    // liblandstalker only writes charsets to a file
    {
        const auto temp = std::filesystem::temp_directory_path() /
            ("landstalker_charset_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)) + ".yaml");
        if (!Charset::SaveCharsetsToYaml(temp, sd->GetCharsets()))
        {
            throw std::runtime_error("Unable to write the charset");
        }
        std::ifstream in(temp, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        in.close();
        std::error_code ec;
        std::filesystem::remove(temp, ec);
        sink("strings/charset.yaml", ToBytes(WithNewline(text.str())));
    }

    sink("strings/talk_sfx.yaml", ToBytes(WithNewline(sd->ExportSpecialCharTalkSfxYaml())));
}

void AssetExporter::ExportGraphics(const FileSink& sink) const
{
    for (const auto& bitmap : BITMAPS)
    {
        const auto tileset = FindTileset(*game_data, bitmap.name)->GetData();
        const auto preview = bitmap.preview_palette ? FindPalette(*game_data, bitmap.preview_palette) : nullptr;
        ExportBitmap(sink, std::string("graphics/") + bitmap.folder + "/" + bitmap.name, *tileset, preview.get(),
            bitmap.preview_palette ? bitmap.preview_palette : "");
    }

    for (const char* name : PALETTES)
    {
        ExportPalette(sink, name, *FindPalette(*game_data, name));
    }

    for (const auto& map : game_data->GetStringData()->GetTextboxMaps())
    {
        sink("graphics/tilemaps/" + map->GetName() + ".csv", ToBytes(WithNewline(map->GetData()->ToCsv())));
    }
}

void AssetExporter::ExportRoomGraphics(const FileSink& sink) const
{
    const auto rd = game_data->GetRoomData();
    const auto& rooms = rd->GetRoomlist();
    const auto& palettes = rd->GetRoomPalettes();

    // GetTilesets(), not GetAllTilesets(), which adds the intro's font
    for (const auto& entry : rd->GetTilesets())
    {
        // liblandstalker's default palette for a ROM's tilesets is always the first room palette,
        // which suits few of them: preview each with the palette of the first room that uses it
        std::shared_ptr<PaletteEntry> preview;
        for (const auto& room : rooms)
        {
            if (room->tileset == entry->GetIndex() && room->room_palette < palettes.size())
            {
                preview = palettes[room->room_palette];
                break;
            }
        }
        ExportBitmap(sink, "graphics/tilesets/" + FileName("Tileset", entry->GetName()), *entry->GetData(),
            preview ? preview->GetData().get() : nullptr, preview ? preview->GetName() : "");
    }

    // The Landstalker Editor's blockset export format: one row per block, its four tiles
    // top-left, top-right, bottom-left, bottom-right
    for (const auto& [name, entry] : rd->GetAllBlocksets())
    {
        std::string csv = Landstalker::BlocksetCmp::ToCsv(*entry->GetData());
        if (!csv.empty())
        {
            csv += '\n'; // ToCsv leaves out the last line's newline
        }
        sink("graphics/blocksets/" + FileName("Blockset", name) + ".csv", ToBytes(csv));
    }

    for (const auto& entry : palettes)
    {
        ExportPalette(sink, FileName("Room palette", entry->GetName()), *entry->GetData());
    }
}

void AssetExporter::ExportSprites(const FileSink& sink) const
{
    const auto spd = game_data->GetSpriteData();
    if (!spd)
    {
        throw std::runtime_error("Unable to load the sprite data");
    }
    // The game finds a sprite's animations by its id, in a table with no gaps, and sprites.yaml
    // lists them by id
    std::size_t count = 0;
    while (count < SpriteData::MAX_SPRITES && spd->IsSprite(static_cast<uint8_t>(count)))
    {
        ++count;
    }
    for (std::size_t id = count; id < SpriteData::MAX_SPRITES; ++id)
    {
        if (spd->IsSprite(static_cast<uint8_t>(id)))
        {
            throw std::runtime_error("There is no sprite " + std::to_string(count) + ", but there is a sprite " + std::to_string(id));
        }
    }
    if (count == 0)
    {
        throw std::runtime_error("There are no sprites");
    }

    // The player (sprite 0) is drawn with its own palette line; the others are previewed as the
    // Landstalker Editor shows them, with the palette of the first entity that uses the sprite
    const std::vector<uint32_t> player_line = PlayerLine(*game_data->GetGraphicsData());

    YAML::Emitter list;
    list << YAML::BeginMap;
    list << YAML::Key << "sprites" << YAML::Value << YAML::BeginSeq;
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto id = static_cast<uint8_t>(i);
        const std::string name = spd->GetSpriteName(id);
        // The metadata's top-level key is the sprite's name, beside the grid's "spritesheet"
        if (name == "spritesheet")
        {
            throw std::runtime_error("A sprite can't be named \"spritesheet\" in the archive");
        }
        const std::string folder = "graphics/sprites/" + FileName("Sprite", name) + "/";

        const SpriteData::SpriteSheet sheet = spd->MakeSpriteSheet(id, SPRITE_SHEET_COLUMNS);
        if (sheet.frame_count == 0)
        {
            throw std::runtime_error("Sprite " + name + " has no frames, which the archive can't hold");
        }
        std::vector<uint32_t> preview = player_line;
        if (id != 0)
        {
            const auto palette = spd->GetSpriteDisplayPalette(id);
            preview.clear();
            for (uint8_t slot = 0; slot < 16; ++slot)
            {
                preview.push_back(palette->GetColour(slot).GetRGB(false));
            }
        }
        // Throws if a pixel isn't a colour of the 16-colour line
        sink(folder + "sheet.png", EncodeIndexedPng(sheet.image.GetWidth(), sheet.image.GetHeight(),
            sheet.image.GetPixels(), preview, 4));
        sink(folder + "sheet.yaml", ToBytes(SpriteSheetYaml(*spd, id, sheet)));
        list << name;
    }
    list << YAML::EndSeq;
    list << YAML::EndMap;
    sink("graphics/sprites/sprites.yaml", ToBytes(EmitterText(list)));
}

void AssetExporter::ExportPlayerPalettes(const FileSink& sink) const
{
    // The player's palette line is built from these, so each is written as liblandstalker holds
    // it, with the slots it fills: DefaultPlayerPal all 16, an armour's 11-12, a sword's 13-14.
    // liblandstalker names the swaps e.g. ArmourPalSwaps:0, but ':' can't be used in a file name.
    const auto gd = game_data->GetGraphicsData();
    ExportPalette(sink, RomLabels::Graphics::PLAYER_PAL, *gd->GetPlayerPalette()->GetData());
    for (const auto& [palettes, base] : {
        std::pair{ gd->GetArmourPalettes(), RomLabels::Graphics::ARMOUR_PAL_SWAPS },
        std::pair{ gd->GetSwordPalettes(), RomLabels::Graphics::SWORD_PAL_SWAPS } })
    {
        const auto numbered = NumberedPalettes(palettes, base);
        for (std::size_t n = 0; n < numbered.size(); ++n)
        {
            ExportPalette(sink, base + "_" + std::to_string(n), *numbered[n]->GetData());
        }
    }
}

void AssetExporter::ExportRooms(const FileSink& sink) const
{
    const auto rd = game_data->GetRoomData();
    const auto& rooms = rd->GetRoomlist();
    const auto& maps = rd->GetMaps();

    // RoomData's lookups, which RoomToYaml uses, only assert that what a room refers to exists,
    // and a room's YAML names the files it uses, so check them all before writing any
    std::set<int> tilesets;
    for (const auto& entry : rd->GetTilesets())
    {
        tilesets.insert(entry->GetIndex());
    }
    for (std::size_t i = 0; i < rooms.size(); ++i)
    {
        const Room& room = *rooms[i];
        const char* missing = nullptr;
        if (room.index != i)
        {
            throw std::runtime_error("Room " + room.name + " is at position " + std::to_string(i) +
                " of the room list, but has index " + std::to_string(room.index));
        }
        if (tilesets.count(room.tileset) == 0)
        {
            missing = "tileset";
        }
        else if (room.room_palette >= rd->GetRoomPalettes().size())
        {
            missing = "room palette";
        }
        else if (maps.find(room.map) == maps.end())
        {
            missing = "map";
        }
        else if (!rd->GetBlockset(room.tileset, room.pri_blockset, 0) ||
            !rd->GetBlockset(room.tileset, room.pri_blockset, static_cast<uint8_t>(room.sec_blockset + 1)))
        {
            missing = "blockset";
        }
        if (missing)
        {
            throw std::runtime_error("Room " + room.name + " uses a " + missing + " that doesn't exist");
        }
    }

    // Every map, whether a room uses it or not (from a ROM, every map is used)
    for (const auto& [name, entry] : maps)
    {
        std::string foreground, background, heightmap;
        if (!entry->GetData()->ToCsv(foreground, background, heightmap))
        {
            throw std::runtime_error("Map " + name + " is empty");
        }
        const std::string folder = "rooms/maps/" + FileName("Map", name) + "/";
        sink(folder + "foreground.csv", ToBytes(foreground));
        sink(folder + "background.csv", ToBytes(background));
        sink(folder + "heightmap.csv", ToBytes(heightmap));
    }

    // Rooms are listed by index in rooms.yaml, since a disassembly label can rename one
    YAML::Emitter list;
    list << YAML::BeginMap;
    list << YAML::Key << "rooms" << YAML::Value << YAML::BeginSeq;
    for (const auto& room : rooms)
    {
        YAML::Emitter out;
        RoomToYaml::EmitYaml(out, *room, game_data);
        sink("rooms/" + FileName("Room", room->name) + ".yaml", ToBytes(EmitterText(out)));
        list << room->name;
    }
    list << YAML::EndSeq;
    list << YAML::EndMap;
    sink("rooms/rooms.yaml", ToBytes(EmitterText(list)));
}

void AssetExporter::ExportSound(const FileSink& sink) const
{
    const auto ad = game_data->GetAudioData();
    const auto md = game_data->GetMusicData();

    sink("sound/pcm/pcmbank0.bin", ad->GetPcmBank0());
    sink("sound/pcm/pcmbank1.bin", ad->GetPcmBank1());
    sink("sound/pcm/samples.yaml", ToBytes(WithNewline(PcmSampleTableToYamlText(ad->GetPcmSampleTable()))));

    // One file for both instrument codecs: their top-level keys don't overlap, and each ignores
    // the other's
    const std::string instruments = WithNewline(YmInstrumentsToYamlText(md->GetYmInstruments())) +
        WithNewline(InstrumentParamsToYamlText(md->GetInstrumentParams()));
    const YAML::Node check = YAML::Load(instruments);
    for (const char* key : { "ym_instruments", "psg_instruments", "instrument_params" })
    {
        if (!check[key])
        {
            throw std::runtime_error(std::string("instruments.yaml is missing ") + key);
        }
    }
    sink("sound/instruments.yaml", ToBytes(instruments));

    const auto& tracks = md->GetMusicTrackPool();
    for (std::size_t i = 0; i < tracks.size(); ++i)
    {
        sink("sound/music/" + md->GetMusicTrackFileName(i) + ".yaml", ToBytes(WithNewline(MusicTrackToYamlText(tracks[i]))));
    }
    const auto& effects = md->GetSfxPool();
    for (std::size_t i = 0; i < effects.size(); ++i)
    {
        sink("sound/sfx/" + md->GetSfxFileName(i) + ".yaml", ToBytes(WithNewline(SfxEntryToYamlText(effects[i]))));
    }
    sink("sound/bank_mapping.yaml", ToBytes(WithNewline(BankMappingToYamlText(*md))));
}
