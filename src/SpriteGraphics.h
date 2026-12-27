#ifndef _SPRITE_GRAPHICS_H_
#define _SPRITE_GRAPHICS_H_

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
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
    // (CB11) Each frame's VDP pieces (sheet.yaml's frame_pieces, liblandstalker's
    // GetSubSpriteCount): the sprite table entries BuildSpritePieces makes for it, at most 8, which
    // RunQuakeEffect's search for free entries counts
    std::vector<uint8_t> pieces;
    static constexpr int MAX_PIECES = 8;

    // The size of whatever is drawn with it, as the game keeps it for each sprite
    // (SpriteDimensionsLookup, looked up by sprite in GetSpriteDims): its hitbox half-size, in
    // sixteenths of a cell along x and y (the game's RotationAndSize & 0x3E; the player's is 8), and
    // its height, 16 per level. sheet.yaml's hitbox gives them as base = size / 8, height = height / 16.
    int size = 8;
    int height = 16;
    // How it animates, as the game packs it (SpriteAnimFlags, looked up by LookupSpriteAnimFlags):
    // sheet.yaml's animation_flags, a bit each
    uint8_t animation_flags = ANIM_ONE_IDLE_FRAME;
    static constexpr uint8_t ANIM_ONE_IDLE_FRAME = 0x01;          // idle_frame_count: 1 (else 2)
    static constexpr uint8_t ANIM_DEDICATED_IDLE_FRAMES = 0x02;   // dedicated_idle_frames
    static constexpr uint8_t ANIM_DEDICATED_JUMP_FRAMES = 0x04;   // dedicated_jump_frames
    static constexpr uint8_t ANIM_TWO_WALK_FRAMES = 0x08;         // walk_frame_count: 2 (else 4)
    static constexpr uint8_t ANIM_NO_ROTATE = 0x10;               // no_rotate: never mirrored (AF_SINGLE_ORIENT)
    static constexpr uint8_t ANIM_DEDICATED_DAMAGE_FRAMES = 0x20; // dedicated_damage_frames
    static constexpr uint8_t ANIM_FULL_ANIMATIONS = 0x40;         // full_animations
};

// The colours a sprite is drawn in. Most sprites have a palette of their own; but some share the
// room's (the game's palette line 0), changing with it (as a room's palette animations and fades
// change it), and some the player's (line 2), likewise.
struct SpritePaletteRef
{
    enum class Source : uint8_t
    {
        ROOM,
        PLAYER,
        OWN, // A palette of its own, named by key
    };
    Source source = Source::OWN;
    int key = 0; // For OWN: whatever the palette was given as

    static constexpr SpritePaletteRef Room() { return {Source::ROOM, 0}; }
    static constexpr SpritePaletteRef Player() { return {Source::PLAYER, 0}; }
    static constexpr SpritePaletteRef Own(int key) { return {Source::OWN, key}; }
    auto operator<=>(const SpritePaletteRef&) const = default;
};

// Which of a sprite's frames to show, as the game picks them
struct SpritePose
{
    std::size_t animation = 0; // Into SpriteSheet::animations (the game's AnimationIndex / 4)
    std::size_t frame = 0;     // Into that animation (AnimationFrame / 4)
    bool hflip = false;        // Mirrored about the anchor (TileSource's TS_HFLIP)
};

// A frame of a sprite sheet chosen for a pose: its index into SpriteSheet::frames, and whether
// it's the one the game would show
struct SheetFrame
{
    std::size_t index = 0;
    bool exact = true;
};
// The frame of sheet to show for pose. The game doesn't check the frame it asks for is there
// (LoadSpriteFrame, spriterender.asm:222-236): past an animation's end it reads on into the frame
// lists after it, which are the sheet's next animations' (each sprite's lists lie one after
// another in its animations' order, SpriteAnimationFrames), so that frame is the game's (exact).
// Past the sheet's last animation (the next sprite's lists), or for a sheet without the frame (an
// edited assets archive), this picks the nearest it has: the same frame of a shorter animation
// (counting round it), or else the first frame of the standing animation facing the same way (the
// game's animations come in pairs, facing away then towards the camera), or else of either
// standing animation (not exact). Nothing if the sheet hasn't even that.
std::optional<SheetFrame> ChooseSheetFrame(const SpriteSheet& sheet, const SpritePose& pose);

#endif // _SPRITE_GRAPHICS_H_
