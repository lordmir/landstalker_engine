#include "boot/Logo.h"

#include <utility>

namespace boot
{
using namespace screens;

namespace
{
    const StartupRules::Logo& RulesOf(const ScreenData& data, Logo::Kind kind)
    {
        const StartupRules& rules = data.startup.value().rules;
        return kind == Logo::Kind::SEGA ? rules.sega : rules.climax;
    }
    Shown ShownOf(const ScreenData& data, Logo::Kind kind)
    {
        const Layout& layout = data.layout.value();
        return data.Show(kind == Logo::Kind::SEGA ? layout.sega : layout.climax);
    }
}

Logo::Logo(std::shared_ptr<const ScreenData> screens, Kind kind, RamPalette& palette)
    : data(std::move(screens)), kind(kind), rules(RulesOf(*data, kind)), palette(palette), shown(ShownOf(*data, kind)),
      fade(Fade::Black(data->fades.value(), FadeDir::FROM_BLACK)), left(static_cast<uint16_t>(rules.wait))
{
    shown.palette = &palette;
}

bool Logo::ReadsButton(ScreenHost& host)
{
    return (host.ReadPad(static_cast<uint8_t>(d6 >> 8)) & rules.buttons) != 0;
}

void Logo::StartFadeOut()
{
    fade = Fade::Black(data->fades.value(), FadeDir::TO_BLACK);
    phase = Phase::FADE_OUT;
}

Wait Logo::Step(ScreenHost& host)
{
    const ScreenData::Startup& startup = *data->startup;
    while (true)
    {
        switch (phase)
        {
        // With interrupts off. (The pictures are in memory; nothing of them shows before the fade: every
        // active colour is black.)
        case Phase::LOAD:
            palette.LoadBase(kind == Kind::SEGA ? startup.sega_colours : startup.climax_colours);
            lag = SiteLag(host.LagAt(kind == Kind::SEGA ? LagSite::SEGA_LOAD : LagSite::CLIMAX_LOAD));
            phase = Phase::LAG;
            break;
        case Phase::LAG:
            if (const auto wait = lag.Step(host, shown))
            {
                return *wait;
            }
            phase = Phase::FADE_IN;
            break;
        case Phase::FADE_IN:
            if (fade.Step(host, palette, d6))
            {
                return Wait::VBLANK;
            }
            phase = Phase::HOLD;
            break;
        // Sega's loop (_slWait) waits, then reads; Climax's (Wait3SecondsOrUntilButtonPushed) reads first,
        // so a button held ends it with no frame
        case Phase::HOLD:
            if (kind == Kind::CLIMAX && ReadsButton(host))
            {
                StartFadeOut();
                break;
            }
            phase = Phase::HOLD_WAITED;
            return Wait::VBLANK;
        case Phase::HOLD_WAITED:
            if ((kind == Kind::SEGA && ReadsButton(host)) || left-- == 0)
            {
                StartFadeOut();
                break;
            }
            phase = Phase::HOLD;
            break;
        case Phase::FADE_OUT:
            if (fade.Step(host, palette, d6))
            {
                return Wait::VBLANK;
            }
            phase = Phase::DONE;
            break;
        case Phase::DONE:
            return Wait::DONE;
        }
    }
}

} // namespace boot
