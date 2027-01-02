#ifndef _SCREENS_LITHOGRAPH_H_
#define _SCREENS_LITHOGRAPH_H_

// The lithograph (DisplayLithograph, lithograph.asm), which the thieves' hideout's cutscene looks at:
// from the room's fade out to the picture faded in. It reads no pad, draws no random number and plays
// nothing. The picture stays up once it returns, under the cutscene's text and its fade out, until the
// caller loads a room. Its values are screens/lithograph.yaml's, its picture screens/layout.yaml's.

#include "screens/Fade.h"
#include "screens/Screen.h"
#include "screens/ScreenHost.h"
#include "screens/ScreenRules.h"

#include <cstdint>
#include <memory>

namespace screens
{
    class Lithograph
    {
    public:
        // data: with a lithograph (ScreenData::lithograph). entry: the palette as the caller leaves it,
        // whose other lines fade in again with the picture's; nothing it shows depends on it.
        explicit Lithograph(std::shared_ptr<const ScreenData> data, const RamPalette& entry = {});
        // What it shows points into it
        Lithograph(const Lithograph&) = delete;
        Lithograph& operator=(const Lithograph&) = delete;

        // Runs to the next wait. Both of its fades are the room's too (ScreenHost::RoomFade).
        Wait Step(ScreenHost& host);

        // What to draw: nullptr while the room still shows (and fades out). Still the picture after the
        // routine returns.
        const Shown* GetShown() const { return up ? &shown : nullptr; }

        // The session's darkness (RoomSession::SetDarkness's level and whole), which it shows at from
        // then on. While the program runs its own words are the same; the fades of the cutscene after
        // it are the session's only.
        void SetDarkness(int level, bool whole) { shown.session_shade = MakeSessionShade(fade_rules, level, whole); }

        const RamPalette& GetPalette() const { return palette; }

    private:
        enum class Phase : uint8_t
        {
            ROOM_FADE,
            TILES,
            CLEAR,
            PALETTE,
            FADE_IN,
            DONE,
        };

        std::shared_ptr<const ScreenData> data;
        const ScreenData::Lithograph& lithograph;
        const FadeRules& fade_rules;
        Phase phase = Phase::ROOM_FADE;
        Fade fade;
        SiteLag lag;
        uint16_t d6 = 0; // The fades count in it; no pad read uses it here
        RamPalette palette;
        Shown shown;
        bool up = false;
    };
}

#endif // _SCREENS_LITHOGRAPH_H_
