// archive_check: an assets archive as extract_assets makes it has what the engine requires of it, and
// the engine (AssetSource) refuses it, naming the file, when one of those files is missing or holds
// what the game's code can't mean:
// - the warp pads' and the rooms' music (rooms/room_effects.yaml's warp_pad, sound/room_music.yaml);
// - the equipment's rules (entities/equipment.yaml) and the player's colours they select;
// - the inventory's tables (entities/inventory.bin, equip_inventory.bin), their entries items of
//   entities/entities.yaml;
// - the Nole warp's colours (graphics/palettes/KazaltWarpPalette.yaml);
// - the game state's (state/state.yaml, new_game.yaml, flag_names.yaml), the music's flags, the
//   spawn rules' Life Stock and item limit, the rooms' visited and Life Stock flags within the state's
//   sizes, and what the engine's item rules take for granted: no gear's item id is 0 (the state's
//   empty slot), and no entity type but the items is drawn with the item sprite (InitialiseSprites
//   counts earlier items by that sprite: the engine counts the item entities).
// liblandstalker's reads of the state's values from each ROM, and the refusals of a state file that
// is missing or names what the game hasn't, are ll_state_read_test's.
// The values are those of the six releases (the same in each), read byte by byte from their ROMs by
// liblandstalker's own test (code_tables_read_test). The archives are the user's, given as
// arguments, and read in memory: nothing is written to them. Not run by ctest.
//
//   archive_check ARCHIVE.zip...

#include "ArchiveOverlay.h"
#include "Check.h"
#include "InventoryModel.h"
#include "NewGame.h"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <vector>

namespace
{
    // The releases' values
    const std::vector<uint8_t> TRACKS = {0x25, 0x03, 0x13, 0x01, 0x02, 0x21, 0x23, 0x1D, 0x13, 0x26,
                                         0x27, 0x0A, 0x14, 0x2B, 0x2A, 0x22, 0x15, 0x29, 0xFD, 0xFF};
    constexpr uint8_t TREE_WARP_TRACK = 0x1D;
    constexpr uint16_t NOLE_WARP_ROOM = 170;
    const std::vector<uint16_t> SWORD_ITEMS = {0, 1, 3, 2, 4, 5};
    const std::vector<uint16_t> ARMOUR_ITEMS = {0, 9, 10, 11, 12, 0};
    const std::map<uint16_t, uint16_t> ARMOUR_DEFENCE = {{9, 0xE6}, {10, 0xCC}, {11, 0xB3}, {12, 0x80}};
    constexpr uint16_t DEFAULT_DEFENCE = 0x100;
    constexpr std::size_t INVENTORY_BYTES = 40;
    constexpr std::size_t KAZALT_STEPS = 9;
    // The game state's (brief section 2: the same in every release)
    constexpr uint16_t STATE_FLAGS = 512;
    constexpr uint16_t INVENTORY_ITEMS = 64;
    constexpr uint16_t CHESTS = 512;
    constexpr uint16_t ROOMS_VISITED = 800;
    constexpr uint16_t INTRO_FLAG = 0x13B;
    constexpr uint16_t LIFE_STOCK_ITEM = 62;
    constexpr uint16_t LIFE_STOCK_MAX_HEALTH = 0x62FF;
    constexpr uint16_t ITEM_LIMIT_EXEMPT_ROOM = 421;
    // LifestockSoldFlags: room -> flag
    const std::map<uint16_t, uint16_t> LIFESTOCK_FLAGS = {{596, 352}, {608, 353}, {615, 354}, {733, 355},
                                                          {517, 356}, {526, 357}, {720, 359}};

    bool Has(const std::string& text, const std::string& part)
    {
        return text.find(part) != std::string::npos;
    }

    // what refused, naming file
    void CheckRefused(const std::string& error, const std::string& file, const std::string& what)
    {
        CHECK_MSG(!error.empty() && Has(error, file), what + ": refused, naming " + file + " (\"" + error + "\")");
    }

    std::string Text(const ZipFiles& files, const std::string& path)
    {
        return files.ReadText(path);
    }

    void CheckValues(const std::filesystem::path& zip)
    {
        const ZipFiles files(zip);
        const auto assets = ArchiveOverlay::Open(zip);
        CHECK_MSG(assets->GetRoomsError().empty() && assets->GetRoomCount() > 0, "rooms read: " + assets->GetRoomsError());
        CHECK_MSG(assets->GetEntitiesError().empty(), "entities read: " + assets->GetEntitiesError());
        CHECK_MSG(assets->GetPhysicsError().empty(), "physics read: " + assets->GetPhysicsError());
        CHECK_MSG(assets->GetEquipmentError().empty(), "equipment read: " + assets->GetEquipmentError());
        if (!assets->GetRoomsError().empty() || !assets->GetEquipmentError().empty() || !assets->GetEntitiesError().empty())
        {
            return;
        }

        // The music, and each room's: its bgm's track. The Nole warp's pads in its room alone.
        const RoomMusic& music = assets->GetRoomMusic();
        CHECK(music.tracks == TRACKS);
        CHECK_EQ(music.tree_warp_track, TREE_WARP_TRACK);
        const YAML::Node names = YAML::Load(Text(files, "rooms/rooms.yaml"))["rooms"];
        std::set<uint16_t> nole_rooms;
        int tree_rooms = 0;
        for (uint16_t index = 0; index < assets->GetRoomCount(); ++index)
        {
            const std::string name = names[index].as<std::string>();
            const int bgm = YAML::Load(Text(files, "rooms/" + name + ".yaml"))[name]["bgm"].as<int>();
            const std::string error = Thrown([&] {
                const RoomGraphics room = assets->GetRoom(index);
                CHECK_MSG(room.info.music == TRACKS.at(static_cast<std::size_t>(bgm)), name + " plays its bgm's track");
                if (room.info.nole_warp_pad) nole_rooms.insert(index);
                tree_rooms += room.info.music == TREE_WARP_TRACK;
            });
            CHECK_MSG(error.empty(), name + " reads: " + error);
        }
        CHECK(nole_rooms == std::set<uint16_t>{NOLE_WARP_ROOM});
        CHECK(tree_rooms > 0);

        // The equipment, and the colours its lists select: an item's first entry
        const EquipmentRules& rules = assets->GetEquipmentRules();
        CHECK(rules.sword_palette_items == SWORD_ITEMS);
        CHECK(rules.armour_palette_items == ARMOUR_ITEMS);
        CHECK(rules.armour_defence == ARMOUR_DEFENCE);
        CHECK_EQ(rules.default_armour_defence, DEFAULT_DEFENCE);
        CHECK_EQ(rules.ArmourDefence(11), 0xB3);
        CHECK_EQ(rules.ArmourDefence(0), DEFAULT_DEFENCE);
        CHECK_EQ(rules.ArmourDefence(13), DEFAULT_DEFENCE);
        const auto player = assets->GetPalette("DefaultPlayerPal");
        for (std::size_t n = 0; n < SWORD_ITEMS.size(); ++n)
        {
            const auto first = std::find(SWORD_ITEMS.begin(), SWORD_ITEMS.end(), SWORD_ITEMS[n]) - SWORD_ITEMS.begin();
            const auto pair = assets->GetPalette("SwordPalSwaps_" + std::to_string(first));
            const auto colours = assets->GetPlayerPalette(SWORD_ITEMS[n], 0);
            CHECK_MSG(colours[13] == pair[0] && colours[14] == pair[1], "sword " + std::to_string(SWORD_ITEMS[n]) + "'s colours");
            CHECK_MSG(colours[1] == player[1] && colours[10] == player[10] && colours[15] == player[15], "the player's own colours");
        }
        for (std::size_t n = 0; n < ARMOUR_ITEMS.size(); ++n)
        {
            const auto first = std::find(ARMOUR_ITEMS.begin(), ARMOUR_ITEMS.end(), ARMOUR_ITEMS[n]) - ARMOUR_ITEMS.begin();
            const auto pair = assets->GetPalette("ArmourPalSwaps_" + std::to_string(first));
            const auto colours = assets->GetPlayerPalette(0, ARMOUR_ITEMS[n]);
            CHECK_MSG(colours[11] == pair[0] && colours[12] == pair[1], "armour " + std::to_string(ARMOUR_ITEMS[n]) + "'s colours");
        }
        // The Fireproof sword pair, which the end credits' coin drop selects (the engine's own table
        // gave it the default's)
        CHECK(assets->GetPlayerPalette(5, 0)[13] == assets->GetPalette("SwordPalSwaps_5")[0]);
        CheckRefused(Thrown([&] { assets->GetPlayerPalette(0, 13); }), "entities/equipment.yaml", "an armour the rules give no colours");

        // The inventory: its items, $FF for an empty slot; the Equip grid's 20 entries
        const auto bytes = files.ReadRequired("entities/inventory.bin");
        CHECK_EQ(bytes.size(), INVENTORY_BYTES);
        const auto items = assets->GetInventoryItems();
        CHECK_EQ(items.size(), static_cast<std::size_t>(std::count_if(bytes.begin(), bytes.end(), [](uint8_t b) { return b != 0xFF; })));
        CHECK(std::find(items.begin(), items.end(), 0xFF) == items.end());
        const auto layout = assets->GetEquipInventoryLayout();
        const auto layout_bytes = files.ReadRequired("entities/equip_inventory.bin");
        CHECK(std::equal(layout.begin(), layout.end(), layout_bytes.begin(), layout_bytes.end()));

        CHECK_EQ(assets->GetKazaltWarpPalette().size(), KAZALT_STEPS);
    }

    // The game state's data, and what the engine's use of it takes for granted
    void CheckState(const std::filesystem::path& zip)
    {
        const auto assets = ArchiveOverlay::Open(zip);
        CHECK_MSG(assets->GetGameStateError().empty(), "the game state reads: " + assets->GetGameStateError());
        if (!assets->GetGameStateError().empty() || !assets->GetEntitiesError().empty())
        {
            return;
        }
        const GameStateRules& rules = assets->GetGameStateRules();
        CHECK_EQ(rules.flags, STATE_FLAGS);
        CHECK_EQ(rules.inventory_items, INVENTORY_ITEMS);
        CHECK_EQ(rules.chests, CHESTS);
        CHECK_EQ(rules.rooms_visited, ROOMS_VISITED);
        CHECK_EQ(rules.scratch_flag_byte, 0x01);
        CHECK_EQ(rules.duel_flag, 0x02F);
        CHECK_EQ(rules.gold_limit, 0xFFFF);
        CHECK_EQ(rules.sword_charge_full, 0x3200);
        CHECK_EQ(rules.life_stock_item, LIFE_STOCK_ITEM);
        CHECK_EQ(rules.life_stock_max_health_gain, 0x100);
        CHECK_EQ(rules.life_stock_health_gain, 0x100);
        CHECK_EQ(rules.hud_item, 0); // EkeEke
        const FlagNames& names = assets->GetFlagNames();
        CHECK(names.count(INTRO_FLAG) && names.at(INTRO_FLAG) == "INTRO_IN_PROGRESS");
        CHECK(!names.empty() && names.rbegin()->first < rules.flags);

        // A new game, after the intro: 4 hearts, the Statue of Jypta used up, the intro's flag clear,
        // the chicken toss's best round 3, in Room148 facing south-west
        const auto state = MakeNewGame(*assets);
        CHECK_EQ(state->health, 0x3FF);
        CHECK_EQ(state->max_health, 0x3FF);
        CHECK_EQ(state->gold, 0);
        CHECK_EQ(state->inventory.Quantity(29), 0);
        CHECK(!state->flags.IsSet(INTRO_FLAG));
        CHECK_EQ(state->flags.Byte(0x3B), 3);
        CHECK(state->flags.SetIds() == (std::vector<uint16_t>{0x3B * 8, 0x3B * 8 + 1}));
        CHECK_EQ(state->location.room, 148);
        CHECK(state->location.position == (EntityPosition{0x20, 0x26, 8, 8, 0x90, Facing::SOUTH_WEST}));
        CHECK(std::all_of(state->equipped.begin(), state->equipped.end(), [](const auto& slot) { return !slot; }));

        // The music's story flags, and the spawn rules' Life Stock and item limit
        const RoomMusic& music = assets->GetRoomMusic();
        CHECK_EQ(music.silent_while_flag, INTRO_FLAG);
        CHECK((music.swaps[0] == RoomMusic::Swap{0x23, 0x015, 0x24}));
        CHECK((music.swaps[1] == RoomMusic::Swap{0x13, 0x144, 0x12}));
        const EntitySpawnRules& spawn = assets->GetEntitySpawnRules();
        CHECK_EQ(spawn.life_stock_item, LIFE_STOCK_ITEM);
        CHECK_EQ(spawn.life_stock_max_health, LIFE_STOCK_MAX_HEALTH);
        CHECK_EQ(spawn.item_limit_exempt_room, ITEM_LIMIT_EXEMPT_ROOM);

        // Every room's flags within the state's sizes (GetRoom refuses one past them), every room
        // with a visited flag, and the Life Stock rooms' sold flags
        std::size_t visited = 0;
        for (uint16_t index = 0; index < assets->GetRoomCount(); ++index)
        {
            const std::string error = Thrown([&] {
                const RoomGraphics room = assets->GetRoom(index);
                visited += room.info.visit_flag.has_value();
                CHECK(!room.info.visit_flag || *room.info.visit_flag < rules.rooms_visited);
                CHECK(!room.info.lifestock_flag || *room.info.lifestock_flag < rules.flags);
                const auto sold = LIFESTOCK_FLAGS.find(index);
                if (sold != LIFESTOCK_FLAGS.end())
                {
                    CHECK_MSG(room.info.lifestock_flag == sold->second, room.info.name + "'s Life Stock sold flag");
                }
            });
            CHECK_MSG(error.empty(), "room " + std::to_string(index) + " reads: " + error);
        }
        CHECK_EQ(visited, assets->GetRoomCount());

        // No gear is item 0, the state's (and the game's) empty slot: the Equip grid's entries but
        // those that wear nothing (bit 7)
        for (const uint8_t entry : assets->GetEquipInventoryLayout())
        {
            CHECK_MSG((entry & InventoryModel::EQUIP_NOTHING) || (entry & 0x7F) != 0, "an Equip grid entry is item 0");
        }
    }

    // Each file taken away, or holding what the code can't mean, is refused, naming the file
    void CheckRefusals(const std::filesystem::path& zip)
    {
        const auto open = [&](ArchiveOverlay::Changes changes) { return ArchiveOverlay::Open(zip, std::move(changes)); };
        const auto rooms_refused = [&](ArchiveOverlay::Changes changes, const std::string& file, const std::string& what)
        {
            const auto assets = open(std::move(changes));
            CHECK_MSG(assets->GetRoomCount() == 0, what + ": no rooms");
            CheckRefused(assets->GetRoomsError(), file, what);
            CheckRefused(Thrown([&] { assets->GetRoomMusic(); }), file, what + " (the music)");
        };
        const auto equipment_refused = [&](ArchiveOverlay::Changes changes, const std::string& file, const std::string& what)
        {
            const auto assets = open(std::move(changes));
            CheckRefused(assets->GetEquipmentError(), file, what);
            CheckRefused(Thrown([&] { assets->GetPlayerPalette(); }), file, what + " (the player's colours)");
            CHECK_MSG(assets->GetRoomsError().empty() && assets->GetEntitiesError().empty() && assets->GetPhysicsError().empty(),
                      what + ": the rest reads");
        };
        const std::string effects = "rooms/room_effects.yaml", music = "sound/room_music.yaml";
        // The music's flag tests, as the game's, after the tracks the cases below change
        const std::string flags = "silent_while_flag: 0x13B\nswaps: [{track: 0x23, flag: 0x015, plays: 0x24}, "
                                  "{track: 0x13, flag: 0x144, plays: 0x12}]\n";
        const std::string equipment = "entities/equipment.yaml";
        const std::string inventory = "entities/inventory.bin", layout = "entities/equip_inventory.bin";

        // Rooms: the effects and the music, both required
        rooms_refused({{effects, std::nullopt}}, effects, "no room effects");
        rooms_refused({{effects, "Room170: {warp_pad: tree_warp}\n"}}, effects, "a warp pad effect there isn't");
        rooms_refused({{effects, "Room170: {warp_pad: nole_warp}\nRoom170: {warp_pad: nole_warp}\n"}}, effects, "a room twice");
        rooms_refused({{effects, "Room170: {warp_pad: nole_warp, warp_pad: nole_warp}\n"}}, effects, "an effect twice");
        rooms_refused({{music, std::nullopt}}, music, "no room music");
        rooms_refused({{music, "tracks: [0x25, 0x50]\ntree_warp_track: 0x1D\n" + flags}}, music, "a sound effect for music");
        rooms_refused({{music, "tracks: [0x25, 0x00]\ntree_warp_track: 0x1D\n" + flags}}, music, "track 0");
        rooms_refused({{music, "tracks: []\ntree_warp_track: 0x1D\n" + flags}}, music, "no tracks");
        rooms_refused({{music, "tracks: [0x25]\n" + flags}}, music, "no tree warp track");
        rooms_refused({{music, "tracks: [0x25]\ntree_warp_track: 0xF0\n" + flags}}, music, "a tree warp track that isn't one");
        rooms_refused({{music, "tracks: [0x25]\ntree_warp_track: 0x1D\nfade: 1\n" + flags}}, music, "a key there isn't");
        rooms_refused({{music, "{}\n"}}, music, "empty room music");
        {
            // A room whose music index has no track (Room170's is 1): the room is refused
            const auto assets = open({{music, "tracks: [0x25]\ntree_warp_track: 0x1D\n" + flags}});
            CHECK(assets->GetRoomsError().empty());
            CheckRefused(Thrown([&] { assets->GetRoom(NOLE_WARP_ROOM); }), "Room170.yaml", "a room whose music index has no track");
            // And with more tracks than the game's, made-up music, the tree warp is that track's
            const auto made_up = open({{music, "tracks: [0x25, 0x03, 0x13, 0x01, 0x02, 0x21, 0x23, 0x1D, 0x13, 0x26, 0x27, 0x0A,"
                                               " 0x14, 0x2B, 0x2A, 0x22, 0x15, 0x29, 0xFD, 0xFF, 0x40]\ntree_warp_track: 0x03\n" + flags}});
            CHECK_EQ(made_up->GetRoomMusic().tree_warp_track, 0x03);
            CHECK_EQ(made_up->GetRoomMusic().tracks.size(), 21u);
        }

        // Equipment
        equipment_refused({{equipment, std::nullopt}}, equipment, "no equipment rules");
        const std::string defence = "armour_defence: {default: 0x100, items: {9: 0xE6, 10: 0xCC, 11: 0xB3, 12: 0x80}}\n";
        equipment_refused({{equipment, defence + "sword_palette_items: [1, 3]\narmour_palette_items: [0, 9]\n"}}, equipment,
                          "a list without nothing worn");
        equipment_refused({{equipment, defence + "sword_palette_items: [0, 1, 3, 2, 4, 5, 6]\narmour_palette_items: [0, 9]\n"}},
                          "SwordPalSwaps_6", "a sword whose colours there aren't");
        equipment_refused({{equipment, defence + "sword_palette_items: [0, 1, 3]\narmour_palette_items: [0, 9, 256]\n"}}, equipment,
                          "an item that can't be one");
        equipment_refused({{equipment, defence + "sword_palette_items: [0]\n"}}, equipment, "no armour list");
        equipment_refused({{equipment, defence + "sword_palette_items: [0]\narmour_palette_items: [0]\nshield: 1\n"}}, equipment,
                          "a key there isn't");
        equipment_refused({{equipment, "armour_defence: {default: 0x100, items: {9: 0xE6, 9: 0xCC}}\nsword_palette_items: [0]\n"
                                       "armour_palette_items: [0]\n"}}, equipment, "an armour twice");
        equipment_refused({{equipment, "armour_defence: {items: {}}\nsword_palette_items: [0]\narmour_palette_items: [0]\n"}},
                          equipment, "no default defence");
        equipment_refused({{"graphics/palettes/SwordPalSwaps_3.yaml", std::nullopt}}, "SwordPalSwaps_3", "a sword's colours taken away");
        {
            // Lists of any length, whose repeated items select nothing, read
            const auto assets = open({{equipment, defence + "sword_palette_items: [0, 1, 0, 0, 0, 0, 0, 0, 0]\n"
                                                            "armour_palette_items: [0]\n"}});
            CHECK_MSG(assets->GetEquipmentError().empty(), "repeated items need no colours: " + assets->GetEquipmentError());
            CheckRefused(Thrown([&] { assets->GetPlayerPalette(3, 0); }), equipment, "a sword the lists don't hold");
        }

        // The inventory's tables: required, their entries items
        const ZipFiles files(zip);
        std::string items = Text(files, inventory);
        CheckRefused(Thrown([&] { open({{inventory, std::nullopt}})->GetInventoryItems(); }), inventory, "no Use menu items");
        items[3] = 0x7E; // No entity type 0xC0 + 0x7E
        CheckRefused(Thrown([&] { open({{inventory, items}})->GetInventoryItems(); }), inventory, "a Use menu item that isn't one");
        CheckRefused(Thrown([&] { open({{inventory, std::string(1, '\x40')}})->GetInventoryItems(); }), inventory,
                     "a Use menu item past the items");
        CheckRefused(Thrown([&] { open({{inventory, std::nullopt}, {"entities/entities.yaml", std::nullopt}})->GetInventoryItems(); }),
                     inventory, "no Use menu items");
        CheckRefused(Thrown([&] { open({{"entities/entities.yaml", std::nullopt}})->GetInventoryItems(); }), "entities.yaml",
                     "Use menu items without the entity types");
        const std::string grid = Text(files, layout);
        CheckRefused(Thrown([&] { open({{layout, std::nullopt}})->GetEquipInventoryLayout(); }), layout, "no Equip menu grid");
        CheckRefused(Thrown([&] { open({{layout, grid.substr(1)}})->GetEquipInventoryLayout(); }), layout, "an Equip grid too small");
        CheckRefused(Thrown([&] { open({{layout, grid + grid}})->GetEquipInventoryLayout(); }), layout, "an Equip grid too big");
        std::string bad_grid = grid;
        bad_grid[2] = static_cast<char>(0xFE); // A default naming item $7E
        CheckRefused(Thrown([&] { open({{layout, bad_grid}})->GetEquipInventoryLayout(); }), layout, "an Equip grid entry that isn't an item");
        CHECK_MSG(Thrown([&] { open({{inventory, std::string("\xFF\x00\xFF", 3)}})->GetInventoryItems(); }).empty(),
                  "a Use menu of any length");

        // Only items are drawn with the item sprite (InitialiseSprites counts the earlier items by it):
        // an entity type that isn't one given it is refused, naming the file
        {
            const std::string entities = "entities/entities.yaml";
            const YAML::Node spawn_rules = YAML::Load(Text(files, "entities/spawn_rules.yaml"));
            const std::string item_sprite = spawn_rules["item"]["sprite"].as<std::string>();
            std::string types = Text(files, entities);
            const std::string first_sprite = "sprite: ";
            const auto at = types.find(first_sprite);
            CHECK(at != std::string::npos);
            if (at != std::string::npos)
            {
                const auto end = types.find_first_of("\n #", at + first_sprite.size());
                types.replace(at + first_sprite.size(), end - at - first_sprite.size(), item_sprite);
                const auto assets = open({{entities, types}});
                CheckRefused(assets->GetEntitiesError(), entities, "a type that isn't an item, with the item sprite");
            }
        }

        // The sound: every file the bank mapping names, and the samples, required (a slot without its
        // track would play nothing)
        {
            const YAML::Node mapping = YAML::Load(Text(files, "sound/bank_mapping.yaml"));
            const std::string track = "sound/music/" + mapping["music_slots"].begin()->second.as<std::string>() + ".yaml";
            const std::string effect = "sound/sfx/" + mapping["sfx_slots"].begin()->second.as<std::string>() + ".yaml";
            CHECK_MSG(Thrown([&] { open({})->GetSoundBank(); }).empty(), "the sound bank reads");
            for (const std::string& file : {track, effect, std::string("sound/pcm/samples.yaml"), std::string("sound/pcm/pcmbank1.bin")})
            {
                CheckRefused(Thrown([&] { open({{file, std::nullopt}})->GetSoundBank(); }), file, "no " + file);
            }
            CheckRefused(Thrown([&] { open({{"sound/bank_mapping.yaml", "music_slots: {0x0: music00}\n"}})->GetSoundBank(); }),
                         "sfx_slots", "a bank mapping without its effects");
        }

        // The Nole warp's colours: read with the rooms, which aren't without them
        const std::string kazalt = "graphics/palettes/KazaltWarpPalette.yaml";
        rooms_refused({{kazalt, std::nullopt}}, kazalt, "no Nole warp colours");
        CheckRefused(Thrown([&] { open({{kazalt, std::nullopt}})->GetKazaltWarpPalette(); }), kazalt, "no Nole warp colours (the colours)");
        rooms_refused({{kazalt, "steps:\n  - [\"#000000\", \"#000000\"]\n"}}, kazalt, "a single step of Nole warp colours");
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: %s ARCHIVE.zip...\n", argv[0]);
        return 2;
    }
    for (int i = 1; i < argc; ++i)
    {
        const int failed = check::failed;
        try
        {
            CheckValues(argv[i]);
            CheckState(argv[i]);
            CheckRefusals(argv[i]);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, std::string("threw: ") + e.what());
        }
        std::printf("%s: %s\n", argv[i], check::failed == failed ? "passed" : "FAILED");
    }
    std::printf("archive_check: %d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed ? 1 : 0;
}
