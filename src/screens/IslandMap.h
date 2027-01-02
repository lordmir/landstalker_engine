#ifndef _SCREENS_ISLAND_MAP_H_
#define _SCREENS_ISLAND_MAP_H_

// The island map (DisplayIslandMap, islandmaproutines.asm): the shops' map, where Friday flies round the
// town she is in with its name beside her, and the ship's voyages, dot by dot. From the room's fade out
// to the black screen it returns with; the caller then loads a room. Its values are
// screens/islandmap.yaml's, its pictures screens/layout.yaml's.

#include "screens/Fade.h"
#include "screens/Screen.h"
#include "screens/ScreenHost.h"
#include "screens/ScreenRules.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>

namespace screens
{
    class IslandMap
    {
    public:
        // data: with an island map (ScreenData::islandmap). mode: d0, which picks one of the rules'
        // modes. original_room: RmNum2, whose place the flight is over; label: that place's name
        // (MakeIslandMapLabel). entry: the palette as the caller leaves it, which is restored to base;
        // nothing the map shows depends on it.
        IslandMap(std::shared_ptr<const ScreenData> data, int mode, int original_room, std::optional<Picture> label, const RamPalette& entry = {});
        // What it shows points into it
        IslandMap(const IslandMap&) = delete;
        IslandMap& operator=(const IslandMap&) = delete;

        // Runs to the next wait
        Wait Step(ScreenHost& host);

        // What to draw: nullptr while the room still shows (and fades out: ScreenHost::RoomFade). After
        // the routine returns it is a black screen.
        const Shown* GetShown() const { return up ? &shown : nullptr; }

        // The routine's variables (its stack frame), for the oracle
        struct Locals
        {
            std::array<uint16_t, PALETTE_SLOTS> saved_base{};
            int location = -1;
            // The route: the waypoint whose dot is growing, the next of its frames, and how long this one stays
            int waypoint = 0;
            int dot_frame = 0;
            int dot_delay = 0;
            // The flight
            uint16_t angle = 0;
            int radius = 0;
            uint8_t held = 0;     // Not 0 until every button held since the start is let go
            uint8_t fades = 0;    // FadeBits
            uint16_t counter = 0; // Frames left of the fade
            bool done = false;    // The route at its end, or Friday back out at full radius
        };
        const Locals& GetLocals() const { return locals; }
        const RamPalette& GetPalette() const { return palette; }

    private:
        enum class Phase : uint8_t
        {
            SAVE,
            FADE, // A fade loop, then next
            LAG,  // The code's work, then next
            SHOW,
            LABEL,
            LOADS,
            SETUP,
            PALETTE,
            ROUTE,
            ROUTE_WAITED,
            HELD,
            PRESS,
            FLIGHT,
            FLIGHT_WAITED,
            EPILOGUE,
            RESTORE,
            DONE,
        };
        enum FadeBits : uint8_t
        {
            FADING_IN = 1,
            FADED_IN = 2,
            FADING_OUT = 4,
            FADED_OUT = 8,
            FADES = 15,
        };

        void Fades(Phase then, FadeDir dir, bool room = false);
        void Works(Phase then, Lag frames);

        void CountDownDot();
        void NextDotFrame();
        void AdvanceWaypoint();

        void StartFlight(ScreenHost& host);
        void Fly(ScreenHost& host);
        uint8_t ReadFreshPress(ScreenHost& host);
        void StartExit();
        void StepRadius();
        void PlaceFriday();
        void StepFade(FadeBits fading, FadeBits faded);

        uint8_t High() const { return static_cast<uint8_t>(d6 >> 8); }

        std::shared_ptr<const ScreenData> data;
        const IslandMapRules& rules;
        const FadeRules& fade_rules;
        IslandMapRules::Mode mode;
        std::optional<Picture> label;

        Phase phase = Phase::SAVE;
        Phase next = Phase::DONE;
        std::optional<Fade> fade;
        SiteLag lag;
        int waits = 0;
        uint16_t d6 = 0; // Its high byte is what a pad read adds to g_RNG by
        Brightness brightness;
        Locals locals;
        RamPalette palette;
        Shown shown;
        bool up = false;
    };
}

#endif // _SCREENS_ISLAND_MAP_H_
