// tests/combat/AiCorpus.h: what the enemy AI's tests run a routine on (CB6), the same for the ROM's
// code (combat/AiRom.h, on the 68000 oracle) and the engine's Lua body (script::ScriptHost's CallAi):
// - AiRam: the RAM the AI bank's routines read and write (the sprite table, g_RNG, the player's hurt
//   timer and pending hit), the player at slot 0 and the routine's own sprite at slot 1;
// - the stubs both sides run for OnTick and LoadSpriteBehaviour (j_j_OnTick, j_j_LoadSpriteBehaviour):
//   deterministic in the RAM (a hash of it), they draw from g_RNG, move and turn the sprite, set and
//   clear its airborne bits and, now and then, run the behaviour command $2B (RunEnemyAI_B: the B
//   routine, then OnTick), as a script would; each call is logged with the RAM's hash then;
// - AiRamWorld: world::World over an AiRam (the kit's box tests from src/combat/EnemyAiKit.h), with
//   the same stubs, for the engine's side;
// - the corpus: random states around the player (every facing, ring and AIState, AnimPhase, the
//   hurt bit, the airborne bits, the hurt timer), runs of ticks with the frame's ClearSpriteActions
//   between them, and the digest of what each run did.
// Header-only; no ROM (the stock values are liblandstalker's).
#pragma once

#include "combat/EnemyAiKit.h"
#include "world/World.h"

#include <landstalker/enemy_ai/EnemyAi.h>

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace ai_corpus
{
    constexpr uint32_t SPRITE = 0x80; // a sprite's bytes; slot 1's offset
    constexpr uint16_t ORC1_TYPE = 4; // SPR_ORC1: EnemyTable's first, EnemyAIHandlers' first pair

    // entity.inc's offsets the routines and the stubs use
    namespace off
    {
        constexpr uint32_t ROT = 0x04, SPEED = 0x09, INTERACT = 0x0C, ANIM_PHASE = 0x0D, Z = 0x12, CX = 0x14, CY = 0x16, HXS = 0x18,
                           HXE = 0x1A, HYS = 0x1C, HYE = 0x1E, BEHAV_PARAM = 0x2A, BEHAV_CMD = 0x2B, QUEUED = 0x2C, ACTION1 = 0x2D, PREV_ACTION = 0x2E,
                           BEHAVIOUR = 0x34, AI_STATE = 0x37, COMBAT = 0x38, DIALOGUE = 0x3A, ATTACK = 0x3C, AI_COUNTER = 0x4D, HZE = 0x54;
        // (CB9) X and Y (the cell bytes), Height, AnimCtrl (AC_FRAME_DIRTY its bit 7), CurrentHealth
        constexpr uint32_t X = 0x00, Y = 0x01, HEIGHT = 0x05, ANIM_CTRL = 0x0A, HEALTH = 0x3E;
        // (CB10) SubX (SubY the next byte), TileSource, StateFlags, SpriteGraphic, FallRate,
        // BehaviourLUTIndex, FloorHeight, SpriteType, RenderFlags, InitInteractFlags
        constexpr uint32_t SUB_X = 0x02, TILE_SOURCE = 0x06, STATE_FLAGS = 0x08, GRAPHIC = 0x0B, FALL_RATE = 0x20, FLOOR = 0x39,
                           SPRITE_TYPE = 0x3B, RENDER_FLAGS = 0x48, INIT_INTERACT = 0x4C;
        // (CB12A) AnimationIndex, AnimationFrame, RepeatPtr (its high word), AnimFlags
        constexpr uint32_t ANIMATION = 0x24, ANIMATION_FRAME = 0x26, REPEAT_PTR = 0x62, ANIM_FLAGS = 0x6F;
    }

    struct AiRam
    {
        std::array<uint8_t, 17 * SPRITE> spr{};
        uint16_t rng = 0;
        uint8_t hurt = 0;
        uint8_t pending = 0;
        // (CB9) g_PlayerAnimation (the drains test it) and g_PlayerStatus (AddStatusEffect's stub's
        // bits): in the hash only when not 0, so the corpus's digests before them stand
        uint8_t anim = 0;
        uint8_t status = 0;
        // (CB12B) g_ControllerPlayback's word (Gola's tst.w: a stun still playing), its bytes; in the
        // hash only when not 0
        std::array<uint8_t, 2> playback{};
        bool operator==(const AiRam&) const = default;

        uint16_t W(uint32_t at) const { return static_cast<uint16_t>(spr[at] << 8 | spr[at + 1]); }
        void SetW(uint32_t at, uint32_t value)
        {
            spr[at] = static_cast<uint8_t>(value >> 8);
            spr[at + 1] = static_cast<uint8_t>(value);
        }
        uint32_t Hash() const
        {
            uint32_t h = 2166136261u;
            for (uint32_t i = 0; i < 2 * SPRITE; ++i)
            {
                h = (h ^ spr[i]) * 16777619u;
            }
            h = (h ^ rng) * 16777619u;
            h = (h ^ hurt) * 16777619u;
            h = (h ^ pending) * 16777619u;
            if (anim || status)
            {
                h = (h ^ (anim | status << 8)) * 16777619u;
            }
            if (playback[0] || playback[1])
            {
                h = (h ^ (0xCB120000u | playback[0] << 8 | playback[1])) * 16777619u;
            }
            return h ^ (h >> 15);
        }
    };

    // GenerateRandomNumber (systemutil.asm:171-179): g_RNG = g_RNG * 13 + 7, the result its product
    // with the range's high word
    inline uint16_t Random(AiRam& ram, uint16_t range)
    {
        ram.rng = static_cast<uint16_t>(ram.rng * 13u + 7u);
        return static_cast<uint16_t>((static_cast<uint32_t>(ram.rng) * range) >> 16);
    }

    // What a run did, in order: each stub call with the RAM's hash as it was called
    using Log = std::vector<std::string>;

    // The stubs. b runs the behaviour command $2B for the sprite at a5 (RunEnemyAI_B: the B routine,
    // then OnTick): each side's own; depth counts the $2B runs under way
    struct Stubs
    {
        Log* log = nullptr;
        std::function<void(uint32_t a5)> b;
        int depth = 0;

        void OnTick(AiRam& ram, uint32_t a5)
        {
            const uint32_t h = ram.Hash();
            if (log)
            {
                log->push_back("tick " + std::to_string(a5 / SPRITE) + " " + std::to_string(h));
            }
            if ((h & 3) == 0)
            {
                Random(ram, static_cast<uint16_t>(((h >> 8) & 0xFF) + 1)); // a TurnRandom's draw
            }
            // A step: the centre moves (MoveSpriteForward's)
            ram.SetW(a5 + off::CX, ram.W(a5 + off::CX) + static_cast<int>((h >> 4) & 7) - 3);
            ram.SetW(a5 + off::CY, ram.W(a5 + off::CY) + static_cast<int>((h >> 7) & 7) - 3);
            // Airborne or not (Action1's $30), now and then turned
            ram.spr[a5 + off::ACTION1] = static_cast<uint8_t>((ram.spr[a5 + off::ACTION1] & ~0x30) | ((h >> 10) & 0x30));
            if (((h >> 16) & 7) == 0)
            {
                ram.spr[a5 + off::ROT] = static_cast<uint8_t>(ram.spr[a5 + off::ROT] + 0x40);
            }
            // The behaviour command $2B (a script's RunSpecialAI), at most 3 deep
            if (b && depth < 3 && (h >> 20) % 23 == 0)
            {
                ++depth;
                b(a5);
                --depth;
            }
        }
        void LoadBehaviour(AiRam& ram, uint32_t a5)
        {
            const uint16_t index = ram.W(a5 + off::BEHAVIOUR);
            if (log)
            {
                log->push_back("load " + std::to_string(a5 / SPRITE) + " " + std::to_string(index) + " " + std::to_string(ram.Hash()));
            }
            // LoadSpriteBehaviour's BehavCmd and BehavParam, as a stand-in
            ram.spr[a5 + off::BEHAV_PARAM] = static_cast<uint8_t>(index * 7);
            ram.spr[a5 + off::BEHAV_CMD] = static_cast<uint8_t>(index);
        }
        // (CB9) ValidateSpritePosition's stand-in: valid three times in four, by the RAM's hash
        bool ValidatePosition(AiRam& ram, uint32_t a5)
        {
            const uint32_t h = ram.Hash();
            if (log)
            {
                log->push_back("valid " + std::to_string(a5 / SPRITE) + " " + std::to_string(h));
            }
            return ((h >> 5) & 3) != 0;
        }
        // RemoveHealth (playerstats.asm:105-116): CurrentHealth less amount, 0 at least (the game's
        // own, both sides); its HUD refresh logged
        void RemoveHealth(AiRam& ram, uint32_t a5, uint16_t amount)
        {
            const uint16_t health = ram.W(a5 + off::HEALTH);
            ram.SetW(a5 + off::HEALTH, health > amount ? health - amount : 0);
            if (log)
            {
                log->push_back("health " + std::to_string(a5 / SPRITE) + " " + std::to_string(amount) + " " + std::to_string(ram.Hash()));
            }
        }
        // AddStatusEffect's stand-in: the bit set (the ring's ward and the counters are its own tests')
        void AddStatusEffect(AiRam& ram, uint8_t bit)
        {
            if (log)
            {
                log->push_back("status " + std::to_string(bit) + " " + std::to_string(ram.Hash()));
            }
            ram.status = static_cast<uint8_t>(ram.status | (1u << (bit & 7)));
        }
        // PlayerDeath's stand-in: g_PlayerAnimation 1 and the hurt timer cleared (as the collapse starts)
        void PlayerDeath(AiRam& ram)
        {
            if (log)
            {
                log->push_back("death " + std::to_string(ram.Hash()));
            }
            ram.anim = 1;
            ram.hurt = 0;
        }
        void Sound(AiRam& ram, uint16_t id)
        {
            if (log)
            {
                log->push_back("sound " + std::to_string(id) + " " + std::to_string(ram.Hash()));
            }
        }
        // (CB10) CalcSpriteHitbox (loadroomsprites.asm:605-653) on the sprite at a1, as the game has it
        // but for the heightmap's GroundHeight and HeightmapOffset (no heightmap here): the centre
        // (ext.w X * 16, add.b SubX: the low byte alone), the box (RotationAndSize & $3E each side)
        // and HitBoxZEnd (Z + Height - 1; Z for SpriteB_Mushroom)
        void CalcHitbox(AiRam& ram, uint32_t a1)
        {
            if (log)
            {
                log->push_back("hitbox " + std::to_string(a1 / SPRITE) + " " + std::to_string(ram.Hash()));
            }
            const auto centre = [&](uint32_t cell, uint32_t sub)
            {
                const uint16_t base = static_cast<uint16_t>(static_cast<int8_t>(ram.spr[a1 + cell]) * 16);
                return static_cast<uint16_t>((base & 0xFF00) | ((base + ram.spr[a1 + sub]) & 0xFF));
            };
            const uint16_t x = centre(off::X, off::SUB_X);
            const uint16_t y = centre(off::Y, off::SUB_X + 1);
            const uint16_t size = ram.spr[a1 + off::ROT] & 0x3E;
            constexpr uint8_t MUSHROOM = 0x1C; // SpriteB_Mushroom
            const uint16_t z = ram.W(a1 + off::Z);
            ram.SetW(a1 + off::HZE, ram.spr[a1 + off::GRAPHIC] == MUSHROOM ? z : static_cast<uint16_t>(z + ram.spr[a1 + off::HEIGHT] - 1));
            ram.SetW(a1 + off::CX, x);
            ram.SetW(a1 + off::CY, y);
            ram.SetW(a1 + off::HXS, static_cast<uint16_t>(x - size + 1));
            ram.SetW(a1 + off::HXE, static_cast<uint16_t>(x + size - 1));
            ram.SetW(a1 + off::HYS, static_cast<uint16_t>(y - size + 1));
            ram.SetW(a1 + off::HYE, static_cast<uint16_t>(y + size - 1));
        }
        // InitSpawnedSprite (spritebehaviours.asm:2535-2562) on the slot at a1 as type: StateFlags and
        // InteractFlags clear, AnimCtrl 1, SpriteType, the box (CalcSpriteHitbox), RF_LAYOUT_DIRTY,
        // the table's $FFFF end kept past it, then LoadSpriteBehaviour (the stub's). Its graphic,
        // animation and dimension lookups (the room's sprite tables) are left out.
        void InitSpawned(AiRam& ram, uint32_t a1, uint8_t type)
        {
            if (log)
            {
                log->push_back("spawn " + std::to_string(a1 / SPRITE) + " " + std::to_string(type) + " " + std::to_string(ram.Hash()));
            }
            ram.spr[a1 + off::STATE_FLAGS] = 0;
            ram.spr[a1 + off::INTERACT] = 0;
            ram.spr[a1 + off::ANIM_CTRL] = 1;
            ram.spr[a1 + off::SPRITE_TYPE] = type;
            CalcHitbox(ram, a1);
            ram.spr[a1 + off::RENDER_FLAGS] |= 0x80;
            if (a1 + SPRITE + 1 < ram.spr.size() && ram.W(a1 + SPRITE) == 0)
            {
                ram.SetW(a1 + SPRITE, 0xFFFF);
            }
            LoadBehaviour(ram, a1);
        }
        // LoadMagicSwordEffect and LoadProjectilePalette (VRAM, CRAM): logged
        void LoadSwordEffect(AiRam& ram, uint32_t vram, uint8_t item)
        {
            if (log)
            {
                log->push_back("sword " + std::to_string(vram) + " " + std::to_string(item) + " " + std::to_string(ram.Hash()));
            }
        }
        void LoadProjectilePalette(AiRam& ram, uint8_t entry)
        {
            if (log)
            {
                log->push_back("palette " + std::to_string(entry) + " " + std::to_string(ram.Hash()));
            }
        }
        // (CB12B) The bosses' calls, logged: ScreenShake (its VBlanks' g_RNG steps the caller's:
        // the ROM's own, shake_frames on the engine's side, combat.yaml's screen_shake),
        // PlaybackInput (g_ControllerPlayback then the sequence and 1: a stand-in), DoTileSwap,
        // LoadPal3Low and the CRAM writes
        uint32_t shake_frames = 0;
        void ScreenShake(AiRam& ram)
        {
            if (log)
            {
                log->push_back("shake " + std::to_string(ram.Hash()));
            }
        }
        void PlaybackInput(AiRam& ram, uint8_t sequence)
        {
            if (log)
            {
                log->push_back("stun " + std::to_string(sequence) + " " + std::to_string(ram.Hash()));
            }
            ram.playback = {sequence, 1};
        }
        void TileSwap(AiRam& ram, uint8_t swap)
        {
            if (log)
            {
                log->push_back("swap " + std::to_string(swap) + " " + std::to_string(ram.Hash()));
            }
        }
        void LoadPal3Low(AiRam& ram)
        {
            if (log)
            {
                log->push_back("pal3 " + std::to_string(ram.Hash()));
            }
        }
        void WriteCram(AiRam& ram, uint8_t entry, uint16_t colour)
        {
            if (log)
            {
                log->push_back("cram " + std::to_string(entry) + " " + std::to_string(colour) + " " + std::to_string(ram.Hash()));
            }
        }
    };

    // world::World over an AiRam: the fields the routines read and write, the kit's box tests, and
    // the stubs (the engine's side)
    class AiRamWorld : public world::World
    {
    public:
        AiRamWorld(AiRam& ram, Stubs& stubs) : ram(ram), stubs(stubs) {}

        // (CB9: LUA_STATE too, for the fields the ambushers and drainers read and write: speed, height,
        // the player's no_draw)
        uint32_t Available() const override
        {
            return world::ENEMY_AI | world::PLAYER_STATUS | world::PREV_ACTION | world::LUA_STATE | /* (CB12B) */ world::PLAYBACK;
        }
        int EntityCount() const override { return 16; }
        int ListLength() const override { return 16; } // (the corpus's AI walks no list)
        int64_t Read(int body, world::Field field) const override
        {
            const uint32_t a5 = At(body);
            switch (field)
            {
            case world::Field::AI_STATE: return ram.spr[a5 + off::AI_STATE];
            case world::Field::AI_COUNTER: return ram.spr[a5 + off::AI_COUNTER];
            case world::Field::ANIM_PHASE: return ram.spr[a5 + off::ANIM_PHASE];
            case world::Field::HURT: return (ram.spr[a5 + off::INTERACT] & 0x02) ? 1 : 0;
            case world::Field::CENTRE_X: return ram.W(a5 + off::CX);
            case world::Field::CENTRE_Y: return ram.W(a5 + off::CY);
            case world::Field::ACTION: return ram.W(a5 + off::QUEUED);
            case world::Field::FACING: return ram.spr[a5 + off::ROT] >> 6;
            case world::Field::SPEED: return ram.spr[a5 + off::SPEED];
            case world::Field::TYPE: return ram.W(a5 + off::DIALOGUE) & 0x3FF;
            case world::Field::HURT_TIMER: return ram.hurt;
            case world::Field::BEHAVIOUR_PARAM: return ram.spr[a5 + off::BEHAV_PARAM];
            case world::Field::INVULNERABLE: return (ram.spr[a5 + off::COMBAT] & 0x01) ? 1 : 0;
            case world::Field::BEHAVIOUR_COMMAND: return ram.spr[a5 + off::BEHAV_CMD];
            case world::Field::WALK_BACKWARDS: return (ram.spr[a5 + off::COMBAT] & 0x02) ? 1 : 0;
            case world::Field::PREVIOUS_ACTION: return ram.W(a5 + off::PREV_ACTION);
            // (CB9)
            case world::Field::Z: return ram.W(a5 + off::Z);
            case world::Field::Z_END: return ram.W(a5 + off::HZE);
            case world::Field::HEIGHT: return ram.spr[a5 + off::HEIGHT];
            case world::Field::ALT_ANIM_BANK: return (ram.spr[a5 + off::COMBAT] & 0x40) ? 1 : 0;
            case world::Field::FRAME_DIRTY: return (ram.spr[a5 + off::ANIM_CTRL] & 0x80) ? 1 : 0;
            case world::Field::NO_DRAW: return (ram.spr[a5 + off::INTERACT] & 0x40) ? 1 : 0;
            case world::Field::SPECIAL_ANIMATION: return ram.anim;
            // (CB10)
            case world::Field::FINE_X: return ram.spr[a5 + off::X] * 16 + ram.spr[a5 + off::SUB_X];
            case world::Field::FINE_Y: return ram.spr[a5 + off::Y] * 16 + ram.spr[a5 + off::SUB_X + 1];
            case world::Field::FLOOR: return ram.spr[a5 + off::FLOOR];
            case world::Field::GRAVITY: return (ram.spr[a5 + off::FALL_RATE] & 0x80) ? 0 : 1;
            // (CB12A) IF_NO_ROTATE, AnimationIndex, AnimationFrame, AnimCtrl, FallRate, RepeatPtr's high word
            case world::Field::NO_ROTATE: return (ram.spr[a5 + off::INTERACT] & 0x01) ? 1 : 0;
            case world::Field::ANIMATION: return ram.W(a5 + off::ANIMATION);
            case world::Field::ANIMATION_FRAME: return ram.W(a5 + off::ANIMATION_FRAME);
            case world::Field::ANIM_CTRL: return ram.spr[a5 + off::ANIM_CTRL];
            case world::Field::FALL_RATE: return ram.spr[a5 + off::FALL_RATE];
            case world::Field::REPEAT_WORD: return ram.W(a5 + off::REPEAT_PTR);
            case world::Field::LAYOUT_DIRTY: return (ram.spr[a5 + off::RENDER_FLAGS] & 0x80) ? 1 : 0;
            // (CB12B) the cell bytes, Z's low byte against FloorHeight (on the floor), TileSource and its TS_HFLIP
            case world::Field::X: return ram.spr[a5 + off::X];
            case world::Field::Y: return ram.spr[a5 + off::Y];
            case world::Field::ON_FLOOR: return ram.spr[a5 + off::Z + 1] == ram.spr[a5 + off::FLOOR] ? 1 : 0;
            case world::Field::TILE_SOURCE: return ram.W(a5 + off::TILE_SOURCE);
            case world::Field::HFLIP: return (ram.spr[a5 + off::TILE_SOURCE] & 0x08) ? 1 : 0;
            default: break;
            }
            throw world::Unsupported{world::LUA_STATE};
        }
        void Write(int body, world::Field field, int64_t value) override
        {
            const uint32_t a5 = At(body);
            switch (field)
            {
            case world::Field::AI_STATE: ram.spr[a5 + off::AI_STATE] = static_cast<uint8_t>(value); return;
            case world::Field::AI_COUNTER: ram.spr[a5 + off::AI_COUNTER] = static_cast<uint8_t>(value); return;
            case world::Field::ANIM_PHASE: ram.spr[a5 + off::ANIM_PHASE] = static_cast<uint8_t>(value); return;
            case world::Field::HURT:
                ram.spr[a5 + off::INTERACT] = static_cast<uint8_t>(value ? ram.spr[a5 + off::INTERACT] | 0x02 : ram.spr[a5 + off::INTERACT] & ~0x02);
                return;
            case world::Field::ACTION: ram.SetW(a5 + off::QUEUED, static_cast<uint32_t>(value)); return;
            case world::Field::INVULNERABLE:
                ram.spr[a5 + off::COMBAT] = static_cast<uint8_t>(value ? ram.spr[a5 + off::COMBAT] | 0x01 : ram.spr[a5 + off::COMBAT] & ~0x01);
                return;
            case world::Field::WALK_BACKWARDS:
                ram.spr[a5 + off::COMBAT] = static_cast<uint8_t>(value ? ram.spr[a5 + off::COMBAT] | 0x02 : ram.spr[a5 + off::COMBAT] & ~0x02);
                return;
            case world::Field::PREVIOUS_ACTION: ram.SetW(a5 + off::PREV_ACTION, static_cast<uint32_t>(value)); return;
            // (CB9)
            case world::Field::Z: ram.SetW(a5 + off::Z, static_cast<uint32_t>(value)); return;
            case world::Field::Z_END: ram.SetW(a5 + off::HZE, static_cast<uint32_t>(value)); return;
            case world::Field::ALT_ANIM_BANK:
                ram.spr[a5 + off::COMBAT] = static_cast<uint8_t>(value ? ram.spr[a5 + off::COMBAT] | 0x40 : ram.spr[a5 + off::COMBAT] & ~0x40);
                return;
            case world::Field::NO_DRAW:
                ram.spr[a5 + off::INTERACT] = static_cast<uint8_t>(value ? ram.spr[a5 + off::INTERACT] | 0x40 : ram.spr[a5 + off::INTERACT] & ~0x40);
                return;
            case world::Field::SPEED: ram.spr[a5 + off::SPEED] = static_cast<uint8_t>(value); return;
            case world::Field::HURT_TIMER: ram.hurt = static_cast<uint8_t>(value); return;
            // (CB10) FallRate's FALLR_NO_GRAVITY
            case world::Field::GRAVITY:
                ram.spr[a5 + off::FALL_RATE] =
                    static_cast<uint8_t>(value ? ram.spr[a5 + off::FALL_RATE] & ~0x80 : ram.spr[a5 + off::FALL_RATE] | 0x80);
                return;
            // (CB12A)
            case world::Field::NO_ROTATE:
                ram.spr[a5 + off::INTERACT] = static_cast<uint8_t>(value ? ram.spr[a5 + off::INTERACT] | 0x01 : ram.spr[a5 + off::INTERACT] & ~0x01);
                return;
            case world::Field::ANIMATION: ram.SetW(a5 + off::ANIMATION, static_cast<uint32_t>(value)); return;
            case world::Field::ANIMATION_FRAME: ram.SetW(a5 + off::ANIMATION_FRAME, static_cast<uint32_t>(value)); return;
            case world::Field::ANIM_CTRL: ram.spr[a5 + off::ANIM_CTRL] = static_cast<uint8_t>(value); return;
            case world::Field::FALL_RATE: ram.spr[a5 + off::FALL_RATE] = static_cast<uint8_t>(value); return;
            case world::Field::REPEAT_WORD: ram.SetW(a5 + off::REPEAT_PTR, static_cast<uint32_t>(value)); return;
            case world::Field::LAYOUT_DIRTY:
                ram.spr[a5 + off::RENDER_FLAGS] =
                    static_cast<uint8_t>(value ? ram.spr[a5 + off::RENDER_FLAGS] | 0x80 : ram.spr[a5 + off::RENDER_FLAGS] & ~0x80);
                return;
            // (CB12B)
            case world::Field::TILE_SOURCE: ram.SetW(a5 + off::TILE_SOURCE, static_cast<uint32_t>(value)); return;
            case world::Field::HFLIP:
                ram.spr[a5 + off::TILE_SOURCE] =
                    static_cast<uint8_t>(value ? ram.spr[a5 + off::TILE_SOURCE] | 0x08 : ram.spr[a5 + off::TILE_SOURCE] & ~0x08);
                return;
            default: break;
            }
            throw std::invalid_argument("not written here");
        }
        void Hide(int) override { throw std::invalid_argument("not here"); }
        uint32_t FlagCount() const override { return 0; }
        bool Flag(uint32_t) const override { return false; }
        void SetFlag(uint32_t, bool) override {}
        uint32_t ItemLimit() const override { return 0; }
        int ItemCount(uint16_t) const override { return 0; }
        bool ItemCarried(uint16_t) const override { return false; }
        int64_t Read(world::Story story) const override
        {
            // (CB9, with LUA_STATE) the room serial the handles carry: one room
            if (story == world::Story::ROOM_SERIAL)
            {
                return 0;
            }
            if (story == world::Story::PLAYBACK) // (CB12B)
            {
                return ram.playback[0] << 8 | ram.playback[1];
            }
            throw world::Unsupported{world::GAME_STATE};
        }
        std::optional<int64_t> Value(world::Lifetime, std::string_view) const override { throw world::Unsupported{world::MEMORY}; }
        void SetValue(world::Lifetime, std::string_view, int64_t) override { throw world::Unsupported{world::MEMORY}; }
        void Sound(uint8_t id) override { stubs.Sound(ram, id); }
        int Random(int range) override { return ai_corpus::Random(ram, static_cast<uint16_t>(range)); }
        std::string Describe(int body) const override { return "slot " + std::to_string(body); }
        std::size_t Mark() override
        {
            marks.push_back(ram);
            return marks.size() - 1;
        }
        void RollBack(std::size_t mark) override
        {
            ram = marks.at(mark);
            marks.resize(mark);
        }

        bool PlayerInRange(int body, uint16_t x, uint16_t y, uint16_t ahead, uint16_t behind, uint16_t side) const override
        {
            return enemy_ai::PlayerInRange(ram.spr[At(body) + off::ROT], x, y, ahead, behind, side, ram.W(off::CX), ram.W(off::CY));
        }
        bool TryHitPlayer(int body, uint16_t reach, uint16_t behind, uint16_t side) override
        {
            const uint32_t a5 = At(body);
            const enemy_ai::AttackBox attack{ram.spr[a5 + off::ROT], ram.W(a5 + off::CX), ram.W(a5 + off::CY), ram.W(a5 + off::Z),
                                             ram.W(a5 + off::HZE)};
            const enemy_ai::PlayerBox player{ram.W(off::HXS), ram.W(off::HXE), ram.W(off::HYS), ram.W(off::HYE), ram.W(off::Z), ram.W(off::HZE)};
            const auto code = enemy_ai::AttackHits(attack, player, reach, behind, side);
            if (!code)
            {
                return false;
            }
            ram.pending = *code;
            ram.SetW(off::ATTACK, ram.W(a5 + off::ATTACK));
            return true;
        }
        void LoadBehaviour(int body, uint16_t index) override
        {
            ram.SetW(At(body) + off::BEHAVIOUR, index);
            stubs.LoadBehaviour(ram, At(body));
        }
        void OnTick(int body) override { stubs.OnTick(ram, At(body)); }
        // (knight) hold: the routine's own on_tick waits for the script's tick, as a cutscene in it
        // would have it (held: the slot; its caller runs the tick, then ScriptHost::ResumeAi)
        bool hold = false;
        std::optional<int> held;
        bool OnTickHeld(int body) override
        {
            if (!hold)
            {
                OnTick(body);
                return false;
            }
            held = body;
            return true;
        }
        // (CB9)
        bool PositionValid(int body) const override { return stubs.ValidatePosition(ram, At(body)); }
        void MoveOffscreen(int body) override
        {
            // MoveSpriteOffscreen (enemyaicommon.asm:9-16): X, Y and the high bytes of CentreX,
            // CentreY, HitBoxXStart and HitBoxXEnd $7F
            const uint32_t a5 = At(body);
            for (const uint32_t at : {off::X, off::Y, off::CX, off::CY, off::HXS, off::HXE})
            {
                ram.spr[a5 + at] = 0x7F;
            }
        }
        uint16_t RemoveHealth(uint16_t amount) override
        {
            stubs.RemoveHealth(ram, 0, amount);
            return ram.W(off::HEALTH);
        }
        bool Inflict(uint8_t bit) override
        {
            stubs.AddStatusEffect(ram, bit);
            return true;
        }
        void Faint() override { stubs.PlayerDeath(ram); }
        // (CB10) The casters' kit, on the RAM as the game's code has it (a stand-in of the engine's
        // EntityBehaviours, whose own spawn and teleport ai_spawn_oracle_test holds to the ROM):
        // SpawnSmallProjectile (projectilespawn.asm) with FindFreeSpriteSlot's 15 slots from
        // Sprite1 and _projectileGraphics' types, TeleportBesidePlayer (enemyteleport.asm), the
        // placement writes, CalcSpriteHitbox, and the VRAM and CRAM loads (logged)
        bool SpawnProjectile(int body, uint8_t kind, uint16_t strength) override
        {
            const uint32_t a5 = At(body);
            uint32_t a1 = 0;
            for (uint32_t slot = 1; slot <= 15 && a1 == 0; ++slot)
            {
                const uint16_t word = ram.W(slot * SPRITE);
                if ((word & 0x8000) || (word == 0x7F7F && (ram.spr[slot * SPRITE + off::STATE_FLAGS] & 0x01)))
                {
                    a1 = slot * SPRITE;
                }
            }
            if (a1 == 0)
            {
                return false;
            }
            static constexpr std::array<uint8_t, 4> TYPES = {0x87, 0xA6, 0xA8, 0xFF}; // SPR_SMLFIREBALL, ..., $FF
            if (kind < 1 || kind > TYPES.size())
            {
                throw std::invalid_argument("no projectile kind " + std::to_string(kind));
            }
            uint16_t xy = ram.W(a5 + off::X);
            const uint8_t facing = ram.spr[a5 + off::ROT] & 0xC0;
            switch (facing)
            {
            case 0x00: xy = static_cast<uint16_t>((xy & 0xFF00) | ((xy - 1) & 0xFF)); break;
            case 0x40: xy = static_cast<uint16_t>(xy + 0x100); break;
            case 0x80: xy = static_cast<uint16_t>((xy & 0xFF00) | ((xy + 1) & 0xFF)); break;
            default: xy = static_cast<uint16_t>(xy - 0x100); break;
            }
            ram.SetW(a1 + off::X, xy);
            ram.spr[a1 + off::ROT] = facing;
            ram.SetW(a1 + off::ATTACK, strength);
            ram.SetW(a1 + off::Z, static_cast<uint16_t>(ram.W(a5 + off::Z) + 0x10));
            ram.SetW(a1 + off::SUB_X, ram.W(a5 + off::SUB_X));
            ram.SetW(a1 + off::TILE_SOURCE, 0x64C0);
            ram.SetW(a1 + off::BEHAVIOUR, 0x21C);
            ram.spr[a1 + off::SPEED] = 4;
            stubs.InitSpawned(ram, a1, TYPES[kind - 1u]);
            ram.spr[a1 + off::COMBAT] |= 0x01;
            ram.spr[a1 + off::INTERACT] |= 0x80;
            ram.spr[a1 + off::INIT_INTERACT] |= 0x80;
            last_spawned = static_cast<int>(a1 / SPRITE) - 1; // (CB12B)
            return true;
        }
        bool TeleportBesidePlayer(int body, uint16_t height) override
        {
            const uint32_t a5 = At(body);
            uint8_t offset = static_cast<uint8_t>(ai_corpus::Random(ram, 7) + 3);
            if (static_cast<uint8_t>(ai_corpus::Random(ram, 2)) != 0)
            {
                offset = static_cast<uint8_t>(-offset);
            }
            if (static_cast<uint8_t>(ai_corpus::Random(ram, 2)) != 0)
            {
                ram.spr[a5 + off::X] = static_cast<uint8_t>(offset + ram.spr[off::X]);
                ram.spr[a5 + off::Y] = ram.spr[off::Y];
            }
            else
            {
                ram.spr[a5 + off::Y] = static_cast<uint8_t>(offset + ram.spr[off::Y]);
                ram.spr[a5 + off::X] = ram.spr[off::X];
            }
            stubs.CalcHitbox(ram, a5);
            const uint16_t z = ram.W(off::Z);
            ram.SetW(a5 + off::Z, z);
            ram.SetW(a5 + off::HZE, static_cast<uint16_t>(z + height));
            if (!stubs.ValidatePosition(ram, a5))
            {
                ram.SetW(a5 + off::Z, 0x100);
                ram.SetW(a5 + off::HZE, 0x120);
                return false;
            }
            return true;
        }
        void SetPosition(int body, uint16_t x, uint16_t y) override
        {
            const uint32_t a5 = At(body);
            ram.spr[a5 + off::X] = static_cast<uint8_t>(x >> 4);
            ram.spr[a5 + off::SUB_X] = static_cast<uint8_t>(x & 0x0F);
            ram.spr[a5 + off::Y] = static_cast<uint8_t>(y >> 4);
            ram.spr[a5 + off::SUB_X + 1] = static_cast<uint8_t>(y & 0x0F);
        }
        void SetFacingBits(int body, uint8_t facing) override
        {
            const uint32_t a5 = At(body);
            ram.spr[a5 + off::ROT] = static_cast<uint8_t>((ram.spr[a5 + off::ROT] & 0x3F) | ((facing & 3) << 6));
        }
        void LoadSwordEffect(uint16_t vram, uint8_t item) override { stubs.LoadSwordEffect(ram, vram, item); }
        void LoadProjectilePalette(uint8_t entry) override { stubs.LoadProjectilePalette(ram, entry); }
        void CalcHitbox(int body) override { stubs.CalcHitbox(ram, At(body)); }
        // (CB12A) SetSpriteRotationAnimFlags (loadroomsprites.asm:283-326) on the RAM, d1 the way's bits
        void RotationPose(int body, uint8_t way) override
        {
            constexpr uint8_t MIMIC = 0x1B, MUSHROOM = 0x1C; // SpriteB_Mimic, SpriteB_Mushroom
            const uint32_t a1 = At(body);
            const uint8_t d1 = static_cast<uint8_t>((way & 3) << 6);
            uint8_t d2 = 0;
            if ((static_cast<uint8_t>(d1 + 0x40) & 0x80) && !(ram.spr[a1 + off::INTERACT] & 0x01))
            {
                d2 = 4;
            }
            const uint8_t flags = ram.spr[a1 + off::ANIM_FLAGS];
            if (flags == 3)
            {
                d2 = static_cast<uint8_t>(d2 + 8);
            }
            const uint8_t graphic = ram.spr[a1 + off::GRAPHIC];
            if (graphic == MIMIC || graphic == MUSHROOM)
            {
                ram.SetW(a1 + off::ANIMATION_FRAME, graphic == MIMIC ? 0 : 0xC);
                ram.SetW(a1 + off::ANIMATION, 0x18);
                ram.spr[a1 + off::AI_STATE] = 0x10;
                ram.spr[a1 + off::COMBAT] = 0x40;
                return;
            }
            ram.SetW(a1 + off::ANIMATION, static_cast<int8_t>(d2) & 0xFFFF);
            ram.SetW(a1 + off::ANIMATION_FRAME, 0);
            if (!(flags & 0x10))
            {
                ram.spr[a1 + off::TILE_SOURCE] = static_cast<uint8_t>((ram.spr[a1 + off::TILE_SOURCE] & ~0x08) | ((d1 & 0x40) >> 3));
            }
        }

        // (CB12B) The bosses' kit on the RAM: Ifrit's and Gola's _spawnFireball (FindFreeSpriteSlot as
        // SpawnProjectile's, the writes, InitSpawnedSprite, CF_INVINCIBLE and IF_HOSTILE), and the stubs
        int SpawnSprite(int body, const SpriteSpawn& spawn) override
        {
            (void)At(body);
            uint32_t a1 = 0;
            for (uint32_t slot = 1; slot <= 15 && a1 == 0; ++slot)
            {
                const uint16_t word = ram.W(slot * SPRITE);
                if ((word & 0x8000) || (word == 0x7F7F && (ram.spr[slot * SPRITE + off::STATE_FLAGS] & 0x01)))
                {
                    a1 = slot * SPRITE;
                }
            }
            if (a1 == 0)
            {
                return world::NOBODY;
            }
            ram.spr[a1 + off::X] = static_cast<uint8_t>(spawn.fine_x >> 4);
            ram.spr[a1 + off::SUB_X] = static_cast<uint8_t>(spawn.fine_x & 0x0F);
            ram.spr[a1 + off::Y] = static_cast<uint8_t>(spawn.fine_y >> 4);
            ram.spr[a1 + off::SUB_X + 1] = static_cast<uint8_t>(spawn.fine_y & 0x0F);
            ram.spr[a1 + off::ROT] = static_cast<uint8_t>((spawn.facing & 3) << 6);
            ram.SetW(a1 + off::ATTACK, spawn.strength);
            ram.SetW(a1 + off::Z, spawn.z);
            ram.SetW(a1 + off::TILE_SOURCE, spawn.tiles);
            ram.SetW(a1 + off::BEHAVIOUR, spawn.behaviour);
            ram.spr[a1 + off::SPEED] = spawn.speed;
            if (!spawn.gravity)
            {
                ram.spr[a1 + off::FALL_RATE] = 0x80;
            }
            stubs.InitSpawned(ram, a1, spawn.type);
            ram.spr[a1 + off::COMBAT] |= 0x01;
            ram.spr[a1 + off::INTERACT] |= 0x80;
            ram.spr[a1 + off::INIT_INTERACT] |= 0x80;
            last_spawned = static_cast<int>(a1 / SPRITE) - 1;
            return last_spawned;
        }
        int LastSpawned() const override { return last_spawned; }
        void ScreenShake() override
        {
            stubs.ScreenShake(ram);
            ram.rng = static_cast<uint16_t>(ram.rng + stubs.shake_frames);
        }
        void EnemyPlayInput(int body, uint32_t sequence) override
        {
            (void)At(body);
            stubs.PlaybackInput(ram, static_cast<uint8_t>(sequence));
        }
        void TileSwap(uint16_t swap) override { stubs.TileSwap(ram, static_cast<uint8_t>(swap)); }
        void WriteCram(uint8_t entry, uint16_t colour) override { stubs.WriteCram(ram, entry, colour); }
        void LoadPal3Low() override { stubs.LoadPal3Low(ram); }

    private:
        static uint32_t At(int body) { return body == world::PLAYER ? 0 : static_cast<uint32_t>(body + 1) * SPRITE; }
        AiRam& ram;
        Stubs& stubs;
        std::vector<AiRam> marks;
        int last_spawned = world::NOBODY; // (CB12B)
    };

    // A case: the RAM to start from, and the ticks to run (the frame's ClearSpriteActions between)
    struct Case
    {
        AiRam ram;
        int ticks = 1;
    };

    // The states the corpus draws AIState from: idle, chase, every attack state and some no routine
    // sets (each falls into a branch of the code's)
    inline const std::vector<uint8_t>& States()
    {
        static const std::vector<uint8_t> states = {0x00, 0x10, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x2F, 0x30, 0x33,
                                                    0x01, 0x03, 0x0F, 0x11, 0x14, 0x40, 0x7F, 0x80, 0xF4, 0xFF};
        return states;
    }

    // A random case: the player somewhere, the sprite around it (most within the routines' rings),
    // every facing, a state, AnimPhase, the hurt bit, Action1's airborne bits, the hurt timer, g_RNG;
    // aimed: g_RNG one whose first draw of range is target
    inline Case RandomCase(std::mt19937& rng, uint8_t state, int anim_phase = -1)
    {
        // mt19937's numbers are the same everywhere; the standard's distributions aren't (libstdc++'s
        // and Emscripten's libc++ differ), so the ranges are taken by hand
        const auto byte = [&](std::mt19937& g) { return static_cast<int>(g() & 0xFF); };
        Case c;
        AiRam& ram = c.ram;
        const auto r = [&](int lo, int hi) { return lo + static_cast<int>(rng() % static_cast<uint32_t>(hi - lo + 1)); };
        // The player: its centre and box (CalcSpriteHitbox's shape: the box around the centre)
        const uint16_t px = static_cast<uint16_t>(r(0x100, 0x500));
        const uint16_t py = static_cast<uint16_t>(r(0x100, 0x500));
        ram.SetW(off::CX, px);
        ram.SetW(off::CY, py);
        const int half = r(0, 12);
        ram.SetW(off::HXS, px - half);
        ram.SetW(off::HXE, px + half);
        ram.SetW(off::HYS, py - half);
        ram.SetW(off::HYE, py + half);
        const uint16_t pz = static_cast<uint16_t>(r(0, 0x80));
        ram.SetW(off::Z, pz);
        ram.SetW(off::HZE, pz + r(0, 0x40));
        // The sprite: near the player (a ring's edge as often as not), every facing
        const uint32_t a5 = SPRITE;
        const int spread = r(0, 3) == 0 ? 0x90 : (r(0, 1) ? 0x58 : 0x28);
        ram.SetW(a5 + off::CX, px + r(-spread, spread));
        ram.SetW(a5 + off::CY, py + r(-spread, spread));
        ram.spr[a5 + off::ROT] = static_cast<uint8_t>((r(0, 3) << 6) | r(0, 0x3F));
        const uint16_t z = static_cast<uint16_t>(pz + r(-0x30, 0x30));
        ram.SetW(a5 + off::Z, z);
        ram.SetW(a5 + off::HZE, z + r(0, 0x40));
        ram.SetW(a5 + off::DIALOGUE, ORC1_TYPE);
        ram.spr[a5 + off::AI_STATE] = state;
        ram.spr[a5 + off::ANIM_PHASE] = static_cast<uint8_t>(anim_phase >= 0 ? anim_phase : byte(rng));
        ram.spr[a5 + off::INTERACT] = static_cast<uint8_t>(byte(rng) & (r(0, 7) == 0 ? 0xFF : 0xFD));
        ram.SetW(a5 + off::QUEUED, static_cast<uint16_t>(r(0, 1) ? r(0, 0xFFFF) : (r(0, 3) << 4)));
        ram.SetW(a5 + off::ATTACK, static_cast<uint16_t>(r(0, 0x400)));
        ram.spr[a5 + off::SPEED] = static_cast<uint8_t>(r(0, 3));
        ram.hurt = static_cast<uint8_t>(r(0, 3) == 0 ? r(1, 0x40) : 0);
        ram.rng = static_cast<uint16_t>(r(0, 0xFFFF));
        c.ticks = r(0, 3) == 0 ? r(2, 40) : 1;
        return c;
    }

    // g_RNG values whose next draw of range gives target (GenerateRandomNumber), if any
    inline std::vector<uint16_t> AimedSeeds(uint16_t range, uint16_t target)
    {
        std::vector<uint16_t> seeds;
        for (uint32_t seed = 0; seed < 0x10000; ++seed)
        {
            AiRam ram;
            ram.rng = static_cast<uint16_t>(seed);
            if (Random(ram, range) == target)
            {
                seeds.push_back(static_cast<uint16_t>(seed));
            }
        }
        return seeds;
    }

    // Between ticks: the frame's ClearSpriteActions (QueuedAction's low byte, the walk and air bits,
    // as a stand-in) and the player's hurt timer counting down
    inline void BetweenTicks(AiRam& ram)
    {
        ram.spr[SPRITE + off::ACTION1] = static_cast<uint8_t>(ram.spr[SPRITE + off::ACTION1] & 0x30);
        if (ram.hurt)
        {
            ram.hurt = static_cast<uint8_t>(ram.hurt + 1) & 0x3F;
        }
    }

    // (CB10) Whether the routine's slot (1) is where UpdateEntities' list ends (its X byte negative:
    // tst.b X(a5); bmi, playerstats.asm:181-182), which no AI runs on
    inline bool ListEnds(const AiRam& ram) { return (ram.spr[SPRITE + off::X] & 0x80) != 0; }

    // The digest of runs: each run's log and the RAM it left
    struct Digest
    {
        uint64_t value = 1469598103934665603ull;
        void Add(const std::string& text)
        {
            for (const char c : text)
            {
                value = (value ^ static_cast<uint8_t>(c)) * 1099511628211ull;
            }
            value = (value ^ 0xFF) * 1099511628211ull;
        }
        void Add(const AiRam& ram) { Add(std::to_string(ram.Hash())); }
    };

    // A module's stock values (the six releases' entities/enemy_ai/<Module>.yaml: the AI bank is the
    // same bytes in all six), for the runs that have no ROM to read them from: liblandstalker's, from
    // the disassembly's operands (EnemyAi::StockParams)
    inline std::vector<std::pair<std::string, int64_t>> StockParams(const std::string& module)
    {
        return Landstalker::EnemyAi::StockParams(module);
    }

    // The quick corpus (ctest's, and the golden digest's): its cases from seed, n of them, every
    // state and AnimPhase in turn, with aimed seeds for the rolls every fourth
    inline std::vector<Case> QuickCorpus(uint32_t seed, int n)
    {
        std::mt19937 rng(seed);
        static const std::vector<std::pair<uint16_t, uint16_t>> aims = {{1000, 11}, {1000, 12}, {1000, 13}, {1000, 17}, {1000, 18},
                                                                        {1000, 19}, {100, 49},  {100, 50},  {100, 0},   {100, 99}};
        std::vector<std::vector<uint16_t>> seeds;
        for (const auto& [range, target] : aims)
        {
            seeds.push_back(AimedSeeds(range, target));
        }
        std::vector<Case> cases;
        for (int i = 0; i < n; ++i)
        {
            const uint8_t state = States()[static_cast<std::size_t>(i) % States().size()];
            Case c = RandomCase(rng, state, i % 256);
            if (i % 4 == 0)
            {
                const auto& pick = seeds[static_cast<std::size_t>(i / 4) % seeds.size()];
                c.ram.rng = pick[static_cast<std::size_t>(rng() % pick.size())];
            }
            cases.push_back(c);
        }
        return cases;
    }
}
