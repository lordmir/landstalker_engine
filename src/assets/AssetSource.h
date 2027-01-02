#ifndef _ASSET_SOURCE_H_
#define _ASSET_SOURCE_H_

#include "ArchiveRules.h"
#include "BehaviourProgram.h"
#include "EntityTypes.h"
#include "ActionRules.h"
#include "DebugMenuData.h"
#include "ShopRecord.h"
#include "combat/CombatRules.h"
#include "friday/FridayRules.h"
#include "EquipmentRules.h"
#include "GameText.h"
#include "PaletteOps.h"
#include "PhysicsRules.h"
#include "InputPlaybackRules.h"
#include "RoomGraphics.h"
#include "RoomTransitions.h"
#include "SineTable.h"
#include "SpriteGraphics.h"
#include "TextEncoding.h"
#include "TileImages.h"
#include "rooms/RoomActionData.h"
#include "screens/ScreenRules.h"

#include <landstalker/items/ItemUse.h>
#include <landstalker/cutscenes/Cutscenes.h>
#include <landstalker/dialogue/Dialogue.h>
#include "script/ScriptLibrary.h"
#include "state/StateRules.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// A 2D tilemap as the VDP sees it: each entry holds the absolute tile index (bits 0-10)
// plus the horizontal (bit 11) and vertical (bit 12) flip flags.
struct TilemapData
{
    static constexpr uint16_t INDEX_MASK = 0x07FF;
    static constexpr uint16_t HFLIP = 0x0800;
    static constexpr uint16_t VFLIP = 0x1000;

    std::size_t width = 0;
    std::size_t height = 0;
    uint16_t base = 0; // VRAM tile the map's own tileset is loaded at
    std::vector<uint16_t> tiles;
};

// Transient input to the Cube driver, in liblandstalker's audio export format.
struct SoundBank
{
    std::string instruments, parameters, samples;
    std::vector<uint8_t> pcm0, pcm1;
    std::map<uint8_t, std::string> tracks; // Driver command -> music or SFX YAML
};

class AssetFiles;

namespace YAML
{
    class Node;
}

// The game's assets, read from the files of an assets archive (docs/assets_format.md): the ZIP
// file extract_assets makes from a ROM or the disassembly, a folder laid out the same way, or a ROM
// itself, whose files are made from it as they are read (RomFiles). Assets are looked up by their
// liblandstalker names, e.g. "MainFont", the same whatever the source.
class AssetSource
{
public:
    // The newest archive format version this reads
    static constexpr int FORMAT_VERSION = 1;

    // Throws if the files aren't an assets archive this can read, or lack a file the engine needs.
    // description, if given, replaces the one made from the archive's manifest.
    explicit AssetSource(std::unique_ptr<AssetFiles> files, std::optional<std::string> description = std::nullopt);
    ~AssetSource();

    std::string GetDescription() const { return description; }
    // The assets as an assets archive (a ZIP file), to save and edit: the archive itself, or the
    // one extract_assets would make from the ROM. Throws std::runtime_error if it can't be made.
    std::vector<uint8_t> MakeArchive() const;
    // What to tell whoever makes it, a line for each static screen that won't be shown, and why: those
    // it is without (the manifest's left_out), and those whose values the engine can't use; "" for
    // an archive with every screen
    std::string GetArchiveWarning() const;
    const std::string& GetLanguage() const { return language; }
    SoundBank GetSoundBank() const;

    // A tileset or font, one image per tile. allowed: whether it may be drawn in own colours or true
    // colour (docs/assets_format.md, Bitmaps): only for a caller that draws them.
    TileImages GetTileImages(const std::string& name, AllowedColours allowed = AllowedColours::SLOTS) const;
    // An effect's tiles (graphics/effects/<name>: "status/PoisonAnimFrame1", ...), one image per tile,
    // in the code's colours, own colours or true colour (AddFrames makes a sheet of them)
    TileImages GetEffectTiles(const std::string& name) const;
    // Genesis-format (0BGR) colours, in the order of the slots the file lists (or as listed if it
    // lists none)
    std::vector<uint16_t> GetPalette(const std::string& name) const;
    // A palette file of a line, as the line's words in its slots (first_slot to last_slot, as the
    // file lists them or in order if it lists none; the rest 0) and its own colours, which only a
    // line drawn with them may have (allow_own; refused otherwise). kind names the palette in errors
    // ("a room palette"). docs/assets_format.md, Palettes.
    PaletteLine ReadPaletteLine(const std::string& name, int first_slot, int last_slot, const char* kind, bool allow_own) const;
    TilemapData GetTextboxTilemap(const std::string& name) const;

    // How the source's release encodes text, for merging its fonts into the engine's
    const TextEncoding& GetTextEncoding() const { return *encoding; }

    // Text, converted from the release's character codes (see GameText), without the end-of-string marker
    std::size_t GetMainStringCount() const { return strings.main.size(); }
    GameText GetMainString(std::size_t index) const;
    // Name of character id: 1000+ are the special characters (Nigel, Friday...), the rest index
    // the character name table, with out-of-range ids getting the default name (cf. GetChrName)
    GameText GetCharacterName(uint16_t id) const;
    // Item name for ids below $40, menu string (id - $40) otherwise (cf. LoadUncompressedString)
    GameText GetItemOrMenuString(uint16_t id) const;
    // Voice blip sound effect of special character id (1000+), 0 if none. (Another character's
    // depends on the room: it is that of the type of the room's first entity that talks as the
    // character, EntityType::talk_sfx; see GetSpeakerSfx, scriptfuncs_interpreter.asm.)
    uint8_t GetTalkSoundEffect(uint16_t id) const;

    // The Use menu's items, in its order (entities/inventory.bin, InventoryItems), skipping the
    // table's empty slots ($FF). Throws std::runtime_error, naming the file, if it is missing or
    // lists anything else that isn't an item of GetEntityTypes() (or those can't be read).
    std::vector<uint8_t> GetInventoryItems() const;
    // The Equip menu's grid (entities/equip_inventory.bin, EquipInventoryLayout): a row of five
    // each for the swords, armours, boots and rings. An entry's bits 0-6 are an item (for its name
    // and icon), and bit 7 marks the row's default, which is always there and equips nothing.
    // Throws std::runtime_error, naming the file, if it is missing, isn't that size, or names
    // something that isn't an item of GetEntityTypes() (or those can't be read).
    std::array<uint8_t, 20> GetEquipInventoryLayout() const;

    // Rooms, by index (0 to GetRoomCount() - 1). A source whose rooms can't be read (e.g. a
    // damaged ROM, or an archive without rooms/rooms.yaml, rooms/room_effects.yaml,
    // rooms/room_palettes.yaml, rooms/view_masks.yaml, sound/room_music.yaml or graphics/palettes/KazaltWarpPalette.yaml, or
    // with one of them that can't be read) has none: the rest of it
    // still works, and GetRoomsError() says what went wrong.
    std::size_t GetRoomCount() const { return room_names.size(); }
    // The rooms' names (rooms/rooms.yaml), by index
    const std::vector<std::string>& GetRoomNames() const { return room_names; }
    const std::string& GetRoomsError() const { return rooms_error; }
    // Throws std::out_of_range for a bad index, or std::runtime_error, naming the file, if the
    // room's data can't be read (its entities included)
    RoomGraphics GetRoom(uint16_t index) const;
    // The room's characters (its characters list: RoomDialogueTable's runs, a dialogue slot each,
    // which GetDialogueForRoom finds by room), or nullopt if the room has none (no entry in the
    // table: the list's absent or empty). Read from the room's file each time. Throws as GetRoom.
    std::optional<std::vector<uint16_t>> GetRoomCharacters(uint16_t index) const;
    // The room's ShopScript record (FindShopForRoom's, which the shop routines look up by
    // g_OriginalRoom): dialogue/shops.yaml's, or nullopt if it has none. Throws as GetRoom, or
    // GetDialogue's error if the dialogue can't be read.
    std::optional<ShopRecord> GetShopRecord(uint16_t index) const;
    // The debug menu (state/debug_menu.yaml), read when the source is opened, on its own: without
    // the file, or with one that isn't the format, there is none, GetDebugMenuError() says why,
    // and GetDebugMenu throws std::runtime_error saying it.
    const DebugMenuData& GetDebugMenu() const;
    const std::string& GetDebugMenuError() const { return debug_menu_error; }
    // What the rooms play (sound/room_music.yaml), read with the rooms: throws std::runtime_error
    // saying why if they couldn't be read
    const RoomMusic& GetRoomMusic() const;
    // The game's RoomTransitionLookup, in its order: the rooms' flags.room_transitions merged by
    // their order, read with the rooms (at open: every room file), and empty without them. Each
    // flag is checked against the state's when it is read (GetGameStateError says so if one isn't).
    const RoomTransitions& GetRoomTransitions() const { return room_transitions; }
    // The game's chests table, as liblandstalker writes it into the ROM from the rooms' chests lists
    // (each room's chests, and its no_chests_flag), read with the rooms (at open): offsets, a byte a
    // room (RoomChestOffsets: where its list starts in contents, as a byte; 0 for a room with
    // no_chests_flag), and contents (ChestContents: the lists, in room order). GetRoom's chests
    // take their index and contents from it (RoomEntity::chest_index, chest_found). counts isn't in
    // the ROM: how many chests each room's list has, which the offsets alone don't always tell.
    // Empty without the rooms.
    struct ChestTable
    {
        std::vector<uint8_t> offsets;
        std::vector<uint8_t> contents;
        std::vector<std::size_t> counts;
    };
    const ChestTable& GetChestTable() const { return chest_table; }
    // The room actions (rooms/room_actions.yaml: RoomActionFiles), read at open after the rooms and
    // the game state (their flags must be the state's). Throws std::runtime_error saying why if they
    // couldn't be read (no file, a raw: entry...): the rest reads, but no game is played from such an
    // archive (GameRoomActions).
    const RoomAct::RoomActionList& GetRoomActions() const;
    const std::string& GetRoomActionsError() const { return room_actions_error; }
    // Item use (items/use/ItemNNN.yaml and items/item_use.yaml: ItemUseFiles), read at open after the
    // rooms, the game state and the entities (their flags, rooms and items must be the archive's).
    // Throws std::runtime_error saying why if it couldn't be read: the rest reads, but no game is
    // played from such an archive (GameItemUse).
    const Landstalker::ItemUse::ItemUseData& GetItemUse() const;
    const std::string& GetItemUseError() const { return item_use_error; }
    // The cutscenes (cutscenes/CutsceneNNN.yaml and cutscenes/helpers.yaml: CutsceneFiles), read at
    // open after the item use (their rooms, flags and items must be the archive's), and the intro's
    // end read from those new_game.yaml names (NewGameRules::IntroEnd; the new game can't be read
    // without them). Throws std::runtime_error saying why if they couldn't be read (a missing file,
    // Raw code, a call of a helper that isn't there...): the rest reads.
    const Landstalker::Cutscenes::CutsceneSet& GetCutscenes() const;
    const std::string& GetCutscenesError() const { return cutscenes_error; }
    // The dialogue scripts (dialogue/*.yaml and strings/item_articles.yaml: DialogueFiles), read at
    // open after the cutscenes (their rooms, flags and items must be the archive's). Throws
    // std::runtime_error saying why if they couldn't be read (a missing file, Raw code, a Check
    // refusal...): the rest reads.
    const Landstalker::Dialogue::DialogueData& GetDialogue() const;
    const std::string& GetDialogueError() const { return dialogue_error; }

    // Sprite id's graphics (0 is Nigel), with its size and animation flags, in the code's colours, own
    // colours or true colour. Throws std::out_of_range for an id the source doesn't have, or
    // std::runtime_error, naming the file, if its sheet.yaml can't be read. If only its pictures can't
    // be (its PNG missing, of another size, or with a colour it can't use) it has the rest, its frames
    // without pixels and its picture_error saying why, naming the file: for the caller to log.
    SpriteSheet GetSprite(uint8_t id) const;

    // The entity types (entities/entities.yaml), with their palettes, and how the game spawns a
    // room's entities (entities/spawn_rules.yaml), read when the source is opened. A source whose
    // entities can't be read (one whose sprites can't be, or with one of those files, or a palette
    // they name, missing or malformed) has none: the rest of it still works, GetEntitiesError() says
    // what went wrong, and these throw std::runtime_error saying it.
    const EntityTypes& GetEntityTypes() const;
    const EntitySpawnRules& GetEntitySpawnRules() const;
    const std::string& GetEntitiesError() const { return entities_error; }
    // The combat values the game keeps in its code (entities/combat.yaml), read with the entities
    // (whose enemy stats it decodes: EntitySpawnRules::enemy_stats): a source without them has no
    // entities, GetEntitiesError() saying why, and this throws std::runtime_error saying it.
    const CombatRules& GetCombatRules() const;
    // Friday's overlay animation (entities/friday.yaml: friday/Friday.h runs it), read when the
    // source is opened, with its own error: a source without it (the file missing or malformed)
    // has none, the rest of it still works, GetFridayError() says why, and GetFridayRules throws
    // std::runtime_error saying it.
    const FridayRules& GetFridayRules() const;
    const std::string& GetFridayError() const { return friday_error; }
    // The game's sine table (graphics/effects/SineTable.yaml: the tree and Nole warps, and the island
    // map's flight), with its own error likewise
    const SineTable& GetSineTable() const;
    const std::string& GetSineError() const { return sine_error; }
    // The static screens (the island map, the lithograph, and the logos and title), read when the source
    // is opened (ScreenFiles): each on its own. One with anything it needs missing or wrong (its rules in
    // screens/, the layout, the fades, a palette, a picture) is off: its rules' getter throws
    // std::runtime_error saying what its error says, and the rest of the source still works. Shared, as
    // the screens' programs keep the pictures.
    std::shared_ptr<const screens::ScreenData> GetScreenData() const { return screen_data; }
    const screens::IslandMapRules& GetIslandMapRules() const;
    const std::string& GetIslandMapError() const { return screen_data->islandmap_error; }
    const screens::LithographRules& GetLithographRules() const;
    const std::string& GetLithographError() const { return screen_data->lithograph_error; }
    const screens::StartupRules& GetStartupRules() const;
    const std::string& GetStartupError() const { return screen_data->startup_error; }
    const screens::FadeRules& GetScreenFades() const;
    const std::string& GetScreenFadesError() const { return screen_data->fades_error; }
    const screens::Layout& GetScreenLayout() const;
    const std::string& GetScreenLayoutError() const { return screen_data->layout_error; }
    // graphics/pictures/<name>, read now. Throws std::runtime_error, naming the file, if it is missing or
    // isn't as its YAML says.
    screens::Picture GetPicture(const std::string& name) const;
    // How the game's collision and gravity code works (entities/physics.yaml), read when the source
    // is opened. A source whose rules can't be read (a damaged ROM, one whose sprites can't be read,
    // or with that file missing or malformed) has none: the rest of it still works, the entities
    // included, GetPhysicsError() says what went wrong, and GetPhysicsRules throws
    // std::runtime_error saying it.
    const PhysicsRules& GetPhysicsRules() const;
    const std::string& GetPhysicsError() const { return physics_error; }
    // What the player's action button routines keep in their code (entities/player_actions.yaml),
    // read when the source is opened, on its own: without the file, or with one that isn't the
    // format (docs/assets_format.md), there are none, GetActionRulesError() says why, and
    // GetActionRules throws std::runtime_error saying it.
    const ActionRules& GetActionRules() const;
    const std::string& GetActionRulesError() const { return actions_error; }
    // The input playback (entities/input_playback.yaml): the sequences of scripted pad input and
    // what the game's code plays from them, read when the source is opened, on its own. A source
    // without the file, or with one that isn't the format (docs/assets_format.md: a key missing or
    // unknown, a step with neither frames nor hold, frames outside 1-253, a step after a hold, an
    // unknown button or START, a uses index past the sequences...) has none: GetInputPlaybackError()
    // says why, naming the file (and the line), and GetInputPlaybackRules throws std::runtime_error
    // saying it. There is no fallback.
    const InputPlaybackRules& GetInputPlaybackRules() const;
    const std::string& GetInputPlaybackError() const { return input_playback_error; }
    // What the sword and armour do (entities/equipment.yaml), read when the source is opened, on
    // its own: the player's colours need it even where the entities can't be read. A source whose
    // rules can't be read has none: GetEquipmentError() says why, and GetEquipmentRules and
    // GetPlayerPalette throw std::runtime_error saying it.
    const EquipmentRules& GetEquipmentRules() const;
    const std::string& GetEquipmentError() const { return equipment_error; }
    // What runs the entities' behaviour scripts, read when the source is opened, all together: the
    // scripts (entities/behaviours/: behaviours.yaml listing Behaviour000 to Behaviour1023, then
    // each one's file, packed as the game packs them), what the spawn code does with them
    // (entities/spawn_rules.yaml's behaviours) and the entity types with enemy AI
    // (entities/enemy_ai.yaml). nullptr for a source where any of it can't be read, or holds what
    // the game's code can't (a goto off its script, a script over 255 bytes, a command only the
    // game's code sets...): GetBehavioursError() says why, naming the file, and the entities run no
    // scripts. The rest of the source still works, the entities included.
    std::shared_ptr<const BehaviourData> GetBehaviours() const { return behaviours; }
    const std::string& GetBehavioursError() const { return behaviours_error; }
    // The player's palette line wearing a sword and an armour (item ids; 0 for none), as
    // LoadPlayerPalette and UpdateEquipPal build it: DefaultPlayerPal, with the colour pairs
    // GetEquipmentRules() selects. Throws std::runtime_error, naming the file, if the colours can't
    // be read, or if the rules list no colours for the item. Its own colours are those files', likewise
    // the armour's over the default's and the sword's over both.
    PaletteLine GetPlayerPalette(uint16_t sword = 0, uint16_t armour = 0) const;
    // Palette line 3's colours that its sprites don't load, as InitPalettes sets them: StatusBarPal
    // (the status bar's colours) in its slots, 10-14; the rest 0. Words alone: that file's own colours
    // are the HUD's (ReadPaletteLine), not the sprites' in line 3. Throws std::runtime_error, naming
    // the file, if they can't be read.
    std::array<uint16_t, 16> GetStatusBarPalette() const;
    // The projectiles' glows (graphics/palettes/ProjectilePalette1_<n>.yaml, n from 0 while the
    // files go on): LoadProjectilePalette's entries (d0 - 1), each the colour pair it writes to
    // line 3's slots 8-9 and line 1's 13-14. Throws std::runtime_error, naming the file, if one
    // can't be read.
    std::vector<std::array<uint16_t, 2>> GetProjectilePalettes() const;
    // (CB12B) LoadPal3Low's colours (graphics/palettes/ProjectilePalette2.yaml, slots 2-5: line 3's
    // colours 2-5); none without the file
    std::optional<std::array<uint16_t, 4>> GetProjectilePalette2() const;
    // The Nole warp's colours (graphics/palettes/KazaltWarpPalette.yaml), read with the rooms: the
    // steps it writes to the room's colours 13 and 14, a pair each, indexed 0-7
    // (NoleWarpKazaltFlash: (timer >> 2) & 7). Throws std::runtime_error saying why if the rooms
    // couldn't be read (as when the file can't be, or has fewer than 8 steps).
    const std::vector<std::array<uint16_t, 2>>& GetKazaltWarpPalette() const;
    // The steps NoleWarpKazaltFlash indexes
    static constexpr std::size_t KAZALT_WARP_STEPS = 8;
    // Whether the game's DoTileSwap clears its queue of block copies as a swap is made
    // (rooms/tile_swaps.yaml's clears_pending_block_copies: the FIX_TS_GLITCH build), read with the
    // rooms. The engine has no such queue, so nothing it draws depends on it: the release's value,
    // kept as the archive gives it. Throws std::runtime_error saying why if the rooms couldn't be read.
    bool GetTileSwapsClearPendingBlockCopies() const;

    // The game state's data, read when the source is opened, all together: its sizes and the values
    // its code keeps (state/state.yaml), how a new game starts (state/new_game.yaml, whose rooms are
    // rooms.yaml's) and the flags' names (state/flag_names.yaml). A source where any of it can't be
    // read, or names a flag, item or room the state doesn't have (the room music's flags, the item
    // entity types and the spawn rules' Life Stock included: every item must be below
    // inventory_items), has none: GetGameStateError() says why, naming the file, and these throw
    // std::runtime_error saying it. The rest of the source still works; its rooms' flags are then
    // not checked against the state's sizes.
    const GameStateRules& GetGameStateRules() const;
    const NewGameRules& GetNewGameRules() const;
    const FlagNames& GetFlagNames() const;
    const std::string& GetGameStateError() const { return state_error; }

    // The archive's Lua (lua/lua.yaml and the modules it lists: docs/lua_api.md), read and checked
    // (every module compiled, checked and loaded) when the source is opened, after the game state,
    // whose flag names flag("NAME") reads. nullptr for a source where any of it can't be read or
    // loaded (an archive without lua/lua.yaml included: "lua/lua.yaml is missing: export the
    // archive again"): GetScriptsError() lists every problem, by file and line. The rest of the
    // source still works. A condition whose kind is Lua checks its text against these
    // (script::CheckLuaCondition).
    std::shared_ptr<const script::ScriptLibrary> GetScripts() const { return scripts; }
    // The archive's files (the scripts' archive.read, require of a module lua.yaml doesn't list)
    const AssetFiles& GetFiles() const { return *files; }
    const std::string& GetScriptsError() const { return scripts_error; }

    // The most animations a room's tileset can have: the game's slots (LoadAnimTiles). Any more
    // are never loaded.
    static constexpr std::size_t MAX_TILE_ANIMATIONS = 2;

private:
    // The string tables the dialogue uses, all converted when the source is opened
    struct Strings
    {
        std::vector<GameText> main;
        std::vector<GameText> character_names;
        std::vector<GameText> special_names;
        GameText default_name;
        std::vector<GameText> item_names;
        std::vector<GameText> menu;
        std::vector<uint8_t> talk_sfx; // For each special character
    };

    std::vector<GameText> ReadStrings(const std::string& path) const;
    std::vector<uint8_t> ReadTalkSfx() const;
    // nullopt if the archive has no such list
    std::vector<std::string> ReadNames(const std::string& path, const char* kind, std::size_t max_count) const;
    std::vector<RoomBlock> ReadBlockset(const std::string& name) const;
    // ReadPaletteLine's words, into palette's first_slot to last_slot
    void ReadPaletteSlots(const std::string& name, int first_slot, int last_slot, const char* kind,
        std::array<uint16_t, 16>& palette, bool allow_own = false) const;
    // Likewise with the file's own colours, over those line has
    void OverlayPalette(const std::string& name, int first_slot, int last_slot, const char* kind, PaletteLine& line) const;
    // A palette file as written: its colours as words, its slots (empty if it lists none) and its
    // own colours (refused unless allow_own)
    struct PaletteFile
    {
        std::vector<int> slots;
        std::vector<uint16_t> words;
        OwnColours own;
    };
    PaletteFile ReadPaletteFile(const std::string& name, bool allow_own) const;
    // rooms/room_palettes.yaml (SetRoomPal, mapload.asm): what every room's palette is made with.
    // Required alongside rooms.yaml.
    struct RoomPaletteRules
    {
        std::string lit_palette;           // A lit room's, in place of its own
        std::array<uint16_t, 16> colours{}; // Those no room has its own of: 0, 1 and 15
    };
    RoomPaletteRules ReadRoomPaletteRules() const;
    // A room's palette: its file's slots 2-14, the rest every room's, and its file's own colours
    PaletteLine ReadRoomPalette(const std::string& name) const;
    RoomMap ReadRoomMap(const std::string& name) const;
    // The animations tileset's YAML names, each from its own bitmap (graphics/tilesets/<Name>.*)
    std::vector<RoomTileAnimation> ReadTileAnimations(const std::string& tileset) const;
    // The warps of room index, from its YAML; map is its map (loaded first), which tells which end
    // of a stairway it is in an archive whose warps have no direction
    std::vector<RoomWarp> ReadRoomWarps(const YAML::Node& room, uint16_t index, const std::string& where) const;
    std::vector<RoomDoor> ReadRoomDoors(const YAML::Node& room, const std::string& where) const;
    // A room's fall_destination or climb_destination (key) from its YAML: nullopt for none
    std::optional<uint16_t> ReadRoomDestination(const YAML::Node& room, const char* key, const std::string& where) const;
    // rooms/room_effects.yaml (liblandstalker's RoomData::GetRoomEffectsYaml): what the game does
    // in particular rooms. Required alongside rooms.yaml.
    void ReadRoomEffects();
    // sound/room_music.yaml (RoomData::GetRoomMusicYaml). Required alongside rooms.yaml.
    RoomMusic ReadRoomMusic() const;
    // graphics/palettes/KazaltWarpPalette.yaml. Required alongside rooms.yaml (the warp pads' rooms).
    std::vector<std::array<uint16_t, 2>> ReadKazaltWarpPalette() const;
    // entities/equipment.yaml (SpriteData::GetEquipmentRulesYaml), with the colour pairs its lists select
    EquipmentRules ReadEquipmentRules() const;
    // Whether id is an item: an entity type first_item_type + id with item properties. Throws
    // std::runtime_error (what, then why) if the entity types can't be read.
    bool IsItem(uint16_t id, const std::string& what) const;
    // A palette animation, its steps read from graphics/palettes/<name>.yaml: each a colour for each of
    // slots, the code's (0-63) and the line's own ones (64-254) each in its own list
    RoomPaletteAnimation ReadPaletteAnimation(const std::string& name, const std::vector<int>& slots) const;
    // Every room's flags.room_transitions, merged into RoomTransitionLookup (GetRoomTransitions).
    // Throws, naming the file and the entry, unless they give one table: each entry in both its
    // rooms' files alike (once if its room is its variant), each room's list in order, no two
    // entries with one order.
    // Every room's chests and no_chests_flag, laid out as the game's table (GetChestTable), read in
    // the same pass. Throws, naming the file, unless they give one table: chests a list of bytes ([]
    // for none), no_chests_flag a bool, and a room with no_chests_flag has no chests.
    RoomTransitions ReadRoomTransitionTable(ChestTable& chests) const;
    // A room's entities and the flag tables that hide or change them, from its YAML
    std::vector<RoomEntity> ReadRoomEntities(const YAML::Node& room, const std::string& where) const;
    RoomEntityFlags ReadRoomEntityFlags(const YAML::Node& room, const std::string& where) const;
    // A room's tile swaps (its tileswaps) and the flag tables that apply them as it loads (its
    // flags' tileswaps, locked_door_tileswaps and tree_warps), into out, whose map is grown to hold
    // every cell they write
    void ReadRoomTileSwaps(const YAML::Node& room, RoomGraphics& out, const std::string& where) const;
    // Throws if one of the room's entities' scripts holds a TriggerTileSwap for a swap the room
    // hasn't (once the scripts are read). Conservative: it looks at every record of each entity's
    // own script, reachable or not, and not at the records a script reaches past its end or by a
    // GoTo into another script (the runtime then waits there for ever and logs it, where the game
    // hangs)
    void CheckRoomTileSwapScripts(const RoomGraphics& room, const std::string& where) const;
    // rooms/tile_swaps.yaml (RoomData::GetTileSwapRulesYaml). Required alongside rooms.yaml.
    void ReadTileSwapRules();
    // Throws if a behaviour script's flag command names a flag past the game state's (once both
    // are read)
    void CheckBehaviourFlags() const;
    // The id of the sprite named name in sprites.yaml, throwing "<where>: <key> ..." if there's none
    uint8_t FindSprite(const YAML::Node& name, const std::string& key, const std::string& where) const;
    // entities/spawn_rules.yaml, then entities/entities.yaml and the palettes it names
    EntitySpawnRules ReadEntitySpawnRules() const;
    // entities/combat.yaml
    CombatRules ReadCombatRules() const;
    // entities/friday.yaml
    FridayRules ReadFridayRules() const;
    EntityTypes ReadEntityTypes(const EntitySpawnRules& rules) const;
    // entities/physics.yaml
    PhysicsRules ReadPhysicsRules() const;
    ActionRules ReadActionRules() const;
    // entities/input_playback.yaml
    InputPlaybackRules ReadInputPlaybackRules() const;
    // state/state.yaml, state/new_game.yaml and state/flag_names.yaml, into state_rules, new_game and
    // flag_names (after the rooms, whose names new_game.yaml uses)
    void ReadGameState();
    // Throws "<where>: ..." if the room's visit flag is past the game state's rooms visited, or its
    // Life Stock's, its Lantern's or its flag tables' flags past its flags (if the state could be read)
    void CheckRoomFlags(const RoomGraphics& room, const std::string& where) const;
    // entities/behaviours/, spawn_rules.yaml's behaviours and entities/enemy_ai.yaml
    BehaviourData ReadBehaviours() const;

    std::unique_ptr<AssetFiles> files;
    std::unique_ptr<TextEncoding> encoding;
    Strings strings;
    std::string description;
    std::string language;
    std::vector<std::string> room_names; // From rooms/rooms.yaml, in room index order
    // From graphics/sprites/sprites.yaml, in sprite id order: nullopt if they can't be read (sprites_error says why)
    std::optional<std::vector<std::string>> sprite_names;
    // A room's effects, from rooms/room_effects.yaml
    struct RoomEffects
    {
        // Without its steps, read with the room: its slots are all of them, the own ones too, as listed
        std::optional<RoomPaletteAnimation> palette_animation;
        std::optional<int> tile_animation_frame_count;          // In place of each animation's own
        bool nole_warp_pad = false;                             // warp_pad: nole_warp
    };
    std::map<uint16_t, RoomEffects> room_effects;
    std::optional<RoomMusic> room_music; // Read with the rooms
    RoomTransitions room_transitions;    // Likewise
    ChestTable chest_table;              // Likewise
    std::vector<std::array<uint16_t, 2>> kazalt_warp_palette; // Likewise
    RoomPaletteRules room_palette_rules;                      // Likewise
    // From rooms/tile_swaps.yaml, likewise: the tree warp entries' gate flag and swap
    // (CheckTreeWarpFlags), and DoTileSwap's queue clear (GetTileSwapsClearPendingBlockCopies)
    struct TileSwapRules
    {
        uint16_t tree_warp_gate_flag = 0;
        uint8_t tree_warp_trigger = 0;
        bool clears_pending_block_copies = true;
    };
    std::optional<TileSwapRules> tile_swap_rules;
    // The rooms' view masks, from rooms/view_masks.yaml (ViewMaskFiles), by room index: each room's
    // checked against its map and swaps as it's read (GetRoom)
    std::map<uint16_t, std::vector<RoomViewMask>> view_masks;
    std::optional<RoomAct::RoomActionList> room_actions; // nullopt if they can't be read
    std::string room_actions_error;                      // Why not
    std::optional<Landstalker::ItemUse::ItemUseData> item_use; // nullopt if it can't be read
    std::string item_use_error;                                // Why not
    std::optional<Landstalker::Cutscenes::CutsceneSet> cutscenes; // nullopt if they can't be read
    std::string cutscenes_error;                                  // Why not
    std::optional<Landstalker::Dialogue::DialogueData> dialogue;  // nullopt if it can't be read
    std::string dialogue_error;                                   // Why not
    std::string rooms_error;   // Why rooms.yaml couldn't be read
    std::string sprites_error; // Why sprites.yaml couldn't be read
    // From entities/: nullopt if they can't be read (entities_error says why)
    std::optional<EntityTypes> entity_types;
    std::optional<EntitySpawnRules> spawn_rules;
    std::optional<CombatRules> combat_rules;
    std::string entities_error;
    // From entities/friday.yaml: nullopt if it can't be read (friday_error says why)
    std::optional<FridayRules> friday_rules;
    std::string friday_error;
    std::optional<SineTable> sine_table; // nullopt if it can't be read
    std::string sine_error;              // Why not
    std::vector<ArchiveRules::LeftOutScreen> left_out;
    std::shared_ptr<const screens::ScreenData> screen_data;
    // From entities/physics.yaml: nullopt if it can't be read (physics_error says why)
    std::optional<PhysicsRules> physics_rules;
    std::string physics_error;
    // From entities/player_actions.yaml: nullopt if it can't be read (actions_error says why)
    std::optional<ActionRules> action_rules;
    std::string actions_error;
    // From state/debug_menu.yaml: nullopt if it can't be read (debug_menu_error says why)
    std::optional<DebugMenuData> debug_menu;
    std::string debug_menu_error;
    // From entities/input_playback.yaml: nullopt if it can't be read (input_playback_error says why)
    std::optional<InputPlaybackRules> input_playback_rules;
    std::string input_playback_error;
    // From entities/equipment.yaml: nullopt if it can't be read (equipment_error says why)
    std::optional<EquipmentRules> equipment_rules;
    std::string equipment_error;
    // From entities/behaviours/ and the rest: nullptr if they can't be read (behaviours_error says why)
    std::shared_ptr<const BehaviourData> behaviours;
    std::string behaviours_error;
    // From state/: nullopt if it can't be read (state_error says why)
    std::optional<GameStateRules> state_rules;
    std::optional<NewGameRules> new_game;
    FlagNames flag_names;
    std::string state_error;
    // From lua/: nullptr if it can't be read (scripts_error says why)
    std::shared_ptr<const script::ScriptLibrary> scripts;
    std::string scripts_error;
};

// Open a ROM or an assets archive, telling them apart by their contents. Throws, with a message for
// the user, if the file is neither, or can't be used.
std::shared_ptr<const AssetSource> OpenAssetSource(const std::filesystem::path& path);

// The room actions a game played from assets runs (RoomEntities::Data::room_actions), kept by
// assets, or nullptr if it has no rooms. The game's own per-room fixups can't be left out: an archive
// with rooms whose room actions can't be read (no rooms/room_actions.yaml, a raw: entry, anything the
// reader refuses) is refused, throwing std::runtime_error, a message for the user saying why.
std::shared_ptr<const RoomAct::RoomActionList> GameRoomActions(const std::shared_ptr<const AssetSource>& assets);
// The item use a game played from assets runs, kept by assets; throws std::runtime_error (no game can
// be played) if it can't be read
std::shared_ptr<const Landstalker::ItemUse::ItemUseData> GameItemUse(const std::shared_ptr<const AssetSource>& assets);
// The dialogue scripts a game played from assets runs (the talks', signs' and shops' scripts and
// the shops' records), kept by assets; throws std::runtime_error (no game can be played) if they
// can't be read
std::shared_ptr<const Landstalker::Dialogue::DialogueData> GameDialogue(const std::shared_ptr<const AssetSource>& assets);

#endif // _ASSET_SOURCE_H_
