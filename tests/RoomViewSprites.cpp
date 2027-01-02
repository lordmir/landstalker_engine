// room_view_sprites_test: sprites drawn by RoomView where they cover each other, against the Mega
// Drive's way: the VDP shows each pixel's front sprite (the first in the list that isn't transparent
// there) and only then puts it behind or over the tiles by its priority, so a low-priority sprite in
// front of a high-priority one hides it, and where a high-priority tile is over the low-priority one
// the tile shows, not the sprite behind. On a hand-made room and sprites, with 8-bit textures and
// with 32-bit ones, through SDL's software renderer in a window of the dummy video driver (no window
// shows). Then sheets in own colours and in true colour: each colour as its image gives it, covering
// and covered as the code's 16 are. Needs no ROM or archive.
#include "Check.h"
#include "Graphics.h"
#include "HeadlessWindow.h"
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
    constexpr int OWN_SHEET = 2;
    constexpr int RGB_SHEET = 3;
    // Own values whose low four bits are another colour (70: 6) and none (80: 0, transparent)
    constexpr int OWN = 70, OWN_LOW_0 = 80;
    constexpr uint32_t OWN_COLOUR = Rgba(0x64, 0x9B, 0xF2), OWN_LOW_0_COLOUR = Rgba(0x35, 0x11, 0x77);
    constexpr uint32_t TRUE_COLOUR = Rgba(0x0B, 0xC5, 0x37);
    constexpr int SIZE = 16;
    // Two of the output's pixels for a game pixel, Graphics' own scale: drawn smaller, SDL's software renderer
    // loses an 8-bit texture that reaches over the edge (it copies it without its palette to scale it)
    constexpr int WIDTH = 640;
    constexpr int HEIGHT = 448;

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

    std::shared_ptr<SpriteSheet> EmptySheet()
    {
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = SIZE;
        sheet->origin_x = sheet->origin_y = 0;
        sheet->animations.assign(1, {0});
        return sheet;
    }

    // Frames of own colours: 0 OWN, 1 OWN_LOW_0
    std::shared_ptr<const SpriteSheet> MakeOwnSheet()
    {
        auto sheet = EmptySheet();
        sheet->frames = {std::vector<uint8_t>(SIZE * SIZE, OWN), std::vector<uint8_t>(SIZE * SIZE, OWN_LOW_0)};
        sheet->own.Set(OWN, OWN_COLOUR);
        sheet->own.Set(OWN_LOW_0, OWN_LOW_0_COLOUR);
        return sheet;
    }

    // A true colour frame with a hole: its right half
    std::shared_ptr<const SpriteSheet> MakeRgbSheet()
    {
        auto sheet = EmptySheet();
        sheet->colours = ImageColours::RGB;
        sheet->frames.emplace_back(SIZE * SIZE, uint8_t{0});
        sheet->rgba.emplace_back(SIZE * SIZE, 0u);
        for (int i = 0; i < SIZE * SIZE; ++i)
        {
            if (i % SIZE < SIZE / 2)
            {
                sheet->frames[0][i] = 1;
                sheet->rgba[0][i] = TRUE_COLOUR;
            }
        }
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
        room.palette.words[GREY_INDEX] = GREY;
        return room;
    }

    struct Scene
    {
        std::shared_ptr<Graphics> graphics;
        std::unique_ptr<RoomView> view;
        SDL_Surface* shot = nullptr;

        explicit Scene(bool indexed)
            : graphics(HeadlessWindow(WIDTH, HEIGHT, "RoomView sprites test")),
              view(std::make_unique<RoomView>(graphics, 1.0f))
        {
            view->UseIndexedTextures(indexed);
            view->SetRoom(MakeRoom());
            view->SetSpriteSheet(SPRITE_SHEET, MakeSheet());
            view->SetSpriteSheet(OWN_SHEET, MakeOwnSheet());
            view->SetSpriteSheet(RGB_SHEET, MakeRgbSheet());
            PaletteLine colours;
            colours.words[RED_INDEX] = RED;
            colours.words[GREEN_INDEX] = GREEN;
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
            DrawSprites(std::move(sprites));
        }

        void DrawSprites(std::vector<RoomView::SpriteDraw> sprites)
        {
            view->ShowSprites(std::move(sprites));
            SDL_Renderer* renderer = graphics->GetRenderer();
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            view->Draw(renderer);
            SDL_DestroySurface(shot);
            shot = SDL_RenderReadPixels(renderer, nullptr);
        }

        // Whether the room's pixel (x, y) shows this colour (a Genesis word), as the view colours it
        bool Shows(int x, int y, uint16_t colour) const { return ShowsRgb(x, y, GenesisToRgb(colour)); }
        bool ShowsRgb(int x, int y, uint32_t colour) const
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
            return r == RedOf(colour) && g == GreenOf(colour) && b == BlueOf(colour);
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
    }

    void CheckOwnAndTrueColours(bool indexed)
    {
        Scene scene(indexed);
        const auto draw = [](int sheet, std::size_t frame, int x, bool high)
        { return RoomView::SpriteDraw{sheet, frame, SpritePaletteRef::Own(0), PixelPosition{x, 40}, false, high}; };
        // Each exactly as its image gives it, whatever its number's low bits are in the palette
        for (const bool high : {false, true})
        {
            scene.DrawSprites({draw(OWN_SHEET, 0, 40, high), draw(OWN_SHEET, 1, 60, high), draw(RGB_SHEET, 0, 80, high), draw(SPRITE_SHEET, 0, 100, high)});
            CHECK(scene.ShowsRgb(44, 44, OWN_COLOUR));
            CHECK(scene.ShowsRgb(64, 44, OWN_LOW_0_COLOUR));
            CHECK(scene.ShowsRgb(84, 44, TRUE_COLOUR));
            CHECK(scene.Shows(92, 44, 0x000)); // The hole
            CHECK(scene.Shows(104, 44, RED));
        }
        // A low-priority one in front hides a high-priority one behind it, as one in the code's colours does
        for (const std::size_t frame : {std::size_t{0}, std::size_t{1}})
        {
            scene.DrawSprites({draw(OWN_SHEET, frame, 40, false), draw(SPRITE_SHEET, 0, 48, true)});
            CHECK(scene.ShowsRgb(50, 44, frame == 0 ? OWN_COLOUR : OWN_LOW_0_COLOUR));
            CHECK(scene.Shows(60, 44, RED));
        }
        // And is hidden
        scene.DrawSprites({draw(SPRITE_SHEET, 0, 40, false), draw(OWN_SHEET, 0, 48, true), draw(RGB_SHEET, 0, 52, true)});
        CHECK(scene.Shows(50, 44, RED));
        CHECK(scene.Shows(54, 44, RED));
        CHECK(scene.ShowsRgb(58, 44, OWN_COLOUR));
        // A true colour one hides what is behind its pixels, and its hole shows it
        scene.DrawSprites({draw(RGB_SHEET, 0, 40, false), draw(SPRITE_SHEET, 0, 44, true)});
        CHECK(scene.ShowsRgb(46, 44, TRUE_COLOUR));
        CHECK(scene.Shows(50, 44, RED));
        CHECK(scene.Shows(58, 44, RED));
        // Each frame its own colours
        auto two = std::make_shared<SpriteSheet>(*MakeRgbSheet());
        two->frames.emplace_back(SIZE * SIZE, uint8_t{1});
        two->rgba.emplace_back(SIZE * SIZE, OWN_COLOUR);
        scene.view->SetSpriteSheet(RGB_SHEET, two);
        scene.DrawSprites({draw(RGB_SHEET, 0, 40, false), draw(RGB_SHEET, 1, 60, false)});
        CHECK(scene.ShowsRgb(44, 44, TRUE_COLOUR));
        CHECK(scene.ShowsRgb(64, 44, OWN_COLOUR));
        // A sprite partly covered, under a fade and back: what shows of it in the colours of each
        for (const int level : {0, 3, 0})
        {
            scene.view->SetColourState({}, level);
            scene.DrawSprites({draw(SPRITE_SHEET, 1, 40, false), draw(SPRITE_SHEET, 0, 48, true), draw(OWN_SHEET, 0, 50, true)});
            CHECK(scene.ShowsRgb(50, 44, ShadeRgb(GenesisToRgb(GREEN), level)));
            CHECK(scene.ShowsRgb(60, 44, ShadeRgb(GenesisToRgb(RED), level)));
            CHECK(scene.ShowsRgb(65, 44, ShadeRgb(OWN_COLOUR, level)));
        }
        // An own colour of alpha 0 hides nothing, its sheet's or its line's over it (and another line's, the
        // sprites where they were)
        constexpr uint32_t CLEAR = Rgba(0x64, 0x9B, 0xF2, 0);
        auto clear = std::make_shared<SpriteSheet>(*MakeOwnSheet());
        clear->own.Set(OWN, CLEAR);
        PaletteLine line;
        line.words[RED_INDEX] = RED;
        const auto covered = [&](std::shared_ptr<const SpriteSheet> sheet, std::optional<uint32_t> over)
        {
            line.own = {};
            if (over)
            {
                line.own.Set(OWN, *over);
            }
            scene.view->SetSpriteSheet(OWN_SHEET, std::move(sheet));
            scene.view->SetSpritePalette(0, line);
        };
        const auto shows = [&](uint32_t colour)
        {
            scene.DrawSprites({draw(OWN_SHEET, 0, 40, false), draw(SPRITE_SHEET, 0, 44, true)});
            CHECK(scene.ShowsRgb(50, 44, colour));
            CHECK(scene.Shows(58, 44, RED));
        };
        covered(clear, std::nullopt);
        shows(GenesisToRgb(RED));
        covered(clear, TRUE_COLOUR);
        shows(TRUE_COLOUR);
        covered(MakeOwnSheet(), CLEAR);
        shows(GenesisToRgb(RED));
        line.own = {};
        scene.view->SetSpritePalette(0, line);
        shows(OWN_COLOUR);
        // A sheet whose pictures can't be shown: nothing is drawn, and nothing hidden
        auto refused = EmptySheet();
        refused->frames.emplace_back();
        refused->picture_error = "refused";
        scene.view->SetSpriteSheet(OWN_SHEET, refused);
        scene.DrawSprites({draw(OWN_SHEET, 0, 40, false), draw(SPRITE_SHEET, 0, 44, true)});
        CHECK(scene.Shows(42, 44, 0x000));
        CHECK(scene.Shows(50, 44, RED));
        // (Nor by one behind it that can't be)
        scene.DrawSprites({draw(SPRITE_SHEET, 0, 44, false), draw(OWN_SHEET, 0, 40, true)});
        CHECK(scene.Shows(42, 44, 0x000));
        CHECK(scene.Shows(50, 44, RED));
    }
}

int main()
{
    Check(false);
    Check(true);
    CheckOwnAndTrueColours(false);
    CheckOwnAndTrueColours(true);
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
