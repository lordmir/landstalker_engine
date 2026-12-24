// package and require (docs/lua_api.md, Modules): stock require over package.searchers, whose own
// searchers are package.preload's and the archive's (lua/a/b.lua or lua/a/b/init.lua for a.b, by
// package.path's templates, read from the archive only). No C loaders, no cpath, no loadlib, no
// path on the user's disk. A module's top level runs under limits.load and under what is left of
// the budget of the call or module that requires it, and what it runs is charged to that budget;
// one that fails stays failed (require raises its error again, rather than run it again each
// call); modules that require each other are refused.

#include "Binding.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace script
{
    namespace
    {
        constexpr const char* PACKAGE = "dds520.package";
        constexpr const char* DEFAULT_PATH = "lua/?.lua;lua/?/init.lua";

        void PushPackage(lua_State* L)
        {
            lua_getfield(L, LUA_REGISTRYINDEX, PACKAGE);
        }

        // A module name: [A-Za-z_][A-Za-z0-9_-]* segments joined by '.'
        bool IsModuleName(std::string_view name)
        {
            std::size_t start = 0;
            while (true)
            {
                const std::size_t dot = name.find('.', start);
                const std::string_view segment = name.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start);
                const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
                if (segment.empty() || !letter(segment[0]) ||
                    !std::all_of(segment.begin(), segment.end(),
                                 [&](char c) { return letter(c) || (c >= '0' && c <= '9') || c == '-'; }))
                {
                    return false;
                }
                if (dot == std::string_view::npos)
                {
                    return true;
                }
                start = dot + 1;
            }
        }

        // text with each from replaced by to, or nullopt if that would be longer than limit bytes
        // (counted first, so a long name times a long replacement is never built)
        std::optional<std::string> Expanded(std::string_view text, std::string_view from, std::string_view to, std::size_t limit)
        {
            if (from.empty())
            {
                return text.size() <= limit ? std::optional<std::string>(text) : std::nullopt;
            }
            std::size_t count = 0;
            for (std::size_t at = text.find(from); at != std::string_view::npos; at = text.find(from, at + from.size()))
            {
                ++count;
            }
            const std::size_t kept = text.size() - count * from.size();
            if (kept > limit || (count > 0 && to.size() > (limit - kept) / count))
            {
                return std::nullopt;
            }
            std::string expanded;
            expanded.reserve(kept + count * to.size());
            std::size_t start = 0;
            for (std::size_t at = text.find(from); at != std::string_view::npos; at = text.find(from, start))
            {
                expanded.append(text.substr(start, at - start));
                expanded.append(to);
                start = at + from.size();
            }
            expanded.append(text.substr(start));
            return expanded;
        }

        // A listed module's text by its path, or null
        const std::string* ListedText(const ScriptLibrary& library, std::string_view path)
        {
            for (const ScriptLibrary::Module& module : library.modules)
            {
                if (module.path == path)
                {
                    return &module.text;
                }
            }
            return nullptr;
        }

        // Whether the archive has a file at path (an archive path, already checked)
        bool ArchiveHas(lua_State* L, const std::string& path)
        {
            ScriptHost::Impl& host = HostOf(L);
            if (ListedText(*host.library, path))
            {
                return true;
            }
            return host.resources.archive_size && host.resources.archive_size(path).has_value();
        }

        // What a search reports it tried, at most (each template's line beyond it is left out)
        constexpr std::size_t MAX_TRIED = 4096;

        // The first template of path (';'-separated, '?' the name) the archive has, or nullopt and
        // what was tried. name is nullopt if it is longer than an archive path can be: a template
        // with a '?' then names no file. A candidate longer than an archive path is never built.
        std::optional<std::string> Search(lua_State* L, std::optional<std::string_view> name, std::string_view path,
                                          std::string& tried)
        {
            Charge(L, path.size() / STRING_BYTES + 1);
            const auto note = [&](std::string_view candidate, const char* why) {
                if (tried.size() < MAX_TRIED)
                {
                    tried += "\n\tno file '" + Shown(candidate) + "' " + why;
                }
            };
            std::size_t start = 0;
            while (start <= path.size())
            {
                const std::size_t semicolon = path.find(';', start);
                const std::string_view part = path.substr(start, semicolon == std::string_view::npos ? std::string_view::npos : semicolon - start);
                if (!part.empty())
                {
                    Charge(L, 1);
                    const auto candidate = name ? Expanded(part, "?", *name, MAX_ARCHIVE_PATH)
                                           : part.find('?') == std::string_view::npos && part.size() <= MAX_ARCHIVE_PATH
                                               ? std::optional<std::string>(part)
                                               : std::nullopt;
                    if (!candidate)
                    {
                        note(part, "(longer than an archive path can be)");
                    }
                    else
                    {
                        Charge(L, candidate->size() / STRING_BYTES);
                        if (IsArchivePath(*candidate, false) && ArchiveHas(L, *candidate))
                        {
                            return candidate;
                        }
                        note(*candidate, "in the archive");
                    }
                }
                if (semicolon == std::string_view::npos)
                {
                    break;
                }
                start = semicolon + 1;
            }
            return std::nullopt;
        }

        // A string argument with its length (a NUL in it stays: no archive path has one)
        std::string_view CheckText(lua_State* L, int arg)
        {
            std::size_t length = 0;
            const char* text = luaL_checklstring(L, arg, &length);
            return std::string_view(text, length);
        }

        std::string_view OptText(lua_State* L, int arg, const char* otherwise)
        {
            std::size_t length = 0;
            const char* text = luaL_optlstring(L, arg, otherwise, &length);
            return std::string_view(text, length);
        }

        int SearchPath(lua_State* L)
        {
            const std::string_view name = CheckText(L, 1);
            const std::string_view path = CheckText(L, 2);
            const std::string_view separator = OptText(L, 3, ".");
            const std::string_view replacement = OptText(L, 4, "/");
            Charge(L, name.size() / STRING_BYTES);
            const std::optional<std::string> expanded = Expanded(name, separator, replacement, MAX_ARCHIVE_PATH);
            std::string tried;
            const auto found = Search(L, expanded ? std::optional<std::string_view>(*expanded) : std::nullopt, path, tried);
            if (found)
            {
                lua_pushlstring(L, found->data(), found->size());
                return 1;
            }
            luaL_pushfail(L);
            lua_pushlstring(L, tried.data(), tried.size());
            return 2;
        }

        int PreloadSearcher(lua_State* L)
        {
            const std::string_view name = CheckText(L, 1);
            PushPackage(L);
            if (lua_getfield(L, -1, "preload") != LUA_TTABLE)
            {
                return luaL_error(L, "'package.preload' must be a table");
            }
            lua_pushlstring(L, name.data(), name.size());
            if (lua_gettable(L, -2) == LUA_TNIL)
            {
                lua_pushfstring(L, "\n\tno field package.preload['%s']", Shown(name).c_str());
                return 1;
            }
            lua_pushliteral(L, ":preload:");
            return 2;
        }

        int ArchiveSearcher(lua_State* L)
        {
            ScriptHost::Impl& host = HostOf(L);
            const std::string name(CheckName(L, 1));
            if (!IsModuleName(name))
            {
                lua_pushfstring(L, "\n\t'%s' isn't an archive module's name ([A-Za-z_][A-Za-z0-9_-]* parts joined by '.')",
                                Shown(name).c_str());
                return 1;
            }
            PushPackage(L);
            if (lua_getfield(L, -1, "path") != LUA_TSTRING)
            {
                return luaL_error(L, "'package.path' must be a string");
            }
            std::size_t length = 0;
            const char* text_of_path = lua_tolstring(L, -1, &length);
            const std::string path(text_of_path, length);
            const std::optional<std::string> expanded = Expanded(name, ".", "/", MAX_ARCHIVE_PATH);
            std::string tried;
            const auto found = Search(L, expanded ? std::optional<std::string_view>(*expanded) : std::nullopt, path, tried);
            if (!found)
            {
                lua_pushlstring(L, tried.data(), tried.size());
                return 1;
            }
            std::optional<std::string> read;
            const std::string* text = ListedText(*host.library, *found);
            if (!text)
            {
                read = ReadArchiveFile(L, *found);
                if (!read)
                {
                    lua_pushfstring(L, "\n\tno file '%s' in the archive", found->c_str());
                    return 1;
                }
                text = &*read;
            }
            Charge(L, ParseCost(text->size()));
            const std::string chunk = "@" + *found;
            if (luaL_loadbufferx(L, text->data(), text->size(), chunk.c_str(), "t") != LUA_OK)
            {
                return luaL_error(L, "error loading module '%s' from file '%s':\n\t%s", name.c_str(), found->c_str(),
                                  lua_tostring(L, -1));
            }
            lua_pushlstring(L, found->data(), found->size());
            return 2;
        }

        // require(name), as stock ll_require: package.loaded, else each of package.searchers, then
        // the loader run and its result kept. The loader runs under limits.load or what is left of
        // the requiring scope's budget, the smaller, and what it ran is charged to that budget: no
        // loop of requires (package.loaded cleared, preload, a script's own searcher) escapes it.
        int Require(lua_State* L)
        {
            ScriptHost::Impl& host = HostOf(L);
            const std::string name(CheckName(L, 1));
            lua_settop(L, 1);
            lua_rawgeti(L, LUA_REGISTRYINDEX, host.loaded_ref); // 2: loaded
            if (lua_getfield(L, 2, name.c_str()) != LUA_TNIL && lua_toboolean(L, -1))
            {
                return 1;
            }
            lua_pop(L, 1);
            if (const auto failed = host.failed.find(name); failed != host.failed.end())
            {
                return luaL_error(L, "module '%s' failed to load: %s", Shown(name).c_str(), failed->second.c_str());
            }
            for (std::size_t n = 0; n < host.requiring.size(); ++n)
            {
                if (host.requiring[n] == name)
                {
                    std::string chain;
                    for (std::size_t m = n; m < host.requiring.size(); ++m)
                    {
                        chain += host.requiring[m] + " -> ";
                    }
                    return luaL_error(L, "modules require each other: %s%s", chain.c_str(), name.c_str());
                }
            }
            // The searchers
            PushPackage(L);
            if (lua_getfield(L, -1, "searchers") != LUA_TTABLE)
            {
                return luaL_error(L, "'package.searchers' must be a table");
            }
            lua_remove(L, -2); // 3: searchers
            std::string tried;
            for (lua_Integer i = 1;; ++i)
            {
                Charge(L, 1);
                if (lua_rawgeti(L, 3, i) == LUA_TNIL)
                {
                    return luaL_error(L, "module '%s' not found:%s", Shown(name).c_str(), Capped(tried, 1024).c_str());
                }
                lua_pushstring(L, name.c_str());
                lua_call(L, 1, 2); // 4: loader, 5: extra
                if (lua_isfunction(L, -2))
                {
                    break;
                }
                if (lua_isstring(L, -2))
                {
                    tried += lua_tostring(L, -2);
                }
                lua_pop(L, 2);
            }
            // The loader in its own scope, its failure kept (unless what ran out was the requiring
            // scope's budget: then a later call may load it)
            const Limit load = host.library->limits.load;
            Limit limit = load;
            std::string limit_name = "limits.load";
            std::optional<uint64_t> shown;
            bool callers = false;
            if (host.limit && (!load || host.Left() < *load))
            {
                limit = host.Left();
                limit_name = host.limit_name;
                shown = host.shown_limit;
                callers = true;
            }
            uint64_t used = 0;
            const std::string loading = host.loading;
            host.loading = lua_type(L, 5) == LUA_TSTRING ? lua_tostring(L, 5) : name;
            host.requiring.push_back(name);
            lua_pushvalue(L, 4);
            lua_pushstring(L, name.c_str());
            lua_pushvalue(L, 5);
            int status = LUA_OK;
            {
                Armed armed(host, L, limit, std::move(limit_name), shown);
                status = lua_pcall(L, 2, 1, 0);
                used = armed.Used();
            }
            host.requiring.pop_back();
            host.loading = loading;
            if (status != LUA_OK)
            {
                const std::string message = host.abort != Abort::NONE ? host.abort_message
                                            : status == LUA_ERRMEM     ? MemoryMessage(host)
                                            : lua_type(L, -1) == LUA_TSTRING ? std::string(lua_tostring(L, -1))
                                                                             : std::string("(an error that isn't a message)");
                if (!(callers && host.abort == Abort::BUDGET))
                {
                    host.failed.emplace(name, Capped(message, 1024));
                }
                if ((host.abort != Abort::NONE || status == LUA_ERRMEM) && host.limit)
                {
                    // Charge would raise the abort first: what the loader ran is taken off here
                    const uint64_t left = host.Left();
                    host.left = used < left ? left - used : 0;
                }
                if (status == LUA_ERRMEM)
                {
                    RaiseAbort(L, Abort::MEMORY, message);
                }
                RaiseIfAborted(L);
                Charge(L, used);
                return lua_error(L);
            }
            Charge(L, used); // within what was left: never past it
            if (!lua_isnil(L, -1))
            {
                lua_setfield(L, 2, name.c_str());
            }
            else
            {
                lua_pop(L, 1);
            }
            if (lua_getfield(L, 2, name.c_str()) == LUA_TNIL)
            {
                lua_pop(L, 1);
                lua_pushboolean(L, 1);
                lua_pushvalue(L, -1);
                lua_setfield(L, 2, name.c_str());
            }
            lua_pushvalue(L, 5);
            return 2;
        }
    }

    void OpenPackage(lua_State* L)
    {
        ScriptHost::Impl& host = HostOf(L);
        // package.loaded is the registry's loaded table (the libraries are in it, as in stock Lua)
        luaL_getsubtable(L, LUA_REGISTRYINDEX, LUA_LOADED_TABLE);
        host.loaded_ref = luaL_ref(L, LUA_REGISTRYINDEX);
        lua_createtable(L, 0, 8);
        lua_rawgeti(L, LUA_REGISTRYINDEX, host.loaded_ref);
        lua_setfield(L, -2, "loaded");
        lua_newtable(L);
        lua_setfield(L, -2, "preload");
        lua_pushstring(L, DEFAULT_PATH);
        lua_setfield(L, -2, "path");
        lua_pushliteral(L, "/\n;\n?\n!\n-\n");
        lua_setfield(L, -2, "config");
        lua_createtable(L, 2, 0);
        lua_pushcfunction(L, Guarded<PreloadSearcher>);
        lua_rawseti(L, -2, 1);
        lua_pushcfunction(L, Guarded<ArchiveSearcher>);
        lua_rawseti(L, -2, 2);
        lua_setfield(L, -2, "searchers");
        lua_pushcfunction(L, Guarded<SearchPath>);
        lua_setfield(L, -2, "searchpath");
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, PACKAGE);
        lua_pushvalue(L, -1);
        lua_setglobal(L, "package");
        lua_rawgeti(L, LUA_REGISTRYINDEX, host.loaded_ref);
        lua_insert(L, -2);
        lua_setfield(L, -2, "package");
        lua_pop(L, 1);
        lua_pushcfunction(L, Guarded<Require>);
        lua_setglobal(L, "require");
    }

    bool LoadListedModule(lua_State* L, const ScriptLibrary::Module& module)
    {
        lua_pushcfunction(L, Guarded<Require>);
        lua_pushstring(L, module.name.c_str());
        lua_call(L, 1, 0);
        return true;
    }
}
