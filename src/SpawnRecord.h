#ifndef _SPAWN_RECORD_H_
#define _SPAWN_RECORD_H_

#include "EntityBehaviours.h"
#include "SpriteCollision.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// A room entity's record in the game's sprite table as the room loads (InitSprites,
// loadroomsprites.asm:6-12), in the fields the load's passes read and write. InitialiseSprites makes
// it (RoomEntities::Spawn); CheckFlags' passes change it (DoCustomRoomActions: the room actions,
// RoomAct::Run over a RoomAct::SpawnWorld; then the flag tables: RoomEntities::ApplyFlagTables);
// InitSpritePositions then makes the bodies from the records, in order, up to the end of the list
// (RoomEntities::Place, RoomSession). The behaviours take their scripts and their Init* fields from
// it (EntityBehaviours::Reset), not from the bodies: the game saves those before CheckFlags.
//
// The cells are the engine's (a hand-made room may be wider than the game's 64 cells): where the game
// writes $7F or $FFFF into X and Y, the record says so (parked, ends_list) instead.
struct SpawnRecord
{
    // X and Y (the cells, wide sprites centred: _centreWide), SubX and SubY, Z
    int x = 0;
    int y = 0;
    uint8_t sub_x = 0;
    uint8_t sub_y = 0;
    uint16_t z = 0;
    // Out of the room: its X byte at $7F (the item rules' move.b #$7F,X, which leaves Y), or X and Y
    // (HideSprite's MoveSpriteOffscreen). InitSpritePositions skips it: no box is worked out.
    SpriteBody::Parked parked = SpriteBody::Parked::NO;
    // Its X byte has bit 7 set (X:Y $FFFF, as InitialiseSprites' end marker after the last record):
    // every walk of the sprite table stops here, so it and every later record are out of the room
    // (EndOfList). A later write of $7F to its X (HideSprite) or of a cell brings them back.
    bool ends_list = false;
    uint8_t facing = 0;      // RotationAndSize & $C0 (SpriteBody::FACING_*)
    uint8_t size = 0;        // RotationAndSize's size, from its sprite's sheet
    uint8_t height = 0;      // Height
    uint8_t graphic = 0;     // SpriteGraphic
    uint16_t type = 0;       // RoomEntity::type (Dialogue & $3FF: SpriteType, its low byte)
    uint8_t palette = 0;     // TileSource's palette select (RoomEntity::palette & 3)
    uint8_t interact = 0;    // InteractFlags
    uint8_t state_flags = 0; // StateFlags: SF_HIDDEN, not solid
    uint8_t combat = 0;      // CombatFlags: CF_INVINCIBLE, from its type's enemy stats; an ambush's CF_ALT_ANIM_BANK
    uint8_t gold = 0;        // GoldOrChestContents: an item's id, a hostile's gold (its enemy stats)
    uint8_t ai_state = 0;    // AIState: an ambush's AI_STATE_AMBUSH (_initAmbush, which _chkEnemyType keeps), else 0
    uint8_t fall_rate = 0;   // FallRate: its no-gravity bit
    // Its script as LoadSpriteBehaviour loaded it, the phase stagger taken off its BehavParam
    // (InitialiseSprites, :432-441): BehavParam and BehavCmd are its word
    BehaviourState script;
    // Its script as _saveInitState copies it into InitBehavParam and InitBehaviourLUTPtr (:524-537),
    // before CheckFlags: the room actions' and the permanent switches' clr.w BehavParam leave it
    BehaviourState init_script;
    // What _saveInitState copies into the Init* fields, last in InitialiseSprites (:524-537), before
    // CheckFlags: what ResetToInitParams and MoveUpToInitPos go back to
    EntityBehaviours::Entity::Spawn init;
    // Why it is parked, for what the engine draws (not the game's): by HideSprite as the room loaded
    // (the flag tables), or by the item rules (InitialiseSprites)
    bool hidden_by_flags = false;
    bool hidden_by_items = false;
    // A room action set its facing (SetSpriteFacing): SetSpriteRotationAnimFlags posed it for that
    // facing (Place poses it so). A retype's RotationAndSize doesn't: its pose stays as it spawned.
    bool pose_refresh = false;
    // RenderFlags' RF_LAYOUT_DIRTY, which a room action's retype sets (bset #RF_LAYOUT_DIRTY), and a
    // pressed switch's (CheckPermanentSwitchFlags)
    bool layout_dirty = false;
    // The AnimationIndex a flag table wrote (CheckPermanentSwitchFlags' move.w #$4: animation 1, its
    // frame and flip as they were), which Place poses it with
    std::optional<uint16_t> animation_index;
};

// HideSprite on a record (enemyaicommon.asm:9-23): SF_HIDDEN, and X and Y at $7F (with the high bytes
// of its centre and box, which InitSpritePositions hasn't worked out yet). A record that ended the
// list doesn't any more.
inline void HideRecord(SpawnRecord& record)
{
    record.state_flags |= SpriteBody::SF_HIDDEN;
    record.parked = SpriteBody::Parked::XY;
    record.ends_list = false;
    record.hidden_by_flags = true;
}

// How many records come before the end of the list: the first that ends it, or all of them
inline std::size_t EndOfList(const std::vector<SpawnRecord>& records)
{
    for (std::size_t k = 0; k < records.size(); ++k)
    {
        if (records[k].ends_list)
        {
            return k;
        }
    }
    return records.size();
}

#endif // _SPAWN_RECORD_H_
