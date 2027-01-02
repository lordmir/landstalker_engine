#ifndef _SPRITE_COLLISION_H_
#define _SPRITE_COLLISION_H_

#include "PhysicsRules.h"

#include <array>
#include <cstddef>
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
    // entity's not_solid); SF_CARRIED also out of GetClearanceAbove and of MoveSpritesWithPlatforms'
    // height part (MoveSpriteWithPlatformZ, spritebehaviours.asm:2410-2411: the pass still runs for
    // a carried sprite, its first call, UpdateCarriedSpritePos, putting it back in the carrier's
    // hands, :2364)
    static constexpr uint8_t SF_HIDDEN = 0x01;
    static constexpr uint8_t SF_CARRIED = 0x40;
    // SF_GRABBED: being picked up, before it's lifted (rides what the player stands on,
    // UpdateCarriedSpritePos); SF_SHOP_LIFTED: an item's lift has fired (EB_Item, once a lift)
    static constexpr uint8_t SF_GRABBED = 0x20;
    static constexpr uint8_t SF_SHOP_LIFTED = 0x08;
    // InteractFlags bits: IF_NO_ROTATE keeps it to one orientation (the turns don't reset its pose,
    // and a step doesn't walk it); IF_FRICTIONLESS isn't carried along by what it stands on
    static constexpr uint8_t IF_NO_ROTATE = 0x01;
    // IF_HURT: in hitstun (StartEnemyHitstun sets it), so out of every hit until enemy AI clears it
    static constexpr uint8_t IF_HURT = 0x02;
    static constexpr uint8_t IF_FRICTIONLESS = 0x04;
    static constexpr uint8_t IF_LIFTABLE = 0x20;
    // IF_NO_DRAW: not drawn (ProjectSpriteToScreen); a vertical move that takes z through 0 or
    // past $FFFF flips it (RaiseSpriteZ, LowerSpriteZ)
    static constexpr uint8_t IF_NO_DRAW = 0x40;
    static constexpr uint8_t IF_HOSTILE = 0x80;
    // CombatFlags bits: CF_INVINCIBLE (its enemy stats' health $FF, GetEnemyStats); CF_WALK_BACKWARDS
    // (Enable/DisableWalkBackwards): its walk cycle counts down and its walk and jump poses show
    // the facing turned round (LoadWalkAnimFrame, GetRotatedAnimIdx), though it moves the way it faces
    static constexpr uint8_t CF_INVINCIBLE = 0x01;
    static constexpr uint8_t CF_WALK_BACKWARDS = 0x02;
    // CF_DIED: killed this frame (MarkEnemyDead), for ProcessDeadEnemies; CF_ALT_ANIM_BANK: the
    // animations 8 on (an ambush's disguise, _initAmbush's move.b #$40,CombatFlags: RoomEntities
    // draws it by its alt_bank)
    static constexpr uint8_t CF_DIED = 0x04;
    static constexpr uint8_t CF_ALT_ANIM_BANK = 0x40;
    // CF_SHOP_PUTDOWN: an item's put-down on a counter has fired (EB_Item, once a put-down)
    static constexpr uint8_t CF_SHOP_PUTDOWN = 0x80;
    // AIState as _initAmbush leaves it (move.b #$10,AIState): the Mimic and Mushroom AI's disguised
    // state, set with CF_ALT_ANIM_BANK (a state code: structure, as the AI's own; combat_state_test
    // checks each release's ROM holds it)
    static constexpr uint8_t AI_STATE_AMBUSH = 0x10;
    // RenderFlags' hit effect bits (RFBF_HIT_EFFECT): the charged sword whose hit it shows
    // (StartEnemyHitstun), drawn as its overlay while IF_HURT
    static constexpr uint8_t RF_HIT_MAGIC = 0x01;
    static constexpr uint8_t RF_HIT_ICE = 0x02;
    static constexpr uint8_t RF_HIT_THUNDER = 0x04;
    static constexpr uint8_t RF_HIT_EFFECT = 0x07;
    // QueuedAction bits (actions.inc; the same as PlayerAnimation's): the walk bits (Action1 bits
    // 0-3, also MovedDirFlags' bits) for a step north-east, south-west, north-west and south-east;
    // falling, jumping; and ACTBH_RIDING, set while a sprite is carried by what it stands on (its
    // steps then walk it nowhere: no walk bits)
    static constexpr uint16_t ACT_WALK_NE = 0x0001;
    static constexpr uint16_t ACT_WALK_SW = 0x0002;
    static constexpr uint16_t ACT_WALK_NW = 0x0004;
    static constexpr uint16_t ACT_WALK_SE = 0x0008;
    static constexpr uint16_t ACT_WALK_MASK = 0x000F;
    static constexpr uint16_t ACT_FALL = 0x0010;
    static constexpr uint16_t ACT_JUMP = 0x0020;
    static constexpr uint16_t ACT_RIDING = 0x0800;
    // FallRate bit 7: no gravity (and set while rising)
    static constexpr uint8_t FALL_RATE_NO_GRAVITY = 0x80;
    // The facing bytes (RotationAndSize & $C0, directions.inc): north-east (-y), south-east (+x),
    // south-west (+y), north-west (-x); a turn round flips bit 7
    static constexpr uint8_t FACING_NE = 0x00;
    static constexpr uint8_t FACING_SE = 0x40;
    static constexpr uint8_t FACING_SW = 0x80;
    static constexpr uint8_t FACING_NW = 0xC0;
    static constexpr uint8_t FACING_MASK = 0xC0;

    // Where the game parks a sprite that isn't in the room: its X cell byte $7F (an item hidden as it
    // loads: a lifestock sold or at the maximum, or too many of an item, loadroomsprites.asm:162,
    // :189), or X and Y (HideSprite: the room's flag tables, enemyaicommon.asm:9-22). Gravity,
    // UpdateFrames and MoveSpritesWithPlatforms skip either (they test X); FindSpritesUnderneath and
    // ValidateSpritesUnderneath skip only XY (they test Y). The box stays whatever the game leaves
    // (see HideSprite); one parked as the room loads, by the flag tables or as an item, never has
    // it computed (InitSpritePositions skips X $7F, :559-560), so it is ClearSpriteTable's zeros.
    enum class Parked : uint8_t
    {
        NO,
        X,
        XY,
    };
    Parked parked = Parked::NO;
    // The sprite list ends here at run time: the game's X:Y word is negative (UnlockDoor's $FFFF,
    // RoomSession::EndSpriteList; a cutscene's X write with bit 7 set, not $7F). Each walk of the
    // table that tests for the end (tst/bmi on the X word, dbmi) stops before this body, re-testing
    // at each slot as the game re-reads it (PastListEnd); the few that count fixed slots don't
    // (GetSpeakerSpriteId's dbf, the fixed-slot triggers). Every other field is kept as the game
    // keeps the slot's bytes: X and Y read $FF (body_fields), and a spawn into the slot
    // (FindFreeSpriteSlot takes it) or a hide (MoveSpriteOffscreen's $7F7F) clears this and reopens
    // the list, the bodies after it as they were.
    bool list_end = false;
    uint16_t centre_x = 0; // CentreX: cell * 16 + sub
    uint16_t centre_y = 0;
    // X and Y, the cell bytes: CalcSpriteHitbox's, then moved by one whenever a step takes the centre
    // across bit 3 (MoveSpriteForward), so not always the centre's cell for a step of over 8; $7F
    // where the sprite is parked. Not bytes here, for rooms bigger than the game's (in the game's,
    // whose cells are under 128, the same cells: the game reads the heightmap with them signed).
    int cell_x = 0;
    int cell_y = 0;
    SpriteBox box;
    // GroundHeight: the heightmap word of its centre's cell, as CalcSpriteHitbox read it (the player's
    // is kept up to date as they walk). Bit 12 is the raft track, which lifts the floor's barriers.
    uint16_t ground = 0;
    // RotationAndSize & $3E, and Height: none until given (the player's are physics.yaml's, see
    // InitPlayerBody; an entity's its sheet's)
    uint8_t size = 0;
    uint8_t height = 0;
    uint8_t graphic = 0; // SpriteGraphic
    uint8_t state_flags = 0;
    uint8_t interact = 0;    // InteractFlags
    uint8_t combat_flags = 0; // CombatFlags (CF_*)
    uint8_t facing = 0;      // RotationAndSize & $C0 (FACING_*)
    // Speed: a step moves speed & $0F sixteenths (MoveSpriteForward); the whole byte paces the walk
    // and idle cycles. The player's is 0: g_PlayerSpeed is theirs.
    uint8_t speed = 0;
    uint8_t fall_rate = 0;   // FallRate: bit 7 no gravity (or rising), bits 0-4 frames fallen
    uint8_t jump_rate = 0;   // JumpRate: bits 0-4 frames risen, bit 7 a jump to start
    // FloorHeight, the heightmap floor last found under it, which GetDropDistance uses as it is unless
    // a bit of MovedDirFlags & $0F says the sprite moved. A room's sprites spawn with $FF (always
    // look again). The player's bits are set by every step and never cleared.
    uint8_t floor_height = 0;
    uint8_t moved_dir_flags = 0xFF;
    // The BehavParam:BehavCmd word: the script's current command and the byte after it, 0 once the
    // script has stopped for good (Pause 0) or has none (behaviour 0). Kept by the behaviour scripts
    // (EntityBehaviours); FindSpritesUnderneath reads it.
    uint16_t behaviour_param = 0;
    uint16_t action = 0;          // QueuedAction (the player's is Player_Action)
    // PrevAction: the action UpdateSpriteFrame last saw (UpdatePlayerSprite's Player_PrevAction for
    // the player), whose low byte (AnimAction1) EB_Item, EB_ThrownObject and EB_PutDownObject read
    uint16_t prev_action = 0;
    uint16_t attack_strength = 0; // AttackStrength: what touching it costs the player
    // ItemDropProbability (the drop chance, 1 in that many) is 1 and GoldOrChestContents 0: a
    // hostile that CollisionDetectNonHostile still finds with FIX_COLL_1
    bool permanent = false;
    // The combat fields (entity.inc), each kept as the game keeps it, though nothing fights yet: a
    // hostile's from its type's enemy stats (GetEnemyStats: ApplyEnemyStats), as it spawns and as
    // MakeHostile makes it one. CurrentHealth with CurrentSubHealth below it (the stats' byte in the
    // high byte); MaxHealth, which InitialiseSprites copies from it for every sprite as the room
    // loads (_saveInitState) and nothing else sets (not MakeHostile), and ResetToInitParams puts
    // back; Defence; GoldOrChestContents (a hostile's gold, an item's id; a chest's contents aren't
    // kept yet); ItemDrop, and ItemDropProbability (1 in that many, 0 never); AIState and AICounter,
    // enemy AI's; and RenderFlags' hit effect bits (RF_HIT_EFFECT)
    uint16_t health = 0;
    uint16_t max_health = 0;
    uint16_t defence = 0;
    uint8_t gold = 0;
    uint8_t item_drop = 0;
    uint16_t drop_chance = 0;
    uint8_t ai_state = 0;
    uint8_t ai_counter = 0;
    // AnimPhase: the idle and walk cycles' count (UpdateSpriteFrame: RoomEntities::OnTick), which
    // enemy AI uses as its own count too (Orc1's club swing: clr.b, addq.b): one byte, both theirs
    uint8_t anim_phase = 0;
    uint8_t hit_effect = 0;
    // A reviving Mummy3 (SpriteType SPR_MUMMY3 with AICounter non-zero): ResetSpriteActions keeps its
    // attack bits. Only enemy AI sets AICounter.
    bool keep_attack_actions = false;
    int underneath = -1; // SpriteUnderneath: the sprite it stands on, or -1
    // RenderFlags' RF_LAYOUT_DIRTY: set when a turn reposes it (RefreshSpriteFacing, a FlashSpin
    // quarter turn), and cleared by the next LoadSprites, which lists the sprite that frame even if
    // it culls or hides it (_offScreen, spriterender.asm:177-182; RoomSession::GetSprites). The
    // game sets it in more places, in what the engine doesn't run yet: a spawned sprite
    // (InitSpawnedSprite, spritebehaviours.asm:2551, from combat.asm:574, projectilespawn.asm:49,
    // gola.asm:566, ifrit.asm:466, skeleton1.asm:263), EB_SpecialAnimation (:1981-1998), the
    // player's special animations (playeranim.asm, EkeEkeRecover), enemy AI (enemyaicommon.asm
    // FinishGhostRespawn, mir.asm, gola.asm), dead enemies (combat.asm:724) and cutscene actions
    // (dialogueactions.asm); and as a room loads, before its first LoadSprites
    // (CheckPermanentSwitchFlags, roomspriteflags.asm:217; ContinueTreeWarpCheck,
    // customroomactions2.asm:69-72).
    bool layout_dirty = false;
    // (CB10) SpriteType ($3B): the low byte of its entity type (Dialogue & $3FF), which
    // ApplyContactDamage compares (a fireball's burn, Gola's fireballs passing each other): set as
    // it spawns (RoomEntities::GetBody, InitSpawnedSprite's move.b d2,SpriteType(a1)) and retyped
    uint8_t sprite_type = 0;
    // (CB12A) AnimCtrl's low 7 bits (its bit 7, AC_FRAME_DIRTY, is the entities' frame marks): 1 as
    // every sprite spawns (loadroomsprites.asm:106, InitSpawnedSprite's spritebehaviours.asm:2539,
    // ResetToInitParams' InitAnimCtrl), 0 holding its pose as written (UpdateSpriteFrame's _clrForce:
    // Mir's hover, clr.b AnimCtrl(a5))
    uint8_t anim_ctrl = 1;
};

using SpriteList = std::vector<SpriteBody>;

// A walk's end test at slot i (0, the player, never ends the list; i below list.size()): the
// game's tst.w (a0); bmi (or tst.b; dbmi) on the slot's X:Y word, made as the walk reaches the slot
inline bool PastListEnd(const SpriteList& list, std::size_t i)
{
    return i > 0 && list[i].list_end;
}
// The first slot that ends the list (list.size() if none): a walk that stops at the end visits the
// slots before it (the player included)
std::size_t ListEnd(const SpriteList& list);
// InitSpawnedSprite's end after a spawn into slot (spritebehaviours.asm:2551-2554): the next slot
// ends the list if its X:Y word is zero
void CloseListAfterSpawn(SpriteList& list, std::size_t slot);
// What an enemy AI's write of a slot's X byte makes of it, as the walks read the byte: bit 7 set
// the list's end, $7F parked, any other a sprite at its cell (over an end, the list reopened)
void SetPlaceByX(SpriteBody& body, uint8_t x);

// The player's pending contact hit (g_PlayerPendingHit, Player_AttackStrength): the game keeps it
// until ProcessPlayerDamage takes it (see Player::GetPendingHit)
struct PendingHit
{
    // A hit was queued: by touching or standing on a hostile sprite with non-zero strength
    // (QueueContactDamage), or by a hostile sprite's step into the player, whatever its strength
    // (ApplyContactDamage)
    bool pending = false;
    uint16_t strength = 0; // The last queued hit's strength, even 0
    int attacker = -1;     // The last queued hit's sprite
    // g_PlayerPendingHit: $80 from QueueContactDamage, $40 | facing >> 6 from a hostile sprite's step
    // (the direction it came from)
    uint8_t code = 0;
    // (CB10) The player's RenderFlags bits the hit set (ApplyContactDamage's bset #RF_HIT_MAGIC,
    // (Player_RenderFlags) for a fireball's step, at once in the game): RoomSession ORs them into
    // the player's hit effect bits (GameState's combat.hit_effect) before :42 and clears them
    uint8_t render_bits = 0;
};

// The heightmap word at cell (x, y) of the room's map space (RoomMap::GetHeightmapCell): bits 8-11
// the floor's level, bits 12-15 its properties, bits 0-7 its type
using HeightmapCells = std::function<uint16_t(int x, int y)>;

// The box the game works out for a sprite at cell (x, y), position (sub_x, sub_y) within it, from
// its size, height, z and graphic (CalcSpriteHitbox, loadroomsprites.asm:605-652); also its
// centre and ground word
void CalcSpriteHitbox(SpriteBody& body, int x, int y, int sub_x, int sub_y, const HeightmapCells& heightmap,
                      const CollisionRules& rules);
// Parks a sprite out of the room (MoveSpriteOffscreen, enemyaicommon.asm:9-16): X, Y and the high
// bytes of its centre and its box's x range at $7F
void MoveSpriteOffscreen(SpriteBody& body);
// Parks a sprite as the room's flag tables hide it (HideSprite, enemyaicommon.asm:20-22): SF_HIDDEN,
// then MoveSpriteOffscreen
void HideSprite(SpriteBody& body);
// A sprite the player carries or is picking up follows them (UpdateCarriedSpritePos,
// spritebehaviours.asm:2471-2504): carried (SF_CARRIED), its box's top at the player's head and its
// z under it, facing as they do (unless its graphic is keeps_facing_graphic: -1 for none), at their
// cell, centre and box along x and y, on their ground, standing on them (SpriteUnderneath 0);
// grabbed (SF_GRABBED), on what they stand on
void UpdateCarriedSpritePos(SpriteList& list, int self, int keeps_facing_graphic);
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
// A sprite's jump, if one is under way (ProcessSpriteJump, spritebehaviours.asm:2452-2465): its count
// so far, or none and JumpRate bit 7 set (a behaviour script's Jump, the frame before), which this
// clears as the jump starts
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
// :41, z half alone: each sprite standing on a jumping sprite rises with it (MoveSpritesWithPlatforms'
// MoveSpriteWithPlatformZ, spritebehaviours.asm:2338-2361, :2407-2422); for tests of it
void MoveSpritesWithPlatformsZ(SpriteList& list);
// :41 Each sprite but the player, in list order, first put back in the player's hands if they carry
// it (UpdateCarriedSpritePos: keeps_facing_graphic as there), then carried by what it stands on
// (MoveSpritesWithPlatforms, spritebehaviours.asm:2338-2422): a step the way the sprite under it walked this frame (its walk
// bits), at its speed & $0F, as MoveSprite takes it (walls and sprites may stop it; riding, it walks
// nowhere), unless it is frictionless or that speed is 0; then up with it if it is jumping, unless
// carried. passes_player_command: MoveToTargetPosition's command byte, if the program has it: a rider
// that isn't hostile and whose script is on it (its behaviour_param's low byte, the live BehavCmd)
// passes the player, as any step of it does (ApplyContactDamage, :232-238). player_hurt:
// g_PlayerHurtTimer is running (SpriteStepOptions::player_hurt)
void MoveSpritesWithPlatforms(SpriteList& list, const HeightmapCells& heightmap, PendingHit& hit,
                              int passes_player_command = -1, int keeps_facing_graphic = -1, bool player_hurt = false);

// A room's sprites' steps (spritebehaviours.asm), which their behaviour scripts take
// How a step may go (MoveSpriteForward's flags)
struct SpriteStepOptions
{
    bool no_clip = false;       // RF_NOCLIP (MoveSpriteForwardNoClip): through walls and sprites
    bool passes_player = false; // Its command is MoveToTargetPosition: a sprite that isn't hostile passes the player
    bool player_hurt = false;   // g_PlayerHurtTimer is running: a hostile sprite is stopped by the player, but doesn't hit
    // (CB10) ApplyContactDamage's types (combat.yaml's contact section): a hostile mover of one of
    // burn_types that hits the player sets their RenderFlags bit burn_bit (PendingHit::render_bits);
    // a mover of pass_type passes another of it. None given: no burn, no pass.
    const std::vector<uint8_t>* burn_types = nullptr;
    uint8_t burn_bit = 0;
    int pass_type = -1;
};
// What stopped a step, if anything (MoveSpriteForward's carry, d7 and a0)
struct SpriteStep
{
    bool blocked = false;
    bool by_sprite = false; // A sprite stopped it (d7 $FF), else a wall
    int blocker = -1;       // The sprite it touched, if one did (stopped by it or not)
    // A wall stopped it: the high byte & $6F of the cell that did (MoveSpriteForward's d1, the
    // steering's ledge test)
    uint8_t wall = 0;
};
// A step of self's speed & $0F sixteenths towards direction (a FACING_* byte), as MoveSpriteForward's
// part for it moves a sprite (spritebehaviours.asm:122-437): its box's edge that way moves first,
// and the wall that way is looked at if that edge's bit 3 changes the way it moves (so a step of more
// than 8 can miss a cell, as in the game); then the first sprite in list order its box overlaps
// (CollisionDetect), which ApplyContactDamage lets it through or not. Stopped, the box goes back.
// Else its centre moves, its cell byte and ground word with it when the centre's bit 3 changes, and,
// unless it is riding, its walk bit for that way is set in its action and moved_dir_flags.
SpriteStep MoveSprite(SpriteList& list, int self, uint8_t direction, const HeightmapCells& heightmap, PendingHit& hit,
                      const SpriteStepOptions& options = {});
// A step the way self faces (MoveSpriteForward and MoveSpriteForwardNoClip, :100-121)
SpriteStep MoveSpriteForward(SpriteList& list, int self, const HeightmapCells& heightmap, PendingHit& hit,
                             const SpriteStepOptions& options = {});
// Whether the heightmap stops self's box at its edge towards direction (CheckSpriteWallNE, SE, SW and
// NW, collision.asm:253-333): a cell along that edge whose high byte & $6F (its level, and the NPC
// and player barriers) is above z >> 4, never where self's ground is a raft track
bool CheckSpriteWall(const SpriteList& list, int self, uint8_t direction, const HeightmapCells& heightmap);
// The same, with the high byte & $6F of the first cell along that edge that stops it (CheckSpriteWall*'s
// d0); -1 if none does
int FindSpriteWall(const SpriteList& list, int self, uint8_t direction, const HeightmapCells& heightmap);
// Whether mover's step passes through other, which it touches (ApplyContactDamage,
// spritebehaviours.asm:197-238): a hostile mover never does, and one that touches the player hits
// them (unless they're hurt: options.player_hurt), the hit's code its direction; any other passes
// only the player, and only with options.passes_player. (Not done yet, both for projectiles, which
// only enemy AI spawns: Gola's fireballs passing each other, and a fireball's hit being magic,
// RF_HIT_MAGIC. Both need the entity types the game's code names.)
bool ApplyContactDamage(const SpriteList& list, int mover, int other, PendingHit& hit, const SpriteStepOptions& options);
// A sprite standing on a pit's floor, with gravity, is parked out of the room (DespawnSpriteInPit,
// spritebehaviours.asm:2429-2448: the floor type under its centre a pit, FallRate's no-gravity bit
// clear, and z at its cell's level): whether it was
bool DespawnSpriteInPit(SpriteList& list, int self);

// A room's sprites' vertical moves (spritebehaviours.asm:1503-1714), which their behaviour scripts
// take. Rising and sinking test other sprites alone (the heightmap has no ceilings); only the move
// down to the floor looks at the heightmap.
// Whether self's box, just moved up or down, is blocked by another sprite (CheckZMoveCollision,
// :1582-1605): the first CollisionDetect finds (solid, not standing on self). A hostile mover that
// meets the player crushes them, whatever its strength: g_PlayerPendingHit $80 and its strength.
// (CB12B) A hostile sprite of pass_type meeting another of it passes (_zcFireball: Gola's fireballs,
// combat.yaml's contact.z_pass_type; -1: none passes).
bool CheckZMoveCollision(const SpriteList& list, int self, PendingHit& hit, int pass_type = -1);
// A step of self's Speed byte down, towards the floor (MoveSpriteDownToFloor, :1688-1713): undone
// if it takes z below 0, if a sprite blocks it, or if it goes below the highest heightmap floor under
// the box (as high as z before the step); else the fall bit is set. Whether it landed (the step
// undone): z then stays where it was, a step above the floor unless the step is 1 or fits exactly.
bool MoveSpriteDownToFloor(SpriteList& list, int self, const HeightmapCells& heightmap, PendingHit& hit, int pass_type = -1);
// Whether self may be where its box is (ValidateSpritePosition, gravity.asm:241-265): no solid sprite
// overlaps it (CheckForCollision), no cell under it is a barrier to it, and no floor under it is above
// its z. The floor's threshold (d7's low byte from ROM $FF, its high byte CheckForCollision's slot
// count, at least $100 here since self is past the player) is above every floor ($F0 at most):
// every floor counts, in every release.
bool ValidateSpritePosition(const SpriteList& list, int self, const HeightmapCells& heightmap);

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
