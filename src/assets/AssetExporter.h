#ifndef _ASSET_EXPORTER_H_
#define _ASSET_EXPORTER_H_

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <landstalker/main/RomOffsets.h>

namespace Landstalker
{
class GameData;
class Room;
class RoomData;
class SpriteData;
class TilesetEntry;
}

// Converts a Landstalker ROM, or a build of the disassembly, into the files of an assets archive,
// as described in docs/assets_format.md: all of them at once (Export, for extract_assets), or one
// at a time as they are asked for (Produce, for the engine, which reads a ROM through them).
class AssetExporter
{
public:
    // Called once for each file of the archive, with its path in the archive and its contents
    using FileSink = std::function<void(const std::string& path, const std::vector<uint8_t>& data)>;

    struct Options
    {
        // Load what can be loaded of a damaged ROM (e.g. a hack whose room table points outside
        // it): the files made from a part that couldn't be loaded throw when produced, instead of
        // the constructor throwing. The text and its fonts must still load.
        bool tolerate_damage = false;
    };

    // Loads a ROM image or, given a .asm file, the disassembly it is the main file of. Throws
    // RomValidationError for a file that isn't a Landstalker release it knows, or
    // std::runtime_error if it can't be loaded.
    explicit AssetExporter(const std::filesystem::path& input);
    AssetExporter(const std::filesystem::path& input, Options options);
    ~AssetExporter();

    // e.g. "USA Release ROM (Build Date: 93/07/13 20:03)", or "USA disassembly (landstalker_us.asm)"
    const std::string& GetDescription() const { return description; }

    // Writes every file of the archive to `sink`. Throws std::runtime_error on data that the
    // archive format can't represent.
    void Export(const FileSink& sink) const;

    // Writes the file at `path` (a path in the archive) to `sink`, along with any others made with
    // it (e.g. all of a room map's CSV files, or the whole of strings/): the same contents Export
    // writes. False, writing nothing, if no producer covers the path; true if one ran, which may not
    // have written `path` itself (e.g. strings/nope.txt), so a caller looks for it among the files
    // written. Throws std::runtime_error as Export does if the part `path` falls in can't be made
    // (e.g. any rooms/ path when the room data couldn't be read).
    bool Produce(const std::string& path, const FileSink& sink) const;

    // Version of the archive format written (manifest.yaml's `version`)
    static constexpr int FORMAT_VERSION = 1;

private:
    void ExportManifest(const FileSink& sink) const;
    // allow_empty: write an empty string as a blank line, which the engine reads but the Landstalker
    // Editor doesn't (only for files the engine reads straight from a ROM)
    void ExportStrings(const FileSink& sink, bool allow_empty = false) const;
    void ExportGraphics(const FileSink& sink) const;
    void ExportPlayerPalettes(const FileSink& sink) const;
    void ExportSound(const FileSink& sink) const;

    // Room graphics, room by room
    void ExportTileset(const FileSink& sink, Landstalker::TilesetEntry& tileset) const;
    void ExportBlockset(const FileSink& sink, const std::string& name) const;
    void ExportRoomPalette(const FileSink& sink, std::size_t index) const;
    void ExportMap(const FileSink& sink, const std::string& name) const;
    void ExportRoom(const FileSink& sink, const Landstalker::Room& room) const;
    void ExportRoomList(const FileSink& sink) const;
    // Throws unless liblandstalker could read the room transitions (RoomData::
    // GetRoomTransitionsError) and room's (or every room's) transition flags are the state's
    void CheckRoomTransitions(std::optional<uint16_t> room) const;
    // rooms/room_effects.yaml: what the game does in particular rooms, which it keeps as its code's
    // operands (liblandstalker's RoomData::GetRoomEffectsYaml)
    void ExportRoomEffects(const FileSink& sink) const;
    // rooms/room_actions.yaml (ScriptData::GetRoomActionsYaml)
    void ExportRoomActions(const FileSink& sink) const;
    // items/use/ItemNNN.yaml and items/item_use.yaml (ScriptData::GetItemUseYaml)
    void ExportItemUse(const FileSink& sink) const;
    // cutscenes/CutsceneNNN.yaml and cutscenes/helpers.yaml (ScriptData::GetCutsceneData)
    void ExportCutscenes(const FileSink& sink) const;
    // dialogue/*.yaml and (FR, DE) strings/item_articles.yaml (ScriptData::GetDialogueYaml)
    void ExportDialogue(const FileSink& sink) const;
    // rooms/view_masks.yaml: the blocks a view bigger than the game's screen leaves out, not the
    // game's data: liblandstalker's list for the game's rooms (ViewMasks::ForGame)
    void ExportViewMasks(const FileSink& sink) const;
    // rooms/tile_swaps.yaml: what the code that applies the rooms' tile swaps keeps as its operands,
    // the tree warp's gate flag and swap (RoomData::GetTileSwapRulesYaml)
    void ExportTileSwapRules(const FileSink& sink) const;
    // The lava's colour steps (LavaPaletteRotation), which the room effects' palette animation names
    void ExportPaletteAnimation(const FileSink& sink) const;
    // The Nole warp's colour steps (KazaltWarpPalette), which the effect writes to the room's colours
    // 13 and 14
    void ExportKazaltWarpPalette(const FileSink& sink) const;

    // Sprites, one by one
    void ExportSprite(const FileSink& sink, uint8_t id) const;
    void ExportSpriteList(const FileSink& sink) const;
    // How many sprites there are, ids 0 up. Throws if there are none, or there are gaps.
    std::size_t GetSpriteCount() const;
    // The entities' low and high palettes (SpritePaletteLo/Hi), all of them
    void ExportSpritePalettes(const FileSink& sink) const;

    // Entities: entities/entities.yaml, every entity type (SpriteData::GetEntitiesMetadataYaml),
    // and entities/spawn_rules.yaml, how the game spawns a room's entities, which it keeps as its
    // code's operands (SpriteData::GetEntitySpawnRulesYaml)
    void ExportEntities(const FileSink& sink) const;
    void ExportEntitySpawnRules(const FileSink& sink) const;
    // entities/physics.yaml: how the game's collision and gravity code works, which it keeps as its
    // code's operands, a table in its code and build-time code variants (SpriteData::GetPhysicsRulesYaml)
    void ExportPhysicsRules(const FileSink& sink) const;
    // entities/input_playback.yaml: the input playback table's sequences, and what the game's code
    // plays from it and tests of it (SpriteData::GetInputPlaybackYaml)
    void ExportInputPlayback(const FileSink& sink) const;
    // sound/room_music.yaml: the sound command LoadRoomMusic plays for each room music index, and
    // the track during which warp pads play the tree warp, which the game keeps as a table in its
    // code and an operand (RoomData::GetRoomMusicYaml)
    void ExportRoomMusic(const FileSink& sink) const;
    // state/state.yaml and state/new_game.yaml: the saved state's sizes and the values its code
    // keeps, and how a new game starts, which the game keeps as its code's operands
    // (RoomData::GetGameStateRulesYaml and GetNewGameRulesYaml)
    void ExportGameState(const FileSink& sink) const;
    // state/flag_names.yaml: the game's flags' names, from the "flags" labels
    void ExportFlagNames(const FileSink& sink) const;
    // entities/equipment.yaml: the armour defences by armour item, and the items that select the
    // player's sword and armour colours, which the game keeps as an operand and tables in its code
    // (SpriteData::GetEquipmentRulesYaml)
    void ExportEquipmentRules(const FileSink& sink) const;
    // entities/behaviours/: behaviours.yaml, listing the scripts in id order, and each script's
    // BehaviourNNN.yaml (BehaviourYamlConverter::AllToYaml), all of them at once. Throws if there
    // aren't the game's 1024, or one holds a command only the game's code sets (IsArchiveBehaviourCommand),
    // or they don't pack as the game's tables do.
    void ExportBehaviours(const FileSink& sink) const;
    // entities/behaviours/conditions/: conditions.yaml and Condition<NNN>.yaml, the conditions
    // WaitForCondition waits on (ScriptData::GetConditionsYaml), written with the behaviours
    void ExportConditions(const FileSink& sink) const;
    // entities/enemy_ai.yaml: the entity types with enemy AI, which the game keeps as a table in its
    // code (SpriteData::GetEnemyAiTypesYaml)
    void ExportEnemyAiTypes(const FileSink& sink) const;
    // entities/enemy_ai/<Module>.yaml and .lua (API 10): the ported enemy AI's values, read from the
    // code by liblandstalker's templates, and its canonical Lua bodies
    void ExportEnemyAiBodies(const FileSink& sink) const;
    // entities/combat.yaml: the combat values the game keeps in its code (SpriteData::GetCombatRulesYaml)
    void ExportCombatRules(const FileSink& sink) const;
    // entities/friday.yaml: Friday's overlay animation (SpriteData::GetFridayRulesYaml)
    void ExportFridayRules(const FileSink& sink) const;
    // entities/player_actions.yaml: what the player's action button routines keep in their code
    // (SpriteData::GetPlayerActionRulesYaml)
    void ExportPlayerActionRules(const FileSink& sink) const;
    // state/debug_menu.yaml: the debug menu's strings, lists and buttons (SpriteData::GetDebugMenuYaml)
    void ExportDebugMenu(const FileSink& sink) const;
    // graphics/effects/sword/ and graphics/effects/status/: the charged swords' and coin fall's
    // tiles (GraphicsData::GetSwordEffects) and the ailments' icon frames (GetStatusEffects), each
    // a bitmap and its layout
    void ExportEffectGraphics(const FileSink& sink) const;
    // entities/behaviour_rules.yaml: what the behaviour commands' handlers keep as their code's
    // operands, the switch's sound (SpriteData::GetBehaviourCodeRulesYaml)
    void ExportBehaviourCodeRules(const FileSink& sink) const;

    // The loaded parts the files are made from: throw, saying what went wrong, if one couldn't be loaded
    std::shared_ptr<Landstalker::RoomData> GetRoomData() const;
    std::shared_ptr<Landstalker::SpriteData> GetSpriteData() const;

    std::shared_ptr<Landstalker::GameData> game_data;
    bool tolerate_damage = false;
    std::map<std::string, std::string> load_errors; // Part that couldn't be loaded -> why (tolerate_damage)
    bool from_rom = false;
    std::optional<std::string> build_date; // ROMs only
    Landstalker::RomOffsets::Region region = Landstalker::RomOffsets::Region::US;
    bool has_region_check = true; // Whether the game has the region-lockout screen (and its system strings)
    std::string description;
};

#endif // _ASSET_EXPORTER_H_
