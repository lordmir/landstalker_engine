#ifndef _MUSIC_CLOCK_H_
#define _MUSIC_CLOCK_H_

#include <cstdint>

// The sound driver as the game's code waits on it, one game frame at a time (RestoreBGM's
// WaitUntilZ80Ready: the Z80's $1303, FM1's channel-idle flag, tested once a frame). The engine's
// audio renders ahead of the game on its own thread, so asking it would make how many frames the
// game waits depend on timing: a clock instead gets the same commands and is moved on exactly a
// frame at a time, on the game's thread, by the game (MakeDriverClock: a silent driver of its own,
// made with sound or without, so the frames waited don't depend on a sound device). The
// tests' (TestMusicClock) says a channel is done a set number of frames after a command.
class MusicClock
{
public:
    virtual ~MusicClock() = default;
    // A command sent to the sound driver (a track's or an effect's id, or a driver command)
    virtual void Command(uint8_t command) = 0;
    // A game frame (1/60 s) has passed
    virtual void Advance() = 0;
    // Whether the channel's data has ended (0-9: FM1-FM6, PSG1-PSG3, noise; Cube_IsChannelDone)
    virtual bool ChannelDone(uint8_t channel) const = 0;
};

#endif // _MUSIC_CLOCK_H_
