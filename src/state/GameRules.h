#ifndef _GAME_RULES_H_
#define _GAME_RULES_H_

#include "EquipmentRules.h"
#include "GameState.h"
#include "RoomGraphics.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

// The game's routines that change its state, each as the game does it (the routine is named, with
// its file in the disassembly). Values the game's code keeps come from the state's rules
// (GameStateRules), so that each release's are its own.
namespace GameRules
{
    // A new game (LoadGame, mapload.asm, for an empty save slot: an erased slot holds zeros, then
    // SetFlag FLAG_INTRO_IN_PROGRESS, the chicken toss's best round, and ClearGameData's health and
    // place). The rules' values, in the game's order: flags_set, then flag_bytes.
    GameState NewGame(std::shared_ptr<const GameStateRules> rules, const NewGameRules& new_game,
                      std::function<uint8_t(uint16_t item)> max_quantity);
    // What a game's load does to the combat RAM (GameState::Transient::Combat) and the player's
    // appearance (Transient::look) before the save's blocks are read in: all of it 0. The RAM is cleared from g_Pal0Base up at power on and at a
    // game over (ResetVDPAndClearRAM, startup.asm), which is how the title screen and its save-select
    // screen are reached, and LoadGame's InitLoadGameState (mapload.asm:95-119) clears the player's
    // struct (Player_AttackStrength in it), g_PlayerPendingHit, g_PlayerHurtTimer and
    // g_PlayerAnimation again. A new game (NewGame) starts with it 0 too. Only those: the
    // RAM clear also zeroes the rest of what isn't saved (g_SwordChargeMeter, say), which a save
    // system loading a game must zero as well.
    void InitLoadGameState(GameState& state);
    // What the intro's end changes, which the engine doesn't play (CSA_0112 then CSA_0113,
    // dialogueactions.asm): the item consumed (left carried with none), the flags cleared, the
    // place the game starts in, g_OriginalRoom and Friday's state (each the intro's end's, if it
    // sets one). The game proper's start in that place is GameStart.h's.
    void ApplyIntroEnd(GameState& state, const NewGameRules& new_game);

    // AddGold (playerstats.asm): saturates at the rules' gold_limit (the game's add.w; bcc; move.w
    // #$FFFF on a carry: the same for its $FFFF)
    void AddGold(GameState& state, uint16_t amount);
    // RemoveGold: false, and nothing taken, if there isn't that much (cmp.w; bhi _notEnough)
    bool RemoveGold(GameState& state, uint16_t amount);
    // AddHealth: up to max_health, which it also gives on a 16-bit carry (bcs _capMax)
    void AddHealth(GameState& state, uint16_t amount);
    // RemoveHealth: down to 0 (sub.w; bcc; clr.w)
    void RemoveHealth(GameState& state, uint16_t amount);
    // AddToMaxHealth: a plain add.w, which wraps at 16 bits, as the game's (it never gets there: a
    // Life Stock no longer shows from 99 hearts, ItemHideRules::life_stock_max_health)
    void AddToMaxHealth(GameState& state, uint16_t amount);

    // A Life Stock's gain: max_health (AddToMaxHealth), then health (AddHealth). Nothing goes in the
    // inventory, and no sold flag is set.
    struct LifeStockGains
    {
        uint16_t max_health = 0;
        uint16_t health = 0;
    };
    void GainLifeStock(GameState& state, const LifeStockGains& gains);
    // GetItem's: the rules' life_stock_max_health_gain and life_stock_health_gain. A chest's Life
    // Stock (_chLifestock, playeractions.asm:931-946) has its own code and operands (ActionRules::
    // Chest::max_health_gain and health_gain, PlayerActions' chest), and never calls GetItem, so
    // it sets no sold flag.
    void GainLifeStock(GameState& state);
    // GetItem (scriptfuncs_items.asm), as shops and scripts give items: the rules' Life Stock gains
    // (GainLifeStock), then sets the room's sold flag (SetLifestockSoldFlag: the loaded room's
    // RoomInfo::lifestock_flag, nullopt when it has none, which does nothing); any other item,
    // Inventory::Add
    void GiveItem(GameState& state, uint16_t item, std::optional<uint16_t> life_stock_sold_flag);

    // What every room load of the game does to the room's own state first (LoadRoom_0,
    // mapload.asm:161, in every release): clears the scratch flag byte (clr.b
    // (g_Flags+FLAGBYTE_SCRATCH)), so no scratch flag of the room left is seen by the next; with it
    // the engine's room-lifetime values go (transient.room_values: back to their declared initial
    // values). The game's own debug room loaders do it too, as they go through LoadRoom_0: the
    // controller-2 next-room warp (debugcheats.asm:55-79) and the debug menu's map and flag warps
    // (debugmenu.asm:277, :375).
    void ClearRoomScratch(GameState& state);

    // What LoadRoom_0 (mapload.asm) does to the state as a room loads, in the game's order:
    // ClearRoomScratch; if the duel flag was set (CheckTempHealthRestore: ClearFlag; beq), clears it
    // and the no-heal status bit, unlocks the menu and restores the health parked in temp_health
    // (nothing at all when it was clear); then sets the room's visited bit, if it has one
    // (SetRoomVisited). Not on LoadRoom's reload of the same room (after the menu), which does none
    // of this.
    void OnRoomLoad(GameState& state, std::optional<uint16_t> visit_flag);

    // What InitPlayerForRoom (mapload.asm:351-434), which LoadRoom_0 runs once the room's map is
    // loaded, does to the player's appearance (Transient::look). First CheckPocketsTransform, by the
    // rules' pockets: while its flag is set the player is Pockets in every room, put on again as each
    // loads; but in one of its revert rooms they are Nigel again, the flag cleared and the actions
    // unlocked. Then the reset's clear of SpriteType. AnimFlags is written only by the revert, so a
    // loaded game's Pockets has Nigel's (0). room: the room loaded (g_CurrentRoom). True if it loaded
    // the player's palette (LoadPlayerPalette). Not on LoadRoom's reload (after the menu).
    bool InitPlayerForRoomLook(GameState& state, uint16_t room);

    // Write where the player is into the state (it isn't kept as they move): before it is dumped
    void CaptureLocation(GameState& state, uint16_t room, const EntityPosition& position);

    // The player's defence (Player_Defence: the damage they take is multiplied by it / 256), from the
    // armour worn (UpdatePlayerDefence, inventorymenu.asm), as the game works it out at each room
    // load and change of equipment
    uint16_t PlayerDefence(const GameState& state, const EquipmentRules& equipment);

    // The equipment the menu leaves (its _reequipSlot loop, inventorymenu.asm): each slot stored, and
    // a change of sword empties the sword's charge (clr.w (g_SwordChargeMeter))
    void Equip(GameState& state, const std::array<std::optional<uint16_t>, 4>& equipped);

    // The items InitialiseSprites (loadroomsprites.asm) hides as a room loads, by moving them off the
    // map (move.b #$7F,X(a1): their X only), from the entity spawn rules (the archive's
    // entities/spawn_rules.yaml, which the game keeps in its code)
    struct ItemHideRules
    {
        uint16_t life_stock_item = 0;       // cmpi.b #ITM_LIFESTOCK,d0
        uint16_t life_stock_max_health = 0; // cmpi.w #$62FF,(Player_MaxHealth); bcc _hideLifestock
        uint16_t item_limit_exempt_room = 0; // cmpi.w #ROOM_PALACE_STAIRCASE,(g_CurrentRoom); beq
    };
    struct ItemHides
    {
        std::vector<bool> parked_x; // For each entity given: moved off the map (its X)
        // A Life Stock was placed in a room with no sold flag (life_stock_flag nullopt): the game
        // keeps it (CheckIfLifestockSold's carry: LifestockSoldFlags has no entry for the room)
        bool life_stock_without_flag = false;
        // Of those, the Life Stocks that sound the alarm: each one without a sold flag while the
        // state's rules' debug_mode_enable isn't negative (tst.w (DebugModeEnable).w; bmi.s
        // _setBehaviour, loadroomsprites.asm:147-148), which no release's is ($FFFF): its
        // _lsBeepLoop then beeps and waits a frame, the spawn rules' life_stock_alarm_beeps times,
        // before the next sprite. The hides are the same either way.
        int life_stock_alarms = 0;
    };
    // items: the room's entities in its order, each its item id (its type less the spawn rules'
    // first_item_type) if it is an item, else nullopt. room: the room loaded (g_CurrentRoom), whose
    // RoomInfo::lifestock_flag is lifestock_flag.
    //   A Life Stock is hidden once max_health reaches life_stock_max_health, or when the room's sold
    // flag is set; with no sold flag it stays, and sounds the alarm only in the game's debug mode
    // (life_stock_alarms, from state.rules). Any other item is hidden (but in item_limit_exempt_room) unless the player can
    // carry more of it than the room has placed before it, hidden ones included (GetRemainingItem-
    // AllowedCount; bhi): so an item at its maximum doesn't show, and of two with one more allowed
    // only the first does.
    //   The game counts the earlier entities drawn with the item sprite whose contents are the item:
    // only items are (the archive check asserts no other entity type uses that sprite). The game's
    // count is a byte, and wraps past 255 entities; here it doesn't.
    ItemHides LoadTimeItemHides(const GameState& state, const ItemHideRules& rules, uint16_t room,
                                const std::vector<std::optional<uint16_t>>& items, std::optional<uint16_t> lifestock_flag);

    // The locked doors (roomspriteflags.asm, mapflagchanges.asm), which the Key opens (ItemUseKey,
    // itemuse2.asm, and PostUseKey, itempostuse.asm) and the room load keeps open
    // (CheckLockedDoorSpriteFlags, CheckTileSwapFlags). The flags are tested as FlagSet's, which
    // throws for one past the state's (a table's flag reaches 2047; the game reads past g_Flags for
    // those, which no release's door does).
    //
    // A sprite door's entry (LockedDoorSpriteFlags): the room's first, or nullptr if it has none.
    // FindNextRoomFlagMatch stops at the first entry for the room, so a later one is never read.
    const RoomEntityFlags::FlagEntity* FirstLockedDoor(const RoomEntityFlags& room);
    // CheckUnlockDoor (roomspriteflags.asm:230-241): the room has a sprite door (its first entry)
    // and its flag is clear, so the Key can open it (the carry)
    bool CheckUnlockDoor(const RoomEntityFlags& room, const FlagSet& flags);
    // CheckIfRoomIsLit (itemuse1.asm), the Lantern's test and a room load's (SetRoomPal): the room isn't
    // one of LightableRooms, or its flag there (RoomInfo::lantern_flag) is clear, or set: the room is
    // shown in its lit palette
    enum class Lantern
    {
        NONE,
        UNLIT,
        LIT
    };
    Lantern CheckIfRoomIsLit(std::optional<uint16_t> lantern_flag, const FlagSet& flags);
    // The id a tile-swap door's entry is found by (the table's byte 3 & $78): its swap's trigger
    // plus 1, times 8, in four bits (LoadTileSwap's subi.b #$08 undone: RoomTileSwapFlags::Entry)
    constexpr uint8_t TileSwapFlagId(uint8_t trigger)
    {
        return static_cast<uint8_t>(((trigger + 1) << 3) & 0x78);
    }
    // UnlockDoorTileSwap's scan (mapflagchanges.asm:250-266): the room's first LockedDoorGfxSwapFlags
    // entry whose id (TileSwapFlagId) is id (cmp.b), or nullptr: then it does nothing at all
    const RoomTileSwapFlags::Entry* FindLockedDoorTileSwap(const RoomTileSwapFlags& room, uint8_t id);
    // The id PostUseKey looks for (subi.b #FLOOR_LOCKED_DOOR,d2, then UnlockDoorTileSwap's lsl.b #3
    // and addq.b #8), from the player's ground type (& $3F) and the floor type of the first door
    // (base, the data's): bytes, so that a ground type outside the doors' gives an id that matches
    // no entry (bit 7 set, or bits the table's & $78 never has), as the game's does
    constexpr uint8_t LockedDoorSwapId(uint8_t ground_type, uint8_t base)
    {
        return static_cast<uint8_t>(static_cast<uint8_t>(static_cast<uint8_t>(ground_type - base) << 3) + 8);
    }

    // The hearts the HUD shows for a health or maximum (UpdateCurrentHealthHUD, InitHeartHUD,
    // hud.asm): 0 for 0, else (health + $100) >> 8, the add a 16-bit addi.w, which wraps from $FF00
    // as the game's does
    unsigned DisplayedHearts(uint16_t health);
    // A number as the HUD shows it in a number of digits (RefreshGoldHUD: 4, the hearts: 2,
    // UpdateEkeEkeHUD: 1): all nines once it needs more (ConvertToBase10, systemutil.asm, then the
    // next digit up tested and the shown ones set to 9)
    unsigned SaturateDigits(unsigned value, unsigned digits);
    // The sword charge meter's level (RefreshSwordChargeHUD: its high byte, 0 to the full charge's)
    unsigned SwordChargeLevel(const GameState& state);
    // The same as a fraction of full, 0 to 1
    double SwordChargeFraction(const GameState& state);
}

#endif // _GAME_RULES_H_
