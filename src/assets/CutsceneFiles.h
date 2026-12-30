#ifndef _CUTSCENE_FILES_H_
#define _CUTSCENE_FILES_H_

// cutscenes/CutsceneNNN.yaml and cutscenes/helpers.yaml (liblandstalker's Cutscenes: ScriptData::
// GetCutsceneData, Cutscenes::ToYaml), read for the engine: the cutscene actions the dialogue
// scripts and the entities' scripts start (StartLoCutscene, StartHiCutscene), and the intro's end
// (state/new_game.yaml's intro_end names the cutscenes it is read from)

#include "AssetFiles.h"
#include "state/StateRules.h"

#include <landstalker/cutscenes/Cutscenes.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace CutsceneFiles {

constexpr const char* FOLDER = Landstalker::Cutscenes::ARCHIVE_DIR;
constexpr const char* HELPERS_PATH = Landstalker::Cutscenes::HELPERS_FILE;

// Reads every cutscene file (Cutscene000.yaml up, without a gap: the folder's, or where the files
// can't be listed, a ROM's, those that exist from 0) and the helpers' file strictly
// (Cutscenes::FromYaml, HelpersFromYaml), checks the set (Cutscenes::Check: the vocabulary, the
// locals, the calls' and gotos' targets, the rooms loaded and abandoned), each against the archive
// (a room rooms.yaml lacks, a flag past flag_count, an item past item_count), and refuses Raw code
// (code liblandstalker couldn't read: the engine can't run it). Throws std::runtime_error naming
// the archive, the file and why.
Landstalker::Cutscenes::CutsceneSet Read(const AssetFiles& files, const std::vector<std::string>& room_names, int flag_count, int item_count);

// The intro's end (NewGameRules::IntroEnd) from its cutscenes, in order: the item a take_item
// takes, the room a set {room} sets, the player's cell, sub-position, facing and height its set
// steps set (starting from 0), the flags a clear_flag clears; the room and place the load_room
// before the last one loaded (the room the game proper's load leaves), the last set original_room,
// the last friday: step's states and the last set playback word. The steps the engine doesn't
// apply at the intro's end (dialogue, fades, ...) are skipped, and a call's cutscene isn't read; a
// branch (if, repeat) is refused, as is no take_item, no room or no cell. Throws
// std::runtime_error naming the cutscene and why.
NewGameRules::IntroEnd ReadIntroEnd(const Landstalker::Cutscenes::CutsceneSet& set, const std::vector<uint16_t>& cutscenes,
    const std::vector<std::string>& room_names);

} // namespace CutsceneFiles

#endif // _CUTSCENE_FILES_H_
