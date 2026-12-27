// unrun_floors_test: the floors whose handler the game's ProcessFloorType runs (FloorTypeDispatch,
// floortypes.asm:11-59) and the engine's Player::BeginTick doesn't yet - ice - are logged by
// RoomSession as the player stands in such a cell, once per floor type in a session, rather than
// doing nothing unsaid. The damage floors (spikes, swamp, lava: HandleFloorSpikes, HandleFloorSwamp,
// HandleLava, floortypes.asm:372-392) it runs as physics.yaml has them: standing on the floor itself
// with no hurt timer running, unless the boots worn block it, a contact hit of the floor's strength
// at :24, which stays the state's until :42 takes it (a menu opened that frame stops it at :27, the
// hit kept). And the two others it runs, as the
// physics rules say: the Nole staircase (HandleNoleStaircase, floortypes.asm:400-454) moves the
// player at once, facing its way at its sub-position; the goddess statue (HandleGoddessStatue,
// :504-530) stops the game for its effect and a frame of the room's colours, then heals and plays
// its sound, once a visit, standing on it, below full health. On hand-made rooms: needs no ROM or
// archive.
#include "Check.h"
#include "PlaybackFixture.h"

#include "Player.h"
#include "RoomSession.h"
#include "state/GameState.h"

#include <cstdio>
#include <initializer_list>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
    constexpr uint16_t ROOM = 1;
    constexpr uint16_t OTHER_ROOM = 2;
    const RoomMusic MUSIC{{0x25}, 0x1D};

    // floors.inc's types FloorTypeDispatch sends to a handler of their own: the damage floors, ice
    // (which BeginTick doesn't run), the staircase and the statue
    constexpr uint8_t FLOOR_SPIKES = 0x10;
    constexpr uint8_t FLOOR_SWAMP = 0x19;
    constexpr uint8_t FLOOR_NOLE_STAIRCASE = 0x28;
    constexpr uint8_t FLOOR_LAVA = 0x29;
    constexpr uint8_t FLOOR_ICE_NE = 0x2A;
    constexpr uint8_t FLOOR_ICE_NW = 0x2D;
    constexpr uint8_t FLOOR_GODDESS_STATUE = 0x2E;
    // and some the game does nothing on (_floorDone): normal, the shop counter, a sign
    constexpr uint8_t FLOOR_NORMAL = 0x00;
    constexpr uint8_t FLOOR_COUNTER = 0x0E;
    constexpr uint8_t FLOOR_SIGN_NW1 = 0x11;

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
        physics.staircase_up = {8, 0x11, 0x1C, 0x70, 9, 0x90};
        physics.staircase_down = {6, 0x11, 0x1C, 0x70, 2, 0x20};
        physics.statue_effect = static_cast<uint8_t>(VisualEffect::Id::WHITE);
        physics.statue_health = 0xFFFF;
        physics.statue_sound = 0x5A;
        physics.spikes_damage = {FLOOR_SPIKES, 0x100, 6};
        physics.swamp_damage = {FLOOR_SWAMP, 0x100, 0};
        physics.lava_damage = {FLOOR_LAVA, 0x500, 5};
        return physics;
    }

    // A flat room of 9x9 cells at level 0 (map cells 12-20), the cell (16, 16) of the given type
    RoomGraphics MakeRoom(uint16_t index, uint8_t floor_type)
    {
        RoomGraphics room;
        room.info.index = room.info.original = index;
        room.info.name = "Room" + std::to_string(index);
        room.info.music = 0x25;
        room.map.heightmap_width = room.map.heightmap_height = 9;
        room.map.heightmap.assign(81, 0);
        room.map.heightmap[static_cast<std::size_t>(16 - 12) * 9 + (16 - 12)] = floor_type;
        return room;
    }

    const EntityPosition ON_CELL{16, 16, 8, 8, 0, Facing::NORTH_EAST};

    struct Logged
    {
        std::shared_ptr<std::vector<std::string>> messages = std::make_shared<std::vector<std::string>>();
        RoomEntities::Data Data() const
        {
            RoomEntities::Data data;
            data.log = [messages = messages](const std::string& message) { messages->push_back(message); };
            return data;
        }
    };

    bool Contains(const std::string& text, const std::string& part)
    {
        return text.find(part) != std::string::npos;
    }

    bool HandlerSays(uint8_t type, const std::string& part)
    {
        const char* handler = Player::GetUnrunFloorHandler(type);
        return handler && Contains(handler, part);
    }

    void TestHandlers()
    {
        // Exactly the types FloorTypeDispatch gives a handler of their own, past those BeginTick runs
        // (the doors, stairs, pit, warp pad, exits, ladders, elevator, spikes, swamp, locked doors,
        // the Nole staircase, lava and the goddess statue): ice
        for (int type = 0; type < 64; ++type)
        {
            const bool unrun = type >= FLOOR_ICE_NE && type <= FLOOR_ICE_NW;
            const char* handler = Player::GetUnrunFloorHandler(static_cast<uint8_t>(type));
            CHECK_MSG((handler != nullptr) == unrun, "floor type " + std::to_string(type));
        }
        CHECK(HandlerSays(FLOOR_ICE_NE, "HandleIce"));
        CHECK(HandlerSays(FLOOR_ICE_NW, "HandleIce"));
    }

    void TestIceLoggedOnce()
    {
        // Standing on an ice floor: said as the first frame runs ProcessFloorType, and not again
        Logged logged;
        RoomSession session([](uint16_t index) { return MakeRoom(index, FLOOR_NORMAL); }, MakePhysics(), MakeInputPlayback(), MUSIC,
                            logged.Data());
        session.Enter(MakeRoom(ROOM, FLOOR_ICE_NE), ON_CELL);
        CHECK(logged.messages->empty());
        session.OnTick({});
        CHECK_EQ(logged.messages->size(), std::size_t{1});
        if (!logged.messages->empty())
        {
            const std::string& message = logged.messages->front();
            CHECK_MSG(Contains(message, "Room1:"), message);
            CHECK_MSG(Contains(message, "floor type $2A"), message);
            CHECK_MSG(Contains(message, "HandleIce"), message);
            CHECK_MSG(Contains(message, "doesn't run it yet"), message);
        }
        for (int i = 0; i < 30; ++i)
        {
            session.OnTick({});
        }
        CHECK_EQ(logged.messages->size(), std::size_t{1});
        // Nor in another room of the session with the same floor; a floor type not seen yet is said
        session.Enter(MakeRoom(OTHER_ROOM, FLOOR_ICE_NE), ON_CELL);
        session.OnTick({});
        CHECK_EQ(logged.messages->size(), std::size_t{1});
        session.Enter(MakeRoom(OTHER_ROOM, FLOOR_ICE_NW), ON_CELL);
        session.OnTick({});
        session.OnTick({});
        CHECK_EQ(logged.messages->size(), std::size_t{2});
        if (logged.messages->size() == 2)
        {
            CHECK_MSG(Contains(logged.messages->back(), "Room2: the player is on floor type $2D"), logged.messages->back());
        }
    }

    void TestEachUnrunFloor()
    {
        // Each in a session of its own: one message, naming the type and its handler
        const uint8_t types[] = {FLOOR_ICE_NE, 0x2B, 0x2C, FLOOR_ICE_NW};
        for (const uint8_t type : types)
        {
            Logged logged;
            RoomSession session([](uint16_t index) { return MakeRoom(index, FLOOR_NORMAL); }, MakePhysics(), MakeInputPlayback(), MUSIC,
                                logged.Data());
            session.Enter(MakeRoom(ROOM, type), ON_CELL);
            session.OnTick({});
            char hex[8];
            std::snprintf(hex, sizeof hex, "$%02X", type);
            CHECK_MSG(logged.messages->size() == 1, std::string("floor type ") + hex);
            if (logged.messages->size() == 1)
            {
                CHECK_MSG(Contains(logged.messages->front(), std::string("floor type ") + hex), logged.messages->front());
                const char* handler = Player::GetUnrunFloorHandler(type);
                CHECK_MSG(handler && Contains(logged.messages->front(), handler), logged.messages->front());
            }
        }
    }

    void TestFloorsTheGameDoesNothingOn()
    {
        // Normal floor, a shop counter, a sign: the game's _floorDone, nothing to say; nor the floors
        // the engine runs the game's handler for
        for (const uint8_t type : {FLOOR_NORMAL, FLOOR_COUNTER, FLOOR_SIGN_NW1, FLOOR_NOLE_STAIRCASE, FLOOR_GODDESS_STATUE, FLOOR_SPIKES,
                                   FLOOR_SWAMP, FLOOR_LAVA})
        {
            Logged logged;
            RoomSession session([](uint16_t index) { return MakeRoom(index, FLOOR_NORMAL); }, MakePhysics(), MakeInputPlayback(), MUSIC,
                                logged.Data());
            session.Enter(MakeRoom(ROOM, type), ON_CELL);
            for (int i = 0; i < 10; ++i)
            {
                session.OnTick({});
            }
            CHECK_MSG(logged.messages->empty(), "floor type " + std::to_string(type));
        }
        // And without a log, an ice floor is just stood on
        RoomSession session([](uint16_t index) { return MakeRoom(index, FLOOR_NORMAL); }, MakePhysics(), MakeInputPlayback(), MUSIC);
        session.Enter(MakeRoom(ROOM, FLOOR_ICE_NE), ON_CELL);
        session.OnTick({});
        CHECK_EQ(session.GetPlayer().GetFloorType(), FLOOR_ICE_NE);
    }

    // A flat room as MakeRoom's, with the given cells' heightmap words
    RoomGraphics MakeRoomWith(std::initializer_list<std::tuple<int, int, uint16_t>> cells)
    {
        RoomGraphics room = MakeRoom(ROOM, FLOOR_NORMAL);
        for (const auto& [x, y, word] : cells)
        {
            room.map.heightmap[static_cast<std::size_t>(y - 12) * 9 + (x - 12)] = word;
        }
        return room;
    }

    std::shared_ptr<GameState> MakeState(uint16_t health, uint16_t max_health)
    {
        GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100};
        auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules),
                                                 [](uint16_t) -> uint8_t { return 0; });
        state->health = health;
        state->max_health = max_health;
        return state;
    }

    void TestStaircase()
    {
        // Moves of the rules' own (not the game's): up, facing south-west at sub-position 8, x +3,
        // y -2, z +16, onto level 1 with floor 16; down, facing north-east at 6 (or 7: the low bit
        // isn't looked at), back. The cell's type byte is kept: standing still there, facing the
        // same way, it goes again (as the game does)
        PhysicsRules physics = MakePhysics();
        physics.staircase_up = {8, 3, 2, 16, 1, 16};
        physics.staircase_down = {6, 3, 2, 16, 0, 0};
        const RoomGraphics room = MakeRoomWith({{16, 16, FLOOR_NOLE_STAIRCASE}, {19, 14, 0x0100 | FLOOR_NOLE_STAIRCASE}});
        {
            RoomSession session([](uint16_t index) { return MakeRoom(index, FLOOR_NORMAL); }, physics, MakeInputPlayback(), MUSIC);
            session.Enter(room, EntityPosition{16, 16, 8, 9, 0, Facing::SOUTH_WEST});
            const uint16_t head = session.GetPlayer().GetState().head;
            session.OnTick({});
            const EntityPosition& p = session.GetPlayer().GetPosition();
            CHECK_EQ(p.x, 19);
            CHECK_EQ(p.y, 14);
            CHECK_EQ(p.sub_y, 9);
            CHECK_EQ(p.z, 16);
            CHECK_EQ(session.GetPlayer().GetState().head, head + 16);
            CHECK_EQ(session.GetPlayer().GetState().floor, 16);
            CHECK_EQ(session.GetPlayer().GetState().ground, 0x0100 | FLOOR_NOLE_STAIRCASE);
        }
        {
            // Down from there, at sub-position 7
            RoomSession session([](uint16_t index) { return MakeRoom(index, FLOOR_NORMAL); }, physics, MakeInputPlayback(), MUSIC);
            session.Enter(room, EntityPosition{19, 14, 8, 7, 16, Facing::NORTH_EAST});
            session.OnTick({});
            const EntityPosition& p = session.GetPlayer().GetPosition();
            CHECK_EQ(p.x, 16);
            CHECK_EQ(p.y, 16);
            CHECK_EQ(p.z, 0);
            CHECK_EQ(session.GetPlayer().GetState().floor, 0);
            CHECK_EQ(session.GetPlayer().GetState().ground, FLOOR_NOLE_STAIRCASE);
        }
        // Facing another way, or at another sub-position: nothing
        for (const auto& [facing, sub_y] : {std::pair{Facing::SOUTH_EAST, 8}, std::pair{Facing::NORTH_WEST, 8},
                                            std::pair{Facing::SOUTH_WEST, 6}, std::pair{Facing::NORTH_EAST, 8}})
        {
            RoomSession session([](uint16_t index) { return MakeRoom(index, FLOOR_NORMAL); }, physics, MakeInputPlayback(), MUSIC);
            session.Enter(room, EntityPosition{16, 16, 8, sub_y, 0, facing});
            session.OnTick({});
            const EntityPosition& p = session.GetPlayer().GetPosition();
            CHECK_MSG(p.x == 16 && p.y == 16 && p.z == 0, "facing " + std::to_string(static_cast<int>(facing)) + ", sub-position " +
                                                              std::to_string(sub_y) + ": the staircase does nothing");
        }
    }

    // Ticks walking south-east (right and down) until the player is in cell x, at most limit
    int WalkTo(RoomSession& session, int x, int limit = 40)
    {
        Joypad pad;
        pad.right = pad.down = true;
        for (int tick = 1; tick <= limit; ++tick)
        {
            session.OnTick(pad);
            if (session.GetPlayer().GetPosition().x == x)
            {
                return tick;
            }
        }
        return -1;
    }

    void TestStatue()
    {
        // Walking onto a statue cell below full health: that tick shows the effect (the game stopped,
        // the player where they were), the next the room's own colours, the third heals and plays the
        // sound and runs the rest of the frame (they walk on). The rules' own heal: a red flash, 0x80
        // health, sound $33.
        PhysicsRules physics = MakePhysics();
        physics.statue_effect = static_cast<uint8_t>(VisualEffect::Id::RED);
        physics.statue_health = 0x80;
        physics.statue_sound = 0x33;
        const RoomGraphics room = MakeRoomWith({{16, 16, FLOOR_GODDESS_STATUE}, {17, 16, FLOOR_GODDESS_STATUE}});
        Joypad pad;
        pad.right = pad.down = true;
        {
            auto state = MakeState(0x100, 0x400);
            RoomSession session([](uint16_t index) { return MakeRoom(index, FLOOR_NORMAL); }, physics, MakeInputPlayback(), MUSIC, {}, state);
            session.Enter(room, EntityPosition{15, 16, 8, 8, 0, Facing::SOUTH_EAST});
            CHECK(WalkTo(session, 16) > 0);
            // The tick that crossed into the cell ran the whole frame: the floor is seen next tick
            CHECK(!session.IsBusy());
            const EntityPosition before = session.GetPlayer().GetPosition();
            session.OnTick(pad);
            CHECK(session.IsBusy() && session.IsStatueHealing());
            CHECK(session.GetTransition().Active() && session.GetTransition().GetId() == VisualEffect::Id::RED);
            CHECK_EQ(state->health, 0x100);
            CHECK(session.GetEvents().sounds.empty());
            CHECK_EQ(session.GetPlayer().GetPosition().sub_x, before.sub_x);
            session.OnTick(pad);
            CHECK(!session.GetTransition().Active());
            CHECK(session.IsStatueHealing());
            CHECK_EQ(state->health, 0x100);
            CHECK_EQ(session.GetPlayer().GetPosition().sub_x, before.sub_x);
            session.OnTick(pad);
            CHECK(!session.IsStatueHealing() && !session.IsBusy());
            CHECK_EQ(state->health, 0x180);
            CHECK(session.GetEvents().sounds == std::vector<uint8_t>{0x33});
            CHECK_EQ(session.GetPlayer().GetPosition().sub_x, before.sub_x + 2);
            // On along it, onto its second cell: no more (the cell left was a statue's)
            for (int tick = 0; tick < 20; ++tick)
            {
                session.OnTick(pad);
                CHECK(!session.IsBusy());
            }
            CHECK_EQ(state->health, 0x180);
            CHECK(session.GetPlayer().GetPosition().x > 17);
        }
        {
            // Capped at the maximum (the game's 0xFFFF, all of it)
            auto state = MakeState(0x3C0, 0x400);
            RoomSession session([](uint16_t index) { return MakeRoom(index, FLOOR_NORMAL); }, physics, MakeInputPlayback(), MUSIC, {}, state);
            session.Enter(room, EntityPosition{15, 16, 8, 8, 0, Facing::SOUTH_EAST});
            WalkTo(session, 16);
            for (int tick = 0; tick < 3; ++tick)
            {
                session.OnTick(pad);
            }
            CHECK_EQ(state->health, 0x400);
        }
        {
            // Above the maximum (a lowered maximum): not full health (beq only on equal), so the heal
            // runs, and AddHealth's cap brings it down to the maximum
            auto state = MakeState(0x480, 0x400);
            RoomSession session([](uint16_t index) { return MakeRoom(index, FLOOR_NORMAL); }, physics, MakeInputPlayback(), MUSIC, {}, state);
            session.Enter(room, EntityPosition{15, 16, 8, 8, 0, Facing::SOUTH_EAST});
            WalkTo(session, 16);
            session.OnTick(pad);
            CHECK(session.IsStatueHealing() && session.GetTransition().Active());
            session.OnTick(pad);
            session.OnTick(pad);
            CHECK(!session.IsStatueHealing());
            CHECK_EQ(state->health, 0x400);
            CHECK(session.GetEvents().sounds == std::vector<uint8_t>{0x33});
        }
        {
            // At full health: the game goes on (no effect, no sound)
            auto state = MakeState(0x400, 0x400);
            RoomSession session([](uint16_t index) { return MakeRoom(index, FLOOR_NORMAL); }, physics, MakeInputPlayback(), MUSIC, {}, state);
            session.Enter(room, EntityPosition{15, 16, 8, 8, 0, Facing::SOUTH_EAST});
            WalkTo(session, 16);
            session.OnTick(pad);
            CHECK(!session.IsBusy() && !session.GetTransition().Active() && session.GetEvents().sounds.empty());
        }
        {
            // Starting on it: as if they'd arrived there, so nothing until they leave and come back
            auto state = MakeState(0x100, 0x400);
            RoomSession session([](uint16_t index) { return MakeRoom(index, FLOOR_NORMAL); }, physics, MakeInputPlayback(), MUSIC, {}, state);
            session.Enter(room, EntityPosition{16, 16, 8, 8, 0, Facing::SOUTH_EAST});
            session.OnTick({});
            CHECK(!session.IsBusy());
            Joypad back;
            back.left = back.up = true;
            for (int tick = 0; tick < 12; ++tick)
            {
                session.OnTick(back);
            }
            CHECK_EQ(session.GetPlayer().GetPosition().x, 15);
            WalkTo(session, 16);
            session.OnTick(pad);
            CHECK(session.IsStatueHealing());
        }
        {
            // Without a game state: nothing to heal
            RoomSession session([](uint16_t index) { return MakeRoom(index, FLOOR_NORMAL); }, physics, MakeInputPlayback(), MUSIC);
            session.Enter(room, EntityPosition{15, 16, 8, 8, 0, Facing::SOUTH_EAST});
            WalkTo(session, 16);
            session.OnTick(pad);
            CHECK(!session.IsBusy());
        }
    }
}

int main()
{
    TestHandlers();
    TestIceLoggedOnce();
    TestEachUnrunFloor();
    TestFloorsTheGameDoesNothingOn();
    TestStaircase();
    TestStatue();
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
