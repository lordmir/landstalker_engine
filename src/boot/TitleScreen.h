#ifndef _BOOT_TITLE_SCREEN_H_
#define _BOOT_TITLE_SCREEN_H_

// The title (DisplayTitleScreen, RunTitleSequence and WaitForStartGame: titlesetup.asm, with the colour
// effects of titlepalettefx.asm and titlereveal.asm): the logo built up colour by colour, the finished
// title, and the wait for Start. The effects' arithmetic on the palette's words isn't only how it looks:
// how many channels have arrived ends each effect, and with them all the sequence, and the register they
// count in is part of what each pad read adds to g_RNG. So they are the code's, word for word, on any
// picture. Its values are screens/startup.yaml's, its pictures screens/layout.yaml's.

#include "screens/Fade.h"
#include "screens/Screen.h"
#include "screens/ScreenHost.h"
#include "screens/ScreenRules.h"

#include <array>
#include <cstdint>
#include <memory>

namespace boot
{
    class TitleScreen
    {
    public:
        // data: with a start-up (ScreenData::startup). palette: the start-up's one palette, which outlives
        // this and which the logos have left as it is
        TitleScreen(std::shared_ptr<const screens::ScreenData> data, screens::RamPalette& palette);

        // Runs to the next wait
        screens::Wait Step(screens::ScreenHost& host);

        const screens::Shown& GetShown() const { return shown; }
        // Once it's done: whether the game starts (the carry it returns); else its time was up
        bool IsStarted() const { return started; }

        // RunTitleSequence's variables (its stack frame), for the oracle
        struct Locals
        {
            // An effect: how many times it has run, and its done flag (bit 7). The ramp's holds the
            // colours that have arrived until then.
            struct Effect
            {
                uint16_t step = 0;
                uint8_t done = 0;
                bool IsDone() const { return (done & 0x80) != 0; }
                bool operator==(const Effect&) const = default;
            };
            uint16_t frame = 0;
            uint16_t hold = 0; // Frames since the effects were done; $FFFF: its time was up
            Effect blue, ramp, yellow, flash, logo_fade, text_fade;
            bool revealed = false;
            bool changed = false; // A base colour was written this frame
            bool operator==(const Locals&) const = default;
        };
        const Locals& GetLocals() const { return locals; }

    private:
        enum class Phase : uint8_t
        {
            LOAD,
            LAG, // The code's work, then next
            FLUSH,
            SEQUENCE,
            FRAME,
            REVEAL,
            EFFECTS,
            FRAME_WAITED,
            FINISHED,
            FINISHED_LOADS,
            WAIT_START,
            START_WAITED,
            FADE_OUT,
            DONE,
        };
        using Rules = screens::StartupRules::Title;

        void Works(Phase then, screens::ScreenHost& host, screens::LagSite site);
        void StartFadeOut(bool start);
        uint8_t ReadPad(screens::ScreenHost& host);
        void ShowFinished();

        // Whether an effect runs this frame
        bool Runs(const Locals::Effect& effect, const Rules::Effect& rule) const;
        void FadeInBlue();
        void FadeInYellow();
        void RampOutline();
        void Flash();
        void FadeLogo();
        void FadeText();
        bool CountHold();

        void ClearCount();
        void CountArrival();
        uint8_t GetCount() const { return static_cast<uint8_t>(d6); }
        void WriteBase(int slot, uint16_t colour);
        void FadeTo(int slot, void (TitleScreen::*step)(int, uint16_t));
        void StepUp(int slot, uint16_t target);
        void StepDown(int slot, uint16_t target);
        void LoadLine(int line, const std::array<uint16_t, screens::LINE_SLOTS>& colours);

        std::shared_ptr<const screens::ScreenData> data;
        const screens::ScreenData::Startup& startup;
        const Rules& rules;
        screens::RamPalette& palette;
        screens::Shown shown;
        Phase phase = Phase::LOAD;
        Phase next = Phase::DONE;
        screens::SiteLag lag;
        screens::Fade fade;
        Locals locals;
        uint16_t d6 = 0; // The effects count arrivals in its low byte; its high byte is what a pad read adds to g_RNG by
        uint16_t left;   // The wait for Start's count (dbf: once more round than it says)
        bool released = false;
        bool started = false;
    };
}

#endif // _BOOT_TITLE_SCREEN_H_
