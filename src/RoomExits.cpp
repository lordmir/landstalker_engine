#include "RoomExits.h"

#include <array>

namespace
{
    // The table's room in the game's RAM (WarpTbl: 32 entries, then the terminator)
    constexpr std::size_t MAX_WARP_ENTRIES = 32;

    constexpr uint8_t FLOOR_TYPE_MASK = 0x3F;
    constexpr uint8_t FLOOR_DOOR_NE = 0x01;
    constexpr uint8_t FLOOR_DOOR_NW = 0x04;

    // A door graphic's size: how many blocks high each of its columns is, and how many columns it
    // has beyond the first (DoorSizes, doors.asm)
    struct DoorSize
    {
        int height;
        int extra_columns;
    };
    constexpr std::array<DoorSize, 4> DOOR_SIZES{{{4, 0}, {4, 1}, {5, 1}, {1, 0}}};
}

std::vector<WarpEntry> BuildWarpTable(const std::vector<RoomWarp>& warps)
{
    std::vector<WarpEntry> table;
    for (const RoomWarp& warp : warps)
    {
        WarpEntry entry{warp.x, warp.y, warp.target, warp.target_x, warp.target_y};
        // Stairs: the arrival is a cell past the other room's stairs, never on them: a cell back (-1)
        // along the stairs going from the entry's first room, a cell on (+1) going from its second
        const int stairs_move = warp.first ? -1 : 1;
        if (warp.type == RoomWarp::Type::STAIRS_SOUTH_EAST)
        {
            entry.target_y += stairs_move;
        }
        else if (warp.type == RoomWarp::Type::STAIRS_SOUTH_WEST)
        {
            entry.target_x += stairs_move;
        }
        // A doorway one to three cells wide along one axis; both over 1 is one cell, as the game
        // reads the size flags. Cell i leads to cell i of the other doorway.
        int cells = 1;
        int step_x = 0;
        int step_y = 0;
        if (warp.width > 1 && warp.height == 1)
        {
            cells = warp.width;
            step_x = 1;
        }
        else if (warp.height > 1 && warp.width == 1)
        {
            cells = warp.height;
            step_y = 1;
        }
        for (int i = 0; i < cells; ++i)
        {
            if (table.size() == MAX_WARP_ENTRIES)
            {
                return table; // The game gives up here (with an alarm)
            }
            table.push_back(entry);
            entry.x += step_x;
            entry.y += step_y;
            entry.target_x += step_x;
            entry.target_y += step_y;
        }
    }
    return table;
}

const WarpEntry* FindWarp(const std::vector<WarpEntry>& table, int x, int y)
{
    for (const WarpEntry& entry : table)
    {
        if (entry.x == x && entry.y == y)
        {
            return &entry;
        }
    }
    return nullptr;
}

std::optional<std::vector<std::pair<int, int>>> FindDoorBlocks(const RoomMap& map, const std::vector<RoomDoor>& doors, int x, int y,
    bool north_east)
{
    // The doorway's corner: its cell nearest the origin along the wall (a door north-east of the
    // player runs along x, one north-west along y)
    const uint8_t type = north_east ? FLOOR_DOOR_NE : FLOOR_DOOR_NW;
    int corner_x = x;
    int corner_y = y;
    if (north_east)
    {
        while ((map.GetHeightmapCell(corner_x - 1, corner_y) & FLOOR_TYPE_MASK) == type)
        {
            --corner_x;
        }
    }
    else
    {
        while ((map.GetHeightmapCell(corner_x, corner_y - 1) & FLOOR_TYPE_MASK) == type)
        {
            --corner_y;
        }
    }
    const RoomDoor* door = nullptr;
    for (const RoomDoor& candidate : doors)
    {
        if (candidate.x == corner_x && candidate.y == corner_y)
        {
            door = &candidate;
            break;
        }
    }
    if (!door)
    {
        return std::nullopt;
    }
    // The graphic stands on the doorway's floor, drawn up the wall: its columns run diagonally up
    // the screen from the block in front of the corner, one block a row (ClearDoorColumn). Block
    // (x, y) of map space is foreground cell (x - left, y - top); the game's sums wrap at 64.
    const DoorSize size = DOOR_SIZES[door->size < DOOR_SIZES.size() ? door->size : DOOR_SIZES.size() - 1];
    const int level = RoomMap::GetCellHeight(map.GetHeightmapCell(corner_x, corner_y));
    const int first_x = (corner_x - size.height - level + 1) & 0x3F;
    const int first_y = (corner_y - size.height - level + (north_east ? 0 : 1)) & 0x3F;
    std::vector<std::pair<int, int>> blocks;
    for (int column = 0; column <= size.extra_columns; ++column)
    {
        for (int k = 0; k < size.height; ++k)
        {
            const int bx = first_x + (north_east ? column : -column) + k - map.left;
            const int by = first_y + k - map.top;
            if (bx >= 0 && by >= 0 && bx < map.width && by < map.height)
            {
                blocks.emplace_back(bx, by);
            }
        }
    }
    return blocks;
}
