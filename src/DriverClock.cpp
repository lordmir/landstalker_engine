#include "DriverClock.h"

#include "assets/AssetSource.h"

#include <cube_audio_driver/Driver.h>

#include <array>
#include <cstdint>

namespace
{
    // The clock's own rate (not the sound device's): 800 samples a frame, so a frame is exact
    constexpr uint32_t CLOCK_RATE = 48000;

    class DriverClock : public MusicClock
    {
    public:
        explicit DriverClock(const SoundBank& bank)
        {
            driver.reset(Cube_Create(CLOCK_RATE));
            if (!driver || Cube_LoadInstruments(driver.get(), bank.instruments.data(), bank.instruments.size(),
                                                bank.parameters.data(), bank.parameters.size()) != CUBE_OK)
            {
                driver.reset();
                return;
            }
            for (const auto& [id, yaml] : bank.tracks)
            {
                CubeTrackInfo info{};
                Cube_LoadTrack(driver.get(), id, yaml.data(), yaml.size(), &info);
            }
        }
        void Command(uint8_t command) override
        {
            if (driver)
            {
                Cube_Command(driver.get(), command, 0);
            }
        }
        void Advance() override
        {
            // A game frame's samples (1/60 s)
            if (driver)
            {
                std::array<int16_t, 2 * (CLOCK_RATE / 60)> pcm;
                Cube_Render(driver.get(), pcm.data(), CLOCK_RATE / 60);
            }
        }
        bool ChannelDone(uint8_t channel) const override
        {
            // Without a driver nothing plays: done at once
            return !driver || Cube_IsChannelDone(driver.get(), channel);
        }

    private:
        std::unique_ptr<CubeDriver, decltype(&Cube_Destroy)> driver{nullptr, Cube_Destroy};
    };
}

std::unique_ptr<MusicClock> MakeDriverClock(const SoundBank& bank)
{
    return std::make_unique<DriverClock>(bank);
}
