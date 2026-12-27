#include "ScriptLibrary.h"
#include "HostImpl.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>

namespace script
{
    namespace
    {
        struct TypeInfo
        {
            ScriptLibrary::Variable::Type type;
            std::string_view name;
            int64_t minimum, maximum;
        };
        constexpr TypeInfo TYPES[] = {
            {ScriptLibrary::Variable::Type::BOOL, "bool", 0, 1},
            {ScriptLibrary::Variable::Type::U8, "u8", 0, 0xFF},
            {ScriptLibrary::Variable::Type::U16, "u16", 0, 0xFFFF},
            {ScriptLibrary::Variable::Type::U32, "u32", 0, 0xFFFFFFFF},
            {ScriptLibrary::Variable::Type::I8, "i8", -0x80, 0x7F},
            {ScriptLibrary::Variable::Type::I16, "i16", -0x8000, 0x7FFF},
            {ScriptLibrary::Variable::Type::I32, "i32", -0x80000000LL, 0x7FFFFFFF},
            // Its range is a double's, kept as the bit pattern (FloatBits)
            {ScriptLibrary::Variable::Type::F64, "f64", INT64_MIN, INT64_MAX},
        };

        std::string Join(const std::vector<Problem>& problems)
        {
            std::string text;
            for (const Problem& problem : problems)
            {
                text += (text.empty() ? "" : "\n") + problem.Text();
            }
            return text;
        }
    }

    const ScriptLibrary::Variable* ScriptLibrary::FindVariable(std::string_view name) const
    {
        for (const Variable& variable : variables)
        {
            if (variable.name == name)
            {
                return &variable;
            }
        }
        return nullptr;
    }

    namespace
    {
        std::string LimitText(const Limit& limit)
        {
            return limit ? std::to_string(*limit) : std::string("unlimited");
        }

        // limit clamped to ceiling: a message if it was above it
        void Clamp(Limit& limit, const Limit& ceiling, const std::string& key, std::string_view ceiling_name,
                   std::vector<std::string>& messages)
        {
            if (!ceiling || (limit && *limit <= *ceiling))
            {
                return;
            }
            messages.push_back("Lua: " + key + " is " + LimitText(limit) + " (lua.yaml's, or its default), above the player's ceiling of " +
                               LimitText(ceiling) + " (" + std::string(ceiling_name) + "): it is " + LimitText(ceiling));
            limit = ceiling;
        }
    }

    std::vector<std::string> ApplyCeiling(ScriptLibrary::Limits& limits, const Ceiling& ceiling)
    {
        std::vector<std::string> messages;
        for (const CeilingKey& key : CEILING_KEYS)
        {
            if (key.limit)
            {
                Clamp(limits.*key.limit, ceiling.*key.ceiling, "limits." + std::string(key.name), key.name, messages);
            }
        }
        for (auto& [id, limit] : limits.conditions)
        {
            Clamp(limit, ceiling.instructions, "limits.conditions." + std::to_string(id), "instructions", messages);
        }
        for (auto& [hook, limit] : limits.hooks)
        {
            Clamp(limit, ceiling.instructions, "limits.hooks." + hook, "instructions", messages);
        }
        for (auto& [id, limit] : limits.items)
        {
            Clamp(limit, ceiling.instructions, "limits.items." + std::to_string(id), "instructions", messages);
        }
        if (limits.ai)
        {
            Clamp(*limits.ai, ceiling.instructions, "limits.ai", "instructions", messages);
        }
        // (API 12)
        for (auto& [id, limit] : limits.cutscenes)
        {
            Clamp(limit, ceiling.instructions, "limits.cutscenes." + std::to_string(id), "instructions", messages);
        }
        Clamp(limits.cutscene_frames, ceiling.frames, "limits.cutscene_frames", "frames", messages);
        Clamp(limits.item_frames, ceiling.frames, "limits.item_frames", "frames", messages);
        return messages;
    }

    std::vector<std::string> RaisedCeilings(const Ceiling& ceiling)
    {
        std::vector<std::string> messages;
        const Ceiling defaults;
        for (const CeilingKey& key : CEILING_KEYS)
        {
            const Limit& set = ceiling.*key.ceiling;
            const Limit& normal = defaults.*key.ceiling;
            if (normal && (!set || *set > *normal))
            {
                const std::string limits = key.limit ? "limits." + std::string(key.name)
                                                     : "limits.cutscene_frames and item_frames";
                messages.push_back("Lua: the player's settings raise the ceiling of " + std::string(key.name) + " (lua.yaml's " + limits +
                                   ") from " + LimitText(normal) + " to " + LimitText(set));
            }
        }
        return messages;
    }

    std::string_view TypeName(ScriptLibrary::Variable::Type type)
    {
        for (const TypeInfo& info : TYPES)
        {
            if (info.type == type)
            {
                return info.name;
            }
        }
        return "?";
    }

    bool TypeRange(ScriptLibrary::Variable::Type type, int64_t& minimum, int64_t& maximum)
    {
        for (const TypeInfo& info : TYPES)
        {
            if (info.type == type)
            {
                minimum = info.minimum;
                maximum = info.maximum;
                return true;
            }
        }
        return false;
    }

    bool FindType(std::string_view name, ScriptLibrary::Variable::Type& type)
    {
        for (const TypeInfo& info : TYPES)
        {
            if (info.name == name)
            {
                type = info.type;
                return true;
            }
        }
        return false;
    }

    std::string VariableKey(std::string_view name)
    {
        return "lua." + std::string(name);
    }

    int64_t FloatBits(double value)
    {
        int64_t bits = 0;
        static_assert(sizeof(bits) == sizeof(value));
        std::memcpy(&bits, &value, sizeof(bits));
        return bits;
    }

    double BitsFloat(int64_t bits)
    {
        double value = 0;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }

    std::string Problem::Text() const
    {
        return where + (line > 0 ? " line " + std::to_string(line) : std::string()) + ": " + message;
    }

    ScriptError::ScriptError(std::vector<Problem> problems_in)
        : std::runtime_error(Join(problems_in)), problems(std::move(problems_in))
    {
    }

    std::string VariableNameProblem(std::string_view name)
    {
        static constexpr std::string_view KEYWORDS[] = {"and", "break", "do", "else", "elseif", "end", "false", "for",
                                                        "function", "goto", "if", "in", "local", "nil", "not", "or",
                                                        "repeat", "return", "then", "true", "until", "while"};
        const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
        const auto digit = [](char c) { return c >= '0' && c <= '9'; };
        if (name.empty() || !letter(name[0]) ||
            !std::all_of(name.begin(), name.end(), [&](char c) { return letter(c) || digit(c); }))
        {
            return "isn't a Lua name (a letter or _, then letters, digits or _)";
        }
        if (std::find(std::begin(KEYWORDS), std::end(KEYWORDS), name) != std::end(KEYWORDS))
        {
            return "is a Lua keyword";
        }
        return {};
    }

    namespace
    {
        // A Lua state that only compiles (no library, no hook: nothing runs, so nothing to bound
        // but its memory), for the load checks
        class Compiler
        {
        public:
            explicit Compiler(Limit memory)
                : cap(memory ? static_cast<std::size_t>(std::min<uint64_t>(*memory, SIZE_MAX)) : SIZE_MAX)
            {
                L = lua_newstate(Alloc, this);
            }
            ~Compiler()
            {
                if (L)
                {
                    lua_close(L);
                }
            }
            Compiler(const Compiler&) = delete;
            Compiler& operator=(const Compiler&) = delete;

            // text compiled as chunk (its name in Lua's messages), problems under where
            std::vector<Problem> Compile(std::string_view text, const std::string& chunk, const std::string& where)
            {
                if (!L)
                {
                    return {Problem{where, 0, "the scripts' VM couldn't start within limits.memory"}};
                }
                std::vector<Problem> problems;
                const int status = luaL_loadbufferx(L, text.data(), text.size(), chunk.c_str(), "t");
                if (status != LUA_OK)
                {
                    const char* message = lua_tostring(L, -1);
                    problems.push_back(status == LUA_ERRMEM
                                           ? Problem{where, 0, "ran out of the scripts' memory compiling it (lua.yaml limits.memory)"}
                                           : ToProblem(message ? message : "(no message)", where));
                }
                lua_settop(L, 0);
                lua_gc(L, LUA_GCCOLLECT);
                return problems;
            }

        private:
            static void* Alloc(void* user, void* block, std::size_t old_size, std::size_t new_size)
            {
                auto* self = static_cast<Compiler*>(user);
                const std::size_t old = block ? old_size : 0;
                if (new_size == 0)
                {
                    std::free(block);
                    self->used -= old;
                    return nullptr;
                }
                if (new_size > old && self->used - old + new_size > self->cap)
                {
                    return nullptr;
                }
                void* grown = std::realloc(block, new_size);
                if (grown)
                {
                    self->used = self->used - old + new_size;
                }
                return grown;
            }

            lua_State* L = nullptr;
            std::size_t used = 0;
            std::size_t cap = 0;
        };

        // The memory a load check compiles within: limits.memory, or ceiling's if that is less (a
        // mod asking for unlimited compiles within the ceiling)
        Limit CompileMemory(Limit memory, const Ceiling& ceiling)
        {
            return !ceiling.memory || (memory && *memory <= *ceiling.memory) ? memory : ceiling.memory;
        }

        void Capped(std::vector<Problem>& problems)
        {
            if (problems.size() > MAX_PROBLEMS)
            {
                const std::size_t more = problems.size() - MAX_PROBLEMS;
                problems.resize(MAX_PROBLEMS);
                problems.push_back(Problem{"lua/", 0, "and " + std::to_string(more) + " more"});
            }
        }
    }

    void Check(const ScriptLibrary& library, const Ceiling& ceiling)
    {
        std::vector<Problem> problems;
        if (library.api < 1 || library.api > API_LEVEL)
        {
            problems.push_back(Problem{"lua/lua.yaml", 0,
                                       "api " + std::to_string(library.api) + ": this engine has API levels 1 to " +
                                           std::to_string(API_LEVEL)});
        }
        std::set<std::string_view> names;
        for (const ScriptLibrary::Variable& variable : library.variables)
        {
            const std::string what = "variables: " + variable.name;
            if (const std::string problem = VariableNameProblem(variable.name); !problem.empty())
            {
                problems.push_back(Problem{"lua/lua.yaml", 0, what + " " + problem});
            }
            if (!names.insert(variable.name).second)
            {
                problems.push_back(Problem{"lua/lua.yaml", 0, what + " is declared twice"});
            }
            int64_t minimum = 0;
            int64_t maximum = 0;
            if (!TypeRange(variable.type, minimum, maximum))
            {
                problems.push_back(Problem{"lua/lua.yaml", 0, what + " has no type"});
            }
            else if (variable.initial < minimum || variable.initial > maximum)
            {
                problems.push_back(Problem{"lua/lua.yaml", 0,
                                           what + ": initial " + std::to_string(variable.initial) + " is outside a " +
                                               std::string(TypeName(variable.type)) + "'s range, " +
                                               std::to_string(minimum) + " to " + std::to_string(maximum)});
            }
        }
        for (const auto& [hook, limit] : library.limits.hooks)
        {
            if (std::find(HOOK_NAMES.begin(), HOOK_NAMES.end(), hook) == HOOK_NAMES.end())
            {
                problems.push_back(Problem{"lua/lua.yaml", 0, "limits: hooks: no hook '" + hook + "'"});
            }
        }
        std::set<std::string_view> modules;
        for (const ScriptLibrary::Module& module : library.modules)
        {
            if (!modules.insert(module.name).second)
            {
                problems.push_back(Problem{"lua/lua.yaml", 0, "modules: " + module.name + " is listed twice"});
            }
        }
        if (problems.empty())
        {
            Compiler compiler(CompileMemory(library.limits.memory, ceiling));
            for (const ScriptLibrary::Module& module : library.modules)
            {
                const std::vector<Problem> found = compiler.Compile(module.text, "@" + module.path, module.path);
                problems.insert(problems.end(), found.begin(), found.end());
            }
        }
        if (!problems.empty())
        {
            Capped(problems);
            throw ScriptError(std::move(problems));
        }
    }

    std::vector<Problem> CheckLuaConditions(const ScriptLibrary& library, std::span<const ConditionText> conditions,
                                            const Ceiling& ceiling)
    {
        std::vector<Problem> problems;
        if (conditions.empty())
        {
            return problems;
        }
        Compiler compiler(CompileMemory(library.limits.memory, ceiling));
        for (const ConditionText& condition : conditions)
        {
            const std::vector<Problem> found =
                compiler.Compile(ConditionSource(condition.text), ConditionChunk(condition.where), condition.where);
            problems.insert(problems.end(), found.begin(), found.end());
        }
        return problems;
    }

    std::vector<Problem> CheckLuaCondition(const ScriptLibrary& library, std::string_view where, std::string_view text,
                                           const Ceiling& ceiling)
    {
        const ConditionText condition{std::string(where), std::string(text)};
        return CheckLuaConditions(library, std::span<const ConditionText>(&condition, 1), ceiling);
    }

    std::vector<Problem> CheckLuaRoomActions(const ScriptLibrary& library, std::span<const RoomActionText> actions,
                                             const Ceiling& ceiling)
    {
        std::vector<Problem> problems;
        if (actions.empty())
        {
            return problems;
        }
        Compiler compiler(CompileMemory(library.limits.memory, ceiling));
        for (const RoomActionText& action : actions)
        {
            const std::vector<Problem> found =
                compiler.Compile(RoomActionSource(action.text), "=" + RoomActionChunkName(action.name), action.where);
            problems.insert(problems.end(), found.begin(), found.end());
        }
        return problems;
    }

    std::vector<Problem> CheckChunk(std::string_view where, std::string_view text)
    {
        Compiler compiler(ScriptLibrary::Limits{}.memory);
        return compiler.Compile(text, "@" + std::string(where), std::string(where));
    }
}
