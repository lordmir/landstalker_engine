// sprite_colours_read_test (T3): the sprites', the effects' and the rooms' images as the engine reads
// them from each release's archive, as it is and with some of its files replaced in memory
// (tests/ArchiveOverlay.h).
//
// - Every vanilla sprite sheet, effect, tileset and font reads in the code's colours alone, its pixels
//   those of the golden file (limits/data/image_hashes_<release>.txt, written before the sheets and the
//   rooms' tiles could have own colours).
// - A sheet, an effect and a tileset with one colour redrawn in own colour 70: the same pixels but
//   those, and the colour its PNG gives. A sheet and effects with colours: rgb.
// - A sheet whose pictures can't be shown says why, naming the file, and keeps everything the game reads
//   of it: its frames' number and pieces, its animations, size and flags. One whose sheet.yaml can't be
//   read (frame_pieces missing, say) is refused as ever.
// - Refused, naming the file: effects whose frames give a number two colours or are of two kinds, a
//   tileset and its animation that disagree, rgb for a room's tiles, a font in own colours or rgb.
// - Every sheet the engine makes of them has the pixel values SpriteGraphics.h says and no other.
//
//   sprite_colours_read_test --golden DIR [--write] RELEASE=ARCHIVE...
//
// The archives are the user's (not run by ctest).
#include "Check.h"

#include "ArchiveOverlay.h"
#include "limits/ImageChanges.h"

#include "AssetSource.h"
#include "combat/Status.h"
#include "FrameParts.h"
#include "IndexedPng.h"
#include "RoomGraphics.h"
#include "SessionSprites.h"
#include "SpriteGraphics.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

using namespace image_changes;

namespace
{
    std::string golden_dir;
    bool write_golden = false;

    // FNV-1a, 64 bits
    void Hash(uint64_t& hash, const void* data, std::size_t size)
    {
        for (std::size_t i = 0; i < size; ++i)
        {
            hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 0x100000001B3ull;
        }
    }

    std::string Lower(std::string text)
    {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    std::string Described(int width, int height, const std::vector<std::vector<uint8_t>>& frames)
    {
        uint64_t hash = 0xCBF29CE484222325ull;
        for (const auto& frame : frames)
        {
            Hash(hash, frame.data(), frame.size());
        }
        char text[80];
        std::snprintf(text, sizeof text, "%dx%d x%zu %016llX", width, height, frames.size(), static_cast<unsigned long long>(hash));
        return text;
    }

    // The values SpriteGraphics.h says a sheet has
    bool KeepsTheRule(const SpriteSheet& sheet)
    {
        const bool rgb = sheet.colours == ImageColours::RGB;
        bool good = rgb ? sheet.own.Empty() && sheet.rgba.size() == sheet.frames.size() : sheet.rgba.empty();
        for (std::size_t f = 0; f < sheet.frames.size() && good; ++f)
        {
            const auto& frame = sheet.frames[f];
            good = frame.size() == static_cast<std::size_t>(sheet.frame_width) * sheet.frame_height && (!rgb || sheet.rgba[f].size() == frame.size());
            for (std::size_t i = 0; i < frame.size() && good; ++i)
            {
                good = rgb ? frame[i] == (AlphaOf(sheet.rgba[f][i]) != 0) : frame[i] < 16 || (frame[i] >= OwnColours::FIRST && sheet.own.Has(frame[i]));
            }
        }
        return good;
    }

    // What the game reads of a sheet
    bool SameForTheGame(const SpriteSheet& a, const SpriteSheet& b)
    {
        return a.frames.size() == b.frames.size() && a.pieces == b.pieces && a.compressed_frames == b.compressed_frames && a.animations == b.animations && a.frame_width == b.frame_width &&
               a.frame_height == b.frame_height && a.origin_x == b.origin_x && a.origin_y == b.origin_y && a.size == b.size &&
               a.height == b.height && a.animation_flags == b.animation_flags;
    }

    class Run
    {
    public:
        Run(std::string release, std::string zip)
            : release(std::move(release)), zip(std::move(zip)), files(this->zip), vanilla(ArchiveOverlay::Open(this->zip))
        {
        }

        void All()
        {
            Vanilla();
            Sheets();
            Effects();
            Tilesets();
            TwoAnimations();
            Fonts();
        }

    private:
        std::string Name(const std::string& what) const { return release + ": " + what; }
        IndexedPng Png(const std::string& path) const { return DecodeIndexedPng(files.ReadRequired(path), path); }
        std::shared_ptr<const AssetSource> Changed(const ArchiveOverlay::Changes& changes) const { return ArchiveOverlay::Open(zip, changes); }

        // The names of a folder's bitmaps, as GetTileImages and GetEffectTiles take them
        std::vector<std::string> Bitmaps(const std::string& folder, const std::string& under = "") const
        {
            std::vector<std::string> names;
            for (const std::string& name : files.List(folder + (under.empty() ? "" : "/" + under)).value_or(std::vector<std::string>{}))
            {
                const std::string path = under.empty() ? name : under + "/" + name;
                if (name.back() == '/')
                {
                    const auto inner = Bitmaps(folder, path.substr(0, path.size() - 1));
                    names.insert(names.end(), inner.begin(), inner.end());
                }
                else if (path.size() > 4 && path.ends_with(".png"))
                {
                    names.push_back(path.substr(0, path.size() - 4));
                }
            }
            return names;
        }

        void Vanilla()
        {
            std::map<std::string, std::string> read;
            const auto tiles = [&](const std::string& name, const TileImages& images)
            {
                read[name] = Described(images.width, images.height, images.tiles);
                CHECK_MSG(images.colours == ImageColours::SLOTS && images.own.Empty() && images.rgba.empty() && images.bpp <= 4,
                          Name(name + " in the code's colours alone"));
            };
            for (int id = 0; id < 256; ++id)
            {
                SpriteSheet sheet;
                try
                {
                    sheet = vanilla->GetSprite(static_cast<uint8_t>(id));
                }
                catch (const std::out_of_range&)
                {
                    break; // (The last was the one before)
                }
                char name[32];
                std::snprintf(name, sizeof name, "sprite %03d", id);
                read[name] = Described(sheet.frame_width, sheet.frame_height, sheet.frames);
                CHECK_MSG(sheet.picture_error.empty(), Name(std::string(name) + " reads: " + sheet.picture_error));
                CHECK_MSG(!sheet.NeedsRgba() && KeepsTheRule(sheet), Name(std::string(name) + " in the code's colours alone"));
            }
            for (const std::string& name : Bitmaps("graphics/effects"))
            {
                tiles("effect " + name, vanilla->GetEffectTiles(name));
            }
            for (const std::string& name : Bitmaps("graphics/tilesets"))
            {
                tiles("tileset " + name, vanilla->GetTileImages(name, AllowedColours::RGB));
            }
            for (const std::string& name : Bitmaps("graphics/fonts"))
            {
                tiles("font " + name, vanilla->GetTileImages(name));
            }
            CHECK_MSG(read.size() > 150, Name("the images read: " + std::to_string(read.size())));
            const std::filesystem::path path = std::filesystem::path(golden_dir) / ("image_hashes_" + Lower(release) + ".txt");
            if (write_golden)
            {
                std::ofstream out(path);
                for (const auto& [name, hash] : read)
                {
                    out << name << ": " << hash << "\n";
                }
                return;
            }
            std::ifstream in(path);
            CHECK_MSG(static_cast<bool>(in), Name(path.string() + " is there"));
            std::map<std::string, std::string> golden;
            for (std::string text; std::getline(in, text);)
            {
                if (const auto colon = text.rfind(": "); colon != std::string::npos)
                {
                    golden[text.substr(0, colon)] = text.substr(colon + 2);
                }
            }
            for (const auto& [name, hash] : golden)
            {
                CHECK_MSG(read.count(name) != 0 && read[name] == hash, Name(name + " as it was: " + hash + ", not " + read[name]));
            }
            CHECK_MSG(read.size() == golden.size(), Name("as many images as before"));
        }

        // The item sheet's sprite: small, and with every kind of field
        void Sheets()
        {
            const auto id = static_cast<uint8_t>(vanilla->GetEntitySpawnRules().item_sprite);
            std::string folder;
            for (const std::string& name : files.List("graphics/sprites").value_or(std::vector<std::string>{}))
            {
                const auto yaml = files.Read("graphics/sprites/" + name + "sheet.yaml");
                if (yaml && std::string(yaml->begin(), yaml->end()).find("sprite_id: " + std::to_string(id) + "\n") != std::string::npos)
                {
                    folder = "graphics/sprites/" + name;
                }
            }
            const std::string png = folder + "sheet.png", yaml = folder + "sheet.yaml";
            const std::string text = files.ReadText(yaml);
            const IndexedPng image = Png(png);
            const SpriteSheet was = vanilla->GetSprite(id);
            // The sheet's own block takes the key: the layout's last line's indentation
            const auto keyed = [&](const std::string& value)
            {
                const std::size_t at = text.find("columns:");
                const std::size_t line = text.rfind('\n', at) + 1;
                return text.substr(0, line) + text.substr(line, at - line) + "colours: " + value + "\n" + text.substr(line);
            };
            constexpr uint8_t FROM = 4;

            const SpriteSheet own = Changed({{png, Indexed(Redrawn(image, FROM, OWN))}})->GetSprite(id);
            auto expected = was.frames;
            for (auto& frame : expected)
            {
                std::replace(frame.begin(), frame.end(), FROM, static_cast<uint8_t>(OWN));
            }
            CHECK_MSG(own.picture_error.empty() && own.frames == expected && expected != was.frames, Name("a sheet in an own colour: " + own.picture_error));
            CHECK_MSG(own.own.set.count() == 1 && own.own.Has(OWN) && own.own.rgba[OWN] == OWN_COLOUR && own.NeedsRgba() && KeepsTheRule(own),
                      Name("its colour, its PNG's"));
            CHECK_MSG(SameForTheGame(own, was), Name("and the rest as it was"));
            IndexedPng thin = Redrawn(image, FROM, OWN);
            CHECK_MSG(Changed({{png, EncodePng(thin.width, thin.height, thin.pixels.data(), std::vector<uint32_t>(256, Rgba(1, 2, 3, 0x40)))}})->GetSprite(id)
                              .own.rgba[OWN] == Rgba(1, 2, 3, 0x40), Name("its alpha, its PNG's tRNS's"));

            std::vector<uint16_t> words(16);
            for (std::size_t i = 0; i < words.size(); ++i)
            {
                words[i] = static_cast<uint16_t>(i << 1 | (15 - i) << 4);
            }
            const SpriteSheet rgb = Changed({{png, InRgb(image, words, FROM)}, {yaml, keyed("rgb")}})->GetSprite(id);
            CHECK_MSG(rgb.picture_error.empty() && rgb.colours == ImageColours::RGB && rgb.NeedsRgba() && KeepsTheRule(rgb) && SameForTheGame(rgb, was),
                      Name("a sheet in rgb: " + rgb.picture_error));
            bool each = rgb.rgba.size() == was.frames.size();
            for (std::size_t f = 0; f < was.frames.size() && each; ++f)
            {
                for (std::size_t i = 0; i < was.frames[f].size() && each; ++i)
                {
                    const uint8_t value = was.frames[f][i];
                    each = rgb.rgba[f][i] == (value == 0 ? 0 : value == FROM ? OWN_COLOUR : GenesisToRgb(words[value]));
                }
            }
            CHECK_MSG(each, Name("each pixel its own colour"));

            // Pictures that can't be shown
            IndexedPng cropped = image;
            cropped.height -= 1;
            cropped.pixels.resize(cropped.width * cropped.height);
            const std::vector<std::tuple<std::string, ArchiveOverlay::Changes, std::string>> refused{
                {"value 16", {{png, Indexed(Redrawn(image, FROM, 16))}}, png},
                {"value 63", {{png, Indexed(Redrawn(image, FROM, 63))}}, png},
                {"value 255", {{png, Indexed(Redrawn(image, FROM, 255))}}, png},
                {"an own colour the PNG has no entry for", {{png, Indexed(Redrawn(image, FROM, OWN), OWN)}}, png},
                {"an rgb PNG without its key", {{png, InRgb(image, words, FROM)}}, png},
                {"the key without an rgb PNG", {{yaml, keyed("rgb")}}, png},
                {"colours: other", {{yaml, keyed("other")}}, yaml},
                {"colours: a list", {{yaml, keyed("[70]")}}, yaml},
                {"a PNG of another size", {{png, Indexed(cropped)}}, png},
                {"no PNG", {{png, std::nullopt}}, png},
                {"a PNG that isn't one", {{png, "not a PNG"}}, png},
            };
            for (const auto& [what, changes, file] : refused)
            {
                try
                {
                    const SpriteSheet sheet = Changed(changes)->GetSprite(id);
                    CHECK_MSG(sheet.picture_error.find(file) != std::string::npos, Name("a sheet with " + what + " says so, naming it: " + sheet.picture_error));
                    CHECK_MSG(SameForTheGame(sheet, was), Name("a sheet with " + what + " the same for the game"));
                    CHECK_MSG(!sheet.NeedsRgba() && std::all_of(sheet.frames.begin(), sheet.frames.end(), [](const auto& frame) { return frame.empty(); }),
                              Name("a sheet with " + what + " without pixels"));
                }
                catch (const std::exception& e)
                {
                    CHECK_MSG(false, Name("a sheet with " + what + " keeps what the game reads, not: " + e.what()));
                }
            }
            // What the game reads missing
            std::string without = text;
            const std::size_t pieces = without.find("frame_pieces:");
            CHECK_MSG(pieces != std::string::npos, Name("frame_pieces is there"));
            without.replace(pieces, 12, "other_pieces");
            Refused({{yaml, without}}, yaml, "a sheet without frame_pieces", [id](const AssetSource& assets) { assets.GetSprite(id); });
            const std::string key = "  compressed_frames: ";
            const std::size_t line = text.find(key);
            CHECK_MSG(line != std::string::npos, Name("compressed_frames is there"));
            const auto compressed = [&](const std::string& with) {
                return std::string(text).replace(line, text.find('\n', line) + 1 - line, with);
            };
            const std::string past = std::to_string(was.frames.size());
            for (const std::string& with : {std::string(), key + "0\n", key + "[" + past + "]\n", key + "[-1]\n", key + "[x]\n"})
            {
                Refused({{yaml, compressed(with)}}, yaml, "a sheet with \"" + with + "\" for compressed_frames",
                        [id](const AssetSource& assets) { assets.GetSprite(id); });
            }
            CHECK_MSG(Changed({{yaml, compressed(key + "[1, 0]\n")}})->GetSprite(id).compressed_frames == (std::set<uint16_t>{0, 1}),
                      Name("changed compressed_frames read"));
        }

        void Effects()
        {
            using Tiles = GameState::Transient::Combat::EffectTiles;
            for (const auto& [tiles, name] : {std::pair{Tiles::MAGIC, "MagicSwordGfx"}, {Tiles::THUNDER, "ThunderSwordGfx"}, {Tiles::ICE, "IceSwordGfx"}})
            {
                const std::string base = std::string("graphics/effects/sword/") + name;
                const IndexedPng image = Png(base + ".png");
                const uint8_t from = *std::max_element(image.pixels.begin(), image.pixels.end());
                const auto was = frame_parts::MakeBurnSheet(*vanilla, tiles, nullptr);
                CHECK_MSG(KeepsTheRule(*was) && !was->NeedsRgba(), Name(base + "'s sheet"));
                const auto own = frame_parts::MakeBurnSheet(*Changed({{base + ".png", Indexed(Redrawn(image, from, OWN))}}), tiles, nullptr);
                CHECK_MSG(KeepsTheRule(*own) && own->own.Has(OWN) && own->own.rgba[OWN] == OWN_COLOUR && SameForTheGame(*own, *was),
                          Name(base + "'s sheet in an own colour"));
                const auto rgb = frame_parts::MakeBurnSheet(*Changed({{base + ".png", InRgb(image, std::vector<uint16_t>(16, 0x0EEE), from)},
                                                                    {base + ".yaml", With(files.ReadText(base + ".yaml"), "colours: rgb")}}), tiles, nullptr);
                CHECK_MSG(KeepsTheRule(*rgb) && rgb->colours == ImageColours::RGB && SameForTheGame(*rgb, *was), Name(base + "'s sheet in rgb"));
                Refused({{base + ".png", Indexed(Redrawn(image, from, 63))}}, base + ".png", "an effect's value 63",
                        [t = tiles](const AssetSource& assets) { frame_parts::MakeBurnSheet(assets, t, nullptr); });
            }
            // The quake's debris
            SpriteSheet debris;
            AddFrames(debris, vanilla->GetEffectTiles("sword/GaiaSwordGfx"), "sword/GaiaSwordGfx");
            CHECK_MSG(KeepsTheRule(debris) && !debris.NeedsRgba(), Name("the debris' sheet"));
            // The status icons: one sheet of many images
            const combat::StatusRules rules = combat::MakeStatusRules(vanilla->GetCombatRules());
            const auto icons = [&rules](const AssetSource& assets) { return session_sprites::MakeStatusIconSheet(assets, rules); };
            const auto was = icons(*vanilla);
            CHECK_MSG(KeepsTheRule(*was) && !was->NeedsRgba(), Name("the status icons' sheet"));
            const std::string first = "graphics/effects/status/PoisonAnimFrame1.png", second = "graphics/effects/status/PoisonAnimFrame2.png";
            const auto redrawn = [this](const std::string& path, uint8_t to)
            {
                const IndexedPng image = Png(path);
                return Redrawn(image, *std::max_element(image.pixels.begin(), image.pixels.end()), to);
            };
            const auto both = icons(*Changed({{first, Indexed(redrawn(first, OWN))}, {second, Indexed(redrawn(second, OWN))}}));
            CHECK_MSG(KeepsTheRule(*both) && both->own.Has(OWN) && SameForTheGame(*both, *was), Name("two status icons in one own colour"));
            IndexedPng image = redrawn(second, OWN);
            std::vector<uint32_t> palette(256, Rgba(1, 2, 3));
            Refused({{first, Indexed(redrawn(first, OWN))}, {second, EncodePng(image.width, image.height, image.pixels.data(), palette)}},
                    "PoisonAnimFrame2", "status icons that give one own colour twice", [&icons](const AssetSource& assets) { icons(assets); });
            const std::string key = "graphics/effects/status/PoisonAnimFrame2.yaml";
            Refused({{second, InRgb(Png(second), std::vector<uint16_t>(16, 0x0EEE), 1)}, {key, With(files.ReadText(key), "colours: rgb")}},
                    "", "status icons of two kinds", [&icons](const AssetSource& assets) { icons(assets); });
        }

        void Tilesets()
        {
            // A room whose tileset has a tile animation that plays
            std::optional<uint16_t> animated;
            for (std::size_t r = 0; r < vanilla->GetRoomCount() && !animated; ++r)
            {
                if (!vanilla->GetRoom(static_cast<uint16_t>(r)).animations.empty())
                {
                    animated = static_cast<uint16_t>(r);
                }
            }
            CHECK_MSG(animated.has_value(), Name("a room with animated tiles"));
            if (!animated)
            {
                return;
            }
            const RoomGraphics was = vanilla->GetRoom(*animated);
            CHECK_MSG(was.own.Empty(), Name("a room without own colours"));
            const std::string tiles = "graphics/tilesets/" + was.info.tileset, frames = "graphics/tilesets/" + was.animations.front().name;
            const IndexedPng image = Png(tiles + ".png"), moving = Png(frames + ".png");
            const auto common = [](const IndexedPng& png)
            {
                std::map<uint8_t, int> count;
                for (const uint8_t value : png.pixels)
                {
                    count[value] += value != 0;
                }
                return std::max_element(count.begin(), count.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
            };
            const uint8_t from = common(image), from_moving = common(moving);
            const auto load = [room = *animated](const AssetSource& assets) { return assets.GetRoom(room); };
            const std::string own_tiles = Indexed(Redrawn(image, from, OWN));
            const RoomGraphics own = load(*Changed({{tiles + ".png", own_tiles}}));
            auto expected = was.tileset.tiles;
            for (auto& tile : expected)
            {
                std::replace(tile.begin(), tile.end(), from, static_cast<uint8_t>(OWN));
            }
            CHECK_MSG(own.tileset.tiles == expected && expected != was.tileset.tiles, Name("a tileset in an own colour"));
            CHECK_MSG(own.own.set.count() == 1 && own.own.rgba[OWN] == OWN_COLOUR && own.palette == was.palette, Name("the room's own colour, its PNG's"));
            const RoomGraphics both = load(*Changed({{tiles + ".png", own_tiles}, {frames + ".png", Indexed(Redrawn(moving, from_moving, OWN))}}));
            CHECK_MSG(both.own.rgba[OWN] == OWN_COLOUR && both.animations.front().frames.own.Has(OWN), Name("its animated tiles in it too"));
            IndexedPng other = Redrawn(moving, from_moving, OWN);
            const std::string disagrees = EncodePng(other.width, other.height, other.pixels.data(), std::vector<uint32_t>(256, Rgba(1, 2, 3)));
            Refused({{tiles + ".png", own_tiles}, {frames + ".png", disagrees}}, frames + ".png", "animated tiles that give an own colour another colour", load);
            // (Alone it is the room's)
            CHECK_MSG(load(*Changed({{frames + ".png", disagrees}})).own.rgba[OWN] == Rgba(1, 2, 3), Name("an own colour of animated tiles alone"));
            Refused({{tiles + ".png", Indexed(Redrawn(image, from, 63))}}, tiles + ".png", "a tileset's value 63", load);
            // 8 bits a pixel and none of them an own colour: the same room
            const auto deep = [this](const std::string& yaml)
            {
                std::string text = files.ReadText(yaml);
                const std::size_t at = text.find("bpp: 4");
                CHECK_MSG(at != std::string::npos, Name(yaml + "'s bpp"));
                return at == std::string::npos ? text : text.replace(at, 6, "bpp: 8");
            };
            const RoomGraphics plain = load(*Changed({{tiles + ".yaml", deep(tiles + ".yaml")}, {frames + ".yaml", deep(frames + ".yaml")}}));
            CHECK_MSG(plain.tileset.bpp == 8 && plain.tileset.tiles == was.tileset.tiles && plain.own.Empty() && plain.animations.front().frames.bpp == 8,
                      Name("a tileset of 8 bits a pixel without own colours"));
            // True colour tiles: not yet (RoomLayers draws by number)
            Refused({{tiles + ".png", InRgb(image, std::vector<uint16_t>(16, 0x0EEE), from)}, {tiles + ".yaml", With(files.ReadText(tiles + ".yaml"), "colours: rgb")}},
                    tiles + ".yaml", "a room's tileset in rgb", load);
        }

        // Two animations of one tileset that give an own colour twice, the tileset none
        void TwoAnimations()
        {
            for (std::size_t r = 0; r < vanilla->GetRoomCount(); ++r)
            {
                const auto room = static_cast<uint16_t>(r);
                const RoomGraphics was = vanilla->GetRoom(room);
                if (was.animations.size() < 2)
                {
                    continue;
                }
                const auto redrawn = [&](std::size_t i, uint32_t colour)
                {
                    const std::string path = "graphics/tilesets/" + was.animations[i].name + ".png";
                    const IndexedPng image = Png(path);
                    IndexedPng own = Redrawn(image, *std::max_element(image.pixels.begin(), image.pixels.end()), OWN);
                    return std::pair{path, EncodePng(own.width, own.height, own.pixels.data(), std::vector<uint32_t>(256, colour))};
                };
                const auto first = redrawn(0, Rgba(1, 2, 3)), agrees = redrawn(1, Rgba(1, 2, 3)), other = redrawn(1, Rgba(4, 5, 6));
                const auto load = [room](const AssetSource& assets) { return assets.GetRoom(room); };
                CHECK_MSG(load(*Changed({{first.first, first.second}, {agrees.first, agrees.second}})).own.rgba[OWN] == Rgba(1, 2, 3),
                          Name("two animations that agree on an own colour"));
                Refused({{first.first, first.second}, {other.first, other.second}}, other.first, "two animations that don't", load);
                return;
            }
            CHECK_MSG(false, Name("a tileset with two animations"));
        }

        void Fonts()
        {
            for (const char* name : {"MainFont", "MenuFont"})
            {
                const std::string font = std::string("graphics/fonts/") + name;
                const IndexedPng glyphs = Png(font + ".png");
                const auto read = [name](const AssetSource& assets) { assets.GetTileImages(name); };
                Refused({{font + ".png", Indexed(Redrawn(glyphs, 1, OWN))}}, font + ".png", "a font in an own colour", read);
                Refused({{font + ".png", InRgb(glyphs, {0, 0xEEE}, 1)}, {font + ".yaml", With(files.ReadText(font + ".yaml"), "colours: rgb")}},
                        font + ".yaml", "a font in rgb", read);
            }
        }

        void Refused(const ArchiveOverlay::Changes& changes, const std::string& file, const std::string& what,
                     const std::function<void(const AssetSource&)>& read) const
        {
            try
            {
                read(*Changed(changes));
                CHECK_MSG(false, Name(what + " refused"));
            }
            catch (const std::exception& e)
            {
                CHECK_MSG(std::string(e.what()).find(file) != std::string::npos, Name(what + " refused, naming " + file + ": " + e.what()));
            }
        }

        std::string release, zip;
        ZipFiles files;
        std::shared_ptr<const AssetSource> vanilla;
    };
}

int main(int argc, char* argv[])
{
    std::vector<std::string> archives;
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
        else
        {
            archives.push_back(arg);
        }
    }
    if (golden_dir.empty() || archives.empty())
    {
        std::fprintf(stderr, "usage: sprite_colours_read_test --golden DIR [--write] RELEASE=ARCHIVE...\n");
        return 2;
    }
    for (const std::string& arg : archives)
    {
        const auto eq = arg.find('=');
        const std::string release = eq == std::string::npos ? arg : arg.substr(0, eq), zip = eq == std::string::npos ? arg : arg.substr(eq + 1);
        const int failed = check::failed;
        try
        {
            Run(release, zip).All();
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, release + " threw: " + e.what());
        }
        std::printf("%s: %s\n", release.c_str(), check::failed == failed ? "passed" : "FAILED");
    }
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
