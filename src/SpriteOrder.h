#ifndef _SPRITE_ORDER_H_
#define _SPRITE_ORDER_H_

#include "EntityPlacement.h"

#include <cstddef>
#include <cstdint>
#include <vector>

// The part of the room a sprite takes up, as the game works it out to decide which sprites are in
// front of which (CalcSpriteHitbox, loadroomsprites.asm): in sixteenths of a cell along x and y,
// with the game's 16-bit arithmetic (so a box can wrap round), and the sprite's height z
struct SpriteHitbox
{
    uint16_t x_start = 0;
    uint16_t x_end = 0;
    uint16_t y_start = 0;
    uint16_t y_end = 0;
    uint16_t z = 0;
};

// A sprite's box: size is its hitbox half-size, the game's RotationAndSize & 0x3E (8 for the
// player). It spans the sprite's centre less size - 1 to its centre plus size - 1 each way.
SpriteHitbox GetSpriteHitbox(const EntityPosition& position, int size);

// Put the sprites in the order the game draws them: front_first lists them (indices into boxes),
// the one drawn over all the others first, and is reordered where two sprites' boxes say the order
// is wrong. This is the game's own pass (_overlapOrderFix, spriterender.asm), step for step: each
// place in the list is compared with every later one, and the two are swapped when the later one's
// box is wholly nearer the camera (along x or y; unless the earlier one's is, which is checked
// first) or, the boxes overlapping, the earlier one is lower down. It is not a sort in the usual
// sense (three sprites can each be in front of the next), so the result depends on the order given
// and on which sprites are in the list, not only on the boxes.
// To match the game, build front_first afresh every frame as the game builds g_SpriteDrawList
// (cleared each frame, then filled by ProjectAllSprites, spriterender.asm): the player first, then
// the room's sprites in slot order, keeping only those ProjectSpriteToScreen lists. Those are the
// sprites that are on screen and have neither IF_NO_DRAW nor SF_HIDDEN set, plus any sprite that
// isn't (off screen or hidden) but has RF_LAYOUT_DIRTY set, which is listed once and the bit cleared.
// Sorting every sprite in the room instead (or carrying last frame's order over) can order the
// visible ones differently: a sprite off screen can change how two on screen end up.
void SortSpritesByDepth(std::vector<std::size_t>& front_first, const std::vector<SpriteHitbox>& boxes);

#endif // _SPRITE_ORDER_H_
