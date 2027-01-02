#ifndef _SCREENS_SCREEN_HOST_H_
#define _SCREENS_SCREEN_HOST_H_

// A static screen's program and whoever owns the frame it runs in (the room's session, the start-up).
// A program is the game's routine as a state machine: its Step runs the code from where it stopped to
// its next wait and returns that wait; the owner then does the frame (its VBlank's counters, drawing
// what the program's Shown has) and steps it again.

#include "screens/Screen.h"
#include "screens/ScreenLag.h"

#include <cstdint>
#include <optional>

namespace screens
{
    enum class Wait : uint8_t
    {
        VBLANK, // The code waits (WaitUntilVBlank): Friday's gated step, then the VBlank's counters
        LAG,    // A VBlank while the code works: the counters only
        MASKED, // A frame with interrupts off: no counters
        DONE,   // The routine returned: no frame
    };

    enum class FadeDir : uint8_t
    {
        TO_BLACK,
        FROM_BLACK,
    };

    struct ScreenHost
    {
        virtual ~ScreenHost() = default;
        // UpdateControllerInputs: reads the pad (as it is, no button masked), which adds to g_RNG by h,
        // the high byte of the program's d6 (ControllerEntropy::Add), and returns g_Controller1State
        virtual uint8_t ReadPad(uint8_t h) = 0;
        // GenerateRandomNumber: 0 to range - 1
        virtual int Random(int range) = 0;
        // trap #0's word
        virtual void Sound(uint16_t word) = 0;
        // screens::LagAt's, but where a test has its own
        virtual Lag LagAt(LagSite site) const = 0;
        // Interrupts are on again after a masked stretch that held a VBlank: its counters run now,
        // besides those of the frame the program next waits for
        virtual void PendingVint() = 0;
        // FadeOutToDarkness and FadeInFromDarkness over the room: the room view at this level from
        // this frame on
        virtual void RoomFade(FadeDir dir, int level) = 0;
        // The H-int line parked at 24 (on) or back at 184 (off). Friday's step stops at the first and
        // goes on from the second (friday::Gate::blanked: her state is the game's); in a room's session
        // the room view under the HUD is black between them.
        virtual void Blank(bool on) = 0;
    };

    // A site's lag, stepped by the program where the code works, before it goes on:
    //   if (const auto wait = lag.Step(host, shown)) return *wait;
    // Masked frames are black, and the VBlank they held is taken as they end.
    class SiteLag
    {
    public:
        SiteLag() = default;
        explicit SiteLag(Lag lag) : lag(lag) {}

        std::optional<Wait> Step(ScreenHost& host, Shown& shown)
        {
            if (spent < lag.frames)
            {
                ++spent;
                shown.black = shown.black || lag.masked;
                return lag.masked ? Wait::MASKED : Wait::LAG;
            }
            if (lag.masked && spent > 0)
            {
                shown.black = false;
                host.PendingVint();
            }
            *this = SiteLag();
            return std::nullopt;
        }

    private:
        Lag lag;
        int spent = 0;
    };
}

#endif // _SCREENS_SCREEN_HOST_H_
