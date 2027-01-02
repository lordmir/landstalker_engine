// save_file_test: a save as text (src/saves/SaveFile.h, docs/save_format.md) and saving to a slot
// (src/saves/Saver.h), on a made-up archive of the original's sizes: random states there and back,
// each version's sample file, cuts at every byte, every refusal, what an editor may change, and what
// a mod may change under an old save. Needs no ROM or archive. Its argument: the samples' folder.
//
// Usage: save_file_test DATA

#include "Check.h"
#include "SaveArchives.h"

#include "saves/Saver.h"

#include <cmath>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <optional>

namespace
{
    using namespace save_tests;
    using saves::Kept;
    using saves::Loaded;
    using saves::SaveArchive;
    using saves::SaveError;
    using saves::SaveFile;
    using saves::SaveStep;
    using Type = Variable::Type;

    // The sizes of the original's state, its equip menu, and chests in a few rooms; Room754's come
    // last but one, so that an early room's new chest moves them
    SaveArchive MakeArchive()
    {
        GameStateRules rules;
        rules.flags = 512;
        rules.inventory_items = 64;
        rules.chests = 512;
        rules.rooms_visited = 800;
        SaveArchive archive;
        archive.new_game = std::make_shared<const GameState>(std::make_shared<const GameStateRules>(rules),
                                                              [](uint16_t item) { return static_cast<uint8_t>(item == 52 ? 0 : item == 1 ? 1 : 9); });
        archive.sub_x = 6; // Not the centre, so that they are seen to be the archive's
        archive.sub_y = 7;
        for (int room = 0; room < 816; ++room)
        {
            char name[16];
            std::snprintf(name, sizeof(name), "Room%03d", room);
            archive.rooms.push_back(name);
        }
        archive.chests.assign(archive.rooms.size(), 0);
        for (const auto& [room, count] : {std::pair{1, 1}, {38, 2}, {69, 1}, {594, 1}, {599, 1}, {754, 4}, {815, 1}})
        {
            archive.chests[static_cast<std::size_t>(room)] = static_cast<std::size_t>(count);
        }
        for (int item = 0; item < 64; ++item)
        {
            archive.items.push_back("Item" + std::to_string(item));
        }
        archive.items[0] = "EkeEke";
        archive.items[1] = "Magic Sword";
        archive.items[9] = "Steel Breast";
        archive.items[13] = "Mars Stone";
        archive.items[29] = "Statue of Jypta";
        archive.items[63] = "";
        archive.worn = {{{1, 2, 3, 4}, {9, 10, 11, 12}, {5, 6, 7, 8}, {13, 14, 15, 16}}};
        archive.variables = MakeVariables();
        return archive;
    }

    // What reading text is refused for, or "" if it is read
    std::string Refused(const SaveFile& file, std::string_view text)
    {
        try
        {
            file.Read(text);
        }
        catch (const SaveError& e)
        {
            return e.what();
        }
        return {};
    }

    std::string Replaced(std::string text, const std::string& from, const std::string& to)
    {
        const auto at = text.find(from);
        CHECK_MSG(at != std::string::npos, "the sample has " + from);
        return at == std::string::npos ? text : text.replace(at, from.size(), to);
    }

    std::string FileText(const std::string& path)
    {
        std::ifstream in(path, std::ios::binary);
        CHECK_MSG(in.good(), path);
        return std::string(std::istreambuf_iterator<char>(in), {});
    }

    std::string WindowsLines(const std::string& text)
    {
        std::string out;
        for (const char c : text)
        {
            out += c == '\n' ? std::string("\r\n") : std::string(1, c);
        }
        return out;
    }

    // tests/saves/data/version1.yaml's
    GameState Version1(const SaveArchive& archive)
    {
        GameState state = *archive.new_game;
        state.location = {597, {0x1B, 0x0C, archive.sub_x, archive.sub_y, 0, Facing::SOUTH_WEST}};
        state.original_room = 596;
        state.health = 0x2C0;
        state.max_health = 0x6FF;
        state.gold = 1057;
        state.status = 1;
        state.play_frames = 4082915;
        state.transient.combat.pending_hit.strength = 0x180;
        state.equipped = {1, 9, std::nullopt, 13};
        for (const auto& [item, count] : {std::pair<uint16_t, int>{0, 3}, {1, 1}, {9, 1}, {13, 1}, {29, 0}})
        {
            state.inventory.SetQuantity(item, count);
        }
        for (const uint16_t flag : {0x006, 0x00B, 0x010, 0x011, 0x012, 0x01D, 0x023, 0x027, 0x02A, 0x02B, 0x031, 0x039, 0x03A,
                                    0x03B, 0x03C, 0x04E, 0x04F, 0x100, 0x1D8, 0x1D9, 0x1FF})
        {
            state.flags.Set(flag);
        }
        // Room001's, Room594's and three of Room754's, by the number of the chests before them
        for (const uint16_t chest : {0, 4, 6, 7, 8, 300, 511})
        {
            state.chests.Set(chest);
        }
        state.rooms_visited.Set(0);
        for (uint16_t room = 118; room <= 127; ++room)
        {
            state.rooms_visited.Set(room);
        }
        for (uint16_t room = 488; room <= 495; ++room)
        {
            state.rooms_visited.Set(room);
        }
        state.rooms_visited.Set(799);
        state.values = {{"lua.ratio", script::FloatBits(0.1)}, {"lua.speed", script::FloatBits(3.0)}, {"lua.visits", 12}};
        return state;
    }

    // Each version's sample stays as it was written, and loads for ever
    void Samples(const SaveFile& file, const SaveArchive& archive, const std::string& version1)
    {
        const Loaded loaded = file.Read(version1);
        CHECK(loaded.state == Version1(archive));
        CHECK(loaded.kept == Kept{} && loaded.log.empty());
        CHECK(file.Write(loaded.state, loaded.kept, "Massan/597 Church") == version1); // While 1 is the newest
    }

    void RandomStates(const SaveFile& file, const SaveArchive& archive)
    {
        std::mt19937 random(1);
        int wrong = 0;
        for (int i = 0; i < 400; ++i)
        {
            const GameState state = RandomState(archive, random);
            const GameState expected = Expected(state, archive);
            const std::string text = file.Write(state, {}, "Somewhere");
            const Loaded loaded = file.Read(text);
            const bool right = loaded.state == expected && file.AsLoaded(state) == expected && loaded.kept == Kept{} &&
                               loaded.log.empty() && file.Write(loaded.state, {}, "Somewhere") == text;
            wrong += right ? 0 : 1;
        }
        CHECK_EQ(wrong, 0);
        // Nothing at all: a state just made
        const GameState blank = *archive.new_game;
        const std::string text = file.Write(blank, {}, "");
        CHECK(text == "# A Landstalker save (docs/save_format.md)\n"
                      "version: 1\n"
                      "location: {room: Room000, x: 0x00, y: 0x00, facing: SW}\n"
                      "original_room: Room000\n"
                      "health: 0x0000  # 0 of 0 hearts\n"
                      "max_health: 0x0000\n"
                      "gold: 0\n"
                      "status: 0x00\n"
                      "play_frames: 0  # 0:00:00\n"
                      "attack_strength: 0x0000\n"
                      "equipped: {}\n"
                      "inventory: {}\n"
                      "flags: none\n"
                      "chests: {}\n"
                      "rooms_visited: none\n"
                      "values: {}\n"
                      "...\n");
        CHECK(file.Read(text).state == Expected(blank, archive));
    }

    // A file cut anywhere is refused, but inside its last line end, where nothing is lost
    void Cuts(const SaveFile& file, const std::string& sample, const GameState& state)
    {
        std::vector<std::string> texts{sample};
        std::mt19937 random(2);
        const SaveArchive archive = MakeArchive();
        const GameState late = RandomState(archive, random);
        texts.push_back(file.Write(late, {}, "Somewhere"));
        for (std::size_t i = 0; i < texts.size(); ++i)
        {
            const GameState& whole = i == 0 ? state : late;
            for (const std::string& text : {texts[i], WindowsLines(texts[i])})
            {
                const std::size_t line_end = text.ends_with("\r\n") ? 2 : 1;
                CHECK(file.Read(text).state == Expected(whole, archive));
                int wrong = 0;
                for (std::size_t length = 0; length < text.size(); ++length)
                {
                    const std::string cut = text.substr(0, length);
                    if (length < text.size() - line_end)
                    {
                        wrong += Refused(file, cut).empty() ? 1 : 0;
                    }
                    else
                    {
                        wrong += Refused(file, cut).empty() && file.Read(cut).state == Expected(whole, archive) ? 0 : 1;
                    }
                }
                CHECK_EQ(wrong, 0);
            }
        }
    }

    // One bit changed anywhere is refused or read, never anything else (another exception fails the test)
    void Bits(const SaveFile& file, const std::string& sample)
    {
        int refused = 0;
        for (std::size_t at = 0; at < sample.size(); ++at)
        {
            for (int bit = 0; bit < 8; ++bit)
            {
                std::string text = sample;
                text[at] = static_cast<char>(text[at] ^ (1 << bit));
                refused += Refused(file, text).empty() ? 0 : 1;
            }
        }
        CHECK(refused > static_cast<int>(sample.size()) * 4);
    }

    void Refusals(const SaveFile& file, const std::string& sample)
    {
        struct Case
        {
            const char *from, *to, *says;
        };
        const Case cases[] = {
            {"version: 1\n", "", "has no version"},
            {"version: 1\n", "version: 2\n", "version: it is 2, and this engine reads 1"},
            {"version: 1\n", "version: 0\n", "version: it is 0"},
            {"version: 1\n", "version: one\n", "version: 'one' isn't a number"},
            {"version: 1\n", "version: 4294967296\n", "version: 4294967296 is more than"},
            {"version: 1\n", "version: 1\nversion: 1\n", "the save has version twice"},
            {"gold: 1057", "gold: 1057\nluck: 1", "the save has an unknown key luck"},
            {"gold: 1057", "gold: 1057\ngold: 1058", "the save has gold twice"},
            {"gold: 1057\n", "", "the save has no gold"},
            {"values:\n  lua.ratio: 0.1\n  lua.speed: 3.0\n  lua.visits: 12\n", "", "the save has no values"},
            {"gold: 1057", "gold: 65536", "gold: 65536 is more than 65535"},
            {"gold: 1057", "gold: 18446744073709551616", "gold: '18446744073709551616' isn't a number"},
            {"gold: 1057", "gold: -1", "gold: '-1' isn't a number"},
            {"gold: 1057", "gold: +1", "gold: '+1' isn't a number"},
            {"gold: 1057", "gold: 1057g", "gold: '1057g' isn't a number"},
            {"gold: 1057", "gold: 10 57", "gold: '10 57' isn't a number"},
            {"gold: 1057", "gold: 0x", "gold: '0x' isn't a number"},
            {"gold: 1057", "gold: 1e3", "gold: '1e3' isn't a number"},
            {"gold: 1057", "gold: \"\"", "gold: '' isn't a number"},
            {"gold: 1057", "gold:", "gold isn't a single word"},
            {"gold: 1057", "gold: [1057]", "gold isn't a single word"},
            {"health: 0x02C0", "health: 0x10000", "health: 0x10000 is more than"},
            {"max_health: 0x06FF", "max_health: 0x10000", "max_health: 0x10000 is more than"},
            {"status: 0x01", "status: 0x20", "status: 0x20 is more than 31"},
            {"4082915", "4294967296", "play_frames: 4294967296 is more than"},
            {"0x0180", "0x10000", "attack_strength: 0x10000 is more than"},
            {"{room: Room597, ", "{", "location has no room"},
            {"room: Room597", "room: Room999", "location.room: this archive has no room Room999"},
            {"room: Room597", "room: null", "location.room isn't a single word"},
            {"y: 0x0C", "y: 0x0C, z: 1", "location has an unknown key z"},
            {"x: 0x1B", "x: 256", "location.x: 256 is more than"},
            {"y: 0x0C", "y: 256", "location.y: 256 is more than"},
            {"SW", "S", "location.facing isn't"},
            {"SW", "sw", "location.facing isn't"},
            {"location: {room: Room597, x: 0x1B, y: 0x0C, facing: SW}", "location: Room597", "location isn't a map"},
            {"original_room: Room596", "original_room: 596", "original_room: this archive has no room 596"},
            {"  sword: 1 ", "  sword: 0 ", "equipped.sword: item 0 can't be worn"},
            {"  sword: 1 ", "  sword: 9 ", "equipped.sword: item 9 can't be worn"},
            {"  sword: 1 ", "  sword: 257 ", "equipped.sword: item 257 can't be worn"},
            {"  ring: 13 ", "  boots: 13 ", "equipped.boots: item 13 can't be worn"},
            {"  sword: 1 ", "  sword: ~ ", "equipped.sword isn't a single word"},
            {"  sword: 1 ", "  shield: 1 ", "equipped has an unknown key shield"},
            {"  armour: 9 ", "  sword: 2 ", "equipped has sword twice"},
            {"  0: 3 ", "  64: 3 ", "inventory: 64 is more than 63"},
            {"  0: 3 ", "  EkeEke: 3 ", "inventory: 'EkeEke' isn't a number"},
            {"  0: 3 ", "  0: 256 ", "inventory.0: 256 is more than"},
            {"  0: 3 ", "  0: -1 ", "inventory.0: '-1' isn't a number"},
            {"  0: 3 ", "  0: 3\n  0: 3 ", "inventory has 0 twice"},
            {"  0: 3 ", "  0: 3\n  0x0: 3 ", "inventory has item 0 twice"},
            {"  0: 3 ", "  [0]: 3 ", "a key of inventory isn't a single word"},
            {"0x1FF\n", "0x200\n", "flags: 0x200 is more than 511"},
            {"0x010-0x012", "0x012-0x010", "flags: '0x012-0x010' isn't in rising order"},
            {"0x010-0x012", "0x00B-0x012", "flags: '0x00B-0x012' isn't in rising order"},
            {"0x010-0x012", "0x010-", "flags: '' isn't a number"},
            {"0x010-0x012", "0x010-0x011-0x012", "flags: '0x011-0x012' isn't a number"},
            {"0x010-0x012", "", "flags: '' isn't a number"},
            {"0x010-0x012", "none", "flags: 'none' isn't a number"},
            {"0x100, 0x1D8", "0x100 0x1D8", "flags: '0x100 0x1D8' isn't a number"},
            {"0x1FF\n", "0x1FF,,\n", "flags: '' isn't a number"},
            {"300, 511", "300, 512", "chests_other: 512 is more than 511"},
            {"300, 511", "", "chests_other isn't a single word"},
            {"495, 799", "495, 800", "rooms_visited: 800 is more than 799"},
            {"rooms_visited: 0, ", "rooms_visited: [0, 1]\n# ", "rooms_visited isn't a single word"},
            {"  Room594: 0", "  Room594: 256", "chests.Room594: 256 is more than 255"},
            {"  Room594: 0", "  Room594: 0\n  Room594: 0", "chests has Room594 twice"},
            {"  Room594: 0", "  \"Room 594\": 0", "chests: 'Room 594' isn't a room's name"},
            {"  Room594: 0", "  \"Room\\\"594\": 0", "isn't a room's name"},
            {"  Room594: 0", "  \"\": 0", "chests: '' isn't a room's name"},
            {"  Room594: 0", "  Room594: ~", "chests.Room594 isn't a single word"},
            {"lua.visits: 12", "lua.visits: 12\n  lua.visits: 13", "values has lua.visits twice"},
            {"lua.visits: 12", "lua.visits: [1]", "values.lua.visits isn't a single word"},
            {"lua.visits: 12", "lua.visits: hello", "values.lua.visits: 'hello' isn't a number"},
            {"lua.visits: 12", "lua.visits:", "values.lua.visits isn't a single word"},
            {"lua.visits: 12", "lua.visits: 1e400", "'1e400' isn't a number"},
            {"lua.speed: 3.0", "lua.speed: nan", "'nan' isn't a number"},
            {"lua.speed: 3.0", "lua.speed: inf", "'inf' isn't a number"},
            {"lua.visits", "visits", "values: visits isn't lua."},
            {"lua.visits", "lua.", "values: lua. isn't lua."},
            {"lua.visits", "lua.2", "values: lua.2 isn't lua."},
            {"lua.visits", "lua.a-b", "values: lua.a-b isn't lua."},
            {"values:\n", "...\nvalues:\n", "it isn't one document: it has 2"},
            {"values:\n", "---\nvalues:\n", "it isn't one document"},
            {"values:\n", "values: {\n", "it isn't YAML"},
            {"...\n", "", "it has no end mark"},
            {"...\n", "....\n", "it has no end mark"},
            {"...\n", "...\n# more\n", "it has no end mark"},
            {"...\n", " ...\n", "it has no end mark"},
        };
        for (const Case& c : cases)
        {
            const std::string why = Refused(file, Replaced(sample, c.from, c.to));
            CHECK_MSG(why.find(c.says) != std::string::npos,
                      std::string("'") + c.to + "' for '" + c.from + "' gives '" + why + "', not '" + c.says + "'");
        }
        for (const char* map : {"equipped:\n  sword: 1  # Magic Sword\n  armour: 9  # Steel Breast\n  ring: 13  # Mars Stone\n",
                                "chests:\n  Room001: 0\n  Room594: 0\n  Room754: 0-2\n"})
        {
            const std::string key = std::string(map).substr(0, std::string(map).find(':'));
            CHECK_EQ(Refused(file, Replaced(sample, map, key + ":\n")).find(key + " isn't a map"), std::size_t{0});
            CHECK_EQ(Refused(file, Replaced(sample, map, key + ": none\n")).find(key + " isn't a map"), std::size_t{0});
        }
        CHECK(Refused(file, "").find("no end mark") != std::string::npos);
        CHECK(Refused(file, " \n\r\n").find("no end mark") != std::string::npos);
        CHECK(Refused(file, "...").find("it isn't one document: it has 0") != std::string::npos ||
              Refused(file, "...").find("has no version") != std::string::npos);
        CHECK(Refused(file, "- 1\n...\n").find("has no version") != std::string::npos);
        // (yaml-cpp would take the rest after 0x04 for missing)
        for (const char control : {'\0', '\x04'})
        {
            CHECK(Refused(file, Replaced(sample, "Church", std::string("Ch") + control)).find("control character") != std::string::npos);
        }
        // 1 MB is the most, comments included
        const std::string padding((1 << 20) - sample.size() - 2, 'x');
        CHECK(Refused(file, "#" + padding + "\n" + sample).empty());
        CHECK(Refused(file, "#x" + padding + "\n" + sample).find("larger than 1 MB") != std::string::npos);
        CHECK(!Refused(file, std::string(100000, '[') + "\n...").empty());
    }

    // What an editor may do to a file without changing what it says
    void Accepted(const SaveFile& file, const std::string& sample, const GameState& state)
    {
        const auto first = sample.find("version:");
        const auto second = sample.find("location:");
        const std::string other_order = sample.substr(second, sample.size() - second - 4) + sample.substr(first, second - first) + "...\n";
        const std::string texts[] = {
            WindowsLines(sample),
            sample.substr(0, sample.size() - 1),
            sample + "\n \t\r\n",
            "\xEF\xBB\xBF" + sample,
            other_order,
            Replaced(sample, "0x1D8, 0x1D9, 0x1FF", "0X1d8,0x1D9 ,511 ,"),
            Replaced(sample, "0x010-0x012", "16 -  0x012"),
            Replaced(sample, "0x010-0x012", "0x010, 0x011-0x011, 0x012"),
            Replaced(sample, "gold: 1057", "gold:   0x421   # mine"),
            Replaced(sample, "0x1FF\n", "0x1FF  # all\n"),
            Replaced(sample, "lua.visits: 12", "lua.visits: 0xC"),
            Replaced(sample, "lua.visits: 12", "lua.visits: 12.0"),
            Replaced(sample, "lua.speed: 3.0", "lua.speed: 3"),
            Replaced(sample, "  29: 0  # Statue of Jypta\n", "\n  # a line of mine\n  0x1D: 0\n"),
            Replaced(sample, "equipped:\n  sword: 1  # Magic Sword\n  armour: 9  # Steel Breast\n  ring: 13  # Mars Stone\n",
                     "equipped: {ring: 13, armour: 9, sword: 1}\n"),
            Replaced(sample, "  Room001: 0\n", "  Room001: 0\n  Room002: none\n  Room999: none\n"),
        };
        int number = 0;
        for (const std::string& text : texts)
        {
            const std::string why = Refused(file, text);
            CHECK_MSG(why.empty(), "edit " + std::to_string(number) + " is refused: " + why);
            if (why.empty())
            {
                const Loaded loaded = file.Read(text);
                CHECK_MSG(loaded.state == state && loaded.kept == Kept{} && loaded.log.empty(), "edit " + std::to_string(number) + " reads the same");
            }
            ++number;
        }
        // The largest and smallest values, and more health than the maximum, as the original takes it
        const auto read = [&](const char* from, const char* to) { return file.Read(Replaced(sample, from, to)).state; };
        CHECK_EQ(read("4082915", "4294967295").play_frames, 0xFFFFFFFFu);
        CHECK_EQ(read("4082915", "0xFFFFFFFF").play_frames, 0xFFFFFFFFu);
        CHECK_EQ(read("gold: 1057", "gold: 65535").gold, 0xFFFF);
        CHECK_EQ(read("status: 0x01", "status: 0x1F").status, 0x1F);
        CHECK_EQ(read("health: 0x02C0", "health: 0xFFFF").health, 0xFFFF);
        CHECK_EQ(read("health: 0x02C0", "health: 0").health, 0);
        CHECK_EQ(read("x: 0x1B", "x: 255").location.position.x, 255);
        // (The names, not only that they come back: a save made before must face the same way)
        CHECK(read("facing: SW", "facing: NE").location.position.facing == Facing::NORTH_EAST);
        CHECK(read("facing: SW", "facing: SE").location.position.facing == Facing::SOUTH_EAST);
        CHECK(read("facing: SW", "facing: NW").location.position.facing == Facing::NORTH_WEST);
    }

    // The rooms' chests go by room and place, so that they stay right where their numbers change
    void Chests(const SaveArchive& archive)
    {
        const SaveFile file(archive);
        const auto with = [&](const std::function<void(SaveArchive&)>& change)
        {
            SaveArchive changed = archive;
            change(changed);
            return SaveFile(std::move(changed));
        };
        GameState state = *archive.new_game;
        state.chests.Set(0);    // Room001's
        state.chests.Set(2);    // Room038's second
        state.chests.Set(3);    // Room069's only
        state.chests.Set(9);    // Room754's last
        state.chests.Set(11);   // No chest's: there are 11
        state.chests.Set(400);
        const std::string text = file.Write(state, {}, "");
        CHECK(text.find("chests:\n  Room001: 0\n  Room038: 1\n  Room069: 0\n  Room754: 3\nchests_other: 11, 400\n") != std::string::npos);

        // A chest more in Room001, after its old one: every later number is one up
        const SaveFile more = with([](SaveArchive& a) { a.chests[1] = 2; });
        Loaded loaded = more.Read(text);
        CHECK((loaded.state.chests.SetIds() == std::vector<uint16_t>{0, 3, 4, 10, 400})); // 11 is Room815's now: not opened
        CHECK(loaded.kept == Kept{});
        CHECK(loaded.log.size() == 1 && loaded.log[0].find("chests_other: 11 is a chest here") == 0);

        // Room069's chest gone, as from the US release to the Japanese: kept, and back with it
        const SaveFile fewer = with([](SaveArchive& a) { a.chests[69] = 0; });
        loaded = fewer.Read(text);
        CHECK((loaded.state.chests.SetIds() == std::vector<uint16_t>{0, 2, 8, 11, 400}));
        CHECK((loaded.kept.chests == std::map<std::string, std::set<int>>{{"Room069", {0}}}));
        CHECK(loaded.log.size() == 1 && loaded.log[0].find("chests.Room069") == 0);
        loaded.state.chests.Set(4); // Room599's, opened there
        loaded = file.Read(fewer.Write(loaded.state, loaded.kept, ""));
        CHECK((loaded.state.chests.SetIds() == std::vector<uint16_t>{0, 2, 3, 5, 9, 11, 400}));
        CHECK(loaded.kept == Kept{} && loaded.log.empty());

        // A line a room, and no more rooms than a save can have: a made-up file could fill the memory
        loaded = file.Read(Replaced(text, "  Room001: 0\n", "  Room001: 0\n  Room998: 0-255\n"));
        CHECK(loaded.log.size() == 1 && loaded.kept.chests.at("Room998").size() == 256);
        std::string rooms;
        for (int i = 0; i < 257; ++i)
        {
            rooms += "  x" + std::to_string(i) + ": 0-255\n";
        }
        CHECK(Refused(file, Replaced(text, "  Room001: 0\n", rooms)).find("chests: more than") == 0);

        // One place of a room gone, and a room only the chests name: the other places stay
        const SaveFile shorter = with([](SaveArchive& a) { a.chests[38] = 1; a.rooms[754] = "null"; });
        GameState both = state;
        both.chests.Set(1);
        loaded = shorter.Read(file.Write(both, {}, ""));
        CHECK(loaded.state.chests.IsSet(1));
        CHECK((loaded.kept.chests == std::map<std::string, std::set<int>>{{"Room038", {1}}, {"Room754", {3}}}));
        loaded.state.chests.Set(4); // "null"'s first
        const std::string named = shorter.Write(loaded.state, loaded.kept, "");
        CHECK(named.find("  Room038: 0, 1\n") != std::string::npos);
        const Loaded again = shorter.Read(named);
        CHECK(again.kept == loaded.kept && again.state == shorter.AsLoaded(loaded.state));

        // A chest's number is a byte: more than 256 chests share the numbers' end with none
        const SaveFile many = with([](SaveArchive& a) { a.chests[0] = 250; });
        loaded = many.Read(Replaced(text, "  Room754: 3\n", "  Room754: 0-3\n"));
        CHECK((loaded.state.chests.SetIds() == std::vector<uint16_t>{250, 252, 253, 400}));
        CHECK((loaded.kept.chests == std::map<std::string, std::set<int>>{{"Room754", {0, 1, 2, 3}}}));
        // And no more than the state has flags
        SaveArchive small = archive;
        auto rules = std::make_shared<GameStateRules>(*archive.new_game->rules);
        rules->chests = 8;
        small.new_game = std::make_shared<const GameState>(rules, [](uint16_t) { return uint8_t{9}; });
        loaded = SaveFile(small).Read(Replaced(text, "chests_other: 11, 400\n", ""));
        CHECK((loaded.state.chests.SetIds() == std::vector<uint16_t>{0, 2, 3}));
        CHECK((loaded.kept.chests == std::map<std::string, std::set<int>>{{"Room754", {3}}}));
    }

    // The scripts' values, and what a mod may change under an old save
    void Mods(const SaveArchive& archive, const std::string& sample, const GameState& state)
    {
        const auto declare = [&](std::vector<Variable> variables)
        {
            SaveArchive changed = archive;
            changed.variables = std::move(variables);
            return SaveFile(std::move(changed));
        };
        // None declared (the mod not there), or not saved any more: kept and written back
        for (const SaveFile& file :
             {declare({}), declare({MakeVariable("visits", Type::U32, Lifetime::SESSION), MakeVariable("speed", Type::F64, Lifetime::ROOM)})})
        {
            const Loaded loaded = file.Read(sample);
            CHECK(loaded.state.values.empty() && loaded.log.size() == 3);
            CHECK((loaded.kept.values == std::map<std::string, std::string>{{"lua.ratio", "0.1"}, {"lua.speed", "3.0"}, {"lua.visits", "12"}}));
            const std::string text = file.Write(loaded.state, loaded.kept, "");
            CHECK(SaveFile(archive).Read(text).state == state);
        }
        // One more: it isn't there, so its declared start holds. A kept one beside one in use:
        const SaveFile two = declare({MakeVariable("speed", Type::F64), MakeVariable("more", Type::U8)});
        Loaded loaded = two.Read(sample);
        CHECK(loaded.state.values.size() == 1 && loaded.state.values.contains("lua.speed") && loaded.kept.values.size() == 2);
        loaded.state.values["lua.more"] = 200;
        CHECK(two.Write(loaded.state, loaded.kept, "").find("values:\n  lua.more: 200\n  lua.ratio: 0.1\n  lua.speed: 3.0\n  lua.visits: 12\n") != std::string::npos);

        // Another type: the value if it fits, else the declared start, and the old one isn't kept
        struct Case
        {
            Type type;
            const char* text;
            std::optional<int64_t> value;
        };
        const Case cases[] = {
            {Type::BOOL, "0", 0}, {Type::BOOL, "1", 1}, {Type::BOOL, "2", std::nullopt}, {Type::BOOL, "-1", std::nullopt},
            {Type::U8, "255", 255}, {Type::U8, "256", std::nullopt}, {Type::U8, "-1", std::nullopt}, {Type::U8, "7.0", 7},
            {Type::U8, "7.5", std::nullopt}, {Type::U8, ".nan", std::nullopt}, {Type::U8, ".inf", std::nullopt}, {Type::U8, "0xFF", 255},
            {Type::U16, "65535", 65535}, {Type::U16, "65536", std::nullopt}, {Type::U32, "4294967295", 4294967295},
            {Type::U32, "4294967296", std::nullopt}, {Type::U32, "99999999999999999999", std::nullopt}, {Type::U32, "1e300", std::nullopt},
            {Type::I8, "-128", -128}, {Type::I8, "-129", std::nullopt}, {Type::I16, "-32768", -32768}, {Type::I16, "32768", std::nullopt},
            {Type::I32, "-2147483648", -2147483648LL}, {Type::I32, "2147483648", std::nullopt}, {Type::I32, "-1e3", -1000},
            {Type::F64, "12", script::FloatBits(12.0)}, {Type::F64, "-7", script::FloatBits(-7.0)}, {Type::F64, "0x10", script::FloatBits(16.0)},
            {Type::F64, "-0.0", script::FloatBits(-0.0)}, {Type::F64, "1e-5", script::FloatBits(1e-5)},
            {Type::F64, "12345678901", script::FloatBits(12345678901.0)},
        };
        for (const Case& c : cases)
        {
            const SaveFile file = declare({MakeVariable("visits", c.type)});
            loaded = file.Read(Replaced(sample, "lua.visits: 12", std::string("lua.visits: ") + c.text));
            const auto found = loaded.state.values.find("lua.visits");
            const bool right = c.value ? found != loaded.state.values.end() && found->second == *c.value && loaded.log.size() == 2
                                       : found == loaded.state.values.end() && loaded.log.size() == 3 && !loaded.kept.values.contains("lua.visits");
            CHECK_MSG(right, std::string(script::TypeName(c.type)) + " from " + c.text);
        }

        // Floats to the bit, and written so that they stay floats; any NaN is the one NaN
        const SaveFile file(archive);
        const double infinity = std::numeric_limits<double>::infinity();
        const std::pair<double, const char*> floats[] = {
            {0.0, "0.0"}, {-0.0, "-0.0"}, {3.0, "3.0"}, {0.1, "0.1"}, {1e22, "1e+22"}, {5e-324, "5e-324"}, {-1.5, "-1.5"},
            {std::numeric_limits<double>::max(), "1.7976931348623157e+308"}, {infinity, ".inf"}, {-infinity, "-.inf"}};
        GameState changed = state;
        for (const auto& [value, text] : floats)
        {
            changed.values["lua.speed"] = script::FloatBits(value);
            const std::string written = file.Write(changed, {}, "");
            CHECK_MSG(written.find("lua.speed: " + std::string(text) + "\n") != std::string::npos, text);
            CHECK_MSG(file.Read(written).state == changed, text);
        }
        for (const int64_t bits : {script::FloatBits(std::nan("")), script::FloatBits(-std::nan("")), script::FloatBits(std::nan("")) + 5})
        {
            changed.values["lua.speed"] = bits;
            const std::string written = file.Write(changed, {}, "");
            CHECK(written.find("lua.speed: .nan\n") != std::string::npos);
            const GameState read = file.Read(written).state;
            CHECK(std::isnan(script::BitsFloat(read.values.at("lua.speed"))) && read == file.AsLoaded(changed));
        }

        // A smaller bag, and fewer of everything
        SaveArchive less = archive;
        less.new_game = std::make_shared<const GameState>(archive.new_game->rules, [](uint16_t item) { return uint8_t(item == 0 ? 2 : 9); });
        loaded = SaveFile(less).Read(sample);
        CHECK(loaded.state.inventory.Quantity(0) == 2 && loaded.log.size() == 1 && loaded.log[0] == "inventory.0: 3 lowered to 2");
        less = archive;
        less.rooms[597] = "Church";
        CHECK(Refused(SaveFile(less), sample).find("location.room: this archive has no room Room597") == 0);
        less = archive;
        less.worn[0] = {2, 3};
        CHECK(Refused(SaveFile(less), sample).find("equipped.sword: item 1 can't be worn") == 0);
        auto rules = std::make_shared<GameStateRules>(*archive.new_game->rules);
        rules->flags = 256;
        less = archive;
        less.new_game = std::make_shared<const GameState>(rules, [](uint16_t) { return uint8_t{9}; });
        CHECK(Refused(SaveFile(less), sample).find("flags: 0x100 is more than 255") == 0);
    }

    // Names come from the archive: none may spoil the file
    void Names(const SaveArchive& archive, const GameState& state)
    {
        const SaveFile file(archive);
        for (const char* place : {"Inn\ngold: 9999", "a\rb", "x\xE2\x80\xA8y\xE2\x80\xA9z", "\xC2\x85gold: 1", "bell\x07\x7F", "bad \xFF utf8", "# ... #", "\"{[&*", "..."})
        {
            CHECK_MSG(file.Read(file.Write(state, {}, place)).state == state, place);
        }
        CHECK(file.Write(state, {}, "a\nb\xC2\x85" "c").find("facing: SW}  # a b c\n") != std::string::npos);
        CHECK(file.Write(state, {}, "").find("facing: SW}\n") != std::string::npos);
        CHECK(file.Write(state, {}, "\xE6\x95\x99\xE4\xBC\x9A").find("facing: SW}  # \xE6\x95\x99\xE4\xBC\x9A\n") != std::string::npos);
        for (const char* name : {"null", "-", "--", "true", "0x10", "1e3", "My-Room.2", "none", "Room", "Room12a"})
        {
            SaveArchive changed = archive;
            changed.rooms[597] = changed.items[1] = name;
            changed.rooms[596] = "~";
            changed.rooms[754] = std::string(name) + "x"; // With chests
            const SaveFile renamed(changed);
            const std::string text = renamed.Write(state, {}, name);
            CHECK_MSG(text.find("{room: \"" + std::string(name) + "\",") != std::string::npos, name);
            CHECK_MSG(renamed.Read(text).state == state && renamed.Read(text).kept == Kept{}, name);
        }
        // An item's too: worn, and carried only
        for (const uint16_t item : {1, 29})
        {
            SaveArchive changed = archive;
            changed.items[item] = "a\ngold: 1";
            const SaveFile renamed(changed);
            CHECK(Refused(renamed, renamed.Write(state, {}, "")).empty());
            GameState bare = state;
            bare.inventory.SetQuantity(item, Inventory::NEVER_CARRIED);
            CHECK(Refused(renamed, renamed.Write(bare, {}, "")).empty());
        }
        // The game's 0 in a slot is nothing worn
        GameState zero = state;
        zero.equipped[GameState::SWORD] = uint16_t{0};
        const GameState back = file.Read(file.Write(zero, {}, "")).state;
        CHECK(!back.equipped[GameState::SWORD] && back == file.AsLoaded(zero));
        GameState wrong = state;
        wrong.location.room = 816;
        bool thrown = false;
        try
        {
            file.Write(wrong, {}, "");
        }
        catch (const std::exception&)
        {
            thrown = true;
        }
        CHECK(thrown);
    }

    // A storage whose next writes fail
    class FullStorage : public script::MemoryStorage
    {
    public:
        void Write(std::string_view name, std::string_view data, bool append) override
        {
            ++writes;
            if (full)
            {
                throw script::StorageError("the disk is full");
            }
            MemoryStorage::Write(name, data, append);
        }
        bool full = false;
        int writes = 0;
    };

    void Savers(const SaveArchive& archive, const GameState& state)
    {
        const auto file = std::make_shared<const SaveFile>(archive);
        const auto storage = std::make_shared<FullStorage>();
        const auto store = std::make_shared<saves::SaveStore>(storage, 256);
        std::vector<std::string> log;
        saves::FileSaver saver(file, store, [](uint16_t room) { return "Place " + std::to_string(room); },
                               [&](const std::string& line) { log.push_back(line); });
        CHECK(saver.Step() == SaveStep::FAILED); // Nothing asked yet: never "Finished!"

        // No slot is being played
        saver.Begin(state);
        CHECK(saver.Step() == SaveStep::FAILED && storage->writes == 0);
        CHECK(log.size() == 1 && log[0] == "The game wasn't saved: no save slot is being played");

        const Kept kept{{{"lua.other", "7"}}, {{"Room998", {0, 2}}}};
        saver.SetSlot(3, kept);
        saver.Begin(state);
        CHECK(saver.Step() == SaveStep::SAVED && saver.Step() == SaveStep::SAVED && storage->writes == 1);
        const std::string good = store->Read(3).value_or("");
        CHECK(good == file->Write(state, kept, "Place 597"));
        CHECK(file->Read(good).state == state && file->Read(good).kept == kept);
        CHECK((store->List() == std::vector<int>{3}));

        // A full disk: told, the old save stays, and the next try works
        GameState later = state;
        later.gold = 2000;
        storage->full = true;
        saver.Begin(later);
        CHECK(saver.Step() == SaveStep::FAILED && storage->writes == 2 && store->Read(3) == good);
        CHECK(log.size() == 2 && log[1].find("the disk is full") != std::string::npos);
        storage->full = false;
        saver.Begin(later);
        CHECK(saver.Step() == SaveStep::SAVED && file->Read(*store->Read(3)).state.gold == 2000);

        // States whose text can't be written, is refused, or reads back as something else: the store isn't asked
        const int writes = storage->writes;
        const std::string before = *store->Read(3);
        const auto fails = [&](const char* why, const std::function<void(GameState&)>& change)
        {
            GameState bad = state;
            change(bad);
            saver.Begin(bad);
            CHECK_MSG(saver.Step() == SaveStep::FAILED && storage->writes == writes && store->Read(3) == before, why);
            CHECK_MSG(log.back().find(why) != std::string::npos, log.back() + ", not " + why);
        };
        fails("The game wasn't saved", [](GameState& s) { s.original_room = 816; });
        fails("equipped.sword: item 9 can't be worn there", [](GameState& s) { s.equipped[GameState::SWORD] = uint16_t{9}; });
        fails("doesn't read back", [](GameState& s) { s.values["lua.met"] = 2; });
        fails("doesn't read back", [](GameState& s) { s.values["lua.unknown"] = 2; });
        fails("is more than 255", [](GameState& s) { s.location.position.x = 256; });

        // Kept entries that don't come back as such: this archive has the variable
        saver.SetSlot(3, {{{"lua.visits", "7"}}, {}});
        fails("doesn't read back", [](GameState&) {});

        // Another slot, without the other's kept entries; and none again
        saver.SetSlot(4);
        saver.Begin(state);
        CHECK(saver.Step() == SaveStep::SAVED && file->Read(*store->Read(4)).kept == Kept{} && *store->Read(3) == before);
        // The name is a comment: without it the game is saved all the same
        saves::FileSaver unnamed(file, store, [](uint16_t) -> std::string { throw std::runtime_error("no such string"); },
                                 [&](const std::string& line) { log.push_back(line); });
        unnamed.SetSlot(5);
        unnamed.Begin(state);
        CHECK(unnamed.Step() == SaveStep::SAVED && file->Read(*store->Read(5)).state == state);
        CHECK(log.back().find("no such string") != std::string::npos);
        store->Remove(5);
        saver.SetSlot(std::nullopt);
        saver.Begin(state);
        CHECK(saver.Step() == SaveStep::FAILED);
        // A slot there isn't
        saver.SetSlot(257);
        saver.Begin(state);
        CHECK(saver.Step() == SaveStep::FAILED && (store->List() == std::vector<int>{3, 4}));
    }
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        std::printf("Usage: save_file_test DATA\n");
        return 2;
    }
    try
    {
        const std::string sample = FileText(std::string(argv[1]) + "/version1.yaml");
        const SaveArchive archive = MakeArchive();
        const SaveFile file(archive);
        const GameState state = Version1(archive);
        Samples(file, archive, sample);
        RandomStates(file, archive);
        Cuts(file, sample, state);
        Bits(file, sample);
        Refusals(file, sample);
        Accepted(file, sample, state);
        Chests(archive);
        Mods(archive, sample, state);
        Names(archive, state);
        Savers(archive, state);
    }
    catch (const std::exception& e)
    {
        CHECK_MSG(false, std::string("a save that should be read or written isn't: ") + e.what());
    }
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
