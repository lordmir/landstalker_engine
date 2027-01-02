#ifndef _ROOM_GRAPHICS_H_
#define _ROOM_GRAPHICS_H_

#include "Facing.h"
#include "TileImages.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Everything needed to draw a room's map layers, the same whichever AssetSource it came from.
// Names are liblandstalker's (e.g. "Room240", "Map327", "Tileset05", "BT05_10", "RoomPal15").
struct RoomInfo
{
    uint16_t index = 0;
    std::string name;
    // What the room is, e.g. "Verla Mine/B1F/240 Revolving Spiked Ball Room": the Landstalker
    // Editor's room label (liblandstalker's default labels), or name if there is none
    std::string display_name;
    std::string map;
    std::string tileset;
    std::string primary_blockset;   // The tileset's base blockset (liblandstalker's "pri_blockset")
    std::string secondary_blockset; // Appended to it ("sec_blockset")
    std::string palette;
    // The lowest floor level in the room (liblandstalker's room_z_begin): the game doesn't apply
    // gravity to the player there (ProcessGravity, gravity.asm)
    int min_level = 0;
    // The highest (liblandstalker's room_z_end), 0-15: a ladder climbed above it leads to the room
    // above, and a fall from a pit arrives half a level under it (g_RoomMaxHeight, LoadRoomParams)
    int max_level = 15;
    // The sound command that starts the room's music: RoomMusic::tracks for the room's music index
    // (its bgm), as LoadRoomMusic (mapload.asm) plays it at the start of the story (it changes two
    // tracks as the story goes on, which the engine doesn't do yet)
    uint8_t music = 0;
    // Its warp pads take the Nole warp, out and in (HandleFloorWarpPad, floortypes.asm: rooms/
    // room_effects.yaml's warp_pad: nole_warp), whatever music plays
    bool nole_warp_pad = false;
    // The room this one stands in for as the story goes on (a variant of it), or index if it isn't
    // one: the last entry of the game's RoomTransitionLookup naming this room as the variant,
    // whatever its flag (GetOriginalRoomNum, roomwarps.asm:316-338: OriginalRoom of
    // AssetSource::GetRoomTransitions). Fixed by the table, unlike the original room the game state
    // keeps as rooms change (GameState::original_room, g_OriginalRoom).
    uint16_t original = 0;
    // Where a pit in this room drops the player (g_RoomFallDest), and where a ladder climbed above
    // max_level leads (g_RoomClimbDest), if anywhere. As the game uses them: it looks them up for
    // the original room (LoadFallClimbDests), so a variant's own are never used.
    std::optional<uint16_t> fall_destination;
    std::optional<uint16_t> climb_destination;
    // The bit of the rooms-visited flags (GameState::rooms_visited) the room sets as it loads
    // (SetRoomVisited, mapload.asm: RoomVisitedFlagLookup), if any: the room YAML's room_visit_flag.
    // Rooms that stand in for each other often share one.
    std::optional<uint16_t> visit_flag;
    // The flag (GameState::flags) that says the Life Stock sold here has been bought
    // (LifestockSoldFlags, lifestockflags.asm), if the room has an entry: the room YAML's
    // lifestock_flag. The game looks it up by the room loaded (g_CurrentRoom), variant or not.
    std::optional<uint16_t> lifestock_flag;
    // The flag (GameState::flags) the Lantern sets here, which lights the room from its next load
    // (LightableRooms, itemuse1.asm: GameRules::CheckIfRoomIsLit), if it is one of the dark ones: the
    // room YAML's lantern_flag. By the room loaded, as above.
    std::optional<uint16_t> lantern_flag;
    // The room is one of the game's BigTreeLocations: the room YAML's has_warp_tree. While the
    // tree-warp music plays, DoCustomRoomActions' tree-warp branch (customroomactions1.asm:344-355)
    // leaves the hostiles of a room loaded (g_CurrentRoom) in the list as they are, and hides those
    // of any other once the tree warps are open (not run yet).
    bool has_warp_tree = false;
    // The room is one of the shops CheckShopEnter and CheckShopExit look the room loaded
    // (g_CurrentRoom) up in: the room YAML's is_shop (the room's own, variant or not)
    bool is_shop = false;
};

// What the rooms play (sound/room_music.yaml, liblandstalker's RoomData::GetRoomMusicYaml), which the
// game keeps in its code: LoadRoomMusic's table (RoomMusicLUT, mapload.asm) and HandleFloorWarpPad's
// test of the music playing (floortypes.asm)
struct RoomMusic
{
    // The sound command each room music index (a room's bgm) plays: a music track, or one of the
    // sound driver's commands (fade out, stop, mute)
    std::vector<uint8_t> tracks;
    // While this track plays, warp pads take the tree warp, out and in (cmpi.b #SND_MusicTreeWarp,(g_BGM))
    uint8_t tree_warp_track = 0;
    // The story's part in LoadRoomMusic: while this flag is set, a room's load starts no music and
    // leaves the track playing as it was (TestFlag FLAG_INTRO_IN_PROGRESS; bne _musicDone)
    uint16_t silent_while_flag = 0;
    // Then, in order, each applied to the track the one before left: the track, if it is this one
    // and the flag is set, becomes plays (cmpi.b #track,d0; bne; TestFlag flag; beq; move.b #plays,d0).
    // The game has these two (village and overworld), fixed in its code. SelectRoomMusic
    // (RoomMusic.h) applies them.
    struct Swap
    {
        uint8_t track = 0;
        uint16_t flag = 0;
        uint8_t plays = 0;
        bool operator==(const Swap&) const = default;
    };
    std::array<Swap, 2> swaps{};
};

// A block is 2x2 tiles, as 16-bit tile words in the order top-left, top-right, bottom-left,
// bottom-right. A tile word holds the tile index and flags, as on the Mega Drive (rooms never set
// the palette bits: room tiles always use palette line 0).
struct RoomBlock
{
    static constexpr uint16_t INDEX_MASK = 0x07FF;
    static constexpr uint16_t HFLIP = 0x0800;
    static constexpr uint16_t VFLIP = 0x1000;
    static constexpr uint16_t PRIORITY = 0x8000;

    std::array<uint16_t, 4> tiles{};
};

// A room map's two block layers. Cell (x, y) of a layer, 0 <= x < width, 0 <= y < height, is
// block index layer[x + y * width] into RoomGraphics::blocks. Block 0 is blank in every blockset.
// left and top place the map in the game's map space (cell (x, y) is at (x + left, y + top)),
// which the isometric projection uses (liblandstalker's Tilemap3D::IsoToPixel).
struct RoomMap
{
    int left = 0;
    int top = 0;
    int width = 0;
    int height = 0;
    std::vector<uint16_t> foreground;
    std::vector<uint16_t> background;

    // The heightmap: what stands where, one 16-bit word per cell, row-major. Bits 12-15 are the
    // cell's properties (0x4000: nothing can stand there), bits 8-11 its floor height in levels
    // (a level is 16 pixels up on screen) and bits 0-7 its type (doors, ladders...). Heightmap cell
    // (x, y) is cell (x + HEIGHTMAP_OFFSET, y + HEIGHTMAP_OFFSET) of the game's map space, the
    // same space as left and top; outside the heightmap is 0x4000 (height 0, impassable).
    static constexpr int HEIGHTMAP_OFFSET = 12;
    static constexpr uint16_t OUTSIDE_HEIGHTMAP = 0x4000;
    int heightmap_width = 0;
    int heightmap_height = 0;
    std::vector<uint16_t> heightmap;

    // The heightmap word at cell (x, y) of map space
    uint16_t GetHeightmapCell(int x, int y) const
    {
        const int hx = x - HEIGHTMAP_OFFSET;
        const int hy = y - HEIGHTMAP_OFFSET;
        if (hx < 0 || hy < 0 || hx >= heightmap_width || hy >= heightmap_height)
        {
            return OUTSIDE_HEIGHTMAP;
        }
        return heightmap[static_cast<std::size_t>(hy) * heightmap_width + hx];
    }
    static int GetCellHeight(uint16_t cell) { return (cell >> 8) & 0x0F; }
};

// Where an entity is in a room, in the game's units (the player's X, Y, SubX, SubY and Z)
struct EntityPosition
{
    int x = 0;      // Cell, in the room's map space (the space RoomMap's left, top and heightmap use)
    int y = 0;
    int sub_x = 8;  // Position within the cell, 0-15; 8 is its centre
    int sub_y = 8;
    int z = 0;      // Height: 16 per heightmap level, and 16 pixels up on screen
    Facing facing = Facing::SOUTH_WEST;
    bool operator==(const EntityPosition&) const = default;
};

// One of a room's entities (characters, enemies, items, chests, doors...), as the room's YAML
// places it: an entry of the game's room sprite table (RoomSpriteTable), decoded as
// InitialiseSprites (loadroomsprites.asm) decodes it, before the spawn rules (EntitySpawnRules)
// give it its sprite and pose. Each value is as the YAML gives it, within the ranges it can hold.
struct RoomEntity
{
    // An entity_id of entities/entities.yaml (whether the archive has it isn't checked here). From
    // the spawn rules' first_item_type up, the entity is an item.
    uint16_t type = 0;
    // Where it is before any wide-sprite centring (EntitySpawnRules::wide_min_size): the YAML's x
    // and y are in cells, in half-cell steps (cell * 16 + sub = YAML * 16, so sub_x and sub_y are 0
    // or 8), and its z in levels, in half-level steps (z = YAML z * 16). facing is its orientation.
    EntityPosition position;
    int palette = 0;         // Its palette line, 0-3 (byte 1 bits 6-7, TileSource bits 13-14)
    int speed = 0;           // Its speed index, 0-7: into the spawn rules' speeds
    uint16_t behaviour = 0;  // Its behaviour, 0-1023 (BehaviourLUTIndex)
    int dialogue = 0;        // Which of its original room's characters it talks as, 0-63 (the
                             // story's variant of a room talks as the room it stands in for:
                             // GetDialogueForRoom looks g_OriginalRoom up, scriptfuncs_speaker.asm:154-160)
    // Each says what it is about the bit it holds (liblandstalker's RoomToYaml.h)
    bool hostile = false;      // IF_HOSTILE
    bool no_rotate = false;    // IF_NO_ROTATE (the game also keeps an entity that can be picked up
                               // and has speed index 0 to one orientation)
    bool no_pickup = false;    // IF_LIFTABLE clear
    bool has_dialogue = false; // IF_TALKABLE
    bool no_friction = false;  // IF_FRICTIONLESS: not carried along by a platform
    bool invisible = false;    // SF_HIDDEN: not drawn
    bool not_solid = false;    // StateFlags bit 4
    bool no_gravity = false;   // FallRate bit 7
    bool reserved = false;     // Byte 3 bit 5
    bool tile_copy = false;    // It shares copy_source's sprite tiles
    int copy_source = 0;       // 0-15
    // A chest's chest_contents, if the YAML gives it: liblandstalker writes it for entities of type
    // 18 from the room's own chests list, a copy of that list's entry (which is what the game reads
    // and an editor changes: its import refuses a chest_contents that isn't the list's)
    std::optional<uint8_t> chest_contents;
    // A chest as the game sets it up as the room loads (LookupChestContents, chestlookup.asm): its
    // index into the chests table and its opened flags (ChestIndex, g_ChestOpenFlags), found by the
    // room this one stands in for (GetOriginalRoomNum) and the chests before it in the room; and
    // the contents at that index (GoldOrChestContents). AssetSource::GetRoom's, from the chests
    // table the rooms' lists make (GetChestTable), for each entity drawn with the chest's sprite;
    // nullopt for the rest (and chest_found for an index past the table's end).
    std::optional<uint8_t> chest_index;
    std::optional<uint8_t> chest_found;
};

// The room's entries in the game's tables that hide or change its entities as the story goes on
// (roomspriteflags.asm, run as the room loads). A flag is a bit of the game's flags (g_Flags): byte
// * 8 + bit. An entity is a position in RoomGraphics::entities, counting from 0; one that names no
// entity there does nothing.
struct RoomEntityFlags
{
    // SpriteVisibilityFlags (CheckSpriteVisibleFlags): the entity is hidden when the flag is set,
    // or, if not hide_on_flag_set, when it is clear
    struct Visibility
    {
        uint16_t flag = 0; // 0-1023
        int entity = 0;    // 0-31
        bool hide_on_flag_set = true;
    };
    // OneTimeEventFlags (CheckOneTimeEventFlags): the entity is hidden when both conditions hold,
    // each holding when its flag is set, or, if not *_flag_set, clear
    struct OneTimeEvent
    {
        uint16_t on_flag = 0; // 0-1023
        bool on_flag_set = true;
        uint16_t off_flag = 0; // 0-1023
        bool off_flag_set = true;
        int entity = 0; // 0-31
    };
    // A flag and an entity: RoomClearFlags (multiple_entity_hides: with the flag set, the game
    // removes the entity and every later one), LockedDoorSpriteFlags (locked_doors: with it set,
    // the door has been unlocked, and it and every later entity are removed: both share
    // _checkAndHide, roomspriteflags.asm, which with FIX_SPRITE_HIDE moves each later slot offscreen
    // and without it only the named one, whose cleared slot ends the list) and PermanentSwitchFlags
    // (permanent_switches: with it set, the switch shows pressed). The game
    // looks only at the room's first entry of each of the first two (FindNextRoomFlagMatch).
    struct FlagEntity
    {
        uint16_t flag = 0; // 0-2047
        int entity = 0;    // 0-31
    };
    std::vector<Visibility> visibility;          // flags.entity_visibility
    std::vector<OneTimeEvent> one_time_events;   // flags.one_time_events
    std::vector<FlagEntity> multiple_entity_hides; // flags.multiple_entity_hides (min_entity)
    std::vector<FlagEntity> locked_doors;        // flags.locked_doors (door_entity)
    std::vector<FlagEntity> permanent_switches;  // flags.permanent_switches (switch_entity)
    // flags.sacred_trees, each a tree's flag (0-2047): with it set, the room's nth sacred tree
    // (counting its entities drawn with the tree's sprite) has been cut down (CheckSacredTreeFlags)
    std::vector<uint16_t> sacred_trees;
};

// A doorway (or stairway, or warp pad) to another room: one entry of the game's table of exits
// (RoomExits), seen from this room. Each entry joins two rooms, the "first" and the "second", with
// a doorway of the same size in each. The player arrives on it from that room, so it is a sensible
// place to stand when a room is entered (cf. LoadWarps, roomwarps.asm).
struct RoomWarp
{
    enum class Type : uint8_t
    {
        NORMAL,
        STAIRS_SOUTH_EAST, // liblandstalker's STAIR_SE: the arrival cell moves one cell along y
        STAIRS_SOUTH_WEST, // STAIR_SW: along x
        UNKNOWN,           // No move (no release has one)
    };

    int x = 0;          // The doorway's first cell, in this room's map space
    int y = 0;
    int width = 1;      // Cells, along x and y (both over 1 is taken as one cell, as the game does)
    int height = 1;
    uint16_t target = 0; // The room it leads to
    int target_x = 0;   // That room's doorway's first cell, in its map space (before any stairs move)
    int target_y = 0;
    // For stairs, whether this room is the entry's first room. Stairs move the arrival cell back a
    // cell (-1) going from the first room to the second, and on a cell (+1) going the other way,
    // so the player arrives past the other room's stairs cell rather than on it. (Other warps don't
    // use it. It's the room YAML's direction key.)
    bool first = true;
    Type type = Type::NORMAL;
};

// A door's graphic, which opens when the player walks into the doorway (DoorTable, doors.asm)
struct RoomDoor
{
    int x = 0;      // Its corner cell: the doorway's first cell, in this room's map space
    int y = 0;
    uint8_t size = 0; // 0-3: liblandstalker's Door::Size (how many blocks the graphic covers)
};

// A run of the room's tileset that the game animates (water, lava, machinery...): every delay
// frames, the next of its frames is copied over tiles first_tile to first_tile + tile_count - 1,
// going back to the first after the last (LoadAnimTiles, UpdateAnimTiles: animtilesets.asm). The
// tileset itself holds frame 0, which shows until the first change.
struct RoomTileAnimation
{
    std::string name;    // liblandstalker's name, e.g. "Tileset01Anim01"
    int first_tile = 0;  // Index into RoomGraphics::tileset
    int tile_count = 0;  // Tiles in a frame
    int delay = 1;       // Frames each of its frames shows for (the game's "speed")
    int frame_count = 1;
    // frame_count * tile_count 8x8 tiles, in the colours a tileset's are: frame f's tile t is
    // f * tile_count + t
    TileImages frames;
};

// Colours the game steps through in a room (CheckAndDoLavaPaletteFx, lavapalette.asm: the lava of
// the Lake Shrine). Kept to the game's frame counter, not to when the room was entered: on each
// game frame whose count is a multiple of delay, step (count / delay) % steps.size() is written.
// Until then, and again from a fade, the room's own colours show.
struct RoomPaletteAnimation
{
    std::string name;                         // Its colours' palette, e.g. "LavaPaletteRotation"
    std::vector<int> slots;                   // The code's colours written: palette line * 16 + colour (0-63)
    int delay = 1;                            // Frames between steps
    std::vector<std::vector<uint16_t>> steps; // steps[n][i]: the Genesis colour (0BGR) step n writes to slots[i]
    // The room's line's own colours written (64-254: engine only), and likewise each step's for them, as
    // authored (0xRRGGBBAA). An animation has either kind of colours or both, each in every step.
    std::vector<int> own_slots;
    std::vector<std::vector<uint32_t>> own_steps;
    std::size_t StepCount() const { return std::max(steps.size(), own_steps.size()); }
};

// A copy of a rectangle of the room's map layers and one of its heightmap onto other cells of them:
// an entry of the game's TileSwaps table (mapflagchanges.asm), which the room's flags apply as it
// loads (RoomTileSwapFlags) and its behaviour scripts at any time (TriggerTileSwap). It is a copy,
// not an exchange: the source stays as it was. Coordinates are cells of the room's map space (the
// space RoomMap's left, top and heightmap use: the game's 74x74 map buffers), sizes in cells (1 up).
// See TileSwaps.h for how each mode copies.
struct RoomTileSwap
{
    struct Copy
    {
        int src_x = 0;
        int src_y = 0;
        int dst_x = 0;
        int dst_y = 0;
        int width = 1;
        int height = 1;
        bool operator==(const Copy&) const = default;
    };
    // How the map's blocks are copied (DoMapTileSwap's modes, byte $F): a rectangle (FLOOR); the
    // foreground one cell on and each row one cell along as well as down, along a wall facing
    // north-east (WALL_NE); or by columns, the background one row down, each column one cell along
    // and one down, along a wall facing north-west (WALL_NW)
    enum class Mode : uint8_t
    {
        FLOOR,
        WALL_NE,
        WALL_NW,
    };
    uint8_t trigger = 0; // 0-31: the room's name for it (byte $E >> 3)
    Copy map;
    Copy heightmap;
    Mode mode = Mode::FLOOR;
    bool operator==(const RoomTileSwap&) const = default;
};

// The room's entries in the game's tables of the tile swaps its flags apply as it loads
// (CheckRoomGfxFlags, mapflagchanges.asm), in the order the game applies them
struct RoomTileSwapFlags
{
    // RoomGfxSwapFlags, then LockedDoorGfxSwapFlags: the swap applies if the flag is set, or always
    struct Entry
    {
        std::optional<uint16_t> flag; // None: always
        uint8_t trigger = 0;          // A RoomTileSwap::trigger of the room
        bool operator==(const Entry&) const = default;
    };
    std::vector<Entry> normal;
    std::vector<Entry> locked_doors;
    // TreeWarpGfxSwapFlags (CheckTreeWarpFlags): with gate_flag set, and both flag and flag + 1, the
    // tree warp's swap (trigger) applies. gate_flag and trigger are the game's code's
    // (rooms/tile_swaps.yaml), the same for every room.
    struct TreeWarp
    {
        uint16_t flag = 0; // Even
        uint16_t gate_flag = 0;
        uint8_t trigger = 0;
        bool operator==(const TreeWarp&) const = default;
    };
    std::optional<TreeWarp> tree_warp;
};

// A rectangle of the room's map cells whose blocks the view doesn't draw (rooms/view_masks.yaml,
// liblandstalker's ViewMasks): where the room keeps its tile swaps' sources, which the game's camera
// never shows and a view bigger than its screen would. In cells of the room's map space (as
// RoomTileSwap's), over the foreground layer, the background layer or both. Drawing only (RoomView).
struct RoomViewMask
{
    int x = 0;
    int y = 0;
    int width = 1;
    int height = 1;
    bool foreground = true;
    bool background = true;
    bool operator==(const RoomViewMask&) const = default;
};

struct RoomGraphics
{
    RoomInfo info;
    TileImages tileset;                // 8x8 tiles, 4bpp (936 in every release), or with own colours
    // The own colours of the tileset and its animations, as their PNGs give them (they agree where more
    // than one gives a colour)
    OwnColours own;
    // The tileset's animations, at most two (the game's two slots), in the game's order
    std::vector<RoomTileAnimation> animations;
    std::vector<RoomPaletteAnimation> palette_animations; // Applied in order: a later one wins a shared slot
    std::vector<RoomBlock> blocks;     // The primary blockset's blocks, then the secondary's
    // Palette line 0: its words Genesis colours (0BGR): 0 is transparent (0x000), 1 is 0x0CCC, 2-14 the
    // room's 13 colours, 15 is 0x000 (rooms/room_palettes.yaml's fixed_colours: 0, 1 and 15); and the own
    // colours the room's palette file gives, which show instead of the images' of the same numbers
    PaletteLine palette;
    // The same once the room is lit (SetRoomPal's LabrynthLitPal), for a room with a lantern_flag: the
    // words the lit palette's, its own colours over the room's
    std::optional<PaletteLine> lit_palette;
    RoomMap map;
    std::vector<RoomWarp> warps; // In the game's order
    std::vector<RoomDoor> doors; // In the game's order
    // In the room's order, which is the game's slot order (Sprite1 up). The game has 15 slots; the
    // engine takes any number.
    std::vector<RoomEntity> entities;
    RoomEntityFlags entity_flags;
    // The room's tile swaps, and those its flags apply as it loads. A trigger names the first swap
    // with it, as LoadTileSwap finds it (FindTileSwap): a later one with the same trigger is never
    // applied (no release has one). map has been grown to hold every cell a swap writes (see
    // GrowMapForTileSwaps, TileSwaps.h).
    std::vector<RoomTileSwap> tile_swaps;
    RoomTileSwapFlags tile_swap_flags;
    // The blocks the view doesn't draw (RoomViewMask), each inside map and over no cell a swap writes
    std::vector<RoomViewMask> view_masks;
};

#endif // _ROOM_GRAPHICS_H_
