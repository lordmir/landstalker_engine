// room_view_colours_test: what RoomView draws in the colours it's given. The backdrop (where neither
// layer nor sprite draws: the room's transparent pixels, the void round it, the wide view's margins)
// is CRAM line 0's colour 0 (VDP register 7 $00, startup.asm) as the room's line has it now
// (SetRoomPalette: the poison's flash fills all 16 colours, Gola's and Friday's CRAM writes write
// colour 0), under the fade and the effect (SetColourState: a white fade brightens it, palette.asm's
// DoWhiteFade covering all 64 colours; a white flash whitens it, screenflash.asm's 58 colours); and a
// sprite palette's undarkened colours (line 3's 10-15) stay lit under a fade of 58 colours
// (FadeOutToDarkness) but darken under one of all 64 (FadeToBlack's: SetColourState's whole). Then own
// colours, a room's and its sprites', and true colour sprites: each as its own image gives it, under
// the fades and the effects, whatever the line's 16 do. Then the lines' own colours (their palette
// files'), which show over the images' of the same numbers, and their tone, which moves every own and
// true colour drawn in the line before the fade and the effect. On a hand-made room, with 8-bit textures and
// with 32-bit ones, through SDL's software renderer in a window of the dummy video driver (no window
// shows). Needs no ROM or archive.
#include "Check.h"
#include "GameRandom.h"
#include "Graphics.h"
#include "HeadlessWindow.h"
#include "Palette.h"
#include "RoomView.h"
#include "SineTable.h"
#include "VisualEffect.h"

#include <SDL3/SDL.h>

#include <algorithm>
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
        room.palette.words[1] = 0x0CCC;
        room.palette.words[2] = 0x0246;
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

        explicit Scene(bool indexed, float scale = 1.0f)
            : graphics(HeadlessWindow(WIDTH, HEIGHT, "RoomView colours test")),
              view(std::make_unique<RoomView>(graphics, scale))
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
        int Count(uint16_t genesis) const { return CountRgb(GenesisToRgb(genesis)); }
        int CountRgb(uint32_t rgba) const
        {
            const SDL_Color c = Palette::RgbaToSdl(rgba);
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
        PaletteLine flash;
        flash.words.fill(0x0EEE);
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
        PaletteLine spell = room.palette;
        spell.words[0] = spell.words[15] = 0x0EEE;
        scene.view->SetRoomPalette(spell);
        scene.Shoot();
        CHECK_MSG(Is(scene.At(0, 0), 0x0EEE), mode + ": Friday's spell whitens the backdrop, " + Hex(scene.At(0, 0)));
        CHECK_MSG(scene.Count(0x0EEE) + scene.Count(0x0CCC) == total && scene.Count(0x0CCC) == room_pixels,
                  mode + ": and the room's colour 15 (no black left), colour 1 as it was (" + std::to_string(scene.Count(0x0EEE)) + " white, " +
                      std::to_string(scene.Count(0x0CCC)) + " of colour 1 of " + std::to_string(room_pixels) + ", of " + std::to_string(total) + ")");
        // Gola's breath (gola.asm): colour 0 deep red
        PaletteLine breath = room.palette;
        breath.words[0] = 0x000E;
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
        PaletteLine line3;
        line3.words[SPRITE_COLOUR] = 0x00E0;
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

    constexpr int OWN = 70; // (Its low four bits are 6)
    constexpr int OWN_SHEET = 2, RGB_SHEET = 3;
    constexpr uint32_t TILE_COLOUR = Rgba(0x64, 0x9B, 0xF2);   // The tileset's OWN
    constexpr uint32_t OTHER_COLOUR = Rgba(0xE1, 0x2C, 0x4D);  // Another tileset's
    constexpr uint32_t SPRITE_OWN = Rgba(0x0B, 0xC5, 0x37);    // The sprite sheet's OWN
    constexpr uint32_t TRUE_COLOUR = Rgba(0xB3, 0x7A, 0x1F);   // The true colour sheet's
    constexpr uint32_t LINE_COLOUR = Rgba(0x2D, 0x55, 0xA9);   // The room's line's OWN

    // MakeRoom with colour 15's tile in OWN instead, and the corner of colour 1's
    RoomGraphics MakeOwnRoom(uint32_t colour)
    {
        RoomGraphics room = MakeRoom();
        room.tileset.bpp = 8;
        room.tileset.tiles[2] = Solid(OWN);
        room.tileset.tiles[1][0] = OWN;
        room.tileset.own.Set(OWN, colour);
        room.own = room.tileset.own;
        return room;
    }

    std::shared_ptr<const SpriteSheet> OwnSheet()
    {
        auto sheet = std::make_shared<SpriteSheet>(*MakeSheet());
        sheet->frames = {Solid(OWN)};
        sheet->own.Set(OWN, SPRITE_OWN);
        return sheet;
    }

    std::shared_ptr<const SpriteSheet> RgbSheet()
    {
        auto sheet = std::make_shared<SpriteSheet>(*MakeSheet());
        sheet->colours = ImageColours::RGB;
        sheet->frames = {Solid(1)};
        sheet->rgba = {std::vector<uint32_t>(64, TRUE_COLOUR)};
        return sheet;
    }

    void CheckOwn(bool indexed)
    {
        const std::string mode = indexed ? "8-bit" : "32-bit";
        Scene scene(indexed);
        const RoomGraphics room = MakeOwnRoom(TILE_COLOUR);
        scene.view->SetRoom(room);
        scene.view->CentreOn(CENTRE_X, CENTRE_Y);
        scene.Shoot();
        const int tiles = scene.CountRgb(TILE_COLOUR), words = scene.Count(0x0CCC);
        CHECK_MSG(tiles > 0, mode + ": a tile in an own colour shows it");
        // Another room whose palette is the same and whose tileset's OWN isn't
        scene.view->SetRoom(MakeOwnRoom(OTHER_COLOUR));
        scene.Shoot();
        CHECK_MSG(scene.CountRgb(OTHER_COLOUR) == tiles && scene.CountRgb(TILE_COLOUR) == 0, mode + ": another room's tileset's own colour, the words the same");
        scene.view->SetRoom(room);

        // Sprites over it, in the room's line and in another (its colours 10-15 left lit by a fade of 58):
        // their own colours, not the tileset's of the same number
        scene.view->SetSpriteSheet(OWN_SHEET, OwnSheet());
        scene.view->SetSpriteSheet(RGB_SHEET, RgbSheet());
        scene.view->SetSpritePalette(0, {}, static_cast<uint16_t>(0xFC00));
        const auto draw = [](int sheet, SpritePaletteRef palette, int x)
        { return RoomView::SpriteDraw{sheet, 0, palette, PixelPosition{CENTRE_X - 20 + x, CENTRE_Y + 30}, false, true}; };
        scene.view->ShowSprites({draw(OWN_SHEET, SpritePaletteRef::Room(), 0), draw(OWN_SHEET, SpritePaletteRef::Own(0), 10),
                                 draw(RGB_SHEET, SpritePaletteRef::Room(), 20), draw(RGB_SHEET, SpritePaletteRef::Own(0), 30)});
        scene.Shoot();
        const int behind = scene.CountRgb(TILE_COLOUR), sprites = scene.CountRgb(SPRITE_OWN), trues = scene.CountRgb(TRUE_COLOUR);
        CHECK_MSG(behind > 0, mode + ": the tiles in the tileset's own colour beside the sprites");
        // (As many as each other: two sprites of one size each)
        CHECK_MSG(sprites > 0 && sprites == trues, mode + ": both sprites in their sheet's own colour, and both true colour ones (" +
                                                       std::to_string(sprites) + ", " + std::to_string(trues) + ")");

        const std::vector<SDL_Color> unfaded = scene.pixels;

        // Under the fades and the effects each moves as its colour does, in full whichever fade it is
        VisualEffect grey, red;
        grey.Start(VisualEffect::Id::BLACK);
        red.Start(VisualEffect::Id::RED);
        const auto shown = [&](const VisualEffect& effect, int level, bool whole, const std::string& what)
        {
            scene.view->SetColourState(effect, level, whole);
            scene.Shoot();
            const auto count = [&](uint32_t colour, VisualEffect::Line line)
            { return scene.CountRgb(EffectRgb(effect, ShadeRgb(colour, level), line)); };
            // (Each at least: under some of these two of them, or one and a word, are the same)
            CHECK_MSG(count(TILE_COLOUR, VisualEffect::Line::ROOM) >= behind, mode + ": the tiles' own colour " + what);
            for (const VisualEffect::Line line : {VisualEffect::Line::ROOM, VisualEffect::Line::OTHER})
            {
                CHECK_MSG(count(SPRITE_OWN, line) >= sprites / 2, mode + ": the sprites' own colour " + what);
                CHECK_MSG(count(TRUE_COLOUR, line) >= trues / 2, mode + ": the sprites' true colour " + what);
            }
            // And each pixel where it was: under a flash more than one colour is the same grey
            const auto same = [](const SDL_Color& a, const SDL_Color& b) { return a.r == b.r && a.g == b.g && a.b == b.b; };
            int wrong = 0;
            for (std::size_t i = 0; i < unfaded.size(); ++i)
            {
                for (const uint32_t colour : {TILE_COLOUR, SPRITE_OWN, TRUE_COLOUR})
                {
                    const auto now = [&](VisualEffect::Line line) { return Palette::RgbaToSdl(EffectRgb(effect, ShadeRgb(colour, level), line)); };
                    wrong += same(unfaded[i], Palette::RgbaToSdl(colour)) && !same(scene.pixels[i], now(VisualEffect::Line::ROOM)) &&
                             (colour == TILE_COLOUR || !same(scene.pixels[i], now(VisualEffect::Line::OTHER)));
                }
            }
            CHECK_MSG(wrong == 0, mode + ": " + std::to_string(wrong) + " pixels of the three in another colour " + what);
        };
        for (const bool whole : {false, true})
        {
            for (const int level : {3, 7, -3, -7})
            {
                shown({}, level, whole, "at level " + std::to_string(level) + (whole ? " of 64 colours" : " of 58"));
            }
        }
        shown(grey, 0, false, "under the grey flash");
        shown(red, 0, false, "under the red flash");
        shown(red, 2, false, "under the red flash and a fade");
        // (The Nole warp's: the room's line dimmed, then every colour brighter)
        shown(VisualEffect::WithColours(VisualEffect::Id::NOLE_OUT, 3, 0, 0), 0, false, "under the Nole warp's dim");
        shown(VisualEffect::WithColours(VisualEffect::Id::NOLE_OUT, 7, 4, 0), 0, false, "under the Nole warp's whitening");
        scene.view->SetColourState({}, 0, false);
        scene.Shoot();
        CHECK_MSG(scene.CountRgb(TILE_COLOUR) == behind && scene.CountRgb(SPRITE_OWN) == sprites && scene.CountRgb(TRUE_COLOUR) == trues,
                  mode + ": and back");

        // The code's words changed (colour 1): the own and true colours stay
        scene.view->ShowSprites({});
        PaletteLine changed = room.palette;
        changed.words[1] = 0x00E0;
        scene.view->SetRoomPalette(changed);
        scene.Shoot();
        CHECK_MSG(scene.Count(0x00E0) == words && scene.Count(0x0CCC) == 0 && scene.CountRgb(TILE_COLOUR) == tiles, mode + ": colour 1 changed alone");
        scene.view->SetRoomPalette(room.palette);

        // The room's line's own colour over the tileset's, and gone again, the words as they were
        PaletteLine line = room.palette;
        line.own.Set(OWN, LINE_COLOUR);
        scene.view->SetRoomPalette(line);
        scene.Shoot();
        CHECK_MSG(scene.CountRgb(LINE_COLOUR) == tiles && scene.CountRgb(TILE_COLOUR) == 0 && scene.Count(0x0CCC) == words,
                  mode + ": the line's own colour over the tileset's");
        scene.view->SetRoomPalette(room.palette);
        scene.Shoot();
        CHECK_MSG(scene.CountRgb(TILE_COLOUR) == tiles, mode + ": the tileset's again");

        // A palette animation of the own colour (only its parts are coloured again with 32-bit textures)
        RoomGraphics animated = room;
        RoomPaletteAnimation animation;
        animation.own_slots = {OWN};
        animation.own_steps = {{LINE_COLOUR}};
        animated.palette_animations = {animation};
        scene.view->SetRoom(animated);
        scene.view->SetRoomPalette(line);
        scene.Shoot();
        CHECK_MSG(scene.CountRgb(LINE_COLOUR) == tiles && scene.CountRgb(TILE_COLOUR) == 0 && scene.Count(0x0CCC) == words,
                  mode + ": an animated own colour's tiles coloured again");
        // Blocks changed and a tile animated since the room was set: theirs as the others'
        RoomGraphics moving = room;
        RoomTileAnimation tile;
        tile.first_tile = 1;
        tile.tile_count = 1;
        tile.frame_count = 2;
        tile.frames.width = tile.frames.height = 8;
        tile.frames.bpp = 8;
        tile.frames.tiles = {room.tileset.tiles[1], Solid(OWN)};
        moving.animations = {tile};
        scene.view->SetRoom(moving);
        scene.view->SetTileFrames({1});
        scene.Shoot();
        CHECK_MSG(scene.CountRgb(TILE_COLOUR) == tiles + words && scene.Count(0x0CCC) == 0, mode + ": an animated tile in an own colour");
        moving.map.foreground.assign(moving.map.foreground.size(), 1);
        scene.view->RefreshMap(moving);
        scene.Shoot();
        CHECK_MSG(scene.CountRgb(TILE_COLOUR) > tiles + words && scene.Count(0x0CCC) == 0, mode + ": changed blocks in an own colour");
        // Another room's line has none of it
        scene.view->SetRoom(room);
        scene.Shoot();
        CHECK_MSG(scene.CountRgb(TILE_COLOUR) == tiles, mode + ": a room loaded after a line's own colours");
    }

    // The lines' own colours and tones, in the room's line, the player's and two of the sprites' own
    void CheckLines(bool indexed)
    {
        const std::string mode = indexed ? "8-bit" : "32-bit";
        Scene scene(indexed);
        const RoomGraphics room = MakeOwnRoom(TILE_COLOUR);
        scene.view->SetRoom(room);
        scene.view->CentreOn(CENTRE_X, CENTRE_Y);
        scene.view->SetSpriteSheet(OWN_SHEET, OwnSheet());
        scene.view->SetSpriteSheet(RGB_SHEET, RgbSheet());
        // Two lines of sprites with the same words, the second with an own colour of the sheet's number
        // and the player's with another; (the line's over the sheet's)
        constexpr uint32_t ENTITY_COLOUR = Rgba(0xD7, 0x42, 0x8C), PLAYER_COLOUR = Rgba(0x46, 0xC8, 0xB9);
        PaletteLine plain, entity, player;
        entity.own.Set(OWN, ENTITY_COLOUR);
        player.own.Set(OWN, PLAYER_COLOUR);
        scene.view->SetSpritePalette(0, plain, static_cast<uint16_t>(0xFC00));
        scene.view->SetSpritePalette(1, entity, static_cast<uint16_t>(0xFC00));
        scene.view->SetPlayerPalette(player);
        struct Drawn
        {
            SpritePaletteRef palette;
            VisualEffect::Line line;
        };
        const std::vector<Drawn> lines{{SpritePaletteRef::Room(), VisualEffect::Line::ROOM}, {SpritePaletteRef::Player(), VisualEffect::Line::OTHER},
                                       {SpritePaletteRef::Own(0), VisualEffect::Line::OTHER}, {SpritePaletteRef::Own(1), VisualEffect::Line::OTHER}};
        std::vector<RoomView::SpriteDraw> draws;
        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            for (const int sheet : {OWN_SHEET, RGB_SHEET})
            {
                draws.push_back(RoomView::SpriteDraw{sheet, 0, lines[i].palette,
                                                     PixelPosition{CENTRE_X - 30 + static_cast<int>(i) * 10, CENTRE_Y + (sheet == OWN_SHEET ? 20 : 30)}, false, true});
            }
        }
        // (A tile that shows OWN, and no sprite over it: as the picture without them has it)
        scene.Shoot();
        int tile_x = -1, tile_y = -1;
        for (int y = 0; y < scene.h && tile_x < 0; ++y)
        {
            for (int x = 0; x < scene.w && tile_x < 0; ++x)
            {
                const SDL_Color c = scene.At(x, y), own = Palette::RgbaToSdl(TILE_COLOUR);
                if (c.r == own.r && c.g == own.g && c.b == own.b)
                {
                    tile_x = x;
                    tile_y = y;
                }
            }
        }
        CHECK_MSG(tile_x >= 0, mode + ": a tile in the tileset's own colour");
        scene.view->ShowSprites(draws);
        scene.Shoot();
        // The middle of a sprite, in the picture's pixels
        const float per_game_pixel = static_cast<float>(scene.w) / scene.view->GetViewWidth();
        const auto at = [&](std::size_t draw)
        {
            const float x = static_cast<float>(draws[draw].anchor.x + SPRITE_SIZE / 2 - CENTRE_X) + scene.view->GetViewWidth() / 2.0f;
            const float y = static_cast<float>(draws[draw].anchor.y + SPRITE_SIZE / 2 - CENTRE_Y) + scene.view->GetViewHeight() / 2.0f;
            return scene.At(static_cast<int>(x * per_game_pixel), static_cast<int>(y * per_game_pixel));
        };
        PaletteLine room_line = room.palette;
        int level = 0;
        VisualEffect effect;
        const auto check = [&](const std::string& what)
        {
            scene.view->SetColourState(effect, level, false);
            scene.Shoot();
            const auto same = [](SDL_Color a, uint32_t rgba) { const SDL_Color b = Palette::RgbaToSdl(rgba); return a.r == b.r && a.g == b.g && a.b == b.b; };
            const auto shown = [&](uint32_t colour, const LineTone& tone, VisualEffect::Line line) { return ShowOwn(colour, tone, level, true, effect, line); };
            const uint32_t tile = room_line.own.Has(OWN) ? room_line.own.rgba[OWN] : TILE_COLOUR;
            CHECK_MSG(same(scene.At(tile_x, tile_y), shown(tile, room_line.tone, VisualEffect::Line::ROOM)), mode + ": " + what + ": the tile, " + Hex(scene.At(tile_x, tile_y)));
            const PaletteLine* given[] = {&room_line, &player, &plain, &entity};
            for (std::size_t i = 0; i < lines.size(); ++i)
            {
                const uint32_t own = given[i]->own.Has(OWN) ? given[i]->own.rgba[OWN] : SPRITE_OWN;
                CHECK_MSG(same(at(i * 2), shown(own, given[i]->tone, lines[i].line)), mode + ": " + what + ": the own colour in line " + std::to_string(i) + ", " + Hex(at(i * 2)));
                CHECK_MSG(same(at(i * 2 + 1), shown(TRUE_COLOUR, given[i]->tone, lines[i].line)),
                          mode + ": " + what + ": true colour in line " + std::to_string(i) + ", " + Hex(at(i * 2 + 1)));
            }
        };
        check("a line's own colour over the sheet's");

        // The room's line darkened by its tone alone (the words the same): its tiles and its sprites, and
        // no other line's
        const PaletteLine dark = NoMoneyStep(NoMoneyStep(room.palette, true, room.palette), true, room.palette);
        room_line.tone = dark.tone;
        scene.view->SetRoomPalette(room_line);
        check("the room's tone");
        // With a colour of the line's own, and a fade and an effect after the tone
        room_line = dark;
        room_line.own.Set(OWN, LINE_COLOUR);
        scene.view->SetRoomPalette(room_line);
        check("the room's own colour and tone");
        level = 2;
        check("under a fade too");
        level = 0;
        effect.Start(VisualEffect::Id::RED);
        check("under the red flash too");
        effect = {};
        effect.Start(VisualEffect::Id::BLACK);
        check("under the grey flash too");
        effect = {};
        // The player's and an entity's tone alone
        const std::vector<PaletteRun> cure{{{0, 1, 2}, 8, 1, 5, false}};
        player.tone = RunLine(player, cure, 5, 2).tone;
        scene.view->SetPlayerPalette(player);
        entity.tone = FillTone(0x24E);
        scene.view->SetSpritePalette(1, entity, static_cast<uint16_t>(0xFC00));
        check("the player's tone and an entity's");
        // The poison's flash: every pixel of the room's line white, whatever colour it is
        scene.view->ShowSprites({draws[0], draws[1]});
        PaletteLine fill = room_line;
        fill.words.fill(0x0EEE);
        fill.tone = FillTone(0x0EEE);
        scene.view->SetRoomPalette(fill);
        scene.view->SetColourState({}, 0);
        scene.Shoot();
        CHECK_MSG(scene.Count(0x0EEE) == scene.w * scene.h, mode + ": the poison's flash whitens every pixel, own and true colours too (" +
                                                                 std::to_string(scene.w * scene.h - scene.Count(0x0EEE)) + " not)");
        // And all back
        room_line = room.palette;
        player.tone = entity.tone = {};
        scene.view->SetRoomPalette(room_line);
        scene.view->SetPlayerPalette(player);
        scene.view->SetSpritePalette(1, entity, static_cast<uint16_t>(0xFC00));
        scene.view->ShowSprites(draws);
        check("all as they were");

        // A room whose palette file gives the own colour shows it as it is set; and its tone moves the
        // tiles of an animated own colour and the others
        RoomGraphics given = room;
        given.palette.own.Set(OWN, LINE_COLOUR);
        RoomPaletteAnimation animation;
        animation.own_slots = {OWN};
        animation.own_steps = {{LINE_COLOUR}};
        given.palette_animations = {animation};
        scene.view->SetRoom(given);
        scene.view->CentreOn(CENTRE_X, CENTRE_Y);
        scene.view->ShowSprites(draws);
        room_line = given.palette;
        check("a room's palette file's own colour");
        room_line.tone = dark.tone;
        scene.view->SetRoomPalette(room_line);
        check("its tone, the colour animated");
    }

    // The effects' waves and stars by the sine table the view is given (SetSineTable: the archive's), none
    // of its own
    void CheckSineTable()
    {
        // (A game pixel to one of the output's: the software renderer leaves out a line half that high)
        Scene scene(false, Graphics::UNITS_PER_GAME_PIXEL);
        scene.view->SetRoom(MakeRoom());
        scene.view->CentreOn(CENTRE_X, CENTRE_Y);
        const auto shoot = [&](VisualEffect::Id id, int ticks, int sine)
        {
            GameRandom random;
            VisualEffect effect;
            effect.Start(id);
            for (int i = 0; i < ticks; ++i)
            {
                effect.Tick(random);
            }
            SineTable table;
            table.values.fill(static_cast<int16_t>(sine));
            scene.view->SetSineTable(table);
            scene.view->SetColourState(effect, 0);
            scene.Shoot();
            return scene.pixels;
        };
        const auto same = [](const SDL_Color& a, const SDL_Color& b) { return a.r == b.r && a.g == b.g && a.b == b.b; };
        // On the way out the waves' counter goes down from $FF, and their amplitude is $100 less it: at 200,
        // while the room still shows, a sine of 256 shifts each line 56 / 4
        constexpr int TICKS = 1 + VisualEffect::TREE_LEAD + 255 - 200, SHIFT = 14;
        const auto flat = shoot(VisualEffect::Id::TREE_OUT, TICKS, 0);
        const auto shifted = shoot(VisualEffect::Id::TREE_OUT, TICKS, 256);
        int wrong = 0, apart = 0;
        for (std::size_t at = 0; at < flat.size() && at < shifted.size(); ++at)
        {
            const std::size_t x = at % static_cast<std::size_t>(scene.w);
            wrong += x >= SHIFT && !same(shifted[at], flat[at - SHIFT]);
            apart += !same(shifted[at], flat[at]);
        }
        CHECK_MSG(!flat.empty() && flat.size() == shifted.size() && wrong == 0, "the waves by the view's sine table: " + std::to_string(wrong) + " pixels wrong");
        CHECK_MSG(apart > 0, "the waves show");
        const auto column = shoot(VisualEffect::Id::NOLE_IN, 200, 0);
        const auto fountain = shoot(VisualEffect::Id::NOLE_IN, 200, 128);
        CHECK_MSG(!std::equal(column.begin(), column.end(), fountain.begin(), fountain.end(), same), "the stars by the view's sine table");
    }
}

int main()
{
    {
        // The process's first window's first frame read back has a stray pixel with SDL's software
        // renderer (room_view_refresh_test), so one is drawn first and thrown away
        Scene first(false);
        first.Shoot();
    }
    Check(false);
    Check(true);
    CheckOwn(false);
    CheckOwn(true);
    CheckLines(false);
    CheckLines(true);
    CheckSineTable();
    std::printf("room_view_colours_test: %d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
