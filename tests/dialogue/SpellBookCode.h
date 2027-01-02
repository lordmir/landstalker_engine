// tests/dialogue/SpellBookCode.h: a ROM's own SpellBook (script_visualfx.asm: the Destel church's set
// piece) run on the 68000 interpreter (conditions/m68k/Cpu.h), for spellbook_oracle (SpellBookOracle.cpp)
// and dialogue_oracle, which wants only its frames. Everything it calls is the ROM's too (the wave's
// Sine and its table, the palette's steps, Sleep, the DMA queue, the VDP registers' shadows), but for
// WaitUntilVBlank: each is one of the frames, its VBlank's work on the DMA queue (VInt) done here: the
// palette (CRAM), the H-scroll table and VSRAM copied from RAM where their updates were queued, and the
// queue emptied. So a frame can be looked at as the screen shows it. The VDP's ports take every write
// and read 0.
#pragma once

#include "conditions/m68k/Cpu.h"
#include "dialogue/DialogueCode.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace dialogue_code
{
// ram.inc's equates (every release's)
constexpr uint32_t PAL0_BASE = 0xFF0080, H_SCROLL_DATA = 0xFF0100, VSRAM_DATA = 0xFF0500, DMA_OP_QUEUE = 0xFF07D0,
                   PAL0_ACTIVE = 0xFF0ED0, NUM_QUEUED_DMA_OPS = 0xFF0F8D, DMA_OP_QUEUE_PTR = 0xFF0FDA;
constexpr uint32_t SPELL_BOOK_STACK = 0xFFFE00;

class SpellBookMachine : public m68k::Bus
{
public:
    SpellBookMachine(const std::vector<uint8_t>& rom_, const Code& code_) : rom(rom_), program(rom), code(code_) {}

    std::vector<uint8_t> ram = std::vector<uint8_t>(0x10000, 0);
    uint8_t Byte(uint32_t address) const { return ram[address & 0xFFFF]; }
    uint16_t Word(uint32_t address) const { return static_cast<uint16_t>(Byte(address) << 8 | Byte(address + 1)); }
    void Set(uint32_t address, uint16_t word) { Write(address, 2, word); }

    uint32_t Read(uint32_t address, int size) override
    {
        uint32_t value = 0;
        for (int i = 0; i < size; ++i)
        {
            const uint32_t at = (address + static_cast<uint32_t>(i)) & 0xFFFFFF;
            value = value << 8 | (at >= 0xFF0000 ? ram[at - 0xFF0000] : at < rom.size() ? rom[at] : uint8_t{0});
        }
        return value;
    }
    void Write(uint32_t address, int size, uint32_t value) override
    {
        for (int i = 0; i < size; ++i)
        {
            const uint32_t at = (address + static_cast<uint32_t>(i)) & 0xFFFFFF;
            if (at >= 0xFF0000)
            {
                ram[at - 0xFF0000] = static_cast<uint8_t>(value >> (8 * (size - 1 - i)));
            }
        }
    }

    // What the screen shows, as the VBlanks left it
    std::array<uint16_t, 64> cram{};
    std::array<uint16_t, 512> h_scroll{}; // A, B for each line
    std::array<uint16_t, 40> vsram{};

    // SpellBook run whole: its frames. on_frame: called after each's VBlank, with its number
    int Run(const std::function<void(int frame)>& on_frame = {})
    {
        constexpr uint32_t RETURN = 0xF00000;
        constexpr long MAX_STEPS = 20000000;
        m68k::Cpu cpu(program, *this);
        for (std::size_t r = 0; r < 8; ++r)
        {
            cpu.d[r] = 0xA5A50000u + static_cast<uint32_t>(r); // (the caller's, which it saves and doesn't read)
        }
        const auto registers = cpu.d;
        cpu.a[7] = SPELL_BOOK_STACK;
        cpu.a[7] -= 4;
        Write(cpu.a[7], 4, RETURN);
        Write(DMA_OP_QUEUE_PTR, 4, DMA_OP_QUEUE);
        cpu.pc = code.spellbook;
        int frames = 0;
        for (long n = 0; cpu.pc != RETURN; ++n)
        {
            if (n == MAX_STEPS)
            {
                throw m68k::Error(cpu.pc, "runs on without returning");
            }
            if (cpu.pc != code.wait_vblank)
            {
                cpu.Step();
                continue;
            }
            VBlank(cpu.pc);
            if (on_frame)
            {
                on_frame(frames);
            }
            ++frames;
            cpu.pc = cpu.Pop(4);
        }
        if (cpu.d != registers || cpu.a[7] != SPELL_BOOK_STACK)
        {
            throw m68k::Error(cpu.pc, "SpellBook didn't give its caller's registers back");
        }
        return frames;
    }

private:
    // The queued DMA operations (16 bytes each: the length, the source, and the destination, which is
    // one of the three the effect queues)
    void VBlank(uint32_t pc)
    {
        const auto copy = [this](auto& to, uint32_t from)
        {
            for (std::size_t k = 0; k < to.size(); ++k)
            {
                to[k] = Word(from + 2 * static_cast<uint32_t>(k));
            }
        };
        const uint32_t end = Read(DMA_OP_QUEUE_PTR, 4);
        for (uint32_t op = DMA_OP_QUEUE; op < end; op += 16)
        {
            switch (Read(op + 12, 4))
            {
            case 0xC0000080: copy(cram, PAL0_ACTIVE); break;
            case 0x50000083: copy(h_scroll, H_SCROLL_DATA); break;
            case 0x40000090: copy(vsram, VSRAM_DATA); break;
            default: throw m68k::Error(pc, "a DMA of something else queued");
            }
        }
        Write(DMA_OP_QUEUE_PTR, 4, DMA_OP_QUEUE);
        Write(NUM_QUEUED_DMA_OPS, 1, 0);
    }

    const std::vector<uint8_t>& rom;
    m68k::Program program;
    const Code& code;
};
} // namespace dialogue_code
