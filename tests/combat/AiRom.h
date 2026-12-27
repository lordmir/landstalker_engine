// tests/combat/AiRom.h: the enemy AI bank's own code run on the 68000 interpreter (conditions/m68k/Cpu.h)
// for one sprite, from the game's own entries: DispatchEnemyAI with d1 = 0 (RunEnemyAI's A routine,
// enemyaidispatch.asm, after its parked check) and RunEnemyAI_B (the behaviour command $2B's B
// routine, then its OnTick). The routines' RAM is a Memory's: the sprite table, g_RNG, the player's
// hurt timer and pending hit, and the scratch words; OnTick and LoadSpriteBehaviour (the thunks
// j_j_OnTick and j_j_LoadSpriteBehaviour) call back into it, so the caller's own behaviour
// interpreter runs there (the reference model's, an oracle's stub). A callback may run the AI again
// (OnTick reaching $2B): each run has its own CPU, its stack below the caller's.
//
// The addresses are the disassembly's, the same in all six releases (the AI bank $1A4400-$1AF800 is
// byte-identical: liblandstalker's shape check); Runner checks the entries' code. Header-only.
#pragma once

#include "conditions/m68k/Cpu.h"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace ai_rom
{
    constexpr uint32_t DISPATCH_ENEMY_AI = 0x1A83F0; // enemyaidispatch.asm: move.w Dialogue(a5),d0
    constexpr uint32_t RUN_ENEMY_AI_B = 0x1A86D6;    // move.w #4,d1; bsr DispatchEnemyAI; bra j_j_OnTick
    constexpr uint32_t ENEMY_TABLE = 0x1A8418;       // dc.w SPR_ORC1, ..., $FFFF
    constexpr uint32_t ENEMY_AI_HANDLERS = 0x1A84A6; // bra.w EnemyAI_Orc1_A; bra.w EnemyAI_Orc1_B; ...
    constexpr uint32_t J_J_ON_TICK = 0x1A8ADA;
    constexpr uint32_t J_J_LOAD_BEHAVIOUR = 0x1A8AE0;
    // (CB9) The ambushers' and drainers' calls out of the bank, each a Memory callback: the thunks
    // j_ValidateSpritePosition (gravity.asm's, the carry), j_j_RemoveHealth, j_j_AddStatusEffect and
    // j_j_PlayerDeath; g_PlayerAnimation, which the drains test; and trap #0's sounds (dc.w id)
    constexpr uint32_t J_VALIDATE_POSITION = 0x0003BC;
    constexpr uint32_t J_J_REMOVE_HEALTH = 0x1A8ACE;
    constexpr uint32_t J_J_ADD_STATUS_EFFECT = 0x1A8AD4;
    constexpr uint32_t J_J_PLAYER_DEATH = 0x1A8AEC;
    constexpr uint32_t PLAYER_ANIMATION = 0xFF1145; // g_PlayerAnimation
    constexpr uint16_t TRAP_0 = 0x4E40;
    // (CB9, shared with CB10) j_j_CalcSpriteHitbox (CalcSpriteHitbox on a1: the heightmap's), and
    // RunEnemyAI itself (its parked branch: cmpi.b #$7F,X(a5); beq CheckRespawnGhost)
    constexpr uint32_t J_J_CALC_HITBOX = 0x1A8AE6;
    constexpr uint32_t RUN_ENEMY_AI = 0x1A83E6;
    // (CB10) The casters' calls: the thunks j_InitSpawnedSprite (SpawnSmallProjectile's, after
    // FindFreeSpriteSlot, which runs as the ROM has it) and j_LoadMagicSwordEffect, and the bank's
    // own LoadProjectilePalette (CRAM): each a Memory callback. SpawnSmallProjectile and
    // TeleportBesidePlayer themselves run as the ROM has them.
    constexpr uint32_t J_INIT_SPAWNED_SPRITE = 0x0103B8;
    constexpr uint32_t J_LOAD_SWORD_EFFECT = 0x000488;
    constexpr uint32_t LOAD_PROJECTILE_PALETTE = 0x1AC3F4;
    // (CB12B) The bosses' calls: j_PlaybackInput (the stun), j_DoTileSwap, the bank's own LoadPal3Low
    // (CRAM and the palettes in RAM): each a Memory callback; ScreenShake runs as the ROM has it (a
    // callback at its entry, for the log), its j_QueueVSRAMUpdate a no-op and its
    // j_FlushDMACopyQueue the VBlank it waits for (g_RNG's addq.w #1, Memory::VBlank), on
    // g_VSRAMData's words (the runner's own); the VDP's ports (Gola's CRAM writes: a control long
    // $C000xxxx sets the CRAM address, each data word written there, the address on by 2); and
    // g_ControllerPlayback's word (Memory::Playback)
    constexpr uint32_t J_PLAYBACK_INPUT = 0x010318;
    constexpr uint32_t J_DO_TILE_SWAP = 0x00040A;
    constexpr uint32_t J_FLUSH_DMA_COPY_QUEUE = 0x0002A8;
    constexpr uint32_t J_QUEUE_VSRAM_UPDATE = 0x0002DE;
    constexpr uint32_t SCREEN_SHAKE = 0x1AEE66;
    constexpr uint32_t LOAD_PAL3_LOW = 0x1AF586;
    constexpr uint32_t VSRAM_DATA = 0xFF0500;        // g_VSRAMData: plane A's and B's words
    constexpr uint32_t CONTROLLER_PLAYBACK = 0xFF12DE; // g_ControllerPlayback
    constexpr uint32_t VDP_DATA = 0xC00000;
    constexpr uint32_t VDP_CTRL = 0xC00004;
    constexpr uint32_t SPRITES = 0xFF5400;           // Player_X: the sprite table, $80 a sprite
    constexpr uint32_t SPRITE_TABLE_BYTES = 17 * 0x80;
    constexpr uint32_t RNG = 0xFF0FAA;               // g_RNG
    constexpr uint32_t HURT_TIMER = 0xFF1142;        // g_PlayerHurtTimer
    constexpr uint32_t PENDING_HIT = 0xFF1143;       // g_PlayerPendingHit
    constexpr uint32_t SCRATCH = 0xFF1800;           // g_Scratch1800, g_Scratch1804
    constexpr uint32_t STACK_BASE = 0xFFF000;        // the runs' stacks, up to $FFFF00
    constexpr uint32_t STACK_TOP = 0xFFFF00;
    constexpr uint32_t SENTINEL = 0xF00000;          // the return address no code has
    constexpr uint64_t MAX_STEPS = 200000;           // a run past this is a hang

    // What the routines run on
    class Memory
    {
    public:
        virtual ~Memory() = default;
        // The sprite table's byte at offset (from Player_X)
        virtual uint8_t& Sprite(uint32_t offset) = 0;
        virtual uint16_t& Rng() = 0;
        virtual uint8_t& HurtTimer() = 0;
        virtual uint8_t& PendingHit() = 0;
        // The thunks, for the sprite at a5 (its offset in the table)
        virtual void OnTick(uint32_t a5) = 0;
        virtual void LoadBehaviour(uint32_t a5) = 0;
        // g_PlayerPendingHit was written (TryHitPlayer's hit), by the sprite at a5
        virtual void PendingHitWritten(uint32_t /*a5*/) {}
        // (CB9) g_PlayerAnimation; ValidateSpritePosition for the sprite at a5 (whether valid: the
        // carry clear); RemoveHealth of amount (d0.w) on the sprite at a5 (the player's, a drain's
        // lea Player_X,a5); AddStatusEffect of g_PlayerStatus' bit (d0); PlayerDeath; trap #0's sound.
        // A routine that reaches one a Memory hasn't throws.
        virtual uint8_t& PlayerAnimation() { throw std::runtime_error("the AI reads g_PlayerAnimation, which this oracle doesn't map"); }
        virtual bool ValidatePosition(uint32_t /*a5*/) { throw std::runtime_error("the AI calls ValidateSpritePosition"); }
        virtual void RemoveHealth(uint32_t /*a5*/, uint16_t /*amount*/) { throw std::runtime_error("the AI calls RemoveHealth"); }
        virtual void AddStatusEffect(uint8_t /*bit*/) { throw std::runtime_error("the AI calls AddStatusEffect"); }
        virtual void PlayerDeath() { throw std::runtime_error("the AI calls PlayerDeath"); }
        virtual void Sound(uint16_t /*id*/) {}
        // CalcSpriteHitbox for the sprite at a1 (its offset in the table)
        virtual void CalcHitbox(uint32_t /*a1*/) { throw std::runtime_error("the AI calls CalcSpriteHitbox"); }
        // (CB10) InitSpawnedSprite for the slot at a1 as sprite type d2; LoadMagicSwordEffect of
        // item d0 into VRAM at a2; LoadProjectilePalette's entry d0 (1-based)
        virtual void InitSpawned(uint32_t /*a1*/, uint8_t /*type*/) { throw std::runtime_error("the AI calls InitSpawnedSprite"); }
        virtual void LoadSwordEffect(uint32_t /*a2*/, uint8_t /*item*/) { throw std::runtime_error("the AI calls LoadMagicSwordEffect"); }
        virtual void LoadProjectilePalette(uint8_t /*entry*/) { throw std::runtime_error("the AI calls LoadProjectilePalette"); }
        // (CB12B) ScreenShake's entry; a VBlank it waits for (FlushDMACopyQueue: g_RNG's step is the
        // runner's); PlaybackInput of sequence d0; DoTileSwap of swap d0; LoadPal3Low; a word written
        // to CRAM (its entry: the address / 2); g_ControllerPlayback's bytes
        virtual void ScreenShake() { throw std::runtime_error("the AI calls ScreenShake"); }
        virtual void PlaybackInput(uint8_t /*sequence*/) { throw std::runtime_error("the AI calls PlaybackInput"); }
        virtual void TileSwap(uint8_t /*swap*/) { throw std::runtime_error("the AI calls DoTileSwap"); }
        virtual void LoadPal3Low() { throw std::runtime_error("the AI calls LoadPal3Low"); }
        virtual void WriteCram(uint8_t /*entry*/, uint16_t /*colour*/) { throw std::runtime_error("the AI writes CRAM"); }
        virtual uint8_t& Playback(int /*byte*/) { throw std::runtime_error("the AI reads g_ControllerPlayback, which this oracle doesn't map"); }
    };

    class Runner
    {
    public:
        explicit Runner(const std::vector<uint8_t>& rom) : rom(rom), program(rom)
        {
            // The entries, as the disassembly has them
            const auto word = [&](uint32_t at) { return static_cast<uint16_t>(rom.at(at) << 8 | rom.at(at + 1)); };
            if (word(DISPATCH_ENEMY_AI) != 0x302D || word(RUN_ENEMY_AI_B) != 0x323C || word(ENEMY_AI_HANDLERS) != 0x6000 ||
                word(J_J_ON_TICK) != 0x4EF9 || word(J_J_LOAD_BEHAVIOUR) != 0x4EF9 ||
                // (CB10) j_InitSpawnedSprite, j_LoadMagicSwordEffect (jmp), LoadProjectilePalette (subq.b #1,d0)
                word(J_INIT_SPAWNED_SPRITE) != 0x4EF9 || word(J_LOAD_SWORD_EFFECT) != 0x4EF9 || word(LOAD_PROJECTILE_PALETTE) != 0x5300)
            {
                throw std::runtime_error("the ROM's enemy AI dispatch isn't the disassembly's");
            }
        }

        // The types in EnemyTable, in order (each one's position names its pair of routines)
        std::vector<uint16_t> Types() const
        {
            std::vector<uint16_t> types;
            for (uint32_t at = ENEMY_TABLE;; at += 2)
            {
                const uint16_t type = static_cast<uint16_t>(rom.at(at) << 8 | rom.at(at + 1));
                if (type == 0xFFFF)
                {
                    return types;
                }
                types.push_back(type);
            }
        }

        // Registers the entry finds besides those the dispatch sets (a test's scramble): d2-d7, a1-a4, a6
        std::array<uint32_t, 8> d_in{};
        std::array<uint32_t, 8> a_in{};

        // RunEnemyAI's A routine (DispatchEnemyAI, d1 = 0) for the sprite at a5
        void RunA(Memory& memory, uint32_t a5) { Run(memory, a5, DISPATCH_ENEMY_AI, true); }
        // RunEnemyAI_B (EB_RunSpecialAI's jmp) for the sprite at a5
        void RunB(Memory& memory, uint32_t a5) { Run(memory, a5, RUN_ENEMY_AI_B, false); }
        // (CB9) RunEnemyAI for the sprite at a5: a parked one's CheckRespawnGhost, else its A routine
        void RunEnemyAi(Memory& memory, uint32_t a5) { Run(memory, a5, RUN_ENEMY_AI, false); }
        // The instructions the last outermost run took
        uint64_t Steps() const { return steps; }

    private:
        class Bus : public m68k::Bus
        {
        public:
            Bus(Runner& runner, Memory& memory, uint32_t a5) : runner(runner), memory(memory), a5(a5) {}
            uint32_t Read(uint32_t address, int size) override
            {
                uint32_t value = 0;
                for (int i = 0; i < size; ++i)
                {
                    value = value << 8 | Byte(address + static_cast<uint32_t>(i), false);
                }
                return value;
            }
            void Write(uint32_t address, int size, uint32_t value) override
            {
                // (CB12B) The VDP's ports: a CRAM write command, then its words
                if ((address & 0xFFFFFF) == VDP_CTRL && size == 4)
                {
                    if ((value & 0xC000FFFFu) != 0xC0000000u || (value & 0x3FFF0000u) >= 0x00800000u)
                    {
                        throw std::runtime_error("the AI writes VDP command " + Hex(value) + ", not a CRAM write");
                    }
                    cram = static_cast<int>((value >> 16) & 0x7F);
                    return;
                }
                if ((address & 0xFFFFFF) == VDP_DATA && size == 2)
                {
                    if (cram < 0 || cram >= 0x80)
                    {
                        throw std::runtime_error("the AI writes the VDP's data port with no CRAM address set");
                    }
                    memory.WriteCram(static_cast<uint8_t>(cram / 2), static_cast<uint16_t>(value));
                    cram += 2;
                    return;
                }
                for (int i = 0; i < size; ++i)
                {
                    Byte(address + static_cast<uint32_t>(i), true) = static_cast<uint8_t>(value >> (8 * (size - 1 - i)));
                }
                if (address <= PENDING_HIT && PENDING_HIT < address + static_cast<uint32_t>(size))
                {
                    memory.PendingHitWritten(a5);
                }
            }

        private:
            uint8_t& Byte(uint32_t address, bool write)
            {
                address &= 0xFFFFFF;
                if (address < runner.rom.size())
                {
                    if (write)
                    {
                        throw std::runtime_error("the AI writes the ROM at " + Hex(address));
                    }
                    rom_byte = runner.rom[address];
                    return rom_byte;
                }
                if (address >= SPRITES && address < SPRITES + SPRITE_TABLE_BYTES)
                {
                    return memory.Sprite(address - SPRITES);
                }
                if (address == RNG || address == RNG + 1)
                {
                    // The word's big-endian bytes, taken at the instruction's first access to it and
                    // put back after it (Settle)
                    if (!rng_dirty)
                    {
                        const uint16_t rng = memory.Rng();
                        rng_bytes[0] = static_cast<uint8_t>(rng >> 8);
                        rng_bytes[1] = static_cast<uint8_t>(rng);
                        rng_dirty = true;
                    }
                    return rng_bytes[address - RNG];
                }
                if (address == HURT_TIMER)
                {
                    return memory.HurtTimer();
                }
                if (address == PENDING_HIT)
                {
                    return memory.PendingHit();
                }
                if (address == PLAYER_ANIMATION)
                {
                    return memory.PlayerAnimation();
                }
                if (address >= SCRATCH && address < SCRATCH + runner.scratch.size())
                {
                    return runner.scratch[address - SCRATCH];
                }
                // (CB12B)
                if (address >= VSRAM_DATA && address < VSRAM_DATA + runner.vsram.size())
                {
                    return runner.vsram[address - VSRAM_DATA];
                }
                if (address == CONTROLLER_PLAYBACK || address == CONTROLLER_PLAYBACK + 1)
                {
                    return memory.Playback(static_cast<int>(address - CONTROLLER_PLAYBACK));
                }
                if (address >= STACK_BASE && address < STACK_TOP + 0x100)
                {
                    return runner.stack[address - STACK_BASE];
                }
                throw std::runtime_error("the AI reaches " + Hex(address) + ", which this oracle doesn't map");
            }

        public:
            // g_RNG's bytes written back into the word (after each instruction)
            void Settle()
            {
                if (rng_dirty)
                {
                    memory.Rng() = static_cast<uint16_t>(rng_bytes[0] << 8 | rng_bytes[1]);
                    rng_dirty = false;
                }
            }

        private:
            Runner& runner;
            Memory& memory;
            uint32_t a5;
            uint8_t rom_byte = 0;
            std::array<uint8_t, 2> rng_bytes{};
            bool rng_dirty = false;
            int cram = -1; // (CB12B) the CRAM address a VDP command set
        };

        static std::string Hex(uint32_t value)
        {
            char text[16];
            std::snprintf(text, sizeof(text), "$%06X", static_cast<unsigned>(value));
            return text;
        }

        void Run(Memory& memory, uint32_t a5, uint32_t entry, bool a_routine)
        {
            Bus bus(*this, memory, a5);
            m68k::Cpu cpu(program, bus);
            cpu.d = d_in;
            cpu.a = a_in;
            cpu.a[5] = SPRITES + a5;
            if (a_routine)
            {
                cpu.d[1] = 0; // RunEnemyAI's clr.w d1
            }
            cpu.a[7] = sp;
            if (cpu.a[7] < STACK_BASE + 0x40)
            {
                throw std::runtime_error("the AI's runs nest too deep for the oracle's stack");
            }
            cpu.Push(SENTINEL, 4);
            cpu.pc = entry;
            const uint32_t outer_sp = sp;
            const bool outermost = depth == 0;
            if (outermost)
            {
                steps = 0;
            }
            ++depth;
            struct Leave
            {
                Runner& runner;
                uint32_t sp;
                ~Leave()
                {
                    runner.sp = sp;
                    --runner.depth;
                }
            } leave{*this, outer_sp};
            for (;;)
            {
                if (cpu.pc == SENTINEL)
                {
                    return;
                }
                if (++steps > MAX_STEPS)
                {
                    throw std::runtime_error("the AI runs past " + std::to_string(MAX_STEPS) + " instructions");
                }
                if (cpu.pc == J_J_ON_TICK || cpu.pc == J_J_LOAD_BEHAVIOUR)
                {
                    const bool tick = cpu.pc == J_J_ON_TICK;
                    const uint32_t sprite = cpu.a[5] - SPRITES;
                    // A nested run's stack starts below this one's
                    sp = cpu.a[7] - 0x10;
                    if (tick)
                    {
                        memory.OnTick(sprite);
                    }
                    else
                    {
                        memory.LoadBehaviour(sprite);
                        // (CB9) LoadSpriteBehaviour's d0.w as it leaves it (loadspritebehaviour.asm:41-49):
                        // 0 for script 0 (beq), else $FFFF (its dbf's count run out): Worm1-3's
                        // _tryBurrow reads it after _startEmerge's load
                        const uint16_t index = static_cast<uint16_t>(memory.Sprite(sprite + 0x34) << 8 | memory.Sprite(sprite + 0x35));
                        cpu.d[0] = (cpu.d[0] & 0xFFFF0000u) | (index == 0 ? 0u : 0xFFFFu);
                    }
                    sp = outer_sp;
                    cpu.pc = cpu.Pop(4);
                    continue;
                }
                // (CB9) The calls out of the bank: each thunk's callee as a Memory callback, then its rts
                if (cpu.pc == J_VALIDATE_POSITION || cpu.pc == J_J_REMOVE_HEALTH || cpu.pc == J_J_ADD_STATUS_EFFECT ||
                    cpu.pc == J_J_PLAYER_DEATH || cpu.pc == J_J_CALC_HITBOX)
                {
                    const uint32_t sprite = cpu.a[5] - SPRITES;
                    sp = cpu.a[7] - 0x10;
                    if (cpu.pc == J_VALIDATE_POSITION)
                    {
                        // The carry set: invalid (bcs)
                        const bool valid = memory.ValidatePosition(sprite);
                        cpu.sr = static_cast<uint16_t>(valid ? cpu.sr & ~1u : cpu.sr | 1u);
                    }
                    else if (cpu.pc == J_J_REMOVE_HEALTH)
                    {
                        memory.RemoveHealth(sprite, static_cast<uint16_t>(cpu.d[0]));
                    }
                    else if (cpu.pc == J_J_ADD_STATUS_EFFECT)
                    {
                        memory.AddStatusEffect(static_cast<uint8_t>(cpu.d[0]));
                    }
                    else if (cpu.pc == J_J_CALC_HITBOX)
                    {
                        memory.CalcHitbox(cpu.a[1] - SPRITES);
                    }
                    else
                    {
                        memory.PlayerDeath();
                    }
                    sp = outer_sp;
                    cpu.pc = cpu.Pop(4);
                    continue;
                }
                // (CB10) The casters' calls out of the bank (and LoadProjectilePalette's CRAM writes),
                // each a Memory callback, then its rts (LoadProjectilePalette's bra.w tail call too)
                if (cpu.pc == J_INIT_SPAWNED_SPRITE || cpu.pc == J_LOAD_SWORD_EFFECT || cpu.pc == LOAD_PROJECTILE_PALETTE)
                {
                    sp = cpu.a[7] - 0x10;
                    if (cpu.pc == J_INIT_SPAWNED_SPRITE)
                    {
                        memory.InitSpawned(cpu.a[1] - SPRITES, static_cast<uint8_t>(cpu.d[2]));
                    }
                    else if (cpu.pc == J_LOAD_SWORD_EFFECT)
                    {
                        memory.LoadSwordEffect(cpu.a[2] & 0xFFFFFF, static_cast<uint8_t>(cpu.d[0]));
                    }
                    else
                    {
                        memory.LoadProjectilePalette(static_cast<uint8_t>(cpu.d[0]));
                    }
                    sp = outer_sp;
                    cpu.pc = cpu.Pop(4);
                    continue;
                }
                // trap #0; dc.w id: the sound queued, on past the word (the handler's own return)
                // (CB12B) The bosses' calls
                if (cpu.pc == J_PLAYBACK_INPUT || cpu.pc == J_DO_TILE_SWAP || cpu.pc == LOAD_PAL3_LOW || cpu.pc == J_FLUSH_DMA_COPY_QUEUE ||
                    cpu.pc == J_QUEUE_VSRAM_UPDATE)
                {
                    sp = cpu.a[7] - 0x10;
                    if (cpu.pc == J_PLAYBACK_INPUT)
                    {
                        memory.PlaybackInput(static_cast<uint8_t>(cpu.d[0]));
                    }
                    else if (cpu.pc == J_DO_TILE_SWAP)
                    {
                        memory.TileSwap(static_cast<uint8_t>(cpu.d[0]));
                    }
                    else if (cpu.pc == LOAD_PAL3_LOW)
                    {
                        memory.LoadPal3Low();
                    }
                    else if (cpu.pc == J_FLUSH_DMA_COPY_QUEUE)
                    {
                        ++memory.Rng(); // the VBlank's addq.w #1,(g_RNG)
                    }
                    sp = outer_sp;
                    cpu.pc = cpu.Pop(4);
                    continue;
                }
                if (cpu.pc == SCREEN_SHAKE)
                {
                    memory.ScreenShake(); // (and on: the shake runs as the ROM has it)
                }
                if (cpu.pc < rom.size() && (rom[cpu.pc] << 8 | rom[cpu.pc + 1]) == TRAP_0)
                {
                    memory.Sound(static_cast<uint16_t>(rom.at(cpu.pc + 2) << 8 | rom.at(cpu.pc + 3)));
                    cpu.pc += 4;
                    continue;
                }
                cpu.Step();
                bus.Settle();
            }
        }

        const std::vector<uint8_t>& rom;
        m68k::Program program;
        std::array<uint8_t, 8> scratch{};
        std::array<uint8_t, 4> vsram{}; // (CB12B) g_VSRAMData's two words
        std::array<uint8_t, STACK_TOP + 0x100 - STACK_BASE> stack{};
        uint32_t sp = STACK_TOP;
        int depth = 0;
        uint64_t steps = 0;
    };
}
