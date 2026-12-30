#ifndef _INPUT_PLAYBACK_RULES_H_
#define _INPUT_PLAYBACK_RULES_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// The input playback (entities/input_playback.yaml, liblandstalker's SpriteData::GetInputPlaybackYaml),
// read per release: scripted pad input that replaces the whole pad while it runs. A sequence's steps
// each hold their buttons (g_Controller1State's bits) for their timer's frames, as
// ProcessControlScript (gameloop.asm:69-106) counts them: a step that isn't the last for timer
// frames, the last for timer - 1, and then the same frame reads the real pad; a hold (timer
// HOLD_TIMER, the last step) keeps its buttons until something stops the playback. And what the
// game's code plays from the table and tests of it (uses: read only, from the code).
struct InputPlaybackRules
{
    // The timer that holds a step's buttons for ever (cmpi.b #$FE,d0)
    static constexpr uint8_t HOLD_TIMER = 0xFE;

    struct Step
    {
        uint8_t buttons = 0; // The pad's bits: up 1, down 2, left 4, right 8, B $10, C $20, A $40
        uint8_t timer = 0;   // 1-253, or HOLD_TIMER

        bool IsHold() const { return timer == HOLD_TIMER; }
    };
    struct Sequence
    {
        std::string name; // Optional (empty): what the archive names it
        std::vector<Step> steps;
    };
    // Any number, each with at least one step; a hold only last
    std::vector<Sequence> sequences;

    // A sequence index by the player's facing, or the way a door or an ice floor goes
    struct Ways
    {
        std::size_t ne = 0;
        std::size_t se = 0;
        std::size_t sw = 0;
        std::size_t nw = 0;
    };
    // What the game's code plays (sequence indices, each in sequences) and tests:
    Ways doors;                   // The walk through a door (HandleFloorDoorNE/SE/SW/NW)
    uint8_t door_warp_timer = 0;  // A FLOOR_DOOR sends the player on when a playback's timer byte is this (HandleFloorDoor)
    Ways ice;                     // The slide on an ice floor, only while no playback runs (HandleIceNE..NW)
    Ways recoil;                  // The recoil from a hit, by the facing after it (DamageRecoilCmd)
    std::size_t death = 0;        // PlayerDeath
    std::size_t gola_stun = 0;    // EnemyAI_Gola's quake
    std::size_t stone_warrior_stun = 0; // EnemyAI_StoneWarrior's quake
    std::size_t lock = 0;         // The behaviour command LockPlayerInput (EB_LockPlayerInput)
    std::size_t rescue_lock = 0;  // The intro's wake-up in Massan (_massanRescue)
};

#endif // _INPUT_PLAYBACK_RULES_H_
