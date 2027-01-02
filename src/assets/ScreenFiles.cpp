#include "ScreenFiles.h"

#include "IndexedPng.h"
#include "StrictYaml.h"

#include <landstalker/palettes/Palette.h>

#include <algorithm>
#include <bitset>

namespace ScreenFiles
{

using namespace screens;
using strict_yaml::Map;
using strict_yaml::Refuse;
using strict_yaml::Value;

namespace
{
    constexpr int LARGEST_SIDE = 16384; // IndexedPng's
    constexpr int WING_FRAMES = 2;      // MapFriday's: the wing bit's two

    std::string Where(const AssetFiles& files, const std::string& path)
    {
        return path + " in " + files.GetName();
    }

    Value ParseFile(const AssetFiles& files, const std::string& path)
    {
        const std::string where = Where(files, path);
        try
        {
            return Value::File(YAML::Load(files.ReadText(path)), where);
        }
        catch (const YAML::Exception& e)
        {
            throw std::runtime_error("couldn't read " + where + ": " + e.what());
        }
    }

    // parse's rules in a file
    template <class Rules>
    Rules ReadRules(const AssetFiles& files, const std::string& path, Rules (*parse)(const YAML::Node&, const std::string&))
    {
        const Value file = ParseFile(files, path);
        return parse(file.Node(), file.Where());
    }

    // "#RRGGBB", as its Genesis colour
    uint16_t Colour(const Value& value)
    {
        const std::string text = value.Node().IsScalar() ? value.Node().Scalar() : std::string();
        if (text.size() != 7 || text[0] != '#' || text.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos)
        {
            Refuse(value.Where() + " must be a colour, \"#RRGGBB\"");
        }
        Landstalker::Palette::Colour colour;
        colour.FromRGB(static_cast<uint32_t>(std::stoul(text.substr(1), nullptr, 16)));
        return colour.GetGenesis();
    }

    std::string PalettePath(const std::string& name) { return "graphics/palettes/" + name + ".yaml"; }

    // graphics/palettes/<name>.yaml: its colours by slot of its line (slots; without them, 0 on)
    std::vector<SlotColour> ReadPalette(const AssetFiles& files, const std::string& name)
    {
        const Map map(ParseFile(files, PalettePath(name)), {"colours"}, {"slots"});
        const auto list = map["colours"].ListOfAtLeast(1);
        if (list.size() > static_cast<std::size_t>(LINE_SLOTS))
        {
            Refuse(map["colours"].Where() + " has more than " + std::to_string(LINE_SLOTS));
        }
        std::vector<SlotColour> colours;
        for (std::size_t i = 0; i < list.size(); ++i)
        {
            colours.push_back({static_cast<int>(i), Colour(list[i])});
        }
        if (map.Has("slots"))
        {
            const auto slots = map["slots"].List(list.size());
            std::bitset<LINE_SLOTS> seen;
            for (std::size_t i = 0; i < slots.size(); ++i)
            {
                colours[i].slot = slots[i].Int(0, LINE_SLOTS - 1);
                if (seen.test(static_cast<std::size_t>(colours[i].slot)))
                {
                    Refuse(slots[i].Where() + " is there twice: " + std::to_string(colours[i].slot));
                }
                seen.set(static_cast<std::size_t>(colours[i].slot));
            }
        }
        return colours;
    }

    // One whose slots must be first to first + count - 1: their colours in turn
    std::vector<uint16_t> ReadPaletteSlots(const AssetFiles& files, const std::string& name, int first, int count)
    {
        std::vector<SlotColour> colours = ReadPalette(files, name);
        std::sort(colours.begin(), colours.end(), [](const SlotColour& a, const SlotColour& b) { return a.slot < b.slot; });
        if (static_cast<int>(colours.size()) != count || colours.front().slot != first || colours.back().slot != first + count - 1)
        {
            Refuse(Where(files, PalettePath(name)) + ": its slots must be " + std::to_string(first) + " to " +
                   std::to_string(first + count - 1));
        }
        std::vector<uint16_t> words;
        for (const SlotColour& colour : colours)
        {
            words.push_back(colour.colour);
        }
        return words;
    }

    std::array<uint16_t, LINE_SLOTS> ReadPaletteLine(const AssetFiles& files, const std::string& name)
    {
        const auto words = ReadPaletteSlots(files, name, 0, LINE_SLOTS);
        std::array<uint16_t, LINE_SLOTS> line{};
        std::copy(words.begin(), words.end(), line.begin());
        return line;
    }

    // { steps: [["#RRGGBB"], ...] }: a sweep's colours in turn
    std::vector<uint16_t> ReadPaletteSteps(const AssetFiles& files, const std::string& name)
    {
        constexpr std::size_t MOST = 0x100;
        const Value steps = Map(ParseFile(files, PalettePath(name)), {"steps"})["steps"];
        std::vector<uint16_t> words;
        for (const Value& step : steps.ListOfAtLeast(1))
        {
            words.push_back(Colour(step.List(1)[0]));
        }
        if (words.size() > MOST)
        {
            Refuse(steps.Where() + " has more than " + std::to_string(MOST));
        }
        return words;
    }

    // What palettes load, by slot of the screen's 64
    std::vector<SlotColour> ReadLoads(const AssetFiles& files, const std::vector<PaletteLoad>& palettes)
    {
        std::vector<SlotColour> colours;
        for (const PaletteLoad& load : palettes)
        {
            for (const SlotColour& colour : ReadPalette(files, load.name))
            {
                if (load.at + colour.slot >= PALETTE_SLOTS)
                {
                    Refuse(Where(files, PalettePath(load.name)) + " loaded at slot " + std::to_string(load.at) + " goes past the last, " +
                           std::to_string(PALETTE_SLOTS - 1));
                }
                colours.push_back({load.at + colour.slot, colour.colour});
            }
        }
        return colours;
    }

    // The slots a screen's pictures may use: those its palettes load or its program writes
    using Slots = std::bitset<PALETTE_SLOTS>;
    Slots SlotsOf(const std::vector<SlotColour>& colours)
    {
        Slots slots;
        for (const SlotColour& colour : colours)
        {
            slots.set(static_cast<std::size_t>(colour.slot));
        }
        return slots;
    }

    void CheckSlot(int slot, const Slots& slots, const std::string& what)
    {
        if (!slots.test(static_cast<std::size_t>(slot)))
        {
            Refuse(what + " uses slot " + std::to_string(slot) + ", which its screen has no colour for");
        }
    }

    // The pictures the screens name, each read once
    class Pictures
    {
    public:
        explicit Pictures(const AssetFiles& files) : files(files) {}

        // name's, which must use only slots
        const Picture& Get(const std::string& name, const Slots& slots)
        {
            auto found = read.find(name);
            if (found == read.end())
            {
                found = read.emplace(name, ReadPicture(files, name)).first;
            }
            const Picture& picture = found->second;
            if (picture.colours == ImageColours::SLOTS)
            {
                std::bitset<256> used;
                for (const uint8_t value : picture.slots)
                {
                    used.set(value);
                }
                for (int slot = 0; slot < PALETTE_SLOTS; ++slot)
                {
                    if (used.test(static_cast<std::size_t>(slot)))
                    {
                        CheckSlot(slot, slots, Name(name));
                    }
                }
            }
            return picture;
        }
        void Check(const Layout::Items& items, const Slots& slots)
        {
            for (const Layout::Item& item : items)
            {
                Get(item.name, slots);
            }
        }
        void CheckSheet(const std::string& name, int frames, const Slots& slots)
        {
            const Picture& sheet = Get(name, slots);
            if (!sheet.IsSheet() || sheet.frame_count < frames)
            {
                Refuse(Name(name) + " must be a sheet of at least " + std::to_string(frames) + " frames");
            }
        }

        std::map<std::string, Picture> Take() { return std::move(read); }

    private:
        std::string Name(const std::string& name) const { return Where(files, "graphics/pictures/" + name); }

        const AssetFiles& files;
        std::map<std::string, Picture> read;
    };

    // read's result, or nullopt and why not
    template <class Read>
    auto Try(const Read& read, std::string& error) -> std::optional<decltype(read())>
    {
        try
        {
            return read();
        }
        catch (const std::exception& e)
        {
            error = e.what();
            return std::nullopt;
        }
    }
}

SineTable ReadSineTable(const AssetFiles& files)
{
    return ReadRules(files, SINE_TABLE, ParseSineTable);
}

Picture ReadPicture(const AssetFiles& files, const std::string& name)
{
    if (!IsAssetName(name))
    {
        Refuse("\"" + name + "\" isn't the name of a picture");
    }
    const std::string base = "graphics/pictures/" + name;
    const Map map(ParseFile(files, base + ".yaml"), {"colours", "fade_with", "pixel_scale", "origin"},
                  {"transparent", "cell_width", "cell_height", "frame_count"});
    const std::string png = Where(files, base + ".png");
    Picture picture;
    picture.colours = static_cast<ImageColours>(map["colours"].OneOf({"slots", "rgb"}));
    picture.fade_with = map["fade_with"].Int(0, PALETTE_SLOTS - 1);
    picture.pixel_scale = map["pixel_scale"].Int(1, LARGEST_SIDE);
    const auto origin = map["origin"].List(2);
    picture.origin_x = origin[0].Int(-LARGEST_SIDE, LARGEST_SIDE);
    picture.origin_y = origin[1].Int(-LARGEST_SIDE, LARGEST_SIDE);

    if (picture.colours == ImageColours::SLOTS)
    {
        const int transparent = map.Has("transparent") ? map["transparent"].Int(0, 0xFF) : TRANSPARENT + 1;
        IndexedPng image = DecodeIndexedPng(files.ReadRequired(base + ".png"), png);
        picture.width = static_cast<int>(image.width);
        picture.height = static_cast<int>(image.height);
        for (uint8_t& value : image.pixels)
        {
            if (value == transparent)
            {
                value = TRANSPARENT;
            }
            else if (value == TRANSPARENT)
            {
                Refuse(png + " has a pixel of 255, which only its transparent value can be");
            }
            else if (value >= FIRST_OWN_COLOUR)
            {
                if (value >= image.palette.size())
                {
                    Refuse(png + " has a pixel of " + std::to_string(value) + ", a colour its palette doesn't have");
                }
                picture.own.Set(value, image.palette[value]);
            }
        }
        picture.slots = std::move(image.pixels);
    }
    else
    {
        if (map.Has("transparent"))
        {
            Refuse(map["transparent"].Where() + " is only for a picture of slots");
        }
        RgbaPng image = DecodePng(files.ReadRequired(base + ".png"), png);
        constexpr int RGB = 2, RGBA = 6; // PNG_COLOR_TYPE_*
        if (image.colour_type != RGB && image.colour_type != RGBA)
        {
            Refuse(png + " must be RGB or RGBA");
        }
        picture.width = static_cast<int>(image.width);
        picture.height = static_cast<int>(image.height);
        picture.rgba = std::move(image.pixels);
    }

    if (picture.width % picture.pixel_scale != 0 || picture.height % picture.pixel_scale != 0)
    {
        Refuse(png + ": its " + std::to_string(picture.width) + "x" + std::to_string(picture.height) + " pixels aren't a multiple of pixel_scale, " +
               std::to_string(picture.pixel_scale));
    }
    if (map.Has("cell_width") || map.Has("cell_height") || map.Has("frame_count"))
    {
        for (const char* key : {"cell_width", "cell_height", "frame_count"})
        {
            if (!map.Has(key))
            {
                Refuse(Where(files, base + ".yaml") + " lacks " + key + ", which a sheet of frames has");
            }
        }
        const int width = picture.width / picture.pixel_scale;
        const int height = picture.height / picture.pixel_scale;
        picture.cell_width = map["cell_width"].Int(1, LARGEST_SIDE);
        picture.cell_height = map["cell_height"].Int(1, LARGEST_SIDE);
        if (width % picture.cell_width != 0 || height % picture.cell_height != 0)
        {
            Refuse(png + ": its " + std::to_string(width) + "x" + std::to_string(height) + " game pixels don't divide into frames of " +
                   std::to_string(picture.cell_width) + "x" + std::to_string(picture.cell_height));
        }
        const int64_t cells = static_cast<int64_t>(width / picture.cell_width) * (height / picture.cell_height);
        picture.frame_count = map["frame_count"].Int(1, cells);
    }
    return picture;
}

ScreenData Read(const AssetFiles& files, const std::optional<SineTable>& sine, const std::string& sine_error,
                const std::vector<ArchiveRules::LeftOutScreen>& left_out)
{
    ScreenData data;
    data.layout = Try([&] { return ReadRules(files, "screens/layout.yaml", ParseLayout); }, data.layout_error);
    data.fades = Try([&] { return ReadRules(files, "screens/fades.yaml", ParseFadeRules); }, data.fades_error);
    Pictures pictures(files);
    // The layout, with the entry of the screen whose error it is given; the screen's fades must be there too
    const auto layout = [&](std::string Layout::* error) -> const Layout&
    {
        if (!data.layout || !data.fades)
        {
            Refuse(data.layout ? data.fades_error : data.layout_error);
        }
        if (!((*data.layout).*error).empty())
        {
            Refuse((*data.layout).*error);
        }
        return *data.layout;
    };

    data.islandmap = Try([&]
    {
        ScreenData::IslandMap map{ReadRules(files, "screens/islandmap.yaml", ParseIslandMapRules), {}, {}};
        const Layout::IslandMap& shown = layout(&Layout::islandmap_error).islandmap;
        if (!sine)
        {
            Refuse(sine_error);
        }
        map.sine = *sine;
        map.colours = ReadLoads(files, map.rules.palettes);
        const Slots slots = SlotsOf(map.colours);
        CheckSlot(map.rules.label.colour, slots, Where(files, "screens/islandmap.yaml") + ": label.colour");
        CheckSlot(map.rules.label.outline, slots, Where(files, "screens/islandmap.yaml") + ": label.outline");
        pictures.Check(shown.pictures, slots);
        pictures.Check(shown.overlays, slots);
        int last_dot = 0;
        for (const auto& frame : map.rules.route.frames)
        {
            last_dot = std::max(last_dot, frame.frame);
        }
        pictures.CheckSheet(shown.dots, last_dot + 1, slots);
        pictures.CheckSheet(shown.friday, WING_FRAMES, slots);
        return map;
    }, data.islandmap_error);

    data.lithograph = Try([&]
    {
        ScreenData::Lithograph lithograph{ReadRules(files, "screens/lithograph.yaml", ParseLithographRules), {}};
        lithograph.colours = ReadLoads(files, lithograph.rules.palettes);
        const Slots slots = SlotsOf(lithograph.colours);
        const Layout::Screen& shown = layout(&Layout::lithograph_error).lithograph;
        pictures.Check(shown.pictures, slots);
        pictures.Check(shown.overlays, slots);
        return lithograph;
    }, data.lithograph_error);

    data.startup = Try([&]
    {
        ScreenData::Startup startup;
        startup.rules = ReadRules(files, "screens/startup.yaml", ParseStartupRules);
        startup.sega_colours = ReadLoads(files, startup.rules.sega.palettes);
        startup.climax_colours = ReadLoads(files, startup.rules.climax.palettes);
        const StartupRules::Title& title = startup.rules.title;
        startup.final_colours = ReadPaletteLine(files, title.final_palette);
        startup.highlight_colours = ReadPaletteLine(files, title.highlight_palette);
        startup.yellow_colours = ReadPaletteSlots(files, title.yellow_palette, title.yellow.first % LINE_SLOTS, title.yellow.colours + 1);
        startup.blue_steps = ReadPaletteSteps(files, title.blue_palette);
        // The title's program writes the whole of its two lines
        Slots title_slots;
        for (std::size_t slot = 0; slot < 2 * LINE_SLOTS; ++slot)
        {
            title_slots.set(slot);
        }
        const Layout& shown = layout(&Layout::startup_error);
        for (const auto& [screen, slots] : {std::pair<const Layout::Screen&, Slots>{shown.sega, SlotsOf(startup.sega_colours)},
                                            {shown.climax, SlotsOf(startup.climax_colours)},
                                            {shown.title, title_slots}})
        {
            pictures.Check(screen.pictures, slots);
            pictures.Check(screen.overlays, slots);
        }
        pictures.Check(shown.title.after, title_slots);
        return startup;
    }, data.startup_error);
    data.pictures = pictures.Take();
    const auto missing = [&files](const std::string& path)
    {
        try
        {
            return !files.Read(path).has_value();
        }
        catch (const std::exception&)
        {
            return false; // (A ROM's: its error says why already)
        }
    };
    for (const auto& [screen, reason] : left_out)
    {
        std::string* error = screen == "islandmap" ? &data.islandmap_error : screen == "lithograph" ? &data.lithograph_error
                             : screen == "startup" ? &data.startup_error : nullptr;
        const std::string rules = "screens/" + screen + ".yaml";
        if (error != nullptr && !error->empty() && missing(rules))
        {
            *error = files.GetName() + " was made without " + rules + ": " + reason;
        }
    }
    return data;
}

std::vector<std::string> RefusedWarnings(const ScreenData& data, const std::vector<ArchiveRules::LeftOutScreen>& left_out)
{
    std::vector<std::string> warnings;
    for (const auto& [screen, error] : {std::pair<std::string, const std::string&>{"islandmap", data.islandmap_error},
                                        {"lithograph", data.lithograph_error}, {"startup", data.startup_error}})
    {
        const bool listed = std::any_of(left_out.begin(), left_out.end(), [&name = screen](const auto& l) { return l.screen == name; });
        if (!error.empty() && !listed)
        {
            warnings.push_back("The archive has " + ArchiveRules::ScreenName(screen) + ", but the engine can't use " +
                               (screen == "startup" ? "them: " : "it: ") + error + ". It plays everything else without " +
                               (screen == "startup" ? "them." : "that screen."));
        }
    }
    return warnings;
}

std::vector<std::string> RefusedWarnings(const AssetFiles& files, const std::vector<ArchiveRules::LeftOutScreen>& left_out)
{
    std::string sine_error;
    const auto sine = Try([&] { return ReadSineTable(files); }, sine_error);
    return RefusedWarnings(Read(files, sine, sine_error, left_out), left_out);
}

} // namespace ScreenFiles
