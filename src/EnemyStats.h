#ifndef _ENEMY_STATS_H_
#define _ENEMY_STATS_H_

#include "EntityTypes.h"
#include "SpriteCollision.h"

#include <cstddef>
#include <cstdint>

// GetEnemyStats (loadroomsprites.asm:468-512): an enemy's stats as a hostile entity spawns with
// them (InitialiseSprites) and as a behaviour script's MakeHostile loads them, decoded as
// rules.enemy_stats says (combat.yaml). CurrentHealth its health in the high byte, CurrentSubHealth
// cleared (:477-484: the byte's place is the code's structure, not a value), and CF_INVINCIBLE if
// that is the invincible health ($FF, :478-481); Defence its defence shifted (7, :485-488);
// GoldOrChestContents its gold (:489); AttackStrength its attack, masked ($7F) and shifted (8: into
// the high byte, :490-494); ItemDropProbability the spawn rules' chance for its drop probability
// (ItemDropProbabilityLookup, :495-503: 1 in that many, 0 never) and ItemDrop its item (:504-505);
// and whether it is permanent, which only that chance and its gold decide (_cnHostile,
// collision.asm:144-149, which reads them as it tests). MaxHealth isn't touched: InitialiseSprites
// copies it from CurrentHealth afterwards (_saveInitState, :537), MakeHostile never does. A type
// with no stats changes nothing (_esDone).
inline void ApplyEnemyStats(SpriteBody& body, const EntityType& type, const EntitySpawnRules& rules)
{
    if (!type.enemy_stats)
    {
        return;
    }
    const EntityType::EnemyStats& stats = *type.enemy_stats;
    const EntitySpawnRules::EnemyStatsDecode& decode = rules.enemy_stats;
    body.health = static_cast<uint16_t>(stats.health << 8);
    if (stats.health == decode.invincible_health)
    {
        body.combat_flags |= SpriteBody::CF_INVINCIBLE;
    }
    body.defence = static_cast<uint16_t>(stats.defence << decode.defence_shift);
    body.gold = stats.gold_drop;
    body.attack_strength = static_cast<uint16_t>((stats.attack & decode.attack_mask) << decode.attack_shift);
    const auto chance = static_cast<std::size_t>(stats.item_drop_probability);
    body.drop_chance = chance < rules.item_drop_chances.size() ? rules.item_drop_chances[chance] : 0;
    body.item_drop = static_cast<uint8_t>(stats.item_drop);
    body.permanent = body.drop_chance == 1 && body.gold == 0;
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
