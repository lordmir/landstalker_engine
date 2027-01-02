// screen_files_test: the engine's reading of the static screens' files (src/screens/ScreenRules,
// src/assets/ScreenFiles, DecodePng) on hand-made ones; needs no ROM or archive:
// - the rules files: every key missing, unknown or twice, every value of the wrong kind, and every
//   number just past its operand refused, naming the place; the island map's geometry past what the
//   game's tables hold read (C54);
// - pictures (C53, C58): slots, own colours with their alpha, the transparent value as 255, RGB and
//   RGBA, pixel_scale, sheets and origins, of any size, and what each refuses;
// - a source's screens: what they hold, a slot only its screen's palettes give (C60), overlays, the
//   sheets' least frames, and each screen off on its own with the others on.

#include "../collision/Check.h"
#include "PngWriter.h"

#include "AssetFiles.h"
#include "IndexedPng.h"
#include "ScreenFiles.h"

#include <yaml-cpp/yaml.h>

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    using namespace screens;
    using screens_test::Png;

    // A source in memory
    class MemoryFiles : public AssetFiles
    {
    public:
        std::map<std::string, std::string> files;
        std::optional<std::vector<uint8_t>> Read(const std::string& path) const override
        {
            const auto found = files.find(path);
            return found == files.end() ? std::nullopt : std::optional(std::vector<uint8_t>(found->second.begin(), found->second.end()));
        }
        std::string GetName() const override { return "the test's"; }
    };

    // Why read fails ("" if it doesn't)
    std::string ErrorOf(const std::function<void()>& read)
    {
        try
        {
            read();
            return {};
        }
        catch (const std::runtime_error& e)
        {
            return *e.what() ? e.what() : "(no message)";
        }
    }
    void Refused(const std::string& error, const std::string& part, const std::string& what)
    {
        CHECK_MSG(!error.empty() && error.find(part) != std::string::npos,
                  what + (error.empty() ? " isn't refused" : ": refused, not for \"" + part + "\": " + error));
    }
    void Accepted(const std::string& error, const std::string& what) { CHECK_MSG(error.empty(), what + " is refused: " + error); }

    const char* const ISLAND_MAP = R"(
locations: [{room: 598, name: 0x54, location: 0}, {room: 608, name: 0x55, location: 1}]
other: {name: 0x42, location: -1}
friday_coords: [[248, 72], [280, 112]]
label_coords: [[264, 88], [256, 124]]
before_coords: [244, -11]
loading: {locations: [10, 9], other: 8}
modes: [route, route_rest, still, flight]
palettes: [{name: Map, at: 0}, {name: Pair, at: 20}]
palette: {black_longs: 15, fade_colours: 57}
route: {dot_offset: [0, 16], frames: [[0, 4], [2, 6]], waypoints: [[172, 123], [180, 131]], stop_waypoint: 7, preplant: 35}
flight: {counter: 28, radius: 200, angle_range: 256, exit_step: 4, thresholds: [9, 20], floor: 8, slows: [2, 3], fade: {mask: 5, colours: 31},
         angle_shift: 1, wing_bit: 6, blink: {mask: 63, at: 48}, cos_offset: 64}
label: {x: 10, colour: 1, outline: 15}
)";
    const char* const LITHOGRAPH = "palettes: [{name: Pair, at: 4}]\n";
    const char* const STARTUP = R"(
sega: {palettes: [{name: Pair, at: 0}], wait: 240, buttons: 0xF0}
climax: {palettes: [{name: Map, at: 0}], wait: 179, buttons: 255}
title:
  entry_d6: 19
  palettes: {final: Map, highlight: Map2, yellow: Yellow, blue: Blue}
  music: [1, 16]
  effects:
    text_fade: {first: 16, after: 310, mask: 7, colours: 15, done: 48}
    logo_fade: {first: 1, after: 300, mask: 3, colours: 14, done: 45}
    flash: {first: [2, 17], after: 280, mask: 1, colours: 13, done: 90, targets: [0x0E00, 0x00EE]}
    ramp: {first: 22, after: 220, colours: 9, done: 8, stagger: 4, stagger_mask: 0xFFFC, steps: [0x22, 0x44]}
    yellow: {first: 17, after: 130, mask: 6, colours: 2, done: 15}
    blue: {first: 3, after: 2, colours: 12, done: 10, lag: 6, divisor: 5}
  step: {channel: 2, mask: 14}
  hold: 60
  start_wait: 3599
  start_buttons: 254
handover: {stop: 0xFD}
)";
    const char* const FADES = R"(
darkness: {steps: 6, wait: 2, colours: 57}
black: {steps: 5, wait: 1, colours: 63}
brightness: {start: 512, step: 256}
)";
    const char* const LAYOUT = R"(
islandmap:
  frame: [320, 224]
  pictures: [{name: Map, at: [0, 24]}]
  overlays: [{name: Over, at: [-5, 3]}, {name: Map, at: [1, 2]}]
  sprites: {dots: Dots, friday: Friday}
lithograph: {frame: [640, 448], pictures: [{name: Stone, at: [120, 40]}]}
sega: {frame: [320, 200], pictures: []}
climax: {frame: [300, 224], pictures: [{name: Map, at: [64, 64]}]}
title: {frame: [320, 224], before: [{name: Map, at: [16, 8]}], after: [{name: Map, at: [0, 0]}, {name: Over, at: [9, 9]}]}
)";

    std::string SineText()
    {
        std::string text = "values: [";
        for (int i = 0; i < 256; ++i)
        {
            text += (i ? ", " : "") + std::to_string(i * 3 - 300);
        }
        return text + "]\n";
    }

    // ---- The rules files

    // A place in a YAML tree: a key, or an index as "#3"
    using Path = std::vector<std::string>;
    YAML::Node At(const YAML::Node& root, const Path& path)
    {
        std::vector<YAML::Node> nodes{root};
        for (const std::string& step : path)
        {
            nodes.push_back(step[0] == '#' ? nodes.back()[std::stoul(step.substr(1))] : nodes.back()[step]);
        }
        return nodes.back();
    }
    std::string Text(const Path& path)
    {
        std::string text;
        for (const std::string& step : path)
        {
            text += step[0] == '#' ? "[" + step.substr(1) + "]" : (text.empty() ? "" : ".") + step;
        }
        return text;
    }
    Path Split(const std::string& text) // "a.b.#1"
    {
        Path path;
        std::size_t at = 0;
        while (at <= text.size())
        {
            const std::size_t end = std::min(text.find('.', at), text.size());
            path.push_back(text.substr(at, end - at));
            at = end + 1;
        }
        return path;
    }

    std::string LastKey(const Path& path)
    {
        for (auto step = path.rbegin(); step != path.rend(); ++step)
        {
            if ((*step)[0] != '#')
            {
                return *step;
            }
        }
        return {};
    }

    using Parse = std::function<void(const YAML::Node&)>;
    void CheckStrict(const YAML::Node& root, const Parse& parse, const Path& path, const std::set<std::string>& optional)
    {
        const YAML::Node node = At(root, path);
        const auto changed = [&](const std::function<void(YAML::Node)>& change)
        {
            const YAML::Node copy = YAML::Clone(root);
            change(At(copy, path));
            return ErrorOf([&] { parse(copy); });
        };
        const std::string name = Text(path);
        if (node.IsMap())
        {
            Refused(changed([](YAML::Node n) { n["surplus"] = 1; }), "surplus", name + " with an unknown key");
            for (const auto& entry : node)
            {
                const std::string key = entry.first.Scalar();
                if (optional.count(key) == 0)
                {
                    Refused(changed([&](YAML::Node n) { n.remove(key); }), key, name + " without " + key);
                }
                Path child = path;
                child.push_back(key);
                CheckStrict(root, parse, child, optional);
            }
            if (!path.empty())
            {
                Refused(changed([](YAML::Node n) { n = YAML::Node(3); }), path.back()[0] == '#' ? name : path.back(), name + " a number");
            }
            return;
        }
        Refused(changed([](YAML::Node n) { n = YAML::Node("not/this"); }), LastKey(path), name + " a word");
        Refused(changed([](YAML::Node n) { n = YAML::Load("{a: 1}"); }), LastKey(path), name + " a map");
        if (node.IsSequence())
        {
            for (std::size_t i = 0; i < node.size(); ++i)
            {
                Path child = path;
                child.push_back("#" + std::to_string(i));
                CheckStrict(root, parse, child, optional);
            }
        }
    }

    struct Range
    {
        const char* paths; // Several, apart by spaces
        int64_t least, most;
    };
    void CheckRanges(const YAML::Node& root, const Parse& parse, const std::vector<Range>& ranges)
    {
        for (const Range& range : ranges)
        {
            std::istringstream paths(range.paths);
            for (std::string text; paths >> text;)
            {
                const auto with = [&](int64_t value)
                {
                    const YAML::Node copy = YAML::Clone(root);
                    At(copy, Split(text)) = value;
                    return ErrorOf([&] { parse(copy); });
                };
                const auto name = [&](int64_t value) { return text + " " + std::to_string(value); };
                Accepted(with(range.least), name(range.least));
                Accepted(with(range.most), name(range.most));
                Refused(with(range.least - 1), "must be a number from", name(range.least - 1));
                Refused(with(range.most + 1), "must be a number from", name(range.most + 1));
            }
        }
    }

    template <class Rules> Parse With(Rules (*parse)(const YAML::Node&, const std::string&))
    {
        return [parse](const YAML::Node& node) { parse(node, "the file"); };
    }

    void TestRules()
    {
        const YAML::Node map = YAML::Load(ISLAND_MAP);
        const Parse parse_map = With(ParseIslandMapRules);
        Accepted(ErrorOf([&] { parse_map(map); }), "the island map");
        CheckStrict(map, parse_map, {}, {});
        CheckRanges(map, parse_map, {
            {"locations.#0.room", 0, 0x7FFF},
            {"locations.#1.name other.name", 0, 0xFFFF},
            {"locations.#0.location other.location", -1, 1},
            // The geometry, past a byte and past a word (C54)
            {"friday_coords.#0.#0 friday_coords.#1.#1 label_coords.#0.#0 label_coords.#1.#1 before_coords.#0 before_coords.#1 "
             "route.dot_offset.#0 route.dot_offset.#1 route.waypoints.#0.#0 route.waypoints.#1.#1", -32768, 32768},
            {"palettes.#0.at palette.fade_colours flight.fade.colours label.colour label.outline", 0, 63},
            {"palette.black_longs", 0, 31},
            {"route.frames.#0.#0", 0, 32768},
            {"route.frames.#1.#1 flight.fade.mask", 0, 0xFF},
            {"loading.locations.#0 loading.locations.#1 loading.other route.stop_waypoint route.preplant flight.counter flight.radius flight.angle_range flight.thresholds.#0 flight.thresholds.#1 "
             "flight.blink.mask flight.blink.at flight.cos_offset label.x", 0, 0xFFFF},
            {"flight.exit_step flight.slows.#0 flight.slows.#1 flight.angle_shift", 1, 8},
            {"flight.floor", 0, 0x7F},
            {"flight.wing_bit", 0, 7},
        });
        const IslandMapRules r = ParseIslandMapRules(map, "the file");
        CHECK(r.before_coords == (Point{244, -11}) && r.friday_coords == (std::vector<Point>{{248, 72}, {280, 112}}));
        CHECK(r.label_coords == (std::vector<Point>{{264, 88}, {256, 124}}));
        CHECK(r.loading == (IslandMapRules::Loading{{10, 9}, 8}) && r.GetLoading(0) == 10 && r.GetLoading(1) == 9 && r.GetLoading(-1) == 8);
        CHECK(r.palettes == (std::vector<PaletteLoad>{{"Map", 0}, {"Pair", 20}}));
        CHECK(r.Find(608) == (IslandMapRules::Location{608, 0x55, 1}));
        CHECK(r.Find(609) == r.other && r.other.name == 0x42 && r.other.location == -1);
        CHECK(r.modes == (std::array{IslandMapRules::Mode::ROUTE, IslandMapRules::Mode::ROUTE_REST, IslandMapRules::Mode::STILL, IslandMapRules::Mode::FLIGHT}));
        CHECK_EQ(r.black_longs, 15);
        CHECK_EQ(r.fade_colours, 57);
        CHECK(r.route == (IslandMapRules::Route{{0, 16}, {{0, 4}, {2, 6}}, {{172, 123}, {180, 131}}, 7, 35}));
        CHECK(r.flight == (IslandMapRules::Flight{28, 200, 256, 4, {9, 20}, 8, {2, 3}, 5, 31, 1, 6, 63, 48, 64}));
        CHECK(r.label == (IslandMapRules::Label{10, 1, 15}));

        // More towns, a longer route, more dots, modes in another order: no count of the game's tables
        YAML::Node bigger = YAML::Clone(map);
        for (int i = 0; i < 300; ++i)
        {
            bigger["friday_coords"].push_back(YAML::Load("[1000, 2000]"));
            bigger["label_coords"].push_back(YAML::Load("[1000, 2000]"));
            bigger["loading"]["locations"].push_back(i);
            bigger["route"]["waypoints"].push_back(YAML::Load("[5000, 400]"));
            bigger["route"]["frames"].push_back(YAML::Load("[30, 4]"));
        }
        bigger["locations"].push_back(YAML::Load("{room: 1, name: 2, location: 301}"));
        bigger["modes"] = YAML::Load("[flight, still, route, route]");
        const IslandMapRules big = ParseIslandMapRules(bigger, "the file");
        CHECK_EQ(big.Find(1).location, 301);
        CHECK_EQ(big.GetLoading(301), 299);
        CHECK(big.route.waypoints.size() == 302 && big.route.waypoints.back() == (Point{5000, 400}) && big.route.frames.size() == 302);
        CHECK(big.modes[0] == IslandMapRules::Mode::FLIGHT && big.modes[3] == IslandMapRules::Mode::ROUTE);

        const auto refused = [&](const YAML::Node& root, const Parse& parse, const std::string& path, const std::string& value, const std::string& part)
        {
            const YAML::Node copy = YAML::Clone(root);
            At(copy, Split(path)) = YAML::Load(value);
            Refused(ErrorOf([&] { parse(copy); }), part, path + ": " + value);
        };
        refused(map, parse_map, "locations.#1.room", "598", "598 is there twice");
        refused(map, parse_map, "label_coords", "[[1, 2]]", "as many positions as friday_coords: 2");
        refused(map, parse_map, "route.waypoints", "[]", "at least 1");
        refused(map, parse_map, "route.frames", "[]", "at least 1");
        refused(map, parse_map, "palettes", "[]", "at least 1");
        refused(map, parse_map, "modes", "[route, still, flight]", "a list of 4");
        refused(map, parse_map, "before_coords", "[1, 2, 3]", "a list of 2");
        refused(map, parse_map, "loading.locations", "[1]", "a list of 2");
        for (const std::string& twice : {std::string("other: {name: 1, location: -1}\n"), std::string("label: {x: 1, colour: 1, outline: 2}\n")})
        {
            Refused(ErrorOf([&] { parse_map(YAML::Load(ISLAND_MAP + twice)); }), "twice", twice + "twice");
        }

        const YAML::Node lithograph = YAML::Load(LITHOGRAPH);
        CheckStrict(lithograph, With(ParseLithographRules), {}, {});
        CHECK(ParseLithographRules(lithograph, "").palettes == (std::vector<PaletteLoad>{{"Pair", 4}}));

        const YAML::Node startup = YAML::Load(STARTUP);
        const Parse parse_startup = With(ParseStartupRules);
        Accepted(ErrorOf([&] { parse_startup(startup); }), "the start-up");
        CheckStrict(startup, parse_startup, {}, {});
        CheckRanges(startup, parse_startup, {
            {"sega.wait title.hold title.start_wait title.music.#0 title.music.#1 handover.stop title.effects.flash.targets.#0 "
             "title.effects.ramp.stagger_mask title.effects.ramp.steps.#1 title.effects.text_fade.after title.effects.blue.after", 0, 0xFFFF},
            {"climax.wait", 0, 0xFFFFFFFF},
            {"sega.buttons climax.buttons title.start_buttons title.effects.text_fade.mask title.effects.yellow.done", 0, 0xFF},
            {"title.entry_d6 title.step.mask", 0, 0x7F},
            {"title.step.channel", 1, 8},
            {"title.effects.ramp.stagger title.effects.blue.lag", 0, 0x7FFFFFFF},
            {"title.effects.blue.divisor", 1, 0xFFFF},
            // Each stays in its line
            {"title.effects.text_fade.colours", 0, 15},
            {"title.effects.logo_fade.colours title.effects.yellow.colours", 0, 14},
            {"title.effects.flash.colours", 0, 13},
            {"title.effects.blue.colours", 0, 12},
            {"title.effects.ramp.colours", 0, 9},
        });
        // Anywhere in the title's two lines
        YAML::Node one_colour = YAML::Clone(startup);
        std::string firsts;
        for (const char* effect : {"text_fade", "logo_fade", "flash", "ramp", "yellow", "blue"})
        {
            one_colour["title"]["effects"][effect]["colours"] = 0;
            firsts += std::string("title.effects.") + effect + (effect == std::string("flash") ? ".first.#0 title.effects.flash.first.#1 " : ".first ");
        }
        CheckRanges(one_colour, parse_startup, {{firsts.c_str(), 0, 31}});
        const StartupRules s = ParseStartupRules(startup, "the file");
        CHECK(s.sega == (StartupRules::Logo{{{"Pair", 0}}, 240, 0xF0}) && s.climax == (StartupRules::Logo{{{"Map", 0}}, 179, 0xFF}));
        const StartupRules::Title& t = s.title;
        using Effect = StartupRules::Title::Effect;
        CHECK_EQ(t.entry_d6, 19);
        CHECK(t.final_palette == "Map" && t.highlight_palette == "Map2" && t.yellow_palette == "Yellow" && t.blue_palette == "Blue");
        CHECK(t.music == (std::array<uint16_t, 2>{1, 16}) && t.flash_targets == (std::array<uint16_t, 2>{0x0E00, 0x00EE}));
        CHECK(t.text_fade == (Effect{310, 7, 15, 48, 16}) && t.logo_fade == (Effect{300, 3, 14, 45, 1}) && t.flash == (Effect{280, 1, 13, 90, 0}));
        CHECK(t.ramp == (Effect{220, 0, 9, 8, 22}) && t.yellow == (Effect{130, 6, 2, 15, 17}) && t.blue == (Effect{2, 0, 12, 10, 3}));
        CHECK(t.flash_firsts == (std::array<int, 2>{2, 17}));
        CHECK(t.ramp_stagger == 4 && t.ramp_stagger_mask == 0xFFFC && t.ramp_steps == (std::array<uint16_t, 2>{0x22, 0x44}));
        CHECK(t.blue_lag == 6 && t.blue_divisor == 5 && t.step_channel == 2 && t.step_mask == 14);
        CHECK(t.hold == 60 && t.start_wait == 3599 && t.start_buttons == 254 && s.handover_stop == 0xFD);

        const YAML::Node fades = YAML::Load(FADES);
        const Parse parse_fades = With(ParseFadeRules);
        CheckStrict(fades, parse_fades, {}, {});
        CheckRanges(fades, parse_fades, {{"darkness.steps black.wait brightness.start brightness.step", 0, 0xFFFF}, {"darkness.colours black.colours", 0, 63}});
        const FadeRules f = ParseFadeRules(fades, "the file");
        CHECK(f.darkness == (FadeRules::Fade{6, 2, 57}) && f.black == (FadeRules::Fade{5, 1, 63}) && f.brightness_start == 512 && f.brightness_step == 256);

        const YAML::Node layout = YAML::Load(LAYOUT);
        // What is wrong with a screen is its own error
        const Parse parse_layout = [](const YAML::Node& node)
        {
            const Layout parsed = ParseLayout(node, "the file");
            for (const std::string& error : {parsed.islandmap_error, parsed.lithograph_error, parsed.startup_error})
            {
                if (!error.empty())
                {
                    throw std::runtime_error(error);
                }
            }
        };
        CheckStrict(layout, parse_layout, {}, {"overlays"});
        CheckRanges(layout, parse_layout, {{"islandmap.frame.#0 title.frame.#1", 1, 32768},
                                           {"islandmap.pictures.#0.at.#0 islandmap.overlays.#0.at.#1 title.after.#0.at.#1", -32768, 32768}});
        const Layout l = ParseLayout(layout, "the file");
        CHECK(l.islandmap.pictures == (Layout::Items{{"Map", {0, 24}}}) && l.islandmap.overlays == (Layout::Items{{"Over", {-5, 3}}, {"Map", {1, 2}}}));
        CHECK(l.islandmap.dots == "Dots" && l.islandmap.friday == "Friday" && l.islandmap.frame_width == 320 && l.islandmap.frame_height == 224);
        CHECK(l.lithograph == (Layout::Screen{640, 448, {{"Stone", {120, 40}}}, {}}) && l.sega == (Layout::Screen{320, 200, {}, {}}));
        CHECK(l.climax == (Layout::Screen{300, 224, {{"Map", {64, 64}}}, {}}));
        CHECK(l.title.pictures == (Layout::Items{{"Map", {16, 8}}}) && l.title.after == (Layout::Items{{"Map", {0, 0}}, {"Over", {9, 9}}}) && l.title.overlays.empty());
        Refused(ErrorOf([&] { parse_layout(YAML::Load("[1]")); }), "must be a map", "a layout that is a list");

        const YAML::Node sine = YAML::Load(SineText());
        const Parse parse_sine = With(ParseSineTable);
        CheckRanges(sine, parse_sine, {{"values.#0 values.#255", -32768, 32767}});
        const SineTable table = ParseSineTable(sine, "the file");
        CHECK(table.Sine(0) == -300 && table.Sine(255) == 465 && table.Sine(257) == -297 && table.Sine(-1) == 465);
        for (const char* values : {"values: [1, 2]", "values: 3", "{}"})
        {
            Refused(ErrorOf([&] { parse_sine(YAML::Load(values)); }), "values", values);
        }
    }

    // ---- Pictures

    Png Indexed(int width, int height, std::vector<uint8_t> values, std::size_t colours = 256)
    {
        Png png;
        png.width = width;
        png.height = height;
        png.rows = std::move(values);
        for (std::size_t i = 0; i < colours; ++i)
        {
            png.palette.push_back(static_cast<uint32_t>(i * 0x010203));
        }
        return png;
    }

    const std::string SLOTS = "colours: slots\nfade_with: 3\npixel_scale: 1\norigin: [0, 0]\n";

    Picture ReadAs(const std::string& yaml, const std::string& png)
    {
        MemoryFiles files;
        files.files["graphics/pictures/P.yaml"] = yaml;
        files.files["graphics/pictures/P.png"] = png;
        return ScreenFiles::ReadPicture(files, "P");
    }
    std::string PictureError(const std::string& yaml, const std::string& png)
    {
        return ErrorOf([&] { ReadAs(yaml, png); });
    }

    void TestPictures()
    {
        // Slots, own colours with the PNG's alpha, and the transparent value as 255
        Png png = Indexed(4, 2, {0, 63, 64, 65, 254, 7, 1, 7});
        png.trns.assign(66, 0xFF);
        png.trns[65] = 0x40;
        Picture p = ReadAs(SLOTS + "transparent: 7\n", png.Make());
        CHECK(p.colours == ImageColours::SLOTS && p.width == 4 && p.height == 2 && p.fade_with == 3);
        CHECK(p.slots == (std::vector<uint8_t>{0, 63, 64, 65, 254, 255, 1, 255}) && p.rgba.empty());
        CHECK_EQ(p.own.rgba[64], 0x4080C0FFu);
        CHECK_EQ(p.own.rgba[65], 0x4182C340u);
        CHECK_EQ(p.own.rgba[254], 0xFFFEFAFFu);
        CHECK(!p.own.Has(63) && p.own.Has(64) && p.own.Has(254));
        CHECK(!p.IsSheet() && p.GetFrame(0) == (Picture::Rect{0, 0, 4, 2}));
        // No transparent value: slot 0 is a slot
        p = ReadAs(SLOTS, Indexed(2, 1, {0, 7}).Make());
        CHECK(p.slots == (std::vector<uint8_t>{0, 7}));
        // 255 the transparent value, or an own colour
        p = ReadAs(SLOTS + "transparent: 255\n", Indexed(2, 1, {255, 7}).Make());
        CHECK(p.slots == (std::vector<uint8_t>{255, 7}));
        p = ReadAs(SLOTS + "transparent: 100\n", Indexed(2, 1, {100, 7}, 80).Make());
        CHECK(p.slots == (std::vector<uint8_t>{255, 7}));
        Refused(PictureError(SLOTS, Indexed(2, 1, {255, 7}).Make()), "pixel of 255", "255 with no transparent value");
        Refused(PictureError(SLOTS + "transparent: 0\n", Indexed(2, 1, {255, 0}).Make()), "pixel of 255", "255 with another transparent value");
        Refused(PictureError(SLOTS, Indexed(2, 1, {80, 0}, 80).Make()), "pixel of 80, a colour its palette doesn't have", "an own colour with none");
        // Few bits a pixel
        Png small = Indexed(4, 1, {0x1B}, 4);
        small.bit_depth = 2;
        CHECK(ReadAs(SLOTS, small.Make()).slots == (std::vector<uint8_t>{0, 1, 2, 3}));
        // Past any of the game's sizes
        p = ReadAs(SLOTS, Indexed(5000, 3, std::vector<uint8_t>(15000, 9)).Make());
        CHECK(p.width == 5000 && p.height == 3 && p.slots.size() == 15000 && p.slots.back() == 9);

        // True colour, with alpha and without
        Png rgb;
        rgb.width = 2;
        rgb.height = 1;
        rgb.colour_type = 2;
        rgb.rows = {1, 2, 3, 250, 251, 252};
        const std::string RGB = "colours: rgb\nfade_with: 40\npixel_scale: 1\norigin: [-3, 9]\n";
        p = ReadAs(RGB, rgb.Make());
        CHECK(p.colours == ImageColours::RGB && p.rgba == (std::vector<uint32_t>{0x010203FF, 0xFAFBFCFF}) && p.slots.empty());
        CHECK(p.fade_with == 40 && p.origin_x == -3 && p.origin_y == 9);
        Png rgba = rgb;
        rgba.colour_type = 6;
        rgba.rows = {1, 2, 3, 0, 250, 251, 252, 128};
        CHECK(ReadAs(RGB, rgba.Make()).rgba == (std::vector<uint32_t>{0x01020300, 0xFAFBFC80}));
        Refused(PictureError(RGB + "transparent: 0\n", rgb.Make()), "transparent", "an rgb picture with a transparent value");
        Refused(PictureError(RGB, Indexed(2, 1, {1, 2}).Make()), "must be RGB or RGBA", "an indexed rgb picture");
        Refused(PictureError(SLOTS, rgb.Make()), "P.png", "a true-colour picture of slots");
        Png deep = rgb;
        deep.bit_depth = 16;
        deep.rows = {1, 0, 2, 0, 3, 0, 250, 0, 251, 0, 252, 0};
        const std::string deep_error = PictureError(RGB, deep.Make());
        CHECK_MSG(deep_error.empty(), "a picture of 16 bits a channel: " + deep_error);
        CHECK(!deep_error.empty() || ReadAs(RGB, deep.Make()).rgba == (std::vector<uint32_t>{0x010203FF, 0xFAFBFCFF}));

        // Twice the detail, and sheets: cells in game pixels, across then down
        const auto with = [](const std::string& more, const std::string& scale)
        { return "colours: slots\nfade_with: 3\norigin: [1, 2]\npixel_scale: " + scale + "\n" + more; };
        const std::string sheet = Indexed(12, 8, std::vector<uint8_t>(96, 1)).Make();
        p = ReadAs(with("cell_width: 2\ncell_height: 2\nframe_count: 5\n", "2"), sheet);
        CHECK(p.IsSheet() && p.pixel_scale == 2 && p.cell_width == 2 && p.cell_height == 2 && p.frame_count == 5 && p.origin_y == 2);
        CHECK(p.GetFrame(0) == (Picture::Rect{0, 0, 4, 4}) && p.GetFrame(2) == (Picture::Rect{8, 0, 4, 4}) && p.GetFrame(4) == (Picture::Rect{4, 4, 4, 4}));
        Accepted(PictureError(with("cell_width: 2\ncell_height: 2\nframe_count: 6\n", "2"), sheet), "as many frames as cells");
        Refused(PictureError(with("cell_width: 2\ncell_height: 2\nframe_count: 7\n", "2"), sheet), "from 1 to 6", "more frames than cells");
        Refused(PictureError(with("cell_width: 4\ncell_height: 2\nframe_count: 1\n", "2"), sheet), "don't divide into frames", "cells that don't divide the width");
        Refused(PictureError(with("cell_width: 2\ncell_height: 3\nframe_count: 1\n", "2"), sheet), "don't divide into frames", "cells that don't divide the height");
        Refused(PictureError(with("", "3"), sheet), "pixel_scale", "a pixel_scale that doesn't divide the height");
        Refused(PictureError(with("", "8"), sheet), "pixel_scale", "a pixel_scale that doesn't divide the width");
        for (const char* key : {"cell_width", "cell_height", "frame_count"})
        {
            std::string keys;
            for (const char* other : {"cell_width", "cell_height", "frame_count"})
            {
                keys += other == std::string(key) ? "" : std::string(other) + ": 1\n";
            }
            Refused(PictureError(with(keys, "1"), sheet), std::string("lacks ") + key, std::string("a sheet without ") + key);
        }

        // Its YAML
        for (const char* key : {"colours", "fade_with", "pixel_scale", "origin"})
        {
            YAML::Node yaml = YAML::Load(SLOTS);
            yaml.remove(std::string(key));
            Refused(PictureError(YAML::Dump(yaml), sheet), std::string("lacks ") + key, std::string("a picture without ") + key);
        }
        for (const char* line : {"colours: slot\n", "fade_with: 64\n", "pixel_scale: 0\n", "origin: [1]\n"})
        {
            YAML::Node yaml = YAML::Load(SLOTS);
            const YAML::Node change = YAML::Load(line);
            yaml[change.begin()->first.Scalar()] = change.begin()->second;
            Refused(PictureError(YAML::Dump(yaml), sheet), change.begin()->first.Scalar(), line);
        }
        Refused(PictureError(SLOTS + "transparent: 256\n", sheet), "transparent", "a transparent value past a byte");
        Refused(PictureError(SLOTS + "frames: 2\n", sheet), "frames", "an unknown key");
        Refused(PictureError(SLOTS + "colours: rgb\n", sheet), "colours twice", "a key twice");
        Refused(PictureError(SLOTS, "no PNG"), "P.png", "what isn't a PNG");
        MemoryFiles none;
        Refused(ErrorOf([&] { ScreenFiles::ReadPicture(none, "P"); }), "graphics/pictures/P.yaml", "a picture that isn't there");
        none.files["graphics/pictures/P.yaml"] = SLOTS;
        Refused(ErrorOf([&] { ScreenFiles::ReadPicture(none, "P"); }), "graphics/pictures/P.png", "a picture with no PNG");
        Refused(ErrorOf([&] { ScreenFiles::ReadPicture(none, "../P"); }), "../P", "a picture outside its folder");
    }

    void TestDecodePng()
    {
        const auto decode = [](const Png& png)
        {
            const std::string bytes = png.Make();
            return DecodePng(std::vector<uint8_t>(bytes.begin(), bytes.end()), "a.png");
        };
        Png png = Indexed(2, 1, {1, 2});
        png.trns = {0xFF, 0x20};
        RgbaPng out = decode(png);
        CHECK(out.width == 2 && out.height == 1 && out.colour_type == 3 && out.bit_depth == 8);
        CHECK(out.pixels == (std::vector<uint32_t>{0x01020320, 0x020406FF}));
        Png grey;
        grey.width = 2;
        grey.height = 1;
        grey.colour_type = 4;
        grey.bit_depth = 16;
        grey.rows = {0x12, 0x34, 0x80, 0x00, 0xFF, 0xFF, 0x00, 0x00};
        out = decode(grey);
        CHECK(out.pixels == (std::vector<uint32_t>{0x12121280, 0xFFFFFF00}) && out.colour_type == 4 && out.bit_depth == 16);
        Refused(ErrorOf([] { DecodePng({1, 2, 3}, "a.png"); }), "a.png", "what isn't a PNG");
    }

    // ---- A source's screens

    std::string Palette(int first, int count, int step)
    {
        std::string slots, colours;
        for (int i = 0; i < count; ++i)
        {
            char text[16];
            std::snprintf(text, sizeof(text), "\"#%02X0000\"", (i * step & 7) * 0x24);
            slots += (i ? ", " : "") + std::to_string(first + i);
            colours += (i ? ", " : "") + std::string(text);
        }
        return "slots: [" + slots + "]\ncolours: [" + colours + "]\n";
    }

    MemoryFiles Source()
    {
        MemoryFiles source;
        auto& files = source.files;
        files["screens/islandmap.yaml"] = ISLAND_MAP;
        files["screens/lithograph.yaml"] = LITHOGRAPH;
        files["screens/startup.yaml"] = STARTUP;
        files["screens/fades.yaml"] = FADES;
        files["screens/layout.yaml"] = LAYOUT;
        files["graphics/palettes/Map.yaml"] = Palette(0, 16, 1);
        files["graphics/palettes/Map2.yaml"] = Palette(0, 16, 3);
        files["graphics/palettes/Pair.yaml"] = "slots: [3, 1]\ncolours: [\"#24486C\", \"#FC0024\"]\n";
        files["graphics/palettes/Yellow.yaml"] = Palette(1, 3, 1);
        files["graphics/palettes/Blue.yaml"] = "steps: [[\"#000024\"], [\"#0000FC\"]]\n";
        const auto picture = [&](const std::string& name, const std::string& yaml, const Png& png)
        {
            files["graphics/pictures/" + name + ".yaml"] = yaml;
            files["graphics/pictures/" + name + ".png"] = png.Make();
        };
        picture("Map", SLOTS + "transparent: 200\n", Indexed(2, 2, {0, 15, 200, 64}));
        picture("Stone", SLOTS, Indexed(2, 1, {5, 7}));
        Png over;
        over.width = over.height = 1;
        over.colour_type = 6;
        over.rows = {9, 8, 7, 6};
        picture("Over", "colours: rgb\nfade_with: 0\npixel_scale: 1\norigin: [0, 0]\n", over);
        picture("Dots", SLOTS + "cell_width: 1\ncell_height: 1\nframe_count: 3\n", Indexed(3, 1, {1, 21, 23}));
        picture("Friday", SLOTS + "cell_width: 1\ncell_height: 1\nframe_count: 2\n", Indexed(2, 1, {1, 2}));
        return source;
    }

    ScreenData ReadScreens(const MemoryFiles& files)
    {
        SineTable sine;
        sine.values[1] = 77;
        return ScreenFiles::Read(files, sine, "");
    }

    void TestSource()
    {
        const MemoryFiles source = Source();
        const ScreenData data = ReadScreens(source);
        Accepted(data.islandmap_error + data.lithograph_error + data.startup_error + data.layout_error + data.fades_error, "the source");
        CHECK(data.islandmap && data.lithograph && data.startup && data.layout && data.fades);
        if (!data.islandmap || !data.lithograph || !data.startup)
        {
            return;
        }
        // Each palette's slots from where it is loaded; the colours the game's own words
        CHECK_EQ(data.islandmap->colours.size(), 18u);
        CHECK(data.islandmap->colours[2] == (SlotColour{2, 0x0004}));
        CHECK(data.islandmap->colours[16] == (SlotColour{23, 0x0642}) && data.islandmap->colours[17] == (SlotColour{21, 0x020E}));
        CHECK(data.lithograph->colours == (std::vector<SlotColour>{{7, 0x0642}, {5, 0x020E}}));
        CHECK(data.startup->sega_colours == (std::vector<SlotColour>{{3, 0x0642}, {1, 0x020E}}) && data.startup->climax_colours.size() == 16);
        CHECK(data.startup->final_colours[9] == 0x0002 && data.startup->highlight_colours[1] == 0x0006);
        CHECK(data.startup->yellow_colours == (std::vector<uint16_t>{0, 2, 4}) && data.startup->blue_steps == (std::vector<uint16_t>{0x0200, 0x0E00}));
        CHECK_EQ(data.islandmap->sine.Sine(1), 77);
        // The pictures the layout names, each once, the overlays' too
        CHECK_EQ(data.pictures.size(), 5u);
        CHECK(data.pictures.at("Over").rgba == (std::vector<uint32_t>{0x09080706}) && data.pictures.at("Dots").frame_count == 3);
        CHECK(data.pictures.at("Map").slots == (std::vector<uint8_t>{0, 15, 255, 64}));

        // What a change turns off: of the island map, the lithograph and the start-up, those in off
        const auto check = [&](const std::string& what, const std::map<std::string, std::optional<std::string>>& changes, const std::string& off,
                               const std::string& part)
        {
            MemoryFiles changed = source;
            for (const auto& [path, text] : changes)
            {
                if (text)
                {
                    changed.files[path] = *text;
                }
                else
                {
                    changed.files.erase(path);
                }
            }
            const ScreenData screens = ReadScreens(changed);
            const auto one = [&](bool has, const std::string& error, const char* letter)
            {
                CHECK_MSG(has == error.empty(), what + ": " + letter + (has ? " on with an error" : " off without one"));
                if (off.find(letter) != std::string::npos)
                {
                    Refused(error, part, what + ": " + letter);
                }
                else
                {
                    Accepted(error, what + ": " + letter);
                }
            };
            one(screens.islandmap.has_value(), screens.islandmap_error, "M");
            one(screens.lithograph.has_value(), screens.lithograph_error, "L");
            one(screens.startup.has_value(), screens.startup_error, "S");
            CHECK_MSG(screens.layout.has_value() == screens.layout_error.empty() && screens.fades.has_value() == screens.fades_error.empty(), what);
        };
        const auto layout = [&](const std::string& path, const std::string& value)
        {
            const YAML::Node root = YAML::Load(LAYOUT);
            At(root, Split(path)) = YAML::Load(value);
            return std::map<std::string, std::optional<std::string>>{{"screens/layout.yaml", YAML::Dump(root)}};
        };
        check("nothing", {}, "", "");
        for (const auto& [file, off] : std::map<std::string, std::string>{{"islandmap", "M"}, {"lithograph", "L"}, {"startup", "S"}, {"fades", "MLS"}, {"layout", "MLS"}})
        {
            const std::string path = "screens/" + file + ".yaml";
            check("no " + file, {{path, std::nullopt}}, off, path);
            check("a broken " + file, {{path, "{"}}, off, path);
            check("an empty " + file, {{path, "{}"}}, off, path);
        }
        // One screen's entry in the layout is that screen's only
        for (const auto& [entry, off] : std::map<std::string, std::string>{{"islandmap", "M"}, {"lithograph", "L"}, {"sega", "S"}, {"climax", "S"}, {"title", "S"}})
        {
            YAML::Node root = YAML::Load(LAYOUT);
            root.remove(entry);
            check("a layout without " + entry, {{"screens/layout.yaml", YAML::Dump(root)}}, off, "screens/layout.yaml in the test's lacks " + entry);
            check("a layout with a wrong " + entry, layout(entry + ".frame", "[320]"), off, entry + ".frame must be a list of 2");
        }
        check("a layout with a wrong picture after the title's others", layout("title.after.#1.at", "here"), "S", "title.after[1].at");
        check("a layout with an unknown screen", layout("credits", "{}"), "MLS", "unknown key credits");
        check("a layout with a screen twice", {{"screens/layout.yaml", LAYOUT + std::string("climax: {frame: [1, 1], pictures: []}\n")}}, "MLS", "climax twice");
        for (const auto& [file, off] : std::map<std::string, std::string>{{"palettes/Yellow.yaml", "S"}, {"palettes/Blue.yaml", "S"}, {"palettes/Map2.yaml", "S"},
                                                                         {"palettes/Map.yaml", "MS"}, {"palettes/Pair.yaml", "MLS"}, {"pictures/Map.png", "MS"},
                                                                         {"pictures/Map.yaml", "MS"}, {"pictures/Stone.png", "L"}, {"pictures/Over.png", "MS"},
                                                                         {"pictures/Dots.yaml", "M"}, {"pictures/Friday.png", "M"}})
        {
            check("no " + file, {{"graphics/" + file, std::nullopt}}, off, "graphics/" + file);
        }
        const std::string no_sine_why = "no sine";
        const ScreenData no_sine = ScreenFiles::Read(source, std::nullopt, no_sine_why);
        CHECK(!no_sine.islandmap && no_sine.islandmap_error == no_sine_why && no_sine.lithograph && no_sine.startup);

        // What whoever makes the archive is told: each screen that is off, but those it was made without
        CHECK(ScreenFiles::RefusedWarnings(data, {}).empty());
        {
            MemoryFiles broken = source;
            broken.files["screens/lithograph.yaml"] = "{}";
            broken.files["graphics/pictures/Friday.png"] = {};
            const auto warnings = ScreenFiles::RefusedWarnings(ReadScreens(broken), {});
            CHECK_EQ(warnings.size(), 2u);
            if (warnings.size() == 2)
            {
                Refused(warnings[0], "the island map, but the engine can't use it: graphics/pictures/Friday.png", "the island map's warning");
                Refused(warnings[1], "the lithograph, but the engine can't use it: screens/lithograph.yaml", "the lithograph's warning");
            }
            const auto one = ScreenFiles::RefusedWarnings(ReadScreens(broken), {{"lithograph", "why"}});
            CHECK(one.size() == 1 && one[0].find("the island map") != std::string::npos);
        }

        // C60: a slot only its screen gives
        const auto picture = [](const std::string& name, const Png& png)
        { return std::map<std::string, std::optional<std::string>>{{"graphics/pictures/" + name + ".png", png.Make()}}; };
        check("the map with slot 16", picture("Map", Indexed(2, 2, {0, 15, 200, 16})), "MS", "Map in the test's uses slot 16");
        check("the lithograph with slot 6", picture("Stone", Indexed(2, 1, {5, 6})), "L", "uses slot 6");
        check("the lithograph with an own colour", picture("Stone", Indexed(2, 1, {5, 90})), "", "");
        check("the dots with slot 22", picture("Dots", Indexed(3, 1, {1, 21, 22})), "M", "uses slot 22");
        check("Friday with slot 40", picture("Friday", Indexed(2, 1, {1, 40})), "M", "uses slot 40");
        check("a Sega logo with slot 2 of 1 and 3", layout("sega.pictures", "[{name: Friday, at: [0, 0]}]"), "S", "uses slot 2");
        check("a Sega overlay likewise", layout("sega.overlays", "[{name: Friday, at: [0, 0]}]"), "S", "uses slot 2");
        check("a lithograph's overlay likewise", layout("lithograph.overlays", "[{name: Friday, at: [0, 0]}]"), "L", "uses slot 1");
        check("a map's overlay likewise", layout("islandmap.overlays", "[{name: Title, at: [0, 0]}]"), "M", "Title");
        // The title's program writes its two lines
        auto title = layout("title.after", "[{name: Lines, at: [0, 0]}]");
        title["graphics/pictures/Lines.yaml"] = SLOTS;
        title["graphics/pictures/Lines.png"] = Indexed(2, 1, {16, 31}).Make();
        check("the title with slot 31", title, "", "");
        title["graphics/pictures/Lines.png"] = Indexed(2, 1, {16, 32}).Make();
        check("the title with slot 32", title, "S", "uses slot 32");
        const auto label = [](const char* path)
        {
            const YAML::Node root = YAML::Load(ISLAND_MAP);
            At(root, Split(path)) = 40;
            return std::map<std::string, std::optional<std::string>>{{"screens/islandmap.yaml", YAML::Dump(root)}};
        };
        check("a label in slot 40", label("label.colour"), "M", "label.colour uses slot 40");
        check("an outline in slot 40", label("label.outline"), "M", "label.outline uses slot 40");

        // The sheets
        check("a dot the sheet lacks", {{"graphics/pictures/Dots.yaml", SLOTS + "cell_width: 1\ncell_height: 1\nframe_count: 2\n"}}, "M", "at least 3 frames");
        check("dots that are no sheet", {{"graphics/pictures/Dots.yaml", SLOTS}}, "M", "a sheet");
        check("one Friday", {{"graphics/pictures/Friday.yaml", SLOTS + "cell_width: 1\ncell_height: 1\nframe_count: 1\n"}}, "M", "at least 2 frames");

        // Palettes
        check("slots the yellow sweep doesn't write", {{"graphics/palettes/Yellow.yaml", Palette(2, 3, 1)}}, "S", "its slots must be 1 to 3");
        check("slots in another order", {{"graphics/palettes/Yellow.yaml", "slots: [3, 1, 2]\ncolours: [\"#FC0000\", \"#240000\", \"#480000\"]\n"}}, "", "");
        MemoryFiles shuffled = source;
        shuffled.files["graphics/palettes/Yellow.yaml"] = "slots: [3, 1, 2]\ncolours: [\"#FC0000\", \"#240000\", \"#480000\"]\n";
        const ScreenData in_turn = ReadScreens(shuffled);
        CHECK(in_turn.startup && in_turn.startup->yellow_colours == (std::vector<uint16_t>{2, 4, 14}));
        YAML::Node moved = YAML::Load(STARTUP);
        moved["title"]["effects"]["yellow"]["first"] = 21;
        check("a yellow sweep from slot 5 of its line", {{"screens/startup.yaml", YAML::Dump(moved)}}, "S", "its slots must be 5 to 7");
        check("more than it writes", {{"graphics/palettes/Yellow.yaml", Palette(1, 4, 1)}}, "S", "its slots must be 1 to 3");
        check("a title palette short of a line", {{"graphics/palettes/Map2.yaml", Palette(0, 15, 1)}}, "S", "its slots must be 0 to 15");
        check("a slot past a line", {{"graphics/palettes/Map2.yaml", Palette(1, 16, 1)}}, "S", "slots[15]");
        check("a slot twice", {{"graphics/palettes/Pair.yaml", "slots: [3, 3]\ncolours: [\"#24486C\", \"#FC0024\"]\n"}}, "MLS", "twice");
        check("a slot too few", {{"graphics/palettes/Pair.yaml", "slots: [3]\ncolours: [\"#24486C\", \"#FC0024\"]\n"}}, "MLS", "a list of 2");
        check("no colour", {{"graphics/palettes/Pair.yaml", "slots: [3, 1]\ncolours: [red, \"#FC0024\"]\n"}}, "MLS", "#RRGGBB");
        check("a palette with no slots from its first", {{"graphics/palettes/Map2.yaml", Palette(0, 16, 3).substr(Palette(0, 16, 3).find("colours"))}}, "", "");
        check("a palette past the last slot", {{"screens/lithograph.yaml", "palettes: [{name: Pair, at: 61}]"}}, "L", "goes past the last");
        check("no step", {{"graphics/palettes/Blue.yaml", "steps: []"}}, "S", "at least 1");
        check("a step of two", {{"graphics/palettes/Blue.yaml", "steps: [[\"#000000\", \"#000000\"]]"}}, "S", "a list of 1");
        std::string steps = "steps:\n";
        for (int i = 0; i < 256; ++i)
        {
            steps += "  - [\"#000000\"]\n";
        }
        check("256 steps", {{"graphics/palettes/Blue.yaml", steps}}, "", "");
        check("257 steps", {{"graphics/palettes/Blue.yaml", steps + "  - [\"#000000\"]\n"}}, "S", "more than 256");
    }
}

int main()
{
    TestRules();
    TestPictures();
    TestDecodePng();
    TestSource();
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed ? 1 : 0;
}
