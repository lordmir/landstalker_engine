#include "SessionSounds.h"

#include <algorithm>

void QueueSessionSounds(const RoomSession::Events& events, SoundQueue& queue)
{
    // A place past the end, or none, is after them all
    const std::size_t sounds = events.sounds.size();
    const std::size_t actions = events.action_sounds.size();
    const auto [music_sounds, music_actions] = events.music_at.value_or(std::pair{sounds, actions});
    std::size_t next_sound = 0;
    const auto sounds_to = [&](std::size_t place) {
        for (; next_sound < std::min(place, sounds); ++next_sound)
        {
            queue.Trap(events.sounds[next_sound]);
        }
    };
    const auto music = [&] {
        sounds_to(music_sounds);
        if (events.music)
        {
            queue.Trap(*events.music);
        }
    };
    bool music_queued = false;
    for (std::size_t k = 0; k < actions; ++k)
    {
        if (!music_queued && k >= music_actions)
        {
            music_queued = true;
            music();
        }
        sounds_to(k < events.action_sounds_at.size() ? events.action_sounds_at[k] : sounds);
        queue.Trap(events.action_sounds[k]);
    }
    if (!music_queued)
    {
        music();
    }
    sounds_to(sounds);
}

void QueueFridaySounds(const friday::Frame& frame, SoundQueue& queue)
{
    for (const uint16_t word : frame.sounds)
    {
        queue.Trap(word);
    }
}
