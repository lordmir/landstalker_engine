// tests/conditions/m68k/oracle_test.cpp: the WaitForCondition oracle (ConditionOracle.h) on the user's
// ROMs, given as arguments (not run by ctest):
//
//   condition_oracle_test [options] ROM...
//     --quick         fewer generated states (a smoke run)
//     --id N          only condition N (decimal, or hex as $8B / 0x8B)
//     --random N      random states per condition (default 10000)
//     --fuzz N        coverage-guided mutations per condition (default 5000)
//     --seed N        the generators' seed (default 0x5EED)
//     --report PATH   write the per-condition coverage table (Markdown) to PATH
//     --verbose       list every reachable mnemonic and each condition's coverage
//
// For each ROM:
//   1. analysis: every instruction reachable from ProcessTriggerAction's table (the 140 handlers,
//      the jump stubs and what they reach, the trap #0 handler) decodes with the interpreter, and
//      every byte of $10CFE to the dead entries' routine is the dispatch, the table, an instruction
//      or a trap's inline word. An instruction the interpreter lacks fails here, naming it;
//   2. the self-tests (SelfTests.h): results worked out by hand from the asm;
//   3. for each condition, the generated states (Generators.h): every conditional branch of its
//      handler must be seen taken and not taken, and the condition seen met and not met;
// and for every state generated on the first ROM, every other ROM must give the same result: met,
// the writes (address, size, old and new value) and the sounds.
//
// Exits 0 when every check passes.
#include "ConditionOracle.h"
#include "Generators.h"
#include "SelfTests.h"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using namespace cond_oracle;

namespace
{
    std::string ReleaseName(const std::string& path)
    {
        std::string name = path.substr(path.find_last_of("/\\") + 1);
        const std::string prefix = "landstalker_";
        if (name.rfind(prefix, 0) == 0)
        {
            name = name.substr(prefix.size());
        }
        const size_t dot = name.find('.');
        return dot == std::string::npos ? name : name.substr(0, dot);
    }

    int ParseId(const std::string& text)
    {
        if (!text.empty() && text[0] == '$')
        {
            return static_cast<int>(std::stoul(text.substr(1), nullptr, 16));
        }
        return static_cast<int>(std::stoul(text, nullptr, 0));
    }

    struct IdCoverage
    {
        size_t sites = 0;
        size_t directions = 0;
        uint64_t states = 0;
        uint64_t met = 0;
        uint64_t not_met = 0;
        size_t callee_sites = 0;
        size_t callee_directions = 0;
        std::vector<std::pair<uint32_t, bool>> missing;
        std::set<std::string> write_symbols;
        std::set<uint16_t> sounds;
    };
}

int main(int argc, char** argv)
{
    std::vector<std::string> roms;
    GeneratorOptions generator;
    int only_id = -1;
    bool verbose = false;
    std::string report_path;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        auto value = [&]() -> std::string {
            if (i + 1 >= argc)
            {
                std::cerr << arg << " needs a value\n";
                std::exit(2);
            }
            return argv[++i];
        };
        if (arg == "--quick")
        {
            generator.random_states = 200;
            generator.fuzz_iterations = 2000;
            generator.boundary_corpus = 4;
        }
        else if (arg == "--id")
        {
            only_id = ParseId(value());
        }
        else if (arg == "--random")
        {
            generator.random_states = std::stoi(value());
        }
        else if (arg == "--fuzz")
        {
            generator.fuzz_iterations = std::stoi(value());
        }
        else if (arg == "--seed")
        {
            generator.seed = std::stoull(value(), nullptr, 0);
        }
        else if (arg == "--report")
        {
            report_path = value();
        }
        else if (arg == "--verbose")
        {
            verbose = true;
        }
        else if (!arg.empty() && arg[0] == '-')
        {
            std::cerr << "unknown option " << arg << "\n";
            return 2;
        }
        else
        {
            roms.push_back(arg);
        }
    }
    if (roms.empty())
    {
        std::cerr << "usage: condition_oracle_test [--quick] [--id N] [--random N] [--fuzz N] [--seed N] [--report PATH] [--verbose] ROM...\n";
        return 2;
    }

    int failures = 0;
    const auto started = std::chrono::steady_clock::now();

    // 1. Analysis of every ROM
    std::vector<std::unique_ptr<Oracle>> oracles;
    for (const std::string& path : roms)
    {
        const std::string release = ReleaseName(path);
        try
        {
            oracles.push_back(std::make_unique<Oracle>(LoadRom(path), release));
        }
        catch (const std::exception& e)
        {
            std::cout << "FAIL " << release << ": analysis: " << e.what() << "\n";
            return 1;
        }
        const Analysis& a = oracles.back()->GetAnalysis();
        size_t sites = 0;
        for (const HandlerInfo& h : a.handlers)
        {
            sites += h.branch_sites.size();
        }
        std::cout << release << ": ProcessTriggerAction " << m68k::Hex(PROCESS_TRIGGER_ACTION, 6) << ", table "
                  << m68k::Hex(a.table, 6) << ", " << a.handlers.size() << " handlers, dead entries -> "
                  << m68k::Hex(a.dead_target, 6) << "; " << a.instruction_count << " instructions decoded ("
                  << a.mnemonics.size() << " mnemonic forms), " << sites << " handler branch sites, "
                  << a.callees.size() << " callees:";
        for (const auto& [address, count] : a.callees)
        {
            std::cout << " " << m68k::Hex(address, 6) << "(" << count << ")";
        }
        std::cout << "\n";
        if (!a.region_gaps.empty())
        {
            for (const auto& [from, to] : a.region_gaps)
            {
                std::cout << "FAIL " << release << ": bytes " << m68k::Hex(from, 6) << "-" << m68k::Hex(to - 1, 6)
                          << " of the handlers' region are no instruction the walk reached\n";
            }
            ++failures;
        }
        if (a.region_end != a.dead_target)
        {
            std::cout << "FAIL " << release << ": the handlers end at " << m68k::Hex(a.region_end, 6)
                      << ", not at the dead entries' routine " << m68k::Hex(a.dead_target, 6) << "\n";
            ++failures;
        }
        if (verbose)
        {
            for (const auto& [mnemonic, count] : a.mnemonics)
            {
                std::cout << "    " << std::left << std::setw(10) << mnemonic << std::right << count << "\n";
            }
        }
    }

    // 2. Self-tests
    for (const auto& oracle : oracles)
    {
        SelfTest test(*oracle, std::cout);
        test.All();
        std::cout << oracle->Release() << ": self-test " << (test.checks - test.failures) << "/" << test.checks
                  << " checks pass\n";
        failures += test.failures;
    }

    // 3. Generated states: coverage per ROM; the first ROM's states on every other ROM
    std::map<int, IdCoverage> first_coverage;
    for (size_t r = 0; r < oracles.size(); ++r)
    {
        const Oracle& oracle = *oracles[r];
        uint64_t states = 0, compared = 0, mismatches = 0, errors = 0, unmapped = 0;
        int complete = 0, considered = 0;
        for (int id = 0; id < CONDITION_COUNT; ++id)
        {
            if (only_id >= 0 && id != only_id)
            {
                continue;
            }
            ++considered;
            BranchCoverage coverage(oracle.Handler(id));
            IdCoverage summary;
            try
            {
                GenerateStates(oracle, id, generator, [&](Phase phase, const RamState& state, const Result& result) {
                    coverage.Add(result);
                    ++states;
                    ++summary.states;
                    for (const RamWrite& w : result.writes)
                    {
                        summary.write_symbols.insert(Symbol(w.address));
                        for (int i = 0; i < w.size; ++i)
                        {
                            const uint32_t address = w.address + static_cast<uint32_t>(i);
                            if (Locate(address).kind == RamLocation::Kind::OTHER && ++unmapped <= 10)
                            {
                                std::cout << "FAIL " << oracle.Release() << ": " << IdName(id) << " writes "
                                          << Symbol(address) << ", which the RAM model doesn't map\n";
                            }
                        }
                    }
                    for (uint32_t address : result.reads)
                    {
                        if (Locate(address).kind == RamLocation::Kind::OTHER && ++unmapped <= 10)
                        {
                            std::cout << "FAIL " << oracle.Release() << ": " << IdName(id) << " reads "
                                      << Symbol(address) << ", which the RAM model doesn't map\n";
                        }
                    }
                    for (const QueuedSound& s : result.sounds)
                    {
                        summary.sounds.insert(s.id);
                    }
                    if (r != 0)
                    {
                        return;
                    }
                    for (size_t o = 1; o < oracles.size(); ++o)
                    {
                        ++compared;
                        Result other;
                        try
                        {
                            // Other garbage in the registers the caller leaves unset, too
                            RunOptions options;
                            options.register_fill = 0x5A5A0000u ^ static_cast<uint32_t>(o * 0x01230123u);
                            other = oracles[o]->Run(id, state, options);
                        }
                        catch (const std::exception& e)
                        {
                            if (++errors <= 10)
                            {
                                std::cout << "FAIL " << oracles[o]->Release() << ": " << IdName(id) << " ("
                                          << PhaseName(phase) << " state): " << e.what() << "\n";
                            }
                            continue;
                        }
                        if (!other.SameEffects(result))
                        {
                            if (++mismatches <= 10)
                            {
                                std::cout << "FAIL " << oracles[o]->Release() << " differs from " << oracle.Release()
                                          << " (" << PhaseName(phase) << " state): " << other.Describe() << " / "
                                          << result.Describe() << "\n";
                            }
                        }
                    }
                });
            }
            catch (const std::exception& e)
            {
                std::cout << "FAIL " << oracle.Release() << ": " << IdName(id) << ": " << e.what() << "\n";
                ++errors;
                continue;
            }
            summary.sites = coverage.Sites();
            summary.directions = coverage.DirectionsSeen();
            summary.met = coverage.met;
            summary.not_met = coverage.not_met;
            summary.missing = coverage.Missing();
            summary.callee_sites = coverage.callee_counts.size();
            for (const auto& [site, c] : coverage.callee_counts)
            {
                summary.callee_directions += (c[0] > 0) + (c[1] > 0);
            }
            if (coverage.Complete())
            {
                ++complete;
            }
            else
            {
                std::cout << "FAIL " << oracle.Release() << ": " << IdName(id) << " coverage:";
                if (coverage.met == 0)
                {
                    std::cout << " never met;";
                }
                if (coverage.not_met == 0)
                {
                    std::cout << " never not met;";
                }
                for (const auto& [site, taken] : summary.missing)
                {
                    std::cout << " " << m68k::Hex(site, 6) << " (" << m68k::Disassemble(oracle.InstructionAt(site))
                              << ") never " << (taken ? "taken" : "not taken") << ";";
                }
                std::cout << "\n";
                ++failures;
            }
            if (verbose)
            {
                std::cout << "  " << oracle.Release() << " " << IdName(id) << ": " << summary.states << " states, "
                          << summary.directions << "/" << 2 * summary.sites << " branch directions, met "
                          << summary.met << ", not met " << summary.not_met << "\n";
            }
            if (r == 0)
            {
                first_coverage[id] = summary;
            }
        }
        failures += static_cast<int>(mismatches + errors + unmapped);
        std::cout << oracle.Release() << ": " << complete << "/" << considered
                  << " conditions with every branch direction and both results seen, " << states << " states";
        if (r == 0 && oracles.size() > 1)
        {
            std::cout << "; " << compared << " runs on the other " << oracles.size() - 1 << " releases, " << mismatches
                      << " differing, " << errors << " errors";
        }
        std::cout << "\n";
    }

    if (!report_path.empty() && !oracles.empty())
    {
        std::ofstream report(report_path);
        const Oracle& oracle = *oracles.front();
        report << "| id | entry | instructions | branch sites | directions seen | states | met | not met | callee branch "
                  "directions | writes | sounds |\n|---|---|---|---|---|---|---|---|---|---|---|\n";
        for (const auto& [id, c] : first_coverage)
        {
            const HandlerInfo& h = oracle.Handler(id);
            report << "| " << m68k::Hex(static_cast<uint32_t>(id), 2) << " | " << m68k::Hex(h.entry, 6) << " | "
                   << h.code.size() << " | " << c.sites << " | " << c.directions << "/" << 2 * c.sites << " | "
                   << c.states << " | " << c.met << " | " << c.not_met << " | " << c.callee_directions << "/"
                   << 2 * c.callee_sites << " | ";
            bool first = true;
            for (const std::string& s : c.write_symbols)
            {
                report << (first ? "" : ", ") << s;
                first = false;
            }
            report << " | ";
            first = true;
            for (uint16_t s : c.sounds)
            {
                report << (first ? "" : ", ") << m68k::Hex(s, 2);
                first = false;
            }
            report << " |\n";
        }
    }

    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    std::cout << (failures == 0 ? "PASS" : "FAIL") << ": " << failures << " failures (" << std::fixed
              << std::setprecision(1) << seconds << " s)\n";
    return failures == 0 ? 0 : 1;
}
