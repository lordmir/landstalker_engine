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
//       The Life Stock alarm (loadroomsprites.asm:147-158): no room beeps at the new game, as the
//       release's header (DebugModeEnable $FFFF) has it; in the debug mode (the word 0) each room
//       with a Life Stock without a sold flag beeps 30 times, as InitialiseSprites does. Those rooms,
//       Kazalt's shop (Room747) among them in every release, loaded as the game loads a room (a
//       doorway, RoomSession): no beep and the load as long as any; in the debug mode 30 beeps and a
//       load 30 ticks longer.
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
#include "RoomSession.h"
#include "state/GameRules.h"
#include "state/StateDebug.h"

#include <algorithm>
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
        v.state = {512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100, 0, 0xFFFF};
        // CheckPocketsTransform: FLAG_PLAYER_IS_POCKETS; $0141 and SPR_POCKETS; RoomsPocketsXformReversed's
        // $0276, $027E and $01C6; then the word 0, AnimFlags 0 and the locks & $F8
        v.state.pockets = {0x01C, 0x0141, 0x7A, {630, 638, 454}, 0x0000, 0x00, 0xF8};
        v.new_game.location = {139, {0x3E, 0x18, 8, 8, 0x90, Facing::NORTH_EAST}};
        v.new_game.health = 0x3FF;
        v.new_game.max_health = 0x3FF;
        v.new_game.controls_locked = true;
        v.new_game.flags_set = {0x13B};
        v.new_game.flag_bytes = {{0x3B, 0x03}};
        v.new_game.intro_end.cutscenes = {274, 275}; // CSA_0112, CSA_0113: the intro's end is read from their steps
        v.new_game.intro_end.consume_item = 29;
        v.new_game.intro_end.location = {148, {0x20, 0x26, 8, 8, 0x90, Facing::SOUTH_WEST}};
        v.new_game.intro_end.flags_cleared = {0x13B};
        // CSA_0112: ROOM_INTRO_5 (143) at $2119, sub $0808, facing SW; g_OriginalRoom the same;
        // FRIDAY_PERCH twice; the lock, $00FE
        v.new_game.intro_end.left = StateLocation{143, {0x21, 0x19, 8, 8, 0, Facing::SOUTH_WEST}};
        v.new_game.intro_end.original_room = 143;
        v.new_game.intro_end.friday_current = 0x21;
        v.new_game.intro_end.friday_next = 0x21;
        v.new_game.intro_end.playback_word = 0x00FE;
        v.hides = {62, 0x62FF, 421};
        v.life_stock_alarm_beeps = 30;     // move.w #29,d7; dbf
        v.life_stock_alarm_sound = 0x52;   // SND_SwordHit
        v.silent_while_flag = 0x13B;
        v.swaps = {{{0x23, 0x015, 0x24}, {0x13, 0x144, 0x12}}};
        return v;
    }

    // The Life Stock alarm's rooms (a Life Stock with no sold flag) loaded as the game loads a room,
    // through a doorway (a synthetic room's: a flat 9x9 room with a warp pad round its middle cell,
    // as state_session_test's), at the new game: with the archive's state rules (its header's
    // DebugModeEnable, $FFFF), the Life Stock stays and there is no beep (tst.w (DebugModeEnable).w;
    // bmi.s, loadroomsprites.asm:147-148); with the rules' word 0 (the game's debug mode), 30 beeps a
    // tick each from the load's first, the load 30 ticks longer, its music 30 ticks later. Kazalt's
    // shop (Room747) is one in every release.
    struct LoadTrace
    {
        int room_changed = -1;
        std::vector<int> beeps;
        std::vector<std::pair<int, uint8_t>> music;
        int ticks = 0;
        bool without_flag = false;
        int alarms = -1;
    };

    LoadTrace LoadThroughDoorway(const std::shared_ptr<const AssetSource>& assets, const RoomGraphics& target, const RoomWarp& into,
                                 std::shared_ptr<GameState> state)
    {
        RoomEntities::Data data;
        data.types = std::shared_ptr<const EntityTypes>(assets, &assets->GetEntityTypes());
        data.rules = std::shared_ptr<const EntitySpawnRules>(assets, &assets->GetEntitySpawnRules());
        data.behaviours = assets->GetBehaviours();
        auto sheets = std::make_shared<std::map<uint8_t, std::shared_ptr<const SpriteSheet>>>();
        data.sheets = [assets, sheets](uint8_t id) -> std::shared_ptr<const SpriteSheet> {
            auto& sheet = (*sheets)[id];
            if (!sheet)
            {
                sheet = std::make_shared<const SpriteSheet>(assets->GetSprite(id));
            }
            return sheet;
        };
        data.scripts = assets->GetScripts();
        data.log = [](const std::string&) {};
        // The doorway's room: any index but the target's, playing another track than the target's
        const uint16_t from = target.info.index == 0 ? 1 : 0;
        RoomGraphics doorway;
        doorway.info.index = doorway.info.original = from;
        for (const uint8_t track : assets->GetRoomMusic().tracks)
        {
            if (track != target.info.music)
            {
                doorway.info.music = track;
                break;
            }
        }
        doorway.map.heightmap_width = doorway.map.heightmap_height = 9;
        doorway.map.heightmap.assign(81, 8);
        doorway.map.heightmap[40] = 0;
        for (int x = 15; x <= 17; ++x)
        {
            for (int y = 15; y <= 17; ++y)
            {
                // A real doorway's arrival in the target
                RoomWarp warp = into;
                warp.x = x;
                warp.y = y;
                warp.width = warp.height = 1;
                doorway.warps.push_back(warp);
            }
        }
        RoomSession session([assets, target](uint16_t index) { return index == target.info.index ? target : assets->GetRoom(index); },
                            assets->GetPhysicsRules(), assets->GetInputPlaybackRules(), assets->GetRoomMusic(), data, std::move(state));
        session.Enter(doorway, EntityPosition{16, 16, 8, 8, 0, Facing::NORTH_EAST});
        Joypad pad;
        pad.right = true;
        for (int i = 0; i < 60 && !session.IsChangingRoom(); ++i)
        {
            session.OnTick(pad);
        }
        LoadTrace trace;
        if (!session.IsChangingRoom())
        {
            return trace;
        }
        for (int tick = 0; tick < 1000 && session.IsBusy(); ++tick)
        {
            session.OnTick({});
            const auto& events = session.GetEvents();
            if (events.room_changed)
            {
                trace.room_changed = tick;
                trace.without_flag = session.GetEntities().LifeStockWithoutFlag();
                trace.alarms = session.GetEntities().LifeStockAlarms();
            }
            if (events.music)
            {
                trace.music.emplace_back(tick, *events.music);
            }
            for (const uint8_t sound : events.sounds)
            {
                if (sound == assets->GetEntitySpawnRules().life_stock_alarm_sound)
                {
                    trace.beeps.push_back(tick);
                }
            }
            trace.ticks = tick + 1;
        }
        return trace;
    }

    void CheckAlarmRooms(const std::string& name, const std::shared_ptr<const AssetSource>& assets, const std::vector<RoomGraphics>& rooms,
                         const std::map<uint16_t, RoomWarp>& warps_into)
    {
        const bool kazalt_shop = std::any_of(rooms.begin(), rooms.end(), [](const RoomGraphics& room) { return room.info.name == "Room747"; });
        CHECK_MSG(kazalt_shop, name + "Room747 (Kazalt's shop) places a Life Stock with no sold flag");
        std::string names;
        for (const RoomGraphics& room : rooms)
        {
            const std::string what = name + room.info.name + " loaded through a doorway: ";
            const auto into = warps_into.find(room.info.index);
            if (into == warps_into.end())
            {
                CHECK_MSG(false, what + "no doorway leads to it");
                continue;
            }
            const auto state = MakeNewGame(*assets);
            CHECK_MSG(state->rules->debug_mode_enable == 0xFFFF, what + "the archive's DebugModeEnable is the release's ($FFFF)");
            const LoadTrace release = LoadThroughDoorway(assets, room, into->second, state);
            CHECK_MSG(release.room_changed >= 0 && release.without_flag && release.alarms == 0, what + "its Life Stock without a sold flag, no alarm");
            CHECK_MSG(release.beeps.empty(), what + std::to_string(release.beeps.size()) + " beeps, as the game: none");
            CHECK_MSG(release.music.empty() || release.music.front().first == release.room_changed, what + "its music as it loads");
            // The debug mode's
            const auto debug_state = MakeNewGame(*assets);
            GameStateRules rules = *debug_state->rules;
            rules.debug_mode_enable = 0;
            debug_state->rules = std::make_shared<const GameStateRules>(rules);
            const LoadTrace debug = LoadThroughDoorway(assets, room, into->second, debug_state);
            // (The spawn rules' beeps: the ROM's, 30 in every release, checked in Release)
            const int beeps = assets->GetEntitySpawnRules().life_stock_alarm_beeps;
            std::vector<int> expected;
            for (int i = 0; i < beeps; ++i)
            {
                expected.push_back(debug.room_changed + i);
            }
            std::vector<std::pair<int, uint8_t>> later = release.music;
            for (auto& [tick, track] : later)
            {
                tick += beeps;
            }
            CHECK_MSG(debug.room_changed == release.room_changed && debug.alarms == 1 && debug.beeps == expected &&
                          debug.ticks == release.ticks + beeps && debug.music == later,
                      what + "in the debug mode (DebugModeEnable 0), the alarm's beeps and the load that many ticks longer");
            names += (names.empty() ? "" : ", ") + room.info.name + " (" + std::to_string(release.beeps.size()) + " beeps; " +
                     std::to_string(debug.beeps.size()) + " in the debug mode)";
        }
        std::printf("%sLife Stocks without a sold flag, loaded as the game loads them: %s\n", name.c_str(), names.c_str());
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
        CHECK_MSG(values.life_stock_alarm_beeps == expected.life_stock_alarm_beeps &&
                      values.life_stock_alarm_sound == expected.life_stock_alarm_sound,
                  name + "the Life Stock alarm (30 beeps of SND_SwordHit)");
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
            CHECK_MSG(spawn.life_stock_alarm_beeps == values.life_stock_alarm_beeps &&
                          spawn.life_stock_alarm_sound == values.life_stock_alarm_sound,
                      name + "the assets' Life Stock alarm is the ROM's");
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
        // CSA_0112's g_OriginalRoom (ROOM_INTRO_5) and Friday (FRIDAY_PERCH, twice)
        CHECK_MSG(state.original_room == 143 && state.transient.friday.current == 0x21 && state.transient.friday.next == 0x21,
                  name + "g_OriginalRoom and Friday after the intro");
        CHECK_MSG(state.gold == 0 && (state.equipped == std::array<std::optional<uint16_t>, 4>{}), name + "nothing else");

        // T12
        // The game's item checks on a room (loadroomsprites.asm:135-190), each entity as its slot
        // holds it: an item by its type, anything else by its type's graphic (contents 0)
        const auto oracle_hides = [&](const GameState& at, const RoomGraphics& room, int* beeps = nullptr)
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
            const int played = asm_model::InitialiseSpriteItems(ram, {room.info.index, room.info.lifestock_flag,
                                                                      at.rules->debug_mode_enable}, table);
            if (beeps)
            {
                *beeps = played;
            }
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
        // The same new game in the game's debug mode (the header's DebugModeEnable 0, not a
        // release's): the Life Stock alarm's rooms
        GameState debug_mode = state;
        {
            GameStateRules rules = *state.rules;
            rules.debug_mode_enable = 0;
            debug_mode.rules = std::make_shared<const GameStateRules>(rules);
        }
        std::vector<RoomGraphics> alarm_rooms;
        std::map<uint16_t, RoomWarp> warps_into; // A doorway into each room, the first in room order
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
            for (const RoomWarp& warp : room.warps)
            {
                warps_into.emplace(warp.target, warp);
            }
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
            // The Life Stock alarm: never at the release's header's word; in the debug mode, the
            // game's beeps for each Life Stock without a sold flag
            int beeps = -1;
            oracle_hides(state, room, &beeps);
            CHECK_MSG(hides.life_stock_alarms == 0 && beeps == 0, name + "room " + std::to_string(index) + ": no Life Stock alarm");
            const auto debug_hides =
                GameRules::LoadTimeItemHides(debug_mode, values.hides, room.info.index, items, room.info.lifestock_flag);
            oracle_hides(debug_mode, room, &beeps);
            CHECK_MSG(debug_hides.parked_x == hides.parked_x && debug_hides.life_stock_alarms * 30 == beeps &&
                          debug_hides.life_stock_alarms == (hides.life_stock_without_flag ? 1 : 0),
                      name + "room " + std::to_string(index) + ": the Life Stock alarm in the debug mode");
            if (hides.life_stock_without_flag)
            {
                alarm_rooms.push_back(room);
            }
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
        CheckAlarmRooms(name, assets, alarm_rooms, warps_into);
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
        // A name it doesn't know would leave its archive unread, and the ROM checked instead
        if (std::find(RELEASES.begin(), RELEASES.end(), arg.substr(0, equals)) == RELEASES.end())
        {
            std::printf("Not a release (us, eur, de, fr, jp or beta): %s\n", arg.c_str());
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
