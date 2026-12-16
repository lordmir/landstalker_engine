#ifndef _PLAYER_H_
#define _PLAYER_H_

#include "EntityPlacement.h"
#include "PlayerAnimation.h"

#include <cstdint>
#include <optional>

// The joypad, as the game reads it (g_Controller1State)
struct Joypad
{
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    bool a = false;
    bool b = false; // Jump
    bool c = false;
    bool start = false;
};

// The player moving about a room as the game moves them (HandleDirectionalInput and
// ProcessJumpAndFall, playermovement.asm), and animated as it animates them (see PlayerAnimation).
// They walk, jump and fall over the room's heightmap: higher floors stop them, and they slide off
// the corners of what stops them. For now nothing else gets in their way (other sprites, doors,
// ladders, special floors...).
class Player
{
public:
    // What the game keeps about the player's movement, as it keeps it, for tests
    struct State
    {
        uint16_t action = 0;     // What they did in the last frame (Player_Action, PlayerAnimation's bits)
        int speed = 0;           // Their walking speed in the last frame (g_PlayerSpeed): 1 against a wall
        uint8_t fall_rate = 0;   // FallRate: bits 0-4 how long they've been falling, bit 7 rising
        uint8_t jump_rate = 0;   // JumpRate: bits 0-4 how far into the jump's rise
        bool jump_latch = false; // g_JumpButtonLatch: B has jumped, and hasn't been let go since
        bool jumped = false;     // A jump began in the last frame (where the game plays a sound)
        bool landed = false;     // The last frame was the first on the floor after a fall (likewise)
    };

    // Stand the player in a room (see FindPlayerStart)
    void Enter(const RoomGraphics& room);
    // Stand them at position instead, which should be over the floor
    void Enter(const RoomGraphics& room, const EntityPosition& position);
    void Leave();
    bool IsInRoom() const;

    // One frame (1/60s) of the game's movement for the joypad's buttons, then of their animation
    void OnTick(const Joypad& pad);

    const EntityPosition& GetPosition() const;
    // Where to draw them, and whether over all the map's tiles (see GetEntityAnchor and
    // IsSpriteHighPriority)
    PixelPosition GetAnchor() const;
    bool IsHighPriority() const;
    // Which of their sprite's frames to show
    const SpritePose& GetPose() const;
    const State& GetState() const;

    // The game's walking speed, in sixteenths of a cell per frame (g_PlayerSpeed)
    static constexpr int WALK_SPEED = 2;

private:
    // Which way the player walks for these directions, if at all
    std::optional<Facing> GetWalkDirection(const Joypad& pad) const;
    // A step of speed towards direction, unless the heightmap stops it (HandleUpRight etc.)
    void Walk(Facing direction, int speed);
    // Gravity, then a jump's rise (ProcessJumpAndFall)
    void JumpAndFall(const Joypad& pad);
    // How far the player falls this frame (ProcessGravity, gravity.asm)
    int Fall();
    // The highest floor under the player that isn't above z (GetHighestFloorUnder, gravity.asm)
    int GetFloorUnder(int z) const;

    std::optional<RoomMap> map;
    int min_z = 0; // The room's lowest floor, where gravity stops
    EntityPosition position;
    State state;
    PlayerAnimation animation;
};

#endif // _PLAYER_H_
