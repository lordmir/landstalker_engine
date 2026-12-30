#include "Audio.h"
#include "AssetSource.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <stdexcept>
#include <vector>

namespace
{
    constexpr int RATE = 48000;
    constexpr int FRAME_BYTES = 2 * sizeof(int16_t);
}

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>

// The page's side (src/web/cube_audio.js): the driver in an AudioWorklet
EM_JS(int, cube_worklet_supported, (), {
    const reason = Module.cubeAudio ? Module.cubeAudio.unsupportedReason() : "the build has no worklet";
    if (reason) {
        (Module.printErr || console.warn)("Playing sound on the page's main thread: " + reason);
        return 0;
    }
    return 1;
});
EM_JS(int, cube_worklet_open, (const uint8_t* bank, size_t size), {
    return Module.cubeAudio.open(HEAPU8.slice(bank, bank + size).buffer);
});
EM_JS(void, cube_worklet_command, (int handle, int id), { Module.cubeAudio.command(handle, id); });
EM_JS(void, cube_worklet_start, (int handle), { Module.cubeAudio.start(handle); });
EM_JS(int, cube_worklet_state, (int handle), { return Module.cubeAudio.state(handle); });
EM_JS(void, cube_worklet_close, (int handle), { Module.cubeAudio.close(handle); });

namespace
{
    // The bank for the worklet (CubeProcessor.Unpack, cube_processor.js): five sections, each a
    // 32-bit little-endian length and its bytes, then the number of tracks and, for each, its
    // command, length and YAML
    std::vector<uint8_t> PackBank(const SoundBank& bank)
    {
        std::vector<uint8_t> out;
        const auto put32 = [&out](std::size_t value)
        {
            for (int shift = 0; shift < 32; shift += 8)
            {
                out.push_back(static_cast<uint8_t>(value >> shift));
            }
        };
        const auto put = [&](const auto& bytes)
        {
            put32(bytes.size());
            out.insert(out.end(), bytes.begin(), bytes.end());
        };
        put(bank.instruments);
        put(bank.parameters);
        put(bank.samples);
        put(bank.pcm0);
        put(bank.pcm1);
        put32(bank.tracks.size());
        for (const auto& [id, yaml] : bank.tracks)
        {
            out.push_back(id);
            put(yaml);
        }
        return out;
    }
}
#endif

namespace
{
    bool IsEffect(uint8_t command)
    {
        return command >= CUBE_PLAY_FIRST_SFX && command <= 0x7A;
    }
}

Audio::Audio(const AssetSource& assets)
{
    SoundBank bank = assets.GetSoundBank();
#ifdef __EMSCRIPTEN__
    if (cube_worklet_supported())
    {
        const auto packed = PackBank(bank);
        worklet = cube_worklet_open(packed.data(), packed.size());
        fallback = std::make_unique<SoundBank>(std::move(bank));
        return;
    }
#endif
    OpenSdl(bank);
}

Audio::~Audio()
{
#ifdef __EMSCRIPTEN__
    if (worklet)
    {
        cube_worklet_close(worklet);
    }
#endif
}

void Audio::OpenSdl(const SoundBank& bank)
{
    driver.reset(Cube_Create(RATE));
    if (!driver)
    {
        throw std::runtime_error("Cannot create Cube audio driver");
    }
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

// Leave the sound paused while preparing the room and selecting its music.
bool Audio::Start()
{
    started = true;
#ifdef __EMSCRIPTEN__
    if (worklet)
    {
        cube_worklet_start(worklet);
        return true;
    }
#endif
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

bool Audio::CommandSdl(uint8_t id)
{
    if (!stream)
    {
        return false;
    }
    // SDL holds this same lock during Fill. Only issue commands between renders.
    if (!SDL_LockAudioStream(stream.get()))
    {
        return false;
    }
    const auto result = Cube_Command(driver.get(), id, 0);
    SDL_UnlockAudioStream(stream.get());
    return result == CUBE_OK;
}

void Audio::Send(uint8_t command)
{
#ifdef __EMSCRIPTEN__
    if (worklet)
    {
        cube_worklet_command(worklet, command); // The worklet stops the music itself if it can't play it
        return;
    }
#endif
    if (!CommandSdl(command) && !IsEffect(command))
    {
        // A partial archive may be missing the new room's track.
        CommandSdl(CUBE_STOP);
    }
}

// As trap #0 (Trap00Handler, startup.asm): into the first free slot, or over the last when all four
// are taken
void Audio::Queue(uint8_t command)
{
    const auto free = std::find(queue.begin(), queue.end(), 0);
    *(free == queue.end() ? queue.end() - 1 : free) = command;
}

void Audio::OnTick()
{
#ifdef __EMSCRIPTEN__
    if (worklet)
    {
        const int state = cube_worklet_state(worklet);
        if (state < 0)
        {
            // The worklet failed (cube_audio.js logs why): play on the main thread instead, from
            // the music it was playing
            cube_worklet_close(worklet);
            worklet = 0;
            try
            {
                if (!fallback)
                {
                    throw std::runtime_error("no sound bank kept");
                }
                OpenSdl(*fallback);
                if (started)
                {
                    Start();
                }
                if (last_room_music < CUBE_PLAY_FIRST_SFX)
                {
                    Send(last_room_music);
                }
            }
            catch (const std::exception& e)
            {
                SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Continuing without sound: %s", e.what());
                stream.reset();
                driver.reset();
            }
            fallback.reset();
        }
    }
#endif
    // ProcessSoundQueue (interrupts.asm): the first sound, the rest moving up a slot
    if (queue.front() != 0)
    {
        const uint8_t command = queue.front();
        std::move(queue.begin() + 1, queue.end(), queue.begin());
        queue.back() = 0;
        Send(command);
    }
}

void Audio::PlayRoomMusic(uint8_t track)
{
    // The driver's commands are the game's sound commands (RoomMusic::tracks). As
    // ProcessSoundQueue (interrupts.asm): a music track is dropped if it is the current one
    // (g_BGMStack's top); fade out, stop and mute are always sent and leave the current track
    // as it was, so a room that faded the music doesn't make the same track start again after it.
    // Only tracks below the last one become current (cmpi.b #$40 / bge.s _sndDone).
    if (track < CUBE_PLAY_FIRST_SFX - 1)
    {
        if (track == music)
        {
            return;
        }
        music = track;
    }
    last_room_music = track;
    Queue(track);
}

void Audio::PlayCommand(uint8_t command)
{
    if (IsEffect(command))
    {
        PlayEffect(command);
    }
    else
    {
        PlayRoomMusic(command);
    }
}

void Audio::PlayEffect(uint8_t id)
{
    if (IsEffect(id))
    {
        Queue(id);
    }
}
