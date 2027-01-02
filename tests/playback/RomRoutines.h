#ifndef _TESTS_PLAYBACK_ROM_ROUTINES_H_
#define _TESTS_PLAYBACK_ROM_ROUTINES_H_

// What the oracles of a frame's controller input share (ControllerReadOracle.cpp, IceSlideOracle.cpp):
// the routines found in a release's ROM by their code (PlaybackInput, ProcessControlScript), and a
// machine to run them on the 68000 interpreter (conditions/m68k/Cpu.h): the ROM, the RAM and the two
// pads' ports.

#include "InputPlaybackRules.h"
#include "m68k/Cpu.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace rom_routines
{
    // RAM (include/ram.inc), the same in all six releases: the routines' patterns hold them
    constexpr uint32_t RNG = 0xFF0FAA;
    constexpr uint32_t CONTROLLER1 = 0xFF0F8E;
    constexpr uint32_t CONTROLLER_PLAYBACK = 0xFF12DE;
    constexpr uint32_t INPUT_PLAYBACK_ADDR = 0xFF1870;
    constexpr uint32_t PLAYER_ANIMATION = 0xFF1145;
    constexpr uint32_t PLAYER_STATUS = 0xFF1146;
    constexpr uint8_t STATUS_PARALYSIS_BIT = 1 << 2;

    // The table packed as the ROM holds it: each step's buttons and timer, each sequence's $80, the $FF pad
    inline std::vector<uint8_t> Pack(const InputPlaybackRules& rules)
    {
        std::vector<uint8_t> bytes;
        for (const InputPlaybackRules::Sequence& sequence : rules.sequences)
        {
            for (const InputPlaybackRules::Step& step : sequence.steps)
            {
                bytes.push_back(step.buttons);
                bytes.push_back(step.timer);
            }
            bytes.push_back(0x80);
        }
        bytes.push_back(0xFF);
        return bytes;
    }

    // Where the pattern's bytes (-1: any) are, at even addresses
    inline std::vector<std::size_t> FindAll(const std::vector<uint8_t>& rom, const std::vector<int>& pattern)
    {
        std::vector<std::size_t> found;
        for (std::size_t at = 0; at + pattern.size() <= rom.size(); at += 2)
        {
            std::size_t k = 0;
            while (k < pattern.size() && (pattern[k] < 0 || rom[at + k] == pattern[k]))
            {
                ++k;
            }
            if (k == pattern.size())
            {
                found.push_back(at);
            }
        }
        return found;
    }

    // Where the pattern is, if exactly once; else said
    inline std::optional<uint32_t> FindOnce(const std::vector<uint8_t>& rom, const std::vector<int>& pattern, const std::string& release,
                                            const char* routine)
    {
        const auto found = FindAll(rom, pattern);
        if (found.size() != 1)
        {
            std::printf("FAIL %s: %s found %zu times (once wanted)\n", release.c_str(), routine, found.size());
            return std::nullopt;
        }
        return static_cast<uint32_t>(found[0]);
    }

    // PlaybackInput (playbackinput.asm:7-22)
    inline const std::vector<int> PLAYBACK_INPUT = {
        0x48, 0x80, 0x41, 0xFA, -1,   -1,   0x53, 0x40, 0x6B, 0x0A, 0x0C, 0x18, 0x00, 0x80, 0x66, 0xFA, 0x51, 0xC8, 0xFF, 0xF8, 0x13,
        0xD8, 0x00, 0xFF, 0x12, 0xDE, 0x13, 0xD8, 0x00, 0xFF, 0x12, 0xDF, 0x23, 0xC8, 0x00, 0xFF, 0x18, 0x70, 0x4E, 0x75};
    // ProcessControlScript (gameloop.asm:69-106), whole: its bsr.w UpdateControllerInputs any
    inline const std::vector<int> PROCESS_CONTROL_SCRIPT = {
        0x30, 0x39, 0x00, 0xFF, 0x12, 0xDE, 0x67, 0x36, 0x13, 0xF9, 0x00, 0xFF, 0x12, 0xDE, 0x00, 0xFF, 0x0F, 0x8E,
        0x0C, 0x00, 0x00, 0xFE, 0x67, 0x1E, 0x53, 0x00, 0x66, 0x14, 0x20, 0x79, 0x00, 0xFF, 0x18, 0x70, 0x10, 0x18,
        0x6B, 0x12, 0xE1, 0x48, 0x10, 0x18, 0x23, 0xC8, 0x00, 0xFF, 0x18, 0x70, 0x33, 0xC0, 0x00, 0xFF, 0x12, 0xDE,
        0x4E, 0x75, 0x42, 0x79, 0x00, 0xFF, 0x12, 0xDE, 0x4A, 0x39, 0x00, 0xFF, 0x11, 0x45, 0x66, 0x18, 0x61, 0x00,
        -1,   -1,   0x08, 0x39, 0x00, 0x02, 0x00, 0xFF, 0x11, 0x46, 0x67, 0x08, 0x02, 0x39, 0x00, 0x80, 0x00, 0xFF,
        0x0F, 0x8E, 0x4E, 0x75, 0x42, 0x39, 0x00, 0xFF, 0x0F, 0x8E, 0x4E, 0x75};
    // InputPlayback, the table PlaybackInput (at the given address) reads: its lea d16(pc),a0's target
    inline uint32_t PlaybackTable(const std::vector<uint8_t>& rom, uint32_t playback_input)
    {
        return playback_input + 4 + static_cast<uint32_t>(static_cast<int16_t>(rom[playback_input + 4] << 8 | rom[playback_input + 5]));
    }

    // The ROM, the RAM and the pads: a 3-button pad reads ?1CBRLDU with TH set, ?0SA00DU with it
    // clear (active low); an absent pad, or a released one, $FF through its pull-ups but for those 0 bits
    struct Machine : m68k::Bus
    {
        // The pads' data ports (SEGA_CTRL1_DATA_REG, its +2) and the Z80's bus request
        static constexpr uint32_t PAD1_PORT = 0xA10003;
        static constexpr uint32_t PAD2_PORT = 0xA10005;
        static constexpr uint32_t Z80_BUSREQ = 0xA11100;
        static constexpr uint8_t TH = 0x40;

        const std::vector<uint8_t>& rom;
        std::vector<uint8_t> ram = std::vector<uint8_t>(0x10000, 0);
        uint8_t th[2] = {TH, TH};
        uint8_t pad[2] = {0, 0}; // Pressed buttons, SACBRLDU
        int pad_reads = 0;       // The reads of either port
        explicit Machine(const std::vector<uint8_t>& r) : rom(r) {}
        uint8_t Port(int p)
        {
            ++pad_reads;
            const uint8_t raw = static_cast<uint8_t>(~pad[p]);
            if (th[p] & TH)
            {
                return static_cast<uint8_t>(TH | (raw & 0x3F));
            }
            return static_cast<uint8_t>(((raw >> 2) & 0x30) | (raw & 0x03));
        }
        uint8_t Byte(uint32_t at)
        {
            at &= 0xFFFFFF;
            if (at >= 0xFF0000)
            {
                return ram[at & 0xFFFF];
            }
            if (at == PAD1_PORT)
            {
                return Port(0);
            }
            if (at == PAD2_PORT)
            {
                return Port(1);
            }
            if (at == Z80_BUSREQ || at == Z80_BUSREQ + 1)
            {
                return 0; // The Z80's bus granted at once
            }
            return at < rom.size() ? rom[at] : 0;
        }
        uint32_t Read(uint32_t address, int size) override
        {
            uint32_t value = 0;
            for (int i = 0; i < size; ++i)
            {
                value = value << 8 | Byte(address + static_cast<uint32_t>(i));
            }
            return value;
        }
        void Write(uint32_t address, int size, uint32_t value) override
        {
            for (int i = size - 1; i >= 0; --i)
            {
                const uint32_t at = (address + static_cast<uint32_t>(i)) & 0xFFFFFF;
                const uint8_t byte = static_cast<uint8_t>(value);
                value >>= 8;
                if (at >= 0xFF0000)
                {
                    ram[at & 0xFFFF] = byte;
                }
                else if (at == PAD1_PORT)
                {
                    th[0] = byte;
                }
                else if (at == PAD2_PORT)
                {
                    th[1] = byte;
                }
                else if (at != Z80_BUSREQ && at != Z80_BUSREQ + 1)
                {
                    throw std::runtime_error("a write to " + m68k::Hex(at));
                }
            }
        }
    };

    // Runs the routine at entry to its rts
    inline void Call(m68k::Cpu& cpu, uint32_t entry)
    {
        constexpr uint32_t RETURN_SENTINEL = 0xF00000; // No code lives there: a run ends at the rts to it
        constexpr long MAX_STEPS = 200000;
        cpu.a[7] = 0xFFFE00;
        cpu.Push(RETURN_SENTINEL, 4);
        cpu.pc = entry;
        long steps = 0;
        while (cpu.pc != RETURN_SENTINEL)
        {
            cpu.Step();
            if (++steps > MAX_STEPS)
            {
                throw std::runtime_error("no return from " + m68k::Hex(entry));
            }
        }
    }

    inline std::vector<uint8_t> ReadFile(const std::string& path)
    {
        std::ifstream file(path, std::ios::binary);
        return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    }
}

#endif // _TESTS_PLAYBACK_ROM_ROUTINES_H_
