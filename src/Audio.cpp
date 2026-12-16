#include "Audio.h"
#include "AssetSource.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <stdexcept>

namespace
{
    constexpr int RATE = 48000;
    constexpr int FRAME_BYTES = 2 * sizeof(int16_t);

    // LoadRoomMusic, code/maps/mapload.asm. Use the initial story state.
    constexpr std::array<uint8_t, 20> ROOM_MUSIC = {
        0x25, 0x03, 0x13, 0x01, 0x02, 0x21, 0x23, 0x1D, 0x13, 0x26,
        0x27, 0x0A, 0x14, 0x2B, 0x2A, 0x22, 0x15, 0x29, CUBE_FADE_OUT, CUBE_MUTE
    };
}

Audio::Audio(const AssetSource& assets) : driver(Cube_Create(RATE), Cube_Destroy)
{
    if (!driver)
    {
        throw std::runtime_error("Cannot create Cube audio driver");
    }
    const auto bank = assets.GetSoundBank();
    if (Cube_LoadInstruments(driver.get(), bank.instruments.data(), bank.instruments.size(),
        bank.parameters.data(), bank.parameters.size()) != CUBE_OK)
    {
        throw std::runtime_error("Invalid sound instruments");
    }
    if (!bank.samples.empty() && (bank.pcm0.empty() || bank.pcm1.empty() ||
        Cube_LoadSamples(driver.get(), bank.samples.data(), bank.samples.size(),
        bank.pcm0.data(), bank.pcm0.size(), bank.pcm1.data(), bank.pcm1.size()) != CUBE_OK))
    {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Invalid PCM bank, playing without samples");
    }
    for (const auto& [id, yaml] : bank.tracks)
    {
        CubeTrackInfo info{};
        if (Cube_LoadTrack(driver.get(), id, yaml.data(), yaml.size(), &info) != CUBE_OK)
        {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Skipping invalid audio command 0x%02X", id);
        }
    }

    if (!(SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO))
    {
        throw std::runtime_error(SDL_GetError());
    }
    const SDL_AudioSpec spec{SDL_AUDIO_S16, 2, RATE};
    stream.reset(SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, Fill, driver.get()));
    if (!stream)
    {
        throw std::runtime_error(SDL_GetError());
    }
}

// Leave the stream paused while preparing the room and selecting its music.
bool Audio::Start()
{
    if (!SDL_ResumeAudioStreamDevice(stream.get()))
    {
        return false;
    }
    SDL_Log("Cube audio on %s at %d Hz", SDL_GetCurrentAudioDriver(), RATE);
    return true;
}

void SDLCALL Audio::Fill(void* userdata, SDL_AudioStream* output, int needed, int)
{
    std::array<int16_t, 1024> pcm;
    while (needed > 0)
    {
        const int frames = std::min(static_cast<int>(pcm.size() / 2), 1 + (needed - 1) / FRAME_BYTES);
        if (Cube_Render(static_cast<CubeDriver*>(userdata), pcm.data(), frames) != CUBE_OK ||
            !SDL_PutAudioStreamData(output, pcm.data(), frames * FRAME_BYTES))
        {
            return;
        }
        needed -= frames * FRAME_BYTES;
    }
}

bool Audio::Command(uint8_t id)
{
    // SDL holds this same lock during Fill. Only issue commands between renders.
    if (!SDL_LockAudioStream(stream.get()))
    {
        return false;
    }
    const auto result = Cube_Command(driver.get(), id, 0);
    SDL_UnlockAudioStream(stream.get());
    return result == CUBE_OK;
}

void Audio::PlayRoomMusic(uint8_t bgm)
{
    const uint8_t next = bgm < ROOM_MUSIC.size() ? ROOM_MUSIC[bgm] : static_cast<uint8_t>(CUBE_STOP);
    if (next == music)
    {
        return;
    }
    if (Command(next))
    {
        music = next;
    }
    else
    {
        // A partial archive may be missing the new room's track.
        Command(CUBE_STOP);
        music = CUBE_STOP;
    }
}

void Audio::PlayEffect(uint8_t id)
{
    if (id >= CUBE_PLAY_FIRST_SFX && id <= 0x7A)
    {
        Command(id);
    }
}
