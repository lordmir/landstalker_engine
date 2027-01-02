// save_file_archives_test: saves (src/saves/SaveFile.h) in the user's archives. In each: what the
// save file reads of the archive, random states there and back, and the version 1 sample. Between each
// two: a save played on in the other release has the same chests opened, by room, and is itself again
// when it comes home. With scripts and chests added, as a mod does. And against the original: a random
// state saved by the ROM's own SaveGame (system/savegame.asm), run on the 68000 interpreter, and
// through a save file, block by block.
//
// Usage: save_file_archives_test DATA RELEASE=ARCHIVE.zip RELEASE=ROM.bin...

#include "Check.h"
#include "SaveArchives.h"

#include "ArchiveOverlay.h"
#include "combat/CombatOracle.h"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <memory>

namespace
{
    using namespace save_tests;
    using saves::Kept;
    using saves::Loaded;
    using saves::SaveArchive;
    using saves::SaveFile;
    using Chests = std::map<std::string, std::set<int>>;

    struct Release
    {
        std::string name;
        std::string zip;
        std::shared_ptr<const AssetSource> assets;
        SaveArchive archive;
        std::unique_ptr<SaveFile> file;
        std::vector<uint8_t> rom;
    };

    // The opened chests by room, and the kept ones with them
    Chests ByRoom(const SaveArchive& archive, const GameState& state, const Kept& kept)
    {
        Chests opened = kept.chests;
        std::size_t number = 0;
        for (std::size_t room = 0; room < archive.chests.size(); ++room)
        {
            for (std::size_t place = 0; place < archive.chests[room]; ++place, ++number)
            {
                if (state.chests.IsSet(static_cast<uint16_t>(number)))
                {
                    opened[archive.rooms[room]].insert(static_cast<int>(place));
                }
            }
        }
        return opened;
    }

    std::size_t ChestCount(const SaveArchive& archive)
    {
        std::size_t count = 0;
        for (const std::size_t chests : archive.chests)
        {
            count += chests;
        }
        return count;
    }

    // What DescribeArchive reads, against the archive's own files and tables
    void Archive(const Release& release)
    {
        const SaveArchive& archive = release.archive;
        const AssetSource& assets = *release.assets;
        CHECK_EQ(archive.rooms.size(), std::size_t{816});
        CHECK_EQ(archive.chests.size(), archive.rooms.size());
        std::vector<std::size_t> first;
        std::size_t count = 0;
        for (std::size_t room = 0; room < archive.rooms.size(); ++room)
        {
            const std::string& name = archive.rooms[room];
            const YAML::Node yaml = YAML::Load(assets.GetFiles().ReadText("rooms/" + name + ".yaml"))[name]["chests"];
            CHECK_MSG(yaml.IsSequence() && yaml.size() == archive.chests[room], release.name + ": " + name + "'s chests");
            first.push_back(count);
            count += archive.chests[room];
        }
        CHECK_EQ(count, assets.GetChestTable().contents.size());
        // Every chest placed is one of its original room's list; but Room629's reads the table past
        // Room627's start, which has none (tests/ArchiveCheck.cpp: CheckChests)
        int placed = 0;
        std::set<std::string> outside;
        for (std::size_t room = 0; room < archive.rooms.size(); ++room)
        {
            const auto data = assets.GetRoom(static_cast<uint16_t>(room));
            for (const RoomEntity& entity : data.entities)
            {
                if (entity.chest_index)
                {
                    ++placed;
                    const std::size_t original = data.info.original;
                    if (*entity.chest_index < first[original] || *entity.chest_index >= first[original] + archive.chests[original])
                    {
                        outside.insert(archive.rooms[room]);
                    }
                }
            }
        }
        CHECK(placed > 200);
        CHECK_MSG((outside == std::set<std::string>{"Room629"}), release.name + ": chests outside their rooms' lists in " + std::to_string(outside.size()) + " rooms");

        CHECK_EQ(archive.sub_x, 8);
        CHECK_EQ(archive.sub_y, 8);
        CHECK((archive.worn == std::array<std::set<uint16_t>, 4>{{{1, 2, 3, 4}, {9, 10, 11, 12}, {5, 6, 7, 8}, {13, 14, 15, 16}}}));
        CHECK_EQ(archive.items.size(), archive.new_game->inventory.Count());
        CHECK(std::none_of(archive.items.begin(), archive.items.begin() + 62, [](const std::string& item) { return item.empty(); }));
        CHECK(archive.variables.empty());
    }

    void RandomStates(const Release& release)
    {
        // With variables, which no release's archive has
        SaveArchive archive = release.archive;
        archive.variables = MakeVariables();
        const SaveFile file(archive);
        std::mt19937 random(3);
        int wrong = 0;
        std::size_t longest = 0;
        for (int i = 0; i < 200; ++i)
        {
            const GameState state = RandomState(archive, random);
            const std::string text = file.Write(state, {}, release.name);
            const Loaded loaded = file.Read(text);
            wrong += loaded.state == Expected(state, archive) && loaded.kept == Kept{} && loaded.log.empty() ? 0 : 1;
            longest = std::max(longest, text.size());
        }
        CHECK_MSG(wrong == 0, release.name + ": " + std::to_string(wrong) + " of 200 random states don't come back");
        std::printf("%s: %zu chests; the longest of 200 random saves %zu bytes\n", release.name.c_str(), ChestCount(archive), longest);
    }

    // A save from before, in every release's archive
    void Sample(const Release& release, const std::string& text)
    {
        const Loaded loaded = release.file->Read(text);
        const GameState& state = loaded.state;
        CHECK(state.location.room == 597 && state.location.position.x == 0x1B && state.location.position.y == 0x0C);
        CHECK(state.location.position.facing == Facing::SOUTH_WEST && state.original_room == 596);
        CHECK(state.health == 0x2C0 && state.max_health == 0x6FF && state.gold == 1057 && state.status == 1);
        CHECK(state.play_frames == 4082915 && state.transient.combat.pending_hit.strength == 0x180);
        CHECK((state.equipped == std::array<std::optional<uint16_t>, 4>{1, 9, std::nullopt, 13}));
        CHECK(state.inventory.Quantity(0) == 3 && state.inventory.Quantity(29) == 0 && state.inventory.Quantity(30) == Inventory::NEVER_CARRIED);
        CHECK_EQ(state.flags.SetIds().size(), std::size_t{21});
        CHECK_EQ(state.rooms_visited.SetIds().size(), std::size_t{20});
        CHECK((ByRoom(release.archive, state, {}) == Chests{{"Room001", {0}}, {"Room594", {0}}, {"Room754", {0, 1, 2}}}));
        CHECK(state.chests.IsSet(300) && state.chests.IsSet(511));
        CHECK((loaded.kept == Kept{{{"lua.ratio", "0.1"}, {"lua.speed", "3.0"}, {"lua.visits", "12"}}, {}}));
    }

    void Between(const Release& from, const Release& to)
    {
        std::mt19937 random(4);
        int moved = 0;
        int changed = 0;
        int kept = 0;
        for (int i = 0; i < 40; ++i)
        {
            GameState state = RandomState(from.archive, random);
            for (std::size_t chest = ChestCount(from.archive); chest < 256; ++chest)
            {
                state.chests.Clear(static_cast<uint16_t>(chest)); // No chest's, and may be one's there
            }
            const Loaded there = to.file->Read(from.file->Write(state, {}, ""));
            moved += ByRoom(to.archive, there.state, there.kept) == ByRoom(from.archive, state, {}) ? 0 : 1;
            kept += there.kept.chests.empty() ? 0 : 1;
            const Loaded home = from.file->Read(to.file->Write(there.state, there.kept, ""));
            changed += home.state == Expected(state, from.archive) && home.kept == Kept{} ? 0 : 1;
        }
        CHECK_MSG(moved == 0, from.name + " to " + to.name + ": " + std::to_string(moved) + " of 40 saves have other chests opened");
        CHECK_MSG(changed == 0, from.name + " to " + to.name + " and back: " + std::to_string(changed) + " of 40 saves changed");
        // Room069 has a chest in the US, EUR, DE and FR releases alone
        const auto has = [](const Release& release) { return release.archive.chests[69] != 0; };
        CHECK_EQ(kept > 0, has(from) && !has(to));
    }

    // The three chests the design found: in the US, Dahl, the Statue of Gaia and a Life Stock. By their
    // numbers the Japanese game and the beta would show three others empty.
    void KnownChests(const Release& us, const Release& other)
    {
        GameState state = *us.archive.new_game;
        for (const uint16_t chest : {123, 128, 193})
        {
            state.chests.Set(chest);
        }
        const std::string text = us.file->Write(state, {}, "");
        const Loaded there = other.file->Read(text);
        CHECK((ByRoom(other.archive, there.state, there.kept) == Chests{{"Room402", {0}}, {"Room409", {1}}, {"Room694", {0}}}));
        const auto contents = [](const Release& release, const GameState& opened)
        {
            std::vector<uint8_t> items;
            for (const uint16_t chest : opened.chests.SetIds())
            {
                items.push_back(release.assets->GetChestTable().contents.at(chest));
            }
            return items;
        };
        CHECK((contents(us, state) == std::vector<uint8_t>{45, 19, 62}));
        CHECK_MSG(contents(other, there.state) == contents(us, state), other.name + ": the same chests hold the same items");
    }

    // A mod, as the engine opens it: scripts' variables, a second chest in Room001, and
    // Room402's gone
    void Mod(const Release& us)
    {
        const std::string lua = "api: 16\nid: a-mod\nvariables:\n  visits: {type: u16, lifetime: saved, initial: 5}\n"
                                "  speed: {type: f64, lifetime: saved, initial: 1.5}\n  now: {type: u8, lifetime: room, initial: 0}\n";
        const auto chests = [&](const std::string& room, const std::string& list)
        {
            YAML::Node yaml = YAML::Load(us.assets->GetFiles().ReadText("rooms/" + room + ".yaml"));
            yaml[room]["chests"] = YAML::Load(list);
            return YAML::Dump(yaml);
        };
        const auto assets = ArchiveOverlay::Open(us.zip, {{"lua/lua.yaml", lua},
                                                          {"rooms/Room001.yaml", chests("Room001", "[0, 1]")},
                                                          {"rooms/Room402.yaml", chests("Room402", "[]")}});
        CHECK_MSG(assets->GetRoomsError().empty() && assets->GetScriptsError().empty(), assets->GetRoomsError() + assets->GetScriptsError());
        const SaveFile mod(*assets);
        GameState state = *us.archive.new_game;
        for (const uint16_t chest : {0, 123, 128})
        {
            state.chests.Set(chest);
        }
        Loaded loaded = mod.Read(us.file->Write(state, {}, ""));
        // Room402's at 124 was taken out, so Room409's is where it was
        CHECK((loaded.state.chests.SetIds() == std::vector<uint16_t>{0, 128}));
        CHECK((loaded.kept == Kept{{}, {{"Room402", {0}}}}));
        loaded.state.values = {{"lua.visits", 6}, {"lua.speed", script::FloatBits(2.0)}};
        const std::string text = mod.Write(loaded.state, loaded.kept, "");
        CHECK(text.find("values:\n  lua.speed: 2.0\n  lua.visits: 6\n") != std::string::npos);
        CHECK(mod.Read(text).state == mod.AsLoaded(loaded.state) && mod.Read(text).kept == loaded.kept);
        // And without the mod again
        const Loaded without = us.file->Read(text);
        CHECK(without.state == us.file->AsLoaded(state));
        CHECK((without.kept == Kept{{{"lua.speed", "2.0"}, {"lua.visits", "6"}}, {}}));
    }

    // SaveGameRamPtrs (savegame.asm): the 23 blocks the game saves, in order
    struct Block
    {
        const char* name;
        uint32_t address;
        uint16_t bytes;
    };
    constexpr Block BLOCKS[] = {
        {"g_Flags", 0xFF1000, 0x20},
        {"g_Inventory", 0xFF1040, 0x40},
        {"g_ChestOpenFlags", 0xFF1080, 0x40},
        {"Player_X, Player_Y", 0xFF5400, 2},
        {"Player_RotationAndSize", 0xFF5404, 1},
        {"g_CurrentRoom", 0xFF1204, 2},
        {"g_Gold", 0xFF120E, 2},
        {"Player_AttackStrength", 0xFF543C, 2},
        {"Player_CurrentHealth", 0xFF543E, 2},
        {"Player_Defence", 0xFF547C, 2},
        {"Player_MaxHealth", 0xFF547E, 2},
        {"g_RoomVisitedFlags", 0xFF10C0, 0x64},
        {"g_CurrentEquippedItems", 0xFF1BF0, 2},
        {"g_EquippedSword", 0xFF114E, 1},
        {"g_EquippedArmour", 0xFF114F, 1},
        {"g_EquippedBoots", 0xFF1150, 1},
        {"g_EquippedRing", 0xFF1151, 1},
        {"g_FrameCount", 0xFF0FDE, 2},
        {"g_MinuteCount", 0xFF0FE0, 2},
        {"g_HourCount", 0xFF0FE2, 2},
        {"g_AdditionalFlags", 0xFF1020, 0x20},
        {"g_PlayerStatus", 0xFF1146, 1},
        {"g_OriginalRoom", 0xFF1206, 2},
    };
    constexpr uint32_t SAVE_SLOT = 0xFF0010;   // g_SaveSlot
    constexpr uint32_t SAVE_SLOT_1 = 0x200031; // SaveSlot1: every other byte, $800 a slot

    class SaveMachine : public CombatOracle::Machine
    {
    public:
        using Machine::Machine;
        uint32_t Read(uint32_t address, int size) override
        {
            const uint32_t at = (address & 0xFFFFFF) - 0x200000;
            return at < sram.size() ? sram[at] : Machine::Read(address, size); // (The game reads and writes it by bytes)
        }
        void Write(uint32_t address, int size, uint32_t value) override
        {
            const uint32_t at = (address & 0xFFFFFF) - 0x200000;
            if (at < sram.size())
            {
                CHECK_EQ(size, 1);
                sram[at] = static_cast<uint8_t>(value);
                return;
            }
            Machine::Write(address, size, value);
        }
        std::vector<uint8_t> sram = std::vector<uint8_t>(0x4000, 0);
    };

    // state in the game's RAM
    void Put(CombatOracle::Machine& machine, const GameState& state)
    {
        const auto bits = [&](uint32_t address, const FlagSet& set)
        {
            for (std::size_t byte = 0; byte < set.ByteCount(); ++byte)
            {
                machine.SetByte(address + static_cast<uint32_t>(byte), set.Byte(byte));
            }
        };
        bits(0xFF1000, state.flags); // (g_AdditionalFlags follow)
        bits(0xFF1080, state.chests);
        bits(0xFF10C0, state.rooms_visited);
        for (uint16_t item = 0; item < state.inventory.Count(); item += 2)
        {
            machine.SetByte(0xFF1040 + item / 2u, static_cast<uint8_t>(state.inventory.Stored(item + 1) << 4 | state.inventory.Stored(item)));
        }
        machine.SetByte(0xFF5400, static_cast<uint8_t>(state.location.position.x));
        machine.SetByte(0xFF5401, static_cast<uint8_t>(state.location.position.y));
        machine.SetByte(0xFF5404, static_cast<uint8_t>(static_cast<int>(state.location.position.facing) << 6));
        machine.SetWord(0xFF1204, state.location.room);
        machine.SetWord(0xFF120E, state.gold);
        machine.SetWord(0xFF543C, state.transient.combat.pending_hit.strength);
        machine.SetWord(0xFF543E, state.health);
        machine.SetWord(0xFF547E, state.max_health);
        for (std::size_t slot = 0; slot < 4; ++slot)
        {
            machine.SetByte(0xFF114E + static_cast<uint32_t>(slot), static_cast<uint8_t>(state.equipped[slot].value_or(0)));
        }
        machine.SetWord(0xFF0FDE, static_cast<uint16_t>(state.play_frames % 3600));
        machine.SetWord(0xFF0FE0, static_cast<uint16_t>(state.play_frames / 3600 % 60));
        machine.SetWord(0xFF0FE2, static_cast<uint16_t>(state.play_frames / 216000));
        machine.SetByte(0xFF1146, state.status);
        machine.SetWord(0xFF1206, state.original_room);
    }

    // What the ROM's SaveGame writes for a state is what it would write for the one a save file gives
    void Original(const Release& release)
    {
        // movem.l d0-d1/d7-a2,-(sp); move.b (g_SaveSlot).l,d0; bsr.s GetSaveSlotAddress; lea
        // SaveGameRamPtrs(pc),a1; movea.l (a1)+,a2; cmpa.l #0,a2; beq.s; move.w (a1)+,d7
        const auto found = CombatOracle::FindAll(release.rom, {0x48, 0xE7, 0xC1, 0xE0, 0x10, 0x39, 0x00, 0xFF, 0x00, 0x10, 0x61, -1, 0x43, 0xFA,
                                                                 -1, -1, 0x24, 0x59, 0xB5, 0xFC, 0x00, 0x00, 0x00, 0x00, 0x67, -1, 0x3E, 0x19});
        CHECK_MSG(found.size() == 1, release.name + ": SaveGame found " + std::to_string(found.size()) + " times");
        if (found.size() != 1)
        {
            return;
        }
        // The ROM saves these blocks and no others
        std::size_t at = found[0] + 14 + static_cast<std::size_t>(release.rom[found[0] + 14] << 8 | release.rom[found[0] + 15]);
        for (const Block& block : BLOCKS)
        {
            CHECK_MSG(CombatOracle::Long(release.rom, at) == block.address && (release.rom[at + 4] << 8 | release.rom[at + 5]) == block.bytes - 1,
                      release.name + ": SaveGameRamPtrs' " + block.name);
            at += 6;
        }
        CHECK_EQ(CombatOracle::Long(release.rom, at), 0u);

        std::mt19937 random(5);
        for (int i = 0; i < 20; ++i)
        {
            const GameState state = RandomState(release.archive, random);
            const Loaded loaded = release.file->Read(release.file->Write(state, {}, ""));
            std::vector<std::vector<uint8_t>> saved;
            for (const GameState* each : {&state, &loaded.state})
            {
                SaveMachine machine(release.rom);
                const auto slot = static_cast<uint8_t>(i % 4);
                machine.SetByte(SAVE_SLOT, slot);
                Put(machine, *each);
                // What the engine works out again
                machine.SetWord(0xFF547C, static_cast<uint16_t>(random()));
                machine.SetWord(0xFF1BF0, static_cast<uint16_t>(random()));
                machine.Run(static_cast<uint32_t>(found[0]));
                std::vector<uint8_t> bytes;
                for (uint32_t byte = 0; byte < 0x400; ++byte)
                {
                    bytes.push_back(machine.sram[SAVE_SLOT_1 - 0x200000 + slot * 0x800u + byte * 2]);
                }
                saved.push_back(bytes);
            }
            std::size_t byte = 0;
            for (const Block& block : BLOCKS)
            {
                const std::string name = block.name;
                const uint8_t mask = name == "g_PlayerStatus" ? 0x1F : 0xFF; // The rest is the walking code's scratch
                bool same = true;
                for (int k = 0; k < block.bytes; ++k, ++byte)
                {
                    same = same && ((saved[0][byte] ^ saved[1][byte]) & mask) == 0;
                }
                if (name != "Player_Defence" && name != "g_CurrentEquippedItems")
                {
                    CHECK_MSG(same, release.name + ": " + name + " after a save file isn't the original's");
                }
            }
            // The blocks say something: the gold is where the table puts it
            CHECK_EQ(saved[0][0xA5] << 8 | saved[0][0xA6], state.gold);
        }
    }
}

int main(int argc, char** argv)
{
    try
    {
        std::vector<Release> releases;
        for (int i = 2; i < argc; ++i)
        {
            const std::string argument = argv[i];
            const auto equals = argument.find('=');
            const std::string name = argument.substr(0, equals);
            const std::string path = equals == std::string::npos ? "" : argument.substr(equals + 1);
            auto release = std::ranges::find(releases, name, &Release::name);
            if (release == releases.end())
            {
                releases.push_back({});
                releases.back().name = name;
                release = std::prev(releases.end());
            }
            if (path.ends_with(".zip"))
            {
                release->zip = path;
                release->assets = ArchiveOverlay::Open(path);
                release->archive = saves::DescribeArchive(*release->assets);
                release->file = std::make_unique<SaveFile>(*release->assets);
            }
            else
            {
                release->rom = CombatOracle::LoadRom(path);
            }
        }
        if (releases.empty() || std::ranges::any_of(releases, [](const Release& release) { return !release.file || release.rom.empty(); }))
        {
            std::printf("Usage: save_file_archives_test DATA RELEASE=ARCHIVE.zip RELEASE=ROM.bin...\n");
            return 2;
        }
        std::ifstream in(std::string(argv[1]) + "/version1.yaml", std::ios::binary);
        const std::string sample(std::istreambuf_iterator<char>(in), {});
        for (const Release& release : releases)
        {
            Archive(release);
            RandomStates(release);
            Sample(release, sample);
            Original(release);
            for (const Release& other : releases)
            {
                if (&other != &release)
                {
                    Between(release, other);
                }
                if (release.name == "us")
                {
                    KnownChests(release, other);
                }
            }
            if (release.name == "us")
            {
                Mod(release);
            }
        }
    }
    catch (const std::exception& e)
    {
        CHECK_MSG(false, std::string("a save that should be read or written isn't, or an archive: ") + e.what());
    }
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
