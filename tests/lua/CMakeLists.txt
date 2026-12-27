# The Lua scripting foundation's tests (docs/lua_api.md). Native: added by tests/CMakeLists.txt
# (DDS520_BUILD_TESTS). Web: the root adds this directory alone under Emscripten when
# DDS520_BUILD_LUA_WASM_TEST is set, for lua_host_test under node, its golden digest included
# (tests/lua/run_wasm_golden.sh).

# The Lua host (src/script: the sandbox's libraries, the budget that charges C work, the memory cap,
# package and require, the archive and storage, json and yaml, the hooks, API 2) on a hand-made
# world, and a golden digest that must be the same natively and on the web. Needs no ROM or archive.
add_executable(lua_host_test LuaHost.cpp)
target_include_directories(lua_host_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../collision)
# dds520_lua too: the test calls Lua's C API itself (errors unwinding C++ frames)
target_link_libraries(lua_host_test PRIVATE dds520_script dds520_lua)
if(NOT MSVC)
    target_compile_options(lua_host_test PRIVATE -Wall -Wextra)
endif()
# (API 10) The enemy AI's Lua kit (src/script/AiApi.cpp) on a world over the game's RAM
# (combat/AiCorpus.h): the canonical bodies' golden digest (each release's own code's, from
# ai_oracle_test), the same on the web; the kit's rules. Needs no ROM or archive.
add_executable(ai_kit_test AiKit.cpp)
target_include_directories(ai_kit_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(ai_kit_test PRIVATE dds520_script landstalker)
if(NOT MSVC)
    target_compile_options(ai_kit_test PRIVATE -Wall -Wextra)
endif()
if(EMSCRIPTEN)
    target_compile_options(ai_kit_test PRIVATE -fexceptions -sNO_DISABLE_EXCEPTION_CATCHING)
    target_link_options(ai_kit_test PRIVATE -fexceptions -sNO_DISABLE_EXCEPTION_CATCHING -sALLOW_MEMORY_GROWTH=1
                        -sMAXIMUM_MEMORY=1GB -sSTACK_SIZE=1MB -sSTACK_OVERFLOW_CHECK=2 -sEXIT_RUNTIME=1)
    target_compile_options(lua_host_test PRIVATE -fexceptions -sNO_DISABLE_EXCEPTION_CATCHING)
    # Its 64 MiB memory cap's checks need the heap to grow past it. The stack is the engine's
    # (CMakeLists.txt: 1 MiB), checked for overflow: the deepest C nesting (the golden digest's
    # pcall in pcall, and Nesting's cases at Lua's C limit) must fit in the stack the engine has.
    target_link_options(lua_host_test PRIVATE -fexceptions -sNO_DISABLE_EXCEPTION_CATCHING -sALLOW_MEMORY_GROWTH=1
                        -sMAXIMUM_MEMORY=1GB -sSTACK_SIZE=1MB -sSTACK_OVERFLOW_CHECK=2 -sEXIT_RUNTIME=1)
    return()
endif()
add_test(NAME lua_host COMMAND lua_host_test)
add_test(NAME ai_kit COMMAND ai_kit_test)
# A script that the budget doesn't stop hangs: a failure, not a wait
set_tests_properties(lua_host PROPERTIES TIMEOUT 300)

# The archive's Lua as the asset loader reads it (lua/lua.yaml and its modules), each refusal with
# its message, and a Lua condition's load check. Needs no ROM or archive.
add_executable(lua_read_test LuaRead.cpp)
target_link_libraries(lua_read_test PRIVATE dds520_assets)
add_test(NAME lua_read COMMAND lua_read_test)

# WaitForCondition's Lua kind in the game's frame (RoomSession) through the tests' binding
# (LuaConditionBinding.h): met and not met, room order, a looping tick's undo, failures, no cap,
# the values' lifetimes; and the reference model's world (reference/ram_world.h) past the room's
# entities, as the engine's. Needs no ROM or archive.
add_executable(lua_conditions_test ../behaviours/LuaConditions.cpp)
target_include_directories(lua_conditions_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../reference)
target_link_libraries(lua_conditions_test PRIVATE dds520_core)
add_test(NAME lua_conditions COMMAND lua_conditions_test)

# (API 10) The enemy AI's files (entities/enemy_ai/) as the asset loader reads them, each refusal
# naming its file, and limits.ai under the player's ceiling. Needs no ROM or archive.
add_executable(ai_read_test AiRead.cpp)
target_include_directories(ai_read_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(ai_read_test PRIVATE dds520_assets landstalker)
add_test(NAME ai_read COMMAND ai_read_test)

# The engine's field table (src/world/WorldFields) against liblandstalker's Conditions: one
# vocabulary for the YAML conditions and the Lua API. Needs no ROM or archive.
add_executable(world_fields_test WorldFields.cpp)
target_link_libraries(world_fields_test PRIVATE dds520_world landstalker)
add_test(NAME world_fields COMMAND world_fields_test)

# (EB fix-up) world::RecordingWorld (the harness's diagnosis around a script call) passes every call
# a world can take on to the world inside it, and records it. Needs no ROM or archive.
add_executable(recording_world_test RecordingWorld.cpp)
target_link_libraries(recording_world_test PRIVATE dds520_world)
add_test(NAME recording_world COMMAND recording_world_test)

foreach(target IN ITEMS lua_read_test lua_conditions_test world_fields_test recording_world_test ai_read_test)
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endforeach()
