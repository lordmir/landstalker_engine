#ifndef _STORY_FLAGS_H_
#define _STORY_FLAGS_H_

#include <cstddef>
#include <cstdint>
#include <vector>

// How far the story has gone, as the game keeps it: a set of numbered flags (g_Flags, flag n being
// bit n % 8 of byte n / 8), which the room tables test (see RoomEntityFlags). All clear to start
// with. (A new game is all clear but for a few flags the intro sets, LoadGame, mapload.asm, which no
// room's entities depend on.)
class StoryFlags
{
public:
    bool IsSet(uint16_t flag) const
    {
        return flag < flags.size() && flags[flag];
    }
    void Set(uint16_t flag, bool set = true)
    {
        if (flag >= flags.size())
        {
            if (!set)
            {
                return;
            }
            flags.resize(static_cast<std::size_t>(flag) + 1);
        }
        flags[flag] = set;
    }

private:
    std::vector<bool> flags;
};

#endif // _STORY_FLAGS_H_
