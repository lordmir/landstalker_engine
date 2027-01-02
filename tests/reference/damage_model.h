#pragma once
// The player's side of combat, ported by hand from the disassembly onto the reference model's RAM
// (lsbm::BRam), for the scenarios' second side (tests/scenario/ModelDriver.h): the damage floors
// (HandleLava, HandleFloorSpikes, HandleFloorSwamp and _floorDamage, floortypes.asm:372-392), the ice
// floors, which test the boots too (HandleIceNE..NW, :458-500), and
// :42's ProcessPlayerDamage with CalculateEnemyDamageOutput, _UpdateHurtTimer and PlayerDeath
// (combat.asm:785-938). Written from the code alone, not from the engine (src/combat/PlayerDamage),
// its immediates the code's (the same in the six releases: combat_read_test).
//
// Player_Defence, g_EquippedBoots and g_ParalysisCheckCount are the Ram's own (DamageRam below:
// the model keeps no armour table, so its caller gives the defence).

#include "behav_model.h"
#include "game_model.h"

#include <cstdint>

namespace lsdm {

using lsgm::Ram;
using lsbm::BRam;
namespace off = lsgm::off;
constexpr uint32_t kPlayer = lsgm::kPlayer;

// What the player's damage reads besides the sprite table and the RAM the movement model has
struct DamageRam {
    uint16_t defence = 0x100;           // Player_Defence
    uint8_t equippedBoots = 0;          // g_EquippedBoots (an item id, 0 none)
    uint8_t paralysisCheckCount = 0;    // g_ParalysisCheckCount
    // The status effects' (UpdatePlayerStatusEffects, AddStatusEffect, LoadStatusGfx, RestorePalette0)
    uint8_t equippedRing = 0;           // g_EquippedRing
    uint8_t poisonStepCounter = 0;      // g_PoisonStepCounter
    uint8_t poisonHitsLeft = 0;         // g_PoisonHitsLeft
    uint16_t paralysisTimer = 0;        // g_ParalysisTimer
    uint8_t stepCounter = 0;            // g_StepCounter (the Healing Boots')
    uint8_t statusAnimCounter = 0;      // g_StatusAnimCounter
    // VRAM $A280's frame (0 none, else 1 + its index among the lists' frames: Poison 0-3,
    // Confusion 4-7, Paralysis 8-11, Curse 12-13), and g_Pal0Active's colour 0 (the room's: 0)
    uint8_t a280 = 0;
    uint16_t pal0Active0 = 0;
    // The icon's piece built at :46 (the player drawn: not IF_NO_DRAW): $A280's index, -1 none
    int iconShown = -1;
};

// combat.asm's and floortypes.asm's immediates
constexpr uint16_t SPREAD = 0x60;                         // CalculateEnemyDamageOutput's move.w #$60,d6
constexpr uint8_t SND_NIGEL_HIT = 0x61, SND_NIGEL_DIE = 0x65;
constexpr uint8_t ITM_FIREPROOF = 5, ITM_IRONBOOTS = 6, ITM_SNOWSPIKES = 8;
constexpr uint8_t FLOOR_SPIKES = 0x10, FLOOR_SWAMP = 0x19, FLOOR_LAVA = 0x29;
constexpr uint8_t FLOOR_ICE_NE = 0x2A, FLOOR_ICE_SE = 0x2B, FLOOR_ICE_SW = 0x2C, FLOOR_ICE_NW = 0x2D;
constexpr uint8_t STATUS_PARALYSIS = 2;
constexpr uint8_t IF_HURT = 1, IF_NO_DRAW = 6;            // InteractFlags bits (entity.inc)
constexpr uint8_t ACTBH_DAMAGE = 5;                       // Player_Action's high byte
// ParalysisClearChance, and the words of code after it a count past 4 reads (US, combat.asm:
// _dmgFromFacing's move.b (Player_RotationAndSize).l,d1 ...): only the table's three are modelled
constexpr uint16_t PARALYSIS_CLEAR_CHANCE[3] = {3, 2, 1};
constexpr uint8_t DAMAGE_RECOIL_CMD[4] = {0x07, 0x05, 0x06, 0x04};

// _chkStandingOnFloor's caller for the damage floors: _floorDamage (floortypes.asm:384-390)
inline void FloorDamage(Ram& r, uint16_t d1) {
    if (!lsgm::ChkStandingOnFloor(r)) return;                       // :385-386 bcc _floorDmgDone
    if (r.playerHurtTimer != 0) return;                             // :387-388
    r.playerPendingHit = 0x80;                                      // :389
    r.sw(kPlayer + off::AttackStrength, d1);                        // :390
    r.log.push_back("FloorDamage");                                 // (the hit's from no sprite)
}

// PlayerDeath (combat.asm:846-855): the hurt timer and the pending hit cleared, g_PlayerAnimation 1,
// PlaybackInput(8), SND_NigelDie, g_PlayerStatus cleared
inline void PlayerDeath(BRam& m) {
    m.playerHurtTimer = 0;
    m.playerPendingHit = 0;
    m.playerAnimation = 1;
    lsgm::PlaybackInput(m, 0x08);
    lsgm::detail::LogSound(m, SND_NIGEL_DIE);
    m.playerStatus = 0;
}

// The damage floors' handlers, from FloorTypeDispatch's entries (floortypes.asm:372-383): true if
// the player's floor is one of them (handled)
inline bool HandleDamageFloor(Ram& r, const DamageRam& d) {
    const uint8_t t = r.b(kPlayer + off::GroundType) & 0x3F;
    switch (t) {
    case FLOOR_LAVA:                                                // HandleLava :372-376
        if (d.equippedBoots == ITM_FIREPROOF) return true;
        FloorDamage(r, 0x500);
        return true;
    case FLOOR_SPIKES:                                              // HandleFloorSpikes :378-380
        if (d.equippedBoots == ITM_IRONBOOTS) return true;
        [[fallthrough]];
    case FLOOR_SWAMP:                                               // HandleFloorSwamp :382-383
        FloorDamage(r, 0x100);
        return true;
    default:
        return false;
    }
}

// The ice floors' handlers, from FloorTypeDispatch's entries (floortypes.asm:458-500): true if the
// player's floor is one of them (handled)
inline bool HandleIce(Ram& r, const DamageRam& d) {
    uint8_t d0;
    switch (r.b(kPlayer + off::GroundType) & 0x3F) {
    case FLOOR_ICE_NE: d0 = 0x36; break;                            // HandleIceNE :463
    case FLOOR_ICE_SE: d0 = 0x37; break;                            // HandleIceSE :474
    case FLOOR_ICE_SW: d0 = 0x38; break;                            // HandleIceSW :485
    case FLOOR_ICE_NW: d0 = 0x39; break;                            // HandleIceNW :496
    default: return false;
    }
    if (d.equippedBoots == ITM_SNOWSPIKES) return true;             // cmpi.b; beq _ice..Done
    if (r.controllerPlayback != 0) return true;                     // tst.w; bne _ice..Done
    lsgm::PlaybackInput(r, d0);
    return true;
}

// CalculateEnemyDamageOutput (combat.asm:921-938)
inline uint16_t CalculateEnemyDamageOutput(BRam& m, const DamageRam& d) {
    uint32_t d0 = m.w(kPlayer + off::AttackStrength);              // moveq #0; move.w
    if (d0 == 0) return 0;                                          // beq _edmgDone
    d0 = d0 * d.defence;                                            // mulu.w d1,d0
    d0 >>= 8;                                                       // lsr.l #8,d0
    const uint16_t d1 = uint16_t(d0);                               // move.w d0,d1
    d0 = (d0 & 0xFFFF0000u) | uint16_t(uint16_t(d0) >> 8);         // lsr.w #8,d0
    const uint16_t d7 = uint16_t(lsbm::GenerateRandomNumber(m, SPREAD));
    d0 = uint32_t(uint16_t(d0)) * d7;                              // mulu.w d7,d0
    return uint16_t(uint16_t(d0) + d1);                            // add.w d1,d0
}

// What ProcessPlayerDamage did, for the trace's log
struct DamageOut {
    bool hit = false;
    bool died = false;
    uint16_t damage = 0;
};

// _UpdateHurtTimer (combat.asm:857-886)
inline void UpdateHurtTimer(Ram& r) {
    r.playerPendingHit = 0;
    ++r.playerHurtTimer;
    uint8_t& flags = r.spr[kPlayer + off::InteractFlags];
    if (r.playerHurtTimer == 0x02) {
        flags |= uint8_t(1 << lsgm::IF_NO_ROTATE);
        return;
    }
    if (r.playerHurtTimer < 0x10) return;                           // bcs _hurtDone
    if (r.playerHurtTimer == 0x10) {
        r.spr[kPlayer + off::RenderFlags] &= uint8_t(~0x07);
        flags &= uint8_t(~(1 << lsgm::IF_NO_ROTATE));
        return;
    }
    if (r.playerHurtTimer == 0x40) {
        r.playerHurtTimer = 0;
        flags &= uint8_t(~(1 << IF_HURT));
    }
    if ((r.spr[kPlayer + off::RenderFlags] & 0x07) == 0) {          // _hurtFlicker
        flags ^= uint8_t(1 << IF_NO_DRAW);
    }
}

// ProcessPlayerDamage (combat.asm:785-842) and PlayerDeath (:846-855)
inline DamageOut ProcessPlayerDamage(BRam& m, DamageRam& d) {
    DamageOut out;
    if (m.playerAnimation != 0) return out;                         // :786-787
    if (m.playerHurtTimer != 0) {                                   // :788-789
        UpdateHurtTimer(m);
        return out;
    }
    uint8_t d1 = m.playerPendingHit;                                // :790-791
    if (d1 == 0) return out;
    const uint16_t damage = CalculateEnemyDamageOutput(m, d);       // :794
    out.damage = damage;
    const uint16_t health = m.w(kPlayer + off::CurrentHealth);      // RemoveHealth
    m.sw(kPlayer + off::CurrentHealth, damage > health ? uint16_t(0) : uint16_t(health - damage));
    if (m.w(kPlayer + off::CurrentHealth) == 0) {                   // :797-798 PlayerDeath
        out.died = true;
        m.playerHurtTimer = 0;
        m.playerPendingHit = 0;
        m.playerAnimation = 1;
        lsgm::PlaybackInput(m, 0x08);
        lsgm::detail::LogSound(m, SND_NIGEL_DIE);
        m.playerStatus = 0;
        return out;
    }
    if (m.playerStatus & (1 << STATUS_PARALYSIS)) {                 // :799-808
        const int8_t d0 = int8_t(d.paralysisCheckCount);
        d.paralysisCheckCount = uint8_t(d.paralysisCheckCount + 2);
        // (Past the table the game reads its code: the model draws the number, clearing nothing,
        // as the engine does: a deviation of both, see docs/assets_format.md's combat.yaml)
        const bool inTable = d0 >= 0 && d0 <= 4 && (d0 & 1) == 0;
        const uint16_t d6 = inTable ? PARALYSIS_CLEAR_CHANCE[d0 / 2] : uint16_t(1);
        const uint16_t d7 = uint16_t(lsbm::GenerateRandomNumber(m, d6));
        if (inTable && d7 == 0) m.playerStatus &= uint8_t(~(1 << STATUS_PARALYSIS));
    }
    uint8_t& rot = m.spr[kPlayer + off::RotationAndSize];
    if (!(d1 & 0x80)) {                                             // _dmgKnockback: tst.b; bmi
        d1 = uint8_t((d1 & 0x03) ^ 0x02);
        rot = uint8_t((rot & ~lsgm::DIR_MASK) | (d1 << 6));
    } else {
        d1 = uint8_t(rot >> 6);                                     // _dmgFromFacing
    }
    lsgm::PlaybackInput(m, DAMAGE_RECOIL_CMD[d1 & 3]);              // _dmgRecoil
    m.playerHurtTimer = 1;
    m.spr[kPlayer + off::QueuedAction] |= uint8_t(1 << ACTBH_DAMAGE);
    lsgm::detail::LogSound(m, SND_NIGEL_HIT);
    m.spr[kPlayer + off::InteractFlags] |= uint8_t(1 << IF_HURT);
    m.playerPendingHit = 0;
    out.hit = true;
    return out;
}

// LoadPlayerSpecialAnimation (playerspecialanim.asm:14-124, GameLoop's :45) up to its end's
// branch: what the model runs (the count, the poses, the stall) and where it stops (the duel's
// actions, the rescue, the revive and game over are the engine's alone: Faint::anomaly)
enum class Faint { NONE, COUNT, POSE, STALL, END };
constexpr uint8_t FAINT_STAGES[4] = {0x02, 0x0F, 0x14, 0x19};      // :26, :34, :42, :50
constexpr uint16_t FAINT_FRAMES[4] = {0x4, 0x8, 0xC, 0x10};
constexpr uint8_t FAINT_END = 0x96;                                 // :64
constexpr uint16_t FLAG_FAHL_DUEL_ACTIVE = 0x02F, FLAG_MASSAN_RESCUE_DONE = 0x004, FLAG_EKEEKE_REVIVE_BLOCKED = 0x1C8;
constexpr uint16_t ROOM_MASSAN_WATERFALL = 0x1AA;
template <class FlagTest>
inline Faint LoadPlayerSpecialAnimation(BRam& m, FlagTest flag) {
    if (m.playerAnimation == 0) return Faint::NONE;                 // :15-16
    m.spr[kPlayer + off::InteractFlags] |= uint8_t(1 << lsgm::IF_NO_ROTATE);  // :17
    m.spr[kPlayer + off::AnimCtrl] &= 0x7F;                         // :18 AC_FRAME_DIRTY
    uint8_t d0 = uint8_t(m.b(kPlayer + off::RotationAndSize) + 0x40);  // :19-20
    d0 = uint8_t((d0 & 0x80) >> 5);                                 // :21-22
    const uint16_t index = uint16_t(d0 + 0x44);                     // :23-24
    ++m.playerAnimation;                                            // :25
    for (int i = 0; i < 4; ++i) {
        if (m.playerAnimation != FAINT_STAGES[i]) continue;
        m.sw(kPlayer + off::AnimationIndex, index);
        m.sw(kPlayer + off::AnimationFrame, FAINT_FRAMES[i]);
        m.spr[kPlayer + off::AnimCtrl] |= 0x80;
        if (i == 3 && flag(FLAG_FAHL_DUEL_ACTIVE)) return Faint::END; // :55-58 CSA_0032
        return Faint::POSE;
    }
    if (m.playerAnimation != FAINT_END) return Faint::COUNT;        // :65-66
    if (flag(FLAG_FAHL_DUEL_ACTIVE)) return Faint::END;             // :67-70 CSA_0033
    m.spr[kPlayer + off::InteractFlags] &= uint8_t(~(1 << lsgm::IF_NO_ROTATE));  // :73 OnFaint
    if (m.currentRoom == ROOM_MASSAN_WATERFALL && !flag(FLAG_MASSAN_RESCUE_DONE)) return Faint::END;  // :74-77
    if (flag(FLAG_EKEEKE_REVIVE_BLOCKED)) {                             // :80-81 _stall
        --m.playerAnimation;                                        // :123
        return Faint::STALL;
    }
    return Faint::END;                                              // :82-: the revive, or _death
}

// The status effects (playerstats.asm, combat.asm:953-1030, statusanim.asm), by the code's
// immediates (the same in the six releases: combat_read_test)
constexpr uint8_t STATUS_POISON = 0, STATUS_CONFUSION = 1, STATUS_CURSE = 3, STATUS_NOHEAL = 4;
constexpr uint8_t ITM_HEALINGBOOTS = 7, ITM_MARSSTONE = 0x0D, ITM_MOONSTONE = 0x0E, SND_POISON = 0x7A;

// AddStatusEffect (playerstats.asm:9-44): whether it was applied
inline bool AddStatusEffect(BRam& m, DamageRam& d, uint8_t d0) {
    if (d0 == 0 || d0 == STATUS_PARALYSIS) {                        // :10-13
        if (d.equippedRing == ITM_MARSSTONE) return false;          // :15-17 _blocked
    } else if (d.equippedRing == ITM_MOONSTONE) {                   // :20-22
        return false;
    }
    lsgm::detail::LogSound(m, SND_POISON);                          // :25-26
    m.playerStatus |= uint8_t(1 << (d0 & 7));                       // :27
    if (d0 < 1) {                                                   // :28-29, :36-38 _initPoison
        d.poisonStepCounter = 0;
        d.poisonHitsLeft = 8;
    } else if (d0 == STATUS_PARALYSIS) {                            // :30-31, :41-43 _initParalysis
        d.paralysisTimer = 1200;
        d.paralysisCheckCount = 0;
    }
    return true;
}

// UpdatePlayerStatusEffects (combat.asm:953-1016), GameLoop's :48: whether the player died
inline bool UpdatePlayerStatusEffects(BRam& m, DamageRam& d) {
    if (m.b(kPlayer + off::AnimCtrl) == 0x01) return false;         // :954-955
    const auto walking = [&m] {
        return (m.b(kPlayer + off::Action1) & 0x0F) != 0 && uint8_t(m.playerSpeed) != 1;
    };
    if ((m.playerStatus & 0x11) == 0x01 && walking()) {             // :956-964
        const uint8_t d0 = d.poisonStepCounter++;                   // :965-966
        if ((d0 & 0x7F) == 0) {                                     // :967-968
            const uint16_t health = m.w(kPlayer + off::CurrentHealth);  // :969-971 RemoveHealth
            m.sw(kPlayer + off::CurrentHealth, health < 0x100 ? uint16_t(0) : uint16_t(health - 0x100));
            if (m.w(kPlayer + off::CurrentHealth) == 0) {           // :972-973 beq.w PlayerDeath
                PlayerDeath(m);
                return true;
            }
            d.pal0Active0 = 0x0EEE;                                 // :974-980 the flash
            if (--d.poisonHitsLeft == 0) {                          // :981-982, :1013-1016 _poisonWornOff
                m.playerStatus &= uint8_t(~(1 << STATUS_POISON));
            }
        }
    }
    if (m.playerStatus & (1 << STATUS_PARALYSIS)) {                 // _chkParalysis :984-990
        if (--d.paralysisTimer == 0) m.playerStatus &= uint8_t(~(1 << STATUS_PARALYSIS));
    }
    if (d.equippedBoots == ITM_HEALINGBOOTS && !(m.playerStatus & 0x10) && walking()) {  // _chkHealBoots :992-1002
        if (++d.stepCounter == 0) {                                 // :1003-1008
            const uint32_t sum = uint32_t(m.w(kPlayer + off::CurrentHealth)) + 0x100;  // AddHealth
            const uint16_t max = m.w(kPlayer + off::MaxHealth);
            m.sw(kPlayer + off::CurrentHealth, sum > 0xFFFF || sum > max ? max : uint16_t(sum));
        }
    }
    return false;
}

// BuildVdpSpriteEntry's _chkStatusIcon for the player (spriterender.asm:409-415) and LoadStatusGfx
// (statusanim.asm:11-47), the frame loaded into $A280 kept as its index
inline void LoadStatusGfx(BRam& m, DamageRam& d) {
    const uint8_t d1 = m.playerStatus & 0x0F;                       // :412-414
    if (d1 == 0) return;
    const uint8_t d0 = d.statusAnimCounter++;                       // :12-13
    if (d0 & 0x07) return;                                          // :14-15
    uint8_t mask = 0x08, first = 12;                                // :16-19 CurseAnim
    if (!(d1 & (1 << STATUS_CURSE))) {
        mask = 0x18;                                                // :20-27
        first = (d1 & (1 << STATUS_PARALYSIS)) ? 8 : (d1 & (1 << STATUS_CONFUSION)) ? 4 : 0;
    }
    d.a280 = uint8_t(1 + first + ((d.statusAnimCounter & mask) >> 3));  // :32-38
}

// RestorePalette0 (combat.asm:1019-1030), GameLoop's :58: g_Pal0Active's colour 0 not 0, the room's
// base back (its colour 0 is 0: SetRoomPal), then FlushDMACopyQueue's WaitUntilVBlank. The VBlanks
// it waited for.
inline int RestorePalette0(DamageRam& d) {
    if (d.pal0Active0 == 0) return 0;
    d.pal0Active0 = 0;
    return 1;
}

}  // namespace lsdm
