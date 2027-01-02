// lua_host_test: the Lua host (src/script: ScriptHost, the sandbox's libraries, the budget that
// charges C work, the memory cap, require and package, the archive and storage, json and yaml, the
// hooks, API 2) on a FakeWorld, and its determinism: a golden digest that must be the same natively
// and on the web (run_wasm_golden.sh builds this test with Emscripten). Needs no ROM or archive.

#include "FakeWorld.h"
#include "../collision/Check.h"

#include "script/HostImpl.h"
#include "script/ScriptHost.h"
#include "script/ScriptLibrary.h"
#include "script/Storage.h"

// Lua itself, for the check that its errors unwind C++ frames (it is built as C++)
#include "lauxlib.h"
#include "lua.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace check
{
    // CHECK_EQ on text: both sides printed
    inline void Equal(const std::string& actual, const std::string& expected, const char* file, int line, const char* what)
    {
        const bool ok = actual == expected;
        Report(ok, file, line, ok ? std::string() : std::string(what) + ":\n  got      \"" + actual + "\"\n  expected \"" + expected + "\"");
    }
}

// The expected golden line (Golden): the same natively and on the web
extern const char* const GOLDEN;

namespace
{
    using script::Limit;
    using script::ScriptHost;
    using script::ScriptLibrary;
    using Kind = ScriptHost::Outcome::Kind;

    bool Contains(const std::string& text, const std::string& part)
    {
        return text.find(part) != std::string::npos;
    }

#define CHECK_HAS(text, part)                                                                                          \
    do                                                                                                                 \
    {                                                                                                                  \
        const std::string text_ = (text);                                                                              \
        CHECK_MSG(Contains(text_, part), std::string("expected '") + (part) + "' in:\n  " + text_);                  \
    } while (false)

#define CHECK_TEXT(actual, expected) check::Equal(std::string(actual), std::string(expected), __FILE__, __LINE__, #actual)

    std::shared_ptr<ScriptLibrary> MakeLibrary(std::vector<ScriptLibrary::Module> modules = {}, Limit instructions = 100000)
    {
        auto library = std::make_shared<ScriptLibrary>();
        library->api = script::API_LEVEL;
        library->limits.instructions = instructions;
        library->limits.load = instructions;
        library->limits.memory = 0x4000000;
        // No frame total (limits.dispatch): these calls are many in no frame (no BeginFrame); the
        // tests of the total set one
        library->limits.dispatch = std::nullopt;
        library->modules = std::move(modules);
        library->variables = {{"n", ScriptLibrary::Variable::Type::U8, world::Lifetime::SESSION, 0},
                              {"seen", ScriptLibrary::Variable::Type::BOOL, world::Lifetime::ROOM, 0},
                              {"digest", ScriptLibrary::Variable::Type::U32, world::Lifetime::SAVED, 5},
                              {"speed", ScriptLibrary::Variable::Type::F64, world::Lifetime::SESSION, script::FloatBits(0.5)}};
        library->flag_names = {{"CRATE_MOVED", 0x3F0}, {"GATE_OPEN", 0x12}};
        library->release = "US";
        return library;
    }

    ScriptLibrary::Module Module(const std::string& name, const std::string& text)
    {
        std::string path = "lua/" + name;
        for (char& c : path)
        {
            c = c == '.' ? '/' : c;
        }
        return {name, path + ".lua", text};
    }

    // An archive in memory, for archive.* and require of unlisted modules
    struct Archive
    {
        std::map<std::string, std::string> files;
        script::ScriptResources Resources()
        {
            script::ScriptResources resources;
            resources.archive_size = [this](std::string_view path) -> std::optional<std::size_t> {
                ++size_calls;
                const auto found = files.find(std::string(path));
                return found == files.end() ? std::nullopt : std::optional<std::size_t>(found->second.size());
            };
            resources.archive_read = [this](std::string_view path) -> std::optional<std::vector<uint8_t>> {
                const auto found = files.find(std::string(path));
                if (found == files.end())
                {
                    return std::nullopt;
                }
                return std::vector<uint8_t>(found->second.begin(), found->second.end());
            };
            resources.archive_list = [this](std::string_view folder) -> std::optional<std::vector<std::string>> {
                std::vector<std::string> names;
                const std::string prefix = folder.empty() ? std::string() : std::string(folder) + "/";
                for (const auto& [path, text] : files)
                {
                    if (path.compare(0, prefix.size(), prefix) == 0)
                    {
                        const std::string rest = path.substr(prefix.size());
                        const std::size_t slash = rest.find('/');
                        const std::string name = slash == std::string::npos ? rest : rest.substr(0, slash + 1);
                        if (names.empty() || names.back() != name)
                        {
                            names.push_back(name);
                        }
                    }
                }
                if (names.empty())
                {
                    return std::nullopt;
                }
                return names;
            };
            resources.open_storage = [this](std::string_view, Limit bytes, Limit files_limit) {
                storage = std::make_shared<script::MemoryStorage>(bytes, files_limit);
                return storage;
            };
            resources.platform = "test";
            resources.version = "1.2.3";
            return resources;
        }
        std::shared_ptr<script::MemoryStorage> storage;
        std::size_t size_calls = 0;
    };

    // A host and its log
    struct Host
    {
        std::vector<std::string> logs;
        std::unique_ptr<ScriptHost> host;
        std::shared_ptr<const ScriptLibrary> library;
        ScriptHost::Options options;
        explicit Host(std::shared_ptr<const ScriptLibrary> library_in, ScriptHost::Options options_in = {},
                      script::ScriptResources resources = {})
            : library(std::move(library_in)), options(options_in)
        {
            host = std::make_unique<ScriptHost>(library, [this](const std::string& m) { logs.push_back(m); }, resources, options);
        }
        ScriptHost::Outcome Call(fake::FakeWorld& world, const std::string& text, int self = 0,
                                 std::optional<uint8_t> id = std::nullopt)
        {
            const std::string where = "entities/behaviours/conditions/Condition200.yaml#" + std::to_string(++count);
            return host->CallCondition(host->Condition(where, text, id), world, self);
        }
        // What a body logs (its last line, "Lua: " taken off), or its fault in brackets
        std::string Logged(fake::FakeWorld& world, const std::string& text)
        {
            const std::size_t before = logs.size();
            const auto outcome = Call(world, text);
            if (outcome.kind == Kind::FAULT || outcome.kind == Kind::UNSUPPORTED)
            {
                return "(" + outcome.message + ")";
            }
            return logs.size() > before ? logs.back().substr(logs.back().find(": ") + 2) : std::string("(nothing logged)");
        }
        int count = 0;
    };

    std::string LoadError(std::vector<ScriptLibrary::Module> modules, Limit instructions = 100000)
    {
        Host host(MakeLibrary(std::move(modules), instructions));
        const auto failed = host.host->FailedModules();
        return failed.empty() ? std::string("(loaded)") : failed[0].second;
    }

    // T-FLOAT, T-GLOBAL, T-META, T-LOAD, T-OS, T-DEBUG, T-SAFE: standard Lua 5.4 but what reaches
    // files, the process or the host
    void Language()
    {
        fake::FakeWorld world;
        Host host(MakeLibrary());
        // Floats and the platform's maths library
        CHECK_TEXT(host.Logged(world, "log(1.5 + 1, 7 / 2, math.floor(2.5), math.type(1.0), string.format('%.3f', math.sin(1))) return true"),
                   "2.5 3.5 2 float 0.841");
        // Free globals, kept across calls; module state too
        CHECK(host.Call(world, "counter = (counter or 0) + 1 return true").kind == Kind::MET);
        CHECK(host.Call(world, "counter = counter + 1 return counter == 2").kind == Kind::MET);
        // Metatables, raw access, string methods, utf8, integer division and the bitwise operators
        CHECK_TEXT(host.Logged(world, "local v = setmetatable({}, {__index = function(t, k) return k .. '!' end, "
                                      "__add = function(a, b) return 42 end}) "
                                      "log(v.hi, v + v, rawget(v, 'hi'), ('ab'):upper(), utf8.char(228, 8364), utf8.len('\\u{e4}x'), "
                                      "7 // 2, 6 & 3, 1 << 4) return true"),
                   "hi! 42 nil AB \xc3\xa4\xe2\x82\xac 2 3 2 16");
        // load: text, charged; a binary chunk refused (mode 'b', or bytes that are one)
        CHECK_TEXT(host.Logged(world, "local f = load('return 1 + ...') log(f(2), load('syntax error +')) return true"),
                   "3 nil [string \"syntax error +\"]:1: syntax error near 'error'");
        CHECK_TEXT(host.Logged(world, "log(load(string.dump(function() return 1 end))) return true"),
                   "nil binary chunks aren't available to scripts");
        CHECK_TEXT(host.Logged(world, "log(load('return 1', 'x', 'b')) return true"), "nil binary chunks aren't available to scripts");
        // load's env, as stock
        CHECK_TEXT(host.Logged(world, "local f = load('return x', 'c', 't', {x = 5}) log(f()) return true"), "5");
        // The process and the user's files: gone. The clock and the date: there.
        CHECK_TEXT(host.Logged(world, "log(io, loadfile, dofile, os.execute, os.exit, os.getenv, os.remove, os.rename, "
                                      "os.tmpname, package.loadlib, package.cpath, math.type(os.time()), type(os.clock()), "
                                      "type(os.date('%Y')), os.difftime(5, 2), type(os.setlocale())) return true"),
                   "nil nil nil nil nil nil nil nil nil nil nil integer number string 3.0 string");
        CHECK_HAS(host.Logged(world, "os.setlocale('C') return true"), "os.setlocale can only read the locale");
        // debug: what can't reach the host
        CHECK_TEXT(host.Logged(world, "log(debug.sethook, debug.gethook, debug.getregistry, debug.getuservalue, debug.debug, "
                                      "type(debug.traceback()), debug.getinfo(1, 'l').currentline) return true"),
                   "nil nil nil nil nil string 1");
        CHECK_HAS(host.Logged(world, "debug.setmetatable(player, {}) return true"), "a userdata's metatable is the engine's");
        CHECK_HAS(host.Logged(world, "debug.getupvalue(log, 1) return true"), "a C function's upvalues are the engine's");
        CHECK_TEXT(host.Logged(world, "local up = 3 local function f() return up end log(debug.getupvalue(f, 1)) return true"), "up 3");
        CHECK_TEXT(host.Logged(world, "log(debug.getinfo(print).func) return true"), "nil");
        // An error object without a message: shown by type, no address (T-TOSTR)
        const auto table = host.Call(world, "error({}) return true");
        CHECK(table.kind == Kind::FAULT);
        CHECK_TEXT(table.message, "table");
        const auto named = host.Call(world, "error(setmetatable({}, {__name = 'MyError'})) return true");
        CHECK_TEXT(named.message, "MyError");
        // T-HINT, T-TRACE: a misspelt global's closest name; a fault's traceback
        CHECK_HAS(host.Call(world, "return flg(1)").message, "(global 'flg') (did you mean 'flag'?)");
        const auto traced = host.Call(world, "local function inner() error('deep') end\nlocal function outer() inner() end\nouter() return true");
        CHECK_HAS(traced.message, "line 1: deep");
        CHECK_HAS(traced.traceback, "stack traceback:");
        CHECK_HAS(traced.traceback, "in upvalue 'inner'");
        CHECK_HAS(traced.traceback, "in local 'outer'");
    }

    // The budget charges what a call does, in Lua and in C (docs/lua_api.md, The budget)
    void Budget()
    {
        fake::FakeWorld world;
        Host host(MakeLibrary({}, 1000));
        const auto loop = host.Call(world, "local n = 0\nwhile true do\n  n = n + 1\nend");
        CHECK(loop.kind == Kind::FAULT);
        CHECK_HAS(loop.message, "ran past its 1000 instructions (lua.yaml limits.instructions)");
        CHECK_HAS(loop.message, "line ");
        // T-STICKY: no catch point swallows it: pcall, xpcall, a coroutine, error handlers, load's reader
        for (const char* body :
             {"pcall(function() while true do end end) log('swallowed') return true",
              "xpcall(function() while true do end end, function() return 1 end) log('swallowed') return true",
              "local co = coroutine.wrap(function() while true do end end) pcall(co) log('swallowed') return true",
              "local co = coroutine.create(function() while true do end end) coroutine.resume(co) log('swallowed') return true",
              "load(function() while true do end end) log('swallowed') return true",
              "pcall(pcall, function() while true do end end) log('swallowed') return true"})
        {
            const std::size_t before = host.logs.size();
            const auto outcome = host.Call(world, body);
            CHECK_MSG(outcome.kind == Kind::FAULT && Contains(outcome.message, "ran past its 1000"), std::string(body) + ": " + outcome.message);
            CHECK_MSG(host.logs.size() == before, std::string(body) + " logged after the budget ran out");
        }
        // T-PERINSTR: exact counts for hand-counted bodies; work in C charged by its size
        Host counted(MakeLibrary({}, 100000000));
        CHECK_EQ(counted.Call(world, "return true").instructions, uint64_t{3});
        const uint64_t small = counted.Call(world, "local s = string.rep('x', 10) return true").instructions;
        const uint64_t large = counted.Call(world, "local s = string.rep('x', 160000) return true").instructions;
        CHECK_MSG(large >= small + 10000, "string.rep's copies charged: " + std::to_string(small) + " vs " + std::to_string(large));
        // M1-M8: each ran for minutes on a few instructions; each stops on its budget now
        Host tight(MakeLibrary({}, 100000));
        for (const char* body :
             {"local s = string.rep('x', 100000000) return true",
              "local s = string.rep('a', 20000) return string.find(s, '.-.-.-.-.-b') ~= nil",
              "local s = string.rep('a', 20000) return string.find(s, '[%a%d%s]*[%a%d%s]*b') ~= nil",
              "local s = string.rep('ab', 50000) local t = {} for i = 1, 100 do t[i] = s:upper() end return true",
              "local t = {} for i = 1, 100 do t[i] = string.rep('x', 100000) end local s = table.concat(t) return #s > 0",
              "local t = {} for i = 1, 1000 do t[i] = i end for i = 1, 1000 do table.insert(t, 1, i) end return true",
              "local s = string.rep('a', 100000) for i = 1, 1000 do local _ = s == s .. '' end return true",
              "local t = {} for i = 1, 30000 do t[i] = -i end table.sort(t) table.sort(t, function(a, b) return a > b end) return true"})
        {
            const auto outcome = tight.Call(world, body);
            CHECK_MSG(outcome.kind == Kind::FAULT && Contains(outcome.message, "ran past its 100000"),
                      std::string(body) + ": " + outcome.message);
        }
        // Unlimited: what the budget would stop runs to its end
        Host unlimited(MakeLibrary({}, std::nullopt));
        CHECK(unlimited.Call(world, "local n = 0 for i = 1, 3000000 do n = n + i end return n == 4500001500000").kind == Kind::MET);
        // A condition's own limit (limits.conditions), named
        auto per = MakeLibrary({}, 100000);
        per->limits.conditions[200] = 50;
        Host own(per);
        const auto capped = own.Call(world, "for i = 1, 100 do end return true", 0, 200);
        CHECK_HAS(capped.message, "ran past its 50 instructions (lua.yaml limits.conditions.200)");
        CHECK(own.Call(world, "for i = 1, 100 do end return true", 0, 201).kind == Kind::MET);
    }

    // T-CMEM, T-LOG: the cap counts what the VM holds and the host's copies for it
    void Memory()
    {
        fake::FakeWorld world;
        Host host(MakeLibrary({}, std::nullopt));
        const auto grown = host.Call(world, "local t = {} for i = 1, 10000000 do t[i] = string.rep('x', 64) .. i end return true");
        CHECK(grown.kind == Kind::FAULT);
        CHECK_HAS(grown.message, "ran out of the scripts' memory (lua.yaml limits.memory, 67108864 bytes)");
        // Its garbage given back as it ends (not kept until the cap is met again)
        CHECK_MSG(host.host->MemoryInUse() < 0x1000000, "memory kept: " + std::to_string(host.host->MemoryInUse()));
        // Uncatchable, and the host goes on
        const auto caught = host.Call(world, "pcall(function() local t = {} for i = 1, 10000000 do t[i] = {} end end) log('swallowed') return true");
        CHECK(caught.kind == Kind::FAULT && Contains(caught.message, "ran out of the scripts' memory"));
        CHECK(host.Call(world, "return true").kind == Kind::MET);
        CHECK_MSG(host.host->MemoryInUse() < 0x1000000, "memory given back: " + std::to_string(host.host->MemoryInUse()));
        // log's copy is the host's: a message as big as the cap can't be made
        const auto logged = host.Call(world, "local s = string.rep('x', 0x2000000) log(s, s) return true");
        CHECK(logged.kind == Kind::FAULT && Contains(logged.message, "ran out of the scripts' memory"));
        // log: cut to limits.log.bytes; at most limits.log.messages a call, the rest counted
        auto limited = MakeLibrary();
        limited->limits.log_bytes = 10;
        limited->limits.log_messages = 3;
        Host quiet(limited);
        quiet.Call(world, "log(string.rep('y', 30)) for i = 1, 10 do print(i) end return true");
        CHECK_EQ(quiet.logs.size(), std::size_t{4});
        if (quiet.logs.size() == 4)
        {
            CHECK_TEXT(quiet.logs[0], "Lua: yyyyyyyyyy... (20 more bytes)");
            CHECK_TEXT(quiet.logs[3], "Lua: 8 more messages of the call dropped (lua.yaml limits.log.messages)");
        }
        // warn, and turned off
        Host warned(MakeLibrary());
        warned.Call(world, "warn('a', 'b') warn('@off') warn('c') return true");
        CHECK(warned.logs == std::vector<std::string>{"Lua warning: ab"});
    }

    // T-FINHOOK, T-GC: a finalizer is script code under the budget; outside calls nothing collects
    void Finalizers()
    {
        fake::FakeWorld world;
        Host host(MakeLibrary({}, 10000));
        CHECK_TEXT(host.Logged(world, "setmetatable({}, {__gc = function() log('finalized') end}) collectgarbage() return true"),
                   "finalized");
        const auto runaway = host.Call(world, "setmetatable({}, {__gc = function() while true do end end}) collectgarbage() return true");
        CHECK(runaway.kind == Kind::FAULT && Contains(runaway.message, "ran past its 10000"));
        // A finalizer that runs for ever, pending as the host closes: closing still ends
        {
            Host closing(MakeLibrary({}, 10000));
            closing.Call(world, "keep = setmetatable({}, {__gc = function() while true do end end}) return true");
        }
        // collectgarbage's options, each answered
        CHECK_TEXT(host.Logged(world, "log(math.type(collectgarbage('count')), collectgarbage('isrunning'), collectgarbage('step')) return true"),
                   "float true true");
        CHECK(host.Call(world, "collectgarbage('stop') return collectgarbage('isrunning') == false").kind == Kind::MET);
        CHECK(host.Call(world, "return collectgarbage('isrunning') == false").kind == Kind::MET);
        CHECK(host.Call(world, "collectgarbage('restart') return collectgarbage('isrunning')").kind == Kind::MET);
    }

    // T-PACKAGE, T-REQUIRE: package over the archive; listed modules at the start
    void Modules()
    {
        fake::FakeWorld world;
        Archive archive;
        archive.files["lua/extra/util.lua"] = "return {twice = function(x) return 2 * x end}";
        archive.files["lua/pkg/init.lua"] = "return 'pkg'";
        archive.files["lua/bad.lua"] = "error('bad module')";
        archive.files["lua/cyc_a.lua"] = "require('cyc_b') return {}";
        archive.files["lua/cyc_b.lua"] = "require('cyc_a') return {}";
        Host host(MakeLibrary({Module("a", "log('a loads') local b = require('b') return {b = b}"),
                               Module("b", "log('b loads') return {name = 'b'}")}),
                  {}, archive.Resources());
        CHECK(host.logs == (std::vector<std::string>{"Lua: a loads", "Lua: b loads"}));
        CHECK_TEXT(host.Logged(world, "log(require('a').b == require('b'), require('b').name, require('extra.util').twice(4), "
                                      "require('pkg'), package.loaded['extra.util'] ~= nil) return true"),
                   "true b 8 pkg true");
        CHECK_HAS(host.Call(world, "return require('nothing')").message, "module 'nothing' not found");
        CHECK_HAS(host.Call(world, "return require('nothing')").message, "no file 'lua/nothing.lua' in the archive");
        const auto bad = host.Call(world, "return require('bad')");
        CHECK_HAS(bad.message, "bad module");
        // Failed: raised again, not run again
        CHECK_HAS(host.Call(world, "return require('bad')").message, "module 'bad' failed to load");
        CHECK_HAS(host.Call(world, "return require('cyc_a')").message, "modules require each other: cyc_a -> cyc_b -> cyc_a");
        // preload, and searchers a script adds
        CHECK_TEXT(host.Logged(world, "package.preload.made = function() return 'made' end log((require('made'))) return true"), "made");
        // package.path is read from the archive alone
        CHECK_HAS(host.Call(world, "package.path = '/etc/?' return require('passwd')").message, "no file '/etc/passwd' in the archive");
        CHECK_TEXT(host.Logged(world, "table.insert(package.searchers, function(n) return function() return n .. '!' end end) "
                                      "log((require('anything'))) return true"),
                   "anything!");
        // A listed module whose top level fails: the others load; require raises its error
        Host partly(MakeLibrary({Module("x", "error('x fails')"), Module("y", "return {ok = true}")}));
        CHECK(partly.host->FailedModules().size() == 1);
        CHECK(partly.Call(world, "return require('y').ok").kind == Kind::MET);
        CHECK_HAS(partly.Call(world, "return require('x')").message, "x fails");
        // A top level running past limits.load fails the load
        CHECK_HAS(LoadError({Module("a", "while true do end return {}")}, 1000), "ran past its 1000 instructions (lua.yaml limits.load)");
        // A module's top level has no world: the API raises, with how to use it
        CHECK_HAS(LoadError({Module("a", "return player.x")}), "isn't available while lua/a.lua loads");
    }

    // T-ARCH, T-STORE
    void Files()
    {
        fake::FakeWorld world;
        Archive archive;
        archive.files["data/levels.json"] = R"({"levels": [1, 2, {"name": "three"}], "on": true, "none": null})";
        archive.files["data/table.yaml"] = "a: 1\nb: [x, 2.5, true]\nc: ~\n";
        archive.files["data/deep/x.txt"] = "x";
        auto library = MakeLibrary();
        library->id = "test-mod";
        library->limits.storage_bytes = 100;
        library->limits.storage_files = 3;
        Host host(library, {}, archive.Resources());
        CHECK_TEXT(host.Logged(world, "log(#archive.read('data/levels.json'), archive.read('data/none'), archive.exists('data/table.yaml'), "
                                      "archive.size('data/deep/x.txt'), table.concat(archive.list('data'), ',')) return true"),
                   "63 nil true 1 deep/,levels.json,table.yaml");
        CHECK_HAS(host.Call(world, "return archive.read('../etc/passwd')").message, "isn't an archive path");
        CHECK_HAS(host.Call(world, "return archive.read('/etc/passwd')").message, "isn't an archive path");
        // T-JSON
        CHECK_TEXT(host.Logged(world, "local d = json.decode(archive.read('data/levels.json')) "
                                      "log(d.levels[3].name, d.on, d.none == json.null, json.encode({b = 1, a = {1, 2.5, 'x'}, c = json.null})) "
                                      "return true"),
                   "three true true {\"a\":[1,2.5,\"x\"],\"b\":1,\"c\":null}");
        CHECK_HAS(host.Call(world, "return json.decode('{\"a\": 1,}')").message, "json.decode:");
        CHECK_HAS(host.Call(world, "return json.decode(string.rep('[', 300) .. string.rep(']', 300))").message, "nested too deep");
        CHECK_HAS(host.Call(world, "local t = {} t.t = t return json.encode(t)").message, "nested too deep");
        // T-YAMLDEPTH
        CHECK_TEXT(host.Logged(world, "local d = yaml.decode(archive.read('data/table.yaml')) "
                                      "log(d.a, d.b[1], d.b[2], d.b[3], d.c == yaml.null) return true"),
                   "1 x 2.5 true true");
        CHECK_HAS(host.Call(world, "return yaml.decode(string.rep('[', 300) .. string.rep(']', 300))").message, "nested too deep");
        CHECK_HAS(host.Call(world, "return yaml.decode('a: &x [1]\\nb: *x\\n')").message, "an anchor");
        // T-STORE: the mod's storage area, within its limits
        CHECK_TEXT(host.Logged(world, "storage.write('save/slot1.txt', 'hello') storage.append('save/slot1.txt', '!') "
                                      "log(storage.read('save/slot1.txt'), storage.exists('save/slot2.txt'), table.concat(storage.list('save'), ','), "
                                      "storage.used()) return true"),
                   "hello! false slot1.txt 6 1");
        CHECK_HAS(host.Logged(world, "local ok, why = pcall(storage.write, 'big', string.rep('x', 200)) log(ok, why) return true"),
                  "false storage.write('big'): storage is full");
        CHECK_HAS(host.Call(world, "storage.write('../x', '') return true").message, "storage.write('../x'): the name");
        CHECK_HAS(host.Call(world, "storage.write('CON', '') return true").message, "the name");
        CHECK_TEXT(host.Logged(world, "log(storage.remove('save/slot1.txt'), storage.read('save/slot1.txt'), storage.limit()) return true"),
                   "true nil 100 3");
        // No id: no storage
        Host none(MakeLibrary(), {}, archive.Resources());
        CHECK_HAS(none.Call(world, "storage.write('a', 'b') return true").message, "storage needs lua.yaml's id");
    }

    // A binding's std::exception is a Lua error a script can catch, never the status -1; Lua's
    // errors unwind C++ frames
    int destroyed = 0;
    struct Counted
    {
        ~Counted() { ++destroyed; }
    };
    int Raises(lua_State* L)
    {
        Counted counted;
        return luaL_error(L, "raised");
    }

    void Exceptions()
    {
        fake::FakeWorld world;
        world.throw_on_flag = 7;
        Host host(MakeLibrary());
        CHECK_TEXT(host.Logged(world, "local ok, message = pcall(function() return flag(7) end) log(ok, message) return true"),
                   "false Condition200.yaml#1 (Lua):1: engine error in flag: flag 7 (the test's)");
        const auto uncaught = host.Call(world, "return flag(7)");
        CHECK(uncaught.kind == Kind::FAULT && Contains(uncaught.message, "engine error in flag"));
        lua_State* L = luaL_newstate();
        lua_pushcfunction(L, Raises);
        const int status = lua_pcall(L, 0, 0, 0);
        CHECK_EQ(status, LUA_ERRRUN);
        CHECK_EQ(destroyed, 1);
        lua_close(L);
    }

    void Results()
    {
        fake::FakeWorld world;
        Host host(MakeLibrary());
        const auto nil = host.Call(world, "local a = 1");
        CHECK(nil.kind == Kind::FAULT);
        CHECK_HAS(nil.message, "returned nil: a condition returns true or false (did it end without 'return'?)");
        const auto one = host.Call(world, "return 1.5");
        CHECK_HAS(one.message, "returned 1.5: a condition returns true or false");
        // A result's __tostring runs inside the call, under the budget (C4)
        const auto shown = host.Call(world, "return setmetatable({}, {__tostring = function() return 'shown' end})");
        CHECK_HAS(shown.message, "returned shown");
        Host tight(MakeLibrary({}, 1000));
        const auto looping = tight.Call(world, "return setmetatable({}, {__tostring = function() while true do end end})");
        CHECK_HAS(looping.message, "ran past its 1000");
        CHECK(host.Call(world, "return false").kind == Kind::NOT_MET);
        CHECK(host.Call(world, "return self.slot == 0").kind == Kind::MET);
    }

    // T-API: API 2 on the fake world
    void Api()
    {
        fake::FakeWorld world(3, world::GAME_STATE | world::MEMORY | world::LUA_STATE);
        world.Set(world::PLAYER, world::Field::X, 12);
        world.Set(world::PLAYER, world::Field::FACING, 2);
        world.Set(world::PLAYER, world::Field::STANDING_ON, 1);
        world.Set(0, world::Field::STANDING_ON, world::PLAYER);
        world.Set(1, world::Field::STANDING_ON, world::NOBODY);
        world.Set(1, world::Field::PARKED, world::PARKED_X);
        world.Set(2, world::Field::HOSTILE, 1);
        world.Set(2, world::Field::SPEED, 3);
        world.state.flags[0x3F0] = true;
        world.state.items[0x2F] = 3;
        world.state.story = {100, 0x300, 0x500, 1, 0, 0, 0, 0, 7};
        world.state.equipped[0] = 9;
        Host host(MakeLibrary());
        CHECK_TEXT(host.Logged(world, "log(player.x, player.facing, player.standing_on.slot, entity(0).standing_on, "
                                      "entity(1).standing_on, entity(1).parked, entity(0).parked, entity(2).hostile, "
                                      "entity(3), entity_count(), entity(0) == entity(0), entity(0) == entity(1), "
                                      "tostring(entity(2)), entity(0).type, entity(0).type_name, entity(2).speed) return true"),
                   "12 SW 1 player nil x false true nil 3 true false Entity 2 (Crate) 22 Crate 3");
        // Writes: the Lua API's own fields, the story, chests, rooms, items
        CHECK(host.Call(world, "entity(0).hostile = true entity(0).facing = 'NW' entity(0).speed = 9 player.walk_backwards = true "
                               "game.gold = 250 game.health = 0x200 set_chest(5, true) set_room_visited(300, true) "
                               "give_item(0x2F) vars.speed = vars.speed * 3 return take_item(0x2F) and not take_item(0x30)")
                  .kind == Kind::MET);
        CHECK_EQ(world.Get(0, world::Field::HOSTILE), int64_t{1});
        CHECK_EQ(world.Get(0, world::Field::FACING), int64_t{3});
        CHECK_EQ(world.Get(0, world::Field::SPEED), int64_t{9});
        CHECK_EQ(world.state.story[0], int64_t{250});
        CHECK(world.state.chests[5] && world.state.rooms[300]);
        CHECK_EQ(world.state.items[0x2F], 3);
        CHECK_TEXT(host.Logged(world, "log(game.gold, chest(5), room_visited(300), equipped('sword'), equipped('ring'), vars.speed, "
                                      "game.room_serial) return true"),
                   "250 true true 9 nil 1.5 7");
        CHECK_HAS(host.Call(world, "game.gold = 70000 return true").message, "game.gold is set to an integer 0-65535");
        // The list ended at run time at entity 1 (a door unlocked): entity_count and entities() stop
        // there, entity(k) still reaches every body the room has
        world.list_end = 1;
        CHECK_TEXT(host.Logged(world, "local n = 0 for e in entities() do n = n + 1 end "
                                      "log(entity_count(), n, entity(2) ~= nil) return true"),
                   "1 1 true");
        world.list_end.reset();
        // API 3: x is set only as the room's entities spawn (a FakeWorld isn't over spawn records)
        CHECK_HAS(host.Call(world, "entity(0).x = 1 return true").message,
                  "entity.x is set only as the room's entities spawn (room_spawn, or a room action's lua:)");
        CHECK_HAS(host.Call(world, "entity(0).floor = 1 return true").message, "entity.floor can't be set");
        CHECK_HAS(host.Call(world, "entity(0).facing = 'N' return true").message, "\"NE\", \"SE\", \"SW\" or \"NW\"");
        CHECK_HAS(host.Call(world, "vars.speed = 'fast' return true").message, "vars.speed is an f64");
        // pairs(vars): the declared ones, in lua.yaml's order
        CHECK_TEXT(host.Logged(world, "local names = {} for k, v in pairs(vars) do names[#names + 1] = k .. '=' .. tostring(v) end "
                                      "log(table.concat(names, ' ')) return true"),
                   "n=0 seen=false digest=5 speed=1.5");
        // engine's facts
        CHECK_TEXT(host.Logged(world, "log(engine.api, engine.release, engine.has('lua_state'), engine.has('health')) return true"),
                   std::to_string(script::API_LEVEL) + " US true false");
        // A handle is its room's: a room since left raises (the world's room serial moved on)
        CHECK(host.Call(world, "kept = entity(1) return kept.x == 11").kind == Kind::MET);
        world.state.story[8] = 8;
        CHECK_HAS(host.Call(world, "return kept.x == 11").message, "entity(1) is a handle from a room since left");
        CHECK(host.Call(world, "return entity(1).x == 11 and player.x == 12").kind == Kind::MET);
        // A failed call's writes are rolled back; its globals kept
        const int rollbacks = world.rollbacks;
        CHECK(host.Call(world, "seen_before = true set_flag(1) game.gold = 1 error('no')").kind == Kind::FAULT);
        CHECK_EQ(world.rollbacks, rollbacks + 1);
        CHECK(!world.state.flags[1] && world.state.story[0] == 250);
        CHECK(host.Call(world, "return seen_before == true").kind == Kind::MET);
        // UNSUPPORTED: what the world doesn't keep, named
        fake::FakeWorld older(3);
        const auto missing = host.Call(older, "return entity(0).speed > 0");
        CHECK(missing.kind == Kind::UNSUPPORTED && missing.missing == world::LUA_STATE);
        CHECK_HAS(missing.message, "entity.speed, which this engine doesn't keep yet (lua_state)");
        // API 6: game.friday, a fresh table of her animation each read, read only
        world.friday = world::World::FridayView{0x12, 0x41, 0x24, 0x115, 0xA6, "HOVER"};
        CHECK_TEXT(host.Logged(world, "local f = game.friday local x = f.x f.x = 1 "
                                      "log(f.state, f.current, f.next, f.framecount, x, f.y, game.friday.x) return true"),
                   "HOVER 18 65 36 277 166 277");
        CHECK_HAS(host.Call(world, "game.friday = {} return true").message, "game.friday can't be set");
        world.friday.reset();
        const auto no_friday = host.Call(world, "return game.friday.current == 0");
        CHECK(no_friday.kind == Kind::UNSUPPORTED && no_friday.missing == world::GAME_STATE);
        CHECK_HAS(host.Call(older, "return game.friday.current == 0").message, "game.friday, which this engine doesn't keep yet (lua_state)");
        // API 7: player.queue_hit (strength, and the direction the hit moves, or nil: a contact),
        // game.defence (read only), both needing the player's status kept
        fake::FakeWorld hurt(3, world::GAME_STATE | world::MEMORY | world::LUA_STATE | world::PLAYER_STATUS);
        hurt.state.story[static_cast<std::size_t>(world::Story::DEFENCE)] = 0x180;
        CHECK(host.Call(hurt, "player.queue_hit(0x300) player.queue_hit(0x10, 'SW') player.queue_hit(0, nil) "
                              "return game.defence == 0x180")
                  .kind == Kind::MET);
        CHECK(hurt.state.hits == (std::vector<std::pair<uint16_t, int>>{{0x300, -1}, {0x10, 2}, {0, -1}}));
        CHECK_HAS(host.Call(hurt, "player.queue_hit(0x10000) return true").message, "a strength is 0-65535");
        CHECK_HAS(host.Call(hurt, "player.queue_hit(1, 'N') return true").message, "a direction is \"NE\", \"SE\", \"SW\", \"NW\" or nil");
        CHECK_HAS(host.Call(hurt, "game.defence = 1 return true").message, "game.defence can't be set");
        CHECK(host.Call(hurt, "return entity(0).queue_hit == nil").kind != Kind::MET);
        // A failed call's hit is taken back with its other writes
        CHECK(host.Call(hurt, "player.queue_hit(5) error('no')").kind == Kind::FAULT);
        CHECK_EQ(hurt.state.hits.size(), std::size_t{3});
        const auto no_status = host.Call(world, "player.queue_hit(1) return true");
        CHECK(no_status.kind == Kind::UNSUPPORTED && no_status.missing == world::PLAYER_STATUS);
        CHECK_HAS(no_status.message, "player.queue_hit, which this engine doesn't keep yet (player_status)");
        const auto no_defence = host.Call(world, "return game.defence > 0");
        CHECK(no_defence.kind == Kind::UNSUPPORTED && no_defence.missing == world::PLAYER_STATUS);
        // API 8: player.faint() (PlayerDeath), the player's alone, taken back with a failed call's
        // writes, needing the player's status kept
        CHECK(host.Call(hurt, "player.faint() return true").kind == Kind::MET);
        CHECK_EQ(hurt.state.faints, 1);
        CHECK(host.Call(hurt, "player.faint() error('no')").kind == Kind::FAULT);
        CHECK_EQ(hurt.state.faints, 1);
        CHECK(host.Call(hurt, "return entity(0).faint == nil").kind != Kind::MET);
        const auto no_faint = host.Call(world, "player.faint() return true");
        CHECK(no_faint.kind == Kind::UNSUPPORTED && no_faint.missing == world::PLAYER_STATUS);
        CHECK_HAS(no_faint.message, "player.faint, which this engine doesn't keep yet (player_status)");
        // API 9: game.inflict(name) (AddStatusEffect: false when a ring wards it off), taken back with
        // a failed call's writes; game.paralysis_timer and game.poison_hits_left, read only; all
        // needing the player's status kept
        hurt.state.story[static_cast<std::size_t>(world::Story::PARALYSIS_TIMER)] = 0x4B0;
        hurt.state.story[static_cast<std::size_t>(world::Story::POISON_HITS_LEFT)] = 8;
        CHECK_TEXT(host.Logged(hurt, "log(game.inflict('confusion'), game.inflict('curse'), game.paralysis_timer, game.poison_hits_left) "
                                     "return true"),
                   "true true 1200 8");
        CHECK(hurt.state.inflicts == (std::vector<int>{1, 3}));
        CHECK_EQ(hurt.state.story[static_cast<std::size_t>(world::Story::STATUS)] & 0x0A, int64_t{0x0A});
        hurt.state.warded = true;
        CHECK_TEXT(host.Logged(hurt, "log(game.inflict('poison')) return true"), "false");
        hurt.state.warded = false;
        CHECK(host.Call(hurt, "game.inflict('paralysis') error('no')").kind == Kind::FAULT);
        CHECK_EQ(hurt.state.inflicts.size(), std::size_t{2});
        CHECK_HAS(host.Call(hurt, "game.inflict('sleep') return true").message, "invalid option 'sleep'");
        CHECK_HAS(host.Call(hurt, "game.paralysis_timer = 1 return true").message, "game.paralysis_timer can't be set");
        const auto no_inflict = host.Call(world, "game.inflict('poison') return true");
        CHECK(no_inflict.kind == Kind::UNSUPPORTED && no_inflict.missing == world::PLAYER_STATUS);
        CHECK_HAS(no_inflict.message, "game.inflict, which this engine doesn't keep yet (player_status)");
        const auto no_timer = host.Call(world, "return game.paralysis_timer == 0");
        CHECK(no_timer.kind == Kind::UNSUPPORTED && no_timer.missing == world::PLAYER_STATUS);
        // API 16: the player's appearance (anim_ctrl, graphic, sprite_type, anim_flags), bytes, which
        // need lua_state alone (the player's anim_ctrl not the enemy AI's); an entity's anim_flags; an
        // entity's graphic and sprite_type aren't set, nor the swap called outside a cutscene
        CHECK(!(world.Available() & world::ENEMY_AI));
        CHECK(host.Call(world, "player.anim_ctrl = 0x81 player.graphic = 0x41 player.sprite_type = 0x7A player.anim_flags = 1 "
                               "entity(1).anim_flags = 0x25 return true")
                  .kind == Kind::MET);
        CHECK_EQ(world.Get(world::PLAYER, world::Field::ANIM_CTRL), int64_t{0x81});
        CHECK_EQ(world.Get(world::PLAYER, world::Field::GRAPHIC), int64_t{0x41});
        CHECK_EQ(world.Get(world::PLAYER, world::Field::SPRITE_TYPE), int64_t{0x7A});
        CHECK_EQ(world.Get(world::PLAYER, world::Field::ANIM_FLAGS), int64_t{1});
        CHECK_EQ(world.Get(1, world::Field::ANIM_FLAGS), int64_t{0x25});
        CHECK_TEXT(host.Logged(world, "log(player.anim_ctrl, player.graphic, player.sprite_type, player.anim_flags, entity(1).anim_flags) "
                                      "return true"),
                   "129 65 122 1 37");
        for (const char* field : {"player.anim_ctrl", "player.graphic", "player.sprite_type", "player.anim_flags", "entity(1).anim_flags"})
        {
            const std::string name = field;
            const std::string shown = name[0] == 'e' ? "entity" + name.substr(name.find('.')) : name;
            for (const char* value : {"256", "-1", "1.5", "true", "'1'"})
            {
                CHECK_HAS(host.Call(world, (name + " = " + value + " return true").c_str()).message, shown + " is set to an integer 0-255");
            }
            const auto none = host.Call(older, (name + " = 1 return true").c_str());
            CHECK_MSG(none.kind == Kind::UNSUPPORTED && none.missing == world::LUA_STATE, name);
        }
        CHECK_HAS(host.Call(world, "entity(0).graphic = 1 return true").message, "entity.graphic can't be set");
        CHECK_HAS(host.Call(world, "entity(0).graphic = 1 return true").message, "cutscene.swap_appearance");
        CHECK(host.Call(world, "return entity(0).sprite_type == 1").kind == Kind::FAULT);
        const auto entity_ctrl = host.Call(world, "return entity(0).anim_ctrl == 1");
        CHECK(entity_ctrl.kind == Kind::UNSUPPORTED && entity_ctrl.missing == world::ENEMY_AI);
        CHECK_HAS(host.Call(world, "cutscene.swap_appearance(entity(0), entity(1)) return true").message, "cutscene.swap_appearance");
        CHECK(world.state.swaps.empty());
        // Undone with a failed call
        CHECK(host.Call(world, "player.graphic = 0x4D entity(1).anim_flags = 0 error('no')").kind == Kind::FAULT);
        CHECK_EQ(world.Get(world::PLAYER, world::Field::GRAPHIC), int64_t{0x41});
        CHECK_EQ(world.Get(1, world::Field::ANIM_FLAGS), int64_t{0x25});
    }

    // Hooks: events.on/off, each function its own call, a failing one rolled back and unregistered
    void Hooks()
    {
        fake::FakeWorld world;
        auto library = MakeLibrary({Module("hooks", "frames = 0\n"
                                                    "events.on('frame', function(n) frames = frames + 1 sound(n & 0xFF) end)\n"
                                                    "events.on('room_load', function(room) set_flag(room) error('broken') end)\n"
                                                    "local function twice() frames = frames + 100 end\n"
                                                    "events.on('frame', twice) events.on('frame', twice)\n"
                                                    "events.on('session_start', function() while true do end end)\n"
                                                    "return {}")});
        library->limits.hooks["session_start"] = 500;
        Host host(library);
        CHECK(host.host->HasHook("frame") && host.host->HasHook("room_load") && !host.host->HasHook("room_leave"));
        const int64_t args[] = {300};
        const auto frame = host.host->CallHook("frame", world, args);
        CHECK_EQ(frame.called, 2);
        CHECK(frame.faults.empty());
        CHECK(world.state.sounds == std::vector<uint8_t>{0x2C});
        const int64_t room[] = {9};
        const auto load = host.host->CallHook("room_load", world, room);
        CHECK(load.faults.size() == 1 && Contains(load.faults[0].message, "broken"));
        CHECK(!world.state.flags[9]);
        CHECK(!host.host->HasHook("room_load"));
        const auto start = host.host->CallHook("session_start", world);
        CHECK(start.faults.size() == 1 && Contains(start.faults[0].message, "ran past its 500 instructions (lua.yaml limits.hooks.session_start)"));
        CHECK(host.Call(world, "return frames == 101").kind == Kind::MET);
        CHECK(host.Call(world, "for _, f in ipairs({}) do end return true").kind == Kind::MET);
        CHECK_HAS(host.Call(world, "events.on('tick', print) return true").message, "no hook 'tick'");
        CHECK(host.Call(world, "return events.off('frame', print) == false").kind == Kind::MET);
    }

    // T-SESSION, T-LIFE: one VM a session, made when first needed; a restart is a new one
    void Session()
    {
        fake::FakeWorld world;
        const uint64_t made = ScriptHost::Constructed();
        script::ScriptSession lazy(MakeLibrary(), {});
        CHECK(lazy.Peek() == nullptr && !lazy.StartsAtFirstFrame());
        CHECK_EQ(ScriptHost::Constructed(), made);
        ScriptHost* host = lazy.Get();
        CHECK(host != nullptr);
        CHECK_EQ(ScriptHost::Constructed(), made + 1);
        host->CallCondition(host->Condition("a", "kept = 1 return true"), world, 0);
        CHECK(host->CallCondition(host->Condition("b", "return kept == 1"), world, 0).kind == Kind::MET);
        lazy.Restart();
        host = lazy.Get();
        CHECK(host->CallCondition(host->Condition("b", "return kept == nil"), world, 0).kind == Kind::MET);
        CHECK_EQ(ScriptHost::Alive(), uint64_t{1});
        // One that can't start: an error, not tried again
        auto broken = MakeLibrary();
        broken->api = script::API_LEVEL + 1;
        script::ScriptSession failing(broken, {});
        CHECK(failing.Get() == nullptr && Contains(failing.Error(), "API levels 1 to"));
        CHECK(script::ScriptSession(MakeLibrary({Module("m", "return {}")}), {}).StartsAtFirstFrame());
    }

    // This process's processor time since then: a call that runs long shows, other work on the machine doesn't
    double Seconds(std::clock_t since)
    {
        return static_cast<double>(std::clock() - since) / CLOCKS_PER_SEC;
    }

    // T-PERINSTR (design.checked.md M1-M8): single instructions whose work in C grew with a table's
    // or a string's size, which ran for minutes at the default budget: each stops at a 10^6 budget
    // within 2 s (Lua's edited ltable.c, lstrlib.c, lvm.c, lgc.c, lutf8lib.c); each twin, unlimited
    // on small data, runs to its end
    void PerInstruction()
    {
        fake::FakeWorld world;
        {
            auto library = MakeLibrary({Module("big", "big = {} for i = 1, 1 << 20 do big[i] = i end for i = 1, 1 << 20 do big[i] = nil end\n"
                                                      "digits = string.rep('1', 1 << 22)\n"
                                                      "spaces = string.rep(' ', 1 << 22) .. '1'\n"
                                                      "objects = {} for i = 1, 500000 do objects[i] = {} end\n"
                                                      "codes, codes_s = utf8.codes('a' .. string.rep('\\x80', 1 << 22), true)\n"
                                                      "long_a = string.rep('x', 1 << 24) long_b = string.rep('x', 1 << 24)\n"
                                                      "parens = string.rep('(', 1 << 16)\n"
                                                      "return {}")},
                                       1000000);
            library->limits.load = 1000000000;
            library->limits.memory = 0x40000000;
            Host host(library);
            CHECK_MSG(host.host->FailedModules().empty(),
                      host.host->FailedModules().empty() ? std::string() : host.host->FailedModules()[0].second);
            for (const char* body : {"while true do if next(big) == nil then end end",                                   // M1
                                     "while true do for k in pairs(big) do end end",                                     // M2
                                     "while true do local x = digits + 0 end",                                           // M3
                                     "while true do string.rep('', spaces) end",                                         // M4
                                     "for i = 1, #objects do setmetatable(objects[i], {__gc = function() end}) end return true", // M5
                                     "for i = 1, 1e7 do pcall(codes, codes_s, 1) end return true",                       // M6
                                     "for i = 1, 1e7 do rawequal(long_a, long_b) end return true",                       // M7
                                     "for i = 1, 1e7 do parens:find('%b()') end return true"})                           // M8
            {
                const std::clock_t start = std::clock();
                const auto outcome = host.Call(world, body);
                const double seconds = Seconds(start);
                CHECK_MSG(outcome.kind == Kind::FAULT && Contains(outcome.message, "ran past its 1000000 instructions"),
                          std::string(body) + ": " + outcome.message);
                CHECK_MSG(seconds < 2.0, std::string(body) + ": " + std::to_string(seconds) + " s");
            }
        }
        Host twins(MakeLibrary({Module("few", "few = {} for i = 1, 100 do few[i] = {} end\n"
                                              "small = {} for i = 1, 1024 do small[i] = i end for i = 1, 1024 do small[i] = nil end\n"
                                              "return {}")},
                               std::nullopt));
        for (const char* body : {"for i = 1, 100 do local _ = next(small) end for i = 1, 10 do for k in pairs(small) do end end return true",
                                 "local d = string.rep('1', 1000) for i = 1, 100 do local x = d + 0 end return true",
                                 "local sp = string.rep(' ', 1000) .. '1' for i = 1, 100 do string.rep('', sp) end return true",
                                 "for i = 1, #few do setmetatable(few[i], {__gc = function() end}) end return true",
                                 "local f, s = utf8.codes('a' .. string.rep('\\x80', 1000), true) for i = 1, 100 do f(s, 1) end return true",
                                 "local a, b = string.rep('x', 1000), string.rep('x', 1000) for i = 1, 100 do rawequal(a, b) end return true",
                                 "local p = string.rep('(', 1000) for i = 1, 100 do p:find('%b()') end return true"})
        {
            const auto outcome = twins.Call(world, body);
            CHECK_MSG(outcome.kind == Kind::MET, std::string(body) + ": " + outcome.message);
        }
    }

    // T-CORO: coroutines are Lua's own, kept across calls, each resume charged to the call that
    // resumes; T-CHANG's other rows: C functions that would run long on one call stop on the budget
    void Coroutines()
    {
        fake::FakeWorld world;
        Host host(MakeLibrary({}, 1000000));
        CHECK_TEXT(host.Logged(world, "local gen = coroutine.wrap(function() for i = 1, 3 do coroutine.yield(i) end end) "
                                      "log(gen(), gen(), gen()) return true"),
                   "1 2 3");
        CHECK(host.Call(world, "kept = coroutine.create(function() for i = 1, 10 do coroutine.yield(i) end end) "
                               "return select(2, coroutine.resume(kept)) == 1")
                  .kind == Kind::MET);
        CHECK(host.Call(world, "return select(2, coroutine.resume(kept)) == 2").kind == Kind::MET);
        CHECK(host.Call(world, "return select(2, coroutine.resume(kept)) == 3").kind == Kind::MET);
        // Yield through pcall: Lua's own; across a C call (a gsub callback): Lua's own error
        CHECK_TEXT(host.Logged(world, "local co = coroutine.wrap(function() pcall(coroutine.yield, 5) return 6 end) "
                                      "log(co(), co()) return true"),
                   "5 6");
        CHECK_HAS(host.Logged(world, "local co = coroutine.create(function() ('x'):gsub('x', function() coroutine.yield() end) end) "
                                     "log(coroutine.resume(co)) return true"),
                  "attempt to yield across a C-call boundary");
        CHECK_HAS(host.Logged(world, "log(coroutine.resume(coroutine.running())) return true"), "cannot resume non-suspended coroutine");
        CHECK_TEXT(host.Logged(world, "local co = coroutine.create(function() local x <close> = setmetatable({}, "
                                      "{__close = function() log('closed') end}) coroutine.yield() end) "
                                      "coroutine.resume(co) coroutine.close(co) return true"),
                   "closed");
        CHECK_TEXT(host.Logged(world, "local function nest(n) if n == 0 then return 0 end "
                                      "return coroutine.wrap(function() return 1 + nest(n - 1) end)() end log(nest(50)) return true"),
                   "50");
        // Made in one call, looping forever in the next: stopped by that call's budget, exactly
        CHECK(host.Call(world, "looping = coroutine.create(function() coroutine.yield() while true do end end) "
                               "coroutine.resume(looping) return true")
                  .kind == Kind::MET);
        const auto stopped = host.Call(world, "coroutine.resume(looping) return true");
        CHECK(stopped.kind == Kind::FAULT && Contains(stopped.message, "ran past its 1000000"));
        CHECK_EQ(stopped.instructions, uint64_t{1000000});
        // T-CHANG: a few instructions, long work in C. Some are within the budget, charged by their
        // size (each ends at once, whatever its outcome: Lua's own limit, a wrong result, memory)
        for (const char* body : {"return select('#', table.unpack({}, 1, 1e6))", "return os.date(string.rep('%Y', 1e6))",
                                 "return string.pack(string.rep('i8', 1e6), 1)", "return utf8.len(string.rep('\\u{e9}', 1e6))"})
        {
            const std::clock_t start = std::clock();
            host.Call(world, body);
            CHECK_MSG(Seconds(start) < 2.0, std::string(body) + ": " + std::to_string(Seconds(start)) + " s");
        }
        for (const char* body : {"return string.rep('', 1 << 50)",
                                 "return load(string.rep('local a = 1 ', 1e6))",
                                 "return ('x'):rep(1e6):gsub('.', function() end)",
                                 "return string.find(string.rep('a', 1e6), string.rep('a', 5e4) .. 'b', 1, true)",
                                 "return string.format('%s', string.rep('x', 1e7))"})
        {
            const std::clock_t start = std::clock();
            const auto outcome = host.Call(world, body);
            CHECK_MSG(outcome.kind == Kind::FAULT && Contains(outcome.message, "ran past its 1000000"),
                      std::string(body) + ": " + outcome.message);
            CHECK_MSG(Seconds(start) < 2.0, std::string(body) + ": " + std::to_string(Seconds(start)) + " s");
        }
    }

    // T-TOSTR: the host never runs a metamethod outside the armed, protected call: a result's or an
    // error object's __tostring that loops or raises is the call's fault, not a hang or an abort
    void ToStrings()
    {
        fake::FakeWorld world;
        Host tight(MakeLibrary({}, 1000));
        const auto looping_error = tight.Call(world, "error(setmetatable({}, {__tostring = function() while true do end end}))");
        CHECK(looping_error.kind == Kind::FAULT);
        CHECK_HAS(looping_error.message, "ran past its 1000");
        const auto raising = tight.Call(world, "return setmetatable({}, {__tostring = function() error('in tostring') end})");
        CHECK(raising.kind == Kind::FAULT);
        CHECK_HAS(raising.message, "in tostring");
        const auto raising_error = tight.Call(world, "error(setmetatable({}, {__tostring = function() error('again') end}))");
        CHECK(raising_error.kind == Kind::FAULT);
        CHECK(tight.Call(world, "return true").kind == Kind::MET);
    }

    // T-FINHOOK: pending finalizers that loop, the budget then spent in a loop that allocates (a
    // collection step inside the budget's own hook runs them): the call still ends at once. Outside
    // calls nothing collects: a finalizer of garbage runs at the next call, not as the host is read.
    void FinalizerHooks()
    {
        fake::FakeWorld world;
        Host tight(MakeLibrary({}, 10000));
        const std::clock_t start = std::clock();
        const auto outcome = tight.Call(world, "for i = 1, 100 do setmetatable({}, {__gc = function() while true do end end}) end\n"
                                               "local t = {} while true do t[#t + 1] = {} end");
        CHECK(outcome.kind == Kind::FAULT && Contains(outcome.message, "ran past its 10000"));
        CHECK_MSG(Seconds(start) < 2.0, std::to_string(Seconds(start)) + " s");
        CHECK(tight.Call(world, "return true").kind == Kind::MET);

        Host host(MakeLibrary());
        CHECK(host.Call(world, "for i = 1, 50 do setmetatable({}, {__gc = function() log('late') end}) end return true").kind == Kind::MET);
        const std::size_t before = std::count(host.logs.begin(), host.logs.end(), std::string("Lua: late"));
        for (int i = 0; i < 1000; ++i)
        {
            host.host->MemoryInUse();
            host.host->HasHook("frame");
            host.host->CallHook("frame", world);
        }
        CHECK_EQ(static_cast<std::size_t>(std::count(host.logs.begin(), host.logs.end(), std::string("Lua: late"))), before);
        CHECK(host.Call(world, "collectgarbage() return true").kind == Kind::MET);
        CHECK_EQ(static_cast<std::size_t>(std::count(host.logs.begin(), host.logs.end(), std::string("Lua: late"))), std::size_t{50});
    }

    // T-STICKY, the other catch points: an UNSUPPORTED read and a memory error in load's reader,
    // coroutine.close running a __close that loops, require of a module whose top level runs away
    void StickyCatchPoints()
    {
        fake::FakeWorld older(3);
        Host host(MakeLibrary({}, 1000));
        const auto unsupported = host.Call(older, "load(function() local s = entity(0).speed return nil end) log('swallowed') return true");
        CHECK(unsupported.kind == Kind::UNSUPPORTED);
        CHECK(host.logs.empty());
        const auto closing = host.Call(older, "local co = coroutine.create(function() local x <close> = setmetatable({}, "
                                              "{__close = function() while true do end end}) coroutine.yield() end)\n"
                                              "coroutine.resume(co) coroutine.close(co) log('swallowed') return true");
        CHECK(closing.kind == Kind::FAULT && Contains(closing.message, "ran past its 1000"));
        Archive archive;
        archive.files["lua/loop.lua"] = "while true do end";
        Host requiring(MakeLibrary({}, 1000), {}, archive.Resources());
        const auto loop = requiring.Call(older, "pcall(require, 'loop') log('swallowed') return true");
        // The module ran on what was left of the call's budget (less than limits.load): the call's is named
        CHECK_MSG(loop.kind == Kind::FAULT && Contains(loop.message, "ran past its 1000 instructions (lua.yaml limits.instructions)"),
                  loop.message);
        CHECK(requiring.logs.empty());
        Host memory(MakeLibrary({}, std::nullopt));
        const auto out = memory.Call(older, "local ok = load(function() return string.rep('x', 0x8000000) end) log('swallowed') return true");
        CHECK(out.kind == Kind::FAULT && Contains(out.message, "ran out of the scripts' memory"));
        CHECK(memory.logs.empty());
    }

    // T-DEBUG: the debug functions on Lua's own frames and functions, refused on the host's
    void Debug()
    {
        fake::FakeWorld world;
        Host host(MakeLibrary());
        CHECK_TEXT(host.Logged(world, "local function f(x) return debug.getlocal(1, 1) end log(f(7)) return true"), "x 7");
        CHECK_TEXT(host.Logged(world, "local function f(x) debug.setlocal(1, 1, 9) return x end log(f(1)) return true"), "9");
        CHECK_TEXT(host.Logged(world, "log(pcall(debug.getlocal, 1, 1)) return true"),
                   "false level 1 is a C function's: its locals are the engine's");
        CHECK_TEXT(host.Logged(world, "local function f() return debug.getinfo(1, 'f').func == f end log(f()) return true"), "true");
        CHECK_TEXT(host.Logged(world, "local ok, t = pcall(debug.getinfo, 1, 'f') log(ok, t.func) return true"), "true nil");
        CHECK_TEXT(host.Logged(world, "log(type(debug.getinfo(1, 'L').activelines)) return true"), "table");
        CHECK_TEXT(host.Logged(world, "local up = 1 local function f() return up end debug.setupvalue(f, 1, 5) log(f()) return true"), "5");
        CHECK_HAS(host.Logged(world, "debug.setupvalue(print, 1, 5) return true"), "a C function's upvalues are the engine's");
        CHECK_HAS(host.Logged(world, "debug.getmetatable(vars) return true"), "a userdata's metatable is the engine's");
        Host numbers(MakeLibrary());
        CHECK_TEXT(numbers.Logged(world, "debug.setmetatable(0, {__index = math}) log((4):sqrt()) return true"), "2.0");
    }

    // T-PACKAGE, the rest: package.loaded written by a script, searchpath over the archive
    void PackageTable()
    {
        fake::FakeWorld world;
        Archive archive;
        archive.files["lua/a/b.lua"] = "return 1";
        Host host(MakeLibrary(), {}, archive.Resources());
        CHECK_TEXT(host.Logged(world, "package.loaded.y = 1 log(require('y')) return true"), "1");
        CHECK_TEXT(host.Logged(world, "log(package.searchpath('a.b', package.path)) return true"), "lua/a/b.lua");
        CHECK_HAS(host.Logged(world, "log(package.searchpath('a.c', package.path)) return true"), "no file 'lua/a/c.lua' in the archive");
    }

    // T-JSON, T-YAMLDEPTH: the host's JSON parser (surrogate pairs, any key length, positions), and
    // both formats' depth: 200 levels, no more
    void DataFormats()
    {
        fake::FakeWorld world;
        Host host(MakeLibrary());
        CHECK_TEXT(host.Logged(world, "log(json.decode('\"\\\\ud83d\\\\ude00\"') == '\\xF0\\x9F\\x98\\x80') return true"), "true");
        CHECK(host.Call(world, "local k = string.rep('k', 2000) return json.decode('{\"' .. k .. '\": 1}')[k] == 1").kind == Kind::MET);
        CHECK(host.Call(world, "return json.decode(string.rep('[', 200) .. string.rep(']', 200)) ~= nil").kind == Kind::MET);
        CHECK_HAS(host.Call(world, "return json.decode(string.rep('[', 201) .. string.rep(']', 201))").message, "nested too deep");
        CHECK(host.Call(world, "local t = {} local c = t for i = 1, 199 do c[1] = {} c = c[1] end return #json.encode(t) == 400").kind ==
              Kind::MET);
        CHECK_HAS(host.Call(world, "local t = {} local c = t for i = 1, 200 do c[1] = {} c = c[1] end return json.encode(t)").message,
                  "nested too deep");
        CHECK_HAS(host.Call(world, "return json.decode('{\\n  \"a\": x}')").message, "at line 2 column 8");
        CHECK(host.Call(world, "return yaml.decode(string.rep('[', 200) .. string.rep(']', 200)) ~= nil").kind == Kind::MET);
        CHECK_HAS(host.Call(world, "return yaml.decode(string.rep('[', 201) .. string.rep(']', 201))").message, "nested too deep");
    }

    // T-STORE on disk (FileStorage): names refused (a device's on Windows, the area's own .tmp/),
    // leftovers in .tmp/ gone as it opens if over a day old (a newer one may be another running
    // engine's) and never counted, no symbolic link followed, and no native path in what a script is
    // told
    void FileStorage()
    {
        namespace fs = std::filesystem;
        for (const char* name : {"con", "CON.txt", "nul.dat", "com1", "Lpt9.log", "a.", "a ", ".x", ".tmp/a", "a/../b", "a//b", "a\\\\b"})
        {
            CHECK_MSG(!script::StorageNameProblem(name, false).empty(), std::string(name) + " accepted");
        }
        CHECK(script::StorageNameProblem("save/slot_1.txt", false).empty() && script::StorageNameProblem("", true).empty());
        const fs::path root = fs::temp_directory_path() /
                              ("dds520_lua_storage_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(root / ".tmp");
        std::ofstream(root / ".tmp" / "7") << "left over";
        fs::last_write_time(root / ".tmp" / "7", fs::file_time_type::clock::now() - std::chrono::hours(48));
        std::ofstream(root / ".tmp" / "8") << "being written";
        std::ofstream(root / "kept.txt") << "1234";
        fs::create_directory_symlink(fs::temp_directory_path(), root / "link");
        {
            auto storage = std::make_shared<script::FileStorage>(root, Limit(100), Limit(3));
            CHECK(!fs::exists(root / ".tmp" / "7") && fs::exists(root / ".tmp" / "8"));
            CHECK_EQ(storage->Used(), uint64_t{4});
            CHECK_EQ(storage->Files(), uint64_t{1});
            fake::FakeWorld world;
            auto library = MakeLibrary();
            library->id = "disk-mod";
            script::ScriptResources resources;
            resources.open_storage = [storage](std::string_view, Limit, Limit) { return storage; };
            Host host(library, {}, resources);
            CHECK_TEXT(host.Logged(world, "storage.write('a/b.txt', 'xyz') log(storage.read('a/b.txt'), storage.read('kept.txt'), "
                                          "table.concat(storage.list(), ','), storage.used()) return true"),
                       "xyz 1234 a/,kept.txt 7 2");
            const std::string native = root.string();
            for (const char* body : {"return storage.read('link/x')", "storage.write('kept.txt/x', 'y') return true",
                                     "storage.write('big', string.rep('x', 200)) return true", "storage.write('.tmp/1', '') return true"})
            {
                const auto outcome = host.Call(world, body);
                CHECK_MSG(outcome.kind == Kind::FAULT, std::string(body) + " didn't fault");
                CHECK_MSG(!Contains(outcome.message, native), std::string(body) + " named the native path: " + outcome.message);
            }
            CHECK_HAS(host.Call(world, "return storage.read('link/x')").message, "passes through a symbolic link");
            CHECK(fs::exists(root / "a" / "b.txt") && !fs::exists(root / "big"));
        }
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }

    // T-LOG: a second's messages (limits.log.per_second, 60 frames) over every call; warn('@off')
    // silences scripts' warnings, not the host's fault messages
    void LogRate()
    {
        fake::FakeWorld world;
        Host host(MakeLibrary({Module("hooks", "events.on('frame', function() error('frame fails') end) return {}")}));
        for (int call = 0; call < 70; ++call)
        {
            host.Call(world, "for i = 1, 200 do log(i) end return true");
        }
        CHECK_EQ(host.logs.size(), std::size_t{1000});
        for (int frame = 0; frame < 60; ++frame)
        {
            host.host->BeginFrame();
        }
        CHECK_EQ(host.logs.size(), std::size_t{1001});
        CHECK_TEXT(host.logs.back(), "Lua: 13000 messages dropped (lua.yaml limits.log.per_second)");
        host.Call(world, "warn('@off') warn('quiet') return true");
        host.host->CallHook("frame", world);
        CHECK_EQ(host.logs.size(), std::size_t{1002});
        CHECK_HAS(host.logs.back(), "the frame hook");
    }

    // T-STACK: nesting to Lua's C limit (LUAI_MAXCCALLS) through each kind of C call gives Lua's
    // error, not a crash: natively, and on the web (run_wasm_golden.sh) in the engine's 1 MiB stack
    void Nesting()
    {
        fake::FakeWorld world;
        Archive archive;
        Host host(MakeLibrary({}, 100000000), {}, archive.Resources());
        // Each logs whether it failed and its message's end (coroutine.wrap adds a position each level)
        for (const char* body :
             {"local function g(n) return (('x'):gsub('x', function() return g(n + 1) end)) end local ok, e = pcall(g, 0)",
              "local function w(n) return coroutine.wrap(function() return w(n + 1) end)() end local ok, e = pcall(w, 0)",
              "local mt = {} mt.__tostring = function() return tostring(setmetatable({}, mt)) end "
              "local ok, e = pcall(tostring, setmetatable({}, mt))",
              "local ok, e = load('return ' .. string.rep('(', 300) .. '1' .. string.rep(')', 300))",
              "local function s(n) table.sort({2, 1, 3}, function(a, b) s(n + 1) return a < b end) end local ok, e = pcall(s, 0)",
              "local function r(n) local f, e = load(function() local _, m = r(n + 1) if m then error(m, 0) end return nil end) "
              "return f, e end local ok, e = r(0)",
              "local function p(n) local ok, e = pcall(p, n + 1) if ok then return e end error(e, 0) end local ok, e = pcall(p, 0)",
              "local function x(n) return 1 + x(json.decode(json.encode({n}))[1] + 1) end local ok, e = pcall(x, 0)"})
        {
            const std::string text = std::string(body) + " log(not ok, tostring(e):sub(-30)) return true";
            const std::size_t before = host.logs.size();
            const auto outcome = host.Call(world, text);
            const std::string logged = host.logs.size() > before ? host.logs.back() : std::string("(nothing logged)");
            CHECK_MSG(outcome.kind == Kind::MET && Contains(logged, "Lua: true ") &&
                          (Contains(logged, "overflow") || Contains(logged, "too many")),
                      std::string(body) + ": " + outcome.message + " / " + logged);
        }
    }

    // The review of 2026-12-23: a sandbox escape, calls that ran for seconds or for ever on a few
    // instructions, and Lua's panic at the memory cap. Each case stops on its budget within 2 s.
    void Hardening()
    {
        fake::FakeWorld world;
        // 1. package.loaded and require hand out the sandbox's os and debug, not Lua's whole ones
        {
            Host host(MakeLibrary());
            CHECK_TEXT(host.Logged(world, "local odd = {} for k, v in pairs(package.loaded) do "
                                          "if not rawequal(v, _G[k]) and not (k == '_G' and v == _G) then odd[#odd + 1] = k end end "
                                          "log(#odd, table.concat(odd, ',')) return true"),
                       "0 ");
            CHECK_TEXT(host.Logged(world, "log(require('os') == os, require('debug') == debug, package.loaded.os.execute, "
                                          "package.loaded.os.getenv, package.loaded.os.remove, package.loaded.os.exit, "
                                          "package.loaded.debug.sethook, package.loaded.debug.getregistry, require('debug').debug) return true"),
                       "true true nil nil nil nil nil nil nil");
        }
        const auto stops = [&](Host& host, const char* body, const char* message) {
            const std::clock_t start = std::clock();
            const auto outcome = host.Call(world, body);
            const double seconds = Seconds(start);
            CHECK_MSG(outcome.kind == Kind::FAULT && Contains(outcome.message, message), std::string(body) + ": " + outcome.message);
            CHECK_MSG(seconds < 2.0, std::string(body) + ": " + std::to_string(seconds) + " s");
            return outcome;
        };
        // 2. No message handler runs for an abort (the count hook raises with hooks off): xpcall's,
        // and the one a load reader's error reaches
        {
            Host host(MakeLibrary({}, 1000));
            stops(host, "xpcall(function() error('x') end, function() while true do end end) return true", "ran past its 1000");
            stops(host, "xpcall(function() while true do end end, function() while true do end end) return true", "ran past its 1000");
            stops(host, "xpcall(function() return load(function() while true do end end) end, function() while true do end end) return true",
                  "ran past its 1000");
            // A script's error still reaches the handler
            Host roomy(MakeLibrary({}, 100000));
            CHECK_TEXT(roomy.Logged(world, "log(xpcall(function() error('e', 0) end, function(m) return m .. '!' end)) return true"),
                       "false e!");
        }
        // 3. A coroutine the budget killed: its __close methods run with hooks on in a later call
        {
            Host host(MakeLibrary({}, 1000));
            stops(host, "co = coroutine.create(function() local x <close> = setmetatable({}, {__close = function() "
                        "while true do end end}) while true do end end) coroutine.resume(co) return true",
                  "ran past its 1000");
            stops(host, "coroutine.close(co) return true", "ran past its 1000");
            stops(host, "w = coroutine.wrap(function() local x <close> = setmetatable({}, {__close = function() "
                        "while true do end end}) while true do end end) w() return true",
                  "ran past its 1000");
            stops(host, "pcall(w) return true", "ran past its 1000");
        }
        // 4. require's loader is charged to the call: a loop of requires stops on the call's budget,
        // and what a module ran on the call's budget isn't held against it
        {
            auto library = MakeLibrary({Module("heavy", "local n = 0 for i = 1, 10000 do n = n + i end return n")}, 100000);
            library->limits.load = 100000;
            Host host(library);
            const auto loop = stops(host, "for i = 1, 1000 do package.loaded.heavy = nil require('heavy') end return true",
                                    "ran past its 100000 instructions (lua.yaml limits.instructions)");
            CHECK_EQ(loop.instructions, uint64_t{100000});
            const auto once = host.Call(world, "package.loaded.heavy = nil return require('heavy') == 50005000");
            CHECK_MSG(once.kind == Kind::MET && once.instructions > 20000, once.message + " " + std::to_string(once.instructions));
            // limits.load still bounds a module when it is the smaller
            auto small = MakeLibrary({}, 100000);
            small->limits.load = 1000;
            Archive archive;
            archive.files["lua/loop.lua"] = "while true do end";
            Host loading(small, {}, archive.Resources());
            stops(loading, "return require('loop')", "ran past its 1000 instructions (lua.yaml limits.load)");
            CHECK_HAS(loading.Call(world, "return require('loop')").message, "module 'loop' failed to load");
        }
        // 5-7, and errors: a table's hash part made anew, table.concat over numbers, a long-string
        // key compared outside t[k], and each error raised (a C++ throw)
        {
            auto library = MakeLibrary({Module("data", "big = {} for i = 1, (1 << 19) - 1 do big[i + 0.5] = true end\n"
                                                       "numbers = {1} for i = 2, 1000000 do numbers[i] = '' end\n"
                                                       "K = string.rep('a', 1 << 22) keyed = {[K] = 1}\n"
                                                       "K2 = string.rep('a', 1 << 21) .. string.rep('a', 1 << 21)\n"
                                                       "return {}")},
                                       1000000);
            library->limits.load = 1000000000;
            Host host(library);
            CHECK_MSG(host.host->FailedModules().empty(),
                      host.host->FailedModules().empty() ? std::string() : host.host->FailedModules()[0].second);
            stops(host, "for i = 1, 1000 do big[-i - 0.5] = true big[-i - 0.5] = nil end return true", "ran past its 1000000");
            stops(host, "for i = 1, 1000 do table.concat(numbers) end return true", "ran past its 1000000");
            stops(host, "for i = 1, 100000 do rawget(keyed, K2) end return true", "ran past its 1000000");
            stops(host, "for i = 1, 100000 do rawset(keyed, K2, 1) end return true", "ran past its 1000000");
            stops(host, "for i = 1, 100000 do next(keyed, K2) end return true", "ran past its 1000000");
            stops(host, "while true do pcall(error, 'x') end", "ran past its 1000000");
            stops(host, "while true do coroutine.resume(coroutine.create(error)) end", "ran past its 1000000");
            CHECK(host.Call(world, "for i = 1, 100 do pcall(error, 'x') end return rawget(keyed, K2) == 1").kind == Kind::MET);
        }
        // 8. The host's own steps at the memory cap (a hook's name, the list of its functions) are
        // protected: the dispatch is skipped and logged, never Lua's panic
        {
            auto library = MakeLibrary({Module("hooks", "for i = 1, 1000 do events.on('frame', function() end) end return {}")},
                                       std::nullopt);
            library->limits.memory = 0x1000000;
            Host host(library);
            const auto full = host.Call(world, "while true do head = {next = head} end");
            CHECK_MSG(full.kind == Kind::FAULT && Contains(full.message, "ran out of the scripts' memory"), full.message);
            CHECK(host.host->HasHook("frame"));
            CHECK(!host.host->HasHook("a hook name no script has made, longer than a short string"));
            const auto skipped = host.host->CallHook("frame", world);
            CHECK_EQ(skipped.called, 0);
            CHECK_HAS(host.logs.empty() ? std::string() : host.logs.back(), "the frame hook's functions weren't called: ran out of");
        }
        // 9. An integer variable takes a float with an exact integer value
        {
            Host host(MakeLibrary());
            const std::string logged =
                host.Logged(world, "vars.n = 2.0 log(vars.n, math.type(vars.n), pcall(function() vars.n = 2.5 end)) return true");
            CHECK_HAS(logged, "2 integer false ");
            CHECK_HAS(logged, "vars.n is a u8: set it to an integer, not 2.5");
            CHECK_HAS(host.Call(world, "vars.n = '3' return true").message, "set it to an integer, not 3");
        }
        // log's copies (the message, and the log's own of it) are counted against limits.memory
        {
            auto library = MakeLibrary({}, std::nullopt);
            library->limits.log_bytes = std::nullopt;
            Host host(library);
            CHECK(host.Call(world, "s = string.rep('x', 0x1000000) log(s) return true").kind == Kind::MET);
            const auto twice = host.Call(world, "log(s, s) return true");
            CHECK_MSG(twice.kind == Kind::FAULT && Contains(twice.message, "ran out of the scripts' memory"), twice.message);
        }
    }

    // A storage whose file grows between its size and its read (a finalizer the read's reservation
    // ran wrote it): the read holds more than it reserved
    struct GrowingStorage : script::MemoryStorage
    {
        std::optional<std::size_t> Size(std::string_view) override { return 16; }
        std::optional<std::string> Read(std::string_view) override { return std::string(1 << 20, 'x'); }
    };

    // The second review of 2026-12-23: memory unsafety through debug, calls and collections that
    // ran for minutes past their budget, and memory past limits.memory. Each case faults or stops
    // within 2 s, or keeps its meaning.
    void ReviewTwo()
    {
        fake::FakeWorld world;
        const auto stops = [&](Host& host, const std::string& body, const char* message) {
            const std::clock_t start = std::clock();
            const auto outcome = host.Call(world, body);
            const double seconds = Seconds(start);
            CHECK_MSG(outcome.kind == Kind::FAULT && Contains(outcome.message, message), body + ": " + outcome.message);
            CHECK_MSG(seconds < 2.0, body + ": " + std::to_string(seconds) + " s");
            return outcome;
        };
        // 1. debug.setlocal can't write a slot only the VM writes (a numeric for's counter: a string
        // there was read as an integer, its pointer counted on), nor reach a C function's frame by a
        // level given as a string (gsub's subject freed while it matched)
        {
            Host host(MakeLibrary());
            stops(host, "local function f() for i = 1, 3 do debug.setlocal(1, 1, string.rep('x', 64)) end end f() return true",
                  "local 1 at level 1 is Lua's own (for state): only named locals can be set");
            stops(host, "string.gsub(string.rep('a', 100) .. 'b', 'a', function() debug.setlocal('2', 1, nil) collectgarbage() end) return true",
                  "level 2 is a C function's: its locals are the engine's");
            CHECK_TEXT(host.Logged(world, "log(pcall(debug.getlocal, '1', 1)) return true"),
                       "false level 1 is a C function's: its locals are the engine's");
            CHECK_TEXT(host.Logged(world, "local function f(...) debug.setlocal(1, -1, 'v') return ... end log(f('a')) return true"), "v");
            const std::string closed = host.Logged(world, "log(pcall(function() local x <close> = setmetatable({}, {__close = function() end}) "
                                                          "debug.setlocal(1, 1, 42) end)) return true");
            CHECK_HAS(closed, "false ");
            CHECK_HAS(closed, "attempt to call a nil value (metamethod 'close')");
        }
        // 2. The table and string functions charge what the stock function does, not an estimate a
        // float, a numeric string or a __len answering twice could fool
        {
            auto library = MakeLibrary({Module("big", "big = {} for i = 1, 300000 do big[i] = i end return {}")}, 1000000);
            library->limits.load = 100000000;
            Host host(library);
            for (const char* body : {"string.rep('', 2.0^53) return true", "string.rep('', '9007199254740992') return true",
                                     "table.move({}, 1, 2.0^53, 2) return true", "table.move({}, 1, 2.0^53, 1, {}) return true",
                                     "for i = 1, 1e9 do table.insert(big, 1.0, 0) table.remove(big, 1.0) end return true",
                                     "local t = setmetatable({}, {__len = function() return 1 << 40 end}) table.insert(t, 1, 'v') return true",
                                     "local t = setmetatable({}, {__len = function() return 1 << 40 end}) table.remove(t, 1) return true",
                                     "local t = setmetatable({}, {__len = function() return 1 << 40 end, __index = tostring}) "
                                     "return table.concat(t) ~= nil"})
            {
                stops(host, body, "ran past its 1000000");
            }
            for (const char* body : {"local n = 0 local t = setmetatable({}, {__len = function() n = n + 1 return n % 2 == 1 and 1 or 1 << 40 end}) "
                                     "table.insert(t, 1, 'v') return true",
                                     "local n = 0 local t = setmetatable({}, {__len = function() n = n + 1 return n % 2 == 1 and 0 or 1 << 40 end, "
                                     "__index = tostring}) pcall(table.concat, t) return true"})
            {
                const std::clock_t start = std::clock();
                const auto outcome = host.Call(world, body);
                CHECK_MSG(Seconds(start) < 2.0, std::string(body) + ": " + outcome.message);
            }
        }
        // 3. A chain of __call tables (no hop limit in Lua), and of __index and __newindex tables
        {
            Host host(MakeLibrary({}, 1000000));
            stops(host, "local t = setmetatable({}, {}) getmetatable(t).__call = t t() return true", "ran past its 1000000");
            Host chained(MakeLibrary({}, 1000000));
            chained.Call(world, "chain = {} local t = chain for i = 1, 1999 do local n = {} setmetatable(t, {__index = n, __newindex = n}) t = n end "
                                "return true");
            stops(chained, "while true do local v = chain.x end", "ran past its 1000000");
            stops(chained, "while true do chain.x = nil end", "ran past its 1000000");
        }
        // 4. The collector: a step charged as a collection; its parameters within bounds (a pause
        // of 1 and a step of 2^40 bytes made every allocation a full collection, in later calls too)
        {
            auto library = MakeLibrary({Module("heap", "heap = {} for i = 1, 200000 do heap[i] = {i} end return {}")}, 100000);
            library->limits.load = 100000000;
            Host host(library);
            const auto step = host.Call(world, "collectgarbage('step') return true");
            CHECK_MSG(step.instructions > 50000, std::to_string(step.instructions));
            stops(host, "while true do collectgarbage('step') end", "ran past its 100000");
            Host small(MakeLibrary());
            CHECK_TEXT(small.Logged(world, "collectgarbage('incremental', 1, 1000, 40) local pause = collectgarbage('setpause', 200) "
                                           "local mul = collectgarbage('setstepmul', 100) log(pause, mul, collectgarbage('setpause')) "
                                           "collectgarbage('setpause', 200) return true"),
                       "148 1000 200");
            // Set while the heap is small, then a big heap: a plain allocation loop stops on its budget
            auto later = MakeLibrary({Module("params", "collectgarbage('incremental', 1, 1000, 40) collectgarbage('stop') "
                                                       "heap = {} for i = 1, 200000 do heap[i] = {i} end collectgarbage('restart') "
                                                       "return {}")},
                                     1000000);
            later->limits.load = 100000000;
            Host paced(later);
            stops(paced, "local x while true do x = {} end", "ran past its 1000000");
        }
        // 5. Weak-keyed tables whose values chain through their keys: a collection's passes are
        // bounded (it was quadratic in the chain, inside a step no budget can stop); a short chain
        // is still collected as an ephemeron
        {
            auto library = MakeLibrary({Module("ephemeron", "local N = 20000\n"
                                                            "eph = setmetatable({}, {__mode = 'k'})\n"
                                                            "local keys, order = {}, {}\n"
                                                            "for i = 1, N do keys[i] = {} order[i] = i end\n"
                                                            "local seed = 12345\n"
                                                            "for i = N, 2, -1 do seed = (seed * 1103515245 + 12345) % 2147483648 "
                                                            "local j = seed % i + 1 order[i], order[j] = order[j], order[i] end\n"
                                                            "for i = 1, N - 1 do eph[keys[order[i]]] = keys[order[i + 1]] end\n"
                                                            "eph[keys[order[N]]] = true\n"
                                                            "root = keys[order[1]]\n"
                                                            "return {}")},
                                       10000000);
            library->limits.load = 100000000;
            Host host(library);
            // The passes one convergence makes, counted (lgc.c's edit): bounded, far below the
            // chain's 20000 links, which an unbounded convergence would make one a pass
            dds520_ephemeron_passes = 0;
            CHECK(host.Call(world, "collectgarbage() collectgarbage() return next(eph) ~= nil").kind == Kind::MET);
            CHECK_MSG(dds520_ephemeron_passes >= 2 && dds520_ephemeron_passes <= 100,
                      "the ephemeron passes: " + std::to_string(dds520_ephemeron_passes));
            // Short chains are still ephemerons (while a long chain lives, every weak-keyed table's
            // entries are kept that cycle)
            Host fresh(MakeLibrary());
            CHECK(fresh.Call(world, "local t = setmetatable({}, {__mode = 'k'}) do local k = {} t[k] = {k} end "
                                    "collectgarbage() return next(t) == nil")
                      .kind == Kind::MET);
        }
        // 6. Once a call is stopped no finalizer is called (each raised at once: 1,000,000 of them
        // ran for seconds); those pending wait for a later call
        {
            auto library = MakeLibrary({Module("fin", "finalized = 0 looping = false\n"
                                                      "local mt = {__gc = function() if looping then while true do end end finalized = finalized + 1 end}\n"
                                                      "keep = {} for i = 1, 100000 do keep[i] = setmetatable({}, mt) end return {}")},
                                       1000000);
            library->limits.load = 100000000;
            Host host(library);
            stops(host, "looping = true keep = nil collectgarbage() return true", "ran past its 1000000");
            host.Call(world, "looping = false collectgarbage() return true");
            CHECK_TEXT(host.Logged(world, "log(finalized) return true"), "99999");
        }
        // 7. The debug functions walking a deep stack, and error's level
        {
            Host host(MakeLibrary({}, 1000000));
            for (const char* call : {"debug.traceback('x')", "debug.getlocal(49990, 1)", "debug.getinfo(49990, 'l')",
                                     "pcall(error, 'x', 49990)"})
            {
                stops(host, std::string("local function down(n) if n == 0 then while true do ") + call +
                                " end end return down(n - 1) + 1 end return down(50000) == 0",
                      "ran past its 1000000");
            }
        }
        // 8. Storage and a folder archive: their file system calls charged
        {
            Archive archive;
            archive.files["data/a.txt"] = "1";
            script::ScriptResources resources = archive.Resources();
            resources.archive_call_cost = script::FOLDER_ARCHIVE_CALL_COST;
            auto library = MakeLibrary({}, 10000000);
            library->id = "costs";
            Host host(library, {}, resources);
            CHECK(host.Call(world, "return archive.exists('data/a.txt')").instructions >= script::FOLDER_ARCHIVE_CALL_COST);
            CHECK(host.Call(world, "storage.write('a', '') return true").instructions >= script::STORAGE_WRITE_COST);
            CHECK(host.Call(world, "return storage.read('a') == ''").instructions >= script::STORAGE_READ_COST);
        }
        // 9. A hook's functions share limits.dispatch: past it the rest aren't called; one stopped
        // by the total (not its own limit) is undone but stays registered
        {
            auto library = MakeLibrary({Module("many", "calls = 0 for i = 1, 10 do events.on('frame', function() calls = calls + 1 "
                                                       "set_flag(i) for j = 1, 1e9 do end end) end return {}")},
                                       100000);
            library->limits.dispatch = 250000;
            Host host(library);
            host.host->BeginFrame();
            const auto first = host.host->CallHook("frame", world);
            CHECK_EQ(first.called, 3);
            CHECK_EQ(first.faults.size(), std::size_t{3});
            CHECK(!first.faults.empty() && Contains(first.faults.back().message, "(lua.yaml limits.dispatch)"));
            CHECK(!world.state.flags[3]);
            // The total is the frame's: spent, no more is called until the next frame
            CHECK_EQ(host.host->CallHook("frame", world).called, 0);
            host.host->BeginFrame();
            const auto second = host.host->CallHook("frame", world);
            CHECK_EQ(second.called, 3);
            host.host->BeginFrame();
            CHECK(host.Call(world, "return calls == 6").kind == Kind::MET);
        }
        // 9b. The frame's Lua conditions share limits.dispatch with its hooks (each entity waiting
        // on one ran a whole limits.instructions a frame): each runs on its own limit or what is
        // left of the total, whichever is less; one stopped by the total is undone and not met, as
        // are those after it (not called); the next frame starts afresh. Logged once an overrun.
        {
            auto library = MakeLibrary({Module("hooked", "events.on('frame', function() hooked = (hooked or 0) + 1 end) return {}")},
                                       100000);
            library->limits.dispatch = 250000;
            Host host(library);
            fake::FakeWorld framed;
            const std::string busy = "busy = (busy or 0) + 1 set_flag(busy) for j = 1, 60000 do end return true";
            const auto where = "entities/behaviours/conditions/Condition201.yaml";
            const auto fn = host.host->Condition(where, busy);
            const auto run = [&](int calls) {
                std::vector<ScriptHost::Outcome> outcomes;
                for (int i = 0; i < calls; ++i)
                {
                    outcomes.push_back(host.host->CallCondition(fn, framed, 0));
                }
                return outcomes;
            };
            for (int frame = 0; frame < 3; ++frame)
            {
                host.host->BeginFrame();
                const auto outcomes = run(40);
                int met = 0;
                int called = 0;
                for (const auto& outcome : outcomes)
                {
                    met += outcome.kind == Kind::MET ? 1 : 0;
                    called += outcome.instructions > 0 ? 1 : 0;
                    CHECK_MSG(outcome.kind == Kind::MET || outcome.kind == Kind::NOT_MET, outcome.message);
                }
                // 4 run whole (60000 and more each), the 5th is stopped by the total, the rest not called
                CHECK_EQ(met, 4);
                CHECK_EQ(called, 5);
                CHECK_EQ(host.host->CallHook("frame", framed).called, 0);
            }
            // The stopped ones' writes undone: 4 flags a frame, 5 calls a frame (Lua's own state kept)
            CHECK(framed.state.flags[4] && !framed.state.flags[5] && framed.state.flags[9] && !framed.state.flags[10]);
            const auto overruns = std::count_if(host.logs.begin(), host.logs.end(), [](const std::string& line) {
                return Contains(line, "Lua calls ran past their 250000 instructions together (lua.yaml limits.dispatch)");
            });
            CHECK_EQ(overruns, 1);
            // A frame within the total: the hook is called; after a second of such frames an
            // overrun is logged again
            host.host->BeginFrame();
            CHECK_EQ(host.host->CallHook("frame", framed).called, 1);
            for (uint64_t frame = 0; frame < script::FRAMES_QUIET; ++frame)
            {
                host.host->BeginFrame();
            }
            run(40);
            CHECK_EQ(std::count_if(host.logs.begin(), host.logs.end(), [](const std::string& line) {
                         return Contains(line, "ran past their 250000 instructions together");
                     }),
                     2);
            // Unlimited: no total
            Host unbounded(MakeLibrary({}, 100000));
            const auto fn2 = unbounded.host->Condition(where, busy);
            int met = 0;
            for (int i = 0; i < 40; ++i)
            {
                met += unbounded.host->CallCondition(fn2, framed, 0).kind == Kind::MET ? 1 : 0;
            }
            CHECK_EQ(met, 40);
        }
        // 10. C work charged nearer its cost: json.encode's floats (their text unchanged),
        // string.unpack's values, yaml.decode's and load's bytes
        {
            Host host(MakeLibrary({}, 100000000));
            CHECK_TEXT(host.Logged(world, "log(json.encode({0.1, 1/3, 1e300, 0.1 + 0.2, -0.0, 100.0, 1e21, 5e-324, 123456.789, -2.5e-7, "
                                          "2^53, 1e15})) return true"),
                       "[0.1,0.3333333333333333,1e+300,0.30000000000000004,-0.0,100.0,1e+21,4.94065645841247e-324,123456.789,"
                       "-2.5e-07,9007199254740992.0,1e+15]");
            const auto cost = [&](const std::string& setup, const std::string& call) {
                const uint64_t base = host.Call(world, setup + " return true").instructions;
                const uint64_t with = host.Call(world, setup + " " + call + " return true").instructions;
                return with - std::min(with, base);
            };
            // Half of each charge (it was a sixteenth: 1 per 16 bytes), so the collector's work in
            // either call doesn't matter
            CHECK(cost("local t = {} for i = 1, 1000 do t[i] = i + 0.5 end", "json.encode(t)") >= 1000 * script::FLOAT_TEXT_COST / 2);
            // string.unpack's 10000 values: 1 each (and the stack they grow), 23498 in all; charged
            // before only (its bytes, the stack's growth) it was 13497
            CHECK(cost("local f, d = string.rep('b', 10000), string.rep('\\0', 10000)", "string.unpack(f, d)") >= 18000);
            CHECK(cost("local s = string.rep('# comment\\n', 1000) .. 'a: 1'", "yaml.decode(s)") >= 5000);
            CHECK(cost("local s = 'return ' .. string.rep('1+', 5000) .. '1'", "load(s)") >= 5000);
        }
        // 11. limits.memory holds for a block that grows (a table's array part doubling was let
        // through whenever the heap was under the cap: up to twice the cap)
        {
            auto library = MakeLibrary({}, std::nullopt);
            Host host(library);
            const auto full = host.Call(world, "filler = {} for i = 1, 20 do filler[i] = string.rep(string.rep('f', 1024), 1024) .. i end "
                                               "peak = 0 local t = {} for i = 1, 1e9 do t[i] = i if i % 4096 == 0 then "
                                               "peak = math.max(peak, collectgarbage('count') * 1024) end end return true");
            CHECK(full.kind == Kind::FAULT && Contains(full.message, "ran out of the scripts' memory"));
            CHECK_TEXT(host.Logged(world, "filler = nil log(peak > 0, peak <= 0x4000000) return true"), "true true");
        }
        // 12. Storage: the folders a removal empties go (else a loop of new names left folders
        // without bound); a read holds no more than it reserved
        {
            namespace fs = std::filesystem;
            const fs::path root = fs::temp_directory_path() /
                                  ("dds520_lua_review_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            {
                auto storage = std::make_shared<script::FileStorage>(root, Limit(100), Limit(3));
                auto library = MakeLibrary({}, 10000000);
                library->id = "folders";
                script::ScriptResources resources;
                resources.open_storage = [storage](std::string_view, Limit, Limit) { return storage; };
                Host host(library, {}, resources);
                CHECK(host.Call(world, "for i = 1, 20 do storage.write('d' .. i .. '/e/f', 'x') storage.remove('d' .. i .. '/e/f') end "
                                       "storage.write('kept/f', 'x') storage.write('kept/g', 'y') storage.remove('kept/f') "
                                       "return #storage.list() == 1")
                          .kind == Kind::MET);
                CHECK(!fs::exists(root / "d1") && fs::exists(root / "kept" / "g"));
            }
            std::error_code ignored;
            fs::remove_all(root, ignored);
            auto library = MakeLibrary({}, 10000000);
            library->id = "growing";
            library->limits.memory = 0x180000;
            script::ScriptResources resources;
            resources.open_storage = [](std::string_view, Limit, Limit) { return std::make_shared<GrowingStorage>(); };
            Host host(library, {}, resources);
            const auto read = host.Call(world, "return #storage.read('x') > 0");
            CHECK_MSG(read.kind == Kind::FAULT && Contains(read.message, "ran out of the scripts' memory"), read.message);
        }
    }

    // The third review of 2026-12-23: debug.getlocal's dead slots, and archive paths that name a
    // drive on Windows
    void ReviewThree()
    {
        // 1. A Lua frame's "(temporary)" slots past its live values hold what earlier C calls left
        // there: lauxlib's buffer box (string.rep's), whose __gc frees whatever pointer it is given
        // (boxgc({}) crashed, boxgc(player) freed an address made of a handle's bytes), the host's
        // light userdata, metatables and handle cache. getlocal gives Lua's own slots' names with
        // nil, never their values; named locals and varargs read as stock.
        {
            fake::FakeWorld world;
            Host host(MakeLibrary({}, 10000000));
            const std::string scan = R"(
                local found, named, scanned, boxgc = {}, {}, 0, nil
                local trap = setmetatable({}, {__index = function()
                  for level = 2, 3 do
                    for n = 1, 255 do
                      local name, v = debug.getlocal(level, n)
                      if not name then break end
                      scanned = scanned + 1
                      if name:sub(1, 1) == '(' and v ~= nil then found[#found + 1] = name .. '=' .. type(v) end
                      if name == 'alpha' then named[#named + 1] = tostring(v) end
                      if type(v) == 'userdata' then
                        local mt = getmetatable(v)
                        if type(mt) == 'table' and type(rawget(mt, '__gc')) == 'function' then boxgc = rawget(mt, '__gc') end
                      end
                    end
                  end
                  return 0
                end})
                local function v_rep() string.rep('x', 70000); local _ = trap.k; local a,b,c,d,e,f,g,h,i,j,k,l,m,n2,o,p = 1 end
                local function v_mt() getmetatable(player); local _ = trap.k; local a,b,c,d,e,f,g,h,i,j,k,l,m,n2,o,p = 1 end
                local function v_ent() entity(1); local _ = trap.k; local a,b,c,d,e,f,g,h,i,j,k,l,m,n2,o,p = 1 end
                local function v_alpha() local alpha = 'A' string.rep('y', 70000) local _ = trap.k end
                v_rep() v_mt() v_ent() v_alpha()
                log(#found, table.concat(found, ' '), table.concat(named, ','), scanned > 40, type(boxgc))
                return true)";
            CHECK_TEXT(host.Logged(world, scan), "0  A true nil");
            // A dead coroutine's frame (a runtime error in Lua code), by thread
            CHECK_TEXT(host.Logged(world, "local co = coroutine.create(function() local x = 1 string.rep('x', 70000) "
                                          "local y = {} .. 1 end) coroutine.resume(co) local held = 0 "
                                          "for n = 1, 255 do local name, v = debug.getlocal(co, 0, n) if not name then break end "
                                          "if name:sub(1, 1) == '(' and v ~= nil then held = held + 1 end end "
                                          "log(held, debug.getlocal(co, 0, 1)) return true"),
                       "0 x 1");
            // Varargs and named locals as stock; Lua's own slots named, their values nil; setlocal refused on them
            CHECK_TEXT(host.Logged(world, "local function f(...) return debug.getlocal(1, -1) end log(f('va')) return true"), "(vararg) va");
            CHECK_TEXT(host.Logged(world, "local function f() for i = 1, 1 do return debug.getlocal(1, 1) end end "
                                          "log(select('#', f()), f()) return true"),
                       "2 (for state) nil");
            CHECK_HAS(host.Logged(world, "local t = setmetatable({}, {__index = function() debug.setlocal(2, 1, nil) end}) "
                                         "local function f() string.rep('x', 70000) local _ = t.k end f() return true"),
                      "is Lua's own (temporary): only named locals can be set");
        }
        // The buffer box's metatable hides itself (lauxlib.c's edit): getmetatable gives false,
        // never its __gc
        {
            // A bare state has no host: the host's check of a stopped call (which reads the
            // state's host) is off while it lives
            const auto stopped = dds520_stopped;
            dds520_stopped = nullptr;
            lua_State* L = luaL_newstate();
            luaL_Buffer buffer;
            luaL_buffinitsize(L, &buffer, 100000); // past LUAL_BUFFERSIZE: a box on the stack
            CHECK(lua_type(L, -1) == LUA_TUSERDATA);
            const int type = luaL_getmetafield(L, -1, "__metatable");
            CHECK_MSG(type == LUA_TBOOLEAN && !lua_toboolean(L, -1), std::string("__metatable: ") + lua_typename(L, type));
            if (type != LUA_TNIL)
            {
                lua_pop(L, 1);
            }
            luaL_pushresultsize(&buffer, 0);
            lua_close(L);
            dds520_stopped = stopped;
        }
        // 2. A path with ':' isn't an archive path: on Windows "C:/x" and "C:x" name a drive, and
        // a folder archive's path appended to it would leave the folder (as "//server/share" and
        // "\\?\x" would, already refused by their '/' and '\')
        {
            fake::FakeWorld world;
            Archive archive;
            for (const char* path : {"C:/x", "a:b", "C:x", "lua/C:/m.lua", "C:/m.lua"})
            {
                archive.files[path] = "return 'drive'";
            }
            Host host(MakeLibrary(), {}, archive.Resources());
            for (const char* path : {"C:/x", "a:b", "C:x", "//server/share", "\\\\\\\\?\\\\x", "lua/C:/m.lua"})
            {
                for (const char* call : {"read", "exists", "size", "list"})
                {
                    const auto outcome = host.Call(world, std::string("archive.") + call + "('" + path + "') return true");
                    CHECK_MSG(outcome.kind == Kind::FAULT && Contains(outcome.message, "isn't an archive path"),
                              std::string(call) + " " + path + ": " + outcome.message);
                }
            }
            // A package.path template that names a drive finds nothing
            CHECK_TEXT(host.Logged(world, "package.path = 'C:/?.lua;lua/C:/?.lua' log(pcall(require, 'm')) return true").substr(0, 6),
                       "false ");
        }
    }

    // The fourth review of 2026-12-23: frames frozen by work the budget charged too little (a long
    // path on a folder archive, package's template expansion, string.format's digits), and a
    // one-shot hook dropped by the frame's total
    void ReviewFour()
    {
        fake::FakeWorld world;
        // 1. An archive path is at most MAX_ARCHIVE_PATH bytes and MAX_ARCHIVE_PARTS parts: a
        // folder archive checks each part on the disk (a 20000-part path cost 48 ms a call, charged
        // as one), and package's candidates are checked before the archive is asked
        {
            Archive archive;
            archive.files["lua/m.lua"] = "return 'm'";
            Host host(MakeLibrary({}, 10000000), {}, archive.Resources());
            std::string parts;
            for (std::size_t n = 0; n < script::MAX_ARCHIVE_PARTS; ++n)
            {
                parts += "a/";
            }
            const std::string bytes(script::MAX_ARCHIVE_PATH, 'b');
            CHECK_TEXT(host.Logged(world, "log(archive.exists('" + parts.substr(0, parts.size() - 1) + "'), archive.exists('" + bytes +
                                              "')) return true"),
                       "false false");
            for (const std::string& path : {parts + "x", bytes + "b", std::string("lua/") + bytes})
            {
                for (const char* call : {"read", "exists", "size", "list"})
                {
                    const auto outcome = host.Call(world, std::string("archive.") + call + "('" + path + "') return true");
                    CHECK_MSG(outcome.kind == Kind::FAULT && Contains(outcome.message, "isn't an archive path") &&
                                  Contains(outcome.message, "at most 1024 bytes and 32 parts"),
                              std::string(call) + ": " + outcome.message);
                }
            }
            const std::size_t asked = archive.size_calls;
            CHECK_TEXT(host.Logged(world, "package.path = '" + parts + "?.lua;" + bytes + "?' log(pcall(require, 'm')) return true")
                           .substr(0, 6),
                       "false ");
            CHECK_EQ(archive.size_calls, asked);
            CHECK_TEXT(host.Logged(world, "package.path = 'lua/?.lua' log(require('m')) return true"), "m lua/m.lua");
        }
        // 2. package.searchpath's and require's expansions are counted before they are built: a
        // name times a replacement (or a template's '?'s times a name) longer than an archive path
        // names no file (20000 by 20000 bytes took seconds and 400 MB, outside limits.memory);
        // what was tried is capped; a NUL is a path's byte (it cut the template short)
        {
            Archive archive;
            archive.files["lua/m.lua"] = "return 'm'";
            Host host(MakeLibrary({}, 10000000), {}, archive.Resources());
            const std::clock_t start = std::clock();
            CHECK_TEXT(host.Logged(world, "local found, tried = package.searchpath(('.'):rep(20000), '?', '.', ('/'):rep(20000)) "
                                          "log(found, tried) return true"),
                       "nil \n\tno file '?' (longer than an archive path can be)");
            CHECK_HAS(host.Logged(world, "log(package.searchpath(('x'):rep(2000), ('?'):rep(2000))) return true"),
                      "(longer than an archive path can be)");
            CHECK_HAS(host.Logged(world, "package.path = ('?'):rep(20000) log(pcall(require, ('x'):rep(20000))) return true"),
                      "(longer than an archive path can be)");
            CHECK_TEXT(host.Logged(world, "log(package.searchpath('m', 'lua/?.lua;' .. ('?'):rep(2000)), "
                                          "package.searchpath('lua.m', 'x.?;?.lua', '.', '/')) return true"),
                       "lua/m.lua lua/m.lua");
            CHECK_TEXT(host.Logged(world, "local _, tried = package.searchpath('m', ('a;'):rep(100000)) log(#tried <= 4096 + 100) "
                                          "return true"),
                       "true");
            CHECK_MSG(Seconds(start) < 2.0, std::to_string(Seconds(start)) + " s");
            CHECK_TEXT(host.Logged(world, "log(package.searchpath('m', 'lua/?.lua\\0x')) return true").substr(0, 4), "nil ");
            CHECK_TEXT(host.Logged(world, "package.path = 'lua/?.lua\\0' log(pcall(require, 'm')) return true").substr(0, 6), "false ");
        }
        // 3. string.format's decimal conversions charged by the digits they write (a %.99f of
        // 1e308, 408 digits through the C library's multi-precision path, cost 24 instructions:
        // a budget of them took 10 s)
        {
            Host host(MakeLibrary({}, 100000000));
            // The least of a few calls each: a step of the collector (charged by what it walks)
            // lands in one call or another as the heap grows (API 10's ai table moved one into the
            // short format's)
            const auto cost = [&](const std::string& call) {
                uint64_t base = UINT64_MAX, with = UINT64_MAX;
                for (int i = 0; i < 4; ++i)
                {
                    base = std::min(base, host.Call(world, "local x = 1e308 return true").instructions);
                    with = std::min(with, host.Call(world, "local x = 1e308 " + call + " return true").instructions);
                }
                return with - std::min(with, base);
            };
            CHECK(cost("string.format('%.99f', x)") >= (99 + 309 - script::FORMAT_FREE_DIGITS) * script::FORMAT_DIGIT_COST);
            CHECK(cost("string.format('%5.1f', -x)") >= (1 + 309 - script::FORMAT_FREE_DIGITS) * script::FORMAT_DIGIT_COST);
            CHECK(cost("string.format('%-+#099.99e %%', x)") >= (100 - script::FORMAT_FREE_DIGITS) * script::FORMAT_DIGIT_COST);
            {
                const uint64_t small = cost("string.format('%d %.3f %g %s', 1, 2.5, x, 'a')");
                CHECK_MSG(small < 50, "a short format costs " + std::to_string(small));
            }
            CHECK_TEXT(host.Logged(world, "log(#string.format('%.99f', 1e308), string.format('%5.1f|%.3e', 2.3, 1234.6)) return true"),
                       "409   2.3|1.235e+03");
        }
        // 4. room_load, room_leave and session_start (events that don't come again) each have a
        // whole limits.dispatch of their own: the frame's conditions spending its total dropped a
        // room_leave. What one ran counts to the frame's total afterwards.
        {
            auto library = MakeLibrary({Module("once", "events.on('room_leave', function() for i = 1, 20000 do end left = (left or 0) + 1 end) "
                                                       "events.on('room_load', function() for i = 1, 200000 do end loaded = (loaded or 0) + 1 end) "
                                                       "return {}")},
                                       1000000);
            library->limits.dispatch = 250000;
            Host host(library);
            const auto fn = host.host->Condition("entities/behaviours/conditions/Condition201.yaml",
                                                 "for j = 1, 60000 do end return true");
            host.host->BeginFrame();
            for (int i = 0; i < 10; ++i)
            {
                host.host->CallCondition(fn, world, 0);
            }
            CHECK(host.host->CallCondition(fn, world, 0).instructions == 0); // the frame's total spent
            const auto left = host.host->CallHook("room_leave", world, std::vector<int64_t>{1});
            CHECK_EQ(left.called, 1);
            CHECK(left.faults.empty());
            CHECK(host.host->CallCondition(fn, world, 0).instructions == 0); // still spent
            // A room_load that runs most of a total: the frame's conditions get what is left of it
            host.host->BeginFrame();
            const auto loaded = host.host->CallHook("room_load", world, std::vector<int64_t>{2});
            CHECK_EQ(loaded.called, 1);
            CHECK(loaded.faults.empty());
            const auto after = host.host->CallCondition(fn, world, 0);
            CHECK_MSG(after.kind == Kind::NOT_MET && after.instructions > 0 && after.instructions < 60000,
                      std::to_string(after.instructions));
            host.host->BeginFrame();
            CHECK_TEXT(host.Logged(world, "log(left, loaded) return true"), "1 1");
        }
    }

    // API 3: a lua: room action's body (ScriptHost::RoomAction, CallRoomAction): function(room,
    // original_room), its lines the text's, kept by where; its budget room_spawn's
    // (limits.hooks.room_spawn); a world not over the spawn records refuses the spawn-time writes;
    // one-shot dispatches (BeginOneShot) share one total, which a one-shot hook inside shares too
    void RoomActions()
    {
        fake::FakeWorld world;
        auto library = MakeLibrary({Module("spawn", "events.on('room_spawn', function() for i = 1, 6000 do end log('hook') end) return {}")});
        library->limits.hooks["room_spawn"] = 20000;
        library->limits.dispatch = 10000;
        Host host(library);
        const std::string where = "rooms/room_actions.yaml: entry 3 (room Room001)";
        const auto body = host.host->RoomAction(where, "log(room, original_room)\nreturn");
        const int64_t args[] = {5, 9};
        host.host->BeginFrame();
        CHECK(host.host->CallRoomAction(body, world, args).kind == Kind::MET);
        CHECK(!host.logs.empty() && host.logs.back() == "Lua: 5 9");
        // Kept by where: the same text gives it back, another (or a condition's) is refused
        CHECK_EQ(host.host->RoomAction(where, "log(room, original_room)\nreturn").ref, body.ref);
        bool refused = false;
        try
        {
            host.host->Condition(where, "log(room, original_room)\nreturn");
        }
        catch (const script::ScriptError& e)
        {
            refused = Contains(e.what(), "compiled before with another text");
        }
        CHECK(refused);
        // A syntax error names its line (the text's), a fault too, undone
        std::string syntax;
        try
        {
            host.host->RoomAction("rooms/room_actions.yaml: entry 4 (room Room001)", "log('a')\nlocal = 1");
        }
        catch (const script::ScriptError& e)
        {
            syntax = e.what();
        }
        CHECK_HAS(syntax, "line 2");
        const auto fault = host.host->CallRoomAction(
            host.host->RoomAction("rooms/room_actions.yaml: entry 5 (room Room001)", "set_flag(1)\nerror('broken')"), world, args);
        CHECK(fault.kind == Kind::FAULT);
        CHECK_HAS(fault.message, "room_actions.yaml: entry 5 (room Room001) (Lua) line 2: broken");
        CHECK(!world.state.flags[1]);
        // A world that isn't over the spawn records (here a FakeWorld) refuses the spawn-time writes
        const auto moved = host.host->CallRoomAction(
            host.host->RoomAction("rooms/room_actions.yaml: entry 6 (room Room001)", "entity(0).x = 1"), world, args);
        CHECK(moved.kind == Kind::FAULT);
        CHECK_HAS(moved.message, "entity.x is set only as the room's entities spawn");
        CHECK_HAS(host.Call(world, "entity(0):retype{type = 1, graphic = 1, height = 1, rotation_and_size = 0} return true").message,
                  "entity:retype is set only as the room's entities spawn");
        CHECK_HAS(host.Call(world, "game.playback = 1 return true").message, "game.playback, which this engine doesn't keep yet (playback, lua_state)");
        CHECK_HAS(host.Call(world, "return game.playback == 0").message, "game.playback, which this engine doesn't keep yet (playback)");
        CHECK_HAS(host.Call(world, "game.play_input(0) return true").message, "game.play_input, which this engine doesn't keep yet (playback, lua_state)");
        CHECK_HAS(host.Call(world, "return game.playback_owner").message, "game.playback_owner, which this engine doesn't keep yet (playback)");
        // limits.dispatch: the frame's calls spend it; a one-shot dispatch has a whole total of its
        // own, shared by its calls (the room_spawn hook's CallHook inside too); then counts to the frame's
        const auto loop = host.host->RoomAction("rooms/room_actions.yaml: entry 7 (room Room001)", "for i = 1, 6000 do end");
        host.host->BeginFrame();
        CHECK(host.host->CallRoomAction(loop, world, args).kind == Kind::MET);
        const auto starved = host.host->CallRoomAction(loop, world, args);
        CHECK(starved.kind == Kind::NOT_MET);
        CHECK_HAS(starved.message, "limits.dispatch");
        host.host->BeginOneShot();
        CHECK(host.host->CallRoomAction(loop, world, args).kind == Kind::MET);
        const std::size_t logged = host.logs.size();
        const auto hook = host.host->CallHook("room_spawn", world, args);
        CHECK(hook.called == 1 && hook.faults.size() == 1);
        CHECK(host.logs.size() > logged && Contains(host.logs.back(), "(undone; called again next time)"));
        host.host->EndOneShot();
        CHECK(host.host->HasHook("room_spawn"));
        CHECK(host.host->CallRoomAction(loop, world, args).kind == Kind::NOT_MET);
        // Without the one-shot open, the hook has a whole total of its own
        CHECK(host.host->CallHook("room_spawn", world, args).faults.empty());
        CHECK_EQ(host.logs.back(), std::string("Lua: hook"));
        // A one-shot inside a frame gives the frame back what it had spent before: 6000 of 10000
        // then, the next 6000 are stopped by the total
        const auto small_body = host.host->RoomAction("rooms/room_actions.yaml: entry 8 (room Room001)", "local x = 1");
        host.host->BeginFrame();
        CHECK(host.host->CallRoomAction(loop, world, args).kind == Kind::MET);
        host.host->BeginOneShot();
        CHECK(host.host->CallRoomAction(small_body, world, args).kind == Kind::MET);
        host.host->EndOneShot();
        const auto after_one_shot = host.host->CallRoomAction(loop, world, args);
        CHECK(after_one_shot.kind == Kind::NOT_MET && after_one_shot.instructions > 0);
        CHECK_HAS(after_one_shot.message, "(lua.yaml limits.dispatch)");
        // Its messages' name: the short name given (else where's file part), cut short to fit Lua's
        // chunk names, "(Lua)" and the line kept
        const std::string long_name = "room_actions.yaml: entry 9 (room " + std::string(60, 'R') + ")";
        host.host->BeginFrame();
        const auto named = host.host->CallRoomAction(host.host->RoomAction("rooms/room_actions.yaml in /a/b.zip: entry 9", "\nerror('x')",
                                                                           long_name),
                                                     world, args);
        CHECK_HAS(named.message, long_name.substr(0, 50) + "... (Lua) line 2: x");
        const auto short_named = host.host->CallRoomAction(
            host.host->RoomAction("rooms/room_actions.yaml in /a/b.zip: entry 10", "error('y')", "room_actions.yaml: entry 10 (room A)"),
            world, args);
        CHECK_HAS(short_named.message, "room_actions.yaml: entry 10 (room A) (Lua) line 1: y");
        std::string compile;
        try
        {
            host.host->RoomAction("rooms/room_actions.yaml in /a/b.zip: entry 11", "\nlocal = 1", "room_actions.yaml: entry 11 (room A)");
        }
        catch (const script::ScriptError& e)
        {
            compile = e.what();
        }
        CHECK_HAS(compile, "room_actions.yaml: entry 11 (room A) (Lua) line 2: ");
        // Its own budget: limits.hooks.room_spawn
        auto tight = MakeLibrary();
        tight->limits.hooks["room_spawn"] = 300;
        Host small(tight);
        const auto runaway = small.host->CallRoomAction(small.host->RoomAction(where, "while true do end"), world, args);
        CHECK(runaway.kind == Kind::FAULT);
        CHECK_HAS(runaway.message, "ran past its 300 instructions (lua.yaml limits.hooks.room_spawn)");
        CHECK_HAS(small.Call(world, "events.on('room_spawn', print) events.on('tick', print) return true").message,
                  "no hook 'tick'");
    }

    // The golden digest: what must be the same on every platform (run_wasm_golden.sh runs this
    // on the web build). A change to Lua, the sandbox or the host that changes it is a change to
    // how scripts behave.
    const char* const GOLDEN_SCRIPT = R"(
        local h = 0
        local function fold(text)
            for i = 1, #text do h = (h * 31 + string.byte(text, i)) & 0xFFFFFFFF end
        end
        local t = {}
        for i = 1, 40 do t['key' .. i] = i t[i * 7] = 'v' .. i end
        local keys = {}
        for k in pairs(t) do keys[#keys + 1] = tostring(k) end
        table.sort(keys)
        fold(table.concat(keys, ','))
        local records = {}
        for i = 1, 5000 do records[i] = {id = i, key = -(i % 50)} end
        table.sort(records, function(a, b) if a.key ~= b.key then return a.key < b.key end return a.id < b.id end)
        local ids = {}
        for i = 1, #records, 97 do ids[#ids + 1] = records[i].id end
        fold(table.concat(ids, ','))
        fold(string.format('%5d|%-4x|%X|%o|%q|%s|%.6g|%a', -12, 255, 3054, 8, 'a"b\n', tostring(nil), 1 / 3, 0.5))
        fold(tostring(math.mininteger) .. tostring(math.maxinteger) .. tostring(-7 // 2) .. tostring(7 % -3) .. tostring(2^53))
        fold(string.format('%.17g %.17g %.17g', math.sqrt(2), 0.1 + 0.2, 1e300 * 10))
        math.randomseed(42)
        fold(tostring(math.random(1000)) .. tostring(math.random(1000)))
        local depth = 0
        local function down() depth = depth + 1 down() end
        local ok, message = pcall(down)
        fold(tostring(depth) .. message)
        local function nest(n) local fine, v = pcall(nest, n + 1) if fine then return v end return n end
        fold(tostring(nest(0)))
        fold(json.encode({a = {1, 2, 3}, b = 'x', c = 1.25}) .. tostring(json.decode('[1, 2.5e3]')[2]))
        local long = string.rep('abc', 100)
        local function count(...) return select('#', ...) end
        local keyed = {[long] = 1}
        fold(tostring(count(table.unpack(keys))) .. tostring(long < long .. 'x') .. tostring(keyed[string.rep('abc', 100)]))
        local co = coroutine.wrap(function(a) local b = coroutine.yield(a + 1) return b * 2 end)
        fold(tostring(co(1)) .. tostring(co(5)))
        log(string.format('%08x', h), depth, #keys)
        return true)";

    std::string Golden(ScriptHost::Options options = {})
    {
        fake::FakeWorld world;
        options.random_seed = 7;
        auto library = MakeLibrary({}, 100000000);
        library->limits.memory = 0x10000000; // the default: the recursion's stack fits
        Host host(library, options);
        const auto outcome = host.Call(world, GOLDEN_SCRIPT);
        fake::FakeWorld runaway;
        Host budget(MakeLibrary({}, 1000), options);
        budget.Call(runaway, "local n = 0\nwhile true do\n  n = n + 1\n  sound(n & 0xFF)\nend");
        return (host.logs.empty() ? std::string("(no log: ") + outcome.message + ")" : host.logs.back()) + " | " +
               std::to_string(outcome.instructions) + " instructions | budget stop " + std::to_string(runaway.sound_calls);
    }

    void Determinism()
    {
        const std::string golden = Golden();
        std::printf("golden: %s\n", golden.c_str());
        CHECK_EQ(golden, std::string(GOLDEN));
        CHECK_EQ(Golden({.gc_stress = true, .record = false, .random_seed = {}}), golden);
        // Two hosts, with and without collections before each call, recording: the same outcomes,
        // records and counts
        const auto run = [](ScriptHost::Options options)
        {
            fake::FakeWorld world;
            options.random_seed = 3;
            Host host(MakeLibrary({Module("lib.near", "local M = {}\nfunction M.near(a, b) return math.abs(a.x - b.x) <= 1 end\nreturn M")}),
                      options);
            std::string out;
            for (int frame = 0; frame < 20; ++frame)
            {
                world.Set(world::PLAYER, world::Field::X, frame);
                const auto outcome = host.Call(world, "local near = require('lib.near').near\n"
                                                      "local hits = {} for e in entities() do if near(player, e) then hits[#hits + 1] = e.slot end end\n"
                                                      "if #hits > 0 then vars.n = (vars.n + #hits) & 0xFF sound(random(64)) end\n"
                                                      "seen_frames = (seen_frames or 0) + math.random(3)\n"
                                                      "return #hits > 1");
                out += std::to_string(static_cast<int>(outcome.kind)) + ":" + std::to_string(outcome.instructions) + ";";
                for (const std::string& line : host.host->LastRecord())
                {
                    out += line + ",";
                }
            }
            return out + std::to_string(world.state.rng);
        };
        const std::string plain = run({.gc_stress = false, .record = true, .random_seed = {}});
        CHECK_EQ(run({.gc_stress = true, .record = true, .random_seed = {}}), plain);
        CHECK(Contains(plain, "entity(0).x=10"));
    }
}

const char* const GOLDEN = "Lua: e390f6fa 999980 80 | 6774276 instructions | budget stop 199";

namespace
{
    // (API 12) Bodies run as coroutines (ScriptHost::StartBody): yield and resume across frames, each
    // segment all or nothing, a fault ends the body, a segment's budget per kind, the blocking calls
    // only from the body itself, cutscene.start's requests undone with a failed call
    void Bodies()
    {
        using Request = ScriptHost::BodyCall::Request;
        using BodyKind = ScriptHost::BodyKind;
        fake::FakeWorld world;
        auto library = MakeLibrary({Module("observe", "events.on('cutscene', function(id) for i = 1, 3000 do end log('hook', id) end) return {}")});
        library->limits.cutscenes[7] = 3000;
        library->limits.hooks["cutscene"] = 1000;
        library->limits.cutscene_frames = 600;
        library->limits.item_frames = 30;
        Host host(library);
        ScriptHost::BodyInfo info;
        info.kind = BodyKind::CUTSCENE;
        info.id = 9;
        // Across frames: its locals kept, each blocking call asking for what it waits on
        const auto fn = host.host->CutsceneBody("cutscenes/Cutscene009.yaml",
                                                "local n = 0\nset_flag(1)\ncutscene.wait(5)\nn = n + 1\nset_flag(2)\n"
                                                "local yes = cutscene.dialogue(0x12)\nlog(n, yes)\ncutscene.wait(3)\n");
        int body = host.host->StartBody(fn, info);
        CHECK(body != 0);
        ScriptHost::BodyCall call;
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET);
        CHECK(call.request.kind == Request::Kind::WAIT && call.request.value == 5);
        CHECK(world.state.flags[1] && !world.state.flags[2]);
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET);
        CHECK(call.request.kind == Request::Kind::DIALOGUE && call.request.value == 0x12 && world.state.flags[2]);
        CHECK(host.host->ResumeBody(body, world, call, true).kind == Kind::MET);
        CHECK(call.request.kind == Request::Kind::WAIT && call.request.value == 3);
        CHECK(!host.logs.empty() && host.logs.back() == "Lua: 1 true");
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET);
        CHECK(call.request.kind == Request::Kind::END && !call.request.flag);
        host.host->EndBody(body);
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::FAULT);
        // A segment's fault: its writes undone, the segments' before it kept; the body's chunk and line
        info.id = 8;
        body = host.host->StartBody(host.host->CutsceneBody("cutscenes/Cutscene008.yaml", "set_flag(3)\ncutscene.wait(1)\nset_flag(4)\nerror('broken')"), info);
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET && world.state.flags[3]);
        const auto broken = host.host->ResumeBody(body, world, call);
        CHECK(broken.kind == Kind::FAULT);
        CHECK_HAS(broken.message, "Cutscene008.yaml (Lua) line 4: broken");
        CHECK(world.state.flags[3] && !world.state.flags[4]);
        CHECK(call.request.kind == Request::Kind::END && call.effects.empty());
        host.host->EndBody(body);
        // A segment's budget: limits.cutscenes.<id>, each segment its own (two of 2000 iterations
        // pass under 3000, one of 4000 doesn't)
        info.id = 7;
        body = host.host->StartBody(host.host->CutsceneBody("cutscenes/Cutscene007.yaml",
                                                            "for i = 1, 2000 do end\ncutscene.wait(1)\nfor i = 1, 2000 do end\ncutscene.wait(1)\n"
                                                            "for i = 1, 4000 do end"),
                                    info);
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET);
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET);
        const auto spent = host.host->ResumeBody(body, world, call);
        CHECK(spent.kind == Kind::FAULT);
        CHECK_HAS(spent.message, "limits.cutscenes.7");
        host.host->EndBody(body);
        // limits.hooks.cutscene budgets only the observe hook: a body of 3000 iterations (no limit of
        // its own: limits.instructions) runs, the hook's 3000 don't
        info.id = 10;
        body = host.host->StartBody(host.host->CutsceneBody("cutscenes/Cutscene010.yaml", "for i = 1, 3000 do end log('body')"), info);
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET);
        CHECK(!host.logs.empty() && host.logs.back() == "Lua: body");
        host.host->EndBody(body);
        const int64_t hook_args[] = {10, 0};
        const auto hook = host.host->CallHook("cutscene", world, hook_args);
        CHECK(hook.called == 1 && hook.faults.size() == 1 && Contains(hook.faults[0].message, "limits.hooks.cutscene"));
        // wait_until: a frame, then the test, until it holds
        body = host.host->StartBody(
            host.host->CutsceneBody("cutscenes/Cutscene011.yaml", "local k = 0\ncutscene.wait_until(function() k = k + 1 return k == 3 end)\nlog('k', k)"), info);
        int frames = 0;
        while (host.host->ResumeBody(body, world, call).kind == Kind::MET && call.request.kind == Request::Kind::WAIT)
        {
            frames += static_cast<int>(call.request.value);
        }
        CHECK_EQ(frames, 3);
        CHECK(call.request.kind == Request::Kind::END && host.logs.back() == "Lua: k 3");
        host.host->EndBody(body);
        // The blocking calls: only from the body (not a coroutine of its own), not outside one
        body = host.host->StartBody(host.host->CutsceneBody("cutscenes/Cutscene012.yaml", "coroutine.wrap(function() cutscene.wait(1) end)()"), info);
        CHECK_HAS(host.host->ResumeBody(body, world, call).message, "not inside a coroutine of the script's own");
        host.host->EndBody(body);
        // (API 16) cutscene.swap_appearance: two entities of the room, at once (what follows in the
        // segment sees it done), the player refused as either, a handle from a room since left too
        fake::FakeWorld swapper(3, world::GAME_STATE | world::MEMORY | world::LUA_STATE);
        body = host.host->StartBody(host.host->CutsceneBody("cutscenes/Cutscene017.yaml",
                                                            "kept = entity(0)\ncutscene.swap_appearance(entity(0), entity(2))\nset_flag(5)\ncutscene.wait(1)\n"
                                                            "set_flag(6)\ncutscene.swap_appearance(entity(1), entity(2))\nerror('no')"),
                                    info);
        CHECK(host.host->ResumeBody(body, swapper, call).kind == Kind::MET && call.request.kind == Request::Kind::WAIT);
        CHECK(swapper.state.swaps == (std::vector<std::pair<int, int>>{{0, 2}}) && call.effects.empty());
        CHECK(host.host->ResumeBody(body, swapper, call).kind == Kind::FAULT);
        CHECK(swapper.state.swaps == (std::vector<std::pair<int, int>>{{0, 2}}) && !swapper.state.flags[6]);
        host.host->EndBody(body);
        swapper.state.story[static_cast<std::size_t>(world::Story::ROOM_SERIAL)] += 1;
        int file = 18;
        for (const auto& [args, message] : std::initializer_list<std::pair<const char*, const char*>>{
                 {"player, entity(0)", "swaps two entities: not the player"},
                 {"entity(0), player", "swaps two entities: not the player"},
                 {"kept, entity(1)", "is a handle from a room since left"},
                 {"entity(1), kept", "is a handle from a room since left"},
                 {"0, 1", "bad argument #1"},
                 {"entity(0)", "bad argument #2"},
                 {"entity(0), entity(7)", "bad argument #2"}})
        {
            body = host.host->StartBody(host.host->CutsceneBody("cutscenes/Cutscene0" + std::to_string(file++) + ".yaml", std::string("cutscene.swap_appearance(") + args + ")"), info);
            const auto refused = host.host->ResumeBody(body, swapper, call);
            CHECK_MSG(refused.kind == Kind::FAULT, args);
            CHECK_HAS(refused.message, message);
            host.host->EndBody(body);
        }
        CHECK_EQ(swapper.state.swaps.size(), std::size_t{1});
        body = host.host->StartBody(host.host->CutsceneBody("cutscenes/Cutscene030.yaml", "cutscene.swap_appearance(entity(0), entity(1))"), info);
        const auto unkept = host.host->ResumeBody(body, world, call);
        CHECK(unkept.kind == Kind::UNSUPPORTED && unkept.missing == world::LUA_STATE);
        host.host->EndBody(body);
        ScriptHost::BodyInfo item_body = info;
        item_body.kind = BodyKind::ITEM;
        body = host.host->StartBody(host.host->CutsceneBody("items/item_use.yaml", "cutscene.swap_appearance(entity(0), entity(1))"), item_body);
        CHECK(host.host->ResumeBody(body, swapper, call).kind == Kind::FAULT);
        host.host->EndBody(body);
        CHECK_EQ(swapper.state.swaps.size(), std::size_t{1});
        // (API 15) cutscene.dialogue past the archive's table (the engine gives its size): an error
        // with the body's line; cutscene.say's {keep = true} the request's flag (not kept: false)
        host.host->SetCutsceneDialogues(340);
        body = host.host->StartBody(host.host->CutsceneBody("cutscenes/Cutscene014.yaml", "cutscene.dialogue(339)\ncutscene.dialogue(340)"), info);
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET && call.request.kind == Request::Kind::DIALOGUE && call.request.value == 339);
        CHECK_HAS(host.host->ResumeBody(body, world, call, true).message,
                  "line 2: cutscene.dialogue: no cutscene dialogue 340 (dialogue/cutscene_dialogue.yaml has 340)");
        host.host->EndBody(body);
        host.host->SetCutsceneDialogues(std::nullopt);
        body = host.host->StartBody(host.host->CutsceneBody("cutscenes/Cutscene015.yaml", "cutscene.say('a', {keep = true})\ncutscene.say('b', {keep = false})\n"
                                                                                           "cutscene.say('c', {})\ncutscene.dialogue(340)\ncutscene.say('d', {kept = true})"),
                                    info);
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET && call.request.kind == Request::Kind::SAY && call.request.flag);
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET && call.request.kind == Request::Kind::SAY && !call.request.flag);
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET && call.request.kind == Request::Kind::SAY && !call.request.flag);
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET && call.request.kind == Request::Kind::DIALOGUE && call.request.value == 340);
        CHECK_HAS(host.host->ResumeBody(body, world, call, false).message, "cutscene.say: kept isn't one of its keys");
        host.host->EndBody(body);
        body = host.host->StartBody(host.host->CutsceneBody("cutscenes/Cutscene016.yaml", "cutscene.say('a', {keep = 1})"), info);
        CHECK_HAS(host.host->ResumeBody(body, world, call).message, "cutscene.say: keep is a boolean");
        host.host->EndBody(body);
        CHECK_HAS(host.Call(world, "cutscene.wait(1) return true").message, "wait is only for a body run as a coroutine");
        CHECK_HAS(host.Call(world, "cutscene.say('x') return true").message, "cutscene.say is only for a Lua: cutscene");
        // The other requests, and the non-blocking calls' effects in order
        body = host.host->StartBody(host.host->CutsceneBody("cutscenes/Cutscene013.yaml",
                                                            "cutscene.redraw() cutscene.friday{next = 3}\ncutscene.fade{out = 'white'}\n"
                                                            "cutscene.say('Hi')\ncutscene.run(4)\n"
                                                            "cutscene.load_room{room = 600, x = 10, y = 12}\ncutscene.abandon()"),
                                    info);
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET);
        CHECK(call.request.kind == Request::Kind::FADE && call.request.text == "white" && !call.request.flag);
        CHECK(call.effects.size() == 2 && call.effects[0].kind == ScriptHost::BodyCall::Effect::Kind::REDRAW &&
              call.effects[1].a == -1 && call.effects[1].b == 3);
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET && call.request.kind == Request::Kind::SAY && call.request.text == "Hi" &&
              !call.request.flag);
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET && call.request.kind == Request::Kind::RUN && call.request.value == 4);
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET && call.request.kind == Request::Kind::LOAD_ROOM &&
              call.request.fields.size() == 3 && call.request.text == "fade_in");
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET && call.request.kind == Request::Kind::END && call.request.flag);
        host.host->EndBody(body);
        CHECK_HAS(host.Call(world, "cutscene.fade{out = 'dark', ['in'] = 'dark'} return true").message, "is only for");
        // cutscene.start: any call's, taken by the engine; a failed call's undone with it
        CHECK(host.Call(world, "cutscene.start(5) return true").kind == Kind::MET);
        CHECK(host.Call(world, "cutscene.start(6) error('no')").kind == Kind::FAULT);
        const std::vector<int64_t> started = host.host->TakeStartedCutscenes();
        CHECK(started.size() == 1 && started[0] == 5);
        CHECK(host.host->TakeStartedCutscenes().empty());
        CHECK_HAS(host.Call(world, "cutscene.start(512) return true").message, "cutscene.start takes 0 to 511");
        host.host->SetRunningCutscene(274);
        CHECK_TEXT(host.Logged(world, "log(cutscene.running) return true"), "274");
        host.host->SetRunningCutscene(std::nullopt);
        CHECK_TEXT(host.Logged(world, "log(cutscene.running) return true"), "nil");
        // An item pass as a body: its item.* effects per segment, its wait; limits.item_frames is
        // the engine's to count (BodyFrames)
        ScriptHost::ItemCall item;
        item.item = 52;
        ScriptHost::BodyInfo item_info;
        item_info.kind = BodyKind::ITEM;
        item_info.id = 52;
        item_info.item = &item;
        body = host.host->StartBody(host.host->ItemPass("items/use/Item052.yaml Pre", "item.message(3) cutscene.wait(2) item.message(item.id)"), item_info);
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET && call.request.kind == Request::Kind::WAIT && call.request.value == 2);
        CHECK(item.effects.size() == 1 && item.effects[0].value == 3);
        item.effects.clear();
        CHECK(host.host->ResumeBody(body, world, call).kind == Kind::MET && call.request.kind == Request::Kind::END);
        CHECK(item.effects.size() == 1 && item.effects[0].value == 52);
        host.host->EndBody(body);
        CHECK(host.host->BodyFrames(BodyKind::ITEM) == script::Limit(30) && host.host->BodyFrames(BodyKind::CUTSCENE) == script::Limit(600));
    }
}

int main()
{
    Language();
    Budget();
    Memory();
    Finalizers();
    Modules();
    Files();
    Exceptions();
    Results();
    Api();
    Hooks();
    Session();
    PerInstruction();
    Coroutines();
    ToStrings();
    FinalizerHooks();
    StickyCatchPoints();
    Debug();
    PackageTable();
    DataFormats();
    FileStorage();
    LogRate();
    Nesting();
    Hardening();
    ReviewTwo();
    ReviewThree();
    ReviewFour();
    RoomActions();
    Determinism();
    Bodies();
    std::printf("lua_host_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed ? 1 : 0;
}
