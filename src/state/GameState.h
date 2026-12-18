#ifndef _GAME_STATE_H_
#define _GAME_STATE_H_

#include "FlagSet.h"
#include "Inventory.h"
#include "StateRules.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

// The player's progress, as the game saves it (the blocks SaveGameRamPtrs lists, savegame.asm),
// sized by the archive's rules, and the little the game keeps between rooms that it doesn't save
// (Transient). The game's routines that change it are GameRules'. The engine keeps one per assets
// source it loads (main's Init): nothing is shared between two.
//
// Not kept, because the game works it out again: the player's defence (UpdatePlayerDefence, from
// the armour worn, at every room load and every change of equipment: GameRules::PlayerDefence). Not
// kept yet, as nothing reads them: the attack strength (Player_AttackStrength), the clock
// (g_FrameCount...: play_frames counts the engine's frames), and the original room (g_OriginalRoom).
// That one is saved state, not RoomInfo::original of the room: SaveGameRamPtrs saves it, and the
// game writes it on its own (the warps' LookupWarpDestination, only when a WarpTbl entry matches;
// falls, ladders, _massanRescue, the debug menu, dialogue scripts, and the intro's CSA_0112, which
// leaves it ROOM_INTRO_5 when the game proper starts in room 148, which has no warps). It needs a
// field of its own before saves, the speakers' RoomDialogueTable lookup, shop prices or the island
// map read it.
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
    uint32_t play_frames = 0;

    // Kept between rooms but not saved
    struct Transient
    {
        uint16_t sword_charge = 0; // g_SwordChargeMeter, 0 to rules->sword_charge_full
        uint16_t temp_health = 0;  // Player_TempHealth: the health the dojo's duel parks
        // The inventory menu can't be opened (g_LockPlayerActions bit LPA_NO_MENU, lockactions.inc)
        bool menu_locked = false;
        bool operator==(const Transient&) const = default;
    } transient;

    // Every value above, and the rules' values (not which object holds them)
    bool operator==(const GameState& other) const;
};

#endif // _GAME_STATE_H_
