// behaviour_commands_test: the second batch of behaviour commands (src/BehaviourCommands.cpp) in the
// game's frame (RoomSession), on hand-made rooms and scripts. Needs no ROM or archive.
// - RepeatBegin and RepeatEnd: the block run its count of times, back to its start in the same tick;
//   a block that never ends a tick runs all its rounds in one (256 from a count of 0), but one
//   entered again and again in a tick (a loop round it) is undone, its sounds with it;
// - SetTargetPosition and MoveToTargetPosition: to the target a step a tick, then on;
// - FollowPlayerWithJump and FollowPlayerNoJump: towards the player, standing off; a ledge one level
//   up jumped onto, or not; FleePlayer: away;
// - MakeVisible and MakeInvisible (IF_NO_DRAW: not drawn, still solid), Hide (SF_HIDDEN),
//   ShowWhenCollisionClear (waits for a sprite or the player to leave, a sprite standing on it
//   too), DespawnEntity (parked, the script staying on it);
// - MakeHostile (both flags, the type's enemy stats; a hostile mover's step hits the player) and
//   MakeNonHostile; WaitSpriteNotHostile and SetEntitySpeed on another room slot, on one past the
//   game's 15 (a room of 20), and on one past the room's entities (logged);
// - EnableWalkBackwards: the walk pose turned round, the cycle counting down; DisableWalkBackwards;
// - DecayFlash's flips and end; FlashSpinAppear's quarter turns, posed as SetSpriteRotationAnimFlags
//   poses them (no ghost's spawn pose; an ambush keeps its flip, its combat flags CF_ALT_ANIM_BANK
//   alone);
// - PlaySound: the frame's sounds after the player's (its landing's too), music logged;
// - PlaybackInput, ResetPlayback and LockPlayerInput (src/BehaviourPlayback.cpp): the sequence
//   started in the tick, played from the next frame (an index of $80 or more plays 0); a stop that
//   keeps the offset; the lock, both copies of the player's action cleared in the tick, the command
//   after it run in the same tick; the later of two locks in a tick owns it; a tick undone as a loop
//   (LOOP_VISITS) takes the playback and the action back with it; a stop's owner is who stopped it;
// - RotatePlayer: the player's facing and idle pose (a walking player's cycle restarts from it);
//   LoadSprites keeps an earlier entity's turned pose (its pose reset made the pose at once), but
//   not a hidden one's with its layout dirty (its AC_FRAME_DIRTY kept); a tick undone as a loop
//   takes the facing and pose back.
// Exits 1 if a check fails.
#include "../collision/Check.h"
#include "../collision/PlaybackFixture.h"

#include "RoomSession.h"
#include "SoundIds.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using Stop = BehaviourState::Stop;

    constexpr uint16_t TYPE = 1;
    constexpr uint16_t ENEMY_TYPE = 2; // A type with enemy stats (but no enemy AI)
    constexpr uint16_t GHOST_TYPE = 3;  // Drawn with GHOST_SPRITE
    constexpr uint16_t AMBUSH_TYPE = 4; // Drawn with AMBUSH_SPRITE, with enemy stats
    constexpr uint16_t IDLER_TYPE = 5;  // Drawn with IDLER_SPRITE
    constexpr uint8_t SPRITE = 1;
    // Sprites with spawn poses: the ghost's (flipped with its facing) and an ambush's (not)
    constexpr uint8_t GHOST_SPRITE = 2;
    constexpr uint8_t AMBUSH_SPRITE = 3;
    constexpr uint8_t IDLER_SPRITE = 4; // Two idle frames: its idle cycle counts (AnimPhase)
    constexpr uint8_t GHOST_ANIMATION = 2;
    constexpr uint8_t AMBUSH_ANIMATION = 6;
    constexpr uint8_t AMBUSH_FRAME = 3;
    constexpr int HEIGHT = 16;
    constexpr int ATTACK = 3;

    // Command bytes made up for these scripts, none the game's (but Pause's 0: a word of 0 halts),
    // and their records' sizes as liblandstalker gives them
    enum Cmd : uint8_t
    {
        PAUSE = 0x00,
        MOVE_TIMED = 0x31,
        GOTO = 0x32,
        SET_SPEED_2 = 0x33,
        REPEAT_BEGIN = 0x34,
        REPEAT_END = 0x35,
        SET_TARGET = 0x36,
        MOVE_TO_TARGET = 0x37,
        FOLLOW_JUMP = 0x38,
        FOLLOW_NO_JUMP = 0x39,
        FLEE = 0x3A,
        MAKE_VISIBLE = 0x3B,
        MAKE_INVISIBLE = 0x3C,
        HIDE = 0x3D,
        SHOW_WHEN_CLEAR = 0x3E,
        DESPAWN = 0x3F,
        MAKE_HOSTILE = 0x40,
        MAKE_NON_HOSTILE = 0x41,
        WAIT_NOT_HOSTILE = 0x42,
        SET_ENTITY_SPEED = 0x43,
        ENABLE_BACKWARDS = 0x44,
        DISABLE_BACKWARDS = 0x45,
        DECAY_FLASH = 0x46,
        FLASH_SPIN_APPEAR = 0x47,
        FLASH_SPIN_DISAPPEAR = 0x48,
        PLAY_SOUND = 0x49,
        TURN_180_IMMEDIATE = 0x4A,
        PLAYBACK_INPUT = 0x4B,
        RESET_PLAYBACK = 0x4C,
        LOCK_PLAYER_INPUT = 0x4D,
        ROTATE_PLAYER = 0x4E,
        TURN_SE_IMMEDIATE = 0x4F,
    };
    BehaviourProgram::Commands MakeCommands()
    {
        BehaviourProgram::Commands c;
        c[PAUSE] = BehaviourProgram::Command{"Pause", 2, 0};
        c[MOVE_TIMED] = BehaviourProgram::Command{"MoveTimed", 2, 0};
        c[GOTO] = BehaviourProgram::Command{"GoToInstruction", 2, 1};
        c[SET_SPEED_2] = BehaviourProgram::Command{"SetSpeed2", 1, 0};
        c[REPEAT_BEGIN] = BehaviourProgram::Command{"RepeatBegin", 2, 0};
        c[REPEAT_END] = BehaviourProgram::Command{"RepeatEnd", 1, 0};
        c[SET_TARGET] = BehaviourProgram::Command{"SetTargetPosition", 5, 0};
        c[MOVE_TO_TARGET] = BehaviourProgram::Command{"MoveToTargetPosition", 1, 0};
        c[FOLLOW_JUMP] = BehaviourProgram::Command{"FollowPlayerWithJump", 2, 0};
        c[FOLLOW_NO_JUMP] = BehaviourProgram::Command{"FollowPlayerNoJump", 2, 0};
        c[FLEE] = BehaviourProgram::Command{"FleePlayer", 2, 0};
        c[MAKE_VISIBLE] = BehaviourProgram::Command{"MakeVisible", 1, 0};
        c[MAKE_INVISIBLE] = BehaviourProgram::Command{"MakeInvisible", 1, 0};
        c[HIDE] = BehaviourProgram::Command{"Hide", 1, 0};
        c[SHOW_WHEN_CLEAR] = BehaviourProgram::Command{"ShowWhenCollisionClear", 1, 0};
        c[DESPAWN] = BehaviourProgram::Command{"DespawnEntity", 1, 0};
        c[MAKE_HOSTILE] = BehaviourProgram::Command{"MakeHostile", 1, 0};
        c[MAKE_NON_HOSTILE] = BehaviourProgram::Command{"MakeNonHostile", 1, 0};
        c[WAIT_NOT_HOSTILE] = BehaviourProgram::Command{"WaitSpriteNotHostile", 2, 0};
        c[SET_ENTITY_SPEED] = BehaviourProgram::Command{"SetEntitySpeed", 3, 0};
        c[ENABLE_BACKWARDS] = BehaviourProgram::Command{"EnableWalkBackwards", 1, 0};
        c[DISABLE_BACKWARDS] = BehaviourProgram::Command{"DisableWalkBackwards", 1, 0};
        c[DECAY_FLASH] = BehaviourProgram::Command{"DecayFlash", 2, 0};
        c[FLASH_SPIN_APPEAR] = BehaviourProgram::Command{"FlashSpinAppear", 2, 0};
        c[FLASH_SPIN_DISAPPEAR] = BehaviourProgram::Command{"FlashSpinDisappear", 2, 0};
        c[PLAY_SOUND] = BehaviourProgram::Command{"PlaySound", 2, 0};
        c[TURN_180_IMMEDIATE] = BehaviourProgram::Command{"Turn180Immediate", 1, 0};
        c[PLAYBACK_INPUT] = BehaviourProgram::Command{"PlaybackInput", 2, 0};
        c[RESET_PLAYBACK] = BehaviourProgram::Command{"ResetPlayback", 1, 0};
        c[LOCK_PLAYER_INPUT] = BehaviourProgram::Command{"LockPlayerInput", 1, 0};
        c[ROTATE_PLAYER] = BehaviourProgram::Command{"RotatePlayer", 2, 0};
        c[TURN_SE_IMMEDIATE] = BehaviourProgram::Command{"TurnSEImmediate", 1, 0};
        return c;
    }

    // The scripts, by id
    enum Script : uint16_t
    {
        HALT,           // Pause 0
        REPEAT,         // RepeatBegin 3, MoveTimed 2, RepeatEnd, Pause 0
        REPEAT_ROUNDS,  // RepeatBegin 0, PlaySound $41, RepeatEnd, Pause 0: 256 rounds in a tick
        REPEAT_LOOP,    // RepeatBegin 3, RepeatEnd, GoToInstruction 0: a loop round the block
        TO_TARGET,      // SetTargetPosition (336, 328), MoveToTargetPosition, Pause 0
        FOLLOW,         // FollowPlayerWithJump 60, Pause 0
        FOLLOW_STILL,   // FollowPlayerNoJump 60, Pause 0
        FLEE_PLAYER,    // FleePlayer 10, Pause 0
        INVISIBLE,      // MakeInvisible, Pause 3, MakeVisible, Pause 0
        HIDE_SHOW,      // Hide, Pause 2, ShowWhenCollisionClear, Pause 0
        WALK_AWAY,      // MoveTimed 30, Pause 0
        DESPAWN_NOW,    // DespawnEntity, SetSpeed2, Pause 0
        HOSTILE,        // MakeHostile, Pause 5, MakeNonHostile, Pause 0
        HOSTILE_WALK,   // MakeHostile, MoveTimed 0
        WAIT_SLOT_0,    // WaitSpriteNotHostile 0, SetEntitySpeed 0 2, Pause 0
        PAST_SLOTS,     // SetEntitySpeed 40 2, WaitSpriteNotHostile 40, Pause 0
        BACKWARDS,      // EnableWalkBackwards, MoveTimed 8, DisableWalkBackwards, MoveTimed 8, Pause 0
        FLASH,          // DecayFlash 0, Pause 0
        SPIN,           // FlashSpinAppear 0, Pause 0
        SOUND,          // PlaySound $73, PlaySound $0B, Pause 0
        SOUND_EACH,     // PlaySound $73, Pause 1, GoToInstruction 0: a sound each tick
        HIDE_SHOW_NEXT, // Hide, Pause 1, ShowWhenCollisionClear, Pause 0
        WAIT,           // Pause 200
        WAIT_SLOT_17,   // WaitSpriteNotHostile 17, SetEntitySpeed 17 2, Pause 0
        HOSTILE_SPIN,   // MakeHostile, FlashSpinAppear 0, Pause 0
        TURN_DESPAWN,   // Turn180Immediate, DespawnEntity
        PLAY_STOP,      // PlaybackInput 10, Pause 3, ResetPlayback, Pause 0
        PLAY_HIGH,      // PlaybackInput $80, Pause 0: sequence 0
        LOCK,           // LockPlayerInput, SetSpeed2, Pause 0
        PLAY_LOCK_LOOP, // PlaybackInput 10, LockPlayerInput, GoToInstruction 0: a loop round both
        ROTATE,         // RotatePlayer 1, Pause 0
        TURN_SE,        // TurnSEImmediate, Pause 0
        ROTATE_LATE,    // Pause 8, RotatePlayer 1, Pause 0
        ROTATE_LOOP,    // RotatePlayer 1, GoToInstruction 0: a loop in a tick
        HIDE_TURN_SE,   // Hide, TurnSEImmediate, Pause 0
        SOUND_ODD,      // PlaySound $00, $F0, $FC, $85, Pause 0
        SCRIPT_COUNT,
    };
    // ROTATE_LATE's turn of a player walking south-east from the first frame: the frame it runs
    // (0-based), and the walk's frame then, and without it
    constexpr int ROTATE_FRAME = 8;
    constexpr unsigned ROTATED_WALK_FRAME = 1;
    constexpr unsigned UNROTATED_WALK_FRAME = 3;
    constexpr uint16_t TARGET_X = 21 * 16;
    constexpr uint16_t TARGET_Y = 20 * 16 + 8;
    std::vector<std::vector<uint8_t>> MakeScripts()
    {
        std::vector<std::vector<uint8_t>> s(SCRIPT_COUNT);
        s[HALT] = {PAUSE, 0};
        s[REPEAT] = {REPEAT_BEGIN, 3, MOVE_TIMED, 2, REPEAT_END, PAUSE, 0};
        s[REPEAT_ROUNDS] = {REPEAT_BEGIN, 0, PLAY_SOUND, 0x41, REPEAT_END, PAUSE, 0};
        s[REPEAT_LOOP] = {REPEAT_BEGIN, 3, REPEAT_END, GOTO, static_cast<uint8_t>(-3)};
        s[TO_TARGET] = {SET_TARGET, TARGET_X >> 8, TARGET_X & 0xFF, TARGET_Y >> 8, TARGET_Y & 0xFF, MOVE_TO_TARGET, PAUSE, 0};
        s[FOLLOW] = {FOLLOW_JUMP, 60, PAUSE, 0};
        s[FOLLOW_STILL] = {FOLLOW_NO_JUMP, 60, PAUSE, 0};
        s[FLEE_PLAYER] = {FLEE, 10, PAUSE, 0};
        s[INVISIBLE] = {MAKE_INVISIBLE, PAUSE, 3, MAKE_VISIBLE, PAUSE, 0};
        s[HIDE_SHOW] = {HIDE, PAUSE, 2, SHOW_WHEN_CLEAR, PAUSE, 0};
        s[WALK_AWAY] = {MOVE_TIMED, 30, PAUSE, 0};
        s[DESPAWN_NOW] = {DESPAWN, SET_SPEED_2, PAUSE, 0};
        s[HOSTILE] = {MAKE_HOSTILE, PAUSE, 5, MAKE_NON_HOSTILE, PAUSE, 0};
        s[HOSTILE_WALK] = {MAKE_HOSTILE, MOVE_TIMED, 0};
        s[WAIT_SLOT_0] = {WAIT_NOT_HOSTILE, 0, SET_ENTITY_SPEED, 0, 2, PAUSE, 0};
        s[PAST_SLOTS] = {SET_ENTITY_SPEED, 40, 2, WAIT_NOT_HOSTILE, 40, PAUSE, 0};
        s[BACKWARDS] = {ENABLE_BACKWARDS, MOVE_TIMED, 8, DISABLE_BACKWARDS, MOVE_TIMED, 8, PAUSE, 0};
        s[FLASH] = {DECAY_FLASH, 0, PAUSE, 0};
        s[SPIN] = {FLASH_SPIN_APPEAR, 0, PAUSE, 0};
        s[SOUND] = {PLAY_SOUND, 0x73, PLAY_SOUND, 0x0B, PAUSE, 0};
        s[SOUND_EACH] = {PLAY_SOUND, 0x73, PAUSE, 1, GOTO, static_cast<uint8_t>(-4)};
        s[SOUND_ODD] = {PLAY_SOUND, 0x00, PLAY_SOUND, 0xF0, PLAY_SOUND, 0xFC, PLAY_SOUND, 0x85, PAUSE, 0};
        s[HIDE_SHOW_NEXT] = {HIDE, PAUSE, 1, SHOW_WHEN_CLEAR, PAUSE, 0};
        s[WAIT] = {PAUSE, 200};
        s[WAIT_SLOT_17] = {WAIT_NOT_HOSTILE, 17, SET_ENTITY_SPEED, 17, 2, PAUSE, 0};
        s[HOSTILE_SPIN] = {MAKE_HOSTILE, FLASH_SPIN_APPEAR, 0, PAUSE, 0};
        s[TURN_DESPAWN] = {TURN_180_IMMEDIATE, DESPAWN};
        s[PLAY_STOP] = {PLAYBACK_INPUT, 10, PAUSE, 3, RESET_PLAYBACK, PAUSE, 0};
        s[PLAY_HIGH] = {PLAYBACK_INPUT, 0x80, PAUSE, 0};
        s[LOCK] = {LOCK_PLAYER_INPUT, SET_SPEED_2, PAUSE, 0};
        s[PLAY_LOCK_LOOP] = {PLAYBACK_INPUT, 10, LOCK_PLAYER_INPUT, GOTO, static_cast<uint8_t>(-3)};
        s[ROTATE] = {ROTATE_PLAYER, 1, PAUSE, 0};
        s[TURN_SE] = {TURN_SE_IMMEDIATE, PAUSE, 0};
        s[ROTATE_LATE] = {PAUSE, 8, ROTATE_PLAYER, 1, PAUSE, 0};
        s[ROTATE_LOOP] = {ROTATE_PLAYER, 1, GOTO, static_cast<uint8_t>(-2)};
        s[HIDE_TURN_SE] = {HIDE, TURN_SE_IMMEDIATE, PAUSE, 0};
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
        return std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram(lengths, bytes, MakeCommands()), spawn, {}});
    }

    std::vector<std::string> logs;

    RoomEntities::Data MakeEntityData()
    {
        auto types = std::make_shared<EntityTypes>();
        (*types)[TYPE] = EntityType{"Walker", SPRITE, {}, {}, 0, {}, {}};
        EntityType enemy{"Enemy", SPRITE, {}, {}, 0, {}, {}};
        enemy.enemy_stats = EntityType::EnemyStats{0xFF, ATTACK, 0, 0, 0, 0};
        (*types)[ENEMY_TYPE] = enemy;
        (*types)[GHOST_TYPE] = EntityType{"Ghost", GHOST_SPRITE, {}, {}, 0, {}, {}};
        EntityType ambush{"Ambush", AMBUSH_SPRITE, {}, {}, 0, {}, {}};
        ambush.enemy_stats = enemy.enemy_stats;
        (*types)[AMBUSH_TYPE] = ambush;
        (*types)[IDLER_TYPE] = EntityType{"Idler", IDLER_SPRITE, {}, {}, 0, {}, {}};
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->enemy_stats = {0xFF, 7, 0x7F, 8}; // combat.yaml's enemy_stats: GetEnemyStats' decode
        rules->first_item_type = 0xC0;
        rules->item_sprite = SPRITE;
        rules->speeds = {0, 1, 2, 4, 8, 0, 0, 0};
        rules->spawn_poses[GHOST_SPRITE] = {GHOST_ANIMATION, 0, true};
        rules->spawn_poses[AMBUSH_SPRITE] = {AMBUSH_ANIMATION, AMBUSH_FRAME, false};
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = 16;
        sheet->origin_x = sheet->origin_y = 8;
        sheet->size = 8;
        sheet->height = HEIGHT;
        sheet->frames = {std::vector<uint8_t>(256, 1)};
        // Four walk frames in each animation
        sheet->animations.assign(10, {0, 0, 0, 0});
        RoomEntities::Data data;
        data.behaviours = MakeBehaviours();
        data.types = types;
        data.rules = rules;
        data.sheets = [sheet](uint8_t id)
        { return id == SPRITE || id == GHOST_SPRITE || id == AMBUSH_SPRITE ? sheet : nullptr; };
        auto idler = std::make_shared<SpriteSheet>(*sheet);
        idler->animation_flags = 0;
        const auto sheets = data.sheets;
        data.sheets = [sheets, idler](uint8_t id) { return id == IDLER_SPRITE ? idler : sheets(id); };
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
    constexpr uint16_t LEDGE = 0x0100; // One level up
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

    // An entity at cell (x, y), of speed index 1 (a pixel a step)
    RoomEntity MakeEntity(int x, int y, uint16_t behaviour, Facing facing = Facing::NORTH_EAST, bool gravity = false)
    {
        RoomEntity entity;
        entity.type = TYPE;
        entity.position = EntityPosition{x, y, 8, 8, 0, facing};
        entity.behaviour = behaviour;
        entity.speed = 1;
        entity.no_pickup = true;
        entity.no_gravity = !gravity;
        return entity;
    }

    // The player in the room's far corner, out of every entity's way
    const EntityPosition PLAYER{29, 29, 8, 8, 0, Facing::SOUTH_WEST};

    struct Session
    {
        RoomSession session;
        explicit Session(RoomGraphics room, const EntityPosition& player = PLAYER)
            : session([](uint16_t) { return MakeRoom(); }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData())
        {
            session.Enter(std::move(room), player);
        }
        const BehaviourState& State(std::size_t k) const { return session.GetBehaviours().GetEntities().at(k).state; }
        const SpriteBody& Body(std::size_t k) const { return session.GetBodies().at(k + 1); }
        const SpriteBody& Player() const { return session.GetBodies().at(0); }
        const ControllerPlayback& Playback() { return session.GetPlayback(); }
        const RoomEntities::Entity& Entity(std::size_t k) const { return session.GetEntities().GetEntities().at(k); }
        const BehaviourProgram& Program() const
        {
            static const auto data = MakeBehaviours();
            return data->program;
        }
        void Tick(int frames = 1)
        {
            for (int i = 0; i < frames; ++i)
            {
                session.OnTick(Joypad{});
            }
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

    constexpr uint16_t Centre(int cell)
    {
        return static_cast<uint16_t>(cell * 16 + 8);
    }

    // The sprites the session shows, in order: each entity's index, -1 for the player
    std::vector<int> Shown(const Session& s)
    {
        std::vector<int> shown;
        for (const auto& sprite : s.session.GetSprites())
        {
            shown.push_back(sprite.entity ? static_cast<int>(*sprite.entity) : -1);
        }
        return shown;
    }
    bool IsShown(const Session& s, int entity)
    {
        const std::vector<int> shown = Shown(s);
        return std::find(shown.begin(), shown.end(), entity) != shown.end();
    }
    std::vector<int> Without(std::vector<int> shown, int entity)
    {
        shown.erase(std::remove(shown.begin(), shown.end(), entity), shown.end());
        return shown;
    }

    // The player near the room's middle, for the sprites round (20, 20) to be on the game's screen
    const EntityPosition NEAR_PLAYER{24, 24, 8, 8, 0, Facing::SOUTH_WEST};

    // The block of two steps runs three times: back to its start in the tick its end is reached
    void CheckRepeat()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, REPEAT));
        Session s(std::move(room));
        s.Tick();
        CHECK_EQ(s.State(0).repeat_count, 3);
        CHECK_EQ(s.State(0).repeat_ptr, s.Program().GetScriptStart(REPEAT) + 2);
        CHECK_EQ(s.Body(0).centre_y, Centre(20) - 1);
        // The block's end and its start again in the tick of its second step
        s.Tick();
        CHECK_EQ(s.Body(0).centre_y, Centre(20) - 3);
        CHECK_EQ(s.State(0).repeat_count, 2);
        CHECK_EQ(s.State(0).cmd, MOVE_TIMED);
        s.Tick(2);
        CHECK_EQ(s.Body(0).centre_y, Centre(20) - 6);
        CHECK_EQ(s.State(0).repeat_count, 0);
        CHECK_EQ(s.State(0).Word(), 0);
        s.Tick(5);
        CHECK_EQ(s.Body(0).centre_y, Centre(20) - 6);
    }

    // RepeatBegin 0 with the count 0 goes round 256 times in one tick, as the game does (each round
    // with another count: not a loop), then on past RepeatEnd. A loop round a block, which comes back
    // to the same counts, is undone each tick, its sounds too.
    void CheckRepeatRounds()
    {
        {
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(20, 20, REPEAT_ROUNDS));
            Session s(std::move(room));
            s.Tick();
            CHECK(s.State(0).stopped == Stop::NONE);
            CHECK_EQ(s.session.GetEvents().script_sound_count, 256u);
            CHECK_EQ(s.session.GetEvents().sounds.size(), 256u);
            CHECK_EQ(s.State(0).repeat_count, 0);
            CHECK_EQ(s.State(0).ptr, s.Program().GetScriptStart(REPEAT_ROUNDS) + 5);
            CHECK_EQ(s.State(0).Word(), 0);
            s.Tick();
            CHECK_EQ(s.session.GetEvents().script_sound_count, 0u);
        }
        logs.clear();
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, REPEAT_LOOP));
        Session s(std::move(room));
        s.Tick();
        CHECK(s.State(0).stopped == Stop::LOOP);
        CHECK_EQ(s.State(0).ptr, s.Program().GetScriptStart(REPEAT_LOOP));
        CHECK_EQ(s.State(0).repeat_count, 0);
        CHECK_EQ(CountLogs("goes round a loop"), 1u);
    }

    // To the target, a step a tick (turned to it), then on at once
    void CheckMoveToTarget()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, TO_TARGET));
        Session s(std::move(room));
        s.Tick();
        CHECK_EQ(s.State(0).target_x, TARGET_X);
        CHECK_EQ(s.State(0).target_y, TARGET_Y);
        CHECK(s.Body(0).facing == SpriteBody::FACING_SE);
        CHECK_EQ(s.Body(0).centre_x, Centre(20) + 1);
        CHECK_EQ(s.State(0).cmd, MOVE_TO_TARGET);
        s.Tick(20);
        // There as its centre & $FFFC is the target's
        CHECK_EQ(s.Body(0).centre_x & 0xFFFC, TARGET_X);
        CHECK_EQ(s.Body(0).centre_y, Centre(20));
        CHECK_EQ(s.State(0).Word(), 0);
    }

    // Towards the player, standing off within $0F; jumping onto a ledge one level up in the way, or
    // (no jump) standing at it
    void CheckFollow()
    {
        {
            RoomGraphics room = MakeRoom();
            room.entities.push_back(MakeEntity(18, 20, FOLLOW));
            Session s(std::move(room), EntityPosition{24, 20, 8, 8, 0, Facing::SOUTH_WEST});
            s.Tick(60);
            CHECK(s.Body(0).centre_x > Centre(18) + 40);
            CHECK(s.Body(0).box.x_end <= s.Player().box.x_start);
            CHECK_EQ(s.Body(0).centre_y, Centre(20));
        }
        for (const uint16_t script : {FOLLOW, FOLLOW_STILL})
        {
            RoomGraphics room = MakeRoom();
            for (int y = 13; y < 31; ++y)
            {
                SetCell(room, 21, y, LEDGE);
                SetCell(room, 22, y, LEDGE);
                SetCell(room, 23, y, LEDGE);
                SetCell(room, 24, y, LEDGE);
            }
            room.entities.push_back(MakeEntity(18, 20, script, Facing::NORTH_EAST, true));
            Session s(std::move(room), EntityPosition{24, 20, 8, 8, 16, Facing::SOUTH_WEST});
            bool jumped = false;
            for (int i = 0; i < 60; ++i)
            {
                s.Tick();
                jumped = jumped || (s.Body(0).action & SpriteBody::ACT_JUMP);
            }
            if (script == FOLLOW)
            {
                CHECK(jumped);
                CHECK_EQ(s.Body(0).box.z, 16);
                CHECK(s.Body(0).centre_x >= Centre(21));
            }
            else
            {
                CHECK(!jumped);
                CHECK_EQ(s.Body(0).box.z, 0);
                CHECK(s.Body(0).centre_x < 21 * 16);
            }
        }
    }

    // Within $0F of the player in the distances' low bytes, $100 away along x: it steps away (the
    // game's quirk)
    void CheckFollowLowByte()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(14, 20, FOLLOW, Facing::NORTH_WEST));
        Session s(std::move(room), EntityPosition{30, 20, 8, 8, 0, Facing::SOUTH_WEST});
        CHECK_EQ(s.Player().centre_x - s.Body(0).centre_x, 0x100);
        s.Tick(4);
        CHECK(s.Body(0).centre_x < Centre(14));
        CHECK_EQ(s.Body(0).centre_y, Centre(20));
    }

    // Away from the player
    void CheckFlee()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, FLEE_PLAYER, Facing::SOUTH_EAST));
        Session s(std::move(room), EntityPosition{23, 23, 8, 8, 0, Facing::SOUTH_WEST});
        s.Tick(10);
        CHECK(s.Body(0).centre_x < Centre(20) || s.Body(0).centre_y < Centre(20));
        CHECK(s.Body(0).centre_x <= Centre(20) && s.Body(0).centre_y <= Centre(20));
        s.Tick();
        CHECK_EQ(s.State(0).Word(), 0);
    }

    // IF_NO_DRAW: not drawn (out of the session's sprites, the others in the order they were), but
    // solid; then drawn again
    void CheckVisible()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, INVISIBLE));
        room.entities.push_back(MakeEntity(22, 20, HALT));
        Session s(std::move(room), NEAR_PLAYER);
        const std::vector<int> before = Shown(s);
        CHECK_EQ(before.size(), 3u);
        CHECK(IsShown(s, 0));
        s.Tick();
        CHECK(s.Body(0).interact & SpriteBody::IF_NO_DRAW);
        CHECK(s.Entity(0).no_draw);
        CHECK(!(s.Body(0).state_flags & SpriteBody::SF_HIDDEN));
        CHECK(!IsShown(s, 0));
        CHECK(Shown(s) == Without(before, 0));
        s.Tick(3);
        CHECK(!(s.Body(0).interact & SpriteBody::IF_NO_DRAW));
        CHECK(!s.Entity(0).no_draw);
        CHECK(Shown(s) == before);
    }

    // Hidden at once; shown once no sprite overlaps it (the walker leaving)
    void CheckHideShow()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, HIDE_SHOW));
        room.entities.push_back(MakeEntity(20, 20, WALK_AWAY)); // On it, walking off north-east
        Session s(std::move(room));
        s.Tick();
        CHECK(s.Body(0).state_flags & SpriteBody::SF_HIDDEN);
        CHECK(s.Entity(0).hidden);
        s.Tick(3);
        CHECK_EQ(s.State(0).cmd, SHOW_WHEN_CLEAR);
        CHECK(s.Body(0).state_flags & SpriteBody::SF_HIDDEN);
        s.Tick(20);
        CHECK(!(s.Body(0).state_flags & SpriteBody::SF_HIDDEN));
        CHECK(!s.Entity(0).hidden);
        CHECK_EQ(s.State(0).Word(), 0);
        // The player in the way keeps it hidden
        RoomGraphics again = MakeRoom();
        again.entities.push_back(MakeEntity(20, 20, HIDE_SHOW));
        Session p(std::move(again), EntityPosition{20, 20, 8, 8, 0, Facing::SOUTH_WEST});
        p.Tick(10);
        CHECK(p.Body(0).state_flags & SpriteBody::SF_HIDDEN);
        CHECK_EQ(p.State(0).cmd, SHOW_WHEN_CLEAR);
        // A sprite that stood on it, sinking into it once it is hidden, keeps it waiting from the
        // first tick (CheckForCollision, which has no exemption for a sprite standing on the mover)
        RoomGraphics rider = MakeRoom();
        rider.entities.push_back(MakeEntity(20, 20, HIDE_SHOW_NEXT));
        RoomEntity on_top = MakeEntity(20, 20, WAIT, Facing::NORTH_EAST, true);
        on_top.position.z = HEIGHT + 1;
        rider.entities.push_back(on_top);
        Session r(std::move(rider));
        r.Tick();
        CHECK_EQ(r.Body(1).box.z, r.Body(0).box.z_end + 1);
        // Standing on it as the tick starts (FindSpritesUnderneath), then a step down into it
        r.Tick();
        CHECK_EQ(r.Body(1).box.z, r.Body(0).box.z_end);
        CHECK_EQ(r.Body(1).underneath, 1);
        CHECK_EQ(r.State(0).cmd, SHOW_WHEN_CLEAR);
        CHECK(r.Body(0).state_flags & SpriteBody::SF_HIDDEN);
        r.Tick(20);
        CHECK(r.Body(0).state_flags & SpriteBody::SF_HIDDEN);
    }

    // Parked, the script staying on the command
    void CheckDespawn()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, DESPAWN_NOW));
        Session s(std::move(room));
        s.Tick(3);
        CHECK(s.Body(0).parked != SpriteBody::Parked::NO);
        CHECK(s.Body(0).state_flags & SpriteBody::SF_HIDDEN);
        CHECK_EQ(s.State(0).cmd, DESPAWN);
        CHECK_EQ(s.State(0).ptr, s.Program().GetScriptStart(DESPAWN_NOW));
        CHECK_EQ(s.Body(0).speed, 1);
    }

    // Both flags and the type's stats; then neither flag. Another entity waits for it, then sets its
    // speed.
    void CheckHostile()
    {
        RoomGraphics room = MakeRoom();
        RoomEntity enemy = MakeEntity(20, 20, HOSTILE);
        enemy.type = ENEMY_TYPE;
        room.entities.push_back(enemy);
        room.entities.push_back(MakeEntity(24, 20, WAIT_SLOT_0));
        Session s(std::move(room));
        CHECK(!s.session.GetBehaviours().GetEntities().at(0).InitiallyHostile());
        s.Tick();
        CHECK(s.Body(0).interact & SpriteBody::IF_HOSTILE);
        CHECK(s.session.GetBehaviours().GetEntities().at(0).InitiallyHostile());
        CHECK_EQ(s.Body(0).attack_strength, ATTACK << 8);
        CHECK(s.Body(0).combat_flags & SpriteBody::CF_INVINCIBLE);
        CHECK_EQ(s.State(1).cmd, WAIT_NOT_HOSTILE);
        s.Tick(5);
        CHECK(!(s.Body(0).interact & SpriteBody::IF_HOSTILE));
        CHECK(!s.session.GetBehaviours().GetEntities().at(0).InitiallyHostile());
        CHECK_EQ(s.Body(0).speed, 2);
        CHECK_EQ(s.State(1).Word(), 0);
    }

    // A hostile mover's step into the player hits them
    void CheckHostileStep()
    {
        RoomGraphics room = MakeRoom();
        RoomEntity walker = MakeEntity(20, 20, HOSTILE_WALK);
        walker.type = ENEMY_TYPE;
        room.entities.push_back(walker);
        Session s(std::move(room), EntityPosition{20, 19, 8, 8, 0, Facing::SOUTH_WEST});
        s.Tick(2);
        const auto& hit = s.session.GetEvents().pending_hit;
        CHECK(hit.has_value());
        if (hit)
        {
            CHECK_EQ(hit->code, 0x40);
            CHECK_EQ(hit->attacker, 1);
            CHECK_EQ(hit->strength, ATTACK << 8);
        }
    }

    // A slot past the room's entities: nothing there, logged
    void CheckPastSlots()
    {
        logs.clear();
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, PAST_SLOTS));
        Session s(std::move(room));
        s.Tick();
        CHECK_EQ(s.State(0).Word(), 0);
        CHECK_EQ(CountLogs("SetEntitySpeed names room slot 40"), 1u);
        CHECK_EQ(CountLogs("WaitSpriteNotHostile names room slot 40"), 1u);
    }

    // Room slot 17 in a room of 20 entities is its 18th entity, as any other: waited for, its speed
    // set, the others' left
    void CheckSlotsPast15()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(14, 14, WAIT_SLOT_17));
        for (int i = 1; i < 20; ++i)
        {
            RoomEntity entity = MakeEntity(14 + (i % 8) * 2, 14 + (i / 8) * 3, HALT);
            if (i == 17)
            {
                entity = MakeEntity(14 + (i % 8) * 2, 14 + (i / 8) * 3, HOSTILE);
                entity.type = ENEMY_TYPE;
                entity.hostile = true;
            }
            room.entities.push_back(entity);
        }
        Session s(std::move(room));
        CHECK_EQ(s.session.GetEntities().GetEntities().size(), 20u);
        s.Tick(2);
        CHECK(s.Body(17).interact & SpriteBody::IF_HOSTILE);
        CHECK_EQ(s.State(0).cmd, WAIT_NOT_HOSTILE);
        CHECK_EQ(s.Body(17).speed, 1);
        s.Tick(6);
        CHECK(!(s.Body(17).interact & SpriteBody::IF_HOSTILE));
        CHECK_EQ(s.State(0).Word(), 0);
        CHECK_EQ(s.Body(17).speed, 2);
        CHECK_EQ(s.Body(16).speed, 1);
        CHECK_EQ(s.Body(18).speed, 1);
    }

    // Walking north-east backwards: posed facing south-west, the cycle counting down; then forwards
    void CheckBackwards()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, BACKWARDS));
        Session s(std::move(room));
        s.Tick();
        CHECK(s.Body(0).combat_flags & SpriteBody::CF_WALK_BACKWARDS);
        CHECK(s.Entity(0).walk_backwards);
        CHECK_EQ(s.Body(0).centre_y, Centre(20) - 1);
        CHECK(s.Entity(0).position.facing == Facing::NORTH_EAST);
        CHECK_EQ(s.Entity(0).pose.animation, 1u); // South-west's
        const uint8_t phase = s.Entity(0).phase;
        s.Tick();
        CHECK_EQ(s.Entity(0).phase, static_cast<uint8_t>(phase - 1));
        s.Tick(8);
        CHECK(!s.Entity(0).walk_backwards);
        CHECK_EQ(s.Entity(0).pose.animation, 0u);
    }

    // IF_NO_DRAW flipped on the table's ticks (out of the session's sprites and back); on at $4C, the
    // 27th flip leaving it undrawn
    void CheckDecayFlash()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, FLASH));
        Session s(std::move(room), NEAR_PLAYER);
        s.Tick(7);
        CHECK(!s.Entity(0).no_draw);
        CHECK(IsShown(s, 0));
        s.Tick();
        CHECK(s.Entity(0).no_draw);
        CHECK(!IsShown(s, 0));
        s.Tick();
        CHECK(!s.Entity(0).no_draw);
        CHECK(IsShown(s, 0));
        s.Tick(0x4C - 9);
        CHECK_EQ(s.State(0).cmd, PAUSE);
        CHECK(s.Entity(0).no_draw);
        s.Tick(4);
        CHECK(s.Entity(0).no_draw);
        CHECK(!IsShown(s, 0));
    }

    // A quarter turn clockwise each tick at first, posed as it would spawn facing that way
    void CheckFlashSpin()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, SPIN));
        Session s(std::move(room));
        s.Tick();
        CHECK(s.Body(0).facing == SpriteBody::FACING_SE);
        CHECK(s.Entity(0).position.facing == Facing::SOUTH_EAST);
        CHECK_EQ(s.Entity(0).pose.animation, 1u);
        CHECK(s.Entity(0).pose.hflip);
        CHECK_EQ(s.Entity(0).pose.frame, 0u);
        s.Tick();
        CHECK(s.Body(0).facing == SpriteBody::FACING_SW);
        CHECK_EQ(s.Entity(0).pose.animation, 1u);
        CHECK(!s.Entity(0).pose.hflip);
        // From a count of $2C every other tick (its count before the tick's)
        s.Tick(0x2C - 2);
        const auto turned = static_cast<uint8_t>((s.Body(0).facing + 0x40) & SpriteBody::FACING_MASK);
        s.Tick();
        CHECK_EQ(s.Body(0).facing, turned);
        s.Tick();
        CHECK_EQ(s.Body(0).facing, turned);
        s.Tick();
        CHECK_EQ(s.Body(0).facing, static_cast<uint8_t>((turned + 0x40) & SpriteBody::FACING_MASK));
    }

    // FlashSpin's pose is SetSpriteRotationAnimFlags': a ghost's is its facing's, not its spawn
    // pose; an ambush takes its ambush pose again, its flip as it was, its combat flags are
    // CF_ALT_ANIM_BANK alone (invincible no longer) and its AIState _initAmbush's $10
    void CheckFlashSpinPoses()
    {
        RoomGraphics room = MakeRoom();
        RoomEntity ghost = MakeEntity(20, 20, SPIN);
        ghost.type = GHOST_TYPE;
        room.entities.push_back(ghost);
        RoomEntity ambush = MakeEntity(23, 20, HOSTILE_SPIN);
        ambush.type = AMBUSH_TYPE;
        room.entities.push_back(ambush);
        Session s(std::move(room));
        CHECK_EQ(s.Entity(0).pose.animation, GHOST_ANIMATION);
        CHECK_EQ(s.Entity(1).pose.animation, AMBUSH_ANIMATION);
        CHECK_EQ(s.Entity(1).pose.frame, AMBUSH_FRAME);
        CHECK(!s.Entity(1).pose.hflip);
        CHECK_EQ(s.Body(1).ai_state, SpriteBody::AI_STATE_AMBUSH);
        const_cast<SpriteBody&>(s.Body(1)).ai_state = 0x33; // (as enemy AI would leave it)
        s.Tick();
        CHECK(s.Body(0).facing == SpriteBody::FACING_SE);
        CHECK_EQ(s.Entity(0).pose.animation, 1u);
        CHECK(s.Entity(0).pose.hflip);
        CHECK(s.Body(1).facing == SpriteBody::FACING_SE);
        CHECK(s.Body(1).interact & SpriteBody::IF_HOSTILE);
        CHECK_EQ(s.Body(1).combat_flags, SpriteBody::CF_ALT_ANIM_BANK);
        CHECK_EQ(s.Body(1).ai_state, SpriteBody::AI_STATE_AMBUSH);
        CHECK_EQ(s.Entity(1).pose.animation, AMBUSH_ANIMATION);
        CHECK_EQ(s.Entity(1).pose.frame, AMBUSH_FRAME);
        CHECK(!s.Entity(1).pose.hflip);
    }

    // A turn posed at once (RefreshSpriteFacing), though DespawnEntity parks it in the same tick
    void CheckTurnThenDespawn()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, TURN_DESPAWN));
        Session s(std::move(room));
        CHECK_EQ(s.Entity(0).pose.animation, 0u);
        s.Tick();
        CHECK(s.Body(0).parked != SpriteBody::Parked::NO);
        CHECK(s.Body(0).facing == SpriteBody::FACING_SW);
        CHECK_EQ(s.Entity(0).pose.animation, 1u);
        CHECK(!s.Entity(0).pose.hflip);
    }

    // The sounds after the player's, the music too: every id is the sound queue's, none logged
    void CheckSound()
    {
        logs.clear();
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, SOUND));
        Session s(std::move(room));
        s.Tick();
        const RoomSession::Events& events = s.session.GetEvents();
        CHECK_EQ(events.script_sound_count, 2u);
        CHECK_EQ(events.sounds.size(), events.script_sounds_at + 2);
        if (events.sounds.size() >= 2)
        {
            CHECK_EQ(events.sounds[events.script_sounds_at], 0x73);
            CHECK_EQ(events.sounds[events.script_sounds_at + 1], 0x0B);
        }
        CHECK_EQ(CountLogs("PlaySound"), 0u);
        {
            // Those whose word the engine's byte loses something of are said ($00, $FC, bit 7's), $F0 not
            // (the queue's wait, whatever its high byte); all queued
            RoomGraphics odd_room = MakeRoom();
            odd_room.entities.push_back(MakeEntity(20, 20, SOUND_ODD));
            Session odd(std::move(odd_room));
            odd.Tick();
            CHECK_EQ(odd.session.GetEvents().script_sound_count, 4u);
            CHECK(CountLogs("PlaySound $00") == 1 && CountLogs("PlaySound $FC") == 1 && CountLogs("PlaySound $85") == 1);
            CHECK_EQ(CountLogs("PlaySound"), 3u);
            logs.clear();
        }
        s.Tick();
        CHECK_EQ(s.session.GetEvents().script_sound_count, 0u);
        // The player landing in the tick of a script's sound: the landing's first (JumpOrFall runs
        // before UpdateEntities)
        RoomGraphics again = MakeRoom();
        again.entities.push_back(MakeEntity(20, 20, SOUND_EACH));
        Session p(std::move(again), EntityPosition{29, 29, 8, 8, 32, Facing::SOUTH_WEST});
        bool landed = false;
        for (int i = 0; i < 40 && !landed; ++i)
        {
            p.Tick();
            const RoomSession::Events& frame = p.session.GetEvents();
            if (std::find(frame.sounds.begin(), frame.sounds.end(), SoundIds::SND_LAND) == frame.sounds.end())
            {
                continue;
            }
            landed = true;
            CHECK(frame.sounds == std::vector<uint8_t>({SoundIds::SND_LAND, 0x73}));
            CHECK_EQ(frame.script_sounds_at, 1u);
            CHECK_EQ(frame.script_sound_count, 1u);
        }
        CHECK(landed);
    }
}

namespace
{
    using Owner = ControllerPlayback::Owner;

    // PlaybackInput starts the sequence in the tick (after the frame's :26: played from the next
    // frame), its owner the entity; ResetPlayback stops it and keeps the offset. An index of $80 or
    // more plays sequence 0 (ext.w: a negative index is 0).
    void CheckPlaybackInput()
    {
        const InputPlaybackRules rules = MakeInputPlayback();
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, PLAY_STOP));
        Session s(std::move(room));
        s.Tick();
        const InputPlaybackRules::Step first = rules.sequences[10].steps[0];
        CHECK_EQ(s.Playback().Word(), static_cast<uint16_t>(first.buttons << 8 | first.timer));
        CHECK(s.Playback().Sequence() == std::optional<std::size_t>(10));
        CHECK(s.Playback().GetOwner().kind == Owner::Kind::BEHAVIOUR);
        CHECK_EQ(s.Playback().GetOwner().slot, 0);
        CHECK_EQ(s.State(0).cmd, PAUSE);
        // The pad empty, the player walks the played buttons from the next frame
        s.Tick();
        CHECK_EQ(s.session.GetPlayer().GetControls(), first.buttons);
        CHECK_EQ(s.Playback().Word(), static_cast<uint16_t>(first.buttons << 8 | (first.timer - 1)));
        const uint32_t offset = s.Playback().Offset();
        s.Tick(3);
        CHECK_EQ(s.Playback().Word(), 0);
        CHECK_EQ(s.Playback().Offset(), offset);
        // Its owner the one that stopped it
        CHECK(s.Playback().GetOwner().kind == Owner::Kind::BEHAVIOUR);
        CHECK_EQ(s.Playback().GetOwner().slot, 0);
        CHECK_EQ(s.Playback().GetOwner().behaviour, PLAY_STOP);
        s.Tick();
        CHECK_EQ(s.session.GetPlayer().GetControls(), 0);

        RoomGraphics high = MakeRoom();
        high.entities.push_back(MakeEntity(20, 20, PLAY_HIGH));
        Session h(std::move(high));
        h.Tick();
        const InputPlaybackRules::Step door = rules.sequences[0].steps[0];
        CHECK_EQ(h.Playback().Word(), static_cast<uint16_t>(door.buttons << 8 | door.timer));
        CHECK(h.Playback().Sequence() == std::optional<std::size_t>(0));
    }

    // LockPlayerInput: W $00FE, and Player_Action cleared in the tick (the player's state and its
    // body both), the next command run in the same tick. Of two locks in one tick the later
    // entity's owns it.
    void CheckLockPlayerInput()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, HALT));
        room.entities.push_back(MakeEntity(22, 20, HALT));
        // Falling: an action (Player_Action's fall bit) the lock clears
        Session s(std::move(room), EntityPosition{29, 29, 8, 8, 48, Facing::SOUTH_WEST});
        s.Tick();
        CHECK(s.Player().action != 0);
        CHECK(s.session.GetPlayer().GetState().action != 0);
        // The lock this time: the entities' ticks come after the player's fall (JumpOrFall)
        RoomGraphics again = MakeRoom();
        again.entities.push_back(MakeEntity(20, 20, LOCK));
        again.entities.push_back(MakeEntity(22, 20, LOCK));
        Session t(std::move(again), EntityPosition{29, 29, 8, 8, 48, Facing::SOUTH_WEST});
        t.Tick();
        CHECK_EQ(t.Playback().Word(), ControllerPlayback::LOCK_WORD);
        CHECK_EQ(t.Player().action, 0);
        CHECK_EQ(t.session.GetPlayer().GetState().action, 0);
        CHECK_EQ(t.Body(0).speed, 2);
        CHECK_EQ(t.Body(1).speed, 2);
        CHECK(t.Playback().GetOwner().kind == Owner::Kind::BEHAVIOUR);
        CHECK_EQ(t.Playback().GetOwner().slot, 1);
        CHECK_EQ(t.Playback().GetOwner().behaviour, LOCK);
    }

    // A tick that goes round a loop is undone (LOOP_VISITS): the sequence it started and the lock it
    // took with it, and the action it cleared
    void CheckPlaybackLoopUndone()
    {
        logs.clear();
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, PLAY_LOCK_LOOP));
        Session s(std::move(room), EntityPosition{29, 29, 8, 8, 48, Facing::SOUTH_WEST});
        s.Tick();
        CHECK(s.State(0).stopped == Stop::LOOP);
        CHECK_EQ(s.Playback().Word(), 0);
        CHECK_EQ(s.Playback().Offset(), 0u);
        CHECK(s.Playback().GetOwner().kind == Owner::Kind::NONE);
        CHECK(s.Player().action != 0);
        CHECK_EQ(s.Player().action, s.session.GetPlayer().GetState().action);
        CHECK_EQ(CountLogs("goes round a loop"), 1u);
    }

    // RotatePlayer: the player's facing (BehavParam << 6) and idle pose (SetPlayerIdlePose: SE
    // flipped, animation 1); LoadSprites, after an earlier entity's turn in the same frame, leaves
    // that entity the pose its turn gave it
    void CheckRotatePlayer()
    {
        RoomGraphics room = MakeRoom();
        room.entities.push_back(MakeEntity(20, 20, TURN_SE));
        room.entities.push_back(MakeEntity(22, 20, ROTATE));
        Session s(std::move(room), EntityPosition{29, 29, 8, 8, 0, Facing::NORTH_EAST});
        CHECK_EQ(s.Entity(0).pose.animation, 0u);
        CHECK(!s.Entity(0).pose.hflip);
        s.Tick();
        CHECK(s.session.GetPlayer().GetPosition().facing == Facing::SOUTH_EAST);
        CHECK_EQ(s.Player().facing, SpriteBody::FACING_SE);
        CHECK_EQ(s.session.GetPlayer().GetPose().animation, 1u);
        CHECK(s.session.GetPlayer().GetPose().hflip);
        CHECK_EQ(s.session.GetPlayer().GetPose().frame, 0u);
        CHECK_EQ(s.State(1).cmd, PAUSE);
        CHECK(s.Body(0).facing == SpriteBody::FACING_SE);
        CHECK_EQ(s.Entity(0).pose.animation, 1u);
        CHECK(s.Entity(0).pose.hflip);
        CHECK(!s.State(0).refresh_pose);
        CHECK(!s.State(0).rotation_pose);
        CHECK(!s.Entity(0).frame_dirty);

        // A hidden entity turned before it, its layout dirty: LoadSprites leaves its AC_FRAME_DIRTY
        // (LoadSpriteFrames skips an SF_HIDDEN sprite): the pose reset stays for UpdateFrames
        RoomGraphics hidden = MakeRoom();
        hidden.entities.push_back(MakeEntity(20, 20, HIDE_TURN_SE));
        hidden.entities.push_back(MakeEntity(22, 20, ROTATE));
        Session h(std::move(hidden));
        h.Tick();
        CHECK(h.Body(0).state_flags & SpriteBody::SF_HIDDEN);
        CHECK(h.Body(0).facing == SpriteBody::FACING_SE);
        CHECK(h.Entity(0).pose.animation == 1 && h.Entity(0).pose.hflip);
        CHECK(!h.State(0).refresh_pose);
        // So UpdateFrames resets its pose (_resetFrame) and doesn't step its idle cycle, as it does
        // for one LoadSprites cleared it on (two idle frames: the cycle's count shows it)
        for (const bool hide : {true, false})
        {
            RoomGraphics idlers = MakeRoom();
            idlers.entities.push_back(MakeEntity(20, 20, hide ? HIDE_TURN_SE : TURN_SE));
            idlers.entities.back().type = IDLER_TYPE;
            idlers.entities.push_back(MakeEntity(22, 20, ROTATE));
            Session i(std::move(idlers));
            const uint8_t phase = i.Entity(0).phase;
            i.Tick();
            CHECK_EQ(i.Entity(0).phase, hide ? phase : static_cast<uint8_t>(phase + 1));
        }

        // The sprite list ended at entity 1: neither its LoadSprites nor the frame's own (:46) clears
        // RF_LAYOUT_DIRTY from the end on (ProjectAllSprites' bmi), as both do before it
        {
            RoomGraphics ended = MakeRoom();
            ended.entities.push_back(MakeEntity(20, 20, ROTATE));
            ended.entities.push_back(MakeEntity(22, 20, HALT));
            ended.entities.push_back(MakeEntity(24, 20, HALT));
            Session e(std::move(ended));
            e.session.EndSpriteList(1);
            SpriteList& bodies = const_cast<SpriteList&>(e.session.GetBodies());
            for (std::size_t i = 1; i < bodies.size(); ++i)
            {
                bodies[i].layout_dirty = true;
            }
            e.Tick();
            CHECK_EQ(e.State(0).cmd, PAUSE); // RotatePlayer has run
            CHECK(!e.Body(0).layout_dirty);
            CHECK(e.Body(1).layout_dirty);
            CHECK(e.Body(2).layout_dirty);
        }

        // The player walking south-east as it runs: their idle pose restarts the walk cycle
        // (SetPlayerIdlePose: AnimationFrame cleared, the step's phase kept), which the frame's walk
        // then steps on from; the same walk without it goes on
        RoomGraphics late = MakeRoom();
        late.entities.push_back(MakeEntity(20, 20, ROTATE_LATE));
        RoomGraphics still = MakeRoom();
        still.entities.push_back(MakeEntity(20, 20, HALT));
        const EntityPosition walker{14, 27, 8, 8, 0, Facing::SOUTH_EAST};
        Session r(std::move(late), walker);
        Session c(std::move(still), walker);
        Joypad pad;
        pad.down = pad.right = true;
        int differs = -1;
        for (int frame = 0; frame < 16 && differs < 0; ++frame)
        {
            r.session.OnTick(pad);
            c.session.OnTick(pad);
            if (r.session.GetPlayer().GetPose().frame != c.session.GetPlayer().GetPose().frame)
            {
                differs = frame;
            }
        }
        CHECK_EQ(differs, ROTATE_FRAME);
        CHECK_EQ(r.session.GetPlayer().GetPose().animation, 3u);
        CHECK_EQ(r.session.GetPlayer().GetPose().frame, ROTATED_WALK_FRAME);
        CHECK_EQ(c.session.GetPlayer().GetPose().frame, UNROTATED_WALK_FRAME);
        CHECK(r.session.GetPlayer().GetPosition().facing == Facing::SOUTH_EAST);

        // A tick undone as a loop (LOOP_VISITS): the facing and the pose as they were
        RoomGraphics loop = MakeRoom();
        loop.entities.push_back(MakeEntity(20, 20, ROTATE_LOOP));
        Session l(std::move(loop), EntityPosition{29, 29, 8, 8, 0, Facing::NORTH_EAST});
        l.Tick();
        CHECK(l.State(0).stopped == Stop::LOOP);
        CHECK(l.session.GetPlayer().GetPosition().facing == Facing::NORTH_EAST);
        CHECK_EQ(l.Player().facing, SpriteBody::FACING_NE);
        CHECK_EQ(l.session.GetPlayer().GetPose().animation, 0u);
        CHECK(!l.session.GetPlayer().GetPose().hflip);
    }
}

int main()
{
    CheckRepeat();
    CheckRepeatRounds();
    CheckMoveToTarget();
    CheckFollow();
    CheckFollowLowByte();
    CheckFlee();
    CheckVisible();
    CheckHideShow();
    CheckDespawn();
    CheckHostile();
    CheckHostileStep();
    CheckPastSlots();
    CheckSlotsPast15();
    CheckBackwards();
    CheckDecayFlash();
    CheckFlashSpin();
    CheckFlashSpinPoses();
    CheckTurnThenDespawn();
    CheckSound();
    CheckPlaybackInput();
    CheckLockPlayerInput();
    CheckPlaybackLoopUndone();
    CheckRotatePlayer();
    std::printf("behaviour_commands_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
