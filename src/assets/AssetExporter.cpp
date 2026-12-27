#include "AssetExporter.h"
#include "ArchiveRules.h"
#include "BehaviourScripts.h"
#include "IndexedPng.h"
#include "RomValidation.h"
#include "ScriptFiles.h"

#include <landstalker/main/ScriptData.h>
#include <landstalker/dialogue/Dialogue.h>
#include <landstalker/enemy_ai/EnemyAi.h>
#include <landstalker/2d_maps/Tilemap2DRLE.h>
#include <landstalker/3d_maps/RoomToYaml.h>
#include <landstalker/3d_maps/Tilemap3D.h>
#include <landstalker/audio/AudioTablesYaml.h>
#include <landstalker/blockset/BlocksetCmp.h>
#include <landstalker/audio/InstrumentParamsYaml.h>
#include <landstalker/audio/SoundEventYaml.h>
#include <landstalker/audio/YmInstrumentYaml.h>
#include <landstalker/behaviours/BehaviourYamlConverter.h>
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
#include <landstalker/rooms/ViewMasks.h>
#include <landstalker/text/Charset.h>

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <functional>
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
        { "MenuCursor2BPP", "tilesets", nullptr },
        { "ArrowGraphic2BPP", "tilesets", nullptr },
        { "RightArrowGfx", "tilesets", "StatusBarPal" },
        { "DownArrowGfx", "tilesets", "StatusBarPal" },
    };
    const char* const PALETTES[] = { "StatusBarPal", "InvItemPal", "InvPalette1", "InvPalette2_GreyedOut" };

    constexpr std::size_t TILES_PER_ROW = 16;

    // Writes a tileset as <base>.png, its tiles in a grid (tiles_per_row across), and <base>.yaml,
    // the grid's layout, then whatever extra adds to it. The preview palette (nullptr: black and
    // white) is only written into the PNG, for viewing it.
    void ExportBitmap(const AssetExporter::FileSink& sink, const std::string& base, Tileset& tileset,
        const Palette* preview_palette, const std::string& preview_name, std::size_t tiles_per_row = TILES_PER_ROW,
        const std::function<void(YAML::Emitter&)>& extra = nullptr)
    {
        const std::size_t tile_w = tileset.GetTileWidth();
        const std::size_t tile_h = tileset.GetTileHeight();
        const std::size_t count = tileset.GetTileCount();
        const int bpp = static_cast<int>(tileset.GetTileBitDepth());
        const std::size_t columns = std::max<std::size_t>(std::min(count, tiles_per_row), 1);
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
        if (extra)
        {
            extra(out);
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
    : AssetExporter(input_path, Options{})
{
}

AssetExporter::AssetExporter(const std::filesystem::path& input_path, Options options)
    : tolerate_damage(options.tolerate_damage)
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
        // Throws RomValidationError, with a message for the user, if it isn't a release this knows
        ValidateLandstalkerRom(input);
        Rom rom(input.string());
        const auto date = rom.read_array<char>(RomOffsets::BUILD_DATE_BEGIN, RomOffsets::BUILD_DATE_LENGTH);
        build_date = std::string(date.begin(), date.end());
        if (options.tolerate_damage)
        {
            game_data = std::make_shared<GameData>();
            game_data->OpenPartial(rom);
            load_errors = game_data->GetLoadErrors();
        }
        else
        {
            game_data = std::make_shared<GameData>(rom);
        }
        from_rom = true;
    }
    if (!game_data->GetStringData() || !game_data->GetGraphicsData())
    {
        std::string why;
        for (const auto& [part, error] : load_errors)
        {
            why += (why.empty() ? ": " : "; ") + part + ": " + error;
        }
        throw std::runtime_error("Unable to load the game data from " + input.filename().string() + why);
    }
    if (!options.tolerate_damage && (!game_data->GetMusicData() || !game_data->GetAudioData()))
    {
        throw std::runtime_error("Unable to load the game data from " + input.filename().string());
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

namespace
{
    bool StartsWith(const std::string& text, const std::string& prefix)
    {
        return text.rfind(prefix, 0) == 0;
    }

    bool EndsWith(const std::string& text, const std::string& suffix)
    {
        return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
    }

    // "<folder><name><extension>" -> name; nullopt if path isn't like that, or name has a '/'
    std::optional<std::string> NameIn(const std::string& path, const std::string& folder, const std::string& extension)
    {
        if (!StartsWith(path, folder) || !EndsWith(path, extension) || path.size() <= folder.size() + extension.size())
        {
            return std::nullopt;
        }
        std::string name = path.substr(folder.size(), path.size() - folder.size() - extension.size());
        if (name.find('/') != std::string::npos)
        {
            return std::nullopt;
        }
        return name;
    }

    // "<folder><name>/<file>" -> name
    std::optional<std::string> FolderIn(const std::string& path, const std::string& folder)
    {
        if (!StartsWith(path, folder))
        {
            return std::nullopt;
        }
        const std::size_t slash = path.find('/', folder.size());
        if (slash == std::string::npos || slash == folder.size() || path.find('/', slash + 1) != std::string::npos)
        {
            return std::nullopt;
        }
        return path.substr(folder.size(), slash - folder.size());
    }
}

std::shared_ptr<RoomData> AssetExporter::GetRoomData() const
{
    if (const auto rd = game_data->GetRoomData())
    {
        return rd;
    }
    const auto it = load_errors.find("RoomData");
    throw std::runtime_error("The rooms can't be read" + (it == load_errors.end() ? std::string{} : ": " + it->second));
}

std::shared_ptr<SpriteData> AssetExporter::GetSpriteData() const
{
    if (const auto spd = game_data->GetSpriteData())
    {
        return spd;
    }
    const auto it = load_errors.find("SpriteData");
    throw std::runtime_error("The sprites can't be read" + (it == load_errors.end() ? std::string{} : ": " + it->second));
}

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
    ExportEffectGraphics(sink);

    const auto rd = GetRoomData();
    // GetTilesets(), not GetAllTilesets(), which adds the intro's font
    for (const auto& entry : rd->GetTilesets())
    {
        ExportTileset(sink, *entry);
    }
    for (const auto& [name, entry] : rd->GetAllBlocksets())
    {
        ExportBlockset(sink, name);
    }
    for (std::size_t i = 0; i < rd->GetRoomPalettes().size(); ++i)
    {
        ExportRoomPalette(sink, i);
    }

    const std::size_t sprites = GetSpriteCount();
    for (std::size_t id = 0; id < sprites; ++id)
    {
        ExportSprite(sink, static_cast<uint8_t>(id));
    }
    ExportSpriteList(sink);
    ExportSpritePalettes(sink);
    ExportPlayerPalettes(sink);
    ExportEntities(sink);
    ExportEntitySpawnRules(sink);
    ExportPhysicsRules(sink);
    ExportInputPlayback(sink);
    ExportEquipmentRules(sink);
    ExportBehaviours(sink);
    ExportEnemyAiTypes(sink);
    ExportEnemyAiBodies(sink);
    ExportCombatRules(sink);
    ExportFridayRules(sink);
    ExportBehaviourCodeRules(sink);
    ExportPlayerActionRules(sink);

    // Every map, whether a room uses it or not (from a ROM, every map is used)
    for (const auto& [name, entry] : rd->GetMaps())
    {
        ExportMap(sink, name);
    }
    for (const auto& room : rd->GetRoomlist())
    {
        ExportRoom(sink, *room);
    }
    ExportRoomList(sink);
    ExportPaletteAnimation(sink);
    ExportKazaltWarpPalette(sink);
    ExportRoomEffects(sink);
    ExportTileSwapRules(sink);
    ExportRoomActions(sink);
    ExportItemUse(sink);
    ExportCutscenes(sink);
    ExportDialogue(sink);
    ExportViewMasks(sink);

    ExportSound(sink);
    ExportRoomMusic(sink);

    ExportGameState(sink);
    ExportFlagNames(sink);
    ExportDebugMenu(sink);

    // The archive's Lua (engine only: a ROM holds none), its manifest with no modules
    sink(ScriptFiles::MANIFEST, ToBytes(ScriptFiles::DefaultManifest()));
}

bool AssetExporter::Produce(const std::string& path, const FileSink& sink) const
{
    // Whole sections, small or made all at once
    if (path == "manifest.yaml")
    {
        ExportManifest(sink);
        return true;
    }
    if (StartsWith(path, "dialogue/") || path == Landstalker::Dialogue::ARTICLES_FILE)
    {
        ExportDialogue(sink);
        return true;
    }
    if (StartsWith(path, "strings/"))
    {
        ExportStrings(sink, tolerate_damage);
        return true;
    }
    // From the rooms' data, not the sound's
    if (path == "sound/room_music.yaml")
    {
        ExportRoomMusic(sink);
        return true;
    }
    if (StartsWith(path, "sound/"))
    {
        ExportSound(sink);
        return true;
    }
    if (path == "state/state.yaml" || path == "state/new_game.yaml")
    {
        ExportGameState(sink);
        return true;
    }
    if (path == "state/flag_names.yaml")
    {
        ExportFlagNames(sink);
        return true;
    }
    if (path == "state/debug_menu.yaml")
    {
        ExportDebugMenu(sink);
        return true;
    }
    if (path == ScriptFiles::MANIFEST)
    {
        sink(ScriptFiles::MANIFEST, ToBytes(ScriptFiles::DefaultManifest()));
        return true;
    }
    if (StartsWith(path, "graphics/fonts/") || StartsWith(path, "graphics/tilemaps/"))
    {
        ExportGraphics(sink);
        return true;
    }
    if (StartsWith(path, "graphics/effects/"))
    {
        ExportEffectGraphics(sink);
        return true;
    }
    for (const auto& bitmap : BITMAPS)
    {
        const std::string base = std::string("graphics/") + bitmap.folder + "/" + bitmap.name;
        if (path == base + ".png" || path == base + ".yaml")
        {
            ExportGraphics(sink);
            return true;
        }
    }
    if (const auto name = NameIn(path, "graphics/palettes/", ".yaml"))
    {
        for (const char* palette : PALETTES)
        {
            if (*name == palette)
            {
                ExportGraphics(sink);
                return true;
            }
        }
        if (*name == RomLabels::Rooms::PALETTE_LAVA)
        {
            ExportPaletteAnimation(sink);
            return true;
        }
        if (*name == RomLabels::Rooms::PALETTE_WARP)
        {
            ExportKazaltWarpPalette(sink);
            return true;
        }
        if (*name == RomLabels::Graphics::PLAYER_PAL || StartsWith(*name, RomLabels::Graphics::ARMOUR_PAL_SWAPS + "_") ||
            StartsWith(*name, RomLabels::Graphics::SWORD_PAL_SWAPS + "_"))
        {
            ExportPlayerPalettes(sink);
            return true;
        }
        // The room and the sprite palettes: either part may be missing from a damaged ROM, so look
        // in what was loaded, and only if the name isn't there say why the rest couldn't be
        if (const auto rd = game_data->GetRoomData())
        {
            const auto& palettes = rd->GetRoomPalettes();
            for (std::size_t i = 0; i < palettes.size(); ++i)
            {
                if (palettes[i]->GetName() == *name)
                {
                    ExportRoomPalette(sink, i);
                    return true;
                }
            }
        }
        if (const auto spd = game_data->GetSpriteData())
        {
            for (uint8_t i = 0; i < spd->GetLoPaletteCount(); ++i)
            {
                if (spd->GetLoPalette(i)->GetName() == *name)
                {
                    ExportSpritePalettes(sink);
                    return true;
                }
            }
            for (uint8_t i = 0; i < spd->GetHiPaletteCount(); ++i)
            {
                if (spd->GetHiPalette(i)->GetName() == *name)
                {
                    ExportSpritePalettes(sink);
                    return true;
                }
            }
            if (StartsWith(*name, RomLabels::Sprites::PALETTE_PROJECTILE_1 + "_"))
            {
                ExportSpritePalettes(sink);
                return true;
            }
        }
        GetRoomData();
        GetSpriteData();
        return false;
    }

    // Room graphics and rooms
    std::optional<std::string> tileset = NameIn(path, "graphics/tilesets/", ".png");
    if (!tileset)
    {
        tileset = NameIn(path, "graphics/tilesets/", ".yaml");
    }
    if (tileset)
    {
        // A tileset and its animations are made together: the tileset's YAML lists them
        const auto rd = GetRoomData();
        for (const auto& entry : rd->GetTilesets())
        {
            bool found = entry->GetName() == *tileset;
            for (const auto& animation : rd->GetAnimatedTilesets(entry->GetName()))
            {
                found = found || animation->GetName() == *tileset;
            }
            if (found)
            {
                ExportTileset(sink, *entry);
                return true;
            }
        }
        return false;
    }
    if (const auto name = NameIn(path, "graphics/blocksets/", ".csv"))
    {
        const auto blocksets = GetRoomData()->GetAllBlocksets();
        if (blocksets.find(*name) == blocksets.end())
        {
            return false;
        }
        ExportBlockset(sink, *name);
        return true;
    }
    if (const auto name = FolderIn(path, "rooms/maps/"))
    {
        const auto& maps = GetRoomData()->GetMaps();
        if (maps.find(*name) == maps.end())
        {
            return false;
        }
        ExportMap(sink, *name);
        return true;
    }
    if (path == "rooms/rooms.yaml")
    {
        ExportRoomList(sink);
        return true;
    }
    if (path == "rooms/room_effects.yaml")
    {
        ExportRoomEffects(sink);
        return true;
    }
    if (path == "rooms/tile_swaps.yaml")
    {
        ExportTileSwapRules(sink);
        return true;
    }
    if (path == "rooms/room_actions.yaml")
    {
        ExportRoomActions(sink);
        return true;
    }
    if (path.compare(0, 6, "items/") == 0)
    {
        ExportItemUse(sink);
        return true;
    }
    if (path.compare(0, 10, "cutscenes/") == 0)
    {
        ExportCutscenes(sink);
        return true;
    }
    if (path == Landstalker::ViewMasks::ARCHIVE_FILE)
    {
        ExportViewMasks(sink);
        return true;
    }
    if (const auto name = NameIn(path, "rooms/", ".yaml"))
    {
        for (const auto& room : GetRoomData()->GetRoomlist())
        {
            if (room->name == *name)
            {
                ExportRoom(sink, *room);
                return true;
            }
        }
        return false;
    }

    // Sprites and entities
    if (path == "graphics/sprites/sprites.yaml")
    {
        ExportSpriteList(sink);
        return true;
    }
    if (path == "entities/entities.yaml" || path == "entities/inventory.bin" || path == "entities/equip_inventory.bin")
    {
        ExportEntities(sink);
        return true;
    }
    if (path == "entities/spawn_rules.yaml")
    {
        ExportEntitySpawnRules(sink);
        return true;
    }
    if (path == "entities/physics.yaml")
    {
        ExportPhysicsRules(sink);
        return true;
    }
    if (path == "entities/input_playback.yaml")
    {
        ExportInputPlayback(sink);
        return true;
    }
    if (path == "entities/equipment.yaml")
    {
        ExportEquipmentRules(sink);
        return true;
    }
    if (path == "entities/enemy_ai.yaml")
    {
        ExportEnemyAiTypes(sink);
        return true;
    }
    if (path.rfind("entities/enemy_ai/", 0) == 0)
    {
        ExportEnemyAiBodies(sink);
        return true;
    }
    if (path == "entities/combat.yaml")
    {
        ExportCombatRules(sink);
        return true;
    }
    if (path == "entities/friday.yaml")
    {
        ExportFridayRules(sink);
        return true;
    }
    if (path == "entities/player_actions.yaml")
    {
        ExportPlayerActionRules(sink);
        return true;
    }
    if (path == "entities/behaviour_rules.yaml")
    {
        ExportBehaviourCodeRules(sink);
        return true;
    }
    // The scripts are made all at once: behaviours.yaml lists them, and each is small
    if (StartsWith(path, "entities/behaviours/"))
    {
        ExportBehaviours(sink);
        return true;
    }
    if (const auto name = FolderIn(path, "graphics/sprites/"))
    {
        const auto spd = GetSpriteData();
        const std::size_t count = GetSpriteCount();
        for (std::size_t id = 0; id < count; ++id)
        {
            if (spd->GetSpriteName(static_cast<uint8_t>(id)) == *name)
            {
                ExportSprite(sink, static_cast<uint8_t>(id));
                return true;
            }
        }
        return false;
    }
    return false;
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

void AssetExporter::ExportStrings(const FileSink& sink, bool allow_empty) const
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
            // A line break would shift every later string's id, and so would a blank line in the
            // Landstalker Editor, whose importer skips them. The engine reads a blank line as an
            // empty string, so one is fine in the files it reads straight from a ROM.
            if ((line.empty() && !allow_empty) || line.find_first_of("\r\n") != std::string::npos)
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

    sink("strings/charset.yaml", ToBytes(WithNewline(Charset::CharsetsToYamlText(sd->GetCharsets()))));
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

    const auto inventory = game_data->GetGraphicsData()->GetMap("InvScreenTilemap");
    if (!inventory) throw std::runtime_error("Missing inventory screen tilemap");
    sink("graphics/tilemaps/InvScreenTilemap.csv", ToBytes(WithNewline(inventory->GetData()->ToCsv())));
    for (const auto& map : game_data->GetStringData()->GetTextboxMaps())
    {
        sink("graphics/tilemaps/" + map->GetName() + ".csv", ToBytes(WithNewline(map->GetData()->ToCsv())));
    }
}

void AssetExporter::ExportTileset(const FileSink& sink, TilesetEntry& entry) const
{
    const auto rd = GetRoomData();
    const auto& rooms = rd->GetRoomlist();
    const auto& palettes = rd->GetRoomPalettes();

    // liblandstalker's default palette for a ROM's tilesets is always the first room palette,
    // which suits few of them: preview each with the palette of the first room that uses it
    std::shared_ptr<PaletteEntry> preview;
    for (const auto& room : rooms)
    {
        if (room->tileset == entry.GetIndex() && room->room_palette < palettes.size())
        {
            preview = palettes[room->room_palette];
            break;
        }
    }
    const Palette* preview_palette = preview ? preview->GetData().get() : nullptr;
    const std::string preview_name = preview ? preview->GetName() : "";
    // Its animations (water, lava...), each a bitmap of its own, one frame to a row; listed in
    // the tileset's YAML in the game's order
    std::vector<std::string> animations;
    for (const auto& animation : rd->GetAnimatedTilesets(entry.GetName()))
    {
        const auto data = animation->GetData();
        const std::string name = FileName("Animated tileset", animation->GetName());
        ExportBitmap(sink, "graphics/tilesets/" + name, *data, preview_palette, preview_name, data->GetFrameSizeTiles(),
            [&data](YAML::Emitter& out)
            {
                out << YAML::Key << "animation" << YAML::Value << YAML::BeginMap;
                out << YAML::Key << "first_tile" << YAML::Value << data->GetStartTile().GetIndex();
                out << YAML::Key << "frame_tiles" << YAML::Value << data->GetFrameSizeTiles();
                // The game runs 0 as 1 for both
                out << YAML::Key << "frame_count" << YAML::Value << std::max<int>(data->GetAnimationFrames(), 1);
                out << YAML::Key << "frame_delay" << YAML::Value << std::max<int>(data->GetAnimationSpeed(), 1);
                out << YAML::EndMap;
            });
        animations.push_back(name);
    }
    ExportBitmap(sink, "graphics/tilesets/" + FileName("Tileset", entry.GetName()), *entry.GetData(),
        preview_palette, preview_name, TILES_PER_ROW, [&animations](YAML::Emitter& out)
        {
            if (!animations.empty())
            {
                out << YAML::Key << "animations" << YAML::Value << YAML::Flow << animations;
            }
        });
}

void AssetExporter::ExportBlockset(const FileSink& sink, const std::string& name) const
{
    const auto blocksets = GetRoomData()->GetAllBlocksets();
    const auto it = blocksets.find(name);
    if (it == blocksets.end())
    {
        throw std::runtime_error("There is no blockset " + name);
    }
    // The Landstalker Editor's blockset export format: one row per block, its four tiles
    // top-left, top-right, bottom-left, bottom-right
    std::string csv = Landstalker::BlocksetCmp::ToCsv(*it->second->GetData());
    if (!csv.empty())
    {
        csv += '\n'; // ToCsv leaves out the last line's newline
    }
    sink("graphics/blocksets/" + FileName("Blockset", name) + ".csv", ToBytes(csv));
}

void AssetExporter::ExportRoomPalette(const FileSink& sink, std::size_t index) const
{
    const auto& entry = GetRoomData()->GetRoomPalettes().at(index);
    ExportPalette(sink, FileName("Room palette", entry->GetName()), *entry->GetData());
}

void AssetExporter::ExportMap(const FileSink& sink, const std::string& name) const
{
    const auto& maps = GetRoomData()->GetMaps();
    const auto it = maps.find(name);
    if (it == maps.end())
    {
        throw std::runtime_error("There is no map " + name);
    }
    std::string foreground, background, heightmap;
    if (!it->second->GetData()->ToCsv(foreground, background, heightmap))
    {
        throw std::runtime_error("Map " + name + " is empty");
    }
    const std::string folder = "rooms/maps/" + FileName("Map", name) + "/";
    sink(folder + "foreground.csv", ToBytes(foreground));
    sink(folder + "background.csv", ToBytes(background));
    sink(folder + "heightmap.csv", ToBytes(heightmap));
}

void AssetExporter::ExportRoom(const FileSink& sink, const Room& room) const
{
    const auto rd = GetRoomData();
    const auto& rooms = rd->GetRoomlist();
    // RoomData's lookups, which RoomToYaml uses, only assert that what a room refers to exists,
    // and a room's YAML names the files it uses, so check them first
    if (room.index >= rooms.size() || rooms[room.index].get() != &room)
    {
        throw std::runtime_error("Room " + room.name + " has index " + std::to_string(room.index) +
            ", but isn't at that position of the room list");
    }
    const char* missing = nullptr;
    const auto& tilesets = rd->GetTilesets();
    if (std::none_of(tilesets.begin(), tilesets.end(), [&room](const auto& entry) { return entry->GetIndex() == room.tileset; }))
    {
        missing = "tileset";
    }
    else if (room.room_palette >= rd->GetRoomPalettes().size())
    {
        missing = "room palette";
    }
    else if (rd->GetMaps().find(room.map) == rd->GetMaps().end())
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
    // Its entities and flags come from the sprite data: from a damaged ROM whose sprites couldn't be
    // read, RoomToYaml leaves them out, and the room still shows

    CheckRoomTransitions(room.index);

    YAML::Emitter out;
    RoomToYaml::EmitYaml(out, room, game_data);
    sink("rooms/" + FileName("Room", room.name) + ".yaml", ToBytes(EmitterText(out)));
}

void AssetExporter::CheckRoomTransitions(std::optional<uint16_t> room) const
{
    // The rooms' flags.room_transitions are RoomTransitionLookup, which means what
    // CheckForRoomTransition and GetOriginalRoomNum do with it (the engine does the same): a game
    // whose code differs there, or whose table has a flag bit past 7, can't be exported
    const auto rd = GetRoomData();
    if (const std::string& error = rd->GetRoomTransitionsError(); !error.empty())
    {
        throw std::runtime_error("The room transitions can't be read: " + error);
    }
    // And each flag must be one of the game state's
    const auto& state = rd->GetGameStateRules();
    if (!state)
    {
        return;
    }
    for (const auto& entry : rd->GetRoomlist())
    {
        if (room && entry->index != *room)
        {
            continue;
        }
        for (const auto& transition : rd->GetTransitions(entry->index))
        {
            if (transition.flag >= state->flags)
            {
                throw std::runtime_error("Room " + entry->name + "'s room transition flag, " + std::to_string(transition.flag) +
                    ", is past the game's " + std::to_string(state->flags) + " flags");
            }
        }
    }
}

void AssetExporter::ExportRoomList(const FileSink& sink) const
{
    CheckRoomTransitions(std::nullopt);
    // Rooms are listed by index in rooms.yaml, since a disassembly label can rename one
    YAML::Emitter list;
    list << YAML::BeginMap;
    list << YAML::Key << "rooms" << YAML::Value << YAML::BeginSeq;
    for (const auto& room : GetRoomData()->GetRoomlist())
    {
        list << room->name;
    }
    list << YAML::EndSeq;
    list << YAML::EndMap;
    sink("rooms/rooms.yaml", ToBytes(EmitterText(list)));
}

void AssetExporter::ExportRoomEffects(const FileSink& sink) const
{
    // liblandstalker reads the effects from the routines that hold them (the lava's palette
    // animation, the tile animation's frame count, the warp pad's Nole warp room): without them (a
    // game whose code isn't the original's there) nothing says which rooms have them
    const auto rd = GetRoomData();
    if (const auto routines = rd->GetUnrecognisedRoomEffectsRoutines(); !routines.empty())
    {
        std::string names;
        for (const auto& routine : routines)
        {
            names += (names.empty() ? "" : ", ") + routine;
        }
        throw std::runtime_error("The room effects can't be read: the code of " + names + " isn't the code liblandstalker knows");
    }
    // An empty map when there are none
    std::string yaml = rd->GetRoomEffectsYaml();
    if (YAML::Load(yaml).IsNull())
    {
        yaml = "{}";
    }
    sink("rooms/room_effects.yaml", ToBytes(WithNewline(yaml)));
}

void AssetExporter::ExportRoomActions(const FileSink& sink) const
{
    // liblandstalker reads them from DoCustomRoomActions's chain (RoomActionCode.h): an entry whose
    // code differs from every template is kept as raw: code, which the engine refuses; a chain it
    // can't find at all stops the export
    const auto scd = game_data->GetScriptData();
    if (!scd)
    {
        const auto it = load_errors.find("ScriptData");
        throw std::runtime_error("The room actions can't be read" + (it == load_errors.end() ? std::string{} : ": " + it->second));
    }
    if (!scd->GetRoomActionList())
    {
        throw std::runtime_error("The room actions can't be read: " + scd->GetRoomActionListError());
    }
    // The rooms by their rooms.yaml names (ExportRoomList)
    const auto& rooms = GetRoomData()->GetRoomlist();
    std::map<std::string, int64_t> indices;
    for (std::size_t i = 0; i < rooms.size(); ++i)
    {
        indices.emplace(rooms[i]->name, static_cast<int64_t>(i));
    }
    Landstalker::RoomActions::RoomNames names;
    names.name = [&rooms](int64_t room) -> std::optional<std::string>
    {
        return room >= 0 && room < static_cast<int64_t>(rooms.size()) ? std::optional<std::string>(rooms[room]->name) : std::nullopt;
    };
    names.index = [&indices](const std::string& name) -> std::optional<int64_t>
    {
        const auto it = indices.find(name);
        return it == indices.cend() ? std::nullopt : std::optional<int64_t>(it->second);
    };
    const std::string header = "# The room actions (DoCustomRoomActions): run in this order as a room's entities spawn, before\n"
                               "# the flag tables (docs/assets_format.md)\n";
    sink(Landstalker::RoomActions::ARCHIVE_FILE,
        ToBytes(header + scd->GetRoomActionsYaml(Landstalker::RoomActions::Names::Default(names))));
}

void AssetExporter::ExportItemUse(const FileSink& sink) const
{
    // liblandstalker reads the item-use module by code shape (ItemUseCode.h): a module it can't
    // read stops the export
    const auto scd = game_data->GetScriptData();
    if (!scd)
    {
        const auto it = load_errors.find("ScriptData");
        throw std::runtime_error("The item use can't be read" + (it == load_errors.end() ? std::string{} : ": " + it->second));
    }
    if (!scd->GetItemUseData())
    {
        throw std::runtime_error("The item use can't be read: " + scd->GetItemUseDataError());
    }
    // The rooms by their rooms.yaml names (ExportRoomList)
    const auto& rooms = GetRoomData()->GetRoomlist();
    std::map<std::string, int64_t> indices;
    for (std::size_t i = 0; i < rooms.size(); ++i)
    {
        indices.emplace(rooms[i]->name, static_cast<int64_t>(i));
    }
    Landstalker::ItemUse::RoomNames names;
    names.name = [&rooms](int64_t room) -> std::optional<std::string>
    {
        return room >= 0 && room < static_cast<int64_t>(rooms.size()) ? std::optional<std::string>(rooms[room]->name) : std::nullopt;
    };
    names.index = [&indices](const std::string& name) -> std::optional<int64_t>
    {
        const auto it = indices.find(name);
        return it == indices.cend() ? std::nullopt : std::optional<int64_t>(it->second);
    };
    for (const auto& [path, text] : scd->GetItemUseYaml(Landstalker::ItemUse::Names::Default(names)))
    {
        sink(path, ToBytes(text));
    }
}

void AssetExporter::ExportDialogue(const FileSink& sink) const
{
    // liblandstalker reads the script modules by code shape (DialogueCode.h): modules it can't
    // read stop the export
    const auto scd = game_data->GetScriptData();
    if (!scd)
    {
        const auto it = load_errors.find("ScriptData");
        throw std::runtime_error("The dialogue scripts can't be read" + (it == load_errors.end() ? std::string{} : ": " + it->second));
    }
    if (!scd->GetDialogueData())
    {
        throw std::runtime_error("The dialogue scripts can't be read: " + scd->GetDialogueDataError());
    }
    // The rooms by their rooms.yaml names (ExportRoomList); the strings' text and the names as
    // comments
    const auto& rooms = GetRoomData()->GetRoomlist();
    std::map<std::string, int64_t> indices;
    for (std::size_t i = 0; i < rooms.size(); ++i)
    {
        indices.emplace(rooms[i]->name, static_cast<int64_t>(i));
    }
    Landstalker::Dialogue::RoomNames room_names;
    room_names.name = [&rooms](int64_t room) -> std::optional<std::string>
    {
        return room >= 0 && room < static_cast<int64_t>(rooms.size()) ? std::optional<std::string>(rooms[room]->name) : std::nullopt;
    };
    room_names.index = [&indices](const std::string& name) -> std::optional<int64_t>
    {
        const auto it = indices.find(name);
        return it == indices.cend() ? std::nullopt : std::optional<int64_t>(it->second);
    };
    auto names = Landstalker::Dialogue::Names::Default(room_names);
    const auto sd = game_data->GetStringData();
    const auto text = [sd](StringData::Type type) {
        return [sd, type](int64_t id) -> std::optional<std::string>
        {
            if (!sd || id < 0 || static_cast<std::size_t>(id) >= sd->GetStringCount(type))
            {
                return std::nullopt;
            }
            return wstr_to_utf8(sd->GetString(type, static_cast<std::size_t>(id)));
        };
    };
    names.string = text(StringData::Type::MAIN);
    names.character = text(StringData::Type::NAMES);
    names.special_character = text(StringData::Type::SPECIAL_NAMES);
    names.item = text(StringData::Type::ITEM_NAMES);
    for (const auto& [path, yaml] : scd->GetDialogueYaml(names))
    {
        sink(path, ToBytes(yaml));
    }
}

void AssetExporter::ExportCutscenes(const FileSink& sink) const
{
    // liblandstalker reads the cutscene module by statement templates (CutsceneCode.h): a module it
    // can't read stops the export. Every handler is one file, by its index (CutsceneNNN.yaml,
    // decimal), and the module's shared subroutines one more (helpers.yaml); the dialogue ids'
    // comments are the cutscene dialogue scripts' labels
    const auto scd = game_data->GetScriptData();
    if (!scd)
    {
        const auto it = load_errors.find("ScriptData");
        throw std::runtime_error("The cutscenes can't be read" + (it == load_errors.end() ? std::string{} : ": " + it->second));
    }
    if (!scd->GetCutsceneData())
    {
        throw std::runtime_error("The cutscenes can't be read: " + scd->GetCutsceneDataError());
    }
    Landstalker::Cutscenes::Names names;
    names.dialogue = [](int64_t id) -> std::optional<std::string>
    {
        const auto label = Landstalker::Labels::Get(Landstalker::Labels::C_CUTSCENE_SCRIPT, static_cast<int>(id));
        return label ? std::optional<std::string>(Landstalker::wstr_to_utf8(*label)) : std::nullopt;
    };
    const auto& set = *scd->GetCutsceneData();
    for (const auto& c : set.cutscenes)
    {
        sink(Landstalker::Cutscenes::FileName(c.index), ToBytes(Landstalker::Cutscenes::ToYaml(c, names)));
    }
    sink(Landstalker::Cutscenes::HELPERS_FILE, ToBytes(Landstalker::Cutscenes::HelpersToYaml(set.helpers, names)));
}

void AssetExporter::ExportViewMasks(const FileSink& sink) const
{
    // Not the game's data (it never needs it): liblandstalker's list for the game's rooms, each room
    // of this game that has tile swaps and whose map holds its rectangles (ViewMasks::ForGame), the
    // rooms by their rooms.yaml names (ExportRoomList), their labels as comments
    const auto rd = GetRoomData();
    const auto& rooms = rd->GetRoomlist();
    std::map<std::string, int64_t> indices;
    for (std::size_t i = 0; i < rooms.size(); ++i)
    {
        indices.emplace(rooms[i]->name, static_cast<int64_t>(i));
    }
    Landstalker::RoomActions::RoomNames names;
    names.name = [&rooms](int64_t room) -> std::optional<std::string>
    {
        return room >= 0 && room < static_cast<int64_t>(rooms.size()) ? std::optional<std::string>(rooms[room]->name) : std::nullopt;
    };
    names.index = [&indices](const std::string& name) -> std::optional<int64_t>
    {
        const auto it = indices.find(name);
        return it == indices.cend() ? std::nullopt : std::optional<int64_t>(it->second);
    };
    names = Landstalker::RoomActions::Names::Default(names).rooms;
    sink(Landstalker::ViewMasks::ARCHIVE_FILE, ToBytes(Landstalker::ViewMasks::ToYaml(Landstalker::ViewMasks::ForGame(*rd), names)));
}

void AssetExporter::ExportTileSwapRules(const FileSink& sink) const
{
    // liblandstalker reads the tree warp's gate flag and swap from CheckTreeWarpFlags: without them
    // nothing says when the rooms' tree warp entries apply, or what
    const auto rd = GetRoomData();
    if (!rd->GetTileSwapRules())
    {
        throw std::runtime_error("The tile swap rules can't be read: " + rd->GetTileSwapRulesError());
    }
    if (const auto& state = rd->GetGameStateRules(); state && rd->GetTileSwapRules()->tree_warp_gate_flag >= state->flags)
    {
        throw std::runtime_error("The tree warp's gate flag, " + std::to_string(rd->GetTileSwapRules()->tree_warp_gate_flag) +
            ", is past the game's " + std::to_string(state->flags) + " flags");
    }
    sink("rooms/tile_swaps.yaml", ToBytes(WithNewline(rd->GetTileSwapRulesYaml())));
}

namespace
{
    // A table of colours the game writes to a room's palette a step at a time (RoomData's misc
    // palettes), as graphics/palettes/<name>.yaml: { steps: [ ["#B40000", "#FC9000"], ... ] }, each
    // entry's colours that the game writes (its editable ones), in order
    void ExportPaletteSteps(const AssetExporter::FileSink& sink, const std::vector<std::shared_ptr<PaletteEntry>>& entries,
        const std::string& name)
    {
        if (entries.empty())
        {
            throw std::runtime_error("There is no " + name + " table");
        }
        YAML::Emitter out;
        out << YAML::BeginMap;
        out << YAML::Key << "steps" << YAML::Value << YAML::BeginSeq;
        for (const auto& entry : entries)
        {
            const Palette& palette = *entry->GetData();
            out << YAML::Flow << YAML::BeginSeq;
            for (uint8_t slot = 0; slot < 16; ++slot)
            {
                if (palette.ColourEditable(slot))
                {
                    out << YAML::DoubleQuoted << HexColour(palette.GetColour(slot));
                }
            }
            out << YAML::EndSeq;
        }
        out << YAML::EndSeq;
        out << YAML::EndMap;
        sink("graphics/palettes/" + name + ".yaml", ToBytes(EmitterText(out)));
    }
}

void AssetExporter::ExportPaletteAnimation(const FileSink& sink) const
{
    // The table's entries, in order, each the colours the animation writes, in its slots' order
    // (CheckAndDoLavaPaletteFx: an entry's first colour to its first slot, the second to the second)
    ExportPaletteSteps(sink, GetRoomData()->GetMiscPalette(RoomData::MiscPaletteType::LAVA), RomLabels::Rooms::PALETTE_LAVA);
}

void AssetExporter::ExportKazaltWarpPalette(const FileSink& sink) const
{
    // Likewise: NoleWarpKazaltFlash (nolewarpfx.asm) writes an entry's two colours to the room's
    // colours 13 and 14
    ExportPaletteSteps(sink, GetRoomData()->GetMiscPalette(RoomData::MiscPaletteType::WARP), RomLabels::Rooms::PALETTE_WARP);
}

std::size_t AssetExporter::GetSpriteCount() const
{
    const auto spd = GetSpriteData();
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
    return count;
}

void AssetExporter::ExportSprite(const FileSink& sink, uint8_t id) const
{
    const auto spd = GetSpriteData();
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
    // The player (sprite 0) is drawn with its own palette line; the others are previewed as the
    // Landstalker Editor shows them, with the palette of the first entity that uses the sprite
    std::vector<uint32_t> preview;
    if (id == 0)
    {
        preview = PlayerLine(*game_data->GetGraphicsData());
    }
    else
    {
        const auto palette = spd->GetSpriteDisplayPalette(id);
        for (uint8_t slot = 0; slot < 16; ++slot)
        {
            preview.push_back(palette->GetColour(slot).GetRGB(false));
        }
    }
    // Throws if a pixel isn't a colour of the 16-colour line
    sink(folder + "sheet.png", EncodeIndexedPng(sheet.image.GetWidth(), sheet.image.GetHeight(),
        sheet.image.GetPixels(), preview, 4));
    sink(folder + "sheet.yaml", ToBytes(SpriteSheetYaml(*spd, id, sheet)));
}

void AssetExporter::ExportSpriteList(const FileSink& sink) const
{
    const auto spd = GetSpriteData();
    const std::size_t count = GetSpriteCount();
    YAML::Emitter list;
    list << YAML::BeginMap;
    list << YAML::Key << "sprites" << YAML::Value << YAML::BeginSeq;
    for (std::size_t id = 0; id < count; ++id)
    {
        list << spd->GetSpriteName(static_cast<uint8_t>(id));
    }
    list << YAML::EndSeq;
    list << YAML::EndMap;
    sink("graphics/sprites/sprites.yaml", ToBytes(EmitterText(list)));
}

void AssetExporter::ExportSpritePalettes(const FileSink& sink) const
{
    // Each with the slots its colours fill: a low palette's 2-7 and a high palette's 8-14
    // (InitSpritePalettes, spritepaletteload.asm)
    const auto spd = GetSpriteData();
    for (uint8_t i = 0; i < spd->GetLoPaletteCount(); ++i)
    {
        const auto& entry = spd->GetLoPalette(i);
        ExportPalette(sink, FileName("Sprite palette", entry->GetName()), *entry->GetData());
    }
    for (uint8_t i = 0; i < spd->GetHiPaletteCount(); ++i)
    {
        const auto& entry = spd->GetHiPalette(i);
        ExportPalette(sink, FileName("Sprite palette", entry->GetName()), *entry->GetData());
    }
    // The projectiles' glows (ProjectilePalette1, LoadProjectilePalette's entries by d0 - 1), each
    // with its slots, 8-9 (line 3's; the routine also writes them to line 1's 13-14).
    // liblandstalker names them ProjectilePalette1:0, ...; ':' can't be in a file name.
    for (uint8_t i = 0; i < spd->GetProjectile1PaletteCount(); ++i)
    {
        ExportPalette(sink, RomLabels::Sprites::PALETTE_PROJECTILE_1 + "_" + std::to_string(i), *spd->GetProjectile1Palette(i)->GetData());
    }
    // (CB12B) LoadPal3Low's colours (ProjectilePalette2: Gola's fireballs' glow), with its slots,
    // 2-5 (line 3's)
    if (spd->GetProjectile2PaletteCount() > 0)
    {
        ExportPalette(sink, RomLabels::Sprites::PALETTE_PROJECTILE_2, *spd->GetProjectile2Palette(0)->GetData());
    }
}

void AssetExporter::ExportEntities(const FileSink& sink) const
{
    // liblandstalker only asserts that an entity's sprite exists, and entities.yaml names it
    const auto spd = GetSpriteData();
    for (const uint8_t id : spd->GetEntityIds())
    {
        const uint8_t sprite = spd->GetSpriteFromEntity(id);
        if (!spd->IsSprite(sprite))
        {
            throw std::runtime_error("Entity " + std::to_string(id) + " uses sprite " + std::to_string(sprite) +
                ", which doesn't exist");
        }
    }
    sink("entities/equip_inventory.bin", spd->GetEquipInventoryLayout());
    sink("entities/inventory.bin", spd->GetInventoryItems());
    sink("entities/entities.yaml", ToBytes(WithNewline(spd->GetEntitiesMetadataYaml(game_data->GetStringData()))));
}

void AssetExporter::ExportEntitySpawnRules(const FileSink& sink) const
{
    // liblandstalker reads the rules from InitialiseSprites' instructions: without them (a game whose
    // code isn't the original's there) there is nothing to say how its entities are spawned
    const auto spd = GetSpriteData();
    const auto& rules = spd->GetEntitySpawnRules();
    if (!rules)
    {
        throw std::runtime_error("The entity spawn rules can't be read: the game's InitialiseSprites "
            "(loadroomsprites.asm) isn't the one liblandstalker knows");
    }
    std::vector<uint8_t> sprites = { rules->item_sprite, rules->chest_sprite, rules->overlap_parking_sprite };
    for (const auto& [sprite, pose] : rules->spawn_poses)
    {
        sprites.push_back(sprite);
    }
    for (const uint8_t sprite : sprites)
    {
        if (!spd->IsSprite(sprite))
        {
            throw std::runtime_error("The entity spawn rules use sprite " + std::to_string(sprite) + ", which doesn't exist");
        }
    }
    std::vector<std::string> room_names;
    for (const auto& room : GetRoomData()->GetRoomlist())
    {
        room_names.push_back(room->name);
    }
    if (rules->item_limit_exempt_room >= room_names.size())
    {
        throw std::runtime_error("The entity spawn rules exempt room " + std::to_string(rules->item_limit_exempt_room) +
            " from the item limit, which doesn't exist");
    }
    // InitialiseSprites counts a room's earlier items by their sprite (cmpi.b #SpriteB_Item,
    // SpriteGraphic(a0)): an entity of another type drawn with it would count as one, which the
    // archive's readers don't model, so they refuse it
    for (const uint8_t id : spd->GetEntityIds())
    {
        if (id < rules->first_item_type && spd->GetSpriteFromEntity(id) == rules->item_sprite)
        {
            throw std::runtime_error("Entity " + std::to_string(id) + " isn't an item, but is drawn with the item sprite (" +
                std::to_string(rules->item_sprite) + ")");
        }
    }
    sink("entities/spawn_rules.yaml", ToBytes(WithNewline(spd->GetEntitySpawnRulesYaml(room_names))));
}

void AssetExporter::ExportPhysicsRules(const FileSink& sink) const
{
    // liblandstalker reads the rules from the collision and gravity code, and a disassembly's build
    // options: without them (a game whose code isn't the original's there, or a disassembly that
    // doesn't say which build it is) there is nothing to say how its sprites collide and fall
    const auto spd = GetSpriteData();
    const auto& rules = spd->GetPhysicsRules();
    if (!rules)
    {
        throw std::runtime_error("The physics rules can't be read: " + spd->GetPhysicsRulesError());
    }
    if (!spd->IsSprite(rules->flat_top_sprite))
    {
        throw std::runtime_error("The physics rules use sprite " + std::to_string(rules->flat_top_sprite) +
            ", which doesn't exist");
    }
    sink("entities/physics.yaml", ToBytes(WithNewline(spd->GetPhysicsRulesYaml())));
}

void AssetExporter::ExportInputPlayback(const FileSink& sink) const
{
    // liblandstalker reads the table from its bytes and the uses from the code that plays it:
    // without the uses (a game whose code isn't the original's there) nothing says what the doors,
    // the ice, the recoil and the lock play
    const auto spd = GetSpriteData();
    if (!spd->GetInputPlaybackUses())
    {
        throw std::runtime_error("The input playback's uses can't be read: " + spd->GetInputPlaybackUsesError());
    }
    sink("entities/input_playback.yaml", ToBytes(
        "# The input playback (InputPlayback, playbackinput.asm): scripted pad input that replaces the whole pad while it\n"
        "# runs (ProcessControlScript, gameloop.asm:69-106). A step holds its buttons for `frames` frames (its timer); a\n"
        "# sequence's last step holds them frames - 1, and its last frame reads the pad again. hold: true keeps the\n"
        "# buttons until something stops the playback (ResetPlayback, a cutscene action, a door, a recoil). Buttons: up\n"
        "# down left right a b c. Each sequence's comment names what plays it: uses (read only, from the code) and the\n"
        "# behaviour scripts (B<id>) with a PlaybackInput of it or a LockPlayerInput.\n" +
        WithNewline(spd->GetInputPlaybackYaml())));
}

void AssetExporter::ExportRoomMusic(const FileSink& sink) const
{
    // liblandstalker reads the music from LoadRoomMusic's table and HandleFloorWarpPad's test:
    // without them (a game whose code isn't the original's there) nothing says what a room plays
    const auto rd = GetRoomData();
    if (!rd->GetRoomMusic())
    {
        throw std::runtime_error("The room music can't be read: " + rd->GetRoomMusicError());
    }
    // Only what the engine can play (ArchiveRules), and each room's music index into the table
    const auto& music = *rd->GetRoomMusic();
    const auto check = [](uint8_t track, const std::string& what)
    {
        if (!ArchiveRules::IsRoomMusicTrack(track))
        {
            throw std::runtime_error("The room music can't be used: " + what + " is " + std::to_string(track) + ", which isn't " +
                ArchiveRules::RoomMusicTrackRule());
        }
    };
    for (std::size_t i = 0; i < music.tracks.size(); ++i)
    {
        check(music.tracks[i], RomLabels::Rooms::ROOM_MUSIC_TABLE + "'s entry " + std::to_string(i));
    }
    check(music.tree_warp_track, RomLabels::Rooms::WARP_PAD_ROUTINE + "'s tree warp track");
    for (std::size_t i = 0; i < music.swaps.size(); ++i)
    {
        check(music.swaps[i].plays, RomLabels::Rooms::ROOM_MUSIC_ROUTINE + "'s swap " + std::to_string(i));
    }
    for (const auto& room : rd->GetRoomlist())
    {
        if (room->bgm >= music.tracks.size())
        {
            throw std::runtime_error("The room music can't be used: " + room->name + "'s music index, " + std::to_string(room->bgm) +
                ", is past the " + std::to_string(music.tracks.size()) + " entries of " + RomLabels::Rooms::ROOM_MUSIC_TABLE);
        }
    }
    sink("sound/room_music.yaml", ToBytes(WithNewline(rd->GetRoomMusicYaml())));
}

void AssetExporter::ExportGameState(const FileSink& sink) const
{
    // liblandstalker reads the state's sizes from SaveGameRamPtrs and the routines that use each
    // block, and the new game from LoadGame, ClearGameData and the intro's last two cutscene
    // actions: without them (a game whose code isn't the original's there, or a disassembly built
    // without the intro) nothing says what the game keeps or how it starts
    const auto rd = GetRoomData();
    if (!rd->GetGameStateRules())
    {
        throw std::runtime_error("The game state's rules can't be read: " + rd->GetGameStateRulesError());
    }
    if (!rd->GetNewGameRules())
    {
        throw std::runtime_error("The new game can't be read: " + rd->GetNewGameRulesError());
    }
    // The flags every table names must be among the state's, and the items its items (the archive's
    // readers refuse others)
    const auto& state = *rd->GetGameStateRules();
    const auto& music = rd->GetRoomMusic();
    if (music)
    {
        for (const uint16_t flag : { music->silent_while_flag, music->swaps[0].flag, music->swaps[1].flag })
        {
            if (flag >= state.flags)
            {
                throw std::runtime_error("The room music tests flag " + std::to_string(flag) + ", past the game's " +
                    std::to_string(state.flags) + " flags");
            }
        }
    }
    // And the rooms' flags (as RoomToYaml writes them, and AssetSource::CheckRoomFlags checks them)
    const auto spd = game_data->GetSpriteData();
    const auto check = [&](uint16_t flag, uint16_t count, const Room& room, const std::string& what, const char* kind)
    {
        if (flag >= count)
        {
            throw std::runtime_error("Room " + room.name + "'s " + what + ", " + std::to_string(flag) + ", is past the game's " +
                std::to_string(count) + " " + kind);
        }
    };
    for (const auto& room : rd->GetRoomlist())
    {
        const uint16_t index = room->index;
        const uint16_t visit_flag = game_data->GetStringData()->GetRoomVisitFlag(index);
        if (visit_flag != 0xFFFF) // None
        {
            check(visit_flag, state.rooms_visited, *room, "room_visit_flag", "rooms visited");
        }
        if (rd->HasLifestockSaleFlag(index))
        {
            check(rd->GetLifestockSaleFlag(index), state.flags, *room, "lifestock_flag", "flags");
        }
        if (!spd)
        {
            continue; // RoomToYaml writes no entity flags
        }
        for (const auto& entry : spd->GetEntityVisibilityFlagsForRoom(index))
        {
            check(entry.flag, state.flags, *room, "entity_visibility flag", "flags");
        }
        for (const auto& entry : spd->GetOneTimeEventFlagsForRoom(index))
        {
            check(entry.flag_on, state.flags, *room, "one_time_events on_flag", "flags");
            check(entry.flag_off, state.flags, *room, "one_time_events off_flag", "flags");
        }
        for (const auto& [entries, what] : { std::pair{spd->GetMultipleEntityHideFlagsForRoom(index), "multiple_entity_hides flag"},
            std::pair{spd->GetLockedDoorFlagsForRoom(index), "locked_doors flag"},
            std::pair{spd->GetPermanentSwitchFlagsForRoom(index), "permanent_switches flag"} })
        {
            for (const auto& entry : entries)
            {
                check(entry.flag, state.flags, *room, what, "flags");
            }
        }
        for (const auto& entry : spd->GetSacredTreeFlagsForRoom(index))
        {
            check(entry.flag, state.flags, *room, "sacred_trees flag", "flags");
        }
    }
    // And every item is one the inventory holds a count of (AssetSource refuses others): the item
    // entities (which are all the menus' tables can name) and the spawn rules' Life Stock
    if (spd && spd->GetEntitySpawnRules())
    {
        const auto& spawn = *spd->GetEntitySpawnRules();
        for (const uint8_t id : spd->GetEntityIds())
        {
            if (id >= spawn.first_item_type && id - spawn.first_item_type >= state.inventory_items)
            {
                throw std::runtime_error("Entity " + std::to_string(id) + " is item " + std::to_string(id - spawn.first_item_type) +
                    ", past the game's " + std::to_string(state.inventory_items) + " items");
            }
        }
        if (spawn.life_stock_item >= state.inventory_items)
        {
            throw std::runtime_error("The entity spawn rules' Life Stock is item " + std::to_string(spawn.life_stock_item) +
                ", past the game's " + std::to_string(state.inventory_items) + " items");
        }
    }
    sink("state/state.yaml", ToBytes("# The game's saved state: its sizes (SaveGameRamPtrs, savegame.asm) and the values "
        "its code keeps\n" + WithNewline(rd->GetGameStateRulesYaml())));
    sink("state/new_game.yaml", ToBytes("# LoadGame's new game (mapload.asm) and ClearGameData; everything else saved "
        "starts at 0\n" + WithNewline(rd->GetNewGameRulesYaml())));
}

void AssetExporter::ExportFlagNames(const FileSink& sink) const
{
    // The flags' names are labels (Labels "flags"; liblandstalker's defaults are flags.inc's): only
    // those of the game's flags, each a name the archive's readers accept
    const auto rd = GetRoomData();
    if (!rd->GetGameStateRules())
    {
        throw std::runtime_error("The flag names can't be given: the game state's rules can't be read: " +
            rd->GetGameStateRulesError());
    }
    const uint16_t flags = rd->GetGameStateRules()->flags;
    std::string yaml = "# Flag names (Labels \"flags\"), from the disassembly's flags.inc\n";
    std::size_t named = 0;
    for (uint16_t flag = 0; flag < flags; ++flag)
    {
        const auto label = Labels::Get(Labels::C_FLAGS, flag);
        if (!label)
        {
            continue;
        }
        const std::string name = wstr_to_utf8(*label);
        if (!ArchiveRules::IsFlagName(name))
        {
            throw std::runtime_error("Flag " + std::to_string(flag) + "'s name, \"" + name + "\", isn't " + ArchiveRules::FlagNameRule());
        }
        yaml += StrPrintf("0x%03X: ", flag) + name + "\n";
        ++named;
    }
    if (named == 0)
    {
        yaml += "{}\n";
    }
    sink("state/flag_names.yaml", ToBytes(yaml));
}

void AssetExporter::ExportEquipmentRules(const FileSink& sink) const
{
    // liblandstalker reads the rules from UpdatePlayerDefence and UpdateEquipPal, and the defences
    // from damage.inc in a disassembly: without them nothing says what the equipment does
    const auto spd = GetSpriteData();
    if (!spd->GetEquipmentRules())
    {
        throw std::runtime_error("The equipment rules can't be read: " + spd->GetEquipmentRulesError());
    }
    // Each colour list holds the empty slot's item (ArchiveRules): the engine's colours for nothing
    // worn (the game's scan for it would run on past the list)
    const auto rules = *spd->GetEquipmentRules();
    const auto check = [](const auto& items, const std::string& list)
    {
        if (std::find(items.begin(), items.end(), ArchiveRules::NOTHING_WORN) == items.end())
        {
            throw std::runtime_error("The equipment rules can't be used: " + list + " doesn't hold item " +
                std::to_string(ArchiveRules::NOTHING_WORN) + ", for nothing worn");
        }
    };
    check(rules.sword_palette_items, "sword_palette_items (UpdateEquipPal's SwordPalSwapIdx)");
    check(rules.armour_palette_items, "armour_palette_items (UpdateEquipPal's ArmourPalSwapIdx)");
    sink("entities/equipment.yaml", ToBytes(WithNewline(spd->GetEquipmentRulesYaml())));
}

void AssetExporter::ExportBehaviours(const FileSink& sink) const
{
    const auto spd = GetSpriteData();
    if (!spd->GetScriptsError().empty())
    {
        throw std::runtime_error("The behaviour scripts can't be read: " + spd->GetScriptsError());
    }
    Behaviours::ScriptMap scripts;
    for (const auto& [id, name] : spd->GetScriptNames())
    {
        scripts.emplace(id, spd->GetScript(id));
    }
    const std::size_t count = BehaviourScriptCount();
    if (scripts.size() != count || scripts.cbegin()->first != 0 || scripts.crbegin()->first != static_cast<int>(count) - 1)
    {
        throw std::runtime_error("The behaviour scripts can't be written: there are " + std::to_string(scripts.size()) +
            " of the game's " + std::to_string(count));
    }
    // The flag commands' flags (SetFlag, ClearFlag, WaitForFlagSet, WaitForFlagClear: a byte of
    // g_Flags and a bit, LoadFlagCmdArgs) must be among the game state's: past them the game would
    // address the RAM that follows (the inventory, the chests opened, the rooms visited)
    const auto& state_rules = GetRoomData()->GetGameStateRules();
    for (const auto& [id, script] : scripts)
    {
        for (std::size_t c = 0; c < script.second.size(); ++c)
        {
            const auto command = static_cast<int>(script.second[c].command);
            if (!IsArchiveBehaviourCommand(command))
            {
                throw std::runtime_error("The behaviour scripts can't be used: " + script.first + "'s command " + std::to_string(c + 1) +
                    ", " + Behaviours::GetCommandById(command).name + ", is one only the game's code puts an entity on");
            }
            for (const auto& [name, value, type] : script.second[c].params)
            {
                if (type == Behaviours::ParamType::FLAG && state_rules && std::holds_alternative<int>(value) &&
                    std::get<int>(value) >= state_rules->flags)
                {
                    throw std::runtime_error("The behaviour scripts can't be used: " + script.first + "'s command " + std::to_string(c + 1) +
                        ", " + Behaviours::GetCommandById(command).name + ", names flag " + std::to_string(std::get<int>(value)) +
                        ", past the game's " + std::to_string(state_rules->flags) + " flags");
                }
            }
        }
    }
    // As the engine reads them: packed as the game's tables are (no script over 255 bytes, every
    // goto in reach)
    Behaviours::Pack(scripts);
    const auto documents = BehaviourYamlConverter::AllToYaml(scripts);
    YAML::Emitter list;
    list << YAML::BeginMap;
    list << YAML::Key << "behaviours" << YAML::Value << YAML::BeginSeq;
    std::size_t i = 0;
    for (const auto& [id, script] : scripts)
    {
        list << script.first;
        sink("entities/behaviours/" + script.first + ".yaml", ToBytes(WithNewline(documents.at(i++))));
    }
    list << YAML::EndSeq;
    list << YAML::EndMap;
    sink("entities/behaviours/behaviours.yaml", ToBytes(EmitterText(list)));
    ExportConditions(sink);
}

void AssetExporter::ExportConditions(const FileSink& sink) const
{
    // WaitForCondition's conditions, read from the code (liblandstalker's ConditionCode.h): one
    // that differs from every template stops the behaviours, which wait on them
    const auto scd = game_data->GetScriptData();
    if (!scd)
    {
        const auto it = load_errors.find("ScriptData");
        throw std::runtime_error("The WaitForCondition conditions can't be read" + (it == load_errors.end() ? std::string{} : ": " + it->second));
    }
    if (!scd->GetConditions())
    {
        throw std::runtime_error("The WaitForCondition conditions can't be read: " + scd->GetConditionsError());
    }
    for (const auto& [file, text] : scd->GetConditionsYaml())
    {
        sink("entities/behaviours/conditions/" + file, ToBytes(text));
    }
}

void AssetExporter::ExportEnemyAiTypes(const FileSink& sink) const
{
    // liblandstalker reads the types from DispatchEnemyAI's table: without them nothing says which
    // entities run enemy AI rather than their scripts
    const auto spd = GetSpriteData();
    if (!spd->GetEnemyAiTypes())
    {
        throw std::runtime_error("The enemy AI types can't be read: " + spd->GetEnemyAiTypesError());
    }
    if (!spd->GetEnemyAiRoutines())
    {
        throw std::runtime_error("The enemy AI routines can't be read: " + spd->GetEnemyAiRoutinesError());
    }
    sink("entities/enemy_ai.yaml", ToBytes(WithNewline(spd->GetEnemyAiTypesYaml())));
}

void AssetExporter::ExportEnemyAiBodies(const FileSink& sink) const
{
    // (API 10) Each ported module's values, read from the release's code by its template
    // (liblandstalker refuses code that isn't the template's, naming the routine, the address or
    // line and the first line that differs), and its canonical body, which the archive mirrors
    const auto spd = GetSpriteData();
    const auto& params = spd->GetEnemyAiParams();
    if (!params)
    {
        throw std::runtime_error("The enemy AI's values can't be read: " + spd->GetEnemyAiParamsError());
    }
    for (const std::string& module : Landstalker::EnemyAi::Modules())
    {
        const auto found = params->find(module);
        if (found == params->end())
        {
            throw std::runtime_error("The enemy AI's values can't be read: " + module + " has none");
        }
        sink("entities/enemy_ai/" + module + ".yaml", ToBytes(WithNewline(spd->GetEnemyAiParamsYaml(module))));
        sink("entities/enemy_ai/" + module + ".lua", ToBytes(Landstalker::EnemyAi::CanonicalBody(module)));
    }
}

void AssetExporter::ExportCombatRules(const FileSink& sink) const
{
    // liblandstalker reads them from the combat routines' code: without them nothing says how an
    // enemy's stats decode, nor (from CB3 on) how combat runs
    const auto spd = GetSpriteData();
    if (!spd->GetCombatRules())
    {
        throw std::runtime_error("The combat rules can't be read: " + spd->GetCombatRulesError());
    }
    sink("entities/combat.yaml", ToBytes(WithNewline(spd->GetCombatRulesYaml())));
}

void AssetExporter::ExportFridayRules(const FileSink& sink) const
{
    // liblandstalker reads them from UpdateFridayAnimation's code and her paths: without them
    // nothing says how she flies (revives, cutscenes)
    const auto spd = GetSpriteData();
    if (!spd->GetFridayRules())
    {
        throw std::runtime_error("Friday's rules can't be read: " + spd->GetFridayRulesError());
    }
    sink("entities/friday.yaml", ToBytes(WithNewline(spd->GetFridayRulesYaml())));
}

void AssetExporter::ExportPlayerActionRules(const FileSink& sink) const
{
    // liblandstalker reads them from the action button routines' code: without them the player's
    // probes, chests and talk have nothing to run by
    const auto spd = GetSpriteData();
    if (!spd->GetPlayerActionRules())
    {
        throw std::runtime_error("The player action rules can't be read: " + spd->GetPlayerActionRulesError());
    }
    sink("entities/player_actions.yaml", ToBytes(WithNewline(spd->GetPlayerActionRulesYaml())));
}

void AssetExporter::ExportDebugMenu(const FileSink& sink) const
{
    // liblandstalker reads it from misc/debugmenu.asm's routines and lists: without it the debug
    // menu has nothing to show
    const auto spd = GetSpriteData();
    if (!spd->GetDebugMenu())
    {
        throw std::runtime_error("The debug menu can't be read: " + spd->GetDebugMenuError());
    }
    sink("state/debug_menu.yaml", ToBytes("# The debug menu (misc/debugmenu.asm), read-only: the code's\n" + WithNewline(spd->GetDebugMenuYaml())));
}

void AssetExporter::ExportEffectGraphics(const FileSink& sink) const
{
    // The charged swords' and coin fall's tiles, and the ailments' icon frames, each a bitmap with
    // its layout (ExportBitmap's block_layout: how the game stores each 8x8 tile of its blocks)
    const auto gd = game_data->GetGraphicsData();
    for (const auto& [folder, entries] : { std::pair{ "graphics/effects/sword/", gd->GetSwordEffects() },
                                           std::pair{ "graphics/effects/status/", gd->GetStatusEffects() } })
    {
        if (entries.empty())
        {
            throw std::runtime_error(std::string("There are no effect graphics for ") + folder);
        }
        for (const auto& entry : entries)
        {
            ExportBitmap(sink, folder + FileName("Effect graphics", entry->GetName()), *entry->GetData(), nullptr, "");
        }
    }
}

void AssetExporter::ExportBehaviourCodeRules(const FileSink& sink) const
{
    // liblandstalker reads the switch's sound from EB_ActivateSwitch: without it nothing says what
    // the command plays
    const auto spd = GetSpriteData();
    if (!spd->GetBehaviourCodeRules())
    {
        throw std::runtime_error("The behaviour commands' rules can't be read: " + spd->GetBehaviourCodeRulesError());
    }
    sink("entities/behaviour_rules.yaml", ToBytes(WithNewline(spd->GetBehaviourCodeRulesYaml())));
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

void AssetExporter::ExportSound(const FileSink& sink) const
{
    const auto ad = game_data->GetAudioData();
    const auto md = game_data->GetMusicData();
    if (!ad || !md)
    {
        std::string why;
        for (const char* part : { "AudioData", "MusicData" })
        {
            if (const auto it = load_errors.find(part); it != load_errors.end())
            {
                why += (why.empty() ? ": " : "; ") + it->second;
            }
        }
        throw std::runtime_error("The sound can't be read" + why);
    }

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
