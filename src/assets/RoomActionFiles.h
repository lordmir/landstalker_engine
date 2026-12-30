#ifndef _ROOM_ACTION_FILES_H_
#define _ROOM_ACTION_FILES_H_

// rooms/room_actions.yaml (liblandstalker's RoomActions: ScriptData::GetRoomActionsYaml), read
// into the engine's model (rooms/RoomActionData.h)

#include "rooms/RoomActionData.h"

#include <string>
#include <vector>

namespace script {
struct ScriptLibrary;
}

namespace RoomActionFiles {

constexpr const char* PATH = "rooms/room_actions.yaml";

// Reads the file strictly (RoomActions::FromYaml: the rooms by their rooms/rooms.yaml names), and
// refuses a raw: entry (code liblandstalker couldn't read: the engine can't run it), and a flag
// past flag_count. Throws std::runtime_error naming the archive, the entry and why. The list is
// indexed by room (RoomAct::Index).
RoomAct::RoomActionList Read(const std::string& text, const std::vector<std::string>& room_names, int flag_count,
    const std::string& archive_name);

// Each lua: entry's text compiled as the host will compile it (script::CheckLuaRoomActions; nothing
// runs), within the archive's Lua's limits.memory (scripts; null when it didn't load: the default
// limits, the entries still checked though the session will pass them over, logging each).
// Throws std::runtime_error naming every entry that can't compile (its where, the line and the
// message).
void CheckLua(const RoomAct::RoomActionList& list, const script::ScriptLibrary* scripts);

} // namespace RoomActionFiles

#endif // _ROOM_ACTION_FILES_H_
