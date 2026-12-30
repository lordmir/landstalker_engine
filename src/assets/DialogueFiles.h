#ifndef _DIALOGUE_FILES_H_
#define _DIALOGUE_FILES_H_

// dialogue/*.yaml and strings/item_articles.yaml (liblandstalker's Dialogue: ScriptData::
// GetDialogueYaml): the game's dialogue scripts, as data (docs/assets_format.md)

#include "AssetFiles.h"

#include <landstalker/dialogue/Dialogue.h>

#include <string>
#include <vector>

namespace DialogueFiles {

// Reads the six dialogue files and (if present) the item articles strictly (Dialogue::AllFromYaml:
// the rooms by their rooms/rooms.yaml names; Dialogue::Check), each validated against the archive
// (flags past flag_count, items past item_count), and refuses Raw code (code liblandstalker couldn't
// read: the engine can't run it). Throws std::runtime_error naming the archive, the file and why.
Landstalker::Dialogue::DialogueData Read(const AssetFiles& files, const std::vector<std::string>& room_names, int flag_count, int item_count);

} // namespace DialogueFiles

#endif // _DIALOGUE_FILES_H_
