#ifndef _VIEW_MASK_FILES_H_
#define _VIEW_MASK_FILES_H_

// rooms/view_masks.yaml (liblandstalker's ViewMasks), read into the rooms' RoomViewMask lists

#include "RoomGraphics.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ViewMaskFiles {

constexpr const char* PATH = "rooms/view_masks.yaml";

// Reads the file strictly (ViewMasks::FromYaml: the rooms by their rooms/rooms.yaml names). Throws
// std::runtime_error naming the archive, where and why. By room index.
std::map<uint16_t, std::vector<RoomViewMask>> Read(const std::string& text, const std::vector<std::string>& room_names,
    const std::string& archive_name);

// Refuses (throws std::runtime_error, beginning with where) a rectangle of masks that isn't all
// inside room's map (as loaded: grown for its swaps), or that holds a cell, in a layer it masks, that
// one of the room's tile swaps writes (that block always shows the room's own map)
void Check(const RoomGraphics& room, const std::vector<RoomViewMask>& masks, const std::string& where);

} // namespace ViewMaskFiles

#endif // _VIEW_MASK_FILES_H_
