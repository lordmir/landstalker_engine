#ifndef _PREFERENCES_FOLDER_H_
#define _PREFERENCES_FOLDER_H_

#include <filesystem>

// The engine's folder for what it keeps for the user (the ROM picked, settings.yaml, the mods'
// storage, the saves), made if it isn't there: landstalker_engine/data in the system's place for such
// folders (SDL_GetPrefPath: ~/.local/share on Linux, %APPDATA% on Windows). Empty if there is none. Its
// name is fixed: with another, what the user has there would be lost to the engine. What is still in a
// folder of the old name, dds520, moves along; if it can't, that folder is used for this run.
// The same for the whole run. Not for the web, which keeps its things in /persist and the browser's
// databases, whatever this is called.
std::filesystem::path PreferencesFolder();

#endif // _PREFERENCES_FOLDER_H_
