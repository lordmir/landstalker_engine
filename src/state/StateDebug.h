#ifndef _STATE_DEBUG_H_
#define _STATE_DEBUG_H_

// What the engine's debug keys do to the state

#include "GameState.h"
#include "RoomGraphics.h"

#include <cstdint>
#include <vector>

namespace StateDebug
{
    // The game's "all items" debug cheat, Up on pad 2 (DebugGetAllItems, scriptfuncs_debugitems.asm,
    // from debugcheats.asm's _itemCheat): every item whose maximum isn't 0 is set to 9 of it
    // (moveq #9,d1), which SetItemQuantity clamps to its maximum. As the game's, it goes through SetItemQuantity, not GetItem: an item the game doesn't
    // keep in the inventory (the Life Stock) is stored like any other.
    void GiveAllItems(GameState& state);
    // The sword's charge full (the rules' sword_charge_full) if it isn't, else empty
    void ToggleSwordCharge(GameState& state);

    // The flags a room's load reads, once each, in order: room_action_flags, those its room actions
    // test or write (RoomAct::FlagsRead: CheckFlags runs them first), its entity tables that the engine applies
    // (RoomEntityFlags::visibility, one_time_events; the first entry of multiple_entity_hides and of
    // locked_doors, as FindNextRoomFlagMatch reads them; permanent_switches), its Life Stock's sold flag, the music's
    // (RoomMusic: the silent flag, and each swap's flag that track, or the track the swap before
    // left, reaches), and its tile swaps' (RoomTileSwapFlags, as CheckRoomGfxFlags tests them:
    // normal's and locked_doors' flags, then the tree warp's gate flag, flag and flag + 1); then
    // script_flags, those its entities' scripts set, clear or wait on (BehaviourProgram::GetScriptFlags),
    // which the room reads as it runs. Those past the state's flags aren't listed.
    std::vector<uint16_t> FlagsRoomReads(const GameState& state, const RoomGraphics& room, const RoomMusic& music,
                                         uint8_t track, const std::vector<uint16_t>& script_flags = {},
                                         const std::vector<uint16_t>& room_action_flags = {});
}

#endif // _STATE_DEBUG_H_
