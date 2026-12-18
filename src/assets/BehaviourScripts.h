#ifndef _BEHAVIOUR_SCRIPTS_H_
#define _BEHAVIOUR_SCRIPTS_H_

#include "BehaviourProgram.h"

#include <cstddef>
#include <string>
#include <vector>

// The behaviour scripts of an assets archive (entities/behaviours/, docs/assets_format.md), as
// liblandstalker reads and packs them, for BehaviourProgram, which knows nothing of liblandstalker.

// How many scripts the game has (liblandstalker's Behaviours::MAX_SCRIPTS): a room entity's 10-bit
// behaviour and the game's own fixed ids index them, and LoadSpriteBehaviour finds one by adding up
// the lengths before it, with no bound, so an archive has every one of them
std::size_t BehaviourScriptCount();

// Every command liblandstalker's Behaviours knows, by command byte ($00 to $67): its YAML name, its
// record's size, and where a goto's target is. (Those an archive may not hold, IsArchiveBehaviourCommand,
// included: the game's code puts entities on them.)
BehaviourProgram::Commands GetBehaviourCommands();

// Whether an archive's script may hold command byte id. The game's own code puts an entity on the
// five commands of a carried object being thrown or put down and of a dropped item ($10 ThrownObject,
// $16 PutDownObject, $2D Loot, $2F ThrownShopItem, $32 PutDownShopItem: their handlers work on what
// that code set up), and no release's scripts hold them; any other command liblandstalker knows may
// be held.
bool IsArchiveBehaviourCommand(int id);

// The scripts of entities/behaviours/, packed into the program the game would run (liblandstalker's
// Behaviours::Pack): documents[i] is script i's YAML (Behaviour%03d.yaml, as liblandstalker's
// BehaviourYamlConverter writes it), paths[i] its path for messages. Throws std::runtime_error, naming
// the file and the command, unless there is a document for each of the 1024 scripts holding its own
// Index, each reads as liblandstalker reads a script (strictly: known commands and parameters only,
// in range), none holds a command IsArchiveBehaviourCommand refuses, and they pack as the game's do
// (at most 255 bytes a script, every goto within reach).
BehaviourProgram PackBehaviourScripts(const std::vector<std::string>& documents, const std::vector<std::string>& paths);

#endif // _BEHAVIOUR_SCRIPTS_H_
