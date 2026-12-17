#ifndef _ASSET_SOURCE_H_
#define _ASSET_SOURCE_H_

#include "EntityTypes.h"
#include "GameText.h"
#include "PhysicsRules.h"
#include "RoomGraphics.h"
#include "SpriteGraphics.h"
#include "TextEncoding.h"
#include "TileImages.h"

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
    // True for the English-language (US/UK) releases, whose string ids the demo script uses
    bool IsEnglish() const { return english; }
    const std::string& GetLanguage() const { return language; }
    SoundBank GetSoundBank() const;

    // A tileset or font, one image per tile
    TileImages GetTileImages(const std::string& name) const;
    // Genesis-format (0BGR) colours
    std::vector<uint16_t> GetPalette(const std::string& name) const;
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

    // Item ids in Use menu order, skipping empty slots.
    std::vector<uint8_t> GetInventoryItems() const;
    // Sword, armour, boots, ring. Bit 7 marks the always available default.
    std::array<uint8_t, 20> GetEquipInventoryLayout() const;

    // Rooms, by index (0 to GetRoomCount() - 1). A source whose rooms can't be read (e.g. a
    // damaged ROM, or an archive without rooms/rooms.yaml) has none: the rest of it still works,
    // and GetRoomsError() says what went wrong.
    std::size_t GetRoomCount() const { return room_names.size(); }
    const std::string& GetRoomsError() const { return rooms_error; }
    // Throws std::out_of_range for a bad index, or std::runtime_error, naming the file, if the
    // room's data can't be read (its entities included)
    RoomGraphics GetRoom(uint16_t index) const;

    // Sprite id's graphics (0 is Nigel), with its size and animation flags. Throws
    // std::out_of_range for an id the source doesn't have, or std::runtime_error, naming the file,
    // if they can't be read.
    SpriteSheet GetSprite(uint8_t id) const;

    // The entity types (entities/entities.yaml), with their palettes, and how the game spawns a
    // room's entities (entities/spawn_rules.yaml), read when the source is opened. A source whose
    // entities can't be read (one whose sprites can't be, or with one of those files, or a palette
    // they name, missing or malformed) has none: the rest of it still works, GetEntitiesError() says
    // what went wrong, and these throw std::runtime_error saying it.
    const EntityTypes& GetEntityTypes() const;
    const EntitySpawnRules& GetEntitySpawnRules() const;
    const std::string& GetEntitiesError() const { return entities_error; }
    // How the game's collision and gravity code works (entities/physics.yaml), read when the source
    // is opened. A source whose rules can't be read (a damaged ROM, one whose sprites can't be read,
    // or with that file missing or malformed) has none: the rest of it still works, the entities
    // included, GetPhysicsError() says what went wrong, and GetPhysicsRules throws
    // std::runtime_error saying it.
    const PhysicsRules& GetPhysicsRules() const;
    const std::string& GetPhysicsError() const { return physics_error; }
    // UpdateEquipPal takes item ids (zero for the slot's default).
    std::array<uint16_t, 16> GetPlayerPalette(uint8_t sword = 0, uint8_t armour = 0) const;
    // Palette line 3's colours that its sprites don't load, as InitPalettes sets them: StatusBarPal
    // (the status bar's colours) in its slots, 10-14; the rest 0. Throws std::runtime_error, naming
    // the file, if they can't be read.
    std::array<uint16_t, 16> GetStatusBarPalette() const;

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
    void ReadPaletteSlots(const std::string& name, int first_slot, int last_slot, const char* kind,
        std::array<uint16_t, 16>& palette) const;
    std::array<uint16_t, 16> ReadRoomPalette(const std::string& name) const;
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
    // graphics/palettes/<name>.yaml: a palette animation's steps, each a colour for each of slots
    std::vector<std::vector<uint16_t>> ReadPaletteAnimationSteps(const std::string& name, std::size_t slots) const;
    // The room a variant room stands in for, or the room's own index if it isn't one
    uint16_t ReadOriginalRoom(const YAML::Node& room, uint16_t index, const std::string& where) const;
    // A room's entities and the flag tables that hide or change them, from its YAML
    std::vector<RoomEntity> ReadRoomEntities(const YAML::Node& room, const std::string& where) const;
    RoomEntityFlags ReadRoomEntityFlags(const YAML::Node& room, const std::string& where) const;
    // The id of the sprite named name in sprites.yaml, throwing "<where>: <key> ..." if there's none
    uint8_t FindSprite(const YAML::Node& name, const std::string& key, const std::string& where) const;
    // entities/spawn_rules.yaml, then entities/entities.yaml and the palettes it names
    EntitySpawnRules ReadEntitySpawnRules() const;
    EntityTypes ReadEntityTypes(const EntitySpawnRules& rules) const;
    // entities/physics.yaml
    PhysicsRules ReadPhysicsRules() const;

    std::unique_ptr<AssetFiles> files;
    std::unique_ptr<TextEncoding> encoding;
    Strings strings;
    std::string description;
    std::string language;
    bool english = false;
    std::vector<std::string> room_names; // From rooms/rooms.yaml, in room index order
    // From graphics/sprites/sprites.yaml, in sprite id order: nullopt if they can't be read (sprites_error says why)
    std::optional<std::vector<std::string>> sprite_names;
    // A room's effects, from rooms/room_effects.yaml
    struct RoomEffects
    {
        std::optional<RoomPaletteAnimation> palette_animation; // Without its steps, read with the room
        std::optional<int> tile_animation_frame_count;          // In place of each animation's own
    };
    std::map<uint16_t, RoomEffects> room_effects;
    std::string rooms_error;   // Why rooms.yaml couldn't be read
    std::string sprites_error; // Why sprites.yaml couldn't be read
    // From entities/: nullopt if they can't be read (entities_error says why)
    std::optional<EntityTypes> entity_types;
    std::optional<EntitySpawnRules> spawn_rules;
    std::string entities_error;
    // From entities/physics.yaml: nullopt if it can't be read (physics_error says why)
    std::optional<PhysicsRules> physics_rules;
    std::string physics_error;
};

// Open a ROM or an assets archive, telling them apart by their contents. Throws, with a message for
// the user, if the file is neither, or can't be used.
std::shared_ptr<const AssetSource> OpenAssetSource(const std::filesystem::path& path);

#endif // _ASSET_SOURCE_H_
