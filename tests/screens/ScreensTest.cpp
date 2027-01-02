// screens_test: the static screens' engine side (src/screens) on hand-made data; needs no ROM or
// archive:
// - the model (Screen.h): the palette's words and levels after each kind of write, what a slot shows
//   and its level under the session's fade (58 slots or 64, darker or brighter), a layout's pictures
//   placed in order;
// - lag (ScreenLag.h, ScreenHost.h): the table, and a site's frames: the counters' frames, or black
//   ones and one held VBlank;
// - the fades (Fade.h): every frame's words against DarkenPalette as the 68000 runs it, written out
//   here from the asm, their lengths, d6, where the H-int line is parked and what the room is told,
//   with the game's values and others;
// - the island map and its label (IslandMapTest.cpp), the lithograph (LithographTest.cpp), the start-up
//   (src/boot: BootTest.cpp);
// - a fade on a colour without a slot (ShadeRgb) against Palette::Shade on every colour.

#include "../collision/Check.h"
#include "BootTest.h"
#include "IslandMapTest.h"
#include "LithographTest.h"
#include "TestHost.h"

#include "Palette.h"
#include "PaletteOps.h"
#include "screens/Fade.h"
#include "screens/Screen.h"
#include "screens/ScreenHost.h"
#include "screens/ScreenLag.h"
#include "screens/ScreenRules.h"

#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    using namespace screens;
    using screens_test::TestHost;

    FadeRules GameFades()
    {
        return {{6, 2, 0x39}, {6, 1, 0x3F}, 0x200, 0x200};
    }

    // ---- The model

    void TestPalette()
    {
        RamPalette p;
        for (std::size_t slot = 0; slot < 64; ++slot)
        {
            CHECK(p.base[slot] == 0 && p.active[slot] == 0 && p.level[slot] == 7);
        }
        // A load is the base's only; in order, the last of a slot's stays
        p.LoadBase({{0, 0x0EEE}, {63, 0x0246}, {5, 0x0111}, {5, 0x0222}});
        CHECK(p.base[0] == 0x0EEE && p.base[63] == 0x0246 && p.base[5] == 0x0222 && p.base[1] == 0);
        CHECK(p.active == (RamPalette().active) && p.level == RamPalette().level);

        p.CopyBaseToActive();
        CHECK(p.active == p.base && p.level == (std::array<int8_t, 64>{}));
        p.ClearActive(6);
        CHECK(p.active[0] == 0 && p.active[5] == 0 && p.active[63] == 0x0246 && p.base[0] == 0x0EEE);
        CHECK(p.level[0] == 7 && p.level[5] == 7 && p.level[6] == 0 && p.level[63] == 0);
        p.Write(5, 0x0468);
        CHECK(p.active[5] == 0x0468 && p.level[5] == 0 && p.level[4] == 7 && p.base[5] == 0x0222);
        p.ClearBase(1);
        CHECK(p.base[0] == 0 && p.base[5] == 0x0222 && p.base[63] == 0x0246);

        // A step of a fade: its level on its slots, the others as they were
        p.Write(40, 0x0ACE);
        p.ClearActive(1);
        Brightness brightness{0x600, 0x200};
        DarkenPalette(p, brightness, 5);
        CHECK(p.level[0] == 3 && p.level[5] == 3 && p.level[6] == 0 && p.level[40] == 0);
        CHECK(p.active[5] == 0 && p.active[40] == 0x0ACE && p.active[63] == 0x0246);
        CHECK(brightness == (Brightness{0x800, 0x200}));
    }

    void TestShown()
    {
        ScreenData data;
        for (const char* name : {"Map", "Far", "Near", "Vignette"})
        {
            data.pictures[name].width = 8;
        }
        Layout::Screen layout;
        layout.frame_width = 400;
        layout.frame_height = 300;
        layout.pictures = {{"Far", {1, -2}}, {"Map", {0, 24}}, {"Near", {-500, 900}}};
        layout.overlays = {{"Vignette", {3, 4}}, {"Map", {5, 6}}};
        const Shown shown = data.Show(layout);
        CHECK(shown.frame_width == 400 && shown.frame_height == 300 && !shown.black && shown.sprites.empty() && !shown.session_shade);
        const auto is = [&](const Placed& placed, const char* name, int x, int y) {
            return placed.picture == &data.pictures.at(name) && placed.x == x && placed.y == y && placed.frame == 0 && !placed.hidden &&
                   placed.role == Role::NONE;
        };
        CHECK(shown.pictures.size() == 3 && is(shown.pictures[0], "Far", 1, -2) && is(shown.pictures[1], "Map", 0, 24) &&
              is(shown.pictures[2], "Near", -500, 900));
        CHECK(shown.overlays.size() == 2 && is(shown.overlays[0], "Vignette", 3, 4) && is(shown.overlays[1], "Map", 5, 6));
        bool refused = false;
        try
        {
            data.Place({{"Missing", {0, 0}}});
        }
        catch (const std::out_of_range&)
        {
            refused = true;
        }
        CHECK(refused);

        // What a slot shows
        Shown screen;
        CHECK(screen.GetColour(3) == 0 && screen.GetLevel(3) == 7); // No palette
        RamPalette palette;
        for (int slot = 0; slot < 64; ++slot)
        {
            palette.base[static_cast<std::size_t>(slot)] = 0x0888;
            palette.Write(slot, 0x0246);
        }
        palette.level[9] = 5;
        screen.palette = &palette;
        CHECK(screen.GetColour(0) == 0x0246 && screen.GetColour(63) == 0x0246 && screen.GetLevel(0) == 0 && screen.GetLevel(9) == 5);
        // Under the session's: the base colours of the slots it covers, darker; the others as they are
        const FadeRules rules = GameFades();
        const auto covered = [&](int level, uint16_t colour) {
            int count = 0;
            while (count < 64 && screen.GetColour(count) == colour && screen.GetLevel(count) == level)
            {
                ++count;
            }
            for (int slot = count; slot < 64; ++slot)
            {
                CHECK(screen.GetColour(slot) == 0x0246 && screen.GetLevel(slot) == 0);
            }
            return count;
        };
        screen.session_shade = MakeSessionShade(rules, 2, false);
        CHECK_EQ(covered(2, 0x0444), 58);
        screen.session_shade = MakeSessionShade(rules, 2, true);
        CHECK_EQ(covered(2, 0x0444), 64);
        screen.session_shade = MakeSessionShade(rules, 7, false);
        CHECK_EQ(covered(7, 0x0000), 58);
        screen.session_shade = MakeSessionShade(rules, 0, false);
        CHECK_EQ(covered(0, 0x0888), 58);
        // White: a cutscene's, of every colour
        screen.session_shade = MakeSessionShade(rules, -2, false);
        CHECK_EQ(covered(-2, 0x0CCC), 64);
        screen.session_shade = MakeSessionShade(rules, -7, false);
        CHECK_EQ(covered(-7, 0x0EEE), 64);
        // The count is the data's
        FadeRules fewer = rules;
        fewer.darkness.colours = 9;
        screen.session_shade = MakeSessionShade(fewer, 1, false);
        CHECK_EQ(covered(1, 0x0666), 10);
    }

    // ---- Lag

    void TestLag()
    {
        for (int i = 0; i <= static_cast<int>(LagSite::RESET_ALL); ++i)
        {
            const auto site = static_cast<LagSite>(i);
            const bool load = site == LagSite::SEGA_LOAD || site == LagSite::CLIMAX_LOAD || site == LagSite::TITLE_LOAD;
            const bool held_none = site == LagSite::LITHO_FILLS || site == LagSite::RESET_ALL;
            const Lag expected = load ? Lag{1, true} : held_none ? Lag{0, true} : site == LagSite::LITHO_TILES ? Lag{1, false} : Lag{};
            CHECK_MSG(LagAt(site) == expected, "lag site " + std::to_string(i));
        }

        // Runs lag to its end: the waits it gives and whether the screen was black in each, then the
        // wait after it
        struct Ran
        {
            std::vector<std::pair<Wait, bool>> waits;
            std::vector<long> vblanks; // By the end of each frame, the one after the lag too
            bool black_after = false;
            bool operator==(const Ran&) const = default;
        };
        const auto run = [](Lag given) {
            TestHost host;
            Shown shown;
            SiteLag lag(given);
            Ran ran;
            while (const auto wait = lag.Step(host, shown))
            {
                ran.waits.push_back({*wait, shown.black});
                host.Frame(*wait);
                ran.vblanks.push_back(host.frame);
            }
            ran.black_after = shown.black;
            CHECK(!lag.Step(host, shown)); // It stays over, and holds no second VBlank
            host.Frame(Wait::VBLANK);
            ran.vblanks.push_back(host.frame);
            CHECK(host.waits == 1 && host.random.GetSeed() == host.frame);
            return ran;
        };
        CHECK(run({0, false}) == (Ran{{}, {1}, false}));
        CHECK(run({0, true}) == (Ran{{}, {1}, false}));
        CHECK(run({2, false}) == (Ran{{{Wait::LAG, false}, {Wait::LAG, false}}, {1, 2, 3}, false}));
        // Masked: no counters, black, then the one held with the next frame's own
        CHECK(run({1, true}) == (Ran{{{Wait::MASKED, true}}, {0, 2}, false}));
        CHECK(run({2, true}) == (Ran{{{Wait::MASKED, true}, {Wait::MASKED, true}}, {0, 0, 2}, false}));
    }

    // ---- The fades

    // DarkenPalette and DarkenColour (palette.asm) in the 68000's registers
    struct Darken68k
    {
        uint16_t current, extent, target = 0;

        void Run(const std::array<uint16_t, 64>& base, std::array<uint16_t, 64>& active, uint16_t d5)
        {
            uint16_t d3 = current;
            const uint16_t d4 = extent;
            const uint16_t d7 = target;
            std::size_t at = 0;
            do
            {
                uint16_t d0 = base[at];
                uint16_t d1 = d0;                         // move.w d0,d1
                d1 &= 0x0E00;                             // andi.w #$0E00,d1
                d1 = static_cast<uint16_t>(d1 - d3);      // sub.w d3,d1
                d1 &= 0x1E00;                             // andi.w #$1E00,d1
                if (d1 >= 0x1000) d1 = d7;                // cmpi.w #$1000,d1; bcs; move.w d7,d1
                d3 = static_cast<uint16_t>(d3 >> 4);      // lsr.w #4,d3
                uint16_t d2 = d0;
                d2 &= 0x00E0;
                d2 = static_cast<uint16_t>(d2 - d3);
                d2 &= 0x01E0;
                if (d2 >= 0x100) d2 = d7;
                d3 = static_cast<uint16_t>(d3 >> 4);
                d0 &= 0x000E;
                d0 = static_cast<uint16_t>(d0 - d3);
                d0 &= 0x001E;
                if (d0 >= 0x10) d0 = d7;
                d3 = static_cast<uint16_t>(d3 << 8);      // lsl.w #8,d3
                d0 = static_cast<uint16_t>(d0 | d2 | d1); // or.w
                active[at++] = d0;
            } while (d5-- != 0); // dbf d5
            current = static_cast<uint16_t>(d3 + d4);
        }
    };

    RamPalette RandomPalette(std::mt19937& random)
    {
        RamPalette p;
        for (std::size_t slot = 0; slot < 64; ++slot)
        {
            p.base[slot] = static_cast<uint16_t>(random() & 0x0FFF); // (Bit 0 of a nibble too: ClimaxLogoPalette has one)
            p.Write(static_cast<int>(slot), static_cast<uint16_t>(random() & 0x0EEE));
        }
        return p;
    }

    // Runs a fade to its end beside the reference, and checks every frame
    struct FadeCase
    {
        const char* name;
        FadeRules rules;
        FadeDir dir;
        bool darkness;
        bool room;
        int steps, wait, colours;  // The loop's
        uint16_t start, extent;    // InitFade...Params'
        std::vector<int> levels;
    };
    void RunFade(const FadeCase& c, std::mt19937& random)
    {
        const std::string name = c.name;
        RamPalette p = RandomPalette(random);
        const RamPalette before = p;
        std::array<uint16_t, 64> active = p.active;
        Darken68k reference{c.start, c.extent};
        TestHost host;
        Fade fade = c.darkness ? Fade::Darkness(c.rules, c.dir, c.room) : Fade::Black(c.rules, c.dir);
        uint16_t d6 = 0x1234;
        long frames = 0;
        while (fade.Step(host, p, d6) && frames < 10000)
        {
            const auto step = static_cast<std::size_t>(frames / (c.wait + 1));
            if (frames % (c.wait + 1) == 0)
            {
                reference.Run(before.base, active, static_cast<uint16_t>(c.colours));
            }
            const std::string where = name + ", frame " + std::to_string(frames);
            CHECK_MSG(p.active == active, where + ": the words");
            CHECK_MSG(p.base == before.base, where + ": the base");
            CHECK_MSG(d6 == c.steps - static_cast<int>(step), where + ": d6 " + std::to_string(d6));
            bool levels = step < c.levels.size();
            for (std::size_t slot = 0; levels && slot < 64; ++slot)
            {
                levels = p.level[slot] == (static_cast<int>(slot) <= c.colours ? c.levels[step] : 0);
            }
            CHECK_MSG(levels, where + ": the levels");
            host.Frame(Wait::VBLANK);
            ++frames;
        }
        CHECK_MSG(frames == static_cast<long>(c.steps + 1) * (c.wait + 1), name + ": " + std::to_string(frames) + " frames");
        CHECK_MSG(d6 == 0xFFFF, name + ": d6 after it");
        d6 = 0x0102;
        const RamPalette after = p;
        CHECK_MSG(!fade.Step(host, p, d6) && p == after && d6 == 0x0102, name + ": it stays over");

        // FadeOutToDarkness parks the H-int line after its last wait, FadeInFromDarkness puts it back
        // before its first step; the others leave it
        using Blanks = std::vector<TestHost::Blanked>;
        const Blanks blanks = !c.darkness ? Blanks{} : c.dir == FadeDir::TO_BLACK ? Blanks{{frames, true}} : Blanks{{0, false}};
        CHECK_MSG(host.blanks == blanks, name + ": the H-int line");
        std::vector<TestHost::RoomLevel> room;
        for (std::size_t step = 0; c.room && step < c.levels.size(); ++step)
        {
            room.push_back({static_cast<long>(step) * (c.wait + 1), c.dir, c.levels[step]});
        }
        CHECK_MSG(host.room_levels == room, name + ": the room's levels");
        CHECK_MSG(host.reads.empty() && host.sounds.empty() && host.vints_held == 0, name + ": nothing else");
    }

    void TestFades()
    {
        std::mt19937 random(4);
        const FadeRules game = GameFades();
        const std::vector<int> down{1, 2, 3, 4, 5, 6, 7};
        const std::vector<int> up{6, 5, 4, 3, 2, 1, 0};
        // Other values: each fade with its own, and steps of two levels
        const FadeRules other{{2, 0, 9}, {1, 4, 62}, 0x400, 0x400};
        // Half a level a step: a level is done with its first half
        const FadeRules halves{{2, 0, 57}, {6, 1, 63}, 0x100, 0x100};
        for (int i = 0; i < 20; ++i)
        {
            RunFade({"FadeOutToDarkness over the room", game, FadeDir::TO_BLACK, true, true, 6, 2, 0x39, 0x0200, 0x0200, down}, random);
            RunFade({"FadeOutToDarkness", game, FadeDir::TO_BLACK, true, false, 6, 2, 0x39, 0x0200, 0x0200, down}, random);
            RunFade({"FadeInFromDarkness over the room", game, FadeDir::FROM_BLACK, true, true, 6, 2, 0x39, 0x0C00, 0xFE00, up}, random);
            RunFade({"FadeInFromDarkness", game, FadeDir::FROM_BLACK, true, false, 6, 2, 0x39, 0x0C00, 0xFE00, up}, random);
            RunFade({"FadeToBlack", game, FadeDir::TO_BLACK, false, false, 6, 1, 0x3F, 0x0200, 0x0200, down}, random);
            RunFade({"FadeFromBlack", game, FadeDir::FROM_BLACK, false, false, 6, 1, 0x3F, 0x0C00, 0xFE00, up}, random);
            RunFade({"another darkness", other, FadeDir::TO_BLACK, true, true, 2, 0, 9, 0x0400, 0x0400, {2, 4, 6}}, random);
            RunFade({"another from darkness", other, FadeDir::FROM_BLACK, true, true, 2, 0, 9, 0x0800, 0xFC00, {4, 2, 0}}, random);
            RunFade({"another to black", other, FadeDir::TO_BLACK, false, false, 1, 4, 62, 0x0400, 0x0400, {2, 4}}, random);
            RunFade({"another from black", other, FadeDir::FROM_BLACK, false, false, 1, 4, 62, 0x0400, 0xFC00, {2, 0}}, random);
            RunFade({"half steps", halves, FadeDir::TO_BLACK, true, true, 2, 0, 57, 0x0100, 0x0100, {1, 1, 2}}, random);
            RunFade({"half steps from black", halves, FadeDir::FROM_BLACK, true, true, 2, 0, 57, 0x0200, 0xFF00, {1, 1, 0}}, random);
        }

        // A part of the palette (the map's flight): slots 0-31 from black, past its end, then to black
        RamPalette p = RandomPalette(random);
        const RamPalette before = p;
        std::array<uint16_t, 64> active = p.active;
        Brightness brightness = Brightness::FromBlack(game, 6);
        Darken68k reference{0x0C00, 0xFE00};
        for (const int level : {6, 5, 4, 3, 2, 1, 0, 0})
        {
            DarkenPalette(p, brightness, 31);
            reference.Run(before.base, active, 31);
            CHECK(p.active == active && brightness.current == reference.current);
            CHECK(p.level[0] == level && p.level[31] == level && p.level[32] == 0 && p.active[32] == before.active[32]);
        }
        brightness = Brightness::ToBlack(game);
        reference = {0x0200, 0x0200};
        for (const int level : {1, 2, 3, 4, 5, 6, 7, 7})
        {
            DarkenPalette(p, brightness, 31);
            reference.Run(before.base, active, 31);
            CHECK(p.active == active && brightness.current == reference.current && p.level[31] == level);
        }
    }

    // ---- Colours

    uint32_t Display(uint16_t word)
    {
        const SDL_Color c = Palette::GenesisToSdlColour(word);
        return Rgba(c.r, c.g, c.b, c.a);
    }

    void TestShade()
    {
        int words = 0, rgb = 0, display = 0, darken = 0;
        for (int w = 0; w < 0x1000; ++w)
        {
            const auto word = static_cast<uint16_t>(w);
            display += GenesisToRgb(word) != Display(word);
            if ((word & 0x111) != 0)
            {
                continue;
            }
            for (int level = -7; level <= 7; ++level)
            {
                const uint16_t shaded = Palette::Shade(word, level);
                words += ShadeWord(word, level) != shaded;
                rgb += ShadeRgb(Display(word), level) != Display(shaded);
                darken += level >= 0 && DarkenColour(word, static_cast<uint16_t>(level * 0x200)) != shaded;
            }
        }
        CHECK_EQ(display, 0);
        CHECK_EQ(words, 0);
        CHECK_EQ(rgb, 0);
        CHECK_EQ(darken, 0);
        // A colour between the game's, or brighter than its white; its alpha kept
        CHECK_EQ(ShadeRgb(0xFF64050Au, 0), 0xFF64050Au);
        CHECK_EQ(ShadeRgb(0xFF64050Au, 3), 0xA50A000Au);
        CHECK_EQ(ShadeRgb(0xFF64050Au, 7), 0x0000000Au);
        CHECK_EQ(ShadeRgb(0xFF64050Au, -1), 0xFF82230Au);
        CHECK_EQ(ShadeRgb(0xFF64050Au, -7), 0xFFD2D20Au);
    }
}

int main()
{
    TestPalette();
    TestShown();
    TestLag();
    TestFades();
    TestShade();
    TestIslandMap();
    TestLithograph();
    TestBoot();
    std::printf("screens_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
