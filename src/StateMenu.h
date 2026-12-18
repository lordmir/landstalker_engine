#ifndef _STATE_MENU_H_
#define _STATE_MENU_H_

// The inventory menu (InventoryModel) on the game state: what it opens with, and what it leaves

#include "InventoryModel.h"
#include "state/GameRules.h"

#include <cstdint>
#include <utility>

// The menu's view of the state, read as the menu runs: the state must outlive the menu's use of it
// (it is opened and closed within main's frame loop, which owns the state)
inline MenuState MenuStateFrom(const GameState& state)
{
    MenuState menu;
    menu.quantity = [&state](uint16_t item) { return state.inventory.Quantity(item); };
    menu.equipped = state.equipped;
    return menu;
}

// The equipment the menu leaves, into the state (GameRules::Equip: a new sword empties its charge).
// The item it used (result.used_item) is the caller's.
inline void ApplyMenuResult(GameState& state, const MenuResult& result)
{
    GameRules::Equip(state, result.equipped);
}

// The sword and armour whose colours the player wears (AssetSource::GetPlayerPalette's arguments):
// item 0 for none, as the game holds an empty slot
inline std::pair<uint16_t, uint16_t> PlayerPaletteItems(const GameState& state)
{
    return {state.equipped[GameState::SWORD].value_or(0), state.equipped[GameState::ARMOUR].value_or(0)};
}

#endif // _STATE_MENU_H_
