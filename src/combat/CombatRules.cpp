#include "CombatRules.h"

#include <yaml-cpp/yaml.h>

#include <set>
#include <stdexcept>

const std::vector<CombatRules::Key>& CombatRules::Keys()
{
    // The operands' widths: a byte (0xFF), a word (0xFFFF), a quick count (1-8), a flag byte
    // (0x3FF) or a flag (0x1FFF); a quick count is at least 1. charged.boost is ChargedSwordBoost's words, by g_ChargedSword - 1.
    static const std::vector<Key> keys = {
        {"enemy_stats", "invincible_health", 1, 0, 0xFF},
        {"enemy_stats", "defence_shift", 1, 1, 8},
        {"enemy_stats", "attack_mask", 1, 0, 0xFF},
        {"enemy_stats", "attack_shift", 1, 1, 8},
        {"player_damage", "spread", 1, 0, 0xFFFF},
        {"player_damage", "paralysis_clear_chance", 3, 0, 0xFFFF},
        {"player_damage", "hurt_timer_start", 1, 0, 0xFF},
        {"player_damage", "hurt_no_rotate", 1, 0, 0xFF},
        {"player_damage", "hurt_recover", 1, 0, 0xFF},
        {"player_damage", "hurt_end", 1, 0, 0xFF},
        {"player_damage", "hurt_flicker_mask", 1, 0, 0xFF},
        {"player_damage", "hit_sound", 1, 0, 0xFFFF},
        {"player_damage", "pose_away", 1, 0, 0xFFFF},
        {"player_damage", "pose_towards", 1, 0, 0xFFFF},
        {"death", "sound", 1, 0, 0xFFFF},
        {"game_over", "sound", 1, 0, 0xFFFF},
        {"game_over", "wait", 1, 0, 0xFFFF},
        {"player_attack", "max_health_shift", 1, 1, 8},
        {"player_attack", "minimum", 1, 0, 0xFFFF},
        {"player_attack", "spread", 1, 0, 0xFFFF},
        {"sweep", "box_side_a", 4, 0, 0xFFFF},
        {"sweep", "box_wide", 4, 0, 0xFFFF},
        {"sweep", "box_side_b", 4, 0, 0xFFFF},
        {"sweep", "z_reach", 1, 0, 0xFFFF},
        {"sweep", "clink_flag", 1, 0, 0x1FFF},
        {"sweep", "clink_sound", 1, 0, 0xFFFF},
        {"sweep", "knockback", 4, 0, 0xFFFF},
        {"sweep", "ghost_graphic", 1, 0, 0xFF},
        {"sweep", "ghost_behaviour", 1, 0, 0xFFFF},
        {"sweep", "gola_graphic", 1, 0, 0xFF},
        {"sweep", "gola_behaviour", 1, 0, 0xFFFF},
        {"sweep", "hit_sound", 1, 0, 0xFFFF},
        {"charged", "release_frame", 1, 0, 0xFF},
        {"charged", "boost", 4, 0, 0xFFFF},
        {"charged", "projectile_sword", 1, 0, 0xFF},
        {"charged", "quake_sword", 1, 0, 0xFF},
        {"charged", "statue_sword", 1, 0, 0xFF},
        {"charged", "hit_effect_swords", 3, 0, 0xFF},
        {"charged", "hit_effect_bits", 3, 0, 0xFF},
        {"charged", "projectile_x", 1, 0, 0xFFFF},
        {"charged", "projectile_y", 1, 1, 8},
        {"charged", "projectile_z", 1, 0, 0xFFFF},
        {"charged", "projectile_d2", 1, 0, 0xFF},
        {"charged", "projectile_tiles", 1, 0, 0xFFFF},
        {"charged", "projectile_behaviour", 1, 0, 0xFFFF},
        {"charged", "projectile_speed", 1, 0, 0xFF},
        {"charged", "quake_knockback", 1, 0, 0xFFFF},
        {"charged", "quake_room", 1, 0, 0xFFFF},
        {"charged", "projectile_hitstun", 1, 0, 0xFFFF},
        {"charged", "projectile_hit_sound", 1, 0, 0xFFFF},
        // (CB11) GaiaEffect and RunQuakeEffect: debris_entries is read only (the sprite table's
        // entries from 16, 63), debris_max one more than the dbf count it caps (41)
        {"quake", "sword", 1, 0, 0xFF},
        {"quake", "rumble_sound", 1, 0, 0xFFFF},
        {"quake", "debris_entries", 1, 1, 0x10000},
        {"quake", "debris_max", 1, 1, 0x100},
        {"quake", "rock_tile", 1, 0, 0xFFFF},
        {"quake", "rock_step", 1, 0, 0xFFFF},
        {"quake", "rock_count", 1, 0, 0xFF},
        {"quake", "rock_back", 1, 0, 0xFFFF},
        {"quake", "y_range", 1, 0, 0xFFFF},
        {"quake", "y_above", 1, 0, 0xFFFF},
        {"quake", "x_range", 1, 0, 0xFFFF},
        {"quake", "x_left", 1, 0, 0xFFFF},
        {"quake", "wave_start", 1, 0, 0xFFFF},
        {"quake", "shake", 1, 0, 0xFFFF},
        {"quake", "fall_tiles", 2, 0, 0xFFFF},
        {"quake", "fall", 3, 0, 0xFFFF},
        {"quake", "bottom", 1, 0, 0xFFFF},
        {"quake", "waves", 1, 0, 0xFF},
        {"quake", "recycle_y", 1, 0, 0xFFFF},
        {"quake", "recycle_x_range", 1, 0, 0xFFFF},
        {"quake", "recycle_x_left", 1, 0, 0xFFFF},
        {"quake", "wave_end", 1, 0, 0xFFFF},
        {"quake", "wave_restart", 1, 0, 0xFFFF},
        {"enemy_death", "duel_flag_byte", 1, 0, 0x3FF},
        {"enemy_death", "scripted_flag", 1, 0, 0x1FFF},
        {"enemy_death", "tree_flag", 1, 0, 0x1FFF},
        {"enemy_death", "respawn_health", 1, 0, 0xFFFF},
        {"enemy_death", "sound", 1, 0, 0xFFFF},
        {"enemy_death", "revive_type", 1, 0, 0xFF},
        {"enemy_death", "revive_range", 1, 0, 0xFFFF},
        {"enemy_death", "revive_below", 1, 0, 0xFFFF},
        {"enemy_death", "tree_graphic", 1, 0, 0xFF},
        {"enemy_death", "revive_stages", 6, 0, 0xFF},
        {"loot", "item_box_graphic", 1, 0, 0xFF},
        {"loot", "item_box_dialogue", 1, 0, 0xFFFF},
        {"loot", "moneybag_graphic", 1, 0, 0xFF},
        {"loot", "moneybag_dialogue", 1, 0, 0xFFFF},
        {"loot", "behaviour", 1, 0, 0xFFFF},
        {"loot", "tall_height", 1, 0, 0xFF},
        {"loot", "drop_z", 1, 0, 0xFFFF},
        {"loot", "drop_size", 1, 0, 0xFF},
        {"loot", "drop_height", 1, 0, 0xFF},
        {"loot", "reach", 1, 0, 0xFFFF},
        {"loot", "item_sound", 1, 0, 0xFFFF},
        {"loot", "gold_sound", 1, 0, 0xFFFF},
        {"loot", "gold_cap", 1, 0, 0xFF},
        {"loot", "blink", 1, 0, 0xFFFF},
        {"loot", "blink_mask", 1, 0, 0xFF},
        {"loot", "fast_blink", 1, 0, 0xFFFF},
        {"loot", "expire", 1, 0, 0xFFFF},
        {"faint", "animation", 1, 0, 0xFFFF},
        {"faint", "stages", 4, 0, 0xFF},
        {"faint", "frames", 4, 0, 0xFFFF},
        {"faint", "end", 1, 0, 0xFF},
        {"faint", "duel_flag", 1, 0, 0x1FFF},
        {"faint", "duel_collapse_action", 1, 0, 0xFF},
        {"faint", "duel_resume", 1, 0, 0xFF},
        {"faint", "duel_end_action", 1, 0, 0xFF},
        {"faint", "rescue_test_room", 1, 0, 0xFFFF},
        {"faint", "rescue_done_flag", 1, 0, 0x1FFF},
        {"faint", "stall_flag", 1, 0, 0x1FFF},
        {"faint", "revive_item", 1, 0, 0xFF},
        {"faint", "revive_wait", 1, 0, 0xFFFF},
        {"faint", "revive_hurt_timer", 1, 0, 0xFF},
        {"faint", "revive_friday", 5, 0, 0xFF},
        {"faint", "rescue_room", 1, 0, 0xFFFF},
        {"faint", "rescue_x", 1, 0, 0xFF},
        {"faint", "rescue_y", 1, 0, 0xFF},
        {"faint", "rescue_facing", 1, 0, 0xFF},
        {"faint", "rescue_friday", 2, 0, 0xFF},
        {"spawn", "slots", 1, 1, 15},  // FindFreeSpriteSlot's search: its dbf count + 1, at most the RAM's Sprite1-15
        // (CB10) SpawnSmallProjectile's: the types by d0 - 1, the Z above the caster, TileSource,
        // the behaviour script and Speed; TeleportBesidePlayer's random ranges and the Z and
        // HitBoxZEnd a refused place leaves; ApplyContactDamage's burn types, the RenderFlags bit
        // they set on the player, and the type that passes its own kind
        {"spawn", "projectile_types", 3, 0, 0xFF},
        {"spawn", "projectile_z", 1, 0, 0xFFFF},
        {"spawn", "projectile_tiles", 1, 0, 0xFFFF},
        {"spawn", "projectile_behaviour", 1, 0, 0xFFFF},
        {"spawn", "projectile_speed", 1, 0, 0xFF},
        {"teleport", "spread", 1, 0, 0xFFFF},
        {"teleport", "near", 1, 0, 0xFF},
        {"teleport", "side_odds", 1, 0, 0xFFFF},
        {"teleport", "axis_odds", 1, 0, 0xFFFF},
        {"teleport", "fail_z", 1, 0, 0xFFFF},
        {"teleport", "fail_z_end", 1, 0, 0xFFFF},
        {"contact", "burn_types", 3, 0, 0xFF},
        {"contact", "burn_bit", 1, 0, 7},
        {"contact", "pass_type", 1, 0, 0xFF},
        {"contact", "z_pass_type", 1, 0, 0xFF}, // (CB12B) CheckZMoveCollision's
        // LoadMagicSwordEffect's items: MagicSwordGfx's, ThunderSwordGfx's (any other: IceSwordGfx)
        {"sword_effect", "magic_item", 1, 0, 0xFF},
        {"sword_effect", "thunder_item", 1, 0, 0xFF},
        // (CB11) LoadMagicSwordGfx's items (Magic, Thunder, Gaia, Ice) and _chkHitOverlay's values
        {"sword_effect", "gfx_items", 4, 0, 0xFF},
        {"sword_effect", "overlay_player_tiles", 1, 0, 0xFFFF},
        {"sword_effect", "overlay_enemy_tiles", 1, 0, 0xFFFF},
        {"sword_effect", "overlay_flicker_step", 1, 0, 0xFFFF},
        {"sword_effect", "overlay_left", 1, 0, 0xFFFF},
        {"sword_effect", "overlay_up", 1, 0, 0xFFFF},
        {"sword_effect", "overlay_low_up", 1, 0, 0xFFFF},
        {"status", "sound", 1, 0, 0xFFFF},
        // UpdatePlayerStatusEffects' first cmpi.b #imm,(Player_AnimCtrl).l: nothing runs while
        // AnimCtrl is this
        {"status", "skip_anim_ctrl", 1, 0, 0xFF},
        {"status", "poison_hits", 1, 0, 0xFF},
        {"status", "paralysis_time", 1, 0, 0xFFFF},
        {"status", "poison_paralysis_ward_item", 1, 0, 0xFF},
        {"status", "ailment_ward_item", 1, 0, 0xFF},
        {"status", "poison_step_mask", 1, 0, 0xFF},
        {"status", "poison_damage", 1, 0, 0xFFFF},
        {"status", "poison_flash_colour", 1, 0, 0xFFFF},
        {"status", "healing_boots_item", 1, 0, 0xFF},
        {"status", "healing_boots_health", 1, 0, 0xFFFF},
        {"status", "icon_left", 1, 0, 0xFFFF},
        {"status", "icon_up", 1, 0, 0xFFFF},
        {"status", "icon_period_mask", 1, 0, 0xFF},
        {"status", "icon_frame_mask", 1, 0, 0xFF},
        {"status", "curse_icon_frame_mask", 1, 0, 0xFF},
        // HandleDirectionalControl's confused half: by the pad's direction bits, those whose handler it runs
        {"status", "confusion", 16, 0, 15},
        // ProjectAllSprites' d6, which each live controller read adds into g_RNG (ControllerEntropy):
        // as slot 1 is projected, more for each slot, and its slots (moveq's dbf count + 1, a
        // positive moveq)
        {"controller_read", "d6_start", 1, 0, 0xFFFF},
        {"controller_read", "d6_step", 1, 0, 0xFFFF},
        {"controller_read", "slots", 1, 1, 0x80},
        // (CB12B) ScreenShake: its passes and steps (moveq's and move.w's dbf counts + 1), the first
        // pass's amplitude, the subq.w after each pass
        {"screen_shake", "passes", 1, 1, 0x80},
        {"screen_shake", "amplitude", 1, 0, 0xFFFF},
        {"screen_shake", "steps", 1, 1, 0x10000},
        {"screen_shake", "decay", 1, 1, 8},
    };
    return keys;
}

int64_t CombatRules::Get(const std::string& section, const std::string& key, std::size_t index) const
{
    return GetList(section, key).at(index);
}

const std::vector<int64_t>& CombatRules::GetList(const std::string& section, const std::string& key) const
{
    return values.at(section + "." + key);
}

CombatRules ParseCombatRules(const YAML::Node& root, const std::string& where)
{
    if (!root.IsMap() || root.size() == 0)
    {
        throw std::runtime_error(where + " has no combat rules");
    }
    std::map<std::string, std::vector<const CombatRules::Key*>> sections;
    for (const auto& key : CombatRules::Keys())
    {
        sections[key.section].push_back(&key);
    }
    std::set<std::string> seen_sections;
    for (const auto& entry : root)
    {
        const std::string section = entry.first.as<std::string>();
        if (sections.count(section) == 0)
        {
            throw std::runtime_error(where + " has an unknown section " + section);
        }
        if (!seen_sections.insert(section).second)
        {
            throw std::runtime_error(where + " has " + section + " twice");
        }
    }
    CombatRules rules;
    for (const auto& [section, keys] : sections)
    {
        const YAML::Node node = root[section];
        const std::string at = where + ": " + section;
        if (!node || !node.IsMap())
        {
            throw std::runtime_error(node ? at + " must be a map" : where + " lacks " + section);
        }
        std::set<std::string> seen;
        for (const auto& item : node)
        {
            const std::string key = item.first.as<std::string>();
            bool known = false;
            for (const auto* k : keys)
            {
                known = known || key == k->key;
            }
            if (!known)
            {
                throw std::runtime_error(at + " has an unknown key " + key);
            }
            if (!seen.insert(key).second)
            {
                throw std::runtime_error(at + " has " + key + " twice");
            }
        }
        for (const auto* k : keys)
        {
            const YAML::Node value = node[k->key];
            const std::string name = at + "." + k->key;
            if (!value)
            {
                throw std::runtime_error(at + " lacks " + k->key);
            }
            const auto number = [&](const YAML::Node& n)
            {
                long long v = 0;
                if (!n.IsScalar() || !YAML::convert<long long>::decode(n, v) || v < k->minimum || v > k->maximum)
                {
                    throw std::runtime_error(name + " must hold numbers from " + std::to_string(k->minimum) + " to " + std::to_string(k->maximum));
                }
                return static_cast<int64_t>(v);
            };
            std::vector<int64_t> values;
            if (k->count == 1)
            {
                values.push_back(number(value));
            }
            else
            {
                if (!value.IsSequence() || value.size() != k->count)
                {
                    throw std::runtime_error(name + " must be a list of " + std::to_string(k->count) + " numbers");
                }
                for (const auto& n : value)
                {
                    values.push_back(number(n));
                }
            }
            rules.values[std::string(section) + "." + k->key] = values;
        }
    }
    return rules;
}
