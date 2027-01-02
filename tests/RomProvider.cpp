// rom_provider_test: the ROM or assets archive kept for the next start (src/RomProvider.h): picking one
// keeps it, and the one kept is never lost: not to one that doesn't load, a full disk or a kill. In a
// folder of its own (XDG_DATA_HOME), and with a stand-in for zenity, which SDL asks for a file. Each
// start is a process of its own, as the engine's folder is the same for the whole run.

#include "Check.h"

#include "PreferencesFolder.h"
#include "RomProvider.h"

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <sys/resource.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace
{
    namespace fs = std::filesystem;
    using Status = RomProvider::Status;

    fs::path choice; // Names the file the user picks; not there: no dialog can be shown

    void Put(const fs::path& path, const std::string& text)
    {
        std::ofstream(path, std::ios::binary) << text;
    }

    std::string Get(const fs::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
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

    bool Passes(const std::function<bool()>& run)
    {
        int status = 0;
        const pid_t child = Start(run);
        return child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }

    // What the user or the kept file answers
    Status Answer(RomProvider& rom)
    {
        for (int i = 0; i < 10000 && rom.Poll() == Status::WAITING; ++i)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return rom.Poll();
    }

    // Started without one kept, or with one that doesn't load, and file picked and loaded
    bool Picks(const fs::path& file, bool kept)
    {
        Put(choice, file.string() + "\n");
        RomProvider rom(nullptr);
        rom.Start();
        if (kept)
        {
            if (Answer(rom) != Status::READY || rom.GetPath() != rom.GetCachePath())
            {
                return false;
            }
            rom.Reject("no such thing");
        }
        if (Answer(rom) != Status::READY || rom.GetPath() != file)
        {
            return false;
        }
        rom.Accept();
        return rom.Poll() == Status::IDLE;
    }
}

void Run(const fs::path& home)
{
    choice = home / "choice";
    fs::create_directories(home / "bin");
    Put(home / "bin" / "zenity", "#!/bin/sh\nif [ \"$1\" = --version ]; then echo 3.44.0; exit 0; fi\ncat '" + choice.string() + "' 2>/dev/null || exit 2\n");
    fs::permissions(home / "bin" / "zenity", fs::perms::owner_all);
    setenv("PATH", ((home / "bin").string() + ":/usr/bin:/bin").c_str(), 1);
    setenv("XDG_DATA_HOME", home.c_str(), 1);
    setenv("HOME", home.c_str(), 1);
    // (No driver of that kind shows a message box)
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_FILE_DIALOG_DRIVER, "zenity");
    SDL_SetLogPriorities(SDL_LOG_PRIORITY_CRITICAL);

    const fs::path folder = home / "landstalker_engine" / "data";
    const fs::path cached = folder / "landstalker.bin";
    const fs::path fresh = folder / "landstalker.bin.new";
    const std::string first(3000000, '1');
    const std::string second(3500000, '2');
    Put(home / "first.bin", first);
    Put(home / "second.zip", second);

    // None yet: no answer, or one is picked, which is there at the next start
    CHECK(Passes([&] {
        RomProvider rom(nullptr);
        rom.Start();
        return Answer(rom) == Status::CANCELLED;
    }));
    CHECK(Passes([&] { return Picks(home / "first.bin", false); }));
    CHECK(Get(cached) == first && !fs::exists(fresh));
    // The kept one doesn't load: it stays all the same, here without an answer
    fs::remove(choice);
    CHECK(Passes([&] {
        RomProvider rom(nullptr);
        rom.Start();
        if (Answer(rom) != Status::READY || rom.GetPath() != cached)
        {
            return false;
        }
        rom.Reject("its api is newer");
        return Answer(rom) == Status::CANCELLED;
    }));
    CHECK(Get(cached) == first);
    // One picked that doesn't load leaves it as well
    CHECK(Passes([&] {
        Put(choice, (home / "second.zip").string() + "\n");
        RomProvider rom(nullptr);
        rom.Start();
        rom.Accept();
        rom.Change();
        if (Answer(rom) != Status::READY || rom.GetPath() != home / "second.zip")
        {
            return false;
        }
        fs::remove(choice);
        rom.Reject("no archive");
        return Answer(rom) == Status::IDLE;
    }));
    CHECK(Get(cached) == first);

    // The next one that loads takes its place, whatever a kill left there
    Put(fresh, "half");
    fs::permissions(fresh, fs::perms::owner_read);
    CHECK(Passes([&] { return Picks(home / "second.zip", true); }));
    CHECK(Get(cached) == second && !fs::exists(fresh));

    // No room for all of it: the game runs, and the old one is still there
    CHECK(Passes([&] {
        std::signal(SIGXFSZ, SIG_IGN);
        const rlimit room{1000000, 1000000};
        return setrlimit(RLIMIT_FSIZE, &room) == 0 && Picks(home / "first.bin", true);
    }));
    CHECK(Get(cached) == second && !fs::exists(fresh));

    // Killed at any moment: the old one or the new one, whole
    int bad = 0;
    int replaced = 0;
    for (int round = 0; round < 200; ++round)
    {
        Put(cached, second);
        int gate[2];
        if (pipe(gate) != 0)
        {
            ++bad;
            break;
        }
        const pid_t engine = Start([&] {
            Put(choice, (home / "first.bin").string() + "\n");
            RomProvider rom(nullptr);
            rom.Start();
            rom.Reject("no such thing");
            if (Answer(rom) != Status::READY || write(gate[1], "", 1) != 1)
            {
                return false;
            }
            rom.Accept();
            return true;
        });
        char byte;
        bad += read(gate[0], &byte, 1) != 1;
        usleep(round * 15);
        kill(engine, SIGKILL);
        waitpid(engine, nullptr, 0);
        close(gate[0]);
        close(gate[1]);
        const std::string now = Get(cached);
        bad += now != first && now != second;
        replaced += now == first;
    }
    CHECK_MSG(bad == 0, std::to_string(bad) + " kills spoiled the one kept");
    std::printf("%d of 200 kills came after the new one was in place\n", replaced);
}

int main()
{
    char name[] = "/tmp/rom_provider_XXXXXX";
    if (!mkdtemp(name))
    {
        std::printf("no folder to test in\n");
        return 1;
    }
    try
    {
        Run(name);
    }
    catch (const std::exception& e)
    {
        CHECK_MSG(false, e.what());
    }
    std::error_code ignored;
    fs::remove_all(name, ignored);
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
