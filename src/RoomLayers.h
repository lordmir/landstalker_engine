#ifndef _ROOM_LAYERS_H_
#define _ROOM_LAYERS_H_

#include "RoomGraphics.h"

#include <cstdint>
#include <vector>

enum class RoomLayer
{
    BACKGROUND,
    FOREGROUND,
};

// Which of a layer's tiles to draw, by their priority bit. The Mega Drive draws, back to front:
// background low, foreground low, low-priority sprites, background high, foreground high,
// high-priority sprites. So a sprite goes between a layer's low and high tiles.
enum class TilePriority
{
    ALL,
    LOW,
    HIGH,
};

// One map layer drawn flat: a colour index per pixel (1-15: the room palette's; 64-254: own colours,
// RoomGraphics::own's), 0 where nothing is drawn. Every layer of a room is the same size, so they
// line up when drawn over each other.
struct RoomLayerImage
{
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels; // Row-major
};

// The size of a room's layer images, in pixels (liblandstalker's Tilemap3D::GetPixelWidth/Height)
int GetRoomPixelWidth(const RoomMap& map);
int GetRoomPixelHeight(const RoomMap& map);

// Top-left pixel of the block at layer cell (x, y). The layers are isometric: each step in x moves
// a block 16px right and 8px down, each step in y 16px left and 8px down, and the background layer
// sits 16px to the right of the foreground (liblandstalker's Tilemap3D::IsoToPixel).
int GetBlockPixelX(const RoomMap& map, int x, int y, RoomLayer layer);
int GetBlockPixelY(const RoomMap& map, int x, int y);

// Draw a room layer: each block's four tiles (those with the given priority), flipped as their
// tile words say. Blocks tessellate without overlapping, so the order they are drawn in doesn't
// matter. A block or tile index out of range draws as blank.
RoomLayerImage ComposeRoomLayer(const RoomGraphics& room, RoomLayer layer, TilePriority priority = TilePriority::ALL);

// The block at layer cell (x, y) as ComposeRoomLayer draws it, alone: the 16x16 square of the
// layer's image it covers (from GetBlockPixelX, GetBlockPixelY), its tiles with the given priority
// drawn and every other pixel 0. Blocks tessellate, so this is all of that square, and drawing it
// over the image replaces the block there (a block 0, or one out of range, is blank).
RoomLayerImage ComposeRoomBlock(const RoomGraphics& room, RoomLayer layer, TilePriority priority, int x, int y);
inline constexpr int ROOM_BLOCK_PIXELS = 16; // A block's width and height: 2x2 tiles

// A tile as ComposeRoomLayer draws it: its tile word, at (x, y) (top-left) in the layer's image
struct RoomTilePlacement
{
    int x = 0;
    int y = 0;
    uint16_t word = 0;
};

// Where ComposeRoomLayer draws tiles first_tile to first_tile + tile_count - 1 of the tileset (an
// animation's: see RoomTileAnimation)
std::vector<RoomTilePlacement> FindRoomLayerTiles(const RoomGraphics& room, RoomLayer layer, TilePriority priority,
    int first_tile, int tile_count);

// Draw an 8x8 tile (one colour index per pixel) over what was drawn at placement's place, as its
// word flips it, transparent pixels (0) clearing what was there. A layer's tiles don't overlap, so
// this replaces the tile drawn there.
void RedrawRoomTile(RoomLayerImage& image, const std::vector<uint8_t>& tile, const RoomTilePlacement& placement);

#endif // _ROOM_LAYERS_H_
