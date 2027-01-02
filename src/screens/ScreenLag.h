#ifndef _SCREENS_SCREEN_LAG_H_
#define _SCREENS_SCREEN_LAG_H_

// The frames that pass while the screens' code works rather than waits (it decompresses graphics, fills
// VRAM, clears RAM). The ROM doesn't hold them, so they are the engine's, by place in the code only; a
// screen's owner gives them to its program (ScreenHost::LagAt). The island map's loads, which differ by
// release and by place, are its data's instead (screens/islandmap.yaml: IslandMapRules::loading).

#include <cstdint>

namespace screens
{
    enum class LagSite : uint8_t
    {
        MAP_PREPLANT, // The boat route's dots placed before it shows
        MAP_EPILOGUE, // _busyWait
        LITHO_TILES,  // DisplayLithograph's tiles
        LITHO_FILLS,  // and its planes' clear
        LOAD_ROOM,    // LoadRoom after the shop's map
        SEGA_LOAD,    // From the RAM clear (power on, ResetAll) to DisplaySegaLogo's EnableDisplayAndInts
        CLIMAX_LOAD,
        TITLE_LOAD,
        TITLE_SWAP,   // The whole picture over the logo
        RESET_ALL,
    };

    struct Lag
    {
        int frames = 0;
        // The code holds interrupts off: however many frames pass, one VBlank is held, and taken as it
        // lets them on. Else each frame has its VBlank, which runs the counters only.
        bool masked = false;
        bool operator==(const Lag&) const = default;
    };

    // One held VBlank for each of the start-up's loads, which surely outlast a frame (how many black
    // frames they show is only how it looks). The lithograph's, measured in an emulator (BlastEm) on
    // every release: its tiles take 1.3 to 1.5 frames, and so let one VBlank by; its planes' clear
    // starts about line 8 of the blank and is over well before the next, and so holds none: 45 VBlanks
    // in all, 44 of them its waits'. Elsewhere none.
    constexpr Lag LagAt(LagSite site)
    {
        switch (site)
        {
        case LagSite::SEGA_LOAD:
        case LagSite::CLIMAX_LOAD:
        case LagSite::TITLE_LOAD:
            return {1, true};
        case LagSite::LITHO_TILES:
            return {1, false};
        case LagSite::LITHO_FILLS:
        case LagSite::RESET_ALL: // (One stretch with the Sega logo's load after it, whose VBlank is SEGA_LOAD's)
            return {0, true};
        case LagSite::MAP_EPILOGUE: // (Under half a frame, straight after a VBlank: none can be in it)
        default:
            return {0, false};
        }
    }
}

#endif // _SCREENS_SCREEN_LAG_H_
