#ifndef _TESTS_STATE_ROM_ORACLE_H_
#define _TESTS_STATE_ROM_ORACLE_H_

// The game state's values as each release's ROM holds them in its code, read here on their own
// (without liblandstalker) as the oracle for the state's rules: each routine's bytes are checked
// at the address its release's listing (landstalker_<release>.lst) gives, every byte but the
// operands, then the operands decoded. Addresses: the brief's 3.3.

#include "state/GameRules.h"
#include "state/StateRules.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace rom_oracle
{
    struct Addresses
    {
        uint32_t loadgame_new, clear_game_data, loadroom0_scratch, temp_health_restore, load_room_music, save_ram_ptrs,
            csa_0112_consume, csa_0113, add_gold, sword_charge, spawn_lifestock, spawn_staircase, getitem_lifestock,
            init_load_game_sub, hud_ekeeke, pockets_transform;
    };
    inline Addresses AddressesFor(const std::string& release)
    {
        if (release == "us" || release == "eur")
        {
            return {0x26F8, 0x27B2, 0x2830, 0x295E, 0x29E8, 0x1628, 0x14D06, 0x14D22, 0x177DC, 0x1788C, 0x19644, 0x19690, 0x291DA,
                    0x2798, 0x16C3C, 0x2AF2};
        }
        if (release == "de")
        {
            return {0x26F8, 0x27B2, 0x2830, 0x295E, 0x29E8, 0x1628, 0x14D06, 0x14D22, 0x177D0, 0x17880, 0x1963E, 0x1968A, 0x28A96,
                    0x2798, 0x16C30, 0x2AF2};
        }
        if (release == "fr")
        {
            return {0x26F8, 0x27B2, 0x2830, 0x295E, 0x29E8, 0x1628, 0x14D06, 0x14D22, 0x177D0, 0x17880, 0x19638, 0x19684, 0x28DB0,
                    0x2798, 0x16C30, 0x2AF2};
        }
        if (release == "jp")
        {
            return {0x26F2, 0x27AC, 0x282A, 0x2958, 0x29E2, 0x1622, 0x14CFA, 0x14D16, 0x177B8, 0x17868, 0x19620, 0x1966C, 0x29F72,
                    0x2792, 0x16C18, 0x2AEC};
        }
        if (release == "beta")
        {
            return {0x26F2, 0x27AC, 0x282A, 0x2958, 0x29E2, 0x1622, 0x14CFA, 0x14D16, 0x177B8, 0x17868, 0x19620, 0x1966C, 0x290CC,
                    0x2792, 0x16C18, 0x2AEC};
        }
        throw std::invalid_argument("No addresses for release " + release);
    }

    // What the code says
    struct Values
    {
        GameStateRules state;
        NewGameRules new_game;
        GameRules::ItemHideRules hides;
        uint16_t silent_while_flag = 0;
        std::array<RoomMusic::Swap, 2> swaps{};
        // InitialiseSprites' Life Stock alarm: its dbf count + 1, and its trap #0 sound
        int life_stock_alarm_beeps = 0;
        uint16_t life_stock_alarm_sound = 0;
    };

    class Reader
    {
    public:
        explicit Reader(const std::string& path)
        {
            std::ifstream file(path, std::ios::binary);
            if (!file)
            {
                throw std::runtime_error("Can't open " + path);
            }
            rom.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        }

        uint8_t B(uint32_t at) const
        {
            if (at >= rom.size())
            {
                throw std::out_of_range("Past the ROM's end");
            }
            return rom[at];
        }
        uint16_t W(uint32_t at) const { return static_cast<uint16_t>(B(at) << 8 | B(at + 1)); }
        uint32_t L(uint32_t at) const { return static_cast<uint32_t>(W(at)) << 16 | W(at + 2); }

        // The bytes at "at" against shape: hex digit pairs, "??" for a byte not checked (an operand,
        // or a jsr's target, which moves between releases); spaces ignored
        void Expect(uint32_t at, const std::string& shape, const char* what) const
        {
            uint32_t offset = 0;
            for (std::size_t i = 0; i < shape.size();)
            {
                if (shape[i] == ' ')
                {
                    ++i;
                    continue;
                }
                const std::string pair = shape.substr(i, 2);
                i += 2;
                if (pair != "??" && B(at + offset) != std::stoul(pair, nullptr, 16))
                {
                    throw std::runtime_error(std::string(what) + ": the code differs at +" + std::to_string(offset));
                }
                ++offset;
            }
        }

        // A flag a bit instruction names: bit at at, absolute g_Flags address at at + 2
        uint16_t Flag(uint32_t bit_at, uint32_t address_at, const char* what) const
        {
            const uint32_t address = L(address_at);
            const uint16_t bit = W(bit_at);
            if (address < G_FLAGS || address >= G_FLAGS + 0x40 || bit > 7)
            {
                throw std::runtime_error(std::string(what) + ": not a flag");
            }
            return static_cast<uint16_t>((address - G_FLAGS) * 8 + bit);
        }

        Values Read(const std::string& release) const
        {
            const Addresses a = AddressesFor(release);
            Values v;

            // SaveGameRamPtrs (savegame.asm): {address.l, bytes - 1.w}, null-terminated
            uint32_t flags_bytes = 0, chest_bytes = 0, visited_bytes = 0;
            for (uint32_t at = a.save_ram_ptrs;; at += 6)
            {
                const uint32_t address = L(at);
                if (address == 0)
                {
                    break;
                }
                const uint32_t bytes = W(at + 4) + 1u;
                if (address == G_FLAGS || address == G_FLAGS + 0x20) // g_Flags, g_AdditionalFlags
                {
                    flags_bytes += bytes;
                }
                else if (address == 0xFF1080) // g_ChestOpenFlags
                {
                    chest_bytes += bytes;
                }
                else if (address == 0xFF10C0) // g_RoomVisitedFlags
                {
                    visited_bytes += bytes;
                }
            }
            v.state.flags = static_cast<uint16_t>(flags_bytes * 8);
            v.state.chests = static_cast<uint16_t>(chest_bytes * 8);
            v.state.rooms_visited = static_cast<uint16_t>(visited_bytes * 8);
            // GetItemInventoryQty and UpdateItemQtyInInventory: lea (g_Inventory),a0; andi.w #n,d0;
            // asr.w #1,d0 (wherever they are: both, with the same mask)
            static constexpr std::array<uint8_t, 8> INVENTORY = {0x41, 0xF9, 0x00, 0xFF, 0x10, 0x40, 0x02, 0x40};
            std::vector<uint16_t> masks;
            for (uint32_t at = 0; at + 12 <= rom.size(); at += 2)
            {
                if (std::memcmp(&rom[at], INVENTORY.data(), INVENTORY.size()) == 0 && W(at + 10) == 0xE240)
                {
                    masks.push_back(W(at + 8));
                }
            }
            if (masks.size() != 2 || masks[0] != masks[1])
            {
                throw std::runtime_error("The inventory's code isn't as expected");
            }
            v.state.inventory_items = static_cast<uint16_t>(masks[0] + 1);

            Expect(a.loadroom0_scratch, "4239 00ff 10??", "LoadRoom_0");
            v.state.scratch_flag_byte = static_cast<uint16_t>(L(a.loadroom0_scratch + 2) - G_FLAGS);
            Expect(a.temp_health_restore, "08b9 00?? 00ff 10?? 672c 08b9 0004 00ff 1146 08b9 0002 00ff 1153 33f9 00ff 5458 00ff 543e",
                   "CheckTempHealthRestore");
            v.state.duel_flag = Flag(a.temp_health_restore + 2, a.temp_health_restore + 4, "CheckTempHealthRestore");
            Expect(a.add_gold, "d179 00ff 120e 6408 33fc ???? 00ff 120e", "AddGold");
            v.state.gold_limit = W(a.add_gold + 10);
            Expect(a.sword_charge, "0c79 ???? 00ff 120a 64?? d179 00ff 120a 0c79 ???? 00ff 120a 63?? 33fc ???? 00ff 120a",
                   "IncrementSwordCharge");
            v.state.sword_charge_full = W(a.sword_charge + 2);
            if (W(a.sword_charge + 0x12) != v.state.sword_charge_full || W(a.sword_charge + 0x1C) != v.state.sword_charge_full)
            {
                throw std::runtime_error("IncrementSwordCharge: its three operands differ");
            }
            Expect(a.getitem_lifestock, "0c00 00?? 66?? 303c ???? 4bf9 00ff 5400 4eb9 ???? ???? 303c ???? 4eb9", "GetItem");
            v.state.life_stock_item = B(a.getitem_lifestock + 3);
            v.state.life_stock_max_health_gain = W(a.getitem_lifestock + 8);
            v.state.life_stock_health_gain = W(a.getitem_lifestock + 0x18);
            // UpdateEkeEkeHUD (hud.asm): moveq #0,d7; move.b #item,d0; jsr j_GetItemQtyAndMaxQty; move.b d1,d7
            Expect(a.hud_ekeeke, "7e00 103c 00?? 4eb9 ???? ???? 1e01", "UpdateEkeEkeHUD");
            v.state.hud_item = B(a.hud_ekeeke + 5);
            // CheckPocketsTransform (mapload.asm): btst #b,(g_Flags+n).l; beq.s; lea table(pc),a0;
            // move.w (g_CurrentRoom).l,d0; moveq #count-1,d7; cmp.w (a0)+,d0; beq.s; dbf; move.w
            // #form,(Player_AnimCtrl).l; move.b #type,(Player_SpriteType).l; rts; move.w
            // #word,(Player_AnimCtrl).l; move.b #flags,(Player_AnimFlags).l; bclr #b,(g_Flags+n).l;
            // andi.b #mask,(g_LockPlayerActions).l; bsr.w LoadPlayerPalette; rts; then the table
            // (RoomsPocketsXformReversed), the moveq's count + 1 room words
            const uint32_t p = a.pockets_transform;
            Expect(p,
                   "0839 00?? 00ff 10?? 67?? 41fa ???? 3039 00ff 1204 7e?? b058 67?? 51cf fffa 33fc ???? 00ff 540a "
                   "13fc 00?? 00ff 543b 4e75 33fc ???? 00ff 540a 13fc 00?? 00ff 546f 08b9 00?? 00ff 10?? 0239 00?? 00ff 1153 "
                   "6100 ???? 4e75",
                   "CheckPocketsTransform");
            auto& pockets = v.state.pockets;
            pockets.flag = Flag(p + 2, p + 4, "CheckPocketsTransform");
            if (Flag(p + 0x42, p + 0x44, "CheckPocketsTransform") != pockets.flag || p + 0x0C + W(p + 0x0C) != p + 0x56)
            {
                throw std::runtime_error("CheckPocketsTransform: its bclr's flag or its table isn't as expected");
            }
            pockets.form = W(p + 0x20);
            pockets.sprite_type = B(p + 0x29);
            for (uint32_t i = 0; i <= B(p + 0x15); ++i)
            {
                pockets.revert_rooms.push_back(W(p + 0x56 + 2 * i));
            }
            pockets.revert_form = W(p + 0x32);
            pockets.revert_anim_flags = B(p + 0x3B);
            pockets.revert_locks_and = B(p + 0x4B);

            // LoadGame: tst.w (Player_X); bne.s; SetFlag; move.b #v,(g_Flags+n)
            Expect(a.loadgame_new, "4a79 00ff 5400 661a 08f9 00?? 00ff 10?? 13fc 00?? 00ff 10??", "LoadGame");
            v.new_game.flags_set = {Flag(a.loadgame_new + 10, a.loadgame_new + 12, "LoadGame")};
            v.new_game.flag_bytes = {{static_cast<uint16_t>(L(a.loadgame_new + 20) - G_FLAGS), B(a.loadgame_new + 19)}};
            // ClearGameData
            Expect(a.clear_game_data,
                   "33fc ???? 00ff 543e 33fc ???? 00ff 547e 33fc 0100 00ff 547c 4279 00ff 1bf0 4279 00ff 0fde 4279 00ff 0fe0 "
                   "4279 00ff 0fe2 41f9 00ff 1080 3e3c 003f 4218 51cf fffc 33fc ???? 00ff 1204 13fc 00?? 00ff 5400 "
                   "13fc 00?? 00ff 5401 13fc 00?? 00ff 5439 33fc ???? 00ff 5412 33fc ???? 00ff 12de 4e75",
                   "ClearGameData");
            v.new_game.health = W(a.clear_game_data + 2);
            v.new_game.max_health = W(a.clear_game_data + 10);
            v.new_game.location.room = W(a.clear_game_data + 66);
            v.new_game.location.position.x = B(a.clear_game_data + 75);
            v.new_game.location.position.y = B(a.clear_game_data + 83);
            v.new_game.location.position.z = W(a.clear_game_data + 98);
            // move.w #$00FE,(g_ControllerPlayback).l: the lock (else 0, no playback)
            v.new_game.controls_locked = W(a.clear_game_data + 106) == 0x00FE;
            // InitLoadGameState (mapload.asm), before every slot loads: move.b #n,(Player_SubX).l and
            // SubY, then move.w #$0000,(Player_AnimCtrl).l; rts. ClearGameData doesn't write them.
            Expect(a.init_load_game_sub, "13fc 00?? 00ff 5402 13fc 00?? 00ff 5403 33fc 0000 00ff 540a 4e75", "InitLoadGameState");
            v.new_game.location.position.sub_x = B(a.init_load_game_sub + 3);
            v.new_game.location.position.sub_y = B(a.init_load_game_sub + 11);
            // No code sets the facing: the blank save slot's RotationAndSize, 0 (data, not code)
            v.new_game.location.position.facing = Facing::NORTH_EAST;
            // The intro's end: the archive names CSA_0112 and CSA_0113 and reads the rest from their
            // steps (cutscenes/); the oracle reads their code
            v.new_game.intro_end.cutscenes = {0x112, 0x113};
            // CSA_0112: move.b #item,d0; jsr j_CheckAndConsumeItem
            Expect(a.csa_0112_consume, "103c 00?? 4eb9 ???? ????", "CSA_0112");
            v.new_game.intro_end.consume_item = B(a.csa_0112_consume + 3);
            // CSA_0112 before it: g_CurrentRoom and g_OriginalRoom, the player's place and facing,
            // FadeOutToDarkness, Friday's two states, WarpToRoomNoFade, the playback word
            const uint32_t warp = a.csa_0112_consume - 84;
            Expect(warp,
                   "33fc ???? 00ff 1204 33fc ???? 00ff 1206 33fc ???? 00ff 5400 33fc ???? 00ff 5402 0239 003f 00ff 5404 "
                   "0039 00?? 00ff 5404 4eb9 ???? ???? 13fc 00?? 00ff 114b 13fc 00?? 00ff 114d 4eb9 ???? ???? 33fc ???? 00ff 12de",
                   "CSA_0112");
            // The room the game proper's load leaves, where CSA_0112 put them (its steps set no Z:
            // they start from 0, as the archive's reader's do)
            StateLocation left;
            left.room = W(warp + 2);
            left.position.x = B(warp + 18);
            left.position.y = B(warp + 19);
            left.position.sub_x = B(warp + 26);
            left.position.sub_y = B(warp + 27);
            left.position.z = 0;
            left.position.facing = static_cast<Facing>(B(warp + 43) >> 6);
            v.new_game.intro_end.left = left;
            v.new_game.intro_end.original_room = W(warp + 10);
            v.new_game.intro_end.friday_current = B(warp + 57);
            v.new_game.intro_end.friday_next = B(warp + 65);
            v.new_game.intro_end.playback_word = W(warp + 78);
            // CSA_0113
            Expect(a.csa_0113,
                   "33fc ???? 00ff 1204 33fc ???? 00ff 5400 33fc ???? 00ff 5402 0239 003f 00ff 5404 0039 00?? 00ff 5404 "
                   "08b9 00?? 00ff 10?? 33fc ???? 00ff 5412",
                   "CSA_0113");
            StateLocation& end = v.new_game.intro_end.location;
            end.room = W(a.csa_0113 + 2);
            end.position.x = B(a.csa_0113 + 10);
            end.position.y = B(a.csa_0113 + 11);
            end.position.sub_x = B(a.csa_0113 + 18);
            end.position.sub_y = B(a.csa_0113 + 19);
            end.position.facing = static_cast<Facing>(B(a.csa_0113 + 35) >> 6);
            end.position.z = W(a.csa_0113 + 50);
            v.new_game.intro_end.flags_cleared = {Flag(a.csa_0113 + 42, a.csa_0113 + 44, "CSA_0113")};

            // InitialiseSprites (loadroomsprites.asm)
            // ... then jsr j_CheckIfLifestockSold; bcc.s _lsSoldChk; tst.w (DebugModeEnable).w; bmi.s
            // _setBehaviour; the beeps (move.w #29,d7; trap #0; dc.w SND_SwordHit; jsr
            // j_WaitUntilVBlank; dbf d7): the word the alarm tests is the header's at the tst.w's
            // absolute short address; the alarm's beeps the dbf count + 1, its sound the trap's word
            Expect(a.spawn_lifestock,
                   "0c00 00?? 66?? 0c79 ???? 00ff 547e 64?? 4eb9 0000 04a0 64?? 4a78 ???? 6b?? 3e3c ???? 4e40 ???? 4eb9 ???? ???? 51cf fff4",
                   "InitialiseSprites");
            v.hides.life_stock_item = B(a.spawn_lifestock + 3);
            v.hides.life_stock_max_health = W(a.spawn_lifestock + 8);
            v.state.debug_mode_enable = W(W(a.spawn_lifestock + 0x1A));
            v.life_stock_alarm_beeps = W(a.spawn_lifestock + 0x20) + 1;
            v.life_stock_alarm_sound = W(a.spawn_lifestock + 0x24);
            Expect(a.spawn_staircase, "0c79 ???? 00ff 1204 67??", "InitialiseSprites");
            v.hides.item_limit_exempt_room = W(a.spawn_staircase + 2);

            // LoadRoomMusic (mapload.asm)
            const uint32_t m = a.load_room_music;
            Expect(m, "0839 00?? 00ff 10?? 663e 1039 00ff 1140 4880 103b 0036 0c00 00?? 660e 0839 00?? 00ff 10?? 6704 103c 00?? "
                      "0c00 00?? 660e 0839 00?? 00ff 10?? 6704 103c 00?? 13c0",
                   "LoadRoomMusic");
            v.silent_while_flag = Flag(m + 2, m + 4, "LoadRoomMusic");
            v.swaps[0] = {B(m + 25), Flag(m + 30, m + 32, "LoadRoomMusic"), B(m + 41)};
            v.swaps[1] = {B(m + 45), Flag(m + 50, m + 52, "LoadRoomMusic"), B(m + 61)};
            return v;
        }

    private:
        static constexpr uint32_t G_FLAGS = 0xFF1000; // ram.inc:482
        std::vector<uint8_t> rom;
    };
}

#endif // _TESTS_STATE_ROM_ORACLE_H_
