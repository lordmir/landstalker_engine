#pragma once

#include <array>
#include <cstdint>
#include <random>

// VisualFXTable order. Advance once per game tick while the room is stopped.
class VisualEffect
{
public:
    enum class Id { PAD, PAD_ALT, TREE_OUT, TREE_IN, BLACK, WHITE, RED, NOLE_OUT, NOLE_IN, ALT_OUT, ALT_IN };
    struct Star
    {
        int radius = 0, angle = 0, age = 255, speed = 0;
        int x = 0, y = 0;
    };

    static constexpr int NOLE_LEAD = 60 + 3 * 19 + 60;
    static constexpr int NOLE_TAIL_START = 361 + 30;
    static constexpr int Duration(Id effect)
    {
        if (effect <= Id::PAD_ALT) return 81;
        if (effect <= Id::TREE_IN) return 128;
        if (effect <= Id::RED) return 8;
        return effect == Id::NOLE_IN || effect == Id::ALT_IN ? NOLE_TAIL_START + 1 + 3 * 19 : NOLE_LEAD + 601;
    }
    Id GetId() const { return id; }
    void Start(Id effect);
    bool Active() const { return frame >= 0; }
    int Tick(); // Sound id, or zero
    int LineOffset(int y) const;
    bool Waves() const { return Active() && (id == Id::TREE_OUT || id == Id::TREE_IN); }
    int Sweep() const { return id <= Id::PAD_ALT ? frame - 1 : -1; }
    static int BandEnd(int tick, int band);
    uint16_t Colour(uint16_t colour) const;
    uint16_t StarColour(uint16_t colour) const;
    const Star* Stars() const { return stars.data(); }
    int Count() const { return count; }
    int Cycle() const { return cycle; }
    int PaletteKey() const { return (brightness + 7 + 16 * dim) * 4 + flash; }

private:
    Id id = Id::PAD;
    int frame = -1, brightness = 0, dim = 0, flash = 0;
    int count = 0, cycle = 0;
    std::array<Star, 40> stars{};
    std::mt19937 rng{1};
    int Random(int range);
    void Animate(int number);
};
