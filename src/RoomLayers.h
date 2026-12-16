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

// One map layer drawn flat: a colour index (0-15, into the room palette) per pixel, 0 where nothing
// is drawn. Every layer of a room is the same size, so they line up when drawn over each other.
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

#endif // _ROOM_LAYERS_H_
