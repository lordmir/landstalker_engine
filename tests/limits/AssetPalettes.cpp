// asset_palette_test: the archives' palettes as the engine reads them.
//
// (T13, a guard) Every palette the engine reads, as Genesis words, against a golden file written
// before palette files could carry own colours (limits/data/palette_words_<release>.txt): the rooms'
// lines and their palette animations, the player's in every sword and armour, the status bar's, the
// projectiles', LoadPal3Low's, the Nole warp's pairs, every entity type's low and high palettes, and
// every palette file through GetPalette. Own colours never write words.
//
//   asset_palette_test --golden DIR [--write] RELEASE=ARCHIVE...
//
// (T2) Palette files with own colours, in memory over each archive (tests/ArchiveOverlay.h): own_slots
// and own_colours read as authored (#RRGGBB or #RRGGBBAA), consecutive from 64 without own_slots,
// the words unchanged; refused, naming the file: values outside 64-254, twice, a count mismatch, bad
// hex, own_slots alone, own colours in a palette not drawn with them (the projectiles', LoadPal3Low's,
// the Nole warp's, the lava's); GetPalette in the order of the slots the file lists. And the lines they
// build, later files over earlier ones, the words as they were: a room's, the same room's lit, the
// player's (the armour's over the default's, the sword's over both), an entity type's (the high palette's
// over the low one's); a palette animation's own colours beside its words or alone, and refused.
//
// The archives are the user's (not run by ctest).
#include "Check.h"

#include "ArchiveOverlay.h"

#include "AssetFiles.h"
#include "AssetSource.h"
#include "EntityTypes.h"
#include "InventoryModel.h"
#include "RoomGraphics.h"

#include <yaml-cpp/yaml.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    std::string golden_dir;
    bool write_golden = false;

    std::string Lower(std::string text)
    {
        for (char& c : text)
        {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return text;
    }

    template <class Words> std::string Hex(const Words& words)
    {
        std::string text;
        for (const uint16_t word : words)
        {
            char cell[8];
            std::snprintf(cell, sizeof cell, "%s%03X", text.empty() ? "" : " ", word);
            text += cell;
        }
        return text;
    }

    // A palette that can't be read, in the golden file (why, after it, isn't compared)
    constexpr const char* REFUSED = "refused";

    // Every palette the engine reads, by name: its words, or that it is refused, and why
    std::map<std::string, std::string> ReadAll(const AssetSource& assets)
    {
        std::map<std::string, std::string> out;
        const auto keep = [&out](const std::string& key, auto&& read) {
            try
            {
                out[key] = read();
            }
            catch (const std::exception& e)
            {
                out[key] = std::string(REFUSED) + ": " + e.what();
            }
        };
        for (std::size_t r = 0; r < assets.GetRoomCount(); ++r)
        {
            char name[32];
            std::snprintf(name, sizeof name, "room%03zu", r);
            keep(name, [&] {
                const RoomGraphics room = assets.GetRoom(static_cast<uint16_t>(r));
                std::string text = Hex(room.palette.words);
                for (const RoomPaletteAnimation& animation : room.palette_animations)
                {
                    text += " | " + animation.name + " d" + std::to_string(animation.delay);
                    for (const auto& step : animation.steps)
                    {
                        text += " [" + Hex(step) + "]";
                    }
                }
                return text;
            });
        }
        const auto layout = assets.GetEquipInventoryLayout();
        std::vector<uint16_t> swords{0}, armours{0};
        for (int column = 0; column < 5; ++column)
        {
            if (!(layout[static_cast<std::size_t>(column)] & InventoryModel::EQUIP_NOTHING))
            {
                swords.push_back(layout[static_cast<std::size_t>(column)]);
            }
            if (!(layout[static_cast<std::size_t>(5 + column)] & InventoryModel::EQUIP_NOTHING))
            {
                armours.push_back(layout[static_cast<std::size_t>(5 + column)]);
            }
        }
        for (const uint16_t sword : swords)
        {
            for (const uint16_t armour : armours)
            {
                keep("player " + std::to_string(sword) + " " + std::to_string(armour),
                     [&] { return Hex(assets.GetPlayerPalette(sword, armour).words); });
            }
        }
        keep("status bar", [&] { return Hex(assets.GetStatusBarPalette()); });
        keep("projectiles", [&] {
            std::string text;
            for (const auto& pair : assets.GetProjectilePalettes())
            {
                text += "[" + Hex(pair) + "]";
            }
            return text;
        });
        keep("projectile 2", [&] {
            const auto colours = assets.GetProjectilePalette2();
            return colours ? Hex(*colours) : std::string("none");
        });
        keep("kazalt", [&] {
            std::string text;
            for (const auto& pair : assets.GetKazaltWarpPalette())
            {
                text += "[" + Hex(pair) + "]";
            }
            return text;
        });
        keep("entity types", [&] { return std::to_string(assets.GetEntityTypes().size()); });
        for (const auto& [type, entity] : assets.GetEntityTypes())
        {
            out["type " + std::to_string(type)] = (entity.low_palette ? Hex(*entity.low_palette) : std::string("-")) + " / " +
                                                  (entity.high_palette ? Hex(*entity.high_palette) : std::string("-"));
        }
        const auto files = assets.GetFiles().List("graphics/palettes");
        CHECK_MSG(files && !files->empty(), "graphics/palettes listed");
        for (const std::string& file : files.value_or(std::vector<std::string>{}))
        {
            if (file.size() < 5 || file.substr(file.size() - 5) != ".yaml")
            {
                continue;
            }
            const std::string name = file.substr(0, file.size() - 5);
            keep("file " + name, [&] { return Hex(assets.GetPalette(name)); });
        }
        return out;
    }

    std::string ReadText(const std::string& zip, const std::string& path)
    {
        const ZipFiles files(zip);
        return files.ReadText(path);
    }

    // The file's text with "key: value" lines added
    std::string With(const std::string& text, const std::string& lines)
    {
        return text + (text.empty() || text.back() == '\n' ? "" : "\n") + lines + "\n";
    }

    void CheckRefused(const std::string& error, const std::string& file, const std::string& what)
    {
        CHECK_MSG(!error.empty(), what + ": refused");
        CHECK_MSG(error.find(file) != std::string::npos, what + ": the error names " + file + ": " + error);
    }

    // own colours first to last (a list "own_slots: [...]" and as many of "colour")
    std::string Own(const std::vector<std::pair<int, std::string>>& colours)
    {
        std::string slots, values;
        for (const auto& [slot, colour] : colours)
        {
            slots += (slots.empty() ? "" : ", ") + std::to_string(slot);
            values += (values.empty() ? "\"" : ", \"") + colour + "\"";
        }
        return "own_slots: [" + slots + "]\nown_colours: [" + values + "]";
    }
    bool Holds(const OwnColours& own, const std::map<int, uint32_t>& expected)
    {
        OwnColours wanted;
        for (const auto& [slot, colour] : expected)
        {
            wanted.Set(slot, colour);
        }
        return own == wanted;
    }

    void Composition(const std::string& release, const std::string& zip, const AssetSource& base)
    {
        const auto edited = [&zip](const std::string& name, const std::vector<std::pair<int, std::string>>& colours)
        {
            const std::string path = "graphics/palettes/" + name + ".yaml";
            return std::pair<const std::string, std::optional<std::string>>{path, With(ReadText(zip, path), Own(colours))};
        };
        // A room with a Lantern (368): its own palette's, and lit, the lit palette's over them
        constexpr uint16_t LANTERN_ROOM = 368;
        const RoomGraphics vanilla = base.GetRoom(LANTERN_ROOM);
        // The player in sword 3 and armour 10 (their palettes' numbers: Equipment.cpp), and a type with both palettes
        const EntityType* both = nullptr;
        uint16_t both_type = 0;
        for (const auto& [type, entity] : base.GetEntityTypes())
        {
            if (entity.low_palette && entity.high_palette && !both)
            {
                both = &entity;
                both_type = type;
            }
        }
        CHECK_MSG(vanilla.lit_palette && both, release + ": a lantern room, and a type with both palettes");
        if (!vanilla.lit_palette || !both)
        {
            return;
        }
        // (The names of its files: entities.yaml's own)
        const YAML::Node entities = YAML::Load(ReadText(zip, "entities/entities.yaml"))["entities"];
        std::string low, high;
        for (const auto& element : entities)
        {
            const YAML::Node body = element.begin()->second;
            if (body["entity_id"] && body["entity_id"].as<int>() == both_type)
            {
                low = body["low_palette"].Scalar();
                high = body["high_palette"].Scalar();
            }
        }
        CHECK_MSG(!low.empty() && !high.empty(), release + ": type " + std::to_string(both_type) + "'s palette files");
        const auto assets = ArchiveOverlay::Open(
            zip, {edited(vanilla.info.palette, {{64, "#010101"}, {65, "#020202"}}), edited("LabrynthLitPal", {{65, "#030303"}, {66, "#040404"}}),
                  edited("DefaultPlayerPal", {{64, "#101010"}, {65, "#111111"}, {66, "#121212"}}), edited("ArmourPalSwaps_2", {{65, "#202020"}, {66, "#212121"}}),
                  edited("SwordPalSwaps_2", {{66, "#303030"}}), edited(low, {{64, "#404040"}, {65, "#414141"}}), edited(high, {{65, "#505050"}, {66, "#515151"}}),
                  edited("StatusBarPal", {{64, "#606060"}})});
        const RoomGraphics room = assets->GetRoom(LANTERN_ROOM);
        CHECK_MSG(room.palette.words == vanilla.palette.words && room.lit_palette && room.lit_palette->words == vanilla.lit_palette->words,
                  release + ": a room's words, dark and lit");
        CHECK_MSG(Holds(room.palette.own, {{64, 0x010101FFu}, {65, 0x020202FFu}}), release + ": a room's own colours");
        CHECK_MSG(room.lit_palette && Holds(room.lit_palette->own, {{64, 0x010101FFu}, {65, 0x030303FFu}, {66, 0x040404FFu}}),
                  release + ": lit, the lit palette's over the room's");
        CHECK_MSG(room.own.Empty() && room.palette.tone.Identity(), release + ": none of them the tileset's");
        const PaletteLine plain = assets->GetPlayerPalette(), worn = assets->GetPlayerPalette(3, 10);
        CHECK_MSG(plain.words == base.GetPlayerPalette().words && worn.words == base.GetPlayerPalette(3, 10).words, release + ": the player's words");
        CHECK_MSG(Holds(plain.own, {{64, 0x101010FFu}, {65, 0x111111FFu}, {66, 0x121212FFu}}), release + ": the player's own colours");
        CHECK_MSG(Holds(worn.own, {{64, 0x101010FFu}, {65, 0x202020FFu}, {66, 0x303030FFu}}), release + ": in the armour's, then the sword's");
        const EntityType& type = assets->GetEntityTypes().at(both_type);
        CHECK_MSG(type.low_palette == both->low_palette && type.high_palette == both->high_palette, release + ": a type's words");
        CHECK_MSG(Holds(type.own, {{64, 0x404040FFu}, {65, 0x505050FFu}, {66, 0x515151FFu}}), release + ": a type's own colours, the high palette's over the low's");
        CHECK_MSG(assets->GetStatusBarPalette() == base.GetStatusBarPalette(), release + ": the status bar's words, which the sprites in line 3 have");
    }

    void Animations(const std::string& release, const std::string& zip, const AssetSource& base)
    {
        // The lava's room: the animation moved to a palette of a mod's
        constexpr uint16_t LAVA_ROOM = 524;
        const std::string effects = "rooms/room_effects.yaml", mine = "graphics/palettes/MyLava.yaml";
        const YAML::Node vanilla = YAML::Load(ReadText(zip, effects));
        const auto open = [&](const std::string& palette, const std::string& slots, const std::string& steps)
        {
            YAML::Node edited = YAML::Clone(vanilla);
            edited["Room524"]["palette_animation"]["palette"] = palette;
            edited["Room524"]["palette_animation"]["slots"] = YAML::Load(slots);
            YAML::Emitter out;
            out << edited;
            return ArchiveOverlay::Open(zip, {{effects, std::string(out.c_str()) + "\n"}, {mine, steps}});
        };
        const RoomGraphics before = base.GetRoom(LAVA_ROOM);
        CHECK_MSG(before.palette_animations.size() == 1 && before.palette_animations[0].own_steps.empty() && before.palette_animations[0].own_slots.empty() &&
                      before.palette_animations[0].StepCount() == 8,
                  release + ": the lava's animation has the code's colours alone");
        {
            // Own slots among the code's, each step in the order the slots are listed
            const auto assets = open("MyLava", "[70, 8, 254]", "steps: [[\"#010203\", \"#FC9000\", \"#04050680\"], [\"#070809\", \"#B40000\", \"#0A0B0C\"]]\n");
            CHECK_MSG(assets->GetRoomsError().empty(), release + ": " + assets->GetRoomsError());
            RoomGraphics room;
            CHECK_MSG(Thrown([&] { room = assets->GetRoom(LAVA_ROOM); }).empty(), release + ": " + Thrown([&] { assets->GetRoom(LAVA_ROOM); }));
            CHECK(room.palette_animations.size() == 1);
            if (room.palette_animations.size() == 1)
            {
                const RoomPaletteAnimation& animation = room.palette_animations[0];
                CHECK_MSG(animation.name == "MyLava" && animation.delay == before.palette_animations[0].delay, release + ": its name and delay");
                CHECK_MSG(animation.slots == std::vector<int>{8} && animation.steps == (std::vector<std::vector<uint16_t>>{{0x08E}, {0x00A}}), release + ": its words");
                CHECK_MSG(animation.own_slots == (std::vector<int>{70, 254}) &&
                              animation.own_steps == (std::vector<std::vector<uint32_t>>{{0x010203FFu, 0x04050680u}, {0x070809FFu, 0x0A0B0CFFu}}),
                          release + ": its own colours as authored");
                CHECK(animation.StepCount() == 2);
            }
        }
        {
            const auto assets = open("MyLava", "[64]", "steps: [[\"#010203\"], [\"#070809\"], [\"#070808\"]]\n");
            RoomGraphics room;
            CHECK_MSG(Thrown([&] { room = assets->GetRoom(LAVA_ROOM); }).empty(), release + ": own colours alone");
            CHECK(room.palette_animations.size() == 1 && room.palette_animations[0].steps.empty() && room.palette_animations[0].StepCount() == 3);
        }
        // Refused, naming the file
        const std::string one = "steps: [[\"#010203\"]]\n";
        for (const char* slots : {"[255]", "[70, 70]", "[-1]"})
        {
            CheckRefused(open("MyLava", slots, one)->GetRoomsError(), effects, release + ": slots " + slots);
        }
        CheckRefused(open("LavaPaletteRotation", "[8, 9, 70]", one)->GetRoomsError(), effects, release + ": an own colour in the lava's table");
        const auto refused = [&](const std::string& slots, const std::string& steps, const std::string& what)
        {
            const auto assets = open("MyLava", slots, steps);
            CheckRefused(Thrown([&] { assets->GetRoom(LAVA_ROOM); }), mine, release + ": " + what);
        };
        refused("[70, 71]", one, "a step of one colour for two own slots");
        refused("[8]", "steps: [[\"#01020380\"]]\n", "alpha in a colour of the code's");
        refused("[70]", "steps: [[\"#0102\"]]\n", "an own colour that isn't one");
        refused("[70]", one + "own_colours: [\"#010203\"]\n", "own_colours in a file of steps");
    }

    void OwnColourCases(const std::string& release, const std::string& zip)
    {
        const auto base = ArchiveOverlay::Open(zip);
        const std::string room_pal = "RoomPal01";
        const std::string room_path = "graphics/palettes/" + room_pal + ".yaml";
        const std::string room_text = ReadText(zip, room_path);
        const PaletteLine vanilla = base->ReadPaletteLine(room_pal, 2, 14, "a room palette", true);
        CHECK_MSG(vanilla.own.Empty(), release + ": vanilla " + room_pal + " has no own colours");

        // Read as authored, consecutive from 64; the words unchanged
        {
            const auto assets = ArchiveOverlay::Open(zip, {{room_path, With(room_text, "own_colours: [\"#5A3B12\", \"#C0E0FF80\", \"#ffffff\"]")}});
            const PaletteLine line = assets->ReadPaletteLine(room_pal, 2, 14, "a room palette", true);
            CHECK_MSG(line.words == vanilla.words, release + ": own colours leave the words");
            CHECK_MSG(line.own.set.count() == 3 && line.own.Has(64) && line.own.Has(65) && line.own.Has(66), release + ": consecutive from 64");
            CHECK(line.own.rgba[64] == 0x5A3B12FFu && line.own.rgba[65] == 0xC0E0FF80u && line.own.rgba[66] == 0xFFFFFFFFu);
            CHECK_MSG(Thrown([&] { assets->ReadPaletteLine(room_pal, 2, 14, "a room palette", false); }).find(room_path) != std::string::npos,
                      release + ": refused where the line isn't drawn with them");
            CHECK_MSG(assets->GetRoomsError().empty(), release + ": the rooms read: " + assets->GetRoomsError());
            std::array<uint16_t, 16> words{};
            CHECK_MSG(Thrown([&] { words = assets->GetRoom(1).palette.words; }).empty(), release + ": a room reads");
            CHECK_MSG(words == base->GetRoom(1).palette.words, release + ": room 1's words unchanged");
            CHECK_MSG(assets->GetPalette(room_pal) == base->GetPalette(room_pal), release + ": GetPalette's words unchanged");
        }
        {
            const auto assets =
                ArchiveOverlay::Open(zip, {{room_path, With(room_text, "own_slots: [254, 70]\nown_colours: [\"#00000000\", \"#102030\"]")}});
            const PaletteLine line = assets->ReadPaletteLine(room_pal, 2, 14, "a room palette", true);
            CHECK_MSG(line.own.set.count() == 2 && line.own.Has(254) && line.own.rgba[254] == 0 && line.own.rgba[70] == 0x102030FFu,
                      release + ": own_slots, alpha 0 a colour");
        }
        {
            std::string many = "own_colours: [";
            for (int i = 64; i <= 254; ++i)
            {
                many += std::string(i > 64 ? ", " : "") + "\"#010203\"";
            }
            const auto assets = ArchiveOverlay::Open(zip, {{room_path, With(room_text, many + "]")}});
            CHECK_MSG(assets->ReadPaletteLine(room_pal, 2, 14, "a room palette", true).own.set.count() == 191, release + ": 191 own colours");
            const auto over = ArchiveOverlay::Open(zip, {{room_path, With(room_text, many + ", \"#000000\"]")}});
            CheckRefused(Thrown([&] { over->ReadPaletteLine(room_pal, 2, 14, "a room palette", true); }), room_path, release + ": 192 own colours");
        }
        // Refused, naming the file
        for (const auto& [lines, what] : std::vector<std::pair<std::string, std::string>>{
                 {"own_slots: [63]\nown_colours: [\"#000000\"]", "own slot 63"},
                 {"own_slots: [255]\nown_colours: [\"#000000\"]", "own slot 255"},
                 {"own_slots: [15]\nown_colours: [\"#000000\"]", "own slot 15"},
                 {"own_slots: [70, 70]\nown_colours: [\"#000000\", \"#000000\"]", "an own slot twice"},
                 {"own_slots: [70, 71]\nown_colours: [\"#000000\"]", "a count mismatch"},
                 {"own_colours: [\"#12345\"]", "5 digits"},
                 {"own_colours: [\"#1234567\"]", "7 digits"},
                 {"own_colours: [\"#GG0000\"]", "bad hex"},
                 {"own_colours: [\"102030\"]", "no #"},
                 {"own_colours: \"#102030\"", "not a list"},
                 {"own_colours: []", "an empty list"},
                 {"own_slots: [70]", "own_slots alone"},
                 {"own_slots: [x]\nown_colours: [\"#000000\"]", "own_slots not numbers"},
                 {"own_steps: []", "an unknown key"}})
        {
            const auto assets = ArchiveOverlay::Open(zip, {{room_path, With(room_text, lines)}});
            CheckRefused(Thrown([&] { assets->ReadPaletteLine(room_pal, 2, 14, "a room palette", true); }), room_path, release + ": " + what);
        }
        // A room with a refused palette doesn't load, naming the file
        {
            const auto assets = ArchiveOverlay::Open(zip, {{room_path, With(room_text, "own_slots: [16]\nown_colours: [\"#000000\"]")}});
            std::string error;
            for (std::size_t r = 0; r < base->GetRoomCount() && error.empty(); ++r)
            {
                if (base->GetRoom(static_cast<uint16_t>(r)).info.palette == room_pal)
                {
                    error = Thrown([&] { assets->GetRoom(static_cast<uint16_t>(r)); });
                }
            }
            CheckRefused(error, room_path, release + ": a room drawn with it");
        }

        // Own colours in the palettes that aren't drawn with them
        const std::string own = "own_colours: [\"#102030\"]";
        {
            const std::string path = "graphics/palettes/ProjectilePalette1_0.yaml";
            const auto assets = ArchiveOverlay::Open(zip, {{path, With(ReadText(zip, path), own)}});
            CheckRefused(Thrown([&] { assets->GetProjectilePalettes(); }), path, release + ": the projectiles' palette");
        }
        if (ZipFiles(zip).Size("graphics/palettes/ProjectilePalette2.yaml"))
        {
            const std::string path = "graphics/palettes/ProjectilePalette2.yaml";
            const auto assets = ArchiveOverlay::Open(zip, {{path, With(ReadText(zip, path), own)}});
            CheckRefused(Thrown([&] { assets->GetProjectilePalette2(); }), path, release + ": LoadPal3Low's palette");
        }
        {
            const std::string path = "graphics/palettes/KazaltWarpPalette.yaml";
            const auto assets = ArchiveOverlay::Open(zip, {{path, With(ReadText(zip, path), own)}});
            CheckRefused(assets->GetRoomsError(), path, release + ": the Nole warp's palette");
        }
        {
            const std::string path = "graphics/palettes/LavaPaletteRotation.yaml";
            const auto assets = ArchiveOverlay::Open(zip, {{path, With(ReadText(zip, path), "own_slots: [64]\n" + own)}});
            std::string error;
            for (std::size_t r = 0; r < base->GetRoomCount() && error.empty(); ++r)
            {
                const RoomGraphics room = base->GetRoom(static_cast<uint16_t>(r));
                for (const RoomPaletteAnimation& animation : room.palette_animations)
                {
                    if (animation.name == "LavaPaletteRotation" && error.empty())
                    {
                        error = Thrown([&] { assets->GetRoom(static_cast<uint16_t>(r)); });
                    }
                }
            }
            CheckRefused(error, path, release + ": the lava's palette");
        }
        // Allowed in the palettes of the lines drawn with them
        {
            const std::string player = "graphics/palettes/DefaultPlayerPal.yaml";
            const std::string status = "graphics/palettes/StatusBarPal.yaml";
            const std::string low = "graphics/palettes/LowSpritePal001.yaml";
            const std::string high = "graphics/palettes/HiSpritePal001.yaml";
            const auto assets = ArchiveOverlay::Open(zip, {{player, With(ReadText(zip, player), own)},
                                                           {status, With(ReadText(zip, status), own)},
                                                           {low, With(ReadText(zip, low), own)},
                                                           {high, With(ReadText(zip, high), own)}});
            CHECK_MSG(assets->GetPlayerPalette().words == base->GetPlayerPalette().words, release + ": the player's palette reads, words unchanged");
            CHECK_MSG(assets->GetStatusBarPalette() == base->GetStatusBarPalette(), release + ": the status bar's palette reads");
            CHECK_MSG(assets->GetEntitiesError().empty() && assets->GetEntityTypes().size() == base->GetEntityTypes().size(),
                      release + ": the sprite palettes read: " + assets->GetEntitiesError());
        }

        Composition(release, zip, *base);
        Animations(release, zip, *base);

        // GetPalette in the order of the slots the file lists
        {
            const std::string path = "graphics/palettes/StatusBarPal.yaml";
            const std::vector<uint16_t> words = base->GetPalette("StatusBarPal");
            CHECK_MSG(words.size() == 5, release + ": StatusBarPal has 5 colours");
            std::string text = "slots: [14, 13, 12, 11, 10]\ncolours: [";
            for (std::size_t i = words.size(); i-- > 0;)
            {
                char cell[16];
                std::snprintf(cell, sizeof cell, "\"#%02X%02X%02X\"", (words[i] & 0xE) * 18, ((words[i] >> 4) & 0xE) * 18, ((words[i] >> 8) & 0xE) * 18);
                text += std::string(i + 1 < words.size() ? ", " : "") + cell;
            }
            const auto assets = ArchiveOverlay::Open(zip, {{path, text + "]\n"}});
            CHECK_MSG(assets->GetPalette("StatusBarPal") == words, release + ": GetPalette honours slots");
            CHECK_MSG(assets->GetStatusBarPalette() == base->GetStatusBarPalette(), release + ": the status bar's palette honours slots");
            const auto twice = ArchiveOverlay::Open(zip, {{path, "slots: [10, 10]\ncolours: [\"#000000\", \"#000000\"]\n"}});
            CheckRefused(Thrown([&] { twice->GetPalette("StatusBarPal"); }), path, release + ": GetPalette: a slot twice");
            const auto wide = ArchiveOverlay::Open(zip, {{path, "slots: [16]\ncolours: [\"#000000\"]\n"}});
            CheckRefused(Thrown([&] { wide->GetPalette("StatusBarPal"); }), path, release + ": GetPalette: slot 16");
        }
    }

    void Run(const std::string& release, const std::string& archive)
    {
        std::printf("%s: %s\n", release.c_str(), archive.c_str());
        const auto assets = OpenAssetSource(archive);
        const std::string path = (std::filesystem::path(golden_dir) / ("palette_words_" + Lower(release) + ".txt")).string();
        const auto read = ReadAll(*assets);
        if (!write_golden)
        {
            OwnColourCases(release, archive);
        }
        if (write_golden)
        {
            std::ofstream out(path);
            out << "# asset_palette_test's golden: every palette the engine reads, as Genesis words (tests/limits/AssetPalettes.cpp)\n";
            for (const auto& [key, words] : read)
            {
                out << key << ": " << (words.rfind(REFUSED, 0) == 0 ? REFUSED : words) << '\n';
            }
            CHECK_MSG(static_cast<bool>(out), "written: " + path);
            std::printf("  %zu palettes written to %s\n", read.size(), path.c_str());
            return;
        }
        std::map<std::string, std::string> golden;
        std::ifstream in(path);
        std::string line;
        while (std::getline(in, line))
        {
            const auto colon = line.find(": ");
            if (line.empty() || line[0] == '#' || colon == std::string::npos)
            {
                continue;
            }
            golden[line.substr(0, colon)] = line.substr(colon + 2);
        }
        CHECK_MSG(!golden.empty(), "golden file read: " + path);
        std::size_t same = 0;
        for (const auto& [key, words] : read)
        {
            const auto found = golden.find(key);
            const bool equal = found != golden.end() &&
                               (found->second == words || (found->second == REFUSED && words.rfind(REFUSED, 0) == 0));
            CHECK_MSG(equal, release + " " + key + ": " + words + (found == golden.end() ? " (not in the golden file)" : " vs " + found->second));
            same += equal ? 1 : 0;
        }
        CHECK_MSG(golden.size() == read.size(), release + ": " + std::to_string(read.size()) + " palettes read, " +
                                                    std::to_string(golden.size()) + " in the golden file");
        std::printf("  %zu of %zu palettes as the golden file's\n", same, read.size());
    }
}

int main(int argc, char* argv[])
{
    std::vector<std::pair<std::string, std::string>> archives;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--golden" && i + 1 < argc)
        {
            golden_dir = argv[++i];
        }
        else if (arg == "--write")
        {
            write_golden = true;
        }
        else if (const auto eq = arg.find('='); eq != std::string::npos)
        {
            archives.emplace_back(arg.substr(0, eq), arg.substr(eq + 1));
        }
        else
        {
            std::fprintf(stderr, "usage: asset_palette_test --golden DIR [--write] RELEASE=ARCHIVE...\n");
            return 2;
        }
    }
    if (golden_dir.empty() || archives.empty())
    {
        std::fprintf(stderr, "usage: asset_palette_test --golden DIR [--write] RELEASE=ARCHIVE...\n");
        return 2;
    }
    for (const auto& [release, archive] : archives)
    {
        try
        {
            Run(release, archive);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, release + ": " + e.what());
        }
    }
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
