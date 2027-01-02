// screen_data_read_test: what the engine has of the static screens (AssetSource's screens: their rules,
// layout, fades, colours and pictures, and the sine table) from each release:
// - every value of the rules, the layout and the fades, written here by hand from the disassembly;
// - the colours each palette loads and the title's tables, and the sine table, against the words in the
//   release's build, where its listing has them;
// - the pictures against liblandstalker's composition (ScreenPictures, with the code's values by hand:
//   PictureCode.h), 0 transparent;
// - the same from the disassembly, and from an assets archive if one is given;
// - a source without the screens' files, without the sine table, or with one file of a screen missing
//   turns off that screen alone: the others, the rooms and the rest of the source still work;
// - and so does a ROM with one screen's code changed (a hack): the others have their pictures and layout.
//
//   screen_data_read_test DISASSEMBLY_DIR ROM_DIR [RELEASE...] [--archive RELEASE=ZIP]...
//
// DISASSEMBLY_DIR holds the disassembly's builds (landstalker_<release>.asm, .bin and .lst), ROM_DIR the
// retail ROMs, landstalker_<release>.bin: each checked by md5 first. Writes only a changed ROM, for a while, in the system's temporary folder. Exits 1 if a check
// fails.

#include "../collision/Check.h"
#include "PictureCode.h"
#include "ReleaseData.h"

#include "AssetFiles.h"
#include "AssetSource.h"
#include "RomFiles.h"

#include <landstalker/main/GraphicsData.h>
#include <landstalker/main/Rom.h>
#include <landstalker/main/RomLabels.h>
#include <landstalker/main/ScreenPictures.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace
{
    using namespace screens;
    using screens_test::Is;
    using screens_test::Release;

    std::string Where(const Release& r, const std::string& what) { return std::string(r.name) + ": " + what; }

    // Another source's files but those without is true for
    class Without : public AssetFiles
    {
    public:
        Without(std::shared_ptr<const AssetFiles> files, std::function<bool(const std::string&)> without)
            : files(std::move(files)), without(std::move(without))
        {
        }
        std::optional<std::vector<uint8_t>> Read(const std::string& path) const override { return without(path) ? std::nullopt : files->Read(path); }
        std::string GetName() const override { return files->GetName(); }

    private:
        std::shared_ptr<const AssetFiles> files;
        std::function<bool(const std::string&)> without;
    };

    // The release's build: its bytes, and the words at a label (a data label may have its incbin on its line)
    class Build
    {
    public:
        Build(const std::filesystem::path& folder, const Release& r)
            : bytes(screens_test::ReadFile(folder / (std::string("landstalker_") + r.name + ".bin")))
        {
            std::ifstream list(folder / (std::string("landstalker_") + r.name + ".lst"));
            for (std::string line; std::getline(list, line);)
            {
                std::istringstream fields(line);
                std::string address, label;
                if (fields >> address >> label && address.size() == 8 && label.back() == ':' &&
                    address.find_first_not_of("0123456789ABCDEF") == std::string::npos)
                {
                    labels.emplace(label.substr(0, label.size() - 1), std::stoul(address, nullptr, 16));
                }
            }
        }
        std::vector<uint16_t> Words(const std::string& label, std::size_t count) const
        {
            std::vector<uint16_t> words;
            const std::size_t at = labels.at(label);
            for (std::size_t i = 0; i < count; ++i)
            {
                words.push_back(static_cast<uint16_t>(bytes.at(at + 2 * i) << 8 | bytes.at(at + 2 * i + 1)));
            }
            return words;
        }

    private:
        std::vector<uint8_t> bytes;
        std::map<std::string, std::size_t> labels;
    };

    // ---- The values, by hand (islandmaproutines.asm, islandmaplocations.asm, segalogo1.asm, climaxlogo.asm,
    // titlesetup.asm, titlepalettefx.asm, titlereveal.asm, saveselectmain.asm, screeninit.asm, palette.asm)

    IslandMapRules IslandMapOf(const Release& of)
    {
        using Mode = IslandMapRules::Mode;
        IslandMapRules r;
        r.locations = {{598, 0x54, 0}, {608, 0x55, 1}, {623, 0x56, 2}, {701, 0x57, 3}, {719, 0x58, 4}, {729, 0x59, 5}};
        r.other = {0, 0x42, -1};
        r.friday_coords = {{248, 72}, {280, 112}, {232, 144}, {168, 104}, {72, 128}, {64, 64}};
        r.label_coords = {{264, 88}, {256, 124}, {240, 176}, {144, 88}, {64, 116}, {48, 90}};
        r.before_coords = {244, -11};
        r.loading = {{of.map_loading.begin(), of.map_loading.begin() + 6}, of.map_loading[6]};
        r.modes = {Mode::ROUTE, Mode::ROUTE_REST, Mode::STILL, Mode::FLIGHT};
        r.palettes = {{"IslandMapFgPal", 0}, {"IslandMapBgPal", 16}, {"InitialPlayerPal", 32}};
        r.black_longs = 15;
        r.fade_colours = 57;
        r.route = {{0, 16},
                   {{0, 4}, {1, 6}, {2, 8}, {3, 20}},
                   {{172, 123}, {180, 131}, {186, 140}, {187, 153}, {180, 163}, {171, 171}, {157, 173}, {144, 173}, {127, 171}, {115, 166},
                    {102, 161}, {83, 155}, {70, 147}, {59, 139}},
                   7, 35};
        r.flight = {28, 200, 256, 4, {9, 20}, 8, {2, 4}, 3, 31, 2, 2, 63, 48, 64};
        r.label = {1, 1, 15};
        return r;
    }

    StartupRules StartupOf(const Release& r)
    {
        const bool pal = Is(r, {"eur", "de", "fr"});
        StartupRules s;
        s.sega = {{{"SegaLogoPalette", 0}}, 240, 0xF0};
        s.climax = {{{"ClimaxLogoPalette", 0}}, 179, 0xFF};
        StartupRules::Title& t = s.title;
        t.entry_d6 = 19;
        t.final_palette = "Title3Palette";
        t.highlight_palette = "Title3PaletteHighlight";
        t.yellow_palette = "TitlePaletteYellowFade";
        t.blue_palette = "TitlePaletteBlueFade";
        t.music = {1, 16};
        t.text_fade = {pal ? 280 : 310, 7, 15, 48, 16};
        t.logo_fade = {pal ? 270 : 300, 3, 15, 45, 0};
        t.flash = {pal ? 250 : 280, 1, 14, 90};
        t.flash_firsts = {1, 17};
        t.flash_targets = {0x0E00, 0x00EE};
        t.ramp = {pal ? 176 : 220, 0, 9, 9, 22};
        t.ramp_stagger = Is(r, {"eur", "de"}) ? 5 : 4;
        t.ramp_stagger_mask = 0xFFFC;
        t.ramp_steps = {0x22, 0x44};
        t.yellow = {pal ? 120 : 130, 7, 4, 15, 17};
        t.blue = {0, 0, 14, 14, 1};
        t.blue_lag = 6;
        t.blue_divisor = 2;
        t.step_channel = 2;
        t.step_mask = 14;
        t.hold = 60;
        t.start_wait = 3599;
        t.start_buttons = 0xFF;
        s.handover_stop = 0xFE;
        return s;
    }

    Layout LayoutOf(const Release& r)
    {
        Layout l;
        const auto place = [](Layout::Screen& screen, const char* name, int x, int y)
        {
            screen.frame_width = 320;
            screen.frame_height = 224;
            screen.pictures = {{name, {x, y}}};
        };
        place(l.islandmap, "IslandMap", 0, 24);
        l.islandmap.dots = "MapDots";
        l.islandmap.friday = "MapFriday";
        place(l.lithograph, "Lithograph", 120, 40);
        place(l.sega, "SegaLogo", 112, Is(r, {"de", "fr", "jp"}) ? 80 : 96);
        place(l.climax, "ClimaxLogo", 64, 64);
        place(l.title, "TitleLogo", 16, 8);
        l.title.after = {{"Title3", {0, 0}}};
        return l;
    }

    const FadeRules FADES = {{6, 2, 57}, {6, 1, 63}, 0x200, 0x200};

    // A Genesis word's three bits a channel
    constexpr uint16_t COLOUR_BITS = 0x0EEE;

    std::vector<SlotColour> Loaded(const Build& build, const std::vector<std::tuple<const char*, int, std::size_t>>& palettes)
    {
        std::vector<SlotColour> colours;
        for (const auto& [label, at, count] : palettes)
        {
            int slot = at;
            for (const uint16_t word : build.Words(label, count))
            {
                colours.push_back({slot++, static_cast<uint16_t>(word & COLOUR_BITS)});
            }
        }
        return colours;
    }
    bool Same(const std::vector<uint16_t>& words, const uint16_t* colours, std::size_t count)
    {
        return words.size() == count && std::equal(words.begin(), words.end(), colours, [](uint16_t a, uint16_t b) { return (a & COLOUR_BITS) == b; });
    }

    void CheckSource(const Release& r, const std::string& from, const AssetSource& source, const Build& build, const Landstalker::ScreenPictures& composed)
    {
        const auto where = [&](const std::string& what) { return Where(r, from + ": " + what); };
        const auto data = source.GetScreenData();
        for (const std::string& error : {source.GetIslandMapError(), source.GetLithographError(), source.GetStartupError(), source.GetScreenFadesError(),
                                         source.GetScreenLayoutError(), source.GetSineError()})
        {
            CHECK_MSG(error.empty(), where(error));
        }
        if (!data->islandmap || !data->lithograph || !data->startup || !data->layout || !data->fades || !source.GetSineError().empty())
        {
            return;
        }
        CHECK_MSG(source.GetIslandMapRules() == IslandMapOf(r), where("the island map's rules"));
        CHECK_MSG(source.GetLithographRules() == (LithographRules{{{"LithographPalette", 0}}}), where("the lithograph's rules"));
        CHECK_MSG(source.GetStartupRules() == StartupOf(r), where("the start-up's rules"));
        CHECK_MSG(source.GetScreenFades() == FADES, where("the fades"));
        CHECK_MSG(source.GetScreenLayout() == LayoutOf(r), where("the layout"));
        CHECK_MSG(source.GetIslandMapRules().Find(623).name == 0x56 && source.GetIslandMapRules().Find(1).location == -1, where("a room's place"));

        const auto sine = build.Words("SineTable", SineTable::STEPS);
        CHECK_MSG(std::equal(sine.begin(), sine.end(), source.GetSineTable().values.begin(), [](uint16_t a, int16_t b) { return static_cast<int16_t>(a) == b; }),
                  where("the sine table"));
        CHECK_MSG(data->islandmap->sine == source.GetSineTable(), where("the map's sine table"));

        CHECK_MSG(data->islandmap->colours == Loaded(build, {{"IslandMapFgPal", 0, 16}, {"IslandMapBgPal", 16, 16}, {"InitialPlayerPal", 32, 16}}),
                  where("the island map's colours"));
        CHECK_MSG(data->lithograph->colours == Loaded(build, {{"LithographPalette", 0, 16}}), where("the lithograph's colours"));
        const ScreenData::Startup& startup = *data->startup;
        CHECK_MSG(startup.sega_colours == Loaded(build, {{"SegaLogoPalette", 0, 7}}), where("the Sega logo's colours"));
        CHECK_MSG(startup.climax_colours == Loaded(build, {{"ClimaxLogoPalette", 0, 4}}), where("the Climax logo's colours"));
        CHECK_MSG(Same(build.Words("Title3Palette", 16), startup.final_colours.data(), 16), where("the title's colours"));
        CHECK_MSG(Same(build.Words("Title3PaletteHighlight", 16), startup.highlight_colours.data(), 16), where("the title's highlight"));
        CHECK_MSG(Same(build.Words("TitlePaletteYellowFade", 5), startup.yellow_colours.data(), startup.yellow_colours.size()), where("the yellow sweep"));
        // Its first word the last step
        std::vector<uint16_t> blue = build.Words("TitlePaletteBlueFade", 1 + std::size_t{27});
        CHECK_MSG(blue[0] == 26, where("the blue sweep's length"));
        blue.erase(blue.begin());
        CHECK_MSG(Same(blue, startup.blue_steps.data(), startup.blue_steps.size()), where("the blue sweep"));

        CHECK_MSG(data->pictures.size() == composed.GetPictures().size(), where("the pictures the layout names"));
        for (const auto& expected : composed.GetPictures())
        {
            const auto found = data->pictures.find(expected.name);
            if (found == data->pictures.end())
            {
                CHECK_MSG(false, where("no " + expected.name));
                continue;
            }
            const Picture& p = found->second;
            bool same = p.colours == ImageColours::SLOTS && p.width == expected.width && p.height == expected.height &&
                        p.cell_width == expected.cell_width && p.cell_height == expected.cell_height &&
                        p.frame_count == std::max(expected.frame_count, 1) && p.fade_with == expected.fade_with && p.pixel_scale == 1 && p.origin_x == 0 &&
                        p.origin_y == 0 && p.slots.size() == expected.pixels.size();
            for (std::size_t i = 0; same && i < p.slots.size(); ++i)
            {
                same = p.slots[i] == (expected.pixels[i] == 0 ? TRANSPARENT : expected.pixels[i]);
            }
            CHECK_MSG(same, where(expected.name + " isn't as it is composed"));
            const Picture read = source.GetPicture(expected.name);
            CHECK_MSG(read.slots == p.slots && read.frame_count == p.frame_count, where(expected.name + " read on its own"));
        }
    }

    bool Throws(const std::function<void()>& get, const std::string& error)
    {
        try
        {
            get();
            return false;
        }
        catch (const std::runtime_error& e)
        {
            return !error.empty() && error == e.what();
        }
    }

    // The source without some files: which screens it has (M the map, L the lithograph, S the start-up),
    // and the rest as it was
    void CheckWithout(const Release& r, const std::string& what, const std::shared_ptr<const AssetFiles>& files, const std::function<bool(const std::string&)>& without,
                      const std::string& has, const std::string& named, std::size_t rooms, bool sine = true)
    {
        const AssetSource source(std::make_unique<Without>(files, without));
        const auto where = [&](const std::string& which) { return Where(r, "without " + what + ": " + which); };
        const auto one = [&](char letter, bool on, const std::string& error, const std::function<void()>& get)
        {
            const bool should = has.find(letter) != std::string::npos;
            CHECK_MSG(on == should && error.empty() == should, where(std::string(1, letter) + (on ? " is on " : " is off: ") + error));
            CHECK_MSG(should || (error.find(named) != std::string::npos && Throws(get, error)), where(std::string(1, letter) + "'s error: " + error));
        };
        const auto data = source.GetScreenData();
        one('M', data->islandmap.has_value(), source.GetIslandMapError(), [&] { source.GetIslandMapRules(); });
        one('L', data->lithograph.has_value(), source.GetLithographError(), [&] { source.GetLithographRules(); });
        one('S', data->startup.has_value(), source.GetStartupError(), [&] { source.GetStartupRules(); });
        CHECK_MSG(source.GetScreenFadesError().empty() || Throws([&] { source.GetScreenFades(); }, source.GetScreenFadesError()), where("the fades"));
        CHECK_MSG(source.GetScreenLayoutError().empty() || Throws([&] { source.GetScreenLayout(); }, source.GetScreenLayoutError()), where("the layout"));
        CHECK_MSG(source.GetSineError().empty() == sine && (sine || Throws([&] { source.GetSineTable(); }, source.GetSineError())), where("the sine table"));
        CHECK_MSG(source.GetRoomCount() == rooms && source.GetRoomsError().empty() && source.GetEntitiesError().empty() && source.GetFridayError().empty(),
                  where("the rest: " + source.GetRoomsError()));
    }

    // The ROM with the first byte of a screen's code changed, which this library then doesn't know
    void CheckChanged(const Release& r, const std::filesystem::path& retail, std::size_t rooms)
    {
        namespace L = Landstalker::RomLabels;
        const Landstalker::Rom rom(retail.string());
        std::random_device random;
        const auto path = std::filesystem::temp_directory_path() / ("screen_data_read_test_" + std::to_string(random()) + std::to_string(random()) + ".bin");
        for (const auto& [section, has, routine] : std::vector<std::tuple<std::string, std::string, std::string>>{
                 {L::Lithograph::CODE, "MS", "DisplayLithograph"}, {L::IslandMap::REINDEX_CODE, "LS", "_reindexTilemap"}, {L::Startup::CLIMAX_CODE, "ML", "DisplayClimaxLogo"},
                 {L::Startup::GAME_SELECT_STOP, "ML", "InitGameSelectScreen"}, {L::Startup::VDP_REGS, "", "InitVDPRegs00"}})
        {
            auto bytes = screens_test::ReadFile(retail);
            bytes.at(rom.get_section(section).begin) ^= 0x10;
            std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            const auto files = std::make_shared<RomFiles>(path);
            CheckWithout(r, routine + "'s code", files, [](const std::string&) { return false; }, has, routine, rooms);
        }
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
    }

    void CheckRelease(const Release& r, const std::filesystem::path& disassembly, const std::filesystem::path& roms, const std::string& archive)
    {
        const std::string name = std::string("landstalker_") + r.name;
        for (const std::string& wrong : {screens_test::CheckRetail(roms / (name + ".bin"), r), screens_test::CheckBuild(disassembly / (name + ".bin"), r)})
        {
            CHECK_MSG(wrong.empty(), wrong);
            if (!wrong.empty())
            {
                return;
            }
        }
        const Build build(disassembly, r);
        const Landstalker::Rom rom((roms / (name + ".bin")).string());
        const Landstalker::GraphicsData graphics(rom);
        const Landstalker::ScreenPictures composed(graphics, screens_test::CodeFor(r));

        const auto files = std::make_shared<RomFiles>(roms / (name + ".bin"));
        const auto nothing = [](const std::string&) { return false; };
        const AssetSource source(std::make_unique<Without>(files, nothing));
        CheckSource(r, "the ROM", source, build, composed);
        CheckSource(r, "the disassembly", *OpenAssetSource(disassembly / (name + ".asm")), build, composed);
        if (!archive.empty())
        {
            CheckSource(r, "the archive", *OpenAssetSource(archive), build, composed);
        }

        const std::size_t rooms = source.GetRoomCount();
        CHECK_MSG(rooms > 800, Where(r, "its rooms"));
        const auto file = [](std::string path) { return [path](const std::string& p) { return p == path; }; };
        const auto begins = [](const std::string& path, const char* with) { return path.rfind(with, 0) == 0; };
        // An archive from before the screens
        CheckWithout(r, "the screens", files, [&](const std::string& p) { return begins(p, "screens/") || begins(p, "graphics/pictures/"); }, "", "screens/", rooms);
        CheckWithout(r, "the sine table", files, file("graphics/effects/SineTable.yaml"), "LS", "SineTable.yaml", rooms, false);
        CheckWithout(r, "the fades", files, file("screens/fades.yaml"), "", "screens/fades.yaml", rooms);
        CheckWithout(r, "the layout", files, file("screens/layout.yaml"), "", "screens/layout.yaml", rooms);
        CheckWithout(r, "the island map's rules", files, file("screens/islandmap.yaml"), "LS", "screens/islandmap.yaml", rooms);
        CheckWithout(r, "the lithograph's picture", files, file("graphics/pictures/Lithograph.png"), "MS", "Lithograph.png", rooms);
        CheckWithout(r, "a title picture", files, file("graphics/pictures/Title3.png"), "ML", "Title3.png", rooms);
        CheckWithout(r, "a title palette", files, file("graphics/palettes/TitlePaletteBlueFade.yaml"), "ML", "TitlePaletteBlueFade.yaml", rooms);
        CheckChanged(r, roms / (name + ".bin"), rooms);
    }
}

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::fprintf(stderr, "usage: %s DISASSEMBLY_DIR ROM_DIR [RELEASE...] [--archive RELEASE=ZIP]...\n", argv[0]);
        return 2;
    }
    std::set<std::string> wanted;
    std::map<std::string, std::string> archives;
    for (int i = 3; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--archive" && i + 1 < argc)
        {
            const std::string given = argv[++i];
            archives[given.substr(0, given.find('='))] = given.substr(given.find('=') + 1);
        }
        else
        {
            wanted.insert(arg);
        }
    }
    std::size_t run = 0;
    for (const Release& r : screens_test::RELEASES)
    {
        if (!wanted.empty() && wanted.count(r.name) == 0)
        {
            continue;
        }
        ++run;
        try
        {
            CheckRelease(r, argv[1], argv[2], archives[r.name]);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, Where(r, std::string("threw: ") + e.what()));
        }
    }
    CHECK_MSG(run == (wanted.empty() ? screens_test::RELEASES.size() : wanted.size()), "every release named is one");
    std::printf("screen_data_read_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
