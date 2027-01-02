#include "SaveFile.h"

#include "AssetSource.h"
#include "GameText.h"
#include "NewGame.h"
#include "state/GameRules.h"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <limits>
#include <optional>

namespace saves
{
    namespace
    {
        constexpr std::size_t MAX_BYTES = 1 << 20;
        constexpr std::string_view END_MARK = "...";
        constexpr std::array<const char*, 4> FACINGS = {"NE", "SE", "SW", "NW"};
        constexpr std::array<const char*, 4> SLOTS = {"sword", "armour", "boots", "ring"};
        // g_PlayerStatus' ailments (GameState::status). Bits 6 and 7 are the walking code's scratch.
        constexpr uint8_t AILMENTS = 0x1F;
        // A chest's number is a byte (RoomEntity::chest_index), whatever the flags' count
        constexpr std::size_t CHEST_NUMBERS = 256;
        // Far more than any archives' chests together: bounds the memory a made-up file takes
        constexpr std::size_t MAX_KEPT_CHESTS = 0x10000;
        // The numbers of a set on one line
        constexpr int SET_COLUMNS = 12;

        std::string Hex(unsigned value, int digits)
        {
            char text[16];
            std::snprintf(text, sizeof(text), "0x%0*X", digits, value);
            return text;
        }

        // A name of the archive's as a comment: on one line, whatever is in it
        std::string Comment(std::string_view name)
        {
            if (name.empty())
            {
                return {};
            }
            std::u32string line = Utf8ToUtf32(name);
            for (char32_t& c : line)
            {
                if (c < 0x20 || (c >= 0x7F && c < 0xA0) || c == 0x2028 || c == 0x2029)
                {
                    c = U' ';
                }
            }
            return "  # " + Utf32ToUtf8(line);
        }

        // A room's name, in quotes unless it is Room and digits: one may be called null, or 1e3
        std::string RoomName(const std::string& name)
        {
            const bool plain = name.size() > 4 && name.starts_with("Room") &&
                               name.find_first_not_of("0123456789", 4) == std::string::npos;
            return plain ? name : "\"" + name + "\"";
        }

        // Rising ids as numbers and runs, after their key: " 1, 2, 5-9", a long set on lines of its own
        template <class Ids> std::string SetText(const Ids& ids, bool hex)
        {
            if (ids.empty())
            {
                return " none";
            }
            const auto number = [&](unsigned id) { return hex ? Hex(id, 3) : std::to_string(id); };
            std::string text;
            int count = 0;
            for (auto id = ids.begin(); id != ids.end(); ++id)
            {
                if (count > 0)
                {
                    text += count % SET_COLUMNS == 0 ? ",\n  " : ", ";
                }
                ++count;
                text += number(*id);
                auto last = id;
                int run = 1;
                for (auto next = std::next(id); next != ids.end() && *next == *last + 1; ++next)
                {
                    last = next;
                    ++run;
                }
                if (run > 2)
                {
                    text += "-" + number(*last);
                    id = last;
                }
            }
            return (count > SET_COLUMNS ? "\n  " : " ") + text;
        }

        // "key: {}", or the key and its lines (each with its line end)
        std::string MapText(const char* key, const std::string& lines)
        {
            return std::string(key) + (lines.empty() ? ": {}\n" : ":\n" + lines);
        }

        // An f64's value, which reads back to the bit (but any NaN is the one NaN), and never as an integer
        std::string FloatText(int64_t bits)
        {
            const double value = script::BitsFloat(bits);
            if (std::isnan(value))
            {
                return ".nan";
            }
            if (std::isinf(value))
            {
                return value < 0 ? "-.inf" : ".inf";
            }
            char buffer[40];
            const std::string text(buffer, std::to_chars(buffer, buffer + sizeof(buffer), value).ptr);
            return text.find_first_of(".e") == std::string::npos ? text + ".0" : text;
        }

        // All of text as a number, or nullopt
        template <class T, class... Format> std::optional<T> Parse(std::string_view text, Format... format)
        {
            T value{};
            const char* const end = text.data() + text.size();
            const auto [at, error] = std::from_chars(text.data(), end, value, format...);
            return !text.empty() && error == std::errc() && at == end ? std::optional(value) : std::nullopt;
        }

        std::optional<uint64_t> ParseUnsigned(std::string_view text)
        {
            const bool hex = text.starts_with("0x") || text.starts_with("0X");
            return hex ? Parse<uint64_t>(text.substr(2), 16) : Parse<uint64_t>(text, 10);
        }

        // A value of the scripts': an integer or a float, or neither
        struct Number
        {
            std::optional<int64_t> integer;
            std::optional<double> real;
        };
        Number ParseValue(std::string_view text)
        {
            Number number;
            number.integer = Parse<int64_t>(text, 10);
            if (const auto value = ParseUnsigned(text);
                !number.integer && value && *value <= static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))
            {
                number.integer = static_cast<int64_t>(*value);
            }
            if (number.integer)
            {
                number.real = static_cast<double>(*number.integer);
            }
            else if (text == ".nan")
            {
                number.real = std::numeric_limits<double>::quiet_NaN();
            }
            else if (text == ".inf" || text == "-.inf")
            {
                number.real = text[0] == '-' ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
            }
            else if (text.find_first_not_of("0123456789.eE+-") == std::string_view::npos) // not from_chars' "inf" and "nan"
            {
                number.real = Parse<double>(text);
                // 3.0 fits an integer variable, as in the scripts (vars.n = 3.0)
                if (number.real && std::abs(*number.real) < 0x1p53 && *number.real == std::floor(*number.real))
                {
                    number.integer = static_cast<int64_t>(*number.real);
                }
            }
            return number;
        }

        std::string TextOf(const YAML::Node& node, const std::string& where)
        {
            if (!node || !node.IsScalar())
            {
                throw SaveError(where + " isn't a single word or number");
            }
            return node.Scalar();
        }

        uint64_t NumberOf(std::string_view text, const std::string& where, uint64_t most)
        {
            const auto value = ParseUnsigned(text);
            if (!value)
            {
                throw SaveError(where + ": '" + std::string(text) + "' isn't a number from 0");
            }
            if (*value > most)
            {
                throw SaveError(where + ": " + std::string(text) + " is more than " + std::to_string(most));
            }
            return *value;
        }

        uint64_t NumberOf(const YAML::Node& node, const std::string& where, uint64_t most)
        {
            return NumberOf(std::string_view(TextOf(node, where)), where, most);
        }

        // A map's entries in the file's order, each key once
        std::vector<std::pair<std::string, YAML::Node>> EntriesOf(const YAML::Node& node, const std::string& where)
        {
            if (!node.IsMap())
            {
                throw SaveError(where + " isn't a map ({} for none)");
            }
            std::vector<std::pair<std::string, YAML::Node>> entries;
            std::set<std::string> seen;
            for (const auto& entry : node)
            {
                entries.emplace_back(TextOf(entry.first, "a key of " + where), entry.second);
                if (!seen.insert(entries.back().first).second)
                {
                    throw SaveError(where + " has " + entries.back().first + " twice");
                }
            }
            return entries;
        }

        // The map has all the keys needed, and besides only those it may have
        void CheckKeys(const YAML::Node& node, const std::string& where, const std::set<std::string>& needed,
                       const std::set<std::string>& optional = {})
        {
            std::size_t found = 0;
            for (const auto& [key, value] : EntriesOf(node, where))
            {
                if (needed.contains(key))
                {
                    ++found;
                }
                else if (!optional.contains(key))
                {
                    throw SaveError(where + " has an unknown key " + key);
                }
            }
            if (found < needed.size())
            {
                const auto missing = std::ranges::find_if(needed, [&](const std::string& key) { return !node[key]; });
                throw SaveError(where + " has no " + *missing);
            }
        }

        std::string_view Trim(std::string_view text)
        {
            constexpr std::string_view SPACES = " \t\r\n";
            const auto first = text.find_first_not_of(SPACES);
            return first == std::string_view::npos ? std::string_view{}
                                                   : text.substr(first, text.find_last_not_of(SPACES) - first + 1);
        }

        // SetText's ids, each below count
        std::vector<uint16_t> SetOf(const YAML::Node& node, const std::string& where, std::size_t count)
        {
            const std::string text = TextOf(node, where);
            std::string_view rest = Trim(text);
            std::vector<uint16_t> ids;
            if (rest == "none")
            {
                return ids;
            }
            if (rest.ends_with(','))
            {
                rest.remove_suffix(1);
            }
            for (bool more = true; more;)
            {
                const auto comma = rest.find(',');
                const std::string_view run = rest.substr(0, comma);
                const auto dash = run.find('-');
                const uint64_t first = NumberOf(Trim(run.substr(0, dash)), where, count - 1);
                const uint64_t last = dash == std::string_view::npos ? first : NumberOf(Trim(run.substr(dash + 1)), where, count - 1);
                if (last < first || (!ids.empty() && first <= ids.back()))
                {
                    throw SaveError(where + ": '" + std::string(Trim(run)) + "' isn't in rising order");
                }
                for (uint64_t id = first; id <= last; ++id)
                {
                    ids.push_back(static_cast<uint16_t>(id));
                }
                more = comma != std::string_view::npos;
                if (more)
                {
                    rest.remove_prefix(comma + 1);
                }
            }
            return ids;
        }

        // The one YAML document of a whole save
        YAML::Node ParseDocument(std::string_view bytes)
        {
            if (bytes.size() > MAX_BYTES)
            {
                throw SaveError("it is larger than 1 MB");
            }
            // (yaml-cpp takes 0x04 for the file's end)
            if (bytes.find('\0') != std::string_view::npos || bytes.find('\x04') != std::string_view::npos)
            {
                throw SaveError("it has a control character");
            }
            // An editor may leave spaces and line ends after the end mark
            const std::string text(bytes.substr(0, bytes.find_last_not_of(" \t\r\n") + 1));
            if (std::string_view(text).substr(text.find_last_of('\n') + 1) != END_MARK)
            {
                throw SaveError("it has no end mark (...): it was cut off");
            }
            std::vector<YAML::Node> documents;
            try
            {
                documents = YAML::LoadAll(text);
            }
            catch (const YAML::Exception& e)
            {
                throw SaveError(std::string("it isn't YAML: ") + e.what());
            }
            // (The rest would be lost after a ... in the middle)
            if (documents.size() != 1)
            {
                throw SaveError("it isn't one document: it has " + std::to_string(documents.size()));
            }
            return documents[0];
        }
    }

    SaveArchive DescribeArchive(const AssetSource& assets)
    {
        SaveArchive archive;
        archive.new_game = MakeNewGame(assets);
        archive.sub_x = assets.GetNewGameRules().location.position.sub_x;
        archive.sub_y = assets.GetNewGameRules().location.position.sub_y;
        archive.rooms = assets.GetRoomNames();
        archive.chests = assets.GetChestTable().counts;
        for (std::size_t item = 0; item < archive.new_game->inventory.Count(); ++item)
        {
            std::u32string name;
            for (const TextChar& c : assets.GetItemOrMenuString(static_cast<uint16_t>(item)))
            {
                if (!c.control)
                {
                    name.push_back(c.value);
                }
                else if (c.Is(TextChar::Control::BREAKING_SPACE))
                {
                    name.push_back(U' ');
                }
            }
            archive.items.push_back(Utf32ToUtf8(name));
        }
        // A row for each slot; an entry with bit 7 set wears nothing
        const auto layout = assets.GetEquipInventoryLayout();
        for (std::size_t i = 0; i < layout.size(); ++i)
        {
            if (!(layout[i] & 0x80))
            {
                archive.worn[i * archive.worn.size() / layout.size()].insert(layout[i]);
            }
        }
        if (const auto scripts = assets.GetScripts())
        {
            archive.variables = scripts->variables;
        }
        return archive;
    }

    SaveFile::SaveFile(const AssetSource& assets) : SaveFile(DescribeArchive(assets)) {}

    SaveFile::SaveFile(SaveArchive archive_in) : archive(std::move(archive_in))
    {
        for (std::size_t i = 0; i < archive.variables.size(); ++i)
        {
            if (archive.variables[i].lifetime == world::Lifetime::SAVED)
            {
                saved.emplace(script::VariableKey(archive.variables[i].name), i);
            }
        }
        const std::size_t numbers = std::min(CHEST_NUMBERS, archive.new_game->chests.Count());
        for (std::size_t room = 0; room < archive.chests.size(); ++room)
        {
            for (std::size_t place = 0; place < archive.chests[room] && chest_places.size() < numbers; ++place)
            {
                chest_places.emplace_back(static_cast<uint16_t>(room), static_cast<int>(place));
            }
        }
    }

    const SaveFile::Variable* SaveFile::FindSaved(std::string_view key) const
    {
        const auto found = saved.find(key);
        return found == saved.end() ? nullptr : &archive.variables[found->second];
    }

    uint16_t SaveFile::RoomIndex(const std::string& name, const std::string& where) const
    {
        const auto found = std::ranges::find(archive.rooms, name);
        if (found == archive.rooms.end())
        {
            throw SaveError(where + ": this archive has no room " + name);
        }
        return static_cast<uint16_t>(found - archive.rooms.begin());
    }

    std::string SaveFile::Write(const GameState& state, const Kept& kept, std::string_view place) const
    {
        const EntityPosition& at = state.location.position;
        const auto hearts = [](uint16_t health) { return std::to_string(GameRules::DisplayedHearts(health)); };
        const unsigned seconds = state.play_frames / 60;
        char clock[32];
        std::snprintf(clock, sizeof(clock), "%u:%02u:%02u", seconds / 3600, seconds / 60 % 60, seconds % 60);

        std::string text = "# A Landstalker save (docs/save_format.md)\n";
        text += "version: " + std::to_string(VERSION) + "\n";
        text += "location: {room: " + RoomName(archive.rooms.at(state.location.room)) + ", x: " + Hex(static_cast<unsigned>(at.x), 2) +
                ", y: " + Hex(static_cast<unsigned>(at.y), 2) + ", facing: " + FACINGS.at(static_cast<std::size_t>(at.facing)) + "}" +
                Comment(place) + "\n";
        text += "original_room: " + RoomName(archive.rooms.at(state.original_room)) + "\n";
        text += "health: " + Hex(state.health, 4) + "  # " + hearts(state.health) + " of " + hearts(state.max_health) + " hearts\n";
        text += "max_health: " + Hex(state.max_health, 4) + "\n";
        text += "gold: " + std::to_string(state.gold) + "\n";
        text += "status: " + Hex(state.status & AILMENTS, 2) + "\n";
        text += "play_frames: " + std::to_string(state.play_frames) + "  # " + clock + "\n";
        text += "attack_strength: " + Hex(state.transient.combat.pending_hit.strength, 4) + "\n";

        std::string lines;
        for (std::size_t slot = 0; slot < SLOTS.size(); ++slot)
        {
            if (const auto& item = state.equipped[slot]; item && *item != 0) // (0 is the game's "nothing worn")
            {
                lines += std::string("  ") + SLOTS[slot] + ": " + std::to_string(*item) + Comment(archive.items.at(*item)) + "\n";
            }
        }
        text += MapText("equipped", lines);

        lines.clear();
        for (uint16_t item = 0; item < state.inventory.Count(); ++item)
        {
            if (state.inventory.HasCarried(item))
            {
                lines += "  " + std::to_string(item) + ": " + std::to_string(state.inventory.Quantity(item)) +
                         Comment(archive.items.at(item)) + "\n";
            }
        }
        text += MapText("inventory", lines);
        text += "flags:" + SetText(state.flags.SetIds(), true) + "\n";

        std::map<std::string, std::set<int>> chests = kept.chests;
        std::vector<uint16_t> others;
        for (const uint16_t chest : state.chests.SetIds())
        {
            if (chest < chest_places.size())
            {
                const auto& [room, number] = chest_places[chest];
                chests[archive.rooms.at(room)].insert(number);
            }
            else
            {
                others.push_back(chest);
            }
        }
        lines.clear();
        for (const auto& [room, places] : chests)
        {
            lines += "  " + RoomName(room) + ":" + SetText(places, false) + "\n";
        }
        text += MapText("chests", lines);
        if (!others.empty())
        {
            text += "chests_other:" + SetText(others, false) + "\n";
        }
        text += "rooms_visited:" + SetText(state.rooms_visited.SetIds(), false) + "\n";

        std::map<std::string, std::string> values = kept.values;
        for (const auto& [key, value] : state.values)
        {
            const Variable* variable = FindSaved(key);
            values[key] = variable && variable->type == Variable::Type::F64 ? FloatText(value) : std::to_string(value);
        }
        lines.clear();
        for (const auto& [key, value] : values)
        {
            lines += "  " + key + ": " + value + "\n";
        }
        text += MapText("values", lines);
        return text + std::string(END_MARK) + "\n";
    }

    Loaded SaveFile::Read(std::string_view bytes) const
    {
        const YAML::Node save = ParseDocument(bytes);
        if (!save.IsMap() || !save["version"])
        {
            throw SaveError("it has no version");
        }
        // Once there is a second version: an older save's keys become the next version's here, a step a version
        const uint64_t version = NumberOf(save["version"], "version", std::numeric_limits<uint32_t>::max());
        if (version != VERSION)
        {
            throw SaveError("version: it is " + std::to_string(version) + ", and this engine reads " + std::to_string(VERSION));
        }
        CheckKeys(save, "the save",
                  {"version", "location", "original_room", "health", "max_health", "gold", "status", "play_frames", "attack_strength",
                   "equipped", "inventory", "flags", "chests", "rooms_visited", "values"},
                  {"chests_other"});

        const std::shared_ptr<const GameState> new_game = archive.new_game;
        Loaded loaded{GameState(new_game->rules, [new_game](uint16_t item) { return new_game->inventory.MaxQuantity(item); }), {}, {}};
        GameState& state = loaded.state;
        const auto log = [&](std::string line) { loaded.log.push_back(std::move(line)); };
        const auto word = [&](const char* key) { return static_cast<uint16_t>(NumberOf(save[key], key, 0xFFFF)); };

        const YAML::Node location = save["location"];
        CheckKeys(location, "location", {"room", "x", "y", "facing"});
        state.location.room = RoomIndex(TextOf(location["room"], "location.room"), "location.room");
        EntityPosition& at = state.location.position;
        at.x = static_cast<int>(NumberOf(location["x"], "location.x", 0xFF));
        at.y = static_cast<int>(NumberOf(location["y"], "location.y", 0xFF));
        at.sub_x = archive.sub_x;
        at.sub_y = archive.sub_y;
        const auto facing = std::ranges::find(FACINGS, TextOf(location["facing"], "location.facing"));
        if (facing == FACINGS.end())
        {
            throw SaveError("location.facing isn't NE, SE, SW or NW");
        }
        at.facing = static_cast<Facing>(facing - FACINGS.begin());
        state.original_room = RoomIndex(TextOf(save["original_room"], "original_room"), "original_room");

        state.health = word("health");
        state.max_health = word("max_health");
        state.gold = word("gold");
        state.status = static_cast<uint8_t>(NumberOf(save["status"], "status", AILMENTS));
        state.play_frames = static_cast<uint32_t>(NumberOf(save["play_frames"], "play_frames", std::numeric_limits<uint32_t>::max()));
        state.transient.combat.pending_hit.strength = word("attack_strength");

        const YAML::Node equipped = save["equipped"];
        CheckKeys(equipped, "equipped", {}, {SLOTS.begin(), SLOTS.end()});
        for (std::size_t slot = 0; slot < SLOTS.size(); ++slot)
        {
            if (const YAML::Node item = equipped[SLOTS[slot]])
            {
                const std::string where = std::string("equipped.") + SLOTS[slot];
                const auto id = static_cast<uint16_t>(NumberOf(item, where, 0xFFFF));
                // (0 is the game's "nothing worn", which is left out here)
                if (id == 0 || !archive.worn[slot].contains(id))
                {
                    throw SaveError(where + ": item " + std::to_string(id) + " can't be worn there");
                }
                state.equipped[slot] = id;
            }
        }

        std::set<uint16_t> carried; // (1 and 0x1 are one item)
        for (const auto& [key, count] : EntriesOf(save["inventory"], "inventory"))
        {
            const auto item = static_cast<uint16_t>(NumberOf(std::string_view(key), "inventory", state.inventory.Count() - 1));
            const std::string where = "inventory." + std::to_string(item);
            if (!carried.insert(item).second)
            {
                throw SaveError("inventory has item " + std::to_string(item) + " twice");
            }
            const int quantity = static_cast<int>(NumberOf(count, where, 0xFF));
            if (quantity > state.inventory.MaxQuantity(item))
            {
                log(where + ": " + std::to_string(quantity) + " lowered to " + std::to_string(state.inventory.MaxQuantity(item)));
            }
            state.inventory.SetQuantity(item, quantity);
        }

        for (const uint16_t flag : SetOf(save["flags"], "flags", state.flags.Count()))
        {
            state.flags.Set(flag);
        }
        for (const uint16_t room : SetOf(save["rooms_visited"], "rooms_visited", state.rooms_visited.Count()))
        {
            state.rooms_visited.Set(room);
        }

        std::size_t kept_chests = 0;
        for (const auto& [name, node] : EntriesOf(save["chests"], "chests"))
        {
            // (A room the archive hasn't is written back as it is named here)
            if (name.empty() || name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-.") != std::string::npos)
            {
                throw SaveError("chests: '" + name + "' isn't a room's name");
            }
            const auto room = std::ranges::find(archive.rooms, name) - archive.rooms.begin();
            std::set<int> unknown;
            for (const uint16_t place : SetOf(node, "chests." + name, CHEST_NUMBERS))
            {
                const auto chest = std::ranges::find(chest_places, std::pair(static_cast<uint16_t>(room), static_cast<int>(place)));
                if (chest != chest_places.end())
                {
                    state.chests.Set(static_cast<uint16_t>(chest - chest_places.begin()));
                }
                else
                {
                    unknown.insert(unknown.end(), place);
                }
            }
            if (!unknown.empty())
            {
                kept_chests += unknown.size();
                if (kept_chests > MAX_KEPT_CHESTS)
                {
                    throw SaveError("chests: more than " + std::to_string(MAX_KEPT_CHESTS) + " this archive doesn't have");
                }
                log("chests." + name + ": this archive has no chest" + SetText(unknown, false) + " there: kept");
                loaded.kept.chests.emplace(name, std::move(unknown));
            }
        }
        if (const YAML::Node others = save["chests_other"])
        {
            for (const uint16_t chest : SetOf(others, "chests_other", state.chests.Count()))
            {
                // Only Lua sets one that is no chest's. By now it may be a new chest's, which would be empty.
                if (chest < chest_places.size())
                {
                    log("chests_other: " + std::to_string(chest) + " is a chest here: left out");
                }
                else
                {
                    state.chests.Set(chest);
                }
            }
        }

        for (const auto& [key, node] : EntriesOf(save["values"], "values"))
        {
            const std::string prefix = script::VariableKey("");
            if (!key.starts_with(prefix) || !script::VariableNameProblem(std::string_view(key).substr(prefix.size())).empty())
            {
                throw SaveError("values: " + key + " isn't " + prefix + " and a variable's name");
            }
            const std::string text = TextOf(node, "values." + key);
            const Number number = ParseValue(text);
            if (!number.real)
            {
                throw SaveError("values." + key + ": '" + text + "' isn't a number");
            }
            const Variable* variable = FindSaved(key);
            int64_t minimum = 0;
            int64_t maximum = 0;
            if (!variable)
            {
                loaded.kept.values[key] = text;
                log("values." + key + ": this archive doesn't save it: kept");
            }
            else if (variable->type == Variable::Type::F64)
            {
                state.values[key] = script::FloatBits(*number.real);
            }
            else if (number.integer && script::TypeRange(variable->type, minimum, maximum) && *number.integer >= minimum &&
                     *number.integer <= maximum)
            {
                state.values[key] = *number.integer;
            }
            else
            {
                log("values." + key + ": " + text + " doesn't fit its type now: its initial value");
            }
        }
        return loaded;
    }

    GameState SaveFile::AsLoaded(const GameState& state) const
    {
        GameState loaded = state;
        loaded.location.position.sub_x = archive.sub_x;
        loaded.location.position.sub_y = archive.sub_y;
        loaded.location.position.z = 0;
        loaded.status &= AILMENTS;
        for (auto& item : loaded.equipped)
        {
            if (item == 0)
            {
                item.reset();
            }
        }
        loaded.transient = {};
        loaded.transient.combat.pending_hit.strength = state.transient.combat.pending_hit.strength;
        for (auto& [key, value] : loaded.values)
        {
            const Variable* variable = FindSaved(key);
            if (variable && variable->type == Variable::Type::F64 && std::isnan(script::BitsFloat(value)))
            {
                value = script::FloatBits(std::numeric_limits<double>::quiet_NaN());
            }
        }
        return loaded;
    }
}
