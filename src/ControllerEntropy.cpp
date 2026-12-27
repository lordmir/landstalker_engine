#include "ControllerEntropy.h"

#include "combat/CombatRules.h"

#include <algorithm>

uint8_t ControllerEntropy::High(std::size_t in_use) const
{
    // clr.w d6 (the player); move.w #d6_start,d6; per slot projected addi.w #d6_step,d6 (a word)
    const std::size_t projected = std::min(in_use, slots);
    const uint16_t d6 = static_cast<uint16_t>(d6_start + d6_step * projected);
    return static_cast<uint8_t>(d6 >> 8);
}

uint16_t ControllerEntropy::Add(uint8_t h, uint8_t pad1, uint8_t pad2)
{
    const uint16_t high = static_cast<uint16_t>(h << 8);
    // ReadControllerReg for pad 1: d6.b = raw1, add.w d6; not.b d6 (g_Controller1State = pad1)
    const uint8_t raw1 = static_cast<uint8_t>(~pad1);
    uint16_t added = static_cast<uint16_t>(high | raw1);
    // ReadControllerInput's neg.b d6 (of the pressed byte), add.w d6
    added = static_cast<uint16_t>(added + (high | static_cast<uint8_t>(-pad1)));
    // ReadControllerReg for pad 2: d6.b = raw2, add.w d6
    added = static_cast<uint16_t>(added + (high | static_cast<uint8_t>(~pad2)));
    return added;
}

ControllerEntropy MakeControllerEntropy(const CombatRules& combat)
{
    ControllerEntropy entropy;
    entropy.d6_start = static_cast<uint16_t>(combat.Get("controller_read", "d6_start"));
    entropy.d6_step = static_cast<uint16_t>(combat.Get("controller_read", "d6_step"));
    entropy.slots = static_cast<std::size_t>(combat.Get("controller_read", "slots"));
    return entropy;
}
