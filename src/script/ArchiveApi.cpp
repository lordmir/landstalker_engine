// archive and storage (docs/lua_api.md, The archive, Storage): any file of the archive the engine
// opened, read-only, and the mod's own storage area (lua.yaml's id). The host's copies of what they
// read are counted against limits.memory (the size first: a file too big for the cap is never
// read); the work is charged to the budget, a byte per STRING_BYTES and a call or file each.

#include "Binding.h"
#include "Storage.h"

#include <string>

namespace script
{
    namespace
    {
        int ArchiveRead(lua_State* L)
        {
            const std::string path = CheckArchivePath(L, 1, false);
            const std::optional<std::string> text = ReadArchiveFile(L, path);
            if (!text)
            {
                lua_pushnil(L);
                return 1;
            }
            // The host's copy, counted while Lua makes its own
            HostBytes held(L, text->size());
            lua_pushlstring(L, text->data(), text->size());
            return 1;
        }

        int ArchiveExists(lua_State* L)
        {
            const std::string path = CheckArchivePath(L, 1, false);
            ScriptHost::Impl& host = HostOf(L);
            Charge(L, host.resources.archive_call_cost);
            lua_pushboolean(L, host.resources.archive_size && host.resources.archive_size(path).has_value());
            return 1;
        }

        int ArchiveSize(lua_State* L)
        {
            const std::string path = CheckArchivePath(L, 1, false);
            ScriptHost::Impl& host = HostOf(L);
            Charge(L, host.resources.archive_call_cost);
            const auto size = host.resources.archive_size ? host.resources.archive_size(path) : std::nullopt;
            if (size)
            {
                lua_pushinteger(L, static_cast<lua_Integer>(*size));
            }
            else
            {
                lua_pushnil(L);
            }
            return 1;
        }

        // A list of names as a Lua array, the host's copy counted while it is made
        int PushNames(lua_State* L, const std::vector<std::string>& names)
        {
            lua_createtable(L, static_cast<int>(std::min<std::size_t>(names.size(), 1 << 20)), 0);
            lua_Integer n = 0;
            for (const std::string& name : names)
            {
                Charge(L, 1 + name.size() / STRING_BYTES);
                lua_pushlstring(L, name.data(), name.size());
                lua_rawseti(L, -2, ++n);
            }
            return 1;
        }

        std::size_t NamesBytes(const std::vector<std::string>& names)
        {
            std::size_t bytes = 0;
            for (const std::string& name : names)
            {
                bytes += 64 + name.size();
            }
            return bytes;
        }

        int ArchiveList(lua_State* L)
        {
            std::string folder = CheckArchivePath(L, 1, true);
            while (!folder.empty() && folder.back() == '/')
            {
                folder.pop_back();
            }
            ScriptHost::Impl& host = HostOf(L);
            Charge(L, host.resources.archive_call_cost);
            if (!host.resources.archive_list)
            {
                return luaL_error(L, "archive.list isn't available here (the archive can't be listed)");
            }
            const auto names = host.resources.archive_list(folder);
            if (!names)
            {
                lua_newtable(L);
                return 1;
            }
            HostBytes reserved(L, NamesBytes(*names));
            return PushNames(L, *names);
        }

        // ----- storage -----

        // The storage area, its call charged its fixed cost (cost: STORAGE_READ_COST or
        // STORAGE_WRITE_COST, file system calls)
        Storage& NeedStorage(lua_State* L, const char* what, uint64_t cost = STORAGE_READ_COST)
        {
            ScriptHost::Impl& host = HostOf(L);
            if (host.library->id.empty())
            {
                luaL_error(L, "%s: storage needs lua.yaml's id (the mod's name for its storage area)", what);
            }
            if (!host.storage)
            {
                luaL_error(L, "%s: storage isn't available here (no place to keep it)", what);
            }
            Charge(L, cost);
            return *host.storage;
        }

        std::string CheckStorageName(lua_State* L, int arg, const char* what, bool folder)
        {
            std::size_t length = 0;
            const char* text = folder ? luaL_optlstring(L, arg, "", &length) : luaL_checklstring(L, arg, &length);
            Charge(L, length / STRING_BYTES + 1);
            const std::string name(text, length);
            if (const std::string problem = StorageNameProblem(name, folder); !problem.empty())
            {
                luaL_error(L, "%s('%s'): the name %s", what, Shown(name).c_str(), problem.c_str());
            }
            return name;
        }

        // A StorageError as the script's error, which pcall can catch ("storage.write('a'): storage
        // is full (...)")
        template <class F> auto Storing(lua_State* L, const char* what, const std::string& name, F&& f)
        {
            try
            {
                return f();
            }
            catch (const StorageError& e)
            {
                luaL_error(L, "%s('%s'): %s", what, Shown(name).c_str(), e.what());
                throw; // not reached
            }
        }

        int StorageRead(lua_State* L)
        {
            const std::string name = CheckStorageName(L, 1, "storage.read", false);
            Storage& storage = NeedStorage(L, "storage.read");
            const auto size = Storing(L, "storage.read", name, [&] { return storage.Size(name); });
            if (!size)
            {
                lua_pushnil(L);
                return 1;
            }
            HostBytes reserved(L, *size);
            const auto data = Storing(L, "storage.read", name, [&] { return storage.Read(name); });
            if (!data)
            {
                lua_pushnil(L);
                return 1;
            }
            // The file may have grown since its size was read: the reservation's collection ran
            // finalizers, which may have written it
            std::optional<HostBytes> grown;
            if (data->size() > *size)
            {
                grown.emplace(L, data->size() - *size);
            }
            Charge(L, data->size() / STRING_BYTES);
            lua_pushlstring(L, data->data(), data->size());
            return 1;
        }

        int Store(lua_State* L, const char* what, bool append)
        {
            const std::string name = CheckStorageName(L, 1, what, false);
            std::size_t length = 0;
            const char* data = luaL_checklstring(L, 2, &length);
            Storage& storage = NeedStorage(L, what, STORAGE_WRITE_COST);
            Charge(L, length / STRING_BYTES + 1);
            Storing(L, what, name, [&] { storage.Write(name, std::string_view(data, length), append); return 0; });
            return 0;
        }

        int StorageWrite(lua_State* L)
        {
            return Store(L, "storage.write", false);
        }

        int StorageAppend(lua_State* L)
        {
            return Store(L, "storage.append", true);
        }

        int StorageRemove(lua_State* L)
        {
            const std::string name = CheckStorageName(L, 1, "storage.remove", false);
            Storage& storage = NeedStorage(L, "storage.remove", STORAGE_WRITE_COST);
            lua_pushboolean(L, Storing(L, "storage.remove", name, [&] { return storage.Remove(name); }));
            return 1;
        }

        int StorageExists(lua_State* L)
        {
            const std::string name = CheckStorageName(L, 1, "storage.exists", false);
            Storage& storage = NeedStorage(L, "storage.exists");
            lua_pushboolean(L, Storing(L, "storage.exists", name, [&] { return storage.Size(name).has_value(); }));
            return 1;
        }

        int StorageList(lua_State* L)
        {
            std::string folder = CheckStorageName(L, 1, "storage.list", true);
            Storage& storage = NeedStorage(L, "storage.list");
            const auto names = Storing(L, "storage.list", folder, [&] { return storage.List(folder); });
            if (!names)
            {
                lua_newtable(L);
                return 1;
            }
            HostBytes reserved(L, NamesBytes(*names));
            return PushNames(L, *names);
        }

        int StorageUsed(lua_State* L)
        {
            Storage& storage = NeedStorage(L, "storage.used", 1);
            lua_pushinteger(L, static_cast<lua_Integer>(storage.Used()));
            lua_pushinteger(L, static_cast<lua_Integer>(storage.Files()));
            return 2;
        }

        int StorageLimit(lua_State* L)
        {
            Storage& storage = NeedStorage(L, "storage.limit", 1);
            const auto push = [L](Limit limit) {
                if (limit)
                {
                    lua_pushinteger(L, static_cast<lua_Integer>(*limit));
                }
                else
                {
                    lua_pushnil(L);
                }
            };
            push(storage.ByteLimit());
            push(storage.FileLimit());
            return 2;
        }
    }

    bool IsArchivePath(std::string_view path, bool folder)
    {
        // Relative, '/' between parts, no '.', '..' or empty part, no '\\' or NUL, and no ':' (on
        // Windows "C:/x" or "C:x" names a drive: a folder archive's path appended to it would
        // leave the folder); at most MAX_ARCHIVE_PATH bytes and MAX_ARCHIVE_PARTS parts (a folder
        // archive checks each part on the disk)
        if (path.empty())
        {
            return folder;
        }
        if (path.size() > MAX_ARCHIVE_PATH || path.front() == '/' ||
            path.find_first_of(std::string_view("\\:\0", 3)) != std::string_view::npos)
        {
            return false;
        }
        std::size_t start = 0;
        std::size_t parts = 0;
        while (start <= path.size())
        {
            const std::size_t slash = path.find('/', start);
            const std::string_view part = path.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start);
            if (part == "." || part == ".." || (part.empty() && !(folder && slash == std::string_view::npos && start > 0)) ||
                ++parts > MAX_ARCHIVE_PARTS)
            {
                return false;
            }
            if (slash == std::string_view::npos)
            {
                break;
            }
            start = slash + 1;
        }
        return true;
    }

    std::string CheckArchivePath(lua_State* L, int arg, bool folder)
    {
        std::size_t length = 0;
        const char* text = folder ? luaL_optlstring(L, arg, "", &length) : luaL_checklstring(L, arg, &length);
        Charge(L, length / STRING_BYTES + 1);
        const std::string_view path(text, length);
        if (!IsArchivePath(path, folder))
        {
            luaL_error(L, "'%s' isn't an archive path (relative, '/' between parts, no '.' or '..' part, no '\\' or ':', "
                          "at most %d bytes and %d parts)",
                       Shown(path).c_str(), static_cast<int>(MAX_ARCHIVE_PATH), static_cast<int>(MAX_ARCHIVE_PARTS));
        }
        return std::string(path);
    }

    std::optional<std::string> ReadArchiveFile(lua_State* L, const std::string& path)
    {
        ScriptHost::Impl& host = HostOf(L);
        // Its size, then its bytes: two lookups
        Charge(L, 2 * host.resources.archive_call_cost);
        if (!host.resources.archive_size || !host.resources.archive_read)
        {
            return std::nullopt;
        }
        const auto size = host.resources.archive_size(path);
        if (!size)
        {
            return std::nullopt;
        }
        // The read's bytes and their copy as text: both the host's while they are made
        HostBytes reserved(L, *size * 2);
        Charge(L, *size / STRING_BYTES);
        const auto bytes = host.resources.archive_read(path);
        if (!bytes)
        {
            return std::nullopt;
        }
        return std::string(bytes->begin(), bytes->end());
    }

    void OpenArchive(lua_State* L)
    {
        const luaL_Reg archive[] = {{"read", Guarded<ArchiveRead>},
                                    {"exists", Guarded<ArchiveExists>},
                                    {"size", Guarded<ArchiveSize>},
                                    {"list", Guarded<ArchiveList>},
                                    {nullptr, nullptr}};
        luaL_newlib(L, archive);
        lua_setglobal(L, "archive");
        const luaL_Reg storage[] = {{"read", Guarded<StorageRead>},
                                    {"write", Guarded<StorageWrite>},
                                    {"append", Guarded<StorageAppend>},
                                    {"remove", Guarded<StorageRemove>},
                                    {"exists", Guarded<StorageExists>},
                                    {"list", Guarded<StorageList>},
                                    {"used", Guarded<StorageUsed>},
                                    {"limit", Guarded<StorageLimit>},
                                    {nullptr, nullptr}};
        luaL_newlib(L, storage);
        lua_setglobal(L, "storage");
    }
}
