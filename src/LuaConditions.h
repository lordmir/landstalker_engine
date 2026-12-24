#ifndef _LUA_CONDITIONS_H_
#define _LUA_CONDITIONS_H_

#include "BehaviourContext.h"

#include <cstdint>
#include <string>

// The engine side of a WaitForCondition condition written in Lua (docs/lua_api.md): engine only, for
// mods, never in a ROM.
//
// For the condition evaluator (the WaitForCondition step), which calls this and nothing else of Lua:
// - its handler of $36 dispatches a condition whose kind is Lua here:
//     if (condition.lua) return behaviour::RunLuaCondition(c, LuaCondition{id, name, where, *condition.lua});
// - it reads bodies through EngineWorld's accessors (EngineWorld.h: body_fields), as Lua does;
// - when the archive opens, every Lua condition's text is checked with script::CheckLuaConditions
//   (script/ScriptLibrary.h, one scratch host for them all) against AssetSource::GetScripts(): the
//   behaviours group is refused on any problem, and a Lua condition outright when GetScripts() is
//   null (naming GetScriptsError()). The check is ConditionFiles::CheckLua, in AssetSource's checks
//   after the scripts are read (they need the state's flag names, read after the behaviours): beside
//   the condition reader, GetScripts() would still be null;
// - then the scenario harness's lua_conditions: and its test binding (tests/lua/LuaConditionBinding.h)
//   give way to condition files in the scenarios' overlay.
namespace behaviour
{
    // A condition whose kind is Lua: Condition<NNN>.yaml's Lua: text (liblandstalker's
    // Conditions::Condition::lua), the body of function(self), self the waiting entity's handle
    struct LuaCondition
    {
        uint8_t id = 0;
        std::string name;  // Name
        std::string where; // "entities/behaviours/conditions/Condition200.yaml"
        std::string text;
    };

    // $36 EB_WaitForCondition's Lua kind (spritebehaviours.asm:1735-1742): run on the session's Lua
    // host (EntityBehaviours::SetSession) over the frame (EngineWorld). Met: on 2 and the next command
    // this tick (bra.w ProcessNextCmdImmediately_2, Next(c, 2)); not met: the tick ends with BehavParam
    // kept (_wfcRts), so it is tried again next tick. A call that fails has no effect (its writes
    // rolled back) and stops the entity for good: Stop::FAULT (an error, the budget, the memory, a
    // result that isn't a boolean), or Stop::UNSUPPORTED for state the engine doesn't keep yet, each
    // logged once per condition and message ("Behaviour300 command 1, WaitForCondition 200
    // PlayerBesideMe: Condition200.yaml (Lua) line 2: attempt to compare nil with number (first:
    // Room001's entity 7)"). With no host (the archive's Lua didn't load): Stop::FAULT.
    Flow RunLuaCondition(Context& c, const LuaCondition& condition);
}

#endif // _LUA_CONDITIONS_H_
