// cutscene_runner_test: the cutscene runner (src/cutscenes/CutsceneRunner) on hand-made cutscenes
// over a fake world (RamWorld.h: the game's RAM layout, events recorded), its dialogue the tests'
// double (FixedCutsceneDialogue.h: K frames, then over with no frame). Needs no ROM or archive.
// - frames: `wait: n` is n frames; `dialogue` 1 (the flush) + the box's K frames, the steps after it
//   in the Step that finds it over (K = 0: the Step after the flush); `{id, hold: h}` then h more,
//   with no input wait (h = 0 refused); an event's frames; the steps after a wait run in the Step
//   after it;
// - `repeat: {count}` runs its body count times, `{until}` runs it before testing; for_each_entity
//   stops at the list's end (X bit 7);
// - `let`: moveq's sign-extended long, a byte/word immediate replacing the low bits, {from} at the
//   source's size, and/or/xor/add/times, extend, the saved copies;
// - call/return through a helper, goto to a helper (its return is the caller's), goto {cutscene, at}
//   to a label inside an if's branch;
// - abandon mid-body: later steps still run, the result says abandoned (CSA_0063's tail);
// - wait_until polls after each frame; set/add on fields at their sizes, the bits, facing, flags,
//   flag_number words; if on fields, locals, flags, yes_no;
// - the seam: the request as the box gets it, the latch written from its Result (or left), its
//   error faulting the cutscene, a Lua body's answer resumed in the Step the dialogue ends;
// - the cutscene dialogue's capability check (the seam's Missing) folded into the runner's: an
//   integer id's, a computed one's ({local}: every entry's), through helpers;
// - the capability check: a cutscene (or a helper it calls) needing an event the world doesn't run
//   is UNSUPPORTED and runs nothing.
// Exits 1 if a check fails.
#include "../collision/Check.h"
#include "FixedCutsceneDialogue.h"
#include "RamWorld.h"

#include <cstdio>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace
{
namespace Cs = Landstalker::Cutscenes;
using cutscene::Runner;
using Status = Runner::Status;
using cutscene_test::FixedCutsceneDialogue;
using cutscene_test::RamWorld;
using cutscene_test::Symbol;

// A set of cutscenes from their Do bodies (index = position), and helpers
Cs::CutsceneSet MakeSet(const std::vector<std::string>& bodies, const std::string& helpers = "")
{
    Cs::CutsceneSet set;
    for (std::size_t k = 0; k < bodies.size(); ++k)
    {
        set.cutscenes.push_back(Cs::FromYaml("Index: " + std::to_string(k) + "\nDo:\n" + bodies[k], Cs::FileName(static_cast<int>(k))));
    }
    if (!helpers.empty())
    {
        set.helpers = Cs::HelpersFromYaml(helpers);
    }
    return set;
}

struct Rig
{
    Cs::CutsceneSet set;
    RamWorld world;
    std::vector<std::string> logs;
    FixedCutsceneDialogue box{1, 0x00};
    Runner runner{set, world, box, [this](const std::string& m) { logs.push_back(m); }};
    explicit Rig(Cs::CutsceneSet s) : set(std::move(s)) {}

    // Runs cutscene index to its end: the frames it took (-1 if it didn't end in limit)
    int Run(int index, int limit = 1000, const std::function<void(int)>& each_frame = {})
    {
        if (runner.Start(index) == Status::UNSUPPORTED)
        {
            return -2;
        }
        for (int frames = 0; frames <= limit; ++frames)
        {
            const Status s = runner.Step();
            if (s == Status::DONE)
            {
                return frames;
            }
            if (s != Status::FRAME)
            {
                return -1;
            }
            if (each_frame)
            {
                each_frame(frames + 1);
            }
        }
        return -1;
    }
    uint32_t Var(const char* name, int size) { return world.Read(Symbol(name), size); }
    uint32_t Player(const char* field, int size) { return world.Read(Symbol("Player_X") + Symbol(field), size); }
    uint32_t Slot(int slot, const char* field, int size) { return world.Read(Symbol("Sprite1_X") + 0x80u * static_cast<uint32_t>(slot) + Symbol(field), size); }
    bool Flag(int flag) { return (world.ram[(Symbol("g_Flags") + static_cast<uint32_t>(flag >> 3)) & 0xFFFF] >> (flag & 7)) & 1; }
};

void Frames()
{
    Rig rig(MakeSet({
        "  - wait: 3\n",
        "  - dialogue: 0x01B\n",
        "  - dialogue: {id: 0x0FD, hold: 5}\n",
        "  - sound: 0x55\n  - wait: 2\n  - set_flag: 0x010\n",
        "  - set_flag: 0x011\n",
    }));
    CHECK_EQ(rig.Run(0), 3);
    CHECK_EQ(rig.Run(1), 2); // The flush, then the box's one frame
    rig.box.frames = 4;
    CHECK_EQ(rig.Run(1), 5);
    CHECK_EQ(rig.Run(2), 1 + 4 + 5);
    rig.box.frames = 1;
    // An event's frames are waited; the flag after the wait is set in the Step after the last frame
    rig.world.on_event = [](std::string_view, const cutscene::Value&) { return cutscene::EventResult{3, 0}; };
    int flag_at = -1;
    const int frames = rig.Run(3, 100, [&](int frame) { if (flag_at < 0 && rig.Flag(0x10)) flag_at = frame; });
    CHECK_EQ(frames, 5);
    CHECK_EQ(flag_at, -1); // Set only in the final Step (DONE), after frame 5
    CHECK(rig.Flag(0x10));
    CHECK_EQ(rig.world.events.size(), std::size_t(1));
    CHECK(rig.world.events.size() == 1 && rig.world.events[0].name == "sound");
    // No frame at all: DONE from the first Step
    CHECK_EQ(rig.Run(4), 0);
    CHECK(rig.Flag(0x11));
}

void Loops()
{
    Rig rig(MakeSet({
        "  - repeat:\n      count: 3\n      do:\n        - add: {player: {z: 2}}\n",
        "  - repeat:\n      until: {flags: {set: [0x020]}}\n      do:\n        - add: {player: {z: 1}}\n        - set_flag: 0x020\n",
        "  - for_each_entity:\n      from: 1\n      count: 5\n      do:\n        - set: {each: {speed: 0x07}}\n",
        "  - repeat:\n      until: {player: {z: 0x0004}}\n      do:\n        - wait: 1\n        - add: {player: {z: 1}}\n",
    }));
    CHECK_EQ(rig.Run(0), 0);
    CHECK_EQ(rig.Player("Z", 2), 6u);
    // until: the body runs before the test, though the flag is set from the start
    rig.world.Write(Symbol("Player_X") + Symbol("Z"), 2, 0);
    CHECK_EQ(rig.Run(1), 0);
    CHECK_EQ(rig.Player("Z", 2), 1u);
    CHECK_EQ(rig.Run(1), 0);
    CHECK_EQ(rig.Player("Z", 2), 2u);
    // Slots 1, 2 and 3; slot 4 ends the list
    rig.world.Write(Symbol("Sprite1_X") + 4 * 0x80, 1, 0x80);
    CHECK_EQ(rig.Run(2), 0);
    CHECK_EQ(rig.Slot(0, "Speed", 1), 0u);
    CHECK_EQ(rig.Slot(1, "Speed", 1), 7u);
    CHECK_EQ(rig.Slot(3, "Speed", 1), 7u);
    CHECK_EQ(rig.Slot(4, "Speed", 1), 0u);
    CHECK_EQ(rig.Slot(5, "Speed", 1), 0u);
    rig.world.Write(Symbol("Player_X") + Symbol("Z"), 2, 0);
    CHECK_EQ(rig.Run(3), 4);
}

void Registers()
{
    Rig rig(MakeSet({
        "  - let: {d0: -1}\n  - let: {d1: -1}\n  - let: {d2: -1}\n  - let: {d1: 0x12}\n  - let: {d2: 0x1234}\n"
        "  - let: {d3: 5}\n  - let: {d3: {local: d3, times: 0x000A}}\n  - let: {d4: 0x00F0}\n  - let: {d4: {local: d4, or: 0x0F}}\n"
        "  - let: {d5: 0x00FF}\n  - let: {d5: {local: d5, and: 0x0F}}\n  - let: {d6: {from: {player: health}}}\n"
        "  - let: {saved_d0: {local: d6}}\n  - let: {d7: {local: saved_d0}}\n  - let: {d7: {local: d7, add: 1}}\n"
        "  - let: {d0: 0x80}\n  - let: {d0: {local: d0, extend: w}}\n  - set: {player: {health: {local: d7}}}\n"
        "  - let: {d1: {from: {flag_number: {low: 0x100, bits: 16}}}}\n",
    }));
    rig.world.Write(Symbol("Player_X") + Symbol("CurrentHealth"), 2, 0x0123);
    rig.world.Write(Symbol("g_Flags") + 0x20, 2, 0xBEEF);
    CHECK_EQ(rig.Run(0), 0);
    CHECK_EQ(rig.runner.Register("d0"), 0xFFFFFF80u);
    CHECK_EQ(rig.runner.Register("d1"), 0xFFFFBEEFu);
    CHECK_EQ(rig.runner.Register("d2"), 0xFFFF1234u);
    CHECK_EQ(rig.runner.Register("d3"), 50u);
    CHECK_EQ(rig.runner.Register("d4"), 0x00FFu);
    CHECK_EQ(rig.runner.Register("d5"), 0x000Fu);
    CHECK_EQ(rig.runner.Register("d6"), 0x0123u);
    CHECK_EQ(rig.runner.Register("saved_d0"), 0x0123u);
    CHECK_EQ(rig.runner.Register("d7"), 0x0124u);
    CHECK_EQ(rig.Player("CurrentHealth", 2), 0x0124u);
    // d0 as the dispatch leaves it: the index times 4 (lsl.w #2,d0)
    Rig entry(MakeSet({"  - wait: 1\n", "  - wait: 1\n", "  - wait: 1\n", "  - let: {d1: {local: d0}}\n"}));
    CHECK_EQ(entry.Run(3), 0);
    CHECK_EQ(entry.runner.Register("d1"), 12u);
}

void Fields()
{
    Rig rig(MakeSet({
        "  - set: {player: {facing: SW, talkable: true, frame_dirty: true}}\n  - set: {self: {anim: 0x0012, frame: 0x0003}}\n"
        "  - set: {entity: {slot: 2, hostile: true, init_hostile: true}}\n  - set: {player: {cell: [0x12, 0x34]}}\n"
        "  - add: {self: {z: -3}}\n  - set: {status: {noheal: true}}\n  - set: {locks: {no_menu: true}}\n"
        "  - set: {flag_number: {low: 0x108, bits: 16, value: 0x1234}}\n  - add: {flag_number: {low: 0x100, bits: 8, value: 2}}\n"
        "  - set: {player: {hurt_timer: 0x1E}}\n  - set: {player: {damage: true, previous_damage: false, jump: true}}\n"
        "  - set: {self: {facing: {keep_size: true}}}\n  - set: {player: {rotation: {or: 0x01}}}\n  - set: {music: 0x1A}\n"
        "  - set: {room: Room097, original_room: Room098}\n  - set: {ram: {friday_animation1: 0x21}}\n"
        "  - friday: {current: FLY_DOWN, next: PERCH}\n",
    }));
    rig.world.Write(Symbol("Player_X") + Symbol("RotationAndSize"), 1, 0x47);
    rig.world.Write(rig.world.self + Symbol("RotationAndSize"), 1, 0xC5);
    rig.world.Write(rig.world.self + Symbol("Z"), 2, 0x0010);
    rig.world.Write(Symbol("Player_X") + Symbol("PrevAction"), 1, 0xFF);
    rig.world.Write(Symbol("g_Flags") + 0x20, 1, 0xFF);
    CHECK_EQ(rig.Run(0), 0);
    CHECK_EQ(rig.Player("RotationAndSize", 1), 0x87u); // SW over the size bits ($07), then or 1
    CHECK_EQ(rig.Player("InteractFlags", 1), 0x10u);
    CHECK_EQ(rig.Player("AnimCtrl", 1), 0x80u);
    CHECK_EQ(rig.world.Read(rig.world.self + Symbol("AnimationIndex"), 2), 0x12u);
    CHECK_EQ(rig.world.Read(rig.world.self + Symbol("AnimationFrame"), 2), 0x03u);
    CHECK_EQ(rig.world.Read(rig.world.self + Symbol("RotationAndSize"), 1), 0x05u);
    CHECK_EQ(rig.world.Read(rig.world.self + Symbol("Z"), 2), 0x000Du);
    CHECK_EQ(rig.Slot(2, "InteractFlags", 1), 0x80u);
    CHECK_EQ(rig.Slot(2, "InitInteractFlags", 1), 0x80u);
    CHECK_EQ(rig.Player("X", 2), 0x1234u);
    CHECK_EQ(rig.Var("g_PlayerStatus", 1), 0x10u);
    CHECK_EQ(rig.Var("g_LockPlayerActions", 1), 0x04u);
    CHECK_EQ(rig.world.Read(Symbol("g_Flags") + 0x21, 2), 0x1234u);
    CHECK_EQ(rig.world.Read(Symbol("g_Flags") + 0x20, 1), 0x01u);
    CHECK_EQ(rig.Var("g_PlayerHurtTimer", 1), 0x1Eu);
    CHECK_EQ(rig.Player("QueuedAction", 1), 0x20u); // ACTBH_DAMAGE: bit 5 of the high byte
    CHECK_EQ(rig.Player("PrevAction", 1), 0xDFu);
    CHECK_EQ(rig.Player("Action1", 1), 0x20u);      // ACTB_JUMP: bit 5 of the low byte
    CHECK_EQ(rig.Var("g_BGM", 1), 0x1Au);
    CHECK_EQ(rig.Var("g_CurrentRoom", 2), 97u);
    CHECK_EQ(rig.Var("g_OriginalRoom", 2), 98u);
    CHECK_EQ(rig.Var("g_FridayAnimation1", 1), Symbol("FRIDAY_FLY_DOWN"));
    CHECK_EQ(rig.Var("g_FridayAnimation2", 1), Symbol("FRIDAY_PERCH"));
}

void Tests()
{
    Rig rig(MakeSet({
        "  - let: {d0: 0x05}\n"
        "  - if: {local: d0, eq: 0x05}\n    then:\n      - set_flag: 0x001\n"
        "  - if: {local: d0, min: 0x06}\n    then:\n      - set_flag: 0x002\n"
        "  - if: {player: {x: {one_of: [0x10, 0x20]}}}\n    then:\n      - set_flag: 0x003\n"
        "  - if: {player: {health: {min: 0x0100}}}\n    then:\n      - set_flag: 0x004\n    else:\n      - set_flag: 0x005\n"
        "  - if: {flags: {set: [0x001], clear: [0x002]}}\n    then:\n      - set_flag: 0x006\n"
        "  - if: {yes_no: false}\n    then:\n      - set_flag: 0x007\n"
        "  - if: {entity: {slot: 1, talkable: true}}\n    then:\n      - set_flag: 0x008\n",
    }));
    rig.world.Write(Symbol("Player_X"), 1, 0x20);
    rig.world.Write(Symbol("Player_X") + Symbol("CurrentHealth"), 2, 0x00FF);
    rig.world.Write(Symbol("Sprite1_X") + 0x80 + Symbol("InteractFlags"), 1, 0x10);
    CHECK_EQ(rig.Run(0), 0);
    CHECK(rig.Flag(1));
    CHECK(!rig.Flag(2));
    CHECK(rig.Flag(3));
    CHECK(!rig.Flag(4));
    CHECK(rig.Flag(5));
    CHECK(rig.Flag(6));
    CHECK(rig.Flag(7));
    CHECK(rig.Flag(8));
    // Strict comparisons against a value read: equal is neither above nor below
    Rig strict(MakeSet({
        "  - let: {d0: 0x05}\n"
        "  - if: {local: d0, above: {from: {player: x}}}\n    then:\n      - set_flag: 0x001\n"
        "  - if: {local: d0, below: {from: {player: x}}}\n    then:\n      - set_flag: 0x002\n"
        "  - if: {local: d0, above: {from: {player: z}}}\n    then:\n      - set_flag: 0x003\n"
        "  - if: {local: d0, below: {from: {player: y}}}\n    then:\n      - set_flag: 0x004\n",
    }));
    strict.world.Write(Symbol("Player_X"), 1, 5);
    strict.world.Write(Symbol("Player_X") + Symbol("Z"), 2, 4);
    strict.world.Write(Symbol("Player_X") + Symbol("Y"), 1, 6);
    CHECK_EQ(strict.Run(0), 0);
    CHECK(!strict.Flag(1));
    CHECK(!strict.Flag(2));
    CHECK(strict.Flag(3));
    CHECK(strict.Flag(4));
}

void Calls()
{
    const std::string helpers =
        "Helpers:\n"
        "  add_two:\n    File: DAH\n    After: Cutscene000\n    Do:\n      - add: {player: {z: 2}}\n      - return\n      - add: {player: {z: 100}}\n"
        "  wait_two:\n    File: DAH\n    After: add_two\n    Do:\n      - wait: 2\n";
    Rig rig(MakeSet({
        "  - call: {helper: add_two}\n  - call: {helper: add_two}\n  - goto: {helper: wait_two}\n  - set_flag: 0x009\n",
        "  - if: {flags: {set: [0x00A]}}\n    then:\n      - label: inside\n      - add: {player: {z: 1}}\n  - set_flag: 0x00B\n",
        "  - set_flag: 0x00C\n  - goto: {cutscene: Cutscene001, at: inside}\n  - set_flag: 0x00D\n",
        "  - call: Cutscene000\n  - set_flag: 0x00E\n",
    }, helpers));
    CHECK_EQ(rig.Run(0), 2);
    CHECK_EQ(rig.Player("Z", 2), 4u);
    CHECK(!rig.Flag(9)); // After the goto: never
    // Into the branch of an if whose test is false: the label's steps, then on after the if
    rig.world.Write(Symbol("Player_X") + Symbol("Z"), 2, 0);
    CHECK_EQ(rig.Run(2), 0);
    CHECK_EQ(rig.Player("Z", 2), 1u);
    CHECK(rig.Flag(0xB));
    CHECK(rig.Flag(0xC));
    CHECK(!rig.Flag(0xD));
    // A call of a whole cutscene returns to its caller
    CHECK_EQ(rig.Run(3), 2);
    CHECK(rig.Flag(0xE));
}

void Abandon()
{
    // CSA_0063's tail: abandon, then more steps (a wait and a flag) that still run
    Rig rig(MakeSet({
        "  - set_flag: 0x030\n  - abandon\n  - wait: 2\n  - set_flag: 0x031\n",
        "  - set_flag: 0x032\n",
    }));
    CHECK_EQ(rig.Run(0), 2);
    CHECK(rig.runner.Abandoned());
    CHECK(rig.Flag(0x30));
    CHECK(rig.Flag(0x31));
    CHECK_EQ(rig.Run(1), 0);
    CHECK(!rig.runner.Abandoned());
}

void WaitUntil()
{
    Rig rig(MakeSet({"  - wait_until: {friday: {current: PERCH}}\n  - set_flag: 0x040\n"}));
    // Already PERCH: the wait still takes its frame before it tests
    rig.world.Write(Symbol("g_FridayAnimation1"), 1, Symbol("FRIDAY_PERCH"));
    CHECK_EQ(rig.Run(0), 1);
    rig.world.Write(Symbol("g_FridayAnimation1"), 1, Symbol("FRIDAY_FLY_DOWN"));
    const int frames = rig.Run(0, 100, [&](int frame) {
        if (frame == 4) rig.world.Write(Symbol("g_FridayAnimation1"), 1, Symbol("FRIDAY_PERCH"));
    });
    CHECK_EQ(frames, 4);
    CHECK(rig.Flag(0x40));
}

void Dialogue()
{
    Rig rig(MakeSet({
        "  - dialogue: 0x01B\n  - if: {yes_no: true}\n    then:\n      - set_flag: 0x050\n    else:\n      - set_flag: 0x051\n",
        "  - dialogue: {id: 0x0FD, hold: 2}\n  - dialogue: 0x01C\n",
        "  - dialogue: 0x01B\n  - set_flag: 0x052\n",
        "  - dialogue: {id: 0x01B, hold: 3}\n  - set_flag: 0x053\n",
        "  - let: {d1: 0x00}\n  - dialogue: {id: 0x01B, hold: {local: d1}}\n  - set_flag: 0x054\n",
    }));
    // The request as the box gets it; the latch written from its Result: No (clr.b)
    rig.world.Write(Symbol("g_YesNoPromptResult"), 1, 0x77);
    CHECK_EQ(rig.Run(0), 2);
    CHECK_EQ(rig.Var("g_YesNoPromptResult", 1), 0u);
    CHECK(rig.Flag(0x51) && !rig.Flag(0x50));
    CHECK(rig.box.seen.size() == 1 && rig.box.seen[0].id == 0x1B && rig.box.seen[0].cutscene == 0 && !rig.box.seen[0].hold && !rig.box.seen[0].text);
    // Yes ($FF, st)
    rig.box.AnswerYes(true);
    CHECK_EQ(rig.Run(0), 2);
    CHECK_EQ(rig.Var("g_YesNoPromptResult", 1), 0xFFu);
    CHECK(rig.Flag(0x50));
    // No latch in the Result: left as it is (a scripted dialogue writes the RAM itself)
    rig.box.latch.reset();
    rig.world.Write(Symbol("g_YesNoPromptResult"), 1, 0x77);
    CHECK_EQ(rig.Run(0), 2);
    CHECK_EQ(rig.Var("g_YesNoPromptResult", 1), 0x77u);
    rig.box.AnswerYes(false);
    // Timed: (the flush, the box, the hold), then the next one
    rig.box.seen.clear();
    CHECK_EQ(rig.Run(1), (1 + 1 + 2) + (1 + 1));
    CHECK(rig.box.seen.size() == 2 && rig.box.seen[0].hold == 2u && rig.box.seen[0].id == 0xFD && rig.box.seen[0].cutscene == 1 && !rig.box.seen[1].hold);
    // A dialogue over in the Step after the flush (K = 0) goes on in that Step: the flag is set
    // in the Step that ends the cutscene, one frame in
    rig.box.frames = 0;
    int flag_at = -1;
    CHECK_EQ(rig.Run(2, 100, [&](int frame) { if (flag_at < 0 && rig.Flag(0x52)) flag_at = frame; }), 1);
    CHECK(rig.Flag(0x52) && flag_at == -1);
    // K frames: 1 + K, the steps after it in the Step that finds it over
    for (const int k : {1, 2, 5})
    {
        rig.box.frames = k;
        CHECK_EQ(rig.Run(2), 1 + k);
        CHECK_EQ(rig.box.ticks, k + 1);
    }
    // A hold totals 1 + K + hold, its first frame the Step that finds the box over
    for (const int k : {0, 1, 3})
    {
        rig.box.frames = k;
        flag_at = -1;
        rig.world.ram[(Symbol("g_Flags") + (0x53 >> 3)) & 0xFFFF] &= static_cast<uint8_t>(~(1u << (0x53 & 7)));
        CHECK_EQ(rig.Run(3, 100, [&](int frame) { if (flag_at < 0 && rig.Flag(0x53)) flag_at = frame; }), 1 + k + 3);
        CHECK(rig.Flag(0x53) && flag_at == -1);
    }
    rig.box.frames = 1;
    // A hold of 0 (Sleep's d1 + 1 can't be): the vocabulary refuses it, and one computed faults
    CHECK(cutscene::CheckVocabulary(Cs::FromYaml("Index: 0\nDo:\n  - dialogue: {id: 0x01B, hold: 0}\n", Cs::FileName(0)).body)
              .find("hold 0 isn't Sleep's d1 + 1") != std::string::npos);
    CHECK(cutscene::CheckVocabulary(Cs::FromYaml("Index: 0\nDo:\n  - dialogue: {id: 0x01B, hold: 1}\n", Cs::FileName(0)).body).empty());
    CHECK_EQ(rig.Run(4), -1);
    CHECK(!rig.Flag(0x54) && rig.runner.Error().find("hold 0") != std::string::npos);
    // The Result's error faults the cutscene at the dialogue's end: nothing after it runs, no latch
    rig.box.error = "dialogue $01B stopped: test";
    rig.world.Write(Symbol("g_YesNoPromptResult"), 1, 0x77);
    CHECK_EQ(rig.Run(0), -1);
    CHECK(rig.runner.Error().find("dialogue $01B stopped: test") != std::string::npos);
    CHECK_EQ(rig.Var("g_YesNoPromptResult", 1), 0x77u);
    rig.box.error.clear();
}

// The cutscene dialogue's capability check, folded into the runner's (the seam's Missing): an
// integer id asked as itself (bare, or a timed one's), a computed one ({local}) as none, through
// calls into helpers; a refused dialogue refuses the cutscene before anything of it runs
void DialogueMissing()
{
    const std::string helpers = "Helpers:\n  ask:\n    File: DAH\n    After: Cutscene000\n    Do:\n      - dialogue: 0x01D\n";
    Rig rig(MakeSet({
        "  - set_flag: 0x058\n  - dialogue: 0x01B\n",
        "  - set_flag: 0x059\n  - let: {d0: 0x0001}\n  - dialogue: {local: d0}\n",
        "  - set_flag: 0x05A\n  - dialogue: {id: 0x01C, hold: 2}\n",
        "  - set_flag: 0x05B\n  - call: {helper: ask}\n",
    }, helpers));
    CHECK(rig.runner.Missing(0).empty() && rig.runner.Missing(1).empty() && rig.runner.Missing(2).empty() && rig.runner.Missing(3).empty());
    CHECK(rig.box.asked.size() == 4 && rig.box.asked[0] == std::optional<uint16_t>(0x1B) && !rig.box.asked[1] &&
          rig.box.asked[2] == std::optional<uint16_t>(0x1C) && rig.box.asked[3] == std::optional<uint16_t>(0x1D));
    rig.box.missing = [](std::optional<uint16_t> id) { return id && *id == 0x1B ? std::string("needs end_game") : std::string(); };
    CHECK_EQ(rig.Run(0), -2);
    CHECK_MSG(rig.runner.MissingName() == "cutscene dialogue $01B (needs end_game)", rig.runner.MissingName());
    CHECK(!rig.Flag(0x58) && rig.box.seen.empty());
    CHECK_EQ(rig.Run(2), 1 + 1 + 2);
    rig.box.missing = [](std::optional<uint16_t> id) { return id ? std::string() : std::string("entry $005 needs fade"); };
    CHECK_EQ(rig.Run(1), -2);
    CHECK(rig.runner.MissingName() == "cutscene dialogue {local} (entry $005 needs fade)" && !rig.Flag(0x59));
    rig.box.missing = [](std::optional<uint16_t> id) { return id && *id == 0x1D ? std::string("no dialogue scripts") : std::string(); };
    CHECK_EQ(rig.Run(3), -2);
    CHECK(rig.runner.MissingName() == "cutscene dialogue $01D (no dialogue scripts)" && !rig.Flag(0x5B));
    rig.box.missing = {};
    CHECK_EQ(rig.Run(3), 2);
    CHECK(rig.Flag(0x5B));
}

void Capabilities()
{
    const std::string helpers = "Helpers:\n  fade_out:\n    File: DAH\n    After: Cutscene000\n    Do:\n      - fade: {out: dark}\n";
    Rig rig(MakeSet({
        "  - set_flag: 0x060\n  - call: {helper: fade_out}\n",
        "  - set_flag: 0x061\n  - shop_event: welcome\n",
        "  - set_flag: 0x062\n  - wait_until: {friday: {current: PERCH}}\n",
    }, helpers));
    rig.world.unsupported = {"fade", "shop_event", "friday_wait"};
    CHECK(rig.runner.Start(0) == Status::UNSUPPORTED);
    CHECK(rig.runner.MissingName() == "fade");
    CHECK(rig.runner.Step() == Status::DONE);
    CHECK(!rig.Flag(0x60));
    CHECK_EQ(rig.Run(1), -2);
    CHECK(!rig.Flag(0x61));
    CHECK_EQ(rig.Run(2), -2);
    CHECK(!rig.Flag(0x62));
    rig.world.unsupported.clear();
    CHECK_EQ(rig.Run(0), 0);
    CHECK(rig.Flag(0x60));
}
} // namespace

// (API 12) A Lua: body's segments, scripted (the host's part is lua_host_test's): what each Resume
// gives, the answers it got, the bodies opened and closed
struct ScriptedLua : cutscene::LuaBodies
{
    std::vector<std::vector<Segment>> scripts; // By cutscene: its segments in order
    std::map<int, std::pair<int, std::size_t>> open; // Body: its cutscene, its next segment
    std::vector<std::optional<bool>> answers;
    int next = 1;
    int closed = 0;
    std::optional<uint64_t> cap = 100;
    int Open(int cutscene, std::string& why) override
    {
        if (cutscene >= static_cast<int>(scripts.size()))
        {
            why = "no script";
            return 0;
        }
        open[next] = {cutscene, 0};
        return next++;
    }
    Segment Resume(int body, std::optional<bool> answer) override
    {
        answers.push_back(answer);
        auto& [cutscene, at] = open.at(body);
        const auto& list = scripts[static_cast<std::size_t>(cutscene)];
        return at < list.size() ? list[at++] : Segment{};
    }
    void Close(int body) override
    {
        closed += open.erase(body) ? 1 : 0;
    }
    std::optional<uint64_t> FrameCap() const override { return cap; }
};

cutscene::LuaBodies::Segment Seg(cutscene::LuaBodies::Segment::Kind kind, int64_t value = 0, bool flag = false)
{
    cutscene::LuaBodies::Segment s;
    s.kind = kind;
    s.value = value;
    s.flag = flag;
    return s;
}

void LuaBodies()
{
    using K = cutscene::LuaBodies::Segment::Kind;
    Cs::CutsceneSet set = MakeSet({"  - set_flag: 0x050\n", "  - wait: 1\n", "  - wait: 1\n", "  - wait: 1\n", "  - call: Cutscene002\n  - set_flag: 0x052\n"});
    set.cutscenes[1].lua = "cutscene.wait(1)";
    set.cutscenes[2].lua = "cutscene.wait(1)";
    set.cutscenes[3].lua = "cutscene.wait(1)";
    Rig rig(set);
    // Without a host a Lua: cutscene is refused (nothing run)
    CHECK_EQ(rig.Run(1), -2);
    CHECK(rig.runner.MissingName() == "Lua cutscenes (no Lua host)");
    ScriptedLua lua;
    rig.runner.SetLua(&lua);
    CHECK(rig.runner.Missing(1).empty() && rig.runner.Missing(4).empty());
    // Waits across frames; a dialogue's Yes/No its next resume's answer; a run of steps inline;
    // its end closes the body
    lua.scripts = {{},
                   {Seg(K::WAIT, 3), Seg(K::DIALOGUE, 0x1B), Seg(K::RUN, 0), Seg(K::END)},
                   {Seg(K::WAIT, 1), Seg(K::END, 0, true)},
                   {Seg(K::WAIT, 60), Seg(K::WAIT, 41)}};
    rig.box.AnswerYes(true);
    CHECK_EQ(rig.Run(1), 3 + 2);
    CHECK(rig.Flag(0x50));
    CHECK(lua.answers.size() == 4 && !lua.answers[0] && !lua.answers[1] && lua.answers[2] == std::optional<bool>(true) && !lua.answers[3]);
    CHECK(lua.closed == 1 && lua.open.empty() && !rig.runner.Abandoned());
    rig.box.AnswerYes(false);
    // cutscene.abandon(): the cutscene ends abandoned, the steps that called it don't go on
    CHECK_EQ(rig.Run(4), 1);
    CHECK(rig.runner.Abandoned() && !rig.Flag(0x52) && lua.open.empty());
    // The frame cap: waiting past it in all faults (a Lua fault), the body closed
    CHECK_EQ(rig.Run(3), -1);
    CHECK(rig.runner.LuaFault() && rig.runner.Error().find("limits.cutscene_frames (100 frames)") != std::string::npos);
    CHECK(lua.open.empty());
    lua.cap = std::nullopt;
    CHECK_EQ(rig.Run(3), 101);
    CHECK(!rig.runner.LuaFault());
    // A segment's fault: a Lua fault, the error its message
    cutscene::LuaBodies::Segment fault = Seg(K::FAULT);
    fault.text = "Cutscene003.yaml (Lua) line 1: broken";
    lua.scripts[3] = {Seg(K::WAIT, 2), fault};
    CHECK_EQ(rig.Run(3), -1);
    CHECK(rig.runner.LuaFault() && rig.runner.Error().find("Lua: Cutscene003.yaml (Lua) line 1: broken") != std::string::npos);
    // A step's error isn't a Lua fault
    lua.scripts[3] = {Seg(K::FADE)};
    rig.world.unsupported = {"fade"};
    CHECK_EQ(rig.Run(3), -1);
    CHECK(!rig.runner.LuaFault() && !rig.runner.Error().empty());
    rig.world.unsupported.clear();
    // A dialogue over with no frame (K = 0): the body resumes, with its answer, in the Step after
    // the flush; then a say (its text the request's) and the same
    lua.scripts[3] = {Seg(K::DIALOGUE, 0x1B), Seg(K::END)};
    rig.box.frames = 0;
    rig.box.AnswerYes(true);
    lua.answers.clear();
    CHECK_EQ(rig.Run(3), 1);
    CHECK(lua.answers.size() == 2 && !lua.answers[0] && lua.answers[1] == std::optional<bool>(true));
    cutscene::LuaBodies::Segment say = Seg(K::SAY);
    say.text = "Hello{NEWLINE}there";
    cutscene::LuaBodies::Segment kept = Seg(K::SAY, 0, true);
    kept.text = "Again";
    lua.scripts[3] = {Seg(K::WAIT, 2), say, Seg(K::WAIT, 1), kept, Seg(K::END)};
    rig.box.frames = 3;
    rig.box.seen.clear();
    lua.answers.clear();
    CHECK_EQ(rig.Run(3), 2 + (1 + 3) + 1 + (1 + 3));
    CHECK(rig.box.seen.size() == 2 && rig.box.seen[0].text == std::optional<std::string>("Hello{NEWLINE}there") && rig.box.seen[0].cutscene == 3);
    // (API 15) A say answers nothing (its resume gets no value), and its {keep = true} is the request's
    CHECK(!rig.box.seen[0].keep && rig.box.seen[1].keep && rig.box.seen[1].text == std::optional<std::string>("Again"));
    CHECK(lua.answers.size() == 5 && !lua.answers[2] && !lua.answers[4]);
    rig.box.AnswerYes(false);
    rig.box.frames = 1;
}

int main()
{
    Frames();
    Loops();
    Registers();
    Fields();
    Tests();
    Calls();
    Abandon();
    WaitUntil();
    Dialogue();
    DialogueMissing();
    Capabilities();
    LuaBodies();
    std::printf("cutscene_runner_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
