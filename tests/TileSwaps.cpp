// tile_swaps_test: the game's tile swaps (src/TileSwaps), on hand-made maps. Needs no ROM or archive.
// - ApplyTileSwap: the three modes' cells (DoMapTileSwap, mapflagchanges.asm:162-215: a rectangle;
//   the foreground a cell on, each row a cell along; columns, the background a row down) and the
//   heightmap's rectangle (SwapHMTiles, :227-240), worked by hand, the tiles and the heightmap
//   before and after; a copy whose source and destination overlap reads what it has written, in
//   each mode; cells read outside the map are the game's padding (block 0, heightmap $4000);
// - the same, on 400 random swaps over a whole 74x74 buffer, against the reference model's
//   (reference/behav_state_model.h, MapTileSwap and HMTileSwap, transliterated from the asm);
// - TileSwapJournal: every cell written put back;
// - GrowMapForTileSwaps: the layers grown to every cell written, the room's cells kept where they
//   were, the new ones block 0; the heightmap grown to its right and bottom with $4000; a heightmap
//   cell written before its first refused;
// - ApplyRoomLoadTileSwaps (CheckRoomGfxFlags, :9-90): RoomGfxSwapFlags' entries then
//   LockedDoorGfxSwapFlags' (each if its flag is set, or always), then the tree warp's (its gate
//   flag, its flag and the next all set), in that order; FindTileSwap: the room's first swap with
//   the trigger, or none.
// Exits 1 if a check fails.
#include "collision/Check.h"

#include "TileSwaps.h"
#include "behav_state_model.h"

#include <cstdio>
#include <random>
#include <set>
#include <stdexcept>

namespace
{
    // A map of w x h cells at (left, top) whose words say where they are: the foreground's $1yxx...,
    // the background's $2..., the heightmap's (from cell (12, 12)) $0yxx
    RoomMap MakeMap(int left, int top, int w, int h, int hw = 0, int hh = 0)
    {
        RoomMap map;
        map.left = left;
        map.top = top;
        map.width = w;
        map.height = h;
        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x)
            {
                map.foreground.push_back(static_cast<uint16_t>(0x1000 | (top + y) << 6 | (left + x)));
                map.background.push_back(static_cast<uint16_t>(0x2000 | (top + y) << 6 | (left + x)));
            }
        }
        map.heightmap_width = hw;
        map.heightmap_height = hh;
        for (int y = 0; y < hh; ++y)
        {
            for (int x = 0; x < hw; ++x)
            {
                map.heightmap.push_back(static_cast<uint16_t>((y & 0xF) << 8 | (12 + y) << 4 | (x & 0xF)));
            }
        }
        return map;
    }
    uint16_t Fg(const RoomMap& map, int x, int y)
    {
        return map.foreground[static_cast<std::size_t>((y - map.top) * map.width + (x - map.left))];
    }
    uint16_t Bg(const RoomMap& map, int x, int y)
    {
        return map.background[static_cast<std::size_t>((y - map.top) * map.width + (x - map.left))];
    }
    RoomTileSwap MakeSwap(RoomTileSwap::Mode mode, RoomTileSwap::Copy map, RoomTileSwap::Copy heightmap = {0, 0, 0, 0, 0, 0},
                          uint8_t trigger = 0)
    {
        RoomTileSwap swap;
        swap.trigger = trigger;
        swap.mode = mode;
        swap.map = map;
        swap.heightmap = heightmap;
        return swap;
    }
    // A heightmap copy that writes nothing (width 0: no real swap has one, but the copies loop on it)
    constexpr RoomTileSwap::Copy NO_HEIGHTMAP{12, 12, 12, 12, 0, 0};

    // The cells that differ between two maps of the same rect: layers' and the heightmap's
    int Changed(const RoomMap& a, const RoomMap& b)
    {
        int n = 0;
        for (std::size_t i = 0; i < a.foreground.size(); ++i)
        {
            n += a.foreground[i] != b.foreground[i];
            n += a.background[i] != b.background[i];
        }
        for (std::size_t i = 0; i < a.heightmap.size(); ++i)
        {
            n += a.heightmap[i] != b.heightmap[i];
        }
        return n;
    }

    void CheckModes()
    {
        // Mode 0: (2, 3)-(3, 4) onto (6, 3), both layers; the heightmap (14, 14)-(15, 14) onto (16, 15)
        {
            const RoomMap before = MakeMap(0, 0, 12, 12, 8, 8);
            RoomMap map = before;
            ApplyTileSwap(map, MakeSwap(RoomTileSwap::Mode::FLOOR, {2, 3, 6, 3, 2, 2}, {14, 14, 16, 15, 2, 1}));
            for (const auto& [to_x, to_y, from_x, from_y] : {std::array{6, 3, 2, 3}, {7, 3, 3, 3}, {6, 4, 2, 4}, {7, 4, 3, 4}})
            {
                CHECK_EQ(Fg(map, to_x, to_y), Fg(before, from_x, from_y));
                CHECK_EQ(Bg(map, to_x, to_y), Bg(before, from_x, from_y));
            }
            CHECK_EQ(map.GetHeightmapCell(16, 15), before.GetHeightmapCell(14, 14));
            CHECK_EQ(map.GetHeightmapCell(17, 15), before.GetHeightmapCell(15, 14));
            // 8 layer words and 2 heightmap cells: nothing else
            CHECK_EQ(Changed(before, map), 10);
            // A copy, not an exchange: the source as it was
            CHECK_EQ(Fg(map, 2, 3), Fg(before, 2, 3));
        }
        // Mode 1, along a wall facing north-east: row r, cell i: the foreground (6 + r + i, 1 + r) from
        // (2 + r + i, 1 + r), the background (5 + r + i, 1 + r) from (1 + r + i, 1 + r)
        {
            const RoomMap before = MakeMap(0, 0, 12, 12);
            RoomMap map = before;
            ApplyTileSwap(map, MakeSwap(RoomTileSwap::Mode::WALL_NE, {1, 1, 5, 1, 2, 2}, NO_HEIGHTMAP));
            for (const auto& [to_x, to_y, from_x, from_y] : {std::array{6, 1, 2, 1}, {7, 1, 3, 1}, {7, 2, 3, 2}, {8, 2, 4, 2}})
            {
                CHECK_EQ(Fg(map, to_x, to_y), Fg(before, from_x, from_y));
            }
            for (const auto& [to_x, to_y, from_x, from_y] : {std::array{5, 1, 1, 1}, {6, 1, 2, 1}, {6, 2, 2, 2}, {7, 2, 3, 2}})
            {
                CHECK_EQ(Bg(map, to_x, to_y), Bg(before, from_x, from_y));
            }
            CHECK_EQ(Changed(before, map), 8);
        }
        // Mode 2, along a wall facing north-west: column k, cell i down it: the foreground (1 + k,
        // 6 + k + i) from (1 + k, 1 + k + i), the background a row lower, from a row lower
        {
            const RoomMap before = MakeMap(0, 0, 12, 12);
            RoomMap map = before;
            ApplyTileSwap(map, MakeSwap(RoomTileSwap::Mode::WALL_NW, {1, 1, 1, 6, 2, 2}, NO_HEIGHTMAP));
            for (const auto& [to_x, to_y, from_x, from_y] : {std::array{1, 6, 1, 1}, {1, 7, 1, 2}, {2, 7, 2, 2}, {2, 8, 2, 3}})
            {
                CHECK_EQ(Fg(map, to_x, to_y), Fg(before, from_x, from_y));
            }
            for (const auto& [to_x, to_y, from_x, from_y] : {std::array{1, 7, 1, 2}, {1, 8, 1, 3}, {2, 8, 2, 3}, {2, 9, 2, 4}})
            {
                CHECK_EQ(Bg(map, to_x, to_y), Bg(before, from_x, from_y));
            }
            CHECK_EQ(Changed(before, map), 8);
        }
    }

    // Each mode's copy reads the cells it has already written, in the game's order
    void CheckOverlaps()
    {
        const RoomMap before = MakeMap(0, 0, 12, 12, 8, 8);
        // Mode 0, a row onto itself a cell on: every cell the first's
        RoomMap map = before;
        ApplyTileSwap(map, MakeSwap(RoomTileSwap::Mode::FLOOR, {2, 2, 3, 2, 3, 1}, {12, 13, 13, 13, 3, 1}));
        for (int x = 3; x <= 5; ++x)
        {
            CHECK_EQ(Fg(map, x, 2), Fg(before, 2, 2));
            CHECK_EQ(Bg(map, x, 2), Bg(before, 2, 2));
            CHECK_EQ(map.GetHeightmapCell(x + 10, 13), before.GetHeightmapCell(12, 13));
        }
        // Mode 1, likewise: the foreground's first cell is (2, 1), the background's (1, 1)
        map = before;
        ApplyTileSwap(map, MakeSwap(RoomTileSwap::Mode::WALL_NE, {1, 1, 2, 1, 2, 1}, NO_HEIGHTMAP));
        CHECK_EQ(Fg(map, 3, 1), Fg(before, 2, 1));
        CHECK_EQ(Fg(map, 4, 1), Fg(before, 2, 1));
        CHECK_EQ(Bg(map, 2, 1), Bg(before, 1, 1));
        CHECK_EQ(Bg(map, 3, 1), Bg(before, 1, 1));
        // Mode 2, a column onto itself a row down: the foreground's first cell is (1, 1), the
        // background's (1, 2)
        map = before;
        ApplyTileSwap(map, MakeSwap(RoomTileSwap::Mode::WALL_NW, {1, 1, 1, 2, 3, 1}, NO_HEIGHTMAP));
        for (int y = 2; y <= 4; ++y)
        {
            CHECK_EQ(Fg(map, 1, y), Fg(before, 1, 1));
            CHECK_EQ(Bg(map, 1, y + 1), Bg(before, 1, 2));
        }
    }

    // Cells read outside the map are the game's buffers' padding there
    void CheckPadding()
    {
        RoomMap map = MakeMap(4, 4, 6, 6, 4, 4);
        ApplyTileSwap(map, MakeSwap(RoomTileSwap::Mode::FLOOR, {0, 0, 5, 5, 2, 1}, {30, 30, 13, 13, 2, 1}));
        CHECK_EQ(Fg(map, 5, 5), 0);
        CHECK_EQ(Bg(map, 6, 5), 0);
        CHECK_EQ(map.GetHeightmapCell(13, 13), RoomMap::OUTSIDE_HEIGHTMAP);
        CHECK_EQ(map.GetHeightmapCell(14, 13), RoomMap::OUTSIDE_HEIGHTMAP);
    }

    // Random swaps over a whole 74x74 buffer, against the reference model's copies
    void CheckAgainstModel()
    {
        constexpr int CELLS = lsbs::StateRam::kStrideCells;
        std::mt19937 random(520);
        const auto pick = [&random](int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(random); };
        int compared = 0;
        for (int round = 0; round < 400; ++round)
        {
            // The engine's map: the whole buffer; its heightmap from (12, 12) to the buffer's end
            RoomMap map;
            map.width = map.height = CELLS;
            map.heightmap_width = map.heightmap_height = CELLS - RoomMap::HEIGHTMAP_OFFSET;
            lsbs::StateRam ram;
            lsgm::GridHeightmap grid;
            ram.heightmap = &grid;
            for (int i = 0; i < CELLS * CELLS; ++i)
            {
                ram.fg[static_cast<std::size_t>(i)] = static_cast<uint16_t>(random());
                ram.bg[static_cast<std::size_t>(i)] = static_cast<uint16_t>(random());
            }
            map.foreground = ram.fg;
            map.background = ram.bg;
            for (int y = RoomMap::HEIGHTMAP_OFFSET; y < CELLS; ++y)
            {
                for (int x = RoomMap::HEIGHTMAP_OFFSET; x < CELLS; ++x)
                {
                    const auto word = static_cast<uint16_t>(random());
                    grid.set(x, y, static_cast<uint8_t>(word >> 8), static_cast<uint8_t>(word));
                    map.heightmap.push_back(word);
                }
            }
            // A swap whose cells all lie in the buffer (mode 1 and 2 go a cell along and a row down
            // more), source and destination often overlapping
            const int mode = pick(0, 2);
            const int w = pick(1, 6), h = pick(1, 6);
            const int span_x = w + h + 1, span_y = w + h + 1;
            std::array<uint8_t, 16> entry{};
            const int sx = pick(0, CELLS - span_x - 1), sy = pick(0, CELLS - span_y - 1);
            const int dx = std::clamp(sx + pick(-3, 3), 0, CELLS - span_x - 1), dy = std::clamp(sy + pick(-3, 3), 0, CELLS - span_y - 1);
            const int hw = pick(1, 6), hh = pick(1, 6);
            const int hsx = pick(12, CELLS - hw), hsy = pick(12, CELLS - hh);
            const int hdx = std::clamp(hsx + pick(-2, 2), 12, CELLS - hw), hdy = std::clamp(hsy + pick(-2, 2), 12, CELLS - hh);
            entry = {uint8_t(sx), uint8_t(sy), uint8_t(dx), uint8_t(dy), uint8_t(w - 1), uint8_t(h - 1), uint8_t(hsx), uint8_t(hsy),
                     uint8_t(hdx), uint8_t(hdy), uint8_t(hw - 1), uint8_t(hh - 1), 0, 1, 0x08, uint8_t(mode)};
            lsbs::HMTileSwap(ram, entry);
            lsbs::MapTileSwap(ram, entry);
            ApplyTileSwap(map, MakeSwap(static_cast<RoomTileSwap::Mode>(mode), {sx, sy, dx, dy, w, h}, {hsx, hsy, hdx, hdy, hw, hh}));
            bool same = map.foreground == ram.fg && map.background == ram.bg;
            for (int y = RoomMap::HEIGHTMAP_OFFSET; y < CELLS && same; ++y)
            {
                for (int x = RoomMap::HEIGHTMAP_OFFSET; x < CELLS; ++x)
                {
                    const std::size_t o = static_cast<std::size_t>(y * lsgm::GridHeightmap::kStride + x * 2);
                    same = same && map.GetHeightmapCell(x, y) == (grid.bytes[o] << 8 | grid.bytes[o + 1]);
                }
            }
            CHECK_MSG(same, "round " + std::to_string(round) + ", mode " + std::to_string(mode) + ": the engine's cells differ from the model's");
            ++compared;
        }
        CHECK_EQ(compared, 400);
    }

    void CheckJournal()
    {
        const RoomMap before = MakeMap(0, 0, 12, 12, 8, 8);
        RoomMap map = before;
        TileSwapJournal journal;
        ApplyTileSwap(map, MakeSwap(RoomTileSwap::Mode::FLOOR, {2, 2, 3, 2, 3, 2}, {12, 12, 14, 13, 2, 2}), &journal);
        const std::size_t first = journal.writes.size();
        CHECK_EQ(first, 6u * 2 + 4);
        const RoomMap after_first = map;
        ApplyTileSwap(map, MakeSwap(RoomTileSwap::Mode::WALL_NW, {1, 1, 4, 4, 2, 2}, NO_HEIGHTMAP), &journal);
        journal.Undo(first);
        CHECK(map.foreground == after_first.foreground && map.background == after_first.background && map.heightmap == after_first.heightmap);
        journal.Undo(0);
        CHECK(map.foreground == before.foreground && map.background == before.background && map.heightmap == before.heightmap);
        CHECK(journal.writes.empty());
    }

    void CheckGrow()
    {
        // A swap writing above and left of the layers (as room 244's, rows above its map's top) and
        // right of and below the heightmap
        const RoomMap before = MakeMap(5, 6, 4, 4, 3, 3);
        RoomMap map = before;
        const std::vector<RoomTileSwap> swaps{MakeSwap(RoomTileSwap::Mode::FLOOR, {5, 6, 2, 3, 2, 1}, {12, 12, 15, 16, 1, 1})};
        GrowMapForTileSwaps(map, swaps);
        CHECK_EQ(map.left, 2);
        CHECK_EQ(map.top, 3);
        CHECK_EQ(map.width, 7);
        CHECK_EQ(map.height, 7);
        CHECK_EQ(map.heightmap_width, 4);
        CHECK_EQ(map.heightmap_height, 5);
        for (int y = 6; y < 10; ++y)
        {
            for (int x = 5; x < 9; ++x)
            {
                CHECK_EQ(Fg(map, x, y), Fg(before, x, y));
                CHECK_EQ(Bg(map, x, y), Bg(before, x, y));
            }
        }
        CHECK_EQ(Fg(map, 2, 3), 0);
        CHECK_EQ(Bg(map, 8, 3), 0);
        for (int y = 12; y < 15; ++y)
        {
            for (int x = 12; x < 15; ++x)
            {
                CHECK_EQ(map.GetHeightmapCell(x, y), before.GetHeightmapCell(x, y));
            }
        }
        CHECK_EQ(map.heightmap[static_cast<std::size_t>(4 * 4 + 3)], RoomMap::OUTSIDE_HEIGHTMAP);
        // Then the swap writes there
        ApplyTileSwap(map, swaps[0]);
        CHECK_EQ(Fg(map, 2, 3), Fg(before, 5, 6));
        CHECK_EQ(Bg(map, 3, 3), Bg(before, 6, 6));
        CHECK_EQ(map.GetHeightmapCell(15, 16), before.GetHeightmapCell(12, 12));
        // A map already big enough stays as it is
        RoomMap same = before;
        GrowMapForTileSwaps(same, {MakeSwap(RoomTileSwap::Mode::FLOOR, {5, 6, 7, 8, 2, 2}, {12, 12, 13, 13, 2, 2})});
        CHECK(same.foreground == before.foreground && same.width == before.width && same.heightmap == before.heightmap);
        // A heightmap cell before (12, 12) is refused
        bool refused = false;
        try
        {
            RoomMap bad = before;
            GrowMapForTileSwaps(bad, {MakeSwap(RoomTileSwap::Mode::FLOOR, {5, 6, 5, 6, 1, 1}, {12, 12, 11, 12, 1, 1})});
        }
        catch (const std::runtime_error&)
        {
            refused = true;
        }
        CHECK(refused);
    }

    // CheckRoomGfxFlags' order: each swap writes cell (2, 2) from its own source cell (trigger, 0)
    void CheckRoomLoad()
    {
        RoomGraphics room;
        room.map = MakeMap(0, 0, 12, 12);
        for (uint8_t trigger = 0; trigger < 5; ++trigger)
        {
            room.tile_swaps.push_back(MakeSwap(RoomTileSwap::Mode::FLOOR, {trigger, 0, 2, 2, 1, 1}, NO_HEIGHTMAP, trigger));
        }
        // A second swap with trigger 1, which LoadTileSwap never finds
        room.tile_swaps.push_back(MakeSwap(RoomTileSwap::Mode::FLOOR, {9, 9, 2, 2, 1, 1}, NO_HEIGHTMAP, 1));
        CHECK(FindTileSwap(room.tile_swaps, 1) == &room.tile_swaps[1]);
        CHECK(FindTileSwap(room.tile_swaps, 7) == nullptr);
        constexpr uint16_t FLAG_A = 5, FLAG_B = 6, TREE = 10, GATE = 20;
        room.tile_swap_flags.normal = {{std::nullopt, 0}, {FLAG_A, 1}};
        room.tile_swap_flags.locked_doors = {{FLAG_B, 2}};
        room.tile_swap_flags.tree_warp = RoomTileSwapFlags::TreeWarp{TREE, GATE, 3};
        const RoomMap before = room.map;
        // The flags set, and the swap that last wrote (2, 2): its source's word
        const auto load = [&](const std::set<uint16_t>& flags)
        {
            RoomGraphics loaded = room;
            ApplyRoomLoadTileSwaps(loaded, [&flags](uint16_t flag) { return flags.count(flag) != 0; });
            for (int trigger = 0; trigger < 5; ++trigger)
            {
                if (Fg(loaded.map, 2, 2) == Fg(before, trigger, 0))
                {
                    return trigger;
                }
            }
            return -1;
        };
        CHECK_EQ(load({}), 0);                            // Always
        CHECK_EQ(load({FLAG_A}), 1);                      // Then RoomGfxSwapFlags' next
        CHECK_EQ(load({FLAG_A, FLAG_B}), 2);              // Then LockedDoorGfxSwapFlags'
        CHECK_EQ(load({FLAG_B, GATE, TREE, TREE + 1}), 3); // Then the tree warp's
        CHECK_EQ(load({FLAG_B, GATE, TREE}), 2);          // Both of the tree's flags
        CHECK_EQ(load({FLAG_B, TREE, TREE + 1}), 2);      // And its gate
    }
}

int main()
{
    CheckModes();
    CheckOverlaps();
    CheckPadding();
    CheckAgainstModel();
    CheckJournal();
    CheckGrow();
    CheckRoomLoad();
    std::printf("tile_swaps_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
