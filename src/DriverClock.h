#ifndef _DRIVER_CLOCK_H_
#define _DRIVER_CLOCK_H_

#include "MusicClock.h"

#include <memory>

struct SoundBank;

// The game's MusicClock: a silent Cube driver with the archive's instruments and tracks (no samples:
// the clock is asked only about the music's channels), moved on a game frame (1/60 s) at a time. It
// needs no sound device, so a session waits the same frames with sound or without (main makes it
// whether or not the sound starts; the scenario harness makes it too). Without a driver (the bank's
// instruments unreadable) every channel reads done.
std::unique_ptr<MusicClock> MakeDriverClock(const SoundBank& bank);

#endif // _DRIVER_CLOCK_H_
