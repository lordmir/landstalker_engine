// entity_behaviours_test: the room's entities running their behaviour scripts (src/EntityBehaviours)
// in the game's frame (RoomSession), on hand-made rooms and scripts. Needs no ROM or archive.
// - the handlers are bound by command name, whatever the command bytes (these scripts' bytes aren't
//   the game's);
// - each entity loads its script as the room loads: the phase stagger, counted in room order over
//   the entities that load the stagger script; an item whose behaviour's low byte is 0 the item
//   script; a script of Pause 0 halts at once (its word 0);
// - commands that run on chain within a tick (an immediate turn into a move); a goto loop ends the
//   tick, and is tried again the next; a command the engine doesn't run yet stops the script for
//   good, logged once however many entities reach it; frozen, nothing runs;
// - the same-tick guard: a loop that turns until a way is free finds it in the tick; one that never
//   ends the tick (boxed in, or a MoveTimed 1 and a goto, or random turns) is undone, the entity
//   standing and the random numbers as they were, logged once; a script that goes on out of the
//   program, before it or past it, or a behaviour the program hasn't, stops there, logged;
// - an item whose behaviour's low byte is 0 runs its own when the item rule is 0;
// - DisableRotation keeps a turn from resetting the pose, UpdateSpriteFacing resets it; a record
//   size liblandstalker gives that isn't the handler's leaves the command unrun, logged;
// - a hostile entity's step into the player queues its hit ($40 | its facing); a rider on
//   MoveToTargetPosition is carried through the player, any other is stopped by them;
// - scripts don't run during an effect, the menu or a room change, but on the rest of the frame
//   after them, once; a room change loads the new room's scripts; the dialogue's hold counts frames
//   and moves the random numbers on, and a Start held through it doesn't open the menu;
// - an entity spawned in a pose its sheet lacks still animates;
// - in a room over 128 cells across, a step's cell and ground are right past cell 127;
// - MoveRelative's blocked steps don't count, MoveUntilCollision moves on when one is blocked,
//   MoveNoClip goes through walls, MoveRandomTime's count is the game's draw;
// - a hostile entity whose type has enemy AI stands; one whose type hasn't runs its script;
// - a pit parks an entity with gravity that walks onto it, out of the room and not shown;
// - a walking entity carries an entity and the player standing on it, which turn nowhere;
// - the walk cycle's frames and phase;
// - the 20th entity of a room runs its script as the first does (no 15-entity cap);
// - the vertical commands: MoveUp/DownRelative and MoveUpTimed (a step into a sprite undone, and
//   counted or not), Jump (begun the next frame) and Enable/DisableGravity (in mid-air, the fall's
//   count kept), MoveUp/DownUntilCollision (a sprite overhead; the floor, through 0, or a sprite
//   underneath), MoveUp/DownAbsolute, MoveToZ/XYPosImmediate, ResetToInitParams (back as it
//   spawned; hidden while its spawn is taken), MoveUpToInitPos (rising through a sprite), a hostile
//   sprite's step into the player (the pending hit $80; none for one that isn't hostile, or into
//   another sprite), a step through z 0 or $FFFF (IF_NO_DRAW), a Speed of 0 (nothing moved or
//   counted), a blocked MoveUpAbsolute, a sink past a ledge above it, ResetToInitParams' flip and
//   animation restart and its spawn not free (a sprite, a barrier or a floor above it), the spawn of
//   an entity the flag tables hid, and the player and a sprite riding a sprite up and down;
// - a tick the same-tick guard undoes gives back the speeds SetEntitySpeed gave other sprites.
// Exits 1 if a check fails.
#include "../collision/Check.h"
#include "../collision/PlaybackFixture.h"

#include "RoomSession.h"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using Stop = BehaviourState::Stop;

    constexpr uint16_t TYPE = 1;
    constexpr uint16_t ENEMY_TYPE = 2;
    constexpr uint16_t ITEM_TYPE = 0xC0;
    constexpr uint8_t SPRITE = 1;
    constexpr int HEIGHT = 16;

    // Command bytes made up for these scripts, none the game's (but Pause's 0: a word of 0 halts),
    // and their records' sizes as liblandstalker gives them
    enum Cmd : uint8_t
    {
        PAUSE = 0x00,
        MOVE_TIMED = 0x31,
        TURN_CW = 0x32,
        SET_DIR_SW = 0x33,
        MOVE_RELATIVE = 0x34,
        GOTO = 0x35,
        MOVE_UNTIL_COLLISION = 0x36,
        TURN_RANDOM = 0x37,
        TURN_CW_IMMEDIATE = 0x38,
        SET_SPEED_1 = 0x39,
        SET_SPEED_2 = 0x3A,
        TURN_180 = 0x3B,
        MOVE_RANDOM_TIME = 0x3C,
        MOVE_NO_CLIP = 0x3D,
        START_LO_CUTSCENE = 0x3E, // Not run yet
        TURN_NE_IMMEDIATE = 0x3F,
        TURN_NW_IMMEDIATE = 0x40,
        TURN_RANDOM_IMMEDIATE = 0x41,
        DISABLE_ROTATION = 0x42,
        UPDATE_SPRITE_FACING = 0x43,
        MOVE_TO_TARGET = 0x44,
        JUMP = 0x45,
        ENABLE_GRAVITY = 0x46,
        DISABLE_GRAVITY = 0x47,
        MOVE_UP_RELATIVE = 0x48,
        MOVE_DOWN_RELATIVE = 0x49,
        MOVE_UP_TIMED = 0x4A,
        MOVE_UP_ABSOLUTE = 0x4B,
        MOVE_DOWN_ABSOLUTE = 0x4C,
        MOVE_UP_UNTIL_COLLISION = 0x4D,
        MOVE_DOWN_UNTIL_COLLISION = 0x4E,
        MOVE_TO_XY = 0x4F,
        MOVE_TO_Z = 0x50,
        RESET_TO_INIT = 0x51,
        MOVE_UP_TO_INIT = 0x52,
        SET_TARGET = 0x53,
        SET_ENTITY_SPEED = 0x54,
    };
    BehaviourProgram::Commands MakeCommands()
    {
        BehaviourProgram::Commands c;
        c[PAUSE] = BehaviourProgram::Command{"Pause", 2, 0};
        c[MOVE_TIMED] = BehaviourProgram::Command{"MoveTimed", 2, 0};
        c[TURN_CW] = BehaviourProgram::Command{"TurnCW", 1, 0};
        c[SET_DIR_SW] = BehaviourProgram::Command{"SetDirSW", 1, 0};
        c[MOVE_RELATIVE] = BehaviourProgram::Command{"MoveRelative", 2, 0};
        c[GOTO] = BehaviourProgram::Command{"GoToInstruction", 2, 1};
        c[MOVE_UNTIL_COLLISION] = BehaviourProgram::Command{"MoveUntilCollision", 1, 0};
        c[TURN_RANDOM] = BehaviourProgram::Command{"TurnRandom", 1, 0};
        c[TURN_CW_IMMEDIATE] = BehaviourProgram::Command{"TurnCWImmediate", 1, 0};
        c[SET_SPEED_1] = BehaviourProgram::Command{"SetSpeed1", 1, 0};
        c[SET_SPEED_2] = BehaviourProgram::Command{"SetSpeed2", 1, 0};
        c[TURN_180] = BehaviourProgram::Command{"Turn180", 1, 0};
        c[MOVE_RANDOM_TIME] = BehaviourProgram::Command{"MoveRandomTime", 3, 0};
        c[MOVE_NO_CLIP] = BehaviourProgram::Command{"MoveNoClip", 2, 0};
        c[START_LO_CUTSCENE] = BehaviourProgram::Command{"StartLoCutscene", 2, 0};
        c[TURN_NE_IMMEDIATE] = BehaviourProgram::Command{"TurnNEImmediate", 1, 0};
        c[TURN_NW_IMMEDIATE] = BehaviourProgram::Command{"TurnNWImmediate", 1, 0};
        c[TURN_RANDOM_IMMEDIATE] = BehaviourProgram::Command{"TurnRandomImmediate", 1, 0};
        c[DISABLE_ROTATION] = BehaviourProgram::Command{"DisableRotation", 1, 0};
        c[UPDATE_SPRITE_FACING] = BehaviourProgram::Command{"UpdateSpriteFacing", 1, 0};
        c[MOVE_TO_TARGET] = BehaviourProgram::Command{"MoveToTargetPosition", 1, 0};
        c[JUMP] = BehaviourProgram::Command{"Jump", 1, 0};
        c[ENABLE_GRAVITY] = BehaviourProgram::Command{"EnableGravity", 1, 0};
        c[DISABLE_GRAVITY] = BehaviourProgram::Command{"DisableGravity", 1, 0};
        c[MOVE_UP_RELATIVE] = BehaviourProgram::Command{"MoveUpRelative", 2, 0};
        c[MOVE_DOWN_RELATIVE] = BehaviourProgram::Command{"MoveDownRelative", 2, 0};
        c[MOVE_UP_TIMED] = BehaviourProgram::Command{"MoveUpTimed", 2, 0};
        c[MOVE_UP_ABSOLUTE] = BehaviourProgram::Command{"MoveUpAbsolute", 2, 0};
        c[MOVE_DOWN_ABSOLUTE] = BehaviourProgram::Command{"MoveDownAbsolute", 2, 0};
        c[MOVE_UP_UNTIL_COLLISION] = BehaviourProgram::Command{"MoveUpUntilCollision", 1, 0};
        c[MOVE_DOWN_UNTIL_COLLISION] = BehaviourProgram::Command{"MoveDownUntilCollision", 1, 0};
        c[MOVE_TO_XY] = BehaviourProgram::Command{"MoveToXYPosImmediate", 3, 0};
        c[MOVE_TO_Z] = BehaviourProgram::Command{"MoveToZPosImmediate", 2, 0};
        c[RESET_TO_INIT] = BehaviourProgram::Command{"ResetToInitParams", 1, 0};
        c[MOVE_UP_TO_INIT] = BehaviourProgram::Command{"MoveUpToInitPos", 1, 0};
        c[SET_TARGET] = BehaviourProgram::Command{"SetTargetPosition", 5, 0};
        c[SET_ENTITY_SPEED] = BehaviourProgram::Command{"SetEntitySpeed", 3, 0};
        return c;
    }

    // The scripts, by id
    enum Script : uint16_t
    {
        HALT,          // Pause 0
        STAGGERED,     // MoveTimed 16, Pause 64, TurnRandom, Goto 0
        CHAIN,         // TurnCWImmediate, MoveTimed 2, Pause 0
        LOOP,          // Goto itself
        UNSUPPORTED,   // StartLoCutscene 1
        WALL_WALK,     // SetSpeed2, MoveRelative 40, Pause 0
        UNTIL_WALL,    // SetSpeed2, MoveUntilCollision, Turn180, Pause 0
        RANDOM_TIME,   // MoveRandomTime range 9 base 20, Pause 0
        NO_CLIP,       // SetSpeed2, MoveNoClip 40, Pause 0
        WAIT,          // Pause 200, Pause 0
        SHUTTLE,       // SetSpeed2, MoveRelative 8, Turn180, Goto 1
        ITEM,          // SetDirSW, Pause 0
        WALK_NE,       // SetSpeed1, MoveTimed 0 (256 steps)
        UNTIL_FREE,    // MoveUntilCollision, TurnCWImmediate, Goto 1
        TIMED_LOOP,    // MoveTimed 1, Goto 1
        RANDOM_LOOP,   // TurnRandomImmediate, Goto 1
        ROTATION,      // DisableRotation, TurnCW, UpdateSpriteFacing, Pause 0
        TO_TARGET,     // SetTargetPosition $7F00 $0148 (far south-east, its own y), MoveToTargetPosition
        UP_DOWN,       // SetSpeed2, MoveUpRelative 4, MoveDownRelative 4, Pause 0
        UP_TIMED,      // SetSpeed2, MoveUpTimed 4, Pause 0
        JUMP_HALT,     // Jump, Pause 0
        GRAVITY,       // Pause 3, EnableGravity, Pause 2, DisableGravity, Pause 0
        UNTIL_UP_DOWN, // SetSpeed2, MoveUpUntilCollision, MoveDownUntilCollision, Pause 0
        UNTIL_DOWN,    // SetSpeed2, MoveDownUntilCollision, Pause 200, Pause 0
        ABSOLUTE,      // SetSpeed2, MoveUpAbsolute 7, MoveDownAbsolute 3, MoveToZPosImmediate 40,
                       // MoveToXYPosImmediate 22 21, Pause 0
        RESET_AWAY,    // SetSpeed2, MoveRelative 4, TurnCWImmediate, MoveUpRelative 2, ResetToInitParams,
                       // Pause 0
        RESET_BLOCKED, // SetSpeed2, MoveRelative 8, ResetToInitParams, Pause 0
        BLOCKER,       // SetSpeed2, MoveRelative 8, Pause 10, Turn180, MoveRelative 8, Pause 0
        DOWN_AND_BACK, // MoveDownUntilCollision, MoveUpToInitPos, Pause 0
        SINK_THROUGH,  // MoveToZPosImmediate 0, MoveUpToInitPos, Pause 0
        CRUSH,         // SetSpeed2, MoveDownRelative 20, Pause 0
        BELOW_ZERO,    // MoveDownRelative 1, Pause 0
        TURN_RESET,    // TurnNEImmediate, Pause 1, ResetToInitParams, Pause 0
        IDLE_RESET,    // TurnNEImmediate, Pause 70, ResetToInitParams, Pause 0
        UP_ONE,        // MoveUpRelative 1, Pause 0
        UP_TO_40,      // SetSpeed2, MoveUpAbsolute 40, Pause 0
        SPEED_LOOP,    // SetEntitySpeed 1 8 (room slot 1), Goto 0
        PAST_END,      // SetSpeed1, and on past the program's end (the last)
        SCRIPT_COUNT,
    };
    std::vector<std::vector<uint8_t>> MakeScripts()
    {
        std::vector<std::vector<uint8_t>> s(SCRIPT_COUNT);
        s[HALT] = {PAUSE, 0};
        s[STAGGERED] = {MOVE_TIMED, 16, PAUSE, 64, TURN_RANDOM, GOTO, static_cast<uint8_t>(-5)};
        s[CHAIN] = {TURN_CW_IMMEDIATE, MOVE_TIMED, 2, PAUSE, 0};
        s[LOOP] = {GOTO, 0};
        s[UNSUPPORTED] = {START_LO_CUTSCENE, 1};
        s[WALL_WALK] = {SET_SPEED_2, MOVE_RELATIVE, 40, PAUSE, 0};
        s[UNTIL_WALL] = {SET_SPEED_2, MOVE_UNTIL_COLLISION, TURN_180, PAUSE, 0};
        s[RANDOM_TIME] = {MOVE_RANDOM_TIME, 9, 20, PAUSE, 0};
        s[NO_CLIP] = {SET_SPEED_2, MOVE_NO_CLIP, 40, PAUSE, 0};
        s[WAIT] = {PAUSE, 200, PAUSE, 0};
        s[SHUTTLE] = {SET_SPEED_2, MOVE_RELATIVE, 8, TURN_180, GOTO, static_cast<uint8_t>(-3)};
        s[ITEM] = {SET_DIR_SW, PAUSE, 0};
        s[WALK_NE] = {SET_SPEED_1, MOVE_TIMED, 0};
        s[UNTIL_FREE] = {MOVE_UNTIL_COLLISION, TURN_CW_IMMEDIATE, GOTO, static_cast<uint8_t>(-2)};
        s[TIMED_LOOP] = {MOVE_TIMED, 1, GOTO, static_cast<uint8_t>(-2)};
        s[RANDOM_LOOP] = {TURN_RANDOM_IMMEDIATE, GOTO, static_cast<uint8_t>(-1)};
        s[ROTATION] = {DISABLE_ROTATION, TURN_CW, UPDATE_SPRITE_FACING, PAUSE, 0};
        s[TO_TARGET] = {SET_TARGET, 0x7F, 0x00, 0x01, 0x48, MOVE_TO_TARGET};
        s[UP_DOWN] = {SET_SPEED_2, MOVE_UP_RELATIVE, 4, MOVE_DOWN_RELATIVE, 4, PAUSE, 0};
        s[UP_TIMED] = {SET_SPEED_2, MOVE_UP_TIMED, 4, PAUSE, 0};
        s[JUMP_HALT] = {JUMP, PAUSE, 0};
        s[GRAVITY] = {PAUSE, 3, ENABLE_GRAVITY, PAUSE, 2, DISABLE_GRAVITY, PAUSE, 0};
        s[UNTIL_UP_DOWN] = {SET_SPEED_2, MOVE_UP_UNTIL_COLLISION, MOVE_DOWN_UNTIL_COLLISION, PAUSE, 0};
        s[UNTIL_DOWN] = {SET_SPEED_2, MOVE_DOWN_UNTIL_COLLISION, PAUSE, 200, PAUSE, 0};
        s[ABSOLUTE] = {SET_SPEED_2, MOVE_UP_ABSOLUTE, 7, MOVE_DOWN_ABSOLUTE, 3, MOVE_TO_Z, 40, MOVE_TO_XY, 22, 21, PAUSE, 0};
        s[RESET_AWAY] = {SET_SPEED_2, MOVE_RELATIVE, 4, TURN_CW_IMMEDIATE, MOVE_UP_RELATIVE, 2, RESET_TO_INIT, PAUSE, 0};
        s[RESET_BLOCKED] = {SET_SPEED_2, MOVE_RELATIVE, 8, RESET_TO_INIT, PAUSE, 0};
        s[BLOCKER] = {SET_SPEED_2, MOVE_RELATIVE, 8, PAUSE, 10, TURN_180, MOVE_RELATIVE, 8, PAUSE, 0};
        s[DOWN_AND_BACK] = {MOVE_DOWN_UNTIL_COLLISION, MOVE_UP_TO_INIT, PAUSE, 0};
        s[SINK_THROUGH] = {MOVE_TO_Z, 0, MOVE_UP_TO_INIT, PAUSE, 0};
        s[CRUSH] = {SET_SPEED_2, MOVE_DOWN_RELATIVE, 20, PAUSE, 0};
        s[BELOW_ZERO] = {MOVE_DOWN_RELATIVE, 1, PAUSE, 0};
        s[TURN_RESET] = {TURN_NE_IMMEDIATE, PAUSE, 1, RESET_TO_INIT, PAUSE, 0};
        s[IDLE_RESET] = {TURN_NE_IMMEDIATE, PAUSE, 70, RESET_TO_INIT, PAUSE, 0};
        s[UP_ONE] = {MOVE_UP_RELATIVE, 1, PAUSE, 0};
        s[UP_TO_40] = {SET_SPEED_2, MOVE_UP_ABSOLUTE, 40, PAUSE, 0};
        s[SPEED_LOOP] = {SET_ENTITY_SPEED, 1, 8, GOTO, static_cast<uint8_t>(-3)};
        s[PAST_END] = {SET_SPEED_1};
        return s;
    }
    constexpr uint8_t STAGGER_STEP = 5;
    constexpr uint8_t STAGGER_MASK = 0x0F;

    std::shared_ptr<BehaviourData> MakeBehaviours(uint16_t item_behaviour = ITEM)
    {
        std::vector<std::size_t> lengths;
        std::vector<uint8_t> bytes;
        for (const auto& script : MakeScripts())
        {
            lengths.push_back(script.size());
            bytes.insert(bytes.end(), script.begin(), script.end());
        }
        BehaviourSpawnRules spawn;
        spawn.item_behaviour = item_behaviour;
        spawn.stagger_behaviour = STAGGERED;
        spawn.stagger_step = STAGGER_STEP;
        spawn.stagger_mask = STAGGER_MASK;
        return std::make_shared<BehaviourData>(
            BehaviourData{BehaviourProgram(lengths, bytes, MakeCommands()), spawn, {static_cast<uint8_t>(ENEMY_TYPE)}});
    }

    std::vector<std::string> logs;

    // A sprite whose sheet has a single animation and never rotates: an entity facing the camera
    // spawns in a pose it lacks (its second animation), but walks in its first
    constexpr uint8_t ONE_ANIMATION_SPRITE = 2;
    constexpr uint16_t ONE_ANIMATION_TYPE = 3;
    // A sprite as SPRITE, but its sheet cycles two idle frames (ANIM_ONE_IDLE_FRAME clear)
    constexpr uint8_t IDLE_CYCLE_SPRITE = 3;
    constexpr uint16_t IDLE_CYCLE_TYPE = 4;

    RoomEntities::Data MakeEntityData(uint16_t item_behaviour = ITEM)
    {
        auto types = std::make_shared<EntityTypes>();
        (*types)[TYPE] = EntityType{"Walker", SPRITE, {}, {}, 0, {}, {}};
        (*types)[ONE_ANIMATION_TYPE] = EntityType{"Crate", ONE_ANIMATION_SPRITE, {}, {}, 0, {}, {}};
        (*types)[IDLE_CYCLE_TYPE] = EntityType{"Idler", IDLE_CYCLE_SPRITE, {}, {}, 0, {}, {}};
        (*types)[ENEMY_TYPE] = EntityType{"Enemy", SPRITE, {}, {}, 0, {}, {}};
        (*types)[ITEM_TYPE] = EntityType{"Item", SPRITE, {}, {}, 0, {}, {}};
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->first_item_type = ITEM_TYPE;
        rules->item_sprite = SPRITE;
        rules->speeds = {0, 1, 2, 4, 8, 0, 0, 0};
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = 16;
        sheet->origin_x = sheet->origin_y = 8;
        sheet->size = 8;
        sheet->height = HEIGHT;
        sheet->frames = {std::vector<uint8_t>(256, 1)};
        // Four walk frames in each animation
        sheet->animations.assign(10, {0, 0, 0, 0});
        auto single = std::make_shared<SpriteSheet>(*sheet);
        single->animations.assign(1, {0, 0, 0, 0});
        single->animation_flags = SpriteSheet::ANIM_NO_ROTATE;
        auto idler = std::make_shared<SpriteSheet>(*sheet);
        idler->animation_flags = 0;
        RoomEntities::Data data;
        data.behaviours = MakeBehaviours(item_behaviour);
        data.types = types;
        data.rules = rules;
        data.sheets = [sheet, single, idler](uint8_t id)
        {
            return id == SPRITE ? sheet : id == ONE_ANIMATION_SPRITE ? single : id == IDLE_CYCLE_SPRITE ? idler : nullptr;
        };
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

    // A flat room of 20x20 cells (map cells 12-31) at height 0, walled at height 2 round its edge
    constexpr int ROOM_CELLS = 20;
    constexpr uint16_t WALL = 0x0200;
    RoomGraphics MakeRoom()
    {
        RoomGraphics room;
        room.info.index = room.info.original = 1;
        room.info.name = "Test";
        room.map.heightmap_width = room.map.heightmap_height = ROOM_CELLS;
        room.map.heightmap.assign(ROOM_CELLS * ROOM_CELLS, 0);
        for (int i = 0; i < ROOM_CELLS; ++i)
        {
            room.map.heightmap[i] = room.map.heightmap[(ROOM_CELLS - 1) * ROOM_CELLS + i] = WALL;
            room.map.heightmap[i * ROOM_CELLS] = room.map.heightmap[i * ROOM_CELLS + ROOM_CELLS - 1] = WALL;
        }
        return room;
    }
    void SetCell(RoomGraphics& room, int x, int y, uint16_t word)
    {
        room.map.heightmap[(y - RoomMap::HEIGHTMAP_OFFSET) * ROOM_CELLS + (x - RoomMap::HEIGHTMAP_OFFSET)] = word;
    }

    // An entity with no gravity that can't be picked up (it may be turned and walked), at cell (x, y)
    RoomEntity MakeEntity(int x, int y, uint16_t behaviour, Facing facing = Facing::NORTH_EAST, int z = 0)
    {
        RoomEntity entity;
        entity.type = TYPE;
        entity.position = EntityPosition{x, y, 8, 8, z, facing};
        entity.behaviour = behaviour;
        entity.speed = 1;
        entity.no_pickup = true;
        entity.no_gravity = true;
        return entity;
    }

    // The player in the room's far corner, out of every entity's way
    const EntityPosition PLAYER{29, 29, 8, 8, 0, Facing::SOUTH_WEST};

    struct Session
    {
        RoomSession session;
        explicit Session(RoomGraphics room, const EntityPosition& player = PLAYER,
                         RoomSession::RoomLoader loader = [](uint16_t) { return MakeRoom(); },
                         RoomEntities::Data data = MakeEntityData())
            : session(std::move(loader), MakePhysics(), MakeInputPlayback(), RoomMusic{}, std::move(data))
        {
            session.Enter(std::move(room), player);
        }
        const BehaviourState& State(std::size_t k) const { return session.GetBehaviours().GetEntities().at(k).state; }
        const SpriteBody& Body(std::size_t k) const { return session.GetBodies().at(k + 1); }
        const RoomEntities::Entity& Entity(std::size_t k) const { return session.GetEntities().GetEntities().at(k); }
        const BehaviourProgram& Program() const { return MakeBehavioursOnce()->program; }
        void Tick(int frames = 1, const Joypad& pad = {})
        {
            for (int i = 0; i < frames; ++i)
            {
                session.OnTick(pad);
            }
        }
        static std::shared_ptr<BehaviourData> MakeBehavioursOnce()
        {
            static const auto data = MakeBehaviours();
            return data;
        }
    };

    std::size_t CountLogs(const std::string& part)
    {
        std::size_t count = 0;
        for (const auto& message : logs)
        {
            count += message.find(part) != std::string::npos;
        }
        return count;
    }

    // The scripts load as the room does: the stagger, the item script, the halt
    void CheckSpawn()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(14, 14, STAGGERED));
        room.entities.push_back(MakeEntity(16, 14, HALT));
        room.entities.push_back(MakeEntity(18, 14, STAGGERED));
        RoomEntity item = MakeEntity(20, 14, 0x100); // Low byte 0: the item script
        item.type = ITEM_TYPE;
        room.entities.push_back(item);
        room.entities.push_back(MakeEntity(22, 14, STAGGERED));
        room.entities.push_back(MakeEntity(24, 14, STAGGERED));
        Session s(std::move(room));
        // 16 less 0, 5, 10, then 15, then (20 & $0F) 4
        CHECK_EQ(s.State(0).param, 16);
        CHECK_EQ(s.State(2).param, 11);
        CHECK_EQ(s.State(4).param, 6);
        CHECK_EQ(s.State(5).param, 1);
        CHECK_EQ(s.State(1).Word(), 0);
        CHECK_EQ(s.Body(1).behaviour_param, 0);
        CHECK_EQ(s.Body(0).behaviour_param, s.State(0).Word());
        CHECK_EQ(s.State(3).ptr, s.Program().GetScriptStart(ITEM));
        // The halted one never moves on; the staggered ones step for their counts, then pause
        s.Tick();
        CHECK_EQ(s.State(1).ptr, s.Program().GetScriptStart(HALT));
        CHECK_EQ(s.State(0).param, 15);
        CHECK_EQ(s.Body(0).centre_y, 14 * 16 + 8 - 1);
        CHECK(s.Body(3).facing == SpriteBody::FACING_SW);
        // Its count of 1 done in the first tick, on to Pause at once, which counts that tick too
        s.Tick(5);
        CHECK_EQ(s.State(5).cmd, PAUSE);
        CHECK_EQ(s.State(5).param, 64 - 6);
        CHECK_EQ(s.Body(5).centre_y, 14 * 16 + 8 - 1);
    }

    // An immediate turn runs on into the next command in the same tick; Pause ends one
    void CheckChain()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, CHAIN));
        Session s(std::move(room));
        const uint16_t x = s.Body(0).centre_x;
        s.Tick();
        // Turned clockwise to south-east, and a step that way
        CHECK(s.Body(0).facing == SpriteBody::FACING_SE);
        CHECK_EQ(s.Body(0).centre_x, x + 1);
        CHECK_EQ(s.State(0).cmd, MOVE_TIMED);
        CHECK_EQ(s.State(0).param, 1);
        CHECK(s.Entity(0).position.facing == Facing::SOUTH_EAST);
        s.Tick();
        // The count done: on to Pause 0 at once, which halts
        CHECK_EQ(s.Body(0).centre_x, x + 2);
        CHECK_EQ(s.State(0).ptr, s.Program().GetScriptStart(CHAIN) + 3);
        CHECK_EQ(s.State(0).Word(), 0);
        CHECK_EQ(s.Body(0).behaviour_param, 0);
        s.Tick(3);
        CHECK_EQ(s.Body(0).centre_x, x + 2);
    }

    // A goto loop ends the tick each tick; a command not run yet stops the script, logged once;
    // frozen, nothing runs
    void CheckStops()
    {
        logs.clear();
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(14, 14, LOOP));
        room.entities.push_back(MakeEntity(16, 14, UNSUPPORTED));
        room.entities.push_back(MakeEntity(18, 14, UNSUPPORTED));
        room.entities.push_back(MakeEntity(20, 14, STAGGERED));
        Session s(std::move(room));
        s.Tick();
        CHECK(s.State(0).stopped == Stop::LOOP);
        CHECK_EQ(s.State(0).ptr, s.Program().GetScriptStart(LOOP));
        CHECK(s.State(1).stopped == Stop::UNSUPPORTED && s.State(2).stopped == Stop::UNSUPPORTED);
        CHECK_EQ(s.State(1).ptr, s.Program().GetScriptStart(UNSUPPORTED));
        CHECK_EQ(s.State(1).cmd, START_LO_CUTSCENE);
        CHECK_EQ(CountLogs("doesn't run yet"), 1u);
        CHECK_EQ(CountLogs("loop"), 1u);
        // The entity after them still ran
        CHECK_EQ(s.State(3).param, 15);
        s.Tick();
        CHECK(s.State(0).stopped == Stop::LOOP);
        CHECK(s.State(1).stopped == Stop::UNSUPPORTED);
        CHECK_EQ(CountLogs("doesn't run yet"), 1u);
        CHECK_EQ(CountLogs("loop"), 1u);
        CHECK_EQ(s.State(3).param, 14);
        s.session.SetBehavioursFrozen(true);
        const uint16_t seed = s.session.GetRandom().GetSeed();
        s.Tick(3);
        CHECK_EQ(s.State(3).param, 14);
        CHECK_EQ(s.session.GetRandom().GetSeed(), static_cast<uint16_t>(seed + 3));
        s.session.SetBehavioursFrozen(false);
        s.Tick();
        CHECK_EQ(s.State(3).param, 13);
        CHECK(s.session.GetBehaviours().Describe(1).find("StartLoCutscene") != std::string::npos);
    }

    // Walls: MoveRelative's stopped steps don't count; MoveUntilCollision moves on once stopped;
    // MoveNoClip goes through
    void CheckWalls()
    {
        RoomGraphics room = MakeRoom();
        // Two cells from the north-east wall (row 12): its box's edge (half-size 7) reaches it after
        // 9 positions at y 14 * 16 + 8, at 2 a step
        room.entities.push_back(MakeEntity(14, 14, WALL_WALK));
        room.entities.push_back(MakeEntity(16, 14, UNTIL_WALL));
        room.entities.push_back(MakeEntity(18, 14, NO_CLIP));
        Session s(std::move(room));
        s.Tick(30);
        // Stopped at the wall, its count still going
        const uint16_t stopped = s.Body(0).centre_y;
        CHECK_EQ(stopped, s.Body(1).centre_y);
        CHECK(s.Body(0).box.y_start >= 13 * 16);
        CHECK_EQ(s.State(0).cmd, MOVE_RELATIVE);
        const uint8_t count = s.State(0).param;
        s.Tick(5);
        CHECK_EQ(s.State(0).param, count);
        CHECK_EQ(s.Body(0).centre_y, stopped);
        // Turned round, and halted
        CHECK(s.Body(1).facing == SpriteBody::FACING_SW);
        CHECK_EQ(s.State(1).Word(), 0);
        // Through the wall, 40 steps of 2
        CHECK_EQ(s.Body(2).centre_y, 14 * 16 + 8 - 2 * 35);
        s.Tick(10);
        CHECK_EQ(s.Body(2).centre_y, 14 * 16 + 8 - 2 * 40);
        CHECK_EQ(s.State(2).Word(), 0);
    }

    // MoveRandomTime: MoveTimed for base + 1 - the draw's ticks
    void CheckRandomTime()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, RANDOM_TIME));
        Session s(std::move(room));
        GameRandom random(s.session.GetRandom().GetSeed());
        const int drawn = random.Next(9);
        s.Tick();
        CHECK_EQ(s.State(0).cmd, MOVE_TIMED);
        CHECK_EQ(s.State(0).ptr, s.Program().GetScriptStart(RANDOM_TIME) + 1);
        CHECK_EQ(s.State(0).param, 20 + 1 - drawn - 1);
        CHECK_EQ(s.session.GetRandom().GetSeed(), static_cast<uint16_t>(random.GetSeed() + 1));
        s.Tick(20 - drawn);
        CHECK_EQ(s.State(0).Word(), 0);
        CHECK_EQ(s.Body(0).centre_y, 20 * 16 + 8 - (21 - drawn));
    }

    // Enemy AI: a hostile entity whose type has it stands; one that isn't hostile, or whose type
    // hasn't it, runs its script
    void CheckEnemyAi()
    {
        logs.clear();
        RoomGraphics room = MakeRoom();
        RoomEntity enemy = MakeEntity(14, 14, STAGGERED);
        enemy.type = ENEMY_TYPE;
        enemy.hostile = true;
        room.entities.push_back(enemy);
        enemy.hostile = false;
        enemy.position.x = 16;
        room.entities.push_back(enemy);
        RoomEntity hostile = MakeEntity(18, 14, STAGGERED);
        hostile.hostile = true;
        room.entities.push_back(hostile);
        Session s(std::move(room));
        s.Tick(2);
        CHECK_EQ(s.State(0).param, 16);
        CHECK_EQ(s.State(1).param, 11 - 2);
        CHECK_EQ(s.State(2).param, 6 - 2);
        CHECK_EQ(CountLogs("enemy AI"), 1u);
    }

    // A pit parks an entity with gravity as it stands on its floor
    void CheckPit()
    {
        RoomGraphics room = MakeRoom();
        constexpr uint16_t PIT = 0x0007;
        SetCell(room, 20, 18, PIT);
        RoomEntity walker = MakeEntity(20, 20, WALL_WALK);
        walker.no_gravity = false;
        room.entities.push_back(walker);
        // The player near enough for it to be on the game's screen
        Session s(std::move(room), EntityPosition{23, 19, 8, 8, 0, Facing::SOUTH_WEST});
        CHECK(!(s.Body(0).fall_rate & SpriteBody::FALL_RATE_NO_GRAVITY));
        // Into the pit's cell (row 18, y 288-303) after 13 steps of 2 (y 328 to 302), parked the tick
        // after
        s.Tick(12);
        CHECK_EQ(s.Body(0).cell_y, 19);
        s.Tick();
        CHECK_EQ(s.Body(0).cell_y, 18);
        CHECK(s.Body(0).parked == SpriteBody::Parked::NO);
        bool shown = false;
        for (const auto& sprite : s.session.GetSprites())
        {
            shown = shown || sprite.entity == 0u;
        }
        CHECK(shown);
        s.Tick();
        CHECK(s.Body(0).parked == SpriteBody::Parked::XY);
        CHECK_EQ(s.Body(0).cell_x, 0x7F);
        CHECK_EQ(s.Body(0).cell_y, 0x7F);
        const uint8_t param = s.State(0).param;
        s.Tick(3);
        CHECK_EQ(s.State(0).param, param);
        shown = false;
        for (const auto& sprite : s.session.GetSprites())
        {
            shown = shown || sprite.entity == 0u;
        }
        CHECK(!shown);
    }

    // A walking entity carries an entity, and the player, that stand on it: the way it walked, at
    // its speed, turning neither (and not walking them)
    void CheckCarry()
    {
        RoomGraphics room = MakeRoom();
        RoomEntity platform = MakeEntity(18, 20, SHUTTLE, Facing::NORTH_WEST);
        platform.type = TYPE;
        room.entities.push_back(platform);
        room.entities.push_back(MakeEntity(18, 20, WAIT, Facing::SOUTH_WEST, HEIGHT));
        room.entities.push_back(MakeEntity(24, 20, SHUTTLE, Facing::NORTH_WEST));
        Session s(std::move(room), EntityPosition{24, 20, 8, 8, HEIGHT, Facing::SOUTH_WEST});
        s.Tick();
        CHECK_EQ(s.Body(1).underneath, 1);
        CHECK_EQ(s.session.GetBodies()[0].underneath, 3);
        // Both platforms took a step north-west, and their riders with them
        CHECK_EQ(s.Body(0).centre_x, 18 * 16 + 8 - 2);
        CHECK_EQ(s.Body(1).centre_x, 18 * 16 + 8 - 2);
        CHECK(s.Body(1).facing == SpriteBody::FACING_SW);
        CHECK_EQ(s.Body(1).action & SpriteBody::ACT_WALK_MASK, 0);
        CHECK(!(s.Body(1).action & SpriteBody::ACT_RIDING));
        const Player& player = s.session.GetPlayer();
        CHECK_EQ(player.GetPosition().x * 16 + player.GetPosition().sub_x, 24 * 16 + 8 - 2);
        CHECK(player.GetPosition().facing == Facing::SOUTH_WEST);
        CHECK_EQ(player.GetState().action & 0x0F, 0);
        // At the platform's speed (g_PlayerSpeed)
        CHECK_EQ(player.GetState().speed, 2);
        // Back and forth with them
        s.Tick(8);
        CHECK_EQ(s.Body(1).centre_x, 18 * 16 + 8 - 16);
        CHECK_EQ(player.GetPosition().x * 16 + player.GetPosition().sub_x, 24 * 16 + 8 - 16);
        // (The turn round takes a tick of its own)
        s.Tick(8);
        CHECK_EQ(s.Body(1).centre_x, 18 * 16 + 8);
        CHECK_EQ(player.GetPosition().x * 16 + player.GetPosition().sub_x, 24 * 16 + 8);
        CHECK(player.GetPosition().facing == Facing::SOUTH_WEST);
    }

    // The walk cycle: at speed 1, four frames, the frame steps on each 9 ticks, the first at once
    void CheckWalkCycle()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 28, WALK_NE));
        Session s(std::move(room));
        s.Tick();
        CHECK_EQ(s.Entity(0).pose.frame, 1u);
        CHECK_EQ(s.Entity(0).phase, 0);
        CHECK_EQ(s.Entity(0).pose.animation, 0u);
        CHECK(!s.Entity(0).pose.hflip);
        s.Tick(8);
        CHECK_EQ(s.Entity(0).pose.frame, 1u);
        CHECK_EQ(s.Entity(0).phase, 8);
        s.Tick();
        CHECK_EQ(s.Entity(0).pose.frame, 2u);
        s.Tick(18);
        CHECK_EQ(s.Entity(0).pose.frame, 0u);
        // Drawn where it walked to
        CHECK_EQ(s.Entity(0).position.y * 16 + s.Entity(0).position.sub_y, 28 * 16 + 8 - 28);
    }

    // The 20th entity runs its script as the first does
    void CheckLongList()
    {
        RoomGraphics room = MakeRoom();
        for (int i = 0; i < 19; ++i)
        {
            room.entities.push_back(MakeEntity(13 + i % 10, 14 + 2 * (i / 10), HALT));
        }
        room.entities.push_back(MakeEntity(20, 24, CHAIN));
        Session s(std::move(room));
        CHECK_EQ(s.session.GetBehaviours().GetEntities().size(), 20u);
        s.Tick(2);
        CHECK(s.Body(19).facing == SpriteBody::FACING_SE);
        CHECK_EQ(s.Body(19).centre_x, 20 * 16 + 8 + 2);
        CHECK_EQ(s.State(19).Word(), 0);
    }

    bool Listed(const Session& s, std::size_t k)
    {
        for (const auto& sprite : s.session.GetSprites())
        {
            if (sprite.entity == k)
            {
                return true;
            }
        }
        return false;
    }

    // An entity at the centre of a room, and others flush against it on the sides given (NE, SE,
    // SW, NW): a step of 1 that way touches them
    RoomGraphics MakeBox(uint16_t behaviour, std::initializer_list<Facing> sides)
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, behaviour));
        for (const Facing side : sides)
        {
            RoomEntity wall = MakeEntity(20, 20, HALT);
            // Boxes of half-size 7 (14 wide): 15 apart along the axis
            switch (side)
            {
            case Facing::NORTH_EAST: wall.position.y = 19; wall.position.sub_y = 9; break;
            case Facing::SOUTH_EAST: wall.position.x = 21; wall.position.sub_x = 7; break;
            case Facing::SOUTH_WEST: wall.position.y = 21; wall.position.sub_y = 7; break;
            case Facing::NORTH_WEST: wall.position.x = 19; wall.position.sub_x = 9; break;
            }
            room.entities.push_back(wall);
        }
        return room;
    }

    // The same-tick guard: a loop that turns until a way is free finds it in the tick; one the game
    // would never leave is undone, logged once
    void CheckSameTickGuard()
    {
        {
            // Free to the south-west alone: two turns, and a step that way, in the first tick
            Session s(MakeBox(UNTIL_FREE, {Facing::NORTH_EAST, Facing::SOUTH_EAST, Facing::NORTH_WEST}));
            const uint16_t y = s.Body(0).centre_y;
            s.Tick();
            CHECK(s.Body(0).facing == SpriteBody::FACING_SW);
            CHECK_EQ(s.Body(0).centre_y, y + 1);
            CHECK(s.State(0).stopped == Stop::NONE);
        }
        {
            // Boxed in: the game would turn for ever; undone, the entity as it was
            logs.clear();
            Session s(MakeBox(UNTIL_FREE, {Facing::NORTH_EAST, Facing::SOUTH_EAST, Facing::SOUTH_WEST, Facing::NORTH_WEST}));
            const SpriteBody before = s.Body(0);
            s.Tick(3);
            CHECK(s.State(0).stopped == Stop::LOOP);
            CHECK(s.Body(0).facing == before.facing);
            CHECK_EQ(s.Body(0).centre_x, before.centre_x);
            CHECK_EQ(s.Body(0).centre_y, before.centre_y);
            CHECK_EQ(s.State(0).ptr, s.Program().GetScriptStart(UNTIL_FREE));
            CHECK_EQ(s.State(0).cmd, MOVE_UNTIL_COLLISION);
            CHECK_EQ(CountLogs("loop"), 1u);
            CHECK(s.session.GetBehaviours().Describe(0).find("undone") != std::string::npos);
        }
        {
            // MoveTimed 1 and a goto back: no step taken, in the open
            logs.clear();
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(20, 20, TIMED_LOOP));
            room.entities.push_back(MakeEntity(16, 16, STAGGERED));
            Session s(std::move(room));
            const uint16_t y = s.Body(0).centre_y;
            s.Tick(4);
            CHECK(s.State(0).stopped == Stop::LOOP);
            CHECK_EQ(s.Body(0).centre_y, y);
            CHECK_EQ(s.Body(0).action & SpriteBody::ACT_WALK_MASK, 0);
            CHECK_EQ(CountLogs("loop"), 1u);
            // The entity after it runs on
            CHECK_EQ(s.State(1).param, 16 - 4);
        }
        {
            // Random turns for ever: the random numbers as they were (only the frames moved them)
            Session s(MakeBox(RANDOM_LOOP, {}));
            const uint16_t seed = s.session.GetRandom().GetSeed();
            const uint8_t facing = s.Body(0).facing;
            s.Tick(5);
            CHECK(s.State(0).stopped == Stop::LOOP);
            CHECK_EQ(s.session.GetRandom().GetSeed(), static_cast<uint16_t>(seed + 5));
            CHECK_EQ(s.Body(0).facing, facing);
        }
    }

    // A script that goes on out of the program, or a behaviour it hasn't, stops, logged
    void CheckOutOfProgram()
    {
        {
            logs.clear();
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(16, 14, PAST_END));
            room.entities.push_back(MakeEntity(18, 14, 1000));
            room.entities.push_back(MakeEntity(20, 14, STAGGERED));
            Session s(std::move(room));
            CHECK(s.State(1).stopped == Stop::END);
            CHECK_EQ(CountLogs("has behaviour 1000"), 1u);
            s.Tick(2);
            CHECK(s.State(0).stopped == Stop::END && !s.State(0).left_before);
            CHECK_EQ(s.State(0).ptr, s.Program().GetScriptStart(PAST_END));
            CHECK_EQ(s.Body(0).speed, 1);
            CHECK_EQ(CountLogs("past the last behaviour script"), 1u);
            CHECK(s.session.GetBehaviours().Describe(0).find("left the behaviour table") != std::string::npos);
            // The others run on
            CHECK_EQ(s.State(2).param, 16 - 2);
        }
        {
            // The stagger script (script 0 here) starts with a goto 2 bytes on, which the stagger
            // takes 5 off for the second entity: 3 bytes before the program
            logs.clear();
            BehaviourSpawnRules spawn;
            spawn.item_behaviour = 0;
            spawn.stagger_behaviour = 0;
            spawn.stagger_step = STAGGER_STEP;
            spawn.stagger_mask = STAGGER_MASK;
            RoomEntities::Data data = MakeEntityData();
            data.behaviours = std::make_shared<BehaviourData>(
                BehaviourData{BehaviourProgram({4}, {GOTO, 2, PAUSE, 0}, MakeCommands()), spawn, {}});
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(16, 14, 0));
            room.entities.push_back(MakeEntity(18, 14, 0));
            Session s(std::move(room), PLAYER, [](uint16_t) { return MakeRoom(); }, data);
            s.Tick();
            CHECK(s.State(0).stopped == Stop::NONE && s.State(0).Word() == 0);
            CHECK(s.State(1).stopped == Stop::END && s.State(1).left_before);
            CHECK_EQ(s.State(1).ptr, 0u);
            CHECK_EQ(CountLogs("before the first behaviour script"), 1u);
        }
    }

    // An item rule of 0 is the game's "none": the item runs its own behaviour
    void CheckItemRuleZero()
    {
        logs.clear();
        RoomGraphics room = MakeRoom();
        RoomEntity item = MakeEntity(20, 14, 0x100);
        item.type = ITEM_TYPE;
        room.entities.push_back(item);
        item.behaviour = 0;
        room.entities.push_back(item);
        Session s(std::move(room), PLAYER, [](uint16_t) { return MakeRoom(); }, MakeEntityData(0));
        // Its own 256, which this program hasn't; behaviour 0 stays 0
        CHECK(s.State(0).stopped == Stop::END);
        CHECK_EQ(CountLogs("has behaviour 256"), 1u);
        CHECK_EQ(s.State(1).ptr, s.Program().GetScriptStart(HALT));
    }

    // DisableRotation keeps a turn from resetting the pose; UpdateSpriteFacing resets it
    void CheckRotation()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, ROTATION));
        Session s(std::move(room));
        const SpritePose before = s.Entity(0).pose;
        s.Tick();
        CHECK(s.Body(0).interact & SpriteBody::IF_NO_ROTATE);
        CHECK(s.Body(0).facing == SpriteBody::FACING_SE);
        CHECK_EQ(s.Entity(0).pose.animation, before.animation);
        CHECK_EQ(s.Entity(0).pose.hflip, before.hflip);
        s.Tick();
        // South-east: the second animation, mirrored
        CHECK_EQ(s.Entity(0).pose.animation, before.animation + 1);
        CHECK(s.Entity(0).pose.hflip != before.hflip);
        CHECK_EQ(s.State(0).Word(), 0);
    }

    // A handler bound to a command whose record isn't the size it takes doesn't run it
    void CheckBindingSize()
    {
        logs.clear();
        BehaviourProgram::Commands commands = MakeCommands();
        commands[TURN_CW] = BehaviourProgram::Command{"TurnCW", 2, 0};
        auto data = std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram({2}, {TURN_CW, 0}, commands), {}, {}});
        EntityBehaviours behaviours(EntityBehaviours::Data{data, nullptr, nullptr, [](const std::string& m) { logs.push_back(m); }});
        CHECK_EQ(CountLogs("TurnCW: its record is 2 bytes, where the engine's handler takes 1"), 1u);
    }

    // A hostile entity's step into the player queues its hit, from its direction
    void CheckHostileStep()
    {
        RoomGraphics room = MakeRoom();
        RoomEntity walker = MakeEntity(20, 20, WALK_NE);
        walker.hostile = true;
        room.entities.push_back(walker);
        Session s(std::move(room), EntityPosition{20, 19, 8, 8, 0, Facing::SOUTH_WEST});
        s.Tick();
        CHECK(!s.session.GetEvents().pending_hit);
        s.Tick();
        const auto& hit = s.session.GetEvents().pending_hit;
        CHECK(hit.has_value());
        if (hit)
        {
            CHECK_EQ(hit->code, 0x40);
            CHECK_EQ(hit->attacker, 1);
        }
        // Stopped by the player
        CHECK_EQ(s.Body(0).centre_y, 20 * 16 + 8 - 1);
        {
            // Not while the hurt timer runs (ApplyContactDamage's tst.b g_PlayerHurtTimer, :202): no
            // hit queued and Player_AttackStrength left as it was (nothing runs the timer here: no
            // damage rules), the mover still stopped (_cdSolid)
            GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100};
            auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 0; });
            state->transient.combat.hurt_timer = 5;
            state->transient.combat.pending_hit.strength = 0x1234;
            RoomGraphics hurt_room = MakeRoom();
            hurt_room.entities.push_back(walker);
            RoomSession hurt([](uint16_t) { return MakeRoom(); }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData(),
                             state);
            hurt.Enter(std::move(hurt_room), EntityPosition{20, 19, 8, 8, 0, Facing::SOUTH_WEST});
            for (int t = 0; t < 3; ++t)
            {
                hurt.OnTick({});
                CHECK(!hurt.GetEvents().pending_hit);
            }
            CHECK_EQ(state->transient.combat.pending_hit.strength, 0x1234);
            CHECK_EQ(state->transient.combat.pending_hit.code, 0);
            CHECK_EQ(hurt.GetBodies().at(1).centre_y, 20 * 16 + 8 - 1);
        }
    }

    // A rider on MoveToTargetPosition is carried through the player, and walks through them
    // (ApplyContactDamage reads its own command); one on any other is stopped by them
    void CheckRiderPassesPlayer()
    {
        for (const uint16_t script : {TO_TARGET, UNSUPPORTED})
        {
            RoomGraphics room = MakeRoom();
            // A carrier that goes through anything, south-east at 2 a step, the rider on it
            room.entities.push_back(MakeEntity(18, 20, NO_CLIP, Facing::SOUTH_EAST));
            room.entities.push_back(MakeEntity(18, 20, script, Facing::SOUTH_WEST, HEIGHT));
            Session s(std::move(room), EntityPosition{21, 20, 8, 8, 0, Facing::SOUTH_WEST});
            s.Tick(20);
            if (script == TO_TARGET)
            {
                CHECK_EQ(s.Body(0).centre_x, 18 * 16 + 8 + 2 * 20);
                CHECK_EQ(s.Body(1).centre_y, 20 * 16 + 8);
                CHECK(s.Body(1).box.x_end > s.session.GetBodies()[0].box.x_start); // Into the player
                CHECK_EQ(s.State(1).cmd, MOVE_TO_TARGET);
            }
            else
            {
                CHECK(s.Body(1).centre_x < s.Body(0).centre_x);
                CHECK(s.Body(1).box.x_end < s.session.GetBodies()[0].box.x_start);
            }
        }
    }

    // Scripts don't run during an effect, the menu or a room change; the rest of the frame after
    // the menu or the change runs them once; a room change loads the new room's
    void CheckSteps()
    {
        {
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(20, 20, STAGGERED));
            Session s(std::move(room));
            s.Tick();
            CHECK_EQ(s.State(0).param, 15);
            s.session.PlayEffect(VisualEffect::Id::PAD, 10);
            int frames = 0;
            while (s.session.IsBusy() && frames < 100)
            {
                s.Tick();
                ++frames;
                CHECK_EQ(s.State(0).param, 15);
            }
            CHECK(frames > 1 && !s.session.IsBusy());
            // (An effect on its own leaves no frame to finish)
            s.Tick();
            CHECK_EQ(s.State(0).param, 14);
        }
        {
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(20, 20, STAGGERED));
            Session s(std::move(room));
            s.Tick();
            Joypad start;
            start.start = true;
            s.Tick(1, start);
            CHECK(s.session.GetEvents().menu_requested);
            CHECK_EQ(s.State(0).param, 15);
            int frames = 0;
            while (!s.session.InMenu() && frames < 100)
            {
                s.Tick();
                ++frames;
            }
            s.Tick(30);
            CHECK_EQ(s.State(0).param, 15);
            s.session.CloseMenu();
            frames = 0;
            while (s.session.IsBusy() && frames < 100)
            {
                s.Tick();
                ++frames;
                CHECK_EQ(s.State(0).param, 15);
            }
            // The rest of the frame that opened it, then the next
            s.Tick();
            CHECK_EQ(s.State(0).param, 14);
            s.Tick();
            CHECK_EQ(s.State(0).param, 13);
        }
        {
            // The player on a pit's floor falls to room 2, whose entity is on CHAIN
            RoomGraphics room = MakeRoom();
            room.info.fall_destination = 2;
            SetCell(room, 24, 24, 0x0007);
            room.entities.push_back(MakeEntity(20, 20, STAGGERED));
            const auto loader = [](uint16_t)
            {
                RoomGraphics next = MakeRoom();
                next.info.index = next.info.original = 2;
                next.entities.push_back(MakeEntity(16, 16, CHAIN));
                return next;
            };
            Session s(std::move(room), EntityPosition{24, 24, 8, 8, 0, Facing::SOUTH_WEST}, loader);
            s.Tick();
            CHECK(s.session.IsChangingRoom());
            CHECK_EQ(s.State(0).param, 16);
            int frames = 0;
            while (s.session.IsBusy() && frames < 200)
            {
                s.Tick();
                ++frames;
            }
            CHECK_EQ(s.session.GetRoomIndex(), 2);
            CHECK_EQ(s.session.GetBehaviours().GetEntities().size(), 1u);
            CHECK_EQ(s.State(0).ptr, s.Program().GetScriptStart(CHAIN));
            CHECK_EQ(s.State(0).cmd, TURN_CW_IMMEDIATE);
            // The rest of the frame that fell, in the new room: its first tick
            s.Tick();
            CHECK(s.Body(0).facing == SpriteBody::FACING_SE);
            CHECK_EQ(s.State(0).param, 1);
        }
    }

    // The dialogue's hold: frames counted, random numbers moved on, nothing run; a Start held
    // through it isn't pressed afresh after
    void CheckHold()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, STAGGERED));
        Session s(std::move(room));
        s.Tick();
        const uint16_t seed = s.session.GetRandom().GetSeed();
        const uint16_t counter = s.session.GetFrameCounter();
        Joypad start;
        start.start = true;
        for (int i = 0; i < 20; ++i)
        {
            s.session.Hold(start);
        }
        CHECK_EQ(s.State(0).param, 15);
        CHECK_EQ(s.session.GetRandom().GetSeed(), static_cast<uint16_t>(seed + 20));
        CHECK_EQ(s.session.GetFrameCounter(), static_cast<uint16_t>(counter + 20));
        s.Tick(1, start);
        CHECK(!s.session.GetEvents().menu_requested);
        CHECK_EQ(s.State(0).param, 14);
        s.Tick();
        s.Tick(1, start);
        CHECK(s.session.GetEvents().menu_requested);
    }

    // An entity spawned in a pose its sheet lacks animates, and is drawn
    void CheckMissingSpawnPose()
    {
        RoomGraphics room = MakeRoom();
        RoomEntity crate = MakeEntity(20, 20, WALK_NE, Facing::SOUTH_EAST);
        crate.type = ONE_ANIMATION_TYPE;
        room.entities.push_back(crate);
        Session s(std::move(room), EntityPosition{22, 22, 8, 8, 0, Facing::SOUTH_WEST});
        CHECK(s.Entity(0).drawable);
        CHECK_EQ(s.Entity(0).pose.animation, 1u);
        s.Tick();
        CHECK_EQ(s.Entity(0).pose.animation, 0u);
        CHECK_EQ(s.Entity(0).pose.frame, 1u);
        CHECK(Listed(s, 0));
    }

    // A room 140 cells across: a step past cell 127 reads the ground of cell 128
    void CheckWideRoom()
    {
        constexpr int WIDE = 140;
        RoomGraphics room = MakeRoom();
        room.map.heightmap_width = WIDE;
        room.map.heightmap.assign(static_cast<std::size_t>(WIDE * ROOM_CELLS), 0);
        constexpr uint16_t MARKED = 0x0012; // A floor type of its own, at level 0
        room.map.heightmap[static_cast<std::size_t>((20 - RoomMap::HEIGHTMAP_OFFSET) * WIDE + 128 - RoomMap::HEIGHTMAP_OFFSET)] = MARKED;
        RoomEntity walker = MakeEntity(127, 20, NO_CLIP, Facing::SOUTH_EAST);
        room.entities.push_back(walker);
        Session s(std::move(room), EntityPosition{120, 20, 8, 8, 0, Facing::SOUTH_WEST});
        CHECK_EQ(s.Body(0).cell_x, 127);
        s.Tick(5);
        CHECK_EQ(s.Body(0).cell_x, 128);
        CHECK_EQ(s.Body(0).ground, MARKED);
    }

    // MoveUp/DownRelative: a step of Speed a tick with ACT_JUMP or ACT_FALL; a step into a sprite is
    // undone and not counted; MoveUpTimed counts it. Over a list of 21, the last ones against those
    // before them
    void CheckVerticalSteps()
    {
        RoomGraphics room = MakeRoom();
        for (int i = 0; i < 16; ++i)
        {
            room.entities.push_back(MakeEntity(13 + i % 8, 26 + i / 8, HALT));
        }
        room.entities.push_back(MakeEntity(20, 20, UP_DOWN));
        // Each under a sprite at z 20: a step to z_end 21 (z 6) meets it
        room.entities.push_back(MakeEntity(16, 20, HALT, Facing::NORTH_EAST, 20));
        room.entities.push_back(MakeEntity(16, 20, UP_DOWN));
        room.entities.push_back(MakeEntity(22, 22, HALT, Facing::NORTH_EAST, 20));
        room.entities.push_back(MakeEntity(22, 22, UP_TIMED));
        Session s(std::move(room));
        CHECK_EQ(s.session.GetBehaviours().GetEntities().size(), 21u);
        constexpr std::size_t FREE = 16, BLOCKED = 18, TIMED = 20;
        s.Tick();
        CHECK_EQ(s.Body(FREE).box.z, 2);
        CHECK_EQ(s.Body(FREE).box.z_end, 2 + HEIGHT - 1);
        CHECK(s.Body(FREE).action & SpriteBody::ACT_JUMP);
        CHECK_EQ(s.State(FREE).param, 3);
        s.Tick(3);
        CHECK_EQ(s.Body(FREE).box.z, 8);
        CHECK_EQ(s.State(FREE).cmd, MOVE_DOWN_RELATIVE);
        CHECK_EQ(s.State(FREE).param, 4);
        // Blocked at z 4 (the third step), its count stuck at 2; the timed one counts on and is done
        CHECK_EQ(s.Body(BLOCKED).box.z, 4);
        CHECK_EQ(s.State(BLOCKED).cmd, MOVE_UP_RELATIVE);
        CHECK_EQ(s.State(BLOCKED).param, 2);
        CHECK(!(s.Body(BLOCKED).action & SpriteBody::ACT_JUMP));
        CHECK_EQ(s.Body(TIMED).box.z, 4);
        CHECK_EQ(s.State(TIMED).Word(), 0);
        s.Tick();
        CHECK_EQ(s.Body(FREE).box.z, 6);
        CHECK(s.Body(FREE).action & SpriteBody::ACT_FALL);
        s.Tick(3);
        CHECK_EQ(s.Body(FREE).box.z, 0);
        CHECK_EQ(s.State(FREE).Word(), 0);
        CHECK_EQ(s.State(BLOCKED).param, 2);
    }

    // Jump: JumpRate bit 7 and on at once; the jump starts the next frame (ProcessSpriteJump) and
    // lands under gravity. Enable/DisableGravity: FallRate bit 7, its count kept
    void CheckJumpAndGravity()
    {
        RoomGraphics room = MakeRoom();
        RoomEntity jumper = MakeEntity(20, 20, JUMP_HALT);
        jumper.no_gravity = false;
        room.entities.push_back(jumper);
        room.entities.push_back(MakeEntity(16, 20, GRAVITY, Facing::NORTH_EAST, 48));
        Session s(std::move(room));
        s.Tick();
        CHECK_EQ(s.Body(0).jump_rate, 0x80);
        CHECK_EQ(s.Body(0).box.z, 0);
        CHECK_EQ(s.State(0).Word(), 0);
        s.Tick();
        CHECK_EQ(s.Body(0).jump_rate, 1);
        CHECK(s.Body(0).box.z > 0);
        CHECK(s.Body(0).action & SpriteBody::ACT_JUMP);
        // Gravity on in the fourth tick, after that frame's gravity: it falls from the fifth
        s.Tick(2);
        CHECK_EQ(s.Body(1).box.z, 48);
        CHECK(!(s.Body(1).fall_rate & SpriteBody::FALL_RATE_NO_GRAVITY));
        s.Tick();
        CHECK(s.Body(1).box.z < 48);
        CHECK(s.Body(1).action & SpriteBody::ACT_FALL);
        // Off in the sixth, after its fall: it hangs, its count kept under bit 7
        s.Tick();
        const uint16_t hung = s.Body(1).box.z;
        CHECK(s.Body(1).fall_rate & SpriteBody::FALL_RATE_NO_GRAVITY);
        CHECK((s.Body(1).fall_rate & 0x7F) != 0);
        s.Tick(5);
        CHECK_EQ(s.Body(1).box.z, hung);
        CHECK(!(s.Body(1).action & SpriteBody::ACT_FALL));
        bool landed = false;
        for (int i = 0; i < 40 && !landed; ++i)
        {
            s.Tick();
            landed = s.Body(0).box.z == 0 && !(s.Body(0).action & (SpriteBody::ACT_JUMP | SpriteBody::ACT_FALL));
        }
        CHECK(landed);
        CHECK_EQ(s.Body(0).jump_rate, 0);
    }

    // MoveUpUntilCollision: up until a sprite overhead (the game checks no ceiling but sprites), then
    // on; MoveDownUntilCollision: down to the floor (a step under it, or through 0, lands), or onto
    // a sprite
    void CheckUntilCollision()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, UNTIL_UP_DOWN));
        room.entities.push_back(MakeEntity(20, 20, HALT, Facing::NORTH_EAST, 21));
        room.entities.push_back(MakeEntity(16, 20, UNTIL_DOWN, Facing::NORTH_EAST, 40));
        room.entities.push_back(MakeEntity(16, 20, HALT));
        SetCell(room, 24, 20, 0x0100);
        room.entities.push_back(MakeEntity(24, 20, UNTIL_DOWN, Facing::NORTH_EAST, 40));
        Session s(std::move(room));
        s.Tick(2);
        CHECK_EQ(s.Body(0).box.z, 4);
        CHECK_EQ(s.State(0).cmd, MOVE_UP_UNTIL_COLLISION);
        // The third step (z_end 21) meets it: undone, on to MoveDownUntilCollision
        s.Tick();
        CHECK_EQ(s.Body(0).box.z, 4);
        CHECK_EQ(s.State(0).cmd, MOVE_DOWN_UNTIL_COLLISION);
        CHECK(!(s.Body(0).action & SpriteBody::ACT_JUMP));
        s.Tick(2);
        CHECK_EQ(s.Body(0).box.z, 0);
        CHECK(s.Body(0).action & SpriteBody::ACT_FALL);
        CHECK_EQ(s.State(0).cmd, MOVE_DOWN_UNTIL_COLLISION);
        // 0 - 2 borrows: landed
        s.Tick();
        CHECK_EQ(s.Body(0).box.z, 0);
        CHECK_EQ(s.State(0).Word(), 0);
        CHECK(!(s.Body(0).action & SpriteBody::ACT_FALL));
        // Onto the sprite (z_end 15) and onto the level-1 floor (16): both at 16 after 12 steps,
        // landed on the 13th
        s.Tick(6);
        CHECK_EQ(s.Body(2).box.z, 16);
        CHECK_EQ(s.Body(4).box.z, 16);
        CHECK_EQ(s.State(2).cmd, MOVE_DOWN_UNTIL_COLLISION);
        s.Tick();
        CHECK_EQ(s.Body(2).box.z, 16);
        CHECK_EQ(s.Body(4).box.z, 16);
        CHECK_EQ(s.State(2).cmd, PAUSE);
        CHECK_EQ(s.State(2).param, 200);
        CHECK_EQ(s.State(4).cmd, PAUSE);
        // Standing on it from the next frame's :35 (its behaviour word not 0: it looks)
        s.Tick();
        CHECK_EQ(s.Body(2).underneath, 4); // The list's index: the player is 0
        CHECK_EQ(s.Body(1).box.z, 21);
    }

    // MoveUp/DownAbsolute: on once Z has reached the word; MoveToZPosImmediate and
    // MoveToXYPosImmediate: there at once, and on at once
    void CheckAbsolute()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, ABSOLUTE));
        Session s(std::move(room));
        s.Tick(3);
        CHECK_EQ(s.Body(0).box.z, 6);
        CHECK_EQ(s.State(0).cmd, MOVE_UP_ABSOLUTE);
        s.Tick();
        CHECK_EQ(s.Body(0).box.z, 8);
        CHECK_EQ(s.State(0).cmd, MOVE_DOWN_ABSOLUTE);
        s.Tick(2);
        CHECK_EQ(s.Body(0).box.z, 4);
        CHECK_EQ(s.State(0).cmd, MOVE_DOWN_ABSOLUTE);
        s.Tick();
        CHECK_EQ(s.Body(0).box.z, 2);
        CHECK_EQ(s.State(0).cmd, MOVE_TO_Z);
        s.Tick();
        CHECK_EQ(s.Body(0).box.z, 40);
        CHECK_EQ(s.Body(0).box.z_end, 40 + HEIGHT - 1);
        CHECK_EQ(s.Body(0).cell_x, 22);
        CHECK_EQ(s.Body(0).cell_y, 21);
        CHECK_EQ(s.Body(0).centre_x, 22 * 16 + 8);
        CHECK_EQ(s.Body(0).centre_y, 21 * 16 + 8);
        CHECK_EQ(s.Entity(0).position.x, 22);
        CHECK_EQ(s.State(0).Word(), 0);
    }

    // ResetToInitParams: back where and as it spawned, its animation started over, and on at once;
    // with its spawn taken, hidden and tried again each tick until it's free
    void CheckResetToInitParams()
    {
        {
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(20, 20, RESET_AWAY));
            Session s(std::move(room));
            s.Tick(6);
            CHECK_EQ(s.Body(0).centre_y, 20 * 16 + 8 - 8);
            CHECK_EQ(s.Body(0).box.z, 4);
            CHECK(s.Body(0).facing == SpriteBody::FACING_SE);
            CHECK_EQ(s.State(0).cmd, RESET_TO_INIT);
            s.Tick();
            CHECK_EQ(s.Body(0).centre_x, 20 * 16 + 8);
            CHECK_EQ(s.Body(0).centre_y, 20 * 16 + 8);
            CHECK_EQ(s.Body(0).box.z, 0);
            CHECK(s.Body(0).facing == SpriteBody::FACING_NE);
            CHECK(s.Entity(0).position.facing == Facing::NORTH_EAST);
            CHECK(!(s.Body(0).state_flags & SpriteBody::SF_HIDDEN));
            CHECK(!s.Entity(0).hidden);
            CHECK_EQ(s.Entity(0).pose.frame, 0u);
            CHECK_EQ(s.State(0).Word(), 0);
        }
        {
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(16, 20, RESET_BLOCKED));
            // A cell behind it, on its heels: onto its spawn as it gets there
            room.entities.push_back(MakeEntity(16, 21, BLOCKER));
            // The player near enough for it to be on the game's screen
            Session s(std::move(room), EntityPosition{19, 22, 8, 8, 0, Facing::SOUTH_WEST});
            s.Tick(9);
            CHECK_EQ(s.Body(1).centre_y, 20 * 16 + 8);
            CHECK(s.Body(0).state_flags & SpriteBody::SF_HIDDEN);
            CHECK(s.Entity(0).hidden);
            CHECK(!Listed(s, 0));
            CHECK_EQ(s.State(0).cmd, RESET_TO_INIT);
            CHECK_EQ(s.Body(0).centre_y, 20 * 16 + 8);
            s.Tick(5);
            CHECK(s.Body(0).state_flags & SpriteBody::SF_HIDDEN);
            CHECK_EQ(s.State(0).cmd, RESET_TO_INIT);
            s.Tick(20);
            CHECK(s.Body(1).centre_y > 21 * 16);
            CHECK(!(s.Body(0).state_flags & SpriteBody::SF_HIDDEN));
            CHECK(!s.Entity(0).hidden);
            CHECK(Listed(s, 0));
            CHECK_EQ(s.State(0).Word(), 0);
        }
    }

    // MoveUpToInitPos: up to the z it spawned at; a step into a sprite is undone by going up again
    // (_muiSink), so it rises through it
    void CheckMoveUpToInitPos()
    {
        RoomGraphics room = MakeRoom();
        RoomEntity faller = MakeEntity(20, 20, DOWN_AND_BACK, Facing::NORTH_EAST, 32);
        faller.speed = 3; // 4
        room.entities.push_back(faller);
        RoomEntity sinker = MakeEntity(16, 20, SINK_THROUGH, Facing::NORTH_EAST, 40);
        sinker.speed = 3;
        room.entities.push_back(sinker);
        room.entities.push_back(MakeEntity(16, 20, HALT, Facing::NORTH_EAST, 22));
        Session s(std::move(room));
        s.Tick();
        CHECK_EQ(s.Body(1).box.z, 4);
        CHECK(s.Body(1).action & SpriteBody::ACT_JUMP);
        // 8 into the sprite at 22 (z_end 23): up 4 again, to 12, no ACT_JUMP
        s.Tick();
        CHECK_EQ(s.Body(1).box.z, 12);
        CHECK(!(s.Body(1).action & SpriteBody::ACT_JUMP));
        s.Tick(3);
        CHECK_EQ(s.Body(1).box.z, 36);
        CHECK_EQ(s.State(1).cmd, MOVE_UP_TO_INIT);
        s.Tick();
        CHECK_EQ(s.Body(1).box.z, 40);
        CHECK_EQ(s.State(1).Word(), 0);
        CHECK_EQ(s.Body(2).box.z, 22);
        // The faller: 8 steps down to 0, landed on the 9th, then 8 back up to 32
        s.Tick(3);
        CHECK_EQ(s.Body(0).box.z, 0);
        CHECK_EQ(s.State(0).cmd, MOVE_UP_TO_INIT);
        s.Tick(7);
        CHECK_EQ(s.Body(0).box.z, 28);
        CHECK_EQ(s.State(0).cmd, MOVE_UP_TO_INIT);
        s.Tick();
        CHECK_EQ(s.Body(0).box.z, 32);
        CHECK_EQ(s.State(0).Word(), 0);
    }

    // A hostile sprite's vertical step into the player queues the pending hit $80, and is undone;
    // a step through z 0 flips IF_NO_DRAW
    void CheckCrush()
    {
        RoomGraphics room = MakeRoom();
        RoomEntity ball = MakeEntity(20, 20, CRUSH, Facing::NORTH_EAST, 40);
        ball.hostile = true;
        room.entities.push_back(ball);
        RoomEntity sinker = MakeEntity(16, 20, BELOW_ZERO, Facing::NORTH_EAST, 2);
        sinker.speed = 3;
        room.entities.push_back(sinker);
        // The player's box: z 0 to 31
        Session s(std::move(room), EntityPosition{20, 20, 8, 8, 0, Facing::SOUTH_WEST});
        s.Tick(4);
        CHECK_EQ(s.Body(0).box.z, 32);
        CHECK(!s.session.GetEvents().pending_hit);
        CHECK_EQ(s.Body(1).box.z, 0xFFFE);
        CHECK(s.Body(1).interact & SpriteBody::IF_NO_DRAW);
        s.Tick();
        CHECK_EQ(s.Body(0).box.z, 32);
        CHECK_EQ(s.State(0).param, 16);
        const auto& hit = s.session.GetEvents().pending_hit;
        CHECK(hit.has_value());
        if (hit)
        {
            CHECK_EQ(hit->code, 0x80);
            CHECK_EQ(hit->attacker, 1);
        }
        CHECK_EQ(s.session.GetBodies()[0].box.z, 0);
    }

    // A tick undone by the same-tick guard takes back the speeds it gave other sprites (SetEntitySpeed)
    void CheckSpeedUndo()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, SPEED_LOOP));
        room.entities.push_back(MakeEntity(16, 20, HALT));
        Session s(std::move(room));
        CHECK_EQ(s.Body(1).speed, 1);
        s.Tick(2);
        CHECK(s.State(0).stopped == Stop::LOOP);
        CHECK_EQ(s.Body(1).speed, 1);
    }

    // A vertical step into the player by a sprite that isn't hostile, or by a hostile one into another
    // sprite, is blocked and hits no one (CheckZMoveCollision's hit is a hostile mover's on the player)
    void CheckCrushMisses()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, CRUSH, Facing::NORTH_EAST, 40));
        RoomEntity ball = MakeEntity(16, 20, CRUSH, Facing::NORTH_EAST, 30);
        ball.hostile = true;
        room.entities.push_back(ball);
        room.entities.push_back(MakeEntity(16, 20, HALT));
        Session s(std::move(room), EntityPosition{20, 20, 8, 8, 0, Facing::SOUTH_WEST});
        bool hit = false;
        for (int i = 0; i < 10; ++i)
        {
            s.Tick();
            hit = hit || s.session.GetEvents().pending_hit.has_value();
        }
        CHECK(!hit);
        // Down 2 a tick: 32 over the player's top (31), 16 over the sprite's (15), its count stuck
        CHECK_EQ(s.Body(0).box.z, 32);
        CHECK_EQ(s.State(0).cmd, MOVE_DOWN_RELATIVE);
        CHECK_EQ(s.State(0).param, 16);
        CHECK_EQ(s.Body(1).box.z, 16);
        CHECK_EQ(s.State(1).param, 13);
        CHECK_EQ(s.session.GetBodies()[0].box.z, 0);
    }

    // The vertical steps' edges: a Speed of 0 ends the tick, nothing moved or counted; a step up
    // through $FFFF flips IF_NO_DRAW; MoveUpAbsolute's step into a sprite overhead is undone, no
    // jump bit, and it stays on the command
    void CheckVerticalStepEdges()
    {
        RoomGraphics room = MakeRoom();
        RoomEntity still = MakeEntity(20, 20, UP_ONE);
        still.speed = 0; // Speed 0
        room.entities.push_back(still);
        RoomEntity wrap = MakeEntity(16, 20, UP_ONE, Facing::NORTH_EAST, 0xFFFE);
        wrap.speed = 3; // 4
        room.entities.push_back(wrap);
        room.entities.push_back(MakeEntity(24, 20, UP_TO_40));
        room.entities.push_back(MakeEntity(24, 20, HALT, Facing::NORTH_EAST, 20));
        Session s(std::move(room));
        CHECK_EQ(s.Body(0).speed, 0);
        s.Tick();
        CHECK_EQ(s.Body(1).box.z, 2);
        CHECK_EQ(s.Body(1).box.z_end, 2 + HEIGHT - 1);
        CHECK(s.Body(1).interact & SpriteBody::IF_NO_DRAW);
        CHECK(s.Body(1).action & SpriteBody::ACT_JUMP);
        CHECK_EQ(s.State(1).Word(), 0);
        s.Tick(4);
        CHECK_EQ(s.Body(0).box.z, 0);
        CHECK_EQ(s.State(0).cmd, MOVE_UP_RELATIVE);
        CHECK_EQ(s.State(0).param, 1);
        CHECK(!(s.Body(0).action & SpriteBody::ACT_JUMP));
        // 2, 4, then 6 (z_end 21) into the sprite at 20: back at 4
        CHECK_EQ(s.Body(2).box.z, 4);
        CHECK_EQ(s.Body(2).box.z_end, 4 + HEIGHT - 1);
        CHECK(!(s.Body(2).action & SpriteBody::ACT_JUMP));
        CHECK_EQ(s.State(2).cmd, MOVE_UP_ABSOLUTE);
        CHECK_EQ(s.Body(3).box.z, 20);
    }

    // MoveDownUntilCollision lands on the highest floor under its box that isn't above it: a ledge
    // above it under half its box doesn't stop it
    void CheckSinkPastLedge()
    {
        RoomGraphics room = MakeRoom();
        // Its centre on the line between cells 19 and 20: its box over both
        RoomEntity sinker = MakeEntity(20, 20, UNTIL_DOWN, Facing::NORTH_EAST, 40);
        sinker.position.sub_x = 0;
        room.entities.push_back(sinker);
        SetCell(room, 19, 20, 0x0400); // Level 4: 64, above it
        Session s(std::move(room));
        CHECK_EQ(s.Body(0).box.x_start >> 4, 19);
        CHECK_EQ(s.Body(0).box.x_end >> 4, 20);
        s.Tick(5);
        CHECK_EQ(s.Body(0).box.z, 30);
        CHECK_EQ(s.State(0).cmd, MOVE_DOWN_UNTIL_COLLISION);
        s.Tick(16);
        CHECK_EQ(s.Body(0).box.z, 0);
        CHECK_EQ(s.State(0).cmd, PAUSE);
    }

    // ResetToInitParams' flip and animation: it or's its flip with its spawn's whether its spawn is
    // free or not; on a free spawn its animation starts over, mid idle cycle or not. A spawn on a
    // barrier to sprites ($20 or $40), or under a floor above it, isn't free (ValidateSpritePosition):
    // hidden, and it stays on the command
    void CheckResetPose()
    {
        RoomGraphics room = MakeRoom();
        // Spawned facing south-east (mirrored, towards the camera), turned north-east (neither)
        RoomEntity idler = MakeEntity(20, 20, IDLE_RESET, Facing::SOUTH_EAST);
        idler.type = IDLE_CYCLE_TYPE;
        room.entities.push_back(idler);
        room.entities.push_back(MakeEntity(14, 20, TURN_RESET, Facing::SOUTH_EAST));
        SetCell(room, 14, 20, 0x2000);
        room.entities.push_back(MakeEntity(16, 20, TURN_RESET, Facing::SOUTH_EAST));
        SetCell(room, 16, 20, 0x4000);
        room.entities.push_back(MakeEntity(18, 20, TURN_RESET, Facing::SOUTH_EAST));
        SetCell(room, 18, 20, 0x0100);
        room.entities.push_back(MakeEntity(22, 20, TURN_RESET, Facing::SOUTH_EAST));
        Session s(std::move(room));
        CHECK(s.Entity(0).spawn_hflip);
        CHECK_EQ(s.Entity(0).pose.animation, 1u);
        s.Tick();
        CHECK(!s.Entity(0).pose.hflip);
        CHECK_EQ(s.Entity(0).pose.animation, 0u);
        // The next tick's reset: hidden where its spawn isn't free, flipped as it spawned
        s.Tick();
        for (std::size_t k = 1; k <= 3; ++k)
        {
            CHECK(s.Body(k).state_flags & SpriteBody::SF_HIDDEN);
            CHECK(s.Entity(k).hidden);
            CHECK(s.Entity(k).pose.hflip);
            CHECK_EQ(s.State(k).cmd, RESET_TO_INIT);
        }
        CHECK(!(s.Body(4).state_flags & SpriteBody::SF_HIDDEN));
        CHECK(s.Entity(4).pose.hflip);
        CHECK_EQ(s.State(4).Word(), 0);
        s.Tick(5);
        for (std::size_t k = 1; k <= 3; ++k)
        {
            CHECK(s.Body(k).state_flags & SpriteBody::SF_HIDDEN);
            CHECK(s.Entity(k).pose.hflip);
            CHECK_EQ(s.State(k).cmd, RESET_TO_INIT);
        }
        // Idle from the second frame: its frame flipped to 1 on the 65th idle frame (Speed 1). Its
        // pause ends on the 70th, the reset on the 71st
        CHECK(s.Entity(0).idle_cycle);
        s.Tick(63);
        CHECK_EQ(s.State(0).cmd, RESET_TO_INIT);
        CHECK_EQ(s.Entity(0).pose.frame, 1u);
        CHECK_EQ(s.Entity(0).pose.animation, 0u);
        CHECK(!s.Entity(0).pose.hflip);
        s.Tick();
        CHECK_EQ(s.State(0).Word(), 0);
        CHECK(s.Body(0).facing == SpriteBody::FACING_SE);
        CHECK_EQ(s.Entity(0).pose.animation, 0u);
        CHECK_EQ(s.Entity(0).pose.frame, 0u);
        CHECK(s.Entity(0).pose.hflip);
    }

    // The spawn ResetToInitParams goes back to is where the room has it, though the flag tables hid
    // it as the room loaded (CheckFlags, after _saveInitState): not HideSprite's $7F
    void CheckHiddenSpawn()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 21, HALT, Facing::NORTH_EAST, 24));
        room.entity_flags.visibility.push_back(RoomEntityFlags::Visibility{5, 0, false}); // Hidden while clear
        Session s(std::move(room));
        CHECK(s.Body(0).parked == SpriteBody::Parked::XY);
        const auto& spawn = s.session.GetBehaviours().GetEntities().at(0).spawn;
        CHECK_EQ(spawn.cell_x, 20);
        CHECK_EQ(spawn.cell_y, 21);
        CHECK_EQ(spawn.sub_x, 8);
        CHECK_EQ(spawn.sub_y, 8);
        CHECK_EQ(spawn.z, 24);
        CHECK_EQ(spawn.size, 8);
        CHECK_EQ(spawn.height, HEIGHT);
    }

    // Riders: the player and a sprite standing on a sprite that rises go up with it; going down, the
    // player follows it, a sprite with gravity falls after it. A sprite that doesn't look for what it
    // stands on (its behaviour word 0, not liftable: FindSpritesUnderneath) isn't a rider: it blocks
    void CheckVerticalRiders()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(18, 20, UP_DOWN));
        RoomEntity rider = MakeEntity(18, 20, WAIT, Facing::NORTH_EAST, HEIGHT);
        rider.no_gravity = false;
        room.entities.push_back(rider);
        room.entities.push_back(MakeEntity(24, 20, UP_DOWN));
        room.entities.push_back(MakeEntity(14, 20, UP_DOWN));
        room.entities.push_back(MakeEntity(14, 20, HALT, Facing::NORTH_EAST, HEIGHT));
        Session s(std::move(room), EntityPosition{24, 20, 8, 8, HEIGHT, Facing::SOUTH_WEST});
        s.Tick(4);
        CHECK_EQ(s.Body(3).box.z, 0);
        CHECK_EQ(s.State(3).cmd, MOVE_UP_RELATIVE);
        CHECK_EQ(s.State(3).param, 4);
        CHECK_EQ(s.Body(4).underneath, -1);
        CHECK_EQ(s.Body(0).box.z, 8);
        CHECK_EQ(s.Body(1).box.z, 8 + HEIGHT);
        CHECK_EQ(s.Body(1).underneath, 1);
        CHECK_EQ(s.Body(2).box.z, 8);
        CHECK_EQ(s.session.GetBodies()[0].box.z, 8 + HEIGHT);
        s.Tick(2);
        CHECK_EQ(s.Body(2).box.z, 4);
        CHECK_EQ(s.session.GetBodies()[0].box.z, 4 + HEIGHT);
        CHECK_EQ(s.session.GetBodies()[0].underneath, 3);
        s.Tick(10);
        CHECK_EQ(s.Body(0).box.z, 0);
        CHECK_EQ(s.Body(1).box.z, HEIGHT);
        CHECK_EQ(s.session.GetBodies()[0].box.z, HEIGHT);
    }
}

int main()
{
    CheckSpawn();
    CheckChain();
    CheckStops();
    CheckWalls();
    CheckRandomTime();
    CheckEnemyAi();
    CheckPit();
    CheckCarry();
    CheckWalkCycle();
    CheckLongList();
    CheckSameTickGuard();
    CheckOutOfProgram();
    CheckItemRuleZero();
    CheckRotation();
    CheckBindingSize();
    CheckHostileStep();
    CheckRiderPassesPlayer();
    CheckSteps();
    CheckHold();
    CheckMissingSpawnPose();
    CheckWideRoom();
    CheckVerticalSteps();
    CheckJumpAndGravity();
    CheckUntilCollision();
    CheckAbsolute();
    CheckResetToInitParams();
    CheckMoveUpToInitPos();
    CheckCrush();
    CheckVerticalRiders();
    CheckSpeedUndo();
    CheckCrushMisses();
    CheckVerticalStepEdges();
    CheckSinkPastLedge();
    CheckResetPose();
    CheckHiddenSpawn();
    std::printf("entity_behaviours_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
