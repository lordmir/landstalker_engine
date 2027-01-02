#include "RomProvider.h"

#include "PreferencesFolder.h"

#include <system_error>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>

// Glue to src/web/rom_picker.js
EM_JS(void, js_rom_picker_start, (const char* cache_path, const char* picked_path),
    { Module.romPicker.start(UTF8ToString(cache_path), UTF8ToString(picked_path)); });
EM_JS(int, js_rom_picker_get_state, (), { return Module.romPicker.getState(); });
EM_JS(void, js_rom_picker_change, (), { Module.romPicker.change(); });
EM_JS(void, js_rom_picker_accept, (), { Module.romPicker.accept(); });
EM_JS(void, js_rom_picker_reject, (const char* error), { Module.romPicker.reject(UTF8ToString(error)); });

// rom_picker.js STATE values
enum class WebPickerState { WAITING = 0, CACHED = 1, PICKED = 2, IDLE = 3 };

static const char* WEB_CACHE_PATH = "/persist/landstalker.bin"; // IDBFS, kept in IndexedDB
static const char* WEB_PICKED_PATH = "/tmp/picked_rom.bin";     // In memory until it has loaded
#endif

// A ROM or an assets archive, told apart by their contents when loaded
static const char* CACHE_FILENAME = "landstalker.bin";

// For a message. (string() throws on Windows for a name its code page doesn't have.)
static std::string PathText(const std::filesystem::path& path)
{
    const auto utf8 = path.u8string();
    return std::string(utf8.begin(), utf8.end());
}

#ifndef __EMSCRIPTEN__
// Copies a file into another's place. That one stays as it was until the copy is whole, so a full disk
// or a kill doesn't cost it.
static void Replace(const std::filesystem::path& from, const std::filesystem::path& to, std::error_code& ec)
{
    namespace fs = std::filesystem;
    fs::path fresh = to;
    fresh += ".new";
    std::error_code ignored;
    fs::remove(fresh, ignored); // (One a kill left may be read-only)
    fs::copy_file(from, fresh, ec);
    // (copy_file can call a copy cut short done)
    if (!ec)
    {
        const auto size = fs::file_size(from, ec);
        if (!ec && fs::file_size(fresh, ignored) != size)
        {
            ec = std::make_error_code(std::errc::io_error);
        }
    }
    if (!ec)
    {
        fs::rename(fresh, to, ec);
    }
    if (ec)
    {
        fs::remove(fresh, ignored);
    }
}
#endif

RomProvider::RomProvider(SDL_Window* window)
    : window(window)
{
}

void RomProvider::Start()
{
    std::error_code ec;
    if (std::filesystem::exists(ROM_PATH, ec))
    {
        path = ROM_PATH;
        bundled = true;
        status = Status::READY;
        return;
    }
#ifdef __EMSCRIPTEN__
    cache_path = WEB_CACHE_PATH;
    js_rom_picker_start(WEB_CACHE_PATH, WEB_PICKED_PATH);
#else
    if (const std::filesystem::path folder = PreferencesFolder(); !folder.empty())
    {
        cache_path = folder / CACHE_FILENAME;
    }
    if (!cache_path.empty() && std::filesystem::exists(cache_path, ec))
    {
        path = cache_path;
        status = Status::READY;
        return;
    }
    AskUser();
#endif
}

RomProvider::Status RomProvider::Poll()
{
#ifdef __EMSCRIPTEN__
    if (!bundled)
    {
        // The page drives the picker, including the "Change ROM" button
        switch (static_cast<WebPickerState>(js_rom_picker_get_state()))
        {
        case WebPickerState::CACHED:
            path = WEB_CACHE_PATH;
            status = Status::READY;
            break;
        case WebPickerState::PICKED:
            path = WEB_PICKED_PATH;
            status = Status::READY;
            break;
        case WebPickerState::WAITING:
            status = Status::WAITING;
            break;
        case WebPickerState::IDLE:
            status = Status::IDLE;
            break;
        }
    }
#endif
    std::lock_guard lock(mutex);
    return status;
}

void RomProvider::Change()
{
    if (!CanChange())
    {
        SDL_Log("The ROM is bundled with this build, so it can't be changed");
    }
    else if (Poll() == Status::IDLE)
    {
#ifdef __EMSCRIPTEN__
        js_rom_picker_change();
#else
        status = Status::WAITING;
        AskUser();
#endif
    }
}

void RomProvider::Accept()
{
    SDL_Log("Using: %s", PathText(path).c_str());
    have_rom = true;
    {
        std::lock_guard lock(mutex);
        status = Status::IDLE;
    }
    if (bundled)
    {
        return;
    }
#ifdef __EMSCRIPTEN__
    js_rom_picker_accept();
#else
    if (path != cache_path && !cache_path.empty())
    {
        std::error_code ec;
        std::filesystem::create_directories(cache_path.parent_path(), ec);
        Replace(path, cache_path, ec);
        if (ec)
        {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Could not cache the file at %s: %s", PathText(cache_path).c_str(), ec.message().c_str());
        }
        else
        {
            SDL_Log("Cached the file at %s", PathText(cache_path).c_str());
        }
    }
#endif
}

void RomProvider::Reject(const std::string& error)
{
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Unable to load %s: %s", PathText(path).c_str(), error.c_str());
    std::unique_lock lock(mutex);
    if (bundled)
    {
        // A broken bundled ROM is a build problem: there is nothing else to run
        status = Status::CANCELLED;
        return;
    }
    status = Status::WAITING;
    lock.unlock();
#ifdef __EMSCRIPTEN__
    js_rom_picker_reject(error.c_str());
#else
    // (The one kept stays until another has loaded: it may be the user's only copy, and right for a newer engine)
    AskUser(error);
#endif
}

void RomProvider::AskUser(const std::string& error)
{
#ifndef __EMSCRIPTEN__
    // First time round, explain what is needed; when changing ROM, the dialog speaks for itself
    if (!error.empty())
    {
        const std::string message = "That file could not be loaded:\n" + error + "\n\nPlease choose a Landstalker ROM, or an assets archive made from one.";
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, PROJECT_NAME, message.c_str(), window);
    }
    else if (!have_rom)
    {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, PROJECT_NAME,
            "To play, choose your Landstalker ROM (any release), or an assets archive (.zip) made from one "
            "with extract_assets. It will be kept so you only need to do this once.", window);
    }

    // Filters must stay valid until the dialog calls back
    static const SDL_DialogFileFilter FILTERS[] = {
        {"Landstalker ROMs and assets archives", "bin;md;gen;zip"},
        {"Mega Drive / Genesis ROMs", "bin;md;gen"},
        {"Assets archives", "zip"},
        {"All files", "*"},
    };
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, const_cast<SDL_DialogFileFilter*>(FILTERS));
    SDL_SetNumberProperty(props, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, SDL_arraysize(FILTERS));
    SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, window);
    SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_TITLE_STRING, "Choose your Landstalker ROM or assets archive");
    SDL_ShowFileDialogWithProperties(SDL_FILEDIALOG_OPENFILE, &RomProvider::OnFileChosen, this, props);
    SDL_DestroyProperties(props);
#endif
}

void SDLCALL RomProvider::OnFileChosen(void* userdata, const char* const* files, int filter)
{
    auto* self = static_cast<RomProvider*>(userdata);
    std::lock_guard lock(self->mutex);
    if (files == nullptr || files[0] == nullptr)
    {
        if (files == nullptr)
        {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Unable to show the file dialog: %s", SDL_GetError());
        }
        // Cancelling a change keeps the current ROM; without one there is nothing to run
        self->status = self->have_rom ? Status::IDLE : Status::CANCELLED;
    }
    else
    {
        self->path = files[0];
        self->status = Status::READY;
    }
}
