// cutscene_suspend_test: a cutscene's hold on the frame inside an entity's tick
// (EntityBehaviours: Flow::SUSPEND, GetSuspended, Resume), driven by the engine's binding of
// StartLoCutscene (EntityBehaviours::StartCutscene: with a cutscene host whose check passes every
// cutscene, Context::Suspend with its param, Flow::SUSPEND), on a hand-made room. Needs no ROM or
// archive.
// - with no host (no cutscenes), the command stops the script on its record, as an unbound one;
// - Run stops at the entity, its record (the StartLoCutscene) not done, and says which cutscene; the
//   entities after it haven't run, those before it have;
// - Resume NORMAL: the record done (_runScript's ProcessNextCmdImmediately_2), the entity's next
//   command in the same tick (a WaitForFlagSet of the flag the cutscene set passes at once), then the
//   entities after it;
// - Resume ABANDON: the record kept (the same cutscene starts again on the next Run), the entities
//   after it not run;
// - the journal's commit: a loop the game never leaves after the cutscene, in the same tick, is
//   undone back to the cutscene only (the flag set before it stays, the one after it is cleared), the
//   entity standing on the record after the cutscene;
// - two suspensions in one frame: Resume returns the next one's index;
// - a command of the rest of the tick that stops the game (Item's shop texts) stops Resume as Run;
// - the sounds: those before the cutscene the Run's, the rest of the tick's then those after it the
//   Resume's.
// - PrintText ($59, EB_PrintText: the engine's binding, with a host whose check passes): the tick
//   suspends inside it (Suspended::Kind::PRINT_TEXT, the string BehavParam << 8 | the record's third
//   byte), Resume NORMAL goes on past its 3-byte record (LoadNextCmd(3)) in the same tick; with no
//   host, or one that refuses, the script stops on the record (Stop::UNSUPPORTED), logged.
// - inside an enemy AI's tick (EnemyAI_Knight2_A's _idle: bsr j_j_OnTick, then its range test, as
//   Room226's knight's): the cutscene and the text run there; Resume goes on with the script's tick,
//   then the AI's, then the entities after the one whose turn it was (Suspended::place; the script may
//   be another entity's); two in one tick; an AI that fails after it stands, what came before the hold
//   kept; ABANDON and a new Run or room let the AI's tick go; a loop back to a cutscene of no frames is
//   caught; $2B's and an on_tick the AI's Lua can't wait in are refused, logged.
// Exits 1 if a check fails.
#include "../collision/Check.h"
#include "../combat/AiEngine.h"

#include "BehaviourContext.h"
#include "RoomEntities.h"
#include "combat/Spawn.h"
#include "script/ScriptHost.h"
#include "state/FlagSet.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace
{
using Flow = EntityBehaviours::Flow;
using Mode = EntityBehaviours::ResumeMode;

constexpr uint16_t TYPE = 1;
constexpr uint16_t ENEMY = 2; // Its AI the routine Orc1, whose body each test gives
constexpr uint8_t SPRITE = 1;

// Command bytes made up for these scripts (Pause's 0: a word of 0 halts), with their records' sizes
enum Cmd : uint8_t
{
    PAUSE = 0x00,
    GOTO = 0x01,
    RUN_SPECIAL_AI = 0x2B,
    SET_FLAG = 0x41,
    WAIT_SET = 0x42,
    CUTSCENE = 0x4E,
    SOUND = 0x50,
    STOP = 0x54,
    PRINT_TEXT = 0x59,
};
enum Script : uint16_t
{
    HALT,       // Pause 0
    CUT,        // StartLoCutscene 5, WaitForFlagSet 1.0 (flag 8), SetFlag 1.1 (flag 9), Pause 0
    AFTER,      // SetFlag 1.2 (flag 10), Pause 0
    LOOP_AFTER, // SetFlag 1.3 (flag 11), StartLoCutscene 6, SetFlag 1.4 (flag 12), GoToInstruction -3: a loop
    CUT_TWICE,  // StartLoCutscene 7, SetFlag 1.5 (flag 13), Pause 0
    CUT_SOUND,  // StartLoCutscene 8, TestSound $21, Pause 0
    SOUND_ONLY, // TestSound $22, Pause 0
    PRINT,      // PrintText $0123, SetFlag 1.6 (flag 14), Pause 0
    LOOP_CUT,   // StartLoCutscene 9, GoToInstruction -2: a loop
    SPECIAL,    // RunSpecialAI
    CUT_CUT,    // StartLoCutscene 5, StartLoCutscene 7, SetFlag 1.5 (flag 13), Pause 0
    CUT_STOP,   // StartLoCutscene 5, TestStop, Pause 0
    STOP_ONLY,  // TestStop, Pause 0
    SCRIPT_COUNT,
};
std::shared_ptr<BehaviourData> MakeBehaviours()
{
    BehaviourProgram::Commands c;
    c[PAUSE] = BehaviourProgram::Command{"Pause", 2, 0};
    c[GOTO] = BehaviourProgram::Command{"GoToInstruction", 2, 1};
    c[RUN_SPECIAL_AI] = BehaviourProgram::Command{"RunSpecialAI", 1, 0};
    c[SET_FLAG] = BehaviourProgram::Command{"SetFlag", 3, 0};
    c[WAIT_SET] = BehaviourProgram::Command{"WaitForFlagSet", 3, 0};
    c[CUTSCENE] = BehaviourProgram::Command{"StartLoCutscene", 2, 0};
    c[SOUND] = BehaviourProgram::Command{"TestSound", 2, 0};
    c[STOP] = BehaviourProgram::Command{"TestStop", 2, 0};
    c[PRINT_TEXT] = BehaviourProgram::Command{"PrintText", 3, 0};
    std::vector<std::vector<uint8_t>> s(SCRIPT_COUNT);
    s[HALT] = {PAUSE, 0};
    s[CUT] = {CUTSCENE, 5, WAIT_SET, 1, 0, SET_FLAG, 1, 1, PAUSE, 0};
    s[AFTER] = {SET_FLAG, 1, 2, PAUSE, 0};
    s[LOOP_AFTER] = {SET_FLAG, 1, 3, CUTSCENE, 6, SET_FLAG, 1, 4, GOTO, static_cast<uint8_t>(-3)};
    s[CUT_TWICE] = {CUTSCENE, 7, SET_FLAG, 1, 5, PAUSE, 0};
    s[CUT_SOUND] = {CUTSCENE, 8, SOUND, 0x21, PAUSE, 0};
    s[SOUND_ONLY] = {SOUND, 0x22, PAUSE, 0};
    s[PRINT] = {PRINT_TEXT, 0x01, 0x23, SET_FLAG, 1, 6, PAUSE, 0};
    s[LOOP_CUT] = {CUTSCENE, 9, GOTO, static_cast<uint8_t>(-2)};
    s[SPECIAL] = {RUN_SPECIAL_AI};
    s[CUT_CUT] = {CUTSCENE, 5, CUTSCENE, 7, SET_FLAG, 1, 5, PAUSE, 0};
    s[CUT_STOP] = {CUTSCENE, 5, STOP, 0, PAUSE, 0};
    s[STOP_ONLY] = {STOP, 0, PAUSE, 0};
    std::vector<std::size_t> lengths;
    std::vector<uint8_t> bytes;
    for (const auto& script : s)
    {
        lengths.push_back(script.size());
        bytes.insert(bytes.end(), script.begin(), script.end());
    }
    BehaviourSpawnRules spawn;
    spawn.item_behaviour = HALT;
    spawn.stagger_behaviour = SCRIPT_COUNT; // None
    auto data = std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram(lengths, bytes, c), spawn, {}, 0x6C, {}});
    data->enemy_ai_types = {ENEMY};
    data->enemy_ai_routines = {"Orc1"};
    return data;
}

std::vector<std::string> logs;

RoomEntities::Data MakeEntityData()
{
    auto types = std::make_shared<EntityTypes>();
    (*types)[TYPE] = EntityType{"Npc", SPRITE, {}, {}, 0, {}, {}};
    (*types)[ENEMY] = EntityType{"Enemy", SPRITE, {}, {}, 0, {}, {}};
    (*types)[ENEMY].enemy_stats = EntityType::EnemyStats{5, 3, 0, 0, 0, 0};
    auto rules = std::make_shared<EntitySpawnRules>();
    rules->enemy_stats = {0xFF, 7, 0x7F, 8};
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

// A sound queued (as PlaySound's trap #0), and the next command this tick
Flow QueueSound(EntityBehaviours::Context& c)
{
    c.sounds.push_back(c.state.param);
    return behaviour::Next(c, 2);
}

// A command that stops the game for a sequence of the player's actions (as Item's shop texts), once
Flow StopOnce(EntityBehaviours::Context& c)
{
    c.StopForSequence();
    behaviour::Next(c, 2);
    return Flow::END_TICK;
}

struct Room
{
    RoomEntities::Data data = MakeEntityData();
    RoomGraphics room;
    RoomEntities entities{data};
    EntityBehaviours behaviours{EntityBehaviours::Data{data.behaviours, data.rules, data.types, data.log},
                                {EntityBehaviours::ExtraBinding{"TestSound", 2, &QueueSound},
                                 EntityBehaviours::ExtraBinding{"TestStop", 2, &StopOnce}}};
    SpriteList bodies;
    GameRandom random;
    PendingHit hit;
    CollisionRules rules{};
    FlagSet flags{64};
    std::unique_ptr<script::ScriptSession> lua;

    // tick: the AI of the entities of enemies (Orc1's body's tick, a function of e; its reset ticks)
    explicit Room(const std::vector<uint16_t>& scripts, const std::vector<std::size_t>& enemies = {}, const std::string& tick = {})
    {
        room.info.index = room.info.original = 1;
        room.info.name = "Test";
        room.map.heightmap_width = room.map.heightmap_height = 40;
        room.map.heightmap.assign(40 * 40, 0);
        for (std::size_t k = 0; k < scripts.size(); ++k)
        {
            RoomEntity entity;
            entity.hostile = std::find(enemies.begin(), enemies.end(), k) != enemies.end();
            entity.type = entity.hostile ? ENEMY : TYPE;
            entity.position = EntityPosition{static_cast<int>(10 + 3 * k), 20, 8, 8, 0, Facing::NORTH_EAST};
            entity.behaviour = scripts[k];
            entity.speed = 1;
            entity.no_pickup = true;
            entity.no_gravity = true;
            room.entities.push_back(entity);
        }
        entities.Spawn(room, nullptr);
        entities.ApplyFlagTables(room, nullptr);
        entities.Place(room);
        bodies.assign(scripts.size() + 1, SpriteBody{});
        bodies[0].cell_x = bodies[0].cell_y = 60;
        for (std::size_t k = 0; k < scripts.size(); ++k)
        {
            bodies[k + 1] = entities.GetBody(k, room, rules);
        }
        behaviours.Reset(room, entities.GetRecords(), bodies);
        behaviours.SetFlags(&flags);
        behaviours.SetCutsceneHost({[](uint16_t, std::size_t) { return std::string(); }, {}});
        behaviours.SetPrintTextHost([] { return std::string(); });
        if (!enemies.empty())
        {
            lua = std::make_unique<script::ScriptSession>(
                ai_engine::MakeLibrary({}, {{"Orc1", "return ai.define('Orc1', {tick = function(e)\n" + tick +
                                                         "\nend, reset = function(e) e:on_tick() end})\n"}}),
                data.log);
            EntityBehaviours::Session session;
            session.scripts = lua.get();
            behaviours.SetSession(session);
        }
    }
    std::optional<std::size_t> Run() { return behaviours.Run(bodies, [](int, int) -> uint16_t { return 0; }, random, hit, rules, 0); }
    std::optional<std::size_t> Resume(Mode mode, bool same_frame = false)
    {
        return behaviours.Resume(mode, bodies, [](int, int) -> uint16_t { return 0; }, random, hit, rules, same_frame);
    }
    int Ai(std::size_t k) const { return bodies.at(k + 1).ai_state; }
    int Counter(std::size_t k) const { return bodies.at(k + 1).ai_counter; }
    const EntityBehaviours::Entity& Entity(std::size_t k) const { return behaviours.GetEntities().at(k); }
    uint32_t Ptr(std::size_t k) const { return behaviours.GetEntities().at(k).state.ptr; }
};

void Normal()
{
    Room r({AFTER, CUT, AFTER});
    r.flags.Clear(10);
    const uint32_t start = r.Ptr(1);
    const auto stopped = r.Run();
    CHECK(stopped && *stopped == 1);
    CHECK(r.behaviours.GetSuspended() && r.behaviours.GetSuspended()->index == 1 && r.behaviours.GetSuspended()->cutscene == 5);
    CHECK_EQ(r.Ptr(1), start); // The record not done
    CHECK(r.flags.IsSet(10)); // Entity 0 ran (flag 10, its SetFlag)
    r.flags.Clear(10);
    // The cutscene sets flag 8; on return the WaitForFlagSet sees it in the same tick
    r.flags.Set(8);
    CHECK(!r.Resume(Mode::NORMAL));
    CHECK(!r.behaviours.GetSuspended());
    CHECK(r.flags.IsSet(9));
    CHECK_EQ(r.Ptr(1), start + 2 + 3 + 3); // At the Pause 0
    CHECK(r.flags.IsSet(10)); // Entity 2 ran after it
}

void Abandon()
{
    Room r({CUT, AFTER});
    const uint32_t start = r.Ptr(0);
    CHECK(r.Run() == std::optional<std::size_t>(0));
    r.flags.Set(8);
    CHECK(!r.Resume(Mode::ABANDON));
    CHECK_EQ(r.Ptr(0), start);
    CHECK(!r.flags.IsSet(9));
    CHECK(!r.flags.IsSet(10)); // Entity 1 didn't run
    // The next frame: the same cutscene again
    CHECK(r.Run() == std::optional<std::size_t>(0));
    CHECK(r.behaviours.GetSuspended() && r.behaviours.GetSuspended()->cutscene == 5);
}

void JournalCommit()
{
    Room r({LOOP_AFTER});
    CHECK(r.Run() == std::optional<std::size_t>(0));
    CHECK(r.flags.IsSet(11));
    const uint32_t after_cutscene = r.Ptr(0) + 2;
    CHECK(!r.Resume(Mode::NORMAL));
    // The loop after the cutscene is undone, to the cutscene only
    CHECK(r.flags.IsSet(11));
    CHECK(!r.flags.IsSet(12));
    CHECK_EQ(r.Ptr(0), after_cutscene);
    CHECK(r.behaviours.GetEntities().at(0).state.stopped == BehaviourState::Stop::LOOP);
}

void Twice()
{
    Room r({CUT_TWICE, CUT_TWICE, AFTER});
    CHECK(r.Run() == std::optional<std::size_t>(0));
    CHECK(r.behaviours.GetSuspended()->cutscene == 7);
    // Entity 0 goes on (flag 13), then entity 1 starts its own: Resume returns its index
    CHECK(r.Resume(Mode::NORMAL) == std::optional<std::size_t>(1));
    CHECK(r.flags.IsSet(13));
    CHECK(r.behaviours.GetSuspended() && r.behaviours.GetSuspended()->index == 1);
    CHECK(!r.flags.IsSet(10));
    CHECK(!r.Resume(Mode::NORMAL));
    CHECK(r.flags.IsSet(10));
}

// A command after the cutscene, in the same tick, that stops the game: Resume stops there as Run
// does, the entities after it once it is over
void StopAfter()
{
    Room r({CUT_STOP, AFTER});
    CHECK(r.Run() == std::optional<std::size_t>(0));
    CHECK(r.Resume(Mode::NORMAL) == std::optional<std::size_t>(0));
    CHECK(!r.behaviours.GetSuspended());
    CHECK(!r.flags.IsSet(10));
    // In an AI's tick of another entity's script, which the loop after its cutscene undoes: the stop
    // is a third one's, and holds all the same
    Room ai({HALT, LOOP_AFTER, STOP_ONLY, AFTER}, {0}, "if e.ai_state == 0 then\ne.ai_state = 1\nentity(1):on_tick()\nentity(2):on_tick()\nend");
    CHECK(ai.Run() == std::optional<std::size_t>(0));
    CHECK(ai.Resume(Mode::NORMAL) == std::optional<std::size_t>(0));
    CHECK(!ai.behaviours.GetSuspended());
    CHECK(ai.Entity(1).state.stopped == BehaviourState::Stop::LOOP);
    CHECK(!ai.flags.IsSet(10));
}

// The sounds of the rest of the tick and of the entities after it, in order, for the frame
void Sounds()
{
    Room r({SOUND_ONLY, CUT_SOUND, SOUND_ONLY});
    CHECK(r.Run() == std::optional<std::size_t>(1));
    CHECK(r.behaviours.GetSounds() == std::vector<uint8_t>{0x22});
    CHECK(!r.Resume(Mode::NORMAL));
    CHECK(r.behaviours.GetSounds() == (std::vector<uint8_t>{0x21, 0x22}));
}
} // namespace

void PrintText()
{
    {
        Room r({PRINT, AFTER});
        const uint32_t start = r.Ptr(0);
        CHECK(r.Run() == std::optional<std::size_t>(0));
        const auto& s = r.behaviours.GetSuspended();
        CHECK(s && s->kind == EntityBehaviours::Suspended::Kind::PRINT_TEXT && s->string == 0x0123);
        CHECK_EQ(r.Ptr(0), start); // The record not done
        CHECK(!r.flags.IsSet(14));
        CHECK(!r.flags.IsSet(10)); // Entity 1 not run yet
        CHECK(!r.Resume(Mode::NORMAL));
        CHECK(!r.behaviours.GetSuspended());
        CHECK(r.flags.IsSet(14)); // Past the 3-byte record, the SetFlag in the same tick
        CHECK_EQ(r.Ptr(0), start + 3 + 3); // At the Pause 0
        CHECK(r.flags.IsSet(10));
        // A cutscene's suspension after it still resumes past its 2-byte record
        Room c({CUT});
        const uint32_t cut = c.Ptr(0);
        CHECK(c.Run() == std::optional<std::size_t>(0));
        CHECK(c.behaviours.GetSuspended() && c.behaviours.GetSuspended()->kind == EntityBehaviours::Suspended::Kind::CUTSCENE);
        c.flags.Set(8);
        CHECK(!c.Resume(Mode::NORMAL));
        CHECK_EQ(c.Ptr(0), cut + 2 + 3 + 3);
    }
    for (const bool host : {false, true})
    {
        Room r({PRINT, AFTER});
        r.behaviours.SetPrintTextHost({});
        if (host)
        {
            r.behaviours.SetPrintTextHost([] { return std::string("no script textbox"); });
        }
        const uint32_t start = r.Ptr(0);
        logs.clear();
        CHECK(!r.Run());
        CHECK(!r.behaviours.GetSuspended());
        CHECK_EQ(r.Ptr(0), start);
        CHECK(r.behaviours.GetEntities().at(0).state.stopped == BehaviourState::Stop::UNSUPPORTED);
        CHECK(!r.flags.IsSet(14));
        CHECK(r.flags.IsSet(10)); // The entities after it run
        CHECK(!logs.empty());
    }
}

// The AI's tick around the script's: AIState 1, the script's tick, then 2, and the command the
// script stands on by then in AiCounter
const std::string AROUND = "e.ai_state = 1\ne:on_tick()\ne.ai_state = 2\ne.ai_counter = e.behaviour_command";

void InsideAi()
{
    logs.clear();
    for (const uint16_t script : {CUT, PRINT})
    {
        Room r({AFTER, script, AFTER}, {1}, AROUND);
        r.flags.Clear(10);
        const uint32_t start = r.Ptr(1);
        CHECK(r.Run() == std::optional<std::size_t>(1));
        const auto& s = r.behaviours.GetSuspended();
        CHECK(s && s->index == 1 && s->place == 1);
        CHECK(s && (script == CUT ? s->cutscene == 5 : s->string == 0x0123));
        CHECK_EQ(r.Ptr(1), start);
        CHECK_EQ(r.Ai(1), 1); // The AI waits in its on_tick
        CHECK_EQ(r.Counter(1), 0);
        CHECK(r.flags.IsSet(10)); // Entity 0
        r.flags.Clear(10);
        r.flags.Set(8);
        CHECK(!r.Resume(Mode::NORMAL));
        CHECK(!r.behaviours.GetSuspended());
        CHECK(r.flags.IsSet(script == CUT ? 9 : 14)); // The rest of the script's tick
        CHECK_EQ(r.Ai(1), 2);                         // then the AI's, which finds it done
        CHECK_EQ(r.Counter(1), PAUSE);
        CHECK(r.flags.IsSet(10)); // then entity 2
        CHECK(!r.Entity(1).ai_stopped);
        // The next frame's tick is a whole one
        CHECK(!r.Run());
        CHECK_EQ(r.Ai(1), 2);
    }
    CHECK_MSG(logs.size() == 2, std::to_string(logs.size())); // (the edited body's line, once a room)

    // A cutscene in each of two on_ticks of one tick of the AI
    {
        Room r({CUT, AFTER}, {0}, "e:on_tick()\ne.ai_state = e.ai_state + 1\ne:load_behaviour(" + std::to_string(CUT_TWICE) +
                                      ")\ne:on_tick()\ne.ai_state = e.ai_state + 1");
        CHECK(r.Run() == std::optional<std::size_t>(0));
        r.flags.Set(8);
        CHECK(r.Resume(Mode::NORMAL) == std::optional<std::size_t>(0));
        CHECK(r.behaviours.GetSuspended() && r.behaviours.GetSuspended()->cutscene == 7);
        CHECK_EQ(r.Ai(0), 1);
        CHECK(!r.flags.IsSet(10));
        CHECK(!r.Resume(Mode::NORMAL));
        CHECK_EQ(r.Ai(0), 2);
        CHECK(r.flags.IsSet(13));
        CHECK(r.flags.IsSet(10));
    }
    // Another entity's script, ticked by entity 0's AI: entity 0's turn, so entity 1's comes after
    {
        Room r({HALT, CUT_TWICE, AFTER}, {0}, "entity(1):on_tick()\ne.ai_state = 2");
        CHECK(r.Run() == std::optional<std::size_t>(0));
        const auto& s = r.behaviours.GetSuspended();
        CHECK(s && s->index == 1 && s->place == 0);
        CHECK_EQ(r.Ai(0), 0);
        CHECK(!r.Resume(Mode::NORMAL));
        CHECK_EQ(r.Ai(0), 2);
        CHECK(r.flags.IsSet(13));
        CHECK(r.flags.IsSet(10));
    }
    // Two in that script's one tick: held again, the AI still waiting, on entity 0's turn still
    {
        Room r({HALT, CUT_CUT, AFTER}, {0}, "if e.ai_state == 0 then\ne.ai_state = 1\nentity(1):on_tick()\ne.ai_state = 2\nend");
        CHECK(r.Run() == std::optional<std::size_t>(0));
        CHECK(r.Resume(Mode::NORMAL) == std::optional<std::size_t>(0));
        const auto& s = r.behaviours.GetSuspended();
        CHECK(s && s->cutscene == 7 && s->index == 1 && s->place == 0);
        CHECK_EQ(r.Ai(0), 1);
        CHECK(!r.flags.IsSet(13));
        CHECK(!r.Resume(Mode::NORMAL));
        CHECK_EQ(r.Ai(0), 2);
        CHECK(r.flags.IsSet(13));
        CHECK(r.flags.IsSet(10));
    }
    // An error after the hold: what it wrote since is undone, the script's tick is kept, it stands
    {
        logs.clear();
        Room r({CUT, AFTER}, {0}, "e.ai_state = 1\ne:on_tick()\ne.ai_state = 2\nerror('mod')");
        CHECK(r.Run() == std::optional<std::size_t>(0));
        r.flags.Set(8);
        CHECK(!r.Resume(Mode::NORMAL));
        CHECK_EQ(r.Ai(0), 1);
        CHECK(r.flags.IsSet(9));
        CHECK(r.Entity(0).ai_stopped);
        CHECK(r.flags.IsSet(10)); // The entities after it run
        r.flags.Clear(9);
        CHECK(!r.Run());
        CHECK(!r.flags.IsSet(9));
    }
    // ABANDON: the AI's tick ends there, logged; the next frame starts both again
    {
        logs.clear();
        Room r({CUT, AFTER}, {0}, AROUND);
        const uint32_t start = r.Ptr(0);
        CHECK(r.Run() == std::optional<std::size_t>(0));
        CHECK(!r.Resume(Mode::ABANDON));
        CHECK_EQ(r.Ptr(0), start);
        CHECK_EQ(r.Ai(0), 1);
        CHECK(!r.flags.IsSet(10));
        CHECK_EQ(logs.size(), 2u);
        CHECK(logs.back().find("abandoned it") != std::string::npos);
        CHECK(logs.back().find("Test's entity 0's script") != std::string::npos);
        CHECK(logs.back().find("enemy AI Orc1's tick (Test's entity 0)") != std::string::npos);
        CHECK(r.Run() == std::optional<std::size_t>(0));
        r.flags.Set(8);
        CHECK(!r.Resume(Mode::NORMAL));
        CHECK_EQ(r.Ai(0), 2);
    }
    // The room left while it is held: the next room's suspension has no AI's tick of the last
    {
        Room r({CUT, AFTER}, {0}, AROUND);
        CHECK(r.Run() == std::optional<std::size_t>(0));
        logs.clear();
        r.behaviours.Clear();
        CHECK_MSG(logs.size() == 1 && logs.back().find("Enemy AI Orc1's tick (Test's entity 0)") != std::string::npos, std::to_string(logs.size()));
        r.behaviours.Clear();
        CHECK_EQ(logs.size(), 1u); // (nothing held)
        r.room.entities[0].hostile = false;
        r.room.entities[0].type = TYPE;
        r.entities.Spawn(r.room, nullptr);
        r.entities.ApplyFlagTables(r.room, nullptr);
        r.entities.Place(r.room);
        r.bodies[1] = r.entities.GetBody(0, r.room, r.rules);
        r.behaviours.Reset(r.room, r.entities.GetRecords(), r.bodies);
        CHECK(r.Run() == std::optional<std::size_t>(0));
        r.flags.Set(8);
        CHECK(!r.Resume(Mode::NORMAL));
        CHECK_EQ(r.Ai(0), 0);
        CHECK(r.flags.IsSet(9));
    }
    // A new Run lets it go: another entity's cutscene then resumes that one's script alone, and the
    // AI's next tick starts from its top
    {
        Room r({AFTER, CUT}, {1}, AROUND);
        CHECK(r.Run() == std::optional<std::size_t>(1));
        r.behaviours.LoadBehaviourNow(0, CUT_TWICE, r.bodies);
        CHECK(r.Run() == std::optional<std::size_t>(0));
        CHECK(r.Resume(Mode::NORMAL) == std::optional<std::size_t>(1));
        CHECK_EQ(r.Ai(1), 1);
        CHECK_EQ(r.Counter(1), 0);
    }
    // A loop back to a cutscene that takes no frame: caught in that frame, the AI's tick going on; so
    // is an AI that ticks it again and again
    for (const char* tick : {"e.ai_state = 1\ne:on_tick()\ne.ai_state = 2", "while true do e:on_tick() e.ai_state = 2 end"})
    {
        logs.clear();
        Room r({LOOP_CUT, AFTER}, {0}, tick);
        auto stopped = r.Run();
        int resumes = 0;
        for (; stopped && resumes < 50; ++resumes)
        {
            stopped = r.Resume(Mode::NORMAL, true);
        }
        CHECK_MSG(!stopped && resumes < 10, std::to_string(resumes));
        CHECK(r.flags.IsSet(10));
    }
    // and one that loads the script again each time (which clears its stop), however often: the counts
    // don't come round to 0
    {
        Room r({LOOP_CUT, AFTER}, {0}, "for i = 1, 2000 do e:load_behaviour(" + std::to_string(LOOP_CUT) + ") e:on_tick() end\ne.ai_state = 2");
        auto stopped = r.Run();
        int resumes = 0;
        for (; stopped && resumes < 200; ++resumes)
        {
            stopped = r.Resume(Mode::NORMAL, true);
        }
        CHECK_MSG(!stopped && resumes < 10, std::to_string(resumes));
        CHECK_EQ(r.Ai(0), 2);
    }
    // The AI's ScreenShake after the hold: its frames come before the entities after it, as in Run
    {
        Room r({CUT, AFTER}, {0}, "e:on_tick()\nif e.ai_state == 0 then e.ai_state = 1 ai.screen_shake() end");
        auto shake = std::make_shared<combat::SpawnRules>();
        shake->screen_shake = {1, 9, 2, 1};
        r.behaviours.SetSpawnRules(shake);
        CHECK(r.Run() == std::optional<std::size_t>(0));
        CHECK_EQ(r.behaviours.TakeScreenShake(), 0u);
        r.flags.Set(8);
        CHECK(r.Resume(Mode::NORMAL) == std::optional<std::size_t>(0));
        CHECK(!r.behaviours.GetSuspended());
        CHECK_EQ(r.Ai(0), 1);
        CHECK_EQ(r.behaviours.TakeScreenShake(), 4u);
        CHECK(!r.flags.IsSet(10));
    }
    // The enemy_tick hook: once a tick, after all of it
    {
        Room r({CUT, AFTER}, {0}, AROUND);
        auto library = ai_engine::MakeLibrary({}, {{"Orc1", "return ai.define('Orc1', {tick = function(e)\n" + AROUND + "\nend, reset = function(e) end})\n"}});
        library->modules = {{"mod", "lua/mod.lua", "events.on('enemy_tick', function(i) log('enemy ' .. i .. ' ' .. entity(i).ai_state) end)\nreturn {}\n"}};
        r.lua = std::make_unique<script::ScriptSession>(library, r.data.log);
        EntityBehaviours::Session session;
        session.scripts = r.lua.get();
        r.behaviours.SetSession(session);
        const auto hooks = [] { return std::count_if(logs.begin(), logs.end(), [](const std::string& line) { return line.find("enemy 0 ") != std::string::npos; }); };
        logs.clear();
        CHECK(r.Run() == std::optional<std::size_t>(0));
        CHECK_EQ(hooks(), 0);
        r.flags.Set(8);
        CHECK(!r.Resume(Mode::NORMAL));
        CHECK_EQ(hooks(), 1);
        CHECK(!logs.empty() && logs.back().find("enemy 0 2") != std::string::npos);
    }
    // A plain script's hold, of an entity that isn't the first: it doesn't tick again after it
    {
        Room r({AFTER, CUT_CUT});
        CHECK(r.Run() == std::optional<std::size_t>(1));
        CHECK(r.behaviours.GetSuspended() && r.behaviours.GetSuspended()->place == 1);
        CHECK(r.Resume(Mode::NORMAL) == std::optional<std::size_t>(1));
        CHECK(!r.Resume(Mode::NORMAL));
        CHECK(r.flags.IsSet(13));
    }
    // Refused, as a command the engine doesn't run: the script stops on it, the AI's tick goes on
    const std::pair<uint16_t, const char*> refused[] = {
        {SPECIAL, "e:on_tick()\ne.ai_state = 2"}, // $2B's B routine and its tick, the script then CUT's
        {CUT, "coroutine.wrap(function() e:on_tick() end)()\ne.ai_state = 2"},
        {PRINT, "table.sort({2, 1}, function(a, b) e:on_tick() return a < b end)\ne.ai_state = 2"},
    };
    for (const auto& [script, tick] : refused)
    {
        logs.clear();
        Room r({script, AFTER}, {0}, tick);
        if (script == SPECIAL)
        {
            // The reset loads CUT, then ticks it
            r.lua = std::make_unique<script::ScriptSession>(
                ai_engine::MakeLibrary({}, {{"Orc1", "return ai.define('Orc1', {tick = function(e) e:on_tick() e.ai_state = 2 end, "
                                                     "reset = function(e) e:load_behaviour(" + std::to_string(CUT) + ") end})\n"}}),
                r.data.log);
            EntityBehaviours::Session session;
            session.scripts = r.lua.get();
            r.behaviours.SetSession(session);
        }
        CHECK(!r.Run());
        CHECK(!r.behaviours.GetSuspended());
        CHECK_EQ(r.Ai(0), 2);
        CHECK(r.Entity(0).state.stopped == BehaviourState::Stop::UNSUPPORTED);
        CHECK(!r.Entity(0).ai_stopped);
        CHECK(r.flags.IsSet(10));
        bool told = false;
        for (const std::string& line : logs)
        {
            told = told || line.find("inside an enemy AI's call that can't be held") != std::string::npos;
        }
        CHECK(told);
    }
}

int main()
{
    Normal();
    Abandon();
    JournalCommit();
    Twice();
    StopAfter();
    Sounds();
    PrintText();
    InsideAi();
    std::printf("cutscene_suspend_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
