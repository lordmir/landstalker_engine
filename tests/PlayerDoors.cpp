// player_doors_test: the floors that walk the player through doors (Player::BeginTick,
// ProcessFloorType, floortypes.asm:64-190) with the controller playback (ControllerPlayback): the
// sequences their table's uses name (uses.doors, door_warp_timer), the lock's branches (W $00FE, the
// whole word, which each door tests in its own way), and FLOOR_DOOR's warp at a timer byte of any
// playback, its later steps' too; the door's turn round kept while anything is played, walking or
// carried by a walking sprite. On hand-made rooms; the table is the US release's (PlaybackFixture.h),
// changed where a case says. Needs no ROM or archive.
#include "Check.h"
#include "PlaybackFixture.h"

#include "Player.h"

#include <optional>
#include <string>

namespace
{
    constexpr uint16_t ROOM = 1;
    constexpr uint16_t PLAIN = 0x0000;
    constexpr uint16_t FLOOR_DOOR_NE = 0x0001;
    constexpr uint16_t FLOOR_DOOR_SE = 0x0002;
    constexpr uint16_t FLOOR_DOOR_SW = 0x0003;
    constexpr uint16_t FLOOR_DOOR_NW = 0x0004;
    constexpr uint16_t FLOOR_DOOR = 0x0006;
    constexpr uint16_t FLOOR_WARP_PAD = 0x0008;
    constexpr uint16_t LOCK = 0x00FE;
    const ControllerPlayback::Owner TEST{ControllerPlayback::Owner::Kind::SCENARIO};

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

    // A flat room of 9x9 cells at level 0 (map cells 12-20), (16, 16) of floor type at and (14, 16)
    // of from
    RoomGraphics MakeRoom(uint16_t at, uint16_t from = PLAIN)
    {
        RoomGraphics room;
        room.info.index = room.info.original = ROOM;
        room.info.name = "Room1";
        room.map.heightmap_width = room.map.heightmap_height = 9;
        room.map.heightmap.assign(81, 0);
        room.map.heightmap[4 * 9 + 4] = at;
        room.map.heightmap[4 * 9 + 2] = from;
        return room;
    }

    // The player in that room at (16, 16)'s sub-position (sx, sy), facing
    Player Stand(const InputPlaybackRules& rules, uint16_t at, int sx, int sy, Facing facing)
    {
        Player player(MakePhysics(), rules);
        player.Enter(MakeRoom(at), EntityPosition{16, 16, sx, sy, 0, facing});
        return player;
    }

    // The player standing on (14, 16) (the cell latched as the one they came from), then arrived
    // through a door onto (16, 16), at its centre (Arrive keeps g_PrevGroundHeight)
    Player Arrived(const InputPlaybackRules& rules, uint16_t at, uint16_t from, Facing facing)
    {
        Player player(MakePhysics(), rules);
        const RoomGraphics room = MakeRoom(at, from);
        player.Enter(room, EntityPosition{14, 16, 8, 8, 0, facing});
        FloorEvent door;
        door.kind = FloorEvent::Kind::DOOR;
        door.room = ROOM;
        door.arrival = EntityPosition{16, 16, 8, 8, 0, facing};
        player.Arrive(room, door);
        return player;
    }

    Joypad Pad(bool up, bool down, bool left, bool right)
    {
        Joypad pad;
        pad.up = up;
        pad.down = down;
        pad.left = left;
        pad.right = right;
        return pad;
    }

    void TestNorthEast()
    {
        const InputPlaybackRules rules = MakeInputPlayback();
        // Unlocked: sequence uses.doors.ne (2: up-right, $11), through the door
        {
            Player player = Stand(rules, FLOOR_DOOR_NE, 8, 6, Facing::NORTH_EAST);
            const auto event = player.BeginTick();
            CHECK(event && event->kind == FloorEvent::Kind::DOOR);
            CHECK_EQ(player.GetPlaybackWord(), 0x0911);
            CHECK(player.GetPlayback().GetOwner().kind == ControllerPlayback::Owner::Kind::DOOR);
            CHECK(player.GetState().flip);
        }
        // Locked: through the door, the lock going with them (:73-74)
        {
            Player player = Stand(rules, FLOOR_DOOR_NE, 8, 6, Facing::NORTH_EAST);
            player.GetPlayback().Lock(TEST);
            const auto event = player.BeginTick();
            CHECK(event && event->kind == FloorEvent::Kind::DOOR);
            CHECK_EQ(player.GetPlaybackWord(), LOCK);
            CHECK(player.GetState().flip);
        }
        // Another playback is replaced
        {
            Player player = Stand(rules, FLOOR_DOOR_NE, 8, 6, Facing::NORTH_EAST);
            player.GetPlayback().Start(47, TEST);
            player.BeginTick();
            CHECK_EQ(player.GetPlaybackWord(), 0x0911);
        }
        // Not before the gate (SubY under 7)
        {
            Player player = Stand(rules, FLOOR_DOOR_NE, 8, 7, Facing::NORTH_EAST);
            CHECK(!player.BeginTick());
            CHECK_EQ(player.GetPlaybackWord(), 0);
        }
        // The sequence is the uses' (a table whose uses.doors.ne is 5)
        {
            InputPlaybackRules changed = rules;
            changed.doors.ne = 5;
            Player player = Stand(changed, FLOOR_DOOR_NE, 8, 6, Facing::NORTH_EAST);
            player.BeginTick();
            const InputPlaybackRules::Step& first = rules.sequences[5].steps[0];
            CHECK_EQ(player.GetPlaybackWord(), first.buttons << 8 | first.timer);
        }
    }

    void TestNorthWest()
    {
        const InputPlaybackRules rules = MakeInputPlayback();
        // No lock test: sequence uses.doors.nw (1: up-left, $11) even under the lock (:115-125)
        for (const bool locked : {false, true})
        {
            Player player = Stand(rules, FLOOR_DOOR_NW, 6, 8, Facing::NORTH_WEST);
            if (locked)
            {
                player.GetPlayback().Lock(TEST);
            }
            const auto event = player.BeginTick();
            CHECK(event && event->kind == FloorEvent::Kind::DOOR);
            CHECK_EQ(player.GetPlaybackWord(), 0x0511);
            CHECK(player.GetState().flip);
        }
    }

    // Arrived on the south-east door's cell from (14, 16), then a step south-east past its gate
    // (SubX 10), then the lock if locked: the next BeginTick
    struct OutResult
    {
        uint16_t word = 0;
        bool flip = false;
        bool latched = false;
        bool event = false;
    };
    OutResult WalkOut(bool south_east, bool locked)
    {
        const InputPlaybackRules rules = MakeInputPlayback();
        Player player = Arrived(rules, south_east ? FLOOR_DOOR_SE : FLOOR_DOOR_SW, PLAIN,
                                south_east ? Facing::SOUTH_EAST : Facing::SOUTH_WEST);
        CHECK(player.GetState().previous_ground != player.GetState().ground);
        CHECK(!player.BeginTick());
        player.EndTick(south_east ? Pad(false, true, false, true) : Pad(false, true, true, false));
        CHECK_EQ(south_east ? player.GetPosition().sub_x : player.GetPosition().sub_y, 10);
        CHECK(!player.GetState().flip);
        if (locked)
        {
            player.GetPlayback().Lock(TEST);
        }
        OutResult out;
        out.event = player.BeginTick().has_value();
        out.word = player.GetPlaybackWord();
        out.flip = player.GetState().flip;
        out.latched = player.GetState().previous_ground == player.GetState().ground;
        return out;
    }

    void TestSouthEastSouthWest()
    {
        // SE unlocked: the cell latched, sequence uses.doors.se (0: down-right, $12), the turn round
        OutResult out = WalkOut(true, false);
        CHECK(!out.event && out.word == 0x0A12 && out.flip && out.latched);
        // SE locked: the cell latched, then nothing: no walk, no turn round (:86-88)
        out = WalkOut(true, true);
        CHECK(!out.event && out.word == LOCK && !out.flip && out.latched);
        // SW unlocked: sequence uses.doors.sw (3: down-left, $12)
        out = WalkOut(false, false);
        CHECK(!out.event && out.word == 0x0612 && out.flip && out.latched);
        // SW locked: only the walk left out: latched and turned round (:103-110)
        out = WalkOut(false, true);
        CHECK(!out.event && out.word == LOCK && out.flip && out.latched);
    }

    void TestFloorDoorLocked()
    {
        // Under the lock, straight through, unless they came from FLOOR_DOOR or a north-east door
        // (_chkCameFromDoor, :175-187): not through _warpIfNewFloor, so from a warp pad too
        const InputPlaybackRules rules = MakeInputPlayback();
        for (const uint16_t from : {FLOOR_DOOR, FLOOR_DOOR_NE, FLOOR_DOOR_SE, FLOOR_DOOR_SW, FLOOR_WARP_PAD, PLAIN})
        {
            Player player = Arrived(rules, FLOOR_DOOR, from, Facing::SOUTH_EAST);
            player.GetPlayback().Lock(TEST);
            const auto event = player.BeginTick();
            const bool warps = from != FLOOR_DOOR && from != FLOOR_DOOR_NE;
            CHECK_MSG(event.has_value() == warps, "FLOOR_DOOR locked, from floor type " + std::to_string(from) +
                                                       (warps ? ": no warp" : ": a warp"));
            CHECK_EQ(player.GetPlaybackWord(), LOCK);
        }
        // Unlocked and live, never
        Player player = Arrived(rules, FLOOR_DOOR, PLAIN, Facing::SOUTH_EAST);
        for (int frame = 0; frame < 10; ++frame)
        {
            CHECK(!player.BeginTick());
            player.EndTick({});
        }
    }

    // On FLOOR_DOOR (from a plain cell), sequence k started, standing still: the frame whose
    // BeginTick warps, if any within 40
    std::optional<int> WarpFrame(const InputPlaybackRules& rules, std::size_t k, uint16_t from = PLAIN)
    {
        Player player = Arrived(rules, FLOOR_DOOR, from, Facing::SOUTH_EAST);
        player.GetPlayback().Start(k, TEST);
        for (int frame = 0; frame < 40; ++frame)
        {
            if (player.BeginTick())
            {
                return frame;
            }
            player.EndTick({});
        }
        return std::nullopt;
    }

    void TestFloorDoorTimer()
    {
        // A two-step sequence of no buttons ({-, 1}, {-, 4}): the first step never shows timer 2, the
        // second does on the frame after it's read, two frames on (the timer byte of any playback,
        // whatever its buttons: :188-190)
        InputPlaybackRules rules = MakeInputPlayback();
        const std::size_t two_steps = rules.sequences.size();
        rules.sequences.push_back({"", {{0x00, 1}, {0x00, 4}}});
        CHECK(WarpFrame(rules, two_steps) == std::optional<int>(3));
        // Not from a warp pad (_warpIfNewFloor)
        CHECK(!WarpFrame(rules, two_steps, FLOOR_WARP_PAD));
        // The timer byte is the uses' (door_warp_timer 3: a frame sooner)
        rules.door_warp_timer = 3;
        CHECK(WarpFrame(rules, two_steps) == std::optional<int>(2));
    }

    void TestStopsAndEnter()
    {
        // A room's load starts nothing (Enter: a new game or a load clears W), and keeps the offset;
        // Arrive keeps what's played
        const InputPlaybackRules rules = MakeInputPlayback();
        Player player = Stand(rules, PLAIN, 8, 8, Facing::NORTH_EAST);
        player.GetPlayback().Start(47, TEST);
        player.EndTick({});
        const uint32_t offset = player.GetPlayback().Offset();
        const uint16_t word = player.GetPlaybackWord();
        FloorEvent door;
        door.kind = FloorEvent::Kind::DOOR;
        door.room = ROOM;
        door.arrival = EntityPosition{15, 15, 8, 8, 0, Facing::NORTH_EAST};
        player.Arrive(MakeRoom(PLAIN), door);
        CHECK_EQ(player.GetPlaybackWord(), word);
        player.Enter(MakeRoom(PLAIN), EntityPosition{16, 16, 8, 8, 0, Facing::NORTH_EAST});
        CHECK_EQ(player.GetPlaybackWord(), 0);
        CHECK_EQ(player.GetPlayback().Offset(), offset);
        // A played walk keeps the door's turn round (STATUS_FLIP_DIR: the movers clear it only while
        // nothing is played, playermovement.asm:216-218 etc.); the first live step clears it
        Player turned = Stand(rules, FLOOR_DOOR_NE, 8, 6, Facing::NORTH_EAST);
        turned.BeginTick();
        CHECK(turned.GetState().flip);
        for (int frame = 0; frame < 16; ++frame)
        {
            turned.EndTick(Pad(true, false, false, true));
            CHECK(turned.GetState().flip);
        }
        CHECK_EQ(turned.GetPosition().y * 16 + turned.GetPosition().sub_y, 16 * 16 + 6 - 32);
        turned.EndTick(Pad(true, false, false, true));
        CHECK(!turned.GetState().flip);
        // Carried by a sprite that walks (MoveWithPlatform's step, playermovement.asm:7-35, after
        // :37) the same: the turn kept while anything is played, cleared once nothing is
        for (const bool played : {true, false})
        {
            Player rider = Stand(rules, FLOOR_DOOR_NE, 8, 6, Facing::NORTH_EAST);
            rider.BeginTick();
            CHECK(rider.GetState().flip);
            if (!played)
            {
                rider.GetPlayback().Stop(TEST);
            }
            SpriteBody support;
            support.speed = 1;
            support.action = SpriteBody::ACT_WALK_SW;
            rider.GetSprites().push_back(support);
            rider.GetSprites().front().underneath = 1;
            const int y = rider.GetPosition().y * 16 + rider.GetPosition().sub_y;
            rider.FollowSupportXY();
            CHECK_EQ(rider.GetPosition().y * 16 + rider.GetPosition().sub_y, y + 1);
            CHECK_EQ(rider.GetState().flip, played);
        }
        // ClearAction clears what they do, climbing too, and the body's copy
        turned.ClearAction();
        CHECK_EQ(turned.GetState().action, 0);
        CHECK_EQ(turned.GetSprites().front().action, 0);
    }
}

int main()
{
    TestNorthEast();
    TestNorthWest();
    TestSouthEastSouthWest();
    TestFloorDoorLocked();
    TestFloorDoorTimer();
    TestStopsAndEnter();
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed ? 1 : 0;
}
