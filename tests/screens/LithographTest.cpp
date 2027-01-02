// screens_test's lithograph (src/screens/Lithograph) on hand-made data: each of its frames (what shows,
// the palette's levels, what the room is told, the H-int line, the counters), what it returns with and
// the session's fades over it after that, with the game's values, other ones and lag.

#include "../collision/Check.h"
#include "LithographTest.h"
#include "TestHost.h"

#include "screens/Fade.h"
#include "screens/Lithograph.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
    using namespace screens;
    using screens_test::TestHost;

    uint16_t Loaded(int slot)
    {
        return static_cast<uint16_t>(slot == 0 ? 0 : 0x0200 + 2 * (slot % 7) + 0x20 * (slot % 5));
    }

    // The game's values, over empty pictures. loaded: the slots its palette loads
    ScreenData GameLithograph(int loaded = 16)
    {
        ScreenData data;
        data.fades = FadeRules{{6, 2, 0x39}, {6, 1, 0x3F}, 0x200, 0x200};
        Layout layout;
        layout.lithograph.frame_width = 320;
        layout.lithograph.frame_height = 224;
        layout.lithograph.pictures = {{"Lithograph", {120, 40}}};
        layout.lithograph.overlays = {{"Over", {1, 2}}};
        data.layout = layout;
        data.pictures["Lithograph"] = Picture();
        data.pictures["Over"] = Picture();
        ScreenData::Lithograph lithograph;
        for (int slot = 0; slot < loaded; ++slot)
        {
            lithograph.colours.push_back({slot, Loaded(slot)});
        }
        data.lithograph = lithograph;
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
        std::optional<Shown> shown; // None: the room shows
        RamPalette palette;
        bool same; // What its slots show is its own words and levels
        int held;
    };
    struct Ran
    {
        std::shared_ptr<const ScreenData> data;
        std::unique_ptr<Lithograph> lithograph;
        TestHost host;
        std::vector<Frame> frames;
    };

    bool ShowsItsWords(const Shown& shown, const RamPalette& palette)
    {
        bool same = true;
        for (int slot = 0; slot < PALETTE_SLOTS; ++slot)
        {
            const auto s = static_cast<std::size_t>(slot);
            same = same && shown.GetColour(slot) == palette.active[s] && shown.GetLevel(slot) == palette.level[s];
        }
        return same;
    }

    // From the call to the return. session: with the session's darkness over it as the room's fade puts it
    Ran Run(ScreenData data, bool session = true, const std::function<Lag(LagSite)>& lag = {})
    {
        Ran ran;
        ran.data = std::make_shared<const ScreenData>(std::move(data));
        ran.lithograph = std::make_unique<Lithograph>(ran.data, Entry());
        ran.host.random.SetSeed(9);
        if (lag)
        {
            ran.host.lag = lag;
        }
        while (ran.frames.size() < 1000)
        {
            const Wait wait = ran.lithograph->Step(ran.host);
            if (wait == Wait::DONE)
            {
                break;
            }
            if (session && !ran.host.room_levels.empty())
            {
                ran.lithograph->SetDarkness(ran.host.room_levels.back().level, false);
            }
            const Shown* shown = ran.lithograph->GetShown();
            const RamPalette& palette = ran.lithograph->GetPalette();
            ran.frames.push_back({wait, shown ? std::optional<Shown>(*shown) : std::nullopt, palette,
                                  !shown || ShowsItsWords(*shown, palette), ran.host.vints_held});
            ran.host.Frame(wait);
        }
        return ran;
    }

    struct Expected
    {
        int room_fade = 21, black = 3, fade_in = 21; // (black: two waits, a frame of the tiles' work)
        int step_frames = 3;            // of the fades
        std::vector<int> down{1, 2, 3, 4, 5, 6, 7};
        int colours = 58;               // they cover
        int loaded = 16;
        bool session = true;
    };

    void CheckFrames(Ran& ran, const Expected& e, const std::string& name)
    {
        const int up = e.room_fade, lit = e.room_fade + e.black, total = lit + e.fade_in;
        CHECK_EQ(static_cast<int>(ran.frames.size()), total);
        const Picture* picture = &ran.data->pictures.at("Lithograph");
        const Picture* over = &ran.data->pictures.at("Over");
        const RamPalette entry = Entry();
        for (int i = 0; i < static_cast<int>(ran.frames.size()); ++i)
        {
            const Frame& f = ran.frames[static_cast<std::size_t>(i)];
            const std::string where = name + ", frame " + std::to_string(i);
            CHECK_MSG(f.shown.has_value() == (i >= up), where + ": the room shows until it has faded");
            CHECK_MSG(f.same, where + ": what the slots show");
            const int level = i < up    ? e.down[static_cast<std::size_t>(i / e.step_frames)]
                              : i < lit ? e.down.back()
                                        : e.down[e.down.size() - 1 - static_cast<std::size_t>((i - lit) / e.step_frames)] - e.down.front();
            bool levels = true, base = true, words = true;
            for (int slot = 0; slot < PALETTE_SLOTS; ++slot)
            {
                const auto s = static_cast<std::size_t>(slot);
                const bool covered = slot < e.colours;
                const uint16_t colour = i >= lit && slot < e.loaded ? Loaded(slot) : entry.base[s];
                levels = levels && f.palette.level[s] == (covered ? level : 0);
                base = base && f.palette.base[s] == colour;
                words = words && f.palette.active[s] == (covered ? ShadeWord(colour, level) : entry.active[s]);
            }
            CHECK_MSG(levels, where + ": the fade's level");
            CHECK_MSG(base, where + ": the base palette");
            CHECK_MSG(words, where + ": the palette");
            if (f.shown)
            {
                const Shown& s = *f.shown;
                CHECK_MSG(s.frame_width == 320 && s.frame_height == 224 && s.sprites.empty() && s.pictures.size() == 1 && s.overlays.size() == 1 &&
                              s.palette == &ran.lithograph->GetPalette() && s.session_shade.has_value() == e.session,
                          where + ": its frame");
                CHECK_MSG(s.pictures.size() == 1 && s.pictures[0] == (Placed{picture, 0, 120, 40}), where + ": the picture");
                CHECK_MSG(s.overlays.size() == 1 && s.overlays[0] == (Placed{over, 0, 1, 2}), where + ": the overlay");
                CHECK_MSG(s.black == (f.wait == Wait::MASKED), where + ": masked frames are black");
            }
        }
    }

    // What it asks of its owner; first_lit: the VBlank the fade in begins at
    void CheckHost(const Ran& ran, const std::string& name, long first_lit, long vblanks)
    {
        const TestHost& host = ran.host;
        std::vector<TestHost::RoomLevel> levels;
        for (int step = 0; step < 7; ++step)
        {
            levels.push_back({3L * step, FadeDir::TO_BLACK, step + 1});
        }
        for (int step = 0; step < 7; ++step)
        {
            levels.push_back({first_lit + 3L * step, FadeDir::FROM_BLACK, 6 - step});
        }
        CHECK_MSG(host.room_levels == levels, name + ": the room's fades");
        CHECK_MSG(host.blanks == (std::vector<TestHost::Blanked>{{21, true}, {first_lit, false}}), name + ": the H-int line");
        CHECK_MSG(host.reads.empty() && host.sounds.empty(), name + ": no pad read, no sound");
        CHECK_EQ(host.frame, vblanks);
        CHECK_EQ(host.random.GetSeed(), 9 + vblanks); // No random number drawn
    }

    void TestGame()
    {
        Ran ran = Run(GameLithograph());
        CheckFrames(ran, {}, "the lithograph");
        CheckHost(ran, "the lithograph", 24, 45);
        CHECK_EQ(ran.host.waits, 44);

        // It stays over, and up
        const RamPalette left = ran.lithograph->GetPalette();
        CHECK(ran.lithograph->Step(ran.host) == Wait::DONE && ran.lithograph->Step(ran.host) == Wait::DONE);
        const Shown* shown = ran.lithograph->GetShown();
        CHECK(shown != nullptr && ran.lithograph->GetPalette() == left && ran.host.room_levels.size() == 14);
        if (shown == nullptr)
        {
            return;
        }
        CHECK(shown->pictures.size() == 1 && shown->pictures[0].picture == &ran.data->pictures.at("Lithograph") && !shown->black);
        CHECK_EQ(shown->GetColour(9), Loaded(9));

        // The cutscene's fades after it: the session's
        for (const int level : {0, 1, 4, 7, 3, -2})
        {
            for (const bool whole : {false, true})
            {
                ran.lithograph->SetDarkness(level, whole);
                bool same = true;
                for (int slot = 0; slot < PALETTE_SLOTS; ++slot)
                {
                    const auto s = static_cast<std::size_t>(slot);
                    const bool covered = slot < 58 || whole || level < 0;
                    same = same && shown->GetColour(slot) == (covered ? ShadeWord(left.base[s], level) : left.active[s]) &&
                           shown->GetLevel(slot) == (covered ? level : 0);
                }
                CHECK_MSG(same, "the session's darkness " + std::to_string(level) + (whole ? ", whole" : ""));
            }
        }
        CHECK(ran.lithograph->GetPalette() == left);

        // With nobody to shade it, its own words
        Ran alone = Run(GameLithograph(), false);
        Expected own;
        own.session = false;
        CheckFrames(alone, own, "without the session's shade");
    }

    void TestLag()
    {
        // The tiles' frames have their VBlanks, the clear's are black and hold one
        const auto lag = [](Lag tiles, Lag fills) {
            return [=](LagSite site) { return site == LagSite::LITHO_TILES ? tiles : site == LagSite::LITHO_FILLS ? fills : Lag{40, false}; };
        };
        const auto waits = [](const Ran& ran, int from, int count) {
            std::vector<Wait> got;
            for (int i = from; i < from + count; ++i)
            {
                got.push_back(ran.frames.at(static_cast<std::size_t>(i)).wait);
            }
            return got;
        };
        Expected e;
        Ran tiles = Run(GameLithograph(), true, lag({2, false}, {0, true}));
        e.black = 4;
        CheckFrames(tiles, e, "the tiles' lag");
        CheckHost(tiles, "the tiles' lag", 25, 46);
        CHECK_EQ(tiles.host.waits, 44);
        CHECK(waits(tiles, 20, 5) == (std::vector<Wait>{Wait::VBLANK, Wait::LAG, Wait::LAG, Wait::VBLANK, Wait::VBLANK}));

        Ran fills = Run(GameLithograph(), true, lag({0, false}, {3, true}));
        e.black = 5;
        CheckFrames(fills, e, "the clear's lag");
        CheckHost(fills, "the clear's lag", 24, 45);
        CHECK_EQ(fills.host.waits, 44);
        CHECK(waits(fills, 20, 7) == (std::vector<Wait>{Wait::VBLANK, Wait::VBLANK, Wait::MASKED, Wait::MASKED, Wait::MASKED, Wait::VBLANK, Wait::VBLANK}));
        int held = 0;
        for (std::size_t i = 0; i < fills.frames.size(); ++i)
        {
            held += fills.frames[i].held;
            CHECK(fills.frames[i].held == 0 || i == 25);
        }
        CHECK_EQ(held, 1);

        Ran none = Run(GameLithograph(), true, lag({}, {0, true}));
        e.black = 2;
        CheckFrames(none, e, "no lag");
        CheckHost(none, "no lag", 23, 44);

        // The engine's own: one of the tiles, none held through the clear
        const Ran own = Run(GameLithograph(), true, LagAt);
        CHECK(waits(own, 20, 5) == (std::vector<Wait>{Wait::VBLANK, Wait::LAG, Wait::VBLANK, Wait::VBLANK, Wait::VBLANK}));
        int own_held = 0;
        for (const Frame& f : own.frames)
        {
            own_held += f.held + (f.wait == Wait::MASKED ? 1 : 0);
        }
        CHECK_EQ(own_held, 0);
        CHECK_EQ(own.host.frame, 45);
    }

    void TestOtherData()
    {
        ScreenData data = GameLithograph(40);
        data.fades = FadeRules{{2, 4, 0x1F}, {6, 1, 0x3F}, 0x400, 0x400};
        Ran ran = Run(std::move(data));
        Expected e;
        e.room_fade = e.fade_in = 15;
        e.step_frames = 5;
        e.down = {2, 4, 6};
        e.colours = 32;
        e.loaded = 40;
        CheckFrames(ran, e, "other data");

        // A source without it
        bool refused = false;
        ScreenData none = GameLithograph();
        none.lithograph.reset();
        try
        {
            const Lithograph lithograph(std::make_shared<const ScreenData>(none));
        }
        catch (const std::bad_optional_access&)
        {
            refused = true;
        }
        CHECK(refused);
    }
}

void TestLithograph()
{
    TestGame();
    TestLag();
    TestOtherData();
}
