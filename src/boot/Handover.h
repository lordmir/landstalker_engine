#ifndef _BOOT_HANDOVER_H_
#define _BOOT_HANDOVER_H_

#include "Player.h"

#include <cstdint>

namespace boot
{
    // What the start-up leaves the game: its random numbers and its count of VBlanks go on from there
    // (g_RNG, g_VBlankCounter), and the buttons held as it ended aren't new presses
    struct Handover
    {
        uint16_t rng = 0;
        uint16_t vblank_counter = 0;
        Joypad held;
    };
}

#endif // _BOOT_HANDOVER_H_
