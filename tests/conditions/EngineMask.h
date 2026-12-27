#ifndef _TESTS_CONDITIONS_ENGINE_MASK_H_
#define _TESTS_CONDITIONS_ENGINE_MASK_H_

// What the engine keeps for the conditions in play (EngineWorld::Available over a session with a
// game state and the player's controller playback), as the tests that compare the engine's stops
// with a reference's take it: engine_oracle_test, conditions_engine_test (which checks it against
// EngineWorld::SessionFeatures, so the two can't drift). LUA_STATE, API 2's fields of the Lua alone,
// no condition file reads. ENEMY_AI (API 10: the enemy AI's fields and kit) is always kept; no
// condition file reads it either. HEALTH (CB7: an entity's CurrentHealth and invincibility) is kept
// with the enemy damage, which play runs (Session::enemy_damage).

#include "world/WorldFields.h"

#include <cstdint>

namespace engine_mask
{
    constexpr uint32_t ENGINE = world::GAME_STATE | world::MEMORY | world::PLAYBACK | world::ATTACK_BITS | world::PREV_ACTION | world::CHEST_INDEX |
                               world::ENEMY_AI | world::HEALTH;
}

#endif // _TESTS_CONDITIONS_ENGINE_MASK_H_
