// cutscene_session_test: cutscenes as RoomSession runs them (RoomCutscenes.cpp: the entities'
// StartLoCutscene through EntityBehaviours::StartCutscene, Pause::CUTSCENE's frozen frames, the
// cutscene world's primitives), on a hand-made room, hand-made scripts and hand-made cutscenes.
// Needs no ROM or archive.
// - the frozen frame: from the frame the record runs, the cutscene's frames hold the game (the
//   pad unread, the player still, the entities after it not run); on the frame after its last the
//   caller's record is done and its next command runs that tick (a WaitForFlagSet of the flag the
//   cutscene set passes at once), then the entities after it;
// - the capability check: a cutscene needing what the world doesn't keep (a sprite_graphic
//   write) runs nothing; its caller stops on the record (Stop::UNSUPPORTED), logged;
// - hand-over (CSA's handover: the target's script pointer the caller's record + at): a target
//   that had stopped runs its new record (its stop cleared);
// - the cutscene dialogue (the archive's cutscene_dialogue.yaml entries, here a hand-made table,
//   run by the talks' script world in the script textbox, here a stub with the dialogue oracle's
//   frames): the prompt answered by the pad (A Yes, B No) and the cutscene's `if: yes_no` after it;
//   a latch computed with no prompt (its PlaySound among the tick's action sounds); `set: {number}`
//   on the printer at once (read back by an `if:`), printed by the next dialogue; two dialogues in
//   one box (the second appends, the stale speaker kept); `textbox: clear/open/display` frames on
//   the box; no close at the cutscene's end; the frames 1 + the box's; the box held (running) from
//   the cutscene's start to its end on every way out (an end, an abandon, a fault, a room entered
//   from outside the game, which aborts the box); refused with no dialogue scripts or no textbox,
//   and for an entry the session can't run (asked afresh after new data); a talk-queued cutscene's strings in the talk's frame;
//   (API 15) the dialogue hook's kind 4, cutscene.dialogue past the table, cutscene.say's keep;
// - the fades: to white 35 frames (7 levels of 5), the session's darkness -7 after, back in 35;
// - a room load inside a cutscene (set: {room}, load_room without a warp lookup): the room
//   changes, the cutscene is abandoned (GL:38: the caller's script not resumed), the session runs on;
// - the writable hitbox and centre words: a cutscene's write of the caller's CentreX and
//   HitBoxXStart reaches its body;
// - the frozen frames show the sprite list of the frame before the cutscene until its redraw;
// - a script that loops back to a cutscene that takes no frame (the game hangs in that frame)
//   stands still as any loop in a tick does (LOOP_VISITS), logged; one that loops back to a
//   cutscene that takes frames plays it again and again, frame after frame;
// - a talk's (and cutscene.start's) cutscene action: refused for a `self` key or value, the
//   caller's rotation, a handover, a room load; from a sign, an abandon;
// - the world's fields and values: another entity's behaviour_word (BehavParam, BehavCmd) its
//   script's; an X with bit 7 set ends the sprite list there (logged); g_OriginalRoom read as the
//   state's; restore_bgm waits for the driver (WaitUntilZ80Ready) before it goes on;
// - the sprite list ended by a cutscene (Cutscene234's CSA_00EA, move.w #$FFFF,(Sprite2_X): Room
//   488's rafts, Duke Chair and soldiers out of the room with slot 1): RoomSession::EndSpriteList,
//   the body not parked, its cell and centre kept, its X and Y read $FF; its caller behind the end
//   goes on to its next command in the same tick (ProcessNextCmdImmediately), and from the next
//   tick nothing from the end on runs or is drawn; an X of $7F or less reopens the list; a Y
//   other than $FF over the end isn't kept (logged);
// - the script textbox's driving (an EB_PrintText run, over a stub textbox): held from the run's
//   first frame (running(true)), let go at its end (running(false)), each once, its string recorded
//   as a PRINT_TEXT request (not a cutscene's); a run cut off by a
//   room entered from outside the game (Enter) lets go too, and aborts the box (nothing left to
//   print in the next room).
// Exits 1 if a check fails.
#include "../collision/Check.h"
#include "../collision/PlaybackFixture.h"
#include "../actions/HeadlessText.h"

#include "RoomSession.h"
#include "dialogue/ScriptRunner.h"
#include "dialogue/TextPrinter.h"
#include "script/ScriptLibrary.h"
#include "state/GameState.h"

#include <landstalker/cutscenes/Cutscenes.h>
#include <landstalker/dialogue/Dialogue.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
namespace Cs = Landstalker::Cutscenes;
using Stop = BehaviourState::Stop;

constexpr uint16_t TYPE = 1;
constexpr uint8_t SPRITE = 1;
constexpr uint16_t ROOM = 1;
constexpr uint16_t OTHER_ROOM = 2;
constexpr uint16_t LIFE_STOCK = 62;

enum Cmd : uint8_t
{
    PAUSE = 0x00,
    SET_FLAG = 0x41,
    WAIT_SET = 0x42,
    CUTSCENE = 0x4E,
    GOTO = 0x12,
    PRINT = 0x59,
};
// The cutscenes (their index the StartLoCutscene's param)
enum Index : uint8_t
{
    WAIT_THEN_FLAG, // wait: 3, set_flag 8
    NEEDS_GRAPHIC,  // set: {self: {sprite_graphic: 1}}, set_flag 12
    HAND_OVER,      // handover: {to: 0, at: 2}
    ASK,            // dialogue $01B, if yes_no: set_flag 14
    WHITE,          // fade: {out: white}, fade: {in: white}
    LOAD,           // set: {room: 2}, load_room: {display: plain, lookup_warp: false}, abandon
    WRITE_BOX,      // set: {self: {centre_x: 0x0123, hit_box_x_start: 0x0117}}
    MOVE,           // set: {self: {centre_x: 0x0150}}, wait: 1, redraw, wait: 1
    LUA_WAIT,       // Lua: set_flag 20, cutscene.start(QUEUED), wait(2), set_flag 21
    LUA_FAULT,      // Lua: set_flag 22, wait(1), set_flag 23, error
    QUEUED,         // Lua: set_flag 0x1A, cutscene.start(QUEUED2), wait(2), set_flag 0x1B
    QUEUED2,        // set_flag: 0x01C
    TALK_SELF_KEY,  // set: {self: {centre_x: 0x0155}}, set_flag: 0x01D
    TALK_ROTATE,    // rotate: {facing: NE} (the caller's)
    TALK_ABANDON,   // set_flag: 0x01E, abandon
    LUA_STARTER,    // Lua: cutscene.start(TALK_SELF_KEY), cutscene.start(TALK_ABANDON)
    FIELDS,         // sub_x 5, sub_y 6, x $11, y $0F; if the subs kept: set_flag 0x021;
                    // set: {entity: {slot: 1, behaviour_word: 0x0302}}, set: {entity: {slot: 1, x: 0x85}},
                    // if original_room 5: set_flag 0x01F; wait: 1
    RESTORE,        // sound: 0x06, restore_bgm, set_flag: 0x020
    RAM_UNKEPT,     // set: {ram: {gold: 0x01}} (g_Gold: the game's RAM, not a value the session keeps)
    TEXTS,          // set: {number: 0x1234}, if it reads back set_flag 0x026, dialogue $01C twice, textbox: clear,
                    // open, display, set_flag 0x022
    COMPUTED,       // dialogue $01E (Answer: yes, no prompt), if yes_no: set_flag 0x023
    LEFT_UP,        // dialogue $01C (the box left up), set_flag 0x025
    ABANDONER,      // dialogue $01C, abandon
    FAULTER,        // let d0 $40, dialogue {local: d0} (past the table: a fault at run time)
    REFUSED,        // dialogue $01F (needs the island map)
    LUA_TALK,       // Lua: say('Hi', {keep = true}), if dialogue(0x1E): set_flag 0x024; wait(1); dialogue(32)
    END_LIST,       // set: {entity: {slot: 1, cell: [0xFF, 0xFF]}} (Cutscene234's CSA_00EA); if slot 1's x and
                    // y read 0xFF: set_flag 0x030; if its centre is kept (0x0108, 0x00E8): set_flag 0x031
    REOPEN,         // set: {entity: {slot: 1, cell: [0xFF, 0xFF]}}, set: {entity: {slot: 1, x: 0x12}}
    END_Y,          // set: {entity: {slot: 1, x: 0x90}}, set: {entity: {slot: 1, y: 0x10}}; if slot 1's y
                    // reads 0xFF: set_flag 0x034
    INDEX_COUNT,
};
enum Script : uint16_t
{
    HALT,      // Pause 0
    WAITER,    // StartLoCutscene WAIT_THEN_FLAG, WaitForFlagSet 1.0 (8), SetFlag 1.1 (9), Pause 0
    AFTER,     // Pause 2, SetFlag 1.2 (10), Pause 0
    GRAPHIC,   // StartLoCutscene NEEDS_GRAPHIC, SetFlag 1.3 (11), Pause 0
    HANDER,    // Pause 1, StartLoCutscene HAND_OVER, SetFlag 1.5 (13), Pause 0
    ASKER,     // StartLoCutscene ASK, Pause 0
    WHITENER,  // StartLoCutscene WHITE, Pause 0
    LOADER,    // StartLoCutscene LOAD, SetFlag 1.7 (15), Pause 0
    WRITER,    // StartLoCutscene WRITE_BOX, Pause 0
    MOVER,     // StartLoCutscene MOVE, Pause 0
    LUA_CALLER,  // StartLoCutscene LUA_WAIT, SetFlag 3.0 (24), Pause 0
    LUA_FAULTER, // StartLoCutscene LUA_FAULT, SetFlag 3.1 (25), Pause 0
    LOOPER,      // StartLoCutscene QUEUED2, GoToInstruction -2 (back to it)
    FRAME_LOOPER, // StartLoCutscene WAIT_THEN_FLAG, GoToInstruction -2
    LUA_START_CALLER, // StartLoCutscene LUA_STARTER, Pause 0
    FIELDER,     // StartLoCutscene FIELDS, Pause 0
    RESTORER,    // StartLoCutscene RESTORE, Pause 0
    PRINTER,     // PrintText $0005, SetFlag 3.2 (26), Pause 0
    TEXTER,      // StartLoCutscene TEXTS, Pause 0
    COMPUTER,    // StartLoCutscene COMPUTED, Pause 0
    LEFTER,      // StartLoCutscene LEFT_UP, Pause 0
    ABANDON_CALLER, // StartLoCutscene ABANDONER, SetFlag 3.3 (27), Pause 0
    FAULT_CALLER,   // StartLoCutscene FAULTER, SetFlag 3.4 (28), Pause 0
    REFUSED_CALLER, // StartLoCutscene REFUSED, Pause 0
    LUA_TALKER,     // StartLoCutscene LUA_TALK, Pause 0
    ENDER,          // StartLoCutscene END_LIST, SetFlag 6.2 (0x032), Pause 0
    REOPENER,       // StartLoCutscene REOPEN, Pause 0
    END_Y_CALLER,   // StartLoCutscene END_Y, Pause 0
    SCRIPT_COUNT,
};
std::shared_ptr<BehaviourData> MakeBehaviours()
{
    BehaviourProgram::Commands c;
    c[PAUSE] = BehaviourProgram::Command{"Pause", 2, 0};
    c[SET_FLAG] = BehaviourProgram::Command{"SetFlag", 3, 0};
    c[WAIT_SET] = BehaviourProgram::Command{"WaitForFlagSet", 3, 0};
    c[CUTSCENE] = BehaviourProgram::Command{"StartLoCutscene", 2, 0};
    c[GOTO] = BehaviourProgram::Command{"GoToInstruction", 2, 0};
    c[PRINT] = BehaviourProgram::Command{"PrintText", 3, 0};
    std::vector<std::vector<uint8_t>> s(SCRIPT_COUNT);
    s[HALT] = {PAUSE, 0};
    s[WAITER] = {CUTSCENE, WAIT_THEN_FLAG, WAIT_SET, 1, 0, SET_FLAG, 1, 1, PAUSE, 0};
    s[AFTER] = {PAUSE, 2, SET_FLAG, 1, 2, PAUSE, 0};
    s[GRAPHIC] = {CUTSCENE, NEEDS_GRAPHIC, SET_FLAG, 1, 3, PAUSE, 0};
    s[HANDER] = {PAUSE, 1, CUTSCENE, HAND_OVER, SET_FLAG, 1, 5, PAUSE, 0};
    s[ASKER] = {CUTSCENE, ASK, PAUSE, 0};
    s[WHITENER] = {CUTSCENE, WHITE, PAUSE, 0};
    s[LOADER] = {CUTSCENE, LOAD, SET_FLAG, 1, 7, PAUSE, 0};
    s[WRITER] = {CUTSCENE, WRITE_BOX, PAUSE, 0};
    s[MOVER] = {CUTSCENE, MOVE, PAUSE, 0};
    s[LUA_CALLER] = {CUTSCENE, LUA_WAIT, SET_FLAG, 3, 0, PAUSE, 0};
    s[LUA_FAULTER] = {CUTSCENE, LUA_FAULT, SET_FLAG, 3, 1, PAUSE, 0};
    s[LOOPER] = {CUTSCENE, QUEUED2, GOTO, 0xFE};
    s[FRAME_LOOPER] = {CUTSCENE, WAIT_THEN_FLAG, GOTO, 0xFE};
    s[LUA_START_CALLER] = {CUTSCENE, LUA_STARTER, PAUSE, 0};
    s[FIELDER] = {CUTSCENE, FIELDS, PAUSE, 0};
    s[RESTORER] = {CUTSCENE, RESTORE, PAUSE, 0};
    s[PRINTER] = {PRINT, 0x00, 0x05, SET_FLAG, 3, 2, PAUSE, 0};
    s[TEXTER] = {CUTSCENE, TEXTS, PAUSE, 0};
    s[COMPUTER] = {CUTSCENE, COMPUTED, PAUSE, 0};
    s[LEFTER] = {CUTSCENE, LEFT_UP, PAUSE, 0};
    s[ABANDON_CALLER] = {CUTSCENE, ABANDONER, SET_FLAG, 3, 3, PAUSE, 0};
    s[FAULT_CALLER] = {CUTSCENE, FAULTER, SET_FLAG, 3, 4, PAUSE, 0};
    s[REFUSED_CALLER] = {CUTSCENE, REFUSED, PAUSE, 0};
    s[LUA_TALKER] = {CUTSCENE, LUA_TALK, PAUSE, 0};
    s[ENDER] = {CUTSCENE, END_LIST, SET_FLAG, 6, 2, PAUSE, 0};
    s[REOPENER] = {CUTSCENE, REOPEN, PAUSE, 0};
    s[END_Y_CALLER] = {CUTSCENE, END_Y, PAUSE, 0};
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

std::shared_ptr<const Cs::CutsceneSet> MakeCutscenes()
{
    const std::vector<std::string> bodies = {
        "  - wait: 3\n  - set_flag: 0x008\n",
        "  - set: {self: {sprite_graphic: 1}}\n  - set_flag: 0x00C\n",
        "  - handover: {to: 0, at: 2}\n",
        "  - dialogue: 0x01B\n  - if: {yes_no: true}\n    then:\n      - set_flag: 0x00E\n",
        "  - fade: {out: white}\n  - fade: {in: white}\n",
        "  - set: {room: 2}\n  - load_room: {display: plain, lookup_warp: false}\n  - abandon\n",
        "  - set: {self: {centre_x: 0x0123, hit_box_x_start: 0x0117}}\n",
        "  - set: {self: {centre_x: 0x0150}}\n  - wait: 1\n  - redraw\n  - wait: 1\n",
        "  - wait: 1\n",
        "  - wait: 1\n",
        "  - set_flag: 0x01A\n",
        "  - set_flag: 0x01C\n",
        "  - set: {self: {centre_x: 0x0155}}\n  - set_flag: 0x01D\n",
        "  - rotate: {facing: NE}\n",
        "  - set_flag: 0x01E\n  - abandon\n",
        "  - wait: 1\n",
        "  - set: {entity: {slot: 1, sub_x: 0x05}}\n  - set: {entity: {slot: 1, sub_y: 0x06}}\n"
        "  - set: {entity: {slot: 1, x: 0x11}}\n  - set: {entity: {slot: 1, y: 0x0F}}\n"
        "  - if: {entity: {slot: 1, sub_x: 0x05, sub_y: 0x06}}\n    then:\n      - set_flag: 0x021\n"
        "  - set: {entity: {slot: 1, behaviour_word: 0x0302}}\n  - set: {entity: {slot: 1, x: 0x85}}\n"
        "  - if: {original_room: 5}\n    then:\n      - set_flag: 0x01F\n  - wait: 1\n",
        "  - sound: 0x06\n  - restore_bgm\n  - set_flag: 0x020\n",
        "  - set: {ram: {gold: 0x01}}\n",
        "  - set: {number: 0x00001234}\n  - if: {number: 0x00001234}\n    then:\n      - set_flag: 0x026\n  - dialogue: 0x01C\n  - dialogue: 0x01C\n  - textbox: clear\n  - textbox: open\n"
        "  - textbox: display\n  - set_flag: 0x022\n",
        "  - dialogue: 0x01E\n  - if: {yes_no: true}\n    then:\n      - set_flag: 0x023\n",
        "  - dialogue: 0x01C\n  - set_flag: 0x025\n",
        "  - dialogue: 0x01C\n  - abandon\n",
        "  - let: {d0: 0x0040}\n  - dialogue: {local: d0}\n",
        "  - dialogue: 0x01F\n",
        "  - wait: 1\n",
        "  - set: {entity: {slot: 1, cell: [0xFF, 0xFF]}}\n  - if: {entity: {slot: 1, x: 0xFF, y: 0xFF}}\n    then:\n"
        "      - set_flag: 0x030\n  - if: {entity: {slot: 1, centre_x: 0x0108, centre_y: 0x00E8}}\n    then:\n"
        "      - set_flag: 0x031\n",
        "  - set: {entity: {slot: 1, cell: [0xFF, 0xFF]}}\n  - set: {entity: {slot: 1, x: 0x12}}\n",
        "  - set: {entity: {slot: 1, x: 0x90}}\n  - set: {entity: {slot: 1, y: 0x10}}\n  - if: {entity: {slot: 1, y: 0xFF}}\n"
        "    then:\n      - set_flag: 0x034\n",
    };
    auto set = std::make_shared<Cs::CutsceneSet>();
    for (std::size_t k = 0; k < bodies.size(); ++k)
    {
        set->cutscenes.push_back(Cs::FromYaml("Index: " + std::to_string(k) + "\nDo:\n" + bodies[k], Cs::FileName(static_cast<int>(k))));
    }
    // (API 12) The Lua: bodies
    set->cutscenes[LUA_WAIT].body = Cs::Value::List();
    set->cutscenes[LUA_WAIT].lua = "set_flag(20)\ncutscene.start(" + std::to_string(QUEUED) + ")\ncutscene.wait(2)\nset_flag(21)\n";
    set->cutscenes[LUA_FAULT].body = Cs::Value::List();
    set->cutscenes[LUA_FAULT].lua = "set_flag(22)\ncutscene.wait(1)\nset_flag(23)\nerror('broken')\n";
    set->cutscenes[QUEUED].body = Cs::Value::List();
    set->cutscenes[QUEUED].lua = "set_flag(0x1A)\ncutscene.start(" + std::to_string(QUEUED2) + ")\ncutscene.wait(2)\nset_flag(0x1B)\n";
    set->cutscenes[LUA_STARTER].body = Cs::Value::List();
    set->cutscenes[LUA_STARTER].lua = "cutscene.start(" + std::to_string(TALK_SELF_KEY) + ")\ncutscene.start(" + std::to_string(TALK_ABANDON) + ")\n";
    set->cutscenes[LUA_TALK].body = Cs::Value::List();
    set->cutscenes[LUA_TALK].lua = "cutscene.say('Hi', {keep = true})\nif cutscene.dialogue(0x1E) then set_flag(0x24) end\ncutscene.wait(1)\n"
                                      "cutscene.dialogue(32)\n";
    return set;
}

std::vector<std::string> logs;
std::size_t CountLogs(const std::string& part)
{
    std::size_t count = 0;
    for (const auto& message : logs)
    {
        count += message.find(part) != std::string::npos;
    }
    return count;
}

// (API 12) The session's Lua: the cutscene hooks logged
std::shared_ptr<const script::ScriptLibrary> MakeLibrary()
{
    auto library = std::make_shared<script::ScriptLibrary>();
    library->api = script::API_LEVEL;
    library->limits.instructions = 5000;
    library->limits.memory = 0x8000000;
    library->modules = {{"hooks", "lua/hooks.lua",
                         "events.on('cutscene', function(id, caller) log('start', id, caller, cutscene.running) end)\n"
                         "events.on('cutscene_end', function(id, abandoned) log('end', id, abandoned, cutscene.running) end)\n"
                         "events.on('dialogue', function(kind, id, item) log('dialogue', kind, id, item) end)\nreturn {}\n"}};
    script::Check(*library);
    return library;
}

RoomEntities::Data MakeEntityData(bool lua = false)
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
    if (lua)
    {
        data.scripts = MakeLibrary();
    }
    return data;
}

PhysicsRules MakePhysics()
{
    PhysicsRules physics;
    physics.player_size = 8;
    physics.player_height = 31;
    physics.fall_steps = {1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
    physics.flat_top_sprite = 28;
    return physics;
}

// A flat room of 20x20 cells (map cells 12-31) at height 0
RoomGraphics MakeRoom(uint16_t index)
{
    RoomGraphics room;
    room.info.index = room.info.original = index;
    room.info.name = "Room" + std::to_string(index);
    room.map.heightmap_width = room.map.heightmap_height = 20;
    room.map.heightmap.assign(400, 0);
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

std::shared_ptr<GameState> MakeState()
{
    GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, LIFE_STOCK, 0x100, 0x100};
    auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 9; });
    state->max_health = state->health = 0x3FF;
    return state;
}

const EntityPosition PLAYER{20, 20, 8, 8, 0, Facing::SOUTH_WEST};

struct Session
{
    std::shared_ptr<GameState> state = MakeState();
    RoomSession session;
    explicit Session(const std::vector<uint16_t>& scripts, bool cutscenes = true, bool lua = false)
        : session([](uint16_t index) { return MakeRoom(index); }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData(lua), state)
    {
        if (cutscenes)
        {
            session.SetCutscenes(MakeCutscenes());
        }
        RoomGraphics room = MakeRoom(ROOM);
        int x = 14;
        for (uint16_t script : scripts)
        {
            room.entities.push_back(MakeEntity(x, 14, script));
            x += 2;
        }
        session.Enter(std::move(room), PLAYER);
    }
    void Tick(int frames = 1, const Joypad& pad = {})
    {
        for (int i = 0; i < frames; ++i)
        {
            session.OnTick(pad);
        }
    }
    const BehaviourState& State(std::size_t k) const { return session.GetBehaviours().GetEntities().at(k).state; }
    bool Flag(uint16_t flag) const { return state->flags.IsSet(flag); }
};

// The frozen frames: WAITER's cutscene holds 3 frames from the tick its record runs; AFTER (counting
// down Pause 2) waits with it; the pad moves nobody; on the 4th tick WAITER's next commands run
void FrozenFrames()
{
    logs.clear();
    Session s({WAITER, AFTER});
    const Joypad right{false, false, false, true};
    const EntityPosition before = s.session.GetPlayer().GetPosition();
    s.Tick(1, right);
    CHECK(s.session.InCutscene());
    CHECK(!s.Flag(8));
    CHECK(s.session.DescribeCutscene().find("Cutscene000") != std::string::npos);
    s.Tick(2, right);
    CHECK(s.session.InCutscene());
    CHECK(!s.Flag(10));
    CHECK(s.session.GetPlayer().GetPosition().x == before.x && s.session.GetPlayer().GetPosition().sub_x == before.sub_x);
    // The frame after the cutscene's last: its flag, then the caller's WaitForFlagSet passes and its
    // SetFlag runs, the same tick
    s.Tick();
    CHECK(!s.session.InCutscene());
    CHECK(s.Flag(8));
    CHECK(s.Flag(9));
    CHECK_EQ(s.State(0).cmd, PAUSE);
    // AFTER's Pause 2: its first count the tick after the cutscene's end (it ran no tick before)
    CHECK(!s.Flag(10));
    s.Tick(2);
    CHECK(s.Flag(10));
    // Its start and end, logged
    CHECK_EQ(CountLogs("starts Cutscene000"), 1u);
    CHECK_EQ(CountLogs("Cutscene000 ended"), 1u);
}

// The capability check: the cutscene runs nothing, the caller stops on its record
void Capability()
{
    logs.clear();
    Session s({GRAPHIC});
    CHECK(!s.session.CutsceneMissing(NEEDS_GRAPHIC).empty());
    CHECK(s.session.CutsceneMissing(WAIT_THEN_FLAG).empty());
    s.Tick(3);
    CHECK(!s.session.InCutscene());
    CHECK(s.State(0).stopped == Stop::UNSUPPORTED);
    CHECK_EQ(s.State(0).cmd, CUTSCENE);
    CHECK(!s.Flag(12));
    CHECK(!s.Flag(11));
    CHECK_EQ(CountLogs("doesn't run yet"), 1u);
    CHECK_EQ(CountLogs("sprite_graphic"), 1u);
    // With no cutscenes at all, the same stop
    logs.clear();
    Session none({WAITER}, false);
    none.Tick(2);
    CHECK(none.State(0).stopped == Stop::UNSUPPORTED);
    CHECK(!none.Flag(8));
}

// Hand-over: GRAPHIC (slot 0) stops on its record in tick 1; HANDER's cutscene in tick 2 gives
// slot 0 HANDER's record after its StartLoCutscene (SetFlag 13): slot 0 runs on
void HandOver()
{
    logs.clear();
    Session s({GRAPHIC, HANDER});
    s.Tick();
    CHECK(s.State(0).stopped == Stop::UNSUPPORTED);
    s.Tick(3);
    CHECK(s.State(0).stopped == Stop::NONE);
    CHECK_EQ(s.State(0).cmd, PAUSE);
    CHECK_EQ(s.State(0).ptr, s.State(1).ptr);
    CHECK(s.Flag(13));
}

// The fades to white and back: 35 frames each, darkness -7 (whiter) between
void FadeWhite()
{
    Session s({WHITENER});
    s.Tick(35);
    CHECK(s.session.InCutscene());
    CHECK_EQ(s.session.GetDarkness(), -7);
    s.Tick(35);
    CHECK_EQ(s.session.GetDarkness(), 0);
    CHECK(s.session.InCutscene());
    s.Tick();
    CHECK(!s.session.InCutscene());
}

// A room load: the room changes, the cutscene ends abandoned (the caller's SetFlag never runs)
void LoadRoom()
{
    logs.clear();
    Session s({LOADER});
    for (int i = 0; i < 60 && (s.session.InCutscene() || s.session.GetRoomIndex() == ROOM); ++i)
    {
        s.Tick();
    }
    s.Tick(3);
    CHECK_EQ(s.session.GetRoomIndex(), OTHER_ROOM);
    CHECK(!s.session.InCutscene());
    CHECK(!s.Flag(15));
}

// The frozen frames draw the sprite list the last full frame made (the one before the cutscene's
// first), until the cutscene's redraw (LoadSprites) lists them again: MOVER's CentreX (what
// ProjectSpriteToScreen draws from) written on the first frame shows on the second
void FrozenSprites()
{
    Session s({MOVER});
    const auto anchor = [&s]() {
        for (const RoomSession::ShownSprite& sprite : s.session.GetSprites())
        {
            if (sprite.entity && *sprite.entity == 0)
            {
                return std::optional<PixelPosition>(sprite.anchor);
            }
        }
        return std::optional<PixelPosition>();
    };
    const auto before = anchor();
    CHECK(before.has_value());
    s.Tick();
    CHECK(s.session.InCutscene());
    CHECK_EQ(s.session.GetBodies().at(1).centre_x, 0x0150);
    CHECK(anchor().has_value() && before && anchor()->x == before->x && anchor()->y == before->y);
    s.Tick();
    CHECK(s.session.InCutscene());
    CHECK(anchor().has_value() && before && (anchor()->x != before->x || anchor()->y != before->y));
}

// A script that loops back to a cutscene that takes no frame: the game hangs in that frame
// (UpdateEntities never returns); the engine's same-tick guard counts the record's runs across the
// cutscene (its tick goes on in the same frame), so the entity stands, its tick undone, logged,
// and the frame goes on. One that loops back to a cutscene that takes frames is no hang: each
// round's cutscene plays on frames of its own, round after round
void Loops()
{
    logs.clear();
    {
        Session s({LOOPER, AFTER});
        s.Tick();
        CHECK(!s.session.InCutscene());
        CHECK(s.State(0).stopped == Stop::LOOP);
        CHECK(s.Flag(0x1C));
        CHECK_EQ(CountLogs("goes round a loop the game would never leave"), 1u);
        // The frame went on: the entity after it ran its tick
        s.Tick(3);
        CHECK(s.Flag(10));
    }
    logs.clear();
    {
        Session s({FRAME_LOOPER});
        for (int round = 0; round < 6; ++round)
        {
            s.Tick(3);
            CHECK(s.session.InCutscene());
        }
        CHECK(s.State(0).stopped == Stop::NONE);
        CHECK_EQ(CountLogs("goes round a loop"), 0u);
        CHECK_EQ(CountLogs("starts Cutscene000"), 6u);
    }
}

// A talk's cutscene action (and cutscene.start's, which runs as one) has no caller: `self` as a key
// (set: {self: ...}, the usual way to write the caller) or a value, the caller's rotation, a
// handover and a room load refuse it; a sign's can't abandon (the sign pushes nothing for the four
// pops), a talk's can
void TalkRefusals()
{
    logs.clear();
    Session s({LUA_START_CALLER}, true, true);
    const auto has = [&s](uint16_t id, bool sign, const std::string& part) {
        const std::string why = s.session.TalkCutsceneMissing(id, sign);
        CHECK_MSG(why.find(part) != std::string::npos, "Cutscene" + std::to_string(id) + ": '" + why + "'");
    };
    has(TALK_SELF_KEY, false, "`self`");
    has(WRITE_BOX, false, "`self`");
    has(NEEDS_GRAPHIC, false, "sprite_graphic");
    has(TALK_ROTATE, false, "the caller's rotation");
    has(HAND_OVER, false, "a handover");
    has(LOAD, false, "a room load inside a talk");
    has(TALK_ABANDON, true, "an abandon of a sign's talk");
    CHECK(s.session.TalkCutsceneMissing(TALK_ABANDON, false).empty());
    CHECK(s.session.TalkCutsceneMissing(QUEUED2, true).empty());
    // (Its dialogue needs the dialogue scripts, which this session hasn't)
    CHECK(s.session.TalkCutsceneMissing(ASK, true).find("no dialogue scripts") != std::string::npos);
    // cutscene.start's: the `self` one not run, logged; the other runs at the next ACTION point
    s.Tick(4);
    CHECK_EQ(CountLogs("cutscene.start(" + std::to_string(TALK_SELF_KEY) + ") not run: it has `self`"), 1u);
    CHECK(!s.Flag(0x1D));
    CHECK(s.Flag(0x1E));
    // A `ram:` value the session doesn't keep (g_Gold: read as 0, written to nothing) refuses the
    // cutscene, as a field it doesn't keep does; one it keeps doesn't
    has(RAM_UNKEPT, false, "the RAM value gold (g_Gold)");
    CHECK_MSG(s.session.CutsceneMissing(RAM_UNKEPT).find("the RAM value gold") != std::string::npos, s.session.CutsceneMissing(RAM_UNKEPT));
    // A talk's: run to its end, its abandon handed to the talk (which drops the rest of it); one
    // that returns doesn't
    for (const bool abandons : {true, false})
    {
        Session t({HALT});
        bool abandoned = false;
        std::string why;
        ActionScripts::Run run = t.session.TalkCutscene(abandons ? TALK_ABANDON : QUEUED2, false, [&abandoned]() { abandoned = true; }, why);
        CHECK_MSG(static_cast<bool>(run), "a talk's cutscene runs (" + why + ")");
        ActionSequence::Frame frame;
        int frames = 0;
        while (run && run(Joypad{}, frame) && frames < 20)
        {
            ++frames;
        }
        CHECK(!t.session.InCutscene());
        CHECK_MSG(abandoned == abandons, abandons ? "an abandon is handed to the talk" : "a return isn't an abandon");
    }
}

// The world's fields and values (RoomSession::CutsceneWorld): slot 1's behaviour word is its
// script's param and command; its X with bit 7 set ends the sprite list there (EndSpriteList, not
// parked; logged); g_OriginalRoom is the state's (5), not the room's (1); an X or Y write keeps the sub
void WorldFields()
{
    logs.clear();
    Session s({FIELDER, HALT});
    s.state->original_room = 5;
    s.Tick();
    CHECK(s.session.InCutscene());
    CHECK_EQ(s.State(1).param, 0x03);
    CHECK_EQ(s.State(1).cmd, 0x02);
    CHECK_EQ(s.session.GetBodies().at(2).behaviour_param, 0x0302);
    CHECK(s.session.GetBodies().at(2).parked == SpriteBody::Parked::NO);
    CHECK(s.session.GetBodies().at(2).list_end);
    CHECK_EQ(s.session.ListLength(), 1u);
    CHECK_EQ(CountLogs("a cutscene writes X $85"), 1u);
    CHECK_EQ(CountLogs("the sprite list ends at entity 1 (1 entity out of the room)"), 1u);
    CHECK(s.Flag(0x1F));
    // An X or Y write moves the cell, the sub kept (SubX and SubY are bytes of their own)
    CHECK(s.Flag(0x21));
    CHECK_EQ(s.session.GetBodies().at(2).centre_x, 0x11 * 16 + 5);
    CHECK_EQ(s.session.GetBodies().at(2).centre_y, 0x0F * 16 + 6);
    // The room's own number isn't g_OriginalRoom
    logs.clear();
    Session t({FIELDER, HALT});
    t.state->original_room = ROOM;
    t.Tick(3);
    CHECK(!t.Flag(0x1F));
}

// The sprite list ended by a cutscene's X:Y write (Cutscene234's CSA_00EA): entities HALT, AFTER
// (slot 1, ended), ENDER (the caller, behind the end) and AFTER again
void EndList()
{
    logs.clear();
    Session s({HALT, AFTER, ENDER, AFTER});
    CHECK_EQ(s.session.ListLength(), 4u);
    s.Tick();
    CHECK(!s.session.InCutscene());
    const SpriteBody& end = s.session.GetBodies().at(2);
    CHECK(end.list_end);
    CHECK(end.parked == SpriteBody::Parked::NO);
    CHECK(!s.session.GetBodies().at(1).list_end);
    CHECK(!s.session.GetBodies().at(3).list_end);
    CHECK_EQ(end.cell_x, 16);
    CHECK_EQ(end.cell_y, 14);
    CHECK_EQ(end.centre_x, 0x0108);
    CHECK_EQ(end.centre_y, 0x00E8);
    CHECK_EQ(s.session.ListLength(), 1u);
    CHECK_EQ(s.session.GetEntities().GetEntities().size(), 4u);
    // Its X and Y read $FF; its centre is as it was
    CHECK(s.Flag(0x30));
    CHECK(s.Flag(0x31));
    // The caller, behind the end, goes on to its next command in the same tick
    CHECK(s.Flag(0x32));
    CHECK_EQ(CountLogs("a cutscene writes X $FF, which ends the sprite list there"), 1u);
    CHECK_EQ(CountLogs("the sprite list ends at entity 1 (3 entities out of the room)"), 1u);
    CHECK_EQ(CountLogs("a cutscene writes Y"), 0u);
    // From the next tick on, nothing from the end on runs (AFTER's flag, slot 1's and slot 3's after
    // their Pause 2, is never set) or is drawn
    s.Tick(6);
    CHECK(!s.Flag(10));
    for (const auto& sprite : s.session.GetSprites())
    {
        CHECK_MSG(!sprite.entity || *sprite.entity < 1, "entity " + std::to_string(sprite.entity.value_or(0)) + " drawn past the end");
    }
    CHECK(s.session.GetBodies().at(2).list_end);
    CHECK_EQ(s.session.ListLength(), 1u);
    // The same three entities without the end: AFTER's flag set
    Session control({HALT, AFTER, HALT, AFTER});
    control.Tick(7);
    CHECK(control.Flag(10));
    // An X of $7F or less over the end reopens the list: the cell X written, not parked
    logs.clear();
    Session r({HALT, REOPENER, AFTER});
    r.Tick();
    CHECK(!r.session.GetBodies().at(2).list_end);
    CHECK(r.session.GetBodies().at(2).parked == SpriteBody::Parked::NO);
    CHECK_EQ(r.session.GetBodies().at(2).cell_x, 0x12);
    CHECK_EQ(r.session.ListLength(), 3u);
    CHECK_EQ(CountLogs("the sprite list ends at entity 1 (2 entities out of the room)"), 1u);
    r.Tick(3);
    CHECK(r.Flag(10));
    // A Y other than $FF over the end: not kept (it reads $FF), logged
    logs.clear();
    Session y({HALT, END_Y_CALLER});
    y.Tick();
    CHECK(y.session.GetBodies().at(2).list_end);
    CHECK_EQ(y.session.GetBodies().at(2).cell_y, 14);
    CHECK_EQ(y.session.GetBodies().at(2).centre_y, 0x00E8);
    CHECK(y.Flag(0x34));
    CHECK_EQ(CountLogs("a cutscene writes Y $10 at the end of the sprite list"), 1u);
}

// restore_bgm: WaitUntilZ80Ready (a frame at a time until the driver's channel is done), then
// g_BGM sent: the cutscene holds the frames the sound before it plays
void RestoreBgm()
{
    Session s({RESTORER});
    TestMusicClock clock(6);
    s.session.SetMusicClock(&clock);
    s.Tick();
    CHECK(s.session.InCutscene());
    CHECK(!s.Flag(0x20));
    s.Tick(3);
    CHECK(s.session.InCutscene());
    CHECK(!s.Flag(0x20));
    for (int i = 0; i < 10 && s.session.InCutscene(); ++i)
    {
        s.Tick();
    }
    CHECK(!s.session.InCutscene());
    CHECK(s.Flag(0x20));
    // With the driver ready at once, the one VBlank WaitUntilZ80Ready waits before its first look
    Session t({RESTORER});
    TestMusicClock ready(0);
    t.session.SetMusicClock(&ready);
    t.Tick();
    CHECK(t.session.InCutscene());
    CHECK(!t.Flag(0x20));
    t.Tick();
    CHECK(!t.session.InCutscene());
    CHECK(t.Flag(0x20));
}

// The script textbox as EB_PrintText's run drives it: a stub that prints at once and then takes
// `frames` frames
struct StubText : dialogue::ScriptText
{
    int frames = 4;
    int pending = 0;
    int printed = 0;
    int aborted = 0;
    void SetTextItem(unsigned int, uint16_t) override {}
    void SetNumber(uint32_t) override {}
    void SetTalkSound(uint8_t) override {}
    uint16_t GetTextItem(unsigned int) const override { return 0; }
    uint32_t GetNumber() const override { return 0; }
    uint8_t GetTalkSound() const override { return 0; }
    void OpenTextbox() override {}
    void ClearTextbox() override {}
    void DisplayText(uint16_t) override {}
    void Wait(int) override {}
    void YesNo() override {}
    std::optional<bool> TakeAnswer() override { return std::nullopt; }
    bool Busy() const override { return pending > 0; }
    bool Step(const dialogue::TextPad&) override
    {
        if (pending == 0)
        {
            return false;
        }
        --pending;
        return true;
    }
    bool PrintTextInstantly(uint16_t) override
    {
        ++printed;
        pending = frames;
        return true;
    }
    bool PrintsInstantly() const override { return true; }
    void SetUpTextbox() override {}
    void SetUpTextDisplay() override {}
    void SetNumberNow(uint32_t) override {}
    void ResetTextboxState() override {}
    void Abort() override
    {
        ++aborted;
        pending = 0;
    }
    std::optional<dialogue::TextPad> LastPad() const override { return std::nullopt; }
    void ForgetPad() override {}
};

// The printer held for EB_PrintText's run and let go at its end, each once, its string recorded as
// a PRINT_TEXT request; a run cut off by a room entered from outside the game lets go of it and
// aborts the box
void PrintTextBox()
{
    for (const bool cut : {false, true})
    {
        Session s({PRINTER});
        StubText text;
        std::vector<bool> running;
        s.session.SetScriptText(&text, [&running](bool on) { running.push_back(on); });
        s.Tick();
        CHECK_EQ(text.printed, 1);
        CHECK(running == std::vector<bool>{true});
        // The run's string, for the record, its own kind
        const std::vector<TextRequest>& texts = s.session.GetEvents().texts;
        CHECK(texts.size() == 1 && texts[0].kind == TextRequest::Kind::PRINT_TEXT && texts[0].string_id == uint16_t{5});
        if (!cut)
        {
            s.Tick(text.frames);
            CHECK(running == (std::vector<bool>{true, false}));
            CHECK(s.Flag(26) && text.aborted == 0);
            // Dropped with nothing running: the box is left alone
            s.session.Enter(MakeRoom(ROOM), PLAYER);
            CHECK(running == (std::vector<bool>{true, false}) && text.aborted == 0);
            continue;
        }
        s.Tick(2);
        CHECK(text.Busy() && !s.Flag(26));
        s.session.Enter(MakeRoom(OTHER_ROOM), PLAYER);
        CHECK(running == (std::vector<bool>{true, false}));
        CHECK_EQ(text.aborted, 1);
        CHECK(!text.Busy());
        s.Tick(3);
        CHECK(running == (std::vector<bool>{true, false}) && text.aborted == 1 && text.printed == 1);
    }
}

// ---- The cutscene dialogue (the real cutscene dialogue design §6's session tests)

namespace D = Landstalker::Dialogue;

constexpr uint16_t SAID = 0x100;     // The string the entries print (the box left up after it)
constexpr uint16_t CLOSING = 0x101;  // One with the word's clear bit (the box closed after it)
constexpr uint16_t ASKED = 0x102;    // The question's
constexpr std::size_t TABLE = 32;    // The hand-made table's size
constexpr uint8_t ANSWER_SOUND = 0x2A; // $01E's PlaySound

D::Word Said(uint16_t id, bool clear = false)
{
    D::Word w;
    w.kind = D::Word::Kind::STRING;
    w.value = id;
    w.clear = clear;
    w.end = true;
    return w;
}
D::Statement Statement(D::Statement::Kind kind)
{
    D::Statement st;
    st.kind = kind;
    return st;
}

// The table: $01B a question (its prompt, Yes and No strings), $01D EndGame, $01E a latch computed
// with no prompt (PlaySound $2A, Answer: yes), $01F the island map (the session can't run the last two), the rest
// $01C's string; clean: $01D and $01F that string too (every entry runs)
std::shared_ptr<const D::DialogueData> MakeDialogue(bool clean = false)
{
    auto d = std::make_shared<D::DialogueData>();
    d->script = {Said(SAID), Said(CLOSING, true), Said(ASKED)};
    d->cutscenes.assign(TABLE, D::Action::Script(0));
    d->cutscenes[0x1B] = D::Action::Jump("Asker");
    d->cutscenes[0x1E] = D::Action::Jump("Answerer");
    if (!clean)
    {
        d->cutscenes[0x1D] = D::Action::Jump("Ender");
        d->cutscenes[0x1F] = D::Action::Jump("Mapper");
    }
    D::Statement question = Statement(D::Statement::Kind::QUESTION);
    question.actions = {D::Action::Script(2), D::Action::Script(0), D::Action::Script(1)};
    D::Statement yes = Statement(D::Statement::Kind::ANSWER);
    yes.flag = true;
    D::Statement sound = Statement(D::Statement::Kind::PLAY_SOUND);
    sound.operand = D::Operand::Number(ANSWER_SOUND);
    D::Statement map = Statement(D::Statement::Kind::ISLAND_MAP);
    d->cutscene_functions = {
        D::Function{"Asker", {question, Statement(D::Statement::Kind::RETURN)}, "", std::nullopt},
        D::Function{"Ender", {Statement(D::Statement::Kind::END_GAME)}, "", std::nullopt},
        D::Function{"Answerer", {sound, yes, Statement(D::Statement::Kind::RETURN)}, "", std::nullopt},
        D::Function{"Mapper", {map, Statement(D::Statement::Kind::RETURN)}, "", std::nullopt},
    };
    return d;
}

// The script textbox with the dialogue oracle's stub frames (tests/dialogue/DialogueCode.h's), the
// up bit kept: DisplayText 3 frames to bring the box up (when it's down), then 1; ClearTextbox 2
// frames when the box is up, none when it's down; OpenTextbox 2; the prompt a frame a poll until A
// (Yes) or B (No); SetUpTextbox 3 (shown) and SetUpTextDisplay 2 (hidden), past the up bit; the
// number queued (SetNumber, in the queue's turn) or at once (SetNumberNow). It counts the frames it
// takes, and what it printed.
struct ScriptBox : dialogue::ScriptText
{
    enum class Op : uint8_t { LOAD, DISPLAY, CLEAR, OPEN, PROMPT, WAIT, SHOW, HIDE, NUMBER };
    struct Queued
    {
        Op op;
        int frames;
        uint16_t string = 0;
        uint32_t number = 0;
    };
    std::deque<Queued> queue;
    bool up = false, shown = false;
    bool queued_up = false; // The up bit once the queue has run
    std::optional<bool> answer;
    std::array<uint16_t, 4> items{};
    uint32_t number = 0;
    uint8_t voice = 0;
    std::vector<uint16_t> printed;
    int frames = 0, clears = 0, aborted = 0;
    std::optional<dialogue::TextPad> last_pad;

    void Push(Op op, int n, uint16_t string = 0) { queue.push_back({op, n, string}); }
    void SetTextItem(unsigned int slot, uint16_t value) override { items.at(slot) = value; }
    void SetNumber(uint32_t value) override { queue.push_back({Op::NUMBER, 0, 0, value}); } // In the queue's turn
    void SetTalkSound(uint8_t sfx) override { voice = sfx; }
    uint16_t GetTextItem(unsigned int slot) const override { return items.at(slot); }
    uint32_t GetNumber() const override { return number; }
    uint8_t GetTalkSound() const override { return voice; }
    void OpenTextbox() override
    {
        Push(Op::OPEN, 2);
        queued_up = true;
    }
    void ClearTextbox() override
    {
        Push(Op::CLEAR, queued_up ? 2 : 0);
        queued_up = false;
    }
    void DisplayText(uint16_t id) override
    {
        if (!queued_up)
        {
            Push(Op::LOAD, 3);
        }
        Push(Op::DISPLAY, 1, id);
        queued_up = true;
    }
    void Wait(int n) override { Push(Op::WAIT, n); }
    void YesNo() override { Push(Op::PROMPT, 1); }
    bool DisplayCustomText(GameText) override
    {
        // (cutscene.say's: printed as a string, its input wait not modelled)
        DisplayText(0xFFFF);
        return true;
    }
    std::optional<bool> TakeAnswer() override { return std::exchange(answer, std::nullopt); }
    bool Busy() const override { return !queue.empty(); }
    bool Step(const dialogue::TextPad& pad) override
    {
        while (!queue.empty())
        {
            Queued& q = queue.front();
            if (q.op == Op::PROMPT)
            {
                last_pad = pad;
                if (pad.a || pad.b)
                {
                    answer = pad.a;
                    queue.pop_front();
                }
                ++frames;
                return true;
            }
            if (q.frames == 0)
            {
                Apply(q);
                queue.pop_front();
                continue;
            }
            if (--q.frames == 0)
            {
                Apply(q);
                queue.pop_front();
            }
            ++frames;
            return true;
        }
        return false;
    }
    void Apply(const Queued& q)
    {
        switch (q.op)
        {
        case Op::LOAD: case Op::OPEN: up = shown = true; break;
        case Op::DISPLAY: printed.push_back(q.string); break;
        case Op::CLEAR: up = shown = false; ++clears; break;
        case Op::SHOW: shown = true; break;
        case Op::HIDE: shown = false; break;
        case Op::NUMBER: number = q.number; break;
        default: break;
        }
    }
    void SetUpTextbox() override { Push(Op::SHOW, 3); }
    void SetUpTextDisplay() override { Push(Op::HIDE, 2); }
    void SetNumberNow(uint32_t value) override { number = value; }
    void ResetTextboxState() override { up = queued_up = false; }
    void Abort() override
    {
        ++aborted;
        queue.clear();
        up = shown = queued_up = false;
        answer.reset();
    }
    std::optional<dialogue::TextPad> LastPad() const override { return last_pad; }
    void ForgetPad() override { last_pad.reset(); }
};

// A session with the table and the box (running: the printer's hold, as main's DialogueBox gets it)
struct Talking
{
    Session s;
    ScriptBox box;
    std::vector<bool> running;
    std::vector<TextRequest> texts;
    std::vector<uint8_t> sounds; // The ticks' action sounds
    int ticks = 0;
    explicit Talking(const std::vector<uint16_t>& scripts, bool lua = false, bool data = true, bool text = true, bool clean = false)
        : s(scripts, true, lua)
    {
        if (data)
        {
            s.session.SetDialogue(MakeDialogue(clean), dialogue::GainItemRules{}, {});
        }
        if (text)
        {
            s.session.SetScriptText(&box, [this](bool on) { running.push_back(on); });
        }
    }
    void Tick(int frames = 1, const Joypad& pad = {})
    {
        for (int i = 0; i < frames; ++i)
        {
            s.session.OnTick(pad);
            ++ticks;
            const auto& t = s.session.GetEvents().texts;
            texts.insert(texts.end(), t.begin(), t.end());
            const auto& a = s.session.GetEvents().action_sounds;
            sounds.insert(sounds.end(), a.begin(), a.end());
        }
    }
    // Ticks until the cutscene running is over (at most limit): the ticks it held
    int RunCutscene(const Joypad& pad = {}, int limit = 200)
    {
        int held = 0;
        Tick(1, pad);
        while (s.session.InCutscene() && held < limit)
        {
            ++held;
            Tick(1, pad);
        }
        return held;
    }
    bool Balanced() const { return running.empty() || (running.size() % 2 == 0 && !running.back()); }
};

// The prompt answered by the pad (A Yes, B No): g_YesNoPromptResult as the prompt left it, the
// cutscene's `if: yes_no` after it; the frames the flush's and the box's, the rest in the Step that
// finds it over
void YesNo()
{
    for (const bool yes : {false, true})
    {
        logs.clear();
        Talking t({ASKER});
        Joypad pad;
        (yes ? pad.a : pad.b) = true;
        const int held = t.RunCutscene(pad);
        CHECK(!t.s.session.InCutscene());
        CHECK_EQ(t.s.Flag(14), yes);
        CHECK_EQ(t.s.session.GetActions().Ram().yes_no, yes ? 0xFF : 0x00);
        // The flush frame, then the box's own: nothing more (the ticks after the first, held)
        CHECK_MSG(held == 1 + t.box.frames, std::to_string(held) + " held, the box " + std::to_string(t.box.frames));
        // The question, then the answer's string (the No one closes the box)
        CHECK(t.box.printed == (std::vector<uint16_t>{ASKED, yes ? SAID : CLOSING}));
        CHECK_EQ(t.box.up, yes);
        CHECK(t.running == (std::vector<bool>{true, false}));
        CHECK(t.texts.size() == 2 && t.texts[0].kind == TextRequest::Kind::CUTSCENE && t.texts[0].string_id == ASKED);
    }
}

// A cutscene's dialogues and its `textbox:` steps on the one box: the number it sets printed by the
// next dialogue; the second dialogue appending in the box the first left up, the stale speaker
// kept (nothing set up before an entry); clear 2 frames (the box up), open 3, display 2, then the
// flag in the Step after; a latch computed with no prompt; no close at the end
void BoxSteps()
{
    logs.clear();
    Talking t({TEXTER});
    t.box.items[0] = 0x55;
    t.box.voice = 0x21;
    const int held = t.RunCutscene();
    CHECK(t.s.Flag(0x22));
    // The number set at once on the printer (SetNumberNow), and read back from it
    CHECK(t.s.Flag(0x26));
    // flush 1, the box up 3 and the string 1; flush 1, the string 1 (appended); clear 2, open 3, display 2
    CHECK_EQ(held, (1 + 3 + 1) + (1 + 1) + 2 + 3 + 2);
    CHECK(t.box.printed == (std::vector<uint16_t>{SAID, SAID}));
    CHECK_EQ(t.box.clears, 1);
    CHECK(!t.box.up && !t.box.shown);
    CHECK_EQ(t.box.number, 0x1234u);
    CHECK_EQ(t.texts.size(), 2u);
    for (const TextRequest& r : t.texts)
    {
        CHECK(r.kind == TextRequest::Kind::CUTSCENE && r.string_id == SAID && r.speaker == uint16_t{0x55} && r.talk_sfx == 0x21 &&
              r.number == std::optional<uint32_t>(0x1234));
    }
    CHECK(t.running == (std::vector<bool>{true, false}));
    // A latch computed with no prompt
    Talking c({COMPUTER});
    c.RunCutscene();
    CHECK(c.s.Flag(0x23) && c.s.session.GetActions().Ram().yes_no == 0xFF && c.box.printed.empty());
    // The entry's PlaySound: the tick's action sounds, as the cutscene's own
    CHECK(std::count(c.sounds.begin(), c.sounds.end(), ANSWER_SOUND) == 1);
    // The box as the cutscene left it: up, nothing closing it
    Talking u({LEFTER});
    u.RunCutscene();
    CHECK(u.s.Flag(0x25) && u.box.up && u.box.clears == 0 && !u.box.Busy());
    CHECK(u.Balanced());
}

// The printer's hold on every way out: an abandon, a fault (EndGame), a room entered from outside
// the game mid-dialogue (the box aborted: nothing left of it), and the overlay's dialogue
void BoxLifetime()
{
    logs.clear();
    Talking a({ABANDON_CALLER});
    a.RunCutscene();
    CHECK(!a.s.Flag(27) && a.Balanced() && a.running.size() == 2);
    // (Every entry runs: a computed id passes the check, and is past the table at run time)
    Talking f({FAULT_CALLER}, false, true, true, true);
    f.RunCutscene();
    CHECK(!f.s.Flag(28) && f.s.State(0).stopped == Stop::UNSUPPORTED && f.Balanced() && f.running.size() == 2);
    CHECK(CountLogs("no cutscene dialogue 64 (dialogue/cutscene_dialogue.yaml has 32)") >= 1u);
    // Cut off in the prompt (no answer): the overlay shows the dialogue, then a room entered drops it all
    Talking d({ASKER});
    d.Tick(6);
    CHECK(d.s.session.InCutscene() && d.box.Busy());
    CHECK_MSG(d.s.session.DescribeCutscene().find("; dialogue $01B") != std::string::npos, d.s.session.DescribeCutscene());
    d.s.session.Enter(MakeRoom(OTHER_ROOM), PLAYER);
    CHECK(!d.s.session.InCutscene() && d.Balanced() && d.box.aborted == 1 && !d.box.Busy() && !d.box.up);
    d.Tick(3);
    CHECK(d.Balanced() && d.box.aborted == 1);
}

// Refused before anything runs: no dialogue scripts, no textbox, an entry the session can't run
// (the island map), an id past the table (CheckVocabulary's at the archive's load; the seam's here)
void DialogueRefusals()
{
    logs.clear();
    Talking none({ASKER}, false, false, false);
    CHECK_MSG(none.s.session.CutsceneMissing(ASK).find("cutscene dialogue $01B (no dialogue scripts (the archive's dialogue/))") !=
                  std::string::npos,
              none.s.session.CutsceneMissing(ASK));
    none.Tick(3);
    CHECK(none.s.State(0).stopped == Stop::UNSUPPORTED && !none.s.Flag(14));
    Talking boxless({ASKER}, false, true, false);
    CHECK(boxless.s.session.CutsceneMissing(ASK).find("no textbox for the dialogue scripts") != std::string::npos);
    Talking t({REFUSED_CALLER});
    CHECK_MSG(t.s.session.CutsceneMissing(REFUSED).find("cutscene dialogue $01F (needs island_map)") != std::string::npos,
              t.s.session.CutsceneMissing(REFUSED));
    CHECK(t.s.session.CutsceneMissing(TEXTS).empty() && t.s.session.CutsceneMissing(ASK).empty());
    // A computed id: refused if any entry is (here $01D's EndGame, which the engine doesn't)
    CHECK_MSG(t.s.session.CutsceneMissing(FAULTER).find("cutscene dialogue {local} (entry $01D needs end_game)") != std::string::npos,
              t.s.session.CutsceneMissing(FAULTER));
    t.Tick(2);
    CHECK(t.s.State(0).stopped == Stop::UNSUPPORTED && t.running.empty());
    // New data: the capability check's answers made afresh (every entry runs now)
    t.s.session.SetDialogue(MakeDialogue(true), dialogue::GainItemRules{}, {});
    CHECK_MSG(t.s.session.CutsceneMissing(REFUSED).empty() && t.s.session.CutsceneMissing(FAULTER).empty(),
              t.s.session.CutsceneMissing(REFUSED) + " / " + t.s.session.CutsceneMissing(FAULTER));
}

// A talk's queued cutscene: its dialogue's strings in the talk's frame (after the talk's own), not
// the tick's
void TalkFrame()
{
    Talking t({HALT});
    std::string why;
    ActionScripts::Run run = t.s.session.TalkCutscene(LEFT_UP, false, {}, why);
    CHECK_MSG(static_cast<bool>(run), why);
    ActionSequence::Frame frame;
    int frames = 0;
    while (run(Joypad{}, frame) && frames < 20)
    {
        ++frames;
    }
    CHECK(frame.texts.size() == 1 && frame.texts[0].string_id == SAID && frame.texts[0].kind == TextRequest::Kind::CUTSCENE);
    CHECK(t.s.session.GetEvents().texts.empty() && t.s.Flag(0x25) && t.Balanced());
}

// (API 15) A Lua body: say's {keep = true} (no hook, no latch), cutscene.dialogue's value the latch
// as the entry left it, the dialogue hook's kind 4 (the id, the item -1), an id past the table a
// fault with the body's line
void LuaDialogue()
{
    logs.clear();
    Talking t({LUA_TALKER}, true);
    t.RunCutscene();
    CHECK(t.s.Flag(0x24));
    CHECK_EQ(CountLogs("Lua: dialogue 4 30 -1"), 1u);
    CHECK_EQ(CountLogs("Lua: dialogue 4"), 1u);
    CHECK(t.box.up && t.box.clears == 0); // (kept by the say; the entry's Answer prints nothing)
    CHECK_MSG(CountLogs("line 4: cutscene.dialogue: no cutscene dialogue 32 (dialogue/cutscene_dialogue.yaml has 32)") >= 1u, logs.back());
    CHECK(t.s.State(0).stopped == Stop::FAULT && t.Balanced());
}

// The hitbox and centre words: written to the caller's body
void WriteBox()
{
    Session s({WRITER});
    s.Tick(2);
    CHECK_EQ(s.session.GetBodies().at(1).centre_x, 0x0123);
    CHECK_EQ(s.session.GetBodies().at(1).box.x_start, 0x0117);
}
} // namespace

// (API 12) A Lua: body: its waits frozen frames as the steps' (wait(2): the caller's next record in
// the 3rd tick); the hooks as it starts and ends, cutscene.running between; cutscene.start's
// cutscene at the next ACTION point (the tick after, not inside the frozen frames); a segment's
// fault: its writes undone, the caller stopped on its record as a Lua record's fault (Stop::FAULT)
void LuaCutscenes()
{
    logs.clear();
    {
        // No Lua host: refused as the steps' capability check refuses
        Session none({LUA_CALLER});
        CHECK(none.session.CutsceneMissing(LUA_WAIT).find("Lua cutscenes (no Lua host)") != std::string::npos);
        none.Tick(2);
        CHECK(none.State(0).stopped == Stop::UNSUPPORTED && !none.Flag(20));
    }
    logs.clear();
    Session s({LUA_CALLER}, true, true);
    CHECK(s.session.CutsceneMissing(LUA_WAIT).empty());
    s.Tick();
    CHECK(s.session.InCutscene());
    CHECK(s.Flag(20) && !s.Flag(21));
    CHECK_EQ(CountLogs("Lua: start " + std::to_string(LUA_WAIT) + " 0 " + std::to_string(LUA_WAIT)), 1u);
    s.Tick();
    CHECK(s.session.InCutscene() && !s.Flag(21));
    s.Tick();
    CHECK(!s.session.InCutscene());
    CHECK(s.Flag(21) && s.Flag(24));
    CHECK_EQ(CountLogs("Lua: end " + std::to_string(LUA_WAIT) + " 0 nil"), 1u);
    // cutscene.start's: not in the frames above (no ACTION point while frozen, the 3rd tick's ACTION
    // point before the cutscene's end), at the next tick's
    CHECK(!s.Flag(0x1A));
    s.Tick();
    CHECK(s.Flag(0x1A));
    CHECK_EQ(CountLogs("cutscene.start starts Cutscene" + std::string(QUEUED < 10 ? "00" : "0") + std::to_string(QUEUED)), 1u);
    CHECK_EQ(CountLogs("Lua: start " + std::to_string(QUEUED) + " -1"), 1u);
    // A cutscene.start from a cutscene that runs as an action: not while that action runs (its
    // ACTION points: the action button's action running), at the ACTION point after it ends
    s.Tick(2);
    CHECK(s.Flag(0x1B) && !s.Flag(0x1C));
    s.Tick();
    CHECK(s.Flag(0x1C));
    // The fault: the first segment's flag kept, the second's undone; the caller stops on its
    // record (FAULT), its next command not run
    logs.clear();
    Session f({LUA_FAULTER}, true, true);
    f.Tick(1);
    CHECK(f.session.InCutscene() && f.Flag(22));
    f.Tick(1);
    CHECK(!f.session.InCutscene());
    CHECK(f.Flag(22) && !f.Flag(23) && !f.Flag(25));
    CHECK(f.State(0).stopped == Stop::FAULT);
    CHECK_EQ(f.State(0).cmd, CUTSCENE);
    CHECK(CountLogs("line 4: broken") >= 1u);
    CHECK_EQ(CountLogs("Lua: end " + std::to_string(LUA_FAULT) + " 1"), 1u);
}

// CurePaletteEffect's colours (script_visualfx.asm): colours 1 to 14 of a line, 8 steps of
// _addClampE by (red 0, green 1, blue 2), 8 by (2, 1, 1), 8 of _subClampF by 2 then _maxChannels
// with the saved colour; colours 0 and 15 untouched. A channel above $E comes down to $E on the
// first step even with a step of 0 ($00F's red)
void CurePalette()
{
    std::array<uint16_t, 16> base{};
    base[0] = 0x222;
    base[1] = 0xCCC;
    base[2] = 0x00F;
    base[15] = 0x0EE;
    const auto at = [&](int steps) { return RoomSession::CurePaletteColours(base, steps); };
    CHECK(at(0) == base);
    CHECK_EQ(at(1)[1], uint16_t{0xEDC});
    CHECK_EQ(at(1)[2], uint16_t{0x21E});
    CHECK_EQ(at(2)[1], uint16_t{0xEEC});
    CHECK_EQ(at(8)[1], uint16_t{0xEEC});
    CHECK_EQ(at(8)[2], uint16_t{0xE8E});
    CHECK_EQ(at(9)[1], uint16_t{0xEEE});
    CHECK_EQ(at(16)[2], uint16_t{0xEEE});
    CHECK_EQ(at(17)[1], uint16_t{0xCCC});
    CHECK_EQ(at(17)[2], uint16_t{0xCCF});
    CHECK_EQ(at(24)[2], uint16_t{0x00F});
    CHECK_EQ(at(24)[3], uint16_t{0});
    CHECK_EQ(at(9)[3], uint16_t{0xE92});
    for (int steps : {1, 9, 24})
    {
        CHECK_EQ(at(steps)[0], uint16_t{0x222});
        CHECK_EQ(at(steps)[15], uint16_t{0x0EE});
    }
}

int main()
{
    CurePalette();
    FrozenFrames();
    Capability();
    HandOver();
    YesNo();
    FadeWhite();
    LoadRoom();
    WriteBox();
    LuaCutscenes();
    FrozenSprites();
    Loops();
    TalkRefusals();
    WorldFields();
    EndList();
    RestoreBgm();
    PrintTextBox();
    BoxSteps();
    BoxLifetime();
    DialogueRefusals();
    TalkFrame();
    LuaDialogue();
    std::printf("cutscene_session_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
