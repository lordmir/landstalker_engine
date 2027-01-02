// tests/audio/SoundQueueOracle.cpp: the game's sound queue against each release's own code. Each
// ROM's Trap00Handler (startup.asm:276-294, through the trap #0 vector at $80), ProcessSoundQueue
// (interrupts.asm:208-307, found by its tst.b g_SndQueueWait, the one in the ROM) and EB_PlaySound
// (spritebehaviours.asm:2329-2333, found by its bytes, run to its bra.w on to the next command) run
// on the WaitForCondition oracle's 68000 interpreter (conditions/m68k/Cpu.h) over a RAM holding the
// queue's state, the Z80's bus always granted and its RAM's $1283 (the driver ready) random, the
// writes to the mailbox ($1FFC FADE_IN_PARAMETERS, $1FFD MUSIC_LEVEL, $1FFF NEW_OPERATION) recorded
// in order. The engine's SoundQueue (src/SoundQueue.h) runs the same: from random states (the queue's
// words, with and without holes, the stack's bytes, its depth, the wait), random traps (a word after
// the trap, d0.w for $FFFF, and EB_PlaySound's param with d0.w $0188 as ProcessNextCmd leaves it,
// which queues $01pp) and VBlanks; after each, both must hold the same queue, stack, depth and wait,
// and a VBlank must have written the same bytes in the same order.
//
// Usage: sound_queue_oracle_test [--cases N] ROM...
#include "conditions/m68k/Cpu.h"

#include "SoundQueue.h"

#include <array>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace
{
    int failures = 0, checks = 0;
#define CHECK_MSG(cond, msg)                                                                                           \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            ++failures;                                                                                                \
            if (failures < 100)                                                                                        \
                std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, std::string(msg).c_str());                       \
        }                                                                                                              \
    } while (0)

    // ram.inc's equates (every release's)
    constexpr uint32_t SND_QUEUE_WAIT = 0xFF0F7F, BGM_STACK_DEPTH = 0xFF0F80, BGM_STACK = 0xFF0F81, SOUND_QUEUE = 0xFF0FA0;
    constexpr uint32_t Z80_MEM = 0xA00000, Z80_BUSREQ = 0xA11100;
    constexpr uint32_t Z80_READY = 0x1283; // the driver's ready flag ProcessSoundQueue reads while waiting
    constexpr uint32_t BEHAV_PARAM = 0x2A; // BehavParam(a5)
    constexpr uint32_t SPRITE = 0xFF5400;  // a5: a sprite's slot
    constexpr uint32_t TRAP_WORD = 0xFFF000; // where a trap's word is read from (the trap's return address)
    constexpr uint32_t STACK_TOP = 0xFFFE00;
    constexpr uint32_t RETURN_SENTINEL = 0xF00000;
    constexpr long MAX_STEPS = 20000;

    std::vector<uint8_t> LoadRom(const std::string& path)
    {
        std::ifstream file(path, std::ios::binary);
        return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    }

    std::vector<uint32_t> FindAll(const std::vector<uint8_t>& rom, const std::vector<int>& pattern)
    {
        std::vector<uint32_t> found;
        for (std::size_t at = 0; at + pattern.size() <= rom.size(); at += 2)
        {
            bool match = true;
            for (std::size_t i = 0; i < pattern.size() && match; ++i)
            {
                match = pattern[i] < 0 || rom[at + i] == pattern[i];
            }
            if (match)
            {
                found.push_back(static_cast<uint32_t>(at));
            }
        }
        return found;
    }

    struct Code
    {
        uint32_t trap = 0;    // Trap00Handler
        uint32_t process = 0; // ProcessSoundQueue
        uint32_t play = 0;    // EB_PlaySound
    };

    std::optional<Code> FindCode(const std::vector<uint8_t>& rom, std::string& why)
    {
        Code code;
        if (rom.size() < 0x200)
        {
            why = "too short";
            return std::nullopt;
        }
        code.trap = static_cast<uint32_t>(rom[0x80] << 24 | rom[0x81] << 16 | rom[0x82] << 8 | rom[0x83]) & 0xFFFFFF;
        // movem.l d0-d1/a0,-(sp); movea.l $E(sp),a0; move.w (a0),d1
        if (FindAll(rom, {0x48, 0xE7, 0xC0, 0x80, 0x20, 0x6F, 0x00, 0x0E, 0x32, 0x10}) != std::vector<uint32_t>{code.trap})
        {
            why = "trap #0's vector isn't Trap00Handler";
            return std::nullopt;
        }
        // tst.b (g_SndQueueWait).l, $12 into the routine (after the bus request and its wait)
        const auto wait = FindAll(rom, {0x4A, 0x39, 0x00, 0xFF, 0x0F, 0x7F});
        if (wait.size() != 1)
        {
            why = std::to_string(wait.size()) + " tst.b g_SndQueueWait";
            return std::nullopt;
        }
        code.process = wait[0] - 0x12;
        // move.w #$0100,(Z80_BUSREQ_REG0).l
        if (FindAll(rom, {0x33, 0xFC, 0x01, 0x00, 0x00, 0xA1, 0x11, 0x00}).size() < 1 ||
            rom[code.process] != 0x33 || rom[code.process + 1] != 0xFC || rom[code.process + 4] != 0x00 || rom[code.process + 5] != 0xA1)
        {
            why = "no bus request before tst.b g_SndQueueWait";
            return std::nullopt;
        }
        // move.b BehavParam(a5),d0; trap #0; dc.w $FFFF; bra.w
        const auto play = FindAll(rom, {0x10, 0x2D, 0x00, 0x2A, 0x4E, 0x40, 0xFF, 0xFF, 0x60, 0x00});
        if (play.size() != 1)
        {
            why = std::to_string(play.size()) + " EB_PlaySound";
            return std::nullopt;
        }
        code.play = play[0];
        return code;
    }

    // The ROM, the RAM and the Z80's side of the bus
    class Machine : public m68k::Bus
    {
    public:
        Machine(const std::vector<uint8_t>& rom_, const Code& code_) : rom(rom_), program(rom_), code(code_) {}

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
            address &= 0xFFFFFF;
            if (address == Z80_BUSREQ && size == 2)
            {
                return; // the bus request and its release
            }
            if (address >= Z80_MEM && address < Z80_MEM + 0x2000 && size == 1)
            {
                mailbox.emplace_back(static_cast<uint16_t>(address - Z80_MEM), static_cast<uint8_t>(value));
                return;
            }
            if (address < 0xFF0000)
            {
                throw m68k::Error(address, "a write outside the RAM and the mailbox");
            }
            for (int i = 0; i < size; ++i)
            {
                ram[(address + static_cast<uint32_t>(i) - 0xFF0000) & 0xFFFF] = static_cast<uint8_t>(value >> (8 * (size - 1 - i)));
            }
        }
        uint8_t Byte(uint32_t address) const
        {
            address &= 0xFFFFFF;
            if (address >= 0xFF0000)
            {
                return ram[address - 0xFF0000];
            }
            if (address == Z80_MEM + Z80_READY)
            {
                return z80_ready;
            }
            if (address == Z80_BUSREQ || address == Z80_BUSREQ + 1)
            {
                return 0; // bit 0 clear: the bus is the 68000's
            }
            if (address < rom.size())
            {
                return rom[address];
            }
            throw m68k::Error(address, "a read outside the ROM, the RAM and the Z80's ready flag");
        }

        // trap #0 with the word after it (the trap's frame as TRAP pushes it, the word in the RAM)
        void Trap(uint16_t word, uint32_t d0)
        {
            m68k::Cpu cpu(program, *this);
            cpu.a[7] = STACK_TOP;
            cpu.d[0] = d0;
            Write(TRAP_WORD, 2, word);
            cpu.Push(TRAP_WORD, 4);
            cpu.Push(cpu.sr, 2);
            cpu.pc = code.trap;
            Run(cpu, TRAP_WORD + 2);
            if (cpu.a[7] != STACK_TOP || cpu.d[0] != d0)
            {
                throw m68k::Error(cpu.pc, "Trap00Handler left the stack or d0 changed");
            }
        }
        // EB_PlaySound with this param, d0 as ProcessNextCmd leaves it, run to its bra.w
        void PlaySound(uint8_t param, uint32_t d0)
        {
            m68k::Cpu cpu(program, *this);
            cpu.a[7] = STACK_TOP;
            cpu.a[5] = SPRITE;
            cpu.d[0] = d0;
            Write(SPRITE + BEHAV_PARAM, 1, param);
            cpu.pc = code.play;
            Run(cpu, code.play + 8);
        }
        // A VBlank's ProcessSoundQueue: what it wrote to the Z80
        std::vector<std::pair<uint16_t, uint8_t>> Vblank(uint8_t ready)
        {
            mailbox.clear();
            z80_ready = ready;
            m68k::Cpu cpu(program, *this);
            cpu.a[7] = STACK_TOP - 4;
            Write(cpu.a[7], 4, RETURN_SENTINEL);
            cpu.pc = code.process;
            Run(cpu, RETURN_SENTINEL);
            return mailbox;
        }

        std::vector<uint8_t> ram = std::vector<uint8_t>(0x10000, 0);

    private:
        void Run(m68k::Cpu& cpu, uint32_t until)
        {
            for (long n = 0; cpu.pc != until; ++n)
            {
                if (n == MAX_STEPS)
                {
                    throw m68k::Error(cpu.pc, "runs on");
                }
                cpu.Step();
            }
        }

        const std::vector<uint8_t>& rom;
        m68k::Program program;
        const Code& code;
        uint8_t z80_ready = 0;
        std::vector<std::pair<uint16_t, uint8_t>> mailbox;
    };

    void ToRam(Machine& m, const SoundQueue& q)
    {
        m.Write(SND_QUEUE_WAIT, 1, q.Waiting() ? 1 : 0);
        m.Write(BGM_STACK_DEPTH, 1, q.Depth());
        for (std::size_t i = 0; i < SoundQueue::STACK; ++i)
        {
            m.Write(BGM_STACK + static_cast<uint32_t>(i), 1, q.Stack()[i]);
        }
        for (std::size_t i = 0; i < SoundQueue::SLOTS; ++i)
        {
            m.Write(SOUND_QUEUE + 2 * static_cast<uint32_t>(i), 2, q.Words()[i]);
        }
    }

    std::string Describe(const SoundQueue& q)
    {
        char text[160];
        const auto& w = q.Words();
        const auto& s = q.Stack();
        std::snprintf(text, sizeof text, "{queue %04X %04X %04X %04X stack %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X depth %d wait %d}",
                      w[0], w[1], w[2], w[3], s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7], s[8], s[9], q.Depth(), q.Waiting() ? 1 : 0);
        return text;
    }

    // The RAM as a SoundQueue (the wait byte as set or clear)
    SoundQueue FromRam(const Machine& m, bool& wait_byte_ok)
    {
        std::array<uint16_t, SoundQueue::SLOTS> words{};
        std::array<uint8_t, SoundQueue::STACK> stack{};
        for (std::size_t i = 0; i < SoundQueue::SLOTS; ++i)
        {
            const uint32_t at = SOUND_QUEUE + 2 * static_cast<uint32_t>(i);
            words[i] = static_cast<uint16_t>(m.Byte(at) << 8 | m.Byte(at + 1));
        }
        for (std::size_t i = 0; i < SoundQueue::STACK; ++i)
        {
            stack[i] = m.Byte(BGM_STACK + static_cast<uint32_t>(i));
        }
        const uint8_t wait = m.Byte(SND_QUEUE_WAIT);
        wait_byte_ok = wait == 0 || wait == 1;
        SoundQueue q;
        q.SetState(words, stack, m.Byte(BGM_STACK_DEPTH), wait != 0);
        return q;
    }

    bool Same(const SoundQueue& a, const SoundQueue& b)
    {
        return a.Words() == b.Words() && a.Stack() == b.Stack() && a.Depth() == b.Depth() && a.Waiting() == b.Waiting();
    }

    // The mailbox writes a SoundQueue::Sent stands for, in ProcessSoundQueue's order
    std::vector<std::pair<uint16_t, uint8_t>> Writes(const SoundQueue::Sent& sent)
    {
        const std::pair<uint16_t, std::optional<uint8_t>> all[] = {
            {0x1FFC, sent.fade_in}, {0x1FFD, sent.music_level}, {0x1FFF, sent.command}};
        std::vector<std::pair<uint16_t, uint8_t>> writes;
        for (const auto& [address, value] : all)
        {
            if (value)
            {
                writes.push_back({address, *value});
            }
        }
        return writes;
    }

    std::string Describe(const std::vector<std::pair<uint16_t, uint8_t>>& writes)
    {
        std::string text;
        for (const auto& [address, value] : writes)
        {
            char one[24];
            std::snprintf(one, sizeof one, " %04X=%02X", address, value);
            text += one;
        }
        return text.empty() ? " none" : text;
    }

    // An id worth trying: every kind ProcessSoundQueue sorts, often the stack's top (a repeat)
    uint8_t RandomId(std::mt19937& rng, uint8_t top)
    {
        switch (rng() % 12)
        {
        case 0: return 0;
        case 1: return top;
        case 2: return static_cast<uint8_t>(top | 0x80);
        case 3: return 0xFB;
        case 4: return 0xF0;
        case 5: return 0xFC;
        case 6: return static_cast<uint8_t>(0xFD + rng() % 3);
        case 7: return static_cast<uint8_t>(0x80 + rng() % 0x7B);
        case 8: return static_cast<uint8_t>(0x41 + rng() % 0x3F);
        case 9: return 0x40;
        default: return static_cast<uint8_t>(rng() % 0x40);
        }
    }
    uint16_t RandomWord(std::mt19937& rng, uint8_t top)
    {
        const uint8_t id = RandomId(rng, top);
        const uint8_t high = rng() % 3 == 0 ? static_cast<uint8_t>(rng()) : static_cast<uint8_t>(rng() % 2);
        return static_cast<uint16_t>(high << 8 | id);
    }

    // One ROM: random states, traps and VBlanks
    void Check(const std::string& path, int cases)
    {
        const std::vector<uint8_t> rom = LoadRom(path);
        std::string why;
        const auto code = FindCode(rom, why);
        CHECK_MSG(code.has_value(), path + ": " + why);
        if (!code)
        {
            return;
        }
        std::printf("%s: Trap00Handler $%X, ProcessSoundQueue $%X, EB_PlaySound $%X\n", path.c_str(), code->trap, code->process, code->play);
        std::mt19937 rng(0x50D);
        int traps = 0, plays = 0, vblanks = 0, sends = 0, repeats = 0;
        for (int c = 0; c < cases && failures < 100; ++c)
        {
            Machine m(rom, *code);
            SoundQueue q;
            // A random state: the queue's first words set (sometimes a hole), the stack, its depth
            // (0-10, sometimes any byte), the wait
            std::array<uint16_t, SoundQueue::SLOTS> words{};
            std::array<uint8_t, SoundQueue::STACK> stack{};
            for (auto& b : stack)
            {
                b = rng() % 4 == 0 ? static_cast<uint8_t>(rng()) : static_cast<uint8_t>(rng() % 0x40);
            }
            const std::size_t filled = rng() % (SoundQueue::SLOTS + 1);
            for (std::size_t i = 0; i < filled; ++i)
            {
                words[i] = RandomWord(rng, stack[0]);
            }
            if (rng() % 8 == 0)
            {
                words[rng() % SoundQueue::SLOTS] = 0;
            }
            const uint8_t depth = rng() % 8 == 0 ? static_cast<uint8_t>(rng()) : static_cast<uint8_t>(rng() % 11);
            q.SetState(words, stack, depth, rng() % 4 == 0);
            ToRam(m, q);
            const std::string start = Describe(q);
            const int ops = 1 + static_cast<int>(rng() % 16);
            for (int op = 0; op < ops; ++op)
            {
                std::string what;
                std::vector<std::pair<uint16_t, uint8_t>> game, engine;
                try
                {
                    switch (rng() % 5)
                    {
                    case 0: // the word after the trap
                    {
                        uint16_t word = RandomWord(rng, q.Top());
                        if (word == 0xFFFF)
                        {
                            word = 0x00FF;
                        }
                        what = "trap " + m68k::Hex(word, 4);
                        m.Trap(word, rng());
                        q.Trap(word);
                        ++traps;
                        break;
                    }
                    case 1: // SND_LoadFromD0
                    {
                        const uint32_t d0 = static_cast<uint32_t>(rng() & 0xFFFF0000u) | RandomWord(rng, q.Top());
                        what = "trap $FFFF, d0 " + m68k::Hex(d0, 8);
                        m.Trap(0xFFFF, d0);
                        q.Trap(static_cast<uint16_t>(d0));
                        ++traps;
                        break;
                    }
                    case 2: // EB_PlaySound: d0.w $0188 from ProcessNextCmd's lsl.w #2 of $62
                    {
                        const uint8_t param = RandomId(rng, q.Top());
                        what = "EB_PlaySound " + m68k::Hex(param, 2);
                        m.PlaySound(param, (rng() & 0xFFFF0000u) | 0x0188);
                        q.Trap(static_cast<uint16_t>(0x0100 | param));
                        ++plays;
                        break;
                    }
                    default:
                    {
                        const uint8_t ready = rng() % 2 ? static_cast<uint8_t>(1 + rng() % 255) : 0;
                        what = "VBlank, ready " + std::to_string(ready);
                        const uint8_t top = q.Top();
                        const uint8_t head = static_cast<uint8_t>(q.Words()[0]);
                        const bool head_repeat = !q.Waiting() && q.Words() != std::array<uint16_t, SoundQueue::SLOTS>{} &&
                                                 head != SoundQueue::POP && head < SoundQueue::FIRST_DIRECT && head != SoundQueue::WAIT &&
                                                 head != SoundQueue::LEVEL && (head & SoundQueue::REPEAT_MASK) == top;
                        game = m.Vblank(ready);
                        engine = Writes(q.Vblank(ready != 0));
                        ++vblanks;
                        sends += engine.empty() ? 0 : 1;
                        repeats += head_repeat && engine.empty() ? 1 : 0;
                        break;
                    }
                    }
                }
                catch (const std::exception& e)
                {
                    CHECK_MSG(false, path + ": case " + std::to_string(c) + " from " + start + ", " + what + ": " + e.what());
                    break;
                }
                bool wait_ok = true;
                const SoundQueue ram = FromRam(m, wait_ok);
                CHECK_MSG(wait_ok && Same(ram, q) && game == engine,
                          path + ": case " + std::to_string(c) + " from " + start + ", op " + std::to_string(op) + " " + what +
                              ": the game " + Describe(ram) + " wrote" + Describe(game) + ", the engine " + Describe(q) + " wrote" +
                              Describe(engine));
                if (!Same(ram, q))
                {
                    break;
                }
            }
        }
        std::printf("%s: %d traps, %d EB_PlaySound, %d VBlanks (%d sent something, %d repeats dropped)\n", path.c_str(), traps, plays,
                    vblanks, sends, repeats);
    }
}

int main(int argc, char** argv)
{
    int cases = 20000;
    std::vector<std::string> roms;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--cases" && i + 1 < argc)
        {
            cases = std::stoi(argv[++i]);
        }
        else
        {
            roms.push_back(arg);
        }
    }
    if (roms.empty())
    {
        std::fprintf(stderr, "usage: %s [--cases N] ROM...\n", argv[0]);
        return 2;
    }
    for (const std::string& rom : roms)
    {
        Check(rom, cases);
    }
    std::printf("sound_queue_oracle: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
