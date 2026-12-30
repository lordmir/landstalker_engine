#include "Inventory.h"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

Inventory::Inventory(std::size_t items, std::function<uint8_t(uint16_t item)> max_quantity)
    : stored(items, 0), max_quantity(std::move(max_quantity))
{
    if (!this->max_quantity)
    {
        throw std::invalid_argument("An inventory needs its items' maximum counts");
    }
}

std::size_t Inventory::Index(uint16_t item) const
{
    if (item >= stored.size())
    {
        throw std::out_of_range("Item " + std::to_string(item) + " is past the " + std::to_string(stored.size()) +
                                " items the inventory holds");
    }
    return item;
}

int Inventory::Quantity(uint16_t item) const
{
    return static_cast<int>(stored[Index(item)]) - 1;
}

uint8_t Inventory::MaxQuantity(uint16_t item) const
{
    return max_quantity(static_cast<uint16_t>(Index(item)));
}

void Inventory::SetQuantity(uint16_t item, int count)
{
    if (count < NEVER_CARRIED)
    {
        throw std::invalid_argument("Item " + std::to_string(item) + " can't be carried " + std::to_string(count) + " times");
    }
    // cmp.w d1,d2; ble.s _sqStore; move.w d1,d2: the count, or the maximum if it is less
    const int clamped = std::min(count, static_cast<int>(MaxQuantity(item)));
    stored[Index(item)] = static_cast<uint8_t>(clamped + 1);
}

void Inventory::Add(uint16_t item)
{
    // _giNormal: tst.w d1; bge.s _giAdd; clr.w d1; then addq.w #1
    SetQuantity(item, std::max(Quantity(item), 0) + 1);
}

bool Inventory::Consume(uint16_t item)
{
    // tst.w d1; bge.s; clr.w d1; then ble.s _cciStore (none: stored as 0); subq.w #1
    const int count = std::max(Quantity(item), 0);
    SetQuantity(item, count > 0 ? count - 1 : count);
    return count > 0;
}

int Inventory::Remaining(uint16_t item) const
{
    return static_cast<int>(MaxQuantity(item)) - std::max(Quantity(item), 0);
}

uint8_t Inventory::Stored(uint16_t item) const
{
    return stored[Index(item)];
}
