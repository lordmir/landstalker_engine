// archive_left_out_test: an archive of a game with a static screen liblandstalker doesn't know is made
// without that screen and says so (AssetExport::GetLeftOutScreens, manifest.yaml's left_out); each release:
// - the ROM as it is: a whole archive, no warning, no left_out;
// - its ROM with a byte of one screen's code changed, each screen in turn; of the fades' and the VDP
//   set-up's, which all of them use; the lithograph's plane, its command no longer a VRAM write; the
//   title's blue sweep's colours; and a picture that can't be composed: the archive's files are the
//   whole one's but for that screen's, the manifest and the layout;
// - the disassembly with a line of each screen's code changed, and the plane's command: the same;
// - a value of known code the engine can't use (a dot's frame past the sheet, the fades' colours): the
//   archive has every file, the engine has the screens that use it off, and the source, a copy of the
//   archive and extract_assets warn of each;
// - every way to an archive warns, naming the screen and the reason: the export, the source the engine
//   saves from (AssetSource::GetArchiveWarning), a copy of the archive made from it, and extract_assets;
// - the archive opens with that screen off, its error the reason, and every other screen and the rooms on;
//   with the screen's files put back there is nothing to warn of;
// - what isn't a screen still stops the export: the sine table's code, Friday's.
//
//   archive_left_out_test DISASSEMBLY_DIR ROM_DIR [RELEASE...]
//
// As screen_data_read_test's directories, each release checked by md5 first. Writes changed ROMs, archives
// and a disassembly of links with one file of its own in the system's temporary folder, and removes them.
// Exits 1 if a check fails.

#include "../collision/Check.h"
#include "ReleaseData.h"

#include "AssetExporter.h"
#include "AssetFiles.h"
#include "AssetSource.h"
#include "RomFiles.h"

#include <landstalker/2d_maps/Tilemap2DRLE.h>
#include <landstalker/main/ArchiveRules.h>
#include <landstalker/main/AssetExport.h>
#include <landstalker/main/GameData.h>
#include <landstalker/main/GraphicsData.h>
#include <landstalker/main/Rom.h>
#include <landstalker/main/RomLabels.h>
#include <landstalker/main/ScreenRules.h>

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    namespace fs = std::filesystem;
    namespace L = Landstalker::RomLabels;
    using screens_test::Release;
    using Bytes = std::vector<uint8_t>;
    using Files = std::map<std::string, Bytes>;
    using Names = std::set<std::string>;

    const std::string NO_VRAM_WRITE = "$029E0003 isn't a VDP command writing VRAM";
    const Names ALL = {"islandmap", "lithograph", "startup"};

    std::string Text(const Bytes& bytes) { return {bytes.begin(), bytes.end()}; }
    bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

    // A folder of its own in the system's temporary one, removed with what is in it (not what its links name)
    class Scratch
    {
    public:
        Scratch()
        {
            std::random_device random;
            dir = fs::temp_directory_path() / ("archive_left_out_test_" + std::to_string(random()) + std::to_string(random()));
            fs::create_directories(dir);
        }
        Scratch(const Scratch&) = delete;
        Scratch& operator=(const Scratch&) = delete;
        ~Scratch()
        {
            std::error_code ignored;
            fs::remove_all(dir, ignored);
        }
        fs::path Write(const std::string& name, const Bytes& bytes) const
        {
            std::ofstream(dir / name, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            return dir / name;
        }
        const fs::path& Dir() const { return dir; }

    private:
        fs::path dir;
    };

    // The disassembly in a folder, all links but file, which is text
    void Mirror(const fs::path& from, const fs::path& to, const fs::path& file, const std::string& text)
    {
        fs::create_directories(to);
        const fs::path first = *file.begin();
        for (const auto& entry : fs::directory_iterator(from))
        {
            if (entry.path().filename() != first)
            {
                fs::create_symlink(fs::absolute(entry.path()), to / entry.path().filename());
            }
        }
        const fs::path rest = file.lexically_relative(first);
        if (rest == ".")
        {
            std::ofstream(to / first, std::ios::binary) << text;
        }
        else
        {
            Mirror(from / first, to / first, rest, text);
        }
    }

    // A source's files with others put in
    class With : public AssetFiles
    {
    public:
        With(std::shared_ptr<const AssetFiles> files, Files put) : files(std::move(files)), put(std::move(put)) {}
        std::optional<Bytes> Read(const std::string& path) const override
        {
            const auto it = put.find(path);
            return it == put.end() ? files->Read(path) : std::optional<Bytes>(it->second);
        }
        std::string GetName() const override { return files->GetName(); }

    private:
        std::shared_ptr<const AssetFiles> files;
        Files put;
    };

    struct Exported
    {
        Files files;
        std::vector<std::string> warnings;
        std::string error; // Why there is none
    };
    Exported Export(const Landstalker::AssetExport& exporter)
    {
        Exported exported;
        try
        {
            exported.warnings = exporter.Export([&](const std::string& path, const Bytes& data) { exported.files[path] = data; });
        }
        catch (const std::exception& e)
        {
            exported = {{}, {}, e.what()};
        }
        return exported;
    }

    class Checks
    {
    public:
        Checks(const Release& release, fs::path disassembly, fs::path retail)
            : r(release), disassembly(std::move(disassembly)), retail(std::move(retail)), bytes(screens_test::ReadFile(this->retail)), rom(this->retail.string())
        {
        }

        void Run()
        {
            whole = Export(AssetExporter(retail));
            CHECK_MSG(whole.error.empty() && whole.warnings.empty() && whole.files.size() > 5000, Where("the ROM's archive: " + whole.error));
            CHECK_MSG(!Manifest(whole.files)["left_out"], Where("a whole archive leaves nothing out"));
            if (!whole.error.empty())
            {
                return;
            }
            {
                const AssetSource source(std::make_unique<RomFiles>(retail));
                CHECK_MSG(source.GetArchiveWarning().empty() && On(source) == ALL, Where("the ROM has every screen"));
            }

            struct Change
            {
                std::string section, routine; // The code changed, and how the reason names it
                Names out;
                bool tool;
            };
            const bool de = std::string(r.name) == "de";
            for (const Change& c : {
                     Change{de ? L::IslandMap::DISPLAY_CODE_DE : L::IslandMap::DISPLAY_CODE, "DisplayIslandMap", {"islandmap"}, false},
                     Change{L::Lithograph::CODE, "DisplayLithograph", {"lithograph"}, true},
                     Change{L::Startup::SEGA_CODE, "DisplaySegaLogo", {"startup"}, false},
                     Change{L::Fades::DARKNESS_CODE, "FadeInFromDarkness", ALL, false},
                     Change{L::Startup::VDP_REGS, "InitVDPRegs", ALL, true},
                     Change{L::Graphics::TITLE_PALETTE_BLUE, L::Graphics::TITLE_PALETTE_BLUE, {"startup"}, false},
                 })
            {
                CheckRom(c.section, Changed(c.section), c.routine, c.out, c.tool);
            }
            const std::string plane = L::Lithograph::CODE + ".plane";
            CheckRom(plane, WithOperand(plane, 0x029E0003), NO_VRAM_WRITE, {"lithograph"}, true);
            CheckPicture();
            CheckRefused(L::IslandMap::ROUTE + ".frame_0", 0x7E, {"islandmap"}, "MapDots");
            CheckRefused(L::Fades::BLACK_CODE + ".colours", 64, ALL, "black.colours");
            for (const auto& [file, routine, out] : std::vector<std::tuple<std::string, std::string, Names>>{
                     {"islandmaproutines.asm", "DisplayIslandMap", {"islandmap"}},
                     {"lithograph.asm", "DisplayLithograph", {"lithograph"}},
                     {"segalogo1.asm", "DisplaySegaLogo", {"startup"}}})
            {
                CheckAssembly(file, routine, out, [&, &label = routine](std::string& text) { AddLine(text, label); });
            }
            CheckAssembly("lithograph.asm", NO_VRAM_WRITE, {"lithograph"}, [&](std::string& text)
            {
                const std::string command = "$429E0003";
                const std::size_t at = text.find(command);
                CHECK_MSG(at != std::string::npos && text.find(command, at + 1) == std::string::npos, Where("lithograph.asm has the plane's command once"));
                if (at != std::string::npos)
                {
                    text.replace(at, command.size(), "$029E0003");
                }
            });

            // Not a screen's alone
            for (const auto& [section, named] : std::vector<std::pair<std::string, std::string>>{{L::IslandMap::SINE_CODE, "SineTable.yaml"}, {L::Friday::UPDATE_CODE, "Friday"}})
            {
                const Exported stopped = Export(AssetExporter(scratch.Write("changed.bin", Changed(section))));
                CHECK_MSG(stopped.files.empty() && Has(stopped.error, named), Where(section + " changed still stops the export: \"" + stopped.error + "\""));
            }
        }

    private:
        std::string Where(const std::string& what) const { return std::string(r.name) + ": " + what; }
        static YAML::Node Manifest(const Files& files) { return YAML::Load(Text(files.at("manifest.yaml"))); }
        // The screens a source has, each other's error empty
        static Names On(const AssetSource& source)
        {
            Names on;
            const auto data = source.GetScreenData();
            for (const auto& [name, has, error] : std::vector<std::tuple<const char*, bool, std::string>>{
                     {"islandmap", data->islandmap.has_value(), data->islandmap_error}, {"lithograph", data->lithograph.has_value(), data->lithograph_error},
                     {"startup", data->startup.has_value(), data->startup_error}})
            {
                if (has && error.empty())
                {
                    on.insert(name);
                }
            }
            return on;
        }
        static std::string Error(const AssetSource& source, const std::string& screen)
        {
            return screen == "islandmap" ? source.GetIslandMapError() : screen == "lithograph" ? source.GetLithographError() : source.GetStartupError();
        }
        static std::string Called(const std::string& screen)
        {
            return screen == "islandmap" ? "the island map" : screen == "lithograph" ? "the lithograph" : "the title";
        }
        Bytes Changed(const std::string& section) const
        {
            Bytes changed = bytes;
            changed.at(rom.get_section(section).begin) ^= 0x10;
            return changed;
        }

        // The ROM with an operand of a screen's code ("Section.operand") set
        Bytes WithOperand(const std::string& operand, uint32_t value) const
        {
            Landstalker::ScreenRules rules;
            rules.RomLoad(rom);
            const auto operands = rules.GetOperandBytes(rom);
            const auto found = operands.find(operand);
            CHECK_MSG(found != operands.end() && found->second.size() == 1, Where(operand + " is in the ROM once"));
            Bytes changed = bytes;
            if (found != operands.end())
            {
                for (const auto& [at, size] : found->second)
                {
                    for (int i = 0; i < size; ++i)
                    {
                        changed.at(at + static_cast<uint32_t>(i)) = static_cast<uint8_t>(value >> (8 * (size - 1 - i)));
                    }
                }
            }
            return changed;
        }

        // An archive without out, for reason; from, whose it is, has the same manifest but for left_out
        void CheckArchive(const std::string& what, const Exported& made, const Names& out, const std::string& reason, bool assembly = false)
        {
            const auto where = [&](const std::string& which) { return Where(what + ": " + which); };
            CHECK_MSG(made.error.empty() && !made.files.empty(), where("there is an archive: " + made.error));
            if (!made.error.empty())
            {
                return;
            }
            // The warnings
            CHECK_MSG(made.warnings.size() == out.size(), where(std::to_string(made.warnings.size()) + " warnings"));
            std::size_t n = 0;
            for (const std::string& screen : out)
            {
                const std::string warning = n < made.warnings.size() ? made.warnings[n++] : std::string();
                CHECK_MSG(Has(warning, Called(screen)) && Has(warning, reason) && Has(warning, "without"), where("the warning for " + screen + ": \"" + warning + "\""));
            }

            // The manifest
            const YAML::Node list = Manifest(made.files)["left_out"];
            Names listed;
            bool reasons = true;
            for (const YAML::Node& entry : list)
            {
                listed.insert(entry["screen"].as<std::string>());
                reasons = reasons && entry.size() == 2 && Has(entry["reason"].as<std::string>(), reason);
            }
            CHECK_MSG(list.size() == out.size() && listed == out && reasons, where("the manifest: " + Text(made.files.at("manifest.yaml"))));
            const std::string manifest = Text(made.files.at("manifest.yaml"));
            CHECK_MSG(assembly || manifest.rfind(Text(whole.files.at("manifest.yaml")), 0) == 0, where("the rest of the manifest"));

            // The files: the whole archive's but the screens'
            Names gone;
            for (const std::string& screen : out)
            {
                gone.insert("screens/" + screen + ".yaml");
                for (const char* name : screen == "islandmap" ? std::vector<const char*>{"IslandMap", "MapDots", "MapFriday"}
                                        : screen == "lithograph" ? std::vector<const char*>{"Lithograph"}
                                                                 : std::vector<const char*>{"SegaLogo", "ClimaxLogo", "TitleLogo", "Title3"})
                {
                    gone.insert("graphics/pictures/" + std::string(name) + ".png");
                    gone.insert("graphics/pictures/" + std::string(name) + ".yaml");
                }
            }
            if (out == ALL)
            {
                gone.insert("screens/layout.yaml");
            }
            if (Has(reason, "FadeInFromDarkness"))
            {
                gone.insert("screens/fades.yaml");
            }
            if (Has(reason, L::Graphics::TITLE_PALETTE_BLUE))
            {
                gone.insert("graphics/palettes/" + L::Graphics::TITLE_PALETTE_BLUE + ".yaml");
            }
            Names missing, differing, more;
            for (const auto& [path, data] : whole.files)
            {
                const auto it = made.files.find(path);
                if (it == made.files.end())
                {
                    missing.insert(path);
                }
                else if (it->second != data)
                {
                    differing.insert(path);
                }
            }
            for (const auto& [path, data] : made.files)
            {
                if (whole.files.count(path) == 0)
                {
                    more.insert(path);
                }
            }
            CHECK_MSG(missing == gone, where(std::to_string(missing.size()) + " files aren't there, not " + std::to_string(gone.size())));
            CHECK_MSG(more.empty(), where("nothing the whole archive doesn't have"));
            const Names differ = out == ALL ? Names{"manifest.yaml"} : Names{"manifest.yaml", "screens/layout.yaml"};
            CHECK_MSG(differing == differ, where(std::to_string(differing.size()) + " files differ: " + (differing.empty() ? "" : *differing.rbegin())));
            if (out != ALL)
            {
                const YAML::Node now = YAML::Load(Text(made.files.at("screens/layout.yaml"))), then = YAML::Load(Text(whole.files.at("screens/layout.yaml")));
                Names entries;
                bool same = true;
                for (const auto& entry : now)
                {
                    const std::string name = entry.first.as<std::string>();
                    entries.insert(name);
                    same = same && YAML::Dump(entry.second) == YAML::Dump(then[name]);
                }
                Names expected = {"islandmap", "lithograph", "sega", "climax", "title"};
                for (const std::string& screen : out)
                {
                    if (screen == "startup")
                    {
                        expected.erase("sega");
                        expected.erase("climax");
                        expected.erase("title");
                    }
                    expected.erase(screen);
                }
                CHECK_MSG(entries == expected && same, where("the layout has the other screens, as they were"));
            }
        }

        // The archive opened: what it has, and that saving it again warns as making it did
        void CheckOpened(const std::string& what, const Bytes& zip, const Names& out, const std::string& reason, const std::string& warning)
        {
            const auto where = [&](const std::string& which) { return Where(what + ", opened: " + which); };
            const auto files = std::make_shared<ZipFiles>(scratch.Write("made.zip", zip));
            const AssetSource source(std::make_unique<With>(files, Files{}));
            Names off;
            for (const std::string& screen : out)
            {
                off.insert(screen);
                const std::string error = Error(source, screen);
                CHECK_MSG(Has(error, reason) && Has(error, "was made without screens/" + screen + ".yaml"), where(screen + "'s error: " + error));
            }
            Names on;
            std::set_difference(ALL.begin(), ALL.end(), off.begin(), off.end(), std::inserter(on, on.end()));
            CHECK_MSG(On(source) == on, where("the other screens work, and no more"));
            CHECK_MSG(source.GetRoomCount() > 800 && source.GetRoomsError().empty() && source.GetEntitiesError().empty() && source.GetFridayError().empty() &&
                          source.GetSineError().empty(),
                      where("the rest works: " + source.GetRoomsError()));
            CHECK_MSG(source.GetArchiveWarning() == warning, where("a copy of it warns too: \"" + source.GetArchiveWarning() + "\""));
            CHECK_MSG(files->MakeArchive() == zip, where("a copy is the archive"));

            // The whole archive's files put in: nothing is left out, whatever the manifest says
            Files back;
            for (const auto& [path, data] : whole.files)
            {
                if (path.rfind("screens/", 0) == 0 || path.rfind("graphics/pictures/", 0) == 0 ||
                    path == "graphics/palettes/" + L::Graphics::TITLE_PALETTE_BLUE + ".yaml")
                {
                    back[path] = data;
                }
            }
            const AssetSource mended(std::make_unique<With>(files, back));
            CHECK_MSG(On(mended) == ALL && mended.GetArchiveWarning().empty(), where("with the screens' files put in: " + mended.GetArchiveWarning()));
        }

        void CheckRom(const std::string& section, const Bytes& changed, const std::string& routine, const Names& out, bool tool)
        {
            const fs::path path = scratch.Write("changed.bin", changed);
            CheckArchive(section, Export(AssetExporter(path)), out, routine);

            // As the engine plays and saves it
            const auto played = std::make_shared<RomFiles>(path);
            const AssetSource source(std::make_unique<With>(played, Files{}));
            Names on;
            std::set_difference(ALL.begin(), ALL.end(), out.begin(), out.end(), std::inserter(on, on.end()));
            CHECK_MSG(On(source) == on, Where(section + ": the ROM's other screens"));
            const std::string warning = source.GetArchiveWarning();
            CHECK_MSG(Has(warning, routine) && std::count(warning.begin(), warning.end(), '\n') == static_cast<std::ptrdiff_t>(out.size()) - 1,
                      Where(section + ": the engine's warning: \"" + warning + "\""));
            for (const std::string& screen : out)
            {
                CHECK_MSG(Has(warning, Called(screen)), Where(section + ": the engine's warning names " + screen));
            }
            CheckOpened(section, played->MakeArchive(), out, routine, warning);
            if (tool)
            {
                CheckTool(path, warning);
            }
        }

        // A value the library writes as it is and the engine refuses: every file is there, and out are off
        void CheckRefused(const std::string& operand, uint32_t value, const Names& out, const std::string& reason)
        {
            const auto where = [&](const std::string& which) { return Where(operand + " = " + std::to_string(value) + ": " + which); };
            const fs::path path = scratch.Write("changed.bin", WithOperand(operand, value));
            const Exported made = Export(AssetExporter(path));
            CHECK_MSG(made.error.empty() && made.warnings.empty(), where("the library knows the code: " + made.error));
            if (!made.error.empty())
            {
                return;
            }
            CHECK_MSG(made.files.at("manifest.yaml") == whole.files.at("manifest.yaml"), where("the manifest"));
            CHECK_MSG(made.files.size() == whole.files.size(), where("every file is there"));

            Names on;
            std::set_difference(ALL.begin(), ALL.end(), out.begin(), out.end(), std::inserter(on, on.end()));
            const auto check = [&](const AssetSource& source, const std::string& which)
            {
                CHECK_MSG(On(source) == on, where(which + ": the screens it has"));
                CHECK_MSG(source.GetRoomsError().empty() && source.GetEntitiesError().empty(), where(which + ": the rest works"));
                const std::string warning = source.GetArchiveWarning();
                std::istringstream lines(warning);
                std::string line;
                for (const std::string& screen : out)
                {
                    CHECK_MSG(std::getline(lines, line) && Has(line, Called(screen)) && Has(line, "the engine can't use") && Has(line, reason) &&
                                  Has(line, Error(source, screen)),
                              where(which + ": the warning for " + screen + ": \"" + line + "\""));
                }
                CHECK_MSG(!std::getline(lines, line), where(which + ": no other warning: \"" + line + "\""));
                return warning;
            };
            const auto played = std::make_shared<RomFiles>(path);
            check(AssetSource(std::make_unique<With>(played, Files{})), "the ROM");
            const auto files = std::make_shared<ZipFiles>(scratch.Write("made.zip", played->MakeArchive()));
            CheckTool(path, check(AssetSource(std::make_unique<With>(files, Files{})), "its archive"));
        }

        // extract_assets, run as a person does
        void CheckTool([[maybe_unused]] const fs::path& input, [[maybe_unused]] const std::string& warning)
        {
#ifdef EXTRACT_ASSETS
            const fs::path zip = scratch.Dir() / "tool.zip", said = scratch.Dir() / "said.txt";
            const auto run = [&](const fs::path& from)
            {
                const std::string command = "\"" EXTRACT_ASSETS "\" --force \"" + from.string() + "\" \"" + zip.string() + "\" 2> \"" + said.string() + "\" > \"" +
                                            (scratch.Dir() / "out.txt").string() + "\"";
                return std::system(command.c_str());
            };
            CHECK_MSG(run(input) == 0 && fs::exists(zip), Where("extract_assets writes the archive"));
            std::string expected = "Warning: " + warning + "\n";
            for (std::size_t at = expected.find('\n'); at + 1 < expected.size(); at = expected.find('\n', at + 1))
            {
                expected.insert(at + 1, "Warning: ");
            }
            const std::string errors = Text(screens_test::ReadFile(said));
            CHECK_MSG(errors == expected, Where("extract_assets says: \"" + errors + "\""));
            CHECK_MSG(run(retail) == 0 && screens_test::ReadFile(said).empty(), Where("extract_assets has nothing to say of the ROM as it is"));
#endif
        }

        // A cell of the title's back plane with the priority bit, which one picture can't show
        void CheckPicture()
        {
            const auto game = std::make_shared<Landstalker::GameData>(rom);
            const auto map = game->GetGraphicsData()->GetMap(L::Graphics::TITLE_2_MAP)->GetData();
            auto tile = map->GetTile(3, 3);
            tile.Attributes().setAttribute(Landstalker::TileAttributes::Attribute::ATTR_PRIORITY);
            map->SetTile(tile, 3, 3);
            const Landstalker::AssetExport exporter(game, &rom);
            CheckArchive("a title that can't be composed", Export(exporter), {"startup"}, "TitleLogo");
        }

        // A line added in the routine, after its first two
        void AddLine(std::string& text, const std::string& routine) const
        {
            const std::size_t label = text.find("\n" + routine + ":");
            CHECK_MSG(label != std::string::npos, Where("the disassembly has " + routine));
            std::size_t line = label;
            for (int i = 0; i < 3; ++i)
            {
                line = text.find('\n', line + 1);
            }
            text.insert(line + 1, "\t\tnop\n");
        }

        // The disassembly with a file of it edited
        void CheckAssembly(const std::string& name, const std::string& routine, const Names& out, const std::function<void(std::string&)>& edit)
        {
            const std::string what = "the disassembly, " + name;
            fs::path file;
            for (const auto& entry : fs::recursive_directory_iterator(disassembly / "code"))
            {
                if (entry.path().filename() == name)
                {
                    file = entry.path();
                }
            }
            CHECK_MSG(!file.empty(), Where(what + " is there"));
            if (file.empty())
            {
                return;
            }
            std::string text = Text(screens_test::ReadFile(file));
            edit(text);
            const Scratch copy;
            Mirror(disassembly, copy.Dir(), fs::relative(file, disassembly), text);
            const fs::path input = copy.Dir() / ("landstalker_" + std::string(r.name) + ".asm");
            const Exported made = Export(AssetExporter(input));
            CheckArchive(what, made, out, routine, true);

            const RomFiles files(input);
            const Bytes zip = files.MakeArchive();
            std::string warning;
            for (const std::string& each : made.warnings)
            {
                warning += (warning.empty() ? "" : "\n") + each;
            }
            CheckOpened(what, zip, out, routine, warning);
        }

        const Release& r;
        fs::path disassembly;
        fs::path retail;
        Bytes bytes;
        Landstalker::Rom rom;
        Exported whole;
        Scratch scratch;
    };
}

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::fprintf(stderr, "usage: %s DISASSEMBLY_DIR ROM_DIR [RELEASE...]\n", argv[0]);
        return 2;
    }
    const Names wanted(argv + 3, argv + argc);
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
            const fs::path retail = fs::path(argv[2]) / ("landstalker_" + std::string(r.name) + ".bin");
            const std::string wrong = screens_test::CheckRetail(retail, r);
            CHECK_MSG(wrong.empty(), wrong);
            if (wrong.empty())
            {
                Checks(r, argv[1], retail).Run();
            }
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, std::string(r.name) + ": threw: " + e.what());
        }
    }
    CHECK_MSG(run == (wanted.empty() ? screens_test::RELEASES.size() : wanted.size()), "every release named is one");
    std::printf("archive_left_out_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
