#ifndef _SPRITE_GRAPHICS_H_
#define _SPRITE_GRAPHICS_H_

#include <cstdint>
#include <vector>

// A sprite's frames, as liblandstalker's SpriteData::MakeSpriteSheet lays them out: every frame in
// a cell of the same size, drawn so the sprite's position - its anchor, the point on the floor it
// stands on - is at the same place (origin) in every cell. A frame drawn with its cell's top-left
// at (x - origin_x, y - origin_y) puts the sprite's anchor at (x, y). Mirrored, cell column u goes
// to x + origin_x - 1 - u (it mirrors about the anchor, as the game's sprite flip does).
struct SpriteSheet
{
    int frame_width = 0;
    int frame_height = 0;
    int origin_x = 0;
    int origin_y = 0;
    // One colour index (0-15, 0 transparent) per pixel of each frame, row-major
    std::vector<std::vector<uint8_t>> frames;
    // Each animation's frames, as indices into frames, in the game's animation order
    std::vector<std::vector<uint16_t>> animations;
};

#endif // _SPRITE_GRAPHICS_H_
