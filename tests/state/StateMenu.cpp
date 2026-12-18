// state_menu_test (T13): the inventory menu (InventoryModel) opened on the game state and its result
// written back (src/StateMenu.h): the items and equipment it shows are the state's, a new sword
// empties the sword's charge as the menu's _reequipSlot does (inventorymenu.asm:105-120), and the
// player's colours follow the sword and armour worn. Needs no ROM or archive.

#include "../collision/Check.h"

#include "StateMenu.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>

namespace
{
    GameState MakeState()
    {
        GameStateRules rules;
        rules.flags = 512;
        rules.inventory_items = 64;
        rules.chests = 512;
        rules.rooms_visited = 800;
        rules.sword_charge_full = 0x3200;
        return GameState(std::make_shared<const GameStateRules>(rules), [](uint16_t item) -> uint8_t { return item == 0 ? 9 : 1; });
    }

    InventoryModel::Tables MakeTables()
    {
        InventoryModel::Tables tables;
        tables.use_order = {0, 29, 30, 5};
        // Swords 1-4, armour 9-12, boots 13-16, rings 17-20, each row's "nothing" last
        tables.equip_layout = {1,  2,  3,  4,  0x80, 9,  10, 11, 12, 0x80,
                               13, 14, 15, 16, 0x80, 17, 18, 19, 20, 0x80};
        return tables;
    }
}

int main()
{
    GameState state = MakeState();
    state.inventory.SetQuantity(0, 3);
    state.inventory.SetQuantity(29, 0); // Carried, used up
    state.inventory.SetQuantity(1, 1);
    state.inventory.SetQuantity(2, 1);
    state.inventory.SetQuantity(9, 1);
    state.equipped = {uint16_t{1}, uint16_t{9}, std::nullopt, std::nullopt};
    state.transient.sword_charge = 0x3200;

    // What the menu opens with
    const MenuState menu_state = MenuStateFrom(state);
    CHECK_EQ(menu_state.quantity(0), 3);
    CHECK_EQ(menu_state.quantity(29), 0);
    CHECK_EQ(menu_state.quantity(30), MenuState::NEVER_CARRIED);
    CHECK((menu_state.equipped == state.equipped));
    // It reads the state as it is, not a copy
    state.inventory.SetQuantity(30, 1);
    CHECK_EQ(menu_state.quantity(30), 1);
    state.inventory.SetQuantity(30, MenuState::NEVER_CARRIED);

    InventoryModel model(MakeTables());
    model.Open(menu_state);
    const auto& items = model.GetUseItems();
    CHECK_EQ(items.size(), 2u); // EkeEke and the used-up statue: the others never carried
    CHECK(items.size() == 2 && items[0].id == 0 && items[0].quantity == 3 && items[1].id == 29 && items[1].quantity == 0);
    CHECK_EQ(model.GetEquippedColumn(0), 0); // Sword 1
    CHECK_EQ(model.GetEquippedColumn(1), 0); // Armour 9
    CHECK_EQ(model.GetEquippedColumn(2), 4); // Nothing
    CHECK(model.IsEquipCellAvailable(1) && !model.IsEquipCellAvailable(2)); // Sword 2 carried, 3 not

    // The same sword: the charge stays
    MenuResult same;
    same.equipped = state.equipped;
    ApplyMenuResult(state, same);
    CHECK_EQ(state.transient.sword_charge, 0x3200);

    // A new sword: written, and the charge emptied
    MenuResult result;
    result.equipped = {uint16_t{2}, uint16_t{9}, std::nullopt, std::nullopt};
    ApplyMenuResult(state, result);
    CHECK((state.equipped == result.equipped));
    CHECK_EQ(state.transient.sword_charge, 0);
    CHECK((PlayerPaletteItems(state) == std::pair<uint16_t, uint16_t>{2, 9}));

    // Armour off: the palette's item 0; the sword's charge untouched
    state.transient.sword_charge = 0x100;
    result.equipped = {uint16_t{2}, std::nullopt, std::nullopt, std::nullopt};
    ApplyMenuResult(state, result);
    CHECK_EQ(state.transient.sword_charge, 0x100);
    CHECK((PlayerPaletteItems(state) == std::pair<uint16_t, uint16_t>{2, 0}));
    // Sword off: a change
    result.equipped = {std::nullopt, std::nullopt, std::nullopt, std::nullopt};
    ApplyMenuResult(state, result);
    CHECK_EQ(state.transient.sword_charge, 0);
    CHECK((PlayerPaletteItems(state) == std::pair<uint16_t, uint16_t>{0, 0}));

    std::printf("state_menu_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
