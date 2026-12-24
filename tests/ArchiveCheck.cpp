// archive_check: an assets archive as extract_assets makes it has what the engine requires of it, and
// the engine (AssetSource) refuses it, naming the file, when one of those files is missing or holds
// what the game's code can't mean:
// - the warp pads' and the rooms' music (rooms/room_effects.yaml's warp_pad, sound/room_music.yaml);
// - each room's has_warp_tree (BigTreeLocations) as its file says, the releases' ten rooms, and a
//   value that isn't true or false, or none, refused;
// - the equipment's rules (entities/equipment.yaml) and the player's colours they select;
// - the inventory's tables (entities/inventory.bin, equip_inventory.bin), their entries items of
//   entities/entities.yaml;
// - the Nole warp's colours (graphics/palettes/KazaltWarpPalette.yaml);
// - the game state's (state/state.yaml, new_game.yaml, flag_names.yaml), the music's flags, the
//   spawn rules' Life Stock and item limit, the rooms' visited and Life Stock flags within the state's
//   sizes, and what the engine's item rules take for granted: no gear's item id is 0 (the state's
//   empty slot), and no entity type but the items is drawn with the item sprite (InitialiseSprites
//   counts earlier items by that sprite: the engine counts the item entities).
// - the state commands' code values (entities/behaviour_rules.yaml's switch sound,
//   rooms/tile_swaps.yaml's tree warp gate flag and swap, and its block copy queue clear, which
//   changes nothing in the rooms: a room with swaps loads the same with it flipped), the rooms'
//   tile swaps and the flags that apply them as rooms load, every swap a room's flag tables or its
//   entities' TriggerTileSwap name being one of its own (GetRoom refuses a script naming one it
//   hasn't: the game would hang), and no behaviour script's flag past the state's (refused, never
//   wrapped).
// - the scripts' manifest (lua/lua.yaml, docs/lua_api.md) is there and loads; a .lua in lua/ it
//   doesn't list that doesn't compile, and a module setting a reserved global, are warnings (the
//   scripts may read any file); and an archive without it, or one needing a newer API, still reads
//   but for its scripts (GetScriptsError naming lua/lua.yaml).
// - the rooms' story variants (flags.room_transitions): merged by their order, they are the game's
//   RoomTransitionLookup, in its order, and a room's original is GetOriginalRoomNum's; an archive
//   whose lists don't give one table, or name a flag past the state's, is refused (CheckTransitions).
// - every fixed slot a condition names (entity: {slot}, entities' slots, entity(k) references,
//   standing_on a slot, set and hide targets) is one of the room's entities in each room with an
//   entity whose script waits on it (WaitForCondition): the game's conditions read their rooms' own
//   sprites (CheckConditionSlots; a condition changed to name a slot past a room's is found).
// - the room actions (rooms/room_actions.yaml, CheckRoomActions): the releases' 36, read; every slot
//   one names is one of its rooms' entities (an original_room entry's: of every room standing in for
//   it), the end of the list's at most the room's count; refused, naming the file, a room
//   rooms.yaml lacks, a flag past the state's, a raw: entry, and no file at all, the rest reading
//   regardless but no game played from it (GameRoomActions: the engine refuses it). Warnings: the tree-warp clearing's music and flag other than sound/room_music.yaml's
//   tree_warp_track and rooms/tile_swaps.yaml's gate flag, and a room keyed after it with as many
//   entities as it scans (the a5 quirk: its writes would land past the sprite table).
// - the view masks (rooms/view_masks.yaml, CheckViewMasks): the releases' rooms and rectangles, each
//   masked room one with tile swaps and loading as it does without them but for its masks; refused,
//   naming the file: no file, a room rooms.yaml lacks, an unknown key, and (that room alone) a
//   rectangle outside its map or over a cell one of its swaps writes.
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
#include "RoomTransitionLookup.h"
#include "TileSwaps.h"
#include "YamlBlock.h"
#include "conditions/ConditionData.h"
#include "rooms/RoomActionData.h"
#include "script/ScriptLibrary.h"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace
{
    // The releases' values
    const std::vector<uint8_t> TRACKS = {0x25, 0x03, 0x13, 0x01, 0x02, 0x21, 0x23, 0x1D, 0x13, 0x26,
                                         0x27, 0x0A, 0x14, 0x2B, 0x2A, 0x22, 0x15, 0x29, 0xFD, 0xFF};
    constexpr uint8_t TREE_WARP_TRACK = 0x1D;
    constexpr uint16_t NOLE_WARP_ROOM = 170;
    // BigTreeLocations (each room's has_warp_tree)
    const std::set<uint16_t> BIG_TREE_ROOMS = {424, 451, 454, 458, 474, 484, 488, 501, 561, 564};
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
    // EB_ActivateSwitch's trap #0; dc.w SND_Switch, and CheckTreeWarpFlags' TestFlag
    // FLAG_TREE_WARPS_OPEN, move.b #$08,d0 (the swap with trigger 0)
    constexpr uint8_t SWITCH_SOUND = 0x6C;
    constexpr uint16_t TREE_WARPS_OPEN = 0x127;
    constexpr uint8_t TREE_WARP_TRIGGER = 0;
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

    // The names in a ZIP file's central directory (APPNOTE 4.3.12: signature $02014B50, the name's
    // length at +28, the extra field's at +30, the comment's at +32, the name at +46)
    std::vector<std::string> ZipNames(const std::vector<uint8_t>& zip)
    {
        const auto u16 = [&zip](std::size_t at) { return static_cast<std::size_t>(zip[at] | zip[at + 1] << 8); };
        std::vector<std::string> names;
        for (std::size_t at = 0; at + 46 <= zip.size(); ++at)
        {
            if (zip[at] != 0x50 || zip[at + 1] != 0x4B || zip[at + 2] != 0x01 || zip[at + 3] != 0x02)
            {
                continue;
            }
            const std::size_t length = u16(at + 28);
            if (at + 46 + length > zip.size())
            {
                break;
            }
            names.emplace_back(reinterpret_cast<const char*>(zip.data() + at + 46), length);
            at += 45 + length + u16(at + 30) + u16(at + 32);
        }
        return names;
    }

    // Whether a script sets the global word: a line starting "word =" or "function word" (a lint: a
    // local of the name assigned at a line's start counts too)
    bool SetsGlobal(const std::string& text, std::string_view word)
    {
        auto is_name = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
        for (std::size_t at = text.find(word); at != std::string::npos; at = text.find(word, at + 1))
        {
            const std::size_t end = at + word.size();
            if (end < text.size() && is_name(text[end]))
            {
                continue;
            }
            const std::size_t line_start = text.rfind('\n', at) == std::string::npos ? 0 : text.rfind('\n', at) + 1;
            const std::size_t first = text.find_first_not_of(" \t", line_start);
            const std::size_t next = text.find_first_not_of(" \t", end);
            const bool assigned = first == at && next != std::string::npos && text[next] == '=' && text.compare(next, 2, "==") != 0;
            const bool defined = first != at && text.compare(first, at - first, "function ") == 0;
            if (assigned || defined)
            {
                return true;
            }
        }
        return false;
    }

    void CheckScripts(const std::filesystem::path& zip)
    {
        const ZipFiles files(zip);
        const auto assets = ArchiveOverlay::Open(zip);
        CHECK_MSG(files.Read("lua/lua.yaml").has_value(), "lua/lua.yaml is in the archive");
        const auto scripts = assets->GetScripts();
        CHECK_MSG(scripts != nullptr, "the scripts load: " + assets->GetScriptsError());
        if (scripts)
        {
            // The listed modules compiled as the archive opened (a problem refuses the scripts).
            // Other files in lua/ are the scripts' to read (require, archive.read): a .lua among
            // them that doesn't compile, and a module or .lua that sets a global a later API level
            // plans (script::RESERVED_NAMES), are warnings, not failures.
            std::map<std::string, std::string> texts;
            for (const auto& module : scripts->modules)
            {
                texts[module.path] = module.text;
            }
            for (const std::string& name : ZipNames(files.MakeArchive()))
            {
                const bool lua = name.size() > 4 && name.compare(name.size() - 4, 4, ".lua") == 0;
                if (name.rfind("lua/", 0) == 0 && lua && !texts.count(name))
                {
                    const auto bytes = files.Read(name);
                    const std::string text = bytes ? std::string(bytes->begin(), bytes->end()) : std::string();
                    for (const script::Problem& problem : script::CheckChunk(name, text))
                    {
                        std::printf("warning: %s (not listed in lua/lua.yaml: only a require of it would fail)\n",
                                    problem.Text().c_str());
                    }
                    texts[name] = text;
                }
            }
            for (const auto& [name, text] : texts)
            {
                for (const std::string_view reserved : script::RESERVED_NAMES)
                {
                    if (SetsGlobal(text, reserved))
                    {
                        std::printf("warning: %s sets the global '%s', which a later API level plans to add "
                                    "(docs/lua_api.md, Reserved names)\n",
                                    name.c_str(), std::string(reserved).c_str());
                    }
                }
            }
        }
        // Without the manifest, or needing a newer API: the rest reads, the scripts are refused
        for (const auto& [text, what] : std::vector<std::pair<std::optional<std::string>, std::string>>{
                 {std::nullopt, "no lua/lua.yaml"},
                 {std::string("api: 99\nlimits: {instructions: 1000, memory: 0x100000}\nmodules: []\nvariables: {}\n"), "api 99"}})
        {
            const auto refused = ArchiveOverlay::Open(zip, {{"lua/lua.yaml", text}});
            CHECK_MSG(!refused->GetScripts(), what + ": no scripts");
            CheckRefused(refused->GetScriptsError(), "lua/lua.yaml", what);
            CHECK_MSG(refused->GetRoomsError().empty() && refused->GetEntitiesError().empty() && refused->GetBehaviours(),
                      what + ": the rest reads");
        }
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
        std::set<uint16_t> big_tree_rooms;
        int tree_rooms = 0;
        for (uint16_t index = 0; index < assets->GetRoomCount(); ++index)
        {
            const std::string name = names[index].as<std::string>();
            const YAML::Node yaml = YAML::Load(Text(files, "rooms/" + name + ".yaml"))[name];
            const int bgm = yaml["bgm"].as<int>();
            const std::string error = Thrown([&] {
                const RoomGraphics room = assets->GetRoom(index);
                CHECK_MSG(room.info.music == TRACKS.at(static_cast<std::size_t>(bgm)), name + " plays its bgm's track");
                if (room.info.nole_warp_pad) nole_rooms.insert(index);
                tree_rooms += room.info.music == TREE_WARP_TRACK;
                // Its has_warp_tree as the file says
                CHECK_MSG(room.info.has_warp_tree == yaml["has_warp_tree"].as<bool>(), name + "'s has_warp_tree read");
                if (room.info.has_warp_tree) big_tree_rooms.insert(index);
            });
            CHECK_MSG(error.empty(), name + " reads: " + error);
        }
        CHECK(nole_rooms == std::set<uint16_t>{NOLE_WARP_ROOM});
        CHECK(tree_rooms > 0);
        CHECK(big_tree_rooms == BIG_TREE_ROOMS);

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
        // DoTileSwap's block copy queue clear (FIX_TS_GLITCH), as the file says it: the build's,
        // so not in the Japanese release or the beta (an archive named for them)
        {
            const YAML::Node rules = YAML::Load(Text(files, "rooms/tile_swaps.yaml"));
            CHECK(rules["clears_pending_block_copies"] &&
                  assets->GetTileSwapsClearPendingBlockCopies() == rules["clears_pending_block_copies"].as<bool>());
            const std::string name = std::filesystem::path(zip).filename().string();
            if (Has(name, "_jp") || Has(name, "_beta"))
            {
                CHECK_MSG(!assets->GetTileSwapsClearPendingBlockCopies(), name + ": DoTileSwap doesn't clear the block copy queue");
            }
            else if (Has(name, "_us") || Has(name, "_eur") || Has(name, "_de") || Has(name, "_fr"))
            {
                CHECK_MSG(assets->GetTileSwapsClearPendingBlockCopies(), name + ": DoTileSwap clears the block copy queue");
            }
        }

        // The state commands: EB_ActivateSwitch's sound; the rooms' tile swaps, each named once, and
        // those their flag tables apply as they load, the tree warps' behind TREE_WARPS_OPEN
        const auto behaviours = assets->GetBehaviours();
        CHECK_MSG(behaviours != nullptr, "the behaviours read: " + assets->GetBehavioursError());
        if (behaviours)
        {
            CHECK_EQ(behaviours->switch_sound, SWITCH_SOUND);
        }
        std::size_t swap_rooms = 0, flagged_rooms = 0, tree_warp_rooms = 0;
        for (uint16_t index = 0; index < assets->GetRoomCount(); ++index)
        {
            const std::string error = Thrown([&] {
                const RoomGraphics room = assets->GetRoom(index);
                const auto has = [&](uint8_t trigger) {
                    return std::count_if(room.tile_swaps.begin(), room.tile_swaps.end(),
                                         [&](const RoomTileSwap& swap) { return swap.trigger == trigger; }) == 1;
                };
                swap_rooms += !room.tile_swaps.empty();
                const RoomTileSwapFlags& flags = room.tile_swap_flags;
                flagged_rooms += !flags.normal.empty() || !flags.locked_doors.empty();
                for (const auto* list : {&flags.normal, &flags.locked_doors})
                {
                    for (const auto& entry : *list)
                    {
                        CHECK_MSG(has(entry.trigger), room.info.name + "'s flag tables apply a swap it has");
                    }
                }
                if (flags.tree_warp)
                {
                    ++tree_warp_rooms;
                    CHECK_MSG(flags.tree_warp->flag % 2 == 0 && flags.tree_warp->gate_flag == TREE_WARPS_OPEN &&
                                  flags.tree_warp->trigger == TREE_WARP_TRIGGER && has(TREE_WARP_TRIGGER),
                              room.info.name + "'s tree warp entry");
                }
            });
            CHECK_MSG(error.empty(), "room " + std::to_string(index) + " reads with its tile swaps: " + error);
        }
        CHECK(swap_rooms > 0 && flagged_rooms > 0 && tree_warp_rooms > 0);
        std::printf("  tile swaps in %zu rooms, applied by flags in %zu, tree warps in %zu\n", swap_rooms, flagged_rooms,
                    tree_warp_rooms);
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
        CHECK_EQ(rules.debug_mode_enable, 0xFFFF); // The ROM header's DebugModeEnable: no debug mode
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
        }
        {
            // A big tree room's has_warp_tree that isn't true or false, or none: the room is refused
            const std::string room424 = Text(ZipFiles(zip), "rooms/Room424.yaml");
            const std::string key = "has_warp_tree: true";
            const std::size_t at = room424.find(key);
            CHECK_MSG(at != std::string::npos, "Room424.yaml has " + key);
            if (at != std::string::npos)
            {
                for (const std::string& value : {std::string("has_warp_tree: 2"), std::string("has_warp_tree: [true]"),
                                                 std::string()})
                {
                    const auto assets = open({{"rooms/Room424.yaml", std::string(room424).replace(at, key.size(), value)}});
                    const std::string error = Thrown([&] { assets->GetRoom(424); });
                    CheckRefused(error, "Room424.yaml", "a room with \"" + value + "\"");
                    CHECK_MSG(Has(error, "has_warp_tree"), "the refusal names has_warp_tree: " + error);
                }
                const auto assets = open({{"rooms/Room424.yaml", std::string(room424).replace(at, key.size(), "has_warp_tree: false")}});
                CHECK(!assets->GetRoom(424).info.has_warp_tree);
            }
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

        // The state commands' code values: required, within what the code holds
        const std::string tile_swaps = "rooms/tile_swaps.yaml", behaviour_rules = "entities/behaviour_rules.yaml";
        rooms_refused({{tile_swaps, std::nullopt}}, tile_swaps, "no tile swap rules");
        const std::string clears = "clears_pending_block_copies: true\n";
        rooms_refused({{tile_swaps, "tree_warp: {gate_flag: 0x127, trigger: 32}\n" + clears}}, tile_swaps, "a tree warp swap past 31");
        rooms_refused({{tile_swaps, "tree_warp: {gate_flag: 0x127}\n" + clears}}, tile_swaps, "no tree warp swap");
        rooms_refused({{tile_swaps, "tree_warp: {gate_flag: 0x127, trigger: 0}\n" + clears + "locked: 1\n"}}, tile_swaps, "a key there isn't");
        rooms_refused({{tile_swaps, "tree_warp: {gate_flag: 0x127, trigger: 0}\n"}}, tile_swaps, "no block copy queue clear");
        rooms_refused({{tile_swaps, "tree_warp: {gate_flag: 0x127, trigger: 0}\nclears_pending_block_copies: 2\n"}}, tile_swaps,
                      "a block copy queue clear that isn't true or false");
        {
            const auto off = open({{tile_swaps, "tree_warp: {gate_flag: 0x127, trigger: 0}\nclears_pending_block_copies: false\n"}});
            CHECK_MSG(off->GetRoomsError().empty() && !off->GetTileSwapsClearPendingBlockCopies(), "the queue clear off reads, as given");
        }
        // A swap's cells may be anywhere the game's sign-extended bytes reach (0-$7F, sizes 1-$80):
        // past the 74-cell buffers too, where the engine copies cells of its map space; one past
        // that is refused, naming the room
        {
            std::string swap_file, swap_room;
            for (uint16_t index = 0; index < 1024 && swap_file.empty(); ++index)
            {
                char name[64];
                std::snprintf(name, sizeof name, "rooms/Room%03u.yaml", index);
                if (files.Read(name))
                {
                    const std::string text = Text(files, name);
                    if (Has(text, "tileswaps:\n    - trigger:"))
                    {
                        swap_file = name;
                        swap_room = text;
                    }
                }
            }
            CHECK_MSG(!swap_file.empty(), "a room has a tile swap");
            if (!swap_file.empty())
            {
                const uint16_t index = static_cast<uint16_t>(std::stoi(swap_file.substr(10, 3)));
                const auto with = [&](const std::string& key, const std::string& value)
                {
                    std::string text = swap_room;
                    const auto line = text.find(key + ": {", text.find("tileswaps:\n    - trigger:"));
                    const auto at = text.find("dst_x: ", line) + 7;
                    text.replace(at, text.find(',', at) - at, value);
                    return open({{swap_file, text}});
                };
                // FIX_TS_GLITCH changes only what the HBlank sends to VRAM, never the map, heightmap or
                // swaps in RAM: with the value flipped, the room loads the same, its swaps the same
                {
                    const auto given = open({});
                    const bool clears_here = given->GetTileSwapsClearPendingBlockCopies();
                    std::string text = Text(files, tile_swaps);
                    const std::string from = std::string("clears_pending_block_copies: ") + (clears_here ? "true" : "false");
                    const auto key = text.find(from);
                    CHECK_MSG(key != std::string::npos, "the archive's " + tile_swaps + " gives " + from);
                    if (key != std::string::npos)
                    {
                        text.replace(key, from.size(), std::string("clears_pending_block_copies: ") + (clears_here ? "false" : "true"));
                        const auto other = open({{tile_swaps, text}});
                        CHECK_MSG(other->GetRoomsError().empty() && other->GetTileSwapsClearPendingBlockCopies() == !clears_here,
                                  "the queue clear flipped reads, as given");
                        if (other->GetRoomsError().empty())
                        {
                            const RoomGraphics as_given = given->GetRoom(index), as_flipped = other->GetRoom(index);
                            CHECK_MSG(as_flipped.map.foreground == as_given.map.foreground &&
                                          as_flipped.map.background == as_given.map.background &&
                                          as_flipped.map.heightmap == as_given.map.heightmap && as_flipped.map.left == as_given.map.left &&
                                          as_flipped.map.top == as_given.map.top && as_flipped.map.width == as_given.map.width &&
                                          as_flipped.map.height == as_given.map.height,
                                      swap_file + ": the same map with the queue clear flipped");
                            CHECK_MSG(as_flipped.tile_swaps.size() == as_given.tile_swaps.size() &&
                                          std::equal(as_given.tile_swaps.begin(), as_given.tile_swaps.end(), as_flipped.tile_swaps.begin(),
                                                     [](const RoomTileSwap& a, const RoomTileSwap& b)
                                                     {
                                                         return a.trigger == b.trigger && a.map == b.map && a.heightmap == b.heightmap &&
                                                                a.mode == b.mode;
                                                     }),
                                      swap_file + ": the same tile swaps with the queue clear flipped");
                        }
                    }
                }
                const auto wide = with("map", "70");
                const std::string error = Thrown([&] { wide->GetRoom(index); });
                CHECK_MSG(error.empty(), "a swap writing map x 70 reads (\"" + error + "\")");
                if (error.empty())
                {
                    const RoomGraphics room = wide->GetRoom(index);
                    CHECK_MSG(!room.tile_swaps.empty() && room.tile_swaps[0].map.dst_x == 70 &&
                                  room.map.left + room.map.width >= 70 + room.tile_swaps[0].map.width,
                              "its cells are map x 70 on, and the map holds them");
                }
                const auto wide_heightmap = with("heightmap", "100");
                CHECK_MSG(Thrown([&] { wide_heightmap->GetRoom(index); }).empty(), "a swap writing heightmap x 100 reads");
                for (const auto& [key, value] : {std::pair{"map", "128"}, std::pair{"heightmap", "116"}})
                {
                    const std::string past = Thrown([&] { with(key, value)->GetRoom(index); });
                    CHECK_MSG(Has(past, swap_file) && Has(past, std::string(key) + ": dst_x must be"),
                              std::string(key) + " x " + value + " refused, naming it (\"" + past + "\")");
                }
            }
        }
        CheckRefused(open({{behaviour_rules, std::nullopt}})->GetBehavioursError(), behaviour_rules, "no behaviour rules");
        CheckRefused(open({{behaviour_rules, "switch_sound: 0x100\n"}})->GetBehavioursError(), behaviour_rules, "a switch sound past a byte");
        CheckRefused(open({{behaviour_rules, "{}\n"}})->GetBehavioursError(), behaviour_rules, "no switch sound");

        // A script's flag past the state's 512 is refused (LoadFlagCmdArgs would write past g_Flags),
        // not wrapped; and a script applying a swap its room hasn't refuses the room (the game hangs)
        {
            std::string script;
            std::string tts_script;
            std::string flag_file, tts_file;
            for (int n = 0; n < 1024 && (flag_file.empty() || tts_file.empty()); ++n)
            {
                char name[64];
                std::snprintf(name, sizeof name, "entities/behaviours/Behaviour%03d.yaml", n);
                if (!files.Read(name))
                {
                    continue;
                }
                const std::string text = Text(files, name);
                if (flag_file.empty() && Has(text, "- SetFlag:") && Has(text, "Flag:"))
                {
                    flag_file = name;
                    script = text;
                }
                if (tts_file.empty() && Has(text, "- TriggerTileSwap:"))
                {
                    tts_file = name;
                    tts_script = text;
                }
            }
            CHECK_MSG(!flag_file.empty() && !tts_file.empty(), "a script sets a flag, and one applies a tile swap");
            if (!flag_file.empty())
            {
                const auto at = script.find("Flag:", script.find('\n', script.find("- SetFlag:")));
                const auto end = script.find_first_of("\n#", at);
                script.replace(at, end - at, "Flag: 600 ");
                const auto assets = open({{flag_file, script}});
                const std::string& error = assets->GetBehavioursError();
                CHECK_MSG(Has(error, "names flag 600") && Has(error, "512 flags"), "a flag past the state's refused (\"" + error + "\")");
            }
            if (!tts_file.empty())
            {
                const auto at = tts_script.find("Trigger:", tts_script.find("- TriggerTileSwap:"));
                const auto end = tts_script.find_first_of("\n#", at);
                tts_script.replace(at, end - at, "Trigger: 29 ");
                const auto assets = open({{tts_file, tts_script}});
                CHECK_MSG(assets->GetBehavioursError().empty(), "a script applying swap 29 reads: " + assets->GetBehavioursError());
                std::size_t refused = 0;
                for (uint16_t index = 0; index < assets->GetRoomCount(); ++index)
                {
                    const std::string error = Thrown([&] { assets->GetRoom(index); });
                    if (!error.empty())
                    {
                        ++refused;
                        CHECK_MSG(Has(error, "applies tile swap 29") && Has(error, "Room"), "the room refused, naming it (\"" + error + "\")");
                    }
                }
                CHECK_MSG(refused > 0, "a room whose script applies a swap it hasn't is refused");
            }
        }
    }
}

namespace
{
    // The rooms' flags.room_transitions, merged by their order into RoomTransitionLookup
    // (AssetSource::GetRoomTransitions): the game's table exactly, in its order, so RoomInfo::original
    // is GetOriginalRoomNum's (696 stands in for 695 by entry 68 alone, which never applies as
    // CheckForRoomTransition scans: 695 has gone to 697 by then; 660 and 661 stand in for each
    // other). Refused, naming the room's file: an entry missing from one of its rooms' files, the two
    // files of an entry disagreeing, a list out of the table's order, a key the engine doesn't know or
    // lacks, a room that isn't one, a room without the list, an order past 65535, orders that aren't
    // the places 0 to the count less one, a self entry written on_flag_set: false; and a flag past
    // the state's (the state refused, naming the room). A variant's own fall and climb destinations
    // are unused but checked.
    void CheckTransitions(const std::filesystem::path& zip)
    {
        const auto assets = ArchiveOverlay::Open(zip);
        if (!assets->GetRoomsError().empty())
        {
            CHECK_MSG(false, "the rooms read: " + assets->GetRoomsError());
            return;
        }
        CHECK_MSG(assets->GetRoomTransitions() == ROOM_TRANSITION_LOOKUP, "the rooms' transitions are RoomTransitionLookup, in its order");
        const std::vector<std::pair<uint16_t, uint16_t>> originals = {{55, 55}, {56, 55}, {58, 55}, {61, 59}, {62, 59},
            {660, 661}, {661, 660}, {696, 695}, {697, 695}, {208, 207}, {186, 185}, {603, 601}};
        for (const auto& [room, original] : originals)
        {
            CHECK_MSG(assets->GetRoom(room).info.original == original,
                      "Room" + std::to_string(room) + " stands in for " + std::to_string(original));
        }
        CHECK(OriginalRoom(ROOM_TRANSITION_LOOKUP, 696) == 695);
        // Each room file's flags.room_transitions, as the archive opens finds it by indentation
        // (FindYamlBlock), is what a parse of the whole file reads: no room file needs the parse
        {
            const ZipFiles room_files(zip);
            std::size_t rooms = 0;
            for (const std::string& file : room_files.List("rooms").value_or(std::vector<std::string>{}))
            {
                const auto slash = file.rfind('/');
                const std::string base = file.substr(slash == std::string::npos ? 0 : slash + 1);
                if (base.size() < 6 || base.rfind("Room", 0) != 0 || base.substr(base.size() - 5) != ".yaml")
                {
                    continue;
                }
                const std::string name = base.substr(0, base.size() - 5);
                const std::string text = room_files.ReadText("rooms/" + base);
                const auto block = FindYamlBlock(text, {name, "flags", "room_transitions"});
                const YAML::Node parsed = YAML::Load(text)[name]["flags"]["room_transitions"];
                CHECK_MSG(block && parsed && YAML::Dump(YAML::Load(*block)["room_transitions"]) == YAML::Dump(parsed),
                          "rooms/" + base + "'s flags.room_transitions found as a parse reads it");
                ++rooms;
            }
            CHECK_MSG(rooms == assets->GetRoomCount(), "every room's file checked (" + std::to_string(rooms) + ")");
        }
        RoomTransitions without_68 = ROOM_TRANSITION_LOOKUP;
        without_68.erase(without_68.begin() + 68);
        CHECK(OriginalRoom(without_68, 696) == 697);

        const ZipFiles files(zip);
        const std::string room55 = Text(files, "rooms/Room055.yaml");
        const std::string room56 = Text(files, "rooms/Room056.yaml");
        // The entry 55 to 56 on flag 145 is order 26, in both files (55 lists it first)
        const auto replace = [](std::string text, const std::string& from, const std::string& to)
        {
            const auto at = text.find(from);
            CHECK_MSG(at != std::string::npos, "the room file has \"" + from + "\"");
            if (at != std::string::npos)
            {
                text.replace(at, from.size(), to);
            }
            return text;
        };
        const std::string entry55 = "{flag: 145, on_flag_set: true, destination: Room056, order: 26}";
        const std::string entry56 = "{flag: 145, on_flag_set: false, destination: Room055, order: 26}";
        const auto refused = [&](ArchiveOverlay::Changes changes, const std::string& file, const std::string& what)
        {
            const auto changed = ArchiveOverlay::Open(zip, std::move(changes));
            CHECK_MSG(changed->GetRoomCount() == 0, what + ": no rooms");
            CheckRefused(changed->GetRoomsError(), file, what);
            CHECK_MSG(Has(changed->GetRoomsError(), "room_transitions"), what + ": naming flags.room_transitions");
        };
        // Room 56's side taken away: Room 55's lists it alone
        {
            std::string text = room56;
            const auto at = text.find(entry56);
            const auto line = text.rfind('\n', at);
            text.erase(line, text.find('\n', at) - line);
            refused({{"rooms/Room056.yaml", text}}, "rooms/Room056.yaml", "an entry in only one of its rooms' files");
        }
        refused({{"rooms/Room056.yaml", replace(room56, entry56, "{flag: 146, on_flag_set: false, destination: Room055, order: 26}")}},
                "rooms/Room056.yaml", "an entry's two files disagreeing");
        refused({{"rooms/Room055.yaml", replace(room55, "order: 26}", "order: 29}")},
                 {"rooms/Room056.yaml", replace(room56, "order: 26}", "order: 29}")}},
                "rooms/Room055.yaml", "a list out of the table's order");
        refused({{"rooms/Room055.yaml", replace(room55, entry55, "{flag: 145, on_flag_set: true, destination: Room056, order: 26, extra: 1}")}},
                "rooms/Room055.yaml", "an entry with a key the engine doesn't know");
        refused({{"rooms/Room055.yaml", replace(room55, entry55, "{flag: 145, on_flag_set: true, destination: Room056}")}},
                "rooms/Room055.yaml", "an entry without its order");
        refused({{"rooms/Room055.yaml", replace(room55, entry55, "{flag: 145, on_flag_set: true, destination: Room9999, order: 26}")}},
                "rooms/Room055.yaml", "an entry naming a room that isn't one");
        // The list is required ([] for none), and order is 0-65535, as liblandstalker's import has them
        const std::string room000 = Text(files, "rooms/Room000.yaml");
        const std::string none = "    room_transitions:\n      []\n";
        refused({{"rooms/Room000.yaml", replace(room000, none, "")}}, "rooms/Room000.yaml", "a room without flags.room_transitions");
        // An entry whose destination is its own room is written once, on_flag_set: true; written
        // again the other way, it's refused saying so
        {
            const std::string self = "    room_transitions:\n      - {flag: 1, on_flag_set: true, destination: Room000, order: 96}\n";
            const auto changed = ArchiveOverlay::Open(zip, {{"rooms/Room000.yaml", replace(room000, none, self)}});
            CHECK_MSG(changed->GetRoomsError().empty(), "a self entry, order 96, reads: " + changed->GetRoomsError());
            refused({{"rooms/Room000.yaml", replace(room000, none, replace(self, "96", "65536"))}}, "rooms/Room000.yaml",
                    "an order past 65535");
            // The orders are the entries' places in the table, 0 to 96 here (as liblandstalker, which
            // keeps each entry where it stands as it imports, writes them): a gap is refused
            refused({{"rooms/Room000.yaml", replace(room000, none, replace(self, "96", "97"))}}, "rooms/Room000.yaml",
                    "an order that leaves a gap");
            const std::string gap = ArchiveOverlay::Open(zip, {{"rooms/Room000.yaml", replace(room000, none, replace(self, "96", "97"))}})->GetRoomsError();
            CHECK_MSG(Has(gap, "order 97") && Has(gap, "no entry is order 96"), "naming the order missing (\"" + gap + "\")");
            CHECK_MSG(changed->GetRoomTransitions().size() == ROOM_TRANSITION_LOOKUP.size() + 1 &&
                          changed->GetRoomTransitions().back() == (RoomTransition{0, 0, 1}),
                      "a self entry is in the table, last");
            const std::string twice = "    room_transitions:\n      - {flag: 1, on_flag_set: true, destination: Room000, order: 96}\n"
                                      "      - {flag: 1, on_flag_set: false, destination: Room000, order: 97}\n";
            refused({{"rooms/Room000.yaml", replace(room000, none, twice)}}, "rooms/Room000.yaml", "a self entry written on_flag_set: false");
            const std::string error = ArchiveOverlay::Open(zip, {{"rooms/Room000.yaml", replace(room000, none, twice)}})->GetRoomsError();
            CHECK_MSG(Has(error, "flags.room_transitions[1]") && Has(error, "on_flag_set: true") && !Has(error, "again"),
                      "saying it is written once, on_flag_set: true (\"" + error + "\")");
        }
        // A variant's own fall_destination and climb_destination are never used (the original's
        // are), but a bad one is refused all the same: Room208 stands in for Room207
        {
            const std::string room208 = Text(files, "rooms/Room208.yaml");
            for (const char* key : {"fall_destination", "climb_destination"})
            {
                const std::string from = std::string(key) + ": none";
                const auto changed = ArchiveOverlay::Open(zip, {{"rooms/Room208.yaml", replace(room208, from, std::string(key) + ": RoomBogus")}});
                CHECK_MSG(changed->GetRoomsError().empty(), "the rooms read: " + changed->GetRoomsError());
                const std::string error = Thrown([&] { changed->GetRoom(208); });
                CheckRefused(error, "rooms/Room208.yaml", std::string("a variant's bad ") + key);
                CHECK_MSG(Has(error, key) && Has(error, "RoomBogus"), std::string("naming ") + key + " (\"" + error + "\")");
                const auto good = ArchiveOverlay::Open(zip, {{"rooms/Room208.yaml", replace(room208, from, std::string(key) + ": Room001")}});
                const RoomGraphics room = good->GetRoom(208);
                CHECK_MSG(room.info.original == 207 && room.info.fall_destination == assets->GetRoom(207).info.fall_destination &&
                              room.info.climb_destination == assets->GetRoom(207).info.climb_destination,
                          std::string("a variant's good ") + key + " isn't used: the original's are");
            }
        }
        // A flag past the state's: the rooms read, the state is refused, naming the room
        {
            const auto changed = ArchiveOverlay::Open(
                zip, {{"rooms/Room055.yaml", replace(room55, entry55, "{flag: 600, on_flag_set: true, destination: Room056, order: 26}")},
                      {"rooms/Room056.yaml", replace(room56, entry56, "{flag: 600, on_flag_set: false, destination: Room055, order: 26}")}});
            CHECK_MSG(changed->GetRoomsError().empty(), "the rooms read: " + changed->GetRoomsError());
            CheckRefused(changed->GetGameStateError(), "rooms/Room055.yaml", "a transition flag past the state's");
            CHECK_MSG(Has(changed->GetGameStateError(), "600") && Has(changed->GetGameStateError(), "512 flags"),
                      "naming the flag and the state's count (\"" + changed->GetGameStateError() + "\")");
        }
    }
}

namespace
{
    // The room entity slots a condition names (0 the room's first entity)
    void ConditionSlots(const Cond::Operand& operand, std::set<int64_t>& slots)
    {
        if (operand.kind == Cond::Operand::Kind::REFERENCE && operand.reference.base == Cond::Reference::Base::ENTITY)
        {
            slots.insert(operand.reference.slot);
        }
    }

    void ConditionSlots(const Cond::Comparison& comparison, std::set<int64_t>& slots, bool standing_on)
    {
        for (const Cond::Operand& operand : comparison.operands)
        {
            ConditionSlots(operand, slots);
            // standing_on's numbers from 0 are entity slots (the others: none, player, self, any)
            if (standing_on && operand.kind == Cond::Operand::Kind::NUMBER && operand.number >= 0)
            {
                slots.insert(operand.number);
            }
        }
    }

    void ConditionSlots(const Cond::Test& test, std::set<int64_t>& slots)
    {
        if (test.kind == Cond::Test::Kind::ENTITY)
        {
            slots.insert(test.slot);
        }
        if (test.kind == Cond::Test::Kind::ENTITIES && test.slots)
        {
            slots.insert(test.slots->begin(), test.slots->end());
        }
        for (const Cond::FieldTest& field : test.fields)
        {
            ConditionSlots(field.comparison, slots, field.field == Cond::Field::STANDING_ON);
        }
        for (const Cond::MemoryTest& memory : test.memory)
        {
            ConditionSlots(memory.comparison, slots, false);
        }
        for (const Cond::Test& child : test.children)
        {
            ConditionSlots(child, slots);
        }
    }

    void ConditionSlots(const Cond::Action& action, std::set<int64_t>& slots)
    {
        if (action.target == Cond::Action::Target::ENTITY && action.kind == Cond::Action::Kind::SET)
        {
            slots.insert(action.slot);
        }
        if ((action.target == Cond::Action::Target::ENTITIES && action.kind == Cond::Action::Kind::SET) ||
            action.kind == Cond::Action::Kind::HIDE || action.kind == Cond::Action::Kind::RETYPE)
        {
            slots.insert(action.slots.begin(), action.slots.end());
        }
        for (const auto& [name, operand] : action.memory)
        {
            ConditionSlots(operand, slots);
        }
        for (const Cond::Test& test : action.test)
        {
            ConditionSlots(test, slots);
        }
        for (const auto* list : {&action.then, &action.otherwise})
        {
            for (const Cond::Action& child : *list)
            {
                ConditionSlots(child, slots);
            }
        }
    }

    std::set<int64_t> ConditionSlots(const Cond::Condition& condition)
    {
        std::set<int64_t> slots;
        for (const Cond::MemoryDeclaration& memory : condition.memory)
        {
            ConditionSlots(memory.initial, slots);
        }
        for (const Cond::Case& c : condition.cases)
        {
            ConditionSlots(c.when, slots);
            for (const Cond::Action& action : c.actions)
            {
                ConditionSlots(action, slots);
            }
        }
        return slots;
    }

    // Each room's entities whose script waits on a condition naming a slot past the room's entities:
    // "Room098: entity 2 (Behaviour291) waits on condition 4 (Sprite7DefeatedOrFlag), slot 6 of 3"
    std::vector<std::string> ConditionSlotProblems(const AssetSource& assets, std::size_t& checked)
    {
        std::vector<std::string> problems;
        const auto behaviours = assets.GetBehaviours();
        if (!behaviours)
        {
            return {"no behaviours: " + assets.GetBehavioursError()};
        }
        const BehaviourProgram& program = behaviours->program;
        // The conditions each script waits on (WaitForCondition's BehavParam: its byte after the command's)
        std::vector<std::set<int>> waits(program.GetScriptCount());
        for (std::size_t script = 0; script < program.GetScriptCount(); ++script)
        {
            const uint32_t start = program.GetScriptStart(script);
            const uint32_t end = start + static_cast<uint32_t>(program.GetScriptSize(script));
            for (uint32_t at = start; at < end;)
            {
                const BehaviourProgram::Command* command = program.GetCommand(program.GetByte(at));
                if (!command)
                {
                    break;
                }
                if (command->name == "WaitForCondition")
                {
                    waits[script].insert(program.GetByte(at + 1));
                }
                at += command->size;
            }
        }
        std::map<int, std::set<int64_t>> slots;
        for (const auto& [id, condition] : behaviours->conditions.conditions)
        {
            slots[id] = ConditionSlots(condition);
        }
        for (std::size_t index = 0; index < assets.GetRoomCount(); ++index)
        {
            const RoomGraphics room = assets.GetRoom(static_cast<uint16_t>(index));
            const auto count = static_cast<int64_t>(room.entities.size());
            for (std::size_t k = 0; k < room.entities.size(); ++k)
            {
                const uint16_t script = room.entities[k].behaviour;
                if (script >= waits.size())
                {
                    continue;
                }
                for (const int id : waits[script])
                {
                    const Cond::Condition* condition = behaviours->conditions.Find(id);
                    for (const int64_t slot : slots[id])
                    {
                        ++checked;
                        if (slot < 0 || slot >= count)
                        {
                            problems.push_back(room.info.name + ": entity " + std::to_string(k) + " (" +
                                               program.GetDisplayName(script) + ") waits on condition " + std::to_string(id) +
                                               " (" + (condition ? condition->name : std::string("?")) + "), slot " +
                                               std::to_string(slot) + " of " + std::to_string(count));
                        }
                    }
                }
            }
        }
        return problems;
    }

    void CheckConditionSlots(const std::filesystem::path& zip)
    {
        std::size_t checked = 0;
        const auto assets = ArchiveOverlay::Open(zip);
        const std::vector<std::string> problems = ConditionSlotProblems(*assets, checked);
        for (const std::string& problem : problems)
        {
            CHECK_MSG(false, "a condition's slot past its room's entities: " + problem);
        }
        // The game's conditions name slots in 58 waits (the same in every release)
        CHECK_MSG(checked >= 50, "the conditions' slots are checked (" + std::to_string(checked) + " room waits)");
        // A condition changed to name a slot no room using it has is found: Sprite7DefeatedOrFlag's
        // slot 6 as 40
        const ZipFiles files(zip);
        const std::string path = "entities/behaviours/conditions/Condition004.yaml";
        const std::string text = files.ReadText(path);
        const auto at = text.find("slot: 6");
        CHECK_MSG(at != std::string::npos, path + " names slot 6");
        if (at != std::string::npos)
        {
            std::size_t again = 0;
            const auto changed = ArchiveOverlay::Open(zip, {{path, std::string(text).replace(at, 7, "slot: 40")}});
            const std::vector<std::string> found = ConditionSlotProblems(*changed, again);
            CHECK_MSG(!found.empty() && found.front().find("slot 40") != std::string::npos,
                      "a condition naming a slot past its rooms' entities is found");
        }
    }
}

namespace
{
    // The end_list slots of a room action's body (the list may end at the room's count: no change)
    void EndListSlots(const std::vector<Cond::Action>& actions, std::set<int64_t>& slots)
    {
        for (const Cond::Action& action : actions)
        {
            if (action.kind == Cond::Action::Kind::END_LIST)
            {
                slots.insert(action.value);
            }
            EndListSlots(action.then, slots);
            EndListSlots(action.otherwise, slots);
        }
    }

    struct RoomActionProblems
    {
        std::vector<std::string> errors;   // a slot past a room's entities
        std::vector<std::string> warnings; // the tree-warp clearing's operands, the a5 quirk's rooms
        std::size_t checked = 0;
    };

    RoomActionProblems FindRoomActionProblems(const AssetSource& assets, const ZipFiles& files)
    {
        RoomActionProblems out;
        const RoomAct::RoomActionList& list = assets.GetRoomActions();
        // Each room's entity count, and the rooms standing in for each (an original_room entry's)
        std::vector<int64_t> counts(assets.GetRoomCount());
        std::map<uint16_t, std::vector<uint16_t>> variants;
        for (std::size_t index = 0; index < assets.GetRoomCount(); ++index)
        {
            const RoomGraphics room = assets.GetRoom(static_cast<uint16_t>(index));
            counts[index] = static_cast<int64_t>(room.entities.size());
            variants[room.info.original].push_back(static_cast<uint16_t>(index));
        }
        std::optional<int64_t> scan;
        for (const RoomAct::Entry& entry : list.entries)
        {
            if (entry.key == RoomAct::Entry::Key::TREE_WARP_CLEARING)
            {
                scan = entry.tree_warp.scan;
                const auto track = assets.GetRoomMusic().tree_warp_track;
                if (entry.tree_warp.music != track)
                {
                    out.warnings.push_back(entry.where + ": music " + std::to_string(entry.tree_warp.music) +
                                           " isn't sound/room_music.yaml's tree_warp_track " + std::to_string(track));
                }
                const YAML::Node rules = YAML::Load(Text(files, "rooms/tile_swaps.yaml"));
                const int64_t gate = rules["tree_warp"]["gate_flag"].as<int64_t>();
                if (entry.tree_warp.flag != gate)
                {
                    out.warnings.push_back(entry.where + ": flag " + std::to_string(entry.tree_warp.flag) +
                                           " isn't rooms/tile_swaps.yaml's tree_warp gate_flag " + std::to_string(gate));
                }
                continue;
            }
            std::set<int64_t> slots, ends;
            for (const Cond::Action& action : entry.body)
            {
                ConditionSlots(action, slots);
            }
            EndListSlots(entry.body, ends);
            const std::vector<uint16_t> rooms =
                entry.key == RoomAct::Entry::Key::ROOM ? std::vector<uint16_t>{entry.room} : variants[entry.room];
            for (const uint16_t room : rooms)
            {
                const int64_t count = counts.at(room);
                for (const int64_t slot : slots)
                {
                    ++out.checked;
                    if (slot < 0 || slot >= count)
                    {
                        out.errors.push_back(entry.where + ": slot " + std::to_string(slot) + " of room " + std::to_string(room) +
                                             "'s " + std::to_string(count) + " entities");
                    }
                }
                for (const int64_t slot : ends)
                {
                    ++out.checked;
                    if (slot < 0 || slot > count)
                    {
                        out.errors.push_back(entry.where + ": end_list " + std::to_string(slot) + " past room " +
                                             std::to_string(room) + "'s " + std::to_string(count) + " entities");
                    }
                }
                if (scan && count >= *scan)
                {
                    out.warnings.push_back(entry.where + ": room " + std::to_string(room) + " has " + std::to_string(count) +
                                           " entities, as many as the tree-warp clearing scans: had it scanned them all, "
                                           "this entry's writes would land past the sprite table (the a5 quirk)");
                }
            }
        }
        return out;
    }

    void CheckRoomActions(const std::filesystem::path& zip)
    {
        const ZipFiles files(zip);
        const auto assets = ArchiveOverlay::Open(zip);
        CHECK_MSG(assets->GetRoomActionsError().empty(), "room actions read: " + assets->GetRoomActionsError());
        if (!assets->GetRoomActionsError().empty())
        {
            return;
        }
        // The releases' 36, one the tree-warp clearing, and none raw (the engine refuses those)
        CHECK_EQ(assets->GetRoomActions().entries.size(), std::size_t{36});
        const RoomActionProblems stock = FindRoomActionProblems(*assets, files);
        for (const std::string& error : stock.errors)
        {
            CHECK_MSG(false, "a room action's slot past its room's entities: " + error);
        }
        for (const std::string& warning : stock.warnings)
        {
            CHECK_MSG(false, "the releases' room actions give no warning: " + warning);
        }
        CHECK_MSG(stock.checked >= 50, "the room actions' slots are checked (" + std::to_string(stock.checked) + ")");
        // A game is played from it, running them
        CHECK_MSG(Thrown([&] { CHECK_MSG(GameRoomActions(assets) == std::shared_ptr<const RoomAct::RoomActionList>(assets, &assets->GetRoomActions()),
                                         "a game runs the archive's room actions"); }).empty(),
                  "a game is played from the archive");

        const std::string path = "rooms/room_actions.yaml";
        const std::string text = files.ReadText(path);
        const auto changed = [&](const std::string& from, const std::string& to)
        {
            const auto at = text.find(from);
            CHECK_MSG(at != std::string::npos, path + " has " + from);
            return ArchiveOverlay::Open(zip, {{path, std::string(text).replace(at == std::string::npos ? 0 : at, from.size(), to)}});
        };
        // Found: a slot past a room's entities (Room426's hide of slot 1 as 40), the tree warp's
        // operands changed, a room after it with as many entities as it scans
        {
            const auto assets_changed = changed("      - hide: [0, 1]", "      - hide: [0, 40]");
            const RoomActionProblems found = FindRoomActionProblems(*assets_changed, files);
            CHECK_MSG(!found.errors.empty() && Has(found.errors.front(), "slot 40"), "a slot past a room's entities is found");
        }
        {
            const auto assets_changed = changed("{music: 0x1D, flag: 0x127, scan: 15}", "{music: 0x1E, flag: 0x128, scan: 2}");
            const RoomActionProblems found = FindRoomActionProblems(*assets_changed, files);
            CHECK_MSG(found.warnings.size() >= 3 && Has(found.warnings[0], "tree_warp_track") && Has(found.warnings[1], "gate_flag") &&
                          Has(found.warnings[2], "a5 quirk"),
                      "the tree-warp clearing's operands and the a5 quirk's rooms are warned of");
        }
        // Refused, naming the file, the rest reading
        const auto refused = [&](const std::shared_ptr<const AssetSource>& changed_assets, const std::string& what, const std::string& why)
        {
            CheckRefused(changed_assets->GetRoomActionsError(), path, what);
            CHECK_MSG(Has(changed_assets->GetRoomActionsError(), why), what + ": says " + why + " (\"" +
                                                                         changed_assets->GetRoomActionsError() + "\")");
            CheckRefused(Thrown([&] { changed_assets->GetRoomActions(); }), path, what + " (GetRoomActions)");
            // No game is played from it (the engine refuses the archive, saying why)
            const std::string game = Thrown([&] { GameRoomActions(changed_assets); });
            CheckRefused(game, path, what + " (GameRoomActions)");
            CHECK_MSG(Has(game, "No game can be played") && Has(game, why), what + ": no game is played (\"" + game + "\")");
            CHECK_MSG(changed_assets->GetRoomsError().empty() && changed_assets->GetBehavioursError().empty(), what + ": the rest reads");
        };
        refused(ArchiveOverlay::Open(zip, {{path, std::nullopt}}), "no room actions", path);
        refused(changed("room: Room426", "room: Room9999"), "a room rooms.yaml lacks", "Room9999");
        refused(changed("clear_flag: 0x14B", "clear_flag: 0x200"), "a flag past the state's", "0x200");
        refused(changed("      - hide: [0, 1]", "      - hide: [0, 1]\n  - room: Room001\n    raw: {reason: test, bytes: \"4E75\"}"),
                "a raw entry", "raw code");
    }
    // The view masks (rooms/view_masks.yaml): every room the file lists loads with its rectangles and
    // has tile swaps, and is otherwise as it loads without them (drawing only: the map, heightmap,
    // swaps, warps and entities the same); refused, naming the file: no file, a room rooms.yaml
    // lacks, an unknown key (no rooms read), and a rectangle outside a room's map or over a cell one
    // of its swaps writes (that room alone)
    void CheckViewMasks(const std::filesystem::path& zip)
    {
        const std::string path = "rooms/view_masks.yaml";
        const auto assets = ArchiveOverlay::Open(zip);
        const auto bare = ArchiveOverlay::Open(zip, {{path, std::string("{}\n")}});
        CHECK_MSG(assets->GetRoomsError().empty() && bare->GetRoomsError().empty(), "rooms read with the view masks, and with none");
        if (!assets->GetRoomsError().empty() || !bare->GetRoomsError().empty())
        {
            return;
        }
        int masked = 0;
        std::size_t rects = 0;
        std::optional<RoomGraphics> example;
        for (uint16_t index = 0; index < assets->GetRoomCount(); ++index)
        {
            RoomGraphics room, without;
            const std::string error = Thrown([&] { room = assets->GetRoom(index); without = bare->GetRoom(index); });
            if (!error.empty())
            {
                continue; // A room that can't be read is CheckValues' to report
            }
            CHECK_MSG(without.view_masks.empty(), "no masks without the file's");
            if (room.view_masks.empty())
            {
                continue;
            }
            ++masked;
            rects += room.view_masks.size();
            CHECK_MSG(!room.tile_swaps.empty(), room.info.name + ": masked, with tile swaps");
            const RoomMap& a = room.map;
            const RoomMap& b = without.map;
            CHECK_MSG(a.left == b.left && a.top == b.top && a.width == b.width && a.height == b.height && a.foreground == b.foreground &&
                          a.background == b.background && a.heightmap == b.heightmap && room.tile_swaps == without.tile_swaps &&
                          room.warps.size() == without.warps.size() && room.entities.size() == without.entities.size(),
                      room.info.name + ": the same as without its masks");
            if (!example && !room.tile_swaps.empty())
            {
                example = room;
            }
        }
        // The releases': 98 rooms (97 in the Japanese release and the beta: no Room698), 357 (356)
        // rectangles
        CHECK_MSG((masked == 98 && rects == 357) || (masked == 97 && rects == 356),
                  "the releases' view masks (" + std::to_string(masked) + " rooms, " + std::to_string(rects) + " rectangles)");
        const auto refused = [&](const std::shared_ptr<const AssetSource>& changed, const std::string& what, const std::string& why)
        {
            CheckRefused(changed->GetRoomsError(), path, what);
            CHECK_MSG(Has(changed->GetRoomsError(), why) && changed->GetRoomCount() == 0, what + ": no rooms, saying " + why +
                                                                                             " (\"" + changed->GetRoomsError() + "\")");
        };
        refused(ArchiveOverlay::Open(zip, {{path, std::nullopt}}), "no view masks", path);
        refused(ArchiveOverlay::Open(zip, {{path, std::string("Room9999:\n  - {x: 0, y: 0, width: 1, height: 1, layer: both}\n")}}),
                "a room rooms.yaml lacks", "Room9999");
        refused(ArchiveOverlay::Open(zip, {{path, std::string("Room001:\n  - {x: 0, y: 0, width: 1, height: 1, layer: both, z: 0}\n")}}),
                "an unknown key", "\"z\"");
        CHECK_MSG(example.has_value(), "a masked room with swaps");
        if (!example)
        {
            return;
        }
        // That room alone refused: a rectangle past its map's right edge, and one over the first
        // cell its first swap writes, in that cell's layer
        const RoomGraphics& room = *example;
        const auto room_refused = [&](const std::string& rect, const std::string& what, const std::string& why)
        {
            const auto changed = ArchiveOverlay::Open(zip, {{path, room.info.name + ":\n  - " + rect + "\n"}});
            CHECK_MSG(changed->GetRoomsError().empty(), what + ": the rooms read");
            const std::string error = Thrown([&] { changed->GetRoom(room.info.index); });
            CheckRefused(error, path, what);
            CHECK_MSG(Has(error, why) && Has(error, room.info.name), what + ": " + room.info.name + " refused, saying " + why + " (\"" + error + "\")");
            const uint16_t other = room.info.index == 0 ? 1 : 0;
            CHECK_MSG(Thrown([&] { changed->GetRoom(other); }).empty(), what + ": another room reads");
        };
        room_refused("{x: " + std::to_string(room.map.left + room.map.width - 1) + ", y: " + std::to_string(room.map.top) +
                         ", width: 2, height: 1, layer: both}", "a rectangle past the map", "isn't inside the map");
        bool first = true;
        ForEachTileSwapLayerCell(room.tile_swaps.front(), [&](bool foreground, int to_x, int to_y, int, int)
        {
            if (first)
            {
                first = false;
                room_refused("{x: " + std::to_string(to_x) + ", y: " + std::to_string(to_y) + ", width: 1, height: 1, layer: " +
                                 (foreground ? "foreground" : "background") + "}", "a rectangle over a swap's destination", "writes");
            }
        });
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
            CheckScripts(argv[i]);
            CheckTransitions(argv[i]);
            CheckConditionSlots(argv[i]);
            CheckRoomActions(argv[i]);
            CheckViewMasks(argv[i]);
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
