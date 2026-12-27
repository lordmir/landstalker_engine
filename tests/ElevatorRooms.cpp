// elevator_rooms_test: the Verla Mine elevators (rooms 257, 261 and 262) ridden across their room
// changes, through RoomSession, in each archive given. Their rooms, platforms, scripts and the fall
// and climb tables (roomfalldests.bin: 257 to 261, 261 to 262; roomclimbdests.bin: 262 to 261, 261
// to 257) are the same in all six releases. The archives are the user's, given as arguments: not run
// by ctest.
//
// How the game keeps the player on a platform across a room change: LoadRoom_0 (mapload.asm:157-184)
// places them by how they came (SetPlayerArrivalZ, :194-243): down a pit (mode 1) half a level under
// the new room's top, already falling ($10), or carried up (mode 2) as far above the floor of their
// cell as they were above the old room's top, plus 7; nothing of the ride is kept (InitPlayerForRoom
// sets SpriteUnderneath to none, :394). Then InitSprites validates each of the new room's sprites, in
// slot order, and lifts the player onto the top of any that overlaps them (InitSpritePositions,
// loadroomsprites.asm:572-581: Z = its HitBoxZEnd + 1). The destination's platform spawns where the
// arrival puts the player inside it, or (262 up to 261) just under them, so they stand on it; the
// next frame finds it under them (FindSpritesUnderneath, gameloop.asm:35) and they ride on.
//
// Each crossing starts in the room it leaves, the player on its platform, and lets the platform
// carry them (no buttons) until the floor takes them to the next room. It checks:
// - the room change: its kind, where to, and the player's height as it starts;
// - the arrival: the room, and the player standing on the platform's top as the room is loaded;
// - the ride after it: the platform under them, each frame, for RIDE_FRAMES frames;
// - that ride against the same room entered with the player where SetPlayerArrivalZ puts them
//   (RoomSession::Enter, as a scenario starts): the player and every sprite the same, frame by frame.
//   The scenarios S-EL5 to S-EL8 (tests/scenario/scenarios) start there, and the reference model of
//   the asm (tests/reference/game_model.h) agrees with the engine on them, frame by frame, as it does
//   on the rides to the room changes (S-EL1 to S-EL4): so the rides here are the game's. (Only the
//   pit's fall rate differs from the scenarios' start, and the comparison shows it changes nothing.)
// Without InitSpritePositions' lift (Player::AddRoomSprite) the player arrives inside the platform
// in three of the four, which isn't a floor to them (GetSpriteFloorUnder, gravity.asm:178-179, wants
// its top under their feet), and they fall through it.
#include "Check.h"

#include "AssetSource.h"
#include "NewGame.h"
#include "RoomSession.h"

#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace
{
    // As long as the platform under them goes one way after each arrival
    constexpr int RIDE_FRAMES = 90;
    // Longer than any of the rides to a room change (the longest, 262's, takes 464 frames)
    constexpr int MAX_RIDE_FRAMES = 1000;

    struct Crossing
    {
        const char* name;
        uint16_t from;
        int cx, cy, z;          // The player on a platform in the room left: centre in sixteenths, z
        FloorEvent::Kind kind;  // The room change the ride ends in
        uint16_t to;
        int departure_z;        // The player's z as the floor takes them
        int arrival_z;          // Where SetPlayerArrivalZ puts them
        int standing_z;         // And after InitSpritePositions
        int platform;           // The platform they stand on: GetBodies' index
    };

    // Platforms (type 76, height 8): 257's at (26.5, 24.5), z 24 (script 244: up 144, down 224, up
    // 80) over pit cells of level 1; 261's first at (26.5, 24.5), z 216 (245: down 100, up 260) and
    // second at (28.5, 24.5), z 16 (247: up 100, down 340), over pit cells of level 1; 262's at
    // (28.5, 24.5), z 216 (246: down 216, up 296) over elevator cells (type $0F) of level 0. 257's
    // top is 192 (g_RoomMaxHeight), 261's and 262's 224.
    const Crossing CROSSINGS[] = {
        // Down the pit (HandleFloorPit, floortypes.asm:290-308: on the pit floor, 16) as 257's
        // platform sinks; mode 1: 224 - 8 = 216 (:195-200, :237-242), in 261's first platform
        // (216-223): lifted to 224
        {"257 down to 261", 257, 424, 392, 32, FloorEvent::Kind::FALL, 261, 16, 216, 224, 1},
        // Likewise on 261's second platform into 262, onto its platform (216-223)
        {"261 down to 262", 261, 456, 392, 24, FloorEvent::Kind::FALL, 262, 16, 216, 224, 1},
        // Carried past 262's top (HandleFloorElevator, floortypes.asm:312-327: Z's low byte over
        // 224, riding): 225; mode 2: 16 + (225 - 224) + 7 = 24 (mapload.asm:209-221, :237-238), just
        // over 261's second platform (16-23): no lift
        {"262 up to 261", 262, 456, 392, 224, FloorEvent::Kind::ELEVATOR, 261, 225, 24, 24, 2},
        // Likewise on 261's first platform into 257: 24, in 257's platform (24-31): lifted to 32
        {"261 up to 257", 261, 424, 392, 224, FloorEvent::Kind::ELEVATOR, 257, 225, 24, 32, 1},
    };

    struct Frame
    {
        int cx, cy, z, head, fall_rate, action, underneath;
        std::vector<int> sprites_z;
        bool operator==(const Frame&) const = default;
    };

    Frame Capture(const RoomSession& session)
    {
        const Player& player = session.GetPlayer();
        const EntityPosition& p = player.GetPosition();
        const Player::State& state = player.GetState();
        const SpriteList& bodies = session.GetBodies();
        Frame f{p.x * 16 + p.sub_x, p.y * 16 + p.sub_y, p.z, state.head, state.fall_rate, state.action,
                bodies.at(0).underneath, {}};
        for (std::size_t i = 1; i < bodies.size(); ++i)
        {
            f.sprites_z.push_back(bodies[i].box.z);
        }
        return f;
    }

    EntityPosition Position(int cx, int cy, int z)
    {
        return {cx >> 4, cy >> 4, cx & 15, cy & 15, z, Facing::NORTH_EAST};
    }

    void Run(const std::shared_ptr<const AssetSource>& assets, const Crossing& c)
    {
        const std::string name = c.name;
        // The entities as the engine spawns them (main's LoadEntityData), without the player's sheet
        RoomEntities::Data data;
        data.types = std::shared_ptr<const EntityTypes>(assets, &assets->GetEntityTypes());
        data.rules = std::shared_ptr<const EntitySpawnRules>(assets, &assets->GetEntitySpawnRules());
        data.behaviours = assets->GetBehaviours();
        data.status_bar = assets->GetStatusBarPalette();
        auto sheets = std::make_shared<std::map<uint8_t, std::shared_ptr<const SpriteSheet>>>();
        data.sheets = [assets, sheets](uint8_t id) -> std::shared_ptr<const SpriteSheet> {
            auto& sheet = (*sheets)[id];
            if (!sheet)
            {
                sheet = std::make_shared<const SpriteSheet>(assets->GetSprite(id));
            }
            return sheet;
        };
        data.scripts = assets->GetScripts();
        const auto loader = [assets](uint16_t index) { return assets->GetRoom(index); };
        const Joypad none;

        // The ride, to the room change
        RoomSession ride(loader, assets->GetPhysicsRules(), assets->GetInputPlaybackRules(), assets->GetRoomMusic(), data, MakeNewGame(*assets));
        ride.Enter(assets->GetRoom(c.from), Position(c.cx, c.cy, c.z));
        int frames = 0;
        while (!ride.GetEvents().room_change && frames < MAX_RIDE_FRAMES)
        {
            ride.OnTick(none);
            // Found on the platform as the first frame starts (FindSpritesUnderneath)
            CHECK_MSG(frames > 0 || ride.GetBodies().at(0).underneath >= 1, name + ": the player starts on the platform");
            ++frames;
        }
        const auto& change = ride.GetEvents().room_change;
        CHECK_MSG(change.has_value(), name + ": the platform takes the player to a room change");
        if (!change)
        {
            return;
        }
        CHECK_MSG(change->kind == c.kind, name + ": the room change's kind");
        CHECK_MSG(change->room == c.to, name + ": the room change's destination: " + std::to_string(change->room));
        const int departure_z = ride.GetPlayer().GetPosition().z;
        CHECK_MSG(departure_z == c.departure_z,
                  name + ": the player's z as the floor takes them: " + std::to_string(departure_z));
        CHECK_MSG(change->kind != FloorEvent::Kind::FALL || change->riding, name + ": down the pit riding");
        const int cx = Capture(ride).cx, cy = Capture(ride).cy;

        // The room change's steps, the room loaded among them; then the rest of the frame that
        // started it, in the new room (RoomSession::Tick), the first of the ride on
        int arrived_z = -1;
        while (ride.IsBusy())
        {
            ride.OnTick(none);
            if (ride.GetEvents().room_changed)
            {
                const SpriteList& bodies = ride.GetBodies();
                const int z = ride.GetPlayer().GetPosition().z;
                arrived_z = z;
                CHECK_MSG(ride.GetRoomIndex() == c.to, name + ": the room loaded: " + std::to_string(ride.GetRoomIndex()));
                CHECK_MSG(z == c.standing_z, name + ": the player's z once the room has loaded: " + std::to_string(z) +
                                                 ", not " + std::to_string(c.standing_z));
                CHECK_MSG(static_cast<int>(bodies.size()) > c.platform &&
                              z == bodies[static_cast<std::size_t>(c.platform)].box.z_end + 1,
                          name + ": the player stands on the platform's top as the room loads");
                CHECK_MSG(ride.GetPlayer().GetState().fall_rate == (c.kind == FloorEvent::Kind::FALL ? 0x10 : 0),
                          name + ": the player's fall rate as they arrive");
            }
        }
        CHECK_MSG(arrived_z >= 0, name + ": the room loads");

        // The same room entered with the player where SetPlayerArrivalZ puts them
        RoomSession entered(loader, assets->GetPhysicsRules(), assets->GetInputPlaybackRules(), assets->GetRoomMusic(), data, MakeNewGame(*assets));
        entered.Enter(assets->GetRoom(c.to), Position(cx, cy, c.arrival_z));
        int fell_at = -1, differs_at = -1;
        for (int frame = 0; frame < RIDE_FRAMES; ++frame)
        {
            ride.OnTick(none);
            entered.OnTick(none);
            CHECK_MSG(!ride.GetEvents().room_change, name + ": no room change on frame " + std::to_string(frame));
            const SpriteList& bodies = ride.GetBodies();
            const int z = ride.GetPlayer().GetPosition().z;
            if (fell_at < 0 && (bodies.at(0).underneath != c.platform ||
                                z != bodies.at(static_cast<std::size_t>(c.platform)).box.z_end + 1))
            {
                fell_at = frame;
            }
            if (differs_at < 0 && !(Capture(ride) == Capture(entered)))
            {
                differs_at = frame;
            }
        }
        CHECK_MSG(fell_at < 0, name + ": the player rides the platform: off it on frame " + std::to_string(fell_at));
        CHECK_MSG(differs_at < 0, name + ": the ride is as from the arrival height: differs on frame " +
                                      std::to_string(differs_at));
        std::printf("  %s: room change on frame %d at z %d; arrived at z %d\n", c.name, frames - 1, departure_z, arrived_z);
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: %s ARCHIVE.zip...\n", argv[0]);
        return 2;
    }
    for (int i = 1; i < argc; ++i)
    {
        const int failed = check::failed;
        try
        {
            const auto assets = OpenAssetSource(argv[i]);
            for (const Crossing& crossing : CROSSINGS)
            {
                Run(assets, crossing);
            }
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, std::string(argv[i]) + ": " + e.what());
        }
        std::printf("%s: %s\n", argv[i], check::failed == failed ? "passed" : "FAILED");
    }
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
