#include "ScreenShake.h"

#include "CombatRules.h"

namespace combat
{
    int16_t ScreenShakeRules::Offset(uint32_t frame) const
    {
        if (frame >= Frames() || (frame & 1) != 0)
        {
            return 0;
        }
        // The pass (frame / (2 * steps)): d0 less decay for each pass before it (subq.w: a word)
        const uint32_t pass = frame / (2u * steps);
        return static_cast<int16_t>(static_cast<uint16_t>(amplitude - pass * decay));
    }

    ScreenShakeRules MakeScreenShakeRules(const CombatRules& combat)
    {
        ScreenShakeRules r;
        r.passes = static_cast<uint32_t>(combat.Get("screen_shake", "passes"));
        r.amplitude = static_cast<uint16_t>(combat.Get("screen_shake", "amplitude"));
        r.steps = static_cast<uint32_t>(combat.Get("screen_shake", "steps"));
        r.decay = static_cast<uint16_t>(combat.Get("screen_shake", "decay"));
        return r;
    }
}
