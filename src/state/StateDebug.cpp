#include "StateDebug.h"

#include <algorithm>

namespace StateDebug
{
    void GiveAllItems(GameState& state)
    {
        // DebugGetAllItems: move.w #$3F,d0 ... dbf: every item, the last first
        static constexpr int DEBUG_ITEM_COUNT = 9; // moveq #9,d1
        for (std::size_t item = state.inventory.Count(); item-- > 0;)
        {
            const auto id = static_cast<uint16_t>(item);
            if (state.inventory.MaxQuantity(id) != 0)
            {
                state.inventory.SetQuantity(id, DEBUG_ITEM_COUNT);
            }
        }
    }

    void ToggleSwordCharge(GameState& state)
    {
        const uint16_t full = state.rules->sword_charge_full;
        state.transient.sword_charge = state.transient.sword_charge >= full ? 0 : full;
    }

    std::vector<uint16_t> FlagsRoomReads(const GameState& state, const RoomGraphics& room, const RoomMusic& music,
                                         uint8_t track, const std::vector<uint16_t>& script_flags,
                                         const std::vector<uint16_t>& room_action_flags)
    {
        std::vector<uint16_t> flags;
        const auto add = [&](uint16_t flag)
        {
            if (flag < state.flags.Count() && std::find(flags.begin(), flags.end(), flag) == flags.end())
            {
                flags.push_back(flag);
            }
        };
        // CheckFlags (loadroomsprites.asm:655-663): the room actions, then the entity tables
        for (const uint16_t flag : room_action_flags)
        {
            add(flag);
        }
        for (const auto& visibility : room.entity_flags.visibility)
        {
            add(visibility.flag);
        }
        for (const auto& event : room.entity_flags.one_time_events)
        {
            add(event.on_flag);
            add(event.off_flag);
        }
        // CheckFlagsToHideMultipleSprites and CheckLockedDoorSpriteFlags: each table's first entry
        // alone (FindNextRoomFlagMatch); CheckPermanentSwitchFlags: every entry
        for (const auto* table : {&room.entity_flags.multiple_entity_hides, &room.entity_flags.locked_doors})
        {
            if (!table->empty())
            {
                add(table->front().flag);
            }
        }
        for (const auto& entry : room.entity_flags.permanent_switches)
        {
            add(entry.flag);
        }
        if (room.info.lifestock_flag)
        {
            add(*room.info.lifestock_flag);
        }
        add(music.silent_while_flag);
        for (const auto& swap : music.swaps)
        {
            if (track == swap.track)
            {
                add(swap.flag);
                if (swap.flag < state.flags.Count() && state.flags.IsSet(swap.flag))
                {
                    track = swap.plays;
                }
            }
        }
        // CheckRoomGfxFlags (mapflagchanges.asm:10-90): the room's swap tables, then the tree warp's
        const RoomTileSwapFlags& swaps = room.tile_swap_flags;
        for (const auto* table : {&swaps.normal, &swaps.locked_doors})
        {
            for (const RoomTileSwapFlags::Entry& entry : *table)
            {
                if (entry.flag)
                {
                    add(*entry.flag);
                }
            }
        }
        if (swaps.tree_warp)
        {
            add(swaps.tree_warp->gate_flag);
            add(swaps.tree_warp->flag);
            add(static_cast<uint16_t>(swaps.tree_warp->flag + 1));
        }
        for (const uint16_t flag : script_flags)
        {
            add(flag);
        }
        return flags;
    }
}
