#ifndef _ROOM_TRANSITIONS_H_
#define _ROOM_TRANSITIONS_H_

#include <cstdint>
#include <functional>
#include <vector>

// The game's RoomTransitionLookup: which room stands in for another as the story goes on (its
// "variant", e.g. Mercator Castle's Entrance Hall at the banquet), while a story flag is set. The
// archive keeps it in the rooms' flags.room_transitions, each entry in the files of both its rooms,
// with its place in the table (order); AssetSource merges them back into the table at open. The
// order is part of what it means (see StoryRoom and OriginalRoom).
struct RoomTransition
{
    uint16_t room = 0;    // The room an arrival is replaced in
    uint16_t variant = 0; // By this one
    uint16_t flag = 0;    // While this flag is set (byte flag >> 3 of g_Flags, bit flag & 7)
    bool operator==(const RoomTransition&) const = default;
};
using RoomTransitions = std::vector<RoomTransition>;

// The room the story has standing in for room: CheckForRoomTransition (roomwarps.asm:286-308). It
// scans the whole table once, in order (:291-305, no early exit): each entry whose room is the room
// so far (cmp.w d0,d1, :294-295) and whose flag is set (btst, :296-300) replaces it with its
// variant (:301), which the later entries then compare with. So a chain A->B, B->C needs the A->B
// entry first, an entry before the one making its room never applies, a later entry for a room
// already replaced no longer matches, and the last entry applied gives the room. is_set says
// whether a flag is set.
inline uint16_t StoryRoom(const RoomTransitions& table, uint16_t room, const std::function<bool(uint16_t)>& is_set)
{
    for (const RoomTransition& entry : table)
    {
        if (entry.room == room && is_set(entry.flag))
        {
            room = entry.variant;
        }
    }
    return room;
}

// The room room stands in for, or room if it stands in for none: GetOriginalRoomNum
// (roomwarps.asm:316-338). The room of the last entry naming room as its variant (:322-330: each
// match overwrites d3, which starts as room, :318), whatever its flag; one step only (d0 isn't
// changed, so no chain is followed back). The game keys a room's extra warps (LoadAllWarps), its
// pit and ladder destinations (FindRoomDest) and its chests (LookupChestContents) on it.
inline uint16_t OriginalRoom(const RoomTransitions& table, uint16_t room)
{
    uint16_t original = room;
    for (const RoomTransition& entry : table)
    {
        if (entry.variant == room)
        {
            original = entry.room;
        }
    }
    return original;
}

#endif // _ROOM_TRANSITIONS_H_
