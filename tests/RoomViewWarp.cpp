// room_view_warp_test: RoomView's rows moved across each on its own (SetRowWarp: the Spell Book's
// ripple, to a part of a pixel; the tree warp's waves, whole pixels). First the strips it works out
// (WarpRows), then the pictures: on a hand-made room in which no two columns look alike, at one and at
// four output pixels to a game pixel, with 8-bit textures (the software renderer's at one to one only)
// and with 32-bit ones, through SDL's software renderer in a window of the dummy video driver, and through OpenGL ES 2 (the web page's, which draws
// the strips as one mesh) where SDL's offscreen video driver has it: otherwise that part is left out,
// and says so. Needs no ROM or archive.
#include "Check.h"
#include "GameRandom.h"
#include "Graphics.h"
#include "RetailSine.h"
#include "RoomView.h"
#include "VisualEffect.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using Warp = RoomView::RowWarp;

    constexpr int WIDTH = 160;
    constexpr int HEIGHT = 96;
    constexpr int SPRITE_SHEET = 1;
    constexpr int SPRITE_SIZE = 8;
    constexpr int CENTRE_X = 90, CENTRE_Y = 70;

    // ---- The strips

    // How far a strip moved, in game pixels: where its left texel is drawn, against where the view has it
    float Moved(const RoomView::WarpedRow& row, const SDL_FRect& view, float scale)
    {
        return row.dst.x / scale - (row.src.x - view.x);
    }

    void WholeRows()
    {
        // The view inside the image, and over each of its edges
        constexpr int IMAGE_W = 200, IMAGE_H = 120;
        const std::vector<float> offsets{0, 1, -1, 7, -12, 300, 3};
        for (const SDL_FRect& view : {SDL_FRect{20, 10, 100, 60}, {-30, -8, 100, 60}, {150, 90, 100, 60}, {-20, -20, 300, 200}})
        {
            for (const float scale : {1.0f, 3.0f})
            {
                const auto rows = RoomView::WarpRows({offsets, false}, view, IMAGE_W, IMAGE_H, scale);
                std::size_t at = 0;
                bool same = true;
                for (int y = 0; y < static_cast<int>(view.h); ++y)
                {
                    const float offset = offsets[std::min<std::size_t>(static_cast<std::size_t>(y), offsets.size() - 1)];
                    const float left = std::max(0.0f, view.x - offset);
                    const float right = std::min(static_cast<float>(IMAGE_W), view.x - offset + view.w);
                    if (view.y + static_cast<float>(y) < 0 || view.y + static_cast<float>(y) >= IMAGE_H || right <= left)
                    {
                        continue;
                    }
                    if (at >= rows.size())
                    {
                        same = false;
                        break;
                    }
                    const RoomView::WarpedRow& row = rows[at++];
                    same = same && row.src.x == left && row.src.y == view.y + static_cast<float>(y) && row.src.w == right - left &&
                           row.src.h == 1 && row.dst.x == (left - view.x + offset) * scale && row.dst.y == static_cast<float>(y) * scale &&
                           row.dst.w == row.src.w * scale && row.dst.h == scale;
                }
                CHECK_MSG(same && at == rows.size(), "a strip a game row, each by its own offset");
            }
        }
        CHECK(RoomView::WarpRows({}, {0, 0, 10, 10}, 10, 10, 1).empty());
    }

    void SmoothRows()
    {
        constexpr float SCALE = 4.0f;
        const SDL_FRect view{50, 20, 40, 3};
        const Warp warp{{0.0f, 1.0f, -0.5f}, true};
        const auto rows = RoomView::WarpRows(warp, view, 200, 100, SCALE);
        CHECK_EQ(rows.size(), std::size_t{12}); // One of the output's rows each
        // A game row's offset at its middle, and between two rows' middles the way from one to the other:
        // the first row's above its middle, the last's below it
        const std::vector<float> expected{0,      0,       0.125f, 0.375f, 0.625f,  0.875f,
                                          0.8125f, 0.4375f, 0.0625f, -0.3125f, -0.5f, -0.5f};
        for (std::size_t k = 0; k < rows.size() && k < expected.size(); ++k)
        {
            const std::string where = "output row " + std::to_string(k);
            CHECK_MSG(std::abs(Moved(rows[k], view, SCALE) - expected[k]) < 0.0001f,
                      where + " moves " + std::to_string(Moved(rows[k], view, SCALE)) + ", not " + std::to_string(expected[k]));
            CHECK_MSG(rows[k].src.y == 20.0f + static_cast<float>(k / 4) && rows[k].src.h == 1.0f, where + " shows its game row");
            CHECK_MSG(rows[k].dst.y == static_cast<float>(k) && rows[k].dst.h == 1.0f, where + " is one row high");
            CHECK_MSG(rows[k].src.x == std::floor(rows[k].src.x) && rows[k].src.w == std::floor(rows[k].src.w), where + ": whole texels");
            CHECK_MSG(rows[k].dst.x <= 0.0f && rows[k].dst.x + rows[k].dst.w >= view.w * SCALE, where + " fills the view");
        }
    }

    // ---- The pictures

    std::vector<uint8_t> Patterned(int seed)
    {
        std::vector<uint8_t> tile(64);
        for (int i = 0; i < 64; ++i)
        {
            tile[static_cast<std::size_t>(i)] = static_cast<uint8_t>(1 + (i * i * 5 + i * (seed + 3) + seed * 7) % 14);
        }
        return tile;
    }

    RoomGraphics MakeRoom()
    {
        RoomGraphics room;
        room.map.left = 2;
        room.map.top = 1;
        room.map.width = 4;
        room.map.height = 3;
        room.map.foreground = {1, 0, 2, 1, 0, 1, 2, 0, 0, 2, 1, 1};
        room.map.background = {0, 2, 1, 0, 1, 0, 0, 2, 2, 1, 0, 0};
        room.tileset.width = room.tileset.height = 8;
        room.tileset.bpp = 4;
        room.tileset.tiles = {std::vector<uint8_t>(64, 0), Patterned(1), Patterned(2), Patterned(5), Patterned(9)};
        RoomBlock blank, one, two;
        one.tiles = {1, 2, 3, 4};
        two.tiles = {4, 1, 2, 3};
        room.blocks = {blank, one, two};
        for (std::size_t i = 1; i < 15; ++i)
        {
            room.palette.words[i] = static_cast<uint16_t>((i * 2 % 16) | (i * 6 % 16 & 0xE) << 4 | (i / 2 * 2) << 8);
        }
        return room;
    }

    std::shared_ptr<const SpriteSheet> MakeSheet()
    {
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = SPRITE_SIZE;
        sheet->origin_x = sheet->origin_y = 0;
        sheet->frames = {std::vector<uint8_t>(SPRITE_SIZE * SPRITE_SIZE, 12)};
        sheet->animations.assign(1, {0});
        return sheet;
    }

    struct Picture
    {
        int w = 0, h = 0;
        std::vector<uint32_t> pixels;
        uint32_t At(int x, int y) const { return pixels[static_cast<std::size_t>(y * w + x)]; }
        bool operator==(const Picture&) const = default;
    };

    // SDL's video with this driver, its renderers this one, whatever the environment says. For each
    // Graphics: the one before quit SDL as it went (and SDL forgets its hints then, so the next would
    // be a window on the desktop)
    struct Drivers
    {
        const char* video;
        const char* renderer;
        void Start() const
        {
            SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, video, SDL_HINT_OVERRIDE);
            SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, renderer, SDL_HINT_OVERRIDE);
            if (!SDL_Init(SDL_INIT_VIDEO))
            {
                throw std::runtime_error(std::string("SDL_Init: ") + SDL_GetError());
            }
        }
    };

    std::shared_ptr<Graphics> Window(const Drivers& drivers, int scale)
    {
        drivers.Start();
        auto graphics = std::make_shared<Graphics>(WIDTH * scale, HEIGHT * scale, "RoomView warp test");
        const char* video = SDL_GetCurrentVideoDriver();
        const char* name = SDL_GetRendererName(graphics->GetRenderer());
        if (!video || std::string(video) != drivers.video || !name || std::string(name) != drivers.renderer)
        {
            throw std::runtime_error(std::string("SDL's drivers are ") + (video ? video : "none") + " and " + (name ? name : "none"));
        }
        return graphics;
    }

    struct Scene
    {
        std::shared_ptr<Graphics> graphics;
        std::unique_ptr<RoomView> view;
        int scale;

        Scene(const Drivers& drivers, bool indexed, int scale)
            : graphics(Window(drivers, scale)),
              view(std::make_unique<RoomView>(graphics, static_cast<float>(scale) / Units(*graphics))), scale(scale)
        {
            view->UseIndexedTextures(indexed);
            view->SetSineTable(RetailSine());
            view->SetRoom(MakeRoom());
            view->CentreOn(CENTRE_X, CENTRE_Y);
        }

        // The output's pixels to one of Graphics' units, which the view's scale is in
        static float Units(Graphics& graphics)
        {
            float x = 1.0f, y = 1.0f;
            SDL_GetRenderScale(graphics.GetRenderer(), &x, &y);
            return y;
        }

        void ShowSprite(int x)
        {
            view->SetSpriteSheet(SPRITE_SHEET, MakeSheet());
            PaletteLine line;
            line.words[12] = 0x0EEE;
            view->SetSpritePalette(0, line, 0);
            view->ShowSprites({RoomView::SpriteDraw{SPRITE_SHEET, 0, SpritePaletteRef::Own(0), PixelPosition{x, CENTRE_Y}, false, true}});
        }

        Picture Shoot()
        {
            SDL_Renderer* renderer = graphics->GetRenderer();
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            view->Draw(renderer);
            Picture picture;
            SDL_Surface* surface = SDL_RenderReadPixels(renderer, nullptr);
            if (!surface)
            {
                return picture;
            }
            picture.w = surface->w;
            picture.h = surface->h;
            for (int y = 0; y < surface->h; ++y)
            {
                for (int x = 0; x < surface->w; ++x)
                {
                    SDL_Color c{0, 0, 0, 255};
                    SDL_ReadSurfacePixel(surface, x, y, &c.r, &c.g, &c.b, &c.a);
                    picture.pixels.push_back(static_cast<uint32_t>(c.r) << 16 | static_cast<uint32_t>(c.g) << 8 | c.b);
                }
            }
            SDL_DestroySurface(surface);
            return picture;
        }
    };

    // The pixels of shown that aren't still's moved right by its row's offset (in output pixels), of
    // those still has
    int Differ(const Picture& still, const Picture& shown, const std::vector<int>& moved)
    {
        int differ = 0;
        for (int y = 0; y < still.h; ++y)
        {
            const int by = moved[static_cast<std::size_t>(y)];
            for (int x = std::max(0, by); x < std::min(still.w, still.w + by); ++x)
            {
                differ += shown.At(x, y) != still.At(x - by, y);
            }
        }
        return differ;
    }

    // The pictures this renderer makes, for the other's to be compared with
    std::vector<Picture> Pictures(const Drivers& drivers, bool indexed, int scale)
    {
        const std::string mode = drivers.renderer + std::string(indexed ? ", 8-bit" : ", 32-bit") + ", x" + std::to_string(scale);
        Scene scene(drivers, indexed, scale);
        const Picture still = scene.Shoot();
        CHECK_MSG(still.w == WIDTH * scale && still.h == HEIGHT * scale, mode + ": the view read back");
        if (still.pixels.empty())
        {
            return {};
        }
        CHECK_MSG(std::count(still.pixels.begin(), still.pixels.end(), 0u) < static_cast<std::ptrdiff_t>(still.pixels.size()),
                  mode + ": the room shows");
        // (CentreOn's point is half way down)
        CHECK_EQ(scene.view->GetCentreRow(), HEIGHT / 2);
        std::vector<Picture> pictures{still};
        std::vector<int> moved(static_cast<std::size_t>(still.h));

        // Each game row by whole pixels of its own
        Warp waves;
        for (int row = 0; row < HEIGHT; ++row)
        {
            waves.offsets.push_back(static_cast<float>(row * 7 % 11 - 5));
        }
        scene.view->SetRowWarp(waves);
        pictures.push_back(scene.Shoot());
        for (int y = 0; y < still.h; ++y)
        {
            moved[static_cast<std::size_t>(y)] = static_cast<int>(waves.offsets[static_cast<std::size_t>(y / scale)]) * scale;
        }
        CHECK_MSG(Differ(still, pictures.back(), moved) == 0, mode + ": each row moved by its own pixels");
        CHECK_MSG(!(pictures.back() == still), mode + ": the rows moved");

        // A whole number of output pixels, a part of a game pixel (a quarter, at four to one): one way,
        // then the other, all but the top and bottom rows' turn
        Warp parts;
        parts.smooth = true;
        parts.offsets.assign(HEIGHT, 1.0f / static_cast<float>(scale));
        scene.view->SetRowWarp(parts);
        pictures.push_back(scene.Shoot());
        std::fill(moved.begin(), moved.end(), 1);
        CHECK_MSG(Differ(still, pictures.back(), moved) == 0, mode + ": moved one output pixel");

        // The sprites stay; the layers' whole move is the camera's the other way
        scene.ShowSprite(CENTRE_X);
        scene.view->SetRowWarp(Warp{{9.0f}, true});
        pictures.push_back(scene.Shoot());
        scene.view->SetRowWarp(std::nullopt);
        scene.view->CentreOn(CENTRE_X - 9, CENTRE_Y);
        scene.ShowSprite(CENTRE_X - 9);
        CHECK_MSG(pictures.back() == scene.Shoot(), mode + ": the layers moved 9 pixels, the sprite not");

        // None: as it was
        scene.view->HideSprites();
        scene.view->CentreOn(CENTRE_X, CENTRE_Y);
        CHECK_MSG(scene.Shoot() == still, mode + ": no warp, as it was");

        // The tree warp's waves (VisualEffect::LineOffset), by the same path: a row each, to the right
        VisualEffect tree;
        const SineTable sine = RetailSine();
        GameRandom random(1);
        tree.Start(VisualEffect::Id::TREE_OUT);
        int waved = 0;
        std::ptrdiff_t shifted = 0;
        for (int frame = 0; frame < VisualEffect::Duration(VisualEffect::Id::TREE_OUT); ++frame)
        {
            if (frame % 40 == 0 && tree.Waves())
            {
                scene.view->SetColourState(tree, 0);
                pictures.push_back(scene.Shoot());
                // (On the way out, the colours are as they were until the counter is below $A0)
                if (frame < 90)
                {
                    for (int y = 0; y < HEIGHT * scale; ++y)
                    {
                        moved[static_cast<std::size_t>(y)] = tree.LineOffset(y / scale, sine) * scale;
                    }
                    CHECK_MSG(Differ(still, pictures.back(), moved) == 0, mode + ": the tree warp's rows, to the right, at " + std::to_string(frame));
                    shifted += std::count_if(moved.begin(), moved.end(), [](int by) { return by != 0; });
                }
                ++waved;
            }
            tree.Tick(random);
        }
        CHECK_MSG(waved > 0 && shifted > 0, mode + ": the tree warp waves");
        return pictures;
    }

    constexpr Drivers SOFTWARE{"dummy", SDL_SOFTWARE_RENDERER};
    constexpr Drivers OPENGL{"offscreen", "opengles2"};

    // Why the drivers can't be had here, or nothing
    std::string Missing(const Drivers& drivers)
    {
        try
        {
            // (The process's first window's first frame has a stray pixel: room_view_colours_test)
            Scene(drivers, false, 1).Shoot();
            return {};
        }
        catch (const std::exception& e)
        {
            SDL_Quit();
            return e.what();
        }
    }
}

int main()
{
    WholeRows();
    SmoothRows();
    if (const std::string why = Missing(SOFTWARE); !why.empty())
    {
        std::printf("room_view_warp_test: %s\n", why.c_str());
        return 1;
    }
    std::vector<std::vector<Picture>> software;
    for (const int scale : {1, 4})
    {
        software.push_back(Pictures(SOFTWARE, false, scale));
        // (Not 8-bit ones at four to one: see RoomView's constructor; the engine never draws so)
        if (scale == 1)
        {
            CHECK_MSG(Pictures(SOFTWARE, true, scale) == software.back(), "software: 8-bit and 32-bit textures alike");
        }
    }
    if (const std::string why = Missing(OPENGL); why.empty())
    {
        std::size_t at = 0;
        for (const int scale : {1, 4})
        {
            for (const bool indexed : {false, true})
            {
                const auto pictures = Pictures(OPENGL, indexed, scale);
                CHECK_EQ(pictures.size(), software[at].size());
                for (std::size_t i = 0; i < std::min(pictures.size(), software[at].size()); ++i)
                {
                    CHECK_MSG(pictures[i] == software[at][i], "opengles2, x" + std::to_string(scale) + ": picture " + std::to_string(i) +
                                                                  " is the software renderer's");
                }
            }
            ++at;
        }
    }
    else
    {
        std::printf("room_view_warp_test: no OpenGL ES 2 here (%s): its part is left out\n", why.c_str());
    }
    std::printf("room_view_warp_test: %d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
