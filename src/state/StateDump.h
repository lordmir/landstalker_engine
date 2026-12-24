#ifndef _STATE_DUMP_H_
#define _STATE_DUMP_H_

#include "GameState.h"

#include <cstdint>
#include <functional>
#include <string>

// Names for the dump's comments, where the caller has them (an empty function: none)
struct DumpNames
{
    std::function<std::string(uint16_t item)> item; // By item id
    std::function<std::string(uint16_t room)> room; // By room index
};

// The state as YAML, to read (the debug key's log): the location, health (with the hearts shown),
// gold, status and play time; the equipment and the items carried (one carried with none as 0; one
// never carried not listed); the flags set, each with its name if it has one, and every flags byte
// that isn't 0, raw; the chests opened and rooms visited, by id; the engine's declared values (if
// any: by key, in decimal); and the part that isn't saved (transient, its values too). Keys come in
// that order, and ids in theirs. Numbers are hex (0x...) but counts and values.
std::string DumpState(const GameState& state, const FlagNames& flag_names, const DumpNames& names = {});

#endif // _STATE_DUMP_H_
