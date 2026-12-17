#ifndef _ROOM_ENTITIES_H_
#define _ROOM_ENTITIES_H_

#include "EntityPlacement.h"
#include "EntityTypes.h"
#include "RoomGraphics.h"
#include "SpriteCollision.h"
#include "SpriteGraphics.h"
#include "StoryFlags.h"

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
// InitSpritePalettes), and as they animate with no behaviour running: the game's frame update
// (UpdateFrames, spriteanimation.asm) steps the idle cycle of the sprites that have one, and shows
// the poses of starting and ending a fall. Their bodies (GetBody), which collide, stand on each
// other and fall, are RoomSession's to move (see SpriteCollision), which tells them here where they
// are and what they did (SetZ, SetAction) before each frame's update. Every rule that depends on the
// release (which sprite draws what, the special poses, the wide sprites' centring, the speeds...)
// comes from the assets (EntityTypes, EntitySpawnRules, PhysicsRules). Nothing here draws: see
// RoomSession::GetSprites.
//
// Not done yet: behaviours (so nothing walks, turns, attacks or jumps), the opened chests, the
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
        // Whether it can be drawn: its type is in the entity types, its sprite's sheet can be read,
        // and the sheet has the frame its spawn pose shows. One that can't keeps its place, as the
        // room's flag tables count places, and is never shown.
        bool drawable = false;
        uint8_t sprite = 0; // What it's drawn with: its type's sprite, or the item sprite for an item
        std::shared_ptr<const SpriteSheet> sheet;
        // Where it is, wide sprites centred (CentreWideSprite)
        EntityPosition position;
        // Its hitbox, from its sheet (see SpriteSheet::size, height)
        int size = 8;
        int height = 16;
        SpritePaletteRef palette;
        SpritePose pose;
        bool high_priority = true; // Over all the map's tiles (IsSpriteHighPriority), worked out as it spawns
        bool hidden = false;          // By its own flag (RoomEntity::invisible, SF_HIDDEN)
        bool hidden_by_flags = false; // By the room's flag tables, for the story so far
        // It steps its idle cycle (_idleCycle): its sheet's animation flags have
        // SpriteSheet::ANIM_ONE_IDLE_FRAME clear
        bool idle_cycle = false;
        uint8_t speed = 0; // EntitySpawnRules::speeds for its speed index (Speed)
        uint8_t phase = 0; // The idle cycle's count (AnimPhase)
        // It keeps to one orientation (IF_NO_ROTATE): as the room says, or anything that can be
        // picked up and doesn't move (speed index 0), or a chest (InitialiseSprites sets a chest's
        // InteractFlags to IF_NO_ROTATE alone)
        bool no_rotate = false;
        // Its idle pose is in the second bank (CombatFlags bit 6, CF_ALT_ANIM_BANK): set for the
        // sprites given an ambush pose (_initAmbush, loadroomsprites.asm), which are the spawn rules'
        // poses that don't flip with facing
        bool alt_bank = false;
        // What it did this frame (QueuedAction: in step 1, falling, ACT_FALL, or nothing), and in the
        // last (PrevAction)
        uint16_t action = 0;
        uint16_t previous_action = 0;
        // Its pose is to be reset (AnimCtrl bit 7, AC_FRAME_DIRTY): each frame's LoadSprites clears
        // it, so it lasts no longer than the frame update that sets it
        bool frame_dirty = false;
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

    // The room's entities, as they spawn with the story as flags has it. None if the data has no
    // entity types.
    void Reset(const RoomGraphics& room, const StoryFlags& flags);
    void Clear();
    // A game frame (UpdateFrames, UpdateSpriteFrame without behaviours): each entity's pose for what
    // it did this frame (SetAction), and the idle cycles step on. Whether any entity's pose changed.
    bool OnTick();

    // An entity's body as InitialiseSprites leaves it, for the collision routines (SpriteCollision):
    // its box, flags, gravity and what touching it costs, at its position. One that can't be drawn
    // for want of a sheet has no size: it is parked out of every test (HideSprite), as is one the
    // flag tables hide. An entity with a behaviour, or an item (which the game always gives one),
    // has a non-zero behaviour_param, standing for the parameter its script would load (design §1.2
    // minor 2: no room in any release uses a behaviour whose parameter word is 0).
    SpriteBody GetBody(std::size_t index, const RoomGraphics& room, const CollisionRules& rules) const;
    // Its height changed (it fell, or rode up on something): where it's drawn moves, and whether it
    // shows over the map's tiles is worked out again (IsSpriteHighPriority, as LoadSprites does for a
    // sprite that moved)
    void SetZ(std::size_t index, int z, const RoomMap& map);
    // What it did this frame (QueuedAction), for its pose
    void SetAction(std::size_t index, uint16_t action);

    // In the room's order (RoomGraphics::entities)
    const std::vector<Entity>& GetEntities() const { return entities; }
    // The entities' own palettes: each different one once
    const std::vector<Palette>& GetPalettes() const { return palettes; }
    bool HasData() const { return data.types && data.rules; }

private:
    void Log(const std::string& message);
    SpritePose GetSpawnPose(const RoomEntity& placed, bool item, const SpriteSheet& sheet, uint8_t sprite) const;
    SpritePaletteRef GetPalette(const RoomEntity& placed, const EntityType& type, const RoomGraphics& room);

    Data data;
    std::vector<Entity> entities;
    std::vector<Palette> palettes;
    std::set<std::string> logged;
};

#endif // _ROOM_ENTITIES_H_
