#include "ScriptResources.h"
#include "AssetFiles.h"
#include "AssetSource.h"
#include "ScriptFiles.h"
#include "script/Storage.h"

#include <SDL3/SDL.h>

#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>

// Whether /persist is this browser's storage (the ROM picker mounts it, and loads it from
// IndexedDB before the game starts): a build with a bundled ROM has none
EM_JS(int, js_persist_mounted, (), {
    try {
        return FS.lookupPath("/persist").node.mount.type === IDBFS ? 1 : 0;
    } catch (e) {
        return 0;
    }
});

// The mods' storage written through to IndexedDB: one sync at a time, and one more after it if a
// change came while it ran (FS.syncfs mustn't overlap)
EM_JS(void, js_storage_sync, (), {
    var sync = Module.dds520StorageSync || (Module.dds520StorageSync = { busy: false, again: false });
    if (sync.busy) {
        sync.again = true;
        return;
    }
    sync.busy = true;
    var run = function () {
        FS.syncfs(false, function (err) {
            if (err) {
                console.warn("Mod storage sync failed:", err);
            }
            if (sync.again) {
                sync.again = false;
                run();
            } else {
                sync.busy = false;
            }
        });
    };
    run();
});
#endif

namespace
{
    // The archive's file at path, if a script may read it there (archive paths are checked
    // lexically by the host first)
    void CheckContained(const AssetFiles& files, std::string_view path)
    {
        if (!files.IsContained(std::string(path)))
        {
            throw std::runtime_error("'" + std::string(path) +
                                     "' leads out of the archive's folder (a symbolic link) or names a device");
        }
    }

    // The folder that holds every mod's storage area, or empty if there is none
    std::filesystem::path StorageRoot()
    {
#ifdef __EMSCRIPTEN__
        if (!js_persist_mounted())
        {
            return {};
        }
        return std::filesystem::path("/persist") / "mods";
#else
        char* pref = SDL_GetPrefPath("landstalker_engine", PROJECT_NAME);
        if (!pref)
        {
            return {};
        }
        std::filesystem::path root = std::filesystem::path(reinterpret_cast<const char8_t*>(pref)) / "mods";
        SDL_free(pref);
        return root;
#endif
    }
}

script::ScriptResources MakeScriptResources(std::shared_ptr<const AssetSource> assets)
{
    script::ScriptResources resources;
    resources.archive_size = [assets](std::string_view path) -> std::optional<std::size_t> {
        const AssetFiles& files = assets->GetFiles();
        CheckContained(files, path);
        return files.Size(std::string(path));
    };
    resources.archive_read = [assets](std::string_view path) -> std::optional<std::vector<uint8_t>> {
        const AssetFiles& files = assets->GetFiles();
        CheckContained(files, path);
        return files.Read(std::string(path));
    };
    resources.archive_list = [assets](std::string_view folder) -> std::optional<std::vector<std::string>> {
        const AssetFiles& files = assets->GetFiles();
        CheckContained(files, folder);
        return files.List(std::string(folder));
    };
    // A folder's every call checks the path on the disk (CheckContained), a ZIP's is a lookup
    resources.archive_call_cost =
        dynamic_cast<const FolderFiles*>(&assets->GetFiles()) ? script::FOLDER_ARCHIVE_CALL_COST : 1;
    resources.open_storage = [](std::string_view id, script::Limit bytes, script::Limit files) -> std::shared_ptr<script::Storage> {
        const std::filesystem::path root = StorageRoot();
        if (root.empty())
        {
            return nullptr;
        }
        std::function<void()> on_change;
#ifdef __EMSCRIPTEN__
        on_change = [] { js_storage_sync(); };
#endif
        // The id is lua.yaml's, checked as the archive opened ([a-z0-9_-], not a device's name)
        return std::make_shared<script::FileStorage>(root / std::string(id), bytes, files, std::move(on_change));
    };
#ifdef __EMSCRIPTEN__
    resources.platform = "web";
#else
    resources.platform = "native";
#endif
    resources.version = "dev";
    return resources;
}

script::Ceiling ReadLuaCeiling(int argc, char* argv[])
{
    // The preferences folder's settings.yaml, natively (the web's preferences folder isn't kept)
    std::optional<std::filesystem::path> settings;
#ifndef __EMSCRIPTEN__
    if (char* pref = SDL_GetPrefPath("landstalker_engine", PROJECT_NAME))
    {
        settings = std::filesystem::path(reinterpret_cast<const char8_t*>(pref)) / "settings.yaml";
        SDL_free(pref);
    }
#endif
    return ScriptFiles::ReadCeiling(ScriptFiles::Arguments(argc, argv), settings, [](const std::string& message) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", message.c_str());
    });
}

std::shared_ptr<const script::ScriptLibrary> CeiledScripts(std::shared_ptr<const script::ScriptLibrary> scripts,
                                                           const script::Ceiling& ceiling)
{
    return ScriptFiles::Ceiled(std::move(scripts), ceiling, [](const std::string& message) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s", message.c_str());
    });
}
