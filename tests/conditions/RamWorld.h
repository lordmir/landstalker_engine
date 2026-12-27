// tests/conditions/RamWorld.h: the archive's WaitForCondition conditions (src/conditions/ConditionData.h)
// evaluated over the game's RAM (m68k/RamState.h), each field and action meaning what
// docs/assets_format.md says the game's code does. Comparing it with the ROM's own handlers run by
// the oracle (m68k/ConditionOracle.h) checks that a condition file means what its handler does
// (design §6.2's "evaluator over a RamWorld"); the engine's evaluator is checked against this one
// over states mapped both ways (design §6.3).
//
// It is a reference, not the engine: it reads the RAM as the game lays it out (bytes, the sprite
// table of the player and 15 entities, the list's end marker), and a slot past the table or a value
// the RAM can't hold throws Unrepresentable. Given a mask of what a world keeps (world::Feature
// bits: the engine's), a read of anything else throws world::Unsupported, passed over in an all or
// an any that another term decides (Pending), as the engine's evaluator stops (the scenarios' model
// stops where the engine does by it).
//
// Header-only, C++20.
#pragma once

#include "conditions/ConditionData.h"
#include "m68k/RamState.h"
#include "world/WorldFields.h"

#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ram_world
{
    using cond_oracle::Body;
    using cond_oracle::RamState;
    namespace ram = cond_oracle::ram;
    namespace field = cond_oracle::field;

    struct Unrepresentable : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };

    // Where a condition's declared memory lives in RAM, by condition id and name: the game keeps
    // one such value, $74's last position, g_TriggerSprite2LastPos (ram.inc:631, X then Y bytes)
    inline uint32_t MemoryAddress(int id, const std::string& name)
    {
        if (id == 0x74 && name == "last_pos")
        {
            return ram::TRIGGER_SPRITE2_LAST_POS;
        }
        throw Unrepresentable("condition " + std::to_string(id) + "'s memory " + name + " has no RAM");
    }

    // A value: a number, or a cell (x in a, y in b)
    struct Value
    {
        int64_t a = 0;
        int64_t b = 0;
        bool cell = false;
        bool operator==(const Value&) const = default;
    };

    struct Outcome
    {
        bool met = false;
        std::vector<int> sounds; // trap #0's ids, in order
    };

    class Evaluator
    {
    public:
        Evaluator(const Cond::Condition& condition_, RamState& state_, uint32_t available_ = ~0u)
            : condition(condition_), state(state_), available(available_)
        {
        }

        // Runs the condition on the state: its writes go into the state
        Outcome Run()
        {
            if (condition.lua)
            {
                throw Unrepresentable("a Lua condition");
            }
            for (const Cond::Case& c : condition.cases)
            {
                if (Holds(c.when, nullptr))
                {
                    Do(c.actions);
                    outcome.met = c.met;
                    return outcome;
                }
            }
            outcome.met = condition.otherwise_met;
            return outcome;
        }

    private:
        const Cond::Condition& condition;
        RamState& state;
        uint32_t available;
        Outcome outcome;

        void Need(uint32_t features) const
        {
            if (features & ~available)
            {
                throw world::Unsupported{features & ~available};
            }
        }

        // A body: the player (slot -2) or a room entity
        static constexpr int PLAYER = -2;

        Body BodyOf(int slot)
        {
            if (slot == PLAYER)
            {
                return state.Player();
            }
            if (slot < 0 || slot > 14)
            {
                throw Unrepresentable("slot " + std::to_string(slot) + " is past the game's sprite table");
            }
            return state.Entity(slot);
        }

        // SpriteUnderneath decoded: a slot, the player, or none (bit 15 set). Offsets that aren't a
        // sprite's are no value the engine has.
        int64_t StandingOn(const Body& b)
        {
            const uint16_t w = b.Underneath();
            if (w & 0x8000)
            {
                return Cond::STANDING_ON_NONE;
            }
            if (w % ram::SPRITE_SIZE != 0 || w / ram::SPRITE_SIZE >= ram::SPRITE_SLOTS)
            {
                throw Unrepresentable("SpriteUnderneath $" + std::to_string(w) + " is no sprite's offset");
            }
            return w == 0 ? Cond::STANDING_ON_PLAYER : static_cast<int64_t>(w / ram::SPRITE_SIZE) - 1;
        }

        Value Read(const Body& b, Cond::Field f)
        {
            using F = Cond::Field;
            const auto n = [](int64_t v) { return Value{v, 0, false}; };
            switch (f)
            {
            case F::X: return n(b.X());
            case F::Y: return n(b.Y());
            case F::CELL: return Value{b.X(), b.Y(), true};
            case F::SUB_X: return n(b.SubX());
            case F::SUB_Y: return n(b.SubY());
            case F::FINE_X: return n(b.X() * 16 + b.SubX());
            case F::FINE_Y: return n(b.Y() * 16 + b.SubY());
            case F::Z: return n(b.Z());
            case F::Z_LOW: return n(b.Z() & 0xFF);
            case F::FLOOR: return n(b.FloorHeight());
            case F::ON_FLOOR: return n((b.Z() & 0xFF) == b.FloorHeight());
            case F::FACING: return n(b.Facing() >> 6);
            case F::ACTION: return n(b.Action());
            case F::PREVIOUS_ACTION: Need(world::PREV_ACTION); return n(b.PrevAction());
            case F::FALL_JUMP_RATE: return n(b.U16(field::FALL_RATE));
            case F::HURT_TIMER: Need(world::PLAYER_STATUS); return n(state.PlayerHurtTimer());
            case F::SPECIAL_ANIMATION: Need(world::PLAYER_STATUS); return n(state.PlayerAnimation());
            case F::STANDING_ON: return n(StandingOn(b));
            case F::HOSTILE: return n(b.Hostile());
            case F::INVINCIBLE: Need(world::HEALTH); return n((b.Health() >> 8) == 0xFF);
            case F::HEALTH: Need(world::HEALTH); return n(b.Health() >> 8);
            case F::PARKED: return n(b.X() != 0x7F ? Cond::PARKED_NO : b.Y() == 0x7F ? Cond::PARKED_XY : Cond::PARKED_X);
            case F::GRAVITY: return n(b.Gravity());
            case F::GROUND_TYPE: return n(b.GroundType() & 0x3F);
            case F::HITBOX_Z_END_LOW: return n(b.HitBoxZEnd() & 0xFF);
            case F::CHEST_OPENED: Need(world::CHEST_INDEX); return n(state.ChestOpened(b.ChestIndex()));
            case F::NOT_SOLID: return n((b.StateFlags() >> 4) & 1);
            case F::WALK_BACKWARDS: return n((b.CombatFlags() >> 1) & 1);
            case F::HIDDEN:
            case F::BEHAVIOUR_WORD:
            case F::COUNT: break; // the room actions' own fields: not a condition's
            }
            throw std::logic_error("no such field");
        }

        Value Resolve(const Cond::Operand& o)
        {
            switch (o.kind)
            {
            case Cond::Operand::Kind::NUMBER: return Value{o.number, 0, false};
            case Cond::Operand::Kind::CELL: return Value{o.number, o.y, true};
            case Cond::Operand::Kind::REFERENCE: break;
            }
            const Cond::Reference& r = o.reference;
            Value v;
            switch (r.base)
            {
            case Cond::Reference::Base::SELF: v = Read(state.Self(), r.field); break;
            case Cond::Reference::Base::PLAYER: v = Read(state.Player(), r.field); break;
            case Cond::Reference::Base::ENTITY: v = Read(BodyOf(static_cast<int>(r.slot)), r.field); break;
            case Cond::Reference::Base::MEMORY: v = ReadMemory(r.memory); break;
            }
            if (!v.cell)
            {
                v.a += r.offset;
            }
            return v;
        }

        const Cond::MemoryDeclaration& Declared(const std::string& name) const
        {
            for (const auto& m : condition.memory)
            {
                if (m.name == name)
                {
                    return m;
                }
            }
            throw std::logic_error("undeclared memory " + name);
        }

        Value ReadMemory(const std::string& name)
        {
            const auto& m = Declared(name);
            const uint32_t address = MemoryAddress(condition.id, name);
            switch (m.type)
            {
            case Cond::MemoryDeclaration::Type::CELL: return Value{state.ram.U8(address), state.ram.U8(address + 1), true};
            case Cond::MemoryDeclaration::Type::U16: return Value{state.ram.U16(address), 0, false};
            case Cond::MemoryDeclaration::Type::U8:
            case Cond::MemoryDeclaration::Type::BOOL: return Value{state.ram.U8(address), 0, false};
            }
            throw std::logic_error("memory type");
        }

        void WriteMemory(const std::string& name, const Value& v)
        {
            const auto& m = Declared(name);
            const uint32_t address = MemoryAddress(condition.id, name);
            switch (m.type)
            {
            case Cond::MemoryDeclaration::Type::CELL:
                state.ram.SetU8(address, static_cast<uint8_t>(v.a));
                state.ram.SetU8(address + 1, static_cast<uint8_t>(v.b));
                return;
            case Cond::MemoryDeclaration::Type::U16: state.ram.SetU16(address, static_cast<uint16_t>(v.a)); return;
            case Cond::MemoryDeclaration::Type::U8:
            case Cond::MemoryDeclaration::Type::BOOL: state.ram.SetU8(address, static_cast<uint8_t>(v.a)); return;
            }
        }

        // An equality of a value with an operand, by the field's kind (PARKED's true is x or xy;
        // STANDING_ON's self is the waiter, any is not none)
        bool Equal(Cond::Field f, const Value& have, const Cond::Operand& operand)
        {
            if (f == Cond::Field::PARKED && operand.kind == Cond::Operand::Kind::NUMBER && operand.number == Cond::PARKED_ANY)
            {
                return have.a != Cond::PARKED_NO;
            }
            if (f == Cond::Field::STANDING_ON && operand.kind == Cond::Operand::Kind::NUMBER)
            {
                if (operand.number == Cond::STANDING_ON_SELF)
                {
                    return have.a == state.self_entity;
                }
                if (operand.number == Cond::STANDING_ON_ANY)
                {
                    return have.a != Cond::STANDING_ON_NONE;
                }
            }
            return have == Resolve(operand);
        }

        bool Compare(Cond::Field f, const Value& have, const Cond::Comparison& c)
        {
            using Op = Cond::Comparison::Op;
            const auto number = [&](std::size_t i) { return Resolve(c.operands.at(i)).a; };
            switch (c.op)
            {
            case Op::EQ: return Equal(f, have, c.operands.at(0));
            case Op::NE: return !Equal(f, have, c.operands.at(0));
            case Op::ONE_OF:
                for (const auto& o : c.operands)
                {
                    if (Equal(f, have, o))
                    {
                        return true;
                    }
                }
                return false;
            case Op::MIN: return have.a >= number(0);
            case Op::MAX: return have.a <= number(0);
            case Op::RANGE: return have.a >= number(0) && have.a <= number(1);
            case Op::ANY_BITS: return (have.a & number(0)) != 0;
            case Op::NO_BITS: return (have.a & number(0)) == 0;
            case Op::MASK_EQ: return (have.a & number(0)) == number(1);
            }
            throw std::logic_error("comparison");
        }

        // Tests only read, so the terms of an all or an any (a list, a field map, a quantifier)
        // can be taken in any order: one that reads what the world lacks (world::Unsupported) is
        // passed over, a term that decides (a false in an all, a true in an any) gives the answer,
        // and if none does, the first such read stops the run
        struct Pending
        {
            std::optional<world::Unsupported> first;
            void Keep(const world::Unsupported& u)
            {
                if (!first)
                {
                    first = u;
                }
            }
            void ThrowIfAny() const
            {
                if (first)
                {
                    throw *first;
                }
            }
        };

        // Every term(i) of count holds, as Pending decides
        template <typename TermAt>
        bool AllOf(std::size_t count, const TermAt& term)
        {
            Pending pending;
            for (std::size_t i = 0; i < count; ++i)
            {
                try
                {
                    if (!term(i))
                    {
                        return false;
                    }
                }
                catch (const world::Unsupported& u)
                {
                    pending.Keep(u);
                }
            }
            pending.ThrowIfAny();
            return true;
        }

        bool FieldTerm(const Cond::FieldTest& f, const Body& b)
        {
            const Value v = Read(b, f.field);
            // The attack bits ($0700, actions.inc: the sword's) and the damage bit ($2000: combat's):
            // a mask over them needs ATTACK_BITS and DAMAGE_BIT, a mask read as it runs both
            // (design decision 7); likewise in the previous action, the action word's copy
            using Op = Cond::Comparison::Op;
            if ((f.field == Cond::Field::ACTION || f.field == Cond::Field::PREVIOUS_ACTION) &&
                (f.comparison.op == Op::ANY_BITS || f.comparison.op == Op::NO_BITS || f.comparison.op == Op::MASK_EQ))
            {
                const Cond::Operand& mask = f.comparison.operands.at(0);
                const bool any = mask.kind == Cond::Operand::Kind::REFERENCE;
                Need((any || (mask.number & 0x0700) ? world::ATTACK_BITS : 0u) | (any || (mask.number & 0x2000) ? world::DAMAGE_BIT : 0u));
            }
            return Compare(f.field, v, f.comparison);
        }

        bool Fields(const std::vector<Cond::FieldTest>& fields, const Body& b)
        {
            return AllOf(fields.size(), [&](std::size_t i) { return FieldTerm(fields[i], b); });
        }

        // The room's entities in order: the sprite table up to its end marker (an X word with bit
        // 15 set: the scans' tst.w (a0); bmi), at most 15
        std::vector<int> RoomEntities()
        {
            std::vector<int> out;
            for (int k = 0; k < 15 && !(state.Entity(k).U16(field::X) & 0x8000); ++k)
            {
                out.push_back(k);
            }
            return out;
        }

        bool Quantify(Cond::Quantifier q, const std::vector<int>& bodies, const Cond::Test& body_test)
        {
            Pending pending;
            for (const int slot : bodies)
            {
                Body b = BodyOf(slot);
                bool holds = false;
                try
                {
                    holds = Holds(body_test, &b);
                }
                catch (const world::Unsupported& u)
                {
                    pending.Keep(u);
                    continue;
                }
                if (q == Cond::Quantifier::ANY && holds)
                {
                    return true;
                }
                if (q == Cond::Quantifier::ALL && !holds)
                {
                    return false;
                }
                if (q == Cond::Quantifier::NONE && holds)
                {
                    return false;
                }
            }
            pending.ThrowIfAny();
            return q != Cond::Quantifier::ANY;
        }

        std::vector<int> Slots(const std::optional<std::vector<int64_t>>& slots)
        {
            if (!slots)
            {
                return RoomEntities();
            }
            return std::vector<int>(slots->begin(), slots->end());
        }

        int ItemCount(int item)
        {
            // GetItemQtyAndMaxQty: the nibble - 1; never carried (nibble 0) counts 0
            const int nibble = state.ItemNibble(item);
            return nibble == 0 ? 0 : nibble - 1;
        }

        bool Holds(const Cond::Test& t, const Body* current)
        {
            using K = Cond::Test::Kind;
            switch (t.kind)
            {
            case K::ALL: return AllOf(t.children.size(), [&](std::size_t i) { return Holds(t.children[i], current); });
            case K::ANY: return !AllOf(t.children.size(), [&](std::size_t i) { return !Holds(t.children[i], current); });
            case K::NOT: return !Holds(t.children.at(0), current);
            case K::PLAYER: return Fields(t.fields, state.Player());
            case K::SELF: return Fields(t.fields, state.Self());
            case K::ENTITY: return Fields(t.fields, BodyOf(static_cast<int>(t.slot)));
            case K::ENTITIES: return Quantify(t.quantifier, Slots(t.slots), t.children.at(0));
            case K::BODIES:
            {
                std::vector<int> bodies{PLAYER};
                const auto entities = RoomEntities();
                bodies.insert(bodies.end(), entities.begin(), entities.end());
                return Quantify(t.quantifier, bodies, t.children.at(0));
            }
            case K::FIELDS:
                if (!current)
                {
                    throw std::logic_error("a body test outside a body");
                }
                return Fields(t.fields, *current);
            case K::FLAGS:
                for (const int64_t f : t.set)
                {
                    if (!state.Flag(static_cast<int>(f)))
                    {
                        return false;
                    }
                }
                for (const int64_t f : t.clear)
                {
                    if (state.Flag(static_cast<int>(f)))
                    {
                        return false;
                    }
                }
                return true;
            case K::ITEM:
                if (t.carried)
                {
                    return (state.ItemNibble(static_cast<int>(t.item)) != 0) == *t.carried;
                }
                return Compare(Cond::Field::X, Value{ItemCount(static_cast<int>(t.item)), 0, false}, *t.count);
            case K::PLAYBACK:
                Need(world::PLAYBACK);
                return AllOf(t.playback.size(), [&](std::size_t i)
                {
                    const auto& p = t.playback[i];
                    const uint16_t word = state.Playback();
                    const int64_t v = p.field == Cond::PlaybackField::WORD ? word : p.field == Cond::PlaybackField::INPUT ? word >> 8 : word & 0xFF;
                    return Compare(Cond::Field::X, Value{v, 0, false}, p.comparison);
                });
            case K::MEMORY:
                return AllOf(t.memory.size(), [&](std::size_t i)
                {
                    const auto& m = t.memory[i];
                    const Value v = ReadMemory(m.name);
                    return Compare(v.cell ? Cond::Field::CELL : Cond::Field::X, v, m.comparison);
                });
            case K::FLAG_NUMBER:
            case K::PAD:
                break; // a room action's alone
            }
            throw std::logic_error("test kind");
        }

        void Write(Body b, Cond::Field f, bool value)
        {
            switch (f)
            {
            case Cond::Field::GRAVITY: b.SetGravity(value); return;
            case Cond::Field::NOT_SOLID:
                b.SetStateFlags(static_cast<uint8_t>((b.StateFlags() & ~0x10) | (value ? 0x10 : 0)));
                return;
            case Cond::Field::WALK_BACKWARDS:
                b.SetCombatFlags(static_cast<uint8_t>((b.CombatFlags() & ~0x02) | (value ? 0x02 : 0)));
                return;
            default: throw std::logic_error("a field that can't be written");
            }
        }

        // HideSprite (enemyaicommon.asm:9-22): StateFlags bit 0, then $7F into X, Y and the high
        // bytes of CentreX, CentreY, HitBoxXStart and HitBoxXEnd
        void Hide(Body b)
        {
            b.SetStateFlags(static_cast<uint8_t>(b.StateFlags() | 1));
            for (const uint32_t at : {field::X, field::Y, field::CENTRE_X, field::CENTRE_Y, field::HITBOX_X_START, field::HITBOX_X_END})
            {
                b.SetU8(at, 0x7F);
            }
        }

        void Do(const std::vector<Cond::Action>& actions)
        {
            using K = Cond::Action::Kind;
            using T = Cond::Action::Target;
            for (const auto& a : actions)
            {
                switch (a.kind)
                {
                case K::SOUND: outcome.sounds.push_back(static_cast<int>(a.value)); break;
                case K::SET_FLAG: state.SetFlag(static_cast<int>(a.value), true); break;
                case K::CLEAR_FLAG: state.SetFlag(static_cast<int>(a.value), false); break;
                case K::SET:
                    if (a.target == T::MEMORY)
                    {
                        for (const auto& [name, value] : a.memory)
                        {
                            WriteMemory(name, Resolve(value));
                        }
                        break;
                    }
                    {
                        std::vector<int> bodies;
                        switch (a.target)
                        {
                        case T::SELF: bodies = {state.self_entity}; break;
                        case T::PLAYER: bodies = {PLAYER}; break;
                        case T::ENTITY: bodies = {static_cast<int>(a.slot)}; break;
                        case T::ENTITIES: bodies.assign(a.slots.begin(), a.slots.end()); break;
                        case T::MEMORY: break;
                        case T::PLAYBACK: throw std::logic_error("a room action's set in a condition");
                        }
                        for (const int slot : bodies)
                        {
                            for (const auto& [f, v] : a.fields)
                            {
                                Write(BodyOf(slot), f, v.number != 0);
                            }
                        }
                    }
                    break;
                case K::HIDE:
                    for (const int64_t slot : a.slots)
                    {
                        Hide(BodyOf(static_cast<int>(slot)));
                    }
                    break;
                case K::IF:
                    Do(Holds(a.test.at(0), nullptr) ? a.then : a.otherwise);
                    break;
                case K::END_LIST:
                case K::RETYPE:
                    throw std::logic_error("a room action's action in a condition");
                }
            }
        }
    };

    // available: what the world keeps (world::Feature bits; every one by default)
    inline Outcome Run(const Cond::Condition& condition, RamState& state, uint32_t available = ~0u)
    {
        return Evaluator(condition, state, available).Run();
    }
} // namespace ram_world
