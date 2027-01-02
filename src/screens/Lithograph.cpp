#include "screens/Lithograph.h"

#include <utility>

namespace screens
{

Lithograph::Lithograph(std::shared_ptr<const ScreenData> screens, const RamPalette& entry)
    : data(std::move(screens)), lithograph(data->lithograph.value()), fade_rules(data->fades.value()),
      fade(Fade::Darkness(fade_rules, FadeDir::TO_BLACK, true)), palette(entry), shown(data->Show(data->layout.value().lithograph))
{
    shown.palette = &palette;
}

Wait Lithograph::Step(ScreenHost& host)
{
    while (true)
    {
        switch (phase)
        {
        case Phase::ROOM_FADE:
            if (fade.Step(host, palette, d6))
            {
                return Wait::VBLANK;
            }
            up = true; // Black until the fade in
            lag = SiteLag(host.LagAt(LagSite::LITHO_TILES));
            phase = Phase::TILES;
            break;
        // LoadLithographTiles
        case Phase::TILES:
            if (const auto wait = lag.Step(host, shown))
            {
                return *wait;
            }
            lag = SiteLag(host.LagAt(LagSite::LITHO_FILLS));
            phase = Phase::CLEAR;
            return Wait::VBLANK;
        // LoadLithographTilemap: the planes and the sprites cleared with interrupts off, then the
        // scroll's wait
        case Phase::CLEAR:
            if (const auto wait = lag.Step(host, shown))
            {
                return *wait;
            }
            phase = Phase::PALETTE;
            return Wait::VBLANK;
        case Phase::PALETTE:
            palette.LoadBase(lithograph.colours);
            fade = Fade::Darkness(fade_rules, FadeDir::FROM_BLACK, true);
            phase = Phase::FADE_IN;
            break;
        case Phase::FADE_IN:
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

} // namespace screens
