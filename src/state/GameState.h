#ifndef _GAME_STATE_H_
#define _GAME_STATE_H_

#include "FlagSet.h"
#include "Inventory.h"
#include "StateRules.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

// The player's progress, as the game saves it (the blocks SaveGameRamPtrs lists, savegame.asm),
// sized by the archive's rules, and the little the game keeps between rooms that it doesn't save
// (Transient). The game's routines that change it are GameRules'. The engine keeps one per assets
// source it loads (main's Init): nothing is shared between two.
//
// Not kept, because the game works it out again: the player's defence (UpdatePlayerDefence, from
// the armour worn, at every room load and every change of equipment: GameRules::PlayerDefence). Not
// kept yet, as nothing reads them: the attack strength (Player_AttackStrength) and the clock
// (g_FrameCount...: play_frames counts the engine's frames).
struct GameState
{
    // rules: not null, its hud_item and life_stock_item among its inventory_items
    // (std::invalid_argument). max_quantity: each item's maximum count (the archive's
    // EntityType::ItemProperties::max_quantity), as Inventory takes it.
    GameState(std::shared_ptr<const GameStateRules> rules, std::function<uint8_t(uint16_t item)> max_quantity);

    std::shared_ptr<const GameStateRules> rules;

    FlagSet flags;         // g_Flags, g_AdditionalFlags
    FlagSet chests;        // g_ChestOpenFlags
    FlagSet rooms_visited; // g_RoomVisitedFlags
    Inventory inventory;   // g_Inventory

    // The item worn in each slot, in the game's order (g_EquippedSword, g_EquippedArmour,
    // g_EquippedBoots, g_EquippedRing), or none: the game's 0 (no equipment's item id is 0)
    static constexpr std::size_t SWORD = 0, ARMOUR = 1, BOOTS = 2, RING = 3;
    std::array<std::optional<uint16_t>, 4> equipped;

    uint16_t gold = 0;       // g_Gold
    // Player_CurrentHealth and Player_MaxHealth, in the game's units: $100 a heart, and a heart more
    // shown for any part of one (GameRules::DisplayedHearts)
    uint16_t health = 0;
    uint16_t max_health = 0;
    // g_PlayerStatus: bits 0-4 the ailments (status.inc: STATUS_POISON 0, STATUS_CONFUSION 1,
    // STATUS_PARALYSIS 2, STATUS_CURSE 3, STATUS_NOHEAL 4), saved with the rest of the byte
    static constexpr int STATUS_NOHEAL = 4;
    uint8_t status = 0;
    // Where the player is: written when asked (GameRules::CaptureLocation), not as they move
    StateLocation location;
    // g_OriginalRoom: the room a room change asked for, before the story's variant replaced it
    // (CheckForRoomTransition), which the game finds a room's speakers by (RoomDialogueTable,
    // scriptfuncs_speaker.asm:157-160), and its shop prices and island map place. Saved
    // (SaveGameRamPtrs). Written only where the game writes it: RoomSession, as a warp whose
    // WarpTbl entry matched (LookupWarpDestination, roomwarps.asm:231), a pit, a platform or a
    // ladder (floortypes.asm:295, :320, :341) changes rooms; and main's debug flag toggle (as the
    // debug map menu, debugmenu.asm:272). A reload with no entry, a room entered from outside the
    // game, the menu's reload and a new game leave it as it was. Not RoomInfo::original, which
    // the table fixes per room (GetOriginalRoomNum): they differ where a warp leads into a variant
    // directly (187 to 186), or at the 660/661 cycle.
    uint16_t original_room = 0;
    uint32_t play_frames = 0;

    // The engine's own declared values, which the game hasn't: by key, "lua.<name>" for the
    // archive's Lua variables (lua/lua.yaml, docs/lua_api.md). A key that isn't there has its
    // declaration's initial value, so a new game starts with none. These are saved with the game.
    using Values = std::map<std::string, int64_t, std::less<>>;
    Values values;

    // Kept between rooms but not saved
    struct Transient
    {
        uint16_t sword_charge = 0; // g_SwordChargeMeter, 0 to rules->sword_charge_full
        uint16_t temp_health = 0;  // Player_TempHealth: the health the dojo's duel parks
        // The inventory menu can't be opened (g_LockPlayerActions bit LPA_NO_MENU, lockactions.inc)
        bool menu_locked = false;
        // Declared values (as values above) kept from the game's start, or a load, to its end; and
        // those back to their initial values as each room loads (GameRules::ClearRoomScratch)
        Values values;
        Values room_values;
        bool operator==(const Transient&) const = default;
    } transient;

    // Every value above, and the rules' values (not which object holds them)
    bool operator==(const GameState& other) const;
};

#endif // _GAME_STATE_H_
