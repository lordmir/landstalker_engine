#ifndef _TESTS_OWN_COLOUR_ARCHIVE_H_
#define _TESTS_OWN_COLOUR_ARCHIVE_H_

// A release's archive redrawn in own colours so that it shows as it does: every sprite sheet, room
// tileset, tile animation, ailment icon, the Gaia Sword's picture and the HUD's and the menu's images
// with 64 + N for the game's colour N (1-14), each palette file giving its colours again as own ones,
// and the lava's animation stepping both. The PNGs' own entries are black (but colour 1's, which no
// palette file but the rooms' gives), so an own colour a palette file gives that doesn't reach the
// picture shows. Left as they are: the fonts, the other swords' tiles and the coin fall (colours the
// code writes to named slots).

#include "ArchiveOverlay.h"
#include "limits/ImageChanges.h"

#include <yaml-cpp/yaml.h>

#include <array>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace image_changes
{
    inline std::string Hex(uint32_t rgba)
    {
        char text[8];
        std::snprintf(text, sizeof text, "#%06X", static_cast<unsigned>(rgba >> 8));
        return text;
    }

    // A palette file's colour as the game shows it
    inline uint32_t ShownColour(const std::string& text)
    {
        const auto rgb = static_cast<uint32_t>(std::stoul(text.substr(1), nullptr, 16));
        const auto channel = [&](int shift) { return static_cast<uint8_t>(std::min((rgb >> shift & 255) / 36 + (rgb >> shift & 255) % 36 / 18, 7u) * COLOUR_STEP); };
        return Rgba(channel(16), channel(8), channel(0));
    }

    inline ArchiveOverlay::Changes OwnColourArchive(const AssetFiles& files)
    {
        constexpr int BY = OwnColours::FIRST; // The game's colour N's own one: BY + N
        constexpr uint32_t COLOUR_1 = GenesisToRgb(0xCCC);
        ArchiveOverlay::Changes changes;
        const auto names = [&files](const std::string& folder) { return files.List(folder).value_or(std::vector<std::string>{}); };
        const auto starts = [](const std::string& name, std::initializer_list<const char*> with)
        { return std::any_of(with.begin(), with.end(), [&](const char* start) { return name.rfind(start, 0) == 0; }); };

        // The images
        std::map<uint8_t, uint8_t> line;
        for (int value = 1; value <= 14; ++value)
        {
            line[static_cast<uint8_t>(value)] = static_cast<uint8_t>(BY + value);
        }
        std::vector<uint32_t> black(256, Rgba(0, 0, 0));
        black[BY + 1] = COLOUR_1;
        const auto redraw = [&](const std::string& path, const std::map<uint8_t, uint8_t>& values)
        {
            IndexedPng image = DecodeIndexedPng(files.ReadRequired(path), path);
            for (uint8_t& pixel : image.pixels)
            {
                const auto own = values.find(pixel);
                pixel = own == values.end() ? pixel : own->second;
            }
            changes[path] = EncodePng(image.width, image.height, image.pixels.data(), black);
        };
        for (const std::string& folder : names("graphics/sprites"))
        {
            if (folder.ends_with('/'))
            {
                redraw("graphics/sprites/" + folder + "sheet.png", line);
            }
        }
        const auto folder = [&](const std::string& path, std::initializer_list<const char*> with)
        {
            for (const std::string& name : names(path))
            {
                if (starts(name, with) && name.ends_with(".png"))
                {
                    redraw(path + "/" + name, line);
                }
            }
        };
        folder("graphics/tilesets", {"Tileset", "StatusBarGfx", "RightArrowGfx", "DownArrowGfx"});
        folder("graphics/effects/status", {""});
        folder("graphics/effects/sword", {"Gaia"});
        // (Two bits a pixel: the slots each is drawn in, docs/assets_format.md's Inventory graphics)
        redraw("graphics/tilesets/MenuCursor2BPP.png", {{uint8_t{1}, uint8_t{BY + 5}}, {uint8_t{2}, uint8_t{BY + 10}}});
        redraw("graphics/tilesets/ArrowGraphic2BPP.png", {{uint8_t{1}, uint8_t{BY + 11}}, {uint8_t{2}, uint8_t{BY + 14}}});

        // The palette files
        for (const std::string& name : names("graphics/palettes"))
        {
            if (!starts(name, {"RoomPal", "LabrynthLit", "DefaultPlayer", "ArmourPal", "SwordPal", "LowSprite", "HiSprite", "StatusBarPal", "InvItemPal", "InvPalette"}))
            {
                continue;
            }
            const std::string path = "graphics/palettes/" + name, text = files.ReadText(path);
            const YAML::Node file = YAML::Load(text);
            std::map<int, uint32_t> own;
            for (std::size_t i = 0; i < file["slots"].size(); ++i)
            {
                const int slot = file["slots"][i].as<int>();
                if (slot >= 1 && slot <= 14)
                {
                    own[BY + slot] = ShownColour(file["colours"][i].as<std::string>());
                }
            }
            if (starts(name, {"RoomPal", "LabrynthLit"}))
            {
                own[BY + 1] = COLOUR_1;
            }
            std::string slots, colours;
            for (const auto& [value, colour] : own)
            {
                slots += (slots.empty() ? "" : ", ") + std::to_string(value);
                colours += (colours.empty() ? "\"" : ", \"") + Hex(colour) + "\"";
            }
            changes[path] = With(text, "own_slots: [" + slots + "]\nown_colours: [" + colours + "]");
        }

        // The lava, with a palette file of its own
        std::string steps = "steps:\n";
        for (const YAML::Node& step : YAML::Load(files.ReadText("graphics/palettes/LavaPaletteRotation.yaml"))["steps"])
        {
            std::string colours;
            for (const YAML::Node& colour : step)
            {
                const std::string text = colour.as<std::string>();
                colours += (colours.empty() ? "\"" : ", \"") + text + "\", \"" + Hex(ShownColour(text)) + "\"";
            }
            steps += "  - [" + colours + "]\n";
        }
        changes["graphics/palettes/LavaOwn.yaml"] = steps;
        const std::string effects = "rooms/room_effects.yaml", lava = "palette: LavaPaletteRotation\n    slots: [8, 9]";
        std::string text = files.ReadText(effects);
        const std::size_t at = text.find(lava);
        CHECK_MSG(at != std::string::npos, "the lava's palette animation is there");
        if (at != std::string::npos)
        {
            text.replace(at, lava.size(), "palette: LavaOwn\n    slots: [8, 72, 9, 73]");
        }
        changes[effects] = text;
        return changes;
    }
}

#endif // _TESTS_OWN_COLOUR_ARCHIVE_H_
