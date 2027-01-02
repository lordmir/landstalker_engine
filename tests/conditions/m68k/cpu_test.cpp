// tests/conditions/m68k/cpu_test.cpp: the oracle's 68000 interpreter (Cpu.h) on hand-assembled
// instructions, its results and condition codes worked out from the M68000 Programmer's Reference
// Manual (among them (xxx).w's sign extension, every condition on every N Z V C, and LINK/UNLK's
// frames); and the encodings it must refuse. Needs no ROM: run by ctest.
#include "Cpu.h"

#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace m68k;

namespace
{
    int failures = 0;
    int checks = 0;
    std::string current;

    void Expect(bool condition, const std::string& what)
    {
        ++checks;
        if (!condition)
        {
            ++failures;
            std::cout << "FAIL " << current << ": " << what << "\n";
        }
    }

    constexpr uint32_t CODE = 0x200;
    constexpr uint32_t RAM = 0xFF0000;

    // A ROM of code words at $200, the trap #0 vector at $80, and 64 KiB of RAM at $FF0000
    class Machine : public Bus
    {
    public:
        std::vector<uint8_t> rom = std::vector<uint8_t>(0x1000, 0);
        std::vector<uint8_t> ram = std::vector<uint8_t>(0x10000, 0);
        std::unique_ptr<Program> program;
        std::unique_ptr<Cpu> cpu;

        explicit Machine(std::initializer_list<uint16_t> code, std::initializer_list<uint16_t> trap0 = {})
        {
            Put(CODE, code);
            if (trap0.size())
            {
                Put(0x80, {0x0000, 0x0800});
                Put(0x800, trap0);
            }
            program = std::make_unique<Program>(rom);
            cpu = std::make_unique<Cpu>(*program, *this);
            cpu->pc = CODE;
            cpu->a[7] = RAM + 0x8000;
        }
        void Put(uint32_t address, std::initializer_list<uint16_t> words)
        {
            for (uint16_t w : words)
            {
                rom[address] = static_cast<uint8_t>(w >> 8);
                rom[address + 1] = static_cast<uint8_t>(w);
                address += 2;
            }
        }
        uint32_t Read(uint32_t address, int size) override
        {
            Aligned(address, size);
            uint32_t value = 0;
            for (int i = 0; i < size; ++i)
            {
                value = (value << 8) | Byte((address + static_cast<uint32_t>(i)) & 0xFFFFFF);
            }
            return value;
        }
        void Write(uint32_t address, int size, uint32_t value) override
        {
            Aligned(address, size);
            address &= 0xFFFFFF;
            for (int i = 0; i < size; ++i)
            {
                ram.at(address + static_cast<uint32_t>(i) - RAM) = static_cast<uint8_t>(value >> (8 * (size - 1 - i)));
            }
        }
        // The 68000's address error: a word or long at an odd address
        void Aligned(uint32_t address, int size) const
        {
            if (size > 1 && (address & 1))
            {
                throw Error(cpu->pc, "address error at " + Hex(address & 0xFFFFFF, 6));
            }
        }
        uint8_t Byte(uint32_t address)
        {
            return address < rom.size() ? rom[address] : ram.at(address - RAM);
        }
        void Steps(int n)
        {
            for (int i = 0; i < n; ++i)
            {
                cpu->Step();
            }
        }
        // X N Z V C as a string, e.g. "-N--C"
        std::string Ccr() const
        {
            std::string s;
            s += cpu->Flag(CCR_X) ? 'X' : '-';
            s += cpu->Flag(CCR_N) ? 'N' : '-';
            s += cpu->Flag(CCR_Z) ? 'Z' : '-';
            s += cpu->Flag(CCR_V) ? 'V' : '-';
            s += cpu->Flag(CCR_C) ? 'C' : '-';
            return s;
        }
    };

    std::string HexOf(uint32_t v)
    {
        return Hex(v);
    }

    // One instruction on d0 (and d1), its result and flags
    void Alu(const std::string& name, std::initializer_list<uint16_t> code, uint32_t d0, uint32_t d1, uint32_t want_d0,
             const std::string& want_ccr, uint16_t ccr_before = 0)
    {
        current = name;
        Machine m(code);
        m.cpu->d[0] = d0;
        m.cpu->d[1] = d1;
        m.cpu->sr = static_cast<uint16_t>(0x2700 | ccr_before);
        m.Steps(1);
        Expect(m.cpu->d[0] == want_d0, "d0 " + HexOf(m.cpu->d[0]) + ", expected " + HexOf(want_d0));
        Expect(m.Ccr() == want_ccr, "ccr " + m.Ccr() + ", expected " + want_ccr);
    }

    void Arithmetic()
    {
        Alu("moveq #-1,d0", {0x70FF}, 0, 0, 0xFFFFFFFF, "-N---");
        Alu("moveq #0,d0 keeps X", {0x7000}, 5, 0, 0, "X-Z--", CCR_X);
        // cmpi.b #$0E,d0: $0D - $0E borrows
        Alu("cmpi.b #$0E,d0 ($0D)", {0x0C00, 0x000E}, 0x0D, 0, 0x0D, "-N--C");
        Alu("cmpi.b #$0E,d0 ($0E)", {0x0C00, 0x000E}, 0x120E, 0, 0x120E, "--Z--");
        Alu("cmpi.b #$80,d0 ($7F): overflow", {0x0C00, 0x0080}, 0x7F, 0, 0x7F, "-N-VC");
        Alu("cmpi.w #$7F7F,d0 ($7F7F)", {0x0C40, 0x7F7F}, 0xFFFF7F7F, 0, 0xFFFF7F7F, "--Z--");
        Alu("cmpi.w #$1819,d0 ($1818)", {0x0C40, 0x1819}, 0x1818, 0, 0x1818, "-N--C");
        Alu("cmp.b d1,d0 does not touch X", {0xB001}, 0x01, 0x02, 0x01, "XN--C", CCR_X);
        Alu("add.w d1,d0 overflow", {0xD041}, 0x7FFF, 1, 0x8000, "-N-V-");
        Alu("add.b d1,d0 carry", {0xD001}, 0x12FF, 1, 0x1200, "X-Z-C");
        Alu("sub.b d1,d0 borrow", {0x9001}, 0x00, 1, 0xFF, "XN--C");
        Alu("subi.b #$13,d0", {0x0400, 0x0013}, 0x15, 0, 0x02, "-----");
        Alu("subq.b #1,d0", {0x5300}, 0x00, 0, 0xFF, "XN--C");
        Alu("addq.l #8,d0 (3 bits 000 = 8)", {0x5080}, 0xFFFFFFF8, 0, 0, "X-Z-C");
        Alu("andi.b #$3F,d0", {0x0200, 0x003F}, 0xFFCE, 0, 0xFF0E, "X----", CCR_X | CCR_C | CCR_V);
        Alu("andi.w #$FF,d0", {0x0240, 0x00FF}, 0xABCD1234, 0, 0xABCD0034, "-----");
        Alu("ori.b #$80,d0", {0x0000, 0x0080}, 0, 0, 0x80, "-N---");
        Alu("eor.b d1,d0", {0xB300}, 0xF0, 0xFF, 0x0F, "-----");
        Alu("neg.b d0", {0x4400}, 1, 0, 0xFF, "XN--C");
        Alu("neg.b d0 of 0", {0x4400}, 0, 0, 0, "--Z--");
        Alu("not.w d0", {0x4640}, 0x00FF, 0, 0xFF00, "-N---");
        Alu("clr.w d0", {0x4240}, 0x12345678, 0, 0x12340000, "--Z--");
        Alu("tst.b d0", {0x4A00}, 0x80, 0, 0x80, "-N---", CCR_C);
        Alu("ext.w d0", {0x4880}, 0x1280, 0, 0xFF80, "-N---");
        Alu("ext.l d0", {0x48C0}, 0x8000, 0, 0xFFFF8000, "-N---");
        Alu("swap d0", {0x4840}, 0x12345678, 0, 0x56781234, "-----");
        Alu("mulu.w d1,d0", {0xC0C1}, 0xFFFF, 0xFFFF, 0xFFFE0001, "-N---");
        Alu("muls.w d1,d0", {0xC1C1}, 0xFFFF, 0x0002, 0xFFFFFFFE, "-N---");
        Alu("exg d0,d1", {0xC141}, 1, 2, 2, "-----");
        // DIVU/DIVS: remainder:quotient; an overflow leaves d0 and sets V (and N), X kept
        Alu("divu.w d1,d0", {0x80C1}, 100007, 10, (7u << 16) | 10000, "-----");
        Alu("divu.w #$100,d0 (combat.asm:915)", {0x80FC, 0x0100}, 0x12345, 0, (0x45u << 16) | 0x123, "-----");
        Alu("divu.w #$A,d0 of 0", {0x80FC, 0x000A}, 0, 0, 0, "X-Z--", CCR_X | CCR_C);
        Alu("divu.w d1,d0 quotient $8000", {0x80C1}, 0x10000, 2, 0x8000, "-N---");
        Alu("divu.w d1,d0 overflow", {0x80C1}, 0x10000, 1, 0x10000, "XN-V-", CCR_X | CCR_Z | CCR_C);
        Alu("divu.w d1,d0 overflow (largest)", {0x80C1}, 0xFFFFFFFF, 0xFFFF, 0xFFFFFFFF, "-N-V-");
        Alu("divu.w d1,d0 just fits", {0x80C1}, 0xFFFE0001, 0xFFFF, 0xFFFF, "-N---");
        Alu("divs.w d1,d0", {0x81C1}, static_cast<uint32_t>(-7), 2, (0xFFFFu << 16) | 0xFFFD, "-N---");
        Alu("divs.w d1,d0 negative divisor", {0x81C1}, 7, static_cast<uint32_t>(-2), (1u << 16) | 0xFFFD, "-N---");
        Alu("divs.w d1,d0 overflow", {0x81C1}, 0x8000, 1, 0x8000, "-N-V-");
        Alu("divs.w d1,d0 -$8000 fits", {0x81C1}, static_cast<uint32_t>(-0x10000), 2, 0x8000, "-N---");
        Alu("seq d0 (Z set)", {0x57C0}, 0x1200, 0, 0x12FF, "--Z--", CCR_Z);
        Alu("seq d0 (Z clear)", {0x57C0}, 0x12FF, 0, 0x1200, "-----");
        // Shifts: C (and X) is the last bit out; ASL sets V when the sign changes on the way
        Alu("lsl.w #2,d0", {0xE548}, 0x4001, 0, 0x0004, "X---C");
        Alu("lsr.b #1,d0", {0xE208}, 0x03, 0, 0x01, "X---C");
        Alu("lsr.w d1,d0 by 0 keeps X, clears C", {0xE268}, 0x8000, 0, 0x8000, "XN---", CCR_X | CCR_C);
        Alu("asr.w #1,d0", {0xE240}, 0x8001, 0, 0xC000, "XN--C");
        Alu("asl.w #1,d0 overflow", {0xE340}, 0x4000, 0, 0x8000, "-N-V-");
        Alu("asl.b #2,d0 no overflow", {0xE500}, 0xE0, 0, 0x80, "XN--C");
        Alu("rol.b #1,d0 leaves X", {0xE318}, 0x81, 0, 0x03, "----C");
        Alu("ror.w #4,d0", {0xE858}, 0x1234, 0, 0x4123, "-----");
        // Bit operations: Z is the bit's old value inverted; on a register, the bit number is mod 32
        Alu("btst #3,d0 (set)", {0x0800, 0x0003}, 0x08, 0, 0x08, "-----", CCR_Z);
        Alu("btst #3,d0 (clear)", {0x0800, 0x0003}, 0xF7, 0, 0xF7, "--Z--");
        Alu("bset #31,d0", {0x08C0, 0x001F}, 0, 0, 0x80000000, "--Z--");
        Alu("bclr d1,d0 (d1 = 33: bit 1)", {0x0380}, 0x03, 33, 0x01, "-----");
        Alu("bchg #0,d0", {0x0840, 0x0000}, 0x01, 0, 0x00, "-----");
    }

    void Memory()
    {
        {
            current = "move.w (a0)+,d0; tst.w -(a0); cmp.b $39(a0),d0";
            Machine m({0x3018, 0x4A60, 0xB028, 0x0039});
            m.cpu->a[0] = RAM + 0x100;
            m.ram[0x100] = 0x80;
            m.ram[0x101] = 0x7E;
            m.ram[0x139] = 0x7E;
            m.Steps(1);
            Expect(m.cpu->d[0] == 0x807E && m.cpu->a[0] == RAM + 0x102 && m.Ccr() == "-N---", "move.w (a0)+");
            m.Steps(1);
            Expect(m.cpu->a[0] == RAM + 0x100 && m.Ccr() == "-N---", "tst.w -(a0)");
            m.Steps(1);
            Expect(m.Ccr() == "--Z--", "cmp.b $39(a0),d0: " + m.Ccr());
        }
        {
            // HandleProgressDependentDialogue's merge loop
            current = "cmpm.b (a1)+,(a0)+; cmpm.w (a0)+,(a1)+; cmpm.b (a7)+,(a7)+";
            Machine m({0xB109, 0xB348, 0xBF0F});
            m.cpu->a[0] = RAM + 0x10;
            m.cpu->a[1] = RAM + 0x20;
            m.ram[0x10] = 5;
            m.ram[0x20] = 7;
            m.ram[0x12] = 0x12;
            m.ram[0x13] = 0x34;
            m.ram[0x22] = 0x12;
            m.ram[0x23] = 0x34;
            m.Steps(1);
            Expect(m.cpu->a[0] == RAM + 0x11 && m.cpu->a[1] == RAM + 0x21 && m.Ccr() == "-N--C", "cmpm.b: 5 - 7, " + m.Ccr());
            m.cpu->a[0] = RAM + 0x12;
            m.cpu->a[1] = RAM + 0x22;
            m.Steps(1);
            Expect(m.cpu->a[0] == RAM + 0x14 && m.cpu->a[1] == RAM + 0x24 && m.Ccr() == "--Z--", "cmpm.w: equal, " + m.Ccr());
            const uint32_t sp = m.cpu->a[7];
            m.Steps(1);
            Expect(m.cpu->a[7] == sp + 4, "cmpm.b on a7 keeps it even");
        }
        {
            current = "bset #7,(a0); bclr d1,(a0); bclr #7,$A0(a0)";
            Machine m({0x08D0, 0x0007, 0x0390, 0x08A8, 0x0007, 0x00A0});
            m.cpu->a[0] = RAM + 0x10;
            m.cpu->d[1] = 9; // mod 8 on memory: bit 1
            m.ram[0x10] = 0x02;
            m.ram[0xB0] = 0x80;
            m.Steps(1);
            Expect(m.ram[0x10] == 0x82 && m.Ccr() == "--Z--", "bset");
            m.Steps(1);
            Expect(m.ram[0x10] == 0x80 && m.Ccr() == "-----", "bclr d1 (bit 9 mod 8)");
            m.Steps(1);
            Expect(m.ram[0xB0] == 0x00 && m.Ccr() == "-----", "bclr #7 with a displacement");
        }
        {
            current = "lea; move.b to (abs).l; tst.l (abs).l; cmpi.w #imm,(abs).l";
            Machine m({0x43E8, 0x0010, 0x13FC, 0x007F, 0x00FF, 0x0020, 0x4AB9, 0x00FF, 0x0020, 0x0C79, 0x7F00,
                       0x00FF, 0x0020});
            m.cpu->a[0] = RAM;
            m.Steps(1);
            Expect(m.cpu->a[1] == RAM + 0x10, "lea $10(a0),a1");
            m.Steps(1);
            Expect(m.ram[0x20] == 0x7F, "move.b #$7F,($FF0020).l");
            m.Steps(1);
            Expect(m.Ccr() == "-----", "tst.l: " + m.Ccr());
            m.Steps(1);
            Expect(m.Ccr() == "--Z--", "cmpi.w #$7F00: " + m.Ccr());
        }
        {
            current = "indexed: move.b $02(a0,d0.w),d1";
            Machine m({0x1230, 0x0002});
            m.cpu->a[0] = RAM + 0x100;
            m.cpu->d[0] = 0x0001FFFE; // .w: -2
            m.ram[0x100] = 0x55;
            m.Steps(1);
            Expect((m.cpu->d[1] & 0xFF) == 0x55, "sign-extended word index");
        }
        {
            current = "movem.l d0-d1/a0,-(sp); movem.l (sp)+,d0-d1/a0";
            Machine m({0x48E7, 0xC080, 0x7000, 0x7200, 0x91C8, 0x4CDF, 0x0103});
            m.cpu->d[0] = 0x11111111;
            m.cpu->d[1] = 0x22222222;
            m.cpu->a[0] = 0x33333333;
            const uint32_t sp = m.cpu->a[7];
            m.Steps(1);
            Expect(m.cpu->a[7] == sp - 12, "predecrement");
            Expect(m.Read(sp - 12, 4) == 0x11111111 && m.Read(sp - 8, 4) == 0x22222222 && m.Read(sp - 4, 4) == 0x33333333,
                   "d0 lowest, a0 highest");
            m.Steps(3); // moveq #0,d0; moveq #0,d1; suba.l a0,a0
            Expect(m.cpu->a[0] == 0, "suba.l a0,a0");
            m.Steps(1);
            Expect(m.cpu->d[0] == 0x11111111 && m.cpu->d[1] == 0x22222222 && m.cpu->a[0] == 0x33333333 && m.cpu->a[7] == sp,
                   "restored");
        }
        {
            current = "movem.w (a0)+,d1 sign-extends";
            Machine m({0x4C98, 0x0002});
            m.cpu->a[0] = RAM;
            m.ram[0] = 0x80;
            m.Steps(1);
            Expect(m.cpu->d[1] == 0xFFFF8000 && m.cpu->a[0] == RAM + 2, Hex(m.cpu->d[1]));
        }
    }

    void ControlFlow()
    {
        {
            // moveq #2,d7; loop: addq.b #1,d0; dbf d7,loop
            current = "dbf";
            Machine m({0x7E02, 0x5200, 0x51CF, 0xFFFC});
            m.Steps(1 + 3 * 2);
            Expect((m.cpu->d[0] & 0xFF) == 3 && (m.cpu->d[7] & 0xFFFF) == 0xFFFF && m.cpu->pc == CODE + 8,
                   "three times round, then out with d7 $FFFF");
        }
        {
            // tst.w (a0)+; dbeq d0,-4: stops on a zero word
            current = "dbeq";
            Machine m({0x4A58, 0x57C8, 0xFFFC});
            m.cpu->a[0] = RAM;
            m.cpu->d[0] = 3;
            m.ram[1] = 1; // word 0: $0001, word 1: $0000
            m.Steps(4);
            Expect(m.cpu->a[0] == RAM + 4 && (m.cpu->d[0] & 0xFFFF) == 2 && m.cpu->pc == CODE + 6, "out on the zero word");
        }
        {
            // bcs.s +2 taken on carry; bne.w; bra.s; bpl not taken
            current = "Bcc";
            Machine m({0x6502, 0x4E71, 0x6600, 0x0004, 0x4E71, 0x6AFE});
            m.cpu->sr = 0x2700 | CCR_C | CCR_N;
            std::vector<std::pair<uint32_t, bool>> seen;
            m.cpu->on_branch = [&](const Instr& in, bool taken) { seen.push_back({in.pc, taken}); };
            m.Steps(1);
            Expect(m.cpu->pc == CODE + 4, "bcs.s taken");
            m.Steps(1);
            Expect(m.cpu->pc == CODE + 10, "bne.w taken (Z clear)");
            m.Steps(1);
            Expect(m.cpu->pc == CODE + 12, "bpl.s not taken (N set)");
            Expect(seen.size() == 3 && seen[0].second && seen[1].second && !seen[2].second, "branch events");
        }
        {
            // jsr (abs).l; ... ; rts; jmp (pc,d0.w) through a table of bra.w
            current = "jsr/rts, jmp table(pc,d0.w)";
            Machine m({0x4EB9, 0x0000, 0x0220, 0x4E71});
            m.Put(0x220, {0x7004, 0x4EFB, 0x0002, 0x6000, 0x0010, 0x6000, 0x0020});
            const uint32_t sp = m.cpu->a[7];
            m.Steps(1);
            Expect(m.cpu->pc == 0x220 && m.cpu->a[7] == sp - 4 && m.Read(sp - 4, 4) == CODE + 6, "jsr pushes the return");
            m.Steps(2);
            Expect(m.cpu->pc == 0x22A, "jmp lands on the second entry");
            m.Steps(1);
            Expect(m.cpu->pc == 0x22C + 0x20, "bra.w");
        }
        {
            // trap #0 with an inline word, the game's handler shape (startup.asm:276-294), then rte
            current = "trap #0 and its inline word";
            Machine m({0x4E40, 0x0059, 0x4E71},
                      {0x48E7, 0xC080, 0x206F, 0x000E, 0x3210, 0x54AF, 0x000E, 0x4CDF, 0x0103, 0x4E73});
            const uint32_t sp = m.cpu->a[7];
            int traps = 0, rtes = 0;
            m.cpu->on_trap = [&](const Instr&) { ++traps; };
            m.cpu->on_rte = [&](const Instr&) { ++rtes; };
            m.cpu->sr = 0x2700 | CCR_C;
            m.Steps(1);
            Expect(m.cpu->pc == 0x800 && m.cpu->a[7] == sp - 6, "vector $80, pc and sr pushed");
            m.Steps(6);
            Expect(m.cpu->pc == CODE + 4 && m.cpu->a[7] == sp && traps == 1 && rtes == 1, "returns past the word");
            Expect((m.cpu->d[1] & 0xFFFF) == 0 && m.Ccr() == "----C", "registers and ccr restored");
        }
        {
            current = "ori/andi to ccr";
            Machine m({0x003C, 0x0001, 0x023C, 0x00FE});
            m.Steps(1);
            Expect(m.Ccr() == "----C", "ori #1,ccr sets carry (_met)");
            m.Steps(1);
            Expect(m.Ccr() == "-----", "andi #$FE,ccr clears it");
        }
        {
            // ReadControllerInput's (systemutil.asm:50-59) and the VDP copies' masking
            current = "sr moves";
            Machine m({0x40C5, 0x007C, 0x0700, 0x46C5, 0x44FC, 0x0013, 0x46FC, 0x2300, 0x027C, 0xF8FF, 0x0A7C, 0x0001,
                       0x40E7, 0x46DF});
            m.cpu->sr = 0x2304;
            m.Steps(1);
            Expect((m.cpu->d[5] & 0xFFFF) == 0x2304, "move sr,d5: " + HexOf(m.cpu->d[5]));
            m.Steps(1);
            Expect(m.cpu->sr == 0x2704, "ori #$700,sr masks interrupts");
            m.Steps(1);
            Expect(m.cpu->sr == 0x2304, "move d5,sr restores it");
            m.Steps(1);
            Expect(m.cpu->sr == 0x2313 && m.Ccr() == "X--VC", "move #$13,ccr keeps the system byte");
            m.Steps(1);
            Expect(m.cpu->sr == 0x2300, "move #$2300,sr");
            m.Steps(1);
            Expect(m.cpu->sr == 0x2000, "andi #$F8FF,sr");
            m.Steps(1);
            Expect(m.cpu->sr == 0x2001, "eori #1,sr");
            const uint32_t sp = m.cpu->a[7];
            m.Steps(1);
            Expect(m.cpu->a[7] == sp - 2 && m.Read(sp - 2, 2) == 0x2001, "move sr,-(sp)");
            m.cpu->sr = 0x2700;
            m.Steps(1);
            Expect(m.cpu->a[7] == sp && m.cpu->sr == 0x2001, "move (sp)+,sr");
        }
        {
            // The SR's undefined bits stay 0 whatever is written, the CCR's top three too (PRM 1.3.2)
            current = "sr and ccr undefined bits";
            Machine m({0x44FC, 0x00FF, 0x007C, 0xFFFF, 0x46FC, 0x2000, 0x0A7C, 0x58E0, 0x46FC, 0xFFFF});
            m.cpu->sr = 0x2300;
            m.Steps(1);
            Expect(m.cpu->sr == 0x231F, "move #$FF,ccr sets the five flags alone: " + HexOf(m.cpu->sr));
            m.Steps(1);
            Expect(m.cpu->sr == 0xA71F, "ori #$FFFF,sr sets the defined bits alone: " + HexOf(m.cpu->sr));
            m.Steps(2);
            Expect(m.cpu->sr == 0x2000, "eori #$58E0,sr changes no undefined bit: " + HexOf(m.cpu->sr));
            m.Steps(1);
            Expect(m.cpu->sr == 0xA71F, "move #$FFFF,sr sets the defined bits alone: " + HexOf(m.cpu->sr));
        }
        for (const auto& [op, name] : {std::pair<uint16_t, const char*>{0x80C1, "divu"}, {0x81C1, "divs"}})
        {
            current = std::string(name) + " by zero";
            Machine m({op});
            bool threw = false;
            try
            {
                m.Steps(1);
            }
            catch (const Error&)
            {
                threw = true;
            }
            Expect(threw, "a divide by zero throws (the trap isn't modelled)");
        }
    }

    // LINK An,#d16 and UNLK An (PRM 4-111, 4-194), DisplayIslandMap's and the title's loc_399CC's
    // frames: the old An pushed, An the frame, SP moved by the signed displacement; then back. The
    // flags are untouched, and an odd SP or frame is the address error.
    void Frames()
    {
        constexpr uint32_t SP = RAM + 0x8000;
        const auto long_at = [](Machine& m, uint32_t address) { return m.Read(address, 4); };
        {
            current = "link a6,#-$1E";
            Machine m({0x4E56, 0xFFE2});
            m.cpu->a[6] = 0x12345678;
            m.cpu->sr = static_cast<uint16_t>(0x2700 | CCR_X | CCR_Z | CCR_C);
            m.Steps(1);
            Expect(m.cpu->a[6] == SP - 4, "a6 " + HexOf(m.cpu->a[6]));
            Expect(m.cpu->a[7] == SP - 4 - 0x1E, "sp " + HexOf(m.cpu->a[7]));
            Expect(long_at(m, SP - 4) == 0x12345678, "old a6 at " + HexOf(SP - 4) + ": " + HexOf(long_at(m, SP - 4)));
            Expect(m.Ccr() == "X-Z-C", "ccr " + m.Ccr());
            Expect(m.cpu->pc == CODE + 4, "pc " + HexOf(m.cpu->pc));
            Expect(m.program->At(CODE).length == 4, "4 bytes");
        }
        {
            current = "link a5,#$10 (a positive displacement)";
            Machine m({0x4E55, 0x0010});
            m.cpu->a[5] = 0xFF1234;
            m.cpu->sr = static_cast<uint16_t>(0x2700 | CCR_N | CCR_V);
            m.Steps(1);
            Expect(m.cpu->a[5] == SP - 4, "a5 " + HexOf(m.cpu->a[5]));
            Expect(m.cpu->a[7] == SP - 4 + 0x10, "sp " + HexOf(m.cpu->a[7]));
            Expect(long_at(m, SP - 4) == 0xFF1234, "old a5 " + HexOf(long_at(m, SP - 4)));
            Expect(m.Ccr() == "-N-V-", "ccr " + m.Ccr());
        }
        {
            current = "link sp,#-8";
            Machine m({0x4E57, 0xFFF8});
            m.Steps(1);
            Expect(long_at(m, SP - 4) == SP - 4, "stores the decremented sp: " + HexOf(long_at(m, SP - 4)));
            Expect(m.cpu->a[7] == SP - 4 - 8, "sp " + HexOf(m.cpu->a[7]));
        }
        {
            current = "unlk a6";
            Machine m({0x4E5E});
            m.cpu->a[6] = RAM + 0x7000;
            m.Write(RAM + 0x7000, 4, 0xCAFEBABE);
            m.cpu->sr = static_cast<uint16_t>(0x2700 | CCR_Z);
            m.Steps(1);
            Expect(m.cpu->a[6] == 0xCAFEBABE, "a6 " + HexOf(m.cpu->a[6]));
            Expect(m.cpu->a[7] == RAM + 0x7004, "sp " + HexOf(m.cpu->a[7]));
            Expect(m.Ccr() == "--Z--", "ccr " + m.Ccr());
            Expect(m.cpu->pc == CODE + 2 && m.program->At(CODE).length == 2, "pc " + HexOf(m.cpu->pc));
        }
        {
            current = "unlk sp";
            Machine m({0x4E5F});
            m.cpu->a[7] = RAM + 0x7000;
            m.Write(RAM + 0x7000, 4, RAM + 0x6000);
            m.Steps(1);
            Expect(m.cpu->a[7] == RAM + 0x6004, "sp: the long at sp, plus 4: " + HexOf(m.cpu->a[7]));
        }
        {
            // link a6,#-4; link a5,#-8; move.w #$1234,-2(a6); move.w #$5678,-8(a5); unlk a5; unlk a6
            current = "nested frames";
            Machine m({0x4E56, 0xFFFC, 0x4E55, 0xFFF8, 0x3D7C, 0x1234, 0xFFFE, 0x3B7C, 0x5678, 0xFFF8, 0x4E5D, 0x4E5E});
            m.cpu->a[5] = 0x55555555;
            m.cpu->a[6] = 0x66666666;
            m.Steps(4);
            Expect(m.cpu->a[6] == SP - 4 && m.cpu->a[5] == SP - 4 - 4 - 4, "frames " + HexOf(m.cpu->a[6]) + ", " + HexOf(m.cpu->a[5]));
            Expect(m.cpu->a[7] == SP - 4 - 4 - 4 - 8, "sp " + HexOf(m.cpu->a[7]));
            Expect(m.Read(SP - 6, 2) == 0x1234 && m.Read(SP - 20, 2) == 0x5678, "locals in their frames");
            Expect(long_at(m, SP - 4) == 0x66666666 && long_at(m, SP - 12) == 0x55555555, "each frame holds its register's old value");
            m.Steps(1);
            Expect(m.cpu->a[5] == 0x55555555 && m.cpu->a[7] == SP - 8, "unlk a5: a5 " + HexOf(m.cpu->a[5]) + ", sp " + HexOf(m.cpu->a[7]));
            m.Steps(1);
            Expect(m.cpu->a[6] == 0x66666666 && m.cpu->a[7] == SP, "unlk a6: a6 " + HexOf(m.cpu->a[6]) + ", sp " + HexOf(m.cpu->a[7]));
        }
        const auto faults = [](Machine& m) {
            try
            {
                m.Steps(1);
            }
            catch (const Unsupported&)
            {
                return false;
            }
            catch (const Error&)
            {
                return true;
            }
            return false;
        };
        {
            current = "link a6 with an odd sp";
            Machine m({0x4E56, 0xFFF0});
            m.cpu->a[7] = SP + 1;
            Expect(faults(m), "an address error");
        }
        {
            current = "unlk a6 with an odd frame";
            Machine m({0x4E5E});
            m.cpu->a[6] = RAM + 0x7001;
            Expect(faults(m), "an address error");
        }
        current = "link/unlk text";
        Machine m({0x4E56, 0xFFE2, 0x4E5E, 0x4E57, 0x0008});
        Expect(Disassemble(m.program->At(CODE)) == "link\ta6,#-$1E", Disassemble(m.program->At(CODE)));
        Expect(Disassemble(m.program->At(CODE + 4)) == "unlk\ta6", Disassemble(m.program->At(CODE + 4)));
        Expect(Disassemble(m.program->At(CODE + 6)) == "link\tsp,#$8", Disassemble(m.program->At(CODE + 6)));
    }

    void Refusals()
    {
        const std::map<uint16_t, std::string> refused = {
            {0x80C9, "divu an"}, {0x81C9, "divs an"}, {0xC101, "abcd"},        {0x8101, "sbcd"},  {0xD141, "addx"},
            {0x9141, "subx"},  {0x4000, "negx"},    {0xE350, "roxl"},        {0xE250, "roxr"},  {0x0108, "movep"},
            {0x4E60, "move a0,usp"}, {0x4E68, "move usp,a0"}, {0x40C8, "move from sr to an"}, {0x46C8, "move an to sr"},
            {0x40FC, "move from sr to #"}, {0x4AC0, "tas"}, {0x4180, "chk"},       {0xA000, "line A"}, {0xF000, "line F"},
            {0x4800, "nbcd"},  {0x4E72, "stop"},        {0x4E70, "reset"},  {0x4E76, "trapv"},
            {0x4E77, "rtr"},   {0x4AFC, "illegal"}, {0x0C7C, "cmpi to sr"},  {0x60FF, "bra.l (68020)"}};
        for (const auto& [opcode, name] : refused)
        {
            current = "refuses " + name;
            Machine m({opcode, 0x0000, 0x0000});
            bool threw = false;
            try
            {
                m.program->At(CODE);
            }
            catch (const Unsupported& e)
            {
                threw = e.opcode == opcode && e.pc == CODE;
            }
            catch (const Error&)
            {
                threw = true;
            }
            Expect(threw, Hex(opcode, 4) + " decoded");
        }
    }

    // (xxx).w: the word sign-extended (PRM 2.2.16): $F000 is $FFF000, in RAM; $0100 is $000100
    void AbsoluteShort()
    {
        const auto step = [](Machine& m) {
            try
            {
                m.Steps(1);
                return true;
            }
            catch (const std::exception&)
            {
                return false;
            }
        };
        {
            current = "move.b ($F000).w,d0";
            Machine m({0x1038, 0xF000});
            m.ram[0xF000] = 0x5A;
            m.cpu->d[0] = 0x12345678;
            Expect(step(m) && m.cpu->d[0] == 0x1234565A, "reads $FFF000: d0 " + HexOf(m.cpu->d[0]));
        }
        {
            current = "move.b d1,($F000).w";
            Machine m({0x11C1, 0xF000});
            m.cpu->d[1] = 0xA5;
            Expect(step(m) && m.ram[0xF000] == 0xA5, "writes $FFF000");
        }
        {
            current = "move.w ($0100).w,d0";
            Machine m({0x3038, 0x0100});
            m.Put(0x100, {0x8001});
            Expect(step(m) && (m.cpu->d[0] & 0xFFFF) == 0x8001 && m.Ccr() == "-N---", "reads $000100: d0 " + HexOf(m.cpu->d[0]));
        }
    }

    // Each of the 16 conditions (PRM table 3-19) on each of the 16 N Z V C values, by Scc and by
    // Bcc.s (2-15: 0 and 1 are BRA and BSR there)
    void Conditions()
    {
        static const char* const names[16] = {"t", "f", "hi", "ls", "cc", "cs", "ne", "eq", "vc", "vs", "pl", "mi", "ge", "lt", "gt", "le"};
        for (int cc = 0; cc < 16; ++cc)
        {
            for (int bits = 0; bits < 16; ++bits)
            {
                const bool N = bits & 8, Z = bits & 4, V = bits & 2, C = bits & 1;
                bool want = false;
                switch (cc)
                {
                case 0: want = true; break;
                case 1: want = false; break;
                case 2: want = !C && !Z; break;
                case 3: want = C || Z; break;
                case 4: want = !C; break;
                case 5: want = C; break;
                case 6: want = !Z; break;
                case 7: want = Z; break;
                case 8: want = !V; break;
                case 9: want = V; break;
                case 10: want = !N; break;
                case 11: want = N; break;
                case 12: want = (N && V) || (!N && !V); break;
                case 13: want = (N && !V) || (!N && V); break;
                case 14: want = (N && V && !Z) || (!N && !V && !Z); break;
                case 15: want = Z || (N && !V) || (!N && V); break;
                }
                const uint16_t ccr = static_cast<uint16_t>((N ? CCR_N : 0) | (Z ? CCR_Z : 0) | (V ? CCR_V : 0) | (C ? CCR_C : 0));
                const std::string flags = std::string(N ? "N" : "-") + (Z ? "Z" : "-") + (V ? "V" : "-") + (C ? "C" : "-");
                {
                    current = std::string("s") + names[cc] + " d0 on " + flags;
                    Machine m({static_cast<uint16_t>(0x50C0 | (cc << 8))});
                    m.cpu->d[0] = 0x12345600;
                    m.cpu->sr = static_cast<uint16_t>(0x2700 | ccr);
                    m.Steps(1);
                    Expect(m.cpu->d[0] == (want ? 0x123456FFu : 0x12345600u), "d0 " + HexOf(m.cpu->d[0]));
                }
                if (cc >= 2)
                {
                    current = std::string("b") + names[cc] + ".s on " + flags;
                    Machine m({static_cast<uint16_t>(0x6002 | (cc << 8)), 0x4E71, 0x4E71});
                    m.cpu->sr = static_cast<uint16_t>(0x2700 | ccr);
                    m.Steps(1);
                    Expect(m.cpu->pc == (want ? CODE + 4 : CODE + 2), "pc " + HexOf(m.cpu->pc));
                }
            }
        }
    }

    void Text()
    {
        current = "disassembly";
        Machine m({0x0C39, 0x000E, 0x00FF, 0x5580, 0x6600, 0x0010});
        Expect(Disassemble(m.program->At(CODE)) == "cmpi.b\t#$E,($FF5580).l", Disassemble(m.program->At(CODE)));
        Expect(Disassemble(m.program->At(CODE + 8)) == "bne\t$21A", Disassemble(m.program->At(CODE + 8)));
    }
}

int main()
{
    Arithmetic();
    Memory();
    ControlFlow();
    Frames();
    Refusals();
    AbsoluteShort();
    Conditions();
    Text();
    std::cout << (failures == 0 ? "PASS" : "FAIL") << ": " << checks - failures << "/" << checks << " checks\n";
    return failures == 0 ? 0 : 1;
}
