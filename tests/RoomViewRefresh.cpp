// room_view_refresh_test: RoomView::RefreshMap, which shows a room's map after its cells change (a
// tile swap, a door's graphic cleared) by drawing again only the blocks that differ. What it shows
// must be what SetRoom shows for the changed room, every pixel, with the camera, the sprites and the
// tile animations' frames kept as they were (SetRoom hides the sprites, centres the camera and puts
// the animations back on frame 0). On hand-made rooms, with 8-bit textures and with 32-bit ones,
// through SDL's software renderer in a window of the dummy video driver (no window shows): a block
// changed in each layer and priority, one cleared, an animated tile brought in at the frame its
// animation shows, and a room with an animation none of whose tiles showed until a change brings
// one in. Needs no ROM or archive.
#include "Check.h"
#include "Graphics.h"
#include "RoomView.h"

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
    // The tileset's tiles: 0 blank, then one of each colour; tile 4 is animated (ANIMATED_FRAMES
    // frames of it, each a colour of its own)
    constexpr int ANIMATED_TILE = 4;
    constexpr int ANIMATED_FRAMES = 3;

    std::vector<uint8_t> Solid(uint8_t colour)
    {
        return std::vector<uint8_t>(64, colour);
    }

    // A 4x3 room. Blocks: 0 blank, 1 low tiles of colour 1, 2 high tiles of colour 2 (one corner
    // low, colour 3), 3 the animated tile in its top-left corner (high) and colour 1 tiles, 4 an
    // animated tile low in its bottom-right corner. animated_shown: whether a block with the
    // animated tile is on the map
    RoomGraphics MakeRoom(bool animated_shown)
    {
        RoomGraphics room;
        room.map.left = 2;
        room.map.top = 1;
        room.map.width = 4;
        room.map.height = 3;
        room.map.foreground = {1, 2, 0, 1, 0, 2, 1, 0, 2, 0, 1, 1};
        room.map.background = {2, 1, 1, 0, 1, 0, 2, 2, 0, 1, 1, 0};
        if (animated_shown)
        {
            room.map.background[3] = 3;
        }
        room.tileset.width = room.tileset.height = 8;
        room.tileset.bpp = 4;
        room.tileset.tiles = {Solid(0), Solid(1), Solid(2), Solid(3), Solid(5)};
        // A pattern in the animated tile, so a flip shows
        room.tileset.tiles[ANIMATED_TILE][0] = 6;
        const uint16_t high = RoomBlock::PRIORITY;
        RoomBlock low_block, high_block, animated_high, animated_low;
        low_block.tiles = {1, 1, 1, 1};
        high_block.tiles = {static_cast<uint16_t>(2 | high), static_cast<uint16_t>(2 | high), 3, static_cast<uint16_t>(2 | high)};
        animated_high.tiles = {static_cast<uint16_t>(ANIMATED_TILE | high | RoomBlock::HFLIP), 1, 1, 1};
        animated_low.tiles = {1, 1, 1, static_cast<uint16_t>(ANIMATED_TILE | RoomBlock::VFLIP)};
        room.blocks = {RoomBlock{}, low_block, high_block, animated_high, animated_low};
        for (int colour = 1; colour < 16; ++colour)
        {
            room.palette[static_cast<std::size_t>(colour)] = static_cast<uint16_t>((colour * 0x111) & 0xEEE);
        }
        RoomTileAnimation animation;
        animation.name = "test";
        animation.first_tile = ANIMATED_TILE;
        animation.tile_count = 1;
        animation.frame_count = ANIMATED_FRAMES;
        animation.frames.width = animation.frames.height = 8;
        animation.frames.bpp = 4;
        for (int frame = 0; frame < ANIMATED_FRAMES; ++frame)
        {
            auto tile = Solid(static_cast<uint8_t>(frame == 0 ? 5 : 8 + frame));
            tile[0] = 6;
            tile[7] = 7; // The top right: a mirrored frame shows it on the left
            animation.frames.tiles.push_back(tile);
        }
        room.animations = {animation};
        return room;
    }

    std::shared_ptr<const SpriteSheet> MakeSheet()
    {
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = SPRITE_SIZE;
        sheet->origin_x = sheet->origin_y = 0;
        sheet->frames = {std::vector<uint8_t>(SPRITE_SIZE * SPRITE_SIZE, 4)};
        sheet->animations.assign(1, {0});
        return sheet;
    }

    struct Scene
    {
        std::shared_ptr<Graphics> graphics;
        std::unique_ptr<RoomView> view;

        explicit Scene(bool indexed)
            : graphics(std::make_shared<Graphics>(WIDTH, HEIGHT, "RoomView refresh test")),
              view(std::make_unique<RoomView>(graphics, 1.0f))
        {
            view->UseIndexedTextures(indexed);
            view->SetSpriteSheet(SPRITE_SHEET, MakeSheet());
            std::array<uint16_t, 16> colours{};
            colours[4] = 0x0E0;
            view->SetSpritePalette(0, colours);
        }

        // The room's pixels as drawn now, row by row (RGBA)
        std::vector<uint32_t> Shot()
        {
            SDL_Renderer* renderer = graphics->GetRenderer();
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            view->Draw(renderer);
            SDL_Surface* surface = SDL_RenderReadPixels(renderer, nullptr);
            std::vector<uint32_t> pixels;
            if (!surface)
            {
                return pixels;
            }
            for (int y = 0; y < surface->h; ++y)
            {
                for (int x = 0; x < surface->w; ++x)
                {
                    Uint8 r = 0, g = 0, b = 0, a = 0;
                    SDL_ReadSurfacePixel(surface, x, y, &r, &g, &b, &a);
                    pixels.push_back(static_cast<uint32_t>(r) << 24 | static_cast<uint32_t>(g) << 16 | static_cast<uint32_t>(b) << 8 | a);
                }
            }
            SDL_DestroySurface(surface);
            return pixels;
        }
    };

    const RoomView::SpriteDraw SPRITE{SPRITE_SHEET, 0, SpritePaletteRef::Own(0), PixelPosition{60, 30}, false, true};
    constexpr int CENTRE_X = 90, CENTRE_Y = 70;

    // What SetRoom shows for room, the camera on the centre, the sprite shown and the animation on frame
    std::vector<uint32_t> Fresh(bool indexed, const RoomGraphics& room, int frame)
    {
        Scene scene(indexed);
        scene.view->SetRoom(room);
        scene.view->SetTileFrames({frame});
        scene.view->CentreOn(CENTRE_X, CENTRE_Y);
        scene.view->ShowSprites({SPRITE});
        return scene.Shot();
    }

    std::size_t Differences(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b)
    {
        if (a.size() != b.size())
        {
            return a.size() + b.size();
        }
        std::size_t count = 0;
        for (std::size_t i = 0; i < a.size(); ++i)
        {
            count += a[i] != b[i];
        }
        return count;
    }

    void Check(bool indexed)
    {
        const std::string mode = indexed ? "8-bit" : "32-bit";
        // (Each view in a window of its own, one at a time: what SetRoom shows first, then the view
        // refreshed)
        // A room with its animated tile shown, on frame 2: blocks changed in both layers, both
        // priorities, one cleared, and the animated block brought in elsewhere (at frame 2)
        {
            const RoomGraphics original = MakeRoom(true);
            RoomGraphics room = original;
            room.map.foreground[0] = 2;
            room.map.foreground[1] = 0;
            room.map.foreground[4] = 4;
            room.map.background[0] = 3;
            room.map.background[6] = 1;
            const auto original_2 = Fresh(indexed, original, 2);
            const auto changed_2 = Fresh(indexed, room, 2);
            const auto changed_1 = Fresh(indexed, room, 1);
            const auto original_1 = Fresh(indexed, original, 1);
            Scene scene(indexed);
            scene.view->SetRoom(original);
            scene.view->SetTileFrames({2});
            scene.view->CentreOn(CENTRE_X, CENTRE_Y);
            scene.view->ShowSprites({SPRITE});
            const auto before = scene.Shot();
            CHECK_MSG(Differences(before, original_2) == 0, mode + ": the room as SetRoom shows it");
            scene.view->RefreshMap(room);
            const auto after = scene.Shot();
            CHECK_MSG(Differences(after, before) > 0, mode + ": the changed blocks show");
            const std::size_t differ = Differences(after, changed_2);
            CHECK_MSG(differ == 0, mode + ": the changed room as SetRoom shows it, the camera, the sprite and the animation's frame kept (" +
                                       std::to_string(differ) + " pixels differ)");
            // The animation goes on over the changed blocks
            scene.view->SetTileFrames({1});
            CHECK_MSG(Differences(scene.Shot(), changed_1) == 0, mode + ": the next frame over the changed blocks");
            // Nothing changed: nothing drawn again
            scene.view->RefreshMap(room);
            CHECK_MSG(Differences(scene.Shot(), changed_1) == 0, mode + ": unchanged, the same");
            // Back as it was
            scene.view->RefreshMap(original);
            CHECK_MSG(Differences(scene.Shot(), original_1) == 0, mode + ": changed back");
        }
        // An animation none of whose tiles showed (so 8-bit textures kept no images) until a change
        // brings one in: it animates from then on
        {
            const RoomGraphics original = MakeRoom(false);
            const RoomGraphics room = MakeRoom(true);
            const auto frame_0 = Fresh(indexed, room, 0);
            const auto frame_2 = Fresh(indexed, room, 2);
            Scene scene(indexed);
            scene.view->SetRoom(original);
            scene.view->SetTileFrames({2});
            scene.view->CentreOn(CENTRE_X, CENTRE_Y);
            scene.view->ShowSprites({SPRITE});
            scene.view->RefreshMap(room);
            CHECK_MSG(Differences(scene.Shot(), frame_0) == 0, mode + ": the animated tile brought in, on frame 0");
            scene.view->SetTileFrames({2});
            CHECK_MSG(Differences(scene.Shot(), frame_2) == 0, mode + ": then animated");
        }
        // A map of another size: set again, the camera kept
        {
            const RoomGraphics original = MakeRoom(true);
            RoomGraphics room = original;
            room.map.width = 3;
            room.map.height = 4;
            const auto expected = Fresh(indexed, room, 0);
            Scene scene(indexed);
            scene.view->SetRoom(original);
            scene.view->CentreOn(CENTRE_X, CENTRE_Y);
            scene.view->RefreshMap(room);
            scene.view->ShowSprites({SPRITE});
            CHECK_MSG(Differences(scene.Shot(), expected) == 0, mode + ": another size, set again");
        }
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
        // renderer (whatever is drawn: an empty view shows it too), so one is drawn first and
        // thrown away
        Scene first(false);
        first.Shot();
    }
    Check(false);
    Check(true);
    SDL_Quit();
    std::printf("room_view_refresh_test: %d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
