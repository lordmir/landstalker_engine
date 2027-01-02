#include "screens/Screen.h"

#include "screens/Fade.h"

namespace screens
{

uint16_t Shown::GetColour(int slot) const
{
    if (palette == nullptr)
    {
        return 0;
    }
    const auto s = static_cast<std::size_t>(slot);
    return session_shade && slot < session_shade->slots ? ShadeWord(palette->base[s], session_shade->level) : palette->active[s];
}

int Shown::GetLevel(int slot) const
{
    if (palette == nullptr)
    {
        return BLACK_LEVEL;
    }
    return session_shade && slot < session_shade->slots ? session_shade->level : palette->level[static_cast<std::size_t>(slot)];
}

} // namespace screens
