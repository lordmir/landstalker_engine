#include "boot/TitleScreen.h"

#include <cstddef>
#include <utility>

namespace boot
{
using namespace screens;

namespace
{
    // g_Pal0's and g_Pal1's first slots: what the title's pictures show
    constexpr int PAL0 = 0;
    constexpr int PAL1 = LINE_SLOTS;
    constexpr int TITLE_SLOTS = 2 * LINE_SLOTS;

    constexpr uint8_t DONE_FLAG = 0xFF;
    constexpr uint8_t START = 0x80; // g_Controller1State's sign bit

    // ext.l of an effect's step counter
    int32_t Long(uint16_t word)
    {
        return static_cast<int16_t>(word);
    }
}

TitleScreen::TitleScreen(std::shared_ptr<const ScreenData> screens, RamPalette& palette)
    : data(std::move(screens)), startup(data->startup.value()), rules(startup.rules.title), palette(palette),
      shown(data->Show(data->layout.value().title)), fade(Fade::Black(data->fades.value(), FadeDir::TO_BLACK)),
      left(static_cast<uint16_t>(rules.start_wait))
{
    shown.palette = &palette;
}

void TitleScreen::Works(Phase then, ScreenHost& host, LagSite site)
{
    lag = SiteLag(host.LagAt(site));
    next = then;
    phase = Phase::LAG;
}

void TitleScreen::StartFadeOut(bool start)
{
    started = start;
    fade = Fade::Black(data->fades.value(), FadeDir::TO_BLACK);
    phase = Phase::FADE_OUT;
}

uint8_t TitleScreen::ReadPad(ScreenHost& host)
{
    return host.ReadPad(static_cast<uint8_t>(d6 >> 8));
}

Wait TitleScreen::Step(ScreenHost& host)
{
    while (true)
    {
        switch (phase)
        {
        // DisplayTitleScreen, with interrupts off
        case Phase::LOAD:
            palette.ClearBase(TITLE_SLOTS);
            palette.CopyBaseToActive();
            palette.ClearActive(TITLE_SLOTS);
            Works(Phase::FLUSH, host, LagSite::TITLE_LOAD);
            break;
        case Phase::LAG:
            if (const auto wait = lag.Step(host, shown))
            {
                return *wait;
            }
            phase = next;
            break;
        case Phase::FLUSH:
            d6 = static_cast<uint16_t>(rules.entry_d6);
            phase = Phase::SEQUENCE;
            return Wait::VBLANK;

        // RunTitleSequence
        case Phase::SEQUENCE:
            for (const uint16_t word : rules.music)
            {
                host.Sound(word);
            }
            // The words are black still; what has no slot shows from here on
            palette.CopyBaseToActive();
            phase = Phase::FRAME;
            break;
        case Phase::FRAME:
            locals.changed = false;
            if (ReadPad(host) != 0)
            {
                phase = Phase::FINISHED;
                break;
            }
            FadeText();
            if (locals.flash.IsDone() && !locals.revealed)
            {
                LoadLine(PAL0, startup.highlight_colours);
                LoadLine(PAL1, {});
                Works(Phase::REVEAL, host, LagSite::TITLE_SWAP);
                break;
            }
            phase = Phase::EFFECTS;
            break;
        case Phase::REVEAL:
            ShowFinished();
            locals.revealed = true;
            phase = Phase::EFFECTS;
            break;
        case Phase::EFFECTS:
            FadeLogo();
            Flash();
            RampOutline();
            FadeInYellow();
            FadeInBlue();
            if (locals.changed)
            {
                palette.CopyBaseToActive();
            }
            phase = Phase::FRAME_WAITED;
            return Wait::VBLANK;
        case Phase::FRAME_WAITED:
            ++locals.frame;
            phase = CountHold() ? Phase::FINISHED : Phase::FRAME;
            break;

        // Pressed while the effects are done but its time isn't up: as Start. Else the finished title
        case Phase::FINISHED:
            if (static_cast<int16_t>(locals.hold) > 0)
            {
                StartFadeOut(true);
                break;
            }
            Works(Phase::FINISHED_LOADS, host, LagSite::TITLE_SWAP);
            break;
        case Phase::FINISHED_LOADS:
            ShowFinished();
            LoadLine(PAL0, startup.final_colours);
            LoadLine(PAL1, startup.final_colours);
            palette.CopyBaseToActive();
            phase = Phase::WAIT_START;
            return Wait::VBLANK;

        // WaitForStartGame: nothing of start_buttons held (and the pad read again at once), then Start
        case Phase::WAIT_START:
            if (!released)
            {
                released = (ReadPad(host) & rules.start_buttons) == 0;
            }
            if (released && (ReadPad(host) & START) != 0)
            {
                StartFadeOut(true);
                break;
            }
            phase = Phase::START_WAITED;
            return Wait::VBLANK;
        case Phase::START_WAITED:
            if (left-- == 0)
            {
                StartFadeOut(false);
                break;
            }
            phase = Phase::WAIT_START;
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

// CopyTitleMapToPlaneA
void TitleScreen::ShowFinished()
{
    shown.pictures = data->Place(data->layout->title.after);
    d6 = 0xFFFF; // Its rows' dbf
}

// ---- The effects

bool TitleScreen::Runs(const Locals::Effect& effect, const Rules::Effect& rule) const
{
    return !effect.IsDone() && locals.frame > rule.after;
}

// FadeInBluePalette: the blue steps swept over the outline's colours, each colour a lag behind the one
// before, one step every divisor frames
void TitleScreen::FadeInBlue()
{
    if (!Runs(locals.blue, rules.blue))
    {
        return;
    }
    const int32_t last = static_cast<int32_t>(startup.blue_steps.size()) - 1;
    auto behind = static_cast<uint32_t>(Long(locals.blue.step)); // (Unsigned: a lag from the data may wrap it, as in d0)
    int slot = rules.blue.first;
    ClearCount();
    for (int colour = 0; colour <= rules.blue.colours; ++colour)
    {
        behind -= static_cast<uint32_t>(rules.blue_lag);
        const auto frames = static_cast<int32_t>(behind);
        if (frames < 0 || frames % rules.blue_divisor != 0)
        {
            continue; // (The next colour is then written to this one's slot)
        }
        int32_t step = frames / rules.blue_divisor;
        if (step > last)
        {
            step = last;
            CountArrival();
        }
        WriteBase(slot++, startup.blue_steps[static_cast<std::size_t>(step)]);
    }
    if (GetCount() >= rules.blue.done)
    {
        locals.blue.done = DONE_FLAG;
    }
    ++locals.blue.step;
}

void TitleScreen::FadeInYellow()
{
    if (!Runs(locals.yellow, rules.yellow))
    {
        return;
    }
    ClearCount();
    if ((locals.yellow.step & rules.yellow.mask) == 0)
    {
        for (int colour = 0; colour <= rules.yellow.colours; ++colour)
        {
            StepUp(rules.yellow.first + colour, startup.yellow_colours[static_cast<std::size_t>(colour)]);
        }
        if (GetCount() >= rules.yellow.done)
        {
            locals.yellow.done = DONE_FLAG;
        }
    }
    ++locals.yellow.step;
}

// HandlePaletteScroll: the lettering's outline, each colour a stagger behind the one before
void TitleScreen::RampOutline()
{
    if (!Runs(locals.ramp, rules.ramp))
    {
        return;
    }
    const auto [add, top] = rules.ramp_steps;
    auto behind = static_cast<uint32_t>(Long(locals.ramp.step)); // (As the blue's)
    int slot = rules.ramp.first;
    ClearCount();
    for (int colour = 0; colour <= rules.ramp.colours; ++colour)
    {
        behind -= static_cast<uint32_t>(rules.ramp_stagger);
        if (static_cast<int32_t>(behind) < 0)
        {
            continue;
        }
        behind &= 0xFFFF0000 | static_cast<uint32_t>(rules.ramp_stagger_mask); // andi.w
        auto word = static_cast<uint16_t>(palette.base[static_cast<std::size_t>(slot)] + add);
        if (word >= top)
        {
            word = top;
            CountArrival();
            locals.ramp.done = GetCount();
        }
        WriteBase(slot++, word);
    }
    const uint8_t arrived = GetCount();
    d6 = static_cast<uint16_t>(-static_cast<int8_t>(locals.ramp.done)); // ext.w, neg.w
    if (arrived >= rules.ramp.done)
    {
        locals.ramp.done = DONE_FLAG;
    }
    ++locals.ramp.step;
}

// HandlePaletteScroll2: each line up to one colour
void TitleScreen::Flash()
{
    if (!Runs(locals.flash, rules.flash))
    {
        return;
    }
    d6 = 0;
    if ((locals.flash.step & rules.flash.mask) == 0)
    {
        for (std::size_t line = 0; line < rules.flash_firsts.size(); ++line)
        {
            for (int colour = 0; colour <= rules.flash.colours; ++colour)
            {
                StepUp(rules.flash_firsts[line] + colour, rules.flash_targets[line]);
            }
        }
        if (GetCount() >= rules.flash.done)
        {
            locals.flash.done = DONE_FLAG;
        }
    }
    ++locals.flash.step;
}

// FadePal0ToTitle3: down from the highlight
void TitleScreen::FadeLogo()
{
    if (!Runs(locals.logo_fade, rules.logo_fade))
    {
        return;
    }
    d6 = 0;
    if ((locals.logo_fade.step & rules.logo_fade.mask) == 0)
    {
        for (int colour = 0; colour <= rules.logo_fade.colours; ++colour)
        {
            FadeTo(rules.logo_fade.first + colour, &TitleScreen::StepDown);
        }
        if (GetCount() >= rules.logo_fade.done)
        {
            locals.logo_fade.done = DONE_FLAG;
        }
    }
    ++locals.logo_fade.step;
}

// FadePal1ToTitle3: up from black
void TitleScreen::FadeText()
{
    if (!Runs(locals.text_fade, rules.text_fade))
    {
        return;
    }
    ClearCount();
    if ((locals.text_fade.step & rules.text_fade.mask) == 0)
    {
        for (int colour = 0; colour <= rules.text_fade.colours; ++colour)
        {
            FadeTo(rules.text_fade.first + colour, &TitleScreen::StepUp);
        }
        if (GetCount() >= rules.text_fade.done)
        {
            locals.text_fade.done = DONE_FLAG;
        }
    }
    ++locals.text_fade.step;
}

// _idleCheck: true once the hold is over. The text's fade isn't waited for.
bool TitleScreen::CountHold()
{
    const Locals& l = locals;
    if (!l.blue.IsDone() || !l.ramp.IsDone() || !l.yellow.IsDone() || !l.flash.IsDone() || !l.logo_fade.IsDone() || !l.revealed)
    {
        return false;
    }
    ++locals.hold;
    if (locals.hold <= rules.hold)
    {
        return false;
    }
    locals.hold = 0xFFFF;
    return true;
}

// ---- Colours

// clr.b d6
void TitleScreen::ClearCount()
{
    d6 &= 0xFF00;
}

// addq.b #1,d6
void TitleScreen::CountArrival()
{
    d6 = static_cast<uint16_t>((d6 & 0xFF00) | ((d6 + 1) & 0xFF));
}

void TitleScreen::WriteBase(int slot, uint16_t colour)
{
    palette.base[static_cast<std::size_t>(slot)] = colour;
    locals.changed = true;
}

// A step to the finished title's colour of the slot, which both lines end at
void TitleScreen::FadeTo(int slot, void (TitleScreen::*step)(int, uint16_t))
{
    (this->*step)(slot, startup.final_colours[static_cast<std::size_t>(slot % LINE_SLOTS)]);
}

// StepPaletteColourUp: each channel a step up, or at the target's once it would pass it
void TitleScreen::StepUp(int slot, uint16_t target)
{
    const uint16_t colour = palette.base[static_cast<std::size_t>(slot)];
    uint16_t stepped = 0;
    for (const int shift : {0, 4, 8})
    {
        const auto mask = static_cast<uint16_t>(rules.step_mask << shift);
        const auto goal = static_cast<uint16_t>(target & mask);
        auto channel = static_cast<uint16_t>((colour & mask) + (rules.step_channel << shift));
        if (channel >= goal)
        {
            channel = goal;
            CountArrival();
        }
        stepped |= channel;
    }
    WriteBase(slot, stepped);
}

// StepPaletteColourDown: each channel a step down, or at the target's once it is there, past it or
// below 0
void TitleScreen::StepDown(int slot, uint16_t target)
{
    const uint16_t colour = palette.base[static_cast<std::size_t>(slot)];
    uint16_t stepped = 0;
    for (const int shift : {0, 4, 8})
    {
        const auto mask = static_cast<uint16_t>(rules.step_mask << shift);
        const auto goal = static_cast<uint16_t>(target & mask);
        auto channel = static_cast<uint16_t>((colour & mask) - (rules.step_channel << shift));
        if (static_cast<int16_t>(channel) < 0 || channel <= goal)
        {
            channel = goal;
            CountArrival();
        }
        stepped |= channel;
    }
    WriteBase(slot, stepped);
}

void TitleScreen::LoadLine(int line, const std::array<uint16_t, LINE_SLOTS>& colours)
{
    for (std::size_t i = 0; i < colours.size(); ++i)
    {
        WriteBase(line + static_cast<int>(i), colours[i]);
    }
}

} // namespace boot
