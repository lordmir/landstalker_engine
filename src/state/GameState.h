#ifndef _GAME_STATE_H_
#define _GAME_STATE_H_

#include "FlagSet.h"
#include "Inventory.h"
#include "PlayerLook.h"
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
// kept yet, as nothing reads it: the clock (g_FrameCount...: play_frames counts the engine's
// frames).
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
    static constexpr int STATUS_CURSE = 3;
    uint8_t status = 0;
    // g_LockPlayerActions' bits (lockactions.inc: LPA_NO_PICKUP 0, LPA_NO_ATTACK 1, LPA_NO_MENU 2), kept
    // as Transient's pickup_locked, attack_locked and menu_locked
    static constexpr uint8_t LOCK_PICKUP = 1;
    static constexpr uint8_t LOCK_ATTACK = 2;
    static constexpr uint8_t LOCK_MENU = 4;
    // Where the player is: written when asked (GameRules::CaptureLocation), not as they move
    StateLocation location;
    // g_OriginalRoom: the room a room change asked for, before the story's variant replaced it
    // (CheckForRoomTransition), which the game finds a room's speakers by (RoomDialogueTable,
    // scriptfuncs_speaker.asm:157-160), and its shop prices and island map place. Saved
    // (SaveGameRamPtrs). Written only where the game writes it: RoomSession, as a warp whose
    // WarpTbl entry matched (LookupWarpDestination, roomwarps.asm:231), a pit, a platform or a
    // ladder (floortypes.asm:295, :320, :341) changes rooms; and main's debug flag toggle and room
    // keys (as the debug map menu, debugmenu.asm:272). A reload with no entry, a room entered from
    // outside the game, the menu's reload and a new game leave it as it was. Not RoomInfo::original, which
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
        // g_ItemBeingUsed: the item UseItem ran last, bit 7 set when its handler armed the post-use
        // pass (ReturnSuccessAndEnablePostUse), which RunItemPostUse matches after the menu's close
        uint8_t item_being_used = 0;
        // The inventory menu can't be opened (g_LockPlayerActions bit LPA_NO_MENU, lockactions.inc)
        bool menu_locked = false;
        // The action button can't pick up (LPA_NO_PICKUP: chests and talk still work) or swing the
        // sword (LPA_NO_ATTACK); only cutscene actions set them (dialogueactions.asm), which aren't
        // run yet
        bool pickup_locked = false;
        bool attack_locked = false;
        // Declared values (as values above) kept from the game's start, or a load, to its end; and
        // those back to their initial values as each room loads (GameRules::ClearRoomScratch)
        Values values;
        Values room_values;

        // The combat RAM (design CB1): kept from frame to frame and room to room, none of it saved
        // but Player_AttackStrength, all of it 0 as a game starts or loads (GameRules::
        // InitLoadGameState). Nothing reads it yet: the routines that do come with combat.
        struct Combat
        {
            uint8_t hurt_timer = 0;        // g_PlayerHurtTimer: the frames since a hit, 0 none
            uint8_t special_animation = 0; // g_PlayerAnimation: the collapse's count, 0 none
            // The player's pending hit, as the game keeps it until ProcessPlayerDamage (or
            // PlayerDeath, or a cutscene) takes it: g_PlayerPendingHit (code: $80 a contact, $40 |
            // its direction a hostile mover's, 0 none) and Player_AttackStrength (strength, the last
            // writer's, a strength of 0 too). The game saves the strength (SaveGameRamPtrs), which a
            // save system must restore after InitLoadGameState.
            struct Hit
            {
                uint8_t code = 0;
                uint16_t strength = 0;
                bool operator==(const Hit&) const = default;
            } pending_hit;
            uint8_t charged_sword = 0; // g_ChargedSword: the sword the last swing charged, 0 none
            // The status effects' counters: g_PoisonStepCounter, g_PoisonHitsLeft, g_ParalysisTimer,
            // g_ParalysisCheckCount, the Healing Boots' g_StepCounter, the status icon's
            // g_StatusAnimCounter
            uint8_t poison_steps = 0;
            uint8_t poison_hits_left = 0;
            uint16_t paralysis_timer = 0;
            uint8_t paralysis_checks = 0;
            uint8_t boots_steps = 0;
            uint8_t status_icon_counter = 0;
            uint16_t golden_statue_timer = 0; // g_GoldenStatueTimer
            uint8_t gaia_attack_queued = 0;   // g_GaiaAttackQueued: the Statue of Gaia's quake
            // What VRAM's effect tiles hold, which the overlays draw whatever it is: $F180 (the
            // sword's hit effect) and $9880 (the flames) a sword effect (EffectTiles), $A280 the
            // status icon's frame (0 none, else 1 + its index among graphics/effects/status' frames)
            enum class EffectTiles : uint8_t
            {
                NONE,
                MAGIC,
                ICE,
                THUNDER,
                GAIA,
                COIN_FALL,
            };
            struct Tiles
            {
                EffectTiles f180 = EffectTiles::NONE;
                EffectTiles x9880 = EffectTiles::NONE;
                uint8_t a280 = 0;
                bool operator==(const Tiles&) const = default;
            } effect_tiles;
            // The player's sprite flags that combat keeps, which a room load leaves as they are
            // (InitPlayerForRoom writes neither byte): Player_InteractFlags' IF_HURT (hurt),
            // IF_NO_ROTATE (the pose frozen) and IF_NO_DRAW (not drawn: the hurt flicker), and
            // Player_RenderFlags' hit effect bits (RFBF_HIT_EFFECT, & 7)
            bool hurt = false;
            bool no_rotate = false;
            bool no_draw = false;
            uint8_t hit_effect = 0;
            bool operator==(const Combat&) const = default;
        } combat;

        // The player's appearance: kept from room to room (InitPlayerForRoom skips $0A-$0D and $6F),
        // but its sprite_type cleared at every room load (the word at $3A) and Pockets' put on again
        // (GameRules::InitPlayerForRoomLook); all 0 as a game starts or loads (InitLoadGameState
        // clears the struct); none of it saved (SaveGameRamPtrs)
        PlayerLook look;

        // Friday's overlay animation (UpdateFridayAnimation, fridayanimation.asm, which every
        // WaitUntilVBlank runs: friday/Friday.h): her state, its count, the state to go to, her
        // overlay sprite and the path she is on. None of it is saved, nor cleared as a game starts
        // or loads (InitLoadGameState leaves it; the boot's RAM clear makes it 0).
        struct Friday
        {
            uint8_t current = 0;    // g_FridayAnimation1 (fridayanim.inc's FRIDAY_*: 0 off)
            uint8_t framecount = 0; // g_FridayAnimFramecount
            uint8_t next = 0;       // g_FridayAnimation2: the state to go to when this one ends
            // gVDPSprFriday_Y, _Size, _TileSource, _X: her sprite's VDP entry (Y 0: not shown)
            uint16_t y = 0;
            uint16_t size = 0;
            uint16_t tile = 0;
            uint16_t x = 0;
            // g_FridayAnimPtr: the path its last start read (0-14: PATH_1-15, NO_PATH none) and the
            // moves read from it since; g_FridayPathSteps, the steps left of the move, and
            // g_FridayPathDX/DY, the step's
            static constexpr uint8_t NO_PATH = 0xFF;
            uint8_t path = NO_PATH;
            uint16_t moves_read = 0;
            uint16_t steps = 0;
            uint16_t dx = 0;
            uint16_t dy = 0;
            bool operator==(const Friday&) const = default;
        } friday;
        bool operator==(const Transient&) const = default;
    } transient;

    // Every value above, and the rules' values (not which object holds them)
    bool operator==(const GameState& other) const;
};

#endif // _GAME_STATE_H_
