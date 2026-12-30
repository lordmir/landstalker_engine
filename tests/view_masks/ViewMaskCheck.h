#ifndef _VIEW_MASKS_VIEW_MASK_CHECK_H_
#define _VIEW_MASKS_VIEW_MASK_CHECK_H_

// A room's view masks (RoomGraphics::view_masks) held to what the original can show of it
// (ShownModel.h): no drawn pixel of a masked block may be where the original shows the map. And,
// for information, the pixels of the room's tile swaps' sources that stay drawn, and those of the
// other blocks beside the masks (a stash's pieces that aren't a swap's source, or the room's own).

#include "RoomGraphics.h"
#include "ShownModel.h"

#include <cstdint>

namespace ViewMaskModel {

struct RoomCheck
{
    int masked_blocks = 0;        // Masked blocks (each layer's cells once) that draw something
    long masked_pixels = 0;       // Their drawn pixels (a block with an animated tile: all its square,
                                  // as any frame may draw there)
    long violations = 0;          // Of those, the ones the original can show: must be none
    long stash_pixels = 0;        // Drawn pixels of the swaps' sources (but cells a swap writes) left drawn
    long stash_pixels_never = 0;  // Of those, the ones the original never shows
    long beside_pixels = 0;       // Drawn pixels of the other unmasked blocks beside a masked one (in
                                  // its layer, any of the 8 cells round it)
    long beside_pixels_never = 0; // Of those, the ones the original never shows
};

RoomCheck CheckRoom(const RoomGraphics& room, const OriginalView& view);

} // namespace ViewMaskModel

#endif // _VIEW_MASKS_VIEW_MASK_CHECK_H_
