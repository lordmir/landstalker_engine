#ifndef _SPRITE_COLLISION_H_
#define _SPRITE_COLLISION_H_

#include "PhysicsRules.h"

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

// Sprites against sprites, and sprites against the heightmap where gravity needs it: the game's
// collision, gravity and support routines (collision.asm, gravity.asm, playerjump.asm,
// playermovement.asm, spritebehaviours.asm, floortypes.asm), each a pure function over a list of
// sprite bodies, with the game's unsigned 16-bit and byte arithmetic. Nothing here knows about
// SDL, rooms, assets or the player's controls: the callers (Player, RoomSession) keep their own
// state and mirror it into the list.
//
// The list (SpriteList) is the game's sprite table without its limit: element 0 is the player,
// then the room's entities in room order, as many as there are. Where the game scans its table
// slot by slot up to the terminator (or for 15 or 16 slots, with dbf), these scan the whole list
// in the same order, so a room with at most 15 entities behaves exactly as in the game, and an
// entity past the 15th behaves as any other. Where the game keeps a slot's struct offset (the
// sprite underneath), the list keeps its index, -1 for none ($FFFF).

// The values the routines take from the game's code, per release: the physics rules
// (entities/physics.yaml, see PhysicsRules), and the jump's rise
struct CollisionRules : PhysicsRules
{
    // JumpAcceleration (playerjump.asm:57-59): the rise for each frame of a jump's rise, which lasts
    // as many frames as there are steps (cmpi.b #$0C,d0: 12). Not in physics.yaml yet (design O-3):
    // MakeCollisionRules gives the engine's constant. The game's table has 4 more entries, each equal
    // to its last (1), which only a JumpRate count of 12-15 would read and nothing sets; a count past
    // the end reads the last step here.
    std::vector<uint8_t> rise_steps;
};
// The rules for a release's physics rules, with the jump's rise (see CollisionRules::rise_steps)
CollisionRules MakeCollisionRules(const PhysicsRules& physics);

// A sprite's box as the game keeps it (CalcSpriteHitbox): x and y in sixteenths of a cell, z the
// sprite's height and z_end the top of the box (HitBoxXStart...HitBoxYEnd, Z, HitBoxZEnd)
struct SpriteBox
{
    uint16_t x_start = 0;
    uint16_t x_end = 0;
    uint16_t y_start = 0;
    uint16_t y_end = 0;
    uint16_t z = 0;
    uint16_t z_end = 0;
};

// One sprite of the list: the fields of the game's sprite struct (entity.inc) these routines read
// or write, under the game's names where they're not obvious
struct SpriteBody
{
    // StateFlags bits: any bit set leaves the sprite out of every solid test (bit 4 is a room
    // entity's not_solid); SF_CARRIED also out of GetClearanceAbove and MoveSpritesWithPlatforms
    static constexpr uint8_t SF_HIDDEN = 0x01;
    static constexpr uint8_t SF_CARRIED = 0x40;
    // InteractFlags bits
    static constexpr uint8_t IF_LIFTABLE = 0x20;
    static constexpr uint8_t IF_HOSTILE = 0x80;
    // QueuedAction bits (actions.inc; the same as PlayerAnimation's)
    static constexpr uint16_t ACT_FALL = 0x0010;
    static constexpr uint16_t ACT_JUMP = 0x0020;

    // Where the game parks a sprite that isn't in the room: its X cell byte $7F (an item hidden as it
    // loads: a lifestock sold or at the maximum, or too many of an item, loadroomsprites.asm:162,
    // :189), or X and Y (HideSprite: the room's flag tables, enemyaicommon.asm:9-22). Gravity,
    // UpdateFrames and MoveSpritesWithPlatforms skip either (they test X); FindSpritesUnderneath and
    // ValidateSpritesUnderneath skip only XY (they test Y). The box stays whatever the game leaves
    // (see HideSprite); a load-hidden item's is never computed (InitSpritePositions skips X $7F,
    // :559-560), so it is ClearSpriteTable's zeros.
    enum class Parked : uint8_t
    {
        NO,
        X,
        XY,
    };
    Parked parked = Parked::NO;
    uint16_t centre_x = 0; // CentreX: cell * 16 + sub
    uint16_t centre_y = 0;
    SpriteBox box;
    // GroundHeight: the heightmap word of its centre's cell, as CalcSpriteHitbox read it (the player's
    // is kept up to date as they walk). Bit 12 is the raft track, which lifts the floor's barriers.
    uint16_t ground = 0;
    uint8_t size = 8;    // RotationAndSize & $3E
    uint8_t height = 16; // Height
    uint8_t graphic = 0; // SpriteGraphic
    uint8_t state_flags = 0;
    uint8_t interact = 0;    // InteractFlags
    uint8_t fall_rate = 0;   // FallRate: bit 7 no gravity (or rising), bits 0-4 frames fallen
    uint8_t jump_rate = 0;   // JumpRate: bits 0-4 frames risen, bit 7 a jump to start
    // FloorHeight, the heightmap floor last found under it, which GetDropDistance uses as it is unless
    // a bit of MovedDirFlags & $0F says the sprite moved. A room's sprites spawn with $FF (always
    // look again). The player's bits are set by every step and never cleared.
    uint8_t floor_height = 0;
    uint8_t moved_dir_flags = 0xFF;
    // BehavParam: non-zero while a behaviour is loaded. Without behaviour scripts, set it for an
    // entity with a behaviour or an item, which the game always gives one (design §1.2 minor 2).
    uint16_t behaviour_param = 0;
    uint16_t action = 0;          // QueuedAction (the player's is Player_Action)
    uint16_t attack_strength = 0; // AttackStrength: what touching it costs the player
    // ItemDropProbability (the drop chance, 1 in that many) is 1 and GoldOrChestContents 0: a
    // hostile that CollisionDetectNonHostile still finds with FIX_COLL_1
    bool permanent = false;
    // A reviving Mummy3 (SpriteType SPR_MUMMY3 with AICounter non-zero): ResetSpriteActions keeps its
    // attack bits. Only enemy AI sets AICounter.
    bool keep_attack_actions = false;
    int underneath = -1; // SpriteUnderneath: the sprite it stands on, or -1
};

using SpriteList = std::vector<SpriteBody>;

// The player's contact hit this frame (g_PlayerPendingHit, Player_AttackStrength): reset it at the
// start of each frame
struct PendingHit
{
    bool pending = false;  // A hit with non-zero strength was queued
    uint16_t strength = 0; // The last queued hit's strength, even 0
    int attacker = -1;     // The last queued hit's sprite
};

// The heightmap word at cell (x, y) of the room's map space (RoomMap::GetHeightmapCell): bits 8-11
// the floor's level, bits 12-15 its properties, bits 0-7 its type
using HeightmapCells = std::function<uint16_t(int x, int y)>;

// The box the game works out for a sprite at cell (x, y), position (sub_x, sub_y) within it, from
// its size, height, z and graphic (CalcSpriteHitbox, loadroomsprites.asm:605-652); also its
// centre and ground word
void CalcSpriteHitbox(SpriteBody& body, int x, int y, int sub_x, int sub_y, const HeightmapCells& heightmap,
                      const CollisionRules& rules);
// Parks a sprite as the room's flag tables hide it (HideSprite, enemyaicommon.asm:9-22): SF_HIDDEN,
// and X, Y and the high bytes of its centre and its box's x range at $7F
void HideSprite(SpriteBody& body);
// The fields InitPlayerForRoom (mapload.asm:355-395) sets that these routines read: the player's size
// and height, no state flags, nothing underneath. Then CalcSpriteHitbox with their position.
void InitPlayerBody(SpriteBody& player, const CollisionRules& rules);

// The first sprite in list order, mover aside, whose box overlaps box on all three axes (edges
// included) and that is solid (no state flags) and not standing on the mover; -1 if none
// (CollisionDetect, collision.asm:7-51)
int CollisionDetect(const SpriteList& list, int mover, const SpriteBox& box);
// The same, standing on the mover or not (CheckForCollision, :55-97)
int CheckForCollision(const SpriteList& list, int mover, const SpriteBox& box);
// The player's test that leaves hostile sprites out, but for a permanent one with FIX_COLL_1
// (CollisionDetectNonHostile, :106-159). box is the player's.
int CollisionDetectNonHostile(const SpriteList& list, const SpriteBox& box, const CollisionRules& rules);
// Touching attacker (QueueContactDamage, playermovement.asm:1228-1234)
void QueueContactDamage(PendingHit& hit, const SpriteList& list, int attacker);
// Whether a sprite stops the player's step to probe, the player's box moved along one axis (the
// _xxClip test of HandleUpRight etc., playermovement.asm:288-315 and its copies): a hostile sprite
// that stops them hits them. hurt is g_PlayerHurtTimer != 0; collided is STATUS_COLLIDED, the
// player's CheckForCollision at the start of this frame's walk (:81-85). The sprite, or -1.
int CheckPlayerStep(const SpriteList& list, const SpriteBox& probe, bool hurt, bool collided, const CollisionRules& rules,
                    PendingHit& hit);

// The highest heightmap floor (level * 16) under self's box that isn't above threshold, and whether
// any cell under it is a barrier to it ($40 for the player, $60 for other sprites, none on a raft
// track) (GetHighestFloorUnder, gravity.asm:96-154)
struct FloorUnder
{
    uint16_t floor = 0;
    bool barrier = false;
};
FloorUnder GetHighestFloorUnder(const SpriteList& list, int self, const HeightmapCells& heightmap, uint16_t threshold);
// The top + 1 of the highest solid sprite under self's box and below its z, or 0
// (GetSpriteFloorUnder, :159-193)
uint16_t GetSpriteFloorUnder(const SpriteList& list, int self);
// How far self can drop: z less the higher of the heightmap floor (looked for again if it moved,
// else floor_height) and the sprite floor (GetDropDistance, :67-90)
uint16_t GetDropDistance(SpriteList& list, int self, const HeightmapCells& heightmap);
// A frame of gravity (ProcessGravity, :23-56), then the fall bit if it fell (ApplyGravity, :9-17):
// how far it fell. room_min_height is g_RoomMinHeight, where nothing falls.
uint16_t ApplyGravity(SpriteList& list, int self, const HeightmapCells& heightmap, uint8_t room_min_height,
                      const CollisionRules& rules);
// The room above self's box before a sprite's base is in the way, $FFFE - z_end with nothing above
// (GetClearanceAbove, :198-235)
uint16_t GetClearanceAbove(const SpriteList& list, int self);
// A frame of a jump's rise, frame being its count so far (HandleJumpRise, playerjump.asm:33-55): up
// by the frame's step unless the clearance above is less (the apex, rising nothing), and the apex
// after the last step. How far it rose.
struct JumpRise
{
    uint16_t rise = 0;
    bool apex = false;
};
JumpRise HandleJumpRise(SpriteList& list, int self, uint8_t frame, const CollisionRules& rules);
// A sprite's jump, if one is under way (ProcessSpriteJump, spritebehaviours.asm:2452-2465). No room
// entity jumps without behaviours (JumpRate 0).
void ProcessSpriteJump(SpriteList& list, int self, const CollisionRules& rules);
// The sprite self stands on: one whose box's top is just under self's z, overlapping self's box
// along x and y; the first in list order (self included) that overlaps it by at least self's size
// both ways, else the one with the largest overlap, the first of equals (FindSpriteUnderneath,
// gravity.asm:272-342). -1 if none.
int FindSpriteUnderneath(const SpriteList& list, int self);

// A frame's steps for the sprites, in GameLoop's order (gameloop.asm:33-41)
// :33 HandleAttack's clear (combat.asm:6-22): the room's sprites' actions keep only ACT_REFRESH
void ClearSpriteActions(SpriteList& list);
// :35 What each sprite stands on (FindSpritesUnderneath, playermovement.asm:1141-1175): the player,
// then each sprite that a behaviour or being liftable lets ride; a hostile sprite standing on the
// player hits them
void FindSpritesUnderneath(SpriteList& list, PendingHit& hit);
// :36 The room's sprites' gravity, and their actions cleared but for REFRESH and DAMAGE
// (ResetSpriteActions, playermovement.asm:859-907)
void ResetSpriteActions(SpriteList& list, const HeightmapCells& heightmap, uint8_t room_min_height,
                        const CollisionRules& rules);
// :38 Each link to what a sprite stands on is dropped once the boxes no longer overlap along x and y;
// the player standing on a hostile sprite is hit (ValidateSpritesUnderneath, :1181-1223)
void ValidateSpritesUnderneath(SpriteList& list, PendingHit& hit);
// :39 The player follows what they stand on up as it jumps, or down as it falls, as far as they can
// drop (MoveWithPlatformZ, :42-73). How far they moved (up positive).
int MoveWithPlatformZ(SpriteList& list, const HeightmapCells& heightmap);
// :41, z half: each sprite standing on a jumping sprite (the player) rises with it
// (MoveSpritesWithPlatforms, MoveSpriteWithPlatformZ, spritebehaviours.asm:2338-2361, :2407-2422).
// The x/y half moves nothing without behaviours (design §5.6).
void MoveSpritesWithPlatformsZ(SpriteList& list);

// Whether the player stands on a sprite (Player_SpriteUnderneath set), as ProcessFloorType (:24)
// sees it: the link the last frame's :35 and :38 left, none on a room's first frame
bool IsRiding(const SpriteList& list);
// What the floor types that depend on riding do with the player (ProcessFloorType for a pit,
// a ladder, which may reach the pit, and a platform's floor, floortypes.asm:4-28, :290-367):
// room_max_height is g_RoomMaxHeight, and whether the room has a fall and a climb destination
struct RidingFloor
{
    enum class Kind : uint8_t
    {
        NONE,
        PIT,      // Down to the fall destination (HandleFloorPit)
        ELEVATOR, // Carried above the top, to the climb destination (HandleFloorElevator)
        CLIMB,    // Up a ladder past the top (HandleFloorLadder)
    };
    Kind kind = Kind::NONE;
    bool fall_sound = false; // SND_Fall: a pit, not riding
};
RidingFloor GetRidingFloor(const SpriteList& list, const HeightmapCells& heightmap, uint8_t room_max_height,
                           bool fall_destination, bool climb_destination);

#endif // _SPRITE_COLLISION_H_
