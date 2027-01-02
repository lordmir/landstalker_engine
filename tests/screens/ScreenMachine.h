#ifndef _TESTS_SCREENS_SCREEN_MACHINE_H_
#define _TESTS_SCREENS_SCREEN_MACHINE_H_

// The static screens' oracle machine (design.v2.checked.md §5.3; C29, C40, C41, C46): a release's
// build of the disassembly run on the tests' 68000 core (tests/conditions/m68k/Cpu.h) with 64 KiB
// of RAM, so the oracles can compare the game's RAM with the engine's screens. Game RAM only: no
// VRAM, CRAM, VSRAM or sprite hardware is modelled.
//
// - Interrupts. The VBlank is the game's own HandleVBlankInterrupt (the level-6 autovector, $78),
//   run on the core as a 68000 takes an interrupt: between instructions, the PC and SR pushed, the
//   mask raised to 6, back by its rte. So its RAM side is the game's (C40): bit 7 of
//   g_InterruptFlags cleared; if it was set, the VRAM copy queue (bit 0), the VRAM read (bit 4) and
//   the DMA op queue (bit 3) are done and their RAM queues reset as the game resets them; then
//   g_VBlankCounter + 1, g_RNG + 1, one ProcessSoundQueue pop, and the play clock. Its one routine
//   the core can't run, ProcessVRAMCopyQueue (roxl.w), is replaced by its RAM effect, written from
//   the asm: bit 0 cleared; if it was set and g_VRAMCopyQueueLen isn't 0, the length 0 and
//   g_VRAMCopyQueuePtr back at g_VRAMCopyQueue.
// - When a VBlank comes. WaitUntilVBlank runs as the game's code (its UpdateFridayAnimation too,
//   gated as the game gates it); when it polls bit 7 of g_InterruptFlags (set by it), the frame's
//   VINT is raised there. Lag (§2.3.3, C41) raises VINTs where a test says (RaiseAt): with the mask
//   at 6 or above they are one pending request, as the VDP holds one level-6 request until it is
//   taken, and it is taken after the instruction that lowers the mask (the EnableInterrupts or
//   EnableDisplayAndInts that ends a masked load); unmasked, each is taken in turn. A VINT taken
//   with bit 7 clear (a late one, the code not waiting) runs the counters only, as the game's does.
//   The HInt is not run: its ProcessQueuedVDPActions while the code waits leaves the queues as the
//   VBlank's does, and its register writes (g_VDPReg01_ModeSet2 := $8124) are not modelled.
// - A per-frame instruction cap (C29): a run of more than max_instructions_per_frame instructions
//   with no VINT taken throws (a wait with the interrupts masked, or a poll that never ends), as
//   does a run past max_frames VINTs.
// - The null devices (C46). The VDP's ports drop every write; the status reads "FIFO empty, no DMA,
//   not in a blank", the HV counter 0, the data port 0 (counted: the VRAM read op's words, which
//   the machine can't give). The Z80's bus is granted at once; its RAM reads 0 but for the sound
//   driver's ready byte ($1283, driver_ready), and the writes to it (the sound driver's mailbox)
//   are recorded. Any other address but the ROM and RAM throws (the pads' I/O ports: a test stubs
//   UpdateControllerInputs), as does a word or long at an odd address (the address error).
// - DoDMAFill and DoDMACopy (C46) are recorded with their frame and arguments, then run on the
//   null VDP: its DMA status reads idle, and DoDMACopy's move sr / move #$2700,sr hold a VINT
//   raised in it until it restores the SR, as the game's does.
// - Names: the build's code labels from its .sym (asm68k's: "MND" 1 and a long, then for each
//   label a little-endian long address, a type byte, a length byte and the name), its RAM and
//   other equates from its .lst ("=00FF0F8B  g_InterruptFlags:  equ $FF0F8B"); a j_ thunk resolves
//   to its routine.
//
// Header-only, test-only: the core, the standard library, no engine or liblandstalker code.

#include "../conditions/m68k/Cpu.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace screens_test
{
    // A build's names: code labels (.sym) and equates (.lst)
    class Symbols
    {
    public:
        static Symbols Load(const std::filesystem::path& sym, const std::filesystem::path& lst)
        {
            Symbols s;
            std::ifstream sym_in(sym, std::ios::binary);
            const std::vector<uint8_t> d((std::istreambuf_iterator<char>(sym_in)), std::istreambuf_iterator<char>());
            if (d.size() < 8 || d[0] != 'M' || d[1] != 'N' || d[2] != 'D' || d[3] != 1)
            {
                throw std::runtime_error(sym.string() + " isn't an asm68k symbol file");
            }
            for (std::size_t i = 8; i < d.size();)
            {
                if (i + 6 > d.size() || i + 6 + d[i + 5] > d.size())
                {
                    throw std::runtime_error(sym.string() + ": a symbol runs past the end");
                }
                const uint32_t address = static_cast<uint32_t>(d[i]) | static_cast<uint32_t>(d[i + 1]) << 8 |
                                         static_cast<uint32_t>(d[i + 2]) << 16 | static_cast<uint32_t>(d[i + 3]) << 24;
                const std::string name(reinterpret_cast<const char*>(&d[i + 6]), d[i + 5]);
                s.code.emplace(name, address);
                i += 6 + d[i + 5];
            }
            std::ifstream lst_in(lst);
            if (!lst_in)
            {
                throw std::runtime_error(lst.string() + " is missing");
            }
            std::string line;
            while (std::getline(lst_in, line))
            {
                // "00000000 =00FF0F8B                  g_InterruptFlags:                 equ $FF0F8B"
                if (line.size() < 20 || line[8] != ' ' || line[9] != '=')
                {
                    continue;
                }
                std::istringstream fields(line.substr(10));
                std::string value, name, equ;
                if (fields >> value >> name >> equ && equ == "equ" && name.size() > 1 && name.back() == ':' &&
                    value.size() == 8 && value.find_first_not_of("0123456789ABCDEF") == std::string::npos)
                {
                    s.equates.emplace(name.substr(0, name.size() - 1), static_cast<uint32_t>(std::stoul(value, nullptr, 16)));
                }
            }
            return s;
        }

        std::optional<uint32_t> Find(const std::string& name) const
        {
            if (const auto c = code.find(name); c != code.end())
            {
                return c->second;
            }
            if (const auto e = equates.find(name); e != equates.end())
            {
                return e->second;
            }
            return std::nullopt;
        }
        uint32_t operator()(const std::string& name) const
        {
            const auto found = Find(name);
            if (!found)
            {
                throw std::runtime_error("the build has no symbol " + name);
            }
            return *found;
        }

    private:
        std::unordered_map<std::string, uint32_t> code;
        std::unordered_map<std::string, uint32_t> equates;
    };

    class Machine : public m68k::Bus
    {
    public:
        static constexpr uint32_t RAM = 0xFF0000;
        static constexpr uint32_t RAM_SIZE = 0x10000;
        // Call's return address: no device is there, so a run can't fetch from it
        static constexpr uint32_t CALL_RETURN = 0xF00000;
        // The VDP status a read gives: FIFO empty (bit 9), no DMA (bit 1), no VBlank (bit 3) or
        // HBlank (bit 2), NTSC (bit 0); the upper bits as a 68000 prefetch leaves them
        static constexpr uint16_t VDP_STATUS = 0x3600;
        static constexpr uint32_t VBLANK_VECTOR = 0x78; // level 6 autovector
        static constexpr uint32_t DRIVER_READY = 0x1283; // Z80 RAM: the sound driver's ready byte

        // The RAM the machine itself touches, by the build's names
        struct Names
        {
            uint32_t interrupt_flags, vram_copy_queue, vram_copy_queue_len, vram_copy_queue_ptr;
        };

        Machine(const std::vector<uint8_t>& rom_, const Symbols& symbols_)
            : rom(rom_), symbols(symbols_), program(rom), cpu(program, *this)
        {
            names = {symbols("g_InterruptFlags"), symbols("g_VRAMCopyQueue"), symbols("g_VRAMCopyQueueLen"),
                     symbols("g_VRAMCopyQueuePtr")};
            if (Read(VBLANK_VECTOR, 4) != symbols("HandleVBlankInterrupt"))
            {
                throw std::runtime_error("the VBlank vector isn't HandleVBlankInterrupt");
            }
            wait_poll = FindWaitPoll();
            InstallVramCopyQueue();
            InstallDmaRecords();
            cpu.a[7] = Read(0, 4); // the reset SSP
            cpu.sr = 0x2300;       // interrupts on, as the game's main loop runs
        }

        const std::vector<uint8_t>& rom;
        const Symbols& symbols;
        std::vector<uint8_t> ram = std::vector<uint8_t>(RAM_SIZE, 0);
        m68k::Program program;
        m68k::Cpu cpu;
        Names names{};

        uint64_t max_instructions_per_frame = 4000000;
        long max_frames = 100000;
        // The sound driver's ready byte, read while a $F0 holds the sound queue
        std::function<bool()> driver_ready = [] { return true; };

        // ---- records
        // VINTs taken. A record's frame is the count when it was made: before the first VBlank 0,
        // in the first VBlank's handler and the frame after it 1, and so on
        long frame = 0;
        struct VInt
        {
            long frame;
            uint32_t pc;   // where the code was
            bool late;     // bit 7 clear: the code wasn't waiting
        };
        std::vector<VInt> vints;
        struct Fill
        {
            long frame;
            uint16_t dest, length, pattern; // DoDMAFill's d0, d1, d2
        };
        std::vector<Fill> fills;
        struct Copy
        {
            long frame;
            uint32_t source;  // a0
            uint16_t dest;    // a1
            uint16_t length;  // d0, words
        };
        std::vector<Copy> copies;
        struct VramCopies
        {
            long frame;
            int entries;
        };
        std::vector<VramCopies> vram_copies;
        struct Z80Write
        {
            long frame;
            uint16_t address;
            uint8_t value;
        };
        std::vector<Z80Write> z80_writes;
        long vram_reads = 0; // VDP data port reads

        // ---- memory
        uint32_t Peek(uint32_t address, int size) const
        {
            uint32_t value = 0;
            for (int i = 0; i < size; ++i)
            {
                value = value << 8 | ram.at(RamOffset(address + static_cast<uint32_t>(i)));
            }
            return value;
        }
        void Poke(uint32_t address, int size, uint32_t value)
        {
            for (int i = 0; i < size; ++i)
            {
                ram.at(RamOffset(address + static_cast<uint32_t>(i))) = static_cast<uint8_t>(value >> (8 * (size - 1 - i)));
            }
        }
        uint16_t RomWord(uint32_t address) const
        {
            address &= 0xFFFFFF;
            return address + 1 < rom.size() ? static_cast<uint16_t>(rom[address] << 8 | rom[address + 1]) : 0;
        }

        uint32_t Read(uint32_t address, int size) override
        {
            address &= 0xFFFFFF;
            Aligned(address, size);
            if (address >= RAM)
            {
                return Peek(address, size);
            }
            if (address + static_cast<uint32_t>(size) <= rom.size())
            {
                uint32_t value = 0;
                for (int i = 0; i < size; ++i)
                {
                    value = value << 8 | rom[address + static_cast<uint32_t>(i)];
                }
                return value;
            }
            if ((address & 0xFFFFE0) == 0xC00000)
            {
                return ReadVdp(address, size);
            }
            if (address >= 0xA00000 && address < 0xA10000)
            {
                // The Z80's RAM (8 KiB, mirrored)
                return (size == 1 && (address & 0x1FFF) == DRIVER_READY) ? (driver_ready() ? 1u : 0u) : 0u;
            }
            if (address >= 0xA11100 && address < 0xA11102)
            {
                return 0; // the Z80's bus: granted
            }
            throw m68k::Error(cpu.pc, "read." + std::to_string(size) + " at " + m68k::Hex(address, 6) + ": nothing there in the oracle");
        }
        void Write(uint32_t address, int size, uint32_t value) override
        {
            address &= 0xFFFFFF;
            Aligned(address, size);
            if (address >= RAM)
            {
                Poke(address, size, value);
                return;
            }
            if ((address & 0xFFFFE0) == 0xC00000)
            {
                return; // the VDP's ports, the PSG: dropped
            }
            if (address >= 0xA00000 && address < 0xA10000)
            {
                for (int i = 0; i < size; ++i)
                {
                    z80_writes.push_back({frame, static_cast<uint16_t>((address + static_cast<uint32_t>(i)) & 0x1FFF),
                                          static_cast<uint8_t>(value >> (8 * (size - 1 - i)))});
                }
                return;
            }
            if ((address >= 0xA11100 && address < 0xA11102) || (address >= 0xA11200 && address < 0xA11202))
            {
                return; // the Z80's bus request and reset
            }
            throw m68k::Error(cpu.pc, "write." + std::to_string(size) + " at " + m68k::Hex(address, 6) + ": nothing there in the oracle");
        }

        // ---- running
        // Where a routine's code is: through its j_ thunk (jmp abs.l, jmp d16(pc), bra.w)
        uint32_t Resolve(uint32_t address) const
        {
            const uint16_t op = RomWord(address);
            if (op == 0x4EF9)
            {
                return (static_cast<uint32_t>(RomWord(address + 2)) << 16 | RomWord(address + 4)) & 0xFFFFFF;
            }
            if (op == 0x4EFA || op == 0x6000)
            {
                return address + 2 + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(RomWord(address + 2))));
            }
            return address;
        }

        // A hook where the run reaches an address, before its instruction: true if it did that
        // instruction's work itself (a stub, leaving the pc where the run goes on: Return()), false
        // to run it
        using Hook = std::function<bool(Machine&)>;
        void At(uint32_t address, Hook hook)
        {
            hooks[address & 0xFFFFFF].push_back(std::move(hook));
        }
        // rts, for a stub
        void Return()
        {
            cpu.pc = cpu.Pop(4) & 0xFFFFFF;
        }

        // Lag (§2.3.3, C41): `count` VINTs raised when the run reaches `address` (each time it does)
        void RaiseAt(uint32_t address, int count)
        {
            At(address, [count](Machine& m) {
                m.Raise(count);
                return false;
            });
        }
        // `count` VINTs raised now: one pending request if the mask holds them (6 or above), else
        // each taken in turn
        void Raise(int count)
        {
            if (count <= 0)
            {
                return;
            }
            pending = Mask() >= 6 ? std::max(pending, 1) : pending + count;
        }
        int Pending() const
        {
            return pending;
        }
        int Mask() const
        {
            return (cpu.sr >> 8) & 7;
        }

        // Calls a routine as jsr would, from the current registers, and runs until it returns
        void Call(uint32_t entry)
        {
            const uint32_t sp = cpu.a[7];
            cpu.Push(CALL_RETURN, 4);
            cpu.pc = entry & 0xFFFFFF;
            Run(sp);
        }
        uint32_t Call(const std::string& routine)
        {
            const uint32_t entry = symbols(routine);
            Call(entry);
            return entry;
        }

    private:
        uint32_t wait_poll = 0;
        int pending = 0;
        uint64_t since_vint = 0;
        std::unordered_map<uint32_t, std::vector<Hook>> hooks;

        static uint32_t RamOffset(uint32_t address)
        {
            address &= 0xFFFFFF;
            if (address < RAM)
            {
                throw std::out_of_range("not RAM: " + m68k::Hex(address, 6));
            }
            return address - RAM;
        }
        void Aligned(uint32_t address, int size) const
        {
            if (size > 1 && (address & 1))
            {
                throw m68k::Error(cpu.pc, "address error: " + std::to_string(size) + " bytes at " + m68k::Hex(address, 6));
            }
        }
        uint32_t ReadVdp(uint32_t address, int size)
        {
            const uint32_t port = address & 0x1F;
            if (port < 4)
            {
                ++vram_reads; // the data port: VRAM, CRAM or VSRAM, none of them modelled
                return 0;
            }
            if (port < 8)
            {
                // The status, in each word of the control port
                uint32_t value = 0;
                for (int i = 0; i < size; ++i)
                {
                    const uint32_t at = (address + static_cast<uint32_t>(i)) & 1;
                    value = value << 8 | (at ? (VDP_STATUS & 0xFF) : (VDP_STATUS >> 8));
                }
                return value;
            }
            return 0; // the HV counter, the PSG and the debug ports
        }

        // WaitUntilVBlank's poll: btst #7,(g_InterruptFlags).l; bne.s back to it
        uint32_t FindWaitPoll() const
        {
            const uint32_t wait = symbols("WaitUntilVBlank");
            for (uint32_t at = wait; at < wait + 32; at += 2)
            {
                if (RomWord(at) == 0x0839 && RomWord(at + 2) == 0x0007 && RomWord(at + 4) == (names.interrupt_flags >> 16) &&
                    RomWord(at + 6) == (names.interrupt_flags & 0xFFFF) && RomWord(at + 8) == 0x66F6)
                {
                    return at;
                }
            }
            throw std::runtime_error("WaitUntilVBlank's poll of g_InterruptFlags bit 7 isn't where it's expected");
        }

        // ProcessVRAMCopyQueue's RAM effect (its copy loop's roxl.w is not in the core): bclr #0 of
        // g_InterruptFlags; if it was set and the length isn't 0, the copies (to the VDP), the length
        // counted down to 0 and the pointer reset. Its registers are the VBlank's, saved around it.
        void InstallVramCopyQueue()
        {
            const uint32_t entry = symbols("ProcessVRAMCopyQueue");
            const uint32_t flags = names.interrupt_flags;
            if (RomWord(entry) != 0x08B9 || RomWord(entry + 2) != 0x0000 || RomWord(entry + 4) != (flags >> 16) ||
                RomWord(entry + 6) != (flags & 0xFFFF))
            {
                throw std::runtime_error("ProcessVRAMCopyQueue doesn't start with bclr #0,(g_InterruptFlags).l");
            }
            At(entry, [](Machine& m) {
                const uint32_t f = m.Peek(m.names.interrupt_flags, 1);
                m.Poke(m.names.interrupt_flags, 1, f & ~1u);
                if (f & 1)
                {
                    const uint32_t len = m.Peek(m.names.vram_copy_queue_len, 1);
                    if (len != 0)
                    {
                        m.vram_copies.push_back({m.frame, static_cast<int>(len)});
                        m.Poke(m.names.vram_copy_queue_len, 1, 0);
                        m.Poke(m.names.vram_copy_queue_ptr, 4, m.names.vram_copy_queue);
                    }
                }
                m.Return();
                return true;
            });
        }
        void InstallDmaRecords()
        {
            At(symbols("DoDMAFill"), [](Machine& m) {
                m.fills.push_back({m.frame, static_cast<uint16_t>(m.cpu.d[0]), static_cast<uint16_t>(m.cpu.d[1]),
                                   static_cast<uint16_t>(m.cpu.d[2])});
                return false;
            });
            At(symbols("DoDMACopy"), [](Machine& m) {
                m.copies.push_back({m.frame, m.cpu.a[0] & 0xFFFFFF, static_cast<uint16_t>(m.cpu.a[1]), static_cast<uint16_t>(m.cpu.d[0])});
                return false;
            });
        }

        // A VINT taken: the PC and SR pushed, supervisor, no trace, mask 6, the vector's handler
        void TakeVInt()
        {
            vints.push_back({frame, cpu.pc, (Peek(names.interrupt_flags, 1) & 0x80) == 0});
            ++frame;
            if (frame > max_frames)
            {
                throw m68k::Error(cpu.pc, "past " + std::to_string(max_frames) + " frames");
            }
            since_vint = 0;
            cpu.Push(cpu.pc, 4);
            cpu.Push(cpu.sr, 2);
            cpu.sr = static_cast<uint16_t>((cpu.sr & 0x00FF) | 0x2600);
            cpu.pc = Read(VBLANK_VECTOR, 4) & 0xFFFFFF;
        }

        void Run(uint32_t sp)
        {
            while (!(cpu.pc == CALL_RETURN && cpu.a[7] == sp))
            {
                if (cpu.pc == wait_poll && (Peek(names.interrupt_flags, 1) & 0x80))
                {
                    Raise(1); // the code waits: its frame's VINT
                }
                bool done = false;
                if (const auto found = hooks.find(cpu.pc); found != hooks.end())
                {
                    const uint32_t at = cpu.pc;
                    for (const Hook& hook : found->second)
                    {
                        if (hook(*this))
                        {
                            done = true;
                            break;
                        }
                        if (cpu.pc != at)
                        {
                            throw m68k::Error(at, "a hook moved the pc but didn't say it did the instruction");
                        }
                    }
                }
                if (!done)
                {
                    if (++since_vint > max_instructions_per_frame)
                    {
                        throw m68k::Error(cpu.pc, "no VBlank in " + std::to_string(max_instructions_per_frame) +
                                                      " instructions (a wait with the interrupts masked, or a poll that never ends)");
                    }
                    cpu.Step();
                }
                if (pending > 0 && Mask() < 6)
                {
                    --pending;
                    TakeVInt();
                }
            }
        }
    };
}

#endif // _TESTS_SCREENS_SCREEN_MACHINE_H_
