#ifndef _ROOM_EXITS_H_
#define _ROOM_EXITS_H_

#include "RoomGraphics.h"

#include <cstdint>
#include <optional>
#include <vector>

// One cell of a doorway, and where it leads: an entry of the table the game builds when it loads
// a room (WarpTbl, LoadAllWarps in roomwarps.asm)
struct WarpEntry
{
    int x = 0;          // The doorway cell, in this room's map space
    int y = 0;
    uint16_t room = 0;  // The room it leads to
    int target_x = 0;   // The cell the player arrives on there, in its map space
    int target_y = 0;
};

// The game's table for a room's warps (in the order given): each doorway's cells, one to three in a
// row, each leading to the same cell of the other room's doorway, moved a cell for stairs (see
// RoomWarp::first). As the game, it holds at most 32 cells (no room in any release has more than 26).
std::vector<WarpEntry> BuildWarpTable(const std::vector<RoomWarp>& warps);

// The first entry for cell (x, y), if any (LookupWarpDestination, roomwarps.asm)
const WarpEntry* FindWarp(const std::vector<WarpEntry>& table, int x, int y);

// The foreground blocks a door's graphic covers, which the game clears to open the door when the
// player walks into a doorway in the room's back walls (CheckForDoorNE/NW, doors.asm): (x, y)
// cells of RoomMap::foreground. north_east is true for a door north-east of the player (floor type
// 1), false for one north-west (4). Nothing if the doorway the player is in has no door graphic.
std::optional<std::vector<std::pair<int, int>>> FindDoorBlocks(const RoomMap& map, const std::vector<RoomDoor>& doors, int x, int y,
    bool north_east);

#endif // _ROOM_EXITS_H_
