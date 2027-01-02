// lua_conditions_test: WaitForCondition's Lua kind (behaviour::RunLuaCondition, src/LuaConditions) in
// the game's frame (RoomSession), with a game state, on hand-made rooms and scripts, through the
// engine's WaitForCondition (src/BehaviourConditions.cpp), the conditions the test gives
// (tests/lua/LuaConditionBinding.h's table) being the behaviours' condition files (Lua: text).
// Needs no ROM or archive.
// - met: on 2 and the next command in the same tick; not met: the record kept, called again next tick;
// - room order: each waiter's writes are there for the later ones in the same tick, an earlier one's
//   next tick;
// - a tick undone (a same-tick loop) undoes the Lua's writes: flags, values, other bodies, a hide,
//   sounds and the random numbers;
// - a failure (FAULT) undoes the call's writes, stops the entity for good, logged once; state the
//   engine doesn't keep stops it UNSUPPORTED, naming the feature; with no game state flag() is that;
// - no cap: 40 entities, the 35th's read through entities();
// - values' lifetimes: room values cleared as a room loads, session values kept, saved ones dumped;
// - a not_solid write survives the frame's later RoomEntities::Sync;
// - an id with no condition: stopped UNSUPPORTED, logged once;
// - a slot past the room's entities reads as a cleared slot in the reference model's world (RamWorld,
//   what the scenarios' model runs Lua on) as in the engine's (EngineWorld), field by field;
// - 40 entities waiting on a busy condition: the frame's calls share limits.dispatch, the rest not
//   met (never stopped), the overrun logged once;
// - the player's ceiling clamps a mod's limits: a call stops at the ceiling;
// - API 3, as a room's entities spawn: the room actions' lua: entries in the chain's order, then
//   room_spawn, then the flag tables; the spawn-time writes, refused elsewhere; a failure undone
//   whole and not run again; the VM made as the first room spawns (with modules) or at the first
//   lua: entry; the budgets (limits.hooks.room_spawn, one dispatch total for the load's Lua);
// - a Lua write of an entity's facing marks its layout dirty (RF_LAYOUT_DIRTY);
// - API 4, the controller playback from a hook: the word, sequence, step and owner read during a
//   door's walk; game.play_input(k) from the frame hook, played from the next frame's :26 (owner
//   Lua); an index past the archive's raises; game.playback = $00FE locks with the offset kept;
//   game.lock_player_input() plays the lock's sequence (uses.lock) and clears the player's action;
//   the owner read is the last writer (Lua's, a behaviour's slot, a stop's); a failed call's writes
//   are undone, lock_player_input's clear of the action too; as a room's entities spawn the owner
//   is the last writer there (a room action's set: room; Lua: lua), and the word is written with
//   the playback alone (no game state);
// - the behaviours' RotatePlayer and LockPlayerInput as the frame hook reads the player's body
//   after the entities: the facing turned; a tick undone as a loop puts the action back.
// Exits 1 if a check fails.
#include "../collision/Check.h"
#include "../collision/PlaybackFixture.h"
#include "../lua/LuaConditionBinding.h"

#include "EngineWorld.h"
#include "RoomSession.h"
#include "ScriptFiles.h"
#include "ram_world.h"
#include "rooms/RoomActionData.h"
#include "script/ScriptHost.h"
#include "script/ScriptLibrary.h"
#include "script/Storage.h"
#include "state/GameRules.h"
#include "state/StateDump.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#define CHECK_TEXT_EQ(actual, expected)                                                                                 \
    do                                                                                                                 \
    {                                                                                                                  \
        const std::string actual_ = (actual);                                                                          \
        CHECK_MSG(actual_ == (expected), std::string(#actual) + ": \"" + actual_ + "\"");                             \
    } while (false)

namespace
{
    using Stop = BehaviourState::Stop;

    constexpr uint16_t TYPE = 1;
    constexpr uint8_t HOSTILE_HEALTH = 5; // TYPE's enemy stats' health
    constexpr uint8_t SPRITE = 1;

    // Command bytes (WaitForCondition's the game's, the others made up: bindings go by name)
    enum Cmd : uint8_t
    {
        PAUSE = 0x00,
        GOTO = 0x01,
        PLAY_SOUND = 0x02,
        WAIT = 0x36,
        NO_HANDLER = 0x37,
        LOCK_INPUT = 0x38,
        ROTATE = 0x39,
    };
    BehaviourProgram::Commands MakeCommands()
    {
        BehaviourProgram::Commands c;
        c[PAUSE] = BehaviourProgram::Command{"Pause", 2, 0};
        c[GOTO] = BehaviourProgram::Command{"GoToInstruction", 2, 1};
        c[PLAY_SOUND] = BehaviourProgram::Command{"PlaySound", 2, 0};
        c[WAIT] = BehaviourProgram::Command{"WaitForCondition", 2, 0};
        c[NO_HANDLER] = BehaviourProgram::Command{"NoSuchCommand", 2, 0};
        c[LOCK_INPUT] = BehaviourProgram::Command{"LockPlayerInput", 1, 0};
        c[ROTATE] = BehaviourProgram::Command{"RotatePlayer", 2, 0};
        return c;
    }

    // Script n: WaitForCondition n, PlaySound $41 + n, Pause 0 (n < 100); LOOP_SCRIPT: WaitForCondition
    // LOOP_ID, GoToInstruction 0; HALT: Pause 0; MISSING: NoSuchCommand 0, Pause 0; LOCK_LOOP:
    // LockPlayerInput, GoToInstruction 0 (a loop in a tick); ROTATE_SE: RotatePlayer 1, Pause 0
    constexpr uint16_t SCRIPTS = 104;
    constexpr uint16_t LOOP_SCRIPT = 100;
    constexpr uint16_t HALT = 101;
    constexpr uint16_t LOCK_LOOP = 102;
    constexpr uint16_t ROTATE_SE = 103;
    constexpr uint8_t LOOP_ID = 100;
    std::shared_ptr<BehaviourData> MakeBehaviours()
    {
        std::vector<std::size_t> lengths;
        std::vector<uint8_t> bytes;
        for (uint16_t n = 0; n < SCRIPTS; ++n)
        {
            std::vector<uint8_t> s;
            if (n == LOOP_SCRIPT)
            {
                s = {WAIT, LOOP_ID, GOTO, static_cast<uint8_t>(-2)};
            }
            else if (n == HALT)
            {
                s = {PAUSE, 0};
            }
            else if (n == LOCK_LOOP)
            {
                s = {LOCK_INPUT, GOTO, static_cast<uint8_t>(-1)};
            }
            else if (n == ROTATE_SE)
            {
                s = {ROTATE, 1, PAUSE, 0};
            }
            else
            {
                s = {WAIT, static_cast<uint8_t>(n), PLAY_SOUND, static_cast<uint8_t>(0x41 + n), PAUSE, 0};
            }
            lengths.push_back(s.size());
            bytes.insert(bytes.end(), s.begin(), s.end());
        }
        BehaviourSpawnRules spawn;
        spawn.item_behaviour = HALT;
        spawn.stagger_behaviour = SCRIPTS; // None
        auto data = std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram(lengths, bytes, MakeCommands()), spawn, {}, 0, {}});
        // The test's Lua conditions as the behaviours' condition files would give them
        for (const auto& [id, lua] : lua_test::Conditions())
        {
            Cond::Condition condition;
            condition.id = id;
            condition.name = lua.name;
            condition.lua = lua.text;
            data->conditions.conditions[id] = condition;
        }
        return data;
    }
    uint32_t Start(uint16_t script)
    {
        static const auto data = MakeBehaviours();
        return data->program.GetScriptStart(script);
    }

    std::vector<std::string> logs;
    std::size_t CountLogs(const std::string& part)
    {
        return static_cast<std::size_t>(std::count_if(logs.begin(), logs.end(), [&part](const std::string& message) {
            return message.find(part) != std::string::npos;
        }));
    }

    std::shared_ptr<const script::ScriptLibrary> MakeLibrary()
    {
        auto library = std::make_shared<script::ScriptLibrary>();
        library->api = script::API_LEVEL;
        library->limits.instructions = 5000;
        library->limits.memory = 0x8000000;
        library->variables = {{"n", script::ScriptLibrary::Variable::Type::U8, world::Lifetime::SESSION, 0},
                              {"r", script::ScriptLibrary::Variable::Type::U8, world::Lifetime::ROOM, 0},
                              {"s", script::ScriptLibrary::Variable::Type::U16, world::Lifetime::SAVED, 0}};
        script::Check(*library);
        return library;
    }

    RoomEntities::Data MakeEntityData(bool scripts = true, std::shared_ptr<const script::ScriptLibrary> library = nullptr,
                                      script::ScriptResources resources = {},
                                      std::shared_ptr<const RoomAct::RoomActionList> actions = nullptr)
    {
        auto types = std::make_shared<EntityTypes>();
        (*types)[TYPE] = EntityType{"Crate", SPRITE, {}, {}, 0, {}, {}};
        // Its enemy stats, which entity.hostile = true loads (GetEnemyStats): health 5
        (*types)[TYPE].enemy_stats = EntityType::EnemyStats{HOSTILE_HEALTH, 0, 0, 0, 0, 0};
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->enemy_stats = {0xFF, 7, 0x7F, 8}; // combat.yaml's enemy_stats: GetEnemyStats' decode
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
        data.scripts = !scripts ? nullptr : library ? library : MakeLibrary();
        data.script_resources = std::move(resources);
        data.room_actions = std::move(actions);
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

    std::shared_ptr<GameState> MakeState()
    {
        GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100};
        auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 1; });
        state->health = state->max_health = 0x3FF;
        return state;
    }

    // A flat room of 56x56 cells (room for 40 entities), walled round its edge
    constexpr int ROOM_CELLS = 56;
    RoomGraphics MakeRoom()
    {
        RoomGraphics room;
        room.info.index = room.info.original = 1;
        room.info.name = "Test";
        room.map.left = room.map.top = RoomMap::HEIGHTMAP_OFFSET;
        room.map.width = room.map.height = ROOM_CELLS;
        room.map.foreground.assign(ROOM_CELLS * ROOM_CELLS, 0);
        room.map.background.assign(ROOM_CELLS * ROOM_CELLS, 0);
        room.map.heightmap_width = room.map.heightmap_height = ROOM_CELLS;
        room.map.heightmap.assign(ROOM_CELLS * ROOM_CELLS, 0);
        for (int i = 0; i < ROOM_CELLS; ++i)
        {
            room.map.heightmap[i] = room.map.heightmap[(ROOM_CELLS - 1) * ROOM_CELLS + i] = 0x0200;
            room.map.heightmap[i * ROOM_CELLS] = room.map.heightmap[i * ROOM_CELLS + ROOM_CELLS - 1] = 0x0200;
        }
        return room;
    }

    RoomEntity MakeEntity(int x, int y, uint16_t behaviour)
    {
        RoomEntity entity;
        entity.type = TYPE;
        entity.position = EntityPosition{x, y, 8, 8, 0, Facing::NORTH_EAST};
        entity.behaviour = behaviour;
        entity.speed = 1;
        entity.no_pickup = true;
        entity.no_gravity = true;
        return entity;
    }
    // Entities on script ids, in room order, each on a cell of its own
    RoomGraphics MakeRoomWith(const std::vector<uint16_t>& scripts)
    {
        RoomGraphics room = MakeRoom();
        for (std::size_t k = 0; k < scripts.size(); ++k)
        {
            room.entities.push_back(MakeEntity(14 + static_cast<int>(k % 8) * 4, 14 + static_cast<int>(k / 8) * 4, scripts[k]));
        }
        return room;
    }

    const EntityPosition PLAYER{60, 60, 8, 8, 0, Facing::SOUTH_WEST};

    struct Session
    {
        std::shared_ptr<GameState> state;
        RoomSession session;
        explicit Session(RoomGraphics room, std::shared_ptr<GameState> state_in = MakeState(), bool scripts = true,
                         std::shared_ptr<const script::ScriptLibrary> library = nullptr, script::ScriptResources resources = {},
                         std::shared_ptr<const RoomAct::RoomActionList> actions = nullptr, EntityPosition player = PLAYER)
            : state(std::move(state_in)),
              session([](uint16_t) { return MakeRoom(); }, MakePhysics(), MakeInputPlayback(), RoomMusic{},
                      MakeEntityData(scripts, std::move(library), std::move(resources), std::move(actions)), state)
        {
            session.Enter(std::move(room), player);
        }
        const BehaviourState& State(std::size_t k) const { return session.GetBehaviours().GetEntities().at(k).state; }
        const SpriteBody& Body(std::size_t k) const { return session.GetBodies().at(k + 1); }
        // The frame's script sounds
        std::vector<uint8_t> Sounds() const
        {
            const auto& e = session.GetEvents();
            return std::vector<uint8_t>(e.sounds.begin() + static_cast<std::ptrdiff_t>(e.script_sounds_at),
                                        e.sounds.begin() + static_cast<std::ptrdiff_t>(e.script_sounds_at + e.script_sound_count));
        }
        void Tick(int frames = 1)
        {
            for (int i = 0; i < frames; ++i)
            {
                session.OnTick(Joypad{});
            }
        }
    };

    // A value, or -1 if there is none
    int64_t ValueOf(const GameState::Values& values, const std::string& key)
    {
        const auto found = values.find(key);
        return found == values.end() ? -1 : found->second;
    }

    void Reset()
    {
        logs.clear();
        lua_test::Conditions().clear();
    }

    void CheckMetAndNotMet()
    {
        Reset();
        // 1: met once flag 20 is set
        lua_test::AddCondition(1, "FlagTwenty", "return flag(20)\n");
        Session s(MakeRoomWith({1}));
        s.Tick(3);
        CHECK_EQ(s.State(0).ptr, Start(1));
        CHECK_EQ(s.State(0).cmd, WAIT);
        CHECK(s.State(0).stopped == Stop::NONE);
        CHECK(s.Sounds().empty());
        s.state->flags.Set(20);
        s.Tick();
        // On 2, PlaySound in the same tick, then Pause
        CHECK_EQ(s.State(0).ptr, Start(1) + 4);
        CHECK_EQ(s.State(0).cmd, PAUSE);
        CHECK(s.Sounds() == std::vector<uint8_t>{0x42});
        CHECK(logs.empty());
    }

    void CheckRoomOrder()
    {
        Reset();
        // 2 sets flag 30 and is met; 3 is met on flag 30, and n counts its calls
        lua_test::AddCondition(2, "Setter", "set_flag(30)\nreturn true\n");
        lua_test::AddCondition(3, "Reader", "vars.n = vars.n + 1\nreturn flag(30)\n");
        // The setter first: the reader sees it in the same tick
        {
            Session s(MakeRoomWith({2, 3}));
            s.Tick();
            CHECK(s.Sounds() == (std::vector<uint8_t>{0x43, 0x44}));
            CHECK_EQ(ValueOf(s.state->transient.values, "lua.n"), 1);
        }
        // The reader first: it sees it next tick
        {
            Session s(MakeRoomWith({3, 2}));
            s.Tick();
            CHECK(s.Sounds() == std::vector<uint8_t>{0x43});
            CHECK_EQ(s.State(0).ptr, Start(3));
            s.Tick();
            CHECK(s.Sounds() == std::vector<uint8_t>{0x44});
            CHECK_EQ(ValueOf(s.state->transient.values, "lua.n"), 2);
        }
    }

    void CheckLoopUndo()
    {
        Reset();
        // Met every time: WaitForCondition, GoToInstruction, WaitForCondition... a loop the tick never
        // leaves. Its writes: a flag, a value, another entity's gravity, a hide, a sound, a random number
        lua_test::AddCondition(LOOP_ID, "Spin",
                               "set_flag(40)\nvars.n = vars.n + 1\nvars.r = 7\nentity(0).gravity = not entity(0).gravity\n"
                               "entity(2):hide()\nsound(0x59)\nrandom(16)\nreturn true\n");
        Session s(MakeRoomWith({HALT, LOOP_SCRIPT, HALT}));
        const SpriteBody other = s.Body(0), hidden = s.Body(2);
        s.Tick();
        CHECK(s.State(1).stopped == Stop::LOOP);
        CHECK(!s.state->flags.IsSet(40));
        CHECK(!s.state->transient.values.contains("lua.n") && !s.state->transient.room_values.contains("lua.r"));
        CHECK(s.Body(0).fall_rate == other.fall_rate);
        CHECK(s.Body(2).cell_x == hidden.cell_x && s.Body(2).parked == hidden.parked);
        CHECK(s.Sounds().empty());
        // The frame's random numbers as in a room without it
        Session without(MakeRoomWith({HALT, HALT, HALT}));
        without.Tick();
        const uint16_t seed = without.session.GetRandom().GetSeed();
        CHECK_EQ(s.session.GetRandom().GetSeed(), seed);
        // Without the loop the same writes stay (the undo isn't the host's)
        Reset();
        lua_test::AddCondition(5, "Once", "set_flag(40)\nvars.n = 3\nentity(0).gravity = false\nentity(2):hide()\nsound(0x59)\nrandom(16)\nreturn true\n");
        Session kept(MakeRoomWith({HALT, 5, HALT}));
        kept.Tick();
        CHECK(kept.state->flags.IsSet(40));
        CHECK_EQ(ValueOf(kept.state->transient.values, "lua.n"), 3);
        CHECK(kept.Body(0).fall_rate & SpriteBody::FALL_RATE_NO_GRAVITY);
        CHECK(kept.Body(2).parked != SpriteBody::Parked::NO);
        CHECK(kept.Sounds() == (std::vector<uint8_t>{0x59, 0x46}));
        CHECK(kept.session.GetRandom().GetSeed() != seed);
    }

    // A value written again since the journal's latest mark isn't journaled again: a Lua loop of a
    // million game.gold writes kept a million entries, each a whole GameState, gigabytes outside
    // limits.memory. One entry a value, and the undo to any mark the same.
    void CheckJournalBounded()
    {
        auto state = MakeState();
        state->gold = 5;
        TickJournal journal;
        std::vector<uint8_t> sounds;
        GameRandom random;
        SpriteList bodies(2);
        const TickJournal::Mark outer = journal.Here(sounds, random);
        for (int i = 0; i < 100000; ++i)
        {
            journal.Story(*state);
            state->gold = static_cast<uint16_t>(i);
            journal.Flag(state->flags, 40);
            state->flags.Set(40, i & 1);
            journal.Value(*state, world::Lifetime::SESSION, "lua.n");
            state->transient.values.insert_or_assign("lua.n", i);
            journal.Body(bodies, 1);
            bodies[1].cell_x = static_cast<uint8_t>(i);
        }
        CHECK_EQ(journal.Size(), std::size_t{4});
        const TickJournal::Mark inner = journal.Here(sounds, random);
        for (int i = 0; i < 1000; ++i)
        {
            journal.Story(*state);
            state->gold = 777;
        }
        CHECK_EQ(journal.Size(), std::size_t{5});
        journal.RollBack(inner, bodies, sounds, random);
        CHECK_EQ(state->gold, 99999 & 0xFFFF);
        journal.Story(*state);
        state->gold = 1;
        journal.RollBack(outer, bodies, sounds, random);
        CHECK_EQ(state->gold, 5);
        CHECK(!state->flags.IsSet(40));
        CHECK(!state->transient.values.contains("lua.n"));
        CHECK_EQ(bodies[1].cell_x, SpriteBody{}.cell_x);
        CHECK_EQ(journal.Size(), std::size_t{0});
        // Through the engine: a looping tick's repeated writes undone (the tests' limit: 5000 instructions)
        Reset();
        lua_test::AddCondition(LOOP_ID, "Spin", "for i = 1, 200 do game.gold = i set_flag(40) clear_flag(40) end\n"
                                                "set_flag(41)\nreturn true\n");
        Session s(MakeRoomWith({HALT, LOOP_SCRIPT, HALT}));
        const uint16_t gold = s.state->gold;
        s.Tick();
        CHECK(s.State(1).stopped == Stop::LOOP);
        CHECK_EQ(s.state->gold, gold);
        CHECK(!s.state->flags.IsSet(40) && !s.state->flags.IsSet(41));
    }

    void CheckFailures()
    {
        Reset();
        lua_test::AddCondition(6, "Boom", "set_flag(41)\nvars.n = 9\nerror('boom')\n");
        lua_test::AddCondition(7, "Health", "return entity(0).health > 0\n");
        lua_test::AddCondition(8, "Runaway", "while true do end\n");
        lua_test::AddCondition(9, "NotBool", "return 1\n");
        Session s(MakeRoomWith({6, 7, 8, 9}));
        s.Tick(10);
        CHECK(s.State(0).stopped == Stop::FAULT);
        CHECK(s.State(1).stopped == Stop::UNSUPPORTED);
        CHECK(s.State(2).stopped == Stop::FAULT);
        CHECK(s.State(3).stopped == Stop::FAULT);
        for (std::size_t k = 0; k < 4; ++k)
        {
            CHECK_EQ(s.State(k).ptr, Start(static_cast<uint16_t>(6 + k)));
        }
        // Undone: the flag, the value
        CHECK(!s.state->flags.IsSet(41));
        CHECK(!s.state->transient.values.contains("lua.n"));
        CHECK(s.Sounds().empty());
        // Each logged once over 10 frames, naming the command, the condition and the entity
        CHECK_EQ(CountLogs("WaitForCondition 6 Boom: "), 1u);
        CHECK_EQ(CountLogs("boom"), 1u);
        CHECK_EQ(CountLogs("WaitForCondition 7 Health: "), 1u);
        CHECK_EQ(CountLogs("health"), 1u);
        CHECK_EQ(CountLogs("WaitForCondition 8 Runaway: "), 1u);
        CHECK_EQ(CountLogs("WaitForCondition 9 NotBool: "), 1u);
        CHECK_EQ(CountLogs("(first: Test's entity 0)"), 1u);
        CHECK_EQ(logs.size(), 4u);
        // Stopped: not called again (n would count)
        lua_test::AddCondition(10, "Count", "vars.n = vars.n + 1\nerror('again')\n");
        Session again(MakeRoomWith({10}));
        again.Tick(5);
        CHECK(again.State(0).stopped == Stop::FAULT);
        CHECK(!again.state->transient.values.contains("lua.n"));
    }

    void CheckNoState()
    {
        Reset();
        lua_test::AddCondition(11, "NeedsFlags", "return flag(1)\n");
        lua_test::AddCondition(12, "NeedsVars", "return vars.n == 0\n");
        lua_test::AddCondition(13, "Bodies", "return player.x > 0\n");
        Session s(MakeRoomWith({11, 12, 13}), nullptr);
        s.Tick();
        CHECK(s.State(0).stopped == Stop::UNSUPPORTED);
        CHECK(s.State(1).stopped == Stop::UNSUPPORTED);
        CHECK(s.State(2).stopped == Stop::NONE);
        CHECK_EQ(CountLogs("game_state"), 1u);
        CHECK_EQ(CountLogs("memory"), 1u);
        CHECK(s.Sounds() == std::vector<uint8_t>{0x41 + 13});
        // No scripts at all (the archive's didn't load): a fault, logged
        Reset();
        lua_test::AddCondition(13, "Bodies", "return player.x > 0\n");
        Session none(MakeRoomWith({13}), MakeState(), false);
        none.Tick();
        CHECK(none.State(0).stopped == Stop::FAULT);
        CHECK_EQ(CountLogs("the archive's Lua didn't load"), 1u);
    }

    void CheckNoCap()
    {
        Reset();
        // 40 entities; the last waits on the 35th (entity(34)), found through entities(): met when
        // that handle's x is entity(34)'s and every entity was listed
        lua_test::AddCondition(14, "ThirtyFifth",
                               "local n, x = 0, -1\nfor e in entities() do n = n + 1 if e.slot == 34 then x = e.x end end\n"
                               "return n == 40 and entity_count() == 40 and x == entity(34).x and x > 0\n");
        std::vector<uint16_t> scripts(40, HALT);
        scripts[39] = 14;
        Session s(MakeRoomWith(scripts));
        s.Tick();
        CHECK_EQ(s.session.GetBehaviours().GetEntities().size(), 40u);
        CHECK(s.State(39).stopped == Stop::NONE);
        CHECK(s.Sounds() == std::vector<uint8_t>{0x41 + 14});
        CHECK_EQ(s.Body(34).cell_x, 14 + (34 % 8) * 4);
    }

    void CheckLifetimes()
    {
        Reset();
        lua_test::AddCondition(15, "Values", "vars.n = 4\nvars.r = 5\nvars.s = 0x1234\nreturn true\n");
        Session s(MakeRoomWith({15}));
        s.Tick();
        CHECK_EQ(ValueOf(s.state->transient.values, "lua.n"), 4);
        CHECK_EQ(ValueOf(s.state->transient.room_values, "lua.r"), 5);
        CHECK_EQ(ValueOf(s.state->values, "lua.s"), 0x1234);
        const std::string dump = DumpState(*s.state, {});
        CHECK_MSG(dump.find("values: {lua.s: 4660}") != std::string::npos, "the dump has the saved value: " + dump);
        GameRules::OnRoomLoad(*s.state, std::nullopt);
        CHECK(!s.state->transient.room_values.contains("lua.r"));
        CHECK_EQ(ValueOf(s.state->transient.values, "lua.n"), 4);
        CHECK_EQ(ValueOf(s.state->values, "lua.s"), 0x1234);
    }

    void CheckNotSolidSurvivesSync()
    {
        Reset();
        lua_test::AddCondition(16, "Ghost", "entity(0).not_solid = true\nplayer.walk_backwards = true\nreturn true\n");
        Session s(MakeRoomWith({HALT, 16}));
        CHECK(!(s.Body(0).state_flags & 0x10));
        s.Tick();
        CHECK(s.State(1).stopped == Stop::NONE);
        CHECK(s.Sounds() == std::vector<uint8_t>{0x41 + 16});
        CHECK(s.Body(0).state_flags & 0x10);
        CHECK(s.session.GetBodies().at(0).combat_flags & SpriteBody::CF_WALK_BACKWARDS);
        s.Tick(3);
        CHECK(s.Body(0).state_flags & 0x10);
        CHECK(s.session.GetBodies().at(0).combat_flags & SpriteBody::CF_WALK_BACKWARDS);
    }

    void CheckSeam()
    {
        // An id with no condition (the archive's reader refuses such a wait: data made without it):
        // stopped on its record, logged once
        Reset();
        Session s(MakeRoomWith({17}));
        s.Tick(3);
        CHECK(s.State(0).stopped == Stop::UNSUPPORTED);
        CHECK_EQ(s.State(0).ptr, Start(17));
        CHECK_EQ(logs.size(), 1u);
        const std::string text = logs.empty() ? "" : logs[0];
        CHECK_MSG(text.find("the archive has no condition 17: each entity's script stops there (first: Test's entity 0)") !=
                      std::string::npos,
                  text);
    }

    // The library with modules (a mod's hooks), its other limits the tests'
    std::shared_ptr<const script::ScriptLibrary> MakeModuleLibrary(const std::string& text, const std::string& id = {})
    {
        auto library = std::make_shared<script::ScriptLibrary>(*MakeLibrary());
        library->modules = {{"mod", "lua/mod.lua", text}};
        library->id = id;
        script::Check(*library);
        return library;
    }

    // The hooks (events.on) in the game's frame: session_start once, as the session's host is made
    // (an archive with modules: as its first room's entities spawn); room_load at a room's first
    // frame, before its entities' behaviours; frame after them, each frame; room_leave as the room
    // is left. Their writes stay; their sounds are the frame's script sounds, after the entities';
    // a hook that fails is rolled back, logged once and unregistered.
    void CheckHooks()
    {
        Reset();
        lua_test::AddCondition(18, "SeesStart", "return flag(50)\n");
        const auto library = MakeModuleLibrary("events.on('session_start', function() log('start') set_flag(50) end)\n"
                                               "events.on('room_load', function(room) log('load ' .. room) end)\n"
                                               "events.on('room_leave', function(room) log('leave ' .. room) end)\n"
                                               "local frames = 0\n"
                                               "events.on('frame', function(n) frames = frames + 1 log('frame ' .. frames) "
                                               "if frames == 2 then sound(0x60) end end)\n"
                                               "events.on('frame', function() if frames == 3 then set_flag(51) error('third') end end)\n"
                                               "return {}\n");
        const uint64_t made = script::ScriptHost::Constructed();
        Session s(MakeRoomWith({18}), MakeState(), true, library);
        // Made as the first room's entities spawn (API 3: before its room_spawn), session_start then
        CHECK_EQ(script::ScriptHost::Constructed(), made + 1);
        CHECK(logs == std::vector<std::string>{"Lua: start"});
        s.Tick();
        CHECK_EQ(script::ScriptHost::Constructed(), made + 1);
        CHECK(logs == (std::vector<std::string>{"Lua: start", "Lua: load 1", "Lua: frame 1"}));
        // session_start's flag there for the entity's condition in the same frame
        CHECK(s.state->flags.IsSet(50));
        CHECK(s.Sounds() == std::vector<uint8_t>{0x41 + 18});
        s.Tick();
        CHECK(s.Sounds() == std::vector<uint8_t>{0x60});
        // The third frame's second hook fails: its write undone, logged once, unregistered
        s.Tick(3);
        CHECK(!s.state->flags.IsSet(51));
        CHECK_EQ(CountLogs("the frame hook"), 1u);
        CHECK_EQ(CountLogs("third"), 1u);
        CHECK_EQ(CountLogs("Lua: frame "), 5u);
        // A room left and another entered: room_leave on the old, room_load at the new one's first
        // frame, no second session_start
        logs.clear();
        s.session.Leave();
        CHECK(logs == std::vector<std::string>{"Lua: leave 1"});
        s.session.Enter(MakeRoomWith({HALT}), PLAYER);
        s.Tick();
        CHECK(logs == (std::vector<std::string>{"Lua: leave 1", "Lua: load 1", "Lua: frame 6"}));
        CHECK_EQ(script::ScriptHost::Constructed(), made + 1);
    }

    // The original game runs no Lua: scripts with no modules and no Lua condition waited on make no
    // host however long the session runs (T-STOCK)
    void CheckStock()
    {
        Reset();
        const uint64_t made = script::ScriptHost::Constructed();
        Session s(MakeRoomWith({HALT, HALT}));
        s.Tick(30);
        s.session.Leave();
        s.session.Enter(MakeRoomWith({HALT}), PLAYER);
        s.Tick(30);
        CHECK_EQ(script::ScriptHost::Constructed(), made);
        CHECK(logs.empty());
    }

    // entity.hostile written from Lua (T-HOSTILE): as MakeHostile, the body's interact flags, its
    // enemy stats (CurrentHealth, not MaxHealth) and the entity's spawn record (InitInteractFlags); a
    // call that fails puts them back
    void CheckHostile()
    {
        Reset();
        lua_test::AddCondition(19, "HostileThenFail", "entity(0).hostile = true\nerror('undo')\n");
        lua_test::AddCondition(20, "Hostile", "entity(0).hostile = true\nreturn true\n");
        {
            Session s(MakeRoomWith({HALT, 19}));
            s.Tick();
            CHECK(s.State(1).stopped == Stop::FAULT);
            CHECK(!(s.Body(0).interact & SpriteBody::IF_HOSTILE));
            CHECK_EQ(s.Body(0).health, 0);
            CHECK(!(s.session.GetBehaviours().GetEntities().at(0).spawn.interact & SpriteBody::IF_HOSTILE));
        }
        Session s(MakeRoomWith({HALT, 20}));
        s.Tick();
        CHECK(s.State(1).stopped == Stop::NONE);
        CHECK(s.Body(0).interact & SpriteBody::IF_HOSTILE);
        CHECK_EQ(s.Body(0).health, HOSTILE_HEALTH << 8);
        CHECK_EQ(s.Body(0).max_health, 0);
        CHECK(s.session.GetBehaviours().GetEntities().at(0).spawn.interact & SpriteBody::IF_HOSTILE);
    }

    // T-LIFE: a session's host is made as its first room loads (an archive with modules), so a
    // session built while another lives (Change ROM's Init) has the old one's closed first
    // (RestartScripts, as main.cpp's Init does), its finalizers run (storage written in order); at
    // most one host is alive. A host made at a frame (a restart) likewise.
    void CheckLife()
    {
        Reset();
        auto storage = std::make_shared<script::MemoryStorage>();
        script::ScriptResources resources;
        resources.open_storage = [storage](std::string_view, script::Limit, script::Limit) { return storage; };
        const auto library = MakeModuleLibrary("storage.append('log', 'top;')\n"
                                               "keep = setmetatable({}, {__gc = function() storage.append('log', 'gc;') end})\n"
                                               "return {}\n",
                                               "life");
        const uint64_t alive = script::ScriptHost::Alive();
        auto a = std::make_unique<Session>(MakeRoomWith({HALT}), MakeState(), true, library, resources);
        CHECK_EQ(script::ScriptHost::Alive(), alive + 1);
        a->Tick();
        CHECK_EQ(script::ScriptHost::Alive(), alive + 1);
        // Init: the old session's Lua closed before the new session's first room loads
        a->session.RestartScripts();
        CHECK_EQ(script::ScriptHost::Alive(), alive);
        auto b = std::make_unique<Session>(MakeRoomWith({HALT}), MakeState(), true, library, resources);
        CHECK_EQ(script::ScriptHost::Alive(), alive + 1);
        a.reset();
        CHECK_EQ(script::ScriptHost::Alive(), alive + 1);
        b->Tick();
        CHECK_EQ(script::ScriptHost::Alive(), alive + 1);
        CHECK_TEXT_EQ(storage->Read("log").value_or("(none)"), "top;gc;top;");
        // A restart (a new game, a load): the old host closed first, then the modules again
        b->session.RestartScripts();
        CHECK_EQ(script::ScriptHost::Alive(), alive);
        b->Tick();
        CHECK_TEXT_EQ(storage->Read("log").value_or("(none)"), "top;gc;top;gc;top;");
    }
}

namespace
{
    // World::Read past the room's entities: a cleared slot (zero fields, not hostile, not parked,
    // standing on nothing), the same in the model's RamWorld as in the engine's EngineWorld (which
    // reads a SpriteBody{}); writes and hides there change nothing
    void CheckClearedSlot()
    {
        std::vector<uint8_t> sprites(3 * lsgm::SPRITE_SIZE, 0x5A); // the player, entity 0, and what lies past
        std::vector<uint8_t> flags(0x80);
        reference::Story story;
        uint16_t rng = 0;
        std::vector<std::string> model_log;
        reference::RamWorld ram(sprites, 1, flags, story, rng, model_log, world::GAME_STATE | world::MEMORY | world::PLAYBACK | world::HEALTH);
        int compared = 0;
        for (const world::FieldInfo& info : world::Fields())
        {
            if (!info.entity || (info.needs & world::LUA_STATE))
            {
                continue; // the Lua API's own fields: the model's RAM view doesn't read them
            }
            int64_t engine = 0;
            try
            {
                engine = EngineWorld::ReadBody(SpriteBody{}, info.field, 0);
            }
            catch (const world::Unsupported&)
            {
                continue; // a field neither keeps yet
            }
            for (const int body : {1, 2, 14, 40})
            {
                bool threw = false;
                int64_t model = 0;
                try
                {
                    model = ram.Read(body, info.field);
                }
                catch (const std::exception&)
                {
                    threw = true;
                }
                CHECK_MSG(!threw && model == engine, std::string(info.name) + " of entity " + std::to_string(body) +
                                                         ": the model reads " + (threw ? "nothing (it threw)" : std::to_string(model)) +
                                                         ", the engine " + std::to_string(engine));
            }
            ++compared;
        }
        CHECK(compared >= 20);
        CHECK_EQ(ram.Read(1, world::Field::STANDING_ON), int64_t{world::NOBODY});
        CHECK_EQ(ram.Read(1, world::Field::PARKED), int64_t{world::PARKED_NO});
        CHECK_EQ(ram.Read(1, world::Field::HOSTILE), int64_t{0});
        const std::vector<uint8_t> before = sprites;
        ram.Write(1, world::Field::NOT_SOLID, 1);
        ram.Hide(3);
        CHECK(sprites == before);
    }

    // Many entities waiting on a busy Lua condition: the frame's Lua calls share limits.dispatch
    // (each ran a whole limits.instructions a frame, 40 of them 40 budgets: a freeze). Each runs on
    // its own limit or what is left of the frame's total; past the total the rest count as not met
    // this frame, never stopped; the next frame starts afresh. The overrun is logged once.
    void CheckFrameTotal()
    {
        Reset();
        lua_test::AddCondition(16, "Busy", "log('busy') for i = 1, 40000 do end return false\n");
        auto library = std::make_shared<script::ScriptLibrary>(*MakeLibrary());
        library->limits.instructions = 100000;
        library->limits.dispatch = 500000;
        Session s(MakeRoomWith(std::vector<uint16_t>(40, 16)), MakeState(), true, library);
        for (int frame = 0; frame < 3; ++frame)
        {
            const std::size_t before = CountLogs("Lua: busy");
            s.Tick();
            // About 40000 instructions a call: 12 whole, the 13th stopped by the total
            const std::size_t calls = CountLogs("Lua: busy") - before;
            CHECK_MSG(calls >= 12 && calls <= 13, "frame " + std::to_string(frame) + ": " + std::to_string(calls) + " calls");
        }
        for (std::size_t k = 0; k < 40; ++k)
        {
            CHECK(s.State(k).stopped == Stop::NONE && s.State(k).cmd == WAIT);
        }
        CHECK_EQ(CountLogs("Lua calls ran past their 500000 instructions together (lua.yaml limits.dispatch)"), 1u);
        CHECK_EQ(CountLogs("WaitForCondition"), 0u);
        // A condition met within the total moves its entity on; one past it waits, frame after
        // frame while the ones before it in room order spend the total (not met, never stopped)
        Reset();
        lua_test::AddCondition(16, "Busy", "for i = 1, 40000 do end return false\n");
        lua_test::AddCondition(17, "Met", "return true\n");
        std::vector<uint16_t> scripts(40, 16);
        scripts.front() = 17;
        scripts.back() = 17;
        Session late(MakeRoomWith(scripts), MakeState(), true, library);
        late.Tick(5);
        CHECK(late.State(0).cmd == PAUSE);
        CHECK(late.State(39).cmd == WAIT && late.State(39).stopped == Stop::NONE);
        // The room left after a frame whose conditions spent the total: room_leave, an event that
        // doesn't come again, has a total of its own (it was dropped); what it ran counts to the
        // frame's
        Reset();
        lua_test::AddCondition(16, "Busy", "for i = 1, 40000 do end return false\n");
        auto hooked = std::make_shared<script::ScriptLibrary>(*MakeModuleLibrary(
            "events.on('room_leave', function(room) for i = 1, 1000 do end log('leave ' .. room) end) return {}\n"));
        hooked->limits.instructions = 100000;
        hooked->limits.dispatch = 500000;
        Session leaving(MakeRoomWith(std::vector<uint16_t>(40, 16)), MakeState(), true, hooked);
        leaving.Tick(2);
        CHECK_EQ(CountLogs("Lua calls ran past their 500000 instructions together"), 1u);
        leaving.session.Leave();
        CHECK_EQ(CountLogs("Lua: leave 1"), 1u);
    }

    // The player's ceiling over a mod's limits (main.cpp: CeiledScripts, ScriptFiles::Ceiled):
    // a limit asked for above it is clamped, and the session's calls stop there
    void CheckCeiling()
    {
        Reset();
        auto asked = std::make_shared<script::ScriptLibrary>(*MakeLibrary());
        asked->limits.instructions = std::nullopt;
        script::Ceiling ceiling;
        ceiling.instructions = 5000;
        std::vector<std::string> clamped;
        const auto ceiled = ScriptFiles::Ceiled(asked, ceiling, [&](const std::string& m) { clamped.push_back(m); });
        CHECK_EQ(clamped.size(), std::size_t{1});
        CHECK(!asked->limits.instructions && ceiled->limits.instructions == script::Limit(5000));
        CHECK(!ScriptFiles::Ceiled(nullptr, ceiling, [](const std::string&) {}));
        lua_test::AddCondition(18, "Loops", "while true do end\n");
        Session s(MakeRoomWith({18}), MakeState(), true, ceiled);
        s.Tick();
        CHECK(s.State(0).stopped == Stop::FAULT);
        CHECK_EQ(CountLogs("ran past its 5000 instructions"), 1u);
    }
}


// API 3: Lua as a room's entities spawn (docs/lua_api.md, Room spawn): the room actions' lua:
// entries in their place in the chain, then the room_spawn hook, over the spawn records
// (RoomAct::SpawnWorld), before the flag tables
namespace
{
    // Room actions keyed on room 1: a stock hide of slot k, or a lua: body; continue as given
    RoomAct::Entry HideEntry(int slot, bool continues = true)
    {
        RoomAct::Entry entry;
        entry.room = 1;
        entry.continues = continues;
        Cond::Action hide;
        hide.kind = Cond::Action::Kind::HIDE;
        hide.slots = {slot};
        entry.body = {hide};
        return entry;
    }
    RoomAct::Entry LuaEntry(const std::string& text, bool continues = true)
    {
        RoomAct::Entry entry;
        entry.room = 1;
        entry.continues = continues;
        entry.lua = text;
        return entry;
    }
    std::shared_ptr<const RoomAct::RoomActionList> MakeActions(std::vector<RoomAct::Entry> entries)
    {
        auto list = std::make_shared<RoomAct::RoomActionList>();
        for (std::size_t i = 0; i < entries.size(); ++i)
        {
            // As RoomActionFiles names them (an archive's path has slashes: never in the short name)
            entries[i].where = "rooms/room_actions.yaml in /path/to/mod.zip: entry " + std::to_string(i) + " (room Test)";
            entries[i].name = "room_actions.yaml: entry " + std::to_string(i) + " (room Test)";
        }
        list->entries = std::move(entries);
        RoomAct::Index(*list);
        return list;
    }
    // A room of five entities (HALT), its track 0x12; the visibility table hides entity 3 with
    // flag 71 set and entity 4 with flag 70 set
    RoomGraphics SpawnRoom()
    {
        RoomGraphics room = MakeRoomWith({HALT, HALT, HALT, HALT, HALT});
        room.info.music = 0x12;
        room.entity_flags.visibility = {{71, 3, true}, {70, 4, true}};
        return room;
    }
    std::shared_ptr<GameState> StateFrom(uint16_t original_room)
    {
        auto state = MakeState();
        state->original_room = original_room;
        return state;
    }
    const std::vector<SpawnRecord>& After(const Session& s)
    {
        return s.session.GetRoomActionLoad().after;
    }

    // The order of a load: session_start (the host made as the first room spawns), the stock
    // entries and the lua: ones in the chain's order, then room_spawn, then the flag tables (which
    // see the Lua's flags), then room_load at the first frame. The hook and the entries get the
    // room and the original room; game.music is still the previous room's track.
    void CheckRoomSpawnOrder()
    {
        Reset();
        const auto actions = MakeActions(
            {HideEntry(0),
             LuaEntry("log('entry ' .. room .. ' ' .. original_room .. ' ' .. tostring(entity(0).parked) .. ' ' ..\n"
                      "    tostring(entity(2).parked)) set_flag(70)\n"),
             HideEntry(2)});
        const auto library = MakeModuleLibrary(
            "events.on('session_start', function() log('start') end)\n"
            "events.on('room_spawn', function(room, original) log('spawn ' .. room .. ' ' .. original .. ' ' ..\n"
            "  tostring(entity(2).parked) .. ' ' .. tostring(entity(3).parked) .. ' music ' .. game.music .. ' ' ..\n"
            "  game.original_room .. ' ' .. game.room) clear_flag(70) set_flag(71) end)\n"
            "events.on('room_load', function(room) log('load ' .. room .. ' music ' .. game.music) end)\n"
            "return {}\n");
        const uint64_t made = script::ScriptHost::Constructed();
        Session s(SpawnRoom(), StateFrom(9), true, library, {}, actions);
        CHECK_EQ(script::ScriptHost::Constructed(), made + 1);
        CHECK(logs == (std::vector<std::string>{"Lua: start", "Lua: entry 1 9 xy false", "Lua: spawn 1 9 xy false music 0 9 1"}));
        // The tables after room_spawn: 71 (its) hides entity 3; 70 (the entry's, cleared by it) not 4
        const auto& entities = s.session.GetEntities().GetEntities();
        CHECK(entities.size() == 5 && entities[3].hidden_by_flags && !entities[4].hidden_by_flags);
        CHECK(entities.size() == 5 && entities[0].hidden_by_flags && entities[2].hidden_by_flags);
        CHECK(s.state->flags.IsSet(71) && !s.state->flags.IsSet(70));
        s.Tick();
        CHECK_EQ(logs.size(), 4u);
        CHECK(logs.size() == 4 && logs[3] == "Lua: load 1 music 18");
        // The next room's spawn: the previous room's track still (g_BGM changes after)
        logs.clear();
        s.session.Leave();
        s.session.Enter(SpawnRoom(), PLAYER);
        CHECK(logs.size() == 2 && logs[1] == "Lua: spawn 1 9 xy false music 18 9 1");
        // An entry without continue ends the chain: the stock hide after it isn't run
        Reset();
        Session ends(SpawnRoom(), StateFrom(9), true, library, {}, MakeActions({LuaEntry("log('only')", false), HideEntry(1)}));
        CHECK(!ends.session.GetEntities().GetEntities().at(1).hidden_by_flags);
        CHECK_EQ(CountLogs("Lua: only"), 1u);
        CHECK(ends.session.GetRoomActionLoad().report.run == std::vector<std::size_t>{0});
    }

    // The spawn-time writes, each as the game's code writes the record; the bodies are placed from
    // them. Handles made at room_spawn are the room's: the same objects at room_load.
    void CheckRoomSpawnWrites()
    {
        Reset();
        const auto actions = MakeActions(
            {LuaEntry("entity(0).x = 20 entity(0).y = 21 entity(0).z = 0x30 entity(1).hidden = true\n"
                      "entity(2).parked = 'x' entity(3).facing = 'NW' entity(3).behaviour_word = 0x0500\n"
                      "entity(2):retype{type = 1, graphic = 1, height = 0x10, rotation_and_size = 0x48}\n"
                      "game.playback = 0x01FE\n")});
        const auto library = MakeModuleLibrary(
            "events.on('room_spawn', function() kept = entity(1) log('spawn ' .. entity(0).x .. ' ' .. entity(0).y .. ' ' ..\n"
            "  entity(0).z .. ' ' .. tostring(entity(1).hidden) .. ' ' .. tostring(entity(2).parked) .. ' ' .. entity(3).facing ..\n"
            "  ' ' .. game.playback .. ' ' .. game.playback_owner) entity(4):end_list() end)\n"
            "events.on('room_load', function() log('same ' .. tostring(kept == entity(1)) .. ' ' .. tostring(rawequal(kept, entity(1)))) end)\n"
            "return {}\n");
        Session s(SpawnRoom(), StateFrom(1), true, library, {}, actions);
        CHECK(logs == std::vector<std::string>{"Lua: spawn 20 21 48 true x NW 510 lua"});
        const std::vector<SpawnRecord>& after = After(s);
        CHECK(after.size() == 5);
        if (after.size() == 5)
        {
            CHECK(after[0].x == 20 && after[0].y == 21 && after[0].z == 0x30 && after[0].parked == SpriteBody::Parked::NO);
            CHECK(after[1].state_flags & SpriteBody::SF_HIDDEN);
            CHECK(after[2].parked == SpriteBody::Parked::X && after[2].palette == 3 && after[2].layout_dirty && after[2].height == 0x10);
            CHECK(after[3].facing == SpriteBody::FACING_NW && after[3].pose_refresh);
            CHECK(after[3].script.param == 0x05 && after[3].script.cmd == PAUSE);
            CHECK(after[4].ends_list);
        }
        // Placed from them: the list ends at entity 4, entity 0 where it was moved
        CHECK_EQ(s.session.GetEntities().GetEntities().size(), 4u);
        CHECK(s.Body(0).cell_x == 20 && s.Body(0).cell_y == 21);
        CHECK_EQ(s.session.GetPlayer().GetPlaybackWord(), 0x01FE);
        CHECK(s.session.GetPlayback().GetOwner().kind == ControllerPlayback::Owner::Kind::LUA);
        // The behaviour word is what its script starts with (the behaviours' reset takes the record's)
        CHECK(s.State(3).param == 0x05 && s.State(3).cmd == PAUSE);
        s.Tick();
        CHECK_MSG(logs.size() == 2 && logs[1] == "Lua: same true true", logs.back());
    }

    // A failed lua: entry or room_spawn function is undone whole (the records, flags, the story,
    // the playback word), logged once; the entry isn't run again this session (its key and
    // continue kept), the hook's function is unregistered
    void CheckRoomSpawnRollback()
    {
        Reset();
        const auto actions = MakeActions({LuaEntry("log('ran') entity(0).x = 5 entity(0):end_list() set_flag(60) game.gold = 7\n"
                                                   "give_item(3) game.playback = 0x01FE vars.r = 9 error('boom')\n"),
                                          HideEntry(1)});
        const auto library = MakeModuleLibrary("events.on('room_spawn', function() log('hook') entity(2).z = 9 set_flag(61)\n"
                                               "  error('hook broke') end)\nreturn {}\n");
        auto state = StateFrom(1);
        state->gold = 100;
        Session s(SpawnRoom(), state, true, library, {}, actions);
        const auto& load = s.session.GetRoomActionLoad();
        CHECK(After(s).size() == 5 && After(s)[0].x == load.spawned[0].x && !After(s)[0].ends_list);
        CHECK(After(s).size() == 5 && After(s)[2].z == load.spawned[2].z);
        CHECK(!s.state->flags.IsSet(60) && !s.state->flags.IsSet(61));
        CHECK_EQ(s.state->gold, 100);
        CHECK(!s.state->inventory.HasCarried(3));
        CHECK_EQ(s.session.GetPlayer().GetPlaybackWord(), 0);
        // (Not written, so not owned by Lua: the undone write's owner undone too)
        CHECK(s.session.GetPlayback().GetOwner().kind == ControllerPlayback::Owner::Kind::NONE);
        CHECK_EQ(ValueOf(s.state->transient.room_values, "lua.r"), int64_t{-1});
        // The chain went on past it (continue): the stock hide ran
        CHECK(s.session.GetEntities().GetEntities().at(1).hidden_by_flags);
        CHECK_EQ(CountLogs("Lua: room_actions.yaml: entry 0 (room Test) (Lua) line 2: boom (its writes undone) (not run again this session)\n"), 1u);
        CHECK_EQ(CountLogs("(not run again this session)"), 1u);
        CHECK_EQ(CountLogs("Lua: the room_spawn hook"), 1u);
        CHECK_EQ(CountLogs("hook broke"), 1u);
        CHECK_EQ(CountLogs("(unregistered)"), 1u);
        // Loaded again: neither runs
        s.session.Leave();
        s.session.Enter(SpawnRoom(), PLAYER);
        CHECK_EQ(CountLogs("Lua: ran"), 1u);
        CHECK_EQ(CountLogs("Lua: hook"), 1u);
        CHECK(s.session.GetEntities().GetEntities().at(1).hidden_by_flags);
        // A restart (RestartScripts: the session's Lua made again) tries the entry again
        s.session.RestartScripts();
        s.session.Leave();
        s.session.Enter(SpawnRoom(), PLAYER);
        CHECK_EQ(CountLogs("Lua: ran"), 2u);
    }

    // The spawn-time writes are refused elsewhere (mid-frame they would need positions, hitboxes
    // and the lift worked out again), and the fields InitSpritePositions works out aren't read at
    // spawn; the player is read-only there
    void CheckSpawnOnly()
    {
        Reset();
        lua_test::AddCondition(21, "MovesSelf", "self.z = 5 return true\n");
        lua_test::AddCondition(22, "EndsList", "entity(0):end_list() return true\n");
        const auto library = MakeModuleLibrary(
            "events.on('room_spawn', function()\n"
            "  local ok, e = pcall(function() return entity(0).floor end) log('floor ' .. tostring(ok) .. ' ' .. e)\n"
            "  ok, e = pcall(function() player.x = 3 end) log('player ' .. tostring(ok) .. ' ' .. e)\n"
            "  ok, e = pcall(function() return entity(0).behaviour_word end) log('word ' .. tostring(ok) .. ' ' .. e)\n"
            "  ok, e = pcall(function() entity(0).parked = 'xy' end) log('parked ' .. tostring(ok) .. ' ' .. e)\n"
            "  ok, e = pcall(function() entity(0).hostile = true end) log('hostile ' .. tostring(ok) .. ' ' .. e)\n"
            "  ok, e = pcall(function() player.facing = 'NE' end) log('facing ' .. tostring(ok) .. ' ' .. e)\n"
            "end)\n"
            "events.on('room_load', function() log('placed floor ' .. entity(0).floor) entity(0).x = 3 end)\n"
            "events.on('frame', function() game.playback = 0 end)\n"
            "return {}\n");
        // (Each error raised costs 1000 instructions: room for the hook's seven)
        auto roomy = std::make_shared<script::ScriptLibrary>(*library);
        roomy->limits.instructions = 100000;
        Session s(MakeRoomWith({21, 22}), MakeState(), true, roomy);
        CHECK_EQ(CountLogs("Lua: floor false"), 1u);
        CHECK_EQ(CountLogs("entity.floor isn't set until the room's entities are placed (read it at room_load)"), 1u);
        CHECK_EQ(CountLogs("Lua: player false"), 1u);
        CHECK_EQ(CountLogs("player.x can't be set"), 1u);
        CHECK_EQ(CountLogs("entity.behaviour_word is set (as the room's entities spawn), not read"), 1u);
        CHECK_EQ(CountLogs("entity.parked is set to \"x\" alone"), 1u);
        CHECK_EQ(CountLogs("Lua: hostile false"), 1u);
        CHECK_EQ(CountLogs("hostile false lua/mod.lua:6: entity.hostile can't be written as the room's entities spawn (write it at room_load)"), 1u);
        CHECK_EQ(CountLogs("Lua: facing false lua/mod.lua:7: player.facing isn't written as the room's entities spawn (write it at room_load)"), 1u);
        CHECK_EQ(CountLogs("engine error"), 0u);
        s.Tick();
        CHECK_EQ(CountLogs("Lua: placed floor 0"), 1u);
        CHECK_EQ(CountLogs("the room_load hook"), 1u);
        CHECK_EQ(CountLogs("entity.x is set only as the room's entities spawn (room_spawn, or a room action's lua:)"), 1u);
        // (API 4: the playback word is written any time)
        CHECK_EQ(CountLogs("game.playback"), 0u);
        CHECK(s.State(0).stopped == Stop::FAULT && s.State(1).stopped == Stop::FAULT);
        CHECK_EQ(CountLogs("entity.z is set only as the room's entities spawn"), 1u);
        CHECK_EQ(CountLogs("entity:end_list is set only as the room's entities spawn"), 1u);
        CHECK(s.Body(0).cell_x == 14);
    }

    // (API 16) The player's appearance and the entities' anim_flags as a room spawns and after: the
    // player's read at room_spawn (as the load leaves it: SpriteType 0) and not written there; an
    // entity's anim_flags is placed with it; at room_load both are written, and last
    void CheckAppearance()
    {
        Reset();
        const auto library = MakeModuleLibrary(
            "local function look() return player.anim_ctrl .. ' ' .. player.graphic .. ' ' .. player.sprite_type .. ' ' .. player.anim_flags end\n"
            "events.on('room_spawn', function() log('spawn ' .. look())\n"
            "  for _, f in ipairs{'anim_ctrl', 'graphic', 'sprite_type', 'anim_flags'} do\n"
            "    local ok, e = pcall(function() player[f] = 1 end) log('write ' .. tostring(ok) .. ' ' .. e) end\n"
            "  local ok, e = pcall(function() return entity(0).anim_flags end) log('flags ' .. tostring(ok) .. ' ' .. e)\n"
            "  ok, e = pcall(function() entity(0).anim_flags = 1 end) log('set ' .. tostring(ok) .. ' ' .. e)\n"
            "end)\n"
            "events.on('room_load', function() log('load ' .. entity(0).anim_flags) entity(0).anim_flags = 0x24\n"
            "  player.graphic = 0x41 player.anim_ctrl = 2 player.sprite_type = 0x7A player.anim_flags = 9 log('now ' .. look()) end)\n"
            "return {}\n");
        auto roomy = std::make_shared<script::ScriptLibrary>(*library);
        roomy->limits.instructions = 100000;
        auto state = MakeState();
        state->transient.look = PlayerLook{1, 0x4D, 0x4D, 3};
        Session s(MakeRoomWith({HALT, HALT}), state, true, roomy);
        CHECK_EQ(CountLogs("Lua: spawn 1 77 0 3"), 1u);
        for (const char* field : {"anim_ctrl", "graphic", "sprite_type", "anim_flags"})
        {
            CHECK_EQ(CountLogs("player." + std::string(field) + " isn't written as the room's entities spawn (write it at room_load)"), 1u);
        }
        CHECK_EQ(CountLogs("entity.anim_flags isn't set until the room's entities are placed (read it at room_load)"), 1u);
        CHECK_EQ(CountLogs("Lua: set false"), 1u);
        CHECK_EQ(CountLogs("engine error"), 0u);
        s.Tick(2);
        CHECK_MSG(CountLogs("the room_load hook") == 0u, logs.back());
        CHECK_EQ(CountLogs("Lua: load " + std::to_string(SpriteSheet::ANIM_ONE_IDLE_FRAME)), 1u);
        CHECK_EQ(CountLogs("Lua: now 2 65 122 9"), 1u);
        CHECK_EQ(s.session.GetEntities().GetEntities().at(0).animation_flags, 0x24);
        CHECK(s.session.GetEntities().GetEntities().at(0).idle_cycle);
        CHECK(s.state->transient.look == (PlayerLook{2, 0x41, 0x7A, 9}));
        CHECK(s.session.GetPlayer().GetLook() == s.state->transient.look);
        // A hook's failed writes are gone for the next hook of the same frame, in the player and the state
        Reset();
        const auto two = MakeModuleLibrary(
            "events.on('frame', function() player.graphic = 0x41 player.anim_ctrl = 5 log('wrote ' .. player.anim_ctrl .. ' ' .. player.graphic) error('no') end)\n"
            "events.on('frame', function() log('after ' .. player.anim_ctrl .. ' ' .. player.graphic) end)\nreturn {}\n");
        Session failed(MakeRoomWith({HALT}), MakeState(), true, two);
        failed.Tick();
        CHECK_EQ(CountLogs("Lua: wrote 5 65"), 1u);
        CHECK_EQ(CountLogs("Lua: after 0 0"), 1u);
        CHECK(failed.state->transient.look == PlayerLook{} && failed.session.GetPlayer().GetLook() == PlayerLook{});
    }

    // When the session's Lua starts: with modules, as its first room spawns (CheckRoomSpawnOrder);
    // without, at the first lua: entry that runs. The original game (no modules, no lua: entry)
    // never makes one, whatever room actions run. Without the archive's Lua, or with a lua: entry
    // that doesn't compile, the entry is logged once and passed over.
    void CheckRoomSpawnStart()
    {
        Reset();
        uint64_t made = script::ScriptHost::Constructed();
        {
            // Its session_start (here one the entry registers) before the room's room_spawn
            Session lazy(SpawnRoom(), MakeState(), true, nullptr, {},
                         MakeActions({LuaEntry("log('lazy ' .. room) events.on('session_start', function() log('start') end)\n"
                                               "events.on('room_spawn', function() log('spawn') end)")}));
            CHECK_EQ(script::ScriptHost::Constructed(), made + 1);
            CHECK(logs == (std::vector<std::string>{"Lua: lazy 1", "Lua: start", "Lua: spawn"}));
        }
        Reset();
        made = script::ScriptHost::Constructed();
        {
            Session stock(SpawnRoom(), MakeState(), true, nullptr, {}, MakeActions({HideEntry(0), HideEntry(1, false)}));
            stock.Tick(5);
            stock.session.Leave();
            stock.session.Enter(SpawnRoom(), PLAYER);
            stock.Tick(5);
            CHECK(stock.session.GetEntities().GetEntities().at(1).hidden_by_flags);
            CHECK_EQ(script::ScriptHost::Constructed(), made);
            CHECK(logs.empty());
        }
        Reset();
        {
            Session none(SpawnRoom(), MakeState(), false, nullptr, {}, MakeActions({LuaEntry("log('never')"), HideEntry(1)}));
            none.session.Leave();
            none.session.Enter(SpawnRoom(), PLAYER);
            CHECK_EQ(CountLogs("Lua: room_actions.yaml: entry 0 (room Test): the archive's Lua didn't load"), 1u);
            CHECK(none.session.GetEntities().GetEntities().at(1).hidden_by_flags);
        }
        Reset();
        {
            Session broken(SpawnRoom(), MakeState(), true, nullptr, {}, MakeActions({LuaEntry("log('a')\nlog(\n"), HideEntry(1)}));
            broken.session.Leave();
            broken.session.Enter(SpawnRoom(), PLAYER);
            CHECK_EQ(CountLogs("entry 0 (room Test)"), 1u);
            // Named as a runtime fault is: its short name, its line the text's
            CHECK_EQ(CountLogs("Lua: room_actions.yaml: entry 0 (room Test) (Lua) line 3: "), 1u);
            CHECK_EQ(CountLogs("(not run again this session)"), 1u);
            CHECK(broken.session.GetEntities().GetEntities().at(1).hidden_by_flags);
        }
    }

    // Budgets: a lua: entry runs on limits.hooks.room_spawn (room_spawn's API at the same point);
    // a load's lua: entries and room_spawn functions share one whole limits.dispatch of their own
    // (an event that doesn't come again: the frame's conditions can't have spent it), and one the
    // total stops is undone, logged, and runs again at the next load
    void CheckRoomSpawnBudget()
    {
        Reset();
        auto limited = std::make_shared<script::ScriptLibrary>(*MakeLibrary());
        limited->limits.hooks["room_spawn"] = 2000;
        script::Check(*limited);
        Session own(SpawnRoom(), MakeState(), true, limited, {}, MakeActions({LuaEntry("for i = 1, 100000 do end")}));
        CHECK_EQ(CountLogs("ran past its 2000 instructions (lua.yaml limits.hooks.room_spawn)"), 1u);

        // One total for the load's Lua: the entry spends most of it, the hook's function is stopped
        Reset();
        auto shared = std::make_shared<script::ScriptLibrary>(*MakeModuleLibrary(
            "events.on('room_spawn', function() for i = 1, 40000 do end log('hook done') end) return {}\n"));
        shared->limits.instructions = 100000;
        shared->limits.dispatch = 60000;
        const auto busy = MakeActions({LuaEntry("for i = 1, 40000 do end log('entry done')")});
        Session both(SpawnRoom(), MakeState(), true, shared, {}, busy);
        CHECK_EQ(CountLogs("Lua: entry done"), 1u);
        CHECK_EQ(CountLogs("Lua: hook done"), 0u);
        CHECK_EQ(CountLogs("the room_spawn hook"), 1u);
        CHECK_EQ(CountLogs("(undone; called again next time)"), 1u);
        // A lua: entry the total stops: undone, logged once, run again at the next load
        Reset();
        const auto two = MakeActions({LuaEntry("if not spent then spent = true for i = 1, 40000 do end end"),
                                      LuaEntry("set_flag(62) for i = 1, 40000 do end log('second done')")});
        Session stopped(SpawnRoom(), MakeState(), true, shared, {}, two);
        CHECK_EQ(CountLogs("Lua: second done"), 0u);
        CHECK(!stopped.state->flags.IsSet(62));
        CHECK_EQ(CountLogs("Lua: room_actions.yaml: entry 1 (room Test) (Lua) line 1: ran past its"), 1u);
        CHECK_EQ(CountLogs("(undone; run again at the next load)"), 1u);
        stopped.session.Leave();
        stopped.session.Enter(SpawnRoom(), PLAYER);
        CHECK_EQ(CountLogs("Lua: second done"), 1u);
        CHECK(stopped.state->flags.IsSet(62));
        CHECK_EQ(CountLogs("not run again"), 0u);
        // Alone, the hook's function has the whole total
        Reset();
        Session alone(SpawnRoom(), MakeState(), true, shared, {}, MakeActions({}));
        CHECK_EQ(CountLogs("Lua: hook done"), 1u);
        // The frame's conditions spent the total: the next load's Lua still has its own
        Reset();
        lua_test::AddCondition(16, "Busy", "for i = 1, 40000 do end return false\n");
        auto hooked = std::make_shared<script::ScriptLibrary>(*MakeModuleLibrary(
            "events.on('room_spawn', function(room) log('spawned ' .. room) end) return {}\n"));
        hooked->limits.instructions = 100000;
        hooked->limits.dispatch = 500000;
        Session frames(MakeRoomWith(std::vector<uint16_t>(40, 16)), MakeState(), true, hooked);
        frames.Tick(2);
        CHECK_EQ(CountLogs("Lua calls ran past their 500000 instructions together"), 1u);
        frames.session.Leave();
        frames.session.Enter(SpawnRoom(), PLAYER);
        CHECK_EQ(CountLogs("Lua: spawned 1"), 2u);
    }

    // What a load's Lua leaves for the rest of it: the room actions read the records and flags the
    // first room's session_start left (RoomActionLoad::spawned, flags); a debug load logs
    // room_spawn's flags as the entries'; X:Y $7F7F written by bytes is placed parked by X and Y
    // (the game's FindSpritesUnderneath tests the Y byte), a Y of $7F under another X is logged
    void CheckRoomSpawnLoad()
    {
        Reset();
        const auto library = MakeModuleLibrary(
            "events.on('session_start', function() set_flag(72) entity(0).z = 7 end)\n"
            "events.on('room_spawn', function() set_flag(73)\n"
            "  entity(0).y = 0x7F\n"
            "  entity(1).x = 0x7F entity(1).y = 0x7F\n"
            "  entity(2).parked = 'x' entity(2).y = 0x7F\n"
            "  entity(3).y = 0x7F entity(3).x = 0x7F\n"
            "  log('parked ' .. tostring(entity(1).parked) .. ' ' .. tostring(entity(2).parked) .. ' ' ..\n"
            "    tostring(entity(3).parked)) end)\n"
            "return {}\n");
        Session s(SpawnRoom(), MakeState(), true, library, {}, MakeActions({}));
        const auto& load = s.session.GetRoomActionLoad();
        CHECK(load.flags && load.flags->IsSet(72) && !load.flags->IsSet(73));
        CHECK(load.spawned.size() == 5 && load.spawned[0].z == 7);
        CHECK_EQ(CountLogs("Lua: parked xy xy xy"), 1u);
        // Records parked by X, their Y $7F (their other fields kept); placed parked by Y too, no box
        for (std::size_t k = 1; k <= 3; ++k)
        {
            CHECK(After(s).size() == 5 && After(s)[k].parked == SpriteBody::Parked::X && After(s)[k].y == 0x7F);
            CHECK(s.Body(k).parked == SpriteBody::Parked::XY && s.Body(k).cell_x == 0x7F && s.Body(k).cell_y == 0x7F);
        }
        CHECK_EQ(CountLogs("Test: entity 0's Lua left it y 0x7F under an x that isn't 0x7F (the game's parked by Y alone)"), 1u);
        CHECK_EQ(CountLogs("parked by Y alone"), 1u);
        // A game load doesn't log the flags; a debug one does, room_spawn's as the entries'
        CHECK_EQ(CountLogs("the room_spawn hook sets flag"), 0u);
        s.state->flags.Set(73, false);
        s.session.Leave();
        s.session.Enter(SpawnRoom(), PLAYER, RoomSession::EnterMode::DEBUG);
        CHECK_EQ(CountLogs("Test: the room_spawn hook sets flag 0x49"), 1u);
        CHECK_EQ(CountLogs("the room_spawn hook sets flag"), 1u);
    }

    // A host made later than the session's first frame (no modules: at a lua: entry of a later
    // room) still runs its session_start, as it is made: after the chain, before room_spawn
    void CheckLateSessionStart()
    {
        Reset();
        RoomAct::Entry late = LuaEntry("log('late') events.on('session_start', function() log('start') end)\n"
                                       "events.on('room_spawn', function() log('spawn') end)");
        late.room = 2;
        Session s(SpawnRoom(), MakeState(), true, nullptr, {}, MakeActions({late}));
        s.Tick(3);
        CHECK(logs.empty());
        RoomGraphics second = SpawnRoom();
        second.info.index = 2;
        s.session.Leave();
        s.session.Enter(std::move(second), PLAYER);
        CHECK(logs == (std::vector<std::string>{"Lua: late", "Lua: start", "Lua: spawn"}));
        s.Tick(2);
        CHECK_EQ(CountLogs("Lua: start"), 1u);
    }

    // The total stopping an entry at every load logs it once a session (again after a restart);
    // one not run at all, the total spent before it, says so (nothing undone)
    void CheckRoomSpawnTotalLogs()
    {
        Reset();
        auto library = std::make_shared<script::ScriptLibrary>(*MakeLibrary());
        library->limits.instructions = 100000;
        library->limits.dispatch = 60000;
        script::Check(*library);
        Session s(SpawnRoom(), MakeState(), true, library, {},
                  MakeActions({LuaEntry("for i = 1, 40000 do end"), LuaEntry("set_flag(62) for i = 1, 40000 do end")}));
        CHECK_EQ(CountLogs("entry 1 (room Test) (Lua) line 1: ran past its"), 1u);
        CHECK_EQ(CountLogs("(undone; run again at the next load)"), 1u);
        s.session.Leave();
        s.session.Enter(SpawnRoom(), PLAYER);
        CHECK_EQ(CountLogs("(undone; run again at the next load)"), 1u);
        CHECK(!s.state->flags.IsSet(62));
        s.session.RestartScripts();
        s.session.Leave();
        s.session.Enter(SpawnRoom(), PLAYER);
        CHECK_EQ(CountLogs("(undone; run again at the next load)"), 2u);
        CHECK_EQ(CountLogs("not run again"), 0u);
        // The first entry spends the whole total: the second isn't run
        Reset();
        Session spent(SpawnRoom(), MakeState(), true, library, {},
                      MakeActions({LuaEntry("while true do end"), LuaEntry("set_flag(63) log('second')")}));
        CHECK_EQ(CountLogs("Lua: room_actions.yaml: entry 0 (room Test) (Lua) line 1: ran past its 60000 instructions "
                           "(lua.yaml limits.dispatch) (undone; run again at the next load)"),
                 1u);
        CHECK_EQ(CountLogs("Lua: room_actions.yaml: entry 1 (room Test): wasn't run: its dispatch's limits.dispatch was spent "
                           "(run at the next load)"),
                 1u);
        CHECK_EQ(CountLogs("Lua: second"), 0u);
    }

    // A Lua write of an entity's facing marks its layout dirty (RF_LAYOUT_DIRTY), as the game's
    // turns do (EB_FlashSpin, RefreshSpriteFacing): the frame's LoadSprites lists it even culled or
    // hidden. A call that fails takes it back with the facing.
    void CheckFacingLayoutDirty()
    {
        Reset();
        RoomEntities::Data data = MakeEntityData();
        RoomEntities entities(data);
        const RoomGraphics room = MakeRoomWith({HALT, HALT});
        auto state = MakeState();
        entities.Spawn(room, state.get());
        EntityBehaviours behaviours(EntityBehaviours::Data{data.behaviours, data.rules, data.types, data.log});
        SpriteList bodies(3);
        behaviours.Reset(room, entities.GetRecords(), bodies);
        script::ScriptSession scripts(data.scripts, [](const std::string& m) { logs.push_back(m); });
        behaviours.SetSession({state.get(), &scripts, 1, 1});
        std::vector<uint8_t> sounds;
        GameRandom random;
        EngineWorld world(EngineWorld::Parts{behaviours, bodies, sounds, random});
        script::ScriptHost* host = scripts.Get();
        CHECK(host != nullptr);
        if (!host)
        {
            return;
        }
        const auto turn = host->Condition("turn.yaml", "entity(1).facing = 'SW' return true");
        CHECK(host->CallCondition(turn, world, 0).kind == script::ScriptHost::Outcome::Kind::MET);
        CHECK_EQ(bodies[2].facing, SpriteBody::FACING_SW);
        CHECK(bodies[2].layout_dirty);
        CHECK(!bodies[1].layout_dirty);
        const auto fails = host->Condition("fails.yaml", "entity(0).facing = 'NW' error('no')");
        CHECK(host->CallCondition(fails, world, 0).kind == script::ScriptHost::Outcome::Kind::FAULT);
        CHECK(!bodies[1].layout_dirty && bodies[1].facing != SpriteBody::FACING_NW);
    }
}

namespace
{
    void CheckPlaybackApi()
    {
        Reset();
        const auto library = MakeModuleLibrary(
            "n = 0\n"
            "events.on('frame', function()\n"
            "  n = n + 1\n"
            "  if n == 1 then log(string.format('door %04X %s %d %s', game.playback, tostring(game.playback_sequence),\n"
            "    game.playback_step, game.playback_owner)) end\n"
            "  if n == 2 then game.play_input(10) log('seq ' .. game.playback_sequence .. ' ' .. game.playback_owner ..\n"
            "    ' ' .. #game.playback_sequences .. ' ' .. game.playback_sequences[11][1].timer) end\n"
            "  if n == 3 then local ok, e = pcall(game.play_input, #game.playback_sequences) log('range ' .. tostring(ok) .. ' ' .. e) end\n"
            "  if n == 4 then local off = game.playback_offset game.playback = 0x00FE\n"
            "    log('lock ' .. game.playback .. ' ' .. tostring(game.playback_offset == off) .. ' ' .. game.playback_owner) end\n"
            "  if n == 5 then local ok, e = pcall(function() game.playback_step = 1 end) log('step ' .. e) end\n"
            "  if n == 8 then game.playback = 0 log('stopped ' .. game.playback_owner) end\n"
            "  if n == 9 then log('owner ' .. game.playback_owner) end\n"
            "end)\n"
            "events.on('frame', function() if n == 6 then game.lock_player_input() end end)\n"
            "events.on('frame', function() if n == 7 then game.playback = 0 error('boom') end end)\n"
            "return {}\n");
        Session s(MakeRoom(), MakeState(), true, library);
        const InputPlaybackRules rules = MakeInputPlayback();
        using Owner = ControllerPlayback::Owner;
        // A door's walk (sequence 0: down-right, 18 frames), read from the frame hook
        s.session.GetPlayback().Start(0, Owner{Owner::Kind::DOOR});
        s.Tick();
        CHECK_EQ(CountLogs("Lua: door 0A11 0 0 door"), 1u);
        s.session.GetPlayback().Stop();
        // play_input(10) after the frame's entities: played from the next frame's :26
        s.Tick();
        CHECK_EQ(CountLogs("Lua: seq 10 lua " + std::to_string(rules.sequences.size()) + " 81"), 1u);
        const InputPlaybackRules::Step first = rules.sequences[10].steps[0];
        CHECK_EQ(s.session.GetPlayback().Word(), static_cast<uint16_t>(first.buttons << 8 | first.timer));
        CHECK(s.session.GetPlayback().GetOwner().kind == Owner::Kind::LUA);
        s.Tick();
        CHECK_EQ(s.session.GetPlayer().GetControls(), first.buttons);
        CHECK_EQ(CountLogs("Lua: range false"), 1u);
        CHECK_EQ(CountLogs("is past the archive's"), 1u);
        const uint32_t offset = s.session.GetPlayback().Offset();
        s.Tick();
        CHECK_EQ(CountLogs("Lua: lock 254 true lua"), 1u);
        CHECK(s.session.GetPlayback().GetOwner().kind == Owner::Kind::LUA);
        CHECK_EQ(s.session.GetPlayback().Word(), ControllerPlayback::LOCK_WORD);
        CHECK_EQ(s.session.GetPlayback().Offset(), offset);
        s.Tick();
        CHECK_EQ(CountLogs("game.playback_step can't be set"), 1u);
        s.session.GetPlayback().Stop();
        s.Tick();
        // The behaviours' LockPlayerInput: PlaybackInput of uses.lock's sequence (its hold), not a
        // raw lock over where the offset was (in sequence 10)
        CHECK_EQ(s.session.GetPlayback().Word(), ControllerPlayback::LOCK_WORD);
        CHECK(s.session.GetPlayback().Sequence() == std::optional<std::size_t>(rules.lock));
        CHECK_EQ(s.session.GetPlayback().Step(), 0u);
        CHECK(s.session.GetPlayback().GetOwner().kind == Owner::Kind::LUA);
        // A failed call's write undone: the lock stays
        s.Tick();
        CHECK_EQ(CountLogs("boom"), 1u);
        CHECK_EQ(s.session.GetPlayback().Word(), ControllerPlayback::LOCK_WORD);
        // A stop's owner is who stopped it
        s.Tick();
        CHECK_EQ(CountLogs("Lua: stopped lua"), 1u);
        CHECK_EQ(s.session.GetPlayback().Word(), 0);
        // A behaviour's: its room slot (not its script)
        s.session.GetPlayback().Start(0, Owner{Owner::Kind::BEHAVIOUR, 2, 7, 1});
        s.Tick();
        CHECK_EQ(CountLogs("Lua: owner behaviour:2"), 1u);
        // lock_player_input() clears the player's action (a fall's, here), as LockPlayerInput does
        Reset();
        const auto locks = MakeModuleLibrary("events.on('frame', function()\n"
                                             "  local before = player.action game.lock_player_input()\n"
                                             "  log('action ' .. tostring(before ~= 0) .. ' ' .. player.action .. ' ' .. game.playback_owner)\n"
                                             "end)\n"
                                             "return {}\n");
        Session falling(MakeRoom(), MakeState(), true, locks, {}, nullptr, EntityPosition{60, 60, 8, 8, 48, Facing::SOUTH_WEST});
        falling.Tick();
        CHECK_EQ(CountLogs("Lua: action true 0 lua"), 1u);
        CHECK_EQ(falling.session.GetPlayback().Word(), ControllerPlayback::LOCK_WORD);
        CHECK_EQ(falling.session.GetPlayer().GetState().action, 0);
        CHECK_EQ(falling.session.GetBodies().at(0).action, 0);
        // A call that fails after it: the lock and the action's clear undone, the player's and their
        // body's
        Reset();
        const auto fails = MakeModuleLibrary("events.on('frame', function() game.lock_player_input() error('boom') end)\n"
                                             "return {}\n");
        Session undone(MakeRoom(), MakeState(), true, fails, {}, nullptr, EntityPosition{60, 60, 8, 8, 48, Facing::SOUTH_WEST});
        undone.Tick();
        CHECK_EQ(CountLogs("boom"), 1u);
        CHECK_EQ(undone.session.GetPlayback().Word(), 0);
        CHECK(undone.session.GetPlayer().GetState().action != 0);
        CHECK(undone.session.GetBodies().at(0).action != 0);
    }

    // The playback written as a room's entities spawn: its owner the last writer there (a room
    // action's set: "room"; Lua's: "lua"), read there too; and written with the playback alone,
    // without a game state (lua_state), as at API 3
    void CheckSpawnPlaybackOwner()
    {
        using Owner = ControllerPlayback::Owner;
        Reset();
        RoomAct::Entry lock;
        lock.room = 1;
        lock.continues = true;
        Cond::Action write;
        write.kind = Cond::Action::Kind::SET;
        write.target = Cond::Action::Target::PLAYBACK;
        write.playback = {{Cond::PlaybackField::WORD, ControllerPlayback::LOCK_WORD}};
        lock.body = {write};
        const auto reads = MakeModuleLibrary(
            "events.on('room_spawn', function() log('owner ' .. game.playback_owner .. ' ' .. game.playback) end)\nreturn {}\n");
        Session s(SpawnRoom(), StateFrom(1), true, reads, {}, MakeActions({lock}));
        CHECK_EQ(CountLogs("Lua: owner room 254"), 1u);
        CHECK_EQ(s.session.GetPlayback().Word(), ControllerPlayback::LOCK_WORD);
        CHECK(s.session.GetPlayback().GetOwner().kind == Owner::Kind::ROOM);
        Reset();
        const auto writes = MakeModuleLibrary(
            "events.on('room_spawn', function() game.playback = 0x01FE log('owner ' .. game.playback_owner) end)\nreturn {}\n");
        Session none(SpawnRoom(), nullptr, true, writes);
        CHECK_EQ(CountLogs("Lua: owner lua"), 1u);
        CHECK_EQ(CountLogs("doesn't keep"), 0u);
        CHECK_EQ(none.session.GetPlayback().Word(), 0x01FE);
        CHECK(none.session.GetPlayback().GetOwner().kind == Owner::Kind::LUA);
    }

    // The behaviours' RotatePlayer and LockPlayerInput, as the frame hook (after the frame's
    // entities, before the player's body is synced again) reads the player's body: the facing
    // turned (RotationAndSize); a tick undone as a loop (LOOP_VISITS) puts the action
    // LockPlayerInput cleared back on the body too
    void CheckPlayerCommandsSeen()
    {
        Reset();
        const auto library = MakeModuleLibrary(
            "events.on('frame', function() log('player ' .. player.facing .. ' ' .. tostring(player.action ~= 0) .. ' ' ..\n"
            "  game.playback) end)\nreturn {}\n");
        Session turned(MakeRoomWith({ROTATE_SE}), MakeState(), true, library);
        turned.Tick();
        CHECK_EQ(CountLogs("Lua: player SE false 0"), 1u);
        Reset();
        Session looped(MakeRoomWith({LOCK_LOOP}), MakeState(), true, library, {}, nullptr,
                       EntityPosition{60, 60, 8, 8, 48, Facing::SOUTH_WEST});
        looped.Tick();
        CHECK(looped.State(0).stopped == Stop::LOOP);
        CHECK_EQ(CountLogs("Lua: player SW true 0"), 1u);
    }
}

int main()
{
    CheckClearedSlot();
    CheckMetAndNotMet();
    CheckRoomOrder();
    CheckLoopUndo();
    CheckJournalBounded();
    CheckFailures();
    CheckNoState();
    CheckNoCap();
    CheckLifetimes();
    CheckNotSolidSurvivesSync();
    CheckSeam();
    CheckHooks();
    CheckStock();
    CheckHostile();
    CheckLife();
    CheckFrameTotal();
    CheckCeiling();
    CheckRoomSpawnOrder();
    CheckRoomSpawnWrites();
    CheckRoomSpawnRollback();
    CheckSpawnOnly();
    CheckAppearance();
    CheckRoomSpawnStart();
    CheckRoomSpawnBudget();
    CheckRoomSpawnLoad();
    CheckLateSessionStart();
    CheckRoomSpawnTotalLogs();
    CheckFacingLayoutDirty();
    CheckPlaybackApi();
    CheckSpawnPlaybackOwner();
    CheckPlayerCommandsSeen();
    std::printf("lua_conditions_test: %d passed, %d failed\n", check::passed, check::failed);
    for (const std::string& message : logs)
    {
        std::printf("log: %s\n", message.c_str());
    }
    return check::failed == 0 ? 0 : 1;
}
