// screen_rules_read_test: liblandstalker's read of the static screens' rules (ScreenRules: the
// values in the island map's, lithograph's, start-up's and fades' code, and the sine table, exported
// as screens/{islandmap,lithograph,startup,fades}.yaml and graphics/effects/SineTable.yaml) and its
// write back, on the user's ROMs and disassembly (design.v2.checked.md §5.2), each release:
// 1. the ROM's rules and the disassembly's are the same, and every file's values are the ones
//    written here by hand from the disassembly (Expected), and no others;
// 2. each file's YAML applied to itself changes nothing;
// 3. unchanged, a ROM inject writes none of them and a disassembly save leaves every file as it was;
// 4. each value that may change, changed alone, changes its operand's bytes only in the ROM and its
//    operand's lines only in the disassembly, reads back from both, and a frame-pixel coordinate is
//    stored as the value + $80; the sine table and the locations likewise;
// 5. a value that is the code's structure is refused, naming it, and fades.yaml whole;
// 6. a fixed list with an entry more or less is refused; so are a key missing, unknown or twice, a
//    value the operand can't hold and a value that would end its table;
// 7. each byte of the code changed makes the read fail, naming the routine, or changes a value, or
//    is a displacement the graphics inject may move; a changed line in the disassembly fails it.
// Also: a line two releases' builds share is changed for both, and the lines an if keeps to other
// builds are left alone (C17); the picture composer's values read from the code are PictureCode.h's;
// the sections are apart from the graphics data's (JP's Sega logo section ended 16 bytes into
// DisplayLithograph), and a graphics inject leaves the code readable (JP's was given an address in
// the title's code 2 bytes off, and overwrote an rts); AssetExport's files are the rules' own; GraphicsData carries the rules through
// its inject and save.
//
//   screen_rules_read_test DISASSEMBLY_DIR ROM_DIR [RELEASE...]
//
// DISASSEMBLY_DIR holds the disassembly (its builds landstalker_<release>.asm, .bin and .lst, and
// code/), ROM_DIR the retail ROMs landstalker_<release>.bin; each is checked by md5 first
// (ReleaseData.h). RELEASE: us, eur, de, fr, jp, beta (default: all). A copy of the disassembly's
// code is written in the system's temporary folder and removed. Exits 1 if a check fails.

#include "../collision/Check.h"
#include "PictureCode.h"
#include "ReleaseData.h"

#include <landstalker/main/AssetExport.h>
#include <landstalker/main/GameData.h>
#include <landstalker/main/GraphicsData.h>
#include <landstalker/main/Rom.h>
#include <landstalker/main/RomLabels.h>
#include <landstalker/main/ScreenPictures.h>
#include <landstalker/main/ScreenRules.h>
#include <landstalker/main/StringData.h>
#include <landstalker/palettes/Palette.h>

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

namespace
{
    namespace fs = std::filesystem;
    namespace L = Landstalker::RomLabels;
    using Landstalker::GraphicsData;
    using Landstalker::Rom;
    using Landstalker::ScreenRules;
    using Landstalker::StringData;
    using File = ScreenRules::File;
    using Bytes = std::vector<uint8_t>;
    using screens_test::Is;
    using screens_test::Release;

    std::string Where(const Release& r, const std::string& what)
    {
        return std::string(r.name) + ": " + what;
    }

    // ---- The values, by hand from the disassembly (US; ExpectedText's changes for the others)

    const char* const ISLAND_MAP = R"(
locations:
  - {room: 598, name: 0x54, location: 0}
  - {room: 608, name: 0x55, location: 1}
  - {room: 623, name: 0x56, location: 2}
  - {room: 701, name: 0x57, location: 3}
  - {room: 719, name: 0x58, location: 4}
  - {room: 729, name: 0x59, location: 5}
other: {name: 0x42, location: -1}
friday_coords: [[248, 72], [280, 112], [232, 144], [168, 104], [72, 128], [64, 64]]
label_coords: [[264, 88], [256, 124], [240, 176], [144, 88], [64, 116], [48, 90]]
before_coords: [244, -11]
modes: [route, route_rest, still, flight]
palettes:
  - {name: IslandMapFgPal, at: 0}
  - {name: IslandMapBgPal, at: 16}
  - {name: InitialPlayerPal, at: 32}
palette: {black_longs: 0xF, fade_colours: 0x39}
route:
  dot_offset: [0, 16]
  frames: [[0, 4], [1, 6], [2, 8], [3, 20]]
  waypoints: [[0xAC, 0x7B], [0xB4, 0x83], [0xBA, 0x8C], [0xBB, 0x99], [0xB4, 0xA3], [0xAB, 0xAB], [0x9D, 0xAD],
    [0x90, 0xAD], [0x7F, 0xAB], [0x73, 0xA6], [0x66, 0xA1], [0x53, 0x9B], [0x46, 0x93], [0x3B, 0x8B]]
  stop_waypoint: 7
  preplant: 0x23
flight:
  counter: 0x1C
  radius: 0xC8
  angle_range: 0x100
  exit_step: 4
  thresholds: [9, 0x14]
  floor: 8
  slows: [2, 4]
  fade: {mask: 3, colours: 0x1F}
  angle_shift: 2
  wing_bit: 2
  blink: {mask: 0x3F, at: 0x30}
  cos_offset: 0x40
label: {x: 1, colour: 1, outline: 0xF}
)";

    const char* const LITHOGRAPH = "palettes: [{name: LithographPalette, at: 0}]\n";

    const char* const STARTUP = R"(
sega: {palettes: [{name: SegaLogoPalette, at: 0}], wait: 240, buttons: 0xF0}
climax: {palettes: [{name: ClimaxLogoPalette, at: 0}], wait: 179, buttons: 0xFF}
title:
  entry_d6: 0x13
  palettes: {final: Title3Palette, highlight: Title3PaletteHighlight, yellow: TitlePaletteYellowFade, blue: TitlePaletteBlueFade}
  music: [0x01, 0x10]
  effects:
    text_fade: {first: 16, after: 310, mask: 7, colours: 15, done: 0x30}
    logo_fade: {first: 0, after: 300, mask: 3, colours: 15, done: 0x2D}
    flash: {first: [1, 17], after: 280, mask: 1, colours: 14, done: 0x5A, targets: [0x0E00, 0x00EE]}
    ramp: {first: 22, after: 220, colours: 9, done: 9, stagger: 4, stagger_mask: 0xFFFC, steps: [0x22, 0x44]}
    yellow: {first: 17, after: 130, mask: 7, colours: 4, done: 0x0F}
    blue: {first: 1, after: 0, colours: 14, done: 0x0E, lag: 6, divisor: 2}
  step: {channel: 2, mask: 0xE}
  hold: 0x3C
  start_wait: 3599
  start_buttons: 0xFF
handover: {stop: 0xFE}
)";

    const char* const FADES = R"(
darkness: {steps: 6, wait: 2, colours: 0x39}
black: {steps: 6, wait: 1, colours: 0x3F}
brightness: {start: 0x200, step: 0x200}
)";

    // The keys whose values are the code's structure: a path, or the start of one ending in '.' or '['
    const std::map<File, std::vector<std::string>> READ_ONLY = {
        { File::ISLAND_MAP, { "before_coords[", "modes[", "palettes[", "flight.cos_offset" } },
        { File::LITHOGRAPH, { "palettes[" } },
        { File::STARTUP, { "sega.palettes[", "climax.palettes[", "climax.buttons", "title.entry_d6", "title.palettes.", "title.step.", "title.effects.text_fade.first",
            "title.effects.logo_fade.first", "title.effects.flash.first[", "title.effects.ramp.first", "title.effects.yellow.first", "title.effects.blue.first" } },
        { File::FADES, { "darkness.", "black.", "brightness." } },
        { File::SINE, {} },
    };

    // The islandmap.yaml values stored as sprite positions: the value + $80
    bool FramePixels(const std::string& path)
    {
        return path.compare(0, 14, "friday_coords[") == 0 || path.compare(0, 13, "label_coords[") == 0 || path.compare(0, 17, "route.dot_offset[") == 0;
    }

    bool ReadOnly(File file, const std::string& path)
    {
        const auto& list = READ_ONLY.at(file);
        return std::any_of(list.begin(), list.end(), [&](const std::string& p)
            { return path == p || ((p.back() == '.' || p.back() == '[') && path.compare(0, p.size(), p) == 0); });
    }

    // A YAML file's scalars by path ("flight.thresholds[1]"), integers as decimal text
    using Leaves = std::map<std::string, std::string>;

    void Flatten(const YAML::Node& node, const std::string& path, Leaves& leaves)
    {
        if (node.IsMap())
        {
            for (const auto& entry : node)
            {
                Flatten(entry.second, path.empty() ? entry.first.Scalar() : path + "." + entry.first.Scalar(), leaves);
            }
        }
        else if (node.IsSequence())
        {
            for (std::size_t i = 0; i < node.size(); ++i)
            {
                Flatten(node[i], path + "[" + std::to_string(i) + "]", leaves);
            }
        }
        else
        {
            int64_t value = 0;
            leaves[path] = YAML::convert<int64_t>::decode(node, value) ? std::to_string(value) : node.Scalar();
        }
    }

    Leaves Flat(const std::string& yaml)
    {
        Leaves leaves;
        Flatten(YAML::Load(yaml), "", leaves);
        return leaves;
    }

    Leaves Expected(const Release& r, File file)
    {
        Leaves leaves;
        switch (file)
        {
        case File::ISLAND_MAP:
            leaves = Flat(ISLAND_MAP);
            for (std::size_t i = 0; i < 6; ++i)
            {
                leaves["loading.locations[" + std::to_string(i) + "]"] = std::to_string(r.map_loading[i]);
            }
            leaves["loading.other"] = std::to_string(r.map_loading[6]);
            break;
        case File::LITHOGRAPH: leaves = Flat(LITHOGRAPH); break;
        case File::FADES: leaves = Flat(FADES); break;
        case File::STARTUP:
            leaves = Flat(STARTUP);
            if (Is(r, { "eur", "de", "fr" }))
            {
                // titlesetup.asm RunTitleSequence's if: 50 frames a second
                leaves["title.effects.text_fade.after"] = "280";
                leaves["title.effects.logo_fade.after"] = "270";
                leaves["title.effects.flash.after"] = "250";
                leaves["title.effects.ramp.after"] = "176";
                leaves["title.effects.yellow.after"] = "120";
            }
            if (Is(r, { "eur", "de" }))
            {
                leaves["title.effects.ramp.stagger"] = "5"; // titlepalettefx.asm _hpsStep
            }
            break;
        case File::SINE:
            for (int i = 0; i < 256; ++i)
            {
                // 256ths, rounded towards zero (the nudge: sines that are whole, a hair under)
                const double sine = 256 * std::sin(2 * 3.14159265358979323846 * i / 256);
                leaves["values[" + std::to_string(i) + "]"] = std::to_string(static_cast<int>(sine + (sine < 0 ? -1e-9 : 1e-9)));
            }
            break;
        }
        return leaves;
    }

    // ---- A YAML file edited at a path

    YAML::Node At(YAML::Node node, const std::string& path)
    {
        std::size_t pos = 0;
        while (pos < path.size())
        {
            if (path[pos] == '[')
            {
                const std::size_t end = path.find(']', pos);
                node.reset(node[std::stoul(path.substr(pos + 1, end - pos - 1))]);
                pos = end + 1;
            }
            else
            {
                pos += path[pos] == '.' ? 1 : 0;
                const std::size_t end = std::min(path.find_first_of(".[", pos), path.size());
                node.reset(node[path.substr(pos, end - pos)]);
                pos = end;
            }
        }
        return node;
    }

    std::string With(const std::string& yaml, const std::string& path, const std::string& value)
    {
        const YAML::Node root = YAML::Load(yaml);
        At(root, path) = value;
        return YAML::Dump(root);
    }

    // ---- The rules of one source

    struct Rules
    {
        ScreenRules rules;
        ScreenRules::Locations locations;

        std::string Yaml(File file) const { return rules.GetYaml(file, locations); }
        // Applied to a copy: the error, "" if it was taken (into this)
        std::string Apply(File file, const std::string& yaml)
        {
            std::string error;
            return rules.ApplyYaml(file, yaml, &locations, &error) ? std::string() : error.empty() ? "no reason" : error;
        }
    };

    Bytes All(const Rom& rom)
    {
        return rom.read_array<uint8_t>(0, static_cast<uint32_t>(rom.size()));
    }

    // The rules written into a copy of the ROM, as DataManager::InjectIntoRom writes them
    bool Inject(const ScreenRules& rules, Rom& rom)
    {
        Landstalker::PendingWrites writes;
        if (!rules.RomPrepareInject(rom, writes))
        {
            return false;
        }
        for (const auto& [name, bytes] : writes)
        {
            const std::size_t at = name.find('@');
            rom.write_array(*bytes, at == std::string::npos ? rom.get_section(name).begin : static_cast<uint32_t>(std::stoul(name.substr(at + 1), nullptr, 16)));
        }
        return true;
    }

    // The code files and the sine table that hold the rules
    const std::vector<std::string> CODE_FILES = {
        "code/graphics/staticimages/islandmaproutines.asm", "code/scripthandling/islandmaplocations.asm",
        "code/scripthandling/script_visualfx.asm", "code/graphics/staticimages/lithograph.asm",
        "code/graphics/staticimages/segalogo1.asm", "code/graphics/staticimages/segalogo2.asm",
        "code/graphics/staticimages/climaxlogo.asm", "code/system/systemutil.asm", "code/title/titlesetup.asm",
        "code/title/titlepalettefx.asm", "code/title/titlereveal.asm", "code/title/saveselectmain.asm",
        "code/system/startup.asm", "code/system/palette.asm", "code/gamelogic/screeninit.asm" };
    const std::string SINE_FILE = "assets_packed/misc/data/sinetable.bin";

    std::vector<std::string> WrittenFiles()
    {
        auto files = CODE_FILES;
        files.push_back(SINE_FILE);
        return files;
    }

    std::string Text(const fs::path& path)
    {
        const Bytes bytes = screens_test::ReadFile(path);
        return std::string(bytes.begin(), bytes.end());
    }

    std::vector<std::string> Lines(const std::string& text)
    {
        std::vector<std::string> lines;
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line))
        {
            lines.push_back(line);
        }
        return lines;
    }

    // A copy of the disassembly's code, in a folder of its own, removed at the end
    class Project
    {
    public:
        explicit Project(const fs::path& disasm) : m_source(disasm)
        {
            std::random_device random;
            m_dir = fs::temp_directory_path() / ("screen_rules_read_test_" + std::to_string(random()) + std::to_string(random()));
            fs::create_directories(m_dir / fs::path(SINE_FILE).parent_path());
            fs::copy(disasm / "code", m_dir / "code", fs::copy_options::recursive);
            fs::copy_file(disasm / SINE_FILE, m_dir / SINE_FILE);
            for (const Release& r : screens_test::RELEASES)
            {
                const std::string name = "landstalker_" + std::string(r.name) + ".asm";
                fs::copy_file(disasm / name, m_dir / name);
            }
            if (fs::exists(disasm / "build.yaml"))
            {
                fs::copy_file(disasm / "build.yaml", m_dir / "build.yaml");
            }
            fs::permissions(m_dir, fs::perms::owner_all, fs::perm_options::add);
            for (const auto& entry : fs::recursive_directory_iterator(m_dir))
            {
                fs::permissions(entry.path(), fs::perms::owner_write, fs::perm_options::add);
            }
            for (const auto& file : WrittenFiles())
            {
                m_files[file] = Text(m_dir / file);
            }
        }
        Project(const Project&) = delete;
        Project& operator=(const Project&) = delete;
        ~Project()
        {
            std::error_code ignored;
            fs::remove_all(m_dir, ignored);
        }
        const fs::path& Dir() const { return m_dir; }
        fs::path Asm(const Release& r) const { return m_dir / ("landstalker_" + std::string(r.name) + ".asm"); }
        const std::string& Original(const std::string& file) const { return m_files.at(file); }
        void Write(const std::string& file, const std::string& text) const
        {
            std::ofstream(m_dir / file, std::ios::binary) << text;
        }
        void Restore() const
        {
            for (const auto& [file, text] : m_files)
            {
                if (Text(m_dir / file) != text)
                {
                    Write(file, text);
                }
            }
        }
        // The lines that differ from the disassembly's, as "file:line"; "file: count" if a file has
        // more or fewer lines
        std::vector<std::string> Changed() const
        {
            std::vector<std::string> changed;
            for (const auto& [file, text] : m_files)
            {
                const auto now = Lines(Text(m_dir / file));
                const auto then = Lines(text);
                if (now.size() != then.size())
                {
                    changed.push_back(file + ": count");
                    continue;
                }
                for (std::size_t i = 0; i < now.size(); ++i)
                {
                    if (now[i] != then[i])
                    {
                        changed.push_back(file + ":" + std::to_string(i + 1));
                    }
                }
            }
            return changed;
        }

    private:
        fs::path m_source;
        fs::path m_dir;
        std::map<std::string, std::string> m_files;
    };

    std::string Joined(const std::vector<std::string>& list)
    {
        std::string text;
        for (const auto& item : list)
        {
            text += (text.empty() ? "" : ", ") + item;
        }
        return text;
    }

    // ---- 1, 2

    void CheckRead(const Release& r, const Rules& rom, const Rules& assembly)
    {
        for (const File file : ScreenRules::Files())
        {
            const std::string path = ScreenRules::ArchivePath(file);
            CHECK_MSG(rom.rules.Has(file), Where(r, path + " from the ROM: " + rom.rules.GetError(file)));
            CHECK_MSG(assembly.rules.Has(file), Where(r, path + " from the disassembly: " + assembly.rules.GetError(file)));
            if (!rom.rules.Has(file) || !assembly.rules.Has(file))
            {
                continue;
            }
            CHECK_MSG(rom.Yaml(file) == assembly.Yaml(file), Where(r, path + " is the same from the ROM and the disassembly"));
            const Leaves found = Flat(rom.Yaml(file));
            const Leaves expected = Expected(r, file);
            for (const auto& [key, value] : expected)
            {
                const auto it = found.find(key);
                CHECK_MSG(it != found.end() && it->second == value,
                    Where(r, path + " " + key + " is " + (it == found.end() ? "missing" : it->second) + ", not " + value));
            }
            for (const auto& [key, value] : found)
            {
                CHECK_MSG(expected.count(key) > 0, Where(r, path + " has " + key + ": " + value + ", which isn't expected"));
            }

            Rules same = rom;
            const std::string error = same.Apply(file, rom.Yaml(file));
            CHECK_MSG(error.empty(), Where(r, path + " applied to itself: " + error));
            CHECK_MSG(!same.rules.Modified() && same.locations == rom.locations && same.Yaml(file) == rom.Yaml(file),
                Where(r, path + " applied to itself changes nothing"));
        }
        // Every operand, the ones the YAML leaves out too
        CHECK_MSG(rom.rules.GetShapeValues() == assembly.rules.GetShapeValues(), Where(r, "every operand is the same from the ROM and the disassembly"));
        CHECK_MSG(rom.rules.GetShapeValues().size() == 19, Where(r, "19 pieces of code: " + std::to_string(rom.rules.GetShapeValues().size())));
        CHECK_MSG(rom.rules.GetSineTable() == assembly.rules.GetSineTable(), Where(r, "the sine table is the same from the ROM and the disassembly"));
    }

    // ---- 3

    void CheckUnchanged(const Release& r, const Rom& retail, const Rules& rom, const Rules& assembly, const Project& project)
    {
        Landstalker::PendingWrites writes;
        CHECK_MSG(rom.rules.RomPrepareInject(retail, writes) && writes.empty(), Where(r, "unchanged rules write nothing to the ROM"));
        writes.clear();
        CHECK_MSG(assembly.rules.RomPrepareInject(retail, writes) && writes.empty(), Where(r, "nor do the disassembly's"));
        CHECK_MSG(assembly.rules.AsmSave(project.Dir(), project.Asm(r), project.Dir()), Where(r, "unchanged rules save"));
        CHECK_MSG(project.Changed().empty(), Where(r, "an unchanged save leaves every line: " + Joined(project.Changed())));
        for (const auto& file : WrittenFiles())
        {
            CHECK_MSG(Text(project.Dir() / file) == project.Original(file), Where(r, "an unchanged save leaves " + file));
        }
        // To another folder: the same files
        const fs::path other = project.Dir() / "other";
        CHECK_MSG(assembly.rules.AsmSave(other, project.Asm(r), project.Dir()), Where(r, "unchanged rules save to a folder"));
        for (const auto& file : WrittenFiles())
        {
            CHECK_MSG(Text(other / file) == project.Original(file), Where(r, "saved to a folder, " + file + " is the disassembly's"));
        }
        fs::remove_all(other);
    }

    // ---- 4, 5: every value, changed alone

    // The operands whose values differ, as "Section.operand"
    std::set<std::string> Differ(const ScreenRules& a, const ScreenRules& b)
    {
        std::set<std::string> differ;
        for (const auto& [section, values] : a.GetShapeValues())
        {
            for (const auto& [name, value] : values)
            {
                if (b.GetShapeValues().at(section).at(name) != value)
                {
                    differ.insert(section + "." + name);
                }
            }
        }
        return differ;
    }

    // A value near this one that its operand holds and that ends no table
    std::string Another(const std::string& path, const std::string& value)
    {
        int64_t number = 0;
        try
        {
            number = std::stoll(value);
        }
        catch (const std::exception&)
        {
            return value + "X"; // A name
        }
        // A subq's count is at most 8, a quick 1; every other value has room above but the top ones
        return std::to_string(number == 0xFF || number == 0xFFFC || path == "flight.slows[1]" ? number - 1 : number + 1);
    }

    void CheckValue(const Release& r, File file, const std::string& path, const std::string& value, const Rom& retail, const Bytes& before,
        const Rules& rom, const Rules& assembly, const Project& project)
    {
        const std::string what = ScreenRules::ArchivePath(file) + " " + path;
        const std::string changed = Another(path, value);
        const std::string yaml = With(rom.Yaml(file), path, changed);
        Rules edited = rom;
        const std::string error = edited.Apply(file, yaml);
        if (ReadOnly(file, path))
        {
            CHECK_MSG(error.find(path) != std::string::npos && error.find("read-only") != std::string::npos && !edited.rules.Modified(),
                Where(r, what + " is refused, read-only: \"" + error + "\""));
            return;
        }
        CHECK_MSG(error.empty(), Where(r, what + " changes to " + changed + ": \"" + error + "\""));
        if (!error.empty())
        {
            return;
        }
        CHECK_MSG(edited.rules.Modified(), Where(r, what + " changed is a modification"));
        const auto operands = Differ(rom.rules, edited.rules);
        CHECK_MSG(operands.size() == 1, Where(r, what + " is one operand: " + Joined({ operands.begin(), operands.end() })));

        // The ROM: the operand's bytes and no others
        Rom injected(retail);
        CHECK_MSG(Inject(edited.rules, injected), Where(r, what + " is written to the ROM"));
        const Bytes after = All(injected);
        std::set<uint32_t> own;
        std::size_t sites = 0;
        bool stored = true;
        const auto places = rom.rules.GetOperandBytes(retail);
        for (const auto& operand : operands)
        {
            for (const auto& [address, size] : places.at(operand))
            {
                ++sites;
                for (int i = 0; i < size; ++i)
                {
                    own.insert(address + static_cast<uint32_t>(i));
                }
                if (FramePixels(path))
                {
                    stored = stored && size == 2 && (after[address] << 8 | after[address + 1]) == std::stoi(changed) + 0x80;
                }
            }
        }
        std::size_t differing = 0;
        bool only = after.size() == before.size();
        for (std::size_t i = 0; only && i < after.size(); ++i)
        {
            if (after[i] != before[i])
            {
                ++differing;
                only = own.count(static_cast<uint32_t>(i)) > 0;
            }
        }
        CHECK_MSG(only && differing >= sites && sites > 0, Where(r, what + " changes its operand's bytes only"));
        CHECK_MSG(stored, Where(r, what + " is stored as the value + $80"));
        Rules back{ {}, rom.locations };
        back.rules.RomLoad(injected);
        CHECK_MSG(back.Yaml(file) == edited.Yaml(file), Where(r, what + " reads back from the ROM"));

        // The disassembly: the operand's lines and no others
        Rules source = assembly;
        CHECK_MSG(source.Apply(file, yaml).empty(), Where(r, what + " applies to the disassembly's rules"));
        CHECK_MSG(source.rules.AsmSave(project.Dir(), project.Asm(r), project.Dir()), Where(r, what + " is saved"));
        const auto lines = project.Changed();
        CHECK_MSG(lines.size() == sites, Where(r, what + " changes its " + std::to_string(sites) + " line(s): " + Joined(lines)));
        Rules saved{ {}, rom.locations };
        saved.rules.AsmLoad(project.Asm(r), project.Dir());
        CHECK_MSG(saved.Yaml(file) == edited.Yaml(file) && saved.rules.GetShapeValues() == edited.rules.GetShapeValues(),
            Where(r, what + " reads back from the disassembly"));
        project.Restore();
    }

    void CheckValues(const Release& r, const Rom& retail, const Rules& rom, const Rules& assembly, const Project& project)
    {
        const Bytes before = All(retail);
        for (const File file : { File::ISLAND_MAP, File::LITHOGRAPH, File::STARTUP, File::FADES })
        {
            for (const auto& [path, value] : Flat(rom.Yaml(file)))
            {
                if (path.compare(0, 8, "loading.") == 0)
                {
                    // The engine's: taken, and nothing to write
                    Rules edited = rom;
                    const std::string error = edited.Apply(file, With(rom.Yaml(file), path, "65535"));
                    CHECK_MSG(error.empty() && !edited.rules.Modified() && edited.Yaml(file) == rom.Yaml(file), Where(r, path + ", the engine's: \"" + error + "\""));
                }
                else if (path.compare(0, 10, "locations[") != 0 && path.compare(0, 6, "other.") != 0)
                {
                    CheckValue(r, file, path, value, retail, before, rom, assembly, project);
                }
            }
        }
        // fades.yaml whole
        Rules fades = rom;
        const std::string error = fades.Apply(File::FADES, With(rom.Yaml(File::FADES), "darkness.wait", "3"));
        CHECK_MSG(error.find("screens/fades.yaml") != std::string::npos && error.find("until the room's fades use it") != std::string::npos,
            Where(r, "an edited fades.yaml is refused, saying until when: \"" + error + "\""));

        // The sine table: its section's bytes, and its file
        Rules sine = rom;
        CHECK_MSG(sine.Apply(File::SINE, With(With(rom.Yaml(File::SINE), "values[0]", "-5"), "values[255]", "300")).empty(), Where(r, "the sine table changes"));
        Rom injected(retail);
        CHECK_MSG(Inject(sine.rules, injected), Where(r, "the sine table is written to the ROM"));
        const Bytes after = All(injected);
        const uint32_t table = retail.get_section(L::IslandMap::SINE_TABLE).begin;
        std::vector<uint32_t> differing;
        for (std::size_t i = 0; i < after.size(); ++i)
        {
            if (after[i] != before[i])
            {
                differing.push_back(static_cast<uint32_t>(i) - table);
            }
        }
        CHECK_MSG(differing == std::vector<uint32_t>({ 0, 1, 510, 511 }), Where(r, "the sine table's two words only"));
        Rules back;
        back.rules.RomLoad(injected);
        CHECK_MSG(back.rules.GetSineTable() == sine.rules.GetSineTable() && back.rules.GetSineTable()[0] == -5, Where(r, "the sine table reads back from the ROM"));
        CHECK_MSG(sine.rules.AsmSave(project.Dir(), project.Asm(r), project.Dir()), Where(r, "the sine table is saved"));
        bool code_same = true;
        for (const auto& file : CODE_FILES)
        {
            code_same = code_same && Text(project.Dir() / file) == project.Original(file);
        }
        CHECK_MSG(code_same && Text(project.Dir() / SINE_FILE) != project.Original(SINE_FILE), Where(r, "the sine table's file only"));
        back.rules.AsmLoad(project.Asm(r), project.Dir());
        CHECK_MSG(back.rules.GetSineTable() == sine.rules.GetSineTable(), Where(r, "the sine table reads back from the disassembly"));
        project.Restore();
    }

    // The locations are StringData's, laid out again by its inject. The ROM's section for it is full:
    // another room goes in for one, and a longer list only into the disassembly
    void CheckLocations(const Release& r, const Rom& retail, const Rules& rom, const fs::path& disasm)
    {
        Rules edited = rom;
        std::string yaml = With(With(rom.Yaml(File::ISLAND_MAP), "locations[1].room", "12"), "locations[1].name", "0x43");
        yaml = With(With(yaml, "locations[1].location", "2"), "other.name", "0x44");
        std::string error = edited.Apply(File::ISLAND_MAP, yaml);
        CHECK_MSG(error.empty() && !edited.rules.Modified(), Where(r, "a location changes: \"" + error + "\""));
        auto expected = rom.locations;
        expected.erase(608);
        expected[12] = { 0x43, 2 };
        expected[0xFFFF] = { 0x44, 0xFF };
        CHECK_MSG(edited.locations == expected, Where(r, "the locations are the file's"));

        StringData strings(retail);
        CHECK_MSG(!strings.HasBeenModified(), Where(r, "the strings just loaded are unmodified"));
        strings.SetMapLocations(edited.locations);
        CHECK_MSG(strings.HasBeenModified(), Where(r, "the locations are StringData's to write"));
        Rom injected(retail);
        strings.RefreshPendingWrites(injected);
        CHECK_MSG(strings.WillFitInRom(injected), Where(r, "as many locations fit in the ROM"));
        strings.InjectIntoRom(injected);
        Rules back{ {}, StringData(injected).GetMapLocations() };
        back.rules.RomLoad(injected);
        CHECK_MSG(back.locations == expected && back.Yaml(File::ISLAND_MAP) == edited.Yaml(File::ISLAND_MAP), Where(r, "the locations read back from the ROM"));

        // One more, and none
        yaml = rom.Yaml(File::ISLAND_MAP);
        const std::string start = "locations:\n";
        const std::size_t at = yaml.find(start);
        CHECK_MSG(at != std::string::npos, Where(r, "the locations are a list"));
        if (at == std::string::npos)
        {
            return;
        }
        error = edited.Apply(File::ISLAND_MAP, std::string(yaml).insert(at + start.size(), "  - {room: 12, name: 0x43, location: 2}\n"));
        expected = rom.locations;
        expected[12] = { 0x43, 2 };
        CHECK_MSG(error.empty() && edited.locations == expected, Where(r, "a location is added: \"" + error + "\""));
        StringData source(disasm / ("landstalker_" + std::string(r.name) + ".asm"));
        source.SetMapLocations(edited.locations);
        std::random_device random;
        const fs::path dir = fs::temp_directory_path() / ("screen_rules_read_test_strings_" + std::to_string(random()) + std::to_string(random()));
        fs::create_directories(dir);
        CHECK_MSG(source.Save(dir), Where(r, "a longer list of locations is saved"));
        const Bytes entry = { 0x43, 0x02, 0x00, 0x0C, 0x54, 0x00, 0x02, 0x56 }; // Room 12, then the first room before
        bool found = false;
        for (const auto& file : fs::recursive_directory_iterator(dir))
        {
            if (file.path().filename() == "islandmaplocations.bin")
            {
                const Bytes bytes = screens_test::ReadFile(file.path());
                found = bytes.size() == expected.size() * 4 && std::equal(entry.begin(), entry.end(), bytes.begin());
            }
        }
        CHECK_MSG(found, Where(r, "the disassembly's islandmaplocations.bin has the longer list"));
        std::error_code ignored;
        fs::remove_all(dir, ignored);
        Rules none = rom;
        YAML::Node empty = YAML::Load(rom.Yaml(File::ISLAND_MAP));
        empty["locations"] = YAML::Load("[]");
        error = none.Apply(File::ISLAND_MAP, YAML::Dump(empty));
        CHECK_MSG(error.empty() && none.locations.size() == 1 && Flat(none.Yaml(File::ISLAND_MAP)).count("other.name") == 1 &&
            none.Apply(File::ISLAND_MAP, none.Yaml(File::ISLAND_MAP)).empty(), Where(r, "a map with no rooms: \"" + error + "\""));
    }

    // ---- 6

    void CheckRefusals(const Release& r, const Rules& rom)
    {
        const auto refused = [&](File file, const std::string& yaml, const std::vector<std::string>& says, const std::string& what)
        {
            Rules edited = rom;
            const std::string error = edited.Apply(file, yaml);
            bool ok = !error.empty() && !edited.rules.Modified() && edited.locations == rom.locations;
            for (const auto& word : says)
            {
                ok = ok && error.find(word) != std::string::npos;
            }
            CHECK_MSG(ok && error.find(ScreenRules::ArchivePath(file)) != std::string::npos, Where(r, what + " is refused: \"" + error + "\""));
        };
        const std::vector<std::pair<File, std::vector<std::string>>> lists = {
            { File::ISLAND_MAP, { "friday_coords", "label_coords", "friday_coords[2]", "before_coords", "loading.locations", "modes", "palettes", "route.dot_offset", "route.frames",
                "route.frames[1]", "route.waypoints", "route.waypoints[13]", "flight.thresholds", "flight.slows" } },
            { File::LITHOGRAPH, { "palettes" } },
            { File::STARTUP, { "sega.palettes", "climax.palettes", "title.music", "title.effects.flash.first", "title.effects.flash.targets", "title.effects.ramp.steps" } },
            { File::SINE, { "values" } } };
        for (const auto& [file, paths] : lists)
        {
            for (const auto& path : paths)
            {
                const YAML::Node longer = YAML::Load(rom.Yaml(file));
                YAML::Node list = At(longer, path);
                CHECK_MSG(list.IsSequence() && list.size() > 0, Where(r, path + " is a list"));
                list.push_back(YAML::Clone(list[0]));
                refused(file, YAML::Dump(longer), { path }, path + " with one more");
                const YAML::Node shorter = YAML::Load(rom.Yaml(file));
                list.reset(At(shorter, path));
                list.remove(list.size() - 1);
                refused(file, YAML::Dump(shorter), { path }, path + " with one less");
            }
        }

        // Keys: each file's first key and a nested one
        const std::vector<std::pair<File, std::pair<std::string, std::string>>> keys = {
            { File::ISLAND_MAP, { "flight", "radius" } }, { File::STARTUP, { "sega", "wait" } }, { File::FADES, { "darkness", "wait" } } };
        for (const auto& [file, key] : keys)
        {
            YAML::Node node = YAML::Load(rom.Yaml(file));
            node[key.first].remove(key.second);
            refused(file, YAML::Dump(node), { key.first, key.second }, "no " + key.second);
            node = YAML::Load(rom.Yaml(file));
            node.remove(key.first);
            refused(file, YAML::Dump(node), { key.first }, "no " + key.first);
            node = YAML::Load(rom.Yaml(file));
            node[key.first]["other_key"] = 1;
            refused(file, YAML::Dump(node), { key.first, "other_key" }, "an unknown key");
            refused(file, rom.Yaml(file) + "other_key: 1\n", { "other_key" }, "an unknown section");
            refused(file, rom.Yaml(file) + key.first + ": {}\n", { key.first, "twice" }, key.first + " twice");
        }
        refused(File::SINE, rom.Yaml(File::SINE) + "values: []\n", { "values", "twice" }, "values twice");
        for (const File file : ScreenRules::Files())
        {
            refused(file, "", {}, "an empty file");
            refused(file, "[1, 2]\n", {}, "a list");
            refused(file, "a: [\n", {}, "a file that isn't YAML");
        }

        // Values
        const auto value = [&](File file, const std::string& path, const std::string& to)
        {
            refused(file, With(rom.Yaml(file), path, to), { path }, path + ": " + to);
        };
        value(File::ISLAND_MAP, "friday_coords[0][0]", "-129");       // $80 less: the word's 0
        value(File::ISLAND_MAP, "label_coords[5][1]", "65408");       // The word's top is 65407 + $80
        value(File::ISLAND_MAP, "flight.radius", "65536");
        value(File::ISLAND_MAP, "flight.radius", "-1");
        value(File::ISLAND_MAP, "flight.radius", "far");
        value(File::ISLAND_MAP, "loading.locations[3]", "-1");
        value(File::ISLAND_MAP, "loading.locations[5]", "65536");
        value(File::ISLAND_MAP, "loading.other", "-1");
        value(File::ISLAND_MAP, "loading.other", "soon");
        value(File::ISLAND_MAP, "flight.radius", "1.5");
        value(File::ISLAND_MAP, "flight.exit_step", "0");             // addq
        value(File::ISLAND_MAP, "flight.exit_step", "9");
        value(File::ISLAND_MAP, "flight.floor", "128");               // moveq
        value(File::ISLAND_MAP, "flight.fade.mask", "256");           // A byte's immediate
        value(File::ISLAND_MAP, "route.waypoints[0][0]", "256");      // The table's bytes
        value(File::ISLAND_MAP, "route.waypoints[3][0]", "0");        // ends the table
        value(File::ISLAND_MAP, "route.frames[0][0]", "128");         // ends the table
        refused(File::ISLAND_MAP, With(rom.Yaml(File::ISLAND_MAP), "locations[0].room", "608"), { "locations", "608", "twice" }, "a room twice");
        value(File::ISLAND_MAP, "locations[0].room", "32768");        // The table's end
        value(File::ISLAND_MAP, "locations[0].location", "6");        // Past the coords
        value(File::ISLAND_MAP, "locations[0].location", "-2");
        value(File::ISLAND_MAP, "other.name", "256");
        value(File::STARTUP, "title.effects.ramp.colours", "128");
        value(File::STARTUP, "title.effects.blue.lag", "4294967296");
        value(File::STARTUP, "title.effects.blue.divisor", "[1]");
        value(File::SINE, "values[7]", "32768");
        value(File::SINE, "values[7]", "-32769");
        // The ends of what they hold
        for (const auto& [path, to] : std::map<std::string, std::string>{ { "friday_coords[0][0]", "-128" }, { "label_coords[5][1]", "65407" },
            { "flight.exit_step", "8" }, { "flight.floor", "127" }, { "route.waypoints[3][1]", "0" }, { "route.frames[0][0]", "127" } })
        {
            Rules edited = rom;
            const std::string error = edited.Apply(File::ISLAND_MAP, With(rom.Yaml(File::ISLAND_MAP), path, to));
            CHECK_MSG(error.empty(), Where(r, path + ": " + to + " is taken: \"" + error + "\""));
        }
    }

    // ---- 7

    bool Same(const Landstalker::ScreenPictures::Code::Map& a, const Landstalker::ScreenPictures::Code::Map& b)
    {
        return a.index_mask == b.index_mask && a.subtract == b.subtract && a.add == b.add && a.attributes == b.attributes && a.tiles_vram == b.tiles_vram && a.plane == b.plane;
    }

    bool Same(const Landstalker::ScreenPictures::Code::Sprite& a, const Landstalker::ScreenPictures::Code::Sprite& b)
    {
        return a.tiles_vram == b.tiles_vram && a.tile == b.tile && a.size == b.size && a.frame_step == b.frame_step;
    }

    void CheckForeignCode(const Release& r, const Rom& retail, const Rules& rom, const Project& project, const fs::path& roms)
    {
        // Another release's ROM, whose title has another form of the code: a change to it is refused
        const Rom foreign((roms / (std::string("landstalker_") + (Is(r, { "jp" }) ? "us" : "jp") + ".bin")).string());
        Rules held = rom;
        CHECK_MSG(held.Apply(File::STARTUP, With(rom.Yaml(File::STARTUP), "title.hold", "70")).empty(), Where(r, "the hold changes"));
        Landstalker::PendingWrites into_foreign;
        CHECK_MSG(!held.rules.RomPrepareInject(foreign, into_foreign) && into_foreign.empty(), Where(r, "a change to another form of the code is refused"));
        const Bytes before = All(retail);
        std::map<uint32_t, bool> operand;
        for (const auto& [name, places] : rom.rules.GetOperandBytes(retail))
        {
            for (const auto& [address, size] : places)
            {
                for (int i = 0; i < size; ++i)
                {
                    operand[address + static_cast<uint32_t>(i)] = true;
                }
            }
        }
        std::size_t bytes = 0;
        std::size_t open = 0;
        for (const auto& [section, values] : rom.rules.GetShapeValues())
        {
            const auto range = retail.get_section(section);
            std::size_t unseen = 0;
            for (uint32_t at = range.begin; at < range.end; ++at)
            {
                // The rest of the ROM is the same: the code around the byte is all that is read
                Rom changed(retail);
                changed.write<uint8_t>(static_cast<uint8_t>(before[at] ^ 0x10), at);
                ScreenRules rules;
                rules.RomLoad(changed);
                ++bytes;
                std::string error;
                for (const File file : ScreenRules::Files())
                {
                    error = error.empty() ? rules.GetError(file) : error;
                }
                if (!error.empty())
                {
                    if (error.find("isn't the code this library knows") == std::string::npos && error.find(" differs between ") == std::string::npos)
                    {
                        CHECK_MSG(false, Where(r, "a byte of " + section + " changed: \"" + error + "\""));
                    }
                }
                else if (operand.count(at) > 0)
                {
                    CHECK_MSG(rules.GetShapeValues() != rom.rules.GetShapeValues(), Where(r, "an operand's byte of " + section + " changed is another value"));
                }
                else
                {
                    ++unseen; // A displacement or an address that differs by release
                }
            }
            open += unseen;
            // The first byte of each piece's code or table: never a displacement
            Rom changed(retail);
            changed.write<uint8_t>(static_cast<uint8_t>(before[range.begin] ^ 0x10), range.begin);
            ScreenRules rules;
            rules.RomLoad(changed);
            CHECK_MSG(operand.count(range.begin) > 0 || !(rules.Has(File::ISLAND_MAP) && rules.Has(File::LITHOGRAPH) && rules.Has(File::STARTUP) && rules.Has(File::FADES)),
                Where(r, section + "'s first byte is checked"));
        }
        CHECK_MSG(open * 8 < bytes, Where(r, std::to_string(open) + " of " + std::to_string(bytes) + " bytes of the code aren't checked"));

        // One screen's code changed leaves the others' rules
        Rom changed(retail);
        changed.write<uint8_t>(0xFF, retail.get_section(L::Lithograph::CODE).begin);
        Rules partial{ {}, rom.locations };
        partial.rules.RomLoad(changed);
        CHECK_MSG(!partial.rules.Has(File::LITHOGRAPH) && partial.rules.GetError(File::LITHOGRAPH).find("DisplayLithograph") != std::string::npos,
            Where(r, "a changed lithograph's error names it: \"" + partial.rules.GetError(File::LITHOGRAPH) + "\""));
        CHECK_MSG(partial.Yaml(File::LITHOGRAPH).empty() && partial.Yaml(File::ISLAND_MAP) == rom.Yaml(File::ISLAND_MAP) &&
            partial.Yaml(File::STARTUP) == rom.Yaml(File::STARTUP), Where(r, "a changed lithograph leaves the others' rules"));
        CHECK_MSG(!partial.Apply(File::LITHOGRAPH, rom.Yaml(File::LITHOGRAPH)).empty(), Where(r, "rules can't be applied to code that isn't known"));
        // A ROM whose code isn't known takes what is unchanged (nothing), and refuses a change to it
        Rules edited = rom;
        CHECK_MSG(edited.Apply(File::ISLAND_MAP, With(rom.Yaml(File::ISLAND_MAP), "flight.radius", "150")).empty(), Where(r, "the radius changes"));
        Landstalker::PendingWrites writes;
        CHECK_MSG(edited.rules.RomPrepareInject(changed, writes) && writes.size() == 2, Where(r, "a change is written beside code that isn't known"));
        Rom other(retail);
        other.write<uint8_t>(0xFF, retail.get_section(L::IslandMap::REINDEX_CODE).begin);
        writes.clear();
        CHECK_MSG(rom.rules.RomPrepareInject(other, writes) && writes.empty(), Where(r, "code that isn't known is left alone"));
        CHECK_MSG(!edited.rules.RomPrepareInject(other, writes) && writes.empty(), Where(r, "a change to a screen whose code isn't known is refused"));

        // The pictures' values: a screen whose code isn't known lacks its own only, unless it is the VDP's
        // set-up, which says where the planes are
        using Screen = Landstalker::ScreenPictures::Screen;
        for (const auto& [section, screens, routine] : std::vector<std::tuple<std::string, std::set<Screen>, std::string>>{
                { L::Lithograph::CODE, { Screen::LITHOGRAPH }, "DisplayLithograph" }, { L::IslandMap::REINDEX_CODE, { Screen::ISLAND_MAP }, "_reindexTilemap" },
                { L::Startup::SEGA_CODE, { Screen::STARTUP }, "DisplaySegaLogo" }, { L::Startup::GAME_SELECT_STOP, { Screen::STARTUP }, "InitGameSelectScreen" },
                { L::Startup::VDP_REGS, { Screen::ISLAND_MAP, Screen::LITHOGRAPH, Screen::STARTUP }, "InitVDPRegs00" } })
        {
            Rom one(retail);
            one.write<uint8_t>(0xFF, retail.get_section(section).begin);
            ScreenRules rules;
            rules.RomLoad(one);
            const auto code = rules.GetPictureCode();
            bool same = code.unknown.size() == screens.size();
            for (const Screen screen : screens)
            {
                same = same && code.unknown.count(screen) > 0 && code.unknown.at(screen).find(routine) != std::string::npos;
            }
            const auto whole = rom.rules.GetPictureCode();
            same = same && (screens.count(Screen::ISLAND_MAP) > 0 || (Same(code.island_fg, whole.island_fg) && Same(code.friday, whole.friday))) &&
                (screens.count(Screen::LITHOGRAPH) > 0 || Same(code.lithograph, whole.lithograph)) &&
                (screens.size() == 3 || (code.plane_a == whole.plane_a && code.plane_width == whole.plane_width));
            CHECK_MSG(same, Where(r, section + " changed: the pictures' values of the others"));
        }

        // The disassembly: a line changed
        const std::vector<std::pair<std::string, std::pair<std::string, File>>> lines = {
            { CODE_FILES[0], { "\t\tandi.w\t#$03FF,d3\n", File::ISLAND_MAP } }, { CODE_FILES[3], { "\t\tjsr\t(j_FadeInFromDarkness).l\n", File::LITHOGRAPH } },
            { CODE_FILES[10], { "\t\tsubq.w\t#2,d1\n", File::STARTUP } }, { CODE_FILES[14], { "\t\tjsr\t(DarkenPalette).l\n", File::FADES } } };
        for (const auto& [file, change] : lines)
        {
            std::string text = project.Original(file);
            const std::size_t at = text.find(change.first);
            CHECK_MSG(at != std::string::npos, Where(r, file + " has the line to change"));
            if (at == std::string::npos)
            {
                continue;
            }
            text.replace(at, change.first.size(), "\t\tnop\n");
            project.Write(file, text);
            Rules rules;
            rules.rules.AsmLoad(project.Asm(r), project.Dir());
            for (const File f : ScreenRules::Files())
            {
                CHECK_MSG(rules.rules.Has(f) == (f != change.second), Where(r, file + " changed: " + ScreenRules::ArchivePath(f) + " \"" + rules.rules.GetError(f) + "\""));
            }
            CHECK_MSG(rules.rules.GetError(change.second).find(file) != std::string::npos, Where(r, "the error names " + file + ": \"" + rules.rules.GetError(change.second) + "\""));
            project.Restore();
        }
    }

    // A disassembly edited as a hacker may: a label on an operand's own line, and conditions on what
    // the build defines (it defines REGION, and not DISABLE_INTRO) in the code read
    void CheckEditedAsm(const Release& r, const Rules& assembly, const Project& project)
    {
        const std::string& sega = CODE_FILES[4];
        const std::string& fades = CODE_FILES[14];
        const auto edit = [&](const std::string& file, const std::string& before, const std::string& after)
        {
            std::string text = project.Original(file);
            const std::size_t at = text.find(before);
            CHECK_MSG(at != std::string::npos, Where(r, file + " has the line to edit"));
            project.Write(file, at == std::string::npos ? text : text.replace(at, before.size(), after));
        };
        edit(sega, "\t\tmove.w\t#240,d7\n", "_ownLabel:\tmove.w\t#240,d7\n");
        edit(fades, "\t\tjsr\t(DarkenPalette).l\n", "\tif def(DISABLE_INTRO)\n\t\tnop\n\tendif\n\tif def(REGION)\n\t\tjsr\t(DarkenPalette).l\n\telse\n\t\tnop\n\tendif\n");
        Rules edited;
        edited.rules.AsmLoad(project.Asm(r), project.Dir());
        edited.locations = assembly.locations;
        for (const File file : ScreenRules::Files())
        {
            CHECK_MSG(edited.Yaml(file) == assembly.Yaml(file), Where(r, "edited, " + ScreenRules::ArchivePath(file) + " reads the same: \"" + edited.rules.GetError(file) + "\""));
        }
        if (edited.rules.Has(File::STARTUP))
        {
            CHECK_MSG(edited.Apply(File::STARTUP, With(edited.Yaml(File::STARTUP), "sega.wait", "100")).empty() &&
                edited.rules.AsmSave(project.Dir(), project.Asm(r), project.Dir()), Where(r, "the edited disassembly is saved"));
            CHECK_MSG(Text(project.Dir() / sega).find("_ownLabel:\tmove.w\t#$0064,d7") != std::string::npos, Where(r, "a label on the line of a changed operand stays"));
        }
        project.Restore();
    }

    // ---- C17: the lines the builds share

    void CheckSharedLines(const Release& r, const Rules& assembly, const Project& project)
    {
        const auto saved = [&](const std::string& path, const std::string& value)
        {
            Rules edited = assembly;
            CHECK_MSG(edited.Apply(path.compare(0, 6, "title.") == 0 ? File::STARTUP : File::ISLAND_MAP,
                With(edited.Yaml(path.compare(0, 6, "title.") == 0 ? File::STARTUP : File::ISLAND_MAP), path, value)).empty(), Where(r, path + " changes"));
            CHECK_MSG(edited.rules.AsmSave(project.Dir(), project.Asm(r), project.Dir()), Where(r, path + " is saved"));
            std::map<std::string, int64_t> found;
            for (const Release& other : screens_test::RELEASES)
            {
                ScreenRules rules;
                rules.AsmLoad(project.Asm(other), project.Dir());
                CHECK_MSG(rules.Has(File::ISLAND_MAP) && rules.Has(File::STARTUP), Where(r, "saved, " + std::string(other.name) + "'s build still reads"));
                found[other.name] = path.compare(0, 6, "title.") == 0 ? rules.GetShapeValues().at(L::Startup::TITLE_CODE_2).at("ramp_stagger") :
                    rules.GetShapeValues().count(L::IslandMap::DISPLAY_CODE) > 0 ? rules.GetShapeValues().at(L::IslandMap::DISPLAY_CODE).at("radius") :
                    rules.GetShapeValues().at(L::IslandMap::DISPLAY_CODE_DE).at("radius");
            }
            project.Restore();
            return found;
        };
        // _hpsStep: if UK or DE, #5; else #4
        const auto stagger = saved("title.effects.ramp.stagger", "7");
        const bool pal = Is(r, { "eur", "de" });
        for (const Release& other : screens_test::RELEASES)
        {
            const bool other_pal = Is(other, { "eur", "de" });
            CHECK_MSG(stagger.at(other.name) == (other_pal == pal ? 7 : other_pal ? 5 : 4),
                Where(r, std::string(other.name) + "'s stagger is " + std::to_string(stagger.at(other.name)) + " once this one's is 7"));
        }
        // Outside any if: every build's
        for (const auto& [name, radius] : saved("flight.radius", "150"))
        {
            CHECK_MSG(radius == 150, Where(r, name + "'s radius is this one's"));
        }
    }

    // ---- The picture composer's values, the sections, the graphics inject, the archive

    void CheckPictureCode(const Release& r, const Rules& rom)
    {
        const auto values = rom.rules.GetPictureCode();
        const auto* read = &values;
        CHECK_MSG(read->unknown.empty(), Where(r, "the picture composer's values are read"));
        if (!read->unknown.empty())
        {
            return;
        }
        const auto code = screens_test::CodeFor(r);
        CHECK_MSG(read->plane_a == code.plane_a && read->plane_b == code.plane_b && read->plane_width == code.plane_width && read->plane_height == code.plane_height,
            Where(r, "the VDP's planes"));
        CHECK_MSG(Same(read->island_fg, code.island_fg) && Same(read->island_bg, code.island_bg), Where(r, "the island map's maps"));
        CHECK_MSG(Same(read->dots, code.dots) && Same(read->friday, code.friday), Where(r, "the island map's sprites"));
        CHECK_MSG(Same(read->lithograph, code.lithograph), Where(r, "the lithograph's map"));
        CHECK_MSG(read->sega_tiles_vram == code.sega_tiles_vram && read->sega_first_tile == code.sega_first_tile && read->sega_row_tiles == code.sega_row_tiles &&
            read->sega_rows == code.sega_rows, Where(r, "the Sega logo's rows"));
        CHECK_MSG(Same(read->climax, code.climax), Where(r, "the Climax logo's map"));
        CHECK_MSG(Same(read->title1, code.title1) && Same(read->title2, code.title2) && Same(read->title3, code.title3), Where(r, "the title's maps"));
        bool same = read->rect_mask == code.rect_mask && read->rect_palette == code.rect_palette && read->rectangles.size() == code.rectangles.size() &&
            read->moves.size() == code.moves.size();
        for (std::size_t i = 0; same && i < code.rectangles.size(); ++i)
        {
            const auto& a = read->rectangles[i];
            const auto& b = code.rectangles[i];
            same = a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
        }
        for (std::size_t i = 0; same && i < code.moves.size(); ++i)
        {
            const auto& a = read->moves[i];
            const auto& b = code.moves[i];
            same = a.from_x == b.from_x && a.from_y == b.from_y && a.to_x == b.to_x && a.to_y == b.to_y && a.width == b.width && a.height == b.height;
        }
        CHECK_MSG(same, Where(r, "the title's rectangles and moves"));
    }

    void CheckGraphicsInject(const Release& r, const Rom& retail, const Rules& rom)
    {
        // The rules' sections, apart from the graphics data's and from each other
        std::vector<std::string> sections = { L::Graphics::LITHOGRAPH_DATA, L::Graphics::SEGA_LOGO_DATA, L::Graphics::CLIMAX_LOGO_DATA, L::Graphics::GAME_LOAD_DATA,
            L::Graphics::TITLE_DATA, L::Graphics::ISLAND_MAP_DATA, L::Graphics::END_CREDITS_DATA, L::Graphics::HUD_SECTION, L::Graphics::SWORD_FX_SECTION,
            L::Graphics::STATUS_FX_SECTION, L::Graphics::DOWN_ARROW_SECTION, L::Graphics::RIGHT_ARROW_SECTION, L::Graphics::INV_SECTION, L::Strings::STRING_TABLE_DATA,
            L::IslandMap::SINE_TABLE };
        for (const auto& [section, values] : rom.rules.GetShapeValues())
        {
            const auto own = retail.get_section(section);
            for (const auto& other : sections)
            {
                const auto data = retail.get_section(other);
                CHECK_MSG(own.end <= data.begin || data.end <= own.begin, Where(r, section + " is apart from " + other));
            }
            sections.push_back(section);
        }

        // An unchanged graphics inject lays its data out again and points the code at it: the code
        // still reads (every byte but those displacements as it was), and its values are the same
        GraphicsData graphics(retail);
        CHECK_MSG(!graphics.HasBeenModified(), Where(r, "the graphics just loaded are unmodified"));
        Rom injected(retail);
        graphics.RefreshPendingWrites(injected);
        graphics.InjectIntoRom(injected);
        Rules after{ {}, rom.locations };
        after.rules.RomLoad(injected);
        for (const File file : ScreenRules::Files())
        {
            CHECK_MSG(after.Yaml(file) == rom.Yaml(file), Where(r, "an unchanged graphics inject leaves " + ScreenRules::ArchivePath(file) + "'s code: " + after.rules.GetError(file)));
        }
        CHECK_MSG(after.rules.GetShapeValues() == rom.rules.GetShapeValues(), Where(r, "an unchanged graphics inject leaves every operand"));

        // Its data changed (a shorter blue fade) and a rule changed in the same inject: both reach the
        // ROM
        std::string error;
        CHECK_MSG(graphics.GetScreenRules().ApplyStartupRulesYaml(With(rom.Yaml(File::STARTUP), "title.hold", "0x55"), &error), Where(r, "the hold changes: " + error));
        CHECK_MSG(graphics.HasBeenModified(), Where(r, "a changed rule modifies the graphics data"));
        graphics.GetAllPalettes().at(L::Graphics::TITLE_PALETTE_BLUE)->GetData()->SetSize(20);
        graphics.RefreshPendingWrites(injected);
        const bool fits = graphics.WillFitInRom(injected);
        CHECK_MSG(fits, Where(r, "a shorter blue fade fits"));
        if (fits)
        {
            graphics.InjectIntoRom(injected);
            CHECK_MSG(!graphics.HasBeenModified(), Where(r, "injected, the graphics data is unmodified"));
            const GraphicsData back(injected);
            const auto& rules = back.GetScreenRules();
            CHECK_MSG(rules.Has(File::STARTUP) && Flat(rules.GetStartupRulesYaml())["title.hold"] == "85",
                Where(r, "the rules read back beside moved graphics: " + rules.GetError(File::STARTUP)));
            CHECK_MSG(back.GetAllPalettes().at(L::Graphics::TITLE_PALETTE_BLUE)->GetData()->GetSize() == 20, Where(r, "the blue fade's 20 colours read back"));
            CHECK_MSG(rules.GetPictureCode().unknown.empty(), Where(r, "the composer's values read back"));
        }
    }

    void CheckAssemblyGraphics(const Release& r, const fs::path& disasm, const Rules& assembly)
    {
        // The disassembly itself is only read: the save goes to a folder
        GraphicsData graphics(disasm / ("landstalker_" + std::string(r.name) + ".asm"));
        CHECK_MSG(graphics.GetScreenRules().GetShapeValues() == assembly.rules.GetShapeValues(), Where(r, "GraphicsData reads the disassembly's rules"));
        std::string error;
        CHECK_MSG(graphics.GetScreenRules().ApplyLithographRulesYaml(assembly.Yaml(File::LITHOGRAPH), &error), Where(r, "the lithograph applies: " + error));
        CHECK_MSG(graphics.GetScreenRules().ApplyStartupRulesYaml(With(assembly.Yaml(File::STARTUP), "sega.wait", "100"), &error), Where(r, "the wait changes: " + error));
        std::random_device random;
        const fs::path dir = fs::temp_directory_path() / ("screen_rules_read_test_save_" + std::to_string(random()) + std::to_string(random()));
        fs::create_directories(dir);
        CHECK_MSG(graphics.Save(dir), Where(r, "GraphicsData saves the rules"));
        CHECK_MSG(!graphics.HasBeenModified(), Where(r, "saved, the graphics data is unmodified"));
        CHECK_MSG(Text(dir / CODE_FILES[4]).find("move.w\t#$0064,d7") != std::string::npos, Where(r, "segalogo1.asm has the wait"));
        std::error_code ignored;
        fs::remove_all(dir, ignored);
    }

    void CheckArchive(const Release& r, const Rom& retail, const Rules& rom)
    {
        auto game = std::make_shared<Landstalker::GameData>(retail);
        const Landstalker::AssetExport exporter(game, &retail);
        const auto produce = [&](const std::string& path)
        {
            std::map<std::string, Bytes> files;
            const bool ran = exporter.Produce(path, [&](const std::string& p, const Bytes& d) { files[p] = d; });
            const auto it = files.find(path);
            return ran && it != files.end() ? it->second : Bytes();
        };
        for (const File file : ScreenRules::Files())
        {
            const std::string yaml = rom.Yaml(file);
            CHECK_MSG(produce(ScreenRules::ArchivePath(file)) == Bytes(yaml.begin(), yaml.end()), Where(r, ScreenRules::ArchivePath(file) + " in the archive"));
        }
        const Landstalker::ScreenPictures pictures(*game->GetGraphicsData(), screens_test::CodeFor(r));
        std::size_t count = 0;
        bool same = true;
        Landstalker::AssetExport::ExportScreenPictures(pictures, [&](const std::string& path, const Bytes& data)
        {
            ++count;
            same = same && produce(path) == data;
        });
        CHECK_MSG(same && count == 17, Where(r, "the archive's pictures and layout are composed with the code's values"));

        // Without the code there are no files of its screen, and the export says why: the other screens'
        // are as they were, and the layout has them
        Rom changed(retail);
        changed.write<uint8_t>(0xFF, retail.get_section(L::Startup::SEGA_CODE).begin);
        auto damaged = std::make_shared<Landstalker::GameData>(changed);
        const Landstalker::AssetExport refusing(damaged, &changed);
        const auto refusal = [](const std::function<void()>& write)
        {
            try
            {
                write();
            }
            catch (const std::exception& e)
            {
                return std::string(e.what());
            }
            return std::string();
        };
        const auto nowhere = [](const std::string&, const Bytes&) {};
        for (const char* path : { "screens/startup.yaml", "graphics/pictures/Title3.png" })
        {
            const std::string error = refusal([&] { refusing.Produce(path, nowhere); });
            CHECK_MSG(error.find("DisplaySegaLogo") != std::string::npos, Where(r, std::string(path) + " can't be written without its code: \"" + error + "\""));
        }
        std::map<std::string, Bytes> left;
        refusing.Produce("screens/layout.yaml", [&](const std::string& p, const Bytes& d) { left[p] = d; });
        const Bytes layout = left["screens/layout.yaml"];
        const YAML::Node screens = YAML::Load(std::string(layout.begin(), layout.end()));
        CHECK_MSG(screens.size() == 2 && screens["islandmap"] && screens["lithograph"], Where(r, "the layout without the start-up's code"));
        CHECK_MSG(left.size() == 9 && left["graphics/pictures/IslandMap.png"] == produce("graphics/pictures/IslandMap.png") &&
            left["graphics/pictures/Lithograph.png"] == produce("graphics/pictures/Lithograph.png"), Where(r, "the other screens' pictures without it"));

        // A picture that can't be composed: its screen has none (archive_left_out_test has the archives)
        const auto bad = std::make_shared<Landstalker::GameData>(retail);
        auto map = bad->GetGraphicsData()->GetMap(L::Graphics::TITLE_2_MAP)->GetData();
        auto tile = map->GetTile(3, 3);
        tile.Attributes().setAttribute(Landstalker::TileAttributes::Attribute::ATTR_PRIORITY);
        map->SetTile(tile, 3, 3);
        const Landstalker::AssetExport broken(bad, &retail);
        const std::string error = refusal([&] { broken.Produce("graphics/pictures/SegaLogo.png", nowhere); });
        CHECK_MSG(error.find("TitleLogo") != std::string::npos, Where(r, "a title that can't be composed: \"" + error + "\""));
        const auto left_out = broken.GetLeftOutScreens();
        CHECK_MSG(left_out.size() == 1 && left_out[0].screen == "startup" && left_out[0].reason.find("TitleLogo") != std::string::npos,
            Where(r, "the start-up is left out for its picture"));
    }

    void CheckRelease(const Release& r, const fs::path& disasm, const fs::path& roms)
    {
        const auto rom_path = roms / ("landstalker_" + std::string(r.name) + ".bin");
        const std::string retail_error = screens_test::CheckRetail(rom_path, r);
        const std::string build_error = screens_test::CheckBuild(disasm / ("landstalker_" + std::string(r.name) + ".bin"), r);
        CHECK_MSG(retail_error.empty(), Where(r, retail_error));
        CHECK_MSG(build_error.empty(), Where(r, build_error));
        if (!retail_error.empty() || !build_error.empty())
        {
            return;
        }
        const Rom retail(rom_path.string());
        const Project project(disasm);
        Rules rom{ {}, StringData(retail).GetMapLocations() };
        rom.rules.RomLoad(retail);
        Rules assembly{ {}, StringData(disasm / ("landstalker_" + std::string(r.name) + ".asm")).GetMapLocations() };
        assembly.rules.AsmLoad(project.Asm(r), project.Dir());

        // Before a load there is nothing
        const ScreenRules none;
        CHECK_MSG(!none.Has(File::SINE) && none.GetYaml(File::SINE).empty() && none.GetPictureCode().unknown.size() == 3 && !none.Modified(), Where(r, "no rules before a load"));

        CheckRead(r, rom, assembly);
        for (const File file : ScreenRules::Files())
        {
            if (!rom.rules.Has(file) || !assembly.rules.Has(file))
            {
                return;
            }
        }
        CheckPictureCode(r, rom);
        CheckUnchanged(r, retail, rom, assembly, project);
        CheckValues(r, retail, rom, assembly, project);
        CheckLocations(r, retail, rom, disasm);
        CheckRefusals(r, rom);
        CheckForeignCode(r, retail, rom, project, roms);
        CheckEditedAsm(r, assembly, project);
        CheckSharedLines(r, assembly, project);
        CheckGraphicsInject(r, retail, rom);
        CheckAssemblyGraphics(r, disasm, assembly);
        CheckArchive(r, retail, rom);
    }
}

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::fprintf(stderr, "usage: %s DISASSEMBLY_DIR ROM_DIR [RELEASE...]\n", argv[0]);
        return 2;
    }
    const std::set<std::string> wanted(argv + 3, argv + argc);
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
            CheckRelease(r, argv[1], argv[2]);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, Where(r, std::string("threw: ") + e.what()));
        }
    }
    CHECK_MSG(run == (wanted.empty() ? screens_test::RELEASES.size() : wanted.size()), "every release named is one");
    std::printf("screen_rules_read_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
