#ifndef _TESTS_STATE_ASM_MODEL_H_
#define _TESTS_STATE_ASM_MODEL_H_

// The game's routines that read and change its state, transliterated from the disassembly
// (/home/hase/landstalker_disasm/code, US) onto a model of its RAM, as the state tests' oracle.
// Each keeps the 68000's widths (word adds wrap, byte compares are unsigned bytes) and the code's
// own operands and RAM addresses (as offsets into the blocks below), independently of the engine's
// GameState and its rules. File and line are cited at each routine.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace asm_model
{
    // ram.inc:482-486: g_Flags $FF1000 and g_AdditionalFlags $FF1020 ($20 bytes each), g_Inventory
    // $FF1040, g_ChestOpenFlags $FF1080, g_RoomVisitedFlags $FF10C0
    struct Ram
    {
        std::array<uint8_t, 0x40> flags{};     // g_Flags then g_AdditionalFlags
        std::array<uint8_t, 0x40> inventory{}; // g_Inventory (SaveGameRamPtrs saves $40 bytes)
        std::array<uint8_t, 0x64> visited{};   // g_RoomVisitedFlags
        uint16_t gold = 0;                     // g_Gold
        uint16_t health = 0;                   // Player_CurrentHealth
        uint16_t max_health = 0;               // Player_MaxHealth
        uint16_t temp_health = 0;              // Player_TempHealth
        uint16_t sword_charge = 0;             // g_SwordChargeMeter
        uint8_t status = 0;                    // g_PlayerStatus
        uint8_t lock = 0;                      // g_LockPlayerActions
        // ItemProperties' first byte for each item (GetItemProperties): max quantity in bits 0-3
        std::array<uint8_t, 0x40> item_properties{};
    };

    // SetFlag / ClearFlag / TestFlag (macros): bset/bclr/btst #(flag & 7),(g_Flags + (flag >> 3))
    inline bool TestFlag(const Ram& ram, uint16_t flag)
    {
        return (ram.flags[flag >> 3] >> (flag & 7)) & 1;
    }

    // scriptfuncs_items.asm:166-183 GetItemInventoryQty: d1 = the raw nibble
    inline uint16_t GetItemInventoryQty(const Ram& ram, uint16_t d0)
    {
        d0 &= 0x003F;               // andi.w #$003F,d0
        const bool odd = d0 & 1;    // asr.w #1,d0; bcc.s _giqEven
        d0 = static_cast<uint16_t>(d0 >> 1);
        uint8_t d1 = ram.inventory[d0];
        if (odd)
        {
            d1 = static_cast<uint8_t>(d1 >> 4); // lsr.b #4,d1
        }
        return d1 & 0x000F;         // andi.w #$000F,d1
    }

    // :186-204 UpdateItemQtyInInventory: store nibble d1
    inline void UpdateItemQtyInInventory(Ram& ram, uint16_t d0, uint16_t d1)
    {
        d0 &= 0x003F;
        const bool odd = d0 & 1;
        d0 = static_cast<uint16_t>(d0 >> 1);
        uint8_t byte = static_cast<uint8_t>(d1);
        if (odd)
        {
            ram.inventory[d0] &= 0x0F;              // andi.b #$0F,(a0,d0.w)
            byte = static_cast<uint8_t>(byte << 4); // lsl.b #4,d1
        }
        else
        {
            ram.inventory[d0] &= 0xF0; // andi.b #$F0,(a0,d0.w)
            byte &= 0x0F;              // andi.b #$0F,d1
        }
        ram.inventory[d0] |= byte;     // or.b d1,(a0,d0.w)
    }

    // :207-213 GetItemMaxQty
    inline int16_t GetItemMaxQty(const Ram& ram, uint16_t d0)
    {
        return ram.item_properties[d0 & 0x3F] & 0x000F;
    }

    // :47-66 GetItemQtyAndMaxQty: d1 = nibble - 1 (subq.w #1,d1), as a signed word
    inline int16_t GetItemQty(const Ram& ram, uint16_t d0)
    {
        return static_cast<int16_t>(GetItemInventoryQty(ram, d0) - 1);
    }

    // :69-83 SetItemQuantity
    inline void SetItemQuantity(Ram& ram, uint16_t d0, uint16_t d1)
    {
        int16_t d2 = static_cast<int8_t>(static_cast<uint8_t>(d1)); // move.b d1,d2; ext.w d2
        const int16_t max = GetItemMaxQty(ram, d0);                 // bsr.w GetItemMaxQty (d1)
        if (!(d2 <= max))                                           // cmp.w d1,d2; ble.s _sqStore
        {
            d2 = max;                                               // move.w d1,d2
        }
        d2 = static_cast<int16_t>(d2 + 1);                          // addq.w #1,d2
        UpdateItemQtyInInventory(ram, d0, static_cast<uint16_t>(d2));
    }

    // playerstats.asm:62-70 AddGold
    inline void AddGold(Ram& ram, uint16_t d0)
    {
        const uint32_t sum = static_cast<uint32_t>(ram.gold) + d0; // add.w d0,(g_Gold)
        ram.gold = static_cast<uint16_t>(sum);
        if (sum > 0xFFFF)                                          // bcc.s _goldHUD
        {
            ram.gold = 0xFFFF;                                     // move.w #$FFFF,(g_Gold)
        }
    }

    // :73-83 RemoveGold: carry set (false) if it can't be afforded
    inline bool RemoveGold(Ram& ram, uint16_t d0)
    {
        if (d0 > ram.gold) // cmp.w (g_Gold),d0; bhi.s _notEnough
        {
            return false;
        }
        ram.gold = static_cast<uint16_t>(ram.gold - d0);
        return true;
    }

    // :86-102 AddHealth (a5 = Player_X)
    inline void AddHealth(Ram& ram, uint16_t d0)
    {
        const uint32_t sum = static_cast<uint32_t>(d0) + ram.health; // add.w CurrentHealth(a5),d0
        uint16_t value = static_cast<uint16_t>(sum);
        if (sum > 0xFFFF || !(value <= ram.max_health))              // bcs.s _capMax; cmp.w; bls.s
        {
            value = ram.max_health;
        }
        ram.health = value;
    }

    // :105-116 RemoveHealth
    inline void RemoveHealth(Ram& ram, uint16_t d0)
    {
        const bool borrow = d0 > ram.health; // sub.w d0,CurrentHealth(a5); bcc.s
        ram.health = static_cast<uint16_t>(ram.health - d0);
        if (borrow)
        {
            ram.health = 0;                  // clr.w
        }
    }

    // :119-122 AddToMaxHealth
    inline void AddToMaxHealth(Ram& ram, uint16_t d0)
    {
        ram.max_health = static_cast<uint16_t>(ram.max_health + d0);
    }

    // scriptfuncs_items.asm:102-111 GetItem's _giNormal: any item but the Life Stock
    inline void GetItemNormal(Ram& ram, uint16_t d0)
    {
        int16_t d1 = GetItemQty(ram, d0);  // bsr.s GetItemQtyAndMaxQty
        if (d1 < 0)                        // tst.w d1; bge.s _giAdd
        {
            d1 = 0;                        // clr.w d1
        }
        d1 = static_cast<int16_t>(d1 + 1); // addq.w #1,d1
        SetItemQuantity(ram, d0, static_cast<uint16_t>(d1));
    }

    // :89-119 GetItem. sold: the flag SetLifestockSoldFlag would set (lifestockflags.asm:4-41, the
    // room's LifestockSoldFlags entry), nullopt with no entry.
    constexpr uint8_t ITM_LIFESTOCK = 0x3E; // items.inc
    inline void GetItem(Ram& ram, uint16_t d0, std::optional<uint16_t> sold)
    {
        if (static_cast<uint8_t>(d0) != ITM_LIFESTOCK) // cmpi.b #ITM_LIFESTOCK,d0; bne.s _giNormal
        {
            GetItemNormal(ram, d0);
            return;
        }
        AddToMaxHealth(ram, 0x0100); // move.w #$0100,d0; jsr j_AddToMaxHealth
        AddHealth(ram, 0x0100);      // move.w #$0100,d0; jsr j_AddHealth
        if (sold)                    // jsr j_SetLifestockSoldFlag
        {
            ram.flags[*sold >> 3] |= static_cast<uint8_t>(1 << (*sold & 7));
        }
    }

    // playeractions.asm:930-946 (a chest's Life Stock, _chLifestock): the two gains, no GetItem
    inline void ChestLifestock(Ram& ram)
    {
        AddToMaxHealth(ram, 0x0100);
        AddHealth(ram, 0x0100);
    }

    // scriptfuncs_items.asm:122-137 CheckAndConsumeItem: returns whether one was taken
    inline bool CheckAndConsumeItem(Ram& ram, uint16_t d0)
    {
        int16_t d1 = GetItemQty(ram, d0);
        if (d1 < 0) // tst.w d1; bge.s _cciCheck
        {
            d1 = 0; // clr.w d1
        }
        const bool taken = d1 > 0; // ble.s _cciStore
        if (taken)
        {
            d1 = static_cast<int16_t>(d1 - 1); // subq.w #1,d1
        }
        SetItemQuantity(ram, d0, static_cast<uint16_t>(d1));
        return taken;
    }

    // :140-152 GetRemainingItemAllowedCount: d1 = max - owned (a word)
    inline int16_t GetRemainingItemAllowedCount(const Ram& ram, uint16_t d0)
    {
        int16_t d2 = GetItemQty(ram, d0); // move.w d1,d2; bge.s _graMax
        if (d2 < 0)
        {
            d2 = 0;
        }
        return static_cast<int16_t>(GetItemMaxQty(ram, d0) - d2); // sub.w d2,d1
    }

    // scriptfuncs_debugitems.asm:5-18 DebugGetAllItems
    inline void DebugGetAllItems(Ram& ram)
    {
        for (int d0 = 0x3F; d0 >= 0; --d0) // move.w #$003F,d0 ... dbf
        {
            if (GetItemMaxQty(ram, static_cast<uint16_t>(d0)) != 0) // beq.s _dgaiNext
            {
                SetItemQuantity(ram, static_cast<uint16_t>(d0), 9); // moveq #9,d1
            }
        }
    }

    // mapload.asm:157-165 LoadRoom_0's first steps, with CheckTempHealthRestore (:264-275) and
    // SetRoomVisited (:248-259). visit_bit: the room's RoomVisitedFlagLookup entry.
    constexpr uint8_t FLAGBYTE_SCRATCH = 0x01; // flags.inc:764
    constexpr int STATUS_NOHEAL = 4;           // status.inc
    constexpr int LPA_NO_MENU = 2;             // lockactions.inc:8
    inline void LoadRoom0Bookkeeping(Ram& ram, uint16_t visit_bit)
    {
        ram.flags[FLAGBYTE_SCRATCH] = 0;      // clr.b (g_Flags+FLAGBYTE_SCRATCH)
        // ClearFlag FLAG_FAHL_DUEL_ACTIVE: 08b9 0007 00ff1005 (bclr #7,$FF1005); beq.s _thrDone
        const bool was_set = ram.flags[0x05] & 0x80;
        ram.flags[0x05] &= 0x7F;
        if (was_set)
        {
            ram.status &= static_cast<uint8_t>(~(1 << STATUS_NOHEAL)); // bclr #STATUS_NOHEAL,(g_PlayerStatus)
            ram.lock &= static_cast<uint8_t>(~(1 << LPA_NO_MENU));     // bclr #LPA_NO_MENU,(g_LockPlayerActions)
            ram.health = ram.temp_health;                             // move.w (Player_TempHealth),(Player_CurrentHealth)
        }
        // SetRoomVisited: andi.b #7,d1; lsr.w #3,d2; bset d1,(a0,d2.w)
        ram.visited[visit_bit >> 3] |= static_cast<uint8_t>(1 << (visit_bit & 7));
    }

    // mapload.asm:302-327 LoadRoomMusic, US bytes (2.4 of the brief): nullopt when it returns
    // without starting a track (g_BGM unchanged)
    inline std::optional<uint8_t> LoadRoomMusic(const Ram& ram, const std::vector<uint8_t>& lut, uint8_t bgm)
    {
        if (ram.flags[0x27] & (1 << 3)) // 0839 0003 00ff1027: btst #3,($FF1027); bne _musicDone
        {
            return std::nullopt;
        }
        uint8_t d0 = lut.at(bgm);       // move.b RoomMusicLUT(pc,d0.w),d0
        if (d0 == 0x23 && (ram.flags[0x02] & (1 << 5))) // cmpi.b #$23; btst #5,($FF1002)
        {
            d0 = 0x24;
        }
        if (d0 == 0x13 && (ram.flags[0x28] & (1 << 4))) // cmpi.b #$13; btst #4,($FF1028)
        {
            d0 = 0x12;
        }
        return d0;                      // move.b d0,(g_BGM)
    }

    // inventorymenu.asm:79-92 UpdatePlayerDefence and ArmourDefence (damage.inc)
    constexpr uint8_t ITM_STEELBREAST = 9; // items.inc (SPR_STEELBREAST - ITEMS_BEGIN)
    inline uint16_t UpdatePlayerDefence(uint8_t equipped_armour)
    {
        static constexpr std::array<uint16_t, 5> ARMOUR_DEFENCE = {0x0100, 0x00E6, 0x00CC, 0x00B3, 0x0080};
        uint8_t d0 = static_cast<uint8_t>(equipped_armour - ITM_STEELBREAST); // subi.b #ITM_STEELBREAST,d0
        d0 = static_cast<uint8_t>(d0 + 1);                                    // addq.b #1,d0
        if (!(d0 < 5))                                                        // cmpi.b #5,d0; bcs.s
        {
            d0 = 0;
        }
        return ARMOUR_DEFENCE[d0];
    }

    // inventorymenu.asm:105-120 _reequipSlot for the sword's slot: the charge after storing d1
    inline uint16_t ReequipSword(uint16_t charge, uint8_t equipped, uint8_t chosen)
    {
        return equipped == chosen ? charge : 0; // cmp.b (a0),d1; beq.s _rsStore; clr.w (g_SwordChargeMeter)
    }

    // systemutil.asm:5-45 ConvertToBase10: ten digit bytes (digit + 1), leading zeros cleared to 0
    inline std::array<uint8_t, 10> ConvertToBase10(uint32_t d7)
    {
        static constexpr std::array<uint32_t, 10> POWERS = {1000000000, 100000000, 10000000, 1000000, 100000,
                                                            10000,      1000,      100,      10,      1};
        std::array<uint8_t, 10> digits{};
        for (std::size_t i = 0; i < POWERS.size(); ++i)
        {
            uint8_t d6 = 0;
            for (;;) // _divLoop: addq.w #1,d6; sub.l (a5),d7; bcc.s
            {
                ++d6;
                const bool borrow = POWERS[i] > d7;
                d7 -= POWERS[i];
                if (borrow)
                {
                    break;
                }
            }
            digits[i] = d6;
            d7 += POWERS[i]; // add.l (a5)+,d7
        }
        for (std::size_t i = 0; i < 9 && digits[i] == 1; ++i) // _zeroLoop: cmpi.b #1; clr.b; dbf d6 (9)
        {
            digits[i] = 0;
        }
        return digits;
    }

    // The HUD's numbers (hud.asm: RefreshGoldHUD :411-432 from g_Base10Digit5, 4 digits;
    // UpdateCurrentHealthHUD/UpdateMaxHealthHUD :76-118 from Digit7, 2; UpdateEkeEkeHUD :389-408
    // from Digit8, 1): tst.b (a0)+ on the digit before the shown ones, and if it isn't blank, each
    // shown one set to $0A ("9"). The value the shown digits read as (a blank as 0).
    inline unsigned HudNumber(uint32_t value, unsigned shown)
    {
        std::array<uint8_t, 10> digits = ConvertToBase10(value);
        const std::size_t first = 10 - shown;
        if (digits[first - 1] != 0)
        {
            for (std::size_t i = first; i < 10; ++i)
            {
                digits[i] = 0x0A;
            }
        }
        unsigned number = 0;
        for (std::size_t i = first; i < 10; ++i)
        {
            number = number * 10 + (digits[i] ? digits[i] - 1u : 0u);
        }
        return number;
    }

    // hud.asm:99-108 UpdateCurrentHealthHUD (and InitHeartHUD :130-142): the hearts a health shows
    inline unsigned HeartsShown(uint16_t health)
    {
        uint32_t d7 = health;                                    // moveq #0,d7; move.w health,d7
        if (d7 != 0)                                             // beq.s
        {
            d7 = (d7 & 0xFFFF0000) | static_cast<uint16_t>(d7 + 0x0100); // addi.w #$0100,d7
        }
        return static_cast<uint16_t>(d7) >> 8;                   // lsr.w #8,d7
    }

    // hud.asm:446-452 RefreshSwordChargeHUD: the meter's level (move.b (g_SwordChargeMeter),d0: the
    // word's high byte)
    inline unsigned SwordChargeLevel(uint16_t meter)
    {
        return meter >> 8;
    }

    // loadroomsprites.asm:135-190 (InitialiseSprites' item checks) on a room's sprite table, filled
    // in order. Each slot as the game has written it by then: its X, SpriteGraphic, and
    // GoldOrChestContents.
    struct Sprite
    {
        uint8_t type = 0;      // The room table's sprite type (data[5])
        uint8_t graphic = 0;   // A non-item's graphic (SpriteGfxIdxLookup)
        uint8_t contents = 0;  // A non-item's GoldOrChestContents (a chest's contents)
        uint8_t x = 0x10;
    };
    struct SpawnContext
    {
        uint16_t room = 0;                    // g_CurrentRoom
        std::optional<uint16_t> lifestock;    // The room's LifestockSoldFlags entry (byte * 8 + bit)
        uint16_t debug_mode_enable = 0xFFFF;  // The ROM header's DebugModeEnable (every release's $FFFF)
    };
    constexpr uint8_t SPRITE_B_ITEM = 0x23;    // sprites.inc:36 SpriteB_Item
    constexpr uint16_t ROOM_PALACE_STAIRCASE = 0x1A5;
    // Returns the SND_SwordHit beeps it played (each with a WaitUntilVBlank: a frame each).
    inline int InitialiseSpriteItems(const Ram& ram, const SpawnContext& context, std::vector<Sprite>& table)
    {
        int beeps = 0;
        for (std::size_t slot = 0; slot < table.size(); ++slot)
        {
            Sprite& a1 = table[slot];
            uint8_t d0 = a1.type;
            if (d0 < 0xC0) // cmpi.b #$C0,d0; bcs.w _npcSprite
            {
                continue; // (its graphic and contents are as given)
            }
            a1.graphic = d0;                      // move.b d0,SpriteGraphic(a1)
            d0 = static_cast<uint8_t>(d0 - 0xC0); // subi.b #$C0,d0
            a1.contents = d0;                     // move.b d0,GoldOrChestContents(a1)
            if (d0 == ITM_LIFESTOCK)
            {
                bool hide = ram.max_health >= 0x62FF;          // cmpi.w #$62FF,(Player_MaxHealth); bcc
                if (!hide && context.lifestock)                // CheckIfLifestockSold: bcs (no entry) keeps it
                {
                    hide = TestFlag(ram, *context.lifestock);  // _lsSoldChk: beq keeps it
                }
                else if (!hide && static_cast<int16_t>(context.debug_mode_enable) >= 0) // tst.w (DebugModeEnable).w; bmi.s _setBehaviour
                {
                    for (int d7 = 29; d7 >= 0; --d7)           // move.w #29,d7 ... dbf d7,_lsBeepLoop
                    {
                        ++beeps;                               // trap #0 SND_SwordHit; jsr j_WaitUntilVBlank
                    }
                }
                if (hide)
                {
                    a1.x = 0x7F;                               // _hideLifestock
                }
            }
            else
            {
                const auto d1 = static_cast<uint8_t>(GetRemainingItemAllowedCount(ram, d0));
                uint8_t d2 = 0;
                if (context.room != ROOM_PALACE_STAIRCASE) // cmpi.w #ROOM_PALACE_STAIRCASE; beq _itemCounted
                {
                    for (std::size_t a0 = 0; a0 < slot; ++a0) // _countItems
                    {
                        if (table[a0].contents == d0 && table[a0].graphic == SPRITE_B_ITEM)
                        {
                            ++d2; // addq.b #1,d2
                        }
                    }
                    if (!(d1 > d2)) // cmp.b d2,d1; bhi.s _itemCounted
                    {
                        a1.x = 0x7F;
                    }
                }
            }
            a1.graphic = SPRITE_B_ITEM; // _setItemAnim: move.b #SpriteB_Item,SpriteGraphic(a1)
        }
        return beeps;
    }

    // The locked doors' tables (roomspriteflags.asm's LockedDoorSpriteFlags, mapflagchanges.asm's
    // LockedDoorGfxSwapFlags): 4-byte entries {room.w, flag byte.b, b3.b}, ended by a negative room
    // word. LockedDoorSpriteFlags' b3: the flag bit (top 3 bits) | the sprite index (low 5 bits);
    // LockedDoorGfxSwapFlags': the swap id (bits 3-6) | the flag bit (low 3 bits), a negative flag
    // byte "always".
    struct FlagTableEntry
    {
        uint16_t room = 0;
        uint8_t flag_byte = 0;
        uint8_t b3 = 0;
    };
    // FindNextRoomFlagMatch (roomspriteflags.asm:263-290) from entry start: carry and the entry's
    // index (d0 = the flag bit, d1 = the flag byte, d2 = the sprite's offset), or nullopt
    struct FlagMatch
    {
        std::size_t index = 0;
        uint8_t bit = 0;           // d0: move.b 3(a0),d0; lsr.b #5,d0
        uint16_t byte = 0;         // d1: clr.w d1; move.b 2(a0),d1
        uint16_t sprite_offset = 0; // d2: andi.w #$001F,d2; lsl.w #7,d2
    };
    inline std::optional<FlagMatch> FindNextRoomFlagMatch(const std::vector<FlagTableEntry>& table, uint16_t current_room,
                                                          std::size_t start = 0)
    {
        for (std::size_t i = start; i < table.size(); ++i)
        {
            const FlagTableEntry& e = table[i];
            if (e.room & 0x8000) // move.w (a0),d1; bmi.s _fnNoMatch
            {
                return std::nullopt;
            }
            if (e.room == current_room) // cmp.w d0,d1; bne.s _fnNext
            {
                return FlagMatch{i, static_cast<uint8_t>(e.b3 >> 5), e.flag_byte, static_cast<uint16_t>((e.b3 & 0x1F) << 7)};
            }
        }
        return std::nullopt;
    }
    // A flag of the model's RAM by byte and bit, the bytes past g_AdditionalFlags read as clear (the
    // tests keep the tables' flags inside it)
    inline bool TestFlagByte(const Ram& ram, uint16_t byte, uint8_t bit)
    {
        return byte < ram.flags.size() && ((ram.flags[byte] >> (bit & 7)) & 1);
    }
    // CheckUnlockDoor (:230-241): the carry
    inline bool CheckUnlockDoor(const Ram& ram, const std::vector<FlagTableEntry>& table, uint16_t current_room)
    {
        const auto match = FindNextRoomFlagMatch(table, current_room); // bcc.s _cudNotLocked
        return match && !TestFlagByte(ram, match->byte, match->bit);  // btst d0,(a1,d1.w); bne.s _cudNotLocked
    }
    // UnlockDoorTileSwap's scan (mapflagchanges.asm:250-266) with d2 PostUseKey's (ground type & $3F,
    // subi.b #FLOOR_LOCKED_DOOR): the entry it sets the flag of and swaps, or nullopt (_ldDone)
    inline std::optional<std::size_t> UnlockDoorTileSwapEntry(const std::vector<FlagTableEntry>& table, uint16_t current_room,
                                                              uint8_t d2)
    {
        d2 = static_cast<uint8_t>(d2 << 3); // lsl.b #3,d2
        d2 = static_cast<uint8_t>(d2 + 8);  // addq.b #8,d2
        for (std::size_t i = 0; i < table.size(); ++i)
        {
            const FlagTableEntry& e = table[i];
            if (e.room & 0x8000) // bmi.s _ldDone
            {
                return std::nullopt;
            }
            if (e.room == current_room && static_cast<uint8_t>(e.b3 & 0x78) == d2) // andi.b #$78,d0; cmp.b d0,d2
            {
                return i;
            }
        }
        return std::nullopt;
    }
}

#endif // _TESTS_STATE_ASM_MODEL_H_
