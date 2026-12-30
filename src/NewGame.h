#ifndef _NEW_GAME_H_
#define _NEW_GAME_H_

// A new game's state from the assets, as the engine starts one (main) and its tests do

#include "AssetSource.h"
#include "state/GameRules.h"

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <vector>

// A new game (GameRules::NewGame, on the assets' NewGameRules) as it stands once the intro is over
// (GameRules::ApplyIntroEnd: the engine doesn't play the intro): the assets' sizes and rules, and
// each item's maximum count (its item type's EntityType::ItemProperties::max_quantity; 0 for an item
// with none, as the game's table has). Throws std::runtime_error saying why if the assets can't give
// one: their game state (AssetSource::GetGameStateError) or their entities (the item types) can't be
// read.
inline std::shared_ptr<GameState> MakeNewGame(const AssetSource& assets)
{
    if (!assets.GetGameStateError().empty())
    {
        throw std::runtime_error(assets.GetGameStateError());
    }
    if (!assets.GetEntitiesError().empty())
    {
        throw std::runtime_error("the items' maximum counts can't be read: " + assets.GetEntitiesError());
    }
    auto rules = std::make_shared<const GameStateRules>(assets.GetGameStateRules());
    const EntityTypes& types = assets.GetEntityTypes();
    const uint16_t first_item_type = assets.GetEntitySpawnRules().first_item_type;
    std::vector<uint8_t> maxima(rules->inventory_items, 0);
    for (std::size_t item = 0; item < maxima.size(); ++item)
    {
        const auto type = types.find(static_cast<uint16_t>(first_item_type + item));
        if (type != types.end() && type->second.item_properties)
        {
            maxima[item] = type->second.item_properties->max_quantity;
        }
    }
    const NewGameRules& new_game = assets.GetNewGameRules();
    auto state = std::make_shared<GameState>(
        GameRules::NewGame(std::move(rules), new_game, [maxima](uint16_t item) { return maxima.at(item); }));
    GameRules::ApplyIntroEnd(*state, new_game);
    return state;
}

#endif // _NEW_GAME_H_
