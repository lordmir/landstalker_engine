#ifndef _ENEMY_STATS_H_
#define _ENEMY_STATS_H_

#include "EntityTypes.h"
#include "SpriteCollision.h"

#include <cstddef>
#include <cstdint>

// GetEnemyStats (loadroomsprites.asm:468-512), for the fields of the body the engine keeps: an
// enemy's stats as a hostile entity spawns with them (InitialiseSprites) and as a behaviour script's
// MakeHostile loads them. CF_INVINCIBLE if its health is $FF (:478-481); AttackStrength its attack,
// 0-127, in the high byte (:490-494); and whether it is permanent, which only its item drop chance
// (ItemDropProbabilityLookup: 1 in that many) and its gold decide (_cnHostile, collision.asm:144-149).
// (Its health, defence and drop aren't kept: nothing fights yet.) A type with no stats changes nothing
// (_esDone).
inline void ApplyEnemyStats(SpriteBody& body, const EntityType& type, const EntitySpawnRules& rules)
{
    if (!type.enemy_stats)
    {
        return;
    }
    constexpr uint8_t INVINCIBLE_HEALTH = 0xFF;
    constexpr int ATTACK_MASK = 0x7F;
    constexpr int ATTACK_SHIFT = 8;
    const EntityType::EnemyStats& stats = *type.enemy_stats;
    if (stats.health == INVINCIBLE_HEALTH)
    {
        body.combat_flags |= SpriteBody::CF_INVINCIBLE;
    }
    body.attack_strength = static_cast<uint16_t>((stats.attack & ATTACK_MASK) << ATTACK_SHIFT);
    const auto chance = static_cast<std::size_t>(stats.item_drop_probability);
    body.permanent = chance < rules.item_drop_chances.size() && rules.item_drop_chances[chance] == 1 && stats.gold_drop == 0;
}

#endif // _ENEMY_STATS_H_
