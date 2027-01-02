// screen_machine_test: the static screens' oracle machine (ScreenMachine.h; design.v2.checked.md
// §5.3, C29, C40, C41, C46) on each release's build of the disassembly, its routines run on the
// 68000 core from RAM set up here, against what the asm says they do:
// - the VBlank's RAM side (C40) at a wait: g_InterruptFlags' bits 7, 0, 3 and 4 cleared, the VRAM
//   copy and DMA op queues reset (g_DMADestHi the last op's), the counters, g_RNG, the play clock
//   (its minute and hour carries), the display bit, one sound pop (a track: $0F to the fade-in,
//   the id to the mailbox, pushed on g_BGMStack), the VRAM read op's words counted; a queue bit
//   set with nothing queued leaves its pointer; the $F0 wait held until the driver's ready byte;
// - 200 QueueFullPaletteDMA + FlushDMACopyQueue frames leave g_Pal0Active, g_RNG and the queue as
//   they should, where 113 calls with no VBlank run the queue into g_Pal0Active (the overflow C40
//   prevents); CopyBasePaletteToActivePalette falls through into QueueFullPaletteDMA;
// - the late VINT (C41): raised in a masked stretch, one VINT, taken right after EnableInterrupts'
//   move #$2300,sr, the code not waiting (counters only, the queues untouched); three raised there
//   are still one; two raised unmasked are two, each from the same place; held while masked;
// - the per-frame instruction cap (C29): a wait with the interrupts masked, and a cap below a
//   routine's length, throw; the cap counts from each VINT;
// - the null VDP and the two records (C46): DoDMAFill's status poll ends, with its arguments
//   recorded and its registers kept; DoDMACopy's arguments recorded, g_DMADestHi as it computes
//   it, its SR restored, and a VINT raised inside it held until its move (sp)+,sr;
// - Friday's update at the start of a wait, run by the game's own WaitUntilVBlank, gated by
//   g_VDPReg10_HIntLine as the game gates it;
// - the build's names: the VBlank vector is HandleVBlankInterrupt, j_ thunks resolve; the null
//   devices: the VDP status idle, the Z80's bus granted, the pads' port, a ROM write and an odd
//   word refused.
//
//   screen_machine_test DISASSEMBLY_DIR
//
// DISASSEMBLY_DIR holds the disassembly's builds (landstalker_<release>.bin, .sym and .lst) of us,
// eur, de, fr, jp and beta, each checked by md5 first (ReleaseData.h). Exits 1 if a check fails.

#include "../collision/Check.h"
#include "ReleaseData.h"
#include "ScreenMachine.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace
{
    using screens_test::Machine;
    using screens_test::Release;
    using screens_test::Symbols;

    std::string Where(const Release& r, const std::string& what)
    {
        return std::string(r.name) + ": " + what;
    }
    std::string Hex(uint32_t v)
    {
        return m68k::Hex(v);
    }

    // The RAM these checks name
    struct Ram
    {
        uint32_t flags, vram_queue, vram_len, vram_ptr, dma_queue, dma_num, dma_ptr, dest_hi, counter, rng, frames, minutes,
            hours, mode2, sound_queue, wait, stack_depth, stack, pal0_base, pal0_active, hint_line, window, friday;
        explicit Ram(const Symbols& s)
            : flags(s("g_InterruptFlags")), vram_queue(s("g_VRAMCopyQueue")), vram_len(s("g_VRAMCopyQueueLen")),
              vram_ptr(s("g_VRAMCopyQueuePtr")), dma_queue(s("g_DMAOpQueue")), dma_num(s("g_NumQueuedDMAOps")),
              dma_ptr(s("g_DMAOpQueuePtr")), dest_hi(s("g_DMADestHi")), counter(s("g_VBlankCounter")), rng(s("g_RNG")),
              frames(s("g_FrameCount")), minutes(s("g_MinuteCount")), hours(s("g_HourCount")), mode2(s("g_VDPReg01_ModeSet2")),
              sound_queue(s("g_SoundQueue")), wait(s("g_SndQueueWait")), stack_depth(s("g_BGMStackDepth")), stack(s("g_BGMStack")),
              pal0_base(s("g_Pal0Base")), pal0_active(s("g_Pal0Active")), hint_line(s("g_VDPReg10_HIntLine")),
              window(s("g_VDPReg18_WindowVPos")), friday(s("g_FridayAnimation1"))
        {
        }
    };

    bool Throws(const std::function<void()>& run, const std::string& containing = {})
    {
        try
        {
            run();
        }
        catch (const m68k::Error& e)
        {
            return containing.empty() || std::string(e.what()).find(containing) != std::string::npos;
        }
        return false;
    }

    // The build's code from `entry` on, to the word sequence `words`: its address
    uint32_t FindCode(const Machine& m, uint32_t entry, std::initializer_list<uint16_t> words, uint32_t span = 0x100)
    {
        for (uint32_t at = entry; at < entry + span; at += 2)
        {
            bool all = true;
            uint32_t a = at;
            for (const uint16_t w : words)
            {
                all = all && m.RomWord(a) == w;
                a += 2;
            }
            if (all)
            {
                return at;
            }
        }
        throw std::runtime_error("code not found after " + Hex(entry));
    }

    void Names(const Release& r, const std::vector<uint8_t>& rom, const Symbols& s)
    {
        Machine m(rom, s);
        CHECK_MSG(m.Read(Machine::VBLANK_VECTOR, 4) == s("HandleVBlankInterrupt"), Where(r, "the VBlank vector"));
        CHECK_MSG(m.Resolve(s("j_WaitUntilVBlank")) == s("WaitUntilVBlank"), Where(r, "j_WaitUntilVBlank resolves"));
        CHECK_MSG(m.Resolve(s("j_DoDMAFill")) == s("DoDMAFill"), Where(r, "j_DoDMAFill resolves"));
        CHECK_MSG(s("g_InterruptFlags") == 0xFF0F8B && s("g_RNG") == 0xFF0FAA && s("g_Pal0Active") == 0xFF0ED0,
            Where(r, "the RAM names: " + Hex(s("g_InterruptFlags"))));
        CHECK_MSG(m.cpu.sr == 0x2300, Where(r, "interrupts on at the start"));
        // The null devices: the VDP's status idle, the rest of the bus strict
        CHECK_MSG(m.Read(0xC00004, 2) == Machine::VDP_STATUS && (m.Read(0xC00005, 1) & 0x0A) == 0, Where(r, "the VDP status: no DMA, no VBlank"));
        CHECK_MSG(m.Read(0xA11100, 2) == 0, Where(r, "the Z80's bus granted"));
        CHECK_MSG(Throws([&] { m.Read(0xA10003, 1); }, "nothing there"), Where(r, "the pads' port isn't the machine's"));
        CHECK_MSG(Throws([&] { m.Write(0x000200, 2, 0); }, "nothing there"), Where(r, "the ROM isn't written"));
        CHECK_MSG(Throws([&] { m.Read(Machine::RAM + 1, 2); }, "address error"), Where(r, "a word at an odd address"));
    }

    // One wait with every queue's work set: the VBlank's RAM side (C40)
    void VBlankAtWait(const Release& r, const std::vector<uint8_t>& rom, const Symbols& s)
    {
        Machine m(rom, s);
        const Ram ram(s);
        m.Poke(ram.flags, 1, 0x01 | 0x08 | 0x10); // VRAM copy, DMA ops, VRAM read
        m.Poke(ram.vram_len, 1, 3);
        m.Poke(ram.vram_ptr, 4, ram.vram_queue + 30);
        m.Poke(ram.vram_queue + 2, 2, 2); // the read op's count - 1: three words read
        m.Poke(ram.dma_num, 1, 5);
        m.Poke(ram.dma_ptr, 4, ram.dma_queue + 5 * 16);
        for (uint32_t op = 0; op < 5; ++op)
        {
            m.Poke(ram.dma_queue + op * 16 + 14, 2, 0x0080 + op); // each op's destination high word
        }
        m.Poke(ram.counter, 2, 0x1234);
        m.Poke(ram.rng, 2, 0xFFFF);
        m.Poke(ram.frames, 2, 3599);
        m.Poke(ram.minutes, 2, 59);
        m.Poke(ram.hours, 2, 7);
        m.Poke(ram.mode2, 2, 0x8134);
        m.Poke(ram.sound_queue, 2, 0x0010);
        m.Poke(ram.sound_queue + 2, 2, 0x0021);
        m.Poke(ram.stack, 1, 0x05);
        m.Poke(ram.stack_depth, 1, 1);
        const uint32_t sp = m.cpu.a[7];
        m.Call("WaitUntilVBlank");

        CHECK_MSG(m.cpu.a[7] == sp && m.frame == 1 && m.vints.size() == 1, Where(r, "one VINT, the stack back"));
        const uint32_t poll = FindCode(m, s("WaitUntilVBlank"), {0x0839, 0x0007, 0x00FF, 0x0F8B, 0x66F6}, 32);
        CHECK_MSG(!m.vints.empty() && !m.vints[0].late && m.vints[0].pc == poll + 8, Where(r, "taken at the wait's poll, waiting"));
        CHECK_MSG(m.Peek(ram.flags, 1) == 0, Where(r, "bits 7, 0, 3 and 4 cleared: " + Hex(m.Peek(ram.flags, 1))));
        CHECK_MSG(m.Peek(ram.vram_len, 1) == 0 && m.Peek(ram.vram_ptr, 4) == ram.vram_queue, Where(r, "the VRAM copy queue reset"));
        CHECK_MSG(m.vram_copies.size() == 1 && m.vram_copies[0].entries == 3 && m.vram_copies[0].frame == 1, Where(r, "its 3 copies recorded"));
        CHECK_MSG(m.Peek(ram.dma_num, 1) == 0 && m.Peek(ram.dma_ptr, 4) == ram.dma_queue, Where(r, "the DMA op queue reset"));
        CHECK_MSG(m.Peek(ram.dest_hi, 2) == 0x0084, Where(r, "g_DMADestHi the last op's: " + Hex(m.Peek(ram.dest_hi, 2))));
        CHECK_MSG(m.vram_reads == 3, Where(r, "the VRAM read op's 3 words: " + std::to_string(m.vram_reads)));
        CHECK_MSG(m.Peek(ram.counter, 2) == 0x1235 && m.Peek(ram.rng, 2) == 0, Where(r, "g_VBlankCounter and g_RNG + 1"));
        CHECK_MSG(m.Peek(ram.frames, 2) == 0 && m.Peek(ram.minutes, 2) == 0 && m.Peek(ram.hours, 2) == 8, Where(r, "the clock's carries"));
        CHECK_MSG(m.Peek(ram.mode2, 2) == 0x8174, Where(r, "the display bit set: " + Hex(m.Peek(ram.mode2, 2))));
        // ProcessSoundQueue: $0010, a track up to $40: $0F to $1FFC, $10 to $1FFF, pushed on the stack
        CHECK_MSG(m.Peek(ram.sound_queue, 2) == 0x0021 && m.Peek(ram.sound_queue + 2, 2) == 0 && m.Peek(ram.sound_queue + 6, 2) == 0,
            Where(r, "one sound popped"));
        const bool sent = m.z80_writes.size() == 2 && m.z80_writes[0].address == 0x1FFC && m.z80_writes[0].value == 0x0F &&
                          m.z80_writes[1].address == 0x1FFF && m.z80_writes[1].value == 0x10 && m.z80_writes[1].frame == 1;
        CHECK_MSG(sent, Where(r, "the mailbox: $0F to $1FFC, $10 to $1FFF"));
        CHECK_MSG(m.Peek(ram.stack, 1) == 0x10 && m.Peek(ram.stack + 1, 1) == 0x05 && m.Peek(ram.stack_depth, 1) == 2,
            Where(r, "the track pushed on g_BGMStack"));

        // A second wait: bits 0 and 3 set with nothing queued leave the pointers
        m.Poke(ram.flags, 1, 0x01 | 0x08);
        m.Poke(ram.vram_ptr, 4, ram.vram_queue + 8);
        m.Poke(ram.dma_ptr, 4, ram.dma_queue + 16);
        m.Call("WaitUntilVBlank");
        CHECK_MSG(m.Peek(ram.flags, 1) == 0, Where(r, "bits 0 and 3 cleared with nothing queued"));
        CHECK_MSG(m.Peek(ram.vram_ptr, 4) == ram.vram_queue + 8, Where(r, "an empty VRAM copy queue's pointer kept"));
        CHECK_MSG(m.Peek(ram.dma_ptr, 4) == ram.dma_queue + 16, Where(r, "an empty DMA queue's pointer kept"));
        CHECK_MSG(m.vram_copies.size() == 1 && m.frame == 2, Where(r, "no copies recorded"));
        CHECK_MSG(m.Peek(ram.sound_queue, 2) == 0 && m.z80_writes.size() == 4 && m.z80_writes[3].value == 0x21 && m.z80_writes[3].frame == 2,
            Where(r, "the next sound at the next VBlank"));
    }

    // The $F0 wait: the queue held until the sound driver's ready byte, then the wait ends and the
    // same VBlank pops the next word
    void SoundWait(const Release& r, const std::vector<uint8_t>& rom, const Symbols& s)
    {
        Machine m(rom, s);
        const Ram ram(s);
        bool ready = false;
        m.driver_ready = [&ready] { return ready; };
        m.Poke(ram.wait, 1, 1);
        m.Poke(ram.sound_queue, 2, 0x0011);
        m.Call("WaitUntilVBlank");
        CHECK_MSG(m.Peek(ram.wait, 1) == 1 && m.Peek(ram.sound_queue, 2) == 0x0011 && m.z80_writes.empty(),
            Where(r, "held while the driver isn't ready"));
        ready = true;
        m.Call("WaitUntilVBlank");
        CHECK_MSG(m.Peek(ram.wait, 1) == 0 && m.Peek(ram.sound_queue, 2) == 0, Where(r, "ready: the wait ends and $11 goes"));
        CHECK_MSG(!m.z80_writes.empty() && m.z80_writes.back().address == 0x1FFF && m.z80_writes.back().value == 0x11,
            Where(r, "$11 to the mailbox"));
    }

    // C40's evidence: QueueFullPaletteDMA appends 16 bytes a call, and only the VBlank resets it
    void PaletteQueue(const Release& r, const std::vector<uint8_t>& rom, const Symbols& s)
    {
        const Ram ram(s);
        const auto set_up = [&](Machine& m) {
            m.Poke(ram.dma_ptr, 4, ram.dma_queue);
            for (uint32_t i = 0; i < 64; ++i)
            {
                m.Poke(ram.pal0_active + 2 * i, 2, (i * 0x111) & 0xEEE);
                m.Poke(ram.pal0_base + 2 * i, 2, (i * 0x222) & 0xEEE);
            }
        };
        const auto palette_kept = [&](const Machine& m) {
            for (uint32_t i = 0; i < 64; ++i)
            {
                if (m.Peek(ram.pal0_active + 2 * i, 2) != ((i * 0x111) & 0xEEE))
                {
                    return false;
                }
            }
            return true;
        };
        {
            Machine m(rom, s);
            set_up(m);
            m.max_instructions_per_frame = 5000; // far above a frame here, far below 200 of them
            bool ran = true;
            try
            {
                for (int i = 0; i < 200; ++i)
                {
                    m.Call("QueueFullPaletteDMA");
                    m.Call("FlushDMACopyQueue");
                }
            }
            catch (const m68k::Error& e)
            {
                ran = false;
                CHECK_MSG(false, Where(r, std::string("200 queued frames: ") + e.what()));
            }
            if (ran)
            {
                CHECK_MSG(palette_kept(m), Where(r, "g_Pal0Active kept over 200 queued frames"));
                CHECK_MSG(m.Peek(ram.dma_ptr, 4) == ram.dma_queue && m.Peek(ram.dma_num, 1) == 0, Where(r, "the queue empty after each VBlank"));
                CHECK_MSG(m.Peek(ram.rng, 2) == 200 && m.Peek(ram.counter, 2) == 200 && m.frame == 200, Where(r, "200 VBlanks counted"));
                CHECK_MSG(m.Peek(ram.dest_hi, 2) == 0x0080, Where(r, "g_DMADestHi the CRAM op's: " + Hex(m.Peek(ram.dest_hi, 2))));
            }
        }
        {
            // Without the VBlank the 113th op is written over g_Pal0Active ($FF07D0 + 112 x 16)
            Machine m(rom, s);
            set_up(m);
            for (int i = 0; i < 113; ++i)
            {
                m.Call("QueueFullPaletteDMA");
            }
            CHECK_MSG(m.Peek(ram.pal0_active, 4) == 0x8F029400 && m.frame == 0, Where(r, "113 ops with no VBlank reach g_Pal0Active"));
        }
        {
            // CopyBasePaletteToActivePalette has no rts: it falls through into QueueFullPaletteDMA
            Machine m(rom, s);
            set_up(m);
            m.Call("CopyBasePaletteToActivePalette");
            bool copied = true;
            for (uint32_t i = 0; i < 64; ++i)
            {
                copied = copied && m.Peek(ram.pal0_active + 2 * i, 2) == m.Peek(ram.pal0_base + 2 * i, 2);
            }
            CHECK_MSG(copied && m.Peek(ram.dma_num, 1) == 1 && m.Peek(ram.dma_ptr, 4) == ram.dma_queue + 16,
                Where(r, "the copy, then one CRAM op queued"));
        }
    }

    // C41: VINTs raised by lag
    void LateVInt(const Release& r, const std::vector<uint8_t>& rom, const Symbols& s)
    {
        const Ram ram(s);
        const uint32_t enable = s("EnableInterrupts");
        const auto queued = [&](Machine& m) {
            m.Poke(ram.flags, 1, 0x01 | 0x08);
            m.Poke(ram.vram_len, 1, 2);
            m.Poke(ram.vram_ptr, 4, ram.vram_queue + 20);
            m.Poke(ram.dma_num, 1, 3);
            m.Poke(ram.dma_ptr, 4, ram.dma_queue + 48);
        };
        const auto untouched = [&](const Machine& m) {
            return m.Peek(ram.flags, 1) == (0x01 | 0x08) && m.Peek(ram.vram_len, 1) == 2 && m.Peek(ram.vram_ptr, 4) == ram.vram_queue + 20 &&
                   m.Peek(ram.dma_num, 1) == 3 && m.Peek(ram.dma_ptr, 4) == ram.dma_queue + 48;
        };
        {
            // A masked load's VINT: held, then taken after EnableInterrupts' move #$2300,sr
            Machine m(rom, s);
            queued(m);
            m.cpu.sr = 0x2700;
            m.RaiseAt(enable, 1);
            m.Call(enable);
            CHECK_MSG(m.vints.size() == 1, Where(r, "one late VINT: " + std::to_string(m.vints.size())));
            CHECK_MSG(!m.vints.empty() && m.vints[0].late && m.vints[0].pc == enable + 4, Where(r, "taken after the move to sr, not waiting"));
            CHECK_MSG(untouched(m), Where(r, "a late VINT leaves the queues"));
            CHECK_MSG(m.Peek(ram.counter, 2) == 1 && m.Peek(ram.rng, 2) == 1 && m.Peek(ram.frames, 2) == 1, Where(r, "the counters only"));
            CHECK_MSG(m.cpu.sr == 0x2300 && m.Pending() == 0, Where(r, "interrupts on after"));
        }
        {
            Machine m(rom, s);
            m.cpu.sr = 0x2700;
            m.Raise(3);
            m.Call("DisableInterrupts");
            CHECK_MSG(m.vints.empty() && m.Pending() == 1, Where(r, "three raised while masked: one held"));
            m.Call(enable);
            CHECK_MSG(m.vints.size() == 1 && m.Peek(ram.counter, 2) == 1, Where(r, "three raised while masked: one taken"));
        }
        {
            Machine m(rom, s);
            queued(m);
            m.RaiseAt(enable, 2);
            m.Call(enable);
            const bool twice = m.vints.size() == 2 && m.vints[0].pc == m.vints[1].pc && m.vints[0].late && m.vints[1].late;
            CHECK_MSG(twice, Where(r, "two raised unmasked: two, each from where the code was"));
            CHECK_MSG(untouched(m) && m.Peek(ram.counter, 2) == 2 && m.Peek(ram.rng, 2) == 2, Where(r, "two counted"));
        }
    }

    // C29: the per-frame instruction cap
    void Cap(const Release& r, const std::vector<uint8_t>& rom, const Symbols& s)
    {
        {
            Machine m(rom, s);
            m.cpu.sr = 0x2700;
            m.max_instructions_per_frame = 20000;
            CHECK_MSG(Throws([&] { m.Call("WaitUntilVBlank"); }, "no VBlank in 20000 instructions"), Where(r, "a masked wait is caught"));
            CHECK_MSG(m.vints.empty(), Where(r, "and no VINT taken"));
        }
        {
            const uint32_t queue = s("g_DMAOpQueue"), queue_ptr = s("g_DMAOpQueuePtr");
            Machine m(rom, s);
            m.Poke(queue_ptr, 4, queue);
            m.max_instructions_per_frame = 50;
            CHECK_MSG(Throws([&] { m.Call("CopyBasePaletteToActivePalette"); }, "no VBlank"), Where(r, "a cap below a routine's length"));
            Machine n(rom, s);
            n.Poke(queue_ptr, 4, queue);
            CHECK_MSG(!Throws([&] { n.Call("CopyBasePaletteToActivePalette"); }), Where(r, "the default cap lets it run"));
        }
    }

    // C46: the null VDP, DoDMAFill and DoDMACopy
    void Dma(const Release& r, const std::vector<uint8_t>& rom, const Symbols& s)
    {
        const Ram ram(s);
        {
            Machine m(rom, s);
            m.max_instructions_per_frame = 1000;
            m.cpu.d[0] = 0xAAAAC000;
            m.cpu.d[1] = 0xBBBB0FFF;
            m.cpu.d[2] = 0xCCCC1234;
            m.cpu.d[3] = 0xDDDDDDDD;
            bool ran = !Throws([&] { m.Call("DoDMAFill"); });
            CHECK_MSG(ran, Where(r, "DoDMAFill's status poll ends on the null VDP"));
            CHECK_MSG(m.fills.size() == 1 && m.fills[0].frame == 0 && m.fills[0].dest == 0xC000 && m.fills[0].length == 0x0FFF &&
                          m.fills[0].pattern == 0x1234,
                Where(r, "DoDMAFill recorded with d0, d1, d2"));
            CHECK_MSG(m.cpu.d[0] == 0xAAAAC000 && m.cpu.d[1] == 0xBBBB0FFF && m.cpu.d[2] == 0xCCCC1234 && m.cpu.d[3] == 0xDDDDDDDD,
                Where(r, "its registers kept"));
        }
        {
            Machine m(rom, s);
            m.cpu.d[0] = 0x40;
            m.cpu.a[0] = 0xFF0ED0;
            m.cpu.a[1] = 0xC000;
            m.Call("DoDMACopy");
            CHECK_MSG(m.copies.size() == 1 && m.copies[0].source == 0xFF0ED0 && m.copies[0].dest == 0xC000 && m.copies[0].length == 0x40,
                Where(r, "DoDMACopy recorded with a0, a1, d0"));
            CHECK_MSG(m.Peek(ram.dest_hi, 2) == 0x0083, Where(r, "g_DMADestHi ($C000 rol 2) & 3 | $80: " + Hex(m.Peek(ram.dest_hi, 2))));
            CHECK_MSG(m.cpu.sr == 0x2300 && m.vints.empty(), Where(r, "its SR restored"));
        }
        {
            // A VINT raised inside its masked part waits for its move (sp)+,sr
            Machine m(rom, s);
            const uint32_t copy = s("DoDMACopy");
            const uint32_t masked = FindCode(m, copy, {0x46FC, 0x2700}) + 4;
            const uint32_t restore = FindCode(m, masked, {0x46DF});
            m.RaiseAt(masked, 1);
            m.cpu.d[0] = 0x10;
            m.cpu.a[0] = 0xFF0000;
            m.cpu.a[1] = 0x2000;
            m.Call(copy);
            CHECK_MSG(m.vints.size() == 1 && m.vints[0].pc == restore + 2 && m.vints[0].late,
                Where(r, "a VINT in DoDMACopy taken after its move (sp)+,sr"));
        }
    }

    // Friday's update, the game's own, at the start of each wait, behind the HInt mirror's gate
    void Friday(const Release& r, const std::vector<uint8_t>& rom, const Symbols& s)
    {
        const Ram ram(s);
        for (const bool blanked : {true, false})
        {
            Machine m(rom, s);
            m.Poke(ram.friday, 1, 0x01);
            m.Poke(ram.hint_line, 2, blanked ? 0x8A18 : 0x8AB8);
            const std::vector<uint8_t> before = m.ram;
            m.Call("WaitUntilVBlank");
            // What changed but for the VBlank's own (the counters, the clock, flags, display bit) and the stack
            const std::vector<uint32_t> vblank_side = {ram.counter, ram.counter + 1, ram.rng, ram.rng + 1, ram.frames, ram.frames + 1,
                                                       ram.flags, ram.mode2 + 1, ram.dest_hi, ram.dest_hi + 1};
            int changed = 0;
            for (uint32_t i = 0; i < Machine::RAM_SIZE - 0x200; ++i)
            {
                const uint32_t at = Machine::RAM + i;
                if (m.ram[i] != before[i] && std::find(vblank_side.begin(), vblank_side.end(), at) == vblank_side.end())
                {
                    ++changed;
                }
            }
            if (blanked)
            {
                CHECK_MSG(changed == 0 && m.frame == 1, Where(r, "Friday gated off by $8A18: " + std::to_string(changed) + " bytes changed"));
            }
            else
            {
                CHECK_MSG(changed > 0 && m.frame == 1, Where(r, "Friday steps with the gate open"));
            }
        }
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: %s DISASSEMBLY_DIR\n", argv[0]);
        return 2;
    }
    const std::filesystem::path disasm = argv[1];
    for (const Release& r : screens_test::RELEASES)
    {
        const auto base = disasm / ("landstalker_" + std::string(r.name));
        const std::string built = screens_test::CheckBuild(base.string() + ".bin", r);
        CHECK_MSG(built.empty(), Where(r, built));
        if (!built.empty())
        {
            continue;
        }
        const int failed_before = check::failed;
        try
        {
            const std::vector<uint8_t> rom = screens_test::ReadFile(base.string() + ".bin");
            const Symbols symbols = Symbols::Load(base.string() + ".sym", base.string() + ".lst");
            Names(r, rom, symbols);
            VBlankAtWait(r, rom, symbols);
            SoundWait(r, rom, symbols);
            PaletteQueue(r, rom, symbols);
            LateVInt(r, rom, symbols);
            Cap(r, rom, symbols);
            Dma(r, rom, symbols);
            Friday(r, rom, symbols);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, Where(r, e.what()));
        }
        std::printf("%s: %s\n", r.name, check::failed == failed_before ? "ok" : "FAILED");
    }
    std::printf("%s: %d passed, %d failed\n", check::failed == 0 ? "PASS" : "FAIL", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
