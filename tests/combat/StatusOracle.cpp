// tests/combat/StatusOracle.cpp: the player's status effects against each release's own code (CB5).
// Each ROM's routines, found by their own bytes, run on the WaitForCondition oracle's 68000
// interpreter (conditions/m68k/Cpu.h, through CombatOracle.h's machine) over a RAM holding the
// player, with what they call running too from the same ROM (RemoveHealth, AddHealth,
// ClearPlayerStatus, PlayerDeath) but RefreshCurrentHealthHUD, QueueFullPaletteDMA, PlaybackInput,
// UpdateControllerInputs and the tile loads (returned from at once, what they were given recorded);
// the sound trap is recorded. The engine's routines (src/combat/Status.h) run on the same state by
// the rules the release's archive holds (entities/combat.yaml's status, player_damage and death,
// input_playback.yaml's uses), and what each leaves must be the same:
// - AddStatusEffect (playerstats.asm:9-44) for every d0 byte, each ring (none, the two wards, another)
//   and random counts: g_PlayerStatus, g_PoisonStepCounter, g_PoisonHitsLeft, g_ParalysisTimer,
//   g_ParalysisCheckCount, the sounds;
// - UpdatePlayerStatusEffects (combat.asm:953-1016) over random states and runs of ticks (walking,
//   standing, speed 1, NOHEAL, the transform's Player_AnimCtrl 1, every count's wrap, deaths, the
//   boots and their cap): the status, the counts, the health, g_Pal0Active (the flash) and its DMA;
//   a death through combat::PlayerDeath (g_PlayerAnimation, the hurt timer, the pending hit, the
//   sound, PlaybackInput's sequence);
// - LoadStatusGfx (statusanim.asm:11-47) for every count and every ailment: whether a frame was
//   loaded, its list and its index (the pointer the movea.l reads);
// - ProcessControlScript's _liveInput (gameloop.asm:69-111) for every pad, status and
//   g_PlayerAnimation: g_Controller1State as the frame reads it (combat::LiveInput);
// - HandleDirectionalInput's dispatch (playermovement.asm:80-123) for every pad, status and
//   g_ControllerPlayback: the handler the jump table reaches, against the handler of
//   combat::ConfuseDirections' directions unconfused (the archive's status.confusion);
// - GameLoop's :58 (Sleep, then j_RestorePalette0, pinned by its bytes) and RestorePalette0
//   (combat.asm:1019-1030) for random lines: the VBlanks it waits for (FlushDMACopyQueue's
//   WaitUntilVBlank), its DMA and the line it leaves, against combat::RestorePalette0VBlanks.
//
// Usage: status_oracle_test [--cases N] ARCHIVE.zip ROM.bin [ARCHIVE.zip ROM.bin]...
#include "CombatOracle.h"

#include "AssetSource.h"
#include "InputPlaybackRules.h"
#include "combat/CombatRules.h"
#include "combat/PlayerDamage.h"
#include "combat/Status.h"

#include <cstdio>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    int failures = 0, checks = 0;
    std::string current;

    void Check(bool ok, const std::string& what)
    {
        ++checks;
        if (!ok)
        {
            ++failures;
            if (failures < 200)
            {
                std::printf("FAIL %s: %s\n", current.c_str(), what.c_str());
            }
        }
    }

    std::string Hex(uint32_t value)
    {
        char text[16];
        std::snprintf(text, sizeof(text), "$%X", value);
        return text;
    }

    uint16_t Word(const std::vector<uint8_t>& rom, std::size_t at) { return static_cast<uint16_t>(rom[at] << 8 | rom[at + 1]); }
    int16_t Signed(uint16_t word) { return static_cast<int16_t>(word); }
    // A bsr.w / beq.w's target: its displacement word at at
    uint32_t Branch(const std::vector<uint8_t>& rom, std::size_t at)
    {
        return static_cast<uint32_t>(static_cast<int64_t>(at) + Signed(Word(rom, at)));
    }
    // A lea d16(pc)'s target: its displacement word at at
    uint32_t PcRelative(const std::vector<uint8_t>& rom, std::size_t at) { return Branch(rom, at); }

    std::size_t FindOne(const std::vector<uint8_t>& rom, const std::vector<int>& pattern, const char* what)
    {
        const auto at = CombatOracle::FindAll(rom, pattern);
        if (at.size() != 1)
        {
            throw std::runtime_error(std::string(what) + " found " + std::to_string(at.size()) + " times");
        }
        return at[0];
    }

    void Expect(const std::vector<uint8_t>& rom, std::size_t at, uint16_t word, const std::string& what)
    {
        if (Word(rom, at) != word)
        {
            throw std::runtime_error(what + " isn't where it is in every release");
        }
    }

    // The sprite struct's fields (entity.inc)
    constexpr uint32_t ACTION1 = 0x2D, ANIM_CTRL = 0x0A, CURRENT_HEALTH = 0x3E, MAX_HEALTH = 0x7E;

    // The routines and RAM in one ROM
    struct Found
    {
        // AddStatusEffect
        uint32_t add = 0, ring = 0, status = 0, poison_steps = 0, poison_hits = 0, paralysis_timer = 0, paralysis_checks = 0;
        // UpdatePlayerStatusEffects and what it calls
        uint32_t update = 0, player = 0, speed = 0, boots = 0, boots_steps = 0, pal0 = 0, palette_dma = 0;
        uint32_t remove_health = 0, add_health = 0, hud = 0, death = 0, animation = 0, hurt_timer = 0, pending = 0, playback_input = 0;
        // LoadStatusGfx
        uint32_t gfx = 0, counter = 0, pick = 0, gfx_queue = 0, gfx_load = 0;
        std::array<uint32_t, combat::STATUS_ICONS> lists{}; // PoisonAnim, ConfusionAnim, ParalysisAnim, CurseAnim
        // ProcessControlScript's _liveInput
        uint32_t control = 0, live = 0, controller1 = 0, controller_playback = 0, update_controller = 0;
        // HandleDirectionalInput's _readInput and HandleDirectionalControl
        uint32_t read_input = 0, table = 0;
    };

    Found Find(const std::vector<uint8_t>& rom)
    {
        Found f;
        {
            // tst.b d0; beq.s; cmpi.b #STATUS_PARALYSIS,d0; bne.s; cmpi.b #imm,(abs).l; beq.s; bra.s;
            // cmpi.b #imm,(abs).l; beq.s; trap #0; dc.w; bset d0,(abs).l; cmpi.b #1,d0; bcs.s
            const std::size_t a = FindOne(rom,
                                          {0x4A, 0x00, 0x67, -1, 0x0C, 0x00, 0x00, 0x02, 0x66, -1, 0x0C, 0x39, -1, -1, -1, -1, -1, -1,
                                           0x67, -1, 0x60, -1, 0x0C, 0x39, -1, -1, -1, -1, -1, -1, 0x67, -1, 0x4E, 0x40, -1, -1,
                                           0x01, 0xF9, -1, -1, -1, -1, 0x0C, 0x00, 0x00, 0x01, 0x65, -1},
                                          "AddStatusEffect");
            Expect(rom, a + 0x38, 0x4239, "AddStatusEffect's clr.b (g_PoisonStepCounter)");
            Expect(rom, a + 0x3E, 0x13FC, "AddStatusEffect's move.b #imm,(g_PoisonHitsLeft)");
            Expect(rom, a + 0x48, 0x33FC, "AddStatusEffect's move.w #imm,(g_ParalysisTimer)");
            Expect(rom, a + 0x50, 0x4239, "AddStatusEffect's clr.b (g_ParalysisCheckCount)");
            f.add = static_cast<uint32_t>(a);
            f.ring = CombatOracle::Long(rom, a + 0x0E);
            f.status = CombatOracle::Long(rom, a + 0x26);
            f.poison_steps = CombatOracle::Long(rom, a + 0x3A);
            f.poison_hits = CombatOracle::Long(rom, a + 0x42);
            f.paralysis_timer = CombatOracle::Long(rom, a + 0x4C);
            f.paralysis_checks = CombatOracle::Long(rom, a + 0x52);
        }
        {
            // cmpi.b #1,(Player_AnimCtrl).l; beq.w; move.b (g_PlayerStatus).l,d0; andi.b #$11,d0;
            // cmpi.b #1,d0; bne.s; move.b (Player_Action+1).l,d0; andi.b #$0F,d0; beq.s
            const std::size_t a = FindOne(rom,
                                          {0x0C, 0x39, 0x00, 0x01, -1, -1, -1, -1, 0x67, 0x00, -1, -1, 0x10, 0x39, -1, -1, -1, -1,
                                           0x02, 0x00, 0x00, 0x11, 0x0C, 0x00, 0x00, 0x01, 0x66, -1, 0x10, 0x39, -1, -1, -1, -1,
                                           0x02, 0x00, 0x00, 0x0F, 0x67, -1},
                                          "UpdatePlayerStatusEffects");
            Expect(rom, a + 0x4E, 0x6100, "UpdatePlayerStatusEffects' bsr.w RemoveHealth");
            Expect(rom, a + 0x58, 0x6700, "UpdatePlayerStatusEffects' beq.w PlayerDeath");
            Expect(rom, a + 0x5C, 0x41F9, "UpdatePlayerStatusEffects' lea (g_Pal0Active).l,a0");
            Expect(rom, a + 0x6C, 0x4EB9, "UpdatePlayerStatusEffects' jsr (j_QueueFullPaletteDMA).l");
            Expect(rom, a + 0x94, 0x0C39, "UpdatePlayerStatusEffects' cmpi.b #ITM_HEALINGBOOTS,(g_EquippedBoots).l");
            Expect(rom, a + 0xC0, 0x1039, "UpdatePlayerStatusEffects' move.b (g_StepCounter).l,d0");
            Expect(rom, a + 0xD8, 0x6100, "UpdatePlayerStatusEffects' bsr.w AddHealth");
            f.update = static_cast<uint32_t>(a);
            f.player = CombatOracle::Long(rom, a + 0x04) - ANIM_CTRL;
            if (CombatOracle::Long(rom, a + 0x4A) != f.player || CombatOracle::Long(rom, a + 0x0E) != f.status)
            {
                throw std::runtime_error("UpdatePlayerStatusEffects' Player_X or g_PlayerStatus isn't AddStatusEffect's");
            }
            f.speed = CombatOracle::Long(rom, a + 0x2C) - 1;
            f.pal0 = CombatOracle::Long(rom, a + 0x5E);
            f.palette_dma = CombatOracle::Long(rom, a + 0x6E);
            f.boots = CombatOracle::Long(rom, a + 0x98);
            f.boots_steps = CombatOracle::Long(rom, a + 0xC2);
            f.remove_health = Branch(rom, a + 0x50);
            f.death = Branch(rom, a + 0x5A);
            f.add_health = Branch(rom, a + 0xDA);
            // RemoveHealth (playerstats.asm): sub.w d0,CurrentHealth(a5); ...; bsr.w RefreshCurrentHealthHUD
            Expect(rom, f.remove_health, 0x916D, "RemoveHealth");
            Expect(rom, f.remove_health + 0x12, 0x6100, "RemoveHealth's bsr.w RefreshCurrentHealthHUD");
            f.hud = Branch(rom, f.remove_health + 0x14);
            Expect(rom, f.add_health, 0xD06D, "AddHealth");
            Expect(rom, f.add_health + 0x1C, 0x6100, "AddHealth's bsr.w RefreshCurrentHealthHUD");
            if (Branch(rom, f.add_health + 0x1E) != f.hud)
            {
                throw std::runtime_error("AddHealth's RefreshCurrentHealthHUD isn't RemoveHealth's");
            }
            // PlayerDeath (combat.asm:846-855): clr.b; clr.b; move.b #1,(g_PlayerAnimation).l; move.b
            // #8,d0; bsr.w PlaybackInput
            Expect(rom, f.death, 0x4239, "PlayerDeath");
            Expect(rom, f.death + 0x0C, 0x13FC, "PlayerDeath's move.b #1,(g_PlayerAnimation).l");
            Expect(rom, f.death + 0x18, 0x6100, "PlayerDeath's bsr.w PlaybackInput");
            f.hurt_timer = CombatOracle::Long(rom, f.death + 0x02);
            f.pending = CombatOracle::Long(rom, f.death + 0x08);
            f.animation = CombatOracle::Long(rom, f.death + 0x10);
            f.playback_input = Branch(rom, f.death + 0x1A);
        }
        {
            // move.b (g_StatusAnimCounter).l,d0; addq.b #1,(same).l; andi.b #imm,d0; bne.s; move.b
            // #imm,d0; lea CurseAnim(pc),a0; btst #STATUS_CURSE,d1; bne.s; move.b #imm,d0; lea
            // ParalysisAnim(pc),a0; btst #2,d1; bne.s; lea ConfusionAnim(pc),a0; btst #1,d1; bne.s;
            // lea PoisonAnim(pc),a0; moveq #0,d1; move.b (counter).l,d1; and.b d0,d1; lsr.b #1,d1;
            // adda.l d1,a0; movea.l (a0),a0
            const std::size_t a = FindOne(rom,
                                          {0x10, 0x39, -1, -1, -1, -1, 0x52, 0x39, -1, -1, -1, -1, 0x02, 0x00, -1, -1, 0x66, -1,
                                           0x10, 0x3C, -1, -1, 0x41, 0xFA, -1, -1, 0x08, 0x01, 0x00, 0x03, 0x66, -1, 0x10, 0x3C,
                                           -1, -1, 0x41, 0xFA, -1, -1, 0x08, 0x01, 0x00, 0x02, 0x66, -1, 0x41, 0xFA, -1, -1,
                                           0x08, 0x01, 0x00, 0x01, 0x66, -1, 0x41, 0xFA, -1, -1, 0x72, 0x00, 0x12, 0x39, -1, -1,
                                           -1, -1, 0xC2, 0x00, 0xE2, 0x09, 0xD1, 0xC1, 0x20, 0x50},
                                          "LoadStatusGfx");
            Expect(rom, a + 0x62, 0x4EF9, "LoadStatusGfx's jmp (j_DecompressAndQueueGfxCopy).l");
            Expect(rom, a + 0x68, 0x4EB9, "LoadStatusGfx's jsr (j_LoadCompressedGfx).l");
            f.gfx = static_cast<uint32_t>(a);
            f.counter = CombatOracle::Long(rom, a + 0x02);
            f.lists[static_cast<std::size_t>(combat::StatusIcon::CURSE)] = PcRelative(rom, a + 0x18);
            f.lists[static_cast<std::size_t>(combat::StatusIcon::PARALYSIS)] = PcRelative(rom, a + 0x26);
            f.lists[static_cast<std::size_t>(combat::StatusIcon::CONFUSION)] = PcRelative(rom, a + 0x30);
            f.lists[static_cast<std::size_t>(combat::StatusIcon::POISON)] = PcRelative(rom, a + 0x3A);
            f.pick = static_cast<uint32_t>(a + 0x4A);
            f.gfx_queue = CombatOracle::Long(rom, a + 0x64);
            f.gfx_load = CombatOracle::Long(rom, a + 0x6A);
        }
        {
            // ProcessControlScript: move.w (g_ControllerPlayback).l,d0; beq.s _liveInput; move.b
            // (g_ControllerPlayback).l,(g_Controller1State).l; cmpi.b #$FE,d0; beq.s; subq.b #1,d0
            const std::size_t a = FindOne(rom,
                                          {0x30, 0x39, -1, -1, -1, -1, 0x67, -1, 0x13, 0xF9, -1, -1, -1, -1, -1, -1, -1, -1, 0x0C,
                                           0x00, 0x00, 0xFE, 0x67, -1, 0x53, 0x00, 0x66, -1},
                                          "ProcessControlScript");
            f.control = static_cast<uint32_t>(a);
            f.controller_playback = CombatOracle::Long(rom, a + 0x02);
            f.controller1 = CombatOracle::Long(rom, a + 0x0E);
            f.live = static_cast<uint32_t>(a + 0x08 + static_cast<int8_t>(rom[a + 0x07]));
            // _liveInput: tst.b (g_PlayerAnimation).l; bne.s _animLock; bsr.w UpdateControllerInputs;
            // btst #STATUS_PARALYSIS,(g_PlayerStatus).l; beq.s; andi.b #imm,(g_Controller1State).l
            Expect(rom, f.live, 0x4A39, "_liveInput's tst.b (g_PlayerAnimation).l");
            Expect(rom, f.live + 0x08, 0x6100, "_liveInput's bsr.w UpdateControllerInputs");
            Expect(rom, f.live + 0x0C, 0x0839, "_liveInput's btst #STATUS_PARALYSIS");
            Expect(rom, f.live + 0x16, 0x0239, "_liveInput's andi.b");
            if (CombatOracle::Long(rom, f.live + 0x02) != f.animation || CombatOracle::Long(rom, f.live + 0x10) != f.status ||
                CombatOracle::Long(rom, f.live + 0x1A) != f.controller1)
            {
                throw std::runtime_error("_liveInput's RAM isn't the other routines'");
            }
            f.update_controller = Branch(rom, f.live + 0x0A);
        }
        {
            // HandleDirectionalInput's _readInput: move.b (g_Controller1State).l,d0; lea
            // (Player_X).l,a5; andi.b #$0F,d0; tst.w (g_ControllerPlayback).l; bne.s; move.b
            // (g_PlayerStatus).l,d1; andi.b #2,d1; lsl.b #3,d1; or.b d1,d0; lsl.b #2,d0; ext.w d0;
            // jmp HandleDirectionalControl(pc,d0.w)
            const std::size_t a = FindOne(rom,
                                          {0x10, 0x39, -1, -1, -1, -1, 0x4B, 0xF9, -1, -1, -1, -1, 0x02, 0x00, 0x00, 0x0F, 0x4A, 0x79,
                                           -1, -1, -1, -1, 0x66, -1, 0x12, 0x39, -1, -1, -1, -1, 0x02, 0x01, 0x00, 0x02, 0xE7, 0x09,
                                           0x80, 0x01, 0xE5, 0x08, 0x48, 0x80, 0x4E, 0xFB, 0x00, -1},
                                          "HandleDirectionalInput's dispatch");
            if (CombatOracle::Long(rom, a + 0x02) != f.controller1 || CombatOracle::Long(rom, a + 0x12) != f.controller_playback ||
                CombatOracle::Long(rom, a + 0x1A) != f.status)
            {
                throw std::runtime_error("HandleDirectionalInput's RAM isn't the other routines'");
            }
            f.read_input = static_cast<uint32_t>(a);
            f.table = static_cast<uint32_t>(a + 0x2C + static_cast<int8_t>(rom[a + 0x2D]));
        }
        return f;
    }

    // --- AddStatusEffect

    struct AddState
    {
        uint8_t d0 = 0, ring = 0, status = 0, steps = 0, hits = 0, checks = 0;
        uint16_t timer = 0;
    };

    void CompareAdd(const std::vector<uint8_t>& rom, const Found& f, const combat::StatusRules& rules, const AddState& s, int& applied)
    {
        CombatOracle::Machine m(rom);
        m.SetByte(f.ring, s.ring);
        m.SetByte(f.status, s.status);
        m.SetByte(f.poison_steps, s.steps);
        m.SetByte(f.poison_hits, s.hits);
        m.SetWord(f.paralysis_timer, s.timer);
        m.SetByte(f.paralysis_checks, s.checks);
        m.Run(f.add, {s.d0});
        combat::StatusRam ram;
        ram.ring = s.ring;
        ram.status = s.status;
        ram.poison_steps = s.steps;
        ram.poison_hits_left = s.hits;
        ram.paralysis_timer = s.timer;
        ram.paralysis_checks = s.checks;
        std::vector<uint8_t> sounds;
        const bool done = combat::AddStatusEffect(s.d0, ram, rules, sounds);
        applied += done;
        const std::string where = "AddStatusEffect d0 " + Hex(s.d0) + " ring " + Hex(s.ring) + " status " + Hex(s.status);
        std::vector<uint8_t> game_sounds;
        for (const uint16_t sound : m.sounds)
        {
            game_sounds.push_back(static_cast<uint8_t>(sound));
        }
        Check(game_sounds == sounds, where + ": the sounds");
        Check(done == !m.sounds.empty(), where + ": applied");
        Check(m.Byte(f.status) == ram.status, where + ": g_PlayerStatus " + Hex(m.Byte(f.status)) + " vs " + Hex(ram.status));
        Check(m.Byte(f.poison_steps) == ram.poison_steps, where + ": g_PoisonStepCounter");
        Check(m.Byte(f.poison_hits) == ram.poison_hits_left, where + ": g_PoisonHitsLeft");
        Check(m.Word(f.paralysis_timer) == ram.paralysis_timer, where + ": g_ParalysisTimer");
        Check(m.Byte(f.paralysis_checks) == ram.paralysis_checks, where + ": g_ParalysisCheckCount");
    }

    // --- UpdatePlayerStatusEffects

    struct TickState
    {
        uint8_t status = 0, anim_ctrl = 0, action1 = 0, steps = 0, hits = 0, boots = 0, boots_steps = 0;
        uint8_t animation = 0, hurt_timer = 0, pending = 0;
        uint16_t speed = 0, timer = 0, health = 0, max_health = 0;
    };

    struct TickResult
    {
        TickState state;
        bool flash = false, dma = false;
        std::vector<uint8_t> sounds;
        std::optional<std::size_t> playback;
    };

    // The game's: the RAM kept in m between ticks
    void LoadTick(CombatOracle::Machine& m, const Found& f, const TickState& s)
    {
        m.SetByte(f.status, s.status);
        m.SetByte(f.player + ANIM_CTRL, s.anim_ctrl);
        m.SetByte(f.player + ACTION1, s.action1);
        m.SetWord(f.speed, s.speed);
        m.SetByte(f.poison_steps, s.steps);
        m.SetByte(f.poison_hits, s.hits);
        m.SetWord(f.paralysis_timer, s.timer);
        m.SetByte(f.boots, s.boots);
        m.SetByte(f.boots_steps, s.boots_steps);
        m.SetWord(f.player + CURRENT_HEALTH, s.health);
        m.SetWord(f.player + MAX_HEALTH, s.max_health);
        m.SetByte(f.animation, s.animation);
        m.SetByte(f.hurt_timer, s.hurt_timer);
        m.SetByte(f.pending, s.pending);
    }

    TickResult RunTickRom(const std::vector<uint8_t>& rom, const Found& f, const TickState& s)
    {
        CombatOracle::Machine m(rom);
        LoadTick(m, f, s);
        for (uint32_t i = 0; i < 16; ++i)
        {
            m.SetWord(f.pal0 + 2 * i, 0);
        }
        TickResult out;
        m.intercept = [&](m68k::Cpu& cpu)
        {
            if (cpu.pc == f.hud)
            {
                m.Rts(cpu);
                return true;
            }
            if (cpu.pc == f.palette_dma)
            {
                out.dma = true;
                m.Rts(cpu);
                return true;
            }
            if (cpu.pc == f.playback_input)
            {
                out.playback = static_cast<std::size_t>(cpu.d[0] & 0xFF);
                m.Rts(cpu);
                return true;
            }
            return false;
        };
        m.Run(f.update);
        TickState& r = out.state;
        r = s;
        r.status = m.Byte(f.status);
        r.steps = m.Byte(f.poison_steps);
        r.hits = m.Byte(f.poison_hits);
        r.timer = m.Word(f.paralysis_timer);
        r.boots_steps = m.Byte(f.boots_steps);
        r.health = m.Word(f.player + CURRENT_HEALTH);
        r.animation = m.Byte(f.animation);
        r.hurt_timer = m.Byte(f.hurt_timer);
        r.pending = m.Byte(f.pending);
        bool all = true, none = true;
        for (uint32_t i = 0; i < 16; ++i)
        {
            const uint16_t colour = m.Word(f.pal0 + 2 * i);
            all = all && colour == 0x0EEE;
            none = none && colour == 0;
        }
        Check(all || none, "g_Pal0Active part written");
        // (The colour is the archive's: compared through the rules below)
        out.flash = all;
        for (const uint16_t sound : m.sounds)
        {
            out.sounds.push_back(static_cast<uint8_t>(sound));
        }
        return out;
    }

    TickResult RunTickEngine(const combat::StatusRules& rules, const combat::PlayerDamageRules& damage, const TickState& s,
                             combat::StatusOutcome& outcome)
    {
        combat::StatusRam ram;
        ram.status = s.status;
        ram.poison_steps = s.steps;
        ram.poison_hits_left = s.hits;
        ram.paralysis_timer = s.timer;
        ram.boots_steps = s.boots_steps;
        ram.health = s.health;
        ram.max_health = s.max_health;
        ram.action = s.action1;
        ram.speed = s.speed;
        ram.boots = s.boots;
        ram.transformed = s.anim_ctrl == 1;
        outcome = combat::UpdatePlayerStatusEffects(ram, rules);
        TickResult out;
        TickState& r = out.state;
        r = s;
        r.status = ram.status;
        r.steps = ram.poison_steps;
        r.hits = ram.poison_hits_left;
        r.timer = ram.paralysis_timer;
        r.boots_steps = ram.boots_steps;
        r.health = ram.health;
        out.flash = outcome.flash && rules.poison_flash_colour == 0x0EEE;
        out.dma = outcome.flash;
        if (outcome.died)
        {
            // beq.w PlayerDeath: the session's, through combat::PlayerDeath
            combat::PlayerDamageRam death;
            death.special_animation = r.animation;
            death.hurt_timer = r.hurt_timer;
            death.pending_code = r.pending;
            death.status = r.status;
            combat::PlayerDamageOutcome dead;
            combat::PlayerDeath(death, damage, dead);
            r.animation = death.special_animation;
            r.hurt_timer = death.hurt_timer;
            r.pending = death.pending_code;
            r.status = death.status;
            out.sounds = dead.sounds;
            out.playback = dead.playback;
        }
        return out;
    }

    std::string Describe(const TickState& s)
    {
        return "status " + Hex(s.status) + " animctrl " + Hex(s.anim_ctrl) + " action1 " + Hex(s.action1) + " speed " + Hex(s.speed) +
               " steps " + Hex(s.steps) + " hits " + Hex(s.hits) + " timer " + Hex(s.timer) + " boots " + Hex(s.boots) + " bootsteps " +
               Hex(s.boots_steps) + " health " + Hex(s.health) + "/" + Hex(s.max_health);
    }

    struct TickCoverage
    {
        int skipped = 0, hit = 0, died = 0, flash = 0, worn = 0, paralysis = 0, heal = 0, capped = 0;
    };

    // One tick on both; the game's state after it
    TickState CompareTick(const std::vector<uint8_t>& rom, const Found& f, const combat::StatusRules& rules,
                          const combat::PlayerDamageRules& damage, const TickState& s, TickCoverage& coverage)
    {
        const TickResult game = RunTickRom(rom, f, s);
        combat::StatusOutcome outcome;
        const TickResult engine = RunTickEngine(rules, damage, s, outcome);
        const TickState& g = game.state;
        const TickState& e = engine.state;
        const std::string where = Describe(s);
        coverage.skipped += !outcome.ran;
        coverage.hit += outcome.poison_hit;
        coverage.died += outcome.died;
        coverage.flash += outcome.flash;
        coverage.worn += outcome.poison_worn_off;
        coverage.paralysis += outcome.paralysis_worn_off;
        coverage.heal += outcome.boots_heal;
        coverage.capped += outcome.boots_heal && e.health == s.max_health;
        Check(g.status == e.status, where + ": g_PlayerStatus " + Hex(g.status) + " vs " + Hex(e.status));
        Check(g.steps == e.steps, where + ": g_PoisonStepCounter " + Hex(g.steps) + " vs " + Hex(e.steps));
        Check(g.hits == e.hits, where + ": g_PoisonHitsLeft " + Hex(g.hits) + " vs " + Hex(e.hits));
        Check(g.timer == e.timer, where + ": g_ParalysisTimer " + Hex(g.timer) + " vs " + Hex(e.timer));
        Check(g.boots_steps == e.boots_steps, where + ": g_StepCounter " + Hex(g.boots_steps) + " vs " + Hex(e.boots_steps));
        Check(g.health == e.health, where + ": health " + Hex(g.health) + " vs " + Hex(e.health));
        Check(g.animation == e.animation, where + ": g_PlayerAnimation " + Hex(g.animation) + " vs " + Hex(e.animation));
        Check(g.hurt_timer == e.hurt_timer, where + ": g_PlayerHurtTimer");
        Check(g.pending == e.pending, where + ": g_PlayerPendingHit");
        Check(game.flash == engine.flash, where + ": the flash");
        Check(game.dma == engine.dma, where + ": QueueFullPaletteDMA");
        Check(game.sounds == engine.sounds, where + ": the sounds");
        Check(game.playback == engine.playback, where + ": PlaybackInput");
        return g;
    }

    TickState RandomTick(std::mt19937& rng)
    {
        const auto pick = [&](uint32_t n) { return static_cast<uint32_t>(rng() % n); };
        TickState s;
        s.status = static_cast<uint8_t>(pick(4) == 0 ? pick(256) : pick(32));
        s.anim_ctrl = static_cast<uint8_t>(pick(6) == 0 ? 1 : pick(3) == 0 ? pick(256) : 0);
        s.action1 = static_cast<uint8_t>(pick(3) == 0 ? pick(256) : (pick(2) ? 1u << pick(4) : 0));
        // (A word whose low byte is 1 and high byte not 0: the speed test is cmpi.b, its low byte alone)
        s.speed = static_cast<uint16_t>(pick(4) == 0 ? pick(0x10000) : pick(3) == 0 ? 1 : pick(4) == 0 ? (pick(255) + 1) << 8 | 1 : 2);
        s.steps = static_cast<uint8_t>(pick(3) == 0 ? (pick(2) ? 0x80 : 0x00) : pick(256));
        s.hits = static_cast<uint8_t>(pick(3) == 0 ? pick(3) : pick(256));
        s.timer = static_cast<uint16_t>(pick(3) == 0 ? pick(3) : pick(0x10000));
        s.boots = static_cast<uint8_t>(pick(2) == 0 ? 7 : pick(16));
        s.boots_steps = static_cast<uint8_t>(pick(3) == 0 ? 0xFF : pick(256));
        s.max_health = static_cast<uint16_t>(pick(4) == 0 ? 0xFFFF : pick(0x10000));
        s.health = static_cast<uint16_t>(pick(4) == 0 ? pick(0x200) : pick(4) == 0 ? s.max_health - pick(0x200) : pick(0x10000));
        s.animation = static_cast<uint8_t>(pick(256));
        s.hurt_timer = static_cast<uint8_t>(pick(256));
        s.pending = static_cast<uint8_t>(pick(256));
        return s;
    }

    // --- LoadStatusGfx

    struct GfxResult
    {
        uint8_t counter = 0;
        std::optional<uint32_t> list_entry; // the address the movea.l (a0),a0 read
        bool loaded = false;
    };

    GfxResult RunGfxRom(const std::vector<uint8_t>& rom, const Found& f, uint8_t counter, uint8_t d1)
    {
        CombatOracle::Machine m(rom);
        m.SetByte(f.counter, counter);
        GfxResult out;
        m.intercept = [&](m68k::Cpu& cpu)
        {
            if (cpu.pc == f.pick)
            {
                out.list_entry = cpu.a[0];
                return false;
            }
            if (cpu.pc == f.gfx_queue || cpu.pc == f.gfx_load)
            {
                out.loaded = true;
                m.Rts(cpu);
                return true;
            }
            return false;
        };
        m.Run(f.gfx, {0, d1});
        out.counter = m.Byte(f.counter);
        return out;
    }

    // --- _liveInput and the dispatch

    uint8_t RunLiveInput(const std::vector<uint8_t>& rom, const Found& f, uint8_t pad, uint8_t animation, uint8_t status)
    {
        CombatOracle::Machine m(rom);
        m.SetWord(f.controller_playback, 0);
        m.SetByte(f.animation, animation);
        m.SetByte(f.status, status);
        m.SetByte(f.controller1, 0x5A); // What the last frame left
        m.intercept = [&](m68k::Cpu& cpu)
        {
            if (cpu.pc == f.update_controller)
            {
                m.SetByte(f.controller1, pad);
                m.Rts(cpu);
                return true;
            }
            return false;
        };
        m.Run(f.control);
        return m.Byte(f.controller1);
    }

    // The handler the jump table reaches: the first instruction outside the table (_noMove's rts
    // just past it included)
    uint32_t RunDispatch(const std::vector<uint8_t>& rom, const Found& f, uint8_t pad, uint8_t status, uint16_t playback)
    {
        CombatOracle::Machine m(rom);
        m.SetByte(f.controller1, pad);
        m.SetByte(f.status, status);
        m.SetWord(f.controller_playback, playback);
        std::optional<uint32_t> reached;
        bool jumped = false;
        m.intercept = [&](m68k::Cpu& cpu)
        {
            if (cpu.pc >= f.table && cpu.pc < f.table + 4 * 32)
            {
                jumped = true;
                return false;
            }
            if (jumped)
            {
                reached = cpu.pc;
                m.Rts(cpu);
                return true;
            }
            return false;
        };
        m.Run(f.read_input);
        if (!reached)
        {
            throw std::runtime_error("the dispatch didn't go through HandleDirectionalControl");
        }
        return *reached;
    }

    // --- GameLoop's :58 RestorePalette0 and its VBlank

    struct Restore
    {
        uint32_t routine = 0, base = 0, wait = 0;
    };

    Restore FindRestore(const std::vector<uint8_t>& rom, const Found& f)
    {
        Restore r;
        // tst.w (g_Pal0Active).l; beq.s _palDone; lea (g_Pal0Base).l,a0; lea (g_Pal0Active).l,a1;
        // moveq #15,d7; move.w (a0)+,(a1)+; dbf d7; jsr (j_QueueFullPaletteDMA).l;
        // jsr (j_FlushDMACopyQueue).l; rts
        const std::size_t a = FindOne(rom,
                                      {0x4A, 0x79, -1, -1, -1, -1, 0x67, 0x20, 0x41, 0xF9, -1, -1, -1, -1, 0x43, 0xF9, -1, -1, -1, -1,
                                       0x7E, 0x0F, 0x32, 0xD8, 0x51, 0xCF, 0xFF, 0xFC, 0x4E, 0xB9, -1, -1, -1, -1, 0x4E, 0xB9, -1, -1,
                                       -1, -1, 0x4E, 0x75},
                                      "RestorePalette0");
        if (CombatOracle::Long(rom, a + 2) != f.pal0 || CombatOracle::Long(rom, a + 0x10) != f.pal0 ||
            CombatOracle::Long(rom, a + 0x1E) != f.palette_dma)
        {
            throw std::runtime_error("RestorePalette0's g_Pal0Active or QueueFullPaletteDMA isn't UpdatePlayerStatusEffects'");
        }
        r.routine = static_cast<uint32_t>(a);
        r.base = CombatOracle::Long(rom, a + 0x0A);
        // j_FlushDMACopyQueue: jmp (FlushDMACopyQueue).l; FlushDMACopyQueue: bsr.s
        // EnableDMAQueueProcessing; bra.w WaitUntilVBlank
        const uint32_t jump = CombatOracle::Long(rom, a + 0x24);
        Expect(rom, jump, 0x4EF9, "j_FlushDMACopyQueue's jmp");
        const uint32_t flush = CombatOracle::Long(rom, jump + 2);
        Expect(rom, flush + 2, 0x6000, "FlushDMACopyQueue's bra.w WaitUntilVBlank");
        Expect(rom, flush, 0x61F4, "FlushDMACopyQueue's bsr.s EnableDMAQueueProcessing");
        r.wait = Branch(rom, flush + 4);
        // WaitUntilVBlank: bsr.w Return; bsr.w UpdateFridayAnimation; bset #INTF_FRAME,...
        Expect(rom, r.wait, 0x6100, "WaitUntilVBlank's bsr.w Return");
        Expect(rom, r.wait + 8, 0x08F9, "WaitUntilVBlank's bset");
        // GameLoop's tail: move.w (SlowDown).w,d0; bsr.w Sleep; jsr (j_RestorePalette0).l; tst.b d0;
        // rts. j_RestorePalette0: jmp RestorePalette0(pc)
        const std::size_t tail = FindOne(rom, {0x30, 0x38, -1, -1, 0x61, 0x00, -1, -1, 0x4E, 0xB9, -1, -1, -1, -1, 0x4A, 0x00, 0x4E, 0x75},
                                         "GameLoop's Sleep and RestorePalette0");
        const uint32_t jump_restore = CombatOracle::Long(rom, tail + 0x0A);
        Expect(rom, jump_restore, 0x4EFA, "j_RestorePalette0's jmp");
        if (Branch(rom, jump_restore + 2) != r.routine)
        {
            throw std::runtime_error("GameLoop's j_RestorePalette0 doesn't reach RestorePalette0");
        }
        return r;
    }

    // RestorePalette0 on g_Pal0Active and g_Pal0Base as given: the VBlanks it waited for (stopped at
    // WaitUntilVBlank), whether it queued the full palette DMA, the line it left
    struct RestoreResult
    {
        int vblanks = 0;
        bool dma = false;
        std::array<uint16_t, 16> active{};
    };

    RestoreResult RunRestoreRom(const std::vector<uint8_t>& rom, const Found& f, const Restore& r, const std::array<uint16_t, 16>& active,
                                const std::array<uint16_t, 16>& base)
    {
        CombatOracle::Machine m(rom);
        for (uint32_t i = 0; i < 16; ++i)
        {
            m.SetWord(f.pal0 + 2 * i, active[i]);
            m.SetWord(r.base + 2 * i, base[i]);
        }
        RestoreResult out;
        m.intercept = [&](m68k::Cpu& cpu)
        {
            if (cpu.pc == f.palette_dma)
            {
                out.dma = true;
                m.Rts(cpu);
                return true;
            }
            if (cpu.pc == r.wait)
            {
                ++out.vblanks;
                m.Rts(cpu);
                return true;
            }
            return false;
        };
        m.Run(r.routine);
        for (uint32_t i = 0; i < 16; ++i)
        {
            out.active[i] = m.Word(f.pal0 + 2 * i);
        }
        return out;
    }

    int CheckRestore(const std::vector<uint8_t>& rom, const Found& f, std::mt19937& rng)
    {
        const Restore r = FindRestore(rom, f);
        int waited = 0;
        for (int n = 0; n < 4096; ++n)
        {
            std::array<uint16_t, 16> active{}, base{};
            for (std::size_t i = 0; i < 16; ++i)
            {
                active[i] = static_cast<uint16_t>(rng());
                base[i] = static_cast<uint16_t>(rng());
            }
            // Colour 0: none (a room's), the flash's, one bit of each
            active[0] = n < 16 ? static_cast<uint16_t>(1u << n) : n % 3 == 0 ? 0 : n % 3 == 1 ? 0x0EEE : active[0];
            const RestoreResult game = RunRestoreRom(rom, f, r, active, base);
            const int engine = combat::RestorePalette0VBlanks(active[0]);
            const std::string where = "RestorePalette0 colour 0 " + Hex(active[0]);
            Check(game.vblanks == engine, where + ": VBlanks " + std::to_string(game.vblanks) + " vs " + std::to_string(engine));
            Check(game.dma == (engine > 0), where + ": the DMA");
            Check(game.active == (engine > 0 ? base : active), where + ": the line left");
            waited += game.vblanks;
        }
        Check(waited > 0 && waited < 4096, "RestorePalette0 both ways");
        return waited;
    }

    void CheckRelease(const std::string& archive, const std::string& rom_path, int cases)
    {
        current = rom_path;
        const auto rom = CombatOracle::LoadRom(rom_path);
        const Found f = Find(rom);
        const auto assets = OpenAssetSource(archive);
        const combat::StatusRules rules = combat::MakeStatusRules(assets->GetCombatRules());
        const combat::PlayerDamageRules damage = combat::MakePlayerDamageRules(assets->GetCombatRules(), assets->GetInputPlaybackRules());
        const int before = failures;
        std::mt19937 rng(0x5747);
        const auto pick = [&](uint32_t n) { return static_cast<uint32_t>(rng() % n); };

        // AddStatusEffect: every d0 byte, each ring
        int applied = 0, adds = 0;
        for (int d0 = 0; d0 < 256; ++d0)
        {
            for (const uint8_t ring : {uint8_t{0}, rules.poison_paralysis_ward_item, rules.ailment_ward_item, uint8_t{0x0F}})
            {
                AddState s;
                s.d0 = static_cast<uint8_t>(d0);
                s.ring = ring;
                s.status = static_cast<uint8_t>(pick(256));
                s.steps = static_cast<uint8_t>(pick(256));
                s.hits = static_cast<uint8_t>(pick(256));
                s.timer = static_cast<uint16_t>(pick(0x10000));
                s.checks = static_cast<uint8_t>(pick(256));
                CompareAdd(rom, f, rules, s, applied);
                ++adds;
            }
        }
        Check(applied > 0 && applied < adds, "AddStatusEffect both ways");

        // UpdatePlayerStatusEffects: random single ticks
        TickCoverage coverage;
        for (int n = 0; n < cases; ++n)
        {
            CompareTick(rom, f, rules, damage, RandomTick(rng), coverage);
        }
        // Runs of ticks, the game's state carried: a poisoned, paralysed walk in the Healing Boots
        // through every hit to the wear-off or the death; standing and pushing ticks among them
        int runs_died = 0, runs_worn = 0;
        for (int run = 0; run < 24; ++run)
        {
            TickState s;
            s.status = static_cast<uint8_t>(0x05 | (run % 3 == 0 ? 0x08 : 0) | (run % 7 == 0 ? 0x10 : 0));
            s.steps = static_cast<uint8_t>(pick(256));
            s.hits = rules.poison_hits;
            s.timer = static_cast<uint16_t>(300 + pick(1200));
            s.boots = rules.healing_boots_item;
            s.boots_steps = static_cast<uint8_t>(pick(256));
            s.max_health = static_cast<uint16_t>(0x400 + 0x100 * pick(8));
            s.health = run % 2 == 0 ? static_cast<uint16_t>(0x300 + pick(0x100)) : s.max_health;
            for (int t = 0; t < 2400; ++t)
            {
                const uint32_t mode = pick(16);
                s.action1 = static_cast<uint8_t>(mode == 0 ? 0 : 1u << (t % 4));
                s.speed = static_cast<uint16_t>(mode == 1 ? 1 : 2);
                s = CompareTick(rom, f, rules, damage, s, coverage);
                if (s.animation == 1)
                {
                    ++runs_died;
                    break;
                }
                if (!(s.status & 0x01) && (s.status & 0x10) == 0)
                {
                    ++runs_worn;
                    break;
                }
            }
        }
        Check(coverage.skipped > 0 && coverage.hit > 0 && coverage.died > 0 && coverage.flash > 0 && coverage.worn > 0 &&
                  coverage.paralysis > 0 && coverage.heal > 0 && coverage.capped > 0,
              "every tick outcome reached");
        Check(runs_died > 0 && runs_worn > 0, "runs to a death and to the wear-off");

        // LoadStatusGfx: every count, every ailment the icon shows
        int loaded = 0;
        for (int counter = 0; counter < 256; ++counter)
        {
            for (uint8_t d1 = 1; d1 < 16; ++d1)
            {
                const GfxResult game = RunGfxRom(rom, f, static_cast<uint8_t>(counter), d1);
                uint8_t engine_counter = static_cast<uint8_t>(counter);
                const auto frame = combat::StepStatusIcon(engine_counter, static_cast<uint8_t>(d1 | (counter & 0xF0)), rules);
                const std::string where = "LoadStatusGfx count " + Hex(static_cast<uint32_t>(counter)) + " d1 " + Hex(d1);
                Check(game.counter == engine_counter, where + ": the count");
                Check(game.loaded == frame.has_value() && game.list_entry.has_value() == frame.has_value(), where + ": a frame loaded");
                if (frame && game.list_entry)
                {
                    ++loaded;
                    const uint32_t entry = f.lists[static_cast<std::size_t>(frame->icon)] + 4 * static_cast<uint32_t>(frame->index);
                    Check(*game.list_entry == entry, where + ": the frame " + Hex(*game.list_entry) + " vs " + Hex(entry));
                    Check(frame->index < combat::StatusIconFrames(frame->icon, rules), where + ": within the list's frames");
                }
            }
        }
        Check(loaded == 32 * 15, "a frame every 8 counts");

        // _liveInput: every pad, the paralysis bit and not, g_PlayerAnimation 0 and not
        for (int pad = 0; pad < 256; ++pad)
        {
            for (const uint8_t status : {uint8_t{0x00}, uint8_t{0x04}, uint8_t{0xFB}, uint8_t{0xFF}})
            {
                for (const uint8_t animation : {uint8_t{0}, uint8_t{1}, uint8_t{0x80}})
                {
                    const uint8_t game = RunLiveInput(rom, f, static_cast<uint8_t>(pad), animation, status);
                    const uint8_t engine = combat::LiveInput(static_cast<uint8_t>(pad), animation != 0, (status & 0x04) != 0);
                    Check(game == engine, "_liveInput pad " + Hex(static_cast<uint32_t>(pad)) + " status " + Hex(status) + " animation " +
                                              Hex(animation) + ": " + Hex(game) + " vs " + Hex(engine));
                }
            }
        }

        // The dispatch: the confused handler is the one of the engine's directions unconfused;
        // nothing confused while buttons are played
        std::array<uint32_t, 16> plain{};
        for (uint8_t d = 0; d < 16; ++d)
        {
            plain[d] = RunDispatch(rom, f, d, 0, 0);
        }
        int swapped = 0;
        for (int pad = 0; pad < 256; ++pad)
        {
            for (const uint8_t status : {uint8_t{0x00}, uint8_t{0x02}, uint8_t{0xFD}, uint8_t{0xFF}})
            {
                for (const uint16_t playback : {uint16_t{0}, uint16_t{0x00FE}})
                {
                    const uint32_t game = RunDispatch(rom, f, static_cast<uint8_t>(pad), status, playback);
                    const uint8_t engine = playback ? static_cast<uint8_t>(pad & 0x0F)
                                                    : combat::ConfuseDirections(static_cast<uint8_t>(pad), status, rules);
                    swapped += engine != (pad & 0x0F);
                    Check(game == plain[engine], "dispatch pad " + Hex(static_cast<uint32_t>(pad)) + " status " + Hex(status) +
                                                     " playback " + Hex(playback) + ": " + Hex(game) + " vs " + Hex(plain[engine]));
                }
            }
        }
        Check(swapped > 0, "confused directions reached");

        // GameLoop's :58: RestorePalette0's VBlank after a flash
        const int restores = CheckRestore(rom, f, rng);
        std::printf("%s: GameLoop's RestorePalette0 waited for a VBlank %d of 4096 times\n", rom_path.c_str(), restores);

        std::printf("%s: AddStatusEffect at %s (%d of %d applied), UpdatePlayerStatusEffects at %s (%d ticks + runs: transformed %d, hits %d, "
                    "deaths %d, flashes %d, worn off %d, paralysis ends %d, heals %d, capped %d; runs to a death %d, to the wear-off %d), "
                    "LoadStatusGfx at %s (%d frames), _liveInput at %s, the dispatch at %s%s\n",
                    rom_path.c_str(), Hex(f.add).c_str(), applied, adds, Hex(f.update).c_str(), cases, coverage.skipped, coverage.hit,
                    coverage.died, coverage.flash, coverage.worn, coverage.paralysis, coverage.heal, coverage.capped, runs_died, runs_worn,
                    Hex(f.gfx).c_str(), loaded, Hex(f.live).c_str(), Hex(f.table).c_str(), failures == before ? "" : " FAILED");
    }
}

int main(int argc, char** argv)
{
    int cases = 200000;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--cases" && i + 1 < argc)
        {
            cases = std::stoi(argv[++i]);
        }
        else
        {
            args.push_back(arg);
        }
    }
    if (args.empty() || args.size() % 2 != 0)
    {
        std::printf("usage: status_oracle_test [--cases N] ARCHIVE.zip ROM.bin [ARCHIVE.zip ROM.bin]...\n");
        return 2;
    }
    for (std::size_t i = 0; i < args.size(); i += 2)
    {
        try
        {
            CheckRelease(args[i], args[i + 1], cases);
        }
        catch (const std::exception& e)
        {
            current = args[i + 1];
            Check(false, e.what());
        }
    }
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
