// engine_oracle_test: the engine's WaitForCondition evaluator (conditions/ConditionEval.h), on the
// conditions as the engine reads them from an archive (AssetSource, ConditionFiles), against each
// release's own handlers run by the 68000 oracle (m68k/ConditionOracle.h) on the oracle's generated
// states (m68k/Generators.h):
//   - for every condition id, on every state the engine can hold, the evaluator over the game's RAM
//     (OracleWorld.h) and the handler give the same answer (met or not), write the same RAM bytes
//     (flags, sprite fields, $74's memory) and queue the same sounds, in order;
//   - every conditional branch of every handler is taken and not taken on the states compared, and
//     every condition is seen met and not met;
//   - with the engine's mask of what it keeps (a game state and declared values: world::GAME_STATE,
//     MEMORY), the evaluator either gives that same answer or stops (world::Unsupported) naming
//     what it lacks; it stops exactly where the handler reads RAM the engine doesn't keep (a
//     sprite's CurrentHealth, ChestIndex or PrevAction, g_ChestOpenFlags, g_ControllerPlayback,
//     g_PlayerHurtTimer, g_PlayerAnimation), or tests the attack bits (design decision 7); and the
//     reference evaluator over the RAM with the same mask (conditions/RamWorld.h), by which the
//     scenarios' model stops, stops on the same states for the same. The conditions that stop are
//     listed.
//
//   engine_oracle_test [--quick] [--id N] ARCHIVE --rom ROM [ARCHIVE --rom ROM...]
//
// The archives and ROMs are the user's, given as arguments: not run by ctest. Exits 0 when every
// check passes.

#include "ArchiveOverlay.h"
#include "OracleWorld.h"
#include "RamWorld.h"
#include "conditions/ConditionEval.h"
#include "m68k/ConditionOracle.h"
#include "m68k/Generators.h"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

using namespace cond_oracle;

namespace
{
    int g_failures = 0;
    int g_checks = 0;

    void Expect(bool ok, const std::string& what)
    {
        ++g_checks;
        if (!ok)
        {
            ++g_failures;
            std::cout << "FAIL " << what << "\n";
        }
    }

    std::string Hex(uint32_t v)
    {
        std::ostringstream ss;
        ss << "$" << std::hex << std::uppercase << v;
        return ss.str();
    }

    // What the engine keeps (EngineWorld::Available with a game state)
    constexpr uint32_t ENGINE = world::GAME_STATE | world::MEMORY;

    // The generated state made one the engine can hold (as condition_archive_test's): SpriteUnderneath
    // $FFFF or a sprite's offset, SubX and SubY 0-15, the player never the list's end marker
    void Representable(RamState& s)
    {
        for (int n = 0; n < ram::SPRITE_SLOTS; ++n)
        {
            Body b = s.Sprite(n);
            b.SetSub(static_cast<uint8_t>(b.SubX() & 15), static_cast<uint8_t>(b.SubY() & 15));
            const uint16_t w = b.Underneath();
            if (w & 0x8000)
            {
                b.SetUnderneath(0xFFFF);
            }
            else
            {
                b.SetUnderneath(static_cast<uint16_t>(std::min<uint32_t>(w / ram::SPRITE_SIZE, ram::SPRITE_SLOTS - 1) * ram::SPRITE_SIZE));
            }
        }
        s.Player().SetU8(field::X, static_cast<uint8_t>(s.Player().X() & 0x7F));
    }

    // Whether a handler's run read RAM the engine doesn't keep
    bool ReadsMissing(const Result& r)
    {
        using Kind = RamLocation::Kind;
        for (const uint32_t address : r.reads)
        {
            const RamLocation at = Locate(address);
            switch (at.kind)
            {
            case Kind::CHEST_OPEN_FLAGS:
            case Kind::CONTROLLER_PLAYBACK:
            case Kind::PLAYER_HURT_TIMER:
            case Kind::PLAYER_ANIMATION:
                return true;
            case Kind::SPRITE:
                if (at.offset == field::CURRENT_HEALTH || at.offset == field::CURRENT_HEALTH + 1 || at.offset == field::CHEST_INDEX ||
                    at.offset == field::PREV_ACTION || at.offset == field::PREV_ACTION + 1)
                {
                    return true;
                }
                break;
            default:
                break;
            }
        }
        return false;
    }

    struct Totals
    {
        uint64_t states = 0;
        uint64_t met = 0;
        uint64_t skipped = 0;
        uint64_t stops = 0;
        int differing = 0;
        // Conditions the engine stops on some states for: id -> (states, features)
        std::map<int, std::pair<uint64_t, uint32_t>> unsupported;
        // Conditions the engine answers on some states whose code read what it doesn't keep
        std::map<int, uint64_t> answered;
    };

    void Compare(const Oracle& oracle, const cond::Compiled& compiled, const GeneratorOptions& options, Totals& totals)
    {
        const Cond::Condition& condition = *compiled.condition;
        uint64_t states = 0, met = 0, not_met = 0, skipped = 0, differences = 0, stops = 0, stop_mismatches = 0, answered_anyway = 0;
        uint32_t stop_features = 0;
        std::string first, first_stop;
        BranchCoverage coverage(oracle.Handler(condition.id));
        GenerateStates(oracle, condition.id, options, [&](Phase phase, const RamState& generated, const Result&)
        {
            RamState state = generated;
            Representable(state);
            const Result r = oracle.Run(condition.id, state);
            // The engine's evaluator with everything the RAM holds
            RamState mine = state;
            oracle_world::OracleWorld world(mine);
            cond::Outcome outcome;
            try
            {
                outcome = cond::Evaluate(condition, world, state.self_entity);
            }
            catch (const ram_world::Unrepresentable&)
            {
                ++skipped;
                return;
            }
            coverage.Add(r);
            RamState code = state;
            for (const RamWrite& w : r.writes)
            {
                if (w.by_sound_trap)
                {
                    continue;
                }
                for (int i = 0; i < w.size; ++i)
                {
                    code.ram.SetU8(w.address + static_cast<uint32_t>(i), static_cast<uint8_t>(w.new_value >> (8 * (w.size - 1 - i))));
                }
            }
            std::vector<int> sounds;
            for (const QueuedSound& s : r.sounds)
            {
                sounds.push_back(s.id);
            }
            ++states;
            (r.met ? met : not_met) += 1;
            std::string why;
            if (r.met != outcome.met)
            {
                why += std::string(" the code is ") + (r.met ? "met" : "not met") + ", the engine " + (outcome.met ? "met" : "not met") + ";";
            }
            if (sounds != world.sounds)
            {
                why += " the sounds differ (code " + std::to_string(sounds.size()) + ", engine " + std::to_string(world.sounds.size()) + ");";
            }
            if (!(code.ram == mine.ram))
            {
                int shown = 0;
                for (uint32_t a = ram::BASE; a < ram::BASE + ram::SIZE && shown < 4; ++a)
                {
                    if (code.ram.U8(a) != mine.ram.U8(a))
                    {
                        why += " " + Symbol(a) + " code " + Hex(code.ram.U8(a)) + " engine " + Hex(mine.ram.U8(a)) + ";";
                        ++shown;
                    }
                }
            }
            // And with what the engine keeps: the same, or a stop where the code reads what it lacks
            RamState kept = state;
            oracle_world::OracleWorld engine(kept, ENGINE);
            bool stopped = false;
            uint32_t this_stop = 0;
            try
            {
                const cond::Outcome o = cond::Evaluate(condition, engine, state.self_entity);
                if (o.met != outcome.met || !(kept.ram == mine.ram) || engine.sounds != world.sounds)
                {
                    why += " with the engine's mask it differs from without;";
                }
            }
            catch (const world::Unsupported& u)
            {
                stopped = true;
                ++stops;
                this_stop = u.missing;
                stop_features |= u.missing;
            }
            // A stop is where the code reads what the engine doesn't keep, or tests the attack bits
            // (in the action word, which the engine keeps: it stops on them by choice, as they are
            // never set without combat). The code may read more than decides (TA_11's tst.l reads
            // the previous action with the action): then the engine's answer, made without it, is
            // the code's (checked above), counted as answered.
            const bool missing = ReadsMissing(r);
            const bool attack = (this_stop & world::ATTACK_BITS) != 0;
            if (stopped && !missing && !attack)
            {
                ++stop_mismatches;
                if (first_stop.empty())
                {
                    first_stop = std::string(PhaseName(phase)) + " state (waiter " + std::to_string(state.self_entity) +
                                 "): the engine stops, the code reads nothing the engine doesn't keep";
                }
            }
            answered_anyway += !stopped && missing;
            // The reference evaluator over the RAM with the engine's mask (the scenarios' model's
            // stop) stops alike, for the same
            {
                RamState reference = state;
                uint32_t reference_stop = 0;
                try
                {
                    ram_world::Run(condition, reference, ENGINE);
                }
                catch (const world::Unsupported& u)
                {
                    reference_stop = u.missing;
                }
                if (reference_stop != this_stop)
                {
                    ++stop_mismatches;
                    if (first_stop.empty())
                    {
                        first_stop = std::string(PhaseName(phase)) + " state (waiter " + std::to_string(state.self_entity) +
                                     "): the engine stops for '" + world::FeatureNames(this_stop) + "', the reference for '" +
                                     world::FeatureNames(reference_stop) + "'";
                    }
                }
            }
            if (!why.empty())
            {
                ++differences;
                if (first.empty())
                {
                    first = std::string(PhaseName(phase)) + " state (waiter " + std::to_string(state.self_entity) + "):" + why;
                }
            }
        });
        totals.states += states;
        totals.met += met;
        totals.skipped += skipped;
        totals.stops += stops;
        if (stops)
        {
            totals.unsupported[condition.id] = {stops, stop_features};
        }
        if (answered_anyway)
        {
            totals.answered[condition.id] = answered_anyway;
        }
        const std::string what = oracle.Release() + " condition " + compiled.label;
        Expect(differences == 0, what + ": " + std::to_string(differences) + " of " + std::to_string(states) +
                                     " states differ from the code, the first: " + first);
        Expect(stop_mismatches == 0, what + ": " + std::to_string(stop_mismatches) + " states stop where the code doesn't need "
                                         "what the engine lacks, or unlike the reference, the first: " + first_stop);
        Expect(met > 0 && not_met > 0, what + " seen met " + std::to_string(met) + " and not met " + std::to_string(not_met) +
                                           " times: both are needed");
        std::string missing;
        for (const auto& [site, taken] : coverage.Missing())
        {
            missing += " " + Hex(site) + (taken ? " taken" : " not taken");
        }
        Expect(missing.empty(), what + ": branches never seen on the states compared:" + missing);
        totals.differing += differences != 0;
    }
}

int main(int argc, char** argv)
{
    struct Input
    {
        std::filesystem::path archive;
        std::optional<std::filesystem::path> rom;
    };
    std::vector<Input> inputs;
    std::optional<int> only;
    GeneratorOptions options;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        const auto value = [&]() -> std::string
        {
            if (i + 1 >= argc)
            {
                std::cerr << arg << " needs a value\n";
                std::exit(2);
            }
            return argv[++i];
        };
        if (arg == "--quick")
        {
            options.random_states = 200;
            options.fuzz_iterations = 2000;
            options.boundary_corpus = 4;
        }
        else if (arg == "--id")
        {
            only = std::stoi(value(), nullptr, 0);
        }
        else if (arg == "--rom")
        {
            if (inputs.empty())
            {
                std::cerr << "--rom follows the archive it was exported from\n";
                return 2;
            }
            inputs.back().rom = value();
        }
        else
        {
            inputs.push_back({arg, std::nullopt});
        }
    }
    if (inputs.empty())
    {
        std::cerr << "usage: engine_oracle_test [--quick] [--id N] ARCHIVE --rom ROM [ARCHIVE --rom ROM...]\n";
        return 2;
    }
    for (const Input& input : inputs)
    {
        const std::string name = input.archive.filename().string();
        std::cout << name << ":\n";
        if (!input.rom)
        {
            Expect(false, name + ": no --rom");
            continue;
        }
        const auto assets = ArchiveOverlay::Open(input.archive);
        const auto behaviours = assets->GetBehaviours();
        Expect(behaviours != nullptr, name + ": the behaviours don't load: " + assets->GetBehavioursError());
        if (!behaviours)
        {
            continue;
        }
        const cond::Table table(behaviours->conditions);
        const Oracle oracle(LoadRom(input.rom->string()), input.rom->stem().string());
        Totals totals;
        int compared = 0;
        for (const auto& [id, c] : behaviours->conditions.conditions)
        {
            if (only && *only != id)
            {
                continue;
            }
            Compare(oracle, *table.Find(id), options, totals);
            ++compared;
        }
        std::cout << "  " << compared << " conditions, " << totals.states << " states (" << totals.met << " met), " << totals.skipped
                  << " skipped, " << totals.differing << " conditions differing; with the engine's state, " << totals.stops
                  << " states stop, in " << totals.unsupported.size() << " conditions:\n";
        for (const auto& [id, stop] : totals.unsupported)
        {
            std::cout << "    " << table.Find(id)->label << ": " << stop.first << " states, " << world::FeatureNames(stop.second)
                      << "\n";
        }
        for (const auto& [id, count] : totals.answered)
        {
            std::cout << "    answered exactly where the code also read what the engine doesn't keep: " << table.Find(id)->label
                      << ", " << count << " states\n";
        }
    }
    std::cout << g_checks - g_failures << "/" << g_checks << " checks passed\n";
    return g_failures == 0 ? 0 : 1;
}
