#ifndef _PLAYER_H_
#define _PLAYER_H_

#include "ControllerPlayback.h"
#include "EntityPlacement.h"
#include "InputPlaybackRules.h"
#include "PhysicsRules.h"
#include "PlayerAnimation.h"
#include "PlayerControl.h"
#include "PlayerLook.h"
#include "RoomExits.h"
#include "SpriteCollision.h"

#include <array>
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
        // The debug menu's map warp or flags' reload (MapMenuEnter, FlagMenuEnter): LoadRoom_0's
        // mode 0, as a door's, but the player's sub-positions kept on the arrival cell; no sound
        DEBUG_WARP,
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
    // For DOOR, STAIRS, WARP_PAD and DEBUG_WARP: the Player_FloorHeight they had in a room the
    // session never had (the game proper's start: the intro's room, RoomSession::StartGame), in
    // place of the floor under them where they stand
    std::optional<int> left_floor;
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
class Player : public PlayerControl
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
        // A door turned them round in the room's other axis (STATUS_FLIP_DIR): until they next
        // walk by themselves, a single direction on the joypad turns them along the other axis
        bool flip = false;
        // They overlapped a sprite as this frame's walk began (STATUS_COLLIDED): their steps are
        // tested as the release has it (PhysicsRules::overlapping_player_moves)
        bool collided = false;
    };

    // Their size, height, gravity and collision are physics' (copied); the buttons played for them
    // (the doors' walks, a lock...) playback's table, and its uses the doors' (copied: GetPlayback)
    Player(const PhysicsRules& physics, const InputPlaybackRules& playback);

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
    // An ice floor's starts its slide (PhysicsRules::ice), if nothing is played for them.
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
    // The rest of the frame, the room's sprites standing still: RunControls, RunMovement,
    // FollowSupportZ, FollowSupportXY, Animate
    void EndTick(const Joypad& pad);
    // The frame's controls (GameLoop :25-:30, gameloop.asm): what they did is cleared (but
    // climbing), the joypad read (or the buttons held for them), and they fall or jump.
    // ReadControls, then JumpOrFall.
    void RunControls(const Joypad& pad);
    // Its first part, to ProcessControlScript (:25-:26): the buttons the frame reads, the joypad's
    // or the ones held for them (where the game looks for Start: CheckForMenuOpen, :27)
    const Joypad& ReadControls(const Joypad& pad);
    // The frame reads no buttons after all (the menu was open: CheckForMenuOpen clears
    // g_Controller1State as it closes)
    void ClearControls();
    // Whether the last ReadControls read the pad (ProcessControlScript's UpdateControllerInputs: no
    // buttons played, or a sequence's end reached on that frame, and the input not locked by
    // g_PlayerAnimation), which adds the reads' entropy into g_RNG (ControllerEntropy: the caller's)
    bool ReadPad() const { return pad_read; }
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
    // Their sprite's frame for what they did (UpdatePlayerSprite, :43): with their own graphic
    // (SetSpriteRules) PlayerAnimation's, in any other form the one every other sprite has
    // (sprite_frame::Update), on their one pose. It may mark the frame (GetLook's anim_ctrl) and, in a
    // form, flips their body's IF_NO_DRAW while hurt: the caller takes both back
    void Animate();
    // A whole frame, in this room: any room change is left out (for tests of moving about a room)
    void OnTick(const Joypad& pad);
    // Into the room a FloorEvent leads to, as the game loads it (LoadRoom_0): through a doorway,
    // at the arrival cell's centre, at the same height above the floor; down a pit, where they
    // were, falling from just under the room's top; up a ladder, where they were, just above the
    // floor. Still walking, jumping, falling or climbing as they were, the animation stepped on once
    // (Animate's, from a sprite no longer mirrored: InitPlayerForRoom's TileSource).
    void Arrive(const RoomGraphics& room, const FloorEvent& event);
    // A room's load on their sprite (LoadRoom_0), once they stand in it (Arrive's end; a game's load,
    // after Enter): no longer mirrored (InitPlayerForRoom's TileSource), then a step of their animation
    // (UpdatePlayerSprite, mapload.asm:175), which mirrors them again by their facing, unless it leaves
    // their pose (frozen by a hit, or a form's that stands)
    void LoadPose();
    // The room's map changed under them (its tile swaps): the heightmap they walk on from now
    void SetMap(const RoomMap& room_map) { map = room_map; }

    const EntityPosition& GetPosition() const;
    // Where to draw them, and whether over all the map's tiles (see GetEntityAnchor and
    // IsSpriteHighPriority)
    PixelPosition GetAnchor() const;
    bool IsHighPriority() const;
    // Which of their sprite's frames to show
    const SpritePose& GetPose() const;
    // The struct's animation as it stands (AnimPhase, PrevAction)
    const PlayerAnimation& GetAnimation() const { return animation; }
    // The sword's attack poses (the archive's, ActionRules::SwordPose)
    void SetAttackPose(const PlayerAnimation::AttackPose& pose) { animation.SetAttackPose(pose); }
    // The damage pose (combat.yaml's, PlayerAnimation::SetDamagePose)
    void SetDamagePose(std::size_t away, std::size_t towards) { animation.SetDamagePose(away, towards); }
    // g_CarryPhase as the walk's animation reads it (PlayerAnimation::SetCarryPhase): set by the
    // caller before Animate
    void SetCarryPhase(uint8_t phase, uint8_t walk_end) { animation.SetCarryPhase(phase, walk_end); }
    const State& GetState() const;
    // The buttons played for them, whatever the joypad says (g_ControllerPlayback,
    // g_InputPlaybackAddr): a door's walk through, an ice floor's slide, a lock, a script's walk.
    // Enter stops it (a new game or a load: InitLoadGameState), Arrive keeps it (every other room
    // change); only ReadControls plays it, so a frame that doesn't run (text, a fade, the menu)
    // leaves it as it is.
    ControllerPlayback& GetPlayback() { return playback; }
    const ControllerPlayback& GetPlayback() const { return playback; }
    // g_ControllerPlayback as the game's word: the buttons played high, the timer low; and written
    // as a room's load writes it (a room action's write: the offset kept)
    uint16_t GetPlaybackWord() const { return playback.Word(); }
    void SetPlaybackWord(uint16_t word, ControllerPlayback::Owner::Kind by = ControllerPlayback::Owner::Kind::ROOM)
    {
        playback.SetWord(word, {by});
    }
    // What they do cleared, climbing too (EB_LockPlayerInput's clr.w Player_Action), their body's
    // copy with it
    void ClearAction();
    // PlayerControl's, for the behaviour commands: Player_Action (State::action), and
    // EB_RotatePlayer's facing and idle pose (their body's, GetSprites()[0], is the caller's)
    uint16_t& Action() override { return state.action; }
    // Player_HitBoxZEnd, the top of their box (State::head), their body's with it: the carry's
    // writes (CheckPickUpEntity's add.w Height, the put-down's sub.w, the throw's sub.b, EB_Item's
    // subi.w)
    void SetHead(uint16_t head);
    // A cutscene's writes of other fields of their struct, their body's copy with each: Action,
    // PrevAction (PlayerAnimation's), FallRate and JumpRate, GroundHeight, FloorHeight
    void SetAction(uint16_t action);
    void SetPreviousAction(uint16_t action);
    void SetRates(uint8_t fall_rate, uint8_t jump_rate);
    void SetGround(uint16_t ground);
    void SetFloor(uint8_t floor);
    // HandleJump starts no jump while something is being picked up (0 < g_CarryPhase < held: bcs
    // _jumpDone, before the latch's test): set by the caller before JumpOrFall
    void SetJumpBlocked(bool blocked) { jump_blocked = blocked; }
    // What combat keeps that the player's code reads, set by the caller at each frame's start: the
    // hurt timer runs (g_PlayerHurtTimer non-zero: the walk's clip tests only what isn't hostile,
    // _xxHurtPush, and the damage floors queue nothing), and the boots worn (g_EquippedBoots, 0
    // none: what blocks a damage floor or an ice floor's slide)
    void SetCombatGates(bool hurt_timer_running, uint16_t boots)
    {
        hurt = hurt_timer_running;
        boots_worn = boots;
    }
    // Player_InteractFlags' IF_HURT, IF_NO_ROTATE and IF_NO_DRAW into their body (GetSprites()[0]),
    // as combat keeps them (GameState::Transient::Combat): set by the caller at each frame's start
    // and after ProcessPlayerDamage. IF_NO_ROTATE also freezes the pose (UpdatePlayerSpriteFrame's
    // btst: only PrevAction is written).
    // hit_effect: Player_RenderFlags' hit effect bits, which stop a form's flicker
    void SetCombatFlags(bool hurt_flag, bool no_rotate, bool no_draw, uint8_t hit_effect = 0);
    // Their appearance (GameState::Transient::look), into their body too (graphic, sprite_type and
    // anim_ctrl's low bits): set by the caller before anything reads it; GetLook has what Animate made
    // of it
    void SetLook(const PlayerLook& appearance) override;
    const PlayerLook& GetLook() const override { return look; }
    // UpdatePlayerSprite's own graphic, and UpdateSpriteFrame's mask of the hit effects that stop the
    // hurt flicker (the archive's ActionRules::Sprite)
    void SetSpriteRules(uint8_t own, uint8_t flicker_mask)
    {
        own_graphic = own;
        hurt_flicker_mask = flicker_mask;
    }
    // Their graphic is their own: PlayerAnimation poses them
    bool HasOwnAnimator() const { return look.graphic == own_graphic; }
    // ProcessPlayerDamage's writes: the facing a directed hit turns them to (RotationAndSize's top
    // bits only: the pose is the animation's), and ACTBH_DAMAGE into Player_Action
    void SetFacing(Facing facing);
    void AddAction(uint16_t bits);
    // PlayerDeath's clr.b g_PlayerStatus: its movement bits too (STATUS_COLLIDED, STATUS_FLIP_DIR:
    // State::collided and flip)
    void ClearMovementStatus() override
    {
        state.collided = false;
        state.flip = false;
    }
    std::function<void()> SaveMovementStatus() override
    {
        return [this, collided = state.collided, flip = state.flip]() {
            state.collided = collided;
            state.flip = flip;
        };
    }
    // (CB9) A drain's clr.b AnimPhase(a5) on the player (PlayerAnimation's count)
    void SetAnimPhase(uint8_t phase) override { animation.SetPhase(phase); }
    std::function<void()> SaveAnimPhase() override
    {
        return [this, phase = animation.GetPhase()]() { animation.SetPhase(phase); };
    }
    // _liveInput's lock (gameloop.asm:94-95, 104-106): while g_PlayerAnimation isn't 0 (the collapse,
    // combat/Faint.h) and no buttons are played, the frame reads none (clr.b g_Controller1State).
    // Set by the caller at each frame's start, as SetCombatFlags.
    void SetInputLocked(bool locked) { input_locked = locked; }
    // The status effects' hold on the pad (combat/Status.h), set by the caller at each frame's start
    // as SetInputLocked: paralysed, the live pad's buttons but START are dropped (_liveInput's
    // andi.b #CTRLBF_START, gameloop.asm:97-99); confused (a table: status.confusion), the walk's
    // directions are those the table gives (HandleDirectionalControl's confused half), unless
    // buttons are played (HandleDirectionalInput's tst.w g_ControllerPlayback). Neither: none.
    void SetStatusInput(bool paralysed, const std::array<uint8_t, 16>* confusion)
    {
        status_paralysed = paralysed;
        status_confusion = confusion ? std::optional<std::array<uint8_t, 16>>(*confusion) : std::nullopt;
    }
    // LoadPlayerSpecialAnimation's writes: AnimationIndex / 4 and AnimationFrame / 4 (the flip
    // kept), and the revive's SetPlayerIdlePose (by the facing)
    void SetSpecialPose(std::size_t animation_index, std::size_t animation_frame) { animation.SetPose(animation_index, animation_frame); }
    void SetIdlePose() { animation.SetIdlePose(position.facing); }
    // AnimationIndex, AnimationFrame and the flip (SetSpriteRotationAnimFlags: RoomEntities::
    // RotationPose)
    void SetPose(const SpritePose& pose) { animation.SetFrame(pose, animation.GetPhase(), animation.GetPreviousAction()); }
    // A cutscene's writes (dialogueactions.asm): the idle pose of a facing (their facing left as it
    // is), the cell, sub-positions and z as the struct's bytes
    // say (their body worked out again: CalcSpriteHitbox), and the ground word from the heightmap
    // under them (Player_GroundHeight from Player_HeightmapOffset)
    void SetIdlePose(Facing facing) { animation.SetIdlePose(facing); }
    void SetPosition(const EntityPosition& place);
    void RefreshGround();
    void Rotate(uint8_t facing) override;
    std::function<void()> SaveRotation() override;
    // The pad as the frame's ProcessControlScript left it (g_Controller1State: the joypad's, or the
    // buttons played; the bits of controls.inc's CTRLBF_*)
    uint8_t GetControls() const;
    // A joypad's buttons as those bits
    static uint8_t PadBits(const Joypad& pad);
    // The same, to change (ProcessActionButton's clr.b and andi.b #CTRLBF_AC on g_Controller1State,
    // between the jump at :30 and the walk at :32)
    Joypad& FramePad() { return frame_pad; }
    // Buttons are being played for them (g_ControllerPlayback non-zero), as the action button's
    // masks test it (_eatAC, SwordSwing)
    bool IsPlaybackActive() const { return playback.Active(); }

    // The sprites the player moves among, as the game's sprite table has them (see SpriteCollision):
    // element 0 is the player's body, which they keep in step with where they are and which they
    // stand on (its underneath); the rest are the room's entities', which a room's loader puts there
    // after Enter or Arrive (which leave the player's alone) and moves each frame
    // overlap_parking_sprite: the spawn rules' (EntitySpawnRules), if any
    void AddRoomSprite(const SpriteBody& sprite, std::optional<uint8_t> overlap_parking_sprite = std::nullopt);
    SpriteList& GetSprites();
    const SpriteList& GetSprites() const;
    // Their pending contact hit (g_PlayerPendingHit, Player_AttackStrength): queued by their steps
    // into hostile sprites, and by the room's sprites' steps. It stays, from frame to frame and room
    // to room, until what takes it clears it (in the game: ProcessPlayerDamage, PlayerDeath, a
    // cutscene and a game's load; RoomSession keeps it as the game state's, see GameState::
    // Transient::Combat): nothing here does.
    PendingHit& GetPendingHit();
    const PendingHit& GetPendingHit() const;
    const CollisionRules& GetRules() const;

    // The game's walking speed, in sixteenths of a cell per frame (g_PlayerSpeed)
    static constexpr int WALK_SPEED = 2;

private:
    // The joypad, or the buttons held for the player (ProcessControlScript)
    Joypad ReadButtons(const Joypad& pad);
    // Through a doorway (_doorEnter)
    FloorEvent EnterDoor(std::optional<std::vector<std::pair<int, int>>> opened_door = std::nullopt);
    // A room change to wherever the room's table sends this cell
    FloorEvent MakeEvent(FloorEvent::Kind kind) const;
    // Whether they're on the floor of the cell they're in (_chkStandingOnFloor)
    bool IsStandingOnFloor() const;
    // The boots worn are this item (a floor's blocked_by: none, nothing blocks it)
    bool BootsBlock(const std::optional<uint8_t>& item) const;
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
    PlayerLook look;                                          // SetLook
    uint8_t own_graphic = 0;                                  // SetSpriteRules
    uint8_t hurt_flicker_mask = SpriteBody::RF_HIT_EFFECT;    //   (none given: the three hit effects)
    bool arrival_hflip = false;                               // PhysicsRules::player_tile_source's TS_HFLIP
    CollisionRules rules;
    PhysicsRules::StaircaseMove staircase_up;
    PhysicsRules::StaircaseMove staircase_down;
    bool reached_statue = false; // See ReachedStatue
    SpriteList sprites;
    PendingHit hit;
    Joypad frame_pad; // The buttons RunControls read, for RunMovement
    bool jump_blocked = false; // SetJumpBlocked
    bool hurt = false;         // SetCombatGates
    bool input_locked = false; // SetInputLocked
    bool pad_read = false;     // ReadPad
    bool status_paralysed = false;                          // SetStatusInput
    std::optional<std::array<uint8_t, 16>> status_confusion; //   (none: not confused)
    uint16_t boots_worn = 0;
    ControllerPlayback playback;
    InputPlaybackRules::Ways door_walks; // The sequences the doors play (uses.doors)
    uint8_t door_warp_timer = 0;         // The timer byte FLOOR_DOOR warps at (uses.door_warp_timer)
    // The damage floors' (PhysicsRules::spikes_damage, swamp_damage and lava_damage)
    std::array<PhysicsRules::FloorDamage, 3> damage_floors{};
    std::array<PhysicsRules::IceFloor, 4> ice_floors{}; // PhysicsRules::ice
    // FollowSupportXY's step (ACTBH_RIDING), and whether what carries them is on a raft track (its
    // GroundHeight's bit 12)
    bool riding = false;
    bool riding_raft = false;
};

#endif // _PLAYER_H_
