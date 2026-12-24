#ifndef _CONDITION_DATA_H_
#define _CONDITION_DATA_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The conditions behaviour scripts' WaitForCondition ($36, {Condition: n}) waits on, as the archive
// holds them (entities/behaviours/conditions/, docs/assets_format.md), for the engine's evaluator:
// the same model as liblandstalker's Conditions (Conditions.h), which reads them strictly, without
// liblandstalker (src/assets/ConditionFiles.h converts). Each part means what the game's code does
// (triggeractions.asm, read per release by liblandstalker's ConditionCode.h), documented once in
// docs/assets_format.md: the evaluator gives each field its meaning.
//
// A condition is a list of cases tried in order: the first whose test holds runs its actions, in
// order, and gives its result (met: the script moves on to its next command in the same tick, as
// EB_WaitForCondition's bra.w ProcessNextCmdImmediately_2 does; not met: the entity's tick ends);
// if none holds, the condition gives otherwise_met.
namespace Cond {

// What a test reads of a body (the player or an entity), in liblandstalker's order (Conditions::Field)
enum class Field : uint8_t
{
    X,                 // X cell (player or entity)
    Y,                 // Y cell
    CELL,              // the pair [x, y]
    SUB_X,             // SubX: the position in the cell, 0-15
    SUB_Y,             // SubY
    FINE_X,            // x * 16 + sub_x
    FINE_Y,            // y * 16 + sub_y
    Z,                 // Z (word)
    Z_LOW,             // Z's low byte (the game compares a byte: $2F)
    FLOOR,             // FloorHeight
    ON_FLOOR,          // Z's low byte == FloorHeight (a byte compare: $20, $22)
    FACING,            // RotationAndSize >> 6: 0-3 NE SE SW NW (player only)
    ACTION,            // the word at $2C (QueuedAction:Action1): the ACT_ bits (actions.inc)
    PREVIOUS_ACTION,   // the word at $2E (PrevAction:AnimAction1)
    FALL_JUMP_RATE,    // FallRate:JumpRate word ($0E) (player only)
    HURT_TIMER,        // g_PlayerHurtTimer (player only)
    SPECIAL_ANIMATION, // g_PlayerAnimation (player only)
    STANDING_ON,       // SpriteUnderneath: a slot, or STANDING_ON_ (none, player, self, any)
    HOSTILE,           // InteractFlags bit 7 (entities only)
    INVINCIBLE,        // CurrentHealth's high byte is $FF (entities only)
    HEALTH,            // CurrentHealth in whole points: the word >> 8 ({max: 99} is the game's < $6400)
    PARKED,            // PARKED_: X byte $7F (x), X/Y word $7F7F (xy) (entities only)
    GRAVITY,           // FallRate bit 7 clear (entities only; writable)
    GROUND_TYPE,       // GroundType & $3F (entities only)
    HITBOX_Z_END_LOW,  // HitBoxZEnd's low byte ($2C) (entities only)
    CHEST_OPENED,      // CheckIfChestOpened of the slot's ChestIndex/AIState byte (entities only; read
                       // even for an entity that isn't a chest)
    NOT_SOLID,         // StateFlags bit 4 (spawn byte 6 bit 4: the archive's not_solid) (entities only; writable)
    WALK_BACKWARDS,    // CombatFlags bit 1 (player only; writable)
    // A room action's alone (rooms/room_actions.yaml): StateFlags bit 0 (SF_HIDDEN); the word at $2A
    // (BehavParam:BehavCmd)
    HIDDEN,
    BEHAVIOUR_WORD,
    COUNT
};

// The archive's name of each field, by Field
inline const char* GetFieldName(Field field)
{
    static const char* const names[] = { "x", "y", "cell", "sub_x", "sub_y", "fine_x", "fine_y", "z", "z_low", "floor",
        "on_floor", "facing", "action", "previous_action", "fall_jump_rate", "hurt_timer", "special_animation", "standing_on",
        "hostile", "invincible", "health", "parked", "gravity", "ground_type", "hitbox_z_end_low", "chest_opened", "not_solid",
        "walk_backwards", "hidden", "behaviour_word" };
    static_assert(sizeof(names) / sizeof(names[0]) == static_cast<std::size_t>(Field::COUNT));
    return names[static_cast<std::size_t>(field)];
}

// STANDING_ON's values besides a slot (the room's entities from 0)
constexpr int64_t STANDING_ON_NONE = -1;   // nothing (SpriteUnderneath $FFFF)
constexpr int64_t STANDING_ON_PLAYER = -2; // the player
constexpr int64_t STANDING_ON_SELF = -3;   // the waiting entity
constexpr int64_t STANDING_ON_ANY = -4;    // anything (not none)
// PARKED's values
constexpr int64_t PARKED_NO = 0;  // X byte not $7F
constexpr int64_t PARKED_X = 1;   // X byte $7F, Y byte not $7F
constexpr int64_t PARKED_XY = 2;  // X/Y word $7F7F
constexpr int64_t PARKED_ANY = 3; // X byte $7F (x or xy)

// g_ControllerPlayback: its word, its high byte (the buttons fed to the pad) and its low byte
// (g_ControllerPlaybackTimer)
enum class PlaybackField : uint8_t { WORD, INPUT, TIMER };

// A value read as the test runs: "self.x+1", "player.z", "entity(1).cell", "memory.last_pos"
struct Reference
{
    enum class Base : uint8_t { SELF, PLAYER, ENTITY, MEMORY };
    Base base = Base::SELF;
    int64_t slot = 0;        // ENTITY
    Field field = Field::X;  // SELF, PLAYER, ENTITY
    std::string memory;      // MEMORY: a name the condition declares
    int64_t offset = 0;      // Added (numbers only)
    bool operator==(const Reference&) const = default;
};

// A number (a bool is 0/1, a facing 0-3, a STANDING_ON or PARKED value), a cell, or a reference
struct Operand
{
    enum class Kind : uint8_t { NUMBER, CELL, REFERENCE };
    Kind kind = Kind::NUMBER;
    int64_t number = 0; // NUMBER; CELL: x
    int64_t y = 0;      // CELL
    Reference reference;
    bool operator==(const Operand&) const = default;
};

// EQ NE MIN MAX ANY_BITS NO_BITS: operands[0]; RANGE: [lo, hi] inclusive; ONE_OF: any of them;
// MASK_EQ: (value & operands[0]) == operands[1]. MIN is >=, MAX <=. A CELL compares both halves.
struct Comparison
{
    enum class Op : uint8_t { EQ, NE, MIN, MAX, RANGE, ONE_OF, ANY_BITS, NO_BITS, MASK_EQ };
    Op op = Op::EQ;
    std::vector<Operand> operands;
    bool operator==(const Comparison&) const = default;
};

struct FieldTest
{
    Field field = Field::X;
    Comparison comparison;
    bool operator==(const FieldTest&) const = default;
};

struct PlaybackTest
{
    PlaybackField field = PlaybackField::WORD;
    Comparison comparison;
    bool operator==(const PlaybackTest&) const = default;
};

struct MemoryTest
{
    std::string name;
    Comparison comparison;
    bool operator==(const MemoryTest&) const = default;
};

enum class Quantifier : uint8_t { ALL, ANY, NONE };

// A room action's retype: the slots' new type and look
struct Retype
{
    int64_t type = 0;
    int64_t graphic = 0;
    int64_t palette = 0;
    int64_t height = 0;
    int64_t rotation_and_size = 0;
    bool operator==(const Retype&) const = default;
};

struct Test
{
    enum class Kind : uint8_t
    {
        ALL,      // every child holds (a YAML list, or all:)
        ANY,      // some child holds
        NOT,      // children[0] doesn't hold
        PLAYER,   // every field test holds of the player
        SELF,     // ... of the waiting entity
        ENTITY,   // ... of room entity slot (a slot past the room's entities reads as a cleared slot)
        ENTITIES, // quantifier over slots (in order), or every room entity in room order if none:
                  // children[0] is the body test
        BODIES,   // quantifier over the player, then every entity in room order: children[0]
        FIELDS,   // a body test: every field test holds of the body
        FLAGS,    // every flag of set is set, every flag of clear is clear (g_Flags bits)
        ITEM,     // carried (the inventory's count nibble isn't 0 / is 0), or count compared (an item
                  // never carried counts 0)
        PLAYBACK, // every playback test holds
        MEMORY,   // every memory test holds
        // A room action's alone:
        FLAG_NUMBER, // the number flags low .. low + bits - 1 make (low the least significant) compared by value
        PAD          // the controller port's state byte equals state
    };
    Kind kind = Kind::ALL;
    std::vector<Test> children;
    std::vector<FieldTest> fields;
    int64_t slot = 0;
    std::optional<std::vector<int64_t>> slots;
    Quantifier quantifier = Quantifier::ALL;
    std::vector<int64_t> set;
    std::vector<int64_t> clear;
    int64_t item = 0;
    std::optional<bool> carried;
    std::optional<Comparison> count;
    std::vector<PlaybackTest> playback;
    std::vector<MemoryTest> memory;
    int64_t low = 0;                 // FLAG_NUMBER
    int64_t bits = 0;                // FLAG_NUMBER: 1-16
    std::optional<Comparison> value; // FLAG_NUMBER
    int64_t port = 0;                // PAD: 1 or 2
    int64_t state = 0;               // PAD
    bool operator==(const Test&) const = default;
};

struct Action
{
    enum class Kind : uint8_t
    {
        SOUND,      // queue sound command value (trap #0)
        SET_FLAG,   // set flag value
        CLEAR_FLAG, // clear flag value
        SET,        // write fields (all BOOL: gravity, not_solid, walk_backwards) of target, or memory
        HIDE,       // HideSprite each of slots, in order
        IF,         // test[0] holds: run then, else otherwise
        // A room action's alone:
        END_LIST,   // slot value's X:Y word becomes $FFFF (the room's sprite list ends there)
        RETYPE      // slots take retype's type, graphic, palette, height and rotation_and_size
    };
    enum class Target : uint8_t { SELF, PLAYER, ENTITY, ENTITIES, MEMORY, PLAYBACK };
    Kind kind = Kind::SOUND;
    int64_t value = 0;
    Target target = Target::SELF;
    int64_t slot = 0;
    std::vector<int64_t> slots;
    // SET: the fields written and their values (a condition's: BOOL 0/1; a room action's: a
    // facing, PARKED_X, a cell, a number too), applied by a room action in Field order
    std::vector<std::pair<Field, Operand>> fields;
    std::vector<std::pair<std::string, Operand>> memory;
    std::vector<std::pair<PlaybackField, int64_t>> playback; // SET PLAYBACK (a room action's)
    Retype retype;                                           // RETYPE
    std::vector<Test> test;
    std::vector<Action> then;
    std::vector<Action> otherwise;
    bool operator==(const Action&) const = default;
};

// A value a condition keeps between its tests
struct MemoryDeclaration
{
    enum class Type : uint8_t { CELL, U8, U16, BOOL };
    // SESSION: from the game's start (or a load) to its end, kept through room loads, never saved
    // ($74's g_TriggerSprite2LastPos); ROOM: back to initial on each room load
    enum class Scope : uint8_t { SESSION, ROOM };
    std::string name;
    Type type = Type::U16;
    Operand initial;
    Scope scope = Scope::SESSION;
    bool operator==(const MemoryDeclaration&) const = default;
};

struct Case
{
    Test when;
    std::vector<Action> actions;
    bool met = true;
    bool operator==(const Case&) const = default;
};

struct Condition
{
    int id = 0;
    std::string name;
    std::vector<MemoryDeclaration> memory;
    std::vector<Case> cases;
    bool otherwise_met = false;
    // An engine-only condition written in Lua (reserved: the engine has no Lua condition runner
    // yet, so its waiters stop UNSUPPORTED). No cases or memory then.
    std::optional<std::string> lua;
    bool operator==(const Condition&) const = default;
};

// Every condition of the archive, by id (0-255; ids may be sparse)
struct ConditionSet
{
    std::map<int, Condition> conditions;

    bool operator==(const ConditionSet&) const = default;
    const Condition* Find(int id) const
    {
        const auto it = conditions.find(id);
        return it == conditions.cend() ? nullptr : &it->second;
    }
};

} // namespace Cond

#endif // _CONDITION_DATA_H_
