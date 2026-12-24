// view_mask_files_test: the engine's reading of rooms/view_masks.yaml (src/assets/ViewMaskFiles):
// the rectangles by room, each layer's; the file's refusals, naming the archive; and a room's
// rectangles refused outside its map or over a cell, in a layer they mask, that a tile swap of the
// room writes. Needs no ROM or archive.
#include "Check.h"
#include "TileSwaps.h"
#include "ViewMaskFiles.h"

#include <algorithm>

#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    const std::vector<std::string> NAMES{"Room000", "Room001", "Room002"};

    std::string Refusal(const std::string& text)
    {
        try
        {
            ViewMaskFiles::Read(text, NAMES, "test.zip");
        }
        catch (const std::runtime_error& e)
        {
            return e.what();
        }
        return {};
    }

    void CheckRead()
    {
        const auto masks = ViewMaskFiles::Read("# a comment\nRoom002:\n  - {x: 3, y: 4, width: 5, height: 6, layer: foreground}\n"
                                               "  - {x: 1, y: 1, width: 1, height: 1, layer: background}\n"
                                               "Room000:\n  - {x: 0, y: 0, width: 2, height: 2, layer: both}\n", NAMES, "test.zip");
        CHECK_EQ(masks.size(), std::size_t{2});
        CHECK(masks.count(1) == 0);
        CHECK(masks.at(2) == (std::vector<RoomViewMask>{{3, 4, 5, 6, true, false}, {1, 1, 1, 1, false, true}}));
        CHECK(masks.at(0) == (std::vector<RoomViewMask>{{0, 0, 2, 2, true, true}}));
        CHECK(ViewMaskFiles::Read("{}\n", NAMES, "test.zip").empty());
        // Refused, naming the file and the archive
        for (const auto& [text, why] : std::vector<std::pair<std::string, std::string>>{
                 {"Room003:\n  - {x: 0, y: 0, width: 1, height: 1, layer: both}\n", "isn't a room"},
                 {"Room001:\n  - {x: 0, y: 0, width: 1, height: 1, layer: both, z: 1}\n", "isn't known"},
                 {"Room001:\n  - {x: 0, y: 0, width: 1, layer: both}\n", "has no height"},
                 {"Room001:\n  - {x: 0, y: 0, width: 1, height: 1, layer: top}\n", "foreground, background or both"},
                 {"Room001:\n  - {x: 0, y: 0, width: -1, height: 1, layer: both}\n", "width must be"},
                 {"Room001: []\n", "at least one"},
                 {"[Room001]\n", "must be a map"},
             })
        {
            const std::string message = Refusal(text);
            CHECK_MSG(message.find(why) != std::string::npos, text + " refused for \"" + why + "\": " + message);
            CHECK_MSG(message.rfind("rooms/view_masks.yaml in test.zip", 0) == 0, "names the file and the archive: " + message);
        }
    }

    // A 10x8 map at (4, 6); swap 0 copies (10-11, 7) onto (5-6, 7), a FLOOR copy (both layers)
    RoomGraphics MakeRoom()
    {
        RoomGraphics room;
        room.map.left = 4;
        room.map.top = 6;
        room.map.width = 10;
        room.map.height = 8;
        room.map.foreground.assign(80, 0);
        room.map.background.assign(80, 0);
        RoomTileSwap swap;
        swap.map = {10, 7, 5, 7, 2, 1};
        swap.heightmap = {12, 12, 12, 12, 1, 1};
        room.tile_swaps = {swap};
        return room;
    }

    std::string CheckRefusal(const RoomGraphics& room, const std::vector<RoomViewMask>& masks)
    {
        try
        {
            ViewMaskFiles::Check(room, masks, "Room007");
        }
        catch (const std::runtime_error& e)
        {
            return e.what();
        }
        return {};
    }

    void CheckRoom()
    {
        RoomGraphics room = MakeRoom();
        // The whole map; the source; a cell beside the destination
        CHECK(CheckRefusal(room, {{4, 6, 10, 8, false, false}}).empty());
        CHECK(CheckRefusal(room, {{10, 7, 2, 1, true, true}, {7, 7, 1, 1, true, true}}).empty());
        // Outside the map, each way
        for (const RoomViewMask& mask : {RoomViewMask{3, 6, 1, 1, true, true}, RoomViewMask{4, 5, 1, 1, true, true},
                                         RoomViewMask{13, 6, 2, 1, true, true}, RoomViewMask{4, 13, 1, 2, true, true}})
        {
            const std::string message = CheckRefusal(room, {mask});
            CHECK_MSG(message.find("isn't inside the map") != std::string::npos && message.rfind("Room007: ", 0) == 0, message);
        }
        // Over a destination, in either layer
        CHECK(CheckRefusal(room, {{6, 7, 1, 1, true, false}}).find("of the foreground, which tile swap 0 writes") != std::string::npos);
        CHECK(CheckRefusal(room, {{4, 6, 3, 3, false, true}}).find("of the background, which tile swap 0 writes") != std::string::npos);
        // A WALL_NE swap writes its foreground a cell on from its background: a mask of the
        // background alone on a cell whose foreground alone is written is right
        RoomTileSwap wall;
        wall.trigger = 3;
        wall.mode = RoomTileSwap::Mode::WALL_NE;
        wall.map = {10, 10, 5, 10, 1, 1};
        room.tile_swaps = {wall};
        std::vector<std::pair<int, int>> foreground, background;
        ForEachTileSwapLayerCell(wall, [&](bool fg, int to_x, int to_y, int, int) { (fg ? foreground : background).push_back({to_x, to_y}); });
        const auto only = std::find_if(foreground.begin(), foreground.end(), [&](const std::pair<int, int>& cell)
        {
            return std::find(background.begin(), background.end(), cell) == background.end();
        });
        CHECK(only != foreground.end());
        if (only != foreground.end())
        {
            CHECK(CheckRefusal(room, {{only->first, only->second, 1, 1, false, true}}).empty());
            CHECK(CheckRefusal(room, {{only->first, only->second, 1, 1, true, false}}).find("which tile swap 3 writes") != std::string::npos);
        }
    }
}

int main()
{
    CheckRead();
    CheckRoom();
    std::printf("view_mask_files_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
