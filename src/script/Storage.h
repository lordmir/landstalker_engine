#ifndef _SCRIPT_STORAGE_H_
#define _SCRIPT_STORAGE_H_

#include "ScriptLibrary.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

// A mod's own files (docs/lua_api.md, Storage): the storage.* API's area, kept across sessions and
// games (not per save, not journaled, never rolled back), named by lua.yaml's id. Natively a folder
// of the engine's preferences folder (PreferencesFolder's mods/<id>/); on the web the same path in
// IndexedDB (/persist/mods/<id>/, synced after each change). Bounded by limits.storage (bytes and
// files). Names are '/'-separated segments of [A-Za-z0-9_.-] (CheckStorageName): no way out of the
// area, to the user's other files or to a device.
namespace script
{
    // A storage call that can't be done, with a message for the script (no native path in it)
    struct StorageError : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };

    // Why name isn't a storage file's (or, folder, a folder's: "" is the area) name, or "": 1 to 8
    // segments of 1 to 64 bytes of A-Z a-z 0-9 _ . -, 256 bytes in all; no segment '.', '..', one
    // starting with '.' (the area's own .tmp/) or ending with '.', and none a Windows device name
    // (CON, PRN, AUX, NUL, COM0-9, LPT0-9, with any extension: reading one waits on the console)
    std::string StorageNameProblem(std::string_view name, bool folder);

    class Storage
    {
    public:
        virtual ~Storage() = default;
        // The bytes of a file, or nullopt if there is none
        virtual std::optional<std::size_t> Size(std::string_view name) = 0;
        virtual std::optional<std::string> Read(std::string_view name) = 0;
        // Writes the whole file atomically (or appends): throws StorageError past the limits (the
        // area unchanged), or if it can't
        virtual void Write(std::string_view name, std::string_view data, bool append) = 0;
        // Whether the file was there
        virtual bool Remove(std::string_view name) = 0;
        // The names in folder ("" the area's top), sorted, folders ending in '/'; nullopt if there
        // is no such folder
        virtual std::optional<std::vector<std::string>> List(std::string_view folder) = 0;
        // The bytes and files the area holds
        virtual uint64_t Used() const = 0;
        virtual uint64_t Files() const = 0;
        Limit ByteLimit() const { return bytes_limit; }
        Limit FileLimit() const { return files_limit; }

    protected:
        Storage(Limit bytes, Limit files) : bytes_limit(bytes), files_limit(files) {}
        // Throws StorageError if a file of old bytes (nullopt: new) can't become one of now bytes
        void CheckLimits(std::optional<uint64_t> old, uint64_t now) const;

        Limit bytes_limit;
        Limit files_limit;
    };

    // In memory: the tests' and the scenario harness's (no disk)
    class MemoryStorage : public Storage
    {
    public:
        MemoryStorage(Limit bytes = ScriptLibrary::Limits{}.storage_bytes, Limit files = ScriptLibrary::Limits{}.storage_files)
            : Storage(bytes, files)
        {
        }
        std::optional<std::size_t> Size(std::string_view name) override;
        std::optional<std::string> Read(std::string_view name) override;
        void Write(std::string_view name, std::string_view data, bool append) override;
        bool Remove(std::string_view name) override;
        std::optional<std::vector<std::string>> List(std::string_view folder) override;
        uint64_t Used() const override { return used; }
        uint64_t Files() const override { return files.size(); }

    private:
        std::map<std::string, std::string, std::less<>> files;
        uint64_t used = 0;
    };

    // A folder on disk (made as needed). Writes go to .tmp/ in it, then are renamed over the file: a
    // crash or a full disk leaves the old file. An append goes to the file itself; if it fails it is
    // cut off again, but a crash may leave a part. durable: a write is on the disk before it replaces
    // the file, so a power cut can't leave an empty one either (some ms a write, so not for mods,
    // which may write every frame). Every path is checked as a name, then no segment of it may be a
    // symbolic link, and it must stay under the folder. What it holds is counted as it opens (.tmp/
    // isn't: it may hold another running engine's writes, so only leftovers over a day old are
    // removed), then kept up to date. on_change, if set, is called after each write or removal (the
    // web's sync to IndexedDB).
    class FileStorage : public Storage
    {
    public:
        // Throws StorageError if root can't be made or read
        FileStorage(std::filesystem::path root, Limit bytes, Limit files, std::function<void()> on_change = {},
                    bool durable = false);
        std::optional<std::size_t> Size(std::string_view name) override;
        std::optional<std::string> Read(std::string_view name) override;
        void Write(std::string_view name, std::string_view data, bool append) override;
        bool Remove(std::string_view name) override;
        std::optional<std::vector<std::string>> List(std::string_view folder) override;
        uint64_t Used() const override { return used; }
        uint64_t Files() const override { return files; }

    private:
        // name's path, checked (throws StorageError)
        std::filesystem::path PathOf(std::string_view name, bool folder) const;
        // Adds what folder holds to used and files. What goes meanwhile (another running engine's) and
        // a folder in it that can't be read aren't counted; error: folder itself can't be read.
        void Count(const std::filesystem::path& folder, std::error_code& error);
        void Changed();

        std::filesystem::path root;
        std::function<void()> on_change;
        bool durable;
        std::string token; // starts this storage's temporary files' names: no other storage's do
        uint64_t used = 0;
        uint64_t files = 0;
        uint64_t serial = 0;
    };
}

#endif // _SCRIPT_STORAGE_H_
