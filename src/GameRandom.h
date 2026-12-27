#ifndef _GAME_RANDOM_H_
#define _GAME_RANDOM_H_

#include <cstdint>

// The game's random numbers (g_RNG): a 16-bit seed that each number steps on (GenerateRandomNumber,
// systemutil.asm) and that every frame's VBlank interrupt moves on by one (HandleVBlankInterrupt,
// interrupts.asm), so where a number is drawn in time changes it. The same numbers on every
// platform. Each live read of the joypad adds to the seed too (ReadControllerInput:
// ControllerEntropy, Add).
class GameRandom
{
public:
    explicit GameRandom(uint16_t seed = 0) : seed(seed) {}

    // A number from 0 to range - 1 (range up to $FFFF): seed = seed * 13 + 7, then the top half
    // of seed * range
    int Next(int range)
    {
        seed = static_cast<uint16_t>(seed * 13u + 7u);
        return static_cast<int>((static_cast<uint32_t>(seed) * static_cast<uint16_t>(range)) >> 16);
    }
    // A frame is over (the VBlank interrupt)
    void OnVBlank() { ++seed; }
    // The controller reads' add.w into the seed (ControllerEntropy::Add)
    void Add(uint16_t amount) { seed = static_cast<uint16_t>(seed + amount); }

    uint16_t GetSeed() const { return seed; }
    void SetSeed(uint16_t value) { seed = value; }

private:
    uint16_t seed;
};

#endif // _GAME_RANDOM_H_
