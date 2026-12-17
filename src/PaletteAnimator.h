#ifndef _PALETTE_ANIMATOR_H_
#define _PALETTE_ANIMATOR_H_

#include "RoomGraphics.h"

#include <array>
#include <cstdint>
#include <vector>

// The room's palette line as the game's palette animations leave it (CheckAndDoLavaPaletteFx,
// lavapalette.asm), ticked once a game frame. Nothing here draws: the room view shows the colours
// it's given (RoomView::SetRoomPalette).
class PaletteAnimator
{
public:
    // The room's own colours, and its animations, none of whose steps has been written yet
    void Reset(const RoomGraphics& room);
    // A game frame, frame_counter being the game's frame count (g_VBlankCounter) as it sees it:
    // each animation whose delay divides the count writes its step (count / delay) % steps. Whether
    // a colour changed.
    bool OnTick(uint16_t frame_counter);
    // The room's own colours again, as a fade or the warp pad's sweep puts them back (from
    // g_Pal0Base). Whether a colour changed.
    bool Restore();
    // Palette line 0, as the screen shows it now. (The engine shows line 0 alone for the room:
    // an animation's slots in the other lines aren't drawn.)
    const std::array<uint16_t, 16>& GetPalette() const { return current; }

private:
    std::array<uint16_t, 16> base{};
    std::array<uint16_t, 16> current{};
    std::vector<RoomPaletteAnimation> animations;
};

#endif // _PALETTE_ANIMATOR_H_
