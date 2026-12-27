// tests/combat/CombatOracle.h: the combat oracle's harness. It runs a release's own combat routines
// (code/gamelogic/combat.asm) on the WaitForCondition oracle's 68000 interpreter
// (conditions/m68k/Cpu.h) over a hand-built RAM, so that what the engine's combat does can be
// checked against what the game's code does (design.checked.md §7, CB0; the checks come with CB3).
//
// The routines are found in each ROM by their code, not their address (which differs between
// releases): HandleAttack by its start (lea (Player_X).l,a0; move.w #ACT_REFRESH,d0; and.w
// d0,(n*SPRITE_SIZE+QueuedAction)(a0) for slots 1-15..., combat.asm:7-23), whose lea gives the
// sprite table; ProcessDeadEnemies by its loop (lea (Sprite1_X).l,a5; moveq #14,d7; tst.w (a5);
// bmi.s; bclr #CF_DIED,CombatFlags(a5); beq.s; tst.b AICounter(a5); bne.w _MummyRevive; bsr.s
// _HandleEnemyDeath; lea SPRITE_SIZE(a5),a5; dbf d7; rts, :611-628), whose lea must be the
// table's slot 1. What they call runs too, from the same ROM. The sound trap (trap #0 and its
// word, system/startup.asm:276-294) is not run but recorded.
//
// Header-only, C++20, standard library only. No engine or liblandstalker code.
#pragma once

#include "m68k/Cpu.h"

#include <cstdint>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

namespace CombatOracle
{
    // RAM the routines use whose address is the same in every release (ram.asm's equates)
    constexpr uint32_t RNG = 0xFF0FAA;              // g_RNG
    constexpr uint32_t FLAGS = 0xFF1000;            // g_Flags
    constexpr uint32_t SWORD_SWING_FRAME = 0xFF113F; // g_SwordSwingFrame
    constexpr uint32_t GAIA_ATTACK_QUEUED = 0xFF1157; // g_GaiaAttackQueued
    constexpr uint32_t CHARGED_SWORD = 0xFF12E5;    // g_ChargedSword
    // The sprite struct (entity.inc)
    constexpr uint32_t SLOT = 0x80; // SPRITE_SIZE
    constexpr uint32_t RETURN_SENTINEL = 0xF00000; // No code lives there: a run ends at the rts to it
    constexpr long MAX_STEPS = 200000;

    struct Routines
    {
        uint32_t handle_attack = 0;
        uint32_t process_dead_enemies = 0;
        uint32_t sprites = 0; // Player_X: slot 0 of the sprite table
    };

    inline std::vector<uint8_t> LoadRom(const std::string& path)
    {
        std::ifstream file(path, std::ios::binary);
        return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    }

    inline uint32_t Long(const std::vector<uint8_t>& rom, std::size_t at)
    {
        return static_cast<uint32_t>(rom[at] << 24 | rom[at + 1] << 16 | rom[at + 2] << 8 | rom[at + 3]);
    }

    // Where pattern (-1: any byte) is in rom, at even addresses: every place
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

    // The routines, or why they can't be found
    inline std::optional<Routines> Find(const std::vector<uint8_t>& rom, std::string& why)
    {
        // HandleAttack: lea (abs).l,a0; move.w #$4000,d0; and.w d0,(n*$80+$2C)(a0) for n = 1 to 15
        std::vector<int> attack = {0x41, 0xF9, -1, -1, -1, -1, 0x30, 0x3C, 0x40, 0x00};
        for (int n = 1; n <= 15; ++n)
        {
            const int offset = n * static_cast<int>(SLOT) + 0x2C;
            attack.insert(attack.end(), {0xC1, 0x68, offset >> 8, offset & 0xFF});
        }
        // ProcessDeadEnemies: lea (abs).l,a5; moveq #14,d7; tst.w (a5); bmi.s +$1A; bclr #2,$38(a5);
        // beq.s +$0A; tst.b $4D(a5); bne.w (any); bsr.s +$0A; lea $80(a5),a5; dbf d7,-$1C; rts
        const std::vector<int> dead = {0x4B, 0xF9, -1,   -1,   -1,   -1,   0x7E, 0x0E, 0x4A, 0x55, 0x6B, 0x1A, 0x08,
                                       0xAD, 0x00, 0x02, 0x00, 0x38, 0x67, 0x0A, 0x4A, 0x2D, 0x00, 0x4D, 0x66, 0x00,
                                       -1,   -1,   0x61, 0x0A, 0x4B, 0xED, 0x00, 0x80, 0x51, 0xCF, 0xFF, 0xE4, 0x4E, 0x75};
        const auto attacks = FindAll(rom, attack);
        const auto deads = FindAll(rom, dead);
        if (attacks.size() != 1 || deads.size() != 1)
        {
            why = "HandleAttack found " + std::to_string(attacks.size()) + " times, ProcessDeadEnemies " +
                  std::to_string(deads.size()) + " times";
            return std::nullopt;
        }
        Routines routines;
        routines.handle_attack = static_cast<uint32_t>(attacks[0]);
        routines.process_dead_enemies = static_cast<uint32_t>(deads[0]);
        routines.sprites = Long(rom, attacks[0] + 2);
        if (Long(rom, deads[0] + 2) != routines.sprites + SLOT)
        {
            why = "ProcessDeadEnemies doesn't start at HandleAttack's slot 1";
            return std::nullopt;
        }
        return routines;
    }

    // The ROM, and 64 KB of work RAM at $FF0000; writes elsewhere are dropped (as the VDP's)
    class Machine : public m68k::Bus
    {
    public:
        explicit Machine(const std::vector<uint8_t>& rom_) : rom(rom_), program(rom) {}

        uint32_t Read(uint32_t address, int size) override
        {
            uint32_t value = 0;
            for (int i = 0; i < size; ++i)
            {
                value = (value << 8) | Byte(address + static_cast<uint32_t>(i));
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
        uint8_t Byte(uint32_t address) const
        {
            address &= 0xFFFFFF;
            if (address >= 0xFF0000)
            {
                return ram[address - 0xFF0000];
            }
            return address < rom.size() ? rom[address] : 0;
        }
        void SetByte(uint32_t address, uint8_t value) { Write(address, 1, value); }
        void SetWord(uint32_t address, uint16_t value) { Write(address, 2, value); }
        uint16_t Word(uint32_t address) const { return static_cast<uint16_t>(Byte(address) << 8 | Byte(address + 1)); }

        // Calls the routine at entry, as a jsr from the main loop would, with the registers given
        // (none: all zero), until it returns; the sound trap's words are added to sounds. Throws
        // m68k::Error if it runs into code the interpreter lacks, or max_steps without returning.
        m68k::Cpu Run(uint32_t entry, const std::array<uint32_t, 8>& d = {}, const std::array<uint32_t, 8>& a = {})
        {
            m68k::Cpu cpu(program, *this);
            cpu.d = d;
            cpu.a = a;
            cpu.a[7] = 0xFFFE00;
            cpu.a[7] -= 4;
            Write(cpu.a[7], 4, RETURN_SENTINEL);
            cpu.pc = entry;
            for (long n = 0; cpu.pc != RETURN_SENTINEL; ++n)
            {
                if (n == max_steps)
                {
                    throw m68k::Error(cpu.pc, "runs on without returning");
                }
                if (intercept && intercept(cpu))
                {
                    continue;
                }
                if (Word(cpu.pc) == 0x4E40) // trap #0; dc.w sound
                {
                    sounds.push_back(Word(cpu.pc + 2));
                    cpu.pc += 4;
                    continue;
                }
                cpu.Step();
            }
            return cpu;
        }

        std::vector<uint16_t> sounds;
        // The steps a run may take (MAX_STEPS; more for a long loop: the quake's)
        long max_steps = MAX_STEPS;
        // Asked before each instruction: true if it took the step itself (a stub that returns for a
        // routine the run doesn't follow: Rts)
        std::function<bool(m68k::Cpu&)> intercept;

        // An rts as the routine at the cpu's pc would end: back to the caller
        void Rts(m68k::Cpu& cpu)
        {
            cpu.pc = Read(cpu.a[7], 4);
            cpu.a[7] += 4;
        }

    private:
        const std::vector<uint8_t>& rom;
        m68k::Program program;
        std::vector<uint8_t> ram = std::vector<uint8_t>(0x10000, 0);
    };
}
