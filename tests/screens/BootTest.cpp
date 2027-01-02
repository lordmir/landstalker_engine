// screens_test's start-up (src/boot) on hand-made data, short enough to follow: the title's effects frame by
// frame, what ends its sequence, the wait for Start, and the register its pad reads add by; the logos; and
// the whole start-up's ticks, palette, random numbers and ends. (The game's own values are the oracle's.)

#include "../collision/Check.h"
#include "BootTest.h"
#include "TestHost.h"

#include "ControllerEntropy.h"
#include "boot/BootSequence.h"
#include "boot/Logo.h"
#include "boot/TitleScreen.h"

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using namespace screens;
    using screens_test::TestHost;
    using Title = StartupRules::Title;

    constexpr uint8_t START = 0x80, BUTTON_A = 0x40, RIGHT = 0x08;
    constexpr int FADE = 14; // VBlanks
    constexpr uint16_t FINAL = 0x0222, HIGHLIGHT = 0x0666;
    constexpr uint16_t STOP = 0x00E0;
    constexpr int BLUE = 1, YELLOW = 17, RAMP = 22; // Slots

    // A start-up whose title does all it does in 28 frames (each effect's colours and its end are worked
    // out in TestSequence)
    ScreenData Data()
    {
        ScreenData data;
        data.fades = FadeRules{{6, 2, 0x39}, {6, 1, 0x3F}, 0x200, 0x200};
        Layout layout;
        for (Layout::Screen* screen : {&layout.sega, &layout.climax, static_cast<Layout::Screen*>(&layout.title)})
        {
            screen->frame_width = 320;
            screen->frame_height = 224;
        }
        layout.sega.pictures = {{"Sega", {112, 96}}};
        layout.climax.pictures = {{"Climax", {64, 64}}};
        layout.title.pictures = {{"Before", {16, 8}}};
        layout.title.after = {{"After", {0, 0}}, {"AfterToo", {3, 4}}};
        layout.title.overlays = {{"Over", {1, 2}}};
        data.layout = layout;
        for (const char* name : {"Sega", "Climax", "Before", "After", "AfterToo", "Over"})
        {
            data.pictures[name] = Picture();
        }
        ScreenData::Startup startup;
        for (int slot = 0; slot < 7; ++slot)
        {
            startup.sega_colours.push_back({slot, static_cast<uint16_t>(0x0A00 + 2 * slot)});
        }
        for (int slot = 0; slot < 4; ++slot)
        {
            startup.climax_colours.push_back({slot, static_cast<uint16_t>(0x00C0 + 2 * slot)});
        }
        startup.rules.sega = {{}, 3, 0xF0};
        startup.rules.climax = {{}, 2, 0xFF};
        startup.rules.handover_stop = STOP;
        startup.final_colours.fill(FINAL);
        startup.highlight_colours.fill(HIGHLIGHT);
        startup.yellow_colours.assign(15, 0x0200);
        startup.blue_steps = {0x0200, 0x0400, 0x0600};
        Title& t = startup.rules.title;
        t.entry_d6 = 0x1234;
        t.music = {0x01, 0x10};
        t.text_fade = {1000, 7, 15, 48, 16}; // Never: the sequence's end doesn't wait for it
        t.logo_fade = {18, 3, 15, 45, 0};
        t.flash = {5, 1, 14, 90};
        t.flash_firsts = {1, 17};
        t.flash_targets = {0x0E00, 0x00EE};
        t.ramp = {2, 0, 0, 1, RAMP};
        t.ramp_stagger = 0;
        t.ramp_stagger_mask = 0xFFFC;
        t.ramp_steps = {0x22, 0x44};
        t.yellow = {1, 1, 0, 3, YELLOW};
        t.blue = {0, 0, 1, 2, BLUE};
        t.blue_lag = 2;
        t.blue_divisor = 2;
        t.step_channel = 2;
        t.step_mask = 14;
        t.hold = 4;
        t.start_wait = 9;
        t.start_buttons = 0xF0;
        data.startup = startup;
        return data;
    }

    struct Frame
    {
        Wait wait;
        Shown shown;
        RamPalette palette;
        boot::TitleScreen::Locals locals;
        int held;
    };
    struct Ran
    {
        std::shared_ptr<const ScreenData> data;
        RamPalette palette;
        std::unique_ptr<boot::TitleScreen> title;
        TestHost host;
        std::vector<Frame> frames;

        bool Shows(std::size_t frame, const std::vector<std::string>& names) const
        {
            const auto& placed = frames.at(frame).shown.pictures;
            return placed.size() == names.size() && std::equal(names.begin(), names.end(), placed.begin(), [this](const std::string& name, const Placed& p) {
                       return p.picture == &data->pictures.at(name);
                   });
        }
    };

    // The title, from a palette the logos have left, to its end or 1000 frames. pad: by VBlank. lag: none
    std::unique_ptr<Ran> Run(const ScreenData& data, std::function<uint8_t(long)> pad, std::function<Lag(LagSite)> lag = [](LagSite) { return Lag{}; })
    {
        auto ran = std::make_unique<Ran>();
        ran->data = std::make_shared<const ScreenData>(data);
        ran->palette.base.fill(0x0EEE);
        ran->palette.CopyBaseToActive();
        ran->title = std::make_unique<boot::TitleScreen>(ran->data, ran->palette);
        ran->host.pad = std::move(pad);
        ran->host.lag = std::move(lag);
        for (Wait wait = ran->title->Step(ran->host); wait != Wait::DONE && ran->frames.size() < 1000; wait = ran->title->Step(ran->host))
        {
            ran->frames.push_back({wait, ran->title->GetShown(), ran->palette, ran->title->GetLocals(), ran->host.vints_held});
            ran->host.Frame(wait);
        }
        CHECK(ran->frames.size() == 1000 || ran->title->Step(ran->host) == Wait::DONE);
        return ran;
    }
    uint8_t None(long)
    {
        return 0;
    }

    // ---- The sequence. Its frames go by the loop's count T; the load's VBlank is before them

    constexpr int SEQUENCE = 28; // T 0 to 27
    constexpr int WAIT = 10;     // start_wait + 1

    // A run's frame at T
    std::size_t At(int t)
    {
        return static_cast<std::size_t>(1 + t);
    }
    int Colour(const Ran& ran, int t, int slot)
    {
        return At(t) < ran.frames.size() ? ran.frames[At(t)].palette.active[static_cast<std::size_t>(slot)] : -1;
    }

    void TestSequence()
    {
        const auto ran = Run(Data(), None);
        CHECK_EQ(static_cast<int>(ran->frames.size()), 1 + SEQUENCE + 1 + WAIT + FADE);
        if (static_cast<int>(ran->frames.size()) != 1 + SEQUENCE + 1 + WAIT + FADE)
        {
            return;
        }
        // The load: lines 0 and 1 black, 2 and 3 as the logos left them; what has no slot is black still
        const Frame& load = ran->frames[0];
        CHECK(load.palette.base[31] == 0 && load.palette.active[31] == 0 && load.palette.level[31] == BLACK_LEVEL);
        CHECK(load.palette.base[32] == 0x0EEE && load.palette.active[32] == 0x0EEE && load.palette.level[32] == 0);
        CHECK(ran->Shows(0, {"Before"}) && !load.shown.black && load.shown.palette == &ran->palette);
        CHECK(load.shown.overlays.size() == 1 && load.shown.frame_width == 320);
        CHECK(ran->host.sounds == (std::vector<TestHost::Sent>{{1, 0x01}, {1, 0x10}}));
        CHECK(ran->frames[At(0)].palette.level[0] == 0 && ran->frames[At(0)].palette.active[0] == 0);

        // What shows at each T
        struct Expected
        {
            int t, blue, blue_next, rest, ramp, yellow;
        };
        for (const Expected& e : {
                 // The blue sweep from T 1, two frames behind for each colour and two a step: 3, 5, 7. The
                 // yellow, one step, at 2. The ramp's two at 3 and 4.
                 Expected{0, 0, 0, 0, 0, 0}, {1, 0, 0, 0, 0, 0}, {2, 0, 0, 0, 0, 0x200}, {3, 0x200, 0, 0, 0x022, 0x200}, {4, 0x200, 0, 0, 0x044, 0x200},
                 {5, 0x400, 0x200, 0, 0x044, 0x200},
                 // The flash each second frame from 6: blue up in line 0, the others in line 1. The sweep,
                 // after it, still has its say until both its colours are at its end: 11
                 {6, 0x600, 0x400, 0x200, 0x066, 0x022}, {7, 0x600, 0x400, 0x200, 0x066, 0x022}, {8, 0x800, 0x600, 0x400, 0x088, 0x044},
                 {9, 0x600, 0x600, 0x400, 0x088, 0x044}, {10, 0x800, 0x800, 0x600, 0x0AA, 0x066}, {11, 0x600, 0x600, 0x600, 0x0AA, 0x066},
                 {12, 0x800, 0x800, 0x800, 0x0CC, 0x088}, {13, 0x800, 0x800, 0x800, 0x0CC, 0x088}, {17, 0xC00, 0xC00, 0xC00, 0x0EE, 0x0CC},
                 {18, 0xE00, 0xE00, 0xE00, 0x0EE, 0x0EE},
                 // The reveal, and in the same frame the logo's first step down from the highlight; its last
                 {19, 0x444, 0x444, 0x444, 0, 0}, {22, 0x444, 0x444, 0x444, 0, 0}, {23, 0x222, 0x222, 0x222, 0, 0}, {27, 0x222, 0x222, 0x222, 0, 0},
                 // The finished title
                 {28, 0x222, 0x222, 0x222, 0x222, 0x222},
             })
        {
            const std::string name = "T " + std::to_string(e.t) + ": ";
            CHECK_MSG(Colour(*ran, e.t, BLUE) == e.blue && Colour(*ran, e.t, BLUE + 1) == e.blue_next, name + "the blue sweep's colours");
            CHECK_MSG(Colour(*ran, e.t, BLUE + 2) == e.rest, name + "line 0's others");
            CHECK_MSG(Colour(*ran, e.t, RAMP) == e.ramp, name + "the ramp's");
            CHECK_MSG(Colour(*ran, e.t, YELLOW) == e.yellow, name + "the yellow's");
            const bool finished = e.t >= 19;
            CHECK_MSG(ran->Shows(At(e.t), finished ? std::vector<std::string>{"After", "AfterToo"} : std::vector<std::string>{"Before"}), name + "the pictures");
        }
        // Each effect's end, and the frames they hold once all but the text's are done
        const auto locals = [&](int t) { return ran->frames[At(t)].locals; };
        CHECK(!locals(10).blue.IsDone() && locals(11).blue.IsDone());
        CHECK(!locals(3).ramp.IsDone() && locals(4).ramp.IsDone());
        CHECK(!locals(1).yellow.IsDone() && locals(2).yellow.IsDone());
        CHECK(!locals(17).flash.IsDone() && locals(18).flash.IsDone());
        CHECK(!locals(18).revealed && locals(19).revealed);
        CHECK(!locals(22).logo_fade.IsDone() && locals(23).logo_fade.IsDone());
        CHECK(locals(23).hold == 0 && locals(24).hold == 1 && locals(27).hold == 4 && locals(28).hold == 0xFFFF);
        CHECK(locals(28).text_fade.step == 0);
        CHECK(!ran->title->IsStarted());

        // Each read's high byte of d6: the load's ($1234) until the ramp (T 3) leaves its count of colours
        // arrived, negated, there: none, then one. The flash clears it, and so does the logo's fade after the
        // swap's $FFFF. The finished title's swap leaves $FF.
        std::vector<uint8_t> expected;
        for (int t = 0; t < SEQUENCE; ++t)
        {
            expected.push_back(t <= 3 ? 0x12 : t == 5 || t == 6 ? 0xFF : 0);
        }
        expected.insert(expected.end(), 1 + WAIT, 0xFF); // (Every button up, and for Start, in the first frame)
        CHECK_EQ(ran->host.reads.size(), expected.size());
        for (std::size_t i = 0; i < expected.size() && i < ran->host.reads.size(); ++i)
        {
            CHECK_MSG(ran->host.reads[i].h == expected[i], "read " + std::to_string(i) + "'s high byte of d6");
        }
        // Without the logo's fade in that frame the swap's stays
        ScreenData late = Data();
        late.startup->rules.title.logo_fade.after = 20;
        const auto swapped = Run(late, None);
        CHECK(swapped->host.reads.size() > 21 && swapped->host.reads[19].h == 0 && swapped->host.reads[20].h == 0xFF);
    }

    // The effects one after another in one frame (T 1), each over what the last left
    void TestOrder()
    {
        ScreenData data = Data();
        ScreenData::Startup& startup = *data.startup;
        Title& t = startup.rules.title;
        startup.final_colours.fill(0x0666);
        startup.yellow_colours.assign(15, 0x0888);
        startup.blue_steps = {0x00C0};
        t.text_fade = {0, 0, 15, 255, 16};
        t.logo_fade = {0, 0, 15, 255, 0};
        t.flash = {0, 0, 14, 255};
        t.ramp = {0, 0, 9, 9, RAMP};
        t.yellow = {0, 0, 5, 255, YELLOW};
        t.blue = {0, 0, 0, 255, BLUE};
        t.blue_lag = 0;
        const auto ran = Run(data, None);
        CHECK(Colour(*ran, 0, 0) == 0 && Colour(*ran, 0, 16) == 0);
        CHECK_EQ(Colour(*ran, 1, 0), 0x666);          // The logo's fade: down, past below, to its target
        CHECK_EQ(Colour(*ran, 1, BLUE), 0x0C0);       // and the flash, and the blue
        CHECK_EQ(Colour(*ran, 1, BLUE + 1), 0x800);   // and the flash
        CHECK_EQ(Colour(*ran, 1, 16), 0x222);         // The text's fade
        CHECK_EQ(Colour(*ran, 1, YELLOW), 0x266);     // and the flash, and the yellow
        CHECK_EQ(Colour(*ran, 1, RAMP), 0x266);       // with the ramp before the yellow
        CHECK_EQ(Colour(*ran, 1, RAMP + 1), 0x044);   // and no yellow
        CHECK(ran->host.reads.size() > 2 && ran->host.reads[1].h == 0x12 && ran->host.reads[2].h == 0xFF); // Ten arrived
    }

    // The sweep's colours go to the slots in turn as they are written, not each to its own
    void TestSweep()
    {
        ScreenData data = Data();
        data.startup->blue_steps = {0x0200, 0x0400, 0x0600, 0x0800};
        data.startup->rules.title.blue_lag = 1;
        data.startup->rules.title.blue.done = 255;
        const auto ran = Run(data, None);
        CHECK(Colour(*ran, 2, BLUE) == 0x200 && Colour(*ran, 3, BLUE) == 0x200 && Colour(*ran, 4, BLUE) == 0x400);
        CHECK(Colour(*ran, 2, BLUE + 1) == 0 && Colour(*ran, 3, BLUE + 1) == 0 && Colour(*ran, 4, BLUE + 1) == 0);

        // The ramp's count behind is cut to fours before the next colour's stagger comes off it: the second
        // colour starts seven frames in, not six
        ScreenData ramp = Data();
        Title& t = ramp.startup->rules.title;
        t.flash.after = 1000;
        t.ramp = {2, 0, 2, 255, RAMP};
        t.ramp_stagger = 3;
        const auto staggered = Run(ramp, None);
        CHECK(Colour(*staggered, 5, RAMP) == 0 && Colour(*staggered, 6, RAMP) == 0x22);
        CHECK(Colour(*staggered, 9, RAMP + 1) == 0 && Colour(*staggered, 10, RAMP + 1) == 0x22);
    }

    // Each effect alone, in the slots its data starts it at
    void TestFirsts()
    {
        struct Case
        {
            const char* name;
            std::function<void(Title&)> run;
            std::map<int, uint16_t> changed; // What its first step leaves
        };
        for (const Case& c : {
                 Case{"the text's fade", [](Title& t) { t.text_fade = {0, 0, 1, 255, 3}; }, {{3, 0x002}, {4, 0x020}}},
                 Case{"the text's fade in line 1", [](Title& t) { t.text_fade = {0, 0, 1, 255, 19}; }, {{19, 0x002}, {20, 0x020}}},
                 Case{"the logo's fade", [](Title& t) { t.logo_fade = {0, 0, 1, 255, 20}; }, {{20, 0x020}, {21, 0x400}}},
                 Case{"the flash", [](Title& t) { t.flash = {0, 0, 1, 255}; t.flash_firsts = {18, 5}; }, {{18, 0x200}, {19, 0x200}, {5, 0x022}, {6, 0x022}}},
                 Case{"the ramp", [](Title& t) { t.ramp = {0, 0, 0, 255, 2}; }, {{2, 0x022}}},
                 Case{"the yellow", [](Title& t) { t.yellow = {0, 0, 1, 255, 9}; }, {{9, 0x200}, {10, 0x020}}},
                 Case{"the blue", [](Title& t) { t.blue = {0, 0, 1, 255, 30}; t.blue_lag = 0; }, {{30, 0x200}, {31, 0x200}}},
             })
        {
            ScreenData data = Data();
            ScreenData::Startup& startup = *data.startup;
            startup.final_colours = {};
            startup.final_colours[3] = 0x002;
            startup.final_colours[4] = 0x020;
            startup.final_colours[5] = 0x400;
            startup.yellow_colours = {0x0200, 0x0020};
            Title& t = startup.rules.title;
            for (Title::Effect* effect : {&t.text_fade, &t.logo_fade, &t.flash, &t.ramp, &t.yellow, &t.blue})
            {
                effect->after = 1000;
            }
            c.run(t);
            const auto ran = Run(data, None);
            std::map<int, uint16_t> changed;
            for (int slot = 0; slot < 32; ++slot)
            {
                CHECK_EQ(Colour(*ran, 0, slot), 0);
                if (const int colour = Colour(*ran, 1, slot); colour != 0)
                {
                    changed[slot] = static_cast<uint16_t>(colour);
                }
            }
            CHECK_MSG(changed == c.changed, std::string(c.name) + ": the slots it writes");
        }
    }

    // A lag or a stagger that takes the count past a long's ends wraps it, as the code's subi.l does: the
    // second colour's is 2, and it is written alone
    void TestWrap()
    {
        ScreenData data = Data();
        Title& t = data.startup->rules.title;
        t.blue = {0, 0, 1, 255, BLUE};
        t.blue_lag = 0x7FFFFFFF;
        t.ramp = {0, 0, 1, 255, RAMP};
        t.ramp_stagger = 0x7FFFFFFF;
        const auto ran = Run(data, None);
        CHECK(Colour(*ran, 1, BLUE) == 0x400 && Colour(*ran, 1, BLUE + 1) == 0);
        CHECK(Colour(*ran, 1, RAMP) == 0x022 && Colour(*ran, 1, RAMP + 1) == 0);
    }

    // ---- What ends it. Frames here are VBlanks: T's is T + 1

    std::function<uint8_t(long)> Held(long from, long until, uint8_t buttons, long start)
    {
        return [=](long frame) { return static_cast<uint8_t>((frame >= from && frame < until ? buttons : 0) | (frame >= start ? START : 0)); };
    }

    void TestEnds()
    {
        constexpr long NEVER = 100000;
        struct Case
        {
            const char* name;
            std::function<uint8_t(long)> pad;
            int frames;
            bool started;
            int reads;
        };
        for (const Case& c : {
                 // Before the effects are done any of the pad ends them, and the finished title waits: for no
                 // button held (here its rules leave the directions out), then, in the same frame on, for Start
                 Case{"a direction, then Start", [](long frame) { return frame < 4 ? uint8_t{0} : frame < 8 ? RIGHT : static_cast<uint8_t>(RIGHT | START); }, 8 + FADE, true, 4 + 1 + 4},
                 Case{"A let go, then Start", Held(1, 6, BUTTON_A, 7), 7 + FADE, true, 1 + 5 + 2},
                 Case{"Start held from the first", Held(1, NEVER, START, NEVER), 2 + WAIT + FADE, false, 1 + WAIT},
                 Case{"A let go on the wait's last frame", Held(1, 11, BUTTON_A, NEVER), 2 + WAIT + FADE, false, 1 + WAIT + 1},
                 Case{"Start on the wait's last frame", Held(1, 2, BUTTON_A, 2 + WAIT - 1), 2 + WAIT - 1 + FADE, true, 1 + 1 + WAIT},
                 Case{"Start a frame late", Held(1, 2, BUTTON_A, 2 + WAIT), 2 + WAIT + FADE, false, 1 + 1 + WAIT},
                 Case{"A on the effects' last frame", Held(1 + 23, 1 + 24, BUTTON_A, NEVER), 1 + 23 + 1 + WAIT + FADE, false, 24 + 1 + WAIT},
                 // Once they are done it is Start
                 Case{"A a frame later", Held(1 + 24, 1 + 25, BUTTON_A, NEVER), 1 + 24 + FADE, true, 25},
                 Case{"A on the hold's last frame", Held(1 + 27, 1 + 28, BUTTON_A, NEVER), 1 + 27 + FADE, true, 28},
                 Case{"A after the hold", Held(1 + 28, 1 + 29, BUTTON_A, NEVER), 1 + SEQUENCE + 1 + WAIT + FADE, false, SEQUENCE + 1 + WAIT},
             })
        {
            const auto ran = Run(Data(), c.pad);
            const std::string name = std::string(c.name) + ": ";
            CHECK_MSG(static_cast<int>(ran->frames.size()) == c.frames, name + std::to_string(ran->frames.size()) + " frames, not " + std::to_string(c.frames));
            CHECK_MSG(ran->title->IsStarted() == c.started, name + "whether the game starts");
            CHECK_MSG(static_cast<int>(ran->host.reads.size()) == c.reads, name + std::to_string(ran->host.reads.size()) + " reads, not " + std::to_string(c.reads));
            CHECK_MSG(!ran->frames.empty() && ran->Shows(ran->frames.size() - 1, {"After", "AfterToo"}), name + "the finished title");
            CHECK_MSG(ran->palette.active == RamPalette().active && ran->palette.level[0] == BLACK_LEVEL, name + "faded out");
        }
        // The finished title at once: both lines its colours
        const auto ran = Run(Data(), Held(1, 2, BUTTON_A, NEVER));
        CHECK(ran->frames.size() > 1 && ran->frames[1].palette.base[0] == FINAL && ran->frames[1].palette.active[31] == FINAL);
        CHECK(ran->frames.size() > 1 && ran->frames[1].palette.base[32] == 0x0EEE && ran->Shows(0, {"Before"}) && ran->Shows(1, {"After", "AfterToo"}));
    }

    void TestTitleLag()
    {
        const auto lag = [](LagSite site) { return site == LagSite::TITLE_LOAD ? Lag{2, true} : site == LagSite::TITLE_SWAP ? Lag{2, false} : Lag{}; };
        const auto ran = Run(Data(), None, lag);
        CHECK_EQ(static_cast<int>(ran->frames.size()), 2 + 1 + SEQUENCE + 2 + 2 + 1 + WAIT + FADE);
        if (ran->frames.size() < 40)
        {
            return;
        }
        for (std::size_t i = 0; i < 3; ++i) // Two black frames, and the held VBlank with the third's
        {
            const Frame& f = ran->frames[i];
            CHECK(f.wait == (i < 2 ? Wait::MASKED : Wait::VBLANK) && f.shown.black == (i < 2) && f.held == (i < 2 ? 0 : 1));
        }
        // The swap: the highlight is loaded, and nothing of it shows until the map is copied
        const std::size_t swap = 2 + At(19);
        for (std::size_t i = swap; i < swap + 3; ++i)
        {
            const Frame& f = ran->frames[i];
            const bool copied = i == swap + 2;
            CHECK(f.wait == (copied ? Wait::VBLANK : Wait::LAG) && !f.shown.black);
            CHECK(f.palette.base[0] == (copied ? 0x444 : HIGHLIGHT) && f.palette.active[YELLOW] == (copied ? 0 : 0x0EE) && f.palette.base[YELLOW] == 0);
            CHECK(ran->Shows(i, copied ? std::vector<std::string>{"After", "AfterToo"} : std::vector<std::string>{"Before"}));
        }
        // And as the finished title is set
        const std::size_t finished = 2 + 1 + SEQUENCE + 2;
        CHECK(ran->frames[finished].wait == Wait::LAG && ran->frames[finished].palette.base[31] == 0);
        CHECK(ran->frames[finished + 2].wait == Wait::VBLANK && ran->frames[finished + 2].palette.active[31] == FINAL);
    }

    // ---- The logos

    void TestLogos()
    {
        constexpr long NEVER = 100000;
        struct Case
        {
            const char* name;
            boot::Logo::Kind kind;
            long from, until;
            uint8_t buttons;
            int frames, reads;
        };
        const auto sega = boot::Logo::Kind::SEGA, climax = boot::Logo::Kind::CLIMAX;
        for (const Case& c : {
                 // Sega: a VBlank, then a read, four times. Climax: a read, then a VBlank, three times
                 Case{"Sega", sega, 0, 0, 0, FADE + 4 + FADE, 4},
                 Case{"Climax", climax, 0, 0, 0, FADE + 3 + FADE, 3},
                 Case{"Sega, A held", sega, 0, NEVER, BUTTON_A, FADE + 1 + FADE, 1},
                 Case{"Climax, A held", climax, 0, NEVER, BUTTON_A, FADE + FADE, 1},
                 Case{"Sega, a direction", sega, 0, NEVER, RIGHT, FADE + 4 + FADE, 4},
                 Case{"Climax, a direction", climax, 0, NEVER, RIGHT, FADE + FADE, 1},
                 Case{"Sega, A in the third", sega, FADE + 3, FADE + 4, BUTTON_A, FADE + 3 + FADE, 3},
                 Case{"Climax, A in the third", climax, FADE + 2, FADE + 3, BUTTON_A, FADE + 2 + FADE, 3},
                 Case{"Climax, A as its time is up", climax, FADE + 3, NEVER, BUTTON_A, FADE + 3 + FADE, 3},
             })
        {
            const std::string name = std::string(c.name) + ": ";
            const auto data = std::make_shared<const ScreenData>(Data());
            RamPalette palette;
            palette.base[40] = 0x0888;
            boot::Logo logo(data, c.kind, palette);
            TestHost host;
            const int load = c.kind == sega ? 1 : 2;
            host.lag = [](LagSite site) { return site == LagSite::SEGA_LOAD ? Lag{1, true} : site == LagSite::CLIMAX_LOAD ? Lag{2, true} : Lag{}; };
            // (By the frames that show: the load's held VBlank is one more)
            host.pad = [&c](long vblank) { const long frame = vblank - 1; return frame >= c.from && frame < c.until ? c.buttons : uint8_t{0}; };
            int frames = 0, lit = 0, black = 0;
            for (Wait wait = logo.Step(host); wait != Wait::DONE && frames < 1000; wait = logo.Step(host))
            {
                black += logo.GetShown().black ? 1 : 0;
                if (wait == Wait::VBLANK)
                {
                    lit += palette.active == palette.base ? 1 : 0;
                    ++frames;
                }
                host.Frame(wait);
            }
            CHECK_MSG(frames == c.frames, name + std::to_string(frames) + " frames, not " + std::to_string(c.frames));
            CHECK_MSG(static_cast<int>(host.reads.size()) == c.reads, name + std::to_string(host.reads.size()) + " reads, not " + std::to_string(c.reads));
            CHECK_MSG(std::all_of(host.reads.begin(), host.reads.end(), [](const auto& read) { return read.h == 0xFF; }), name + "the fade's d6 at each read");
            CHECK_MSG(black == load && host.frame == frames + 1, name + "its load: black frames, and the one VBlank they held");
            CHECK_MSG(lit > 0 && palette.active == RamPalette().active, name + "lit, and faded out");
            CHECK_MSG(palette.base[1] == (c.kind == sega ? 0x0A02 : 0x00C2) && palette.base[40] == 0x0888, name + "its colours, and no others");
            const auto& shown = logo.GetShown();
            CHECK_MSG(shown.pictures.size() == 1 && shown.pictures[0].picture == &data->pictures.at(c.kind == sega ? "Sega" : "Climax") && shown.palette == &palette, name + "its picture");
        }
    }

    // ---- The whole start-up

    constexpr int SEGA = FADE + 4 + FADE, CLIMAX = FADE + 3 + FADE, TITLE = 1 + SEQUENCE + 1 + WAIT + FADE;

    bool Is(const boot::BootSequence& boot, const ScreenData& data, const char* picture)
    {
        return !boot.GetShown().pictures.empty() && boot.GetShown().pictures[0].picture == &data.pictures.at(picture);
    }

    void TestRound()
    {
        const auto data = std::make_shared<const ScreenData>(Data());
        boot::BootSequence boot(data, false, [](LagSite) { return Lag{}; });
        const Joypad none;
        std::vector<uint16_t> sounds;
        bool quiet = true;
        for (int frame = 0; frame < SEGA + CLIMAX + TITLE; ++frame)
        {
            const auto tick = boot.Step(none);
            quiet = quiet && tick.vblanks == 1 && !tick.clear_audio_ram && !boot.IsDone();
            sounds.insert(sounds.end(), tick.sounds.begin(), tick.sounds.end());
            const std::string name = "the start-up's frame " + std::to_string(frame) + ": ";
            CHECK_MSG(Is(boot, *data, frame < SEGA ? "Sega" : frame < SEGA + CLIMAX ? "Climax" : frame < SEGA + CLIMAX + 1 + 19 ? "Before" : "After"), name + "what shows");
            if (frame == SEGA - 1)
            {
                // Four reads with the fade's d6 and nothing pressed
                const auto reads = static_cast<uint16_t>(4 * ControllerEntropy::Add(0xFF, 0, 0));
                CHECK_MSG(boot.GetHandover().rng == static_cast<uint16_t>(SEGA + reads) && reads != 0, name + "the random numbers");
            }
            if (frame == SEGA)
            {
                // The Climax logo's four colours over the Sega logo's seven
                const auto& base = boot.GetPalette().base;
                CHECK_MSG(base[0] == 0x00C0 && base[3] == 0x00C6 && base[4] == 0x0A08 && base[6] == 0x0A0C && base[7] == 0, name + "one palette");
            }
        }
        CHECK(quiet && sounds == (std::vector<uint16_t>{0x01, 0x10}));
        CHECK_EQ(boot.GetHandover().vblank_counter, SEGA + CLIMAX + TITLE);

        // Nobody started: the RAM is cleared and the Sega logo is next, the music left as it plays
        auto tick = boot.Step(none);
        CHECK(tick.clear_audio_ram && tick.sounds.empty() && tick.vblanks == 1 && !boot.IsDone() && Is(boot, *data, "Sega"));
        CHECK(boot.GetHandover().rng == 1 && boot.GetHandover().vblank_counter == 1);
        CHECK(boot.GetPalette().base[1] == 0x0A02 && boot.GetPalette().base[16] == 0);
        CHECK(!boot.Step(none).clear_audio_ram);
        for (int frame = 2; frame < SEGA + 1; ++frame)
        {
            boot.Step(none);
        }
        CHECK(Is(boot, *data, "Climax"));
    }

    void TestStart()
    {
        const auto data = std::make_shared<const ScreenData>(Data());
        boot::BootSequence boot(data, false, [](LagSite) { return Lag{}; });
        // Every stage at its soonest, by A held; then Start
        Joypad a, start;
        a.a = true;
        start.start = true;
        int vblanks = 0;
        const int until = FADE + 1 + FADE + FADE + FADE + 2;
        for (int frame = 0; frame < until; ++frame)
        {
            vblanks += boot.Step(a).vblanks;
        }
        CHECK(Is(boot, *data, "After"));
        vblanks += boot.Step(Joypad()).vblanks;
        for (int frame = 0; frame < FADE; ++frame)
        {
            const auto tick = boot.Step(start);
            CHECK(!boot.IsDone() && tick.sounds.empty());
            vblanks += tick.vblanks;
        }
        // The load screen's first work: its stop, and a VBlank
        const uint16_t rng = boot.GetHandover().rng;
        const auto tick = boot.Step(start);
        vblanks += tick.vblanks;
        CHECK(boot.IsDone() && tick.vblanks == 1 && tick.sounds == std::vector<uint16_t>{STOP} && !tick.clear_audio_ram);
        const boot::Handover handover = boot.GetHandover();
        CHECK(handover.rng == static_cast<uint16_t>(rng + 1) && handover.vblank_counter == vblanks && vblanks == until + 1 + FADE + 1);
        CHECK(handover.held.start && !handover.held.a);
    }

    void TestBootLag()
    {
        const auto data = std::make_shared<const ScreenData>(Data());
        // Interrupts off for two frames: no VBlank and nothing shown, then the one held besides the next
        boot::BootSequence two(data, false, [](LagSite site) { return site == LagSite::SEGA_LOAD ? Lag{2, true} : Lag{}; });
        for (const int vblanks : {0, 0, 2, 1})
        {
            const auto tick = two.Step(Joypad());
            CHECK(tick.vblanks == vblanks && two.GetShown().black == (vblanks == 0) && !tick.clear_audio_ram);
        }
        CHECK(two.GetHandover().vblank_counter == 3);

        // ResetAll's RAM clear before the logo's load: one stretch with it, and one VBlank held
        const auto lags = [](LagSite site) { return site == LagSite::SEGA_LOAD ? Lag{1, true} : site == LagSite::RESET_ALL ? Lag{2, true} : Lag{}; };
        boot::BootSequence on(data, false, lags), again(data, true, lags);
        for (const int vblanks : {0, 2})
        {
            CHECK_EQ(on.Step(Joypad()).vblanks, vblanks);
        }
        bool first = true;
        for (const int vblanks : {0, 0, 0, 2})
        {
            const auto tick = again.Step(Joypad());
            CHECK(tick.vblanks == vblanks && tick.clear_audio_ram == first);
            first = false;
        }
        // The engine's own lag: a black frame for each load
        boot::BootSequence own(data);
        int black = 0, ticks = 0;
        do
        {
            own.Step(Joypad());
            black += own.GetShown().black ? 1 : 0;
        } while (++ticks < 3 + SEGA + CLIMAX + TITLE);
        CHECK(black == 3 && own.GetHandover().vblank_counter == 3 + SEGA + CLIMAX + TITLE);
    }
}

void TestBoot()
{
    TestSequence();
    TestOrder();
    TestSweep();
    TestFirsts();
    TestWrap();
    TestEnds();
    TestTitleLag();
    TestLogos();
    TestRound();
    TestStart();
    TestBootLag();
}
