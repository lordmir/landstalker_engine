#ifndef _FAINT_H_
#define _FAINT_H_

#include "../friday/Friday.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

struct CombatRules;
struct InputPlaybackRules;

// The player's collapse and what ends it: LoadPlayerSpecialAnimation (playerspecialanim.asm, run
// from GameLoop's :45 while g_PlayerAnimation isn't 0, which PlayerDeath sets to 1): the collapse's
// poses, then at its end Fahl's duel (CSA_0033), the Massan rescue (_massanRescue), the stall
// (FLAG_EKEEKE_REVIVE_BLOCKED), the EkeEke revive (Friday's spell, EkeEkeHealthRecover) or game over
// (_death: GameLoop returns carry, GameOver, startup.asm). By the archive's values (entities/
// combat.yaml's faint and game_over, input_playback.yaml's uses.rescue_lock). Free of the session:
// RoomSession runs it on the game state and the player (the revive's and the rescue's frames, game
// over's fade and wait), tests on their own RAM.
namespace combat
{
    struct FaintRules
    {
        // The collapse: AnimationIndex (a word: / 4 the pose's animation) facing NE or NW, + 4 (the
        // next animation) facing SE or SW (the code's addi.b #$40 / andi.b #$80 / lsr.b #5); the
        // counts (after its addq) each pose shows at, and their AnimationFrame words (/ 4 the frame);
        // the count it ends at
        uint16_t animation = 0;
        std::array<uint8_t, 4> stages{};
        std::array<uint16_t, 4> frames{};
        uint8_t end = 0;
        // Fahl's duel (FLAG_FAHL_DUEL_ACTIVE): the dialogue script action at the last pose (CSA_0032)
        // and the count it then goes on from; the one at the end (CSA_0033)
        uint16_t duel_flag = 0;
        uint8_t duel_collapse_action = 0;
        uint8_t duel_resume = 0;
        uint8_t duel_end_action = 0;
        // The Massan rescue: in this room, while this flag is clear (MASSAN_RESCUE_DONE)
        uint16_t rescue_test_room = 0;
        uint16_t rescue_done_flag = 0;
        // The stall: while this flag is set (EKEEKE_REVIVE_BLOCKED) the count steps back
        uint16_t stall_flag = 0;
        // The revive: the item used, the Sleep's count (Sleep(n): n + 1 VBlanks), the hurt timer
        // after it, and Friday's states: the start, the state after it, the spell (written after
        // the Sleep), the state waited for (no timeout), and the one written then
        uint8_t revive_item = 0;
        uint16_t revive_wait = 0;
        uint8_t revive_hurt_timer = 0;
        uint8_t friday_start = 0;
        uint8_t friday_then = 0;
        uint8_t friday_spell = 0;
        uint8_t friday_wait_for = 0;
        uint8_t friday_after = 0;
        // The rescue: g_CurrentRoom and g_OriginalRoom, Player_X and Player_Y (the cell bytes: the
        // sub-positions kept), the facing (0-3: RotationAndSize's DIR bits), Friday's states, and
        // the input playback's sequence (uses.rescue_lock)
        uint16_t rescue_room = 0;
        uint8_t rescue_x = 0;
        uint8_t rescue_y = 0;
        uint8_t rescue_facing = 0;
        uint8_t rescue_friday_current = 0;
        uint8_t rescue_friday_next = 0;
        std::size_t rescue_lock = 0;
        // GameOver: trap #0's command (the driver's byte: the word's low byte), FadeToBlack's steps
        // (each a Sleep(1): 2 VBlanks) and the Sleep's count
        uint8_t game_over_sound = 0;
        uint16_t game_over_wait = 0;
    };
    // The rules from the archive's values. Throws std::runtime_error, saying why, for what the
    // engine can't run: a pose word that isn't a multiple of 4, a rescue facing with bits past the
    // DIR bits, a game over sound whose high byte isn't 0 or $FF, a sequence the table lacks.
    FaintRules MakeFaintRules(const CombatRules& combat, const InputPlaybackRules& playback);

    // FadeToBlack (palette.asm): seven steps, each DarkenActivePalette then Sleep(1)
    constexpr int FADE_TO_BLACK_STEPS = 7;
    constexpr int FADE_TO_BLACK_STEP_FRAMES = 2;

    // What LoadPlayerSpecialAnimation reads and writes
    struct CollapseRam
    {
        uint8_t special_animation = 0; // g_PlayerAnimation
        bool no_rotate = false;        // Player_InteractFlags' IF_NO_ROTATE
        uint8_t facing = 0;            // Player_RotationAndSize >> 6: 0 NE, 1 SE, 2 SW, 3 NW
        uint16_t room = 0;             // g_CurrentRoom
        bool duel = false;             // the duel's flag set
        bool rescue_done = false;      // the rescue's flag set
        bool stall = false;            // the stall's flag set
        // GetItemQtyAndMaxQty's d1 for the revive's item: how many are carried, -1 never carried
        int revive_count = -1;
    };

    // What a call of it did
    struct CollapseOutcome
    {
        enum class Kind : uint8_t
        {
            NONE,          // g_PlayerAnimation 0: nothing
            COUNT,         // The count stepped on, no pose at it
            POSE,          // A pose (pose)
            DUEL_COLLAPSE, // The duel's last pose (pose): the dialogue script action (action), then
                           // the count set to duel_resume
            DUEL_END,      // The duel's end: the dialogue script action (action), its tail call
            RESCUE,        // The Massan rescue (Rescue: the caller's fades and room load)
            STALL,         // The stall: the count stepped back
            REVIVE,        // An EkeEke carried: the caller uses one and runs the revive (Revive)
            GAME_OVER,     // None carried: GameLoop returns carry (the rest of the frame isn't run)
        };
        Kind kind = Kind::NONE;
        // POSE, DUEL_COLLAPSE: AnimationIndex / 4 and AnimationFrame / 4 (TileSource's flip kept)
        std::size_t animation = 0;
        std::size_t frame = 0;
        uint8_t action = 0; // DUEL_COLLAPSE, DUEL_END
    };

    // LoadPlayerSpecialAnimation (playerspecialanim.asm:14-124) up to where it blocks or hands on:
    // IF_NO_ROTATE set, the count stepped, the pose at a stage; at the end, OnFaint's tests in the
    // game's order (the duel, the rescue's room and flag, the stall, the revive's item). The
    // caller runs what the outcome names.
    CollapseOutcome LoadPlayerSpecialAnimation(CollapseRam& ram, const FaintRules& rules);

    // The revive's waits (playerspecialanim.asm:89-99), each call the code up to its next VBlank wait: Friday started
    // (start, then), Sleep(revive_wait)'s VBlanks, the spell written, then _waitFriday's VBlanks until
    // her state is wait_for (no timeout), then after written. Run returns true while it waits (the
    // caller runs a VBlank, Friday's step with it, then calls again), false once the wait is over
    // (after written: the rest of the revive runs before the next VBlank). friday_steps false (the
    // engine has no rules for her animation, so she never perches): _waitFriday's wait ends at its
    // first poll rather than never.
    class ReviveWait
    {
    public:
        explicit ReviveWait(const FaintRules& rules) : rules(&rules) {}
        bool Run(friday::State& friday, bool friday_steps);
        // The VBlanks waited so far
        int VBlanks() const { return vblanks; }

    private:
        const FaintRules* rules;
        int phase = 0;
        int slept = 0;
        int vblanks = 0;
    };

    // EkeEkeRecover's end, after the wait (playerspecialanim.asm:100-108): the player's idle pose (SetPlayerIdlePose),
    // the heal (EkeEkeHealthRecover: the item use module's ekeeke_heal), g_PlayerAnimation cleared and
    // the hurt timer this (its count on from there, so its IF_NO_ROTATE and hit effect stages are
    // skipped: $30 frames of the flicker)
    struct ReviveEnd
    {
        uint8_t special_animation = 0;
        uint8_t hurt_timer = 0;
    };
    ReviveEnd EndRevive(const FaintRules& rules);
}

#endif // _FAINT_H_
