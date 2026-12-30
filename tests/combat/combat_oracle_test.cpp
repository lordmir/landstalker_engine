// combat_oracle_test: the combat oracle's harness (CombatOracle.h) on each release's ROM: the game's
// own HandleAttack and ProcessDeadEnemies (code/gamelogic/combat.asm), run on the 68000 interpreter
// over a hand-built RAM, against what the asm says they do (design.checked.md §4.2): one sweep
// frame, facing NE with three hostile enemies in the box,
//   - plain: the first in slot order is hit for (MaxHealth >> 2) - Defence, at least $100, plus
//     (base >> 8) * Random($60) (CalculatePlayerDamageOutput: one draw, GameRandom's), gets IF_HURT
//     and the hit sound ($67); the others aren't touched (d6 isn't restored after a hit, so the
//     sweep ends there);
//   - the first invincible: the clink ($52) and flag $143, no damage; the sweep goes on to the next;
//   - the first killed: MarkEnemyDead (CF_DIED, no longer hostile), no sound; ProcessDeadEnemies
//     then plays the death sound ($66) and leaves its health 0;
//   - charged (Gaia, g_ChargedSword 4): the damage times the boost ($140) / $100 (divu, :915).
// CB3 checks the engine's combat against the same runs.
//
// Usage: combat_oracle_test --self-test (the harness on hand-assembled code: ctest runs it), or
// combat_oracle_test <rom> [<rom> ...] (the six releases' ROMs, the user's: not run by ctest).
// Exits 1 if a check fails or a ROM's routines can't be found.
#include "CombatOracle.h"
#include "GameRandom.h"

#include <cstdio>
#include <string>
#include <vector>

namespace
{
    int failures = 0;
    int checks = 0;
    std::string current;

    void Check(bool ok, const std::string& what)
    {
        ++checks;
        if (!ok)
        {
            ++failures;
            std::printf("FAIL %s: %s\n", current.c_str(), what.c_str());
        }
    }

    std::string Hex(uint32_t value)
    {
        char text[16];
        std::snprintf(text, sizeof(text), "$%X", value);
        return text;
    }

    // The sprite struct's fields (entity.inc)
    constexpr uint32_t ROTATION = 0x04, SPRITE_GRAPHIC = 0x0B, INTERACT_FLAGS = 0x0C, Z = 0x12, CENTRE_X = 0x14,
                       CENTRE_Y = 0x16, HITBOX_X_START = 0x18, HITBOX_X_END = 0x1A, HITBOX_Y_START = 0x1C,
                       HITBOX_Y_END = 0x1E, QUEUED_ACTION = 0x2C, GOLD = 0x36, COMBAT_FLAGS = 0x38, SPRITE_TYPE = 0x3B,
                       HEALTH = 0x3E, HITBOX_Z_END = 0x54, DROP_PROBABILITY = 0x78, DEFENCE = 0x7C, MAX_HEALTH = 0x7E;
    constexpr uint8_t IF_HOSTILE = 0x80, IF_HURT = 0x02, CF_INVINCIBLE = 0x01, CF_DIED = 0x04;
    constexpr uint16_t ACT_ATTACK2 = 0x0200, PLAYER_MAX_HEALTH = 0x400, ENEMY_HEALTH = 0x400, SEED = 0x1234;
    constexpr uint16_t HIT_SOUND = 0x67, CLINK_SOUND = 0x52, DEATH_SOUND = 0x66, CLINK_FLAG = 0x143;
    constexpr uint16_t GAIA_BOOST = 0x140; // DamageMultipliers' fourth (combat.asm:910-915)

    enum class Case
    {
        PLAIN,
        INVINCIBLE,
        KILL,
        CHARGED
    };

    // The player at (256, 256) facing NE mid swing (g_SwordSwingFrame 5), three hostile enemies of
    // health $400 in the box NE of them
    void Setup(CombatOracle::Machine& m, uint32_t sprites, Case which)
    {
        using namespace CombatOracle;
        m.SetWord(sprites + CENTRE_X, 0x100);
        m.SetWord(sprites + CENTRE_Y, 0x100);
        m.SetByte(sprites + ROTATION, 0x00); // NE
        m.SetWord(sprites + MAX_HEALTH, PLAYER_MAX_HEALTH);
        m.SetWord(sprites + QUEUED_ACTION, ACT_ATTACK2);
        m.SetByte(CHARGED_SWORD, which == Case::CHARGED ? 4 : 0);
        m.SetByte(SWORD_SWING_FRAME, 5);
        m.SetWord(RNG, SEED);
        for (uint32_t k = 1; k <= 3; ++k)
        {
            const uint32_t e = sprites + SLOT * k;
            m.SetByte(e, 0x10);
            m.SetByte(e + 1, 0x0F);
            m.SetByte(e + INTERACT_FLAGS, IF_HOSTILE);
            m.SetWord(e + HITBOX_X_START, 0xF8);
            m.SetWord(e + HITBOX_X_END, 0x108);
            m.SetWord(e + HITBOX_Y_START, 0xE8);
            m.SetWord(e + HITBOX_Y_END, 0xF8);
            m.SetWord(e + HITBOX_Z_END, 0x10);
            m.SetWord(e + HEALTH, ENEMY_HEALTH);
            m.SetWord(e + DEFENCE, 0);
            m.SetWord(e + DROP_PROBABILITY, 0x40);
            m.SetByte(e + GOLD, 2);
            m.SetByte(e + SPRITE_TYPE, 0x04);
            m.SetByte(e + SPRITE_GRAPHIC, 0x13);
        }
        if (which == Case::INVINCIBLE)
        {
            m.SetByte(sprites + SLOT + COMBAT_FLAGS, CF_INVINCIBLE);
        }
        if (which == Case::KILL)
        {
            m.SetWord(sprites + SLOT + HEALTH, 0x100);
        }
        m.SetWord(sprites + SLOT * 4, 0xFFFF); // the end of the table
    }

    // CalculatePlayerDamageOutput's hit, by the formula, from the seed: the damage and the seed after
    uint16_t Damage(uint16_t seed, uint16_t defence, bool charged, uint16_t& seed_after)
    {
        GameRandom random(seed);
        int base = (PLAYER_MAX_HEALTH >> 2) - defence;
        base = base < 0x100 ? 0x100 : base;
        uint32_t damage = static_cast<uint32_t>(base + (base >> 8) * random.Next(0x60));
        if (charged)
        {
            damage = damage * GAIA_BOOST / 0x100;
        }
        seed_after = random.GetSeed();
        return static_cast<uint16_t>(damage);
    }

    void RunRelease(const std::string& path)
    {
        const auto rom = CombatOracle::LoadRom(path);
        std::string why;
        const auto routines = CombatOracle::Find(rom, why);
        current = path;
        Check(rom.size() >= 0x100000, "a ROM");
        Check(routines.has_value(), "the routines are found: " + why);
        if (!routines)
        {
            return;
        }
        const uint32_t sprites = routines->sprites;
        for (const Case which : {Case::PLAIN, Case::INVINCIBLE, Case::KILL, Case::CHARGED})
        {
            static const char* const names[] = {"plain", "invincible", "kill", "charged"};
            current = path + " " + names[static_cast<int>(which)];
            CombatOracle::Machine m(rom);
            Setup(m, sprites, which);
            try
            {
                m.Run(routines->handle_attack);
            }
            catch (const m68k::Error& e)
            {
                Check(false, std::string("HandleAttack runs: ") + e.what());
                continue;
            }
            uint16_t seed_after = 0;
            const uint16_t damage = Damage(SEED, 0, which == Case::CHARGED, seed_after);
            const uint32_t first = sprites + CombatOracle::SLOT, second = first + CombatOracle::SLOT,
                           third = second + CombatOracle::SLOT;
            Check(m.Word(third + HEALTH) == ENEMY_HEALTH && m.Byte(third + INTERACT_FLAGS) == IF_HOSTILE,
                  "the third isn't touched");
            switch (which)
            {
            case Case::PLAIN:
            case Case::CHARGED:
                Check(m.Word(first + HEALTH) == ENEMY_HEALTH - damage,
                      "the first's health " + Hex(m.Word(first + HEALTH)) + ", expected " + Hex(ENEMY_HEALTH - damage));
                Check(m.Byte(first + INTERACT_FLAGS) == (IF_HOSTILE | IF_HURT), "the first is hurt");
                Check(m.Word(second + HEALTH) == ENEMY_HEALTH && m.Byte(second + INTERACT_FLAGS) == IF_HOSTILE,
                      "the second isn't touched (d6 isn't restored)");
                Check(m.sounds == std::vector<uint16_t>{HIT_SOUND}, "the hit sound");
                Check(m.Word(CombatOracle::RNG) == seed_after, "one draw: seed " + Hex(m.Word(CombatOracle::RNG)));
                break;
            case Case::INVINCIBLE:
            {
                Check(m.Word(first + HEALTH) == ENEMY_HEALTH && m.Byte(first + INTERACT_FLAGS) == IF_HOSTILE,
                      "the invincible one isn't hurt");
                Check((m.Byte(CombatOracle::FLAGS + CLINK_FLAG / 8) & (1 << (CLINK_FLAG % 8))) != 0, "flag $143 is set");
                Check(m.Word(second + HEALTH) == ENEMY_HEALTH - damage,
                      "the second's health " + Hex(m.Word(second + HEALTH)) + ", expected " + Hex(ENEMY_HEALTH - damage));
                Check(m.sounds == std::vector<uint16_t>{CLINK_SOUND, HIT_SOUND}, "the clink, then the hit");
                break;
            }
            case Case::KILL:
                Check((m.Byte(first + COMBAT_FLAGS) & CF_DIED) != 0, "the first is marked dead");
                Check((m.Byte(first + INTERACT_FLAGS) & IF_HOSTILE) == 0, "and is no longer hostile");
                Check(m.sounds.empty(), "no sound for a kill");
                try
                {
                    m.Run(routines->process_dead_enemies);
                    Check(m.Word(first + HEALTH) == 0 && (m.Byte(first + COMBAT_FLAGS) & CF_DIED) == 0,
                          "ProcessDeadEnemies clears its health and CF_DIED");
                    Check(m.sounds == std::vector<uint16_t>{DEATH_SOUND}, "the death sound");
                }
                catch (const m68k::Error& e)
                {
                    Check(false, std::string("ProcessDeadEnemies runs: ") + e.what());
                }
                break;
            }
        }
    }

    // The harness on hand-assembled code at $200 (Find refuses a ROM without the routines)
    void SelfTest()
    {
        current = "self-test";
        std::vector<uint8_t> rom(0x1000, 0);
        // trap #0; dc.w $67; move.w #$1234,d0; divu.w #$100,d0; move.w d0,($FF0FAA).l; rts
        const std::vector<uint8_t> code = {0x4E, 0x40, 0x00, 0x67, 0x30, 0x3C, 0x12, 0x34, 0x80, 0xFC, 0x01,
                                           0x00, 0x33, 0xC0, 0x00, 0xFF, 0x0F, 0xAA, 0x4E, 0x75};
        std::copy(code.begin(), code.end(), rom.begin() + 0x200);
        // bra.s * at $300
        rom[0x300] = 0x60;
        rom[0x301] = 0xFE;
        CombatOracle::Machine m(rom);
        const auto cpu = m.Run(0x200);
        Check(m.sounds == std::vector<uint16_t>{0x67}, "the trap's sound is recorded");
        Check((cpu.d[0] & 0xFFFF) == 0x12 && m.Word(CombatOracle::RNG) == 0x12, "the code runs and returns");
        bool threw = false;
        try
        {
            m.Run(0x300);
        }
        catch (const m68k::Error&)
        {
            threw = true;
        }
        Check(threw, "a run that doesn't return throws");
        std::string why;
        Check(!CombatOracle::Find(rom, why).has_value() && !why.empty(), "no routines in it");
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::printf("usage: %s --self-test | ROM...\n", argv[0]);
        return 2;
    }
    if (std::string(argv[1]) == "--self-test")
    {
        SelfTest();
    }
    else
    {
        for (int i = 1; i < argc; ++i)
        {
            RunRelease(argv[i]);
        }
    }
    std::printf("combat_oracle_test: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
