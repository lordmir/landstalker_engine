#ifndef _ITEM_USE_FILES_H_
#define _ITEM_USE_FILES_H_

// items/use/ItemNNN.yaml and items/item_use.yaml (liblandstalker's ItemUse: ScriptData::
// GetItemUseYaml), read for the engine's item-use runner (items/ItemUseRunner.h), which runs
// liblandstalker's model as it is

#include "AssetFiles.h"

#include <landstalker/items/ItemUse.h>

#include <string>
#include <vector>

namespace ItemUseFiles {

constexpr const char* MODULE_PATH = "items/item_use.yaml";
constexpr const char* FOLDER = "items/use";

// Reads the module file and every item file strictly (ItemUse::AllFromYaml: the rooms by their
// rooms/rooms.yaml names), each validated against the archive (flags past flag_count, items past
// item_count, rooms past the list), and refuses a Raw pass (code liblandstalker couldn't read: the
// engine can't run it). The item files are the folder's (or, where the files can't be listed, a
// ROM's, those of the items, 0 to item_count - 1, that exist). Throws std::runtime_error naming the
// archive, the file and why.
Landstalker::ItemUse::ItemUseData Read(const AssetFiles& files, const std::vector<std::string>& room_names, int flag_count, int item_count);

} // namespace ItemUseFiles

#endif // _ITEM_USE_FILES_H_
