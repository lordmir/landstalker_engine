#include "AssetExporter.h"
#include "IndexedPng.h"
#include "RomValidation.h"

#include <landstalker/2d_maps/Tilemap2DRLE.h>
#include <landstalker/audio/AudioTablesYaml.h>
#include <landstalker/audio/InstrumentParamsYaml.h>
#include <landstalker/audio/SoundEventYaml.h>
#include <landstalker/audio/YmInstrumentYaml.h>
#include <landstalker/main/AudioData.h>
#include <landstalker/main/GameData.h>
#include <landstalker/main/GraphicsData.h>
#include <landstalker/main/MusicData.h>
#include <landstalker/main/Rom.h>
#include <landstalker/main/RomOffsets.h>
#include <landstalker/main/StringData.h>
#include <landstalker/misc/Utils.h>
#include <landstalker/text/Charset.h>

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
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
}

AssetExporter::AssetExporter(const std::filesystem::path& input_path)
{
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

void AssetExporter::Export(const FileSink& sink) const
{
    ExportManifest(sink);
    ExportStrings(sink);
    ExportGraphics(sink);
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
        const std::size_t tile_w = tileset->GetTileWidth();
        const std::size_t tile_h = tileset->GetTileHeight();
        const std::size_t count = tileset->GetTileCount();
        const int bpp = static_cast<int>(tileset->GetTileBitDepth());
        const std::size_t columns = std::min(count, TILES_PER_ROW);
        const std::size_t rows = (count + columns - 1) / columns;

        // Tiles in a grid, left to right then top to bottom; pixels are the tiles' own values
        const std::size_t width = columns * tile_w;
        std::vector<uint8_t> pixels(width * rows * tile_h, 0);
        for (std::size_t t = 0; t < count; ++t)
        {
            const auto& tile = tileset->GetTilePixels(static_cast<int>(t));
            const std::size_t x0 = (t % columns) * tile_w;
            const std::size_t y0 = (t / columns) * tile_h;
            for (std::size_t y = 0; y < tile_h; ++y)
            {
                std::copy_n(tile.begin() + y * tile_w, tile_w, pixels.begin() + (y0 + y) * width + x0);
            }
        }

        // A tileset may map its pixel values onto other palette slots
        std::vector<uint8_t> colour_indices = tileset->GetColourIndicies();
        const bool remapped = !colour_indices.empty() && colour_indices != tileset->GetDefaultColourIndicies();
        if (colour_indices.empty())
        {
            colour_indices = tileset->GetDefaultColourIndicies();
        }
        std::vector<uint32_t> preview;
        if (bitmap.preview_palette)
        {
            const auto pal = FindPalette(*game_data, bitmap.preview_palette);
            for (const uint8_t slot : colour_indices)
            {
                preview.push_back(pal->GetColour(slot).GetRGB(false));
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
        const std::string base = std::string("graphics/") + bitmap.folder + "/" + bitmap.name;
        sink(base + ".png", EncodeIndexedPng(width, rows * tile_h, pixels, preview, png_depth));

        YAML::Emitter out;
        out << YAML::BeginMap;
        out << YAML::Key << "tile_width" << YAML::Value << tile_w;
        out << YAML::Key << "tile_height" << YAML::Value << tile_h;
        out << YAML::Key << "bpp" << YAML::Value << bpp;
        out << YAML::Key << "tiles" << YAML::Value << count;
        out << YAML::Key << "tiles_per_row" << YAML::Value << columns;
        if (tileset->GetTileBlockType() != Tileset::BlockType::NORMAL)
        {
            // How the Mega Drive stores each tile: as a block of 8x8 tiles, column by column
            out << YAML::Key << "block_layout" << YAML::Value << Tileset::BLOCKTYPE_STRINGS.at(tileset->GetTileBlockType());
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
        if (bitmap.preview_palette)
        {
            out << YAML::Key << "preview_palette" << YAML::Value << bitmap.preview_palette;
        }
        out << YAML::EndMap;
        sink(base + ".yaml", ToBytes(EmitterText(out)));
    }

    for (const char* name : PALETTES)
    {
        const auto pal = FindPalette(*game_data, name);
        // The palette's own colours, and the slots of the 16-colour line they fill
        std::vector<int> slots;
        for (int i = 0; i < 16; ++i)
        {
            if (pal->ColourEditable(static_cast<uint8_t>(i)))
            {
                slots.push_back(i);
            }
        }
        if (static_cast<int>(slots.size()) != pal->GetSize())
        {
            throw std::runtime_error(std::string("Unexpected layout for palette ") + name);
        }
        YAML::Emitter out;
        out << YAML::BeginMap;
        out << YAML::Key << "slots" << YAML::Value << YAML::Flow << slots;
        out << YAML::Key << "colours" << YAML::Value << YAML::Flow << YAML::BeginSeq;
        for (const int slot : slots)
        {
            out << YAML::DoubleQuoted << HexColour(pal->GetColour(static_cast<uint8_t>(slot)));
        }
        out << YAML::EndSeq;
        out << YAML::EndMap;
        sink(std::string("graphics/palettes/") + name + ".yaml", ToBytes(EmitterText(out)));
    }

    for (const auto& map : game_data->GetStringData()->GetTextboxMaps())
    {
        sink("graphics/tilemaps/" + map->GetName() + ".csv", ToBytes(WithNewline(map->GetData()->ToCsv())));
    }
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
