#ifndef _ROOM_ACTION_DATA_H_
#define _ROOM_ACTION_DATA_H_

// The room actions (rooms/room_actions.yaml): the game's DoCustomRoomActions chain as data, the
// engine's copy of liblandstalker's RoomActions model (as ConditionData.h is of its conditions).
// Each entry's tests and actions are the conditions' vocabulary (Cond::Test, Cond::Action) with
// the room actions' own parts: the flag_number and pad tests, the hidden and behaviour_word fields,
// set's values and playback target, end_list and retype. The game runs the chain as a room's
// entities spawn, before the flag tables (the engine's evaluator: rooms/RoomActions.h).

#include "conditions/ConditionData.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace RoomAct {

// The tree-warp clearing (#24): on a room playing music (the tree warp's track as the room was
// entered: the previous g_BGM) that isn't a big-tree room (has_warp_tree), with flag set, every
// hostile of the room's first scan slots is hidden
struct TreeWarp
{
    int64_t music = 0;
    int64_t flag = 0;
    int64_t scan = 0;
    bool operator==(const TreeWarp&) const = default;
};

struct Entry
{
    enum class Key : uint8_t
    {
        ROOM,              // room: the room entered (g_CurrentRoom, the story's variant loaded)
        ORIGINAL_ROOM,     // original_room: g_OriginalRoom, the room asked for at the last room
                           // change that wrote it (GameState::original_room)
        TREE_WARP_CLEARING // tree_warp_clearing: its own guard (the music)
    };
    Key key = Key::ROOM;
    uint16_t room = 0;           // ROOM, ORIGINAL_ROOM
    bool continues = false;      // continue: true: the chain goes on past a met guard
    std::vector<Cond::Action> body; // ROOM, ORIGINAL_ROOM: run when the guard holds
    TreeWarp tree_warp;          // TREE_WARP_CLEARING
    // lua: the entry's body as Lua source (a mod's): the body of function(room, original_room), run
    // in its place in the chain with the room_spawn API (docs/lua_api.md, Room spawn)
    std::optional<std::string> lua;
    std::string where;           // "rooms/room_actions.yaml in <archive>: entry 3 (room Room601)", for messages
    // Its short name, for a lua: entry's messages and its Lua chunk ("room_actions.yaml: entry 3
    // (room Room601)"); where if empty
    std::string name;
    bool operator==(const Entry&) const = default;
};

// The chain, in the file's order (the game's), indexed by room as it is read (Index)
struct RoomActionList
{
    std::vector<Entry> entries;
    // The entries a room's load may run, each list in the chain's order: those keyed on each room,
    // on each original room, and the others (the tree-warp clearing). entries is how many entries
    // it indexes (the evaluator refuses a list whose index isn't its own).
    struct ByRoom
    {
        std::map<uint16_t, std::vector<std::size_t>> room;
        std::map<uint16_t, std::vector<std::size_t>> original_room;
        std::vector<std::size_t> other;
        std::size_t entries = 0;
        bool operator==(const ByRoom&) const = default;
    };
    ByRoom index;
    bool operator==(const RoomActionList&) const = default;
};

// Index list's entries by room (RoomActionList::index), as the archive's file is read
inline void Index(RoomActionList& list)
{
    list.index = RoomActionList::ByRoom{};
    for (std::size_t i = 0; i < list.entries.size(); ++i)
    {
        const Entry& entry = list.entries[i];
        switch (entry.key)
        {
        case Entry::Key::ROOM: list.index.room[entry.room].push_back(i); break;
        case Entry::Key::ORIGINAL_ROOM: list.index.original_room[entry.room].push_back(i); break;
        case Entry::Key::TREE_WARP_CLEARING: list.index.other.push_back(i); break;
        }
    }
    list.index.entries = list.entries.size();
}

} // namespace RoomAct

#endif // _ROOM_ACTION_DATA_H_
