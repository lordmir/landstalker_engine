#ifndef _AUDIO_H_
#define _AUDIO_H_

#include <cube_audio_driver/Driver.h>
#include <SDL3/SDL_audio.h>
#include <memory>

class AssetSource;

class Audio
{
public:
    explicit Audio(const AssetSource& assets);
    bool Start();
    void PlayRoomMusic(uint8_t bgm);
    void PlayEffect(uint8_t id);

private:
    bool Command(uint8_t id);
    static void SDLCALL Fill(void* userdata, SDL_AudioStream* stream, int needed, int total);

    uint8_t music = CUBE_STOP;
    std::unique_ptr<CubeDriver, decltype(&Cube_Destroy)> driver{nullptr, Cube_Destroy};
    // Destroying the stream waits for its callback, which needs the driver.
    std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)> stream{nullptr, SDL_DestroyAudioStream};
};

#endif
