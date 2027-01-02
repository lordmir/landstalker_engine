#ifndef _BOOT_LOGO_H_
#define _BOOT_LOGO_H_

// The start-up's two logos (DisplaySegaLogo, segalogo1.asm; DisplayClimaxLogo, climaxlogo.asm): loaded
// with the screen black, faded in, held until a button or their time is up, and faded out. Their values
// are screens/startup.yaml's, their pictures screens/layout.yaml's.

#include "screens/Fade.h"
#include "screens/Screen.h"
#include "screens/ScreenHost.h"
#include "screens/ScreenRules.h"

#include <cstdint>
#include <memory>

namespace boot
{
    class Logo
    {
    public:
        enum class Kind : uint8_t
        {
            SEGA,
            CLIMAX,
        };
        // data: with a start-up (ScreenData::startup). palette: the start-up's one palette, which outlives
        // this and which the screen before has left as it is
        Logo(std::shared_ptr<const screens::ScreenData> data, Kind kind, screens::RamPalette& palette);

        // Runs to the next wait
        screens::Wait Step(screens::ScreenHost& host);

        const screens::Shown& GetShown() const { return shown; }

    private:
        enum class Phase : uint8_t
        {
            LOAD,
            LAG,
            FADE_IN,
            HOLD,
            HOLD_WAITED,
            FADE_OUT,
            DONE,
        };

        bool ReadsButton(screens::ScreenHost& host);
        void StartFadeOut();

        std::shared_ptr<const screens::ScreenData> data;
        Kind kind;
        const screens::StartupRules::Logo& rules;
        screens::RamPalette& palette;
        screens::Shown shown;
        Phase phase = Phase::LOAD;
        screens::SiteLag lag;
        screens::Fade fade;
        uint16_t left;   // The hold's count (dbf: a word, and once more round than it says)
        uint16_t d6 = 0; // Its high byte is what a pad read adds to g_RNG by
    };
}

#endif // _BOOT_LOGO_H_
