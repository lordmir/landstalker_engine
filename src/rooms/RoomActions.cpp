#include "RoomActions.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace RoomAct {

namespace
{
    // The entries that may run in a room (by the index: RoomActionList::index), in the chain's order
    std::vector<std::size_t> Candidates(const RoomActionList& list, uint16_t room, uint16_t original_room)
    {
        if (list.index.entries != list.entries.size())
        {
            throw std::logic_error("the room actions aren't indexed (RoomAct::Index)");
        }
        std::vector<std::size_t> out = list.index.other;
        if (const auto found = list.index.room.find(room); found != list.index.room.end())
        {
            out.insert(out.end(), found->second.begin(), found->second.end());
        }
        if (const auto found = list.index.original_room.find(original_room); found != list.index.original_room.end())
        {
            out.insert(out.end(), found->second.begin(), found->second.end());
        }
        std::sort(out.begin(), out.end());
        return out;
    }

    class Runner
    {
    public:
        Runner(const RoomActionList& list_, SpawnWorld& world_, const Inputs& inputs_, Report& report_, const LuaEntry& lua_)
            : list(list_), world(world_), inputs(inputs_), report(report_), lua(lua_)
        {
        }

        void Run()
        {
            // The entries keyed on other rooms pass over: only the room's candidates are run
            for (const std::size_t i : Candidates(list, inputs.room, inputs.original_room))
            {
                const Entry& entry = list.entries[i];
                entry_index = i;
                if (!RunEntry(entry))
                {
                    return;
                }
            }
        }

    private:
        const RoomActionList& list;
        SpawnWorld& world;
        const Inputs& inputs;
        Report& report;
        const LuaEntry& lua;
        std::size_t entry_index = 0;

        const Entry& Current() const
        {
            return list.entries[entry_index];
        }

        void Note(const std::string& text)
        {
            report.notes.push_back(Current().where + ": " + text);
        }

        // Whether the chain goes on past the entry
        bool RunEntry(const Entry& entry)
        {
            switch (entry.key)
            {
            case Entry::Key::ROOM:
                if (inputs.room != entry.room)
                {
                    return true;
                }
                break;
            case Entry::Key::ORIGINAL_ROOM:
                if (inputs.original_room != entry.room)
                {
                    return true;
                }
                break;
            case Entry::Key::TREE_WARP_CLEARING:
                return TreeWarp(entry.tree_warp);
            }
            report.run.push_back(entry_index);
            if (entry.lua && lua)
            {
                RunLua();
            }
            else if (entry.lua)
            {
                Note("its Lua isn't run here (no Lua to run it with)");
            }
            else
            {
                try
                {
                    Do(entry.body);
                }
                catch (const world::Unsupported& unsupported)
                {
                    Note("needs " + world::FeatureNames(unsupported.missing) + ", which the engine doesn't keep yet: the chain stops here");
                    return false;
                }
            }
            return entry.continues;
        }

        // The entry's Lua, its flag changes reported as its actions' would be
        void RunLua()
        {
            const uint32_t count = world.FlagCount();
            std::vector<bool> before(count);
            for (uint32_t flag = 0; flag < count; ++flag)
            {
                before[flag] = world.Flag(flag);
            }
            lua(entry_index);
            for (uint32_t flag = 0; flag < count; ++flag)
            {
                const bool set = world.Flag(flag);
                if (set != before[flag])
                {
                    report.flag_changes.push_back({static_cast<uint16_t>(flag), set, entry_index});
                }
            }
        }

        // _Next23 and ContinueTreeWarpCheck (customroomactions1.asm, customroomactions2.asm)
        bool TreeWarp(const TreeWarp& tree_warp)
        {
            // cmpi.b #music,(g_BGM).l
            if (inputs.music != (tree_warp.music & 0xFF))
            {
                return true;
            }
            report.run.push_back(entry_index);
            // A big-tree room (BigTreeLocations), or the flag clear: the chain ends
            if (inputs.has_warp_tree || !world.Flag(static_cast<uint32_t>(tree_warp.flag)))
            {
                return false;
            }
            const std::vector<SpawnRecord>& records = world.Records();
            for (int64_t slot = 0; slot < tree_warp.scan; ++slot)
            {
                // tst.b (a5); bmi.w _Done: the end of the list (InitialiseSprites' marker after the
                // last record is the end too)
                if (slot >= static_cast<int64_t>(records.size()) || records[static_cast<std::size_t>(slot)].ends_list)
                {
                    return false;
                }
                const SpawnRecord& record = records[static_cast<std::size_t>(slot)];
                if ((record.interact & SpriteBody::IF_HOSTILE) && !(record.combat & SpriteBody::CF_INVINCIBLE))
                {
                    world.Hide(static_cast<int>(slot));
                }
            }
            report.full_tree_walk = true;
            Note("walked all " + std::to_string(tree_warp.scan) +
                 " slots without meeting the end of the list: the chain goes on with the game's sprite pointer (a5) past "
                 "its table, where the later entries' a5-based writes would land; the engine writes the slots they name");
            return true;
        }

        bool Slot(int64_t slot)
        {
            if (slot >= 0 && slot < world.EntityCount())
            {
                return true;
            }
            Note("names entity " + std::to_string(slot) + ", past the room's " + std::to_string(world.EntityCount()) +
                 ": not written (the game would write into the cleared table or over the end marker)");
            return false;
        }

        void SetEntity(int slot, const std::vector<std::pair<Cond::Field, Cond::Operand>>& fields)
        {
            // In the field order (cell, z, facing, hidden, parked, behaviour_word...), as every stock
            // entry writes them
            std::vector<std::pair<Cond::Field, Cond::Operand>> ordered = fields;
            std::stable_sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (const auto& [field, value] : ordered)
            {
                switch (field)
                {
                case Cond::Field::CELL: world.MoveTo(slot, static_cast<int>(value.number), static_cast<int>(value.y)); break;
                case Cond::Field::Z: world.SetZ(slot, static_cast<uint16_t>(value.number)); break;
                case Cond::Field::FACING: world.SetFacing(slot, static_cast<int>(value.number)); break;
                case Cond::Field::HIDDEN: world.SetHidden(slot, value.number != 0); break;
                case Cond::Field::PARKED:
                    if (value.number != Cond::PARKED_X)
                    {
                        throw std::logic_error(Current().where + " parks an entity other than by x");
                    }
                    world.ParkX(slot);
                    break;
                case Cond::Field::BEHAVIOUR_WORD: world.SetBehaviourWord(slot, static_cast<uint16_t>(value.number)); break;
                case Cond::Field::GRAVITY: world.Write(slot, world::Field::GRAVITY, value.number); break;
                case Cond::Field::NOT_SOLID: world.Write(slot, world::Field::NOT_SOLID, value.number); break;
                default:
                    throw std::logic_error(Current().where + " writes " + Cond::GetFieldName(field) + ", which a room action can't");
                }
            }
        }

        void Do(const std::vector<Cond::Action>& actions)
        {
            using K = Cond::Action::Kind;
            using T = Cond::Action::Target;
            for (const Cond::Action& a : actions)
            {
                switch (a.kind)
                {
                case K::SET_FLAG:
                case K::CLEAR_FLAG:
                {
                    const auto flag = static_cast<uint32_t>(a.value);
                    const bool set = a.kind == K::SET_FLAG;
                    const bool was = world.Flag(flag);
                    world.SetFlag(flag, set);
                    if (world.Flag(flag) != was)
                    {
                        report.flag_changes.push_back({static_cast<uint16_t>(flag), set, entry_index});
                    }
                    break;
                }
                case K::HIDE:
                    for (const int64_t slot : a.slots)
                    {
                        if (Slot(slot))
                        {
                            world.Hide(static_cast<int>(slot));
                        }
                    }
                    break;
                case K::SET:
                    switch (a.target)
                    {
                    case T::ENTITY:
                        if (Slot(a.slot))
                        {
                            SetEntity(static_cast<int>(a.slot), a.fields);
                        }
                        break;
                    case T::ENTITIES:
                        for (const int64_t slot : a.slots)
                        {
                            if (Slot(slot))
                            {
                                SetEntity(static_cast<int>(slot), a.fields);
                            }
                        }
                        break;
                    case T::PLAYBACK:
                        for (const auto& [field, value] : a.playback)
                        {
                            const uint16_t word = world.Playback();
                            switch (field)
                            {
                            case Cond::PlaybackField::WORD: world.SetPlayback(static_cast<uint16_t>(value)); break;
                            case Cond::PlaybackField::INPUT:
                                world.SetPlayback(static_cast<uint16_t>((word & 0x00FF) | ((value & 0xFF) << 8)));
                                break;
                            case Cond::PlaybackField::TIMER:
                                world.SetPlayback(static_cast<uint16_t>((word & 0xFF00) | (value & 0xFF)));
                                break;
                            }
                        }
                        break;
                    case T::SELF:
                    case T::PLAYER:
                    case T::MEMORY:
                        throw std::logic_error(Current().where + " sets what a room action can't (self, the player or memory)");
                    }
                    break;
                case K::IF:
                    Do(cond::Holds(a.test.at(0), world, inputs.ports) ? a.then : a.otherwise);
                    break;
                case K::END_LIST:
                    // At the room's count: $FFFF over InitialiseSprites' end marker, which is $FFFF
                    // already (archive_check allows it)
                    if (a.value != world.EntityCount() && Slot(a.value))
                    {
                        world.EndList(static_cast<int>(a.value));
                    }
                    break;
                case K::RETYPE:
                    for (const int64_t slot : a.slots)
                    {
                        if (Slot(slot))
                        {
                            world.Retype(static_cast<int>(slot), a.retype);
                        }
                    }
                    break;
                case K::SOUND:
                    throw std::logic_error(Current().where + " plays a sound, which a room action can't");
                }
            }
        }
    };

    void AddTestFlags(const Cond::Test& test, std::vector<uint16_t>& flags)
    {
        const auto add = [&flags](int64_t flag)
        {
            const auto id = static_cast<uint16_t>(flag);
            if (std::find(flags.begin(), flags.end(), id) == flags.end())
            {
                flags.push_back(id);
            }
        };
        for (const int64_t flag : test.set)
        {
            add(flag);
        }
        for (const int64_t flag : test.clear)
        {
            add(flag);
        }
        if (test.kind == Cond::Test::Kind::FLAG_NUMBER)
        {
            for (int64_t bit = 0; bit < test.bits; ++bit)
            {
                add(test.low + bit);
            }
        }
        for (const Cond::Test& child : test.children)
        {
            AddTestFlags(child, flags);
        }
    }

    void AddActionFlags(const std::vector<Cond::Action>& actions, std::vector<uint16_t>& flags)
    {
        for (const Cond::Action& a : actions)
        {
            if (a.kind == Cond::Action::Kind::SET_FLAG || a.kind == Cond::Action::Kind::CLEAR_FLAG)
            {
                const auto id = static_cast<uint16_t>(a.value);
                if (std::find(flags.begin(), flags.end(), id) == flags.end())
                {
                    flags.push_back(id);
                }
            }
            for (const Cond::Test& test : a.test)
            {
                AddTestFlags(test, flags);
            }
            AddActionFlags(a.then, flags);
            AddActionFlags(a.otherwise, flags);
        }
    }
}

void Run(const RoomActionList& list, SpawnWorld& world, const Inputs& inputs, Report& report, const LuaEntry& lua)
{
    report = Report{};
    Runner(list, world, inputs, report, lua).Run();
}

Report Run(const RoomActionList& list, SpawnWorld& world, const Inputs& inputs)
{
    Report report;
    Run(list, world, inputs, report);
    return report;
}

std::vector<std::size_t> EntriesFor(const RoomActionList& list, uint16_t room, uint16_t original_room)
{
    std::vector<std::size_t> entries;
    for (const std::size_t i : Candidates(list, room, original_room))
    {
        const Entry& e = list.entries[i];
        entries.push_back(i);
        // A met key ends the chain after its body (unless continue): the later entries aren't reached
        if (e.key != Entry::Key::TREE_WARP_CLEARING && !e.continues)
        {
            break;
        }
    }
    return entries;
}

std::vector<uint16_t> FlagsRead(const RoomActionList& list, uint16_t room, uint16_t original_room, bool has_warp_tree)
{
    std::vector<uint16_t> flags;
    for (const std::size_t i : EntriesFor(list, room, original_room))
    {
        const Entry& e = list.entries[i];
        if (e.key == Entry::Key::TREE_WARP_CLEARING)
        {
            // A big-tree room ends the chain before its flag is tested
            const auto flag = static_cast<uint16_t>(e.tree_warp.flag);
            if (!has_warp_tree && std::find(flags.begin(), flags.end(), flag) == flags.end())
            {
                flags.push_back(flag);
            }
            continue;
        }
        AddActionFlags(e.body, flags);
    }
    return flags;
}

} // namespace RoomAct
