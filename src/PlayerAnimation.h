#ifndef _PLAYER_ANIMATION_H_
#define _PLAYER_ANIMATION_H_

#include "EntityPlacement.h"
#include "SpriteGraphics.h"

#include <array>
#include <cstddef>
#include <cstdint>

// The player's animation, stepped once a frame after they've moved, as the game does
// (UpdatePlayerSpriteFrame, playeranim.asm). For now standing, attacking (the sword's swing),
// walking, jumping, falling, picking up, carrying and throwing, and climbing.
class PlayerAnimation
{
public:
    // What the player did this frame: the game's Player_Action bits (actions.inc). Only walking,
    // jumping, falling and climbing are used for now.
    static constexpr uint16_t WALK_NE = 1 << 0;
    static constexpr uint16_t WALK_SW = 1 << 1;
    static constexpr uint16_t WALK_NW = 1 << 2;
    static constexpr uint16_t WALK_SE = 1 << 3;
    static constexpr uint16_t WALK_MASK = 0x000F;
    static constexpr uint16_t FALL = 1 << 4; // Came down this frame, if only to land
    static constexpr uint16_t JUMP = 1 << 5; // Went up this frame
    // On a ladder (ACT_CLIMB): unlike the others, it lasts from frame to frame, until they let go
    static constexpr uint16_t CLIMB = 1 << 12;
    // Picking up, carrying and throwing (_carryUpdate's ACT_CARRY bits, $0040 and $0080; both $00C0)
    static constexpr uint16_t CARRY_MASK = 0x00C0;
    static constexpr uint16_t CARRY_BOTH = 0x00C0;
    static constexpr uint16_t CARRY_HIGH = 0x0080;
    // Swinging the sword (ACT_ATTACK1-4: the swing's four parts, $0100-$0400; the mask $0700)
    static constexpr uint16_t ATTACK_MASK = 0x0700;
    static constexpr uint16_t ATTACK1 = 0x0100, ATTACK2 = 0x0200, ATTACK3 = 0x0300;
    // Taking a hit (ACTBH_DAMAGE, $2000), which outranks everything
    static constexpr uint16_t DAMAGE = 0x2000;

    // The attack's poses (PlayerAttack, playeranim.asm:255-292; the archive's ActionRules::
    // SwordPose): its animation facing away from the camera (NE, NW mirrored) and towards it (SW,
    // SE mirrored), and ACT_ATTACK1-4's frames
    struct AttackPose
    {
        std::size_t away = 0;
        std::size_t towards = 0;
        std::array<std::size_t, 4> frames{};
    };
    void SetAttackPose(const AttackPose& pose);
    // The damage pose (PlayerTakeDamage, playeranim.asm; combat.yaml's player_damage.pose_away and
    // pose_towards, / 4): its animation facing away from the camera (NE, NW mirrored) and towards it
    // (SW, SE mirrored), frame 0
    void SetDamagePose(std::size_t away, std::size_t towards)
    {
        damage_away = away;
        damage_towards = towards;
    }
    // g_CarryPhase, which the walk reads: carrying (CARRY_MASK) below walk_end (the carry's hold:
    // cmpi.b #$18,(g_CarryPhase) / bcc), it walks with the carrying animations
    void SetCarryPhase(uint8_t phase, uint8_t walk_end)
    {
        carry_phase = phase;
        carry_walk_end = walk_end;
    }
    // The walk bit for a step towards facing
    static uint16_t GetWalkAction(Facing facing);

    // Standing, facing this way, as on arriving in a room
    void Reset(Facing facing);
    // Standing, facing this way, the walk cycle's frame back to its first, the rest kept
    // (SetPlayerIdlePose, playeranim.asm:49-74: AnimationFrame cleared, AnimationIndex 0 or 4 and
    // the flip by the facing)
    void SetIdlePose(Facing facing);
    // An explicit pose, the flip kept: AnimationIndex / 4 and AnimationFrame / 4 as the game's code
    // writes them (LoadPlayerSpecialAnimation's collapse, combat/Faint.h)
    void SetPose(std::size_t animation_index, std::size_t animation_frame);
    // One frame (1/60s): action is what the player did (0 if nothing), speed the game's walking
    // speed (g_PlayerSpeed), facing the way they face afterwards; walking backwards (their
    // CombatFlags' CF_WALK_BACKWARDS), the walk cycle steps back and is drawn facing the other way.
    // frozen (their InteractFlags' IF_NO_ROTATE, the hurt timer's) keeps the pose as it is: only the
    // action is kept as the previous one (UpdatePlayerSpriteFrame's btst; bne _upsDone).
    // True if it marked the frame to load (bset #AC_FRAME_DIRTY,AnimCtrl: _markFrameDirty on a change
    // of action, a step of the walk's or the climb's cycle)
    bool OnTick(uint16_t action, int speed, Facing facing, bool walk_backwards = false, bool frozen = false);
    const SpritePose& GetPose() const;
    // The action given at the last frame (0 after Reset)
    uint16_t GetPreviousAction() const;
    // PrevAction written (a cutscene's bclr of the damage bit)
    void SetPreviousAction(uint16_t action) { previous_action = action; }
    // AnimPhase as it stands, and written (a drain's clr.b AnimPhase(a5) with the player in a5)
    uint8_t GetPhase() const { return phase; }
    void SetPhase(uint8_t value) { phase = value; }
    // A climb starts, from the first step up a ladder: the climbing animation's frames start
    // afresh (_neLadder and _nwLadder, playermovement.asm: clr.w AnimationFrame, AnimPhase $FF)
    void StartClimb();
    // A step up the ladder (each frame of climbing, before OnTick): the next frame of the climb
    void ClimbStep();
    // TileSource's TS_HFLIP written alone (InitPlayerForRoom's move.w #$439E,(a1)+, as a room loads)
    void SetFlip(bool hflip) { pose.hflip = hflip; }
    // The struct's AnimationIndex, AnimationFrame, flip, AnimPhase and PrevAction as another animator
    // left them (UpdateSpriteFrame's, for a player in another form: sprite_frame::Update)
    void SetFrame(const SpritePose& shown, uint8_t anim_phase, uint16_t previous);

private:
    void Stand(Facing facing);
    void Attack(uint16_t attack, Facing facing);
    bool Climb(Facing facing);
    void PickUp(uint16_t carry, Facing facing);

    AttackPose attack_pose;
    std::size_t damage_away = 0;
    std::size_t damage_towards = 0;
    uint16_t previous_action = 0; // Player_PrevAction
    uint8_t phase = 0;            // AnimPhase: counts up by the speed while walking in one direction,
                                  // or by 1 a step up a ladder
    uint8_t frame = 0;            // AnimationFrame / 4: the walk cycle's frame (0-7), or the jump's,
                                  // or the climb's
    SpritePose pose;
    uint8_t carry_phase = 0;
    uint8_t carry_walk_end = 0;
};

#endif // _PLAYER_ANIMATION_H_
