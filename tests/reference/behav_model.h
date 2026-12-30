// tests/reference/behav_model.h: the independent reference model of the game's behaviour-script
// interpreter, the test oracle for the engine's behaviour scripts (tests/scenario runs it with
// game_model.h's frame, ModelDriver.h). It was written straight from the disassembly, separately
// from the engine, and is kept here as it was written, below this comment (only its include of
// game_model.h, which sits beside it here, was simplified): no engine code reads it, and it holds
// no ROM data (the scripts come in as bytes: BehavRom). It models more commands than the engine
// runs in its first step; the scenario driver, not this model, decides which run (ModelDriver.h).
// Its self-test is behav_model_test.cpp (reference_behaviour_test). Do not "fix" it to agree with
// the engine: a disagreement is either an engine bug or a model bug to be settled against the asm.
//
// behav_model.h - independent reference model of the Landstalker behaviour-script
// interpreter (OnTick / ProcessNextCmd) and the step-1 commands: pause, goto,
// rotation, horizontal and vertical movement, speed, and the small flow/flag
// commands they chain with.
//
// Transliterated line by line from the disassembly (/home/hase/landstalker_disasm,
// paths below are relative to code/ unless stated). Struct offsets and constants
// come from include/structs/entity.inc and include/constants/*.inc.
//
// Builds on game_model.h (hit2/model): the sprite RAM (lsgm::Ram, 17 * $80 bytes,
// address = offset from Player_X), CollisionDetect, CalcSpriteHitbox,
// GetHighestFloorUnder, DespawnSpriteInPit, MoveSpriteOffscreen are reused from
// there and NOT re-derived.
//
// ROM model: SpriteBehaviourOffsets ($400 bytes of script lengths) is immediately
// followed by SpriteBehaviourTable (the script bytes) - both at the same address in
// every build (US/EUR/FR/DE/JP/BETA .lst: $9B058 / $9B458, verified). BehaviourLUTPtr
// in sprite RAM holds the real 68000 address, exactly as the game does; reads are
// served from the blob [offsets ++ table]. A read outside the blob (the game would
// read unrelated ROM) sets Ram::anomaly and returns 0.
//
// The code modelled here is identical in every build: the span EB_NULL ..
// InitSpawnedSprite is $17FE bytes in the US, JP and BETA listings (verified), and
// the only REGION conditional in spritebehaviours.asm is inside EB_Loot (not
// modelled). The per-release inputs are therefore data: the two ROM tables (JP's
// table is 8 bytes shorter: behaviourtable_jp.bin = 13054 bytes vs 13062).
//
// Header-only, C++20, standard library only (plus game_model.h).
#pragma once

#include "game_model.h"

#include <cstdint>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

namespace lsbm {
using namespace lsgm;

// ---------------------------------------------------------------------------
// Offsets / constants not already in game_model.h (include/structs/entity.inc)
// ---------------------------------------------------------------------------
namespace boff {
constexpr uint32_t BehaviourLUTIndex = 0x34, CurrentHealth = 0x3E;
constexpr uint32_t RenderFlags = 0x48, InitInteractFlags = 0x4C;
constexpr uint32_t TargetX = 0x5A, TargetY = 0x5C, RepeatPtr = 0x62, RepeatCount = 0x66;
constexpr uint32_t InitBehavParam = 0x6A, AnimFlags = 0x6F, InitBehaviourLUTPtr = 0x72;
// _saveInitState's copies (loadroomsprites.asm:524-537), which EB_ResetToInitParams and
// EB_MoveUpToInitPos read back
constexpr uint32_t InitX = 0x40, InitSubX = 0x42, InitRotAndSize = 0x44, InitTileSource = 0x46;
constexpr uint32_t InitAnimCtrl = 0x4A, InitZ = 0x52, InitCombatFlags = 0x68, InitGoldOrChestCont = 0x76;
constexpr uint32_t InitDialogue = 0x7A, MaxHealth = 0x7E;
// What GetEnemyStats (MakeHostile) writes besides those (entity.inc, ram.inc Sprite1_*)
constexpr uint32_t CurrentSubHealth = 0x3F, ItemDrop = 0x77, Defence = 0x7C;
}  // namespace boff

constexpr uint8_t RF_HIT_MAGIC = 0, RF_NOCLIP = 6, RF_LAYOUT_DIRTY = 7;  // RenderFlags bits
constexpr uint8_t AC_FRAME_DIRTY = 7;                                     // AnimCtrl bit
constexpr uint8_t IF_NO_DRAW = 6;                                         // InteractFlags bit
constexpr uint8_t FALLR_NO_GRAVITY = 7;                                   // FallRate bit
constexpr uint8_t TS_HFLIP = 3;                                           // TileSource bit
constexpr uint8_t AF_SINGLE_ORIENT = 4;                                   // AnimFlags bit
constexpr uint8_t CF_INVINCIBLE = 0, CF_WALK_BACKWARDS = 1;               // CombatFlags bits
constexpr uint8_t SpriteB_Mimic = 0x1B;                                   // constants/sprites.inc:28
constexpr uint8_t SPR_SMLFIREBALL = 0x87, SPR_IFRITFIREBALL = 0xA1, SPR_GOLAFIREBALL = 0xAC;  // entities.inc

// Behaviour command ids (constants/behaviours.inc)
enum : uint8_t {
    BHV_PAUSE = 0x00, BHV_MOVE_TIMED = 0x01, BHV_TURN_CW = 0x02, BHV_TURN_CCW = 0x03,
    BHV_TURN_NE = 0x04, BHV_TURN_SE = 0x05, BHV_TURN_SW = 0x06, BHV_TURN_NW = 0x07,
    BHV_SET_DIR_CW = 0x08, BHV_SET_DIR_CCW = 0x09, BHV_SET_DIR_NE = 0x0A, BHV_SET_DIR_SE = 0x0B,
    BHV_SET_DIR_SW = 0x0C, BHV_SET_DIR_NW = 0x0D, BHV_MAKE_VISIBLE = 0x0E, BHV_MAKE_INVISIBLE = 0x0F,
    BHV_MOVE_RELATIVE = 0x11, BHV_GOTO_INSTRUCTION = 0x12, BHV_MOVE_UNTIL_COLLISION = 0x13,
    BHV_TURN_RANDOM = 0x14, BHV_SET_DIR_RANDOM = 0x15, BHV_TURN_RANDOM_IMM = 0x17,
    BHV_TURN_CW_IMM = 0x18, BHV_TURN_CCW_IMM = 0x19, BHV_TURN_NE_IMM = 0x1A, BHV_TURN_SE_IMM = 0x1B,
    BHV_TURN_SW_IMM = 0x1C, BHV_TURN_NW_IMM = 0x1D, BHV_FREEZE = 0x1E, BHV_SET_SPEED_1 = 0x1F,
    BHV_SET_SPEED_2 = 0x20, BHV_SET_SPEED_4 = 0x21, BHV_SET_SPEED_8 = 0x22, BHV_TURN_180 = 0x23,
    BHV_SET_DIR_180 = 0x24, BHV_TURN_180_IMM = 0x25, BHV_FOLLOW_PLAYER_JUMP = 0x26, BHV_JUMP = 0x27,
    BHV_ENABLE_ROTATION = 0x28, BHV_DISABLE_ROTATION = 0x29, BHV_MOVE_RANDOM_TIME = 0x2A,
    BHV_FOLLOW_PLAYER_NO_JUMP = 0x2C, BHV_MOVE_UP_RELATIVE = 0x30, BHV_MOVE_DOWN_RELATIVE = 0x31,
    BHV_FLEE_PLAYER = 0x33, BHV_PLAYBACK_INPUT = 0x34, BHV_RESET_PLAYBACK = 0x35, BHV_LOCK_PLAYER_INPUT = 0x37, BHV_ENABLE_GRAVITY = 0x38, BHV_DISABLE_GRAVITY = 0x39,
    BHV_MOVE_UP_TIMED = 0x3A, BHV_MOVE_DOWN_TIMED = 0x3B, BHV_MOVE_UP_ABSOLUTE = 0x3C,
    BHV_MOVE_DOWN_ABSOLUTE = 0x3D, BHV_MOVE_UP_UNTIL_COLLISION = 0x3F,
    BHV_MOVE_DOWN_UNTIL_COLLISION = 0x40, BHV_MOVE_TO_XY_POS_IMM = 0x4B, BHV_MOVE_TO_Z_POS_IMM = 0x4C,
    BHV_RESET_TO_INIT_PARAMS = 0x4D, BHV_MOVE_NO_CLIP = 0x4F, BHV_MOVE_UP_TO_INIT_POS = 0x56, BHV_UPDATE_SPRITE_FACING = 0x58, BHV_SET_TARGET_POSITION = 0x5B,
    BHV_MOVE_TO_TARGET_POSITION = 0x5C, BHV_REPEAT_BEGIN = 0x5D, BHV_REPEAT_END = 0x5E,
    // The second batch's
    BHV_DESPAWN_ENTITY = 0x3E, BHV_HIDE = 0x44, BHV_SHOW_WHEN_COLLISION_CLEAR = 0x45,
    BHV_WAIT_SPRITE_NOT_HOSTILE = 0x47, BHV_SET_ENTITY_SPEED = 0x48, BHV_MAKE_HOSTILE = 0x51,
    BHV_ROTATE_PLAYER = 0x50, BHV_MAKE_NON_HOSTILE = 0x52, BHV_DISABLE_WALK_BACKWARDS = 0x53, BHV_ENABLE_WALK_BACKWARDS = 0x54,
    BHV_DECAY_FLASH = 0x5F, BHV_FLASH_SPIN_APPEAR = 0x60, BHV_FLASH_SPIN_DISAPPEAR = 0x61, BHV_PLAY_SOUND = 0x62,
    // The carry's (button actions step 5-6)
    BHV_ITEM = 0x2E, BHV_THROWN_ITEM = 0x2F, BHV_PUT_DOWN_ITEM = 0x32, BHV_SPECIAL_ANIMATION = 0x55,
    BHV_LAST = 0x67,  // last entry of _cmdTable (spritebehaviourjumptable.asm:121)
};

constexpr uint32_t kSpriteBehaviourOffsets = 0x0009B058;  // every build's .lst
constexpr uint32_t kSpriteBehaviourTable = 0x0009B458;    // = Offsets + $400

// ---------------------------------------------------------------------------
// ROM: SpriteBehaviourOffsets ++ SpriteBehaviourTable
// ---------------------------------------------------------------------------
struct BehavRom {
    uint32_t base = kSpriteBehaviourOffsets;
    std::vector<uint8_t> bytes;  // $400 length bytes, then the script table

    static BehavRom FromParts(std::vector<uint8_t> offsets, const std::vector<uint8_t>& table) {
        offsets.resize(0x400, 0);
        BehavRom r;
        r.bytes = std::move(offsets);
        r.bytes.insert(r.bytes.end(), table.begin(), table.end());
        return r;
    }
    // Test helper: scripts[i] becomes behaviour i (its length goes to offsets[i]).
    static BehavRom FromScripts(const std::vector<std::vector<uint8_t>>& scripts) {
        std::vector<uint8_t> offs, table;
        for (const auto& s : scripts) {
            offs.push_back(uint8_t(s.size()));
            table.insert(table.end(), s.begin(), s.end());
        }
        return FromParts(offs, table);
    }
    static bool Load(const std::string& offsetsPath, const std::string& tablePath, BehavRom& out) {
        std::ifstream fo(offsetsPath, std::ios::binary), ft(tablePath, std::ios::binary);
        if (!fo || !ft) return false;
        std::vector<uint8_t> o((std::istreambuf_iterator<char>(fo)), {});
        std::vector<uint8_t> t((std::istreambuf_iterator<char>(ft)), {});
        if (o.size() != 0x400) return false;
        out = FromParts(o, t);
        return true;
    }
};

// ---------------------------------------------------------------------------
// RAM: lsgm::Ram plus the globals the behaviour code touches
// ---------------------------------------------------------------------------
struct BRam : Ram {
    BehavRom rom;
    uint16_t rng = 0;               // g_RNG $FF0FAA
    uint8_t behavPhaseStagger = 0;  // g_BehavPhaseStagger $FF1838
    // Routines outside this model's scope, as hooks (default: recorded in log).
    std::function<void(BRam&, uint32_t a5)> runEnemyAI;     // j_RunEnemyAI (UpdateEntities)
    std::function<void(BRam&, uint8_t d0)> playbackInput;   // PlaybackInput (EB_PlaybackInput, EB_LockPlayerInput)
    // Unmodelled command: return true to continue the chain (bra ProcessNextCmd).
    std::function<bool(BRam&, uint32_t a5, uint8_t cmd)> unmodelled;
    // The release's (ValidateSpritePosition reads ROM $FF: EB_ResetToInitParams)
    Config config = Config::US();
    // EnemyStats (loadroomsprites.asm GetEnemyStats: 6-byte {type, health, defence, gold,
    // attack, item} records, $FF-terminated), per-release ROM data; empty = no entry for any type
    std::vector<uint8_t> enemyStats;
    // g_SoundQueue (4 words), as trap #0 fills it (Trap00Handler, startup.asm:276-293)
    uint16_t soundQueue[4] = {0, 0, 0, 0};
    int chainLimit = 4096;  // the game would hang past this (e.g. "12 00" = goto self)
    int lastChain = 0;      // handlers dispatched in the last ProcessNextCmd

    uint8_t romB(uint32_t addr) {
        uint32_t i = addr - rom.base;
        if (addr < rom.base || i >= rom.bytes.size()) { anomaly = true; return 0; }
        return rom.bytes[i];
    }
};

inline uint32_t rl(const Ram& r, uint32_t a) { return (uint32_t(r.w(a)) << 16) | r.w(a + 2); }
inline void wl(Ram& r, uint32_t a, uint32_t v) { r.sw(a, uint16_t(v >> 16)); r.sw(a + 2, uint16_t(v)); }
inline void bset(Ram& r, uint32_t a, int bit) { r.sb(a, uint8_t(r.b(a) | (1u << bit))); }
inline void bclr(Ram& r, uint32_t a, int bit) { r.sb(a, uint8_t(r.b(a) & ~(1u << bit))); }
inline void bchg(Ram& r, uint32_t a, int bit) { r.sb(a, uint8_t(r.b(a) ^ (1u << bit))); }

// ---------------------------------------------------------------------------
// GenerateRandomNumber, system/systemutil.asm:171-179
// returns d7 (long, after swap): low word = (seed' * d6.w) >> 16
// ---------------------------------------------------------------------------
inline uint32_t GenerateRandomNumber(BRam& m, uint16_t d6) {
    uint32_t d7 = m.rng;                               // :172
    d7 = d7 * 13u;                                     // :173 mulu.w #$D
    d7 = (d7 & 0xFFFF0000u) | uint16_t(d7 + 7);        // :174 addi.w #7 (word)
    d7 &= 0xFFFFu;                                     // :175
    m.rng = uint16_t(d7);                              // :176
    d7 = uint32_t(uint16_t(d7)) * uint32_t(d6);        // :177 mulu.w d6,d7
    return (d7 >> 16) | (d7 << 16);                    // :178 swap
}

// ---------------------------------------------------------------------------
// LoadSpriteBehaviour, sprites/loadspritebehaviour.asm:38-57
// ---------------------------------------------------------------------------
inline void LoadSpriteBehaviour(BRam& m, uint32_t a5) {
    uint32_t a1 = m.rom.base;                              // :39 lea SpriteBehaviourOffsets
    uint32_t d1 = 0;                                       // :40
    uint16_t d0 = m.w(a5 + boff::BehaviourLUTIndex);       // :41
    if (d0 != 0) {                                         // :42
        d0 = uint16_t(d0 - 1);                             // :43
        for (;;) {                                         // :45-49 dbf
            d1 += m.romB(a1++);
            if (d0-- == 0) break;
        }
    }
    a1 = kSpriteBehaviourTable + d1;                       // :52-53
    wl(m, a5 + off::BehaviourLUTPtr, a1);                  // :54
    m.sb(a5 + off::BehavCmd, m.romB(a1));                  // :55
    m.sb(a5 + off::BehavParam, m.romB(a1 + 1));            // :56
}

// LoadNextCmd, spritebehaviours.asm:31-37 (d0 = signed long advance)
inline void LoadNextCmd(BRam& m, uint32_t a5, int32_t d0) {
    uint32_t a6 = rl(m, a5 + off::BehaviourLUTPtr) + uint32_t(d0);  // :32-33
    wl(m, a5 + off::BehaviourLUTPtr, a6);                            // :34
    m.sb(a5 + off::BehavCmd, m.romB(a6));                            // :35
    m.sb(a5 + off::BehavParam, m.romB(a6 + 1));                      // :36
}

// ---------------------------------------------------------------------------
// SetSpriteRotationAnimFlags, maps/loadroomsprites.asm:283-326 (a1, d1 = facing)
// ---------------------------------------------------------------------------
inline void SetSpriteRotationAnimFlags(BRam& m, uint32_t a1, uint8_t d1) {
    uint8_t d2 = 0;                                                    // :284
    uint8_t d0 = d1;                                                   // :285
    d1 = uint8_t((d1 + 0x40) & 0x80);                                  // :286-287
    if (d1 != 0 && !btstb(m.b(a1 + off::InteractFlags), IF_NO_ROTATE))  // :288-290
        d2 = 4;                                                        // :291
    if (m.b(a1 + boff::AnimFlags) == 0x03) d2 = uint8_t(d2 + 8);       // :294-296
    uint8_t g = m.b(a1 + off::SpriteGraphic);
    if (g == SpriteB_Mimic || g == SpriteB_Mushroom) {                 // :299-300, :310-311
        m.sw(a1 + off::AnimationFrame, g == SpriteB_Mimic ? 0x0000 : 0x000C);  // :301 / :312
        m.sw(a1 + off::AnimationIndex, 0x0018);                        // :304 _initAmbush
        m.sb(a1 + off::AIState, 0x10);                                 // :305
        m.sb(a1 + off::CombatFlags, 0x40);                             // :306
        return;
    }
    m.sw(a1 + off::AnimationIndex, sext8(d2));                         // :316-317
    m.sw(a1 + off::AnimationFrame, 0);                                 // :318
    if (!btstb(m.b(a1 + boff::AnimFlags), AF_SINGLE_ORIENT)) {         // :319-320
        d0 = uint8_t((d0 & 0x40) >> 3);                                // :321-322
        m.sb(a1 + off::TileSource, uint8_t((m.b(a1 + off::TileSource) & ~(1u << TS_HFLIP)) | d0));  // :323-324
    }
}

// RefreshSpriteFacing, spritebehaviours.asm:479-485
inline void RefreshSpriteFacing(BRam& m, uint32_t a5) {
    uint8_t d1 = m.b(a5 + off::RotationAndSize) & DIR_MASK;            // :480-481
    SetSpriteRotationAnimFlags(m, a5, d1);                             // :482-483
    bset(m, a5 + off::AnimCtrl, AC_FRAME_DIRTY);                       // :484
    bset(m, a5 + boff::RenderFlags, RF_LAYOUT_DIRTY);                  // :485
}
// RefreshFacingIfRotatable, spritebehaviours.asm:464-469
inline void RefreshFacingIfRotatable(BRam& m, uint32_t a5) {
    if (btstb(m.b(a5 + off::InteractFlags), IF_NO_ROTATE)) return;    // :465-466
    RefreshSpriteFacing(m, a5);                                        // :467
}

// ---------------------------------------------------------------------------
// CheckSpriteWallSW/NE/NW/SE, gamelogic/collision.asm:253-333 (a0 = a5 = entity)
// ---------------------------------------------------------------------------
struct SpriteWallResult {
    bool carry = false;  // blocked
    uint8_t d0 = 0;      // the blocking cell & $6F (valid when carry)
};
namespace detail {
inline SpriteWallResult SWallProbeY(BRam& m, uint32_t a5, uint16_t d2, uint8_t d0in) {
    SpriteWallResult o;
    o.d0 = d0in;
    if (btstb(m.b(a5 + off::GroundHeight), 4)) return o;            // :262-263 raft track -> _swallPass
    uint16_t d1 = m.w(a5 + off::HitBoxXStart);                      // :264
    uint16_t d4 = m.w(a5 + off::HitBoxXEnd);                        // :265
    d1 >>= 3; d4 >>= 3;                                             // :266-267
    d1 = uint16_t((d1 & 0xFF00) | (d1 & 0xFE));                     // :268
    d4 = uint16_t((d4 & 0xFF00) | (d4 & 0xFE));                     // :269
    d4 = uint16_t(d4 - d1);                                         // :270
    d4 >>= 1;                                                       // :271
    uint16_t d3 = uint16_t(m.w(a5 + off::Z) >> 4);                  // :272-273
    d2 >>= 4;                                                       // :275
    d2 = Mul148(m, d2);                                             // :276
    uint16_t a6 = uint16_t(kHeightMapLo + d2 + d1);                 // :274,277-278
    const uint8_t mask = 0x6F;                                      // :279
    if (d4 > 0x100) { m.anomaly = true; d4 = 0; }                   // dbf on a wrapped count
    for (int n = d4; n >= 0; --n) {                                 // :281-287
        o.d0 = m.hm(a6) & mask;                                     // :282-283
        if (uint8_t(d3) < o.d0) { o.carry = true; return o; }       // :284-285 cmp.b d0,d3; bcs
        a6 = uint16_t(a6 + 2);                                      // :286
    }
    return o;                                                       // :289-290 tst.b d0 (carry clear)
}
inline SpriteWallResult SWallProbeX(BRam& m, uint32_t a5, uint16_t d2, uint8_t d0in) {
    SpriteWallResult o;
    o.d0 = d0in;
    if (btstb(m.b(a5 + off::GroundHeight), 4)) return o;            // :305-306
    uint16_t d1 = m.w(a5 + off::HitBoxYStart);                      // :307
    uint16_t d4 = m.w(a5 + off::HitBoxYEnd);                        // :308
    d1 >>= 4; d4 >>= 4;                                             // :309-310
    d4 = uint16_t(d4 - d1);                                         // :311
    uint16_t d3 = uint16_t(m.w(a5 + off::Z) >> 4);                  // :312-313
    d1 = Mul148(m, d1);                                             // :315
    uint16_t a6 = uint16_t(kHeightMapLo + d1);                      // :314,316
    d2 >>= 3;                                                       // :317
    d2 = uint16_t((d2 & 0xFF00) | (d2 & 0xFE));                     // :318
    a6 = uint16_t(a6 + d2);                                         // :319
    const uint8_t mask = 0x6F;                                      // :320
    if (d4 > 0x100) { m.anomaly = true; d4 = 0; }
    for (int n = d4; n >= 0; --n) {                                 // :322-328
        o.d0 = m.hm(a6) & mask;                                     // :323-324
        if (uint8_t(d3) < o.d0) { o.carry = true; return o; }       // :325-326
        a6 = uint16_t(a6 + 0x94);                                   // :327
    }
    return o;                                                       // :329
}
}  // namespace detail
inline SpriteWallResult CheckSpriteWallSW(BRam& m, uint32_t a5, uint8_t d0 = 0) { return detail::SWallProbeY(m, a5, m.w(a5 + off::HitBoxYEnd), d0); }    // :253-255
inline SpriteWallResult CheckSpriteWallNE(BRam& m, uint32_t a5, uint8_t d0 = 0) { return detail::SWallProbeY(m, a5, m.w(a5 + off::HitBoxYStart), d0); }  // :258-259
inline SpriteWallResult CheckSpriteWallNW(BRam& m, uint32_t a5, uint8_t d0 = 0) { return detail::SWallProbeX(m, a5, m.w(a5 + off::HitBoxXStart), d0); }  // :296-298
inline SpriteWallResult CheckSpriteWallSE(BRam& m, uint32_t a5, uint8_t d0 = 0) { return detail::SWallProbeX(m, a5, m.w(a5 + off::HitBoxXEnd), d0); }    // :301-302

// ---------------------------------------------------------------------------
// ApplyContactDamage, spritebehaviours.asm:197-238 (a5 mover, a0 = touched sprite)
// returns true = carry set = pass through; false = solid (d7 = $FF)
// ---------------------------------------------------------------------------
inline bool ApplyContactDamage(BRam& m, uint32_t a5, uint32_t a0) {
    if (m.b(a5 + off::InteractFlags) & 0x80) {                          // :198-199
        if (a0 == kPlayer) {                                            // :200-201
            if (m.playerHurtTimer != 0) return false;                   // :202-203
            uint8_t d7 = uint8_t((m.b(a5 + off::RotationAndSize) >> 6) | 0x40);  // :204-206
            m.playerPendingHit = d7;                                    // :207
            m.sw(kPlayer + off::AttackStrength, m.w(a5 + off::AttackStrength));  // :208
            uint8_t t = m.b(a5 + off::SpriteType);
            if (t == SPR_SMLFIREBALL || t == SPR_IFRITFIREBALL || t == SPR_GOLAFIREBALL)  // :209-214
                bset(m, kPlayer + boff::RenderFlags, RF_HIT_MAGIC);     // :217
            return false;                                               // :219-222 _cdSolid
        }
        if (m.b(a5 + off::SpriteType) == SPR_GOLAFIREBALL &&            // :225-226
            m.b(a0 + off::SpriteType) == SPR_GOLAFIREBALL)              // :227-228
            return true;                                                // :229 -> _cdPass
        return false;
    }
    if (a0 != kPlayer) return false;                                    // :232-233 _cdPassive
    if (m.b(a5 + off::BehavCmd) != BHV_MOVE_TO_TARGET_POSITION) return false;  // :234-235
    return true;                                                        // :237-238
}

// ---------------------------------------------------------------------------
// MoveSpriteForward / MoveSpriteForwardNoClip, spritebehaviours.asm:100-437
// ---------------------------------------------------------------------------
struct MoveResult {
    bool carry = false;  // blocked (the step was reverted)
    uint8_t d7 = 0;      // when blocked: $00 = wall, $FF = sprite
    uint8_t d1 = 0;      // when wall-blocked: the blocking cell & $6F (low byte of d1)
    uint32_t a0 = 0;     // when sprite-blocked: the sprite touched; when wall-blocked: a5
};

namespace detail {
// One direction of _moveFwd. axisX: X (SE/NW) else Y (NE/SW); neg: decreasing (NE/NW).
inline MoveResult MoveDir(BRam& m, uint32_t a5, bool axisX, bool neg) {
    MoveResult o;
    const uint32_t lead = axisX ? (neg ? off::HitBoxXStart : off::HitBoxXEnd)
                                : (neg ? off::HitBoxYStart : off::HitBoxYEnd);
    const uint32_t s0 = axisX ? off::HitBoxXStart : off::HitBoxYStart;
    const uint32_t s1 = axisX ? off::HitBoxXEnd : off::HitBoxYEnd;
    const uint32_t centre = axisX ? off::CentreX : off::CentreY;
    const uint32_t sub = axisX ? off::SubX : off::SubY;
    const uint32_t cell = axisX ? off::X : off::Y;
    const int bit = axisX ? (neg ? ACTB_WALK_NW : ACTB_WALK_SE) : (neg ? ACTB_WALK_NE : ACTB_WALK_SW);
    auto speed = [&] { return uint16_t(m.w(a5 + off::StateFlags) & 0x000F); };  // move.w StateFlags; andi.w #$F
    auto step = [&](uint32_t f, bool fwd) {
        uint16_t d = speed();
        bool sub_ = (neg == fwd);
        m.sw(a5 + f, uint16_t(sub_ ? m.w(a5 + f) - d : m.w(a5 + f) + d));
    };

    uint16_t d1 = m.w(a5 + lead);                                 // NE :126, SE :242, SW :308, NW :374
    step(s0, true); step(s1, true);                               // :127-130 etc.
    bool apply = btstb(m.b(a5 + boff::RenderFlags), RF_NOCLIP);   // :131-132 -> _xxApply
    if (!apply) {
        uint16_t d0 = m.w(a5 + lead);                             // :133
        uint8_t n = uint8_t(d0) & 0x08, p = uint8_t(d1) & 0x08;   // :134-135
        // NE/NW: cmp.b d0,d1; bcc _collide (:136-137, :382-383) -> probe when old < new
        // SE/SW: cmp.b d0,d1; bls _collide (:248-249, :314-315) -> probe when old > new
        bool probe = neg ? (p < n) : (p > n);
        bool blockedByWall = false;
        if (probe) {
            SpriteWallResult w;                                   // :138-140 movea.l a5,a0; jsr
            if (axisX) w = neg ? CheckSpriteWallNW(m, a5, n) : CheckSpriteWallSE(m, a5, n);
            else w = neg ? CheckSpriteWallNE(m, a5, n) : CheckSpriteWallSW(m, a5, n);
            if (w.carry) {
                o.d7 = 0;                                         // :141 clr.b d7
                o.d1 = w.d0;                                      // :142 move.b d0,d1
                o.a0 = a5;
                blockedByWall = true;                             // :143 bra _xxRevert
            }
        }
        if (!blockedByWall) {
            CollResult c = CollisionDetect(m, uint16_t(a5));      // _xxCollide :157-161
            o.a0 = c.a0;
            if (c.carry) {
                if (ApplyContactDamage(m, a5, c.a0)) apply = true;  // _xxContact :145-147
                else o.d7 = 0xFF;                                   // :219-220
            } else {
                apply = true;
            }
        }
        if (!apply) {                                             // _xxRevert :149-155
            step(s0, false); step(s1, false);
            o.carry = true;
            return o;
        }
    }
    // _xxApply (:163-179 NE, :279-295 SE, :345-361 SW, :411-427 NW)
    uint16_t d0 = m.w(a5 + centre);
    d1 = d0;
    uint16_t d2 = speed();
    d0 = uint16_t(neg ? d0 - d2 : d0 + d2);
    m.sw(a5 + centre, d0);
    m.sb(a5 + sub, uint8_t(d0) & 0x0F);
    uint8_t n = uint8_t(d0) & 0x08, p = uint8_t(d1) & 0x08;
    // NE/NW: cmp.b d0,d1; bcc _flags  -> cross when old < new
    // SE/SW: cmp.b d1,d0; bcc _flags  -> cross when new < old
    bool cross = neg ? (p < n) : (n < p);
    if (cross) {
        m.sb(a5 + cell, uint8_t(neg ? m.b(a5 + cell) - 1 : m.b(a5 + cell) + 1));
        int16_t dh = axisX ? 2 : 0x94;
        m.sw(a5 + off::HeightmapOffset, uint16_t(m.w(a5 + off::HeightmapOffset) + (neg ? -dh : dh)));
        m.sw(a5 + off::GroundHeight, m.hmWord(m.w(a5 + off::HeightmapOffset)));  // movea.w; move.w (a6)
    }
    if (!btstb(m.b(a5 + off::QueuedAction), ACTBH_RIDING)) {      // _xxFlags
        bset(m, a5 + off::Action1, bit);
        bset(m, a5 + off::MovedDirFlags, bit);
    }
    o.carry = false;                                              // _xxDone: tst.b d0
    return o;
}
}  // namespace detail

// _moveFwd dispatch, spritebehaviours.asm:116-123
inline MoveResult MoveFwd(BRam& m, uint32_t a5) {
    uint8_t d0 = m.b(a5 + off::RotationAndSize) & DIR_MASK;
    if (d0 == DIR_NE) return detail::MoveDir(m, a5, false, true);
    if (d0 > DIR_SW) return detail::MoveDir(m, a5, true, true);   // NW
    if (d0 == DIR_SW) return detail::MoveDir(m, a5, false, false);
    return detail::MoveDir(m, a5, true, false);                   // SE
}
// MoveSpriteForward, spritebehaviours.asm:113-114
inline MoveResult MoveSpriteForward(BRam& m, uint32_t a5) {
    bclr(m, a5 + boff::RenderFlags, RF_NOCLIP);
    return MoveFwd(m, a5);
}
// MoveSpriteForwardNoClip, spritebehaviours.asm:100-104 (bclr leaves carry)
inline MoveResult MoveSpriteForwardNoClip(BRam& m, uint32_t a5) {
    bset(m, a5 + boff::RenderFlags, RF_NOCLIP);
    MoveResult r = MoveFwd(m, a5);
    bclr(m, a5 + boff::RenderFlags, RF_NOCLIP);
    return r;
}

// ---------------------------------------------------------------------------
// Vertical movement helpers, spritebehaviours.asm:1518-1714
// ---------------------------------------------------------------------------
// RaiseSpriteZ :1529-1544; returns false when Speed == 0 (_rzAbort pops the caller)
inline bool RaiseSpriteZ(BRam& m, uint32_t a5) {
    uint16_t d0 = m.b(a5 + off::Speed);                          // :1530-1531
    if (d0 == 0) return false;                                   // :1532
    m.sw(a5 + off::HitBoxZEnd, uint16_t(m.w(a5 + off::HitBoxZEnd) + d0));  // :1533
    uint32_t z = uint32_t(m.w(a5 + off::Z)) + d0;                // :1534
    m.sw(a5 + off::Z, uint16_t(z));
    if (z > 0xFFFF) bchg(m, a5 + off::InteractFlags, IF_NO_DRAW);  // :1535-1536 bcc; bchg
    return true;
}
// UndoRaiseSpriteZ :1518-1522
inline void UndoRaiseSpriteZ(BRam& m, uint32_t a5) {
    uint16_t d0 = m.b(a5 + off::Speed);
    m.sw(a5 + off::Z, uint16_t(m.w(a5 + off::Z) - d0));
    m.sw(a5 + off::HitBoxZEnd, uint16_t(m.w(a5 + off::HitBoxZEnd) - d0));
}
// LowerSpriteZ :1609-1624
inline bool LowerSpriteZ(BRam& m, uint32_t a5) {
    uint16_t d0 = m.b(a5 + off::Speed);                          // :1610-1611
    if (d0 == 0) return false;                                   // :1612
    m.sw(a5 + off::HitBoxZEnd, uint16_t(m.w(a5 + off::HitBoxZEnd) - d0));  // :1613
    uint16_t z = m.w(a5 + off::Z);
    m.sw(a5 + off::Z, uint16_t(z - d0));                         // :1614
    if (z < d0) bchg(m, a5 + off::InteractFlags, IF_NO_DRAW);    // :1615-1616 (borrow)
    return true;
}
// UndoLowerSpriteZ :1570-1574
inline void UndoLowerSpriteZ(BRam& m, uint32_t a5) {
    uint16_t d0 = m.b(a5 + off::Speed);
    m.sw(a5 + off::Z, uint16_t(m.w(a5 + off::Z) + d0));
    m.sw(a5 + off::HitBoxZEnd, uint16_t(m.w(a5 + off::HitBoxZEnd) + d0));
}
// CheckZMoveCollision :1582-1605; true = carry = blocked
inline bool CheckZMoveCollision(BRam& m, uint32_t a5) {
    CollResult c = CollisionDetect(m, uint16_t(a5));             // :1583-1585
    if (!c.carry) return false;                                  // :1586 -> _zcClear
    if (!(m.b(a5 + off::InteractFlags) & 0x80)) return true;     // :1587-1588 -> _zcBlocked
    if (c.a0 == kPlayer) {                                       // :1589-1590
        m.playerPendingHit = 0x80;                               // :1591
        m.sw(kPlayer + off::AttackStrength, m.w(a5 + off::AttackStrength));  // :1592
        return true;
    }
    if (m.b(a5 + off::SpriteType) == SPR_GOLAFIREBALL &&         // :1599-1602
        m.b(c.a0 + off::SpriteType) == SPR_GOLAFIREBALL)
        return false;
    return true;
}
// MoveSpriteDownToFloor :1688-1714; true = carry = landed/blocked (step undone)
inline bool MoveSpriteDownToFloor(BRam& m, uint32_t a5) {
    uint16_t d7 = m.w(a5 + off::Z);                              // :1689-1690
    uint16_t d4 = GetHighestFloorUnder(m, a5, d7).d4;            // :1691
    uint16_t d0 = m.b(a5 + off::Speed);                          // :1692-1693
    m.sw(a5 + off::HitBoxZEnd, uint16_t(m.w(a5 + off::HitBoxZEnd) - d0));  // :1694
    uint16_t z = m.w(a5 + off::Z);
    m.sw(a5 + off::Z, uint16_t(z - d0));                         // :1695
    bool landed = z < d0;                                        // :1696 bcs
    if (!landed) landed = CheckZMoveCollision(m, a5);            // :1697-1700
    if (!landed) landed = d4 > m.w(a5 + off::Z);                 // :1708-1710 cmp.w Z,d4; bhi
    if (landed) { UndoLowerSpriteZ(m, a5); return true; }        // :1702-1705
    bset(m, a5 + off::Action1, ACTB_FALL);                       // :1711
    return false;                                                // :1712-1713
}

// ---------------------------------------------------------------------------
// Steering shared by FollowPlayerStep / FleePlayer / MoveToTargetPosition,
// spritebehaviours.asm:1006-1302. d2/d3 = wanted X/Y directions ($FF = none).
// ---------------------------------------------------------------------------
namespace detail {
inline void SetDir(BRam& m, uint32_t a5, uint8_t v) {  // andi.b #$3F,RotSize; or.b v,RotSize
    m.sb(a5 + off::RotationAndSize, uint8_t((m.b(a5 + off::RotationAndSize) & 0x3F) | v));
}
inline void FlipDir(BRam& m, uint32_t a5) {            // eori.b #DIR_FLIP,RotSize
    m.sb(a5 + off::RotationAndSize, uint8_t(m.b(a5 + off::RotationAndSize) ^ DIR_FLIP));
}
inline uint8_t Ror2(uint8_t v) { return uint8_t((v >> 2) | (v << 6)); }
// The ledge/jump test after a blocked step (_xmLedgeChk/_xmJumpChk :1031-1055 and
// its copies _ty* :1080-1106, _ym* :1170-1194, _tx* :1219-1245).
// true = rts (jumping or jump started); false = take the fallback.
inline bool BlockedJump(BRam& m, uint32_t a5, const MoveResult& mv) {
    if (mv.d7 != 0) {                                                   // tst.b d7
        uint16_t d7 = uint16_t(m.w(mv.a0 + off::HitBoxZEnd) - m.w(a5 + off::Z));
        if (d7 > 0x0010) return false;                                  // cmpi.w #$10; bhi
    } else {
        uint16_t d1 = mv.d1 & 0x004F;                                   // andi.w #$4F,d1
        uint16_t d0 = uint16_t((m.w(a5 + off::Z) >> 4) + 1);            // lsr.w #4; addq.w #1
        if (uint16_t(d1 - d0) != 0) return false;
    }
    if (btstb(m.b(a5 + off::Action1), ACTB_FALL)) return false;
    if (btstb(m.b(a5 + off::Action1), ACTB_JUMP)) return true;
    bset(m, a5 + off::JumpRate, 7);
    return true;
}
}  // namespace detail

// _steerToTarget :1006-1295 (also _mttDispatch :923-930, same dispatch)
inline void SteerToTarget(BRam& m, uint32_t a5, uint8_t d2, uint8_t d3) {
    using namespace detail;
    uint8_t d4 = m.b(a5 + off::RotationAndSize) & DIR_MASK;             // :1007-1008
    auto Try = [&] { return MoveSpriteForward(m, a5); };                // TryStepForward :1299-1302

    auto fwdXMatch = [&] {                                              // :1028-1073
        MoveResult mv = Try();
        if (!mv.carry) return;
        if (BlockedJump(m, a5, mv)) return;
        d3 &= 0x80; SetDir(m, a5, d3);                                  // _xmSideStep :1058-1060
        if (!Try().carry) return;
        d3 ^= DIR_FLIP; d3 &= 0xC0; SetDir(m, a5, d3);                  // :1063-1066
        if (!Try().carry) return;
        d2 ^= DIR_FLIP; d2 &= 0xC0; SetDir(m, a5, d2);                  // :1069-1073
        Try();
    };
    auto turnToY = [&] {                                                // :1075-1123
        if (d3 == 0xFF) { LoadNextCmd(m, a5, 2); return; }              // :1076-1077 _loadNext2
        SetDir(m, a5, d3);                                              // :1078-1079
        MoveResult mv = Try();
        if (!mv.carry) return;
        if (BlockedJump(m, a5, mv)) return;
        SetDir(m, a5, d4);                                              // _tyFallback :1109-1110
        if (!Try().carry) return;
        d3 &= 0xC0; SetDir(m, a5, d3); FlipDir(m, a5);                  // :1113-1116
        if (!Try().carry) return;
        d4 &= 0xC0; SetDir(m, a5, d4); FlipDir(m, a5);                  // :1119-1123
        Try();
    };
    auto xOpposed = [&] {                                               // :1125-1151
        if (d3 == 0xFF) d3 = uint8_t(Ror2(m.vblankCounterLow) & 0xC0);  // :1126-1130
        d3 &= 0x80; SetDir(m, a5, d3);                                  // _xoTryY :1133-1135
        if (!Try().carry) return;
        d4 &= 0xC0; SetDir(m, a5, d4);                                  // :1138-1140
        if (!Try().carry) return;
        SetDir(m, a5, d4); FlipDir(m, a5);                              // :1143-1145
        if (!Try().carry) return;
        SetDir(m, a5, d3); FlipDir(m, a5);                              // :1148-1151
        Try();
    };
    auto fwdYMatch = [&] {                                              // :1167-1212
        MoveResult mv = Try();
        if (!mv.carry) return;
        if (BlockedJump(m, a5, mv)) return;
        d2 |= 0x40; d2 &= 0xC0; SetDir(m, a5, d2);                      // _ymSideStep :1197-1200
        if (!Try().carry) return;
        d2 ^= DIR_FLIP; SetDir(m, a5, d2);                              // :1203-1205
        if (!Try().carry) return;
        d3 ^= DIR_FLIP; d3 &= 0xC0; SetDir(m, a5, d3);                  // :1208-1212
        Try();
    };
    auto turnToX = [&] {                                                // :1214-1262
        if (d2 == 0xFF) { LoadNextCmd(m, a5, 2); return; }              // :1215-1216
        SetDir(m, a5, d2);                                              // :1217-1218
        MoveResult mv = Try();
        if (!mv.carry) return;
        if (BlockedJump(m, a5, mv)) return;
        SetDir(m, a5, d4);                                              // _txFallback :1248-1249
        if (!Try().carry) return;
        d2 &= 0xC0; SetDir(m, a5, d2); FlipDir(m, a5);                  // :1252-1255
        if (!Try().carry) return;
        d4 &= 0xC0; SetDir(m, a5, d4); FlipDir(m, a5);                  // :1258-1262
        Try();
    };
    auto yOpposed = [&] {                                               // :1264-1293
        if (d2 == 0xFF) d2 = uint8_t(Ror2(m.vblankCounterLow) & 0xC0);  // :1265-1269
        d2 |= 0x40; d2 &= 0xC0; SetDir(m, a5, d2);                      // _yoTryX :1272-1275
        if (!Try().carry) return;
        d4 &= 0xC0; SetDir(m, a5, d4);                                  // :1278-1280
        if (!Try().carry) return;
        d4 &= 0xC0; SetDir(m, a5, d4); FlipDir(m, a5);                  // :1283-1286
        if (!Try().carry) return;
        d2 &= 0xC0; SetDir(m, a5, d2); FlipDir(m, a5);                  // :1289-1293
        Try();
    };

    if (d4 == DIR_NE) {                                                 // _steerNE :1153-1158
        if (d3 == 0x00) return fwdYMatch();
        if (d3 == 0x80) return yOpposed();
        return turnToX();
    }
    if (d4 < DIR_SW) {                                                  // _steerSE :1021-1026
        if (d2 == 0x40) return fwdXMatch();
        if (d2 == 0xC0) return xOpposed();
        return turnToY();
    }
    if (d4 == DIR_SW) {                                                 // _steerSW :1160-1165
        if (d3 == 0x80) return fwdYMatch();
        if (d3 == 0x00) return yOpposed();
        return turnToX();
    }
    if (d2 == 0xC0) return fwdXMatch();                                 // _steerNW :1014-1019
    if (d2 == 0x40) return xOpposed();
    return turnToY();
}

// FollowPlayerStep, spritebehaviours.asm:958-1004
inline void FollowPlayerStep(BRam& m, uint32_t a5) {
    uint16_t px = m.w(kPlayer + off::CentreX), py = m.w(kPlayer + off::CentreY);  // :959-960
    uint16_t d0 = m.w(a5 + off::CentreX), d1 = m.w(a5 + off::CentreY);           // :961-962
    uint8_t d2, d3;
    d0 = uint16_t(d0 - px);                                             // :963
    if (d0 == 0) d2 = 0xFF;                                             // :964, :975
    else if (!(d0 & 0x8000)) d2 = DIR_NW;                               // :965, :971
    else { d0 = uint16_t(-d0); d2 = DIR_SE; }                           // :966-968
    d1 = uint16_t(d1 - py);                                             // :978
    if (d1 == 0) d3 = 0xFF;                                             // :979, :990
    else if (!(d1 & 0x8000)) d3 = 0x00;                                 // :980, :986
    else { d1 = uint16_t(-d1); d3 = DIR_SW; }                           // :981-983
    if (!(uint8_t(d0) > 0x0F) && !(uint8_t(d1) > 0x0F)) {               // _fpNearChk :993-996 (byte compares)
        if (d2 != 0xFF) d2 ^= DIR_FLIP;                                 // :997-999
        if (d3 != 0xFF) d3 ^= DIR_FLIP;                                 // :1002-1004
    }
    SteerToTarget(m, a5, d2, d3);
}

// ---------------------------------------------------------------------------
// Command handlers. Return true = the handler branches back to ProcessNextCmd
// (same tick); false = rts (tick ends for this entity).
// ---------------------------------------------------------------------------
inline bool Next1(BRam& m, uint32_t a5) { LoadNextCmd(m, a5, 1); return true; }  // ProcessNextCmdImmediately_1 :17-20
inline bool Next2(BRam& m, uint32_t a5) { LoadNextCmd(m, a5, 2); return true; }  // ProcessNextCmdImmediately_2 :24-27
inline uint8_t Param(const BRam& m, uint32_t a5) { return m.b(a5 + off::BehavParam); }
inline uint8_t DecParam(BRam& m, uint32_t a5) {  // subq.b #1,BehavParam(a5)
    uint8_t v = uint8_t(Param(m, a5) - 1);
    m.sb(a5 + off::BehavParam, v);
    return v;
}

// $00 EB_Pause :40-47
inline bool EB_Pause(BRam& m, uint32_t a5) {
    if (DecParam(m, a5) == 0) LoadNextCmd(m, a5, 2);
    return false;
}
// $01 EB_MoveTimed :65-72
inline bool EB_MoveTimed(BRam& m, uint32_t a5) {
    MoveSpriteForward(m, a5);
    if (DecParam(m, a5) != 0) return false;
    return Next2(m, a5);
}
// $2A EB_MoveRandomTime :51-62, then falls into EB_MoveTimed
inline bool EB_MoveRandomTime(BRam& m, uint32_t a5) {
    uint16_t d6 = Param(m, a5);                                         // :52-53
    uint32_t d7 = GenerateRandomNumber(m, d6);                          // :54
    uint32_t a6 = rl(m, a5 + off::BehaviourLUTPtr);                     // :55
    d6 = m.romB(a6 + 2);                                                // :56-57
    d6 = uint16_t(d6 - uint16_t(d7));                                   // :58
    d6 = uint16_t((d6 & 0xFF00) | uint8_t(d6 + 1));                     // :59 addq.b
    m.sb(a5 + off::BehavParam, uint8_t(d6));                            // :60
    wl(m, a5 + off::BehaviourLUTPtr, a6 + 1);                           // :61
    m.sb(a5 + off::BehavCmd, BHV_MOVE_TIMED);                           // :62
    return EB_MoveTimed(m, a5);
}
// $11 EB_MoveRelative :75-84
inline bool EB_MoveRelative(BRam& m, uint32_t a5) {
    if (MoveSpriteForward(m, a5).carry) return false;
    if (DecParam(m, a5) == 0) LoadNextCmd(m, a5, 2);
    return false;
}
// $4F EB_MoveNoClip :87-96
inline bool EB_MoveNoClip(BRam& m, uint32_t a5) {
    if (MoveSpriteForwardNoClip(m, a5).carry) return false;
    if (DecParam(m, a5) == 0) LoadNextCmd(m, a5, 2);
    return false;
}
// $13 EB_MoveUntilCollision :787-793
inline bool EB_MoveUntilCollision(BRam& m, uint32_t a5) {
    if (!MoveSpriteForward(m, a5).carry) return false;
    return Next1(m, a5);
}
// $12 EB_GoToInstruction :796-801
inline bool EB_GoToInstruction(BRam& m, uint32_t a5) {
    int32_t d0 = int8_t(Param(m, a5));                                  // :797-799 ext.w; ext.l
    LoadNextCmd(m, a5, d0);                                             // :800
    return true;                                                        // :801
}

// Set-direction primitives :512-550 (each consumes a 1-byte record, no refresh)
inline void EB_SetDirCW(BRam& m, uint32_t a5) {                         // $08 :512-519
    uint8_t d0 = m.b(a5 + off::RotationAndSize);
    m.sb(a5 + off::RotationAndSize, uint8_t(d0 & ~DIR_MASK));
    d0 = uint8_t((d0 + 0x40) & 0xC0);
    m.sb(a5 + off::RotationAndSize, uint8_t(m.b(a5 + off::RotationAndSize) | d0));
    LoadNextCmd(m, a5, 1);
}
inline void EB_SetDirCCW(BRam& m, uint32_t a5) {                        // $09 :521-528
    uint8_t d0 = m.b(a5 + off::RotationAndSize);
    m.sb(a5 + off::RotationAndSize, uint8_t(d0 & ~DIR_MASK));
    d0 = uint8_t((d0 - 0x40) & 0xC0);
    m.sb(a5 + off::RotationAndSize, uint8_t(m.b(a5 + off::RotationAndSize) | d0));
    LoadNextCmd(m, a5, 1);
}
inline void EB_SetDirAbs(BRam& m, uint32_t a5, uint8_t dir) {           // $0A-$0D :530-550
    if (dir == DIR_NW) {                                                // $0D :547-549 ori.b only
        m.sb(a5 + off::RotationAndSize, uint8_t(m.b(a5 + off::RotationAndSize) | DIR_NW));
    } else {
        m.sb(a5 + off::RotationAndSize, uint8_t(m.b(a5 + off::RotationAndSize) & ~DIR_MASK));
        if (dir) m.sb(a5 + off::RotationAndSize, uint8_t(m.b(a5 + off::RotationAndSize) | dir));
    }
    LoadNextCmd(m, a5, 1);
}
inline void EB_SetDirRandom(BRam& m, uint32_t a5) {                     // $15 :560-567
    uint8_t d7 = uint8_t(GenerateRandomNumber(m, 0x0100)) & 0xC0;       // :561-563
    m.sb(a5 + off::RotationAndSize, uint8_t((m.b(a5 + off::RotationAndSize) & ~DIR_MASK) | d7));  // :564-565
    LoadNextCmd(m, a5, 1);
}
inline void EB_SetDir180(BRam& m, uint32_t a5) {                        // $24 :578-581
    m.sb(a5 + off::RotationAndSize, uint8_t(m.b(a5 + off::RotationAndSize) ^ DIR_FLIP));
    LoadNextCmd(m, a5, 1);
}

// $5B EB_SetTargetPosition :866-875
inline bool EB_SetTargetPosition(BRam& m, uint32_t a5) {
    uint32_t a6 = rl(m, a5 + off::BehaviourLUTPtr);
    m.sb(a5 + boff::TargetX, m.romB(a6 + 1));
    m.sb(a5 + boff::TargetX + 1, m.romB(a6 + 2));
    m.sb(a5 + boff::TargetY, m.romB(a6 + 3));
    m.sb(a5 + boff::TargetY + 1, m.romB(a6 + 4));
    LoadNextCmd(m, a5, 5);
    return true;
}
// $5C EB_MoveToTargetPosition :879-930
inline bool EB_MoveToTargetPosition(BRam& m, uint32_t a5) {
    uint16_t d2 = m.w(a5 + boff::TargetX), d3 = m.w(a5 + boff::TargetY);   // :880-881
    uint16_t d0 = m.w(a5 + off::CentreX), d1 = m.w(a5 + off::CentreY);     // :882-883
    d0 &= 0xFFFC; d1 &= 0xFFFC; d2 &= 0xFFFC; d3 &= 0xFFFC;                 // :884-887
    if (d0 == d2 && d1 == d3) return Next1(m, a5);                          // :888-891
    uint8_t x, y;
    d0 = uint16_t(d0 - d2);                                                 // _mttDeltas :894
    if (d0 == 0) x = 0xFF;                                                  // :895, :906
    else if (!(d0 & 0x8000)) x = DIR_NW;                                    // :896, :902
    else x = DIR_SE;                                                        // :897-899
    d1 = uint16_t(d1 - d3);                                                 // :909
    if (d1 == 0) y = 0xFF;                                                  // :910, :921
    else if (!(d1 & 0x8000)) y = 0x00;                                      // :911, :917
    else y = DIR_SW;                                                        // :912-914
    SteerToTarget(m, a5, x, y);                                             // _mttDispatch :924-930
    return false;
}
// $2C EB_FollowPlayerNoJump :933-938
inline bool EB_FollowPlayerNoJump(BRam& m, uint32_t a5) {
    if (DecParam(m, a5) == 0) return Next2(m, a5);                          // :934-935 -> _nextCmd2
    FollowPlayerStep(m, a5);                                                // :936
    bclr(m, a5 + off::JumpRate, 7);                                         // :937
    return false;
}
// $26 EB_FollowPlayerWithJump :941-946
inline bool EB_FollowPlayerWithJump(BRam& m, uint32_t a5) {
    if (DecParam(m, a5) != 0) { FollowPlayerStep(m, a5); return false; }   // :942-943
    return Next2(m, a5);                                                    // :945-946
}
// $33 EB_FleePlayer :827-862
inline bool EB_FleePlayer(BRam& m, uint32_t a5) {
    if (DecParam(m, a5) == 0) return Next2(m, a5);                          // :828-829
    uint16_t d0 = uint16_t(m.w(a5 + off::CentreX) - m.w(kPlayer + off::CentreX));  // :830, :832
    uint16_t d1 = uint16_t(m.w(a5 + off::CentreY) - m.w(kPlayer + off::CentreY));  // :831, :847
    uint8_t x = d0 == 0 ? 0xFF : (!(d0 & 0x8000) ? DIR_SE : DIR_NW);        // :833-844
    uint8_t y = d1 == 0 ? 0xFF : (!(d1 & 0x8000) ? DIR_SW : 0x00);          // :848-859
    SteerToTarget(m, a5, x, y);                                             // :862
    return false;
}

// $30/$3A/$31/$3B/$3C/$3D/$3F/$40 vertical movement :1503-1686
inline bool EB_MoveUpRelative(BRam& m, uint32_t a5) {                       // $30 :1503-1515
    if (!RaiseSpriteZ(m, a5)) return false;
    if (CheckZMoveCollision(m, a5)) { UndoRaiseSpriteZ(m, a5); return false; }
    bset(m, a5 + off::Action1, ACTB_JUMP);
    if (DecParam(m, a5) == 0) LoadNextCmd(m, a5, 2);
    return false;
}
inline bool EB_MoveUpTimed(BRam& m, uint32_t a5) {                          // $3A :1546-1551
    if (!RaiseSpriteZ(m, a5)) return false;
    if (!CheckZMoveCollision(m, a5)) bset(m, a5 + off::Action1, ACTB_JUMP);
    else UndoRaiseSpriteZ(m, a5);
    if (DecParam(m, a5) == 0) LoadNextCmd(m, a5, 2);
    return false;
}
inline bool EB_MoveDownRelative(BRam& m, uint32_t a5) {                     // $31 :1555-1567
    if (!LowerSpriteZ(m, a5)) return false;
    if (CheckZMoveCollision(m, a5)) { UndoLowerSpriteZ(m, a5); return false; }
    bset(m, a5 + off::Action1, ACTB_FALL);
    if (DecParam(m, a5) == 0) LoadNextCmd(m, a5, 2);
    return false;
}
inline bool EB_MoveDownTimed(BRam& m, uint32_t a5) {                        // $3B :1626-1631
    if (!LowerSpriteZ(m, a5)) return false;
    if (!CheckZMoveCollision(m, a5)) bset(m, a5 + off::Action1, ACTB_FALL);
    else UndoLowerSpriteZ(m, a5);
    if (DecParam(m, a5) == 0) LoadNextCmd(m, a5, 2);
    return false;
}
inline bool EB_MoveUpAbsolute(BRam& m, uint32_t a5) {                       // $3C :1634-1645
    if (!RaiseSpriteZ(m, a5)) return false;
    if (CheckZMoveCollision(m, a5)) { UndoRaiseSpriteZ(m, a5); return false; }
    bset(m, a5 + off::Action1, ACTB_JUMP);
    if (m.w(a5 + off::Z) < uint16_t(Param(m, a5))) return false;            // cmp.w d1,d0; bcs
    LoadNextCmd(m, a5, 2);
    return false;
}
inline bool EB_MoveDownAbsolute(BRam& m, uint32_t a5) {                     // $3D :1648-1659
    if (!LowerSpriteZ(m, a5)) return false;
    if (CheckZMoveCollision(m, a5)) { UndoLowerSpriteZ(m, a5); return false; }
    bset(m, a5 + off::Action1, ACTB_FALL);
    if (m.w(a5 + off::Z) > uint16_t(Param(m, a5))) return false;            // cmp.w d1,d0; bhi
    LoadNextCmd(m, a5, 2);
    return false;
}
inline bool EB_MoveUpUntilCollision(BRam& m, uint32_t a5) {                 // $3F :1663-1673
    if (!RaiseSpriteZ(m, a5)) return false;
    if (!CheckZMoveCollision(m, a5)) { bset(m, a5 + off::Action1, ACTB_JUMP); return false; }
    UndoRaiseSpriteZ(m, a5);
    LoadNextCmd(m, a5, 1);
    return false;
}
inline bool EB_MoveDownUntilCollision(BRam& m, uint32_t a5) {               // $40 :1676-1683
    if (MoveSpriteDownToFloor(m, a5)) LoadNextCmd(m, a5, 1);
    return false;
}
// $4B EB_MoveToXYPosImmediate :1850-1858
inline bool EB_MoveToXYPosImmediate(BRam& m, uint32_t a5) {
    m.sb(a5 + off::X, Param(m, a5));
    m.sb(a5 + off::Y, m.romB(rl(m, a5 + off::BehaviourLUTPtr) + 2));
    CalcSpriteHitbox(m, a5);
    LoadNextCmd(m, a5, 3);
    return true;
}
// $4C EB_MoveToZPosImmediate :1861-1867
inline bool EB_MoveToZPosImmediate(BRam& m, uint32_t a5) {
    m.sw(a5 + off::Z, Param(m, a5));
    CalcSpriteHitbox(m, a5);
    return Next2(m, a5);
}
// LookupSpriteAnimFlags, sprites/spriteanimation.asm:420-440: AnimFlags from the SpriteAnimFlags
// table by SpriteGraphic, or $01 while AnimCtrl's low bits are 0. The table isn't modelled: the
// graphic's flags are taken to be those AnimFlags holds, as InitialiseSprites looked them up for the
// same graphic (nothing modelled changes SpriteGraphic or AnimFlags but this).
inline void LookupSpriteAnimFlags(BRam& m, uint32_t a1) {
    if (a1 >= kEndOfSpriteTable) { m.anomaly = true; return; }                  // not a sprite
    if ((m.b(a1 + off::AnimCtrl) & 0x7F) == 0) m.sb(a1 + boff::AnimFlags, 0x01);  // :421-423, :435-439
}
// $4D EB_ResetToInitParams :1871-1900
inline bool EB_ResetToInitParams(BRam& m, uint32_t a5) {
    m.sw(a5 + off::X, m.w(a5 + boff::InitX));                                  // :1872 X, Y
    m.sw(a5 + off::SubX, m.w(a5 + boff::InitSubX));                            // :1873 SubX, SubY
    m.sw(a5 + off::RotationAndSize, m.w(a5 + boff::InitRotAndSize));          // :1874 and Height
    m.sb(a5 + off::TileSource, uint8_t(m.b(a5 + off::TileSource) & 0x1F));    // :1875
    m.sb(a5 + off::TileSource, uint8_t(m.b(a5 + off::TileSource) | m.b(a5 + boff::InitTileSource)));  // :1876-1877
    m.sw(a5 + off::AnimCtrl, m.w(a5 + boff::InitAnimCtrl));                    // :1878 and SpriteGraphic
    m.sb(a5 + off::InteractFlags, m.b(a5 + boff::InitInteractFlags));         // :1879
    m.sw(a5 + off::Z, m.w(a5 + boff::InitZ));                                  // :1880
    m.sb(a5 + off::GoldOrChestContents, m.b(a5 + boff::InitGoldOrChestCont)); // :1881
    m.sb(a5 + off::CombatFlags, m.b(a5 + boff::InitCombatFlags));             // :1882
    m.sw(a5 + off::Dialogue, m.w(a5 + boff::InitDialogue));                    // :1883
    m.sw(a5 + boff::CurrentHealth, m.w(a5 + boff::MaxHealth));                 // :1884
    m.sb(a5 + off::AIState, 0);                                                // :1885
    LookupSpriteAnimFlags(m, a5);                                              // :1886-1887
    CalcSpriteHitbox(m, a5);                                                   // :1888
    if (ValidateSpritePosition(m, m.config, a5).carry) {                       // :1889-1890
        bset(m, a5 + off::StateFlags, SF_HIDDEN);                              // :1891
        return false;                                                          // :1892
    }
    bclr(m, a5 + off::StateFlags, SF_HIDDEN);                                  // :1895
    m.sw(a5 + off::QueuedAction, 0);                                           // :1896
    m.sw(a5 + off::PrevAction, 0xFFFF);                                        // :1897
    m.sw(a5 + off::AnimationFrame, 0);                                         // :1898
    m.sw(a5 + off::AnimationIndex, 0);                                         // :1899
    return Next1(m, a5);                                                       // :1900
}
// $56 EB_MoveUpToInitPos :2014-2032
inline bool EB_MoveUpToInitPos(BRam& m, uint32_t a5) {
    if (!RaiseSpriteZ(m, a5)) return false;                                    // :2015
    if (CheckZMoveCollision(m, a5)) {                                          // :2016-2017
        uint16_t d0 = m.b(a5 + off::Speed);                                    // _muiSink :2025-2029
        m.sw(a5 + off::Z, uint16_t(m.w(a5 + off::Z) + d0));
        m.sw(a5 + off::HitBoxZEnd, uint16_t(m.w(a5 + off::HitBoxZEnd) + d0));
        return false;                                                          // :2031-2032
    }
    bset(m, a5 + off::Action1, ACTB_JUMP);                                     // :2018
    if (m.w(a5 + off::Z) < m.w(a5 + boff::InitZ)) return false;                // :2019-2021 bcs
    LoadNextCmd(m, a5, 1);                                                     // :2022-2023
    return false;
}

// $5D EB_RepeatBegin :2239-2248
inline bool EB_RepeatBegin(BRam& m, uint32_t a5) {
    uint8_t d0 = Param(m, a5);
    if (d0 != 0) m.sb(a5 + boff::RepeatCount, d0);
    wl(m, a5 + boff::RepeatPtr, rl(m, a5 + off::BehaviourLUTPtr) + 2);
    return Next2(m, a5);
}
// $5E EB_RepeatEnd :2251-2258
inline bool EB_RepeatEnd(BRam& m, uint32_t a5) {
    uint8_t c = uint8_t(m.b(a5 + boff::RepeatCount) - 1);
    m.sb(a5 + boff::RepeatCount, c);
    if (c == 0) return Next1(m, a5);
    wl(m, a5 + off::BehaviourLUTPtr, rl(m, a5 + boff::RepeatPtr));
    LoadNextCmd(m, a5, 0);
    return true;
}


// ---------------------------------------------------------------------------
// The second batch of commands (spritebehaviours.asm)
// ---------------------------------------------------------------------------
// trap #0 with the word $FFFF (SND_LoadFromD0): d0.w into the first free g_SoundQueue slot, or
// over the last when all four are taken (Trap00Handler, startup.asm:276-293: dbeq leaves a0 past
// the 4th slot, move.w d1,-2(a0))
inline void QueueSound(BRam& m, uint16_t d1) {
    for (int i = 0; i < 4; ++i)
        if (m.soundQueue[i] == 0) { m.soundQueue[i] = d1; return; }
    m.soundQueue[3] = d1;
}
// GetEnemyStats, maps/loadroomsprites.asm:468-503 (a1), with ItemDropProbabilityLookup :513-521
inline void GetEnemyStats(BRam& m, uint32_t a1) {
    static constexpr uint16_t kDropLookup[8] = {0x0040, 0x0080, 0x0100, 0x0200, 0x0400, 0x0800, 0x0000, 0x0001};
    const uint8_t type = m.b(a1 + off::SpriteType);                            // :469
    for (std::size_t i = 0; i < m.enemyStats.size() && m.enemyStats[i] != 0xFF; i += 6) {  // :472-475, :505-507
        if (i + 6 > m.enemyStats.size()) { m.anomaly = true; return; }
        const uint8_t* e = &m.enemyStats[i];
        if (e[0] != type) continue;                                            // :476-477
        m.sb(a1 + boff::CurrentHealth, e[1]);                                  // :478
        if (e[1] == 0xFF) bset(m, a1 + off::CombatFlags, CF_INVINCIBLE);        // :479-481
        m.sb(a1 + boff::CurrentSubHealth, 0);                                  // :484
        m.sw(a1 + boff::Defence, uint16_t(uint16_t(e[2]) << 7));               // :485-488
        m.sb(a1 + off::GoldOrChestContents, e[3]);                             // :489
        m.sw(a1 + off::AttackStrength, uint16_t(uint16_t(e[4] & 0x7F) << 8));  // :490-494 (lsl.w of the clr.w'd d0)
        const uint8_t idx = uint8_t(((e[5] & 0xC0) >> 5) | ((e[4] & 0x80) >> 4));  // :495-502
        m.sw(a1 + off::ItemDropProbability, kDropLookup[idx >> 1]);            // :503 (word table, d0 a byte offset)
        m.sb(a1 + boff::ItemDrop, uint8_t(e[5] & 0x3F));                       // :504-505
        return;
    }
}
// $0E/$0F are in Dispatch (:583-589). $44 EB_Hide :1793-1795
inline bool EB_Hide(BRam& m, uint32_t a5) {
    bset(m, a5 + off::StateFlags, SF_HIDDEN);
    return Next1(m, a5);
}
// $45 EB_ShowWhenCollisionClear :1798-1807: its own box against every other sprite, the player
// included, solid ones only (CheckForCollision, collision.asm:55-97, d0 = its struct offset)
inline bool EB_ShowWhenCollisionClear(BRam& m, uint32_t a5) {
    if (CheckForCollision(m, uint16_t(a5)).carry) return false;               // :1799-1802, :1806-1807
    bclr(m, a5 + off::StateFlags, SF_HIDDEN);                                  // :1803
    return Next1(m, a5);                                                       // :1804
}
// $47 EB_WaitSpriteNotHostile :1810-1820: room slot BehavParam (Sprite1 + param * $80)
inline bool EB_WaitSpriteNotHostile(BRam& m, uint32_t a5) {
    const uint32_t a6 = kSprite1 + uint32_t(Param(m, a5)) * SPRITE_SIZE;       // :1811-1814
    if (a6 >= kEndOfSpriteTable) m.anomaly = true;                             // past the table: other RAM
    if (m.b(a6 + off::InteractFlags) & 0x80) return false;                     // :1815-1816, :1819-1820
    return Next2(m, a5);                                                       // :1817
}
// $48 EB_SetEntitySpeed :1823-1833: room slot BehavParam's Speed = the record's third byte
inline bool EB_SetEntitySpeed(BRam& m, uint32_t a5) {
    const uint32_t slot = Param(m, a5);                                        // :1824-1825
    const uint8_t d7 = m.romB(rl(m, a5 + off::BehaviourLUTPtr) + 2);           // :1826-1827
    const uint32_t a6 = kSprite1 + slot * SPRITE_SIZE;                         // :1828-1829
    if (a6 >= kEndOfSpriteTable) m.anomaly = true;
    else m.sb(a6 + off::Speed, d7);                                            // :1830
    LoadNextCmd(m, a5, 3);                                                     // :1831-1832
    return true;                                                               // :1833
}
// $51 EB_MakeHostile :1935-1940 / $52 EB_MakeNonHostile :1943-1946: InteractFlags and
// InitInteractFlags bit 7 (the latter UpdateEntities reads every tick: RunEnemyAI from then on)
inline bool EB_MakeHostile(BRam& m, uint32_t a5) {
    bset(m, a5 + off::InteractFlags, IF_HOSTILE);
    bset(m, a5 + boff::InitInteractFlags, IF_HOSTILE);
    GetEnemyStats(m, a5);
    return Next1(m, a5);
}
inline bool EB_MakeNonHostile(BRam& m, uint32_t a5) {
    bclr(m, a5 + off::InteractFlags, IF_HOSTILE);
    bclr(m, a5 + boff::InitInteractFlags, IF_HOSTILE);
    return Next1(m, a5);
}
// $3E EB_DespawnEntity :1950-1951: jmp j_HideSprite, whose rts ends the tick; the script stays on it
inline bool EB_DespawnEntity(BRam& m, uint32_t a5) {
    HideSprite(m, a5);
    return false;
}
// (CB10) $63 EB_ProjectileMove :2102-2128: a step; a wall, or a sprite of another SpriteType,
// despawns it (movem; bsr EB_DespawnEntity; rts: the tick ends), its own kind is flown through;
// BehavParam counts the ticks down, then ProcessNextCmdImmediately_2
inline bool ProjectileSameType(BRam& m, uint32_t a5, const MoveResult& mv) {
    return mv.d7 != 0 && m.b(a5 + off::SpriteType) == m.b(mv.a0 + off::SpriteType);  // _pmHit :2115-2119
}
inline bool ProjectileCount(BRam& m, uint32_t a5) {
    const uint8_t p = uint8_t(m.b(a5 + off::BehavParam) - 1);                      // _pmCount :2106-2108
    m.sb(a5 + off::BehavParam, p);
    return p == 0 ? Next2(m, a5) : false;
}
inline bool EB_ProjectileMove(BRam& m, uint32_t a5) {
    const MoveResult mv = MoveSpriteForward(m, a5);                                // :2103-2104
    if (mv.carry && !ProjectileSameType(m, a5, mv)) return EB_DespawnEntity(m, a5);  // _pmDespawn :2121-2124
    return ProjectileCount(m, a5);
}
// RotateFacingCW / RotateFacingCCW :2160-2174: the facing bits a quarter on, no animation
inline void RotateFacingQuarter(BRam& m, uint32_t a5, bool cw) {
    const uint8_t r = m.b(a5 + off::RotationAndSize);
    m.sb(a5 + off::RotationAndSize, uint8_t((r & 0x3F) | (uint8_t(r + (cw ? 0x40 : 0xC0)) & 0xC0)));
}
// $65 EB_ProjectileDiagRight :2133-2157, $66 EB_ProjectileDiagLeft :2178-2205: a step, then a
// second turned a quarter (CW for the right) and turned back. Blocked by its own kind: the second
// step again (_pdrStep2, from the facing it has then: the game loops while it meets its own kind).
// Blocked otherwise: _pdlDespawn's CW (the left's), _pdrDespawn's CCW, then _pmHit's despawn.
inline bool EB_ProjectileDiag(BRam& m, uint32_t a5, bool right) {
    MoveResult mv = MoveSpriteForward(m, a5);
    for (int guard = 0;; ++guard) {
        if (mv.carry && !ProjectileSameType(m, a5, mv)) {
            if (!right) RotateFacingQuarter(m, a5, true);                          // _pdlDespawn :2196
            RotateFacingQuarter(m, a5, false);                                     // _pdrDespawn :2155
            return EB_DespawnEntity(m, a5);
        }
        if (guard > 0x1000) { m.anomaly = true; return false; }                     // (boxed in by its own kind: the game hangs)
        RotateFacingQuarter(m, a5, right);                                         // _pdrStep2 :2137
        mv = MoveSpriteForward(m, a5);
        if (!mv.carry) break;
    }
    RotateFacingQuarter(m, a5, !right);                                            // :2140
    return ProjectileCount(m, a5);
}
// $67 EB_ProjectileLevel :2211-2232: a step, then MoveSpriteDownToFloor; a landing, or a step
// stopped but by its own kind, despawns it; it never moves on
inline bool EB_ProjectileLevel(BRam& m, uint32_t a5) {
    const MoveResult mv = MoveSpriteForward(m, a5);
    if (mv.carry) return ProjectileSameType(m, a5, mv) ? false : EB_DespawnEntity(m, a5);
    if (MoveSpriteDownToFloor(m, a5)) return EB_DespawnEntity(m, a5);
    return false;
}
// $5F EB_DecayFlash :2262-2279, DecayFlashFrames :2282-2283: the count goes up first; at each tick
// in the table IF_NO_DRAW flips, and the script moves on (LoadNextCmd 2, tick over) at the entry
// two before the table's end ($4C: cmpi.b #$FF,1(a0) with a0 already past the match), so $54 is
// never reached: 27 flips, the visibility ends the other way round from how it started
inline bool EB_DecayFlash(BRam& m, uint32_t a5) {
    static constexpr uint8_t kFrames[] = {0x08, 0x09, 0x10, 0x11, 0x17, 0x18, 0x1D, 0x1E, 0x22, 0x23, 0x26, 0x27,
        0x29, 0x2A, 0x2B, 0x2D, 0x2E, 0x31, 0x32, 0x36, 0x37, 0x3C, 0x3D, 0x43, 0x44, 0x4B, 0x4C, 0x54, 0xFF, 0xFF};
    const uint8_t p = uint8_t(Param(m, a5) + 1);                                // :2263
    m.sb(a5 + off::BehavParam, p);
    for (std::size_t i = 0; kFrames[i] != 0xFF; ++i) {                          // _dfScan :2266-2270
        if (kFrames[i] != p) continue;
        bchg(m, a5 + off::InteractFlags, IF_NO_DRAW);                           // :2271
        if (kFrames[i + 2] == 0xFF) LoadNextCmd(m, a5, 2);                      // :2272-2275
        return false;
    }
    return false;                                                               // _dfRts :2278
}
// $60 EB_FlashSpinAppear :2287-2311 / $61 EB_FlashSpinDisappear :2314-2326: on the ticks the
// count (before DecayFlash's increment) masks to 0, a clockwise quarter turn with the spawn pose
// for it (SetSpriteRotationAnimFlags) and RF_LAYOUT_DIRTY; then DecayFlash
inline bool FlashSpin(BRam& m, uint32_t a5, bool appear) {
    const uint8_t d0 = Param(m, a5);                                            // :2288
    uint8_t d1;
    if (appear) d1 = d0 < 0x2C ? 0x00 : d0 < 0x3C ? 0x01 : d0 < 0x46 ? 0x03 : 0x07;   // :2289-2298 (bcs: unsigned)
    else d1 = d0 < 0x2C ? 0x07 : d0 < 0x3C ? 0x03 : d0 < 0x46 ? 0x01 : 0x00;          // :2315-2326
    if ((d0 & d1) == 0) {                                                       // _fsStep :2300-2302
        uint8_t f = uint8_t((m.b(a5 + off::RotationAndSize) + 0x40) & 0xC0);    // :2303-2305
        m.sb(a5 + off::RotationAndSize, uint8_t((m.b(a5 + off::RotationAndSize) & ~DIR_MASK) | f));  // :2306-2307
        SetSpriteRotationAnimFlags(m, a5, f);                                   // :2308-2309 (d1 = the facing)
        bset(m, a5 + boff::RenderFlags, RF_LAYOUT_DIRTY);                       // :2310
    }
    return EB_DecayFlash(m, a5);                                                // :2302 / :2311
}
// $62 EB_PlaySound :2329-2333: trap #0 with d0.w: its low byte the param, its high byte left from
// ProcessNextCmd's lsl.w #2 of the command ($62 << 2 = $188: so $01)
// --- The carry's commands (button actions step 5-6) ---
// ThrowSpeedTable, SB:596-601 (the same in every release)
inline constexpr uint8_t kThrowSpeedTable[58] = {
    0x08, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x08, 0x08, 0x08, 0x08, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04,
    0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x01, 0x01, 0x01, 0x01, 0xFF};
constexpr uint8_t SF_SHOP_LIFTED = 3, CF_SHOP_PUTDOWN = 7, SpriteB_Vase = 0x59, FLOOR_COUNTER = 0x0E;
constexpr uint8_t SND_SpeakerPitch1 = 0x4B, SND_Thud = 0x6E;
// A trap #0 sound of the game's code (a dc.w SND_*), logged as a script's are
inline void CodeSound(BRam& m, uint8_t id) {
    QueueSound(m, id);
    m.log.push_back("Sound:" + std::to_string(id));
}
// SavedBehaviourLUTPtr, SavedBehavParam, SavedBehavCmd, SavedSpeed put back (SB:712-716, :769-773)
inline void RestoreSaved(BRam& m, uint32_t a5, bool speed) {
    wl(m, a5 + off::BehaviourLUTPtr, rl(m, a5 + off::SavedBehaviourLUTPtr));
    m.sb(a5 + off::BehavParam, m.b(a5 + off::SavedBehavParam));
    m.sb(a5 + off::BehavCmd, m.b(a5 + off::SavedBehavCmd));
    if (speed) m.sb(a5 + off::Speed, m.b(a5 + off::SavedSpeed));
}
// $10 EB_ThrownObject, $2F EB_ThrownItem, SB:612-741
inline bool EB_ThrownObject(BRam& m, uint32_t a5) {
    const uint8_t d0 = m.b(a5 + off::BehavParam);                                   // :613
    m.sb(a5 + off::BehavParam, uint8_t(d0 + 1));                                    // :614
    const bool lift = d0 < 3 || (d0 >= 0x17 && d0 < 0x1A);                          // :615-620
    if (lift && btstb(m.b(kPlayer + off::Action1), ACTB_JUMP)) {                    // :622-623
        uint16_t d1 = uint16_t(m.w(kPlayer + off::HitBoxZEnd) + 1);                 // :624-625
        m.sw(a5 + off::Z, d1);                                                      // :626
        d1 = uint16_t(d1 + m.b(a5 + off::Height) - 1);                              // :627-631
        m.sw(a5 + off::HitBoxZEnd, d1);                                             // :632
    }
    const int idx = int8_t(d0);                                                     // :635 ext.w
    if (idx < 0 || idx >= 58) m.anomaly = true;
    m.sb(a5 + off::Speed, idx >= 0 && idx < 58 ? kThrowSpeedTable[idx] : 0);        // :636-637
    const MoveResult mv = MoveSpriteForward(m, a5);                                 // :638
    if (mv.carry) {                                                                 // :639
        CodeSound(m, SND_SpeakerPitch1);                                            // :640-641
        if (mv.d7 != 0) {                                                           // :642-643
            const uint32_t a0 = mv.a0;
            const bool hostile = (m.b(a0 + off::InteractFlags) & 0x82) == 0x80;     // :644-647
            const bool invincible = btstb(m.b(a0 + off::CombatFlags), CF_INVINCIBLE);
            const bool permanent = m.w(a0 + off::ItemDropProbability) == 1 && m.b(a0 + off::GoldOrChestContents) == 0;
            if (hostile && !invincible && !permanent) m.log.push_back("ThrownObjectHit");  // :655-676 (combat's)
        }
        if (m.b(a5 + off::SpriteGraphic) == SpriteB_Vase) {                         // :678-679
            bclr(m, a5 + off::InteractFlags, IF_LIFTABLE);                          // :680
            m.sw(a5 + off::BehavParam, BHV_SPECIAL_ANIMATION);                      // :681
            m.sb(a5 + off::Speed, 0);                                               // :682
            return false;
        }
        m.sb(a5 + off::RotationAndSize, uint8_t(m.b(a5 + off::RotationAndSize) ^ DIR_FLIP));  // :685-686
    }
    const uint8_t p = m.b(a5 + off::BehavParam);                                    // :688-694
    const bool air = p >= 0x20 || (p < 0x17 && p >= 9);
    bool restore = air && (m.b(a5 + off::AnimAction1) & 0x30) == 0;                 // :733-737
    if (!restore) restore = p >= 0x39 || p == 0x17;                                 // :696-700
    if (!restore) return false;
    const uint8_t saved = m.b(a5 + off::SavedBehavCmd);                             // :702-710
    if (saved == BHV_THROWN_OBJECT || saved == BHV_PUT_DOWN_OBJECT || saved == BHV_PUT_DOWN_ITEM) {
        m.sw(a5 + off::BehavParam, 0);                                              // :719-720
        m.sb(a5 + off::Speed, 0);                                                   // :725
    } else if (saved == BHV_THROWN_ITEM) {
        m.sw(a5 + off::BehavParam, BHV_ITEM);                                       // :723
        m.sb(a5 + off::Speed, 0);
    } else {
        RestoreSaved(m, a5, true);                                                  // :711-717
    }
    return false;
}
// $16 EB_PutDownObject, $32 EB_PutDownItem, SB:747-781
inline bool EB_PutDownObject(BRam& m, uint32_t a5) {
    const uint8_t d0 = m.b(a5 + off::BehavParam);                                   // :748
    m.sb(a5 + off::BehavParam, uint8_t(d0 + 1));                                    // :749
    bool restore = false;
    if (d0 != 0) {                                                                  // :750-751
        if (d0 & 0x80) return false;                                                // :752
        restore = (m.b(a5 + off::AnimAction1) & 0x30) == 0;                         // :753-755
    }
    if (!restore) restore = MoveSpriteForward(m, a5).carry;                         // :757-759
    if (!restore) return false;
    const uint8_t saved = m.b(a5 + off::SavedBehavCmd);                             // :761-768
    if (saved == BHV_THROWN_OBJECT || saved == BHV_PUT_DOWN_OBJECT || saved == BHV_THROWN_ITEM) {
        m.sw(a5 + off::BehavParam, 0);                                              // :779
    } else if (saved == BHV_PUT_DOWN_ITEM) {
        m.sw(a5 + off::BehavParam, BHV_ITEM);                                       // :776
    } else {
        RestoreSaved(m, a5, true);                                                  // :769-774
    }
    return false;
}
// $2E EB_Item, SB:1449-1499 (RunShopItemPickUp and RunShopItemPutDown logged: g_ShopItemId left
// as the item, so never used up)
inline bool EB_Item(BRam& m, uint32_t a5) {
    if (btstb(m.b(a5 + off::StateFlags), SF_CARRIED)) {                             // :1450-1451
        if ((m.b(kPlayer + off::AnimAction1) & 0xC0) != 0xC0) return false;         // :1452-1455
        if (btstb(m.b(a5 + off::StateFlags), SF_SHOP_LIFTED)) return false;         // :1456-1457
        bset(m, a5 + off::StateFlags, SF_SHOP_LIFTED);
        m.log.push_back("RunShopItemPickUp:" + std::to_string(m.b(a5 + off::GoldOrChestContents)));  // :1458-1459
        if (m.b(a5 + off::GoldOrChestContents) & 0x80) MoveSpriteOffscreen(m, a5);  // :1460-1462 (head, carry: the player's)
        return false;
    }
    bclr(m, a5 + off::StateFlags, SF_SHOP_LIFTED);                                  // :1474
    const bool counter = (m.b(a5 + off::GroundType) & 0x3F) == FLOOR_COUNTER &&     // :1475-1478
                         !btstb(m.b(a5 + off::Action1), ACTB_FALL) &&               // :1479-1480
                         uint16_t(uint8_t(m.b(a5 + off::GroundHeight) << 4)) == m.w(a5 + off::Z);  // :1481-1485
    if (!counter) {
        bclr(m, a5 + off::CombatFlags, CF_SHOP_PUTDOWN);                            // :1498
        return false;
    }
    if (btstb(m.b(a5 + off::CombatFlags), CF_SHOP_PUTDOWN)) return false;           // :1486-1487
    bset(m, a5 + off::CombatFlags, CF_SHOP_PUTDOWN);
    m.log.push_back("RunShopItemPutDown:" + std::to_string(m.b(a5 + off::GoldOrChestContents)));  // :1488-1489
    if (m.b(a5 + off::GoldOrChestContents) & 0x80) MoveSpriteOffscreen(m, a5);      // :1490-1492
    return false;
}
// $55 EB_SpecialAnimation, SB:1972-2010
inline bool EB_SpecialAnimation(BRam& m, uint32_t a5) {
    const uint8_t d0 = m.b(a5 + off::BehavParam);                                   // :1973
    m.sb(a5 + off::BehavParam, uint8_t(d0 + 1));                                    // :1974
    const auto pose = [&](uint16_t frame) {
        m.sw(a5 + off::AnimationIndex, 8);
        m.sw(a5 + off::AnimationFrame, frame);
        bset(m, a5 + boff::RenderFlags, RF_LAYOUT_DIRTY);
    };
    if (d0 == 0) {                                                                  // :1975-1982
        CodeSound(m, SND_Thud);
        pose(0);
        return false;
    }
    if (d0 == 0x0A) { pose(4); return false; }                                     // :1985-1990
    if (d0 < 0x14) return false;                                                    // :1993-1994
    if (d0 == 0x14) {                                                               // :1996-2001
        pose(8);
        m.sw(a5 + off::HitBoxZEnd, uint16_t(m.w(a5 + off::HitBoxZEnd) - 0x0C));
        m.sb(a5 + off::Height, uint8_t(m.b(a5 + off::Height) - 0x0C));
        return false;
    }
    bchg(m, a5 + off::InteractFlags, IF_NO_DRAW);                                   // :2004
    if (d0 >= 0x1E) HideSprite(m, a5);                                              // :2005-2007
    return false;
}

inline bool EB_PlaySound(BRam& m, uint32_t a5) {
    QueueSound(m, uint16_t(0x0100 | Param(m, a5)));
    m.log.push_back("Sound:" + std::to_string(Param(m, a5)));
    return Next2(m, a5);
}

// SetPlayerIdlePose, gamelogic/playeranim.asm:49-74 (a0 the player): AnimationFrame cleared, then
// by the facing NE index 0, SE 4 flipped, SW 4, NW 0 flipped
inline void SetPlayerIdlePose(BRam& m) {
    m.sw(kPlayer + off::AnimationFrame, 0);                                       // :50
    const uint8_t d0 = m.b(kPlayer + off::RotationAndSize) & DIR_MASK;            // :51-52
    const bool sw_or_se = d0 == DIR_SW || d0 == DIR_SE;                           // _idleSW, and :57
    const bool flip = d0 == DIR_SE || d0 == DIR_NW;                               // :58, _idleNW
    m.sw(kPlayer + off::AnimationIndex, sw_or_se ? 4 : 0);
    if (flip) bset(m, kPlayer + off::TileSource, TS_HFLIP);
    else bclr(m, kPlayer + off::TileSource, TS_HFLIP);
}
// $50 EB_RotatePlayer :1921-1932: BehavParam << 6 (a byte) as Player_RotationAndSize's facing,
// AC_FRAME_DIRTY, SetPlayerIdlePose, LoadSprites (its dirty bits: LoadSpritesClearDirty), on by 2
inline bool EB_RotatePlayer(BRam& m, uint32_t a5) {
    const uint8_t d0 = uint8_t(Param(m, a5) << 6);                                 // :1922-1923
    m.sb(kPlayer + off::RotationAndSize, uint8_t((m.b(kPlayer + off::RotationAndSize) & ~DIR_MASK) | d0));  // :1924-1926
    bset(m, kPlayer + off::AnimCtrl, AC_FRAME_DIRTY);                              // :1927
    SetPlayerIdlePose(m);                                                          // :1929
    LoadSpritesClearDirty(m);                                                      // :1930
    return Next2(m, a5);                                                           // :1932
}

// ---------------------------------------------------------------------------
// ProcessNextCmd, sprites/spritebehaviourjumptable.asm:10-121
// ---------------------------------------------------------------------------
inline bool Dispatch(BRam& m, uint32_t a5, uint8_t cmd) {
    switch (cmd) {
    case BHV_PAUSE: return EB_Pause(m, a5);
    case BHV_MOVE_TIMED: return EB_MoveTimed(m, a5);
    // $02-$07 EB_TurnXX :488-510: set-dir then RefreshFacingIfRotatable, rts
    case BHV_TURN_CW: EB_SetDirCW(m, a5); RefreshFacingIfRotatable(m, a5); return false;
    case BHV_TURN_CCW: EB_SetDirCCW(m, a5); RefreshFacingIfRotatable(m, a5); return false;
    case BHV_TURN_NE: case BHV_TURN_SE: case BHV_TURN_SW: case BHV_TURN_NW:
        EB_SetDirAbs(m, a5, uint8_t((cmd - BHV_TURN_NE) << 6)); RefreshFacingIfRotatable(m, a5); return false;
    case BHV_SET_DIR_CW: EB_SetDirCW(m, a5); return false;
    case BHV_SET_DIR_CCW: EB_SetDirCCW(m, a5); return false;
    case BHV_SET_DIR_NE: case BHV_SET_DIR_SE: case BHV_SET_DIR_SW: case BHV_SET_DIR_NW:
        EB_SetDirAbs(m, a5, uint8_t((cmd - BHV_SET_DIR_NE) << 6)); return false;
    case BHV_MAKE_VISIBLE: bclr(m, a5 + off::InteractFlags, IF_NO_DRAW); return Next1(m, a5);   // :583-585
    case BHV_MAKE_INVISIBLE: bset(m, a5 + off::InteractFlags, IF_NO_DRAW); return Next1(m, a5); // :587-589
    case BHV_MOVE_RELATIVE: return EB_MoveRelative(m, a5);
    case BHV_GOTO_INSTRUCTION: return EB_GoToInstruction(m, a5);
    case BHV_MOVE_UNTIL_COLLISION: return EB_MoveUntilCollision(m, a5);
    case BHV_TURN_RANDOM: EB_SetDirRandom(m, a5); RefreshFacingIfRotatable(m, a5); return false;  // :556-558
    case BHV_SET_DIR_RANDOM: EB_SetDirRandom(m, a5); return false;
    case BHV_TURN_RANDOM_IMM: EB_SetDirRandom(m, a5); RefreshFacingIfRotatable(m, a5); return true;  // :552-554
    // $18-$1D EB_TurnXXImmediate :439-461: bsr EB_TurnXX; bra ProcessNextCmd
    case BHV_TURN_CW_IMM: EB_SetDirCW(m, a5); RefreshFacingIfRotatable(m, a5); return true;
    case BHV_TURN_CCW_IMM: EB_SetDirCCW(m, a5); RefreshFacingIfRotatable(m, a5); return true;
    case BHV_TURN_NE_IMM: case BHV_TURN_SE_IMM: case BHV_TURN_SW_IMM: case BHV_TURN_NW_IMM:
        EB_SetDirAbs(m, a5, uint8_t((cmd - BHV_TURN_NE_IMM) << 6)); RefreshFacingIfRotatable(m, a5); return true;
    case BHV_FREEZE: m.sb(a5 + off::Speed, 0); return Next1(m, a5);        // :804-806
    case BHV_SET_SPEED_1: m.sb(a5 + off::Speed, 1); return Next1(m, a5);   // :808-810
    case BHV_SET_SPEED_2: m.sb(a5 + off::Speed, 2); return Next1(m, a5);   // :812-814
    case BHV_SET_SPEED_4: m.sb(a5 + off::Speed, 4); return Next1(m, a5);   // :816-818
    case BHV_SET_SPEED_8: m.sb(a5 + off::Speed, 8); return Next1(m, a5);   // :820-822
    case BHV_TURN_180: EB_SetDir180(m, a5); RefreshFacingIfRotatable(m, a5); return false;    // :573-576
    case BHV_SET_DIR_180: EB_SetDir180(m, a5); return false;
    case BHV_TURN_180_IMM: EB_SetDir180(m, a5); RefreshFacingIfRotatable(m, a5); return true; // :569-571
    case BHV_FOLLOW_PLAYER_JUMP: return EB_FollowPlayerWithJump(m, a5);
    case BHV_JUMP: bset(m, a5 + off::JumpRate, 7); return Next1(m, a5);    // :1306-1308
    case BHV_ENABLE_ROTATION: bclr(m, a5 + off::InteractFlags, IF_NO_ROTATE); return Next1(m, a5);  // :1310-1312
    case BHV_DISABLE_ROTATION: bset(m, a5 + off::InteractFlags, IF_NO_ROTATE); return Next1(m, a5); // :1314-1316
    case BHV_MOVE_RANDOM_TIME: return EB_MoveRandomTime(m, a5);
    case BHV_FOLLOW_PLAYER_NO_JUMP: return EB_FollowPlayerNoJump(m, a5);
    case BHV_MOVE_UP_RELATIVE: return EB_MoveUpRelative(m, a5);
    case BHV_MOVE_DOWN_RELATIVE: return EB_MoveDownRelative(m, a5);
    case BHV_FLEE_PLAYER: return EB_FleePlayer(m, a5);
    case BHV_PLAYBACK_INPUT:                                               // :1716-1719
        if (m.playbackInput) m.playbackInput(m, Param(m, a5));
        else m.log.push_back("PlaybackInput:" + std::to_string(Param(m, a5)));
        return Next2(m, a5);
    case BHV_RESET_PLAYBACK:                                               // :1722-1724
        m.controllerPlayback = 0;                                          // clr.w g_ControllerPlayback
        return Next1(m, a5);
    case BHV_ROTATE_PLAYER: return EB_RotatePlayer(m, a5);
    case BHV_LOCK_PLAYER_INPUT:                                            // :1727-1731
        if (m.playbackInput) m.playbackInput(m, 0x09);
        else m.log.push_back("PlaybackInput:9");
        m.sw(kPlayer + off::QueuedAction, 0);                              // clr.w Player_Action
        return Next1(m, a5);
    case BHV_ENABLE_GRAVITY: bclr(m, a5 + off::FallRate, FALLR_NO_GRAVITY); return Next1(m, a5);   // :1744-1746
    case BHV_DISABLE_GRAVITY: bset(m, a5 + off::FallRate, FALLR_NO_GRAVITY); return Next1(m, a5);  // :1748-1750
    case BHV_MOVE_UP_TIMED: return EB_MoveUpTimed(m, a5);
    case BHV_MOVE_DOWN_TIMED: return EB_MoveDownTimed(m, a5);
    case BHV_MOVE_UP_ABSOLUTE: return EB_MoveUpAbsolute(m, a5);
    case BHV_MOVE_DOWN_ABSOLUTE: return EB_MoveDownAbsolute(m, a5);
    case BHV_MOVE_UP_UNTIL_COLLISION: return EB_MoveUpUntilCollision(m, a5);
    case BHV_MOVE_DOWN_UNTIL_COLLISION: return EB_MoveDownUntilCollision(m, a5);
    case BHV_MOVE_TO_XY_POS_IMM: return EB_MoveToXYPosImmediate(m, a5);
    case BHV_MOVE_TO_Z_POS_IMM: return EB_MoveToZPosImmediate(m, a5);
    case BHV_RESET_TO_INIT_PARAMS: return EB_ResetToInitParams(m, a5);
    case BHV_MOVE_UP_TO_INIT_POS: return EB_MoveUpToInitPos(m, a5);
    case BHV_MOVE_NO_CLIP: return EB_MoveNoClip(m, a5);
    case BHV_UPDATE_SPRITE_FACING: RefreshSpriteFacing(m, a5); return Next1(m, a5);  // :473-475
    case BHV_SET_TARGET_POSITION: return EB_SetTargetPosition(m, a5);
    case BHV_MOVE_TO_TARGET_POSITION: return EB_MoveToTargetPosition(m, a5);
    case BHV_REPEAT_BEGIN: return EB_RepeatBegin(m, a5);
    case BHV_REPEAT_END: return EB_RepeatEnd(m, a5);
    // The second batch's
    case BHV_DESPAWN_ENTITY: return EB_DespawnEntity(m, a5);
    case BHV_HIDE: return EB_Hide(m, a5);
    case BHV_SHOW_WHEN_COLLISION_CLEAR: return EB_ShowWhenCollisionClear(m, a5);
    case BHV_WAIT_SPRITE_NOT_HOSTILE: return EB_WaitSpriteNotHostile(m, a5);
    case BHV_SET_ENTITY_SPEED: return EB_SetEntitySpeed(m, a5);
    case BHV_MAKE_HOSTILE: return EB_MakeHostile(m, a5);
    case BHV_MAKE_NON_HOSTILE: return EB_MakeNonHostile(m, a5);
    case BHV_DISABLE_WALK_BACKWARDS: bclr(m, a5 + off::CombatFlags, CF_WALK_BACKWARDS); return Next1(m, a5);  // :1958-1960
    case BHV_ENABLE_WALK_BACKWARDS: bset(m, a5 + off::CombatFlags, CF_WALK_BACKWARDS); return Next1(m, a5);   // :1964-1966
    case BHV_DECAY_FLASH: return EB_DecayFlash(m, a5);
    case BHV_FLASH_SPIN_APPEAR: return FlashSpin(m, a5, true);
    case BHV_FLASH_SPIN_DISAPPEAR: return FlashSpin(m, a5, false);
    case BHV_PLAY_SOUND: return EB_PlaySound(m, a5);
    // The carry's
    case BHV_THROWN_OBJECT: case BHV_THROWN_ITEM: return EB_ThrownObject(m, a5);
    case BHV_PUT_DOWN_OBJECT: case BHV_PUT_DOWN_ITEM: return EB_PutDownObject(m, a5);
    case BHV_ITEM: return EB_Item(m, a5);
    case BHV_SPECIAL_ANIMATION: return EB_SpecialAnimation(m, a5);
    // (CB10) the projectiles' flights
    case 0x63: return EB_ProjectileMove(m, a5);
    case 0x65: return EB_ProjectileDiag(m, a5, true);
    case 0x66: return EB_ProjectileDiag(m, a5, false);
    case 0x67: return EB_ProjectileLevel(m, a5);
    default:
        if (cmd > BHV_LAST) m.anomaly = true;  // jmp past _cmdTable
        m.log.push_back("Unmodelled:" + std::to_string(cmd));
        return m.unmodelled ? m.unmodelled(m, a5, cmd) : false;
    }
}

inline void ProcessNextCmd(BRam& m, uint32_t a5) {
    m.lastChain = 0;
    for (;;) {
        uint16_t d0 = m.w(a5 + off::BehavParam);                 // :11
        if (d0 == 0) return;                                     // :12 beq EB_NULL
        if (++m.lastChain > m.chainLimit) { m.anomaly = true; return; }  // the game would hang
        if (!Dispatch(m, a5, uint8_t(d0))) return;               // :13-15 andi.w #$FF; jmp table
    }
}

// UpdateCarriedSpritePos, spritebehaviours.asm:2471-2507
inline void UpdateCarriedSpritePos(BRam& m, uint32_t a5) {
    if (btstb(m.b(a5 + off::StateFlags), SF_CARRIED)) {                      // :2472-2473
        uint16_t d0 = m.w(kPlayer + off::HitBoxZEnd);                        // :2474
        m.sw(a5 + off::HitBoxZEnd, d0);                                      // :2475
        uint16_t d1 = m.b(a5 + off::Height);                                 // :2476-2477
        d0 = uint16_t(d0 - d1 + 1);                                          // :2478-2479
        m.sw(a5 + off::Z, d0);                                               // :2480
        if (m.b(a5 + off::SpriteGraphic) != 0x61) {                          // :2481-2482
            uint8_t f = m.b(kPlayer + off::RotationAndSize) & 0xC0;          // :2483-2484
            m.sb(a5 + off::RotationAndSize, uint8_t((m.b(a5 + off::RotationAndSize) & ~DIR_MASK) | f));  // :2485-2486
        }
        for (uint32_t i = 0; i < 4; ++i) m.sb(a5 + off::X + i, m.b(kPlayer + off::X + i));             // :2489
        for (uint32_t i = 0; i < 4; ++i) m.sb(a5 + off::CentreX + i, m.b(kPlayer + off::CentreX + i)); // :2490
        for (uint32_t i = 0; i < 4; ++i) m.sb(a5 + off::HitBoxXStart + i, m.b(kPlayer + off::HitBoxXStart + i));  // :2491
        for (uint32_t i = 0; i < 4; ++i) m.sb(a5 + off::HitBoxYStart + i, m.b(kPlayer + off::HitBoxYStart + i));  // :2492
        m.sw(a5 + off::GroundHeight, m.w(kPlayer + off::GroundHeight));      // :2493
        m.sw(a5 + off::HeightmapOffset, m.w(kPlayer + off::HeightmapOffset));  // :2494
        m.sw(a5 + off::SpriteUnderneath, 0);                                 // :2495
        return;
    }
    if (btstb(m.b(a5 + off::StateFlags), SF_GRABBED))                        // :2499-2500
        m.sw(a5 + off::SpriteUnderneath, m.w(kPlayer + off::SpriteUnderneath));  // :2501
}

// OnTick, sprites/spritebehaviourjumptable.asm:7-9
inline void OnTick(BRam& m, uint32_t a5) {
    if (DespawnSpriteInPit(m, a5)) return;  // :8 (pops OnTick's return, spritebehaviours.asm:2446-2447)
    UpdateCarriedSpritePos(m, a5);          // :9
    ProcessNextCmd(m, a5);                  // falls into :10
}

// UpdateEntities, gamelogic/playerstats.asm:176-198 (slots 1..15)
inline void UpdateEntities(BRam& m) {
    uint32_t a5 = kSprite1;                                         // :177
    for (int d7 = 0xE; d7 >= 0; --d7, a5 += SPRITE_SIZE) {          // :178, :192-193
        uint8_t d0 = m.b(a5 + off::X);                              // :181
        if (d0 & 0x80) return;                                      // :182
        if (m.b(a5 + boff::InitInteractFlags) & 0x80) {             // :184-185 -> _entEnemy
            if (m.runEnemyAI) m.runEnemyAI(m, a5);
            else m.log.push_back("RunEnemyAI:" + std::to_string(a5 / SPRITE_SIZE));
            continue;
        }
        if (d0 == 0x7F) continue;                                   // :186-187
        OnTick(m, a5);                                              // :188
    }
}

// Spawn-time behaviour set-up, maps/loadroomsprites.asm:421-440 (InitialiseSprites
// _chkStatic.._loadBehaviour: static-sprite gravity flag, script load, and the
// g_BehavPhaseStagger offset for behaviour 1). BehaviourLUTIndex must already be set
// (:405-409). g_BehavPhaseStagger is cleared per room at :51.
inline void SpawnLoadBehaviour(BRam& m, uint32_t a1) {
    if (m.b(a1 + off::Speed) == 0 && m.w(a1 + off::BehavParam) == 0 &&       // :421-424
        !btstb(m.b(a1 + off::InteractFlags), IF_LIFTABLE))                   // :425-426
        bset(m, a1 + off::FallRate, FALLR_NO_GRAVITY);                       // :427
    m.sw(a1 + off::SpriteUnderneath, 0xFFFF);                                // :430
    uint16_t d0 = m.w(a1 + boff::BehaviourLUTIndex);                         // :432
    LoadSpriteBehaviour(m, a1);                                              // :434
    if (d0 == 0x0001) {                                                      // :436-437
        m.sb(a1 + off::BehavParam, uint8_t(m.b(a1 + off::BehavParam) - m.behavPhaseStagger));  // :438-439
        m.behavPhaseStagger = uint8_t((m.behavPhaseStagger + 3) & 0x0F);     // :440-441
    }
}

}  // namespace lsbm
