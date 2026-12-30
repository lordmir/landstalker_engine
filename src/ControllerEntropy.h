#ifndef _CONTROLLER_ENTROPY_H_
#define _CONTROLLER_ENTROPY_H_

#include <cstddef>
#include <cstdint>

struct CombatRules;

// What each live controller read adds to the game's random numbers (g_RNG, GameRandom). The read
// (ProcessControlScript's UpdateControllerInputs, ReadControllerInput and ReadControllerReg,
// systemutil.asm) adds d6 into g_RNG three times (add.w): pad 1's raw byte, its neg.b, pad 2's raw
// byte. The reads write only d6's low byte, so each add carries the high byte H the caller left:
//
//   g_RNG += $300 * H + raw1 + ((raw1 + 1) & $FF) + raw2      (mod $10000)
//
// raw being a pad's active-low byte (SACBRLDU, 1 released: the pressed buttons' complement, an
// absent pad $FF). In a frame the pad is read in, H is what ProjectAllSprites (LoadSprites, the
// last frame's :46) left: d6_start as slot 1 is projected, d6_step more for each slot it projects,
// the slots in use up to the table's end and at most `slots` (its dbf). Its values are the
// archive's (entities/combat.yaml controller_read, read from each release's code); the shape of the
// reads, which liblandstalker checks, is the formula's. Gaps (frames whose d6 comes from other
// code: the first after a room change, those after floor handlers that set d6, the menus' and
// dialogue's own reads) are listed in docs/assets_format.md.
struct ControllerEntropy
{
    uint16_t d6_start = 0;
    uint16_t d6_step = 0;
    std::size_t slots = 0;

    // d6's high byte as ProjectAllSprites leaves it with in_use slots in use before the table's end.
    // The game's table holds 15; past `slots` its loop stops (dbf), which is the engine's rule for a
    // room with more entities than that: their H is the full table's.
    uint8_t High(std::size_t in_use) const;
    // What one read adds to g_RNG, d6's high byte h, the pads' pressed buttons (g_Controller1State's
    // bits: 1 pressed)
    static uint16_t Add(uint8_t h, uint8_t pad1, uint8_t pad2);
};

// From combat.yaml's controller_read (CombatRules' ranges keep them to their operands)
ControllerEntropy MakeControllerEntropy(const CombatRules& combat);

#endif // _CONTROLLER_ENTROPY_H_
