#ifndef _STATE_DEBUG_H_
#define _STATE_DEBUG_H_

// What the engine's debug keys do to the state

#include "GameState.h"
#include "RoomGraphics.h"

#include <cstdint>
#include <vector>

namespace StateDebug
{
    // The game's debug menu's "all items" (DebugGetAllItems, scriptfuncs_debugitems.asm): every item
    // whose maximum isn't 0 is set to 9 of it (moveq #9,d1), which SetItemQuantity clamps to its
    // maximum. As the game's, it goes through SetItemQuantity, not GetItem: an item the game doesn't
    // keep in the inventory (the Life Stock) is stored like any other.
    void GiveAllItems(GameState& state);
    // The sword's charge full (the rules' sword_charge_full) if it isn't, else empty
    void ToggleSwordCharge(GameState& state);

    // The flags a room's load reads, once each, in order: its entity tables that the engine applies
    // (RoomEntityFlags::visibility, one_time_events), its Life Stock's sold flag, and the music's
    // (RoomMusic: the silent flag, and each swap's flag that track, or the track the swap before
    // left, reaches). Those past the state's flags aren't listed.
    std::vector<uint16_t> FlagsRoomReads(const GameState& state, const RoomGraphics& room, const RoomMusic& music,
                                         uint8_t track);
}

#endif // _STATE_DEBUG_H_
