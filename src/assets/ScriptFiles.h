#ifndef _SCRIPT_FILES_H_
#define _SCRIPT_FILES_H_

#include "ArchiveRules.h"
#include "script/ScriptLibrary.h"
#include "state/StateRules.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class AssetFiles;

// The archive's Lua (lua/: docs/assets_format.md, docs/lua_api.md): lua/lua.yaml, the manifest, and
// the modules it lists (lua/<a>/<b>.lua, named a.b). Engine only: never written to a ROM or the
// disassembly, so the exporter writes the manifest with no modules.
namespace ScriptFiles
{
    // The manifest's path in the archive, and the folder of the modules
    constexpr const char* MANIFEST = ArchiveRules::LUA_MANIFEST;
    constexpr const char* FOLDER = "lua/";

    // The exporter's limits (data: an archive may change them; script::ScriptLibrary::Limits has
    // the rest). A real condition runs about 20-200 instructions; a runaway call costs about 40 ms
    // (120 ms on the web) once, before its entity stops. 256 MiB is above what Lua's own stack limit
    // (LUAI_MAXSTACK, 1,000,000 slots) needs with its call list, so a deep recursion stops on Lua's
    // "stack overflow" before the cap.
    constexpr uint64_t DEFAULT_INSTRUCTIONS = ArchiveRules::DEFAULT_INSTRUCTIONS;
    constexpr uint64_t DEFAULT_MEMORY = ArchiveRules::DEFAULT_MEMORY;

    // lua/lua.yaml as the exporter writes it: api script::API_LEVEL, the limits above, no modules
    // and no variables
    std::string DefaultManifest();

    // The module file of a module name ("lib.cells": "lua/lib/cells.lua")
    std::string ModulePath(const std::string& name);

    // lua/lua.yaml read strictly (docs/assets_format.md, lua/: only api required, no unknown key;
    // api 1 to script::API_LEVEL; an id that is a mod id; limits each a positive integer or
    // unlimited; module names [A-Za-z_][A-Za-z0-9_-]* segments joined by '.', unique, each one's
    // file there; variable names Lua identifiers, each initial in its type's range; numbers decimal
    // or 0x hex), then each module's file, then every module compiled (script::Check).
    // flag_names: the state's (state/flag_names.yaml), for flag("NAME"). Throws
    // script::ScriptError, every problem named by its file and line.
    script::ScriptLibrary ReadScriptLibrary(const AssetFiles& files, const FlagNames& flag_names);

    // The player's settings file (docs/lua_api.md, The player's ceiling), its text read over
    // ceiling: YAML, its only key lua, whose only key ceiling holds lua.yaml's limits' keys
    // (instructions, dispatch, load, memory, log: {bytes, messages, per_second}, storage: {bytes,
    // files} or storage: bytes), each optional and read as lua.yaml reads it (a positive integer,
    // decimal or 0x hex, or unlimited; memory at least 1 MiB). An empty file changes nothing.
    // Throws std::runtime_error naming the problem's line; ceiling is then unchanged.
    void ReadSettings(const std::string& text, script::Ceiling& ceiling);
    // One --lua-limit option, KEY=VALUE, over ceiling: KEY a script::CEILING_KEYS name
    // ("instructions", "log.bytes", "storage.files"), VALUE as in the settings file; or
    // all=unlimited, every ceiling lifted. Throws std::runtime_error naming the option.
    void SetCeilingOption(const std::string& option, script::Ceiling& ceiling);
    // The ceiling the engine's command line gives (args: the arguments after the program's name):
    // the defaults (script::Ceiling), then a settings file (--settings PATH, else default_file if
    // it is there), then each --lua-limit KEY=VALUE (SetCeilingOption) in order. Each problem is
    // logged and skipped (a settings file with one is skipped whole, an option alone); an unknown
    // argument is logged and ignored.
    script::Ceiling ReadCeiling(const std::vector<std::string>& args, const std::optional<std::filesystem::path>& default_file,
                                const std::function<void(const std::string&)>& log);
    // main's arguments after the program's name (argv[0]), for ReadCeiling
    std::vector<std::string> Arguments(int argc, const char* const argv[]);
    // scripts with each limit under ceiling (script::ApplyCeiling), null without scripts: each
    // ceiling the player raised (script::RaisedCeilings) logged, then each limit clamped
    std::shared_ptr<const script::ScriptLibrary> Ceiled(std::shared_ptr<const script::ScriptLibrary> scripts,
                                                        const script::Ceiling& ceiling,
                                                        const std::function<void(const std::string&)>& log);
}

#endif // _SCRIPT_FILES_H_
