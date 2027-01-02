#ifndef _SCREENS_SCREEN_RULES_H_
#define _SCREENS_SCREEN_RULES_H_

// The static screens' data as the engine has it: the values their code holds (screens/islandmap.yaml,
// lithograph.yaml, startup.yaml and fades.yaml: liblandstalker's ScreenRules), where their pictures go
// (screens/layout.yaml, the engine's own) and everything those name (ScreenData). Loop counts are as
// the code has them: one less than the times round.

#include "SineTable.h"
#include "screens/Screen.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace YAML
{
    class Node;
}

namespace screens
{
    struct Point
    {
        int x = 0, y = 0;
        bool operator==(const Point&) const = default;
    };

    // A palette file the code loads, its slot 0 at a slot of the screen's 64
    struct PaletteLoad
    {
        std::string name; // graphics/palettes/<name>
        int at = 0;
        bool operator==(const PaletteLoad&) const = default;
    };

    // A palette line's slots
    constexpr int LINE_SLOTS = 16;

    // screens/islandmap.yaml (DisplayIslandMap, GetIslandMapLocation). Its geometry (coordinates,
    // waypoints, locations) is plain numbers, as many as the file has: a bigger map may have more, and
    // further apart, than the code's tables hold.
    struct IslandMapRules
    {
        // GetIslandMapLocation's table: the first entry of the room; other for any room without one
        struct Location
        {
            int room = 0;
            int name = 0;      // AssetSource::GetItemOrMenuString's id
            int location = -1; // In friday_coords and label_coords; -1: none (no label)
            bool operator==(const Location&) const = default;
        };
        std::vector<Location> locations;
        Location other; // (room unused)
        // Each location's: Friday's top left and the label's, in the frame's game pixels
        std::vector<Point> friday_coords;
        std::vector<Point> label_coords;
        // Friday's at location -1
        Point before_coords;
        // The frames the code works for while it loads the map: each location's, and at -1 (GetLoading).
        // The engine's only, as the time the code takes isn't in the ROM.
        struct Loading
        {
            std::vector<int> locations;
            int other = 0;
            bool operator==(const Loading&) const = default;
        } loading;
        enum class Mode : uint8_t
        {
            ROUTE,
            ROUTE_REST,
            STILL,
            FLIGHT,
        };
        std::array<Mode, 4> modes{}; // By DisplayIslandMap's argument & 3
        std::vector<PaletteLoad> palettes;
        int black_longs = 0;  // SETUP: pairs of slots from 0 left black
        int fade_colours = 0; // The epilogue: slots from 0 cleared
        struct Route
        {
            struct Frame
            {
                int frame = 0; // The dots' sheet's
                int wait = 0;  // Game frames it stays, less 1
                bool operator==(const Frame&) const = default;
            };
            Point dot_offset;
            std::vector<Frame> frames;
            std::vector<Point> waypoints;
            int stop_waypoint = 0;
            int preplant = 0;
            bool operator==(const Route&) const = default;
        } route;
        struct Flight
        {
            int counter = 0;
            int radius = 0;
            int angle_range = 0; // GenerateRandomNumber's d6, which the loop's pad reads then find in d6
            int exit_step = 0;
            std::array<int, 2> thresholds{};
            int floor = 0;
            std::array<int, 2> slows{};
            int fade_mask = 0;
            int fade_colours = 0;
            int angle_shift = 0;
            int wing_bit = 0;
            int blink_mask = 0;
            int blink_at = 0;
            int cos_offset = 0;
            bool operator==(const Flight&) const = default;
        } flight;
        struct Label
        {
            int x = 0;       // Its first glyph's column
            int colour = 0;  // The slots of its glyphs and their outline
            int outline = 0;
            bool operator==(const Label&) const = default;
        } label;

        // GetIslandMapLocation: where original_room (RmNum2) is, and its name
        const Location& Find(int original_room) const;
        int GetLoading(int location) const { return location < 0 ? loading.other : loading.locations.at(static_cast<std::size_t>(location)); }

        bool operator==(const IslandMapRules&) const = default;
    };

    // screens/lithograph.yaml (DisplayLithograph)
    struct LithographRules
    {
        std::vector<PaletteLoad> palettes;
        bool operator==(const LithographRules&) const = default;
    };

    // screens/startup.yaml (DisplaySegaLogo, DisplayClimaxLogo, DisplayTitleScreen)
    struct StartupRules
    {
        struct Logo
        {
            std::vector<PaletteLoad> palettes;
            uint32_t wait = 0;
            int buttons = 0; // The pad's bits that end it
            bool operator==(const Logo&) const = default;
        };
        Logo sega;
        Logo climax; // (wait is a long the code counts down as a word)
        struct Title
        {
            int entry_d6 = 0;
            // The palettes the effects take their colours from (GetTitleColours)
            std::string final_palette, highlight_palette, yellow_palette, blue_palette;
            std::array<uint16_t, 2> music{}; // trap #0's words
            // The loop's effects, each from the frame its count is past after
            struct Effect
            {
                int after = 0;
                int mask = 0;
                int colours = 0;
                int done = 0;
                int first = 0; // The slot of its first colour; the others are in those after it, of the same line
                bool operator==(const Effect&) const = default;
            };
            Effect text_fade; // FadePal1ToTitle3
            Effect logo_fade; // FadePal0ToTitle3
            Effect flash;     // HandlePaletteScroll2 (first: flash_firsts)
            std::array<int, 2> flash_firsts{}; // It sweeps both lines, each to its target
            std::array<uint16_t, 2> flash_targets{};
            Effect ramp; // HandlePaletteScroll (no mask)
            int ramp_stagger = 0;
            int ramp_stagger_mask = 0;
            std::array<uint16_t, 2> ramp_steps{}; // What it adds a step, and where it stops
            Effect yellow; // FadeInYellowPalette
            Effect blue;   // FadeInBluePalette (no mask)
            int blue_lag = 0;
            int blue_divisor = 1;
            int step_channel = 0; // StepPaletteColourUp/Down: a step of a channel, and its bits
            int step_mask = 0;
            int hold = 0;
            int start_wait = 0;
            int start_buttons = 0;
            bool operator==(const Title&) const = default;
        } title;
        uint16_t handover_stop = 0; // trap #0's word
        bool operator==(const StartupRules&) const = default;
    };

    // screens/fades.yaml (FadeOutToDarkness and FadeInFromDarkness, FadeToBlack and FadeFromBlack)
    struct FadeRules
    {
        struct Fade
        {
            int steps = 0;
            int wait = 0; // Sleep's argument after each step
            int colours = 0;
            bool operator==(const Fade&) const = default;
        };
        Fade darkness;
        Fade black;
        int brightness_start = 0;
        int brightness_step = 0;
        bool operator==(const FadeRules&) const = default;
    };

    // screens/layout.yaml: a screen's frame (its own size in game pixels) and what is drawn in it. A
    // screen whose entry is missing or wrong has nothing here but its error, which says why.
    struct Layout
    {
        struct Item
        {
            std::string name; // graphics/pictures/<name>
            Point at;         // Where its origin goes in the frame
            bool operator==(const Item&) const = default;
        };
        using Items = std::vector<Item>; // Back to front
        struct Screen
        {
            int frame_width = 0;
            int frame_height = 0;
            Items pictures;
            Items overlays; // Over the sprites
            bool operator==(const Screen&) const = default;
        };
        struct IslandMap : Screen
        {
            std::string dots, friday; // The sheets of its sprites
            bool operator==(const IslandMap&) const = default;
        } islandmap;
        Screen lithograph;
        Screen sega;
        Screen climax;
        // pictures: the layout's before, shown until the swap; after from then on
        struct Title : Screen
        {
            Items after;
            bool operator==(const Title&) const = default;
        } title;
        std::string islandmap_error, lithograph_error;
        std::string startup_error; // sega's, climax's or title's
        bool operator==(const Layout&) const = default;
    };

    // The rules in a parsed file. They throw std::runtime_error, naming where and what, unless it holds
    // every key once and no other, and numbers the code's operands can hold: the island map's geometry
    // and the layout's positions any within 32768 of 0 instead. ParseLayout throws only for what isn't a
    // screen's own (no map, an unknown screen, one twice): what is wrong with a screen is in its error.
    IslandMapRules ParseIslandMapRules(const YAML::Node& root, const std::string& where);
    LithographRules ParseLithographRules(const YAML::Node& root, const std::string& where);
    StartupRules ParseStartupRules(const YAML::Node& root, const std::string& where);
    FadeRules ParseFadeRules(const YAML::Node& root, const std::string& where);
    Layout ParseLayout(const YAML::Node& root, const std::string& where);
    SineTable ParseSineTable(const YAML::Node& root, const std::string& where);

    // Everything the static screens show and do, read and checked as the archive is opened
    // (AssetSource::GetScreenData). A screen with anything missing or wrong is off: it has no data, and
    // its error says why, naming the file; the others, and the rest of the game, still run.
    struct ScreenData
    {
        struct IslandMap
        {
            IslandMapRules rules;
            std::vector<SlotColour> colours; // What its palettes load, in order
            SineTable sine;
        };
        struct Lithograph
        {
            LithographRules rules;
            std::vector<SlotColour> colours;
        };
        // The logos and the title: all or none
        struct Startup
        {
            StartupRules rules;
            std::vector<SlotColour> sega_colours;
            std::vector<SlotColour> climax_colours;
            std::array<uint16_t, LINE_SLOTS> final_colours{};
            std::array<uint16_t, LINE_SLOTS> highlight_colours{};
            std::vector<uint16_t> yellow_colours; // From the yellow effect's first slot on
            std::vector<uint16_t> blue_steps;     // The sweep's colours in turn, 1 to 256
        };
        std::optional<IslandMap> islandmap;
        std::optional<Lithograph> lithograph;
        std::optional<Startup> startup;
        std::string islandmap_error, lithograph_error, startup_error;
        // For all three: a screen that isn't off has the fades, and its own entry in the layout
        std::optional<Layout> layout;
        std::optional<FadeRules> fades;
        std::string layout_error, fades_error;
        // The pictures the layout names (those of a screen that is off may be missing)
        std::map<std::string, Picture> pictures;

        // The layout's items with their pictures, which stay this object's: throws std::out_of_range
        // for one it doesn't have
        std::vector<Placed> Place(const Layout::Items& items) const;
        // A screen of the layout before anything of it shows: its frame, its pictures and overlays
        Shown Show(const Layout::Screen& screen) const;
    };
}

#endif // _SCREENS_SCREEN_RULES_H_
