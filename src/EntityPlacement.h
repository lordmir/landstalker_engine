#ifndef _ENTITY_PLACEMENT_H_
#define _ENTITY_PLACEMENT_H_

#include "RoomGraphics.h" // Facing, EntityPosition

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
// entity's line of sight, high-priority tiles may be in front of it. size is the sprite's hitbox
// half-size (the game's RotationAndSize & 0x3E; the player's is 8): a bigger sprite is judged from
// size - 8 further along x and y (towards the camera), as the game does.
bool IsSpriteHighPriority(const RoomMap& map, const EntityPosition& position, int size = 8);

// Move a wide sprite to the middle of the cells it covers, as the game does to a room's sprites as
// it places them (_centreWide, loadroomsprites.asm): one whose hitbox half-size (see
// IsSpriteHighPriority) is at least min_size moves offset sixteenths of a cell along x and y,
// carrying into the next cell. The game's rule is a min_size of 12 and an offset of 8, which the
// assets give (the spawn rules' wide_sprite_centring).
void CentreWideSprite(EntityPosition& position, int size, int min_size, int offset);

// The floor height under a cell's centre: z for an entity standing there
int GetFloorZ(const RoomMap& map, int x, int y);

// Somewhere sensible for the player to stand in a room, facing south-west: where the game itself
// starts in the room where play begins; otherwise one of the room's doorways, where the player
// arrives from the next room (preferring one where nothing hides the sprite); otherwise the first
// floor cell, as the game's debug room warp chooses (_findFloorTile, debugcheats.asm).
EntityPosition FindPlayerStart(const RoomGraphics& room);

#endif // _ENTITY_PLACEMENT_H_
