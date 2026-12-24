#ifndef _PLAYER_H_
#define _PLAYER_H_

#include "EntityPlacement.h"
#include "PhysicsRules.h"
#include "PlayerAnimation.h"
#include "RoomExits.h"
#include "SpriteCollision.h"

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
        // Riding a sprite past the room's top (type $0F, and a pit or ladder not stood on): as CLIMB
        ELEVATOR,
    };
    Kind kind = Kind::DOOR;
    // The door's graphic, if the doorway has one: foreground blocks to clear (cells of
    // RoomMap::foreground), and then a pause of 7 frames, before the fade
    std::optional<std::vector<std::pair<int, int>>> opened_door;
    // Where the doorway leads. If the room's table has no entry for the cell, the game fades out
    // and back in to the same room, the player where they were, so this is the room they're in.
    // For FALL, CLIMB and ELEVATOR, the room's destination for them. As Player makes it, the room as
    // the tables name it; RoomSession then replaces it with the story's variant of it
    // (CheckForRoomTransition), unless the doorway had no entry, before it publishes the change.
    uint16_t room = 0;
    // g_OriginalRoom as the change wrote it: the room as the tables named it, before RoomSession
    // replaced it with the story's variant (LookupWarpDestination, roomwarps.asm:231; floortypes.asm:
    // 295, :320, :341). Nothing for a doorway with no entry, which writes nothing; and until
    // RoomSession has looked.
    std::optional<uint16_t> original;
    // The cell to arrive on, for a door, stairs or a warp pad: nothing to stay put. (A fall, climb
    // or ride always keeps the player where they are.)
    std::optional<EntityPosition> arrival;
    // A FALL taken standing on a sprite (Player_SpriteUnderneath set): the game plays no sound for it
    // (HandleFloorPit, floortypes.asm:298-301)
    bool riding = false;
};

// The player moving about a room as the game moves them (HandleDirectionalInput and
// ProcessJumpAndFall, playermovement.asm), and animated as it animates them (see PlayerAnimation).
// They walk, jump and fall over the room's heightmap: higher floors stop them, and they slide off
// the corners of what stops them, or climb them where there's a ladder. The floors that lead to
// other rooms (doors, stairs, warp pads, pits, and ladders past the room's top: ProcessFloorType,
// floortypes.asm) take them there. The other sprites (GetSprites) stop them too, and they stand on
// them, bump their heads on them and ride them up and down, as the game's collision routines have
// it (SpriteCollision); touching a hostile one is a hit (GetPendingHit), which nothing applies yet.
// Their size, height and gravity, and how they collide, are the release's (PhysicsRules). Not done
// yet: locked doors, other special floors...
//
// A frame of the game is BeginTick, then EndTick; or, with the room's sprites moving between them,
// BeginTick, RunControls, RunMovement, then the sprites' own steps, FollowSupportZ, FollowSupportXY
// and Animate (see RoomSession). When BeginTick starts a room change, the game does it all (the
// fades, and loading the room, see Arrive) before the rest of the frame, which then runs in the new
// room: so the rest waits until then.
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
        // The top of their hitbox (Player_HitBoxZEnd): z + their height - 1 as each room is loaded
        // (the box CalcSpriteHitbox works out, InitSprites), then moved up and down with z as they
        // jump, fall, climb and ride. What's left above it, to the base of a sprite over them or to
        // 0xFFFE, is the room they have to rise into: a climb or a jump's rise can't go past that
        // (see Clearance).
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
        // They overlapped a sprite as this frame's walk began (STATUS_COLLIDED): their steps are
        // tested as the release has it (PhysicsRules::overlapping_player_moves)
        bool collided = false;
    };

    // Their size, height, gravity and collision are physics' (copied)
    explicit Player(const PhysicsRules& physics);

    // Stand the player in a room (see FindPlayerStart), as if they'd arrived there: so not on a
    // stairway's cell, nor sent on by a warp pad they're on, and not being walked through a door
    void Enter(const RoomGraphics& room);
    // Stand them at position instead, which should be over the floor
    void Enter(const RoomGraphics& room, const EntityPosition& position);
    void Leave();
    bool IsInRoom() const;

    // The first part of a frame (1/60s): what the floor they're on does (ProcessFloorType), which
    // may be to start them walking through a doorway, or to change rooms. A pit or a platform's floor
    // depends on whether they stand on a sprite, as the last frame left it (none in a room's first).
    // The Nole staircase's floor moves them half a room up or down (PhysicsRules::staircase_up and
    // staircase_down); the Goddess Statue's says they reached it (ReachedStatue).
    std::optional<FloorEvent> BeginTick();
    // The last BeginTick found them standing on a Goddess Statue's floor, come from a cell of another
    // floor type (HandleGoddessStatue, floortypes.asm:504-512: the cell is then the one they came
    // from, g_PrevGroundHeight, so only once a visit). What it does to their health is the caller's
    // (the game state's: PhysicsRules::statue_effect, statue_health and statue_sound).
    bool ReachedStatue() const { return reached_statue; }
    // The floor type of the cell they're in, which ProcessFloorType dispatches on (Player_GroundType
    // & $3F, floortypes.asm:4-8)
    uint8_t GetFloorType() const;
    // For a floor type BeginTick doesn't run the game's handler for yet (FloorTypeDispatch,
    // floortypes.asm:11-59), that handler and what it does in the game; null for the floors it runs
    // and those the game does nothing on. (RoomSession logs it.)
    static const char* GetUnrunFloorHandler(uint8_t floor_type);
    // The rest of the frame, the room's sprites standing still: RunControls, RunMovement,
    // FollowSupportZ, FollowSupportXY, Animate
    void EndTick(const Joypad& pad);
    // The frame's controls (GameLoop :25-:30, gameloop.asm): what they did is cleared (but
    // climbing), the joypad read (or the buttons held for them), and they fall or jump. This frame's
    // hit is cleared first. ReadControls, then JumpOrFall.
    void RunControls(const Joypad& pad);
    // Its first part, to ProcessControlScript (:25-:26): the buttons the frame reads, the joypad's
    // or the ones held for them (where the game looks for Start: CheckForMenuOpen, :27)
    const Joypad& ReadControls(const Joypad& pad);
    // The frame reads no buttons after all (the menu was open: CheckForMenuOpen clears
    // g_Controller1State as it closes)
    void ClearControls();
    // Its second part: they fall or jump for those buttons (ProcessJumpAndFall, :30)
    void JumpOrFall();
    // Their walk for those buttons (HandleDirectionalInput, :32): whether they overlap a sprite, then
    // a step that the heightmap or a sprite may stop
    void RunMovement();
    // Up or down with the sprite they stand on, as it jumps or falls (MoveWithPlatformZ, :39), once
    // the room's sprites have moved
    void FollowSupportZ();
    // Along with the sprite they stand on, as it walked this frame (MoveWithPlatform, :40): a step
    // at its speed & $0F (which becomes theirs, g_PlayerSpeed, for the rest of the frame), the way
    // its walk bits say, as their own walk takes it (walls, unless it rides a raft track north-east
    // or south-east, and sprites may stop it, or turn it aside), but turning them nowhere, and not
    // walking them (ACTBH_RIDING). Nothing if it has no speed, or didn't walk.
    void FollowSupportXY();
    // Their sprite's frame for what they did (UpdatePlayerSprite, :43)
    void Animate();
    // A whole frame, in this room: any room change is left out (for tests of moving about a room)
    void OnTick(const Joypad& pad);
    // Into the room a FloorEvent leads to, as the game loads it (LoadRoom_0): through a doorway,
    // at the arrival cell's centre, at the same height above the floor; down a pit, where they
    // were, falling from just under the room's top; up a ladder, where they were, just above the
    // floor. Still walking, jumping, falling or climbing as they were, the animation stepped on once.
    void Arrive(const RoomGraphics& room, const FloorEvent& event);
    // The room's map changed under them (its tile swaps): the heightmap they walk on from now
    void SetMap(const RoomMap& room_map) { map = room_map; }

    const EntityPosition& GetPosition() const;
    // Where to draw them, and whether over all the map's tiles (see GetEntityAnchor and
    // IsSpriteHighPriority)
    PixelPosition GetAnchor() const;
    bool IsHighPriority() const;
    // Which of their sprite's frames to show
    const SpritePose& GetPose() const;
    const State& GetState() const;
    // g_ControllerPlayback as the game's word: the buttons held for the player high, the frames
    // left low; and written as a room's load writes it (a room action's playback write)
    uint16_t GetPlaybackWord() const { return static_cast<uint16_t>(state.playback_buttons << 8 | state.playback_timer); }
    void SetPlaybackWord(uint16_t word) { PlayBack(static_cast<uint8_t>(word >> 8), static_cast<uint8_t>(word)); }

    // The sprites the player moves among, as the game's sprite table has them (see SpriteCollision):
    // element 0 is the player's body, which they keep in step with where they are and which they
    // stand on (its underneath); the rest are the room's entities', which a room's loader puts there
    // after Enter or Arrive (which leave the player's alone) and moves each frame
    // overlap_parking_sprite: the spawn rules' (EntitySpawnRules), if any
    void AddRoomSprite(const SpriteBody& sprite, std::optional<uint8_t> overlap_parking_sprite = std::nullopt);
    SpriteList& GetSprites();
    const SpriteList& GetSprites() const;
    // This frame's contact hit on them (g_PlayerPendingHit, Player_AttackStrength): queued by their
    // steps into hostile sprites, and by the room's sprites' steps
    PendingHit& GetPendingHit();
    const PendingHit& GetPendingHit() const;
    const CollisionRules& GetRules() const;

    // The game's walking speed, in sixteenths of a cell per frame (g_PlayerSpeed)
    static constexpr int WALK_SPEED = 2;

private:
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
    // The floors whose room change depends on the player's sprite: a pit's (HandleFloorPit), a
    // platform's (HandleFloorElevator, which a pit not stood on goes on to) and a ladder's
    // (HandleFloorLadder, a pit at the bottom of its shaft), floortypes.asm, as GetRidingFloor
    // (SpriteCollision) has them for the player's body
    std::optional<FloorEvent> RidingFloorEvent();
    // How far the player can rise before their head meets something (GetClearanceAbove,
    // gravity.asm): a sprite's base, or 0xFFFE
    uint16_t Clearance();
    // A step up the ladder, walking towards direction into its wall (_neLadder, _nwLadder)
    void Climb(Facing direction);
    void SetRoom(const RoomGraphics& room);
    uint16_t GetCell() const;
    // Which way the player walks for these directions, if at all
    std::optional<Facing> GetWalkDirection(const Joypad& pad) const;
    // A step of speed towards direction, unless the heightmap stops it (HandleUpRight etc.). While
    // riding (FollowSupportXY), it ends without turning them or walking them (_xxFinish), and,
    // north-east and south-east, a raft track under what carries them clears the walls
    void Walk(Facing direction, int speed);
    // Walk's end (_xxFinish): facing direction, walking that way; nothing while riding, which ends it
    void FinishWalk(Facing direction);
    // The Nole staircase's move, if they face up or down it at its sub-position (HandleNoleStaircase)
    void RideStaircase();
    // Gravity, then a jump's rise (ProcessJumpAndFall)
    void JumpAndFall(const Joypad& pad);
    // How far the player falls this frame (ApplyGravityPlayer, gravity.asm), onto the heightmap or a
    // sprite
    int Fall();
    // The highest heightmap floor under the player that isn't above z (GetHighestFloorUnder,
    // gravity.asm)
    int GetFloorUnder(int z);
    // The player's body (GetSprites()[0]) as they are now: SyncBody writes it, ReadBody takes back
    // what the collision routines moved (z, head, rates and the floor)
    SpriteBody& Body();
    void SyncBody();
    void ReadBody();
    // The room's heightmap, for the collision routines
    HeightmapCells Cells() const;
    // The new room's player body (InitPlayerForRoom and InitSprites, mapload.asm): the player's size
    // and height, nothing underneath, the room's sprites gone, the head z + height - 1
    void ResetBody();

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
    CollisionRules rules;
    PhysicsRules::StaircaseMove staircase_up;
    PhysicsRules::StaircaseMove staircase_down;
    bool reached_statue = false; // See ReachedStatue
    SpriteList sprites;
    PendingHit hit;
    Joypad frame_pad; // The buttons RunControls read, for RunMovement
    // FollowSupportXY's step (ACTBH_RIDING), and whether what carries them is on a raft track (its
    // GroundHeight's bit 12)
    bool riding = false;
    bool riding_raft = false;
};

#endif // _PLAYER_H_
