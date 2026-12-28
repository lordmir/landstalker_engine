#ifndef _GAME_START_H_
#define _GAME_START_H_

// The game proper's start once the intro is over, as the engine starts every new game (main, and
// its tests): where the intro's end (NewGameRules::IntroEnd) puts the player, entered as CSA_0113
// enters it (dialogueactions.asm): LookupWarpDestination, LoadRoom_0 with mode 0, then StartGame
// (screeninit.asm). RoomSession::StartGame runs it.

#include "AssetSource.h"
#include "RoomSession.h"
#include "state/GameState.h"

// The start from the assets and a new game's state as GameRules::ApplyIntroEnd left it (its
// location the intro's end's): the room and place the intro's end sets; LookupWarpDestination on
// the warps of the room the intro left the player in (IntroEnd::left: room 143 in every release),
// at the cell the intro's end sets (with an entry: its room's story variant, its cell at $0808, and
// g_OriginalRoom its room, written to the state; none in any release); the Player_FloorHeight that
// room gave them (the highest floor under them at its cell, impassable or not, as its own mode 0
// load found it, the room's load-time tile swaps applied by the state's flags: they were standing
// on it, so as high above it as when the intro began, ClearGameData's Z and floor alike; the place
// IntroEnd::left's steps set, its own load's LookupWarpDestination taken to find no entry); and the
// playback word the intro's end left. With no room left (IntroEnd::left none) they arrive as high
// above the floor as the intro's end's Z (left_floor that Z). Throws std::runtime_error, saying why,
// if the room left or the rules the player is measured by can't be read.
RoomSession::GameStart MakeGameStart(const AssetSource& assets, GameState& state);

#endif // _GAME_START_H_
