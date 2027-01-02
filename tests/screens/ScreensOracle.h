#ifndef _TESTS_SCREENS_SCREENS_ORACLE_H_
#define _TESTS_SCREENS_SCREENS_ORACLE_H_

// What screens_oracle_test's cases share (ScreensOracle.cpp, IslandMapOracle.cpp, LithographOracle.cpp,
// BootOracle.cpp): a release's build and the engine's data of it, and the game's palette and sprites in the machine

#include "ReleaseData.h"
#include "ScreenMachine.h"

#include "AssetSource.h"
#include "screens/Screen.h"
#include "screens/ScreenRules.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace screens_test
{
    struct Subject
    {
        const Release& release;
        std::filesystem::path build; // landstalker_<release>, without .bin, .sym or .lst
        const std::vector<uint8_t>& rom;
        const Symbols& symbols;
        const AssetSource& source;
        std::shared_ptr<const screens::ScreenData> data;

        std::string Where(const std::string& what) const { return std::string(release.name) + ": " + what; }
        // A label the .sym leaves out (a module's own)
        uint32_t Local(const std::string& label) const
        {
            const auto address = LabelAddress(build.string() + ".lst", label);
            if (!address)
            {
                throw std::runtime_error("the build's listing has no label " + label);
            }
            return *address;
        }
    };

    using Words = std::array<uint16_t, screens::PALETTE_SLOTS>;

    struct PaletteRam
    {
        uint32_t base, active, brightness, extent, hint_line;
        explicit PaletteRam(const Symbols& s)
            : base(s("g_Pal0Base")), active(s("g_Pal0Active")), brightness(s("g_PaletteDarkenCurrentBrightness")),
              extent(s("g_PaletteDarkenExtent")), hint_line(s("g_VDPReg10_HIntLine"))
        {
        }
    };
    inline Words PeekWords(const Machine& m, uint32_t address)
    {
        Words words{};
        for (std::size_t i = 0; i < words.size(); ++i)
        {
            words[i] = static_cast<uint16_t>(m.Peek(address + static_cast<uint32_t>(2 * i), 2));
        }
        return words;
    }
    inline void PokeWords(Machine& m, uint32_t address, const Words& words)
    {
        for (std::size_t i = 0; i < words.size(); ++i)
        {
            m.Poke(address + static_cast<uint32_t>(2 * i), 2, words[i]);
        }
    }
    // g_VDPReg10_HIntLine where the host's Blank puts it
    constexpr uint16_t HINT_PARKED = 0x8A18;
    constexpr uint16_t HINT_BACK = 0x8AB8;
    constexpr uint16_t WINDOW_OFF = 0x9203; // g_VDPReg18_WindowVPos

    // g_VDPSpr00-79: a VDP sprite entry without its link
    struct Entry
    {
        uint16_t y = 0, tile = 0, x = 0;
        uint8_t size = 0;
        bool operator==(const Entry&) const = default;
    };
    using Table = std::array<Entry, 80>;
    constexpr int FRIDAY_SLOT = 7; // Her overlay sprite's entry (the map's waypoint 7 has its dot in it too)
    inline Table PeekTable(const Machine& m, uint32_t address)
    {
        Table table;
        for (std::size_t slot = 0; slot < table.size(); ++slot)
        {
            const uint32_t at = address + static_cast<uint32_t>(8 * slot);
            table[slot] = {static_cast<uint16_t>(m.Peek(at, 2)), static_cast<uint16_t>(m.Peek(at + 4, 2)), static_cast<uint16_t>(m.Peek(at + 6, 2)),
                           static_cast<uint8_t>(m.Peek(at + 2, 1))};
        }
        return table;
    }
    inline void PokeTable(Machine& m, uint32_t address, const Table& table)
    {
        for (std::size_t slot = 0; slot < table.size(); ++slot)
        {
            const uint32_t at = address + static_cast<uint32_t>(8 * slot);
            m.Poke(at, 2, table[slot].y);
            m.Poke(at + 2, 1, table[slot].size);
            m.Poke(at + 3, 1, static_cast<uint32_t>(slot + 1));
            m.Poke(at + 4, 2, table[slot].tile);
            m.Poke(at + 6, 2, table[slot].x);
        }
    }

    // IslandMapOracle.cpp
    void CheckLocations(const Subject& subject);
    void CheckIslandMap(const Subject& subject);
    // LithographOracle.cpp
    void CheckLithograph(const Subject& subject);
    // BootOracle.cpp
    void CheckBoot(const Subject& subject);
    void CheckReset(const Subject& subject);
}

#endif // _TESTS_SCREENS_SCREENS_ORACLE_H_
