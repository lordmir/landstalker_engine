#include "DriverClock.h"

#include "assets/AssetSource.h"

#include <cube_audio_driver/src/Sequencer.h>

#include <array>
#include <cstdint>
#include <exception>
#include <map>
#include <optional>

// The bank as the driver parses it. The driver's public interface takes only YAML text, so this uses
// the module's own Sequencer (what its CubeDriver is): a clock is given copies of the parsed bank.
struct ClockBank
{
    std::optional<Cube::Instruments> instruments; // none: unreadable
    std::map<uint8_t, Cube::Track> tracks;        // Driver command -> track; an unreadable one is left out
};

namespace
{
    // The clock's own rate (not the sound device's): 800 samples a frame, so a frame is exact
    constexpr uint32_t CLOCK_RATE = 48000;

    class DriverClock : public MusicClock
    {
    public:
        explicit DriverClock(const ClockBank& bank)
        {
            if (!bank.instruments)
            {
                return;
            }
            driver.emplace(CLOCK_RATE);
            driver->Load(*bank.instruments);
            for (const auto& [id, track] : bank.tracks)
            {
                driver->Load(id, track);
            }
        }
        void Command(uint8_t command) override
        {
            if (driver)
            {
                driver->Command(command, 0);
            }
        }
        void Advance() override
        {
            // A game frame's samples (1/60 s)
            if (driver)
            {
                std::array<int16_t, 2 * (CLOCK_RATE / 60)> pcm;
                driver->Render(pcm.data(), CLOCK_RATE / 60);
            }
        }
        bool ChannelDone(uint8_t channel) const override
        {
            // Without a driver nothing plays: done at once
            return !driver || driver->IsChannelDone(channel);
        }

    private:
        std::optional<Cube::Sequencer> driver;
    };
}

std::shared_ptr<const ClockBank> ReadClockBank(const SoundBank& bank)
{
    auto parsed = std::make_shared<ClockBank>();
    try
    {
        parsed->instruments = Cube::ReadInstruments(bank.instruments, bank.parameters);
    }
    catch (const std::exception&)
    {
        return parsed;
    }
    for (const auto& [id, yaml] : bank.tracks)
    {
        try
        {
            parsed->tracks.emplace(id, Cube::ReadTrack(yaml, id >= CUBE_PLAY_FIRST_SFX));
        }
        catch (const std::exception&)
        {
            // Left out: its command plays nothing
        }
    }
    return parsed;
}

std::unique_ptr<MusicClock> MakeDriverClock(const ClockBank& bank)
{
    return std::make_unique<DriverClock>(bank);
}

std::unique_ptr<MusicClock> MakeDriverClock(const SoundBank& bank)
{
    return MakeDriverClock(*ReadClockBank(bank));
}
