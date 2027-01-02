// tests/combat/FaintOracle.cpp: the player's collapse and what ends it against each release's own
// code (CB4). Each ROM's LoadPlayerSpecialAnimation (code/sprites/playerspecialanim.asm:14-145),
// found by its own bytes, runs on the WaitForCondition oracle's 68000 interpreter
// (conditions/m68k/Cpu.h, through CombatOracle.h's machine), a call a frame as GameLoop's :45 makes
// it, over a RAM holding the player, the flags, the room, the EkeEke's count and Friday. What it
// calls runs too, from the same ROM: GetItemQtyAndMaxQty, CheckAndConsumeItem, Sleep and
// WaitUntilVBlank (whose wait for the VBlank interrupt is the oracle's VBlank: g_RNG stepped, the
// frame bit cleared; its UpdateFridayAnimation run on a stack of its own, what it calls outside
// Friday's code returned from at once, as tests/friday/FridayOracle.cpp runs it), SetPlayerIdlePose
// and EkeEkeHealthRecover (with GetMaxHealth and AddHealth); but RefreshCurrentHealthHUD,
// UpdateEkeEkeHUD, LoadSprites, ProcessDialogueScriptAction, FadeOutToDarkness, LoadRoom_0,
// InitRoomDisplay, PlaybackInput and FadeInFromDarkness, recorded (d0) and returned from. The
// _death branch is seen as the ROM does it: LoadPlayerSpecialAnimation's return address popped,
// carry set.
//
// The engine runs the same frames: combat::LoadPlayerSpecialAnimation (src/combat/Faint.h) on a
// CollapseRam made from the same RAM, by the rules the release's archive holds (entities/
// combat.yaml's faint and game_over, input_playback.yaml's uses.rescue_lock); at an end, what
// RoomSession runs for it: the revive's ReviveWait a VBlank at a time with friday::Step (the
// archive's entities/friday.yaml), the inventory's Consume, PlayerAnimation::SetIdlePose, the
// item use module's ekeeke_heal (items::ItemPass on a new game's GameState) and EndRevive; the
// rescue's writes from the rules. What each leaves must be the same: g_PlayerAnimation, IF_NO_ROTATE
// (and the rest of InteractFlags: IF_NO_DRAW kept but by the rescue), AC_FRAME_DIRTY, the pose
// (AnimationIndex, AnimationFrame, TileSource's flip), RF_LAYOUT_DIRTY, the facing, the cell, the
// rooms, the health, the hurt timer, the EkeEke's stored count, Friday's state, count and place after
// each VBlank, the VBlanks and g_RNG's steps, the calls and their d0, and the death.
//
// Over: every count from 0 to 255 for each facing, flag and room combination, a call each; whole
// collapses from PlayerDeath's 1 to their end for each facing, the EkeEke's count (0, never
// carried, 1, 9), the maximum health ($3FF, $A00, $A01, $13FF, $1400, $62FF, and $FFFF over $F000
// for AddHealth's carry), the stall (held, then let go), the rescue (its room with and without its
// flag), Fahl's duel; each with IF_NO_DRAW set and not, and as the dog (SpriteGraphic SpriteB_Dog, design
// Q16: the RAM it leaves the same as Nigel's but that byte). And GameOver (startup.asm), found by its
// bytes and run to DisableDisplayAndInts: its sound command and VBlanks against the engine's
// (game_over.sound; FadeToBlack's 7 steps of 2; Sleep(game_over.wait)).
//
// Usage: faint_oracle_test [--cases N] ARCHIVE.zip ROM.bin [ARCHIVE.zip ROM.bin]...
#include "CombatOracle.h"

#include "AssetSource.h"
#include "InputPlaybackRules.h"
#include "NewGame.h"
#include "Player.h"
#include "PlayerAnimation.h"
#include "combat/CombatRules.h"
#include "combat/Faint.h"
#include "friday/Friday.h"
#include "items/ItemUseRunner.h"
#include "state/GameState.h"

#include <landstalker/items/ItemUse.h>

#include <cstdio>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace
{
    namespace IU = Landstalker::ItemUse;
    using Kind = combat::CollapseOutcome::Kind;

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

    // ram.inc's equates, every release's (the ones the routine names are checked against its code)
    constexpr uint32_t ANIMATION = 0xFF1145, HURT_TIMER = 0xFF1142, FRIDAY1 = 0xFF114B, FRAMECOUNT = 0xFF114C,
                       FRIDAY2 = 0xFF114D, CURRENT_ROOM = 0xFF1204, ORIGINAL_ROOM = 0xFF1206, INVENTORY = 0xFF1040,
                       PLAYER = 0xFF5400, FRIDAY_Y = 0xFF0588, FRIDAY_X = 0xFF058E, HINT_LINE = 0xFF0FC4,
                       WINDOW_POS = 0xFF0FD4;
    constexpr uint16_t HINT_LIT = 0x8AB8, WINDOW_CLOSED = 0x9203;
    // The sprite struct's fields (entity.inc)
    constexpr uint32_t P_X = 0x00, P_Y = 0x01, ROTATION = 0x04, TILE_SOURCE = 0x06, ANIM_CTRL = 0x0A, GRAPHIC = 0x0B,
                       INTERACT = 0x0C, ANIM_INDEX = 0x24, ANIM_FRAME = 0x26, HEALTH = 0x3E, RENDER = 0x48,
                       MAX_HEALTH = 0x7E;
    constexpr uint8_t IF_NO_ROTATE = 0x01, IF_NO_DRAW = 0x40, AC_FRAME_DIRTY = 0x80, RF_LAYOUT_DIRTY = 0x80,
                      TS_HFLIP = 0x08, SPR_NIGEL = 0x00, SPRITE_B_DOG = 0x4D;
    // Where the nested UpdateFridayAnimation's stack is (the main run's is below $FFFE00)
    constexpr uint32_t FRIDAY_STACK = 0xFFF000;

    // A jump table's entry (jmp x(pc) or jmp (x).l) followed to the routine
    uint32_t Follow(const std::vector<uint8_t>& rom, uint32_t at)
    {
        for (int n = 0; n < 4; ++n)
        {
            if (Word(rom, at) == 0x4EFA)
            {
                at = static_cast<uint32_t>(at + 2 + static_cast<int16_t>(Word(rom, at + 2)));
            }
            else if (Word(rom, at) == 0x4EF9)
            {
                at = CombatOracle::Long(rom, at + 2) & 0xFFFFFF;
            }
            else
            {
                break;
            }
        }
        return at;
    }

    // The routines, by what LoadPlayerSpecialAnimation calls, in its order
    struct Found
    {
        uint32_t entry = 0;
        uint32_t dialogue = 0;   // ProcessDialogueScriptAction (bsr.w, then bra.w)
        uint32_t get_qty = 0;    // j_GetItemQtyAndMaxQty
        uint32_t consume = 0;    // j_CheckAndConsumeItem
        uint32_t sleep = 0;      // j_Sleep
        uint32_t wait = 0;       // j_WaitUntilVBlank
        uint32_t idle_pose = 0;  // j_SetPlayerIdlePose
        uint32_t load_sprites = 0;
        uint32_t ekeeke_hud = 0; // UpdateEkeEkeHUD (bsr.w)
        uint32_t heal = 0;       // j_EkeEkeHealthRecover
        uint32_t fade_out = 0, load_room = 0, init_display = 0;
        uint32_t playback = 0;   // PlaybackInput (bsr.w)
        uint32_t fade_in = 0;    // jmp
        // Resolved
        uint32_t wait_routine = 0, vblank_loop = 0, interrupt_flags = 0;
        uint8_t interrupt_bit = 0;
        uint32_t friday_update = 0, friday_end = 0;
        uint32_t health_hud = 0; // RefreshCurrentHealthHUD (AddHealth's bsr.w)
    };

    std::optional<uint32_t> FindFrom(const std::vector<uint8_t>& rom, const std::vector<int>& pattern, std::size_t from)
    {
        for (std::size_t at = from; at + pattern.size() <= rom.size(); ++at)
        {
            std::size_t k = 0;
            while (k < pattern.size() && (pattern[k] < 0 || rom[at + k] == pattern[k]))
            {
                ++k;
            }
            if (k == pattern.size())
            {
                return static_cast<uint32_t>(at);
            }
        }
        return std::nullopt;
    }

    Found Find(const std::vector<uint8_t>& rom, m68k::Program& program)
    {
        // Its start (playerspecialanim.asm:15-25): tst.b (g_PlayerAnimation).l; beq.w _done; bset
        // #IF_NO_ROTATE,(Player_InteractFlags).l; andi.b #$7F,(Player_AnimCtrl).l; move.b
        // (Player_RotationAndSize).l,d0; addi.b #$40,d0; andi.b #$80,d0; lsr.b #5,d0; ext.w d0;
        // addi.w #animation,d0; addq.b #1,(g_PlayerAnimation).l
        const std::vector<int> start = {0x4A, 0x39, 0x00, 0xFF, 0x11, 0x45, 0x67, 0x00, -1,   -1,   0x08, 0xF9, 0x00, 0x00,
                                        0x00, 0xFF, 0x54, 0x0C, 0x02, 0x39, 0x00, 0x7F, 0x00, 0xFF, 0x54, 0x0A, 0x10, 0x39,
                                        0x00, 0xFF, 0x54, 0x04, 0x06, 0x00, 0x00, 0x40, 0x02, 0x00, 0x00, 0x80, 0xEA, 0x08,
                                        0x48, 0x80, 0x06, 0x40, -1,   -1,   0x52, 0x39, 0x00, 0xFF, 0x11, 0x45};
        const auto at = CombatOracle::FindAll(rom, start);
        if (at.size() != 1)
        {
            throw std::runtime_error("LoadPlayerSpecialAnimation found " + std::to_string(at.size()) + " times");
        }
        Found f;
        f.entry = static_cast<uint32_t>(at[0]);
        // Its calls in order, decoded from the entry to its last instruction (the jmp to
        // FadeInFromDarkness); a bra.w out of it is the duel's tail call
        std::vector<std::pair<m68k::Op, uint32_t>> calls;
        uint32_t pc = f.entry;
        for (int n = 0; n < 400; ++n)
        {
            const m68k::Instr& in = program.At(pc);
            uint32_t target = 0;
            if ((in.op == m68k::Op::BSR || in.op == m68k::Op::JSR || in.op == m68k::Op::JMP || in.op == m68k::Op::BRA) &&
                in.StaticTarget(target) && (in.op != m68k::Op::BRA || target < f.entry || target > f.entry + 0x400))
            {
                calls.emplace_back(in.op, target);
            }
            if (in.op == m68k::Op::JMP)
            {
                break;
            }
            pc += in.length;
        }
        using m68k::Op;
        const std::vector<Op> order = {Op::BSR, Op::BRA, Op::JSR, Op::JSR, Op::JSR, Op::JSR, Op::JSR, Op::JSR,
                                       Op::BSR, Op::JSR, Op::JSR, Op::JSR, Op::JSR, Op::BSR, Op::JMP};
        bool same = calls.size() == order.size();
        for (std::size_t k = 0; same && k < order.size(); ++k)
        {
            same = calls[k].first == order[k];
        }
        if (!same || calls[0].second != calls[1].second)
        {
            throw std::runtime_error("LoadPlayerSpecialAnimation's calls aren't the ones every release makes (" +
                                     std::to_string(calls.size()) + ")");
        }
        f.dialogue = calls[0].second;
        f.get_qty = calls[2].second;
        f.consume = calls[3].second;
        f.sleep = calls[4].second;
        f.wait = calls[5].second;
        f.idle_pose = calls[6].second;
        f.load_sprites = calls[7].second;
        f.ekeeke_hud = calls[8].second;
        f.heal = calls[9].second;
        f.fade_out = calls[10].second;
        f.load_room = calls[11].second;
        f.init_display = calls[12].second;
        f.playback = calls[13].second;
        f.fade_in = calls[14].second;
        // WaitUntilVBlank (vdpcopy.asm:56-66): bsr.w Return; bsr.w UpdateFridayAnimation; bset
        // #INTF_FRAME,(g_InterruptFlags).l; _vblankWait: btst the same; bne.s _vblankWait; rts.
        // Sleep's bsr.s reaches it.
        const uint32_t w = Follow(rom, f.wait);
        const uint32_t s = Follow(rom, f.sleep);
        if (Word(rom, w) != 0x6100 || Word(rom, w + 4) != 0x6100 || Word(rom, w + 8) != 0x08F9 || Word(rom, w + 16) != 0x0839 ||
            Word(rom, w + 24) != 0x66F6 || CombatOracle::Long(rom, w + 12) != CombatOracle::Long(rom, w + 20) ||
            rom[s + 4] != 0x61 || s + 6 + static_cast<int8_t>(rom[s + 5]) != w)
        {
            throw std::runtime_error("WaitUntilVBlank and Sleep aren't what every release has");
        }
        f.wait_routine = w;
        f.vblank_loop = w + 16;
        f.interrupt_bit = static_cast<uint8_t>(Word(rom, w + 10) & 7);
        f.interrupt_flags = CombatOracle::Long(rom, w + 12) & 0xFFFFFF;
        f.friday_update = static_cast<uint32_t>(w + 6 + static_cast<int16_t>(Word(rom, w + 6)));
        // UpdateFridayAnimation as FridayOracle.cpp finds it: movem.l d0-a6,-(sp); move.b
        // (g_FridayAnimation1).l,d0; beq.w _done; cmpi.w #$8A18,(g_VDPReg10_HIntLine).l; its code
        // ends after _pathEnd's bra.w (after CalcFridayPathDeltas' last move and rts)
        const auto update = FindFrom(rom, {0x48, 0xE7, 0xFF, 0xFE, 0x10, 0x39, 0x00, 0xFF, 0x11, 0x4B, 0x67, 0x00, -1, -1, 0x0C, 0x79, 0x8A, 0x18}, 0);
        if (!update || *update != f.friday_update)
        {
            throw std::runtime_error("WaitUntilVBlank's second call isn't UpdateFridayAnimation");
        }
        const auto deltas_end = FindFrom(rom, {0x33, 0xC1, 0x00, 0xFF, 0x12, 0xEA, 0x4E, 0x75, 0x13, 0xF9, 0x00, 0xFF, 0x11, 0x4D, 0x00,
                                               0xFF, 0x11, 0x4B, 0x60, 0x00},
                                         *update);
        if (!deltas_end)
        {
            throw std::runtime_error("no CalcFridayPathDeltas");
        }
        f.friday_end = *deltas_end + 22;
        // EkeEkeHealthRecover (itemuse1.asm:20-28): ... jmp (j_AddHealth).l; AddHealth
        // (playerstats.asm:86-99): add.w CurrentHealth(a5),d0 ... cmpa.l #Player_X,a5; bne.s; bsr.w
        // RefreshCurrentHealthHUD
        const uint32_t heal = Follow(rom, f.heal);
        const auto jmp_add = FindFrom(rom, {0x4E, 0xF9}, heal);
        if (!jmp_add || *jmp_add > heal + 0x20)
        {
            throw std::runtime_error("EkeEkeHealthRecover's jmp to AddHealth isn't there");
        }
        const uint32_t add = Follow(rom, CombatOracle::Long(rom, *jmp_add + 2) & 0xFFFFFF);
        if (Word(rom, add) != 0xD06D || Word(rom, add + 0x14) != 0xBBFC || Word(rom, add + 0x1C) != 0x6100)
        {
            throw std::runtime_error("AddHealth isn't what EkeEkeHealthRecover jumps to");
        }
        f.health_hud = static_cast<uint32_t>(add + 0x1E + static_cast<int16_t>(Word(rom, add + 0x1E)));
        return f;
    }

    // The start's case
    struct Case
    {
        uint8_t animation = 1;
        uint8_t interact = 0;
        uint8_t anim_ctrl = 0;
        uint8_t rotation = 0;     // the facing in its top 2 bits
        uint8_t tile_source = 0;
        uint8_t render = 0;
        uint8_t graphic = SPR_NIGEL;
        uint8_t x = 0x21, y = 0x22;
        uint16_t index = 0, frame = 0;
        uint16_t health = 0, max_health = 0x3FF;
        uint16_t room = 1, original_room = 1;
        bool duel = false, rescue_done = false, stall = false;
        uint8_t stored = 0;       // the EkeEke's nibble: count + 1, 0 never carried
        uint8_t hurt_timer = 0;
        uint16_t seed = 0;
    };

    std::string Describe(const Case& c)
    {
        char text[240];
        std::snprintf(text, sizeof text,
                      "count %02X interact %02X ctrl %02X rotation %02X graphic %02X health %04X/%04X room %X duel %d rescue_done %d "
                      "stall %d stored %d",
                      c.animation, c.interact, c.anim_ctrl, c.rotation, c.graphic, c.health, c.max_health, c.room, c.duel,
                      c.rescue_done, c.stall, c.stored);
        return text;
    }

    struct Vblank
    {
        uint8_t current = 0, next = 0, framecount = 0;
        uint16_t x = 0, y = 0;
        bool operator==(const Vblank&) const = default;
    };

    // What a call left
    struct Left
    {
        uint8_t animation = 0, interact = 0, anim_ctrl = 0, rotation = 0, tile_source = 0, render = 0, x = 0, y = 0;
        uint16_t index = 0, frame = 0, health = 0, room = 0, original_room = 0, seed = 0;
        uint8_t friday1 = 0, friday2 = 0, stored = 0, hurt_timer = 0;
        bool death = false;
        std::vector<std::pair<std::string, int>> calls; // what was returned from, and its d0's byte
        std::vector<Vblank> vblanks;
    };

    class Rom
    {
    public:
        Rom(const std::vector<uint8_t>& rom, const Found& found, const combat::FaintRules& rules)
            : bytes(rom), f(found), rules(rules), friday_program(rom)
        {
        }

        void Set(CombatOracle::Machine& m, const Case& c) const
        {
            const auto flag = [&](uint16_t id, bool set)
            {
                const uint32_t at = CombatOracle::FLAGS + (id >> 3);
                const uint8_t bit = static_cast<uint8_t>(1u << (id & 7));
                m.SetByte(at, static_cast<uint8_t>(set ? (m.Byte(at) | bit) : (m.Byte(at) & ~bit)));
            };
            m.SetByte(ANIMATION, c.animation);
            m.SetByte(HURT_TIMER, c.hurt_timer);
            m.SetByte(PLAYER + P_X, c.x);
            m.SetByte(PLAYER + P_Y, c.y);
            m.SetByte(PLAYER + ROTATION, c.rotation);
            m.SetByte(PLAYER + TILE_SOURCE, c.tile_source);
            m.SetByte(PLAYER + ANIM_CTRL, c.anim_ctrl);
            m.SetByte(PLAYER + GRAPHIC, c.graphic);
            m.SetByte(PLAYER + INTERACT, c.interact);
            m.SetWord(PLAYER + ANIM_INDEX, c.index);
            m.SetWord(PLAYER + ANIM_FRAME, c.frame);
            m.SetWord(PLAYER + HEALTH, c.health);
            m.SetByte(PLAYER + RENDER, c.render);
            m.SetWord(PLAYER + MAX_HEALTH, c.max_health);
            m.SetWord(CURRENT_ROOM, c.room);
            m.SetWord(ORIGINAL_ROOM, c.original_room);
            flag(rules.duel_flag, c.duel);
            flag(rules.rescue_done_flag, c.rescue_done);
            flag(rules.stall_flag, c.stall);
            m.SetByte(INVENTORY, static_cast<uint8_t>((m.Byte(INVENTORY) & 0xF0) | c.stored)); // item 0's nibble
            m.SetWord(CombatOracle::RNG, c.seed);
            m.SetWord(HINT_LINE, HINT_LIT);
            m.SetWord(WINDOW_POS, WINDOW_CLOSED);
        }

        // One call, as GameLoop's jsr at :45 makes it
        Left Call(CombatOracle::Machine& m)
        {
            Left out;
            m.intercept = [&](m68k::Cpu& cpu)
            {
                const auto stub = [&](const char* name)
                {
                    out.calls.emplace_back(name, static_cast<int>(cpu.d[0] & 0xFF));
                    m.Rts(cpu);
                    return true;
                };
                const uint32_t pc = cpu.pc;
                if (pc == f.dialogue) return stub("dialogue");
                if (pc == f.load_sprites) return stub("LoadSprites");
                if (pc == f.ekeeke_hud) return stub("UpdateEkeEkeHUD");
                if (pc == f.fade_out) return stub("FadeOutToDarkness");
                if (pc == f.load_room) return stub("LoadRoom_0");
                if (pc == f.init_display) return stub("InitRoomDisplay");
                if (pc == f.playback) return stub("PlaybackInput");
                if (pc == f.fade_in) return stub("FadeInFromDarkness");
                if (pc == f.health_hud)
                {
                    m.Rts(cpu);
                    return true;
                }
                if (pc == f.friday_update)
                {
                    StepFriday(m);
                    m.Rts(cpu);
                    return true;
                }
                if (pc == f.vblank_loop)
                {
                    // The VBlank interrupt: g_RNG stepped (interrupts.asm:56), the frame's bit cleared
                    m.SetWord(CombatOracle::RNG, static_cast<uint16_t>(m.Word(CombatOracle::RNG) + 1));
                    m.SetByte(f.interrupt_flags, static_cast<uint8_t>(m.Byte(f.interrupt_flags) & ~(1u << f.interrupt_bit)));
                    out.vblanks.push_back({m.Byte(FRIDAY1), m.Byte(FRIDAY2), m.Byte(FRAMECOUNT), m.Word(FRIDAY_X), m.Word(FRIDAY_Y)});
                    return false;
                }
                return false;
            };
            // The return address, and GameLoop's above it: _death pops the first and returns to the
            // second, carry set
            m.Write(0xFFFE00, 4, CombatOracle::RETURN_SENTINEL);
            const m68k::Cpu cpu = m.Run(f.entry);
            out.death = cpu.a[7] == 0xFFFE04;
            Check(!out.death || (cpu.sr & m68k::CCR_C) != 0, "_death returns carry set");
            Check(out.death || cpu.a[7] == 0xFFFE00, "an ordinary return");
            out.animation = m.Byte(ANIMATION);
            out.interact = m.Byte(PLAYER + INTERACT);
            out.anim_ctrl = m.Byte(PLAYER + ANIM_CTRL);
            out.rotation = m.Byte(PLAYER + ROTATION);
            out.tile_source = m.Byte(PLAYER + TILE_SOURCE);
            out.render = m.Byte(PLAYER + RENDER);
            out.x = m.Byte(PLAYER + P_X);
            out.y = m.Byte(PLAYER + P_Y);
            out.index = m.Word(PLAYER + ANIM_INDEX);
            out.frame = m.Word(PLAYER + ANIM_FRAME);
            out.health = m.Word(PLAYER + HEALTH);
            out.room = m.Word(CURRENT_ROOM);
            out.original_room = m.Word(ORIGINAL_ROOM);
            out.seed = m.Word(CombatOracle::RNG);
            out.friday1 = m.Byte(FRIDAY1);
            out.friday2 = m.Byte(FRIDAY2);
            out.stored = m.Byte(INVENTORY) & 0x0F;
            out.hurt_timer = m.Byte(HURT_TIMER);
            return out;
        }

    private:
        // UpdateFridayAnimation, run to its rts on a stack of its own; what it calls outside
        // Friday's code (LoadSpriteTilesQueued, EnableDMAQueueProcessing) returned from at once
        void StepFriday(CombatOracle::Machine& m)
        {
            m68k::Cpu cpu(friday_program, m);
            cpu.a[7] = FRIDAY_STACK - 4;
            m.Write(cpu.a[7], 4, CombatOracle::RETURN_SENTINEL);
            cpu.pc = f.friday_update;
            for (long n = 0; cpu.pc != CombatOracle::RETURN_SENTINEL; ++n)
            {
                if (n == CombatOracle::MAX_STEPS)
                {
                    throw m68k::Error(cpu.pc, "UpdateFridayAnimation runs on without returning");
                }
                if (cpu.pc < f.friday_update || cpu.pc >= f.friday_end)
                {
                    cpu.pc = cpu.Pop(4);
                    continue;
                }
                if (m.Word(cpu.pc) == 0x4E40)
                {
                    cpu.pc += 4;
                    continue;
                }
                cpu.Step();
            }
        }

        const std::vector<uint8_t>& bytes;
        const Found& f;
        const combat::FaintRules& rules;
        m68k::Program friday_program;
    };

    // The engine's world for the heal (ekeeke_heal reads only the state)
    class NoWorld : public items::ItemWorld
    {
    public:
        uint16_t GetRoom() const override { return 0; }
        int64_t GetPlayer(IU::PlayerField) const override { return 0; }
        bool LifeStockNearby(uint8_t, int) const override { return false; }
        std::optional<uint16_t> LanternFlag() const override { return std::nullopt; }
        void PlaySound(uint8_t) override {}
        bool TileSwap(uint8_t) override { return false; }
        bool LockedDoorUnlockable() const override { return false; }
        void UnlockDoorSprite() override {}
        void UnlockDoorTileSwap(uint8_t) override {}
        void RefreshPlayerGround() override {}
        cutscene::CutsceneDialogue* CutsceneDialogue() override { return nullptr; }
        items::ItemRoomLoads* RoomLoads() override { return nullptr; }
    };

    struct Engine
    {
        const AssetSource& assets;
        const combat::FaintRules& rules;
        const FridayRules& friday_rules;
        const IU::ItemUseData& item_use;
    };

    // The engine's call on the same case: what it leaves, as the ROM's Left
    Left RunEngine(const Engine& e, const Case& c, Left before, Kind& kind)
    {
        const combat::FaintRules& rules = e.rules;
        auto state = MakeNewGame(e.assets);
        state->inventory.SetQuantity(rules.revive_item, static_cast<int>(c.stored) - 1);
        state->health = c.health;
        state->max_health = c.max_health;
        combat::CollapseRam ram;
        ram.special_animation = c.animation;
        ram.no_rotate = (c.interact & IF_NO_ROTATE) != 0;
        ram.facing = static_cast<uint8_t>(c.rotation >> 6);
        ram.room = c.room;
        ram.duel = c.duel;
        ram.rescue_done = c.rescue_done;
        ram.stall = c.stall;
        ram.revive_count = state->inventory.Quantity(rules.revive_item);
        const combat::CollapseOutcome out = combat::LoadPlayerSpecialAnimation(ram, rules);
        kind = out.kind;
        Left left = before;
        left.animation = ram.special_animation;
        left.interact = static_cast<uint8_t>((c.interact & ~IF_NO_ROTATE) | (ram.no_rotate ? IF_NO_ROTATE : 0));
        if (out.kind != Kind::NONE)
        {
            left.anim_ctrl = static_cast<uint8_t>(c.anim_ctrl & ~AC_FRAME_DIRTY);
        }
        if (out.kind == Kind::POSE || out.kind == Kind::DUEL_COLLAPSE)
        {
            left.index = static_cast<uint16_t>(out.animation * 4);
            left.frame = static_cast<uint16_t>(out.frame * 4);
            left.anim_ctrl |= AC_FRAME_DIRTY;
        }
        if (out.kind == Kind::DUEL_COLLAPSE || out.kind == Kind::DUEL_END)
        {
            left.calls.emplace_back("dialogue", out.action);
        }
        if (out.kind == Kind::GAME_OVER)
        {
            left.death = true;
        }
        if (out.kind == Kind::RESCUE)
        {
            // _massanRescue: FadeOutToDarkness; the count cleared; the rooms; the cell; hidden; the
            // facing; LoadRoom_0(0); InitRoomDisplay; Friday; PlaybackInput(rescue_lock);
            // FadeInFromDarkness
            left.calls.emplace_back("FadeOutToDarkness", -1);
            left.animation = 0;
            left.room = left.original_room = rules.rescue_room;
            left.x = rules.rescue_x;
            left.y = rules.rescue_y;
            left.interact |= IF_NO_DRAW;
            left.rotation = static_cast<uint8_t>((c.rotation & 0x3F) | (rules.rescue_facing << 6));
            left.calls.emplace_back("LoadRoom_0", 0);
            left.calls.emplace_back("InitRoomDisplay", -1);
            left.friday1 = rules.rescue_friday_current;
            left.friday2 = rules.rescue_friday_next;
            left.calls.emplace_back("PlaybackInput", static_cast<int>(rules.rescue_lock));
            left.calls.emplace_back("FadeInFromDarkness", -1);
        }
        if (out.kind == Kind::REVIVE)
        {
            // RoomSession::StartRevive / RunStep / FinishRevive
            state->inventory.Consume(rules.revive_item);
            left.stored = state->inventory.Stored(rules.revive_item);
            friday::State fri;
            fri.current = before.friday1;
            fri.next = before.friday2;
            combat::ReviveWait wait(rules);
            while (wait.Run(fri, true))
            {
                friday::Step(fri, e.friday_rules, {});
                left.vblanks.push_back({fri.current, fri.next, fri.framecount, fri.x, fri.y});
            }
            left.seed = static_cast<uint16_t>(before.seed + wait.VBlanks());
            left.friday1 = fri.current;
            left.friday2 = fri.next;
            left.anim_ctrl |= AC_FRAME_DIRTY;
            left.render |= RF_LAYOUT_DIRTY;
            PlayerAnimation pose;
            pose.SetIdlePose(static_cast<Facing>(c.rotation >> 6));
            left.index = static_cast<uint16_t>(pose.GetPose().animation * 4);
            left.frame = static_cast<uint16_t>(pose.GetPose().frame * 4);
            left.tile_source = static_cast<uint8_t>((c.tile_source & ~TS_HFLIP) | (pose.GetPose().hflip ? TS_HFLIP : 0));
            left.calls.emplace_back("LoadSprites", -1);
            left.calls.emplace_back("UpdateEkeEkeHUD", -1);
            IU::Pass pass;
            pass.steps.resize(1);
            pass.steps[0].kind = IU::Step::Kind::CALL;
            pass.steps[0].name = "ekeeke_heal";
            items::ItemPass heal(pass, IU::Context::POST, e.item_use.module, rules.revive_item);
            NoWorld world;
            GameRandom random;
            for (int guard = 0; heal.Run(*state, world, random, Joypad{}) != items::ItemPass::Status::DONE && guard < 0x10000; ++guard)
            {
            }
            left.health = state->health;
            const combat::ReviveEnd end = combat::EndRevive(rules);
            left.animation = end.special_animation;
            left.hurt_timer = end.hurt_timer;
        }
        return left;
    }

    // The ROM's Left with what the engine doesn't keep left out of the calls' d0 (those that pass
    // none)
    void Normalise(Left& rom)
    {
        for (auto& [name, d0] : rom.calls)
        {
            if (name != "dialogue" && name != "LoadRoom_0" && name != "PlaybackInput")
            {
                d0 = -1;
            }
        }
    }

    struct Coverage
    {
        int kinds[9] = {};
        int vblanks = 0;
        int dog = 0;
        int hidden = 0;
    };

    std::string Kinds(const Coverage& c)
    {
        const char* names[] = {"none", "count", "pose", "duel collapse", "duel end", "rescue", "stall", "revive", "game over"};
        std::string text;
        for (int k = 0; k < 9; ++k)
        {
            text += (k ? ", " : "") + std::to_string(c.kinds[k]) + " " + names[k];
        }
        return text;
    }

    // One call on the ROM and the engine from the same case; the ROM's RAM after it, and the case
    // it leaves (for a whole collapse's next frame)
    Case CompareCall(const std::vector<uint8_t>& rom, const Found& f, const Engine& e, const Case& c, Coverage& coverage,
                     const std::string& what, Kind* kind_out = nullptr)
    {
        CombatOracle::Machine m(rom);
        Rom run(rom, f, e.rules);
        run.Set(m, c);
        Left before;
        before.animation = c.animation;
        before.interact = c.interact;
        before.anim_ctrl = c.anim_ctrl;
        before.rotation = c.rotation;
        before.tile_source = c.tile_source;
        before.render = c.render;
        before.x = c.x;
        before.y = c.y;
        before.index = c.index;
        before.frame = c.frame;
        before.health = c.health;
        before.room = c.room;
        before.original_room = c.original_room;
        before.seed = c.seed;
        before.friday1 = m.Byte(FRIDAY1);
        before.friday2 = m.Byte(FRIDAY2);
        before.stored = c.stored;
        before.hurt_timer = c.hurt_timer;
        Left game;
        try
        {
            game = run.Call(m);
        }
        catch (const std::exception& ex)
        {
            Check(false, what + ": the ROM's code from " + Describe(c) + ": " + ex.what());
            return c;
        }
        Normalise(game);
        Kind kind = Kind::NONE;
        const Left engine = RunEngine(e, c, before, kind);
        if (kind_out)
        {
            *kind_out = kind;
        }
        ++coverage.kinds[static_cast<int>(kind)];
        coverage.vblanks += static_cast<int>(game.vblanks.size());
        coverage.dog += c.graphic == SPRITE_B_DOG && kind == Kind::REVIVE;
        coverage.hidden += (c.interact & IF_NO_DRAW) && (kind == Kind::REVIVE || kind == Kind::GAME_OVER);
        const std::string at = what + " (" + Describe(c) + ")";
        const auto field = [&](const char* name, int g, int en)
        { Check(g == en, at + ": " + name + " game " + Hex(static_cast<uint32_t>(g)) + ", engine " + Hex(static_cast<uint32_t>(en))); };
        field("g_PlayerAnimation", game.animation, engine.animation);
        field("InteractFlags", game.interact, engine.interact);
        field("AnimCtrl", game.anim_ctrl, engine.anim_ctrl);
        field("RotationAndSize", game.rotation, engine.rotation);
        field("TileSource", game.tile_source, engine.tile_source);
        field("RenderFlags", game.render, engine.render);
        field("Player_X", game.x, engine.x);
        field("Player_Y", game.y, engine.y);
        field("AnimationIndex", game.index, engine.index);
        field("AnimationFrame", game.frame, engine.frame);
        field("CurrentHealth", game.health, engine.health);
        field("g_CurrentRoom", game.room, engine.room);
        field("g_OriginalRoom", game.original_room, engine.original_room);
        field("g_RNG", game.seed, engine.seed);
        field("g_FridayAnimation1", game.friday1, engine.friday1);
        field("g_FridayAnimation2", game.friday2, engine.friday2);
        field("the EkeEke's nibble", game.stored, engine.stored);
        field("g_PlayerHurtTimer", game.hurt_timer, engine.hurt_timer);
        field("the death", game.death, engine.death);
        // The calls: the ROM's in its order, the engine's as RoomSession makes them
        const std::vector<std::pair<std::string, int>>& engine_calls = engine.calls;
        std::string game_list, engine_list;
        for (const auto& [name, d0] : game.calls)
        {
            game_list += " " + name + (d0 >= 0 ? "(" + Hex(static_cast<uint32_t>(d0)) + ")" : "");
        }
        for (const auto& [name, d0] : engine_calls)
        {
            engine_list += " " + name + (d0 >= 0 ? "(" + Hex(static_cast<uint32_t>(d0)) + ")" : "");
        }
        Check(game_list == engine_list, at + ": calls game" + game_list + ", engine" + engine_list);
        Check(game.vblanks.size() == engine.vblanks.size(),
              at + ": VBlanks game " + std::to_string(game.vblanks.size()) + ", engine " + std::to_string(engine.vblanks.size()));
        for (std::size_t k = 0; k < game.vblanks.size() && k < engine.vblanks.size(); ++k)
        {
            if (!(game.vblanks[k] == engine.vblanks[k]))
            {
                const Vblank& g = game.vblanks[k];
                const Vblank& en = engine.vblanks[k];
                char text[200];
                std::snprintf(text, sizeof text, ": VBlank %zu Friday game %02X/%02X fc %02X (%X,%X), engine %02X/%02X fc %02X (%X,%X)", k + 1,
                              g.current, g.next, g.framecount, g.x, g.y, en.current, en.next, en.framecount, en.x, en.y);
                Check(false, at + text);
                break;
            }
        }
        // Q16: the same as the dog, the RAM it leaves the same but SpriteGraphic
        if (c.graphic == SPR_NIGEL && (kind == Kind::REVIVE || kind == Kind::RESCUE || kind == Kind::GAME_OVER || c.animation == 1))
        {
            CombatOracle::Machine dog(rom);
            Case d = c;
            d.graphic = SPRITE_B_DOG;
            Rom dog_run(rom, f, e.rules);
            dog_run.Set(dog, d);
            dog_run.Call(dog);
            int differ = 0;
            for (uint32_t a = 0xFF0000; a < 0xFFF000; ++a)
            {
                differ += a != PLAYER + GRAPHIC && dog.Byte(a) != m.Byte(a);
            }
            Check(differ == 0 && dog.Byte(PLAYER + GRAPHIC) == SPRITE_B_DOG, at + ": as the dog, " + std::to_string(differ) + " bytes differ");
            ++coverage.dog;
        }
        Case next = c;
        next.animation = game.animation;
        next.interact = game.interact;
        next.anim_ctrl = game.anim_ctrl;
        next.rotation = game.rotation;
        next.tile_source = game.tile_source;
        next.render = game.render;
        next.x = game.x;
        next.y = game.y;
        next.index = game.index;
        next.frame = game.frame;
        next.health = game.health;
        next.room = game.room;
        next.original_room = game.original_room;
        next.stored = game.stored;
        next.hurt_timer = game.hurt_timer;
        next.seed = game.seed;
        return next;
    }

    // A whole collapse from PlayerDeath's 1: a call a frame to the end (and stall frames after it)
    void Collapse(const std::vector<uint8_t>& rom, const Found& f, const Engine& e, Case c, Coverage& coverage, const std::string& what,
                  int extra = 0)
    {
        c.animation = 1;
        for (int frame = 0; frame < 0x200; ++frame)
        {
            Kind kind = Kind::NONE;
            c = CompareCall(rom, f, e, c, coverage, what + " frame " + std::to_string(frame), &kind);
            if (kind == Kind::STALL && extra-- > 0)
            {
                continue;
            }
            if (kind == Kind::STALL)
            {
                // Let go: the flag cleared, the next call goes on to the EkeEke
                c.stall = false;
                continue;
            }
            if (kind != Kind::COUNT && kind != Kind::POSE && kind != Kind::DUEL_COLLAPSE)
            {
                return;
            }
        }
        Check(false, what + ": no end");
    }

    // GameOver (startup.asm:22-32): lea (ResetSP).w,sp; trap #0, its sound; bsr.w FadeToBlack;
    // move.w #wait,d0; bsr.w Sleep; bsr.w DisableDisplayAndInts; bsr.s; bsr.s; jmp (RestartFromSave).l
    int CheckGameOver(const std::vector<uint8_t>& rom, const Found& f, const combat::FaintRules& rules)
    {
        const std::vector<int> pattern = {0x4F, 0xF8, -1, -1, 0x4E, 0x40, -1, -1, 0x61, 0x00, -1, -1, 0x30, 0x3C, -1, -1,
                                          0x61, 0x00, -1, -1, 0x61, 0x00, -1,   -1, 0x61, -1,   0x61, -1, 0x4E, 0xF9};
        const auto at = CombatOracle::FindAll(rom, pattern);
        if (at.size() != 1)
        {
            Check(false, "GameOver found " + std::to_string(at.size()) + " times");
            return -1;
        }
        const uint32_t start = static_cast<uint32_t>(at[0]);
        const uint32_t sleep = static_cast<uint32_t>(start + 0x12 + static_cast<int16_t>(Word(rom, start + 0x12)));
        const uint32_t disable = static_cast<uint32_t>(start + 0x16 + static_cast<int16_t>(Word(rom, start + 0x16)));
        Check(sleep == Follow(rom, f.sleep), "GameOver's Sleep is LoadPlayerSpecialAnimation's");
        CombatOracle::Machine m(rom);
        int vblanks = 0;
        m.intercept = [&](m68k::Cpu& cpu)
        {
            if (cpu.pc == f.vblank_loop)
            {
                ++vblanks;
                m.SetByte(f.interrupt_flags, static_cast<uint8_t>(m.Byte(f.interrupt_flags) & ~(1u << f.interrupt_bit)));
                return false;
            }
            if (cpu.pc == f.friday_update)
            {
                m.Rts(cpu);
                return true;
            }
            if (cpu.pc == disable)
            {
                cpu.pc = CombatOracle::RETURN_SENTINEL;
                return true;
            }
            return false;
        };
        try
        {
            m.Run(start + 4);
        }
        catch (const std::exception& ex)
        {
            Check(false, std::string("GameOver: ") + ex.what());
            return -1;
        }
        const int engine = combat::FADE_TO_BLACK_STEPS * combat::FADE_TO_BLACK_STEP_FRAMES + rules.game_over_wait + 1;
        Check(vblanks == engine, "GameOver's VBlanks: game " + std::to_string(vblanks) + ", engine " + std::to_string(engine));
        Check(m.sounds.size() == 1 && (m.sounds[0] & 0xFF) == rules.game_over_sound,
              "GameOver's sound: game " + (m.sounds.empty() ? std::string("none") : Hex(m.sounds[0])) + ", engine " +
                  Hex(rules.game_over_sound));
        return vblanks;
    }

    void CheckRelease(const std::string& archive, const std::string& rom_path, int cases)
    {
        current = rom_path;
        const std::vector<uint8_t> rom = CombatOracle::LoadRom(rom_path);
        m68k::Program program(rom);
        const Found f = Find(rom, program);
        const auto assets = OpenAssetSource(archive);
        const combat::FaintRules rules = combat::MakeFaintRules(assets->GetCombatRules(), assets->GetInputPlaybackRules());
        const Engine e{*assets, rules, assets->GetFridayRules(), assets->GetItemUse()};
        Check(e.item_use.module.helpers.count("ekeeke_heal") == 1, "the archive's ekeeke_heal helper");
        Coverage coverage;
        const int before = failures;
        const uint8_t facings[] = {0x00, 0x40, 0x80, 0xC0};
        // Every count, a call each: each facing (with size bits), the flags and the room
        for (int count = 0; count < 256; ++count)
        {
            for (int k = 0; k < 4; ++k)
            {
                for (int bits = 0; bits < 16; ++bits)
                {
                    Case c;
                    c.animation = static_cast<uint8_t>(count);
                    c.rotation = static_cast<uint8_t>(facings[k] | (count & 0x3F));
                    c.interact = static_cast<uint8_t>(count * 37);
                    c.anim_ctrl = static_cast<uint8_t>(count * 91);
                    c.tile_source = static_cast<uint8_t>(count * 13);
                    c.index = static_cast<uint16_t>(count * 0x101);
                    c.frame = static_cast<uint16_t>(count * 3);
                    c.duel = bits & 1;
                    c.stall = bits & 2;
                    c.rescue_done = bits & 4;
                    c.room = (bits & 8) ? rules.rescue_test_room : static_cast<uint16_t>(count + 2);
                    c.stored = static_cast<uint8_t>(count % 3); // never carried, 0, 1
                    c.health = static_cast<uint16_t>(count * 0x40);
                    c.max_health = 0x1400;
                    c.seed = static_cast<uint16_t>(count * 0x111 + bits);
                    CompareCall(rom, f, e, c, coverage, "count " + Hex(static_cast<uint32_t>(count)));
                }
            }
        }
        // Whole collapses: each facing; the EkeEke's count; the maximum; hidden or not
        const std::pair<uint8_t, const char*> counts[] = {{1, "0"}, {0, "never carried"}, {2, "1"}, {10, "9"}};
        const uint16_t maxima[] = {0x3FF, 0xA00, 0xA01, 0x13FF, 0x1400, 0x62FF};
        for (const uint8_t facing : facings)
        {
            for (const auto& [stored, name] : counts)
            {
                for (const uint16_t max : maxima)
                {
                    for (const uint8_t hidden : {uint8_t{0}, IF_NO_DRAW})
                    {
                        Case c;
                        c.rotation = static_cast<uint8_t>(facing | 0x08);
                        c.stored = stored;
                        c.max_health = max;
                        c.interact = hidden;
                        c.tile_source = facing == 0x40 ? 0 : TS_HFLIP;
                        Collapse(rom, f, e, c, coverage,
                                 "facing " + Hex(facing) + " EkeEke " + name + " max " + Hex(max) + (hidden ? " hidden" : ""));
                    }
                }
            }
        }
        {
            // AddHealth's carry: $F000 + $7FFF past $FFFF, capped at the maximum
            Case c;
            c.stored = 3;
            c.health = 0xF000;
            c.max_health = 0xFFFF;
            Collapse(rom, f, e, c, coverage, "AddHealth's carry");
        }
        {
            // The stall: 5 frames held, then let go (one EkeEke, then none)
            for (const uint8_t stored : {uint8_t{2}, uint8_t{1}})
            {
                Case c;
                c.stall = true;
                c.stored = stored;
                c.rotation = 0x80;
                Collapse(rom, f, e, c, coverage, "the stall", 5);
            }
        }
        // The rescue: its room with its flag clear (before the stall and the EkeEke), each facing
        for (const uint8_t facing : facings)
        {
            for (const bool done : {false, true})
            {
                Case c;
                c.room = rules.rescue_test_room;
                c.original_room = 0x123;
                c.rescue_done = done;
                c.stored = 2;
                c.rotation = static_cast<uint8_t>(facing | 0x15);
                c.x = 0x30;
                c.y = 0x31;
                Collapse(rom, f, e, c, coverage, std::string("the rescue") + (done ? " done" : "") + " facing " + Hex(facing));
            }
        }
        // Fahl's duel: CSA_0032 at the last pose, the count on from duel_resume, CSA_0033 at the end
        for (const uint8_t facing : facings)
        {
            Case c;
            c.duel = true;
            c.stored = 2;
            c.rotation = facing;
            Collapse(rom, f, e, c, coverage, "the duel facing " + Hex(facing));
        }
        // Random cases at the end and its neighbours
        std::mt19937 rng(0xFA17);
        for (int n = 0; n < cases; ++n)
        {
            Case c;
            const uint8_t near[] = {0x94, 0x95, 0x96, 0x18, 0x19, rules.end};
            c.animation = near[rng() % std::size(near)];
            c.rotation = static_cast<uint8_t>(rng());
            c.interact = static_cast<uint8_t>(rng());
            c.anim_ctrl = static_cast<uint8_t>(rng());
            c.tile_source = static_cast<uint8_t>(rng());
            c.render = static_cast<uint8_t>(rng() & 0x7F);
            c.index = static_cast<uint16_t>(rng());
            c.frame = static_cast<uint16_t>(rng());
            c.max_health = static_cast<uint16_t>(rng());
            c.health = static_cast<uint16_t>(rng() % (c.max_health + 1u));
            c.duel = rng() % 4 == 0;
            c.stall = rng() % 4 == 0;
            c.rescue_done = rng() % 2 == 0;
            c.room = rng() % 3 == 0 ? rules.rescue_test_room : static_cast<uint16_t>(rng() & 0x3FF);
            c.stored = static_cast<uint8_t>(rng() % 11);
            c.seed = static_cast<uint16_t>(rng());
            c.graphic = rng() % 2 ? SPR_NIGEL : SPRITE_B_DOG;
            CompareCall(rom, f, e, c, coverage, "random " + std::to_string(n));
        }
        const int game_over = CheckGameOver(rom, f, rules);
        for (int k = 1; k < 9; ++k)
        {
            Check(coverage.kinds[k] > 0, "an outcome of kind " + std::to_string(k) + " reached");
        }
        Check(coverage.dog > 0 && coverage.hidden > 0, "the dog and IF_NO_DRAW reached");
        std::printf("%s: LoadPlayerSpecialAnimation at %s, %s; %d VBlanks, %d dog checks; GameOver's VBlanks %d%s\n", rom_path.c_str(),
                    Hex(f.entry).c_str(), Kinds(coverage).c_str(), coverage.vblanks, coverage.dog, game_over,
                    failures == before ? "" : " FAILED");
    }
}

int main(int argc, char** argv)
{
    int cases = 2000;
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
        std::printf("usage: faint_oracle_test [--cases N] ARCHIVE.zip ROM.bin [ARCHIVE.zip ROM.bin]...\n");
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
