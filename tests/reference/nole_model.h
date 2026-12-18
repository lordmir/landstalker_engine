// tests/reference/nole_model.h: a reference model of the Nole (Kazalt) warp effect (NoleWarp,
// code/graphics/nolewarpfx.asm, and its helpers in nolewarpupdate.asm), the test oracle for
// src/VisualEffect's warp out and in (tests/VisualEffect.cpp). It runs the asm's steps in order on
// a model of its RAM: the 64-colour base and active palettes, the colour RAM the screen shows (the
// active palette as of the last QueueFullPaletteDMA), the stack frame's timer, countdowns, ramp
// and star records, and the sprites last drawn. Every WaitUntilVBlank (Sleep(n) waits n + 1 times,
// FlushDMACopyQueue once) ends a frame: the colour RAM, the stars shown and the sounds queued are
// recorded, and g_RNG moves on by one, as the VBlank interrupt does. It shares no code with the
// engine; its routines are transliterated from the asm (DarkenColour, BrightenColour, WhiteFlash).
// Header-only, C++20, the standard library only. No ROM data: KazaltWarpPalette's pairs are
// written as markers (KazaltMarker), which the test maps back to the engine's KazaltIndex.
//
// One deliberate difference from the asm: the stars' positions are worked out in signed
// arithmetic, as the engine does (the asm's unsigned mulu and sub.b move some off the screen: an
// engine choice, see VisualEffect::AnimateStars).
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace nole_model
{
    // A marker for KazaltWarpPalette's pair n, colour 13 or 14 (bit 12 is no colour's)
    constexpr uint16_t KazaltMarker(int pair, int colour) { return static_cast<uint16_t>(0x1000 | pair << 4 | colour); }

    struct Star
    {
        int x = 0, y = 0; // From the centre, as VisualEffect::Star has them
    };

    struct Frame
    {
        std::array<uint16_t, 64> cram{}; // The colours shown
        std::vector<Star> stars;         // The stars shown
        std::vector<uint8_t> sounds;     // Queued during the frame (trap #0)
    };

    class Model
    {
    public:
        // id: 7 (out), 8 (in), 9 or $A (the same, centred elsewhere); base: g_Pal0Base as the room
        // has it (and the colour RAM before the effect); seed: g_RNG as the effect starts
        Model(int id, const std::array<uint16_t, 64>& room, uint16_t seed) : effect(id), rng(seed)
        {
            base = active = cram = room;
            Run();
        }
        const std::vector<Frame>& Frames() const { return frames; }

    private:
        struct StarRecord
        {
            uint8_t radius = 0, angle = 0, age = 0xFF, rate = 0;
        };

        int effect;
        uint16_t rng;
        std::array<uint16_t, 64> base{}, active{}, cram{}, backup{};
        // DarkenPalette's parameters (g_PaletteDarken*)
        uint16_t darken_current = 0, darken_extent = 0, darken_target = 0;
        // The stack frame
        int timer = 0, star_count = 0, whiten_out = 0, whiten_in = 0;
        uint16_t ramp_level = 0, ramp_step = 0, ramp_max = 0;
        int centre_x = 0, centre_y = 0;
        std::array<StarRecord, 40> star_records{};
        std::vector<Star> sprites; // The star sprites as drawn
        std::vector<uint8_t> sounds;
        std::vector<Frame> frames;

        // SineTable: trunc(256 sin) at 256 steps a turn, from its quarter wave
        static int Sine(int angle)
        {
            static constexpr int16_t quarter[65] = {0, 6, 12, 18, 25, 31, 37, 43, 49, 56, 62, 68, 74, 80, 86, 92, 97, 103,
                109, 115, 120, 126, 131, 136, 142, 147, 152, 157, 162, 167, 171, 176, 181, 185, 189, 193, 197, 201, 205,
                209, 212, 216, 219, 222, 225, 228, 231, 234, 236, 238, 241, 243, 244, 246, 248, 249, 251, 252, 253, 254,
                254, 255, 255, 255, 256};
            angle &= 255;
            if (angle <= 64) return quarter[angle];
            if (angle <= 128) return quarter[128 - angle];
            if (angle <= 192) return -quarter[angle - 128];
            return -quarter[256 - angle];
        }
        int Random(int range)
        {
            rng = static_cast<uint16_t>(rng * 13 + 7);
            return static_cast<int>((static_cast<uint32_t>(rng) * static_cast<uint32_t>(range)) >> 16);
        }
        void WaitUntilVBlank()
        {
            frames.push_back(Frame{cram, sprites, sounds});
            sounds.clear();
            ++rng;
        }
        void Sleep(int d0)
        {
            for (int i = 0; i <= d0; ++i) WaitUntilVBlank();
        }
        void QueueFullPaletteDMA() { cram = active; }

        static uint16_t DarkenColour(uint16_t d0, uint16_t d3, uint16_t d7)
        {
            uint16_t d1 = static_cast<uint16_t>(((d0 & 0x0E00) - d3) & 0x1E00);
            if (d1 >= 0x1000) d1 = d7;
            d3 >>= 4;
            uint16_t d2 = static_cast<uint16_t>(((d0 & 0x00E0) - d3) & 0x01E0);
            if (d2 >= 0x0100) d2 = d7;
            d3 >>= 4;
            uint16_t r = static_cast<uint16_t>(((d0 & 0x000E) - d3) & 0x001E);
            if (r >= 0x0010) r = d7;
            return static_cast<uint16_t>(r | d2 | d1);
        }
        static uint16_t BrightenColour(uint16_t d0, uint16_t d3, uint16_t d7)
        {
            uint16_t d1 = static_cast<uint16_t>(((d0 & 0x0E00) + d3) & 0x1E00);
            if (d1 >= 0x1000) d1 = d7;
            d3 >>= 4;
            d7 >>= 4;
            uint16_t d2 = static_cast<uint16_t>(((d0 & 0x00E0) + d3) & 0x01E0);
            if (d2 >= 0x0100) d2 = d7;
            d3 >>= 4;
            d7 >>= 4;
            uint16_t r = static_cast<uint16_t>(((d0 & 0x000E) + d3) & 0x001E);
            if (r >= 0x0010) r = d7;
            return static_cast<uint16_t>(r | d2 | d1);
        }
        // _darkenPasses: d7 + 1 passes over the first 16 base colours
        void DarkenPasses(int d7)
        {
            for (int pass = 0; pass <= d7; ++pass)
            {
                for (int i = 0; i < 16; ++i) active[i] = DarkenColour(base[i], darken_current, darken_target);
                darken_current = static_cast<uint16_t>(darken_current + darken_extent);
            }
        }
        void FadeStep(int d7)
        {
            DarkenPasses(d7);
            QueueFullPaletteDMA();
        }
        void FadeStepSleep()
        {
            FadeStep(0);
            Sleep(19);
        }
        // WhiteFlash (screenflash.asm): CopyBasePaletteToActivePalette, then 58 colours grey, inverted
        void WhiteFlash()
        {
            active = base;
            for (int i = 0; i <= 0x39; ++i)
            {
                const int hi = active[i] >> 8, lo = active[i] & 0xFF;
                int d0 = (hi & 0xE) + (lo & 0xE) + ((lo >> 4) & 0xE);
                d0 = ~(d0 / 3) & 0xE;
                active[i] = static_cast<uint16_t>(d0 << 8 | d0 << 4 | d0);
            }
        }
        void BrightenPass()
        {
            for (int i = 0; i < 64; ++i) active[i] = BrightenColour(base[i], ramp_level, ramp_max);
            ramp_level = static_cast<uint16_t>(ramp_level + ramp_step);
        }
        void UpdateStar(StarRecord& star)
        {
            if (star.age >= 0xA0)
            {
                star.radius = static_cast<uint8_t>(0x18 + Random(8));
                star.angle = static_cast<uint8_t>(Random(0x100));
                star.age = 0;
                star.rate = static_cast<uint8_t>(2 + Random(2));
            }
            star.radius = static_cast<uint8_t>(star.radius - 2);
            if (star.radius < 0x10) star.radius = 0x10;
        }
        void AnimateStars()
        {
            sprites.clear();
            if (timer < 0x3C) return;
            int d7 = star_count >> 4;
            if (d7 >= 0x27) d7 = 0x27;
            if (effect == 7)
            {
                ++star_count;
            }
            else if (--star_count < 0)
            {
                star_count = 0;
            }
            for (int i = 0; i <= d7; ++i)
            {
                StarRecord& star = star_records[i];
                UpdateStar(star);
                // Signed, unlike the asm (see the top)
                const int a = (Sine(star.angle) * star.radius) >> 8;
                const int b = (Sine(star.angle + 64) * star.radius) >> 8;
                star.age = static_cast<uint8_t>(star.age + star.rate + 1);
                sprites.push_back(Star{a - b + centre_x - 0x120, ((a + b) >> 1) + centre_y - 0xF0 - star.age});
            }
            ++star_count;
        }
        void KazaltFlash()
        {
            const int d0 = timer & 0x1E;
            if (d0 == 0) sounds.push_back(0x6B);
            const int pair = d0 >> 2;
            active[13] = KazaltMarker(pair, 13);
            active[14] = KazaltMarker(pair, 14);
        }
        void ContinueKazaltWarpFx()
        {
            if (timer < 0x172) return;
            if (((timer >> 2) & 3) < 1) WhiteFlash();
            else active = base;
        }
        void OutTick()
        {
            if (timer <= 0x23A)
            {
                ContinueKazaltWarpFx();
                KazaltFlash();
                return;
            }
            if (whiten_out == 0) return;
            if (whiten_out == 0x1C) sounds.push_back(0x4D);
            --whiten_out;
            if ((whiten_out & 3) == 0) BrightenPass();
        }
        void InTick()
        {
            if (whiten_in == 0) return;
            --whiten_in;
            if ((whiten_in & 3) == 0) BrightenPass();
        }

        void Run()
        {
            centre_x = 0x120;
            centre_y = 0xF0;
            if (effect >= 9)
            {
                centre_x = 0x130;
                centre_y = 0xC8;
                effect -= 2;
            }
            backup = base;
            if (effect == 7)
            {
                timer = 0;
                star_count = 0;
                whiten_out = 0x1C;
                whiten_in = 0;
                ramp_level = 0x200; ramp_step = 0x200; ramp_max = 0xE00;
                darken_current = 0x200; darken_extent = 0x200; darken_target = 0;
                Sleep(0x3C);
                FadeStepSleep();
                FadeStepSleep();
                FadeStepSleep();
                Sleep(0x3C);
                base = active;
            }
            else
            {
                timer = 0x168;
                star_count = 0x2020; // The word at $12C
                whiten_out = 0;
                whiten_in = 0x1C;
                ramp_level = 0xC00; ramp_step = 0xFE00; ramp_max = 0xE00;
                darken_current = 0x200; darken_extent = 0x200; darken_target = 0;
                DarkenPasses(2);
                for (int i = 0; i < 16; ++i) base[i] = active[i];
                active.fill(0x0EEE);
                QueueFullPaletteDMA();
                WaitUntilVBlank();
                for (int i = 0; i < 0x3C; ++i) AnimateStars();
            }
            WaitUntilVBlank(); // The star tile
            for (int d7 = effect == 7 ? 0x258 : 0x168; d7 >= 0; --d7)
            {
                AnimateStars();
                InTick();
                OutTick();
                QueueFullPaletteDMA();
                Sleep(0);
                if (effect == 7)
                {
                    int d0 = timer + 1;
                    if (d0 >= 0x1A4) ++d0;
                    timer = d0;
                }
                else if (--timer < 0)
                {
                    timer = 0;
                }
            }
            base = backup;
            if (effect == 7)
            {
                return;
            }
            Sleep(0x1E);
            darken_current = 0xC00; darken_extent = 0xFE00; darken_target = 0;
            FadeStep(3);
            WaitUntilVBlank();
            FadeStepSleep();
            FadeStepSleep();
            FadeStepSleep();
        }
    };
}
