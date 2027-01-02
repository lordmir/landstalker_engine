#include "GameRules.h"

#include <algorithm>
#include <utility>

namespace GameRules
{
    GameState NewGame(std::shared_ptr<const GameStateRules> rules, const NewGameRules& new_game,
                      std::function<uint8_t(uint16_t item)> max_quantity)
    {
        GameState state(std::move(rules), std::move(max_quantity));
        // LoadGame: SetFlag FLAG_INTRO_IN_PROGRESS, then move.b #$03,(g_Flags+FLAGBYTE_CHICKEN_TOSS_BEST)
        for (const uint16_t flag : new_game.flags_set)
        {
            state.flags.Set(flag);
        }
        for (const auto& [byte, value] : new_game.flag_bytes)
        {
            state.flags.SetByte(byte, value);
        }
        // ClearGameData
        state.health = new_game.health;
        state.max_health = new_game.max_health;
        state.location = new_game.location;
        return state;
    }

    void InitLoadGameState(GameState& state)
    {
        state.transient.combat = {};
        state.transient.look = {};
    }

    void ApplyIntroEnd(GameState& state, const NewGameRules& new_game)
    {
        // CSA_0112: move.b #ITM_STATUEOFJYPTA,d0; jsr CheckAndConsumeItem
        state.inventory.Consume(new_game.intro_end.consume_item);
        // CSA_0113: the room, place and facing, ClearFlag FLAG_INTRO_IN_PROGRESS
        state.location = new_game.intro_end.location;
        for (const uint16_t flag : new_game.intro_end.flags_cleared)
        {
            state.flags.Clear(flag);
        }
        // CSA_0112: move.w #ROOM_INTRO_5,(g_OriginalRoom).l (CSA_0113 writes none: its
        // LookupWarpDestination, GameStart.h, may), and Friday perched (move.b #FRIDAY_PERCH to
        // g_FridayAnimation1 and 2)
        if (new_game.intro_end.original_room)
        {
            state.original_room = *new_game.intro_end.original_room;
        }
        if (new_game.intro_end.friday_current)
        {
            state.transient.friday.current = *new_game.intro_end.friday_current;
        }
        if (new_game.intro_end.friday_next)
        {
            state.transient.friday.next = *new_game.intro_end.friday_next;
        }
    }

    void AddGold(GameState& state, uint16_t amount)
    {
        const unsigned sum = static_cast<unsigned>(state.gold) + amount;
        state.gold = static_cast<uint16_t>(std::min(sum, static_cast<unsigned>(state.rules->gold_limit)));
    }

    bool RemoveGold(GameState& state, uint16_t amount)
    {
        if (amount > state.gold)
        {
            return false;
        }
        state.gold = static_cast<uint16_t>(state.gold - amount);
        return true;
    }

    void AddHealth(GameState& state, uint16_t amount)
    {
        const unsigned sum = static_cast<unsigned>(state.health) + amount;
        state.health = sum > 0xFFFF || sum > state.max_health ? state.max_health : static_cast<uint16_t>(sum);
    }

    void RemoveHealth(GameState& state, uint16_t amount)
    {
        state.health = amount > state.health ? 0 : static_cast<uint16_t>(state.health - amount);
    }

    void AddToMaxHealth(GameState& state, uint16_t amount)
    {
        state.max_health = static_cast<uint16_t>(state.max_health + amount);
    }

    void GainLifeStock(GameState& state, const LifeStockGains& gains)
    {
        AddToMaxHealth(state, gains.max_health);
        AddHealth(state, gains.health);
    }

    void GainLifeStock(GameState& state)
    {
        GainLifeStock(state, {state.rules->life_stock_max_health_gain, state.rules->life_stock_health_gain});
    }

    void GiveItem(GameState& state, uint16_t item, std::optional<uint16_t> life_stock_sold_flag)
    {
        if (item == state.rules->life_stock_item)
        {
            GainLifeStock(state);
            if (life_stock_sold_flag)
            {
                state.flags.Set(*life_stock_sold_flag);
            }
            return;
        }
        state.inventory.Add(item);
    }

    void ClearRoomScratch(GameState& state)
    {
        state.flags.SetByte(state.rules->scratch_flag_byte, 0);
        // The engine's room-lifetime values start again (their declared initial values)
        state.transient.room_values.clear();
    }

    void OnRoomLoad(GameState& state, std::optional<uint16_t> visit_flag)
    {
        ClearRoomScratch(state);
        if (state.flags.IsSet(state.rules->duel_flag))
        {
            state.flags.Clear(state.rules->duel_flag);
            state.status = static_cast<uint8_t>(state.status & ~(1 << GameState::STATUS_NOHEAL));
            state.transient.menu_locked = false;
            state.health = state.transient.temp_health;
        }
        if (visit_flag)
        {
            state.rooms_visited.Set(*visit_flag);
        }
    }

    bool InitPlayerForRoomLook(GameState& state, uint16_t room)
    {
        const GameStateRules::PocketsRule& pockets = state.rules->pockets;
        GameState::Transient& transient = state.transient;
        // The word AnimCtrl:SpriteGraphic (move.w #n,(Player_AnimCtrl))
        const auto form = [&look = transient.look](uint16_t word) {
            look.anim_ctrl = static_cast<uint8_t>(word >> 8);
            look.graphic = static_cast<uint8_t>(word);
        };
        bool palette = false;
        if (state.flags.IsSet(pockets.flag))
        {
            if (std::find(pockets.revert_rooms.begin(), pockets.revert_rooms.end(), room) == pockets.revert_rooms.end())
            {
                form(pockets.form);
                transient.look.sprite_type = pockets.sprite_type;
            }
            else
            {
                form(pockets.revert_form);
                transient.look.anim_flags = pockets.revert_anim_flags;
                state.flags.Clear(pockets.flag);
                // andi.b #n,(g_LockPlayerActions)
                transient.pickup_locked = transient.pickup_locked && (pockets.revert_locks_and & GameState::LOCK_PICKUP) != 0;
                transient.attack_locked = transient.attack_locked && (pockets.revert_locks_and & GameState::LOCK_ATTACK) != 0;
                transient.menu_locked = transient.menu_locked && (pockets.revert_locks_and & GameState::LOCK_MENU) != 0;
                palette = true;
            }
        }
        // _resetEntity's move.w #0 over Dialogue and SpriteType
        transient.look.sprite_type = 0;
        return palette;
    }

    void CaptureLocation(GameState& state, uint16_t room, const EntityPosition& position)
    {
        state.location = {room, position};
    }

    uint16_t PlayerDefence(const GameState& state, const EquipmentRules& equipment)
    {
        return equipment.ArmourDefence(state.equipped[GameState::ARMOUR].value_or(0));
    }

    void Equip(GameState& state, const std::array<std::optional<uint16_t>, 4>& equipped)
    {
        // _reequipSlot: tst.b d0 (the sword's slot); cmp.b (a0),d1; beq _rsStore; clr.w (g_SwordChargeMeter)
        if (equipped[GameState::SWORD].value_or(0) != state.equipped[GameState::SWORD].value_or(0))
        {
            state.transient.sword_charge = 0;
        }
        state.equipped = equipped;
    }

    ItemHides LoadTimeItemHides(const GameState& state, const ItemHideRules& rules, uint16_t room,
                                const std::vector<std::optional<uint16_t>>& items, std::optional<uint16_t> lifestock_flag)
    {
        ItemHides hides;
        hides.parked_x.assign(items.size(), false);
        for (std::size_t i = 0; i < items.size(); ++i)
        {
            if (!items[i])
            {
                continue;
            }
            const uint16_t item = *items[i];
            if (item == rules.life_stock_item)
            {
                if (state.max_health >= rules.life_stock_max_health)
                {
                    hides.parked_x[i] = true;
                }
                else if (!lifestock_flag)
                {
                    hides.life_stock_without_flag = true;
                    // tst.w (DebugModeEnable).w; bmi.s _setBehaviour: the beeps unless negative
                    if (static_cast<int16_t>(state.rules->debug_mode_enable) >= 0)
                    {
                        ++hides.life_stock_alarms;
                    }
                }
                else
                {
                    hides.parked_x[i] = state.flags.IsSet(*lifestock_flag);
                }
                continue;
            }
            if (room == rules.item_limit_exempt_room)
            {
                continue;
            }
            const int remaining = state.inventory.Remaining(item);
            const auto placed = std::count(items.begin(), items.begin() + static_cast<std::ptrdiff_t>(i), items[i]);
            hides.parked_x[i] = !(remaining > placed);
        }
        return hides;
    }

    const RoomEntityFlags::FlagEntity* FirstLockedDoor(const RoomEntityFlags& room)
    {
        // FindNextRoomFlagMatch: the first entry for g_CurrentRoom, with carry
        return room.locked_doors.empty() ? nullptr : &room.locked_doors.front();
    }

    bool CheckUnlockDoor(const RoomEntityFlags& room, const FlagSet& flags)
    {
        // bcc.s _cudNotLocked; btst d0,(a1,d1.w); bne.s _cudNotLocked; ori #$01,ccr
        const RoomEntityFlags::FlagEntity* door = FirstLockedDoor(room);
        return door && !flags.IsSet(door->flag);
    }

    Lantern CheckIfRoomIsLit(std::optional<uint16_t> lantern_flag, const FlagSet& flags)
    {
        return !lantern_flag ? Lantern::NONE : flags.IsSet(*lantern_flag) ? Lantern::LIT : Lantern::UNLIT;
    }

    const RoomTileSwapFlags::Entry* FindLockedDoorTileSwap(const RoomTileSwapFlags& room, uint8_t id)
    {
        // _ldScan: move.b 3(a0),d0; andi.b #$78,d0; cmp.b d0,d2; bne.s _ldNext, the first match only
        for (const RoomTileSwapFlags::Entry& entry : room.locked_doors)
        {
            if (TileSwapFlagId(entry.trigger) == id)
            {
                return &entry;
            }
        }
        return nullptr;
    }

    unsigned DisplayedHearts(uint16_t health)
    {
        return health == 0 ? 0 : static_cast<uint16_t>(health + 0x100) >> 8;
    }

    unsigned SaturateDigits(unsigned value, unsigned digits)
    {
        uint64_t limit = 1;
        for (unsigned d = 0; d < digits && limit <= value; ++d)
        {
            limit *= 10;
        }
        return limit > value ? value : static_cast<unsigned>(limit - 1);
    }

    unsigned SwordChargeLevel(const GameState& state)
    {
        return state.transient.sword_charge >> 8;
    }

    double SwordChargeFraction(const GameState& state)
    {
        const unsigned full = state.rules->sword_charge_full >> 8;
        return full == 0 ? 0.0 : std::min(1.0, static_cast<double>(SwordChargeLevel(state)) / full);
    }
}
