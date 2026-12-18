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
                                         uint8_t track)
    {
        std::vector<uint16_t> flags;
        const auto add = [&](uint16_t flag)
        {
            if (flag < state.flags.Count() && std::find(flags.begin(), flags.end(), flag) == flags.end())
            {
                flags.push_back(flag);
            }
        };
        for (const auto& visibility : room.entity_flags.visibility)
        {
            add(visibility.flag);
        }
        for (const auto& event : room.entity_flags.one_time_events)
        {
            add(event.on_flag);
            add(event.off_flag);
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
        return flags;
    }
}
