#ifndef _VIEW_MASKS_SHOWN_MODEL_H_
#define _VIEW_MASKS_SHOWN_MODEL_H_

// What the original game can show of a room's map, per pixel of its layer images (RoomLayers.h):
// the model view_masks_check holds the rooms' view masks (rooms/view_masks.yaml) to, which no
// masked block's drawn pixel may be in. Test-only: the engine draws what the masks say, and doesn't
// work this out. (It was the engine's TileSwapMask, which found the masks itself.)
//
// - The original's reach: where the player can stand. The heightmap cells reachable from the
//   room's warps (its own and, for a story variant, its original room's: RoomGraphics::warps) and
//   from its entities' cells, through passable cells (no 0x4000 bit) four ways round, whatever
//   their heights; a cell is passable if it is now, or if any swap of the room can make it so
//   (copied onto it, over and over). Where none of those is a cell the player can stand on (a room
//   with neither warp nor entity, or one whose entities stand on and among impassable cells:
//   Room143, the intro's giant bird, which a script puts the player in, CSA_0112), every passable
//   cell counts. At any position within a reached cell (any sub-position) and any height from the
//   room's lowest (the lower of room_z_begin and the lowest reached floor) to its highest (the
//   higher of room_z_end and the highest reached floor plus a jump's rise).
// - Round each such position's anchor (GetEntityAnchor): the game's 320 pixels across, centred on
//   the anchor as its camera keeps the player, and the lines over and under the anchor the game
//   shows its map on (GameView): one pixel more each way for the game's scroll rounding, and in a
//   tree-warp room as far again to each side as the warp's waves draw.
// Not taken in: what the original shows for a moment in effects the engine doesn't draw (the stone
// warrior's and Gola's ScreenShake, up to 9 lines more under the map; the Spell Book's ripple, 11
// pixels to each side, though only in a room without tile swaps, Room736).

#include "EntityPlacement.h"
#include "RoomGraphics.h"
#include "SpriteCollision.h"

#include <climits>
#include <cstdint>
#include <vector>

namespace ViewMaskModel {

// The view round the player the original shows its map in
struct OriginalView
{
    int width = 0;      // In pixels, centred on the player's anchor
    int wave_reach = 0; // How far beyond each side the tree warp's waves draw (FindWaveReach)
    int jump_rise = 0;  // How high over the floor a jump lifts the player (FindJumpRise)
    int map_above = 0;  // How far over and under the anchor the original shows its map
    int map_below = 0;
};

// The game's: 320 across; its map on lines 24-183 of its screen, as InitHUD (screeninit.asm) puts
// the window plane, the status bar, over lines 0-23 (VDPRegs' $9203: 3 rows of 8 lines), and the
// HBlank interrupt ($8AB8) turns the display off from line 184 to the frame's end
// (HandleHBlankInterrupt, interrupts.asm), part of that line showing or all of it as its timing
// goes; the anchor on line 104 (ProjectSpriteToScreen, spriterender.asm: ((X - Z) + (Y - Z) -
// (camera X + camera Y)) / 2 + $E8 in the VDP's coordinates, $80 above the screen's); and the Gaia
// Sword's quake, in any room, scrolling the map 4 lines up every other frame (QuakeScreenShake,
// combat.asm: InitQuakeDebris' d4), showing as many more under it
OriginalView GameView(int wave_reach, int jump_rise);
// The most the engine's tree warp (VisualEffect's TREE_OUT and TREE_IN) shifts a line of the screen
// by, either way, over all of either effect's frames
int FindWaveReach();
// How high over the floor a jump's rise lifts the player: the sum of its steps
int FindJumpRise(const CollisionRules& rules);
constexpr int GAME_WIDTH = 320;
constexpr int GAME_MAP_FIRST_LINE = 24;
constexpr int GAME_MAP_END_LINE = 185; // Past the last (184, in part)
constexpr int GAME_ANCHOR_LINE = 104;
constexpr int QUAKE_SHAKE_LINES = 4;

// What a heightmap cell can be: passable, and on which floors
struct Footing
{
    bool passable = false;
    int lowest = INT_MAX;
    int highest = INT_MIN;

    // Add what other can be; true if that changed this
    bool Add(const Footing& other);
};

struct MapCell
{
    int x; // Map space
    int y;
};

// Each heightmap cell as it is, or as any of the swaps can leave it (each copying what the cell it
// reads can be, repeated until nothing more can be added)
std::vector<Footing> FindFootings(const RoomMap& map, const std::vector<RoomTileSwap>& swaps);
// Where the player can stand (above): cells of map space, each once
std::vector<MapCell> FindReach(const RoomGraphics& room, const std::vector<Footing>& footings);
// Per pixel of the layer images (width x height): 1 where the original can show the room (above
// and below: how far the window reaches over and under the anchor)
std::vector<uint8_t> FindShown(const RoomGraphics& room, const OriginalView& view, const std::vector<Footing>& footings,
                               const std::vector<MapCell>& reach, int width, int height, int above, int below);
// All of it: FindShown over the room's layer images (GetRoomPixelWidth, GetRoomPixelHeight), or
// every pixel 1 where the player can stand nowhere (the reach is empty)
std::vector<uint8_t> FindShownPixels(const RoomGraphics& room, const OriginalView& view);

} // namespace ViewMaskModel

#endif // _VIEW_MASKS_SHOWN_MODEL_H_
