#include "screens/IslandMap.h"

#include <cstddef>
#include <utility>

namespace screens
{

IslandMap::IslandMap(std::shared_ptr<const ScreenData> screens, int mode, int original_room, std::optional<Picture> label, const RamPalette& entry)
    : data(std::move(screens)), rules(data->islandmap.value().rules), fade_rules(data->fades.value()),
      mode(rules.modes[static_cast<std::size_t>(mode) % rules.modes.size()]), label(std::move(label)), palette(entry)
{
    locals.location = rules.Find(original_room).location;
}

// A fade loop from here, and the phase after it
void IslandMap::Fades(Phase then, FadeDir dir, bool room)
{
    fade = Fade::Darkness(fade_rules, dir, room);
    next = then;
    phase = Phase::FADE;
}

void IslandMap::Works(Phase then, Lag frames)
{
    lag = SiteLag(frames);
    next = then;
    phase = Phase::LAG;
}

Wait IslandMap::Step(ScreenHost& host)
{
    using Mode = IslandMapRules::Mode;
    while (true)
    {
        switch (phase)
        {
        case Phase::FADE:
            if (fade->Step(host, palette, d6))
            {
                return Wait::VBLANK;
            }
            phase = next;
            break;
        case Phase::LAG:
            if (const auto wait = lag.Step(host, shown))
            {
                return *wait;
            }
            phase = next;
            break;

        case Phase::SAVE:
            locals.saved_base = palette.base;
            Fades(Phase::SHOW, FadeDir::TO_BLACK, true);
            break;
        // The graphics' loads: a frame each, which the counters and Friday's step have; the pictures
        // are in memory already, and black until the setup
        case Phase::SHOW:
            shown = data->Show(data->layout.value().islandmap);
            shown.palette = &palette;
            up = true;
            phase = Phase::LABEL;
            return Wait::VBLANK; // The dots' tiles
        case Phase::LABEL:
            // The work is before each of the waits that follow, here all before the first: the screen is
            // black throughout, and nothing in them reads the pad or a random number
            Works(Phase::LOADS, {rules.GetLoading(locals.location), false});
            waits = 6; // Friday's tiles; the name's; the two images' tiles; their maps
            break;
        case Phase::LOADS:
            if (waits > 0)
            {
                --waits;
                return Wait::VBLANK;
            }
            phase = Phase::SETUP;
            break;
        case Phase::SETUP:
            d6 = 0; // (The scroll's fill)
            phase = Phase::PALETTE;
            if (mode == Mode::ROUTE_REST)
            {
                // _preplantRoute
                for (int step = 0; step <= rules.route.preplant; ++step)
                {
                    NextDotFrame();
                }
                Works(Phase::PALETTE, host.LagAt(LagSite::MAP_PREPLANT));
            }
            break;
        case Phase::PALETTE:
            palette.LoadBase(data->islandmap->colours);
            palette.CopyBaseToActive();
            palette.ClearActive(2 * (rules.black_longs + 1));
            switch (mode)
            {
            case Mode::ROUTE:
            case Mode::ROUTE_REST:
                Fades(Phase::ROUTE, FadeDir::FROM_BLACK);
                break;
            case Mode::STILL:
                Fades(Phase::HELD, FadeDir::FROM_BLACK);
                break;
            case Mode::FLIGHT:
                StartFlight(host);
                phase = Phase::FLIGHT;
                break;
            }
            break;

        // _modeBoatRoute
        case Phase::ROUTE:
            CountDownDot();
            phase = Phase::ROUTE_WAITED;
            return Wait::VBLANK;
        case Phase::ROUTE_WAITED:
            if (locals.waypoint == rules.route.stop_waypoint || locals.done)
            {
                Fades(Phase::EPILOGUE, FadeDir::TO_BLACK);
            }
            else
            {
                phase = Phase::ROUTE;
            }
            break;

        // _modeStill: WaitForNextButtonPress
        case Phase::HELD:
            if (host.ReadPad(High()) != 0)
            {
                return Wait::VBLANK;
            }
            phase = Phase::PRESS;
            break;
        case Phase::PRESS:
            if (host.ReadPad(High()) == 0)
            {
                return Wait::VBLANK;
            }
            Fades(Phase::EPILOGUE, FadeDir::TO_BLACK);
            break;

        // _modeFridayFlight
        case Phase::FLIGHT:
            Fly(host);
            phase = Phase::FLIGHT_WAITED;
            return Wait::VBLANK;
        case Phase::FLIGHT_WAITED:
            phase = locals.fades == FADES && locals.done ? Phase::EPILOGUE : Phase::FLIGHT;
            break;

        case Phase::EPILOGUE:
            shown.pictures.clear();
            shown.sprites.clear();
            shown.overlays.clear();
            palette.ClearBase(rules.fade_colours + 1);
            palette.CopyBaseToActive();
            palette.ClearActive(rules.fade_colours + 1);
            phase = Phase::RESTORE;
            return Wait::VBLANK;
        case Phase::RESTORE:
            palette.base = locals.saved_base;
            Works(Phase::DONE, host.LagAt(LagSite::MAP_EPILOGUE));
            break;
        case Phase::DONE:
            return Wait::DONE;
        }
    }
}

// ---- The route

// _dotCountdown
void IslandMap::CountDownDot()
{
    if (--locals.dot_delay < 0)
    {
        NextDotFrame();
    }
}

// _nextDotFrame: the waypoint's dot takes its next frame; after its last, the next waypoint's its first
void IslandMap::NextDotFrame()
{
    const auto& route = rules.route;
    if (locals.dot_frame == static_cast<int>(route.frames.size()))
    {
        locals.dot_frame = 0;
        AdvanceWaypoint();
        if (locals.done)
        {
            return;
        }
    }
    const auto waypoint = static_cast<std::size_t>(locals.waypoint);
    const auto& frame = route.frames[static_cast<std::size_t>(locals.dot_frame++)];
    locals.dot_delay = frame.wait;
    Placed dot;
    dot.picture = &data->pictures.at(data->layout->islandmap.dots);
    dot.frame = frame.frame;
    dot.x = route.waypoints[waypoint].x + route.dot_offset.x;
    dot.y = route.waypoints[waypoint].y + route.dot_offset.y;
    dot.role = Role::DOT;
    dot.index = locals.waypoint;
    // (Waypoints come in order, so a dot is the next of the list or there already)
    if (waypoint == shown.sprites.size())
    {
        shown.sprites.push_back(dot);
    }
    else
    {
        shown.sprites[waypoint] = dot;
    }
}

// _advanceWaypoint: past the last it is done, and back at the first
void IslandMap::AdvanceWaypoint()
{
    if (++locals.waypoint == static_cast<int>(rules.route.waypoints.size()))
    {
        locals.waypoint = 0;
        locals.done = true;
    }
}

// ---- The flight

void IslandMap::StartFlight(ScreenHost& host)
{
    brightness = Brightness::FromBlack(fade_rules, fade_rules.black.steps);
    locals.fades = FADING_IN;
    locals.counter = static_cast<uint16_t>(rules.flight.counter);
    locals.held = host.ReadPad(High());
    locals.radius = rules.flight.radius;
    locals.done = false;
    d6 = static_cast<uint16_t>(rules.flight.angle_range);
    locals.angle = static_cast<uint16_t>(host.Random(rules.flight.angle_range));
}

// _ffLoop's frame
void IslandMap::Fly(ScreenHost& host)
{
    if (ReadFreshPress(host) != 0)
    {
        StartExit();
    }
    StepRadius();
    PlaceFriday();
    ++locals.angle;
    StepFade(FADING_IN, FADED_IN);
    StepFade(FADING_OUT, FADED_OUT);
}

// _suppressHeldInputs: nothing until what was held at the start is let go
uint8_t IslandMap::ReadFreshPress(ScreenHost& host)
{
    const uint8_t pressed = host.ReadPad(High());
    if (pressed == 0)
    {
        locals.held = 0;
    }
    return locals.held != 0 ? uint8_t{0} : pressed;
}

// _ffStartExit: once it has faded in
void IslandMap::StartExit()
{
    if (locals.fades == (FADING_IN | FADED_IN))
    {
        locals.fades |= FADING_OUT;
        locals.counter = static_cast<uint16_t>(rules.flight.counter);
        brightness = Brightness::ToBlack(fade_rules);
    }
}

// _ffRadius
void IslandMap::StepRadius()
{
    const auto& flight = rules.flight;
    int& radius = locals.radius;
    if ((locals.fades & FADING_OUT) != 0)
    {
        radius += flight.exit_step;
        locals.done = locals.done || radius >= flight.radius;
    }
    else if (radius < flight.thresholds[0])
    {
        radius = flight.floor;
    }
    else
    {
        radius -= radius < flight.thresholds[1] ? flight.slows[0] : flight.slows[1];
    }
}

// _ffDrawSprites: Friday on an ellipse half as high as it is wide, and the name, which blinks.
// (The game's mulu takes a negative sine as unsigned, which puts her 256 lower where half the radius is
// odd: not done here.)
void IslandMap::PlaceFriday()
{
    const auto& flight = rules.flight;
    const SineTable& sine = data->islandmap->sine;
    const int turn = locals.angle << flight.angle_shift;
    const auto place = static_cast<std::size_t>(locals.location);
    const bool known = locals.location >= 0;
    const Point centre = known ? rules.friday_coords[place] : rules.before_coords;
    const auto along = [](int radius, int wave) { return static_cast<int>(int64_t{radius} * wave >> 8); };

    Placed friday;
    friday.picture = &data->pictures.at(data->layout->islandmap.friday);
    friday.frame = (locals.angle >> flight.wing_bit) & 1;
    friday.x = centre.x + along(locals.radius, sine.Sine(turn + flight.cos_offset));
    friday.y = centre.y + along(locals.radius >> 1, sine.Sine(turn));
    friday.role = Role::FRIDAY;
    shown.sprites = {friday};
    if (known && label)
    {
        Placed name;
        name.picture = &*label;
        name.x = rules.label_coords[place].x;
        name.y = rules.label_coords[place].y;
        name.hidden = (locals.angle & flight.blink_mask) >= flight.blink_at;
        name.role = Role::LABEL;
        shown.sprites.push_back(name);
    }
}

// _ffFadeIn, _ffFadeOut: a fade's frame, a step of it every few
void IslandMap::StepFade(FadeBits fading, FadeBits faded)
{
    if ((locals.fades & (fading | faded)) != fading)
    {
        return;
    }
    // _fadeTick
    --locals.counter;
    if ((locals.counter & rules.flight.fade_mask) == 0)
    {
        DarkenPalette(palette, brightness, rules.flight.fade_colours);
    }
    if (locals.counter == 0)
    {
        locals.fades |= faded;
    }
}

} // namespace screens
