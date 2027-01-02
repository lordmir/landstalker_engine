#ifndef _ROOM_ENTITIES_H_
#define _ROOM_ENTITIES_H_

#include "ActionRules.h"
#include "BehaviourProgram.h"
#include "EntityBehaviours.h"
#include "EntityPlacement.h"
#include "EntityTypes.h"
#include "RoomGraphics.h"
#include "ShopRecord.h"
#include "SpawnRecord.h"
#include "SpriteCollision.h"
#include "SpriteGraphics.h"
#include "rooms/RoomActionData.h"
#include "script/ScriptHost.h"
#include "state/GameState.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

// A room's entities (characters, enemies, items, chests, doors...) as the game spawns them when the
// room loads (InitSprites, loadroomsprites.asm: InitialiseSprites, the flag tables that hide them,
// InitSpritePalettes; the load's passes over their records, SpawnRecord), and as they animate: the game's frame update (UpdateFrames,
// spriteanimation.asm) steps the idle cycle of the sprites that have one, the walk cycle of those
// that walked, and shows the poses of starting and ending a fall or a jump, and of turning. Their
// bodies (GetBody), which collide, stand on each other, fall and walk, are RoomSession's to move
// (see SpriteCollision, and EntityBehaviours for their scripts), which tells them here where they
// are and what they did (Sync) before each frame's update. Every rule that depends on the release
// (which sprite draws what, the special poses, the wide sprites' centring, the speeds...) comes
// from the assets (EntityTypes, EntitySpawnRules, PhysicsRules). Nothing here draws: see
// RoomSession::GetSprites.
//
// The room actions, the game's code for particular rooms that CheckFlags runs before the flag
// tables (DoCustomRoomActions, customroomactions1.asm and 2: rooms/room_actions.yaml), are
// RoomSession's to run over the records (RoomAct::Run) between Spawn and ApplyFlagTables; Place
// then takes what they wrote: a facing they set poses the entity for it, a retype draws it with
// its new sprite and palette.
//
// The sprites' VRAM tiles: each has a slot of its own, but one whose room entity has tile_copy set
// draws from its copy_source's slot (InitRoomSpriteGfx, TileCopySource: GetShownPose), and whatever
// frame was loaded there last is what each of them shows, the game's switches' copies lighting up
// with the one pressed. The engine draws whole frames: a shared slot's frame is drawn as its sprite's
// own frame for it, which is the game's picture where the frames' pieces are laid out alike.
//
// Not done yet: attacking and being hurt (the poses for them), the opened chests, and the
// flag tables but for the four that hide or remove entities and the permanent switches
// (RoomEntityFlags::visibility, one_time_events, multiple_entity_hides, locked_doors and
// permanent_switches: the sacred trees do nothing until a flag is set).
class RoomEntities
{
public:
    // A sprite's sheet by id, or nullptr if there's none (it can't be read)
    using SheetLookup = SpriteSheetLookup;
    // What spawning needs besides the room
    struct Data
    {
        // The source's entity types and spawn rules (AssetSource::GetEntityTypes,
        // GetEntitySpawnRules): either null, no entities
        std::shared_ptr<const EntityTypes> types;
        std::shared_ptr<const EntitySpawnRules> rules;
        // Their behaviour scripts (AssetSource::GetBehaviours): null, no entities either, as an
        // entity's script is part of what it is
        std::shared_ptr<const BehaviourData> behaviours;
        // Palette line 3's colours that aren't the entities' own, as InitPalettes sets them
        // (AssetSource::GetStatusBarPalette): its colours 8-14 are used
        std::array<uint16_t, 16> status_bar{};
        SheetLookup sheets;
        // Says why an entity isn't drawn: each message once
        std::function<void(const std::string&)> log;
        // The archive's Lua (AssetSource::GetScripts; null: none loaded, a Lua condition faults, a
        // lua: room action is logged and passed over), which each RoomSession loads into a host of
        // its own, run as options say; and handlers for behaviour commands the engine doesn't bind
        // yet, for tests (EntityBehaviours::Data's)
        std::shared_ptr<const script::ScriptLibrary> scripts;
        script::ScriptHostOptions script_options;
        // What the scripts reach besides the game: the archive's files, the mod's storage area
        script::ScriptResources script_resources;
        std::vector<EntityBehaviours::ExtraBinding> extra_bindings;
        // The room actions (AssetSource::GetRoomActions): null, none run (RoomSession)
        std::shared_ptr<const RoomAct::RoomActionList> room_actions;
        // The action button's code values (AssetSource::GetActionRules): the chests' refill room
        // read here, the rest by PlayerActions; null, no action button (and no refill). And each
        // room's characters (AssetSource::GetRoomCharacters), which talking reads.
        std::shared_ptr<const ActionRules> actions;
        std::function<std::optional<std::vector<uint16_t>>(uint16_t room)> room_characters;
        // Each room's ShopScript record (AssetSource::GetShopRecord), which the shop events read by
        // the original room; no function, none
        std::function<std::optional<ShopRecord>(uint16_t room)> room_shop;
    };

    struct Entity
    {
        uint16_t type = 0; // RoomEntity::type, as it spawned (a retype keeps its stats: GetBody)
        // Whether it can be drawn and animates: its type is in the entity types and its sprite's
        // sheet can be read. One that can't keeps its place, as the room's flag tables count
        // places, and is never shown. (A pose the sheet lacks is drawn with a stand-in frame, if it
        // has one: see ChooseSheetFrame.)
        bool drawable = false;
        uint8_t sprite = 0; // What it's drawn with: its type's sprite, or the item sprite for an item
        std::shared_ptr<const SpriteSheet> sheet;
        // Where it is, wide sprites centred (CentreWideSprite)
        EntityPosition position;
        // Its hitbox, from its sheet (see SpriteSheet::size, height): none without one
        int size = 0;
        int height = 0;
        SpritePaletteRef palette;
        SpritePose pose;
        bool high_priority = true; // Over all the map's tiles (IsSpriteHighPriority), worked out as it spawns
        bool hidden = false;          // By its own flag (RoomEntity::invisible, SF_HIDDEN)
        // By HideSprite as the room loaded (SpawnRecord::hidden_by_flags): the room's flag tables, for
        // the story so far
        bool hidden_by_flags = false;
        // By the item rules as the room loaded (InitialiseSprites parks it at X $7F, its Y left as
        // it is): a Life Stock already sold here or with the maximum health at the limit, or an item
        // the player can't carry another of (see GameRules::LoadTimeItemHides). parked too, until
        // a script brings it back.
        bool hidden_by_items = false;
        // Out of the room (its body parked at X $7F: hidden by the flag tables or the item rules, or
        // gone down a pit, DespawnSpriteInPit): it doesn't animate, and isn't drawn (but see
        // hidden_by_flags)
        bool parked = false;
        // It steps its idle cycle (_idleCycle): its sheet's animation flags have
        // SpriteSheet::ANIM_ONE_IDLE_FRAME clear
        bool idle_cycle = false;
        // Its sheet's animation flags as it spawned (AnimFlags: LookupSpriteAnimFlags in
        // InitialiseSprites), which its poses follow: a room action's retype keeps them
        uint8_t animation_flags = 0;
        uint8_t speed = 0; // EntitySpawnRules::speeds for its speed index (Speed), as its script changes it
        uint8_t phase = 0; // The idle and walk cycles' count (AnimPhase)
        // It keeps to one orientation (IF_NO_ROTATE): as the room says, or anything that can be
        // picked up and doesn't move (speed index 0), or a chest (InitialiseSprites sets a chest's
        // InteractFlags to IF_NO_ROTATE alone)
        bool no_rotate = false;
        // Its idle pose is in the second bank (CombatFlags bit 6, CF_ALT_ANIM_BANK): set for the
        // sprites given an ambush pose (_initAmbush, loadroomsprites.asm), which are the spawn rules'
        // poses that don't flip with facing; then the body's each frame (Sync: CB9's ambushers set
        // and clear it)
        bool alt_bank = false;
        // What it did this frame (QueuedAction: walking, falling, jumping, or nothing), and in the
        // last (PrevAction)
        uint16_t action = 0;
        uint16_t previous_action = 0;
        // Its pose is to be reset (AnimCtrl bit 7, AC_FRAME_DIRTY): each frame's LoadSprites clears
        // it, so it lasts no longer than the frame update that sets it, but for a sprite hidden
        // (SF_HIDDEN) with RF_LAYOUT_DIRTY set (SpriteBody::layout_dirty): _offScreen lists it
        // without clearing the mark (spriterender.asm:177-182) and LoadSpriteFrames, which clears
        // the marks of the sprites listed, skips a hidden one (:197-198), so its pose is reset again
        // on the next frame
        bool frame_dirty = false;
        // Its pose as it spawned was flipped (InitTileSource's TS_HFLIP), which FlipAsSpawned or's
        // back in
        bool spawn_hflip = false;
        // Not drawn by its InteractFlags (IF_NO_DRAW: MakeInvisible, the flashes, a vertical move
        // through 0), though it animates and stays solid
        bool no_draw = false;
        // Walking backwards (CombatFlags' CF_WALK_BACKWARDS): its walk cycle counts down, and its
        // walk and jump poses show its facing turned round
        bool walk_backwards = false;
        // (CB12A) UpdateSpriteFrame poses it (AnimCtrl's low 7 bits not 0: SpriteBody::anim_ctrl, the
        // body's each frame); else its pose stays as written and its mark is cleared (_clrForce)
        bool animates = true;
        // AC_FRAME_DIRTY as the frame's update left it for LoadSprites (OnTick clears frame_dirty as
        // the game's LoadSprites does), which reloads its tiles if it lists it: until the next
        // ReloadSpriteTiles
        bool tiles_reload = false;
        // The pose it last loaded its frame's tiles and built its pieces with (InitRoomSpriteGfx,
        // LoadSprites: LoadSpriteTiles); none since it spawned
        std::optional<SpritePose> built;
        // The pose it had when LoadSprites last took its AC_FRAME_DIRTY: reloaded (built), or, not
        // listed (culled or hidden), cleared without a reload (_offScreen's _clrAnimBit,
        // spriterender.asm:184-186), so a frame it changed to there isn't loaded as it comes back
        // in; none since it spawned (ReloadSpriteTiles)
        std::optional<SpritePose> checked;
        // Its tiles are at a VRAM place of its own: a spawn's TileSource is fixed (SpawnSmallProjectile's
        // $64C0, _spawnFireball's $64B4 and $24B4, the skeletons' and combat's $47C0), so one over a
        // hidden slot doesn't load into the slot the room gave it (Spawned)
        bool own_tiles = false;
    };

    // A palette of an entity's own, for SpritePaletteRef::Own(key): GetPalettes()[key]. undarkened
    // is RoomView::SetSpritePalette's. The words are the game's line; the own colours the type's
    // (EntityType::own).
    struct Palette
    {
        PaletteLine colours;
        uint16_t undarkened = 0;
        bool operator==(const Palette&) const = default;
    };

    RoomEntities() = default;
    explicit RoomEntities(Data data);

    // The room load's passes over the entities' records (InitSprites, loadroomsprites.asm:6-12), in
    // this order:
    // - Spawn: InitialiseSprites, for the game's state: each entity's record (GetRecords), its script
    //   loaded (EntityBehaviours::LoadSpawnScripts) and its Init* fields saved; the item rules (the
    //   entity spawn rules' Life Stock and item limit) park some by its inventory and maximum health.
    //   With no state (null), no item is parked. None if the data has no entity types.
    // - CheckFlags (:655-663): DoCustomRoomActions (RoomAct::Run over the records, RoomSession's),
    //   then ApplyFlagTables: the flag tables HideSprite some by its story flags (all clear if flags
    //   is null), and a cleared room's (CheckFlagsToHideMultipleSprites) or an opened locked door's
    //   (CheckLockedDoorSpriteFlags) entry ends the list at the entity it names. With FIX_SPRITE_HIDE
    //   (EntitySpawnRules::flag_hides_clear_later_slots) every later slot is written over too, and
    //   the entities after the end are gone; without it (the Japanese release, the beta) the game
    //   keeps them behind the end (KeptAfterEnd), where a spawn into the end slot brings them back.
    // - Place: the entities, up to the end of the list (EndOfList), from their records as those
    //   passes left them, and where the game keeps the slots after a flag pass's end
    //   (KeptAfterEnd), every record, those from the end on behind it (LoadEnd); the bodies are then
    //   GetBody's, in order (InitSpritePositions, RoomSession, up to LoadEnd).
    //   A record whose facing a room action set (SpawnRecord::pose_refresh) is posed for it
    //   (SetSpriteRotationAnimFlags); a retyped one (SpawnRecord::layout_dirty) is drawn with its
    //   SpriteGraphic's sheet, in the palette its SpriteType and palette select give
    //   (InitRoomSpriteGfx, InitSpritePalettes: after CheckFlags), and its size and height are the
    //   record's; its pose is as it spawned, and so are its animation flags (AnimFlags: read at spawn).
    // ApplyFlagTables also runs CheckPermanentSwitchFlags (SpawnRecord::animation_index), and Place
    // ends with InitRoomSpriteGfx's tile slots (LoadAllSpriteTiles).
    void Spawn(const RoomGraphics& room, const GameState* state);
    void ApplyFlagTables(const RoomGraphics& room, const FlagSet* flags);
    void Place(const RoomGraphics& room);
    // The tile slots as InitRoomSpriteGfx loads them (Place's end; LoadRoom's again, the menu's
    // close): each entity to the end of the list, in slot order, hidden too, loads its frame into
    // its slot, the last one's held, and builds its pieces from its own (Entity::built). count: the
    // entities before a run-time end of the list (InitRoomSpriteGfx's dbmi, spriterender.asm:35-40),
    // those after it loading nothing. (xf stage 3) The slots are given out again by index and
    // TileCopySource as Place gave them (_roomLoadSprite's andi.w #$F800 and or.w: a swap's
    // exchanged slots undone, each sprite's current frame loaded into its own room slot), and with
    // map each one's priority is worked out again (BuildVdpSpriteEntry's _rebuild: RebuildPriority)
    void LoadAllSpriteTiles(std::size_t count = SIZE_MAX, const RoomMap* map = nullptr);
    // What _roomLoadSprite does after each of those loads (spriterender.asm:285-288): a sprite whose
    // loaded frame's tiles are compressed (SpriteSheet::IsCompressed) gets IF_NO_ROTATE in its body, for
    // the entities before count. After InitSpritePositions, so Init* don't have it; a later reload
    // (_frameLoadSprite) doesn't set it
    void StopCompressedRotating(SpriteList& bodies, std::size_t count) const;
    // Whether LoadSprites reloads entity index's tiles if it lists it and it isn't hidden
    // (_frameLoadSprite: AC_FRAME_DIRTY, Entity::tiles_reload or frame_dirty; the caller adds
    // RF_LAYOUT_DIRTY), or its pose isn't the one LoadSprites last took (Entity::checked: a pose the
    // engine sets without the game's mark, an enemy AI's)
    bool TilesToReload(std::size_t index) const;
    // LoadSprites' reloads (LoadSpriteFrames), the entities given in its order (the sorted draw
    // list's), each its frame into its slot; then every AC_FRAME_DIRTY it reads is clear, reloaded
    // or not (Entity::checked), but those of kept (by index: those it lists hidden for
    // RF_LAYOUT_DIRTY, whose marks it leaves: see frame_dirty), up to count (the entities before a
    // run-time end of the list: ProjectAllSprites reads no mark after it)
    void ReloadSpriteTiles(const std::vector<std::size_t>& reloaded, const std::vector<bool>& kept = {},
                           std::size_t count = SIZE_MAX);
    // The slot entity index draws its tiles from (its own index, or its copy_source's slot), and
    // whether another entity draws from it too
    std::size_t TileOwner(std::size_t index) const;
    bool SharesTiles(std::size_t index) const;
    // The pose whose frame entity index shows: in a shared slot, the frame loaded there last (by a
    // sprite of its own sprite sheet; another's tiles, a drop's, aren't drawn so), in its own flip;
    // else, at a VRAM place of its own (a spawn's), or out of the game's window (in_window false:
    // shown in a bigger view) with a pose it hasn't built, its own pose
    SpritePose GetShownPose(std::size_t index, bool in_window = true) const;
    void Clear();
    // The records, one for each of the room's entities, past the end of the list too (Spawn): what
    // CheckFlags' passes change, before Place
    std::vector<SpawnRecord>& GetRecords() { return records; }
    const std::vector<SpawnRecord>& GetRecords() const { return records; }
    // A game frame (UpdateFrames, UpdateSpriteFrame): each entity's pose for what it did this frame
    // (Sync), and the idle and walk cycles step on (AnimPhase, written back to its body, and a hurt
    // one's flicker, IF_NO_DRAW); then LoadSprites' clearing of the pose marks, which reads the
    // bodies (the player's, then the entities': see frame_dirty). Whether any entity's pose changed.
    // previous: each body's PrevAction as it was before the frame's UpdateSpriteFrame took QueuedAction
    // into it (enemy AI may have written it: a stance's forced frame), by the bodies' index, for the
    // pick-up pose (QueuedAction's low byte $FF), which clears the body's PrevAction
    bool OnTick(SpriteList& bodies, const std::vector<uint16_t>* previous = nullptr);

    // An entity's body from its record as the room's load left it, for the collision routines
    // (SpriteCollision): its box, flags, gravity, facing, speed and what touching it costs, at its
    // position. One that can't be drawn for want of a sheet has no size: it is parked out of every
    // test (HideSprite). One the flag tables hid (HideSprite) is parked by X and Y; an item the item
    // rules hid (hidden_by_items: _chkItemLimit and _hideLifestock, loadroomsprites.asm:141-190) by
    // its X alone (move.b #$7F,X(a1)), its Y the record's: either way its box is never worked out
    // (InitSpritePositions skips X $7F). Its script's word (behaviour_param) is EntityBehaviours::
    // Reset's to set, from the record: 0 here, as InitialiseSprites has it when it decides on gravity.
    // A hostile one's stats are its spawn type's (GetEnemyStats runs in InitialiseSprites), even
    // after a retype; RF_LAYOUT_DIRTY is the record's. One behind the load's end of the list (index
    // LoadEnd() or more: KeptAfterEnd) was never placed: its cell bytes the record's, but no box
    // (InitSpritePositions stopped at the end: its CentreX, CentreY, box, HitBoxZEnd and
    // GroundHeight ClearSpriteTable's zeros, its Z the record's), and a record that ends the list
    // ($FFFF over its X:Y) gives a body that ends it (list_end).
    // index: below GetEntities().size().
    SpriteBody GetBody(std::size_t index, const RoomGraphics& room, const CollisionRules& rules) const;
    // The entity's body as the frame left it, before UpdateFrames: where it is (drawn from its
    // centre and z, as ProjectSpriteToScreen draws it; whether it shows over the map's tiles is
    // worked out again if it moved, IsSpriteHighPriority, as LoadSprites does for a sprite that
    // moved), whether it is parked, its facing, speed, IF_NO_ROTATE and what it did (QueuedAction);
    // and whether a command reset its pose (RefreshSpriteFacing's AC_FRAME_DIRTY: posed at once as
    // SetRotationPose does if parked, which UpdateFrames skips)
    void Sync(std::size_t index, const SpriteBody& body, const RoomMap& map, bool reset_pose);
    // A behaviour script's ResetToInitParams or'ed the entity's flip with the one it spawned with
    // (TileSource's low bits or'ed with InitTileSource's, spritebehaviours.asm:1875-1877), its
    // spawn free or not. Before RestartAnimation.
    void FlipAsSpawned(std::size_t index);
    // A behaviour script's ResetToInitParams, its spawn free, started the entity's animation over
    // (spritebehaviours.asm:1878, :1897-1899): AnimationIndex and AnimationFrame 0, PrevAction $FFFF
    // (the next frame update sees its action as changed), its pose's mark cleared (AnimCtrl as it
    // spawned). Before the frame's Sync.
    void RestartAnimation(std::size_t index);
    // A cutscene wrote the entity's AnimFlags ($6F: CSA_00F3's move.b #$01,AnimFlags(a5), the Duke's
    // surrender): its poses follow the new flags from its next frame update, its idle cycle
    // (_idleCycle, SpriteSheet::ANIM_ONE_IDLE_FRAME clear) as well. index: below GetEntities().size().
    void SetAnimationFlags(std::size_t index, uint8_t flags);
    // (xf stage 3) SwapSpriteAppearance (dialogueactionshelpers.asm:24-70: CSA_0009's, CSA_000A's and
    // CSA_000C's swap_appearance): entities a and b exchange their slots' VDP piece buffers and the
    // struct's RotationAndSize:Height, TileSource, AnimCtrl:SpriteGraphic, AnimationIndex..Frame1,
    // SpriteType and Pad6E:AnimFlags words. Here: the sprite and its sheet (drawable), the palette
    // (TileSource's line moves, the CRAM isn't reloaded), the pose, the animation flags and idle
    // cycle, AnimCtrl's low bits (animates) and mark (frame_dirty, tiles_reload), the poses built and
    // checked (the piece buffers), the priority the piece buffer holds (high_priority, until the
    // sprite's next _rebuild: RebuildPriority), the size, height and facing, and the tile slots
    // (TileSource: each draws from the other's slot from now on, the tiles in VRAM not moved, a
    // spawn's place of its own too); the records' graphic, size, height, palette line and type's low
    // byte; the bodies' (index + 1) size, height, facing, graphic, SpriteType and anim_ctrl. Not where
    // they are, the hitbox words, IF_NO_ROTATE, CombatFlags, Speed, AnimPhase, the script, the stats,
    // the Init* fields or TileCopySource. Either may be behind the list's end (KeptAfterEnd). The
    // cutscene's own marks and the scripts' type (EntityBehaviours::SetEntityType) are the caller's.
    // a, b: below GetEntities().size() and bodies.size() - 1.
    void SwapAppearance(std::size_t a, std::size_t b, SpriteList& bodies);
    // _rebuild's UpdateSpritePriority (spriterender.asm:383-386, :484-620) for entity index: its
    // priority worked out again where it is, with its size (RotationAndSize's: a swap's), on map.
    // LoadSprites runs it for a listed sprite it reloads, or that wasn't on screen the frame before
    // (PrevScreenX 0), or that moved (Sync); InitRoomSpriteGfx for every sprite (LoadAllSpriteTiles)
    void RebuildPriority(std::size_t index, const RoomMap& map);
    // A behaviour script's FlashSpinAppear or FlashSpinDisappear turned the entity: its pose for its
    // facing (SetSpriteRotationAnimFlags, loadroomsprites.asm:283-326: away from the camera or
    // towards it unless it keeps to one orientation, mirrored by its facing unless its sprite keeps
    // to one orientation, frame 0; or its ambush pose, its flip as it was). Not the ghost's spawn
    // pose, which only spawning sets. After the frame's Sync.
    // facing: the one to pose it for instead of its own (a cutscene's d1), which it keeps
    void SetRotationPose(std::size_t index, std::optional<Facing> facing = std::nullopt);
    // Pose it as the action button's code does (AnimationIndex, AnimationFrame, TS_HFLIP, then
    // AC_FRAME_DIRTY: a chest's lid, a talker turned to the player): shown as it is until its own
    // animation moves it on. With a facing (RotationAndSize's top bits), the entity's too: the
    // body's turned, and the frame stops before the Sync that would copy it
    void SetPose(std::size_t index, const SpritePose& pose, std::optional<uint8_t> facing = std::nullopt);
    // (CB12A) SetSpriteRotationAnimFlags (loadroomsprites.asm:283-326) as enemy AI calls it, with d1
    // facing way and IF_NO_ROTATE no_rotate as the AI has them then, from the pose from: the pose
    // (SetRotationPose's), and whether it is the sprite's ambush pose (_initAmbush, which also sets
    // AIState and CombatFlags: the caller's). Nothing changes here.
    std::pair<SpritePose, bool> RotationPoseFor(std::size_t index, Facing way, bool no_rotate, const SpritePose& from) const;
    // The same of any sprite, by its SpriteGraphic and AnimFlags (the player's: a cutscene's rotate)
    static std::pair<SpritePose, bool> RotationPose(const EntitySpawnRules& rules, uint8_t graphic, uint8_t flags, Facing way,
                                                    bool no_rotate, const SpritePose& from);
    // (CB12A) Enemy AI wrote the entity's pose (AnimationIndex, AnimationFrame, TS_HFLIP: Mir's cast,
    // its hover's facing pose), after the frame's Sync: as the AI left it, its mark as it is (the
    // frame's update, after, may still reset it)
    void SetAiPose(std::size_t index, const SpritePose& pose);
    // (CB7) ProcessDeadEnemies' _dropCommon turned the entity into a drop (an item box or a money
    // bag: body's graphic, size and height): drawn with its new SpriteGraphic's sheet
    // (RF_LAYOUT_DIRTY reloads its tiles), in palette line 2 (TileSource's TS_PAL_HI: the
    // player's), AnimationIndex and AnimationFrame 0, AnimFlags its new sheet's
    // (LookupSpriteAnimFlags), IF_NO_ROTATE, its pose marked (AC_FRAME_DIRTY)
    void BecomeLoot(std::size_t index, const SpriteBody& body);
    // (CB10) InitSpawnedSprite's lookups for a type (EntityBehaviours::SpawnHooks::look):
    // LookupSpriteGfxIndex's graphic (its entity type's sprite), GetSpriteDims' size and height
    // (the sprite's sheet's; 0 without one); none for a type entities.yaml hasn't
    std::optional<EntityBehaviours::SpawnLook> LookUpSpawn(uint16_t type) const;
    // A sprite enemy AI spawned in slot index (EntityBehaviours::AiSpawnProjectile), as its body
    // stands: appended past the room's entities (index GetEntities().size()) or over a despawned
    // one. Drawn with its SpriteGraphic's sheet, in the palette its type has in line (its
    // TileSource's: spawn.projectile_tiles), posed for its facing (SetSpriteRotationAnimFlags),
    // its record the type and line (a default one otherwise).
    void Spawned(std::size_t index, uint16_t type, int line, const SpriteBody& body, const RoomGraphics& room);
    // (CB13) A cutscene's retype of entity index (CSA_0031's and CSA_0032's _fahlApplySprite): its type
    // now type (SpriteType: the Dialogue word's low byte, its high bits kept), drawn with its body's
    // SpriteGraphic's sheet (LoadSprites with RF_LAYOUT_DIRTY), its size and height the body's
    // (GetSpriteDims), AnimFlags its sheet's (LookupSpriteAnimFlags), posed for its facing
    // (SetSpriteRotationAnimFlags: the ambushes' poses too), in the palette its new type has in its
    // line (GetSpritePalette); its record's type, graphic, size and height the same
    void Retyped(std::size_t index, uint8_t type, const SpriteBody& body, const RoomGraphics& room);
    // A slot as it stands (its entity and record), for a spawn's undo; none past the end
    struct Slot
    {
        Entity entity;
        SpawnRecord record;
    };
    std::optional<Slot> GetSlot(std::size_t index) const;
    // The undo of Spawned: the slot put back as it was, or (none) the appended one gone
    void Unspawn(std::size_t index, const std::optional<Slot>& was);
    // (EB fix-up) CheckRespawnGhost's restore of entity index (EntityBehaviours::SpawnHooks::
    // respawned): a slot a spawn took (Spawned over it) is the one the room placed again, its entity
    // and record as they were before the first spawn over it (the game's Init* fields: its graphic,
    // type and palette line); nothing for a slot no spawn took
    void Respawned(std::size_t index);
    // LoadProjectilePalette's colours (CRAM line 3's 8-9 and line 1's 13-14), which every entity
    // drawn in either line shows from now on until the room's next load; none: the room's own
    void SetProjectilePalette(const std::optional<std::array<uint16_t, 2>>& colours);
    // (CB11) A cutscene's writes to line 1's colours 13-14 (CSA_00E3's: base and active), over
    // LoadProjectilePalette's, until the room's next load; none: as they were
    void SetLine1Colours(const std::optional<std::array<uint16_t, 2>>& colours);
    // (CB12B) LoadPal3Low's colours (ProjectilePalette2: line 3's 2-5, base and active), which every
    // entity drawn in line 3 shows from now on until the room's next load; none: as they were
    void SetLine3Low(const std::optional<std::array<uint16_t, 4>>& colours);
    const std::optional<std::array<uint16_t, 4>>& GetLine3Low() const { return line3_low; }
    // (CB12B) Entity index's palette line (its record's: TileSource bits 13-14), and an enemy AI's
    // write of it (TileSource: Nole's and Zak's axes), its colours its type's in that line
    // (GetSpritePalette's)
    int GetLine(std::size_t index) const;
    void SetLine(std::size_t index, int line, const RoomGraphics& room);
    // The colours the player's burn overlay is drawn in (its tiles' line, 1): line 1 as the room's
    // entities on it load it (the first one's), with LoadProjectilePalette's colours in 13-14;
    // the player's line if no palette of the entities' own is there
    SpritePaletteRef GetBurnPalette() const { return burn_palette.value_or(SpritePaletteRef::Player()); }
    // The chests the last Spawn found opened in the refill room (ActionRules::Chest::refill_room:
    // LookupSpriteGfxIndex's bclr, loadroomsprites.asm:261-264), their indices: the caller clears
    // their opened flags, as the game does there (the state is Spawn's to read only)
    const std::vector<uint8_t>& RefilledChests() const { return refilled_chests; }

    // Whether the last Reset met a Life Stock in a room with no sold flag, with the maximum health
    // below the spawn rules' limit (GameRules::ItemHides::life_stock_without_flag): the item stays
    bool LifeStockWithoutFlag() const { return life_stock_without_flag; }
    // How many of those sounded the alarm (GameRules::ItemHides::life_stock_alarms): only in the
    // game's debug mode, which no release's header sets; for each, the game beeps as it loads the
    // room (EntitySpawnRules::life_stock_alarm_beeps, life_stock_alarm_sound)
    int LifeStockAlarms() const { return life_stock_alarms; }

    // In the room's order (RoomGraphics::entities), up to the end of the list, or every record's
    // where the game keeps them behind it (Place)
    const std::vector<Entity>& GetEntities() const { return entities; }
    // Whether the last ApplyFlagTables' cleared room or opened door ended the list (its entity among
    // the records) in a release whose _checkAndHide keeps the later slots (flag_hides_clear_later_
    // slots false: no FIX_SPRITE_HIDE): Place then keeps every record, those after the end as the
    // game leaves them
    bool KeptAfterEnd() const { return kept_after_end; }
    // The entities before the end of the list as the room loads (EndOfList of the records Place
    // took: InitSpritePositions' bmi, loadroomsprites.asm:555-557, and InitRoomSpriteGfx's dbmi stop
    // there), all of them without an end. Those from it on (KeptAfterEnd) are behind the end: never
    // placed, so no box (CalcSpriteHitbox never ran: CentreX, CentreY, the box, HitBoxZEnd,
    // GroundHeight as ClearSpriteTable left them, 0), no tile slot, the end's body list_end (GetBody)
    std::size_t LoadEnd() const { return load_end; }
    // The entities' own palettes: each different one once
    const std::vector<Palette>& GetPalettes() const { return palettes; }
    bool HasData() const { return data.types && data.rules && data.behaviours; }
    const Data& GetData() const { return data; }

private:
    void Log(const std::string& message);
    SpritePose GetSpawnPose(const RoomEntity& placed, bool item, const SpriteSheet& sheet, uint8_t sprite) const;
    // The pose a sprite spawns in facing facing (no_rotate: IF_NO_ROTATE): SetSpriteRotationAnimFlags',
    // or its spawn rules' pose (the ambushes', and the ghost's InitSpritePositions sets after it)
    SpritePose GetRotationPose(const SpriteSheet& sheet, uint8_t sprite, Facing facing, bool no_rotate) const;
    SpritePaletteRef GetPalette(const RoomEntity& placed, const EntityType& type, const RoomGraphics& room);
    // A palette of the entities' own: the key of an equal one, or of this one added
    SpritePaletteRef OwnPalette(const Palette& palette);
    // The projectile's colours (glow) on entity index's palette, if it is in line 1 or 3
    void ApplyProjectilePalette(std::size_t index);
    // A room action's retype (SpawnRecord::layout_dirty): the sheet, palette, size and height
    // from the record
    void Retype(std::size_t index, const RoomGraphics& room);
    // Entity index's frame loaded into its slot (LoadSpriteTiles), its pieces built from it
    void LoadSpriteTiles(std::size_t index);

    Data data;
    std::vector<Entity> entities;
    std::vector<uint8_t> refilled_chests;
    std::vector<SpawnRecord> records;
    std::vector<Palette> palettes;
    // The tile slots (InitRoomSpriteGfx's TileSource): each room entity's slot by index (TileOwner;
    // a spawn loads into none: Entity::own_tiles), and the frame each slot holds, by its index: the
    // sprite and pose that loaded it last
    struct LoadedTiles
    {
        uint8_t sprite = 0;
        SpritePose pose;
    };
    std::vector<std::size_t> tile_owners;
    // (xf stage 3) The slots as the room's load gave them out (Place), which InitRoomSpriteGfx gives
    // out again (LoadAllSpriteTiles): tile_owners differs only after a SwapAppearance
    std::vector<std::size_t> room_tile_owners;
    std::vector<std::optional<LoadedTiles>> loaded_tiles;
    // (CB10) LoadProjectilePalette's colours since the room's load, and each entity's palette
    // without them (by index; none: as it is)
    std::optional<std::array<uint16_t, 2>> projectile_palette;
    std::vector<std::optional<SpritePaletteRef>> unglowed;
    // (EB fix-up) Each slot as it was before the first spawn over it since the room loaded (by
    // index; none: no spawn took it), which Respawned puts back
    std::vector<std::optional<Slot>> displaced;
    std::optional<SpritePaletteRef> burn_palette;
    std::optional<std::array<uint16_t, 2>> line1_colours; // (CB11) SetLine1Colours'
    std::optional<std::array<uint16_t, 4>> line3_low;     // (CB12B) SetLine3Low's
    bool life_stock_without_flag = false;
    int life_stock_alarms = 0;
    // KeptAfterEnd and LoadEnd (ApplyFlagTables', Place's)
    bool kept_after_end = false;
    std::size_t load_end = SIZE_MAX;
    std::set<std::string> logged;
};

#endif // _ROOM_ENTITIES_H_
