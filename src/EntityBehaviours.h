#ifndef _ENTITY_BEHAVIOURS_H_
#define _ENTITY_BEHAVIOURS_H_

#include "ActionRules.h"
#include "BehaviourProgram.h"
#include "EntityTypes.h"
#include "GameRandom.h"
#include "RoomGraphics.h"
#include "SpriteCollision.h"
#include "TickJournal.h"
#include "TileSwaps.h"
#include "combat/EnemyDamage.h"
#include "combat/Spawn.h"
#include "world/World.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace combat
{
    struct PlayerDamageRules;
    struct StatusRules;
}

// A room entity's behaviour script, as the game keeps it in the entity's sprite struct: where it is
// in the program (BehaviourProgram) and the command there, with the byte after it, which the
// commands count down in place
struct BehaviourState
{
    // (M0) BehaviourLUTPtr cleared (clr.l: a corpse made loot, combat.asm _dropFinish), which points
    // at no script
    static constexpr uint32_t NO_SCRIPT = 0xFFFFFFFF;
    uint32_t ptr = 0;  // BehaviourLUTPtr: a byte offset in the program, or NO_SCRIPT
    uint8_t cmd = 0;   // BehavCmd
    uint8_t param = 0; // BehavParam
    // Why the engine no longer runs it (the game would run on): it reached a command the engine
    // doesn't run yet (UNSUPPORTED: it stays there for good, standing), or a record that goes on out
    // of the program, before its first script or past its last (END: likewise, on that record); or
    // this frame's tick went round a loop that would hang the game (LOOP: the tick was undone; tried
    // again next tick); or its Lua failed (FAULT: a Lua condition's call raised an error, ran past its
    // budget or returned no boolean; its writes undone, it stays there for good, standing)
    enum class Stop : uint8_t
    {
        NONE,
        UNSUPPORTED,
        LOOP,
        END,
        FAULT,
    };
    Stop stopped = Stop::NONE;
    bool left_before = false; // END: it went before the first script (else past the last)
    // A command this frame reset its pose (RefreshSpriteFacing's AC_FRAME_DIRTY): for UpdateFrames
    bool refresh_pose = false;
    // ResetToInitParams ran this frame: TileSource's flip or'ed with the one it spawned with
    // (:1875-1877), whether its spawn was free or not
    bool spawn_flip = false;
    // ResetToInitParams this frame found its spawn free and started its animation over:
    // AnimationIndex and AnimationFrame 0, PrevAction $FFFF, AnimCtrl as it spawned (its
    // AC_FRAME_DIRTY clear: a pose reset earlier in the tick is dropped)
    bool restart_animation = false;
    // FlashSpinAppear or FlashSpinDisappear this frame turned it and posed it for its facing as it
    // would spawn (SetSpriteRotationAnimFlags)
    bool rotation_pose = false;
    // EB_SpecialAnimation posed it this frame (AnimationIndex / 4, AnimationFrame / 4, then
    // RF_LAYOUT_DIRTY): shown as it is until its own animation moves it on
    std::optional<std::pair<uint16_t, uint16_t>> special_pose;
    // What the commands keep in the sprite struct besides (ClearSpriteTable's zeros as the room
    // loads; ResetToInitParams leaves them): SetTargetPosition's target (TargetX, TargetY: a centre,
    // in sixteenths), and the repeat block's count and start (RepeatCount, RepeatPtr: a byte offset
    // in the program)
    uint16_t target_x = 0;
    uint16_t target_y = 0;
    uint8_t repeat_count = 0;
    uint32_t repeat_ptr = 0;
    // The BehavParam:BehavCmd word (move.w BehavParam), which is 0 for a script that has stopped
    // (Pause 0, or behaviour 0's)
    uint16_t Word() const { return static_cast<uint16_t>(param << 8 | cmd); }
};

// The room's entities' behaviour scripts, as the game loads them when the room loads (InitialiseSprites,
// loadroomsprites.asm:193-203, :432-441; LoadSpriteBehaviour, loadspritebehaviour.asm:38-57) and runs
// them each frame (UpdateEntities, playerstats.asm:176-200; RunEnemyAI's dispatch, enemyaidispatch.asm:7-29;
// OnTick and ProcessNextCmd, spritebehaviourjumptable.asm:7-121; the commands, spritebehaviours.asm).
// Entities run in room order, every one of them (no 15-entity cap), each against the others' bodies
// as they are by then.
//
// The commands run are the movement and turning ones: Pause, MoveTimed, the turns and set-directions
// (to a facing, clockwise, anticlockwise, round, at random, immediate or not), MoveRelative,
// GoToInstruction, MoveUntilCollision, Freeze and the SetSpeed commands, Enable/DisableRotation,
// MoveRandomTime, MoveNoClip and UpdateSpriteFacing; and those that move an entity up and down or
// put it somewhere: Jump (the jump itself is ResetSpriteActions' next frame), Enable/DisableGravity,
// MoveUp/DownRelative, MoveUp/DownTimed, MoveUp/DownAbsolute, MoveUp/DownUntilCollision,
// MoveUpToInitPos, MoveToXYPosImmediate, MoveToZPosImmediate and ResetToInitParams; and those of
// BehaviourCommands.cpp: the repeat blocks, steering to a target, following and fleeing the player,
// showing, hiding and despawning, hostility, another sprite's speed and hostility, walking
// backwards, the flashes and PlaySound; and those of BehaviourPlayback.cpp: the controller
// playback's (PlaybackInput, ResetPlayback, LockPlayerInput) and RotatePlayer. Not done yet (the
// engine's, each logged once, the entity standing where it is):
// - any other command: the entity's script stops there for good (Stop::UNSUPPORTED), though the start
//   of its tick (the pit) still runs each frame, as the game's does;
// - enemy AI (API 10): an entity whose InitInteractFlags say hostile (as it spawned, or as
//   MakeHostile and MakeNonHostile since changed them, read each tick) and whose type, as it is
//   each tick, has enemy AI (BehaviourData's enemy_ai_types, the game's EnemyTable) runs its AI's
//   routine (enemy_ai_routines) in the session's Lua, not its script (the routine's on_tick runs
//   the script); a routine the archive has no body for isn't run yet: such an entity stands
//   (logged once). (A hostile one whose type has none runs its script, as in the game.)
// - a chain of commands that never reaches one that ends the tick hangs the game: here a tick that
//   runs any record more than LOOP_VISITS times with the same repeat count (EntityBehaviours.cpp: a
//   repeat block's rounds all run) is undone, the entity standing as it was (Stop::LOOP), and is
//   tried again next frame;
// - a script that goes on out of the program (a goto before the first script, or on past the last
//   one's end) runs the bytes there in the game: it stops there (Stop::END).
// Entities that have no body for want of their sprite (RoomEntities::GetBody: parked) run nothing,
// where the game would run them. The game takes a sprite whose X cell byte is $7F as parked, and
// one whose X byte is $80 or more as the end of its sprite list (UpdateEntities, UpdateFrames and
// MoveSpritesWithPlatforms stop there, for it and every later sprite): only a walk out of the
// room's map can take an entity there (through walls, MoveNoClip). The engine's cells aren't bytes
// (rooms may be bigger than the game's): such an entity, and those after it, run on. An end the
// game writes (UnlockDoor's $FFFF, a cutscene's X write with bit 7) is SpriteBody::list_end, where
// UpdateEntities and the other walks that test for the end stop, as the game's do.
class ControllerPlayback;
class FlagSet;
struct InputPlaybackRules;
class PlayerControl;
struct GameState;
struct SpawnRecord;
namespace script
{
    class ScriptHost;
    class ScriptSession;
}
namespace cond
{
    class Table;
}

class EntityBehaviours
{
public:
    // (Defined below)
    enum class Flow : uint8_t;
    struct Context;
    // A handler for a command the engine doesn't bind yet, by liblandstalker's name and its record's
    // size: for tests (the scenario harness's WaitForCondition, until the condition evaluator exists)
    struct ExtraBinding
    {
        std::string name;
        uint8_t size = 0;
        Flow (*run)(Context&) = nullptr;
    };
    struct Data
    {
        std::shared_ptr<const BehaviourData> behaviours;
        // Which entities are items (EntitySpawnRules::first_item_type), and the types' names, for
        // messages
        std::shared_ptr<const EntitySpawnRules> rules;
        std::shared_ptr<const EntityTypes> types;
        // Each message once
        std::function<void(const std::string&)> log;
        // The carry's code values (entities/player_actions.yaml): the carried objects' commands
        // (Item, ThrownObject, PutDownObject, SpecialAnimation) and UpdateCarriedSpritePos; null,
        // those commands aren't run and a carried sprite keeps its own facing
        std::shared_ptr<const ActionRules> actions = nullptr;
    };
    // (CB12A) A pose as the game's words have it: AnimationIndex and AnimationFrame (4 times the
    // pose's animation and frame: SpritePose's), and TileSource's TS_HFLIP
    struct AiPose
    {
        uint16_t animation = 0;
        uint16_t frame = 0;
        bool hflip = false;
    };
    struct Entity
    {
        BehaviourState state;
        uint16_t type = 0;              // RoomEntity::type (Dialogue & $3FF)
        bool enemy_ai = false;          // Its type has enemy AI
        // (API 10) Its enemy AI's tick failed (a fault, or what the engine doesn't keep): it stands
        // until the room is entered again (its writes that tick undone; logged)
        bool ai_stopped = false;
        // Its body as it spawned (_saveInitState, loadroomsprites.asm:524-537: in InitialiseSprites,
        // before CheckFlags hides any), which ResetToInitParams and MoveUpToInitPos go back to: InitX,
        // InitY, InitSubX and InitSubY (a sprite the flag tables hid: where the room has it; one the
        // item rules hid: X $7F), InitRotAndSize (facing, size and Height), InitAnimCtrl's
        // SpriteGraphic, InitInteractFlags (whose IF_HOSTILE MakeHostile and MakeNonHostile change),
        // InitZ, InitCombatFlags, InitGoldOrChestCont (SpriteBody::gold as it spawned) and
        // InitDialogue's type (SpriteType: the type it spawned as, which a room action's retype, run
        // after, leaves). (The rest of what the game saves there, the palette and the dialogue, no
        // command changes yet. Its MaxHealth is the body's.)
        struct Spawn
        {
            int cell_x = 0;
            int cell_y = 0;
            uint8_t sub_x = 0;
            uint8_t sub_y = 0;
            uint8_t facing = 0;
            uint8_t size = 0;
            uint8_t height = 0;
            uint8_t graphic = 0;
            uint8_t interact = 0;
            uint16_t z = 0;
            uint8_t combat = 0;
            uint8_t gold = 0;
            uint16_t type = 0;
        };
        Spawn spawn;
        // What CheckPickUpEntity's grab saved (_puGrab: SavedBehaviourLUTPtr, SavedBehavParam,
        // SavedBehavCmd, SavedSpeed), which a thrown or put-down object's command puts back as it
        // settles; and the engine's stop with them (a script stopped where it was picked up stays so)
        struct Saved
        {
            uint32_t ptr = 0;
            uint8_t param = 0;
            uint8_t cmd = 0;
            uint8_t speed = 0;
            BehaviourState::Stop stopped = BehaviourState::Stop::NONE;
        };
        Saved saved;
        // InitInteractFlags bit 7: hostile as UpdateEntities reads it each tick (RunEnemyAI's)
        bool InitiallyHostile() const { return spawn.interact & SpriteBody::IF_HOSTILE; }
        // (CB7) AnimCtrl's AC_FRAME_DIRTY as ProcessDeadEnemies' _dropCommon left it before this
        // frame's UpdateEntities (LoadSprites clears it after): EB_Loot does nothing that tick
        bool loot_frame_dirty = false;
        // (CB9) Its script as it spawned (InitBehaviourLUTPtr, InitBehavParam: the room's load's, as
        // Reset takes it), which CheckRespawnGhost loads again
        BehaviourState init_script;
        // (CB9) AnimCtrl's AC_FRAME_DIRTY as FinishGhostRespawn sets it (ori.b #(1<<AC_FRAME_DIRTY)),
        // which the ghost's B routine reads (its materialise): until the frame's draw (LoadSprites:
        // TakeAnimationRestart). The engine's own frame marks (RoomEntities) aren't the AI's to read.
        bool ai_frame_dirty = false;
        // (CB12A) The enemy AI's pose writes this frame (World::RotationPose, the animation and
        // animation_frame fields), which the frame's draw takes after the entities' sync (TakeAiPose);
        // and RepeatPtr's high word as the AI last wrote it (repeat_word: Zak's commit height), kept
        // apart from its script's repeat place (BehaviourState::repeat_ptr, a place in the program)
        std::optional<AiPose> ai_pose;
        uint16_t ai_repeat_word = 0;
        // (CB12B) TileSource's word as a spawn (SpawnSmallProjectile's, _spawnFireball's) or the AI
        // (tile_source: Zak's, Nole's axes) last wrote it: its palette line is the room's lists'
        // (SpawnHooks::set_line), its TS_HFLIP the pose's; none for a room's sprite (its line the
        // room's lists', its tiles' VRAM place the engine's own)
        std::optional<uint16_t> ai_tile_source;
    };

    EntityBehaviours() = default;
    // extra: handlers for commands the engine doesn't bind yet, for tests, tried after the engine's
    // own, so a command the engine binds keeps its handler (the extra one then unused, logged once)
    explicit EntityBehaviours(Data data, const std::vector<ExtraBinding>& extra = {});

    bool HasData() const { return data.behaviours != nullptr; }
    // The scripts the room's entities load as InitialiseSprites spawns them, one for each of
    // room.entities, in room order (LoadSpriteBehaviour, loadroomsprites.asm:193-206, :407-409,
    // :432-441): an item whose behaviour's low byte is 0 the spawn rules' item behaviour (unless that
    // is 0, which the game takes as none: its own then); each that loads the spawn rules' stagger
    // behaviour has the stagger, 0 as the room loads, taken off its param, and the stagger steps on. A
    // behaviour the program hasn't stops at once (Stop::END), logged. rules: which entities are items
    // (null: none).
    static std::vector<BehaviourState> LoadSpawnScripts(const BehaviourData& behaviours, const EntitySpawnRules* rules,
                                                        const RoomGraphics& room,
                                                        const std::function<void(const std::string&)>& log);
    // (Cutscene343, the chicken toss) CSA_0157's piece for one slot (dialogueactions.asm, CSA_0157's
    // _c0157Scan): entity index's body back where it spawned (InitX:InitY, InitSubX:InitSubY,
    // InitRotAndSize:InitHeight and InitZ over X:Y, SubX:SubY, RotationAndSize:Height and Z; a $7F
    // cell parks it again as the room had it), its box worked out again (CalcSpriteHitbox), then
    // ValidateSpritePosition of entity self, the cutscene's caller (a5), not of the body moved. Nothing
    // else of it changes: its script, speed, flags, action, fall and floor stay. YES: self's place is
    // valid. NO: it isn't. NO_SCAN_ENDS: it isn't because self's box overlaps the player:
    // CheckForCollision leaves d7, CSA_0157's loop counter, at the player's offset 0 (a collision
    // with another sprite leaves its offset, a floor's block CheckForCollision's count over ($FF).w's
    // byte: never 0 past the player), so the dbf after that slot ends the scan.
    enum class Placed : uint8_t
    {
        NO,
        YES,
        NO_SCAN_ENDS,
    };
    static Placed PlaceAtSpawn(SpriteList& bodies, std::size_t index, const Entity::Spawn& spawn, std::size_t self,
                               const HeightmapCells& heightmap, const CollisionRules& rules);
    // The room's entities take their scripts and their spawn (Entity::Spawn) from their records as the
    // room's load left them (RoomEntities::Spawn, then CheckFlags' passes), one for each body after the
    // player's (bodies: up to the end of the sprite list, RoomEntities::Place). Each body's
    // behaviour_param is its script's word.
    void Reset(const RoomGraphics& room, const std::vector<SpawnRecord>& records, SpriteList& bodies);
    void Clear();
    // UpdateEntities (gameloop.asm:37), unless frozen: each entity's tick, in room order. bodies, hit
    // and random as RoomSession has them at that point of the frame; rules the release's, for the
    // boxes the teleports work out again (CalcSpriteHitbox); vblank the frame count's low byte
    // (g_VBlankCounterLow), which the steering's fallback reads.
    //   An entity's command may stop the game inside UpdateEntities (EB_Item's GainItem: its text,
    // CarryHost::StartedSequence): the run then stops after it, and its index is returned; the
    // caller runs the sequence's frames and then the rest, from first = that index + 1 (the sounds
    // of the part before already taken, the tile swaps kept). Otherwise nullopt.
    std::optional<std::size_t> Run(SpriteList& bodies, const HeightmapCells& heightmap, GameRandom& random, PendingHit& hit,
                                   const CollisionRules& rules, uint8_t vblank = 0, std::size_t first = 0);
    //   A command that starts a cutscene action (_runScript: StartLoCutscene, StartHiCutscene) holds
    // the frame inside UpdateEntities, at its entity, in its tick, its record not done
    // (Flow::SUSPEND): Run stops there too and returns its index, and GetSuspended says which
    // cutscene. The tick so far is kept (its journal's undo ends there: a loop after the cutscene is
    // undone only back to it). Once the cutscene has run, Resume goes on as the handler returns:
    // NORMAL, ProcessNextCmdImmediately_2 (the record done, the entity's next commands in the same
    // tick, the same-tick guard counting afresh), then the entities after it (Run's result: nullopt,
    // or the index of one that stopped the game again); ABANDON, the four pops (the record kept, to
    // run again on the next frame; the entities after it don't run on this one).
    //   PrintText ($59, EB_PrintText) holds the frame likewise, for ReloadTextbox's frames and the
    // string's instant print (Kind::PRINT_TEXT, string its main string): Resume then goes on past
    // its 3-byte record (LoadNextCmd(3), ProcessNextCmd).
    //   Both hold an enemy AI's tick too, where the script's tick runs inside it (e:on_tick: its Lua
    // waits, ScriptHost::CallAi's HELD): Resume goes on with the script's tick, then with the AI's
    // from its on_tick, then with the entities after it. place is the entity whose turn in
    // UpdateEntities it is (what Run and Resume return): index, but for an AI that ticks another
    // entity's script. ABANDON (and a room's load) ends the AI's tick there. Not held, but refused as
    // a command the engine doesn't run: one in $2B's tick (RunSpecialAi), outside UpdateEntities
    // (RunEnemyAiB), or where the AI's Lua can't wait (on_tick in a coroutine of its own).
    struct Suspended
    {
        enum class Kind : uint8_t
        {
            CUTSCENE,
            PRINT_TEXT,
        };
        std::size_t index = 0;
        uint16_t cutscene = 0;
        Kind kind = Kind::CUTSCENE;
        uint16_t string = 0;
        std::size_t place = 0;
    };
    const std::optional<Suspended>& GetSuspended() const { return suspended; }
    enum class ResumeMode : uint8_t
    {
        NORMAL,
        ABANDON,
    };
    // same_frame: the cutscene took no frame (it ended in the frame it started): the tick goes on in
    // the same frame, so the same-tick guard's counts carry on (a script that loops back to a
    // zero-frame cutscene hangs the game in that frame: it trips LOOP_VISITS, as any loop would)
    std::optional<std::size_t> Resume(ResumeMode mode, SpriteList& bodies, const HeightmapCells& heightmap, GameRandom& random,
                                      PendingHit& hit, const CollisionRules& rules, bool same_frame = false);

    // What the carried objects' commands ask of the player's actions (PlayerActions): EB_Item's
    // shop routines and the carry's end. Not owned; null, a carried item's Item does nothing.
    class CarryHost
    {
    public:
        virtual ~CarryHost() = default;
        // RunShopItemPickUp (RunShopItemPutDown) for entity index, the item it holds: then after
        // runs, with whether the item was used up (g_ShopItemId negative), once what the routine
        // shows is over (at the end of the sequence it starts, if it starts one)
        virtual void ShopItemPickUp(std::size_t index, uint8_t item, std::function<void(bool used_up)> after) = 0;
        virtual void ShopItemPutDown(std::size_t index, uint8_t item, std::function<void(bool used_up)> after) = 0;
        // The carried item was used up (EB_Item): the carry over (g_CarryPhase and
        // g_CarriedEntity cleared), the player's head lower by lower
        virtual void EndCarry(uint16_t lower) = 0;
        // g_SwordButtonMask
        virtual void SetButtonLatch(uint8_t latch) = 0;
        // Whether a sequence has started that stops the game (the last call's)
        virtual bool StartedSequence() const = 0;
        // (CB7) EB_Loot's pick-up of a dropped item by the player: GetItem (the room's Life Stock
        // sold flag), then the found string (FlushDMACopyQueue, SetUpTextbox, PrintString,
        // SetUpTextDisplay: a sequence that stops the game), then after. Without a host, after at once.
        virtual void LootItem(std::size_t index, uint8_t item, std::function<void()> after)
        {
            (void)index;
            (void)item;
            after();
        }
    };
    void SetCarryHost(CarryHost* host) { carry_host = host; }
    CarryHost* GetCarryHost() const { return carry_host; }
    // The carry's writes to an entity (CheckPickUpEntity's grab, _carryUpdate's put-down and
    // throw): its behaviour's state saved (Entity::Saved, with the body's speed); its
    // BehavParam:BehavCmd word set (the program's pointer kept, the engine's stop cleared)
    void SaveBehaviour(std::size_t index, uint8_t speed);
    void SetWord(std::size_t index, uint16_t word, SpriteList& bodies);
    // (CB7) The enemies' side of combat (combat::EnemyDamage): its rules, for EB_Loot ($2D Loot)
    // and EB_ThrownObject's hit (null: a drop stands, logged, and a thrown object hits nothing)
    void SetEnemyDamage(std::shared_ptr<const combat::EnemyDamageRules> rules) { enemy_rules = std::move(rules); }
    const combat::EnemyDamageRules* GetEnemyDamage() const { return enemy_rules.get(); }
    // HandleAttack's and ProcessDeadEnemies' writes to entity index (at :34, outside UpdateEntities):
    // LoadSpriteBehaviour (the script's offset and the length before it: EnemySlots::Load), its
    // Dialogue (the corpse's retype: the type, its enemy AI with it), InitInteractFlags' hostility,
    // EB_Loot's frame mark (Entity::loot_frame_dirty), and RunEnemyAI_B (_MummyRevive's: see
    // RunSpecialAi's interim)
    combat::EnemySlots::Load LoadBehaviourNow(std::size_t index, uint16_t behaviour, SpriteList& bodies);
    void SetEntityType(std::size_t index, uint16_t type);
    void SetInitHostile(std::size_t index, bool hostile);
    void MarkLootFrameDirty(std::size_t index);
    // (M0) The corpse's clr.l BehaviourLUTPtr (_dropFinish): its script position gone (NO_SCRIPT)
    void ClearScriptPosition(std::size_t index);
    void RunEnemyAiB(std::size_t index, SpriteList& bodies);
    // Whether EB_SpecialAnimation posed entity index this frame (BehaviourState::special_pose),
    // which this clears: after the frame's Sync
    std::optional<std::pair<uint16_t, uint16_t>> TakeSpecialPose(std::size_t index);
    // (API 10) The enemy AI's kit (EngineWorld's World::LoadBehaviour and OnTick, on an AI's own
    // entity or another's): LoadSpriteBehaviour (loadspritebehaviour.asm:38-57) for entity index,
    // and OnTick inside the entities' run (its behaviour script's tick now: a tick inside the AI's,
    // its writes kept in the run's journal, so that the AI call's undo takes them back too). Throws
    // world::Refused for OnTick outside a run, or nested past MAX_AI_DEPTH. may_hold: the caller can
    // wait for a cutscene or a text the script starts (the AI's own tick: see Suspended); true if one
    // holds the tick, else the command is refused.
    void AiLoadBehaviour(std::size_t index, uint16_t behaviour);
    bool AiOnTick(std::size_t index, bool may_hold = false);
    // (API 13, CB9) ValidateSpritePosition (gravity.asm:241-265) for entity index as its body stands,
    // inside the entities' run (its heightmap): an ambusher's rise, a mimic's leap. Throws
    // world::Refused outside a run.
    bool AiPositionValid(std::size_t index) const;
    // (API 13, CB10) The casters' kit inside the entities' run (throws world::Refused outside one).
    // AiSpawnProjectile: SpawnSmallProjectile for entity index (combat::SpawnRules: a free slot
    // among the first spawn.slots, FindFreeSpriteSlot's: one past the room's entities is appended,
    // a despawned one ($7F7F with SF_HIDDEN) reused), InitSpawnedSprite's set-up and its script
    // loaded, the room's other lists told (SpawnHooks); false when every slot is taken. The appended
    // entity is ticked later in the same run, as the game's UpdateEntities reaches it.
    // AiTeleportBesidePlayer: TeleportBesidePlayer (whether ValidateSpritePosition took the place).
    // AiCalcHitbox: CalcSpriteHitbox for its body as it stands (X, Y, SubX, SubY and Z).
    bool AiSpawnProjectile(std::size_t index, uint8_t kind, uint16_t strength);
    // (CB11) _SpawnChargeProjectile's FindFreeSpriteSlot and InitSpawnedSprite (combat.asm:536-577,
    // spritebehaviours.asm:2509-2560), at HandleAttack, outside the entities' run: the slot as
    // AiSpawnProjectile finds it, set up as spawn says (no hostility, no invincibility: what a
    // reused slot held besides stays), its script loaded, the room's lists told; the entity's
    // index, none when every slot is taken
    std::optional<std::size_t> SpawnChargeProjectile(const combat::EnemySlots::ChargeProjectile& spawn, SpriteList& bodies,
                                                     const HeightmapCells& heightmap, const CollisionRules& rules);
    bool AiTeleportBesidePlayer(std::size_t index, uint16_t height);
    void AiCalcHitbox(std::size_t index);
    // LoadProjectilePalette's entry (1-based) into the sprites' palettes (SpawnHooks::
    // projectile_palette), kept for the AI call's undo; the room's load's palettes (0) until then
    void AiProjectilePalette(uint8_t entry);
    uint8_t GetProjectilePalette() const { return projectile_palette; }
    // (CB10) The spawns' rules (null: SpawnProjectile and TeleportBesidePlayer refused, logged;
    // no burn, no pass)
    void SetSpawnRules(std::shared_ptr<const combat::SpawnRules> rules) { spawn_rules = std::move(rules); }
    // The most spawn slots the data may give (combat.yaml's spawn.slots: the RAM's Sprite1-15), for
    // which the room keeps room in its lists
    static constexpr std::size_t SPAWN_SLOTS = 15;
    const combat::SpawnRules* GetSpawnRules() const { return spawn_rules.get(); }
    // (CB10) What a spawn asks of the room (RoomSession's): InitSpawnedSprite's lookups for a type
    // (LookupSpriteGfxIndex's SpriteGraphic, GetSpriteDims' size and Height; none: not in the
    // entity types); the room's other lists made to hold entity index as spawned (with its
    // palette line), or put back as they were before (undo); LoadProjectilePalette's entry
    struct SpawnLook
    {
        uint8_t graphic = 0;
        uint8_t size = 0;
        uint8_t height = 0;
    };
    struct SpawnHooks
    {
        std::function<std::optional<SpawnLook>(uint16_t type)> look;
        std::function<void(std::size_t index, int line, bool undo)> spawned;
        std::function<void(uint8_t entry)> projectile_palette;
        // (CB12B) A CRAM word written (its entry 0-63, the colour): the colour it replaced, for the
        // undo; LoadPal3Low's colours (ProjectilePalette2) loaded into line 3's 2-5, or (false: the
        // undo) not; entity index's palette line (TileSource bits 13-14) as the room's lists have it,
        // and a write of it
        std::function<uint16_t(uint8_t entry, uint16_t colour)> cram;
        std::function<void(bool loaded)> pal3_low;
        std::function<int(std::size_t index)> line;
        std::function<void(std::size_t index, int line)> set_line;
        // (EB fix-up) CheckRespawnGhost's _genFound: entity index is back as the room placed it (its
        // Init* fields: InitSpriteGraphic, InitDialogue, InitTileSource's line), so the room's lists
        // draw it as that again, not as a spawn that took its slot while it was hidden
        std::function<void(std::size_t index)> respawned;
    };
    void SetSpawnHooks(SpawnHooks hooks) { spawn_hooks = std::move(hooks); }
    const SpawnHooks& GetSpawnHooks() const { return spawn_hooks; }
    // (CB12A) The pose entity index stands in as the last frame's draw left it (pose), and
    // SetSpriteRotationAnimFlags' pose for a way (0-3: NE, SE, SW, NW) with IF_NO_ROTATE as given,
    // from a pose (rotation: the pose, and whether it is its graphic's ambush pose, which sets AIState
    // and CombatFlags too): RoomEntities' (RoomSession sets them)
    struct PoseHooks
    {
        std::function<AiPose(std::size_t index)> pose;
        std::function<std::pair<AiPose, bool>(std::size_t index, uint8_t way, bool no_rotate, const AiPose& from)> rotation;
        // (API 16) Entity index's AnimFlags, and their write; the appearances of two entities exchanged
        // (RoomSession::SwapAppearance: their bodies' part and their types here with them)
        std::function<uint8_t(std::size_t index)> anim_flags;
        std::function<void(std::size_t index, uint8_t flags)> set_anim_flags;
        std::function<void(std::size_t a, std::size_t b)> swap;
    };
    void SetPoseHooks(PoseHooks hooks) { pose_hooks = std::move(hooks); }
    const PoseHooks& GetPoseHooks() const { return pose_hooks; }
    // (CB12A) The enemy AI's pose writes to entity index this frame (Entity::ai_pose), which this clears
    std::optional<AiPose> TakeAiPose(std::size_t index);
    // (API 14, CB12B) The bosses' kit, inside the entities' run (throws world::Refused outside one).
    // AiSpawnSprite: Ifrit's and Gola's _spawnFireball for entity index (world::World::SpriteSpawn):
    // the slot as AiSpawnProjectile finds it, X/SubX and Y/SubY from the fine words, the facing,
    // AttackStrength, Z, TileSource (its line the room's lists'), BehaviourLUTIndex, Speed, FallRate
    // $80 without gravity, InitSpawnedSprite's set-up, CF_INVINCIBLE and IF_HOSTILE; none when every
    // slot is taken. GetLastSpawned: the slot the last spawn (either) took this run.
    std::optional<std::size_t> AiSpawnSprite(std::size_t index, const world::World::SpriteSpawn& spawn);
    std::optional<std::size_t> GetLastSpawned() const { return last_spawned; }
    // AiScreenShake: ScreenShake's VBlanks (the spawn rules' screen_shake) owed, which the caller
    // steps g_RNG by now; the run stops after the entity (Run returns it), and the session shows
    // them frozen (TakeScreenShake: the frames owed, cleared), then runs the entities after it
    uint32_t AiScreenShake();
    uint32_t TakeScreenShake() { return std::exchange(shake_frames, 0); }
    // AiTileSwap: DoTileSwap of trigger (TriggerTileSwap, its map writes undone with the AI call's);
    // refused where the room has none (the game hangs)
    void AiTileSwap(uint8_t trigger);
    // AiWriteCram: a CRAM word (SpawnHooks::cram), the old one put back by the call's undo;
    // AiLoadPal3Low: LoadPal3Low (SpawnHooks::pal3_low), until the room's next load
    void AiWriteCram(uint8_t entry, uint16_t colour);
    void AiLoadPal3Low();
    // TileSource as the AI reads it (TS_HFLIP aside: the pose's), and its write (the line to the
    // room's lists)
    uint16_t AiTileSource(std::size_t index) const;
    void AiSetTileSource(std::size_t index, uint16_t word);
    // (CB9) RunEnemyAI_B outside UpdateEntities (_MummyRevive's jsr j_RunEnemyAI_B, ProcessDeadEnemies):
    // the type's B routine, then OnTick, with the run's parts given (RunEnemyAiB(index, bodies) without
    // them takes the interim). (CB13) what names the caller for the logs (CSA_0031's jsr: the dojo's).
    void RunEnemyAiB(std::size_t index, SpriteList& bodies, const HeightmapCells& heightmap, GameRandom& random, PendingHit& hit,
                     const CollisionRules& rules, const std::string& what = "_MummyRevive");
    // The behaviour command $2B (EB_RunSpecialAI: jmp j_RunEnemyAI_B, enemyaidispatch.asm) for
    // c's entity: its type's B routine (the AI's reset) then OnTick; a type without enemy AI,
    // OnTick twice (DispatchEnemyAI's own, then RunEnemyAI_B's). The tick ends there.
    Flow RunSpecialAi(Context& c);
    // The sounds the last Run's PlaySound commands queued (trap #0's sound commands, the game's ids),
    // in order: after the player's of the frame, which the game queues before UpdateEntities. Music
    // and its commands among them (below $41, or above $7A) aren't played yet: logged.
    const std::vector<uint8_t>& GetSounds() const { return sounds; }

    const std::vector<Entity>& GetEntities() const { return entities; }
    // MoveToTargetPosition's command byte, or -1 if the program hasn't it: a sprite that isn't hostile
    // and whose script is on it passes the player, whatever moves it (ApplyContactDamage)
    int GetPassesPlayerCommand() const { return move_to_target; }
    // Whether entity index's pose is to be reset this frame (see BehaviourState::refresh_pose), which
    // this clears
    bool TakePoseReset(std::size_t index);
    // Whether entity index's flip is to be or'ed with the one it spawned with this frame (see
    // BehaviourState::spawn_flip), which this clears: first
    bool TakeSpawnFlip(std::size_t index);
    // Whether entity index's animation started over this frame (see
    // BehaviourState::restart_animation), which this clears: before TakePoseReset's reset
    bool TakeAnimationRestart(std::size_t index);
    // Whether entity index is to be posed for its facing as it would spawn this frame (see
    // BehaviourState::rotation_pose), which this clears: after the frame's Sync, which brings its
    // facing
    bool TakeRotationPose(std::size_t index);

    // The game's flags the scripts read and write (SetFlag, ClearFlag, WaitForFlagSet and
    // WaitForFlagClear: g_Flags), the session's state's; nullptr for none: every flag then reads
    // clear, and a write is dropped (logged once). Not owned: it must outlive the scripts' runs.
    void SetFlags(FlagSet* flags) { this->flags = flags; }
    // What the scripts' Lua reads and writes besides the room (EngineWorld): the session's game
    // state (nullptr for none: Lua's reads of it are UNSUPPORTED), its Lua (nullptr: a Lua condition
    // faults, "the archive's Lua didn't load"; the host is made at its first need), the room's index
    // (game.room), the room's serial (counts the rooms entered: an entity's handle is the room's
    // only) and the track playing (game.music: g_BGM, 0 before any); and the player's controller
    // playback and the player (nullptr for none: the commands that start, lock or stop it, or turn
    // the player, stop the script there, Stop::UNSUPPORTED, logged; conditions can't read it). Not
    // owned: they must outlive the scripts' runs.
    struct Session
    {
        GameState* state = nullptr;
        script::ScriptSession* scripts = nullptr;
        uint16_t room = 0;
        uint32_t room_serial = 0;
        uint8_t music = 0;
        ControllerPlayback* playback = nullptr;
        PlayerControl* player = nullptr;
        // :42's ProcessPlayerDamage runs (RoomSession::SetPlayerDamage, with a state): the hurt
        // timer, the special animation and the damage bit are kept (world::PLAYER_STATUS,
        // DAMAGE_BIT); defence is Player_Defence (the armour worn's) then; hit is the player's
        // pending hit (Player::GetPendingHit), which Lua's player.queue_hit writes
        bool player_damage = false;
        uint16_t defence = 0;
        PendingHit* hit = nullptr;
        // Then also the damage rules, whose death Lua's player.faint runs (PlayerDeath)
        const combat::PlayerDamageRules* damage_rules = nullptr;
        // And the status rules, with them, whose AddStatusEffect Lua's game.inflict runs (none: the
        // status effects don't run, RoomSession::SetStatusRules)
        const combat::StatusRules* status_rules = nullptr;
        // (CB7) The enemies' damage runs (RoomSession::SetEnemyDamage): their CurrentHealth and
        // invincibility are kept (world::HEALTH)
        bool enemy_damage = false;
        // (CB9) The player takes no damage (RoomSession::SetPlayerDamageOff, play's default): the
        // drains' RemoveHealth (World::RemoveHealth) takes none either
        bool player_damage_off = false;
        // LoadSprites inside UpdateEntities (EB_RotatePlayer's jsr j_LoadSprites): the sprites
        // listed again as they are now, which a cutscene or text the same tick then shows; none,
        // only the dirty bits are cleared (behaviour::LoadSprites)
        std::function<void()> load_sprites = nullptr;
    };
    void SetSession(const Session& session) { this->session = session; }
    const Session& GetSession() const { return session; }
    // For the Lua hooks' world (EngineWorld outside a behaviour tick): the data, an entity's
    // state (MakeHostile's spawn interact flags), the journal of the writes, and the log (once
    // per key)
    const Data& GetData() const { return data; }
    Entity& GetEntity(std::size_t index) { return entities.at(index); }
    TickJournal& GetJournal() { return journal; }
    void LogOnce(const std::string& message, const std::string& key = {}) { Log(message, key); }
    // What TriggerTileSwap does (DoTileSwap): the room's swap for trigger applied to its map at once,
    // each cell it writes recorded in journal (so that a tick that is undone puts them back, see
    // LOOP_VISITS); false if the room has none, where the game hangs. With none set, no swap applies.
    using TileSwapper = std::function<bool(uint8_t trigger, TileSwapJournal& journal)>;
    void SetTileSwapper(TileSwapper swapper) { tile_swapper = std::move(swapper); }
    // The triggers of the tile swaps the last Run applied, in order
    const std::vector<uint8_t>& GetTileSwaps() const { return tile_swaps; }

    // For debugging: no script runs while frozen (UpdateEntities is skipped; the rest of the frame
    // runs). Not the game's.
    void SetFrozen(bool frozen) { this->frozen = frozen; }
    bool IsFrozen() const { return frozen; }
    // Entity index's script as it stands, for messages: "Behaviour548 command 2, TurnCCWImmediate,
    // param 0", and why it no longer runs
    std::string Describe(std::size_t index) const;
    // And, for one waiting on a condition (WaitForCondition), the condition's terms as they read
    // over bodies (the room's, as the next Run would have them) and the session: the debug view
    // (cond::Explain), "... WaitForCondition 19 PlayerAshoreAtHideoutRaft: player.y 0x22 [max 0x20] no ->
    // otherwise not met"
    std::string Describe(std::size_t index, const SpriteList& bodies) const;

    // The controller playback's softlock guard (PlaybackGuard, not the game's): a static walk of the
    // program from the record at `from` (BehaviourProgram::Walk) with the commands the engine runs
    // now. A record of a command it doesn't run, DespawnEntity, or a WaitForCondition whose
    // condition reads what features (world::Feature bits: EngineWorld's) lack, STOPs it (a Lua
    // condition goes on). ResetPlayback, and a PlaybackInput of a sequence that ends live (rules':
    // one past the table goes on, as the engine ignores it), RELEASE it. LockPlayerInput and a
    // PlaybackInput of a sequence that ends in a hold go on (LOCK: the lock is taken again), or
    // RELEASE it (TAKEOVER: an entity that takes the lock over); with REACH every playback command
    // goes on and only `target` RELEASEs it (an entity coming to a record).
    enum class WalkMode : uint8_t { LOCK, TAKEOVER, REACH };
    BehaviourProgram::WalkResult WalkLock(uint32_t from, WalkMode mode, uint32_t features, const InputPlaybackRules& rules,
                                          uint32_t target = 0) const;
    // For the guard: how often entity index comes to the record at `at` (its script run there, from
    // another record: a record run again as it goes on, a Pause counting down, isn't counted) from
    // the next Run on, until Unwatch (or another Watch)
    void Watch(std::size_t index, uint32_t at);
    void Unwatch() { watch.reset(); }
    int GetArrivals() const { return watch ? watch->arrivals : 0; }

    // The cutscene actions the commands StartLoCutscene ($4E: the param) and StartHiCutscene ($64:
    // $100 + the param) start (EB_StartLoCutscene, EB_StartHiCutscene: ProcessDialogueScriptAction),
    // as the session runs them (RoomSession: the cutscene runner). check: "" for a cutscene that
    // runs (the tick suspends inside the command: Flow::SUSPEND, see Suspended), else why it can't
    // (the script stops on the record, Stop::UNSUPPORTED, logged once: nothing of it runs); lock: what
    // the cutscene does to a playback lock, for WalkLock (the guard's walk). With no check (no
    // cutscenes, or a test's EntityBehaviours) the commands stop the script as an unbound one does;
    // with no lock, WalkLock stops at them.
    struct CutsceneHost
    {
        std::function<std::string(uint16_t cutscene, std::size_t index)> check;
        std::function<BehaviourProgram::WalkStep(uint16_t cutscene, WalkMode mode)> lock;
    };
    void SetCutsceneHost(CutsceneHost host) { cutscene_host = std::move(host); }
    // PrintText ($59): "" if the session prints (the tick suspends inside the command, Kind::
    // PRINT_TEXT), else why not (the script stops on the record, logged once, as for an unbound
    // command). None: it stops.
    void SetPrintTextHost(std::function<std::string()> check) { print_text_check = std::move(check); }
    const CutsceneHost& GetCutsceneHost() const { return cutscene_host; }
    // StartLoCutscene / StartHiCutscene for c's entity (the handlers'): see CutsceneHost
    Flow StartCutscene(Context& c, uint16_t cutscene);
    // PrintText for c's entity (its handler's): see SetPrintTextHost
    Flow PrintText(Context& c);

    // What a command did with the entity's tick (the asm's endings): rts, with or without LoadNextCmd
    // (END_TICK); or on to ProcessNextCmd, the next command this tick (NEXT_COMMAND)
    // SUSPEND (after Context::Suspend): the command holds the frame inside its tick for a cutscene,
    // its record not done (see Suspended)
    enum class Flow : uint8_t
    {
        END_TICK,
        NEXT_COMMAND,
        SUSPEND,
    };
    using Handler = Flow (*)(Context&);

private:
    // Each message once, or each key's first message
    void Log(const std::string& message, const std::string& key = {});
    // Whether key is new (and there's a log): to make a message only the first time
    bool FirstTime(const std::string& key);
    // OnTick (spritebehaviourjumptable.asm:7-16) for entity index; resumed: the rest of a tick a
    // cutscene suspended (from ProcessNextCmdImmediately_2)
    void Tick(std::size_t index, SpriteList& bodies, const HeightmapCells& heightmap, GameRandom& random, PendingHit& hit,
              const CollisionRules& rules, bool resumed = false);
    // RunEnemyAI's A routine for entity index, whose type is at position in the enemy AI types
    // (enemyaidispatch.asm:7-29): its routine's tick in the session's Lua (ScriptHost::CallAi), or
    // nothing, logged once, where the archive has no body for it (it stands)
    void RunAi(std::size_t index, std::size_t position, SpriteList& bodies, GameRandom& random);
    // routine's tick for entity index in host (RunAi), or (resumed) the rest of the one held there, the
    // script's tick its on_tick ran over (Resume): held (held_ai), failed (the entity stands), or done
    // (the enemy_tick hook)
    void CallAi(script::ScriptHost& host, std::size_t index, const std::string& routine, SpriteList& bodies, GameRandom& random,
                bool resumed);
    // (CB9) RunEnemyAI_B inside a run (run_parts): the type's B routine (the AI's reset), then OnTick
    // (enemyaidispatch.asm:34-36), what: the caller, for the log. Whether the B routine ran.
    bool RunB(std::size_t index, SpriteList& bodies, GameRandom& random, const std::string& what);
    // (CB9) RunEnemyAI's parked branch (cmpi.b #$7F,X(a5); beq CheckRespawnGhost, ghostgen.asm:31-75)
    // for entity index, by GhostGen's values: a ghost whose generator stands in the room comes back
    // where it spawned (FinishGhostRespawn, enemyaicommon.asm:27-42), or is parked again
    void CheckRespawnGhost(std::size_t index, SpriteList& bodies, GameRandom& random);
    // The routine's name for position (enemy_ai.yaml's routines), "" past them
    const std::string& RoutineName(std::size_t position) const;
    std::string Name(std::size_t index) const;
    // Context's flag and tile swap access (see there)
    bool IsFlagSet(uint16_t flag);
    void WriteFlag(uint16_t flag, bool set);
    bool TriggerTileSwap(uint8_t trigger);

    Data data;
    // The data's WaitForCondition conditions, prepared once (cond::Table): never null with data
    std::shared_ptr<const cond::Table> conditions;
    // The handlers by command byte (nullptr: not run yet), and the command bytes MoveRandomTime and
    // ApplyContactDamage name, from the program's commands by name (liblandstalker's)
    std::array<Handler, 256> handlers{};
    int move_timed = -1;
    int move_to_target = -1;
    std::vector<Entity> entities;
    std::string room_name;
    bool frozen = false;
    std::set<std::string> logged;
    // The same-tick guard's count of each record's runs in the tick being run, by its offset and the
    // repeat block's count as it ran (see LOOP_VISITS)
    std::unordered_map<uint64_t, uint8_t> visits;
    std::vector<uint8_t> sounds;
    // What the tick being run has written outside its own sprite, each before it was written, for
    // its undo: the other bodies' speeds (SetEntitySpeed), the flags (WriteFlag), and its Lua's
    // writes (EngineWorld: bodies, flags, declared values)
    TickJournal journal;
    uint8_t vblank = 0; // The frame's, as Run has it
    FlagSet* flags = nullptr;
    Session session;
    TileSwapper tile_swapper;
    // The cells the tick's tile swaps wrote (the run's), for its undo; and the run's swaps' triggers
    TileSwapJournal swap_journal;
    std::vector<uint8_t> tile_swaps;
    // The guard's watch (Watch): the entity, the record, the last record it ran, the count
    struct Watched
    {
        std::size_t entity = 0;
        uint32_t record = 0;
        uint32_t last = 0;
        int arrivals = 0;
    };
    std::optional<Watched> watch;
    CarryHost* carry_host = nullptr;
    std::shared_ptr<const combat::EnemyDamageRules> enemy_rules;
    std::shared_ptr<const combat::SpawnRules> spawn_rules; // (CB10)
    SpawnHooks spawn_hooks;
    PoseHooks pose_hooks; // (CB12A)
    uint8_t projectile_palette = 0; // (CB10) AiProjectilePalette's last entry since the room's load
    // (CB12B) The slot the last AI spawn took this run; ScreenShake's frames owed (AiScreenShake);
    // whether LoadPal3Low's colours are loaded since the room's load
    std::optional<std::size_t> last_spawned;
    uint32_t shake_frames = 0;
    bool pal3_low = false;
    // FindFreeSpriteSlot: the slot a spawn takes (spawn_rules set), none every slot taken; and
    // (CB12B) for an AI spawn, the slot made ready (appended past the room's entities or reused, its
    // undo journalled): AiSpawnProjectile's and AiSpawnSprite's
    std::optional<std::size_t> FindFreeSpriteSlot(const SpriteList& bodies) const;
    std::optional<std::size_t> AiFreeSlot(SpriteList& bodies);
    // (CB12B) InitSpawnedSprite onward for slot k (its body's position fields, facing, Z and the
    // rest already written): the type, its look, the hitbox at the cell, the ambush pose, the
    // layout, the script, CF_INVINCIBLE and IF_HOSTILE, the room's lists told (in line); index the
    // spawner, for the log
    void AiInitSpawned(std::size_t index, std::size_t k, uint8_t type, int x, int y, int sub_x, int sub_y, uint16_t behaviour, int line,
                       SpriteList& bodies);
    // A command of the tick being run started a sequence (Context::StartModal)
    bool modal = false;
    // The cutscene a command of the tick being run starts (Context::Suspend), and the run's suspended
    // tick (Run, Resume)
    std::optional<uint16_t> suspend_request;
    std::optional<uint16_t> suspend_text; // (Context::SuspendForText)
    std::optional<Suspended> suspended;
    // The record the resumed tick goes past (2: _runScript's; 3: PrintText's)
    uint8_t resume_record = 2;
    bool resume_same_frame = false; // Resume's same_frame, for the resumed Tick
    std::function<std::string()> print_text_check;
    CutsceneHost cutscene_host;
    // (API 10) What the run has (Run, Resume) for the enemy AI's ticks inside it (AiOnTick), and how
    // deep the AI's calls and their ticks nest now
    struct RunParts
    {
        SpriteList* bodies = nullptr;
        const HeightmapCells* heightmap = nullptr;
        GameRandom* random = nullptr;
        PendingHit* hit = nullptr;
        const CollisionRules* rules = nullptr;
    };
    std::optional<RunParts> run_parts;
    int ai_depth = 0;
    // Whether the script's tick being run may be held inside the AI's (AiOnTick's may_hold), and the
    // AI's tick that is (its entity, and its routine as it was when it started: the cutscene may
    // change the entity's type, the code it returns to stays)
    bool ai_may_hold = false;
    struct HeldAi
    {
        std::size_t index = 0;
        std::string routine;
    };
    std::optional<HeldAi> held_ai;
};

#endif // _ENTITY_BEHAVIOURS_H_
