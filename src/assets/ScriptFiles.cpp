#include "ScriptFiles.h"
#include "AssetFiles.h"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iterator>
#include <locale>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace ScriptFiles
{
    namespace
    {
        using script::Problem;
        using script::ScriptError;
        using script::ScriptLibrary;

        [[noreturn]] void Fail(const std::string& message, int line = 0)
        {
            throw ScriptError({Problem{MANIFEST, line, message}});
        }

        int LineOf(const YAML::Node& node)
        {
            return node.Mark().is_null() ? 0 : node.Mark().line + 1;
        }

        std::string KeyList(std::initializer_list<const char*> keys)
        {
            std::string known;
            for (const char* name : keys)
            {
                known += (known.empty() ? "" : ", ") + std::string(name);
            }
            return known;
        }

        // A map whose keys are among keys (none twice); those in required must be there
        void CheckKeys(const YAML::Node& node, std::initializer_list<const char*> keys, const std::string& where,
                       std::initializer_list<const char*> required = {})
        {
            if (!node.IsMap())
            {
                Fail(where + " must be a map (its keys: " + KeyList(keys) + ")", LineOf(node));
            }
            std::set<std::string> seen;
            for (const auto& item : node)
            {
                const std::string key = item.first.Scalar();
                if (std::find_if(keys.begin(), keys.end(), [&](const char* known) { return key == known; }) == keys.end())
                {
                    Fail(where + " has an unknown key, " + key + " (its keys: " + KeyList(keys) + ")", LineOf(item.first));
                }
                if (!seen.insert(key).second)
                {
                    Fail(where + " has " + key + " twice", LineOf(item.first));
                }
            }
            for (const char* key : required)
            {
                if (!seen.count(key))
                {
                    Fail(where + " lacks " + key, LineOf(node));
                }
            }
        }

        // An integer, decimal or 0x hex, with an optional '-', in [minimum, maximum]
        int64_t RequireInt(const YAML::Node& node, const std::string& where, int64_t minimum, int64_t maximum)
        {
            const std::string text = node.IsScalar() ? node.Scalar() : std::string();
            std::size_t i = 0;
            const bool negative = !text.empty() && text[0] == '-';
            i += negative ? 1 : 0;
            int base = 10;
            if (text.size() > i + 2 && text[i] == '0' && (text[i + 1] == 'x' || text[i + 1] == 'X'))
            {
                base = 16;
                i += 2;
            }
            uint64_t value = 0;
            bool ok = i < text.size();
            bool too_long = false; // every character a digit, the number past 2^63
            for (; ok && i < text.size(); ++i)
            {
                const char c = text[i];
                int digit = 99;
                if (c >= '0' && c <= '9')
                {
                    digit = c - '0';
                }
                else if (c >= 'a' && c <= 'f')
                {
                    digit = c - 'a' + 10;
                }
                else if (c >= 'A' && c <= 'F')
                {
                    digit = c - 'A' + 10;
                }
                // value * base + digit stays within 2^63 (a longer number is out of range)
                ok = digit < base && value <= ((uint64_t{1} << 63) - static_cast<uint64_t>(digit)) / static_cast<uint64_t>(base);
                too_long = digit < base && !ok;
                value = value * static_cast<uint64_t>(base) + static_cast<uint64_t>(digit);
            }
            for (; too_long && i < text.size(); ++i)
            {
                const char c = text[i];
                too_long = base == 16 ? std::isxdigit(static_cast<unsigned char>(c)) != 0 : (c >= '0' && c <= '9');
            }
            if (!ok)
            {
                Fail(where + (too_long ? " is " + text + ": it must be " + std::to_string(minimum) + " to " + std::to_string(maximum)
                                          : " must be an integer (decimal or 0x hex), not '" + text + "'"),
                     LineOf(node));
            }
            if (!negative && value > static_cast<uint64_t>(INT64_MAX))
            {
                Fail(where + " is " + text + ": it must be " + std::to_string(minimum) + " to " + std::to_string(maximum),
                     LineOf(node));
            }
            const int64_t number = negative ? static_cast<int64_t>(0 - value) : static_cast<int64_t>(value);
            if (number < minimum || number > maximum)
            {
                Fail(where + " is " + text + ": it must be " + std::to_string(minimum) + " to " + std::to_string(maximum),
                     LineOf(node));
            }
            return number;
        }

        // A limit: a positive integer, or unlimited
        script::Limit RequireLimit(const YAML::Node& node, const std::string& where)
        {
            if (node.IsScalar() && node.Scalar() == "unlimited")
            {
                return std::nullopt;
            }
            return static_cast<uint64_t>(RequireInt(node, where + " (a positive integer, or unlimited)", 1, INT64_MAX));
        }

        // A float: YAML's (a decimal or an integer), locale-independent
        double RequireFloat(const YAML::Node& node, const std::string& where)
        {
            const std::string text = node.IsScalar() ? node.Scalar() : std::string();
            std::istringstream stream(text);
            stream.imbue(std::locale::classic());
            double value = 0;
            stream >> value;
            if (text.empty() || stream.fail() || !stream.eof() || !std::isfinite(value))
            {
                Fail(where + " must be a finite number, not '" + text + "'", LineOf(node));
            }
            return value;
        }

        bool IsModuleName(const std::string& name)
        {
            std::size_t start = 0;
            const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
            while (true)
            {
                const std::size_t dot = name.find('.', start);
                const std::string segment = name.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
                if (segment.empty() || !letter(segment[0]) ||
                    !std::all_of(segment.begin(), segment.end(),
                                 [&](char c) { return letter(c) || (c >= '0' && c <= '9') || c == '-'; }))
                {
                    return false;
                }
                if (dot == std::string::npos)
                {
                    return true;
                }
                start = dot + 1;
            }
        }

        // A limit (RequireLimit) that must leave the scripts' VM room to start, if it is memory's
        script::Limit RequireLimitOf(const YAML::Node& node, const std::string& where, std::string_view key)
        {
            const script::Limit limit = RequireLimit(node, where);
            // At least what the VM needs to start (its libraries): 1 MiB
            if (key == "memory" && limit && *limit < 0x100000)
            {
                Fail(where + " is " + std::to_string(*limit) + ": the scripts' VM needs at least 0x100000 (1 MiB)", LineOf(node));
            }
            return limit;
        }

        // The limits lua.yaml and the player's ceiling share (script::CEILING_KEYS: instructions,
        // dispatch, load, memory, log: {bytes, messages, per_second}, storage: {bytes, files} or
        // storage: bytes) from node (a map whose keys were checked) into out (a
        // ScriptLibrary::Limits or a Ceiling), each given; where names node in messages ("limits")
        template <typename Out> void ReadLimitValues(const YAML::Node& node, Out& out, const std::string& where)
        {
            for (const script::CeilingKey& key : script::CEILING_KEYS)
            {
                const std::string name(key.name);
                const std::size_t dot = name.find('.');
                const std::string group = name.substr(0, dot);
                const YAML::Node value = node[group];
                if (!value)
                {
                    continue;
                }
                script::Limit Out::*member = nullptr;
                if constexpr (std::is_same_v<Out, script::Ceiling>)
                {
                    member = key.ceiling;
                }
                else
                {
                    member = key.limit;
                    if (!member)
                    {
                        continue; // (a ceiling's alone: frames)
                    }
                }
                if (dot == std::string::npos)
                {
                    out.*member = RequireLimitOf(value, where + ": " + name, name);
                }
                else if (group == "storage" && value.IsScalar())
                {
                    // A number alone: the bytes
                    if (name == "storage.bytes")
                    {
                        out.*member = RequireLimit(value, where + ": storage");
                    }
                }
                else
                {
                    const std::string field = name.substr(dot + 1);
                    if (group == "log")
                    {
                        CheckKeys(value, {"bytes", "messages", "per_second"}, where + ": log");
                    }
                    else
                    {
                        CheckKeys(value, {"bytes", "files"}, where + ": storage");
                    }
                    if (const YAML::Node item = value[field])
                    {
                        out.*member = RequireLimit(item, where + ": " + group + ": " + field);
                    }
                }
            }
        }

        // A mod's id: its storage area's folder name, the same on every platform
        // The storage area's folder name (mods/<id>/): not a Windows device's name, which would open
        // the device rather than a folder
        bool IsModId(const std::string& id)
        {
            const bool device = id == "con" || id == "prn" || id == "aux" || id == "nul" ||
                                (id.size() == 4 && (id.starts_with("com") || id.starts_with("lpt")) && id[3] >= '0' && id[3] <= '9');
            return !id.empty() && id.size() <= 64 && !device &&
                   std::all_of(id.begin(), id.end(), [](char c) {
                       return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
                   }) &&
                   id[0] != '-';
        }
    }

    std::string DefaultManifest()
    {
        std::ostringstream text;
        text << "# The archive's Lua scripts: engine only, never written to a ROM or the disassembly (docs/lua_api.md)\n"
             << "api: " << script::API_LEVEL
             << "                    # the API level the scripts need: an engine with a lower one refuses them\n"
             << "# id: my-mod              # the mod's name: its storage area (storage.*), [a-z0-9_-], at most 64\n"
             << "limits:                   # each optional: a positive integer, or unlimited\n"
             << "  instructions: " << DEFAULT_INSTRUCTIONS
             << "  # VM instructions one call may run (C work charged too): one more faults it\n"
             << "  dispatch: " << script::ScriptLibrary::Limits{}.dispatch.value_or(0)
             << "      # the same, for all of a frame's Lua calls together (its conditions and hooks)\n"
             << "  load: " << script::ScriptLibrary::Limits{}.load.value_or(0)
             << "         # the same, for each module's top level (at the session's start, or when required)\n"
             << "  memory: 0x" << std::hex << std::uppercase << DEFAULT_MEMORY << std::dec
             << "      # bytes the session's Lua heap may hold (" << (DEFAULT_MEMORY >> 20) << " MiB)\n"
             << "  log: {bytes: " << script::ScriptLibrary::Limits{}.log_bytes.value_or(0)
             << ", messages: " << script::ScriptLibrary::Limits{}.log_messages.value_or(0)
             << ", per_second: " << script::ScriptLibrary::Limits{}.log_per_second.value_or(0)
             << "}  # a message's bytes; messages a call, and all calls a second, may log\n"
             << "  storage: {bytes: 0x" << std::hex << std::uppercase << script::ScriptLibrary::Limits{}.storage_bytes.value_or(0)
             << std::dec << ", files: " << script::ScriptLibrary::Limits{}.storage_files.value_or(0)
             << "}  # the mod's storage area (needs id)\n"
             << "  cutscene_frames: " << script::ScriptLibrary::Limits{}.cutscene_frames.value_or(0)
             << "  # frames a Lua: cutscene may wait in all (cutscene.wait, wait_until)\n"
             << "  item_frames: " << script::ScriptLibrary::Limits{}.item_frames.value_or(0)
             << "      # the same, an item's Lua pass\n"
             << "modules: []               # lua/<a>/<b>.lua as a.b, loaded in this order (require loads one sooner)\n"
             << "variables: {}             # name: {type: bool|u8|u16|u32|i8|i16|i32|f64, lifetime: saved|session|room, "
                "initial: n}\n";
        return text.str();
    }

    std::string ModulePath(const std::string& name)
    {
        std::string path = name;
        std::replace(path.begin(), path.end(), '.', '/');
        return FOLDER + path + ".lua";
    }

    script::ScriptLibrary ReadScriptLibrary(const AssetFiles& files, const FlagNames& flag_names)
    {
        const auto bytes = files.Read(MANIFEST);
        if (!bytes)
        {
            Fail(std::string(MANIFEST) + " is missing: export the archive again");
        }
        YAML::Node root;
        try
        {
            root = YAML::Load(std::string(bytes->begin(), bytes->end()));
        }
        catch (const YAML::Exception& e)
        {
            Fail("isn't YAML: " + e.msg, e.mark.is_null() ? 0 : e.mark.line + 1);
        }
        CheckKeys(root, {"api", "id", "limits", "modules", "variables"}, "the manifest", {"api"});
        ScriptLibrary library;
        library.api = static_cast<int>(RequireInt(root["api"], "api", 1, 0x7FFF));
        if (library.api > script::API_LEVEL)
        {
            Fail("api is " + std::to_string(library.api) + ": the scripts need a newer engine (this one has API levels 1 to " +
                     std::to_string(script::API_LEVEL) + ")",
                 LineOf(root["api"]));
        }
        if (const YAML::Node id = root["id"])
        {
            library.id = id.IsScalar() ? id.Scalar() : std::string();
            if (!IsModId(library.id))
            {
                Fail("id '" + library.id + "' isn't a mod id ([a-z0-9_-], at most 64, not starting with '-', not a Windows device's name)", LineOf(id));
            }
        }
        if (const YAML::Node limits = root["limits"])
        {
            CheckKeys(limits,
                      {"instructions", "dispatch", "load", "memory", "log", "storage", "conditions", "hooks", "items", "ai", "cutscenes",
                       "cutscene_frames", "item_frames"},
                      "limits");
            ScriptLibrary::Limits& out = library.limits;
            ReadLimitValues(limits, out, "limits");
            if (const YAML::Node ai = limits["ai"])
            {
                // (API 10) a mod's enemy AI routine's call
                out.ai = RequireLimit(ai, "limits: ai");
            }
            if (const YAML::Node conditions = limits["conditions"])
            {
                if (!conditions.IsMap())
                {
                    Fail("limits: conditions must be a map of condition id: instructions", LineOf(conditions));
                }
                for (const auto& item : conditions)
                {
                    const auto id = static_cast<uint8_t>(RequireInt(item.first, "limits: conditions: a condition id", 0, 255));
                    if (!out.conditions.emplace(id, RequireLimit(item.second, "limits: conditions: " + item.first.Scalar())).second)
                    {
                        Fail("limits: conditions has " + item.first.Scalar() + " twice", LineOf(item.first));
                    }
                }
            }
            if (const YAML::Node hooks = limits["hooks"])
            {
                if (!hooks.IsMap())
                {
                    Fail("limits: hooks must be a map of hook name: instructions", LineOf(hooks));
                }
                for (const auto& item : hooks)
                {
                    const std::string name = item.first.Scalar();
                    if (std::find(script::HOOK_NAMES.begin(), script::HOOK_NAMES.end(), name) == script::HOOK_NAMES.end())
                    {
                        Fail("limits: hooks: '" + name + "' isn't a hook (" + std::string(script::HOOK_LIST) + ")",
                             LineOf(item.first));
                    }
                    if (!out.hooks.emplace(name, RequireLimit(item.second, "limits: hooks: " + name)).second)
                    {
                        Fail("limits: hooks has " + name + " twice", LineOf(item.first));
                    }
                }
            }
            // (API 12) The bodies run as coroutines: a segment's instructions per Lua cutscene, and
            // the frames each kind may wait
            if (const YAML::Node cutscenes = limits["cutscenes"])
            {
                if (!cutscenes.IsMap())
                {
                    Fail("limits: cutscenes must be a map of cutscene id: instructions", LineOf(cutscenes));
                }
                for (const auto& item : cutscenes)
                {
                    const auto id = static_cast<uint16_t>(RequireInt(item.first, "limits: cutscenes: a cutscene id", 0, 511));
                    if (!out.cutscenes.emplace(id, RequireLimit(item.second, "limits: cutscenes: " + item.first.Scalar())).second)
                    {
                        Fail("limits: cutscenes has " + item.first.Scalar() + " twice", LineOf(item.first));
                    }
                }
            }
            for (const auto& [key, member] : {std::pair{"cutscene_frames", &script::ScriptLibrary::Limits::cutscene_frames},
                                              std::pair{"item_frames", &script::ScriptLibrary::Limits::item_frames}})
            {
                if (const YAML::Node frames = limits[key])
                {
                    out.*member = RequireLimit(frames, std::string("limits: ") + key);
                }
            }
            if (const YAML::Node items = limits["items"])
            {
                if (!items.IsMap())
                {
                    Fail("limits: items must be a map of item id: instructions", LineOf(items));
                }
                for (const auto& item : items)
                {
                    const auto id = static_cast<uint8_t>(RequireInt(item.first, "limits: items: an item id", 0, 63));
                    if (!out.items.emplace(id, RequireLimit(item.second, "limits: items: " + item.first.Scalar())).second)
                    {
                        Fail("limits: items has " + item.first.Scalar() + " twice", LineOf(item.first));
                    }
                }
            }
        }

        const YAML::Node modules = root["modules"] ? root["modules"] : YAML::Node(YAML::NodeType::Sequence);
        if (!modules.IsSequence())
        {
            Fail("modules must be a list of module names (a.b for lua/a/b.lua)", LineOf(modules));
        }
        std::set<std::string> module_names;
        for (const YAML::Node& node : modules)
        {
            const std::string name = node.IsScalar() ? node.Scalar() : std::string();
            if (!IsModuleName(name))
            {
                Fail("modules: '" + name + "' isn't a module name ([A-Za-z_][A-Za-z0-9_-]* parts joined by '.', as lib.cells for "
                     "lua/lib/cells.lua)",
                     LineOf(node));
            }
            if (!module_names.insert(name).second)
            {
                Fail("modules: " + name + " is listed twice", LineOf(node));
            }
            ScriptLibrary::Module module{name, ModulePath(name), {}};
            const auto text = files.Read(module.path);
            if (!text)
            {
                Fail("modules: " + name + "'s file, " + module.path + ", is missing", LineOf(node));
            }
            module.text.assign(text->begin(), text->end());
            library.modules.push_back(std::move(module));
        }

        const YAML::Node variables = root["variables"] ? root["variables"] : YAML::Node(YAML::NodeType::Map);
        if (!variables.IsMap())
        {
            Fail("variables must be a map of name: {type, lifetime, initial}", LineOf(variables));
        }
        std::set<std::string> variable_names;
        for (const auto& item : variables)
        {
            ScriptLibrary::Variable variable;
            variable.name = item.first.Scalar();
            const std::string where = "variables: " + variable.name;
            if (const std::string problem = script::VariableNameProblem(variable.name); !problem.empty())
            {
                Fail(where + " " + problem, LineOf(item.first));
            }
            if (!variable_names.insert(variable.name).second)
            {
                Fail(where + " is declared twice", LineOf(item.first));
            }
            const YAML::Node& node = item.second;
            CheckKeys(node, {"type", "lifetime", "initial"}, where, {"type", "lifetime", "initial"});
            const std::string type = node["type"].IsScalar() ? node["type"].Scalar() : std::string();
            if (!script::FindType(type, variable.type))
            {
                Fail(where + ": type '" + type + "' isn't one of bool, u8, u16, u32, i8, i16, i32, f64", LineOf(node["type"]));
            }
            const std::string lifetime = node["lifetime"].IsScalar() ? node["lifetime"].Scalar() : std::string();
            if (lifetime == "saved")
            {
                variable.lifetime = world::Lifetime::SAVED;
            }
            else if (lifetime == "session")
            {
                variable.lifetime = world::Lifetime::SESSION;
            }
            else if (lifetime == "room")
            {
                variable.lifetime = world::Lifetime::ROOM;
            }
            else
            {
                Fail(where + ": lifetime '" + lifetime + "' isn't one of saved, session, room", LineOf(node["lifetime"]));
            }
            int64_t minimum = 0;
            int64_t maximum = 0;
            script::TypeRange(variable.type, minimum, maximum);
            const YAML::Node initial = node["initial"];
            if (variable.type == ScriptLibrary::Variable::Type::F64)
            {
                variable.initial = script::FloatBits(RequireFloat(initial, where + ": initial"));
            }
            else if (variable.type == ScriptLibrary::Variable::Type::BOOL && initial.IsScalar() &&
                (initial.Scalar() == "true" || initial.Scalar() == "false"))
            {
                variable.initial = initial.Scalar() == "true" ? 1 : 0;
            }
            else
            {
                variable.initial = RequireInt(initial, where + ": initial", minimum, maximum);
            }
            library.variables.push_back(std::move(variable));
        }
        for (const auto& [id, name] : flag_names)
        {
            library.flag_names.emplace(name, id);
        }
        script::Check(library);
        return library;
    }

    namespace
    {
        // A refusal of the settings (ScriptError's problems, which name lua.yaml) as the player's:
        // what, then each problem with its line
        [[noreturn]] void RethrowFor(const std::string& what, const script::ScriptError& e)
        {
            std::string text = what;
            for (const script::Problem& problem : e.problems)
            {
                text += (problem.line ? " line " + std::to_string(problem.line) : std::string()) + ": " + problem.message;
            }
            throw std::runtime_error(text);
        }
    }

    void ReadSettings(const std::string& text, script::Ceiling& ceiling)
    {
        try
        {
            YAML::Node root;
            try
            {
                root = YAML::Load(text);
            }
            catch (const YAML::Exception& e)
            {
                Fail("isn't YAML: " + e.msg, e.mark.is_null() ? 0 : e.mark.line + 1);
            }
            if (root.IsNull())
            {
                return; // an empty file: the defaults
            }
            CheckKeys(root, {"lua"}, "the settings");
            if (const YAML::Node lua = root["lua"])
            {
                CheckKeys(lua, {"ceiling"}, "lua");
                if (const YAML::Node limits = lua["ceiling"])
                {
                    CheckKeys(limits, {"instructions", "dispatch", "load", "memory", "log", "storage"}, "lua: ceiling");
                    script::Ceiling read = ceiling;
                    ReadLimitValues(limits, read, "lua: ceiling");
                    ceiling = read;
                }
            }
        }
        catch (const script::ScriptError& e)
        {
            RethrowFor("the settings", e);
        }
    }

    void SetCeilingOption(const std::string& option, script::Ceiling& ceiling)
    {
        const std::size_t equals = option.find('=');
        const std::string key = option.substr(0, equals);
        const std::string value = equals == std::string::npos ? std::string() : option.substr(equals + 1);
        std::string known = "all";
        for (const script::CeilingKey& name : script::CEILING_KEYS)
        {
            known += ", " + std::string(name.name);
        }
        if (equals == std::string::npos || value.empty())
        {
            throw std::runtime_error("--lua-limit " + option + ": give KEY=VALUE (KEY one of " + known +
                                     "; VALUE a positive integer, decimal or 0x hex, or unlimited)");
        }
        if (key == "all")
        {
            if (value != "unlimited")
            {
                throw std::runtime_error("--lua-limit " + option + ": all can only be unlimited (each limit counts its own units)");
            }
            for (const script::CeilingKey& name : script::CEILING_KEYS)
            {
                ceiling.*name.ceiling = std::nullopt;
            }
            return;
        }
        for (const script::CeilingKey& name : script::CEILING_KEYS)
        {
            if (key == name.name)
            {
                try
                {
                    ceiling.*name.ceiling = RequireLimitOf(YAML::Node(value), key, key);
                }
                catch (const script::ScriptError& e)
                {
                    RethrowFor("--lua-limit " + option, e);
                }
                return;
            }
        }
        throw std::runtime_error("--lua-limit " + option + ": " + key + " isn't a limit (" + known + ")");
    }

    script::Ceiling ReadCeiling(const std::vector<std::string>& args, const std::optional<std::filesystem::path>& default_file,
                                const std::function<void(const std::string&)>& log)
    {
        std::optional<std::filesystem::path> named;
        std::vector<std::string> options;
        for (std::size_t i = 0; i < args.size(); ++i)
        {
            const std::string& arg = args[i];
            if ((arg == "--settings" || arg == "--lua-limit") && i + 1 < args.size())
            {
                const std::string& value = args[++i];
                if (arg == "--settings")
                {
                    named = std::filesystem::path(std::u8string(value.begin(), value.end()));
                }
                else
                {
                    options.push_back(value);
                }
            }
            else if (arg.starts_with("--settings="))
            {
                const std::string value = arg.substr(std::string_view("--settings=").size());
                named = std::filesystem::path(std::u8string(value.begin(), value.end()));
            }
            else if (arg.starts_with("--lua-limit="))
            {
                options.push_back(arg.substr(std::string_view("--lua-limit=").size()));
            }
            else
            {
                log("Ignoring the command line's '" + arg + "' (the options: --settings PATH, --lua-limit KEY=VALUE)");
            }
        }
        script::Ceiling ceiling;
        std::error_code ec;
        const std::optional<std::filesystem::path> file =
            named ? named : default_file && std::filesystem::is_regular_file(*default_file, ec) ? default_file : std::nullopt;
        if (file)
        {
            const auto shown = file->u8string();
            const std::string name(shown.begin(), shown.end());
            std::ifstream in(*file, std::ios::binary);
            if (!in)
            {
                log("The settings file " + name + " can't be read: it is skipped");
            }
            else
            {
                const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                try
                {
                    ReadSettings(text, ceiling);
                }
                catch (const std::exception& e)
                {
                    log(std::string(e.what()) + " (" + name + "): the file is skipped");
                }
            }
        }
        for (const std::string& option : options)
        {
            try
            {
                SetCeilingOption(option, ceiling);
            }
            catch (const std::exception& e)
            {
                log(std::string(e.what()) + ": it is skipped");
            }
        }
        return ceiling;
    }

    std::vector<std::string> Arguments(int argc, const char* const argv[])
    {
        std::vector<std::string> args;
        for (int i = 1; i < argc; ++i)
        {
            args.emplace_back(argv[i] ? argv[i] : "");
        }
        return args;
    }

    std::shared_ptr<const script::ScriptLibrary> Ceiled(std::shared_ptr<const script::ScriptLibrary> scripts,
                                                        const script::Ceiling& ceiling,
                                                        const std::function<void(const std::string&)>& log)
    {
        if (!scripts)
        {
            return scripts;
        }
        auto ceiled = std::make_shared<script::ScriptLibrary>(*scripts);
        for (const std::string& message : script::RaisedCeilings(ceiling))
        {
            log(message);
        }
        for (const std::string& message : script::ApplyCeiling(ceiled->limits, ceiling))
        {
            log(message);
        }
        return ceiled;
    }
}
