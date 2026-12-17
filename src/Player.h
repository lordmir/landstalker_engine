#ifndef _PLAYER_H_
#define _PLAYER_H_

#include "EntityPlacement.h"
#include "PlayerAnimation.h"
#include "RoomExits.h"

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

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

// What the floor under the player starts at the beginning of a frame: a room change
struct FloorEvent
{
    // Which sort, which decides how it looks and sounds, and how the player arrives (LoadRoom_0's
    // arrival mode, see Player::Arrive)
    enum class Kind
    {
        DOOR,     // A doorway or a room's edge (floor types 1, 4, 6, 9 and $0D): sound $55, fades
        STAIRS,   // Type 5: likewise
        WARP_PAD, // Type 8: ordinary, tree or Nole warp (see RoomSession)
        FALL,     // A pit (type 7, or next to a ladder) into the room below: sound $54, fades
        CLIMB,    // Up a ladder (types $0B and $0C) past the room's top, into the room above: fades
        // Riding a platform past the room's top (type $0F, and a pit or ladder not stood on): as
        // CLIMB. The game has it, but here nothing can be ridden, so it never happens.
        ELEVATOR,
    };
    Kind kind = Kind::DOOR;
    // The door's graphic, if the doorway has one: foreground blocks to clear (cells of
    // RoomMap::foreground), and then a pause of 7 frames, before the fade
    std::optional<std::vector<std::pair<int, int>>> opened_door;
    // Where the doorway leads. If the room's table has no entry for the cell, the game fades out
    // and back in to the same room, the player where they were, so this is the room they're in.
    // For FALL, CLIMB and ELEVATOR, the room's destination for them.
    uint16_t room = 0;
    // The cell to arrive on, for a door, stairs or a warp pad: nothing to stay put. (A fall, climb
    // or ride always keeps the player where they are.)
    std::optional<EntityPosition> arrival;
};

// The player moving about a room as the game moves them (HandleDirectionalInput and
// ProcessJumpAndFall, playermovement.asm), and animated as it animates them (see PlayerAnimation).
// They walk, jump and fall over the room's heightmap: higher floors stop them, and they slide off
// the corners of what stops them, or climb them where there's a ladder. The floors that lead to
// other rooms (doors, stairs, warp pads, pits, and ladders past the room's top: ProcessFloorType,
// floortypes.asm) take them there. For now nothing else gets in their way (other sprites, locked
// doors, other special floors...).
//
// A frame of the game is BeginTick, then EndTick. When BeginTick starts a room change, the game
// does it all (the fades, and loading the room, see Arrive) before the rest of the frame, which
// then runs in the new room: so EndTick waits until then.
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
        bool climbed = false;    // They went up a ladder in the last frame (likewise, every 4th frame)
        // The top of their hitbox (Player_HitBoxZEnd): z + 30 as each room is loaded, worked out
        // within a byte (so 226 or higher wraps round to the bottom of the next 256), then moved up
        // and down with z as they jump, fall and climb. What's left above it, to 0xFFFE, is the
        // room they have to rise into: a climb or a jump's rise can't go past that (see Clearance).
        uint16_t head = 0;
        int floor = 0;           // The floor under them when gravity last looked (Player_FloorHeight)
        // The heightmap word of the cell they're in (Player_GroundHeight), and of the one they
        // came from (g_PrevGroundHeight): what keeps a warp pad they arrive on from sending them
        // straight back. The floor that starts a room change sets it to the cell they're in.
        uint16_t ground = 0;
        uint16_t previous_ground = 0;
        // Buttons held for the player, whatever the joypad says, and for how many more frames,
        // counting this one (g_ControllerPlayback): how a doorway walks them through. 0 and 0 is none.
        uint8_t playback_buttons = 0;
        uint8_t playback_timer = 0;
        bool locked = false;     // The last frame's buttons were the held ones, not the joypad's
        // A door turned them round in the room's other axis (STATUS_FLIP_DIR): until they next
        // walk by themselves, a single direction on the joypad turns them along the other axis
        bool flip = false;
    };

    // Stand the player in a room (see FindPlayerStart), as if they'd arrived there: so not on a
    // stairway's cell, nor sent on by a warp pad they're on, and not being walked through a door
    void Enter(const RoomGraphics& room);
    // Stand them at position instead, which should be over the floor
    void Enter(const RoomGraphics& room, const EntityPosition& position);
    void Leave();
    bool IsInRoom() const;

    // The first part of a frame (1/60s): what the floor they're on does (ProcessFloorType), which
    // may be to start them walking through a doorway, or to change rooms
    std::optional<FloorEvent> BeginTick();
    // The rest of the frame: the game's movement for the joypad's buttons (or the ones held for
    // them), then their animation
    void EndTick(const Joypad& pad);
    // A whole frame, in this room: any room change is left out (for tests of moving about a room)
    void OnTick(const Joypad& pad);
    // Into the room a FloorEvent leads to, as the game loads it (LoadRoom_0): through a doorway,
    // at the arrival cell's centre, at the same height above the floor; down a pit, where they
    // were, falling from just under the room's top; up a ladder, where they were, just above the
    // floor. Still walking, jumping, falling or climbing as they were, the animation stepped on once.
    void Arrive(const RoomGraphics& room, const FloorEvent& event);

    const EntityPosition& GetPosition() const;
    // Where to draw them, and whether over all the map's tiles (see GetEntityAnchor and
    // IsSpriteHighPriority)
    PixelPosition GetAnchor() const;
    bool IsHighPriority() const;
    // Which of their sprite's frames to show
    const SpritePose& GetPose() const;
    const State& GetState() const;

    // Item ids persist through room loads. A default slot has id zero.
    struct Equipment
    {
        uint8_t sword = 0, armour = 0, boots = 0, ring = 0;
        bool operator==(const Equipment&) const = default;

        // UpdatePlayerDefence stores a damage multiplier in units of 1/256.
        int Defence() const
        {
            constexpr int defence[] = {0x100, 0xE6, 0xCC, 0xB3, 0x80};
            return defence[armour >= 9 && armour <= 12 ? armour - 8 : 0];
        }
    };
    const Equipment& GetEquipment() const { return equipment; }
    void SetEquipment(Equipment value) { equipment = value; }

    // The game's walking speed, in sixteenths of a cell per frame (g_PlayerSpeed)
    static constexpr int WALK_SPEED = 2;

private:
    Equipment equipment;
    // Hold buttons for the player for timer frames, counting this one (PlaybackInput)
    void PlayBack(uint8_t buttons, uint8_t timer);
    // The joypad, or the buttons held for the player (ProcessControlScript)
    Joypad ReadButtons(const Joypad& pad);
    // Through a doorway (_doorEnter)
    FloorEvent EnterDoor(std::optional<std::vector<std::pair<int, int>>> opened_door = std::nullopt);
    // A room change to wherever the room's table sends this cell
    FloorEvent MakeEvent(FloorEvent::Kind kind) const;
    // Whether they're on the floor of the cell they're in (_chkStandingOnFloor)
    bool IsStandingOnFloor() const;
    // A pit's floor (HandleFloorPit) and a platform's (HandleFloorElevator, which a pit not stood
    // on goes on to), floortypes.asm
    std::optional<FloorEvent> Pit() const;
    std::optional<FloorEvent> Elevator() const;
    // How far the player can rise before their head meets something (GetClearanceAbove,
    // gravity.asm): only another sprite would stop them, and there are none, but the head's room
    // runs out at 0xFFFE
    uint16_t Clearance() const;
    // A step up the ladder, walking towards direction into its wall (_neLadder, _nwLadder)
    void Climb(Facing direction);
    void SetRoom(const RoomGraphics& room);
    uint16_t GetCell() const;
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
    std::vector<WarpEntry> warps; // The room's table of doorway cells
    std::vector<RoomDoor> doors;
    uint16_t room_index = 0;
    int min_z = 0; // The room's lowest floor, where gravity stops
    int max_z = 0; // Its top, where a ladder leads on and a fall arrives from (g_RoomMaxHeight)
    std::optional<uint16_t> fall_destination;  // g_RoomFallDest
    std::optional<uint16_t> climb_destination; // g_RoomClimbDest
    EntityPosition position;
    State state;
    PlayerAnimation animation;
};

#endif // _PLAYER_H_
