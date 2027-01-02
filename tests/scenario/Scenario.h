#ifndef _TESTS_SCENARIO_SCENARIO_H_
#define _TESTS_SCENARIO_SCENARIO_H_

// A scenario file (scenarios/*.yaml, design §9.4): a room of the user's archive, changed as the
// scenario says, the player placed in it, and the joypad for each frame; what the engine's trace
// must show (expect), which the model's must show too (scenario_test checks both); and how the
// reference model runs it. Read with yaml-cpp.
//
//   id: A-S2                          # the snapshot's name (snapshot.py writes <id>.txt)
//   name: A crate on the head (without behaviours)
//   releases: [US]                    # each needs --archive RELEASE=...; the model's Config by
//                                     # release (EUR, DE and FR are US's)
//   archive: LONG                     # optional: the archive's name, if not the release's
//   room: 22
//   player: {x: 552, y: 616, z: 16, facing: SW}   # centre in sixteenths, z; and optionally
//                                     # playback: off, lock or {sequence: N}: the controller playback
//                                     # once the room has loaded, on both sides (stopped, W $00FE, or
//                                     # PlaybackInput(N): the engine's ControllerPlayback, the model's
//                                     # controllerPlayback / lsgm::PlaybackInput)
//   entities:                         # optional: by 1-based slot, fields to change; or inject one
//     - {slot: 1, z: 96, behaviour: 1}
//     - {inject: {type: 22, x: 456, y: 536, z: 31, facing: NE, speed: 0, flags: {no_gravity: true}}}
//   cells:                            # optional: heightmap words, map space
//     - {x: 34, y: 35, word: 0x0200}
//   frames: 16                        # the trace ends sooner at a room change
//   input:                            # runs of frames; buttons up/down/left/right/a/b/c; the last
//     - {frames: 3, buttons: []}      # run lasts to the end
//     - {frames: 1, buttons: [b]}
//     - {frames: 12, buttons: [down, right]}
//     - {frames: 40, buttons: [a], every: 2}  # optional every: pressed on the first frame of each
//                                     # every, let go on the others (a textbox's presses); the
//                                     # run after it, or the end, starts let go
//     - {release: JP, frames: 30, buttons: [a], every: 2}  # optionally one release's only (its
//                                     # dialogue's text is its own length): the other releases skip it
//   behaviours: run                   # optional: the entities' behaviour scripts run (gameloop.asm:37
//                                     # UpdateEntities, the default), or frozen: :37 is skipped, the
//                                     # rest of the frame as it is (RoomSession::SetBehavioursFrozen)
//   run_from: 30                      # optional, with run: frozen before this frame, run from it on
//   enter: debug                      # optional: how the engine enters the room (RoomSession::
//                                     # EnterMode): game (the default: LoadRoom_0's bookkeeping on
//                                     # the state), or debug (Page Up and Down's browse: the
//                                     # scratch flags cleared, not the story's bookkeeping)
//   arrival: pit                      # optional: the player comes in as a room change brings them,
//                                     # from the player's x/y/z (where they were in the room left):
//                                     # pit, down a pit (LoadRoom_0's mode 1: SetPlayerArrivalZ,
//                                     # then InitSprites; RoomSession::Enter with a FALL); none (the
//                                     # default): standing at the player's z
//   seed: 0x1234                      # optional: g_RNG as frame 0 starts (default 0), both sides
//   previous_room: 810                # optional, with previous_music: the room the player was in
//   previous_music: 0x1D              # before (the engine enters it first, at its start, in a game
//                                     # load) and the track it played, which must be the engine's
//                                     # then: g_BGM as this room's actions read it, the model's input
//                                     # (LoadRoomMusic runs after them). Without them both read 0
//   original_room: 630                # optional: g_OriginalRoom as the room loads, both sides
//                                     # (default the room: entered by its own name)
//   pad2: 0xE0                        # optional: the second pad held from the load on
//                                     # (g_Controller2State), the model's alone: the engine never
//                                     # holds it (decisions: no second pad)
//   playback: 0x00FE                  # optional: g_ControllerPlayback as the room loads, the
//                                     # model's alone: the engine's load starts none (it skips the
//                                     # intro, whose input lock is $00FE). With pad2 or playback the
//                                     # two sides load different rooms: their traces aren't
//                                     # compared, and an expectation is one side's (side:)
//   room_actions: false               # optional: the room loads without its room actions on both
//                                     # sides (rooms/room_actions.yaml, the ROM's chain): a load the
//                                     # game never makes, for a scenario about something else in a
//                                     # room whose actions take away the sprites it uses
//   flags: [0x139, 0x127]             # optional: the game's flags set in the new game before the
//                                     # room loads (its tile swaps and the scripts read them); the
//                                     # model takes g_Flags as the engine's state has it then
//   chests: [0x20, 0x21]              # optional: chests opened in the new game (g_ChestOpenFlags'
//                                     # indices), or all: every one; the model takes them as the
//                                     # engine's state has them once the room has loaded (the
//                                     # refill room's closed again), its snapshot's chests spawned
//                                     # opened and with their ChestIndex (snapshot.py, as _chkChest)
//                                     # (the action button opens no more on the model's side)
//   items: {0x1D: 1}                  # optional: items carried in the new game (id: count; 0: carried
//                                     # once and used up) before the room loads; the model takes
//                                     # g_Inventory as the engine's state has it then
//   health: 0x100                     # optional: the player's health in the new game (else its
//                                     # own), both sides (a goddess statue heals only below the
//                                     # maximum)
//   status: 0x01                      # optional: g_PlayerStatus in the new game (both sides: the
//                                     # model's paralysis roll reads it)
//   max_health: 0x1000                # optional: the maximum health in the new game (likewise)
//   equip: {sword: 2, ring: 0x10}     # optional, both sides: the equipment in the new game
//                                     # (g_EquippedSword, g_EquippedRing; else none: the model's
//                                     # action button reads them, M0)
//   equip: {boots: 6, armour: 0x0B}   # optional, both sides: g_EquippedBoots (the damage floors'
//                                     # blocks) and g_EquippedArmour (the engine's defence for it,
//                                     # GameRules::PlayerDefence, is the model's Player_Defence)
//   sword_charge: 0x3200              # optional, both sides: g_SwordChargeMeter in the new game
//   golden_statue_timer: 3            # optional, both sides: g_GoldenStatueTimer in the new game
//   gold: 100                         # optional, both sides: g_Gold in the new game
//   locks: [attack]                   # optional, both sides: g_LockPlayerActions' bits set in the
//                                     # new game (pickup, attack; menu, the engine's alone: model:
//                                     # false)
//   player_look: {graphic: 0x4D, anim_ctrl: 1, sprite_type: 0x0E, anim_flags: 9}   # (xf stage 5)
//                                     # optional, engine alone (model: false): the player's
//                                     # appearance (GameState::Transient::look) as the scene that
//                                     # transformed them left it, before the room loads (each 0 if
//                                     # not given)
//   item_use: {frame: 2, item: 0}     # optional, engine alone (model: false): Start pressed on that
//                                     # frame opens the menu; once it shows, the item is used as the
//                                     # menu does after its use string (items/ItemUseRunner.h's
//                                     # ItemUseMenu: the extra text, then UseItem), each text answered
//                                     # on the frame it shows, then the menu closes (post-use armed or
//                                     # not). skip: true answers the extra text with B held (the
//                                     # B-skip). The trace watches item_being_used then, and item_text
//                                     # (from the frame after the use: the last string it printed,
//                                     # as its handler has the id, -1 none). As a list of
//                                     # them each with a release: R, each release's own
//   menu: {frame: 130}                # (xf stage 3) optional, engine alone (model: false): Start
//                                     # pressed on that frame opens the menu; once it shows, it
//                                     # closes, nothing used (RoomSession::CloseMenu: InitRoomSpriteGfx
//                                     # and the fade in are the next frames')
//   menu: {frame: 130, boots: 8}      # optionally with other boots worn as it closes (its Equip
//                                     # screen's choice, GameRules::Equip; 0 none)
//   guard: true                       # (xf stage 3) optional, engine alone (model: false): with the
//                                     # controller playback's softlock guard on, as in play
//                                     # (RoomSession::SetPlaybackGuard); off by default
//   friday_events:                    # optional, engine alone (model: false): Friday's animation
//     - {frame: 0, current: 0x01, next: 0x11}   # started before a frame's tick, as the game's code
//                                     # writes g_FridayAnimation1 (current) and 2 (next): either or
//                                     # both (friday/Friday.h); the trace watches her then (below)
//   hold:                             # optional, engine alone: frames the session holds, as main does
//     - {from: 10, to: 19}            # while its text reads (RoomSession::Hold: the frame
//                                     # counted, nothing run but Friday's animation; the trace's
//                                     # per-tick fields stay the last tick's)
//   flag_events:                      # optional: flags set or cleared before a frame's tick, on both
//     - {frame: 10, set: [8], clear: []}   # sides, standing in for what sets them in the game (a
//                                     # cutscene, WaitForCondition's AI): not in that frame's flags;
//                                     # release: R, optionally, one release's only
//   list_end_events:                  # optional: the sprite list ended at entity slot (0 the room's
//     - {frame: 30, slot: 3}          # first) before a frame's tick, on both sides, standing in for
//                                     # UnlockDoor's $FFFF over its X:Y (the engine's
//                                     # RoomSession::EndSpriteList, the model's Ram::Terminate of the
//                                     # slot's model slot); the frame's controller read still adds the
//                                     # d6 of the last LoadSprites, as the Key's mid-frame write leaves it
//   player_places:                    # optional: the player placed before a frame's tick, on both
//     - {frame: 40, to: 44, at: 4, x: 0, y: 24, z: 0, facing: NE}   # sides (beside a boss that
//                                     # keeps away, or past a walk): any of x, y (centre, sixteenths),
//                                     # z and facing, their box and ground cell as CalcSpriteHitbox
//                                     # makes them, the rest as it was. at: x, y and z count from that
//                                     # entity's (its 1-based slot; one left out: the entity's own).
//                                     # to: each frame to that one (else the one), but not during a
//                                     # cutscene; release: R, optionally, one release's only
//   scripts:                          # optional: behaviour scripts in place of the archive's, by
//     14: [Jump, {MoveTimed: {Ticks: 32}}]   # index, as entities/behaviours/ writes them (the
//                                     # engine reads them from the archive, the model from
//                                     # snapshot.py's encoding)
//   lua:                              # optional: files under lua/ laid over the archive's (lua.yaml
//     lua.yaml: |                     # and modules), on both sides (docs/lua_api.md)
//       api: 1
//       ...
//   files:                            # (EB fix-up) optional, engine alone (model: false): archive
//     entities/enemy_ai/GhostGen.lua: |   # files replaced whole (the model's snapshot isn't), for
//       -- ai_api: 13                 # what the engine runs from the data (a mod's body, a helper)
//       ...
//   edits:                            # (EB fix-up) optional, engine alone: an archive file's text
//     - {file: cutscenes/helpers.yaml, replace: "sound: 0x77", with: "sound: 0x78"}   # with each
//                                     # occurrence replaced (one at least, else an error)
//   lua_conditions:                   # optional: Lua conditions by id, which the harness's
//     200:                            # WaitForCondition binding runs (tests/lua/LuaConditionBinding.h)
//       name: ViewProbe               # on both sides, until the condition files reach the engine (the
//       lua: |                        # WaitForCondition step); any other id stays a command the
//         return false                # engine doesn't run
//   watch:                            # optional: trace fields compared frame by frame, for expect:
//     flags: [0x3F0]                  # flag.<id> (0/1, the id as written here)
//     items: [0]                      # item.<id>: its count (-1 never carried), the engine's alone
//     vars: [n]                       # var.<name> (a lua.yaml variable)
//     sword: true                     # (M0) the sword's state after the frame, on both sides (the
//                                     # model runs the release's own :31, :33, :34 and EB_Loot,
//                                     # ModelCombat.h): swing_frame (g_SwordSwingFrame), sword_mask
//                                     # (g_SwordButtonMask), sword_charge (g_SwordChargeMeter),
//                                     # charged_sword (g_ChargedSword) and gold (g_Gold)
//     action: true                    # the action button's state, the engine's alone (model: false):
//                                     # player.animation, player.frame, player.hflip (the pose),
//                                     # swing_frame (g_SwordSwingFrame), sword_mask (g_SwordButtonMask),
//                                     # sword_charge, charged_sword, golden_statue_timer, and the
//                                     # texts the action printed this frame: texts (how many),
//                                     # text.speaker, text.slot (-1 for none), text.sign (1 for a
//                                     # wall sign's) and text.string (its string id, -1 none),
//                                     # text.shop (1 a shop's placeholder), text.item, text.number
//                                     # (-1 none); shop_item (g_ShopItemId), gold, shop_event (the
//                                     # door's shop event: 1 OnEnter, 2 OnLeave, 3 OnSteal, 0 none); the
//                                     # carry: carry_phase (g_CarryPhase), carried (the carried
//                                     # sprite's index, -1 none), throw_behaviour (g_ThrowBehaviour);
//                                     # action_sound (the first music command the action's frames
//                                     # played this frame, -1 none: the jingle, RestoreBGM's track);
//                                     # palette.0 to palette.15 (the room palette's colours shown:
//                                     # NoMoneyDarken, a lit room's) and action.darkness (the inn's
//                                     # fades: 0 none to 7 black)
//     wave: [24, 104]                 # The Spell Book's ripple, the engine's alone (model: false):
//                                     # wave (1 while it runs, else 0) and wave.<line> for these
//                                     # lines of the game's screen: how far each moves right, in whole
//                                     # pixels, as the game adds it to the scroll
//     friday: true                    # Friday's animation after the frame, the engine's alone
//                                     # (model: false): friday.current, friday.next,
//                                     # friday.framecount, friday.x, friday.y, friday.steps; and what
//                                     # the frame's step did: friday.stepped (0/1), friday.tiles (the
//                                     # loads), friday.frame (the first load's frame, -1 none),
//                                     # friday.sound (the first sound, -1 none), friday.cram (the
//                                     # colours written), friday.colour (the first, -1 none);
//                                     # friday.line0.0 and friday.line0.15 (CRAM line 0's colours 0
//                                     # and 15 after the step: RoomSession::GetPalette, her writes
//                                     # applied); and blanked (the screen, 0/1)
//     faint: true                     # The collapse's end and after (CB4), the engine's alone
//                                     # (model: false): faint.collapse (the frame's
//                                     # LoadPlayerSpecialAnimation: 0 not running, 1 the count, 2 a
//                                     # pose, 3/4 the duel's, 5 the rescue, 6 the stall, 7 the revive,
//                                     # 8 game over; -1 not called), faint.revived (the health healed,
//                                     # -1 none), faint.busy (the frame not over), game_over, darkness
//                                     # (0-7), room, player.animation/frame/hflip, action_sound
//     cutscene: true                  # The cutscenes (C7-8), the engine's alone (model: false):
//                                     # cutscene (the one running after the frame, its index; -1
//                                     # none), cutscene.started (the one started this frame, -1),
//                                     # cutscene.ended (the one that ended this frame, -1),
//                                     # cutscene.abandoned (0/1: it ended abandoned), darkness (-7
//                                     # white to 7 black), blanked (the screen, 0/1), room,
//                                     # original_room (g_OriginalRoom)
//     pose: true                      # The player's pose after the frame, on both sides:
//                                     # player.animation, player.frame (AnimationIndex and
//                                     # AnimationFrame / 4: the engine's shown pose, the model's RAM)
//                                     # and player.hflip (TileSource's TS_HFLIP). The model doesn't run
//                                     # :43's UpdatePlayerSprite: only for a player whose pose only the
//                                     # collapse (:45) writes (standing still, or frozen)
//     status: true                    # The status effects after the frame (CB5), on both sides:
//                                     # status.poison_steps, status.poison_hits_left,
//                                     # status.paralysis_timer, status.boots_steps (g_StepCounter),
//                                     # status.icon_counter (g_StatusAnimCounter), status.icon (VRAM
//                                     # $A280's frame: 0 none, else 1 + its index, Poison 0-3,
//                                     # Confusion 4-7, Paralysis 8-11, Curse 12-13), status.icon_shown
//                                     # (the icon drawn this frame: that index, -1 none) and
//                                     # status.palette0 (the room line's colour 0 shown: the poison's
//                                     # flash, put back by the next frame's start)
//     quake: true                     # (CB11) the Gaia quake and the effect tiles after the frame, the
//                                     # engine's alone (model: false): quake (1 while GaiaEffect's set
//                                     # piece runs), quake.pieces (its debris entries with a tile),
//                                     # quake.first (the entry the first takes, -1 none), quake.shake
//                                     # (the planes' scroll offset), quake.waves, vdp_entries (the
//                                     # sprite table entries from 16 the frame's LoadSprites filled),
//                                     # effect.f180 and effect.9880 (the tiles VRAM's $F180 and $9880
//                                     # hold: 0 none, 1 Magic, 2 Ice, 3 Thunder, 4 Gaia, 5 coins),
//                                     # equipped_sword, overlay.<N> (sprite N's hit overlay frame:
//                                     # 0 the player, else the 1-based slot; -1 none), palette2.13
//                                     # (a cutscene's colour over the player's line's 13, -1 none)
//     boss: true                      # (CB12B) the bosses' set pieces after the frame, the engine's
//                                     # alone (model: false): shake (1 while ScreenShake's 128
//                                     # frozen frames run), shake.offset (the planes' scroll offset),
//                                     # cram.0 and cram.15 (line 0's colours 0 and 15 shown: Gola's
//                                     # writes), pal3.2 (line 3's colour 2 from LoadPal3Low, -1 none)
//     ai: true                        # (EB fix-up) each entity's enemy AI side after the frame, the
//                                     # engine's alone (model: false): ai.<N>.sprite (the sprite its
//                                     # sheet is drawn from), ai.<N>.type (its body's SpriteType),
//                                     # ai.<N>.line (its palette line, the room's lists'),
//                                     # ai.<N>.anim_ctrl (AnimCtrl's low bits), ai.<N>.frame_dirty
//                                     # (AC_FRAME_DIRTY the AI set), ai.<N>.repeat_word,
//                                     # ai.<N>.tile_source (-1 none: a room's sprite),
//                                     # ai.<N>.drawable and ai.<N>.anim_flags (AnimFlags: its
//                                     # sheet's as it spawned, or a cutscene's write);
//                                     # (xf stage 3) ai.<N>.tile_owner (the 1-based slot whose
//                                     # tiles it draws from: a tile_copy's source, a swap's other),
//                                     # ai.<N>.priority (1 in front of the map's tiles) and
//                                     # ai.<N>.script_type (the behaviours' type: Dialogue & $3FF,
//                                     # its low byte the live SpriteType); N the 1-based slot; ai.bodies and
//                                     # ai.entities (the sprite list's slots after the player and
//                                     # the AI's entities: the behaviours' own lists' lengths)
//     look: true                      # (xf stage 5) the player's appearance after the frame, the
//                                     # engine's alone (model: false): player.graphic,
//                                     # player.anim_ctrl, player.sprite_type, player.anim_flags (the
//                                     # state's), player.no_draw (IF_NO_DRAW), locks
//                                     # (g_LockPlayerActions), player.tiles_graphic (the graphic the
//                                     # player is drawn with: what LoadSprites last loaded; -1 not
//                                     # listed), player.palette_changed (the event's 0/1),
//                                     # in_menu (0/1: the menu open) and room
//     sound: true                     # (M) the sound queue, the engine's alone (model: false), fed
//                                     # with each session tick's sounds as main.cpp feeds it
//                                     # (QueueSessionSounds, Friday's, the item use's menu sounds),
//                                     # one entry a VBlank (SoundQueue): sound.sent (the commands
//                                     # sent to the driver in the frame's VBlanks, "$2F $41", "" for
//                                     # none; a statue's or RestorePalette0's extra ticks are VBlanks
//                                     # too), sound.top (g_BGMStack's top: the music last sent) and
//                                     # music (g_BGM, RoomSession::GetMusic; -1 none). previous_room's
//                                     # music is queued and sent before frame 0, the room's own load
//                                     # queued for frame 0. Main's own sounds aren't here: the talk
//                                     # blips (DialogueBox's) and the debug keys'
//     view: true                      # where the view is centred after the frame, the engine's alone
//                                     # (model: false): view.x, view.y (RoomSession::GetCameraAnchor,
//                                     # the player's anchor but while a scene holds the view)
//   status_counts: {poison_hits_left: 8, paralysis_timer: 1200}   # optional: those counts as the
//                                     # room has loaded (poison_steps, poison_hits_left,
//                                     # paralysis_timer, boots_steps; the load clears poison_steps)
//     draw: [0, 7, 8]                 # draw.<N>: where sprite N (0 the player, else the 1-based slot)
//                                     # is drawn among these, 0 in front of the others; -1 not drawn
//                                     # (RoomSession::GetSprites). The engine's alone (model: false):
//                                     # the model doesn't project or sort sprites
//     drawn: [0, 8]                   # What the engine DRAWS of sprite N (0 the player, else the
//                                     # 1-based slot) after the frame (tests/SessionDraw.h: a RoomView
//                                     # rendered headless, given the session's sprites by main.cpp's
//                                     # glue, src/SessionSprites.h, and read back at the place and in
//                                     # the colours the session has for it): drawn.<N> (1 if at least
//                                     # half of a frame of its sheet shows there in its colours),
//                                     # drawn.<N>.frame (that frame, its sheet's index; -1 none),
//                                     # drawn.<N>.hflip (1 mirrored), drawn.<N>.posed (1 if it's
//                                     # the frame and the flip its pose has now; an entity's shown
//                                     # pose, RoomEntities::GetShownPose), drawn.<N>.palette (the
//                                     # colours that frame shows in: 0 the room's, 1 the player's,
//                                     # Nigel's line 2, 2 + K the entities' own palette K; -1 not
//                                     # shown), drawn.<N>.dx and
//                                     # .dy (where it shows from where it stands: one not shown
//                                     # there is looked for within 3 pixels; 0 not shown); and
//                                     # drawn.missing (with drawn: or screen:, the frame's draws the
//                                     # view had no sheet, frame or palette for: not drawn). The
//                                     # engine's alone, in a model scenario too: not compared with the
//                                     # model's trace, and their expectations check the engine's.
//                                     # scenario_test --draw-shots DIR saves each such frame's render
//                                     # (<id>_<release>_<frame>.bmp)
//     screen: true                    # The frame as the engine DRAWS it in its colours (SessionDraw::
//                                     # LookAtScreen: the session's fade and effect, the room's line
//                                     # as the session has it, the HUD over it): drawn.backdrop (the
//                                     # Genesis colour drawn where neither layer nor sprite is: the
//                                     # game's CRAM line 0 colour 0, VDP register 7 $00), drawn.flat
//                                     # (1 if every pixel no sprite draws is in the backdrop's colour:
//                                     # the whole play area one colour, as the poison's flash leaves
//                                     # it), drawn.black (1 if a pixel no sprite draws is black),
//                                     # drawn.sprites.brightest (the brightest Genesis colour the
//                                     # sprites draw, the room's layers hidden; -1 none),
//                                     # drawn.hud.brightest and drawn.hud.darkest (the Genesis colours
//                                     # the HUD draws, brightest and darkest). The engine's alone, as
//                                     # drawn: is (--draw-shots also saves <id>_<release>_<frame>_screen.bmp)
//   view: {width: 640, height: 360}   # optional: the view the sprites are listed for (default the
//                                     # game's screen, 320x224: RoomSession::SetViewSize)
//   model: true                       # false: the engine alone
//   cutscenes: true                   # false: the engine runs no cutscene actions (StartLoCutscene
//                                     # and StartHiCutscene stop their scripts, as the model does:
//                                     # it doesn't run them), for a model scenario about something
//                                     # else that reaches one; true (the default) as main runs them
//   dialogue: true                    # false: the talks, signs and shops show the placeholder texts
//                                     # (no script runs); true (the default) as main runs them, the
//                                     # scripts printing in a headless TextPrinter (the pad's A, B,
//                                     # C, Left and Right go on with the text and the prompts)
//   through_doors: false              # (CB13) true, engine alone (model: false): a room change
//                                     # doesn't end the trace; the frames go on in the room it loads
//   model_snapshot: A-S2              # optional: the model runs that scenario's snapshot...
//   model_slots: {20: 5}              # ...the engine's sprite 20 standing for the model's slot 5
//                                     # (sprites not named are the model's own slots; those the
//                                     # model hasn't are left out of the comparison)
//   expect:                           # on the engine's trace, from frame `from` on: equals for
//     - {field: slot5.z, from: 0, values: [47, 47, 47]}   # each frame to `to` (from by default),
//     - {field: slot5.underneath, from: 1, to: 10, equals: 0}   # or values frame by frame;
//     - {release: JP, field: pending_hit, from: 0, equals: none}   # optionally one release's only;
//     - {field: player.action, mask: 0x1000, from: 0, to: 5, equals: 0}   # mask: the bits compared
//     - {side: model, field: slot2.facing, from: 0, equals: 0xC0}   # side: engine or model, that
//                                     # side's trace alone (by default both)
//     - {field: drawn.3.frame, from: 5, to: 90, same_as: drawn.2.frame}   # (xf stage 3) same_as:
//                                     # another field's value on the same frame
//
// Fields (Fields()): frames (the trace's length, compared once), slots (the room's sprites: those
// before the end of the list as it loaded, or every one where the release keeps the slots after a
// flag pass's end, those behind the end too; a run-time end keeps them all), rng, player.<cx|cy|z|head|facing|
// action|fall_rate|jump_rate|speed|collided|underneath|floor|ground>, slot<N>.<z|z_end|fall_rate|action|underneath|
// facing|animation|frame|hflip|cx|cy|speed|no_rotate|phase|jump_rate|state_flags|interact|x|y|script|
// offset|cmd|param|stop|health|combat> (N the list index: 1 the room's first entity), pending_hit (none or
// strength/slot), pending_hit.strength, pending_hit.slot, pending_hit.code, floor_event (none or its
// kind), floor_event.riding, floor_event.fall_sound, floor_event.room, floor_event.original (none
// if the change wrote none), sounds (space-separated), flags ("+313 -41"),
// tile_swaps (space-separated), heightmap_hash, map_hash, hurt_timer, special_animation, status, player_flags, hit_effect (CB10), hit_taken (none or strength/slot),
// hit_taken.code, hit_taken.damage, controls (the pad
// after :26), playback.word, playback.offset, and the watched flag.<id>,
// var.<name>, wave, wave.<line>, draw.<N>, drawn.<N>(.frame, .hflip, .posed, .palette, .dx, .dy), drawn.missing, drawn.backdrop, drawn.flat, drawn.black, drawn.sprites.brightest, drawn.hud.(brightest, darkest) and item.<id> (and item_being_used and item_text, with item_use:; friday.* and blanked, with
// watch: friday; sound.sent, sound.top and music, with watch: sound; view.x and view.y, with watch: view). Numbers compare as
// numbers (0x0200 equals 512).
// A field from an engine hook the engine hasn't (Trace.h) reads trace::HOOK_MISSING; stop's "" reads
// "none".

#include "Trace.h"

#include "PlayerLook.h"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace scenario
{
    // Joypad bits (controls.inc), as the model takes them
    constexpr uint8_t BUTTON_UP = 0x01, BUTTON_DOWN = 0x02, BUTTON_LEFT = 0x04, BUTTON_RIGHT = 0x08, BUTTON_B = 0x10,
                      BUTTON_C = 0x20, BUTTON_A = 0x40;

    struct EntityChange
    {
        int slot = 0; // 1-based; 0 for an injected entity, which goes after the room's
        std::optional<int> type, x, y, z, speed, behaviour, dialogue, palette;
        std::optional<std::string> facing; // NE, SE, SW, NW
        std::map<std::string, bool> flags;
    };

    struct CellChange
    {
        int x = 0, y = 0;
        uint16_t word = 0;
    };

    struct FlagEvent
    {
        int frame = 0;
        std::vector<int> set, clear;
    };

    struct ListEndEvent
    {
        int frame = 0;
        int slot = 0; // the room's entity (list index slot + 1)
    };

    struct PlayerPlace
    {
        int from = 0, to = 0;
        std::optional<int> at; // the entity (1-based) x, y and z count from
        std::optional<int> x, y, z;
        std::optional<std::string> facing;
        std::optional<std::string> release;
    };

    // Where a player_places entry puts the player: here is where they are, at the entity it counts
    // from (x, y, z: the centre and Z)
    struct Place
    {
        int x = 0, y = 0, z = 0;
    };
    inline Place PlacedAt(const PlayerPlace& event, const Place& here, const std::optional<Place>& at)
    {
        if (at)
        {
            return {at->x + event.x.value_or(0), at->y + event.y.value_or(0), at->z + event.z.value_or(0)};
        }
        return {event.x.value_or(here.x), event.y.value_or(here.y), event.z.value_or(here.z)};
    }

    struct FridayEvent
    {
        int frame = 0;
        std::optional<int> current, next;
    };

    struct Expect
    {
        std::optional<std::string> release;
        std::optional<std::string> side; // engine or model
        std::string field;
        int from = 0;
        std::optional<int> to;
        std::optional<long> mask;
        std::optional<std::string> equals;
        std::vector<std::string> values;
        std::optional<std::string> same_as; // (xf stage 3) another field's value on each frame
    };

    struct Scenario
    {
        std::string path;
        std::string id;
        std::string name;
        std::vector<std::string> releases;
        std::optional<std::string> archive;
        uint16_t room = 0;
        int cx = 0, cy = 0, z = 0;
        std::string facing = "NE";
        // player.playback: none (as the room's load leaves it), off, lock, or sequence player_sequence
        enum class Playback
        {
            NONE,
            OFF,
            LOCK,
            SEQUENCE,
        };
        Playback player_playback = Playback::NONE;
        int player_sequence = 0;
        std::vector<EntityChange> entities;
        std::vector<CellChange> cells;
        int frames = 0;
        std::vector<uint8_t> pads; // One per frame
        // (Input runs with a release: the presses that page a cutscene's dialogue, whose text's
        // length is the release's) each release's pads, the runs without a release and its own
        std::map<std::string, std::vector<uint8_t>> release_pads;
        bool behaviours = true;    // behaviours: run (else frozen)
        int run_from = 0;          // with run: the first frame the scripts run on
        uint16_t seed = 0;
        bool debug_enter = false;  // enter: debug (else game)
        std::optional<int> previous_room, previous_music;
        std::optional<int> original_room;
        uint8_t pad2 = 0;
        uint16_t playback = 0;
        bool room_actions = true;
        bool pit_arrival = false;  // arrival: pit (else none)
        std::vector<int> flags;
        std::map<int, int> items;          // item id: count
        std::vector<int> chests;           // chests opened in the new game (-1: all)
        std::optional<int> health;
        std::vector<FlagEvent> flag_events;
        // (Flag events with a release: standing in for what comes after a cutscene's dialogue, whose
        // text's length is the release's) each release's own, run with the rest
        std::map<std::string, std::vector<FlagEvent>> release_flag_events;
        std::vector<ListEndEvent> list_end_events;
        std::vector<PlayerPlace> player_places;
        std::map<int, YAML::Node> scripts;
        std::map<std::string, std::string> lua;   // lua/<path>: its text
        std::map<std::string, std::string> files; // (EB fix-up) archive path: its text, the engine's alone
        struct Edit
        {
            std::string file, replace, with;
        };
        std::vector<Edit> edits;                  // (EB fix-up) the engine's alone
        struct LuaCondition
        {
            std::string name, text;
        };
        std::map<int, LuaCondition> lua_conditions;
        std::vector<std::string> watch_flags;     // as written ("0x3F0")
        std::vector<int> watch_items;
        std::optional<int> status, max_health;
        std::optional<int> equip_sword, equip_ring, sword_charge, golden_statue_timer, gold;
        std::optional<int> equip_boots, equip_armour;
        bool lock_pickup = false, lock_attack = false, lock_menu = false;
        std::optional<PlayerLook> player_look;    // (xf stage 5) player_look:
        bool watch_action = false;
        bool watch_sword = false;
        struct ItemUse
        {
            int frame = 0;
            int item = 0;
            bool skip = false;
        };
        std::optional<ItemUse> item_use;
        std::map<std::string, ItemUse> release_item_use; // (item_use as a list with releases) each release's
        std::optional<int> menu_frame;            // (xf stage 3) menu: the menu opened and closed
        std::optional<int> menu_boots;            // menu's boots: put on in it
        bool guard = false;                       // (xf stage 3) guard: the playback guard on
        std::vector<std::string> watch_vars;
        std::vector<int> watch_draw;              // 0 the player, else 1-based slots
        std::vector<int> watch_wave;              // lines of the game's screen
        std::vector<int> watch_drawn;             // as watch_draw (what the engine draws: SessionDraw.h)
        bool watch_screen = false;                // drawn.backdrop, .flat, .black, .sprites.brightest, .hud.*: SessionDraw::LookAtScreen
        std::vector<FridayEvent> friday_events;
        bool watch_friday = false;
        bool watch_faint = false;                 // the collapse's end, the revive, game over (CB4)
        bool watch_cutscene = false;              // the cutscene running, started, ended (C7-8)
        bool watch_pose = false;                  // the player's pose, on both sides (CB4)
        bool watch_status = false;                // the status effects' counts, icon and flash, on both sides (CB5)
        bool watch_quake = false;                 // the quake's set piece, the overlays, the sprite table (CB11)
        bool watch_boss = false;                  // the bosses' set pieces (CB12B)
        bool watch_ai = false;                    // the entities' enemy AI side (EB fix-up)
        bool watch_look = false;                  // the player's appearance (xf stage 5)
        bool watch_sound = false;                 // the sound queue (M)
        bool watch_view = false;                  // where the view is centred
        // status_counts: the status effects' counts as the room has loaded (after InitPlayerForRoom's clears)
        std::optional<int> poison_steps, poison_hits_left, paralysis_timer, boots_steps;
        std::vector<std::pair<int, int>> hold;    // from, to (frames held)
        int view_width = 320, view_height = 224;  // RoomSession::GAME_SCREEN_*
        bool model = true;
        bool cutscenes = true;           // false: RoomSession::SetCutscenes not called
        bool through_doors = false;      // (CB13) a room change doesn't end the trace
        bool dialogue = true;            // false: RoomSession::SetDialogue not called
        std::optional<std::string> model_snapshot;
        std::map<int, int> model_slots;
        std::vector<Expect> expect;
    };

    inline uint8_t FacingByte(const std::string& facing)
    {
        if (facing == "NE")
        {
            return 0x00;
        }
        if (facing == "SE")
        {
            return 0x40;
        }
        if (facing == "SW")
        {
            return 0x80;
        }
        if (facing == "NW")
        {
            return 0xC0;
        }
        throw std::runtime_error("unknown facing " + facing);
    }

    inline EntityChange ReadEntityChange(const YAML::Node& node)
    {
        EntityChange change;
        static const char* const ints[] = {"type", "x", "y", "z", "speed", "behaviour", "dialogue", "palette"};
        std::optional<int>* const fields[] = {&change.type,  &change.x,        &change.y,        &change.z,
                                              &change.speed, &change.behaviour, &change.dialogue, &change.palette};
        for (const auto& entry : node)
        {
            const std::string key = entry.first.as<std::string>();
            bool known = key == "slot" || key == "facing" || key == "flags";
            for (std::size_t i = 0; i < std::size(ints); ++i)
            {
                if (key == ints[i])
                {
                    *fields[i] = entry.second.as<int>();
                    known = true;
                }
            }
            if (!known)
            {
                throw std::runtime_error("unknown entity field " + key);
            }
        }
        if (node["slot"])
        {
            change.slot = node["slot"].as<int>();
        }
        if (node["facing"])
        {
            change.facing = node["facing"].as<std::string>();
            FacingByte(*change.facing);
        }
        for (const auto& flag : node["flags"])
        {
            change.flags[flag.first.as<std::string>()] = flag.second.as<bool>();
        }
        return change;
    }

    inline uint8_t ReadButtons(const YAML::Node& list)
    {
        static const std::map<std::string, uint8_t> names = {{"up", BUTTON_UP}, {"down", BUTTON_DOWN}, {"left", BUTTON_LEFT},
                                                            {"right", BUTTON_RIGHT}, {"a", BUTTON_A}, {"b", BUTTON_B},
                                                            {"c", BUTTON_C}};
        uint8_t pad = 0;
        for (const auto& button : list)
        {
            const auto found = names.find(button.as<std::string>());
            if (found == names.end())
            {
                throw std::runtime_error("unknown button " + button.as<std::string>());
            }
            pad = static_cast<uint8_t>(pad | found->second);
        }
        return pad;
    }

    inline Scenario ReadScenario(const std::string& path)
    {
        const YAML::Node root = YAML::LoadFile(path);
        Scenario s;
        s.path = path;
        s.id = root["id"].as<std::string>();
        s.name = root["name"].as<std::string>("");
        for (const auto& release : root["releases"])
        {
            s.releases.push_back(release.as<std::string>());
        }
        if (s.releases.empty())
        {
            throw std::runtime_error(path + ": no releases");
        }
        if (root["archive"])
        {
            s.archive = root["archive"].as<std::string>();
        }
        s.room = root["room"].as<uint16_t>();
        const YAML::Node player = root["player"];
        s.cx = player["x"].as<int>();
        s.cy = player["y"].as<int>();
        s.z = player["z"].as<int>();
        s.facing = player["facing"].as<std::string>("NE");
        FacingByte(s.facing);
        if (const YAML::Node playback = player["playback"])
        {
            if (playback.IsScalar() && (playback.as<std::string>() == "off" || playback.as<std::string>() == "lock"))
            {
                s.player_playback = playback.as<std::string>() == "off" ? Scenario::Playback::OFF : Scenario::Playback::LOCK;
            }
            else if (playback.IsMap() && playback.size() == 1 && playback["sequence"])
            {
                s.player_playback = Scenario::Playback::SEQUENCE;
                s.player_sequence = playback["sequence"].as<int>();
                if (s.player_sequence < 0)
                {
                    throw std::runtime_error(path + ": player.playback's sequence is an index from 0");
                }
            }
            else
            {
                throw std::runtime_error(path + ": player.playback is off, lock or {sequence: N}");
            }
        }
        for (const auto& node : root["entities"])
        {
            if (node["inject"])
            {
                s.entities.push_back(ReadEntityChange(node["inject"]));
                s.entities.back().slot = 0;
            }
            else
            {
                s.entities.push_back(ReadEntityChange(node));
                if (s.entities.back().slot < 1)
                {
                    throw std::runtime_error(path + ": an entity change needs a slot from 1, or inject");
                }
            }
        }
        for (const auto& node : root["cells"])
        {
            s.cells.push_back({node["x"].as<int>(), node["y"].as<int>(), static_cast<uint16_t>(node["word"].as<int>())});
        }
        s.frames = root["frames"].as<int>();
        // The pads of the runs for a release (none: the runs without a release alone)
        bool by_release = false;
        const auto pads_for = [&](const std::optional<std::string>& release)
        {
            std::vector<uint8_t> pads;
            uint8_t last = 0;
            for (const auto& run : root["input"])
            {
                if (run["release"])
                {
                    const std::string only = run["release"].as<std::string>();
                    if (std::find(s.releases.begin(), s.releases.end(), only) == s.releases.end())
                    {
                        throw std::runtime_error(path + ": an input run's release " + only + " isn't one of the scenario's");
                    }
                    by_release = true;
                    if (only != release)
                    {
                        continue;
                    }
                }
                last = ReadButtons(run["buttons"]);
                const int every = run["every"].as<int>(0);
                if (every < 0)
                {
                    throw std::runtime_error(path + ": an input run's every is a frame count from 1");
                }
                if (every == 0)
                {
                    pads.insert(pads.end(), static_cast<std::size_t>(run["frames"].as<int>()), last);
                    continue;
                }
                // Pressed on the run's first frame of every `every`, let go on the others (a
                // textbox's presses: it wants each let go first)
                for (int k = 0; k < run["frames"].as<int>(); ++k)
                {
                    pads.push_back(k % every == 0 ? last : 0);
                }
                last = 0;
            }
            pads.resize(static_cast<std::size_t>(s.frames), last);
            return pads;
        };
        s.pads = pads_for(std::nullopt);
        if (by_release)
        {
            for (const std::string& release : s.releases)
            {
                s.release_pads[release] = pads_for(release);
            }
        }
        const std::string behaviours = root["behaviours"].as<std::string>("run");
        if (behaviours != "run" && behaviours != "frozen")
        {
            throw std::runtime_error(path + ": behaviours is run or frozen");
        }
        s.behaviours = behaviours == "run";
        s.run_from = root["run_from"].as<int>(0);
        if (s.run_from < 0 || (s.run_from > 0 && !s.behaviours))
        {
            throw std::runtime_error(path + ": run_from is a frame from 0, with behaviours: run");
        }
        s.seed = static_cast<uint16_t>(root["seed"].as<int>(0));
        const std::string enter = root["enter"].as<std::string>("game");
        if (enter != "game" && enter != "debug")
        {
            throw std::runtime_error(path + ": enter is game or debug");
        }
        s.debug_enter = enter == "debug";
        const std::string arrival = root["arrival"].as<std::string>("none");
        if (arrival != "none" && arrival != "pit")
        {
            throw std::runtime_error(path + ": arrival is none or pit");
        }
        s.pit_arrival = arrival == "pit";
        if (root["previous_room"].IsDefined() != root["previous_music"].IsDefined())
        {
            throw std::runtime_error(path + ": previous_room and previous_music go together");
        }
        if (root["previous_room"])
        {
            s.previous_room = root["previous_room"].as<int>();
            s.previous_music = root["previous_music"].as<int>();
            if (*s.previous_music < 0 || *s.previous_music > 0xFF)
            {
                throw std::runtime_error(path + ": previous_music is a byte");
            }
        }
        if (root["original_room"])
        {
            s.original_room = root["original_room"].as<int>();
        }
        const int pad2 = root["pad2"].as<int>(0), playback = root["playback"].as<int>(0);
        if (pad2 < 0 || pad2 > 0xFF || playback < 0 || playback > 0xFFFF)
        {
            throw std::runtime_error(path + ": pad2 is a byte, playback a word");
        }
        s.pad2 = static_cast<uint8_t>(pad2);
        s.playback = static_cast<uint16_t>(playback);
        s.room_actions = root["room_actions"].as<bool>(true);
        for (const auto& flag : root["flags"])
        {
            s.flags.push_back(flag.as<int>());
        }
        for (const auto& item : root["items"])
        {
            s.items[item.first.as<int>()] = item.second.as<int>();
        }
        if (const YAML::Node chests = root["chests"]; chests && chests.IsScalar())
        {
            if (chests.as<std::string>() != "all")
            {
                throw std::runtime_error(path + ": chests is a list of indices, or all");
            }
            s.chests.push_back(-1);
        }
        else
        {
            for (const auto& chest : chests)
            {
                s.chests.push_back(chest.as<int>());
            }
        }
        if (root["status"])
        {
            s.status = root["status"].as<int>();
        }
        if (root["max_health"])
        {
            s.max_health = root["max_health"].as<int>();
        }
        if (const YAML::Node equip = root["equip"])
        {
            if (equip["sword"])
            {
                s.equip_sword = equip["sword"].as<int>();
            }
            if (equip["ring"])
            {
                s.equip_ring = equip["ring"].as<int>();
            }
            if (equip["boots"])
            {
                s.equip_boots = equip["boots"].as<int>();
            }
            if (equip["armour"])
            {
                s.equip_armour = equip["armour"].as<int>();
            }
        }
        if (root["sword_charge"])
        {
            s.sword_charge = root["sword_charge"].as<int>();
        }
        if (root["golden_statue_timer"])
        {
            s.golden_statue_timer = root["golden_statue_timer"].as<int>();
        }
        if (root["gold"])
        {
            s.gold = root["gold"].as<int>();
        }
        for (const auto& lock : root["locks"])
        {
            const std::string name = lock.as<std::string>();
            if (name != "pickup" && name != "attack" && name != "menu")
            {
                throw std::runtime_error(path + ": a lock is pickup, attack or menu");
            }
            (name == "pickup" ? s.lock_pickup : name == "attack" ? s.lock_attack : s.lock_menu) = true;
        }
        if (const YAML::Node look = root["player_look"])
        {
            const auto byte = [&look](const char* key) { return static_cast<uint8_t>(look[key] ? look[key].as<int>() : 0); };
            s.player_look = PlayerLook{byte("anim_ctrl"), byte("graphic"), byte("sprite_type"), byte("anim_flags")};
        }
        const auto item_use = [](const YAML::Node& node)
        { return Scenario::ItemUse{node["frame"].as<int>(), node["item"].as<int>(), node["skip"].as<bool>(false)}; };
        const auto release_of = [&](const YAML::Node& node) -> std::optional<std::string>
        {
            if (!node["release"])
            {
                return std::nullopt;
            }
            const std::string only = node["release"].as<std::string>();
            if (std::find(s.releases.begin(), s.releases.end(), only) == s.releases.end())
            {
                throw std::runtime_error(path + ": a release " + only + " that isn't one of the scenario's");
            }
            return only;
        };
        if (root["item_use"] && root["item_use"].IsSequence())
        {
            // One a release (its frame after a cutscene's dialogue, whose text's length is the release's)
            for (const auto& node : root["item_use"])
            {
                const std::optional<std::string> only = release_of(node);
                if (!only)
                {
                    throw std::runtime_error(path + ": item_use as a list is one a release");
                }
                s.release_item_use[*only] = item_use(node);
            }
        }
        else if (root["item_use"])
        {
            s.item_use = item_use(root["item_use"]);
        }
        if (root["menu"])
        {
            if (root["item_use"])
            {
                throw std::runtime_error(path + ": menu and item_use both open the menu");
            }
            s.menu_frame = root["menu"]["frame"].as<int>();
            if (root["menu"]["boots"])
            {
                s.menu_boots = root["menu"]["boots"].as<int>();
            }
        }
        s.guard = root["guard"] && root["guard"].as<bool>();
        if (root["health"])
        {
            s.health = root["health"].as<int>();
            if (*s.health < 0 || *s.health > 0xFFFF)
            {
                throw std::runtime_error(path + ": health is a word");
            }
        }
        for (const auto& node : root["flag_events"])
        {
            FlagEvent event;
            event.frame = node["frame"].as<int>();
            for (const auto& flag : node["set"])
            {
                event.set.push_back(flag.as<int>());
            }
            for (const auto& flag : node["clear"])
            {
                event.clear.push_back(flag.as<int>());
            }
            if (const std::optional<std::string> only = release_of(node))
            {
                s.release_flag_events[*only].push_back(event);
                continue;
            }
            s.flag_events.push_back(event);
        }
        for (const auto& node : root["list_end_events"])
        {
            ListEndEvent event;
            event.frame = node["frame"].as<int>();
            event.slot = node["slot"].as<int>();
            if (event.slot < 0)
            {
                throw std::runtime_error(path + ": list_end_events: slot counts the room's entities from 0");
            }
            s.list_end_events.push_back(event);
        }
        for (const auto& node : root["player_places"])
        {
            PlayerPlace event;
            static const char* const ints[] = {"x", "y", "z", "at"};
            std::optional<int>* const fields[] = {&event.x, &event.y, &event.z, &event.at};
            for (const auto& entry : node)
            {
                const std::string key = entry.first.as<std::string>();
                const auto known = std::find(std::begin(ints), std::end(ints), key);
                if (known != std::end(ints))
                {
                    *fields[known - std::begin(ints)] = entry.second.as<int>();
                }
                else if (key != "frame" && key != "to" && key != "facing" && key != "release")
                {
                    throw std::runtime_error(path + ": player_places has an unknown key " + key);
                }
            }
            event.from = node["frame"].as<int>();
            event.to = node["to"].as<int>(event.from);
            if (node["facing"])
            {
                event.facing = node["facing"].as<std::string>();
                FacingByte(*event.facing);
            }
            event.release = release_of(node);
            if (!event.x && !event.y && !event.z && !event.facing && !event.at)
            {
                throw std::runtime_error(path + ": a player_places entry needs any of at, x, y, z and facing");
            }
            if ((event.at && *event.at < 1) || event.to < event.from)
            {
                throw std::runtime_error(path + ": player_places: slots count from 1 and to is frame or later");
            }
            s.player_places.push_back(event);
        }
        for (const auto& entry : root["scripts"])
        {
            const int index = entry.first.as<int>();
            if (index < 0 || index > 0x3FF || !entry.second.IsSequence())
            {
                throw std::runtime_error(path + ": scripts: " + std::to_string(index) + " is not a script index and list");
            }
            s.scripts[index] = entry.second;
        }
        for (const auto& entry : root["lua"])
        {
            s.lua[entry.first.as<std::string>()] = entry.second.as<std::string>();
        }
        for (const auto& entry : root["files"])
        {
            s.files[entry.first.as<std::string>()] = entry.second.as<std::string>();
        }
        for (const auto& entry : root["edits"])
        {
            if (!entry["file"] || !entry["replace"] || !entry["with"] || entry["replace"].as<std::string>().empty())
            {
                throw std::runtime_error(path + ": an edit needs file, replace (not empty) and with");
            }
            s.edits.push_back({entry["file"].as<std::string>(), entry["replace"].as<std::string>(), entry["with"].as<std::string>()});
        }
        for (const auto& entry : root["lua_conditions"])
        {
            const int id = entry.first.as<int>();
            if (id < 0 || id > 255 || !entry.second["name"] || !entry.second["lua"])
            {
                throw std::runtime_error(path + ": lua_conditions: " + std::to_string(id) + " needs an id 0-255, name and lua");
            }
            s.lua_conditions[id] = {entry.second["name"].as<std::string>(), entry.second["lua"].as<std::string>()};
        }
        // (A scenario without watch: has none: indexing the missing node would throw)
        const YAML::Node watch = root["watch"] ? root["watch"] : YAML::Node(YAML::NodeType::Map);
        for (const auto& flag : watch["flags"])
        {
            s.watch_flags.push_back(flag.as<std::string>());
        }
        for (const auto& item : watch["items"])
        {
            s.watch_items.push_back(item.as<int>());
        }
        for (const auto& var : watch["vars"])
        {
            s.watch_vars.push_back(var.as<std::string>());
        }
        for (const auto& sprite : watch["draw"])
        {
            s.watch_draw.push_back(sprite.as<int>());
        }
        for (const auto& line : watch["wave"])
        {
            s.watch_wave.push_back(line.as<int>());
        }
        for (const auto& sprite : watch["drawn"])
        {
            s.watch_drawn.push_back(sprite.as<int>());
        }
        s.watch_action = watch["action"].as<bool>(false);
        s.watch_sword = watch["sword"].as<bool>(false);
        s.watch_friday = watch["friday"].as<bool>(false);
        s.watch_screen = watch["screen"].as<bool>(false);
        s.watch_faint = watch["faint"].as<bool>(false);
        s.watch_cutscene = watch["cutscene"].as<bool>(false);
        s.watch_pose = watch["pose"].as<bool>(false);
        s.watch_status = watch["status"].as<bool>(false);
        s.watch_quake = watch["quake"].as<bool>(false);
        s.watch_boss = watch["boss"].as<bool>(false);
        s.watch_ai = watch["ai"].as<bool>(false);
        s.watch_look = watch["look"].as<bool>(false);
        s.watch_sound = watch["sound"].as<bool>(false);
        s.watch_view = watch["view"].as<bool>(false);
        if (const YAML::Node counts = root["status_counts"])
        {
            for (const auto& entry : counts)
            {
                const std::string key = entry.first.as<std::string>();
                std::optional<int>* field = key == "poison_steps"       ? &s.poison_steps
                                            : key == "poison_hits_left" ? &s.poison_hits_left
                                            : key == "paralysis_timer"  ? &s.paralysis_timer
                                            : key == "boots_steps"      ? &s.boots_steps
                                                                        : nullptr;
                if (!field)
                {
                    throw std::runtime_error(path + ": status_counts has an unknown key " + key);
                }
                *field = entry.second.as<int>();
            }
        }
        for (const auto& node : root["friday_events"])
        {
            FridayEvent event;
            event.frame = node["frame"].as<int>();
            if (node["current"])
            {
                event.current = node["current"].as<int>();
            }
            if (node["next"])
            {
                event.next = node["next"].as<int>();
            }
            if ((!event.current && !event.next) || event.current.value_or(0) < 0 || event.current.value_or(0) > 0xFF ||
                event.next.value_or(0) < 0 || event.next.value_or(0) > 0xFF)
            {
                throw std::runtime_error(path + ": a friday_events entry sets current or next, a byte");
            }
            s.friday_events.push_back(event);
        }
        for (const auto& node : root["hold"])
        {
            s.hold.emplace_back(node["from"].as<int>(), node["to"].as<int>());
        }
        if (root["view"])
        {
            s.view_width = root["view"]["width"].as<int>();
            s.view_height = root["view"]["height"].as<int>();
        }
        s.model = root["model"].as<bool>(true);
        s.cutscenes = root["cutscenes"].as<bool>(true);
        s.dialogue = root["dialogue"].as<bool>(true);
        s.through_doors = root["through_doors"].as<bool>(false);
        if (s.model && s.through_doors)
        {
            throw std::runtime_error(path + ": through_doors needs model: false (the model's trace ends at the room change)");
        }
        if (s.model && s.watch_cutscene)
        {
            throw std::runtime_error(path + ": watch: cutscene needs model: false (the model doesn't run cutscenes)");
        }
        if (s.model && (s.watch_look || s.player_look || s.lock_menu))
        {
            throw std::runtime_error(path + ": player_look, the menu's lock and watch: look are the engine's alone (model: false)");
        }
        if (s.model && s.watch_ai)
        {
            throw std::runtime_error(path + ": watch: ai needs model: false (the engine's own draw data and AI words)");
        }
        if (s.model && (!s.files.empty() || !s.edits.empty()))
        {
            throw std::runtime_error(path + ": files and edits need model: false (the model's snapshot is the archive's)");
        }
        if (s.model && s.guard)
        {
            throw std::runtime_error(path + ": guard needs model: false (the guard is the engine's)");
        }
        if (s.model && s.watch_view)
        {
            throw std::runtime_error(path + ": watch: view needs model: false (the model has no scroll)");
        }
        if (s.model && s.watch_sound)
        {
            throw std::runtime_error(path + ": watch: sound needs model: false (the model has no sound queue)");
        }
        if (s.model && s.watch_boss)
        {
            throw std::runtime_error(path + ": watch: boss needs model: false (the model doesn't run ScreenShake)");
        }
        if (s.model && s.watch_quake)
        {
            throw std::runtime_error(path + ": watch: quake needs model: false (the model doesn't run GaiaEffect)");
        }
        if (s.model && s.watch_faint)
        {
            throw std::runtime_error(path + ": watch: faint needs model: false (the model doesn't run the collapse's end)");
        }
        if (s.model && (s.watch_friday || !s.friday_events.empty() || !s.hold.empty()))
        {
            throw std::runtime_error(path + ": watch: friday, friday_events and hold need model: false (the model has no Friday "
                                            "and runs every frame)");
        }
        if (s.model && !s.watch_draw.empty())
        {
            throw std::runtime_error(path + ": watch: draw needs model: false (the model doesn't sort sprites)");
        }
        if (s.model && !s.watch_wave.empty())
        {
            throw std::runtime_error(path + ": watch: wave needs model: false (the model has no Spell Book)");
        }
        if (s.model && s.watch_action)
        {
            throw std::runtime_error(path + ": watch: action needs model: false (its texts, shops and carry are the engine's "
                                            "alone; watch: sword is both sides')");
        }
        if (root["model_snapshot"])
        {
            s.model_snapshot = root["model_snapshot"].as<std::string>();
        }
        for (const auto& entry : root["model_slots"])
        {
            s.model_slots[entry.first.as<int>()] = entry.second.as<int>();
        }
        for (const auto& node : root["expect"])
        {
            Expect e;
            if (node["release"])
            {
                e.release = node["release"].as<std::string>();
            }
            if (node["side"])
            {
                e.side = node["side"].as<std::string>();
                if (*e.side != "engine" && *e.side != "model")
                {
                    throw std::runtime_error(path + ": expect side is engine or model");
                }
            }
            e.field = node["field"].as<std::string>();
            // (watch: drawn) The engine's alone, in a model scenario too: its trace's
            if (e.field.rfind("drawn.", 0) == 0 && !e.side)
            {
                e.side = "engine";
            }
            e.from = node["from"].as<int>(0);
            if (node["to"])
            {
                e.to = node["to"].as<int>();
            }
            if (node["mask"])
            {
                e.mask = node["mask"].as<long>();
            }
            if (node["equals"])
            {
                e.equals = node["equals"].as<std::string>();
            }
            for (const auto& value : node["values"])
            {
                e.values.push_back(value.as<std::string>());
            }
            if (node["same_as"])
            {
                e.same_as = node["same_as"].as<std::string>();
            }
            if ((e.equals.has_value() ? 1 : 0) + (e.values.empty() ? 0 : 1) + (e.same_as ? 1 : 0) != 1)
            {
                throw std::runtime_error(path + ": expect " + e.field + " needs one of equals, values or same_as");
            }
            s.expect.push_back(e);
        }
        return s;
    }

    // A frame of a trace as named fields (see the top)
    inline std::map<std::string, std::string> Fields(const trace::Frame& f)
    {
        std::map<std::string, std::string> out;
        const auto num = [](int v) { return std::to_string(v); };
        const auto hook = [&](const std::optional<int>& v) { return v ? num(*v) : trace::HOOK_MISSING; };
        out["rng"] = num(f.rng);
        out["slots"] = num(static_cast<int>(f.slots.size()));
        const trace::Player& p = f.player;
        out["player.cx"] = num(p.cx);
        out["player.cy"] = num(p.cy);
        out["player.z"] = num(p.z);
        out["player.head"] = num(p.head);
        out["player.facing"] = num(p.facing);
        out["player.action"] = num(p.action);
        out["player.fall_rate"] = num(p.fall_rate);
        out["player.jump_rate"] = num(p.jump_rate);
        out["player.speed"] = num(p.speed);
        out["player.collided"] = trace::Bool(p.collided);
        out["player.underneath"] = num(p.underneath);
        out["player.floor"] = num(p.floor);
        out["player.ground"] = num(p.ground);
        for (std::size_t k = 0; k < f.slots.size(); ++k)
        {
            const trace::Slot& t = f.slots[k];
            const std::string at = "slot" + std::to_string(k + 1) + ".";
            out[at + "z"] = num(t.z);
            out[at + "z_end"] = num(t.z_end);
            out[at + "fall_rate"] = num(t.fall_rate);
            out[at + "action"] = num(t.action);
            out[at + "underneath"] = num(t.underneath);
            out[at + "facing"] = num(t.facing);
            out[at + "animation"] = num(t.pose[0]);
            out[at + "frame"] = num(t.pose[1]);
            out[at + "hflip"] = num(t.pose[2]);
            out[at + "cx"] = num(t.cx);
            out[at + "cy"] = num(t.cy);
            out[at + "speed"] = num(t.speed);
            out[at + "no_rotate"] = trace::Bool(t.no_rotate);
            out[at + "phase"] = num(t.phase);
            out[at + "jump_rate"] = num(t.jump_rate);
            out[at + "state_flags"] = num(t.state_flags);
            out[at + "interact"] = num(t.interact);
            out[at + "x"] = hook(t.x);
            out[at + "y"] = hook(t.y);
            const auto bhv = [&](int trace::Behaviour::*field)
            { return t.bhv ? num((*t.bhv).*field) : trace::HOOK_MISSING; };
            out[at + "script"] = bhv(&trace::Behaviour::script);
            out[at + "offset"] = bhv(&trace::Behaviour::offset);
            out[at + "cmd"] = bhv(&trace::Behaviour::cmd);
            out[at + "param"] = bhv(&trace::Behaviour::param);
            out[at + "stop"] = t.bhv ? (t.bhv->stop.empty() ? "none" : t.bhv->stop) : trace::HOOK_MISSING;
            out[at + "health"] = num(t.health);
            out[at + "combat"] = num(t.combat);
            out[at + "ai_state"] = num(t.ai_state);
            out[at + "ai_counter"] = num(t.ai_counter);
            out[at + "end"] = num(t.end);
        }
        out["pending_hit"] = f.pending_hit ? num(f.pending_hit->strength) + "/" + num(f.pending_hit->slot) : "none";
        if (f.pending_hit)
        {
            out["pending_hit.strength"] = num(f.pending_hit->strength);
            out["pending_hit.slot"] = num(f.pending_hit->slot);
            out["pending_hit.code"] = hook(f.pending_hit->code);
        }
        out["floor_event"] = f.floor_event ? f.floor_event->kind : "none";
        if (f.floor_event)
        {
            out["floor_event.riding"] = trace::Bool(f.floor_event->riding);
            out["floor_event.fall_sound"] = trace::Bool(f.floor_event->fall_sound);
            out["floor_event.room"] = num(f.floor_event->room);
            out["floor_event.original"] = f.floor_event->original ? num(*f.floor_event->original) : "none";
        }
        std::string sounds;
        for (const std::string& sound : f.sounds)
        {
            sounds += (sounds.empty() ? "" : " ") + sound;
        }
        out["sounds"] = sounds;
        out["effects"] = trace::Join(f.effects);
        out["health"] = num(f.health);
        out["flags"] = f.flags;
        out["tile_swaps"] = trace::Join(f.tile_swaps);
        out["heightmap_hash"] = std::to_string(f.heightmap_hash);
        out["map_hash"] = std::to_string(f.map_hash);
        out["hurt_timer"] = num(f.hurt_timer);
        out["controls"] = f.controls ? num(*f.controls) : trace::HOOK_MISSING;
        out["playback.word"] = f.playback ? num(f.playback->first) : trace::HOOK_MISSING;
        out["playback.offset"] = f.playback ? num(f.playback->second) : trace::HOOK_MISSING;
        out["special_animation"] = num(f.special_animation);
        out["status"] = num(f.status);
        out["player_flags"] = num(f.player_flags);
        out["hit_effect"] = num(f.hit_effect);
        out["hit_taken"] = f.hit_taken ? num(f.hit_taken->strength) + "/" + num(f.hit_taken->slot) : "none";
        if (f.hit_taken)
        {
            out["hit_taken.code"] = f.hit_taken->code ? num(*f.hit_taken->code) : trace::HOOK_MISSING;
            out["hit_taken.damage"] = num(f.hit_damage);
        }
        for (const auto& [name, value] : f.watched)
        {
            out[name] = std::to_string(value);
        }
        for (const auto& [name, value] : f.watched_text)
        {
            out[name] = value;
        }
        return out;
    }

    inline std::optional<long> Number(const std::string& text)
    {
        if (text.empty())
        {
            return std::nullopt;
        }
        std::size_t used = 0;
        try
        {
            const long value = std::stol(text, &used, 0);
            return used == text.size() ? std::optional<long>(value) : std::nullopt;
        }
        catch (const std::exception&)
        {
            return std::nullopt;
        }
    }

    // Whether an expected value matches: as numbers if both are (the got value masked, if a mask is
    // given), else as text
    inline bool Matches(const std::string& want, const std::string& got, std::optional<long> mask = std::nullopt)
    {
        const auto a = Number(want);
        const auto b = Number(got);
        if (a && b)
        {
            return *a == (mask ? (*b & *mask) : *b);
        }
        return want == got;
    }

    // Whether the two sides load the room differently: an input the engine has no way to give
    // (pad2, playback), so their traces aren't compared
    inline bool ModelOnlyLoad(const Scenario& s) { return s.pad2 != 0 || s.playback != 0; }

    // The expectations' failures on a release's trace (side's: engine or model), each a line
    inline std::vector<std::string> CheckExpectations(const Scenario& s, const std::string& release,
                                                      const std::vector<trace::Frame>& frames,
                                                      const std::string& side = "engine")
    {
        std::vector<std::string> failures;
        // Each frame's fields made once, however many expectations read them
        std::vector<std::optional<std::map<std::string, std::string>>> made(frames.size());
        for (const Expect& e : s.expect)
        {
            if ((e.release && *e.release != release) || (e.side && *e.side != side))
            {
                continue;
            }
            if (e.field == "frames")
            {
                if (!Matches(e.equals.value_or(""), std::to_string(frames.size())))
                {
                    failures.push_back("frames: " + std::to_string(frames.size()) + ", expected " + e.equals.value_or(""));
                }
                continue;
            }
            const int last = e.equals || e.same_as ? e.to.value_or(e.from) : e.from + static_cast<int>(e.values.size()) - 1;
            for (int frame = e.from; frame <= last; ++frame)
            {
                std::string want = e.equals ? *e.equals : e.same_as ? std::string() : e.values[static_cast<std::size_t>(frame - e.from)];
                if (frame >= static_cast<int>(frames.size()))
                {
                    failures.push_back(e.field + " at frame " + std::to_string(frame) + ": the trace ended at frame " +
                                       std::to_string(frames.size()));
                    break;
                }
                auto& kept = made[static_cast<std::size_t>(frame)];
                if (!kept)
                {
                    kept = Fields(frames[static_cast<std::size_t>(frame)]);
                }
                const auto& fields = *kept;
                const auto found = fields.find(e.field);
                const std::string got = found == fields.end() ? "(no such field)" : found->second;
                if (e.same_as)
                {
                    const auto other = fields.find(*e.same_as);
                    want = other == fields.end() ? "(no such field " + *e.same_as + ")" : other->second;
                }
                if (!Matches(want, got, e.mask))
                {
                    const std::string masked = e.mask ? " (masked " + std::to_string(*e.mask) + ")" : "";
                    failures.push_back(e.field + masked + " at frame " + std::to_string(frame) + ": " + got + ", expected " +
                                       want);
                }
            }
        }
        return failures;
    }
}

#endif // _TESTS_SCENARIO_SCENARIO_H_
