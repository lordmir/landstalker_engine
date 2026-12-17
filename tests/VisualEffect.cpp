// c++ -std=c++20 -Isrc tests/VisualEffect.cpp src/VisualEffect.cpp -o /tmp/test-effects
#include "VisualEffect.h"
#include <cassert>

int main()
{
    using Id = VisualEffect::Id;
    constexpr int lengths[] = {81, 81, 128, 128, 8, 8, 8, 778, 449, 778, 449};
    for (int index = 0; index < 11; ++index)
    {
        VisualEffect fx;
        const auto id = static_cast<Id>(index);
        fx.Start(id);
        for (int f = 0; f < lengths[index]; ++f)
        {
            const int sound = fx.Tick();
            assert(fx.Active());
            assert(fx.Count() >= 0 && fx.Count() <= 40);
            if (id <= Id::PAD_ALT)
            {
                assert(fx.Sweep() == f);
                assert(sound == (f == 0 ? 0x4D : 0));
            }
            if (id == Id::BLACK) assert(fx.Colour(0x00E) == 0x444);
            if (id == Id::WHITE) assert(fx.Colour(0x00E) == 0xAAA);
            if (id == Id::RED) assert(fx.Colour(0xEEE) == 0x00E);
            if (id == Id::TREE_OUT && f >= 123) assert(fx.Colour(0xEEE) == 0);
            if (id == Id::TREE_IN && f == 127) assert(fx.LineOffset(11) == 0);
            if (id == Id::NOLE_OUT || id == Id::ALT_OUT)
            {
                if (f == 177) assert(sound == 0x6B);
                if (f == 672) assert(sound == 0x4D);
                if (f == 777) assert(fx.Count() == 40 && fx.Colour(0) == 0xEEE);
            }
            if (id == Id::NOLE_IN || id == Id::ALT_IN)
            {
                if (f == 0) assert(fx.Colour(0) == 0xEEE);
                if (f == 448) assert(fx.Colour(0x248) == 0x248);
            }
        }
        fx.Tick();
        assert(!fx.Active() && fx.Count() == 0 && fx.Colour(0x248) == 0x248);
    }
    assert(VisualEffect::BandEnd(0, 0) == 0);
    assert(VisualEffect::BandEnd(80, 0) == 223);
}
