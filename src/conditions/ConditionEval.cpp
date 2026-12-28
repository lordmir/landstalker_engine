#include "ConditionEval.h"

#include <cstdio>
#include <stdexcept>
#include <utility>

namespace cond
{
    world::Field WorldField(Cond::Field field)
    {
        // The same order but CELL (world::Field has none): the names agree (ConditionEval's static
        // checks below, and world_fields_test against liblandstalker's)
        const auto index = static_cast<uint8_t>(field);
        constexpr auto CELL = static_cast<uint8_t>(Cond::Field::CELL);
        if (index < CELL)
        {
            return static_cast<world::Field>(index);
        }
        if (field == Cond::Field::CELL || field == Cond::Field::COUNT)
        {
            throw std::logic_error("no one world field for a condition's cell");
        }
        // The room actions' own fields: hidden is the world's (the Lua API's); behaviour_word isn't
        if (field == Cond::Field::HIDDEN)
        {
            return world::Field::HIDDEN;
        }
        if (field == Cond::Field::BEHAVIOUR_WORD)
        {
            throw std::logic_error("no world field for a room action's behaviour_word");
        }
        return static_cast<world::Field>(index - 1);
    }

    std::string MemoryKey(int id, const std::string& name)
    {
        return "condition." + std::to_string(id) + "." + name;
    }

    world::Lifetime MemoryLifetime(const Cond::MemoryDeclaration& declaration)
    {
        return declaration.scope == Cond::MemoryDeclaration::Scope::ROOM ? world::Lifetime::ROOM : world::Lifetime::SESSION;
    }

    int64_t PackCell(int64_t x, int64_t y)
    {
        return static_cast<int64_t>((static_cast<uint64_t>(x) << 32) | (static_cast<uint64_t>(y) & 0xFFFFFFFFu));
    }

    void UnpackCell(int64_t value, int64_t& x, int64_t& y)
    {
        x = value >> 32;
        y = static_cast<int64_t>(static_cast<uint32_t>(value));
    }

    namespace
    {
        // The comparisons' masks: the features a comparison of the action word needs for the bits
        // it looks at (ATTACK_BITS_MASK's, DAMAGE_BIT_MASK's)
        uint32_t MaskedActionFeatures(const Cond::Comparison& comparison)
        {
            using Op = Cond::Comparison::Op;
            if (comparison.op != Op::ANY_BITS && comparison.op != Op::NO_BITS && comparison.op != Op::MASK_EQ)
            {
                return 0;
            }
            const Cond::Operand& mask = comparison.operands.at(0);
            // A mask read as the test runs can be anything
            if (mask.kind == Cond::Operand::Kind::REFERENCE)
            {
                return world::ATTACK_BITS | world::DAMAGE_BIT;
            }
            return ((mask.number & ATTACK_BITS_MASK) != 0 ? world::ATTACK_BITS : 0u) |
                   ((mask.number & DAMAGE_BIT_MASK) != 0 ? world::DAMAGE_BIT : 0u);
        }

        uint32_t FieldFeatures(Cond::Field field)
        {
            if (field == Cond::Field::CELL)
            {
                return 0;
            }
            return world::GetField(WorldField(field)).needs;
        }

        uint32_t OperandFeatures(const Cond::Operand& operand)
        {
            if (operand.kind != Cond::Operand::Kind::REFERENCE)
            {
                return 0;
            }
            if (operand.reference.base == Cond::Reference::Base::MEMORY)
            {
                return world::MEMORY;
            }
            return FieldFeatures(operand.reference.field);
        }

        uint32_t ComparisonFeatures(const Cond::Comparison& comparison)
        {
            uint32_t features = 0;
            for (const Cond::Operand& operand : comparison.operands)
            {
                features |= OperandFeatures(operand);
            }
            return features;
        }

        uint32_t TestFeatures(const Cond::Test& test)
        {
            using K = Cond::Test::Kind;
            uint32_t features = 0;
            for (const Cond::Test& child : test.children)
            {
                features |= TestFeatures(child);
            }
            for (const Cond::FieldTest& f : test.fields)
            {
                features |= FieldFeatures(f.field) | ComparisonFeatures(f.comparison);
                // (The previous action is a copy of the action word, its bits alike)
                if (f.field == Cond::Field::ACTION || f.field == Cond::Field::PREVIOUS_ACTION)
                {
                    features |= MaskedActionFeatures(f.comparison);
                }
            }
            switch (test.kind)
            {
            case K::FLAGS:
                features |= world::GAME_STATE;
                break;
            case K::ITEM:
                features |= world::GAME_STATE | (test.count ? ComparisonFeatures(*test.count) : 0u);
                break;
            case K::PLAYBACK:
                features |= world::PLAYBACK;
                for (const Cond::PlaybackTest& p : test.playback)
                {
                    features |= ComparisonFeatures(p.comparison);
                }
                break;
            case K::MEMORY:
                features |= world::MEMORY;
                for (const Cond::MemoryTest& m : test.memory)
                {
                    features |= ComparisonFeatures(m.comparison);
                }
                break;
            case K::FLAG_NUMBER:
                features |= world::GAME_STATE | (test.value ? ComparisonFeatures(*test.value) : 0u);
                break;
            default:
                break;
            }
            return features;
        }

        uint32_t ActionFeatures(const std::vector<Cond::Action>& actions)
        {
            using K = Cond::Action::Kind;
            uint32_t features = 0;
            for (const Cond::Action& action : actions)
            {
                switch (action.kind)
                {
                case K::SET_FLAG:
                case K::CLEAR_FLAG:
                    features |= world::GAME_STATE;
                    break;
                case K::SET:
                    if (action.target == Cond::Action::Target::MEMORY)
                    {
                        features |= world::MEMORY;
                        for (const auto& [name, value] : action.memory)
                        {
                            features |= OperandFeatures(value);
                        }
                    }
                    break;
                case K::IF:
                    for (const Cond::Test& test : action.test)
                    {
                        features |= TestFeatures(test);
                    }
                    features |= ActionFeatures(action.then) | ActionFeatures(action.otherwise);
                    break;
                case K::END_LIST:
                case K::RETYPE:
                    // A room action's alone (liblandstalker refuses them in a condition)
                    break;
                case K::SOUND:
                case K::HIDE:
                    break;
                }
            }
            return features;
        }

        // A value: a number, or a cell (x in a, y in b)
        struct Value
        {
            int64_t a = 0;
            int64_t b = 0;
            bool cell = false;
            bool operator==(const Value&) const = default;
        };

        std::string Hex(int64_t value)
        {
            char buffer[32];
            if (value < 0)
            {
                std::snprintf(buffer, sizeof(buffer), "-0x%llX", static_cast<unsigned long long>(-value));
            }
            else
            {
                std::snprintf(buffer, sizeof(buffer), "0x%llX", static_cast<unsigned long long>(value));
            }
            return buffer;
        }

        // A value for the debug view, by what the field holds
        std::string Show(Cond::Field field, const Value& value)
        {
            if (value.cell)
            {
                return "[" + Hex(value.a) + ", " + Hex(value.b) + "]";
            }
            const int64_t v = value.a;
            switch (field)
            {
            case Cond::Field::ON_FLOOR:
            case Cond::Field::HOSTILE:
            case Cond::Field::INVINCIBLE:
            case Cond::Field::GRAVITY:
            case Cond::Field::CHEST_OPENED:
            case Cond::Field::NOT_SOLID:
            case Cond::Field::WALK_BACKWARDS:
                return v ? "true" : "false";
            case Cond::Field::FACING:
            {
                static const char* const names[] = {"NE", "SE", "SW", "NW"};
                return v >= 0 && v < 4 ? names[v] : Hex(v);
            }
            case Cond::Field::PARKED:
                return v == Cond::PARKED_NO ? "no" : v == Cond::PARKED_X ? "x" : v == Cond::PARKED_XY ? "xy" : v == Cond::PARKED_ANY ? "any" : Hex(v);
            case Cond::Field::STANDING_ON:
                return v == Cond::STANDING_ON_NONE     ? "none"
                       : v == Cond::STANDING_ON_PLAYER ? "player"
                       : v == Cond::STANDING_ON_SELF   ? "self"
                       : v == Cond::STANDING_ON_ANY    ? "any"
                                                       : std::to_string(v);
            default:
                break;
            }
            return Hex(v);
        }

        const Cond::Field NUMBER_FIELD = Cond::Field::X; // a plain number (items, playback, memory)

        class Runner
        {
        public:
            // writes: null for the debug view (no action runs); text: the debug view's
            Runner(const Cond::Condition& condition_, const world::World& reads_, world::World* writes_, int self_,
                   std::string* text_, const Ports* ports_ = nullptr)
                : condition(condition_), reads(reads_), writes(writes_), self(self_), text(text_), ports(ports_)
            {
            }

            // A room action's test alone (Holds): no case, no action
            bool Test(const Cond::Test& test)
            {
                return Holds(test, nullptr);
            }

            Outcome Run()
            {
                Outcome outcome;
                for (std::size_t k = 0; k < condition.cases.size(); ++k)
                {
                    const Cond::Case& c = condition.cases[k];
                    if (text && condition.cases.size() > 1)
                    {
                        *text += "case " + std::to_string(k + 1) + ": ";
                    }
                    // A case its test can't decide stops the run: the cases after it are tried
                    // only if it doesn't hold
                    const bool holds = Holds(c.when, nullptr);
                    if (holds)
                    {
                        if (writes)
                        {
                            Do(c.actions);
                        }
                        outcome.met = c.met;
                        outcome.decided = static_cast<int>(k);
                        Say(c.met ? " -> met" : " -> not met");
                        return outcome;
                    }
                    Say("; ");
                }
                outcome.met = condition.otherwise_met;
                Say(outcome.met ? "otherwise met" : "otherwise not met");
                return outcome;
            }

        private:
            const Cond::Condition& condition;
            const world::World& reads;
            world::World* writes;
            int self;
            std::string* text;
            const Ports* ports; // a room action's (Holds): null in a condition

            // The debug view's text: only built when there is one (a run has none)
            void Say(const char* part)
            {
                if (text)
                {
                    *text += part;
                }
            }

            // The first read of what the world doesn't keep among the terms of an all or an any
            // (a list, a field map, a quantifier): tests only read, so their order doesn't change
            // an answer, and such a term is passed over. A term that decides (a false in an all, a
            // true in an any) gives the answer; if none does, the first such read stops the run.
            class Pending
            {
            public:
                void Keep(const world::Unsupported& unsupported)
                {
                    if (!any)
                    {
                        any = true;
                        first = unsupported;
                    }
                }
                void ThrowIfAny() const
                {
                    if (any)
                    {
                        throw first;
                    }
                }

            private:
                bool any = false;
                world::Unsupported first{0};
            };

            void SayNeeds(const world::Unsupported& unsupported)
            {
                if (text)
                {
                    *text += "(needs " + world::FeatureNames(unsupported.missing) + ")";
                }
            }

            // Terms 0..count-1 all hold (term(i)), as Pending decides; name(i) names a term for the
            // debug view when its read stops it
            template <typename TermAt, typename NameAt>
            bool AllOf(std::size_t count, const TermAt& term, const NameAt& name)
            {
                Pending pending;
                for (std::size_t i = 0; i < count; ++i)
                {
                    Say(i ? ", " : "");
                    try
                    {
                        if (!term(i))
                        {
                            return false;
                        }
                    }
                    catch (const world::Unsupported& unsupported)
                    {
                        if (text)
                        {
                            *text += name(i) + " ";
                        }
                        SayNeeds(unsupported);
                        pending.Keep(unsupported);
                    }
                }
                pending.ThrowIfAny();
                return true;
            }

            static std::string Subject(int body)
            {
                return body == world::PLAYER ? "player" : "entity(" + std::to_string(body) + ")";
            }

            Value Read(int body, Cond::Field field)
            {
                if (field == Cond::Field::CELL)
                {
                    return Value{reads.Read(body, world::Field::X), reads.Read(body, world::Field::Y), true};
                }
                return Value{reads.Read(body, WorldField(field)), 0, false};
            }

            const Cond::MemoryDeclaration& Declared(const std::string& name) const
            {
                for (const Cond::MemoryDeclaration& m : condition.memory)
                {
                    if (m.name == name)
                    {
                        return m;
                    }
                }
                throw std::logic_error("condition " + std::to_string(condition.id) + " reads memory " + name +
                                       ", which it doesn't declare");
            }

            Value Constant(const Cond::Operand& operand)
            {
                return operand.kind == Cond::Operand::Kind::CELL ? Value{operand.number, operand.y, true}
                                                                  : Value{operand.number, 0, false};
            }

            Value ReadMemory(const std::string& name)
            {
                const Cond::MemoryDeclaration& m = Declared(name);
                if (!(reads.Available() & world::MEMORY))
                {
                    throw world::Unsupported{world::MEMORY};
                }
                const std::optional<int64_t> stored = reads.Value(MemoryLifetime(m), MemoryKey(condition.id, name));
                if (!stored)
                {
                    return Constant(m.initial);
                }
                if (m.type == Cond::MemoryDeclaration::Type::CELL)
                {
                    Value v{0, 0, true};
                    UnpackCell(*stored, v.a, v.b);
                    return v;
                }
                return Value{*stored, 0, false};
            }

            void WriteMemory(const std::string& name, const Value& value)
            {
                const Cond::MemoryDeclaration& m = Declared(name);
                if (!(reads.Available() & world::MEMORY))
                {
                    throw world::Unsupported{world::MEMORY};
                }
                int64_t stored = value.a;
                switch (m.type)
                {
                case Cond::MemoryDeclaration::Type::CELL: stored = PackCell(value.a, value.b); break;
                case Cond::MemoryDeclaration::Type::U8: stored = value.a & 0xFF; break;
                case Cond::MemoryDeclaration::Type::U16: stored = value.a & 0xFFFF; break;
                case Cond::MemoryDeclaration::Type::BOOL: stored = value.a != 0; break;
                }
                writes->SetValue(MemoryLifetime(m), MemoryKey(condition.id, name), stored);
            }

            Value Resolve(const Cond::Operand& operand)
            {
                if (operand.kind != Cond::Operand::Kind::REFERENCE)
                {
                    return Constant(operand);
                }
                const Cond::Reference& r = operand.reference;
                Value v;
                switch (r.base)
                {
                case Cond::Reference::Base::SELF: v = Read(self, r.field); break;
                case Cond::Reference::Base::PLAYER: v = Read(world::PLAYER, r.field); break;
                case Cond::Reference::Base::ENTITY: v = Read(static_cast<int>(r.slot), r.field); break;
                case Cond::Reference::Base::MEMORY: v = ReadMemory(r.memory); break;
                }
                if (!v.cell)
                {
                    v.a += r.offset;
                }
                return v;
            }

            // An equality of a value with an operand, by what the field holds: PARKED's any is x or
            // xy; STANDING_ON's self is the waiting entity, its any anything but none
            bool Equal(Cond::Field field, const Value& have, const Cond::Operand& operand)
            {
                if (operand.kind == Cond::Operand::Kind::NUMBER)
                {
                    if (field == Cond::Field::PARKED && operand.number == Cond::PARKED_ANY)
                    {
                        return have.a != Cond::PARKED_NO;
                    }
                    if (field == Cond::Field::STANDING_ON && operand.number == Cond::STANDING_ON_SELF)
                    {
                        return have.a == self;
                    }
                    if (field == Cond::Field::STANDING_ON && operand.number == Cond::STANDING_ON_ANY)
                    {
                        return have.a != Cond::STANDING_ON_NONE;
                    }
                }
                return have == Resolve(operand);
            }

            std::string ShowOperand(Cond::Field field, const Cond::Operand& operand)
            {
                if (operand.kind != Cond::Operand::Kind::REFERENCE)
                {
                    return Show(field, Constant(operand));
                }
                const Cond::Reference& r = operand.reference;
                std::string name;
                switch (r.base)
                {
                case Cond::Reference::Base::SELF: name = std::string("self.") + Cond::GetFieldName(r.field); break;
                case Cond::Reference::Base::PLAYER: name = std::string("player.") + Cond::GetFieldName(r.field); break;
                case Cond::Reference::Base::ENTITY:
                    name = "entity(" + std::to_string(r.slot) + ")." + Cond::GetFieldName(r.field);
                    break;
                case Cond::Reference::Base::MEMORY: name = "memory." + r.memory; break;
                }
                if (r.offset)
                {
                    name += (r.offset > 0 ? "+" : "") + std::to_string(r.offset);
                }
                return name;
            }

            std::string ShowComparison(Cond::Field field, const Cond::Comparison& c)
            {
                using Op = Cond::Comparison::Op;
                const auto operand = [&](std::size_t i) { return ShowOperand(field, c.operands.at(i)); };
                switch (c.op)
                {
                case Op::EQ: return operand(0);
                case Op::NE: return "ne " + operand(0);
                case Op::MIN: return "min " + operand(0);
                case Op::MAX: return "max " + operand(0);
                case Op::RANGE: return operand(0) + " to " + operand(1);
                case Op::ONE_OF:
                {
                    std::string list = "one of";
                    for (std::size_t i = 0; i < c.operands.size(); ++i)
                    {
                        list += " " + operand(i);
                    }
                    return list;
                }
                case Op::ANY_BITS: return "any bits " + operand(0);
                case Op::NO_BITS: return "no bits " + operand(0);
                case Op::MASK_EQ: return "mask " + operand(0) + " = " + operand(1);
                }
                return "?";
            }

            bool Compare(Cond::Field field, const Value& have, const Cond::Comparison& c)
            {
                using Op = Cond::Comparison::Op;
                const auto number = [&](std::size_t i) { return Resolve(c.operands.at(i)).a; };
                switch (c.op)
                {
                case Op::EQ: return Equal(field, have, c.operands.at(0));
                case Op::NE: return !Equal(field, have, c.operands.at(0));
                case Op::ONE_OF:
                    for (const Cond::Operand& operand : c.operands)
                    {
                        if (Equal(field, have, operand))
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
                throw std::logic_error("a comparison of no kind");
            }

            // A comparison of a value read as named (name() is built for the debug view only)
            template <typename Name>
            bool Term(const Name& name, Cond::Field field, const Value& have, const Cond::Comparison& c)
            {
                const bool holds = Compare(field, have, c);
                if (text)
                {
                    *text += name() + " " + Show(field, have) + " [" + ShowComparison(field, c) + "] " + (holds ? "yes" : "no");
                }
                return holds;
            }

            std::string FieldName(int body, Cond::Field field) const
            {
                return Subject(body) + "." + Cond::GetFieldName(field);
            }

            bool FieldTerm(const Cond::FieldTest& f, int body)
            {
                const Value have = Read(body, f.field);
                // The attack bits and the damage bit, the sword's and combat's (see ATTACK_BITS_MASK),
                // in the action word or its copy, the previous action
                if (f.field == Cond::Field::ACTION || f.field == Cond::Field::PREVIOUS_ACTION)
                {
                    const uint32_t missing = MaskedActionFeatures(f.comparison) & ~reads.Available();
                    if (missing != 0)
                    {
                        throw world::Unsupported{missing};
                    }
                }
                return Term([&] { return FieldName(body, f.field); }, f.field, have, f.comparison);
            }

            bool Fields(const std::vector<Cond::FieldTest>& fields, int body)
            {
                return AllOf(
                    fields.size(), [&](std::size_t i) { return FieldTerm(fields[i], body); },
                    [&](std::size_t i) { return FieldName(body, fields[i].field); });
            }

            // q over the bodies: the player first if with_player, then the slots given (fixed slots:
            // TA_00, TA_03-05, TA_22, TA_6A, past the list's end too), or else every room entity in
            // room order to the list's end (no cap: TA_01, TA_02 and TA_62 stop at a negative X
            // word); as Pending decides
            bool Quantify(Cond::Quantifier q, bool with_player, const std::vector<int64_t>* slots, const Cond::Test& body_test)
            {
                if (text)
                {
                    *text += std::string(q == Cond::Quantifier::ALL ? "all" : q == Cond::Quantifier::ANY ? "any" : "none") + " {";
                }
                // The body result that decides: a true for any and none, a false for all
                const bool decides = q != Cond::Quantifier::ALL;
                const int entities = slots ? static_cast<int>(slots->size()) : reads.ListLength();
                const int count = (with_player ? 1 : 0) + (entities > 0 ? entities : 0);
                Pending pending;
                bool decided = false;
                for (int i = 0; i < count && !decided; ++i)
                {
                    Say(i ? "; " : "");
                    const int k = with_player ? i - 1 : i;
                    const int body = k < 0 ? world::PLAYER : slots ? static_cast<int>((*slots)[static_cast<std::size_t>(k)]) : k;
                    try
                    {
                        decided = Holds(body_test, &body) == decides;
                    }
                    catch (const world::Unsupported& unsupported)
                    {
                        pending.Keep(unsupported);
                    }
                }
                if (!decided)
                {
                    Say("}");
                    pending.ThrowIfAny();
                }
                const bool result = decided ? q == Cond::Quantifier::ANY : q != Cond::Quantifier::ANY;
                Say(decided ? "} " : " ");
                Say(result ? "yes" : "no");
                return result;
            }

            bool Holds(const Cond::Test& t, const int* current)
            {
                using K = Cond::Test::Kind;
                switch (t.kind)
                {
                case K::ALL:
                case K::ANY:
                {
                    const bool any = t.kind == K::ANY;
                    const bool brackets = t.children.size() > 1;
                    Say(brackets ? (any ? "any(" : "(") : "");
                    Pending pending;
                    bool decided = false;
                    for (std::size_t i = 0; i < t.children.size() && !decided; ++i)
                    {
                        Say(i ? (any ? " or " : " and ") : "");
                        try
                        {
                            decided = Holds(t.children[i], current) == any;
                        }
                        catch (const world::Unsupported& unsupported)
                        {
                            pending.Keep(unsupported);
                        }
                    }
                    Say(brackets ? ")" : "");
                    if (!decided)
                    {
                        pending.ThrowIfAny();
                    }
                    return decided ? any : !any;
                }
                case K::NOT:
                {
                    Say("not(");
                    bool holds = false;
                    try
                    {
                        holds = !Holds(t.children.at(0), current);
                    }
                    catch (const world::Unsupported&)
                    {
                        Say(")");
                        throw;
                    }
                    Say(")");
                    return holds;
                }
                case K::PLAYER: return Fields(t.fields, world::PLAYER);
                case K::SELF: return Fields(t.fields, self);
                case K::ENTITY: return Fields(t.fields, static_cast<int>(t.slot));
                case K::ENTITIES:
                    Say("entities ");
                    return Quantify(t.quantifier, false, t.slots ? &*t.slots : nullptr, t.children.at(0));
                case K::BODIES:
                    Say("bodies ");
                    return Quantify(t.quantifier, true, nullptr, t.children.at(0));
                case K::FIELDS:
                    if (!current)
                    {
                        throw std::logic_error("a body test outside a body");
                    }
                    return Fields(t.fields, *current);
                case K::FLAGS:
                {
                    if (!(reads.Available() & world::GAME_STATE))
                    {
                        throw world::Unsupported{world::GAME_STATE};
                    }
                    bool first = true;
                    const auto flag = [&](int64_t id, bool want)
                    {
                        const bool set = reads.Flag(static_cast<uint32_t>(id));
                        if (text)
                        {
                            *text += std::string(first ? "" : ", ") + "flag " + Hex(id) + (set ? " set" : " clear");
                        }
                        first = false;
                        return set == want;
                    };
                    for (const int64_t id : t.set)
                    {
                        if (!flag(id, true))
                        {
                            Say(" no");
                            return false;
                        }
                    }
                    for (const int64_t id : t.clear)
                    {
                        if (!flag(id, false))
                        {
                            Say(" no");
                            return false;
                        }
                    }
                    Say(" yes");
                    return true;
                }
                case K::ITEM:
                {
                    if (!(reads.Available() & world::GAME_STATE))
                    {
                        throw world::Unsupported{world::GAME_STATE};
                    }
                    const auto item = static_cast<uint16_t>(t.item);
                    if (t.carried)
                    {
                        const bool carried = reads.ItemCarried(item);
                        const bool holds = carried == *t.carried;
                        if (text)
                        {
                            *text += "item " + Hex(t.item) + (carried ? " carried" : " never carried") + (holds ? " yes" : " no");
                        }
                        return holds;
                    }
                    return Term([&] { return "item " + Hex(t.item) + " count"; }, NUMBER_FIELD, Value{reads.ItemCount(item), 0, false},
                                *t.count);
                }
                case K::PLAYBACK:
                {
                    if (!(reads.Available() & world::PLAYBACK))
                    {
                        throw world::Unsupported{world::PLAYBACK};
                    }
                    const int64_t word = reads.Read(world::Story::PLAYBACK);
                    const auto name = [&](std::size_t i) -> std::string
                    {
                        const Cond::PlaybackField f = t.playback[i].field;
                        return f == Cond::PlaybackField::WORD ? "playback.word" : f == Cond::PlaybackField::INPUT ? "playback.input" : "playback.timer";
                    };
                    return AllOf(
                        t.playback.size(),
                        [&](std::size_t i)
                        {
                            const Cond::PlaybackTest& p = t.playback[i];
                            const int64_t v = p.field == Cond::PlaybackField::WORD    ? word
                                              : p.field == Cond::PlaybackField::INPUT ? (word >> 8) & 0xFF
                                                                                     : word & 0xFF;
                            return Term([&] { return name(i); }, NUMBER_FIELD, Value{v, 0, false}, p.comparison);
                        },
                        name);
                }
                case K::MEMORY:
                {
                    const auto name = [&](std::size_t i) { return "memory." + t.memory[i].name; };
                    return AllOf(
                        t.memory.size(),
                        [&](std::size_t i)
                        {
                            const Cond::MemoryTest& m = t.memory[i];
                            const Value v = ReadMemory(m.name);
                            return Term([&] { return name(i); }, v.cell ? Cond::Field::CELL : NUMBER_FIELD, v, m.comparison);
                        },
                        name);
                }
                case K::FLAG_NUMBER:
                {
                    // A room action's alone (liblandstalker refuses it in a condition)
                    if (!ports)
                    {
                        throw std::logic_error("a room action's test in a condition");
                    }
                    if (!(reads.Available() & world::GAME_STATE))
                    {
                        throw world::Unsupported{world::GAME_STATE};
                    }
                    int64_t number = 0;
                    for (int64_t bit = 0; bit < t.bits; ++bit)
                    {
                        if (reads.Flag(static_cast<uint32_t>(t.low + bit)))
                        {
                            number |= int64_t{1} << bit;
                        }
                    }
                    return Term([&] { return "flag_number " + Hex(t.low) + "+" + std::to_string(t.bits); }, NUMBER_FIELD,
                                Value{number, 0, false}, t.value.value());
                }
                case K::PAD:
                {
                    if (!ports)
                    {
                        throw std::logic_error("a room action's test in a condition");
                    }
                    const int64_t state = ports->Read(t.port);
                    const bool holds = state == t.state;
                    if (text)
                    {
                        *text += "pad " + std::to_string(t.port) + " " + Hex(state) + " [" + Hex(t.state) + "] " + (holds ? "yes" : "no");
                    }
                    return holds;
                }
                }
                throw std::logic_error("a test of no kind");
            }

            void Do(const std::vector<Cond::Action>& actions)
            {
                using K = Cond::Action::Kind;
                using T = Cond::Action::Target;
                for (const Cond::Action& a : actions)
                {
                    switch (a.kind)
                    {
                    case K::SOUND:
                        writes->Sound(static_cast<uint8_t>(a.value));
                        break;
                    case K::SET_FLAG:
                    case K::CLEAR_FLAG:
                        if (!(reads.Available() & world::GAME_STATE))
                        {
                            throw world::Unsupported{world::GAME_STATE};
                        }
                        writes->SetFlag(static_cast<uint32_t>(a.value), a.kind == K::SET_FLAG);
                        break;
                    case K::SET:
                    {
                        if (a.target == T::MEMORY)
                        {
                            for (const auto& [name, value] : a.memory)
                            {
                                WriteMemory(name, Resolve(value));
                            }
                            break;
                        }
                        std::vector<int> bodies;
                        switch (a.target)
                        {
                        case T::SELF: bodies = {self}; break;
                        case T::PLAYER: bodies = {world::PLAYER}; break;
                        case T::ENTITY: bodies = {static_cast<int>(a.slot)}; break;
                        case T::ENTITIES:
                            for (const int64_t slot : a.slots)
                            {
                                bodies.push_back(static_cast<int>(slot));
                            }
                            break;
                        case T::MEMORY: break;
                        case T::PLAYBACK: throw std::logic_error("a room action's set in a condition");
                        }
                        for (const int body : bodies)
                        {
                            for (const auto& [field, value] : a.fields)
                            {
                                writes->Write(body, WorldField(field), value.number ? 1 : 0);
                            }
                        }
                        break;
                    }
                    case K::HIDE:
                        for (const int64_t slot : a.slots)
                        {
                            writes->Hide(static_cast<int>(slot));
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

        constexpr bool SameNames()
        {
            // Cond::Field and world::Field name the same fields in the same order, CELL aside
            // (then the room actions' own two: hidden, behaviour_word)
            return static_cast<uint8_t>(Cond::Field::HIDDEN) == static_cast<uint8_t>(world::Field::TYPE) + 1 &&
                   static_cast<uint8_t>(Cond::Field::COUNT) == static_cast<uint8_t>(Cond::Field::BEHAVIOUR_WORD) + 1 &&
                   static_cast<uint8_t>(Cond::Field::WALK_BACKWARDS) == static_cast<uint8_t>(world::Field::WALK_BACKWARDS) + 1 &&
                   static_cast<uint8_t>(Cond::Field::SUB_X) == static_cast<uint8_t>(world::Field::SUB_X) + 1 &&
                   static_cast<uint8_t>(Cond::Field::Y) == static_cast<uint8_t>(world::Field::Y);
        }
        static_assert(SameNames(), "Cond::Field and world::Field must be in the same order, CELL aside");
    }

    uint32_t Features(const Cond::Condition& condition)
    {
        uint32_t features = condition.memory.empty() ? 0u : static_cast<uint32_t>(world::MEMORY);
        for (const Cond::Case& c : condition.cases)
        {
            features |= TestFeatures(c.when) | ActionFeatures(c.actions);
        }
        return features;
    }

    Table::Table(const Cond::ConditionSet& set)
    {
        for (const auto& [id, condition] : set.conditions)
        {
            if (id < 0 || id >= static_cast<int>(entries.size()))
            {
                throw std::out_of_range("condition " + std::to_string(id) + " is past the 256 ids");
            }
            // The names are checked against world::Fields once, as the table is made
            for (std::size_t f = 0; f < static_cast<std::size_t>(Cond::Field::COUNT); ++f)
            {
                const auto field = static_cast<Cond::Field>(f);
                if (field != Cond::Field::CELL && field != Cond::Field::BEHAVIOUR_WORD &&
                    world::GetField(WorldField(field)).name != Cond::GetFieldName(field))
                {
                    throw std::logic_error(std::string("the condition field ") + Cond::GetFieldName(field) +
                                           " isn't the world's of the same place");
                }
            }
            char number[8];
            std::snprintf(number, sizeof(number), "%03d", id);
            const std::string file = "entities/behaviours/conditions/Condition" + std::string(number) + ".yaml";
            Compiled& entry = entries[static_cast<std::size_t>(id)];
            entry.condition = &condition;
            entry.label = std::to_string(id) + " " + condition.name;
            entry.where = file;
            entry.features = condition.lua ? 0u : Features(condition);
        }
    }

    const Compiled* Table::Find(int id) const
    {
        if (id < 0 || id >= static_cast<int>(entries.size()) || !entries[static_cast<std::size_t>(id)].condition)
        {
            return nullptr;
        }
        return &entries[static_cast<std::size_t>(id)];
    }

    Outcome Evaluate(const Cond::Condition& condition, world::World& world, int self)
    {
        if (condition.lua)
        {
            throw std::logic_error("condition " + std::to_string(condition.id) + " is Lua: the Lua host runs it");
        }
        return Runner(condition, world, &world, self, nullptr).Run();
    }

    bool Holds(const Cond::Test& test, const world::World& world, const Ports& ports)
    {
        // No condition's memory or self: a room action has neither
        static const Cond::Condition none;
        return Runner(none, world, nullptr, world::NOBODY, nullptr, &ports).Test(test);
    }

    std::string Explain(const Cond::Condition& condition, const world::World& world, int self)
    {
        if (condition.lua)
        {
            return "Lua (" + std::to_string(condition.lua->size()) + " characters)";
        }
        std::string text;
        try
        {
            Runner(condition, world, nullptr, self, &text).Run();
        }
        catch (const world::Unsupported& unsupported)
        {
            text += " (needs " + world::FeatureNames(unsupported.missing) + ", which the engine doesn't keep yet: stops)";
        }
        catch (const std::exception& e)
        {
            text += std::string(" (") + e.what() + ")";
        }
        return text;
    }
}
