// state_data_test: the game state on each release's own data.
//
//   T8  The values the state's rules hold, read from each release's ROM on their own (RomOracle.h,
//       the routines' bytes checked), are the brief's (sections 2.1, 2.2, 2.4, 2.5: the same in every
//       release); and NewGame then ApplyIntroEnd with them, and the release's items' maxima, start
//       as the game does: flag $13B set then cleared, flag byte $3B = 3, the Statue of Jypta
//       carried with none, room 148 at $20, $26 (sub-cell 8, 8), z $90, facing south-west.
//   T12 Every room of the release, loaded at that new game: no item and no Life Stock hidden as the
//       room loads (InitialiseSprites' rules, GameRules::LoadTimeItemHides). And with every item
//       (the debug menu's all items: StateDebug::GiveAllItems), first with the Life Stocks' sold
//       flags clear, then set: the items hidden are InitialiseSprites' own (AsmModel.h, on the
//       room's entities with their types' graphics), some of them in every release.
//   And the assets' own values (AssetSource: an archive's state/ files and keys, or liblandstalker's
//   read of a ROM) are those the ROM's bytes give, and the engine's new game (MakeNewGame) is T8's.
//
//   state_data_test DISASSEMBLY_DIR [RELEASE=ASSETS ...]
//
// DISASSEMBLY_DIR holds landstalker_<release>.bin for us, eur, de, fr, jp and beta. Each release's
// rooms and items come from ASSETS (an assets archive or a ROM) when given, else from its ROM.
// Nothing is written. Exits 1 if a check fails.

#include "../collision/Check.h"
#include "AsmModel.h"
#include "RomOracle.h"

#include "AssetSource.h"
#include "NewGame.h"
#include "state/GameRules.h"
#include "state/StateDebug.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace
{
    const std::vector<std::string> RELEASES = {"us", "eur", "de", "fr", "jp", "beta"};

    // The brief's section 2, the same in every release
    rom_oracle::Values Expected()
    {
        rom_oracle::Values v;
        v.state = {512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100, 0};
        v.new_game.location = {139, {0x3E, 0x18, 8, 8, 0x90, Facing::NORTH_EAST}};
        v.new_game.health = 0x3FF;
        v.new_game.max_health = 0x3FF;
        v.new_game.flags_set = {0x13B};
        v.new_game.flag_bytes = {{0x3B, 0x03}};
        v.new_game.intro_end.consume_item = 29;
        v.new_game.intro_end.location = {148, {0x20, 0x26, 8, 8, 0x90, Facing::SOUTH_WEST}};
        v.new_game.intro_end.flags_cleared = {0x13B};
        v.hides = {62, 0x62FF, 421};
        v.silent_while_flag = 0x13B;
        v.swaps = {{{0x23, 0x015, 0x24}, {0x13, 0x144, 0x12}}};
        return v;
    }

    void Release(const std::string& release, const std::filesystem::path& rom_path, const std::filesystem::path& assets_path)
    {
        const std::string name = release + ": ";
        rom_oracle::Values values;
        try
        {
            values = rom_oracle::Reader(rom_path.string()).Read(release);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, name + e.what());
            return;
        }
        const rom_oracle::Values expected = Expected();
        CHECK_MSG(values.state == expected.state, name + "the state's rules");
        CHECK_MSG(values.new_game == expected.new_game, name + "the new game");
        CHECK_MSG(values.hides.life_stock_item == expected.hides.life_stock_item &&
                      values.hides.life_stock_max_health == expected.hides.life_stock_max_health &&
                      values.hides.item_limit_exempt_room == expected.hides.item_limit_exempt_room,
                  name + "the spawn rules' Life Stock and exempt room");
        CHECK_MSG(values.silent_while_flag == expected.silent_while_flag && values.swaps == expected.swaps,
                  name + "the room music's flags");

        std::shared_ptr<const AssetSource> assets;
        try
        {
            assets = OpenAssetSource(assets_path);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, name + "can't open " + assets_path.string() + ": " + e.what());
            return;
        }
        // The assets' values, as the engine reads them: the ROM's
        CHECK_MSG(assets->GetGameStateError().empty(), name + "the assets' game state: " + assets->GetGameStateError());
        if (assets->GetGameStateError().empty())
        {
            CHECK_MSG(assets->GetGameStateRules() == values.state, name + "the assets' state rules are the ROM's");
            CHECK_MSG(assets->GetNewGameRules() == values.new_game, name + "the assets' new game is the ROM's");
            const EntitySpawnRules& spawn = assets->GetEntitySpawnRules();
            CHECK_MSG(spawn.life_stock_item == values.hides.life_stock_item &&
                          spawn.life_stock_max_health == values.hides.life_stock_max_health &&
                          spawn.item_limit_exempt_room == values.hides.item_limit_exempt_room,
                      name + "the assets' spawn rules' Life Stock and exempt room are the ROM's");
            const RoomMusic& music = assets->GetRoomMusic();
            CHECK_MSG(music.silent_while_flag == values.silent_while_flag && music.swaps == values.swaps,
                      name + "the assets' room music flags are the ROM's");
            const auto made = MakeNewGame(*assets);
            CHECK_MSG(!made->flags.IsSet(0x13B) && (made->flags.SetIds() == std::vector<uint16_t>{472, 473}) &&
                          made->inventory.Quantity(29) == 0 && made->location == values.new_game.intro_end.location &&
                          made->health == 0x3FF && made->max_health == 0x3FF,
                      name + "the engine's new game");
        }
        const EntityTypes& types = assets->GetEntityTypes();
        const uint16_t first_item = assets->GetEntitySpawnRules().first_item_type;
        const auto max_quantity = [types, first_item](uint16_t item) -> uint8_t
        {
            const auto found = types.find(static_cast<uint16_t>(first_item + item));
            return found != types.end() && found->second.item_properties
                       ? static_cast<uint8_t>(found->second.item_properties->max_quantity)
                       : 0;
        };

        // T8
        const auto rules = std::make_shared<const GameStateRules>(values.state);
        GameState state = GameRules::NewGame(rules, values.new_game, max_quantity);
        CHECK_MSG(state.flags.IsSet(0x13B) && state.flags.Byte(0x3B) == 0x03, name + "the new game's flags");
        CHECK_MSG(state.health == 0x3FF && state.max_health == 0x3FF && state.location.room == 139, name + "the new game");
        GameRules::ApplyIntroEnd(state, values.new_game);
        CHECK_MSG(!state.flags.IsSet(0x13B) && state.flags.Byte(0x3B) == 0x03 &&
                      (state.flags.SetIds() == std::vector<uint16_t>{472, 473}),
                  name + "the flags after the intro");
        CHECK_MSG(state.inventory.Quantity(29) == 0, name + "the Statue of Jypta after the intro");
        int carried = 0;
        for (uint16_t item = 0; item < state.inventory.Count(); ++item)
        {
            carried += state.inventory.HasCarried(item) ? 1 : 0;
        }
        CHECK_MSG(carried == 1, name + "one item carried after the intro");
        const EntityPosition& at = state.location.position;
        CHECK_MSG(state.location.room == 148 && at.x == 0x20 && at.y == 0x26 && at.sub_x == 8 && at.sub_y == 8 &&
                      at.z == 0x90 && at.facing == Facing::SOUTH_WEST,
                  name + "the place after the intro");
        CHECK_MSG(state.gold == 0 && (state.equipped == std::array<std::optional<uint16_t>, 4>{}), name + "nothing else");

        // T12
        // The game's item checks on a room (loadroomsprites.asm:135-190), each entity as its slot
        // holds it: an item by its type, anything else by its type's graphic (contents 0)
        const auto oracle_hides = [&](const GameState& at, const RoomGraphics& room)
        {
            asm_model::Ram ram;
            for (uint16_t item = 0; item < at.inventory.Count() && item < ram.item_properties.size(); ++item)
            {
                ram.item_properties[item] = at.inventory.MaxQuantity(item);
                asm_model::UpdateItemQtyInInventory(ram, item, at.inventory.Stored(item));
            }
            for (std::size_t byte = 0; byte < ram.flags.size() && byte < at.flags.ByteCount(); ++byte)
            {
                ram.flags[byte] = at.flags.Byte(byte);
            }
            ram.max_health = at.max_health;
            std::vector<asm_model::Sprite> table;
            for (const RoomEntity& entity : room.entities)
            {
                asm_model::Sprite sprite;
                sprite.type = static_cast<uint8_t>(entity.type);
                const auto type = types.find(entity.type);
                sprite.graphic = type != types.end() ? type->second.sprite : 0;
                table.push_back(sprite);
            }
            asm_model::InitialiseSpriteItems(ram, {room.info.index, room.info.lifestock_flag}, table);
            std::vector<bool> hidden;
            for (const auto& sprite : table)
            {
                hidden.push_back(sprite.x == 0x7F);
            }
            return hidden;
        };
        GameState all_items = state;
        StateDebug::GiveAllItems(all_items);
        GameState all_sold = all_items;
        int rooms = 0, placed = 0, life_stocks = 0, without_flag = 0, hidden_all = 0, hidden_sold = 0;
        for (std::size_t index = 0; index < assets->GetRoomCount(); ++index)
        {
            RoomGraphics room;
            try
            {
                room = assets->GetRoom(static_cast<uint16_t>(index));
            }
            catch (const std::exception& e)
            {
                CHECK_MSG(false, name + "room " + std::to_string(index) + ": " + e.what());
                continue;
            }
            ++rooms;
            std::vector<std::optional<uint16_t>> items;
            for (const RoomEntity& entity : room.entities)
            {
                items.push_back(entity.type >= first_item ? std::optional<uint16_t>(static_cast<uint16_t>(entity.type - first_item))
                                                          : std::nullopt);
                placed += entity.type >= first_item ? 1 : 0;
                life_stocks += entity.type == first_item + values.hides.life_stock_item ? 1 : 0;
            }
            const auto hides = GameRules::LoadTimeItemHides(state, values.hides, room.info.index, items, room.info.lifestock_flag);
            without_flag += hides.life_stock_without_flag ? 1 : 0;
            for (std::size_t i = 0; i < hides.parked_x.size(); ++i)
            {
                CHECK_MSG(!hides.parked_x[i], name + "room " + std::to_string(index) + "'s entity " + std::to_string(i) +
                                                  " is hidden at a new game");
            }
            CHECK_MSG(hides.parked_x == oracle_hides(state, room), name + "room " + std::to_string(index) + ": the game's hides at a new game");
            // Every item carried, the Life Stocks' sold flags clear, then this room's set
            const auto all = GameRules::LoadTimeItemHides(all_items, values.hides, room.info.index, items, room.info.lifestock_flag);
            CHECK_MSG(all.parked_x == oracle_hides(all_items, room), name + "room " + std::to_string(index) + ": the game's hides with every item");
            if (room.info.lifestock_flag)
            {
                all_sold.flags.Set(*room.info.lifestock_flag);
            }
            const auto sold = GameRules::LoadTimeItemHides(all_sold, values.hides, room.info.index, items, room.info.lifestock_flag);
            CHECK_MSG(sold.parked_x == oracle_hides(all_sold, room),
                      name + "room " + std::to_string(index) + ": the game's hides with every item, its Life Stock sold");
            for (std::size_t i = 0; i < all.parked_x.size(); ++i)
            {
                hidden_all += all.parked_x[i] ? 1 : 0;
                hidden_sold += sold.parked_x[i] ? 1 : 0;
            }
        }
        CHECK_MSG(rooms > 0, name + "no rooms");
        CHECK_MSG(hidden_all > 0 && hidden_sold > hidden_all, name + "every item hides some, and the Life Stocks sold more");
        std::printf("%s%d rooms, %d items placed (%d Life Stocks; in %d rooms without a sold flag in RoomInfo); with every item "
                    "%d hidden, %d with the Life Stocks sold\n",
                    name.c_str(), rooms, placed, life_stocks, without_flag, hidden_all, hidden_sold);
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::printf("Usage: state_data_test DISASSEMBLY_DIR [RELEASE=ASSETS ...]\n");
        return 2;
    }
    const std::filesystem::path disassembly = argv[1];
    std::map<std::string, std::filesystem::path> assets;
    for (int i = 2; i < argc; ++i)
    {
        const std::string arg = argv[i];
        const auto equals = arg.find('=');
        if (equals == std::string::npos)
        {
            std::printf("Not RELEASE=ASSETS: %s\n", arg.c_str());
            return 2;
        }
        assets[arg.substr(0, equals)] = arg.substr(equals + 1);
    }
    for (const std::string& release : RELEASES)
    {
        const auto rom = disassembly / ("landstalker_" + release + ".bin");
        const auto found = assets.find(release);
        Release(release, rom, found != assets.end() ? found->second : rom);
    }
    std::printf("state_data_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
