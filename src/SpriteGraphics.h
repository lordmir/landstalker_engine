#ifndef _SPRITE_GRAPHICS_H_
#define _SPRITE_GRAPHICS_H_

#include "PaletteOps.h"
#include "TileImages.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

struct SpritePose;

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
    // One value per pixel of each frame, row-major. SLOTS: a colour of the palette line it is drawn in:
    // 0 transparent, 1-15 the code's, 64-254 own (each in own); no other value (whatever makes a sheet
    // gives it those alone: the archive's readers check them). RGB: 1 where rgba shows anything, else
    // 0. So in either a pixel is drawn, and covers what is behind it, where its value isn't 0. A frame
    // of a sheet whose pictures can't be shown (picture_error) has no pixels, and nothing is drawn.
    std::vector<std::vector<uint8_t>> frames;
    // Each animation's frames, as indices into frames, in the game's animation order
    std::vector<std::vector<uint16_t>> animations;
    // (CB11) Each frame's VDP pieces (sheet.yaml's frame_pieces, liblandstalker's
    // GetSubSpriteCount): the sprite table entries BuildSpritePieces makes for it, at most 8, which
    // RunQuakeEffect's search for free entries counts
    std::vector<uint8_t> pieces;
    static constexpr int MAX_PIECES = 8;
    // The frames whose tiles are compressed in the game (sheet.yaml's compressed_frames, an index into
    // frames each): a sprite a room's load shows one of keeps its orientation (LoadSpriteTiles' D0 -1:
    // RoomEntities::StopCompressedRotating)
    std::set<uint16_t> compressed_frames;
    // Whether the frame shown for pose (ChooseSheetFrame) is one of them
    bool IsCompressed(const SpritePose& pose) const;

    ImageColours colours = ImageColours::SLOTS;
    std::vector<std::vector<uint32_t>> rgba; // RGB: each frame's pixels, 0xRRGGBBAA
    OwnColours own;                          // SLOTS: the own colours its pixels use, as its PNG gives them (the palettes of
                                             // the line it is drawn in may give others)
    // Whether its frames are drawn in more than the palette line's 16 colours
    bool NeedsRgba() const { return colours == ImageColours::RGB || !own.Empty(); }
    // Why its pictures can't be shown, if they can't: everything else about it is as it should be (its
    // frames' number and pieces, its animations, size and flags, which the game reads), so that a
    // picture that can't be drawn changes nothing but what is seen
    std::string picture_error;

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

// Add images to sheet as its next frames, with their own or true colours. what names them for an error:
// throws std::runtime_error if they are of another size or kind (slots, rgb) than the frames it has, if
// they give a number another own colour, or if they aren't the code's 16 colours with more (bpp over 4).
void AddFrames(SpriteSheet& sheet, const TileImages& images, const std::string& what);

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
// Past the sheet's last animation (the next sprite's lists: see ResolveGlobalPose), or for a sheet
// without the frame (an edited assets archive), this picks the nearest it has: the same frame of a shorter animation
// (counting round it), or else the first frame of the standing animation facing the same way (the
// game's animations come in pairs, facing away then towards the camera), or else of either
// standing animation (not exact). Nothing if the sheet hasn't even that.
std::optional<SheetFrame> ChooseSheetFrame(const SpriteSheet& sheet, const SpritePose& pose);

// A sprite's sheet by its graphic's id, or null if there is none
using SpriteSheetLookup = std::function<std::shared_ptr<const SpriteSheet>(uint8_t graphic)>;

// A pose, and the graphic whose sheet has it
struct GlobalPose
{
    uint8_t graphic = 0;
    SpritePose pose;
};
// The sheet and the pose within it of the frame the game shows for a sprite of this graphic in this
// pose, which may lie past its own sheet's end. LoadSpriteFrame adds AnimationIndex to where the
// graphic's animations start in the table of every graphic's (SpriteAnimations), and AnimationFrame to
// where that animation's frame list starts (SpriteAnimationFrames), and checks neither. In all six
// releases both tables hold the graphics in the order of their ids, each one's animations in order and
// nothing between them (sprite_frames_test checks it against the ROMs), so an index past the end goes
// on into the graphics that follow: a player who faints as Helga's dog, whose sheet has two animations,
// shows the collapse's 17th as a female dwarf's. A pose its own animation has comes back as it is; so
// does one with no sheet or no frame where the tables lead (past the last graphic the game reads data
// that isn't a table: ChooseSheetFrame's stand-in is shown). The flip is the pose's.
GlobalPose ResolveGlobalPose(const SpriteSheetLookup& sheets, uint8_t graphic, const SpritePose& pose);

#endif // _SPRITE_GRAPHICS_H_
