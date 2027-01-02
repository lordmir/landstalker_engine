#ifndef _PLAYER_CONTROL_H_
#define _PLAYER_CONTROL_H_

#include "PlayerLook.h"

#include <cstdint>
#include <functional>

// What the behaviour commands reach of the player besides their body (bodies[0]) and the
// controller playback (EntityBehaviours::Session): the player's own Player_Action, and their facing
// and pose. The engine's is Player; the tests' may be any.
class PlayerControl
{
public:
    virtual ~PlayerControl() = default;
    // Player_Action as the player keeps it (Player::State::action; their body's copy is
    // bodies[0].action): EB_LockPlayerInput clears it (clr.w Player_Action)
    virtual uint16_t& Action() = 0;
    // EB_RotatePlayer (spritebehaviours.asm:1921-1932): facing (0-3: NE, SE, SW, NW) into their
    // RotationAndSize, and the idle pose for it (SetPlayerIdlePose, playeranim.asm:49-74:
    // AnimationFrame 0, AnimationIndex and the flip by the facing). Their body's facing (bodies[0])
    // is its caller's.
    virtual void Rotate(uint8_t facing) = 0;
    // What Rotate changes, put back as it is now when called (for the tick's journal)
    virtual std::function<void()> SaveRotation() = 0;
    // PlayerDeath's clr.b g_PlayerStatus as it reaches the player's movement bits (STATUS_COLLIDED,
    // STATUS_FLIP_DIR: Lua's player.faint), and what it changes put back as it is now when called
    // (for the tick's journal). By default the player has none.
    virtual void ClearMovementStatus() {}
    virtual std::function<void()> SaveMovementStatus() { return [] {}; }
    // (CB9) The player's AnimPhase (Player_AnimPhase: the walk's and the climb's count) as a drain's
    // tail writes it with the player's struct in a5 (clr.b AnimPhase(a5) after RemoveHealth), and
    // what it changes put back as it is now when called. By default the player has none.
    virtual void SetAnimPhase(uint8_t) {}
    virtual std::function<void()> SaveAnimPhase() { return [] {}; }
    // Their appearance: AnimCtrl, SpriteGraphic, SpriteType and AnimFlags (Lua reads and writes them;
    // the game state keeps them too, GameState::Transient::look: the writer's to keep in step)
    virtual void SetLook(const PlayerLook& appearance) = 0;
    virtual const PlayerLook& GetLook() const = 0;
};

#endif // _PLAYER_CONTROL_H_
