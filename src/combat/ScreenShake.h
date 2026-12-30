#ifndef _COMBAT_SCREEN_SHAKE_H_
#define _COMBAT_SCREEN_SHAKE_H_

#include <cstdint>

struct CombatRules;

// (CB12B) ScreenShake (code/gamelogic/ai/screenshake.asm), the bosses' quake (the stone and gold
// warrior's slam and hammer, Gola's quake): both planes' vertical scroll (g_VSRAMData's two words)
// nudged by the pass's amplitude and back, each write shown at a VBlank of its own
// (FlushDMACopyQueue), `steps` nudges a pass, `passes` passes, the amplitude falling by `decay`
// after each, by combat.yaml's screen_shake section. Nothing else runs meanwhile: the game's code
// waits inside the call. The engine resolves the call at once (the random numbers' VBlank steps,
// Frames(), taken in the AI's tick) and shows its frames after (RoomSession's SHAKE step), frozen
// but for the planes' offset, Friday and the music.
namespace combat
{
    struct ScreenShakeRules
    {
        // moveq #passes - 1,d7 and move.w #steps - 1,d6 (dbf counts: the YAML's are the counts),
        // move.w #amplitude,d0, subq.w #decay,d0
        uint32_t passes = 0; // (1-128: moveq's)
        uint16_t amplitude = 0;
        uint32_t steps = 0;  // (1-65536: move.w's)
        uint16_t decay = 0;

        // The VBlanks the call waits for: two a nudge (there and back)
        uint32_t Frames() const { return 2u * passes * steps; }
        // The planes' offset (pixels, added to VSRAM's) frame shows, 0-based: the pass's amplitude on
        // the nudge's first VBlank, 0 on its second (the add.w, then the sub.w); past the last, 0
        int16_t Offset(uint32_t frame) const;
    };
    // From combat.yaml's screen_shake (CombatRules' ranges keep each value in its operand's width)
    ScreenShakeRules MakeScreenShakeRules(const CombatRules& combat);
}

#endif // _COMBAT_SCREEN_SHAKE_H_
