# The engine's tests (DDS520_BUILD_TESTS, native builds only). Each is a program that exits 0 when
# every check passes; ctest runs them all. Tests that need the user's ROM or assets archive take
# their paths as arguments and are not run by ctest.

# The SDL-free collision core (src/SpriteCollision) against hand-made cases, lists longer than the
# game's, and the independent reference model of the asm (reference/game_model.h)
add_executable(collision_tests
    collision/main.cpp
    collision/Units.cpp
    collision/LongLists.cpp
    collision/Fuzz.cpp
    ${CMAKE_SOURCE_DIR}/src/SpriteCollision.cpp)
target_include_directories(collision_tests PRIVATE ${CMAKE_SOURCE_DIR}/src reference)
add_test(NAME collision COMMAND collision_tests)

# The sprite list's run-time end (SpriteBody::list_end: UnlockDoor's $FFFF) at each walk of the
# table, as a table: which walks stop at it and which run on, where the end test sits against each
# walk's other steps, and the list's helpers (ListEnd, CloseListAfterSpawn, the hide's reopening).
# Needs no ROM or archive.
add_executable(sprite_list_end_sites_test collision/ListEndSites.cpp)
target_include_directories(sprite_list_end_sites_test PRIVATE collision reference)
target_link_libraries(sprite_list_end_sites_test PRIVATE dds520_core)
add_test(NAME sprite_list_end_sites COMMAND sprite_list_end_sites_test)
if(NOT MSVC)
    target_compile_options(sprite_list_end_sites_test PRIVATE -Wall -Wextra)
endif()

# The reference model's own self-test
add_executable(reference_model_test reference/model_test.cpp)
add_test(NAME reference_model COMMAND reference_model_test)

# Its SetPlayerArrivalZ and InitSpritePositions, as a room loads, against each release's ROM's own,
# found by their code, run on the 68000 interpreter (conditions/m68k/Cpu.h) from random states. The
# ROMs are the user's, given as arguments: not run by ctest.
add_executable(arrival_rom_test reference/ArrivalRom.cpp)
target_include_directories(arrival_rom_test PRIVATE reference conditions)

# The engine's controller playback (src/ControllerPlayback.h) against the reference model's
# PlaybackInput and ProcessControlScript and, given each release's archive and ROM, against the ROM's
# own, found by their code, run on the 68000 interpreter (conditions/m68k/Cpu.h): every sequence, a
# fuzz, and synthetic tables. ctest runs the synthetic tables, engine against model; the archives and
# ROMs are the user's, given as arguments (--archive RELEASE=... --rom RELEASE=...).
add_executable(controller_playback_test playback/ControllerPlayback.cpp)
target_include_directories(controller_playback_test PRIVATE reference conditions collision)
target_link_libraries(controller_playback_test PRIVATE dds520_core)
add_test(NAME controller_playback COMMAND controller_playback_test)
if(NOT MSVC)
    target_compile_options(controller_playback_test PRIVATE -Wall -Wextra)
endif()

# What each frame's controller read adds to g_RNG (src/ControllerEntropy.h, RoomSession's read)
# against the reference model's ProcessControlScript and LoadSprites and, given each release's
# archive and ROM, against the ROM's own ProjectAllSprites and ProcessControlScript (its pad reads
# emulated), found by their code, run on the 68000 interpreter. ctest runs engine against model on
# a synthetic table; the archives and ROMs are the user's (--archive RELEASE=... --rom RELEASE=...).
add_executable(controller_read_oracle_test playback/ControllerReadOracle.cpp)
target_include_directories(controller_read_oracle_test PRIVATE reference conditions collision)
target_link_libraries(controller_read_oracle_test PRIVATE dds520_core)
add_test(NAME controller_read_oracle COMMAND controller_read_oracle_test)
if(NOT MSVC)
    target_compile_options(controller_read_oracle_test PRIVATE -Wall -Wextra)
endif()

# The ice floors' slide (Player::BeginTick, ReadControls) against the reference model's HandleIce and,
# given each release's archive and ROM, against the ROM's own ProcessFloorType and
# ProcessControlScript run on the 68000 interpreter: random floors, boots, pads and playbacks. ctest
# runs engine against model; the archives and ROMs are the user's (--archive RELEASE=... --rom
# RELEASE=...).
add_executable(ice_slide_oracle_test playback/IceSlideOracle.cpp)
target_include_directories(ice_slide_oracle_test PRIVATE reference conditions collision)
target_link_libraries(ice_slide_oracle_test PRIVATE dds520_core dds520_assets)
add_test(NAME ice_slide_oracle COMMAND ice_slide_oracle_test)
if(NOT MSVC)
    target_compile_options(ice_slide_oracle_test PRIVATE -Wall -Wextra)
endif()

# The controller playback's softlock guard (src/PlaybackGuard.h) on hand-made rooms; given archives
# and the golden file (data/lock_sites.txt, tools/locks.py's), the engine's static walk from each
# lock site of their scripts: --golden FILE ARCHIVE.zip... (the user's: not run by ctest)
add_executable(lock_guard_test playback/LockGuard.cpp)
target_include_directories(lock_guard_test PRIVATE collision)
target_link_libraries(lock_guard_test PRIVATE dds520_core)
add_test(NAME lock_guard COMMAND lock_guard_test)
if(NOT MSVC)
    target_compile_options(lock_guard_test PRIVATE -Wall -Wextra)
endif()

# The behaviour-script reference model's own self-test (reference/behav_model.h). Its check of the US
# script tables takes the disassembly's assets_packed/spritedata as an optional argument: ctest runs
# it without.
add_executable(reference_behaviour_test reference/behav_model_test.cpp)
add_test(NAME reference_behaviour_test COMMAND reference_behaviour_test)

# Its second batch of commands (DecayFlash, the repeats, ShowWhenCollisionClear, MakeHostile,
# SetEntitySpeed, WaitSpriteNotHostile, PlaySound, FlashSpinAppear, DespawnEntity) against values
# worked by hand from the asm
add_executable(reference_behaviour_commands_test reference/behav_model_commands_test.cpp)
add_test(NAME reference_behaviour_commands COMMAND reference_behaviour_commands_test)

# A step-1 scenario on the reference model, traced frame by frame (scenario/Trace.h) for comparison
# with the engine's trace. Its rooms are snapshots of the user's archive (scenario/snapshot.py),
# written outside the repository and given as an argument: not run by ctest.
add_executable(model_trace scenario/model_trace.cpp)
target_include_directories(model_trace PRIVATE reference)

# What the engine draws of a RoomSession, headless (SessionDraw.h): the engine's drawing sources
# (RoomView and what it draws with) and its glue between the session and the view
# (src/SessionSprites.cpp, main.cpp's), in a window of SDL's dummy video driver. For the tests that
# check what is drawn, not only the state (scenario_test's watch: drawn, chest_lid_drawn_test).
add_library(dds520_session_draw STATIC
    SessionDraw.cpp
    ${CMAKE_SOURCE_DIR}/src/SessionSprites.cpp
    ${CMAKE_SOURCE_DIR}/src/Font.cpp
    ${CMAKE_SOURCE_DIR}/src/Graphics.cpp
    ${CMAKE_SOURCE_DIR}/src/Hud.cpp
    ${CMAKE_SOURCE_DIR}/src/Palette.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomLayers.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomView.cpp
    ${CMAKE_SOURCE_DIR}/src/Texture.cpp
    ${CMAKE_SOURCE_DIR}/src/UIBox.cpp
    ${CMAKE_SOURCE_DIR}/src/Utils.cpp)
target_include_directories(dds520_session_draw PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(dds520_session_draw PUBLIC dds520_core SDL3::SDL3)
# (The engine's drawing sources aren't built with -Wall: only these two, without -Wextra for
# Drawable.h's unused parameters)
if(NOT MSVC)
    set_source_files_properties(SessionDraw.cpp ${CMAKE_SOURCE_DIR}/src/SessionSprites.cpp TARGET_DIRECTORY dds520_session_draw
                                PROPERTIES COMPILE_OPTIONS "-Wall")
endif()

# Step 1's scenarios (scenario/scenarios/*.yaml) on the engine, through RoomSession, and on the
# reference model, their traces compared frame by frame (and, for watch: drawn, what the engine
# draws: SessionDraw.h). The archives and the model's snapshots of them (scenario/snapshot.py) are
# the user's, given as arguments (scenario/run_scenarios.sh): not run by ctest.
add_executable(scenario_test scenario/scenario_test.cpp)
target_include_directories(scenario_test PRIVATE reference ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/conditions ${CMAKE_CURRENT_SOURCE_DIR}/collision)
target_link_libraries(scenario_test PRIVATE dds520_core dds520_clock dds520_session_draw)

# liblandstalker's read of the physics rules (entities/physics.yaml) from each release's ROM and the
# disassembly, its refusals and its write back (design_v3 §4.6, §9.7), and the engine's read of an
# archive's. The disassembly directory, with the six ROMs, and the archive are the user's, given as
# arguments: not run by ctest.
add_executable(physics_read_test physics/PhysicsRead.cpp)
target_include_directories(physics_read_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(physics_read_test PRIVATE dds520_assets)

# liblandstalker's composition of the static screens' pictures (ScreenPictures: graphics/pictures/
# and screens/layout.yaml in the archive), their palettes and the title's blue fade in the archive,
# and the Sega logo section's end, against an independent composition and golden hashes
# (data/screen_pictures.txt), on each release's retail ROM and disassembly build (md5-checked). The
# disassembly directory and the retail ROMs' directory are the user's, given as arguments: not run
# by ctest.
add_executable(screen_pictures_test screens/ScreenPictures.cpp)
target_include_directories(screen_pictures_test PRIVATE ${CMAKE_SOURCE_DIR}/src/assets)
target_compile_definitions(screen_pictures_test PRIVATE SCREEN_PICTURES_GOLDEN="${CMAKE_CURRENT_SOURCE_DIR}/screens/data/screen_pictures.txt")
target_link_libraries(screen_pictures_test PRIVATE dds520_assets landstalker yaml-cpp::yaml-cpp)

# liblandstalker's read of the static screens' rules (ScreenRules: screens/islandmap.yaml,
# lithograph.yaml, startup.yaml, fades.yaml and graphics/effects/SineTable.yaml, from the screens'
# code) from each release's retail ROM and disassembly build (md5-checked), against values written by
# hand, and its write back: each value alone changes its operand only, read-only values, counts and
# foreign code refused. Writes a copy of the code in the temporary folder. The disassembly directory
# and the retail ROMs' directory are the user's, given as arguments: not run by ctest.
add_executable(screen_rules_read_test screens/ScreenRulesRead.cpp)
target_link_libraries(screen_rules_read_test PRIVATE landstalker yaml-cpp::yaml-cpp)

# The engine's reading of the static screens' files (src/screens/ScreenRules, src/assets/ScreenFiles:
# their rules, layout, palettes and pictures, each screen off on its own) on hand-made ones
add_executable(screen_files_test screens/ScreenFilesTest.cpp)
target_link_libraries(screen_files_test PRIVATE dds520_assets yaml-cpp::yaml-cpp)
add_test(NAME screen_files COMMAND screen_files_test)

# What the engine has of the static screens (AssetSource's rules, layout, colours, pictures and sine
# table) from each release's ROM and the disassembly, against values written by hand, the build's words
# and liblandstalker's composition, and sources without some of their files. The disassembly directory
# and the retail ROMs' directory are the user's, given as arguments: not run by ctest.
add_executable(screen_data_read_test screens/ScreenDataRead.cpp)
target_link_libraries(screen_data_read_test PRIVATE dds520_assets landstalker)

# Archives of a game with a static screen liblandstalker doesn't know (manifest.yaml's left_out): made
# without that screen and with a warning, from changed ROMs and a changed disassembly, and opened again;
# extract_assets is run too, where it is built. The arguments are screen_data_read_test's.
add_executable(archive_left_out_test screens/ArchiveLeftOut.cpp)
target_link_libraries(archive_left_out_test PRIVATE dds520_assets landstalker yaml-cpp::yaml-cpp)
if(TARGET extract_assets)
    add_dependencies(archive_left_out_test extract_assets)
    target_compile_definitions(archive_left_out_test PRIVATE EXTRACT_ASSETS="$<TARGET_FILE:extract_assets>")
endif()

# The static screens' oracle machine (screens/ScreenMachine.h): each release's build of the
# disassembly on the 68000 core, its VBlank's RAM side at a wait (the queues, counters, clock, sound
# pop), lag's late VINTs held by the mask, the per-frame instruction cap, the null VDP with DoDMAFill
# and DoDMACopy recorded, Friday's gated update, against what the asm says. The disassembly
# directory is the user's, given as an argument (builds md5-checked): not run by ctest.
add_executable(screen_machine_test screens/ScreenMachine.cpp)

# The static screens' engine side (src/screens: the palette and what shows, lag, the fades against
# DarkenPalette written out from the asm, the island map and its label, the lithograph) and
# the start-up (src/boot) on hand-made data.
# SDL for Palette.h's colours only: no window.
add_executable(screens_test
    screens/ScreensTest.cpp
    screens/BootTest.cpp
    screens/IslandMapTest.cpp
    screens/LithographTest.cpp)
target_link_libraries(screens_test PRIVATE dds520_core SDL3::SDL3)
add_test(NAME screens COMMAND screens_test)

# The static screens' programs beside each release's own code on the oracle machine, every VBlank
# compared: the palette fades, the island map, the lithograph and the start-up, also as a whole from the
# reset vector (and their pictures' cells, composed from the build). The disassembly directory (builds md5-checked) and the archives are the user's,
# given as arguments: not run by ctest.
add_executable(screens_oracle_test
    screens/ScreensOracle.cpp
    screens/BootOracle.cpp
    screens/IslandMapOracle.cpp
    screens/LithographOracle.cpp)
target_link_libraries(screens_oracle_test PRIVATE dds520_core landstalker)

# The static screens as the window shows them (src/ScreenView, src/ImageTexture, where Graphics puts
# their frame): hand-made ones against a plain compositor, through SDL's software renderer (no window on
# screen). Given archives (the user's: not run by ctest), each screen's own frames, under the HUD and
# the textbox.
add_executable(screens_draw_test
    screens/ScreensDraw.cpp
    ${CMAKE_SOURCE_DIR}/src/DefaultAssets.cpp
    ${CMAKE_SOURCE_DIR}/src/DialogueBox.cpp
    ${CMAKE_SOURCE_DIR}/src/Font.cpp
    ${CMAKE_SOURCE_DIR}/src/Graphics.cpp
    ${CMAKE_SOURCE_DIR}/src/Hud.cpp
    ${CMAKE_SOURCE_DIR}/src/ImageTexture.cpp
    ${CMAKE_SOURCE_DIR}/src/Keyboard.cpp
    ${CMAKE_SOURCE_DIR}/src/Palette.cpp
    ${CMAKE_SOURCE_DIR}/src/ScreenView.cpp
    ${CMAKE_SOURCE_DIR}/src/Texture.cpp
    ${CMAKE_SOURCE_DIR}/src/UIBox.cpp
    ${CMAKE_SOURCE_DIR}/src/Utils.cpp
    ${CMAKE_SOURCE_DIR}/src/VarWidthFont.cpp)
target_compile_definitions(screens_draw_test PRIVATE ENGINE_ASSETS_DIR="${ENGINE_ASSETS_DIR}")
target_link_libraries(screens_draw_test PRIVATE dds520_core SDL3::SDL3)
add_test(NAME screens_draw COMMAND screens_draw_test)

# liblandstalker's read of the values the game keeps in its code for warp pads, room music and
# equipment (RoomData::GetRoomEffects, GetRoomMusic, SpriteData::GetEquipmentRules) from each
# release's ROM and the disassembly, its refusals and its write back into a ROM and into a copy of
# the disassembly's code, and the exporter's refusal of room effects it can't read. The disassembly
# directory, with the six ROMs, is the user's, given as the argument: not run by ctest.
add_executable(code_tables_read_test code_tables/CodeTablesRead.cpp)
target_link_libraries(code_tables_read_test PRIVATE dds520_assets landstalker yaml-cpp::yaml-cpp)

# An assets archive as extract_assets makes it has what the engine requires (the warp pads' and the
# rooms' music, the equipment's rules, the inventory's tables, the Nole warp's colours), and the
# engine refuses it, naming the file, when one is missing or holds what the game's code can't mean.
# The archives are the user's, given as arguments: not run by ctest.
add_executable(archive_check ArchiveCheck.cpp)
target_include_directories(archive_check PRIVATE collision)
target_link_libraries(archive_check PRIVATE dds520_core dds520_assets dds520_state)

# The Verla Mine elevators (rooms 257, 261 and 262) ridden across their room changes, through
# RoomSession: the player stays on the platforms, arriving as the game places them (SetPlayerArrivalZ,
# then InitSpritePositions' lift onto the platform), and rides on as from that height. The archives
# are the user's, given as arguments: not run by ctest.
add_executable(elevator_rooms_test ElevatorRooms.cpp)
target_include_directories(elevator_rooms_test PRIVATE collision)
target_link_libraries(elevator_rooms_test PRIVATE dds520_core)

# No room's scratch flags (FLAGBYTE_SCRATCH) carried into the next room the debug keys browse to, as
# every room load of the game clears them (LoadRoom_0, mapload.asm:161): room 21's switch then Page
# Down to room 22 (its block stays up), and every room browsed to with them set runs as the game
# enters it. The archives are the user's, given as arguments: not run by ctest.
add_executable(scratch_flag_rooms_test ScratchFlagRooms.cpp)
target_include_directories(scratch_flag_rooms_test PRIVATE collision)
target_link_libraries(scratch_flag_rooms_test PRIVATE dds520_core)

# The rooms the Lantern lights (SetRoomPal, CheckIfRoomIsLit): their colours as they load, as the menu
# closes, and through the stairs and a fall. The archives are the user's, given as arguments: not run by
# ctest.
add_executable(room_lighting_test rooms/RoomLighting.cpp)
target_include_directories(room_lighting_test PRIVATE collision ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(room_lighting_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(room_lighting_test PRIVATE -Wall -Wextra)
endif()

# The sprite list ended at run time (RoomSession::EndSpriteList, UnlockDoor's $FFFF) right after a
# room loads against the list ended by the load (the door's flag set before it), in the sprite door
# rooms and two enemy rooms: the bodies before the end, their scripts, the sprites shown, the sounds
# and g_RNG the same each frame; the controller read's d6 the last LoadSprites'. The archives are
# the user's, given as arguments: not run by ctest.
add_executable(sprite_list_end_test SpriteListEnd.cpp)
target_include_directories(sprite_list_end_test PRIVATE collision)
target_link_libraries(sprite_list_end_test PRIVATE dds520_core)

# The session's own Key doors (RoomSession's ItemWorld, through the menu's MenuWorld): Room 21's
# and 228's sprite doors (the entry's slot n ends the list at body n + 1, its flag set), Room 1's
# and 638's tile-swap doors (the id to the entry's trigger and flag), Room 226's floor with no entry
# (nothing), and the ground refreshed from the swapped heightmap. The archives are the user's, given
# as arguments: not run by ctest.
add_executable(key_doors_test items/KeyDoors.cpp)
target_include_directories(key_doors_test PRIVATE collision ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(key_doors_test PRIVATE dds520_core)

# Every new game's start, where the intro's end leaves the player (Room148 at $2026, sub $0808,
# facing SW), entered as CSA_0113 enters it, through main's code (MakeNewGame, MakeGameStart,
# RoomSession::StartGame): g_OriginalRoom and Friday as CSA_0112 leaves them, LoadRoom_0's mode 0
# from room 143's floor (Z $F0), the intro's lock held through the load, StartGame's FadeFromBlack
# with the game stopped, then Behaviour138's lock and the drop to the floor. The archives are the
# user's, given as arguments: not run by ctest.
add_executable(game_start_test GameStart.cpp)
target_include_directories(game_start_test PRIVATE collision)
target_link_libraries(game_start_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(game_start_test PRIVATE -Wall -Wextra)
endif()

# The behaviour program entities' scripts run from (src/BehaviourProgram) and its making from an
# archive's scripts (src/assets/BehaviourScripts), on hand-made programs and scripts. Needs no ROM or
# archive.
add_executable(behaviour_program_tests behaviours/BehaviourProgram.cpp)
target_link_libraries(behaviour_program_tests PRIVATE dds520_assets)
add_test(NAME behaviour_program COMMAND behaviour_program_tests)

# liblandstalker's read of what the game keeps in its code for entities' scripts (the spawn code's
# behaviours, the EnemyTable) from each release's ROM and the disassembly, its refusals and its write
# back into a ROM and a copy of the disassembly's code; the scripts packed as the disassembly's
# tables; and the engine's read of archives' behaviours, and its refusals of changed ones. The
# disassembly directory, with the six ROMs, and the archives are the user's, given as arguments: not
# run by ctest.
add_executable(behaviour_read_test behaviours/BehaviourRead.cpp)
target_link_libraries(behaviour_read_test PRIVATE dds520_assets landstalker)

# The visual effects (src/VisualEffect) frame by frame: their timings, colours, sounds and stars
add_executable(effects_tests VisualEffect.cpp)
target_include_directories(effects_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} collision reference)
target_link_libraries(effects_tests PRIVATE dds520_core)
add_test(NAME effects COMMAND effects_tests)

# Room changes through warp pads (RoomSession): which effect each takes, their steps and sounds
add_executable(warp_pads_test WarpPads.cpp)
target_include_directories(warp_pads_test PRIVATE collision)
target_link_libraries(warp_pads_test PRIVATE dds520_core)
add_test(NAME warp_pads COMMAND warp_pads_test)

# Room changes through doorways and pits (RoomSession): the walk through a doorway, which goes on in
# the room arrived in, and the story's variant of the room gone to. Needs no ROM or archive.
# The action button (PlayerActions, RoomSession's ACTION step) on hand-made rooms: the probe, the
# latch and the pad's masks, the pick-up found (and not yet done), the chests and talking, and
# their frames. Needs no ROM or archive.
add_executable(player_actions_test actions/PlayerActionsTest.cpp)
target_include_directories(player_actions_test PRIVATE collision actions)
target_link_libraries(player_actions_test PRIVATE dds520_core)
add_test(NAME player_actions COMMAND player_actions_test)

# The game's debug menu (DebugMenu, misc/debugmenu.asm) on hand-made menus: its draws, the latch
# cleared as each level opens (the held button's cascade), the highest new button, the wraps, the
# close of every level, the map's warp and the flags; ParseDebugMenu's refusals. With archives
# (data, not ctest): each release's state/debug_menu.yaml as its code has it (DE/FR's 17th flag
# option).
add_executable(debug_menu_test DebugMenuTest.cpp)
target_include_directories(debug_menu_test PRIVATE collision)
target_link_libraries(debug_menu_test PRIVATE dds520_core)
add_test(NAME debug_menu COMMAND debug_menu_test)

add_executable(room_changes_test RoomChanges.cpp)
target_include_directories(room_changes_test PRIVATE collision)
target_link_libraries(room_changes_test PRIVATE dds520_core)
add_test(NAME room_changes COMMAND room_changes_test)

# The frames the inventory menu's close takes to load the room again (MenuReload.cpp), the same in
# every room. Needs no ROM or archive.
add_executable(menu_reload_test MenuReload.cpp)
target_include_directories(menu_reload_test PRIVATE collision)
target_link_libraries(menu_reload_test PRIVATE dds520_core)
add_test(NAME menu_reload COMMAND menu_reload_test)

# The doors' walks with the controller playback (Player::BeginTick, floortypes.asm:64-190): the
# sequences the table's uses name, the lock's branches of each door and of FLOOR_DOOR, and
# FLOOR_DOOR's warp at a later step's timer byte. Needs no ROM or archive.
add_executable(player_doors_test PlayerDoors.cpp)
target_include_directories(player_doors_test PRIVATE collision)
target_link_libraries(player_doors_test PRIVATE dds520_core)
add_test(NAME player_doors COMMAND player_doors_test)
if(NOT MSVC)
    target_compile_options(player_doors_test PRIVATE -Wall -Wextra)
endif()

# The room load's passes over the entities' records (SpawnRecord: RoomEntities::Spawn, ApplyFlagTables,
# Place, then the bodies and EntityBehaviours::Reset), through RoomSession and by hand: the end of the
# sprite list, a HideSprite that brings the list back past it, the records' writes between the
# spawn and the behaviours' reset, the permanent switches, and the sprites' shared tile slots
# (tile_copy) and the frames they show. Needs no ROM or archive.
add_executable(room_load_passes_test RoomLoadPasses.cpp)
target_include_directories(room_load_passes_test PRIVATE collision)
target_link_libraries(room_load_passes_test PRIVATE dds520_core)
add_test(NAME room_load_passes COMMAND room_load_passes_test)

# The room actions' evaluator (src/rooms/RoomActions.h) over a room's spawn records (SpawnWorld), on
# hand-made records and entries: each action as the game's code writes the record, the tests, the
# chain's flow and the tree-warp clearing's exits; and every stock entry (liblandstalker's golden
# rooms/room_actions.yaml, the argument ctest gives it) run in its room. Needs no ROM or archive.
add_executable(room_actions_test rooms/RoomActions.cpp)
target_include_directories(room_actions_test PRIVATE collision ${CMAKE_SOURCE_DIR}/src/assets)
target_link_libraries(room_actions_test PRIVATE dds520_core)
add_test(NAME room_actions COMMAND room_actions_test
         ${CMAKE_SOURCE_DIR}/modules/liblandstalker/tests/data/room_actions/room_actions.yaml)

# The room actions as RoomSession's room loads run them (between the spawn and the flag tables), and
# what the entities, bodies and behaviours take from them (a facing's pose, a retype's sprite and
# colours, the behaviour word, the playback word), with the debug loads' log, on a hand-made room.
# Needs no ROM or archive.
add_executable(room_action_load_test rooms/RoomActionLoad.cpp)
target_include_directories(room_action_load_test PRIVATE collision ${CMAKE_SOURCE_DIR}/src/assets)
target_link_libraries(room_action_load_test PRIVATE dds520_core)
add_test(NAME room_action_load COMMAND room_action_load_test)

# The floors ProcessFloorType runs a handler for that lead to no other room: the ice floors' slide and
# the boots that stop it, the damage floors' boots, the Nole staircase and the goddess statue. Needs no
# ROM or archive.
add_executable(special_floors_test SpecialFloors.cpp)
target_include_directories(special_floors_test PRIVATE collision)
target_link_libraries(special_floors_test PRIVATE dds520_core)
add_test(NAME special_floors COMMAND special_floors_test)

# The player side of combat (src/combat/PlayerDamage.h, CB3): ProcessPlayerDamage on its own RAM by
# results worked from the asm, then in a RoomSession: the damage floors and their boots, the hurt
# timer's gate, a hit kept through the menu, the damage pose and its freeze, the flicker, the "no
# player damage" switch, the rules' strict read. Needs no ROM or archive.
add_executable(player_damage_test combat/PlayerDamage.cpp)
target_include_directories(player_damage_test PRIVATE collision)
target_link_libraries(player_damage_test PRIVATE dds520_core)
add_test(NAME player_damage COMMAND player_damage_test)

# The player's collapse and what ends it (combat/Faint.h, CB4): the rules' strict read,
# LoadPlayerSpecialAnimation's count, poses and end branches, the revive's wait; in a RoomSession on
# hand-made rooms the pad's lock, the revive (the heal, the timer from $10, a held hit dropped, the
# flicker), game over, the stall, the Massan rescue, the duel's actions logged, the debug faint.
# Needs no ROM or archive.
add_executable(faint_test combat/Faint.cpp)
target_include_directories(faint_test PRIVATE collision)
target_link_libraries(faint_test PRIVATE dds520_core)
add_test(NAME faint COMMAND faint_test)

# The player's status effects (combat/Status.h, CB5): the rules' strict read, AddStatusEffect for
# each bit and ring, UpdatePlayerStatusEffects' poison steps, hits, flash, wear-off and death, the
# paralysis timer and the Healing Boots, LoadStatusGfx's count and choice, the confusion and the
# paralysis' pad; in a RoomSession on a hand-made room the room load's icon steps, the menu close's,
# the flash and its
# restore, a poison death, the pad's hold, the confusion's walk, the debug cycle, the rings' wards
# and a session without the rules. Needs no ROM or archive.
add_executable(status_test combat/Status.cpp)
target_include_directories(status_test PRIVATE collision)
target_link_libraries(status_test PRIVATE dds520_core)
add_test(NAME status COMMAND status_test)

# The player's walk cycle (PlayerAnimation) against the game's (PlayerMove, playeranim.asm), walking
# backwards included, and through Player: their CombatFlags turn it backwards until a room's load.
# Needs no ROM or archive.
add_executable(player_animation_test PlayerAnimation.cpp)
target_include_directories(player_animation_test PRIVATE collision)
target_link_libraries(player_animation_test PRIVATE dds520_core)
add_test(NAME player_animation COMMAND player_animation_test)

# A sprite's pose (src/SpriteFrame.h) and the room's entities' (RoomEntities::OnTick) against the game's
# UpdateSpriteFrame and UpdateFrames: the reference model's (scenario/ModelDriver.h) and, given each
# release's archive and ROM, the ROM's own, found by their code, run on the 68000 interpreter
# (conditions/m68k/Cpu.h). ctest runs engine against model; the archives and ROMs are the user's, given
# as arguments (ARCHIVE.zip ROM.bin...).
add_executable(sprite_frame_oracle_test SpriteFrameOracle.cpp)
target_include_directories(sprite_frame_oracle_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} reference conditions collision playback)
target_link_libraries(sprite_frame_oracle_test PRIVATE dds520_core dds520_assets)
add_test(NAME sprite_frame_oracle COMMAND sprite_frame_oracle_test)
if(NOT MSVC)
    target_compile_options(sprite_frame_oracle_test PRIVATE -Wall -Wextra)
endif()

# The player's sprite (Player::Animate, Arrive; GameRules::InitPlayerForRoomLook), in their own graphic
# and in a form's, against the game's UpdatePlayerSprite and InitPlayerForRoom: the reference model's
# UpdateSpriteFrame for the forms and, given each release's archive and ROM, the ROM's own, run on the
# 68000 interpreter. The archives and ROMs are the user's, given as arguments (ARCHIVE.zip ROM.bin...).
add_executable(player_sprite_oracle_test PlayerSpriteOracle.cpp)
target_include_directories(player_sprite_oracle_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} reference conditions collision playback)
target_link_libraries(player_sprite_oracle_test PRIVATE dds520_core dds520_assets)
add_test(NAME player_sprite_oracle COMMAND player_sprite_oracle_test)
if(NOT MSVC)
    target_compile_options(player_sprite_oracle_test PRIVATE -Wall -Wextra)
endif()

# The player's appearance (GameState::Transient::look) in the state (GameRules::InitPlayerForRoomLook,
# InitLoadGameState) and through RoomSession: the rooms' loads, the sheet they're drawn from, a form's
# poses, its collapse (drawn from a later graphic's sheet, which the view has: a window of SDL's dummy
# video driver) and the status effects' gate. Needs no ROM or archive.
add_executable(player_look_test PlayerLook.cpp)
target_include_directories(player_look_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} collision)
target_link_libraries(player_look_test PRIVATE dds520_session_draw)
add_test(NAME player_look COMMAND player_look_test)

# The story's variant of a room and its original (src/RoomTransitions.h: CheckForRoomTransition and
# GetOriginalRoomNum), on made-up tables and the game's. Needs no ROM or archive.
add_executable(room_transitions_test RoomTransitions.cpp)
target_include_directories(room_transitions_test PRIVATE collision ${CMAKE_SOURCE_DIR}/src)
add_test(NAME room_transitions COMMAND room_transitions_test)

# FindYamlBlock (src/assets/YamlBlock.h), which reads each room's flags.room_transitions as an
# archive opens: what a parse reads, or nothing for a file it can't be sure of. Needs no ROM or
# archive (archive_check checks every room file of the archives it's given).
add_executable(yaml_block_test YamlBlock.cpp)
target_include_directories(yaml_block_test PRIVATE collision)
target_link_libraries(yaml_block_test PRIVATE dds520_assets yaml-cpp::yaml-cpp)
add_test(NAME yaml_block COMMAND yaml_block_test)

# The room's entities running their behaviour scripts (src/EntityBehaviours) in the game's frame
# (RoomSession), on hand-made rooms and scripts. Needs no ROM or archive.
add_executable(entity_behaviours_test behaviours/EntityBehaviours.cpp)
target_include_directories(entity_behaviours_test PRIVATE collision)
target_link_libraries(entity_behaviours_test PRIVATE dds520_core)
add_test(NAME entity_behaviours COMMAND entity_behaviours_test)

# The second batch of behaviour commands (src/BehaviourCommands): repeats, steering to a target,
# following and fleeing the player, showing and hiding, hostility, walking backwards, the flashes and
# PlaySound, on hand-made rooms and scripts. Needs no ROM or archive.
add_executable(behaviour_commands_test behaviours/BehaviourCommands.cpp)
target_include_directories(behaviour_commands_test PRIVATE collision)
target_link_libraries(behaviour_commands_test PRIVATE dds520_core)
add_test(NAME behaviour_commands COMMAND behaviour_commands_test)

# The behaviour commands the carry puts an object on (src/BehaviourCarry.cpp): ThrownObject and
# ThrownItem, PutDownObject and PutDownItem, Item (with a fake CarryHost: the stop in UpdateEntities
# and the resume), SpecialAnimation, UpdateCarriedSpritePos; unbound without the action rules. Needs
# no ROM or archive.
add_executable(carry_commands_test behaviours/CarryCommands.cpp)
target_include_directories(carry_commands_test PRIVATE collision)
target_link_libraries(carry_commands_test PRIVATE dds520_core)
add_test(NAME carry_commands COMMAND carry_commands_test)

# The behaviour commands that read and change the game's state (src/BehaviourStateCommands): the
# flags, the switches and the tile swaps, in the game's frame (RoomSession) with a game state, the
# room's map before and after, its load and its reload as the menu closes. Needs no ROM or archive.
add_executable(state_commands_test behaviours/StateCommands.cpp)
target_include_directories(state_commands_test PRIVATE collision)
target_link_libraries(state_commands_test PRIVATE dds520_core)
add_test(NAME state_commands COMMAND state_commands_test)

# The tile swaps (src/TileSwaps): each mode's cells and the heightmap's worked by hand, overlapping
# copies, padding, the map grown as a room loads, the room-load order, and random swaps against the
# reference model's (reference/behav_state_model.h). Needs no ROM or archive.
add_executable(tile_swaps_test TileSwaps.cpp)
target_include_directories(tile_swaps_test PRIVATE reference ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(tile_swaps_test PRIVATE dds520_core)
add_test(NAME tile_swaps COMMAND tile_swaps_test)

# The view masks (rooms/view_masks.yaml): the engine's reading of the file (src/assets/
# ViewMaskFiles), its refusals and a room's rectangles refused outside its map or over a cell a tile
# swap writes. Needs no ROM or archive.
add_executable(view_mask_files_test ViewMaskFiles.cpp)
target_include_directories(view_mask_files_test PRIVATE collision)
target_link_libraries(view_mask_files_test PRIVATE dds520_core)
add_test(NAME view_mask_files COMMAND view_mask_files_test)

# What the original can show of a room (view_masks/ShownModel: the reach, the game's 320 pixels
# across and its 160 map lines round the player), which the view masks must keep out of, and the
# check of a room's masks against it (view_masks/ViewMaskCheck), on hand-made rooms: the model
# against a brute-force sweep of every position the player can stand at, masks passing and failing.
# Needs no ROM or archive.
add_library(view_masks_model STATIC view_masks/ShownModel.cpp view_masks/ViewMaskCheck.cpp ${CMAKE_SOURCE_DIR}/src/RoomLayers.cpp)
target_include_directories(view_masks_model PUBLIC view_masks PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(view_masks_model PUBLIC dds520_core)
add_executable(view_masks_model_test view_masks/ViewMasksModel.cpp)
target_include_directories(view_masks_model_test PRIVATE collision)
target_link_libraries(view_masks_model_test PRIVATE view_masks_model)
add_test(NAME view_masks_model COMMAND view_masks_model_test)

# view_masks_check: the view masks of assets archives or ROMs (the user's, given as arguments: not
# run by ctest) held to that model, every room with tile swaps or masks: no masked pixel may be one
# the original can show (it fails naming the room), and the swaps' sources left drawn are reported.
# --masks FILE.yaml checks a list of masks in place of each archive's.
add_executable(view_masks_check view_masks/ViewMasksCheck.cpp)
target_link_libraries(view_masks_check PRIVATE view_masks_model)

# The inventory menu's logic and its place in the game's frame. Needs no ROM or archive.
add_executable(menu_tests Menu.cpp)
target_include_directories(menu_tests PRIVATE collision)
target_link_libraries(menu_tests PRIVATE dds520_core)
add_test(NAME menu COMMAND menu_tests)

# The load screen's logic (src/LoadScreenModel.h) on hand-made rules and slots, frame by frame. Needs no
# ROM or archive.
add_executable(load_screen_model_test LoadScreenModel.cpp)
target_include_directories(load_screen_model_test PRIVATE collision)
target_link_libraries(load_screen_model_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(load_screen_model_test PRIVATE -Wall -Wextra)
endif()
add_test(NAME load_screen_model COMMAND load_screen_model_test)

# The save slots (src/saves/SaveStore.h) over a storage in memory and a folder on disk, and a write
# that fails (src/script/Storage.h). Needs no ROM or archive.
add_executable(save_store_test saves/SaveStore.cpp)
target_include_directories(save_store_test PRIVATE collision)
target_link_libraries(save_store_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(save_store_test PRIVATE -Wall -Wextra)
endif()
add_test(NAME save_store COMMAND save_store_test)

# A save's text (src/saves/SaveFile.h) and saving to a slot (src/saves/Saver.h) on a made-up archive, with a
# sample file of each version of the format. Needs no ROM or archive.
add_executable(save_file_test saves/SaveFile.cpp)
target_include_directories(save_file_test PRIVATE collision)
target_link_libraries(save_file_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(save_file_test PRIVATE -Wall -Wextra)
endif()
add_test(NAME save_file COMMAND save_file_test ${CMAKE_CURRENT_SOURCE_DIR}/saves/data)
# Saves in each release's archive, moved between them, and against the ROM's own SaveGame, run on the 68000
# interpreter. The archives and ROMs are the user's, given as arguments (DATA RELEASE=ARCHIVE.zip RELEASE=ROM.bin...).
add_executable(save_file_archives_test saves/SaveFileArchives.cpp)
target_include_directories(save_file_archives_test PRIVATE collision conditions ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(save_file_archives_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(save_file_archives_test PRIVATE -Wall -Wextra)
endif()

# The engine's preferences folder (src/PreferencesFolder.h) and its old name's, in a folder of the test's own.
# Linux only: elsewhere the system says where it is.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(preferences_folder_test PreferencesFolder.cpp ${CMAKE_SOURCE_DIR}/src/PreferencesFolder.cpp)
    target_include_directories(preferences_folder_test PRIVATE collision ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(preferences_folder_test PRIVATE SDL3::SDL3)
    add_test(NAME preferences_folder COMMAND preferences_folder_test)
    # The ROM kept there (src/RomProvider.h), with a stand-in for the file dialog's program
    add_executable(rom_provider_test RomProvider.cpp ${CMAKE_SOURCE_DIR}/src/PreferencesFolder.cpp ${CMAKE_SOURCE_DIR}/src/RomProvider.cpp)
    target_include_directories(rom_provider_test PRIVATE collision ${CMAKE_SOURCE_DIR}/src)
    target_compile_definitions(rom_provider_test PRIVATE PROJECT_NAME="rom_provider_test" ROM_PATH="/no/bundled/rom")
    target_link_libraries(rom_provider_test PRIVATE SDL3::SDL3)
    add_test(NAME rom_provider COMMAND rom_provider_test)
endif()

# Item use (src/items/ItemUseRunner.h) on hand-written item files: the runner's frames, texts,
# default, placeholder and B-skip, and the post-use pass in the menu's close (RoomSession). Needs no
# ROM or archive.
add_executable(item_use_runner_tests items/ItemUseRunner.cpp)
target_include_directories(item_use_runner_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(item_use_runner_tests PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(item_use_runner_tests PRIVATE -Wall -Wextra)
endif()
add_test(NAME item_use_runner COMMAND item_use_runner_tests)

# The order the sprites are drawn in (src/SpriteOrder: the game's SortSpritesByDepth), on hand-made
# boxes and through RoomSession on a hand-made room. Needs no ROM or archive.
add_executable(sprite_order_tests SpriteOrder.cpp)
target_include_directories(sprite_order_tests PRIVATE collision)
target_link_libraries(sprite_order_tests PRIVATE dds520_core)
add_test(NAME sprite_order COMMAND sprite_order_tests)

# The sheet frame shown for a pose (ChooseSheetFrame): past an animation's end, the game's frame
# from the animations after it; past the sheet's, a stand-in. And the sheet a pose past its own sheet's end
# lies in (ResolveGlobalPose): on hand-made sheets for ctest and, given each release's archive and ROM,
# against the ROM's own LoadSpriteFrame, run on the 68000 interpreter. The archives and ROMs are the
# user's, given as arguments (ARCHIVE.zip ROM.bin...).
add_executable(sprite_frames_test SpriteFrames.cpp)
target_include_directories(sprite_frames_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} conditions collision playback)
target_link_libraries(sprite_frames_test PRIVATE dds520_core dds520_assets)
add_test(NAME sprite_frames COMMAND sprite_frames_test)

# The same sort against the game's: each release's ROM's own SortSpritesByDepth, found by its code,
# run on the 68000 interpreter (conditions/m68k/Cpu.h) on room 179's sprites and random ones. The
# ROMs are the user's, given as arguments: not run by ctest.
add_executable(sprite_order_rom_test SpriteOrderRom.cpp)
target_include_directories(sprite_order_rom_test PRIVATE collision conditions)
target_link_libraries(sprite_order_rom_test PRIVATE dds520_core)

# Sprites drawn by RoomView where they cover each other, as the Mega Drive shows them, on a hand-made
# room, in a window of SDL's dummy video driver (no window shows). Needs no ROM or archive.
add_executable(room_view_sprites_test
    RoomViewSprites.cpp
    ${CMAKE_SOURCE_DIR}/src/Font.cpp
    ${CMAKE_SOURCE_DIR}/src/Graphics.cpp
    ${CMAKE_SOURCE_DIR}/src/Palette.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomLayers.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomView.cpp
    ${CMAKE_SOURCE_DIR}/src/Texture.cpp
    ${CMAKE_SOURCE_DIR}/src/Utils.cpp)
target_include_directories(room_view_sprites_test PRIVATE collision)
target_link_libraries(room_view_sprites_test PRIVATE dds520_core SDL3::SDL3)
add_test(NAME room_view_sprites COMMAND room_view_sprites_test)

# RoomView::RefreshMap against SetRoom on hand-made rooms whose blocks change, likewise
add_executable(room_view_refresh_test
    RoomViewRefresh.cpp
    ${CMAKE_SOURCE_DIR}/src/Font.cpp
    ${CMAKE_SOURCE_DIR}/src/Graphics.cpp
    ${CMAKE_SOURCE_DIR}/src/Palette.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomLayers.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomView.cpp
    ${CMAKE_SOURCE_DIR}/src/Texture.cpp
    ${CMAKE_SOURCE_DIR}/src/Utils.cpp)
target_include_directories(room_view_refresh_test PRIVATE collision)
target_link_libraries(room_view_refresh_test PRIVATE dds520_core SDL3::SDL3)
add_test(NAME room_view_refresh COMMAND room_view_refresh_test)

# RoomView's colours on a hand-made room: the backdrop in the room's line's colour 0 as it is now (the
# poison's flash, Friday's and Gola's CRAM writes, a white fade), and a fade of all 64 colours
# darkening line 3's 10-15, likewise
add_executable(room_view_colours_test
    RoomViewColours.cpp
    ${CMAKE_SOURCE_DIR}/src/Font.cpp
    ${CMAKE_SOURCE_DIR}/src/Graphics.cpp
    ${CMAKE_SOURCE_DIR}/src/Palette.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomLayers.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomView.cpp
    ${CMAKE_SOURCE_DIR}/src/Texture.cpp
    ${CMAKE_SOURCE_DIR}/src/Utils.cpp)
target_include_directories(room_view_colours_test PRIVATE collision)
target_link_libraries(room_view_colours_test PRIVATE dds520_core SDL3::SDL3)
add_test(NAME room_view_colours COMMAND room_view_colours_test)

# RoomView's rows moved across on their own (SetRowWarp: the Spell Book's ripple; the tree warp's waves),
# likewise, with SDL's other renderers too where one starts with no window shown. Needs no ROM or archive.
add_executable(room_view_warp_test
    RoomViewWarp.cpp
    ${CMAKE_SOURCE_DIR}/src/Font.cpp
    ${CMAKE_SOURCE_DIR}/src/Graphics.cpp
    ${CMAKE_SOURCE_DIR}/src/Palette.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomLayers.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomView.cpp
    ${CMAKE_SOURCE_DIR}/src/Texture.cpp
    ${CMAKE_SOURCE_DIR}/src/Utils.cpp)
target_include_directories(room_view_warp_test PRIVATE collision)
target_link_libraries(room_view_warp_test PRIVATE dds520_core SDL3::SDL3)
add_test(NAME room_view_warp COMMAND room_view_warp_test)

# RoomView's view masks (RoomGraphics::view_masks): their blocks left out of the drawing, each in its
# layers, and nothing else changed, through SetRoom, RefreshMap, the tile animation and the setting
# turned off and on, likewise. Needs no ROM or archive.
add_executable(room_view_mask_test
    RoomViewMask.cpp
    ${CMAKE_SOURCE_DIR}/src/Font.cpp
    ${CMAKE_SOURCE_DIR}/src/Graphics.cpp
    ${CMAKE_SOURCE_DIR}/src/Palette.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomLayers.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomView.cpp
    ${CMAKE_SOURCE_DIR}/src/Texture.cpp
    ${CMAKE_SOURCE_DIR}/src/Utils.cpp)
target_include_directories(room_view_mask_test PRIVATE collision)
target_link_libraries(room_view_mask_test PRIVATE dds520_core SDL3::SDL3)
add_test(NAME room_view_mask COMMAND room_view_mask_test)

# The inventory menu drawn from a ROM or an assets archive, in a window (SDL_VIDEO_DRIVER=dummy
# works), and the in-game textbox under a fade. The ROM or archive is the user's, given as the argument: not run by ctest. The engine's own
# assets (the ASCII fonts the ROM's are merged over) are the source tree's, which the engine ships.
add_executable(equipment_test
    Equipment.cpp
    ${CMAKE_SOURCE_DIR}/src/DefaultAssets.cpp
    ${CMAKE_SOURCE_DIR}/src/DialogueBox.cpp
    ${CMAKE_SOURCE_DIR}/src/Font.cpp
    ${CMAKE_SOURCE_DIR}/src/Graphics.cpp
    ${CMAKE_SOURCE_DIR}/src/Hud.cpp
    ${CMAKE_SOURCE_DIR}/src/InventoryMenu.cpp
    ${CMAKE_SOURCE_DIR}/src/Keyboard.cpp
    ${CMAKE_SOURCE_DIR}/src/Palette.cpp
    ${CMAKE_SOURCE_DIR}/src/Texture.cpp
    ${CMAKE_SOURCE_DIR}/src/UIBox.cpp
    ${CMAKE_SOURCE_DIR}/src/Utils.cpp
    ${CMAKE_SOURCE_DIR}/src/VarWidthFont.cpp)
target_include_directories(equipment_test PRIVATE collision)
target_compile_definitions(equipment_test PRIVATE ENGINE_ASSETS_DIR="${ENGINE_ASSETS_DIR}")
target_link_libraries(equipment_test PRIVATE dds520_core SDL3::SDL3)

# The game state (src/state: flags, inventory, gold, health, the room load's bookkeeping, the music's
# choice, the items hidden as a room loads, the HUD's numbers, the dump) against the game's routines
# transliterated from the disassembly (state/AsmModel.h), on hand-made and random states. Needs no ROM
# or archive.
add_executable(state_tests state/StateTests.cpp)
target_include_directories(state_tests PRIVATE collision)
target_link_libraries(state_tests PRIVATE dds520_state)
add_test(NAME state COMMAND state_tests)

# The inventory menu opened on the game state and its result written back (src/StateMenu.h). Needs no
# ROM or archive.
add_executable(state_menu_test state/StateMenu.cpp)
target_include_directories(state_menu_test PRIVATE collision)
target_link_libraries(state_menu_test PRIVATE dds520_core)
add_test(NAME state_menu COMMAND state_menu_test)

# The game state in the player's session (RoomSession): a room's load, the items and entities hidden
# as it loads, the music it starts and the tree warp, the menu's lock; on hand-made rooms. Needs no
# ROM or archive.
add_executable(state_session_test state/StateSession.cpp)
target_include_directories(state_session_test PRIVATE collision)
target_link_libraries(state_session_test PRIVATE dds520_core)
add_test(NAME state_session COMMAND state_session_test)

# The game state's values as each release's ROM holds them (state/RomOracle.h, read without
# liblandstalker), a new game started with them, and every room loaded at it hiding no item, and the
# Life Stock alarm's rooms (Kazalt's shop) loaded as the game loads them (RoomSession). The
# disassembly directory, with the six ROMs, and any archives are the user's, given as arguments: not
# run by ctest.
add_executable(state_data_test state/StateData.cpp)
target_include_directories(state_data_test PRIVATE collision)
target_link_libraries(state_data_test PRIVATE dds520_core)

# liblandstalker's read of the game state's data the game keeps in its code (the state's sizes and
# values, the new game, the room music's flag tests, the spawn code's item limits and overlap
# parking sprite, the flags' names) from each release's ROM and the disassembly, its refusals and its
# write back into a ROM and a copy of the disassembly's code; and the engine's read of archives' state
# files, and its refusals of changed ones. The disassembly directory, with the six ROMs, and the
# archives are the user's, given as arguments: not run by ctest.
add_executable(ll_state_read_test state/ll_state_read.cpp)
target_include_directories(ll_state_read_test PRIVATE collision)
target_link_libraries(ll_state_read_test PRIVATE dds520_assets landstalker yaml-cpp::yaml-cpp)

# The Lua scripting foundation (src/world, src/script, the archive's lua/, Lua conditions): its own
# directory's tests (lua/CMakeLists.txt)
add_subdirectory(lua)

# The WaitForCondition oracle's 68000 interpreter (conditions/m68k/Cpu.h) on hand-assembled
# instructions, and the encodings it refuses. Needs no ROM or archive.
add_executable(m68k_cpu_test conditions/m68k/cpu_test.cpp)
add_test(NAME m68k_cpu COMMAND m68k_cpu_test)

# The combat oracle's harness (combat/CombatOracle.h): each release's own HandleAttack and
# ProcessDeadEnemies, found by their code, run on the 68000 interpreter over hand-built sweeps,
# against the damage formula and what the asm says they do. ctest runs its self-test on
# hand-assembled code; the ROMs are the user's, given as arguments.
add_executable(combat_oracle_test combat/combat_oracle_test.cpp)
target_include_directories(combat_oracle_test PRIVATE conditions ${CMAKE_SOURCE_DIR}/src)
add_test(NAME combat_oracle COMMAND combat_oracle_test --self-test)

# The player side of combat (src/combat/PlayerDamage.h: ProcessPlayerDamage, _UpdateHurtTimer,
# PlayerDeath, CalculateEnemyDamageOutput) against each release's own code run by the 68000 oracle
# (combat/PlayerDamageOracle.cpp), by the rules the release's archive holds: every hurt timer stage,
# every hit code and facing, the paralysis roll at every count, every seed, and random states. The
# archives and ROMs are the user's, given as arguments: not run by ctest.
add_executable(player_damage_oracle_test combat/PlayerDamageOracle.cpp)
target_include_directories(player_damage_oracle_test PRIVATE conditions ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(player_damage_oracle_test PRIVATE dds520_core)

# The enemies' side of combat (src/combat/EnemyDamage.h, CB7) against each release's own HandleAttack,
# ProcessDeadEnemies, EB_ThrownObject's hit and EB_Loot, found by their bytes and run on the 68000
# interpreter (combat/EnemyDamageOracle.cpp), by the rules the release's archive holds: the whole
# sprite table, the flags, the inventory, g_RNG, the sounds, the B routines run and the registers the
# game carries between slots, over random rooms. The archives and ROMs are the user's, given as
# arguments: not run by ctest.
add_executable(enemy_damage_oracle_test combat/EnemyDamageOracle.cpp)
target_include_directories(enemy_damage_oracle_test PRIVATE conditions ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(enemy_damage_oracle_test PRIVATE dds520_core)

# The player's collapse and what ends it (src/combat/Faint.h, CB4) against each release's own
# LoadPlayerSpecialAnimation (playerspecialanim.asm), found by its bytes and run on the 68000
# interpreter a call a frame, with GetItemQtyAndMaxQty, CheckAndConsumeItem, Sleep, WaitUntilVBlank
# (the VBlank the oracle's, Friday's step run), SetPlayerIdlePose and EkeEkeHealthRecover running too
# (combat/FaintOracle.cpp), by the rules the release's archive holds: every count, whole collapses
# for each facing, EkeEke count, maximum health, the stall, the rescue and the duel, IF_NO_DRAW and
# the dog; and GameOver's sound and VBlanks. The archives and ROMs are the user's, given as
# arguments: not run by ctest.
add_executable(faint_oracle_test combat/FaintOracle.cpp)
target_include_directories(faint_oracle_test PRIVATE conditions ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(faint_oracle_test PRIVATE dds520_core)

# The player's status effects (src/combat/Status.h, CB5) against each release's own AddStatusEffect,
# UpdatePlayerStatusEffects (with RemoveHealth, AddHealth, ClearPlayerStatus and PlayerDeath),
# LoadStatusGfx, ProcessControlScript's _liveInput and HandleDirectionalInput's dispatch, found by
# their bytes and run on the 68000 interpreter (combat/StatusOracle.cpp), by the rules the release's
# archive holds: every d0 and ring, random ticks and whole poisoned walks to the wear-off or the
# death, every icon count and ailment, every pad. The archives and ROMs are the user's, given as
# arguments: not run by ctest.
add_executable(status_oracle_test combat/StatusOracle.cpp)
target_include_directories(status_oracle_test PRIVATE conditions ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(status_oracle_test PRIVATE dds520_core)

# The enemy AI (CB6: src/script/AiApi.cpp, the archive's entities/enemy_ai/ bodies run by the
# ScriptHost) against each release's own AI bank, run on the 68000 interpreter (combat/AiRom.h) on
# the same RAM and stubs (combat/AiCorpus.h): random states and runs, every AIState and AnimPhase,
# aimed rolls, re-tuned values (the ROM patched by liblandstalker's write-back) at their extremes, the
# register scramble, a fresh host each case. The archives and ROMs are the user's, given as
# arguments (--quick for a short run): not run by ctest.
add_executable(ai_oracle_test combat/AiOracle.cpp)
target_include_directories(ai_oracle_test PRIVATE conditions ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ai_oracle_test PRIVATE dds520_core)
# (CB8) Each ported routine's Lua body (--routines: a list) against each release's own code, the same
# way, its sprite one of the routine's types (combat/AiRoutineOracle.cpp): not run by ctest
add_executable(ai_routine_oracle_test combat/AiRoutineOracle.cpp)
target_include_directories(ai_routine_oracle_test PRIVATE conditions ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ai_routine_oracle_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(ai_routine_oracle_test PRIVATE -Wall -Wextra)
endif()

# liblandstalker's read of the combat values (entities/combat.yaml), the damage floors
# (physics.yaml's floors.damage) and the enemy AI routines (enemy_ai.yaml's routines) from each
# release's ROM and the disassembly, its refusals, its write back to the ROM and the disassembly
# (byte for byte when unchanged), and the engine's read of an archive's. The disassembly directory,
# with the six ROMs, and the archive are the user's, given as arguments: not run by ctest.
# liblandstalker's read of the action button's code values (SpriteData::GetPlayerActionRules,
# entities/player_actions.yaml) from each release's ROM and disassembly, its refusals, its write
# back, and the engine's read of the archive's file. The disassembly directory and an archive are
# the user's, given as arguments: not run by ctest.
add_executable(action_rules_read_test actions/ActionRulesRead.cpp)
target_include_directories(action_rules_read_test PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(action_rules_read_test PRIVATE dds520_assets)

# The action button's sign and sword pieces (src/PlayerActions.h's SignSlot, IncrementSwordCharge,
# DecreaseSwordCharge, PrimedSword, AdvanceSwing and SwordWallClinks), as the engine reads their
# values from each archive, against that release's own CheckTalk, IncrementSwordCharge,
# DecreaseSwordCharge, SwordSwing and _swingAdvance run by the 68000 oracle (given each archive's ROM:
# --rom). The archives and ROMs are the user's, given as arguments: not run by ctest.
add_executable(action_oracle_test actions/ActionOracle.cpp)
target_include_directories(action_oracle_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} conditions)
target_link_libraries(action_oracle_test PRIVATE dds520_core)

# A chest's lid as the engine draws it (SessionDraw.h) frame by frame as the action button opens it,
# for an item, gold, the empty chest and a full bag, and the tile animations' steps meanwhile, in
# each archive given (actions/ChestLidDrawn.cpp). The archives are the user's, given as arguments:
# not run by ctest.
add_executable(chest_lid_drawn_test actions/ChestLidDrawn.cpp)
target_include_directories(chest_lid_drawn_test PRIVATE collision actions)
target_link_libraries(chest_lid_drawn_test PRIVATE dds520_session_draw)

# The wall signs' census: every room's sign cells, the dialogue slots they read (SignSlot) and the
# characters their rooms (or the rooms they stand in for) have for them, counted and checked against
# the counts given. The archives are the user's, given as arguments: not run by ctest.
add_executable(sign_census_test actions/SignCensus.cpp)
target_include_directories(sign_census_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(sign_census_test PRIVATE dds520_core)

add_executable(combat_read_test combat/CombatRead.cpp)
target_include_directories(combat_read_test PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(combat_read_test PRIVATE dds520_assets)

# The combat state (design CB1): the enemy stats, MaxHealth, gold and type an entity spawns with and
# ResetToInitParams puts back, MakeHostile's stats, a looping tick undone, and the combat RAM a game
# start and a load zero and the tick journal puts back, on hand-made rooms (ctest); with each
# release's archive and ROM (the user's, given as arguments), the engine's enemy stats against the
# reference model's GetEnemyStats on the ROM's own table.
add_executable(combat_state_test combat/CombatState.cpp)
target_include_directories(combat_state_test PRIVATE reference ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(combat_state_test PRIVATE dds520_core)
add_test(NAME combat_state COMMAND combat_state_test)

# The enemy AI in the game's frame (CB6: EntityBehaviours' RunAi, RunSpecialAi, AiOnTick; EngineWorld's
# kit) on hand-made rooms and scripts, liblandstalker's canonical bodies or edited ones: dispatch by
# the current type, the stock Orc1's chase and swing and its hit, $2B, failures and depth, the
# budgets, the enemy_tick hook, an archive without bodies. Needs no ROM or archive.
add_executable(enemy_ai_engine_test behaviours/EnemyAi.cpp)
target_include_directories(enemy_ai_engine_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(enemy_ai_engine_test PRIVATE dds520_core landstalker)
add_test(NAME enemy_ai_engine COMMAND enemy_ai_engine_test)

# The WaitForCondition oracle (conditions/m68k/ConditionOracle.h): each release's own trigger handlers
# run on game states, every instruction they reach decoded, its self-tests against results worked by
# hand from the asm, every branch of every handler seen both ways on generated states, and the six
# releases agreeing. Independent of the engine and liblandstalker. The ROMs are the user's, given as
# arguments: not run by ctest.
add_executable(condition_oracle_test conditions/m68k/oracle_test.cpp)

# The WaitForCondition conditions of assets archives as the engine reads them
# (entities/behaviours/conditions/, src/assets/ConditionFiles.h): each archive's set, their equality,
# the golden files (liblandstalker's tests/data/conditions, --golden), the engine's refusals of broken
# sets, and, given each archive's ROM (--rom), every condition evaluated over the game's RAM by its
# documented meaning (conditions/RamWorld.h) against that release's handler run by the oracle. The
# archives and ROMs are the user's, given as arguments: not run by ctest.
add_executable(condition_archive_test conditions/ConditionArchive.cpp)
target_include_directories(condition_archive_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} conditions)
target_link_libraries(condition_archive_test PRIVATE dds520_assets)

# The engine's WaitForCondition evaluator (src/conditions/ConditionEval.h) on each archive's
# conditions against that release's handlers run by the oracle, given each archive's ROM (--rom):
# the same answers, RAM writes and sounds on every generated state, every branch both ways, and
# where the engine stops for what it doesn't keep. The archives and ROMs are the user's, given as
# arguments: not run by ctest.
add_executable(engine_oracle_test conditions/EngineOracle.cpp)
target_include_directories(engine_oracle_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} conditions)
target_link_libraries(engine_oracle_test PRIVATE dds520_assets dds520_conditions)

# The engine's room actions (src/rooms/RoomActions.h) on each archive's rooms/room_actions.yaml
# against that release's own DoCustomRoomActions run by the 68000 oracle (rooms/RoomActionOracle.h),
# given each archive's ROM (--rom): every byte of work RAM the ROM writes is the engine's, and every
# branch of the chain and its helpers is seen both ways, on generated states. The archives and ROMs
# are the user's, given as arguments: not run by ctest.
add_executable(room_action_oracle_test rooms/RoomActionOracleTest.cpp)
target_include_directories(room_action_oracle_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} conditions)
target_link_libraries(room_action_oracle_test PRIVATE dds520_core)

# The room actions as the engine's room loads run them (RoomSession), on each archive's keyed rooms,
# big-tree rooms and Tibor's, against that release's own DoCustomRoomActions run by the 68000 oracle
# on the same inputs (given each archive's ROM: --rom). The archives and ROMs are the user's, given
# as arguments: not run by ctest.
add_executable(room_action_rooms_test rooms/RoomActionRooms.cpp)
target_include_directories(room_action_rooms_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} conditions)
target_link_libraries(room_action_rooms_test PRIVATE dds520_core)

# The room load's flag passes (the room actions, then RoomEntities::ApplyFlagTables: the visibility
# and one-time tables, the cleared room's and the locked door's end of the list, the permanent
# switches, the sacred trees cut) on each archive's rooms against that release's own CheckFlags run
# whole by the 68000 oracle (rooms/RoomActionOracle.h), given each archive's ROM (--rom): every byte
# of work RAM the ROM writes is the engine's, the X:Y FIX_SPRITE_HIDE clears after an end too (counted
# per release); every branch of the flag passes seen both ways; every sprite door ends the list; every
# tree of every room with sacred trees hidden and left. The archives and ROMs are the user's, given as
# arguments: not run by ctest.
add_executable(check_flags_oracle_test rooms/CheckFlagsOracle.cpp)
target_include_directories(check_flags_oracle_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} conditions)
target_link_libraries(check_flags_oracle_test PRIVATE dds520_core)

# Item use (src/items/ItemUseRunner.h) against each release's own UseItem and RunItemPostUse run by
# the 68000 oracle (items/ItemUseOracle.cpp, item-use design §5.3): every handler the engine runs, on
# random RAM, leaves the same state, sounds, texts, tile swaps and frames; the rest are refused. The
# ROMs (each after its archive, for the status rules an inflict runs on) are the user's, given as
# arguments: not run by ctest.
add_executable(item_use_oracle_test items/ItemUseOracle.cpp)
target_include_directories(item_use_oracle_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} conditions ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(item_use_oracle_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(item_use_oracle_test PRIVATE -Wall -Wextra)
endif()

# The dialogue textbox printer and script runner (dialogue scripts design DS4, DS5: src/dialogue/),
# headless, on each release's archive (REL=ARCHIVE): the printer's frames, the Yes/No prompt's input
# rules and layout, the speaker name per release, the runner's semantics on made-up scripts, and
# every table entry of the archive run to its end or refused by the capability check, and every
# cutscene dialogue through the cutscene runner's seam (ScriptedCutsceneDialogue). The archives
# are the user's, given as arguments: not run by ctest.
add_executable(dialogue_test dialogue/DialogueTest.cpp)
target_include_directories(dialogue_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(dialogue_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(dialogue_test PRIVATE -Wall -Wextra)
endif()

# The Spell Book's set piece and the church cure's runs (dialogue/SpellBookEffect.h) by the game's values
# and others. Needs no ROM or archive.
add_executable(spell_book_effect_test dialogue/SpellBookEffect.cpp)
target_include_directories(spell_book_effect_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(spell_book_effect_test PRIVATE dds520_core)
add_test(NAME spell_book_effect COMMAND spell_book_effect_test)
if(NOT MSVC)
    target_compile_options(spell_book_effect_test PRIVATE -Wall -Wextra)
endif()

# The Spell Book's set piece against each release's own SpellBook, run whole on the WaitForCondition
# oracle's 68000 interpreter: the colours and the lines' scroll of its every frame, and that it leaves
# nothing else changed. Given ARCHIVE ROM pairs (the user's): not run by ctest.
add_executable(spellbook_oracle_test dialogue/SpellBookOracle.cpp)
target_include_directories(spellbook_oracle_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} conditions)
target_link_libraries(spellbook_oracle_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(spellbook_oracle_test PRIVATE -Wall -Wextra)
endif()

# The dialogue script runner against each release's own RunTextCmd (dialogue scripts design DS6),
# on the WaitForCondition oracle's 68000 interpreter with the textbox, the prompt and the set
# pieces stubbed: every table entry on random RAM and answer patterns, the events in order and the
# state left compared. Given ARCHIVE ROM pairs (the user's): not run by ctest.
add_executable(dialogue_oracle_test dialogue/DialogueOracle.cpp)
target_include_directories(dialogue_oracle_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} conditions)
target_link_libraries(dialogue_oracle_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(dialogue_oracle_test PRIVATE -Wall -Wextra)
endif()

# A cutscene dialogue's printing against each release's own, nothing of the textbox stubbed
# (dialogue/PrinterOracle.cpp): LoadCutsceneDialogue run whole on the 68000 interpreter beside the
# engine's printer, in sequences of dialogues and textbox steps on random pads, the text's pixels,
# the arrows, the sounds and the state compared at every frame. Given ARCHIVE ROM pairs (the user's):
# not run by ctest.
add_executable(printer_oracle_test dialogue/PrinterOracle.cpp)
target_include_directories(printer_oracle_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} conditions)
target_link_libraries(printer_oracle_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(printer_oracle_test PRIVATE -Wall -Wextra)
endif()

# Friday's overlay animation (src/friday/Friday.h) frame by frame on hand-made rules with the game's
# values: each state, the gate, the journal's entry, the strict read of entities/friday.yaml.
add_executable(friday_tests friday/FridayTest.cpp)
target_include_directories(friday_tests PRIVATE collision)
target_link_libraries(friday_tests PRIVATE dds520_core)
add_test(NAME friday COMMAND friday_tests)

# Friday's overlay animation against each release's own UpdateFridayAnimation run by the 68000
# oracle (friday/FridayOracle.cpp): the engine's friday::Step, by the rules liblandstalker reads from
# the same ROM, leaves the same RAM, tiles, sounds and colours frame by frame, over the revive's and
# the rescue's sequences, every path, every state, the gate, and random states and writes. The ROMs
# are the user's, given as arguments: not run by ctest.
add_executable(friday_oracle_test friday/FridayOracle.cpp)
target_include_directories(friday_oracle_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} conditions)
target_link_libraries(friday_oracle_test PRIVATE dds520_core)

# The game's sound queue (src/SoundQueue.h: trap #0 and ProcessSoundQueue) on hand-made words, and
# the session's sounds queued in their order (src/SessionSounds.h). Needs no ROM or archive.
add_executable(sound_queue_tests audio/SoundQueueTest.cpp)
target_include_directories(sound_queue_tests PRIVATE collision)
target_link_libraries(sound_queue_tests PRIVATE dds520_core)
add_test(NAME sound_queue COMMAND sound_queue_tests)

# The game's sound queue against each release's own Trap00Handler, ProcessSoundQueue and
# EB_PlaySound run by the 68000 oracle (audio/SoundQueueOracle.cpp), from random states, traps and
# VBlanks: the same queue, stack, depth, wait and mailbox writes. The ROMs are the user's, given as
# arguments: not run by ctest.
add_executable(sound_queue_oracle_test audio/SoundQueueOracle.cpp)
target_include_directories(sound_queue_oracle_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} conditions)
target_link_libraries(sound_queue_oracle_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(sound_queue_tests PRIVATE -Wall -Wextra)
    target_compile_options(sound_queue_oracle_test PRIVATE -Wall -Wextra)
endif()

# The WaitForCondition command in the engine (src/BehaviourConditions.cpp over EngineWorld), on
# hand-made rooms: the game's conditions (the golden set, liblandstalker's tests/data/conditions)
# against the reference evaluator over the game's RAM (conditions/RamWorld.h) on random engine
# states mapped to it, and the command's own rules (same-tick chaining, room order, the loop's undo,
# declared values, the stops, Explain). Needs no ROM or archive.
add_executable(conditions_engine_test behaviours/Conditions.cpp)
target_include_directories(conditions_engine_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} conditions)
target_link_libraries(conditions_engine_test PRIVATE dds520_core)
add_test(NAME conditions_engine COMMAND conditions_engine_test
         ${CMAKE_SOURCE_DIR}/modules/liblandstalker/tests/data/conditions)
foreach(target IN ITEMS friday_tests friday_oracle_test m68k_cpu_test screen_machine_test screen_files_test screen_data_read_test archive_left_out_test screens_test screens_oracle_test combat_oracle_test player_damage_oracle_test enemy_damage_oracle_test faint_oracle_test status_oracle_test combat_read_test action_rules_read_test action_oracle_test chest_lid_drawn_test sign_census_test condition_oracle_test condition_archive_test engine_oracle_test conditions_engine_test room_action_oracle_test room_action_rooms_test check_flags_oracle_test)
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endforeach()

# (Not equipment_test, room_view_sprites_test, room_view_refresh_test, room_view_colours_test, room_view_mask_test or
# screens_draw_test: they build the engine's drawing sources, which the
# engine builds without these)
foreach(target IN ITEMS collision_tests reference_model_test arrival_rom_test reference_behaviour_test reference_behaviour_commands_test model_trace scenario_test physics_read_test code_tables_read_test screen_pictures_test screen_rules_read_test
        archive_check elevator_rooms_test scratch_flag_rooms_test sprite_list_end_test key_doors_test effects_tests warp_pads_test room_changes_test menu_reload_test room_load_passes_test room_actions_test room_action_load_test special_floors_test player_animation_test room_transitions_test yaml_block_test menu_tests sprite_order_tests sprite_frames_test sprite_order_rom_test behaviour_program_tests behaviour_read_test
        entity_behaviours_test behaviour_commands_test carry_commands_test state_commands_test tile_swaps_test view_mask_files_test view_masks_model view_masks_model_test view_masks_check state_tests state_menu_test state_session_test state_data_test ll_state_read_test
        combat_state_test player_actions_test player_damage_test faint_test status_test ai_oracle_test enemy_ai_engine_test)
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endforeach()

# The cutscene runner (src/cutscenes/CutsceneRunner.h) on hand-made cutscenes over a fake world
# (cutscenes/RamWorld.h), its dialogue the tests' double (cutscenes/FixedCutsceneDialogue.h): frames,
# loops, registers, fields, tests, calls and labels, abandon, wait_until, the dialogue seam's
# contract (over with no frame, the hold, the latch, the error), the capability check. Needs no ROM
# or archive.
add_executable(cutscene_runner_test cutscenes/CutsceneRunnerTest.cpp)
target_include_directories(cutscene_runner_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(cutscene_runner_test PRIVATE dds520_core)
add_test(NAME cutscene_runner COMMAND cutscene_runner_test)
if(NOT MSVC)
    target_compile_options(cutscene_runner_test PRIVATE -Wall -Wextra)
endif()

# Which cutscenes the engine refuses in play, and why (cutscenes/CutsceneCensus.cpp:
# RoomSession::CutsceneMissing), against the golden file (cutscenes/data/refused_cutscenes.txt):
# cutscene_census_test --golden FILE ARCHIVE.zip... (the user's archives: run by the data checks)
add_executable(cutscene_census_test cutscenes/CutsceneCensus.cpp)
target_link_libraries(cutscene_census_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(cutscene_census_test PRIVATE -Wall -Wextra)
endif()

# The cutscene runner against each ROM's own handlers (cutscenes/CutsceneOracle.cpp, the cutscene
# design §8.4): every cutscene action on random RAM, both answers, the same stubs on both sides;
# frames, the trace of the stubbed calls, the abandon and RAM agree. With --composed, the dialogue
# isn't stubbed: the game's PlayCutsceneScript inside the CSA against the engine's
# ScriptedCutsceneDialogue over the same RAM, three answer patterns. Data: archives and ROMs
# (cutscene_oracle_test [--quick] [--composed] ARCHIVE --rom ROM ...), run by the data checks.
add_executable(cutscene_oracle_test cutscenes/CutsceneOracle.cpp)
target_include_directories(cutscene_oracle_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(cutscene_oracle_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(cutscene_oracle_test PRIVATE -Wall -Wextra)
endif()

# A cutscene's hold on the frame inside an entity's tick (EntityBehaviours: Flow::SUSPEND, Resume
# normal and abandon, the journal's commit), through the engine's binding of StartLoCutscene. Needs
# no ROM or archive.
add_executable(cutscene_suspend_test cutscenes/SuspendTest.cpp)
target_include_directories(cutscene_suspend_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(cutscene_suspend_test PRIVATE dds520_core)
add_test(NAME cutscene_suspend COMMAND cutscene_suspend_test)
if(NOT MSVC)
    target_compile_options(cutscene_suspend_test PRIVATE -Wall -Wextra)
endif()

# A cutscene inside an enemy AI's tick (Room226's knight) against each ROM's own UpdateEntities on the
# 68000 interpreter (cutscenes/AiCutsceneOracle.cpp), and which entities could start one there. Data:
# archives and ROMs (ai_cutscene_oracle_test [--golden FILE] ARCHIVE ROM ...), run by the data checks.
add_executable(ai_cutscene_oracle_test cutscenes/AiCutsceneOracle.cpp)
target_include_directories(ai_cutscene_oracle_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ai_cutscene_oracle_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(ai_cutscene_oracle_test PRIVATE -Wall -Wextra)
endif()

# Cutscenes as RoomSession runs them (RoomCutscenes.cpp): the frozen frames, the capability check,
# hand-over, the dialogue in the script textbox (its prompts, its holds, what a room load or an item's
# post-use does to it), the white fades, a room load, the hitbox and centre words, on a hand-made
# room, scripts, dialogue and cutscenes. Needs no ROM or archive.
add_executable(cutscene_session_test cutscenes/SessionTest.cpp)
target_include_directories(cutscene_session_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(cutscene_session_test PRIVATE dds520_core)
add_test(NAME cutscene_session COMMAND cutscene_session_test)
if(NOT MSVC)
    target_compile_options(cutscene_session_test PRIVATE -Wall -Wextra)
endif()

# Whole frames as the engine draws them (src/FrameParts.h: main.cpp's frame composition, the room,
# the sprites, the HUD, the textbox and the menu), headless, against each release's golden hashes
# (limits/data): no vanilla pixel moves while the hardware limits are removed. The archives are the
# user's (vanilla_frames_test --golden limits/data RELEASE=ARCHIVE...): run by the data checks.
add_executable(vanilla_frames_test
    limits/VanillaFrames.cpp
    ${CMAKE_SOURCE_DIR}/src/FrameParts.cpp
    ${CMAKE_SOURCE_DIR}/src/SessionSprites.cpp
    ${CMAKE_SOURCE_DIR}/src/DefaultAssets.cpp
    ${CMAKE_SOURCE_DIR}/src/DialogueBox.cpp
    ${CMAKE_SOURCE_DIR}/src/Font.cpp
    ${CMAKE_SOURCE_DIR}/src/Graphics.cpp
    ${CMAKE_SOURCE_DIR}/src/Hud.cpp
    ${CMAKE_SOURCE_DIR}/src/InventoryMenu.cpp
    ${CMAKE_SOURCE_DIR}/src/Keyboard.cpp
    ${CMAKE_SOURCE_DIR}/src/Palette.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomLayers.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomView.cpp
    ${CMAKE_SOURCE_DIR}/src/TextBox.cpp
    ${CMAKE_SOURCE_DIR}/src/TextLabel.cpp
    ${CMAKE_SOURCE_DIR}/src/Texture.cpp
    ${CMAKE_SOURCE_DIR}/src/UIBox.cpp
    ${CMAKE_SOURCE_DIR}/src/Utils.cpp
    ${CMAKE_SOURCE_DIR}/src/VarWidthFont.cpp)
target_include_directories(vanilla_frames_test PRIVATE collision ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(vanilla_frames_test PRIVATE ENGINE_ASSETS_DIR="${ENGINE_ASSETS_DIR}")
target_link_libraries(vanilla_frames_test PRIVATE dds520_core dds520_clock SDL3::SDL3)
# (The engine's drawing sources aren't built with -Wall: only these two, without -Wextra for
# Drawable.h's unused parameters)
if(NOT MSVC)
    set_source_files_properties(limits/VanillaFrames.cpp ${CMAKE_SOURCE_DIR}/src/FrameParts.cpp TARGET_DIRECTORY vanilla_frames_test
                                PROPERTIES COMPILE_OPTIONS "-Wall")
endif()

# The archives' palettes as the engine reads them (limits/AssetPalettes.cpp): every palette's words
# against each release's golden file (limits/data), the own colours' keys read and refused. The
# archives are the user's (asset_palette_test --golden limits/data RELEASE=ARCHIVE...): run by the
# data checks.
add_executable(asset_palette_test limits/AssetPalettes.cpp)
target_include_directories(asset_palette_test PRIVATE collision ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(asset_palette_test PRIVATE dds520_core)
if(NOT MSVC)
    target_compile_options(asset_palette_test PRIVATE -Wall -Wextra)
endif()

# PaletteOps.h's colours against the code's words (limits/PaletteOpsTest.cpp, T1): D(w), the fade's
# levels, the whole-line operations' tones, the visual effects and the view's order, on every word.
# Needs no ROM or archive.
add_executable(palette_ops_test limits/PaletteOpsTest.cpp)
target_include_directories(palette_ops_test PRIVATE collision)
target_link_libraries(palette_ops_test PRIVATE dds520_core SDL3::SDL3)
add_test(NAME palette_ops COMMAND palette_ops_test)
if(NOT MSVC)
    target_compile_options(palette_ops_test PRIVATE -Wall -Wextra)
endif()

# The lines the session keeps (limits/PaletteLines.cpp, T4): the room's as its palette animations, the
# poison's fill and a changed base leave it, own colours and tone beside the words (PaletteAnimator), and
# the entities' own lines (RoomEntities). Needs no ROM or archive.
add_executable(palette_lines_test limits/PaletteLines.cpp)
target_include_directories(palette_lines_test PRIVATE collision)
target_link_libraries(palette_lines_test PRIVATE dds520_core)
add_test(NAME palette_lines COMMAND palette_lines_test)
if(NOT MSVC)
    target_compile_options(palette_lines_test PRIVATE -Wall -Wextra)
endif()

# The UI's colours (limits/HudColours.cpp, T8 and T10): the status bar's line, its own colours and an
# image's under the fades and effects, a palette's colours from its words, a texture in own colours and
# in rgb, and the FPS box's pulse, which stays its own. In a window of SDL's dummy video driver (no
# window shows). Needs no ROM or archive.
set(DDS520_UI_SOURCES
    ${CMAKE_SOURCE_DIR}/src/Font.cpp
    ${CMAKE_SOURCE_DIR}/src/Graphics.cpp
    ${CMAKE_SOURCE_DIR}/src/Hud.cpp
    ${CMAKE_SOURCE_DIR}/src/Palette.cpp
    ${CMAKE_SOURCE_DIR}/src/TextBox.cpp
    ${CMAKE_SOURCE_DIR}/src/TextLabel.cpp
    ${CMAKE_SOURCE_DIR}/src/Texture.cpp
    ${CMAKE_SOURCE_DIR}/src/UIBox.cpp
    ${CMAKE_SOURCE_DIR}/src/Utils.cpp)
add_executable(hud_colours_test limits/HudColours.cpp ${DDS520_UI_SOURCES})
target_include_directories(hud_colours_test PRIVATE collision)
target_link_libraries(hud_colours_test PRIVATE dds520_core SDL3::SDL3)
add_test(NAME hud_colours COMMAND hud_colours_test)

# The HUD's, the textbox's and the menu's graphics in own colours and in rgb (limits/UiColours.cpp, T9
# and T12), over each release's archive in memory, and what is refused. The archives are the user's
# (ui_colours_test RELEASE=ARCHIVE...): run by the data checks.
add_executable(ui_colours_test
    limits/UiColours.cpp
    ${CMAKE_SOURCE_DIR}/src/FrameParts.cpp
    ${CMAKE_SOURCE_DIR}/src/SessionSprites.cpp
    ${CMAKE_SOURCE_DIR}/src/DefaultAssets.cpp
    ${CMAKE_SOURCE_DIR}/src/DialogueBox.cpp
    ${CMAKE_SOURCE_DIR}/src/InventoryMenu.cpp
    ${CMAKE_SOURCE_DIR}/src/Keyboard.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomLayers.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomView.cpp
    ${CMAKE_SOURCE_DIR}/src/VarWidthFont.cpp
    ${DDS520_UI_SOURCES})
target_include_directories(ui_colours_test PRIVATE collision ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(ui_colours_test PRIVATE ENGINE_ASSETS_DIR="${ENGINE_ASSETS_DIR}")
target_link_libraries(ui_colours_test PRIVATE dds520_core SDL3::SDL3)

# The sprites', the effects' and the rooms' images (limits/SpriteColours.cpp, T3): every vanilla one's
# pixels against each release's golden file (limits/data), then in own colours and in rgb over each
# archive in memory, what is refused, and that a sheet whose pictures are keeps what the game reads of
# it. The archives are the user's (sprite_colours_read_test --golden limits/data RELEASE=ARCHIVE...):
# run by the data checks.
add_executable(sprite_colours_read_test
    limits/SpriteColours.cpp
    ${CMAKE_SOURCE_DIR}/src/FrameParts.cpp
    ${CMAKE_SOURCE_DIR}/src/SessionSprites.cpp
    ${CMAKE_SOURCE_DIR}/src/DefaultAssets.cpp
    ${CMAKE_SOURCE_DIR}/src/DialogueBox.cpp
    ${CMAKE_SOURCE_DIR}/src/InventoryMenu.cpp
    ${CMAKE_SOURCE_DIR}/src/Keyboard.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomLayers.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomView.cpp
    ${CMAKE_SOURCE_DIR}/src/VarWidthFont.cpp
    ${DDS520_UI_SOURCES})
target_include_directories(sprite_colours_read_test PRIVATE collision ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(sprite_colours_read_test PRIVATE dds520_core SDL3::SDL3)
# (As vanilla_frames_test's: without -Wextra)
if(NOT MSVC)
    set_source_files_properties(limits/SpriteColours.cpp TARGET_DIRECTORY sprite_colours_read_test PROPERTIES COMPILE_OPTIONS "-Wall")
    set_source_files_properties(limits/HudColours.cpp TARGET_DIRECTORY hud_colours_test PROPERTIES COMPILE_OPTIONS "-Wall")
    set_source_files_properties(limits/UiColours.cpp TARGET_DIRECTORY ui_colours_test PROPERTIES COMPILE_OPTIONS "-Wall")
endif()
