#ifndef _COMBAT_SPAWN_H_
#define _COMBAT_SPAWN_H_

#include "ScreenShake.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

struct CombatRules;

// (CB10) What enemy AI's spawns and teleports run by (design §7 CB10): combat.yaml's spawn,
// teleport and contact sections, and the projectiles' glows (graphics/palettes'
// ProjectilePalette1_<n>). The routines are the game's: FindFreeSpriteSlot, SpawnSmallProjectile
// and InitSpawnedSprite (spritebehaviours.asm, projectilespawn.asm), TeleportBesidePlayer
// (enemyteleport.asm), LoadProjectilePalette (projectilepal1.asm) and ApplyContactDamage's burn
// and pass (spritebehaviours.asm:197-238).
namespace combat
{
    struct SpawnRules
    {
        // FindFreeSpriteSlot's search: the slots after the player's it looks at (spawn.slots)
        std::size_t slots = 15;
        // SpawnSmallProjectile: the sprite types by d0 - 1 (_projectileGraphics), Z above the
        // caster's, TileSource (its palette line: bits 13-14), the behaviour script, Speed
        std::vector<uint8_t> projectile_types;
        uint16_t projectile_z = 0;
        uint16_t projectile_tiles = 0;
        uint16_t projectile_behaviour = 0;
        uint8_t projectile_speed = 0;
        // TeleportBesidePlayer: random(spread) + near cells away, random(side_odds) non-zero the
        // other side, random(axis_odds) non-zero along X; refused, Z and HitBoxZEnd these
        uint16_t teleport_spread = 0;
        uint8_t teleport_near = 0;
        uint16_t teleport_side_odds = 0;
        uint16_t teleport_axis_odds = 0;
        uint16_t teleport_fail_z = 0;
        uint16_t teleport_fail_z_end = 0;
        // ApplyContactDamage: the types whose step into the player sets Player_RenderFlags' bit
        // burn_bit (the burn overlay); the type that passes another of its type
        std::vector<uint8_t> burn_types;
        uint8_t burn_bit = 0;
        uint8_t pass_type = 0;
        // (CB12B) CheckZMoveCollision's: the type that passes another of it moving up or down
        uint8_t z_pass_type = 0;
        // LoadMagicSwordEffect: the items whose tiles are MagicSwordGfx's and ThunderSwordGfx's
        // (any other item's IceSwordGfx's)
        uint8_t magic_item = 0;
        uint8_t thunder_item = 0;
        // (CB11) LoadMagicSwordGfx's items (sword_effect.gfx_items: Magic, Thunder, Gaia, Ice; any
        // other but 0 CoinFallGfx, 0 nothing) for VRAM $F180; _chkHitOverlay's tiles (the player's,
        // the others': $F180's), the odd VBlank's step, the pieces' places (left and up of the
        // sprite's screen position; the lower piece's up)
        std::array<uint8_t, 4> gfx_items{};
        uint16_t overlay_player_tiles = 0;
        uint16_t overlay_enemy_tiles = 0;
        uint16_t overlay_flicker_step = 0;
        uint16_t overlay_left = 0;
        uint16_t overlay_up = 0;
        uint16_t overlay_low_up = 0;
        // LoadProjectilePalette's entries (d0 - 1): line 3's colours 8-9, line 1's 13-14
        std::vector<std::array<uint16_t, 2>> projectile_palettes;
        static constexpr int PROJECTILE_LINE_SLOT = 8;    // line 3's first ($C0700000: CRAM $70)
        static constexpr int PROJECTILE_ALT_LINE_SLOT = 13; // line 1's first ($C03A0000: CRAM $3A)

        bool IsBurnType(uint8_t type) const
        {
            return std::find(burn_types.begin(), burn_types.end(), type) != burn_types.end();
        }
        // TileSource's palette line (bits 13-14)
        int ProjectileLine() const { return (projectile_tiles >> 13) & 3; }
        // (CB12B) ScreenShake's (combat.yaml's screen_shake); LoadPal3Low's colours (graphics/palettes'
        // ProjectilePalette2: line 3's 2-5; none without the file: LoadPal3Low refused, logged)
        ScreenShakeRules screen_shake;
        std::optional<std::array<uint16_t, 4>> pal3_low;
        static constexpr int PAL3_LOW_SLOT = 2; // line 3's colour 2 ($C0640000: CRAM $64)
    };
    // From combat.yaml's values and the palettes (AssetSource::GetProjectilePalettes)
    // (CB12B) and LoadPal3Low's colours (AssetSource::GetProjectilePalette2)
    SpawnRules MakeSpawnRules(const CombatRules& combat, std::vector<std::array<uint16_t, 2>> palettes,
                              std::optional<std::array<uint16_t, 4>> pal3_low = std::nullopt);
}

#endif // _COMBAT_SPAWN_H_
