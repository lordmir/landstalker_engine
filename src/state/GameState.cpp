#include "GameState.h"

#include <stdexcept>
#include <string>
#include <utility>

namespace
{
    const GameStateRules& Checked(const std::shared_ptr<const GameStateRules>& rules)
    {
        if (!rules)
        {
            throw std::invalid_argument("A game state needs its rules");
        }
        // The items its routines name are among its items (as AssetSource checks the archive's)
        if (rules->hud_item >= rules->inventory_items || rules->life_stock_item >= rules->inventory_items)
        {
            throw std::invalid_argument("A game state's HUD item and Life Stock must be among its " +
                                        std::to_string(rules->inventory_items) + " items");
        }
        return *rules;
    }
}

GameState::GameState(std::shared_ptr<const GameStateRules> rules, std::function<uint8_t(uint16_t item)> max_quantity)
    : rules(rules),
      flags(Checked(rules).flags),
      chests(rules->chests),
      rooms_visited(rules->rooms_visited),
      inventory(rules->inventory_items, std::move(max_quantity))
{
}

bool GameState::operator==(const GameState& other) const
{
    return *rules == *other.rules && flags == other.flags && chests == other.chests &&
           rooms_visited == other.rooms_visited && inventory == other.inventory && equipped == other.equipped &&
           gold == other.gold && health == other.health && max_health == other.max_health && status == other.status &&
           location == other.location && original_room == other.original_room && play_frames == other.play_frames && values == other.values &&
           transient == other.transient;
}
