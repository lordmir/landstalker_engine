// view_masks_model_test: view_masks_check's model of what the original can show (ShownModel.h) and
// its check of a room's view masks (ViewMaskCheck.h), on hand-made rooms. Needs no ROM or archive.
//
// - The model against a brute-force sweep of every position the player can stand at (every reached
//   cell, sub-position and height), the original's view round each: every pixel the sweep shows,
//   the model shows, and the model shows nothing far from them; for the reach from a doorway, from
//   an entity, through a cell a swap makes passable, every passable cell in a room the player is put
//   in on impassable cells, the jump's rise and the tree warp's waves.
// - The check: a mask over the stash passes (nothing left of it), one over the floor fails, one over
//   part of the stash passes and says what of the stash is left, and an animated masked block counts
//   whole; the blocks left beside a mask are counted (the rest of a stash no swap copies).
// - The view's parts from the engine: the tree warp's waves (their reach, from VisualEffect) and the
//   jump's rise.
#include "Check.h"
#include "EntityPlacement.h"
#include "RoomLayers.h"
#include "ShownModel.h"
#include "ViewMaskCheck.h"

#include <algorithm>
#include <cstdio>
#include <deque>
#include <string>
#include <utility>
#include <vector>

using namespace ViewMaskModel;

namespace
{
    constexpr uint16_t IMPASSABLE = 0x4000;
    constexpr int SUBCELLS = 16;
    constexpr int JUMP_RISE = 28;
    constexpr int WAVE_REACH = 24;

    std::vector<uint8_t> Solid(uint8_t colour)
    {
        return std::vector<uint8_t>(64, colour);
    }

    constexpr uint16_t FLOOR_BLOCK = 1;
    constexpr uint16_t STASH_BLOCK = 2;
    constexpr uint16_t ANIMATED_BLOCK = 3;
    constexpr int ANIMATED_TILE = 3;

    // A 48x16 map at (12, 12), the heightmap over the same cells, all impassable but a 6x6 floor at
    // its top-left corner (map cells 12-17), whose first cell is a doorway. The stash: map cells
    // (52-53, 14-15) in both layers, copied by swap 0 (a FLOOR copy) onto (14-15, 14-15) of the
    // floor; beside it, (54, 14)'s foreground is the rest of the stash, which no swap copies.
    RoomGraphics MakeRoom()
    {
        RoomGraphics room;
        room.info.min_level = 0;
        room.info.max_level = 2;
        RoomMap& map = room.map;
        map.left = 12;
        map.top = 12;
        map.width = 48;
        map.height = 16;
        map.foreground.assign(static_cast<std::size_t>(map.width) * map.height, 0);
        map.background = map.foreground;
        map.heightmap_width = 48;
        map.heightmap_height = 16;
        map.heightmap.assign(static_cast<std::size_t>(map.heightmap_width) * map.heightmap_height, IMPASSABLE);
        const auto at = [&map](int x, int y) { return static_cast<std::size_t>(y - map.top) * map.width + (x - map.left); };
        for (int y = 12; y < 18; ++y)
        {
            for (int x = 12; x < 18; ++x)
            {
                map.heightmap[at(x, y)] = 0x0000;
                map.foreground[at(x, y)] = FLOOR_BLOCK;
            }
        }
        for (int y = 14; y <= 15; ++y)
        {
            for (int x = 52; x <= 53; ++x)
            {
                map.foreground[at(x, y)] = STASH_BLOCK;
                map.background[at(x, y)] = STASH_BLOCK;
            }
        }
        map.foreground[at(54, 14)] = STASH_BLOCK;
        room.tileset.width = room.tileset.height = 8;
        room.tileset.bpp = 4;
        room.tileset.tiles = {Solid(0), Solid(1), Solid(2), Solid(0)};
        RoomBlock floor, stash, animated;
        floor.tiles = {1, 1, 1, 1};
        stash.tiles = {2, 2, 2, 2};
        animated.tiles = {ANIMATED_TILE, ANIMATED_TILE, ANIMATED_TILE, ANIMATED_TILE};
        room.blocks = {RoomBlock{}, floor, stash, animated};
        RoomTileAnimation animation;
        animation.first_tile = ANIMATED_TILE;
        animation.tile_count = 1;
        room.animations = {animation};
        RoomWarp door;
        door.x = 12;
        door.y = 12;
        room.warps = {door};
        RoomTileSwap swap;
        swap.trigger = 0;
        swap.map = {52, 14, 14, 14, 2, 2};
        swap.heightmap = {14, 14, 14, 14, 1, 1}; // Onto itself
        room.tile_swaps = {swap};
        return room;
    }

    // Where the player can stand, worked out on its own: flood from the warps and entities through
    // cells passable now or after any swap (a copy of a copy too), or every passable cell if that
    // reaches none; and the heights (z) they can be at
    std::vector<std::pair<int, int>> Reach(const RoomGraphics& room, int jump_rise, int& low, int& high)
    {
        const RoomMap& map = room.map;
        const int w = map.heightmap_width;
        const int h = map.heightmap_height;
        std::vector<std::vector<uint16_t>> words(static_cast<std::size_t>(w) * h);
        for (std::size_t i = 0; i < words.size(); ++i)
        {
            words[i] = {map.heightmap[i]};
        }
        const auto at = [&](int x, int y) -> std::vector<uint16_t>*
        {
            const int hx = x - RoomMap::HEIGHTMAP_OFFSET;
            const int hy = y - RoomMap::HEIGHTMAP_OFFSET;
            return hx < 0 || hy < 0 || hx >= w || hy >= h ? nullptr : &words[static_cast<std::size_t>(hy) * w + hx];
        };
        for (bool more = true; more;)
        {
            more = false;
            for (const RoomTileSwap& swap : room.tile_swaps)
            {
                for (int r = 0; r < swap.heightmap.height; ++r)
                {
                    for (int i = 0; i < swap.heightmap.width; ++i)
                    {
                        auto* to = at(swap.heightmap.dst_x + i, swap.heightmap.dst_y + r);
                        const auto* from = at(swap.heightmap.src_x + i, swap.heightmap.src_y + r);
                        if (!to || !from)
                        {
                            continue;
                        }
                        for (const uint16_t word : std::vector<uint16_t>(*from))
                        {
                            if (std::find(to->begin(), to->end(), word) == to->end())
                            {
                                to->push_back(word);
                                more = true;
                            }
                        }
                    }
                }
            }
        }
        const auto passable = [&](int x, int y)
        {
            const auto* cell = at(x, y);
            return cell && std::any_of(cell->begin(), cell->end(), [](uint16_t word) { return (word & IMPASSABLE) == 0; });
        };
        std::vector<std::pair<int, int>> out;
        std::vector<uint8_t> seen(words.size(), 0);
        std::deque<std::pair<int, int>> queue;
        const auto visit = [&](int x, int y, bool seed)
        {
            const int hx = x - RoomMap::HEIGHTMAP_OFFSET;
            const int hy = y - RoomMap::HEIGHTMAP_OFFSET;
            const bool inside = hx >= 0 && hy >= 0 && hx < w && hy < h;
            if ((inside && seen[static_cast<std::size_t>(hy) * w + hx]) || (!seed && !passable(x, y)))
            {
                return;
            }
            if (inside)
            {
                seen[static_cast<std::size_t>(hy) * w + hx] = 1;
                queue.push_back({x, y});
            }
            if (std::find(out.begin(), out.end(), std::make_pair(x, y)) == out.end())
            {
                out.push_back({x, y});
            }
        };
        for (const RoomWarp& warp : room.warps)
        {
            visit(warp.x, warp.y, true);
        }
        for (const RoomEntity& entity : room.entities)
        {
            visit(entity.position.x, entity.position.y, true);
        }
        while (!queue.empty())
        {
            const auto [x, y] = queue.front();
            queue.pop_front();
            visit(x + 1, y, false);
            visit(x - 1, y, false);
            visit(x, y + 1, false);
            visit(x, y - 1, false);
        }
        if (std::none_of(out.begin(), out.end(), [&](const std::pair<int, int>& cell) { return passable(cell.first, cell.second); }))
        {
            for (int y = 0; y < h; ++y)
            {
                for (int x = 0; x < w; ++x)
                {
                    visit(x + RoomMap::HEIGHTMAP_OFFSET, y + RoomMap::HEIGHTMAP_OFFSET, false);
                }
            }
        }
        low = room.info.min_level * 16;
        high = room.info.max_level * 16;
        for (const auto& [x, y] : out)
        {
            if (const auto* cell = at(x, y))
            {
                for (const uint16_t word : *cell)
                {
                    if ((word & IMPASSABLE) == 0 || word == (*cell)[0])
                    {
                        low = std::min(low, RoomMap::GetCellHeight(word) * 16);
                        high = std::max(high, RoomMap::GetCellHeight(word) * 16 + jump_rise);
                    }
                }
            }
        }
        return out;
    }

    // Every pixel the original's view shows from every position the player can stand at: every
    // reached cell, sub-position and height (the views of one sub-position over the heights run
    // together into one), the game's width round the anchor and its map lines over and under it
    std::vector<uint8_t> ShownByEveryPosition(const RoomGraphics& room, const OriginalView& view, int width, int height)
    {
        int low = 0, high = 0;
        const auto reach = Reach(room, view.jump_rise, low, high);
        std::vector<uint8_t> shown(static_cast<std::size_t>(width) * height, 0);
        for (const auto& [x, y] : reach)
        {
            for (int sub = 0; sub < SUBCELLS * SUBCELLS; ++sub)
            {
                EntityPosition position;
                position.x = x;
                position.y = y;
                position.sub_x = sub % SUBCELLS;
                position.sub_y = sub / SUBCELLS;
                position.z = high;
                const PixelPosition top = GetEntityAnchor(room.map, position);
                position.z = low;
                const PixelPosition bottom = GetEntityAnchor(room.map, position);
                const int x0 = std::clamp(top.x - view.width / 2, 0, width);
                const int x1 = std::clamp(top.x + view.width / 2, 0, width);
                for (int py = std::max(top.y - view.map_above, 0); py < std::min(bottom.y + view.map_below, height); ++py)
                {
                    std::fill(shown.begin() + static_cast<std::ptrdiff_t>(py) * width + x0,
                              shown.begin() + static_cast<std::ptrdiff_t>(py) * width + std::max(x0, x1), 1);
                }
            }
        }
        return shown;
    }

    // The model against the sweep: everything the sweep shows, and nothing farther than a cell's
    // sub-positions, the rounding pixel and the waves from what it shows
    void CheckAgainstSweep(const RoomGraphics& room, const OriginalView& view, const std::string& what)
    {
        const int width = GetRoomPixelWidth(room.map);
        const int height = GetRoomPixelHeight(room.map);
        const std::vector<uint8_t> model = FindShownPixels(room, view);
        const std::vector<uint8_t> sweep = ShownByEveryPosition(room, view, width, height);
        CHECK_MSG(model.size() == sweep.size(), what + ": the room's size");
        if (model.size() != sweep.size())
        {
            return;
        }
        const int slack = SUBCELLS + 1 + view.wave_reach;
        // Distances to the sweep's nearest shown pixel along rows, then columns (a box: Chebyshev)
        std::vector<int> near(sweep.size(), 1 << 20);
        for (int y = 0; y < height; ++y)
        {
            int last = -(1 << 20);
            for (int x = 0; x < width; ++x)
            {
                last = sweep[static_cast<std::size_t>(y) * width + x] ? x : last;
                near[static_cast<std::size_t>(y) * width + x] = x - last;
            }
            last = 1 << 20;
            for (int x = width - 1; x >= 0; --x)
            {
                last = sweep[static_cast<std::size_t>(y) * width + x] ? x : last;
                auto& d = near[static_cast<std::size_t>(y) * width + x];
                d = std::min(d, last - x);
            }
        }
        long missed = 0, far = 0, shown = 0;
        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                const std::size_t p = static_cast<std::size_t>(y) * width + x;
                missed += sweep[p] && !model[p];
                shown += sweep[p] != 0;
                if (model[p] && !sweep[p])
                {
                    bool close = false;
                    for (int dy = -slack; dy <= slack && !close; ++dy)
                    {
                        const int yy = y + dy;
                        close = yy >= 0 && yy < height && near[static_cast<std::size_t>(yy) * width + x] <= slack;
                    }
                    far += !close;
                }
            }
        }
        CHECK_MSG(shown > 0, what + ": the sweep shows something");
        CHECK_MSG(missed == 0, what + ": " + std::to_string(missed) + " pixels the sweep shows the model doesn't");
        CHECK_MSG(far == 0, what + ": " + std::to_string(far) + " pixels the model shows far from the sweep's");
    }

    void SetBlock(RoomGraphics& room, bool foreground, int x, int y, uint16_t block)
    {
        (foreground ? room.map.foreground : room.map.background)[static_cast<std::size_t>(y - room.map.top) * room.map.width + (x - room.map.left)] = block;
    }

    void CheckModel()
    {
        const OriginalView plain = GameView(0, 0);
        CHECK_EQ(plain.width, 320);
        CHECK_EQ(plain.map_above, 80);  // Lines 24-103 over the anchor's 104
        CHECK_EQ(plain.map_below, 85);  // 104-184, and the quake's 4
        const RoomGraphics room = MakeRoom();
        CheckAgainstSweep(room, plain, "from the doorway");
        {
            // The jump above the room's highest level (room_z_end) shows more above
            RoomGraphics low = room;
            low.info.max_level = 0;
            CheckAgainstSweep(low, GameView(0, JUMP_RISE), "with the jump");
            const auto standing = FindShownPixels(low, plain);
            const auto jumping = FindShownPixels(low, GameView(0, JUMP_RISE));
            CHECK_MSG(std::count(jumping.begin(), jumping.end(), 1) > std::count(standing.begin(), standing.end(), 1), "the jump shows more");
        }
        {
            RoomGraphics waves = room;
            waves.info.has_warp_tree = true;
            const auto narrow = FindShownPixels(waves, GameView(0, 0));
            const auto wide = FindShownPixels(waves, GameView(WAVE_REACH, 0));
            CHECK_MSG(std::count(wide.begin(), wide.end(), 1) > std::count(narrow.begin(), narrow.end(), 1), "the waves show more");
            CheckAgainstSweep(waves, GameView(WAVE_REACH, 0), "tree warp");
            // Not in a room without the tree warp
            const auto none = FindShownPixels(room, GameView(WAVE_REACH, 0));
            CHECK_MSG(none == FindShownPixels(room, plain), "the waves only in a tree-warp room");
        }
        {
            // From an entity on a cell of its own, which a swap makes passable from the floor
            RoomGraphics entity = room;
            entity.warps.clear();
            RoomEntity on;
            on.position.x = 13;
            on.position.y = 13;
            entity.entities = {on};
            RoomTileSwap opens;
            opens.trigger = 1;
            opens.map = {14, 14, 14, 14, 1, 1};
            opens.heightmap = {12, 12, 18, 12, 1, 1}; // A floor cell onto (18, 12), beside the floor
            entity.tile_swaps.push_back(opens);
            CheckAgainstSweep(entity, plain, "from an entity, a swap's floor");
            const auto with = FindShownPixels(entity, plain);
            entity.tile_swaps.pop_back();
            const auto without = FindShownPixels(entity, plain);
            CHECK_MSG(std::count(with.begin(), with.end(), 1) > std::count(without.begin(), without.end(), 1), "a swap's floor shows more");
        }
        {
            // Put on impassable cells: every passable cell counts
            RoomGraphics put = room;
            put.warps.clear();
            RoomEntity on;
            on.position.x = 40;
            on.position.y = 20;
            put.entities = {on};
            CheckAgainstSweep(put, plain, "put on impassable cells");
            // Every passable cell, as from the doorway (the floor), and the cell it's put on
            const auto everywhere = FindShownPixels(put, plain);
            const auto from_door = FindShownPixels(room, plain);
            bool all = true;
            for (std::size_t p = 0; p < from_door.size(); ++p)
            {
                all = all && (!from_door[p] || everywhere[p]);
            }
            CHECK_MSG(all, "every passable cell, as from the doorway");
            CHECK_MSG(everywhere != from_door, "and the cell it's put on");
        }
    }

    RoomViewMask Mask(int x, int y, int width, int height, bool foreground, bool background)
    {
        return RoomViewMask{x, y, width, height, foreground, background};
    }

    void CheckMasks()
    {
        const OriginalView view = GameView(0, JUMP_RISE);
        RoomGraphics room = MakeRoom();
        {
            const RoomCheck none = CheckRoom(room, view);
            CHECK_EQ(none.masked_blocks, 0);
            CHECK_EQ(none.violations, 0L);
            CHECK_EQ(none.stash_pixels, 8L * 256);  // Its 4 cells in both layers
            CHECK_EQ(none.stash_pixels_never, 8L * 256);
        }
        {
            // The stash, and the rest of it beside it
            room.view_masks = {Mask(52, 14, 3, 2, true, true)};
            const RoomCheck good = CheckRoom(room, view);
            CHECK_EQ(good.masked_blocks, 9);
            CHECK_EQ(good.masked_pixels, 9L * 256);
            CHECK_EQ(good.violations, 0L);
            CHECK_EQ(good.stash_pixels, 0L);
            CHECK_EQ(good.beside_pixels, 0L);
        }
        {
            // The swap's source alone: the rest of the stash beside it is left, and counted
            room.view_masks = {Mask(52, 14, 2, 2, true, true)};
            const RoomCheck source = CheckRoom(room, view);
            CHECK_EQ(source.masked_blocks, 8);
            CHECK_EQ(source.violations, 0L);
            CHECK_EQ(source.stash_pixels, 0L);
            CHECK_EQ(source.beside_pixels, 256L);
            CHECK_EQ(source.beside_pixels_never, 256L);
        }
        {
            // Over the floor: wrong
            room.view_masks = {Mask(52, 14, 3, 2, true, true), Mask(12, 12, 6, 6, true, false)};
            const RoomCheck bad = CheckRoom(room, view);
            CHECK_EQ(bad.masked_blocks, 9 + 36);
            CHECK_MSG(bad.violations > 0, "a mask over the floor is wrong");
            // In a room with no tile swaps too
            RoomGraphics plain = room;
            plain.tile_swaps.clear();
            CHECK_MSG(CheckRoom(plain, view).violations > 0, "wrong in a room without swaps too");
        }
        {
            // Part of the stash: right, and the rest of it left
            room.view_masks = {Mask(52, 14, 1, 1, false, true)};
            const RoomCheck part = CheckRoom(room, view);
            CHECK_EQ(part.masked_blocks, 1);
            CHECK_EQ(part.violations, 0L);
            CHECK_EQ(part.stash_pixels, 7L * 256);
        }
        {
            // A masked block whose tiles are animated counts whole, though frame 0's are transparent
            RoomGraphics animated = room;
            SetBlock(animated, true, 54, 14, ANIMATED_BLOCK);
            animated.view_masks = {Mask(54, 14, 1, 1, true, false)};
            const RoomCheck check = CheckRoom(animated, view);
            CHECK_EQ(check.masked_blocks, 1);
            CHECK_EQ(check.masked_pixels, 256L);
            // On the floor: wrong, drawn or not in its first frame
            SetBlock(animated, true, 14, 14, ANIMATED_BLOCK);
            animated.view_masks = {Mask(14, 14, 1, 1, true, false)};
            CHECK_MSG(CheckRoom(animated, view).violations > 0, "an animated block over the floor is wrong");
        }
    }

    // The view's parts that come from the engine
    void CheckViewParts()
    {
        // The tree warp's waves: the sine's most, 256, times the most amplitude, 127, shifted down
        // 10 (rounding down: -32 on the left, 31 on the right)
        CHECK_EQ(FindWaveReach(), 32);
        CollisionRules rules;
        rules.rise_steps = {4, 3, 2, 1};
        CHECK_EQ(FindJumpRise(rules), 10);
    }
}

int main()
{
    CheckViewParts();
    CheckModel();
    CheckMasks();
    std::printf("view_masks_model_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
