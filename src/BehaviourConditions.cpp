#include "BehaviourContext.h"
#include "EngineWorld.h"
#include "LuaConditions.h"

#include <string>

// WaitForCondition ($36): a behaviour script waiting on one of the archive's conditions
// (entities/behaviours/conditions/, docs/assets_format.md; the game's TriggerActions,
// triggeractions.asm), run by the conditions' evaluator (conditions/ConditionEval.h) over the room's
// bodies and the session's game state (EngineWorld), or by the Lua host for one written in Lua
// (LuaConditions.h). The same in every release: EB_WaitForCondition's bytes are (liblandstalker's
// ConditionCode reads them per release with the handlers, and refuses a release whose differ).

namespace
{
    using namespace behaviour;

    // $36 EB_WaitForCondition (spritebehaviours.asm:1735-1742): the condition's id is BehavParam
    // (move.b BehavParam(a5),d0; jsr ProcessTriggerAction). Met (carry set, _met: the dispatch's
    // move #1,ccr): on by the 2-byte record and the next command this tick (bra.w
    // ProcessNextCmdImmediately_2). Not met: rts, the record and BehavParam kept, so it is tried again
    // next tick. Every write the condition makes (flags, bodies, its declared values, sounds) is in
    // the tick's journal, undone with the rest of a tick that loops (LOOP_VISITS). A condition that
    // reaches state the engine doesn't keep yet (a per-entity health, a chest index, the player's
    // previous action or status, the controller playback, the attack bits) stops the script there for
    // good (Stop::UNSUPPORTED), its writes undone, logged once per condition and what it lacks.
    Flow WaitForCondition(Context& c)
    {
        const uint8_t id = c.state.param;
        const auto stop = [&](const std::string& label, const std::string& why, const std::string& key)
        {
            c.state.stopped = BehaviourState::Stop::UNSUPPORTED;
            c.Log(c.program.Describe(c.state.ptr) + " " + label + ": " + why + ": each entity's script stops there (first: " +
                      c.Name() + ")",
                  "condition " + std::to_string(id) + " " + key);
            return Flow::END_TICK;
        };
        const cond::Compiled* compiled = c.Conditions().Find(id);
        if (!compiled)
        {
            // The archive's reader refuses a wait on a condition without a file (ConditionFiles::
            // CheckWaits): only data made without it reaches here
            return stop(std::to_string(id), "the archive has no condition " + std::to_string(id), "none");
        }
        const Cond::Condition& condition = *compiled->condition;
        if (condition.lua)
        {
            return RunLuaCondition(c, LuaCondition{id, condition.name, compiled->where, *condition.lua});
        }
        EngineWorld world(c);
        const std::size_t mark = world.Mark();
        cond::Outcome outcome;
        try
        {
            outcome = cond::Evaluate(condition, world, c.self - 1);
        }
        catch (const world::Unsupported& unsupported)
        {
            world.RollBack(mark);
            const std::string missing = world::FeatureNames(unsupported.missing);
            return stop(compiled->label, "it reads " + missing + ", which the engine doesn't keep yet", missing);
        }
        if (!outcome.met)
        {
            return Flow::END_TICK;
        }
        return Next(c, 2);
    }
}

namespace behaviour
{
    const std::vector<Binding>& ConditionBindings()
    {
        static const std::vector<Binding> bindings = {
            {"WaitForCondition", 2, &WaitForCondition},
        };
        return bindings;
    }
}
