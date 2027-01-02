#ifndef _LIFE_STOCK_H_
#define _LIFE_STOCK_H_

#include "SpriteCollision.h"

#include <cstddef>
#include <cstdint>

namespace items
{

// CheckForLifestock's scan (itemuse2.asm:297): the first slots sprites after the player's, to the
// list's end (entities of them, or an end made at run time: PastListEnd), one parked ($7F) passed
// over; an item sprite of item, or a chest that holds it (GoldOrChestContents as LookupChestContents
// gave it at load: its original room's, $FF once opened)
inline bool LifeStockAmong(const SpriteList& bodies, std::size_t entities, uint8_t item_sprite, uint8_t chest_sprite, uint8_t item, int slots)
{
    for (std::size_t slot = 1; slot <= entities && slot <= static_cast<std::size_t>(slots) && slot < bodies.size(); ++slot)
    {
        if (PastListEnd(bodies, slot))
        {
            return false;
        }
        const SpriteBody& body = bodies[slot];
        if (body.parked == SpriteBody::Parked::NO && (body.graphic == item_sprite || body.graphic == chest_sprite) && body.gold == item)
        {
            return true;
        }
    }
    return false;
}

} // namespace items

#endif // _LIFE_STOCK_H_
