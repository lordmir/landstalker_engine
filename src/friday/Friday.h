#ifndef _FRIDAY_H_
#define _FRIDAY_H_

#include "friday/FridayRules.h"
#include "state/GameState.h"

#include <cstdint>
#include <vector>

// Friday's overlay animation: UpdateFridayAnimation (fridayanimation.asm), which the start of every
// WaitUntilVBlank runs (vdpcopy.asm), so on every frame the game waits for, whatever the game is
// doing (its frames, a text's, a fade's, a cutscene's), but while the screen is blanked (the H-int
// line parked at 24: g_VDPReg10_HIntLine $8A18, from FadeOutToDarkness's end or LoadRoom to
// FadeInFromDarkness) or the inventory's window covers it (g_VDPReg18_WindowVPos $921C). The game's
// code starts a state by writing GameState::Transient::Friday::current and next (Start); a state
// that ends goes on to next. Logic only: what it drew and played is the frame's FridayFrame.
namespace friday
{
    // fridayanim.inc: each state's first value (a state that starts there, then runs from the
    // next: FLY_UP $01 then $02...)
    constexpr uint8_t OFF = 0x00;
    constexpr uint8_t FLY_UP = 0x01;
    constexpr uint8_t HOVER = 0x11;
    constexpr uint8_t PERCH = 0x21;
    constexpr uint8_t FLAP = 0x22;
    constexpr uint8_t FROZEN = 0x23;
    constexpr uint8_t FROZEN2 = 0x24;
    constexpr uint8_t SHAKE = 0x25;
    constexpr uint8_t FLY_DOWN = 0x31;
    constexpr uint8_t SPELL = 0x41;
    constexpr uint8_t PATH_1 = 0x51;
    // PATH_n, n 1 to 15 ($51, $53... $6D)
    constexpr uint8_t Path(int n) { return static_cast<uint8_t>(PATH_1 + 2 * (n - 1)); }
    // The state's name ("FLY_UP", "PATH_3": the value that runs on after its start too), or "" for a
    // value past PATH_15's ($6F on: cleared)
    const char* StateName(uint8_t value);

    // What a frame's step did besides the state: the tiles it queued (LoadSpriteTilesQueued's d0-d3:
    // the graphic, its VRAM tile, how many tiles and the frame's first), the sounds it sent (trap
    // #0's word) and the colours it wrote to CRAM (the VDP command, then the word), in order
    struct TileLoad
    {
        uint32_t graphic = 0;
        uint16_t vram = 0;
        uint16_t count = 0;
        uint16_t frame = 0;
        bool operator==(const TileLoad&) const = default;
    };
    struct CramWrite
    {
        uint32_t command = 0;
        uint16_t colour = 0;
        bool operator==(const CramWrite&) const = default;
    };
    struct Frame
    {
        bool stepped = false; // UpdateFridayAnimation ran past its gates (her state not OFF)
        std::vector<TileLoad> tiles;
        std::vector<uint16_t> sounds;
        std::vector<CramWrite> cram;
        bool operator==(const Frame&) const = default;
    };

    // The screen's state the step is gated by: blanked (g_VDPReg10_HIntLine $8A18) and the window
    // over it (g_VDPReg18_WindowVPos $921C)
    struct Gate
    {
        bool blanked = false;
        bool window = false;
    };

    using State = GameState::Transient::Friday;

    // One UpdateFridayAnimation: nothing if her state is OFF or gate stops it; else the state's step
    // as the game's code runs it, its byte and word arithmetic, its sway table's reads past the
    // table (the 17th tick of a flight up reads the code after it), its DIVS. A path state whose
    // path was never started (State::path NO_PATH) ends at once (the game would read from address 0).
    Frame Step(State& state, const FridayRules& rules, Gate gate = {});

    // The game's writes: g_FridayAnimation1 = current, g_FridayAnimation2 = next (the revive's
    // FLY_UP then HOVER, the rescue's PERCH then HOVER)
    void Start(State& state, uint8_t current, uint8_t next);
}

#endif // _FRIDAY_H_
