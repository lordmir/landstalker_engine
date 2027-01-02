#ifndef _SCREENS_FADE_H_
#define _SCREENS_FADE_H_

// The game's palette fades as the static screens run them, on the program's words (RamPalette):
// DarkenPalette (palette.asm) and the two loops over it, FadeOutToDarkness/FadeInFromDarkness
// (screeninit.asm) and FadeToBlack/FadeFromBlack (palette.asm). Their steps, waits and colours are
// screens/fades.yaml's.

#include "screens/ScreenHost.h"
#include "screens/ScreenRules.h"

#include <cstdint>

namespace screens
{
    // The fades' brightness words: g_PaletteDarkenCurrentBrightness and g_PaletteDarkenExtent (the
    // target is always 0). What a colour loses, in units of a word's blue: LEVEL a level.
    struct Brightness
    {
        static constexpr uint16_t LEVEL = 0x200;

        uint16_t current = 0;
        uint16_t step = 0;

        // InitFadeToBlackParams
        static Brightness ToBlack(const FadeRules& rules);
        // InitFadeFromBlackParams: the brightness that steps more steps bring to 0
        static Brightness FromBlack(const FadeRules& rules, int steps);

        // current as a fade level, 0 to BLACK_LEVEL
        int GetLevel() const;
        bool operator==(const Brightness&) const = default;
    };

    // DarkenColour: each channel down by the brightness, stopping at 0. (Bit 0 of each nibble, which
    // isn't shown, goes.)
    uint16_t DarkenColour(uint16_t colour, uint16_t brightness);
    // A colour at a fade's level as the rooms show it: Palette::Shade, without SDL
    uint16_t ShadeWord(uint16_t colour, int level);

    // DarkenPalette: the active slots 0 to last from their base colours at the brightness, which then
    // goes on a step. Called alone for a fade of a part of the palette (the island map's flight).
    void DarkenPalette(RamPalette& palette, Brightness& brightness, int last);

    // One of the fade loops, from its first instruction to its return
    class Fade
    {
    public:
        // FadeOutToDarkness, FadeInFromDarkness: all but the status bar's colours. They park the H-int
        // line (ScreenHost::Blank) as the one ends and the other begins. room: the room shows too, and
        // fades with them (ScreenHost::RoomFade).
        static Fade Darkness(const FadeRules& rules, FadeDir dir, bool room = false);
        // FadeToBlack, FadeFromBlack: every colour
        static Fade Black(const FadeRules& rules, FadeDir dir);

        // Runs to the next wait: true for a frame (Wait::VBLANK), false once the routine has returned.
        // d6 is the program's, which the loop counts in: $FFFF after it.
        bool Step(ScreenHost& host, RamPalette& palette, uint16_t& d6);

    private:
        Fade(const FadeRules& rules, const FadeRules::Fade& fade, FadeDir dir, bool parks, bool room);

        FadeRules::Fade fade;
        Brightness brightness;
        FadeDir dir;
        bool parks;
        bool room;
        int step = 0;  // Steps done
        int sleep = 0; // Frames of Sleep left
        bool returned = false;
    };

    // The session's darkness over a screen (RoomSession::SetDarkness's level and whole): the slots a
    // room's fade darkens, or all of them for a whole one or a white one
    SessionShade MakeSessionShade(const FadeRules& rules, int level, bool whole);
}

#endif // _SCREENS_FADE_H_
