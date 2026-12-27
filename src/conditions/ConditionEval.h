#ifndef _CONDITION_EVAL_H_
#define _CONDITION_EVAL_H_

#include "conditions/ConditionData.h"
#include "world/World.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// The evaluator of the archive's WaitForCondition conditions (ConditionData.h: what
// docs/assets_format.md says each field and action means, which is what the game's handler does,
// triggeractions.asm): a condition's cases tried in order over a world::World, the first that holds
// running its actions in order and giving its result. The engine runs it over EngineWorld (the room's
// bodies and the session's game state, EngineWorld.h); the tests over the game's RAM, to compare it
// with each release's own handlers run on a 68000 (tests/conditions/EngineOracle.cpp).
//
// Every read and write goes through the world, in the order the condition names them, so that:
// - a write is kept for the undo of the tick it is in (the world's journal: EngineWorld's
//   TickJournal), and a later term, case or action sees it;
// - a read of state the world doesn't keep (world::World::Available: per-entity health, chest
//   indexes, the player's previous action and status, the controller playback, the attack bits)
//   throws world::Unsupported when it is made. Tests only read, so a term of an all or an any (a
//   list, a field map, a quantifier) that throws is passed over: a later term that decides (a false
//   in an all, a true in an any) gives the answer, and only an answer that hangs on what the engine
//   lacks stops the run. A condition whose answer doesn't is answered exactly (a room whose hostile
//   entities are all parked opens a "no live enemy" gate without reading a health).
// - nothing is built for the debug view's text unless it is asked for (Explain), and quantifiers
//   go over the room's entities without a list of them: a run's field tests allocate nothing,
//   whatever the room's size (declared values are looked up by their key, MemoryKey).
// No randomness, clock, floats or hashed containers: the same world gives the same answer and the
// same writes, native or web.
namespace cond
{
    // The bits of the action word that only the sword and combat set (actions.inc: $0100-$0700 the
    // attack or special animation number, $2000 take damage): a condition that tests them by mask
    // (any_bits, no_bits, mask) needs world::ATTACK_BITS for the first and world::DAMAGE_BIT for the
    // second, a mask read as it runs both ($35 and $33 of the game's, design decision 7).
    // Whole-word comparisons (0 or a value) don't: idle reads alike in both.
    constexpr int64_t ATTACK_BITS_MASK = 0x0700;
    constexpr int64_t DAMAGE_BIT_MASK = 0x2000;

    // The world's field a condition's field reads (CELL is X and Y, read as a pair)
    world::Field WorldField(Cond::Field field);

    // The key and lifetime of a condition's declared value in the world (world::World::Value):
    // "condition.<id>.<name>", SESSION or ROOM as declared
    std::string MemoryKey(int id, const std::string& name);
    world::Lifetime MemoryLifetime(const Cond::MemoryDeclaration& declaration);
    // A cell as a declared value holds it: x in the high 32 bits, y in the low
    int64_t PackCell(int64_t x, int64_t y);
    void UnpackCell(int64_t value, int64_t& x, int64_t& y);

    // Everything a condition may touch that a world may not keep (world::Feature bits): the
    // features of every field it names (FieldInfo::needs), GAME_STATE for flags and items, MEMORY
    // for declared values, PLAYBACK, and ATTACK_BITS and DAMAGE_BIT for a mask over them. For messages and the
    // debug view: the evaluator stops only on what a run reaches.
    uint32_t Features(const Cond::Condition& condition);

    // A condition prepared once, as an archive's behaviours are taken up: its label for messages
    // ("2 NoLiveEnemies"), where its file is, and its features
    struct Compiled
    {
        const Cond::Condition* condition = nullptr;
        std::string label;
        std::string where; // "entities/behaviours/conditions/Condition002.yaml"
        uint32_t features = 0;
    };
    // Every condition of a set by id (0-255); the set must outlive it
    class Table
    {
    public:
        Table() = default;
        explicit Table(const Cond::ConditionSet& set);
        // nullptr if the set has no condition id
        const Compiled* Find(int id) const;

    private:
        std::array<Compiled, 256> entries{};
    };

    // What a run did besides its writes (which are in the world)
    struct Outcome
    {
        bool met = false;
        // The case that decided (from 0), or -1: none held, Otherwise gave the result
        int decided = -1;
    };
    // Runs condition for the waiting entity self (a room entity, from 0) over world: its reads,
    // then its actions' writes, in order. Throws world::Unsupported at the first read or write of
    // what the world doesn't keep, the writes made before it left in the world (its caller rolls
    // them back: world::World::Mark and RollBack).
    Outcome Evaluate(const Cond::Condition& condition, world::World& world, int self);

    // The controller ports a room action's pad test reads (g_Controller1State, g_Controller2State:
    // the buttons held, one byte each): the engine has no second pad, so its port 2 reads 0, never
    // held (the stock chain's debug test of A+C+Start on pad 2, room 665). The reader refuses a test
    // of port 1, whose buttons as a room loads the engine doesn't keep: state[0] is never read.
    struct Ports
    {
        uint8_t state[2] = {0, 0}; // ports 1 and 2
        uint8_t Read(int64_t port) const { return port == 1 || port == 2 ? state[port - 1] : 0; }
    };
    // A room action's test (rooms/room_actions.yaml, src/rooms/RoomActions.h) over world: the
    // conditions' tests, which mean there what they mean in a condition (no self or memory: the
    // reader refuses them in a room action), and the room actions' own: flag_number (the number the
    // flags low .. low + bits - 1 make, low the least significant bit, compared) and pad (a port's
    // state byte equal to state, read from ports). Reads only. Throws world::Unsupported at the first
    // read of what the world doesn't keep that decides the answer, as Evaluate does.
    bool Holds(const Cond::Test& test, const world::World& world, const Ports& ports);

    // The debug view: the condition's tests over world, read only (no action runs), each term as it
    // came out, in the order the run would read them: "case 1: player.y 0x22 [max 0x20] no -> not
    // met (otherwise: not met)". What the world doesn't keep reads "(needs health)".
    std::string Explain(const Cond::Condition& condition, const world::World& world, int self);
}

#endif // _CONDITION_EVAL_H_
