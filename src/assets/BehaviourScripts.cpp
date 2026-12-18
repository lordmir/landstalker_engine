#include "BehaviourScripts.h"

#include <landstalker/behaviours/BehaviourYamlConverter.h>
#include <landstalker/behaviours/Behaviours.h>

#include <stdexcept>

using Landstalker::Behaviours;
using Landstalker::BehaviourYamlConverter;

std::size_t BehaviourScriptCount()
{
    return static_cast<std::size_t>(Behaviours::MAX_SCRIPTS);
}

bool IsArchiveBehaviourCommand(int id)
{
    using Type = Behaviours::CommandType;
    if (id < 0 || id >= Behaviours::COMMAND_COUNT)
    {
        return false;
    }
    switch (static_cast<Type>(id))
    {
    case Type::THROWN_OBJECT:
    case Type::PUT_DOWN_OBJECT:
    case Type::LOOT:
    case Type::THROWN_SHOP_ITEM:
    case Type::PUT_DOWN_SHOP_ITEM:
        return false;
    default:
        return true;
    }
}

BehaviourProgram::Commands GetBehaviourCommands()
{
    BehaviourProgram::Commands commands;
    for (int id = 0; id < Behaviours::COMMAND_COUNT; ++id)
    {
        const auto& definition = Behaviours::GetCommandById(id);
        BehaviourProgram::Command command;
        command.name = definition.name;
        command.size = static_cast<uint8_t>(Behaviours::GetRecordSize(definition.id));
        int at = 1;
        for (const auto& [name, type] : definition.params)
        {
            if (type == Behaviours::ParamType::LABEL)
            {
                command.target = static_cast<uint8_t>(at);
            }
            at += Behaviours::GetParamSize(type);
        }
        commands[static_cast<std::size_t>(id)] = command;
    }
    return commands;
}

BehaviourProgram PackBehaviourScripts(const std::vector<std::string>& documents, const std::vector<std::string>& paths)
{
    if (documents.size() != paths.size())
    {
        throw std::invalid_argument("PackBehaviourScripts: a path is needed for each document");
    }
    if (documents.size() != BehaviourScriptCount())
    {
        throw std::runtime_error("There are " + std::to_string(documents.size()) + " behaviour scripts: the game has " +
                                 std::to_string(Behaviours::MAX_SCRIPTS) + ", ids 0 to " + std::to_string(Behaviours::MAX_SCRIPTS - 1));
    }
    Behaviours::ScriptMap scripts;
    std::vector<std::string> names;
    for (std::size_t i = 0; i < documents.size(); ++i)
    {
        int id = -1;
        std::string name;
        std::vector<Behaviours::Command> commands;
        try
        {
            commands = BehaviourYamlConverter::FromYaml(documents[i], id, name);
        }
        catch (const std::exception& e)
        {
            throw std::runtime_error(paths[i] + ": " + e.what());
        }
        if (id != static_cast<int>(i))
        {
            throw std::runtime_error(paths[i] + " holds Index " + std::to_string(id) + ": it must be script " + std::to_string(i) +
                                     "'s, Index " + std::to_string(i));
        }
        for (std::size_t c = 0; c < commands.size(); ++c)
        {
            const auto command = static_cast<int>(commands[c].command);
            if (!IsArchiveBehaviourCommand(command))
            {
                throw std::runtime_error(paths[i] + ": command " + std::to_string(c + 1) + ", " + Behaviours::GetCommandById(command).name +
                                         ", is the game's own, for an object thrown, put down or dropped: a script can't hold it");
            }
        }
        scripts.emplace(id, std::make_pair(Behaviours::GetScriptName(id), std::move(commands)));
        names.push_back(std::move(name));
    }
    std::pair<std::vector<uint8_t>, std::vector<uint8_t>> packed;
    try
    {
        packed = Behaviours::Pack(scripts);
    }
    catch (const std::exception& e)
    {
        throw std::runtime_error(std::string("The behaviour scripts don't fit the game's tables: ") + e.what());
    }
    std::vector<std::size_t> lengths(packed.first.begin(), packed.first.end());
    return BehaviourProgram(std::move(lengths), std::move(packed.second), GetBehaviourCommands(), std::move(names));
}
