#ifndef _SOUND_IDS_H_
#define _SOUND_IDS_H_

#include <cstdint>

// The sound effects the engine starts (Audio::PlayEffect's ids), as the game queues them (trap #0),
// each with its name in the disassembly (include/constants/sounds.inc). They're the sound driver's
// ids, the same in every release.
namespace SoundIds
{
    constexpr uint8_t SND_CURSOR_MOVE = 0x42;   // SND_CursorMove: a menu's cursor moves
    constexpr uint8_t SND_CURSOR_SELECT = 0x43; // SND_CursorSelect: a menu's choice is made
    constexpr uint8_t SND_ERROR_BUZZ = 0x44;    // SND_ErrorBuzz: a choice that can't be made
    constexpr uint8_t SND_WARP_PAD = 0x4D;      // SND_WarpPad
    constexpr uint8_t SND_SWORD_HIT = 0x52;     // SND_SwordHit: a room's Life Stock with no sold flag, as it loads
    constexpr uint8_t SND_JUMP = 0x53;          // SND_Jump
    constexpr uint8_t SND_FALL = 0x54;          // SND_Fall: down a pit
    constexpr uint8_t SND_DOOR = 0x55;          // SND_Door: through a door or up or down stairs
    constexpr uint8_t SND_DOOR_OPEN = 0x58;     // SND_DoorLock: a door's graphic opens
    // The landing: the disassembly calls it SND_LadderClimb, the names of $5D and $5E being the
    // wrong way round (climbing a ladder plays $5D, playermovement.asm:269-270)
    constexpr uint8_t SND_LAND = 0x5E;
    constexpr uint8_t SND_CLIMB = 0x5D;         // SND_JumpLand, likewise: a step up a ladder
    constexpr uint8_t SND_MENU_OPEN = 0x68;     // SND_MenuOpen
    constexpr uint8_t SND_KAZALT_WARP = 0x6B;   // SND_KazaltWarp
}

#endif // _SOUND_IDS_H_
