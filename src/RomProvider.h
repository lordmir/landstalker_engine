#ifndef _ROM_PROVIDER_H_
#define _ROM_PROVIDER_H_

#include <SDL3/SDL.h>
#include <filesystem>
#include <mutex>
#include <string>

// Finds the Landstalker ROM - or assets archive made from one (see OpenAssetSource), which is
// handled the same way throughout - to run: the one bundled with the build if there is one, else the
// copy cached from an earlier run, else one the user picks - with the native file dialog, or in
// the browser with a file chooser on the page. A picked ROM is cached once it has loaded
// successfully (in the user's data directory, or the browser's IndexedDB storage), so it is only
// asked for once. The user can pick a different one later (Change, or the page's "Change ROM"
// button); it only replaces the current ROM, and the one kept, once it has loaded.
//
// Finding a ROM can involve waiting for the user, so poll for it once a frame.
class RomProvider
{
public:
    enum class Status
    {
        IDLE,      // Nothing to do: the current ROM (if any) stays
        WAITING,   // Waiting for the user, or the browser's storage
        READY,     // Try loading the ROM at GetPath(), then call Accept or Reject
        CANCELLED, // The user declined to pick the first ROM: there is nothing to run
    };

    explicit RomProvider(SDL_Window* window);

    void Start();
    Status Poll();
    const std::filesystem::path& GetPath() const { return path; }
    // Where a picked ROM is kept (a ROM can also be copied there by hand)
    const std::filesystem::path& GetCachePath() const { return cache_path; }
    // Whether the ROM can be changed: not if it is bundled with the build, which always wins
    bool CanChange() const { return !bundled; }

    // Ask the user for a different ROM
    void Change();
    // The ROM loaded: cache it if it isn't already
    void Accept();
    // The ROM didn't load: show why, and ask for another. A cached one is kept until that has loaded.
    void Reject(const std::string& error);

private:
    void AskUser(const std::string& error = "");
    static void SDLCALL OnFileChosen(void* userdata, const char* const* files, int filter);

    SDL_Window* window;
    bool bundled = false;
    bool have_rom = false; // One has loaded, so cancelling a change keeps it
    std::filesystem::path cache_path;

    // Set from the file dialog, which may call back on another thread
    std::mutex mutex;
    std::filesystem::path path;
    Status status = Status::WAITING;
};

#endif // _ROM_PROVIDER_H_
