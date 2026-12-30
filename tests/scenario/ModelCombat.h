#ifndef _TESTS_SCENARIO_MODEL_COMBAT_H_
#define _TESTS_SCENARIO_MODEL_COMBAT_H_

// (M0) The reference model's sword and enemy damage: the release's own code, run by the 68000
// interpreter (conditions/m68k/Cpu.h) on the model's RAM (ModelDriver.h's World), as the model runs
// the enemy AI (combat/AiRom.h), the trigger handlers and the room actions:
// - :31 ProcessActionButton (playeractions.asm:7-56): the swing's start (SwordSwing: the frame, the
//   attack action, the pad, the latch, the sound, g_ChargedSwordW primed from the meter), its frames
//   (_swingAdvance, _swordWallCheck's clink over the heightmap), the meter's fill and cost
//   (IncrementSwordCharge, DecreaseSwordCharge; RefreshSwordChargeHUD, the HUD's, returned from);
//   the pick-up, chest and talk scans run, but what they start (a grab, a chest opened, a talk or a
//   sign) the model doesn't run: met, the model has left what it models;
// - :33 HandleAttack (combat.asm:5-384): the action clear, the sweep, its register quirks, the
//   clink and flag $143, the damage (CalculatePlayerDamageOutput), StartEnemyHitstun with its
//   knockback script (LoadSpriteBehaviour, the fixed bank's), MarkEnemyDead; the Ice whirlwind, the
//   Gaia quake and the Statue of Gaia's quake are not modelled (met: left);
// - :34 ProcessDeadEnemies (combat.asm:610-735): the duel, the sacred trees, the drop roll and the
//   d7 quirk, the corpse made loot; a Mummy 3's revive runs the AI's B routine (the model's run_ai:
//   the release's AI bank) or, for a routine the engine doesn't run, leaves the model;
// - the loot's command $2D, EB_Loot (spritebehaviours.asm:1324-1442): the pick-up box, the gold to
//   the player (AddGold: its add with the $FFFF cap, playerstats.asm:62-69, here; its HUD not) or
//   absorbed by a hostile, the timer's blinks and the despawn; an item taken by the player (GetItem
//   and the found text) is not modelled (met: left).
// The routines are found in each ROM by their code (combat/CombatOracle.h, and the patterns of
// actions/ActionOracle.cpp and combat/EnemyDamageOracle.cpp). The RAM the code reaches must be the
// model's: each run maps only what the model keeps (the sprite table, g_RNG, g_Flags, g_Inventory,
// g_CurrentRoom, the pad and the playback word, the sword's RAM, the heightmap, the player's hit and
// hurt timer, the stack); any other address it reads or writes leaves the model, named. The trap #0
// sounds go to the model's log ("Sound:<id>", as a script's PlaySound). Header-only.

#include "ModelDriver.h"

#include "combat/CombatOracle.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace model_combat
{
    // RAM (ram.inc: the same in every release)
    namespace ram
    {
        constexpr uint32_t CONTROLLER1 = 0xFF0F8E;     // g_Controller1State
        constexpr uint32_t RNG = 0xFF0FAA;             // g_RNG
        constexpr uint32_t FLAGS = 0xFF1000;           // g_Flags
        constexpr uint32_t INVENTORY = 0xFF1040;       // g_Inventory
        constexpr uint32_t CARRY_PHASE = 0xFF1133;     // g_CarryPhase
        constexpr uint32_t BUTTON_MASK = 0xFF113D;     // g_SwordButtonMask
        constexpr uint32_t SWING_FRAME = 0xFF113F;     // g_SwordSwingFrame
        constexpr uint32_t SPEAKER = 0xFF1141;         // g_currentSpeakerScriptID
        constexpr uint32_t HURT_TIMER = 0xFF1142;      // g_PlayerHurtTimer
        constexpr uint32_t PENDING_HIT = 0xFF1143;     // g_PlayerPendingHit
        constexpr uint32_t PLAYER_STATUS = 0xFF1146;   // g_PlayerStatus
        constexpr uint32_t EQUIPPED_SWORD = 0xFF114E;  // g_EquippedSword
        constexpr uint32_t EQUIPPED_RING = 0xFF1151;   // g_EquippedRing
        constexpr uint32_t LOCK_ACTIONS = 0xFF1153;    // g_LockPlayerActions
        constexpr uint32_t GAIA_QUEUED = 0xFF1157;     // g_GaiaAttackQueued
        constexpr uint32_t CURRENT_ROOM = 0xFF1204;    // g_CurrentRoom
        constexpr uint32_t CHARGE_METER = 0xFF120A;    // g_SwordChargeMeter
        constexpr uint32_t CARRIED_ENTITY = 0xFF120C;  // g_CarriedEntity
        constexpr uint32_t PLAYBACK = 0xFF12DE;        // g_ControllerPlayback
        constexpr uint32_t CHARGED_SWORD_W = 0xFF12E4; // g_ChargedSwordW
        constexpr uint32_t STATUE_TIMER = 0xFF12EC;    // g_GoldenStatueTimer
        constexpr uint32_t SPRITES = 0xFF5400;         // Player_X
        constexpr uint32_t HEIGHTMAP = 0xFFD192;       // g_HeightMap
        constexpr uint32_t STACK_BASE = 0xFFFD00;      // the runs' stack (below the sentinel)
        constexpr uint32_t STACK_TOP = 0xFFFF00;
    }
    // The AI bank's thunk (byte-identical in every release: ai_rom's check)
    constexpr uint32_t J_RUN_ENEMY_AI_B = 0x1A440C;
    constexpr uint32_t SENTINEL = 0xF00000; // the return address no code has
    constexpr long MAX_STEPS = 400000;

    // What the release's code reached that the model doesn't run, or RAM it doesn't keep
    class Unmodelled : public std::runtime_error
    {
    public:
        using std::runtime_error::runtime_error;
    };

    struct Routines
    {
        uint32_t action_button = 0;   // ProcessActionButton
        uint32_t carry_update = 0;    // its _carryUpdate (the carry: not modelled)
        uint32_t charge_hud = 0;      // RefreshSwordChargeHUD (IncrementSwordCharge's bsr.w)
        uint32_t pu_grab = 0;         // CheckPickUpEntity's _puGrab
        uint32_t chest_resolve = 0;   // CheckOpenChest's _chResolve
        uint32_t talk_start = 0;      // CheckTalk's _talkStart
        uint32_t sign_talk = 0;       // _signTalk
        uint32_t handle_attack = 0;   // HandleAttack
        uint32_t ice_projectile = 0;  // its _SpawnChargeProjectile
        uint32_t quake = 0;           // its _ScreenQuakeAttack
        uint32_t statue_quake = 0;    // its _GaiaStatueQuake
        uint32_t process_dead_enemies = 0;
        uint32_t loot = 0;            // EB_Loot
        uint32_t item_qty = 0;        // its first call: j_GetItemQtyAndMaxQty (an item taken)
        uint32_t add_gold = 0;        // its j_AddGold
    };

    inline uint16_t Word(const std::vector<uint8_t>& rom, uint32_t at)
    {
        return static_cast<uint16_t>(rom.at(at) << 8 | rom.at(at + 1));
    }

    // The routines, or why they aren't the disassembly's
    inline std::optional<Routines> Find(const std::vector<uint8_t>& rom, std::string& why)
    {
        using CombatOracle::FindAll;
        using CombatOracle::Long;
        const auto one = [&](const char* name, const std::vector<int>& pattern) -> std::optional<uint32_t> {
            const auto found = FindAll(rom, pattern);
            if (found.size() != 1)
            {
                why += std::string(why.empty() ? "" : ", ") + name + " found " + std::to_string(found.size()) + " times";
                return std::nullopt;
            }
            return static_cast<uint32_t>(found[0]);
        };
        // From `from`, the first place (up to `span` bytes on) pattern is at
        const auto within = [&](uint32_t from, uint32_t span, const std::vector<int>& pattern) -> std::optional<uint32_t> {
            for (uint32_t at = from; at < from + span && at + pattern.size() <= rom.size(); at += 2)
            {
                bool same = true;
                for (std::size_t i = 0; i < pattern.size() && same; ++i)
                {
                    same = pattern[i] < 0 || rom[at + i] == pattern[i];
                }
                if (same)
                {
                    return at;
                }
            }
            return std::nullopt;
        };
        const auto branch_w = [&](uint32_t at) { return static_cast<uint32_t>(at + 2 + static_cast<int16_t>(Word(rom, at + 2))); };
        // ProcessActionButton: btst #4,(Player_Action).l; bne.w; move.b (g_Controller1State).l,d1;
        // and.b d1,(g_SwordButtonMask).l; move.b (g_CarryPhase).l,d0; bne.w _carryUpdate
        const auto button = one("ProcessActionButton", {0x08, 0x39, 0x00, 0x04, 0x00, 0xFF, 0x54, 0x2C, 0x66, 0x00, -1, -1, 0x12, 0x39, 0x00,
                                                        0xFF, 0x0F, 0x8E, 0xC3, 0x39, 0x00, 0xFF, 0x11, 0x3D, 0x10, 0x39, 0x00, 0xFF, 0x11,
                                                        0x33, 0x66, 0x00});
        // IncrementSwordCharge: move.w (g_GoldenStatueTimer).l,d0; beq.s; subq.w #1,(g_GoldenStatueTimer).l
        const auto increment = one("IncrementSwordCharge", {0x30, 0x39, 0x00, 0xFF, 0x12, 0xEC, 0x67, -1, 0x53, 0x79, 0x00, 0xFF, 0x12, 0xEC});
        // CheckPickUpEntity: lea (Player_X).l,a5; bsr.w ValidateSpritePosition; bcc.s _puChkUnder;
        // btst #IF_LIFTABLE,InteractFlags(a1); bne.w; lea (Sprite1_X).l,a4; moveq #14,d7; tst.w (a4); bmi.s
        const auto pick_up = one("CheckPickUpEntity", {0x4B, 0xF9, 0x00, 0xFF, 0x54, 0x00, 0x61, 0x00, -1, -1, 0x64, -1, 0x08, 0x29, 0x00,
                                                       0x05, 0x00, 0x0C, 0x66, 0x00, -1, -1, 0x49, 0xF9, 0x00, 0xFF, 0x54, 0x80, 0x7E, 0x0E,
                                                       0x4A, 0x54, 0x6B});
        // CheckOpenChest: bsr.w _interactScanInit; add.w d2,d3; tst.w (a0); bmi.s; cmpi.b
        // #SpriteB_Chest,SpriteGraphic(a0); bne.s; btst #SF_HIDDEN,StateFlags(a0); bne.s
        const auto chest = one("CheckOpenChest", {0x61, 0x00, -1, -1, 0xD6, 0x42, 0x4A, 0x50, 0x6B, -1, 0x0C, 0x28, 0x00, -1, 0x00, 0x0B,
                                                  0x66, -1, 0x08, 0x28, 0x00, 0x00, 0x00, 0x08, 0x66, -1});
        // CheckTalk: move.w (Player_Action).l,d0; andi.b #$30,d0; bne.w; move.b (Player_GroundType).l,d0;
        // andi.b #$3F,d0; cmpi.b #,d0; bcs.s; cmpi.b #,d0; bls.w; cmpi.b #,d0; bcs.s _talkScan
        const auto talk = one("CheckTalk", {0x30, 0x39, 0x00, 0xFF, 0x54, 0x2C, 0x02, 0x00, 0x00, 0x30, 0x66, 0x00, -1, -1,
                                            0x10, 0x39, 0x00, 0xFF, 0x54, 0x23, 0x02, 0x00, 0x00, 0x3F, 0x0C, 0x00, 0x00, -1,
                                            0x65, -1, 0x0C, 0x00, 0x00, -1, 0x63, 0x00, -1, -1, 0x0C, 0x00, 0x00, -1, 0x65, -1});
        // _signTalk: move.b d0,(g_currentSpeakerScriptID).l; jsr (j_PlayerTalk).l; bsr.w; bra.w
        const auto sign = one("_signTalk", {0x13, 0xC0, 0x00, 0xFF, 0x11, 0x41, 0x4E, 0xB9, -1, -1, -1, -1, 0x61, 0x00, -1, -1, 0x60, 0x00});
        // EB_Loot (:1324-1335): tst.b $A(a5); bmi.w; move.w $14(a5),d0; move.w d0,d2; subi.w #n,d0;
        // addi.w #n,d2; move.w $16(a5),d1; move.w d1,d3
        const auto loot = one("EB_Loot", {0x4A, 0x2D, 0x00, 0x0A, 0x6B, 0x00, -1, -1, 0x30, 0x2D, 0x00, 0x14, 0x34, 0x00,
                                          0x04, 0x40, -1, -1, 0x06, 0x42, -1, -1, 0x32, 0x2D, 0x00, 0x16, 0x36, 0x01});
        std::string combat_why;
        const auto combat = CombatOracle::Find(rom, combat_why);
        if (!combat)
        {
            why += std::string(why.empty() ? "" : ", ") + combat_why;
        }
        if (!button || !increment || !pick_up || !chest || !talk || !sign || !loot || !combat)
        {
            return std::nullopt;
        }
        Routines r;
        r.action_button = *button;
        r.carry_update = branch_w(*button + 30);
        // RefreshSwordChargeHUD: IncrementSwordCharge's first bsr.w (_chargeHUD)
        const auto hud = within(*increment, 0x60, {0x61, 0x00});
        // _puGrab: move.b #1,(g_CarryPhase).l, past _puScan
        const uint32_t pu_scan = static_cast<uint32_t>(*pick_up + 34 + static_cast<int8_t>(rom[*pick_up + 33]));
        const auto grab = within(pu_scan, 0x200, {0x13, 0xFC, 0x00, 0x01, 0x00, 0xFF, 0x11, 0x33});
        // _chResolve: cmpi.b #$FF,d6; beq.w _chNone
        const auto chest_resolve = within(*chest, 0x200, {0x0C, 0x06, 0x00, 0xFF, 0x67, 0x00});
        // _talkResolve: tst.w d6; bpl.w _talkStart; movem.w d1/d3-d4,-(sp)
        const auto talk_resolve = within(*talk, 0x200, {0x4A, 0x46, 0x6A, 0x00, -1, -1, 0x48, 0xA7});
        // HandleAttack's _GaiaStatueQuake: its bclr #0,(g_GaiaAttackQueued).l; bne.w, after the 15
        // clears, lea $80(a0),a5 and moveq #14,d7
        const uint32_t clears = combat->handle_attack + 10 + 15 * 4;
        const std::vector<uint8_t> statue = {0x4B, 0xE8, 0x00, 0x80, 0x7E, 0x0E, 0x08, 0xB9, 0x00, 0x00, 0x00, 0xFF, 0x11, 0x57, 0x66, 0x00};
        // Its two cmpi.b #$0B,(g_SwordSwingFrame).l; bne.s; bra.w: the Ice whirlwind's, then the quake's
        const std::vector<int> frame_b = {0x0C, 0x39, 0x00, 0x0B, 0x00, 0xFF, 0x11, 0x3F, 0x66, -1, 0x60, 0x00};
        const auto ice = within(combat->handle_attack, 0x100, frame_b);
        const auto quake = ice ? within(*ice + 2, 0x100, frame_b) : std::nullopt;
        // EB_Loot's jsr (abs).l calls to its end (MoveSpriteOffscreen; rts): GetItemQtyAndMaxQty
        // first, AddGold last but one
        std::vector<uint32_t> calls;
        for (uint32_t at = *loot; at + 8 < rom.size() && at < *loot + 0x200; at += 2)
        {
            if (Word(rom, at) == 0x4EB9)
            {
                calls.push_back(Long(rom, at + 2));
                if (Word(rom, at + 6) == 0x4E75)
                {
                    break;
                }
            }
        }
        if (!hud || !grab || !chest_resolve || !talk_resolve || !ice || !quake ||
            !std::equal(statue.begin(), statue.end(), rom.begin() + clears) || (calls.size() != 8 && calls.size() != 9))
        {
            why = "the action button's, HandleAttack's or EB_Loot's code isn't the disassembly's";
            return std::nullopt;
        }
        r.charge_hud = branch_w(*hud);
        r.pu_grab = *grab;
        r.chest_resolve = *chest_resolve;
        r.talk_start = branch_w(*talk_resolve + 2);
        r.sign_talk = *sign;
        r.handle_attack = combat->handle_attack;
        r.statue_quake = branch_w(clears + 14);
        r.ice_projectile = branch_w(*ice + 10);
        r.quake = branch_w(*quake + 10);
        r.process_dead_enemies = combat->process_dead_enemies;
        r.loot = *loot;
        r.item_qty = calls.front();
        r.add_gold = calls[calls.size() - 2];
        if (combat->sprites != ram::SPRITES)
        {
            why = "HandleAttack's sprite table isn't at Player_X";
            return std::nullopt;
        }
        return r;
    }

    // The model's RAM as the release's code sees it: each binding copied in before a run and back
    // after it; an address no binding (nor the stack) covers leaves the model
    class Bus : public m68k::Bus
    {
    public:
        explicit Bus(const std::vector<uint8_t>& rom_) : rom(rom_)
        {
            for (uint32_t at = ram::STACK_BASE; at < ram::STACK_TOP + 4; ++at)
            {
                mapped[at - 0xFF0000] = true;
            }
        }

        void Bytes(uint32_t address, uint8_t* data, std::size_t size) { Add(Binding{address, data, nullptr, size}); }
        void Byte(uint32_t address, uint8_t& value) { Add(Binding{address, &value, nullptr, 1}); }
        void Word(uint32_t address, uint16_t& value) { Add(Binding{address, nullptr, &value, 2}); }

        // The model's values into the RAM, and back
        void Load()
        {
            for (const Binding& b : bindings)
            {
                for (std::size_t i = 0; i < b.size; ++i)
                {
                    ram[b.address - 0xFF0000 + i] = b.word ? static_cast<uint8_t>(*b.word >> (8 * (1 - i))) : b.bytes[i];
                }
            }
        }
        void Store() const
        {
            for (const Binding& b : bindings)
            {
                if (b.word)
                {
                    *b.word = static_cast<uint16_t>(ram[b.address - 0xFF0000] << 8 | ram[b.address - 0xFF0000 + 1]);
                    continue;
                }
                for (std::size_t i = 0; i < b.size; ++i)
                {
                    b.bytes[i] = ram[b.address - 0xFF0000 + i];
                }
            }
        }

        uint32_t Read(uint32_t address, int size) override
        {
            uint32_t value = 0;
            for (int i = 0; i < size; ++i)
            {
                value = value << 8 | At(address + static_cast<uint32_t>(i), false);
            }
            return value;
        }
        void Write(uint32_t address, int size, uint32_t value) override
        {
            for (int i = 0; i < size; ++i)
            {
                At(address + static_cast<uint32_t>(i), true) = static_cast<uint8_t>(value >> (8 * (size - 1 - i)));
            }
        }

    private:
        struct Binding
        {
            uint32_t address;
            uint8_t* bytes;
            uint16_t* word;
            std::size_t size;
        };
        void Add(const Binding& b)
        {
            if (b.address < 0xFF0000 || b.address - 0xFF0000 + b.size > ram.size())
            {
                throw std::logic_error("a binding outside the work RAM");
            }
            for (std::size_t i = 0; i < b.size; ++i)
            {
                mapped[b.address - 0xFF0000 + i] = true;
            }
            bindings.push_back(b);
        }
        uint8_t& At(uint32_t address, bool write)
        {
            address &= 0xFFFFFF;
            if (address < rom.size() && !write)
            {
                rom_byte = rom[address];
                return rom_byte;
            }
            if (address >= 0xFF0000 && mapped[address - 0xFF0000])
            {
                return ram[address - 0xFF0000];
            }
            throw Unmodelled(std::string(write ? "writes " : "reads ") + m68k::Hex(address) + ", which the model doesn't keep");
        }

        const std::vector<uint8_t>& rom;
        std::vector<Binding> bindings;
        std::array<uint8_t, 0x10000> ram{};
        std::array<bool, 0x10000> mapped{};
        uint8_t rom_byte = 0;
    };

    // A release's ROM, its routines and its decoded code, for the model's runs
    class Machine
    {
    public:
        explicit Machine(std::vector<uint8_t> rom_) : rom(std::move(rom_)), program(rom)
        {
            std::string why;
            const auto found = Find(rom, why);
            if (!found)
            {
                throw std::runtime_error("the model's sword and enemy damage: " + why);
            }
            routines = *found;
        }

        const Routines& GetRoutines() const { return routines; }

        // :31 ProcessActionButton
        void ActionButton(scenario::World& w)
        {
            Guard(w, "the action button (:31)", [&] {
                Bus bus(rom);
                Bind(bus, w);
                Run(bus, w, routines.action_button, 0, [&](m68k::Cpu& cpu) {
                    if (cpu.pc == routines.charge_hud)
                    {
                        Rts(bus, cpu); // the HUD's (not modelled: the meter is the model's)
                        return true;
                    }
                    if (cpu.pc == routines.carry_update || cpu.pc == routines.pu_grab)
                    {
                        throw Unmodelled("the action button picks up or carries (not modelled)");
                    }
                    if (cpu.pc == routines.chest_resolve && (cpu.d[6] & 0xFF) != 0xFF &&
                        !(bus.Read(cpu.a[4] + lsgm::off::GoldOrChestContents, 1) & 0x80))
                    {
                        throw Unmodelled("the action button opens a chest (not modelled)");
                    }
                    if (cpu.pc == routines.talk_start || cpu.pc == routines.sign_talk)
                    {
                        throw Unmodelled("the action button talks or reads a sign (not modelled)");
                    }
                    return false;
                });
                bus.Store();
            });
        }

        // :33 HandleAttack
        void HandleAttack(scenario::World& w)
        {
            Guard(w, "HandleAttack (:33)", [&] {
                Bus bus(rom);
                Bind(bus, w);
                Run(bus, w, routines.handle_attack, 0, [&](m68k::Cpu& cpu) {
                    if (cpu.pc == routines.ice_projectile || cpu.pc == routines.quake || cpu.pc == routines.statue_quake)
                    {
                        throw Unmodelled("the charged Ice or Gaia sword's release, or the Statue of Gaia (not modelled)");
                    }
                    return false;
                });
                bus.Store();
            });
        }

        // :34 ProcessDeadEnemies (a Mummy 3's revive: the model's run_ai, its B routine)
        void ProcessDeadEnemies(scenario::World& w)
        {
            Guard(w, "ProcessDeadEnemies (:34)", [&] {
                Bus bus(rom);
                Bind(bus, w);
                Run(bus, w, routines.process_dead_enemies, 0, [&](m68k::Cpu& cpu) {
                    if (cpu.pc == J_RUN_ENEMY_AI_B)
                    {
                        const int slot = static_cast<int>((cpu.a[5] - ram::SPRITES) / lsgm::SPRITE_SIZE);
                        bus.Store();
                        const bool ran = w.run_ai && w.run_ai(w, slot, true);
                        bus.Load();
                        if (!ran)
                        {
                            throw Unmodelled("slot " + std::to_string(slot) + "'s revive runs a B routine the engine doesn't run");
                        }
                        Rts(bus, cpu);
                        return true;
                    }
                    return false;
                });
                bus.Store();
            });
        }

        // EB_Loot for slot ($2D)
        void Loot(scenario::World& w, int slot)
        {
            Guard(w, "EB_Loot", [&] {
                Bus bus(rom);
                Bind(bus, w);
                Run(bus, w, routines.loot, static_cast<uint32_t>(slot) * lsgm::SPRITE_SIZE, [&](m68k::Cpu& cpu) {
                    if (cpu.pc == routines.add_gold)
                    {
                        // AddGold (playerstats.asm:62-69): add.w d0,(g_Gold).l; bcc.s; move.w #$FFFF
                        // (RefreshGoldHUD, the HUD's: not modelled)
                        const int64_t gold = w.story.gold + static_cast<uint16_t>(cpu.d[0]);
                        w.story.gold = gold > 0xFFFF ? 0xFFFF : gold;
                        Rts(bus, cpu);
                        return true;
                    }
                    if (cpu.pc == routines.item_qty)
                    {
                        throw Unmodelled("the player takes a dropped item: GetItem and the found text (not modelled)");
                    }
                    return false;
                });
                bus.Store();
            });
        }

    private:
        template <class F> static void Guard(scenario::World& w, const char* what, F&& run)
        {
            try
            {
                run();
            }
            catch (const std::exception& e)
            {
                w.r.anomaly = true;
                w.notes.insert(std::string(what) + ": " + e.what());
                std::fprintf(stderr, "%s: %s\n", what, e.what());
            }
        }

        // What the model keeps, at the game's addresses
        static void Bind(Bus& bus, scenario::World& w)
        {
            lsbm::BRam& r = w.r;
            bus.Bytes(ram::SPRITES, r.spr.data(), r.spr.size());
            bus.Word(ram::RNG, r.rng);
            // g_Flags and g_AdditionalFlags ($40 bytes: g_Inventory follows, the story's)
            bus.Bytes(ram::FLAGS, w.state.flagRam.data(), ram::INVENTORY - ram::FLAGS);
            bus.Bytes(ram::INVENTORY, w.story.inventory.data(), w.story.inventory.size());
            bus.Word(ram::CURRENT_ROOM, r.currentRoom);
            bus.Byte(ram::CONTROLLER1, r.controller1);
            bus.Word(ram::PLAYBACK, r.controllerPlayback);
            bus.Byte(ram::CARRY_PHASE, r.carryPhase);
            bus.Word(ram::CARRIED_ENTITY, r.carriedEntity);
            bus.Byte(ram::BUTTON_MASK, r.swordButtonMask);
            bus.Byte(ram::SWING_FRAME, r.swordSwingFrame);
            bus.Byte(ram::SPEAKER, r.currentSpeakerScriptID);
            bus.Byte(ram::HURT_TIMER, r.playerHurtTimer);
            bus.Byte(ram::PENDING_HIT, r.playerPendingHit);
            bus.Byte(ram::PLAYER_STATUS, r.playerStatus);
            bus.Byte(ram::LOCK_ACTIONS, r.lockPlayerActions);
            bus.Byte(ram::EQUIPPED_SWORD, w.sword.equippedSword);
            bus.Byte(ram::EQUIPPED_RING, w.sword.equippedRing);
            bus.Byte(ram::GAIA_QUEUED, w.sword.gaiaAttackQueued);
            bus.Word(ram::CHARGE_METER, w.sword.chargeMeter);
            bus.Word(ram::CHARGED_SWORD_W, w.sword.chargedSwordW);
            bus.Word(ram::STATUE_TIMER, w.sword.goldenStatueTimer);
            bus.Bytes(ram::HEIGHTMAP, w.room.heightmap.bytes.data(), w.room.heightmap.bytes.size());
            bus.Load();
        }

        static void Rts(Bus& bus, m68k::Cpu& cpu)
        {
            cpu.pc = bus.Read(cpu.a[7], 4);
            cpu.a[7] += 4;
        }

        void Run(Bus& bus, scenario::World& w, uint32_t entry, uint32_t a5, const std::function<bool(m68k::Cpu&)>& intercept)
        {
            m68k::Cpu cpu(program, bus);
            cpu.a[5] = ram::SPRITES + a5;
            cpu.a[7] = ram::STACK_TOP - 4;
            bus.Write(cpu.a[7], 4, SENTINEL);
            cpu.pc = entry;
            for (long n = 0; cpu.pc != SENTINEL; ++n)
            {
                if (n == MAX_STEPS)
                {
                    throw Unmodelled("runs on past " + std::to_string(MAX_STEPS) + " instructions");
                }
                if (intercept(cpu))
                {
                    continue;
                }
                if (program.Fetch(cpu.pc) == 0x4E40) // trap #0; dc.w sound (startup.asm:276-294)
                {
                    w.r.log.push_back("Sound:" + std::to_string(program.Fetch(cpu.pc + 2)));
                    cpu.pc += 4;
                    continue;
                }
                cpu.Step();
            }
        }

        std::vector<uint8_t> rom;
        m68k::Program program;
        Routines routines;
    };
}

#endif // _TESTS_SCENARIO_MODEL_COMBAT_H_
