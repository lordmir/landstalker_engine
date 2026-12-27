#include "Spawn.h"

#include "CombatRules.h"


namespace combat
{
    SpawnRules MakeSpawnRules(const CombatRules& combat, std::vector<std::array<uint16_t, 2>> palettes,
                              std::optional<std::array<uint16_t, 4>> pal3_low)
    {
        // (CombatRules' ranges keep each value in its operand's width)
        SpawnRules r;
        r.slots = static_cast<std::size_t>(combat.Get("spawn", "slots"));
        for (const int64_t type : combat.GetList("spawn", "projectile_types"))
        {
            r.projectile_types.push_back(static_cast<uint8_t>(type));
        }
        r.projectile_z = static_cast<uint16_t>(combat.Get("spawn", "projectile_z"));
        r.projectile_tiles = static_cast<uint16_t>(combat.Get("spawn", "projectile_tiles"));
        r.projectile_behaviour = static_cast<uint16_t>(combat.Get("spawn", "projectile_behaviour"));
        r.projectile_speed = static_cast<uint8_t>(combat.Get("spawn", "projectile_speed"));
        r.screen_shake = MakeScreenShakeRules(combat); // (CB12B)
        r.pal3_low = pal3_low;
        r.teleport_spread = static_cast<uint16_t>(combat.Get("teleport", "spread"));
        r.teleport_near = static_cast<uint8_t>(combat.Get("teleport", "near"));
        r.teleport_side_odds = static_cast<uint16_t>(combat.Get("teleport", "side_odds"));
        r.teleport_axis_odds = static_cast<uint16_t>(combat.Get("teleport", "axis_odds"));
        r.teleport_fail_z = static_cast<uint16_t>(combat.Get("teleport", "fail_z"));
        r.teleport_fail_z_end = static_cast<uint16_t>(combat.Get("teleport", "fail_z_end"));
        for (const int64_t type : combat.GetList("contact", "burn_types"))
        {
            r.burn_types.push_back(static_cast<uint8_t>(type));
        }
        r.burn_bit = static_cast<uint8_t>(combat.Get("contact", "burn_bit"));
        r.pass_type = static_cast<uint8_t>(combat.Get("contact", "pass_type"));
        r.z_pass_type = static_cast<uint8_t>(combat.Get("contact", "z_pass_type")); // (CB12B)
        r.magic_item = static_cast<uint8_t>(combat.Get("sword_effect", "magic_item"));
        r.thunder_item = static_cast<uint8_t>(combat.Get("sword_effect", "thunder_item"));
        for (std::size_t i = 0; i < r.gfx_items.size(); ++i)
        {
            r.gfx_items[i] = static_cast<uint8_t>(combat.Get("sword_effect", "gfx_items", i));
        }
        r.overlay_player_tiles = static_cast<uint16_t>(combat.Get("sword_effect", "overlay_player_tiles"));
        r.overlay_enemy_tiles = static_cast<uint16_t>(combat.Get("sword_effect", "overlay_enemy_tiles"));
        r.overlay_flicker_step = static_cast<uint16_t>(combat.Get("sword_effect", "overlay_flicker_step"));
        r.overlay_left = static_cast<uint16_t>(combat.Get("sword_effect", "overlay_left"));
        r.overlay_up = static_cast<uint16_t>(combat.Get("sword_effect", "overlay_up"));
        r.overlay_low_up = static_cast<uint16_t>(combat.Get("sword_effect", "overlay_low_up"));
        r.projectile_palettes = std::move(palettes);
        return r;
    }
}
