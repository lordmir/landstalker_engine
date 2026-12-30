#ifndef _INVENTORY_H_
#define _INVENTORY_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

// The items the player carries, as the game keeps them (g_Inventory, scriptfuncs_items.asm): a count
// for each item id, stored as count + 1 so that 0 means never carried. An item carried once and
// used up is carried with 0, which the menu shows greyed. Counts are clamped to the item's maximum
// (its ItemProperties max_quantity).
//
// The game packs the stored values in nibbles, two items to a byte (an even id in the low nibble, an
// odd id in the high), and sizes the inventory with GetItemInventoryQty's andi.w #$3F. Here each item
// has a byte of its own, and the number of items is the archive's: no item's maximum (0-15) can
// overflow it. The one difference is an item whose maximum is 15: the game's nibble would wrap
// count 15 (16) to "never carried"; here it holds 15. No release has such an item.
class Inventory
{
public:
    // Quantity() of an item never carried (the stored 0): as MenuState::NEVER_CARRIED
    static constexpr int NEVER_CARRIED = -1;

    // items: how many item ids there are (0 to items - 1); max_quantity: each item's maximum count
    Inventory(std::size_t items, std::function<uint8_t(uint16_t item)> max_quantity);

    std::size_t Count() const { return stored.size(); }
    // Each throws std::out_of_range for an item at or past Count()

    // The count carried, or NEVER_CARRIED (GetItemQtyAndMaxQty's d1: the stored value less 1)
    int Quantity(uint16_t item) const;
    // Carried at some time, perhaps with none left (the game's "ever carried": CheckBell's and the
    // equip screen's bmi on the count)
    bool HasCarried(uint16_t item) const { return Quantity(item) >= 0; }
    // At least one carried (CheckIfItemIsOwned)
    bool Owns(uint16_t item) const { return Quantity(item) >= 1; }
    uint8_t MaxQuantity(uint16_t item) const;

    // SetItemQuantity: count (NEVER_CARRIED or more, else std::invalid_argument), clamped to the
    // item's maximum
    void SetQuantity(uint16_t item, int count);
    // GetItem, but for the Life Stock (GameRules::GiveItem): one more, from 0 if never carried,
    // clamped to the maximum
    void Add(uint16_t item);
    // CheckAndConsumeItem: one fewer if any are carried (true). With none it takes nothing (false),
    // but still stores the count, so an item never carried becomes carried with 0.
    bool Consume(uint16_t item);
    // GetRemainingItemAllowedCount: how many more can be carried (the maximum less the count, a
    // never-carried item counting 0)
    int Remaining(uint16_t item) const;
    // The value the game would store: Quantity + 1 (0 never carried)
    uint8_t Stored(uint16_t item) const;

    // The stored values (the maxima aren't compared)
    bool operator==(const Inventory& other) const { return stored == other.stored; }

private:
    std::size_t Index(uint16_t item) const;

    std::vector<uint8_t> stored;
    std::function<uint8_t(uint16_t)> max_quantity;
};

#endif // _INVENTORY_H_
