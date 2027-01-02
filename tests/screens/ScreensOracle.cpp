// screens_oracle_test: the static screens' programs (src/screens) beside each release's own code on the
// tests' 68000 (ScreenMachine.h), the engine with the data its source gives it, compared at every
// VBlank. The disassembly directory's builds (md5-checked) and the archives are the user's, given as
// arguments: not run by ctest.
//
//   screens_oracle_test DISASSEMBLY_DIR [--fades] [--location] [--islandmap] [--lithograph] [--boot] [--reset] [--archive RELEASE=SOURCE]...
//
// A source is an archive, a ROM or the disassembly's landstalker_<release>.asm. The cases named, or all:
// --fades: FadeOutToDarkness, FadeInFromDarkness, FadeToBlack and FadeFromBlack, and DarkenPalette
//          alone over a part of the palette as the island map's flight runs it, on random palettes:
//          g_Pal0-3Base and g_Pal0-3Active, where the H-int line is parked and d6 at every VBlank, the
//          frames each takes, and the brightness words.
// --location, --islandmap: IslandMapOracle.cpp
// --lithograph: LithographOracle.cpp
// --boot, --reset: BootOracle.cpp

#include "../collision/Check.h"
#include "ReleaseData.h"
#include "ScreenMachine.h"
#include "ScreensOracle.h"
#include "TestHost.h"

#include "AssetSource.h"
#include "screens/Fade.h"
#include "screens/ScreenRules.h"

#include <cstdio>
#include <filesystem>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace
{
    using namespace screens;
    using screens_test::HINT_BACK;
    using screens_test::HINT_PARKED;
    using screens_test::Machine;
    using screens_test::PaletteRam;
    using screens_test::PeekWords;
    using screens_test::PokeWords;
    using screens_test::Release;
    using screens_test::Symbols;
    using screens_test::TestHost;
    using screens_test::Words;

    std::string Where(const Release& r, const std::string& what)
    {
        return std::string(r.name) + ": " + what;
    }

    // A VBlank's palette RAM, the H-int line's mirror and d6
    struct Snapshot
    {
        Words base{}, active{};
        uint16_t hint_line = 0;
        uint16_t d6 = 0;
        bool operator==(const Snapshot&) const = default;
    };
    Snapshot Snap(const Machine& m, const PaletteRam& ram)
    {
        return {PeekWords(m, ram.base), PeekWords(m, ram.active), static_cast<uint16_t>(m.Peek(ram.hint_line, 2)),
                static_cast<uint16_t>(m.cpu.d[6])};
    }

    // ---- --fades

    void CheckFades(const Release& r, const std::vector<uint8_t>& rom, const Symbols& s, const ScreenData& data)
    {
        CHECK_MSG(data.fades.has_value(), Where(r, "the source's fades: " + data.fades_error));
        if (!data.fades)
        {
            return;
        }
        const FadeRules& rules = *data.fades;
        const PaletteRam ram(s);
        std::mt19937 random(0x5EED);
        const auto palette = [&random] {
            RamPalette p;
            for (std::size_t slot = 0; slot < p.base.size(); ++slot)
            {
                p.base[slot] = static_cast<uint16_t>(random()); // Any word: the logos' slots 7-15 are code
                p.active[slot] = static_cast<uint16_t>(random());
            }
            return p;
        };
        const auto poke = [&ram, &s](Machine& m, const RamPalette& p) {
            PokeWords(m, ram.base, p.base);
            PokeWords(m, ram.active, p.active);
            m.Poke(s("g_DMAOpQueuePtr"), 4, s("g_DMAOpQueue"));
        };

        struct Case
        {
            const char* routine;
            Fade fade;
            int frames;
        };
        const Case cases[] = {
            {"FadeOutToDarkness", Fade::Darkness(rules, FadeDir::TO_BLACK), 21},
            {"FadeInFromDarkness", Fade::Darkness(rules, FadeDir::FROM_BLACK, true), 21},
            {"FadeToBlack", Fade::Black(rules, FadeDir::TO_BLACK), 14},
            {"FadeFromBlack", Fade::Black(rules, FadeDir::FROM_BLACK), 14},
        };
        for (const Case& c : cases)
        {
            for (const bool parked : {false, true})
            {
                const std::string name = std::string(c.routine) + (parked ? ", parked" : "");
                RamPalette p = palette();
                Machine m(rom, s);
                poke(m, p);
                m.Poke(ram.hint_line, 2, parked ? HINT_PARKED : HINT_BACK);
                m.cpu.d[6] = 0x00BC1234;
                std::vector<Snapshot> game;
                m.At(s("HandleVBlankInterrupt"), [&](Machine& at) {
                    game.push_back(Snap(at, ram));
                    return false;
                });
                m.Call(c.routine);

                Fade fade = c.fade;
                TestHost host;
                host.blanked = parked;
                uint16_t d6 = 0x1234;
                const auto shown = [&] { return Snapshot{p.base, p.active, host.blanked ? HINT_PARKED : HINT_BACK, d6}; };
                std::vector<Snapshot> engine;
                while (fade.Step(host, p, d6) && engine.size() < 1000)
                {
                    engine.push_back(shown());
                    host.Frame(Wait::VBLANK);
                }
                CHECK_MSG(static_cast<int>(game.size()) == c.frames && engine.size() == game.size(),
                    Where(r, name + ": " + std::to_string(game.size()) + " frames, the engine's " + std::to_string(engine.size())));
                for (std::size_t i = 0; i < std::min(engine.size(), game.size()); ++i)
                {
                    const std::string at = name + ", frame " + std::to_string(i);
                    CHECK_MSG(engine[i].base == game[i].base && engine[i].active == game[i].active, Where(r, at + ": the palette"));
                    CHECK_MSG(engine[i].hint_line == game[i].hint_line, Where(r, at + ": the H-int line"));
                    CHECK_MSG(engine[i].d6 == game[i].d6, Where(r, at + ": d6"));
                }
                CHECK_MSG(shown() == Snap(m, ram), Where(r, name + ": what it leaves"));
            }
        }

        // _modeFridayFlight's: InitFadeFromBlackParams, then a step each time _fadeTick calls for one,
        // and InitFadeToBlackParams and as many again
        const int last = 0x1F;
        for (const bool to_black : {false, true})
        {
            const std::string name = to_black ? "the flight's fade out" : "the flight's fade in";
            RamPalette p = palette();
            Machine m(rom, s);
            poke(m, p);
            m.Call(to_black ? "InitFadeToBlackParams" : "InitFadeFromBlackParams");
            Brightness brightness = to_black ? Brightness::ToBlack(rules) : Brightness::FromBlack(rules, rules.black.steps);
            for (int step = 0; step < 8; ++step) // (One past the seven the flight does)
            {
                const auto words = [&] {
                    return brightness.current == m.Peek(ram.brightness, 2) && brightness.step == m.Peek(ram.extent, 2);
                };
                CHECK_MSG(words(), Where(r, name + ": the brightness before step " + std::to_string(step)));
                m.cpu.a[0] = ram.base;
                m.cpu.a[1] = ram.active;
                m.cpu.d[5] = last;
                m.Call("DarkenPalette");
                DarkenPalette(p, brightness, last);
                CHECK_MSG(p.active == PeekWords(m, ram.active) && p.base == PeekWords(m, ram.base) && words(),
                    Where(r, name + ": step " + std::to_string(step)));
            }
        }
    }
}

int main(int argc, char** argv)
{
    std::set<std::string> wanted;
    std::map<std::string, std::string> sources;
    bool bad = argc < 2;
    for (int i = 2; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--archive" && i + 1 < argc)
        {
            const std::string given = argv[++i];
            sources[given.substr(0, given.find('='))] = given.substr(given.find('=') + 1);
        }
        else if (arg == "--fades" || arg == "--location" || arg == "--islandmap" || arg == "--lithograph" || arg == "--boot" || arg == "--reset")
        {
            wanted.insert(arg);
        }
        else
        {
            bad = true;
        }
    }
    if (bad || sources.empty())
    {
        std::fprintf(stderr, "usage: %s DISASSEMBLY_DIR [--fades] [--location] [--islandmap] [--lithograph] [--boot] [--reset] [--archive RELEASE=SOURCE]...\n", argv[0]);
        return 2;
    }
    const auto runs = [&wanted](const char* name) { return wanted.empty() || wanted.count(name) != 0; };
    std::size_t run = 0;
    for (const Release& r : screens_test::RELEASES)
    {
        const auto source_path = sources.find(r.name);
        if (source_path == sources.end())
        {
            continue;
        }
        ++run;
        const auto base = std::filesystem::path(argv[1]) / ("landstalker_" + std::string(r.name));
        const std::string wrong = screens_test::CheckBuild(base.string() + ".bin", r);
        CHECK_MSG(wrong.empty(), Where(r, wrong));
        if (!wrong.empty())
        {
            continue;
        }
        try
        {
            const std::vector<uint8_t> rom = screens_test::ReadFile(base.string() + ".bin");
            const Symbols symbols = Symbols::Load(base.string() + ".sym", base.string() + ".lst");
            const auto source = OpenAssetSource(source_path->second);
            const auto data = source->GetScreenData();
            if (runs("--fades"))
            {
                CheckFades(r, rom, symbols, *data);
            }
            CHECK_MSG(data->islandmap.has_value(), Where(r, "the source's island map: " + data->islandmap_error));
            const screens_test::Subject subject{r, base, rom, symbols, *source, data};
            if (data->islandmap && runs("--location"))
            {
                screens_test::CheckLocations(subject);
            }
            if (data->islandmap && runs("--islandmap"))
            {
                screens_test::CheckIslandMap(subject);
            }
            CHECK_MSG(data->lithograph.has_value(), Where(r, "the source's lithograph: " + data->lithograph_error));
            if (data->lithograph && runs("--lithograph"))
            {
                screens_test::CheckLithograph(subject);
            }
            CHECK_MSG(data->startup.has_value(), Where(r, "the source's start-up: " + data->startup_error));
            if (data->startup && runs("--boot"))
            {
                screens_test::CheckBoot(subject);
            }
            if (data->startup && runs("--reset"))
            {
                screens_test::CheckReset(subject);
            }
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, Where(r, std::string("threw: ") + e.what()));
        }
    }
    CHECK_MSG(run == sources.size(), "every release named is one");
    std::printf("screens_oracle_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
