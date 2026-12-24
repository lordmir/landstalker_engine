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

# The reference model's own self-test
add_executable(reference_model_test reference/model_test.cpp)
add_test(NAME reference_model COMMAND reference_model_test)

# Its SetPlayerArrivalZ and InitSpritePositions, as a room loads, against each release's ROM's own,
# found by their code, run on the 68000 interpreter (conditions/m68k/Cpu.h) from random states. The
# ROMs are the user's, given as arguments: not run by ctest.
add_executable(arrival_rom_test reference/ArrivalRom.cpp)
target_include_directories(arrival_rom_test PRIVATE reference conditions)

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

# Step 1's scenarios (scenario/scenarios/*.yaml) on the engine, through RoomSession, and on the
# reference model, their traces compared frame by frame. The archives and the model's snapshots of
# them (scenario/snapshot.py) are the user's, given as arguments (scenario/run_scenarios.sh): not run
# by ctest.
add_executable(scenario_test scenario/scenario_test.cpp)
target_include_directories(scenario_test PRIVATE reference ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(scenario_test PRIVATE dds520_core)

# liblandstalker's read of the physics rules (entities/physics.yaml) from each release's ROM and the
# disassembly, its refusals and its write back (design_v3 §4.6, §9.7), and the engine's read of an
# archive's. The disassembly directory, with the six ROMs, and the archive are the user's, given as
# arguments: not run by ctest.
add_executable(physics_read_test physics/PhysicsRead.cpp)
target_include_directories(physics_read_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(physics_read_test PRIVATE dds520_assets)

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
target_link_libraries(archive_check PRIVATE dds520_assets dds520_state)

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
target_include_directories(effects_tests PRIVATE collision reference)
target_link_libraries(effects_tests PRIVATE dds520_core)
add_test(NAME effects COMMAND effects_tests)

# Room changes through warp pads (RoomSession): which effect each takes, their steps and sounds
add_executable(warp_pads_test WarpPads.cpp)
target_include_directories(warp_pads_test PRIVATE collision)
target_link_libraries(warp_pads_test PRIVATE dds520_core)
add_test(NAME warp_pads COMMAND warp_pads_test)

# Room changes through doorways and pits (RoomSession): the walk through a doorway, which goes on in
# the room arrived in, and the story's variant of the room gone to. Needs no ROM or archive.
add_executable(room_changes_test RoomChanges.cpp)
target_include_directories(room_changes_test PRIVATE collision)
target_link_libraries(room_changes_test PRIVATE dds520_core)
add_test(NAME room_changes COMMAND room_changes_test)

# The room load's passes over the entities' records (SpawnRecord: RoomEntities::Spawn, ApplyFlagTables,
# Place, then the bodies and EntityBehaviours::Reset), through RoomSession and by hand: the end of the
# sprite list, a HideSprite that brings the list back past it, and the records' writes between the
# spawn and the behaviours' reset. Needs no ROM or archive.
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

# The floors whose handler the game runs (ProcessFloorType) and the engine doesn't yet (spikes,
# swamp, lava, ice): RoomSession logs each, once per type; and the Nole staircase and the goddess
# statue, which it runs. Needs no ROM or archive.
add_executable(unrun_floors_test UnrunFloors.cpp)
target_include_directories(unrun_floors_test PRIVATE collision)
target_link_libraries(unrun_floors_test PRIVATE dds520_core)
add_test(NAME unrun_floors COMMAND unrun_floors_test)

# The player's walk cycle (PlayerAnimation) against the game's (PlayerMove, playeranim.asm), walking
# backwards included, and through Player: their CombatFlags turn it backwards until a room's load.
# Needs no ROM or archive.
add_executable(player_animation_test PlayerAnimation.cpp)
target_include_directories(player_animation_test PRIVATE collision)
target_link_libraries(player_animation_test PRIVATE dds520_core)
add_test(NAME player_animation COMMAND player_animation_test)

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
target_include_directories(view_masks_model PUBLIC view_masks)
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

# The order the sprites are drawn in (src/SpriteOrder: the game's SortSpritesByDepth), on hand-made
# boxes and through RoomSession on a hand-made room. Needs no ROM or archive.
add_executable(sprite_order_tests SpriteOrder.cpp)
target_include_directories(sprite_order_tests PRIVATE collision)
target_link_libraries(sprite_order_tests PRIVATE dds520_core)
add_test(NAME sprite_order COMMAND sprite_order_tests)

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
    ${CMAKE_SOURCE_DIR}/src/Bitmap.cpp
    ${CMAKE_SOURCE_DIR}/src/Font.cpp
    ${CMAKE_SOURCE_DIR}/src/Graphics.cpp
    ${CMAKE_SOURCE_DIR}/src/Palette.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomLayers.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomView.cpp
    ${CMAKE_SOURCE_DIR}/src/Texture.cpp
    ${CMAKE_SOURCE_DIR}/src/Tileset.cpp
    ${CMAKE_SOURCE_DIR}/src/Utils.cpp)
target_include_directories(room_view_sprites_test PRIVATE collision)
target_link_libraries(room_view_sprites_test PRIVATE dds520_core SDL3::SDL3)
add_test(NAME room_view_sprites COMMAND room_view_sprites_test)

# RoomView::RefreshMap against SetRoom on hand-made rooms whose blocks change, likewise
add_executable(room_view_refresh_test
    RoomViewRefresh.cpp
    ${CMAKE_SOURCE_DIR}/src/Bitmap.cpp
    ${CMAKE_SOURCE_DIR}/src/Font.cpp
    ${CMAKE_SOURCE_DIR}/src/Graphics.cpp
    ${CMAKE_SOURCE_DIR}/src/Palette.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomLayers.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomView.cpp
    ${CMAKE_SOURCE_DIR}/src/Texture.cpp
    ${CMAKE_SOURCE_DIR}/src/Tileset.cpp
    ${CMAKE_SOURCE_DIR}/src/Utils.cpp)
target_include_directories(room_view_refresh_test PRIVATE collision)
target_link_libraries(room_view_refresh_test PRIVATE dds520_core SDL3::SDL3)
add_test(NAME room_view_refresh COMMAND room_view_refresh_test)

# RoomView's view masks (RoomGraphics::view_masks): their blocks left out of the drawing, each in its
# layers, and nothing else changed, through SetRoom, RefreshMap, the tile animation and the setting
# turned off and on, likewise. Needs no ROM or archive.
add_executable(room_view_mask_test
    RoomViewMask.cpp
    ${CMAKE_SOURCE_DIR}/src/Bitmap.cpp
    ${CMAKE_SOURCE_DIR}/src/Font.cpp
    ${CMAKE_SOURCE_DIR}/src/Graphics.cpp
    ${CMAKE_SOURCE_DIR}/src/Palette.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomLayers.cpp
    ${CMAKE_SOURCE_DIR}/src/RoomView.cpp
    ${CMAKE_SOURCE_DIR}/src/Texture.cpp
    ${CMAKE_SOURCE_DIR}/src/Tileset.cpp
    ${CMAKE_SOURCE_DIR}/src/Utils.cpp)
target_include_directories(room_view_mask_test PRIVATE collision)
target_link_libraries(room_view_mask_test PRIVATE dds520_core SDL3::SDL3)
add_test(NAME room_view_mask COMMAND room_view_mask_test)

# The inventory menu drawn from a ROM or an assets archive, in a window (SDL_VIDEO_DRIVER=dummy
# works). The ROM or archive is the user's, given as the argument: not run by ctest. The engine's own
# assets (the ASCII fonts the ROM's are merged over) are the source tree's, which the engine ships.
add_executable(equipment_test
    Equipment.cpp
    ${CMAKE_SOURCE_DIR}/src/DefaultAssets.cpp
    ${CMAKE_SOURCE_DIR}/src/DialogueBox.cpp
    ${CMAKE_SOURCE_DIR}/src/Font.cpp
    ${CMAKE_SOURCE_DIR}/src/Graphics.cpp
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
foreach(target IN ITEMS m68k_cpu_test condition_oracle_test condition_archive_test engine_oracle_test conditions_engine_test room_action_oracle_test room_action_rooms_test)
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endforeach()

# (Not equipment_test, room_view_sprites_test, room_view_refresh_test or room_view_mask_test: they build the engine's drawing sources, which the
# engine builds without these)
foreach(target IN ITEMS collision_tests reference_model_test arrival_rom_test reference_behaviour_test reference_behaviour_commands_test model_trace scenario_test physics_read_test code_tables_read_test
        archive_check elevator_rooms_test scratch_flag_rooms_test effects_tests warp_pads_test room_changes_test room_load_passes_test room_actions_test room_action_load_test unrun_floors_test player_animation_test room_transitions_test yaml_block_test menu_tests sprite_order_tests sprite_order_rom_test behaviour_program_tests behaviour_read_test
        entity_behaviours_test behaviour_commands_test state_commands_test tile_swaps_test view_mask_files_test view_masks_model view_masks_model_test view_masks_check state_tests state_menu_test state_session_test state_data_test ll_state_read_test)
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endforeach()
