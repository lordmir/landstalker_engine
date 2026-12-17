#include "EntityPlacement.h"

#include <array>
#include <optional>

namespace
{
    // The room where play begins, and where the player stands in it (CSA_0113, dialogueactions.asm)
    constexpr uint16_t GAME_START_ROOM = 148;
    constexpr int GAME_START_X = 0x20;
    constexpr int GAME_START_Y = 0x26;

    constexpr int SUBCELLS = 16;   // Positions per cell along x and y
    constexpr int LEVEL_HEIGHT = 16; // z per heightmap level
    constexpr int PRIORITY_STEPS = 12;

    // Heightmap property bit: nothing can stand on the cell
    constexpr uint16_t IMPASSABLE = 0x4000;

    struct Cell
    {
        int x;
        int y;
    };

    int HeightAt(const RoomMap& map, Cell cell)
    {
        return RoomMap::GetCellHeight(map.GetHeightmapCell(cell.x, cell.y));
    }

    bool CanStandOn(const RoomMap& map, int x, int y)
    {
        const int hx = x - RoomMap::HEIGHTMAP_OFFSET;
        const int hy = y - RoomMap::HEIGHTMAP_OFFSET;
        return hx >= 0 && hy >= 0 && hx < map.heightmap_width && hy < map.heightmap_height &&
            (map.GetHeightmapCell(x, y) & IMPASSABLE) == 0;
    }

    EntityPosition StandingAt(const RoomMap& map, int x, int y)
    {
        EntityPosition position;
        position.x = x;
        position.y = y;
        position.z = GetFloorZ(map, x, y);
        return position;
    }
}

PixelPosition GetEntityAnchor(const RoomMap& map, const EntityPosition& position)
{
    // The game draws a sprite at ((cx - cy), (cx + cy) / 2) relative to the camera, where (cx, cy)
    // is its position in sixteenths of a cell less z: so z lifts it straight up the screen. The
    // map's foreground block at layer cell (i, j) is in the same space at map cell (left + i,
    // top + j); taking the two together puts the anchor here in the layer images.
    const int cx = position.x * SUBCELLS + position.sub_x;
    const int cy = position.y * SUBCELLS + position.sub_y;
    PixelPosition anchor;
    anchor.x = (cx - cy) + 16 * (map.height - 1) + 16 * map.top - 8 * map.left + 16;
    const int sum = cx + cy;
    anchor.y = (sum >= 0 ? sum / 2 : -((-sum + 1) / 2)) - position.z - 8 * map.left;
    return anchor;
}

bool IsSpriteHighPriority(const RoomMap& map, const EntityPosition& original, int size)
{
    // A sprite bigger than the player's is judged as if it stood size - 8 sixteenths of a cell
    // further along x and y. As in the game, a step past the cell's edge moves into the next cell
    // (only the next, however far over it goes), keeping the position within the cell.
    EntityPosition position = original;
    if (size > 8)
    {
        const int along = size - 8;
        position.x += position.sub_x + along >= SUBCELLS ? 1 : 0;
        position.y += position.sub_y + along >= SUBCELLS ? 1 : 0;
        position.sub_x = (position.sub_x + along) & (SUBCELLS - 1);
        position.sub_y = (position.sub_y + along) & (SUBCELLS - 1);
    }

    // The cells in front of the sprite, towards the camera (UpdateSpritePriority): A to its south-
    // east, B to its south, C to its south-west, and D whichever diagonal neighbour its position
    // within the cell leans towards
    const int sx = position.sub_x;
    const int sy = position.sub_y;
    Cell a{position.x + 1, position.y};
    Cell b{position.x + 1, position.y + 1};
    Cell c{position.x, position.y + 1};
    Cell d = b;
    if (sx > sy)
    {
        d = (sx == 8 && sy == 7) ? Cell{position.x + 1, position.y} : Cell{position.x + 1, position.y - 1};
    }
    else if (sx < sy)
    {
        d = (sy == 8 && sx == 7) ? Cell{position.x, position.y + 1} : Cell{position.x - 1, position.y + 1};
    }
    const auto shift = [](Cell& cell, int step)
    {
        cell.x += step;
        cell.y += step;
    };
    if (sx > 8)
    {
        shift(a, 1);
        shift(d, 1);
    }
    if (sy > 8)
    {
        shift(c, 1);
        shift(d, 1);
        if (sx > 8)
        {
            shift(b, 1);
            shift(d, -1);
        }
    }

    // Walk them towards the camera, one level higher each step: the line of sight from the sprite
    int level = position.z / LEVEL_HEIGHT;
    for (int step = 0; step < PRIORITY_STEPS; ++step)
    {
        for (const Cell& cell : {a, b, c, d})
        {
            if (HeightAt(map, cell) > level)
            {
                return false;
            }
        }
        ++level;
        for (Cell* cell : {&a, &b, &c, &d})
        {
            shift(*cell, 1);
        }
    }
    return true;
}

void CentreWideSprite(EntityPosition& position, int size, int min_size, int offset)
{
    if (size < min_size)
    {
        return;
    }
    // Floor division, so the position within the cell stays 0-15 whichever way it moves
    const auto move = [offset](int& cell, int& sub)
    {
        const int total = cell * SUBCELLS + sub + offset;
        cell = total >= 0 ? total / SUBCELLS : -((-total + SUBCELLS - 1) / SUBCELLS);
        sub = total - cell * SUBCELLS;
    };
    move(position.x, position.sub_x);
    move(position.y, position.sub_y);
}

int GetFloorZ(const RoomMap& map, int x, int y)
{
    return RoomMap::GetCellHeight(map.GetHeightmapCell(x, y)) * LEVEL_HEIGHT;
}

EntityPosition FindPlayerStart(const RoomGraphics& room)
{
    const RoomMap& map = room.map;
    if (room.info.index == GAME_START_ROOM && CanStandOn(map, GAME_START_X, GAME_START_Y))
    {
        return StandingAt(map, GAME_START_X, GAME_START_Y);
    }

    // A doorway: the player arrives on it. Not on a stairway, though, which would take them away at
    // once: on the cell they arrive on from the other room, a cell past it (towards the wall it
    // climbs to, from the second room, see RoomWarp::first).
    std::optional<EntityPosition> hidden_doorway;
    for (const RoomWarp& warp : room.warps)
    {
        int x = warp.x;
        int y = warp.y;
        const int stairs_move = warp.first ? 1 : -1;
        if (warp.type == RoomWarp::Type::STAIRS_SOUTH_EAST)
        {
            y += stairs_move;
        }
        else if (warp.type == RoomWarp::Type::STAIRS_SOUTH_WEST)
        {
            x += stairs_move;
        }
        if (!CanStandOn(map, x, y))
        {
            continue;
        }
        const EntityPosition position = StandingAt(map, x, y);
        if (IsSpriteHighPriority(map, position))
        {
            return position;
        }
        if (!hidden_doorway)
        {
            hidden_doorway = position; // Scenery may be in front of the player here: keep looking
        }
    }
    if (hidden_doorway)
    {
        return *hidden_doorway;
    }

    // The first cell, row by row, that is plain floor (_findFloorTile): passable, and no door,
    // ladder or other special cell type
    for (int hy = 0; hy < map.heightmap_height; ++hy)
    {
        for (int hx = 0; hx < map.heightmap_width; ++hx)
        {
            const int x = hx + RoomMap::HEIGHTMAP_OFFSET;
            const int y = hy + RoomMap::HEIGHTMAP_OFFSET;
            if ((map.GetHeightmapCell(x, y) & 0x403F) == 0)
            {
                return StandingAt(map, x, y);
            }
        }
    }
    // A room with no floor at all: the middle of the heightmap
    return StandingAt(map, map.heightmap_width / 2 + RoomMap::HEIGHTMAP_OFFSET,
        map.heightmap_height / 2 + RoomMap::HEIGHTMAP_OFFSET);
}
