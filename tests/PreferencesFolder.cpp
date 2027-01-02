// preferences_folder_test: where the engine keeps the user's things (src/PreferencesFolder.h), and the
// move from the folder's old name, dds520, with what is in it: once, whole, with several copies of the
// engine starting at once, and when it fails or is cut short. In a folder of its own (XDG_DATA_HOME).
// Each start is a process of its own, as the folder is the same for the whole run.

#include "Check.h"

#include "PreferencesFolder.h"

#include <SDL3/SDL.h>

#include <csignal>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace
{
    namespace fs = std::filesystem;

    void Put(const fs::path& path, const std::string& text)
    {
        fs::create_directories(path.parent_path());
        std::ofstream(path) << text;
    }

    std::string Get(const fs::path& path)
    {
        std::ifstream in(path);
        return std::string(std::istreambuf_iterator<char>(in), {});
    }

    // What an older engine leaves
    void Fill(const fs::path& folder, const std::string& text)
    {
        Put(folder / "landstalker.bin", text);
        Put(folder / "settings.yaml", text);
        Put(folder / "mods" / "my-mod" / "notes.txt", text);
    }

    bool Holds(const fs::path& folder, const std::string& text)
    {
        return Get(folder / "landstalker.bin") == text && Get(folder / "settings.yaml") == text &&
               Get(folder / "mods" / "my-mod" / "notes.txt") == text;
    }

    pid_t Start(const std::function<bool()>& run)
    {
        const pid_t child = fork();
        if (child == 0)
        {
            _exit(run() ? 0 : 1);
        }
        return child;
    }

    bool Passed(pid_t child)
    {
        int status = 0;
        return child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }

    // An engine starts and finds its folder there, the same one if asked again
    bool Finds(const fs::path& folder)
    {
        return Passed(Start([&] { return PreferencesFolder() == folder && fs::is_directory(folder) && PreferencesFolder() == folder; }));
    }

    // An engine starts, finds its folder there and logs so many warnings
    bool Warns(const fs::path& folder, int times)
    {
        return Passed(Start([&] {
            int warnings = 0;
            SDL_SetLogOutputFunction([](void* count, int, SDL_LogPriority priority, const char*) {
                *static_cast<int*>(count) += priority >= SDL_LOG_PRIORITY_WARN;
            }, &warnings);
            return PreferencesFolder() == folder && warnings == times;
        }));
    }
}

void Run(const fs::path& home)
{
    fs::create_directories(home);
    setenv("XDG_DATA_HOME", home.c_str(), 1);
    setenv("HOME", home.c_str(), 1);
    const fs::path all = home / "landstalker_engine";
    const fs::path now = all / "data";
    const fs::path old = all / "dds520";

    // The first run ever
    CHECK(Finds(now) && !fs::exists(old));
    // A user of the old name, the new one not there, or there and empty: everything moves
    for (const bool there : {false, true})
    {
        fs::remove_all(all);
        Fill(old, "rom");
        if (there)
        {
            fs::create_directories(now);
        }
        CHECK(Finds(now) && !fs::exists(old) && Holds(now, "rom"));
        CHECK(Finds(now) && Holds(now, "rom"));
    }
    // Both in use: each stays as it is, whatever the new one holds
    Fill(old, "older");
    CHECK(Finds(now) && Holds(now, "rom") && Holds(old, "older"));
    fs::remove_all(now);
    fs::create_directories(now / "saves");
    CHECK(Finds(now) && fs::is_directory(now / "saves") && Holds(old, "older"));
    CHECK(Warns(now, 1) && Holds(old, "older"));
    // One is a link to the other, as somebody may make it for an older engine: one folder, nothing to say
    fs::remove_all(all);
    Fill(now, "rom");
    fs::create_directory_symlink("data", old);
    CHECK(Warns(now, 0) && Holds(now, "rom") && fs::is_symlink(old));
    fs::remove_all(all);
    Fill(old, "rom");
    fs::create_directory_symlink("dds520", now);
    CHECK(Warns(now, 0) && Holds(old, "rom") && fs::is_symlink(now));
    // An empty old one, and a file of its name, are left alone
    fs::remove_all(all);
    fs::create_directories(old);
    Fill(now, "rom");
    CHECK(Finds(now) && Holds(now, "rom"));
    fs::remove_all(all);
    fs::create_directories(old);
    CHECK(Finds(now));
    fs::remove_all(all);
    Put(old, "a file");
    CHECK(Finds(now) && Get(old) == "a file");

    // A file or a link of the new name is the user's: it stays, and the old one is used
    fs::remove_all(all);
    Fill(old, "rom");
    Put(now, "a file");
    CHECK(Finds(old) && Holds(old, "rom") && Get(now) == "a file");
    fs::remove(now);
    fs::create_directory_symlink(home / "not there", now);
    CHECK(Finds(old) && Holds(old, "rom") && fs::is_symlink(now));

    // It can't be renamed: the old one is used as it is, until a start that can. (Root may do anything.)
    if (geteuid() != 0)
    {
        fs::remove_all(all);
        Fill(old, "rom");
        fs::create_directories(now);
        fs::permissions(all, fs::perms::owner_read | fs::perms::owner_exec);
        CHECK(Finds(old) && Holds(old, "rom") && fs::is_empty(now));
        // The new one can't even be made (or the disk is full)
        fs::permissions(all, fs::perms::owner_all);
        fs::remove(now);
        fs::permissions(all, fs::perms::owner_read | fs::perms::owner_exec);
        CHECK(Finds(old) && Holds(old, "rom") && !fs::exists(now));
        fs::permissions(all, fs::perms::owner_all);
        fs::create_directories(now);
        fs::permissions(all, fs::perms::owner_read | fs::perms::owner_exec);
        // For the whole run, though the next start could rename it
        CHECK(Passed(Start([&] {
            const bool first = PreferencesFolder() == old;
            fs::permissions(all, fs::perms::owner_all);
            return first && PreferencesFolder() == old && Holds(old, "rom");
        })));
        // What this run keeps there moves along later
        Put(old / "mods" / "my-mod" / "more.txt", "more");
        fs::permissions(all, fs::perms::owner_read | fs::perms::owner_exec);
        // And if it can be renamed soon enough, it is
        const pid_t start = Start([&] { return PreferencesFolder() == now; });
        usleep(100000);
        fs::permissions(all, fs::perms::owner_all);
        CHECK(Passed(start));
        CHECK(Finds(now) && !fs::exists(old) && Holds(now, "rom") && Get(now / "mods" / "my-mod" / "more.txt") == "more");
        // One that can't be read isn't used, which the log says, and stays
        fs::remove_all(all);
        Fill(old, "rom");
        fs::permissions(old, fs::perms::none);
        CHECK(Warns(now, 1));
        fs::permissions(old, fs::perms::owner_all);
        CHECK(Holds(old, "rom") && fs::is_empty(now) && Warns(now, 0) && Holds(now, "rom"));
    }
    else
    {
        std::printf("run as root: a rename that fails isn't tested\n");
    }

    // Engines starting at the same moment: each finds everything in the new folder
    int bad = 0;
    for (int round = 0; round < 300; ++round)
    {
        fs::remove_all(all);
        Fill(old, "rom");
        int gate[2];
        if (pipe(gate) != 0)
        {
            ++bad;
            break;
        }
        std::vector<pid_t> engines;
        for (int i = 0; i < 6; ++i)
        {
            engines.push_back(Start([&] {
                close(gate[1]);
                char byte;
                // (Returns as the gate closes)
                const bool open = read(gate[0], &byte, 1) == 0;
                return open && PreferencesFolder() == now && Holds(now, "rom");
            }));
        }
        close(gate[0]);
        close(gate[1]);
        for (const pid_t engine : engines)
        {
            bad += !Passed(engine);
        }
        bad += fs::exists(old) || !Holds(now, "rom");
    }
    CHECK_MSG(bad == 0, std::to_string(bad) + " of the engines starting together didn't find everything");

    // The empty new folder made and removed all the time, as other copies do for a moment: it never
    // counts as in use
    bad = 0;
    for (int round = 0; round < 300; ++round)
    {
        fs::remove_all(all);
        Fill(old, "rom");
        const pid_t other = Start([&] {
            while (true)
            {
                mkdir(now.c_str(), 0700);
                rmdir(now.c_str());
            }
            return true;
        });
        bad += !Passed(Start([&] { return PreferencesFolder() == now && Holds(now, "rom") && !fs::exists(old); }));
        kill(other, SIGKILL);
        waitpid(other, nullptr, 0);
    }
    CHECK_MSG(bad == 0, std::to_string(bad) + " starts took an empty folder for one in use");

    // Killed at any moment: everything is in one of the two, and the next start has it
    bad = 0;
    for (int round = 0; round < 300; ++round)
    {
        fs::remove_all(all);
        Fill(old, "rom");
        const pid_t engine = Start([] { return !PreferencesFolder().empty(); });
        usleep(round * 2);
        kill(engine, SIGKILL);
        waitpid(engine, nullptr, 0);
        bad += Holds(old, "rom") == Holds(now, "rom");
        bad += !Finds(now) || !Holds(now, "rom") || fs::exists(old);
    }
    CHECK_MSG(bad == 0, std::to_string(bad) + " starts cut short lost something");

    // Nowhere to put it
    fs::remove_all(home);
    Put(home, "a file");
    CHECK(Passed(Start([] { return PreferencesFolder().empty(); })));
}

int main()
{
    char name[] = "/tmp/preferences_folder_XXXXXX";
    if (!mkdtemp(name))
    {
        std::printf("no folder to test in\n");
        return 1;
    }
    const fs::path home = fs::path(name) / "h\xC3\xB4me";
    try
    {
        Run(home);
    }
    catch (const std::exception& e)
    {
        CHECK_MSG(false, e.what());
    }
    std::error_code ignored;
    fs::permissions(home / "landstalker_engine", fs::perms::owner_all, ignored);
    fs::remove_all(name, ignored);
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
