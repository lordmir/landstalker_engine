// screens_draw_test: the static screens as the window shows them (ScreenView, ImageTexture, Graphics'
// frame), read back from SDL's software renderer in windows of its dummy video driver (none shows):
// - where a frame goes and how big it is, in numbers (Graphics::ScreenFrameOutputPixels, ScreenPixelSize);
// - hand-made screens, every pixel of the window against a plain compositor here: slots, own colours, rgb
//   pictures, the fades' levels and the session's, transparency, the order of the lists and in them,
//   origins, sheets' frames, hidden sprites, sprites beyond the frame, finer pictures and oversize ones,
//   with 8-bit textures and 32-bit ones, at one to three pixels a game pixel;
// - given archives, the same of each screen's own frames, and the island map's Friday over the HUD and the
//   lithograph under its textbox.
// ctest runs it with none; the archives are the user's:
//
//   screens_draw_test [ARCHIVE]...

#include "../collision/Check.h"
#include "TestHost.h"

#include "AssetSource.h"
#include "DefaultAssets.h"
#include "DialogueBox.h"
#include "Graphics.h"
#include "Hud.h"
#include "ImageTexture.h"
#include "Palette.h"
#include "ScreenView.h"
#include "Texture.h"
#include "boot/BootSequence.h"
#include "screens/IslandMap.h"
#include "screens/IslandMapLabel.h"
#include "screens/Lithograph.h"
#include "NewGame.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace
{
    using namespace screens;
    using Drawables = std::vector<std::shared_ptr<IDrawable>>;
    constexpr uint32_t BLACK = 0x000000FF;

    // A window's pixels (0xRRGGBBAA)
    struct Shot
    {
        int width = 0, height = 0;
        std::vector<uint32_t> pixels;
        uint32_t At(int x, int y) const { return pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)]; }
    };
    std::string Hex(uint32_t value)
    {
        char text[16];
        std::snprintf(text, sizeof text, "%08X", value);
        return text;
    }

    struct Window
    {
        int width, height, pixel; // pixel: the rooms' pixels to a game pixel
        std::shared_ptr<Graphics> graphics;
        std::unique_ptr<ScreenView> view;

        Window(int width, int height, int pixel, int max_texture = 0) : width(width), height(height), pixel(pixel)
        {
            // For each window: SDL_Quit, which Graphics' end calls, forgets the hints
            SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
            SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, SDL_SOFTWARE_RENDERER, SDL_HINT_OVERRIDE);
            graphics = std::make_shared<Graphics>(static_cast<unsigned>(width), static_cast<unsigned>(height), "Screens test");
            graphics->SetDisplayScale(static_cast<float>(pixel) / Graphics::UNITS_PER_GAME_PIXEL);
            graphics->UpdateView();
            CHECK_EQ(Graphics::ChoosePixelSize(width, height, static_cast<float>(pixel) / 2), pixel);
            view = std::make_unique<ScreenView>(graphics, max_texture);
        }

        Shot Draw(const Drawables& drawables) const
        {
            SDL_Renderer* renderer = graphics->GetRenderer();
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            for (const auto& drawable : drawables)
            {
                drawable->Draw(renderer);
            }
            Shot shot;
            SDL_Surface* read = SDL_RenderReadPixels(renderer, nullptr);
            SDL_Surface* rgba = read ? SDL_ConvertSurface(read, SDL_PIXELFORMAT_RGBA8888) : nullptr;
            if (rgba)
            {
                shot.width = rgba->w;
                shot.height = rgba->h;
                for (int y = 0; y < rgba->h; ++y)
                {
                    const auto* row = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(rgba->pixels) + y * rgba->pitch);
                    shot.pixels.insert(shot.pixels.end(), row, row + rgba->w);
                }
            }
            SDL_DestroySurface(rgba);
            SDL_DestroySurface(read);
            CHECK_MSG(shot.width == width && shot.height == height, "the window is read back: " + std::to_string(shot.width) + "x" + std::to_string(shot.height));
            shot.pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
            shot.width = width;
            shot.height = height;
            return shot;
        }
        Drawables Parts() const { return {view->GetPictures(), view->GetSprites(), view->GetOverlays()}; }
        Shot Draw() const { return Draw(Parts()); }
    };

    // ---- The plain compositor

    uint32_t Display(uint16_t word)
    {
        const SDL_Color c = Palette::GenesisToSdlColour(word);
        return static_cast<uint32_t>(c.r) << 24 | static_cast<uint32_t>(c.g) << 16 | static_cast<uint32_t>(c.b) << 8 | 0xFF;
    }
    // A colour that has no slot, a fade's level (0 to 7) down: 30 a step
    uint32_t Darker(uint32_t rgba, int level)
    {
        uint32_t out = rgba & 0xFF;
        for (const int shift : {24, 16, 8})
        {
            const int channel = static_cast<int>(rgba >> shift & 0xFF) - 30 * level;
            out |= static_cast<uint32_t>(level >= 7 ? 0 : std::max(channel, 0)) << shift;
        }
        return out;
    }
    uint32_t SlotColour(const Shown& shown, int slot)
    {
        const auto i = static_cast<std::size_t>(slot);
        return shown.session_shade && slot < shown.session_shade->slots ? Display(Palette::Shade(shown.palette->base[i], shown.session_shade->level)) : Display(shown.palette->active[i]);
    }
    int Level(const Shown& shown, int slot)
    {
        return shown.session_shade && slot < shown.session_shade->slots ? shown.session_shade->level : shown.palette->level[static_cast<std::size_t>(slot)];
    }
    // A placed picture's colour at a point of the frame, in pixels of it, pixel to a game pixel: none if it
    // isn't there or is transparent
    std::optional<uint32_t> ColourAt(const Shown& shown, const Placed& placed, int x, int y, int pixel)
    {
        const Picture& p = *placed.picture;
        if (placed.hidden)
        {
            return std::nullopt;
        }
        int cell_x = 0, cell_y = 0, width = p.width, height = p.height;
        if (p.cell_width > 0)
        {
            width = p.cell_width * p.pixel_scale;
            height = p.cell_height * p.pixel_scale;
            const int columns = p.width / width;
            cell_x = placed.frame % columns * width;
            cell_y = placed.frame / columns * height;
        }
        const int left = (x - (placed.x - p.origin_x) * pixel), top = (y - (placed.y - p.origin_y) * pixel);
        if (left < 0 || top < 0 || left >= width * pixel / p.pixel_scale || top >= height * pixel / p.pixel_scale)
        {
            return std::nullopt;
        }
        const int px = left * p.pixel_scale / pixel + cell_x, py = top * p.pixel_scale / pixel + cell_y;
        const auto at = static_cast<std::size_t>(py * p.width + px);
        if (p.colours == ImageColours::RGB)
        {
            const uint32_t colour = Darker(p.rgba[at], Level(shown, p.fade_with));
            return (colour & 0xFF) != 0 ? std::optional(colour) : std::nullopt;
        }
        const int value = p.slots[at];
        if (value == 255)
        {
            return std::nullopt;
        }
        return value < 64 ? SlotColour(shown, value) : Darker(p.own.rgba[static_cast<std::size_t>(value)], Level(shown, p.fade_with));
    }
    // The uppermost of a list's: of the sprites the first, of the others the last
    std::optional<uint32_t> ListAt(const Shown& shown, std::vector<Placed> list, bool first, int x, int y, int pixel)
    {
        if (!first)
        {
            std::reverse(list.begin(), list.end());
        }
        for (const Placed& placed : list)
        {
            if (const auto colour = ColourAt(shown, placed, x, y, pixel))
            {
                return colour;
            }
        }
        return std::nullopt;
    }

    // Every pixel of the window. left, top: the frame's corner; pixel: its game pixels' size
    void Compare(const Shot& shot, const Shown& shown, int left, int top, int pixel, const std::string& name)
    {
        int wrong = 0;
        std::string first;
        for (int y = 0; y < shot.height; ++y)
        {
            for (int x = 0; x < shot.width; ++x)
            {
                uint32_t expected = BLACK;
                if (!shown.black)
                {
                    auto colour = ListAt(shown, shown.overlays, false, x - left, y - top, pixel);
                    colour = colour ? colour : ListAt(shown, shown.sprites, true, x - left, y - top, pixel);
                    expected = colour.value_or(ListAt(shown, shown.pictures, false, x - left, y - top, pixel).value_or(BLACK));
                }
                if (shot.At(x, y) != expected && wrong++ == 0)
                {
                    first = "; at " + std::to_string(x) + ", " + std::to_string(y) + " " + Hex(shot.At(x, y)) + " for " + Hex(expected);
                }
            }
        }
        CHECK_MSG(wrong == 0, name + ": " + std::to_string(wrong) + " pixels differ" + first);
    }

    // ---- The frame's place

    void TestPlace()
    {
        struct Case
        {
            int width, height, pixel, frame_width, frame_height, left, top;
        };
        for (const Case& c : {
                 Case{1024, 768, 1, 320, 224, 352, 272}, {1024, 768, 2, 320, 224, 192, 160}, {1024, 768, 3, 320, 224, 30, 48},
                 {320, 224, 1, 320, 224, 0, 0}, {2400, 1080, 4, 320, 224, 560, 92}, {1280, 720, 2, 320, 224, 320, 136},
                 // Odd margins: a game pixel nearer the corner; and pixels over besides
                 {325, 227, 1, 320, 224, 2, 1}, {653, 455, 2, 320, 224, 6, 2},
                 // Too big: cut as much either side, the odd one on the left
                 {300, 200, 1, 320, 224, -10, -12}, {301, 201, 1, 320, 224, -10, -12}, {599, 399, 2, 320, 224, -22, -26},
                 // Others
                 {1024, 768, 2, 400, 300, 112, 84}, {1280, 720, 1, 640, 448, 320, 136},
             })
        {
            const SDL_Rect at = Graphics::ScreenFrameOutputPixels(c.width, c.height, c.pixel, c.frame_width, c.frame_height);
            CHECK_MSG(at.x == c.left && at.y == c.top && at.w == c.frame_width * c.pixel && at.h == c.frame_height * c.pixel,
                      std::to_string(c.frame_width) + "x" + std::to_string(c.frame_height) + " at " + std::to_string(c.pixel) + " in " + std::to_string(c.width) + "x" + std::to_string(c.height) +
                          ": " + std::to_string(at.x) + ", " + std::to_string(at.y));
        }
        // The rooms' size, whatever it is, for the game's own frame; a smaller for one that wouldn't fit
        for (int width = 320; width < 3000; width += 97)
        {
            for (int height = 224; height < 2000; height += 71)
            {
                for (const float scale : {1.0f, 1.25f, 1.5f, 2.0f, 3.0f})
                {
                    const int rooms = Graphics::ChoosePixelSize(width, height, scale);
                    CHECK_EQ(Graphics::ScreenPixelSize(width, height, rooms, 320, 224), rooms);
                }
            }
        }
        CHECK_EQ(Graphics::ScreenPixelSize(1280, 720, 2, 640, 448), 1);
        CHECK_EQ(Graphics::ScreenPixelSize(1280, 896, 2, 640, 448), 2);
        CHECK_EQ(Graphics::ScreenPixelSize(1279, 896, 2, 640, 448), 1);
        CHECK_EQ(Graphics::ScreenPixelSize(1024, 768, 3, 400, 300), 2);
        CHECK_EQ(Graphics::ScreenPixelSize(300, 200, 1, 320, 224), 1);
        CHECK_EQ(Graphics::ScreenPixelSize(600, 400, 2, 2000, 10), 1);
        // In view units, two to a game pixel of the rooms'
        for (const int pixel : {1, 2, 3})
        {
            const Window window(1024, 768, pixel);
            const SDL_FRect frame = window.graphics->GetScreenFrame(320, 224);
            const float unit = 2.0f / static_cast<float>(pixel);
            const int left[] = {352, 192, 30}, top[] = {272, 160, 48};
            CHECK(frame.x == left[pixel - 1] * unit && frame.y == top[pixel - 1] * unit && frame.w == 640 && frame.h == 448);
        }
    }

    // ---- Hand-made screens

    struct Scene
    {
        std::vector<std::unique_ptr<Picture>> made;
        RamPalette palette;
        Shown shown;

        Picture* Make(std::mt19937& random, int width, int height, int scale, bool rgb)
        {
            made.push_back(std::make_unique<Picture>());
            Picture& p = *made.back();
            p.width = width * scale;
            p.height = height * scale;
            p.pixel_scale = scale;
            p.fade_with = static_cast<int>(random() % 64);
            p.origin_x = static_cast<int>(random() % 9) - 4;
            p.origin_y = static_cast<int>(random() % 9) - 4;
            if (rgb)
            {
                p.colours = ImageColours::RGB;
                for (int i = 0; i < p.width * p.height; ++i)
                {
                    p.rgba.push_back(random() % 4 == 0 ? static_cast<uint32_t>(random()) & 0xFFFFFF00 : static_cast<uint32_t>(random()) | 0xFF);
                }
                return &p;
            }
            for (int value = 64; value < 255; value += 1 + static_cast<int>(random() % 30))
            {
                p.own.Set(value, static_cast<uint32_t>(random()) | 0xFF);
            }
            p.own.Set(254, 0xFF8040FF);
            std::vector<uint8_t> values{255, 255, 0, 63, 254};
            for (int value = 64; value < 255; ++value)
            {
                if (p.own.Has(value))
                {
                    values.push_back(static_cast<uint8_t>(value));
                }
            }
            for (int i = 0; i < p.width * p.height; ++i)
            {
                p.slots.push_back(random() % 2 == 0 ? static_cast<uint8_t>(random() % 64) : values[random() % values.size()]);
            }
            return &p;
        }
        static Picture* Sheet(Picture* p, int columns, int rows, int frames)
        {
            p->cell_width = p->width / p->pixel_scale / columns;
            p->cell_height = p->height / p->pixel_scale / rows;
            p->frame_count = frames;
            return p;
        }

        // pixel: the window's pixels to a game pixel, which finer pictures divide
        Scene(unsigned seed, int pixel)
        {
            std::mt19937 random(seed);
            for (std::size_t i = 0; i < 64; ++i)
            {
                palette.base[i] = static_cast<uint16_t>(random() & 0x0EEE);
                palette.active[i] = static_cast<uint16_t>(random() & 0x0EEE);
                palette.level[i] = static_cast<int8_t>(random() % 8);
            }
            shown.frame_width = 320;
            shown.frame_height = 224;
            shown.palette = &palette;
            if (seed % 3 == 1)
            {
                shown.session_shade = SessionShade{static_cast<int>(random() % 8), seed % 2 == 0 ? 58 : 64};
            }
            const int fine = pixel;
            shown.pictures = {{Make(random, 60, 40, 1, false), 0, 20, 30}, {Make(random, 50, 50, fine, false), 0, 50, 50}, {Make(random, 40, 20, 1, true), 0, 70, 40},
                              {Make(random, 30, 30, fine, true), 0, 300, 200}};
            const Picture* sheet = Sheet(Make(random, 48, 32, 1, false), 3, 2, 5);
            const Picture* fine_sheet = Sheet(Make(random, 32, 16, fine, seed % 2 == 0), 2, 1, 2);
            shown.sprites = {{sheet, 4, 60, 60}, {sheet, 1, 66, 64}, {fine_sheet, 1, 72, 66}, {sheet, 2, 64, 70, true}, {fine_sheet, 0, -20, 100}, {sheet, 3, 318, 226}, {sheet, 0, 150, -9}};
            shown.overlays = {{Make(random, 20, 60, 1, true), 0, 64, 30}, {Make(random, 20, 20, 1, false), 0, 70, 60}};
        }
    };

    struct Place
    {
        int width, height, pixel, left, top;
    };
    constexpr Place PLACES[] = {{1024, 768, 1, 352, 272}, {1024, 768, 2, 192, 160}, {1024, 768, 3, 30, 48}, {1280, 720, 2, 320, 136}, {653, 455, 2, 6, 2}};

    std::string Name(const Place& place)
    {
        return std::to_string(place.width) + "x" + std::to_string(place.height) + " at " + std::to_string(place.pixel);
    }

    void TestScenes()
    {
        unsigned seed = 0;
        for (const Place& place : PLACES)
        {
            for (const int max_texture : {0, 7})
            {
                const Window window(place.width, place.height, place.pixel, max_texture);
                for (const bool indexed : {false, true})
                {
                    window.view->UseIndexedTextures(indexed);
                    const std::string name = Name(place) + (indexed ? ", 8-bit" : ", 32-bit") + (max_texture > 0 ? ", in pieces" : "");
                    Scene scene(++seed, place.pixel);
                    if (indexed)
                    {
                        // Without those the window's edge cuts: the software renderer, which the engine gives
                        // 32-bit ones, puts a scaled 8-bit texture's pixels wrong there
                        scene.shown.sprites.resize(4);
                    }
                    window.view->Show(&scene.shown);
                    Compare(window.Draw(), scene.shown, place.left, place.top, place.pixel, name);
                    // The colours as the next frames have them: words, levels, the session's fade
                    for (const int level : {3, 7, 0})
                    {
                        std::rotate(scene.palette.active.begin(), scene.palette.active.begin() + 5, scene.palette.active.end());
                        scene.palette.level.fill(static_cast<int8_t>(level));
                        scene.shown.session_shade = level == 3 ? std::optional(SessionShade{2, 58}) : std::nullopt;
                        window.view->Show(&scene.shown);
                        Compare(window.Draw(), scene.shown, place.left, place.top, place.pixel, name + ", faded " + std::to_string(level));
                    }
                }
            }
        }
    }

    void TestShows()
    {
        const Place& place = PLACES[1];
        const Window window(place.width, place.height, place.pixel);
        Scene scene(99, place.pixel);
        const auto black = [&](const std::string& name) {
            const Shot shot = window.Draw();
            CHECK_MSG(std::all_of(shot.pixels.begin(), shot.pixels.end(), [](uint32_t c) { return c == BLACK; }), name + " shows nothing");
        };
        black("a view with no screen");
        window.view->Show(&scene.shown);
        Compare(window.Draw(), scene.shown, place.left, place.top, place.pixel, "a screen");
        scene.shown.black = true;
        window.view->Show(&scene.shown);
        black("a black frame");
        scene.shown.black = false;
        window.view->Show(&scene.shown);
        Compare(window.Draw(), scene.shown, place.left, place.top, place.pixel, "the screen after it");
        // Another picture at the same address, as one made anew for each screen may be
        for (auto& picture : scene.made)
        {
            std::rotate(picture->slots.begin(), picture->slots.begin() + static_cast<std::ptrdiff_t>(picture->slots.size() / 3), picture->slots.end());
            std::rotate(picture->rgba.begin(), picture->rgba.begin() + static_cast<std::ptrdiff_t>(picture->rgba.size() / 3), picture->rgba.end());
        }
        window.view->Show(&scene.shown);
        Compare(window.Draw(), scene.shown, place.left, place.top, place.pixel, "other pictures in the same place");
        window.view->Show(nullptr);
        black("no screen");
        // The parts may outlast the view
        Drawables parts;
        {
            ScreenView gone(window.graphics);
            gone.Show(&scene.shown);
            parts = {gone.GetPictures(), gone.GetSprites(), gone.GetOverlays()};
            Compare(window.Draw(parts), scene.shown, place.left, place.top, place.pixel, "another view's");
        }
        const Shot left = window.Draw(parts);
        CHECK(std::all_of(left.pixels.begin(), left.pixels.end(), [](uint32_t c) { return c == BLACK; }));
    }

    // An image in as many textures as the largest allows, each whole game pixels but at the far edges
    void TestPieces()
    {
        const Window window(320, 224, 1);
        const auto pieces = [&](int max_size, int multiple) {
            return ImageTexture(window.graphics->GetRenderer(), 20, 15, {max_size, multiple, false}).GetTextureCount();
        };
        CHECK_EQ(pieces(0, 1), 1u);
        CHECK_EQ(pieces(20, 3), 1u);
        CHECK_EQ(pieces(19, 1), 2u);
        CHECK_EQ(pieces(7, 1), 9u);
        CHECK_EQ(pieces(7, 3), 12u);
        // A game pixel bigger than the largest is cut, into no more than it takes
        CHECK_EQ(pieces(7, 8), 9u);
    }

    // A frame bigger than the window at the rooms' size, at the size it fits; and a finer picture drawn
    // at less than its pixels still covers what it does at 1:1
    void TestSizes()
    {
        struct Case
        {
            Place place; // pixel: the rooms'
            int frame_width, frame_height, pixel;
        };
        for (const Case& c : {Case{{1280, 720, 2, 320, 136}, 640, 448, 1}, Case{{1024, 768, 3, 112, 84}, 400, 300, 2}, Case{{1024, 768, 2, -88, -116}, 1200, 1000, 1}})
        {
            const Window window(c.place.width, c.place.height, c.place.pixel);
            Scene scene(7, c.pixel);
            scene.shown.frame_width = c.frame_width;
            scene.shown.frame_height = c.frame_height;
            std::mt19937 random(8);
            Picture* whole = scene.Make(random, c.frame_width, c.frame_height, 1, false);
            whole->origin_x = whole->origin_y = 0;
            scene.shown.pictures.insert(scene.shown.pictures.begin(), {whole, 0, 0, 0});
            window.view->Show(&scene.shown);
            Compare(window.Draw(), scene.shown, c.place.left, c.place.top, c.pixel, std::to_string(c.frame_width) + "x" + std::to_string(c.frame_height) + " in " + Name(c.place));
        }
        for (const int pixel : {1, 3})
        {
            const Place& place = PLACES[pixel - 1];
            const Window window(place.width, place.height, place.pixel);
            Picture fine;
            fine.width = 2 * 21;
            fine.height = 2 * 13;
            fine.pixel_scale = 2;
            fine.slots.assign(static_cast<std::size_t>(fine.width * fine.height), 5);
            RamPalette palette;
            palette.Write(5, 0x0EEE);
            Shown shown;
            shown.frame_width = 320;
            shown.frame_height = 224;
            shown.palette = &palette;
            shown.pictures = {{&fine, 0, 10, 20}};
            window.view->Show(&shown);
            const Shot shot = window.Draw();
            int wrong = 0;
            for (int y = 0; y < shot.height; ++y)
            {
                for (int x = 0; x < shot.width; ++x)
                {
                    const int gx = x - place.left - 10 * pixel, gy = y - place.top - 20 * pixel;
                    wrong += (shot.At(x, y) == 0xD2D2D2FF) == (gx >= 0 && gy >= 0 && gx < 21 * pixel && gy < 13 * pixel) ? 0 : 1;
                }
            }
            CHECK_MSG(wrong == 0, "a picture of 2 pixels a game pixel, at " + std::to_string(pixel) + ": " + std::to_string(wrong) + " pixels differ");
        }
    }

    // ---- An archive's screens

    struct Ui
    {
        std::shared_ptr<Texture> tiles;
        std::shared_ptr<Palette> palette;
        std::shared_ptr<Hud> hud;
        Ui(const Window& window, const AssetSource& assets)
            : tiles(std::make_shared<Texture>(window.graphics, assets.GetTileImages("StatusBarGfx", AllowedColours::RGB))),
              palette(std::make_shared<Palette>(assets.ReadPaletteLine("StatusBarPal", 10, 14, "the status bar's palette", true), 10, 14)),
              hud(std::make_shared<Hud>(tiles, palette))
        {
            tiles->Show(palette->Shown());
            hud->SetExternalWidthTiles(window.graphics->GetWholeWidth() / static_cast<unsigned>(hud->tile_width));
            hud->SetState(MakeNewGame(assets));
        }
    };

    // A screen's frame on its own, as the start-up has it, and with the HUD as the rooms' screens do
    void CheckFrame(const Window& window, const Place& place, const Ui& ui, const Shown& shown, const std::string& name, bool over_hud = false)
    {
        window.view->Show(&shown);
        const Shot alone = window.Draw();
        Compare(alone, shown, place.left, place.top, place.pixel, name + ", " + Name(place));
        const auto lit = std::count_if(alone.pixels.begin(), alone.pixels.end(), [](uint32_t c) { return c != BLACK; });
        CHECK_MSG(lit > 1000, name + ": " + std::to_string(lit) + " pixels are lit");

        const Shot hud = window.Draw({ui.hud});
        const Shot all = window.Draw({window.view->GetPictures(), ui.hud, window.view->GetSprites(), window.view->GetOverlays()});
        const int band = 24 * place.pixel;
        int wrong = 0, over = 0, hud_lit = 0;
        for (int y = 0; y < all.height; ++y)
        {
            for (int x = 0; x < all.width; ++x)
            {
                // The sprites over the HUD, and it over the rest; its bar is opaque, and ends at its band
                const auto sprite = ListAt(shown, shown.sprites, true, x - place.left, y - place.top, place.pixel);
                const bool bar = y < band && x < static_cast<int>(ui.hud->GetExternalWidthPixels()) * place.pixel / 2;
                wrong += all.At(x, y) == (sprite ? *sprite : bar ? hud.At(x, y) : alone.At(x, y)) ? 0 : 1;
                over += sprite && bar ? 1 : 0;
                hud_lit += hud.At(x, y) != BLACK ? 1 : 0;
            }
        }
        CHECK_MSG(wrong == 0 && hud_lit > 100, name + ", " + Name(place) + ": " + std::to_string(wrong) + " pixels differ with the HUD");
        if (over_hud)
        {
            CHECK_MSG((over > 0) == (place.top < 20 * place.pixel), name + ", " + Name(place) + ": " + std::to_string(over) + " of the sprites' pixels over the HUD");
        }
    }

    void CheckLithographBox(const Window& window, const Place& place, const Ui& ui, std::shared_ptr<const AssetSource> assets, const TextFont& font, const Shown& shown)
    {
        const float units = static_cast<float>(Graphics::UNITS_PER_GAME_PIXEL);
        auto box = std::make_shared<DialogueBox>(window.graphics, assets, std::make_shared<const TextFont>(font), ui.tiles, ui.palette, 0.0f, 0.0f, units);
        // (main's LayOutUi)
        const auto snap = [units](float at) { return std::floor(at / units) * units; };
        const float x = snap((static_cast<float>(window.graphics->GetWholeWidth()) - static_cast<float>(box->GetWidthPixels())) / 2),
                    y = snap(static_cast<float>(window.graphics->GetWholeHeight()) - static_cast<float>(box->GetHeightPixels()));
        box->SetPosition(x, y);
        box->GetPrinter().LoadTextboxGraphics();
        while (box->GetPrinter().Step({}))
        {
        }
        window.view->Show(&shown);
        const Shot without = window.Draw({window.view->GetPictures(), ui.hud, window.view->GetSprites(), window.view->GetOverlays()});
        const Shot with = window.Draw({window.view->GetPictures(), ui.hud, window.view->GetSprites(), window.view->GetOverlays(), box});
        const int left = static_cast<int>(x) * place.pixel / 2, top = static_cast<int>(y) * place.pixel / 2;
        int inside = 0, outside = 0;
        for (int py = 0; py < with.height; ++py)
        {
            for (int px = 0; px < with.width; ++px)
            {
                const bool in = px >= left && py >= top && px < left + 320 * place.pixel && py < top + 64 * place.pixel;
                (in ? inside : outside) += with.At(px, py) != without.At(px, py) ? 1 : 0;
            }
        }
        CHECK_MSG(outside == 0 && inside > 100, "the lithograph with its textbox, " + Name(place) + ": " + std::to_string(inside) + " pixels in the box differ, " + std::to_string(outside) + " outside it");
    }

    void CheckArchive(const std::string& path)
    {
        const std::shared_ptr<const AssetSource> assets = OpenAssetSource(path);
        const auto data = assets->GetScreenData();
        CHECK_MSG(data->islandmap && data->lithograph && data->startup, path + ": " + data->islandmap_error + data->lithograph_error + data->startup_error);
        if (!data->islandmap || !data->lithograph || !data->startup)
        {
            return;
        }
        TextFont font = LoadDefaultAssets(ENGINE_ASSETS_DIR).main_font;
        assets->GetTextEncoding().MergeMainFont(font, assets->GetTileImages("MainFont"));
        // The place nearest the top, which takes Friday over the HUD
        const auto& rules = data->islandmap->rules;
        const auto top = [&rules](const IslandMapRules::Location& of) { return of.location < 0 ? 1000 : rules.friday_coords[static_cast<std::size_t>(of.location)].y; };
        const int room = std::min_element(rules.locations.begin(), rules.locations.end(), [&](const auto& a, const auto& b) { return top(a) < top(b); })->room;
        const auto label = MakeIslandMapLabel(rules, room, font, [&](int id) { return assets->GetItemOrMenuString(static_cast<uint16_t>(id)); });
        CHECK_MSG(label.has_value(), path + ": the map's label");

        // The last with no margin: the game's screen
        for (const Place& place : {PLACES[0], PLACES[2], PLACES[3], Place{640, 448, 2, 0, 0}})
        {
            const Window window(place.width, place.height, place.pixel);
            const Ui ui(window, *assets);
            const auto check = [&](const Shown& shown, const std::string& name, bool over_hud = false) { CheckFrame(window, place, ui, shown, path + ": " + name, over_hud); };

            // The flight: Friday where she's over the game's HUD, at her first; circling; and the route at its end
            IslandMap map(data, 3, room, label);
            screens_test::TestHost host;
            host.pad = [](long frame) { return frame > 400 && frame < 410 ? uint8_t{0x10} : uint8_t{0}; };
            bool over = false;
            int frame = 0;
            for (Wait wait = map.Step(host); wait != Wait::DONE && frame < 2000; wait = map.Step(host), ++frame)
            {
                host.Frame(wait);
                const Shown* shown = map.GetShown();
                if (!shown || shown->palette->level[0] > 2)
                {
                    continue;
                }
                const auto friday = std::find_if(shown->sprites.begin(), shown->sprites.end(), [](const Placed& p) { return p.role == Role::FRIDAY; });
                if (!over && friday != shown->sprites.end() && !friday->hidden && friday->y > 2 && friday->y < 14 && friday->x > 8 && friday->x < 290)
                {
                    over = true;
                    check(*shown, "the flight, Friday over the HUD", true);
                }
                if (frame == 300)
                {
                    check(*shown, "the flight, Friday round the place");
                }
            }
            CHECK_MSG(over, path + ": Friday flies over the HUD");
            {
                IslandMap route(data, 0, room, std::nullopt);
                screens_test::TestHost still;
                std::optional<Shown> last;
                RamPalette palette;
                for (Wait wait = route.Step(still); wait != Wait::DONE; wait = route.Step(still))
                {
                    still.Frame(wait);
                    if (const Shown* shown = route.GetShown(); shown && shown->palette->level[1] == 0 && !shown->sprites.empty())
                    {
                        last = *shown;
                        palette = *shown->palette;
                    }
                }
                CHECK_MSG(last.has_value(), path + ": the route shows");
                if (last)
                {
                    last->palette = &palette;
                    check(*last, "the route at its end");
                }
            }
            {
                Lithograph lithograph(data);
                screens_test::TestHost still;
                for (Wait wait = lithograph.Step(still); wait != Wait::DONE; wait = lithograph.Step(still))
                {
                    still.Frame(wait);
                }
                check(*lithograph.GetShown(), "the lithograph");
                CheckLithographBox(window, place, ui, assets, font, *lithograph.GetShown());
                lithograph.SetDarkness(1, false);
                check(*lithograph.GetShown(), "the lithograph under the room's fade");
            }
            // The start-up: each logo lit, and the title as it builds up, at the swap and finished
            boot::BootSequence boot(data, false, [](LagSite) { return Lag{}; });
            const int title = 269 + 208 + 1;
            bool after = false;
            for (int tick = 0; tick < title + 500; ++tick)
            {
                boot.Step(Joypad());
                const Shown& shown = boot.GetShown();
                const bool at_swap = tick > title && !after && shown.pictures[0].picture == &data->pictures.at(data->layout->title.after[0].name);
                if (tick == 60 || tick == 269 + 60 || tick == title + 100 || at_swap || tick == title + 499)
                {
                    after = after || at_swap;
                    check(shown, tick == 60 ? "the Sega logo" : tick < title ? "the Climax logo" : tick == title + 100 ? "the title's sweep" : at_swap ? "the title's swap" : "the finished title");
                }
            }
            CHECK_MSG(after, path + ": the title's swap");
        }
    }
}

int main(int argc, char** argv)
{
    try
    {
        TestPlace();
        TestScenes();
        TestShows();
        TestPieces();
        TestSizes();
        for (int i = 1; i < argc; ++i)
        {
            CheckArchive(argv[i]);
        }
    }
    catch (const std::exception& e)
    {
        CHECK_MSG(false, std::string("threw: ") + e.what());
    }
    std::printf("screens_draw_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
