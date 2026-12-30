#ifndef _TESTS_LUA_CONDITION_BINDING_H_
#define _TESTS_LUA_CONDITION_BINDING_H_

// The tests' Lua conditions by id, given by the test (lua_conditions_test, which makes them its
// behaviours' condition files) or the scenario (scenario_test's lua_conditions:, which the harness
// writes as the archive's condition files for the engine, and runs on the model through a host of
// its own). The engine runs them through its own WaitForCondition (src/BehaviourConditions.cpp).

#include "LuaConditions.h"

#include <cstdint>
#include <map>
#include <string>

namespace lua_test
{
    inline std::map<uint8_t, behaviour::LuaCondition>& Conditions()
    {
        static std::map<uint8_t, behaviour::LuaCondition> conditions;
        return conditions;
    }

    // A condition of the table: Condition<id>.yaml's Lua text, named name
    inline void AddCondition(uint8_t id, const std::string& name, const std::string& text)
    {
        Conditions()[id] = behaviour::LuaCondition{id, name, "entities/behaviours/conditions/Condition" + std::to_string(id) + ".yaml", text};
    }
}

#endif // _TESTS_LUA_CONDITION_BINDING_H_
