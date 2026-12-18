#ifndef _TILE_ANIMATOR_H_
#define _TILE_ANIMATOR_H_

#include "RoomGraphics.h"

#include <vector>

// Which frame each of a room's tile animations shows, as the game steps them (LoadAnimTiles and
// UpdateAnimTiles, animtilesets.asm). Ticked once a game frame. Nothing here draws: the room view
// shows the frames it's given (RoomView::SetTileFrames).
class TileAnimator
{
public:
    // The room's animations, each on frame 0, as a room load sets them (LoadAnimTiles). (A room
    // whose animations the game runs with another frame count, as aboard the ship docked at
    // Mercator, has that count in its animations already: see assets_format.md, "Room effects".)
    void Reset(const RoomGraphics& room);
    // A game frame (UpdateAnimTiles): each animation that has waited its delay moves to its next
    // frame, back to the first after the last. Whether any shows another frame now.
    bool OnTick();
    // The frame each of the room's animations shows, in RoomGraphics::animations' order
    const std::vector<int>& GetFrames() const;

private:
    struct Slot
    {
        int delay = 1;
        int frame_count = 1;
        int tick = 0; // Frames waited on this frame
    };
    std::vector<Slot> slots;
    std::vector<int> frames;
};

#endif // _TILE_ANIMATOR_H_
