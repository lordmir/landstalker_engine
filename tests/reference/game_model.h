// tests/reference/game_model.h: the independent reference model of the game's collision, gravity
// and interaction routines, the test oracle for src/SpriteCollision (tests/collision). It was
// written straight from the disassembly (landstalker_disasm, code/), separately from the engine,
// and is kept here as it was written, below this comment: no engine code reads it, and it holds no
// ROM data (only the asm's own constants and per-release build switches, as Config). Its
// self-test was model_test.cpp (290 checks) where it was written; tests/collision exercises it
// again against the engine. Do not "fix" it to agree with the engine: a disagreement is either an
// engine bug or a model bug to be settled against the asm.
//
// game_model.h - independent reference model of the Landstalker collision,
// gravity and interaction routines needed by hit-detection stages A1, A2 and B.
//
// Transliterated line by line from the disassembly (/home/hase/landstalker_disasm,
// paths below are relative to code/). Struct offsets and constants come from
// include/structs/entity.inc and include/constants/*.inc. Per-release build
// variants (build.yaml FIX_COLL_1 / FIX_COLL_2) and the ROM bytes the code
// reads by accident are model parameters (Config).
//
// RAM model: the sprite table at Player_X ($FF5400) is a flat byte array of
// 17 * $80 bytes (player slot 0, sprite slots 1..15, slot 16 = $FF5C00 =
// EndOfSpriteTable, whose first word is the $FFFF terminator written by
// InitialiseSprites/_endTable when 15 sprites are loaded). Every field is
// read and written as the asm does: bytes as bytes, words big-endian, uint16
// wrap, byte compares where the asm uses .b. An "address" in this model is
// the offset from Player_X (slot * $80 + field), exactly the value the asm
// keeps in d0 for "struct offset" (e.g. SpriteUnderneath).
//
// The heightmap (g_HeightMap, $FFD192) is abstracted behind a callback that
// returns the byte the game holds at g_HeightMap + rel. The model performs
// the game's own address arithmetic (row stride $94 = 148 bytes, 2 bytes per
// cell: byte 0 = flags|height nibble, byte 1 = floor type).
//
// Header-only, C++20, no dependencies beyond the standard library.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace lsgm {

// ---------------------------------------------------------------------------
// Constants (include/structs/entity.inc, include/constants/*.inc)
// ---------------------------------------------------------------------------
namespace off {  // SpriteStructOffsets, include/structs/entity.inc
constexpr uint32_t X = 0x00, Y = 0x01, SubX = 0x02, SubY = 0x03;
constexpr uint32_t RotationAndSize = 0x04, Height = 0x05, TileSource = 0x06;
constexpr uint32_t StateFlags = 0x08, Speed = 0x09, AnimCtrl = 0x0A, SpriteGraphic = 0x0B;
constexpr uint32_t InteractFlags = 0x0C, AnimPhase = 0x0D;
constexpr uint32_t Z = 0x12, CentreX = 0x14, CentreY = 0x16;
constexpr uint32_t HitBoxXStart = 0x18, HitBoxXEnd = 0x1A, HitBoxYStart = 0x1C, HitBoxYEnd = 0x1E;
constexpr uint32_t FallRate = 0x20, JumpRate = 0x21, GroundHeight = 0x22, GroundType = 0x23;
constexpr uint32_t AnimationIndex = 0x24, AnimationFrame = 0x26, HeightmapOffset = 0x28;
constexpr uint32_t BehavParam = 0x2A, BehavCmd = 0x2B, QueuedAction = 0x2C, Action1 = 0x2D;
constexpr uint32_t PrevAction = 0x2E, AnimAction1 = 0x2F, SpriteUnderneath = 0x30;
constexpr uint32_t BehaviourLUTPtr = 0x32, GoldOrChestContents = 0x36, AIState = 0x37;
constexpr uint32_t CombatFlags = 0x38, FloorHeight = 0x39, Dialogue = 0x3A, SpriteType = 0x3B;
constexpr uint32_t AttackStrength = 0x3C, SavedSpeed = 0x49, InitSpriteGraphic = 0x4B;
constexpr uint32_t AICounter = 0x4D, HitBoxZEnd = 0x54, SavedBehaviourLUTPtr = 0x5E;
constexpr uint32_t SavedBehavParam = 0x67, SavedBehavCmd = 0x69, MovedDirFlags = 0x6D;
constexpr uint32_t ItemDropProbability = 0x78;
}  // namespace off

constexpr uint32_t SPRITE_SIZE = 0x80;
constexpr uint32_t kPlayer = 0x00;           // Player_X - Player_X
constexpr uint32_t kSprite1 = 0x80;          // Sprite1_X - Player_X
constexpr uint32_t kEndOfSpriteTable = 0x800;  // $FF5C00 - $FF5400
constexpr uint32_t kRomZero = 0xFFFFFFFFu;   // "a1 = 0": the address-0 (ROM) pointer
constexpr uint16_t kHeightMapLo = 0xD192;    // low word of g_HeightMap ($FFD192)

// StateFlags bits
constexpr uint8_t SF_HIDDEN = 0, SF_HALF_SPEED = 4, SF_GRABBED = 5, SF_CARRIED = 6;
// InteractFlags bits
constexpr uint8_t IF_NO_ROTATE = 0, IF_TALKABLE = 4, IF_LIFTABLE = 5, IF_HOSTILE = 7;
// Action word bits (include/constants/actions.inc)
constexpr uint8_t ACTB_WALK_NE = 0, ACTB_WALK_SW = 1, ACTB_WALK_NW = 2, ACTB_WALK_SE = 3;
constexpr uint8_t ACTB_FALL = 4, ACTB_JUMP = 5;
constexpr uint8_t ACTBH_RIDING = 3, ACTBH_CLIMB = 4;  // bits within the high byte
constexpr uint8_t MDF_MOVED_NE = 0, MDF_MOVED_SW = 1, MDF_MOVED_NW = 2, MDF_MOVED_SE = 3;
// Directions (include/constants/directions.inc)
constexpr uint8_t DIR_NE = 0x00, DIR_SE = 0x40, DIR_SW = 0x80, DIR_NW = 0xC0, DIR_MASK = 0xC0, DIR_FLIP = 0x80;
// g_PlayerStatus bits (include/constants/status.inc)
constexpr uint8_t STATUS_CONFUSION = 1, STATUS_CURSE = 3, STATUS_COLLIDED = 6, STATUS_FLIP_DIR = 7;
// Floor types (include/constants/floors.inc)
constexpr uint8_t FLOOR_PIT = 0x07, FLOOR_LADDER_NW = 0x0B, FLOOR_LADDER_NE = 0x0C, FLOOR_COUNTER = 0x0E;
constexpr uint8_t FLOOR_ELEVATOR = 0x0F;
constexpr uint8_t FLOOR_SIGN_NW1 = 0x11, FLOOR_SIGN_NE1 = 0x15, FLOOR_SIGN_NE4 = 0x18;
constexpr uint8_t FLOOR_SIGN_NW5 = 0x1E, FLOOR_SIGN_NE5 = 0x22, FLOOR_SIGN_NE8 = 0x25;
// Graphics / types / behaviours
constexpr uint8_t SpriteB_Ghost = 0x18, SpriteB_Mushroom = 0x1C, SpriteB_Chest = 0x24;
constexpr uint8_t SPR_MUMMY3 = 0x25;
constexpr uint8_t BHV_THROWN_OBJECT = 0x10, BHV_PUT_DOWN_OBJECT = 0x16;
constexpr uint8_t ITM_BROADSWORD = 0x3A, ITM_LIFESTOCK = 0x3E;
// Controller bits (include/constants/controls.inc)
constexpr uint8_t CTRLBF_B = 0x10, CTRLBF_C = 0x20, CTRLBF_AC = 0x60;
// g_LockPlayerActions bits (include/constants/lockactions.inc)
constexpr uint8_t LPA_NO_PICKUP = 0, LPA_NO_ATTACK = 1;

// FallAcceleration, gamelogic/gravity.asm:58-61
constexpr uint8_t kFallAcceleration[18] = {0x01, 0x01, 0x01, 0x02, 0x02, 0x02, 0x02, 0x03, 0x03,
                                           0x03, 0x04, 0x04, 0x04, 0x05, 0x06, 0x07, 0x08, 0xFF};
// JumpAcceleration, gamelogic/playerjump.asm:57-59
constexpr uint8_t kJumpAcceleration[16] = {0x04, 0x04, 0x03, 0x03, 0x03, 0x02, 0x02, 0x02,
                                           0x02, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01};
// _InteractOffsets, gamelogic/playeractions.asm:493-496 (rows NE, SE, SW, NW)
constexpr uint16_t kInteractOffsets[4][4] = {{0x001C, 0xFFFF, 0x001E, 0x0018},
                                             {0x001A, 0x0001, 0x0018, 0x001C},
                                             {0x001E, 0x0001, 0x001C, 0x0018},
                                             {0x0018, 0xFFFF, 0x001A, 0x001C}};
// _CounterOffsets, gamelogic/playeractions.asm:712-715
constexpr int16_t kCounterOffsets[4] = {0x0002, -0x0002, 0x0094, -0x0094};

// ---------------------------------------------------------------------------
// Per-release parameters
// ---------------------------------------------------------------------------
struct Config {
    bool fixColl1 = true;  // build.yaml FIX_COLL_1 (collision.asm:144)
    bool fixColl2 = true;  // build.yaml FIX_COLL_2 (playermovement.asm:300,431,557,722; playeractions.asm:115)
    // ValidateSpritePosition does `move.b ($FF).w,d7` (gravity.asm:248, assembled 1E38 00FF):
    // the low byte of the vector-table long at $FC. US/EUR/FR/DE: $C8, JP/BETA: $C2.
    uint8_t romByteFF = 0xC8;
    // InteractFlags(a1) with a1 = 0 (CheckPickUpEntity after a floor-blocked
    // ValidateSpritePosition) reads ROM[$0C]; $00 in every release.
    uint8_t romByte0C = 0x00;
    uint8_t romByte05 = 0x00;  // Height(a1 = 0) = ROM[$05], $00 in every release
    bool debugSpeed = false;   // DebugModeEnable >= 0 (playermovement.asm:88-95)

    static Config US() { return {true, true, 0xC8, 0, 0, false}; }
    static Config EUR() { return US(); }
    static Config FR() { return US(); }
    static Config DE() { return US(); }
    static Config JP() { return {false, false, 0xC2, 0, 0, false}; }
    static Config BETA() { return {true, false, 0xC2, 0, 0, false}; }
};

// ---------------------------------------------------------------------------
// Heightmap helper: the game's buffer, 74 rows of $94 bytes, prefilled with
// $4000 cells (maps/mapload.asm:485-489). Engines may supply any callback that
// returns the same bytes.
// ---------------------------------------------------------------------------
struct GridHeightmap {
    static constexpr int kStride = 0x94;
    static constexpr int kBytes = 0xAB2 * 4;  // dbf $0AB1 longs
    std::vector<uint8_t> bytes;
    GridHeightmap() : bytes(kBytes) {
        for (int i = 0; i < kBytes; i += 2) { bytes[i] = 0x40; bytes[i + 1] = 0x00; }
    }
    // cell (cx, cy) in game cell units (X >> 4, Y >> 4)
    void set(int cx, int cy, uint8_t b0, uint8_t type = 0) {
        int o = cy * kStride + cx * 2;
        bytes[o] = b0;
        bytes[o + 1] = type;
    }
    void fill(int x0, int y0, int x1, int y1, uint8_t b0, uint8_t type = 0) {
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) set(x, y, b0, type);
    }
    uint8_t operator()(uint16_t rel) const { return rel < kBytes ? bytes[rel] : ((rel & 1) ? 0x00 : 0x40); }
};

// ---------------------------------------------------------------------------
// RAM
// ---------------------------------------------------------------------------
struct Ram {
    std::array<uint8_t, 17 * SPRITE_SIZE> spr{};  // $FF5400..$FF5C7F

    // Globals used by the routines (include/ram.inc)
    uint8_t playerStatus = 0;        // g_PlayerStatus $FF1146
    uint8_t playerHurtTimer = 0;     // g_PlayerHurtTimer $FF1142
    uint8_t playerPendingHit = 0;    // g_PlayerPendingHit $FF1143
    uint16_t playerSpeed = 0;        // g_PlayerSpeed $FF1182
    uint8_t roomMinHeight = 0;       // g_RoomMinHeight
    uint8_t roomMaxHeight = 0;       // g_RoomMaxHeight
    uint16_t roomFallDest = 0xFFFF;  // g_RoomFallDest
    uint16_t roomClimbDest = 0xFFFF; // g_RoomClimbDest
    uint8_t controller1 = 0;         // g_Controller1State
    uint8_t controller2 = 0;         // g_Controller2State
    uint16_t controllerPlayback = 0; // g_ControllerPlayback
    uint8_t swordButtonMask = 0;     // g_SwordButtonMask $FF113D
    uint8_t jumpButtonLatch = 0;     // g_JumpButtonLatch $FF113E
    uint8_t swordSwingFrame = 0;     // g_SwordSwingFrame $FF113F
    uint8_t carryPhase = 0;          // g_CarryPhase
    uint16_t carriedEntity = 0;      // g_CarriedEntity
    uint8_t lockPlayerActions = 0;   // g_LockPlayerActions
    uint8_t currentSpeakerScriptID = 0;  // g_currentSpeakerScriptID $FF1141
    uint32_t talkingSprite = 0;      // g_TalkingSprite (model address)
    uint16_t prevGroundHeight = 0;   // g_PrevGroundHeight
    uint16_t scratch1800 = 0;        // g_Scratch1800
    uint32_t scratch1804 = 0;        // g_Scratch1804 (0 = none, else model address + 1)
    uint8_t vblankCounterLow = 1;    // g_VBlankCounterLow (ladder sound cadence)
    uint8_t playerMoving = 0;        // g_PlayerMoving

    // View/scroll side effects are not modelled; their amounts are recorded.
    int viewRise = 0;  // sum of d7 passed to _viewRiseZ
    int viewDrop = 0;  // sum of d7 passed to _viewDropZ
    std::vector<std::string> log;  // sounds and events, in order
    bool anomaly = false;          // set when the game would read outside the modelled memory

    std::function<uint8_t(uint16_t)> heightmap;  // byte at g_HeightMap + rel

    // --- memory accessors (address = offset from Player_X) ---
    uint8_t b(uint32_t a) const {
        if (a >= spr.size()) return 0;
        return spr[a];
    }
    void sb(uint32_t a, uint8_t v) {
        if (a < spr.size()) spr[a] = v;
    }
    uint16_t w(uint32_t a) const { return uint16_t((b(a) << 8) | b(a + 1)); }
    void sw(uint32_t a, uint16_t v) {
        sb(a, uint8_t(v >> 8));
        sb(a + 1, uint8_t(v));
    }
    uint8_t hm(uint16_t hmo) const {  // byte at absolute heightmap word address hmo
        return heightmap ? heightmap(uint16_t(hmo - kHeightMapLo)) : 0;
    }
    uint16_t hmWord(uint16_t hmo) const { return uint16_t((hm(hmo) << 8) | hm(uint16_t(hmo + 1))); }

    // Player_Action = QueuedAction of slot 0 ($FF542C)
    uint16_t playerAction() const { return w(kPlayer + off::QueuedAction); }

    // ClearSpriteTable, maps/loadroomsprites.asm:15-22 (slots 1..15 only)
    void ClearSpriteTable() {
        for (uint32_t i = kSprite1; i < kSprite1 + 0x780; ++i) spr[i] = 0;
    }
    // _endTable, maps/loadroomsprites.asm:542-544: move.w #$FFFF,(a1)
    void Terminate(int slot) { sw(uint32_t(slot) * SPRITE_SIZE, 0xFFFF); }
};

inline uint16_t sext8(uint8_t v) { return uint16_t(int16_t(int8_t(v))); }
inline uint32_t sext16(uint16_t v) { return uint32_t(int32_t(int16_t(v))); }
inline uint16_t addb(uint16_t reg, uint8_t v) { return uint16_t((reg & 0xFF00) | uint8_t(reg + v)); }
inline bool btstb(uint8_t v, int bit) { return (v >> bit) & 1; }

// MultiplyD1/D2/D3By148, blocks/blockptrcalc.asm:28-57 (table covers -8..77, ext.l)
inline uint16_t Mul148(Ram& r, uint16_t n) {
    int16_t s = int16_t(n);
    if (s < -8 || s > 77) r.anomaly = true;  // the game would read past _mult148Tbl
    return uint16_t(int16_t(s * 148));
}

// ---------------------------------------------------------------------------
// QueueContactDamage, gamelogic/playermovement.asm:1228-1234 (recording only)
// ---------------------------------------------------------------------------
inline void QueueContactDamage(Ram& r, uint32_t a0) {
    uint16_t atk = r.w(a0 + off::AttackStrength);
    r.sw(kPlayer + off::AttackStrength, atk);  // Player_AttackStrength
    if (atk == 0) return;
    r.playerPendingHit = 0x80;
    r.log.push_back("ContactDamage:" + std::to_string(a0 / SPRITE_SIZE));
}

// ---------------------------------------------------------------------------
// CalcSpriteHitbox, maps/loadroomsprites.asm:605-652
// ---------------------------------------------------------------------------
inline void CalcSpriteHitbox(Ram& r, uint32_t a1) {
    uint16_t d0 = sext8(r.b(a1 + off::X));            // :606-607
    uint16_t d2 = d0;                                  // :608
    d0 = uint16_t(d0 << 4);                            // :609
    d0 = addb(d0, r.b(a1 + off::SubX));                // :610 add.b
    uint16_t d1 = sext8(r.b(a1 + off::Y));            // :611-612
    uint16_t d3 = d1;                                  // :613
    d1 = uint16_t(d1 << 4);                            // :614
    d1 = addb(d1, r.b(a1 + off::SubY));                // :615
    d3 = Mul148(r, d3);                                // :616
    d3 = uint16_t(d3 + d2);                            // :617
    d3 = uint16_t(d3 + d2);                            // :618
    uint16_t hmo = uint16_t(kHeightMapLo + d3);        // :619-620 addi.l #g_HeightMap; move.w
    r.sw(a1 + off::HeightmapOffset, hmo);
    r.sw(a1 + off::GroundHeight, r.hmWord(hmo));       // :621-622
    d2 = r.b(a1 + off::RotationAndSize) & 0x3E;        // :623-624
    d3 = r.b(a1 + off::Height);                        // :625-626
    d3 = uint16_t(d3 + r.w(a1 + off::Z));              // :627-628
    d3 = uint16_t(d3 - 1);                             // :629
    if (r.b(a1 + off::SpriteGraphic) == SpriteB_Mushroom) d3 = r.w(a1 + off::Z);  // :630-632
    r.sw(a1 + off::HitBoxZEnd, d3);                    // :635
    r.sw(a1 + off::CentreX, d0);                       // :636
    r.sw(a1 + off::CentreY, d1);                       // :637
    d0 = uint16_t(d0 - d2 + 1);                        // :638-639
    r.sw(a1 + off::HitBoxXStart, d0);                  // :640
    d0 = uint16_t(d0 + d2 + d2 - 2);                   // :641-643
    r.sw(a1 + off::HitBoxXEnd, d0);                    // :644
    d1 = uint16_t(d1 - d2 + 1);                        // :645-646
    r.sw(a1 + off::HitBoxYStart, d1);                  // :647
    d1 = uint16_t(d1 + d2 + d2 - 2);                   // :648-650
    r.sw(a1 + off::HitBoxYEnd, d1);                    // :651
}

// ---------------------------------------------------------------------------
// Entity-vs-entity box tests, gamelogic/collision.asm
// ---------------------------------------------------------------------------
struct CollResult {
    bool carry = false;   // collision
    uint32_t a0 = 0;      // a0 at return (= collider on a hit)
    uint32_t a1 = 0;      // a1 at return (last box-overlapping slot, even if skipped)
    uint16_t d7 = 0;      // d7 at return (slot offset where the scan stopped)
};

namespace detail {
struct Box { uint16_t d1, d2, d3, d4, d6, d5; };  // XStart XEnd YStart YEnd Z ZEnd
inline Box LoadBox(const Ram& r, uint32_t a) {
    return {r.w(a + off::HitBoxXStart), r.w(a + off::HitBoxXEnd), r.w(a + off::HitBoxYStart),
            r.w(a + off::HitBoxYEnd), r.w(a + off::Z), r.w(a + off::HitBoxZEnd)};
}
// The six compare/branch pairs common to the three scans (e.g. collision.asm:23-34)
inline bool Overlap3(const Ram& r, const Box& m, uint32_t a0) {
    if (m.d1 > r.w(a0 + off::HitBoxXEnd)) return false;    // cmp.w XEnd,d1; bhi
    if (m.d2 < r.w(a0 + off::HitBoxXStart)) return false;  // cmp.w XStart,d2; bcs
    if (m.d3 > r.w(a0 + off::HitBoxYEnd)) return false;
    if (m.d4 < r.w(a0 + off::HitBoxYStart)) return false;
    if (m.d6 > r.w(a0 + off::HitBoxZEnd)) return false;    // cmp.w ZEnd,d6; bhi
    if (m.d5 < r.w(a0 + off::Z)) return false;             // cmp.w Z,d5; bcs
    return true;
}
}  // namespace detail

// CollisionDetect, gamelogic/collision.asm:7-51
inline CollResult CollisionDetect(Ram& r, uint16_t d0) {
    detail::Box m = detail::LoadBox(r, d0);  // :8-14
    uint16_t d7 = 0;                         // :15
    uint32_t a0 = 0, a1 = 0;                 // :16
    for (;;) {
        if (d7 != d0) {                                      // :19-20
            if (r.w(a0 + off::X) & 0x8000) return {false, a0, a1, d7};  // :21-22 -> _cdEnd
            if (detail::Overlap3(r, m, a0)) {                // :23-34
                a1 = a0;                                     // :35
                if (r.b(a0 + off::StateFlags) == 0 &&        // :36-37
                    r.w(a0 + off::SpriteUnderneath) != d0)   // :38-39
                    return {true, a0, a1, d7};               // :40-41
            }
        }
        a0 += SPRITE_SIZE;                                   // :44
        d7 = uint16_t(d7 + SPRITE_SIZE);                     // :45
        if (!(d7 < 16 * SPRITE_SIZE)) return {false, a0, a1, d7};  // :46-47, :49-51
    }
}

// CheckForCollision, gamelogic/collision.asm:55-97 (no rider exemption)
inline CollResult CheckForCollision(Ram& r, uint16_t d0) {
    detail::Box m = detail::LoadBox(r, d0);
    uint16_t d7 = 0;
    uint32_t a0 = 0, a1 = 0;
    for (;;) {
        if (d7 != d0) {                                      // :67-68
            if (r.w(a0) & 0x8000) return {false, a0, a1, d7};  // :69-70
            if (detail::Overlap3(r, m, a0)) {                // :71-82
                a1 = a0;                                     // :83
                if (r.b(a0 + off::StateFlags) == 0) return {true, a0, a1, d7};  // :84-87
            }
        }
        a0 += SPRITE_SIZE;
        d7 = uint16_t(d7 + SPRITE_SIZE);
        if (!(d7 < 16 * SPRITE_SIZE)) return {false, a0, a1, d7};  // :89-97
    }
}

// CollisionDetectNonHostile, gamelogic/collision.asm:106-159 (player only, from slot 1)
inline CollResult CollisionDetectNonHostile(Ram& r, const Config& c) {
    detail::Box m = detail::LoadBox(r, kPlayer);  // :107-113
    uint16_t d7 = SPRITE_SIZE;                    // :114
    uint32_t a1 = kPlayer;                        // :115
    uint32_t a0 = kSprite1;                       // :116
    for (;;) {
        if (r.w(a0) & 0x8000) return {false, a0, a1, d7};  // :119-120
        bool box = true;
        if (r.b(a0 + off::InteractFlags) & 0x80) {          // :121-122 -> _cnHostile
            box = false;
            if (c.fixColl1) {                                // :144-149
                if (r.w(a0 + off::ItemDropProbability) == 0x0001 &&
                    r.b(a0 + off::GoldOrChestContents) == 0)
                    box = true;
            }
        }
        if (box && detail::Overlap3(r, m, a0)) {             // :124-136
            a1 = a0;                                         // :137
            if (r.b(a0 + off::StateFlags) == 0) return {true, a0, a1, d7};  // :138-141
        }
        a0 += SPRITE_SIZE;                                   // :152
        d7 = uint16_t(d7 + SPRITE_SIZE);                     // :153
        if (!(d7 < 16 * SPRITE_SIZE)) return {false, a0, a1, d7};  // :154-159
    }
}

// ---------------------------------------------------------------------------
// Player heightmap wall probes, gamelogic/collision.asm:166-247
// ---------------------------------------------------------------------------
struct WallResult {
    bool carry = false;  // blocked
    uint8_t d0 = 0;      // first cell (& $4F)
    uint8_t d1 = 0;      // second cell (& $4F)
    uint8_t d3 = 0;      // Z >> 4 (byte)
    uint8_t d5 = 0;      // floor type byte of the blocking / last cell
};

namespace detail {
// _wallProbeY, collision.asm:174-205 (d2 = the leading Y edge)
inline WallResult WallProbeY(Ram& r, uint16_t d2) {
    WallResult o;
    uint16_t d1 = r.w(kPlayer + off::HitBoxXStart);  // :175
    uint16_t d4 = r.w(kPlayer + off::HitBoxXEnd);    // :176
    d1 >>= 3; d4 >>= 3;                              // :177-178
    d1 = uint16_t((d1 & 0xFF00) | (d1 & 0xFE));      // :179 andi.b
    d4 = uint16_t((d4 & 0xFF00) | (d4 & 0xFE));      // :180
    uint16_t d3 = uint16_t(r.w(kPlayer + off::Z) >> 4);  // :181-182
    d2 >>= 4;                                        // :184
    d2 = Mul148(r, d2);                              // :185
    uint16_t a6 = uint16_t(kHeightMapLo + d2 + d1);  // :183,186-187
    uint8_t m = 0x4F;                                // :188
    o.d0 = r.hm(a6) & m;                             // :189-190
    o.d5 = r.hm(uint16_t(a6 + 1));                   // :191
    d4 = uint16_t(d4 - d1);                          // :192
    if (d4 != 0) a6 = uint16_t(a6 + 2);              // :193-194
    o.d1 = r.hm(a6) & m;                             // :197-198
    o.d3 = uint8_t(d3);
    if (o.d3 < o.d0) { o.carry = true; return o; }   // :199-200 cmp.b d0,d3; bcs
    o.d5 = r.hm(uint16_t(a6 + 1));                   // :201
    o.carry = o.d3 < o.d1;                           // :202 cmp.b d1,d3
    return o;
}
// _wallProbeX, collision.asm:216-247 (d2 = the leading X edge)
inline WallResult WallProbeX(Ram& r, uint16_t d2) {
    WallResult o;
    uint16_t d1 = r.w(kPlayer + off::HitBoxYStart);  // :217
    uint16_t d4 = r.w(kPlayer + off::HitBoxYEnd);    // :218
    d1 >>= 4; d4 >>= 4;                              // :219-220
    d4 = uint16_t(d4 - d1);                          // :221
    uint16_t d3 = uint16_t(r.w(kPlayer + off::Z) >> 4);  // :222-223
    d1 = Mul148(r, d1);                              // :225
    uint16_t a6 = uint16_t(kHeightMapLo + d1);       // :224,226
    d2 >>= 3;                                        // :227
    d2 = uint16_t((d2 & 0xFF00) | (d2 & 0xFE));      // :228
    a6 = uint16_t(a6 + d2);                          // :229
    uint8_t m = 0x4F;                                // :230
    o.d0 = r.hm(a6) & m;                             // :231-232
    o.d5 = r.hm(uint16_t(a6 + 1));                   // :233
    if (d4 != 0) a6 = uint16_t(a6 + 0x94);           // :234-236
    o.d1 = r.hm(a6) & m;                             // :239-240
    o.d3 = uint8_t(d3);
    if (o.d3 < o.d0) { o.carry = true; return o; }   // :241-242
    o.d5 = r.hm(uint16_t(a6 + 1));                   // :243
    o.carry = o.d3 < o.d1;                           // :244
    return o;
}
}  // namespace detail

inline WallResult CheckWallSW(Ram& r) { return detail::WallProbeY(r, r.w(kPlayer + off::HitBoxYEnd)); }    // :166-168
inline WallResult CheckWallNE(Ram& r) { return detail::WallProbeY(r, r.w(kPlayer + off::HitBoxYStart)); }  // :171-172
inline WallResult CheckWallNW(Ram& r) { return detail::WallProbeX(r, r.w(kPlayer + off::HitBoxXStart)); }  // :208-210
inline WallResult CheckWallSE(Ram& r) { return detail::WallProbeX(r, r.w(kPlayer + off::HitBoxXEnd)); }    // :213-214

// ---------------------------------------------------------------------------
// Gravity and floors, gamelogic/gravity.asm
// ---------------------------------------------------------------------------
struct FloorResult {
    uint16_t d4 = 0;  // highest floor <= d7 (word)
    uint8_t d1 = 0;   // 1 if any cell has a barrier bit in the mask (byte; tst.b d1)
};

// GetHighestFloorUnder, gravity.asm:96-154 (a0 = entity, d7 = threshold word)
inline FloorResult GetHighestFloorUnder(Ram& r, uint32_t a0, uint16_t d7) {
    uint8_t d0 = 0;                                               // :97
    if (!(r.b(a0 + off::GroundHeight) & 0x10)) {                  // :98-99 raft track
        d0 = 0x40;                                                // :100
        if (a0 != kPlayer) d0 = 0x60;                             // :101-103
    }
    uint16_t d4 = 0;                                              // :107
    uint16_t d1 = r.w(a0 + off::HitBoxXStart);                    // :108
    uint16_t d2 = r.w(a0 + off::HitBoxYStart);                    // :109
    uint16_t d6 = r.w(a0 + off::HitBoxYEnd);                      // :110
    uint16_t d5 = uint16_t(d2 >> 4);                              // :111-112
    d6 >>= 4;                                                     // :113
    d6 = uint16_t(d6 - d5);                                       // :114
    d2 >>= 4;                                                     // :115
    d2 = Mul148(r, d2);                                           // :116
    uint16_t a6 = uint16_t(kHeightMapLo + d2);                    // :117-118
    uint16_t d3 = d1;                                             // :119
    d1 >>= 3;                                                     // :120
    d1 = uint16_t((d1 & 0xFF00) | (d1 & 0xFE));                   // :121
    a6 = uint16_t(a6 + d1);                                       // :122
    d5 = r.w(a0 + off::HitBoxXEnd);                               // :123
    d3 >>= 4;                                                     // :124
    d5 >>= 4;                                                     // :125
    d5 = uint16_t(d5 - d3);                                       // :126
    uint8_t d1b = 0;                                              // :127 clr.b d1
    if (d5 > 0x100 || d6 > 0x100) r.anomaly = true;               // dbf on a wrapped count
    for (uint32_t row = 0; row <= (d6 > 0x100 ? 0u : d6); ++row) {  // :129-153
        uint16_t p = a6;
        for (uint32_t cell = 0; cell <= (d5 > 0x100 ? 0u : d5); ++cell) {  // :132-150
            uint8_t v = r.hm(p);                                  // :133
            if (v & d0) d1b = 1;                                  // :134-137
            uint16_t h = uint16_t(uint8_t((v & 0x0F) << 4));      // :140-141
            if (!(h <= d4) && !(h > d7)) d4 = h;                  // :142-146
            p = uint16_t(p + 2);                                  // :149
        }
        a6 = uint16_t(a6 + 0x94);                                 // :152
    }
    return {d4, d1b};
}

// GetSpriteFloorUnder, gravity.asm:159-193: d5 = top+1 of the tallest standable sprite below
inline uint16_t GetSpriteFloorUnder(Ram& r, uint32_t a0) {
    uint16_t d1 = r.w(a0 + off::HitBoxXStart), d2 = r.w(a0 + off::HitBoxXEnd);
    uint16_t d3 = r.w(a0 + off::HitBoxYStart), d4 = r.w(a0 + off::HitBoxYEnd);
    uint16_t d6 = r.w(a0 + off::Z);                     // :164
    uint16_t d5 = 0;                                    // :165
    uint32_t a1 = kPlayer;                              // :166
    int d7 = 0xF;                                       // :167
    for (;;) {
        if (a1 != a0) {                                 // :170-171
            bool ok = true;
            if (d1 > r.w(a1 + off::HitBoxXEnd)) ok = false;    // :172-173
            else if (d2 < r.w(a1 + off::HitBoxXStart)) ok = false;  // :174-175
            else if (d3 > r.w(a1 + off::HitBoxYEnd)) ok = false;
            else if (d4 < r.w(a1 + off::HitBoxYStart)) ok = false;
            else if (d6 <= r.w(a1 + off::HitBoxZEnd)) ok = false;  // :180-181 bls
            else if (d5 > r.w(a1 + off::HitBoxZEnd)) ok = false;   // :182-183 bhi
            else if (r.b(a1 + off::StateFlags) != 0) ok = false;   // :184-185
            if (ok) d5 = uint16_t(r.w(a1 + off::HitBoxZEnd) + 1);  // :186-187
        }
        a1 += SPRITE_SIZE;                              // :190
        if (r.b(a1) & 0x80) break;                      // :191-192 tst.b (a1); dbmi
        if (--d7 < 0) break;
    }
    return d5;
}

// GetDropDistance, gravity.asm:67-90: d5 = Z - max(floor, sprite floor)
inline uint16_t GetDropDistance(Ram& r, uint32_t a0) {
    uint16_t d4 = r.b(a0 + off::FloorHeight);                   // :69-70
    if (r.b(a0 + off::MovedDirFlags) & 0x0F) {                  // :71-73
        FloorResult f = GetHighestFloorUnder(r, a0, r.w(a0 + off::Z));  // :74-75
        d4 = f.d4;
        r.sb(a0 + off::FloorHeight, uint8_t(d4));               // :76
    }
    uint16_t d5 = GetSpriteFloorUnder(r, a0);                   // :79-81
    if (!(d4 >= d5)) d4 = d5;                                   // :82-84
    return uint16_t(r.w(a0 + off::Z) - d4);                     // :87-88
}

// ProcessGravity, gravity.asm:23-56 (shared by player and sprites)
inline void ProcessGravity(Ram& r, uint32_t a0) {
    uint16_t d4 = r.roomMinHeight;                              // :24-25
    if (r.w(a0 + off::Z) == d4) return;                         // :26-27
    uint8_t fr = r.b(a0 + off::FallRate);                       // :28
    if (fr & 0x80) return;                                      // :29
    uint8_t d0 = fr & 0x1F;                                     // :30-31
    if (d0 > 0x10) d0 = 0x10;                                   // :32-34 bls
    r.sb(a0 + off::FallRate, uint8_t(r.b(a0 + off::FallRate) & 0xE0));  // :37
    uint16_t d2 = kFallAcceleration[d0];                        // :38-39
    d0 = uint8_t(d0 + 1);                                       // :40
    uint16_t d5 = GetDropDistance(r, a0);                       // :41
    if (!(d5 > d2)) {                                           // :42-43 bhi _applyFall
        d0 = 0;                                                 // :44
        d2 = d5;                                                // :45
        if (d2 == 0) {                                          // :46
            r.sb(a0 + off::FallRate, uint8_t(r.b(a0 + off::FallRate) | d0));  // :53
            return;
        }
    }
    r.sw(a0 + off::Z, uint16_t(r.w(a0 + off::Z) - d2));         // :49
    r.sw(a0 + off::HitBoxZEnd, uint16_t(r.w(a0 + off::HitBoxZEnd) - d2));  // :50
    r.sb(a0 + off::FallRate, uint8_t(r.b(a0 + off::FallRate) | d0));  // :53
}

// ApplyGravity, gravity.asm:9-17: returns d6 = distance fallen (word)
inline uint16_t ApplyGravity(Ram& r, uint32_t a0) {
    uint16_t d6 = r.w(a0 + off::Z);                             // :10
    ProcessGravity(r, a0);                                      // :11
    d6 = uint16_t(d6 - r.w(a0 + off::Z));                       // :12
    if (d6 != 0) r.sb(a0 + off::Action1, uint8_t(r.b(a0 + off::Action1) | (1 << ACTB_FALL)));  // :13-14
    return d6;
}
inline uint16_t ApplyGravityPlayer(Ram& r) { return ApplyGravity(r, kPlayer); }  // :5-6

// GetClearanceAbove, gravity.asm:198-235: d5 = gap between a5's head and the lowest sprite above
inline uint16_t GetClearanceAbove(Ram& r, uint32_t a5) {
    uint16_t d1 = r.w(a5 + off::HitBoxXStart), d2 = r.w(a5 + off::HitBoxXEnd);
    uint16_t d3 = r.w(a5 + off::HitBoxYStart), d4 = r.w(a5 + off::HitBoxYEnd);
    uint16_t d6 = r.w(a5 + off::HitBoxZEnd);            // :203
    uint16_t d5 = 0xFFFF;                               // :204
    uint32_t a1 = kPlayer;                              // :205
    int d7 = 0xF;                                       // :206
    for (;;) {
        bool ok = a1 != a5;                                         // :209-210
        if (ok && btstb(r.b(a1 + off::StateFlags), SF_CARRIED)) ok = false;  // :211-212
        if (ok && d1 > r.w(a1 + off::HitBoxXEnd)) ok = false;       // :213-214
        if (ok && d2 < r.w(a1 + off::HitBoxXStart)) ok = false;     // :215-216
        if (ok && d3 > r.w(a1 + off::HitBoxYEnd)) ok = false;       // :217-218
        if (ok && d4 < r.w(a1 + off::HitBoxYStart)) ok = false;     // :219-220
        if (ok && d6 >= r.w(a1 + off::Z)) ok = false;               // :221-222 bcc
        if (ok && d5 <= r.w(a1 + off::Z)) ok = false;               // :223-224 bls
        if (ok && r.b(a1 + off::StateFlags) != 0) ok = false;       // :225-226
        if (ok) d5 = r.w(a1 + off::Z);                              // :227
        a1 += SPRITE_SIZE;                                          // :230
        if (r.b(a1) & 0x80) break;                                  // :231-232
        if (--d7 < 0) break;
    }
    d5 = uint16_t((d5 & 0xFF00) | uint8_t(d5 - 1));                 // :233 subq.b
    return uint16_t(d5 - r.w(a5 + off::HitBoxZEnd));                // :234
}

// ValidateSpritePosition, gravity.asm:241-265
struct ValidateResult {
    bool carry = false;  // invalid position
    uint32_t a1 = 0;     // collider on a sprite hit; kRomZero on a floor block
};
inline ValidateResult ValidateSpritePosition(Ram& r, const Config& c, uint32_t a5) {
    uint16_t d0 = uint16_t(a5);                                     // :243-244
    CollResult cr = CheckForCollision(r, d0);                       // :245
    if (cr.carry) return {true, cr.a1};                             // :246, :257-260
    uint32_t a0 = a5;                                               // :247
    uint16_t d7 = uint16_t((cr.d7 & 0xFF00) | c.romByteFF);         // :248 move.b ($FF).w,d7
    FloorResult f = GetHighestFloorUnder(r, a0, d7);                // :249
    if (f.d1) return {true, kRomZero};                              // :250-251, :262-265
    if (f.d4 > r.w(a0 + off::Z)) return {true, kRomZero};           // :252-253
    return {false, cr.a1};                                          // :254-255
}

// FindSpriteUnderneath, gravity.asm:272-342: d0 = struct offset or $FFFF
inline uint16_t FindSpriteUnderneath(Ram& r, uint32_t a5) {
    uint32_t a0 = kPlayer;                                          // :273
    uint16_t d0 = uint16_t(r.w(a5 + off::Z) - 1);                   // :274-275
    r.scratch1800 = 0;                                              // :276
    r.scratch1804 = 0;                                              // :277
    int d7 = 0xF;                                                   // :278
    for (;;) {
        if (r.w(a0 + off::HitBoxZEnd) == d0) {                      // :281-282
            uint16_t d1 = r.w(a5 + off::HitBoxXStart), d2 = r.w(a5 + off::HitBoxXEnd);
            uint16_t d3 = r.w(a5 + off::HitBoxYStart), d4 = r.w(a5 + off::HitBoxYEnd);
            if (!(d1 > r.w(a0 + off::HitBoxXEnd)) && !(d2 < r.w(a0 + off::HitBoxXStart)) &&
                !(d3 > r.w(a0 + off::HitBoxYEnd)) && !(d4 < r.w(a0 + off::HitBoxYStart))) {  // :287-294
                uint16_t d5 = uint16_t(r.w(a0 + off::HitBoxXEnd) - d1);   // :295-296
                uint16_t d6 = uint16_t(d2 - r.w(a0 + off::HitBoxXStart)); // :297-298
                if (!(d6 >= d5)) d5 = d6;                                 // :299-301
                d6 = uint16_t(r.w(a0 + off::HitBoxYEnd) - d3);            // :304-305
                d4 = uint16_t(d4 - r.w(a0 + off::HitBoxYStart));          // :306
                if (!(d4 >= d6)) d6 = d4;                                 // :307-309
                uint8_t s = r.b(a5 + off::RotationAndSize) & 0x3E;        // :312-313
                if (!(uint8_t(d5) < s) && !(uint8_t(d6) < s))             // :314-317 cmp.b
                    return uint16_t(a0);                                  // :318-319, :336-338
                d6 = uint16_t(d6 + d5);                                   // :323
                if (!(d6 <= r.scratch1800)) {                             // :324-325
                    r.scratch1800 = d6;                                   // :326
                    r.scratch1804 = a0 + 1;                               // :327 (address, never 0)
                }
            }
        }
        a0 += SPRITE_SIZE;                                          // :330
        if (r.b(a0) & 0x80) break;                                  // :331-332
        if (--d7 < 0) break;
    }
    if (r.scratch1804 == 0) return 0xFFFF;                          // :333-334, :340-342
    return uint16_t(r.scratch1804 - 1);                             // :336-338
}

// ---------------------------------------------------------------------------
// Jumping, gamelogic/playerjump.asm
// ---------------------------------------------------------------------------
// HandleJumpRise, playerjump.asm:33-55 (a5 = entity, d0 = jump frame)
inline void HandleJumpRise(Ram& r, uint32_t a5, uint16_t d0) {
    uint16_t d5 = GetClearanceAbove(r, a5);                         // :34
    uint16_t d1 = sext8(d0 < 16 ? kJumpAcceleration[d0] : 0x01);    // :35-36
    if (d0 >= 16) r.anomaly = true;                                 // read past the table
    if (!(d1 > d5)) {                                               // :37-38 bhi _jumpApex
        r.sw(a5 + off::Z, uint16_t(r.w(a5 + off::Z) + d1));         // :39
        r.sw(a5 + off::HitBoxZEnd, uint16_t(r.w(a5 + off::HitBoxZEnd) + d1));  // :40
        r.sb(a5 + off::JumpRate, uint8_t(r.b(a5 + off::JumpRate) & 0xE0));    // :41
        d0 = addb(d0, 1);                                           // :42
        if (uint8_t(d0) < 0x0C) {                                   // :43-44
            r.sb(a5 + off::JumpRate, uint8_t(r.b(a5 + off::JumpRate) | uint8_t(d0)));  // :51
            r.sb(a5 + off::FallRate, uint8_t(r.b(a5 + off::FallRate) | 0x80));        // :52
            return;
        }
    }
    r.sw(a5 + off::FallRate, uint16_t(r.w(a5 + off::FallRate) & 0x60E0));  // :47 _jumpApex
}

// HandleJump, playerjump.asm:6-27 (player)
inline void HandleJump(Ram& r) {
    uint16_t d0 = r.b(kPlayer + off::JumpRate) & 0x1F;              // :7-8
    if (d0 == 0) {                                                  // :9
        uint8_t d2 = r.carryPhase;                                  // :10
        if (d2 != 0 && d2 < 0x17) return;                           // :11-13
        if (r.jumpButtonLatch != 0) return;                         // :16-17
        if (!(r.controller1 & CTRLBF_B)) return;                    // :18-20
        r.jumpButtonLatch = CTRLBF_B;                               // :21
        r.log.push_back("SND_Jump");                                // :22-23
    }
    HandleJumpRise(r, kPlayer, d0);                                 // :26-33
}

// ---------------------------------------------------------------------------
// Player movement, gamelogic/playermovement.asm
// ---------------------------------------------------------------------------
inline void SetActHi(Ram& r, uint8_t bit) { r.sb(off::QueuedAction, uint8_t(r.b(off::QueuedAction) | (1 << bit))); }
inline bool ClrActHi(Ram& r, uint8_t bit) {  // bclr: returns the old bit
    bool was = btstb(r.b(off::QueuedAction), bit);
    r.sb(off::QueuedAction, uint8_t(r.b(off::QueuedAction) & ~(1 << bit)));
    return was;
}
inline void ViewRiseZ(Ram& r, uint16_t d7) { r.viewRise += d7; r.playerMoving = 1; }  // :983-1056 (camera only)
inline void ViewDropZ(Ram& r, uint16_t d7) { r.viewDrop += d7; r.playerMoving = 1; }  // :913-981 (camera only)

inline void HandleUpRight(Ram& r, const Config& c, uint32_t a0, int depth = 0);
inline void HandleDownRight(Ram& r, const Config& c, uint32_t a0, int depth = 0);
inline void HandleDownLeft(Ram& r, const Config& c, uint32_t a0, int depth = 0);
inline void HandleUpLeft(Ram& r, const Config& c, uint32_t a0, int depth = 0);

namespace detail {
// The shared _xxClip body (NE :288-315, SE :420-446, SW :546-572, NW :710-737).
// Returns true if the move is blocked (collider found; probe to be reverted).
inline bool ClipCollide(Ram& r, const Config& c) {
    CollResult res;
    // clr.w d0 (player)
    if (r.playerHurtTimer != 0) {                                   // tst.b g_PlayerHurtTimer
        res = CollisionDetectNonHostile(r, c);                      // _xxHurtPush
    } else if (btstb(r.playerStatus, STATUS_COLLIDED)) {            // _xxCollide
        if (!c.fixColl2) return false;                              //   bne _xxCommit
        res = CollisionDetectNonHostile(r, c);                      //   bne _xxHurtPush
    } else {
        res = CollisionDetect(r, 0);
    }
    if (!res.carry) return false;                                   // _xxCollRes: bcc _xxCommit
    if (r.b(res.a0 + off::InteractFlags) & 0x80) QueueContactDamage(r, res.a0);  // tst.b IF(a0); bpl
    return true;                                                    // _xxTouch
}
inline void ReloadGround(Ram& r) {
    uint16_t a6 = r.w(kPlayer + off::HeightmapOffset);
    r.prevGroundHeight = r.w(kPlayer + off::GroundHeight);
    r.sw(kPlayer + off::GroundHeight, r.hmWord(a6));
}
}  // namespace detail

// HandleUpRight (NE, -Y), playermovement.asm:215-383
inline void HandleUpRight(Ram& r, const Config& c, uint32_t a0, int depth) {
    if (depth > 8) { r.anomaly = true; return; }
    const uint32_t a5 = kPlayer;
    if (r.controllerPlayback == 0) r.playerStatus &= uint8_t(~(1 << STATUS_FLIP_DIR));  // :216-218
    auto revert = [&] {                                             // _revertProbeNE :318-322
        r.sw(a5 + off::HitBoxYStart, uint16_t(r.w(a5 + off::HitBoxYStart) + r.playerSpeed));
        r.sw(a5 + off::HitBoxYEnd, uint16_t(r.w(a5 + off::HitBoxYEnd) + r.playerSpeed));
    };
    uint16_t d1 = r.w(a5 + off::HitBoxYStart);                      // :221
    r.sw(a5 + off::HitBoxYStart, uint16_t(d1 - r.playerSpeed));     // :222-223
    r.sw(a5 + off::HitBoxYEnd, uint16_t(r.w(a5 + off::HitBoxYEnd) - r.playerSpeed));  // :224
    uint8_t n0 = r.w(a5 + off::HitBoxYStart) & 0x08, o1 = d1 & 0x08;  // :225-227
    bool clip = o1 >= n0;                                           // :228-229 bcc _neClip
    WallResult wr;
    if (!clip) {
        wr = CheckWallNE(r);                                        // :230
        if (!wr.carry) clip = true;                                 // :231
        else if (btstb(r.b(off::QueuedAction), ACTBH_RIDING) &&     // :232-233
                 (r.b(a0 + off::GroundHeight) & 0x10))              // :234
            clip = true;                                            // :235
    }
    if (!clip) {
        // _neBlocked :237-251
        revert();
        uint8_t d2 = uint8_t((r.b(a5 + off::SubX) + 1) & 0xFE);
        if (d2 == 0x08 && (r.b(a5 + off::GroundType) & 0x3F) == FLOOR_LADDER_NE) {
            if (GetClearanceAbove(r, a5) == 0) return;              // :248-251
            // _neLadder :253-274
            r.sw(a5 + off::Z, uint16_t(r.w(a5 + off::Z) + 1));
            r.sw(a5 + off::HitBoxZEnd, uint16_t(r.w(a5 + off::HitBoxZEnd) + 1));
            bool was = btstb(r.b(off::QueuedAction), ACTBH_CLIMB);
            SetActHi(r, ACTBH_CLIMB);
            if (!was) {
                r.sw(a5 + off::AnimationFrame, 0);
                r.sb(a5 + off::AnimPhase, 0xFF);
                r.sb(a5 + off::JumpRate, uint8_t(r.b(a5 + off::JumpRate) & 0xE0));
            }
            r.sb(a5 + off::RotationAndSize, uint8_t(r.b(a5 + off::RotationAndSize) & ~DIR_MASK));  // :263
            r.sb(a5 + off::AnimPhase, uint8_t(r.b(a5 + off::AnimPhase) + 1));
            r.sb(a5 + off::FallRate, 0);
            if ((r.vblankCounterLow & 3) == 0) r.log.push_back("SND_JumpLand");
            ViewRiseZ(r, 1);
            return;
        }
        // _neDeflect :276-286
        ClrActHi(r, ACTBH_CLIMB);
        r.playerSpeed = 1;
        if ((wr.d5 & 0x3F) != 0x0E) {
            if (wr.d3 >= wr.d0) return HandleUpLeft(r, c, a0, depth + 1);
            if (wr.d3 >= wr.d1) return HandleDownRight(r, c, a0, depth + 1);
        }
    } else {
        // _neClip :288-315
        ClrActHi(r, ACTBH_CLIMB);
        if (detail::ClipCollide(r, c)) {
            revert();
        } else {
            // _neCommit :325-329
            if (btstb(r.b(a5 + off::StateFlags), SF_HALF_SPEED)) {
                r.playerSpeed >>= 1;
                revert();
            }
            // _neApply :331-346
            uint16_t d0 = r.w(a5 + off::CentreY);
            uint8_t ob = uint8_t(d0) & 0x08;
            d0 = uint16_t(d0 - r.playerSpeed);
            r.sw(a5 + off::CentreY, d0);
            r.sb(a5 + off::SubY, uint8_t(d0 & 0x0F));
            if (ob < (uint8_t(d0) & 0x08)) {                        // cmp.b d0,d1; bcc
                r.sb(a5 + off::Y, uint8_t(r.b(a5 + off::Y) - 1));
                r.sw(a5 + off::HeightmapOffset, uint16_t(r.w(a5 + off::HeightmapOffset) - 0x94));
                detail::ReloadGround(r);
            }
            r.playerMoving = 1;                                     // :348-373 camera (not modelled)
        }
    }
    // _neFinish :375-383
    if (ClrActHi(r, ACTBH_RIDING)) return;
    r.sb(kPlayer + off::RotationAndSize, uint8_t(r.b(kPlayer + off::RotationAndSize) & ~DIR_MASK));
    r.sb(kPlayer + off::Action1, uint8_t(r.b(kPlayer + off::Action1) | (1 << ACTB_WALK_NE)));
    r.sb(kPlayer + off::MovedDirFlags, uint8_t(r.b(kPlayer + off::MovedDirFlags) | (1 << MDF_MOVED_NE)));
}

// HandleDownRight (SE, +X), playermovement.asm:385-515
inline void HandleDownRight(Ram& r, const Config& c, uint32_t a0, int depth) {
    if (depth > 8) { r.anomaly = true; return; }
    const uint32_t a5 = kPlayer;
    if (r.controllerPlayback == 0) r.playerStatus &= uint8_t(~(1 << STATUS_FLIP_DIR));  // :386-388
    auto revert = [&] {                                             // _revertProbeSE :449-453
        r.sw(a5 + off::HitBoxXStart, uint16_t(r.w(a5 + off::HitBoxXStart) - r.playerSpeed));
        r.sw(a5 + off::HitBoxXEnd, uint16_t(r.w(a5 + off::HitBoxXEnd) - r.playerSpeed));
    };
    ClrActHi(r, ACTBH_CLIMB);                                       // :391
    uint16_t d1 = r.w(a5 + off::HitBoxXEnd);                        // :392
    r.sw(a5 + off::HitBoxXStart, uint16_t(r.w(a5 + off::HitBoxXStart) + r.playerSpeed));  // :393-394
    r.sw(a5 + off::HitBoxXEnd, uint16_t(r.w(a5 + off::HitBoxXEnd) + r.playerSpeed));      // :395
    uint8_t n0 = r.w(a5 + off::HitBoxXEnd) & 0x08, o1 = d1 & 0x08;  // :396-398
    bool clip = o1 <= n0;                                           // :399-400 bls _seClip
    WallResult wr;
    if (!clip) {
        wr = CheckWallSE(r);                                        // :401
        if (!wr.carry) clip = true;                                 // :402
        else if (btstb(r.b(off::QueuedAction), ACTBH_RIDING) &&     // :403-404
                 (r.b(a0 + off::GroundHeight) & 0x10))              // :405
            clip = true;                                            // :406
    }
    if (!clip) {
        // _seDeflect :408-418
        revert();
        r.playerSpeed = 1;
        if ((wr.d5 & 0x3F) != 0x0E) {
            if (wr.d3 >= wr.d0) return HandleUpRight(r, c, a0, depth + 1);
            if (wr.d3 >= wr.d1) return HandleDownLeft(r, c, a0, depth + 1);
        }
    } else {
        // _seClip :420-446
        if (detail::ClipCollide(r, c)) {
            revert();
        } else {
            // _seCommit :456-460
            if (btstb(r.b(a5 + off::StateFlags), SF_HALF_SPEED)) {
                r.playerSpeed >>= 1;
                revert();
            }
            // _seApply :462-477
            uint16_t d0 = r.w(a5 + off::CentreX);
            uint8_t ob = uint8_t(d0) & 0x08;
            d0 = uint16_t(d0 + r.playerSpeed);
            r.sw(a5 + off::CentreX, d0);
            r.sb(a5 + off::SubX, uint8_t(d0 & 0x0F));
            if ((uint8_t(d0) & 0x08) < ob) {                        // cmp.b d1,d0; bcc
                r.sb(a5 + off::X, uint8_t(r.b(a5 + off::X) + 1));
                r.sw(a5 + off::HeightmapOffset, uint16_t(r.w(a5 + off::HeightmapOffset) + 2));
                detail::ReloadGround(r);
            }
            r.playerMoving = 1;
        }
    }
    // _seFinish :506-515
    if (ClrActHi(r, ACTBH_RIDING)) return;
    r.sb(kPlayer + off::RotationAndSize, uint8_t((r.b(kPlayer + off::RotationAndSize) & ~DIR_MASK) | DIR_SE));
    r.sb(kPlayer + off::Action1, uint8_t(r.b(kPlayer + off::Action1) | (1 << ACTB_WALK_SE)));
    r.sb(kPlayer + off::MovedDirFlags, uint8_t(r.b(kPlayer + off::MovedDirFlags) | (1 << MDF_MOVED_SE)));
}

// HandleDownLeft (SW, +Y), playermovement.asm:517-641
inline void HandleDownLeft(Ram& r, const Config& c, uint32_t a0, int depth) {
    if (depth > 8) { r.anomaly = true; return; }
    const uint32_t a5 = kPlayer;
    if (r.controllerPlayback == 0) r.playerStatus &= uint8_t(~(1 << STATUS_FLIP_DIR));  // :518-520
    auto revert = [&] {                                             // _revertProbeSW :575-579
        r.sw(a5 + off::HitBoxYStart, uint16_t(r.w(a5 + off::HitBoxYStart) - r.playerSpeed));
        r.sw(a5 + off::HitBoxYEnd, uint16_t(r.w(a5 + off::HitBoxYEnd) - r.playerSpeed));
    };
    ClrActHi(r, ACTBH_CLIMB);                                       // :523
    uint16_t d1 = r.w(a5 + off::HitBoxYEnd);                        // :524
    r.sw(a5 + off::HitBoxYStart, uint16_t(r.w(a5 + off::HitBoxYStart) + r.playerSpeed));  // :525-526
    r.sw(a5 + off::HitBoxYEnd, uint16_t(r.w(a5 + off::HitBoxYEnd) + r.playerSpeed));      // :527
    uint8_t n0 = r.w(a5 + off::HitBoxYEnd) & 0x08, o1 = d1 & 0x08;  // :528-530
    bool clip = o1 <= n0;                                           // :531-532 bls _swClip
    WallResult wr;
    if (!clip) {
        wr = CheckWallSW(r);                                        // :533
        if (!wr.carry) clip = true;                                 // :534 (no raft test in this copy)
    }
    if (!clip) {
        // :535-544
        revert();
        r.playerSpeed = 1;
        if ((wr.d5 & 0x3F) != 0x0E) {
            if (wr.d3 >= wr.d0) return HandleUpLeft(r, c, a0, depth + 1);
            if (wr.d3 >= wr.d1) return HandleDownRight(r, c, a0, depth + 1);
        }
    } else {
        // _swClip :546-572
        if (detail::ClipCollide(r, c)) {
            revert();
        } else {
            // _swCommit :582-586
            if (btstb(r.b(a5 + off::StateFlags), SF_HALF_SPEED)) {
                r.playerSpeed >>= 1;
                revert();
            }
            // _swApply :588-603
            uint16_t d0 = r.w(a5 + off::CentreY);
            uint8_t ob = uint8_t(d0) & 0x08;
            d0 = uint16_t(d0 + r.playerSpeed);
            r.sw(a5 + off::CentreY, d0);
            r.sb(a5 + off::SubY, uint8_t(d0 & 0x0F));
            if ((uint8_t(d0) & 0x08) < ob) {
                r.sb(a5 + off::Y, uint8_t(r.b(a5 + off::Y) + 1));
                r.sw(a5 + off::HeightmapOffset, uint16_t(r.w(a5 + off::HeightmapOffset) + 0x94));
                detail::ReloadGround(r);
            }
            r.playerMoving = 1;
        }
    }
    // _swFinish :632-641
    if (ClrActHi(r, ACTBH_RIDING)) return;
    r.sb(kPlayer + off::RotationAndSize, uint8_t((r.b(kPlayer + off::RotationAndSize) & ~DIR_MASK) | DIR_SW));
    r.sb(kPlayer + off::Action1, uint8_t(r.b(kPlayer + off::Action1) | (1 << ACTB_WALK_SW)));
    r.sb(kPlayer + off::MovedDirFlags, uint8_t(r.b(kPlayer + off::MovedDirFlags) | (1 << MDF_MOVED_SW)));
}

// HandleUpLeft (NW, -X), playermovement.asm:643-806
inline void HandleUpLeft(Ram& r, const Config& c, uint32_t a0, int depth) {
    if (depth > 8) { r.anomaly = true; return; }
    const uint32_t a5 = kPlayer;
    if (r.controllerPlayback == 0) r.playerStatus &= uint8_t(~(1 << STATUS_FLIP_DIR));  // :644-646
    auto revert = [&] {                                             // _revertProbeNW :740-744
        r.sw(a5 + off::HitBoxXStart, uint16_t(r.w(a5 + off::HitBoxXStart) + r.playerSpeed));
        r.sw(a5 + off::HitBoxXEnd, uint16_t(r.w(a5 + off::HitBoxXEnd) + r.playerSpeed));
    };
    uint16_t d1 = r.w(a5 + off::HitBoxXStart);                      // :649
    r.sw(a5 + off::HitBoxXStart, uint16_t(d1 - r.playerSpeed));     // :650-651
    r.sw(a5 + off::HitBoxXEnd, uint16_t(r.w(a5 + off::HitBoxXEnd) - r.playerSpeed));  // :652
    uint8_t n0 = r.w(a5 + off::HitBoxXStart) & 0x08, o1 = d1 & 0x08;  // :653-655
    bool clip = o1 >= n0;                                           // :656-657 bcc _nwClip
    WallResult wr;
    if (!clip) {
        wr = CheckWallNW(r);                                        // :658
        if (!wr.carry) clip = true;                                 // :659 (no raft test in this copy)
    }
    if (!clip) {
        revert();                                                   // :660
        uint8_t d2 = uint8_t((r.b(a5 + off::SubX) + 1) & 0xFE);     // :661-664 (SubX, as in the NE copy)
        if (d2 == 0x08 && (r.b(a5 + off::GroundType) & 0x3F) == FLOOR_LADDER_NW) {  // :665-669
            if (GetClearanceAbove(r, a5) == 0) return;              // :670-673
            // _nwLadder :675-696
            r.sw(a5 + off::Z, uint16_t(r.w(a5 + off::Z) + 1));
            r.sw(a5 + off::HitBoxZEnd, uint16_t(r.w(a5 + off::HitBoxZEnd) + 1));
            bool was = btstb(r.b(off::QueuedAction), ACTBH_CLIMB);
            SetActHi(r, ACTBH_CLIMB);
            if (!was) {
                r.sw(a5 + off::AnimationFrame, 0);
                r.sb(a5 + off::AnimPhase, 0xFF);
                r.sw(a5 + off::FallRate, uint16_t(r.w(a5 + off::FallRate) & 0x60E0));  // :682
            }
            r.sb(a5 + off::RotationAndSize, uint8_t(r.b(a5 + off::RotationAndSize) | DIR_NW));  // :685
            r.sb(a5 + off::AnimPhase, uint8_t(r.b(a5 + off::AnimPhase) + 1));
            r.sb(a5 + off::FallRate, 0);
            if ((r.vblankCounterLow & 3) == 0) r.log.push_back("SND_JumpLand");
            ViewRiseZ(r, 1);
            return;
        }
        // _nwDeflect :698-708
        ClrActHi(r, ACTBH_CLIMB);
        r.playerSpeed = 1;
        if ((wr.d5 & 0x3F) != 0x0E) {
            if (wr.d3 >= wr.d0) return HandleUpRight(r, c, a0, depth + 1);
            if (wr.d3 >= wr.d1) return HandleDownLeft(r, c, a0, depth + 1);
        }
    } else {
        // _nwClip :710-737
        ClrActHi(r, ACTBH_CLIMB);
        if (detail::ClipCollide(r, c)) {
            revert();
        } else {
            // _nwCommit :747-751
            if (btstb(r.b(a5 + off::StateFlags), SF_HALF_SPEED)) {
                r.playerSpeed >>= 1;
                revert();
            }
            // _nwApply :753-768
            uint16_t d0 = r.w(a5 + off::CentreX);
            uint8_t ob = uint8_t(d0) & 0x08;
            d0 = uint16_t(d0 - r.playerSpeed);
            r.sw(a5 + off::CentreX, d0);
            r.sb(a5 + off::SubX, uint8_t(d0 & 0x0F));
            if (ob < (uint8_t(d0) & 0x08)) {
                r.sb(a5 + off::X, uint8_t(r.b(a5 + off::X) - 1));
                r.sw(a5 + off::HeightmapOffset, uint16_t(r.w(a5 + off::HeightmapOffset) - 2));
                detail::ReloadGround(r);
            }
            r.playerMoving = 1;
        }
    }
    // _nwFinish :798-806
    if (ClrActHi(r, ACTBH_RIDING)) return;
    r.sb(kPlayer + off::RotationAndSize, uint8_t(r.b(kPlayer + off::RotationAndSize) | DIR_NW));
    r.sb(kPlayer + off::Action1, uint8_t(r.b(kPlayer + off::Action1) | (1 << ACTB_WALK_NW)));
    r.sb(kPlayer + off::MovedDirFlags, uint8_t(r.b(kPlayer + off::MovedDirFlags) | (1 << MDF_MOVED_NW)));
}

// Handle{Up,Right,Down,Left}Button, playermovement.asm:162-208
inline void HandleUpButton(Ram& r, const Config& c, uint32_t a0) {
    bool b6 = btstb(r.b(kPlayer + off::RotationAndSize), 6);
    bool flip = r.playerStatus & 0x80;
    if (!flip) return b6 ? HandleUpLeft(r, c, a0) : HandleUpRight(r, c, a0);
    return b6 ? HandleUpRight(r, c, a0) : HandleUpLeft(r, c, a0);
}
inline void HandleRightButton(Ram& r, const Config& c, uint32_t a0) {
    bool b6 = btstb(r.b(kPlayer + off::RotationAndSize), 6);
    bool flip = r.playerStatus & 0x80;
    if (!flip) return b6 ? HandleDownRight(r, c, a0) : HandleUpRight(r, c, a0);
    return b6 ? HandleUpRight(r, c, a0) : HandleDownRight(r, c, a0);
}
inline void HandleDownButton(Ram& r, const Config& c, uint32_t a0) {
    bool b6 = btstb(r.b(kPlayer + off::RotationAndSize), 6);
    bool flip = r.playerStatus & 0x80;
    if (!flip) return b6 ? HandleDownRight(r, c, a0) : HandleDownLeft(r, c, a0);
    return b6 ? HandleDownLeft(r, c, a0) : HandleDownRight(r, c, a0);
}
inline void HandleLeftButton(Ram& r, const Config& c, uint32_t a0) {
    bool b6 = btstb(r.b(kPlayer + off::RotationAndSize), 6);
    bool flip = r.playerStatus & 0x80;
    if (!flip) return b6 ? HandleUpLeft(r, c, a0) : HandleDownLeft(r, c, a0);
    return b6 ? HandleDownLeft(r, c, a0) : HandleUpLeft(r, c, a0);
}

// HandleDirectionalControl jump table, playermovement.asm:125-160 (index = control value 0..31)
inline void HandleDirectionalControl(Ram& r, const Config& c, uint8_t idx, uint32_t a0) {
    switch (idx & 0x1F) {
        case 0x01: case 0x12: return HandleUpButton(r, c, a0);
        case 0x02: case 0x11: return HandleDownButton(r, c, a0);
        case 0x04: case 0x18: return HandleLeftButton(r, c, a0);
        case 0x05: case 0x1A: return HandleUpLeft(r, c, a0);
        case 0x06: case 0x19: return HandleDownLeft(r, c, a0);
        case 0x08: case 0x14: return HandleRightButton(r, c, a0);
        case 0x09: case 0x16: return HandleUpRight(r, c, a0);
        case 0x0A: case 0x15: return HandleDownRight(r, c, a0);
        default: return;  // _noMove
    }
}

// HandleDirectionalInput, playermovement.asm:80-111. a0 = the value a0 holds
// on entry to the movers (after CheckForCollision it is where that scan stopped).
inline void HandleDirectionalInput(Ram& r, const Config& c) {
    r.playerStatus &= uint8_t(~(1 << STATUS_COLLIDED));             // :81
    CollResult cr = CheckForCollision(r, 0);                        // :82-83
    if (cr.carry) r.playerStatus |= (1 << STATUS_COLLIDED);         // :84-85
    r.playerSpeed = 2;                                              // :88-95
    if (c.debugSpeed) { r.playerSpeed = 8; if (!(r.controller2 & CTRLBF_C)) r.playerSpeed = 2; }
    uint8_t d0 = r.controller1 & 0x0F;                              // :98-100
    if (r.controllerPlayback == 0) d0 |= uint8_t((r.playerStatus & 0x02) << 3);  // :101-106
    HandleDirectionalControl(r, c, d0, cr.a0);                      // :108-111
}

// MoveWithPlatform, playermovement.asm:7-35 (+ _platformSteer :115-118)
inline void MoveWithPlatform(Ram& r, const Config& c) {
    uint16_t su = r.w(kPlayer + off::SpriteUnderneath);             // :8
    if (su & 0x8000) return;                                        // :9
    uint32_t a0 = su;                                               // :10-11
    uint16_t d2 = r.playerSpeed;                                    // :12
    uint16_t d0 = r.b(a0 + off::Speed) & 0x0F;                      // :13-14
    if (d0 == 0) return;                                            // :15
    r.playerSpeed = d0;                                             // :16
    SetActHi(r, ACTBH_RIDING);                                      // :17
    uint8_t d1 = r.b(a0 + off::Action1);                            // :18
    uint8_t ctl = 0;
    if (d1 & 1) ctl = 0x09;                                         // :19-21
    else if (d1 & 2) ctl = 0x06;                                    // :22-24
    else if (d1 & 4) ctl = 0x05;                                    // :25-27
    else if (d1 & 8) ctl = 0x0A;                                    // :28-30
    if (ctl) return HandleDirectionalControl(r, c, ctl & 0x0F, a0); // _platformSteer
    r.playerSpeed = d2;                                             // :31
    ClrActHi(r, ACTBH_RIDING);                                      // :32
}

// MoveWithPlatformZ, playermovement.asm:42-73
inline void MoveWithPlatformZ(Ram& r) {
    uint16_t su = r.w(kPlayer + off::SpriteUnderneath);             // :43
    if (su & 0x8000) return;                                        // :44
    uint32_t a0 = su;                                               // :45-46
    if (btstb(r.b(a0 + off::Action1), ACTB_JUMP)) {                 // :47-48
        uint16_t d7 = uint16_t(r.w(a0 + off::HitBoxZEnd) - r.w(kPlayer + off::Z) + 1);  // :49-51
        if (d7 == 0) return;                                        // :52
        r.sw(kPlayer + off::Z, uint16_t(r.w(kPlayer + off::Z) + d7));  // :53
        r.sw(kPlayer + off::HitBoxZEnd, uint16_t(r.w(kPlayer + off::HitBoxZEnd) + d7));  // :54
        return ViewRiseZ(r, d7);                                    // :55
    }
    if (!btstb(r.b(a0 + off::Action1), ACTB_FALL)) return;          // :58-59
    uint16_t d7 = uint16_t(r.w(kPlayer + off::Z) - r.w(a0 + off::HitBoxZEnd) - 1);  // :60-62
    if (d7 == 0) return;                                            // :63
    uint16_t d5 = GetDropDistance(r, kPlayer);                      // :64-65
    d7 = uint16_t((d7 & 0xFF00) | uint8_t(d5));                     // :66 move.b d5,d7
    if (uint8_t(d7) == 0) return;                                   // :67
    r.sw(kPlayer + off::Z, uint16_t(r.w(kPlayer + off::Z) - d7));   // :68
    r.sw(kPlayer + off::HitBoxZEnd, uint16_t(r.w(kPlayer + off::HitBoxZEnd) - d7));  // :69
    ViewDropZ(r, d7);                                               // :70
}

// ProcessJumpAndFall, playermovement.asm:812-852
inline void ProcessJumpAndFall(Ram& r) {
    r.jumpButtonLatch &= r.controller1;                             // :813-814
    if (btstb(r.b(off::QueuedAction), ACTBH_CLIMB)) return;         // :815-816
    uint16_t d7 = ApplyGravityPlayer(r);                            // :817, :834-837
    if (uint8_t(d7) != 0) return ViewDropZ(r, d7);                  // :818-819
    if (btstb(r.b(kPlayer + off::AnimAction1), ACTB_FALL)) r.log.push_back("SND_LadderClimb");  // :820-823
    uint16_t d6 = r.w(kPlayer + off::Z);                            // :840-843
    HandleJump(r);                                                  // :844
    d7 = uint16_t(r.w(kPlayer + off::Z) - d6);                      // :845-847
    if (d7 != 0) r.sb(kPlayer + off::Action1, uint8_t(r.b(kPlayer + off::Action1) | (1 << ACTB_JUMP)));  // :848-849
    if (uint8_t(d7) != 0) ViewRiseZ(r, d7);                         // :826-828
}

// ProcessSpriteJump, sprites/spritebehaviours.asm:2452-2465
inline void ProcessSpriteJump(Ram& r, uint32_t a0) {
    uint32_t a5 = a0;
    uint16_t d0 = r.b(a5 + off::JumpRate) & 0x1F;                   // :2454-2455
    if (d0 == 0) {                                                  // :2456
        bool was = btstb(r.b(a5 + off::JumpRate), 7);               // :2457 bclr #7
        r.sb(a5 + off::JumpRate, uint8_t(r.b(a5 + off::JumpRate) & 0x7F));
        if (!was) return;                                           // :2458
    }
    r.sb(a5 + off::Action1, uint8_t(r.b(a5 + off::Action1) | (1 << ACTB_JUMP)));  // :2461
    HandleJumpRise(r, a5, d0);                                      // :2462
}

// ResetSpriteActions, playermovement.asm:859-907
inline void ResetSpriteActions(Ram& r) {
    uint32_t a0 = kSprite1;                                         // :860
    for (int d7 = 0xE; d7 >= 0; --d7, a0 += SPRITE_SIZE) {          // :861, :892-893
        if (r.b(a0 + off::SpriteType) == SPR_MUMMY3 && r.b(a0 + off::AICounter) != 0)  // :864-867
            r.sw(a0 + off::QueuedAction, uint16_t(r.w(a0 + off::QueuedAction) & 0x6700));  // :868
        else
            r.sw(a0 + off::QueuedAction, uint16_t(r.w(a0 + off::QueuedAction) & 0x6000));  // :872
        uint8_t x = r.b(a0);                                        // :875
        if (x & 0x80) return;                                       // :876
        if (x == 0x7F) continue;                                    // :877-878
        uint16_t d7f = ApplyGravity(r, a0);                         // :880, :899-902
        if (uint8_t(d7f) != 0)                                      // :881-882
            r.sb(a0 + off::Action1, uint8_t(r.b(a0 + off::Action1) | (1 << ACTB_FALL)));  // :884
        else
            ProcessSpriteJump(r, a0);                               // :888, :905-907
    }
}

// FindSpritesUnderneath, playermovement.asm:1141-1175
inline void FindSpritesUnderneath(Ram& r) {
    uint32_t a5 = kPlayer;                                          // :1142
    uint16_t d0 = FindSpriteUnderneath(r, a5);                      // :1145-1149
    for (;;) {
        r.sw(a5 + off::SpriteUnderneath, d0);                       // :1155 _fsuStore
        if (d0 == 0 && (r.b(a5 + off::InteractFlags) & 0x80))       // :1156-1158
            QueueContactDamage(r, a5);                              // :1159-1160
        a5 += SPRITE_SIZE;                                          // :1163
        if (a5 > kEndOfSpriteTable) { r.anomaly = true; return; }   // no terminator: the game runs on
        uint16_t x = r.w(a5);                                       // :1164
        if (x & 0x8000) return;                                     // :1165
        if (uint8_t(x) == 0x7F) { d0 = 0xFFFF; continue; }          // :1166-1167 (Y byte)
        if (r.w(a5 + off::BehavParam) != 0 ||                       // :1168-1169
            btstb(r.b(a5 + off::InteractFlags), IF_LIFTABLE))       // :1170-1172
            d0 = FindSpriteUnderneath(r, a5);
        else
            d0 = 0xFFFF;                                            // :1151-1152 _fsuNone
    }
}

// ValidateSpritesUnderneath, playermovement.asm:1181-1223
inline void ValidateSpritesUnderneath(Ram& r) {
    uint32_t a5 = kPlayer;                                          // :1182
    for (int d7 = 0xF; d7 >= 0; --d7, a5 += SPRITE_SIZE) {          // :1183, :1219-1220
        uint16_t d0 = r.w(a5);                                      // :1186
        if (d0 & 0x8000) return;                                    // :1187
        uint16_t d1 = r.w(a5 + off::SpriteUnderneath);              // :1188
        if (d1 & 0x8000) continue;                                  // :1189
        if (uint8_t(d0) == 0x7F) continue;                          // :1190-1191 (Y byte)
        uint32_t a0 = d1;                                           // :1192-1193
        // :1194-1195 d0 = Z - 1 is computed but unused
        if (r.w(a5 + off::HitBoxXStart) > r.w(a0 + off::HitBoxXEnd) ||   // :1200-1201
            r.w(a5 + off::HitBoxXEnd) < r.w(a0 + off::HitBoxXStart) ||   // :1202-1203
            r.w(a5 + off::HitBoxYStart) > r.w(a0 + off::HitBoxYEnd) ||   // :1204-1205
            r.w(a5 + off::HitBoxYEnd) < r.w(a0 + off::HitBoxYStart)) {   // :1206-1207
            r.sw(a5 + off::SpriteUnderneath, 0xFFFF);               // :1215-1216
            continue;
        }
        if (a5 == kPlayer && (r.b(a0 + off::InteractFlags) & 0x80))  // :1208-1211
            QueueContactDamage(r, a0);                              // :1212
    }
}

// ---------------------------------------------------------------------------
// Parking and load-time placement
// ---------------------------------------------------------------------------
// MoveSpriteOffscreen, gamelogic/ai/enemyaicommon.asm:9-16
inline void MoveSpriteOffscreen(Ram& r, uint32_t a5) {
    r.sb(a5 + off::X, 0x7F);
    r.sb(a5 + off::Y, 0x7F);
    r.sb(a5 + off::CentreX, 0x7F);       // high bytes only
    r.sb(a5 + off::CentreY, 0x7F);
    r.sb(a5 + off::HitBoxXStart, 0x7F);
    r.sb(a5 + off::HitBoxXEnd, 0x7F);
}
// HideSprite, enemyaicommon.asm:20-22
inline void HideSprite(Ram& r, uint32_t a5) {
    r.sb(a5 + off::StateFlags, uint8_t(r.b(a5 + off::StateFlags) | 1));
    MoveSpriteOffscreen(r, a5);
}

// InitSpritePositions, maps/loadroomsprites.asm:551-597
inline void InitSpritePositions(Ram& r, const Config& c) {
    uint32_t a1 = kPlayer;                                          // :552
    for (int d7 = 0xF; d7 >= 0; --d7, a1 += SPRITE_SIZE) {          // :553, :593-594
        uint8_t d0 = r.b(a1);                                       // :556
        if (d0 & 0x80) return;                                      // :557
        if (d0 == 0x7F) continue;                                   // :559-560 (X byte)
        CalcSpriteHitbox(r, a1);                                    // :563
        if (a1 == kPlayer) continue;                                // :565-566
        if (btstb(r.b(a1 + off::StateFlags), SF_HIDDEN)) continue;  // :567-568
        ValidateResult v = ValidateSpritePosition(r, c, a1);        // :569-570
        if (!v.carry) continue;                                     // :571
        // :572-581 (player Z fix-up) is unreachable: the player was skipped above
        if (r.b(a1 + off::InitSpriteGraphic) == SpriteB_Ghost)      // :583-585
            MoveSpriteOffscreen(r, a1);                             // :586
    }
}

// DespawnSpriteInPit, sprites/spritebehaviours.asm:2429-2448 (A3; returns true if parked)
inline bool DespawnSpriteInPit(Ram& r, uint32_t a5) {
    if ((r.b(a5 + off::GroundType) & 0x3F) != FLOOR_PIT) return false;   // :2430-2433 (low byte of the word)
    if (r.b(a5 + off::FallRate) & 0x80) return false;                     // :2434-2435
    uint16_t d0 = uint8_t(r.b(a5 + off::GroundHeight) << 4);              // :2436-2438
    if (d0 != r.w(a5 + off::Z)) return false;                             // :2439-2440
    MoveSpriteOffscreen(r, a5);                                           // :2446
    return true;
}

// ---------------------------------------------------------------------------
// Floor pit / elevator riding tests, gamelogic/floortypes.asm
// ---------------------------------------------------------------------------
enum class FloorTransition { None, PitFall, Elevator, Climb };
struct FloorTransitionResult {
    FloorTransition kind = FloorTransition::None;
    bool fallSound = false;  // SND_Fall (pit, not riding a sprite)
};
// _chkStandingOnFloor, floortypes.asm:534-545
inline bool ChkStandingOnFloor(const Ram& r) {
    uint16_t d0 = uint8_t(r.b(kPlayer + off::GroundHeight) << 4);
    return d0 == r.w(kPlayer + off::Z);
}
// HandleFloorElevator, floortypes.asm:312-327
inline FloorTransitionResult HandleFloorElevator(const Ram& r) {
    uint8_t d0 = uint8_t(r.w(kPlayer + off::Z));                    // :313 Player_Z+1
    if (d0 <= r.roomMaxHeight) return {};                           // :314-315
    if (r.w(kPlayer + off::SpriteUnderneath) & 0x8000) return {};   // :316-317
    if (r.roomClimbDest & 0x8000) return {};                        // :318-319
    return {FloorTransition::Elevator, false};
}
// HandleFloorPit, floortypes.asm:290-308
inline FloorTransitionResult HandleFloorPit(const Ram& r) {
    if (!ChkStandingOnFloor(r)) return HandleFloorElevator(r);      // :291-292
    if (r.roomFallDest & 0x8000) return {};                         // :293-294
    bool sound = (r.w(kPlayer + off::SpriteUnderneath) & 0x8000) != 0;  // :298-301
    return {FloorTransition::PitFall, sound};
}
// HandleFloorLadder, floortypes.asm:335-367: above the room's top -> the room above; otherwise a pit
// in the next cell along +X or +Y (_ladderChkPit) makes this a pit (HandleFloorPit, riding-sensitive).
inline FloorTransitionResult HandleFloorLadder(const Ram& r) {
    uint8_t d0 = uint8_t(r.w(kPlayer + off::Z));                    // :336 Player_Z+1
    if (d0 > r.roomMaxHeight && !(r.roomClimbDest & 0x8000))        // :337-340
        return {FloorTransition::Climb, false};
    uint16_t hmo = r.w(kPlayer + off::HeightmapOffset);             // :350-352
    if ((r.hm(uint16_t(hmo + 2 + 1)) & 0x3F) == FLOOR_PIT) return HandleFloorPit(r);     // :353-358
    if ((r.hm(uint16_t(hmo + 0x94 + 1)) & 0x3F) == FLOOR_PIT) return HandleFloorPit(r);  // :359-366
    return {};
}
// ProcessFloorType dispatch for the floors whose outcome depends on riding (pit, elevator, and the
// ladder, which reaches HandleFloorPit), floortypes.asm:4-28
inline FloorTransitionResult ProcessFloorTypeRiding(const Ram& r) {
    uint8_t t = r.b(kPlayer + off::GroundType) & 0x3F;
    if (t == FLOOR_PIT) return HandleFloorPit(r);
    if (t == FLOOR_ELEVATOR) return HandleFloorElevator(r);
    if (t == FLOOR_LADDER_NW || t == FLOOR_LADDER_NE) return HandleFloorLadder(r);
    return {};
}

// ---------------------------------------------------------------------------
// Stage B: interaction scans, gamelogic/playeractions.asm
// ---------------------------------------------------------------------------
struct ScanInit {
    uint16_t d0 = 0;   // lateral field offset ($18 X / $1C Y)
    uint16_t d1 = 0;   // target field offset
    uint16_t d2 = 0;   // front line
    uint16_t d3 = 0;   // step (+1/-1)
    uint32_t a2 = 0;   // lateral start + 3 (32-bit, sign-extended)
    uint32_t a3 = 0;   // lateral end - 3
    uint16_t d4 = 0;   // player Z
    uint16_t d5 = 0;   // player HitBoxZEnd
    uint16_t a6 = 0;   // player HeightmapOffset (low word)
    uint32_t d6 = 0xFFFFFFFF;
};
// _interactScanInit, playeractions.asm:468-491
inline ScanInit InteractScanInit(const Ram& r) {
    ScanInit s;
    unsigned row = (r.b(kPlayer + off::RotationAndSize) & DIR_MASK) >> 6;  // :470-472 (offset row*8)
    const uint16_t* t = kInteractOffsets[row];
    s.d2 = uint16_t(r.w(kPlayer + t[0]) + t[1]);                    // :473-475
    s.d3 = t[1];                                                    // :476
    s.d1 = t[2];                                                    // :477
    s.d0 = t[3];                                                    // :478
    s.a2 = sext16(r.w(kPlayer + s.d0)) + 3;                         // :479, :481
    s.a3 = sext16(r.w(kPlayer + s.d0 + 2)) - 3;                     // :480, :482
    s.d4 = r.w(kPlayer + off::Z);                                   // :483
    s.d5 = r.w(kPlayer + off::HitBoxZEnd);                          // :484
    s.a6 = r.w(kPlayer + off::HeightmapOffset);                     // :485-487
    s.d6 = 0xFFFFFFFF;                                              // :488
    return s;
}
namespace detail {
// Lateral bounds (cmpa.w: sign-extended, 32-bit unsigned compare) and strict Z overlap
inline bool LateralAndZ(const Ram& r, const ScanInit& s, uint32_t a0) {
    if (s.a2 > sext16(r.w(a0 + s.d0 + 2))) return false;    // cmpa.w SubX(a0,d0.w),a2; bhi
    if (s.a3 < sext16(r.w(a0 + s.d0))) return false;        // cmpa.w (a0,d0.w),a3; bcs
    if (s.d4 >= r.w(a0 + off::HitBoxZEnd)) return false;    // cmp.w ZEnd,d4; bcc
    if (s.d5 <= r.w(a0 + off::Z)) return false;             // cmp.w Z,d5; bls
    return true;
}
}  // namespace detail

enum class ActionEvent { None, PickUp, Chest, Talk, Sign, SwordSwing, CarryInProgress, SwingInProgress };
struct ActionResult {
    ActionEvent event = ActionEvent::None;
    uint32_t slot = 0;       // model address of the target (slot * $80), or kRomZero
    uint8_t value = 0;       // Sign: speaker script id; Chest: contents; Talk: speaker script id
    uint8_t savedRot = 0;    // Talk: the NPC's RotationAndSize before turning
    bool turned = false;     // Talk: NPC turned to face the player
};

// PickUp grab tail, playeractions.asm:605-626
inline ActionResult PickUpGrab(Ram& r, uint32_t a4) {
    r.carryPhase = 1;                                               // :613
    for (int i = 0; i < 4; ++i)                                     // :614
        r.sb(a4 + off::SavedBehaviourLUTPtr + i, r.b(a4 + off::BehaviourLUTPtr + i));
    r.sb(a4 + off::SavedBehavParam, r.b(a4 + off::BehavParam));     // :615
    r.sb(a4 + off::SavedBehavCmd, r.b(a4 + off::BehavCmd));         // :616
    r.sb(a4 + off::SavedSpeed, r.b(a4 + off::Speed));               // :617
    r.carriedEntity = uint16_t(a4);                                 // :618-619
    r.controller1 = 0;                                              // :620
    r.swordButtonMask = CTRLBF_AC;                                  // :621
    r.log.push_back("SND_JumpLand");                                // :622-623
    return {ActionEvent::PickUp, a4};
}
inline uint8_t InteractFlagsAt(const Ram& r, const Config& c, uint32_t a) {
    return a == kRomZero ? c.romByte0C : r.b(a + off::InteractFlags);
}
inline uint8_t HeightAt(const Ram& r, const Config& c, uint32_t a) {
    return a == kRomZero ? c.romByte05 : r.b(a + off::Height);
}
inline ActionResult PickUpFromValidate(Ram& r, const Config& c, uint32_t a1) {  // :605-610
    uint32_t a4 = a1;
    r.sw(kPlayer + off::HitBoxZEnd, uint16_t(r.w(kPlayer + off::HitBoxZEnd) + HeightAt(r, c, a4)));
    if (a4 == kRomZero) { r.anomaly = true; return {ActionEvent::PickUp, kRomZero}; }
    return PickUpGrab(r, a4);
}

// CheckPickUpEntity, playeractions.asm:503-626
inline ActionResult CheckPickUpEntity(Ram& r, const Config& c) {
    ValidateResult v = ValidateSpritePosition(r, c, kPlayer);       // :504-505
    if (v.carry && btstb(InteractFlagsAt(r, c, v.a1), IF_LIFTABLE)) // :506-508
        return PickUpFromValidate(r, c, v.a1);
    // _puChkUnder :510-535
    uint32_t a4 = kSprite1;
    for (int d7 = 0xE; d7 >= 0; --d7, a4 += SPRITE_SIZE) {
        if (r.w(a4) & 0x8000) break;                                // :515-516
        if (btstb(r.b(a4 + off::StateFlags), SF_HIDDEN)) continue;  // :517-518
        if (r.w(a4 + off::SpriteUnderneath) != 0) continue;         // :519-520
        if (!btstb(r.b(a4 + off::InteractFlags), IF_LIFTABLE)) continue;  // :521-522
        uint8_t cmd = r.b(a4 + off::BehavCmd);
        if (cmd == BHV_THROWN_OBJECT || cmd == BHV_PUT_DOWN_OBJECT) continue;  // :523-526
        r.sw(kPlayer + off::HitBoxZEnd, uint16_t(r.w(kPlayer + off::HitBoxZEnd) + r.b(a4 + off::Height)));  // :527-530
        return PickUpGrab(r, a4);                                   // :531
    }
    // _puScan :537-584
    ScanInit s = InteractScanInit(r);
    uint16_t d3 = uint16_t(s.d2 + s.d3);                            // :539
    uint32_t d6 = s.d6;
    a4 = 0;
    uint32_t a0 = kSprite1;
    for (int d7 = 0xE; d7 >= 0; --d7, a0 += SPRITE_SIZE) {
        if (r.w(a0) & 0x8000) break;                                // :542-543
        if (!btstb(r.b(a0 + off::InteractFlags), IF_LIFTABLE)) continue;  // :544-545
        uint8_t cmd = r.b(a0 + off::BehavCmd);
        if (cmd == BHV_THROWN_OBJECT || cmd == BHV_PUT_DOWN_OBJECT) continue;  // :546-549
        uint16_t tf = r.w(a0 + s.d1);
        if (tf != s.d2 && tf != d3) continue;                       // :550-553
        if (btstb(r.b(a0 + off::InteractFlags), IF_TALKABLE)) {     // :556-557
            uint8_t want = uint8_t((r.b(a0 + off::RotationAndSize) & DIR_MASK) ^ DIR_FLIP);  // :559-561
            if ((r.b(kPlayer + off::RotationAndSize) & 0xC0) != want) continue;  // :562-566
        }
        if (!detail::LateralAndZ(r, s, a0)) continue;               // :569-576
        if (uint16_t(d6) < r.w(a0 + off::Z)) continue;              // :577-578 cmp.w Z,d6; bcs
        d6 = (d6 & 0xFFFF0000u) | r.w(a0 + off::Z);                 // :579
        a4 = a0;                                                    // :580
    }
    // _puResolve :586-603
    if (uint8_t(d6) == 0xFF) return {};                             // :587-588
    r.sw(kPlayer + off::HitBoxZEnd, uint16_t(r.w(kPlayer + off::HitBoxZEnd) + r.b(a4 + off::Height)));  // :589-592
    v = ValidateSpritePosition(r, c, kPlayer);                      // :593
    if (!v.carry) return PickUpGrab(r, a4);                         // :594
    r.sw(kPlayer + off::HitBoxZEnd, uint16_t(r.w(kPlayer + off::HitBoxZEnd) - r.b(a4 + off::Height)));  // :595-597
    if (btstb(InteractFlagsAt(r, c, v.a1), IF_LIFTABLE)) return PickUpFromValidate(r, c, v.a1);  // :598-599
    return {};                                                      // :601-603
}

// _chestOpenAnim / _chestCloseAnim height effects, playeractions.asm:998-1015
inline void ChestOpenHeight(Ram& r, uint32_t a4) {
    r.sb(a4 + off::Height, 0x18);
    r.sw(a4 + off::HitBoxZEnd, uint16_t(r.w(a4 + off::HitBoxZEnd) + 8));
}
inline void ChestCloseHeight(Ram& r, uint32_t a4) {
    r.sb(a4 + off::Height, 0x10);
    r.sw(a4 + off::HitBoxZEnd, uint16_t(r.w(a4 + off::HitBoxZEnd) - 8));
}

// CheckOpenChest, playeractions.asm:838-978. itemQty(id) stands for
// j_GetItemQtyAndMaxQty's d1 (9 = full: the chest closes again).
inline ActionResult CheckOpenChest(Ram& r, const Config&, const std::function<uint8_t(uint8_t)>& itemQty = {}) {
    ScanInit s = InteractScanInit(r);                               // :839
    uint16_t d3 = uint16_t(s.d2 + s.d3);                            // :840
    uint32_t d6 = s.d6, a4 = 0, a0 = kSprite1;
    for (int d7 = 0xE; d7 >= 0; --d7, a0 += SPRITE_SIZE) {
        if (r.w(a0) & 0x8000) break;                                // :843-844
        if (r.b(a0 + off::SpriteGraphic) != SpriteB_Chest) continue;  // :845-846
        if (btstb(r.b(a0 + off::StateFlags), SF_HIDDEN)) continue;  // :847-848
        uint16_t tf = r.w(a0 + s.d1);
        if (tf != s.d2 && tf != d3) continue;                       // :849-852
        if (!detail::LateralAndZ(r, s, a0)) continue;               // :855-862
        if (uint16_t(d6) < r.w(a0 + off::Z)) continue;              // :863-864
        d6 = (d6 & 0xFFFF0000u) | r.w(a0 + off::Z);                 // :865
        a4 = a0;                                                    // :866
    }
    if (uint8_t(d6) == 0xFF) return {};                             // :873-874
    uint8_t d0 = r.b(a4 + off::GoldOrChestContents);                // :875
    if (d0 & 0x80) return {};                                       // :876
    ActionResult res{ActionEvent::Chest, a4, d0};
    ChestOpenHeight(r, a4);  // _chEmpty :985-990 and _chestOpenAnim :998-1005 (both paths)
    if (d0 != 0x3F && d0 != ITM_LIFESTOCK && d0 < ITM_BROADSWORD) { // :885-888 -> _chItem
        uint8_t qty = itemQty ? itemQty(d0) : 0;                    // :910
        if (qty == 9) ChestCloseHeight(r, a4);                      // :911-912, :963-972
    }
    r.controller1 = 0;                                              // :975
    r.swordButtonMask = CTRLBF_AC;                                  // :976
    return res;                                                     // :977-978
}

// LoadSprites' effect on AnimCtrl bit 7 (AC_FRAME_DIRTY), gamelogic/spriterender.asm:6-13:
// ProjectAllSprites (:96-118) visits the player and every slot up to the terminator; an off-screen
// or hidden one is cleared at _offScreen/_clrAnimBit (:177-186); an on-screen one is cleared by
// LoadSpriteFrames -> _frameLoadSprite (:338-344). RF_LAYOUT_DIRTY (the only exception) is never
// set in A/B. Only the dirty-bit effect is modelled.
inline void LoadSpritesClearDirty(Ram& r) {
    r.sb(kPlayer + off::AnimCtrl, uint8_t(r.b(kPlayer + off::AnimCtrl) & 0x7F));
    uint32_t a = kSprite1;
    for (int d7 = 0xE; d7 >= 0; --d7, a += SPRITE_SIZE) {               // :105-117 (tst.b (a6); bmi)
        if (r.b(a) & 0x80) return;
        r.sb(a + off::AnimCtrl, uint8_t(r.b(a + off::AnimCtrl) & 0x7F));
    }
}

// _setNpcTalkPose, playeractions.asm:813-830
inline void SetNpcTalkPose(Ram& r, uint32_t a0) {
    uint8_t d0 = uint8_t(r.b(a0 + off::RotationAndSize) + 0x40) & 0x80;  // :814-816
    if (d0) d0 = 0x04;                                              // :817-818
    r.sw(a0 + off::AnimationIndex, sext8(d0));                      // :821-822
    r.sw(a0 + off::AnimationFrame, 0);                              // :823
    uint8_t ts = uint8_t(r.b(a0 + off::TileSource) & ~(1 << 3));    // :824
    ts |= uint8_t((r.b(a0 + off::RotationAndSize) & 0x40) >> 3);    // :825-828
    r.sb(a0 + off::TileSource, ts);
    r.sb(a0 + off::AnimCtrl, uint8_t(r.b(a0 + off::AnimCtrl) | 0x80));  // :829
}

// CheckTalk, playeractions.asm:633-801. `dialogue` runs where j_PlayerTalk and
// _processPendingDialogue run (between the turn and the restore).
inline ActionResult CheckTalk(Ram& r, const Config&, const std::function<void(const ActionResult&)>& dialogue = {}) {
    auto finish = [&](ActionResult res) {                           // _talkFinish :742-746
        r.controller1 &= CTRLBF_AC;
        r.swordButtonMask = CTRLBF_AC;
        return res;
    };
    if (r.playerAction() & 0x30) return {};                         // :634-636 (low byte)
    uint8_t d0 = r.b(kPlayer + off::GroundType) & 0x3F;             // :637-638
    uint8_t pdir = r.b(kPlayer + off::RotationAndSize) & 0xC0;
    auto signTalk = [&](uint8_t id) {                               // _signTalk :791-795
        r.currentSpeakerScriptID = id;
        ActionResult res{ActionEvent::Sign, 0, id};
        if (dialogue) dialogue(res);
        return finish(res);
    };
    if (d0 >= FLOOR_SIGN_NW1 && d0 <= FLOOR_SIGN_NE4) {             // :639-642 -> _signBankA
        bool ok = (d0 < FLOOR_SIGN_NE1) ? (pdir == 0x00) : (pdir == 0xC0);  // :773-785
        if (ok) return signTalk(uint8_t((d0 - 1) & 0x03));          // :787-789
    }
    // _talkChkSigns2 :644-648
    if (d0 >= FLOOR_SIGN_NW5 && d0 <= FLOOR_SIGN_NE8) {             // -> _signBankB :748-771
        bool ok = (d0 < FLOOR_SIGN_NE5) ? (pdir == 0x00) : (pdir == 0xC0);
        if (ok) return signTalk(uint8_t(((d0 - FLOOR_SIGN_NE5) & 0x03) + 4));
    }
    // _talkScan :650-704
    ScanInit s = InteractScanInit(r);
    uint16_t d2 = s.d2;
    uint32_t a4 = 0;
    uint16_t d6 = 0xFFFF;
    uint16_t a6 = s.a6;
    for (int guard = 0;; ++guard) {
        uint32_t a0 = kSprite1;
        for (int d7 = 0xE; d7 >= 0; --d7, a0 += SPRITE_SIZE) {
            if (r.w(a0) & 0x8000) break;                            // :654-655
            if (!btstb(r.b(a0 + off::InteractFlags), IF_TALKABLE)) continue;  // :656-657
            if (btstb(r.b(a0 + off::StateFlags), SF_HIDDEN)) continue;        // :658-659
            uint32_t a5 = sext16(d2);                               // :660
            uint32_t tf = sext16(r.w(a0 + s.d1));
            bool hit = false;
            for (int k = 0; k < 4; ++k) {                           // :661-671
                if (tf == a5) { hit = true; break; }
                a5 += sext16(s.d3);
            }
            if (!hit) continue;
            if (!detail::LateralAndZ(r, s, a0)) continue;           // :674-681
            a4 = a0;                                                // :682
            d6 = 0;                                                 // :683
        }
        // _talkResolve :689-704
        if (!(d6 & 0x8000)) break;                                  // :690-691
        a6 = uint16_t(a6 + kCounterOffsets[(s.d1 - 0x18) / 2]);     // :693-694
        uint8_t t = r.hm(uint16_t(a6 + 1)) & 0x3F;                  // :695-696
        if (t != FLOOR_COUNTER || guard > 64) return {};            // :697-698, :706-711
        d2 = uint16_t(d2 + uint16_t(s.d3 << 4));                    // :699-700
    }
    // _talkStart :717-740
    uint32_t a0 = a4;
    r.talkingSprite = a0;                                           // :719
    ActionResult res{ActionEvent::Talk, a0, 0, r.b(a0 + off::RotationAndSize), false};  // :720-721
    res.value = uint8_t(r.b(a0 + off::Dialogue) >> 2);              // :722-723
    r.currentSpeakerScriptID = res.value;                           // :724
    if (btstb(r.b(a0 + off::InteractFlags), IF_NO_ROTATE)) {        // :725-726 -> _talkNoFace :797-801
        if (dialogue) dialogue(res);
        return finish(res);
    }
    uint8_t rot = uint8_t(r.b(a0 + off::RotationAndSize) & ~DIR_MASK);  // :727
    rot |= uint8_t((r.b(kPlayer + off::RotationAndSize) & 0xC0) ^ DIR_FLIP);  // :728-731
    r.sb(a0 + off::RotationAndSize, rot);
    SetNpcTalkPose(r, a0);                                          // :732
    LoadSpritesClearDirty(r);                                       // :733 bsr LoadSprites
    res.turned = true;
    if (dialogue) dialogue(res);                                    // :735-736
    r.sb(a0 + off::RotationAndSize, res.savedRot);                  // :737-738
    SetNpcTalkPose(r, a0);                                          // :739
    LoadSpritesClearDirty(r);                                       // :740 bsr LoadSprites: the dirty bit
                                                                    // :739 set is gone before UpdateFrames
    return finish(res);
}

// SwordSwing RAM effects, playeractions.asm:335-344 (charge priming omitted)
inline ActionResult SwordSwing(Ram& r) {
    r.swordSwingFrame = 1;
    r.sw(off::QueuedAction, uint16_t((r.playerAction() & 0xF8FF) | 0x0100));
    if (r.controllerPlayback == 0) r.controller1 &= CTRLBF_AC;
    r.swordButtonMask = CTRLBF_AC;
    r.log.push_back("SND_SwordSwing");
    return {ActionEvent::SwordSwing};
}

// ProcessActionButton, playeractions.asm:7-46 (the carry state machine and
// the swing advance are reported, not run)
inline ActionResult ProcessActionButton(Ram& r, const Config& c,
                                        const std::function<void(const ActionResult&)>& dialogue = {},
                                        const std::function<uint8_t(uint8_t)>& itemQty = {}) {
    if (btstb(r.b(off::QueuedAction), ACTBH_CLIMB)) return {};      // :10-11 (btst #4 on the high byte)
    r.swordButtonMask &= r.controller1;                             // :12-13
    if (r.carryPhase) return {ActionEvent::CarryInProgress};        // :14-15
    if (r.swordSwingFrame) return {ActionEvent::SwingInProgress};   // :16-17
    if (r.swordButtonMask) return {};                               // :18-19
    if (!(r.controller1 & CTRLBF_AC)) return {};                    // :20-22
    if (!btstb(r.lockPlayerActions, LPA_NO_PICKUP)) {               // :23-24
        ActionResult p = CheckPickUpEntity(r, c);                   // :25-26
        if (p.event != ActionEvent::None) return p;
    }
    ActionResult ch = CheckOpenChest(r, c, itemQty);                // :29-30
    if (ch.event != ActionEvent::None) return ch;
    ActionResult t = CheckTalk(r, c, dialogue);                     // :31-32
    if (t.event != ActionEvent::None) return t;
    if (btstb(r.playerStatus, STATUS_CURSE)) return {};             // :33-34
    if (btstb(r.lockPlayerActions, LPA_NO_ATTACK)) return {};       // :35-36
    return SwordSwing(r);                                           // :37
}

// ---------------------------------------------------------------------------
// Convenience: place a sprite in a slot the way InitialiseSprites leaves the
// fields these routines read (not a transliteration; test scaffolding).
// ---------------------------------------------------------------------------
struct SpawnSpec {
    uint8_t x = 0, y = 0, subX = 8, subY = 8, rot = 0, size = 8, height = 0x10;
    uint16_t z = 0;
    uint8_t stateFlags = 0, speed = 0, graphic = 0, interact = 0, fallRate = 0;
    uint16_t behavParam = 0;
    uint16_t attack = 0;
    uint8_t type = 0;
};
inline void Spawn(Ram& r, int slot, const SpawnSpec& s) {
    uint32_t a = uint32_t(slot) * SPRITE_SIZE;
    r.sb(a + off::X, s.x); r.sb(a + off::Y, s.y);
    r.sb(a + off::SubX, s.subX); r.sb(a + off::SubY, s.subY);
    r.sb(a + off::RotationAndSize, uint8_t((s.rot & DIR_MASK) | (s.size & 0x3E)));
    r.sb(a + off::Height, s.height);
    r.sw(a + off::Z, s.z);
    r.sb(a + off::StateFlags, s.stateFlags);
    r.sb(a + off::Speed, s.speed);
    r.sb(a + off::SpriteGraphic, s.graphic);
    r.sb(a + off::InteractFlags, s.interact);
    r.sb(a + off::FallRate, s.fallRate);
    r.sw(a + off::BehavParam, s.behavParam);
    r.sw(a + off::AttackStrength, s.attack);
    r.sb(a + off::SpriteType, s.type);
    r.sb(a + off::MovedDirFlags, 0xFF);           // loadroomsprites.asm:414
    r.sw(a + off::SpriteUnderneath, 0xFFFF);      // loadroomsprites.asm:430
}

}  // namespace lsgm
