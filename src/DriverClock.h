#ifndef _DRIVER_CLOCK_H_
#define _DRIVER_CLOCK_H_

#include "MusicClock.h"

#include <memory>

struct SoundBank;

// The instruments and tracks a clock's driver plays, parsed from the archive's YAML: to make many clocks
// of one archive's (the tests) without parsing it for each. Never changed once read; a clock copies it.
struct ClockBank;
std::shared_ptr<const ClockBank> ReadClockBank(const SoundBank& bank);

// The game's MusicClock: a silent Cube driver with the archive's instruments and tracks (no samples:
// the clock is asked only about the music's channels), moved on a game frame (1/60 s) at a time. It
// needs no sound device, so a session waits the same frames with sound or without (main makes it
// whether or not the sound starts; the scenario harness makes it too). Without a driver (the bank's
// instruments unreadable) every channel reads done.
std::unique_ptr<MusicClock> MakeDriverClock(const SoundBank& bank);
std::unique_ptr<MusicClock> MakeDriverClock(const ClockBank& bank);

#endif // _DRIVER_CLOCK_H_
