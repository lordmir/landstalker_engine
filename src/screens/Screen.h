#ifndef _SCREENS_SCREEN_H_
#define _SCREENS_SCREEN_H_

// The static screens (the island map, the lithograph, the logos and the title) as the engine has
// them: pictures in memory placed in a frame of game pixels, and the code's palette. No tiles, planes
// or sprite table: a screen's program (ScreenHost.h) keeps what it shows in a Shown, which the view
// draws, and its palette as the code keeps g_Pal0-3, word for word.

#include "PaletteOps.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace screens
{
    // The code's RAM palette (g_Pal0-3): what a slot picture's values below this are slots of
    constexpr int PALETTE_SLOTS = 64;
    // A slot picture's own colours, and its transparent pixels (whatever value the file gives them)
    constexpr int FIRST_OWN_COLOUR = OwnColours::FIRST;
    constexpr int LAST_OWN_COLOUR = OwnColours::LAST;
    constexpr uint8_t TRANSPARENT = 255;

    // An image in memory (graphics/pictures/<name>), of any size; or a sheet of frames
    struct Picture
    {
        // SLOTS: each pixel a slot of the screen's palette as it is now, or a colour of its own; RGB: each
        // pixel its own colour
        ImageColours colours = ImageColours::SLOTS;
        int width = 0; // In its own pixels
        int height = 0;
        int pixel_scale = 1; // Its own pixels to a game pixel, each way
        // A sheet's frames, in game pixels: left to right, then down. cell_width 0: one frame, the
        // whole picture
        int cell_width = 0;
        int cell_height = 0;
        int frame_count = 1;
        // The point drawn where the picture is placed, in game pixels from its (or a frame's) corner
        int origin_x = 0;
        int origin_y = 0;
        // The slot whose fade level tints what has no slot: an RGB picture, a slot picture's own colours
        int fade_with = 0;
        // SLOTS: width x height values, row-major: 0-63 slots, 64-254 own, 255 (TRANSPARENT)
        std::vector<uint8_t> slots;
        // SLOTS: what the values 64-254 show, as authored (0xRRGGBBAA)
        OwnColours own;
        // RGB: width x height colours, row-major (0xRRGGBBAA)
        std::vector<uint32_t> rgba;

        bool IsSheet() const { return cell_width > 0; }
        // A frame's part of the picture, in its own pixels
        struct Rect
        {
            int x = 0, y = 0, width = 0, height = 0;
            bool operator==(const Rect&) const = default;
        };
        Rect GetFrame(int frame) const
        {
            if (!IsSheet())
            {
                return {0, 0, width, height};
            }
            const int w = cell_width * pixel_scale;
            const int h = cell_height * pixel_scale;
            const int columns = width / w;
            return {frame % columns * w, frame / columns * h, w, h};
        }
    };

    // A Genesis colour in one of the palette's slots
    struct SlotColour
    {
        int slot = 0;
        uint16_t colour = 0;
        bool operator==(const SlotColour&) const = default;
    };

    // A fade's level: 0 the colours as they are, 7 black
    constexpr int BLACK_LEVEL = 7;

    // The code's RAM palette: g_Pal0-3Base and g_Pal0-3Active, which the oracles compare with the
    // game's, and how far each active slot is faded. The level only tints what has no slot (a
    // picture's fade_with); no word comes from it. Everything is black until something is written, as
    // the RAM the game clears. Counts are of slots from 0 up.
    struct RamPalette
    {
        std::array<uint16_t, PALETTE_SLOTS> base{}, active{};
        std::array<int8_t, PALETTE_SLOTS> level = AllBlack();

        // A palette loaded (CopyPalette): base only
        void LoadBase(const std::vector<SlotColour>& colours)
        {
            for (const SlotColour& colour : colours)
            {
                base[static_cast<std::size_t>(colour.slot)] = colour.colour;
            }
        }
        void ClearBase(int count) { std::fill_n(base.begin(), count, uint16_t{0}); }
        // CopyBasePaletteToActivePalette
        void CopyBaseToActive()
        {
            active = base;
            level.fill(0);
        }
        // Active words the code clears (or copies from base words it has cleared)
        void ClearActive(int count)
        {
            std::fill_n(active.begin(), count, uint16_t{0});
            std::fill_n(level.begin(), count, static_cast<int8_t>(BLACK_LEVEL));
        }
        // One active colour the code works out itself: as it is, whatever fade the slot was in
        void Write(int slot, uint16_t colour)
        {
            active[static_cast<std::size_t>(slot)] = colour;
            level[static_cast<std::size_t>(slot)] = 0;
        }

        bool operator==(const RamPalette&) const = default;

    private:
        static constexpr std::array<int8_t, PALETTE_SLOTS> AllBlack()
        {
            std::array<int8_t, PALETTE_SLOTS> levels{};
            levels.fill(static_cast<int8_t>(BLACK_LEVEL));
            return levels;
        }
    };

    // What a sprite is, for the tests and watches: nothing draws by it
    enum class Role : uint8_t
    {
        NONE,
        FRIDAY,
        LABEL,
        DOT,
    };

    // A picture drawn in the frame
    struct Placed
    {
        const Picture* picture = nullptr;
        int frame = 0;
        int x = 0, y = 0; // Where the picture's origin goes, in the frame's game pixels: anywhere, in it or not
        bool hidden = false;
        Role role = Role::NONE;
        int index = 0; // A dot's waypoint
        bool operator==(const Placed&) const = default;
    };

    // The room's fade over a screen (RoomSession's darkness, which goes on after the program is done):
    // the slots it covers show their base colours at its level (below 0 brighter, as Palette::Shade).
    // MakeSessionShade (Fade.h) makes it.
    struct SessionShade
    {
        int level = 0;
        int slots = PALETTE_SLOTS;
        bool operator==(const SessionShade&) const = default;
    };

    // What a screen shows this frame
    struct Shown
    {
        int frame_width = 0; // Its layout's
        int frame_height = 0;
        std::vector<Placed> pictures; // Back to front
        std::vector<Placed> sprites;  // Front first, as the game's sprite slots: the HUD is under them
        std::vector<Placed> overlays; // Back to front, over the sprites
        const RamPalette* palette = nullptr;
        bool black = false; // A masked load: nothing of the screen is drawn
        std::optional<SessionShade> session_shade;

        // A slot's colour as it is drawn, and the fade level that tints what goes with it (fade_with);
        // black without a palette
        uint16_t GetColour(int slot) const;
        int GetLevel(int slot) const;
    };
}

#endif // _SCREENS_SCREEN_H_
