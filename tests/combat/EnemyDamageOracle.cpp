// tests/combat/EnemyDamageOracle.cpp: the enemies' side of combat (src/combat/EnemyDamage.h, CB7)
// against each release's own code. Each ROM's HandleAttack and ProcessDeadEnemies (found by their
// code: CombatOracle.h), its EB_ThrownObject's hit (_toHitEnemy to _toHitDone) and its EB_Loot
// (both found by their code), run on the WaitForCondition oracle's 68000 interpreter over a RAM
// holding the sprite table (the player and up to 15 sprites, then the end marker), g_RNG, g_Flags,
// g_Inventory, g_CurrentRoom, g_ChargedSword, g_SwordSwingFrame and Player_MaxHealth. What they call
// runs too, from the same ROM (CalculatePlayerDamageOutput, StartEnemyHitstun, MarkEnemyDead,
// GenerateRandomNumber, LoadSpriteBehaviour, SetFlagBit, GetRemainingItemAllowedCount,
// SetSacredTreeCutFlag, HideSprite, LookupSpriteAnimFlags, CalcSpriteHitbox, MoveSpriteOffscreen),
// but RunEnemyAI_B (recorded, returned from: the B routine is the AI's) and, in EB_Loot, the calls
// out of it but the last (MoveSpriteOffscreen): AddGold, GetItem and the found text's calls are
// recorded with d0 and returned from. The sound trap is recorded.
//
// The engine's combat:: functions run on the same state, as SpriteBody fields (the bodies) and the
// slots' bytes the engine keeps elsewhere (EnemySlots: SpriteType and Dialogue, InitInteractFlags,
// LoadSpriteBehaviour's BehaviourLUTPtr and BehaviourLUTIndex from the archive's program, the drop's
// AnimCtrl, TileSource palette, AnimationIndex and AnimationFrame), by the rules the release's
// archive holds (entities/combat.yaml, player_actions.yaml) and its rooms' sacred tree flags. Every
// byte of the sprite table must come out the same (but AnimFlags, which the engine keeps as the
// sprite's sheet's, and HeightmapOffset, the engine's cells), and the flags, the inventory, g_RNG,
// the sounds, the B routines run, HandleAttack's registers (d1-d4, d6, d7: the register model) and
// ProcessDeadEnemies' d7. Over random states: the four facings, every attack, hostile, hurt,
// invincible and parked sprites, hits, kills, clinks, Mummy 3's revive roll and stages, ghosts and
// Gola, the charged swords' boosts and hit effects, the duel's flag, the permanent ones with and
// without the tree flag (room 362's four trees), drop rolls, the item box scan, the inventory's
// limit; thrown objects from either side of the struck one; drops taken by the player (gold, items:
// the found string) and by hostiles (gold to the cap), and the timer's blinks and expiry.
//
// Usage: enemy_damage_oracle_test [--cases N] ARCHIVE.zip ROM.bin [ARCHIVE.zip ROM.bin]...
// The archives and ROMs are the user's: not run by ctest. Exits 1 if any check fails.
#include "CombatOracle.h"

#include "ActionRules.h"
#include "AssetSource.h"
#include "BehaviourProgram.h"
#include "GameRandom.h"
#include "NewGame.h"
#include "SpriteCollision.h"
#include "combat/CombatRules.h"
#include "combat/EnemyDamage.h"
#include "combat/Quake.h"
#include "state/GameState.h"
#include "state/Inventory.h"

#include <array>
#include <cstdio>
#include <map>
#include <optional>
#include <random>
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

    // RAM (ram.asm's equates, the same in every release)
    constexpr uint32_t SPRITES = 0xFF5400; // Player_X
    constexpr uint32_t INVENTORY = 0xFF1040;
    constexpr uint32_t CURRENT_ROOM = 0xFF1204;
    constexpr uint32_t FLAG_BYTES = 0x100;
    constexpr uint32_t SLOT = 0x80;
    constexpr int TABLE = 16; // the player and 15 sprites
    // The AI bank's thunks (byte-identical in every release: ai_rom's check)
    constexpr uint32_t J_RUN_ENEMY_AI_B = 0x1A440C;
    // SpriteBehaviourTable (the fixed bank at $9B000: the same in every release; checked against
    // the archive's program)
    constexpr uint32_t BEHAVIOUR_TABLE = 0x9B458;

    // The sprite struct (entity.inc)
    namespace off
    {
        constexpr uint32_t X = 0x00, Y = 0x01, SUB_X = 0x02, SUB_Y = 0x03, ROTATION = 0x04, HEIGHT = 0x05, TILE_SOURCE = 0x06,
                           STATE_FLAGS = 0x08, ANIM_CTRL = 0x0A, GRAPHIC = 0x0B, INTERACT = 0x0C, ANIM_PHASE = 0x0D, Z = 0x12,
                           CENTRE_X = 0x14, CENTRE_Y = 0x16, X_START = 0x18, X_END = 0x1A, Y_START = 0x1C, Y_END = 0x1E,
                           FALL_RATE = 0x20, JUMP_RATE = 0x21, GROUND = 0x22, ANIMATION_INDEX = 0x24, ANIMATION_FRAME = 0x26,
                           HEIGHTMAP_OFFSET = 0x28, BEHAV_PARAM = 0x2A, ACTION = 0x2C, LUT_PTR = 0x32, LUT_INDEX = 0x34,
                           GOLD = 0x36, AI_STATE = 0x37, COMBAT = 0x38, FLOOR = 0x39, DIALOGUE = 0x3A, SPRITE_TYPE = 0x3B,
                           SCREEN_X = 0x0E, HEALTH = 0x3E, RENDER = 0x48, INIT_INTERACT = 0x4C, AI_COUNTER = 0x4D, Z_END = 0x54,
                           ANIM_FLAGS = 0x6F, ITEM_DROP = 0x77, DROP_CHANCE = 0x78, DEFENCE = 0x7C, MAX_HEALTH = 0x7E;
    }
    constexpr uint8_t PARKED = 0x7F;

    // The sprite table as bytes, from Player_X, with its accessors
    struct Table
    {
        std::vector<uint8_t> bytes = std::vector<uint8_t>((TABLE + 1) * SLOT, 0);
        uint8_t B(int slot, uint32_t at) const { return bytes[slot * SLOT + at]; }
        uint16_t W(int slot, uint32_t at) const { return static_cast<uint16_t>(B(slot, at) << 8 | B(slot, at + 1)); }
        uint32_t L(int slot, uint32_t at) const { return static_cast<uint32_t>(W(slot, at)) << 16 | W(slot, at + 2); }
        void SB(int slot, uint32_t at, uint8_t v) { bytes[slot * SLOT + at] = v; }
        void SW(int slot, uint32_t at, uint16_t v)
        {
            SB(slot, at, static_cast<uint8_t>(v >> 8));
            SB(slot, at + 1, static_cast<uint8_t>(v));
        }
        void SL(int slot, uint32_t at, uint32_t v)
        {
            SW(slot, at, static_cast<uint16_t>(v >> 16));
            SW(slot, at + 2, static_cast<uint16_t>(v));
        }
    };

    // A sprite's bytes as the engine's body (the fields SpriteBody keeps)
    SpriteBody FromTable(const Table& t, int k)
    {
        SpriteBody b;
        const uint8_t x = t.B(k, off::X), y = t.B(k, off::Y);
        b.parked = x != PARKED ? SpriteBody::Parked::NO : y == PARKED ? SpriteBody::Parked::XY : SpriteBody::Parked::X;
        b.cell_x = x;
        b.cell_y = y;
        b.centre_x = t.W(k, off::CENTRE_X);
        b.centre_y = t.W(k, off::CENTRE_Y);
        b.box = {t.W(k, off::X_START), t.W(k, off::X_END), t.W(k, off::Y_START), t.W(k, off::Y_END), t.W(k, off::Z), t.W(k, off::Z_END)};
        b.ground = t.W(k, off::GROUND);
        const uint8_t rotation = t.B(k, off::ROTATION);
        b.size = rotation & 0x3E;
        b.facing = rotation & SpriteBody::FACING_MASK;
        b.height = t.B(k, off::HEIGHT);
        b.graphic = t.B(k, off::GRAPHIC);
        b.state_flags = t.B(k, off::STATE_FLAGS);
        b.interact = t.B(k, off::INTERACT);
        b.combat_flags = t.B(k, off::COMBAT);
        b.fall_rate = t.B(k, off::FALL_RATE);
        b.jump_rate = t.B(k, off::JUMP_RATE);
        b.floor_height = t.B(k, off::FLOOR);
        b.behaviour_param = t.W(k, off::BEHAV_PARAM);
        b.action = t.W(k, off::ACTION);
        b.health = t.W(k, off::HEALTH);
        b.max_health = t.W(k, off::MAX_HEALTH);
        b.defence = t.W(k, off::DEFENCE);
        b.gold = t.B(k, off::GOLD);
        b.item_drop = t.B(k, off::ITEM_DROP);
        b.drop_chance = t.W(k, off::DROP_CHANCE);
        b.ai_state = t.B(k, off::AI_STATE);
        b.ai_counter = t.B(k, off::AI_COUNTER);
        b.anim_phase = t.B(k, off::ANIM_PHASE);
        b.hit_effect = t.B(k, off::RENDER) & SpriteBody::RF_HIT_EFFECT;
        b.layout_dirty = (t.B(k, off::RENDER) & 0x80) != 0;
        b.permanent = b.drop_chance == 1 && b.gold == 0;
        // A negative X byte: the list's run-time end (UnlockDoor's $FFFF over its X:Y)
        b.list_end = (x & 0x80) != 0;
        return b;
    }

    // And back over its bytes
    void ToTable(const SpriteBody& b, Table& t, int k)
    {
        t.SB(k, off::X, b.list_end ? 0xFF : b.parked == SpriteBody::Parked::NO ? static_cast<uint8_t>(b.cell_x) : PARKED);
        t.SB(k, off::Y, b.list_end ? 0xFF : b.parked == SpriteBody::Parked::XY ? PARKED : static_cast<uint8_t>(b.cell_y));
        t.SW(k, off::CENTRE_X, b.centre_x);
        t.SW(k, off::CENTRE_Y, b.centre_y);
        t.SW(k, off::X_START, b.box.x_start);
        t.SW(k, off::X_END, b.box.x_end);
        t.SW(k, off::Y_START, b.box.y_start);
        t.SW(k, off::Y_END, b.box.y_end);
        t.SW(k, off::Z, b.box.z);
        t.SW(k, off::Z_END, b.box.z_end);
        t.SW(k, off::GROUND, b.ground);
        t.SB(k, off::ROTATION, static_cast<uint8_t>((t.B(k, off::ROTATION) & 0x01) | b.facing | b.size));
        t.SB(k, off::HEIGHT, b.height);
        t.SB(k, off::GRAPHIC, b.graphic);
        t.SB(k, off::STATE_FLAGS, b.state_flags);
        t.SB(k, off::INTERACT, b.interact);
        t.SB(k, off::COMBAT, b.combat_flags);
        t.SB(k, off::FALL_RATE, b.fall_rate);
        t.SB(k, off::JUMP_RATE, b.jump_rate);
        t.SB(k, off::FLOOR, b.floor_height);
        t.SW(k, off::BEHAV_PARAM, b.behaviour_param);
        t.SW(k, off::ACTION, b.action);
        t.SW(k, off::HEALTH, b.health);
        t.SW(k, off::MAX_HEALTH, b.max_health);
        t.SW(k, off::DEFENCE, b.defence);
        t.SB(k, off::GOLD, b.gold);
        t.SB(k, off::ITEM_DROP, b.item_drop);
        t.SW(k, off::DROP_CHANCE, b.drop_chance);
        t.SB(k, off::AI_STATE, b.ai_state);
        t.SB(k, off::AI_COUNTER, b.ai_counter);
        t.SB(k, off::ANIM_PHASE, b.anim_phase);
        t.SB(k, off::RENDER, static_cast<uint8_t>((t.B(k, off::RENDER) & 0x78) | b.hit_effect | (b.layout_dirty ? 0x80 : 0)));
    }

    // The engine's slots over the table's bytes (what RoomSession's adapter keeps in EntityBehaviours
    // and RoomEntities)
    class Slots : public combat::EnemySlots
    {
    public:
        Slots(Table& t, SpriteList& bodies, const BehaviourProgram& program) : t(t), bodies(bodies), program(program) {}
        uint8_t SpriteType(std::size_t slot) const override { return t.B(static_cast<int>(slot), off::SPRITE_TYPE); }
        void SetDialogue(std::size_t slot, uint16_t dialogue) override { t.SW(static_cast<int>(slot), off::DIALOGUE, dialogue); }
        void SetInitHostile(std::size_t slot, bool hostile) override
        {
            const int k = static_cast<int>(slot);
            t.SB(k, off::INIT_INTERACT, static_cast<uint8_t>(hostile ? t.B(k, off::INIT_INTERACT) | 0x80 : t.B(k, off::INIT_INTERACT) & 0x7F));
        }
        Load LoadBehaviour(std::size_t slot, uint16_t index) override
        {
            const int k = static_cast<int>(slot);
            Load load;
            load.offset = program.GetScriptStart(index);
            if (index > 0)
            {
                load.length = static_cast<uint8_t>(load.offset - program.GetScriptStart(index - 1u));
            }
            t.SW(k, off::LUT_INDEX, index);
            t.SL(k, off::LUT_PTR, BEHAVIOUR_TABLE + load.offset);
            bodies[slot].behaviour_param = static_cast<uint16_t>(program.GetByte(load.offset + 1) << 8 | program.GetByte(load.offset));
            return load;
        }
        void SetBehaviourWord(std::size_t slot, uint16_t word) override { bodies[slot].behaviour_param = word; }
        void RunEnemyAiB(std::size_t slot) override { revived.push_back(static_cast<int>(slot)); }
        void BecameLoot(std::size_t slot) override
        {
            const int k = static_cast<int>(slot);
            t.SB(k, off::ANIM_CTRL, static_cast<uint8_t>(t.B(k, off::ANIM_CTRL) | 0x80));
            t.SL(k, off::LUT_PTR, 0);
            t.SB(k, off::TILE_SOURCE, static_cast<uint8_t>((t.B(k, off::TILE_SOURCE) & ~0x60) | 0x40));
            t.SW(k, off::ANIMATION_INDEX, 0);
            t.SW(k, off::ANIMATION_FRAME, 0);
            loot.push_back(k);
        }
        std::vector<int> revived;
        std::vector<int> loot;

    private:
        Table& t;
        SpriteList& bodies;
        const BehaviourProgram& program;
    };

    // What a ROM holds besides HandleAttack and ProcessDeadEnemies
    struct Found
    {
        CombatOracle::Routines combat;
        uint32_t thrown_hit = 0;     // _toHitEnemy
        uint32_t thrown_hit_end = 0; // _toVase: after movem.l (sp)+,a5
        uint32_t loot = 0;           // EB_Loot
        uint32_t loot_end = 0;       // its rts (_lootRts)
        std::vector<uint32_t> loot_calls; // the jsr (abs).l targets in it, in order
        // (CB11) GaiaEffect, RunQuakeEffect, its sprite table's entry 16 (g_VDPSpr16_Y), and what
        // its loop calls out of the bank: j_FlushDMACopyQueue (the VBlank wait), QuakeScreenShake's
        // g_VSRAMData and j_QueueVSRAMUpdate
        uint32_t gaia_effect = 0;
        uint32_t run_quake = 0;
        uint32_t vdp_entry16 = 0;
        uint32_t flush = 0;
        uint32_t vsram = 0;
        uint32_t queue_vsram = 0;
    };

    std::size_t FindOne(const std::vector<uint8_t>& rom, const std::vector<int>& pattern, const char* what)
    {
        const auto at = CombatOracle::FindAll(rom, pattern);
        if (at.size() != 1)
        {
            throw std::runtime_error(std::string(what) + " found " + std::to_string(at.size()) + " times");
        }
        return at[0];
    }

    Found FindAll(const std::vector<uint8_t>& rom)
    {
        Found f;
        std::string why;
        const auto routines = CombatOracle::Find(rom, why);
        if (!routines)
        {
            throw std::runtime_error(why);
        }
        f.combat = *routines;
        // _toHitEnemy (spritebehaviours.asm:655-680): movem.l a5,-(sp); move.b $4(a5),d0; andi.w #$C0,d0;
        // rol.b #2,d0; addi.b #n,d0; cmpa.l a0,a5; bcs.s; bchg #6,$C(a0); movea.l a0,a5; move.w
        // d0,$34(a5); jsr (abs).l; move.w $7C(a5),d0; bsr.w; sub.w d0,$3E(a5); bhi.s; bsr.w; bra.s;
        // bsr.w; trap #0; dc.w; movem.l (sp)+,a5
        const std::vector<int> thrown = {0x48, 0xE7, 0x00, 0x04, 0x10, 0x2D, 0x00, 0x04, 0x02, 0x40, 0x00, 0xC0, 0xE5, 0x18, 0x06, 0x00,
                                         -1,   -1,   0xBB, 0xC8, 0x65, 0x06, 0x08, 0x68, 0x00, 0x06, 0x00, 0x0C, 0x2A, 0x48, 0x3B, 0x40,
                                         0x00, 0x34, 0x4E, 0xB9, -1,   -1,   -1,   -1,   0x30, 0x2D, 0x00, 0x7C, 0x61, 0x00, -1,   -1,
                                         0x91, 0x6D, 0x00, 0x3E, 0x62, 0x06, 0x61, 0x00, -1,   -1,   0x60, 0x08, 0x61, 0x00, -1,   -1,
                                         0x4E, 0x40, -1,   -1,   0x4C, 0xDF, 0x20, 0x00};
        f.thrown_hit = static_cast<uint32_t>(FindOne(rom, thrown, "EB_ThrownObject's _toHitEnemy"));
        f.thrown_hit_end = f.thrown_hit + static_cast<uint32_t>(thrown.size());
        // EB_Loot (:1324-1335): tst.b $A(a5); bmi.w; move.w $14(a5),d0; move.w d0,d2; subi.w #n,d0;
        // addi.w #n,d2; move.w $16(a5),d1; move.w d1,d3
        const std::vector<int> loot = {0x4A, 0x2D, 0x00, 0x0A, 0x6B, 0x00, -1,   -1,   0x30, 0x2D, 0x00, 0x14, 0x34, 0x00,
                                       0x04, 0x40, -1,   -1,   0x06, 0x42, -1,   -1,   0x32, 0x2D, 0x00, 0x16, 0x36, 0x01};
        f.loot = static_cast<uint32_t>(FindOne(rom, loot, "EB_Loot"));
        // Its calls up to its end (jsr (abs).l; rts: MoveSpriteOffscreen, then _lootRts)
        for (uint32_t at = f.loot; at + 8 < rom.size() && at < f.loot + 0x200; at += 2)
        {
            const auto word = [&](uint32_t a) { return static_cast<uint16_t>(rom[a] << 8 | rom[a + 1]); };
            if (word(at) == 0x4EB9)
            {
                f.loot_calls.push_back(CombatOracle::Long(rom, at + 2));
                if (word(at + 6) == 0x4E75)
                {
                    f.loot_end = at + 6;
                    break;
                }
            }
        }
        if (!f.loot_end || (f.loot_calls.size() != 8 && f.loot_calls.size() != 9))
        {
            throw std::runtime_error("EB_Loot's calls aren't the disassembly's");
        }
        // (CB11) GaiaEffect (combat.asm:1039-1043): move.b (g_EquippedSword).l,d0; movem.w d0,-(sp);
        // move.b #n,(g_EquippedSword).l; jsr (j_LoadMagicSwordGfx).l
        const std::vector<int> gaia = {0x10, 0x39, 0x00, 0xFF, -1, -1, 0x48, 0xA7, 0x80, 0x00, 0x13, 0xFC, 0x00, -1, 0x00, 0xFF, -1, -1, 0x4E, 0xB9};
        f.gaia_effect = static_cast<uint32_t>(FindOne(rom, gaia, "GaiaEffect"));
        // RunQuakeEffect (:1069-1093): lea (g_VDPSpr16_Y).l,a0; move.b #$10,d3; move.w #n,d7; ...
        // _quakeMainLoop: bsr.w; bsr.w; jsr (j_FlushDMACopyQueue).l; bsr.w; bra.s
        // _findFreeSpr: tst.w (a0); beq.s; addq.b #1,d3; addq.w #8,a0; dbf d7; rts; _clampDebrisCount:
        // cmpi.b #n,d7
        const std::vector<int> run = {0x41, 0xF9, 0x00, 0xFF, -1,   -1,   0x16, 0x3C, 0x00, 0x10, 0x3E, 0x3C, -1,   -1,   0x4A, 0x50,
                                      0x67, -1,   0x52, 0x03, 0x50, 0x48, 0x51, 0xCF, -1,   -1,   0x4E, 0x75, 0x0C, 0x07};
        f.run_quake = static_cast<uint32_t>(FindOne(rom, run, "RunQuakeEffect"));
        f.vdp_entry16 = CombatOracle::Long(rom, f.run_quake + 2);
        const std::vector<int> loop = {0x61, 0x00, -1, -1, 0x61, 0x00, -1, -1, 0x4E, 0xB9, -1, -1, -1, -1, 0x61, 0x00, -1, -1, 0x60};
        for (const std::size_t at : CombatOracle::FindAll(rom, loop))
        {
            if (at > f.run_quake && at < f.run_quake + 0x40)
            {
                f.flush = CombatOracle::Long(rom, at + 10);
            }
        }
        if (!f.flush)
        {
            throw std::runtime_error("RunQuakeEffect's loop isn't the disassembly's");
        }
        // QuakeScreenShake (:1141-1146): add.w d4,(g_VSRAMData).l; add.w d4,(g_VSRAMData+2).l; jsr
        // (j_QueueVSRAMUpdate).l; neg.w d4; rts
        const std::vector<int> shake = {0xD9, 0x79, 0x00, 0xFF, -1, -1, 0xD9, 0x79, 0x00, 0xFF, -1, -1, 0x4E, 0xB9, -1, -1, -1, -1, 0x44, 0x44, 0x4E, 0x75};
        const std::size_t shake_at = FindOne(rom, shake, "QuakeScreenShake");
        f.vsram = CombatOracle::Long(rom, shake_at + 2);
        f.queue_vsram = CombatOracle::Long(rom, shake_at + 14);
        return f;
    }

    // The engine's game state over the RAM's flags and inventory
    void ToState(const CombatOracle::Machine& m, GameState& state)
    {
        for (std::size_t byte = 0; byte < state.flags.ByteCount() && byte < FLAG_BYTES; ++byte)
        {
            state.flags.SetByte(byte, m.Byte(CombatOracle::FLAGS + static_cast<uint32_t>(byte)));
        }
        for (uint16_t item = 0; item < state.inventory.Count() && item < 0x40; ++item)
        {
            const uint8_t byte = m.Byte(INVENTORY + item / 2u);
            const int nibble = (item & 1) ? byte >> 4 : byte & 0x0F;
            state.inventory.SetQuantity(item, nibble - 1);
        }
    }

    void CompareState(const CombatOracle::Machine& m, const GameState& state, const std::string& what)
    {
        for (std::size_t byte = 0; byte < state.flags.ByteCount() && byte < FLAG_BYTES; ++byte)
        {
            const uint8_t rom = m.Byte(CombatOracle::FLAGS + static_cast<uint32_t>(byte));
            if (rom != state.flags.Byte(byte))
            {
                Check(false, what + ": g_Flags byte " + Hex(static_cast<uint32_t>(byte)) + " ROM " + Hex(rom) + ", engine " +
                                 Hex(state.flags.Byte(byte)));
                return;
            }
        }
        for (uint16_t item = 0; item < state.inventory.Count() && item < 0x40; ++item)
        {
            const uint8_t byte = m.Byte(INVENTORY + item / 2u);
            const int nibble = (item & 1) ? byte >> 4 : byte & 0x0F;
            if (nibble != state.inventory.Stored(item))
            {
                Check(false, what + ": item " + Hex(item) + "'s nibble ROM " + Hex(static_cast<uint32_t>(nibble)) + ", engine " +
                                 Hex(state.inventory.Stored(item)));
                return;
            }
        }
        Check(true, what);
    }

    // The table's bytes as the ROM left them against the engine's, but the bytes neither keeps alike
    void CompareTable(const CombatOracle::Machine& m, const Table& engine, int count, const std::string& what)
    {
        for (int k = 0; k <= count && k < TABLE; ++k)
        {
            for (uint32_t at = 0; at < SLOT; ++at)
            {
                if (at == off::ANIM_FLAGS || at == off::HEIGHTMAP_OFFSET || at == off::HEIGHTMAP_OFFSET + 1)
                {
                    continue;
                }
                const uint8_t rom = m.Byte(SPRITES + static_cast<uint32_t>(k) * SLOT + at);
                if (rom != engine.B(k, at))
                {
                    Check(false, what + ": slot " + std::to_string(k) + " byte " + Hex(at) + " ROM " + Hex(rom) + ", engine " +
                                     Hex(engine.B(k, at)));
                    return;
                }
            }
        }
        Check(true, what);
    }

    void CompareSounds(const std::vector<uint16_t>& rom, const std::vector<uint8_t>& engine, const std::string& what)
    {
        bool same = rom.size() == engine.size();
        for (std::size_t i = 0; same && i < rom.size(); ++i)
        {
            same = rom[i] == engine[i];
        }
        std::string text;
        for (const uint16_t s : rom)
        {
            text += " " + Hex(s);
        }
        text += " vs";
        for (const uint8_t s : engine)
        {
            text += " " + Hex(s);
        }
        Check(same, what + ": the sounds" + text);
    }

    struct Coverage
    {
        int sweeps = 0, hits = 0, kills = 0, clinks = 0, reg_quirks = 0, mummy_rolls = 0, ghost_gola = 0, charged = 0;
        std::map<combat::DeathOutcome::Kind, int> deaths;
        int revives = 0, d7_quirks = 0;
        int thrown_hits = 0, thrown_kills = 0, thrown_toggles = 0;
        // (CB11) The quake pass: the Gaia Sword's, the statue's, its hits, kills, the marked off the
        // screen, GaiaEffect run, and run in the quake room with none marked; RunQuakeEffect's runs,
        // with no free entry, and the frames
        int quakes = 0, statue_quakes = 0, quake_hits = 0, quake_kills = 0, quake_unseen = 0, gaia_effects = 0, quake_room_effects = 0;
        int quake_runs = 0, quake_full = 0, quake_frames = 0;
        std::map<combat::LootOutcome::Kind, int> loots;
        // The cases with the list ended at run time before their last sprite: sweeps, the hits and
        // deaths before the end, the loots with sprites past it
        int ended_sweeps = 0, ended_hits = 0, ended_deaths = 0, ended_loots = 0;
    };

    // The rooms' sacred tree flags the cases' g_CurrentRoom names
    struct Rooms
    {
        std::map<uint16_t, std::vector<uint16_t>> trees;
    };

    using Rng = std::mt19937;

    uint32_t Pick(Rng& rng, uint32_t n) { return static_cast<uint32_t>(rng() % n); }

    // A random sprite at slot k near the player (cell 20, 20), or parked
    void RandomSprite(Rng& rng, Table& t, int k, const combat::EnemyDamageRules& rules)
    {
        for (uint32_t at = 0; at < SLOT; ++at)
        {
            t.SB(k, at, static_cast<uint8_t>(Pick(rng, 256)));
        }
        const uint8_t x = static_cast<uint8_t>(16 + Pick(rng, 9)), y = static_cast<uint8_t>(16 + Pick(rng, 9));
        const uint8_t sub_x = static_cast<uint8_t>(Pick(rng, 16)), sub_y = static_cast<uint8_t>(Pick(rng, 16));
        t.SB(k, off::X, x);
        t.SB(k, off::Y, y);
        t.SB(k, off::SUB_X, sub_x);
        t.SB(k, off::SUB_Y, sub_y);
        const uint8_t size = static_cast<uint8_t>(2 * (2 + Pick(rng, 8)));
        t.SB(k, off::ROTATION, static_cast<uint8_t>(Pick(rng, 4) << 6 | size));
        const uint16_t cx = static_cast<uint16_t>(x * 16 + sub_x), cy = static_cast<uint16_t>(y * 16 + sub_y);
        t.SW(k, off::CENTRE_X, cx);
        t.SW(k, off::CENTRE_Y, cy);
        t.SW(k, off::X_START, static_cast<uint16_t>(cx - size + 1));
        t.SW(k, off::X_END, static_cast<uint16_t>(cx + size - 1));
        t.SW(k, off::Y_START, static_cast<uint16_t>(cy - size + 1));
        t.SW(k, off::Y_END, static_cast<uint16_t>(cy + size - 1));
        const uint16_t z = static_cast<uint16_t>(Pick(rng, 4) == 0 ? Pick(rng, 0x10000) : Pick(rng, 0x60));
        const uint8_t height = static_cast<uint8_t>(Pick(rng, 3) == 0 ? Pick(rng, 256) : 8 + Pick(rng, 0x30));
        t.SB(k, off::HEIGHT, height);
        t.SW(k, off::Z, z);
        t.SW(k, off::Z_END, static_cast<uint16_t>(z + height - 1));
        // Hostile, sometimes hurt; sometimes not
        uint8_t interact = t.B(k, off::INTERACT);
        interact = static_cast<uint8_t>(Pick(rng, 5) != 0 ? interact | 0x80 : interact & 0x7F);
        interact = static_cast<uint8_t>(Pick(rng, 4) != 0 ? interact & ~0x02 : interact | 0x02);
        t.SB(k, off::INTERACT, interact);
        uint8_t combat = t.B(k, off::COMBAT) & static_cast<uint8_t>(~0x05);
        if (Pick(rng, 6) == 0)
        {
            combat |= 0x01; // invincible
        }
        if (Pick(rng, 5) == 0)
        {
            combat |= 0x04; // died before
        }
        t.SB(k, off::COMBAT, combat);
        t.SW(k, off::HEALTH, static_cast<uint16_t>(Pick(rng, 3) == 0 ? Pick(rng, 0x10000) : Pick(rng, 0x500)));
        t.SW(k, off::DEFENCE, static_cast<uint16_t>(Pick(rng, 3) == 0 ? Pick(rng, 0x10000) : Pick(rng, 0x200)));
        // The graphic: the ghost's, Gola's, an item box, a tree, or any
        switch (Pick(rng, 10))
        {
        case 0: t.SB(k, off::GRAPHIC, rules.ghost_graphic); break;
        case 1: t.SB(k, off::GRAPHIC, rules.gola_graphic); break;
        case 2: t.SB(k, off::GRAPHIC, rules.item_box_graphic); break;
        case 3:
        case 4: t.SB(k, off::GRAPHIC, rules.tree_graphic); break;
        default: break;
        }
        if (Pick(rng, 5) == 0)
        {
            t.SB(k, off::SPRITE_TYPE, rules.revive_type);
        }
        // The drop: none, permanent (1 and no gold), 1 in 2, or any
        switch (Pick(rng, 5))
        {
        case 0: t.SW(k, off::DROP_CHANCE, 0); break;
        case 1: t.SW(k, off::DROP_CHANCE, 1); t.SB(k, off::GOLD, Pick(rng, 2) ? 0 : t.B(k, off::GOLD)); break;
        case 2: t.SW(k, off::DROP_CHANCE, static_cast<uint16_t>(1 + Pick(rng, 3))); break;
        default: t.SW(k, off::DROP_CHANCE, static_cast<uint16_t>(Pick(rng, 0x40))); break;
        }
        if (Pick(rng, 4) == 0)
        {
            t.SB(k, off::GOLD, 0);
        }
        // AICounter mostly 0 (a reviving Mummy 3's counts at times)
        t.SB(k, off::AI_COUNTER, static_cast<uint8_t>(Pick(rng, 3) == 0 ? Pick(rng, 0x40) : 0));
        // Parked by X, or X and Y (HideSprite's bytes). (Not one that died before: its drop's
        // CalcSpriteHitbox would read GroundHeight from past g_HeightMap, the cartridge's bytes, which
        // the engine reads as outside the room's heightmap; in the game nothing parks a sprite
        // between its death and :34.)
        switch (t.B(k, off::COMBAT) & 0x04 ? 2 : Pick(rng, 12))
        {
        case 0:
            t.SB(k, off::X, PARKED);
            break;
        case 1:
            t.SB(k, off::X, PARKED);
            t.SB(k, off::Y, PARKED);
            t.SB(k, off::CENTRE_X, PARKED);
            t.SB(k, off::CENTRE_Y, PARKED);
            t.SB(k, off::X_START, PARKED);
            t.SB(k, off::X_END, PARKED);
            break;
        default: break;
        }
    }

    struct Case
    {
        Table table;
        int count = 0; // entities
        int end = 0;   // the list's run-time end (UnlockDoor's $FFFF over a sprite's X:Y): its slot, 0 for none
        uint16_t seed = 0;
        uint8_t charged = 0, swing = 0;
        uint8_t gaia_queued = 0; // (CB11) g_GaiaAttackQueued (the Statue of Gaia's)
        uint16_t max_health = 0;
        uint16_t room = 0;
        std::vector<uint8_t> flags = std::vector<uint8_t>(FLAG_BYTES, 0);
        std::vector<uint8_t> inventory = std::vector<uint8_t>(0x20, 0);
    };

    Case RandomCase(Rng& rng, const combat::EnemyDamageRules& rules, uint16_t tree_room, const Inventory& inventory)
    {
        Case c;
        c.count = 1 + static_cast<int>(Pick(rng, 15));
        for (int k = 1; k <= c.count; ++k)
        {
            RandomSprite(rng, c.table, k, rules);
        }
        c.table.SB(c.count + 1, off::X, 0xFF); // the end of the list
        // The player at cell 20, 20, swinging (or not), any facing
        Table& t = c.table;
        RandomSprite(rng, t, 0, rules);
        t.SB(0, off::X, 20);
        t.SB(0, off::Y, 20);
        t.SW(0, off::CENTRE_X, static_cast<uint16_t>(20 * 16 + t.B(0, off::SUB_X)));
        t.SW(0, off::CENTRE_Y, static_cast<uint16_t>(20 * 16 + t.B(0, off::SUB_Y)));
        t.SB(0, off::INTERACT, static_cast<uint8_t>(t.B(0, off::INTERACT) & 0x7F));
        const uint16_t attacks[] = {0x0000, 0x0100, 0x0200, 0x0300, 0x0400, 0x0500, 0x0600, 0x0700};
        t.SW(0, off::ACTION, static_cast<uint16_t>((Pick(rng, 0x10000) & ~0x0700) | attacks[Pick(rng, 4) == 0 ? Pick(rng, 8) : 2 + Pick(rng, 4)]));
        c.max_health = static_cast<uint16_t>(Pick(rng, 3) == 0 ? Pick(rng, 0x10000) : 0x400 + Pick(rng, 0x4000));
        t.SW(0, off::MAX_HEALTH, c.max_health);
        c.seed = static_cast<uint16_t>(Pick(rng, 0x10000));
        // The charged swords, never releasing the projectile (its spawn: the scenarios'); (CB11) the
        // Gaia Sword's release often, the Statue of Gaia's queue at times (any bits), the sprites'
        // ScreenX:ScreenY 0 (off the game's window) or not
        c.charged = static_cast<uint8_t>(Pick(rng, 2) == 0 ? 0 : Pick(rng, 5));
        c.swing = static_cast<uint8_t>(Pick(rng, 0x10));
        if (c.charged == rules.quake_sword && Pick(rng, 3) == 0)
        {
            c.swing = rules.release_frame;
        }
        if (c.charged == rules.projectile_sword && c.swing == rules.release_frame)
        {
            c.swing = static_cast<uint8_t>(rules.release_frame + 1);
        }
        c.gaia_queued = static_cast<uint8_t>(Pick(rng, 8) == 0 ? Pick(rng, 256) | 1 : Pick(rng, 4) == 0 ? Pick(rng, 256) & 0xFE : 0);
        for (int k = 1; k <= c.count; ++k)
        {
            t.SL(k, off::SCREEN_X, Pick(rng, 3) == 0 ? 0 : static_cast<uint32_t>(Pick(rng, 0x10000) << 16 | Pick(rng, 0x10000)) | 1);
        }
        for (uint8_t& f : c.flags)
        {
            f = static_cast<uint8_t>(Pick(rng, 256));
        }
        // The duel's flag mostly clear, the tree flag either way
        if (Pick(rng, 6) != 0)
        {
            c.flags[rules.duel_flag_byte] &= 0x7F;
        }
        // Each item's nibble: never carried, or a count up to its maximum
        for (uint16_t item = 0; item < inventory.Count() && item < 0x40; ++item)
        {
            const uint8_t nibble = static_cast<uint8_t>(Pick(rng, inventory.MaxQuantity(item) + 2u));
            c.inventory[item / 2u] = static_cast<uint8_t>((item & 1) ? (c.inventory[item / 2u] & 0x0F) | nibble << 4
                                                                     : (c.inventory[item / 2u] & 0xF0) | nibble);
        }
        c.room = Pick(rng, 3) == 0 ? tree_room : Pick(rng, 6) == 0 ? rules.quake_room : static_cast<uint16_t>(Pick(rng, 816));
        // Now and then the list ended at run time at one of the sprites (UnlockDoor's $FFFF over its
        // X:Y, roomspriteflags.asm:246-254): it and the sprites after it keep their bytes, every walk
        // that tests for the end stops before it
        if (c.count >= 2 && Pick(rng, 5) == 0)
        {
            c.end = 1 + static_cast<int>(Pick(rng, static_cast<uint32_t>(c.count)));
            t.SB(c.end, off::X, 0xFF);
            t.SB(c.end, off::Y, 0xFF);
        }
        return c;
    }

    void Load(CombatOracle::Machine& m, const Case& c)
    {
        for (uint32_t at = 0; at < c.table.bytes.size(); ++at)
        {
            m.SetByte(SPRITES + at, c.table.bytes[at]);
        }
        for (uint32_t i = 0; i < FLAG_BYTES; ++i)
        {
            m.SetByte(CombatOracle::FLAGS + i, c.flags[i]);
        }
        for (uint32_t i = 0; i < c.inventory.size(); ++i)
        {
            m.SetByte(INVENTORY + i, c.inventory[i]);
        }
        m.SetWord(CombatOracle::RNG, c.seed);
        m.SetByte(CombatOracle::CHARGED_SWORD, c.charged);
        m.SetByte(CombatOracle::SWORD_SWING_FRAME, c.swing);
        m.SetByte(CombatOracle::GAIA_ATTACK_QUEUED, c.gaia_queued);
        m.SetWord(CURRENT_ROOM, c.room);
    }

    struct Release
    {
        std::vector<uint8_t> rom;
        Found found;
        std::shared_ptr<const AssetSource> assets;
        combat::EnemyDamageRules rules;
        CollisionRules collision;
        const BehaviourProgram* program = nullptr;
        combat::QuakeRules quake;
        Rooms rooms;
        uint16_t tree_room = 0;
    };

    const std::vector<uint16_t>& TreesOf(Release& r, uint16_t room)
    {
        auto at = r.rooms.trees.find(room);
        if (at == r.rooms.trees.end())
        {
            at = r.rooms.trees.emplace(room, r.assets->GetRoom(room).entity_flags.sacred_trees).first;
        }
        return at->second;
    }

    // One case of HandleAttack then ProcessDeadEnemies, on both
    void CompareFrame(Release& r, const Case& c, Coverage& coverage, const std::string& what)
    {
        CombatOracle::Machine m(r.rom);
        Load(m, c);
        std::vector<int> rom_revived;
        int rom_gaia = 0;
        m.intercept = [&](m68k::Cpu& cpu) {
            if (cpu.pc == J_RUN_ENEMY_AI_B)
            {
                rom_revived.push_back(static_cast<int>((cpu.a[5] - SPRITES) / SLOT));
                m.Rts(cpu);
                return true;
            }
            if (cpu.pc == r.found.gaia_effect)
            {
                // (CB11) GaiaEffect: the set piece (the quake effect's own check), returned from
                ++rom_gaia;
                m.Rts(cpu);
                return true;
            }
            return false;
        };
        const m68k::Cpu attack = m.Run(r.found.combat.handle_attack);
        const std::vector<uint16_t> attack_sounds = m.sounds;
        m.sounds.clear();
        const m68k::Cpu dead = m.Run(r.found.combat.process_dead_enemies);

        // The engine
        Table t = c.table;
        SpriteList bodies;
        for (int k = 0; k <= c.count; ++k)
        {
            bodies.push_back(FromTable(t, k));
        }
        auto state = MakeNewGame(*r.assets);
        CombatOracle::Machine before(r.rom);
        Load(before, c);
        ToState(before, *state);
        GameRandom random(c.seed);
        Slots slots(t, bodies, *r.program);
        combat::AttackRam ram;
        ram.charged_sword = c.charged;
        ram.gaia_attack_queued = c.gaia_queued;
        ram.room = c.room;
        std::vector<bool> on_screen(bodies.size(), false);
        for (int k = 1; k <= c.count; ++k)
        {
            on_screen[static_cast<std::size_t>(k)] = t.L(k, off::SCREEN_X) != 0;
        }
        ram.on_screen = &on_screen;
        ram.swing_frame = c.swing;
        ram.player_action = t.W(0, off::ACTION);
        ram.player_max_health = c.max_health;
        ram.flags = &state->flags;
        ClearSpriteActions(bodies); // HandleAttack's start (:6-22), the engine's :33 before it
        const combat::AttackOutcome out = combat::HandleAttack(bodies, slots, r.rules, ram, random);
        const HeightmapCells cells = [](int, int) -> uint16_t { return 0; };
        combat::DeathRam death;
        death.state = state.get();
        death.sacred_trees = &TreesOf(r, c.room);
        death.heightmap = &cells;
        death.collision = &r.collision;
        const combat::DeathOutcome deaths = combat::ProcessDeadEnemies(bodies, slots, r.rules, death, random);
        for (int k = 0; k <= c.count; ++k)
        {
            ToTable(bodies[static_cast<std::size_t>(k)], t, k);
        }
        CompareTable(m, t, c.count, what + ": the table");
        CompareState(m, *state, what + ": the state");
        Check(m.Word(CombatOracle::RNG) == random.GetSeed(), what + ": g_RNG ROM " + Hex(m.Word(CombatOracle::RNG)) + ", engine " +
                                                                 Hex(random.GetSeed()));
        CompareSounds(attack_sounds, out.sounds, what + ": HandleAttack");
        // (CB11) The quake: GaiaEffect called or not, the queue's bit taken
        Check(rom_gaia == (out.gaia_effect ? 1 : 0), what + ": GaiaEffect ROM " + std::to_string(rom_gaia) + ", engine " +
                                                         std::to_string(out.gaia_effect));
        Check(m.Byte(CombatOracle::GAIA_ATTACK_QUEUED) == ram.gaia_attack_queued, what + ": g_GaiaAttackQueued");
        if (out.kind == combat::AttackOutcome::Kind::QUAKE)
        {
            ++(c.gaia_queued & 1 ? coverage.statue_quakes : coverage.quakes);
            coverage.quake_hits += static_cast<int>(out.hit.size());
            coverage.quake_kills += static_cast<int>(out.killed.size());
            for (const std::size_t k : out.marked)
            {
                coverage.quake_unseen += !on_screen[k];
            }
            coverage.gaia_effects += out.gaia_effect;
            coverage.quake_room_effects += out.gaia_effect && out.marked.empty();
        }
        CompareSounds(m.sounds, deaths.sounds, what + ": ProcessDeadEnemies");
        Check(rom_revived == slots.revived, what + ": the B routines run");
        if (out.kind == combat::AttackOutcome::Kind::SWEEP)
        {
            for (const int reg : {1, 2, 3, 4, 6, 7})
            {
                Check(static_cast<uint16_t>(attack.d[static_cast<std::size_t>(reg)]) == out.d[static_cast<std::size_t>(reg)],
                      what + ": HandleAttack's d" + std::to_string(reg) + " ROM " + Hex(attack.d[static_cast<std::size_t>(reg)] & 0xFFFF) +
                          ", engine " + Hex(out.d[static_cast<std::size_t>(reg)]));
            }
            ++coverage.sweeps;
            coverage.ended_sweeps += c.end != 0;
            coverage.ended_hits += c.end != 0 ? static_cast<int>(out.hit.size()) : 0;
            coverage.hits += static_cast<int>(out.hit.size());
            coverage.kills += static_cast<int>(out.killed.size());
            coverage.clinks += static_cast<int>(out.clinked.size());
            if (!out.hit.empty() && out.hit.front() < static_cast<std::size_t>(c.count))
            {
                ++coverage.reg_quirks; // a hit with more slots after it, d1 and d2 the script's
            }
            for (const std::size_t k : out.hit)
            {
                const uint8_t graphic = c.table.B(static_cast<int>(k), off::GRAPHIC);
                coverage.ghost_gola += graphic == r.rules.ghost_graphic || graphic == r.rules.gola_graphic;
                coverage.charged += c.charged != 0;
            }
            for (const std::size_t k : out.killed)
            {
                coverage.mummy_rolls += c.table.B(static_cast<int>(k), off::SPRITE_TYPE) == r.rules.revive_type;
            }
        }
        Check(static_cast<uint16_t>(dead.d[7]) == deaths.d7,
              what + ": ProcessDeadEnemies' d7 ROM " + Hex(dead.d[7] & 0xFFFF) + ", engine " + Hex(deaths.d7));
        for (const auto& d : deaths.deaths)
        {
            ++coverage.deaths[d.kind];
        }
        coverage.ended_deaths += c.end != 0 ? static_cast<int>(deaths.deaths.size()) : 0;
        coverage.revives += static_cast<int>(slots.revived.size());
        const uint16_t natural = static_cast<uint16_t>(14 - c.count);
        coverage.d7_quirks += !deaths.deaths.empty() && deaths.d7 != natural && deaths.d7 != 0xFFFF;
    }

    // (CB11) RunQuakeEffect (InitQuakeDebris, QuakeScreenShake, UpdateQuakeDebris, CheckQuakeDone)
    // after a LoadSprites that filled used entries from 16, against combat::QuakeDebris: each frame's
    // sprite table entries from 16 (but the link bytes), the planes' scroll and g_RNG at the VBlank
    // wait (j_FlushDMACopyQueue: the interrupt's addq.w #1,(g_RNG).l, then back), the frames, the
    // debris drawn
    void CompareQuake(Release& r, std::size_t used, uint16_t seed, Coverage& coverage, const std::string& what)
    {
        constexpr std::size_t ENTRIES = 64; // 16-79
        CombatOracle::Machine m(r.rom);
        m.max_steps = 20000000;
        Rng fill(seed);
        std::vector<std::array<uint16_t, 4>> table(ENTRIES, std::array<uint16_t, 4>{});
        for (std::size_t i = 0; i < used && i < ENTRIES; ++i)
        {
            // An entry LoadSprites made: any Y but 0, any size, tile and X
            table[i] = {static_cast<uint16_t>(1 + Pick(fill, 0xFFFF)), static_cast<uint16_t>(Pick(fill, 0x10000)),
                        static_cast<uint16_t>(Pick(fill, 0x10000)), static_cast<uint16_t>(Pick(fill, 0x10000))};
        }
        for (std::size_t i = 0; i < ENTRIES; ++i)
        {
            for (std::size_t w = 0; w < 4; ++w)
            {
                m.SetWord(r.found.vdp_entry16 + static_cast<uint32_t>(i * 8 + w * 2), table[i][w]);
            }
            table[i][1] &= 0xFF00; // (its link byte not compared)
        }
        const uint16_t vsram[2] = {static_cast<uint16_t>(Pick(fill, 0x10000)), static_cast<uint16_t>(Pick(fill, 0x10000))};
        m.SetWord(r.found.vsram, vsram[0]);
        m.SetWord(r.found.vsram + 2, vsram[1]);
        m.SetWord(CombatOracle::RNG, seed);
        struct Frame
        {
            std::vector<std::array<uint16_t, 4>> entries;
            uint16_t vsram[2];
            uint16_t rng;
        };
        std::vector<Frame> frames;
        m.intercept = [&](m68k::Cpu& cpu) {
            if (cpu.pc == r.found.flush)
            {
                Frame f;
                for (std::size_t i = 0; i < ENTRIES; ++i)
                {
                    const uint32_t at = r.found.vdp_entry16 + static_cast<uint32_t>(i * 8);
                    // (the link byte, $3, not compared: the engine draws the pieces in its order)
                    f.entries.push_back({m.Word(at), static_cast<uint16_t>(m.Byte(at + 2) << 8), m.Word(at + 4), m.Word(at + 6)});
                }
                f.vsram[0] = m.Word(r.found.vsram);
                f.vsram[1] = m.Word(r.found.vsram + 2);
                m.SetWord(CombatOracle::RNG, static_cast<uint16_t>(m.Word(CombatOracle::RNG) + 1)); // the VBlank's
                f.rng = m.Word(CombatOracle::RNG);
                frames.push_back(std::move(f));
                m.Rts(cpu);
                return true;
            }
            if (cpu.pc == r.found.queue_vsram)
            {
                m.Rts(cpu);
                return true;
            }
            return false;
        };
        m.Run(r.found.run_quake);

        // The engine
        GameRandom random(seed);
        combat::QuakeDebris debris;
        std::size_t n = 0;
        bool same = true;
        if (debris.Start(used, r.quake, random))
        {
            ++coverage.quake_runs;
            Check(debris.GetFirstEntry() == combat::QuakeDebris::FIRST_ENTRY + used, what + ": the first debris entry");
            do
            {
                debris.Frame(r.quake, random);
                random.OnVBlank();
                if (n >= frames.size())
                {
                    same = false;
                    break;
                }
                const Frame& f = frames[n];
                std::vector<std::array<uint16_t, 4>> expect = table;
                const auto& pieces = debris.GetPieces();
                for (std::size_t p = 0; p < pieces.size(); ++p)
                {
                    const std::size_t at = debris.GetFirstEntry() - combat::QuakeDebris::FIRST_ENTRY + p;
                    if (at < ENTRIES)
                    {
                        expect[at] = {pieces[p].y, static_cast<uint16_t>(pieces[p].size << 8), pieces[p].tile, pieces[p].x};
                    }
                }
                if (f.entries != expect || f.rng != random.GetSeed() || f.vsram[0] != static_cast<uint16_t>(vsram[0] + debris.GetShake()) ||
                    f.vsram[1] != static_cast<uint16_t>(vsram[1] + debris.GetShake()))
                {
                    Check(false, what + ": frame " + std::to_string(n) + " (entries, scroll or g_RNG " + Hex(f.rng) + " vs " +
                                     Hex(random.GetSeed()) + ")");
                    return;
                }
                ++n;
            } while (!debris.Done());
        }
        else
        {
            ++coverage.quake_full;
        }
        coverage.quake_frames += static_cast<int>(n);
        Check(same && n == frames.size(), what + ": frames ROM " + std::to_string(frames.size()) + ", engine " + std::to_string(n));
        Check(m.Word(CombatOracle::RNG) == random.GetSeed(), what + ": g_RNG after the quake");
    }

    // A thrown object (slot object) stopped by slot struck
    void CompareThrown(Release& r, const Case& c, int object, int struck, Coverage& coverage, const std::string& what)
    {
        CombatOracle::Machine m(r.rom);
        Load(m, c);
        bool ended = false;
        m.intercept = [&](m68k::Cpu& cpu) {
            if (cpu.pc == r.found.thrown_hit_end)
            {
                ended = true;
                m.Rts(cpu); // the run's own return: the sentinel
                return true;
            }
            return false;
        };
        std::array<uint32_t, 8> a{};
        a[5] = SPRITES + static_cast<uint32_t>(object) * SLOT;
        a[0] = SPRITES + static_cast<uint32_t>(struck) * SLOT;
        // The gates before _toHitEnemy (hostile, not hurt, not invincible, not permanent): the
        // ROM's run starts after them, so only where they pass
        const SpriteBody target = FromTable(c.table, struck);
        const bool gates = (target.interact & 0x82) == 0x80 && !(target.combat_flags & 0x01) && !(target.drop_chance == 1 && target.gold == 0);
        if (gates)
        {
            m.Run(r.found.thrown_hit, {}, a);
        }
        Table t = c.table;
        SpriteList bodies;
        for (int k = 0; k <= c.count; ++k)
        {
            bodies.push_back(FromTable(t, k));
        }
        GameRandom random(c.seed);
        Slots slots(t, bodies, *r.program);
        std::vector<uint8_t> sounds;
        const bool hit = combat::ThrownObjectHit(bodies, static_cast<std::size_t>(object), static_cast<std::size_t>(struck), slots, r.rules,
                                                 c.charged, c.max_health, random, sounds);
        Check(hit == gates, what + ": struck as the gates say");
        Check(!gates || ended, what + ": the ROM's hit ran to its end");
        for (int k = 0; k <= c.count; ++k)
        {
            ToTable(bodies[static_cast<std::size_t>(k)], t, k);
        }
        CompareTable(m, t, c.count, what + ": the table");
        Check(m.Word(CombatOracle::RNG) == random.GetSeed(), what + ": g_RNG");
        CompareSounds(m.sounds, sounds, what);
        if (hit)
        {
            ++coverage.thrown_hits;
            coverage.thrown_kills += (bodies[static_cast<std::size_t>(struck)].combat_flags & 0x04) != 0 &&
                                     !(c.table.B(struck, off::COMBAT) & 0x04);
            coverage.thrown_toggles += struck < object;
        }
    }

    // EB_Loot for slot self
    void CompareLoot(Release& r, const Case& c, int self, Coverage& coverage, const std::string& what)
    {
        CombatOracle::Machine m(r.rom);
        Load(m, c);
        std::vector<std::pair<uint32_t, uint16_t>> calls; // target, d0
        const uint32_t offscreen = r.found.loot_calls.back();
        m.intercept = [&](m68k::Cpu& cpu) {
            // At EB_Loot's own level (its frame): a jsr or bsr out of it, but MoveSpriteOffscreen
            if (cpu.pc >= r.found.loot && cpu.pc < r.found.loot_end && cpu.a[7] == 0xFFFE00 - 4)
            {
                const uint16_t word = m.Word(cpu.pc);
                if (word == 0x4EB9 && CombatOracle::Long(r.rom, cpu.pc + 2) != offscreen)
                {
                    calls.emplace_back(CombatOracle::Long(r.rom, cpu.pc + 2), static_cast<uint16_t>(cpu.d[0]));
                    cpu.pc += 6;
                    return true;
                }
                if (word == 0x6100)
                {
                    calls.emplace_back(cpu.pc, static_cast<uint16_t>(cpu.d[0]));
                    cpu.pc += 4;
                    return true;
                }
            }
            return false;
        };
        std::array<uint32_t, 8> a{};
        a[5] = SPRITES + static_cast<uint32_t>(self) * SLOT;
        m.Run(r.found.loot, {}, a);
        Table t = c.table;
        SpriteList bodies;
        for (int k = 0; k <= c.count; ++k)
        {
            bodies.push_back(FromTable(t, k));
        }
        const bool dirty = (c.table.B(self, off::ANIM_CTRL) & 0x80) != 0;
        const combat::LootOutcome out = combat::EbLoot(bodies, static_cast<std::size_t>(self), dirty, r.rules);
        using Kind = combat::LootOutcome::Kind;
        if (out.kind == Kind::ITEM_PLAYER)
        {
            MoveSpriteOffscreen(bodies[static_cast<std::size_t>(self)]); // after the text (the handler's)
        }
        for (int k = 0; k <= c.count; ++k)
        {
            ToTable(bodies[static_cast<std::size_t>(k)], t, k);
        }
        CompareTable(m, t, c.count, what + ": the table");
        CompareSounds(m.sounds, out.sounds, what);
        // The calls: AddGold (d0 the gold) for the player's gold; GetItemQtyAndMaxQty and GetItem
        // (d0 the item), then the text's (FlushDMACopyQueue, SetUpTextbox, [GetItemFoundString with
        // its index in d0,] PrintString with the string in d0, SetUpTextDisplay) for their item
        const std::vector<uint32_t>& f = r.found.loot_calls;
        const bool article = f.size() == 9;
        if (out.kind == Kind::GOLD_PLAYER)
        {
            Check(calls == std::vector<std::pair<uint32_t, uint16_t>>{{f[f.size() - 2], out.gold}}, what + ": AddGold");
        }
        else if (out.kind == Kind::ITEM_PLAYER)
        {
            const std::size_t text = article ? 5 : 4;
            Check(calls.size() == 2 + text, what + ": GetItem and the text's calls");
            if (calls.size() == 2 + text)
            {
                for (std::size_t i = 0; i < calls.size(); ++i)
                {
                    Check(calls[i].first == f[i], what + ": call " + std::to_string(i));
                }
                Check(calls[0].second == out.item && calls[1].second == out.item, what + ": GetItem's item");
                if (article)
                {
                    Check(r.rules.found_article && calls[4].second == *r.rules.found_article, what + ": GetItemFoundString's index");
                }
                else
                {
                    Check(r.rules.found && calls[4].second == *r.rules.found, what + ": the found string");
                }
            }
        }
        else
        {
            Check(calls.empty(), what + ": no calls out");
        }
        ++coverage.loots[out.kind];
    }

    void CheckRelease(const std::string& archive, const std::string& rom_path, int cases)
    {
        current = rom_path;
        Release r;
        r.rom = CombatOracle::LoadRom(rom_path);
        r.found = FindAll(r.rom);
        r.assets = OpenAssetSource(archive);
        r.rules = combat::MakeEnemyDamageRules(r.assets->GetCombatRules(), r.assets->GetActionRules());
        r.collision = MakeCollisionRules(r.assets->GetPhysicsRules());
        r.quake = combat::MakeQuakeRules(r.assets->GetCombatRules());
        if (!r.assets->GetBehaviours())
        {
            throw std::runtime_error("the archive has no behaviours");
        }
        r.program = &r.assets->GetBehaviours()->program;
        // The archive's program is the ROM's table
        bool same = r.program->GetSize() > 0;
        for (uint32_t i = 0; same && i < r.program->GetSize() && i < 0x4000; ++i)
        {
            same = r.program->GetByte(i) == r.rom.at(BEHAVIOUR_TABLE + i);
        }
        Check(same, "the archive's behaviour program is SpriteBehaviourTable's bytes");
        // Room 362 has four sacred trees
        r.tree_room = 362;
        Check(TreesOf(r, r.tree_room).size() == 4, "room 362's four sacred tree flags");
        Coverage coverage;
        const int before = failures;
        const Inventory inventory = MakeNewGame(*r.assets)->inventory;
        Rng rng(0xC0B7);
        for (int n = 0; n < cases; ++n)
        {
            Case c = RandomCase(rng, r.rules, r.tree_room, inventory);
            const std::string what = "case " + std::to_string(n);
            CompareFrame(r, c, coverage, what);
            if (n % 4 == 0)
            {
                const int object = 1 + static_cast<int>(Pick(rng, static_cast<uint32_t>(c.count)));
                int struck = 1 + static_cast<int>(Pick(rng, static_cast<uint32_t>(c.count)));
                if (struck == object)
                {
                    struck = object == c.count ? 0 : object + 1;
                }
                // (Not a slot at or past the run-time end: no walk reaches them)
                if (struck != 0 && (c.end == 0 || (object < c.end && struck < c.end)))
                {
                    CompareThrown(r, c, object, struck, coverage, what + " (thrown " + std::to_string(object) + " at " +
                                                                      std::to_string(struck) + ")");
                }
            }
            if (n % 2 == 0)
            {
                // A drop next to the player or a hostile, its timer anywhere
                Case l = c;
                const int self = 1 + static_cast<int>(Pick(rng, static_cast<uint32_t>(l.count)));
                Table& t = l.table;
                const int near = static_cast<int>(Pick(rng, static_cast<uint32_t>(l.count + 1)));
                if (near != self && Pick(rng, 3) != 0)
                {
                    t.SW(self, off::CENTRE_X, static_cast<uint16_t>(t.W(near, off::CENTRE_X) + Pick(rng, 0x30) - 0x18));
                    t.SW(self, off::CENTRE_Y, static_cast<uint16_t>(t.W(near, off::CENTRE_Y) + Pick(rng, 0x30) - 0x18));
                    t.SW(self, off::Z, static_cast<uint16_t>(t.W(near, off::Z) + Pick(rng, 0x20) - 0x10));
                    t.SW(self, off::Z_END, static_cast<uint16_t>(t.W(self, off::Z) + 0x0F));
                }
                t.SB(self, off::ANIM_CTRL, static_cast<uint8_t>(Pick(rng, 8) == 0 ? t.B(self, off::ANIM_CTRL) | 0x80 : t.B(self, off::ANIM_CTRL) & 0x7F));
                const uint16_t timers[] = {0, 0xEF, 0xF0, 0xF3, 0x167, 0x168, 0x169, 0x1A3, 0x1A4, 0x1A5};
                t.SW(self, off::HEALTH, Pick(rng, 2) ? timers[Pick(rng, 10)] : static_cast<uint16_t>(Pick(rng, 0x200)));
                t.SB(self, off::GOLD, static_cast<uint8_t>(Pick(rng, 2) ? 0 : Pick(rng, 256)));
                t.SB(self, off::ITEM_DROP, static_cast<uint8_t>(1 + Pick(rng, 0x3F))); // (no EkeEke: its HUD)
                // (A drop before the run-time end: UpdateEntities stops at it)
                if (l.end == 0 || self < l.end)
                {
                    coverage.ended_loots += l.end != 0;
                    CompareLoot(r, l, self, coverage, what + " (loot " + std::to_string(self) + ")");
                }
            }
        }
        // (CB11) RunQuakeEffect after every count of used entries (and past the table's: none free),
        // and random seeds
        for (std::size_t used = 0; used <= 66; ++used)
        {
            for (int k = 0; k < (cases >= 2000 ? 3 : 1); ++k)
            {
                CompareQuake(r, used, static_cast<uint16_t>(Pick(rng, 0x10000)), coverage, "quake after " + std::to_string(used) + " entries");
            }
        }
        Check(coverage.quakes > 0 && coverage.statue_quakes > 0 && coverage.quake_hits > 0 && coverage.quake_kills > 0 &&
                  coverage.quake_unseen > 0 && coverage.gaia_effects > 0 && coverage.quake_room_effects > 0,
              "the quake pass's outcomes");
        Check(coverage.quake_runs > 0 && coverage.quake_full > 0, "RunQuakeEffect's runs");
        // A thrown object from either side, a hit and a kill; the sweep's kinds
        using DK = combat::DeathOutcome::Kind;
        using LK = combat::LootOutcome::Kind;
        Check(coverage.hits > 0 && coverage.kills > 0 && coverage.clinks > 0 && coverage.reg_quirks > 0, "the sweep's outcomes");
        Check(coverage.mummy_rolls > 0 && coverage.ghost_gola > 0 && coverage.charged > 0, "Mummy 3, the ghost and Gola, the boosts");
        for (const DK kind : {DK::SCRIPTED, DK::TREE_CUT, DK::RESPAWN, DK::ITEM_BOX, DK::MONEYBAG, DK::HIDDEN, DK::REVIVING, DK::REVIVED})
        {
            Check(coverage.deaths[kind] > 0, "death kind " + std::to_string(static_cast<int>(kind)) + " reached");
        }
        Check(coverage.d7_quirks > 0, "ProcessDeadEnemies' d7 left by a death");
        Check(coverage.ended_sweeps > 0 && coverage.ended_hits > 0 && coverage.ended_deaths > 0 && coverage.ended_loots > 0,
              "the walks with the list ended at run time");
        Check(coverage.thrown_hits > 0 && coverage.thrown_kills > 0 && coverage.thrown_toggles > 0, "the thrown hits");
        for (const LK kind : {LK::WAIT, LK::TICK, LK::EXPIRED, LK::GOLD_PLAYER, LK::GOLD_ENEMY, LK::ITEM_PLAYER, LK::ITEM_ENEMY})
        {
            Check(coverage.loots[kind] > 0, "loot kind " + std::to_string(static_cast<int>(kind)) + " reached");
        }
        std::printf("%s: HandleAttack %s, ProcessDeadEnemies %s, _toHitEnemy %s, EB_Loot %s; %d cases: %d sweeps (%d hits, %d kills, "
                    "%d clinks, %d with the scripts' registers after), quakes %d/%d (sword, statue: %d hits, %d kills, %d marked off the window, "
                    "%d GaiaEffects, %d by the room alone), RunQuakeEffect %d runs (%d with no free entry, %d frames), deaths %d/%d/%d/%d/%d/%d/%d/%d (scripted, tree, respawn, box, "
                    "bag, hidden, reviving, revived), %d d7 left by a death; %d thrown hits (%d kills, %d toggles); loot %d/%d/%d/%d/%d/%d/%d; "
                    "the list ended at run time: %d sweeps (%d hits, %d deaths), %d loots%s\n",
                    rom_path.c_str(), Hex(r.found.combat.handle_attack).c_str(), Hex(r.found.combat.process_dead_enemies).c_str(),
                    Hex(r.found.thrown_hit).c_str(), Hex(r.found.loot).c_str(), cases, coverage.sweeps, coverage.hits, coverage.kills,
                    coverage.clinks, coverage.reg_quirks, coverage.quakes, coverage.statue_quakes, coverage.quake_hits,
                    coverage.quake_kills, coverage.quake_unseen, coverage.gaia_effects, coverage.quake_room_effects, coverage.quake_runs,
                    coverage.quake_full, coverage.quake_frames, coverage.deaths[DK::SCRIPTED], coverage.deaths[DK::TREE_CUT],
                    coverage.deaths[DK::RESPAWN], coverage.deaths[DK::ITEM_BOX], coverage.deaths[DK::MONEYBAG], coverage.deaths[DK::HIDDEN],
                    coverage.deaths[DK::REVIVING], coverage.deaths[DK::REVIVED], coverage.d7_quirks, coverage.thrown_hits,
                    coverage.thrown_kills, coverage.thrown_toggles, coverage.loots[LK::WAIT], coverage.loots[LK::TICK],
                    coverage.loots[LK::EXPIRED], coverage.loots[LK::GOLD_PLAYER], coverage.loots[LK::GOLD_ENEMY],
                    coverage.loots[LK::ITEM_PLAYER], coverage.loots[LK::ITEM_ENEMY], coverage.ended_sweeps, coverage.ended_hits,
                    coverage.ended_deaths, coverage.ended_loots, failures == before ? "" : " FAILED");
    }
}

int main(int argc, char** argv)
{
    int cases = 20000;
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
        std::printf("usage: enemy_damage_oracle_test [--cases N] ARCHIVE.zip ROM.bin [ARCHIVE.zip ROM.bin]...\n");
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
