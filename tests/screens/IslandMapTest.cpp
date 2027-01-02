// screens_test's island map (src/screens/IslandMap, IslandMapLabel) on hand-made data:
// - the four modes' frames from first to last: their length, what shows and when, the dots waypoint by
//   waypoint, Friday's orbit against its formula, the name's blink, the fades' levels, the pad reads and
//   the d6 they add by, the random number, what is left in the palette;
// - a map with other values than the game's: more of it, further out, other modes, lag;
// - the label: its glyphs, outline, origin and width.

#include "../RetailSine.h"
#include "../collision/Check.h"
#include "IslandMapTest.h"
#include "TestHost.h"

#include "TextFont.h"
#include "screens/IslandMap.h"
#include "screens/IslandMapLabel.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace screens;
    using screens_test::TestHost;
    using Mode = IslandMapRules::Mode;

    constexpr int ROOM = 701; // At location 3

    // The game's values, over empty pictures
    ScreenData GameMap()
    {
        ScreenData data;
        data.fades = FadeRules{{6, 2, 0x39}, {6, 1, 0x3F}, 0x200, 0x200};
        Layout layout;
        layout.islandmap.frame_width = 320;
        layout.islandmap.frame_height = 224;
        layout.islandmap.pictures = {{"Map", {0, 24}}};
        layout.islandmap.overlays = {{"Over", {1, 2}}};
        layout.islandmap.dots = "Dots";
        layout.islandmap.friday = "Friday";
        data.layout = layout;
        for (const char* name : {"Map", "Over", "Dots", "Friday"})
        {
            data.pictures[name] = Picture();
        }
        ScreenData::IslandMap map;
        map.sine = RetailSine();
        for (int slot = 0; slot < 48; ++slot)
        {
            map.colours.push_back({slot, static_cast<uint16_t>(0x0222 + 2 * (slot % 7) + 0x20 * (slot % 5))});
        }
        IslandMapRules& r = map.rules;
        r.locations = {{598, 0x54, 0}, {608, 0x55, 1}, {623, 0x56, 2}, {ROOM, 0x57, 3}, {719, 0x58, 4}, {729, 0x59, 5}};
        r.other = {0, 0x42, -1};
        r.friday_coords = {{248, 72}, {280, 112}, {232, 144}, {168, 104}, {72, 128}, {64, 64}};
        r.label_coords = {{264, 88}, {256, 124}, {240, 176}, {144, 88}, {64, 116}, {48, 90}};
        r.before_coords = {244, -11};
        r.loading = {{0, 0, 0, 0, 0, 0}, 0};
        r.modes = {Mode::ROUTE, Mode::ROUTE_REST, Mode::STILL, Mode::FLIGHT};
        r.black_longs = 15;
        r.fade_colours = 57;
        r.route = {{0, 16},
                   {{0, 4}, {1, 6}, {2, 8}, {3, 20}},
                   {{172, 123}, {180, 131}, {186, 140}, {187, 153}, {180, 163}, {171, 171}, {157, 173}, {144, 173}, {127, 171}, {115, 166},
                    {102, 161}, {83, 155}, {70, 147}, {59, 139}},
                   7, 35};
        r.flight = {28, 200, 256, 4, {9, 20}, 8, {2, 4}, 3, 31, 2, 2, 63, 48, 64};
        r.label = {1, 1, 15};
        data.islandmap = map;
        return data;
    }

    RamPalette Entry()
    {
        RamPalette p;
        for (int slot = 0; slot < PALETTE_SLOTS; ++slot)
        {
            p.base[static_cast<std::size_t>(slot)] = static_cast<uint16_t>(0x0888 + 2 * (slot % 3));
            p.Write(slot, 0x0EEE);
        }
        return p;
    }

    struct Frame
    {
        Wait wait;
        bool up; // The map shows, not the room
        Shown shown;
        RamPalette palette;
        IslandMap::Locals locals;
        bool blanked;
    };
    struct Ran
    {
        std::shared_ptr<const ScreenData> data;
        std::unique_ptr<IslandMap> map;
        TestHost host;
        std::vector<Frame> frames;
        const Picture* Find(const char* name) const { return &data->pictures.at(name); }
        int Count(Wait wait) const
        {
            return static_cast<int>(std::count_if(frames.begin(), frames.end(), [&](const Frame& f) { return f.wait == wait; }));
        }
    };
    using Pad = std::function<uint8_t(long)>;

    // From the call to the return, or to most frames
    Ran Run(ScreenData data, int mode, int room, const Pad& pad = {}, uint16_t seed = 0, bool label = true, long most = 20000,
            const std::function<Lag(LagSite)>& lag = {})
    {
        Ran ran;
        ran.data = std::make_shared<const ScreenData>(std::move(data));
        Picture name;
        name.width = 30;
        ran.map = std::make_unique<IslandMap>(ran.data, mode, room, label ? std::optional<Picture>(name) : std::nullopt, Entry());
        ran.host.random.SetSeed(seed);
        ran.host.pad = pad ? pad : Pad([](long) { return uint8_t{0}; });
        if (lag)
        {
            ran.host.lag = lag;
        }
        while (static_cast<long>(ran.frames.size()) < most)
        {
            const Wait wait = ran.map->Step(ran.host);
            if (wait == Wait::DONE)
            {
                break;
            }
            const Shown* shown = ran.map->GetShown();
            ran.frames.push_back({wait, shown != nullptr, shown ? *shown : Shown(), ran.map->GetPalette(), ran.map->GetLocals(), ran.host.blanked});
            ran.host.Frame(wait);
        }
        return ran;
    }

    bool Is(const Placed& p, const Picture* picture, int frame, int x, int y, Role role, int index = 0)
    {
        return p.picture == picture && p.frame == frame && p.x == x && p.y == y && p.role == role && p.index == index;
    }

    constexpr int ROOM_FADE = 21, LOADS = 7, FADE = 21;
    constexpr int PROLOGUE = ROOM_FADE + LOADS;

    // What every mode does: the room's fade, the black map, and what it returns with
    void CheckEnds(Ran& ran, const std::string& name)
    {
        CHECK_MSG(ran.map->Step(ran.host) == Wait::DONE, name + ": it stays over");
        std::vector<TestHost::RoomLevel> room;
        for (int step = 0; step < 7; ++step)
        {
            room.push_back({3L * step, FadeDir::TO_BLACK, step + 1});
        }
        CHECK_MSG(ran.host.room_levels == room, name + ": the room's fade");
        CHECK_MSG(!ran.host.blanks.empty() && ran.host.blanks.front() == (TestHost::Blanked{ROOM_FADE, true}), name + ": the line parked");
        bool up = true, black = true, lists = true;
        for (int i = 0; i < PROLOGUE; ++i)
        {
            const Frame& f = ran.frames[static_cast<std::size_t>(i)];
            up = up && f.up == (i >= ROOM_FADE);
            black = black && (i < ROOM_FADE || (f.palette.level[0] == 7 && f.palette.level[57] == 7 && f.palette.active[40] == 0));
        }
        for (std::size_t i = ROOM_FADE; i + 1 < ran.frames.size(); ++i)
        {
            const Shown& s = ran.frames[i].shown;
            lists = lists && s.frame_width == 320 && s.frame_height == 224 && !s.black && !s.session_shade && s.palette == &ran.map->GetPalette() &&
                    s.pictures.size() == 1 && Is(s.pictures[0], ran.Find("Map"), 0, 0, 24, Role::NONE) && s.overlays.size() == 1 &&
                    Is(s.overlays[0], ran.Find("Over"), 0, 1, 2, Role::NONE);
        }
        CHECK_MSG(up, name + ": the room shows until it has faded");
        CHECK_MSG(black, name + ": black while it loads");
        CHECK_MSG(lists, name + ": the layout's pictures");

        const Shown& last = ran.frames.back().shown;
        CHECK_MSG(last.pictures.empty() && last.sprites.empty() && last.overlays.empty() && last.frame_width == 320, name + ": nothing shows at the end");
        const RamPalette entry = Entry();
        const RamPalette& left = ran.map->GetPalette();
        CHECK_MSG(left.base == entry.base, name + ": the base palette is back");
        bool clear = true;
        for (std::size_t slot = 0; slot < 64; ++slot)
        {
            clear = clear && left.active[slot] == (slot < 58 ? 0 : entry.base[slot]) && left.level[slot] == (slot < 58 ? 7 : 0);
        }
        CHECK_MSG(clear, name + ": black but the status bar's colours");
        CHECK_MSG(ran.frames.back().palette.base[57] == 0 && ran.frames.back().palette.base[58] == entry.base[58], name + ": the base cleared for a frame");
        CHECK_MSG(ran.host.sounds.empty() && ran.host.vints_held == 0, name + ": no sound");
    }

    // ---- The route

    // The dots in each loop frame. Waypoint `from` starts in loop frame `first`, with every one before it
    // done; each takes 42 frames, 5, 7, 9 and 21 of its dot's four
    void CheckDots(const Ran& ran, const std::string& name, int start, int loop, int from, int first)
    {
        constexpr int DOT = 42;
        const auto& route = ran.data->islandmap->rules.route;
        const int count = static_cast<int>(route.waypoints.size());
        for (int n = 1; n <= loop; ++n)
        {
            int growing = from - 1, age = DOT - 1;
            if (n >= first)
            {
                growing = std::min(from + (n - first) / DOT, count - 1);
                age = n - first < (count - from) * DOT ? (n - first) % DOT : DOT - 1;
            }
            const int frame = age < 5 ? 0 : age < 12 ? 1 : age < 21 ? 2 : 3;
            const auto& sprites = ran.frames[static_cast<std::size_t>(start + n - 1)].shown.sprites;
            bool same = static_cast<int>(sprites.size()) == growing + 1;
            for (int w = 0; same && w <= growing; ++w)
            {
                const Point at = route.waypoints[static_cast<std::size_t>(w)];
                const Placed& dot = sprites[static_cast<std::size_t>(w)];
                same = Is(dot, ran.Find("Dots"), w < growing ? 3 : frame, at.x, at.y + 16, Role::DOT, w) && !dot.hidden;
            }
            CHECK_MSG(same, name + ": the dots in loop frame " + std::to_string(n));
        }
    }

    void TestRoute()
    {
        for (const int mode : {0, 1})
        {
            const std::string name = "mode " + std::to_string(mode);
            const int loop = mode == 0 ? 295 : 231;
            Ran ran = Run(GameMap(), mode, ROOM, [](long) { return uint8_t{0xFF}; }, 5);
            CHECK_EQ(ran.Count(Wait::VBLANK), mode == 0 ? 366 : 302);
            CHECK_EQ(static_cast<int>(ran.frames.size()), PROLOGUE + FADE + loop + FADE + 1);
            CheckEnds(ran, name);
            CHECK_MSG(ran.host.reads.empty(), name + ": the pad isn't read");
            CHECK_EQ(ran.host.random.GetSeed(), 5 + PROLOGUE + FADE + loop + FADE + 1);
            CHECK_MSG(ran.host.blanks == (std::vector<TestHost::Blanked>{{21, true}, {28, false}, {28 + FADE + loop + FADE, true}}), name + ": the line");
            CheckDots(ran, name, PROLOGUE + FADE, loop, mode == 0 ? 0 : 9, mode == 0 ? 1 : 21);

            // The dots planted show as it fades in, and the last stay as it fades out
            const Frame& first = ran.frames[PROLOGUE];
            CHECK_EQ(first.shown.sprites.size(), mode == 0 ? 0u : 9u);
            CHECK_EQ(ran.frames[ran.frames.size() - 2].shown.sprites.size(), mode == 0 ? 8u : 14u);
            CHECK_EQ(first.palette.level[0], 6);
            CHECK_EQ(first.palette.level[57], 6);
            CHECK_EQ(first.palette.level[58], 0);
            const RamPalette& lit = ran.frames[PROLOGUE + FADE].palette;
            CHECK(lit.active == lit.base && lit.base[47] == ran.data->islandmap->colours[47].colour && lit.base[48] == Entry().base[48]);

            // At the route's end the waypoint is back at the first, with no dot of its own (C48)
            const IslandMap::Locals& end = ran.map->GetLocals();
            CHECK_EQ(end.done, mode == 1);
            CHECK_EQ(end.waypoint, mode == 0 ? 7 : 0);
            CHECK_EQ(end.dot_frame, mode == 0 ? 1 : 0);
        }
    }

    // ---- Still

    void TestStill()
    {
        struct Case
        {
            int held, idle; // Frames a button is still held once it has faded in, and frames until a press
        };
        for (const Case c : {Case{0, 1}, Case{0, 9}, Case{4, 1}, Case{5, 60}})
        {
            const std::string name = "mode 2, held " + std::to_string(c.held) + ", idle " + std::to_string(c.idle);
            constexpr long LIT = PROLOGUE + FADE;
            // (A direction is a press too)
            Ran ran = Run(GameMap(), 2, ROOM, [&](long frame) { return static_cast<uint8_t>(frame < LIT + c.held || frame >= LIT + c.held + c.idle); });
            CHECK_EQ(static_cast<int>(ran.frames.size()), 71 + c.held + c.idle);
            CheckEnds(ran, name);
            // A read a frame, and two in the one it is let go in
            std::vector<TestHost::Read> reads;
            for (int i = 0; i <= c.held; ++i)
            {
                reads.push_back({LIT + i, 0xFF});
            }
            for (int i = 0; i <= c.idle; ++i)
            {
                reads.push_back({LIT + c.held + i, 0xFF});
            }
            CHECK_MSG(ran.host.reads == reads, name + ": its reads");
            CHECK_MSG(ran.frames[LIT].shown.sprites.empty(), name + ": no sprites");
        }
    }

    // ---- The flight

    // The radius in loop frame i, pressed in frame p (0: never)
    int Radius(int i, int p)
    {
        static const int SHRUNK[] = {16, 14, 12, 10};
        if (p != 0 && i >= p)
        {
            return Radius(p - 1, 0) + 4 * (i - p + 1);
        }
        return i <= 45 ? 200 - 4 * i : i <= 49 ? SHRUNK[i - 46] : 8;
    }

    // N loop frames, pressed in frame p
    int LoopFrames(int p)
    {
        int k = 0; // Frames after p until the radius is back
        while (Radius(p + k, p) < 200)
        {
            ++k;
        }
        return p + std::max(27, k);
    }

    Pad PressIn(int p) { return [p](long frame) { return frame == PROLOGUE + p - 1 ? uint8_t{0x10} : uint8_t{0}; }; }

    void CheckFlight(const Ran& ran, const std::string& name, int press, int loop, Point centre, std::optional<Point> label, uint16_t seed)
    {
        // The start's number, after the prologue's VBlanks and the first read
        GameRandom random(seed);
        for (int i = 0; i < PROLOGUE; ++i)
        {
            random.OnVBlank();
        }
        random.Add(ControllerEntropy::Add(0, ran.host.pad(PROLOGUE), 0));
        const int start = random.Next(0x100);
        const SineTable sine = RetailSine();
        for (int i = 1; i <= loop; ++i)
        {
            const std::string where = name + ", loop frame " + std::to_string(i);
            const Frame& f = ran.frames[static_cast<std::size_t>(PROLOGUE + i - 1)];
            const int angle = start + i - 1;
            const int radius = Radius(i, press);
            const double x = radius * sine.values[static_cast<std::size_t>((angle * 4 + 64) % 256)] / 256.0;
            const double y = radius / 2 * sine.values[static_cast<std::size_t>(angle * 4 % 256)] / 256.0;
            const auto& s = f.shown.sprites;
            CHECK_MSG(s.size() == (label ? 2u : 1u), where + ": its sprites");
            CHECK_MSG(!s.empty() && Is(s[0], ran.Find("Friday"), angle / 4 % 2, centre.x + static_cast<int>(std::floor(x)),
                                       centre.y + static_cast<int>(std::floor(y)), Role::FRIDAY) && !s[0].hidden, where + ": Friday");
            CHECK_MSG(!label || (s.size() == 2 && s[1].picture != nullptr && s[1].picture->width == 30 &&
                                 Is(s[1], s[1].picture, 0, label->x, label->y, Role::LABEL) && s[1].hidden == (angle % 64 >= 48)), where + ": the name");
            // The map's 32 colours from black in 7 steps, 4 frames each, and back from the press; Friday's as they are
            const int level = press != 0 && i >= press ? std::min((i - press + 1) / 4, 7) : 7 - std::min(i / 4, 7);
            CHECK_MSG(f.palette.level[0] == level && f.palette.level[31] == level && f.palette.level[32] == 0 && f.palette.active[47] == f.palette.base[47],
                      where + ": the fade's level");
        }
    }

    void TestFlight()
    {
        uint16_t seed = 77;
        for (const int p : {29, 30, 45, 46, 47, 48, 49, 50, 51, 52, 90, 400})
        {
            const std::string name = "mode 3, pressed in " + std::to_string(p);
            Ran ran = Run(GameMap(), 3, ROOM, PressIn(p), seed);
            // (islandmap.md's table)
            const int k = p == 29 ? 27 : p <= 46 ? p - 2 : p == 47 ? 45 : p <= 49 ? 46 : 47;
            CHECK_EQ(LoopFrames(p), p + std::max(27, k));
            CHECK_EQ(static_cast<int>(ran.frames.size()), 29 + p + std::max(27, k));
            if (static_cast<int>(ran.frames.size()) == 29 + LoopFrames(p))
            {
                CheckFlight(ran, name, p, LoopFrames(p), {168, 104}, Point{144, 88}, seed);
            }
            CheckEnds(ran, name);
            CHECK_MSG(ran.host.blanks.size() == 1, name + ": the line stays parked");
            bool reads = ran.host.reads.size() == static_cast<std::size_t>(LoopFrames(p)) + 1;
            for (std::size_t i = 0; reads && i < ran.host.reads.size(); ++i)
            {
                reads = ran.host.reads[i] == (TestHost::Read{PROLOGUE + (i == 0 ? 0 : static_cast<long>(i) - 1), static_cast<uint8_t>(i == 0 ? 0 : 1)});
            }
            CHECK_MSG(reads, name + ": its reads");
            seed = static_cast<uint16_t>(seed * 31 + 1000);
        }

        // Nobody presses: round and round at 8
        Ran ran = Run(GameMap(), 3, ROOM, {}, 9, true, 1000);
        CHECK_EQ(static_cast<int>(ran.frames.size()), 1000);
        CheckFlight(ran, "mode 3, no press", 0, 1000 - PROLOGUE, {168, 104}, Point{144, 88}, 9);

        // A press before it has faded in is none; nor is a button held since before, until all are up
        const auto frames = [](const Pad& pad) { return static_cast<int>(Run(GameMap(), 3, ROOM, pad, 1, true, 3000).frames.size()); };
        CHECK_EQ(frames(PressIn(28)), 3000);
        CHECK_EQ(frames([](long frame) { return frame < 200 ? uint8_t{0x80} : uint8_t{0}; }), 3000);
        CHECK_EQ(frames([](long frame) { return frame < 200 ? uint8_t{0x80} : frame == 210 ? uint8_t{1} : uint8_t{0}; }), 29 + LoopFrames(210 - PROLOGUE + 1));
        // (The button changed without letting go)
        CHECK_EQ(frames([](long frame) { return frame < 200 ? uint8_t{0x80} : uint8_t{0x40}; }), 3000);
        // Pressed in the loop's frames before the fade is done, and held on: taken when it is
        CHECK_EQ(frames([](long frame) { return frame >= PROLOGUE + 5 ? uint8_t{2} : uint8_t{0}; }), 29 + LoopFrames(29));
        // Another press on the way out changes nothing
        CHECK_EQ(frames([](long frame) { return frame == PROLOGUE + 59 || frame == PROLOGUE + 70 ? uint8_t{2} : uint8_t{0}; }), 29 + LoopFrames(60));

        // A room the map doesn't know: round the point before the table, and no name
        ran = Run(GameMap(), 3, 1, PressIn(60), 3);
        CheckFlight(ran, "mode 3, nowhere", 60, LoopFrames(60), {244, -11}, std::nullopt, 3);
        CheckEnds(ran, "mode 3, nowhere");
        // The radius at a threshold isn't below it
        ScreenData at = GameMap();
        at.islandmap->rules.flight.thresholds = {12, 20};
        at.islandmap->rules.flight.floor = 5;
        ran = Run(at, 3, ROOM, {}, 3, true, PROLOGUE + 52);
        std::vector<int> radii;
        for (std::size_t i = PROLOGUE + 45 - 1; i < ran.frames.size(); ++i)
        {
            radii.push_back(ran.frames[i].locals.radius);
        }
        CHECK(radii == (std::vector<int>{20, 16, 14, 12, 10, 5, 5, 5}) || (std::printf("  from 45: %d %d %d %d %d %d\n", radii.at(0), radii.at(1), radii.at(2), radii.at(3), radii.at(4), radii.at(5)), false));
        // A name with nothing to draw
        ran = Run(GameMap(), 3, ROOM, PressIn(60), 3, false);
        CheckFlight(ran, "mode 3, no name", 60, LoopFrames(60), {168, 104}, std::nullopt, 3);
    }

    // ---- Other values

    void TestOthers()
    {
        // A bigger map: waypoints past a byte, at 0 and below, one more than the table holds; a seventh place
        ScreenData data = GameMap();
        IslandMapRules& r = data.islandmap->rules;
        r.modes = {Mode::FLIGHT, Mode::ROUTE, Mode::ROUTE, Mode::ROUTE_REST};
        r.route.frames = {{3, 0}, {1, 1}};
        r.route.waypoints = {{0, 400}, {1000, -7}, {0, 0}, {5, 5}};
        r.route.dot_offset = {-3, 2};
        r.route.stop_waypoint = 99;
        r.route.preplant = 2;
        r.locations.push_back({900, 0x60, 6});
        r.friday_coords.push_back({2000, -300});
        r.label_coords.push_back({-50, 999});
        r.loading.locations.push_back(0);
        r.black_longs = 1;
        r.fade_colours = 3;
        Ran ran = Run(data, 1, 900);
        // 4 waypoints of 1 + 2 frames, and the one that finds the end
        CHECK_EQ(static_cast<int>(ran.frames.size()), PROLOGUE + FADE + 13 + FADE + 1);
        const auto& dots = ran.frames[ran.frames.size() - 2].shown.sprites;
        CHECK(dots.size() == 4 && Is(dots[0], ran.Find("Dots"), 1, -3, 402, Role::DOT, 0) && Is(dots[1], ran.Find("Dots"), 1, 997, -5, Role::DOT, 1) &&
              Is(dots[2], ran.Find("Dots"), 1, -3, 2, Role::DOT, 2));
        CHECK(ran.map->GetPalette().active[3] == 0 && ran.map->GetPalette().active[4] != 0);
        ran = Run(data, 3, 900);
        // Three steps planted: two dots, the second in its first frame (and 1 + 3 + 3 + 1 + 1 frames to go)
        const Frame& planted = ran.frames[PROLOGUE];
        CHECK(planted.shown.sprites.size() == 2 && planted.shown.sprites[0].frame == 1 && planted.shown.sprites[1].frame == 3);
        CHECK_EQ(static_cast<int>(ran.frames.size()), PROLOGUE + FADE + 9 + FADE + 1);
        // More planted than there are: it goes on from the first again, and is done as soon as it shows
        r.route.preplant = 9;
        ran = Run(data, 3, 900);
        CHECK_EQ(static_cast<int>(ran.frames.size()), PROLOGUE + FADE + 1 + FADE + 1);
        CHECK(ran.frames[PROLOGUE].shown.sprites.size() == 4 && ran.frames[PROLOGUE].shown.sprites[0].frame == 3);

        r.flight = {6, 1000, 0x300, 8, {90, 400}, 50, {1, 7}, 1, 9, 3, 0, 7, 2, 0};
        ran = Run(data, 0, 900, {}, 8, true, 300);
        bool all = true;
        for (int i = 1; i <= 200; ++i)
        {
            const Frame& f = ran.frames[static_cast<std::size_t>(PROLOGUE + i - 1)];
            const int angle = f.locals.angle - 1;
            const int radius = i <= 86 ? 1000 - 7 * i : f.locals.radius;
            const int wave = RetailSine().values[static_cast<std::size_t>(angle * 8 % 256)];
            const auto along = [&](int r) { return static_cast<int>(std::floor(r * wave / 256.0)); };
            all = all && f.locals.radius == radius && f.shown.sprites.size() == 2 &&
                  Is(f.shown.sprites[0], ran.Find("Friday"), angle % 2, 2000 + along(radius), -300 + along(radius / 2), Role::FRIDAY) &&
                  f.shown.sprites[1].x == -50 && f.shown.sprites[1].y == 999 && f.shown.sprites[1].hidden == (angle % 8 >= 2) && f.palette.level[10] == 0 &&
                  f.palette.level[3] == (i >= 6 ? 4 : i >= 4 ? 5 : i >= 2 ? 6 : 7);
        }
        CHECK_MSG(all, "another flight");
        CHECK_EQ(ran.host.reads[1].h, 3);
        CHECK(ran.frames[PROLOGUE].palette.level[4] == 0); // black_longs 1: slots 0-3
    }

    void TestLag()
    {
        const auto lag = [](LagSite site) {
            return site == LagSite::MAP_PREPLANT ? Lag{2, false} : site == LagSite::MAP_EPILOGUE ? Lag{1, false} : Lag{};
        };
        // The loads' by place, from the data: ROOM's is the fourth
        ScreenData data = GameMap();
        data.islandmap->rules.loading = {{9, 8, 7, 3, 6, 5}, 4};
        const auto lagged = [](const Ran& ran) {
            std::vector<int> at;
            for (std::size_t i = 0; i < ran.frames.size(); ++i)
            {
                if (ran.frames[i].wait == Wait::LAG)
                {
                    at.push_back(static_cast<int>(i));
                }
            }
            return at;
        };
        const Ran rest = Run(data, 1, ROOM, {}, 0, true, 20000, lag);
        CHECK_EQ(static_cast<int>(rest.frames.size()), 302 + 6);
        CHECK(lagged(rest) == (std::vector<int>{22, 23, 24, 31, 32, 307}));
        CHECK_EQ(rest.host.waits, 302);
        CHECK_EQ(rest.host.random.GetSeed(), 308);
        CHECK_EQ(rest.frames[31].shown.sprites.size(), 9u);
        const Ran route = Run(data, 0, ROOM, {}, 0, true, 20000, lag);
        CHECK(lagged(route) == (std::vector<int>{22, 23, 24, 369}));
        // Each place's, and none's; the host has no say in it
        for (const auto& [room, frames] : std::vector<std::pair<int, int>>{{598, 9}, {608, 8}, {623, 7}, {719, 6}, {729, 5}, {1, 4}})
        {
            for (const int mode : {0, 3})
            {
                const Ran at = Run(data, mode, room, PressIn(60), 0, true, 20000, [](LagSite) { return Lag{}; });
                std::vector<int> expected;
                for (int i = 0; i < frames; ++i)
                {
                    expected.push_back(ROOM_FADE + 1 + i);
                }
                CHECK_MSG(lagged(at) == expected, "the loads at room " + std::to_string(room));
                CHECK_EQ(at.host.frame, at.host.waits + frames);
            }
        }
    }

    // ---- The label

    TextFont::Glyph Glyph(const std::vector<Point>& set)
    {
        TextFont::Glyph glyph;
        glyph.pixels.assign(16 * 15, 0);
        for (const Point& p : set)
        {
            glyph.pixels[static_cast<std::size_t>(p.y * 16 + p.x)] = 1;
        }
        return glyph;
    }

    void TestLabel()
    {
        // A: a tall stroke and a foot, 5 wide. i: one pixel. m: an accent, with a pixel below its rows. u:
        // printed as AA. w: past the 12 columns drawn. Space: 8
        TextFont font(16, 15);
        std::vector<Point> stroke;
        for (int y = 0; y < 15; ++y)
        {
            stroke.push_back({0, y});
        }
        stroke.push_back({4, 14});
        font.Set(U'A', Glyph(stroke));
        font.Set(U'i', Glyph({{2, 7}}));
        TextFont::Glyph mark = Glyph({{1, 0}, {3, 3}, {2, 4}});
        mark.overlay = true;
        font.Set(U'm', mark);
        TextFont::Glyph twice = Glyph({});
        twice.printed_as = U"AA";
        font.Set(U'u', twice);
        font.Set(U'w', Glyph({{11, 5}, {12, 5}}));
        TextFont::Glyph space = Glyph({});
        space.advance = 8;
        font.Set(U' ', space);

        const IslandMapRules::Label rules{1, 1, 15};
        struct Case
        {
            GameText text;
            std::vector<std::pair<char32_t, int>> glyphs; // Each and its column
        };
        std::vector<Case> cases{
            {TextFromUtf8("i"), {{U'i', 1}}},
            {TextFromUtf8("A"), {{U'A', 1}}},
            {TextFromUtf8("Ai"), {{U'A', 1}, {U'i', 8}}},          // A is 4 + 2 + 1 on
            {TextFromUtf8("imA"), {{U'i', 1}, {U'm', 6}, {U'A', 6}}}, // i 2 + 3; the accent over the next
            {TextFromUtf8("uA"), {{U'A', 1}, {U'A', 8}, {U'A', 15}}},
            {TextFromUtf8("wi"), {{U'w', 1}, {U'i', 15}}},
            {TextFromUtf8("i A"), {{U'i', 1}, {U'A', 14}}},
            {{TextChar::Char(U'i'), TextChar::Ctrl(TextChar::Control::BREAKING_SPACE), TextChar::Ctrl(TextChar::Control::BREAK_POINT), TextChar::Char(U'A')},
             {{U'i', 1}, {U'A', 14}}},
        };
        // Longer than any buffer of the game's
        Case big{TextFromUtf8(std::string(60, 'A')), {}};
        for (int i = 0; i < 60; ++i)
        {
            big.glyphs.push_back({U'A', 1 + 7 * i});
        }
        cases.push_back(big);
        for (std::size_t n = 0; n < cases.size(); ++n)
        {
            const std::string where = "label " + std::to_string(n);
            constexpr int W = 440, H = 24, AT = 4; // Column 0, row 0 at (AT, AT)
            std::vector<uint8_t> expected(static_cast<std::size_t>(W * H), TRANSPARENT);
            const auto at = [&](int x, int y) -> uint8_t& { return expected[static_cast<std::size_t>((y + AT) * W + x + AT)]; };
            int right = 0;
            for (const auto& [c, column] : cases[n].glyphs)
            {
                for (int y = 0; y < (c == U'm' ? 4 : 15); ++y)
                {
                    for (int x = 0; x < 12; ++x)
                    {
                        if (font.Find(c)->pixels[static_cast<std::size_t>(y * 16 + x)])
                        {
                            at(column + x, y) = 1;
                            right = std::max(right, column + x);
                        }
                    }
                }
            }
            const std::vector<uint8_t> glyphs = expected;
            for (int y = 1; y < H - 1; ++y)
            {
                for (int x = 1; x < W - 1; ++x)
                {
                    const auto i = static_cast<std::size_t>(y * W + x);
                    if (glyphs[i] != 1 && (glyphs[i - 1] == 1 || glyphs[i + 1] == 1 || glyphs[i - W] == 1 || glyphs[i + W] == 1))
                    {
                        expected[i] = 15;
                    }
                }
            }
            const auto label = DrawLabel(rules, font, cases[n].text);
            CHECK_MSG(label.has_value(), where);
            if (!label)
            {
                continue;
            }
            CHECK_MSG(label->colours == ImageColours::SLOTS && label->pixel_scale == 1 && !label->IsSheet() &&
                          label->slots.size() == static_cast<std::size_t>(label->width * label->height), where + ": a whole slot picture");
            CHECK_MSG(label->width - label->origin_x - 2 == right, where + ": as wide as the name, its outline too");
            // Put at (AT, AT) by its origin
            std::vector<uint8_t> drawn(static_cast<std::size_t>(W * H), TRANSPARENT);
            bool in = true;
            for (int y = 0; y < label->height; ++y)
            {
                for (int x = 0; x < label->width; ++x)
                {
                    const int to_x = x - label->origin_x + AT, to_y = y - label->origin_y + AT;
                    in = in && to_x >= 0 && to_x < W && to_y >= 0 && to_y < H;
                    if (in)
                    {
                        drawn[static_cast<std::size_t>(to_y * W + to_x)] = label->slots[static_cast<std::size_t>(y * label->width + x)];
                    }
                }
            }
            CHECK_MSG(in && drawn == expected, where + ": its glyphs and their outline");
        }
        // The outline of a glyph's first row is above the cursor's
        CHECK_EQ(DrawLabel(rules, font, TextFromUtf8("A"))->origin_y, 1);
        CHECK_EQ(DrawLabel(rules, font, TextFromUtf8("A"))->height, 17);

        const auto other = DrawLabel({6, 3, 40}, font, TextFromUtf8("i"));
        CHECK(other && other->origin_x == -7 && other->slots == (std::vector<uint8_t>{255, 40, 255, 40, 3, 40, 255, 40, 255}));
        CHECK(!DrawLabel(rules, font, TextFromUtf8("  ")) && !DrawLabel(rules, font, {}));
        bool refused = false;
        try
        {
            DrawLabel(rules, TextFont(8, 8), {});
        }
        catch (const std::runtime_error&)
        {
            refused = true;
        }
        CHECK(refused);

        const IslandMapRules map = GameMap().islandmap->rules;
        std::vector<int> asked;
        const auto name = [&asked](int id) {
            asked.push_back(id);
            return TextFromUtf8("iA");
        };
        const auto label = MakeIslandMapLabel(map, 719, font, name);
        CHECK(label && label->slots == DrawLabel(rules, font, TextFromUtf8("iA"))->slots && asked == std::vector<int>{0x58});
        CHECK(!MakeIslandMapLabel(map, 720, font, name) && asked.size() == 1);
    }
}

void TestIslandMap()
{
    TestRoute();
    TestStill();
    TestFlight();
    TestOthers();
    TestLag();
    TestLabel();
}
