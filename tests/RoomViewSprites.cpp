// room_view_sprites_test: sprites drawn by RoomView where they cover each other, against the Mega
// Drive's way: the VDP shows each pixel's front sprite (the first in the list that isn't transparent
// there) and only then puts it behind or over the tiles by its priority, so a low-priority sprite in
// front of a high-priority one hides it, and where a high-priority tile is over the low-priority one
// the tile shows, not the sprite behind. On a hand-made room and sprites, with 8-bit textures and
// with 32-bit ones, through SDL's software renderer in a window of the dummy video driver (no window
// shows). Needs no ROM or archive. And (M0) the textbox's sprite mask: no sprite on the lines from
// its top down.
#include "Check.h"
#include "Graphics.h"
#include "Palette.h"
#include "RoomView.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <initializer_list>
#include <memory>
#include <optional>
#include <tuple>

namespace
{
    // Colours, as Genesis words (0BGR)
    constexpr uint16_t RED = 0x00E;
    constexpr uint16_t GREEN = 0x0E0;
    constexpr uint16_t GREY = 0x888;
    constexpr int RED_INDEX = 1;
    constexpr int GREEN_INDEX = 2;
    constexpr int GREY_INDEX = 3;
    constexpr int SPRITE_SHEET = 1;
    constexpr int SIZE = 16;
    constexpr int WIDTH = 320;
    constexpr int HEIGHT = 224;

    // A sheet of 16x16 frames, its anchor the top left: 0 red, 1 green, 2 green on its left half only
    // (its right half transparent)
    std::shared_ptr<const SpriteSheet> MakeSheet()
    {
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = SIZE;
        sheet->origin_x = sheet->origin_y = 0;
        std::vector<uint8_t> half(SIZE * SIZE, 0);
        for (int y = 0; y < SIZE; ++y)
        {
            for (int x = 0; x < SIZE / 2; ++x)
            {
                half[y * SIZE + x] = GREEN_INDEX;
            }
        }
        sheet->frames = {std::vector<uint8_t>(SIZE * SIZE, RED_INDEX), std::vector<uint8_t>(SIZE * SIZE, GREEN_INDEX), half};
        sheet->animations.assign(1, {0});
        return sheet;
    }

    // A room of one block, at the layer images' top left: its top-left tile (pixels 0-7 each way)
    // high-priority grey, the rest blank
    RoomGraphics MakeRoom()
    {
        RoomGraphics room;
        room.map.width = room.map.height = 1;
        room.map.foreground = {1};
        room.map.background = {0};
        room.tileset.width = room.tileset.height = 8;
        room.tileset.bpp = 4;
        room.tileset.tiles = {std::vector<uint8_t>(64, 0), std::vector<uint8_t>(64, GREY_INDEX)};
        RoomBlock block;
        block.tiles = {static_cast<uint16_t>(1 | RoomBlock::PRIORITY), 0, 0, 0};
        room.blocks = {RoomBlock{}, block};
        room.palette[GREY_INDEX] = GREY;
        return room;
    }

    struct Scene
    {
        std::shared_ptr<Graphics> graphics;
        std::unique_ptr<RoomView> view;
        SDL_Surface* shot = nullptr;

        explicit Scene(bool indexed)
            : graphics(std::make_shared<Graphics>(WIDTH, HEIGHT, "RoomView sprites test")),
              view(std::make_unique<RoomView>(graphics, 1.0f))
        {
            view->UseIndexedTextures(indexed);
            view->SetRoom(MakeRoom());
            view->SetSpriteSheet(SPRITE_SHEET, MakeSheet());
            std::array<uint16_t, 16> colours{};
            colours[RED_INDEX] = RED;
            colours[GREEN_INDEX] = GREEN;
            view->SetSpritePalette(0, colours);
            // The room's pixel (0, 0) at the view's top left
            view->CentreOn(static_cast<int>(graphics->GetWidth() / 2), static_cast<int>(graphics->GetHeight() / 2));
        }
        ~Scene() { SDL_DestroySurface(shot); }

        // Draw sprites, front first: (frame, x, y, high priority), mirrored if hflip says so (bit
        // n: the nth)
        void Draw(std::initializer_list<std::tuple<std::size_t, int, int, bool>> front_first, unsigned hflip = 0)
        {
            std::vector<RoomView::SpriteDraw> sprites;
            for (const auto& [frame, x, y, high] : front_first)
            {
                const bool mirrored = (hflip >> sprites.size() & 1) != 0;
                sprites.push_back(RoomView::SpriteDraw{SPRITE_SHEET, frame, SpritePaletteRef::Own(0), PixelPosition{x, y}, mirrored, high});
            }
            view->ShowSprites(std::move(sprites));
            SDL_Renderer* renderer = graphics->GetRenderer();
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            view->Draw(renderer);
            SDL_DestroySurface(shot);
            shot = SDL_RenderReadPixels(renderer, nullptr);
        }

        // Whether the room's pixel (x, y) shows this colour (a Genesis word), as the view colours it
        bool Shows(int x, int y, uint16_t colour) const
        {
            if (!shot)
            {
                return false;
            }
            // The output's pixels per game pixel
            const float per_x = static_cast<float>(shot->w) / graphics->GetWidth();
            const float per_y = static_cast<float>(shot->h) / graphics->GetHeight();
            Uint8 r = 0, g = 0, b = 0, a = 0;
            SDL_ReadSurfacePixel(shot, static_cast<int>((x + 0.5f) * per_x), static_cast<int>((y + 0.5f) * per_y), &r, &g, &b, &a);
            const SDL_Color expected = Palette::GenesisToSdlColour(colour);
            return r == expected.r && g == expected.g && b == expected.b;
        }
    };

    void Check(bool indexed)
    {
        Scene scene(indexed);
        // Away from the high-priority tile. A low-priority sprite in front of a high-priority one
        // hides it where they overlap (x 48-55), whatever their priorities against the tiles...
        scene.Draw({{1, 40, 40, false}, {0, 48, 40, true}});
        CHECK(scene.Shows(44, 44, GREEN));
        CHECK(scene.Shows(50, 44, GREEN));
        CHECK(scene.Shows(60, 44, RED));
        // ...and the other way round
        scene.Draw({{0, 48, 40, true}, {1, 40, 40, false}});
        CHECK(scene.Shows(44, 44, GREEN));
        CHECK(scene.Shows(50, 44, RED));
        // Both of a priority: the one in front
        scene.Draw({{1, 40, 40, true}, {0, 48, 40, true}});
        CHECK(scene.Shows(50, 44, GREEN));
        scene.Draw({{1, 40, 40, false}, {0, 48, 40, false}});
        CHECK(scene.Shows(50, 44, GREEN));
        // Where the front one is transparent, the one behind shows: frame 2's right half (x 48-55)
        scene.Draw({{2, 40, 40, false}, {0, 44, 40, true}});
        CHECK(scene.Shows(46, 44, GREEN));
        CHECK(scene.Shows(50, 44, RED));
        CHECK(scene.Shows(58, 44, RED));
        // Mirrored (about its anchor, which the frame is then left of: x 40-55), its left half the
        // transparent one. (Not with 8-bit textures: SDL's software renderer draws a mirrored one
        // without its palette, which is why RoomView doesn't make them for it.)
        if (!indexed)
        {
            scene.Draw({{2, 56, 40, false}, {0, 44, 40, true}}, 0b01);
            CHECK(scene.Shows(46, 44, RED));
            CHECK(scene.Shows(50, 44, GREEN));
            CHECK(scene.Shows(58, 44, RED));
            scene.Draw({{1, 40, 40, false}, {2, 64, 40, true}}, 0b10);
            CHECK(scene.Shows(50, 44, GREEN));
            CHECK(scene.Shows(58, 44, GREEN));
        }
        // Under the high-priority tile (pixels 0-7): it shows over a low-priority sprite in front
        // of a high-priority one, which doesn't show through, and under a high-priority one
        scene.Draw({{1, -4, -4, false}, {0, 2, 2, true}});
        CHECK(scene.Shows(3, 3, GREY));
        CHECK(scene.Shows(1, 1, GREY));
        CHECK(scene.Shows(9, 9, GREEN));
        CHECK(scene.Shows(1, 9, GREEN));
        CHECK(scene.Shows(14, 14, RED));
        scene.Draw({{0, 2, 2, true}, {1, -4, -4, false}});
        CHECK(scene.Shows(3, 3, RED));
        CHECK(scene.Shows(1, 1, GREY));
        // The sprites moved apart, nothing is hidden any more
        scene.Draw({{1, 100, 40, false}, {0, 48, 40, true}});
        CHECK(scene.Shows(50, 44, RED));
        CHECK(scene.Shows(104, 44, GREEN));
        // (M0) The textbox's sprite mask (SetSpriteMaskTop): from line 46 on, no sprite shows, of
        // either priority, whole (below it) or in part (across it: its top rows), mirrored or not
        scene.view->SetSpriteMaskTop(46.0f);
        scene.Draw({{1, 100, 40, false}, {0, 48, 40, true}, {0, 140, 50, false}, {1, 170, 46, true}});
        CHECK(scene.Shows(104, 44, GREEN));
        CHECK(scene.Shows(104, 45, GREEN));
        CHECK(scene.Shows(104, 46, 0x000));
        CHECK(scene.Shows(104, 54, 0x000));
        CHECK(scene.Shows(50, 45, RED));
        CHECK(scene.Shows(50, 50, 0x000));
        CHECK(scene.Shows(144, 54, 0x000));
        CHECK(scene.Shows(174, 50, 0x000));
        if (!indexed)
        {
            scene.Draw({{2, 56, 40, false}}, 0b1);
            CHECK(scene.Shows(50, 44, GREEN));
            CHECK(scene.Shows(50, 48, 0x000));
            CHECK(scene.Shows(46, 44, 0x000));
        }
        // Lifted, they show whole again
        scene.view->SetSpriteMaskTop(std::nullopt);
        scene.Draw({{1, 100, 40, false}, {0, 140, 50, false}});
        CHECK(scene.Shows(104, 54, GREEN));
        CHECK(scene.Shows(144, 54, RED));
    }
}

int main()
{
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, SDL_SOFTWARE_RENDERER);
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        std::printf("Unable to start SDL's video: %s\n", SDL_GetError());
        return 1;
    }
    Check(false);
    Check(true);
    SDL_Quit();
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
