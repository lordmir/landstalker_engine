// tests/conditions/m68k/Generators.h: game states for one trigger condition, made to exercise its
// handler, and the record of which of its branches they reached (ConditionOracle.h runs them).
//
// GenerateStates makes, for condition `id`, in four phases:
//   SEED      the zero state (15 entities, nothing set), each entity count 0-15, a few waiters;
//   RANDOM    every RAM byte the handler has been seen to read set at random, half the time to one
//             of its constants;
//   FUZZ      states kept because they reached a branch direction (or went round a scan's loop more
//             times), a result or a set of writes no earlier state did, mutated and kept again when
//             they reach something new: coverage-guided. The mutations: decide one of the compares
//             the kept state's run made (Result::hints: the RAM byte behind it set to the value
//             compared against, or one either side), a constant, a word constant, a bit, a random
//             byte, a mix of two kept states, the waiter, the entity count;
//   BOUNDARY  from kept states, met ones first (every term satisfied, so stepping one constant
//             past its edge shows that term deciding): for every byte the handler reads, and every
//             constant of the handler (its immediate operands, as bytes and as words, scanned by
//             Analyse), the value just below, at and just above it; and every bit of its masks
//             toggled.
// The RAM bytes a handler reads are learnt from its runs (Result::reads), so scans (the sprite
// table, the chest flags a ChestIndex picks) are followed as they reach further.
//
// BranchCoverage counts each conditional branch of the handler's own code taken and not taken;
// the test requires both for every one (the callees' are counted apart: some can only go one way
// from a given handler, the trap #0 handler's $FFFF test for one).
//
// Deterministic: a seeded xorshift, no clock. Header-only, C++20, standard library only.
#pragma once

#include "ConditionOracle.h"

#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace cond_oracle
{
    // A handler's constants, for the generators
    struct Dictionary
    {
        std::vector<uint8_t> bytes;
        std::vector<uint16_t> words;
        std::vector<uint8_t> bit_masks; // one bit each
    };

    inline Dictionary DictionaryFor(const HandlerInfo& handler)
    {
        std::set<uint8_t> bytes{0x00, 0x7F, 0x80, 0xFF};
        std::set<uint16_t> words{0x0000, 0x7F7F, 0x8000, 0xFFFF};
        std::set<uint8_t> masks;
        for (int slot = 0; slot <= ram::SPRITE_SLOTS; ++slot)
        {
            words.insert(static_cast<uint16_t>(slot * ram::SPRITE_SIZE)); // SpriteUnderneath values
        }
        for (const auto& [size, value] : handler.immediates)
        {
            if (size == 1)
            {
                bytes.insert(static_cast<uint8_t>(value));
            }
            else if (size == 2)
            {
                words.insert(static_cast<uint16_t>(value));
                bytes.insert(static_cast<uint8_t>(value >> 8));
                bytes.insert(static_cast<uint8_t>(value));
            }
            else
            {
                words.insert(static_cast<uint16_t>(value >> 16));
                words.insert(static_cast<uint16_t>(value));
            }
            if (size == 1 || size == 2)
            {
                for (int bit = 0; bit < 8 * size; ++bit)
                {
                    if (value & (1u << bit))
                    {
                        masks.insert(static_cast<uint8_t>(1u << (bit & 7)));
                    }
                }
            }
        }
        return {std::vector<uint8_t>(bytes.begin(), bytes.end()), std::vector<uint16_t>(words.begin(), words.end()),
                std::vector<uint8_t>(masks.begin(), masks.end())};
    }

    class BranchCoverage
    {
    public:
        BranchCoverage() = default;
        explicit BranchCoverage(const HandlerInfo& handler)
        {
            for (uint32_t site : handler.branch_sites)
            {
                counts[site] = {0, 0};
            }
        }
        void Add(const Result& result)
        {
            ++(result.met ? met : not_met);
            for (const BranchEvent& b : result.branches)
            {
                auto found = counts.find(b.pc);
                if (found != counts.end())
                {
                    ++found->second[b.taken ? 1 : 0];
                }
                else
                {
                    ++callee_counts[b.pc][b.taken ? 1 : 0];
                }
            }
        }
        // (site, direction) never seen: direction true = taken
        std::vector<std::pair<uint32_t, bool>> Missing() const
        {
            std::vector<std::pair<uint32_t, bool>> missing;
            for (const auto& [site, c] : counts)
            {
                if (c[0] == 0)
                {
                    missing.emplace_back(site, false);
                }
                if (c[1] == 0)
                {
                    missing.emplace_back(site, true);
                }
            }
            return missing;
        }
        size_t Sites() const
        {
            return counts.size();
        }
        size_t DirectionsSeen() const
        {
            size_t seen = 0;
            for (const auto& [site, c] : counts)
            {
                seen += (c[0] > 0) + (c[1] > 0);
            }
            return seen;
        }
        bool Complete() const
        {
            return Missing().empty() && met > 0 && not_met > 0;
        }
        void Merge(const BranchCoverage& other)
        {
            met += other.met;
            not_met += other.not_met;
            for (const auto& [site, c] : other.counts)
            {
                counts[site][0] += c[0];
                counts[site][1] += c[1];
            }
            for (const auto& [site, c] : other.callee_counts)
            {
                callee_counts[site][0] += c[0];
                callee_counts[site][1] += c[1];
            }
        }

        std::map<uint32_t, std::array<uint64_t, 2>> counts;        // own sites: [not taken, taken]
        std::map<uint32_t, std::array<uint64_t, 2>> callee_counts; // the callees' sites
        uint64_t met = 0;
        uint64_t not_met = 0;
    };

    enum class Phase
    {
        SEED,
        RANDOM,
        FUZZ,
        BOUNDARY
    };
    inline const char* PhaseName(Phase phase)
    {
        static const char* const names[] = {"seed", "random", "fuzz", "boundary"};
        return names[static_cast<int>(phase)];
    }

    struct GeneratorOptions
    {
        uint64_t seed = 0x5EED;
        int random_states = 10000;
        int fuzz_iterations = 5000;
        int boundary_corpus = 16; // kept states the boundary sweep starts from: met ones first
        size_t corpus_limit = 256;
    };

    class Rng
    {
    public:
        explicit Rng(uint64_t seed) : state(seed ? seed : 0x9E3779B97F4A7C15ull) {}
        uint64_t Next()
        {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            return state;
        }
        uint32_t Below(uint32_t n)
        {
            return n == 0 ? 0 : static_cast<uint32_t>(Next() % n);
        }
        bool Chance(uint32_t percent)
        {
            return Below(100) < percent;
        }

    private:
        uint64_t state;
    };

    using StateVisitor = std::function<void(Phase, const RamState&, const Result&)>;

    // Runs generated states of condition `id` on `oracle`, calling `visit` with each state (valid
    // only during the call) and its result
    inline void GenerateStates(const Oracle& oracle, int id, const GeneratorOptions& options, const StateVisitor& visit)
    {
        const HandlerInfo& handler = oracle.Handler(id);
        const Dictionary dict = DictionaryFor(handler);
        Rng rng(options.seed ^ (static_cast<uint64_t>(id + 1) * 0x100000001B3ull));

        const RamState base;
        RamState work = base;
        std::set<uint32_t> domain;
        for (uint32_t address : handler.ram_addresses)
        {
            domain.insert(address);
        }
        struct Entry
        {
            std::vector<std::pair<uint32_t, uint8_t>> bytes;
            int self = 0;
            std::vector<Hint> hints; // from its run
            bool met = false;
        };
        std::vector<Entry> corpus;
        // (branch, direction, how often in one run as a bucket): a state that goes one more time
        // round a scan's loop is new
        std::set<std::tuple<uint32_t, bool, int>> edges;
        std::set<std::vector<uint32_t>> write_sets;
        bool results_seen[2] = {false, false};
        std::vector<uint32_t> touched;

        auto reset = [&] {
            for (uint32_t a : touched)
            {
                work.ram.SetU8(a, base.ram.U8(a));
            }
            touched.clear();
            work.self_entity = 0;
        };
        auto set = [&](uint32_t address, uint8_t value) {
            if (address >= ram::STACK_BOTTOM - 0x100)
            {
                return; // the interpreter's stack
            }
            touched.push_back(address);
            work.ram.SetU8(address, value);
        };
        auto apply = [&](const Entry& e) {
            for (const auto& [a, v] : e.bytes)
            {
                set(a, v);
            }
            work.self_entity = e.self;
        };
        auto snapshot = [&](const Result& r) {
            Entry e;
            e.hints = r.hints;
            e.met = r.met;
            e.self = work.self_entity;
            std::set<uint32_t> addresses(touched.begin(), touched.end());
            for (uint32_t a : addresses)
            {
                if (work.ram.U8(a) != base.ram.U8(a))
                {
                    e.bytes.emplace_back(a, work.ram.U8(a));
                }
            }
            return e;
        };
        RunOptions run_options;
        run_options.hints = true;
        auto run = [&](Phase phase) {
            const Result r = oracle.Run(id, work, run_options);
            visit(phase, work, r);
            for (uint32_t a : r.reads)
            {
                domain.insert(a);
            }
            bool fresh = !results_seen[r.met ? 1 : 0];
            results_seen[r.met ? 1 : 0] = true;
            std::map<std::pair<uint32_t, bool>, int> hits;
            for (const BranchEvent& b : r.branches)
            {
                ++hits[{b.pc, b.taken}];
            }
            for (const auto& [edge, count] : hits)
            {
                const int bucket = count <= 16 ? count : count <= 32 ? 17 : 18;
                fresh |= edges.insert({edge.first, edge.second, bucket}).second;
            }
            std::vector<uint32_t> written;
            for (const RamWrite& w : r.writes)
            {
                written.push_back(w.address);
            }
            fresh |= write_sets.insert(written).second;
            if (fresh && corpus.size() < options.corpus_limit)
            {
                corpus.push_back(snapshot(r));
            }
        };
        auto random_byte = [&] {
            return rng.Chance(50) ? dict.bytes[rng.Below(static_cast<uint32_t>(dict.bytes.size()))]
                                  : static_cast<uint8_t>(rng.Next());
        };
        auto set_entity_count = [&](int count) {
            const uint32_t at = ram::PLAYER_X + static_cast<uint32_t>(count + 1) * ram::SPRITE_SIZE;
            set(at, 0xFF);
            set(at + 1, 0xFF);
        };
        auto apply_hint = [&](const Hint& h) {
            uint32_t value = 0;
            for (int i = 0; i < h.size; ++i)
            {
                value = (value << 8) | work.ram.U8(h.address + static_cast<uint32_t>(i));
            }
            value = (value & ~h.mask) | (h.value & h.mask);
            for (int i = 0; i < h.size; ++i)
            {
                set(h.address + static_cast<uint32_t>(i), static_cast<uint8_t>(value >> (8 * (h.size - 1 - i))));
            }
        };
        auto domain_at = [&](uint32_t index) {
            auto it = domain.begin();
            std::advance(it, index);
            return *it;
        };

        // SEED
        run(Phase::SEED);
        for (int count = 0; count <= 15; ++count)
        {
            reset();
            set_entity_count(count);
            run(Phase::SEED);
        }
        for (int self : {1, 2, 4, 8, 14})
        {
            reset();
            work.self_entity = self;
            run(Phase::SEED);
        }

        // RANDOM
        for (int i = 0; i < options.random_states; ++i)
        {
            reset();
            for (uint32_t a : std::vector<uint32_t>(domain.begin(), domain.end()))
            {
                set(a, rng.Chance(6) ? 0 : random_byte());
            }
            if (rng.Chance(30))
            {
                set_entity_count(static_cast<int>(rng.Below(16)));
            }
            if (rng.Chance(25))
            {
                work.self_entity = static_cast<int>(rng.Below(15));
            }
            run(Phase::RANDOM);
        }

        // FUZZ
        for (int i = 0; i < options.fuzz_iterations && !domain.empty(); ++i)
        {
            reset();
            // The newest states most often: they are the ones that reached furthest
            const size_t newest = std::min<size_t>(corpus.size(), 8);
            const Entry& parent = corpus[rng.Chance(50) ? corpus.size() - 1 - rng.Below(static_cast<uint32_t>(newest))
                                                        : rng.Below(static_cast<uint32_t>(corpus.size()))];
            apply(parent);
            const int mutations = 1 + static_cast<int>(rng.Below(4));
            for (int m = 0; m < mutations; ++m)
            {
                const uint32_t a = domain_at(rng.Below(static_cast<uint32_t>(domain.size())));
                const uint32_t kind = rng.Below(100);
                if (kind < 30 && !parent.hints.empty())
                {
                    // Decide one of the parent's compares: its last ones most often (where the run
                    // left the handler)
                    const size_t n = parent.hints.size();
                    const size_t pick = rng.Chance(60) ? n - 1 - std::min<size_t>(n - 1, rng.Below(4))
                                                       : rng.Below(static_cast<uint32_t>(n));
                    apply_hint(parent.hints[pick]);
                }
                else if (kind < 50)
                {
                    const uint8_t c = dict.bytes[rng.Below(static_cast<uint32_t>(dict.bytes.size()))];
                    set(a, static_cast<uint8_t>(c + static_cast<int>(rng.Below(3)) - 1));
                }
                else if (kind < 60)
                {
                    const uint16_t w = static_cast<uint16_t>(dict.words[rng.Below(static_cast<uint32_t>(dict.words.size()))] +
                                                             static_cast<int>(rng.Below(3)) - 1);
                    const uint32_t even = a & ~1u;
                    set(even, static_cast<uint8_t>(w >> 8));
                    set(even + 1, static_cast<uint8_t>(w));
                }
                else if (kind < 72)
                {
                    set(a, static_cast<uint8_t>(work.ram.U8(a) ^ (1u << rng.Below(8))));
                }
                else if (kind < 80)
                {
                    set(a, static_cast<uint8_t>(rng.Next()));
                }
                else if (kind < 90)
                {
                    const Entry& other = corpus[rng.Below(static_cast<uint32_t>(corpus.size()))];
                    for (const auto& [address, value] : other.bytes)
                    {
                        if (rng.Chance(50))
                        {
                            set(address, value);
                        }
                    }
                }
                else if (kind < 95)
                {
                    work.self_entity = static_cast<int>(rng.Below(15));
                }
                else
                {
                    set_entity_count(static_cast<int>(rng.Below(16)));
                }
            }
            run(Phase::FUZZ);
        }

        // BOUNDARY
        const std::vector<uint32_t> addresses(domain.begin(), domain.end());
        // Met states first (each term satisfied, so a step past one constant is seen to undo it),
        // the newest of them first; then not-met ones
        std::vector<size_t> starts;
        for (int pass = 0; pass < 2; ++pass)
        {
            for (size_t e = corpus.size(); e-- > 0 && starts.size() < static_cast<size_t>(options.boundary_corpus);)
            {
                if (corpus[e].met == (pass == 0) && (pass == 0 || starts.size() < static_cast<size_t>(options.boundary_corpus)))
                {
                    starts.push_back(e);
                }
            }
            if (pass == 0)
            {
                // Keep room for not-met states
                starts.resize(std::min(starts.size(), static_cast<size_t>(options.boundary_corpus) * 3 / 4));
            }
        }
        for (size_t e : starts)
        {
            const Entry entry = corpus[e];
            for (uint32_t a : addresses)
            {
                std::set<uint8_t> values;
                for (uint8_t c : dict.bytes)
                {
                    values.insert(static_cast<uint8_t>(c - 1));
                    values.insert(c);
                    values.insert(static_cast<uint8_t>(c + 1));
                }
                for (uint8_t v : values)
                {
                    reset();
                    apply(entry);
                    set(a, v);
                    run(Phase::BOUNDARY);
                }
                reset();
                apply(entry);
                const uint8_t original = work.ram.U8(a);
                for (uint8_t mask : dict.bit_masks)
                {
                    reset();
                    apply(entry);
                    set(a, static_cast<uint8_t>(original ^ mask));
                    run(Phase::BOUNDARY);
                }
                if ((a & 1) == 0 && domain.count(a + 1))
                {
                    std::set<uint16_t> word_values;
                    for (uint16_t w : dict.words)
                    {
                        word_values.insert(static_cast<uint16_t>(w - 1));
                        word_values.insert(w);
                        word_values.insert(static_cast<uint16_t>(w + 1));
                    }
                    for (uint16_t w : word_values)
                    {
                        reset();
                        apply(entry);
                        set(a, static_cast<uint8_t>(w >> 8));
                        set(a + 1, static_cast<uint8_t>(w));
                        run(Phase::BOUNDARY);
                    }
                }
            }
        }
        reset();
    }
} // namespace cond_oracle
