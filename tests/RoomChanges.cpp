// room_changes_test: room changes through doorways, pits, ladders and platforms (RoomSession), on
// hand-made rooms: the walk through a doorway, which goes on in the room arrived in (the controller
// playback the doorway started, gameloop.asm:69-104), and the room the story has standing in for
// the destination (CheckForRoomTransition, roomwarps.asm:286-308), with the original room the
// change writes (g_OriginalRoom); and the room's entities as it loads, parked where a ghost stands
// (InitSpritePositions). Needs no ROM or archive: the rooms, flags, table, entities and physics here
// are fixtures of the test.
#include "Check.h"
#include "PlaybackFixture.h"

#include "RoomSession.h"

#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
    constexpr uint16_t ROOM = 1;
    constexpr uint16_t DESTINATION = 2;
    constexpr uint16_t VARIANT = 3;
    constexpr uint16_t VARIANT2 = 4;
    constexpr uint16_t FLAG = 0x20;
    constexpr uint16_t FLAG2 = 0x31;
    constexpr uint16_t FLOOR_DOOR_NE = 0x0001;
    constexpr uint16_t FLOOR_DOOR_NW = 0x0004;
    constexpr uint16_t FLOOR_PIT = 0x0007;
    const RoomMusic MUSIC{{0x25}, 0x1D};

    PhysicsRules MakePhysics()
    {
        // The US release's (its entities/physics.yaml), as a fixture of this test
        PhysicsRules physics;
        physics.player_size = 8;
        physics.player_height = 31;
        physics.fall_steps = {1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
        physics.flat_top_sprite = 28;
        physics.non_hostile_test_blocks_permanent = true;
        physics.overlapping_player_moves = PhysicsRules::OverlappingMoves::TEST_NON_HOSTILE;
        physics.arrival = {8, 0x10, 1, 7};
        return physics;
    }

    std::shared_ptr<GameState> MakeState()
    {
        GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100};
        auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules),
                                                 [](uint16_t) -> uint8_t { return 0; });
        state->health = state->max_health = 0x3FF;
        return state;
    }

    // A flat room of 9x9 cells at level 0 (map cells 12-20)
    RoomGraphics MakeRoom(uint16_t index)
    {
        RoomGraphics room;
        room.info.index = room.info.original = index;
        room.info.name = "Room" + std::to_string(index);
        room.info.music = 0x25;
        room.map.heightmap_width = room.map.heightmap_height = 9;
        room.map.heightmap.assign(81, 0);
        return room;
    }

    void SetCell(RoomGraphics& room, int x, int y, uint16_t word)
    {
        room.map.heightmap[static_cast<std::size_t>(y - 12) * 9 + (x - 12)] = word;
    }

    // ROOM, with a doorway (NE: in the wall along -y, at (16, 13); NW: along -x, at (13, 16)) to
    // DESTINATION's (16, 18), or with none (with_warp false: the game loads ROOM again)
    RoomGraphics MakeDoorRoom(bool north_east, bool with_warp = true)
    {
        RoomGraphics room = MakeRoom(ROOM);
        const int x = north_east ? 16 : 13, y = north_east ? 13 : 16;
        SetCell(room, x, y, north_east ? FLOOR_DOOR_NE : FLOOR_DOOR_NW);
        if (with_warp)
        {
            RoomWarp warp;
            warp.x = x;
            warp.y = y;
            warp.target = DESTINATION;
            warp.target_x = 16;
            warp.target_y = 18;
            room.warps.push_back(warp);
        }
        return room;
    }

    int CentreX(const RoomSession& session) { return session.GetPlayer().GetPosition().x * 16 + session.GetPlayer().GetPosition().sub_x; }
    int CentreY(const RoomSession& session) { return session.GetPlayer().GetPosition().y * 16 + session.GetPlayer().GetPosition().sub_y; }

    // Walk from (16, 16) into the doorway and through the room change, then hold after on: the
    // centre's moves each frame from the first the game runs in the room arrived in
    std::vector<std::pair<int, int>> WalkThrough(bool north_east, const Joypad& after,
                                                 const InputPlaybackRules& playback = MakeInputPlayback())
    {
        RoomSession session([](uint16_t index) { return MakeRoom(index); }, MakePhysics(), playback, MUSIC);
        session.Enter(MakeDoorRoom(north_east), EntityPosition{16, 16, 8, 8, 0, north_east ? Facing::NORTH_EAST : Facing::NORTH_WEST});
        Joypad walk;
        walk.up = true;
        (north_east ? walk.right : walk.left) = true;
        for (int i = 0; i < 60 && !session.IsChangingRoom(); ++i)
        {
            session.OnTick(walk);
        }
        CHECK(session.IsChangingRoom());
        for (int i = 0; i < 200 && session.IsChangingRoom(); ++i)
        {
            session.OnTick(after);
        }
        CHECK(!session.IsChangingRoom());
        CHECK_EQ(session.GetRoomIndex(), DESTINATION);
        std::vector<std::pair<int, int>> moves;
        int x = CentreX(session), y = CentreY(session);
        for (int i = 0; i < 24; ++i)
        {
            session.OnTick(after);
            moves.emplace_back(CentreX(session) - x, CentreY(session) - y);
            x = CentreX(session);
            y = CentreY(session);
        }
        return moves;
    }

    void TestWalkThrough()
    {
        // HandleFloorDoorNE starts InputPlayback's sequence 2 (floortypes.asm:73-76: up-right, $11
        // frames) and warps at once (_doorEnter, DoorWarp): GameLoop goes on in the new room
        // (gameloop.asm:24-26), where ProcessControlScript holds up-right for 16 frames, then the
        // frame that reads the $80 takes the joypad's (:77-79, :91-96). Up alone, after the door's
        // turn (_doorEnter's STATUS_FLIP_DIR, :130), goes north-west from facing north-east
        // (HandleUpButton's _upFlip, playermovement.asm:162-172), and the first live step clears
        // the turn (HandleUpLeft, :218 alike): on north-west.
        Joypad up;
        up.up = true;
        auto moves = WalkThrough(true, up);
        int held = 0;
        while (held < static_cast<int>(moves.size()) && moves[held] == std::pair<int, int>{0, -2})
        {
            ++held;
        }
        CHECK_EQ(held, 16);
        for (int i = 16; i < 24; ++i)
        {
            CHECK(moves[i] == (std::pair<int, int>{-2, 0}));
        }
        // HandleFloorDoorNW: sequence 1 (:123-125: up-left, $11), the same 16 frames; then up, with
        // the turn, from facing north-west, goes north-east (_upFlip)
        moves = WalkThrough(false, up);
        held = 0;
        while (held < static_cast<int>(moves.size()) && moves[held] == std::pair<int, int>{-2, 0})
        {
            ++held;
        }
        CHECK_EQ(held, 16);
        for (int i = 16; i < 24; ++i)
        {
            CHECK(moves[i] == (std::pair<int, int>{0, -2}));
        }
    }

    // The doors walk the player with the table's sequences, as its uses name them, every step of
    // them: a table whose uses.doors.ne is two steps (up-right for 5, then down-right for 4) plays
    // both in the room arrived in (5 frames, then 3, then the pad's); one whose uses.doors.se is a
    // shorter walk out (down-right for 6, against sequence 0's $12) ends before the FLOOR_DOOR cell
    // two cells on, which then sends no one on (the live player walks over it)
    void TestDataDrivenWalks()
    {
        InputPlaybackRules playback = MakeInputPlayback();
        const std::size_t added = playback.sequences.size();
        playback.sequences.push_back({"", {{0x09, 5}, {0x0A, 4}}});
        playback.sequences.push_back({"", {{0x0A, 6}}});
        playback.doors.ne = added;
        const auto moves = WalkThrough(true, Joypad{}, playback);
        std::vector<std::pair<int, int>> expected(5, {0, -2});
        expected.insert(expected.end(), 3, {2, 0});
        expected.resize(moves.size(), {0, 0});
        CHECK(moves == expected);
        // Out through a south-east door: (16, 16) its cell, (18, 16) FLOOR_DOOR, its warp to
        // DESTINATION; down-right held throughout
        for (const bool shorter : {false, true})
        {
            InputPlaybackRules rules = playback;
            if (shorter)
            {
                rules.doors.se = added + 1;
            }
            RoomSession session([](uint16_t index) { return MakeRoom(index); }, MakePhysics(), rules, MUSIC);
            RoomGraphics room = MakeRoom(ROOM);
            SetCell(room, 16, 16, 0x0002);
            SetCell(room, 18, 16, 0x0006);
            RoomWarp warp;
            warp.x = 18;
            warp.y = 16;
            warp.target = DESTINATION;
            warp.target_x = 16;
            warp.target_y = 16;
            room.warps.push_back(warp);
            session.Enter(room, EntityPosition{16, 16, 8, 8, 0, Facing::SOUTH_EAST});
            Joypad out;
            out.down = out.right = true;
            int frames = 0;
            while (frames < 40 && !session.IsChangingRoom())
            {
                session.OnTick(out);
                ++frames;
            }
            CHECK_MSG(session.IsChangingRoom() != shorter, shorter ? "a shorter walk out still warped" : "the walk out didn't warp");
            if (!shorter)
            {
                // A live step to SubX 10, three in the gate (each restarting $12, played to $11),
                // 8 across (17, 16), then FLOOR_DOOR's BeginTicks see $09 down to the timer byte 2:
                // 1 + 3 + 8 + 8 frames
                CHECK_EQ(frames, 20);
            }
        }
    }

    // The room each step loads, the session's room once the change is over, the change as the
    // session published it, and the state's original room after it
    struct Loaded
    {
        std::vector<uint16_t> loads;
        uint16_t room = 0;
        std::optional<FloorEvent> change;
        std::optional<uint16_t> original_room;
        std::shared_ptr<GameState> state;
    };

    // Walk through the NE doorway of rooms[ROOM] (or fall into the pit at (16, 16), fall_destination
    // DESTINATION) with these flags set once it has loaded (none: no game state), RoomTransitionLookup
    // table. The state's original room starts as KEPT.
    constexpr uint16_t KEPT = 0x77;
    Loaded Change(std::map<uint16_t, RoomGraphics> rooms, std::optional<std::vector<uint16_t>> flags, bool pit = false,
                  const RoomTransitions& table = {})
    {
        Loaded out;
        std::shared_ptr<GameState> state;
        if (flags)
        {
            state = MakeState();
            state->original_room = KEPT;
        }
        RoomSession session([&](uint16_t index) {
            out.loads.push_back(index);
            const auto found = rooms.find(index);
            return found != rooms.end() ? found->second : MakeRoom(index);
        }, MakePhysics(), MakeInputPlayback(), MUSIC, {}, state, table);
        RoomGraphics start = rooms.count(ROOM) ? rooms[ROOM] : MakeDoorRoom(true);
        if (pit)
        {
            SetCell(start, 16, 16, FLOOR_PIT);
            start.info.fall_destination = DESTINATION;
        }
        session.Enter(start, EntityPosition{16, 16, 8, 8, 0, Facing::NORTH_EAST});
        // (Set once the room has loaded, which clears the scratch byte's)
        for (uint16_t flag : flags.value_or(std::vector<uint16_t>{}))
        {
            state->flags.Set(flag);
        }
        Joypad walk;
        walk.up = walk.right = !pit;
        for (int i = 0; i < 60 && !session.IsChangingRoom(); ++i)
        {
            session.OnTick(walk);
        }
        CHECK(session.IsChangingRoom());
        out.change = session.GetEvents().room_change;
        for (int i = 0; i < 200 && session.IsChangingRoom(); ++i)
        {
            session.OnTick({});
        }
        CHECK(!session.GetEvents().error);
        out.room = session.GetRoomIndex();
        if (state)
        {
            out.original_room = state->original_room;
        }
        out.state = state;
        return out;
    }

    void TestStoryVariant()
    {
        // RoomTransitionLookup: DESTINATION becomes VARIANT on FLAG, then VARIANT becomes VARIANT2 on
        // FLAG2 (an entry after the first: it chains)
        const RoomTransition to_variant{DESTINATION, VARIANT, FLAG};
        const RoomTransition to_variant2{VARIANT, VARIANT2, FLAG2};
        const RoomTransitions table{to_variant, to_variant2};
        // No state: every flag clear (and so with one); the flag's variant; the chain. Only the room
        // the change goes to loads.
        Loaded loaded = Change({}, std::nullopt, false, table);
        CHECK(loaded.loads == std::vector<uint16_t>{DESTINATION});
        CHECK_EQ(loaded.room, DESTINATION);
        CHECK(loaded.change && loaded.change->room == DESTINATION && loaded.change->original == DESTINATION);
        loaded = Change({}, std::vector<uint16_t>{}, false, table);
        CHECK_EQ(loaded.room, DESTINATION);
        // g_OriginalRoom is written whether or not a variant replaced the room (roomwarps.asm:231)
        CHECK(loaded.original_room == DESTINATION);
        CHECK_EQ(Change({}, std::vector<uint16_t>{FLAG2}, false, table).room, DESTINATION);
        loaded = Change({}, std::vector<uint16_t>{FLAG}, false, table);
        CHECK_EQ(loaded.room, VARIANT);
        CHECK(loaded.loads == (std::vector<uint16_t>{VARIANT}));
        CHECK(loaded.change && loaded.change->room == VARIANT && loaded.change->original == DESTINATION);
        CHECK(loaded.original_room == DESTINATION);
        CHECK_EQ(Change({}, std::vector<uint16_t>{FLAG, FLAG2}, false, table).room, VARIANT2);
        // No table: no variant
        CHECK_EQ(Change({}, std::vector<uint16_t>{FLAG, FLAG2}).room, DESTINATION);
        // The pit's room goes through it too (HandleFloorPit, floortypes.asm:295-297)
        loaded = Change({}, std::vector<uint16_t>{FLAG}, true, table);
        CHECK_EQ(loaded.room, VARIANT);
        CHECK(loaded.change && loaded.change->kind == FloorEvent::Kind::FALL && loaded.change->original == DESTINATION);
        CHECK(loaded.original_room == DESTINATION);
        // With VARIANT's entry before DESTINATION's in the table, the scan has passed it when d0
        // becomes VARIANT: no chain
        CHECK_EQ(Change({}, std::vector<uint16_t>{FLAG, FLAG2}, false, {to_variant2, to_variant}).room, VARIANT);
        // A pair that goes back (DESTINATION to VARIANT, then VARIANT to DESTINATION later on): the
        // second entry undoes the first, and nothing after it is for DESTINATION
        const RoomTransition back{VARIANT, DESTINATION, FLAG2};
        CHECK_EQ(Change({}, std::vector<uint16_t>{FLAG, FLAG2}, false, {to_variant, back}).room, DESTINATION);
        CHECK_EQ(Change({}, std::vector<uint16_t>{FLAG}, false, {to_variant, back}).room, VARIANT);
        // A doorway with no warp loads the same room again, which LookupWarpDestination leaves
        // alone (roomwarps.asm:218-238: g_CurrentRoom and g_OriginalRoom are written only on a
        // match), even where the table has a variant of it
        std::map<uint16_t, RoomGraphics> same{{ROOM, MakeDoorRoom(true, false)}};
        loaded = Change(same, std::vector<uint16_t>{FLAG}, false, {{ROOM, VARIANT, FLAG}});
        CHECK(loaded.loads == std::vector<uint16_t>{ROOM});
        CHECK_EQ(loaded.room, ROOM);
        CHECK(loaded.change && !loaded.change->original);
        CHECK(loaded.original_room == KEPT);
        // A flag of the scratch byte (byte 1, which LoadRoom_0 clears as the room loads,
        // mapload.asm:161) is read before it's cleared: the variant is chosen first
        constexpr uint16_t SCRATCH = 0x0A;
        loaded = Change({}, std::vector<uint16_t>{SCRATCH}, false, {{DESTINATION, VARIANT, SCRATCH}});
        CHECK_EQ(loaded.room, VARIANT);
        CHECK(!loaded.state->flags.IsSet(SCRATCH));
    }

    // Up out of ROOM into its climb_destination, DESTINATION, with these flags set once it has
    // loaded: up a ladder past the room's top (CLIMB), or carried there standing on a crate
    // (ELEVATOR: the cell's floor is the platform's, $0F, and the crate's top is above the room's)
    constexpr uint8_t CRATE_TYPE = 1;
    constexpr uint8_t CRATE_SPRITE = 1;
    constexpr uint16_t FLOOR_LADDER_NE = 0x000C;
    constexpr uint16_t FLOOR_ELEVATOR = 0x000F;

    // One entity type, a crate that stands, drawn with a one-frame sprite a level high
    RoomEntities::Data MakeEntityData()
    {
        auto types = std::make_shared<EntityTypes>();
        (*types)[CRATE_TYPE] = EntityType{"Crate", CRATE_SPRITE, {}, {}, 0, {}, {}};
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->first_item_type = 0xC0;
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = 16;
        sheet->origin_x = sheet->origin_y = 8;
        sheet->frames = {std::vector<uint8_t>(256, 1)};
        sheet->animations.assign(8, {0});
        BehaviourProgram::Commands commands;
        commands[0] = BehaviourProgram::Command{"Pause", 2, 0};
        RoomEntities::Data data;
        data.behaviours = std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram({2}, {0, 0}, commands), {}, {}});
        data.types = types;
        data.rules = rules;
        data.sheets = [sheet](uint8_t id) { return id == CRATE_SPRITE ? sheet : nullptr; };
        return data;
    }

    Loaded GoUp(FloorEvent::Kind kind, const std::vector<uint16_t>& flags, const RoomTransitions& table)
    {
        Loaded out;
        auto state = MakeState();
        state->original_room = KEPT;
        RoomSession session([&](uint16_t index) {
            out.loads.push_back(index);
            return MakeRoom(index);
        }, MakePhysics(), MakeInputPlayback(), MUSIC, MakeEntityData(), state, table);
        RoomGraphics start = MakeRoom(ROOM);
        start.info.max_level = 0;
        start.info.climb_destination = DESTINATION;
        EntityPosition player{16, 16, 8, 8, 0, Facing::NORTH_EAST};
        if (kind == FloorEvent::Kind::CLIMB)
        {
            SetCell(start, 16, 16, FLOOR_LADDER_NE);
            player.z = 8;
        }
        else
        {
            SetCell(start, 16, 16, FLOOR_ELEVATOR);
            RoomEntity crate;
            crate.type = CRATE_TYPE;
            crate.position = EntityPosition{16, 16, 8, 8, 0};
            start.entities.push_back(crate);
        }
        session.Enter(start, player);
        for (uint16_t flag : flags)
        {
            state->flags.Set(flag);
        }
        for (int i = 0; i < 60 && !session.IsChangingRoom(); ++i)
        {
            session.OnTick({});
        }
        CHECK(session.IsChangingRoom());
        out.change = session.GetEvents().room_change;
        CHECK(out.change && out.change->kind == kind);
        for (int i = 0; i < 200 && session.IsChangingRoom(); ++i)
        {
            session.OnTick({});
        }
        CHECK(!session.GetEvents().error);
        out.room = session.GetRoomIndex();
        out.original_room = state->original_room;
        out.state = state;
        return out;
    }

    void TestStoryVariantUp()
    {
        // HandleFloorLadder (floortypes.asm:341-343) and HandleFloorElevator (:320-322) write the
        // climb destination to g_OriginalRoom, then CheckForRoomTransition's room to g_CurrentRoom,
        // as the pit does
        const RoomTransitions table{{DESTINATION, VARIANT, FLAG}};
        for (const auto kind : {FloorEvent::Kind::CLIMB, FloorEvent::Kind::ELEVATOR})
        {
            Loaded loaded = GoUp(kind, {}, table);
            CHECK_EQ(loaded.room, DESTINATION);
            CHECK(loaded.loads == std::vector<uint16_t>{DESTINATION});
            CHECK(loaded.change && loaded.change->room == DESTINATION && loaded.change->original == DESTINATION);
            CHECK(loaded.original_room == DESTINATION);
            loaded = GoUp(kind, {FLAG}, table);
            CHECK_EQ(loaded.room, VARIANT);
            CHECK(loaded.loads == std::vector<uint16_t>{VARIANT});
            CHECK(loaded.change && loaded.change->room == VARIANT && loaded.change->original == DESTINATION);
            CHECK(loaded.original_room == DESTINATION);
        }
    }

    // As the room loads, InitSpritePositions (loadroomsprites.asm:569-586) checks each sprite where
    // it stands: the first sprite in its way, in slot order, that spawned drawn with the spawn rules'
    // overlap_parking_sprite (the game's ghost: cmpi.b #SpriteB_Ghost,InitSpriteGraphic(a1), a1 the
    // one in the way) has the sprite being placed moved off screen (MoveSpriteOffscreen(a5)). The
    // room's entities, each a type and the x of its cell (y 18, z 0): which are parked.
    constexpr uint8_t GHOST_TYPE = 2;
    constexpr uint8_t GHOST_SPRITE = 2;
    std::vector<bool> Parked(const std::vector<std::pair<uint8_t, int>>& placed)
    {
        RoomEntities::Data data = MakeEntityData();
        auto types = std::make_shared<EntityTypes>(*data.types);
        (*types)[GHOST_TYPE] = EntityType{"Ghost", GHOST_SPRITE, {}, {}, 0, {}, {}};
        data.types = types;
        auto rules = std::make_shared<EntitySpawnRules>(*data.rules);
        rules->overlap_parking_sprite = GHOST_SPRITE;
        data.rules = rules;
        const auto crate = data.sheets(CRATE_SPRITE);
        data.sheets = [crate](uint8_t id) { return id == CRATE_SPRITE || id == GHOST_SPRITE ? crate : nullptr; };
        RoomSession session([](uint16_t index) { return MakeRoom(index); }, MakePhysics(), MakeInputPlayback(), MUSIC, data);
        RoomGraphics room = MakeRoom(ROOM);
        for (const auto& [type, x] : placed)
        {
            RoomEntity entity;
            entity.type = type;
            entity.position = EntityPosition{x, 18, 8, 8, 0};
            room.entities.push_back(entity);
        }
        session.Enter(room, EntityPosition{16, 13, 8, 8, 0, Facing::NORTH_EAST});
        std::vector<bool> parked;
        for (std::size_t i = 1; i < session.GetBodies().size(); ++i)
        {
            parked.push_back(session.GetBodies()[i].parked == SpriteBody::Parked::XY);
        }
        return parked;
    }

    void TestOverlapParking()
    {
        using P = std::vector<bool>;
        // A ghost, then a crate on it: the crate is parked; then a ghost on that ghost: parked too
        CHECK(Parked({{GHOST_TYPE, 16}, {CRATE_TYPE, 16}}) == (P{false, true}));
        CHECK(Parked({{GHOST_TYPE, 16}, {GHOST_TYPE, 16}}) == (P{false, true}));
        // A crate, then a ghost on it: what's in the way isn't a ghost, so nothing is
        CHECK(Parked({{CRATE_TYPE, 16}, {GHOST_TYPE, 16}}) == (P{false, false}));
        CHECK(Parked({{CRATE_TYPE, 16}, {CRATE_TYPE, 16}}) == (P{false, false}));
        // The first in the way decides (the crate before the ghost), and a parked sprite is in no
        // one's way: the third ghost meets the crate, the fourth the first ghost
        CHECK(Parked({{CRATE_TYPE, 16}, {GHOST_TYPE, 16}, {GHOST_TYPE, 16}}) == (P{false, false, false}));
        CHECK(Parked({{GHOST_TYPE, 16}, {CRATE_TYPE, 16}, {GHOST_TYPE, 16}}) == (P{false, true, true}));
        // Apart, nothing
        CHECK(Parked({{GHOST_TYPE, 13}, {GHOST_TYPE, 16}, {CRATE_TYPE, 19}}) == (P{false, false, false}));
    }

    // The menu's close reloads the room's map as it is (_cmReload, inventorymenu.asm:148-157:
    // LoadRoom, with no CheckForRoomTransition), even with a flag set in the menu that a room change
    // would take to a variant (Gola's Eye's, itempostuse.asm:74-77)
    void TestMenuReload()
    {
        auto state = MakeState();
        state->original_room = KEPT;
        RoomSession session([](uint16_t index) { return MakeRoom(index); }, MakePhysics(), MakeInputPlayback(), MUSIC, {}, state,
                            {{ROOM, VARIANT, FLAG}});
        session.Enter(MakeDoorRoom(true), EntityPosition{16, 16, 8, 8, 0, Facing::NORTH_EAST});
        Joypad start;
        start.start = true;
        for (int i = 0; i < 60 && !session.InMenu(); ++i)
        {
            session.OnTick(start);
        }
        CHECK(session.InMenu());
        state->flags.Set(FLAG);
        session.CloseMenu();
        for (int i = 0; i < 60 && session.IsBusy(); ++i)
        {
            session.OnTick({});
        }
        CHECK(!session.IsBusy());
        CHECK_EQ(session.GetRoomIndex(), ROOM);
        CHECK_EQ(state->original_room, KEPT);
    }

    // The debug keys' browse (Page Up and Down: the game's room-stepping cheat only adds 1 to
    // g_CurrentRoom and runs LoadRoom_0, debugcheats.asm:56-78) and reload leave the original room as
    // it was, even for a room the table has a variant of: they load the room as it is (EnterMode::DEBUG,
    // DEBUG_RELOAD), as main's ChangeRoom does
    void TestDebugBrowseKeepsOriginal()
    {
        for (const RoomSession::EnterMode mode : {RoomSession::EnterMode::DEBUG, RoomSession::EnterMode::DEBUG_RELOAD})
        {
            auto state = MakeState();
            state->original_room = KEPT;
            state->flags.Set(FLAG);
            RoomSession session([](uint16_t index) { return MakeRoom(index); }, MakePhysics(), MakeInputPlayback(), MUSIC, {}, state,
                                {{ROOM, VARIANT, FLAG}});
            session.Enter(MakeDoorRoom(true), EntityPosition{16, 16, 8, 8, 0, Facing::NORTH_EAST}, mode);
            CHECK_EQ(session.GetRoomIndex(), ROOM);
            CHECK_EQ(state->original_room, KEPT);
        }
    }
}

namespace
{
    // How high the player arrives (SetPlayerArrivalZ, mapload.asm:194-243) is the physics' arrival
    // rules', the US release's and others: in ROOM (its top level 5, z 80), entered at (16, 16),
    // whose cell is at level 2 (z 32). Down a pit: the drop under the top, falling at the rules'
    // rate (subi.b #drop; move.w #rate,d2). Up a ladder: the lift above the floor under them
    // (addq.b #lift), not falling. Carried up from z 90 in a room as high (10 over its top): the
    // cell's floor, the 10, and the lift (addi.b #lift), the fall rate kept.
    void TestArrivalRules()
    {
        RoomGraphics room = MakeRoom(ROOM);
        room.info.max_level = 5;
        SetCell(room, 16, 16, 0x0200);
        for (const PhysicsRules::Arrival& arrival : {PhysicsRules::Arrival{8, 0x10, 1, 7}, PhysicsRules::Arrival{24, 3, 5, 2}})
        {
            PhysicsRules physics = MakePhysics();
            physics.arrival = arrival;
            const std::string what = "drop " + std::to_string(arrival.pit_drop) + ": ";
            const auto arrive = [&](FloorEvent::Kind kind, int z)
            {
                RoomSession session([](uint16_t index) { return MakeRoom(index); }, physics, MakeInputPlayback(), MUSIC);
                FloorEvent event;
                event.kind = kind;
                event.room = ROOM;
                session.Enter(room, EntityPosition{16, 16, 8, 8, z, Facing::NORTH_EAST}, event);
                return std::pair{static_cast<int>(session.GetPlayer().GetPosition().z), static_cast<int>(session.GetPlayer().GetState().fall_rate)};
            };
            CHECK_MSG(arrive(FloorEvent::Kind::FALL, 0) == (std::pair{80 - arrival.pit_drop, static_cast<int>(arrival.pit_fall_rate)}), what + "down a pit");
            CHECK_MSG(arrive(FloorEvent::Kind::CLIMB, 0) == (std::pair{32 + arrival.climb_lift, 0}), what + "up a ladder");
            CHECK_MSG(arrive(FloorEvent::Kind::ELEVATOR, 90).first == 32 + 10 + arrival.elevator_lift, what + "carried up");
        }
    }
}

int main()
{
    TestArrivalRules();
    TestWalkThrough();
    TestDataDrivenWalks();
    TestStoryVariant();
    TestStoryVariantUp();
    TestOverlapParking();
    TestMenuReload();
    TestDebugBrowseKeepsOriginal();
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
