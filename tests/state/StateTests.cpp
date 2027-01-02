// state_tests: the game state library (src/state) against the game's routines transliterated from
// the disassembly (AsmModel.h), on hand-made states and random ones. Needs no ROM or archive: the
// rules are the values the brief's section 2 gives for every release (checked against each ROM by
// state_data_test).
//
//   T1  FlagSet's bit order is the game's (LoadRoomMusic's and LoadGame's btst/bset operands)
//   T2  FlagSet's size is fixed: ids past it throw; equality
//   T3  Inventory: SetItemQuantity, GetItem, CheckAndConsumeItem, GetRemainingItemAllowedCount
//   T4  AddGold, RemoveGold
//   T5  AddHealth, RemoveHealth, AddToMaxHealth
//   T6  GetItem's Life Stock and the chest's
//   T7  The HUD's numbers: hearts, digits, the sword's meter
//   T9  LoadRoom_0's bookkeeping (CheckTempHealthRestore, SetRoomVisited)
//   T10 LoadRoomMusic's choice
//   T11 InitialiseSprites' item hides
//   T14 UpdatePlayerDefence; _reequipSlot's sword charge
//   T15 DumpState
//   T16 The locked doors' tables: FindNextRoomFlagMatch, CheckUnlockDoor, UnlockDoorTileSwap's scan
//   and NewGame + ApplyIntroEnd with the brief's values, and the debug keys' helpers.

#include "../collision/Check.h"
#include "AsmModel.h"

#include "RoomMusic.h"
#include "state/GameRules.h"
#include "state/StateDebug.h"
#include "state/StateDump.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    // The brief's 2.1, the same in every release
    std::shared_ptr<const GameStateRules> Rules()
    {
        GameStateRules rules;
        rules.flags = 512;
        rules.inventory_items = 64;
        rules.chests = 512;
        rules.rooms_visited = 800;
        rules.scratch_flag_byte = 0x01;
        rules.duel_flag = 0x02F;
        rules.gold_limit = 0xFFFF;
        rules.sword_charge_full = 0x3200;
        rules.life_stock_item = 62;
        rules.life_stock_max_health_gain = 0x100;
        rules.life_stock_health_gain = 0x100;
        rules.debug_mode_enable = 0xFFFF; // The ROM header's DebugModeEnable
        return std::make_shared<const GameStateRules>(rules);
    }

    // The US items' maxima (entities/entities.yaml): 9 for EkeEke and the other stackables, 2 for
    // item 47, 0 for item 52, 1 for the rest; none for item 63
    std::array<uint8_t, 64> UsMaxima()
    {
        std::array<uint8_t, 64> maxima{};
        maxima.fill(1);
        for (const int item : {0, 18, 19, 20, 21, 22, 28, 45, 46, 50})
        {
            maxima[static_cast<std::size_t>(item)] = 9;
        }
        maxima[47] = 2;
        maxima[52] = 0;
        maxima[63] = 0;
        return maxima;
    }

    std::function<uint8_t(uint16_t)> MaxOf(std::shared_ptr<std::array<uint8_t, 64>> maxima)
    {
        return [maxima](uint16_t item) { return maxima->at(item); };
    }

    GameState BlankState(const std::array<uint8_t, 64>& maxima = UsMaxima())
    {
        return GameState(Rules(), MaxOf(std::make_shared<std::array<uint8_t, 64>>(maxima)));
    }

    // The model's RAM with the items' properties (a random use verb in the high nibble, which the
    // max quantity's andi drops)
    asm_model::Ram RamFor(const std::array<uint8_t, 64>& maxima, std::mt19937& random)
    {
        asm_model::Ram ram;
        for (std::size_t i = 0; i < maxima.size(); ++i)
        {
            ram.item_properties[i] = static_cast<uint8_t>((random() & 0xF0) | maxima[i]);
        }
        return ram;
    }

    void SameInventory(const GameState& state, const asm_model::Ram& ram, const char* what)
    {
        for (uint16_t item = 0; item < 64; ++item)
        {
            const bool same = state.inventory.Stored(item) == asm_model::GetItemInventoryQty(ram, item) &&
                              state.inventory.Quantity(item) == asm_model::GetItemQty(ram, item) &&
                              state.inventory.Remaining(item) == asm_model::GetRemainingItemAllowedCount(ram, item);
            CHECK_MSG(same, std::string(what) + ": item " + std::to_string(item));
        }
    }

    template <class F> bool Throws(F&& f)
    {
        try
        {
            f();
        }
        catch (const std::out_of_range&)
        {
            return true;
        }
        catch (const std::invalid_argument&)
        {
            return true;
        }
        return false;
    }

    // T1
    void FlagBitOrder()
    {
        FlagSet flags(512);
        flags.Set(0x13B); // LoadGame: 08f9 0003 00ff1027, bset #3,($FF1027)
        CHECK_EQ(flags.Byte(0x27), 0x08);
        flags.Set(0x15);  // LoadRoomMusic: btst #5,($FF1002)
        CHECK_EQ(flags.Byte(0x02), 0x20);
        flags.Set(0x144); // btst #4,($FF1028)
        CHECK_EQ(flags.Byte(0x28), 0x10);
        CHECK_EQ(flags.Word(0x27), 0x0810);
        flags.Set(0x2F);  // CheckTempHealthRestore: bclr #7,($FF1005)
        CHECK_EQ(flags.Byte(0x05), 0x80);
        CHECK((flags.SetIds() == std::vector<uint16_t>{0x15, 0x2F, 0x13B, 0x144}));

        // Random ids against the macros' byte and bit
        std::mt19937 random(1);
        for (int round = 0; round < 200; ++round)
        {
            FlagSet set(512);
            asm_model::Ram ram;
            for (int n = 0; n < 40; ++n)
            {
                const auto id = static_cast<uint16_t>(random() % 512);
                const bool value = random() & 1;
                set.Set(id, value);
                if (value)
                {
                    ram.flags[id >> 3] |= static_cast<uint8_t>(1 << (id & 7));
                }
                else
                {
                    ram.flags[id >> 3] &= static_cast<uint8_t>(~(1 << (id & 7)));
                }
            }
            bool same = true;
            for (uint16_t id = 0; id < 512; ++id)
            {
                same = same && set.IsSet(id) == asm_model::TestFlag(ram, id);
            }
            for (std::size_t byte = 0; byte < 0x40; ++byte)
            {
                same = same && set.Byte(byte) == ram.flags[byte];
            }
            CHECK_MSG(same, "random flags, round " + std::to_string(round));
        }
    }

    // T2
    void FlagBounds()
    {
        FlagSet flags(512);
        CHECK_EQ(flags.Count(), 512u);
        CHECK_EQ(flags.ByteCount(), 64u);
        flags.Set(511);
        CHECK(flags.IsSet(511));
        flags.Toggle(511);
        CHECK(!flags.IsSet(511));
        CHECK(Throws([&] { flags.IsSet(512); }));
        CHECK(Throws([&] { flags.Set(512); }));
        CHECK(Throws([&] { flags.Set(512, false); }));
        CHECK(Throws([&] { flags.Clear(512); }));
        CHECK(Throws([&] { flags.Toggle(512); }));
        CHECK(Throws([&] { flags.Byte(64); }));
        CHECK(Throws([&] { flags.SetByte(64, 1); }));
        CHECK(Throws([&] { flags.Word(63); }));
        CHECK_EQ(flags.Count(), 512u); // Nothing grew
        CHECK(Throws([] { FlagSet bad(513); }));
        CHECK(Throws([] { FlagSet bad(4); }));
        CHECK(!Throws([] { FlagSet empty(0); }));

        FlagSet a(512), b(512), c(520);
        CHECK(a == b);
        CHECK(!(a == c)); // Sizes differ
        a.Set(100);
        CHECK(!(a == b));
        b.Set(100);
        CHECK(a == b);
        a.Clear(100);
        b.Clear(100);
        CHECK(a == b && a == FlagSet(512));
    }

    // T3
    void InventoryRoutines()
    {
        // Hand-made: an even and an odd item share a byte in the game
        {
            GameState state = BlankState();
            CHECK_EQ(state.inventory.Quantity(0), Inventory::NEVER_CARRIED);
            CHECK(!state.inventory.HasCarried(0) && !state.inventory.Owns(0));
            state.inventory.Add(0); // Never carried: 1
            CHECK_EQ(state.inventory.Quantity(0), 1);
            CHECK(state.inventory.Owns(0));
            state.inventory.SetQuantity(0, 12); // Max 9
            CHECK_EQ(state.inventory.Quantity(0), 9);
            CHECK_EQ(state.inventory.Remaining(0), 0);
            state.inventory.Add(0);
            CHECK_EQ(state.inventory.Quantity(0), 9);
            CHECK(!state.inventory.Consume(29)); // Never carried: none taken, now carried with 0
            CHECK_EQ(state.inventory.Quantity(29), 0);
            CHECK(state.inventory.HasCarried(29) && !state.inventory.Owns(29));
            CHECK_EQ(state.inventory.Remaining(29), 1);
            state.inventory.Add(52); // Max 0: carried with 0
            CHECK_EQ(state.inventory.Quantity(52), 0);
            CHECK_EQ(state.inventory.Remaining(52), 0);
            state.inventory.SetQuantity(1, Inventory::NEVER_CARRIED);
            CHECK(!state.inventory.HasCarried(1));
            CHECK(Throws([&] { state.inventory.SetQuantity(1, -2); }));
            CHECK(Throws([&] { state.inventory.Quantity(64); }));
            CHECK(Throws([&] { state.inventory.Add(64); }));
        }
        // Random maxima (0-9: m3's domain) and random calls, against the nibbles
        std::mt19937 random(3);
        for (int round = 0; round < 300; ++round)
        {
            std::array<uint8_t, 64> maxima{};
            for (auto& max : maxima)
            {
                max = static_cast<uint8_t>(random() % 10);
            }
            GameState state = BlankState(maxima);
            asm_model::Ram ram = RamFor(maxima, random);
            for (int n = 0; n < 60; ++n)
            {
                const auto item = static_cast<uint16_t>(random() % 64);
                switch (random() % 3)
                {
                case 0:
                {
                    const int count = static_cast<int>(random() % 14) - 1;
                    state.inventory.SetQuantity(item, count);
                    asm_model::SetItemQuantity(ram, item, static_cast<uint16_t>(count));
                    break;
                }
                case 1:
                    state.inventory.Add(item);
                    asm_model::GetItemNormal(ram, item);
                    break;
                default:
                    CHECK_EQ(state.inventory.Consume(item), asm_model::CheckAndConsumeItem(ram, item));
                    break;
                }
            }
            SameInventory(state, ram, ("random inventory, round " + std::to_string(round)).c_str());
        }
    }

    // T4
    void Gold()
    {
        GameState state = BlankState();
        state.gold = 0xFFF0;
        GameRules::AddGold(state, 0x20);
        CHECK_EQ(state.gold, 0xFFFF);
        state.gold = 50;
        CHECK(!GameRules::RemoveGold(state, 51));
        CHECK_EQ(state.gold, 50);
        CHECK(GameRules::RemoveGold(state, 50));
        CHECK_EQ(state.gold, 0);

        std::mt19937 random(4);
        for (int n = 0; n < 200000; ++n)
        {
            const auto gold = static_cast<uint16_t>(random());
            const auto amount = static_cast<uint16_t>(n & 1 ? random() : random() % 300);
            asm_model::Ram ram;
            ram.gold = state.gold = gold;
            if (random() & 1)
            {
                GameRules::AddGold(state, amount);
                asm_model::AddGold(ram, amount);
            }
            else
            {
                CHECK_EQ(GameRules::RemoveGold(state, amount), asm_model::RemoveGold(ram, amount));
            }
            CHECK_EQ(state.gold, ram.gold);
        }
    }

    // T5
    void Health()
    {
        GameState state = BlankState();
        state.max_health = 0x3FF;
        state.health = 0x300;
        GameRules::AddHealth(state, 0x200);
        CHECK_EQ(state.health, 0x3FF);
        state.max_health = 0xFFFF;
        state.health = 0xFFF0;
        GameRules::AddHealth(state, 0x20); // The 16-bit carry gives the maximum
        CHECK_EQ(state.health, 0xFFFF);
        state.health = 0x50;
        GameRules::RemoveHealth(state, 0x51);
        CHECK_EQ(state.health, 0);
        state.max_health = 0xFF00;
        GameRules::AddToMaxHealth(state, 0x100); // Wraps, as the game's add.w
        CHECK_EQ(state.max_health, 0);

        std::mt19937 random(5);
        for (int n = 0; n < 300000; ++n)
        {
            asm_model::Ram ram;
            ram.health = state.health = static_cast<uint16_t>(random());
            ram.max_health = state.max_health = static_cast<uint16_t>(n % 3 ? random() % 0x6400 : random());
            const auto amount = static_cast<uint16_t>(n & 1 ? random() : random() % 0x400);
            switch (random() % 3)
            {
            case 0:
                GameRules::AddHealth(state, amount);
                asm_model::AddHealth(ram, amount);
                break;
            case 1:
                GameRules::RemoveHealth(state, amount);
                asm_model::RemoveHealth(ram, amount);
                break;
            default:
                GameRules::AddToMaxHealth(state, amount);
                asm_model::AddToMaxHealth(ram, amount);
                break;
            }
            CHECK(state.health == ram.health && state.max_health == ram.max_health);
        }
    }

    // T6
    void LifeStock()
    {
        GameState state = BlankState();
        state.health = 0x2FF;
        state.max_health = 0x3FF;
        GameRules::GiveItem(state, 62, 352);
        CHECK_EQ(state.max_health, 0x4FF);
        CHECK_EQ(state.health, 0x3FF);
        CHECK(state.flags.IsSet(352));
        CHECK_EQ(state.inventory.Quantity(62), Inventory::NEVER_CARRIED); // Nothing stored
        CHECK_EQ(state.flags.SetIds().size(), 1u);
        GameRules::GainLifeStock(state); // A chest's: no flag
        CHECK_EQ(state.max_health, 0x5FF);
        CHECK_EQ(state.health, 0x4FF);
        CHECK_EQ(state.flags.SetIds().size(), 1u);
        GameRules::GiveItem(state, 62, std::nullopt); // A room with no entry
        CHECK_EQ(state.flags.SetIds().size(), 1u);
        GameRules::GiveItem(state, 5, 352); // Any other item: the inventory
        CHECK_EQ(state.inventory.Quantity(5), 1);

        // Random gifts, from shops (with or without a sold flag) and chests
        std::mt19937 random(6);
        for (int round = 0; round < 200; ++round)
        {
            const auto maxima = UsMaxima();
            GameState s = BlankState(maxima);
            asm_model::Ram ram = RamFor(maxima, random);
            ram.health = s.health = static_cast<uint16_t>(random() % 0x400);
            ram.max_health = s.max_health = static_cast<uint16_t>(0x3FF + (random() % 0x20) * 0x100);
            for (int n = 0; n < 40; ++n)
            {
                const auto item = static_cast<uint16_t>(random() % 8 == 0 ? 62 : random() % 64);
                if (item == 62 && random() % 3 == 0)
                {
                    GameRules::GainLifeStock(s);
                    asm_model::ChestLifestock(ram);
                    continue;
                }
                std::optional<uint16_t> sold;
                if (random() & 1)
                {
                    sold = static_cast<uint16_t>(352 + random() % 8);
                }
                GameRules::GiveItem(s, item, sold);
                asm_model::GetItem(ram, item, sold);
            }
            SameInventory(s, ram, "random gifts");
            bool flags_same = true;
            for (std::size_t byte = 0; byte < 0x40; ++byte)
            {
                flags_same = flags_same && s.flags.Byte(byte) == ram.flags[byte];
            }
            CHECK_MSG(flags_same && s.health == ram.health && s.max_health == ram.max_health,
                      "random gifts, round " + std::to_string(round));
        }
    }

    // T7
    void HudNumbers()
    {
        CHECK_EQ(GameRules::DisplayedHearts(0), 0u);
        CHECK_EQ(GameRules::DisplayedHearts(1), 1u);
        CHECK_EQ(GameRules::DisplayedHearts(0xFF), 1u);
        CHECK_EQ(GameRules::DisplayedHearts(0x100), 2u);
        CHECK_EQ(GameRules::DisplayedHearts(0x3FF), 4u);
        CHECK_EQ(GameRules::DisplayedHearts(0x62FF), 99u);
        CHECK_EQ(GameRules::DisplayedHearts(0x63FF), 100u);
        CHECK_EQ(GameRules::SaturateDigits(GameRules::DisplayedHearts(0x63FF), 2), 99u);
        bool same = true;
        for (unsigned health = 0; health <= 0xFFFF; ++health) // The game's whole domain, wrap included
        {
            same = same && GameRules::DisplayedHearts(static_cast<uint16_t>(health)) ==
                               asm_model::HeartsShown(static_cast<uint16_t>(health));
        }
        CHECK_MSG(same, "DisplayedHearts against UpdateCurrentHealthHUD");

        // RefreshGoldHUD (4 digits) over all gold; the hearts' 2 over all a byte holds; EkeEke's 1
        // over all a nibble's count
        same = true;
        for (unsigned gold = 0; gold <= 0xFFFF; ++gold)
        {
            same = same && GameRules::SaturateDigits(gold, 4) == asm_model::HudNumber(gold, 4);
        }
        CHECK_MSG(same, "gold digits");
        same = true;
        for (unsigned hearts = 0; hearts <= 0xFF; ++hearts)
        {
            same = same && GameRules::SaturateDigits(hearts, 2) == asm_model::HudNumber(hearts, 2);
        }
        CHECK_MSG(same, "heart digits");
        same = true;
        for (unsigned count = 0; count <= 15; ++count)
        {
            same = same && GameRules::SaturateDigits(count, 1) == asm_model::HudNumber(count, 1);
        }
        CHECK_MSG(same, "EkeEke digit");
        CHECK_EQ(GameRules::SaturateDigits(10000, 4), 9999u);
        CHECK_EQ(GameRules::SaturateDigits(0xFFFFFFFFu, 10), 0xFFFFFFFFu);
        CHECK_EQ(GameRules::SaturateDigits(5, 0), 0u);

        GameState state = BlankState();
        same = true;
        for (unsigned charge = 0; charge <= 0x3200; ++charge)
        {
            state.transient.sword_charge = static_cast<uint16_t>(charge);
            same = same && GameRules::SwordChargeLevel(state) == asm_model::SwordChargeLevel(static_cast<uint16_t>(charge));
        }
        CHECK_MSG(same, "sword charge level");
        state.transient.sword_charge = 0x3200;
        CHECK(GameRules::SwordChargeFraction(state) == 1.0);
        state.transient.sword_charge = 0x1900;
        CHECK(GameRules::SwordChargeFraction(state) == 0.5);
    }

    // T9
    void RoomLoad()
    {
        // Hand-made: the duel flag set
        {
            GameState state = BlankState();
            state.flags.Set(0x2F);
            state.flags.SetByte(0x01, 0xFF);
            state.flags.Set(0x30);
            state.status = 0x1F;
            state.transient.menu_locked = true;
            state.transient.temp_health = 0x2FF;
            state.health = 0x100;
            GameRules::OnRoomLoad(state, 641);
            CHECK(!state.flags.IsSet(0x2F));
            CHECK(state.flags.IsSet(0x30));
            CHECK_EQ(state.flags.Byte(0x01), 0);
            CHECK_EQ(state.status, 0x0F);
            CHECK(!state.transient.menu_locked);
            CHECK_EQ(state.health, 0x2FF);
            CHECK(state.rooms_visited.IsSet(641));
        }
        // Clear: none of it (temp_health ignored)
        {
            GameState state = BlankState();
            state.status = 0x1F;
            state.transient.menu_locked = true;
            state.transient.temp_health = 0x2FF;
            state.health = 0x100;
            const GameState before = state;
            GameRules::OnRoomLoad(state, std::nullopt);
            CHECK(state == before); // No visit flag: nothing else changes
        }
        // Random states
        std::mt19937 random(9);
        for (int round = 0; round < 20000; ++round)
        {
            GameState state = BlankState();
            asm_model::Ram ram;
            for (std::size_t byte = 0; byte < 0x40; ++byte)
            {
                const auto value = static_cast<uint8_t>(random() % 4 == 0 ? random() : 0);
                state.flags.SetByte(byte, value);
                ram.flags[byte] = value;
            }
            if (random() & 1)
            {
                state.flags.Set(0x2F);
                ram.flags[0x05] |= 0x80;
            }
            ram.status = state.status = static_cast<uint8_t>(random());
            ram.lock = static_cast<uint8_t>(random());
            state.transient.menu_locked = (ram.lock >> asm_model::LPA_NO_MENU) & 1;
            ram.health = state.health = static_cast<uint16_t>(random());
            ram.temp_health = state.transient.temp_health = static_cast<uint16_t>(random());
            const auto visit = static_cast<uint16_t>(random() % 800);
            GameRules::OnRoomLoad(state, visit);
            asm_model::LoadRoom0Bookkeeping(ram, visit);
            bool same = state.status == ram.status && state.health == ram.health &&
                        state.transient.menu_locked == static_cast<bool>((ram.lock >> asm_model::LPA_NO_MENU) & 1) &&
                        state.transient.temp_health == ram.temp_health;
            for (std::size_t byte = 0; byte < 0x40; ++byte)
            {
                same = same && state.flags.Byte(byte) == ram.flags[byte];
            }
            for (std::size_t byte = 0; byte < 0x64; ++byte)
            {
                same = same && state.rooms_visited.Byte(byte) == ram.visited[byte];
            }
            CHECK_MSG(same, "random room load, round " + std::to_string(round));
        }
    }

    RoomMusic UsMusic()
    {
        RoomMusic music;
        // The US table (sound/room_music.yaml)
        music.tracks = {0x25, 0x03, 0x13, 0x01, 0x02, 0x21, 0x23, 0x1D, 0x13, 0x26,
                        0x27, 0x0A, 0x14, 0x2B, 0x2A, 0x22, 0x15, 0x29, 0xFD, 0xFF};
        music.tree_warp_track = 0x1D;
        music.silent_while_flag = 0x13B;
        music.swaps = {{{0x23, 0x015, 0x24}, {0x13, 0x144, 0x12}}};
        return music;
    }

    // T10
    void Music()
    {
        const RoomMusic music = UsMusic();
        for (int combination = 0; combination < 8; ++combination)
        {
            FlagSet flags(512);
            asm_model::Ram ram;
            const std::array<uint16_t, 3> ids = {0x13B, 0x015, 0x144};
            for (std::size_t i = 0; i < ids.size(); ++i)
            {
                if (combination & (1 << i))
                {
                    flags.Set(ids[i]);
                    ram.flags[ids[i] >> 3] |= static_cast<uint8_t>(1 << (ids[i] & 7));
                }
            }
            for (uint8_t bgm = 0; bgm < music.tracks.size(); ++bgm) // $23 (6), $13 (2, 8) and the others
            {
                CHECK_MSG(SelectRoomMusic(music, bgm, flags) == asm_model::LoadRoomMusic(ram, music.tracks, bgm),
                          "music, flags " + std::to_string(combination) + ", bgm " + std::to_string(bgm));
            }
        }
        FlagSet flags(512);
        CHECK(SelectRoomMusic(music, 6, flags) == std::optional<uint8_t>(0x23));
        flags.Set(0x15);
        CHECK(SelectRoomMusic(music, 6, flags) == std::optional<uint8_t>(0x24));
        flags.Set(0x13B);
        CHECK(!SelectRoomMusic(music, 6, flags));
        CHECK(Throws([&] { SelectRoomMusic(music, 20, FlagSet(512)); }));

        // The swaps chain: the second sees what the first left
        RoomMusic chained = music;
        chained.swaps = {{{0x23, 0x015, 0x13}, {0x13, 0x144, 0x12}}};
        FlagSet both(512);
        both.Set(0x15);
        both.Set(0x144);
        CHECK(SelectRoomMusic(chained, 6, both) == std::optional<uint8_t>(0x12));
        FlagSet second(512);
        second.Set(0x144);
        CHECK(SelectRoomMusic(chained, 6, second) == std::optional<uint8_t>(0x23));
        // In the game's order: the first can't see what the second leaves
        chained.swaps = {{{0x13, 0x144, 0x12}, {0x23, 0x015, 0x13}}};
        CHECK(SelectRoomMusic(chained, 6, both) == std::optional<uint8_t>(0x13));
    }

    // T11: the room's entities as the oracle's sprite table and as LoadTimeItemHides' items
    struct Placed
    {
        std::optional<uint16_t> item; // Or a non-item, graphic and contents below
        uint8_t graphic = 0;
        uint8_t contents = 0;
    };
    constexpr GameRules::ItemHideRules HIDE_RULES = {62, 0x62FF, 421};

    std::vector<bool> OracleHides(const GameState& state, const std::vector<Placed>& placed, uint16_t room,
                                  std::optional<uint16_t> lifestock, int* beeps = nullptr)
    {
        asm_model::Ram ram;
        for (uint16_t item = 0; item < 64; ++item)
        {
            ram.item_properties[item] = state.inventory.MaxQuantity(item);
            asm_model::UpdateItemQtyInInventory(ram, item, state.inventory.Stored(item));
        }
        for (std::size_t byte = 0; byte < 0x40; ++byte)
        {
            ram.flags[byte] = state.flags.Byte(byte);
        }
        ram.max_health = state.max_health;
        std::vector<asm_model::Sprite> table;
        for (const Placed& p : placed)
        {
            asm_model::Sprite sprite;
            sprite.type = static_cast<uint8_t>(p.item ? 0xC0 + *p.item : 0x10);
            sprite.graphic = p.graphic;
            sprite.contents = p.contents;
            table.push_back(sprite);
        }
        const int played = asm_model::InitialiseSpriteItems(ram, {room, lifestock, state.rules->debug_mode_enable}, table);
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
    }

    std::vector<bool> EngineHides(const GameState& state, const std::vector<Placed>& placed, uint16_t room,
                                  std::optional<uint16_t> lifestock, bool* without_flag = nullptr, int* alarms = nullptr)
    {
        std::vector<std::optional<uint16_t>> items;
        for (const Placed& p : placed)
        {
            items.push_back(p.item);
        }
        const auto hides = GameRules::LoadTimeItemHides(state, HIDE_RULES, room, items, lifestock);
        if (without_flag)
        {
            *without_flag = hides.life_stock_without_flag;
        }
        if (alarms)
        {
            *alarms = hides.life_stock_alarms;
        }
        return hides.parked_x;
    }

    void ItemHides()
    {
        using V = std::vector<bool>;
        const Placed npc{std::nullopt, 0x10, 0};
        // Life Stock: at 99 hearts' max health it's hidden; else its sold flag
        {
            GameState state = BlankState();
            state.max_health = 0x62FF;
            CHECK(EngineHides(state, {npc, {62}}, 596, 352) == (V{false, true}));
            state.max_health = 0x62FE;
            CHECK(EngineHides(state, {npc, {62}}, 596, 352) == (V{false, false}));
            state.flags.Set(352);
            CHECK(EngineHides(state, {npc, {62}}, 596, 352) == (V{false, true}));
            bool without = false;
            CHECK(EngineHides(state, {{62}}, 596, std::nullopt, &without) == (V{false}));
            CHECK(without);
            CHECK(EngineHides(state, {{62}}, 596, 352, &without) == (V{true}));
            CHECK(!without);
        }
        // The Life Stock with no sold flag sounds the alarm only while the header's DebugModeEnable
        // isn't negative (tst.w; bmi.s): never with a release's ($FFFF); once for each such Life
        // Stock; not when the maximum health hides it
        {
            GameState state = BlankState();
            state.max_health = 0x62FE;
            const auto with_word = [&](uint16_t word)
            {
                GameStateRules rules = *state.rules;
                rules.debug_mode_enable = word;
                state.rules = std::make_shared<const GameStateRules>(rules);
            };
            for (const auto& [word, sounds] : {std::pair{uint16_t{0xFFFF}, false}, std::pair{uint16_t{0x8000}, false},
                                               std::pair{uint16_t{0x7FFF}, true}, std::pair{uint16_t{0}, true}})
            {
                with_word(word);
                bool without = false;
                int alarms = -1, beeps = -1;
                CHECK(EngineHides(state, {npc, {62}, {62}}, 596, std::nullopt, &without, &alarms) == (V{false, false, false}));
                OracleHides(state, {npc, {62}, {62}}, 596, std::nullopt, &beeps);
                CHECK_MSG(without && alarms == (sounds ? 2 : 0) && beeps == alarms * 30, "the alarm with DebugModeEnable " + std::to_string(word));
                CHECK(EngineHides(state, {{62}}, 596, 352, &without, &alarms) == (V{false}));
                CHECK(!without && alarms == 0);
            }
            // Rules made in code that don't give the word (GameStateRules' default) aren't the
            // debug mode either
            {
                const auto kept = state.rules;
                state.rules = std::make_shared<const GameStateRules>(GameStateRules{});
                int alarms = -1;
                CHECK(EngineHides(state, {npc, {62}}, 596, std::nullopt, nullptr, &alarms) == (V{false, false}));
                CHECK_MSG(alarms == 0, "no alarm with the default rules");
                state.rules = kept;
            }
            state.max_health = 0x62FF;
            int alarms = -1;
            CHECK(EngineHides(state, {{62}}, 596, std::nullopt, nullptr, &alarms) == (V{true}));
            CHECK(alarms == 0);
        }
        // Items: one owned at its maximum is hidden; with one more allowed, the first of two shows
        {
            GameState state = BlankState();
            state.inventory.SetQuantity(5, 1); // Max 1
            CHECK(EngineHides(state, {{5}, npc}, 10, std::nullopt) == (V{true, false}));
            state.inventory.SetQuantity(0, 8); // EkeEke: max 9, one more allowed
            CHECK(EngineHides(state, {{0}, npc, {0}, {0}}, 10, std::nullopt) == (V{false, false, true, true}));
            CHECK(EngineHides(state, {{0}, {0}, {5}}, 421, std::nullopt) == (V{false, false, false})); // The exempt room
            state.inventory.SetQuantity(0, Inventory::NEVER_CARRIED);
            CHECK(EngineHides(state, {{52}}, 10, std::nullopt) == (V{true})); // Max 0: never shows
            // A non-item whose contents name the item doesn't count (a chest's)
            CHECK(EngineHides(state, {{std::nullopt, 0x24, 7}, {7}}, 10, std::nullopt) == (V{false, false}));
            CHECK(OracleHides(state, {{std::nullopt, 0x24, 7}, {7}}, 10, std::nullopt) == (V{false, false}));
        }
        // Random rooms (the game's 15 slots) against InitialiseSprites
        std::mt19937 random(11);
        for (int round = 0; round < 30000; ++round)
        {
            std::array<uint8_t, 64> maxima{};
            for (auto& max : maxima)
            {
                max = static_cast<uint8_t>(random() % 4 == 0 ? 0 : random() % 4);
            }
            GameState state = BlankState(maxima);
            for (int n = 0; n < 6; ++n)
            {
                const auto item = static_cast<uint16_t>(random() % 8);
                state.inventory.SetQuantity(item, static_cast<int>(random() % 5) - 1);
            }
            state.inventory.SetQuantity(62, static_cast<int>(random() % 3) - 1);
            state.max_health = static_cast<uint16_t>(random() % 2 ? 0x62FF - random() % 3 + 1 : random() % 0x6400);
            for (uint16_t flag = 352; flag < 360; ++flag)
            {
                state.flags.Set(flag, random() & 1);
            }
            std::vector<Placed> placed(1 + random() % 15);
            for (Placed& p : placed)
            {
                if (random() % 3 == 0)
                {
                    // A non-item: any graphic but the item's, any contents (a chest's)
                    p.graphic = static_cast<uint8_t>(random() % 0x80);
                    if (p.graphic == asm_model::SPRITE_B_ITEM)
                    {
                        ++p.graphic;
                    }
                    p.contents = static_cast<uint8_t>(random() % 8);
                }
                else
                {
                    p.item = static_cast<uint16_t>(random() % 10 == 0 ? 62 : random() % 8);
                }
            }
            const uint16_t room = random() % 5 == 0 ? 421 : static_cast<uint16_t>(random() % 816);
            std::optional<uint16_t> lifestock;
            if (random() % 4)
            {
                lifestock = static_cast<uint16_t>(352 + random() % 8);
            }
            // The header's DebugModeEnable: a release's, or any word
            GameStateRules rules = *state.rules;
            rules.debug_mode_enable = static_cast<uint16_t>(random() % 2 ? 0xFFFF : random());
            state.rules = std::make_shared<const GameStateRules>(rules);
            int alarms = -1, beeps = -1;
            CHECK_MSG(EngineHides(state, placed, room, lifestock, nullptr, &alarms) == OracleHides(state, placed, room, lifestock, &beeps),
                      "random room, round " + std::to_string(round));
            CHECK_MSG(alarms * 30 == beeps, "random room, round " + std::to_string(round) + ": the Life Stock alarm's beeps");
        }
        // More than the game's 15 slots: the count goes on
        {
            GameState state = BlankState();
            state.inventory.SetQuantity(0, 0); // 9 more allowed
            std::vector<Placed> many(40, Placed{std::optional<uint16_t>(0)});
            const V hides = EngineHides(state, many, 10, std::nullopt);
            int shown = 0;
            for (const bool hidden : hides)
            {
                shown += hidden ? 0 : 1;
            }
            CHECK_EQ(shown, 9);
            CHECK(!hides[8] && hides[9] && hides[39]);
        }
    }

    // T14
    void Defence()
    {
        EquipmentRules equipment;
        equipment.default_armour_defence = 0x100;
        equipment.armour_defence = {{9, 0xE6}, {10, 0xCC}, {11, 0xB3}, {12, 0x80}};
        GameState state = BlankState();
        CHECK_EQ(GameRules::PlayerDefence(state, equipment), asm_model::UpdatePlayerDefence(0));
        for (uint16_t armour = 0; armour < 64; ++armour)
        {
            state.equipped[GameState::ARMOUR] = armour;
            CHECK_EQ(GameRules::PlayerDefence(state, equipment), asm_model::UpdatePlayerDefence(static_cast<uint8_t>(armour)));
        }

        // _reequipSlot: a sword changed (to or from none too) empties the charge; the others don't
        const std::array<std::optional<uint16_t>, 4> choices = {std::nullopt, uint16_t{1}, uint16_t{2}, uint16_t{3}};
        for (const auto& before : choices)
        {
            for (const auto& after : choices)
            {
                GameState s = BlankState();
                s.equipped = {before, uint16_t{9}, std::nullopt, std::nullopt};
                s.transient.sword_charge = 0x1234;
                GameRules::Equip(s, {after, uint16_t{10}, uint16_t{20}, std::nullopt});
                CHECK_EQ(s.transient.sword_charge,
                         asm_model::ReequipSword(0x1234, static_cast<uint8_t>(before.value_or(0)), static_cast<uint8_t>(after.value_or(0))));
                CHECK((s.equipped == std::array<std::optional<uint16_t>, 4>{after, uint16_t{10}, uint16_t{20}, std::nullopt}));
            }
        }
    }

    NewGameRules BriefNewGame()
    {
        // The brief's 2.2, the same in every release
        NewGameRules rules;
        rules.location = {139, {0x3E, 0x18, 8, 8, 0x90, Facing::NORTH_EAST}};
        rules.health = 0x3FF;
        rules.max_health = 0x3FF;
        rules.flags_set = {0x13B};
        rules.flag_bytes = {{0x3B, 0x03}};
        rules.intro_end.cutscenes = {274, 275};
        rules.intro_end.consume_item = 29;
        rules.intro_end.location = {148, {0x20, 0x26, 8, 8, 0x90, Facing::SOUTH_WEST}};
        rules.intro_end.flags_cleared = {0x13B};
        // CSA_0112's g_OriginalRoom and Friday (FRIDAY_PERCH)
        rules.intro_end.original_room = 143;
        rules.intro_end.friday_current = 0x21;
        rules.intro_end.friday_next = 0x21;
        return rules;
    }

    void NewGame()
    {
        const auto maxima = std::make_shared<std::array<uint8_t, 64>>(UsMaxima());
        const NewGameRules rules = BriefNewGame();
        GameState state = GameRules::NewGame(Rules(), rules, MaxOf(maxima));
        CHECK(state.flags.IsSet(0x13B));
        CHECK_EQ(state.flags.Byte(0x3B), 0x03);
        CHECK((state.flags.SetIds() == std::vector<uint16_t>{0x13B, 472, 473}));
        CHECK(state.health == 0x3FF && state.max_health == 0x3FF && state.gold == 0);
        CHECK(state.location == rules.location);
        CHECK((state.equipped == std::array<std::optional<uint16_t>, 4>{}));
        for (uint16_t item = 0; item < 64; ++item)
        {
            CHECK(!state.inventory.HasCarried(item));
        }
        GameRules::ApplyIntroEnd(state, rules);
        CHECK(!state.flags.IsSet(0x13B));
        CHECK_EQ(state.flags.Byte(0x3B), 0x03);
        CHECK_EQ(state.inventory.Quantity(29), 0);
        CHECK(state.location == rules.intro_end.location);
        CHECK(state.chests == FlagSet(512) && state.rooms_visited == FlagSet(800));
        CHECK_EQ(state.original_room, 143);
        CHECK(state.transient.friday.current == 0x21 && state.transient.friday.next == 0x21);
        // A flag byte after the flags set wins, as the game's move.b after its SetFlag
        NewGameRules overlap = rules;
        overlap.flag_bytes = {{0x27, 0x01}};
        CHECK_EQ(GameRules::NewGame(Rules(), overlap, MaxOf(maxima)).flags.Byte(0x27), 0x01);
        CHECK(Throws([&] { GameState bad(nullptr, MaxOf(maxima)); }));
        // Rules whose HUD item or Life Stock isn't one of their items
        GameStateRules past = *Rules();
        past.hud_item = 64;
        CHECK(Throws([&] { GameState bad(std::make_shared<const GameStateRules>(past), MaxOf(maxima)); }));
        past = *Rules();
        past.life_stock_item = 64;
        CHECK(Throws([&] { GameState bad(std::make_shared<const GameStateRules>(past), MaxOf(maxima)); }));
    }

    void Debug()
    {
        std::mt19937 random(12);
        for (int round = 0; round < 50; ++round)
        {
            std::array<uint8_t, 64> maxima{};
            for (auto& max : maxima)
            {
                max = static_cast<uint8_t>(random() % 10);
            }
            GameState state = BlankState(maxima);
            asm_model::Ram ram = RamFor(maxima, random);
            for (uint16_t item = 0; item < 64; item = static_cast<uint16_t>(item + 1 + random() % 4))
            {
                const int count = static_cast<int>(random() % 4) - 1;
                state.inventory.SetQuantity(item, count);
                asm_model::SetItemQuantity(ram, item, static_cast<uint16_t>(count));
            }
            StateDebug::GiveAllItems(state);
            asm_model::DebugGetAllItems(ram);
            SameInventory(state, ram, "all items");
        }
        GameState state = BlankState();
        StateDebug::ToggleSwordCharge(state);
        CHECK_EQ(state.transient.sword_charge, 0x3200);
        StateDebug::ToggleSwordCharge(state);
        CHECK_EQ(state.transient.sword_charge, 0);

        RoomGraphics room;
        room.entity_flags.visibility = {{0x100, 0, true}, {0x2F0, 1, true}, {0x100, 2, false}};
        room.entity_flags.one_time_events = {{0x101, true, 0x102, false, 3}};
        room.info.lifestock_flag = 352;
        const RoomMusic music = UsMusic();
        CHECK((StateDebug::FlagsRoomReads(state, room, music, 0x23) == std::vector<uint16_t>{0x100, 0x101, 0x102, 352, 0x13B, 0x15}));
        CHECK((StateDebug::FlagsRoomReads(state, room, music, 0x13) == std::vector<uint16_t>{0x100, 0x101, 0x102, 352, 0x13B, 0x144}));
        CHECK((StateDebug::FlagsRoomReads(state, room, music, 0x01) == std::vector<uint16_t>{0x100, 0x101, 0x102, 352, 0x13B}));
        // The tile swaps' flags (CheckRoomGfxFlags: the normal and locked door tables, then the tree
        // warp's gate flag, flag and flag + 1), then the scripts' (repeats and those past the state's
        // dropped)
        room.tile_swap_flags.normal = {{std::nullopt, 0}, {313, 1}};
        room.tile_swap_flags.locked_doors = {{65, 2}, {std::nullopt, 3}};
        room.tile_swap_flags.tree_warp = RoomTileSwapFlags::TreeWarp{280, 295, 0};
        CHECK((StateDebug::FlagsRoomReads(state, room, music, 0x01, {485, 313, 0x800}) ==
               std::vector<uint16_t>{0x100, 0x101, 0x102, 352, 0x13B, 313, 65, 295, 280, 281, 485}));
        // The room actions' flags first (CheckFlags runs them before its tables), each once
        CHECK((StateDebug::FlagsRoomReads(state, room, music, 0x01, {485}, {0x127, 0x101, 0x800, 0x127}) ==
               std::vector<uint16_t>{0x127, 0x101, 0x100, 0x102, 352, 0x13B, 313, 65, 280, 281, 485}));
        // The cleared room's and the locked door's tables (each its first entry alone), then every
        // permanent switch's, after the one-time events (CheckFlags' order)
        room.entity_flags.multiple_entity_hides = {{0x03D, 4}, {0x1F0, 2}};
        room.entity_flags.locked_doors = {{0x033, 11}, {0x1F1, 3}};
        room.entity_flags.permanent_switches = {{0x190, 2}, {0x191, 5}};
        CHECK((StateDebug::FlagsRoomReads(state, room, music, 0x01) ==
               std::vector<uint16_t>{0x100, 0x101, 0x102, 0x03D, 0x033, 0x190, 0x191, 352, 0x13B, 313, 65, 295, 280, 281}));
    }

    // T15
    void Dump()
    {
        GameState state = BlankState();
        state.flags.Set(0x13B);
        state.flags.SetByte(0x3B, 0x03);
        state.flags.Set(0x02F);
        state.inventory.SetQuantity(0, 3);
        state.inventory.SetQuantity(29, 0);
        state.equipped[GameState::SWORD] = 2;
        state.gold = 1234;
        state.health = 0x2FF;
        state.max_health = 0x3FF;
        state.status = 0x10;
        state.chests.Set(5);
        state.rooms_visited.Set(641);
        state.rooms_visited.Set(0);
        state.play_frames = 60;
        state.transient.temp_health = 0x200;
        GameRules::CaptureLocation(state, 148, {0x20, 0x26, 8, 8, 0x90, Facing::SOUTH_WEST});
        state.original_room = 147;
        const FlagNames names = {{0x13B, "INTRO_IN_PROGRESS"}, {0x000, "PROSPERO_CONSULTED"}};
        DumpNames dump_names;
        dump_names.item = [](uint16_t item) { return item == 0 ? std::string("EkeEke") : std::string(); };
        dump_names.room = [](uint16_t room) { return "Room" + std::to_string(room) + "\nsecond line"; };
        const std::string expected =
            "# The game state (DumpState)\n"
            "location: {room: 0x094, x: 0x20, y: 0x26, sub_x: 8, sub_y: 8, z: 0x0090, facing: SW}  # Room148 second line\n"
            "original_room: 0x093  # Room147 second line\n"
            "health: 0x02FF  # 3 hearts\n"
            "max_health: 0x03FF  # 4 hearts\n"
            "gold: 1234\n"
            "status: 0x10\n"
            "play_frames: 60\n"
            "equipped:\n"
            "  sword: 0x02\n"
            "  armour: ~\n"
            "  boots: ~\n"
            "  ring: ~\n"
            "inventory:  # item: count, for each item carried\n"
            "  0x00: 3  # EkeEke\n"
            "  0x1D: 0\n"
            "flags:  # set\n"
            "  - 0x02F\n"
            "  - 0x13B  # INTRO_IN_PROGRESS\n"
            "  - 0x1D8\n"
            "  - 0x1D9\n"
            "flag_bytes:  # every byte of the flags that isn't 0\n"
            "  0x05: 0x80\n"
            "  0x27: 0x08\n"
            "  0x3B: 0x03\n"
            "chests: [0x005]\n"
            "rooms_visited: [0x000, 0x281]\n"
            "transient: {sword_charge: 0x0000, temp_health: 0x0200, menu_locked: false}\n";
        const std::string dump = DumpState(state, names, dump_names);
        CHECK_MSG(dump == expected, "dump:\n" + dump);
        // Without names
        const std::string plain = DumpState(BlankState(), {});
        CHECK(plain.find("flags:  # set\nflag_bytes:") != std::string::npos);
        CHECK(plain.find("chests: []\n") != std::string::npos);
    }

    // T16: the engine's tables are the game's bytes as the archive reads them (liblandstalker, then
    // AssetSource's tileswap_index -> trigger), the current room's entries in order
    RoomEntityFlags SpriteDoorsOf(const std::vector<asm_model::FlagTableEntry>& table, uint16_t room)
    {
        RoomEntityFlags flags;
        for (const auto& e : table)
        {
            if (e.room & 0x8000)
            {
                break;
            }
            if (e.room == room)
            {
                flags.locked_doors.push_back({static_cast<uint16_t>(e.flag_byte * 8 + (e.b3 >> 5)), e.b3 & 0x1F});
            }
        }
        return flags;
    }
    RoomTileSwapFlags SwapDoorsOf(const std::vector<asm_model::FlagTableEntry>& table, uint16_t room)
    {
        RoomTileSwapFlags flags;
        for (const auto& e : table)
        {
            if (e.room & 0x8000)
            {
                break;
            }
            if (e.room == room)
            {
                RoomTileSwapFlags::Entry entry;
                if (!(e.flag_byte & 0x80))
                {
                    entry.flag = static_cast<uint16_t>(e.flag_byte * 8 + (e.b3 & 7));
                }
                const int index = e.b3 >> 3; // liblandstalker's tileswap_index - 1
                entry.trigger = static_cast<uint8_t>((((index & 0x0F) << 3) - 8) >> 3 & 0x1F);
                flags.locked_doors.push_back(entry);
            }
        }
        return flags;
    }

    void LockedDoors()
    {
        using asm_model::FlagTableEntry;
        // LockedDoorSpriteFlags' Room 21 entry ($033, sprite 11), then a second entry for it (never read)
        const std::vector<FlagTableEntry> sprite_table{{30, 0x06, (6 << 5) | 5}, {21, 0x06, (3 << 5) | 11}, {21, 0x07, (0 << 5) | 2},
                                                       {0xFFFF, 0, 0}};
        FlagSet flags(512);
        const RoomEntityFlags room21 = SpriteDoorsOf(sprite_table, 21);
        CHECK(GameRules::FirstLockedDoor(room21) && GameRules::FirstLockedDoor(room21)->flag == 0x033 &&
              GameRules::FirstLockedDoor(room21)->entity == 11);
        CHECK(GameRules::CheckUnlockDoor(room21, flags));
        flags.Set(0x038); // the second entry's flag: not read
        CHECK(GameRules::CheckUnlockDoor(room21, flags));
        flags.Set(0x033);
        CHECK(!GameRules::CheckUnlockDoor(room21, flags));
        flags.Clear(0x038);
        CHECK(!GameRules::CheckUnlockDoor(room21, flags));
        CHECK(!GameRules::FirstLockedDoor(SpriteDoorsOf(sprite_table, 22)));
        CHECK(!GameRules::CheckUnlockDoor(SpriteDoorsOf(sprite_table, 22), flags));

        // CheckIfRoomIsLit: no entry, its flag clear, set
        CHECK(GameRules::CheckIfRoomIsLit(std::nullopt, flags) == GameRules::Lantern::NONE);
        CHECK(GameRules::CheckIfRoomIsLit(uint16_t{496}, flags) == GameRules::Lantern::UNLIT);
        flags.Set(496);
        CHECK(GameRules::CheckIfRoomIsLit(uint16_t{496}, flags) == GameRules::Lantern::LIT);
        CHECK(GameRules::CheckIfRoomIsLit(uint16_t{497}, flags) == GameRules::Lantern::UNLIT);

        // PostUseKey's id: the three tile-swap door floors, and bytes outside them
        CHECK(GameRules::LockedDoorSwapId(0x1A, 0x1A) == 0x08);
        CHECK(GameRules::LockedDoorSwapId(0x1B, 0x1A) == 0x10);
        CHECK(GameRules::LockedDoorSwapId(0x1C, 0x1A) == 0x18);
        CHECK(GameRules::LockedDoorSwapId(0x19, 0x1A) == 0x00);
        CHECK(GameRules::LockedDoorSwapId(0x00, 0x1A) == 0x38); // (0 - $1A) = $E6, << 3 = $30 (a byte), + 8
        CHECK(GameRules::LockedDoorSwapId(0x2A, 0x1A) == 0x88); // bit 7: no entry has it
        CHECK(GameRules::TileSwapFlagId(0) == 0x08 && GameRules::TileSwapFlagId(14) == 0x78 && GameRules::TileSwapFlagId(15) == 0x00 &&
              GameRules::TileSwapFlagId(31) == 0x00); // (a byte's bits 3-6: $80 isn't an id)
        // Room 1's door (trigger 0, flag $034) and Room 638's (trigger 1, $03E): the first matching entry
        const std::vector<FlagTableEntry> swap_table{{1, 0x06, (1 << 3) | 4}, {638, 0x07, (2 << 3) | 6}, {638, 0x07, (2 << 3) | 7},
                                                     {0xFFFF, 0, 0}};
        const RoomTileSwapFlags room638 = SwapDoorsOf(swap_table, 638);
        const auto* door = GameRules::FindLockedDoorTileSwap(room638, GameRules::LockedDoorSwapId(0x1B, 0x1A));
        CHECK(door == &room638.locked_doors[0] && door->flag == 0x03E && door->trigger == 1);
        CHECK(!GameRules::FindLockedDoorTileSwap(room638, GameRules::LockedDoorSwapId(0x1A, 0x1A)));
        const RoomTileSwapFlags room1 = SwapDoorsOf(swap_table, 1);
        door = GameRules::FindLockedDoorTileSwap(room1, GameRules::LockedDoorSwapId(0x1A, 0x1A));
        CHECK(door && door->flag == 0x034 && door->trigger == 0);
        CHECK(!GameRules::FindLockedDoorTileSwap(SwapDoorsOf(swap_table, 226), GameRules::LockedDoorSwapId(0x1A, 0x1A)));

        // Random tables over a few rooms (some entries "always", ids from 0 to $78 and bit 7 set,
        // duplicates), every ground type: the engine's answers are the model's on the game's bytes
        std::mt19937 random(0xD00E);
        int compared = 0;
        for (int round = 0; round < 4000; ++round)
        {
            std::vector<FlagTableEntry> table;
            const int entries = static_cast<int>(random() % 8);
            for (int i = 0; i < entries; ++i)
            {
                const uint16_t room = static_cast<uint16_t>(random() % 4);
                const bool always = random() % 6 == 0;
                const uint8_t flag_byte = static_cast<uint8_t>(always ? 0x80 | (random() % 0x80) : random() % 0x40);
                table.push_back({room, flag_byte, static_cast<uint8_t>(random())});
            }
            table.push_back({static_cast<uint16_t>(0x8000 | random()), 0, 0});
            if (random() % 4 == 0)
            {
                table.push_back({0, 0x01, 0x08}); // past the end: never read
            }
            asm_model::Ram ram;
            for (auto& b : ram.flags)
            {
                b = static_cast<uint8_t>(random());
            }
            FlagSet state_flags(512);
            for (std::size_t b = 0; b < ram.flags.size(); ++b)
            {
                state_flags.SetByte(b, ram.flags[b]);
            }
            for (uint16_t room = 0; room < 5; ++room)
            {
                // The sprite doors' table: only entries with a flag inside g_Flags count here
                std::vector<FlagTableEntry> sprite_doors = table;
                for (auto& e : sprite_doors)
                {
                    e.flag_byte &= 0x3F;
                }
                const RoomEntityFlags sprite_flags = SpriteDoorsOf(sprite_doors, room);
                const auto match = asm_model::FindNextRoomFlagMatch(sprite_doors, room);
                const auto* first = GameRules::FirstLockedDoor(sprite_flags);
                CHECK_MSG(match.has_value() == (first != nullptr), "round " + std::to_string(round));
                if (match && first)
                {
                    CHECK(first->flag == match->byte * 8 + match->bit && first->entity * 0x80 == match->sprite_offset);
                }
                CHECK_MSG(GameRules::CheckUnlockDoor(sprite_flags, state_flags) == asm_model::CheckUnlockDoor(ram, sprite_doors, room),
                          "round " + std::to_string(round) + " room " + std::to_string(room));
                const RoomTileSwapFlags swap_flags = SwapDoorsOf(table, room);
                for (int ground = 0; ground < 0x40; ++ground)
                {
                    const uint8_t d2 = static_cast<uint8_t>(ground - 0x1A); // subi.b #FLOOR_LOCKED_DOOR,d2
                    const auto expected = asm_model::UnlockDoorTileSwapEntry(table, room, d2);
                    const auto* found =
                        GameRules::FindLockedDoorTileSwap(swap_flags, GameRules::LockedDoorSwapId(static_cast<uint8_t>(ground), 0x1A));
                    // The engine's entry: the same position among the room's entries
                    std::optional<std::size_t> position;
                    if (expected)
                    {
                        std::size_t k = 0;
                        for (std::size_t i = 0; i < *expected; ++i)
                        {
                            k += table[i].room == room;
                        }
                        position = k;
                    }
                    const std::optional<std::size_t> got =
                        found ? std::optional<std::size_t>(static_cast<std::size_t>(found - swap_flags.locked_doors.data())) : std::nullopt;
                    CHECK_MSG(got == position, "round " + std::to_string(round) + " room " + std::to_string(room) + " ground " +
                                                   std::to_string(ground));
                    ++compared;
                }
            }
        }
        CHECK(compared > 100000);
    }
}

int main()
{
    FlagBitOrder();
    FlagBounds();
    InventoryRoutines();
    Gold();
    Health();
    LifeStock();
    HudNumbers();
    RoomLoad();
    Music();
    ItemHides();
    Defence();
    NewGame();
    Debug();
    Dump();
    LockedDoors();
    std::printf("state_tests: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
