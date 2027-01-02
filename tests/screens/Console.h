#ifndef _TESTS_SCREENS_CONSOLE_H_
#define _TESTS_SCREENS_CONSOLE_H_

// The oracle machine (ScreenMachine.h) with what of the console a run from its reset vector needs: the
// version register, the pads' ports (three buttons, TH toggled as ReadControllerReg does), the
// cartridge's SRAM and its lock, the TMSS register, the Z80's RAM as the sound driver is copied into it
// (InitZ80Driver reads each byte back), and the instructions the tests' 68000 doesn't have on
// the way (movep.w in QueueDMAOp, move a6,usp in EntryPoint) or can't fetch (g_JmpInstr1's jump in RAM)

#include "ScreenMachine.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace screens_test
{
    class Console : public Machine
    {
    public:
        static constexpr uint32_t SRAM = 0x200000;
        static constexpr uint32_t SRAM_SIZE = 0x4000;

        // The pads by the VBlanks so far (g_Controller1State's bits)
        std::function<uint8_t(int pad, long frame)> pads = [](int, long) { return uint8_t{0}; };
        // Its version register: bit 7 overseas, bit 6 PAL; the low bits not 0: a console with the TMSS
        uint8_t version = 0x81;
        // The reset button: the pads' ports are set up, so EntryPoint leaves its first set-up out
        bool warm = false;
        std::vector<uint8_t> sram = std::vector<uint8_t>(SRAM_SIZE, 0xFF);

        Console(const std::vector<uint8_t>& rom_, const Symbols& symbols_) : Machine(rom_, symbols_)
        {
            // movep.w d0,-3(a6)
            AtEach("QueueDMAOp", 0x018E, 0xFFFD, [this](Machine&) {
                const uint32_t to = cpu.a[6] - 3;
                Write(to, 1, cpu.d[0] >> 8 & 0xFF);
                Write(to + 2, 1, cpu.d[0] & 0xFF);
                cpu.pc += 4;
                return true;
            });
            // move a6,usp: nothing here runs in user mode
            AtEach("EntryPoint", 0x4E66, std::nullopt, [this](Machine&) {
                cpu.pc += 2;
                return true;
            });
            // While the driver is copied its RAM is what was written; then it runs (driver_ready)
            At(symbols("InitZ80Driver"), [this](Machine&) {
                copying = true;
                return false;
            });
            At(symbols("ClearAndInitGraphics"), [this](Machine&) {
                copying = false;
                return false;
            });
            // jmp abs.l
            At(symbols("JmpInstr1"), [this](Machine&) {
                if (Peek(cpu.pc, 2) != 0x4EF9)
                {
                    throw m68k::Error(cpu.pc, "JmpInstr1 isn't a jump");
                }
                cpu.pc = Peek(cpu.pc + 2, 4) & 0xFFFFFF;
                return true;
            });
        }

        uint32_t Read(uint32_t address, int size) override
        {
            const uint32_t a = address & 0xFFFFFF;
            if (a >= 0xA10000 && a < 0xA10020)
            {
                switch (a)
                {
                case 0xA10001:
                    return version;
                case 0xA10003:
                case 0xA10005:
                    return PadByte(a == 0xA10005 ? 1 : 0);
                default:
                    return warm ? 1 : 0; // The ports' control registers
                }
            }
            if (a >= SRAM && a < SRAM + SRAM_SIZE && size == 1)
            {
                return sram[a - SRAM];
            }
            if (a >= 0xA00000 && a < 0xA10000 && copying)
            {
                return z80[a & 0x1FFF];
            }
            return Machine::Read(address, size);
        }
        void Write(uint32_t address, int size, uint32_t value) override
        {
            const uint32_t a = address & 0xFFFFFF;
            if (a == 0xA10003 || a == 0xA10005)
            {
                th[a == 0xA10005 ? 1 : 0] = (value & 0x40) != 0;
                return;
            }
            if ((a >= 0xA10000 && a < 0xA10020) || (a >= 0xA14000 && a < 0xA14004) || a == 0xA130F0 || a == 0xA130F1)
            {
                return;
            }
            if (a >= SRAM && a < SRAM + SRAM_SIZE && size == 1)
            {
                sram[a - SRAM] = static_cast<uint8_t>(value);
                return;
            }
            if (a >= 0xA00000 && a < 0xA10000 && size == 1)
            {
                z80[a & 0x1FFF] = static_cast<uint8_t>(value);
            }
            Machine::Write(address, size, value);
        }

    private:
        std::array<bool, 2> th{true, true};
        std::vector<uint8_t> z80 = std::vector<uint8_t>(0x2000, 0);
        bool copying = false;

        // A pressed button reads 0: with TH high C B Right Left Down Up, low Start A 0 0 Down Up
        uint8_t PadByte(int n) const
        {
            const uint8_t up = static_cast<uint8_t>(~pads(n, frame));
            return th[static_cast<std::size_t>(n)] ? static_cast<uint8_t>(0x40 | (up & 0x3F)) : static_cast<uint8_t>((up >> 2 & 0x30) | (up & 0x03));
        }

        // A hook at each of the routine's instructions of these words
        void AtEach(const char* routine, uint16_t word, std::optional<uint16_t> next, const Hook& hook)
        {
            const uint32_t entry = symbols(routine);
            bool found = false;
            for (uint32_t at = entry; at < entry + 0x80; at += 2)
            {
                if (RomWord(at) == word && (!next || RomWord(at + 2) == *next))
                {
                    At(at, hook);
                    found = true;
                }
            }
            if (!found)
            {
                throw std::runtime_error(std::string(routine) + " hasn't the instruction " + m68k::Hex(word));
            }
        }
    };
}

#endif // _TESTS_SCREENS_CONSOLE_H_
