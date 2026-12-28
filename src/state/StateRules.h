#ifndef _STATE_RULES_H_
#define _STATE_RULES_H_

// The game state's data, as the assets give it (AssetSource fills these from the archive's state/
// files, or through liblandstalker from a ROM): plain data only, so the asset loader needs no more
// of the state library than this header.

#include "RoomGraphics.h" // EntityPosition, Facing

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

// state/state.yaml (liblandstalker's RoomData::GetGameStateRulesYaml): the saved state's sizes (the
// RAM blocks SaveGameRamPtrs saves, savegame.asm) and the values the game's code keeps for it, read
// per release
struct GameStateRules
{
    uint16_t flags = 0;           // Story flags, bits (g_Flags + g_AdditionalFlags: 2 x $20 bytes)
    uint16_t inventory_items = 0; // Items the inventory holds a count of (GetItemInventoryQty's andi.w #$3F)
    uint16_t chests = 0;          // Chest-opened bits (g_ChestOpenFlags: $40 bytes)
    uint16_t rooms_visited = 0;   // Rooms-visited bits (g_RoomVisitedFlags: $64 bytes)
    // LoadRoom_0 clears this byte of the flags (flags 8n to 8n+7), the room's scratch flags, as
    // every room loads (clr.b (g_Flags+FLAGBYTE_SCRATCH).l: an absolute address, so any byte)
    uint16_t scratch_flag_byte = 0;
    // The flag CheckTempHealthRestore clears as a room loads, restoring the health parked in
    // Player_TempHealth if it was set (FLAG_FAHL_DUEL_ACTIVE: the dojo's duel)
    uint16_t duel_flag = 0;
    uint16_t gold_limit = 0;        // AddGold saturates here (move.w #$FFFF,(g_Gold) on a carry)
    uint16_t sword_charge_full = 0; // The sword charge meter's full value (IncrementSwordCharge)
    uint8_t life_stock_item = 0;    // GetItem's Life Stock (cmpi.b #ITM_LIFESTOCK,d0)
    uint16_t life_stock_max_health_gain = 0; // Its AddToMaxHealth
    uint16_t life_stock_health_gain = 0;     // Its AddHealth
    uint16_t hud_item = 0;          // The item whose count the HUD shows (UpdateEkeEkeHUD: move.b #ITM_EKEEKE,d0)
    // The ROM header's DebugModeEnable word ($FFFF in every release), as the game's debug paths test
    // it (tst.w (DebugModeEnable).w), each its own way: InitialiseSprites' Life Stock alarm plays
    // unless it is negative (bmi.s, loadroomsprites.asm:147-148), PlayerTalk's debug menu only while
    // it is clear (bne.s). Kept as the word, so each test reads it as the game's does. Rules made in
    // code that don't set it aren't in the debug mode (the archive always gives it).
    uint16_t debug_mode_enable = 0xFFFF;
    // CheckPocketsTransform (mapload.asm), InitPlayerForRoom's first call as every room loads:
    // while flag is set (FLAG_PLAYER_IS_POCKETS), the player's AnimCtrl:SpriteGraphic word becomes
    // form and its SpriteType sprite_type (which InitPlayerForRoom's reset clears straight after);
    // in revert_rooms (RoomsPocketsXformReversed) instead the word becomes revert_form, AnimFlags
    // revert_anim_flags and g_LockPlayerActions &= revert_locks_and, the flag is cleared and the
    // player's palette reloaded (LoadPlayerPalette)
    struct PocketsRule
    {
        uint16_t flag = 0;
        uint16_t form = 0;
        uint8_t sprite_type = 0;
        std::vector<uint16_t> revert_rooms;
        uint16_t revert_form = 0;
        uint8_t revert_anim_flags = 0;
        uint8_t revert_locks_and = 0;
        bool operator==(const PocketsRule&) const = default;
    };
    PocketsRule pockets{};
    bool operator==(const GameStateRules&) const = default;
};

// Where the player is: a room, and a place in it as RoomSession::Enter takes it (cells in the room's
// map space, the cell's 0-15 sub-position with 8 its centre, z 16 a level, the facing): the game's
// Player_X, Y, SubX, SubY, Z and RotationAndSize, unchanged
struct StateLocation
{
    uint16_t room = 0;
    EntityPosition position;
    bool operator==(const StateLocation&) const = default;
};

// state/new_game.yaml (liblandstalker's RoomData::GetNewGameRulesYaml): what a new game starts with
// (LoadGame and ClearGameData, mapload.asm; everything else saved starts at 0, as an erased save
// slot), and what the intro's end changes (its cutscenes' steps: CSA_0112, CSA_0113), read per release
struct NewGameRules
{
    // ClearGameData's room, cell and height, with InitLoadGameState's sub-position (every load sets
    // it before the slot's values are read) and the blank slot's facing (its RotationAndSize 0, NE)
    StateLocation location;
    uint16_t health = 0;
    uint16_t max_health = 0;
    // ClearGameData starts the controller playback locked (move.w #$00FE,(g_ControllerPlayback).l):
    // the input playback's hold with no buttons, until the intro's cutscenes release it. The engine
    // starts a new game at the intro's end, so it doesn't apply it: the intro's end's word
    // (IntroEnd::playback_word) is the one the game proper starts with.
    bool controls_locked = false;
    std::vector<uint16_t> flags_set;      // SetFlag, in order
    std::map<uint16_t, uint8_t> flag_bytes; // Flag byte -> value (move.b #v,(g_Flags+n).l), after flags_set
    // The intro's end: new_game.yaml names its cutscenes (intro_end: {cutscenes: [Cutscene274,
    // Cutscene275]}), and the rest is read from their steps as the archive opens
    // (CutsceneFiles::ReadIntroEnd): CSA_0112's take_item, CSA_0113's room, place, facing and
    // clear_flag; and what the game proper starts with besides (GameStart.h): CSA_0112's room and
    // place, its g_OriginalRoom, its last Friday state and its playback word
    struct IntroEnd
    {
        std::vector<uint16_t> cutscenes;
        uint16_t consume_item = 0; // CheckAndConsumeItem: left carried with none
        // Where the last load_room (CSA_0113's LoadRoom_0, then StartGame) takes the player: the room,
        // cell, sub-position, facing and Z the steps set (the Z before LoadRoom_0's arrival)
        StateLocation location;
        std::vector<uint16_t> flags_cleared;
        // Where the load_room before it left them (CSA_0112's WarpToRoomNoFade: room 143), whose
        // floor under them is the Player_FloorHeight the last load's arrival keeps their height
        // above; none if the steps load no room before the last. The place its steps set: that
        // load's own LookupWarpDestination, on the table of the room its caller ran in (room 142,
        // not among the steps), is taken to find no entry (room 142 has no warps in any release)
        std::optional<StateLocation> left;
        std::optional<uint16_t> original_room; // The last set original_room (CSA_0112's g_OriginalRoom)
        // The last friday: step's g_FridayAnimation1 and 2 (CSA_0112's PERCH, PERCH)
        std::optional<uint8_t> friday_current;
        std::optional<uint8_t> friday_next;
        // The last set playback word (CSA_0112's move.w #$FE,(g_ControllerPlayback), after its
        // load): the lock the game proper starts with, which no load clears
        std::optional<uint16_t> playback_word;
        bool operator==(const IntroEnd&) const = default;
    } intro_end;
    bool operator==(const NewGameRules&) const = default;
};

// state/flag_names.yaml (liblandstalker's "flags" labels, from the disassembly's flags.inc): a
// flag's name, if it has one, without the FLAG_ prefix
using FlagNames = std::map<uint16_t, std::string>;

#endif // _STATE_RULES_H_
