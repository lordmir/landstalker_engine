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
// - the sounds: those before the cutscene the Run's, the rest of the tick's then those after it the
//   Resume's.
// - PrintText ($59, EB_PrintText: the engine's binding, with a host whose check passes): the tick
//   suspends inside it (Suspended::Kind::PRINT_TEXT, the string BehavParam << 8 | the record's third
//   byte), Resume NORMAL goes on past its 3-byte record (LoadNextCmd(3)) in the same tick; with no
//   host, or one that refuses, the script stops on the record (Stop::UNSUPPORTED), logged.
// Exits 1 if a check fails.
#include "../collision/Check.h"

#include "BehaviourContext.h"
#include "RoomEntities.h"
#include "state/FlagSet.h"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace
{
using Flow = EntityBehaviours::Flow;
using Mode = EntityBehaviours::ResumeMode;

constexpr uint16_t TYPE = 1;
constexpr uint8_t SPRITE = 1;

// Command bytes made up for these scripts (Pause's 0: a word of 0 halts), with their records' sizes
enum Cmd : uint8_t
{
    PAUSE = 0x00,
    GOTO = 0x01,
    SET_FLAG = 0x41,
    WAIT_SET = 0x42,
    CUTSCENE = 0x4E,
    SOUND = 0x50,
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
    SCRIPT_COUNT,
};
std::shared_ptr<BehaviourData> MakeBehaviours()
{
    BehaviourProgram::Commands c;
    c[PAUSE] = BehaviourProgram::Command{"Pause", 2, 0};
    c[GOTO] = BehaviourProgram::Command{"GoToInstruction", 2, 1};
    c[SET_FLAG] = BehaviourProgram::Command{"SetFlag", 3, 0};
    c[WAIT_SET] = BehaviourProgram::Command{"WaitForFlagSet", 3, 0};
    c[CUTSCENE] = BehaviourProgram::Command{"StartLoCutscene", 2, 0};
    c[SOUND] = BehaviourProgram::Command{"TestSound", 2, 0};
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
    return std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram(lengths, bytes, c), spawn, {}, 0x6C, {}});
}

std::vector<std::string> logs;

RoomEntities::Data MakeEntityData()
{
    auto types = std::make_shared<EntityTypes>();
    (*types)[TYPE] = EntityType{"Npc", SPRITE, {}, {}, 0, {}, {}};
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

// A sound queued (as PlaySound's trap #0), and the next command this tick
Flow QueueSound(EntityBehaviours::Context& c)
{
    c.sounds.push_back(c.state.param);
    return behaviour::Next(c, 2);
}

struct Room
{
    RoomEntities::Data data = MakeEntityData();
    RoomGraphics room;
    RoomEntities entities{data};
    EntityBehaviours behaviours{EntityBehaviours::Data{data.behaviours, data.rules, data.types, data.log},
                                {EntityBehaviours::ExtraBinding{"TestSound", 2, &QueueSound}}};
    SpriteList bodies;
    GameRandom random;
    PendingHit hit;
    CollisionRules rules{};
    FlagSet flags{64};

    explicit Room(const std::vector<uint16_t>& scripts)
    {
        room.info.index = room.info.original = 1;
        room.info.name = "Test";
        room.map.heightmap_width = room.map.heightmap_height = 40;
        room.map.heightmap.assign(40 * 40, 0);
        for (std::size_t k = 0; k < scripts.size(); ++k)
        {
            RoomEntity entity;
            entity.type = TYPE;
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
    }
    std::optional<std::size_t> Run() { return behaviours.Run(bodies, [](int, int) -> uint16_t { return 0; }, random, hit, rules, 0); }
    std::optional<std::size_t> Resume(Mode mode)
    {
        return behaviours.Resume(mode, bodies, [](int, int) -> uint16_t { return 0; }, random, hit, rules);
    }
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
        r.behaviours.SetPrintTextHost([] { return std::string(); });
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
        c.behaviours.SetPrintTextHost([] { return std::string(); });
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

int main()
{
    Normal();
    Abandon();
    JournalCommit();
    Twice();
    Sounds();
    PrintText();
    std::printf("cutscene_suspend_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
