// tests/combat/AiOracle.cpp: the enemy AI (CB6) against each release's own code. The release's AI
// bank runs on the 68000 interpreter (combat/AiRom.h: DispatchEnemyAI with d1 = 0, RunEnemyAI_B for
// the behaviour command $2B) over an AiRam (combat/AiCorpus.h), and the engine's Lua bodies (the
// archive's entities/enemy_ai/, as the engine reads them) through script::ScriptHost::CallAi over the
// same RAM (combat/AiEngine.h); OnTick and LoadSpriteBehaviour are the same stubs on both sides
// (they draw, move, turn, set the airborne bits and run $2B now and then), and every run must leave
// the same log of stub calls (each with the RAM's hash then) and the same RAM:
// - random states (every facing, ring, AIState, the hurt bit, the airborne bits, the hurt timer) and
//   runs of up to 40 ticks;
// - every AIState with every AnimPhase (the club's count and its wrap);
// - aimed g_RNG: each roll's draw at its bound and either side of it;
// - re-tuned values: random ones in each value's range, and each value at its least and its most,
//   the ROM's code patched by liblandstalker's EncodeRom, the engine's bodies given them as P;
// - the register scramble: the registers the entries find besides the dispatch's, at random;
// - each archive's Lua body against a fresh host for each case (the bodies keep no state);
// - the quick corpus's digest (tests/lua/AiKit.cpp's golden: ctest's and the web's) from the ROM;
// - the cost of the engine's ticks.
//
// Usage: ai_oracle_test [--quick] [--cases N] ARCHIVE.zip ROM.bin [ARCHIVE.zip ROM.bin]...
#include "AiEngine.h"
#include "AiRom.h"

#include "AssetSource.h"
#include "conditions/m68k/ConditionOracle.h"

#include <landstalker/enemy_ai/EnemyAi.h>
#include <landstalker/main/Rom.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    int failures = 0;
    uint64_t checks = 0;
    std::string current;

    void Check(bool ok, const std::string& what)
    {
        ++checks;
        if (!ok)
        {
            ++failures;
            if (failures < 40)
            {
                std::printf("FAIL %s: %s\n", current.c_str(), what.c_str());
            }
        }
    }

    // The quick corpus and its seed, as tests/lua/AiKit.cpp runs it
    constexpr uint32_t QUICK_SEED = 0xC0B6;
    constexpr int QUICK_CASES = 3000;

    // The ROM's side of a case
    class RomMemory : public ai_rom::Memory
    {
    public:
        RomMemory(ai_corpus::AiRam& ram, ai_corpus::Stubs& stubs) : ram(ram), stubs(stubs) {}
        uint8_t& Sprite(uint32_t offset) override
        {
            if (offset >= ram.spr.size())
            {
                throw std::runtime_error("the AI reaches sprite byte " + std::to_string(offset));
            }
            return ram.spr[offset];
        }
        uint16_t& Rng() override { return ram.rng; }
        uint8_t& HurtTimer() override { return ram.hurt; }
        uint8_t& PendingHit() override { return ram.pending; }
        void OnTick(uint32_t a5) override { stubs.OnTick(ram, a5); }
        void LoadBehaviour(uint32_t a5) override { stubs.LoadBehaviour(ram, a5); }

    private:
        ai_corpus::AiRam& ram;
        ai_corpus::Stubs& stubs;
    };

    uint64_t rom_steps = 0; // the 68000's instructions in the A routines' runs (RunRom's)

    ai_engine::Result RunRom(ai_rom::Runner& runner, const ai_corpus::Case& c)
    {
        ai_engine::Result result{c.ram, {}};
        ai_corpus::Stubs stubs;
        stubs.log = &result.log;
        RomMemory memory(result.ram, stubs);
        stubs.b = [&](uint32_t a5) { runner.RunB(memory, a5); };
        for (int tick = 0; tick < c.ticks; ++tick)
        {
            if (tick > 0 && ai_corpus::ListEnds(result.ram)) // (CB10) as ai_engine::Run
            {
                break;
            }
            runner.RunA(memory, ai_corpus::SPRITE);
            rom_steps += runner.Steps();
            ai_corpus::BetweenTicks(result.ram);
        }
        return result;
    }

    std::string Show(const ai_engine::Result& result)
    {
        std::string text;
        for (const std::string& line : result.log)
        {
            text += "\n      " + line;
        }
        char tail[160];
        std::snprintf(tail, sizeof(tail), "\n      ram %08X rng %04X pending %02X state %02X phase %02X action %04X",
                      result.ram.Hash(), result.ram.rng, result.ram.pending, result.ram.spr[ai_corpus::SPRITE + ai_corpus::off::AI_STATE],
                      result.ram.spr[ai_corpus::SPRITE + ai_corpus::off::ANIM_PHASE], result.ram.W(ai_corpus::SPRITE + ai_corpus::off::QUEUED));
        return text + tail;
    }

    // What the ROM's runs reached (each must, for the comparison to mean something): a hit on the
    // player, each behaviour the routines load, the swing's count, the behaviour command $2B, and
    // each state a run leaves
    struct Coverage
    {
        uint64_t hits = 0, swings = 0, b_runs = 0;
        std::map<uint16_t, uint64_t> loads;
        std::map<uint8_t, uint64_t> states;
    } coverage;

    void Cover(const ai_corpus::Case& c, const ai_engine::Result& rom)
    {
        coverage.hits += rom.ram.pending != 0 && c.ram.pending == 0;
        const uint8_t phase = rom.ram.spr[ai_corpus::SPRITE + ai_corpus::off::ANIM_PHASE];
        coverage.swings += phase != c.ram.spr[ai_corpus::SPRITE + ai_corpus::off::ANIM_PHASE];
        for (const std::string& line : rom.log)
        {
            if (line.rfind("load ", 0) == 0)
            {
                ++coverage.loads[static_cast<uint16_t>(std::stoi(line.substr(7)))];
            }
        }
        const int ticks = static_cast<int>(std::count_if(rom.log.begin(), rom.log.end(), [](const std::string& l) { return l.rfind("tick", 0) == 0; }));
        coverage.b_runs += ticks > c.ticks + 1;
        ++coverage.states[rom.ram.spr[ai_corpus::SPRITE + ai_corpus::off::AI_STATE]];
    }

    // Both sides on c: the same log and RAM
    void Compare(ai_rom::Runner& runner, script::ScriptHost& host, const ai_corpus::Case& c, const std::string& what)
    {
        ai_engine::Result rom;
        try
        {
            rom = RunRom(runner, c);
        }
        catch (const std::exception& e)
        {
            Check(false, what + ": the ROM's run: " + e.what());
            return;
        }
        Cover(c, rom);
        const ai_engine::Result engine = ai_engine::Run(host, c);
        const bool same = rom.log == engine.log && rom.ram == engine.ram;
        Check(same, what + ":\n    ROM:" + Show(rom) + "\n    engine:" + Show(engine));
    }

    // The values of module re-tuned: random ones in each value's range, or one value (index) at its
    // least (low) or its most
    ai_engine::Params Retune(const std::string& module, std::mt19937& rng, int index = -1, bool low = false)
    {
        ai_engine::Params params;
        const std::vector<Landstalker::EnemyAi::Value> schema = Landstalker::EnemyAi::Schema(module);
        const ai_engine::Params stock = ai_corpus::StockParams(module);
        for (std::size_t i = 0; i < schema.size(); ++i)
        {
            const Landstalker::EnemyAi::Value& value = schema[i];
            int64_t v = stock[i].second;
            if (index < 0)
            {
                // Mostly near the stock value (the rings stay rings), now and then anywhere
                const int64_t span = value.max - value.min;
                if (rng() % 4 == 0)
                {
                    v = value.min + static_cast<int64_t>(rng() % static_cast<uint64_t>(span + 1));
                }
                else
                {
                    v = std::clamp<int64_t>(v + static_cast<int64_t>(rng() % 33) - 16, value.min, value.max);
                }
            }
            else if (static_cast<int>(i) == index)
            {
                v = low ? value.min : value.max;
            }
            params.emplace_back(value.name, v);
        }
        return params;
    }

    // The ROM with module's values patched in (liblandstalker's write-back)
    std::vector<uint8_t> Patched(const std::vector<uint8_t>& rom, const std::string& module, const ai_engine::Params& params)
    {
        std::vector<uint8_t> bytes = rom;
        const Landstalker::Rom lib_rom(rom);
        for (const auto& [address, data] : Landstalker::EnemyAi::EncodeRom(lib_rom, module, params))
        {
            std::copy(data.begin(), data.end(), bytes.begin() + address);
        }
        return bytes;
    }

    void RunRelease(const std::string& archive, const std::string& rom_path, int cases, bool quick)
    {
        current = rom_path;
        const auto assets = OpenAssetSource(archive);
        const auto scripts = assets->GetScripts();
        if (!scripts || scripts->ai_bodies.empty())
        {
            Check(false, archive + " has no enemy AI bodies: " + (scripts ? scripts->ai_error : std::string("no Lua")));
            return;
        }
        const std::vector<uint8_t> rom = cond_oracle::LoadRom(rom_path);
        ai_rom::Runner runner(rom);
        const auto log = [](const std::string& message) { std::printf("  host: %s\n", message.c_str()); };
        // The archive's bodies, as the engine reads them
        script::ScriptHost host(scripts, log);
        Check(host.HasAi("Orc1") && host.IsStockAi("Orc1"), "the archive's Orc1 is stock");
        // Its values are the ROM's (liblandstalker's read)
        {
            const Landstalker::Rom lib_rom(rom);
            for (const auto& body : scripts->ai_bodies)
            {
                Check(body.params == Landstalker::EnemyAi::ReadRom(lib_rom, body.name), body.name + "'s values are the ROM's");
                Check(body.params == ai_corpus::StockParams(body.name), body.name + "'s values are the stock ones");
            }
        }
        const uint64_t before = checks;
        const int failed_before = failures;

        // The quick corpus's digest from the ROM (tests/lua/AiKit.cpp's GOLDEN)
        {
            ai_corpus::Digest digest;
            for (const ai_corpus::Case& c : ai_corpus::QuickCorpus(QUICK_SEED, QUICK_CASES))
            {
                ai_engine::AddTo(digest, RunRom(runner, c));
            }
            std::printf("  quick corpus digest (ROM): %016llX\n", static_cast<unsigned long long>(digest.value));
        }

        std::mt19937 rng(0xA1 + static_cast<uint32_t>(rom.size()));
        // Random states and runs, the register scramble now and then
        for (int i = 0; i < cases; ++i)
        {
            const auto& states = ai_corpus::States();
            ai_corpus::Case c = ai_corpus::RandomCase(rng, states[rng() % states.size()]);
            const bool scramble = i % 3 == 0;
            for (int r = 0; r < 8; ++r)
            {
                runner.d_in[static_cast<std::size_t>(r)] = scramble ? static_cast<uint32_t>(rng()) : 0;
                runner.a_in[static_cast<std::size_t>(r)] = scramble ? static_cast<uint32_t>(rng()) : 0;
            }
            Compare(runner, host, c, "random case " + std::to_string(i));
        }
        runner.d_in = {};
        runner.a_in = {};
        // Every AIState with every AnimPhase, the hurt bit set and clear
        for (const uint8_t state : ai_corpus::States())
        {
            for (int phase = 0; phase < 256; phase += quick ? 15 : 1)
            {
                ai_corpus::Case c = ai_corpus::RandomCase(rng, state, phase);
                c.ram.spr[ai_corpus::SPRITE + ai_corpus::off::INTERACT] &= 0xFD;
                Compare(runner, host, c, "state " + std::to_string(state) + " phase " + std::to_string(phase));
                c.ram.spr[ai_corpus::SPRITE + ai_corpus::off::INTERACT] |= 0x02;
                Compare(runner, host, c, "state " + std::to_string(state) + " phase " + std::to_string(phase) + " hurt");
            }
        }
        // Aimed g_RNG: each roll's bound and either side (pounce and retreat 12, standoff 18 of 1000;
        // the swing's split 50 of 100), and every seed of the first draw in quick steps
        for (const auto& [range, target] : std::vector<std::pair<uint16_t, uint16_t>>{
                 {1000, 11}, {1000, 12}, {1000, 13}, {1000, 17}, {1000, 18}, {1000, 19}, {100, 49}, {100, 50}})
        {
            const std::vector<uint16_t> seeds = ai_corpus::AimedSeeds(range, target);
            for (int i = 0; i < (quick ? 40 : 400) && !seeds.empty(); ++i)
            {
                ai_corpus::Case c = ai_corpus::RandomCase(rng, 0x10);
                c.ram.hurt = 0;
                c.ram.rng = seeds[rng() % seeds.size()];
                Compare(runner, host, c, "aimed " + std::to_string(target) + "/" + std::to_string(range));
            }
        }
        for (uint32_t seed = 0; seed < 0x10000; seed += quick ? 997 : 7)
        {
            ai_corpus::Case c = ai_corpus::RandomCase(rng, 0x10);
            c.ram.hurt = 0;
            c.ram.rng = static_cast<uint16_t>(seed);
            Compare(runner, host, c, "seed " + std::to_string(seed));
        }
        // The bodies keep no state: each case on a fresh host gives what the long-lived one gave
        for (int i = 0; i < (quick ? 50 : 500); ++i)
        {
            const ai_corpus::Case c = ai_corpus::RandomCase(rng, ai_corpus::States()[rng() % ai_corpus::States().size()]);
            const ai_engine::Result kept = ai_engine::Run(host, c);
            script::ScriptHost fresh(scripts, log);
            const ai_engine::Result made = ai_engine::Run(fresh, c);
            Check(kept.log == made.log && kept.ram == made.ram, "fresh host, case " + std::to_string(i));
        }
        // Re-tuned values: random sets, and each value at its least and its most
        std::vector<std::pair<std::string, ai_engine::Params>> tunings;
        for (int i = 0; i < (quick ? 6 : 60); ++i)
        {
            tunings.emplace_back("random tuning " + std::to_string(i), Retune("Orc1", rng));
        }
        const std::vector<Landstalker::EnemyAi::Value> schema = Landstalker::EnemyAi::Schema("Orc1");
        for (std::size_t v = 0; v < schema.size(); ++v)
        {
            tunings.emplace_back(schema[v].name + " least", Retune("Orc1", rng, static_cast<int>(v), true));
            tunings.emplace_back(schema[v].name + " most", Retune("Orc1", rng, static_cast<int>(v), false));
        }
        for (const auto& [name, params] : tunings)
        {
            const std::vector<uint8_t> patched = Patched(rom, "Orc1", params);
            ai_rom::Runner tuned_runner(patched);
            script::ScriptHost tuned_host(ai_engine::MakeLibrary({{"Orc1", params}}), log);
            for (int i = 0; i < (quick ? 30 : 300); ++i)
            {
                const ai_corpus::Case c = ai_corpus::RandomCase(rng, ai_corpus::States()[rng() % ai_corpus::States().size()]);
                Compare(tuned_runner, tuned_host, c, name + " case " + std::to_string(i));
            }
        }
        // ai_common re-tuned (the chase's behaviour), with Orc1 stock
        for (int i = 0; i < 4; ++i)
        {
            const ai_engine::Params params = Retune("ai_common", rng, i % 2, i >= 2);
            const std::vector<uint8_t> patched = Patched(rom, "ai_common", params);
            ai_rom::Runner tuned_runner(patched);
            script::ScriptHost tuned_host(ai_engine::MakeLibrary({{"ai_common", params}}), log);
            for (int k = 0; k < (quick ? 50 : 500); ++k)
            {
                const ai_corpus::Case c = ai_corpus::RandomCase(rng, ai_corpus::States()[rng() % ai_corpus::States().size()]);
                Compare(tuned_runner, tuned_host, c, "ai_common tuning " + std::to_string(i));
            }
        }
        // The cost: the engine's ticks over the quick corpus (each a CallAi, its stubs included)
        {
            const auto corpus = ai_corpus::QuickCorpus(QUICK_SEED, QUICK_CASES);
            int ticks = 0;
            for (const ai_corpus::Case& c : corpus)
            {
                ticks += c.ticks;
            }
            const auto start = std::chrono::steady_clock::now();
            for (const ai_corpus::Case& c : corpus)
            {
                ai_engine::Run(host, c);
            }
            const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count();
            rom_steps = 0;
            for (const ai_corpus::Case& c : corpus)
            {
                RunRom(runner, c);
            }
            std::printf("  engine: %d ticks, %.0f ns a tick (the game's code: %.1f 68000 instructions a tick, the stubs' callbacks "
                        "inside)\n",
                        ticks, ns / ticks, static_cast<double>(rom_steps) / ticks);
        }
        {
            std::string loads, states;
            for (const auto& [index, n] : coverage.loads)
            {
                loads += " " + std::to_string(index) + ":" + std::to_string(n);
            }
            for (const auto& [state, n] : coverage.states)
            {
                char text[32];
                std::snprintf(text, sizeof(text), " %02X:%llu", state, static_cast<unsigned long long>(n));
                states += text;
            }
            std::printf("  reached: %llu hits, %llu AnimPhase changes, %llu runs with $2B; loads%s; states left%s\n",
                        static_cast<unsigned long long>(coverage.hits), static_cast<unsigned long long>(coverage.swings),
                        static_cast<unsigned long long>(coverage.b_runs), loads.c_str(), states.c_str());
            // The stock routines' every branch: a hit, the swing, $2B, the chase (6), the pounce (14),
            // the standoff (7), the retreat (8), the hop (9), the stand (0), idle, chase and swing states
            Check(coverage.hits > 0 && coverage.swings > 0 && coverage.b_runs > 0, "the runs reach a hit, the swing and $2B");
            for (const uint16_t index : {0, 6, 7, 8, 9, 14})
            {
                Check(coverage.loads[index] > 0, "the runs load behaviour " + std::to_string(index));
            }
            for (const uint8_t state : {0x00, 0x10, 0x20, 0x21, 0x22, 0x23, 0x24})
            {
                Check(coverage.states[state] > 0, "a run leaves state " + std::to_string(state));
            }
        }
        coverage = {};
        std::printf("%s: %llu checks, %d failed\n", rom_path.c_str(), static_cast<unsigned long long>(checks - before),
                    failures - failed_before);
    }
}

int main(int argc, char** argv)
{
    int cases = 200000;
    bool quick = false;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--cases" && i + 1 < argc)
        {
            cases = std::stoi(argv[++i]);
        }
        else if (arg == "--quick")
        {
            quick = true;
        }
        else
        {
            args.push_back(arg);
        }
    }
    if (quick && cases == 200000)
    {
        cases = 5000;
    }
    if (args.empty() || args.size() % 2 != 0)
    {
        std::printf("usage: ai_oracle_test [--quick] [--cases N] ARCHIVE.zip ROM.bin [ARCHIVE.zip ROM.bin]...\n");
        return 2;
    }
    for (std::size_t i = 0; i < args.size(); i += 2)
    {
        try
        {
            RunRelease(args[i], args[i + 1], cases, quick);
        }
        catch (const std::exception& e)
        {
            current = args[i + 1];
            Check(false, std::string("stopped: ") + e.what());
        }
    }
    std::printf("ai_oracle_test: %llu checks, %d failed\n", static_cast<unsigned long long>(checks), failures);
    return failures == 0 ? 0 : 1;
}
