#ifndef _ROOM_GRAPHICS_H_
#define _ROOM_GRAPHICS_H_

#include "TileImages.h"

#include <array>
#include <cstdint>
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
    uint8_t bgm = 0xFF; // RoomMusicLUT index, or no music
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

// A doorway (or stairway) to another room. The player arrives on it from that room, so it is a
// sensible place to stand when a room is entered (cf. LoadWarps, roomwarps.asm).
struct RoomWarp
{
    enum class Type : uint8_t
    {
        NORMAL,
        STAIRS_SOUTH_EAST, // liblandstalker's STAIR_SE
        STAIRS_SOUTH_WEST, // STAIR_SW
        UNKNOWN,
    };

    int x = 0;          // The doorway's first cell, in this room's map space
    int y = 0;
    int width = 1;      // Cells, along x and y
    int height = 1;
    uint16_t target = 0; // The room it leads to
    Type type = Type::NORMAL;
};

struct RoomGraphics
{
    RoomInfo info;
    TileImages tileset;                // 8x8 tiles, 4bpp (936 in every release)
    std::vector<RoomBlock> blocks;     // The primary blockset's blocks, then the secondary's
    std::array<uint16_t, 16> palette{}; // Palette line 0 as Genesis colours (0BGR): 0 is transparent
                                       // (0x000), 1 is 0x0CCC, 2-14 the room's 13 colours, 15 is 0x000
    RoomMap map;
    std::vector<RoomWarp> warps; // In the game's order
};

#endif // _ROOM_GRAPHICS_H_
