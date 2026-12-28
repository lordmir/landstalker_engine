// room_view_colours_test: what RoomView draws in the colours it's given. The backdrop (where neither
// layer nor sprite draws: the room's transparent pixels, the void round it, the wide view's margins)
// is CRAM line 0's colour 0 (VDP register 7 $00, startup.asm) as the room's line has it now
// (SetRoomPalette: the poison's flash fills all 16 colours, Gola's and Friday's CRAM writes write
// colour 0), under the fade and the effect (SetColourState: a white fade brightens it, palette.asm's
// DoWhiteFade covering all 64 colours; a white flash whitens it, screenflash.asm's 58 colours); and a
// sprite palette's undarkened colours (line 3's 10-15) stay lit under a fade of 58 colours
// (FadeOutToDarkness) but darken under one of all 64 (FadeToBlack's: SetColourState's whole). On a hand-made room, with 8-bit textures and with 32-bit ones, through
// SDL's software renderer in a window of the dummy video driver (no window shows). Needs no ROM or
// archive.
#include "Check.h"
#include "Graphics.h"
#include "Palette.h"
#include "RoomView.h"
#include "VisualEffect.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace
{
    constexpr int WIDTH = 320;
    constexpr int HEIGHT = 224;
    constexpr int SPRITE_SHEET = 1;
    constexpr int SPRITE_SIZE = 8;
    constexpr int SPRITE_COLOUR = 12; // Line 3's: one FadeOutToDarkness leaves
    constexpr int CENTRE_X = 90, CENTRE_Y = 70;

    std::vector<uint8_t> Solid(uint8_t colour)
    {
        return std::vector<uint8_t>(64, colour);
    }

    // A 4x3 room: blocks of colour 1 tiles and blank ones (colour 0, transparent), in both layers
    RoomGraphics MakeRoom()
    {
        RoomGraphics room;
        room.map.left = 2;
        room.map.top = 1;
        room.map.width = 4;
        room.map.height = 3;
        room.map.foreground = {1, 0, 0, 1, 0, 1, 1, 0, 0, 0, 1, 1};
        room.map.background = {0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 0, 0};
        room.tileset.width = room.tileset.height = 8;
        room.tileset.bpp = 4;
        room.tileset.tiles = {Solid(0), Solid(1), Solid(15)};
        // A colour 15 corner (the room's black, which Friday's spell whitens)
        room.tileset.tiles[1][0] = 15;
        RoomBlock blank, solid;
        solid.tiles = {1, 1, 1, 2};
        room.blocks = {blank, solid};
        room.palette[1] = 0x0CCC;
        room.palette[2] = 0x0246;
        return room;
    }

    std::shared_ptr<const SpriteSheet> MakeSheet()
    {
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = SPRITE_SIZE;
        sheet->origin_x = sheet->origin_y = 0;
        sheet->frames = {std::vector<uint8_t>(SPRITE_SIZE * SPRITE_SIZE, SPRITE_COLOUR)};
        sheet->animations.assign(1, {0});
        return sheet;
    }

    struct Scene
    {
        std::shared_ptr<Graphics> graphics;
        std::unique_ptr<RoomView> view;
        std::vector<SDL_Color> pixels;
        int w = 0, h = 0;

        explicit Scene(bool indexed)
            : graphics(std::make_shared<Graphics>(WIDTH, HEIGHT, "RoomView colours test")),
              view(std::make_unique<RoomView>(graphics, 1.0f))
        {
            view->UseIndexedTextures(indexed);
        }

        // The room's pixels as drawn now (the renderer cleared to black first, as Graphics::Render does)
        void Shoot()
        {
            SDL_Renderer* renderer = graphics->GetRenderer();
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            view->Draw(renderer);
            pixels.clear();
            SDL_Surface* surface = SDL_RenderReadPixels(renderer, nullptr);
            if (!surface)
            {
                return;
            }
            w = surface->w;
            h = surface->h;
            for (int y = 0; y < h; ++y)
            {
                for (int x = 0; x < w; ++x)
                {
                    SDL_Color c{0, 0, 0, 255};
                    SDL_ReadSurfacePixel(surface, x, y, &c.r, &c.g, &c.b, &c.a);
                    pixels.push_back(c);
                }
            }
            SDL_DestroySurface(surface);
        }
        SDL_Color At(int x, int y) const
        {
            return pixels.empty() ? SDL_Color{1, 2, 3, 0} : pixels[static_cast<std::size_t>(y * w + x)];
        }
        // How many pixels are in the Genesis colour
        int Count(uint16_t genesis) const
        {
            const SDL_Color c = Palette::GenesisToSdlColour(genesis);
            int count = 0;
            for (const SDL_Color& p : pixels)
            {
                count += p.r == c.r && p.g == c.g && p.b == c.b ? 1 : 0;
            }
            return count;
        }
    };

    bool Is(SDL_Color c, uint16_t genesis)
    {
        const SDL_Color g = Palette::GenesisToSdlColour(genesis);
        return c.r == g.r && c.g == g.g && c.b == g.b;
    }

    std::string Hex(SDL_Color c)
    {
        char text[32];
        std::snprintf(text, sizeof text, "(%d, %d, %d)", c.r, c.g, c.b);
        return text;
    }

    void Check(bool indexed)
    {
        const std::string mode = indexed ? "8-bit" : "32-bit";
        const RoomGraphics room = MakeRoom();
        Scene scene(indexed);
        scene.view->SetRoom(room);
        scene.view->CentreOn(CENTRE_X, CENTRE_Y);
        scene.Shoot();
        const int total = scene.w * scene.h;
        CHECK_MSG(total > 0, mode + ": the view read back");
        if (total == 0)
        {
            return;
        }
        // The room's own colours: the backdrop black, the room's colour 1 and 15 pixels shown
        CHECK_MSG(Is(scene.At(0, 0), 0x000), mode + ": the backdrop black in the room's own colours, " + Hex(scene.At(0, 0)));
        const int room_pixels = scene.Count(0x0CCC);
        CHECK_MSG(room_pixels > 0 && room_pixels < total, mode + ": the room's colour 1 shows");
        // The poison's flash (UpdatePlayerStatusEffects' _whiteFlashLoop): all 16 colours $EEE, colour
        // 0 included, so the whole view is white: the backdrop round the room and the room's
        // transparent pixels too
        std::array<uint16_t, 16> flash{};
        flash.fill(0x0EEE);
        scene.view->SetRoomPalette(flash);
        scene.Shoot();
        CHECK_MSG(scene.Count(0x0EEE) == total, mode + ": the flash whitens every pixel (" + std::to_string(total - scene.Count(0x0EEE)) +
                                                    " not white; the corner " + Hex(scene.At(0, 0)) + ")");
        // RestorePalette0: the room's own again
        scene.view->SetRoomPalette(room.palette);
        scene.Shoot();
        CHECK_MSG(Is(scene.At(0, 0), 0x000) && scene.Count(0x0CCC) == room_pixels, mode + ": restored, as it was");
        // Friday's spell (_flashWrite): CRAM colours 0 and 15 $EEE: the backdrop white, and the room's
        // black (colour 15) too; colour 1 as it was
        std::array<uint16_t, 16> spell = room.palette;
        spell[0] = spell[15] = 0x0EEE;
        scene.view->SetRoomPalette(spell);
        scene.Shoot();
        CHECK_MSG(Is(scene.At(0, 0), 0x0EEE), mode + ": Friday's spell whitens the backdrop, " + Hex(scene.At(0, 0)));
        CHECK_MSG(scene.Count(0x0EEE) + scene.Count(0x0CCC) == total && scene.Count(0x0CCC) == room_pixels,
                  mode + ": and the room's colour 15 (no black left), colour 1 as it was (" + std::to_string(scene.Count(0x0EEE)) + " white, " +
                      std::to_string(scene.Count(0x0CCC)) + " of colour 1 of " + std::to_string(room_pixels) + ", of " + std::to_string(total) + ")");
        // Gola's breath (gola.asm): colour 0 deep red
        std::array<uint16_t, 16> breath = room.palette;
        breath[0] = 0x000E;
        scene.view->SetRoomPalette(breath);
        scene.Shoot();
        CHECK_MSG(Is(scene.At(0, 0), 0x000E), mode + ": Gola's red backdrop, " + Hex(scene.At(0, 0)));
        // A white fade's third step (BrightenColour, all 64 colours: the backdrop from black to $666)
        scene.view->SetRoomPalette(room.palette);
        scene.view->SetColourState({}, -3);
        scene.Shoot();
        CHECK_MSG(Is(scene.At(0, 0), 0x0666), mode + ": a white fade brightens the backdrop, " + Hex(scene.At(0, 0)));
        // A fade to black leaves it black
        scene.view->SetColourState({}, 3);
        scene.Shoot();
        CHECK_MSG(Is(scene.At(0, 0), 0x000), mode + ": a fade to black leaves it black");
        // A screen flash (screenflash.asm's WhiteFlash: SetColourState's effect) covers 58 colours,
        // line 0's colour 0 among them: the backdrop white, then black again once it stops
        VisualEffect white;
        white.Start(VisualEffect::Id::WHITE);
        scene.view->SetColourState(white, 0);
        scene.Shoot();
        CHECK_MSG(Is(scene.At(0, 0), 0x0EEE), mode + ": a white flash whitens the backdrop, " + Hex(scene.At(0, 0)));
        white.Stop();
        scene.view->SetColourState(white, 0);
        scene.Shoot();
        CHECK_MSG(Is(scene.At(0, 0), 0x000), mode + ": the flash stopped, the backdrop black again");
        scene.view->SetColourState({}, 0);

        // A sprite in line 3's colour 12 (undarkened: the status bar's 10-15)
        scene.view->SetSpriteSheet(SPRITE_SHEET, MakeSheet());
        std::array<uint16_t, 16> line3{};
        line3[SPRITE_COLOUR] = 0x00E0;
        scene.view->SetSpritePalette(0, line3, static_cast<uint16_t>(0xFC00));
        const RoomView::SpriteDraw sprite{SPRITE_SHEET, 0, SpritePaletteRef::Own(0), PixelPosition{CENTRE_X, CENTRE_Y}, false, true};
        scene.view->ShowSprites({sprite});
        scene.Shoot();
        const int sprite_pixels = scene.Count(0x00E0);
        CHECK_MSG(sprite_pixels > 0, mode + ": the sprite shows");
        // FadeOutToDarkness' third step (58 colours): it stays
        scene.view->SetColourState({}, 3, false);
        scene.Shoot();
        CHECK_MSG(scene.Count(0x00E0) == sprite_pixels, mode + ": a fade of 58 colours leaves line 3's 10-15");
        // FadeToBlack's third step (all 64): it darkens, 7 - 3 = 4 a component ($080)
        scene.view->SetColourState({}, 3, true);
        scene.Shoot();
        CHECK_MSG(scene.Count(0x0080) == sprite_pixels && scene.Count(0x00E0) == 0, mode + ": a fade of 64 colours darkens them");
        // And back
        scene.view->SetColourState({}, 0, true);
        scene.Shoot();
        CHECK_MSG(scene.Count(0x00E0) == sprite_pixels, mode + ": the fade over, as they were");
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
    {
        // The process's first window's first frame read back has a stray pixel with SDL's software
        // renderer (room_view_refresh_test), so one is drawn first and thrown away
        Scene first(false);
        first.Shoot();
    }
    Check(false);
    Check(true);
    SDL_Quit();
    std::printf("room_view_colours_test: %d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
