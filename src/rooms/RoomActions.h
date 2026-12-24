#ifndef _ROOM_ACTIONS_H_
#define _ROOM_ACTIONS_H_

// The room actions' evaluator: the game's DoCustomRoomActions chain (customroomactions1.asm and 2)
// as the archive's rooms/room_actions.yaml has it (RoomActionData.h), run over a room's spawn records
// (SpawnWorld) at CheckFlags' point of the load (loadroomsprites.asm:655-663): after InitialiseSprites
// (the records, their scripts loaded, their Init* saved), before the flag tables, InitSpritePositions
// and the behaviours' reset. Each entry's tests are the conditions' (cond::Holds); its actions are the
// spawn-time writes (SpawnWorld), each as the game's code writes the record.
//
// The chain, as the game runs it:
// - the entries in the file's order; one whose key doesn't hold is passed over;
// - a room: or original_room: entry whose key holds runs its body, then ends the chain, whether its
//   tests held or not, unless it has continue: true;
// - the tree-warp clearing: with the music (g_BGM as the room loads: still the previous room's
//   track) its music, the chain ends in a big-tree room (has_warp_tree) and with its flag clear;
//   else it walks the first scan slots, HideSprite on every hostile one (InteractFlags bit 7) that
//   isn't invincible (CombatFlags bit 0), and ends the chain if the walk met the end of the list,
//   or goes on past it after a walk of all scan slots. The game's sprite pointer is then one past its
//   table (a5): the later entries' a5-based writes would land past it. The archive doesn't say
//   which writes are a5-based (the templates keep that for write-back), so the engine writes the
//   slots named and says so (Report::notes). No stock room has scan entities.
// A slot past the room's entities is logged and not written (archive_check refuses it): the game
// would write into the cleared table or over the end marker; an end_list at the room's count writes
// the end marker as it is (nothing changes, nothing logged). A lua: entry (a mod's) runs in its
// place, its key and continue kept, through the caller's LuaEntry (the engine's: RoomSession, a Lua
// call over the same world, all or nothing); without one it is logged and passed over. The entries
// keyed on other rooms are passed over by the list's index (RoomActionList::index), as the game's
// guards pass over them.
//
// Integers only, no randomness: the same records, player, flags and inputs give the same writes
// (the stock entries; a mod's Lua need not be).

#include "rooms/RoomActionData.h"
#include "rooms/SpawnWorld.h"
#include "conditions/ConditionEval.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace RoomAct {

// What the chain reads besides the world: its keys and the controller ports
struct Inputs
{
    uint16_t room = 0;          // g_CurrentRoom: the room loaded (the story's variant)
    uint16_t original_room = 0; // g_OriginalRoom
    uint8_t music = 0;          // g_BGM as the room loads: the previous room's track (0: none yet)
    bool has_warp_tree = false; // the room is a big-tree room (RoomInfo::has_warp_tree)
    cond::Ports ports;          // g_Controller1State, g_Controller2State (the engine's port 2: 0)
};

// What a run did besides its writes (which are in the world)
struct Report
{
    // The entries whose key held, in order (indices into the list)
    std::vector<std::size_t> run;
    // Each flag an action changed, in order (a write that left it as it was isn't one)
    struct FlagChange
    {
        uint16_t flag = 0;
        bool set = false;
        std::size_t entry = 0;
    };
    std::vector<FlagChange> flag_changes;
    // The tree-warp clearing walked all its slots and the chain went on (the a5 quirk)
    bool full_tree_walk = false;
    // What the engine logs: a slot past the room's, a lua: entry with no LuaEntry to run it, a
    // test the world can't answer, the full tree-warp walk. Each names the entry (Entry::where).
    std::vector<std::string> notes;
};

// A lua: entry's body run in its place (entry: its index in the list), over the world Run was
// given; the flags it changes are reported as an action's. It must not throw: a failure is its own
// to undo and log (RoomSession: a Lua call, all or nothing).
using LuaEntry = std::function<void(std::size_t entry)>;

// Runs the chain over world (Inputs: its keys), into report (cleared first), each lua: entry
// through lua (none: logged and passed over). Throws std::logic_error for an action or a test the
// room actions' reader refuses (a sound, a self or memory reference, a set of the player), or a
// list not indexed (Index): report then holds what the run did before it (its writes are in the
// world).
void Run(const RoomActionList& list, SpawnWorld& world, const Inputs& inputs, Report& report, const LuaEntry& lua = {});
Report Run(const RoomActionList& list, SpawnWorld& world, const Inputs& inputs);

// The entries that may run in a room, in the chain's order: those keyed on room and on
// original_room (its g_OriginalRoom), and the tree-warp clearing, up to the first keyed one that
// ends the chain (a met key without continue: the later entries aren't reached)
std::vector<std::size_t> EntriesFor(const RoomActionList& list, uint16_t room, uint16_t original_room);

// The flags those entries read or write (their tests', their flag writes', the tree-warp
// clearing's flag, unless has_warp_tree: a big-tree room ends the chain before it tests it), each
// once, in the order they are named: for the debug keys (FlagsRoomReads)
std::vector<uint16_t> FlagsRead(const RoomActionList& list, uint16_t room, uint16_t original_room, bool has_warp_tree);

} // namespace RoomAct

#endif // _ROOM_ACTIONS_H_
