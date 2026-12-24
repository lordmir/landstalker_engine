#ifndef _TILE_SWAPS_H_
#define _TILE_SWAPS_H_

#include "RoomGraphics.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

// The game's tile swaps (mapflagchanges.asm, "MFC" below; DoTileSwap in spriterender.asm, "SR"):
// copies of a rectangle of the room's map layers and of its heightmap onto other cells of them, as
// the room loads (CheckRoomGfxFlags) and when a behaviour script says (TriggerTileSwap). The game
// copies within its 74x74 map buffers (g_ForegroundBlocks, g_BackgroundBlocks, g_HeightMap); here
// the buffers are the room's RoomMap, whose cells are the same map space. Cells outside it read as
// the game's buffers hold them there: block 0 in the layers (ExtractMap pads the map with 0), and
// RoomMap::OUTSIDE_HEIGHTMAP in the heightmap (the buffer is filled with $4000 before the room's is
// unpacked). The room's map is grown as it loads to hold every cell its swaps write
// (GrowMapForTileSwaps), so no write is lost. DoTileSwap also saves the count of the queue of block
// copies the HBlank sends to the screen, and in all but the JP release and the beta zeroes it, while
// it queues the swap's blocks (FIX_TS_GLITCH, SR:1096-1119): without that, an HBlank landing in the
// swap while copies were queued leaves the count and the buffer out of step, so stray blocks show
// (docs/assets_format.md, rooms/tile_swaps.yaml). Whether it lands there is a matter of the 68000's
// cycles, which the engine doesn't count, and it draws the map as it is, with no such queue: so
// that value (AssetSource::GetTileSwapsClearPendingBlockCopies) changes nothing here.

// The cells swaps wrote, each with the word it held before, so that they can be undone (a behaviour
// script's tick that is undone: EntityBehaviours' LOOP_VISITS)
struct TileSwapJournal
{
    struct Write
    {
        std::vector<uint16_t>* cells = nullptr;
        std::size_t index = 0;
        uint16_t before = 0;
    };
    std::vector<Write> writes;
    // Puts back every cell written since the journal held size writes, the last first
    void Undo(std::size_t size);
};

// The room's swap for trigger (LoadTileSwap, MFC:130-151: the first of the room's entries with it),
// or nullptr: the game then hangs (it beeps SND_NigelDropObj2 for ever)
const RoomTileSwap* FindTileSwap(const std::vector<RoomTileSwap>& swaps, uint8_t trigger);

// The swap's copies on map: the heightmap's (HMTileSwap, MFC:115-124, and SwapHMTiles, MFC:227-240:
// rows of cells, top to bottom, each left to right) and the layers' (MapTileSwap, MFC:100-113, and
// DoMapTileSwap, MFC:162-215, by the swap's mode: see RoomTileSwap::Mode), each cell read as the
// copies before it left it, in the game's order: a copy whose source and destination overlap reads
// what it has already written. (DoTileSwap does the heightmap's first, CheckRoomGfxFlags'
// ApplyTileSwap the layers': they are different buffers, so the order between them doesn't
// matter.) journal, if given, records every cell written.
void ApplyTileSwap(RoomMap& map, const RoomTileSwap& swap, TileSwapJournal* journal = nullptr);

// Each cell the swap copies in the map's layers, as ApplyTileSwap copies them (DoMapTileSwap's
// modes: see RoomTileSwap::Mode), in the game's order: visit(foreground, to x, to y, from x, from y),
// cells of map space (foreground: the foreground layer's cell, else the background's)
void ForEachTileSwapLayerCell(const RoomTileSwap& swap,
    const std::function<void(bool foreground, int to_x, int to_y, int from_x, int from_y)>& visit);
// Each cell the swap copies in the heightmap, likewise: visit(to x, to y, from x, from y), map space
void ForEachTileSwapHeightmapCell(const RoomTileSwap& swap,
    const std::function<void(int to_x, int to_y, int from_x, int from_y)>& visit);

// The swaps the room's flags apply as it loads (CheckRoomGfxFlags, MFC:10-90), in the game's order:
// RoomGfxSwapFlags' entries, then LockedDoorGfxSwapFlags', each whose flag is set (or that has none),
// then the tree warp's if its gate flag and both its flags are set. is_set: whether a flag of the
// game's state is set. Each names one of the room's swaps (AssetSource checks it as it loads the
// room).
void ApplyRoomLoadTileSwaps(RoomGraphics& room, const std::function<bool(uint16_t flag)>& is_set);

// Grows map, as a room loads, so that it holds every cell of the layers and the heightmap that swaps
// write: the layers' new cells block 0, the heightmap's RoomMap::OUTSIDE_HEIGHTMAP, as the game's
// buffers hold them there. Throws std::runtime_error for a heightmap cell written left of or above
// the heightmap's first cell (RoomMap::HEIGHTMAP_OFFSET), which a RoomMap can't hold: no release's
// swap writes one.
void GrowMapForTileSwaps(RoomMap& map, const std::vector<RoomTileSwap>& swaps);

#endif // _TILE_SWAPS_H_
