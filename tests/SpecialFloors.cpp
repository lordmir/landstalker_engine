// special_floors_test: the floors ProcessFloorType (FloorTypeDispatch, floortypes.asm:11-59) runs a
// handler for that leads to no other room, as Player::BeginTick runs them by the physics rules.
// The ice floors (HandleIceNE..NW, :458-500): with nothing played for the player, the way's slide
// (8 frames of its buttons, then one that reads the pad), at any height and whatever the hurt timer,
// unless the boots worn block it; what that does to a wall, to walking against it, to jumping, at the
// ice's edge; Start held through it (and a door's walk, a recoil), or tapped. The damage floors' boots (spikes, swamp, lava: :372-392; their hits:
// combat/PlayerDamage.cpp). The Nole staircase (HandleNoleStaircase, :400-454) moves the player at
// once, facing its way at its sub-position; the goddess statue (HandleGoddessStatue, :504-530) stops
// the game for its effect and a frame of the room's colours, then heals and plays its sound, once a
// visit, standing on it, below full health. On hand-made rooms: needs no ROM or archive.
#include "Check.h"
#include "PlaybackFixture.h"

#include "Player.h"
#include "RoomSession.h"
#include "state/GameState.h"

#include <cstdio>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
    constexpr uint16_t ROOM = 1;
    const RoomMusic MUSIC{{0x25}, 0x1D};

    // floors.inc's types FloorTypeDispatch sends to a handler of their own: the damage floors, ice, the
    // staircase and the statue
    constexpr uint8_t FLOOR_SPIKES = 0x10;
    constexpr uint8_t FLOOR_SWAMP = 0x19;
    constexpr uint8_t FLOOR_NOLE_STAIRCASE = 0x28;
    constexpr uint8_t FLOOR_LAVA = 0x29;
    constexpr uint8_t FLOOR_ICE_NE = 0x2A;
    constexpr uint8_t FLOOR_ICE_SE = 0x2B;
    constexpr uint8_t FLOOR_ICE_SW = 0x2C;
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
        physics.swamp_damage = {FLOOR_SWAMP, 0x100, {}};
        physics.lava_damage = {FLOOR_LAVA, 0x500, 5};
        physics.ice = {{{FLOOR_ICE_NE, 8}, {FLOOR_ICE_SE, 8}, {FLOOR_ICE_SW, 8}, {FLOOR_ICE_NW, 8}}};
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

    // The ice floors

    using Kind = ControllerPlayback::Owner::Kind;
    constexpr uint16_t IRON_BOOTS = 6, SNOW_SPIKES = 8;

    struct Way
    {
        uint8_t floor;
        const char* name;
        uint8_t buttons;  // The slide's (controls.inc's bits)
        int dx, dy;       // Its walk
        Joypad against;   // The pad held the other way
    };

    Joypad Held(bool up, bool down, bool left, bool right)
    {
        Joypad pad;
        pad.up = up;
        pad.down = down;
        pad.left = left;
        pad.right = right;
        return pad;
    }

    const std::vector<Way> WAYS = {
        {FLOOR_ICE_NE, "NE", 0x09, 0, -1, Held(false, true, true, false)},
        {FLOOR_ICE_SE, "SE", 0x0A, 1, 0, Held(true, false, true, false)},
        {FLOOR_ICE_SW, "SW", 0x06, 0, 1, Held(true, false, false, true)},
        {FLOOR_ICE_NW, "NW", 0x05, -1, 0, Held(false, true, false, true)},
    };
    // One cycle: 8 frames of the slide's buttons, then the pad's
    constexpr int CYCLE = 9;
    constexpr int WALK = 2; // A frame's step, in sixteenths of a cell

    int AlongX(const EntityPosition& p) { return p.x * 16 + p.sub_x; }
    int AlongY(const EntityPosition& p) { return p.y * 16 + p.sub_y; }
    // How far from one to the other along the way
    int Along(const Way& way, const EntityPosition& from, const EntityPosition& to)
    {
        return (AlongX(to) - AlongX(from)) * way.dx + (AlongY(to) - AlongY(from)) * way.dy;
    }

    // A session on a flat room, every cell of it the given floor (or the given room)
    struct OnFloor
    {
        std::shared_ptr<GameState> state = MakeState(0x400, 0x400);
        RoomSession session;

        static RoomGraphics Filled(uint8_t floor)
        {
            RoomGraphics room = MakeRoom(ROOM, floor);
            room.map.heightmap.assign(81, floor);
            return room;
        }
        OnFloor(const RoomGraphics& room, std::optional<uint16_t> boots, const EntityPosition& start = ON_CELL,
                const PhysicsRules& physics = MakePhysics())
            : session([](uint16_t index) { return MakeRoom(index, FLOOR_NORMAL); }, physics, MakeInputPlayback(), MUSIC, {}, state)
        {
            state->equipped[GameState::BOOTS] = boots;
            session.Enter(room, start);
        }
        OnFloor(uint8_t floor, std::optional<uint16_t> boots, const EntityPosition& start = ON_CELL,
                const PhysicsRules& physics = MakePhysics())
            : OnFloor(Filled(floor), boots, start, physics)
        {
        }
        const Player& ThePlayer() const { return session.GetPlayer(); }
        const EntityPosition& At() const { return ThePlayer().GetPosition(); }
        uint16_t Word() const { return ThePlayer().GetPlaybackWord(); }
        Kind Owner() const { return ThePlayer().GetPlayback().GetOwner().kind; }
        void Run(int frames, const Joypad& pad = {})
        {
            for (int frame = 0; frame < frames; ++frame)
            {
                session.OnTick(pad);
            }
        }
        // Whether the slide starts on the next frame
        bool Slides()
        {
            session.OnTick({});
            return Word() != 0 && Owner() == Kind::ICE;
        }
    };

    void TestIceSlides()
    {
        // Each way, the pad idle: W counts the slide down from its frame of the start, the ninth
        // frame ends it and reads the pad, the tenth starts it again
        for (const Way& way : WAYS)
        {
            OnFloor on(way.floor, {});
            const EntityPosition start = on.At();
            int walked = 0;
            for (int frame = 1; frame <= 30; ++frame)
            {
                const std::string where = std::string(way.name) + " frame " + std::to_string(frame);
                on.session.OnTick({});
                const int in_cycle = frame % CYCLE;
                walked += in_cycle != 0 ? WALK : 0;
                CHECK_MSG(on.Word() == (in_cycle != 0 ? (way.buttons << 8 | (CYCLE - in_cycle)) : 0), where + ": W");
                CHECK_MSG(on.ThePlayer().ReadPad() == (in_cycle == 0), where + ": the pad read");
                CHECK_MSG(on.Owner() == Kind::ICE, where + ": the owner");
                CHECK_MSG(Along(way, start, on.At()) == walked, where + ": " + std::to_string(Along(way, start, on.At())) + " along");
            }
        }
    }

    void TestIceBoots()
    {
        for (const Way& way : WAYS)
        {
            // The Snow Spikes stop it; no boots, or any others, don't
            const std::string name = way.name;
            OnFloor spiked(way.floor, SNOW_SPIKES);
            const EntityPosition start = spiked.At();
            for (int frame = 0; frame < 2 * CYCLE; ++frame)
            {
                spiked.session.OnTick({});
                CHECK_MSG(spiked.Word() == 0 && spiked.ThePlayer().ReadPad(), name + " with the Snow Spikes: nothing is played");
            }
            CHECK_MSG(Along(way, start, spiked.At()) == 0, name + " with the Snow Spikes: they stand");
            for (const std::optional<uint16_t> boots : {std::optional<uint16_t>{}, std::optional<uint16_t>{5}, std::optional<uint16_t>{IRON_BOOTS},
                                                        std::optional<uint16_t>{7}})
            {
                CHECK_MSG(OnFloor(way.floor, boots).Slides(), name + " with boots " + std::to_string(boots.value_or(0)) + ": they slide");
            }
            // Taken off on the ice, the slide starts; put on during it, it plays out and doesn't restart
            spiked.state->equipped[GameState::BOOTS] = {};
            CHECK_MSG(spiked.Slides(), name + ": the Snow Spikes taken off");
            spiked.state->equipped[GameState::BOOTS] = SNOW_SPIKES;
            spiked.Run(CYCLE - 2);
            CHECK_MSG(spiked.Word() == (way.buttons << 8 | 1), name + ": the Snow Spikes put on, the slide goes on");
            spiked.Run(2);
            CHECK_MSG(spiked.Word() == 0, name + ": and isn't started again");
        }
        // The boots are the rules', each way's own; 0 is none worn (cmpi.b #0)
        PhysicsRules physics = MakePhysics();
        physics.ice[0].blocked_by = IRON_BOOTS;
        physics.ice[1].blocked_by = 0;
        CHECK(!OnFloor(FLOOR_ICE_NE, IRON_BOOTS, ON_CELL, physics).Slides());
        CHECK(OnFloor(FLOOR_ICE_NE, SNOW_SPIKES, ON_CELL, physics).Slides());
        CHECK(!OnFloor(FLOOR_ICE_SE, {}, ON_CELL, physics).Slides());
        CHECK(OnFloor(FLOOR_ICE_SE, SNOW_SPIKES, ON_CELL, physics).Slides());
        CHECK(OnFloor(FLOOR_ICE_SW, IRON_BOOTS, ON_CELL, physics).Slides());
        // And so is the floor
        std::swap(physics.ice[2].floor, physics.ice[3].floor);
        OnFloor swapped(FLOOR_ICE_NW, {}, ON_CELL, physics);
        CHECK(swapped.Slides());
        CHECK_EQ(swapped.Word(), 0x0608);
    }

    // CheckForMenuOpen (gameloop.asm:27) tests g_Controller1State's START, held or new, which a slide, a
    // door's walk and a recoil write: Start held through them opens the menu on the first frame that
    // reads the pad again, and one let go before it doesn't
    void TestStart()
    {
        Joypad start;
        start.start = true;
        // The frame the menu opens on, from 1 (0: none of them), Start held for the first held ones
        const auto opens = [&start](OnFloor& on, int held, int frames)
        {
            for (int frame = 1; frame <= frames; ++frame)
            {
                on.session.OnTick(frame <= held ? start : Joypad{});
                if (on.session.GetEvents().menu_requested)
                {
                    CHECK(on.ThePlayer().ReadPad());
                    return frame;
                }
            }
            return 0;
        };
        // Pressed on any frame of the slide and held: on its ninth, the pad's
        for (int pressed = 1; pressed <= CYCLE; ++pressed)
        {
            const std::string name = "Start pressed on the slide's frame " + std::to_string(pressed);
            OnFloor held(FLOOR_ICE_SE, {});
            held.Run(pressed - 1);
            CHECK_MSG(opens(held, 2 * CYCLE, 2 * CYCLE) == CYCLE - pressed + 1, name + ": the menu on the ninth");
            OnFloor tapped(FLOOR_ICE_SE, {});
            tapped.Run(pressed - 1);
            CHECK_MSG(opens(tapped, CYCLE - pressed, 2 * CYCLE) == 0, name + ", let go before the ninth: no menu");
        }
        // A door's walk, and a recoil
        const InputPlaybackRules playback = MakeInputPlayback();
        for (const auto& [sequence, owner] : {std::pair{playback.doors.nw, Kind::DOOR}, std::pair{playback.recoil.nw, Kind::RECOIL}})
        {
            int length = 0;
            for (const auto& step : playback.sequences[sequence].steps)
            {
                length += step.timer;
            }
            OnFloor held(FLOOR_NORMAL, {});
            held.session.GetPlayback().Start(sequence, {owner});
            CHECK_EQ(opens(held, 2 * length, 2 * length), length);
            OnFloor tapped(FLOOR_NORMAL, {});
            tapped.session.GetPlayback().Start(sequence, {owner});
            CHECK_EQ(opens(tapped, length - 1, 2 * length), 0);
        }
        // Held through the menu and its close, it doesn't open it again until let go (the engine's choice)
        OnFloor on(FLOOR_NORMAL, {});
        CHECK_EQ(opens(on, 1, 1), 1);
        on.Run(40, start);
        CHECK(on.session.InMenu());
        on.session.CloseMenu();
        CHECK_EQ(opens(on, 100, 100), 0);
        CHECK(!on.session.IsBusy());
        on.Run(1);
        CHECK_EQ(opens(on, 1, 1), 1);
    }

    void TestIceUnderAPlayback()
    {
        // Anything played, a lock included, keeps the slide from starting; it starts the frame after
        // that ends
        {
            OnFloor on(FLOOR_ICE_SE, {});
            on.session.GetPlayback().Lock({Kind::CSA});
            const EntityPosition start = on.At();
            on.Run(20);
            CHECK_EQ(on.Word(), ControllerPlayback::LOCK_WORD);
            CHECK(on.Owner() == Kind::CSA);
            CHECK_EQ(AlongX(on.At()), AlongX(start));
            on.session.GetPlayback().Stop({Kind::CSA});
            CHECK(on.Slides());
        }
        const InputPlaybackRules playback = MakeInputPlayback();
        for (const auto& [sequence, owner] : {std::pair{playback.doors.nw, Kind::DOOR}, std::pair{playback.recoil.nw, Kind::RECOIL}})
        {
            // Over the slide too: its start replaces it
            OnFloor on(FLOOR_ICE_SE, {});
            on.Run(3);
            CHECK(on.Owner() == Kind::ICE);
            on.session.GetPlayback().Start(sequence, {owner});
            int frames = 0;
            do
            {
                on.session.OnTick({});
                CHECK(on.Owner() == owner);
                ++frames;
            } while (on.Word() != 0 && frames < 100);
            CHECK(on.ThePlayer().ReadPad());
            int length = 0;
            for (const auto& step : playback.sequences[sequence].steps)
            {
                length += step.timer;
            }
            CHECK_EQ(frames, length);
            CHECK(on.Slides());
        }
    }

    void TestIceInTheAirAndHurt()
    {
        // The floor of the cell they're over, whatever their height, and the hurt timer's
        EntityPosition above = ON_CELL;
        above.z = 40;
        OnFloor falling(FLOOR_ICE_SW, {}, above);
        CHECK(falling.Slides());
        CHECK(falling.At().z > 30);
        CHECK_EQ(AlongY(falling.At()) - AlongY(above), WALK);
        OnFloor hurt(FLOOR_ICE_SW, {});
        hurt.state->transient.combat.hurt_timer = 0x10;
        CHECK(hurt.Slides());
    }

    void TestIceEdge()
    {
        // One cell of ice: the slide that took them off it plays to its end, and none starts again
        for (const Way& way : WAYS)
        {
            OnFloor on(MakeRoom(ROOM, way.floor), {});
            on.Run(CYCLE - 1);
            CHECK_MSG(on.Word() == (way.buttons << 8 | 1), std::string(way.name) + ": the slide plays on past the ice");
            const EntityPosition off = on.At();
            CHECK_MSG(Along(way, ON_CELL, off) == (CYCLE - 1) * WALK, std::string(way.name) + ": past the ice");
            for (int frame = 0; frame < 2 * CYCLE; ++frame)
            {
                on.session.OnTick({});
                CHECK_MSG(on.Word() == 0 && on.ThePlayer().ReadPad(), std::string(way.name) + ": the pad's again");
            }
            CHECK_MSG(Along(way, off, on.At()) == 0, std::string(way.name) + ": they stand");
        }
    }

    void TestIceAgainst()
    {
        // The pad held against it walks them back one frame in nine
        for (const Way& way : WAYS)
        {
            OnFloor on(way.floor, {});
            const EntityPosition start = on.At();
            on.Run(3 * CYCLE, way.against);
            CHECK_MSG(Along(way, start, on.At()) == 3 * (CYCLE - 2) * WALK,
                      std::string(way.name) + ": " + std::to_string(Along(way, start, on.At())) + " along, held against it");
            // With the Snow Spikes, all the way back
            on.state->equipped[GameState::BOOTS] = SNOW_SPIKES;
            on.Run(3 * CYCLE, way.against);
            CHECK_MSG(Along(way, start, on.At()) < 0, std::string(way.name) + ": up it with the Snow Spikes");
        }
    }

    void TestIceWall()
    {
        // Against the room's wall they stay, the slide still played
        for (const Way& way : WAYS)
        {
            OnFloor on(way.floor, {});
            on.Run(12 * CYCLE);
            const EntityPosition at_wall = on.At();
            CHECK_MSG(Along(way, ON_CELL, at_wall) > 48, std::string(way.name) + ": to the wall");
            for (int frame = 1; frame <= 2 * CYCLE; ++frame)
            {
                on.session.OnTick({});
                CHECK_MSG(Along(way, at_wall, on.At()) == 0, std::string(way.name) + ": held by the wall");
                CHECK_MSG((on.Word() == 0) == (frame % CYCLE == 0), std::string(way.name) + ": the slide goes on at the wall");
            }
        }
    }

    void TestIceJump()
    {
        // B held jumps on frames that read the pad alone, and again on each: the slide's buttons let
        // it go (g_JumpButtonLatch)
        Joypad b;
        b.b = true;
        OnFloor on(FLOOR_ICE_SE, {}, EntityPosition{12, 16, 8, 8, 0, Facing::SOUTH_EAST});
        int jumps = 0;
        for (int frame = 1; frame <= 10 * CYCLE; ++frame)
        {
            on.session.OnTick(b);
            if (on.ThePlayer().GetState().jumped)
            {
                CHECK_MSG(frame % CYCLE == 0, "a jump on frame " + std::to_string(frame));
                ++jumps;
            }
        }
        CHECK_MSG(jumps >= 2, std::to_string(jumps) + " jumps");
    }

    void TestDamageFloorBoots()
    {
        // blocked_by: none, the floor hurts whatever is worn (the swamp's); 0, not without boots
        PhysicsRules physics = MakePhysics();
        physics.spikes_damage.blocked_by = 0;
        const auto hit = [&physics](uint8_t floor, std::optional<uint16_t> boots)
        {
            OnFloor on(floor, boots, ON_CELL, physics);
            on.session.OnTick({});
            return on.session.GetEvents().pending_hit.has_value();
        };
        CHECK(hit(FLOOR_SWAMP, {}));
        CHECK(hit(FLOOR_SWAMP, IRON_BOOTS));
        CHECK(!hit(FLOOR_SPIKES, {}));
        CHECK(hit(FLOOR_SPIKES, IRON_BOOTS));
    }
}

int main()
{
    TestIceSlides();
    TestIceBoots();
    TestStart();
    TestIceUnderAPlayback();
    TestIceInTheAirAndHurt();
    TestIceEdge();
    TestIceAgainst();
    TestIceWall();
    TestIceJump();
    TestDamageFloorBoots();
    TestStaircase();
    TestStatue();
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
