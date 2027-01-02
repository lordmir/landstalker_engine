#include "PreferencesFolder.h"

#include <SDL3/SDL.h>

#include <string>
#include <system_error>

namespace
{
    namespace fs = std::filesystem;

    // The system's place for a folder of that name, made if it isn't there; empty if it can't be
    fs::path SystemFolder(const char* name)
    {
        char* pref = SDL_GetPrefPath("landstalker_engine", name);
        if (!pref)
        {
            return {};
        }
        // (UTF-8 on every system, and with a separator at its end)
        const fs::path folder = fs::path(reinterpret_cast<const char8_t*>(pref)).parent_path();
        SDL_free(pref);
        return folder;
    }

    bool HasSomething(const fs::path& folder)
    {
        // (An error, too, if it goes away between the two questions)
        std::error_code error;
        return fs::is_directory(folder, error) && !fs::is_empty(folder, error) && !error;
    }

    fs::path FindFolder()
    {
        const fs::path folder = SystemFolder("data");
        if (folder.empty())
        {
            // A full or read-only disk: what is there already can still be used
            const std::string error = SDL_GetError();
            const fs::path old = SystemFolder("dds520");
            if (!old.empty())
            {
                for (const fs::path& there : {old.parent_path() / "data", old})
                {
                    if (HasSomething(there))
                    {
                        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "The folder data can't be made, so %s is used: %s",
                                    there.filename().string().c_str(), error.c_str());
                        return there;
                    }
                }
            }
            return {};
        }

        // The name until 2027. One rename moves everything or nothing, and it never replaces a folder
        // with something in it. Another copy of the engine may be doing the same now, or (on Windows)
        // some program may have a file there open for a moment: so a few tries.
        const fs::path old = folder.parent_path() / "dds520";
        std::error_code failed;
        for (int tries = 0; tries < 20; ++tries)
        {
            // (In this order: a move by another copy in between leaves nothing in the old one)
            const bool in_use = HasSomething(folder);
            std::error_code ignored;
            if (!HasSomething(old))
            {
                // (Gone is as good as empty: another copy has just moved it)
                std::error_code error;
                if (fs::is_directory(old, ignored) && !fs::is_empty(old, error) && error && error != std::errc::no_such_file_or_directory)
                {
                    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "The engine's folder is data now, and dds520, beside it, can't be read: %s", error.message().c_str());
                }
                return folder;
            }
            if (in_use)
            {
                // (Unless one is a link to the other)
                if (fs::equivalent(old, folder, ignored))
                {
                    return folder;
                }
                SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "The engine's folder is data now: what is still in dds520, beside it, isn't used");
                return folder;
            }
            if (tries > 0)
            {
                SDL_Delay(25);
            }
            // A file or a link of that name is the user's, and remove would take it
            const fs::file_type there = fs::symlink_status(folder, ignored).type();
            if (there != fs::file_type::directory && there != fs::file_type::not_found)
            {
                failed = std::make_error_code(std::errc::file_exists);
                break;
            }
            // Windows renames onto nothing, not even an empty folder (and remove takes only an empty one)
            fs::remove(folder, ignored);
            fs::rename(old, folder, failed);
            if (!failed)
            {
                return folder;
            }
        }
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "The folder dds520 can't be renamed to data, so it is used as it is: %s", failed.message().c_str());
        return old;
    }
}

std::filesystem::path PreferencesFolder()
{
    static const std::filesystem::path folder = FindFolder();
    return folder;
}
