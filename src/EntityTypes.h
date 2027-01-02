#ifndef _ENTITY_TYPES_H_
#define _ENTITY_TYPES_H_

#include "PaletteOps.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>

// What the game keeps for each type of entity (a room entity's type: RoomEntity::type), from
// entities/entities.yaml (liblandstalker's SpriteData::GetEntitiesMetadataYaml)
struct EntityType
{
    std::string name; // e.g. "Orc 1": for messages (several types can share one)
    // The sprite it is drawn with (SpriteGfxIdxLookup), by id. An item placed in a room is drawn
    // with the spawn rules' item sprite instead (InitialiseSprites never looks it up).
    uint8_t sprite = 0;

    // Its palettes (SpritePaletteLUT), loaded into the palette line it is drawn with: a low
    // palette's colours go to slots 2-7 and a high palette's to slots 8-14 (InitSpritePalettes,
    // spritepaletteload.asm). Genesis colours (0BGR). nullopt: it has none.
    static constexpr int LOW_PALETTE_FIRST_SLOT = 2;
    static constexpr int HIGH_PALETTE_FIRST_SLOT = 8;
    std::optional<std::array<uint16_t, 6>> low_palette;
    std::optional<std::array<uint16_t, 7>> high_palette;

    // Its voice in dialogue (SpriteIdToTalkSfx, looked up by the speaker's type): a sound effect,
    // 0 for none
    uint8_t talk_sfx = 0;

    // An item's (ItemProperties): every type from the spawn rules' first_item_type up has them
    struct ItemProperties
    {
        uint16_t use_verb = 0;     // The main string saying it was used, 12-27
        uint8_t equipment_index = 0;
        int max_quantity = 0;      // How many can be carried, 0-15
        uint16_t price = 0;
    };
    std::optional<ItemProperties> item_properties;

    // An enemy's (EnemyStats)
    struct EnemyStats
    {
        uint8_t health = 0;
        int attack = 0;            // 0-127
        uint8_t defence = 0;
        uint8_t gold_drop = 0;
        int item_drop = 0;         // An item id, 0-63
        // 0-7: into the spawn rules' item_drop_chances (1 in that many; 0 never)
        int item_drop_probability = 0;
    };
    std::optional<EnemyStats> enemy_stats;

    // The own colours of its palettes' files (engine only), the high palette's over the low one's
    OwnColours own{};
};

// By type (RoomEntity::type)
using EntityTypes = std::map<uint16_t, EntityType>;

// How the game spawns a room's entities as the room loads (InitialiseSprites,
// loadroomsprites.asm), which it keeps as its code's operands and a small table in its code: from
// entities/spawn_rules.yaml (liblandstalker's SpriteData::GetEntitySpawnRulesYaml). Sprites are ids
// (as GetSprite takes them); animations and frames count as SpritePose counts them.
struct EntitySpawnRules
{
    // The speed for each speed index (RoomEntity::speed: SpeedLUT, whose indices 6 and 7 read the
    // instruction after it)
    std::array<uint8_t, 8> speeds{};
    // Entity types from this one up are items, item id = type - first_item_type
    uint16_t first_item_type = 0;

    // Every item entity is drawn with item_sprite, in the pose its item id selects: animation
    // (id & item_animation_mask) >> item_animation_shift, frame id & item_frame_mask; mirrored by its
    // facing, whatever the sprite's animation flags
    uint8_t item_sprite = 0;
    uint8_t item_animation_mask = 0;
    int item_animation_shift = 0; // 0-15
    uint8_t item_frame_mask = 0;

    // An opened chest (one drawn with chest_sprite whose flag says it is open) shows frame
    // chest_opened_frame of the animation its facing selects, with size chest_opened_size and height
    // chest_opened_height in place of its sprite's
    uint8_t chest_sprite = 0;
    uint8_t chest_opened_frame = 0;
    uint8_t chest_opened_size = 0;
    uint8_t chest_opened_height = 0;

    // A sprite whose size (SpriteSheet::size) is at least wide_min_size moves wide_offset
    // sixteenths of a cell along x and y, to the middle of the cells it covers (CentreWideSprite)
    uint8_t wide_min_size = 0;
    uint8_t wide_offset = 0;

    // animation_offset is added to the animation the facing selects for a sprite whose packed
    // animation flags (SpriteSheet::animation_flags) equal animation_offset_flags exactly
    uint8_t animation_offset_flags = 0;
    uint8_t animation_offset = 0;

    // A pose given to every entity drawn with a sprite, in place of the animation its facing and
    // the animation offset select; mirrored by its facing (as other sprites are, unless their
    // animation flags forbid it) only if flip_with_facing
    struct SpawnPose
    {
        uint8_t animation = 0;
        uint8_t frame = 0;
        bool flip_with_facing = true;
    };
    std::map<uint8_t, SpawnPose> spawn_poses; // By sprite id

    // For each item drop probability (EntityType::EnemyStats::item_drop_probability), the chance an
    // enemy drops its item: 1 in that many, 0 never (ItemDropProbabilityLookup)
    std::array<uint16_t, 8> item_drop_chances{};

    // As the room loads, an item entity of item id life_stock_item is moved off screen while the
    // player's maximum health is at least life_stock_max_health, or once the room's Life Stock is
    // sold (RoomInfo::lifestock_flag); any other item is when the room already places as many of it
    // as the inventory has room for, but in room item_limit_exempt_room (InitialiseSprites)
    uint16_t life_stock_item = 0;
    uint16_t life_stock_max_health = 0;
    uint16_t item_limit_exempt_room = 0;

    // As the room loads, a sprite placed where another already stands that spawned drawn with
    // overlap_parking_sprite is moved off screen (InitSpritePositions, loadroomsprites.asm:583-586:
    // the game's ghosts, so that two in one place make one)
    uint8_t overlap_parking_sprite = 0;

    // A Life Stock kept for want of a sold flag sounds an alarm as its room loads, in the game's
    // debug mode only (GameStateRules::debug_mode_enable): life_stock_alarm_sound (a sound id),
    // a frame each, life_stock_alarm_beeps times (1-65536: InitialiseSprites' _lsBeepLoop,
    // move.w #beeps - 1,d7; trap #0; WaitUntilVBlank; dbf)
    int life_stock_alarm_beeps = 0;
    uint8_t life_stock_alarm_sound = 0;

    // As the room loads, a flag pass that ends the list (the cleared room's
    // multiple_entity_hides and the opened sprite door's locked_doors: _checkAndHide,
    // roomspriteflags.asm:177-195) writes $FFFF over the named slot's X:Y and, with this, every
    // later slot's too (the FIX_SPRITE_HIDE build: the US, European, German and French releases).
    // Without it (the Japanese release and the beta) the later slots keep their sprites behind the
    // end, and a spawn into the end slot (FindFreeSpriteSlot; InitSpawnedSprite keeps a non-zero
    // next slot) brings them back (RoomEntities::KeptAfterEnd)
    bool flag_hides_clear_later_slots = true;

    // As the room loads, the trees already cut (RoomEntityFlags::sacred_trees) are counted among the
    // entities drawn with this sprite (FindTree, roomspriteflags.asm:327-342). From
    // entities/combat.yaml's enemy_death (not spawn_rules.yaml), which the cut counts them by too
    // (combat::EnemyDamageRules::tree_graphic)
    uint8_t tree_graphic = 0;

    // How GetEnemyStats (loadroomsprites.asm:468-512) decodes an enemy's stats, from
    // entities/combat.yaml's enemy_stats (not spawn_rules.yaml): health invincible_health makes it
    // invincible (CF_INVINCIBLE); its attack is (attack & attack_mask) << attack_shift
    // (AttackStrength's high byte), its defence defence << defence_shift (Defence)
    struct EnemyStatsDecode
    {
        uint8_t invincible_health = 0;
        int defence_shift = 0;
        int attack_mask = 0;
        int attack_shift = 0;
    };
    EnemyStatsDecode enemy_stats;
};

#endif // _ENTITY_TYPES_H_
