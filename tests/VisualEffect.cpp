// effects_tests: src/VisualEffect frame by frame, against the game's timings (warppadfx.asm,
// treewarpfx.asm, screenflash.asm, nolewarpfx.asm, nolewarpupdate.asm), and the Nole warp against
// the reference model of the asm (reference/nole_model.h); and src/GameRandom against
// GenerateRandomNumber. Needs no ROM or archive.
#include "Check.h"
#include "GameRandom.h"
#include "SoundIds.h"
#include "VisualEffect.h"
#include "nole_model.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using Id = VisualEffect::Id;
using Line = VisualEffect::Line;

namespace
{
    // SineTable's first quarter (code/misc/data: trunc(256 sin), 256 steps to a turn), as the
    // game has it; the rest follows from it
    constexpr int SINE_QUARTER[65] = {0, 6, 12, 18, 25, 31, 37, 43, 49, 56, 62, 68, 74, 80, 86, 92, 97, 103, 109, 115,
        120, 126, 131, 136, 142, 147, 152, 157, 162, 167, 171, 176, 181, 185, 189, 193, 197, 201, 205, 209, 212, 216, 219,
        222, 225, 228, 231, 234, 236, 238, 241, 243, 244, 246, 248, 249, 251, 252, 253, 254, 254, 255, 255, 255, 256};

    int TableSine(int angle)
    {
        angle &= 255;
        if (angle <= 64) return SINE_QUARTER[angle];
        if (angle <= 128) return SINE_QUARTER[128 - angle];
        if (angle <= 192) return -SINE_QUARTER[angle - 128];
        return -SINE_QUARTER[256 - angle];
    }

    // The frames of a whole effect: each tick's sound, and the effect as it shows after it
    struct Run
    {
        std::vector<int> sounds;
        std::vector<VisualEffect> frames;
    };
    Run RunEffect(Id id, uint16_t seed = 0, int frames = -1)
    {
        GameRandom random(seed);
        VisualEffect fx;
        fx.Start(id);
        Run run;
        const int count = frames >= 0 ? frames : VisualEffect::Duration(id);
        for (int f = 0; f < count; ++f)
        {
            run.sounds.push_back(fx.Tick(random));
            run.frames.push_back(fx);
            random.OnVBlank();
        }
        return run;
    }

    void TestDurations()
    {
        CHECK_EQ(VisualEffect::Duration(Id::PAD), 81);
        CHECK_EQ(VisualEffect::Duration(Id::PAD_ALT), 81);
        // The scroll table's upload (a frame), then the 128 frames of waves
        CHECK_EQ(VisualEffect::Duration(Id::TREE_OUT), 129);
        CHECK_EQ(VisualEffect::Duration(Id::TREE_IN), 129);
        CHECK_EQ(VisualEffect::Duration(Id::BLACK), 0);
        CHECK_EQ(VisualEffect::Duration(Id::WHITE), 0);
        CHECK_EQ(VisualEffect::Duration(Id::RED), 0);
        // 61 + 3 x 20 + 61 + 1 lead frames, then 601 of the main loop
        CHECK_EQ(VisualEffect::Duration(Id::NOLE_OUT), 784);
        CHECK_EQ(VisualEffect::Duration(Id::ALT_OUT), 784);
        // 2 + 361 + 31 + 1 + 3 x 20
        CHECK_EQ(VisualEffect::Duration(Id::NOLE_IN), 455);
        CHECK_EQ(VisualEffect::Duration(Id::ALT_IN), 455);
    }

    // Each effect runs for its Duration, then ends on the next tick
    void TestLengths()
    {
        for (int index = 0; index < 11; ++index)
        {
            const auto id = static_cast<Id>(index);
            if (VisualEffect::IsFlash(id))
            {
                continue;
            }
            GameRandom random;
            VisualEffect fx;
            fx.Start(id);
            for (int f = 0; f < VisualEffect::Duration(id); ++f)
            {
                const int sound = fx.Tick(random);
                CHECK(fx.Active());
                CHECK(fx.Count() >= 0 && fx.Count() <= 40);
                if (id <= Id::PAD_ALT)
                {
                    CHECK_EQ(fx.Sweep(), f);
                    CHECK_EQ(sound, f == 0 ? SoundIds::SND_WARP_PAD : 0);
                }
                if (id == Id::TREE_OUT && f >= 124) CHECK_EQ(fx.Colour(0xEEE, Line::OTHER), 0);
                if (id == Id::TREE_IN && f == 128) CHECK_EQ(fx.LineOffset(11), 0);
                random.OnVBlank();
            }
            fx.Tick(random);
            CHECK(!fx.Active() && fx.Count() == 0 && fx.Colour(0x248, Line::ROOM) == 0x248 && !fx.KazaltIndex());
        }
        CHECK_EQ(VisualEffect::BandEnd(0, 0), 0);
        CHECK_EQ(VisualEffect::BandEnd(80, 0), 223);
    }

    // The tree warp, both ways: the lead frame (the unwaved scroll table's upload) shows the screen
    // as the effect found it, unwaved: the room at full brightness out, black in. The waves start on
    // frame 1; the warp out darkens from frame 100 (its loop's frame 99: _twFadePulseOut's first
    // step), the warp in is at full brightness from frame 28 (its loop's 27th: the seventh step)
    void TestTreeWarp()
    {
        for (const Id id : {Id::TREE_OUT, Id::TREE_IN})
        {
            GameRandom random;
            VisualEffect fx;
            fx.Start(id);
            int first_dark = -1, first_full = -1, first_wave = -1;
            for (int f = 0; f < VisualEffect::Duration(id); ++f)
            {
                fx.Tick(random);
                bool waved = false;
                for (int y = 0; y < 224; ++y) waved = waved || fx.LineOffset(y) != 0;
                if (f == 0)
                {
                    CHECK(!waved);
                    CHECK_EQ(fx.Colour(0xEEE, Line::ROOM), id == Id::TREE_OUT ? 0xEEE : 0);
                }
                if (waved && first_wave < 0) first_wave = f;
                const uint16_t colour = fx.Colour(0xEEE, Line::ROOM);
                if (colour != 0xEEE && first_dark < 0) first_dark = f;
                if (colour == 0xEEE && first_full < 0) first_full = f;
            }
            CHECK_EQ(first_wave, 1);
            if (id == Id::TREE_OUT) CHECK_EQ(first_dark, 100);
            if (id == Id::TREE_IN) CHECK_EQ(first_full, 28);
        }
    }

    // Only the Nole warp's whitening changes the status bar's colours: not the warp pads' sweep, the
    // tree warp's fades or the flashes
    void TestStatusBar()
    {
        for (const Id id : {Id::PAD, Id::PAD_ALT, Id::TREE_OUT, Id::TREE_IN})
        {
            GameRandom random;
            VisualEffect fx;
            fx.Start(id);
            for (int f = 0; f < VisualEffect::Duration(id); ++f)
            {
                fx.Tick(random);
                CHECK_EQ(fx.Colour(0x246, Line::STATUS_BAR), 0x246);
            }
        }
        for (const Id id : {Id::BLACK, Id::WHITE, Id::RED})
        {
            VisualEffect fx;
            fx.Start(id);
            CHECK(fx.Colour(0x246, Line::OTHER) != 0x246);
            CHECK_EQ(fx.Colour(0x246, Line::STATUS_BAR), 0x246);
        }
    }

    // The flashes hold their colours from Start until Stop
    void TestFlashes()
    {
        GameRandom random;
        for (const Id id : {Id::BLACK, Id::WHITE, Id::RED})
        {
            VisualEffect fx;
            fx.Start(id);
            for (int f = 0; f < 300; ++f)
            {
                CHECK(fx.Active());
                CHECK_EQ(fx.Tick(random), 0);
                for (const Line line : {Line::ROOM, Line::OTHER})
                {
                    if (id == Id::BLACK) CHECK_EQ(fx.Colour(0x00E, line), 0x444);
                    if (id == Id::WHITE) CHECK_EQ(fx.Colour(0x00E, line), 0xAAA);
                    if (id == Id::RED) CHECK_EQ(fx.Colour(0xEEE, line), 0x00E);
                }
            }
            fx.Stop();
            CHECK(!fx.Active());
            CHECK_EQ(fx.Colour(0x00E, Line::ROOM), 0x00E);
        }
    }

    void TestNoleOut()
    {
        for (const Id id : {Id::NOLE_OUT, Id::ALT_OUT})
        {
            const Run run = RunEffect(id);
            // Darkened from frames 61, 81 and 101, the room's line alone
            const int dims[][2] = {{0, 0}, {60, 0}, {61, 1}, {80, 1}, {81, 2}, {100, 2}, {101, 3}, {182, 3}};
            for (const auto& [frame, dim] : dims)
            {
                const VisualEffect& fx = run.frames[frame];
                CHECK_EQ(fx.Colour(0xEEE, Line::ROOM), (7 - dim) * 2 * 0x111);
                CHECK_EQ(fx.Colour(0xEEE, Line::OTHER), 0xEEE);
                CHECK_EQ(fx.Colour(0x642, Line::STATUS_BAR), 0x642);
                constexpr int darkened[] = {0x642, 0x420, 0x200, 0x000};
                CHECK_EQ(fx.Colour(0x642, Line::ROOM), darkened[dim]);
                CHECK(!fx.KazaltIndex());
            }
            // The first Kazalt sound as the main loop starts, the warp pad's as the whitening does
            std::vector<int> kazalt, pad;
            for (int f = 0; f < static_cast<int>(run.sounds.size()); ++f)
            {
                if (run.sounds[f] == SoundIds::SND_KAZALT_WARP) kazalt.push_back(f);
                if (run.sounds[f] == SoundIds::SND_WARP_PAD) pad.push_back(f);
                CHECK(run.sounds[f] == 0 || run.sounds[f] == SoundIds::SND_KAZALT_WARP || run.sounds[f] == SoundIds::SND_WARP_PAD);
            }
            CHECK(!kazalt.empty() && kazalt.front() == 183);
            CHECK(pad.size() == 1 && pad.front() == 678);
            CHECK(run.frames[183].KazaltIndex() == 0);
            CHECK(!run.frames[182].KazaltIndex());
            // The strobe's white flashes leave the status bar alone (WhiteFlash: 58 colours)
            int strobes = 0;
            for (int f = 183; f < 678; ++f)
            {
                if (run.frames[f].Colour(0x246, Line::OTHER) != 0x246)
                {
                    ++strobes;
                    CHECK_EQ(run.frames[f].Colour(0x246, Line::STATUS_BAR), 0x246);
                }
            }
            CHECK(strobes > 0);
            // The whitening covers it (all 64 colours): white from the last pass (27 frames in) to
            // the end, as all else
            CHECK(run.frames[704].Colour(0, Line::OTHER) != 0xEEE);
            CHECK(run.frames[690].Colour(0x246, Line::STATUS_BAR) != 0x246);
            for (int f = 705; f < 784; ++f)
            {
                CHECK_EQ(run.frames[f].Colour(0, Line::ROOM), 0xEEE);
                CHECK_EQ(run.frames[f].Colour(0x246, Line::OTHER), 0xEEE);
                CHECK_EQ(run.frames[f].Colour(0x246, Line::STATUS_BAR), 0xEEE);
                CHECK(!run.frames[f].KazaltIndex());
            }
            CHECK_EQ(run.frames[783].Count(), 40);
        }
    }

    void TestNoleIn()
    {
        for (const Id id : {Id::NOLE_IN, Id::ALT_IN})
        {
            const Run run = RunEffect(id);
            // Two white frames, the stars pre-rolled on the second
            for (int f = 0; f < 2; ++f)
            {
                CHECK_EQ(run.frames[f].Colour(0x246, Line::ROOM), 0xEEE);
                CHECK_EQ(run.frames[f].Colour(0x246, Line::OTHER), 0xEEE);
                CHECK_EQ(run.frames[f].Colour(0x246, Line::STATUS_BAR), 0xEEE);
                CHECK(!run.frames[f].KazaltIndex());
            }
            // The status bar comes down from white with the rest, then stays at its own colours
            // through the fade in (which darkens the room's line alone)
            CHECK(run.frames[20].Colour(0x246, Line::STATUS_BAR) != 0x246);
            CHECK_EQ(run.frames[20].Colour(0x246, Line::STATUS_BAR), run.frames[20].Colour(0x246, Line::OTHER));
            for (int f = 40; f < VisualEffect::Duration(id); ++f)
            {
                CHECK_EQ(run.frames[f].Colour(0x246, Line::STATUS_BAR), 0x246);
            }
            CHECK_EQ(run.frames[1].Count(), 40);
            // The Kazalt sound twice every 32 steps of the timer, down from 360: 24 in all
            std::vector<int> kazalt;
            for (int f = 0; f < static_cast<int>(run.sounds.size()); ++f)
            {
                if (run.sounds[f] == SoundIds::SND_KAZALT_WARP) kazalt.push_back(f);
                else CHECK_EQ(run.sounds[f], 0);
            }
            CHECK_EQ(kazalt.size(), 24u);
            CHECK(kazalt.size() == 24 && kazalt[0] == 9 && kazalt[1] == 10 && kazalt[22] == 361 && kazalt[23] == 362);
            // The Kazalt colours on every frame of the main loop (2-362) and the wait after (to 393)
            for (int f = 2; f <= 393; ++f)
            {
                CHECK(run.frames[f].KazaltIndex().has_value());
            }
            CHECK(run.frames[362].KazaltIndex() == 0);
            // Then darkened 3, 2, 1, 0 steps (the room's line), from frames 394, 395, 415 and 435
            const int dims[][2] = {{363, 3}, {393, 3}, {394, 3}, {395, 2}, {414, 2}, {415, 1}, {434, 1}, {435, 0}, {454, 0}};
            for (const auto& [frame, dim] : dims)
            {
                const VisualEffect& fx = run.frames[frame];
                CHECK_EQ(fx.Colour(0xEEE, Line::ROOM), (7 - dim) * 2 * 0x111);
                CHECK_EQ(fx.Colour(0xEEE, Line::OTHER), 0xEEE);
                if (frame >= 394) CHECK(!fx.KazaltIndex());
                CHECK_EQ(fx.Count(), 0);
            }
            CHECK_EQ(run.frames[454].Colour(0x248, Line::ROOM), 0x248);
        }
    }

    void TestSine()
    {
        for (int angle = -256; angle < 512; ++angle)
        {
            CHECK_EQ(VisualEffect::Sine(angle), TableSine(angle));
        }
        CHECK_EQ(VisualEffect::Sine(2), 12);
        CHECK_EQ(VisualEffect::Sine(3), 18);
    }

    void TestRandom()
    {
        GameRandom random;
        CHECK_EQ(random.GetSeed(), 0);
        const int seeds[] = {7, 98, 1281};
        for (const int seed : seeds)
        {
            random.Next(1);
            CHECK_EQ(random.GetSeed(), seed);
        }
        for (const int range : {2, 8, 0x100, 0x1234})
        {
            for (int i = 0; i < 1000; ++i)
            {
                const uint16_t seed = static_cast<uint16_t>(random.GetSeed() * 13 + 7);
                CHECK_EQ(random.Next(range), static_cast<int>((static_cast<uint32_t>(seed) * range) >> 16));
            }
        }
        random.SetSeed(0xFFFF);
        random.OnVBlank();
        CHECK_EQ(random.GetSeed(), 0);
    }

    // The Nole warp frame by frame against the reference model of the asm: the colours shown (the
    // first 58: the game's flashes leave palette line 3's last 6 alone, the engine's flashes don't),
    // the Kazalt pair, the sounds, and the stars
    void TestNoleModel(Id id, uint16_t seed)
    {
        std::array<uint16_t, 64> room{};
        for (std::size_t i = 0; i < room.size(); ++i)
        {
            room[i] = static_cast<uint16_t>((i * 0x2A5 + 0x13B) & 0xEEE);
        }
        const nole_model::Model model(static_cast<int>(id), room, seed);
        const auto& frames = model.Frames();
        CHECK_EQ(frames.size(), static_cast<std::size_t>(VisualEffect::Duration(id)));
        const Run run = RunEffect(id, seed);
        const std::string name = std::to_string(static_cast<int>(id)) + " seed " + std::to_string(seed);
        int mismatched = 0;
        for (std::size_t f = 0; f < std::min(frames.size(), run.frames.size()) && mismatched < 5; ++f)
        {
            const VisualEffect& fx = run.frames[f];
            const nole_model::Frame& expected = frames[f];
            bool same = true;
            for (int i = 0; i < 58; ++i)
            {
                uint16_t colour = fx.Colour(room[i], i < 16 ? Line::ROOM : Line::OTHER);
                if ((i == 13 || i == 14) && fx.KazaltIndex())
                {
                    colour = nole_model::KazaltMarker(*fx.KazaltIndex(), i);
                }
                same &= colour == expected.cram[i];
            }
            const int sound = run.sounds[f];
            same &= expected.sounds.size() == (sound ? 1u : 0u) && (!sound || expected.sounds[0] == sound);
            same &= static_cast<std::size_t>(fx.Count()) == expected.stars.size();
            for (std::size_t s = 0; same && s < expected.stars.size(); ++s)
            {
                same &= fx.Stars()[s].x == expected.stars[s].x && fx.Stars()[s].y == expected.stars[s].y;
            }
            CHECK_MSG(same, "effect " + name + ", frame " + std::to_string(f) + ": not as the model has it");
            mismatched += !same;
        }
    }
}

int main()
{
    TestDurations();
    TestLengths();
    TestTreeWarp();
    TestStatusBar();
    TestFlashes();
    TestNoleOut();
    TestNoleIn();
    TestSine();
    TestRandom();
    for (const Id id : {Id::NOLE_OUT, Id::NOLE_IN, Id::ALT_OUT, Id::ALT_IN})
    {
        for (const uint16_t seed : {0, 1, 0x1234, 0xFFFF})
        {
            TestNoleModel(id, seed);
        }
    }
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
