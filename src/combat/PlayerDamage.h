#ifndef _PLAYER_DAMAGE_H_
#define _PLAYER_DAMAGE_H_

#include "../GameRandom.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

struct CombatRules;
struct InputPlaybackRules;

// The player side of combat at :42 (gameloop.asm): ProcessPlayerDamage, CalculateEnemyDamageOutput,
// _UpdateHurtTimer and PlayerDeath (combat.asm:785-886, :921-938), on the RAM they read and write,
// by the archive's values (entities/combat.yaml's player_damage and death, input_playback.yaml's
// uses.recoil and uses.death). Free of the session: RoomSession runs it on the game state and the
// player, tests on their own RAM.
namespace combat
{
    struct PlayerDamageRules
    {
        uint16_t spread = 0;                                 // CalculateEnemyDamageOutput's move.w #$60,d6
        std::array<uint16_t, 3> paralysis_clear_chance{};    // ParalysisClearChance (a word each)
        uint8_t hurt_timer_start = 0;                        // g_PlayerHurtTimer after a hit
        uint8_t hurt_no_rotate = 0;                          // _UpdateHurtTimer: IF_NO_ROTATE set at this
        uint8_t hurt_recover = 0;                            //   cleared (and the hit effect bits) at this
        uint8_t hurt_end = 0;                                //   the timer and IF_HURT cleared at this
        uint8_t hurt_flicker_mask = 0;                       //   IF_NO_DRAW toggles while RenderFlags & this is 0
        uint8_t hit_sound = 0;                               // trap #0 after a hit (SND_NigelHit1)
        uint8_t death_sound = 0;                             // PlayerDeath's (SND_NigelDie)
        // PlayerTakeDamage's AnimationIndex / 4 (combat.yaml holds the word): away from the camera
        // (NE, NW mirrored), towards it (SW, SE mirrored)
        std::size_t pose_away = 0;
        std::size_t pose_towards = 0;
        // The input playback's sequences: DamageRecoilCmd by the facing after the hit (NE, SE, SW,
        // NW), and PlayerDeath's
        std::array<std::size_t, 4> recoil{};
        std::size_t death = 0;
    };
    // The rules from the archive's values. Throws std::runtime_error, saying why, for what the
    // engine can't run: a pose word that isn't a multiple of 4, a sound past a byte (the engine's
    // sound queue holds bytes), or a hurt timer stage of 0.
    PlayerDamageRules MakePlayerDamageRules(const CombatRules& combat, const InputPlaybackRules& playback);

    // g_PlayerStatus's paralysis bit (status.inc: STATUS_PARALYSIS), which the roll reads
    constexpr int STATUS_PARALYSIS = 2;
    // Player_Action's take-damage bit (actions.inc: ACTBH_DAMAGE, $2000)
    constexpr uint16_t ACTION_DAMAGE = 0x2000;
    // g_PlayerPendingHit's contact code ($80: the recoil from the facing the player has)
    constexpr uint8_t HIT_CONTACT = 0x80;
    // A hostile mover's ($40 | its direction: ApplyContactDamage)
    constexpr uint8_t HIT_DIRECTED = 0x40;

    // What ProcessPlayerDamage reads and writes
    struct PlayerDamageRam
    {
        uint8_t special_animation = 0; // g_PlayerAnimation
        uint8_t hurt_timer = 0;        // g_PlayerHurtTimer
        uint8_t pending_code = 0;      // g_PlayerPendingHit
        uint16_t strength = 0;         // Player_AttackStrength
        uint16_t health = 0;           // Player_CurrentHealth
        uint16_t defence = 0;          // Player_Defence
        uint8_t status = 0;            // g_PlayerStatus
        uint8_t paralysis_checks = 0;  // g_ParalysisCheckCount
        uint8_t facing = 0;            // Player_RotationAndSize >> 6: 0 NE, 1 SE, 2 SW, 3 NW
        uint16_t action = 0;           // Player_Action
        bool hurt = false;             // Player_InteractFlags' IF_HURT
        bool no_rotate = false;        //   IF_NO_ROTATE
        bool no_draw = false;          //   IF_NO_DRAW
        uint8_t hit_effect = 0;        // Player_RenderFlags & 7
    };

    // What a frame's ProcessPlayerDamage did
    struct PlayerDamageOutcome
    {
        enum class Kind : uint8_t
        {
            NONE,  // No hit, no timer
            HELD,  // g_PlayerAnimation non-zero: returned at once, the hit kept
            TIMER, // The hurt timer ran (_UpdateHurtTimer), the hit dropped
            HIT,   // A hit taken: the damage, the recoil, the timer started
            DEATH, // A hit that left no health: PlayerDeath
        };
        Kind kind = Kind::NONE;
        uint8_t code = 0;      // HIT, DEATH: the hit's code
        uint16_t strength = 0; //   its strength
        uint16_t damage = 0;   //   CalculateEnemyDamageOutput's
        // HIT: the recoil's sequence; DEATH: PlayerDeath's (PlaybackInput, which the caller starts)
        std::optional<std::size_t> playback;
        std::vector<uint8_t> sounds; // trap #0's, in order
        // HIT while paralysed: the roll's byte offset into ParalysisClearChance (the count byte,
        // signed), and whether it cleared the paralysis
        std::optional<int> paralysis_offset;
        bool paralysis_cleared = false;
        // The offset read past the table's three words (or an odd one, the game's address error):
        // the roll's random number is drawn (the seed moves on as the game's), but the code bytes
        // the game reads as the chance aren't kept, so nothing is cleared (a deviation: see
        // docs/assets_format.md's combat.yaml)
        bool paralysis_past_table = false;
    };

    // CalculateEnemyDamageOutput (combat.asm:921-938): 0 for a strength of 0 (no random number);
    // else base = (strength * defence) >> 8 (its low word), and base + (base >> 8) * Random(spread),
    // in a word
    uint16_t CalculateEnemyDamageOutput(uint16_t strength, uint16_t defence, uint16_t spread, GameRandom& random);

    // ProcessPlayerDamage (combat.asm:785-842) with _UpdateHurtTimer (:857-886) and PlayerDeath
    // (:846-855), on ram. remove_health false is the engine's "no player damage" (RoomSession::
    // SetPlayerDamageOff): the damage is worked out (its random number drawn) but no health is
    // taken; the rest is as the game's. The playback is the caller's to start (outcome.playback),
    // the sounds its to queue.
    PlayerDamageOutcome ProcessPlayerDamage(PlayerDamageRam& ram, const PlayerDamageRules& rules, GameRandom& random,
                                            bool remove_health = true);

    // PlayerDeath (combat.asm:846-855) alone, as its other callers run it (the grab drains, Lua's
    // player.faint, the engine's debug key): the hurt timer and the pending hit cleared,
    // g_PlayerAnimation 1 (the collapse: combat/Faint.h), the death's playback and sound into
    // outcome (the caller's to start and queue), g_PlayerStatus cleared (its movement bits too: the
    // caller's Player::ClearMovementStatus)
    void PlayerDeath(PlayerDamageRam& ram, const PlayerDamageRules& rules, PlayerDamageOutcome& outcome);
}

#endif // _PLAYER_DAMAGE_H_
