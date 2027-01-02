#ifndef _PLAYER_LOOK_H_
#define _PLAYER_LOOK_H_

#include <cstdint>

// The player's appearance, as their sprite struct keeps it (entity.inc): what they are drawn and
// animated as. All 0 is Nigel; a transformation writes them (Pockets, Helga's dog), and the rest
// follows from the code the game's other sprites use. The game state keeps them
// (GameState::Transient::look), the player has them while in a room (Player::SetLook).
struct PlayerLook
{
    // AnimCtrl's AC_FRAME_DIRTY: the next UpdateSpriteFrame puts the pose back to the idle one, the
    // next LoadSprites loads their frame again and clears it
    static constexpr uint8_t FRAME_DIRTY = 0x80;

    uint8_t anim_ctrl = 0;   // Player_AnimCtrl ($0A): bits 0-6 not 0, UpdateSpriteFrame animates them
    uint8_t graphic = 0;     // Player_SpriteGraphic ($0B): their sheet
    uint8_t sprite_type = 0; // Player_SpriteType ($3B)
    uint8_t anim_flags = 0;  // Player_AnimFlags ($6F: SpriteSheet::ANIM_*)
    bool operator==(const PlayerLook&) const = default;
};

#endif // _PLAYER_LOOK_H_
