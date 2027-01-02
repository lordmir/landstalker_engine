#ifndef _PALETTE_ANIMATOR_H_
#define _PALETTE_ANIMATOR_H_

#include "RoomGraphics.h"

#include <array>
#include <cstdint>
#include <vector>

// The room's palette line as the game's palette animations leave it (CheckAndDoLavaPaletteFx,
// lavapalette.asm), ticked once a game frame. Nothing here draws: the room view shows the colours
// it's given (RoomView::SetRoomPalette). Beside the line's words, the game's state, go its own colours and
// its tone (PaletteOps.h), which nothing here reads back into the words.
class PaletteAnimator
{
public:
    // The room's own colours, and its animations, none of whose steps has been written yet
    void Reset(const RoomGraphics& room);
    // A game frame, frame_counter being the game's frame count (g_VBlankCounter) as it sees it:
    // each animation whose delay divides the count writes its step (count / delay) % steps, its own
    // colours too. Whether a colour changed.
    bool OnTick(uint16_t frame_counter);
    // The room's own colours again, as a fade or the warp pad's sweep puts them back (from
    // g_Pal0Base). Whether a colour changed.
    bool Restore();
    // Every colour of the line this one, as the poison's flash writes g_Pal0Active
    // (UpdatePlayerStatusEffects' _whiteFlashLoop), by its tone the own ones too; Restore puts the
    // room's back. Whether a colour changed.
    bool Fill(uint16_t colour);
    // The room's own colours (g_Pal0Base), and a change of them that shows at once
    // (CopyBasePaletteToActivePalette: the shop's no-money darkening, NoMoneyDarken), its tone with
    // them. Whether a colour changed.
    const PaletteLine& GetBase() const { return base; }
    bool SetBase(const PaletteLine& line);
    // (CB12B) A colour written to CRAM alone (Gola's VDP writes to the backdrop and colour 15): the
    // screen shows it until the next upload of the line (Restore, SetBase, Fill, Reset), the
    // palettes in RAM (base) as they were. The colour it replaced.
    uint16_t WriteCram(std::size_t slot, uint16_t colour);
    // Palette line 0, as the screen shows it now. (The engine shows line 0 alone for the room:
    // an animation's slots in the other lines aren't drawn.)
    const PaletteLine& GetPalette() const { return current; }
    // (CB12B) Line 0 as g_Pal0Active holds it: the screen's colours without those written to CRAM
    // alone (WriteCram's, and the lava's rotation, CheckAndDoLavaPaletteFx): what RestorePalette0 tests
    const std::array<uint16_t, 16>& GetActive() const { return active; }

private:
    PaletteLine base;
    PaletteLine current;
    std::array<uint16_t, 16> active{}; // (CB12B)
    std::vector<RoomPaletteAnimation> animations;
};

#endif // _PALETTE_ANIMATOR_H_
