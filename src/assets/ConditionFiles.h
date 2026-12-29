#ifndef _CONDITION_FILES_H_
#define _CONDITION_FILES_H_

#include "conditions/ConditionData.h"

#include <functional>
#include <optional>
#include <string>

class BehaviourProgram;
namespace Landstalker::Conditions
{
    struct Action;
}
namespace script
{
    struct ScriptLibrary;
}

// The archive's WaitForCondition conditions (entities/behaviours/conditions/, docs/assets_format.md)
// for the engine: read strictly by liblandstalker (Conditions::AllFromYaml: an unknown key, a value
// out of its field's range, a missing or misnamed file all throw, naming the file and key path)
// and converted to the engine's model (conditions/ConditionData.h), which needs no liblandstalker.
namespace ConditionFiles {

// The folder the conditions are in, and its index
constexpr const char* FOLDER = "entities/behaviours/conditions/";
constexpr const char* INDEX = "entities/behaviours/conditions/conditions.yaml";

// read gives a file's text by its path in the archive (nullopt if there's none); archive_name is
// the archive's name, for messages. Throws std::runtime_error saying what's wrong.
Cond::ConditionSet Read(const std::function<std::optional<std::string>(const std::string&)>& read, const std::string& archive_name);

// Throws if a script's WaitForCondition names a condition the set has no file for, naming the
// script and the command
void CheckWaits(const BehaviourProgram& program, const Cond::ConditionSet& conditions);

// liblandstalker's action as the engine's (the room actions' bodies: RoomActionFiles)
Cond::Action ConvertAction(const Landstalker::Conditions::Action& action);

// Throws if a condition names a flag past flag_count (story flags: state/state.yaml's flags) or an
// item past item_count (inventory_items): the game would read or write RAM past them
void CheckLimits(const Cond::ConditionSet& conditions, int flag_count, int item_count);

// Throws if a Lua condition's text can't run against the archive's Lua (script::CheckLuaConditions,
// one scratch host for them all: every problem, by file and line), or if there is a Lua condition
// and scripts is null (the archive's Lua didn't load: scripts_error says why)
void CheckLua(const Cond::ConditionSet& conditions, const script::ScriptLibrary* scripts, const std::string& scripts_error);

} // namespace ConditionFiles

#endif // _CONDITION_FILES_H_
