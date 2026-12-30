// lua_read_test: the archive's Lua as the asset loader reads it (src/assets/ScriptFiles: lua/lua.yaml
// and its modules) from in-memory files, each refusal with its message and line; the exporter's
// manifest read back; the optional limits (T-LIMITS); and script::CheckLuaCondition(s), the load
// check of Lua conditions' bodies (they must compile).
// Needs no ROM or archive.

#include "../collision/Check.h"

#include "assets/AssetFiles.h"
#include "assets/ScriptFiles.h"
#include "script/ScriptLibrary.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace
{
    class MemoryFiles : public AssetFiles
    {
    public:
        std::map<std::string, std::string> files;
        std::optional<std::vector<uint8_t>> Read(const std::string& path) const override
        {
            const auto found = files.find(path);
            if (found == files.end())
            {
                return std::nullopt;
            }
            return std::vector<uint8_t>(found->second.begin(), found->second.end());
        }
        std::string GetName() const override { return "memory"; }
    };

    const FlagNames FLAG_NAMES{{0x3F0, "CRATE_MOVED"}};

    const std::string GOOD = R"(api: 1
limits:
  instructions: 5000
  memory: 0x1000000
modules: [lib.cells, crates]
variables:
  digest: {type: u32, lifetime: session, initial: 0}
  seen: {type: bool, lifetime: room, initial: false}
  level: {type: i8, lifetime: saved, initial: -3}
)";

    MemoryFiles Good()
    {
        MemoryFiles files;
        files.files["lua/lua.yaml"] = GOOD;
        files.files["lua/lib/cells.lua"] = "local M = {}\nfunction M.dist(a, b) return math.abs(a.x - b.x) end\nreturn M\n";
        files.files["lua/crates.lua"] = "local cells = require('lib.cells')\nlocal M = {}\n"
                                        "function M.near(e) return cells.dist(e, player) < 2 end\nreturn M\n";
        // Not listed: never read
        files.files["lua/notes.lua"] = "this isn't Lua";
        return files;
    }

    // The text of the refusal of the files, or "" if they read
    std::string Refusal(const MemoryFiles& files)
    {
        try
        {
            ScriptFiles::ReadScriptLibrary(files, FLAG_NAMES);
            return "";
        }
        catch (const script::ScriptError& e)
        {
            return e.what();
        }
    }

    // Good() with the manifest's text from changed
    std::string RefusalOf(const std::string& manifest)
    {
        MemoryFiles files = Good();
        files.files["lua/lua.yaml"] = manifest;
        return Refusal(files);
    }

    std::string Replace(std::string text, const std::string& from, const std::string& to)
    {
        const auto at = text.find(from);
        if (at == std::string::npos)
        {
            std::printf("test bug: no '%s'\n", from.c_str());
            return text;
        }
        return text.replace(at, from.size(), to);
    }

    bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
}

#define CHECK_TEXT(actual, expected)                                                                                   \
    do                                                                                                                 \
    {                                                                                                                  \
        const std::string actual_ = (actual), expected_ = (expected);                                                 \
        CHECK_MSG(actual_ == expected_, "got \"" + actual_ + "\", expected \"" + expected_ + "\"");                \
    } while (false)

#define CHECK_REFUSED(text, part)                                                                                      \
    do                                                                                                                 \
    {                                                                                                                  \
        const std::string refusal_ = (text);                                                                           \
        CHECK_MSG(Has(refusal_, part), std::string("expected '") + (part) + "' in:\n  " + refusal_);                  \
    } while (false)

int main()
{
    // A good lua/: read in full, unlisted files ignored
    {
        const MemoryFiles files = Good();
        CHECK_TEXT(Refusal(files), "");
        const script::ScriptLibrary library = ScriptFiles::ReadScriptLibrary(files, FLAG_NAMES);
        CHECK_EQ(library.api, 1);
        CHECK(library.limits.instructions == script::Limit(5000));
        CHECK(library.limits.memory == script::Limit(0x1000000));
        CHECK_EQ(library.modules.size(), 2u);
        CHECK(library.modules.size() == 2 && library.modules[0].name == "lib.cells" &&
              library.modules[0].path == "lua/lib/cells.lua" && library.modules[1].name == "crates");
        CHECK_EQ(library.variables.size(), 3u);
        CHECK(library.variables.size() == 3 && library.variables[2].name == "level" && library.variables[2].initial == -3 &&
              library.variables[2].lifetime == world::Lifetime::SAVED);
        CHECK(library.flag_names.size() == 1 && library.flag_names.begin()->second == 0x3F0);
        CHECK(library.id.empty());
        // The limits it doesn't give: the defaults
        CHECK(library.limits.load == script::ScriptLibrary::Limits{}.load);
        CHECK(library.limits.log_messages == script::ScriptLibrary::Limits{}.log_messages);
    }
    // The exporter's manifest, read back: no modules, no variables, the default limits
    {
        MemoryFiles files;
        files.files["lua/lua.yaml"] = ScriptFiles::DefaultManifest();
        CHECK_TEXT(Refusal(files), "");
        const script::ScriptLibrary library = ScriptFiles::ReadScriptLibrary(files, FLAG_NAMES);
        CHECK_EQ(library.api, script::API_LEVEL);
        CHECK(library.limits.instructions == script::Limit(ScriptFiles::DEFAULT_INSTRUCTIONS));
        CHECK(library.limits.memory == script::Limit(ScriptFiles::DEFAULT_MEMORY));
        const script::ScriptLibrary::Limits defaults;
        CHECK(library.limits.load == defaults.load && library.limits.log_bytes == defaults.log_bytes &&
              library.limits.log_messages == defaults.log_messages && library.limits.log_per_second == defaults.log_per_second &&
              library.limits.storage_bytes == defaults.storage_bytes && library.limits.storage_files == defaults.storage_files);
        CHECK(library.limits.dispatch == defaults.dispatch && defaults.dispatch == script::Limit(20000000));
        CHECK(library.limits.cutscene_frames == defaults.cutscene_frames && library.limits.item_frames == defaults.item_frames);
        CHECK(ScriptFiles::DefaultManifest().find("  item_frames: 36000") != std::string::npos);
        CHECK(library.modules.empty() && library.variables.empty());
    }
    // T-LIMITS: only api is needed; every limit can be given, as an integer (to 2^63 - 1) or
    // unlimited; the id, f64 variables, and module names with capitals and '-'
    {
        MemoryFiles files;
        files.files["lua/lua.yaml"] = "api: 2\n";
        CHECK_TEXT(Refusal(files), "");
        files.files["lua/lua.yaml"] = R"(api: 2
id: my-mod_2
limits:
  instructions: unlimited
  load: 0x7FFFFFFFFFFFFFFF
  dispatch: 3000
  memory: unlimited
  log: {bytes: 100, messages: unlimited, per_second: 5}
  storage: {bytes: 0x10000, files: 3}
  conditions: {200: 50, 0x2A: unlimited}
  hooks: {frame: 1000, room_load: unlimited}
  items: {52: 400, 0x3F: unlimited}
modules: [My-Lib.Cells_2]
variables:
  speed: {type: f64, lifetime: session, initial: 1.5}
)";
        files.files["lua/My-Lib/Cells_2.lua"] = "return {}\n";
        CHECK_TEXT(Refusal(files), "");
        const script::ScriptLibrary library = ScriptFiles::ReadScriptLibrary(files, FLAG_NAMES);
        CHECK_TEXT(library.id, "my-mod_2");
        CHECK(!library.limits.instructions && !library.limits.memory && !library.limits.log_messages);
        CHECK(library.limits.load == script::Limit(0x7FFFFFFFFFFFFFFFull));
        CHECK(library.limits.dispatch == script::Limit(3000));
        CHECK(library.limits.log_bytes == script::Limit(100) && library.limits.log_per_second == script::Limit(5));
        CHECK(library.limits.storage_bytes == script::Limit(0x10000) && library.limits.storage_files == script::Limit(3));
        CHECK(library.limits.conditions.size() == 2 && library.limits.conditions.at(200) == script::Limit(50) &&
              !library.limits.conditions.at(0x2A));
        CHECK(library.limits.hooks.size() == 2 && library.limits.hooks.at("frame") == script::Limit(1000));
        CHECK(library.limits.items.size() == 2 && library.limits.items.at(52) == script::Limit(400) && !library.limits.items.at(0x3F));
        CHECK(library.modules.size() == 1 && library.modules[0].path == "lua/My-Lib/Cells_2.lua");
        CHECK(library.variables.size() == 1 && library.variables[0].type == script::ScriptLibrary::Variable::Type::F64 &&
              script::BitsFloat(library.variables[0].initial) == 1.5);
    }
    // (API 12) The bodies' limits: a segment's instructions per Lua cutscene, the frames each kind
    // may wait; and the player's ceiling over them (frames over the two frame limits, instructions
    // over the per-cutscene ones)
    {
        MemoryFiles files;
        files.files["lua/lua.yaml"] = R"(api: 12
limits:
  cutscenes: {274: 4000, 0x1FF: unlimited, 3: 900}
  cutscene_frames: unlimited
  item_frames: 30
)";
        CHECK_TEXT(Refusal(files), "");
        script::ScriptLibrary library = ScriptFiles::ReadScriptLibrary(files, FLAG_NAMES);
        CHECK(library.limits.cutscenes.size() == 3 && library.limits.cutscenes.at(274) == script::Limit(4000) &&
              !library.limits.cutscenes.at(0x1FF) && library.limits.cutscenes.at(3) == script::Limit(900));
        CHECK(!library.limits.cutscene_frames && library.limits.item_frames == script::Limit(30));
        // The defaults: 36000 frames each (10 minutes), under the ceiling's 216000
        const script::ScriptLibrary::Limits defaults;
        CHECK(defaults.cutscene_frames == script::Limit(36000) && defaults.item_frames == script::Limit(36000) &&
              script::Ceiling{}.frames == script::Limit(216000));
        const std::vector<std::string> messages = script::ApplyCeiling(library.limits, script::Ceiling{});
        CHECK_EQ(messages.size(), std::size_t{2});
        CHECK(library.limits.cutscenes.at(0x1FF) == script::Ceiling{}.instructions);
        CHECK(library.limits.cutscene_frames == script::Limit(216000));
        bool cutscene = false, frames = false;
        for (const std::string& message : messages)
        {
            cutscene = cutscene || Has(message, "limits.cutscenes.511 is unlimited (lua.yaml's, or its default), above the player's ceiling of "
                                                "100000000 (instructions)");
            frames = frames || Has(message, "limits.cutscene_frames is unlimited (lua.yaml's, or its default), above the player's ceiling "
                                            "of 216000 (frames)");
        }
        CHECK(cutscene && frames);
        // A lower ceiling: the frames and the bodies' instructions brought down to it
        script::Ceiling low;
        low.frames = 100;
        low.instructions = 1000;
        CHECK_EQ(script::ApplyCeiling(library.limits, low).size(), std::size_t{4});
        CHECK(library.limits.cutscene_frames == script::Limit(100) && library.limits.item_frames == script::Limit(30) &&
              library.limits.cutscenes.at(274) == script::Limit(1000) && library.limits.cutscenes.at(3) == script::Limit(900));
        // The settings' key: frames (no lua.yaml limit of its own)
        script::Ceiling ceiling;
        ScriptFiles::SetCeilingOption("frames=500", ceiling);
        CHECK(ceiling.frames == script::Limit(500));
        CHECK_EQ(script::RaisedCeilings(ceiling).size(), std::size_t{0});
        ScriptFiles::SetCeilingOption("frames=unlimited", ceiling);
        CHECK(!script::RaisedCeilings(ceiling).empty() &&
              Has(script::RaisedCeilings(ceiling)[0], "ceiling of frames (lua.yaml's limits.cutscene_frames and item_frames)"));
        CHECK_REFUSED(RefusalOf(Replace(GOOD, "memory: 0x1000000", "memory: 0x1000000\n  cutscenes: {512: 5}")), "limits: cutscenes: a cutscene id");
        CHECK_REFUSED(RefusalOf(Replace(GOOD, "memory: 0x1000000", "memory: 0x1000000\n  dialogue_frames: 5")),
                      "limits has an unknown key, dialogue_frames");
        CHECK_REFUSED(RefusalOf(Replace(GOOD, "memory: 0x1000000", "memory: 0x1000000\n  item_frames: 0")), "limits: item_frames");
        CHECK_REFUSED(RefusalOf(Replace(GOOD, "memory: 0x1000000", "memory: 0x1000000\n  frames: 5")), "limits has an unknown key, frames");
    }
    // The refusals, each with the manifest's line
    CHECK_REFUSED(Refusal(MemoryFiles{}), "lua/lua.yaml is missing: export the archive again");
    CHECK_REFUSED(RefusalOf("api: [1\n"), "lua/lua.yaml line ");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "api: 1\n", "")), "the manifest lacks api");
    CHECK_REFUSED(RefusalOf(GOOD + "hooks: []\n"), "lua/lua.yaml line 10: the manifest has an unknown key, hooks");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "api: 1", "api: " + std::to_string(script::API_LEVEL + 1))),
                  "lua/lua.yaml line 1: api is " + std::to_string(script::API_LEVEL + 1) + ": the scripts need a newer engine");
    CHECK(RefusalOf(Replace(GOOD, "api: 1", "api: 3")).empty()); // API 3: room_spawn, the spawn-time writes
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "api: 1", "api: 0")), "api is 0: it must be 1 to");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "instructions: 5000", "instructions: 0")), "line 3: limits: instructions (a positive integer, or unlimited) is 0");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "instructions: 5000", "instructions: 5e3")), "must be an integer (decimal or 0x hex), not '5e3'");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "instructions: 5000", "instructions: 0x8000000000000000")), "is 0x8000000000000000: it must be 1 to");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "instructions: 5000", "instructions: forever")), "not 'forever'");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "memory: 0x1000000", "memory: 0xFFFFF")), "the scripts' VM needs at least 0x100000");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "memory: 0x1000000", "memory: 0x1000000\n  hooks: {tick: 5}")), "limits: hooks: 'tick' isn't a hook");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "memory: 0x1000000", "memory: 0x1000000\n  conditions: {256: 5}")), "it must be 0 to 255");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "memory: 0x1000000", "memory: 0x1000000\n  items: {64: 5}")), "limits: items: an item id");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "memory: 0x1000000", "memory: 0x1000000\n  items: {52: 0}")), "limits: items: 52");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "memory: 0x1000000", "memory: 0x1000000\n  items: [52]")), "limits: items must be a map");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "memory: 0x1000000", "memory: 0x1000000\n  log: {lines: 5}")), "limits: log has an unknown key, lines");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "api: 1", "api: 1\nid: My/Mod")), "id 'My/Mod' isn't a mod id");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "[lib.cells, crates]", "[lib.9cells, crates]")), "line 5: modules: 'lib.9cells' isn't a module name");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "[lib.cells, crates]", "[lib.cells, crates, crates]")), "lua/lua.yaml line 5: modules: crates is listed twice");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "[lib.cells, crates]", "[lib.cells, crates, gates]")),
                  "modules: gates's file, lua/gates.lua, is missing");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "type: u32", "type: u64")), "line 7: variables: digest: type 'u64' isn't one of");
    CHECK_TEXT(RefusalOf(Replace(GOOD, "type: u32", "type: f64")), "");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "type: u32, lifetime: session, initial: 0", "type: f64, lifetime: session, initial: x")),
                  "variables: digest: initial must be a finite number, not 'x'");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "lifetime: room", "lifetime: frame")), "variables: seen: lifetime 'frame' isn't one of");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "initial: -3", "initial: -129")), "variables: level: initial is -129: it must be -128 to 127");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "seen: {type: bool, lifetime: room, initial: false}",
                                    "seen: {type: bool, lifetime: room}")),
                  "variables: seen lacks initial");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "  seen:", "  end:")), "variables: end");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "  seen:", "  2x:")), "variables: 2x");
    // T-GLOBAL: a variable may share an API name now (vars.player is its own); globals and
    // floats are the language's
    CHECK_TEXT(RefusalOf(Replace(GOOD, "  seen:", "  player:")), "");
    CHECK_TEXT(RefusalOf(Replace(GOOD, "  seen:", "  dialogue:")), "");
    // A module that doesn't compile, named by its file and line; floats and globals are Lua's
    {
        MemoryFiles files = Good();
        files.files["lua/crates.lua"] = "local M = {}\nfunction M.f() return 1.5 end\nreturn M\n";
        CHECK_TEXT(Refusal(files), "");
        files.files["lua/crates.lua"] = "local M = {}\nfunction M.f() oops = 1 end\nreturn M\n";
        CHECK_TEXT(Refusal(files), "");
        files.files["lua/crates.lua"] = "local M = {}\nfunction M.f() return 1 +\nend\nreturn M\n";
        CHECK_REFUSED(Refusal(files), "lua/crates.lua line 3");
    }

    // A Lua condition's body, checked as the archive loads (the WFC step calls this): it must
    // compile
    {
        const script::ScriptLibrary library = ScriptFiles::ReadScriptLibrary(Good(), FLAG_NAMES);
        const std::string where = "entities/behaviours/conditions/Condition200.yaml";
        const auto problems = [&](const std::string& text) {
            std::string all;
            for (const script::Problem& problem : script::CheckLuaCondition(library, where, text))
            {
                all += problem.Text() + "\n";
            }
            return all;
        };
        CHECK_TEXT(problems("local near = require('crates').near\nreturn near(self) and flag('CRATE_MOVED')\n"), "");
        CHECK_TEXT(problems("return self.x > 1.5\n"), "");
        CHECK_TEXT(problems("seen = true\nreturn true\n"), "");
        CHECK_REFUSED(problems("\nreturn self.x >\n"), "line 3");
        CHECK_REFUSED(problems("return (\n"), where);
        // Several at once: each one's problems, naming its file, in their order; none for those
        // that can run
        const std::vector<script::ConditionText> texts = {
            {"entities/behaviours/conditions/Condition200.yaml", "return true\n"},
            {"entities/behaviours/conditions/Condition201.yaml", "\nreturn self.x >\n"},
            {"entities/behaviours/conditions/Condition202.yaml", "return flag('CRATE_MOVED')\n"},
            {"entities/behaviours/conditions/Condition203.yaml", "oops = = 1\nreturn true\n"}};
        const std::vector<script::Problem> batch = script::CheckLuaConditions(library, texts);
        CHECK_EQ(batch.size(), std::size_t{2});
        if (batch.size() == 2)
        {
            CHECK_TEXT(batch[0].where, texts[1].where);
            CHECK_EQ(batch[0].line, 3);
            CHECK_TEXT(batch[1].where, texts[3].where);
            CHECK_EQ(batch[1].line, 1);
            CHECK_TEXT(batch[0].Text(), script::CheckLuaCondition(library, texts[1].where, texts[1].text).at(0).Text());
            CHECK_TEXT(batch[1].Text(), script::CheckLuaCondition(library, texts[3].where, texts[3].text).at(0).Text());
        }
    }

    // limits.storage as a number: its bytes, the files the default
    {
        MemoryFiles files;
        files.files["lua/lua.yaml"] = "api: 2\nlimits: {storage: 5000}\n";
        CHECK_TEXT(Refusal(files), "");
        const script::ScriptLibrary library = ScriptFiles::ReadScriptLibrary(files, FLAG_NAMES);
        CHECK(library.limits.storage_bytes == script::Limit(5000) &&
              library.limits.storage_files == script::ScriptLibrary::Limits{}.storage_files);
    }
    // An id that is a Windows device's name would make its storage folder a device
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "api: 1", "api: 1\nid: con")), "id 'con' isn't a mod id");
    CHECK_REFUSED(RefusalOf(Replace(GOOD, "api: 1", "api: 1\nid: lpt1")), "not a Windows device's name");
    CHECK_TEXT(RefusalOf(Replace(GOOD, "api: 1", "api: 1\nid: console")), "");
    // T-ARCH: a folder archive (a mod unpacked with its links) reads nothing through a symbolic
    // link, out of it or even to a file inside, and nothing by a Windows device's name
    {
        namespace fs = std::filesystem;
        const fs::path root = fs::temp_directory_path() /
                              ("dds520_lua_folder_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(root / "lua" / "data");
        std::ofstream(root / "lua" / "data" / "a.txt") << "a";
        fs::create_directory_symlink("/etc", root / "lua" / "link");
        fs::create_symlink(root / "lua" / "data" / "a.txt", root / "lua" / "data" / "inside.txt");
        const FolderFiles folder(root);
        CHECK(folder.IsContained("lua/data/a.txt") && folder.IsContained("lua/data") && folder.IsContained(""));
        CHECK(!folder.IsContained("lua/link/hostname") && !folder.IsContained("lua/link"));
        CHECK(!folder.IsContained("lua/data/inside.txt"));
        CHECK(!folder.IsContained("lua/CON") && !folder.IsContained("lua/nul.txt") && !folder.IsContained("lua/a."));
        CHECK(!folder.IsContained("lua/../../etc/hostname"));
        const auto names = folder.List("lua/data");
        CHECK(names && *names == std::vector<std::string>{"a.txt"});
        CHECK(folder.Size("lua/data/a.txt") == std::optional<std::size_t>(1));
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
    // A folder archive and paths that name a drive or a root: ':' in no part (on Windows "C:/x"
    // appended to the folder replaces it, and the part loop's "C:" adds nothing, so the parts
    // alone looked contained), and Read, Size and List refuse a path with a root ("/x", and on
    // Windows "C:/x", "C:x", "//server/share", "\\?\x"), which would replace the folder
    {
        namespace fs = std::filesystem;
        const std::string stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        const fs::path root = fs::temp_directory_path() / ("dds520_lua_drive_" + stamp);
        const fs::path outside = fs::temp_directory_path() / ("dds520_lua_outside_" + stamp);
        fs::create_directories(root / "lua");
        fs::create_directories(outside / "d");
        std::ofstream(root / "lua" / "a.txt") << "a";
        std::ofstream(outside / "secret.txt") << "secret";
#ifndef _WIN32
        // Here ':' and '\' are a name's: there, they would be a drive and a separator
        fs::create_directories(root / "C:");
        std::ofstream(root / "C:" / "x") << "c";
        std::ofstream(root / "a:b") << "a";
        std::ofstream(root / "\\\\?\\x") << "x";
#endif
        const FolderFiles folder(root);
        for (const char* path : {"C:/x", "C:", "a:b", "C:x", "lua/C:/x", "//server/share", "\\\\?\\x", "lua\\a.txt"})
        {
            CHECK_MSG(!folder.IsContained(path), std::string(path) + " is contained");
        }
        const std::string secret = (outside / "secret.txt").string();
        CHECK(!folder.Read(secret) && !folder.Size(secret) && !folder.List(outside.string()) && !folder.List((outside / "d").string()));
#ifdef _WIN32
        // A drive-relative path ("C:x": a root name, no root directory) names a file from the
        // drive's current folder, not the archive's: the secret by its way from here
        const fs::path here = fs::current_path();
        if (here.root_name() == outside.root_name())
        {
            const std::string drive = outside.root_name().string();
            const std::string secret_from_here = drive + fs::relative(outside / "secret.txt", here).string();
            const std::string folder_from_here = drive + fs::relative(outside / "d", here).string();
            CHECK(!folder.Read(secret_from_here) && !folder.Size(secret_from_here) && !folder.List(folder_from_here));
        }
#endif
        // What the folder has is still read
        CHECK(folder.IsContained("lua/a.txt") && folder.Read("lua/a.txt") == std::optional<std::vector<uint8_t>>(std::vector<uint8_t>{'a'}));
        // A device's name with spaces before its extension is the device on Windows ("con .txt")
        for (const char* path : {"lua/con .txt", "COM1 .x", "lua/nul  .lua", "lua/Aux .yaml"})
        {
            CHECK_MSG(!folder.IsContained(path), std::string(path) + " is contained");
        }
        CHECK(folder.IsContained("lua/cone .txt") && folder.IsContained("lua/a con.txt"));
#ifndef _WIN32
        // List leaves out the names no contained path can name
        std::ofstream(root / "lua" / "CON") << "c";
        std::ofstream(root / "lua" / "con .txt") << "c";
        std::ofstream(root / "lua" / "m.lua.") << "m";
        std::ofstream(root / "lua" / "x:y") << "x";
        std::ofstream(root / "lua" / "b\\c") << "b";
        const auto listed = folder.List("lua");
        CHECK_MSG(listed && *listed == std::vector<std::string>{"a.txt"}, listed ? std::to_string(listed->size()) + " names" : "none");
        const auto top = folder.List("");
        CHECK(top && *top == std::vector<std::string>{"lua/"});
#endif
        std::error_code ignored;
        fs::remove_all(root, ignored);
        fs::remove_all(outside, ignored);
    }
    // The load checks compile within lua.yaml's limits.memory under the ceiling's (a mod asking for
    // unlimited compiled without a cap)
    {
        script::ScriptLibrary library;
        library.api = script::API_LEVEL;
        library.limits.memory = std::nullopt;
        std::string big = "local t = {";
        for (int i = 0; i < 20000; ++i)
        {
            big += "'s" + std::to_string(i) + "',";
        }
        big += "}\nreturn t\n";
        library.modules = {{"big", "lua/big.lua", big}};
        script::Ceiling low;
        low.memory = 0x40000;
        const auto refusal = [&](const script::Ceiling& ceiling) -> std::string {
            try
            {
                script::Check(library, ceiling);
            }
            catch (const script::ScriptError& e)
            {
                return e.what();
            }
            return "";
        };
        CHECK_REFUSED(refusal(low), "ran out of the scripts' memory compiling it");
        CHECK(refusal(script::Ceiling{}).empty());
        const auto problems = script::CheckLuaCondition(library, "entities/behaviours/conditions/Condition200.yaml", big, low);
        CHECK(!problems.empty() && problems[0].message.find("ran out of the scripts' memory") != std::string::npos);
        CHECK(script::CheckLuaCondition(library, "entities/behaviours/conditions/Condition200.yaml", big).empty());
    }

    // The player's ceiling over lua.yaml's limits (docs/lua_api.md, The player's ceiling)
    {
        // The defaults: lua.yaml's defaults (the exporter's manifest's) are all under it
        {
            MemoryFiles files;
            files.files["lua/lua.yaml"] = ScriptFiles::DefaultManifest();
            script::ScriptLibrary library = ScriptFiles::ReadScriptLibrary(files, FLAG_NAMES);
            const script::ScriptLibrary::Limits before = library.limits;
            CHECK(script::ApplyCeiling(library.limits, script::Ceiling{}).empty());
            CHECK(library.limits.instructions == before.instructions && library.limits.memory == before.memory &&
                  library.limits.dispatch == before.dispatch && library.limits.storage_files == before.storage_files);
            script::ScriptLibrary::Limits defaults;
            CHECK(script::ApplyCeiling(defaults, script::Ceiling{}).empty());
        }
        // Each key clamped and named, with what it asked for and the ceiling; under it, kept
        {
            script::ScriptLibrary::Limits limits;
            limits.instructions = std::nullopt;
            limits.dispatch = 5;
            limits.load = 0x7FFFFFFFFFFFFFFF;
            limits.memory = std::nullopt;
            limits.storage_bytes = std::nullopt;
            limits.storage_files = 1000000;
            limits.log_bytes = std::nullopt;
            limits.log_messages = 100000;
            limits.log_per_second = std::nullopt;
            limits.conditions = {{200, std::nullopt}, {201, 50}};
            limits.hooks = {{"frame", 500000000}};
            limits.items = {{52, std::nullopt}, {53, 50}};
            const std::vector<std::string> messages = script::ApplyCeiling(limits, script::Ceiling{});
            CHECK_EQ(messages.size(), std::size_t{11});
            CHECK(!messages.empty() && messages[0] == "Lua: limits.instructions is unlimited (lua.yaml's, or its default), above the "
                                                      "player's ceiling of 100000000 (instructions): it is 100000000");
            bool memory = false, conditions = false, hooks = false, files = false, items = false;
            for (const std::string& message : messages)
            {
                memory = memory || Has(message, "limits.memory is unlimited (lua.yaml's, or its default), above the player's ceiling of 1073741824 (memory)");
                conditions = conditions || Has(message, "limits.conditions.200 is unlimited (lua.yaml's, or its default), above the player's ceiling of "
                                                        "100000000 (instructions)");
                hooks = hooks || Has(message, "limits.hooks.frame is 500000000 (lua.yaml's, or its default), above the player's ceiling of 100000000");
                files = files || Has(message, "limits.storage.files is 1000000 (lua.yaml's, or its default), above the player's ceiling of 65536 (storage.files)");
                items = items || Has(message, "limits.items.52 is unlimited (lua.yaml's, or its default), above the player's ceiling of "
                                              "100000000 (instructions)");
            }
            CHECK(memory && conditions && hooks && files && items);
            const script::Ceiling ceiling;
            CHECK(limits.instructions == ceiling.instructions && limits.dispatch == script::Limit(5) && limits.load == ceiling.load &&
                  limits.memory == ceiling.memory && limits.storage_bytes == ceiling.storage_bytes &&
                  limits.storage_files == ceiling.storage_files && limits.log_bytes == ceiling.log_bytes &&
                  limits.log_messages == ceiling.log_messages && limits.log_per_second == ceiling.log_per_second);
            CHECK(limits.conditions[200] == ceiling.instructions && limits.conditions[201] == script::Limit(50) &&
                  limits.hooks["frame"] == ceiling.instructions);
            CHECK(limits.items[52] == ceiling.instructions && limits.items[53] == script::Limit(50));
        }
        // Lifted: unlimited stays unlimited
        {
            script::Ceiling lifted;
            ScriptFiles::SetCeilingOption("all=unlimited", lifted);
            script::ScriptLibrary::Limits limits;
            limits.instructions = std::nullopt;
            limits.memory = std::nullopt;
            limits.conditions = {{200, std::nullopt}};
            CHECK(script::ApplyCeiling(limits, lifted).empty());
            CHECK(!limits.instructions && !limits.memory && !limits.conditions[200]);
        }
        // The settings file and the options
        {
            script::Ceiling ceiling;
            ScriptFiles::ReadSettings("lua:\n  ceiling:\n    instructions: 5000\n    memory: unlimited\n"
                                      "    log: {bytes: 0x100}\n    storage: 70000\n",
                                      ceiling);
            CHECK(ceiling.instructions == script::Limit(5000) && !ceiling.memory && ceiling.log_bytes == script::Limit(0x100) &&
                  ceiling.storage_bytes == script::Limit(70000) && ceiling.storage_files == script::Ceiling{}.storage_files &&
                  ceiling.dispatch == script::Ceiling{}.dispatch);
            ScriptFiles::ReadSettings("", ceiling); // empty: unchanged
            CHECK(ceiling.instructions == script::Limit(5000));
            ScriptFiles::SetCeilingOption("instructions=unlimited", ceiling);
            ScriptFiles::SetCeilingOption("storage.files=0x10", ceiling);
            ScriptFiles::SetCeilingOption("log.per_second=7", ceiling);
            CHECK(!ceiling.instructions && ceiling.storage_files == script::Limit(16) && ceiling.log_per_second == script::Limit(7));
            const auto refusal = [](auto&& read) -> std::string {
                try
                {
                    read();
                }
                catch (const std::exception& e)
                {
                    return e.what();
                }
                return "";
            };
            script::Ceiling kept;
            CHECK_REFUSED(refusal([&] { ScriptFiles::ReadSettings("lua:\n  ceiling:\n    instructions: 5000\n    memory: 1000\n", kept); }),
                          "the settings line 4: lua: ceiling: memory is 1000: the scripts' VM needs at least 0x100000 (1 MiB)");
            CHECK(kept.instructions == script::Ceiling{}.instructions); // a refused file changes nothing
            CHECK_REFUSED(refusal([&] { ScriptFiles::ReadSettings("lua:\n  ceiling:\n    conditions: {200: 5}\n", kept); }),
                          "line 3: lua: ceiling has an unknown key, conditions");
            CHECK_REFUSED(refusal([&] { ScriptFiles::ReadSettings("lua:\n  ceiling:\n    instructions: lots\n", kept); }),
                          "line 3: lua: ceiling: instructions (a positive integer, or unlimited) must be an integer");
            CHECK_REFUSED(refusal([&] { ScriptFiles::ReadSettings("video: {}\n", kept); }), "the settings has an unknown key, video");
            CHECK_REFUSED(refusal([&] { ScriptFiles::SetCeilingOption("all=5", kept); }), "all can only be unlimited");
            CHECK_REFUSED(refusal([&] { ScriptFiles::SetCeilingOption("hooks=5", kept); }), "hooks isn't a limit");
            CHECK_REFUSED(refusal([&] { ScriptFiles::SetCeilingOption("memory", kept); }), "give KEY=VALUE");
            CHECK_REFUSED(refusal([&] { ScriptFiles::SetCeilingOption("memory=5", kept); }), "the scripts' VM needs at least");
            CHECK_REFUSED(refusal([&] { ScriptFiles::SetCeilingOption("load=0", kept); }), "is 0: it must be 1 to");
            CHECK(kept.memory == script::Ceiling{}.memory && kept.load == script::Ceiling{}.load);
        }
        // The command line: the settings file (--settings PATH, else the default file if it is
        // there), then the options in order; each problem logged and skipped
        {
            namespace fs = std::filesystem;
            const std::string stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
            const fs::path named = fs::temp_directory_path() / ("dds520_settings_" + stamp + ".yaml");
            const fs::path fallback = fs::temp_directory_path() / ("dds520_settings_default_" + stamp + ".yaml");
            std::ofstream(named) << "lua:\n  ceiling:\n    instructions: 5000\n    memory: 0x200000\n    log: {bytes: 10}\n";
            std::ofstream(fallback) << "lua:\n  ceiling:\n    instructions: 6000\n";
            std::vector<std::string> logged;
            const auto log = [&logged](const std::string& message) { logged.push_back(message); };
            const script::Ceiling given = ScriptFiles::ReadCeiling(
                {"--settings", named.string(), "--lua-limit", "memory=unlimited", "--lua-limit=dispatch=0x10000"}, fallback, log);
            CHECK(given.instructions == script::Limit(5000) && !given.memory && given.log_bytes == script::Limit(10) &&
                  given.dispatch == script::Limit(0x10000) && given.load == script::Ceiling{}.load);
            CHECK(logged.empty());
            CHECK(ScriptFiles::ReadCeiling({}, fallback, log).instructions == script::Limit(6000));
            CHECK(ScriptFiles::ReadCeiling({}, fs::path(named).concat(".none"), log).instructions == script::Ceiling{}.instructions);
            CHECK(logged.empty());
            // Problems: the file skipped whole, an option alone, an unknown argument ignored
            std::ofstream(named) << "lua:\n  ceiling:\n    instructions: 5000\n    memory: 7\n";
            const script::Ceiling skipped = ScriptFiles::ReadCeiling(
                {"--settings=" + named.string(), "--lua-limit", "load=lots", "--lua-limit", "log.messages=9", "-psn_0_1"}, fallback, log);
            CHECK(skipped.instructions == script::Ceiling{}.instructions && skipped.load == script::Ceiling{}.load &&
                  skipped.log_messages == script::Limit(9));
            CHECK_EQ(logged.size(), std::size_t{3});
            if (logged.size() == 3)
            {
                CHECK_REFUSED(logged[0], "Ignoring the command line's '-psn_0_1'");
                CHECK_REFUSED(logged[1], "memory is 7: the scripts' VM needs at least 0x100000 (1 MiB)");
                CHECK_REFUSED(logged[1], "the file is skipped");
                CHECK_REFUSED(logged[2], "--lua-limit load=lots: ");
            }
            // main's argc and argv: the program's name left out
            const char* argv[] = {"dds520", "--lua-limit", "storage.files=77", nullptr};
            CHECK(ScriptFiles::Arguments(3, argv) == (std::vector<std::string>{"--lua-limit", "storage.files=77"}));
            CHECK(ScriptFiles::ReadCeiling(ScriptFiles::Arguments(3, argv), std::nullopt, log).storage_files == script::Limit(77));
            std::error_code ignored;
            fs::remove(named, ignored);
            fs::remove(fallback, ignored);
        }
        // Each ceiling the player raised (or a link to the web page did) logged where a mod's
        // limits are ceiled, then each limit clamped; the library itself unchanged
        {
            CHECK(script::RaisedCeilings(script::Ceiling{}).empty());
            script::Ceiling raised;
            ScriptFiles::SetCeilingOption("memory=unlimited", raised);
            ScriptFiles::SetCeilingOption("dispatch=300000000", raised);
            ScriptFiles::SetCeilingOption("instructions=5000", raised); // lowered: not a raise
            const auto raises = script::RaisedCeilings(raised);
            CHECK_EQ(raises.size(), std::size_t{2});
            CHECK(raises.size() == 2 &&
                  raises[0] == "Lua: the player's settings raise the ceiling of dispatch (lua.yaml's limits.dispatch) from 200000000 to 300000000" &&
                  raises[1] == "Lua: the player's settings raise the ceiling of memory (lua.yaml's limits.memory) from 1073741824 to unlimited");
            script::Ceiling all;
            ScriptFiles::SetCeilingOption("all=unlimited", all);
            CHECK_EQ(script::RaisedCeilings(all).size(), std::size(script::CEILING_KEYS));
            auto library = std::make_shared<script::ScriptLibrary>();
            library->limits.memory = std::nullopt;
            std::vector<std::string> logged;
            const auto ceiled = ScriptFiles::Ceiled(library, raised, [&](const std::string& m) { logged.push_back(m); });
            CHECK(ceiled && ceiled->limits.instructions == script::Limit(5000) && !ceiled->limits.memory && !library->limits.memory &&
                  library->limits.instructions == script::ScriptLibrary::Limits{}.instructions);
            CHECK_EQ(logged.size(), std::size_t{3});
            CHECK(logged.size() == 3 && logged[0] == raises[0] && logged[2].find("limits.instructions is 10000000") != std::string::npos);
        }
    }
    std::printf("lua_read_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
