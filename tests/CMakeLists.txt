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

# The inventory menu drawn from a ROM or an assets archive, in a window (SDL_VIDEO_DRIVER=dummy
# works). The ROM or archive is the user's, given as the argument: not run by ctest.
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
# liblandstalker), a new game started with them, and every room loaded at it hiding no item. The
# disassembly directory, with the six ROMs, and any archives are the user's, given as arguments: not
# run by ctest.
add_executable(state_data_test state/StateData.cpp)
target_include_directories(state_data_test PRIVATE collision)
target_link_libraries(state_data_test PRIVATE dds520_assets dds520_state)

# liblandstalker's read of the game state's data the game keeps in its code (the state's sizes and
# values, the new game, the room music's flag tests, the spawn code's item limits, the flags' names)
# from each release's ROM and the disassembly, its refusals and its write back into a ROM and a copy
# of the disassembly's code; and the engine's read of archives' state files, and its refusals of
# changed ones. The disassembly directory, with the six ROMs, and the archives are the user's, given
# as arguments: not run by ctest.
add_executable(ll_state_read_test state/ll_state_read.cpp)
target_include_directories(ll_state_read_test PRIVATE collision)
target_link_libraries(ll_state_read_test PRIVATE dds520_assets landstalker yaml-cpp::yaml-cpp)

# (Not equipment_test or room_view_sprites_test: they build the engine's drawing sources, which the
# engine builds without these)
foreach(target IN ITEMS collision_tests reference_model_test reference_behaviour_test reference_behaviour_commands_test model_trace scenario_test physics_read_test code_tables_read_test
        archive_check effects_tests warp_pads_test menu_tests sprite_order_tests behaviour_program_tests behaviour_read_test
        entity_behaviours_test behaviour_commands_test state_tests state_menu_test state_session_test state_data_test ll_state_read_test)
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endforeach()
