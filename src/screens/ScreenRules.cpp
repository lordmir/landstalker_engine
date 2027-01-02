#include "screens/ScreenRules.h"

#include "StrictYaml.h"

#include <algorithm>
#include <set>
#include <utility>

using strict_yaml::Map;
using strict_yaml::Refuse;
using strict_yaml::Value;

namespace screens
{
namespace
{
    // What the operands hold (liblandstalker's ScreenRulesShapes.h)
    constexpr int64_t BYTE = 0xFF;
    constexpr int64_t WORD = 0xFFFF;
    constexpr int64_t LONG = 0xFFFFFFFF;
    constexpr int64_t SIGNED_LONG = 0x7FFFFFFF;
    constexpr int64_t MOVEQ = 0x7F;       // A count or limit in a moveq, whose constant is signed
    constexpr int64_t QUICK_LEAST = 1, QUICK_MOST = 8; // addq, subq and the shifts
    constexpr int64_t BYTE_BITS = 7;      // btst of a byte in memory
    constexpr int64_t LAST_ROOM = 0x7FFF; // A room is a positive word: the table ends at a negative one
    // The geometry's and the layout's numbers
    constexpr int64_t FURTHEST = 32768;
    constexpr int64_t LAST_SLOT = PALETTE_SLOTS - 1;

    // [x, y]
    Point Position(const Value& value)
    {
        const auto list = value.List(2);
        return {list[0].Int(-FURTHEST, FURTHEST), list[1].Int(-FURTHEST, FURTHEST)};
    }
    std::vector<Point> Positions(const Value& value, std::size_t least)
    {
        std::vector<Point> points;
        for (const auto& position : value.ListOfAtLeast(least))
        {
            points.push_back(Position(position));
        }
        return points;
    }
    uint16_t Word(const Value& value) { return static_cast<uint16_t>(value.Number(0, WORD)); }

    std::vector<PaletteLoad> Palettes(const Value& value)
    {
        std::vector<PaletteLoad> palettes;
        for (const auto& item : value.ListOfAtLeast(1))
        {
            const Map palette(item, {"name", "at"});
            palettes.push_back({palette["name"].Name(), palette["at"].Int(0, LAST_SLOT)});
        }
        return palettes;
    }

    Layout::Items Items(const Value& value)
    {
        Layout::Items items;
        for (const auto& entry : value.ListOfAtLeast(0))
        {
            const Map item(entry, {"name", "at"});
            items.push_back({item["name"].Name(), Position(item["at"])});
        }
        return items;
    }

    void ReadScreen(const Map& map, const std::string& pictures, Layout::Screen& screen)
    {
        const auto frame = map["frame"].List(2);
        screen.frame_width = frame[0].Int(1, FURTHEST);
        screen.frame_height = frame[1].Int(1, FURTHEST);
        screen.pictures = Items(map[pictures]);
        if (map.Has("overlays"))
        {
            screen.overlays = Items(map["overlays"]);
        }
    }
}

const IslandMapRules::Location& IslandMapRules::Find(int original_room) const
{
    const auto found = std::find_if(locations.begin(), locations.end(), [&](const Location& l) { return l.room == original_room; });
    return found == locations.end() ? other : *found;
}

IslandMapRules ParseIslandMapRules(const YAML::Node& root, const std::string& where)
{
    const Map map(Value::File(root, where), {"locations", "other", "friday_coords", "label_coords", "before_coords", "loading", "modes", "palettes", "palette",
                                  "route", "flight", "label"});
    IslandMapRules r;
    r.friday_coords = Positions(map["friday_coords"], 0);
    r.label_coords = Positions(map["label_coords"], 0);
    if (r.label_coords.size() != r.friday_coords.size())
    {
        Refuse(map["label_coords"].Where() + " must have as many positions as friday_coords: " + std::to_string(r.friday_coords.size()));
    }
    const int64_t last = static_cast<int64_t>(r.friday_coords.size()) - 1;
    std::set<int> rooms;
    for (const auto& value : map["locations"].ListOfAtLeast(0))
    {
        const Map entry(value, {"room", "name", "location"});
        const IslandMapRules::Location location{entry["room"].Int(0, LAST_ROOM), entry["name"].Int(0, WORD), entry["location"].Int(-1, last)};
        if (!rooms.insert(location.room).second)
        {
            Refuse(value.Where() + ": room " + std::to_string(location.room) + " is there twice");
        }
        r.locations.push_back(location);
    }
    const Map other(map["other"], {"name", "location"});
    r.other.name = other["name"].Int(0, WORD);
    r.other.location = other["location"].Int(-1, last);
    r.before_coords = Position(map["before_coords"]);

    const Map loading(map["loading"], {"locations", "other"});
    for (const auto& frames : loading["locations"].List(r.friday_coords.size()))
    {
        r.loading.locations.push_back(frames.Int(0, WORD));
    }
    r.loading.other = loading["other"].Int(0, WORD);

    const auto modes = map["modes"].List(r.modes.size());
    for (std::size_t i = 0; i < modes.size(); ++i)
    {
        r.modes[i] = static_cast<IslandMapRules::Mode>(modes[i].OneOf({"route", "route_rest", "still", "flight"}));
    }
    r.palettes = Palettes(map["palettes"]);
    const Map palette(map["palette"], {"black_longs", "fade_colours"});
    r.black_longs = palette["black_longs"].Int(0, PALETTE_SLOTS / 2 - 1);
    r.fade_colours = palette["fade_colours"].Int(0, LAST_SLOT);

    const Map route(map["route"], {"dot_offset", "frames", "waypoints", "stop_waypoint", "preplant"});
    r.route.dot_offset = Position(route["dot_offset"]);
    for (const auto& value : route["frames"].ListOfAtLeast(1))
    {
        const auto frame = value.List(2);
        r.route.frames.push_back({frame[0].Int(0, FURTHEST), frame[1].Int(0, BYTE)});
    }
    r.route.waypoints = Positions(route["waypoints"], 1);
    r.route.stop_waypoint = route["stop_waypoint"].Int(0, WORD);
    r.route.preplant = route["preplant"].Int(0, WORD);

    const Map flight(map["flight"], {"counter", "radius", "angle_range", "exit_step", "thresholds", "floor", "slows", "fade",
                                     "angle_shift", "wing_bit", "blink", "cos_offset"});
    r.flight.counter = flight["counter"].Int(0, WORD);
    r.flight.radius = flight["radius"].Int(0, WORD);
    r.flight.angle_range = flight["angle_range"].Int(0, WORD);
    r.flight.exit_step = flight["exit_step"].Int(QUICK_LEAST, QUICK_MOST);
    const auto thresholds = flight["thresholds"].List(2);
    const auto slows = flight["slows"].List(2);
    for (std::size_t i = 0; i < 2; ++i)
    {
        r.flight.thresholds[i] = thresholds[i].Int(0, WORD);
        r.flight.slows[i] = slows[i].Int(QUICK_LEAST, QUICK_MOST);
    }
    r.flight.floor = flight["floor"].Int(0, MOVEQ);
    const Map fade(flight["fade"], {"mask", "colours"});
    r.flight.fade_mask = fade["mask"].Int(0, BYTE);
    r.flight.fade_colours = fade["colours"].Int(0, LAST_SLOT);
    r.flight.angle_shift = flight["angle_shift"].Int(QUICK_LEAST, QUICK_MOST);
    r.flight.wing_bit = flight["wing_bit"].Int(0, BYTE_BITS);
    const Map blink(flight["blink"], {"mask", "at"});
    r.flight.blink_mask = blink["mask"].Int(0, WORD);
    r.flight.blink_at = blink["at"].Int(0, WORD);
    r.flight.cos_offset = flight["cos_offset"].Int(0, WORD);

    const Map label(map["label"], {"x", "colour", "outline"});
    r.label.x = label["x"].Int(0, WORD);
    r.label.colour = label["colour"].Int(0, LAST_SLOT);
    r.label.outline = label["outline"].Int(0, LAST_SLOT);
    return r;
}

LithographRules ParseLithographRules(const YAML::Node& root, const std::string& where)
{
    return {Palettes(Map(Value::File(root, where), {"palettes"})["palettes"])};
}

StartupRules ParseStartupRules(const YAML::Node& root, const std::string& where)
{
    const Map map(Value::File(root, where), {"sega", "climax", "title", "handover"});
    StartupRules r;
    const auto logo = [&](const char* key, int64_t longest)
    {
        const Map entry(map[key], {"palettes", "wait", "buttons"});
        return StartupRules::Logo{Palettes(entry["palettes"]), static_cast<uint32_t>(entry["wait"].Number(0, longest)),
                                  entry["buttons"].Int(0, BYTE)};
    };
    r.sega = logo("sega", WORD);
    r.climax = logo("climax", LONG);

    using Title = StartupRules::Title;
    const Map title(map["title"], {"entry_d6", "palettes", "music", "effects", "step", "hold", "start_wait", "start_buttons"});
    Title& t = r.title;
    t.entry_d6 = title["entry_d6"].Int(0, MOVEQ);
    const Map palettes(title["palettes"], {"final", "highlight", "yellow", "blue"});
    t.final_palette = palettes["final"].Name();
    t.highlight_palette = palettes["highlight"].Name();
    t.yellow_palette = palettes["yellow"].Name();
    t.blue_palette = palettes["blue"].Name();
    const auto words = [](const Value& value)
    {
        const auto list = value.List(2);
        return std::array<uint16_t, 2>{Word(list[0]), Word(list[1])};
    };
    t.music = words(title["music"]);

    const Map effects(title["effects"], {"text_fade", "logo_fade", "flash", "ramp", "yellow", "blue"});
    // A first slot of the title's two lines, and the colours (a count less 1) from it on: in one line
    const auto first_slot = [](const Value& value) { return value.Int(0, 2 * LINE_SLOTS - 1); };
    const auto most_colours = [](int first) { return LINE_SLOTS - 1 - first % LINE_SLOTS; };
    // more: the keys it has besides
    const auto effect = [&](const char* key, bool mask, std::vector<std::string> more, Title::Effect& out)
    {
        more.insert(more.end(), {"first", "after", "colours", "done"});
        if (mask)
        {
            more.push_back("mask");
        }
        const Map entry(effects[key], more);
        out.after = entry["after"].Int(0, WORD);
        out.mask = mask ? entry["mask"].Int(0, BYTE) : 0;
        int most = 0;
        if (&out == &t.flash)
        {
            const auto firsts = entry["first"].List(t.flash_firsts.size());
            std::transform(firsts.begin(), firsts.end(), t.flash_firsts.begin(), first_slot);
            most = std::min(most_colours(t.flash_firsts[0]), most_colours(t.flash_firsts[1]));
        }
        else
        {
            out.first = first_slot(entry["first"]);
            most = most_colours(out.first);
        }
        out.colours = entry["colours"].Int(0, most);
        out.done = entry["done"].Int(0, BYTE);
        return entry;
    };
    effect("text_fade", true, {}, t.text_fade);
    effect("logo_fade", true, {}, t.logo_fade);
    t.flash_targets = words(effect("flash", true, {"targets"}, t.flash)["targets"]);
    const Map ramp = effect("ramp", false, {"stagger", "stagger_mask", "steps"}, t.ramp);
    t.ramp_stagger = ramp["stagger"].Int(0, SIGNED_LONG);
    t.ramp_stagger_mask = ramp["stagger_mask"].Int(0, WORD);
    t.ramp_steps = words(ramp["steps"]);
    effect("yellow", true, {}, t.yellow);
    const Map blue = effect("blue", false, {"lag", "divisor"}, t.blue);
    t.blue_lag = blue["lag"].Int(0, SIGNED_LONG);
    t.blue_divisor = blue["divisor"].Int(1, WORD);

    const Map step(title["step"], {"channel", "mask"});
    t.step_channel = step["channel"].Int(QUICK_LEAST, QUICK_MOST);
    t.step_mask = step["mask"].Int(0, MOVEQ);
    t.hold = title["hold"].Int(0, WORD);
    t.start_wait = title["start_wait"].Int(0, WORD);
    t.start_buttons = title["start_buttons"].Int(0, BYTE);
    r.handover_stop = Word(Map(map["handover"], {"stop"})["stop"]);
    return r;
}

FadeRules ParseFadeRules(const YAML::Node& root, const std::string& where)
{
    const Map map(Value::File(root, where), {"darkness", "black", "brightness"});
    const auto fade = [&](const char* key)
    {
        const Map entry(map[key], {"steps", "wait", "colours"});
        return FadeRules::Fade{entry["steps"].Int(0, WORD), entry["wait"].Int(0, WORD), entry["colours"].Int(0, LAST_SLOT)};
    };
    FadeRules r;
    r.darkness = fade("darkness");
    r.black = fade("black");
    const Map brightness(map["brightness"], {"start", "step"});
    r.brightness_start = brightness["start"].Int(0, WORD);
    r.brightness_step = brightness["step"].Int(0, WORD);
    return r;
}

Layout ParseLayout(const YAML::Node& root, const std::string& where)
{
    const Value file = Value::File(root, where);
    const Map map(file, {}, {"islandmap", "lithograph", "sega", "climax", "title"});
    Layout layout;
    // A screen's entries, read into a part of layout: as it was before, and why, if one is missing or wrong
    const auto entry = [&](const char* key)
    {
        if (!map.Has(key))
        {
            Refuse(where + " lacks " + key);
        }
        return map[key];
    };
    const auto read = [&layout](std::string Layout::* error, const auto& entries)
    {
        Layout with = layout;
        try
        {
            entries(with);
            layout = std::move(with);
        }
        catch (const std::runtime_error& e)
        {
            layout.*error = e.what();
        }
    };
    read(&Layout::islandmap_error, [&](Layout& to)
    {
        const Map islandmap(entry("islandmap"), {"frame", "pictures", "sprites"}, {"overlays"});
        ReadScreen(islandmap, "pictures", to.islandmap);
        const Map sprites(islandmap["sprites"], {"dots", "friday"});
        to.islandmap.dots = sprites["dots"].Name();
        to.islandmap.friday = sprites["friday"].Name();
    });
    const auto screen = [&](const char* key, Layout::Screen& to) { ReadScreen(Map(entry(key), {"frame", "pictures"}, {"overlays"}), "pictures", to); };
    read(&Layout::lithograph_error, [&](Layout& to) { screen("lithograph", to.lithograph); });
    read(&Layout::startup_error, [&](Layout& to)
    {
        screen("sega", to.sega);
        screen("climax", to.climax);
        const Map title(entry("title"), {"frame", "before", "after"}, {"overlays"});
        ReadScreen(title, "before", to.title);
        to.title.after = Items(title["after"]);
    });
    return layout;
}

SineTable ParseSineTable(const YAML::Node& root, const std::string& where)
{
    SineTable table;
    const auto values = Map(Value::File(root, where), {"values"})["values"].List(SineTable::STEPS);
    for (std::size_t i = 0; i < values.size(); ++i)
    {
        table.values[i] = static_cast<int16_t>(values[i].Number(INT16_MIN, INT16_MAX));
    }
    return table;
}

std::vector<Placed> ScreenData::Place(const Layout::Items& items) const
{
    std::vector<Placed> placed;
    for (const auto& item : items)
    {
        placed.push_back({&pictures.at(item.name), 0, item.at.x, item.at.y});
    }
    return placed;
}

Shown ScreenData::Show(const Layout::Screen& screen) const
{
    Shown shown;
    shown.frame_width = screen.frame_width;
    shown.frame_height = screen.frame_height;
    shown.pictures = Place(screen.pictures);
    shown.overlays = Place(screen.overlays);
    return shown;
}

} // namespace screens
