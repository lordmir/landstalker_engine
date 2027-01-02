// ai_kit_test: the enemy AI's Lua kit (CB6: src/script/AiApi.cpp, ScriptHost::CallAi) on an AiRam
// world (tests/combat/AiCorpus.h), liblandstalker's canonical bodies with the stock values. Needs no
// ROM or archive; built for the web too (run_wasm_golden.sh), its golden the same there.
// - the golden: the quick corpus (3000 cases, the AI oracle's) run on the canonical bodies gives the
//   digest each release's own code gives on the 68000 (ai_oracle_test prints it: the same for all six
//   ROMs): the stock bodies are the game's, natively and on the web;
// - the bodies keep no state: each case on a fresh host gives what one long-lived host gives;
// - ai.define: only as a module or body loads; a body defines its own name; a module can't take a
//   stock name, nor one defined already; the name's pattern; tick a function, reset one or nil;
// - ai.stock: liblandstalker's canonical routine whatever the archive's body is; a mod's routine
//   built on it runs as the stock one does;
// - P: read-only, a missing value raises naming the file;
// - integers: the kit's arguments 0-65535 whole numbers, the fields' writes in their ranges;
// - an edited body runs as mod Lua, logged once, under limits.ai; an edited ai_common makes every
//   body that uses it a mod's; a body that doesn't define its routine, or fails to load, has none;
// - a failure rolls the call's writes back; nesting past MAX_AI_DEPTH is refused;
// - the stock budget: a stock body runs whatever limits.ai and the frame's total are;
// - the stock environment: a mod that sets the globals the bodies name (ai, player, the libraries),
//   writes ai.random, ai.common or ai.stock's tables leaves the stock AI's digest, stock, with no
//   failure; debug's getupvalue, setupvalue, upvaluejoin, getlocal and setlocal refuse its
//   functions and frames;
// - ai.define from a module that a call requires mid-session is refused, at the start it isn't;
// - a tick its on_tick holds (a cutscene in the script's tick: HELD, then ResumeAi): every stock
//   routine does over the corpus what it does unheld; a mod's can't leave its tick half done:
//   coroutine.yield raises in it (and coroutine.running, isyieldable say the main thread), an on_tick
//   it can't wait in (its own coroutine's, table.sort's, reset's) isn't held, its budget is one for all its
//   parts, a failure after the hold undoes what came after it only, and a tick never resumed is let
//   go at the next one.
// Exits 1 if a check fails.
#include "../collision/Check.h"
#include "../combat/AiEngine.h"

#include "script/ScriptHost.h"
#include "script/ScriptLibrary.h"

#include <algorithm>
#include <chrono>
#include <functional>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

// The quick corpus's digest from each release's own code (ai_oracle_test: "quick corpus digest (ROM)")
extern const char* const GOLDEN;

namespace
{
    using script::ScriptHost;
    using Kind = ScriptHost::Outcome::Kind;

    std::vector<std::string> logs;
    ScriptHost::Log Logger()
    {
        return [](const std::string& message) { logs.push_back(message); };
    }
    std::size_t CountLogs(const std::string& part)
    {
        std::size_t n = 0;
        for (const std::string& message : logs)
        {
            n += message.find(part) != std::string::npos;
        }
        return n;
    }
    bool Has(const std::string& text, const std::string& part)
    {
        return text.find(part) != std::string::npos;
    }

    std::string Hex(uint64_t value)
    {
        char text[24];
        std::snprintf(text, sizeof(text), "%016llX", static_cast<unsigned long long>(value));
        return text;
    }

    void CheckGolden()
    {
        logs.clear();
        ScriptHost host(ai_engine::MakeLibrary(), Logger());
        CHECK(host.HasAi("Orc1") && host.IsStockAi("Orc1"));
        ai_corpus::Digest digest;
        int ticks = 0;
        const auto start = std::chrono::steady_clock::now();
        const auto corpus = ai_corpus::QuickCorpus(0xC0B6, 3000);
        for (const ai_corpus::Case& c : corpus)
        {
            ai_engine::AddTo(digest, ai_engine::Run(host, c));
            ticks += c.ticks;
        }
        const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count();
        const std::string golden = Hex(digest.value);
        std::printf("Enemy AI golden: %s (%d ticks, %.0f ns a tick)\n", golden.c_str(), ticks, ns / ticks);
        CHECK_MSG(golden == GOLDEN, "the quick corpus's digest " + golden + ", the ROMs' " + GOLDEN);
        CHECK(logs.empty());
    }

    // The bodies keep no state: a fresh host for each case gives the long-lived host's results
    void CheckStateless()
    {
        ScriptHost kept(ai_engine::MakeLibrary(), Logger());
        const auto library = ai_engine::MakeLibrary();
        const auto corpus = ai_corpus::QuickCorpus(0x5EED, 200);
        for (const ai_corpus::Case& c : corpus)
        {
            const ai_engine::Result a = ai_engine::Run(kept, c);
            ScriptHost fresh(library, Logger());
            const ai_engine::Result b = ai_engine::Run(fresh, c);
            CHECK(a.log == b.log && a.ram == b.ram);
        }
    }

    // A library with the bodies and a mod's module
    std::shared_ptr<script::ScriptLibrary> WithModule(const std::string& text, script::Limit ai = 100000)
    {
        auto library = ai_engine::MakeLibrary();
        library->modules = {{"mod", "lua/mod.lua", text}};
        library->limits.ai = ai;
        return library;
    }

    // One tick of routine on a case's RAM
    ScriptHost::Outcome Tick(ScriptHost& host, ai_corpus::AiRam& ram, const std::string& routine,
                             ScriptHost::AiEntry entry = ScriptHost::AiEntry::TICK)
    {
        ai_corpus::Stubs stubs;
        ai_corpus::AiRamWorld world(ram, stubs);
        return host.CallAi(routine, entry, world, 0);
    }

    void CheckDefine()
    {
        // A module's routine: defined at its top level; built on ai.stock, it runs as Orc1 does
        logs.clear();
        {
            ScriptHost host(WithModule("local orc = ai.stock('Orc1')\n"
                                       "ai.define('Brute', {tick = function(e) orc.tick(e) end, reset = orc.reset})\n"
                                       "return {}\n"),
                            Logger());
            CHECK(host.HasAi("Brute") && !host.IsStockAi("Brute"));
            const auto corpus = ai_corpus::QuickCorpus(0xB207E, 300);
            for (const ai_corpus::Case& c : corpus)
            {
                const ai_engine::Result a = ai_engine::Run(host, c, "Orc1");
                const ai_engine::Result b = ai_engine::Run(host, c, "Brute");
                CHECK(a.log == b.log && a.ram == b.ram);
            }
            CHECK(logs.empty());
        }
        // The refusals: each module's top level fails, logged with the message
        const std::vector<std::pair<std::string, std::string>> refused = {
            {"ai.define('Orc1', {tick = function() end})", "Orc1 is a stock routine: edit entities/enemy_ai/Orc1.lua"},
            {"ai.define('A', {tick = function() end})\nai.define('A', {tick = function() end})", "it is defined already"},
            {"ai.define('1x', {tick = function() end})", "isn't a routine name"},
            {"ai.define('B', {tick = 3})", "its tick must be a function"},
            {"ai.define('B', {tick = function() end, reset = 3})", "its reset must be a function or nil"},
            {"ai.stock('Nobody')", "no stock routine 'Nobody'"},
        };
        for (const auto& [text, message] : refused)
        {
            logs.clear();
            ScriptHost host(WithModule(text + "\nreturn {}\n"), Logger());
            CHECK_MSG(CountLogs(message) == 1, text + ": " + (logs.empty() ? std::string("no log") : logs.back()));
        }
        // ai.define in a call (not a top level)
        logs.clear();
        {
            ScriptHost host(WithModule("ai.define('Late', {tick = function(e) ai.define('Later', {tick = function() end}) end})\n"
                                       "return {}\n"),
                            Logger());
            ai_corpus::AiRam ram;
            const auto outcome = Tick(host, ram, "Late");
            CHECK(outcome.kind == Kind::FAULT);
            CHECK_MSG(Has(outcome.message, "ai.define runs as a module loads"), outcome.message);
            CHECK(!host.HasAi("Later"));
        }
        // A body defines its own routine (an edited Orc1 defining another name: it has none)
        logs.clear();
        {
            ScriptHost host(ai_engine::MakeLibrary({}, {{"Orc1", "return ai.define('Orc2', {tick = function() end})\n"}}), Logger());
            CHECK(!host.HasAi("Orc1"));
            CHECK_EQ(CountLogs("a body defines its own routine"), 1u);
        }
        logs.clear();
        {
            ScriptHost host(ai_engine::MakeLibrary({}, {{"Orc1", "return {}\n"}}), Logger());
            CHECK(!host.HasAi("Orc1"));
            CHECK_EQ(CountLogs("doesn't define its routine"), 1u);
        }
    }

    // An edited body: a mod's, logged once naming the file, under limits.ai; ai.stock still the
    // canonical one; an edited ai_common makes Orc1 a mod's too
    void CheckEdited()
    {
        logs.clear();
        const std::string edited = ai_engine::MakeLibrary()->ai_bodies[1].canonical + "\n-- a mod's comment\n";
        {
            auto library = ai_engine::MakeLibrary({}, {{"Orc1", "local P = ...\nreturn ai.define('Orc1', {tick = function(e) "
                                                                  "for i = 1, 100 do e.ai_state = i end end})\n"}});
            library->limits.ai = 50;
            ScriptHost host(library, Logger());
            CHECK(host.HasAi("Orc1") && !host.IsStockAi("Orc1"));
            CHECK_EQ(CountLogs("entities/enemy_ai/Orc1.lua isn't liblandstalker's canonical body"), 1u);
            ai_corpus::AiRam ram;
            const auto outcome = Tick(host, ram, "Orc1");
            CHECK(outcome.kind == Kind::FAULT);
            CHECK_MSG(Has(outcome.message, "limits.ai"), outcome.message);
            CHECK_EQ(ram.spr[ai_corpus::SPRITE + ai_corpus::off::AI_STATE], 0);
        }
        logs.clear();
        {
            ScriptHost host(ai_engine::MakeLibrary({}, {{"ai_common", ai_engine::MakeLibrary()->ai_bodies[0].canonical + "\n-- edited\n"}}),
                            Logger());
            CHECK(host.HasAi("Orc1") && !host.IsStockAi("Orc1"));
            CHECK_EQ(CountLogs("ai_common.lua isn't liblandstalker's canonical body"), 1u);
        }
        // The stock budget: limits.ai 1 doesn't touch the stock body
        logs.clear();
        {
            auto library = ai_engine::MakeLibrary();
            library->limits.ai = 1;
            ScriptHost host(library, Logger());
            for (const ai_corpus::Case& c : ai_corpus::QuickCorpus(0xB0D9, 100))
            {
                const ai_engine::Result result = ai_engine::Run(host, c);
                for (const std::string& line : result.log)
                {
                    CHECK_MSG(!Has(line, "failed"), line);
                }
            }
        }
    }

    // P is read-only, a missing value raises naming its file; the kit's integers
    void CheckValuesAndIntegers()
    {
        const std::vector<std::pair<std::string, std::string>> faults = {
            {"P.detect.ahead = 1", "P (Orc1.yaml).detect is read-only"},
            {"local x = P.nothing", "P (Orc1.yaml) has no value 'nothing'"},
            {"e:player_in_range(1.5, 0, 0, 0, 0)", "is an integer 0-65535"},
            {"e:player_in_range(-1, 0, 0, 0, 0)", "is an integer 0-65535"},
            {"e:try_hit_player(65536, 0, 0)", "is an integer 0-65535"},
            {"e:load_behaviour('6')", "is an integer 0-65535"},
            {"ai.random(70000)", "is an integer 0-65535"},
            {"e.anim_phase = 256", "anim_phase"},
            {"e.ai_state = 0.5", "ai_state"},
            {"e.action = 0x10000", "action"},
            {"player:on_tick()", "the player has no field 'on_tick'"},
        };
        for (const auto& [line, message] : faults)
        {
            logs.clear();
            const std::string body = "local P = ...\nreturn ai.define('Orc1', {tick = function(e)\ne.ai_counter = 7\n" + line + "\nend})\n";
            ScriptHost host(ai_engine::MakeLibrary({}, {{"Orc1", body}}), Logger());
            ai_corpus::AiRam ram;
            const auto outcome = Tick(host, ram, "Orc1");
            CHECK_MSG(outcome.kind == Kind::FAULT && Has(outcome.message, message), line + ": " + outcome.message);
            // Rolled back: the write before the fault undone
            CHECK_EQ(ram.spr[ai_corpus::SPRITE + ai_corpus::off::AI_COUNTER], 0);
        }
        // ai.random is the game's draw (GenerateRandomNumber), 0 a valid range
        {
            const std::string body = "return ai.define('Orc1', {tick = function(e) e.ai_counter = ai.random(1000) & 0xFF "
                                     "e.ai_state = ai.random(0) end})\n";
            ScriptHost host(ai_engine::MakeLibrary({}, {{"Orc1", body}}), Logger());
            ai_corpus::AiRam ram;
            ram.rng = 0x1234;
            ai_corpus::AiRam expected = ram;
            const uint16_t first = ai_corpus::Random(expected, 1000);
            ai_corpus::Random(expected, 0);
            const auto outcome = Tick(host, ram, "Orc1");
            CHECK_MSG(outcome.kind == Kind::MET, outcome.message);
            CHECK_EQ(ram.rng, expected.rng);
            CHECK_EQ(ram.spr[ai_corpus::SPRITE + ai_corpus::off::AI_COUNTER], first & 0xFF);
            CHECK_EQ(ram.spr[ai_corpus::SPRITE + ai_corpus::off::AI_STATE], 0);
        }
    }

    // The stock bodies run in their own environment (OpenStockEnv): a mod's module that sets a global
    // they name, writes ai, ai.common or ai.stock's tables, or reaches for them with debug, changes
    // nothing they do (the corpus's digest the plain host's, no call failing, nothing logged) and
    // they stay stock, on their own budget
    void CheckStockIsolated()
    {
        const auto corpus = ai_corpus::QuickCorpus(0x150A, 600);
        const auto digest_of = [&](ScriptHost& host, int& failed) {
            ai_corpus::Digest digest;
            for (const ai_corpus::Case& c : corpus)
            {
                const ai_engine::Result result = ai_engine::Run(host, c);
                for (const std::string& line : result.log)
                {
                    failed += Has(line, "failed");
                }
                ai_engine::AddTo(digest, result);
            }
            return Hex(digest.value);
        };
        int plain_failed = 0;
        std::string plain;
        {
            ScriptHost host(ai_engine::MakeLibrary(), Logger());
            plain = digest_of(host, plain_failed);
        }
        CHECK_EQ(plain_failed, 0);
        const std::vector<std::string> mods = {
            "ai.random = function(r) return 0 end",
            "ai.random = function(r) error('a mod reached the stock AI') end",
            "local random = ai.random\nai.random = function(r) for i = 1, 200000 do end return random(r) end",
            "ai.common.start_chase = function(e) end",
            "ai.common.run_chase = function(e) error('a mod reached the stock AI') end",
            "ai.stock('ai_common').start_chase = function(e) e.ai_state = 0x55 end",
            "player = setmetatable({}, {__index = function() return 1 end})",
            "player = nil",
            "ai = {}",
            "_G.ai = nil\n_G.player = nil",
            "math.random = nil\nstring.format = nil\ntable.insert = nil",
        };
        for (const std::string& mod : mods)
        {
            logs.clear();
            auto library = WithModule(mod + "\nreturn {}\n");
            library->limits.instructions = 1000;
            library->limits.dispatch = 2000;
            ScriptHost host(library, Logger());
            CHECK_MSG(host.IsStockAi("Orc1"), mod);
            int failed = 0;
            const std::string digest = digest_of(host, failed);
            CHECK_MSG(digest == plain, mod + ": the digest " + digest + ", the stock AI's " + plain);
            CHECK_MSG(failed == 0, mod + ": " + std::to_string(failed) + " calls failed");
            CHECK_MSG(logs.empty(), mod + ": " + (logs.empty() ? std::string() : logs.front()));
        }
        // debug can't reach a stock body's upvalues (its values, ai.common, its own tables) nor its
        // locals (a frame of it on a coroutine's stack); the mod's own functions it can
        logs.clear();
        {
            ScriptHost host(WithModule(
                                "local tick = ai.stock('Orc1').tick\n"
                                "local function report(what, ok, err) log(what .. ' ' .. tostring(ok) .. ' ' .. tostring(err)) end\n"
                                "report('getupvalue', pcall(debug.getupvalue, tick, 1))\n"
                                "report('setupvalue', pcall(debug.setupvalue, tick, 1, {}))\n"
                                "report('upvaluejoin', pcall(debug.upvaluejoin, function() return tick end, 1, tick, 1))\n"
                                "report('joined', pcall(debug.upvaluejoin, tick, 1, function() return report end, 1))\n"
                                "local e = setmetatable({}, {__index = function(t, k) if k == 'hurt' then return true end "
                                "return function() coroutine.yield() end end})\n"
                                "local co = coroutine.create(function() tick(e) end)\n"
                                "coroutine.resume(co)\n"
                                "for level = 0, 4 do\n"
                                "  local info = debug.getinfo(co, level, 'S')\n"
                                "  if info and info.source == '=entities/enemy_ai/Orc1.lua' then\n"
                                "    report('getlocal', pcall(debug.getlocal, co, level, 1))\n"
                                "    report('setlocal', pcall(debug.setlocal, co, level, 1, 0))\n"
                                "  end\n"
                                "end\n"
                                "local mine = 3\n"
                                "report('mine', pcall(debug.getupvalue, function() return mine end, 1))\n"
                                "return {}\n"),
                            Logger());
            for (const char* what : {"getupvalue", "setupvalue", "upvaluejoin", "joined", "getlocal", "setlocal"})
            {
                CHECK_MSG(CountLogs(std::string("Lua: ") + what + " false") == 1,
                          std::string(what) + ": " + (logs.empty() ? std::string("no log") : logs.back()));
            }
            CHECK_EQ(CountLogs("the stock enemy AI's"), 6u);
            CHECK_EQ(CountLogs("Lua: mine true"), 1u);
            const auto c = corpus.front();
            CHECK(ai_engine::Run(host, c).log == ai_engine::Run(host, c).log);
        }
    }

    // ai.define as the session starts only: a module a call requires (lazily) can't define a routine
    // mid-session (its call fails; the routine isn't there after)
    void CheckLazyDefine()
    {
        logs.clear();
        ScriptHost host(WithModule("package.preload.late = function() ai.define('Late', {tick = function(e) end}) return {} end\n"
                                   "ai.define('Brute', {tick = function(e) require('late') end})\n"
                                   "return {}\n"),
                        Logger());
        CHECK(host.HasAi("Brute"));
        ai_corpus::AiRam ram;
        const auto outcome = Tick(host, ram, "Brute");
        CHECK(outcome.kind == Kind::FAULT);
        CHECK_MSG(Has(outcome.message, "ai.define runs as a module loads (its top level) as the session starts"), outcome.message);
        CHECK(!host.HasAi("Late"));
        // At the start, a module's top level may still require one that defines
        logs.clear();
        ScriptHost early(WithModule("package.preload.early = function() ai.define('Early', {tick = function(e) end}) return {} end\n"
                                    "require('early')\nreturn {}\n"),
                         Logger());
        CHECK(early.HasAi("Early"));
        CHECK_MSG(logs.empty(), logs.empty() ? std::string() : logs.front());
    }

    // Nesting: an AI call inside an AI call (the kit's OnTick reaching $2B), refused past MAX_AI_DEPTH
    void CheckDepth()
    {
        logs.clear();
        const std::string body = "return ai.define('Orc1', {tick = function(e) e:on_tick() end, reset = function(e) "
                                 "e.ai_counter = (e.ai_counter + 1) & 0xFF e:on_tick() end})\n";
        ScriptHost host(ai_engine::MakeLibrary({}, {{"Orc1", body}}), Logger());
        ai_corpus::AiRam ram;
        ai_corpus::Stubs stubs;
        ai_corpus::AiRamWorld world(ram, stubs);
        std::string failure;
        int depth = 0, deepest = 0;
        // OnTick always reaches $2B: the reset, which ticks again
        stubs.b = nullptr;
        struct Deep : ai_corpus::AiRamWorld
        {
            using AiRamWorld::AiRamWorld;
            std::function<void(int)> tick;
            void OnTick(int body) override { tick(body); }
        } deep(ram, stubs);
        deep.tick = [&](int body) {
            ++depth;
            deepest = std::max(deepest, depth);
            const auto outcome = host.CallAi("Orc1", ScriptHost::AiEntry::RESET, deep, body);
            if (outcome.kind != Kind::MET && failure.empty())
            {
                failure = outcome.message;
            }
            --depth;
        };
        const auto outcome = host.CallAi("Orc1", ScriptHost::AiEntry::TICK, deep, 0);
        CHECK(outcome.kind == Kind::MET);
        CHECK_MSG(Has(failure, "nest more than 16 deep"), failure);
        CHECK_EQ(deepest, script::MAX_AI_DEPTH);
        (void)world;
    }

    void CheckHeld()
    {
        // The stock routines
        {
            logs.clear();
            ScriptHost host(ai_engine::MakeLibrary(), Logger());
            const auto corpus = ai_corpus::QuickCorpus(0xC0B7, 150);
            int held_routines = 0, routines = 0;
            for (const std::string& routine : Landstalker::EnemyAi::Modules())
            {
                if (routine == "ai_common")
                {
                    continue;
                }
                ++routines;
                int holds = 0, differ = 0;
                for (const ai_corpus::Case& c : corpus)
                {
                    const ai_engine::Result plain = ai_engine::Run(host, c, routine);
                    const ai_engine::Result held = ai_engine::Run(host, c, routine, true, &holds);
                    differ += !(plain.log == held.log && plain.ram == held.ram);
                }
                CHECK_MSG(differ == 0, routine + ": " + std::to_string(differ) + " cases run otherwise when held");
                held_routines += holds > 0;
            }
            std::printf("Enemy AI held: %d of %d routines\n", held_routines, routines);
            CHECK_EQ(held_routines, routines);
            CHECK_MSG(logs.empty(), logs.empty() ? std::string() : logs.front());
        }

        // A mod's: its body's tick (of e), with h the corpus's sprite and the stub's tick left out
        struct Mod
        {
            ScriptHost host;
            ai_corpus::AiRam ram;
            ai_corpus::Stubs stubs;
            ai_corpus::AiRamWorld world{ram, stubs};
            static std::shared_ptr<const script::ScriptLibrary> Library(const std::string& tick, const std::string& before, script::Limit ai,
                                                                        script::Limit total)
            {
                auto library = ai_engine::MakeLibrary({}, {{"Orc1", before + "\nreturn ai.define('Orc1', {tick = function(e)\n" + tick +
                                                                        "\nend, reset = function(e) e:on_tick() end})\n"}});
                library->limits.ai = ai;
                library->limits.dispatch = total;
                return library;
            }
            explicit Mod(const std::string& tick, const std::string& before = {}, script::Limit ai = 100000, script::Limit total = std::nullopt)
                : host(Library(tick, before, ai, total), Logger())
            {
                world.hold = true;
            }
            ScriptHost::Outcome Tick(ScriptHost::AiEntry entry = ScriptHost::AiEntry::TICK) { return host.CallAi("Orc1", entry, world, 0); }
            ScriptHost::Outcome Resume() { return host.ResumeAi(world); }
            uint8_t State() const { return ram.spr[ai_corpus::SPRITE + ai_corpus::off::AI_STATE]; }
            uint8_t Counter() const { return ram.spr[ai_corpus::SPRITE + ai_corpus::off::AI_COUNTER]; }
        };
        // Two holds, its locals and a for loop kept over them; nothing held, nothing to resume
        {
            Mod m("local n = 1\nfor i = 1, 2 do n = n + i e.ai_state = n e:on_tick() end\ne.ai_counter = n * 10");
            CHECK(m.Resume().kind == Kind::NOT_MET);
            CHECK(m.Tick().kind == Kind::HELD);
            CHECK_EQ(m.State(), 2);
            CHECK(m.world.held == std::optional<int>(0));
            CHECK(m.Resume().kind == Kind::HELD);
            CHECK_EQ(m.State(), 4);
            CHECK_EQ(m.Counter(), 0);
            CHECK(m.Resume().kind == Kind::MET);
            CHECK_EQ(m.Counter(), 40);
            CHECK(m.Resume().kind == Kind::NOT_MET);
        }
        // coroutine.yield in the tick raises as on the main thread, before and after a hold; what
        // came before the hold stays
        {
            Mod m("coroutine.yield()");
            const auto outcome = m.Tick();
            CHECK_MSG(outcome.kind == Kind::FAULT && Has(outcome.message, "attempt to yield from outside a coroutine"), outcome.message);
            Mod after("e.ai_state = 5 e:on_tick() e.ai_state = 6 coroutine.yield()");
            CHECK(after.Tick().kind == Kind::HELD);
            const auto late = after.Resume();
            CHECK_MSG(late.kind == Kind::FAULT && Has(late.message, "attempt to yield from outside a coroutine"), late.message);
            CHECK_EQ(after.State(), 5);
            CHECK(after.Resume().kind == Kind::NOT_MET);
            CHECK(after.Tick().kind == Kind::HELD); // (a new tick, from its start)
        }
        // What the tick's thread looks like: the main one
        {
            Mod m("local t, main = coroutine.running()\n"
                  "e.ai_state = (main and not coroutine.isyieldable() and not coroutine.isyieldable(t) and t == MAIN) and 1 or 2\n"
                  "local own = coroutine.wrap(function() local _, m = coroutine.running() return not m and coroutine.isyieldable() end)\n"
                  "e.ai_counter = own() and 1 or 2",
                  "MAIN = coroutine.running()");
            const auto outcome = m.Tick();
            CHECK_MSG(outcome.kind == Kind::MET, outcome.message);
            CHECK_EQ(m.State(), 1);
            CHECK_EQ(m.Counter(), 1);
        }
        {
            Mod m("e.ai_state = coroutine.status(coroutine.running()) == 'running' and 1 or 2");
            CHECK(m.Tick().kind == Kind::MET);
            CHECK_EQ(m.State(), 1);
        }
        // A tick that fails closes its to-be-closed variables, before a hold and after one
        for (const char* tick : {"if CLOSED then e.ai_state = 7 return end local c <close> = C error('x')",
                                 "if CLOSED then e.ai_state = 7 return end local c <close> = C e:on_tick() error('x')"})
        {
            Mod m(tick, "C = setmetatable({}, {__close = function() CLOSED = true end})");
            auto outcome = m.Tick();
            outcome = outcome.kind == Kind::HELD ? m.Resume() : outcome;
            CHECK_MSG(outcome.kind == Kind::FAULT && Has(outcome.message, "x"), outcome.message);
            CHECK_MSG(Has(outcome.traceback, "stack traceback:") && Has(outcome.traceback, "error"), outcome.traceback);
            CHECK(m.Tick().kind == Kind::MET);
            CHECK_EQ(m.State(), 7);
        }
        // An on_tick it can't wait in isn't held: the plain OnTick's. In a coroutine of its own, under
        // table.sort, in the B routine
        for (const char* tick : {"coroutine.wrap(function() e:on_tick() e.ai_state = 7 end)()",
                                 "table.sort({2, 1}, function(a, b) e:on_tick() e.ai_state = 7 return a < b end)"})
        {
            Mod m(tick);
            const auto outcome = m.Tick();
            CHECK_MSG(outcome.kind == Kind::MET, outcome.message);
            CHECK(!m.world.held);
            CHECK_EQ(m.State(), 7);
        }
        {
            Mod m("");
            CHECK(m.Tick(ScriptHost::AiEntry::RESET).kind == Kind::MET);
            CHECK(!m.world.held);
        }
        // pcall'd, it is held all the same, and an error past the hold is the pcall's
        {
            Mod m("local ok = pcall(function() e:on_tick() error('x') end)\ne.ai_state = ok and 1 or 2");
            CHECK(m.Tick().kind == Kind::HELD);
            CHECK(m.Resume().kind == Kind::MET);
            CHECK_EQ(m.State(), 2);
        }
        // One budget for its parts: a hold doesn't renew it, and the message names the whole limit
        {
            const std::string spin = "for i = 1, 3000 do end\n";
            Mod m(spin + "e:on_tick()\n" + spin + "e:on_tick()\n" + spin, {}, 8000);
            CHECK(m.Tick().kind == Kind::HELD);
            CHECK(m.Resume().kind == Kind::HELD);
            const auto outcome = m.Resume();
            CHECK_MSG(outcome.kind == Kind::FAULT && Has(outcome.message, "8000") && Has(outcome.message, "limits.ai"), outcome.message);
            // (the next tick's is whole)
            CHECK(m.Tick().kind == Kind::HELD);
            CHECK(m.Resume().kind == Kind::HELD);
            // A loop of holds ends at it too
            Mod loop("while true do e:on_tick() end", {}, 700);
            auto last = loop.Tick();
            int resumes = 0;
            for (; last.kind == Kind::HELD && resumes < 2000; ++resumes)
            {
                last = loop.Resume();
            }
            CHECK_MSG(last.kind == Kind::FAULT && Has(last.message, "limits.ai"), last.message);
        }
        // The frame's total: the part after the hold is a dispatch of its own
        {
            Mod m("for i = 1, 300 do end e:on_tick() for i = 1, 300 do end e.ai_state = 3", {}, 100000, 500);
            m.host.BeginFrame();
            CHECK(m.Tick().kind == Kind::HELD);
            CHECK(m.Resume().kind == Kind::MET);
            CHECK_EQ(m.State(), 3);
        }
        // Never resumed (the room left): the next tick is a new one
        {
            Mod m("e.ai_counter = e.ai_counter + 1 e:on_tick() e.ai_state = 9");
            CHECK(m.Tick().kind == Kind::HELD);
            CHECK(m.Tick().kind == Kind::HELD);
            CHECK_EQ(m.Counter(), 2);
            CHECK_EQ(m.State(), 0);
            CHECK(m.Resume().kind == Kind::MET);
            CHECK_EQ(m.State(), 9);
        }
    }
}

int main()
{
    CheckHeld();
    CheckGolden();
    CheckStateless();
    CheckDefine();
    CheckEdited();
    CheckValuesAndIntegers();
    CheckDepth();
    CheckStockIsolated();
    CheckLazyDefine();
    std::printf("ai_kit_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}

const char* const GOLDEN = "48DF07D5C72A78A4";
