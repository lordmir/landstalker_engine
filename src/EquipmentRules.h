#ifndef _EQUIPMENT_RULES_H_
#define _EQUIPMENT_RULES_H_

#include <cstdint>
#include <map>
#include <vector>

// What the sword and armour the player wears do, which the game keeps in its code: from
// entities/equipment.yaml (liblandstalker's SpriteData::GetEquipmentRulesYaml), read per release.
// Items are item ids (an entity type less the spawn rules' first_item_type); nothing worn is item 0,
// as the game holds an empty slot (g_EquippedSword, g_EquippedArmour).
struct EquipmentRules
{
    // The damage the player takes is multiplied by this / 256 (UpdatePlayerDefence and its table,
    // ArmourDefence, inventorymenu.asm): the armour's own value, or default_armour_defence for any
    // armour armour_defence doesn't list (nothing worn included)
    uint16_t default_armour_defence = 0;
    std::map<uint16_t, uint16_t> armour_defence; // Armour item -> value
    uint16_t ArmourDefence(uint16_t armour) const
    {
        const auto found = armour_defence.find(armour);
        return found != armour_defence.end() ? found->second : default_armour_defence;
    }

    // The player's colours for the sword and the armour worn (UpdateEquipPal,
    // equipmentpaletteswap.asm): the first entry of the list holding the item selects that colour
    // pair, SwordPalSwaps_<entry> (colours 13-14) or ArmourPalSwaps_<entry> (11-12). Each list
    // holds item 0, for nothing worn.
    std::vector<uint16_t> sword_palette_items;
    std::vector<uint16_t> armour_palette_items;
};

#endif // _EQUIPMENT_RULES_H_
