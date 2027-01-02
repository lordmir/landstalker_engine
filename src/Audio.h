#ifndef _AUDIO_H_
#define _AUDIO_H_

#include "SoundQueue.h"

#include <cube_audio_driver/Driver.h>
#include <SDL3/SDL_audio.h>
#include <cstdint>
#include <memory>
#include <optional>

class AssetSource;
struct SoundBank;

// The game's music and sound effects, played by the Cube audio driver. Natively, SDL renders it on
// its own audio thread. On the web, SDL's audio runs on the page's main thread, so the sound stops
// whenever the engine is busy: there the driver runs in an AudioWorklet instead
// (src/web/cube_audio.js), on the browser's audio thread, and SDL is only used where the browser
// can't (see cube_audio.js).
//
// As in the game, every sound is a trap #0 word into the game's sound queue (SoundQueue: four
// slots), and each game frame's VBlank sends one entry on to the driver (OnTick: ProcessSoundQueue):
// effects, music and the driver's commands alike.
class Audio
{
public:
    explicit Audio(const AssetSource& assets);
    ~Audio();
    Audio(const Audio&) = delete;
    Audio& operator=(const Audio&) = delete;

    // Start playing: sounds queued before then wait (the room and its music are set up first)
    bool Start();
    // trap #0: a sound command (an effect, a track or a driver command) as the game queues it, the
    // param byte high (SoundQueue::Trap)
    void Trap(uint16_t word) { sounds.Trap(word); }
    // The queue the traps go into (QueueSessionSounds')
    SoundQueue& Queue() { return sounds; }
    // Once a game frame (60 a second), as the VBlank: the queue's next entry on to the driver
    void OnTick();

private:
    void Send(uint8_t command);
    void OpenSdl(const SoundBank& bank);
    bool CommandSdl(uint8_t id);
    static void SDLCALL Fill(void* userdata, SDL_AudioStream* stream, int needed, int total);

    SoundQueue sounds;
    // The last track or fade out, stop or mute sent, to start the track again after a fallback
    uint8_t last_music = CUBE_STOP;
    bool started = false;
    std::unique_ptr<CubeDriver, decltype(&Cube_Destroy)> driver{nullptr, Cube_Destroy};
    // Destroying the stream waits for its callback, which needs the driver.
    std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)> stream{nullptr, SDL_DestroyAudioStream};
#ifdef __EMSCRIPTEN__
    int worklet = 0; // The page's handle for the worklet playing the sound (cube_audio.js), or 0
    // The bank, kept while the worklet plays, to fall back to SDL with if it fails (even after starting)
    std::unique_ptr<SoundBank> fallback;
#endif
};

#endif
