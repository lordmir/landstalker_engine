#ifndef _BOOT_BOOT_SEQUENCE_H_
#define _BOOT_BOOT_SEQUENCE_H_

// The start-up (ResetGame, gameloop.asm): the Sega logo, the Climax logo, the title, and round again from
// a reset when nobody presses Start (ResetAll, startup.asm). It owns every frame until the game starts:
// its random numbers and VBlank count begin at the RAM clear, each VBlank and pad read moves them on as
// the game's do, and the game goes on from them (Handover).

#include "GameRandom.h"
#include "Player.h"
#include "boot/Handover.h"
#include "boot/Logo.h"
#include "boot/TitleScreen.h"
#include "screens/Screen.h"
#include "screens/ScreenHost.h"
#include "screens/ScreenRules.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace boot
{
    class BootSequence : private screens::ScreenHost
    {
    public:
        // data: with a start-up (ScreenData::startup). after_reset_all: as the game's own reset begins it
        // (EndGame after the credits), not the console's power on. lags: screens::LagAt, but where a test
        // has its own
        explicit BootSequence(std::shared_ptr<const screens::ScreenData> data, bool after_reset_all = false,
                              std::function<screens::Lag(screens::LagSite)> lags = screens::LagAt);
        // What it shows points into it
        BootSequence(const BootSequence&) = delete;
        BootSequence& operator=(const BootSequence&) = delete;

        // A tick's work for its owner, in this order
        struct Tick
        {
            bool clear_audio_ram = false; // ResetAll's RAM clear: the sound queue and what it remembers. The driver plays on.
            std::vector<uint16_t> sounds; // trap #0's words
            int vblanks = 0;              // VBlanks' sound pops: none with interrupts off, two with one held until they are on
        };
        // One displayed frame, with the pad as it is. Not once it is done
        Tick Step(const Joypad& pad);

        // What to draw
        const screens::Shown& GetShown() const { return title ? title->GetShown() : logo->GetShown(); }

        // The title was left by Start, and the load screen's place reached: the game starts
        bool IsDone() const { return stage == Stage::DONE; }
        Handover GetHandover() const { return {random.GetSeed(), vblank_counter, held}; }

        // For the oracle
        const screens::RamPalette& GetPalette() const { return palette; }
        const TitleScreen* GetTitle() const { return title ? &*title : nullptr; }

    private:
        enum class Stage : uint8_t
        {
            SEGA,
            CLIMAX,
            TITLE,
            DONE,
        };

        void Reset(bool all);
        void Show(Logo::Kind kind);
        screens::Wait Run();

        uint8_t ReadPad(uint8_t h) override;
        int Random(int range) override { return random.Next(range); }
        void Sound(uint16_t word) override { tick.sounds.push_back(word); }
        screens::Lag LagAt(screens::LagSite site) const override;
        void PendingVint() override { ++tick.vblanks; }
        // No room, and Friday isn't on
        void RoomFade(screens::FadeDir, int) override {}
        void Blank(bool) override {}

        std::shared_ptr<const screens::ScreenData> data;
        std::function<screens::Lag(screens::LagSite)> lags;
        Stage stage = Stage::SEGA;
        bool reset_all = false; // This round began with ResetAll
        screens::RamPalette palette; // One for all the stages: each finds what the last one left
        std::optional<Logo> logo;
        std::optional<TitleScreen> title;
        GameRandom random;
        uint16_t vblank_counter = 0;
        Joypad held;
        Tick tick;
    };
}

#endif // _BOOT_BOOT_SEQUENCE_H_
