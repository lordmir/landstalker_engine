cmake_minimum_required(VERSION 3.28)
project(dds520)
set(CMAKE_CXX_STANDARD 20)

# The sources are UTF-8 (the fonts' kana and symbols, liblandstalker's charsets): MSVC would
# otherwise read them in the system code page, refusing char32_t literals such as U'゛' (C2015)
# and silently garbling string literals. Set before any target or subdirectory so all inherit it.
if(MSVC)
    add_compile_options(/utf-8)
endif()

option(LANDSTALKER_BUILD_SHARED "Build liblandstalker as a shared library" OFF)
option(INSTALL_DEPS "Automatically download and build dependencies" ON)

include(dependencies.cmake)

UpdateSubmodules()

# Download dependencies if this is a standalone build
if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    InstallDependencies()
endif()

add_executable(${CMAKE_PROJECT_NAME} WIN32)

if(${LANDSTALKER_BUILD_SHARED})
    if(EMSCRIPTEN)
        message(FATAL_ERROR "LANDSTALKER_BUILD_SHARED can not be used when building for Emscripten")
    endif()

    set(${CMAKE_PROJECT_NAME}_RUNTIME_DEPENDENCIES png_shared yaml-cpp zlib pugixml-shared)
    target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE ZLIB::ZLIB png_shared yaml-cpp::yaml-cpp pugixml::shared)
else()
    if(EMSCRIPTEN)
        add_compile_options(-sUSE_LIBPNG -sNO_DISABLE_EXCEPTION_CATCHING)
        add_definitions("-sUSE_LIBPNG -fexceptions -sNO_DISABLE_EXCEPTION_CATCHING")
        set(CMAKE_EXE_LINKER_FLAGS "-sASSERTIONS -sUSE_LIBPNG -sNO_DISABLE_EXCEPTION_CATCHING")
        target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE yaml-cpp::yaml-cpp pugixml::static)
    else()
        target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE ZLIB::ZLIB png_static yaml-cpp::yaml-cpp pugixml::static)
    endif()
endif()

if (MSVC)
    target_compile_options(${CMAKE_PROJECT_NAME} PRIVATE -D_SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING)
endif()

set_target_properties(${CMAKE_PROJECT_NAME} PROPERTIES LINKER_LANGUAGE CXX)

add_subdirectory(modules/liblandstalker EXCLUDE_FROM_ALL)

if(EMSCRIPTEN)
    set(CMAKE_EXECUTABLE_SUFFIX ".html")
    # ROM file picker, with the chosen ROM cached in IndexedDB (src/web/rom_picker.js)
    set(ROM_PICKER_JS "${CMAKE_SOURCE_DIR}/src/web/rom_picker.js")
    # The page: the game filling the window, and touch controls for phones and tablets
    set(WEB_SHELL "${CMAKE_SOURCE_DIR}/src/web/shell.html")
    # The heap grows as needed: a ROM's room data alone is about 20 MiB
    target_link_options(${CMAKE_PROJECT_NAME} PRIVATE -lidbfs.js -sFORCE_FILESYSTEM=1 -sALLOW_MEMORY_GROWTH=1 "SHELL:--pre-js \"${ROM_PICKER_JS}\""
        "SHELL:--shell-file \"${WEB_SHELL}\"")
    set_property(TARGET ${CMAKE_PROJECT_NAME} APPEND PROPERTY LINK_DEPENDS "${ROM_PICKER_JS}" "${WEB_SHELL}")
    # The stack: Emscripten's default (64 KiB) overflows into the heap at Lua's own limit of nested C
    # calls (LUAI_MAXCCALLS 200: gsub callbacks in gsub callbacks, measured), with the host's frames
    # on top. 1 MiB holds them (docs/lua_api.md, Limits).
    target_link_options(${CMAKE_PROJECT_NAME} PRIVATE -sSTACK_SIZE=1MB)
endif()
if(MSVC)
    # The main thread's stack, for the same nesting natively: Windows gives 1 MiB, the others 8
    target_link_options(${CMAKE_PROJECT_NAME} PRIVATE /STACK:8388608)
endif()
add_compile_definitions(PROJECT_NAME="${CMAKE_PROJECT_NAME}")

# The engine's own assets (assets/): the ASCII fonts, the defaults for any text a ROM's fonts don't
# cover. Embedded in the web build at /assets; copied next to the executable otherwise.
set(ENGINE_ASSETS_DIR "${CMAKE_SOURCE_DIR}/assets")
file(GLOB_RECURSE ENGINE_ASSET_FILES CONFIGURE_DEPENDS "${ENGINE_ASSETS_DIR}/*")
if(EMSCRIPTEN)
    target_link_options(${CMAKE_PROJECT_NAME} PRIVATE "SHELL:--embed-file \"${ENGINE_ASSETS_DIR}@/assets\"")
    set_property(TARGET ${CMAKE_PROJECT_NAME} APPEND PROPERTY LINK_DEPENDS ${ENGINE_ASSET_FILES})
else()
    # Copied after linking, replacing the old copy so removed files go too. Editing an asset relinks
    # (LINK_DEPENDS, honoured by the Makefile and Ninja generators), so the copy is never stale.
    set_property(TARGET ${CMAKE_PROJECT_NAME} APPEND PROPERTY LINK_DEPENDS ${ENGINE_ASSET_FILES})
    add_custom_command(
        TARGET ${CMAKE_PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E remove_directory $<TARGET_FILE_DIR:${CMAKE_PROJECT_NAME}>/assets
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${ENGINE_ASSETS_DIR}" $<TARGET_FILE_DIR:${CMAKE_PROJECT_NAME}>/assets)
endif()

# All game assets are extracted at runtime from a Landstalker ROM. Without one bundled at ROM_PATH,
# the user is asked to pick their own, which is then cached (see RomProvider). For development, a
# ROM can be bundled: LANDSTALKER_ROM if set, otherwise the US ROM from a landstalker_disasm
# checkout alongside this one, if present. It is never copied into the source tree or installed.
set(LANDSTALKER_ROM "" CACHE FILEPATH "Path to a Landstalker ROM to bundle with the build (optional)")
option(LANDSTALKER_BUNDLE_ROM "Bundle a ROM with the build, if one is found" ON)
set(BUNDLED_ROM "${LANDSTALKER_ROM}")
if(NOT LANDSTALKER_BUNDLE_ROM)
    set(BUNDLED_ROM "")
elseif(NOT BUNDLED_ROM)
    cmake_path(SET _sibling_rom NORMALIZE "${CMAKE_SOURCE_DIR}/../landstalker_disasm/landstalker_us.bin")
    if(EXISTS "${_sibling_rom}")
        set(BUNDLED_ROM "${_sibling_rom}")
    endif()
endif()
if(EMSCRIPTEN)
    set(ROM_PATH "/rom/landstalker.bin")
else()
    set(ROM_PATH "./rom/landstalker.bin")
endif()
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE ROM_PATH="${ROM_PATH}")

if(BUNDLED_ROM)
    if(NOT EXISTS "${BUNDLED_ROM}")
        message(FATAL_ERROR "LANDSTALKER_ROM is set to \"${BUNDLED_ROM}\", but that file does not exist")
    endif()
    message(STATUS "Bundling ROM: ${BUNDLED_ROM}")
    if(EMSCRIPTEN)
        target_link_options(${CMAKE_PROJECT_NAME} PRIVATE "SHELL:--embed-file \"${BUNDLED_ROM}@${ROM_PATH}\"")
        set_property(TARGET ${CMAKE_PROJECT_NAME} APPEND PROPERTY LINK_DEPENDS "${BUNDLED_ROM}")
    else()
        add_custom_command(
            TARGET ${CMAKE_PROJECT_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${BUNDLED_ROM}"
            $<TARGET_FILE_DIR:${CMAKE_PROJECT_NAME}>/${ROM_PATH})
    endif()
else()
    message(STATUS "No ROM bundled: the user will be asked for one")
endif()

# Cube Audio Driver: the modules/cube_audio_driver submodule, at the revision the repo pins, or a
# checkout of your own (to work on the driver and the engine together) with CUBE_AUDIO_SOURCE_DIR.
set(CUBE_AUDIO_SOURCE_DIR "" CACHE PATH "Path to a cube_audio_driver checkout to build instead of the submodule")
function(AddCubeAudio)
    set(CUBE_AUDIO_BUILD_SHARED OFF)
    set(CUBE_AUDIO_BUILD_PLAYER OFF)
    set(CUBE_AUDIO_BUILD_TESTING OFF)
    if(CUBE_AUDIO_SOURCE_DIR)
        message(STATUS "Cube Audio Driver from ${CUBE_AUDIO_SOURCE_DIR}")
        add_subdirectory("${CUBE_AUDIO_SOURCE_DIR}" cube_audio_driver EXCLUDE_FROM_ALL)
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/modules/cube_audio_driver/CMakeLists.txt")
        add_subdirectory(modules/cube_audio_driver EXCLUDE_FROM_ALL)
    else()
        message(FATAL_ERROR "modules/cube_audio_driver is empty: run 'git submodule update --init --recursive' "
            "(or clone with --recursive), or set CUBE_AUDIO_SOURCE_DIR to a cube_audio_driver checkout")
    endif()
endfunction()
AddCubeAudio()
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE cube_audio_driver)

# On the web, the sound plays in an AudioWorklet, on the browser's audio thread (src/Audio.cpp): the
# Cube driver linked again as a module of its own (cube_worklet.js and .wasm), embedded in dds520
# with the page's side of it, so the published files stay dds520.html, .js and .wasm. It shares the
# main build's Cube and yaml-cpp libraries, so it has the same (JavaScript) exceptions.
if(EMSCRIPTEN)
    set(WEB_DIR "${CMAKE_SOURCE_DIR}/src/web")
    add_executable(cube_worklet "${WEB_DIR}/cube_worklet_api.cpp")
    target_link_libraries(cube_worklet PRIVATE cube_audio_driver yaml-cpp::yaml-cpp)
    set_target_properties(cube_worklet PROPERTIES SUFFIX ".js")
    # An AudioWorkletGlobalScope has no fetch or DOM: the page hands the module its wasm
    # (wasmBinary). These come after CMAKE_EXE_LINKER_FLAGS, so they win over its -sASSERTIONS.
    # With ENVIRONMENT=worklet alone, Emscripten assumes the newest browsers and uses resizable
    # ArrayBuffers (Chrome 144, Firefox 145, Safari 26.2): GROWABLE_ARRAYBUFFERS=0 keeps it to plain
    # memory views, so older browsers run it too.
    target_link_options(cube_worklet PRIVATE
        -sASSERTIONS=0 -sENVIRONMENT=worklet -sGROWABLE_ARRAYBUFFERS=0 -sMODULARIZE=1 -sEXPORT_NAME=createCubeModule
        -sFILESYSTEM=0 -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=8MB -sSTACK_SIZE=256KB
        "-sEXPORTED_FUNCTIONS=_malloc,_free,_Cube_Create,_Cube_Destroy,_Cube_LoadInstruments,_Cube_LoadSamples,_Cube_LoadTrack,_Cube_Command,_cube_render_planar"
        -sEXPORTED_RUNTIME_METHODS=HEAPU8,HEAPF32
        -sINCOMING_MODULE_JS_API=wasmBinary,print,printErr
        "SHELL:--extern-post-js \"${WEB_DIR}/cube_processor.js\"")
    set_property(TARGET cube_worklet APPEND PROPERTY LINK_DEPENDS "${WEB_DIR}/cube_processor.js")

    add_dependencies(${CMAKE_PROJECT_NAME} cube_worklet)
    set(CUBE_WORKLET_DIR "$<TARGET_FILE_DIR:cube_worklet>")
    target_link_options(${CMAKE_PROJECT_NAME} PRIVATE
        "SHELL:--pre-js \"${WEB_DIR}/cube_audio.js\""
        "SHELL:--embed-file \"${CUBE_WORKLET_DIR}/cube_worklet.js@/cube/cube_worklet.js\""
        "SHELL:--embed-file \"${CUBE_WORKLET_DIR}/cube_worklet.wasm@/cube/cube_worklet.wasm\"")
    # Relink dds520 whenever the worklet changes (add_dependencies only orders the builds). Only the
    # .js is a declared output, but emcc writes the .js and .wasm together on every link.
    set_property(TARGET ${CMAKE_PROJECT_NAME} APPEND PROPERTY LINK_DEPENDS "${WEB_DIR}/cube_audio.js"
        "$<TARGET_FILE:cube_worklet>")
endif()

# Keep the emulator notices with native installs and browser distributions.
get_target_property(CUBE_SOURCE cube_audio_driver SOURCE_DIR)
foreach(core IN ITEMS ymfm emu76489)
    configure_file("${CUBE_SOURCE}/third_party/${core}/LICENSE" "licenses/${core}.txt" COPYONLY)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/licenses/${core}.txt" DESTINATION bin/licenses)
endforeach()

add_subdirectory("src")

# Command-line tool to convert a ROM or the disassembly into an assets archive (not for the web)
if(NOT EMSCRIPTEN)
    add_subdirectory(tools/extract_assets)
endif()

# The engine's tests (tests/; not for the web): cmake -DDDS520_BUILD_TESTS=ON, then ctest
option(DDS520_BUILD_TESTS "Build the engine's tests" OFF)
if(DDS520_BUILD_TESTS AND NOT EMSCRIPTEN)
    enable_testing()
    add_subdirectory(tests)
endif()
# The Lua host's test alone on the web, for its determinism golden under node
# (tests/lua/run_wasm_golden.sh)
option(DDS520_BUILD_LUA_WASM_TEST "Build lua_host_test with Emscripten" OFF)
if(DDS520_BUILD_LUA_WASM_TEST AND EMSCRIPTEN)
    add_subdirectory(tests/lua)
endif()

if (WIN32)
    add_custom_command (
        TARGET "${CMAKE_PROJECT_NAME}" POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy -t "$<TARGET_FILE_DIR:${CMAKE_PROJECT_NAME}>"
                "$<TARGET_RUNTIME_DLLS:${CMAKE_PROJECT_NAME}>" USES_TERMINAL COMMAND_EXPAND_LISTS
    )
endif ()

target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE SDL3::SDL3 yaml-cpp::yaml-cpp landstalker)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE miniz)
# miniz otherwise #defines zlib's names, which would clash with zlib itself
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE MINIZ_NO_ZLIB_COMPATIBLE_NAMES)

install(
    TARGETS ${CMAKE_PROJECT_NAME}
    EXPORT ${CMAKE_PROJECT_NAME}Targets
    CONFIGURATIONS Release Debug
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib
    RUNTIME DESTINATION bin
)

install(DIRECTORY "${ENGINE_ASSETS_DIR}/" DESTINATION bin/assets)

install(FILES $<TARGET_RUNTIME_DLLS:${CMAKE_PROJECT_NAME}> TYPE BIN)
