// game_start_test: every new game starts the game proper where the intro's end leaves the player,
// as the game enters it, in each archive given, through the code the engine's main starts it with
// (MakeNewGame, MakeGameStart, RoomSession::StartGame). The archives are the user's, given as
// arguments: not run by ctest.
//
// The game, in every release (dialogueactions.asm): CSA_0112 (Cutscene274) sets g_CurrentRoom and
// g_OriginalRoom to ROOM_INTRO_5 (143), the player at $2119 sub $0808 facing SW, Friday PERCH and
// PERCH, WarpToRoomNoFade (LoadRoom_0 mode 0: the player stands on room 143's one floor cell under
// them, level 2), then move.w #$FE,(g_ControllerPlayback).l. CSA_0113 (Cutscene275) sets
// g_CurrentRoom to ROOM_CAVE_GAME_BEGIN (148), the player at $2026 sub $0808 facing SW, clears
// FLAG_INTRO_IN_PROGRESS, Player_Z $90, then LookupWarpDestination (room 143 has no warps),
// LoadRoom_0 with d0 0 and StartGame. SetPlayerArrivalZ's mode 0 (_zKeepDelta, mapload.asm:228-235)
// keeps Z - Player_FloorHeight ($90 - $20) above the highest floor under them in room 148 (level 8,
// $80): Z $F0, so the game proper starts with the player dropping in. StartGame
// (screeninit.asm:6-29) ends with FadeFromBlack: 7 steps of all 64 colours from 6 levels dark, 2
// frames each. CSA_0113's pops then return to GameLoop after its UpdateEntities (gameloop.asm:37):
// the rest of that frame runs in room 148 (:38 on, Sleep(SlowDown) a VBlank), and only on the
// next, the first whole GameLoop frame, Room148's Behaviour138 takes the lock (LockPlayerInput)
// and the player falls to the floor.
//
// It checks, in each archive: the new game's state (room, place, g_OriginalRoom, Friday); the start
// (room, place, the floor of the room left, the lock); the session as StartGame leaves it (the
// room, the player at Z $F0, the lock held by the cutscene's write, the visit flag, the music, the
// screen black); the fade, frame by frame, with the game stopped (Z kept, no behaviour run) and
// Friday perched; the rest of CSA_0113's frame (no fall, no entity); then the game's frames:
// Behaviour138's lock, the fall to $80.
#include "Check.h"

#include "AssetSource.h"
#include "GameStart.h"
#include "NewGame.h"
#include "RoomSession.h"
#include "friday/Friday.h"

#include <cstdio>
#include <map>
#include <memory>
#include <string>

namespace
{
    RoomEntities::Data EntityData(const std::shared_ptr<const AssetSource>& assets)
    {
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
        data.log = [](const std::string&) {};
        return data;
    }

    // The game's values (dialogueactions.asm CSA_0112, CSA_0113; the rooms' heightmaps)
    constexpr uint16_t GAME_BEGIN = 148; // ROOM_CAVE_GAME_BEGIN
    constexpr uint16_t INTRO_5 = 143;    // ROOM_INTRO_5
    constexpr uint16_t INTRO_4 = 142;    // ROOM_INTRO_4: CSA_0112's caller's room
    constexpr int ARRIVAL_Z = 0xF0;      // $80 + ($90 - $20)
    constexpr int FLOOR = 0x80;          // Room 148's floor at $20,$26
    constexpr int FADE_FRAMES = 14;      // FadeFromBlack: 7 x (DarkenActivePalette, Sleep(1))

    void CheckStart(const std::shared_ptr<const AssetSource>& assets, const std::string& name)
    {
        auto state = MakeNewGame(*assets);
        // The new game, as the intro's end leaves it
        const EntityPosition& at = state->location.position;
        CHECK_MSG(state->location.room == GAME_BEGIN && at.x == 0x20 && at.y == 0x26 && at.sub_x == 8 && at.sub_y == 8 && at.z == 0x90 &&
                      at.facing == Facing::SOUTH_WEST,
                  name + ": the new game is at CSA_0113's place");
        CHECK_MSG(state->original_room == INTRO_5, name + ": g_OriginalRoom is CSA_0112's (" + std::to_string(state->original_room) + ")");
        CHECK_MSG(state->transient.friday.current == friday::PERCH && state->transient.friday.next == friday::PERCH,
                  name + ": Friday perched, as CSA_0112 leaves her");

        // The start
        const RoomSession::GameStart start = MakeGameStart(*assets, *state);
        CHECK_MSG(start.room == GAME_BEGIN && start.position == at, name + ": the start is the intro's end's room and place");
        const RoomGraphics left = assets->GetRoom(INTRO_5);
        CHECK_MSG(RoomMap::GetCellHeight(left.map.GetHeightmapCell(0x21, 0x19)) == 2 && start.left_floor == 0x20,
                  name + ": Player_FloorHeight is room 143's floor under them (" + std::to_string(start.left_floor) + ")");
        CHECK_MSG(start.playback_word == std::optional<uint16_t>(ControllerPlayback::LOCK_WORD), name + ": the lock CSA_0112 left");
        // The place IntroEnd::left holds is CSA_0112's own: its WarpToRoomNoFade's
        // LookupWarpDestination, on the warps of the room it runs in (ROOM_INTRO_4), finds none
        CHECK_MSG(assets->GetRoom(INTRO_4).warps.empty() && left.warps.empty(), name + ": rooms 142 and 143 have no warps to look up");

        // StartGame's session
        const auto loader = [assets](uint16_t index) { return assets->GetRoom(index); };
        RoomSession session(loader, assets->GetPhysicsRules(), assets->GetInputPlaybackRules(), assets->GetRoomMusic(), EntityData(assets), state,
                            assets->GetRoomTransitions());
        session.SetFridayRules(&assets->GetFridayRules());
        RoomGraphics room = assets->GetRoom(start.room);
        const std::optional<uint16_t> visit = room.info.visit_flag;
        session.StartGame(std::move(room), start);
        const Player& player = session.GetPlayer();
        CHECK_MSG(session.GetRoomIndex() == GAME_BEGIN && player.GetPosition().x == 0x20 && player.GetPosition().y == 0x26 &&
                      player.GetPosition().sub_x == 8 && player.GetPosition().sub_y == 8 && player.GetPosition().facing == Facing::SOUTH_WEST,
                  name + ": the player in room 148 at $2026, sub $0808, facing SW");
        CHECK_MSG(player.GetPosition().z == ARRIVAL_Z, name + ": arrived at Z $F0 (mode 0 from room 143's floor), not " +
                                                           std::to_string(player.GetPosition().z));
        CHECK_MSG(player.GetPlaybackWord() == ControllerPlayback::LOCK_WORD &&
                      session.GetPlayback().GetOwner().kind == ControllerPlayback::Owner::Kind::CSA,
                  name + ": the cutscene's lock held through the load");
        CHECK_MSG(visit && state->rooms_visited.IsSet(*visit), name + ": room 148 visited (LoadRoom_0's SetRoomVisited)");
        CHECK_MSG(session.GetEvents().music.has_value(), name + ": room 148's music starts as it loads (the intro flag cleared)");
        CHECK_MSG(session.GetDarkness() == 7 && session.IsWholePaletteFade(), name + ": the screen black before StartGame's fade");

        // FadeFromBlack: the game stopped, Friday perched
        const uint16_t perch_y = assets->GetFridayRules().perch_y;
        for (int frame = 0; frame < FADE_FRAMES; ++frame)
        {
            session.OnTick({});
            const int level = 6 - frame / 2;
            CHECK_MSG(session.GetDarkness() == level && session.IsWholePaletteFade() == (level != 0),
                      name + ": fade frame " + std::to_string(frame) + " at level " + std::to_string(level) + ", not " +
                          std::to_string(session.GetDarkness()));
            CHECK_MSG(player.GetPosition().z == ARRIVAL_Z && session.GetPlayback().GetOwner().kind == ControllerPlayback::Owner::Kind::CSA,
                      name + ": no game code on fade frame " + std::to_string(frame));
            CHECK_MSG(state->transient.friday.y == perch_y && state->transient.friday.current == friday::PERCH,
                      name + ": Friday perched on fade frame " + std::to_string(frame));
        }

        // The rest of the frame CSA_0113 ran in (its pops return to GameLoop after UpdateEntities):
        // :38 on in room 148, its Sleep(SlowDown) a VBlank; no ProcessJumpAndFall, no entity run
        session.OnTick({});
        CHECK_MSG(session.GetDarkness() == 0, name + ": the room lit for the rest of CSA_0113's frame");
        CHECK_MSG(player.GetPosition().z == ARRIVAL_Z && session.GetPlayback().GetOwner().kind == ControllerPlayback::Owner::Kind::CSA,
                  name + ": the rest of CSA_0113's frame runs from :38 (no fall, no entity), not a whole game frame");
        CHECK_MSG(!session.IsBusy(), name + ": the game goes on after the rest of CSA_0113's frame");

        // The game: Behaviour138's lock on its first whole frame, and the drop to the floor
        session.OnTick({});
        CHECK_MSG(session.GetDarkness() == 0, name + ": the room lit for the game's first frame");
        CHECK_MSG(session.GetPlayback().GetOwner().kind == ControllerPlayback::Owner::Kind::BEHAVIOUR && player.GetPlaybackWord() == ControllerPlayback::LOCK_WORD,
                  name + ": Room148's Behaviour138 takes the lock on the game's first frame");
        CHECK_MSG(player.GetPosition().z < ARRIVAL_Z, name + ": the player falls from the game's first frame");
        for (int frame = 1; frame < 60 && player.GetPosition().z != FLOOR; ++frame)
        {
            session.OnTick({});
        }
        for (int frame = 0; frame < 10; ++frame)
        {
            session.OnTick({});
        }
        CHECK_MSG(player.GetPosition().z == FLOOR, name + ": the player lands on room 148's floor, $80, not " +
                                                       std::to_string(player.GetPosition().z));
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
            CheckStart(OpenAssetSource(argv[i]), argv[i]);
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
