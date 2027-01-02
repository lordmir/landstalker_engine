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
//   caller's rotation, a handover; from a sign, an abandon and a room load (cutscene.start's too);
// - a room load inside a talk's (Cutscene210's shape: CSA_00D2 pops the talk's frames after it): refused
//   if a path from it returns to the talk with no abandon, reads the talker or jumps, by a walk of the
//   paths (branches, loops, helpers and their returns); run from the A press on, it ends the talk in
//   the new room: the talker not turned back, the latch as before the press, and the rest of that
//   tick from :32 with the talk's last read of the pad, or the press's own if no text read it; a load
//   that fails there leaves no room, no cutscene and no talk;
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
// - (xf stage 2) an entity's AnimFlags ($6F) and AnimCtrl ($0A): a write reaches its animation flags
//   (RoomEntities::SetAnimationFlags, its idle cycle recomputed) and a read gives them; AnimCtrl reads
//   its low bits with the mark ($01, $81), and a write of $00 stops its animation (_clrForce). An
//   airborne entity with dedicated jump frames ($25, the Duke's) shows its jump pose; with $01 (CSA_00F3's
//   write) its idle pose;
// - (xf stage 6) the player's appearance (AnimCtrl $0A, SpriteGraphic $0B, SpriteType $3B, AnimFlags $6F):
//   the word anim_ctrl: 0x8102 writes the first two; each reads back, reaches the state's and the
//   player's look, and outlives the cutscene; the redraw (LoadSprites) clears the mark and draws the
//   new graphic. An entity's SpriteGraphic and SpriteType read its own, and a write is refused.
// - (S5) an item's post-use cutscene dialogue (the Short Cake's step, through RoomItemWorld's seam):
//   the hook's kind 4 with the item; the steps after it in the tick its box is over in, that tick's
//   controls the dialogue's last read of the pad (not the tick's pad); a dialogue that reads nothing
//   leaves them clear (the menu's close forgets an earlier read); a room entered mid-dialogue drops
//   the pass and aborts the box.
// - an item's post-use room loads (the Einstein Whistle's steps): the written room loaded after the
//   fade, not as it is written, or the warp's at the cell written; the darkness, the blanking, the view
//   held until the load (GetCameraAnchor), the player hidden and back where they were, g_BGM sent
//   again, the frame going on with the dialogue's last read; a room that can't load. A pass that faults,
//   or a debug key's room, leaves the player shown and the screen lit; a Life Stock's alarm makes the
//   load longer; g_BGM sent again is the music clock's to know.
// - the view (GetCameraAnchor) of a cutscene that writes the player's place: held where it was until
//   the room it loads next or its end, as the game scrolls in its loop and a room's display alone.
// - the order of a tick's sounds (QueueSessionSounds): a cutscene's at its entity's place among the
//   others', a talk's own before its cutscene's.
// - the Bell's chime as a room change ends (CheckBell): the ways that come to it, its frame, and the
//   Bell never carried, none left, no Life Stock.
// - (xf stage 3) swap_appearance (SwapSpriteAppearance; RoomEntities::SwapAppearance): what goes
//   across (the sprite, sheet, palette and line, pose, AnimFlags, idle cycle, AnimCtrl and its marks,
//   the frames built and the priority stored with them, size, height, facing, the tile slot, the
//   SpriteType: the scripts' type and the voice) and what stays (where they are, IF_NO_ROTATE, the
//   speed, AnimPhase, health, the script); a resting sprite keeps the other's priority until it
//   reloads, moves or shows again after a frame off screen; two sprites sharing a tile slot after a
//   swap show what was loaded there last, and the menu's close gives the slots out by index again;
//   self and {self_plus: k} from the caller; the player, an entity the room hasn't or another form
//   refused before it runs, or a `self` one faulting the cutscene as it runs.
// - respawn (Cutscene343's scan, CSA_0157): the entities from slot 2 at Z 0 back where they spawned
//   (cell, sub, facing, size, height, Z, box) and counted, the rest of them as it was; the scan over at
//   the list's end, whose X and Y read $FF; the caller's place the one validated: overlapping another
//   sprite, nothing counted and Z 0 again (the box the spawn's), overlapping the player, the scan over
//   after that entity; an occupied spawn place taken all the same; the next scan 5 ticks on, the entities
//   after the caller run from their new places in the same tick; refused in a talk, a fault through a
//   Lua body's cutscene.run there.
// - (API 16) a Lua: body's writes of the same: the player's anim_ctrl, graphic, sprite_type and
//   anim_flags (the state's look and the player's), an entity's anim_flags, and
//   cutscene.swap_appearance, which leaves every value a step's does; a segment that fails puts each
//   back, writes before and after a swap too.
// - every field key of the entity struct, of the player and of an entity: what the world says it keeps
//   reads back, at once and a frame later (the player's with their place written in between, which works
//   their body out again); any other refuses the cutscene. The player's action and previous action are
//   their animator's: an action bit set is in the tick's action, gone by the next;
// - the redraw's LoadSprites on the player's tiles: by AC_FRAME_DIRTY and RF_LAYOUT_DIRTY, drawn, hidden by
//   IF_NO_DRAW (both marks) and by SF_HIDDEN (never, the mark kept if it is listed);
// - IF_NO_ROTATE for a sprite a room's load or the menu's close shows a compressed frame of;
// - a rotation of the player in a graphic with a spawn pose of its own: _initAmbush's AIState and CombatFlags.
// - a cutscene that starts inside an enemy AI's tick, in the script of another entity than the AI's:
//   its caller the script's entity, its frames holding the AI and every entity after it; then the
//   script's tick, the AI's, the entities from after the AI's on; one that faults stops its caller's
//   script and ends the AI's tick there, those same entities running.
// Exits 1 if a check fails.
#include "../collision/Check.h"
#include "../collision/PlaybackFixture.h"
#include "../actions/HeadlessText.h"
#include "../combat/AiEngine.h"

#include "RoomSession.h"
#include "SessionSounds.h"
#include "dialogue/ScriptRunner.h"
#include "dialogue/TextPrinter.h"
#include "friday/Friday.h"
#include "items/ItemUseRunner.h"
#include "script/ScriptLibrary.h"
#include "state/GameState.h"

#include <landstalker/cutscenes/Cutscenes.h>
#include <landstalker/dialogue/Dialogue.h>
#include <landstalker/items/ItemUse.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace
{
namespace Cs = Landstalker::Cutscenes;
using Stop = BehaviourState::Stop;

constexpr uint16_t TYPE = 1;
constexpr uint8_t SPRITE = 1;
// (xf stage 2) A type whose sheet has the Duke's animation flags ($25: one idle frame, dedicated jump
// and damage frames)
constexpr uint16_t DUKE_TYPE = 2;
constexpr uint8_t DUKE_SPRITE = 2;
// An enemy, its AI's routine Orc1's (the body a test gives)
constexpr uint16_t ENEMY_TYPE = 3;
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
    JUMP = 0x45,
    HIDE = 0x44, // (xf stage 3) EB_Hide
    SHOW = 0x46, // EB_ShowWhenCollisionClear
    SOUND = 0x62,
    ROTATE = 0x50, // EB_RotatePlayer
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
    ANIM_FLAGS,     // set: {self: {anim_flags: 0x01}}; if it reads 0x01: set_flag 0x038
    ANIM_CTRL,      // if self's anim_ctrl reads 0x01: set_flag 0x039; set its frame_dirty; if 0x81: set_flag
                    // 0x03A; set: {self: {anim_ctrl: 0x00, anim_flags: 0x24}}
    PLAYER_LOOK,    // set: {player: {anim_ctrl: 0x8102}}, sprite_type 0x0E, anim_flags 0x03; if each reads
                    // back: set_flag 0x04A; wait: 1, redraw; if the mark is gone: set_flag 0x04B; wait: 1;
                    // set: {player: {anim_ctrl: 0x80}} (a byte: the graphic stays), redraw
    ENTITY_LOOK,    // if slot 1's sprite_graphic and sprite_type are the Duke's: set_flag 0x04C
    ENTITY_TYPE,    // set: {self: {sprite_type: 0x0E}} (refused)
    // (xf stage 3) swap_appearance
    SWAP_MARK,        // slot 0's frame_dirty, swap [0, 3]; if slot 3's anim_ctrl reads 0x81: set_flag 0x040; if
                      // slot 0's reads 0x01: set_flag 0x041; redraw: full
    SWAP_SELF,        // swap [self, {self_plus: 2}], redraw: full
    SWAP_SELF_PLAYER, // swap [self, {self_plus: 255}] (from slot 0: the player, a fault), set_flag 0x042
    SWAP_SELF_OUT,    // swap [self, {self_plus: 40}] (no entity there: a fault), set_flag 0x043
    SWAP_PLAYER,      // swap [255, 1] (refused: the player)
    SWAP_OUT,         // swap [0, 40] (refused: no entity 40 in the room)
    SWAP_FORM,        // swap [0, player] (refused: not a form the templates make)
    SWAP_COPIES,      // swap [2, 5], redraw: full
    SWAP_VOICE,       // swap [0, 3], dialogue $01C (SetSpeaker: the room's character 0, then a string)
    SWAP_ACTION,      // swap [0, 3], set: {entity: {slot: 0, anim_action1: 0x01}}, redraw, it 0 again, set_flag 0x048
    REFRESH_SWAP,     // set: {entity: {slot: 0, queued_action: 0x4000}}, redraw, swap [0, 3], redraw, set_flag 0x049
    SWAP_REFRESH,     // swap [0, 3], set: {entity: {slot: 0, queued_action: 0x4000}}, redraw, set_flag 0x049
    SWAP_CARRIED,     // swap [0, 3], set: {entity: {slot: 0, state_flags: 0x40}}, redraw, the flags 0, set_flag 0x049
    // (Cutscene343) respawn
    RESPAWN,          // slots 2 and 3 moved to Z 0 (2's speed 3), the scan; if slot 5 reads $FF, $FF: set_flag 0x050
    RESPAWN_PLAYER,   // the same with the caller's box the player's
    TOSS,             // the scan alone: Cutscene343
    LUA_TOSS,         // Lua: cutscene.run(TOSS)
    READ_PLACE,       // if slot 3's x is $14 and its z 32: set_flag 0x052
    COUNT_SLOTS,      // for_each_entity from 0, 15 slots: flag byte $050-$057 + 1 each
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
    FLAGS_JUMPER,   // StartLoCutscene ANIM_FLAGS, Jump, Pause 0
    JUMPER,         // Jump, Pause 0
    CTRL_CALLER,    // StartLoCutscene ANIM_CTRL, Pause 0
    MARK_SWAPPER,   // (xf stage 3) StartLoCutscene SWAP_MARK, Pause 0
    SELF_SWAPPER,   // StartLoCutscene SWAP_SELF, SetFlag 8.4 (0x044), Pause 0
    PLAYER_SWAPPER, // StartLoCutscene SWAP_SELF_PLAYER, SetFlag 8.5 (0x045), Pause 0
    OUT_SWAPPER,    // StartLoCutscene SWAP_SELF_OUT, SetFlag 8.6 (0x046), Pause 0
    COPY_SWAPPER,   // StartLoCutscene SWAP_COPIES, Pause 0
    HIDE_SWAPPER,   // StartLoCutscene SWAP_MARK, Pause 2, Hide, Pause 2, Show, SetFlag 8.7 (0x047), Pause 0
    VOICE_SWAPPER,  // StartLoCutscene SWAP_VOICE, Pause 0
    ACTION_SWAPPER, // StartLoCutscene SWAP_ACTION, Pause 0
    REFRESHER,      // StartLoCutscene REFRESH_SWAP, Pause 0
    SWAP_REFRESHER, // StartLoCutscene SWAP_REFRESH, Pause 0
    CARRIER,        // StartLoCutscene SWAP_CARRIED, Pause 0
    RESPAWNER,      // StartLoCutscene RESPAWN, Pause 5, GoToInstruction -4 (Behaviour907's loop)
    PLAYER_RESPAWNER, // StartLoCutscene RESPAWN_PLAYER, Pause 0
    PLACE_READER,   // StartLoCutscene READ_PLACE, Pause 0
    COUNTER,        // StartLoCutscene COUNT_SLOTS, Pause 0
    LOOKER,         // (xf stage 6) StartLoCutscene PLAYER_LOOK, StartLoCutscene ENTITY_LOOK, Pause 0
    SOUNDER,        // PlaySound $41, Pause 0
    TURNER,         // RotatePlayer 0, StartLoCutscene WAIT_THEN_FLAG, Pause 0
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
    c[JUMP] = BehaviourProgram::Command{"Jump", 1, 0};
    c[HIDE] = BehaviourProgram::Command{"Hide", 1, 0};
    c[SHOW] = BehaviourProgram::Command{"ShowWhenCollisionClear", 1, 0};
    c[SOUND] = BehaviourProgram::Command{"PlaySound", 2, 0};
    c[ROTATE] = BehaviourProgram::Command{"RotatePlayer", 2, 0};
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
    s[FLAGS_JUMPER] = {CUTSCENE, ANIM_FLAGS, JUMP, PAUSE, 0};
    s[JUMPER] = {JUMP, PAUSE, 0};
    s[CTRL_CALLER] = {CUTSCENE, ANIM_CTRL, PAUSE, 0};
    s[MARK_SWAPPER] = {CUTSCENE, SWAP_MARK, PAUSE, 0};
    s[SELF_SWAPPER] = {CUTSCENE, SWAP_SELF, SET_FLAG, 8, 4, PAUSE, 0};
    s[PLAYER_SWAPPER] = {CUTSCENE, SWAP_SELF_PLAYER, SET_FLAG, 8, 5, PAUSE, 0};
    s[OUT_SWAPPER] = {CUTSCENE, SWAP_SELF_OUT, SET_FLAG, 8, 6, PAUSE, 0};
    s[COPY_SWAPPER] = {CUTSCENE, SWAP_COPIES, PAUSE, 0};
    s[HIDE_SWAPPER] = {CUTSCENE, SWAP_MARK, PAUSE, 2, HIDE, PAUSE, 2, SHOW, SET_FLAG, 8, 7, PAUSE, 0};
    s[VOICE_SWAPPER] = {CUTSCENE, SWAP_VOICE, PAUSE, 0};
    s[ACTION_SWAPPER] = {CUTSCENE, SWAP_ACTION, PAUSE, 0};
    s[REFRESHER] = {CUTSCENE, REFRESH_SWAP, PAUSE, 0};
    s[SWAP_REFRESHER] = {CUTSCENE, SWAP_REFRESH, PAUSE, 0};
    s[CARRIER] = {CUTSCENE, SWAP_CARRIED, PAUSE, 0};
    s[RESPAWNER] = {CUTSCENE, RESPAWN, PAUSE, 5, GOTO, 0xFC};
    s[PLAYER_RESPAWNER] = {CUTSCENE, RESPAWN_PLAYER, PAUSE, 0};
    s[PLACE_READER] = {CUTSCENE, READ_PLACE, PAUSE, 0};
    s[COUNTER] = {CUTSCENE, COUNT_SLOTS, PAUSE, 0};
    s[LOOKER] = {CUTSCENE, PLAYER_LOOK, CUTSCENE, ENTITY_LOOK, PAUSE, 0};
    s[SOUNDER] = {SOUND, 0x41, PAUSE, 0};
    s[TURNER] = {ROTATE, 0, CUTSCENE, WAIT_THEN_FLAG, PAUSE, 0};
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
    // Cutscene343's (CSA_0157), its count byte flags 0x188-0x18F
    const std::string SCAN =
        "  - for_each_entity:\n      from: 2\n      count: 14\n      do:\n        - if: {each: {z: 0}}\n          then:\n"
        "            - respawn: each\n            - if: placed\n              then:\n"
        "                - add: {flag_number: {low: 0x188, bits: 8, value: 1}}\n              else:\n"
        "                - set: {each: {z: 0}}\n";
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
        "  - set: {self: {anim_flags: 0x01}}\n  - if: {self: {anim_flags: 0x01}}\n    then:\n      - set_flag: 0x038\n",
        "  - if: {self: {anim_ctrl: 0x01}}\n    then:\n      - set_flag: 0x039\n  - set: {self: {frame_dirty: true}}\n"
        "  - if: {self: {anim_ctrl: 0x81}}\n    then:\n      - set_flag: 0x03A\n  - set: {self: {anim_ctrl: 0x00, anim_flags: 0x24}}\n",
        "  - set: {player: {anim_ctrl: 0x8102}}\n  - set: {player: {sprite_type: 0x0E}}\n  - set: {player: {anim_flags: 0x03}}\n"
        "  - if: {player: {anim_ctrl: 0x81, sprite_graphic: 0x02, sprite_type: 0x0E, anim_flags: 0x03}}\n    then:\n"
        "      - set_flag: 0x04A\n  - wait: 1\n  - redraw\n"
        "  - if: {player: {anim_ctrl: 0x01, sprite_graphic: 0x02}}\n    then:\n      - set_flag: 0x04B\n  - wait: 1\n"
        "  - set: {player: {anim_ctrl: 0x80}}\n  - redraw\n",
        "  - if: {entity: {slot: 1, sprite_graphic: 0x02, sprite_type: 0x02}}\n    then:\n      - set_flag: 0x04C\n",
        "  - set: {self: {sprite_type: 0x0E}}\n",
        "  - set: {entity: {slot: 0, frame_dirty: true}}\n  - swap_appearance: [0, 3]\n  - if: {entity: {slot: 3, anim_ctrl: 0x81}}\n"
        "    then:\n      - set_flag: 0x040\n  - if: {entity: {slot: 0, anim_ctrl: 0x01}}\n    then:\n      - set_flag: 0x041\n"
        "  - redraw: full\n",
        "  - swap_appearance: [self, {self_plus: 2}]\n  - redraw: full\n",
        "  - swap_appearance: [self, {self_plus: 255}]\n  - set_flag: 0x042\n",
        "  - swap_appearance: [self, {self_plus: 40}]\n  - set_flag: 0x043\n",
        "  - swap_appearance: [255, 1]\n",
        "  - swap_appearance: [0, 40]\n",
        "  - swap_appearance: [0, player]\n",
        "  - swap_appearance: [2, 5]\n  - redraw: full\n",
        "  - swap_appearance: [0, 3]\n  - dialogue: 0x01C\n",
        "  - swap_appearance: [0, 3]\n  - set: {entity: {slot: 0, anim_action1: 0x01}}\n  - redraw\n"
        "  - set: {entity: {slot: 0, anim_action1: 0x00}}\n  - set_flag: 0x048\n",
        "  - set: {entity: {slot: 0, queued_action: 0x4000}}\n  - redraw\n  - swap_appearance: [0, 3]\n  - redraw\n"
        "  - set_flag: 0x049\n",
        "  - swap_appearance: [0, 3]\n  - set: {entity: {slot: 0, queued_action: 0x4000}}\n  - redraw\n  - set_flag: 0x049\n",
        "  - swap_appearance: [0, 3]\n  - set: {entity: {slot: 0, state_flags: 0x40}}\n  - redraw\n"
        "  - set: {entity: {slot: 0, state_flags: 0x00}}\n  - set_flag: 0x049\n",
        // (Cutscene343) Slots 2 and 3 off their places at Z 0, then its scan; the slot after the last read
        "  - set: {entity: {slot: 2, cell: [0x18, 0x18], z: 0, speed: 0x03}}\n  - set: {entity: {slot: 3, cell: [0x1A, 0x18], z: 0}}\n" +
            SCAN + "  - if: {entity: {slot: 5, x: 0xFF, y: 0xFF}}\n    then:\n      - set_flag: 0x050\n",
        "  - set: {entity: {slot: 2, cell: [0x18, 0x18], z: 0}}\n  - set: {entity: {slot: 3, cell: [0x1A, 0x18], z: 0}}\n"
        "  - set: {self: {hit_box_x_start: {from: {player: hit_box_x_start}}, hit_box_x_end: {from: {player: hit_box_x_end}}}}\n"
        "  - set: {self: {hit_box_y_start: {from: {player: hit_box_y_start}}, hit_box_y_end: {from: {player: hit_box_y_end}}}}\n"
        "  - set: {self: {z: {from: {player: z}}, hit_box_z_end: {from: {player: hit_box_z_end}}}}\n" +
            SCAN,
        SCAN,
        "  - wait: 1\n",
        "  - if: {entity: {slot: 3, x: 0x14, z: 32}}\n    then:\n      - set_flag: 0x052\n",
        "  - for_each_entity:\n      from: 0\n      count: 15\n      do:\n"
        "        - add: {flag_number: {low: 0x050, bits: 8, value: 1}}\n",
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
    set->cutscenes[LUA_TOSS].body = Cs::Value::List();
    set->cutscenes[LUA_TOSS].lua = "cutscene.run(" + std::to_string(TOSS) + ")\nset_flag(0x51)\n";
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

// ai: an enemy AI's tick, a function of e (ENEMY_TYPE's, with lua)
RoomEntities::Data MakeEntityData(bool lua = false, const std::string& ai = {})
{
    auto types = std::make_shared<EntityTypes>();
    (*types)[TYPE] = EntityType{"Npc", SPRITE, {}, {}, 0, {}, {}};
    (*types)[DUKE_TYPE] = EntityType{"Duke", DUKE_SPRITE, {}, {}, 0, {}, {}};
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
    auto duke = std::make_shared<SpriteSheet>(*sheet);
    duke->animation_flags = 0x25;
    // (xf stage 3) A size and height of its own, which a swap_appearance takes across
    duke->size = 10;
    duke->height = 24;
    data.sheets = [sheet, duke](uint8_t id) { return id == SPRITE ? sheet : id == DUKE_SPRITE ? duke : nullptr; };
    data.log = [](const std::string& message) { logs.push_back(message); };
    if (lua)
    {
        data.scripts = MakeLibrary();
    }
    if (!ai.empty())
    {
        (*types)[ENEMY_TYPE] = EntityType{"Enemy", SPRITE, {}, {}, 0, {}, {}};
        (*types)[ENEMY_TYPE].enemy_stats = EntityType::EnemyStats{5, 3, 0, 0, 0, 0};
        rules->enemy_stats = {0xFF, 7, 0x7F, 8};
        auto behaviours = MakeBehaviours();
        behaviours->enemy_ai_types = {ENEMY_TYPE};
        behaviours->enemy_ai_routines = {"Orc1"};
        data.behaviours = behaviours;
        auto library = ai_engine::MakeLibrary({}, {{"Orc1", "return ai.define('Orc1', {tick = function(e)\n" + ai + "\nend})\n"}});
        library->modules = data.scripts->modules;
        data.scripts = library;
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

std::shared_ptr<GameState> MakeState(uint16_t debug_mode_enable = 0xFFFF)
{
    GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, LIFE_STOCK, 0x100, 0x100};
    rules.debug_mode_enable = debug_mode_enable;
    auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 9; });
    state->max_health = state->health = 0x3FF;
    return state;
}

const EntityPosition PLAYER{20, 20, 8, 8, 0, Facing::SOUTH_WEST};
constexpr uint16_t MISSING_ROOM = 3; // (Its load fails)

struct Session
{
    std::shared_ptr<GameState> state = MakeState();
    RoomSession session;
    // ai: entity 0 is an enemy with this AI
    explicit Session(const std::vector<uint16_t>& scripts, bool cutscenes = true, bool lua = false, const std::string& ai = {})
        : session([](uint16_t index) { return index == MISSING_ROOM ? throw std::runtime_error("no room 3") : MakeRoom(index); }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData(lua, ai), state)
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
        if (!ai.empty())
        {
            room.entities.at(0).type = ENEMY_TYPE;
            room.entities.at(0).hostile = true;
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
// (set: {self: ...}, the usual way to write the caller) or a value, the caller's rotation and a
// handover refuse it; a sign's can't abandon (the sign pushes nothing for the four pops), a talk's
// can, and so can load a room before it (TalkLoadRules), which a sign's and cutscene.start's can't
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
    has(LOAD, true, "a room load inside a talk");
    CHECK_MSG(s.session.TalkCutsceneMissing(LOAD, false).empty(), s.session.TalkCutsceneMissing(LOAD, false));
    CHECK(s.session.TalkCutsceneMissing(LOAD, false, true) == "it has a room load inside a talk");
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

// Cutscenes of a test's own, from their Do bodies (index = position), and helpers
std::shared_ptr<const Cs::CutsceneSet> CutscenesOf(const std::vector<std::string>& bodies, const std::vector<std::pair<std::string, std::string>>& helpers)
{
    auto set = std::make_shared<Cs::CutsceneSet>();
    for (std::size_t k = 0; k < bodies.size(); ++k)
    {
        set->cutscenes.push_back(Cs::FromYaml("Index: " + std::to_string(k) + "\nDo:\n" + bodies[k], Cs::FileName(static_cast<int>(k))));
    }
    std::string text = "Helpers:\n";
    for (const auto& [name, body] : helpers)
    {
        text += "  " + name + ":\n    File: DA\n    After: Cutscene000\n    Do:\n" + body;
    }
    set->helpers = Cs::HelpersFromYaml(text);
    return set;
}

// A read of a player's field the session doesn't keep (it would read 0) refuses the cutscene: one it has no
// place for, one the entities alone have; one it keeps doesn't
void PlayerReads()
{
    Session s({HALT});
    s.session.SetCutscenes(CutscenesOf({"  - let: {d0: {from: {player: repeat_count}}}\n",
                                        "  - if: {player: {behav_cmd: 0x00}}\n    then:\n      - wait: 1\n",
                                        "  - let: {d0: {from: {player: action1}}}\n"},
                                       {}));
    CHECK_MSG(s.session.CutsceneMissing(0).find("the player's repeat_count (RepeatCount)") != std::string::npos, s.session.CutsceneMissing(0));
    CHECK_MSG(s.session.CutsceneMissing(1).find("the player's behav_cmd (BehavCmd)") != std::string::npos, s.session.CutsceneMissing(1));
    CHECK_MSG(s.session.CutsceneMissing(2).empty(), s.session.CutsceneMissing(2));
}

// A talk's room load (TalkRuleMissing): every path from it has to reach an abandon, with no use of the
// talker and no goto on the way. Paths, not steps in their order: a branch that abandons says nothing
// of the other, a helper's return goes back to its call and not to the talk
void TalkLoadRules()
{
    const std::string load = "  - load_room: {display: plain, lookup_warp: false}\n";
    const std::string in = "      - load_room: {display: plain, lookup_warp: false}\n"; // In a branch, or a helper's
    const std::string when = "  - if: {original_room: 5}\n    then:\n";
    const std::string back = "a return to the talk after a room load";
    struct Case
    {
        const char* name;
        std::string body;
        std::string refused; // "" if it may run
    };
    const std::vector<Case> cases = {
        {"load, abandon", load + "  - abandon\n", ""},
        {"steps between them", load + "  - set_flag: 0x050\n  - wait: 1\n  - abandon\n", ""},
        {"no abandon", load + "  - set_flag: 0x050\n", back},
        {"a return", load + "  - return\n", back},
        {"the abandon first", "  - abandon\n" + load, ""},
        {"the talker before it", "  - set: {talker: {facing: NE}}\n" + load + "  - abandon\n", ""},
        {"the talker after it", load + "  - set: {talker: {facing: NE}}\n  - abandon\n", "the talker after a room load"},
        {"the talker after its abandon", load + "  - abandon\n  - set: {talker: {facing: NE}}\n", "the talker after a room load"},
        {"one branch loads, the other abandons", when + in + "    else:\n      - abandon\n  - set_flag: 0x050\n", back},
        {"one branch loads, both abandon after", when + in + "  - abandon\n", ""},
        {"one branch returns before the load", when + "      - return\n" + load + "  - abandon\n", ""},
        {"one branch returns after the load", load + when + "      - return\n  - abandon\n", back},
        {"a helper loads, no abandon", "  - call: {helper: reload}\n", back},
        {"a helper loads, an abandon", "  - call: {helper: reload}\n  - abandon\n", ""},
        {"the second call of a helper not abandoned",
         when + "      - call: {helper: reload}\n      - abandon\n    else:\n      - call: {helper: reload}\n", back},
        {"both calls abandoned",
         when + "      - call: {helper: reload}\n      - abandon\n    else:\n      - call: {helper: reload}\n      - abandon\n", ""},
        {"a helper's return after its load", "  - call: {helper: reload_return}\n  - abandon\n", ""},
        {"a helper's early return after its load, no abandon", "  - call: {helper: reload_maybe}\n  - set_flag: 0x050\n", back},
        {"a helper that may return before its abandon", "  - call: {helper: abandon_maybe}\n" + load, back},
        {"a goto after it", load + "  - goto: {helper: abandoner}\n", "a goto after a room load"},
        {"a goto to a load with no abandon", "  - goto: {helper: reload}\n", back},
        {"a goto to a load with its abandon", "  - goto: Cutscene000\n", ""},
        {"a label after the abandon, from a goto before the load",
         when + "      - goto: {cutscene: Cutscene022, at: tail}\n" + load + "  - abandon\n  - return\n  - label: tail\n" + load, back},
        {"a loop's second round", "  - repeat:\n      count: 2\n      do:\n        - set: {talker: {facing: NE}}\n"
                                  "        - load_room: {display: plain, lookup_warp: false}\n  - abandon\n", "the talker after a room load"},
        {"a loop that may have no round", load + "  - for_each_entity:\n      from: 0\n      count: 2\n      do:\n        - abandon\n", back},
        {"a goto after the load and its abandon", load + "  - abandon\n  - goto: {cutscene: Cutscene025, at: tail}\n  - label: tail\n"
                                                  "  - set: {talker: {facing: NE}}\n", "a goto after a room load"},
        {"a goto after an abandon alone", "  - abandon\n  - goto: {cutscene: Cutscene026, at: tail}\n  - label: tail\n  - wait: 1\n", ""},
        {"a loop's one abandon", load + "  - repeat:\n      count: 1\n      do:\n        - abandon\n", ""},
    };
    std::vector<std::string> bodies;
    for (const Case& c : cases)
    {
        bodies.push_back(c.body);
    }
    Session s({HALT}, false);
    s.session.SetCutscenes(CutscenesOf(bodies, {{"reload", in},
                                                {"reload_return", in + "      - return\n"},
                                                {"reload_maybe", "      - if: {original_room: 5}\n        then:\n    "
                                                                     + in + "          - return\n"},
                                                {"abandon_maybe", "      - if: {original_room: 5}\n        then:\n          - return\n"
                                                                  "      - abandon\n"},
                                                {"abandoner", "      - abandon\n"}}));
    for (std::size_t k = 0; k < cases.size(); ++k)
    {
        const std::string why = s.session.TalkRuleMissing(static_cast<uint16_t>(k), false, false);
        const std::string& expected = cases[k].refused;
        CHECK_MSG(expected.empty() ? why.empty() : why.find(expected) != std::string::npos, std::string(cases[k].name) + ": '" + why + "'");
    }
    CHECK(s.session.TalkRuleMissing(static_cast<uint16_t>(cases.size()), false, false).empty());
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

// for_each_entity stops at the list's end (CSA_010C's, CSA_0157's and CSA_0158's bmi on the slot's X):
// the slot after the room's last entity ($FFFF, as the room's load ends the table), or an earlier end
// made at run time
void EachToTheEnd()
{
    for (const bool ended : {false, true})
    {
        Session s({COUNTER, HALT, HALT, HALT});
        if (ended)
        {
            s.session.EndSpriteList(2);
        }
        s.Tick();
        CHECK(!s.session.InCutscene());
        int count = 0;
        for (uint16_t bit = 0; bit < 8; ++bit)
        {
            count |= s.Flag(static_cast<uint16_t>(0x50 + bit)) ? 1 << bit : 0;
        }
        CHECK_EQ(count, ended ? 2 : 4);
    }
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
    dialogue::TextPad given; // The pad of the last Step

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
        given = pad;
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
    Talking t({LEFTER});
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
    // The talk's frame is gone with the talk: a behaviour's cutscene after it records in the tick's events
    t.RunCutscene();
    CHECK_EQ(frame.texts.size(), 1u);
    CHECK(t.texts.size() == 1 && t.texts[0].string_id == SAID && t.Balanced());
}

// A talk whose script queues a cutscene that loads a room (Cutscene210's shape), from the A press on.
// The player at (20, 20) facing north-east; the talker, facing south-east, in front of them
struct RoomTalk
{
    static constexpr int LOAD_FRAMES = 5;
    enum : uint16_t { ASKED_LOAD, SILENT_LOAD, FAILED_LOAD, FAULTED_LOAD, CHARACTERS,
                      SPEAKER = CHARACTERS }; // (A string, and no cutscene)
    uint16_t character = 0; // The talker's, each queueing the cutscene of its number
    std::shared_ptr<GameState> state = MakeState();
    ScriptBox box;
    std::vector<bool> running;
    std::vector<std::pair<uint16_t, bool>> ended; // The ticks' cutscene_ended
    bool lua = false;
    RoomSession session{[](uint16_t index) { return Room(index, false); }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, EntityData(), state};

    explicit RoomTalk(bool with_lua = false)
        : lua(with_lua)
    {
        const std::string load = "  - call: {helper: reload}\n  - abandon\n";
        session.SetCutscenes(CutscenesOf({"  - dialogue: 0x01B\n  - set: {room: 2}\n  - set: {player: {cell: [0x12, 0x12]}}\n" + load,
                                          "  - set: {room: 2}\n  - set: {player: {cell: [0x12, 0x12]}}\n" + load, "  - set: {room: 3}\n" + load,
                                          // (A dialogue past the table: a fault as it runs)
                                          "  - let: {d0: 0x0040}\n  - set: {room: 2}\n  - call: {helper: reload}\n  - dialogue: {local: d0}\n  - abandon\n"},
                                         {{"reload", "      - load_room: {display: plain, lookup_warp: false}\n"}}));
        auto dialogue = std::make_shared<D::DialogueData>(*MakeDialogue(true)); // (Every entry runs: FAULTED_LOAD names any)
        for (uint16_t k = 0; k < CHARACTERS; ++k)
        {
            D::Word queue;
            queue.kind = D::Word::Kind::CUTSCENE;
            queue.value = k;
            queue.clear = queue.end = true;
            dialogue->characters.push_back(D::Action::Script(static_cast<uint16_t>(dialogue->script.size())));
            dialogue->script.push_back(queue);
        }
        dialogue->characters.push_back(D::Action::Script(0)); // SPEAKER's
        session.SetDialogue(dialogue, dialogue::GainItemRules{}, {});
        session.SetScriptText(&box, [this](bool on) { running.push_back(on); });
        session.SetLoadFrames(LOAD_FRAMES);
    }
    RoomEntities::Data EntityData()
    {
        RoomEntities::Data data = MakeEntityData(lua);
        ActionRules rules;
        rules.probe.steps = {-1, 1, 1, -1};
        rules.probe.inset = 3;
        rules.probe.reach = 2;
        rules.probe.talk_reach = 4;
        rules.talk.counter_floor = 0x0E;
        rules.signs.first = {0x11, 0x1E};
        rules.signs.last = {0x18, 0x25};
        rules.chest.graphic = 0x24;
        data.actions = std::make_shared<const ActionRules>(rules);
        data.room_characters = [this](uint16_t) { return std::optional(std::vector<uint16_t>{character}); };
        return data;
    }
    // ROOM's entity 0 is the talker; OTHER_ROOM's stands in its slot, facing north-east
    static RoomGraphics Room(uint16_t index, bool stands)
    {
        if (index == MISSING_ROOM)
        {
            throw std::runtime_error("no room 3");
        }
        RoomGraphics room = MakeRoom(index);
        RoomEntity entity = index == ROOM ? MakeEntity(20, 19, HALT) : MakeEntity(26, 26, HALT);
        entity.position.facing = index == ROOM ? Facing::SOUTH_EAST : Facing::NORTH_EAST;
        entity.has_dialogue = true;
        entity.no_rotate = stands;
        room.entities.push_back(entity);
        return room;
    }
    // The room entered, and character spoken to with pad (its A)
    void Talk(uint16_t who, Joypad pad, bool stands = false)
    {
        character = who;
        ended.clear();
        session.Enter(Room(ROOM, stands), EntityPosition{20, 20, 8, 8, 0, Facing::NORTH_EAST});
        session.OnTick({});
        pad.a = true;
        Tick(pad);
    }
    void Tick(const Joypad& pad = {})
    {
        session.OnTick(pad);
        if (session.GetEvents().cutscene_ended)
        {
            ended.push_back(*session.GetEvents().cutscene_ended);
        }
    }
    uint8_t Facing0() const { return session.GetBodies().at(1).facing & SpriteBody::FACING_MASK; }
    // Ticks until the new room, then until the talk is over: how many the load held
    int RunLoad()
    {
        for (int k = 0; k < 100 && session.GetRoomIndex() == ROOM; ++k)
        {
            Tick();
        }
        int held = 0;
        while (session.IsMidFrame() && held < 100)
        {
            Tick();
            ++held;
        }
        return held;
    }
};

void TalkRoomLoad()
{
    logs.clear();
    RoomTalk t;
    using Ended = std::vector<std::pair<uint16_t, bool>>;
    // Its cutscene's prompt answered with A and Right held on its poll alone: the pad of :32 is that
    // read, unmasked, on the tick the load's frames are over
    t.Talk(RoomTalk::ASKED_LOAD, {});
    CHECK(t.session.IsMidFrame() && t.session.GetActions().TalkingEntity() == 1);
    CHECK_EQ(t.Facing0(), SpriteBody::FACING_SW); // Turned to the player
    CHECK_EQ(t.session.GetActions().SwordButtonMask(), 0x60);
    for (int k = 0; k < 50 && (t.box.queue.empty() || t.box.queue.front().op != ScriptBox::Op::PROMPT); ++k)
    {
        t.Tick();
    }
    Joypad a_right;
    a_right.a = a_right.right = true;
    t.Tick(a_right);
    CHECK(t.box.LastPad() && t.box.LastPad()->right);
    CHECK(t.session.GetRoomIndex() == ROOM && t.ended.empty());
    CHECK_EQ(t.RunLoad(), RoomTalk::LOAD_FRAMES);
    CHECK_EQ(t.session.GetRoomIndex(), OTHER_ROOM);
    CHECK((t.ended == Ended{{RoomTalk::ASKED_LOAD, true}}));
    CHECK(t.running.size() % 2 == 0 && !t.running.back());
    CHECK(!t.session.GetCutsceneId() && t.session.GetActions().Sequence().Empty());
    CHECK_EQ(t.session.GetActions().SwordButtonMask(), 0);
    CHECK_EQ(t.session.GetPlayer().GetControls() & 0x0F, 0x08); // CTRLBF_RIGHT
    const EntityPosition moved = t.session.GetPlayer().GetPosition();
    CHECK_MSG(moved.x != 0x12 || moved.y != 0x12 || moved.sub_x != 8 || moved.sub_y != 8,
              "the player moved on the tick the talk ended: " + std::to_string(moved.x) + "," + std::to_string(moved.y));
    CHECK_EQ(t.Facing0(), SpriteBody::FACING_NE); // The new room's slot 0 not turned back as the talker
    t.Tick();
    CHECK(!t.session.IsMidFrame());
    // No text reads the pad: :26's own read, the press's, unmasked (and the read of the talk before
    // forgotten as this one starts)
    Joypad left;
    left.left = true;
    t.Talk(RoomTalk::SILENT_LOAD, left);
    CHECK_EQ(t.session.GetPlayer().GetControls() & 0x0F, 0); // Masked while the talk lasts
    CHECK_EQ(t.RunLoad(), RoomTalk::LOAD_FRAMES);
    CHECK((t.ended == Ended{{RoomTalk::SILENT_LOAD, true}}));
    CHECK_EQ(t.session.GetPlayer().GetControls() & 0x0F, 0x04); // CTRLBF_LEFT
    CHECK_EQ(t.session.GetActions().SwordButtonMask(), 0);
    // A cutscene that faults after its load: the room it left is gone, so the talk ends all the same
    logs.clear();
    t.Talk(RoomTalk::FAULTED_LOAD, left);
    CHECK_EQ(t.RunLoad(), RoomTalk::LOAD_FRAMES + 1); // (The dialogue's flush, before it)
    CHECK((t.ended == Ended{{RoomTalk::FAULTED_LOAD, true}}));
    CHECK_EQ(CountLogs("its room load has ended the talk"), 1u);
    CHECK_EQ(t.session.GetPlayer().GetControls() & 0x0F, 0x04);
    CHECK_EQ(t.session.GetActions().SwordButtonMask(), 0);
    CHECK_EQ(t.Facing0(), SpriteBody::FACING_NE);
    // A load that fails, in the talk's later frames or (a talker that doesn't turn) in the press's own:
    // nothing left to run, and nothing of the talk runs on the room that's gone
    for (const bool stands : {false, true})
    {
        t.Talk(RoomTalk::FAILED_LOAD, {}, stands);
        CHECK_EQ(t.session.GetRoom().has_value(), !stands);
        for (int k = 0; k < 10 && t.session.GetRoom(); ++k)
        {
            t.Tick();
        }
        CHECK(!t.session.GetRoom() && t.session.GetEvents().error == std::optional<std::string>("no room 3"));
        CHECK(!t.session.GetCutsceneId() && !t.session.InCutscene() && !t.session.IsMidFrame());
        CHECK(t.session.GetActions().Sequence().Empty());
        CHECK(t.running.size() % 2 == 0 && !t.running.back());
        t.Tick();
        t.Tick();
        CHECK(!t.session.GetRoom() && t.ended.empty());
    }
}

// A Lua body reaches a load past the check, by cutscene.run of a steps' cutscene: from a talk it ends
// the talk as the steps' own does; from a sign's too, where the game would crash (logged); from
// cutscene.start's there's no talk to end
void TalkLuaLoad()
{
    enum class From { TALK, SIGN, START };
    for (const From from : {From::TALK, From::SIGN, From::START})
    {
        logs.clear();
        Session s({HALT}, false, true);
        auto set = std::make_shared<Cs::CutsceneSet>(*MakeCutscenes());
        set->cutscenes[QUEUED].lua = "cutscene.run(" + std::to_string(LOAD) + ")\n";
        s.session.SetCutscenes(set);
        int abandoned = 0;
        const std::function<void()> abandon = [&abandoned]() { ++abandoned; };
        std::string why;
        ActionScripts::Run run = s.session.TalkCutscene(QUEUED, from == From::SIGN, from == From::START ? std::function<void()>{} : abandon,
                                                        why, from == From::START);
        CHECK_MSG(static_cast<bool>(run), why);
        ActionSequence::Frame frame;
        int frames = 0;
        while (run && run(Joypad{}, frame) && frames < 50)
        {
            ++frames;
        }
        CHECK_EQ(s.session.GetRoomIndex(), OTHER_ROOM);
        CHECK(!s.session.GetCutsceneId());
        CHECK_EQ(abandoned, from == From::START ? 0 : 1);
        CHECK_EQ(CountLogs("from a sign's talk"), from == From::SIGN ? 1u : 0u);
        // The steps' own, checked before anything of it runs
        CHECK(static_cast<bool>(s.session.TalkCutscene(LOAD, false, abandon, why)) && why.empty());
        CHECK(!s.session.TalkCutscene(LOAD, true, abandon, why) && !why.empty());
        CHECK(!s.session.TalkCutscene(LOAD, false, {}, why, true) && !why.empty());
    }
}

// The printer's hold where the cutscene goes on without its box, or the box without its cutscene: a
// behaviour's cutscene whose room load fails after its dialogue (the cutscene over, the hold let go);
// a new textbox set mid-cutscene (the session's to step too, until the cutscene's end)
void BoxHandOver()
{
    logs.clear();
    Talking f({WAITER});
    f.s.session.SetCutscenes(CutscenesOf({"  - dialogue: 0x01C\n  - set: {room: 3}\n  - load_room: {display: plain, lookup_warp: false}\n"}, {}));
    f.RunCutscene();
    CHECK(f.box.printed == std::vector<uint16_t>{SAID});
    CHECK(!f.s.session.GetRoom() && f.s.session.GetEvents().error == std::optional<std::string>("no room 3"));
    CHECK(!f.s.session.InCutscene() && !f.s.session.GetCutsceneId());
    CHECK(f.running == (std::vector<bool>{true, false}));
    Talking n({WAITER});
    n.Tick();
    CHECK(n.s.session.InCutscene() && n.running == std::vector<bool>{true});
    ScriptBox other;
    std::vector<bool> other_running;
    n.s.session.SetScriptText(&other, [&other_running](bool on) { other_running.push_back(on); });
    CHECK(other_running == std::vector<bool>{true});
    n.RunCutscene();
    CHECK(!n.s.session.InCutscene() && other_running == (std::vector<bool>{true, false}));
}

// The menu opened (Start, its fade out) and closed with `held` held, and held on until the frame that
// opened it is over
void CloseMenuHolding(RoomSession& session, const Joypad& held)
{
    Joypad start;
    start.start = true;
    session.OnTick(start);
    for (int k = 0; k < 40 && !session.InMenu(); ++k)
    {
        session.OnTick({}); // (The fade out)
    }
    CHECK(session.InMenu());
    session.CloseMenu();
    for (int k = 0; k < 100 && session.IsBusy() && !session.InCutscene(); ++k)
    {
        session.OnTick(held);
    }
}

// The pad the texts read is the hardware's (UpdateControllerInputs): a button held since the menu's
// close, which the frame's own code doesn't take until it's let go, answers a cutscene's prompt (a
// behaviour's and a talk's) and is in a talk's reads
void HeldSinceTheMenu()
{
    logs.clear();
    Joypad a;
    a.a = true;
    Talking t({ASKER});
    CloseMenuHolding(t.s.session, a);
    CHECK(!t.s.session.InMenu());
    t.RunCutscene(a, 20);
    CHECK(!t.s.session.InCutscene() && t.s.Flag(14));
    CHECK(t.box.printed == (std::vector<uint16_t>{ASKED, SAID}));
    Talking q({HALT});
    CloseMenuHolding(q.s.session, a);
    q.Tick(1, a);
    CHECK_EQ(q.s.session.GetPlayer().GetControls(), 0); // (The frame's own: masked)
    std::string why;
    ActionScripts::Run run = q.s.session.TalkCutscene(ASK, false, {}, why);
    CHECK_MSG(static_cast<bool>(run), why);
    ActionSequence::Frame frame;
    int frames = 0;
    while (run && run(Joypad{}, frame) && frames < 20)
    {
        ++frames;
    }
    CHECK(frames < 20 && q.s.Flag(14));
    // A talk's own text: A pressed with B held since the menu
    RoomTalk r;
    r.character = RoomTalk::SPEAKER;
    r.session.Enter(RoomTalk::Room(ROOM, true), EntityPosition{20, 20, 8, 8, 0, Facing::NORTH_EAST});
    r.session.OnTick({});
    Joypad b;
    b.b = true;
    CloseMenuHolding(r.session, b);
    r.session.OnTick(b); // (The rest of the frame that opened the menu)
    Joypad both = b;
    both.a = true;
    r.Tick(both);
    CHECK(r.session.IsMidFrame() && r.session.GetActions().TalkingEntity() == 1);
    r.Tick(both);
    CHECK(r.box.Busy() && r.box.given.a && r.box.given.b);
}

// Start held since before a cutscene's end opens the menu on the next frame (CheckForMenuOpen's tst.b
// of g_Controller1State: held is enough); held since the menu's close, it doesn't until let go
void StartHeldThrough()
{
    Talking t({WAITER});
    Joypad start;
    start.start = true;
    t.Tick();
    CHECK(t.s.session.InCutscene());
    t.Tick(1, start);
    for (int k = 0; k < 20 && t.s.session.InCutscene(); ++k)
    {
        CHECK(!t.s.session.GetEvents().menu_requested);
        t.Tick(1, start);
    }
    CHECK(!t.s.session.InCutscene() && !t.s.session.GetEvents().menu_requested);
    t.Tick(1, start);
    CHECK(t.s.session.GetEvents().menu_requested);
    Talking c({HALT});
    CloseMenuHolding(c.s.session, start);
    c.Tick(3, start);
    CHECK(!c.s.session.GetEvents().menu_requested && !c.s.session.IsBusy());
    c.Tick();
    c.Tick(1, start);
    CHECK(c.s.session.GetEvents().menu_requested);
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

// A cutscene inside an enemy AI's tick, in another entity's script: entity 0's AI ticks entity 2's.
// Entity 1 (AFTER: a Pause) shows who ran after it
void InsideAi()
{
    const std::string ai = "if e.ai_state ~= 0 then return end\ne.ai_state = 1\nentity(2):on_tick()\ne.ai_state = 2";
    const auto ai_state = [](const Session& s) { return static_cast<int>(s.session.GetBodies().at(1).ai_state); };
    logs.clear();
    Session s({HALT, AFTER, WAITER}, true, true, ai);
    s.Tick(3);
    CHECK(s.session.InCutscene());
    CHECK_EQ(ai_state(s), 1);
    CHECK_EQ(s.State(1).param, 2);
    CHECK_EQ(CountLogs("Lua: start " + std::to_string(WAIT_THEN_FLAG) + " 2"), 1u);
    s.Tick();
    CHECK(!s.session.InCutscene());
    CHECK(s.Flag(8) && s.Flag(9));
    CHECK_EQ(ai_state(s), 2);
    CHECK_EQ(s.State(1).param, 1);
    // The fault: entity 2's script stops, the AI's tick ends at its on_tick, entity 1 runs
    Session f({HALT, AFTER, LUA_FAULTER}, true, true, ai);
    f.Tick();
    CHECK(f.session.InCutscene() && f.Flag(22));
    CHECK_EQ(f.State(1).param, 2);
    f.Tick();
    CHECK(!f.session.InCutscene());
    CHECK(f.State(2).stopped == Stop::FAULT && !f.Flag(25));
    CHECK(f.State(0).stopped == Stop::NONE);
    CHECK_EQ(ai_state(f), 1);
    CHECK_EQ(f.State(1).param, 1);
    f.Tick(2);
    CHECK(f.Flag(10));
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
    std::string why;
    const auto runs = dialogue::MakeCureRuns({}, why);
    CHECK(runs.has_value());
    const auto at = [&](int steps) { return RunColours(base, *runs, steps, 0); };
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

// A script with one set piece as LEFT_UP's dialogue, by rules, from the tick before the set piece's
// first frame
struct PieceTalk
{
    Talking t{{LEFTER}};
    const PaletteLine room_line;
    const std::array<uint16_t, 16> room_colours = room_line.words;
    PaletteLine player_colours;
    PieceTalk(D::Statement::Kind kind, const D::Rules& rules) : PieceTalk(std::vector<D::Statement>{Statement(kind)}, rules, PaletteLine{}) {}
    // Likewise with these statements, in a room of this palette line
    PieceTalk(std::vector<D::Statement> pieces, const D::Rules& rules, const PaletteLine& line) : room_line(line)
    {
        RoomGraphics room = MakeRoom(ROOM);
        room.palette = line;
        room.entities.push_back(MakeEntity(14, 14, LEFTER));
        t.s.session.Enter(std::move(room), PLAYER);
        auto d = std::make_shared<D::DialogueData>(*MakeDialogue(true));
        d->rules = rules;
        d->cutscenes[0x1C] = D::Action::Jump("Piece");
        pieces.push_back(Statement(D::Statement::Kind::RETURN));
        d->cutscene_functions.push_back(D::Function{"Piece", pieces, "", std::nullopt});
        t.s.session.SetDialogue(d, dialogue::GainItemRules{}, {});
        player_colours.words[3] = 0x246;
    }
    std::optional<PaletteLine> Player() const { return t.s.session.GetPlayerPaletteFx(player_colours); }
};

// SpellBook in a session: its frames hold the game, the room's colours its runs' each frame, the
// ripple from frame 17 to 976, all of it put back on 993, the player's own colours untouched, the
// random numbers too
void SpellBook()
{
    logs.clear();
    PieceTalk p(D::Statement::Kind::SPELLBOOK, D::Rules{});
    RoomSession& session = p.t.s.session;
    CHECK_MSG(session.CutsceneMissing(LEFT_UP).empty(), session.CutsceneMissing(LEFT_UP));
    std::string why;
    SineTable sine;
    for (std::size_t angle = 0; angle < SineTable::STEPS; ++angle)
    {
        sine.values[angle] = static_cast<int16_t>(VisualEffect::Sine(static_cast<int>(angle)));
    }
    const auto effect = dialogue::SpellBookEffect::Make({}, sine, why);
    CHECK(effect.has_value());
    p.t.Tick(); // The cutscene's flush (the dialogue's)
    int colours_wrong = 0, waves_wrong = 0, held = 0;
    for (int frame = 0; frame < effect->Frames(); ++frame)
    {
        p.t.Tick();
        held += session.InCutscene();
        colours_wrong += session.GetPalette().words != effect->Colours(frame, 0, p.room_colours);
        colours_wrong += p.Player().has_value();
        const auto& wave = session.GetScreenWave();
        waves_wrong += wave.has_value() != effect->Rippling(frame);
        waves_wrong += wave && (wave->frame != frame || wave->effect->Buffer() != effect->Buffer());
    }
    CHECK_EQ(held, 994);
    CHECK_EQ(colours_wrong, 0);
    CHECK_EQ(waves_wrong, 0);
    CHECK(!p.t.s.Flag(0x25));
    p.t.Tick();
    CHECK(!session.InCutscene() && p.t.s.Flag(0x25));
    CHECK(session.GetPalette() == p.room_line && !session.GetScreenWave());
}

// Its last frame puts the colours back (_restoreVDPState), wherever a way down of fewer steps left them
void SpellBookRestores()
{
    logs.clear();
    D::Rules rules;
    rules.spell_book.pulse.lines = rules.spell_book.settle.lines = 5;
    rules.spell_book.frames = 3;
    rules.spell_book.settle.steps = 2;
    PieceTalk p(D::Statement::Kind::SPELLBOOK, rules);
    RoomSession& session = p.t.s.session;
    p.t.Tick(1 + 24); // The flush, the save's frame, 8 steps of 2 frames, 3 of the ripple, 2 steps of 2
    CHECK(session.GetPalette() != p.room_line && p.Player() && p.Player()->words[3] == 0x84C); // ($A4E less two steps)
    p.t.Tick();
    CHECK(session.InCutscene() && session.GetPalette() == p.room_line && !p.Player());
    p.t.Tick();
    CHECK(!session.InCutscene());
}

// Left from outside while it ripples: no wave, and no flash, is left behind
void SpellBookDropped()
{
    logs.clear();
    D::Rules rules;
    rules.spell_book.pulse.lines = rules.spell_book.settle.lines = 5; // (On the player's line too)
    PieceTalk p(D::Statement::Kind::SPELLBOOK, rules);
    RoomSession& session = p.t.s.session;
    p.t.Tick(1 + 200);
    CHECK(session.GetScreenWave().has_value());
    const auto lit = p.Player();
    CHECK(lit && lit->words[3] == 0xA4E);
    session.Enter(MakeRoom(ROOM), PLAYER);
    CHECK(!session.GetScreenWave());
    CHECK(!p.Player());
    CHECK(session.GetPalette() == p.room_line);
    CHECK(session.GetEvents().player_palette_changed); // The player's colours are to be put back
    session.Enter(MakeRoom(ROOM), PLAYER);
    CHECK(!session.GetEvents().player_palette_changed); // (Nothing was cut short)
}

// The cure's flash by the data's values: another sleep, number of steps and lines; and rules the
// engine can't show leave the capability out
void PieceRules()
{
    logs.clear();
    for (const int lines : {5, 1})
    {
        D::Rules rules;
        rules.cure_palette.sleep = 2;
        rules.cure_palette.steps = 3;
        rules.cure_palette.lines = lines;
        rules.cure_palette.first = {2, 0, 0};
        PieceTalk p(D::Statement::Kind::CURE_PALETTE, rules);
        RoomSession& session = p.t.s.session;
        p.t.Tick(1 + 1 + 1); // The flush, _saveVDPState's frame, the first step
        CHECK_EQ(session.GetPalette().words[5], static_cast<uint16_t>(p.room_colours[5] + 2));
        CHECK_EQ(p.Player().has_value(), lines == 5);
        CHECK(!p.Player() || p.Player()->words[3] == 0x248);
        p.t.Tick(2);
        CHECK_EQ(session.GetPalette().words[5], static_cast<uint16_t>(p.room_colours[5] + 2));
        p.t.Tick(1);
        CHECK_EQ(session.GetPalette().words[5], static_cast<uint16_t>(p.room_colours[5] + 4));
        // 1 + 3 runs of 3 steps of 3 frames + 1, the save's 4 ahead of here done: on the last, put back
        p.t.Tick(29 - 5);
        CHECK(session.InCutscene() && session.GetPalette() == p.room_line && !p.Player());
        p.t.Tick();
        CHECK(!session.InCutscene());
    }
    CHECK_EQ(CountLogs("isn't run"), 0u);
    D::Rules unshown;
    unshown.cure_palette.lines = 2;
    unshown.spell_book.pulse.lines = 8;
    PieceTalk cure(D::Statement::Kind::CURE_PALETTE, unshown);
    CHECK_EQ(CountLogs("the church's cure isn't run"), 1u);
    CHECK_EQ(CountLogs("the Spell Book isn't run"), 1u);
    CHECK_MSG(cure.t.s.session.CutsceneMissing(LEFT_UP).find("needs cure_palette") != std::string::npos,
              cure.t.s.session.CutsceneMissing(LEFT_UP));
    PieceTalk book(D::Statement::Kind::SPELLBOOK, unshown);
    CHECK_MSG(book.t.s.session.CutsceneMissing(LEFT_UP).find("needs spellbook") != std::string::npos,
              book.t.s.session.CutsceneMissing(LEFT_UP));
}

// (T4) The set pieces' tone beside a line's words: on every frame it shows each display colour of the
// room's line (1 to 14) as the piece leaves that word, and the own colours stay as the files gave them;
// colours 0 and 15 never change (_palIterate); the player's line likewise where the piece runs on it, and
// whoever draws them is told on each frame that it changes (Events::player_palette_changed), only then.
// The same room without own colours has the same words, frames, counts and random numbers all the way.
void PieceTones()
{
    logs.clear();
    constexpr int OWN = 70;
    PaletteLine line;
    for (std::size_t i = 0; i < line.words.size(); ++i)
    {
        line.words[i] = static_cast<uint16_t>((i * 2 % 16) | ((i * 6) % 16 & 0xE) << 4 | ((i * 10) % 16 & 0xE) << 8);
    }
    line.words[0] = 0x002;
    line.words[15] = 0x0EE;
    line.own.Set(OWN, 0x649BF280u);
    PaletteLine plain = line;
    plain.own = {};
    PaletteLine player = line;
    std::reverse(player.words.begin(), player.words.end());
    D::Rules rules;
    rules.spell_book.frames = 3;
    D::Statement darken = Statement(D::Statement::Kind::NO_MONEY), brighten = darken;
    darken.flag = true;
    brighten.flag = false;
    struct Piece
    {
        const char* name;
        std::vector<D::Statement> statements;
        int lines; // The runs' (the shop's steps have the room's alone)
    };
    for (const Piece& piece : {Piece{"no money", {darken, brighten}, 1},
                               Piece{"the cure", {Statement(D::Statement::Kind::CURE_PALETTE)}, 5},
                               Piece{"the cure of the player's line", {Statement(D::Statement::Kind::CURE_PALETTE)}, 4},
                               Piece{"the cure of the room's line", {Statement(D::Statement::Kind::CURE_PALETTE)}, 1},
                               Piece{"the Spell Book", {Statement(D::Statement::Kind::SPELLBOOK)}, 5}})
    {
        const std::string name = piece.name;
        rules.cure_palette.lines = rules.spell_book.pulse.lines = rules.spell_book.settle.lines = piece.lines;
        PieceTalk own(piece.statements, rules, line), without(piece.statements, rules, plain);
        RoomSession &session = own.t.s.session, &other = without.t.s.session;
        int frames = 0, moved = 0, player_moved = 0, wrong = 0, fixed = 0, own_wrong = 0, differ = 0, untold = 0, told = 0;
        std::optional<PaletteLine> player_shown;
        const auto shows = [&](const PaletteLine& shown, const PaletteLine& from)
        {
            fixed += shown.words[0] != from.words[0] || shown.words[15] != from.words[15];
            own_wrong += shown.own != from.own;
            for (std::size_t i = 1; i < 15; ++i)
            {
                wrong += ToneRgb(GenesisToRgb(from.words[i]), shown.tone) != GenesisToRgb(shown.words[i]);
            }
            return shown.words != from.words && !shown.tone.Identity();
        };
        do
        {
            own.t.Tick();
            without.t.Tick();
            ++frames;
            moved += shows(session.GetPalette(), line);
            if (const auto flashed = session.GetPlayerPaletteFx(player))
            {
                player_moved += shows(*flashed, player);
            }
            const auto player_now = session.GetPlayerPaletteFx(player);
            untold += player_now != player_shown && !session.GetEvents().player_palette_changed;
            told += session.GetEvents().player_palette_changed;
            player_shown = player_now;
            differ += session.GetPalette().words != other.GetPalette().words || session.InCutscene() != other.InCutscene() ||
                      session.GetPalette().tone != other.GetPalette().tone || session.GetFrameCounter() != other.GetFrameCounter() ||
                      session.GetRandom().GetSeed() != other.GetRandom().GetSeed() ||
                      session.IsRestoringPalette0() != other.IsRestoringPalette0() ||
                      session.GetEvents().palette_changed != other.GetEvents().palette_changed;
        } while (session.InCutscene() && frames < 500);
        CHECK_MSG(frames > 20 && frames < 500, name + " ran " + std::to_string(frames) + " frames");
        CHECK_MSG((moved > 10) == ((piece.lines & 1) != 0), name + " moved the room's line on " + std::to_string(moved) + " frames");
        CHECK_MSG((player_moved > 10) == ((piece.lines & 4) != 0), name + " moved the player's on " + std::to_string(player_moved));
        CHECK_MSG(untold == 0, name + ": the player's colours changed on " + std::to_string(untold) + " frames with nobody told");
        CHECK_MSG((told > 0) == ((piece.lines & 4) != 0), name + ": told of the player's colours on " + std::to_string(told) + " frames");
        CHECK_MSG(wrong == 0, name + ": " + std::to_string(wrong) + " colours the tone shows otherwise than the words");
        CHECK_MSG(fixed == 0, name + ": colours 0 and 15 stay");
        CHECK_MSG(own_wrong == 0, name + ": the own colours stay as given");
        CHECK_MSG(differ == 0, name + ": " + std::to_string(differ) + " frames differ without own colours");
        CHECK_MSG(session.GetPalette() == line && !session.GetPlayerPaletteFx(player), name + ": all put back");
    }
}

// (S5) An item with a post-use of steps, run as main runs it (CUTSCENE_DIALOGUE set with the dialogue
// scripts)
std::shared_ptr<items::ItemUseProgram> PostProgram(int item, const std::string& steps)
{
    namespace IU = Landstalker::ItemUse;
    const std::string id = std::to_string(item);
    const std::map<std::string, std::string> files{{IU::MODULE_FILE, "NothingHappened: 0x16\n"},
                                                   {std::string(IU::FOLDER) + "/Item0" + id + ".yaml",
                                                    "Index: " + id + "\nPre:\n  Do:\n    - succeed: post\nPost:\n  Do:\n" + steps}};
    auto program = std::make_shared<items::ItemUseProgram>();
    program->data = std::make_shared<IU::ItemUseData>(IU::AllFromYaml(files, IU::RoomNames::Numbered(1000)));
    program->capabilities = items::EngineCapabilities();
    program->capabilities.set(static_cast<std::size_t>(items::Capability::CUTSCENE_DIALOGUE));
    return program;
}

// Item 54 with a post-use of the cutscene dialogue `id` then flag $30 (the Short Cake's shape)
std::shared_ptr<items::ItemUseProgram> PostDialogueProgram(uint16_t id)
{
    return PostProgram(54, "    - dialogue: " + std::to_string(id) + "\n    - set_flag: 0x30\n");
}

// The menu opened (Start, its fade out), item 54's post-use armed (as UseItem leaves g_ItemBeingUsed) and the menu
// closed; then ticks with no buttons until the box waits in a prompt (prompt) or the pass is over
// (its flag set): whether it got there
bool PostUse(Talking& t, uint16_t id, bool prompt)
{
    t.s.session.SetItemUse(PostDialogueProgram(id));
    Joypad start;
    start.start = true;
    t.Tick(1, start);
    for (int k = 0; k < 40 && !t.s.session.InMenu(); ++k)
    {
        t.Tick(); // (The fade out)
    }
    CHECK(t.s.session.InMenu());
    t.s.state->transient.item_being_used = 0x80 | 54;
    t.s.session.CloseMenu(true);
    for (int k = 0; k < 100; ++k)
    {
        if (prompt ? (!t.box.queue.empty() && t.box.queue.front().op == ScriptBox::Op::PROMPT) : t.s.Flag(0x30))
        {
            return true;
        }
        t.Tick();
    }
    return false;
}

// (S5) An item's post-use dialogue (PostUseShortcake's j_PlayCutsceneScript) through the session's
// world (RoomItemWorld::CutsceneDialogue: the seam, in the script textbox)
void ItemPostUseDialogue()
{
    // The prompt answered with A on its tick, the Yes string then, with no buttons: the flag set in
    // the tick the box is over in, whose controls are the prompt's last read (A: g_Controller1State
    // as UpdateControllerInputs left it), not the tick's pad; the hook's kind 4 with the item
    logs.clear();
    {
        Talking t({HALT}, true);
        CHECK(PostUse(t, 0x1B, true));
        CHECK(!t.s.Flag(0x30));
        Joypad a;
        a.a = true;
        t.Tick(1, a);
        for (int k = 0; k < 20 && !t.s.Flag(0x30); ++k)
        {
            t.Tick();
        }
        CHECK(t.s.Flag(0x30));
        CHECK_EQ(t.s.session.GetPlayer().GetControls(), 0x40); // CTRLBF_A
        t.Tick();
        CHECK_EQ(t.s.session.GetPlayer().GetControls(), 0);
        CHECK(t.box.printed == (std::vector<uint16_t>{ASKED, SAID}));
        CHECK(t.Balanced() && t.running.size() == 2);
        CHECK_EQ(CountLogs("Lua: dialogue 4 27 54"), 1u);
    }
    // A dialogue that reads nothing ($01C: a string): the controls clear when the pass is over,
    // though a cutscene's prompt before the menu read B (the menu's close forgets it: _closeMenu's
    // clr.b g_Controller1State)
    {
        Talking t({ASKER});
        Joypad b;
        b.b = true;
        t.RunCutscene(b);
        CHECK(t.box.LastPad() && t.box.LastPad()->b);
        CHECK(PostUse(t, 0x1C, false));
        CHECK(t.box.printed.back() == SAID);
        CHECK_EQ(t.s.session.GetPlayer().GetControls(), 0);
    }
    // A room entered mid-dialogue (the debug keys): the pass dropped, its hold let go, the box aborted;
    // nothing of it after
    {
        Talking t({HALT});
        CHECK(PostUse(t, 0x1B, true));
        t.s.session.Enter(MakeRoom(OTHER_ROOM), PLAYER);
        CHECK(t.box.aborted == 1 && !t.box.Busy() && !t.box.up && t.Balanced());
        Joypad a;
        a.a = true;
        t.Tick(3, a);
        CHECK(!t.s.Flag(0x30) && t.box.aborted == 1 && t.Balanced());
    }
}

// CheckBell (floortypes.asm:549), the end of a room change: with the Bell ever carried, if none are left
// too, and a Life Stock in the room come to, the chime, in the frame after the fade in's last
// (FadeInFromDarkness's last wait returns into it), before the rest of that frame. By the stairs, a pit,
// an elevator, a ladder, a cutscene's load_room (from a behaviour or in a talk) and an item's (bell:
// true); never by a warp pad, or bell: false. A room entered from outside as it is due has none.
void Bells()
{
    namespace IU = Landstalker::ItemUse;
    constexpr int LOAD_FRAMES = 5, NEVER = -1;
    constexpr uint16_t LIFE_STOCK_TYPE = 0xC0 + LIFE_STOCK;
    constexpr uint16_t FLOOR_LADDER_NE = 0x0C, FLOOR_ELEVATOR = 0x0F;
    constexpr uint8_t BELL = 9, CHIME = 0x69;
    enum class Way { STAIRS, PIT, ELEVATOR, LADDER, WARP_PAD, TREE_WARP, CUTSCENE, CUTSCENE_SILENT, TALK, TALK_SILENT, ITEM, ITEM_SILENT };
    // The ticks from the one the change starts in to the chime's, or NEVER; -2: it didn't change rooms.
    // enter_at: the room come to entered afresh, as a debug key does, before that tick
    const auto chime = [&](Way way, int bells, bool life_stock, int enter_at = -1) -> int
    {
        auto data = MakeEntityData();
        auto types = std::make_shared<EntityTypes>(*data.types);
        (*types)[LIFE_STOCK_TYPE] = EntityType{"LifeStock", SPRITE, {}, {}, 0, {}, {}};
        data.types = types;
        auto rules = std::make_shared<ActionRules>();
        rules->room_change.bell_item = BELL;
        data.actions = rules;
        const bool up = way == Way::ELEVATOR || way == Way::LADDER;
        const uint16_t ground = way == Way::STAIRS ? 0x05 : way == Way::PIT ? 0x07 : way == Way::WARP_PAD || way == Way::TREE_WARP ? 0x08 : 0x00;
        const auto make = [=](uint16_t index)
        {
            RoomGraphics room = MakeRoom(index);
            if (index == ROOM)
            {
                // The player's cell leads to the other room, as soon as they leave the cell beside it
                room.map.heightmap[static_cast<std::size_t>((21 - 12) * 20 + (20 - 12))] = ground;
                RoomWarp warp;
                warp.x = 20;
                warp.y = 21;
                warp.target = OTHER_ROOM;
                warp.target_x = warp.target_y = 0x16;
                room.warps.push_back(warp);
                room.info.fall_destination = OTHER_ROOM;
                if (up)
                {
                    // Or out of their own cell, past the room's top: up a ladder, or on a crate there
                    room.map.heightmap[static_cast<std::size_t>((20 - 12) * 20 + (20 - 12))] = way == Way::LADDER ? FLOOR_LADDER_NE : FLOOR_ELEVATOR;
                    room.info.max_level = 0;
                    room.info.climb_destination = OTHER_ROOM;
                }
                if (way == Way::ELEVATOR)
                {
                    room.entities.push_back(MakeEntity(20, 20, HALT));
                }
            }
            else if (life_stock)
            {
                RoomEntity entity = MakeEntity(26, 26, HALT);
                entity.type = LIFE_STOCK_TYPE;
                room.entities.push_back(entity);
            }
            return room;
        };
        auto state = MakeState();
        if (bells >= 0)
        {
            state->inventory.SetQuantity(BELL, bells);
        }
        // (A pad is the tree warp while its track plays: none does here, track 0)
        RoomMusic music;
        music.tree_warp_track = way == Way::TREE_WARP ? 0 : 0x55;
        RoomSession session(make, MakePhysics(), MakeInputPlayback(), music, data, state);
        session.SetLoadFrames(LOAD_FRAMES);
        const std::string silent = way == Way::CUTSCENE_SILENT || way == Way::TALK_SILENT || way == Way::ITEM_SILENT ? "false" : "true";
        const auto program = PostProgram(32, "    - set: {room: Room002}\n    - load_room: {display: fade_in, bell: " + silent + "}\n");
        auto items = std::make_shared<IU::ItemUseData>(*program->data);
        items->module.tests["life_stock_nearby"].values = {{"Item", LIFE_STOCK}, {"Slots", 15}, {"Sound", CHIME}};
        program->data = items;
        session.SetItemUse(program);
        const bool cutscene = way == Way::CUTSCENE || way == Way::CUTSCENE_SILENT, item = way == Way::ITEM || way == Way::ITEM_SILENT;
        const bool talk = way == Way::TALK || way == Way::TALK_SILENT;
        RoomGraphics first = make(ROOM);
        if (cutscene || talk)
        {
            session.SetCutscenes(CutscenesOf({"  - set: {room: 2}\n  - load_room: {display: fade_in, lookup_warp: false, bell: " + silent + "}\n  - abandon\n"}, {}));
        }
        if (cutscene)
        {
            first.entities.push_back(MakeEntity(14, 14, WAITER));
        }
        session.Enter(std::move(first), EntityPosition{20, 20, 8, 8, way == Way::LADDER ? 8 : 0, up ? Facing::NORTH_EAST : Facing::SOUTH_WEST});
        if (talk)
        {
            // In the talk's frames (the ACTION step's), which are its run's calls
            std::string why;
            ActionScripts::Run run = session.TalkCutscene(0, false, [] {}, why);
            CHECK_MSG(static_cast<bool>(run), why);
            ActionSequence::Frame frame;
            int rung = NEVER;
            bool more = static_cast<bool>(run);
            for (int k = 0; more && k < 200; ++k)
            {
                more = run(Joypad{}, frame);
                const auto& sounds = session.GetEvents().sounds;
                if (rung == NEVER && std::count(sounds.begin(), sounds.end(), CHIME) > 0)
                {
                    rung = k;
                }
            }
            const auto& sounds = session.GetEvents().sounds;
            CHECK_EQ(std::count(sounds.begin(), sounds.end(), CHIME), rung == NEVER ? 0 : 1);
            return session.GetRoomIndex() != OTHER_ROOM ? -2 : rung;
        }
        if (item)
        {
            Joypad start;
            start.start = true;
            session.OnTick(start);
            for (int k = 0; k < 40 && !session.InMenu(); ++k)
            {
                session.OnTick({});
            }
            state->transient.item_being_used = 0x80 | 32;
            session.CloseMenu(true);
        }
        Joypad south_west;
        south_west.down = south_west.left = !cutscene && !item && !up;
        int started = -1;
        for (int k = 0; k < 200; ++k)
        {
            if (enter_at != NEVER && started >= 0 && k - started == enter_at)
            {
                CHECK_EQ(session.GetRoomIndex(), OTHER_ROOM);
                session.Enter(make(OTHER_ROOM), PLAYER);
            }
            session.OnTick(south_west);
            const RoomSession::Events& events = session.GetEvents();
            // (A cutscene's and an item's load is the change's first frame: they have no fade out here)
            if (started < 0 && (events.room_change || events.room_changed))
            {
                started = k;
            }
            if (std::count(events.sounds.begin(), events.sounds.end(), CHIME) > 0)
            {
                CHECK_MSG(events.sounds.front() == CHIME, "the chime before the frame's own sounds");
                return started < 0 ? -2 : k - started;
            }
        }
        return started < 0 || session.GetRoomIndex() != OTHER_ROOM ? -2 : NEVER;
    };
    const int loaded = LOAD_FRAMES + RoomSession::FADE_FRAMES, changed = RoomSession::FADE_FRAMES + loaded;
    CHECK_EQ(chime(Way::STAIRS, 1, true), changed);
    CHECK_EQ(chime(Way::STAIRS, 0, true), changed); // None left, but carried once
    CHECK_EQ(chime(Way::STAIRS, NEVER, true), NEVER);
    CHECK_EQ(chime(Way::STAIRS, 1, false), NEVER);
    CHECK_EQ(chime(Way::PIT, 1, true), changed);
    CHECK_EQ(chime(Way::ELEVATOR, 1, true), changed);
    CHECK_EQ(chime(Way::ELEVATOR, 1, false), NEVER);
    CHECK_EQ(chime(Way::LADDER, 1, true), changed);
    CHECK_EQ(chime(Way::LADDER, 1, false), NEVER);
    CHECK_EQ(chime(Way::STAIRS, 1, true, changed), NEVER);
    CHECK_EQ(chime(Way::WARP_PAD, 1, true), NEVER);
    CHECK_EQ(chime(Way::TREE_WARP, 1, true), NEVER);
    CHECK_EQ(chime(Way::CUTSCENE, 1, true), loaded);
    CHECK_EQ(chime(Way::CUTSCENE, NEVER, true), NEVER);
    CHECK_EQ(chime(Way::CUTSCENE_SILENT, 1, true), NEVER);
    CHECK_EQ(chime(Way::TALK, 1, true), loaded);
    CHECK_EQ(chime(Way::TALK, NEVER, true), NEVER);
    CHECK_EQ(chime(Way::TALK_SILENT, 1, true), NEVER);
    CHECK_EQ(chime(Way::ITEM, 1, true), loaded);
    CHECK_EQ(chime(Way::ITEM_SILENT, 1, true), NEVER);
}

// A session of two rooms with their own music, for a post-use that loads them; each room's entity 0
// faces its own way
struct RoomPost
{
    static constexpr int LOAD_FRAMES = 5;
    static constexpr uint8_t ROOM_TRACK = 0x11, OTHER_TRACK = 0x12;
    static constexpr uint8_t ALARM_BEEPS = 3, ALARM_SOUND = 0x5B;
    std::shared_ptr<GameState> state;
    ScriptBox box;
    RoomSession session;
    std::vector<std::string> log;
    std::shared_ptr<items::ItemUseProgram> program;
    // With alarm: a Life Stock that OTHER_ROOM places with no sold flag (the game's debug mode beeps)
    static RoomEntities::Data EntityData(bool alarm)
    {
        RoomEntities::Data data = MakeEntityData();
        if (alarm)
        {
            auto rules = std::make_shared<EntitySpawnRules>(*data.rules);
            rules->life_stock_item = LIFE_STOCK;
            rules->life_stock_max_health = 0x3200;
            rules->life_stock_alarm_beeps = ALARM_BEEPS;
            rules->life_stock_alarm_sound = ALARM_SOUND;
            auto types = std::make_shared<EntityTypes>(*data.types);
            EntityType item{"Item", SPRITE, {}, {}, 0, {}, {}};
            item.item_properties = EntityType::ItemProperties{};
            (*types)[rules->first_item_type + LIFE_STOCK] = item;
            data.rules = rules;
            data.types = types;
        }
        return data;
    }
    static RoomGraphics AlarmRoom(uint16_t index)
    {
        RoomGraphics room = Room(index);
        if (index == OTHER_ROOM)
        {
            RoomEntity entity = MakeEntity(24, 24, HALT);
            entity.type = 0xC0 + LIFE_STOCK;
            room.entities.push_back(entity);
        }
        return room;
    }
    static RoomGraphics Room(uint16_t index)
    {
        if (index == MISSING_ROOM)
        {
            throw std::runtime_error("no room 3");
        }
        RoomGraphics room = MakeRoom(index);
        room.info.music = index == ROOM ? ROOM_TRACK : OTHER_TRACK;
        RoomEntity entity = MakeEntity(26, 26, HALT);
        entity.position.facing = index == ROOM ? Facing::SOUTH_WEST : Facing::NORTH_EAST;
        room.entities.push_back(entity);
        if (index == ROOM)
        {
            RoomWarp warp;
            warp.x = warp.y = 0x10;
            warp.target = OTHER_ROOM;
            warp.target_x = 0x15;
            warp.target_y = 0x16;
            room.warps.push_back(warp);
        }
        return room;
    }
    // The post-use pass of steps, begun on the next tick: the menu opened, used and closed
    explicit RoomPost(const std::string& steps, bool alarm = false)
        : state(MakeState(alarm ? 0 : 0xFFFF)),
          session([alarm](uint16_t index) { return alarm ? AlarmRoom(index) : Room(index); }, MakePhysics(), MakeInputPlayback(),
                  RoomMusic{}, EntityData(alarm), state)
    {
        session.SetDialogue(MakeDialogue(), dialogue::GainItemRules{}, {});
        session.SetScriptText(&box, [](bool) {});
        session.SetLoadFrames(LOAD_FRAMES);
        program = PostProgram(32, steps);
        program->log = [this](const std::string& line) { log.push_back(line); };
        session.SetItemUse(program);
        session.Enter(Room(ROOM), EntityPosition{20, 21, 3, 9, 0, Facing::SOUTH_WEST});
        session.OnTick({});
        Joypad start;
        start.start = true;
        session.OnTick(start);
        for (int k = 0; k < 40 && !session.InMenu(); ++k)
        {
            session.OnTick({});
        }
        CHECK(session.InMenu());
        state->transient.item_being_used = 0x80 | 32;
        session.CloseMenu(true);
        // The menu's last step, the fade in, LoadMagicSwordGfx's frame
        for (int k = 0; k < 40 && !session.InItemPostUse(); ++k)
        {
            session.OnTick({});
        }
        CHECK(session.InItemPostUse());
    }
    bool PlayerListed() const
    {
        return std::any_of(session.GetSprites().begin(), session.GetSprites().end(), [](const RoomSession::ShownSprite& s) { return !s.entity; });
    }
    bool At(int x, int y, int sub_x, int sub_y) const
    {
        const EntityPosition& p = session.GetPlayer().GetPosition();
        return p.x == x && p.y == y && p.sub_x == sub_x && p.sub_y == sub_y;
    }
    static bool Same(const PixelPosition& a, const PixelPosition& b) { return a.x == b.x && a.y == b.y; }
    // The ticks of a WarpToRoom, the writes before it in its fade's first, to the last of its load's
    // fade in: the room still from until the load and the view held there with the sprites, then to's
    // with the view the player's; the screen black from the fade's last frame to the fade in's first;
    // recoloured: the fade puts back a room's line that something had changed
    void Warp(uint16_t from, uint16_t to, bool listed_from, bool listed_to, bool recoloured = false)
    {
        const PixelPosition view = session.GetCameraAnchor();
        for (int k = 0; k < RoomSession::FADE_FRAMES; ++k)
        {
            session.OnTick({});
            const std::string what = "the fade out's frame " + std::to_string(k);
            CHECK_MSG(session.GetRoomIndex() == from && !session.GetEvents().room_changed, what + ": the room as it was");
            CHECK_MSG(session.GetDarkness() == k / 3 + 1 && !session.IsWholePaletteFade(), what + ": the darkness");
            CHECK_MSG(session.IsScreenBlanked() == (k == RoomSession::FADE_FRAMES - 1), what + ": blanked after the last");
            CHECK_MSG(Same(session.GetCameraAnchor(), view) && !Same(session.GetPlayer().GetAnchor(), view), what + ": the view held");
            CHECK_MSG(PlayerListed() == listed_from, what + ": the sprites as they were");
            CHECK_MSG(session.GetEvents().palette_changed == (recoloured && k == 0), what + ": the room's own colours");
        }
        for (int k = 0; k < LOAD_FRAMES + RoomSession::FADE_FRAMES; ++k)
        {
            session.OnTick({});
            const std::string what = "the load's frame " + std::to_string(k);
            CHECK_MSG(session.GetRoomIndex() == to && session.GetEvents().room_changed == (k == 0), what + ": the room loaded");
            CHECK_MSG(session.GetEvents().music == (k == 0 ? std::optional<uint8_t>(to == ROOM ? ROOM_TRACK : OTHER_TRACK) : std::nullopt),
                      what + ": its music");
            const int lit = k - LOAD_FRAMES;
            CHECK_MSG(session.GetDarkness() == (lit < 0 ? 7 : 6 - lit / 3), what + ": the darkness " + std::to_string(session.GetDarkness()));
            CHECK_MSG(session.IsScreenBlanked() == (lit < 0), what + ": blanked for the load alone");
            CHECK_MSG(Same(session.GetCameraAnchor(), session.GetPlayer().GetAnchor()), what + ": the view the player's");
            CHECK_MSG(PlayerListed() == listed_to, what + ": the player listed as IF_NO_DRAW has it");
            CHECK_MSG(session.InItemPostUse(), what + ": the pass not over");
        }
    }
};

// An item's post-use room loads through the session's world (PostUseEinsteinWhistle's steps, its
// waits shortened)
void ItemPostUseRoomLoads()
{
    // There and back: every frame of it
    {
        RoomPost t(R"(    - sound: 0x0D
    - wait: 2
    - let: {spot: {player: position}}
    - set: {room: Room002}
    - set: {player: {cell: [0x17, 0x12], no_draw: true}}
    - if: {room: Room002}
      then:
        - set_flag: 0x31
    - set_flag: 0x30
    - fade: {out: dark}
    - load_room: {display: fade_in, bell: true}
    - sound: 0x0D
    - dialogue: 0x01B
    - set: {room: Room001}
    - set: {player: {position: {local: spot}, no_draw: false}}
    - clear_flag: 0x30
    - fade: {out: dark}
    - load_room: {display: fade_in, bell: true}
    - restart_bgm
    - set_flag: 0x30
)");
        RoomSession& session = t.session;
        // Friday's spell flashing (CRAM line 0's colours 0 and 15) until the fade, which puts the
        // room's own colours back: the line changed, said in its first frame
        FridayRules friday;
        friday.spell_second_at = 1;
        friday.spell_third_at = 2;
        friday.spell_end = 0x40;
        friday.flash_colour = 0x0EEE;
        friday.flash_cram = {0xC0000000, 0xC01E0000};
        session.SetFridayRules(&friday);
        t.state->transient.friday.current = friday::SPELL + 1;
        t.state->transient.friday.framecount = 3;
        session.OnTick({});
        CHECK(session.GetEvents().sounds == std::vector<uint8_t>{0x0D});
        session.OnTick({});
        CHECK_EQ(session.GetPalette().words[15], 0x0EEE);
        t.state->transient.friday.current = friday::OFF;
        CHECK(RoomPost::Same(session.GetCameraAnchor(), session.GetPlayer().GetAnchor()) && t.PlayerListed());
        t.Warp(ROOM, OTHER_ROOM, true, false, true);
        CHECK_EQ(session.GetPalette().words[15], 0);
        CHECK(t.At(0x17, 0x12, 3, 9) && t.state->flags.IsSet(0x30) && t.state->flags.IsSet(0x31));
        CHECK_EQ(session.GetMusic().value_or(0), RoomPost::OTHER_TRACK);
        // The tune and the dialogue's flush on the tick the fade in is over; then its prompt
        session.OnTick({});
        CHECK(session.GetEvents().sounds == std::vector<uint8_t>{0x0D});
        CHECK(t.box.queue.empty() && session.GetDarkness() == 0);
        for (int k = 0; k < 20 && (t.box.queue.empty() || t.box.queue.front().op != ScriptBox::Op::PROMPT); ++k)
        {
            session.OnTick({});
        }
        Joypad a_right;
        a_right.a = a_right.right = true;
        session.OnTick(a_right);
        CHECK(t.box.LastPad() && session.GetRoomIndex() == OTHER_ROOM);
        // (The box is idle between the answer and the string that follows it)
        for (int k = 0; k < 20 && (t.box.printed.size() < 2 || t.box.Busy()); ++k)
        {
            session.OnTick({});
        }
        CHECK(t.box.printed == (std::vector<uint16_t>{ASKED, SAID}));
        t.Warp(OTHER_ROOM, ROOM, false, true);
        CHECK(t.At(20, 21, 3, 9) && !t.state->flags.IsSet(0x30));
        CHECK(!t.state->transient.combat.no_draw);
        // The tick it's over in: g_BGM sent again, the flag, and the rest of the frame with the
        // dialogue's last read of the pad (Right, a step)
        session.OnTick({});
        CHECK(session.GetEvents().sounds == std::vector<uint8_t>{RoomPost::ROOM_TRACK} && session.GetEvents().action_sounds.empty());
        CHECK(t.state->flags.IsSet(0x30) && !session.InItemPostUse() && !session.IsBusy());
        CHECK_EQ(session.GetPlayer().GetControls() & 0x0F, 0x08); // CTRLBF_RIGHT
        CHECK(!t.At(20, 21, 3, 9));
        CHECK(RoomPost::Same(session.GetCameraAnchor(), session.GetPlayer().GetAnchor()));
    }
    // IF_NO_DRAW written (the player's RAM) in the frame of the step; a load with no fade before it:
    // blanked from its first frame all the same (LoadRoom_0's $8A18)
    {
        RoomPost t("    - set: {player: {no_draw: true}}\n    - wait: 2\n    - load_room: {display: fade_in, bell: false}\n");
        const auto hidden = [&t] { return (t.session.GetBodies().at(0).interact & SpriteBody::IF_NO_DRAW) != 0; };
        CHECK(!hidden());
        t.session.OnTick({});
        CHECK(hidden() && t.PlayerListed() && !t.session.IsScreenBlanked());
        t.session.OnTick({});
        t.session.OnTick({});
        CHECK(t.session.GetEvents().room_changed && t.session.IsScreenBlanked() && t.session.GetDarkness() == 7 && !t.PlayerListed());
    }
    // A warp at the cell written (LookupWarpDestination): its room, at its arrival cell's centre,
    // whatever room was written, which g_CurrentRoom then is
    {
        RoomPost t(R"(    - set: {room: Room003}
    - set: {player: {cell: [0x10, 0x10]}}
    - fade: {out: dark}
    - load_room: {display: fade_in, bell: false}
    - if: {room: Room002}
      then:
        - set_flag: 0x31
)");
        t.Warp(ROOM, OTHER_ROOM, true, true);
        CHECK(t.At(0x15, 0x16, 8, 8));
        CHECK_EQ(t.state->original_room, OTHER_ROOM);
        t.session.OnTick({});
        CHECK(t.state->flags.IsSet(0x31) && !t.session.IsBusy() && t.log.size() == 1);
    }
    // Two writes of the cell before the fade: the view where it was before the first
    {
        RoomPost t(R"(    - set: {player: {cell: [0x12, 0x12]}}
    - set: {room: Room002}
    - set: {player: {cell: [0x17, 0x12]}}
    - fade: {out: dark}
    - load_room: {display: fade_in, bell: false}
)");
        t.Warp(ROOM, OTHER_ROOM, true, true);
        CHECK(t.At(0x17, 0x12, 3, 9));
    }
    // restart_bgm tells the music clock what a wait for the music would then be for
    {
        RoomPost t("    - wait: 1\n    - restart_bgm\n");
        TestMusicClock clock;
        t.session.SetMusicClock(&clock);
        t.session.OnTick({});
        CHECK(clock.commands.empty());
        t.session.OnTick({});
        CHECK(t.session.GetEvents().sounds == std::vector<uint8_t>{RoomPost::ROOM_TRACK});
        CHECK(clock.commands == std::vector<uint8_t>{RoomPost::ROOM_TRACK});
    }
    // A Life Stock's alarm in the room loaded (the game's debug mode): a beep a frame from the load's
    // first, then the music they held back, the load that much longer
    {
        RoomPost t("    - set: {room: Room002}\n    - fade: {out: dark}\n    - load_room: {display: fade_in, bell: false}\n", true);
        for (int k = 0; k < RoomSession::FADE_FRAMES; ++k)
        {
            t.session.OnTick({});
        }
        const int load = RoomPost::LOAD_FRAMES + RoomPost::ALARM_BEEPS;
        for (int k = 0; k < load + RoomSession::FADE_FRAMES; ++k)
        {
            t.session.OnTick({});
            const std::string what = "the alarm's load, frame " + std::to_string(k);
            CHECK_EQ(t.session.GetRoomIndex(), OTHER_ROOM);
            CHECK_MSG(t.session.GetEvents().sounds == std::vector<uint8_t>(k < RoomPost::ALARM_BEEPS ? 1 : 0, RoomPost::ALARM_SOUND),
                      what + ": its beep");
            CHECK_MSG(t.session.GetEvents().music ==
                          (k == RoomPost::ALARM_BEEPS ? std::optional<uint8_t>(RoomPost::OTHER_TRACK) : std::nullopt), what + ": its music");
            CHECK_MSG(t.session.GetDarkness() == (k < load ? 7 : 6 - (k - load) / 3), what + ": the darkness");
            CHECK_MSG(t.session.IsScreenBlanked() == (k < load) && t.session.InItemPostUse(), what + ": black for it");
        }
        t.session.OnTick({});
        CHECK(!t.session.IsBusy());
    }
    // A pass that faults after hiding the player and a fade (a dialogue past the table): the player
    // shown where they stand, the screen lit, the view theirs, and the item not used again
    {
        RoomPost t(R"(    - set: {player: {cell: [0x12, 0x12], no_draw: true}}
    - fade: {out: dark}
    - dialogue: 0x3FF
    - set: {player: {no_draw: false}}
)");
        for (int k = 0; k < RoomSession::FADE_FRAMES; ++k)
        {
            t.session.OnTick({});
        }
        CHECK(t.session.InItemPostUse() && t.state->transient.combat.no_draw && t.session.IsScreenBlanked());
        t.session.OnTick({}); // (The dialogue's flush, then its fault)
        t.session.OnTick({});
        CHECK(!t.session.IsBusy() && t.program->disabled[32]);
        CHECK(!t.state->transient.combat.no_draw && t.PlayerListed());
        CHECK(!t.session.IsScreenBlanked() && t.session.GetDarkness() == 0);
        CHECK(RoomPost::Same(t.session.GetCameraAnchor(), t.session.GetPlayer().GetAnchor()));
    }
    // One that faults having shown the player again leaves a flag another has set since
    {
        RoomPost t("    - set: {player: {no_draw: true}}\n    - set: {player: {no_draw: false}}\n    - wait: 2\n    - dialogue: 0x3FF\n");
        t.session.OnTick({});
        t.state->transient.combat.no_draw = true;
        for (int k = 0; k < 3; ++k)
        {
            t.session.OnTick({});
        }
        CHECK(!t.session.IsBusy() && t.program->disabled[32] && t.state->transient.combat.no_draw);
    }
    // The player hidden as a debug key enters a room: shown there; as a room of the game's, still hidden
    for (const RoomSession::EnterMode mode : {RoomSession::EnterMode::DEBUG, RoomSession::EnterMode::DEBUG_RELOAD, RoomSession::EnterMode::GAME})
    {
        RoomPost t("    - set: {player: {no_draw: true}}\n    - wait: 5\n    - set: {player: {no_draw: false}}\n");
        t.session.OnTick({});
        CHECK(t.state->transient.combat.no_draw);
        t.session.Enter(RoomPost::Room(OTHER_ROOM), PLAYER, mode);
        const bool hidden = mode == RoomSession::EnterMode::GAME;
        CHECK_MSG(t.state->transient.combat.no_draw == hidden && t.PlayerListed() != hidden, "entered in mode " + std::to_string(static_cast<int>(mode)));
        t.session.OnTick({});
        CHECK_EQ(t.PlayerListed(), !hidden);
    }
    // The cell written and no room loaded: the view the player's again once the pass is over
    {
        RoomPost t("    - set: {player: {cell: [0x12, 0x12]}}\n    - wait: 2\n");
        const PixelPosition view = t.session.GetCameraAnchor();
        t.session.OnTick({});
        t.session.OnTick({});
        CHECK(RoomPost::Same(t.session.GetCameraAnchor(), view));
        t.session.OnTick({});
        CHECK(!t.session.IsBusy() && RoomPost::Same(t.session.GetCameraAnchor(), t.session.GetPlayer().GetAnchor()));
        CHECK(!RoomPost::Same(t.session.GetCameraAnchor(), view));
    }
    // A room that can't load: the error, no room, the pass dropped and the item disabled, nothing
    // after it; the next room entered starts clean
    {
        RoomPost t(R"(    - set: {room: Room003}
    - set: {player: {cell: [0x12, 0x12]}}
    - fade: {out: dark}
    - load_room: {display: fade_in, bell: true}
    - set_flag: 0x31
)");
        for (int k = 0; k < RoomSession::FADE_FRAMES; ++k)
        {
            t.session.OnTick({});
        }
        CHECK(t.session.GetRoom().has_value());
        t.session.OnTick({});
        CHECK(!t.session.GetRoom() && t.session.GetEvents().error == std::optional<std::string>("no room 3"));
        CHECK(!t.session.IsBusy() && !t.session.InItemPostUse());
        CHECK(t.log.size() == 2 && t.log[1] == "Item 32 Post: fault");
        CHECK(t.program->disabled[32] && !t.session.IsScreenBlanked() && t.session.GetDarkness() == 0);
        for (int k = 0; k < 3; ++k)
        {
            t.session.OnTick({});
        }
        CHECK(!t.state->flags.IsSet(0x31));
        t.session.Enter(RoomPost::Room(ROOM), PLAYER);
        t.session.OnTick({});
        CHECK(!t.session.IsBusy() && !t.session.IsScreenBlanked() && t.session.GetDarkness() == 0);
        CHECK(RoomPost::Same(t.session.GetCameraAnchor(), t.session.GetPlayer().GetAnchor()));
    }
    // A room entered mid-fade (the debug keys): the pass and its held view dropped
    {
        RoomPost t("    - set: {room: Room002}\n    - set: {player: {cell: [0x12, 0x12]}}\n    - fade: {out: dark}\n    - set_flag: 0x31\n");
        t.session.OnTick({});
        t.session.Enter(RoomPost::Room(ROOM), PLAYER);
        CHECK(RoomPost::Same(t.session.GetCameraAnchor(), t.session.GetPlayer().GetAnchor()));
        CHECK_EQ(t.session.GetItemWorld().GetRoom(), ROOM);
        for (int k = 0; k < 30; ++k)
        {
            t.session.OnTick({});
        }
        CHECK(!t.state->flags.IsSet(0x31) && !t.session.IsScreenBlanked() && t.session.GetDarkness() == 0);
    }
}

// A cutscene that writes the player's place (Cutscene269's shape): the view where it was, through the
// fade, until the room it loads next (its display's InitScrollRegs), or its end (the game loop's scroll);
// any of the bytes it follows
void CutsceneView()
{
    for (const char* place : {"cell: [0x12, 0x12]", "sub_x: 0x01", "sub_y: 0x01", "z: 0x0040"})
    {
        const std::string write = std::string("  - set: {player: {") + place + "}}\n";
        Session s({WAITER});
        s.session.SetCutscenes(CutscenesOf({write + "  - fade: {out: dark}\n  - set: {room: 2}\n"
                                                    "  - load_room: {display: plain, lookup_warp: false}\n  - abandon\n"}, {}));
        const PixelPosition view = s.session.GetCameraAnchor();
        int held = 0;
        for (s.Tick(); s.session.GetRoomIndex() == ROOM && held < 100; s.Tick(), ++held)
        {
            CHECK_MSG(RoomPost::Same(s.session.GetCameraAnchor(), view), std::string(place) + ": the view held, frame " + std::to_string(held));
            CHECK_MSG(!RoomPost::Same(s.session.GetPlayer().GetAnchor(), view), std::string(place) + ": the player moved");
        }
        CHECK_MSG(held >= RoomSession::FADE_FRAMES, std::string(place) + ": the fade's frames");
        CHECK_EQ(s.session.GetRoomIndex(), OTHER_ROOM);
        CHECK_MSG(RoomPost::Same(s.session.GetCameraAnchor(), s.session.GetPlayer().GetAnchor()), std::string(place) + ": the new room's view");
    }
    // No room loaded: to the cutscene's end, or a room entered from outside the game
    for (const bool cut : {false, true})
    {
        Session s({WAITER});
        s.session.SetCutscenes(CutscenesOf({"  - set: {player: {cell: [0x12, 0x12]}}\n  - set: {player: {cell: [0x14, 0x12]}}\n  - wait: 3\n"}, {}));
        const PixelPosition view = s.session.GetCameraAnchor();
        s.Tick(2);
        CHECK(s.session.InCutscene() && RoomPost::Same(s.session.GetCameraAnchor(), view));
        if (cut)
        {
            s.session.Enter(MakeRoom(OTHER_ROOM), EntityPosition{22, 22, 8, 8, 0, Facing::SOUTH_WEST}, RoomSession::EnterMode::DEBUG);
        }
        else
        {
            s.Tick(3);
        }
        CHECK(!s.session.InCutscene() && !RoomPost::Same(s.session.GetCameraAnchor(), view));
        CHECK(RoomPost::Same(s.session.GetCameraAnchor(), s.session.GetPlayer().GetAnchor()));
    }
}

// A tick's sounds as the game's code queues them (trap #0 as it runs): a cutscene's at its entity's
// place, between those of the entities before and after it
void SoundOrder()
{
    Session s({SOUNDER, WAITER, SOUNDER});
    s.session.SetCutscenes(CutscenesOf({"  - sound: 0x52\n"}, {}));
    s.Tick();
    CHECK(!s.session.InCutscene());
    SoundQueue queue;
    QueueSessionSounds(s.session.GetEvents(), queue);
    CHECK(queue.Words() == (std::array<uint16_t, 4>{0x41, 0x52, 0x41, 0}));
    // A talk whose function plays a sound and queues a cutscene that plays one in the same frame, by its
    // steps or its Lua body
    for (const bool lua : {false, true})
    {
        RoomTalk t(lua);
        auto set = std::make_shared<Cs::CutsceneSet>(*CutscenesOf({"  - sound: 0x52\n"}, {}));
        if (lua)
        {
            set->cutscenes[0].body = Cs::Value::List();
            set->cutscenes[0].lua = "sound(0x52)\n";
        }
        t.session.SetCutscenes(set);
        auto dialogue = std::make_shared<D::DialogueData>(*MakeDialogue());
        D::Statement sound = Statement(D::Statement::Kind::PLAY_SOUND);
        sound.operand = D::Operand::Number(ANSWER_SOUND);
        D::Statement cutscene = Statement(D::Statement::Kind::QUEUE_CUTSCENE);
        cutscene.operand = D::Operand::Number(0);
        dialogue->characters = {D::Action::Jump("Noisy")};
        dialogue->character_functions = {D::Function{"Noisy", {sound, cutscene, Statement(D::Statement::Kind::RETURN)}, "", std::nullopt}};
        t.session.SetDialogue(dialogue, dialogue::GainItemRules{}, {});
        t.Talk(0, {});
        std::vector<std::array<uint16_t, 4>> ticks;
        for (int k = 0; k < 20; ++k)
        {
            SoundQueue q;
            QueueSessionSounds(t.session.GetEvents(), q);
            if (q.Words()[0] != 0)
            {
                ticks.push_back(q.Words());
            }
            t.Tick();
        }
        CHECK_MSG(ticks == (std::vector<std::array<uint16_t, 4>>{{ANSWER_SOUND, 0x52, 0, 0}}),
                  std::string(lua ? "Lua" : "steps") + ": the talk's sound, then its cutscene's: " + std::to_string(ticks.size()) + " ticks, " +
                      (ticks.empty() ? "none" : std::to_string(ticks[0][0]) + " " + std::to_string(ticks[0][1])));
    }
}

// A talk's cutscene that abandons and then faults, with no room loaded: the talk goes on (only the
// load's end of its room would end it); the cutscene_end hook's abandoned: true for an abandon or a
// fault, false for neither
void TalkAbandons()
{
    for (const auto& [id, ends_talk, abandoned] :
         {std::tuple<uint16_t, bool, bool>{0, false, true}, {1, true, true}, {2, false, false}, {3, false, true}})
    {
        logs.clear();
        Talking t({HALT}, true, true, true, true); // (Every entry runs: the local's may be any)
        t.s.session.SetCutscenes(CutscenesOf({"  - abandon\n  - let: {d0: 0x0040}\n  - dialogue: {local: d0}\n", "  - abandon\n",
                                              "  - wait: 1\n", "  - let: {d0: 0x0040}\n  - dialogue: {local: d0}\n"}, {}));
        int ended = 0;
        std::string why;
        ActionScripts::Run run = t.s.session.TalkCutscene(id, false, [&ended] { ++ended; }, why);
        CHECK_MSG(static_cast<bool>(run), why);
        ActionSequence::Frame frame;
        for (int k = 0; run && run(Joypad{}, frame) && k < 20; ++k)
        {
        }
        const std::string what = "talk cutscene " + std::to_string(id);
        CHECK_MSG(!t.s.session.GetCutsceneId() && ended == (ends_talk ? 1 : 0), what + ": the talk's end");
        CHECK_MSG(CountLogs("Lua: end " + std::to_string(id) + (abandoned ? " 1" : " 0")) == 1, what + ": the hook");
    }
}

// A cutscene's room that can't load, after the fade that blanked the screen: no room, and the screen lit
// (Friday's animation reads it, GetDarkness the next room's)
void FailedLoadLit()
{
    Session s({WAITER});
    s.session.SetCutscenes(CutscenesOf({"  - set: {room: 3}\n  - fade: {out: dark}\n  - load_room: {display: plain, lookup_warp: false}\n"}, {}));
    bool blanked = false;
    for (int k = 0; k < 100 && s.session.GetRoom(); ++k)
    {
        blanked = s.session.IsScreenBlanked();
        s.Tick();
    }
    CHECK(blanked && !s.session.GetRoom() && s.session.GetEvents().error);
    CHECK(!s.session.IsScreenBlanked() && s.session.GetDarkness() == 0);
}

// (xf stage 2) An entity's AnimFlags ($6F) and AnimCtrl ($0A) through the cutscene world. Entity 0
// (the Duke's flags, $25) has CSA_00F3's write of $01 (read back: flag 0x038), then jumps; entity 1
// (the same flags) jumps unchanged; entity 2 (an NPC, $01) reads its AnimCtrl $01 (0x039), sets
// its frame mark and reads $81 (0x03A), then writes AnimCtrl $00 and AnimFlags $24. In the air
// entity 1 shows its jump pose (LoadJumpAnimFrame, dedicated jump frames) and entity 0 its idle pose
// (no jump frames: LoadIdleAnimFrame's reset as the action changes); entity 2 holds its pose
// (_clrForce) and steps its idle cycle once it animates.
void EntityAnimFlags()
{
    logs.clear();
    Session s({HALT});
    RoomGraphics room = MakeRoom(ROOM);
    int x = 14;
    for (const auto& [type, script] : {std::pair<uint16_t, uint16_t>{DUKE_TYPE, FLAGS_JUMPER}, {DUKE_TYPE, JUMPER}, {TYPE, CTRL_CALLER}})
    {
        RoomEntity entity = MakeEntity(x, 14, script);
        entity.type = type;
        entity.no_gravity = false;
        room.entities.push_back(entity);
        x += 2;
    }
    s.session.Enter(std::move(room), PLAYER);
    const auto entity = [&s](std::size_t k) -> const RoomEntities::Entity& { return s.session.GetEntities().GetEntities().at(k); };
    CHECK_EQ(entity(0).animation_flags, 0x25);
    CHECK(!entity(0).idle_cycle);
    CHECK_EQ(entity(2).animation_flags, SpriteSheet::ANIM_ONE_IDLE_FRAME);
    CHECK(!entity(2).idle_cycle);
    CHECK(s.session.CutsceneMissing(ANIM_FLAGS).empty());
    CHECK(s.session.CutsceneMissing(ANIM_CTRL).empty());
    s.Tick();
    CHECK(s.Flag(0x38));
    CHECK_EQ(entity(0).animation_flags, 0x01);
    CHECK(!entity(0).idle_cycle);
    CHECK(s.Flag(0x39) && s.Flag(0x3A));
    CHECK_EQ(s.session.GetBodies().at(3).anim_ctrl, 0);
    CHECK_EQ(entity(2).animation_flags, 0x24);
    CHECK(entity(2).idle_cycle);
    s.Tick(4);
    CHECK(s.session.GetBodies().at(1).action & SpriteBody::ACT_JUMP);
    CHECK(s.session.GetBodies().at(2).action & SpriteBody::ACT_JUMP);
    CHECK_EQ(entity(1).pose.animation, 4u);
    CHECK_EQ(entity(0).pose.animation, 0u);
    CHECK_EQ(entity(0).pose.frame, 0u);
    CHECK(!entity(2).animates);
}

// (xf stage 6) The player's appearance through the cutscene world, as the transformation scenes write
// it (move.w #$814D,(Player_AnimCtrl).l, then SpriteType and AnimFlags)
void PlayerAppearance()
{
    logs.clear();
    Session s({LOOKER});
    RoomGraphics room = MakeRoom(ROOM);
    room.entities = {MakeEntity(14, 14, LOOKER), MakeEntity(16, 14, HALT)};
    room.entities[1].type = DUKE_TYPE;
    s.session.Enter(std::move(room), PLAYER);
    const auto look = [&s]() -> const PlayerLook& { return s.state->transient.look; };
    const auto drawn = [&s]() {
        const RoomSession::ShownSprite* shown = s.session.GetPlayerSprite();
        return shown ? static_cast<int>(shown->player_graphic) : -1;
    };
    CHECK_MSG(s.session.CutsceneMissing(PLAYER_LOOK).empty(), s.session.CutsceneMissing(PLAYER_LOOK));
    CHECK_MSG(s.session.CutsceneMissing(ENTITY_TYPE).find("the self's sprite_type (SpriteType)") != std::string::npos,
              s.session.CutsceneMissing(ENTITY_TYPE));
    CHECK(look() == PlayerLook{});
    s.Tick();
    CHECK(s.session.InCutscene());
    CHECK(s.Flag(0x4A));
    CHECK(look() == (PlayerLook{0x81, DUKE_SPRITE, 0x0E, 0x03}));
    CHECK(s.session.GetPlayer().GetLook() == look());
    CHECK_EQ(s.session.GetBodies().at(0).graphic, DUKE_SPRITE);
    CHECK_EQ(s.session.GetBodies().at(0).sprite_type, 0x0E);
    CHECK_EQ(drawn(), 0); // (Its tiles not loaded yet)
    s.Tick();
    CHECK(s.session.InCutscene());
    CHECK(s.Flag(0x4B));
    CHECK(look() == (PlayerLook{0x01, DUKE_SPRITE, 0x0E, 0x03}));
    CHECK_EQ(drawn(), DUKE_SPRITE);
    CHECK(s.session.GetEvents().sprites_changed);
    s.Tick();
    CHECK(!s.session.InCutscene());
    CHECK(look() == (PlayerLook{0x00, DUKE_SPRITE, 0x0E, 0x03}));
    CHECK(s.Flag(0x4C));
    s.Tick(3);
    CHECK(look() == (PlayerLook{0x00, DUKE_SPRITE, 0x0E, 0x03}));
    CHECK_EQ(drawn(), DUKE_SPRITE);
}

// (xf stage 3) The swap room: entities 0-2 of TYPE in line 0 facing NE, 3-5 of DUKE_TYPE (the Duke's
// AnimFlags, its size 10) in line 1 facing SW; 2 draws from 1's tiles, 5 from 4's (tile_copy); walls
// (height 15) south of entity 0 (map cells 15,15 and 16,16: in front of it at size 8 and at 10),
// which put it behind the map's tiles (high_priority false), the others in front; entity 0 talkable
RoomGraphics SwapRoom(const std::array<uint16_t, 6>& scripts)
{
    RoomGraphics room = MakeRoom(ROOM);
    room.map.heightmap[3 * 20 + 3] = 0x0F00;
    room.map.heightmap[4 * 20 + 4] = 0x0F00;
    for (std::size_t k = 0; k < scripts.size(); ++k)
    {
        RoomEntity entity = MakeEntity(14 + 2 * static_cast<int>(k), 14, scripts[k]);
        entity.type = k < 3 ? TYPE : DUKE_TYPE;
        entity.palette = k < 3 ? 0 : 1;
        entity.position.facing = k < 3 ? Facing::NORTH_EAST : Facing::SOUTH_WEST;
        entity.tile_copy = k == 2 || k == 5;
        entity.copy_source = k == 2 ? 1 : k == 5 ? 4 : 0;
        entity.has_dialogue = k == 0;
        room.entities.push_back(entity);
    }
    return room;
}

bool SamePose(const SpritePose& a, const SpritePose& b) { return a.animation == b.animation && a.frame == b.frame && a.hflip == b.hflip; }
bool SamePose(const std::optional<SpritePose>& a, const std::optional<SpritePose>& b)
{
    return a.has_value() == b.has_value() && (!a || SamePose(*a, *b));
}

// (xf stage 3) RoomEntities::SwapAppearance (SwapSpriteAppearance): the sprite, sheet, palette and
// its line, pose, animation flags and idle cycle, AnimCtrl (animates, the marks), the poses built
// and checked, the priority, size, height and facing, the tile slots and the type's low byte go
// across, the bodies' size, height, facing, graphic, SpriteType and anim_ctrl with them; where they
// are, IF_NO_ROTATE, the speed, AnimPhase, health and the script stay. The priority stays the other's
// until RebuildPriority (or LoadAllSpriteTiles with the map: the menu's close) works it out from the
// sprite's own place. After [2, 5] (2 drew from 1's tiles, 5 from 4's) 2 draws from 4's and shows
// what was loaded there last, 5 from 1's; LoadAllSpriteTiles gives the slots out by index again, the
// sprites kept.
void SwapFields()
{
    logs.clear();
    const RoomGraphics room = SwapRoom({HALT, HALT, HALT, HALT, HALT, HALT});
    RoomEntities entities(MakeEntityData());
    entities.Spawn(room, nullptr);
    entities.ApplyFlagTables(room, nullptr);
    entities.Place(room);
    CollisionRules rules;
    static_cast<PhysicsRules&>(rules) = MakePhysics();
    SpriteList bodies(1);
    for (std::size_t k = 0; k < entities.GetEntities().size(); ++k)
    {
        bodies.push_back(entities.GetBody(k, room, rules));
    }
    const auto& e = entities.GetEntities();
    CHECK(!e.at(0).high_priority);
    CHECK(e.at(3).high_priority);
    CHECK_EQ(entities.TileOwner(2), 1u);
    CHECK_EQ(entities.TileOwner(5), 4u);
    // Each its own state: 0 holds a pose (anim_ctrl 0), keeps to one orientation, speed 1, phase 5,
    // health 7; 3 animates, speed 2, phase 9, health 9
    entities.SetPose(0, SpritePose{1, 2, true});
    bodies[1].anim_ctrl = 0;
    bodies[1].interact |= SpriteBody::IF_NO_ROTATE;
    bodies[1].speed = 1;
    bodies[1].anim_phase = 5;
    bodies[1].health = 7;
    bodies[4].speed = 2;
    bodies[4].anim_phase = 9;
    bodies[4].health = 9;
    entities.Sync(0, bodies[1], room.map, false);
    entities.Sync(3, bodies[4], room.map, false);
    const RoomEntities::Entity a = e.at(0), b = e.at(3);
    const SpriteBody p = bodies[1], q = bodies[4];
    const int line_a = entities.GetLine(0), line_b = entities.GetLine(3);
    CHECK(!a.animates && b.animates);
    CHECK(a.sprite != b.sprite && a.animation_flags != b.animation_flags && line_a != line_b);
    entities.SwapAppearance(0, 3, bodies);
    for (const auto& [now, was] : {std::pair<std::size_t, const RoomEntities::Entity*>{0, &b}, {3, &a}})
    {
        const RoomEntities::Entity& x = e.at(now);
        CHECK_EQ(x.sprite, was->sprite);
        CHECK(x.sheet == was->sheet);
        CHECK(x.drawable == was->drawable);
        CHECK(x.palette.source == was->palette.source && x.palette.key == was->palette.key);
        CHECK(SamePose(x.pose, was->pose));
        CHECK(SamePose(x.built, was->built));
        CHECK(SamePose(x.checked, was->checked));
        CHECK_EQ(x.animation_flags, was->animation_flags);
        CHECK(x.idle_cycle == was->idle_cycle);
        CHECK(x.animates == was->animates);
        CHECK(x.frame_dirty == was->frame_dirty);
        CHECK(x.tiles_reload == was->tiles_reload);
        CHECK(x.high_priority == was->high_priority);
        CHECK_EQ(x.size, was->size);
        CHECK_EQ(x.height, was->height);
        CHECK(x.position.facing == was->position.facing);
        CHECK(x.own_tiles == was->own_tiles);
        CHECK_EQ(x.type & 0xFF, was->type & 0xFF);
    }
    CHECK_EQ(entities.GetLine(0), line_b);
    CHECK_EQ(entities.GetLine(3), line_a);
    CHECK_EQ(entities.GetRecords().at(0).graphic, q.graphic);
    for (const auto& [now, was, body, other] :
         {std::tuple<std::size_t, const RoomEntities::Entity*, const SpriteBody*, const SpriteBody*>{0, &a, &p, &q}, {3, &b, &q, &p}})
    {
        const RoomEntities::Entity& x = e.at(now);
        // Not swapped
        CHECK(x.position.x == was->position.x && x.position.y == was->position.y && x.position.z == was->position.z);
        CHECK(x.no_rotate == was->no_rotate);
        CHECK_EQ(x.speed, was->speed);
        CHECK_EQ(x.phase, was->phase);
        CHECK(x.alt_bank == was->alt_bank && x.spawn_hflip == was->spawn_hflip && x.walk_backwards == was->walk_backwards);
        const SpriteBody& y = bodies.at(now + 1);
        CHECK(y.centre_x == body->centre_x && y.centre_y == body->centre_y && y.box.x_start == body->box.x_start);
        CHECK_EQ(y.interact, body->interact);
        CHECK_EQ(y.speed, body->speed);
        CHECK_EQ(y.anim_phase, body->anim_phase);
        CHECK_EQ(y.health, body->health);
        CHECK_EQ(y.behaviour_param, body->behaviour_param);
        // Swapped
        CHECK_EQ(y.size, other->size);
        CHECK_EQ(y.height, other->height);
        CHECK_EQ(y.facing, other->facing);
        CHECK_EQ(y.graphic, other->graphic);
        CHECK_EQ(y.sprite_type, other->sprite_type);
        CHECK_EQ(y.anim_ctrl, other->anim_ctrl);
    }
    CHECK_EQ(bodies[1].sprite_type, DUKE_TYPE);
    CHECK_EQ(bodies[4].sprite_type, TYPE);
    // The priority: the other's until worked out again where each is
    CHECK(e.at(0).high_priority && !e.at(3).high_priority);
    entities.RebuildPriority(0, room.map);
    entities.RebuildPriority(3, room.map);
    CHECK(!e.at(0).high_priority && e.at(3).high_priority);
    // The tile slots: [2, 5]; then 4 reloads (its frame now 3) and 2, on 4's slot, shows it; 1 reloads
    // (frame 1) and 5, on 1's, shows that
    entities.SwapAppearance(2, 5, bodies);
    CHECK_EQ(entities.TileOwner(2), 4u);
    CHECK_EQ(entities.TileOwner(5), 1u);
    CHECK(entities.SharesTiles(2) && entities.SharesTiles(5));
    entities.SetPose(4, SpritePose{0, 3, false});
    entities.SetPose(1, SpritePose{0, 1, false});
    entities.ReloadSpriteTiles({4, 1});
    CHECK_EQ(entities.GetShownPose(2).frame, 3u);
    CHECK_EQ(entities.GetShownPose(5).frame, 1u);
    // The menu's close (InitRoomSpriteGfx): the slots by index again, the sprites as they are, every
    // priority from its own place ([0, 3] once more first: each the other's)
    entities.SwapAppearance(0, 3, bodies);
    CHECK(e.at(0).high_priority && !e.at(3).high_priority);
    entities.LoadAllSpriteTiles(SIZE_MAX, &room.map);
    CHECK_EQ(entities.TileOwner(2), 1u);
    CHECK_EQ(entities.TileOwner(5), 4u);
    CHECK_EQ(e.at(2).sprite, DUKE_SPRITE);
    CHECK_EQ(e.at(5).sprite, SPRITE);
    CHECK(!e.at(0).high_priority && e.at(3).high_priority);
}

// (xf stage 3) swap_appearance in the session (RoomCutscenes): [0, 3] after slot 0's frame mark
// moves the mark to 3 (AnimCtrl's word: slot 3 reads $81, slot 0 $01); the scripts' types follow the
// SpriteTypes (the AI dispatch's and Lua's type); a resting sprite keeps the other's priority, one
// reloaded works its own out; [2, 5] exchanges the tile slots, which the menu's close gives out by
// index again, each priority worked out again. self and {self_plus: k} resolve from the caller; one
// that names the player or no entity faults the cutscene as it runs (its caller stops on the record),
// a number that does is refused before it runs, as is a form the templates don't make. A resting
// sprite hidden a while keeps the other's priority, and works its own out as it shows again (not on
// screen the frame before: _keepPriority's PrevScreenX test).
void SwapEvent()
{
    logs.clear();
    {
        auto state = MakeState();
        const RoomGraphics room = SwapRoom({MARK_SWAPPER, HALT, COPY_SWAPPER, HALT, HALT, HALT});
        RoomSession session([room](uint16_t) { return room; }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData(), state);
        session.SetCutscenes(MakeCutscenes());
        session.Enter(RoomGraphics(room), PLAYER);
        const auto e = [&session](std::size_t k) -> const RoomEntities::Entity& { return session.GetEntities().GetEntities().at(k); };
        const auto type = [&session](std::size_t k) { return session.GetBehaviours().GetEntities().at(k).type; };
        CHECK(!e(0).high_priority && e(3).high_priority);
        CHECK(session.CutsceneMissing(SWAP_MARK).empty());
        session.OnTick({});
        CHECK(session.GetEvents().sprites_changed);
        CHECK(state->flags.IsSet(0x40));
        CHECK(state->flags.IsSet(0x41));
        CHECK_EQ(e(0).sprite, DUKE_SPRITE);
        CHECK_EQ(e(3).sprite, SPRITE);
        CHECK_EQ(type(0), DUKE_TYPE);
        CHECK_EQ(type(3), TYPE);
        CHECK_EQ(session.GetBodies().at(1).sprite_type, DUKE_TYPE);
        // 0 rests (its piece buffer's priority, 3's); 3 was marked and reloaded (its own)
        CHECK(e(0).high_priority);
        CHECK(e(3).high_priority);
        CHECK_EQ(session.GetEntities().TileOwner(2), 4u);
        CHECK_EQ(session.GetEntities().TileOwner(5), 1u);
        // The menu: opened, closed
        for (int i = 0; i < 100 && !session.CanOpenMenu(); ++i)
        {
            session.OnTick({});
        }
        CHECK(session.CanOpenMenu());
        session.OnTick(Joypad{.start = true});
        for (int i = 0; i < 100 && !session.InMenu(); ++i)
        {
            session.OnTick({});
        }
        CHECK(session.InMenu());
        session.CloseMenu();
        session.OnTick({});
        CHECK(!session.InMenu());
        CHECK_EQ(session.GetEntities().TileOwner(2), 1u);
        CHECK_EQ(session.GetEntities().TileOwner(5), 4u);
        CHECK_EQ(e(2).sprite, DUKE_SPRITE);
        CHECK(!e(0).high_priority);
        CHECK(e(3).high_priority);
    }
    {
        auto state = MakeState();
        const RoomGraphics room = SwapRoom({PLAYER_SWAPPER, SELF_SWAPPER, OUT_SWAPPER, HALT, HALT, HALT});
        RoomSession session([room](uint16_t) { return room; }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData(), state);
        session.SetCutscenes(MakeCutscenes());
        session.Enter(RoomGraphics(room), PLAYER);
        const auto e = [&session](std::size_t k) -> const RoomEntities::Entity& { return session.GetEntities().GetEntities().at(k); };
        CHECK(session.CutsceneMissing(SWAP_SELF).empty());
        CHECK(session.CutsceneMissing(SWAP_SELF_PLAYER).empty());
        CHECK_MSG(session.CutsceneMissing(SWAP_PLAYER).find("swap_appearance (the player as an operand)") != std::string::npos,
                  session.CutsceneMissing(SWAP_PLAYER));
        CHECK_MSG(session.CutsceneMissing(SWAP_OUT).find("swap_appearance (entity 40, which Room1 hasn't)") != std::string::npos,
                  session.CutsceneMissing(SWAP_OUT));
        CHECK_MSG(session.CutsceneMissing(SWAP_FORM).find("swap_appearance (an operand that isn't") != std::string::npos,
                  session.CutsceneMissing(SWAP_FORM));
        session.OnTick({});
        session.OnTick({});
        // Slot 0: [0, -1], the player: a fault, nothing swapped, its caller on its record
        CHECK(CountLogs("swap_appearance names the player") > 0);
        CHECK(!state->flags.IsSet(0x42) && !state->flags.IsSet(0x45));
        CHECK_EQ(e(0).sprite, SPRITE);
        // Slot 1: [1, 3]
        CHECK_EQ(e(1).sprite, DUKE_SPRITE);
        CHECK_EQ(e(3).sprite, SPRITE);
        CHECK(state->flags.IsSet(0x44));
        // Slot 2: [2, 42]
        CHECK(CountLogs("swap_appearance names entity 42, which Room1 hasn't") > 0);
        CHECK(!state->flags.IsSet(0x43) && !state->flags.IsSet(0x46));
        CHECK_EQ(e(2).sprite, SPRITE);
    }
    {
        auto state = MakeState();
        const RoomGraphics room = SwapRoom({HIDE_SWAPPER, HALT, HALT, HALT, HALT, HALT});
        RoomSession session([room](uint16_t) { return room; }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData(), state);
        session.SetCutscenes(MakeCutscenes());
        session.Enter(RoomGraphics(room), PLAYER);
        const auto& e = session.GetEntities().GetEntities();
        int resting = 0, hidden = 0, shown = 0;
        for (int i = 0; i < 20; ++i)
        {
            session.OnTick({});
            if (!state->flags.IsSet(0x40))
            {
                continue;
            }
            const bool now_hidden = (session.GetBodies().at(1).state_flags & SpriteBody::SF_HIDDEN) != 0;
            // Resting, then hidden: 3's priority (in front); shown again: its own (behind)
            int& count = state->flags.IsSet(0x47) ? shown : now_hidden ? hidden : resting;
            count += e.at(0).high_priority == !state->flags.IsSet(0x47) ? 1 : -100;
        }
        CHECK_MSG(resting > 0 && hidden > 0 && shown > 0,
                  std::to_string(resting) + " " + std::to_string(hidden) + " " + std::to_string(shown));
    }
    {
        // _buildIfMoved's AnimAction1 & $3F: a sprite that hasn't moved but whose last action has
        // move bits (here a cutscene's write) works its own priority out at the redraw (0 again after
        // it, or the frame's own update would see the action change and reload the sprite)
        auto state = MakeState();
        const RoomGraphics room = SwapRoom({ACTION_SWAPPER, HALT, HALT, HALT, HALT, HALT});
        RoomSession session([room](uint16_t) { return room; }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData(), state);
        session.SetCutscenes(MakeCutscenes());
        session.Enter(RoomGraphics(room), PLAYER);
        CHECK_MSG(session.CutsceneMissing(SWAP_ACTION).empty(), session.CutsceneMissing(SWAP_ACTION));
        for (int i = 0; i < 5 && !state->flags.IsSet(0x48); ++i)
        {
            session.OnTick({});
        }
        CHECK(state->flags.IsSet(0x48));
        CHECK_EQ(session.GetEntities().GetEntities().at(0).sprite, DUKE_SPRITE);
        CHECK(!session.GetEntities().GetEntities().at(0).high_priority);
    }
    // _buildIfMoved's ACT_REFRESH (bclr): one rebuild. Set after the swap, the redraw works slot 0's
    // own priority out (behind); set before it and taken by a redraw, the swap's (in front) stays.
    // SF_CARRIED: a rebuild too
    for (const auto& [script, kept] : {std::pair<uint16_t, bool>{SWAP_REFRESHER, false}, {REFRESHER, true}, {CARRIER, false}})
    {
        auto state = MakeState();
        const RoomGraphics room = SwapRoom({script, HALT, HALT, HALT, HALT, HALT});
        RoomSession session([room](uint16_t) { return room; }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData(), state);
        session.SetCutscenes(MakeCutscenes());
        session.Enter(RoomGraphics(room), PLAYER);
        for (int i = 0; i < 5 && !state->flags.IsSet(0x49); ++i)
        {
            session.OnTick({});
        }
        CHECK(state->flags.IsSet(0x49));
        CHECK_EQ(session.GetEntities().GetEntities().at(0).sprite, DUKE_SPRITE);
        CHECK(session.GetEntities().GetEntities().at(0).high_priority == kept);
        CHECK_EQ(session.GetBodies().at(1).action & 0x4000, 0);
    }
    // A support whose Speed's low nibble isn't 0: slot 0, resting on slot 1's head, works its own out
    // each frame; on one of speed 0 it keeps the swap's
    for (const int speed : {1, 0})
    {
        auto state = MakeState();
        RoomGraphics room = SwapRoom({MARK_SWAPPER, HALT, HALT, HALT, HALT, HALT});
        room.entities[1].position = room.entities[0].position;
        room.entities[1].speed = speed;
        room.entities[0].position.z = 16;
        room.entities[0].no_gravity = false;
        room.entities[0].no_pickup = false; // liftable: it looks for its support with its script halted
        RoomSession session([room](uint16_t) { return room; }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData(), state);
        session.SetCutscenes(MakeCutscenes());
        session.Enter(RoomGraphics(room), EntityPosition{18, 18, 8, 8, 0, Facing::SOUTH_WEST}); // (in the window at z 16)
        for (int i = 0; i < 4; ++i)
        {
            session.OnTick({});
        }
        CHECK(state->flags.IsSet(0x40));
        CHECK_EQ(session.GetEntities().GetEntities().at(0).sprite, DUKE_SPRITE);
        CHECK_EQ(session.GetBodies().at(1).underneath, 2);
        CHECK_EQ(session.GetBodies().at(2).speed & 0x0F, speed);
        CHECK(session.GetEntities().GetEntities().at(0).high_priority == (speed == 0));
    }
}

// (xf stage 3) The voice a dialogue's SetSpeaker gives a room character (SwitchCharacter: GetSpeakerSfx
// on the character's slot, the first talkable sprite with it): the type Dialogue & $3FF gives, its
// low byte the live SpriteType. Entity 0 (TYPE, the room's character 0's slot) takes the Duke's
// SpriteType from entity 3 by swap_appearance: the Duke's voice, not its own
void SwapVoice()
{
    logs.clear();
    constexpr uint16_t CHARACTER = 7;
    constexpr uint8_t OWN_VOICE = 0x11, DUKE_VOICE = 0x22;
    auto state = MakeState();
    const RoomGraphics room = SwapRoom({VOICE_SWAPPER, HALT, HALT, HALT, HALT, HALT});
    RoomEntities::Data data = MakeEntityData();
    auto types = std::make_shared<EntityTypes>(*data.types);
    types->at(TYPE).talk_sfx = OWN_VOICE;
    types->at(DUKE_TYPE).talk_sfx = DUKE_VOICE;
    data.types = types;
    data.room_characters = [](uint16_t) { return std::optional<std::vector<uint16_t>>(std::vector<uint16_t>{CHARACTER}); };
    RoomSession session([room](uint16_t) { return room; }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, data, state);
    session.SetCutscenes(MakeCutscenes());
    auto dialogue = std::make_shared<D::DialogueData>(*MakeDialogue(true));
    D::Word speaker;
    speaker.kind = D::Word::Kind::SPEAKER;
    speaker.value = CHARACTER;
    dialogue->cutscenes[0x1C] = D::Action::Script(static_cast<uint16_t>(dialogue->script.size()));
    dialogue->script.push_back(speaker);
    dialogue->script.push_back(Said(SAID));
    session.SetDialogue(dialogue, dialogue::GainItemRules{}, {});
    ScriptBox box;
    session.SetScriptText(&box);
    session.Enter(RoomGraphics(room), PLAYER);
    CHECK(session.CutsceneMissing(SWAP_VOICE).empty());
    for (int i = 0; i < 40 && box.printed.empty(); ++i)
    {
        session.OnTick({});
    }
    CHECK(box.printed == std::vector<uint16_t>{SAID});
    CHECK_EQ(session.GetEntities().GetEntities().at(0).sprite, DUKE_SPRITE);
    CHECK_EQ(box.voice, DUKE_VOICE);
}

// (Cutscene343) The chicken toss's scan. Entities at Z 32 of a flat floor at 0: 0 the caller, 1 beside
// it, 2 and 3 what the cutscene moves away and drops to Z 0 (each scan), 4 left alone
void Respawn()
{
    constexpr uint16_t SPAWN_Z = 32;
    constexpr int COUNT_BYTE = 0x31;
    const auto room = [](uint16_t caller) {
        RoomGraphics r = MakeRoom(ROOM);
        for (int k = 0; k < 5; ++k)
        {
            RoomEntity entity = MakeEntity(14 + 2 * k, 14, k == 0 ? caller : static_cast<uint16_t>(HALT));
            entity.position.z = SPAWN_Z;
            r.entities.push_back(entity);
        }
        r.entities[2].position = EntityPosition{18, 14, 3, 12, SPAWN_Z, Facing::SOUTH_WEST};
        return r;
    };
    struct Run : Session
    {
        explicit Run(RoomGraphics r) : Session({HALT})
        {
            logs.clear();
            session.Enter(std::move(r), PLAYER);
        }
        int Count() const { return state->flags.Byte(COUNT_BYTE); }
        const SpriteBody& Body(std::size_t entity) const { return session.GetBodies().at(entity + 1); }
    };
    // Both placed: back where they spawned, the count 2; their speed and scripts, and 1 and 4, as they were
    {
        Run s(room(RESPAWNER));
        const SpriteBody two = s.Body(2), three = s.Body(3), four = s.Body(4);
        const uint32_t ptr = s.State(2).ptr;
        s.Tick();
        CHECK(!s.session.InCutscene());
        CHECK_EQ(s.Count(), 2);
        CHECK_MSG(CountLogs("stopped (") == 0, "no fault");
        for (const auto& [now, was] : {std::pair<SpriteBody, SpriteBody>{s.Body(2), two}, {s.Body(3), three}, {s.Body(4), four}})
        {
            CHECK_EQ(now.cell_x, was.cell_x);
            CHECK_EQ(now.cell_y, was.cell_y);
            CHECK_EQ(now.centre_x, was.centre_x);
            CHECK_EQ(now.centre_y, was.centre_y);
            CHECK_EQ(now.facing, was.facing);
            CHECK_EQ(now.box.x_start, was.box.x_start);
            CHECK_EQ(now.box.y_end, was.box.y_end);
            CHECK_EQ(now.box.z, SPAWN_Z);
            CHECK_EQ(now.box.z_end, was.box.z_end);
        }
        CHECK_EQ(s.Body(2).speed, 3);
        CHECK_EQ(s.State(2).ptr, ptr);
        // The list's end after the last entity reads $FF, $FF (the walk's stop)
        CHECK(s.Flag(0x50));
        // The caller's Pause 5, its first count in the scan's tick: the next scan 5 ticks on, and so on
        CHECK_EQ(s.State(0).cmd, PAUSE);
        CHECK_EQ(s.State(0).param, 4);
        s.Tick(4);
        CHECK_EQ(s.Count(), 2);
        s.Tick();
        CHECK_EQ(s.Count(), 4);
        s.Tick(5);
        CHECK_EQ(s.Count(), 6);
    }
    // The count is a byte
    {
        Run s(room(RESPAWNER));
        s.state->flags.SetByte(COUNT_BYTE, 0xFF);
        s.Tick();
        CHECK_EQ(s.Count(), 1);
    }
    // With gravity (ResetSpriteActions, before UpdateEntities): slot 3 falls a step, then is put back at
    // Z 32; it falls on from there with its FallRate as it was, a step above the room's with no cutscene
    {
        RoomGraphics r = room(RESPAWNER), still = room(HALT);
        r.entities[3].no_gravity = still.entities[3].no_gravity = false;
        Run s(std::move(r)), control(std::move(still));
        for (int tick = 0; tick < 5; ++tick)
        {
            s.Tick();
            control.Tick();
            CHECK_EQ(s.Body(3).box.z, control.Body(3).box.z + 1);
            CHECK_EQ(s.Body(3).cell_x, 20);
        }
        CHECK(s.Body(3).box.z < SPAWN_Z - 1);
    }
    // The entities after the caller run in the scan's tick, past it: slot 4's cutscene finds slot 3 placed
    {
        RoomGraphics r = room(RESPAWNER);
        r.entities[4].behaviour = PLACE_READER;
        Run s(std::move(r));
        s.Tick();
        CHECK(s.Flag(0x52));
    }
    // The caller overlapping slot 1: its place isn't valid, so none is placed: where they spawned, Z 0
    // and the top the spawn's, nothing counted
    {
        RoomGraphics r = room(RESPAWNER);
        r.entities[1].position = r.entities[0].position;
        Run s(std::move(r));
        s.Tick();
        CHECK_EQ(s.Count(), 0);
        for (const std::size_t k : {2, 3})
        {
            CHECK_EQ(s.Body(k).box.z, 0);
            CHECK_EQ(s.Body(k).box.z_end, SPAWN_Z + 16 - 1);
            CHECK_EQ(s.Body(k).cell_x, 14 + 2 * static_cast<int>(k));
        }
    }
    // Slot 2's place taken by slot 1: placed and counted all the same (its own place isn't looked at)
    {
        RoomGraphics r = room(RESPAWNER);
        r.entities[1].position = r.entities[2].position;
        Run s(std::move(r));
        s.Tick();
        CHECK_EQ(s.Count(), 2);
        CHECK_EQ(s.Body(2).box.z, SPAWN_Z);
        CHECK_EQ(s.Body(2).cell_x, s.Body(1).cell_x);
    }
    // The caller's box over the player's: slot 2 back at Z 0, and the scan over: slot 3 left where it was
    {
        Run s(room(PLAYER_RESPAWNER));
        s.Tick();
        CHECK_EQ(s.Count(), 0);
        CHECK_EQ(s.Body(2).box.z, 0);
        CHECK_EQ(s.Body(2).cell_x, 18);
        CHECK_EQ(s.Body(3).box.z, 0);
        CHECK_EQ(s.Body(3).cell_x, 0x1A);
        CHECK_EQ(s.Body(3).cell_y, 0x18);
    }
    // In a talk there is no caller to validate: refused before it runs; reached at run time (a Lua body's
    // cutscene.run), a fault with its reason
    {
        Session s({HALT}, true, true);
        logs.clear();
        RoomGraphics r = room(HALT);
        r.entities[2].position.z = 0;
        s.session.Enter(std::move(r), PLAYER);
        CHECK(s.session.CutsceneMissing(TOSS).empty());
        CHECK_MSG(s.session.TalkCutsceneMissing(TOSS, false) ==
                      "it has a respawn (it validates its caller's place; a talk's action has no caller)",
                  s.session.TalkCutsceneMissing(TOSS, false));
        std::string why;
        ActionScripts::Run run = s.session.TalkCutscene(LUA_TOSS, false, []() {}, why);
        CHECK_MSG(static_cast<bool>(run), why);
        ActionSequence::Frame frame;
        int frames = 0;
        while (run && run(Joypad{}, frame) && frames < 20)
        {
            ++frames;
        }
        CHECK(CountLogs("a respawn needs its caller") > 0);
        CHECK_EQ(s.state->flags.Byte(COUNT_BYTE), 0);
        CHECK(!s.Flag(0x51));
    }
}

// (API 16) A cutscene 0 of Lua, in the room of its caller (WAITER)
std::shared_ptr<const Cs::CutsceneSet> LuaCutscene(const std::string& lua)
{
    auto set = std::make_shared<Cs::CutsceneSet>(*CutscenesOf({"  - wait: 1\n"}, {}));
    set->cutscenes[0].body = Cs::Value::List();
    set->cutscenes[0].lua = lua;
    return set;
}

// (API 16) The player's appearance from a Lua: body, as PlayerAppearance's from steps; then a segment
// that writes it all again and fails: nothing of it stays, in the state or in the player
void LuaPlayerAppearance()
{
    logs.clear();
    Session s({}, true, true);
    s.session.SetCutscenes(LuaCutscene("player.anim_ctrl = 0x81 player.graphic = 2 player.sprite_type = 0x0E player.anim_flags = 3\n"
                                       "if player.anim_ctrl == 0x81 and player.graphic == 2 and player.sprite_type == 0x0E and "
                                       "player.anim_flags == 3 then set_flag(0x50) end\n"
                                       "cutscene.wait(1)\ncutscene.redraw()\ncutscene.wait(1)\n"
                                       "if player.anim_ctrl == 1 then set_flag(0x51) end\n"
                                       "player.anim_ctrl = 0x80 player.graphic = 0 player.sprite_type = 0 player.anim_flags = 0\n"
                                       "player.graphic = 1\nif player.graphic == 1 then set_flag(0x52) end\nerror('no')\n"));
    RoomGraphics room = MakeRoom(ROOM);
    room.entities = {MakeEntity(14, 14, WAITER)};
    s.session.Enter(std::move(room), PLAYER);
    const auto look = [&s]() -> const PlayerLook& { return s.state->transient.look; };
    const auto drawn = [&s]() {
        const RoomSession::ShownSprite* shown = s.session.GetPlayerSprite();
        return shown ? static_cast<int>(shown->player_graphic) : -1;
    };
    s.Tick();
    CHECK(s.session.InCutscene());
    CHECK(s.Flag(0x50));
    CHECK(look() == (PlayerLook{0x81, DUKE_SPRITE, 0x0E, 0x03}));
    CHECK(s.session.GetPlayer().GetLook() == look());
    CHECK_EQ(s.session.GetBodies().at(0).graphic, DUKE_SPRITE);
    CHECK_EQ(s.session.GetBodies().at(0).sprite_type, 0x0E);
    CHECK_EQ(drawn(), 0);
    s.Tick();
    CHECK(s.session.InCutscene());
    CHECK(look() == (PlayerLook{0x01, DUKE_SPRITE, 0x0E, 0x03}));
    CHECK_EQ(drawn(), DUKE_SPRITE);
    CHECK(s.session.GetEvents().sprites_changed);
    s.Tick();
    CHECK(!s.session.InCutscene());
    CHECK(CountLogs("line 10: no") >= 1u);
    CHECK(!s.Flag(0x51) && !s.Flag(0x52)); // (Undone with the rest)
    CHECK(look() == (PlayerLook{0x01, DUKE_SPRITE, 0x0E, 0x03}));
    CHECK(s.session.GetPlayer().GetLook() == look());
    CHECK_EQ(s.session.GetBodies().at(0).graphic, DUKE_SPRITE);
    CHECK_EQ(s.session.GetBodies().at(0).sprite_type, 0x0E);
    CHECK_EQ(s.session.GetBodies().at(0).anim_ctrl, 1);
    s.Tick(3);
    CHECK_EQ(drawn(), DUKE_SPRITE);
}

// What a swap moves and what stays, of every entity, as text
std::string Appearances(const RoomSession& session)
{
    std::string out;
    for (std::size_t k = 0; k < session.GetEntities().GetEntities().size(); ++k)
    {
        const RoomEntities::Entity& e = session.GetEntities().GetEntities()[k];
        const EntityBehaviours::Entity& b = session.GetBehaviours().GetEntities().at(k);
        const SpriteBody& body = session.GetBodies().at(k + 1);
        for (const int value : std::initializer_list<int>{
                 e.sprite, e.animation_flags, e.idle_cycle, e.type, e.animates, e.size, e.height, static_cast<int>(e.position.facing),
                 e.high_priority, static_cast<int>(e.pose.animation), static_cast<int>(e.pose.frame), e.pose.hflip,
                 session.GetEntities().GetLine(k), static_cast<int>(session.GetEntities().TileOwner(k)), b.type, b.ai_frame_dirty,
                 b.state.refresh_pose, b.state.rotation_pose, b.ai_pose.has_value(), body.graphic, body.sprite_type, body.size, body.height,
                 body.facing, body.anim_ctrl, body.centre_x, body.centre_y})
        {
            out += std::to_string(value) + " ";
        }
        out += "\n";
    }
    return out;
}

// (API 16) cutscene.swap_appearance: every value as the step's leaves it, the pending marks with the
// words they are in; an entity's anim_flags (its idle cycle with them); a segment that writes, swaps
// and writes again, then fails, leaves everything as it was
void LuaSwap()
{
    logs.clear();
    const auto run = [](const std::shared_ptr<const Cs::CutsceneSet>& set, int ticks, std::shared_ptr<GameState> state, auto&& seen) {
        const RoomGraphics room = SwapRoom({WAITER, HALT, HALT, HALT, HALT, HALT});
        RoomSession session([room](uint16_t) { return room; }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData(true), state);
        session.SetCutscenes(set);
        session.Enter(RoomGraphics(room), PLAYER);
        const std::string before = Appearances(session);
        for (int i = 0; i < ticks; ++i)
        {
            session.OnTick({});
            seen(session, i);
        }
        return std::pair<std::string, std::string>{before, Appearances(session)};
    };
    const auto none = [](const RoomSession&, int) {};
    const auto changed = [](const RoomSession& session, int tick) { CHECK(tick != 0 || session.GetEvents().sprites_changed); };
    for (const int ticks : {1, 2, 6})
    {
        const auto steps = run(CutscenesOf({"  - swap_appearance: [0, 3]\n  - swap_appearance: [2, 5]\n  - redraw\n  - wait: 1\n"}, {}), ticks, MakeState(), none);
        const auto lua = run(LuaCutscene("cutscene.swap_appearance(entity(0), entity(3))\ncutscene.swap_appearance(entity(2), entity(5))\n"
                                         "cutscene.redraw()\ncutscene.wait(1)\n"),
                             ticks, MakeState(), changed);
        CHECK(steps.first == lua.first);
        CHECK(steps.first != steps.second);
        CHECK_MSG(steps.second == lua.second, "after " + std::to_string(ticks) + ":\n" + steps.second + "---\n" + lua.second);
    }
    {
        // What follows in the segment is the swapped entity's; the mark goes with AnimCtrl; the same
        // entity twice swaps nothing
        auto state = MakeState();
        run(LuaCutscene("entity(0).anim_ctrl = 0x81 entity(0).anim_flags = 0x24\ncutscene.swap_appearance(entity(0), entity(3))\n"
                        "if entity(3).anim_ctrl == 0x81 and entity(0).anim_ctrl == 1 then set_flag(0x50) end\n"
                        "if entity(3).anim_flags == 0x24 and entity(0).anim_flags == 0x25 then set_flag(0x51) end\n"
                        "if entity(0).type == 2 and entity(3).type == 1 and entity(0).graphic == 2 then set_flag(0x52) end\n"
                        "cutscene.swap_appearance(entity(3), entity(3))\n"
                        "if entity(3).anim_flags == 0x24 then set_flag(0x53) end\n"),
            1, state, [](const RoomSession& session, int) {
                const auto& e = session.GetEntities().GetEntities();
                CHECK_EQ(e.at(0).animation_flags, 0x25);
                CHECK_EQ(e.at(3).animation_flags, 0x24);
                CHECK(!e.at(0).idle_cycle && e.at(3).idle_cycle);
            });
        for (const uint16_t flag : {0x50, 0x51, 0x52, 0x53})
        {
            CHECK_MSG(state->flags.IsSet(flag), "flag " + std::to_string(flag));
        }
    }
    {
        // The failed segment (its first has nothing to undo: the entities after it as before)
        auto state = MakeState();
        logs.clear();
        std::string held;
        const auto failed = run(LuaCutscene("cutscene.wait(1)\nentity(0).anim_flags = 0x24 entity(0).anim_ctrl = 0x80 entity(0).facing = 'NW'\n"
                                            "entity(0).hostile = true entity(0).anim_flags = 0x20\n"
                                            "cutscene.swap_appearance(entity(0), entity(3))\nentity(0).anim_flags = 1 entity(3).anim_flags = 4\n"
                                            "entity(3).facing = 'SE' entity(3).anim_ctrl = 0\ncutscene.swap_appearance(entity(3), entity(4))\n"
                                            "cutscene.swap_appearance(entity(2), entity(5))\nentity(4).anim_flags = 0x25\nset_flag(0x50)\n"
                                            "if entity(4).graphic ~= 1 then log('not swapped') end\nerror('no')\n"),
                                2, state, [&held](const RoomSession& session, int tick) {
                                    if (tick == 0)
                                    {
                                        held = Appearances(session);
                                    }
                                });
        CHECK(CountLogs("line 12: no") >= 1u && CountLogs("not swapped") == 0u);
        CHECK(!state->flags.IsSet(0x50));
        CHECK_MSG(failed.second == held, "\n" + held + "---\n" + failed.second);
        CHECK(failed.first == held);
    }
}

// A script's RotatePlayer draws at once (EB_RotatePlayer's LoadSprites): a player in another form, whose
// tiles only a mark loads, shows turned in the frames of the cutscene the same tick starts
void TurnedFormShows()
{
    auto state = MakeState();
    state->transient.look = PlayerLook{1, DUKE_SPRITE, 0, 1};
    RoomSession session([](uint16_t index) { return MakeRoom(index); }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData(), state);
    session.SetCutscenes(MakeCutscenes());
    RoomGraphics room = MakeRoom(ROOM);
    room.entities.push_back(MakeEntity(14, 14, TURNER));
    session.Enter(std::move(room), EntityPosition{20, 20, 8, 8, 0, Facing::SOUTH_WEST});
    CHECK_EQ(session.GetPlayerSprite()->pose.animation, std::size_t{1});
    session.OnTick({});
    CHECK(session.InCutscene());
    CHECK_EQ(session.GetPlayerSprite()->pose.animation, std::size_t{0});
    CHECK_EQ(state->transient.look.anim_ctrl, 1);
}

// What a swap also takes: a sprite that can't be drawn, the tile place a spawn fixes (own_tiles), the
// frame mark, the records' words, and the colours under a projectile's glow (put back where they went)
void SwapRest()
{
    logs.clear();
    constexpr uint16_t UNSEEN_TYPE = 3;
    RoomEntities::Data data = MakeEntityData();
    auto types = std::make_shared<EntityTypes>(*data.types);
    (*types)[UNSEEN_TYPE] = EntityType{"Unseen", 9, {}, {}, 0, {}, {}}; // (A sprite with no sheet)
    data.types = types;
    RoomGraphics room = SwapRoom({HALT, HALT, HALT, HALT, HALT, HALT});
    room.entities[0].type = UNSEEN_TYPE;
    RoomEntities entities(data);
    entities.Spawn(room, nullptr);
    entities.ApplyFlagTables(room, nullptr);
    entities.Place(room);
    CollisionRules rules;
    static_cast<PhysicsRules&>(rules) = MakePhysics();
    SpriteList bodies(1);
    for (std::size_t k = 0; k < entities.GetEntities().size(); ++k)
    {
        bodies.push_back(entities.GetBody(k, room, rules));
    }
    const auto& e = entities.GetEntities();
    entities.Spawned(3, DUKE_TYPE, 1, bodies[4], room);
    entities.Sync(0, bodies[1], room.map, true);
    const int unlit = e.at(3).palette.key;
    entities.SetProjectilePalette(std::array<uint16_t, 2>{0x00EE, 0x0E0E});
    CHECK(e.at(3).palette.key != unlit);
    std::vector<SpawnRecord>& records = entities.GetRecords();
    records.at(0).size = 2;
    records.at(0).height = 5;
    records.at(0).type = 0x103;
    records.at(3).type = 0x202;
    const SpawnRecord p = records.at(0), q = records.at(3);
    CHECK(p.size != q.size && p.height != q.height && p.graphic != q.graphic && p.palette != q.palette);
    CHECK(!e.at(0).drawable && !e.at(0).own_tiles && e.at(0).frame_dirty);
    CHECK(e.at(3).drawable && e.at(3).own_tiles && !e.at(3).frame_dirty);
    entities.SwapAppearance(0, 3, bodies);
    CHECK(e.at(0).drawable && e.at(0).own_tiles && !e.at(0).frame_dirty);
    CHECK(!e.at(3).drawable && !e.at(3).own_tiles && e.at(3).frame_dirty);
    for (const auto& [now, was, type] : {std::tuple<const SpawnRecord&, const SpawnRecord&, int>{records.at(0), q, 0x102}, {records.at(3), p, 0x203}})
    {
        CHECK_EQ(now.size, was.size);
        CHECK_EQ(now.height, was.height);
        CHECK_EQ(now.graphic, was.graphic);
        CHECK_EQ(now.palette, was.palette);
        CHECK_EQ(now.type, type); // (The low byte: Dialogue's top bits stay)
    }
    entities.SetProjectilePalette(std::nullopt);
    CHECK_EQ(e.at(0).palette.key, unlit);
}

// (API 16) What the frame's draw has still to take of the words a swap exchanges: entity 0's marks, pose
// and TileSource as the Lua wrote them go to entity 3
void LuaSwapPending()
{
    logs.clear();
    const RoomGraphics room = SwapRoom({WAITER, HALT, HALT, HALT, HALT, HALT});
    RoomSession session([room](uint16_t) { return room; }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData(true), MakeState());
    session.SetCutscenes(LuaCutscene("entity(0).facing = 'SE' entity(0).anim_ctrl = 0x81 entity(0).animation = 3 entity(0).tile_source = 0x2000\n"
                                     "cutscene.swap_appearance(entity(0), entity(3))\ncutscene.wait(1)\n"));
    session.Enter(RoomGraphics(room), PLAYER);
    session.OnTick({});
    CHECK(session.InCutscene());
    const auto pending = [&session](std::size_t k) {
        const EntityBehaviours::Entity& e = session.GetBehaviours().GetEntities().at(k);
        return std::array<bool, 5>{e.ai_frame_dirty, e.state.refresh_pose, e.state.rotation_pose, e.ai_pose.has_value(), e.ai_tile_source.has_value()};
    };
    CHECK(pending(0) == (std::array<bool, 5>{}));
    CHECK(pending(3) == (std::array<bool, 5>{true, true, true, true, true}));
}

// What a cutscene writes of the struct is kept, or the cutscene is refused before any of it runs: each
// key (CutsceneRunner.cpp's PLAIN, of one field), of the player and of an entity. Kept: it reads back
// what was written, and again after the player's place was written (SetPosition works their body out
// again from what the player keeps) and a frame went by
void KeptFields()
{
    struct Field
    {
        const char* key;
        const char* value;
        bool player;
        bool entity;
    };
    constexpr Field FIELDS[] = {
        {"x", "0x13", true, true}, {"y", "0x13", true, true}, {"sub_x", "0x05", true, true}, {"sub_y", "0x09", true, true},
        {"rotation", "0xC8", true, true}, {"height", "0x14", true, true}, {"tile_source", "0x20", false, false},
        {"state_flags", "0x20", true, true}, {"speed", "0x03", true, true}, {"anim_ctrl", "0x02", true, true},
        {"sprite_graphic", "0x02", true, false}, {"interact_flags", "0x05", true, true}, {"anim_phase", "0x05", true, true},
        {"z", "0x0010", true, true}, {"centre_x", "0x0123", false, true}, {"centre_y", "0x0123", false, true},
        {"hit_box_x_start", "0x0123", false, true}, {"hit_box_x_end", "0x0123", false, true}, {"hit_box_y_start", "0x0123", false, true},
        {"hit_box_y_end", "0x0123", false, true}, {"fall_rate", "0x85", true, true}, {"jump_rate", "0x07", true, true},
        {"ground_height", "0x0203", true, true}, {"ground_type", "0x04", true, true}, {"anim", "0x000C", true, true},
        {"frame", "0x0008", true, true}, {"animation_frame1", "0x08", true, true}, {"animation_index1", "0x0C", true, true},
        {"behaviour_word", "0x0302", false, true}, {"behav_param", "0x03", false, true}, {"behav_cmd", "0x02", false, true},
        {"queued_action", "0x2001", true, true}, {"action1", "0xC0", true, true}, {"prev_action", "0x2002", true, true},
        {"anim_action1", "0x02", true, true}, {"combat_flags", "0x10", true, true}, {"sprite_type", "0x0E", true, false},
        {"attack_strength", "0x0123", true, true}, {"health", "0x0101", true, true}, {"render_flags", "0x85", true, true},
        {"init_interact_flags", "0x05", false, true}, {"hit_box_z_end", "0x0055", true, true}, {"temp_health", "0x0123", true, false},
        {"repeat_count", "0x07", false, true}, {"anim_flags", "0x03", true, true}, {"init_x", "0x15", false, true},
        {"init_y", "0x15", false, true}, {"init_z", "0x0020", false, true}, {"dialogue", "0x03", false, false},
        {"max_health", "0x0222", true, true},
    };
    for (const Field& field : FIELDS)
    {
        for (const bool player : {true, false})
        {
            const std::string who = player ? "player" : "self";
            const std::string words = "{" + who + ": {" + field.key + ": " + field.value + "}}";
            const std::string when = "  - if: " + words + "\n    then:\n      - set_flag: ";
            Session s({WAITER});
            s.session.SetCutscenes(CutscenesOf({when + "0x050\n  - set: " + words + "\n" + when + "0x051\n" +
                                                (player ? "  - set: {player: {sub_y: 0x09}}\n" : "") + "  - wait: 1\n" + when + "0x052\n"}, {}));
            const std::string missing = s.session.CutsceneMissing(0);
            const bool kept = player ? field.player : field.entity;
            CHECK_MSG(missing.empty() == kept, who + "'s " + field.key + ": " + missing);
            CHECK_MSG(kept || missing.find("the " + who + "'s " + field.key + " (") != std::string::npos, missing);
            s.Tick(2);
            CHECK_MSG(!s.Flag(0x50), who + "'s " + field.key + " is that already");
            CHECK_MSG(s.Flag(0x51) == kept, who + "'s " + field.key + " at once");
            CHECK_MSG(s.Flag(0x52) == kept, who + "'s " + field.key + " a frame later");
        }
    }
}

// Cutscene087's writes (bset #5,Player_Action; bclr #5,Player_PrevAction) are the player's: the action the
// tick's UpdatePlayerSprite poses them by, and the one it was compared with; the next tick clears it
void PlayerAction()
{
    logs.clear();
    Session s({WAITER});
    s.session.SetCutscenes(CutscenesOf({"  - set: {player: {prev_action: 0x2001}}\n  - set: {player: {previous_damage: false}}\n"
                                        "  - if: {player: {prev_action: 0x0001}}\n    then:\n      - set_flag: 0x050\n"
                                        "  - set: {player: {damage: true}}\n"}, {}));
    s.Tick();
    CHECK(s.Flag(0x50));
    CHECK_EQ(s.session.GetPlayer().GetState().action, PlayerAnimation::DAMAGE);
    CHECK_EQ(s.session.GetBodies().at(0).action, PlayerAnimation::DAMAGE);
    CHECK_EQ(s.session.GetPlayer().GetAnimation().GetPreviousAction(), PlayerAnimation::DAMAGE);
    s.Tick();
    CHECK_EQ(s.session.GetPlayer().GetState().action, 0);
}

// LoadSprites on the player (_offScreen, LoadSpriteFrames, _frameLoadSprite): which marks load a new
// graphic's tiles, and whether AC_FRAME_DIRTY is left
void PlayerTileMarks()
{
    struct Case
    {
        bool no_draw, hidden, layout, frame; // IF_NO_DRAW, SF_HIDDEN, RF_LAYOUT_DIRTY, AC_FRAME_DIRTY
        bool loaded, left;
    };
    constexpr Case CASES[] = {
        {false, false, false, false, false, false}, {false, false, true, false, true, false}, {false, false, false, true, true, false},
        {false, false, true, true, true, false},
        // (Hidden: RF_LAYOUT_DIRTY lists them and is cleared as it does, so the other mark alone loads)
        {true, false, false, true, false, false}, {true, false, true, false, false, false}, {true, false, true, true, true, false},
        {false, true, false, true, false, false}, {false, true, true, false, false, false}, {false, true, true, true, false, true},
    };
    for (const Case& c : CASES)
    {
        const auto set = [](const char* key, bool on) { return std::string("  - set: {player: {") + key + (on ? ": true}}\n" : ": false}}\n"); };
        Session s({WAITER});
        s.session.SetCutscenes(CutscenesOf({"  - set: {player: {sprite_graphic: 0x02}}\n" + set("no_draw", c.no_draw) + set("hidden", c.hidden) +
                                            set("layout_dirty", c.layout) + set("frame_dirty", c.frame) + "  - redraw\n  - wait: 1\n"}, {}));
        s.Tick();
        const std::string name = std::to_string(c.no_draw) + std::to_string(c.hidden) + std::to_string(c.layout) + std::to_string(c.frame);
        CHECK_MSG(s.session.InCutscene(), name);
        CHECK_MSG(s.session.GetPlayerTilesGraphic() == (c.loaded ? DUKE_SPRITE : 0), name);
        CHECK_MSG(((s.state->transient.look.anim_ctrl & PlayerLook::FRAME_DIRTY) != 0) == c.left, name);
    }
}

// SetSpriteRotationAnimFlags on the player in a graphic _initAmbush knows: its pose, AIState and CombatFlags
void RotateAmbusher()
{
    for (const bool ambusher : {true, false})
    {
        RoomEntities::Data data = MakeEntityData();
        auto rules = std::make_shared<EntitySpawnRules>(*data.rules);
        if (ambusher)
        {
            rules->spawn_poses[DUKE_SPRITE] = {6, 0, false};
        }
        data.rules = rules;
        RoomSession session([](uint16_t index) { return MakeRoom(index); }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, data, MakeState());
        session.SetCutscenes(CutscenesOf({"  - set: {player: {sprite_graphic: 0x02}}\n  - rotate: {target: player, facing: 0x80}\n  - wait: 1\n"}, {}));
        RoomGraphics room = MakeRoom(ROOM);
        room.entities.push_back(MakeEntity(14, 14, WAITER));
        session.Enter(std::move(room), PLAYER);
        session.OnTick({});
        CHECK(session.InCutscene());
        const SpriteBody& body = session.GetBodies().at(0);
        CHECK_EQ(body.ai_state, ambusher ? SpriteBody::AI_STATE_AMBUSH : 0);
        CHECK_EQ(body.combat_flags, ambusher ? SpriteBody::CF_ALT_ANIM_BANK : 0);
        CHECK_EQ(session.GetPlayer().GetPose().animation, ambusher ? 6u : 1u);
    }
}

// A room's load gives IF_NO_ROTATE to a sprite whose loaded frame is compressed, the player's too
// (_roomLoadSprite, spriterender.asm:285-288), after their Init* fields are kept; a reload in play
// doesn't, the menu's close does again, to the list's end
void CompressedKeepFacing()
{
    logs.clear();
    RoomEntities::Data data = MakeEntityData();
    auto duke = std::make_shared<SpriteSheet>(*data.sheets(DUKE_SPRITE));
    duke->frames.push_back(duke->frames[0]);
    duke->animations[1] = {1, 1, 1, 1}; // (Facing the camera)
    duke->compressed_frames = {1};
    const auto sheets = data.sheets;
    data.sheets = [sheets, duke](uint8_t id) { return id == DUKE_SPRITE ? duke : sheets(id); };
    RoomGraphics room = SwapRoom({HALT, HALT, HALT, HALT, HALT, HALT});
    room.entities.at(3).position.facing = Facing::NORTH_EAST;
    for (const uint8_t graphic : {SPRITE, DUKE_SPRITE})
    {
        auto state = MakeState();
        state->transient.look = PlayerLook{1, graphic, 0, 1};
        RoomSession session([room](uint16_t) { return room; }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, data, state);
        session.Enter(RoomGraphics(room), EntityPosition{20, 20, 8, 8, 0, Facing::SOUTH_EAST});
        const auto kept = [&session] {
            std::string bits;
            for (const SpriteBody& body : session.GetBodies())
            {
                bits += body.interact & SpriteBody::IF_NO_ROTATE ? '1' : '0';
            }
            return bits;
        };
        const std::string player = graphic == DUKE_SPRITE ? "1" : "0";
        CHECK_MSG(kept() == player + "000011", kept());
        CHECK(state->transient.combat.no_rotate == (graphic == DUKE_SPRITE));
        for (const SpawnRecord& record : session.GetEntities().GetRecords())
        {
            CHECK_EQ(record.interact & SpriteBody::IF_NO_ROTATE, 0);
        }
        state->transient.combat.no_rotate = false;
        for (SpriteBody& body : const_cast<SpriteList&>(session.GetBodies()))
        {
            body.interact &= static_cast<uint8_t>(~SpriteBody::IF_NO_ROTATE);
            body.layout_dirty = true;
        }
        for (int i = 0; i < 100 && (i == 0 || !session.CanOpenMenu()); ++i)
        {
            session.OnTick({});
        }
        CHECK_MSG(kept() == "0000000", kept());
        session.EndSpriteList(5);
        session.OnTick(Joypad{.start = true});
        for (int i = 0; i < 100 && !session.InMenu(); ++i)
        {
            session.OnTick({});
        }
        CHECK(session.InMenu());
        session.CloseMenu();
        session.OnTick({});
        CHECK_MSG(kept() == player + "000010", kept());
    }
    // A load in play (a cutscene's load_room)
    RoomGraphics from = MakeRoom(ROOM);
    from.entities.push_back(MakeEntity(14, 14, LOADER));
    RoomSession session([room](uint16_t) { return room; }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, data, MakeState());
    session.SetCutscenes(MakeCutscenes());
    session.Enter(std::move(from), PLAYER);
    CHECK_EQ(session.GetBodies().size(), std::size_t{2});
    for (int i = 0; i < 100 && session.GetBodies().size() == 2; ++i)
    {
        session.OnTick({});
    }
    CHECK_EQ(session.GetBodies().size(), std::size_t{7});
    CHECK(session.GetBodies().at(5).interact & SpriteBody::IF_NO_ROTATE);
    CHECK(!(session.GetBodies().at(4).interact & SpriteBody::IF_NO_ROTATE));
}

// The menu's close loads the sprites' tiles to the list's end (InitRoomSpriteGfx's dbmi): entity 1's
// slot, which 2 (turned away, another pose) draws from too, holds 2's frame as the room loads and
// after a menu, and 1's own after one with the list ended at 2
void MenuTilesToTheEnd()
{
    for (const bool ended : {false, true})
    {
        logs.clear();
        RoomGraphics room = SwapRoom({HALT, HALT, HALT, HALT, HALT, HALT});
        room.entities.at(2).position.facing = Facing::SOUTH_WEST;
        RoomSession session([room](uint16_t) { return room; }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData(), MakeState());
        session.Enter(RoomGraphics(room), PLAYER);
        const RoomEntities& entities = session.GetEntities();
        const SpritePose own = entities.GetEntities().at(1).pose, other = entities.GetEntities().at(2).pose;
        CHECK(own.animation != other.animation);
        CHECK_EQ(entities.GetShownPose(1).animation, other.animation);
        if (ended)
        {
            session.EndSpriteList(2);
        }
        for (int i = 0; i < 100 && !session.CanOpenMenu(); ++i)
        {
            session.OnTick({});
        }
        session.OnTick(Joypad{.start = true});
        for (int i = 0; i < 100 && !session.InMenu(); ++i)
        {
            session.OnTick({});
        }
        CHECK(session.InMenu());
        session.CloseMenu();
        session.OnTick({});
        CHECK(!session.InMenu());
        CHECK_EQ(entities.GetShownPose(1).animation, ended ? own.animation : other.animation);
    }
}

// GetSpeakerSpriteId counts its slots (a dbf with no end test, speakerlookup.asm:6-31): the room
// character's voice is the talkable sprite's with its slot, past the sprite list's end too
void VoicePastTheEnd()
{
    logs.clear();
    constexpr uint16_t CHARACTER = 7;
    constexpr uint8_t DUKE_VOICE = 0x22;
    RoomGraphics room = MakeRoom(ROOM);
    for (const uint16_t script : {LEFTER, HALT, HALT})
    {
        room.entities.push_back(MakeEntity(14 + 2 * static_cast<int>(room.entities.size()), 14, script));
    }
    room.entities.back().type = DUKE_TYPE;
    room.entities.back().has_dialogue = true;
    RoomEntities::Data data = MakeEntityData();
    auto types = std::make_shared<EntityTypes>(*data.types);
    types->at(DUKE_TYPE).talk_sfx = DUKE_VOICE;
    data.types = types;
    data.room_characters = [](uint16_t) { return std::optional<std::vector<uint16_t>>(std::vector<uint16_t>{CHARACTER}); };
    RoomSession session([room](uint16_t) { return room; }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, data, MakeState());
    session.SetCutscenes(MakeCutscenes());
    auto dialogue = std::make_shared<D::DialogueData>(*MakeDialogue(true));
    D::Word speaker;
    speaker.kind = D::Word::Kind::SPEAKER;
    speaker.value = CHARACTER;
    dialogue->cutscenes[0x1C] = D::Action::Script(static_cast<uint16_t>(dialogue->script.size()));
    dialogue->script.push_back(speaker);
    dialogue->script.push_back(Said(SAID));
    session.SetDialogue(dialogue, dialogue::GainItemRules{}, {});
    ScriptBox box;
    session.SetScriptText(&box);
    session.Enter(RoomGraphics(room), PLAYER);
    session.EndSpriteList(1);
    for (int i = 0; i < 40 && box.printed.empty(); ++i)
    {
        session.OnTick({});
    }
    CHECK(box.printed == std::vector<uint16_t>{SAID});
    CHECK_EQ(box.voice, DUKE_VOICE);
}

int main()
{
    CurePalette();
    SpellBook();
    SpellBookRestores();
    SpellBookDropped();
    PieceRules();
    PieceTones();
    FrozenFrames();
    Capability();
    HandOver();
    YesNo();
    FadeWhite();
    LoadRoom();
    WriteBox();
    LuaCutscenes();
    InsideAi();
    FrozenSprites();
    Loops();
    TalkRefusals();
    TalkLoadRules();
    WorldFields();
    EndList();
    EachToTheEnd();
    RestoreBgm();
    PrintTextBox();
    BoxSteps();
    BoxLifetime();
    DialogueRefusals();
    TalkFrame();
    TalkRoomLoad();
    TalkLuaLoad();
    BoxHandOver();
    HeldSinceTheMenu();
    StartHeldThrough();
    Bells();
    LuaDialogue();
    ItemPostUseDialogue();
    ItemPostUseRoomLoads();
    CutsceneView();
    SoundOrder();
    TalkAbandons();
    FailedLoadLit();
    EntityAnimFlags();
    PlayerAppearance();
    KeptFields();
    PlayerAction();
    PlayerTileMarks();
    RotateAmbusher();
    SwapFields();
    TurnedFormShows();
    SwapRest();
    CompressedKeepFacing();
    SwapEvent();
    LuaPlayerAppearance();
    LuaSwap();
    LuaSwapPending();
    SwapVoice();
    PlayerReads();
    Respawn();
    VoicePastTheEnd();
    MenuTilesToTheEnd();
    std::printf("cutscene_session_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
