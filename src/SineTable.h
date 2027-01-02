#ifndef _SINE_TABLE_H_
#define _SINE_TABLE_H_

#include <array>
#include <cstddef>
#include <cstdint>

// The game's sine table (SineTable: Sine and Cosine, script_visualfx.asm), from the archive's
// graphics/effects/SineTable.yaml: 256 steps to a turn, in 256ths. The room view's effects
// (VisualEffect) and the island map's flight both read it. (Until the archives have that file the Spell
// Book's is computed, the same values: RoomDialogue.cpp's GameSine.)
struct SineTable
{
    static constexpr std::size_t STEPS = 256;
    std::array<int16_t, STEPS> values{};

    // The sine of any angle, in steps (the code's table index is a byte)
    int Sine(int angle) const { return values[static_cast<std::size_t>(angle) & (STEPS - 1)]; }

    bool operator==(const SineTable&) const = default;
};

#endif // _SINE_TABLE_H_
