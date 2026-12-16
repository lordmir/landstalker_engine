#ifndef _ENTITY_PLACEMENT_H_
#define _ENTITY_PLACEMENT_H_

#include "RoomGraphics.h"

// Which way an entity faces, as the game numbers them (RotationAndSize bits 6-7)
enum class Facing
{
    NORTH_EAST, // Towards -y
    SOUTH_EAST, // Towards +x
    SOUTH_WEST, // Towards +y
    NORTH_WEST, // Towards -x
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
};

struct PixelPosition
{
    int x = 0;
    int y = 0;
};

// Where an entity's anchor (the point on the floor it stands on, which its sprite frames are
// drawn around) is, in the pixels of the room's layer images (see RoomLayers.h). This is the
// game's projection (ProjectSpriteToScreen, spriterender.asm) taken relative to the map's own
// layers rather than the camera.
PixelPosition GetEntityAnchor(const RoomMap& map, const EntityPosition& position);

// Whether the game would give an entity's sprite high priority, drawing it over every map tile,
// rather than low, behind the tiles with priority set (UpdateSpritePriority, spriterender.asm).
// The game looks along the diagonal towards the camera: if the floor in front rises above the
// entity's line of sight, high-priority tiles may be in front of it. For sprites of the player's
// size (hitbox half-size 8).
bool IsSpriteHighPriority(const RoomMap& map, const EntityPosition& position);

// The floor height under a cell's centre: z for an entity standing there
int GetFloorZ(const RoomMap& map, int x, int y);

// Somewhere sensible for the player to stand in a room, facing south-west: where the game itself
// starts in the room where play begins; otherwise one of the room's doorways, where the player
// arrives from the next room (preferring one where nothing hides the sprite); otherwise the first
// floor cell, as the game's debug room warp chooses (_findFloorTile, debugcheats.asm).
EntityPosition FindPlayerStart(const RoomGraphics& room);

#endif // _ENTITY_PLACEMENT_H_
