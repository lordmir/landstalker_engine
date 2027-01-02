// archive_check: an assets archive as extract_assets makes it has what the engine requires of it, and
// the engine (AssetSource) refuses it, naming the file, when one of those files is missing or holds
// what the game's code can't mean:
// - the warp pads' and the rooms' music (rooms/room_effects.yaml's warp_pad, sound/room_music.yaml);
// - each room's has_warp_tree (BigTreeLocations) as its file says, the releases' ten rooms, and a
//   value that isn't true or false, or none, refused; each room's shop (FindShopForRoom's
//   ShopScript record): dialogue/shops.yaml's (GetShopRecord), the releases' 28 rooms (and with the
//   ROM, liblandstalker's read of its records the same, its special items too), the Massan shop's
//   record and special items as the game's, an edit of dialogue/shops.yaml the room's record, and
//   a shop block in a room's own file refused (one source);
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
//   rooms.yaml lacks, a flag past the state's, a raw: entry, a lua: entry that can't compile (by
//   entry and line, the archive's Lua loading or not), and no file at all, the rest reading
//   regardless but no game played from it (GameRoomActions: the engine refuses it). Warnings: the tree-warp clearing's music and flag other than sound/room_music.yaml's
//   tree_warp_track and rooms/tile_swaps.yaml's gate flag, and a room keyed after it with as many
//   entities as it scans (the a5 quirk: its writes would land past the sprite table).
// - the view masks (rooms/view_masks.yaml, CheckViewMasks): the releases' rooms and rectangles, each
//   masked room one with tile swaps and loading as it does without them but for its masks; refused,
//   naming the file: no file, a room rooms.yaml lacks, an unknown key, and (that room alone) a
//   rectangle outside its map or over a cell one of its swaps writes.
// - the input playback (entities/input_playback.yaml, CheckInputPlayback): the releases' 61 sequences
//   and uses (the doors', the floor door's timer, the ice's, the recoil's, the death's, the stuns',
//   the lock's and the rescue's), every PlaybackInput a behaviour script holds playing one of them;
//   with the release's ROM given (--rom), the table its bytes (or the sequences that differ, listed);
//   and refused, naming the file and the line, no file, an empty sequence, a step with neither frames
//   nor hold, a step after a hold, START or an unknown button, frames 0, 254 and 255, an unknown key,
//   a uses index past the table; 128 frames read. new_game.yaml's controls_locked: true, and refused
//   when missing.
// - the combat values (entities/combat.yaml, CheckCombat): the releases' values, the enemy stats
//   decoded by its enemy_stats, physics.yaml's floors.damage and floors.ice, a routine named in enemy_ai.yaml for
//   each type, and the effect graphics (graphics/effects/sword/ and status/) laid out as the overlay
//   and the status icon load them; refused, naming the file: no combat.yaml or one missing values,
//   no floors.damage, no routines or too few. The status effects' values (CB5: the icon's place and
//   masks, the confusion's table), the rules the engine makes of them, each icon frame the masks
//   pick loaded as the engine loads it; refused, a status.confusion of 3 entries or past 15.
// - the colours (CheckColours, the limits design's T11): no palette file has own colours (own_slots,
//   own_colours), no graphics file is colours: rgb, and every PNG under graphics/ is indexed with
//   values 0-15 alone; a palette's code colour off the 3-bit grid (not a multiple of 36 a channel) is
//   noted, not refused (own_colours give an exact colour), and the vanilla archives have none.
// liblandstalker's reads of the state's values from each ROM, and the refusals of a state file that
// is missing or names what the game hasn't, are ll_state_read_test's.
// The values are those of the six releases (the same in each), read byte by byte from their ROMs by
// liblandstalker's own test (code_tables_read_test). The archives are the user's, given as
// arguments, and read in memory: nothing is written to them. Not run by ctest.
//
//   archive_check ARCHIVE.zip [--rom ROM.bin]...
//
// --rom: the release's ROM (the disassembly's build), for the archive before it

#include "ArchiveOverlay.h"
#include "Check.h"
#include "IndexedPng.h"
#include "InventoryModel.h"
#include "NewGame.h"
#include "RoomTransitionLookup.h"
#include "TileSwaps.h"
#include "YamlBlock.h"
#include "combat/Status.h"
#include "conditions/ConditionData.h"
#include "cutscenes/CutsceneRunner.h"
#include "items/ItemUseRunner.h"
#include "rooms/RoomActionData.h"
#include "script/ScriptLibrary.h"

#include <landstalker/main/AsmUtils.h>
#include <landstalker/main/Rom.h>
#include <landstalker/main/RomLabels.h>
#include <landstalker/main/ScriptData.h>
#include <landstalker/cutscenes/Cutscenes.h>
#include <landstalker/dialogue/DialogueCode.h>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <optional>
#include <variant>
#include <set>
#include <sstream>
#include <tuple>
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
    // ShopScript's records (script/*/shops/shoptable.asm: the same 28 rooms in every release)
    // The Massan shop (ShopScript's first record), and ShopSpecialItemsScript's records
    constexpr uint16_t MASSAN_SHOP = 596;
    constexpr std::size_t SPECIAL_ITEM_RECORDS = 19;
    const std::set<uint16_t> SHOP_SCRIPT_ROOMS = {41,  305, 392, 517, 526, 596, 597, 598, 607, 608, 613, 615, 623, 641,
                                                  660, 678, 695, 699, 701, 719, 721, 729, 733, 736, 745, 747, 749, 775};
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
    // LightableRooms (itemuse1.asm), the dark Labyrinth rooms, and LabrynthLitPal's colours 2-14
    const std::map<uint16_t, uint16_t> LANTERN_FLAGS = {{368, 496}, {381, 497}, {383, 498}, {376, 499}, {389, 500}, {397, 501},
                                                        {398, 502}, {391, 503}, {416, 504}, {417, 505}, {374, 506}, {379, 507}};
    constexpr std::array<uint16_t, 16> LIT_PALETTE = {0x000, 0xCCC, 0x8EE, 0x240, 0x244, 0x280, 0x8A6, 0x0EE,
                                                      0xC84, 0x888, 0x220, 0x840, 0xE48, 0xE20, 0xE60, 0x000};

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
        std::set<uint16_t> shop_rooms;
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
                CHECK_MSG(room.info.is_shop == yaml["is_shop"].as<bool>(), name + "'s is_shop read");
                CHECK_MSG(!yaml["shop"].IsDefined(), name + " has no shop block of its own (dialogue/shops.yaml's)");
                if (assets->GetShopRecord(index)) shop_rooms.insert(index);
            });
            CHECK_MSG(error.empty(), name + " reads: " + error);
        }
        CHECK(nole_rooms == std::set<uint16_t>{NOLE_WARP_ROOM});
        CHECK(tree_rooms > 0);
        CHECK(big_tree_rooms == BIG_TREE_ROOMS);
        CHECK(shop_rooms == SHOP_SCRIPT_ROOMS);
        // The Massan shop's (Room596): ShopScript's first record (shoptable.asm), and the special
        // items any room's (the Detox, Anticurse and Awakening books', the Record Book's, the Hotel
        // Register's and the Island Map's), in the table's order
        const auto massan = assets->GetShopRecord(MASSAN_SHOP);
        CHECK_MSG(massan.has_value(), "the Massan shop has a ShopScript record");
        if (massan)
        {
            CHECK_EQ(massan->price_modifier, 0x10);
            CHECK_EQ(massan->lifestock_price_modifier, 0x08);
            // (The scripts' lines are each release's own)
            CHECK(massan->on_enter.kind == ShopAction::Kind::SCRIPT);
            CHECK(massan->on_leave.kind == ShopAction::Kind::SCRIPT);
            CHECK(massan->on_pickup == (ShopAction{ShopAction::Kind::CODE, 0, "Shop596_PickUp"}));
            CHECK(massan->on_put_down == (ShopAction{ShopAction::Kind::CODE, 0, "Shop596_PutDown"}));
            CHECK(massan->on_steal.kind == ShopAction::Kind::SCRIPT);
            CHECK_EQ(massan->special.size(), 6u);
            for (const auto& item : massan->special)
            {
                CHECK_MSG(!item.room, "the Massan shop's special items are any room's");
            }
        }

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
            const auto colours = assets->GetPlayerPalette(SWORD_ITEMS[n], 0).words;
            CHECK_MSG(colours[13] == pair[0] && colours[14] == pair[1], "sword " + std::to_string(SWORD_ITEMS[n]) + "'s colours");
            CHECK_MSG(colours[1] == player[1] && colours[10] == player[10] && colours[15] == player[15], "the player's own colours");
        }
        for (std::size_t n = 0; n < ARMOUR_ITEMS.size(); ++n)
        {
            const auto first = std::find(ARMOUR_ITEMS.begin(), ARMOUR_ITEMS.end(), ARMOUR_ITEMS[n]) - ARMOUR_ITEMS.begin();
            const auto pair = assets->GetPalette("ArmourPalSwaps_" + std::to_string(first));
            const auto colours = assets->GetPlayerPalette(0, ARMOUR_ITEMS[n]).words;
            CHECK_MSG(colours[11] == pair[0] && colours[12] == pair[1], "armour " + std::to_string(ARMOUR_ITEMS[n]) + "'s colours");
        }
        // The Fireproof sword pair, which the end credits' coin drop selects (the engine's own table
        // gave it the default's)
        CHECK(assets->GetPlayerPalette(5, 0).words[13] == assets->GetPalette("SwordPalSwaps_5")[0]);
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
        // _checkAndHide's later slots (FIX_SPRITE_HIDE), as the file says it: the build's, so not in
        // the Japanese release or the beta
        {
            const YAML::Node rules = YAML::Load(Text(files, "entities/spawn_rules.yaml"));
            CHECK(rules["flag_hides_clear_later_slots"] &&
                  assets->GetEntitySpawnRules().flag_hides_clear_later_slots == rules["flag_hides_clear_later_slots"].as<bool>());
            const std::string name = std::filesystem::path(zip).filename().string();
            if (Has(name, "_jp") || Has(name, "_beta"))
            {
                CHECK_MSG(!assets->GetEntitySpawnRules().flag_hides_clear_later_slots, name + ": a flag pass's end keeps the later slots");
            }
            else if (Has(name, "_us") || Has(name, "_eur") || Has(name, "_de") || Has(name, "_fr"))
            {
                CHECK_MSG(assets->GetEntitySpawnRules().flag_hides_clear_later_slots, name + ": a flag pass's end clears the later slots");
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
        // (and the Lantern's: its flag, and the lit palette; every room's colours 0, 1 and 15 SetRoomPal's)
        std::size_t visited = 0, lightable = 0;
        for (uint16_t index = 0; index < assets->GetRoomCount(); ++index)
        {
            const std::string error = Thrown([&] {
                const RoomGraphics room = assets->GetRoom(index);
                visited += room.info.visit_flag.has_value();
                CHECK(!room.info.visit_flag || *room.info.visit_flag < rules.rooms_visited);
                CHECK(!room.info.lifestock_flag || *room.info.lifestock_flag < rules.flags);
                CHECK_MSG(room.palette.words[0] == 0 && room.palette.words[1] == 0xCCC && room.palette.words[15] == 0, room.info.name + "'s fixed colours");
                const auto lantern = LANTERN_FLAGS.find(index);
                CHECK_MSG(room.info.lantern_flag == (lantern != LANTERN_FLAGS.end() ? std::optional(lantern->second) : std::nullopt),
                          room.info.name + "'s Lantern flag");
                CHECK_MSG(room.lit_palette == (room.info.lantern_flag ? std::optional(PaletteLine{LIT_PALETTE, {}, {}}) : std::nullopt) && room.palette.own.Empty(),
                          room.info.name + "'s lit palette");
                lightable += room.info.lantern_flag.has_value();
                const auto sold = LIFESTOCK_FLAGS.find(index);
                if (sold != LIFESTOCK_FLAGS.end())
                {
                    CHECK_MSG(room.info.lifestock_flag == sold->second, room.info.name + "'s Life Stock sold flag");
                }
            });
            CHECK_MSG(error.empty(), "room " + std::to_string(index) + " reads: " + error);
        }
        CHECK_EQ(visited, assets->GetRoomCount());
        CHECK_EQ(lightable, LANTERN_FLAGS.size());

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
            // The rooms' palettes: the file required, its colours the rooms', its lit palette and the
            // Lantern's flags the lightable rooms'
            const std::string palettes = "rooms/room_palettes.yaml", lit = "lit_palette: LabrynthLitPal\n";
            rooms_refused({{palettes, std::nullopt}}, palettes, "no room palette rules");
            rooms_refused({{palettes, lit}}, palettes, "no fixed colours");
            rooms_refused({{palettes, lit + "fixed_colours: {0: 0, 1: 0xCCC}\n"}}, palettes, "no colour 15");
            rooms_refused({{palettes, lit + "fixed_colours: {0: 0, 1: 0xCCD, 15: 0}\n"}}, palettes, "a colour there isn't");
            rooms_refused({{palettes, "fixed_colours: {0: 0, 1: 0xCCC, 15: 0}\n"}}, palettes, "no lit palette's name");
            const auto edited = open({{palettes, lit + "fixed_colours: {0: 0x002, 1: 0xAAA, 15: 0x020}\n"}});
            const RoomGraphics room = edited->GetRoom(368);
            for (const auto& colours : {room.palette.words, room.lit_palette.value_or(PaletteLine{}).words})
            {
                CHECK(colours[0] == 0x002 && colours[1] == 0xAAA && colours[15] == 0x020);
            }
            const auto unlit = open({{"graphics/palettes/LabrynthLitPal.yaml", std::nullopt}});
            CheckRefused(Thrown([&] { unlit->GetRoom(368); }), "LabrynthLitPal.yaml", "a lightable room with no lit palette");
            CHECK(Thrown([&] { unlit->GetRoom(367); }).empty());
            const std::string room368 = Text(ZipFiles(zip), "rooms/Room368.yaml"), key = "lantern_flag: 496";
            const std::size_t at = room368.find(key);
            CHECK_MSG(at != std::string::npos, "Room368.yaml has " + key);
            if (at != std::string::npos)
            {
                const auto past = open({{"rooms/Room368.yaml", std::string(room368).replace(at, key.size(), "lantern_flag: 60000")}});
                CheckRefused(Thrown([&] { past->GetRoom(368); }), "Room368.yaml", "a Lantern flag past the state's");
            }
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
            // A ShopScript room's shop (Room041, the Mercator dungeon's removed save room: a
            // ShopScript record, though no shop) is dialogue/shops.yaml's alone: a shop block in the
            // room's own file is refused, naming it; an edit of dialogue/shops.yaml's record is the
            // room's (its markup, its words: a CS_NULL a function that only returns), and with the
            // record gone the room has none
            const std::string room41 = Text(ZipFiles(zip), "rooms/Room041.yaml");
            const std::string map_key = "\n  map_position:";
            const std::size_t map_at = room41.find(map_key);
            CHECK_MSG(map_at != std::string::npos, "Room041.yaml has a map_position");
            if (map_at != std::string::npos)
            {
                const auto assets = open({{"rooms/Room041.yaml", std::string(room41).insert(map_at, "\n  shop: {price_modifier: 0x10}")}});
                const std::string error = Thrown([&] { assets->GetRoom(41); });
                CheckRefused(error, "Room041.yaml", "a room with a shop block of its own");
                CHECK_MSG(Has(error, "dialogue/shops.yaml"), "the refusal names dialogue/shops.yaml: " + error);
            }
            const std::string shops_file = Text(ZipFiles(zip), "dialogue/shops.yaml");
            const std::string room41_entry = "  - Room: Room041";
            const std::size_t entry_at = shops_file.find(room41_entry);
            const std::size_t markup_at = shops_file.find("ItemMarkup: 16", entry_at);
            CHECK_MSG(entry_at != std::string::npos && markup_at != std::string::npos, "dialogue/shops.yaml has Room041's record");
            if (entry_at != std::string::npos && markup_at != std::string::npos)
            {
                const auto plain = open({});
                const auto room41_shop = plain->GetShopRecord(41);
                CHECK_MSG(room41_shop && room41_shop->on_pickup == (ShopAction{ShopAction::Kind::CODE, 0, "CS_NULL"}),
                          "Room041's pick-up is CS_NULL (a function that only returns)");
                const auto edited = open({{"dialogue/shops.yaml", std::string(shops_file).replace(markup_at, 14, "ItemMarkup: 12")}});
                const auto shop41 = edited->GetShopRecord(41);
                CHECK_MSG(shop41 && shop41->price_modifier == 12, "an edit of dialogue/shops.yaml's markup is the room's");
                const auto other = open({{"dialogue/shops.yaml", std::string(shops_file).replace(entry_at, room41_entry.size(), "  - Room: Room040")}});
                CHECK_MSG(other->GetDialogueError().empty(), "a record moved to Room040 reads: " + other->GetDialogueError());
                CHECK(!other->GetShopRecord(41).has_value());
                CHECK(other->GetShopRecord(40).has_value());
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

        // FIX_SPRITE_HIDE (entities/spawn_rules.yaml): required, true or false, either read as given
        {
            const std::string spawn = "entities/spawn_rules.yaml";
            const std::string text = Text(files, spawn);
            const std::string key = "flag_hides_clear_later_slots: ";
            const auto at = text.find(key);
            CHECK_MSG(at != std::string::npos, "the archive's " + spawn + " gives " + key);
            if (at != std::string::npos)
            {
                const auto end = text.find('\n', at);
                const std::string without = text.substr(0, at) + (end == std::string::npos ? "" : text.substr(end + 1));
                CheckRefused(open({{spawn, without}})->GetEntitiesError(), spawn, "no flag_hides_clear_later_slots");
                CheckRefused(open({{spawn, text.substr(0, at) + key + "2" + (end == std::string::npos ? "" : text.substr(end))}})->GetEntitiesError(),
                             spawn, "a flag_hides_clear_later_slots that isn't true or false");
                for (const bool value : {false, true})
                {
                    const auto given = open({{spawn, text.substr(0, at) + key + (value ? "true" : "false") +
                                                         (end == std::string::npos ? "" : text.substr(end))}});
                    CHECK_MSG(given->GetEntitiesError().empty() && given->GetEntitySpawnRules().flag_hides_clear_later_slots == value,
                              std::string("flag_hides_clear_later_slots ") + (value ? "true" : "false") + " reads, as given (" +
                                  given->GetEntitiesError() + ")");
                }
            }
        }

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
    // "Room098: entity 2 (Behaviour291) waits on condition 4 (SwampOrcChallengePart2Done), slot 6 of 3"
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
        // A condition changed to name a slot no room using it has is found: SwampOrcChallengePart2Done's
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
        // A lua: entry's text compiled as the archive opens (RoomActionFiles::CheckLua): one that
        // can't compile refused, naming the entry and its line; one that compiles read, and still
        // read (its entries the others) when the archive's Lua doesn't load
        const std::string lua_entry = "      - hide: [0, 1]\n  - room: Room001\n    lua: |\n      local slot = 1\n";
        refused(changed("      - hide: [0, 1]", lua_entry + "      if slot then hide(slot\n"), "a lua: entry that can't compile",
                "entry 2 (room Room001) (Lua) can't run");
        CHECK_MSG(Has(changed("      - hide: [0, 1]", lua_entry + "      if slot then\n")->GetRoomActionsError(), "line 3"),
                  "a lua: entry that can't compile: the line is the entry's own");
        {
            const auto good = changed("      - hide: [0, 1]", lua_entry + "      if slot == 2 then return end\n");
            CHECK_MSG(good->GetRoomActionsError().empty(), "a lua: entry that compiles is read: " + good->GetRoomActionsError());
            CHECK_EQ(good->GetRoomActionsError().empty() ? good->GetRoomActions().entries.size() : 0, std::size_t{37});
        }
        {
            const std::string at = "      - hide: [0, 1]";
            const auto it = text.find(at);
            std::string with_lua = text;
            with_lua.replace(it == std::string::npos ? 0 : it, at.size(), lua_entry + "      return\n");
            const auto no_lua = ArchiveOverlay::Open(zip, {{path, with_lua}, {"lua/lua.yaml", std::string("api: [\n")}});
            CHECK_MSG(!no_lua->GetScriptsError().empty(), "a lua.yaml that can't be read: the Lua doesn't load");
            CHECK_MSG(no_lua->GetRoomActionsError().empty(),
                      "a lua: entry that compiles, the archive's Lua not loading: read (" + no_lua->GetRoomActionsError() + ")");
            with_lua.replace(with_lua.find("      return\n"), 13, "      return(\n");
            const auto broken = ArchiveOverlay::Open(zip, {{path, with_lua}, {"lua/lua.yaml", std::string("api: [\n")}});
            CHECK_MSG(Has(broken->GetRoomActionsError(), "entry 2 (room Room001) (Lua) can't run"),
                      "a lua: entry that can't compile, the archive's Lua not loading: refused (" + broken->GetRoomActionsError() + ")");
        }
    }
    // The item use (items/item_use.yaml, items/use/): the releases' 23 handlers read, all
    // of which the engine runs (none needs a capability it hasn't: items/ItemUseRunner.h), every
    // item past the 64 the inventory has refused; a game is played from it; refused, naming the
    // file, the rest reading: no module file, a room rooms.yaml lacks, a flag past the state's, a
    // step the format hasn't, a raw pass, an id past the inventory's, a file in a subfolder
    void CheckItemUse(const std::filesystem::path& zip)
    {
        const ZipFiles files(zip);
        const auto assets = ArchiveOverlay::Open(zip);
        CHECK_MSG(assets->GetItemUseError().empty(), "item use read: " + assets->GetItemUseError());
        if (!assets->GetItemUseError().empty())
        {
            return;
        }
        const Landstalker::ItemUse::ItemUseData& data = assets->GetItemUse();
        CHECK_EQ(data.entries.size(), std::size_t{23});
        // As a game plays them: the engine's capabilities, and the cutscene dialogue with the
        // archive's dialogue scripts (main's program)
        items::Capabilities play = items::EngineCapabilities();
        CHECK_MSG(assets->GetDialogueError().empty(), "dialogue read: " + assets->GetDialogueError());
        play.set(static_cast<std::size_t>(items::Capability::CUTSCENE_DIALOGUE));
        int runs = 0, placeholders = 0;
        for (const auto& [index, entry] : data.entries)
        {
            CHECK_MSG(index < 0x40, "item " + std::to_string(index) + " is in the inventory's 64");
            CHECK_MSG(entry.pre.has_value(), "item " + std::to_string(index) + " has a Pre");
            (items::FindMissing(entry, data.module, play) ? placeholders : runs) += 1;
        }
        // (The Golden Statue, 20, (CB5b) the Death Statue, 44, (CB11) the Statue of Gaia, 19, (door
        // unlocking) the Key, 50, (cutscene dialogue) the Short Cake, 54, (room loads) the Einstein
        // Whistle, 32, and (the lit palette) the Lantern, 26, among them)
        CHECK_EQ(runs, 23);
        CHECK_EQ(placeholders, 0);
        CHECK_MSG(Thrown([&] { CHECK_MSG(GameItemUse(assets).get() == &assets->GetItemUse(), "a game runs the archive's item use"); }).empty(),
                  "a game is played from the archive");

        const auto changed = [&](const std::string& path, const std::string& from, const std::string& to)
        {
            const std::string text = files.ReadText(path);
            const auto at = text.find(from);
            CHECK_MSG(at != std::string::npos, path + " has " + from);
            return ArchiveOverlay::Open(zip, {{path, std::string(text).replace(at == std::string::npos ? 0 : at, from.size(), to)}});
        };
        const auto refused = [&](const std::shared_ptr<const AssetSource>& changed_assets, const std::string& path, const std::string& what,
                                 const std::string& why)
        {
            CheckRefused(changed_assets->GetItemUseError(), path, what);
            CHECK_MSG(Has(changed_assets->GetItemUseError(), why), what + ": says " + why + " (\"" + changed_assets->GetItemUseError() + "\")");
            CheckRefused(Thrown([&] { changed_assets->GetItemUse(); }), path, what + " (GetItemUse)");
            const std::string game = Thrown([&] { GameItemUse(changed_assets); });
            CHECK_MSG(Has(game, "No game can be played") && Has(game, why), what + ": no game is played (\"" + game + "\")");
            CHECK_MSG(changed_assets->GetRoomsError().empty() && changed_assets->GetRoomActionsError().empty(), what + ": the rest reads");
        };
        const std::string idol = "items/use/Item049.yaml";
        refused(ArchiveOverlay::Open(zip, {{"items/item_use.yaml", std::nullopt}}), "items/item_use.yaml", "no module file", "items/item_use.yaml");
        refused(changed(idol, "{room: Room433}", "{room: Room9999}"), idol, "a room rooms.yaml lacks", "Room9999");
        refused(changed(idol, "set_flag: 0x006", "set_flag: 0x200"), idol, "a flag past the state's", "0x200");
        refused(changed(idol, "    - tile_swap: 1", "    - teleport: 1"), idol, "a step the format hasn't", "teleport");
        refused(ArchiveOverlay::Open(zip, {{idol, std::string("Index: 49\nPre:\n  Raw: {reason: test, bytes: \"4E75\"}\n")}}), idol, "a raw pass",
                "raw code");
        refused(changed(idol, "Index: 49", "Index: 64"), idol, "an id past the inventory's", "64");
        {
            const std::string text = files.ReadText(idol);
            refused(ArchiveOverlay::Open(zip, {{"items/use/more/Item049.yaml", text}}), "items/use/more", "a file in a subfolder", "more");
        }
    }

    // The dialogue scripts (dialogue/*.yaml, strings/item_articles.yaml): read, with no Raw code; the
    // tables their full size (324 characters, 340 cutscene-dialogue entries, from the layout), the
    // shop tables' 28 and 19 records, every ShopScript room in rooms.yaml; every string a word prints
    // in strings/main.txt; every queued cutscene a cutscenes/CutsceneNNN.yaml (when the archive has
    // cutscenes); with --rom, the ROM's own data (Dialogue::ReadRom). Information lines: the
    // functions no entry reaches. Refused, naming the file, the rest reading: no script file, a
    // FallsInto that isn't the next function, an unknown Jump, Raw code, a flag past the state's, a
    // room rooms.yaml lacks.
    void CheckDialogue(const std::string& archive, const std::optional<std::filesystem::path>& rom)
    {
        namespace D = Landstalker::Dialogue;
        const ZipFiles files(archive);
        const auto assets = ArchiveOverlay::Open(archive);
        CHECK_MSG(assets->GetDialogueError().empty(), "dialogue read: " + assets->GetDialogueError());
        if (!assets->GetDialogueError().empty())
        {
            return;
        }
        const D::DialogueData& data = assets->GetDialogue();
        CHECK_MSG(Thrown([&] { CHECK_MSG(GameDialogue(assets).get() == &data, "a game runs the archive's dialogue"); }).empty(),
                  "a game is played from it");
        CHECK_EQ(data.characters.size(), std::size_t{324});
        CHECK_EQ(data.cutscenes.size(), std::size_t{340});
        CHECK_EQ(data.shops.size(), std::size_t{28});
        CHECK_EQ(data.special_items.size(), std::size_t{19});
        CHECK_MSG(!D::FirstRaw(data), "no Raw code");
        for (const auto& line : D::Unreachable(data))
        {
            std::printf("  info: %s\n", line.c_str());
        }
        // The rooms and strings
        const auto room_count = assets->GetRoomCount();
        for (const auto& shop : data.shops)
        {
            CHECK_MSG(shop.room >= 0 && shop.room < static_cast<int64_t>(room_count), "ShopScript's room " + std::to_string(shop.room) + " exists");
        }
        std::size_t strings = 0;
        {
            std::istringstream main(files.ReadText("strings/main.txt"));
            std::string line;
            while (std::getline(main, line))
            {
                ++strings;
            }
        }
        std::size_t printed = 0;
        for (const auto& w : data.script)
        {
            if (w.kind == D::Word::Kind::STRING)
            {
                CHECK_MSG(w.value < strings, "string " + std::to_string(w.value) + " is in strings/main.txt (" + std::to_string(strings) + ")");
                ++printed;
            }
        }
        CHECK_MSG(printed > 1000, "the blob prints strings: " + std::to_string(printed));
        // The cutscenes queued (the words' Cutscene, QueueCutscene)
        if (files.Read(Landstalker::Cutscenes::FileName(0)) || files.Read(Landstalker::Cutscenes::FileName(1)))
        {
            std::set<int64_t> queued;
            for (const auto& w : data.script)
            {
                if (w.kind == D::Word::Kind::CUTSCENE)
                {
                    queued.insert(w.value);
                }
            }
            for (const auto* list : { &data.character_functions, &data.cutscene_functions, &data.shop_functions, &data.special_item_functions })
            {
                for (const auto& f : *list)
                {
                    for (const auto& st : f.statements)
                    {
                        if (st.kind == D::Statement::Kind::QUEUE_CUTSCENE)
                        {
                            queued.insert(st.operand.value);
                        }
                    }
                }
            }
            for (const int64_t id : queued)
            {
                CHECK_MSG(files.Read(Landstalker::Cutscenes::FileName(static_cast<int>(id))).has_value(),
                          "queued cutscene " + Landstalker::Cutscenes::FileName(static_cast<int>(id)) + " exists");
            }
        }
        if (rom)
        {
            const Landstalker::Rom game(rom->string());
            CHECK_MSG(D::ReadRom(game) == data, "the archive's dialogue is the ROM's");
        }
        // Refusals
        const auto changed = [&](const std::string& path, const std::string& from, const std::string& to)
        {
            const std::string text = files.ReadText(path);
            const auto at = text.find(from);
            CHECK_MSG(at != std::string::npos, path + " has " + from);
            return ArchiveOverlay::Open(archive, {{path, std::string(text).replace(at == std::string::npos ? 0 : at, from.size(), to)}});
        };
        const auto refused = [&](const std::shared_ptr<const AssetSource>& changed_assets, const std::string& path, const std::string& what,
                                 const std::string& why)
        {
            CheckRefused(changed_assets->GetDialogueError(), path, what);
            CHECK_MSG(Has(changed_assets->GetDialogueError(), why), what + ": says " + why + " (\"" + changed_assets->GetDialogueError() + "\")");
            CheckRefused(Thrown([&] { changed_assets->GetDialogue(); }), path, what + " (GetDialogue)");
            CHECK_MSG(changed_assets->GetRoomsError().empty() && changed_assets->GetItemUseError().empty(), what + ": the rest reads");
            // No game is played from it (the talks', signs' and shops' scripts and records are its)
            const std::string game = Thrown([&] { GameDialogue(changed_assets); });
            CheckRefused(game, path, what + " (GameDialogue)");
            CHECK_MSG(Has(game, "No game can be played") && Has(game, why), what + ": no game is played (\"" + game + "\")");
        };
        refused(ArchiveOverlay::Open(archive, {{D::SCRIPT_FILE, std::nullopt}}), D::SCRIPT_FILE, "no script file", "missing");
        {
            // Character022 (Linda) falls into Character022_2 (the shared tail, Character022_1 before it)
            const std::string text = files.ReadText(D::CHARACTERS_FILE);
            const auto at = text.find("    FallsInto: ");
            CHECK_MSG(at != std::string::npos, "a FallsInto");
            const auto end = text.find('\n', at);
            std::string broken = text;
            broken.replace(at, end - at, "    FallsInto: Character000");
            refused(ArchiveOverlay::Open(archive, {{D::CHARACTERS_FILE, broken}}), D::CHARACTERS_FILE, "a FallsInto that isn't the next function",
                    "isn't the next function");
        }
        refused(changed(D::CHARACTERS_FILE, "  - Jump: Character000", "  - Jump: Nobody"), D::CHARACTERS_FILE, "an unknown Jump", "Nobody");
        {
            const std::string text = files.ReadText(D::CUTSCENES_FILE);
            const auto at = text.find("Functions:\n");
            CHECK_MSG(at != std::string::npos, "the cutscene functions");
            std::string raw = text;
            raw.insert(at + 11, "  - Function: RawTest\n    Raw: {Reason: test, Bytes: \"4E75\"}\n");
            refused(ArchiveOverlay::Open(archive, {{D::CUTSCENES_FILE, raw}}), D::CUTSCENES_FILE, "Raw code", "raw code");
        }
        {
            // The first flag of the first list made 0x3FF
            const std::string text = files.ReadText(D::PROGRESS_FILE);
            const auto at = text.find("{Flag: 0x");
            CHECK_MSG(at != std::string::npos, "a progress flag");
            std::string broken = text;
            broken.replace(at + 9, 3, "3FF");
            refused(ArchiveOverlay::Open(archive, {{D::PROGRESS_FILE, broken}}), D::PROGRESS_FILE, "a flag past the state's",
                    "past the game state's");
        }
        refused(changed(D::SHOPS_FILE, "  - Room: ", "  - Room: Room9999 #"), D::SHOPS_FILE, "a room rooms.yaml lacks", "Room9999");
    }

    // The cutscenes (cutscenes/CutsceneNNN.yaml, cutscenes/helpers.yaml): the releases' 347 handlers
    // and 18 helpers read, none Raw, every call and goto naming a cutscene, helper or label there
    // is, every entity script's StartLoCutscene below min(256, N) and StartHiCutscene in [256, N);
    // refused, naming the file, the rest reading: Raw code, a call of a helper there isn't, a
    // missing file (a gap), a room rooms.yaml lacks, a flag past the state's, no helpers' file
    void CheckCutscenes(const std::filesystem::path& zip)
    {
        namespace C = Landstalker::Cutscenes;
        const ZipFiles files(zip);
        const auto assets = ArchiveOverlay::Open(zip);
        CHECK_MSG(assets->GetCutscenesError().empty(), "cutscenes read: " + assets->GetCutscenesError());
        if (!assets->GetCutscenesError().empty())
        {
            return;
        }
        const C::CutsceneSet& set = assets->GetCutscenes();
        const int count = static_cast<int>(set.cutscenes.size());
        CHECK_EQ(set.cutscenes.size(), std::size_t{347});
        CHECK_EQ(set.helpers.size(), std::size_t{18});
        int calls = 0;
        const auto targets = [&](const C::Value& body, const std::string& where)
        {
            C::ForEachStep(body, where, [&](const C::Value& step, const std::string& at)
                {
                    const std::string op = step.Op();
                    if (op != "call" && op != "goto")
                    {
                        return;
                    }
                    ++calls;
                    const C::Value& t = step.fields[0].second;
                    const C::Value* cutscene = t.IsStr() ? &t : t.Find("cutscene");
                    const C::Value* helper = t.Find("helper");
                    if (cutscene && cutscene->IsStr())
                    {
                        const auto index = C::CutsceneIndex(cutscene->text);
                        CHECK_MSG(index && *index < count, at + ": " + op + " " + cutscene->text + " is a cutscene there is");
                    }
                    else
                    {
                        CHECK_MSG(helper && helper->IsStr() && set.FindHelper(helper->text), at + ": " + op + " names a helper there is");
                    }
                });
        };
        for (const auto& c : set.cutscenes)
        {
            CHECK_MSG(!c.raw, C::CutsceneName(c.index) + " is steps, not Raw");
            targets(c.body, C::CutsceneName(c.index));
        }
        for (const auto& h : set.helpers)
        {
            CHECK_MSG(!h.raw, h.name + " is steps, not Raw");
            targets(h.body, h.name);
        }
        CHECK_MSG(calls > 50, "the cutscenes call and go to others (" + std::to_string(calls) + ")");
        // The entity scripts' starts (EB_StartLoCutscene: BehavParam, 0-255; EB_StartHiCutscene: 256 + it)
        if (const auto behaviours = assets->GetBehaviours())
        {
            const BehaviourProgram& program = behaviours->program;
            int starts = 0;
            for (uint32_t offset = 0; offset < program.GetSize(); ++offset)
            {
                const BehaviourProgram::Command* command = program.IsRecordStart(offset) ? program.GetCommand(program.GetByte(offset)) : nullptr;
                if (!command || (command->name != "StartLoCutscene" && command->name != "StartHiCutscene"))
                {
                    continue;
                }
                ++starts;
                const int param = program.GetByte(offset + 1);
                if (command->name == "StartLoCutscene")
                {
                    CHECK_MSG(param < std::min(256, count), program.Describe(offset) + " starts a cutscene there is (below " +
                        std::to_string(std::min(256, count)) + ")");
                }
                else
                {
                    CHECK_MSG(256 + param < count, program.Describe(offset) + " starts a cutscene there is (256 to " + std::to_string(count - 1) + ")");
                }
            }
            CHECK_MSG(starts > 0, "entity scripts start cutscenes");
        }
        else
        {
            CHECK_MSG(false, "the behaviours read: " + assets->GetBehavioursError());
        }

        const auto refused = [&](const ArchiveOverlay::Changes& changes, const std::string& file, const std::string& what, const std::string& why)
        {
            const auto changed = ArchiveOverlay::Open(zip, changes);
            CheckRefused(changed->GetCutscenesError(), file, what);
            CHECK_MSG(Has(changed->GetCutscenesError(), why), what + ": says " + why + " (\"" + changed->GetCutscenesError() + "\")");
            CheckRefused(Thrown([&] { changed->GetCutscenes(); }), file, what + " (GetCutscenes)");
            CHECK_MSG(changed->GetRoomsError().empty() && changed->GetItemUseError().empty(), what + ": the rest reads");
        };
        const auto replaced = [&](const std::string& path, const std::string& from, const std::string& to)
        {
            std::string text = files.ReadText(path);
            const auto at = text.find(from);
            CHECK_MSG(at != std::string::npos, path + " has " + from);
            if (at != std::string::npos) text.replace(at, from.size(), to);
            return ArchiveOverlay::Changes{{path, text}};
        };
        const std::string file = "cutscenes/Cutscene002.yaml";
        refused({{file, std::string("Index: 2\nRaw: {reason: test, bytes: \"4E75\"}\n")}}, file, "Raw code", "Raw code");
        refused(replaced(file, "dialogue: 0x00A", "call: {helper: nobody}"), "cutscenes/", "a call of a helper there isn't", "nobody");
        refused({{"cutscenes/Cutscene100.yaml", std::nullopt}}, "Cutscene100.yaml", "a missing file", "missing");
        refused(replaced("cutscenes/Cutscene275.yaml", "set: {room: Room148}", "set: {room: Room9999}"), "cutscenes/Cutscene275.yaml",
                "a room rooms.yaml lacks", "Room9999");
        refused(replaced("cutscenes/Cutscene275.yaml", "clear_flag: 0x13B", "clear_flag: 0x200"), "cutscenes/Cutscene275.yaml",
                "a flag past the state's", "0x200");
        refused({{"cutscenes/helpers.yaml", std::nullopt}}, "cutscenes/helpers.yaml", "no helpers' file", "missing");

        // The runner's vocabulary (cutscene::CheckVocabulary: main's Init plays no game from a set
        // with a problem): the archive's names only what the runner knows, its dialogues the table's;
        // a field, value, test, RAM name, dialogue key or colour the runner doesn't know, or a
        // dialogue past the table, is named with its file
        const int dialogues = assets->GetDialogueError().empty() ? static_cast<int>(assets->GetDialogue().cutscenes.size()) : 0;
        CHECK_MSG(dialogues > 0, "the cutscene dialogues read: " + assets->GetDialogueError());
        {
            const std::string vocabulary = cutscene::CheckVocabulary(set, dialogues);
            CHECK_MSG(vocabulary.empty(), "the cutscenes name only what the runner knows (" + vocabulary + ")");
        }
        const auto unknown = [&](const ArchiveOverlay::Changes& changes, const std::string& file, const std::string& what, const std::string& why)
        {
            const auto changed = ArchiveOverlay::Open(zip, changes);
            CHECK_MSG(changed->GetCutscenesError().empty(), what + ": the cutscenes read (" + changed->GetCutscenesError() + ")");
            if (!changed->GetCutscenesError().empty())
            {
                return;
            }
            const std::string error = cutscene::CheckVocabulary(changed->GetCutscenes(), dialogues);
            CHECK_MSG(Has(error, file) && Has(error, why), what + ": says " + file + " and " + why + " (\"" + error + "\")");
        };
        unknown(replaced(file, "dialogue: 0x00A", "set: {player: {centre_xx: 1}}"), file, "an unknown field", "no field centre_xx");
        unknown(replaced(file, "dialogue: 0x00A", "set: {someone: {x: 1}}"), file, "an unknown target", "no value someone");
        unknown(replaced(file, "dialogue: 0x00A", "set: {ram: {no_such_ram: 1}}"), file, "an unknown RAM name", "no_such_ram");
        unknown(replaced(file, "dialogue: 0x00A", "if: {moon: 1}\n    then:\n      - wait: 1"), file, "an unknown test", "no test moon");
        unknown(replaced(file, "dialogue: 0x00A", "wait_until: {player: {heigth: 0}}"), file, "an unknown field tested", "no field heigth");
        unknown(replaced(file, "dialogue: 0x00A", "dialogue: {id: 0x00A, hlod: 2}"), file, "an unknown dialogue key", "no dialogue key hlod");
        unknown(replaced(file, "dialogue: 0x00A", "dialogue: " + std::to_string(dialogues)), file, "a dialogue past the table",
                "isn't one of the " + std::to_string(dialogues));
        unknown(replaced(file, "dialogue: 0x00A", "fade: {out: purple}"), file, "an unknown colour", "no fade colour purple");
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

    // The input playback (entities/input_playback.yaml) and new_game.yaml's controls_locked
    // With the release's ROM: liblandstalker's read of ShopScript's records (FindShopForRoom's table,
    // which RoomToYaml writes each room's shop from) gives the releases' 28 rooms, and its special items
    ShopAction ToShopAction(const Landstalker::ScriptTable::Action& action)
    {
        if (const auto* script = std::get_if<uint16_t>(&action))
        {
            return {ShopAction::Kind::SCRIPT, *script, {}};
        }
        return {ShopAction::Kind::CODE, 0, std::get<std::string>(action)};
    }

    void CheckShopScriptRom(const std::string& archive, const std::optional<std::filesystem::path>& rom)
    {
        if (!rom)
        {
            return;
        }
        const Landstalker::Rom game(rom->string());
        const Landstalker::ScriptData script(game);
        CHECK_MSG(script.GetShopTablesError().empty(), "the ROM's shop tables read: " + script.GetShopTablesError());
        const std::vector<uint16_t> rooms = script.GetShopScriptRooms();
        CHECK_EQ(rooms.size(), SHOP_SCRIPT_ROOMS.size());
        CHECK(std::set<uint16_t>(rooms.begin(), rooms.end()) == SHOP_SCRIPT_ROOMS);
        // ShopSpecialItemsScript: the releases' 19 records
        const auto items = script.GetItemTable();
        CHECK_MSG(items && items->size() == SPECIAL_ITEM_RECORDS, "the ROM's special items: " + std::to_string(items ? items->size() : 0));
        // The archive's shop blocks (the disassembly's too) are the ROM's records: each room's
        // modifiers and five words, and the special items the room can find (its own and any
        // room's), in the table's order, each a whole record's words and its data
        const auto assets = OpenAssetSource(archive);
        const auto shops = script.GetShopTable();
        for (const auto& shop : shops ? *shops : std::vector<Landstalker::ScriptTable::Shop>{})
        {
            const std::string name = archive + ": room " + std::to_string(shop.room) + "'s shop";
            const std::optional<ShopRecord> read = assets->GetShopRecord(shop.room);
            CHECK_MSG(read.has_value(), name + " is in the archive");
            if (!read)
            {
                continue;
            }
            // (The words' routines by name: the ROM's labels; the archive's ScriptJumps name their
            // functions, the generated names, but for GainItem and the bare rts CS_NULL)
            ShopRecord expected;
            expected.price_modifier = shop.markup;
            expected.lifestock_price_modifier = shop.lifestock_markup;
            expected.on_enter = ToShopAction(shop.actions[0]);
            expected.on_leave = ToShopAction(shop.actions[1]);
            expected.on_pickup = ToShopAction(shop.actions[2]);
            expected.on_put_down = ToShopAction(shop.actions[3]);
            expected.on_steal = ToShopAction(shop.actions[4]);
            for (const auto& item : items ? *items : std::vector<Landstalker::ScriptTable::Item>{})
            {
                if ((item.shop & 0x8000) == 0 && item.shop != shop.room)
                {
                    continue;
                }
                ShopSpecialItem special;
                special.item = item.item;
                if ((item.shop & 0x8000) == 0)
                {
                    special.room = item.shop;
                }
                for (const auto& action : item.actions)
                {
                    special.actions.push_back(ToShopAction(action));
                }
                special.data = item.other;
                expected.special.push_back(special);
            }
            const auto named = [](ShopRecord record) {
                const auto strip = [](ShopAction& a) {
                    if (a.kind == ShopAction::Kind::CODE && a.code != "CS_NULL" && a.code != "GainItem") a.code = "*";
                };
                for (ShopAction* a : {&record.on_enter, &record.on_leave, &record.on_pickup, &record.on_put_down, &record.on_steal}) strip(*a);
                for (ShopSpecialItem& item : record.special)
                {
                    for (ShopAction& a : item.actions) strip(a);
                }
                return record;
            };
            CHECK_MSG(named(*read) == named(expected), name + " is the ROM's record");
        }
    }

    // The chests: one source, the rooms' chests lists (with no_chests_flag), which the engine lays
    // out as the game's table (AssetSource::GetChestTable) and from which it gives each chest its
    // index and contents (LookupChestContents, by GetOriginalRoomNum's room). With the ROM: the
    // table is its RoomChestOffsets and ChestContents, byte for byte, and every room's chests are
    // what the game would read there. Without: an edit of a room's list is what its variant's
    // chest holds, and the keys the engine derives are refused in the YAML.
    void CheckChests(const std::filesystem::path& zip, const std::optional<std::filesystem::path>& rom)
    {
        const auto assets = ArchiveOverlay::Open(zip);
        const AssetSource::ChestTable& table = assets->GetChestTable();
        CHECK_EQ(table.offsets.size(), assets->GetRoomCount());
        const RoomTransitions& transitions = assets->GetRoomTransitions();
        // Each room's chests, as the engine set them up (index, contents)
        std::vector<std::vector<std::pair<uint8_t, std::optional<uint8_t>>>> chests(assets->GetRoomCount());
        std::size_t count = 0;
        for (std::size_t room = 0; room < assets->GetRoomCount(); ++room)
        {
            for (const RoomEntity& entity : assets->GetRoom(static_cast<uint16_t>(room)).entities)
            {
                if (entity.chest_index)
                {
                    chests[room].emplace_back(*entity.chest_index, entity.chest_found);
                    ++count;
                }
            }
        }
        CHECK_MSG(count > 200, zip.string() + ": the chests have indices (" + std::to_string(count) + ")");
        // Room712 stands in for Room711 (on flag 320): its chest is Room711's, the Thunder Sword (3),
        // though its own list says 63. Room629 stands in for Room627, which has none: it reads the
        // table past Room627's start, which is the next list's, Lifestock (62), Room629's own.
        CHECK(OriginalRoom(transitions, 712) == 711 && OriginalRoom(transitions, 629) == 627);
        CHECK_MSG(chests[712].size() == 1 && chests[712][0].first == table.offsets[711] && chests[712][0].second == 3,
                  zip.string() + ": Room712's chest is Room711's, the Thunder Sword");
        CHECK_MSG(chests[629].size() == 1 && chests[629][0].first == table.offsets[627] && chests[629][0].second == 62,
                  zip.string() + ": Room629's chest reads Room627's place in the table");
        if (rom)
        {
            const Landstalker::Rom game(rom->string());
            const uint32_t offsets_begin = Landstalker::Disasm::ReadOffset16(game, Landstalker::RomLabels::Rooms::CHEST_OFFSETS);
            const uint32_t contents_begin = Landstalker::Disasm::ReadOffset16(game, Landstalker::RomLabels::Rooms::CHEST_CONTENTS);
            const uint32_t contents_end = game.get_section(Landstalker::RomLabels::Rooms::CHEST_SECTION).end;
            const auto offsets = game.read_array<uint8_t>(offsets_begin, contents_begin - offsets_begin);
            const auto contents = game.read_array<uint8_t>(contents_begin, contents_end - contents_begin);
            CHECK_MSG(offsets.size() >= table.offsets.size() && std::equal(table.offsets.begin(), table.offsets.end(), offsets.begin()),
                      zip.string() + ": the chest offsets are the ROM's RoomChestOffsets");
            // The ROM's section may be padded with $FF after the lists
            CHECK_MSG(contents.size() >= table.contents.size() && std::equal(table.contents.begin(), table.contents.end(), contents.begin()) &&
                          std::all_of(contents.begin() + static_cast<std::ptrdiff_t>(std::min(contents.size(), table.contents.size())),
                                      contents.end(), [](uint8_t b) { return b == 0xFF; }),
                      zip.string() + ": the chest contents are the ROM's ChestContents");
            // Every chest, as the game sets it up from the ROM's bytes
            bool all = true;
            for (std::size_t room = 0; room < chests.size(); ++room)
            {
                const uint16_t original = OriginalRoom(transitions, static_cast<uint16_t>(room));
                for (std::size_t k = 0; k < chests[room].size(); ++k)
                {
                    const auto index = static_cast<uint8_t>(offsets[original] + k);
                    const std::optional<uint8_t> found = index < table.contents.size() ? std::optional<uint8_t>(contents[index]) : std::nullopt;
                    if (chests[room][k] != std::pair{index, found})
                    {
                        CHECK_MSG(false, zip.string() + ": room " + std::to_string(room) + "'s chest " + std::to_string(k) + " isn't the ROM's");
                        all = false;
                    }
                }
            }
            CHECK_MSG(all, zip.string() + ": every chest is the ROM's (" + std::to_string(count) + ")");
        }
        // An edit of Room711's list is Room712's chest: one source
        {
            const std::string room711 = Text(ZipFiles(zip), "rooms/Room711.yaml");
            const std::string from = "  chests:\n    - 3";
            CHECK_MSG(Has(room711, from), "Room711.yaml lists the Thunder Sword");
            std::string edited = room711;
            if (Has(edited, from))
            {
                edited.replace(edited.find(from), from.size(), "  chests:\n    - 5");
            }
            const auto changed = ArchiveOverlay::Open(zip, {{"rooms/Room711.yaml", edited}});
            const RoomGraphics room712 = changed->GetRoom(712);
            const auto found = std::find_if(room712.entities.begin(), room712.entities.end(), [](const RoomEntity& e) { return e.chest_index.has_value(); });
            CHECK_MSG(found != room712.entities.end() && found->chest_found == 5, "Room711's list edited is Room712's chest");
        }
        // Refused: the derived keys, a chests list that isn't one, a room with no_chests_flag and chests
        {
            const std::string room712 = Text(ZipFiles(zip), "rooms/Room712.yaml");
            const std::string key = "chest_contents: 63";
            CHECK_MSG(Has(room712, key), "Room712.yaml's chest has chest_contents: 63");
            for (const std::string& extra : {std::string("chest_index: 194"), std::string("chest_found: 3")})
            {
                std::string edited = room712;
                if (Has(edited, key))
                {
                    const std::size_t at = edited.find(key);
                    const std::size_t indent = at - edited.rfind('\n', at) - 1;
                    edited.insert(edited.find('\n', at) + 1, std::string(indent, ' ') + extra + "\n");
                }
                const auto changed = ArchiveOverlay::Open(zip, {{"rooms/Room712.yaml", edited}});
                CheckRefused(Thrown([&] { changed->GetRoom(712); }), "Room712.yaml", "a chest's " + extra);
            }
            const std::string list = "  chests:\n    - 63";
            CHECK_MSG(Has(room712, list), "Room712.yaml lists 63");
            const auto refused = [&](const std::string& to, const std::string& what)
            {
                std::string edited = room712;
                if (Has(edited, list))
                {
                    edited.replace(edited.find(list), list.size(), to);
                }
                const auto changed = ArchiveOverlay::Open(zip, {{"rooms/Room712.yaml", edited}});
                CHECK_MSG(changed->GetRoomCount() == 0, what + ": no rooms");
                CheckRefused(changed->GetRoomsError(), "Room712.yaml", what);
            };
            refused("  chests: 63", "a chests list that isn't a list");
            refused("  chests:\n    - 256", "a chest of 256");
            std::string flagged = room712;
            const std::string flag = "no_chests_flag: false";
            if (Has(flagged, flag))
            {
                flagged.replace(flagged.find(flag), flag.size(), "no_chests_flag: true");
            }
            const auto changed = ArchiveOverlay::Open(zip, {{"rooms/Room712.yaml", flagged}});
            CheckRefused(changed->GetRoomsError(), "Room712.yaml", "a room with no_chests_flag and chests");
        }
    }

    void CheckInputPlayback(const std::filesystem::path& zip, const std::optional<std::filesystem::path>& rom)
    {
        const std::string path = "entities/input_playback.yaml";
        const auto assets = ArchiveOverlay::Open(zip);
        CHECK_MSG(assets->GetInputPlaybackError().empty(), "the input playback read: " + assets->GetInputPlaybackError());
        if (!assets->GetInputPlaybackError().empty())
        {
            return;
        }
        const InputPlaybackRules& rules = assets->GetInputPlaybackRules();
        // The releases': 61 sequences, the code's uses (the same in all six)
        CHECK_EQ(rules.sequences.size(), static_cast<std::size_t>(61));
        const auto ways = [](const InputPlaybackRules::Ways& w) { return std::vector<std::size_t>{w.ne, w.se, w.sw, w.nw}; };
        CHECK_MSG(ways(rules.doors) == (std::vector<std::size_t>{2, 0, 3, 1}), "uses.doors: HandleFloorDoorNE/SE/SW/NW's");
        CHECK_EQ(rules.door_warp_timer, 2);
        CHECK_MSG(ways(rules.ice) == (std::vector<std::size_t>{54, 55, 56, 57}), "uses.ice: HandleIceNE..NW's");
        CHECK_MSG(ways(rules.recoil) == (std::vector<std::size_t>{7, 5, 6, 4}), "uses.recoil: DamageRecoilCmd's");
        CHECK_MSG(rules.death == 8 && rules.gola_stun == 8 && rules.stone_warrior_stun == 8, "uses.death and enemy_stun: 8");
        CHECK_MSG(rules.lock == 9 && rules.rescue_lock == 9, "uses.lock and rescue_lock: 9");
        CHECK_MSG(rules.sequences.size() > 9 && rules.sequences[9].steps.size() == 1 && rules.sequences[9].steps[0].IsHold() &&
                      rules.sequences[9].steps[0].buttons == 0 && rules.sequences[9].name == "Lock",
                  "sequence 9, Lock: a hold with no buttons");
        // Every PlaybackInput a script holds plays one of them (its byte through ext.w: $80 or more
        // plays sequence 0)
        const auto behaviours = assets->GetBehaviours();
        CHECK_MSG(behaviours != nullptr, "the behaviours read: " + assets->GetBehavioursError());
        if (behaviours)
        {
            const auto& program = behaviours->program;
            std::size_t plays = 0;
            for (uint32_t at = 0; at < program.GetSize(); ++at)
            {
                const auto* command = program.IsRecordStart(at) ? program.GetCommand(program.GetByte(at)) : nullptr;
                if (!command || command->name != "PlaybackInput")
                {
                    continue;
                }
                ++plays;
                const uint8_t param = program.GetByte(at + 1);
                const std::size_t sequence = param >= 0x80 ? 0 : param;
                CHECK_MSG(sequence < rules.sequences.size(), program.Describe(at) + ": sequence " + std::to_string(param) + " is in the table");
            }
            CHECK_EQ(plays, static_cast<std::size_t>(47));
        }
        // With the release's ROM: the table its bytes (61 sequences, each one's pairs then $80, the
        // $FF pad), or the sequences that differ
        if (rom)
        {
            const Landstalker::Rom game(rom->string());
            const auto section = game.get_section(Landstalker::RomLabels::Sprites::INPUT_PLAYBACK_SECTION);
            const auto bytes = game.read_array<uint8_t>(section.begin, section.size());
            std::vector<std::vector<uint8_t>> rom_sequences(1);
            for (std::size_t i = 0; i < bytes.size() && !(bytes[i] == 0xFF && rom_sequences.back().empty()); ++i)
            {
                if (bytes[i] == 0x80)
                {
                    rom_sequences.emplace_back();
                    continue;
                }
                rom_sequences.back().push_back(bytes[i]);
            }
            rom_sequences.pop_back();
            std::string differ;
            for (std::size_t k = 0; k < std::max(rom_sequences.size(), rules.sequences.size()); ++k)
            {
                std::vector<uint8_t> have;
                if (k < rules.sequences.size())
                {
                    for (const auto& step : rules.sequences[k].steps)
                    {
                        have.push_back(step.buttons);
                        have.push_back(step.timer);
                    }
                }
                if (k >= rom_sequences.size() || k >= rules.sequences.size() || have != rom_sequences[k])
                {
                    differ += (differ.empty() ? "" : ", ") + std::to_string(k);
                }
            }
            CHECK_MSG(differ.empty(), "the table is the ROM's (" + rom->string() + "): " +
                                          (differ.empty() ? std::string("the same") : "sequences " + differ + " differ"));
        }

        // Refused, naming the file and the line
        const std::string text = Text(ZipFiles(zip), path);
        const auto changed = [&](const std::string& from, const std::string& to)
        {
            std::string out = text;
            const auto at = out.find(from);
            CHECK_MSG(at != std::string::npos, "the file holds \"" + from + "\"");
            return at == std::string::npos ? out : out.replace(at, from.size(), to);
        };
        const std::string first = "    steps: [{buttons: [down, right], frames: 18}]\n";
        const auto refused = [&](const std::optional<std::string>& file, const std::string& what, const std::string& why, bool line = true)
        {
            const auto changed_assets = ArchiveOverlay::Open(zip, {{path, file}});
            const std::string error = changed_assets->GetInputPlaybackError();
            CheckRefused(error, path, what);
            CHECK_MSG(Has(error, why) && (!line || Has(error, "line ")), what + ": saying " + why + (line ? " and the line" : "") +
                                                                            " (\"" + error + "\")");
            CHECK_MSG(!Thrown([&] { changed_assets->GetInputPlaybackRules(); }).empty(), what + ": no rules");
            CHECK_MSG(changed_assets->GetRoomsError().empty() && changed_assets->GetPhysicsError().empty(), what + ": the rest reads");
        };
        refused(std::nullopt, "no input playback", path, false);
        refused(changed(first, "    steps: []\n"), "an empty sequence", "at least one step");
        refused(changed(first, "    steps: [{buttons: [down, right]}]\n"), "a step with neither frames nor hold", "must give frames");
        refused(changed(first, "    steps: [{buttons: [], hold: true}, {buttons: [down, right], frames: 18}]\n"), "a step after a hold",
                "follows a hold");
        refused(changed(first, "    steps: [{buttons: [down, start], frames: 18}]\n"), "START", "START ends a sequence");
        refused(changed(first, "    steps: [{buttons: [down, jump], frames: 18}]\n"), "an unknown button", "'jump'");
        for (const char* frames : {"0", "254", "255"})
        {
            refused(changed(first, "    steps: [{buttons: [down, right], frames: " + std::string(frames) + "}]\n"),
                    std::string("frames ") + frames, "1-253");
        }
        refused(changed(first, "    steps: [{buttons: [down, right], frames: 18, speed: 1}]\n"), "an unknown key", "unknown key 'speed'");
        refused(changed("  lock: 9", "  lock: 61"), "a uses index past the table", "uses.lock is sequence 61", false);
        // 128 frames: the archive's to hold (only the ROM's byte-wise seek can't)
        const auto long_step = ArchiveOverlay::Open(zip, {{path, changed(first, "    steps: [{buttons: [down, right], frames: 128}]\n")}});
        CHECK_MSG(long_step->GetInputPlaybackError().empty() && !long_step->GetInputPlaybackRules().sequences.empty() &&
                      long_step->GetInputPlaybackRules().sequences[0].steps.size() == 1 &&
                      long_step->GetInputPlaybackRules().sequences[0].steps[0].timer == 128,
                  "128 frames read: " + long_step->GetInputPlaybackError());

        // new_game.yaml: the new game starts locked (ClearGameData), and the key is required
        const std::string new_game = "state/new_game.yaml";
        CHECK_MSG(assets->GetGameStateError().empty() && assets->GetNewGameRules().controls_locked, "new_game.yaml: controls_locked: true");
        std::string new_text = Text(ZipFiles(zip), new_game);
        const auto key = new_text.find("controls_locked: true");
        CHECK_MSG(key != std::string::npos, "new_game.yaml holds controls_locked: true");
        if (key != std::string::npos)
        {
            const auto end = new_text.find('\n', key);
            new_text.erase(key, end + 1 - key);
            CheckRefused(ArchiveOverlay::Open(zip, {{new_game, new_text}})->GetGameStateError(), new_game, "new_game.yaml without controls_locked");
        }
    }

    // A graphics/effects/ bitmap's layout: its tile size (pixels), count and bit depth
    struct EffectLayout
    {
        int tile_width = 0, tile_height = 0, tiles = 0, bpp = 0;
        std::string block;
    };
    std::optional<EffectLayout> ReadEffectLayout(const ZipFiles& files, const std::string& base)
    {
        const auto yaml = files.Read(base + ".yaml");
        if (!yaml || !files.Read(base + ".png"))
        {
            return std::nullopt;
        }
        const YAML::Node node = YAML::Load(std::string(yaml->begin(), yaml->end()));
        EffectLayout layout;
        layout.tile_width = node["tile_width"].as<int>();
        layout.tile_height = node["tile_height"].as<int>();
        layout.tiles = node["tiles"].as<int>();
        layout.bpp = node["bpp"].as<int>();
        layout.block = node["block_layout"] ? node["block_layout"].as<std::string>() : "";
        return layout;
    }

    // The combat values (entities/combat.yaml), the damage floors (physics.yaml's floors.damage), the
    // enemy AI routines (enemy_ai.yaml's routines) and the effect graphics (graphics/effects/)
    void CheckCombat(const std::filesystem::path& zip)
    {
        const auto assets = ArchiveOverlay::Open(zip);
        CHECK_MSG(assets->GetEntitiesError().empty(), "the entities and combat.yaml read: " + assets->GetEntitiesError());
        if (assets->GetEntitiesError().empty())
        {
            // The six releases' (combat_read_test reads them from the ROMs and the disassembly)
            const auto& combat = assets->GetCombatRules();
            CHECK_MSG(combat.Get("sweep", "hit_sound") == 0x67 && combat.Get("sweep", "clink_sound") == 0x52 &&
                          combat.Get("enemy_death", "sound") == 0x66 && combat.Get("player_attack", "spread") == 0x60 &&
                          combat.GetList("charged", "boost") == std::vector<int64_t>({0x1C0, 0x180, 0x200, 0x140}),
                      "combat.yaml holds the game's values");
            const auto& stats = assets->GetEntitySpawnRules().enemy_stats;
            CHECK_MSG(stats.invincible_health == 0xFF && stats.defence_shift == 7 && stats.attack_mask == 0x7F && stats.attack_shift == 8,
                      "the enemy stats decode by combat.yaml's enemy_stats");
        }
        const std::string combat_path = "entities/combat.yaml";
        CheckRefused(ArchiveOverlay::Open(zip, {{combat_path, std::nullopt}})->GetEntitiesError(), combat_path, "no combat.yaml");
        CheckRefused(ArchiveOverlay::Open(zip, {{combat_path, "enemy_stats: {invincible_health: 0xff}\n"}})->GetEntitiesError(), combat_path,
                     "a combat.yaml without most of its values");
        const auto& physics = assets->GetPhysicsRules();
        CHECK_MSG(assets->GetPhysicsError().empty() && physics.spikes_damage.floor == 0x10 && physics.spikes_damage.strength == 0x100 &&
                      physics.spikes_damage.blocked_by == 6 && physics.swamp_damage.floor == 0x19 && physics.swamp_damage.strength == 0x100 &&
                      !physics.swamp_damage.blocked_by && physics.lava_damage.floor == 0x29 && physics.lava_damage.strength == 0x500 &&
                      physics.lava_damage.blocked_by == 5,
                  "physics.yaml's floors.damage holds the game's damage floors");
        for (std::size_t way = 0; way < physics.ice.size(); ++way)
        {
            CHECK_MSG(physics.ice[way].floor == 0x2A + way && physics.ice[way].blocked_by == 8,
                      "physics.yaml's floors.ice holds the game's ice floor " + std::to_string(way) + " (NE, SE, SW, NW)");
        }
        const std::string physics_path = "entities/physics.yaml";
        std::string physics_text = Text(ZipFiles(zip), physics_path);
        const auto damage = physics_text.find("  damage:");
        const auto arrival = physics_text.find("\narrival:");
        CHECK_MSG(damage != std::string::npos && arrival != std::string::npos && damage < arrival, "physics.yaml has floors.damage");
        if (damage != std::string::npos && arrival != std::string::npos && damage < arrival)
        {
            physics_text.erase(damage, arrival + 1 - damage);
            CheckRefused(ArchiveOverlay::Open(zip, {{physics_path, physics_text}})->GetPhysicsError(), physics_path,
                         "a physics.yaml without floors.damage");
        }
        const auto behaviours = assets->GetBehaviours();
        CHECK_MSG(behaviours && behaviours->enemy_ai_routines.size() == behaviours->enemy_ai_types.size() &&
                      behaviours->enemy_ai_routines.size() == 70 && behaviours->enemy_ai_routines.front() == "Orc1" &&
                      behaviours->enemy_ai_routines.back() == "StoneWarrior",
                  "enemy_ai.yaml names a routine for each type");
        const std::string ai_path = "entities/enemy_ai.yaml";
        const std::string ai_text = Text(ZipFiles(zip), ai_path);
        const auto routines = ai_text.find("routines:");
        CHECK_MSG(routines != std::string::npos, "enemy_ai.yaml has routines");
        if (routines != std::string::npos)
        {
            CheckRefused(ArchiveOverlay::Open(zip, {{ai_path, ai_text.substr(0, routines)}})->GetBehavioursError(), ai_path,
                         "an enemy_ai.yaml without routines");
            CheckRefused(ArchiveOverlay::Open(zip, {{ai_path, ai_text.substr(0, routines) + "routines: [Orc1]\n"}})->GetBehavioursError(),
                         ai_path, "an enemy_ai.yaml with one routine");
        }

        // The effect graphics, as the overlay and the status icon load them: a charged sword's 2
        // frames of 4x6 tiles ($600 bytes into VRAM $F180, LoadMagicSwordGfx), Gaia's and the coin
        // fall's 3 of 4x4 (the same $600 bytes); an ailment's frames of 4x4 ($200 bytes into $A280,
        // UpdateStatusEffectIcon); 4 bits a pixel
        const ZipFiles files(zip);
        const auto tile_count = [](const EffectLayout& layout) { return layout.tiles * (layout.tile_width / 8) * (layout.tile_height / 8); };
        for (const auto& [name, frames, width, height] : {std::tuple{"MagicSwordGfx", 2, 32, 48}, std::tuple{"IceSwordGfx", 2, 32, 48},
                                                          std::tuple{"ThunderSwordGfx", 2, 32, 48}, std::tuple{"GaiaSwordGfx", 3, 32, 32},
                                                          std::tuple{"CoinFallGfx", 3, 32, 32}})
        {
            const auto layout = ReadEffectLayout(files, std::string("graphics/effects/sword/") + name);
            CHECK_MSG(layout && layout->tiles == frames && layout->tile_width == width && layout->tile_height == height && layout->bpp == 4 &&
                          tile_count(*layout) == 0x600 / 32,
                      std::string("graphics/effects/sword/") + name + ": " + std::to_string(frames) + " frames, $600 bytes");
        }
        int status_frames = 0;
        for (const auto& [ailment, count] : {std::pair{"Poison", 4}, std::pair{"Confusion", 4}, std::pair{"Paralysis", 4}, std::pair{"Curse", 2}})
        {
            for (int frame = 1; frame <= count; ++frame)
            {
                const std::string base = std::string("graphics/effects/status/") + ailment + "AnimFrame" + std::to_string(frame);
                const auto layout = ReadEffectLayout(files, base);
                CHECK_MSG(layout && layout->tiles == 1 && layout->bpp == 4 && tile_count(*layout) == 0x200 / 32 && layout->block == "Block 4x4",
                          base + ": one 4x4 frame, $200 bytes");
                status_frames += layout ? 1 : 0;
            }
        }
        CHECK_MSG(status_frames == 14, "the ailments' 14 icon frames");

        // The status effects (CB5): the game's values, the rules the engine makes of them, and the
        // icon's frames as the engine loads them (AssetSource::GetEffectTiles): as many as each
        // list's frame mask picks, 32x32 each
        if (assets->GetEntitiesError().empty())
        {
            const auto& combat = assets->GetCombatRules();
            CHECK_MSG(combat.Get("status", "icon_left") == 0x10 && combat.Get("status", "icon_up") == 0x40 &&
                          combat.Get("status", "icon_period_mask") == 7 && combat.Get("status", "icon_frame_mask") == 0x18 &&
                          combat.Get("status", "curse_icon_frame_mask") == 8 &&
                          combat.GetList("status", "confusion") ==
                              std::vector<int64_t>({0, 2, 1, 0, 8, 10, 9, 0, 4, 6, 5, 0, 0, 0, 0, 0}),
                      "combat.yaml's status holds the game's icon and confusion values");
            try
            {
                const combat::StatusRules rules = combat::MakeStatusRules(combat);
                const char* const lists[] = {"Poison", "Confusion", "Paralysis", "Curse"};
                for (std::size_t icon = 0; icon < combat::STATUS_ICONS; ++icon)
                {
                    const std::size_t frames = combat::StatusIconFrames(static_cast<combat::StatusIcon>(icon), rules);
                    for (std::size_t frame = 1; frame <= frames; ++frame)
                    {
                        const std::string name = std::string("status/") + lists[icon] + "AnimFrame" + std::to_string(frame);
                        try
                        {
                            const TileImages tiles = assets->GetEffectTiles(name);
                            CHECK_MSG(tiles.width == 32 && tiles.height == 32 && tiles.tiles.size() == 1 && tiles.bpp <= 4,
                                      "graphics/effects/" + name + ": the icon's 32x32 frame, as the engine loads it");
                        }
                        catch (const std::exception& e)
                        {
                            CHECK_MSG(false, "graphics/effects/" + name + " loads: " + e.what());
                        }
                    }
                }
            }
            catch (const std::exception& e)
            {
                CHECK_MSG(false, std::string("the status rules made of combat.yaml: ") + e.what());
            }
        }
        std::string combat_text = Text(files, combat_path);
        const auto confusion = combat_text.find("  confusion: [");
        CHECK_MSG(confusion != std::string::npos, "combat.yaml has status.confusion");
        if (confusion != std::string::npos)
        {
            const auto end = combat_text.find('\n', confusion);
            std::string short_list = combat_text;
            short_list.replace(confusion, end - confusion, "  confusion: [0x0, 0x2, 0x1]");
            CheckRefused(ArchiveOverlay::Open(zip, {{combat_path, short_list}})->GetEntitiesError(), combat_path,
                         "a combat.yaml whose status.confusion has 3 entries");
            std::string past = combat_text;
            past.replace(confusion, end - confusion, "  confusion: [0x10, 0x2, 0x1, 0x0, 0x8, 0xa, 0x9, 0x0, 0x4, 0x6, 0x5, 0x0, 0x0, 0x0, 0x0, 0x0]");
            CheckRefused(ArchiveOverlay::Open(zip, {{combat_path, past}})->GetEntitiesError(), combat_path,
                         "a combat.yaml whose status.confusion names a direction past 15");
        }
    }

    // Friday's animation (entities/friday.yaml): the game's values, the same in all six releases
    // (friday_tests in liblandstalker reads them from the ROMs and the disassemblies; the oracle runs
    // them against each ROM's code), and the file's refusals
    void CheckFriday(const std::filesystem::path& zip)
    {
        const auto assets = ArchiveOverlay::Open(zip);
        CHECK_MSG(assets->GetFridayError().empty(), "friday.yaml reads: " + assets->GetFridayError());
        if (assets->GetFridayError().empty())
        {
            const FridayRules& r = assets->GetFridayRules();
            CHECK_MSG(r.graphic == 0x63 && r.vram == 0x7F0 && r.frame_tiles == 4 && r.size == 0xA08 && r.tile == 0xC7F0,
                      "friday.yaml's sprite: graphic $63 at VRAM $7F0, 4 tiles a frame");
            CHECK_MSG(r.fly_up_y == 0xC8 && r.fly_up_x == 0x118 && r.fly_up_speed == 2 && r.sway_step == 4 && r.sway_centre == 0x118 &&
                          r.sway_end == 0x40 && r.hover_speed == 1 && r.hover_x == 0x118 && r.shake_step == 1 && r.perch_y == 0xA6 &&
                          r.perch_x == 0x115 && r.fly_down_speed == 2 && r.path_flap_step == 4,
                      "friday.yaml's flight values");
            CHECK_MSG(r.sway[0] == -3 && r.sway[7] == -16 && r.spell_tiles == 8 && r.spell_second_frame == 4 && r.spell_third_frame == 8 &&
                          r.spell_sound == 0x76 && r.spell_end == 0x3C && r.flash_colour == 0xEEE &&
                          (r.flash_cram == std::array<uint32_t, 2>{0xC0000000, 0xC01E0000}),
                      "friday.yaml's sway table and spell");
            std::vector<std::size_t> moves;
            for (const FridayRules::Path& path : r.paths)
            {
                moves.push_back(path.moves.size());
            }
            CHECK_MSG((moves == std::vector<std::size_t>({16, 25, 39, 2, 5, 2, 1, 1, 1, 7, 1, 2, 104, 9, 7}) && r.paths[0].x == 448 &&
                           r.paths[0].y == 168 && r.paths[0].moves[0] == FridayRules::Move{5, 416, 176}),
                      "friday.yaml's 15 paths");
        }
        const std::string path = "entities/friday.yaml";
        const std::string text = Text(ZipFiles(zip), path);
        CheckRefused(ArchiveOverlay::Open(zip, {{path, std::nullopt}})->GetFridayError(), path, "no friday.yaml");
        CheckRefused(Thrown([&] { ArchiveOverlay::Open(zip, {{path, std::nullopt}})->GetFridayRules(); }), path, "no friday.yaml (GetFridayRules)");
        CheckRefused(ArchiveOverlay::Open(zip, {{path, "sprite: [\n"}})->GetFridayError(), path, "a friday.yaml that isn't YAML");
        const auto speed = text.find("speed: 0x2");
        CHECK_MSG(speed != std::string::npos, "friday.yaml has a speed of 2");
        if (speed != std::string::npos)
        {
            std::string fast = text;
            fast.replace(speed, 10, "speed: 0x20");
            CheckRefused(ArchiveOverlay::Open(zip, {{path, fast}})->GetFridayError(), path, "a friday.yaml with a speed past 8");
        }
        const auto paths = text.find("\npaths:");
        CHECK_MSG(paths != std::string::npos, "friday.yaml has paths");
        if (paths != std::string::npos)
        {
            CheckRefused(ArchiveOverlay::Open(zip, {{path, text.substr(0, paths + 1)}})->GetFridayError(), path, "a friday.yaml without paths");
        }
        // A refused friday.yaml leaves the rest of the archive read
        CHECK_MSG(ArchiveOverlay::Open(zip, {{path, std::nullopt}})->GetEntitiesError().empty(), "no friday.yaml: the entities still read");
    }
}

namespace
{
    // Every file under folder (recursively), as paths from the archive's root
    void ListAll(const AssetFiles& files, const std::string& folder, std::vector<std::string>& out)
    {
        for (const std::string& name : files.List(folder).value_or(std::vector<std::string>{}))
        {
            if (!name.empty() && name.back() == '/')
            {
                ListAll(files, folder + "/" + name.substr(0, name.size() - 1), out);
            }
            else
            {
                out.push_back(folder + "/" + name);
            }
        }
    }

    void CheckColours(const std::filesystem::path& zip)
    {
        const ZipFiles files(zip);
        std::vector<std::string> paths;
        ListAll(files, "graphics", paths);
        int palettes = 0, yamls = 0, pngs = 0, off_grid = 0;
        for (const std::string& path : paths)
        {
            const bool palette = path.rfind("graphics/palettes/", 0) == 0;
            // (The static screens' pictures aren't line-relative: each says its colours, and its values are
            // the screen's 64 slots)
            const bool picture = path.rfind("graphics/pictures/", 0) == 0;
            if (path.size() > 5 && path.substr(path.size() - 5) == ".yaml")
            {
                ++yamls;
                const YAML::Node yaml = YAML::Load(files.ReadText(path));
                if (!yaml.IsMap())
                {
                    continue;
                }
                CHECK_MSG(!yaml["own_slots"] && !yaml["own_colours"], path + ": a vanilla palette has no own colours");
                const YAML::Node colours = yaml["colours"];
                if (picture)
                {
                    CHECK_MSG(colours && colours.IsScalar() && colours.Scalar() == "slots", path + ": a vanilla picture is colours: slots");
                }
                else
                {
                    CHECK_MSG(!(colours && colours.IsScalar()), path + ": a vanilla image isn't colours: " +
                                                                    (colours && colours.IsScalar() ? colours.Scalar() : std::string()));
                }
                if (!palette)
                {
                    continue;
                }
                ++palettes;
                // D4: a code colour off the 3-bit grid is shown rounded: noted
                std::vector<YAML::Node> lists;
                if (colours && colours.IsSequence())
                {
                    lists.push_back(colours);
                }
                if (yaml["steps"] && yaml["steps"].IsSequence())
                {
                    for (const auto& step : yaml["steps"])
                    {
                        lists.push_back(step);
                    }
                }
                for (const auto& list : lists)
                {
                    for (const auto& colour : list)
                    {
                        const std::string text = colour.IsScalar() ? colour.Scalar() : std::string();
                        if (text.size() != 7 || text[0] != '#')
                        {
                            continue; // AssetSource refuses it
                        }
                        const auto value = std::stoul(text.substr(1), nullptr, 16);
                        bool on_grid = true;
                        for (const int shift : {16, 8, 0})
                        {
                            const unsigned channel = (value >> shift) & 0xFF;
                            on_grid = on_grid && channel % 36 == 0 && channel <= 252;
                        }
                        if (!on_grid)
                        {
                            ++off_grid;
                            std::printf("note: %s: %s is off the game's 3-bit grid (36 a step) and shows rounded; own_colours give an "
                                        "exact colour\n",
                                        path.c_str(), text.c_str());
                        }
                    }
                }
            }
            else if (path.size() > 4 && path.substr(path.size() - 4) == ".png")
            {
                ++pngs;
                const std::string error = Thrown([&] {
                    const IndexedPng image = DecodeIndexedPng(files.ReadRequired(path), path);
                    const auto most = std::max_element(image.pixels.begin(), image.pixels.end());
                    CHECK_MSG(most == image.pixels.end() || *most < (picture ? 64 : 16),
                              path + ": a vanilla image's values are 0-" + (picture ? "63" : "15") + ", not " +
                                  std::to_string(most == image.pixels.end() ? 0 : *most));
                });
                CHECK_MSG(error.empty(), path + ": a vanilla image is indexed: " + error);
            }
        }
        CHECK_MSG(off_grid == 0, zip.string() + ": " + std::to_string(off_grid) + " code colours off the 3-bit grid");
        CHECK_MSG(palettes > 100 && yamls > palettes && pngs > 100, zip.string() + ": " + std::to_string(palettes) + " palettes, " +
                                                                    std::to_string(yamls) + " YAML files and " + std::to_string(pngs) +
                                                                    " PNGs under graphics/");
        std::printf("colours: %d palettes, %d YAML files, %d PNGs\n", palettes, yamls, pngs);
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: %s ARCHIVE.zip [--rom ROM.bin]...\n", argv[0]);
        return 2;
    }
    for (int i = 1; i < argc; ++i)
    {
        const int failed = check::failed;
        const std::string archive = argv[i];
        std::optional<std::filesystem::path> rom;
        if (i + 1 < argc && std::string(argv[i + 1]) == "--rom")
        {
            if (i + 2 >= argc)
            {
                std::fprintf(stderr, "--rom needs a ROM\n");
                return 2;
            }
            rom = argv[i + 2];
            i += 2;
        }
        try
        {
            CheckInputPlayback(archive, rom);
            CheckShopScriptRom(archive, rom);
            CheckChests(archive, rom);
            CheckValues(archive);
            CheckState(archive);
            CheckRefusals(archive);
            CheckScripts(archive);
            CheckTransitions(archive);
            CheckConditionSlots(archive);
            CheckRoomActions(archive);
            CheckItemUse(archive);
            CheckCutscenes(archive);
            CheckDialogue(archive, rom);
            CheckViewMasks(archive);
            CheckCombat(archive);
            CheckFriday(archive);
            CheckColours(archive);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, std::string("threw: ") + e.what());
        }
        std::printf("%s: %s\n", archive.c_str(), check::failed == failed ? "passed" : "FAILED");
    }
    std::printf("archive_check: %d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed ? 1 : 0;
}
