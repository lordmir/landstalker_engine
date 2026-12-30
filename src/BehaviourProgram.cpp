#include "BehaviourProgram.h"

#include <algorithm>
#include <cstdio>
#include <stdexcept>

BehaviourProgram::BehaviourProgram(std::vector<std::size_t> lengths, std::vector<uint8_t> bytes_in, const Commands& commands_in,
                                   std::vector<std::string> names)
    : bytes(std::move(bytes_in)), sizes(std::move(lengths)), display_names(std::move(names)), commands(commands_in)
{
    if (sizes.empty())
    {
        throw std::runtime_error("The behaviour program has no scripts");
    }
    if (!display_names.empty() && display_names.size() != sizes.size())
    {
        throw std::runtime_error("The behaviour program has " + std::to_string(display_names.size()) + " names for " +
                                 std::to_string(sizes.size()) + " scripts");
    }
    if (display_names.empty())
    {
        for (std::size_t id = 0; id < sizes.size(); ++id)
        {
            display_names.push_back(GetScriptName(id));
        }
    }
    for (const auto& command : commands)
    {
        if (command && (command->size == 0 || command->target >= command->size))
        {
            throw std::runtime_error("The behaviour command " + command->name + " has a record of " + std::to_string(command->size) +
                                     " bytes and its target at " + std::to_string(command->target));
        }
    }
    record_start.assign(bytes.size(), false);
    command_number.assign(bytes.size(), 0);
    std::size_t start = 0;
    for (std::size_t id = 0; id < sizes.size(); ++id)
    {
        if (start > bytes.size() || sizes[id] > bytes.size() - start)
        {
            throw std::runtime_error(GetScriptName(id) + " runs past the behaviour program's " + std::to_string(bytes.size()) + " bytes");
        }
        starts.push_back(static_cast<uint32_t>(start));
        const std::size_t end = start + sizes[id];
        int number = 0;
        for (std::size_t at = start; at < end;)
        {
            const auto* command = GetCommand(bytes[at]);
            const std::string where = GetScriptName(id) + " byte " + std::to_string(at - start);
            if (!command)
            {
                char hex[8];
                std::snprintf(hex, sizeof(hex), "$%02X", bytes[at]);
                throw std::runtime_error(where + ": " + hex + " is not a behaviour command");
            }
            if (command->size > end - at)
            {
                throw std::runtime_error(where + ": " + command->name + " is cut short by the script's end");
            }
            record_start[at] = true;
            command_number[at] = ++number;
            ++record_count;
            at += command->size;
        }
        start = end;
    }
    if (start != bytes.size())
    {
        throw std::runtime_error("The behaviour program's scripts hold " + std::to_string(start) + " of its " +
                                 std::to_string(bytes.size()) + " bytes");
    }
    // Every goto lands on a record of its own script
    for (std::size_t id = 0; id < sizes.size(); ++id)
    {
        for (std::size_t at = starts[id]; at < starts[id] + sizes[id]; at += GetCommand(bytes[at])->size)
        {
            const auto* command = GetCommand(bytes[at]);
            if (command->target == 0)
            {
                continue;
            }
            const auto target = static_cast<std::ptrdiff_t>(at) + static_cast<int8_t>(bytes[at + command->target]);
            if (target < static_cast<std::ptrdiff_t>(starts[id]) || target >= static_cast<std::ptrdiff_t>(starts[id] + sizes[id]) ||
                !record_start[static_cast<std::size_t>(target)])
            {
                throw std::runtime_error(GetScriptName(id) + " command " + std::to_string(command_number[at]) + ": " + command->name +
                                         " doesn't go to a command of its script");
            }
        }
    }
}

BehaviourProgram::WalkResult BehaviourProgram::Walk(uint32_t from, const std::function<WalkStep(uint32_t at)>& step) const
{
    std::vector<bool> seen(bytes.size(), false);
    uint32_t at = from;
    for (;;)
    {
        if (!IsRecordStart(at))
        {
            return WalkResult{WalkEnd::STOPS, at};
        }
        if (seen[at])
        {
            return WalkResult{WalkEnd::CYCLES, at};
        }
        seen[at] = true;
        switch (step(at))
        {
        case WalkStep::RELEASE: return WalkResult{WalkEnd::RELEASES, at};
        case WalkStep::STOP: return WalkResult{WalkEnd::STOPS, at};
        case WalkStep::GO: break;
        }
        const Command* command = GetCommand(bytes[at]);
        at = command->target ? static_cast<uint32_t>(static_cast<int64_t>(at) + static_cast<int8_t>(bytes[at + command->target]))
                             : at + command->size;
    }
}

uint32_t BehaviourProgram::GetScriptStart(std::size_t id) const
{
    if (id >= starts.size())
    {
        throw std::out_of_range("There is no behaviour script " + std::to_string(id));
    }
    return starts[id];
}

std::size_t BehaviourProgram::GetScriptSize(std::size_t id) const
{
    if (id >= sizes.size())
    {
        throw std::out_of_range("There is no behaviour script " + std::to_string(id));
    }
    return sizes[id];
}

std::string BehaviourProgram::GetScriptName(std::size_t id)
{
    char name[32];
    std::snprintf(name, sizeof(name), "Behaviour%03zu", id);
    return name;
}

const std::string& BehaviourProgram::GetDisplayName(std::size_t id) const
{
    if (id >= display_names.size())
    {
        throw std::out_of_range("There is no behaviour script " + std::to_string(id));
    }
    return display_names[id];
}

std::optional<BehaviourProgram::Location> BehaviourProgram::Locate(uint32_t offset) const
{
    if (offset >= bytes.size())
    {
        return std::nullopt;
    }
    // The script holding the byte: the last whose start is at or before it and that isn't empty
    auto found = std::upper_bound(starts.begin(), starts.end(), offset);
    std::size_t id = static_cast<std::size_t>(found - starts.begin()) - 1;
    while (sizes[id] == 0)
    {
        --id;
    }
    return Location{id, offset - starts[id], command_number[offset]};
}

std::string BehaviourProgram::Describe(uint32_t offset) const
{
    const auto location = Locate(offset);
    if (!location)
    {
        return "byte " + std::to_string(offset) + ", past the behaviour scripts' end";
    }
    std::string text = GetScriptName(location->script);
    if (display_names[location->script] != text)
    {
        text += " (" + display_names[location->script] + ")";
    }
    if (location->command == 0)
    {
        return text + " byte " + std::to_string(location->offset);
    }
    return text + " command " + std::to_string(location->command) + ", " + GetCommand(bytes[offset])->name;
}

std::vector<uint16_t> BehaviourProgram::GetScriptFlags(std::size_t id) const
{
    std::vector<uint16_t> flags;
    const uint32_t start = GetScriptStart(id);
    const uint32_t end = start + static_cast<uint32_t>(GetScriptSize(id));
    for (uint32_t offset = start; offset < end; ++offset)
    {
        const Command* command = IsRecordStart(offset) ? GetCommand(GetByte(offset)) : nullptr;
        if (command && (command->name == "SetFlag" || command->name == "ClearFlag" || command->name == "WaitForFlagSet" ||
                        command->name == "WaitForFlagClear"))
        {
            flags.push_back(static_cast<uint16_t>(GetByte(offset + 1) * 8 + (GetByte(offset + 2) & 7)));
        }
    }
    return flags;
}

std::optional<std::size_t> BehaviourData::FindEnemyAi(uint16_t type) const
{
    const auto found = std::find(enemy_ai_types.begin(), enemy_ai_types.end(), type);
    if (found == enemy_ai_types.end())
    {
        return std::nullopt;
    }
    return static_cast<std::size_t>(found - enemy_ai_types.begin());
}
