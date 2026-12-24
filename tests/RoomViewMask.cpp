// room_view_mask_test: RoomView's view masks (SetViewMasking, RoomGraphics::view_masks: rooms/
// view_masks.yaml): the blocks of a room's masks aren't drawn, each in the layers its rectangle
// masks, and nothing else changes. Through SDL's software renderer in a window of the dummy video
// driver (no window shows), with 8-bit textures and with 32-bit ones, on a hand-made room with a
// stash (both layers masked, an animated tile in it) and a floor cell whose background alone is
// masked:
// - the room drawn masked is the room drawn unmasked with those blocks blank, pixel for pixel (and
//   differs from it), the room given unchanged, and the blocks left out counted;
// - so with the tile animation on another frame;
// - turned off (the M key), the room drawn again (RefreshMap) is the room unmasked, the camera kept,
//   and on again masked;
// - a swap applied (RefreshMap) draws as SetRoom draws the swapped room, the destination changing,
//   and a masked block changed stays undrawn.
// Needs no ROM or archive.
#include "Check.h"
#include "EntityPlacement.h"
#include "Graphics.h"
#include "RoomView.h"
#include "TileSwaps.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace
{
    constexpr int WIDE_WIDTH = 1280;
    constexpr int WIDE_HEIGHT = 720;
    constexpr uint16_t IMPASSABLE = 0x4000;

    std::vector<uint8_t> Solid(uint8_t colour)
    {
        return std::vector<uint8_t>(64, colour);
    }

    constexpr uint16_t FLOOR_BLOCK = 1;
    constexpr uint16_t STASH_BLOCK = 2;
    constexpr uint16_t ANIMATED_BLOCK = 3;
    constexpr int ANIMATED_TILE = 3;
    constexpr int ANIMATED_FRAMES = 3;

    std::size_t At(const RoomMap& map, int x, int y)
    {
        return static_cast<std::size_t>(y - map.top) * map.width + (x - map.left);
    }

    // A 48x16 map at (12, 12), a 6x6 floor at its top-left corner (its background; a doorway on
    // its first cell, an animated block at (13, 13)), the rest impassable. The stash, (52-53, 14-15)
    // in both layers (its top-left foreground block animated), swap 0 copies onto the floor at
    // (14-15, 14-15). Masked: the stash, and (15, 16)'s background, under a foreground block that
    // isn't.
    RoomGraphics MakeRoom()
    {
        RoomGraphics room;
        RoomMap& map = room.map;
        map.left = 12;
        map.top = 12;
        map.width = 48;
        map.height = 16;
        map.foreground.assign(static_cast<std::size_t>(map.width) * map.height, 0);
        map.background = map.foreground;
        map.heightmap_width = 48;
        map.heightmap_height = 16;
        map.heightmap.assign(static_cast<std::size_t>(map.heightmap_width) * map.heightmap_height, IMPASSABLE);
        for (int y = 12; y < 18; ++y)
        {
            for (int x = 12; x < 18; ++x)
            {
                map.heightmap[At(map, x, y)] = 0x0000;
                map.background[At(map, x, y)] = FLOOR_BLOCK;
            }
        }
        map.background[At(map, 13, 13)] = ANIMATED_BLOCK;
        map.foreground[At(map, 15, 16)] = STASH_BLOCK;
        for (int y = 14; y <= 15; ++y)
        {
            for (int x = 52; x <= 53; ++x)
            {
                map.foreground[At(map, x, y)] = STASH_BLOCK;
                map.background[At(map, x, y)] = STASH_BLOCK;
            }
        }
        map.foreground[At(map, 52, 14)] = ANIMATED_BLOCK;
        room.tileset.width = room.tileset.height = 8;
        room.tileset.bpp = 4;
        room.tileset.tiles = {Solid(0), Solid(1), Solid(2), Solid(5)};
        RoomBlock floor, stash, animated;
        floor.tiles = {1, 1, 1, 1};
        stash.tiles = {2, 2, 2, 2};
        animated.tiles = {ANIMATED_TILE, ANIMATED_TILE, ANIMATED_TILE, ANIMATED_TILE};
        room.blocks = {RoomBlock{}, floor, stash, animated};
        for (int colour = 1; colour < 16; ++colour)
        {
            // Each its own, none black: blue from colour's low bits, green from its 8 bit
            room.palette[static_cast<std::size_t>(colour)] = static_cast<uint16_t>((colour & 7) * 2 << 8 | (colour >> 3 & 1) * 0xE0);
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
            animation.frames.tiles.push_back(Solid(static_cast<uint8_t>(frame == 0 ? 5 : 8 + frame)));
        }
        room.animations = {animation};
        RoomWarp door;
        door.x = 12;
        door.y = 12;
        room.warps = {door};
        RoomTileSwap swap;
        swap.trigger = 0;
        swap.map = {52, 14, 14, 14, 2, 2};
        swap.heightmap = {14, 14, 14, 14, 1, 1};
        room.tile_swaps = {swap};
        room.view_masks = {RoomViewMask{52, 14, 2, 2, true, true}, RoomViewMask{15, 16, 1, 1, false, true}};
        return room;
    }

    // The room with its masks' blocks blank by hand, and no masks: what the masked room must look like
    RoomGraphics Blanked(RoomGraphics room)
    {
        for (int y = 14; y <= 15; ++y)
        {
            for (int x = 52; x <= 53; ++x)
            {
                room.map.foreground[At(room.map, x, y)] = 0;
                room.map.background[At(room.map, x, y)] = 0;
            }
        }
        room.map.background[At(room.map, 15, 16)] = 0;
        room.view_masks.clear();
        return room;
    }

    struct Scene
    {
        std::shared_ptr<Graphics> graphics;
        std::unique_ptr<RoomView> view;

        // A window of width x height pixels, a game pixel to each
        Scene(int width, int height, bool indexed)
            : graphics(std::make_shared<Graphics>(width, height, "RoomView mask test")),
              view(std::make_unique<RoomView>(graphics, static_cast<float>(graphics->GetWidth()) / width))
        {
            view->UseIndexedTextures(indexed);
            CHECK_MSG(view->GetViewWidth() == width && view->GetViewHeight() == height, "a game pixel to each of the window's");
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

    std::size_t Differences(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b)
    {
        if (a.size() != b.size() || a.empty())
        {
            return a.size() + b.size() + 1;
        }
        std::size_t count = 0;
        for (std::size_t i = 0; i < a.size(); ++i)
        {
            count += a[i] != b[i];
        }
        return count;
    }

    // The room drawn wide round centre, masked or not, its animation on frame (0: the tileset's own)
    std::vector<uint32_t> Wide(const RoomGraphics& room, bool indexed, bool masked, PixelPosition centre, int frame = 0)
    {
        Scene scene(WIDE_WIDTH, WIDE_HEIGHT, indexed);
        scene.view->SetViewMasking(masked);
        scene.view->SetRoom(room);
        scene.view->SetTileFrames({frame});
        scene.view->CentreOn(centre.x, centre.y);
        return scene.Shot();
    }

    void CheckMade(bool indexed)
    {
        const std::string mode = indexed ? "8-bit" : "32-bit";
        const RoomGraphics room = MakeRoom();
        const RoomGraphics copy = room;
        const RoomGraphics blanked = Blanked(room);
        // Round the floor's far corner: the stash and the floor in view
        EntityPosition corner;
        corner.x = 17;
        corner.y = 12;
        const PixelPosition centre = GetEntityAnchor(room.map, corner);
        const auto unmasked = Wide(room, indexed, false, centre);
        const auto masked = Wide(room, indexed, true, centre);
        const auto expected = Wide(blanked, indexed, false, centre);
        CHECK_MSG(Differences(masked, expected) == 0, mode + ": drawn masked as the room with those blocks blank");
        CHECK_MSG(Differences(masked, unmasked) > 0, mode + ": masked differs from unmasked");
        // Masking off, or on with no masks, draws the room as it is
        CHECK_MSG(Differences(Wide(blanked, indexed, true, centre), expected) == 0, mode + ": no masks, nothing left out");
        CHECK_MSG(room.map.foreground == copy.map.foreground && room.map.background == copy.map.background && room.view_masks == copy.view_masks,
                  mode + ": the room given unchanged");
        // The animation on another frame: the same
        for (const int frame : {1, 2})
        {
            const auto masked_frame = Wide(room, indexed, true, centre, frame);
            CHECK_MSG(Differences(masked_frame, Wide(blanked, indexed, false, centre, frame)) == 0,
                      mode + ": frame " + std::to_string(frame) + " drawn masked as the room blank there");
            CHECK_MSG(Differences(masked_frame, masked) > 0, mode + ": frame " + std::to_string(frame) + " animates the floor's block");
        }
        {
            // Frames stepped on a view set up masked
            Scene scene(WIDE_WIDTH, WIDE_HEIGHT, indexed);
            scene.view->SetRoom(room);
            scene.view->CentreOn(centre.x, centre.y);
            scene.view->SetTileFrames({1});
            scene.view->SetTileFrames({2});
            const auto stepped = scene.Shot(); // Before another window is made (Wide)
            CHECK_MSG(Differences(stepped, Wide(blanked, indexed, false, centre, 2)) == 0, mode + ": frames stepped masked");
        }
        // Off and on again (the M key): the room drawn again, the camera kept
        {
            Scene scene(WIDE_WIDTH, WIDE_HEIGHT, indexed);
            scene.view->SetRoom(room);
            scene.view->CentreOn(centre.x, centre.y);
            CHECK(scene.view->IsViewMasking());
            CHECK_EQ(scene.view->CountMaskedBlocks(), 9); // The stash's 4 in each layer, (15, 16)'s background
            scene.view->SetViewMasking(false);
            CHECK_MSG(Differences(scene.Shot(), masked) == 0, mode + ": the setting waits for the room to be drawn again");
            scene.view->RefreshMap(room);
            CHECK_MSG(Differences(scene.Shot(), unmasked) == 0, mode + ": turned off, drawn unmasked, the camera kept");
            CHECK_EQ(scene.view->CountMaskedBlocks(), 0);
            scene.view->SetViewMasking(true);
            scene.view->RefreshMap(room);
            CHECK_MSG(Differences(scene.Shot(), masked) == 0, mode + ": on again");
            CHECK_EQ(scene.view->CountMaskedBlocks(), 9);
        }
        // A swap applied: drawn as SetRoom draws the swapped room
        {
            RoomGraphics swapped = room;
            ApplyTileSwap(swapped.map, swapped.tile_swaps[0]);
            Scene scene(WIDE_WIDTH, WIDE_HEIGHT, indexed);
            scene.view->SetRoom(room);
            scene.view->CentreOn(centre.x, centre.y);
            scene.view->RefreshMap(swapped);
            const auto after = scene.Shot(); // Before another window is made (Wide)
            CHECK_MSG(Differences(after, Wide(swapped, indexed, true, centre)) == 0, mode + ": a swap refreshed as SetRoom shows it");
            CHECK_MSG(Differences(after, Wide(Blanked(swapped), indexed, false, centre)) == 0, mode + ": the swapped room, its masks blank");
            CHECK_MSG(Differences(after, masked) > 0, mode + ": the destination changed");
        }
        // A masked block changed (as a door's graphic cleared might): RefreshMap leaves it undrawn
        {
            RoomGraphics changed = room;
            changed.map.foreground[At(changed.map, 53, 15)] = FLOOR_BLOCK;
            changed.map.background[At(changed.map, 15, 16)] = STASH_BLOCK;
            Scene scene(WIDE_WIDTH, WIDE_HEIGHT, indexed);
            scene.view->SetRoom(room);
            scene.view->CentreOn(centre.x, centre.y);
            scene.view->RefreshMap(changed);
            CHECK_MSG(Differences(scene.Shot(), masked) == 0, mode + ": a masked block changed stays undrawn through RefreshMap");
            // And an unmasked one changed is drawn
            changed.map.foreground[At(changed.map, 14, 16)] = STASH_BLOCK;
            scene.view->RefreshMap(changed);
            CHECK_MSG(Differences(scene.Shot(), masked) > 0, mode + ": an unmasked block changed is drawn");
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
        // renderer, so one is drawn first and thrown away
        Scene first(320, 224, false);
        first.Shot();
    }
    CheckMade(false);
    CheckMade(true);
    SDL_Quit();
    std::printf("room_view_mask_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
