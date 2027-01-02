#include "AssetSource.h"
#include "ArchiveRules.h"
#include "AssetFiles.h"
#include "BehaviourScripts.h"
#include "ConditionFiles.h"
#include "ImagePixels.h"
#include "CutsceneFiles.h"
#include "DialogueFiles.h"
#include "EnemyAiFiles.h"
#include "ItemUseFiles.h"
#include "RoomActionFiles.h"
#include "RomFiles.h"
#include "ScreenFiles.h"
#include "ScriptFiles.h"
#include "TileSwaps.h"
#include "ViewMaskFiles.h"
#include "VisualEffect.h"
#include "YamlBlock.h"

#include <landstalker/2d_maps/Tilemap2DRLE.h>
#include <landstalker/behaviours/InputPlayback.h>
#include <landstalker/blockset/BlocksetCmp.h>
#include <landstalker/palettes/Palette.h>
#include <landstalker/text/Charset.h>

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cctype>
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

    // What was read, or its error thrown
    template <class T>
    const T& Required(const std::optional<T>& read, const std::string& error)
    {
        if (!read)
        {
            throw std::runtime_error(error);
        }
        return *read;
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

    // An own colour as "#RRGGBB" or "#RRGGBBAA", as authored (not rounded): 0xRRGGBBAA
    uint32_t ReadOwnColour(const AssetFiles& files, const std::string& path, const YAML::Node& node)
    {
        const std::string text = node.IsScalar() ? node.Scalar() : std::string{};
        if ((text.size() != 7 && text.size() != 9) || text[0] != '#' ||
            text.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos)
        {
            throw std::runtime_error(path + " in " + files.GetName() + " has an own colour that isn't \"#RRGGBB\" or \"#RRGGBBAA\": \"" +
                text + "\"");
        }
        const auto value = static_cast<uint32_t>(std::stoul(text.substr(1), nullptr, 16));
        return text.size() == 7 ? value << 8 | 0xFF : value;
    }

    // A palette file's keys that give own colours (docs/assets_format.md, Palettes)
    constexpr std::string_view OWN_SLOTS_KEY = "own_slots";
    constexpr std::string_view OWN_COLOURS_KEY = "own_colours";
    // The palette animation that is a table of the game's (RoomData's LavaPaletteRotation)
    const std::string LAVA_PALETTE = "LavaPaletteRotation";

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

    // Throws "<where> has a key this engine doesn't know: <key>" if map node has a key not in keys,
    // or "<where> has <key> twice" if it has one more than once (yaml-cpp keeps both, and node[key]
    // would quietly give the first)
    void CheckKeys(const YAML::Node& node, std::initializer_list<std::string_view> keys, const std::string& where)
    {
        std::set<std::string> seen;
        for (const auto& entry : node)
        {
            const std::string key = entry.first.IsScalar() ? entry.first.Scalar() : std::string{};
            if (std::find(keys.begin(), keys.end(), key) == keys.end())
            {
                throw std::runtime_error(where + " has a key this engine doesn't know: " + key);
            }
            if (!seen.insert(key).second)
            {
                throw std::runtime_error(where + " has " + key + " twice");
            }
        }
    }

    // CheckKeys, and every key of keys is required: throws "<where> lacks <key>" if one is missing
    void RequireKeys(const YAML::Node& node, std::initializer_list<std::string_view> keys, const std::string& where)
    {
        CheckKeys(node, keys, where);
        for (const auto key : keys)
        {
            if (!node[std::string(key)])
            {
                throw std::runtime_error(where + " lacks " + std::string(key));
            }
        }
    }

    using ArchiveRules::FIRST_MUSIC;
    using ArchiveRules::LAST_MUSIC;
    using ArchiveRules::FIRST_SFX;
    using ArchiveRules::LAST_SFX;

    // Item ids: an entity type less the spawn rules' first_item_type, so at most an entity type
    // (0-255, as entities.yaml's entity_id is)
    constexpr int MAX_ITEM_ID = 0xFF;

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

    // A shop table word as the engine's shop routines name it (ShopRecord): a ScriptID's index, or a
    // ScriptJump's routine: GainItem, CS_NULL (a function that only returns: the routine's bare rts),
    // else the function's name
    ShopAction ShopActionOf(const Landstalker::Dialogue::Action& action, const Landstalker::Dialogue::DialogueData& data)
    {
        namespace D = Landstalker::Dialogue;
        ShopAction out;
        if (action.kind == D::Action::Kind::SCRIPT)
        {
            out.kind = ShopAction::Kind::SCRIPT;
            out.script = action.script;
            return out;
        }
        out.kind = ShopAction::Kind::CODE;
        out.code = action.function;
        const auto bare = [&](const std::vector<D::Function>& functions) {
            for (const D::Function& f : functions)
            {
                if (f.name == action.function)
                {
                    return !f.raw && f.statements.size() == 1 && f.statements[0].kind == D::Statement::Kind::RETURN;
                }
            }
            return false;
        };
        if (bare(data.character_functions) || bare(data.cutscene_functions) || bare(data.shop_functions) ||
            bare(data.special_item_functions))
        {
            out.code = "CS_NULL";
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
            if (animation.frames.width != 8 || animation.frames.height != 8)
            {
                throw std::runtime_error(what + " is not 8x8 tiles, as a room tileset's are");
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
    // What a whole archive doesn't have; the rest opens whatever it holds
    if (const YAML::Node list = manifest[ArchiveRules::LEFT_OUT]; list && list.IsSequence())
    {
        for (const YAML::Node& entry : list)
        {
            if (entry.IsMap())
            {
                left_out.push_back({GetString(entry, "screen"), GetString(entry, "reason")});
            }
        }
    }
    const YAML::Node source = manifest["source"];
    const std::string region = source && source.IsMap() ? GetString(source, "region") : std::string{};
    const std::string source_type = source && source.IsMap() ? GetString(source, "type") : std::string{};
    const std::string build_date = source && source.IsMap() ? GetString(source, "build_date") : std::string{};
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
        room_palette_rules = ReadRoomPaletteRules();
        room_music = ReadRoomMusic();
        kazalt_warp_palette = ReadKazaltWarpPalette();
        ReadTileSwapRules();
        view_masks = ViewMaskFiles::Read(files->ReadText(ViewMaskFiles::PATH), room_names, files->GetName());
        room_transitions = ReadRoomTransitionTable(chest_table);
    }
    catch (const std::exception& e)
    {
        room_names.clear();
        room_effects.clear();
        room_palette_rules = {};
        room_music.reset();
        kazalt_warp_palette.clear();
        tile_swap_rules.reset();
        view_masks.clear();
        room_transitions.clear();
        chest_table = {};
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
        combat_rules = ReadCombatRules();
        spawn_rules->enemy_stats.invincible_health = static_cast<uint8_t>(combat_rules->Get("enemy_stats", "invincible_health"));
        spawn_rules->enemy_stats.defence_shift = static_cast<int>(combat_rules->Get("enemy_stats", "defence_shift"));
        spawn_rules->enemy_stats.attack_mask = static_cast<int>(combat_rules->Get("enemy_stats", "attack_mask"));
        spawn_rules->enemy_stats.attack_shift = static_cast<int>(combat_rules->Get("enemy_stats", "attack_shift"));
        spawn_rules->tree_graphic = static_cast<uint8_t>(combat_rules->Get("enemy_death", "tree_graphic"));
        entity_types = ReadEntityTypes(*spawn_rules);
    }
    catch (const std::exception& e)
    {
        spawn_rules.reset();
        combat_rules.reset();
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
    try
    {
        friday_rules = ReadFridayRules();
    }
    catch (const std::exception& e)
    {
        friday_rules.reset();
        friday_error = e.what();
    }
    try
    {
        sine_table = ScreenFiles::ReadSineTable(*files);
    }
    catch (const std::exception& e)
    {
        sine_error = e.what();
    }
    screen_data = std::make_shared<const screens::ScreenData>(ScreenFiles::Read(*files, sine_table, sine_error, left_out));
    // (Files added to the archive since)
    std::erase_if(left_out, [this](const ArchiveRules::LeftOutScreen& l)
    {
        return (l.screen == "islandmap" && screen_data->islandmap) || (l.screen == "lithograph" && screen_data->lithograph) ||
               (l.screen == "startup" && screen_data->startup);
    });
    try
    {
        action_rules = ReadActionRules();
    }
    catch (const std::exception& e)
    {
        action_rules.reset();
        actions_error = e.what();
    }
    try
    {
        const std::string path = "state/debug_menu.yaml";
        debug_menu = ParseDebugMenu(ParseYaml(*files, path), path + " in " + files->GetName());
    }
    catch (const std::exception& e)
    {
        debug_menu.reset();
        debug_menu_error = e.what();
    }
    // The equipment rules give the player's colours: like the physics, they have their own error
    try
    {
        equipment_rules = ReadEquipmentRules();
    }
    catch (const std::exception& e)
    {
        equipment_rules.reset();
        equipment_error = e.what();
    }
    // The input playback stands alone too: the player's input needs it, entities or not
    try
    {
        input_playback_rules = ReadInputPlaybackRules();
    }
    catch (const std::exception& e)
    {
        input_playback_rules.reset();
        input_playback_error = e.what();
    }
    // The behaviour scripts have their own error too: without them there are no entities (the
    // engine won't spawn an entity without its script), though rooms and the player still show
    try
    {
        behaviours = std::make_shared<const BehaviourData>(ReadBehaviours());
    }
    catch (const std::exception& e)
    {
        behaviours.reset();
        behaviours_error = e.what();
    }
    // The game state names rooms, and the room music's flags must be among its own
    try
    {
        ReadGameState();
    }
    catch (const std::exception& e)
    {
        state_rules.reset();
        new_game.reset();
        flag_names.clear();
        state_error = e.what();
    }
    // The room actions have their own error, as they name the rooms and the state's flags
    try
    {
        if (room_names.empty())
        {
            throw std::runtime_error("the rooms can't be read: " + rooms_error);
        }
        if (!state_rules)
        {
            throw std::runtime_error("the game state can't be read: " + state_error);
        }
        room_actions = RoomActionFiles::Read(files->ReadText(RoomActionFiles::PATH), room_names, static_cast<int>(state_rules->flags),
            files->GetName());
    }
    catch (const std::exception& e)
    {
        room_actions.reset();
        room_actions_error = std::string("The room actions (") + RoomActionFiles::PATH + ") in " + files->GetName() + " can't be read: " + e.what();
    }
    // Item use likewise: its rooms, flags and items are the archive's
    try
    {
        if (room_names.empty())
        {
            throw std::runtime_error("the rooms can't be read: " + rooms_error);
        }
        if (!state_rules)
        {
            throw std::runtime_error("the game state can't be read: " + state_error);
        }
        item_use = ItemUseFiles::Read(*files, room_names, static_cast<int>(state_rules->flags), static_cast<int>(state_rules->inventory_items));
    }
    catch (const std::exception& e)
    {
        item_use.reset();
        item_use_error = std::string("The item use (") + ItemUseFiles::MODULE_PATH + ", " + ItemUseFiles::FOLDER + "/) in " + files->GetName() +
                         " can't be read: " + e.what();
    }
    // The cutscenes likewise; then the intro's end, read from the cutscenes new_game.yaml names
    try
    {
        if (room_names.empty())
        {
            throw std::runtime_error("the rooms can't be read: " + rooms_error);
        }
        if (!state_rules)
        {
            throw std::runtime_error("the game state can't be read: " + state_error);
        }
        cutscenes = CutsceneFiles::Read(*files, room_names, static_cast<int>(state_rules->flags), static_cast<int>(state_rules->inventory_items));
    }
    catch (const std::exception& e)
    {
        cutscenes.reset();
        cutscenes_error = std::string("The cutscenes (") + CutsceneFiles::FOLDER + "/) in " + files->GetName() + " can't be read: " + e.what();
    }
    // The dialogue scripts likewise
    try
    {
        if (room_names.empty())
        {
            throw std::runtime_error("the rooms can't be read: " + rooms_error);
        }
        if (!state_rules)
        {
            throw std::runtime_error("the game state can't be read: " + state_error);
        }
        dialogue = DialogueFiles::Read(*files, room_names, static_cast<int>(state_rules->flags), static_cast<int>(state_rules->inventory_items));
    }
    catch (const std::exception& e)
    {
        dialogue.reset();
        dialogue_error = std::string("The dialogue scripts (") + Landstalker::Dialogue::FOLDER + "/) in " + files->GetName() +
                         " can't be read: " + e.what();
    }
    if (new_game)
    {
        try
        {
            if (!cutscenes)
            {
                throw std::runtime_error(cutscenes_error);
            }
            new_game->intro_end = CutsceneFiles::ReadIntroEnd(*cutscenes, new_game->intro_end.cutscenes, room_names);
        }
        catch (const std::exception& e)
        {
            new_game.reset();
            state_error = "state/new_game.yaml in " + files->GetName() + ": intro_end: " + e.what();
        }
    }
    // The scripts (lua/) have their own error: the rest works without them. flag("NAME") reads the
    // state's flag names, so they come after it.
    try
    {
        script::ScriptLibrary library = ScriptFiles::ReadScriptLibrary(*files, flag_names);
        library.release = region; // engine.release: the manifest's source region
        // (API 10) The enemy AI's bodies and values (entities/enemy_ai/): their own error, the rest
        // of the Lua works without them (their entities then stand, logged)
        try
        {
            EnemyAiFiles::Read(*files, library);
        }
        catch (const std::exception& e)
        {
            library.ai_bodies.clear();
            library.ai_error = std::string("The enemy AI (") + EnemyAiFiles::FOLDER + ") in " + files->GetName() +
                               " can't be read: " + e.what();
        }
        scripts = std::make_shared<const script::ScriptLibrary>(std::move(library));
    }
    catch (const std::exception& e)
    {
        scripts.reset();
        scripts_error = std::string("The scripts (lua/) in ") + files->GetName() + " can't be loaded:\n" + e.what();
    }
    // And each lua: room action's text, compiled as the host will: one that can't compile refuses
    // the room actions, naming it (an archive whose Lua didn't load still runs the others)
    if (room_actions)
    {
        try
        {
            RoomActionFiles::CheckLua(*room_actions, scripts.get());
        }
        catch (const std::exception& e)
        {
            room_actions.reset();
            room_actions_error = std::string("The room actions (") + RoomActionFiles::PATH + ") in " + files->GetName() + " can't be read: " + e.what();
        }
    }
    // And the scripts' flags must be among the state's
    try
    {
        CheckBehaviourFlags();
        // And the conditions' flags and items (ConditionFiles::CheckLimits)
        if (state_rules && behaviours)
        {
            ConditionFiles::CheckLimits(behaviours->conditions, state_rules->flags, state_rules->inventory_items);
        }
        // And each Lua condition's text, against the archive's Lua (script::CheckLuaCondition): one
        // that can't run, or any at all when the Lua didn't load, refuses the behaviours
        if (behaviours)
        {
            ConditionFiles::CheckLua(behaviours->conditions, scripts.get(), scripts_error);
        }
    }
    catch (const std::exception& e)
    {
        behaviours.reset();
        behaviours_error = e.what();
    }
}

AssetSource::~AssetSource() = default;

std::string AssetSource::GetArchiveWarning() const
{
    std::string text;
    for (const auto& screen : left_out)
    {
        text += (text.empty() ? "" : "\n") + ArchiveRules::LeftOutWarning(screen);
    }
    for (const std::string& refused : ScreenFiles::RefusedWarnings(*screen_data, left_out))
    {
        text += (text.empty() ? "" : "\n") + refused;
    }
    return text;
}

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

bool AssetSource::IsItem(uint16_t id, const std::string& what) const
{
    if (!entity_types || !spawn_rules)
    {
        throw std::runtime_error(what + " names items, which can't be told without the entity types: " + entities_error);
    }
    const auto type = entity_types->find(static_cast<uint16_t>(spawn_rules->first_item_type + id));
    return type != entity_types->end() && type->second.item_properties.has_value();
}

std::vector<uint8_t> AssetSource::GetInventoryItems() const
{
    // InventoryItems: an item id a byte, in the menu's order, $FF for an empty slot (BuildOwnedItemList)
    constexpr uint8_t EMPTY_SLOT = 0xFF;
    const std::string path = "entities/inventory.bin";
    const std::string where = path + " in " + files->GetName();
    const auto data = files->ReadRequired(path);
    std::vector<uint8_t> items;
    for (std::size_t i = 0; i < data.size(); ++i)
    {
        if (data[i] == EMPTY_SLOT)
        {
            continue;
        }
        if (!IsItem(data[i], where))
        {
            throw std::runtime_error(where + ": entry " + std::to_string(i) + ", " + std::to_string(data[i]) +
                ", is not an item of entities/entities.yaml (nor $FF, an empty slot)");
        }
        items.push_back(data[i]);
    }
    return items;
}

std::array<uint8_t, 20> AssetSource::GetEquipInventoryLayout() const
{
    // EquipInventoryLayout: an entry a byte, bit 7 marking a row's default
    constexpr uint8_t ITEM_MASK = 0x7F;
    const std::string path = "entities/equip_inventory.bin";
    const std::string where = path + " in " + files->GetName();
    const auto data = files->ReadRequired(path);
    std::array<uint8_t, 20> layout{};
    if (data.size() != layout.size())
    {
        throw std::runtime_error(where + " has " + std::to_string(data.size()) + " bytes: the Equip menu's grid has " +
            std::to_string(layout.size()) + " (4 rows of 5)");
    }
    for (std::size_t i = 0; i < data.size(); ++i)
    {
        if (!IsItem(data[i] & ITEM_MASK, where))
        {
            throw std::runtime_error(where + ": entry " + std::to_string(i) + ", " + std::to_string(data[i]) +
                ", doesn't name an item of entities/entities.yaml in its bits 0-6");
        }
        layout[i] = data[i];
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
    // Another character's voice is their sprite's (SpriteIdToTalkSfx), which the room gives: the
    // type of its first entity that talks as them, EntityType::talk_sfx (entities.yaml)
    return 0;
}

std::shared_ptr<const RoomAct::RoomActionList> GameRoomActions(const std::shared_ptr<const AssetSource>& assets)
{
    if (assets->GetRoomCount() == 0)
    {
        return nullptr;
    }
    if (!assets->GetRoomActionsError().empty())
    {
        throw std::runtime_error("No game can be played from " + assets->GetDescription() + ": " + assets->GetRoomActionsError());
    }
    return std::shared_ptr<const RoomAct::RoomActionList>(assets, &assets->GetRoomActions());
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

TileImages AssetSource::GetEffectTiles(const std::string& name) const
{
    return ReadTileImages(*files, "graphics/effects/" + name, AllowedColours::RGB);
}

TileImages AssetSource::GetTileImages(const std::string& name, AllowedColours allowed) const
{
    for (const char* folder : {"graphics/fonts/", "graphics/tilesets/"})
    {
        const std::string base = folder + name;
        if (files->Read(base + ".yaml"))
        {
            return ReadTileImages(*files, base, allowed);
        }
    }
    throw std::runtime_error("There is no " + name + " in " + files->GetName() + " (graphics/fonts/ or graphics/tilesets/" + name + ".png)");
}

std::vector<uint16_t> AssetSource::GetPalette(const std::string& name) const
{
    // The colours of the palette's slots, in the Mega Drive's colour steps, in the order of the
    // slots the file lists (lowest first), or as listed if it lists none
    const PaletteFile file = ReadPaletteFile(name, true);
    std::vector<std::pair<int, uint16_t>> by_slot;
    for (std::size_t i = 0; i < file.words.size(); ++i)
    {
        by_slot.emplace_back(file.slots.empty() ? static_cast<int>(i) : file.slots[i], file.words[i]);
    }
    std::sort(by_slot.begin(), by_slot.end());
    std::vector<uint16_t> out;
    for (const auto& [slot, word] : by_slot)
    {
        out.push_back(word);
    }
    return out;
}

AssetSource::PaletteFile AssetSource::ReadPaletteFile(const std::string& name, bool allow_own) const
{
    // { slots: [...], colours: ["#RRGGBB", ...], own_slots: [...], own_colours: ["#RRGGBB[AA]", ...] }:
    // slots optional (then nothing is checked here: the caller places the colours), own_slots
    // optional (64 up, in order), own_* allowed only where the caller draws them
    const std::string path = "graphics/palettes/" + name + ".yaml";
    const std::string where = path + " in " + files->GetName();
    const YAML::Node yaml = ParseYaml(*files, path);
    if (!yaml.IsMap())
    {
        throw std::runtime_error(where + " is not a map");
    }
    CheckKeys(yaml, {"slots", "colours", OWN_SLOTS_KEY, OWN_COLOURS_KEY}, where);
    const YAML::Node colours = yaml["colours"];
    if (!colours || !colours.IsSequence())
    {
        throw std::runtime_error(where + " has no colours");
    }
    PaletteFile file;
    for (const auto& node : colours)
    {
        file.words.push_back(ReadColour(*files, path, node));
    }
    const auto read_slots = [&](const YAML::Node& node, const char* key, int lowest, int highest) {
        std::vector<int> slots;
        try
        {
            slots = node.as<std::vector<int>>();
        }
        catch (const YAML::Exception&)
        {
            throw std::runtime_error(where + " has " + key + " that aren't a list of numbers");
        }
        std::set<int> distinct;
        for (const int slot : slots)
        {
            if (slot < lowest || slot > highest || !distinct.insert(slot).second)
            {
                throw std::runtime_error(where + " has " + key + " " + std::to_string(slot) + ": they must be different numbers from " +
                    std::to_string(lowest) + " to " + std::to_string(highest));
            }
        }
        return slots;
    };
    if (const YAML::Node slots = yaml["slots"])
    {
        file.slots = read_slots(slots, "slots", 0, 15);
        if (file.slots.size() != file.words.size())
        {
            throw std::runtime_error(where + " has " + std::to_string(file.words.size()) + " colours for " +
                std::to_string(file.slots.size()) + " slots");
        }
    }
    const YAML::Node own_slots = yaml[std::string(OWN_SLOTS_KEY)];
    const YAML::Node own_colours = yaml[std::string(OWN_COLOURS_KEY)];
    if (!own_slots && !own_colours)
    {
        return file;
    }
    if (!allow_own)
    {
        throw std::runtime_error(where + " has own colours (own_slots, own_colours), which only the palettes of a line drawn with "
            "them can have (docs/assets_format.md, Palettes)");
    }
    if (!own_colours || !own_colours.IsSequence() || own_colours.size() == 0)
    {
        throw std::runtime_error(where + " has own_slots but no own_colours (a list of \"#RRGGBB\" or \"#RRGGBBAA\")");
    }
    std::vector<int> slots;
    if (own_slots)
    {
        slots = read_slots(own_slots, "own_slots", OwnColours::FIRST, OwnColours::LAST);
    }
    else
    {
        for (std::size_t i = 0; i < own_colours.size() && OwnColours::FIRST + static_cast<int>(i) <= OwnColours::LAST; ++i)
        {
            slots.push_back(OwnColours::FIRST + static_cast<int>(i));
        }
    }
    if (slots.size() != own_colours.size())
    {
        throw std::runtime_error(where + " has " + std::to_string(own_colours.size()) + " own colours for " +
            std::to_string(slots.size()) + " own slots (" + std::to_string(OwnColours::FIRST) + " to " +
            std::to_string(OwnColours::LAST) + ")");
    }
    for (std::size_t i = 0; i < slots.size(); ++i)
    {
        file.own.Set(slots[i], ReadOwnColour(*files, path, own_colours[i]));
    }
    return file;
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

PaletteLine AssetSource::ReadPaletteLine(const std::string& name, int first_slot, int last_slot, const char* kind,
    bool allow_own) const
{
    // A palette file's colours go to the slots it lists, which must be first_slot to last_slot (in
    // any order), or to those slots in order if it lists none; its own colours (if allow_own) to
    // theirs
    const std::string path = "graphics/palettes/" + name + ".yaml";
    PaletteFile file = ReadPaletteFile(name, allow_own);
    std::vector<int> slots = file.slots;
    if (slots.empty() && !file.words.empty())
    {
        for (int slot = first_slot; slot <= last_slot; ++slot)
        {
            slots.push_back(slot);
        }
    }
    std::set<int> distinct(slots.begin(), slots.end());
    if (slots.size() != static_cast<std::size_t>(last_slot - first_slot + 1) || distinct.size() != slots.size() ||
        *distinct.begin() != first_slot || *distinct.rbegin() != last_slot)
    {
        throw std::runtime_error(path + " in " + files->GetName() + " is not " + kind + ": its slots must be " +
            std::to_string(first_slot) + " to " + std::to_string(last_slot));
    }
    if (file.words.size() != slots.size())
    {
        throw std::runtime_error(path + " in " + files->GetName() + " has " + std::to_string(file.words.size()) +
            " colours for " + std::to_string(slots.size()) + " slots");
    }
    PaletteLine line;
    for (std::size_t i = 0; i < slots.size(); ++i)
    {
        line.words[static_cast<std::size_t>(slots[i])] = file.words[i];
    }
    line.own = file.own;
    return line;
}

void AssetSource::ReadPaletteSlots(const std::string& name, int first_slot, int last_slot, const char* kind,
    std::array<uint16_t, 16>& palette, bool allow_own) const
{
    // The words alone, into first_slot to last_slot (own colours, if allowed, are checked and no more)
    const PaletteLine line = ReadPaletteLine(name, first_slot, last_slot, kind, allow_own);
    std::copy(line.words.begin() + first_slot, line.words.begin() + last_slot + 1, palette.begin() + first_slot);
}

void AssetSource::OverlayPalette(const std::string& name, int first_slot, int last_slot, const char* kind, PaletteLine& line) const
{
    const PaletteLine read = ReadPaletteLine(name, first_slot, last_slot, kind, true);
    std::copy(read.words.begin() + first_slot, read.words.begin() + last_slot + 1, line.words.begin() + first_slot);
    line.own.Overlay(read.own);
}

AssetSource::RoomPaletteRules AssetSource::ReadRoomPaletteRules() const
{
    // lit_palette: LabrynthLitPal
    // fixed_colours: {0: 0x000, 1: 0xCCC, 15: 0x000}
    const std::string path = "rooms/room_palettes.yaml";
    const std::string where = path + " in " + files->GetName();
    const YAML::Node root = ParseYaml(*files, path);
    if (!root || !root.IsMap())
    {
        throw std::runtime_error(where + " is not a map");
    }
    RequireKeys(root, {"lit_palette", "fixed_colours"}, where);
    RoomPaletteRules rules;
    const YAML::Node lit = root["lit_palette"];
    if (!lit.IsScalar() || lit.Scalar().empty())
    {
        throw std::runtime_error(where + ": lit_palette must be a palette's name");
    }
    rules.lit_palette = lit.Scalar();
    const YAML::Node colours = RequireMap(root, "fixed_colours", where);
    RequireKeys(colours, {"0", "1", "15"}, where + ": fixed_colours");
    for (const std::size_t slot : {std::size_t{0}, std::size_t{1}, std::size_t{15}})
    {
        const int colour = RequireInt(colours, std::to_string(slot), 0, 0xEEE, where + ": fixed_colours");
        if ((colour & 0x111) != 0)
        {
            throw std::runtime_error(where + ": fixed_colours: " + std::to_string(slot) + " isn't a colour (0xBGR, each even)");
        }
        rules.colours[slot] = static_cast<uint16_t>(colour);
    }
    return rules;
}

PaletteLine AssetSource::ReadRoomPalette(const std::string& name) const
{
    // The room's own colours, in slots 2-14. The rest are the same in every room, as SetRoomPal
    // (mapload.asm) sets them.
    PaletteLine palette;
    palette.words = room_palette_rules.colours;
    OverlayPalette(name, 2, 14, "a room palette", palette);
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
        added.frames = ReadTileImages(*files, base, AllowedColours::OWN);
    }
    return out;
}

SoundBank AssetSource::GetSoundBank() const
{
    SoundBank bank;
    // ExportSound combines YM patches and instrument parameters in one document.
    // Every file ExportSound writes is required: a slot whose track or effect is missing would
    // play nothing, with nothing said
    bank.instruments = files->ReadText("sound/instruments.yaml");
    bank.parameters = bank.instruments;
    const auto samples = files->ReadRequired("sound/pcm/samples.yaml");
    bank.samples.assign(samples.begin(), samples.end());
    bank.pcm0 = files->ReadRequired("sound/pcm/pcmbank0.bin");
    bank.pcm1 = files->ReadRequired("sound/pcm/pcmbank1.bin");
    const auto mapping = ParseYaml(*files, "sound/bank_mapping.yaml");
    for (bool sfx : {false, true})
    {
        const char* key = sfx ? "sfx_slots" : "music_slots";
        const auto slots = mapping[key];
        if (!slots || !slots.IsMap())
        {
            throw std::runtime_error("sound/bank_mapping.yaml in " + files->GetName() + " has no " + key);
        }
        for (const auto& entry : slots)
        {
            const int id = entry.first.as<uint8_t>() + (sfx ? 0 : 1);
            const auto name = entry.second.as<std::string>();
            if (id < (sfx ? FIRST_SFX : FIRST_MUSIC) || id > (sfx ? LAST_SFX : LAST_MUSIC) || !IsAssetName(name))
            {
                throw std::runtime_error("Invalid sound slot in sound/bank_mapping.yaml");
            }
            const auto bytes = files->ReadRequired((sfx ? "sound/sfx/" : "sound/music/") + name + ".yaml");
            bank.tracks[id].assign(bytes.begin(), bytes.end());
        }
    }
    return bank;
}

std::optional<ShopRecord> AssetSource::GetShopRecord(uint16_t index) const
{
    if (index >= room_names.size())
    {
        throw std::out_of_range("There is no room " + std::to_string(index) + " in " + files->GetName());
    }
    // dialogue/shops.yaml's record for the room (FindShopForRoom: the table's first), with the
    // special records RunShopSpecialItemScript can find in it (this room's or any room's, in the
    // table's order): their words from +4 (the events' columns), up to a data word
    namespace D = Landstalker::Dialogue;
    const D::DialogueData& data = GetDialogue();
    const auto found = std::find_if(data.shops.cbegin(), data.shops.cend(), [index](const D::Shop& s) { return s.room == index; });
    if (found == data.shops.cend())
    {
        return std::nullopt;
    }
    ShopRecord shop;
    shop.price_modifier = static_cast<uint8_t>(found->item_markup);
    shop.lifestock_price_modifier = static_cast<uint8_t>(found->lifestock_markup);
    shop.on_enter = ShopActionOf(found->on_enter, data);
    shop.on_leave = ShopActionOf(found->on_leave, data);
    shop.on_pickup = ShopActionOf(found->on_pick_up, data);
    shop.on_put_down = ShopActionOf(found->on_put_down, data);
    shop.on_steal = ShopActionOf(found->on_steal, data);
    for (const D::SpecialItem& special : data.special_items)
    {
        if (special.room && *special.room != index)
        {
            continue;
        }
        ShopSpecialItem item;
        item.item = static_cast<uint8_t>(special.item);
        if (special.room)
        {
            item.room = static_cast<uint16_t>(*special.room);
        }
        for (int64_t column = D::PICK_UP_COLUMN;; column += 2)
        {
            const auto at = special.columns.find(column);
            if (at == special.columns.end())
            {
                break;
            }
            if (!at->second.action)
            {
                item.data = at->second.data;
                break;
            }
            item.actions.push_back(ShopActionOf(*at->second.action, data));
        }
        shop.special.push_back(std::move(item));
    }
    return shop;
}

std::optional<std::vector<uint16_t>> AssetSource::GetRoomCharacters(uint16_t index) const
{
    if (index >= room_names.size())
    {
        throw std::out_of_range("There is no room " + std::to_string(index) + " in " + files->GetName());
    }
    // RoomToYaml's characters: [251, 252] (character ids, by dialogue slot)
    const std::string& name = room_names[index];
    const std::string path = "rooms/" + name + ".yaml";
    const YAML::Node yaml = ParseYaml(*files, path);
    const YAML::Node room = yaml.IsMap() ? yaml[name] : YAML::Node();
    if (!room || !room.IsMap())
    {
        throw std::runtime_error(path + " in " + files->GetName() + " has no " + name);
    }
    const std::string where = path + " in " + files->GetName();
    const YAML::Node list = RequireList(room, "characters", where, true);
    if (!list || list.size() == 0)
    {
        return std::nullopt;
    }
    std::vector<uint16_t> characters;
    for (std::size_t i = 0; i < list.size(); ++i)
    {
        const auto character = GetInt(list[i], 0, 0x7FF);
        if (!character)
        {
            throw std::runtime_error(where + ": characters[" + std::to_string(i) + "] must be a number from 0 to 2047");
        }
        characters.push_back(static_cast<uint16_t>(*character));
    }
    return characters;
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
    out.info.name = name;
    // Its music index (g_RoomBGM), into the room music's tracks
    const std::size_t bgm = static_cast<std::size_t>(RequireInt(room, "bgm", 0,
        static_cast<int>(room_music->tracks.size()) - 1, path + " in " + files->GetName() + " (into sound/room_music.yaml's tracks)"));
    out.info.music = room_music->tracks[bgm];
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
    out.tileset = ReadTileImages(*files, tileset_base, AllowedColours::OWN);
    if (out.tileset.width != 8 || out.tileset.height != 8 || (out.tileset.bpp < 4 && out.tileset.own.Empty()))
    {
        throw std::runtime_error(tileset_base + ".yaml in " + files->GetName() + " is not 8x8 4bpp tiles, as a room tileset must be");
    }
    out.animations = ReadTileAnimations(out.info.tileset);
    // Their own colours, one set for the room: drawn on the same layers
    out.own = out.tileset.own;
    for (std::size_t i = 0; i < out.animations.size(); ++i)
    {
        const RoomTileAnimation& animation = out.animations[i];
        const auto check = [&](const OwnColours& other, const std::string& base)
        {
            if (const auto value = animation.frames.own.Conflict(other))
            {
                throw std::runtime_error("graphics/tilesets/" + animation.name + ".png in " + files->GetName() + " gives own colour " +
                    std::to_string(*value) + " another colour than " + base + ".png, which is drawn with it");
            }
        };
        check(out.tileset.own, tileset_base);
        for (std::size_t before = 0; before < i; ++before)
        {
            check(out.animations[before].frames.own, "graphics/tilesets/" + out.animations[before].name);
        }
        out.own.Overlay(animation.frames.own);
    }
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
        out.info.nole_warp_pad = effects->second.nole_warp_pad;
        if (effects->second.palette_animation)
        {
            const RoomPaletteAnimation& effect = *effects->second.palette_animation;
            RoomPaletteAnimation animation = ReadPaletteAnimation(effect.name, effect.slots);
            animation.delay = effect.delay;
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
    ReadRoomTileSwaps(room, out, path + " in " + files->GetName());
    CheckRoomTileSwapScripts(out, path + " in " + files->GetName());
    // The blocks the view leaves out (drawing only), inside the map as its swaps grew it
    if (const auto masks = view_masks.find(index); masks != view_masks.end())
    {
        ViewMaskFiles::Check(out, masks->second, name + " in " + files->GetName());
        out.view_masks = masks->second;
    }
    // Its bit of the rooms visited, its Life Stock's sold flag and its Lantern's: -1 for none
    // (RoomToYaml)
    for (const auto& [key, flag] : { std::pair{"room_visit_flag", &out.info.visit_flag}, std::pair{"lifestock_flag", &out.info.lifestock_flag},
        std::pair{"lantern_flag", &out.info.lantern_flag} })
    {
        const int value = RequireInt(room, key, -1, 0xFFFF, path + " in " + files->GetName());
        if (value >= 0)
        {
            *flag = static_cast<uint16_t>(value);
        }
    }
    if (out.info.lantern_flag)
    {
        // (SetRoomPal writes the same slots from either palette: a lit room keeps those of the room's own
        // colours that the lit palette doesn't give)
        out.lit_palette = out.palette;
        const PaletteLine lit = ReadRoomPalette(room_palette_rules.lit_palette);
        out.lit_palette->words = lit.words;
        out.lit_palette->own.Overlay(lit.own);
    }
    // Whether a big tree here takes the tree warp (BigTreeLocations, RoomToYaml)
    out.info.has_warp_tree = RequireBool(room, "has_warp_tree", path + " in " + files->GetName());
    // Whether it is a shop to the doors (CheckShopEnter, CheckShopExit: the room's own); its
    // ShopScript record is dialogue/shops.yaml's (GetShopRecord), which the shop routines look up
    // by g_OriginalRoom as they run: a shop block of the room's own is refused
    out.info.is_shop = RequireBool(room, "is_shop", path + " in " + files->GetName());
    if (room["shop"])
    {
        throw std::runtime_error(path + " in " + files->GetName() + ": shop isn't a room's: the shops' records are " +
                                 Landstalker::Dialogue::SHOPS_FILE + "'s");
    }
    CheckRoomFlags(out, path + " in " + files->GetName());
    // A room that stands in for another as the story goes on (a variant) has its own warps, then
    // the other room's, its "original" (LoadAllWarps, roomwarps.asm:5-14): GetOriginalRoomNum's,
    // from the table read at open
    const uint16_t original = OriginalRoom(room_transitions, index);
    out.info.original = original;
    // Its chests as the game sets them up as the room loads (_chkChest, loadroomsprites.asm:251-271;
    // LookupChestContents, chestlookup.asm): each entity drawn with the spawn rules' chest sprite
    // (not an item) in room order, its index RoomChestOffsets' byte for GetOriginalRoomNum's room
    // plus the chests set up before it (g_chestCount), as a byte (add.b), and its contents
    // ChestContents' byte there (none past the table's end): from the table the rooms' chests
    // lists make (GetChestTable), so a variant room's chests are its original's
    if (entity_types && spawn_rules && original < chest_table.offsets.size())
    {
        uint8_t set_up = 0;
        for (RoomEntity& entity : out.entities)
        {
            const auto type = entity_types->find(entity.type);
            if (entity.type >= spawn_rules->first_item_type || type == entity_types->end() ||
                type->second.sprite != spawn_rules->chest_sprite)
            {
                continue;
            }
            const auto chest = static_cast<uint8_t>(chest_table.offsets[original] + set_up++);
            entity.chest_index = chest;
            if (chest < chest_table.contents.size())
            {
                entity.chest_found = chest_table.contents[chest];
            }
        }
    }
    out.info.fall_destination = ReadRoomDestination(room, "fall_destination", path + " in " + files->GetName());
    out.info.climb_destination = ReadRoomDestination(room, "climb_destination", path + " in " + files->GetName());
    if (original != index)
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
            // up for GetOriginalRoomNum's room): the variant's own keys, read above so that a bad one
            // is refused all the same, are never used. (In the game's data, several variants have
            // none where their original has one.)
            out.info.fall_destination = ReadRoomDestination(original_room, "fall_destination", original_path + " in " + files->GetName());
            out.info.climb_destination = ReadRoomDestination(original_room, "climb_destination", original_path + " in " + files->GetName());
            // FindShopForRoom looks for g_OriginalRoom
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
    //   Room493: { tile_animation_frame_count: 2 }, Room170: { warp_pad: nole_warp } }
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
        CheckKeys(entry.second, {"tile_animation_frame_count", "palette_animation", "warp_pad"}, room_where);
        if (room_effects.count(index->second))
        {
            throw std::runtime_error(where + " lists " + room + " twice");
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
                    throw std::runtime_error(effect_where + ": slots must be a list of colours (palette line * 16 + colour, 0-63, "
                        "or the room's own ones, 64-254)");
                }
                for (const auto& slot : slots)
                {
                    const auto value = GetInt(slot, 0, OwnColours::LAST);
                    if (!value || std::find(animation.slots.begin(), animation.slots.end(), *value) != animation.slots.end())
                    {
                        throw std::runtime_error(effect_where + ": slots must be different colours, each palette line * 16 + colour (0-63) "
                            "or one of the room's own (64-254)");
                    }
                    // The game's table has the code's colours alone, and goes back into a ROM
                    if (*value >= OwnColours::FIRST && animation.name == LAVA_PALETTE)
                    {
                        throw std::runtime_error(effect_where + ": " + LAVA_PALETTE + " is the game's own table, of the code's colours: "
                            "an animation of own colours (slot " + std::to_string(*value) + ") must have a palette of its own");
                    }
                    animation.slots.push_back(*value);
                }
                animation.delay = RequireInt(node, "frame_delay", 1, 0xFFFF, effect_where);
                effects.palette_animation = std::move(animation);
            }
            else if (key == "warp_pad")
            {
                // The one warp pad transition a room can choose (HandleFloorWarpPad's room test)
                if (!effect.second.IsScalar() || effect.second.Scalar() != "nole_warp")
                {
                    throw std::runtime_error(room_where + ": warp_pad must be nole_warp");
                }
                effects.nole_warp_pad = true;
            }
            else
            {
                throw std::runtime_error(room_where + " has an effect this engine doesn't know: " + key);
            }
        }
    }
}

RoomPaletteAnimation AssetSource::ReadPaletteAnimation(const std::string& name, const std::vector<int>& slots) const
{
    // { steps: [ ["#B40000", "#FC9000"], ... ] }: a colour for each of the animation's slots, a code
    // slot's rounded to the game's colours, an own one's as authored. It isn't a line: no own_slots or
    // own_colours.
    const std::string path = "graphics/palettes/" + name + ".yaml";
    const YAML::Node yaml = ParseYaml(*files, path);
    if (yaml.IsMap() && (yaml[std::string(OWN_SLOTS_KEY)] || yaml[std::string(OWN_COLOURS_KEY)]))
    {
        throw std::runtime_error(path + " in " + files->GetName() + " has own colours (own_slots, own_colours): an animation's "
            "are in its steps, for the slots from 64 up that it writes");
    }
    const YAML::Node list = yaml["steps"];
    if (!list || !list.IsSequence() || list.size() == 0 || list.size() > 0x100)
    {
        throw std::runtime_error(path + " in " + files->GetName() + " has no steps (a list of 1 to 256 lists of colours)");
    }
    RoomPaletteAnimation animation;
    animation.name = name;
    for (const int slot : slots)
    {
        (slot >= OwnColours::FIRST ? animation.own_slots : animation.slots).push_back(slot);
    }
    for (const auto& step : list)
    {
        if (!step.IsSequence() || step.size() != slots.size())
        {
            throw std::runtime_error(path + " in " + files->GetName() + ": each step must have " + std::to_string(slots.size()) +
                " colours, one for each slot its animation writes");
        }
        std::vector<uint16_t> words;
        std::vector<uint32_t> own;
        for (std::size_t i = 0; i < slots.size(); ++i)
        {
            if (slots[i] >= OwnColours::FIRST)
            {
                own.push_back(ReadOwnColour(*files, path, step[i]));
            }
            else
            {
                words.push_back(ReadColour(*files, path, step[i]));
            }
        }
        if (!words.empty())
        {
            animation.steps.push_back(std::move(words));
        }
        if (!own.empty())
        {
            animation.own_steps.push_back(std::move(own));
        }
    }
    return animation;
}

RoomTransitions AssetSource::ReadRoomTransitionTable(ChestTable& chests) const
{
    // RoomToYaml's flags.room_transitions in each room's file, each { flag: 145, on_flag_set: true,
    // destination: Room056, order: 26 }: every entry of the game's RoomTransitionLookup naming the
    // room, in the table's order. on_flag_set true: this room is the entry's room, and destination
    // its variant; false: this room is the variant, and destination the room it stands in for. An
    // entry is in both its rooms' files (in one only if they're the same room), with its place in
    // the table, order: merged by it, the lists give the table back exactly.
    struct Found
    {
        RoomTransition entry;
        bool from_room = false;    // Seen in its room's file
        bool from_variant = false; // In its variant's
        std::string where;         // Where first seen
    };
    std::map<int, Found> found;
    for (std::size_t index = 0; index < room_names.size(); ++index)
    {
        const std::string& name = room_names[index];
        const std::string path = "rooms/" + name + ".yaml";
        const std::string file = path + " in " + files->GetName();
        // Its flags.room_transitions alone, found by the lines' indentation (FindYamlBlock): the
        // whole file parsed takes a good half second for all the rooms, this a tenth of it. A file
        // not in the plain form RoomToYaml writes (or whose block doesn't parse) is parsed whole.
        const std::string text = files->ReadText(path);
        // (A function, as assigning a YAML::Node assigns to the node it refers to.) A key of the
        // room's (key) or of its flags (flags: true)
        const auto read_key = [&](const std::string& key, bool flags) -> YAML::Node
        {
            const std::vector<std::string> block_path = flags ? std::vector<std::string>{name, "flags", key}
                                                              : std::vector<std::string>{name, key};
            if (const auto block = FindYamlBlock(text, block_path))
            {
                try
                {
                    const YAML::Node entry = YAML::Load(*block);
                    if (entry.IsMap() && entry[key])
                    {
                        return entry[key];
                    }
                }
                catch (const YAML::Exception&)
                {
                }
            }
            const YAML::Node yaml = ParseYamlText(text, *files, path);
            const YAML::Node room = yaml.IsMap() ? yaml[name] : YAML::Node();
            if (!room || !room.IsMap())
            {
                throw std::runtime_error(file + " has no " + name);
            }
            if (!flags)
            {
                return room[key];
            }
            const YAML::Node room_flags = room["flags"];
            return room_flags && room_flags.IsMap() ? room_flags[key] : YAML::Node();
        };
        // Its chests (RoomToYaml's chests and no_chests_flag, both required): the table as
        // Chests::GetData lays it out for the ROM, which LookupChestContents reads. A room with the
        // flag has offset 0 and adds nothing; any other starts where the lists so far end, as a byte.
        {
            const YAML::Node no_chests = read_key("no_chests_flag", false);
            const YAML::Node room_chests = read_key("chests", false);
            if (!no_chests || !room_chests)
            {
                throw std::runtime_error(file + ": no_chests_flag and chests are required");
            }
            YAML::Node holder;
            holder["no_chests_flag"] = no_chests;
            const bool flagged = RequireBool(holder, "no_chests_flag", file);
            if (!room_chests.IsSequence())
            {
                throw std::runtime_error(file + ": chests must be a list ([] for none)");
            }
            if (flagged && room_chests.size() != 0)
            {
                throw std::runtime_error(file + ": a room with no_chests_flag has no chests");
            }
            chests.offsets.push_back(flagged ? 0 : static_cast<uint8_t>(chests.contents.size()));
            chests.counts.push_back(room_chests.size());
            for (std::size_t i = 0; i < room_chests.size(); ++i)
            {
                YAML::Node item;
                item["chest"] = room_chests[i];
                chests.contents.push_back(static_cast<uint8_t>(RequireInt(item, "chest", 0, 0xFF, file + ": chests[" + std::to_string(i) + "]")));
            }
        }
        const YAML::Node list = read_key("room_transitions", true);
        // Required, as RoomToYaml writes it ([] for none), so that each file says what the room takes
        // part in
        if (!list || !list.IsSequence())
        {
            throw std::runtime_error(file + ": flags.room_transitions must be a list ([] for none)");
        }
        std::optional<int> last;
        for (std::size_t i = 0; i < list.size(); ++i)
        {
            const YAML::Node entry = list[i];
            const std::string context = file + ": flags.room_transitions[" + std::to_string(i) + "]";
            if (!entry.IsMap())
            {
                throw std::runtime_error(context + " must be a map");
            }
            RequireKeys(entry, {"flag", "on_flag_set", "destination", "order"}, context);
            // flag: byte * 8 + bit of g_Flags (a byte offset of 0-255, as the table's byte holds it);
            // checked against the state's flags with it (ReadGameState)
            const auto flag = static_cast<uint16_t>(RequireInt(entry, "flag", 0, 0x7FF, context));
            const bool on_flag_set = RequireBool(entry, "on_flag_set", context);
            const YAML::Node destination = entry["destination"];
            const auto other = destination.IsScalar() ? std::find(room_names.begin(), room_names.end(), destination.Scalar())
                                                      : room_names.end();
            if (other == room_names.end())
            {
                throw std::runtime_error(context + ".destination must be a room in rooms/rooms.yaml");
            }
            const int order = RequireInt(entry, "order", 0, 0xFFFF, context);
            if (last && order <= *last)
            {
                throw std::runtime_error(context + ".order, " + std::to_string(order) + ", isn't past the one before it, " +
                    std::to_string(*last) + ": the list must be in the table's order");
            }
            last = order;
            const auto here = static_cast<uint16_t>(index);
            const auto there = static_cast<uint16_t>(other - room_names.begin());
            const RoomTransition transition{on_flag_set ? here : there, on_flag_set ? there : here, flag};
            const auto [at, added] = found.try_emplace(order, Found{transition, false, false, context});
            Found& seen = at->second;
            if (seen.entry != transition)
            {
                throw std::runtime_error(context + " (order " + std::to_string(order) + ") isn't the entry " + seen.where +
                    " gives that order: " + room_names[seen.entry.room] + " to " + room_names[seen.entry.variant] + " on flag " +
                    std::to_string(seen.entry.flag));
            }
            if (!on_flag_set && transition.room == transition.variant)
            {
                throw std::runtime_error(context + ": an entry whose destination is its own room is written once, with "
                    "on_flag_set: true");
            }
            bool& side = on_flag_set ? seen.from_room : seen.from_variant;
            if (side)
            {
                throw std::runtime_error(context + " (order " + std::to_string(order) + ") is " + seen.where + "'s entry again");
            }
            side = true;
        }
    }
    RoomTransitions table;
    table.reserve(found.size());
    for (const auto& [order, seen] : found)
    {
        // Each in both its rooms' files, so that either file says all of what the room takes part in
        if (!seen.from_room || (!seen.from_variant && seen.entry.room != seen.entry.variant))
        {
            const uint16_t missing = seen.from_room ? seen.entry.variant : seen.entry.room;
            throw std::runtime_error(seen.where + " (order " + std::to_string(order) + ") isn't in rooms/" + room_names[missing] +
                ".yaml's flags.room_transitions too");
        }
        // Each entry's place in the table, 0 to the count less one, as liblandstalker writes them and
        // its import checks them (it keeps each entry where it stands): so a ROM made from the
        // archive has the table in this order
        if (order != static_cast<int>(table.size()))
        {
            throw std::runtime_error(seen.where + " (order " + std::to_string(order) + "): the orders must be each entry's place "
                "in the table, 0 to " + std::to_string(found.size() - 1) + ", but no entry is order " + std::to_string(table.size()));
        }
        table.push_back(seen.entry);
    }
    return table;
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

    // (CB11) frame_pieces: each frame's VDP pieces (derived: liblandstalker writes them from the frames)
    const YAML::Node pieces = (*sprite)["frame_pieces"];
    if (!pieces || !pieces.IsSequence() || pieces.size() != static_cast<std::size_t>(frame_count))
    {
        throw std::runtime_error(where + ": frame_pieces must list each of the " + std::to_string(frame_count) +
            " frames' pieces");
    }
    for (const auto& piece : pieces)
    {
        const auto count = GetInt(piece, 0, 0xFF);
        if (!count)
        {
            throw std::runtime_error(where + ": frame_pieces holds a count that isn't a number from 0 to 255");
        }
        out.pieces.push_back(static_cast<uint8_t>(*count));
    }
    // compressed_frames: the frames whose tiles the game keeps compressed
    const YAML::Node compressed = (*sprite)["compressed_frames"];
    if (!compressed || !compressed.IsSequence())
    {
        throw std::runtime_error(where + ": compressed_frames must be a list of frames");
    }
    for (const auto& frame : compressed)
    {
        const auto index = GetInt(frame, 0, frame_count - 1);
        if (!index)
        {
            throw std::runtime_error(where + ": compressed_frames has a frame that isn't a number from 0 to " + std::to_string(frame_count - 1));
        }
        out.compressed_frames.insert(static_cast<uint16_t>(*index));
    }

    try
    {
        std::optional<std::string> colours;
        if (const YAML::Node key = grid["colours"])
        {
            colours = key.IsScalar() ? key.Scalar() : std::string("(a list or map)");
        }
        const ImagePixels image(*files, png_path, colours, grid_where, AllowedColours::RGB);
        const std::size_t width = static_cast<std::size_t>(columns) * out.frame_width;
        const std::size_t height = static_cast<std::size_t>(rows) * out.frame_height;
        if (image.GetWidth() != width || image.GetHeight() != height)
        {
            throw std::runtime_error(png_path + " in " + files->GetName() + " is " + std::to_string(image.GetWidth()) + "x" +
                std::to_string(image.GetHeight()) + ", not " + std::to_string(width) + "x" + std::to_string(height) + " (" +
                std::to_string(columns) + "x" + std::to_string(rows) + " cells of " + std::to_string(out.frame_width) + "x" +
                std::to_string(out.frame_height) + ", as sheet.yaml says)");
        }
        out.colours = image.GetColours();
        out.frames.reserve(frame_count);
        for (int k = 0; k < frame_count; ++k)
        {
            ImagePixels::Cell cell = image.GetCell(static_cast<std::size_t>(k % columns) * out.frame_width,
                static_cast<std::size_t>(k / columns) * out.frame_height, out.frame_width, out.frame_height, 16, "", out.own);
            out.frames.push_back(std::move(cell.values));
            if (out.colours == ImageColours::RGB)
            {
                out.rgba.push_back(std::move(cell.rgba));
            }
        }
    }
    catch (const std::exception& e)
    {
        // The game reads how many frames there are, and all the above: a picture that can't be drawn
        // mustn't change what it does (an entity without its sheet isn't listed, and a ROM built from
        // the same files keeps its own sprite), so the sprite is there and nothing of it is seen
        out.picture_error = e.what();
        out.colours = ImageColours::SLOTS;
        out.own = {};
        out.rgba.clear();
        out.frames.assign(static_cast<std::size_t>(frame_count), {});
    }
    return out;
}

PaletteLine AssetSource::GetPlayerPalette(uint16_t sword, uint16_t armour) const
{
    // UpdateEquipPal: the colour pair of the first entry of the list holding the item
    const EquipmentRules& rules = GetEquipmentRules();
    const auto pair = [&](const std::vector<uint16_t>& items, uint16_t item, const char* key)
    {
        const auto found = std::find(items.begin(), items.end(), item);
        if (found == items.end())
        {
            throw std::runtime_error("entities/equipment.yaml in " + files->GetName() + ": " + key + " doesn't hold item " +
                std::to_string(item) + ", so it has no colours");
        }
        return std::to_string(found - items.begin());
    };
    PaletteLine palette;
    OverlayPalette("DefaultPlayerPal", 0, 15, "the player's palette", palette);
    OverlayPalette("ArmourPalSwaps_" + pair(rules.armour_palette_items, armour, "armour_palette_items"), 11, 12,
        "an armour palette", palette);
    OverlayPalette("SwordPalSwaps_" + pair(rules.sword_palette_items, sword, "sword_palette_items"), 13, 14,
        "a sword palette", palette);
    palette.words[0] = 0; // Transparent
    return palette;
}

const EquipmentRules& AssetSource::GetEquipmentRules() const
{
    if (!equipment_rules)
    {
        throw std::runtime_error(equipment_error);
    }
    return *equipment_rules;
}

const Landstalker::ItemUse::ItemUseData& AssetSource::GetItemUse() const
{
    if (!item_use)
    {
        throw std::runtime_error(item_use_error);
    }
    return *item_use;
}

std::shared_ptr<const Landstalker::ItemUse::ItemUseData> GameItemUse(const std::shared_ptr<const AssetSource>& assets)
{
    if (!assets->GetItemUseError().empty())
    {
        throw std::runtime_error("No game can be played from " + assets->GetDescription() + ": " + assets->GetItemUseError());
    }
    return std::shared_ptr<const Landstalker::ItemUse::ItemUseData>(assets, &assets->GetItemUse());
}

std::shared_ptr<const Landstalker::Dialogue::DialogueData> GameDialogue(const std::shared_ptr<const AssetSource>& assets)
{
    if (!assets->GetDialogueError().empty())
    {
        throw std::runtime_error("No game can be played from " + assets->GetDescription() + ": " + assets->GetDialogueError());
    }
    return std::shared_ptr<const Landstalker::Dialogue::DialogueData>(assets, &assets->GetDialogue());
}

const RoomAct::RoomActionList& AssetSource::GetRoomActions() const
{
    if (!room_actions)
    {
        throw std::runtime_error(room_actions_error);
    }
    return *room_actions;
}

const RoomMusic& AssetSource::GetRoomMusic() const
{
    if (!room_music)
    {
        throw std::runtime_error(rooms_error);
    }
    return *room_music;
}

RoomMusic AssetSource::ReadRoomMusic() const
{
    // RoomData::GetRoomMusicYaml, every key required: { tracks: [0x25, 0x03, ...], tree_warp_track: 0x1D,
    // silent_while_flag: 0x13B, swaps: [{track: 0x23, flag: 0x015, plays: 0x24}, {...}] }. Its flags
    // are checked against the game state's (ReadGameState).
    const std::string path = "sound/room_music.yaml";
    const std::string where = path + " in " + files->GetName();
    const YAML::Node root = ParseYaml(*files, path);
    if (!root.IsMap() || root.size() == 0)
    {
        throw std::runtime_error(where + " has no room music");
    }
    RequireKeys(root, {"tracks", "tree_warp_track", "silent_while_flag", "swaps"}, where);
    const auto track = [&](const YAML::Node& node, const std::string& what)
    {
        const auto value = GetInt(node, 0, 0xFF);
        if (!value || !ArchiveRules::IsRoomMusicTrack(*value))
        {
            throw std::runtime_error(where + ": " + what + " must be " + ArchiveRules::RoomMusicTrackRule());
        }
        return static_cast<uint8_t>(*value);
    };
    RoomMusic music;
    const YAML::Node tracks = RequireList(root, "tracks", where);
    if (tracks.size() == 0)
    {
        throw std::runtime_error(where + ": tracks must list a track for each room music index");
    }
    for (std::size_t i = 0; i < tracks.size(); ++i)
    {
        music.tracks.push_back(track(tracks[i], "tracks' entry " + std::to_string(i)));
    }
    music.tree_warp_track = track(root["tree_warp_track"], "tree_warp_track");
    music.silent_while_flag = static_cast<uint16_t>(RequireInt(root, "silent_while_flag", 0, 0xFFFF, where));
    // Both of the code's, in its order
    const YAML::Node swaps = RequireList(root, "swaps", where);
    if (swaps.size() != music.swaps.size())
    {
        throw std::runtime_error(where + ": swaps must list " + std::to_string(music.swaps.size()) + " swaps, as LoadRoomMusic has");
    }
    for (std::size_t i = 0; i < music.swaps.size(); ++i)
    {
        const YAML::Node swap = swaps[i];
        const std::string swap_where = where + ": swaps[" + std::to_string(i) + "]";
        if (!swap.IsMap())
        {
            throw std::runtime_error(swap_where + " is not a map");
        }
        RequireKeys(swap, {"track", "flag", "plays"}, swap_where);
        // The track it compares with is any byte (a track no room plays is never swapped)
        music.swaps[i].track = static_cast<uint8_t>(RequireInt(swap, "track", 0, 0xFF, swap_where));
        music.swaps[i].flag = static_cast<uint16_t>(RequireInt(swap, "flag", 0, 0xFFFF, swap_where));
        music.swaps[i].plays = track(swap["plays"], "swaps[" + std::to_string(i) + "].plays");
    }
    return music;
}

const GameStateRules& AssetSource::GetGameStateRules() const
{
    if (!state_rules)
    {
        throw std::runtime_error(state_error);
    }
    return *state_rules;
}

const Landstalker::Cutscenes::CutsceneSet& AssetSource::GetCutscenes() const
{
    if (!cutscenes)
    {
        throw std::runtime_error(cutscenes_error);
    }
    return *cutscenes;
}

const Landstalker::Dialogue::DialogueData& AssetSource::GetDialogue() const
{
    if (!dialogue)
    {
        throw std::runtime_error(dialogue_error);
    }
    return *dialogue;
}

const NewGameRules& AssetSource::GetNewGameRules() const
{
    if (!new_game)
    {
        throw std::runtime_error(state_error);
    }
    return *new_game;
}

const FlagNames& AssetSource::GetFlagNames() const
{
    if (!state_rules)
    {
        throw std::runtime_error(state_error);
    }
    return flag_names;
}

void AssetSource::CheckRoomFlags(const RoomGraphics& room, const std::string& where) const
{
    // Only against a state that could be read: without one, nothing reads the flags
    if (!state_rules)
    {
        return;
    }
    const auto check = [&](std::optional<uint16_t> flag, uint16_t count, const std::string& what, const char* kind)
    {
        if (flag && *flag >= count)
        {
            throw std::runtime_error(where + ": " + what + " " + std::to_string(*flag) + " is past state/state.yaml's " +
                std::to_string(count) + " " + kind);
        }
    };
    check(room.info.visit_flag, state_rules->rooms_visited, "room_visit_flag", "rooms_visited");
    check(room.info.lifestock_flag, state_rules->flags, "lifestock_flag", "flags");
    check(room.info.lantern_flag, state_rules->flags, "lantern_flag", "flags");
    const auto& flags = room.entity_flags;
    for (const auto& entry : flags.visibility)
    {
        check(entry.flag, state_rules->flags, "flags.entity_visibility's flag", "flags");
    }
    for (const auto& entry : flags.one_time_events)
    {
        check(entry.on_flag, state_rules->flags, "flags.one_time_events' on_flag", "flags");
        check(entry.off_flag, state_rules->flags, "flags.one_time_events' off_flag", "flags");
    }
    for (const auto& [list, what] : { std::pair{&flags.multiple_entity_hides, "flags.multiple_entity_hides' flag"},
        std::pair{&flags.locked_doors, "flags.locked_doors' flag"}, std::pair{&flags.permanent_switches, "flags.permanent_switches' flag"} })
    {
        for (const auto& entry : *list)
        {
            check(entry.flag, state_rules->flags, what, "flags");
        }
    }
    for (const uint16_t flag : flags.sacred_trees)
    {
        check(flag, state_rules->flags, "flags.sacred_trees' flag", "flags");
    }
    for (const auto& [list, what] : { std::pair{&room.tile_swap_flags.normal, "flags.tileswaps' flag"},
        std::pair{&room.tile_swap_flags.locked_doors, "flags.locked_door_tileswaps' flag"} })
    {
        for (const auto& entry : *list)
        {
            check(entry.flag, state_rules->flags, what, "flags");
        }
    }
    if (const auto& tree_warp = room.tile_swap_flags.tree_warp)
    {
        // It tests the flag and the next (CheckTreeWarpFlags)
        check(static_cast<uint16_t>(tree_warp->flag + 1), state_rules->flags, "flags.tree_warps' flag + 1", "flags");
        check(tree_warp->gate_flag, state_rules->flags, "rooms/tile_swaps.yaml's tree_warp gate_flag", "flags");
    }
}

void AssetSource::CheckBehaviourFlags() const
{
    // Only against a state that could be read, with the scripts: without either, nothing runs them
    if (!state_rules || !behaviours)
    {
        return;
    }
    // LoadFlagCmdArgs (SB:1764-1770): the byte after the command byte and the bit mod 8. The game
    // would read or write RAM past its flags (the inventory, the chests opened, the rooms visited)
    // for a flag past them: refused, never wrapped.
    const BehaviourProgram& program = behaviours->program;
    for (uint32_t offset = 0; offset < program.GetSize(); ++offset)
    {
        if (!program.IsRecordStart(offset))
        {
            continue;
        }
        const BehaviourProgram::Command* command = program.GetCommand(program.GetByte(offset));
        if (!command || (command->name != "SetFlag" && command->name != "ClearFlag" && command->name != "WaitForFlagSet" &&
                         command->name != "WaitForFlagClear"))
        {
            continue;
        }
        const int flag = program.GetByte(offset + 1) * 8 + (program.GetByte(offset + 2) & 7);
        if (flag >= state_rules->flags)
        {
            throw std::runtime_error("entities/behaviours/: " + program.Describe(offset) + " names flag " + std::to_string(flag) +
                ", past state/state.yaml's " + std::to_string(state_rules->flags) + " flags");
        }
    }
}

void AssetSource::CheckRoomTileSwapScripts(const RoomGraphics& room, const std::string& where) const
{
    // Only with the scripts: without them nothing runs them
    if (!behaviours)
    {
        return;
    }
    // EB_TriggerTileSwap (SB:2035-2042) passes BehavParam << 3 (a byte) to DoTileSwap, whose
    // LoadTileSwap (mapflagchanges.asm:130-151) looks for the room's swap with byte $E that less 8:
    // trigger (param - 1) & 31. With none the game hangs (it beeps for ever): refused, for each of
    // the room's entities' scripts, every record of it.
    const BehaviourProgram& program = behaviours->program;
    for (std::size_t i = 0; i < room.entities.size(); ++i)
    {
        const uint16_t script = room.entities[i].behaviour;
        if (script >= program.GetScriptCount())
        {
            continue;
        }
        const uint32_t start = program.GetScriptStart(script);
        const uint32_t end = start + static_cast<uint32_t>(program.GetScriptSize(script));
        for (uint32_t offset = start; offset < end; ++offset)
        {
            const BehaviourProgram::Command* command = program.IsRecordStart(offset) ? program.GetCommand(program.GetByte(offset)) : nullptr;
            if (!command || command->name != "TriggerTileSwap")
            {
                continue;
            }
            const auto trigger = static_cast<uint8_t>((static_cast<uint8_t>(program.GetByte(offset + 1) << 3) - 8) >> 3 & 0x1F);
            if (!std::any_of(room.tile_swaps.begin(), room.tile_swaps.end(), [trigger](const RoomTileSwap& swap) { return swap.trigger == trigger; }))
            {
                throw std::runtime_error(where + ": entities[" + std::to_string(i) + "] runs " + program.Describe(offset) +
                    ", which applies tile swap " + std::to_string(trigger) + ": the room hasn't one (the game would hang there)");
            }
        }
    }
}

void AssetSource::ReadTileSwapRules()
{
    // { tree_warp: { gate_flag: 0x127, trigger: 0 }, clears_pending_block_copies: true }
    const std::string path = "rooms/tile_swaps.yaml";
    const std::string where = path + " in " + files->GetName();
    const YAML::Node root = ParseYaml(*files, path);
    if (!root.IsMap())
    {
        throw std::runtime_error(where + " has no tile swap rules");
    }
    RequireKeys(root, {"tree_warp", "clears_pending_block_copies"}, where);
    const YAML::Node tree_warp = RequireMap(root, "tree_warp", where);
    RequireKeys(tree_warp, {"gate_flag", "trigger"}, where + ": tree_warp");
    TileSwapRules rules;
    // A flag as the code's operand names it (TestFlag: a byte of g_Flags and a bit)
    rules.tree_warp_gate_flag = static_cast<uint16_t>(RequireInt(tree_warp, "gate_flag", 0, 0x7FF, where + ": tree_warp"));
    rules.tree_warp_trigger = static_cast<uint8_t>(RequireInt(tree_warp, "trigger", 0, 0x1F, where + ": tree_warp"));
    // FIX_TS_GLITCH (DoTileSwap, spriterender.asm:1096-1119): whether the game zeroes
    // g_PendingBlockCopies while it queues a swap's blocks, so that an HBlank in the middle of it
    // sends nothing, rather than the copies queued before and then, a frame later, stale entries
    // (docs/assets_format.md). The engine draws the map as it is, with no queue
    rules.clears_pending_block_copies = RequireBool(root, "clears_pending_block_copies", where);
    tile_swap_rules = rules;
}

void AssetSource::ReadRoomTileSwaps(const YAML::Node& room, RoomGraphics& out, const std::string& where) const
{
    // RoomToYaml's tileswaps: each {trigger: 0, active: true, map: {src_x, src_y, dst_x, dst_y, width,
    // height}, heightmap: {...}, mode: 2}, as liblandstalker's TileSwap holds the game's TileSwaps
    // entry (mapflagchanges.asm): the map's cells as the entry has them, the heightmap's 12 less
    // (the heightmap's first cell, RoomMap::HEIGHTMAP_OFFSET), the sizes 1 more (dbf counts). An
    // inactive one isn't in the game's table. Each byte is one the game sign-extends (ext.w:
    // GetMapOffsets and GetHeightmapCoordOffset, spriterender.asm:1364-1385; the sizes,
    // mapflagchanges.asm:105-108 and 119-122), so a cell is 0-$7F and a size 1-$80. The game's
    // buffers are 74 cells square (ram.inc:2106-2108), and a copy past them would run on into the
    // buffer's next row; the engine's map space is as wide as its maps (left up to $3F, 64 cells),
    // so there it copies cells of that space, which GrowMapForTileSwaps makes room for.
    constexpr int MAX_CELL = 0x7F;
    constexpr int MAX_SIZE = 0x80;
    const YAML::Node swaps = RequireList(room, "tileswaps", where);
    for (std::size_t i = 0; i < swaps.size(); ++i)
    {
        const YAML::Node entry = swaps[i];
        const std::string context = where + ": tileswaps[" + std::to_string(i) + "]";
        if (!entry.IsMap())
        {
            throw std::runtime_error(context + " is not a map");
        }
        RequireKeys(entry, {"trigger", "active", "map", "heightmap", "mode"}, context);
        RoomTileSwap swap;
        swap.trigger = static_cast<uint8_t>(RequireInt(entry, "trigger", 0, 0x1F, context));
        swap.mode = static_cast<RoomTileSwap::Mode>(RequireInt(entry, "mode", 0, 2, context));
        for (const auto& [key, copy, offset] : { std::tuple{"map", &swap.map, 0}, std::tuple{"heightmap", &swap.heightmap,
            static_cast<int>(RoomMap::HEIGHTMAP_OFFSET)} })
        {
            const YAML::Node node = RequireMap(entry, key, context);
            const std::string copy_context = context + "." + key;
            RequireKeys(node, {"src_x", "src_y", "dst_x", "dst_y", "width", "height"}, copy_context);
            copy->src_x = RequireInt(node, "src_x", 0, MAX_CELL - offset, copy_context) + offset;
            copy->src_y = RequireInt(node, "src_y", 0, MAX_CELL - offset, copy_context) + offset;
            copy->dst_x = RequireInt(node, "dst_x", 0, MAX_CELL - offset, copy_context) + offset;
            copy->dst_y = RequireInt(node, "dst_y", 0, MAX_CELL - offset, copy_context) + offset;
            copy->width = RequireInt(node, "width", 1, MAX_SIZE, copy_context);
            copy->height = RequireInt(node, "height", 1, MAX_SIZE, copy_context);
        }
        if (RequireBool(entry, "active", context))
        {
            out.tile_swaps.push_back(swap);
        }
    }

    // The flags' tables (RoomToYaml): tileswaps and locked_door_tileswaps, each {flag, always,
    // tileswap_index}: liblandstalker's index, the entry's byte 3 >> 3, plus 1. The game applies the
    // swap whose trigger is ((byte 3 & $78) >> 3) - 1 (CheckForGraphicSwapFlags' andi.b #$78, then
    // LoadTileSwap's subi.b #$08). tree_warps: [{flag, destination}], the room's one entry.
    const YAML::Node flags = RequireMap(room, "flags", where);
    const auto check_trigger = [&](uint8_t trigger, const std::string& context)
    {
        if (!FindTileSwap(out.tile_swaps, trigger))
        {
            throw std::runtime_error(context + " applies tile swap " + std::to_string(trigger) +
                ", which the room hasn't (the game would hang as the room loads)");
        }
    };
    for (const auto& [key, table] : { std::pair{"tileswaps", &out.tile_swap_flags.normal},
        std::pair{"locked_door_tileswaps", &out.tile_swap_flags.locked_doors} })
    {
        const YAML::Node list = RequireList(flags, key, where + ": flags");
        for (std::size_t i = 0; i < list.size(); ++i)
        {
            const YAML::Node entry = list[i];
            const std::string context = where + ": flags." + key + "[" + std::to_string(i) + "]";
            if (!entry.IsMap())
            {
                throw std::runtime_error(context + " is not a map");
            }
            RequireKeys(entry, {"flag", "always", "tileswap_index"}, context);
            RoomTileSwapFlags::Entry added;
            if (!RequireBool(entry, "always", context))
            {
                added.flag = static_cast<uint16_t>(RequireInt(entry, "flag", 0, 0x7FF, context));
            }
            const int index = RequireInt(entry, "tileswap_index", 1, 32, context) - 1;
            added.trigger = static_cast<uint8_t>((((index & 0x0F) << 3) - 8) >> 3 & 0x1F);
            check_trigger(added.trigger, context);
            table->push_back(added);
        }
    }
    const YAML::Node tree_warps = RequireList(flags, "tree_warps", where + ": flags");
    if (tree_warps.size() > 1)
    {
        throw std::runtime_error(where + ": flags.tree_warps has more than one entry");
    }
    if (tree_warps.size() == 1)
    {
        const std::string context = where + ": flags.tree_warps[0]";
        const YAML::Node entry = tree_warps[0];
        if (!entry.IsMap())
        {
            throw std::runtime_error(context + " is not a map");
        }
        RequireKeys(entry, {"flag", "destination"}, context);
        RoomTileSwapFlags::TreeWarp tree_warp;
        tree_warp.flag = static_cast<uint16_t>(RequireInt(entry, "flag", 0, 0x7FE, context));
        if (tree_warp.flag & 1)
        {
            throw std::runtime_error(context + ": flag must be even (the game tests it and the next, in one byte)");
        }
        tree_warp.gate_flag = tile_swap_rules->tree_warp_gate_flag;
        tree_warp.trigger = tile_swap_rules->tree_warp_trigger;
        check_trigger(tree_warp.trigger, context);
        out.tile_swap_flags.tree_warp = tree_warp;
    }
    try
    {
        GrowMapForTileSwaps(out.map, out.tile_swaps);
    }
    catch (const std::exception& e)
    {
        throw std::runtime_error(where + ": " + e.what());
    }
}

void AssetSource::ReadGameState()
{
    // RoomData::GetGameStateRulesYaml, every key required: { flags: 512, inventory_items: 64,
    // chests: 512, rooms_visited: 800, room_load: { scratch_flags: 0x01, duel_flag: 0x02F, pockets:
    // { flag: 0x01C, form: 0x0141, sprite_type: 0x7A, revert_rooms: [Room630, Room638, Room454],
    // revert_form: 0x0000, revert_anim_flags: 0x00, revert_locks_and: 0xF8 } },
    // gold_limit: 0xFFFF, sword_charge_full: 0x3200, life_stock: { item: 62, max_health_gain: 0x100,
    // health_gain: 0x100 }, hud_item: 0, debug_mode_enable: 0xFFFF }
    const std::string state_path = "state/state.yaml";
    const std::string state_where = state_path + " in " + files->GetName();
    const YAML::Node state = ParseYaml(*files, state_path);
    if (!state.IsMap() || state.size() == 0)
    {
        throw std::runtime_error(state_where + " has no game state");
    }
    RequireKeys(state, {"flags", "inventory_items", "chests", "rooms_visited", "room_load", "gold_limit", "sword_charge_full",
        "life_stock", "hud_item", "debug_mode_enable"}, state_where);
    GameStateRules rules;
    // The bit blocks are whole bytes (as the game saves them), and there is at least one of each
    const auto bits = [&](const char* key)
    {
        const int value = RequireInt(state, key, 8, 0xFFF8, state_where);
        if (value % 8 != 0)
        {
            throw std::runtime_error(state_where + ": " + key + " must be a multiple of 8 (whole bytes)");
        }
        return static_cast<uint16_t>(value);
    };
    rules.flags = bits("flags");
    rules.inventory_items = static_cast<uint16_t>(RequireInt(state, "inventory_items", 1, MAX_ITEM_ID + 1, state_where));
    rules.chests = bits("chests");
    rules.rooms_visited = bits("rooms_visited");
    const YAML::Node load = RequireMap(state, "room_load", state_where);
    RequireKeys(load, {"scratch_flags", "duel_flag", "pockets"}, state_where + ": room_load");
    rules.scratch_flag_byte = static_cast<uint16_t>(RequireInt(load, "scratch_flags", 0, rules.flags / 8 - 1, state_where + ": room_load"));
    rules.duel_flag = static_cast<uint16_t>(RequireInt(load, "duel_flag", 0, rules.flags - 1, state_where + ": room_load"));
    // CheckPocketsTransform's rule: its flag one of the flags, its rooms by name (any number: the
    // engine's data), the words and bytes within their operands
    const std::string pockets_where = state_where + ": room_load: pockets";
    const YAML::Node pockets = RequireMap(load, "pockets", state_where + ": room_load");
    RequireKeys(pockets, {"flag", "form", "sprite_type", "revert_rooms", "revert_form", "revert_anim_flags", "revert_locks_and"},
        pockets_where);
    auto& p = rules.pockets;
    p.flag = static_cast<uint16_t>(RequireInt(pockets, "flag", 0, rules.flags - 1, pockets_where));
    p.form = static_cast<uint16_t>(RequireInt(pockets, "form", 0, 0xFFFF, pockets_where));
    p.sprite_type = static_cast<uint8_t>(RequireInt(pockets, "sprite_type", 0, 0xFF, pockets_where));
    for (const auto& name : RequireList(pockets, "revert_rooms", pockets_where))
    {
        const auto found = name.IsScalar() ? std::find(room_names.begin(), room_names.end(), name.Scalar()) : room_names.end();
        if (found == room_names.end())
        {
            throw std::runtime_error(pockets_where + ": revert_rooms must name rooms of rooms/rooms.yaml" +
                (rooms_error.empty() ? std::string() : " (which couldn't be read: " + rooms_error + ")"));
        }
        p.revert_rooms.push_back(static_cast<uint16_t>(found - room_names.begin()));
    }
    p.revert_form = static_cast<uint16_t>(RequireInt(pockets, "revert_form", 0, 0xFFFF, pockets_where));
    p.revert_anim_flags = static_cast<uint8_t>(RequireInt(pockets, "revert_anim_flags", 0, 0xFF, pockets_where));
    p.revert_locks_and = static_cast<uint8_t>(RequireInt(pockets, "revert_locks_and", 0, 0xFF, pockets_where));
    rules.gold_limit = static_cast<uint16_t>(RequireInt(state, "gold_limit", 0, 0xFFFF, state_where));
    rules.sword_charge_full = static_cast<uint16_t>(RequireInt(state, "sword_charge_full", 0, 0xFFFF, state_where));
    const YAML::Node life_stock = RequireMap(state, "life_stock", state_where);
    RequireKeys(life_stock, {"item", "max_health_gain", "health_gain"}, state_where + ": life_stock");
    rules.life_stock_item = static_cast<uint8_t>(RequireInt(life_stock, "item", 0, rules.inventory_items - 1, state_where + ": life_stock"));
    rules.life_stock_max_health_gain = static_cast<uint16_t>(RequireInt(life_stock, "max_health_gain", 0, 0xFFFF, state_where + ": life_stock"));
    rules.life_stock_health_gain = static_cast<uint16_t>(RequireInt(life_stock, "health_gain", 0, 0xFFFF, state_where + ": life_stock"));
    rules.hud_item = static_cast<uint16_t>(RequireInt(state, "hud_item", 0, rules.inventory_items - 1, state_where));
    rules.debug_mode_enable = static_cast<uint16_t>(RequireInt(state, "debug_mode_enable", 0, 0xFFFF, state_where));

    // RoomData::GetNewGameRulesYaml, every key required: { location: {room: Room139, x: 0x3E,
    // y: 0x18, sub_x: 0x08, sub_y: 0x08, z: 0x90, floor: 0x90, facing: NE}, health: 0x3FF,
    // max_health: 0x3FF, controls_locked: true, flags_set: [0x13B], flag_bytes: {0x3B: 0x03},
    // intro_end: {cutscenes: [Cutscene274, Cutscene275]} }
    const std::string new_path = "state/new_game.yaml";
    const std::string new_where = new_path + " in " + files->GetName();
    const YAML::Node start = ParseYaml(*files, new_path);
    if (!start.IsMap() || start.size() == 0)
    {
        throw std::runtime_error(new_where + " has no new game");
    }
    RequireKeys(start, {"location", "health", "max_health", "controls_locked", "flags_set", "flag_bytes", "intro_end"}, new_where);
    const auto room = [&](const YAML::Node& node, const std::string& where)
    {
        const YAML::Node name = node["room"];
        const auto found = name && name.IsScalar() ? std::find(room_names.begin(), room_names.end(), name.Scalar()) : room_names.end();
        if (found == room_names.end())
        {
            throw std::runtime_error(where + ": room must name a room of rooms/rooms.yaml" +
                (rooms_error.empty() ? std::string() : " (which couldn't be read: " + rooms_error + ")"));
        }
        return static_cast<uint16_t>(found - room_names.begin());
    };
    // A location: the room, the cell, its sub-position, the height and the facing, and for the new
    // game's (ClearGameData's) the floor's height too, which the engine works out from the room as
    // it places the player
    const auto location = [&](const YAML::Node& parent, const std::string& parent_where, bool floor)
    {
        const std::string where = parent_where + ": location";
        const YAML::Node node = RequireMap(parent, "location", parent_where);
        if (floor)
        {
            RequireKeys(node, {"room", "x", "y", "sub_x", "sub_y", "z", "floor", "facing"}, where);
            RequireInt(node, "floor", 0, 0xFF, where);
        }
        else
        {
            RequireKeys(node, {"room", "x", "y", "sub_x", "sub_y", "z", "facing"}, where);
        }
        StateLocation place;
        place.room = room(node, where);
        place.position.x = RequireInt(node, "x", 0, 0xFF, where);
        place.position.y = RequireInt(node, "y", 0, 0xFF, where);
        place.position.sub_x = RequireInt(node, "sub_x", 0, 0x0F, where);
        place.position.sub_y = RequireInt(node, "sub_y", 0, 0x0F, where);
        place.position.z = RequireInt(node, "z", 0, 0xFFFF, where);
        // The game's DIR_ names, in their order (RotationAndSize bits 6-7)
        const YAML::Node facing = node["facing"];
        const std::string facing_name = facing && facing.IsScalar() ? facing.Scalar() : std::string{};
        const std::array<std::pair<const char*, Facing>, 4> facings = { std::pair{"NE", Facing::NORTH_EAST},
            std::pair{"SE", Facing::SOUTH_EAST}, std::pair{"SW", Facing::SOUTH_WEST}, std::pair{"NW", Facing::NORTH_WEST} };
        const auto found = std::find_if(facings.begin(), facings.end(), [&](const auto& f) { return facing_name == f.first; });
        if (found == facings.end())
        {
            throw std::runtime_error(where + ": facing must be NE, SE, SW or NW");
        }
        place.position.facing = found->second;
        return place;
    };
    NewGameRules out;
    out.location = location(start, new_where, true);
    out.health = static_cast<uint16_t>(RequireInt(start, "health", 0, 0xFFFF, new_where));
    out.max_health = static_cast<uint16_t>(RequireInt(start, "max_health", 0, 0xFFFF, new_where));
    out.controls_locked = RequireBool(start, "controls_locked", new_where);
    const auto flag_list = [&](const YAML::Node& node, const char* key, const std::string& where)
    {
        std::vector<uint16_t> flags;
        const YAML::Node list = RequireList(node, key, where);
        for (std::size_t i = 0; i < list.size(); ++i)
        {
            const auto flag = GetInt(list[i], 0, rules.flags - 1);
            if (!flag)
            {
                throw std::runtime_error(where + ": " + key + " must list flags, from 0 to " + std::to_string(rules.flags - 1));
            }
            flags.push_back(static_cast<uint16_t>(*flag));
        }
        return flags;
    };
    out.flags_set = flag_list(start, "flags_set", new_where);
    for (const auto& entry : RequireMap(start, "flag_bytes", new_where))
    {
        const auto byte = GetInt(entry.first, 0, rules.flags / 8 - 1);
        const auto value = GetInt(entry.second, 0, 0xFF);
        if (!byte || !value)
        {
            throw std::runtime_error(new_where + ": flag_bytes must map flag bytes, from 0 to " + std::to_string(rules.flags / 8 - 1) +
                ", to values from 0 to 255");
        }
        if (!out.flag_bytes.emplace(static_cast<uint16_t>(*byte), static_cast<uint8_t>(*value)).second)
        {
            throw std::runtime_error(new_where + ": flag_bytes gives flag byte " + std::to_string(*byte) + " twice");
        }
    }
    {
        // The cutscenes the intro's end is read from, in order (the rest once the cutscenes are read:
        // CutsceneFiles::ReadIntroEnd)
        const std::string where = new_where + ": intro_end";
        const YAML::Node end = RequireMap(start, "intro_end", new_where);
        RequireKeys(end, {"cutscenes"}, where);
        const YAML::Node list = end["cutscenes"];
        if (!list.IsSequence() || list.size() == 0)
        {
            throw std::runtime_error(where + ": cutscenes must list cutscenes (Cutscene274)");
        }
        for (const auto& item : list)
        {
            const auto index = item.IsScalar() ? Landstalker::Cutscenes::CutsceneIndex(item.Scalar()) : std::nullopt;
            if (!index)
            {
                throw std::runtime_error(where + ": cutscenes must list cutscenes (Cutscene274)");
            }
            out.intro_end.cutscenes.push_back(static_cast<uint16_t>(*index));
        }
    }

    // The "flags" labels: { 0x000: PROSPERO_CONSULTED, ..., 0x13B: INTRO_IN_PROGRESS }, or {} for none
    const std::string names_path = "state/flag_names.yaml";
    const std::string names_where = names_path + " in " + files->GetName();
    const YAML::Node names = ParseYaml(*files, names_path);
    if (!names.IsMap())
    {
        throw std::runtime_error(names_where + " is not a map of flag to name");
    }
    FlagNames named;
    for (const auto& entry : names)
    {
        const auto flag = GetInt(entry.first, 0, rules.flags - 1);
        const std::string name = entry.second.IsScalar() ? entry.second.Scalar() : std::string{};
        if (!flag)
        {
            throw std::runtime_error(names_where + ": " + (entry.first.IsScalar() ? entry.first.Scalar() : std::string("a key")) +
                " is not a flag, from 0 to " + std::to_string(rules.flags - 1));
        }
        if (!ArchiveRules::IsFlagName(name))
        {
            throw std::runtime_error(names_where + ": flag " + std::to_string(*flag) + "'s name must be " + ArchiveRules::FlagNameRule());
        }
        if (!named.emplace(static_cast<uint16_t>(*flag), name).second)
        {
            throw std::runtime_error(names_where + " names flag " + std::to_string(*flag) + " twice");
        }
    }

    // And every item the archive has is one the inventory holds a count of: an item entity (type
    // first_item_type + id, which is all the Use menu's and the Equip grid's entries can name) or
    // the spawn rules' Life Stock. The game masks the id (GetItemInventoryQty's andi.w), so an item
    // past them would share another's count; such an archive is refused rather than modelled.
    if (spawn_rules && entity_types)
    {
        const auto past = [&](uint16_t item, const std::string& what)
        {
            if (item >= rules.inventory_items)
            {
                throw std::runtime_error(state_where + ": inventory_items is " + std::to_string(rules.inventory_items) + ", but " + what +
                    " is item " + std::to_string(item));
            }
        };
        for (const auto& [id, type] : *entity_types)
        {
            if (id >= spawn_rules->first_item_type)
            {
                past(static_cast<uint16_t>(id - spawn_rules->first_item_type), "entities/entities.yaml's type " + std::to_string(id) +
                    " (" + type.name + ")");
            }
        }
        past(spawn_rules->life_stock_item, "entities/spawn_rules.yaml's life_stock_item");
    }

    // And the room music's flags are the state's
    if (room_music)
    {
        std::vector<std::pair<uint16_t, std::string>> music_flags = { { room_music->silent_while_flag, "silent_while_flag" } };
        for (std::size_t i = 0; i < room_music->swaps.size(); ++i)
        {
            music_flags.emplace_back(room_music->swaps[i].flag, "swaps[" + std::to_string(i) + "].flag");
        }
        for (const auto& [flag, what] : music_flags)
        {
            if (flag >= rules.flags)
            {
                throw std::runtime_error("sound/room_music.yaml in " + files->GetName() + ": " + what + " " + std::to_string(flag) +
                    " is past " + state_path + "'s " + std::to_string(rules.flags) + " flags");
            }
        }
    }
    // And the room transitions' (RoomSession reads them as rooms change, and FlagSet::IsSet would
    // throw past its count then)
    for (const RoomTransition& entry : room_transitions)
    {
        if (entry.flag >= rules.flags)
        {
            throw std::runtime_error("rooms/" + room_names[entry.room] + ".yaml in " + files->GetName() + ": flags.room_transitions' flag " +
                std::to_string(entry.flag) + " (to " + room_names[entry.variant] + ") is past " + state_path + "'s " +
                std::to_string(rules.flags) + " flags");
        }
    }
    state_rules = rules;
    new_game = std::move(out);
    flag_names = std::move(named);
}

EquipmentRules AssetSource::ReadEquipmentRules() const
{
    // SpriteData::GetEquipmentRulesYaml, every key required: { armour_defence: { default: 0x100,
    // items: {9: 0xE6, 10: 0xCC, 11: 0xB3, 12: 0x80} }, sword_palette_items: [0, 1, 3, 2, 4, 5],
    // armour_palette_items: [0, 9, 10, 11, 12, 0] }
    const std::string path = "entities/equipment.yaml";
    const std::string where = path + " in " + files->GetName();
    const YAML::Node root = ParseYaml(*files, path);
    if (!root.IsMap() || root.size() == 0)
    {
        throw std::runtime_error(where + " has no equipment rules");
    }
    RequireKeys(root, {"armour_defence", "sword_palette_items", "armour_palette_items"}, where);
    EquipmentRules rules;

    const YAML::Node defence = RequireMap(root, "armour_defence", where);
    const std::string defence_where = where + ": armour_defence";
    RequireKeys(defence, {"default", "items"}, defence_where);
    rules.default_armour_defence = static_cast<uint16_t>(RequireInt(defence, "default", 0, 0xFFFF, defence_where));
    const std::string items_where = defence_where + ": items";
    for (const auto& entry : RequireMap(defence, "items", defence_where))
    {
        const auto item = GetInt(entry.first, 0, MAX_ITEM_ID);
        const auto value = GetInt(entry.second, 0, 0xFFFF);
        if (!item || !value)
        {
            throw std::runtime_error(items_where + " must map items (0 to " + std::to_string(MAX_ITEM_ID) +
                ") to defences (0 to 65535)");
        }
        if (!rules.armour_defence.emplace(static_cast<uint16_t>(*item), static_cast<uint16_t>(*value)).second)
        {
            throw std::runtime_error(items_where + " has item " + std::to_string(*item) + " twice");
        }
    }

    // Each list holds item 0 (nothing worn), and each colour pair its items select is a palette
    const auto read_list = [&](const char* key, const std::string& palettes)
    {
        const YAML::Node list = RequireList(root, key, where);
        const std::string list_where = where + ": " + key;
        std::vector<uint16_t> items;
        for (std::size_t i = 0; i < list.size(); ++i)
        {
            const auto item = GetInt(list[i], 0, MAX_ITEM_ID);
            if (!item)
            {
                throw std::runtime_error(list_where + " must list items (0 to " + std::to_string(MAX_ITEM_ID) + ")");
            }
            if (std::find(items.begin(), items.end(), *item) == items.end())
            {
                const std::string palette = "graphics/palettes/" + palettes + "_" + std::to_string(i) + ".yaml";
                if (!files->Read(palette))
                {
                    throw std::runtime_error(list_where + "'s entry " + std::to_string(i) + " selects the colours " + palette +
                        ", which " + files->GetName() + " doesn't have");
                }
            }
            items.push_back(static_cast<uint16_t>(*item));
        }
        if (std::find(items.begin(), items.end(), ArchiveRules::NOTHING_WORN) == items.end())
        {
            throw std::runtime_error(list_where + " must hold item " + std::to_string(ArchiveRules::NOTHING_WORN) +
                ", whose colours are for nothing worn");
        }
        return items;
    };
    rules.sword_palette_items = read_list("sword_palette_items", "SwordPalSwaps");
    rules.armour_palette_items = read_list("armour_palette_items", "ArmourPalSwaps");
    return rules;
}

std::array<uint16_t, 16> AssetSource::GetStatusBarPalette() const
{
    // InitPalettes (screeninit.asm) copies StatusBarPal's 5 colours to line 3's colours 10-14
    std::array<uint16_t, 16> palette{};
    ReadPaletteSlots("StatusBarPal", 10, 14, "the status bar's palette", palette, true);
    return palette;
}

std::vector<std::array<uint16_t, 2>> AssetSource::GetProjectilePalettes() const
{
    // LoadProjectilePalette (projectilepal1.asm): entry d0 - 1's two colours to CRAM line 3's 8-9
    // and line 1's 13-14
    std::vector<std::array<uint16_t, 2>> pairs;
    for (std::size_t n = 0;; ++n)
    {
        const std::string name = "ProjectilePalette1_" + std::to_string(n);
        if (!files->Size("graphics/palettes/" + name + ".yaml"))
        {
            break;
        }
        std::array<uint16_t, 16> palette{};
        ReadPaletteSlots(name, 8, 9, "a projectile's palette", palette);
        pairs.push_back({palette[8], palette[9]});
    }
    return pairs;
}

std::optional<std::array<uint16_t, 4>> AssetSource::GetProjectilePalette2() const
{
    // LoadPal3Low (projectilepal2.asm): its four colours to CRAM line 3's 2-5 (and g_Pal3Base/Active)
    const std::string name = "ProjectilePalette2";
    if (!files->Size("graphics/palettes/" + name + ".yaml"))
    {
        return std::nullopt;
    }
    std::array<uint16_t, 16> palette{};
    ReadPaletteSlots(name, 2, 5, "LoadPal3Low's palette", palette);
    return std::array<uint16_t, 4>{palette[2], palette[3], palette[4], palette[5]};
}

const std::vector<std::array<uint16_t, 2>>& AssetSource::GetKazaltWarpPalette() const
{
    if (kazalt_warp_palette.empty())
    {
        throw std::runtime_error(rooms_error);
    }
    return kazalt_warp_palette;
}

bool AssetSource::GetTileSwapsClearPendingBlockCopies() const
{
    if (!tile_swap_rules)
    {
        throw std::runtime_error(rooms_error);
    }
    return tile_swap_rules->clears_pending_block_copies;
}

std::vector<std::array<uint16_t, 2>> AssetSource::ReadKazaltWarpPalette() const
{
    const std::string name = "KazaltWarpPalette";
    const auto steps = ReadPaletteAnimation(name, {13, 14}).steps;
    if (steps.size() < KAZALT_WARP_STEPS)
    {
        throw std::runtime_error("graphics/palettes/" + name + ".yaml in " + files->GetName() + " has " +
            std::to_string(steps.size()) + " steps: the Nole warp needs " + std::to_string(KAZALT_WARP_STEPS));
    }
    std::vector<std::array<uint16_t, 2>> pairs;
    for (const auto& step : steps)
    {
        pairs.push_back({step[0], step[1]});
    }
    return pairs;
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

const ActionRules& AssetSource::GetActionRules() const
{
    if (!action_rules)
    {
        throw std::runtime_error(actions_error);
    }
    return *action_rules;
}

const DebugMenuData& AssetSource::GetDebugMenu() const
{
    if (!debug_menu)
    {
        throw std::runtime_error(debug_menu_error);
    }
    return *debug_menu;
}

ActionRules AssetSource::ReadActionRules() const
{
    // SpriteData::GetPlayerActionRulesYaml: { probe: { steps: [0xffff, 0x1, 0x1, 0xffff], ... }, ... },
    // every section and key (ActionRules.cpp's) once
    const std::string path = "entities/player_actions.yaml";
    return ParseActionRules(ParseYaml(*files, path), path + " in " + files->GetName());
}

const PhysicsRules& AssetSource::GetPhysicsRules() const
{
    if (!physics_rules)
    {
        throw std::runtime_error(physics_error);
    }
    return *physics_rules;
}

const InputPlaybackRules& AssetSource::GetInputPlaybackRules() const
{
    if (!input_playback_rules)
    {
        throw std::runtime_error(input_playback_error);
    }
    return *input_playback_rules;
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

const CombatRules& AssetSource::GetCombatRules() const
{
    if (!combat_rules)
    {
        throw std::runtime_error(entities_error);
    }
    return *combat_rules;
}

CombatRules AssetSource::ReadCombatRules() const
{
    // SpriteData::GetCombatRulesYaml: { enemy_stats: { invincible_health: 0xff, ... }, ... }, every
    // section and key (CombatRules::Keys) once
    const std::string path = "entities/combat.yaml";
    return ParseCombatRules(ParseYaml(*files, path), path + " in " + files->GetName());
}

const FridayRules& AssetSource::GetFridayRules() const
{
    if (!friday_rules)
    {
        throw std::runtime_error(friday_error);
    }
    return *friday_rules;
}

const SineTable& AssetSource::GetSineTable() const
{
    return Required(sine_table, sine_error);
}

const screens::IslandMapRules& AssetSource::GetIslandMapRules() const
{
    return Required(screen_data->islandmap, screen_data->islandmap_error).rules;
}

const screens::LithographRules& AssetSource::GetLithographRules() const
{
    return Required(screen_data->lithograph, screen_data->lithograph_error).rules;
}

const screens::StartupRules& AssetSource::GetStartupRules() const
{
    return Required(screen_data->startup, screen_data->startup_error).rules;
}

const screens::FadeRules& AssetSource::GetScreenFades() const
{
    return Required(screen_data->fades, screen_data->fades_error);
}

const screens::Layout& AssetSource::GetScreenLayout() const
{
    return Required(screen_data->layout, screen_data->layout_error);
}

screens::Picture AssetSource::GetPicture(const std::string& name) const
{
    return ScreenFiles::ReadPicture(*files, name);
}

FridayRules AssetSource::ReadFridayRules() const
{
    // SpriteData::GetFridayRulesYaml: { sprite: { size: 0xa08, ... }, fly_up: {...}, sway: {...,
    // table: [-3, ...], past_end: [...]}, ..., paths: [ {start: {y: 168, x: 448}, moves: [{steps: 5,
    // x: 416, y: 176}, ...]}, ... ] }, every section and key once (ParseFridayRules)
    const std::string path = "entities/friday.yaml";
    return ParseFridayRules(ParseYaml(*files, path), path + " in " + files->GetName());
}

EntitySpawnRules AssetSource::ReadEntitySpawnRules() const
{
    // SpriteData::GetEntitySpawnRulesYaml, every key required: { speeds: [0, 1, 2, 4, 8, 0, 74, 18],
    // first_item_type: 192, item: { sprite: SpriteGfx035, animation_mask: 0x38, animation_shift: 3,
    // frame_mask: 0x7 }, chest: { sprite: SpriteGfx036, opened_frame: 3, opened_size: 8,
    // opened_height: 24 }, wide_sprite_centring: {min_size: 12, offset: 8},
    // animation_flags_offset: {animation_flags: 3, offset: 2},
    // spawn_poses: { SpriteGfx024: {animation: 2, frame: 0, flip_with_facing: true}, ... },
    // item_drop_chances: [64, 128, 256, 512, 1024, 2048, 0, 1], life_stock_item: 62,
    // life_stock_max_health: 0x62FF, item_limit_exempt_room: Room421, overlap_parking_sprite: SpriteGfx024,
    // life_stock_alarm: {beeps: 30, sound: 0x52}, flag_hides_clear_later_slots: true }
    const std::string path = "entities/spawn_rules.yaml";
    const std::string where = path + " in " + files->GetName();
    const YAML::Node root = ParseYaml(*files, path);
    if (!root.IsMap() || root.size() == 0)
    {
        throw std::runtime_error(where + " has no spawn rules");
    }
    // (behaviours is the behaviour scripts': ReadBehaviours)
    CheckKeys(root, {"speeds", "first_item_type", "item", "chest", "wide_sprite_centring", "animation_flags_offset",
        "spawn_poses", "item_drop_chances", "behaviours", "life_stock_item", "life_stock_max_health", "item_limit_exempt_room",
        "overlap_parking_sprite", "life_stock_alarm", "flag_hides_clear_later_slots"}, where);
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
    rules.life_stock_item = static_cast<uint16_t>(RequireInt(root, "life_stock_item", 0, MAX_ITEM_ID, where));
    rules.life_stock_max_health = static_cast<uint16_t>(RequireInt(root, "life_stock_max_health", 0, 0xFFFF, where));
    // A room of rooms.yaml (so without the rooms, there are no spawn rules)
    const YAML::Node room = root["item_limit_exempt_room"];
    const auto exempt = room && room.IsScalar() ? std::find(room_names.begin(), room_names.end(), room.Scalar()) : room_names.end();
    if (exempt == room_names.end())
    {
        throw std::runtime_error(where + ": item_limit_exempt_room must name a room of rooms/rooms.yaml" +
            (rooms_error.empty() ? std::string() : " (which couldn't be read: " + rooms_error + ")"));
    }
    rules.item_limit_exempt_room = static_cast<uint16_t>(exempt - room_names.begin());
    rules.overlap_parking_sprite = FindSprite(root["overlap_parking_sprite"], "overlap_parking_sprite", where);
    const YAML::Node alarm = RequireMap(root, "life_stock_alarm", where);
    const std::string alarm_where = where + ": life_stock_alarm";
    RequireKeys(alarm, {"beeps", "sound"}, alarm_where);
    // A dbf loop's count, one more than its word; the sound ids the engine plays (a byte)
    rules.life_stock_alarm_beeps = static_cast<int>(RequireInt(alarm, "beeps", 1, 0x10000, alarm_where));
    rules.life_stock_alarm_sound = static_cast<uint8_t>(RequireInt(alarm, "sound", 0, 0xFF, alarm_where));
    // FIX_SPRITE_HIDE, read-only (the code's shape): whether a flag pass's end of the list clears the
    // later slots too
    rules.flag_hides_clear_later_slots = RequireBool(root, "flag_hides_clear_later_slots", where);
    return rules;
}

PhysicsRules AssetSource::ReadPhysicsRules() const
{
    // SpriteData::GetPhysicsRulesYaml, every key required: { player: { size: 8, height: 31, tile_source: 0x439E },
    // gravity: { fall_steps: [1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8] },
    // hitbox: { flat_top_sprite: SpriteGfx028 }, collision: { non_hostile_test_blocks_permanent: true,
    // overlapping_player_moves: test_non_hostile }, floors: { nole_staircase: { up: { sub_y: 8, x: 17,
    // y: 28, z: 112, level: 9, floor: 144 }, down: {...} }, goddess_statue: { effect: 5,
    // health: 0xffff, sound: 0x5a } }, arrival: { pit_drop: 8, pit_fall_rate: 0x10, climb_lift: 1,
    // elevator_lift: 7 } }
    const std::string path = "entities/physics.yaml";
    const std::string where = path + " in " + files->GetName();
    const YAML::Node root = ParseYaml(*files, path);
    if (!root.IsMap() || root.size() == 0)
    {
        throw std::runtime_error(where + " has no physics rules");
    }
    // Every key is required, and no other is known
    RequireKeys(root, {"player", "gravity", "hitbox", "collision", "floors", "arrival"}, where);
    PhysicsRules rules;

    const YAML::Node player = RequireMap(root, "player", where);
    const std::string player_where = where + ": player";
    RequireKeys(player, {"size", "height", "tile_source"}, player_where);
    rules.player_size = static_cast<uint8_t>(RequireInt(player, "size", 2, 0x3E, player_where));
    if (rules.player_size % 2 != 0)
    {
        throw std::runtime_error(player_where + ": size must be even (RotationAndSize's bits 1-5)");
    }
    rules.player_height = static_cast<uint8_t>(RequireInt(player, "height", 1, 0xFF, player_where));
    rules.player_tile_source = static_cast<uint16_t>(RequireInt(player, "tile_source", 0, 0xFFFF, player_where));

    const YAML::Node gravity = RequireMap(root, "gravity", where);
    const std::string gravity_where = where + ": gravity";
    RequireKeys(gravity, {"fall_steps"}, gravity_where);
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
    RequireKeys(hitbox, {"flat_top_sprite"}, hitbox_where);
    rules.flat_top_sprite = FindSprite(hitbox["flat_top_sprite"], "flat_top_sprite", hitbox_where);

    const YAML::Node collision = RequireMap(root, "collision", where);
    const std::string collision_where = where + ": collision";
    RequireKeys(collision, {"non_hostile_test_blocks_permanent", "overlapping_player_moves"}, collision_where);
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

    const YAML::Node floors = RequireMap(root, "floors", where);
    const std::string floors_where = where + ": floors";
    RequireKeys(floors, {"nole_staircase", "goddess_statue", "damage", "ice"}, floors_where);
    const YAML::Node staircase = RequireMap(floors, "nole_staircase", floors_where);
    const std::string staircase_where = floors_where + ": nole_staircase";
    RequireKeys(staircase, {"up", "down"}, staircase_where);
    for (const auto& [key, move] : {std::pair{"up", &rules.staircase_up}, std::pair{"down", &rules.staircase_down}})
    {
        const YAML::Node node = RequireMap(staircase, key, staircase_where);
        const std::string move_where = staircase_where + ": " + key;
        RequireKeys(node, {"sub_y", "x", "y", "z", "level", "floor"}, move_where);
        move->sub_y = static_cast<uint8_t>(RequireInt(node, "sub_y", 0, 0xFF, move_where));
        move->x = static_cast<uint8_t>(RequireInt(node, "x", 0, 0xFF, move_where));
        move->y = static_cast<uint8_t>(RequireInt(node, "y", 0, 0xFF, move_where));
        move->z = static_cast<uint16_t>(RequireInt(node, "z", 0, 0xFFFF, move_where));
        move->level = static_cast<uint8_t>(RequireInt(node, "level", 0, 0xFF, move_where));
        move->floor = static_cast<uint8_t>(RequireInt(node, "floor", 0, 0xFF, move_where));
    }
    const YAML::Node statue = RequireMap(floors, "goddess_statue", floors_where);
    const std::string statue_where = floors_where + ": goddess_statue";
    RequireKeys(statue, {"effect", "health", "sound"}, statue_where);
    // VisualFXTable's effects (VisualEffect::Id), and the sound ids the engine plays (a byte)
    rules.statue_effect = static_cast<uint8_t>(RequireInt(statue, "effect", 0, VisualEffect::ID_COUNT - 1, statue_where));
    rules.statue_health = static_cast<uint16_t>(RequireInt(statue, "health", 0, 0xFFFF, statue_where));
    rules.statue_sound = static_cast<uint8_t>(RequireInt(statue, "sound", 0, 0xFF, statue_where));
    // damage: { spikes: {floor: 0x10, strength: 0x100, blocked_by: 6}, swamp: {floor: 0x19,
    // strength: 0x100}, lava: {floor: 0x29, strength: 0x500, blocked_by: 5} }: floor types (6 bits:
    // GroundType & $3F), a hit's strength, an item; the spikes run on into the swamp's code
    const YAML::Node damage = RequireMap(floors, "damage", floors_where);
    const std::string damage_where = floors_where + ": damage";
    RequireKeys(damage, {"spikes", "swamp", "lava"}, damage_where);
    for (const auto& [key, floor, blocked] : {std::tuple{"spikes", &rules.spikes_damage, true}, std::tuple{"swamp", &rules.swamp_damage, false},
                                              std::tuple{"lava", &rules.lava_damage, true}})
    {
        const YAML::Node node = RequireMap(damage, key, damage_where);
        const std::string floor_where = damage_where + ": " + key;
        if (blocked)
        {
            RequireKeys(node, {"floor", "strength", "blocked_by"}, floor_where);
            floor->blocked_by = static_cast<uint8_t>(RequireInt(node, "blocked_by", 0, 0xFF, floor_where));
        }
        else
        {
            RequireKeys(node, {"floor", "strength"}, floor_where);
        }
        floor->floor = static_cast<uint8_t>(RequireInt(node, "floor", 0, 0x3F, floor_where));
        floor->strength = static_cast<uint16_t>(RequireInt(node, "strength", 0, 0xFFFF, floor_where));
    }
    if (rules.spikes_damage.strength != rules.swamp_damage.strength)
    {
        throw std::runtime_error(damage_where + ": the spikes' strength must be the swamp's (the spikes' code runs on into it)");
    }
    // ice: { ne: {floor: 0x2a, blocked_by: 8}, se: {...}, sw: {...}, nw: {...} }: each way's floor
    // type, its own, and the item that stops its slide
    const YAML::Node ice = RequireMap(floors, "ice", floors_where);
    const std::string ice_where = floors_where + ": ice";
    const std::array<const char*, 4> ways{"ne", "se", "sw", "nw"};
    RequireKeys(ice, {"ne", "se", "sw", "nw"}, ice_where);
    std::set<uint8_t> taken{rules.spikes_damage.floor, rules.swamp_damage.floor, rules.lava_damage.floor};
    for (std::size_t way = 0; way < ways.size(); ++way)
    {
        const YAML::Node node = RequireMap(ice, ways[way], ice_where);
        const std::string way_where = ice_where + ": " + ways[way];
        RequireKeys(node, {"floor", "blocked_by"}, way_where);
        rules.ice[way].floor = static_cast<uint8_t>(RequireInt(node, "floor", 0, 0x3F, way_where));
        rules.ice[way].blocked_by = static_cast<uint8_t>(RequireInt(node, "blocked_by", 0, 0xFF, way_where));
        if (!taken.insert(rules.ice[way].floor).second)
        {
            throw std::runtime_error(way_where + ": floor is another way's or a damage floor's");
        }
    }

    const YAML::Node arrival = RequireMap(root, "arrival", where);
    const std::string arrival_where = where + ": arrival";
    RequireKeys(arrival, {"pit_drop", "pit_fall_rate", "climb_lift", "elevator_lift"}, arrival_where);
    rules.arrival.pit_drop = static_cast<uint8_t>(RequireInt(arrival, "pit_drop", 0, 0xFF, arrival_where));
    rules.arrival.pit_fall_rate = static_cast<uint8_t>(RequireInt(arrival, "pit_fall_rate", 0, 0xFF, arrival_where));
    rules.arrival.climb_lift = static_cast<uint8_t>(RequireInt(arrival, "climb_lift", 1, 8, arrival_where)); // addq's count
    rules.arrival.elevator_lift = static_cast<uint8_t>(RequireInt(arrival, "elevator_lift", 0, 0xFF, arrival_where));
    return rules;
}

InputPlaybackRules AssetSource::ReadInputPlaybackRules() const
{
    // liblandstalker's strict reader (InputPlayback::FromYaml, whose format liblandstalker writes):
    // sequences: [{name: DoorSE, steps: [{buttons: [down, right], frames: 18}]}, ...,
    // {steps: [{buttons: [], hold: true}]}, ...], uses: {doors: {ne: 2, se: 0, sw: 3, nw: 1},
    // door_warp_timer: 2, ice: {...}, recoil: {...}, death: 8, enemy_stun: {gola: 8, stone_warrior: 8},
    // lock: 9, rescue_lock: 9}. Its limits are the archive's, which that reader holds: a step's frames
    // 1-253 (its timer: $FE holds; $FF and 0 are no step's) or a hold, last; its buttons up, down,
    // left, right, a, b and c (START, bit 7, would end the sequence); a use's index in the table.
    // (No limit on the number of sequences or steps; 128 frames too, which only the ROM's byte-wise
    // seek can't hold.)
    const std::string path = "entities/input_playback.yaml";
    const std::string where = path + " in " + files->GetName();
    std::pair<Landstalker::InputPlayback::Table, Landstalker::InputPlayback::Uses> read;
    try
    {
        read = Landstalker::InputPlayback::FromYaml(files->ReadText(path));
    }
    catch (const std::exception& e)
    {
        throw std::runtime_error(where + ": " + e.what());
    }
    InputPlaybackRules rules;
    for (const auto& sequence : read.first.sequences)
    {
        InputPlaybackRules::Sequence out;
        out.name = sequence.name;
        for (const auto& step : sequence.steps)
        {
            out.steps.push_back({step.buttons, step.timer});
        }
        rules.sequences.push_back(std::move(out));
    }
    const auto& u = read.second;
    const auto ways = [](const Landstalker::InputPlayback::Uses::Ways& w)
    {
        return InputPlaybackRules::Ways{w.ne, w.se, w.sw, w.nw};
    };
    rules.doors = ways(u.doors);
    rules.door_warp_timer = u.door_warp_timer;
    rules.ice = ways(u.ice);
    rules.recoil = ways(u.recoil);
    rules.death = u.death;
    rules.gola_stun = u.enemy_stun.gola;
    rules.stone_warrior_stun = u.enemy_stun.stone_warrior;
    rules.lock = u.lock;
    rules.rescue_lock = u.rescue_lock;
    return rules;
}

BehaviourData AssetSource::ReadBehaviours() const
{
    // entities/behaviours/behaviours.yaml: { behaviours: [Behaviour000, ..., Behaviour1023] }, each
    // script's file in id order, as the game's table holds them
    const std::string folder = "entities/behaviours/";
    const std::string list_path = folder + "behaviours.yaml";
    const std::string list_where = list_path + " in " + files->GetName();
    const std::size_t count = BehaviourScriptCount();
    const auto names = ReadNames(list_path, "behaviour", count);
    CheckKeys(ParseYaml(*files, list_path), {"behaviours"}, list_where);
    if (names.size() != count)
    {
        throw std::runtime_error(list_where + " lists " + std::to_string(names.size()) + " scripts: the game has " +
            std::to_string(count) + ", Behaviour000 to " + BehaviourProgram::GetScriptName(count - 1));
    }
    std::vector<std::string> documents;
    std::vector<std::string> paths;
    for (std::size_t id = 0; id < count; ++id)
    {
        const std::string expected = BehaviourProgram::GetScriptName(id);
        if (names[id] != expected)
        {
            throw std::runtime_error(list_where + ": script " + std::to_string(id) + " is " + names[id] + ": it must be " + expected);
        }
        const std::string path = folder + expected + ".yaml";
        const auto bytes = files->Read(path);
        if (!bytes)
        {
            throw std::runtime_error("There is no " + path + " in " + files->GetName());
        }
        documents.emplace_back(bytes->begin(), bytes->end());
        paths.push_back(path + " in " + files->GetName());
    }
    BehaviourData data{PackBehaviourScripts(documents, paths), {}, {}};

    // spawn_rules.yaml's behaviours (SpriteData::GetEntitySpawnRulesYaml): { item: 2,
    // stagger: {behaviour: 1, step: 3, mask: 0xF} }
    {
        const std::string path = "entities/spawn_rules.yaml";
        const std::string where = path + " in " + files->GetName();
        const YAML::Node root = ParseYaml(*files, path);
        if (!root.IsMap())
        {
            throw std::runtime_error(where + " has no spawn rules");
        }
        const YAML::Node rules = RequireMap(root, "behaviours", where);
        const std::string rules_where = where + ": behaviours";
        RequireKeys(rules, {"item", "stagger"}, rules_where);
        const int last = static_cast<int>(data.program.GetScriptCount()) - 1;
        data.spawn.item_behaviour = static_cast<uint16_t>(RequireInt(rules, "item", 0, last, rules_where));
        const YAML::Node stagger = RequireMap(rules, "stagger", rules_where);
        const std::string stagger_where = rules_where + ": stagger";
        RequireKeys(stagger, {"behaviour", "step", "mask"}, stagger_where);
        data.spawn.stagger_behaviour = static_cast<uint16_t>(RequireInt(stagger, "behaviour", 0, last, stagger_where));
        // An addq.b's count
        data.spawn.stagger_step = static_cast<uint8_t>(RequireInt(stagger, "step", 1, 8, stagger_where));
        data.spawn.stagger_mask = static_cast<uint8_t>(RequireInt(stagger, "mask", 0, 0xFF, stagger_where));
    }

    // entities/enemy_ai.yaml (SpriteData::GetEnemyAiTypesYaml): { types: [4, 5, 6, ...] }, entity
    // types, each once (the game's search would never reach a second)
    {
        const std::string path = "entities/enemy_ai.yaml";
        const std::string where = path + " in " + files->GetName();
        const YAML::Node root = ParseYaml(*files, path);
        if (!root.IsMap() || root.size() == 0)
        {
            throw std::runtime_error(where + " has no enemy AI types");
        }
        RequireKeys(root, {"types", "routines"}, where);
        const YAML::Node types = RequireList(root, "types", where);
        // routines: [Orc1, ...], the pair of AI routines each type runs, by name
        const YAML::Node routines = RequireList(root, "routines", where);
        if (routines.size() != types.size())
        {
            throw std::runtime_error(where + ": routines must name one routine for each of the types");
        }
        for (const auto& routine : routines)
        {
            const std::string name = routine.IsScalar() ? routine.Scalar() : std::string();
            if (name.empty() || !std::all_of(name.begin(), name.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }))
            {
                throw std::runtime_error(where + ": routines must hold routine names");
            }
            data.enemy_ai_routines.push_back(name);
        }
        for (std::size_t i = 0; i < types.size(); ++i)
        {
            const auto type = GetInt(types[i], 0, 0xFF);
            if (!type)
            {
                throw std::runtime_error(where + ": types must list entity types, 0 to 255");
            }
            if (data.FindEnemyAi(static_cast<uint16_t>(*type)))
            {
                throw std::runtime_error(where + ": types lists " + std::to_string(*type) + " twice");
            }
            data.enemy_ai_types.push_back(static_cast<uint8_t>(*type));
        }
    }

    // entities/behaviour_rules.yaml (SpriteData::GetBehaviourCodeRulesYaml): { switch_sound: 0x6C },
    // a sound command (the engine's sound queue takes a byte)
    {
        const std::string path = "entities/behaviour_rules.yaml";
        const std::string where = path + " in " + files->GetName();
        const YAML::Node root = ParseYaml(*files, path);
        if (!root.IsMap())
        {
            throw std::runtime_error(where + " has no behaviour rules");
        }
        RequireKeys(root, {"switch_sound"}, where);
        data.switch_sound = static_cast<uint8_t>(RequireInt(root, "switch_sound", 0, 0xFF, where));
    }

    // entities/behaviours/conditions/ (ScriptData::GetConditionsYaml): WaitForCondition's
    // conditions, read strictly; every id a script waits on must have one
    data.conditions = ConditionFiles::Read([this](const std::string& path) -> std::optional<std::string>
    {
        const auto bytes = files->Read(path);
        return bytes ? std::optional<std::string>(std::string(bytes->begin(), bytes->end())) : std::nullopt;
    }, files->GetName());
    ConditionFiles::CheckWaits(data.program, data.conditions);
    return data;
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
    std::map<std::string, PaletteLine> palettes[2];
    const auto read_palette = [&](const YAML::Node& node, bool high, const std::string& context) -> const PaletteLine&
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
            PaletteLine colours;
            try
            {
                colours = high ? ReadPaletteLine(name, EntityType::HIGH_PALETTE_FIRST_SLOT, EntityType::HIGH_PALETTE_FIRST_SLOT + 6,
                                                 "a high sprite palette", true)
                               : ReadPaletteLine(name, EntityType::LOW_PALETTE_FIRST_SLOT, EntityType::LOW_PALETTE_FIRST_SLOT + 5,
                                                 "a low sprite palette", true);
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
            std::copy_n(colours.words.begin() + EntityType::LOW_PALETTE_FIRST_SLOT, type.low_palette->size(), type.low_palette->begin());
            type.own.Overlay(colours.own);
        }
        if (body["high_palette"])
        {
            const auto& colours = read_palette(body["high_palette"], true, type_where);
            type.high_palette.emplace();
            std::copy_n(colours.words.begin() + EntityType::HIGH_PALETTE_FIRST_SLOT, type.high_palette->size(), type.high_palette->begin());
            type.own.Overlay(colours.own);
        }
        if (body["talk_sfx"])
        {
            type.talk_sfx = static_cast<uint8_t>(RequireInt(body, "talk_sfx", 0, 0xFF, type_where));
        }
        const bool item = id >= rules.first_item_type;
        // InitialiseSprites counts a room's earlier items by their sprite (cmpi.b #SpriteB_Item,
        // SpriteGraphic(a0), loadroomsprites.asm), and RoomEntities by their type: the two agree
        // only if nothing else is drawn with the item sprite
        if (!item && type.sprite == rules.item_sprite)
        {
            throw std::runtime_error(type_where + " isn't an item (those are types " + std::to_string(rules.first_item_type) +
                " up), but has the item sprite (entities/spawn_rules.yaml's item.sprite)");
        }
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
