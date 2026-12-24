// view_masks_check: the view masks (rooms/view_masks.yaml) of assets archives or ROMs (the user's,
// given as arguments: not run by ctest) held to what the original can show (ShownModel.h). For each
// room with tile swaps or masks: its masked blocks' drawn pixels the original can show (none may
// be: the room is named and the check fails), and, for information, the pixels of its swaps'
// sources left drawn, and of the other blocks beside its masks (the rest of a stash that no swap
// copies, or the room's own), those the original never shows in brackets.
//
//   view_masks_check [--masks FILE.yaml] [--all] ARCHIVE...
//
// --masks: the rooms' masks from this file instead of each archive's (read and checked as the
// engine reads the archive's: the rooms by their rooms/rooms.yaml names). --all: a line for every
// room checked, not only those with masks or with stash left that the original never shows.
#include "ShownModel.h"
#include "SpriteCollision.h"
#include "ViewMaskCheck.h"
#include "AssetSource.h"
#include "ViewMaskFiles.h"

#include <cstdio>
#include <exception>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

int main(int argc, char** argv)
{
    std::optional<std::string> masks_path;
    bool all = false;
    std::vector<std::string> archives;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--masks" && i + 1 < argc)
        {
            masks_path = argv[++i];
        }
        else if (arg == "--all")
        {
            all = true;
        }
        else
        {
            archives.push_back(arg);
        }
    }
    if (archives.empty())
    {
        std::fprintf(stderr, "usage: view_masks_check [--masks FILE.yaml] [--all] ARCHIVE...\n");
        return 2;
    }
    bool failed = false;
    for (const std::string& path : archives)
    {
        try
        {
            const auto assets = OpenAssetSource(path);
            if (assets->GetRoomCount() == 0)
            {
                throw std::runtime_error("no rooms: " + assets->GetRoomsError());
            }
            std::optional<std::map<uint16_t, std::vector<RoomViewMask>>> masks;
            if (masks_path)
            {
                std::ifstream in(*masks_path, std::ios::binary);
                std::stringstream text;
                text << in.rdbuf();
                if (!in)
                {
                    throw std::runtime_error("can't read " + *masks_path);
                }
                masks = ViewMaskFiles::Read(text.str(), assets->GetRoomNames(), *masks_path);
            }
            const ViewMaskModel::OriginalView view =
                ViewMaskModel::GameView(ViewMaskModel::FindWaveReach(), ViewMaskModel::FindJumpRise(MakeCollisionRules(assets->GetPhysicsRules())));
            int rooms = 0, masked_rooms = 0, bad_rooms = 0, blocks = 0;
            long violations = 0, stash = 0, stash_never = 0, beside = 0, beside_never = 0;
            for (std::size_t index = 0; index < assets->GetRoomCount(); ++index)
            {
                RoomGraphics room;
                try
                {
                    room = assets->GetRoom(static_cast<uint16_t>(index));
                    if (masks)
                    {
                        const auto it = masks->find(static_cast<uint16_t>(index));
                        room.view_masks = it == masks->end() ? std::vector<RoomViewMask>{} : it->second;
                        ViewMaskFiles::Check(room, room.view_masks, room.info.name);
                    }
                }
                catch (const std::exception& e)
                {
                    std::printf("%s: room %zu: %s\n", path.c_str(), index, e.what());
                    failed = true;
                    ++bad_rooms;
                    continue;
                }
                if (room.tile_swaps.empty() && room.view_masks.empty())
                {
                    continue;
                }
                const ViewMaskModel::RoomCheck check = ViewMaskModel::CheckRoom(room, view);
                ++rooms;
                masked_rooms += !room.view_masks.empty();
                blocks += check.masked_blocks;
                violations += check.violations;
                stash += check.stash_pixels;
                stash_never += check.stash_pixels_never;
                beside += check.beside_pixels;
                beside_never += check.beside_pixels_never;
                if (all || check.violations > 0 || !room.view_masks.empty() || check.stash_pixels_never > 0)
                {
                    std::printf("%s: %s: %zu rectangles, %d blocks (%ld px) masked, %ld px the original shows%s; stash left %ld px (%ld never shown); "
                        "beside the masks %ld px (%ld never shown)\n",
                        path.c_str(), room.info.name.c_str(), room.view_masks.size(), check.masked_blocks, check.masked_pixels,
                        check.violations, check.violations > 0 ? " MASKED: WRONG" : "", check.stash_pixels, check.stash_pixels_never,
                        check.beside_pixels, check.beside_pixels_never);
                }
            }
            std::printf("%s: %d rooms checked (%d masked, %d unreadable): %d blocks masked; %ld masked px the original shows; "
                        "stash left %ld px (%ld never shown); beside the masks %ld px (%ld never shown)\n",
                        path.c_str(), rooms, masked_rooms, bad_rooms, blocks, violations, stash, stash_never, beside, beside_never);
            failed = failed || violations > 0;
        }
        catch (const std::exception& e)
        {
            std::printf("%s: %s\n", path.c_str(), e.what());
            failed = true;
        }
    }
    std::printf(failed ? "FAILED\n" : "OK\n");
    return failed ? 1 : 0;
}
