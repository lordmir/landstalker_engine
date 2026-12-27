#ifndef _COMBAT_ENEMY_AI_KIT_H_
#define _COMBAT_ENEMY_AI_KIT_H_

#include <cstdint>
#include <optional>

// The enemy AI bank's box tests (enemyaicommon.asm), which the AI's kit runs for its routines (the
// engine's EngineWorld, the tests' worlds over the game's RAM): pure, on the words the game's code
// reads, its word arithmetic wrapping and its compares unsigned. A facing is RotationAndSize's top
// two bits ($00 NE, $40 SE, $80 SW, $C0 NW).
namespace enemy_ai
{
    constexpr uint8_t FACING_MASK = 0xC0;
    constexpr uint8_t FACING_NE = 0x00;
    constexpr uint8_t FACING_SE = 0x40;
    constexpr uint8_t FACING_SW = 0x80;
    // g_PlayerPendingHit's code for a hit from an enemy's attack box: $40 | its facing (0-3)
    constexpr uint8_t HIT_DIRECTED = 0x40;

    inline uint16_t W(int value)
    {
        return static_cast<uint16_t>(value);
    }

    // CheckPlayerInRange (:183-271): whether the player's centre (px, py) is in the box around (x, y)
    // (g_Scratch1800/1804) that reaches ahead along facing, behind and to either side: edges included
    inline bool PlayerInRange(uint8_t facing, uint16_t x, uint16_t y, uint16_t ahead, uint16_t behind, uint16_t side, uint16_t px,
                              uint16_t py)
    {
        switch (facing & FACING_MASK)
        {
        case FACING_NE: // ahead is -Y (_rangeNE)
            return !(W(x - side) > px || W(x + side) < px || W(y - ahead) > py || W(y + behind) < py);
        case FACING_SE: // ahead is +X (_rangeSE)
            return !(W(x + ahead) < px || W(x - behind) > px || W(y - side) > py || W(y + side) < py);
        case FACING_SW: // ahead is +Y (_rangeSW)
            return !(W(x - side) > px || W(x + side) < px || W(y + ahead) < py || W(y - behind) > py);
        default: // NW: ahead is -X
            return !(W(x - ahead) > px || W(x + behind) < px || W(y - side) > py || W(y + side) < py);
        }
    }

    // What CheckAttackBoxVsPlayer (:59-180) reads: the attacker's centre, facing and Z span (Z,
    // HitBoxZEnd), and the player's hitbox
    struct AttackBox
    {
        uint8_t facing = 0;
        uint16_t centre_x = 0, centre_y = 0, z = 0, z_end = 0;
    };
    struct PlayerBox
    {
        uint16_t x_start = 0, x_end = 0, y_start = 0, y_end = 0, z = 0, z_end = 0;
    };
    // CheckAttackBoxVsPlayer: the box (reach ahead of the centre, behind it, side either way) and the
    // attacker's Z span against the player's hitbox, edges included. The pending hit's code ($40 |
    // facing) on a hit, else nullopt. TryHitPlayer (:48-56) then writes it to g_PlayerPendingHit and
    // the attacker's AttackStrength to Player_AttackStrength; it doesn't look at the hurt timer.
    inline std::optional<uint8_t> AttackHits(const AttackBox& a, const PlayerBox& p, uint16_t reach, uint16_t behind, uint16_t side)
    {
        bool miss = false;
        switch (a.facing & FACING_MASK)
        {
        case FACING_NE:
            miss = W(a.centre_y - reach) > p.y_end || W(a.centre_y + behind) < p.y_start || W(a.centre_x + side) < p.x_start ||
                   W(a.centre_x - side) > p.x_end;
            break;
        case FACING_SE:
            miss = W(a.centre_x + reach) < p.x_start || W(a.centre_x - behind) > p.x_end || W(a.centre_y + side) < p.y_start ||
                   W(a.centre_y - side) > p.y_end;
            break;
        case FACING_SW:
            miss = W(a.centre_y + reach) < p.y_start || W(a.centre_y - behind) > p.y_end || W(a.centre_x - side) > p.x_end ||
                   W(a.centre_x + side) < p.x_start;
            break;
        default:
            miss = W(a.centre_x - reach) > p.x_end || W(a.centre_x + behind) < p.x_start || W(a.centre_y - side) > p.y_end ||
                   W(a.centre_y + side) < p.y_start;
            break;
        }
        if (miss || a.z > p.z_end || a.z_end < p.z)
        {
            return std::nullopt;
        }
        return static_cast<uint8_t>(HIT_DIRECTED | ((a.facing & FACING_MASK) >> 6));
    }
}

#endif // _COMBAT_ENEMY_AI_KIT_H_
