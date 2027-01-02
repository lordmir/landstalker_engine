#include "boot/BootSequence.h"

#include "ControllerEntropy.h"

#include <utility>

namespace boot
{
using namespace screens;

BootSequence::BootSequence(std::shared_ptr<const ScreenData> screens, bool after_reset_all, std::function<Lag(LagSite)> lags)
    : data(std::move(screens)), lags(std::move(lags))
{
    Reset(after_reset_all);
}

// The RAM clear (ResetVDPAndClearRAM), and from the top
void BootSequence::Reset(bool all)
{
    reset_all = all;
    random = GameRandom();
    vblank_counter = 0;
    palette = RamPalette();
    tick.clear_audio_ram = all;
    title.reset();
    Show(Logo::Kind::SEGA);
    stage = Stage::SEGA;
}

void BootSequence::Show(Logo::Kind kind)
{
    logo.emplace(data, kind, palette);
}

BootSequence::Tick BootSequence::Step(const Joypad& pad)
{
    held = pad;
    const Wait wait = Run();
    tick.vblanks += wait == Wait::VBLANK || wait == Wait::LAG ? 1 : 0;
    for (int i = 0; i < tick.vblanks; ++i)
    {
        random.OnVBlank();
        ++vblank_counter;
    }
    return std::exchange(tick, Tick());
}

// The code up to its next wait
Wait BootSequence::Run()
{
    while (true)
    {
        const Wait wait = title ? title->Step(*this) : logo->Step(*this);
        if (wait != Wait::DONE)
        {
            return wait;
        }
        switch (stage)
        {
        case Stage::SEGA:
            Show(Logo::Kind::CLIMAX);
            stage = Stage::CLIMAX;
            break;
        case Stage::CLIMAX:
            title.emplace(data, palette);
            stage = Stage::TITLE;
            break;
        case Stage::TITLE:
            if (!title->IsStarted())
            {
                Reset(true);
                break;
            }
            // The load screen (InitGameSelectScreen) would begin here: what it does first, and the VBlank
            // that takes it
            tick.sounds.push_back(data->startup->rules.handover_stop);
            stage = Stage::DONE;
            return Wait::VBLANK;
        case Stage::DONE:
            return Wait::DONE;
        }
    }
}

uint8_t BootSequence::ReadPad(uint8_t h)
{
    const uint8_t pressed = Player::PadBits(held);
    random.Add(ControllerEntropy::Add(h, pressed, 0));
    return pressed;
}

Lag BootSequence::LagAt(LagSite site) const
{
    Lag lag = lags(site);
    if (site == LagSite::SEGA_LOAD && reset_all)
    {
        // The reset and the logo's load are one stretch with interrupts off, which holds one VBlank
        lag.frames += lags(LagSite::RESET_ALL).frames;
    }
    return lag;
}

} // namespace boot
