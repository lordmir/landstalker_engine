cmake_minimum_required(VERSION 3.16)

# extract_assets: converts a Landstalker ROM, or the disassembly, into an assets archive
add_executable(extract_assets
    main.cpp
    AssetExporter.cpp
    IndexedPng.cpp
    ZipWriter.cpp
    # Shared with the engine
    ${CMAKE_SOURCE_DIR}/src/RomValidation.cpp
)
target_include_directories(extract_assets PRIVATE ${CMAKE_SOURCE_DIR}/src)
# miniz otherwise #defines zlib's names, which would clash with zlib itself
target_compile_definitions(extract_assets PRIVATE MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
if(LANDSTALKER_BUILD_SHARED)
    target_link_libraries(extract_assets PRIVATE landstalker yaml-cpp::yaml-cpp png_shared ZLIB::ZLIB miniz)
else()
    target_link_libraries(extract_assets PRIVATE landstalker yaml-cpp::yaml-cpp png_static ZLIB::ZLIB pugixml::static miniz)
endif()
if (MSVC)
    target_compile_options(extract_assets PRIVATE -D_SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING)
endif()
install(TARGETS extract_assets RUNTIME DESTINATION bin)
