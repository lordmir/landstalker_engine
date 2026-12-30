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
    // What the sprite stands on (SpriteUnderneath): that sprite's index in boxes, or -1 for nothing.
    // A sprite that stands on one with no box among them has an index past their end (the game
    // tells the two apart: see SortSpritesByDepth).
    int underneath = -1;
};

// A sprite's box: size is its hitbox half-size, the game's RotationAndSize & 0x3E (the player's is
// physics.yaml's player.size). It spans the sprite's centre less size - 1 to its centre plus size - 1 each way.
SpriteHitbox GetSpriteHitbox(const EntityPosition& position, int size);

// Put the sprites in the order the game draws them: front_first lists them (indices into boxes),
// the one drawn over all the others first, and is reordered where two sprites' boxes say the order
// is wrong, then where one stands on another. These are the game's own passes (SortSpritesByDepth,
// spriterender.asm), step for step. First _overlapOrderFix: each place in the list is compared
// with every later one, and the two are swapped when the later one's box is wholly nearer the
// camera (along x or y; unless the earlier one's is, which is checked first) or, the boxes
// overlapping, the earlier one is lower down. It is not a sort in the usual sense (three sprites
// can each be in front of the next), so the result depends on the order given and on which
// sprites are in the list, not only on the boxes. Then _riderOrderFix puts what's stood on behind
// whatever stands on it: from the front, each sprite that a later one in the list stands on
// (the first such) moves back to that one's place, those between moving up one; and while the
// sprite that has come to its place stands on nothing, that one goes back there too, and so on.
// Then that place is looked at again. (Sprites that stand on each other in a ring would have the
// game go round for ever; here it gives up after count * count * count moves.)
// To match the game, build front_first afresh every frame as the game builds g_SpriteDrawList
// (cleared each frame, then filled by ProjectAllSprites, spriterender.asm): the player first, then
// the room's sprites in slot order, keeping only those ProjectSpriteToScreen lists. Those are the
// sprites that are on screen and have neither IF_NO_DRAW nor SF_HIDDEN set, plus any sprite that
// isn't (off screen or hidden) but has RF_LAYOUT_DIRTY set, which is listed once and the bit cleared.
// Sorting every sprite in the room instead (or carrying last frame's order over) can order the
// visible ones differently: a sprite off screen can change how two on screen end up.
void SortSpritesByDepth(std::vector<std::size_t>& front_first, const std::vector<SpriteHitbox>& boxes);

// Whether the game always draws sprite a (an index into boxes) in front of sprite b, whichever of
// the two its list has first and whatever else is in it: a stands on b (_riderOrderFix puts it in
// front), or, neither standing on the other, _overlapOrderFix swaps them with b first and keeps
// them with a first (a's box wholly nearer the camera along x or y, the other way not, or the two
// overlapping and a higher up). Two sprites the game can draw either way round (one nearer along
// x, the other along y; or level) are drawn in front of each other by neither.
bool IsDrawnInFront(std::size_t a, std::size_t b, const std::vector<SpriteHitbox>& boxes);

// The sprites the game lists, in its order, with others that it doesn't list (beyond its screen,
// shown in a bigger view, or hidden) put among them: the game's order (game_order, sorted by
// SortSpritesByDepth with no others in the list) kept as it is, and each other one after every
// sprite that IsDrawnInFront of it and before every one that it IsDrawnInFront of. Otherwise as a
// sort of them all (all, in the order the game would list them) puts them, the places it gives
// the game's sprites taken by those in the game's order. (That alone can draw an other on the
// wrong side of one of the game's: an other can move one of the game's in the sort, as any sprite
// in the list can.) Where those say one must be in front of another and that one in front of it
// again (in a ring, or against the game's order), the first the sort puts of those that only ones
// in a ring with them must be in front of goes first: only pairs in a ring are drawn the wrong
// way round, the game's order always kept. Returns them all, front first.
std::vector<std::size_t> OrderWithUnlisted(const std::vector<std::size_t>& game_order, const std::vector<std::size_t>& all,
                                           const std::vector<SpriteHitbox>& boxes);

#endif // _SPRITE_ORDER_H_
