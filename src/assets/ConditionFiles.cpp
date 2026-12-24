#include "ConditionFiles.h"

#include "BehaviourProgram.h"
#include "script/ScriptLibrary.h"

#include <landstalker/behaviours/Conditions.h>

#include <stdexcept>
#include <type_traits>

namespace ConditionFiles {

namespace {

namespace L = Landstalker::Conditions;

// The two models' enums are the same lists in the same order
template <typename To, typename From>
To Same(From value)
{
    static_assert(sizeof(To) == sizeof(From));
    return static_cast<To>(static_cast<std::underlying_type_t<From>>(value));
}
static_assert(static_cast<int>(L::Field::COUNT) == static_cast<int>(Cond::Field::COUNT));
static_assert(static_cast<int>(L::Field::WALK_BACKWARDS) == static_cast<int>(Cond::Field::WALK_BACKWARDS));
static_assert(static_cast<int>(L::Field::BEHAVIOUR_WORD) == static_cast<int>(Cond::Field::BEHAVIOUR_WORD));
static_assert(static_cast<int>(L::Comparison::Op::MASK_EQ) == static_cast<int>(Cond::Comparison::Op::MASK_EQ));
static_assert(static_cast<int>(L::Test::Kind::PAD) == static_cast<int>(Cond::Test::Kind::PAD));
static_assert(static_cast<int>(L::Action::Kind::RETYPE) == static_cast<int>(Cond::Action::Kind::RETYPE));
static_assert(static_cast<int>(L::Action::Target::PLAYBACK) == static_cast<int>(Cond::Action::Target::PLAYBACK));
static_assert(static_cast<int>(L::Reference::Base::MEMORY) == static_cast<int>(Cond::Reference::Base::MEMORY));
static_assert(static_cast<int>(L::Operand::Kind::REFERENCE) == static_cast<int>(Cond::Operand::Kind::REFERENCE));
static_assert(static_cast<int>(L::PlaybackField::TIMER) == static_cast<int>(Cond::PlaybackField::TIMER));
static_assert(static_cast<int>(L::Quantifier::NONE) == static_cast<int>(Cond::Quantifier::NONE));
static_assert(static_cast<int>(L::MemoryDeclaration::Type::BOOL) == static_cast<int>(Cond::MemoryDeclaration::Type::BOOL));
static_assert(static_cast<int>(L::MemoryDeclaration::Scope::ROOM) == static_cast<int>(Cond::MemoryDeclaration::Scope::ROOM));
static_assert(L::STANDING_ON_NONE == Cond::STANDING_ON_NONE && L::STANDING_ON_PLAYER == Cond::STANDING_ON_PLAYER &&
    L::STANDING_ON_SELF == Cond::STANDING_ON_SELF && L::STANDING_ON_ANY == Cond::STANDING_ON_ANY);
static_assert(L::PARKED_NO == Cond::PARKED_NO && L::PARKED_X == Cond::PARKED_X && L::PARKED_XY == Cond::PARKED_XY &&
    L::PARKED_ANY == Cond::PARKED_ANY);

Cond::Operand Convert(const L::Operand& in)
{
    Cond::Operand out;
    out.kind = Same<Cond::Operand::Kind>(in.kind);
    out.number = in.number;
    out.y = in.y;
    out.reference.base = Same<Cond::Reference::Base>(in.reference.base);
    out.reference.slot = in.reference.slot;
    out.reference.field = Same<Cond::Field>(in.reference.field);
    out.reference.memory = in.reference.memory;
    out.reference.offset = in.reference.offset;
    return out;
}

Cond::Comparison Convert(const L::Comparison& in)
{
    Cond::Comparison out;
    out.op = Same<Cond::Comparison::Op>(in.op);
    for (const auto& o : in.operands)
    {
        out.operands.push_back(Convert(o));
    }
    return out;
}

Cond::Test Convert(const L::Test& in)
{
    Cond::Test out;
    out.kind = Same<Cond::Test::Kind>(in.kind);
    for (const auto& c : in.children)
    {
        out.children.push_back(Convert(c));
    }
    for (const auto& f : in.fields)
    {
        out.fields.push_back({ Same<Cond::Field>(f.field), Convert(f.comparison) });
    }
    out.slot = in.slot;
    out.slots = in.slots;
    out.quantifier = Same<Cond::Quantifier>(in.quantifier);
    out.set = in.set;
    out.clear = in.clear;
    out.item = in.item;
    out.carried = in.carried;
    if (in.count)
    {
        out.count = Convert(*in.count);
    }
    for (const auto& p : in.playback)
    {
        out.playback.push_back({ Same<Cond::PlaybackField>(p.field), Convert(p.comparison) });
    }
    for (const auto& m : in.memory)
    {
        out.memory.push_back({ m.name, Convert(m.comparison) });
    }
    out.low = in.low;
    out.bits = in.bits;
    if (in.value)
    {
        out.value = Convert(*in.value);
    }
    out.port = in.port;
    out.state = in.state;
    return out;
}

Cond::Action Convert(const L::Action& in)
{
    Cond::Action out;
    out.kind = Same<Cond::Action::Kind>(in.kind);
    out.value = in.value;
    out.target = Same<Cond::Action::Target>(in.target);
    out.slot = in.slot;
    out.slots = in.slots;
    for (const auto& [field, value] : in.fields)
    {
        out.fields.emplace_back(Same<Cond::Field>(field), Convert(value));
    }
    for (const auto& [name, value] : in.memory)
    {
        out.memory.emplace_back(name, Convert(value));
    }
    for (const auto& [field, value] : in.playback)
    {
        out.playback.emplace_back(Same<Cond::PlaybackField>(field), value);
    }
    out.retype = { in.retype.type, in.retype.graphic, in.retype.palette, in.retype.height, in.retype.rotation_and_size };
    for (const auto& t : in.test)
    {
        out.test.push_back(Convert(t));
    }
    for (const auto& a : in.then)
    {
        out.then.push_back(Convert(a));
    }
    for (const auto& a : in.otherwise)
    {
        out.otherwise.push_back(Convert(a));
    }
    return out;
}

Cond::Condition Convert(const L::Condition& in)
{
    Cond::Condition out;
    out.id = in.index;
    out.name = in.name;
    for (const auto& m : in.memory)
    {
        Cond::MemoryDeclaration d;
        d.name = m.name;
        d.type = Same<Cond::MemoryDeclaration::Type>(m.type);
        d.initial = Convert(m.initial);
        d.scope = Same<Cond::MemoryDeclaration::Scope>(m.scope);
        out.memory.push_back(d);
    }
    for (const auto& c : in.cases)
    {
        Cond::Case k;
        k.when = Convert(c.when);
        for (const auto& a : c.actions)
        {
            k.actions.push_back(Convert(a));
        }
        k.met = c.met;
        out.cases.push_back(k);
    }
    out.otherwise_met = in.otherwise_met;
    out.lua = in.lua;
    return out;
}

} // namespace

Cond::Action ConvertAction(const Landstalker::Conditions::Action& action)
{
    return Convert(action);
}

Cond::ConditionSet Read(const std::function<std::optional<std::string>(const std::string&)>& read, const std::string& archive_name)
{
    const auto index = read(INDEX);
    if (!index)
    {
        throw std::runtime_error(std::string("There is no ") + INDEX + " in " + archive_name);
    }
    const std::string folder = FOLDER;
    L::ConditionMap conditions;
    try
    {
        conditions = L::AllFromYaml(*index, [&](const std::string& file) { return read(folder + file); }, folder);
    }
    catch (const std::exception& e)
    {
        throw std::runtime_error(std::string(e.what()) + " (in " + archive_name + ")");
    }
    Cond::ConditionSet out;
    for (const auto& [id, condition] : conditions)
    {
        out.conditions.emplace(id, Convert(condition));
    }
    return out;
}

void CheckWaits(const BehaviourProgram& program, const Cond::ConditionSet& conditions)
{
    // EB_WaitForCondition (spritebehaviours.asm:1735): the byte after the command is the id
    for (uint32_t offset = 0; offset < program.GetSize(); ++offset)
    {
        if (!program.IsRecordStart(offset))
        {
            continue;
        }
        const BehaviourProgram::Command* command = program.GetCommand(program.GetByte(offset));
        if (!command || command->name != "WaitForCondition")
        {
            continue;
        }
        const int id = program.GetByte(offset + 1);
        if (!conditions.Find(id))
        {
            throw std::runtime_error("entities/behaviours/: " + program.Describe(offset) + " waits on condition " + std::to_string(id) +
                ", which has no file in " + FOLDER);
        }
    }
}

namespace {

void CheckTest(const Cond::Test& t, int flag_count, int item_count, const std::string& where)
{
    for (const auto* list : { &t.set, &t.clear })
    {
        for (const int64_t flag : *list)
        {
            if (flag >= flag_count)
            {
                throw std::runtime_error(where + " tests flag " + std::to_string(flag) + ", past state/state.yaml's " +
                    std::to_string(flag_count) + " flags");
            }
        }
    }
    if (t.kind == Cond::Test::Kind::ITEM && t.item >= item_count)
    {
        throw std::runtime_error(where + " tests item " + std::to_string(t.item) + ", past state/state.yaml's " +
            std::to_string(item_count) + " inventory items");
    }
    for (const auto& c : t.children)
    {
        CheckTest(c, flag_count, item_count, where);
    }
}

void CheckActions(const std::vector<Cond::Action>& actions, int flag_count, int item_count, const std::string& where)
{
    for (const auto& a : actions)
    {
        if ((a.kind == Cond::Action::Kind::SET_FLAG || a.kind == Cond::Action::Kind::CLEAR_FLAG) && a.value >= flag_count)
        {
            throw std::runtime_error(where + " writes flag " + std::to_string(a.value) + ", past state/state.yaml's " +
                std::to_string(flag_count) + " flags");
        }
        for (const auto& t : a.test)
        {
            CheckTest(t, flag_count, item_count, where);
        }
        CheckActions(a.then, flag_count, item_count, where);
        CheckActions(a.otherwise, flag_count, item_count, where);
    }
}

} // namespace

void CheckLimits(const Cond::ConditionSet& conditions, int flag_count, int item_count)
{
    for (const auto& [id, condition] : conditions.conditions)
    {
        const std::string where = std::string(FOLDER) + L::GetFileName(id) + ".yaml";
        for (const auto& c : condition.cases)
        {
            CheckTest(c.when, flag_count, item_count, where);
            CheckActions(c.actions, flag_count, item_count, where);
        }
    }
}

void CheckLua(const Cond::ConditionSet& conditions, const script::ScriptLibrary* scripts, const std::string& scripts_error)
{
    std::vector<script::ConditionText> texts;
    for (const auto& [id, condition] : conditions.conditions)
    {
        if (!condition.lua)
        {
            continue;
        }
        const std::string where = std::string(FOLDER) + L::GetFileName(id) + ".yaml";
        if (!scripts)
        {
            throw std::runtime_error(where + " is a Lua condition, but the archive's Lua didn't load: " + scripts_error);
        }
        texts.push_back({where, *condition.lua});
    }
    // All in one scratch host: the modules load once, not once a condition
    const std::vector<script::Problem> problems = texts.empty() ? std::vector<script::Problem>{}
                                                                : script::CheckLuaConditions(*scripts, texts);
    std::string text;
    for (std::size_t n = 0; n < problems.size(); ++n)
    {
        if (n == 0 || problems[n].where != problems[n - 1].where)
        {
            text += (text.empty() ? "" : "\n") + problems[n].where + " (Lua) can't run:";
        }
        text += "\n" + problems[n].Text();
    }
    if (!text.empty())
    {
        throw std::runtime_error(text);
    }
}

} // namespace ConditionFiles
