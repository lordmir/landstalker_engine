// save_store_test: the save slots (src/saves/SaveStore.h) over a storage in memory and a folder on
// disk, and what a save rests on in script::FileStorage: a write that really fails (a file size
// limit, a full file system, a sync that fails) leaves the old save, and two running engines don't
// spoil each other's. Needs no ROM or archive. The failing calls need Linux (some of them glibc, or
// not being root); the full file system also a user namespace. What can't be run says so.

#include "Check.h"

#include "saves/SaveStore.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <system_error>
#include <utility>

#ifdef __linux__
#include <cerrno>
#include <csignal>
#include <dlfcn.h>
#include <fcntl.h>
#include <sched.h>
#include <sys/mount.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
// Whether stat and lstat are functions of the C library that the ones below can stand in for
#ifdef __GLIBC__
#define DDS520_FAKE_STAT __GLIBC_PREREQ(2, 33)
#else
#define DDS520_FAKE_STAT 0
#endif
#endif

namespace
{
    namespace fs = std::filesystem;
    using saves::SaveStore;
    using script::FileStorage;
    using script::MemoryStorage;
    using script::StorageError;

    constexpr int SLOTS = 256;

    // A folder of its own, gone at the end
    struct Folder
    {
        Folder()
            : path(fs::temp_directory_path() /
                   ("dds520_saves_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
        {
            fs::create_directories(path);
        }
        ~Folder()
        {
            std::error_code ignored;
            fs::remove_all(path, ignored);
        }
        fs::path path;
    };

    std::shared_ptr<FileStorage> Open(const fs::path& folder, bool durable = false)
    {
        return std::make_shared<FileStorage>(folder, std::nullopt, std::nullopt, std::function<void()>{}, durable);
    }

    // What call's StorageError says, or "" if it throws none
    std::string Refused(const std::function<void()>& call)
    {
        try
        {
            call();
        }
        catch (const StorageError& e)
        {
            return e.what();
        }
        return {};
    }

    std::string FileText(const fs::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }

    void PutFile(const fs::path& path, const std::string& text)
    {
        std::ofstream(path, std::ios::binary) << text;
    }

    std::size_t CountFiles(const fs::path& folder)
    {
        std::error_code error;
        return static_cast<std::size_t>(std::distance(fs::directory_iterator(folder, error), fs::directory_iterator()));
    }

    // The slots, over any storage
    void Slots(const std::shared_ptr<script::Storage>& storage)
    {
        SaveStore store(storage, SLOTS);
        CHECK(store.List().empty());
        CHECK(!store.Read(1) && !store.Remove(1));
        const std::string bytes("a\0b\r\n\xFF", 6);
        store.Write(256, "last");
        store.Write(2, bytes);
        store.Write(10, "");
        CHECK(store.List() == (std::vector<int>{2, 10, 256}));
        CHECK(store.Read(2) == bytes && store.Read(10) == "" && store.Read(256) == "last");
        store.Write(2, "shorter");
        CHECK(store.Read(2) == "shorter");
        store.Copy(2, 1);
        store.Copy(2, 256);
        store.Copy(2, 2);
        CHECK(store.Read(1) == "shorter" && store.Read(2) == "shorter" && store.Read(256) == "shorter");
        CHECK(store.Remove(2) && !store.Read(2) && !store.Remove(2) && store.Read(1) == "shorter");
        CHECK(store.List() == (std::vector<int>{1, 10, 256}));

        // Refused, with nothing changed
        CHECK(Refused([&] { store.Copy(3, 1); }) == "save slot 3 is empty");
        CHECK(Refused([&] { store.Copy(3, 4); }) == "save slot 3 is empty");
        for (const int slot : {0, -1, 257, 1000})
        {
            const std::string message = "there is no save slot " + std::to_string(slot);
            CHECK(Refused([&] { store.Read(slot); }) == message);
            CHECK(Refused([&] { store.Write(slot, "x"); }) == message);
            CHECK(Refused([&] { store.Copy(slot, 1); }) == message);
            CHECK(Refused([&] { store.Copy(1, slot); }) == message);
            CHECK(Refused([&] { store.Remove(slot); }) == message);
            CHECK(Refused([&] { store.Look(slot); }) == message);
        }
        CHECK(store.List() == (std::vector<int>{1, 10, 256}) && store.Read(1) == "shorter");

        // All of them
        std::vector<int> all;
        for (int slot = 1; slot <= SLOTS; ++slot)
        {
            store.Write(slot, "save " + std::to_string(slot));
            all.push_back(slot);
        }
        CHECK(store.List() == all);
        CHECK(std::all_of(all.begin(), all.end(), [&](int slot) { return store.Read(slot) == "save " + std::to_string(slot); }));
        CHECK_EQ(storage->Files(), uint64_t{SLOTS});
    }

    // The files on disk: their names, those that are no slot's, and the same slots when opened again
    void Files()
    {
        const Folder folder;
        {
            SaveStore store(Open(folder.path), SLOTS);
            store.Write(1, "one");
            store.Write(42, "forty-two");
        }
        CHECK(FileText(folder.path / "slot001.yaml") == "one" && FileText(folder.path / "slot042.yaml") == "forty-two");
        for (const char* name : {"slot2.yaml", "slot002.yaml.bak", "slot000.yaml", "slot257.yaml", "slot0003.yaml", "xslot004.yaml", "notes.txt"})
        {
            PutFile(folder.path / name, "not a slot");
        }
        SaveStore store(Open(folder.path), SLOTS);
        CHECK(store.List() == (std::vector<int>{1, 42}));
        CHECK(!store.Read(2) && !store.Read(3));
        CHECK(FileText(folder.path / "slot257.yaml") == "not a slot" && CountFiles(folder.path / ".tmp") == 0);
        // The folder deleted while the game runs: no slots, and a save makes it again
        fs::remove_all(folder.path);
        CHECK(store.List().empty() && !store.Read(1));
        store.Write(1, "again");
        CHECK(store.Read(1) == "again");
    }

    // Something else with a slot's name: the slot isn't empty, or a game started there couldn't be saved.
    // It can't be read, written or removed.
    void NoFiles()
    {
        const Folder folder;
        fs::create_directories(folder.path / "slot005.yaml" / "inside");
        std::vector<int> taken{5};
#ifndef _WIN32 // making a link needs a right there
        PutFile(folder.path / "other", "other");
        fs::create_symlink(folder.path / "other", folder.path / "slot007.yaml");
        fs::create_symlink(folder.path / "nowhere", folder.path / "slot009.yaml");
        taken = {5, 7, 9};
#endif
        const auto storage = Open(folder.path);
        SaveStore store(storage, SLOTS);
        store.Write(1, "one");
        CHECK(store.Look(1) == SaveStore::Holds::A_FILE && store.Look(2) == SaveStore::Holds::NOTHING);
        for (const int slot : taken)
        {
            CHECK(store.Look(slot) == SaveStore::Holds::SOMETHING_ELSE);
            CHECK(!Refused([&] { store.Read(slot); }).empty());
            CHECK(!Refused([&] { store.Write(slot, "x"); }).empty());
            CHECK(!Refused([&] { store.Copy(slot, 1); }).empty());
            CHECK(!Refused([&] { store.Copy(1, slot); }).empty());
            CHECK(!Refused([&] { if (!store.Remove(slot)) { throw StorageError("no file"); } }).empty());
        }
        CHECK(Refused([&] { store.Read(5); }) == "save slot 5 is a folder");
        taken.insert(taken.begin(), 1);
        CHECK(store.List() == taken && store.Read(1) == "one");

        // A name in no Windows code page but one
        PutFile(folder.path / fs::path(u8"\u65E5\u672C"), "x");
        const std::vector<std::string> names = storage->List("").value_or(std::vector<std::string>{});
        CHECK(std::count(names.begin(), names.end(), "\xE6\x97\xA5\xE6\x9C\xAC") == 1);
        CHECK(store.List() == taken);
    }

    // Where case doesn't count (Windows, macOS), SLOT003.YAML is slot 3's file though listed otherwise
    void OtherCase()
    {
        struct NoCase : MemoryStorage
        {
            std::optional<std::vector<std::string>> List(std::string_view folder) override
            {
                auto names = MemoryStorage::List(folder);
                for (std::string& name : names ? *names : none)
                {
                    std::transform(name.begin(), name.end(), name.begin(), [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c; });
                }
                return names;
            }
            std::vector<std::string> none;
        };
        SaveStore store(std::make_shared<NoCase>(), SLOTS);
        store.Write(3, "three");
        CHECK(store.List() == (std::vector<int>{3}) && store.Look(3) == SaveStore::Holds::A_FILE && store.Read(3) == "three");
    }

    // A file too big to be a save isn't read, and no such save is written
    void TooBig()
    {
        const Folder folder;
        SaveStore store(Open(folder.path), SLOTS);
        const std::string most(SaveStore::MAX_BYTES, 'x');
        store.Write(1, most);
        store.Copy(1, 2);
        CHECK(store.Read(2) == most);
        CHECK(!Refused([&] { store.Write(1, most + "x"); }).empty() && store.Read(1) == most);
        fs::resize_file(folder.path / "slot001.yaml", SaveStore::MAX_BYTES + 1);
        CHECK(Refused([&] { store.Read(1); }) == "save slot 1 is too big to be a save (1048577 bytes)");
        CHECK(!Refused([&] { store.Copy(1, 2); }).empty() && store.Read(2) == most);
        CHECK(store.List() == (std::vector<int>{1, 2}) && store.Remove(1) && store.List() == (std::vector<int>{2}));
    }

    // A storage that refuses is passed on, and a copy that fails leaves its target
    void Refusals()
    {
        auto storage = std::make_shared<MemoryStorage>(script::Limit(10), script::Limit(2));
        SaveStore store(storage, SLOTS);
        store.Write(1, "123456");
        store.Write(2, "78");
        CHECK(!Refused([&] { store.Write(2, "7890a"); }).empty());
        CHECK(!Refused([&] { store.Copy(1, 2); }).empty());
        CHECK(!Refused([&] { store.Copy(2, 3); }).empty());
        CHECK(store.Read(1) == "123456" && store.Read(2) == "78" && store.List() == (std::vector<int>{1, 2}));

        // A folder that can't be one
        const Folder folder;
        PutFile(folder.path / "file", "x");
        CHECK(!Refused([&] { Open(folder.path / "file"); }).empty());
    }

    // Opening the area: what in .tmp/ goes, and that it isn't counted
    void Temporaries()
    {
        const Folder folder;
        const fs::path temporaries = folder.path / ".tmp";
        fs::create_directories(temporaries);
        const auto now = fs::file_time_type::clock::now();
        for (const auto& [name, hours] : {std::pair("new", 0), std::pair("hours", 23), std::pair("day", 25), std::pair("old", 480)})
        {
            PutFile(temporaries / name, "left over");
            fs::last_write_time(temporaries / name, now - std::chrono::hours(hours));
        }
        PutFile(folder.path / "slot001.yaml", "1234");
        fs::create_directories(folder.path / "a" / "b");
        PutFile(folder.path / "a" / "b" / "c", "56789");
        const auto storage = Open(folder.path);
        CHECK(fs::exists(temporaries / "new") && fs::exists(temporaries / "hours"));
        CHECK(!fs::exists(temporaries / "day") && !fs::exists(temporaries / "old"));
        CHECK_EQ(storage->Used(), uint64_t{9});
        CHECK_EQ(storage->Files(), uint64_t{2});
        fs::remove_all(folder.path / "a");

#ifndef _WIN32 // making a link needs a right there
        // A link in .tmp/'s place goes, and what it led to stays
        const Folder other;
        PutFile(other.path / "theirs", "theirs");
        fs::last_write_time(other.path / "theirs", now - std::chrono::hours(480));
        fs::remove_all(temporaries);
        fs::create_directory_symlink(other.path, temporaries);
        Open(folder.path)->Write("slot001.yaml", "56", false);
        CHECK(!fs::is_symlink(temporaries) && FileText(other.path / "theirs") == "theirs");
        CHECK(FileText(folder.path / "slot001.yaml") == "56");
#endif

        // The size another engine gave the file doesn't spoil the count
        const auto first = Open(folder.path);
        Open(folder.path)->Write("slot001.yaml", std::string(1000, 'x'), false);
        first->Write("slot001.yaml", "789", false);
        CHECK_EQ(first->Used(), uint64_t{3});
        // .tmp/ deleted while the game runs: the next write makes it again
        fs::remove_all(temporaries);
        first->Write("slot001.yaml", "again", false);
        CHECK(FileText(folder.path / "slot001.yaml") == "again");
    }

    // Each written one's own way, so one of another length or a mix shows
    std::string Save(char letter, std::size_t size)
    {
        return std::string(size, letter);
    }

    // Two storages on one folder, opened in turn
    void TwoStorages()
    {
        const Folder folder;
        SaveStore first(Open(folder.path), SLOTS);
        first.Write(1, "first");
        SaveStore second(Open(folder.path), SLOTS);
        second.Write(2, "second");
        first.Write(3, "third");
        second.Write(1, "changed");
        CHECK(first.Read(1) == "changed" && first.Read(2) == "second" && second.Read(3) == "third");
        CHECK(first.List() == (std::vector<int>{1, 2, 3}) && second.List() == first.List());
        CHECK(first.Remove(1) && !second.Remove(1) && !second.Read(1));
    }

#ifdef __linux__
    // What the fsync below saw, and whether it fails
    struct Syncs
    {
        bool fail = false;
        int files = 0;
        int folders = 0;
        std::size_t bytes = 0; // the last file's, as it was synced
        std::function<void()> on_file;
    } syncs;
    bool fail_close = false; // the fclose below
    // The stat and lstat below: the call for a path under this one that fails, counting down, and how
    struct Hidden
    {
        fs::path path;
        int call = 0;
        int error = 0;
    } hidden;

    // Files no larger than this while it lives: a write past it really fails (EFBIG), part written.
    // Nothing may be printed meanwhile (stdout may be a file).
    struct SizeLimit
    {
        explicit SizeLimit(rlim_t bytes)
        {
            getrlimit(RLIMIT_FSIZE, &old);
            rlimit limit = old;
            limit.rlim_cur = bytes;
            old_handler = std::signal(SIGXFSZ, SIG_IGN);
            setrlimit(RLIMIT_FSIZE, &limit);
        }
        ~SizeLimit()
        {
            setrlimit(RLIMIT_FSIZE, &old);
            std::signal(SIGXFSZ, old_handler);
        }
        rlimit old{};
        void (*old_handler)(int) = SIG_DFL;
    };

    // Runs part in a process of its own, its checks counted there; whether all passed
    pid_t Start(const std::function<void()>& part)
    {
        std::fflush(stdout);
        const pid_t child = fork();
        if (child == 0)
        {
            check::failed = 0;
            part();
            std::fflush(stdout);
            _exit(check::failed ? 1 : 0);
        }
        return child;
    }
    bool Ended(pid_t child)
    {
        int status = 0;
        return child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }

    // Under a limit of bytes a file, with saves of size bytes: each way to write fails, and nothing
    // changes
    void FailingWrites(rlim_t bytes, std::size_t size, bool durable)
    {
        const std::string what = "limit " + std::to_string(bytes) + ", " + std::to_string(size) + " bytes" + (durable ? ", durable" : "");
        const Folder folder;
        int changes = 0;
        const auto storage = std::make_shared<FileStorage>(folder.path, std::nullopt, std::nullopt, [&] { ++changes; }, durable);
        SaveStore store(storage, SLOTS);
        const std::string old = Save('a', size), other = Save('b', size + 1);
        store.Write(1, old);
        store.Write(2, other);
        const uint64_t used = storage->Used();
        std::string over, fresh, copy, copy_fresh, in_folder, append, append_fresh;
        {
            const SizeLimit limit(bytes);
            over = Refused([&] { store.Write(1, Save('c', size)); });
            fresh = Refused([&] { store.Write(3, Save('c', size)); });
            copy = Refused([&] { store.Copy(2, 1); });
            copy_fresh = Refused([&] { store.Copy(2, 4); });
            in_folder = Refused([&] { storage->Write("new/file", Save('c', size), false); });
            append = Refused([&] { storage->Write("slot001.yaml", Save('c', size), true); });
            append_fresh = Refused([&] { storage->Write("slot005.yaml", Save('c', size), true); });
        }
        for (const std::string& message : {over, fresh, copy, copy_fresh, in_folder, append, append_fresh})
        {
            CHECK_MSG(message.find(std::make_error_code(std::errc::file_too_large).message()) != std::string::npos, what + ": '" + message + "'");
            CHECK_MSG(message.find(folder.path.string()) == std::string::npos, what + ": a native path: " + message);
        }
        CHECK_MSG(FileText(folder.path / "slot001.yaml") == old, what + ": the old save is damaged");
        CHECK_MSG(FileText(folder.path / "slot002.yaml") == other, what + ": the copy's source is damaged");
        CHECK_MSG(store.List() == (std::vector<int>{1, 2}), what + ": a new slot");
        CHECK_MSG(!fs::exists(folder.path / "new"), what + ": a new folder");
        CHECK_MSG(CountFiles(folder.path / ".tmp") == 0, what + ": a temporary file left");
        CHECK_MSG(storage->Used() == used && storage->Files() == 2 && changes == 2, what + ": the count changed");
        // With room again, it goes on
        store.Write(1, Save('d', size));
        CHECK_MSG(store.Read(1) == Save('d', size), what + ": no write afterwards");
    }

    // An append that gets part of its bytes in is cut off again
    void FailingAppend()
    {
        const Folder folder;
        const auto storage = Open(folder.path);
        storage->Write("log", Save('a', 1000), false);
        std::string message;
        {
            const SizeLimit limit(1200);
            message = Refused([&] { storage->Write("log", Save('b', 1000), true); });
        }
        CHECK(!message.empty() && FileText(folder.path / "log") == Save('a', 1000));
        CHECK_EQ(storage->Used(), uint64_t{1000});
        storage->Write("log", "b", true);
        storage->Write("log2", "new", true);
        CHECK(FileText(folder.path / "log") == Save('a', 1000) + "b" && FileText(folder.path / "log2") == "new");
        CHECK_EQ(storage->Used(), uint64_t{1004});
        CHECK_EQ(storage->Files(), uint64_t{2});
    }

    // A durable write is synced before it takes the old file's place, and its folder after; a sync
    // that fails is a failed write. Others aren't synced (they may come every frame).
    void Syncing()
    {
        const Folder folder;
        const fs::path slot = folder.path / "slot001.yaml";
        {
            SaveStore store(Open(folder.path), SLOTS);
            store.Write(1, "old");
            CHECK(syncs.files == 0 && syncs.folders == 0);
        }
        const auto storage = Open(folder.path, true);
        SaveStore store(storage, SLOTS);
        std::string before;
        std::size_t temporaries = 0;
        syncs.on_file = [&] {
            before = FileText(slot);
            temporaries = CountFiles(folder.path / ".tmp");
        };
        store.Write(1, "new");
        CHECK_EQ(temporaries, std::size_t{1});
        CHECK(syncs.files == 1 && syncs.folders == 1 && before == "old" && syncs.bytes == 3 && store.Read(1) == "new");
        syncs.fail = true;
        const std::string over = Refused([&] { store.Write(1, "lost"); });
        const std::string append = Refused([&] { storage->Write("slot001.yaml", "lost", true); });
        syncs.fail = false;
        CHECK(!over.empty() && !append.empty() && store.Read(1) == "new" && CountFiles(folder.path / ".tmp") == 0);
        // Another running engine's write in the middle of this one's: each has its own file
        SaveStore other(Open(folder.path), SLOTS);
        SaveStore fresh(Open(folder.path, true), SLOTS);
        syncs.on_file = [&] { other.Write(2, "theirs"); };
        CHECK(Refused([&] { fresh.Write(1, "ours"); }).empty() && store.Read(1) == "ours" && store.Read(2) == "theirs");
        // A file that only fails as it is closed, as one on a network drive may
        fail_close = true;
        const std::string closed = Refused([&] { other.Write(1, "lost"); });
        CHECK(!fail_close && !closed.empty() && store.Read(1) == "ours" && CountFiles(folder.path / ".tmp") == 0);
        // A new folder's place in the one above it, too
        syncs = {};
        storage->Write("a/b/c", "x", false);
        CHECK(syncs.files == 1 && syncs.folders == 3);
        // An append's folder only if the file is new
        syncs = {};
        storage->Write("log", "x", true);
        CHECK(syncs.files == 1 && syncs.folders == 1);
        syncs = {};
        storage->Write("log", "y", true);
        CHECK(syncs.files == 1 && syncs.folders == 0 && FileText(folder.path / "log") == "xy");
        syncs = {};
        Open(folder.path / "saves" / "game", true);
        CHECK(syncs.files == 0 && syncs.folders >= 2);
        syncs = {};
        Open(folder.path / "saves" / "game", true);
        CHECK(syncs.folders == 0);
    }

    // A file whose read fails: a StorageError, not part of a save
    void FailingRead()
    {
        const fs::path folder = "/sys/devices/virtual/net/lo"; // lo has no speed: EINVAL
        std::error_code error;
        if (!fs::is_regular_file(folder / "speed", error) || !FileText(folder / "address").size())
        {
            std::puts("save_store_test: NOT RUN: a failing read (no /sys/devices/virtual/net/lo/speed)");
            return;
        }
        const auto storage = Open(folder);
        CHECK(Refused([&] { storage->Read("speed"); }) == "'speed' can't be read");
    }

    // Folders that can't be read or written. Not for root, whom no permission stops.
    void Permissions()
    {
        if (geteuid() == 0)
        {
            std::puts("save_store_test: NOT RUN: folders without permission (this is root)");
            return;
        }
        const Folder folder;
        const fs::path slot = folder.path / "slot001.yaml", other = folder.path / "other";
        const std::string denied = std::make_error_code(std::errc::permission_denied).message();
        SaveStore store(Open(folder.path), SLOTS);
        store.Write(1, "old");
        // (Each check waits until the permissions are back: a run stopped before couldn't be cleaned up)
        // One in the area costs no save
        fs::create_directories(other);
        fs::permissions(other, fs::perms::none);
        std::vector<int> used;
        const std::string beside = Refused([&] {
            SaveStore(Open(folder.path), SLOTS).Write(2, "two");
            used = store.List();
        });
        fs::permissions(other, fs::perms::owner_all);
        CHECK_MSG(beside.empty() && used == (std::vector<int>{1, 2}), beside);
        // The area read-only: the last step, the rename, fails
        fs::permissions(folder.path, fs::perms::owner_read | fs::perms::owner_exec);
        const std::string over = Refused([&] { store.Write(1, "lost"); });
        fs::permissions(folder.path, fs::perms::owner_all);
        CHECK_MSG(over.find(denied) != std::string::npos, over);
        CHECK(FileText(slot) == "old" && CountFiles(folder.path / ".tmp") == 0);
        // The area itself not readable, or its files not reachable: that isn't empty slots
        for (const fs::perms perms : {fs::perms::none, fs::perms::owner_read, fs::perms::owner_write | fs::perms::owner_exec})
        {
            fs::permissions(folder.path, perms);
            const std::string listing = Refused([&] { store.List(); }), opening = Refused([&] { Open(folder.path); });
            fs::permissions(folder.path, fs::perms::owner_all);
            CHECK(!listing.empty());
            CHECK((perms & fs::perms::owner_read) != fs::perms::none || !opening.empty());
        }
        CHECK(store.Read(1) == "old");
    }

    // A disk that can't say what is there: an error, or the right answer, never an empty slot. Each
    // call that asks fails in turn.
    void HiddenFiles()
    {
#if !DDS520_FAKE_STAT
        std::puts("save_store_test: NOT RUN: a disk that can't say what is there (needs glibc 2.33)");
#else
        const Folder folder;
        const fs::path slot = folder.path / "slot001.yaml";
        const std::string old(500, 'a'), added(100, 'b');
        int failed = 0;
        const auto each = [&](int error, const fs::path& path, const std::function<void()>& call) {
            for (int n = 1; n < 1000; ++n)
            {
                PutFile(slot, old);
                hidden = {path, n, error};
                call();
                const bool reached = hidden.call <= 0;
                hidden = {};
                if (!reached)
                {
                    return;
                }
                ++failed;
            }
            CHECK(false);
        };
        PutFile(slot, old);
        const auto storage = Open(folder.path);
        SaveStore store(storage, SLOTS);
        for (const int error : {EIO, EACCES})
        {
            each(error, folder.path, [&] {
                std::optional<std::size_t> size;
                const std::string refused = Refused([&] { size = storage->Size("slot001.yaml"); });
                CHECK(!refused.empty() || size == old.size());
            });
            each(error, folder.path, [&] {
                std::optional<std::string> read;
                const std::string refused = Refused([&] { read = store.Read(1); });
                CHECK(!refused.empty() || read == old);
            });
            each(error, folder.path, [&] { CHECK(store.Look(1) != SaveStore::Holds::NOTHING); });
            each(error, slot, [&] {
                std::vector<int> used;
                const std::string refused = Refused([&] { used = store.List(); });
                CHECK(!refused.empty() || used == std::vector<int>{1});
            });
            each(error, folder.path, [&] {
                const bool refused = !Refused([&] { storage->Write("slot001.yaml", added, true); }).empty();
                hidden = {{}, hidden.call, 0};
                CHECK(FileText(slot) == (refused ? old : old + added) && storage->Files() == 1);
            });
            each(error, folder.path, [&] {
                const bool refused = !Refused([&] { store.Write(1, added); }).empty();
                hidden = {{}, hidden.call, 0};
                CHECK(FileText(slot) == (refused ? old : added) && storage->Files() == 1);
            });
        }
        for (const int error : {EIO, EACCES})
        {
            each(error, folder.path, [&] {
                bool removed = false;
                const bool refused = !Refused([&] { removed = store.Remove(1); }).empty();
                CHECK(refused || removed);
            });
        }
        CHECK_MSG(failed >= 20, "only " + std::to_string(failed) + " calls failed");
        // Another running engine removes a file while this one opens the area or lists it
        failed = 0;
        each(ENOENT, slot, [&] { CHECK(Refused([&] { Open(folder.path); }).empty()); });
        CHECK(failed >= 2);
        each(ENOENT, slot, [&] { CHECK(Refused([&] { storage->List(""); }).empty()); });
        CHECK(failed >= 3);
#endif
    }

    bool PutText(const char* path, const std::string& text)
    {
        const int file = open(path, O_WRONLY);
        const bool done = file >= 0 && write(file, text.data(), text.size()) == static_cast<ssize_t>(text.size());
        if (file >= 0)
        {
            close(file);
        }
        return done;
    }

    // A full file system: a small one in memory, mounted in this process's own namespaces (no root
    // needed where the system allows them). false if it can't be had. Run in a process of its own.
    bool MountSmall(const fs::path& folder)
    {
        const std::string user = "0 " + std::to_string(getuid()) + " 1", group = "0 " + std::to_string(getgid()) + " 1";
        return unshare(CLONE_NEWUSER | CLONE_NEWNS) == 0 && PutText("/proc/self/setgroups", "deny") && PutText("/proc/self/uid_map", user) &&
               PutText("/proc/self/gid_map", group) && mount("none", "/", nullptr, MS_REC | MS_PRIVATE, nullptr) == 0 &&
               mount("tmpfs", folder.c_str(), "tmpfs", 0, "size=64k") == 0;
    }

    void FullDisk(const fs::path& folder, std::size_t size, bool durable)
    {
        const std::string what = "full disk, " + std::to_string(size) + " bytes" + (durable ? ", durable" : "");
        const auto storage = Open(folder, durable);
        SaveStore store(storage, SLOTS);
        int saved = 0;
        std::string message;
        while (message.empty() && saved < SLOTS)
        {
            message = Refused([&] { store.Write(saved + 1, Save('a', size)); });
            saved += message.empty() ? 1 : 0;
        }
        CHECK_MSG(saved >= 2 && saved < SLOTS, what + ": " + std::to_string(saved) + " saves fitted");
        CHECK_MSG(message.find(std::make_error_code(std::errc::no_space_on_device).message()) != std::string::npos, what + ": '" + message + "'");
        // A bigger one that needs more than what is left, so it fails whatever the last one left
        CHECK_MSG(!Refused([&] { store.Write(1, Save('b', 60000)); }).empty(), what + ": an overwrite got in");
        CHECK_MSG(!Refused([&] { store.Copy(1, 2); store.Copy(1, saved + 1); }).empty(), what + ": a copy got in");
        CHECK_MSG(static_cast<int>(store.List().size()) == saved, what + ": the slots changed");
        for (int slot = 1; slot <= saved; ++slot)
        {
            CHECK_MSG(store.Read(slot) == Save('a', size), what + ": slot " + std::to_string(slot) + " is damaged");
        }
        CHECK_MSG(CountFiles(folder / ".tmp") == 0, what + ": a temporary file left");
        CHECK_MSG(storage->Used() == size * static_cast<std::size_t>(saved), what + ": the count changed");
        // A deleted save makes room
        CHECK(store.Remove(2) && Refused([&] { store.Write(1, Save('c', size)); }).empty() && store.Read(1) == Save('c', size));
        for (const int slot : store.List())
        {
            store.Remove(slot);
        }
    }

    void FullDisks()
    {
        const Folder folder;
        constexpr int NO_MOUNT = 77;
        std::fflush(stdout);
        const pid_t child = fork();
        if (child == 0)
        {
            check::failed = 0;
            if (!MountSmall(folder.path))
            {
                _exit(NO_MOUNT);
            }
            for (const bool durable : {false, true})
            {
                FullDisk(folder.path, 1000, durable);
                FullDisk(folder.path, 20000, durable);
            }
            std::fflush(stdout);
            _exit(check::failed ? 1 : 0);
        }
        int status = 0;
        waitpid(child, &status, 0);
        if (WIFEXITED(status) && WEXITSTATUS(status) == NO_MOUNT)
        {
            std::puts("save_store_test: NOT RUN: a full file system (this system allows no user namespace)");
            return;
        }
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    }

    // Two engines started at once on a new area: one's opening doesn't take away the folder the other
    // is about to write in
    void StartedAtOnce()
    {
        const Folder folder;
        constexpr int AREAS = 2000;
        const pid_t other = Start([&] {
            for (int i = 0; i < AREAS; ++i)
            {
                const fs::path area = folder.path / std::to_string(i);
                while (!fs::exists(area / "slot001.yaml") && !fs::exists(folder.path / "stop"))
                {
                    Open(area);
                }
            }
        });
        std::string message;
        for (int i = 0; i < AREAS; ++i)
        {
            const std::string error = Refused([&] { Open(folder.path / std::to_string(i))->Write("slot001.yaml", "x", false); });
            message = error.empty() ? message : error;
        }
        PutFile(folder.path / "stop", "");
        CHECK(Ended(other));
        CHECK_MSG(message.empty(), message);
    }

    // Two engines appending to the same new file at once: it holds what both did
    void AppendedAtOnce()
    {
        const Folder folder;
        constexpr int FILES = 1000;
        const auto engine = [&](const std::string& own, const std::string& other) {
            const auto storage = Open(folder.path);
            std::string message;
            for (int i = 0; i < FILES && message.empty(); ++i)
            {
                PutFile(folder.path / (own + std::to_string(i)), "");
                while (!fs::exists(folder.path / (other + std::to_string(i))) && !fs::exists(folder.path / "stop"))
                {
                }
                message = Refused([&] { storage->Write("log" + std::to_string(i), own, true); });
            }
            PutFile(folder.path / (message.empty() ? "done" : "stop"), "");
            CHECK_MSG(message.empty(), message);
        };
        const pid_t one = Start([&] { engine("a", "b"); });
        const pid_t two = Start([&] { engine("b", "a"); });
        const bool one_passed = Ended(one), two_passed = Ended(two);
        CHECK(one_passed && two_passed);
        int lost = 0;
        for (int i = 0; i < FILES; ++i)
        {
            lost += FileText(folder.path / ("log" + std::to_string(i))).size() == 2 ? 0 : 1;
        }
        CHECK_EQ(lost, 0);
    }

    // Two running engines on one folder, writing all the time: each finds its own slots whole, and
    // the slot both write holds one or the other's save. One of them keeps opening the area anew.
    void TwoProcesses()
    {
        const Folder folder;
        const auto engine = [&](int own, char letter, bool reopen) {
            auto store = std::make_unique<SaveStore>(Open(folder.path), SLOTS);
            int lost = 0, mixed = 0;
            std::string message;
            for (int i = 0; i < 2000; ++i)
            {
                if (reopen && i % 10 == 0)
                {
                    store = std::make_unique<SaveStore>(Open(folder.path), SLOTS);
                }
                const std::string save = Save(letter, 1000 + static_cast<std::size_t>(i % 50) * 200);
                const std::string error = Refused([&] {
                    store->Write(own, save);
                    lost += store->Read(own) == save ? 0 : 1;
                    store->Write(3, save);
                    const std::string both = store->Read(3).value_or("");
                    mixed += both.size() >= 1000 && both == Save(both.front(), both.size()) ? 0 : 1;
                });
                message = error.empty() ? message : error;
            }
            CHECK_MSG(message.empty(), "engine " + std::to_string(own) + ": " + message);
            CHECK_EQ(lost, 0);
            CHECK_EQ(mixed, 0);
        };
        const pid_t one = Start([&] { engine(1, 'a', false); });
        const pid_t two = Start([&] { engine(2, 'b', true); });
        const bool one_passed = Ended(one), two_passed = Ended(two);
        CHECK(one_passed && two_passed);
        CHECK_EQ(CountFiles(folder.path / ".tmp"), std::size_t{0});
        CHECK(SaveStore(Open(folder.path), SLOTS).List() == (std::vector<int>{1, 2, 3}));
    }
#endif
}

#ifdef __linux__
#if DDS520_FAKE_STAT
// What std::filesystem asks with. The C library's, but for the call that is to fail.
namespace
{
    int Ask(const char* name, const char* path, struct stat* status)
    {
        if (!hidden.path.empty() && std::string_view(path).starts_with(hidden.path.native()) && --hidden.call == 0)
        {
            errno = hidden.error;
            return -1;
        }
        return reinterpret_cast<int (*)(const char*, struct stat*)>(dlsym(RTLD_NEXT, name))(path, status);
    }
}
extern "C" int stat(const char* path, struct stat* status) noexcept
{
    return Ask("stat", path, status);
}
extern "C" int lstat(const char* path, struct stat* status) noexcept
{
    return Ask("lstat", path, status);
}
#endif

// In place of the C library's, for the engine's code in this program too: a power cut can't be
// tested, but the order of things can, and a disk that fails as it is synced or as a file is closed
extern "C" int fsync(int file)
{
    struct stat status{};
    if (fstat(file, &status) == 0 && S_ISDIR(status.st_mode))
    {
        ++syncs.folders;
    }
    else
    {
        ++syncs.files;
        syncs.bytes = static_cast<std::size_t>(status.st_size);
        if (syncs.on_file)
        {
            syncs.on_file();
        }
    }
    if (syncs.fail)
    {
        errno = EIO;
        return -1;
    }
    return static_cast<int>(syscall(SYS_fsync, file));
}

// Closes, then fails once if told to
extern "C" int fclose(std::FILE* file)
{
    static const auto real = reinterpret_cast<int (*)(std::FILE*)>(dlsym(RTLD_NEXT, "fclose"));
    const int result = real(file);
    if (std::exchange(fail_close, false))
    {
        errno = EIO;
        return EOF;
    }
    return result;
}
#endif

int main()
{
    Slots(std::make_shared<MemoryStorage>(std::nullopt, std::nullopt));
    for (const bool durable : {false, true})
    {
        const Folder folder;
        Slots(Open(folder.path, durable));
    }
    Files();
    NoFiles();
    OtherCase();
    TooBig();
    Refusals();
    Temporaries();
    TwoStorages();
#ifdef __linux__
    syncs = {};
    Syncing();
    for (const rlim_t limit : {0, 512})
    {
        for (const std::size_t size : {1000, 20000}) // in the stream's buffer whole, and not
        {
            FailingWrites(limit, size, false);
            FailingWrites(limit, size, true);
        }
    }
    FailingAppend();
    FailingRead();
    Permissions();
    HiddenFiles();
    FullDisks();
    StartedAtOnce();
    AppendedAtOnce();
    TwoProcesses();
#else
    std::puts("save_store_test: NOT RUN: the failing calls and the two processes (Linux only)");
#endif
    std::printf("save_store_test: %d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed ? 1 : 0;
}
