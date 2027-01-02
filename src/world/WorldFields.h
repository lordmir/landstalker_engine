#ifndef _WORLD_FIELDS_H_
#define _WORLD_FIELDS_H_

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

// The game's state as conditions and scripts read it: one vocabulary for the archive's YAML
// conditions (liblandstalker's Conditions, the WaitForCondition design's field names) and the Lua
// API (docs/lua_api.md), whose names, bodies and encodings are the same. A test
// (tests/lua/WorldFields.cpp) checks this table against liblandstalker's.
namespace world
{
    // A body: a room entity by its index in the room from 0 (the archive's Slot; the game's sprite
    // k + 1), or the player. The values equal liblandstalker's STANDING_ON_PLAYER and _NONE, so a
    // STANDING_ON read is a body.
    constexpr int PLAYER = -2;
    constexpr int NOBODY = -1;

    // Engine state a read or write needs that the engine may not keep yet. World::Available says
    // which the world keeps; touching one it hasn't throws Unsupported.
    enum Feature : uint32_t
    {
        GAME_STATE = 1u << 0,    // flags, items, gold and health (a GameState)
        HEALTH = 1u << 1,        // per-entity CurrentHealth, invincible
        CHEST_INDEX = 1u << 2,   // an entity's chest index (g_ChestOpenFlags' bit)
        PREV_ACTION = 1u << 3,   // the player's PrevAction word
        PLAYER_STATUS = 1u << 4, // g_PlayerHurtTimer, g_PlayerAnimation
        PLAYBACK = 1u << 5,      // g_ControllerPlayback
        ATTACK_BITS = 1u << 6,   // the action word's attack bits ($0700: the sword's swing)
        MEMORY = 1u << 7,        // declared values (GameState's script and condition values)
        LUA_STATE = 1u << 8,     // API 2's (docs/lua_api.md): the fields the Lua API alone has, the story's
                                 // writes, chests, rooms visited, items given and taken, the equipment
        DAMAGE_BIT = 1u << 9,    // the action word's take-damage bit ($2000)
        ENEMY_AI = 1u << 10,     // (API 10) enemy AI's: its state bytes, AnimPhase, the kit (World::OnTick...)
    };
    constexpr uint32_t ALL_FEATURES = (1u << 11) - 1;
    // Its name, for messages and engine.has(): "game_state", "health", "chest_index",
    // "previous_action", "player_status", "playback", "attack_bits", "memory", "lua_state",
    // "damage_bit"; "" for no one feature
    std::string_view FeatureName(uint32_t feature);
    // The names of the bits of features, joined by ", "
    std::string FeatureNames(uint32_t features);
    // The feature of that name, or 0
    uint32_t FindFeature(std::string_view name);

    // liblandstalker's Conditions::Field without CELL (an x/y pair: the evaluator reads X and Y), and
    // TYPE (the Lua API's)
    enum class Field : uint8_t
    {
        X, Y, SUB_X, SUB_Y, FINE_X, FINE_Y, Z, Z_LOW, FLOOR, ON_FLOOR, FACING, ACTION, PREVIOUS_ACTION,
        FALL_JUMP_RATE, HURT_TIMER, SPECIAL_ANIMATION, STANDING_ON, HOSTILE, INVINCIBLE, HEALTH, PARKED,
        GRAVITY, GROUND_TYPE, HITBOX_Z_END_LOW, CHEST_OPENED, NOT_SOLID, WALK_BACKWARDS,
        TYPE, // the entity type (RoomEntity::type, Dialogue & $3FF): the Lua API's alone
        // The Lua API's alone too (LUA_STATE): Speed, the size and height, SpriteGraphic,
        // StateFlags' hidden and carried bits, InteractFlags' liftable, no_rotate, frictionless and
        // no_draw bits
        SPEED, SIZE, HEIGHT, GRAPHIC, HIDDEN, CARRIED, LIFTABLE, NO_ROTATE, FRICTIONLESS, NO_DRAW,
        // (API 10) The enemy AI's (ENEMY_AI, Lua only, written by Lua too): AIState, AICounter,
        // AnimPhase (bytes), InteractFlags' IF_HURT (hurt); CentreX and CentreY (words, read only),
        // which the AI's box tests take; and the action word, which the AI writes (its poses)
        AI_STATE, AI_COUNTER, ANIM_PHASE, HURT, CENTRE_X, CENTRE_Y,
        // (API 11) The enemy AI's too: BehavParam (the byte after the script's command, which a walk
        // counts down: the rushes' "fewer than n ticks left"), read only; CombatFlags' CF_INVINCIBLE
        // (invulnerable: the sword and thrown objects clink, no damage), which the guards and blocks
        // set and clear
        BEHAVIOUR_PARAM, INVULNERABLE,
        // (API 11) BehavCmd (the script's current command, the BehavParam word's low byte: a hopper
        // rolls only once its script has stopped, both bytes 0), read only
        BEHAVIOUR_COMMAND,
        // (API 13, CB9) The enemy AI's too: HitBoxZEnd (the box's top, a word: z_end; the player's
        // read too), written by the ambushers and the drainers; CombatFlags' CF_ALT_ANIM_BANK (the
        // second animation bank: an ambusher down or disguised); AnimCtrl's AC_FRAME_DIRTY (its pose
        // to be reset at the next frame update: a respawned ghost's), read only
        Z_END, ALT_ANIM_BANK, FRAME_DIRTY,
        // (API 14, CB12A) The bosses' (ENEMY_AI, written in AI): AnimationIndex and AnimationFrame (words,
        // the game's units: a pose's animation and frame times 4) and AnimCtrl (its low 7 bits: whether
        // UpdateSpriteFrame animates it at all, 0 holding the pose as written; bit 7 AC_FRAME_DIRTY), Mir's
        // forced cast pose and frozen hover; FallRate (the byte: its low 5 bits the fall's count, bit 7
        // FALLR_NO_GRAVITY), Zak's bset #8 (bit 0); RepeatPtr's high word, where Zak's dive keeps its
        // commit height (move.w d0,RepeatPtr(a5))
        ANIMATION, ANIMATION_FRAME, ANIM_CTRL, FALL_RATE, REPEAT_WORD,
        // (API 14, CB12A for CB12B's list too) RenderFlags' RF_LAYOUT_DIRTY (Mir's, Gola's bset: the
        // frame's LoadSprites lists the sprite and reloads its tiles; SpriteBody::layout_dirty)
        LAYOUT_DIRTY,
        // (API 14, CB12B) TileSource's word (its palette line bits 13-14, TS_HFLIP bit 11, the tiles'
        // VRAM place below: the axes' $24C0, Zak's $44C0, written after a spawn) and its TS_HFLIP
        // alone (Gola's swoop: bset/bclr #TS_HFLIP)
        TILE_SOURCE, HFLIP,
        // (API 16) The transformations': SpriteType (the player's, whose bytes are their appearance's,
        // PlayerLook; an entity's is its type's low byte) and AnimFlags (both). With them the player's
        // AnimCtrl (ANIM_CTRL) is kept too, and their SpriteGraphic (GRAPHIC) is written
        SPRITE_TYPE, ANIM_FLAGS,
        COUNT_
    };
    // How a field's value is encoded in a World::Read: INT as it is; BOOL 0 or 1; FACING 0-3 (NE, SE,
    // SW, NW: RotationAndSize >> 6); PARKED 0 (no), 1 (x: X byte $7F) or 2 (xy: X/Y word $7F7F); BODY
    // a slot, NOBODY or PLAYER
    enum class Kind : uint8_t { INT, BOOL, FACING, PARKED, BODY };
    constexpr int PARKED_NO = 0;
    constexpr int PARKED_X = 1;
    constexpr int PARKED_XY = 2;
    struct FieldInfo
    {
        std::string_view name; // the conditions' YAML key and the Lua property: one spelling
        Field field;
        Kind kind;
        bool player, entity;   // the bodies it is on
        bool writable;         // gravity, not_solid, walk_backwards: a BOOL
        uint32_t needs;        // Feature bits
        bool lua_only = false;     // not a YAML condition's (TYPE and the LUA_STATE fields)
        bool lua_writable = false; // the Lua API writes it too (needs LUA_STATE to): hostile, facing,
                                   // speed, liftable, no_rotate, frictionless, no_draw; (API 10, needs
                                   // ENEMY_AI to) action, ai_state, ai_counter, anim_phase, hurt;
                                   // (API 11) invulnerable
        // The most an INT field's value is: a byte's ($FF), the action word's and the centre's ($FFFF)
        int64_t max = 0xFF;
        // (API 16) The player's is their appearance's (PlayerLook): written by the Lua API whatever
        // lua_writable says (an entity's graphic isn't: World::SwapAppearance), and it needs LUA_STATE
        bool player_look = false;
    };
    // In the Field order
    std::span<const FieldInfo> Fields();
    const FieldInfo& GetField(Field field);
    const FieldInfo* FindField(std::string_view name);

    // Thrown by a read or write of state the world doesn't keep
    struct Unsupported
    {
        uint32_t missing; // Feature bits
    };
}

#endif // _WORLD_FIELDS_H_
