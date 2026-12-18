#ifndef _ROOM_ENTITIES_H_
#define _ROOM_ENTITIES_H_

#include "BehaviourProgram.h"
#include "EntityPlacement.h"
#include "EntityTypes.h"
#include "RoomGraphics.h"
#include "SpriteCollision.h"
#include "SpriteGraphics.h"
#include "state/GameState.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

// A room's entities (characters, enemies, items, chests, doors...) as the game spawns them when the
// room loads (InitSprites, loadroomsprites.asm: InitialiseSprites, the flag tables that hide them,
// InitSpritePalettes), and as they animate: the game's frame update (UpdateFrames,
// spriteanimation.asm) steps the idle cycle of the sprites that have one, the walk cycle of those
// that walked, and shows the poses of starting and ending a fall or a jump, and of turning. Their
// bodies (GetBody), which collide, stand on each other, fall and walk, are RoomSession's to move
// (see SpriteCollision, and EntityBehaviours for their scripts), which tells them here where they
// are and what they did (Sync) before each frame's update. Every rule that depends on the release
// (which sprite draws what, the special poses, the wide sprites' centring, the speeds...) comes
// from the assets (EntityTypes, EntitySpawnRules, PhysicsRules). Nothing here draws: see
// RoomSession::GetSprites.
//
// Not done yet: attacking and being hurt (the poses for them), the opened chests, the
// flag tables but for the two that hide entities (RoomEntityFlags::visibility and one_time_events:
// the rest do nothing until a flag is set), and the custom room actions, the game's code for
// particular rooms that CheckFlags runs before those tables (DoCustomRoomActions,
// customroomactions1.asm and 2): some of them hide, remove or move entities even in a new game,
// e.g. Gumi's from the third on until the rites are done, one of the two rafts at the Thieves'
// Hideout's entrance and in its first water rooms (by where the player arrives), and the two
// outside the Massan waterfall unless the player arrives by them. Each entity draws its own
// sprite frame, even one that shares another's tiles (RoomEntity::tile_copy).
class RoomEntities
{
public:
    // A sprite's sheet by id, or nullptr if there's none (it can't be read)
    using SheetLookup = std::function<std::shared_ptr<const SpriteSheet>(uint8_t id)>;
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
    };

    struct Entity
    {
        uint16_t type = 0; // RoomEntity::type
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
        bool hidden_by_flags = false; // By the room's flag tables, for the story so far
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
        uint8_t speed = 0; // EntitySpawnRules::speeds for its speed index (Speed), as its script changes it
        uint8_t phase = 0; // The idle and walk cycles' count (AnimPhase)
        // It keeps to one orientation (IF_NO_ROTATE): as the room says, or anything that can be
        // picked up and doesn't move (speed index 0), or a chest (InitialiseSprites sets a chest's
        // InteractFlags to IF_NO_ROTATE alone)
        bool no_rotate = false;
        // Its idle pose is in the second bank (CombatFlags bit 6, CF_ALT_ANIM_BANK): set for the
        // sprites given an ambush pose (_initAmbush, loadroomsprites.asm), which are the spawn rules'
        // poses that don't flip with facing
        bool alt_bank = false;
        // What it did this frame (QueuedAction: walking, falling, jumping, or nothing), and in the
        // last (PrevAction)
        uint16_t action = 0;
        uint16_t previous_action = 0;
        // Its pose is to be reset (AnimCtrl bit 7, AC_FRAME_DIRTY): each frame's LoadSprites clears
        // it, so it lasts no longer than the frame update that sets it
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
    };

    // A palette of an entity's own, for SpritePaletteRef::Own(key): GetPalettes()[key]. undarkened
    // is RoomView::SetSpritePalette's.
    struct Palette
    {
        std::array<uint16_t, 16> colours{};
        uint16_t undarkened = 0;
        bool operator==(const Palette&) const = default;
    };

    RoomEntities() = default;
    explicit RoomEntities(Data data);

    // The room's entities, as they spawn for the game's state (InitSprites): the flag tables hide
    // some by its story flags, and the item rules (InitialiseSprites: the entity spawn rules' Life
    // Stock and item limit) others by its inventory and maximum health. With no state (null), the
    // flags are all clear and no item is hidden. None if the data has no entity types.
    void Reset(const RoomGraphics& room, const GameState* state);
    void Clear();
    // A game frame (UpdateFrames, UpdateSpriteFrame): each entity's pose for what it did this frame
    // (Sync), and the idle and walk cycles step on. Whether any entity's pose changed.
    bool OnTick();

    // An entity's body as InitialiseSprites leaves it, for the collision routines (SpriteCollision):
    // its box, flags, gravity, facing, speed and what touching it costs, at its position. One that
    // can't be drawn for want of a sheet has no size: it is parked out of every test (HideSprite), as
    // is one the flag tables hide. An item the item rules hid (hidden_by_items: _chkItemLimit and
    // _hideLifestock, loadroomsprites.asm:141-190) is parked by its X alone (move.b #$7F,X(a1)), its
    // box never worked out, unless the flag tables also hide it (HideSprite, after). Its script's
    // word (behaviour_param) is EntityBehaviours::Reset's to load: 0 here, as InitialiseSprites has
    // it when it decides on gravity.
    SpriteBody GetBody(std::size_t index, const RoomGraphics& room, const CollisionRules& rules) const;
    // The entity's body as the frame left it, before UpdateFrames: where it is (drawn from its
    // centre and z, as ProjectSpriteToScreen draws it; whether it shows over the map's tiles is
    // worked out again if it moved, IsSpriteHighPriority, as LoadSprites does for a sprite that
    // moved), whether it is parked, its facing, speed, IF_NO_ROTATE and what it did (QueuedAction);
    // and whether a command reset its pose (RefreshSpriteFacing's AC_FRAME_DIRTY)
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
    // A behaviour script's FlashSpinAppear or FlashSpinDisappear turned the entity: its pose for its
    // facing as it would spawn (SetSpriteRotationAnimFlags, loadroomsprites.asm:281-326: away from
    // the camera or towards it unless it keeps to one orientation, mirrored by its facing unless its
    // sprite never is, frame 0; or its sprite's own spawn pose). After the frame's Sync.
    void SetRotationPose(std::size_t index);

    // Whether the last Reset met a Life Stock in a room with no sold flag, with the maximum health
    // below the spawn rules' limit (GameRules::ItemHides::life_stock_without_flag): the game then
    // beeps as it loads the room (RoomSession::LIFE_STOCK_BEEPS), and the item stays
    bool LifeStockWithoutFlag() const { return life_stock_without_flag; }

    // In the room's order (RoomGraphics::entities)
    const std::vector<Entity>& GetEntities() const { return entities; }
    // The entities' own palettes: each different one once
    const std::vector<Palette>& GetPalettes() const { return palettes; }
    bool HasData() const { return data.types && data.rules && data.behaviours; }
    const Data& GetData() const { return data; }

private:
    void Log(const std::string& message);
    SpritePose GetSpawnPose(const RoomEntity& placed, bool item, const SpriteSheet& sheet, uint8_t sprite) const;
    // SetSpriteRotationAnimFlags' pose for a sprite facing facing (no_rotate: IF_NO_ROTATE)
    SpritePose GetRotationPose(const SpriteSheet& sheet, uint8_t sprite, Facing facing, bool no_rotate) const;
    SpritePaletteRef GetPalette(const RoomEntity& placed, const EntityType& type, const RoomGraphics& room);
    // A step of its walk cycle, after previous (LoadWalkAnimFrame)
    static void Walk(Entity& entity, uint16_t previous);

    Data data;
    std::vector<Entity> entities;
    std::vector<Palette> palettes;
    bool life_stock_without_flag = false;
    std::set<std::string> logged;
};

#endif // _ROOM_ENTITIES_H_
