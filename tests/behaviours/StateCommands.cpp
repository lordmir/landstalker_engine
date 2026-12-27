// state_commands_test: the behaviour commands that read and change the game's state
// (src/BehaviourStateCommands.cpp) in the game's frame (RoomSession), on hand-made rooms and scripts
// and a game state of 512 flags. Needs no ROM or archive.
// - SetFlag, ClearFlag, WaitForFlagSet, WaitForFlagClear (spritebehaviours.asm:1753-1790): the flag
//   is byte * 8 + (bit & 7); each moves on in the same tick (a wait once it holds, else it waits on
//   its record); a later slot sees a flag set this tick, an earlier one next tick; a flag past the
//   state's reads clear and isn't written (logged), as with no state;
// - ActivateSwitch and ResetSwitch (:1836-1847): facing SW or NE, posed for it (a no-rotate sprite's
//   pose stays), ActivateSwitch's sound (BehaviourData::switch_sound) once, on in the same tick;
// - TriggerTileSwap (:2035-2042): the room's swap applied at once, its layers and heightmap before
//   and after, the frame's triggers in order (two in a tick), params 0 and 32 both trigger 31, a
//   trigger the room hasn't waits on its record (logged); the player walks on the new heightmap from
//   the next frame (a cell raised to a wall stops them);
// - a tick undone (a same-tick loop, LOOP_VISITS) puts its flags and its swaps' cells back;
// - the room's swaps its flags apply as it loads (CheckRoomGfxFlags), and its reload as the menu
//   closes (LoadRoom): the scripts' swaps gone, the flags' as they are then applied.
// Exits 1 if a check fails.
#include "../collision/Check.h"
#include "../collision/PlaybackFixture.h"

#include "RoomSession.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using Stop = BehaviourState::Stop;

    constexpr uint16_t TYPE = 1;
    constexpr uint8_t SPRITE = 1;
    constexpr uint8_t SWITCH_SOUND = 0x6C;

    // Command bytes as the game has them (but GoToInstruction's, made up), with their records' sizes
    enum Cmd : uint8_t
    {
        PAUSE = 0x00,
        GOTO = 0x01,
        SET_FLAG = 0x41,
        WAIT_SET = 0x42,
        CLEAR_FLAG = 0x43,
        WAIT_CLEAR = 0x46,
        ACTIVATE = 0x49,
        RESET = 0x4A,
        TILE_SWAP = 0x57,
    };
    BehaviourProgram::Commands MakeCommands()
    {
        BehaviourProgram::Commands c;
        c[PAUSE] = BehaviourProgram::Command{"Pause", 2, 0};
        c[GOTO] = BehaviourProgram::Command{"GoToInstruction", 2, 1};
        c[SET_FLAG] = BehaviourProgram::Command{"SetFlag", 3, 0};
        c[WAIT_SET] = BehaviourProgram::Command{"WaitForFlagSet", 3, 0};
        c[CLEAR_FLAG] = BehaviourProgram::Command{"ClearFlag", 3, 0};
        c[WAIT_CLEAR] = BehaviourProgram::Command{"WaitForFlagClear", 3, 0};
        c[ACTIVATE] = BehaviourProgram::Command{"ActivateSwitch", 1, 0};
        c[RESET] = BehaviourProgram::Command{"ResetSwitch", 1, 0};
        c[TILE_SWAP] = BehaviourProgram::Command{"TriggerTileSwap", 2, 0};
        return c;
    }

    // The scripts, by id
    enum Script : uint16_t
    {
        HALT,        // Pause 0
        FLAG_CHAIN,  // WaitForFlagClear 1.2, SetFlag 1.2, WaitForFlagSet 1.2, SetFlag 1.11, Pause 0: flags 10 and 11
        CLEAR_10,    // ClearFlag 1.2, Pause 0
        WAIT_24,     // WaitForFlagSet 3.0, Pause 0
        SET_32,      // SetFlag 4.0, Pause 0
        WAIT_32,     // WaitForFlagSet 4.0, Pause 0
        PAST_FLAGS,  // SetFlag $40.0, WaitForFlagSet $40.1, Pause 0: flags 512 and 513
        WAIT_CLEAR_513, // WaitForFlagClear $40.1, Pause 0
        SWITCH,      // ActivateSwitch, Pause 5, ResetSwitch, Pause 0
        SWAP_0,      // TriggerTileSwap 1 (trigger 0), Pause 0
        SWAP_PAIR,   // TriggerTileSwap 2, TriggerTileSwap 3 (triggers 1 and 2), Pause 0
        SWAP_ALIAS,  // TriggerTileSwap 0, Pause 1, TriggerTileSwap 32, Pause 0: trigger 31 twice
        SWAP_MISSING, // TriggerTileSwap 9 (trigger 8, which the room hasn't), Pause 0
        STATE_LOOP,  // SetFlag 5.0, TriggerTileSwap 1, GoToInstruction 0: a loop the game never leaves
        SCRIPT_COUNT,
    };
    std::vector<std::vector<uint8_t>> MakeScripts()
    {
        std::vector<std::vector<uint8_t>> s(SCRIPT_COUNT);
        s[HALT] = {PAUSE, 0};
        s[FLAG_CHAIN] = {WAIT_CLEAR, 1, 2, SET_FLAG, 1, 2, WAIT_SET, 1, 2, SET_FLAG, 1, 11, PAUSE, 0};
        s[CLEAR_10] = {CLEAR_FLAG, 1, 2, PAUSE, 0};
        s[WAIT_24] = {WAIT_SET, 3, 0, PAUSE, 0};
        s[SET_32] = {SET_FLAG, 4, 0, PAUSE, 0};
        s[WAIT_32] = {WAIT_SET, 4, 0, PAUSE, 0};
        s[PAST_FLAGS] = {SET_FLAG, 0x40, 0, WAIT_SET, 0x40, 1, PAUSE, 0};
        s[WAIT_CLEAR_513] = {WAIT_CLEAR, 0x40, 1, PAUSE, 0};
        s[SWITCH] = {ACTIVATE, PAUSE, 5, RESET, PAUSE, 0};
        s[SWAP_0] = {TILE_SWAP, 1, PAUSE, 0};
        s[SWAP_PAIR] = {TILE_SWAP, 2, TILE_SWAP, 3, PAUSE, 0};
        s[SWAP_ALIAS] = {TILE_SWAP, 0, PAUSE, 1, TILE_SWAP, 32, PAUSE, 0};
        s[SWAP_MISSING] = {TILE_SWAP, 9, PAUSE, 0};
        s[STATE_LOOP] = {SET_FLAG, 5, 0, TILE_SWAP, 1, GOTO, static_cast<uint8_t>(-5)};
        return s;
    }

    std::shared_ptr<BehaviourData> MakeBehaviours()
    {
        std::vector<std::size_t> lengths;
        std::vector<uint8_t> bytes;
        for (const auto& script : MakeScripts())
        {
            lengths.push_back(script.size());
            bytes.insert(bytes.end(), script.begin(), script.end());
        }
        BehaviourSpawnRules spawn;
        spawn.item_behaviour = HALT;
        spawn.stagger_behaviour = SCRIPT_COUNT; // None
        return std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram(lengths, bytes, MakeCommands()), spawn, {}, SWITCH_SOUND, {}});
    }

    std::vector<std::string> logs;
    std::size_t CountLogs(const std::string& part)
    {
        return static_cast<std::size_t>(std::count_if(logs.begin(), logs.end(), [&part](const std::string& message) {
            return message.find(part) != std::string::npos;
        }));
    }

    RoomEntities::Data MakeEntityData()
    {
        auto types = std::make_shared<EntityTypes>();
        (*types)[TYPE] = EntityType{"Switch", SPRITE, {}, {}, 0, {}, {}};
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->first_item_type = 0xC0;
        rules->item_sprite = SPRITE;
        rules->speeds = {0, 1, 2, 4, 8, 0, 0, 0};
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = 16;
        sheet->origin_x = sheet->origin_y = 8;
        sheet->size = 8;
        sheet->height = 16;
        sheet->frames = {std::vector<uint8_t>(256, 1)};
        sheet->animations.assign(10, {0, 0, 0, 0});
        RoomEntities::Data data;
        data.behaviours = MakeBehaviours();
        data.types = types;
        data.rules = rules;
        data.sheets = [sheet](uint8_t id) { return id == SPRITE ? sheet : nullptr; };
        data.log = [](const std::string& message) { logs.push_back(message); };
        return data;
    }

    PhysicsRules MakePhysics()
    {
        PhysicsRules physics;
        physics.player_size = 8;
        physics.player_height = 31;
        physics.fall_steps = {1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
        physics.flat_top_sprite = 28;
        physics.non_hostile_test_blocks_permanent = true;
        physics.overlapping_player_moves = PhysicsRules::OverlappingMoves::TEST_NON_HOSTILE;
        return physics;
    }

    constexpr uint16_t LIFE_STOCK = 62;
    std::shared_ptr<GameState> MakeState()
    {
        GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, LIFE_STOCK, 0x100, 0x100};
        auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 1; });
        state->health = state->max_health = 0x3FF;
        return state;
    }

    // A flat room of 20x20 cells (map cells 12-31) at height 0, walled at height 2 round its edge; its
    // layers over the same cells, each block word saying where it is (foreground $1yxx, background
    // $2yxx... as (y << 6 | x)); and its tile swaps:
    // - trigger 0: blocks (13, 13)-(14, 14) onto (20, 20), and the wall cell (12, 12) onto the
    //   heightmap's cell swap_cell;
    // - trigger 1: mode 2, a column of 3 from (14, 15) onto (24, 15); trigger 2: mode 1, a row of
    //   2 from (14, 16) onto (24, 22); trigger 31: block (15, 15) onto (26, 26).
    constexpr int ROOM_CELLS = 20;
    constexpr uint16_t WALL = 0x0200;
    uint16_t Block(bool background, int x, int y) { return static_cast<uint16_t>((background ? 0x2000 : 0x1000) | y << 6 | x); }
    RoomGraphics MakeRoom(int swap_x = 18, int swap_y = 18)
    {
        RoomGraphics room;
        room.info.index = room.info.original = 1;
        room.info.name = "Test";
        room.map.left = room.map.top = RoomMap::HEIGHTMAP_OFFSET;
        room.map.width = room.map.height = ROOM_CELLS;
        for (int y = 0; y < ROOM_CELLS; ++y)
        {
            for (int x = 0; x < ROOM_CELLS; ++x)
            {
                room.map.foreground.push_back(Block(false, x + 12, y + 12));
                room.map.background.push_back(Block(true, x + 12, y + 12));
            }
        }
        room.map.heightmap_width = room.map.heightmap_height = ROOM_CELLS;
        room.map.heightmap.assign(ROOM_CELLS * ROOM_CELLS, 0);
        for (int i = 0; i < ROOM_CELLS; ++i)
        {
            room.map.heightmap[i] = room.map.heightmap[(ROOM_CELLS - 1) * ROOM_CELLS + i] = WALL;
            room.map.heightmap[i * ROOM_CELLS] = room.map.heightmap[i * ROOM_CELLS + ROOM_CELLS - 1] = WALL;
        }
        const auto add = [&room](uint8_t trigger, RoomTileSwap::Mode mode, RoomTileSwap::Copy map, RoomTileSwap::Copy heightmap)
        {
            RoomTileSwap swap;
            swap.trigger = trigger;
            swap.mode = mode;
            swap.map = map;
            swap.heightmap = heightmap;
            room.tile_swaps.push_back(swap);
        };
        add(0, RoomTileSwap::Mode::FLOOR, {13, 13, 20, 20, 2, 2}, {12, 12, swap_x, swap_y, 1, 1});
        add(1, RoomTileSwap::Mode::WALL_NW, {14, 15, 24, 15, 3, 1}, {12, 12, 12, 12, 0, 0});
        add(2, RoomTileSwap::Mode::WALL_NE, {14, 16, 24, 22, 2, 1}, {12, 12, 12, 12, 0, 0});
        add(31, RoomTileSwap::Mode::FLOOR, {15, 15, 26, 26, 1, 1}, {12, 12, 12, 12, 0, 0});
        return room;
    }
    uint16_t Fg(const RoomMap& map, int x, int y) { return map.foreground[static_cast<std::size_t>((y - map.top) * map.width + x - map.left)]; }
    uint16_t Bg(const RoomMap& map, int x, int y) { return map.background[static_cast<std::size_t>((y - map.top) * map.width + x - map.left)]; }

    RoomEntity MakeEntity(int x, int y, uint16_t behaviour, bool no_rotate = false)
    {
        RoomEntity entity;
        entity.type = TYPE;
        entity.position = EntityPosition{x, y, 8, 8, 0, Facing::NORTH_EAST};
        entity.behaviour = behaviour;
        entity.speed = 1;
        entity.no_pickup = true;
        entity.no_gravity = true;
        entity.no_rotate = no_rotate;
        return entity;
    }

    const EntityPosition PLAYER{29, 29, 8, 8, 0, Facing::SOUTH_WEST};

    struct Session
    {
        std::shared_ptr<GameState> state;
        RoomSession session;
        explicit Session(RoomGraphics room, std::shared_ptr<GameState> state_in = MakeState(), const EntityPosition& player = PLAYER)
            : state(std::move(state_in)),
              session([](uint16_t) { return MakeRoom(); }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData(), state)
        {
            session.Enter(std::move(room), player);
        }
        const BehaviourState& State(std::size_t k) const { return session.GetBehaviours().GetEntities().at(k).state; }
        const SpriteBody& Body(std::size_t k) const { return session.GetBodies().at(k + 1); }
        const RoomEntities::Entity& Entity(std::size_t k) const { return session.GetEntities().GetEntities().at(k); }
        const RoomMap& Map() const { return session.GetRoom()->map; }
        uint32_t Start(uint16_t script) const
        {
            static const auto data = MakeBehaviours();
            return data->program.GetScriptStart(script);
        }
        void Tick(int frames = 1, const Joypad& pad = {})
        {
            for (int i = 0; i < frames; ++i)
            {
                session.OnTick(pad);
            }
        }
    };

    void CheckFlags()
    {
        // The chain runs in one tick: the wait passes at once, each moves on into the next
        {
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(20, 20, FLAG_CHAIN));
            Session s(std::move(room));
            CHECK(!s.state->flags.IsSet(10) && !s.state->flags.IsSet(11));
            s.Tick();
            CHECK(s.state->flags.IsSet(10));
            // Byte 1, bit 11: bit 11 mod 8 (bset on memory), flag 11
            CHECK(s.state->flags.IsSet(11));
            CHECK_EQ(s.State(0).ptr, s.Start(FLAG_CHAIN) + 12);
            CHECK_EQ(s.State(0).cmd, PAUSE);
            CHECK(s.State(0).stopped == Stop::NONE);
        }
        // ClearFlag
        {
            auto state = MakeState();
            state->flags.Set(10);
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(20, 20, CLEAR_10));
            Session s(std::move(room), state);
            s.Tick();
            CHECK(!state->flags.IsSet(10));
            CHECK_EQ(s.State(0).ptr, s.Start(CLEAR_10) + 3);
        }
        // The flags a script's flag commands name (BehaviourProgram::GetScriptFlags, for the debug
        // keys): in order, repeats kept, the bit mod 8; none in a script without flag commands
        {
            const auto data = MakeBehaviours();
            CHECK((data->program.GetScriptFlags(FLAG_CHAIN) == std::vector<uint16_t>{10, 10, 10, 11}));
            CHECK((data->program.GetScriptFlags(STATE_LOOP) == std::vector<uint16_t>{40}));
            CHECK(data->program.GetScriptFlags(SWITCH).empty());
        }
        // A wait stays on its record, tick after tick, until the flag is set; then on in that tick
        {
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(20, 20, WAIT_24));
            Session s(std::move(room));
            s.Tick(5);
            CHECK_EQ(s.State(0).ptr, s.Start(WAIT_24));
            CHECK_EQ(s.State(0).cmd, WAIT_SET);
            s.state->flags.Set(24);
            s.Tick();
            CHECK_EQ(s.State(0).ptr, s.Start(WAIT_24) + 3);
        }
        // Slot order: slot 2 sets flag 32; slot 3, after it, sees it that tick; slot 1 the next
        {
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(16, 16, WAIT_32));
            room.entities.push_back(MakeEntity(20, 16, SET_32));
            room.entities.push_back(MakeEntity(24, 16, WAIT_32));
            Session s(std::move(room));
            s.Tick();
            CHECK(s.state->flags.IsSet(32));
            CHECK_EQ(s.State(0).ptr, s.Start(WAIT_32));
            CHECK_EQ(s.State(2).ptr, s.Start(WAIT_32) + 3);
            s.Tick();
            CHECK_EQ(s.State(0).ptr, s.Start(WAIT_32) + 3);
        }
        // Past the state's 512 flags (the archive refuses such a script; one made by hand): the
        // write is dropped and the read is clear, each logged once
        {
            logs.clear();
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(16, 16, PAST_FLAGS));
            room.entities.push_back(MakeEntity(20, 16, WAIT_CLEAR_513));
            Session s(std::move(room));
            const FlagSet before = s.state->flags;
            s.Tick(3);
            CHECK(s.state->flags == before);
            CHECK_EQ(s.State(0).ptr, s.Start(PAST_FLAGS) + 3);
            CHECK_EQ(s.State(1).ptr, s.Start(WAIT_CLEAR_513) + 3);
            CHECK_EQ(CountLogs("sets flag 512, past the game's 512 flags"), 1u);
            CHECK_EQ(CountLogs("reads flag 513, past the game's 512 flags"), 1u);
        }
        // With no state, every flag reads clear and writes are dropped
        {
            logs.clear();
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(16, 16, FLAG_CHAIN));
            Session s(std::move(room), nullptr);
            s.Tick(2);
            // WaitForFlagClear passes, SetFlag drops, WaitForFlagSet waits
            CHECK_EQ(s.State(0).ptr, s.Start(FLAG_CHAIN) + 6);
            CHECK_EQ(CountLogs("with no game state"), 2u);
        }
    }

    void CheckSwitches()
    {
        for (const bool no_rotate : {false, true})
        {
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(20, 20, SWITCH, no_rotate));
            Session s(std::move(room));
            CHECK(s.Body(0).facing == SpriteBody::FACING_NE);
            CHECK_EQ(s.Entity(0).pose.animation, 0u);
            s.Tick();
            // Facing SW, posed for it (towards the camera), a no-rotate sprite too: RefreshSpriteFacing
            // marks its frame dirty, and UpdateSpriteFrame's _resetFrame poses it for its facing
            // before it tests IF_NO_ROTATE (spriteanimation.asm, _chkAction); the sound once; on
            // into the Pause in the same tick
            CHECK(s.Body(0).facing == SpriteBody::FACING_SW);
            CHECK_EQ(s.Entity(0).pose.animation, 1u);
            CHECK(!s.Entity(0).pose.hflip);
            const RoomSession::Events& events = s.session.GetEvents();
            CHECK_EQ(events.script_sound_count, 1u);
            CHECK(events.sounds.size() == events.script_sounds_at + 1 && events.sounds.back() == SWITCH_SOUND);
            CHECK_EQ(s.State(0).ptr, s.Start(SWITCH) + 1);
            CHECK_EQ(s.State(0).cmd, PAUSE);
            // The Pause's 5 ticks (the one it started in counted), then ResetSwitch: NE, no sound
            s.Tick(4);
            CHECK(s.Body(0).facing == SpriteBody::FACING_SW);
            s.Tick();
            CHECK(s.Body(0).facing == SpriteBody::FACING_NE);
            CHECK_EQ(s.Entity(0).pose.animation, 0u);
            CHECK_EQ(s.session.GetEvents().script_sound_count, 0u);
            CHECK_EQ(s.State(0).ptr, s.Start(SWITCH) + 4);
        }
    }

    void CheckTileSwaps()
    {
        // Trigger 0: the layers' and the heightmap's cells before and after, at once
        {
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(16, 16, SWAP_0));
            Session s(std::move(room));
            const RoomMap before = s.Map();
            CHECK_EQ(Fg(before, 20, 20), Block(false, 20, 20));
            CHECK_EQ(before.GetHeightmapCell(18, 18), 0);
            s.Tick();
            const RoomMap& after = s.Map();
            for (const auto& [x, y] : {std::pair{0, 0}, {1, 0}, {0, 1}, {1, 1}})
            {
                CHECK_EQ(Fg(after, 20 + x, 20 + y), Block(false, 13 + x, 13 + y));
                CHECK_EQ(Bg(after, 20 + x, 20 + y), Block(true, 13 + x, 13 + y));
            }
            CHECK_EQ(Fg(after, 22, 20), Block(false, 22, 20));
            CHECK_EQ(after.GetHeightmapCell(18, 18), WALL);
            CHECK_EQ(after.GetHeightmapCell(19, 18), 0);
            const RoomSession::Events& events = s.session.GetEvents();
            CHECK(events.map_changed);
            CHECK(events.tile_swaps == std::vector<uint8_t>{0});
            CHECK_EQ(s.State(0).ptr, s.Start(SWAP_0) + 2);
            s.Tick();
            CHECK(!s.session.GetEvents().map_changed && s.session.GetEvents().tile_swaps.empty());
        }
        // Two in a tick, in order: mode 2's column and mode 1's row
        {
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(16, 16, SWAP_PAIR));
            Session s(std::move(room));
            s.Tick();
            CHECK(s.session.GetEvents().tile_swaps == (std::vector<uint8_t>{1, 2}));
            const RoomMap& map = s.Map();
            for (int i = 0; i < 3; ++i)
            {
                CHECK_EQ(Fg(map, 24, 15 + i), Block(false, 14, 15 + i));
                CHECK_EQ(Bg(map, 24, 16 + i), Block(true, 14, 16 + i));
            }
            for (int i = 0; i < 2; ++i)
            {
                CHECK_EQ(Fg(map, 25 + i, 22), Block(false, 15 + i, 16));
                CHECK_EQ(Bg(map, 24 + i, 22), Block(true, 14 + i, 16));
            }
        }
        // Params 0 and 32 both name trigger 31 (lsl.b #3, then LoadTileSwap's subi.b #8)
        {
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(16, 16, SWAP_ALIAS));
            Session s(std::move(room));
            s.Tick();
            CHECK(s.session.GetEvents().tile_swaps == std::vector<uint8_t>{31});
            CHECK_EQ(Fg(s.Map(), 26, 26), Block(false, 15, 15));
            s.Tick();
            CHECK(s.session.GetEvents().tile_swaps == std::vector<uint8_t>{31});
        }
        // A trigger the room hasn't: the game hangs; here the script waits on the record, logged once
        {
            logs.clear();
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(16, 16, SWAP_MISSING));
            Session s(std::move(room));
            const RoomMap before = s.Map();
            s.Tick(3);
            CHECK_EQ(s.State(0).ptr, s.Start(SWAP_MISSING));
            CHECK(s.Map().foreground == before.foreground && s.Map().heightmap == before.heightmap);
            CHECK_EQ(CountLogs("names tile swap 8, which the room hasn't"), 1u);
        }
    }

    // The player walks on the new heightmap from the frame after the swap: a cell raised to a wall
    // on their way stops them. (They move before UpdateEntities: frame 0's step still sees the old
    // map, and their step only looks at the cells its leading edge crosses into, so they start far
    // enough back for that to come later.)
    void CheckPlayerCollision()
    {
        const EntityPosition start{18, 18, 8, 14, 0, Facing::NORTH_EAST};
        const Joypad up{.up = true};
        // The first cell they get to on the flat, going up, within 24 frames
        int to_x = 18, to_y = 18;
        {
            RoomGraphics room = MakeRoom(28, 28);
            room.entities.push_back(MakeEntity(14, 14, HALT));
            Session s(std::move(room), MakeState(), start);
            for (int i = 0; i < 24 && to_x == 18 && to_y == 18; ++i)
            {
                s.Tick(1, up);
                to_x = s.session.GetPlayer().GetPosition().x;
                to_y = s.session.GetPlayer().GetPosition().y;
            }
            CHECK(std::abs(to_x - 18) + std::abs(to_y - 18) == 1);
        }
        // That cell a wall from frame 0 (the swap runs after the player's move): they stay in theirs
        RoomGraphics room = MakeRoom(to_x, to_y);
        room.entities.push_back(MakeEntity(14, 14, SWAP_0));
        Session s(std::move(room), MakeState(), start);
        s.Tick(24, up);
        CHECK_EQ(s.Map().GetHeightmapCell(to_x, to_y), WALL);
        CHECK_EQ(s.session.GetPlayer().GetPosition().x, 18);
        CHECK_EQ(s.session.GetPlayer().GetPosition().y, 18);
        CHECK(s.session.GetPlayer().GetPosition().sub_x == 8 && s.session.GetPlayer().GetPosition().sub_y == 8);
    }

    // A tick that never ends (SetFlag, TriggerTileSwap, back to the start) is undone: its flag and
    // its swap's cells put back, and tried again next tick
    void CheckLoopUndo()
    {
        logs.clear();
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(16, 16, STATE_LOOP));
        Session s(std::move(room));
        const RoomMap before = s.Map();
        s.Tick(2);
        CHECK(s.State(0).stopped == Stop::LOOP);
        CHECK(!s.state->flags.IsSet(40));
        CHECK(s.Map().foreground == before.foreground && s.Map().background == before.background && s.Map().heightmap == before.heightmap);
        CHECK(s.session.GetEvents().tile_swaps.empty() && !s.session.GetEvents().map_changed);
    }

    // The room's flags' swaps as it loads; the menu's close reloads its map: the scripts' swaps
    // undone, the flags' as they are now applied
    void CheckRoomLoadAndReload()
    {
        constexpr uint16_t FLAG = 0x40;
        RoomGraphics room = MakeRoom();
        room.tile_swap_flags.normal = {{FLAG, 1}};
        room.entities.push_back(MakeEntity(16, 16, SWAP_0));
        auto state = MakeState();
        Session s(room, state);
        // Flag clear: as the map is
        CHECK_EQ(Fg(s.Map(), 24, 15), Block(false, 24, 15));
        s.Tick();
        CHECK_EQ(Fg(s.Map(), 20, 20), Block(false, 13, 13));
        // Set now: no change until the room loads again
        state->flags.Set(FLAG);
        s.Tick();
        CHECK_EQ(Fg(s.Map(), 24, 15), Block(false, 24, 15));
        // The menu: opened with Start, closed; the room's map reloaded as it closes
        s.Tick(1, Joypad{.start = true});
        while (!s.session.InMenu())
        {
            s.Tick();
        }
        s.session.CloseMenu();
        s.Tick();
        CHECK(s.session.GetEvents().map_changed);
        CHECK_EQ(Fg(s.Map(), 20, 20), Block(false, 20, 20));
        CHECK_EQ(s.Map().GetHeightmapCell(18, 18), 0);
        CHECK_EQ(Fg(s.Map(), 24, 15), Block(false, 14, 15));
        // Entered again with the flag set: applied as it loads
        Session again(room, state);
        CHECK_EQ(Fg(again.Map(), 24, 15), Block(false, 14, 15));
    }
}

int main()
{
    CheckFlags();
    CheckSwitches();
    CheckTileSwaps();
    CheckPlayerCollision();
    CheckLoopUndo();
    CheckRoomLoadAndReload();
    std::printf("state_commands_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
