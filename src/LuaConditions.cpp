#include "LuaConditions.h"
#include "EngineWorld.h"

#include "script/ScriptHost.h"

namespace behaviour
{
    Flow RunLuaCondition(Context& c, const LuaCondition& condition)
    {
        const auto stop = [&](BehaviourState::Stop why, const std::string& message)
        {
            c.state.stopped = why;
            const std::string what = c.program.Describe(c.state.ptr) + " " + std::to_string(condition.id) + " " +
                                     condition.name + ": ";
            c.Log(what + message + " (first: " + c.Name() + ")", "lua " + condition.where + " " + message);
            return Flow::END_TICK;
        };
        script::ScriptSession* session = c.GetSession().scripts;
        script::ScriptHost* host = session ? session->Get() : nullptr;
        if (!host)
        {
            return stop(BehaviourState::Stop::FAULT,
                        session && !session->Error().empty() ? session->Error()
                                                             : "a Lua condition, but the archive's Lua didn't load (see the log)");
        }
        script::ScriptHost::FunctionRef function;
        try
        {
            function = host->Condition(condition.where, condition.text, condition.id);
        }
        catch (const std::exception& e)
        {
            return stop(BehaviourState::Stop::FAULT, e.what());
        }
        EngineWorld world(c);
        const script::ScriptHost::Outcome outcome = host->CallCondition(function, world, c.self - 1);
        switch (outcome.kind)
        {
        case script::ScriptHost::Outcome::Kind::MET:
            return Next(c, 2);
        case script::ScriptHost::Outcome::Kind::NOT_MET:
            return Flow::END_TICK;
        case script::ScriptHost::Outcome::Kind::UNSUPPORTED:
            return stop(BehaviourState::Stop::UNSUPPORTED, outcome.message);
        case script::ScriptHost::Outcome::Kind::FAULT:
            break;
        }
        return stop(BehaviourState::Stop::FAULT, outcome.message);
    }
}
