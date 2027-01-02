// screen_pictures_test: liblandstalker's composition of the static screens' pictures
// (ScreenPictures, written to the archive by AssetExport::ExportScreenPictures as
// graphics/pictures/*.png + .yaml and screens/layout.yaml), the static screens' palettes and the
// title's blue fade in the archive, and the JP Sega logo section's end, on the user's ROMs and
// disassembly (design.v2.checked.md §4.1, §5.2), each release:
// - the eight pictures, and the screens' palettes, from the retail ROM and from the disassembly are
//   the same;
// - each picture's size, position and slots: IslandMap 0-31 and never 16·k but 0, SegaLogo 0-6,
//   ClimaxLogo 0-3, TitleLogo and Title3 lines 0-1, the sheets' frames;
// - an independent composition, written here with plain loops over GraphicsData's tiles and maps
//   from the rules as the code's comments state them (the island map's & $3FF, FG over BG, the
//   title's whole-word re-index, the rectangles and JP's move), equals the composer's, pixel for
//   pixel, and equals the exported PNG as the engine decodes it (DecodeIndexedPng);
// - the pictures' YAML and screens/layout.yaml say what the composer composed;
// - each picture's golden hash (tests/screens/data/screen_pictures.txt), so a change is seen;
// - each screen's pictures on its own: one whose code isn't known, or with a cell past its tileset, leaves
//   the others theirs, in the files and the layout;
// - no priority bit in Title1Map or Title2Map, and the composer refuses one, naming the picture,
//   where two planes meet (a single plane's is drawn);
// - the nine palettes and the blue fade's step table (one colour a step) in the archive, from the
//   ROM's palettes; the blue fade at 20 and 40 colours too;
// - the Sega logo's data section ends where the release's DisplayLithograph starts (JP's ended 16
//   bytes into it), and where its tiles end.
//
// The code's values the composer applies are passed in here per release, from the disassembly's
// code (PictureCode.h: titlesetup.asm's rectangles, segalogo1.asm's rows...): ScreenRules reads
// them from the code itself, and screen_rules_read_test checks that it reads these.
//
//   screen_pictures_test DISASSEMBLY_DIR ROM_DIR [--golden-out FILE] [--dump DIR]
//
// DISASSEMBLY_DIR holds the disassembly's builds (landstalker_<release>.asm, .bin and .lst) for us,
// eur, de, fr, jp and beta; ROM_DIR the retail ROMs, landstalker_<release>.bin. Each is checked by
// md5 first (tests/screens/ReleaseData.h). --golden-out writes the hashes found; --dump writes each release's pictures,
// palettes and layout as the archive has them. Nothing else is written. Exits 1 if a check fails.

#include "../collision/Check.h"
#include "PictureCode.h"
#include "ReleaseData.h"

#include "IndexedPng.h"

#include <landstalker/2d_maps/Tilemap2DRLE.h>
#include <landstalker/main/AssetExport.h>
#include <landstalker/main/GameData.h>
#include <landstalker/main/GraphicsData.h>
#include <landstalker/main/Rom.h>
#include <landstalker/main/RomLabels.h>
#include <landstalker/main/ScreenPictures.h>
#include <landstalker/palettes/Palette.h>
#include <landstalker/tileset/Tileset.h>

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    using Landstalker::GraphicsData;
    using Landstalker::Palette;
    using Landstalker::Rom;
    using Landstalker::ScreenPictures;
    using Landstalker::Tilemap2D;
    using Landstalker::Tileset;
    using Code = ScreenPictures::Code;
    using Screen = ScreenPictures::Screen;
    namespace G = Landstalker::RomLabels::Graphics;
    using screens_test::CodeFor;
    using screens_test::Is;
    using screens_test::Release;

    const std::vector<std::string> PICTURES = { "IslandMap", "MapDots", "MapFriday", "Lithograph", "SegaLogo", "ClimaxLogo", "TitleLogo", "Title3" };

    std::string Where(const Release& r, const std::string& what)
    {
        return std::string(r.name) + ": " + what;
    }

    // ---- The independent composition: plain loops over the tiles and maps, as the code's comments
    // state the rules

    struct Image
    {
        int width = 0;
        int height = 0;
        std::vector<uint8_t> pixels;
        uint8_t& at(int x, int y) { return pixels[static_cast<std::size_t>(y) * width + x]; }
    };

    Image Blank(int width, int height)
    {
        return Image{ width, height, std::vector<uint8_t>(static_cast<std::size_t>(width) * height, 0) };
    }

    const Tileset& Tiles(const GraphicsData& gd, const std::string& name)
    {
        return *gd.GetAllTilesets().at(name)->GetData();
    }

    const Tilemap2D& Map(const GraphicsData& gd, const std::string& name)
    {
        return *gd.GetMap(name)->GetData();
    }

    // Colour of pixel (x, y) of tile index of a tileset of 8x8 tiles, flipped as asked
    uint8_t Pixel(const Tileset& tiles, int index, int x, int y, bool hflip = false, bool vflip = false)
    {
        const auto pixels = tiles.GetTile(Landstalker::Tile(Landstalker::TileAttributes(), static_cast<uint16_t>(index)));
        return pixels[(vflip ? 7 - y : y) * 8 + (hflip ? 7 - x : x)];
    }

    // A map's cell drawn into the image at (x0, y0) (pixels): pixels of colour c != 0 become 16·line + c
    void Draw(Image& image, const Tileset& tiles, int index, int x0, int y0, int line, bool hflip, bool vflip)
    {
        for (int y = 0; y < 8; ++y)
        {
            for (int x = 0; x < 8; ++x)
            {
                const uint8_t c = Pixel(tiles, index, x, y, hflip, vflip);
                if (c != 0)
                {
                    image.at(x0 + x, y0 + y) = static_cast<uint8_t>(16 * line + c);
                }
            }
        }
    }

    // _reindexTilemap: (word & $3FF) - $100, flips dropped; BG (line 1) behind FG (line 0), both 40x25
    Image RefIslandMap(const GraphicsData& gd)
    {
        const Tilemap2D& fg = Map(gd, G::ISLAND_MAP_FG_MAP);
        const Tilemap2D& bg = Map(gd, G::ISLAND_MAP_BG_MAP);
        Image image = Blank(static_cast<int>(fg.GetWidth()) * 8, static_cast<int>(fg.GetHeight()) * 8);
        const auto index = [](const Tilemap2D& m, int x, int y)
        {
            const int word = (m.GetTile(x, y).GetIndex() + 0x100) & 0x7FF; // The word's tile bits as stored
            return (word & 0x3FF) - 0x100;
        };
        for (int y = 0; y < static_cast<int>(bg.GetHeight()); ++y)
        {
            for (int x = 0; x < static_cast<int>(bg.GetWidth()); ++x)
            {
                Draw(image, Tiles(gd, G::ISLAND_MAP_BG_TILES), index(bg, x, y), x * 8, y * 8, 1, false, false);
            }
        }
        for (int y = 0; y < static_cast<int>(fg.GetHeight()); ++y)
        {
            for (int x = 0; x < static_cast<int>(fg.GetWidth()); ++x)
            {
                Draw(image, Tiles(gd, G::ISLAND_MAP_FG_TILES), index(fg, x, y), x * 8, y * 8, 0, false, false);
            }
        }
        return image;
    }

    // MapDots: one tile a frame, line 1 ($2001)
    Image RefDots(const GraphicsData& gd)
    {
        const Tileset& tiles = Tiles(gd, G::ISLAND_MAP_DOTS);
        Image image = Blank(static_cast<int>(tiles.GetTileCount()) * 8, 8);
        for (int f = 0; f < static_cast<int>(tiles.GetTileCount()); ++f)
        {
            Draw(image, tiles, f, f * 8, 0, 1, false, false);
        }
        return image;
    }

    // MapFriday: liblandstalker's 16x16 blocks (Block 2x2) are the frames, line 2 ($4005)
    Image RefFriday(const GraphicsData& gd)
    {
        const Tileset& tiles = Tiles(gd, G::ISLAND_MAP_FRIDAY);
        Image image = Blank(static_cast<int>(tiles.GetTileCount()) * 16, 16);
        for (int f = 0; f < static_cast<int>(tiles.GetTileCount()); ++f)
        {
            const auto block = tiles.GetTile(Landstalker::Tile(Landstalker::TileAttributes(), static_cast<uint16_t>(f)));
            for (int y = 0; y < 16; ++y)
            {
                for (int x = 0; x < 16; ++x)
                {
                    const uint8_t c = block[y * 16 + x];
                    image.at(f * 16 + x, y) = c ? static_cast<uint8_t>(32 + c) : 0;
                }
            }
        }
        return image;
    }

    // The map's cells as GetTile gives them (index less the map's base), each drawn at its place
    Image RefSinglePlane(const GraphicsData& gd, const std::string& tiles_name, const std::string& map_name)
    {
        const Tilemap2D& map = Map(gd, map_name);
        Image image = Blank(static_cast<int>(map.GetWidth()) * 8, static_cast<int>(map.GetHeight()) * 8);
        for (int y = 0; y < static_cast<int>(map.GetHeight()); ++y)
        {
            for (int x = 0; x < static_cast<int>(map.GetWidth()); ++x)
            {
                const auto t = map.GetTile(x, y);
                const auto& a = t.Attributes();
                Draw(image, Tiles(gd, tiles_name), t.GetIndex(), x * 8, y * 8, 0,
                    a.getAttribute(Landstalker::TileAttributes::Attribute::ATTR_HFLIP),
                    a.getAttribute(Landstalker::TileAttributes::Attribute::ATTR_VFLIP));
            }
        }
        return image;
    }

    // Tiles 1..48 (the tileset's 0..47) in order, 12 a row, 4 rows
    Image RefSega(const GraphicsData& gd)
    {
        Image image = Blank(96, 32);
        for (int i = 0; i < 48; ++i)
        {
            Draw(image, Tiles(gd, G::SEGA_LOGO_TILES), i, (i % 12) * 8, (i / 12) * 8, 0, false, false);
        }
        return image;
    }

    // Title1 (line 0, cell (2, 3)) over Title2 (line 1, cell (2, 1)): the picture from cell (2, 1)
    Image RefTitleLogo(const GraphicsData& gd)
    {
        const Tilemap2D& t1 = Map(gd, G::TITLE_1_MAP);
        const Tilemap2D& t2 = Map(gd, G::TITLE_2_MAP);
        const int width = std::max(static_cast<int>(t1.GetWidth()), static_cast<int>(t2.GetWidth()));
        const int height = std::max(2 + static_cast<int>(t1.GetHeight()), static_cast<int>(t2.GetHeight()));
        Image image = Blank(width * 8, height * 8);
        using A = Landstalker::TileAttributes::Attribute;
        for (int y = 0; y < static_cast<int>(t2.GetHeight()); ++y)
        {
            for (int x = 0; x < static_cast<int>(t2.GetWidth()); ++x)
            {
                const auto t = t2.GetTile(x, y);
                Draw(image, Tiles(gd, G::TITLE_2_TILES), t.GetIndex(), x * 8, y * 8, 1, t.Attributes().getAttribute(A::ATTR_HFLIP),
                    t.Attributes().getAttribute(A::ATTR_VFLIP));
            }
        }
        for (int y = 0; y < static_cast<int>(t1.GetHeight()); ++y)
        {
            for (int x = 0; x < static_cast<int>(t1.GetWidth()); ++x)
            {
                const auto t = t1.GetTile(x, y);
                Draw(image, Tiles(gd, G::TITLE_1_TILES), t.GetIndex(), x * 8, (y + 2) * 8, 0, t.Attributes().getAttribute(A::ATTR_HFLIP),
                    t.Attributes().getAttribute(A::ATTR_VFLIP));
            }
        }
        return image;
    }

    // Title3Map, line 0; line 1 in each rectangle; then JP's block of 17x5 cells from (19, 14) to
    // (17, 13), copied forward row by row, lines and all
    Image RefTitle3(const GraphicsData& gd, const Release& r)
    {
        const Tilemap2D& map = Map(gd, G::TITLE_3_MAP);
        const int w = static_cast<int>(map.GetWidth());
        const int h = static_cast<int>(map.GetHeight());
        struct C
        {
            Landstalker::Tile tile;
            int line = 0;
        };
        std::vector<C> cells;
        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x)
            {
                cells.push_back({ map.GetTile(x, y), 0 });
            }
        }
        for (const auto& rect : CodeFor(r).rectangles)
        {
            for (int y = rect.y; y < rect.y + rect.height; ++y)
            {
                for (int x = rect.x; x < rect.x + rect.width; ++x)
                {
                    cells[y * w + x].line = 1;
                }
            }
        }
        if (Is(r, { "jp" }))
        {
            for (int y = 0; y < 5; ++y)
            {
                for (int x = 0; x < 17; ++x)
                {
                    cells[(13 + y) * w + 17 + x] = cells[(14 + y) * w + 19 + x];
                }
            }
        }
        Image image = Blank(w * 8, h * 8);
        using A = Landstalker::TileAttributes::Attribute;
        for (int i = 0; i < w * h; ++i)
        {
            const auto& c = cells[i];
            Draw(image, Tiles(gd, G::TITLE_3_TILES), c.tile.GetIndex(), (i % w) * 8, (i / w) * 8, c.line,
                c.tile.Attributes().getAttribute(A::ATTR_HFLIP), c.tile.Attributes().getAttribute(A::ATTR_VFLIP));
        }
        return image;
    }

    Image Reference(const GraphicsData& gd, const Release& r, const std::string& name)
    {
        if (name == "IslandMap") return RefIslandMap(gd);
        if (name == "MapDots") return RefDots(gd);
        if (name == "MapFriday") return RefFriday(gd);
        if (name == "Lithograph") return RefSinglePlane(gd, G::LITHOGRAPH_TILES, G::LITHOGRAPH_MAP);
        if (name == "SegaLogo") return RefSega(gd);
        if (name == "ClimaxLogo") return RefSinglePlane(gd, G::CLIMAX_LOGO_TILES, G::CLIMAX_LOGO_MAP);
        if (name == "TitleLogo") return RefTitleLogo(gd);
        return RefTitle3(gd, r);
    }

    // ---- What each picture is

    struct Expected
    {
        int width, height, x, y;
        int frames;   // 0: not a sheet
        int max_slot; // Its pixels' highest slot
    };

    Expected ExpectedFor(const Release& r, const std::string& name)
    {
        const bool lower_sega = Is(r, { "jp", "fr", "de" });
        if (name == "IslandMap") return { 320, 200, 0, 24, 0, 31 };
        if (name == "MapDots") return { 32, 8, 0, 0, 4, 31 };
        if (name == "MapFriday") return { 32, 16, 0, 0, 2, 47 };
        if (name == "Lithograph") return { 80, 112, 120, 40, 0, 15 };
        if (name == "SegaLogo") return { 96, 32, 112, lower_sega ? 80 : 96, 0, 6 };
        if (name == "ClimaxLogo") return { 176, 64, 64, 64, 0, 3 };
        if (name == "TitleLogo") return { 280, 128, 16, 8, 0, 31 };
        return { 320, Is(r, { "us", "eur" }) ? 208 : 224, 0, 0, 0, 31 };
    }

    uint64_t Hash(int width, int height, const std::vector<uint8_t>& pixels)
    {
        uint64_t h = 1469598103934665603ULL;
        const auto add = [&h](uint8_t b)
        {
            h ^= b;
            h *= 1099511628211ULL;
        };
        for (int i = 0; i < 4; ++i)
        {
            add(static_cast<uint8_t>(width >> (8 * i)));
        }
        for (int i = 0; i < 4; ++i)
        {
            add(static_cast<uint8_t>(height >> (8 * i)));
        }
        for (const uint8_t p : pixels)
        {
            add(p);
        }
        return h;
    }

    std::string HashText(uint64_t h)
    {
        char text[17];
        std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(h));
        return text;
    }

    // tests/screens/data/screen_pictures.txt: "<release> <picture> <width>x<height> <hash>"
    std::map<std::string, std::string> ReadGolden(const std::filesystem::path& path)
    {
        std::map<std::string, std::string> golden;
        std::ifstream in(path);
        std::string line;
        while (std::getline(in, line))
        {
            if (line.empty() || line[0] == '#')
            {
                continue;
            }
            std::istringstream fields(line);
            std::string release, picture, size, hash;
            if (fields >> release >> picture >> size >> hash)
            {
                golden[release + " " + picture] = size + " " + hash;
            }
        }
        return golden;
    }

    using Files = std::map<std::string, std::vector<uint8_t>>;

    Files Export(const ScreenPictures& pictures)
    {
        Files files;
        Landstalker::AssetExport::ExportScreenPictures(pictures, [&](const std::string& path, const std::vector<uint8_t>& data)
        {
            CHECK_MSG(files.emplace(path, data).second, path + " written once");
        });
        return files;
    }

    std::string Text(const std::vector<uint8_t>& bytes)
    {
        return std::string(bytes.begin(), bytes.end());
    }

    std::string StrSize(int w, int h)
    {
        return " is " + std::to_string(w) + "x" + std::to_string(h);
    }

    // The composer's pictures from both sources are the same
    void CheckSame(const Release& r, const ScreenPictures& a, const ScreenPictures& b)
    {
        for (const auto& name : PICTURES)
        {
            const auto& pa = a.Get(name);
            const auto& pb = b.Get(name);
            CHECK_MSG(pa.width == pb.width && pa.height == pb.height && pa.pixels == pb.pixels && pa.x == pb.x && pa.y == pb.y &&
                pa.frame_count == pb.frame_count && pa.preview == pb.preview && pa.cells.size() == pb.cells.size(),
                Where(r, name + " is the same from the ROM and the disassembly"));
        }
        CHECK_MSG(a.GetLayoutYaml() == b.GetLayoutYaml(), Where(r, "the layout is the same from the ROM and the disassembly"));
    }

    // The screens' palettes and the blue fade are the same from both (JP's Title3PaletteHighlight was
    // read through an address 2 bytes off)
    void CheckSamePalettes(const Release& r, const GraphicsData& a, const GraphicsData& b)
    {
        const auto pa = a.GetAllPalettes();
        const auto pb = b.GetAllPalettes();
        for (const char* name : { "IslandMapFgPal", "IslandMapBgPal", "InitialPlayerPal", "LithographPalette", "SegaLogoPalette",
            "ClimaxLogoPalette", "Title3Palette", "Title3PaletteHighlight", "TitlePaletteYellowFade", "TitlePaletteBlueFade" })
        {
            CHECK_MSG(*pa.at(name)->GetData() == *pb.at(name)->GetData(), Where(r, std::string(name) + " is the same from the ROM and the disassembly"));
        }
    }

    void CheckPicture(const Release& r, const GraphicsData& gd, const ScreenPictures& pictures, const Files& files, const std::string& name)
    {
        const auto& p = pictures.Get(name);
        const Expected e = ExpectedFor(r, name);
        CHECK_MSG(p.width == e.width && p.height == e.height, Where(r, name + StrSize(p.width, p.height)));
        if (e.frames == 0)
        {
            CHECK_MSG(p.x == e.x && p.y == e.y, Where(r, name + " at (" + std::to_string(p.x) + ", " + std::to_string(p.y) + ")"));
        }
        CHECK_MSG(p.frame_count == e.frames, Where(r, name + " frames"));
        if (e.frames > 0)
        {
            CHECK_MSG(p.cell_width * p.frame_count == p.width && p.cell_height == p.height, Where(r, name + "'s frames fill it"));
        }
        // Slots
        const uint8_t highest = *std::max_element(p.pixels.begin(), p.pixels.end());
        CHECK_MSG(highest <= e.max_slot, Where(r, name + " uses slot " + std::to_string(highest)));
        if (name == "IslandMap" || name == "TitleLogo" || name == "Title3")
        {
            // Colour 0 of a line is never drawn: only the planes' common transparency is 0
            CHECK_MSG(std::none_of(p.pixels.begin(), p.pixels.end(), [](uint8_t v) { return v != 0 && v % 16 == 0; }),
                Where(r, name + " has no pixel 16·k but 0"));
            std::set<int> lines;
            for (const uint8_t v : p.pixels)
            {
                if (v)
                {
                    lines.insert(v / 16);
                }
            }
            CHECK_MSG(lines == std::set<int>({ 0, 1 }), Where(r, name + " uses lines 0 and 1"));
        }
        if (name == "MapDots")
        {
            CHECK_MSG(std::all_of(p.pixels.begin(), p.pixels.end(), [](uint8_t v) { return v == 0 || (v > 16 && v < 32); }),
                Where(r, "MapDots are line 1"));
        }
        if (name == "MapFriday")
        {
            CHECK_MSG(std::all_of(p.pixels.begin(), p.pixels.end(), [](uint8_t v) { return v == 0 || (v > 32 && v < 48); }),
                Where(r, "MapFriday is line 2"));
        }
        CHECK_MSG(highest > 0, Where(r, name + " has pixels"));

        // The independent composition
        const Image ref = Reference(gd, r, name);
        const bool same = ref.width == p.width && ref.height == p.height && ref.pixels == p.pixels;
        CHECK_MSG(same, Where(r, name + " is composed as the code's rules say"));
        if (!same && ref.width == p.width && ref.height == p.height)
        {
            for (std::size_t i = 0; i < ref.pixels.size(); ++i)
            {
                if (ref.pixels[i] != p.pixels[i])
                {
                    std::printf("  %s %s: first difference at (%d, %d): %d, the composer's %d\n", r.name, name.c_str(),
                        static_cast<int>(i % p.width), static_cast<int>(i / p.width), ref.pixels[i], p.pixels[i]);
                    break;
                }
            }
        }

        // The cells say what the pixels are: a cell's drawn pixels are its line's (where one plane
        // shows: a sheet, or a picture of one plane)
        const bool one_plane = e.frames > 0 || std::all_of(p.cells.begin(), p.cells.end(), [](const auto& c) { return c.layer == 0; });
        bool lines_ok = !p.cells.empty();
        for (const auto& cell : p.cells)
        {
            for (int y = 0; one_plane && y < 8; ++y)
            {
                for (int x = 0; x < 8; ++x)
                {
                    const uint8_t v = p.pixels[static_cast<std::size_t>(cell.y + y) * p.width + cell.x + x];
                    lines_ok = lines_ok && (v == 0 || v / 16 == cell.line);
                }
            }
        }
        CHECK_MSG(lines_ok, Where(r, name + "'s cells give its pixels' lines"));

        // The archive's files: the PNG as the engine decodes it, and the YAML
        const auto png = files.find("graphics/pictures/" + name + ".png");
        const auto yaml = files.find("graphics/pictures/" + name + ".yaml");
        CHECK_MSG(png != files.end() && yaml != files.end(), Where(r, name + "'s PNG and YAML are written"));
        if (png == files.end() || yaml == files.end())
        {
            return;
        }
        const IndexedPng decoded = DecodeIndexedPng(png->second, name);
        CHECK_MSG(static_cast<int>(decoded.width) == p.width && static_cast<int>(decoded.height) == p.height && decoded.bit_depth == 8 &&
            decoded.pixels == p.pixels, Where(r, name + "'s PNG holds its slots"));
        // Its palette shows each slot's word, 30 a step of a channel (white 210)
        bool colours = decoded.palette.size() == p.preview.size();
        for (std::size_t i = 0; colours && i < p.preview.size(); ++i)
        {
            const uint32_t word = p.preview[i];
            colours = decoded.palette[i] >> 8 == ((word >> 1 & 7) * 30 << 16 | (word >> 5 & 7) * 30 << 8 | (word >> 9 & 7) * 30);
        }
        CHECK_MSG(colours, Where(r, name + "'s PNG's colours"));
        const YAML::Node node = YAML::Load(Text(yaml->second));
        CHECK_MSG(node["colours"].as<std::string>() == "slots" && node["transparent"].as<int>() == 0 && node["pixel_scale"].as<int>() == 1 &&
            node["origin"].size() == 2 && node["fade_with"].as<int>() == p.fade_with, Where(r, name + "'s YAML"));
        if (e.frames > 0)
        {
            CHECK_MSG(node["cell_width"].as<int>() == p.cell_width && node["cell_height"].as<int>() == p.cell_height &&
                node["frame_count"].as<int>() == e.frames, Where(r, name + "'s YAML gives its frames"));
        }
        else
        {
            CHECK_MSG(!node["frame_count"], Where(r, name + "'s YAML has no frames"));
        }
    }

    void CheckLayout(const Release& r, const ScreenPictures& pictures, const Files& files)
    {
        const auto it = files.find("screens/layout.yaml");
        CHECK_MSG(it != files.end(), Where(r, "screens/layout.yaml is written"));
        if (it == files.end())
        {
            return;
        }
        const YAML::Node layout = YAML::Load(Text(it->second));
        const auto placed = [&](const YAML::Node& list, const std::string& name)
        {
            const auto& p = pictures.Get(name);
            const Expected e = ExpectedFor(r, name);
            return list.IsSequence() && list.size() == 1 && list[0]["name"].as<std::string>() == name &&
                   list[0]["at"][0].as<int>() == e.x && list[0]["at"][1].as<int>() == e.y && p.x == e.x && p.y == e.y;
        };
        for (const char* screen : { "islandmap", "lithograph", "sega", "climax", "title" })
        {
            CHECK_MSG(layout[screen]["frame"][0].as<int>() == 320 && layout[screen]["frame"][1].as<int>() == 224,
                Where(r, std::string(screen) + "'s frame is 320x224"));
        }
        CHECK_MSG(placed(layout["islandmap"]["pictures"], "IslandMap"), Where(r, "layout: IslandMap"));
        CHECK_MSG(layout["islandmap"]["sprites"]["dots"].as<std::string>() == "MapDots" &&
            layout["islandmap"]["sprites"]["friday"].as<std::string>() == "MapFriday", Where(r, "layout: the island map's sprites"));
        CHECK_MSG(placed(layout["lithograph"]["pictures"], "Lithograph"), Where(r, "layout: Lithograph"));
        CHECK_MSG(placed(layout["sega"]["pictures"], "SegaLogo"), Where(r, "layout: SegaLogo"));
        CHECK_MSG(placed(layout["climax"]["pictures"], "ClimaxLogo"), Where(r, "layout: ClimaxLogo"));
        CHECK_MSG(placed(layout["title"]["before"], "TitleLogo"), Where(r, "layout: TitleLogo"));
        CHECK_MSG(placed(layout["title"]["after"], "Title3"), Where(r, "layout: Title3"));
    }

    // No priority bit in the title's two planes' maps; one set is refused where the planes meet,
    // naming the picture; a single plane's is drawn
    void CheckPriority(const Release& r, GraphicsData& gd, const Code& code)
    {
        for (const auto& name : { G::TITLE_1_MAP, G::TITLE_2_MAP })
        {
            const Tilemap2D& map = Map(gd, name);
            bool any = false;
            for (std::size_t y = 0; y < map.GetHeight(); ++y)
            {
                for (std::size_t x = 0; x < map.GetWidth(); ++x)
                {
                    any = any || map.GetTile(x, y).Attributes().getAttribute(Landstalker::TileAttributes::Attribute::ATTR_PRIORITY);
                }
            }
            CHECK_MSG(!any, Where(r, name + " has no priority bit"));
        }
        const auto set_priority = [&](const std::string& name, bool on)
        {
            auto map = gd.GetMap(name)->GetData();
            auto tile = map->GetTile(3, 3);
            if (on)
            {
                tile.Attributes().setAttribute(Landstalker::TileAttributes::Attribute::ATTR_PRIORITY);
            }
            else
            {
                tile.Attributes().clearAttribute(Landstalker::TileAttributes::Attribute::ATTR_PRIORITY);
            }
            map->SetTile(tile, 3, 3);
        };
        set_priority(G::TITLE_2_MAP, true);
        const std::string error = ScreenPictures(gd, code).GetError(Screen::STARTUP);
        CHECK_MSG(error.find("TitleLogo") != std::string::npos && error.find("priority") != std::string::npos,
            Where(r, "a priority bit in Title2Map is refused, naming TitleLogo: \"" + error + "\""));
        set_priority(G::TITLE_2_MAP, false);
        set_priority(G::LITHOGRAPH_MAP, true);
        const ScreenPictures single(gd, code);
        CHECK_MSG(single.Has(Screen::LITHOGRAPH) && single.Get("Lithograph").cells.size() == 140, Where(r, "a priority bit in the lithograph's single plane is drawn"));
        set_priority(G::LITHOGRAPH_MAP, false);
    }

    // A screen whose code isn't known, or with a picture that can't be composed, leaves the others theirs
    void CheckEachAlone(const Release& r, const GraphicsData& gd, const Code& code, const ScreenPictures& whole)
    {
        const std::map<Screen, std::pair<std::vector<std::string>, std::vector<std::string>>> screens = { // Their pictures, and their entries in the layout
            { Screen::ISLAND_MAP, { { "IslandMap", "MapDots", "MapFriday" }, { "islandmap" } } }, { Screen::LITHOGRAPH, { { "Lithograph" }, { "lithograph" } } },
            { Screen::STARTUP, { { "SegaLogo", "ClimaxLogo", "TitleLogo", "Title3" }, { "sega", "climax", "title" } } } };
        const auto without = [&](Screen gone, const Code& changed, const std::string& why)
        {
            const ScreenPictures pictures(gd, changed);
            const std::string where = Where(r, "without " + screens.at(gone).second.front() + ": ");
            CHECK_MSG(pictures.GetError(gone).find(why) != std::string::npos, where + "\"" + pictures.GetError(gone) + "\"");
            const Files files = Export(pictures);
            const YAML::Node layout = YAML::Load(Text(files.at("screens/layout.yaml")));
            std::size_t count = 0;
            for (const auto& [screen, has] : screens)
            {
                CHECK_MSG(pictures.Has(screen) == (screen != gone) && pictures.GetError(screen).empty() == (screen != gone), where + "the screens");
                for (const auto& name : has.first)
                {
                    const bool there = files.count("graphics/pictures/" + name + ".png") > 0 && files.count("graphics/pictures/" + name + ".yaml") > 0;
                    CHECK_MSG(there == (screen != gone) && (!there || pictures.Get(name).pixels == whole.Get(name).pixels), where + name);
                    count += there ? 2 : 0;
                }
                for (const auto& entry : has.second)
                {
                    CHECK_MSG(layout[entry].IsDefined() == (screen != gone), where + "the layout's " + entry);
                }
            }
            CHECK_MSG(files.size() == count + 1, where + "no other files");
        };
        for (const auto& [screen, has] : screens)
        {
            Code unknown = code;
            unknown.unknown[screen] = "its code";
            without(screen, unknown, "its code");
        }
        // A cell whose tile is past its tileset's last, each screen's
        Code past = code;
        past.lithograph.add = static_cast<uint16_t>(Tiles(gd, G::LITHOGRAPH_TILES).GetTileCount());
        without(Screen::LITHOGRAPH, past, "isn't one of " + G::LITHOGRAPH_TILES);
        past = code;
        past.island_bg.add = static_cast<uint16_t>(past.island_bg.add + Tiles(gd, G::ISLAND_MAP_BG_TILES).GetTileCount());
        without(Screen::ISLAND_MAP, past, "isn't one of " + G::ISLAND_MAP_BG_TILES);
        past = code;
        past.title3.add = static_cast<uint16_t>(past.title3.add + Tiles(gd, G::TITLE_3_TILES).GetTileCount());
        without(Screen::STARTUP, past, "isn't one of " + G::TITLE_3_TILES);

        Code none = code;
        none.unknown = { { Screen::ISLAND_MAP, "a" }, { Screen::LITHOGRAPH, "b" }, { Screen::STARTUP, "c" } };
        CHECK_MSG(Export(ScreenPictures(gd, none)).empty(), Where(r, "no screen's pictures: no files"));
    }

    // SetTilemapRectPalette takes the line a cell had off it first: with Title3's words in line 2, the
    // rectangles' cells are in line 1 and the others in 2
    void CheckRectangles(const Release& r, const GraphicsData& gd, Code code)
    {
        code.title3.add = static_cast<uint16_t>(code.title3.add | 0x4000);
        code.moves.clear();
        const ScreenPictures pictures(gd, code);
        bool same = pictures.Has(Screen::STARTUP);
        std::size_t inside = 0;
        for (const auto& cell : same ? pictures.Cells("Title3") : std::vector<ScreenPictures::Cell>())
        {
            const bool in = std::any_of(code.rectangles.begin(), code.rectangles.end(), [&](const Code::Rect& rect)
                { return cell.x >= 8 * rect.x && cell.x < 8 * (rect.x + rect.width) && cell.y >= 8 * rect.y && cell.y < 8 * (rect.y + rect.height); });
            same = same && cell.line == (in ? 1 : 2);
            inside += in ? 1 : 0;
        }
        CHECK_MSG(same && inside > 0, Where(r, "the rectangles' palette line instead of the cells' own"));
    }

    // The palettes' files from a GameData of the ROM: the nine palettes as the ROM holds them, and
    // the blue fade a colour a step (also at 20 and 40 colours)
    void CheckPalettes(const Release& r, const std::filesystem::path& rom_path, const std::filesystem::path& dump)
    {
        const Rom rom(rom_path.string());
        auto game = std::make_shared<Landstalker::GameData>(rom);
        const Landstalker::AssetExport exporter(game, &rom);
        const auto produce = [&](const std::string& path)
        {
            Files files;
            const bool ok = exporter.Produce(path, [&](const std::string& p, const std::vector<uint8_t>& d) { files[p] = d; });
            const auto it = files.find(path);
            return ok && it != files.end() ? Text(it->second) : std::string();
        };
        const auto palettes = game->GetGraphicsData()->GetAllPalettes();
        const auto hex = [](const Palette::Colour& c)
        {
            char text[8];
            std::snprintf(text, sizeof(text), "#%02X%02X%02X", c.GetR(), c.GetG(), c.GetB());
            return std::string(text);
        };
        const std::vector<std::pair<std::string, std::vector<int>>> expected = {
            { "IslandMapFgPal", { 0, 15 } }, { "IslandMapBgPal", { 0, 15 } }, { "InitialPlayerPal", { 0, 15 } },
            { "LithographPalette", { 0, 15 } }, { "SegaLogoPalette", { 0, 6 } }, { "ClimaxLogoPalette", { 0, 3 } },
            { "Title3Palette", { 0, 15 } }, { "Title3PaletteHighlight", { 0, 15 } }, { "TitlePaletteYellowFade", { 1, 5 } } };
        for (const auto& [name, range] : expected)
        {
            const std::string text = produce("graphics/palettes/" + name + ".yaml");
            CHECK_MSG(!text.empty(), Where(r, name + " is in the archive"));
            if (text.empty())
            {
                continue;
            }
            const YAML::Node node = YAML::Load(text);
            const Palette& pal = *palettes.at(name)->GetData();
            bool ok = node["slots"].size() == static_cast<std::size_t>(range[1] - range[0] + 1) && node["colours"].size() == node["slots"].size();
            for (std::size_t i = 0; ok && i < node["slots"].size(); ++i)
            {
                const int slot = node["slots"][i].as<int>();
                ok = slot == range[0] + static_cast<int>(i) && node["colours"][i].as<std::string>() == hex(pal.GetColour(static_cast<uint8_t>(slot)));
            }
            CHECK_MSG(ok, Where(r, name + "'s slots and colours"));
            if (!dump.empty())
            {
                std::ofstream(dump / (std::string(r.name) + "_" + name + ".yaml")) << text;
            }
        }

        auto& blue = *palettes.at(G::TITLE_PALETTE_BLUE)->GetData();
        const auto check_blue = [&](std::size_t count)
        {
            const std::string text = produce("graphics/palettes/" + G::TITLE_PALETTE_BLUE + ".yaml");
            bool ok = !text.empty();
            if (ok)
            {
                const YAML::Node steps = YAML::Load(text)["steps"];
                ok = steps.IsSequence() && steps.size() == count && static_cast<int>(count) == blue.GetSize();
                for (std::size_t i = 0; ok && i < steps.size(); ++i)
                {
                    ok = steps[i].size() == 1 && steps[i][0].as<std::string>() == hex(blue.GetColour(static_cast<uint8_t>(i)));
                }
                if (!dump.empty() && count == 27)
                {
                    std::ofstream(dump / (std::string(r.name) + "_" + G::TITLE_PALETTE_BLUE + ".yaml")) << text;
                }
            }
            CHECK_MSG(ok, Where(r, "the blue fade's " + std::to_string(count) + " steps, a colour each"));
        };
        check_blue(27);
        // Tables of other lengths, which the engine reads too (1 to 256 steps)
        for (const int count : { 20, 40 })
        {
            blue.SetSize(count);
            for (int i = 0; i < count; ++i)
            {
                blue.setGenesisColour(static_cast<uint8_t>(i), static_cast<uint16_t>((i * 0x0222) & 0x0EEE));
            }
            check_blue(static_cast<std::size_t>(count));
        }
    }

    // The Sega logo's section ends where its tiles do, and where the release's DisplayLithograph starts
    void CheckSegaSection(const Release& r, const std::filesystem::path& rom_path, const std::filesystem::path& lst)
    {
        const Rom rom(rom_path.string());
        const GraphicsData gd(rom);
        const auto section = rom.get_section(G::SEGA_LOGO_DATA);
        const auto tiles = gd.GetAllTilesets().at(G::SEGA_LOGO_TILES);
        const auto lithograph = screens_test::LabelAddress(lst, "DisplayLithograph");
        CHECK_MSG(lithograph.has_value(), Where(r, "DisplayLithograph in " + lst.string()));
        CHECK_MSG(lithograph && section.end == *lithograph,
            Where(r, "the Sega logo's section ends at DisplayLithograph"));
        // The tiles, then the pad byte that puts the next code on a word (US, EUR and beta: 751 bytes)
        const std::size_t tiles_end = section.begin + tiles->GetOrigBytes()->size();
        CHECK_MSG(tiles_end <= section.end && section.end - tiles_end == tiles_end % 2,
            Where(r, "the Sega logo's section ends with its tiles: " + std::to_string(tiles->GetOrigBytes()->size()) + " bytes from " +
                std::to_string(section.begin) + " to " + std::to_string(section.end)));
    }
}

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::fprintf(stderr, "usage: %s DISASSEMBLY_DIR ROM_DIR [--golden-out FILE] [--dump DIR]\n", argv[0]);
        return 2;
    }
    const std::filesystem::path disasm = argv[1];
    const std::filesystem::path roms = argv[2];
    std::filesystem::path golden_out;
    std::filesystem::path dump;
    for (int i = 3; i + 1 < argc; i += 2)
    {
        if (std::string(argv[i]) == "--golden-out")
        {
            golden_out = argv[i + 1];
        }
        else if (std::string(argv[i]) == "--dump")
        {
            dump = argv[i + 1];
            std::filesystem::create_directories(dump);
        }
    }
    const auto golden = ReadGolden(SCREEN_PICTURES_GOLDEN);
    std::ostringstream found;
    found << "# The static screens' pictures as liblandstalker composes them (screen_pictures_test): release, picture,\n"
          << "# size, and an FNV-1a hash of its size and slots. Regenerate with --golden-out after a deliberate change.\n";

    for (const Release& r : screens_test::RELEASES)
    {
        const auto rom_path = roms / ("landstalker_" + std::string(r.name) + ".bin");
        const auto build = disasm / ("landstalker_" + std::string(r.name) + ".bin");
        const auto lst = disasm / ("landstalker_" + std::string(r.name) + ".lst");
        const auto asm_path = disasm / ("landstalker_" + std::string(r.name) + ".asm");
        const std::string retail = screens_test::CheckRetail(rom_path, r);
        const std::string built = screens_test::CheckBuild(build, r);
        CHECK_MSG(retail.empty(), Where(r, retail));
        CHECK_MSG(built.empty(), Where(r, built));
        if (!retail.empty() || !built.empty())
        {
            continue;
        }
        try
        {
            const Code code = CodeFor(r);
            const Rom rom(rom_path.string());
            GraphicsData from_rom(rom);
            const GraphicsData from_asm(asm_path);
            const ScreenPictures pictures(from_rom, code);
            const ScreenPictures asm_pictures(from_asm, code);
            bool composed = true;
            for (const Screen screen : ScreenPictures::Screens())
            {
                const std::string error = pictures.GetError(screen) + asm_pictures.GetError(screen);
                CHECK_MSG(error.empty(), Where(r, error));
                composed = composed && error.empty();
            }
            if (!composed)
            {
                continue;
            }
            CheckSame(r, pictures, asm_pictures);
            CheckSamePalettes(r, from_rom, from_asm);
            const Files files = Export(pictures);
            CHECK_MSG(files.size() == 2 * PICTURES.size() + 1, Where(r, "the export's files"));
            for (const auto& name : PICTURES)
            {
                CheckPicture(r, from_rom, pictures, files, name);
                const auto& p = pictures.Get(name);
                const std::string entry = std::to_string(p.width) + "x" + std::to_string(p.height) + " " + HashText(Hash(p.width, p.height, p.pixels));
                found << r.name << ' ' << name << ' ' << entry << '\n';
                const auto it = golden.find(std::string(r.name) + " " + name);
                CHECK_MSG(it != golden.end() && it->second == entry, Where(r, name + "'s golden hash: " + entry));
            }
            CheckLayout(r, pictures, files);
            if (!dump.empty())
            {
                for (const auto& [path, data] : files)
                {
                    std::string flat = std::string(r.name) + "_" + path;
                    std::replace(flat.begin(), flat.end(), '/', '_');
                    std::ofstream(dump / flat, std::ios::binary).write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
                }
            }
            CheckPriority(r, from_rom, code);
            CheckEachAlone(r, from_rom, code, pictures);
            CheckRectangles(r, from_rom, code);
            CheckSegaSection(r, rom_path, lst);
            CheckPalettes(r, rom_path, dump);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, Where(r, std::string("threw: ") + e.what()));
        }
    }

    if (!golden_out.empty())
    {
        std::ofstream(golden_out) << found.str();
    }
    std::printf("screen_pictures_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
