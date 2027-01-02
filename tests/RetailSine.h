#ifndef _TESTS_RETAIL_SINE_H_
#define _TESTS_RETAIL_SINE_H_

#include "SineTable.h"

// The game's SineTable (code/misc/data), the same in every release: trunc(256 sin), 256 steps to a turn.
// Its first quarter as the game has it; the rest follows from it.
inline SineTable RetailSine()
{
    constexpr int QUARTER[65] = {0, 6, 12, 18, 25, 31, 37, 43, 49, 56, 62, 68, 74, 80, 86, 92, 97, 103, 109, 115,
        120, 126, 131, 136, 142, 147, 152, 157, 162, 167, 171, 176, 181, 185, 189, 193, 197, 201, 205, 209, 212, 216, 219,
        222, 225, 228, 231, 234, 236, 238, 241, 243, 244, 246, 248, 249, 251, 252, 253, 254, 254, 255, 255, 255, 256};
    SineTable table;
    for (int step = 0; step < 256; ++step)
    {
        const int half = step % 128;
        const int value = QUARTER[half <= 64 ? half : 128 - half];
        table.values[static_cast<std::size_t>(step)] = static_cast<int16_t>(step < 128 ? value : -value);
    }
    return table;
}

#endif // _TESTS_RETAIL_SINE_H_
