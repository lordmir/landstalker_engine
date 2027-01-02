#ifndef _SCRIPT_RESOURCES_H_
#define _SCRIPT_RESOURCES_H_

#include "script/ScriptHost.h"

#include <memory>

class AssetSource;

// What the archive's Lua reaches besides the game (docs/lua_api.md, The archive, Storage), for the
// engine: the files of assets, read-only (a folder archive's only through no symbolic link and no
// Windows device name: AssetFiles::IsContained), and the mod's storage area, natively in the
// engine's preferences folder (PreferencesFolder's mods/<id>/), on the web in this browser's storage
// (/persist/mods/<id>/, the IndexedDB folder the ROM picker mounts, synced after each change, one
// sync at a time). Without a place to keep it (the web build with a bundled ROM mounts none), a
// mod has no storage: its storage calls raise.
script::ScriptResources MakeScriptResources(std::shared_ptr<const AssetSource> assets);

// The player's ceiling over the limits a mod's lua.yaml asks for (docs/lua_api.md, The player's
// ceiling), from the engine's settings (ScriptFiles::ReadCeiling: the command line's --settings
// PATH and --lua-limit KEY=VALUE options; on the web, the page's address gives them,
// ?lua-limit=KEY=VALUE), natively with settings.yaml in the engine's preferences folder as the
// settings file if none is named. Problems are logged.
script::Ceiling ReadLuaCeiling(int argc, char* argv[]);
// scripts with each limit under ceiling (ScriptFiles::Ceiled: each ceiling the player raised, and
// each limit clamped, logged); null without scripts
std::shared_ptr<const script::ScriptLibrary> CeiledScripts(std::shared_ptr<const script::ScriptLibrary> scripts,
                                                           const script::Ceiling& ceiling);

#endif // _SCRIPT_RESOURCES_H_
