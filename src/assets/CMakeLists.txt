cmake_minimum_required(VERSION 3.16)

# dds520_assets: reading the game's assets, from an assets archive or a ROM (whose archive files it
# makes as they are read), and making an archive from a ROM or the disassembly. Shared by the engine
# and extract_assets; free of SDL. STATIC: BUILD_SHARED_LIBS is on with LANDSTALKER_BUILD_SHARED.
add_library(dds520_assets STATIC
    AssetFiles.cpp
    AssetSource.cpp
    AssetExporter.cpp
    BehaviourScripts.cpp
    ImagePixels.cpp
    IndexedPng.cpp
    RomFiles.cpp
    RomValidation.cpp
    YamlBlock.cpp
    ZipWriter.cpp
    # The data model the loader returns
    ../BehaviourProgram.cpp
    ../combat/CombatRules.cpp
    ../friday/FridayRules.cpp
    ../screens/ScreenRules.cpp
    ../ActionRules.cpp
    ../DebugMenuData.cpp
    ../GameText.cpp
    ../TextEncoding.cpp
    ../TextFont.cpp
    ../TileImages.cpp
    ../TileSwaps.cpp
    ConditionFiles.cpp
    CutsceneFiles.cpp
    DialogueFiles.cpp
    EnemyAiFiles.cpp
    ItemUseFiles.cpp
    RoomActionFiles.cpp
    ScreenFiles.cpp
    ScriptFiles.cpp
    ViewMaskFiles.cpp
)
target_include_directories(dds520_assets PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/..)
# miniz otherwise #defines zlib's names, which would clash with zlib itself
target_compile_definitions(dds520_assets PUBLIC MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
# Both eager archive export and lazy ROM reads use liblandstalker's AssetExport.
target_link_libraries(dds520_assets PUBLIC landstalker yaml-cpp::yaml-cpp PRIVATE miniz)
# The archive's Lua (lua/), checked as the archive opens: the engine gets the host through here
target_link_libraries(dds520_assets PUBLIC dds520_script)
if(EMSCRIPTEN)
    # libpng and zlib come from Emscripten's ports. A bad ROM's exceptions must be catchable here too,
    # whatever the directory's flags.
    target_compile_options(dds520_assets PRIVATE -sUSE_LIBPNG -fexceptions -sNO_DISABLE_EXCEPTION_CATCHING)
elseif(LANDSTALKER_BUILD_SHARED)
    target_link_libraries(dds520_assets PRIVATE png_shared ZLIB::ZLIB)
else()
    target_link_libraries(dds520_assets PRIVATE png_static ZLIB::ZLIB)
endif()
if(MSVC)
    target_compile_definitions(dds520_assets PRIVATE _SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING)
endif()
