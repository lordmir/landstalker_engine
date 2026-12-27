#ifndef _AUDIO_H_
#define _AUDIO_H_

#include <cube_audio_driver/Driver.h>
#include <SDL3/SDL_audio.h>
#include <array>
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
// As in the game, sounds wait in a queue of four and go to the driver one a frame (OnTick): the
// game's sound queue (trap #0) is sent on at each VBlank by ProcessSoundQueue (interrupts.asm).
class Audio
{
public:
    explicit Audio(const AssetSource& assets);
    ~Audio();
    Audio(const Audio&) = delete;
    Audio& operator=(const Audio&) = delete;

    // Start playing: sounds queued before then wait (the room and its music are set up first)
    bool Start();
    // Play a room's music (RoomInfo::music: a track, or the driver's fade out, stop or mute). A track
    // that is already the current one is dropped, as the game does; fade out, stop and mute are
    // always sent. CUBE_STOP for none.
    void PlayRoomMusic(uint8_t track);
    void PlayEffect(uint8_t id);
    // A sound command as the game's trap #0 sends it: a track as PlayRoomMusic, an effect as
    // PlayEffect (an action's jingle, RestoreBGM)
    void PlayCommand(uint8_t command);
    // Once a game frame (60 a second): send the next queued sound on to the driver
    void OnTick();

private:
    void Queue(uint8_t command);
    void Send(uint8_t command);
    void OpenSdl(const SoundBank& bank);
    bool CommandSdl(uint8_t id);
    static void SDLCALL Fill(void* userdata, SDL_AudioStream* stream, int needed, int total);

    uint8_t music = CUBE_STOP;           // The current track (the game's g_BGMStack top)
    uint8_t last_room_music = CUBE_STOP; // The last room music command, to restart after a fallback
    bool started = false;
    std::array<uint8_t, 4> queue{}; // 0: free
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
