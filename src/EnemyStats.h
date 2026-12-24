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

// $51 EB_MakeHostile and $52 EB_MakeNonHostile (spritebehaviours.asm:1935-1946): IF_HOSTILE set or
// cleared in the body's InteractFlags and in the entity's InitInteractFlags (spawn_interact), and on
// becoming hostile its type's enemy stats (none if types or rules is null, or the type isn't there).
// The behaviour commands' code, and the Lua API's (entity.hostile = ...).
inline void SetHostile(SpriteBody& body, uint8_t& spawn_interact, const EntityTypes* types, uint16_t type,
                       const EntitySpawnRules* rules, bool hostile)
{
    if (!hostile)
    {
        constexpr auto NOT_HOSTILE = static_cast<uint8_t>(~SpriteBody::IF_HOSTILE);
        body.interact &= NOT_HOSTILE;
        spawn_interact &= NOT_HOSTILE;
        return;
    }
    body.interact |= SpriteBody::IF_HOSTILE;
    spawn_interact |= SpriteBody::IF_HOSTILE;
    if (types && rules)
    {
        const auto found = types->find(type);
        if (found != types->end())
        {
            ApplyEnemyStats(body, found->second, *rules);
        }
    }
}

#endif // _ENEMY_STATS_H_
