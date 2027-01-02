// tests/combat/AiEngine.h: the engine's side of the enemy AI's tests (CB6): a script library holding
// the AI bodies (liblandstalker's canonical text, or another), and a routine's ticks run on an AiRam
// through script::ScriptHost::CallAi over ai_corpus::AiRamWorld, the behaviour command $2B (the
// stubs') as the engine's EntityBehaviours::RunSpecialAi runs it: the B routine (the reset), then
// OnTick. Header-only.
#pragma once

#include "AiCorpus.h"

#include "script/ScriptHost.h"
#include "script/ScriptLibrary.h"

#include <landstalker/enemy_ai/EnemyAi.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ai_engine
{
    using Params = std::vector<std::pair<std::string, int64_t>>;

    // A library with the AI bodies: liblandstalker's modules, each with params (its module's, by
    // name; the stock values where not given) and its canonical text unless text names another
    inline std::shared_ptr<script::ScriptLibrary> MakeLibrary(const std::map<std::string, Params>& params = {},
                                                              const std::map<std::string, std::string>& text = {})
    {
        auto library = std::make_shared<script::ScriptLibrary>();
        library->api = script::API_LEVEL;
        library->limits.instructions = 100000;
        library->limits.load = 100000;
        library->limits.memory = 0x4000000;
        library->limits.dispatch = std::nullopt;
        for (const std::string& module : Landstalker::EnemyAi::Modules())
        {
            script::ScriptLibrary::AiBody body;
            body.name = module;
            body.path = "entities/enemy_ai/" + module + ".lua";
            body.canonical = Landstalker::EnemyAi::CanonicalBody(module);
            const auto found_text = text.find(module);
            body.text = found_text != text.end() ? found_text->second : body.canonical;
            body.stock = !Landstalker::EnemyAi::CheckBody(module, body.text).has_value();
            const auto found = params.find(module);
            body.params = found != params.end() ? found->second : ai_corpus::StockParams(module);
            library->ai_bodies.push_back(std::move(body));
        }
        return library;
    }

    struct Result
    {
        ai_corpus::AiRam ram;
        ai_corpus::Log log;
    };

    // c's ticks of routine on host (its sprite at slot 1: the API's entity 0), each a CallAi; a call
    // that isn't MET is logged with its message
    // (CB12B) ScreenShake's VBlanks (combat.yaml's screen_shake: 2 * passes * steps), each a g_RNG
    // step, which the engine's side takes in the kit's call: the oracle sets it from the archive's
    inline uint32_t shake_frames = 0;

    // (hold: each tick's on_tick waits for its stub, which runs here, and the routine is then resumed:
    // as a cutscene in the script's tick holds the AI's. What it does is the same. holds counts them)
    inline Result Run(script::ScriptHost& host, const ai_corpus::Case& c, const std::string& routine = "Orc1", bool hold = false,
                      int* holds = nullptr)
    {
        Result result{c.ram, {}};
        ai_corpus::Stubs stubs;
        stubs.log = &result.log;
        stubs.shake_frames = shake_frames;
        ai_corpus::AiRamWorld world(result.ram, stubs);
        world.hold = hold;
        stubs.b = [&](uint32_t a5) {
            const int entity = static_cast<int>(a5 / ai_corpus::SPRITE) - 1;
            const auto outcome = host.CallAi(routine, script::ScriptHost::AiEntry::RESET, world, entity);
            if (outcome.kind != script::ScriptHost::Outcome::Kind::MET)
            {
                result.log.push_back("reset failed: " + outcome.message);
            }
            stubs.OnTick(result.ram, a5);
        };
        for (int tick = 0; tick < c.ticks; ++tick)
        {
            // (CB10) A slot whose X went negative (a retuned teleport's) is the list's end: UpdateEntities
            // runs no AI there (playerstats.asm:181-182), so the case's ticks end
            if (tick > 0 && ai_corpus::ListEnds(result.ram))
            {
                break;
            }
            auto outcome = host.CallAi(routine, script::ScriptHost::AiEntry::TICK, world, 0);
            while (outcome.kind == script::ScriptHost::Outcome::Kind::HELD)
            {
                stubs.OnTick(result.ram, static_cast<uint32_t>(*std::exchange(world.held, std::nullopt) + 1) * ai_corpus::SPRITE);
                outcome = host.ResumeAi(world);
                if (holds)
                {
                    ++*holds;
                }
            }
            if (outcome.kind != script::ScriptHost::Outcome::Kind::MET)
            {
                result.log.push_back("tick failed: " + outcome.message);
            }
            ai_corpus::BetweenTicks(result.ram);
        }
        return result;
    }

    inline void AddTo(ai_corpus::Digest& digest, const Result& result)
    {
        for (const std::string& line : result.log)
        {
            digest.Add(line);
        }
        digest.Add(result.ram);
    }
}
