#ifndef _PLAYER_ANIMATION_H_
#define _PLAYER_ANIMATION_H_

#include "EntityPlacement.h"
#include "SpriteGraphics.h"

#include <cstddef>
#include <cstdint>
#include <optional>

// Which of a sprite's frames to show, as the game picks them
struct SpritePose
{
    std::size_t animation = 0; // Into SpriteSheet::animations (the game's AnimationIndex / 4)
    std::size_t frame = 0;     // Into that animation (AnimationFrame / 4)
    bool hflip = false;        // Mirrored about the anchor (TileSource's TS_HFLIP)
};

// The player's animation, stepped once a frame after they've moved, as the game does
// (UpdatePlayerSpriteFrame, playeranim.asm). For now only standing, walking, jumping, falling and
// climbing.
class PlayerAnimation
{
public:
    // What the player did this frame: the game's Player_Action bits (actions.inc). Only walking,
    // jumping, falling and climbing are used for now.
    static constexpr uint16_t WALK_NE = 1 << 0;
    static constexpr uint16_t WALK_SW = 1 << 1;
    static constexpr uint16_t WALK_NW = 1 << 2;
    static constexpr uint16_t WALK_SE = 1 << 3;
    static constexpr uint16_t WALK_MASK = 0x000F;
    static constexpr uint16_t FALL = 1 << 4; // Came down this frame, if only to land
    static constexpr uint16_t JUMP = 1 << 5; // Went up this frame
    // On a ladder (ACT_CLIMB): unlike the others, it lasts from frame to frame, until they let go
    static constexpr uint16_t CLIMB = 1 << 12;
    // The walk bit for a step towards facing
    static uint16_t GetWalkAction(Facing facing);

    // Standing, facing this way, as on arriving in a room
    void Reset(Facing facing);
    // One frame (1/60s): action is what the player did (0 if nothing), speed the game's walking
    // speed (g_PlayerSpeed), facing the way they face afterwards
    void OnTick(uint16_t action, int speed, Facing facing);
    const SpritePose& GetPose() const;
    // The action given at the last frame (0 after Reset)
    uint16_t GetPreviousAction() const;
    // A climb starts, from the first step up a ladder: the climbing animation's frames start
    // afresh (_neLadder and _nwLadder, playermovement.asm)
    void StartClimb();
    // A step up the ladder (each frame of climbing, before OnTick): the next frame of the climb
    void ClimbStep();

private:
    void Stand(Facing facing);
    void Climb(Facing facing);

    uint16_t previous_action = 0; // Player_PrevAction
    uint8_t phase = 0;            // AnimPhase: counts up by the speed while walking in one direction,
                                  // or by 1 a step up a ladder
    uint8_t frame = 0;            // AnimationFrame / 4: the walk cycle's frame (0-7), or the jump's,
                                  // or the climb's
    SpritePose pose;
};

// A frame of a sprite sheet chosen for a pose: its index into SpriteSheet::frames, and whether
// it's the one the game would show
struct SheetFrame
{
    std::size_t index = 0;
    bool exact = true;
};
// The frame of sheet to show for pose. The game assumes every frame it asks for is there
// (LoadSpriteFrame doesn't check, spriterender.asm), so for a sheet without it (an edited assets
// archive) this picks the nearest it has: the same frame of a shorter animation (counting round
// it), or else the first frame of the standing animation facing the same way (the game's
// animations come in pairs, facing away then towards the camera), or else of either standing
// animation. Nothing if the sheet hasn't even that.
std::optional<SheetFrame> ChooseSheetFrame(const SpriteSheet& sheet, const SpritePose& pose);

#endif // _PLAYER_ANIMATION_H_
