#ifndef _TESTS_SCREENS_TEST_HOST_H_
#define _TESTS_SCREENS_TEST_HOST_H_

// A static screen's owner for the tests (ScreenHost): a pad script, its own random numbers and lag,
// and a record of what the program asked for, each with the frame it was in

#include "ControllerEntropy.h"
#include "GameRandom.h"
#include "screens/ScreenHost.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace screens_test
{
    class TestHost : public screens::ScreenHost
    {
    public:
        // The pad in a frame (g_Controller1State's bits), and the lag
        std::function<uint8_t(long frame)> pad = [](long) { return uint8_t{0}; };
        std::function<screens::Lag(screens::LagSite)> lag = [](screens::LagSite site) { return screens::LagAt(site); };
        GameRandom random;

        // VBlanks so far (g_VBlankCounter): the counters' side of the frames Frame does
        long frame = 0;
        // VBlanks with Friday's step
        long waits = 0;
        bool blanked = false;
        int vints_held = 0;

        struct Read
        {
            long frame;
            uint8_t h;
            bool operator==(const Read&) const = default;
        };
        std::vector<Read> reads;
        struct RoomLevel
        {
            long frame;
            screens::FadeDir dir;
            int level;
            bool operator==(const RoomLevel&) const = default;
        };
        std::vector<RoomLevel> room_levels;
        struct Blanked
        {
            long frame;
            bool on;
            bool operator==(const Blanked&) const = default;
        };
        std::vector<Blanked> blanks;
        struct Sent
        {
            long frame;
            uint16_t word;
            bool operator==(const Sent&) const = default;
        };
        std::vector<Sent> sounds;

        uint8_t ReadPad(uint8_t h) override
        {
            const uint8_t pressed = pad(frame);
            reads.push_back({frame, h});
            random.Add(ControllerEntropy::Add(h, pressed, 0));
            return pressed;
        }
        int Random(int range) override { return random.Next(range); }
        void Sound(uint16_t word) override { sounds.push_back({frame, word}); }
        screens::Lag LagAt(screens::LagSite site) const override { return lag(site); }
        void PendingVint() override { ++vints_held; }
        void RoomFade(screens::FadeDir dir, int level) override { room_levels.push_back({frame, dir, level}); }
        void Blank(bool on) override
        {
            blanks.push_back({frame, on});
            blanked = on;
        }

        // The owner's frame after a Step that returned wait: its VBlanks, a held one first
        void Frame(screens::Wait wait)
        {
            const int vblanks = vints_held + (wait == screens::Wait::VBLANK || wait == screens::Wait::LAG ? 1 : 0);
            vints_held = 0;
            waits += wait == screens::Wait::VBLANK ? 1 : 0;
            for (int i = 0; i < vblanks; ++i)
            {
                random.OnVBlank();
                ++frame;
            }
        }
    };
}

#endif // _TESTS_SCREENS_TEST_HOST_H_
