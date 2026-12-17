cmake_minimum_required(VERSION 3.16)

# extract_assets: converts a Landstalker ROM, or the disassembly, into an assets archive. The
# conversion itself is the engine's asset library's (src/assets/AssetExporter).
add_executable(extract_assets
    main.cpp
)
target_link_libraries(extract_assets PRIVATE dds520_assets)
if(NOT LANDSTALKER_BUILD_SHARED)
    target_link_libraries(extract_assets PRIVATE pugixml::static)
endif()
if (MSVC)
    target_compile_options(extract_assets PRIVATE -D_SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING)
endif()
install(TARGETS extract_assets RUNTIME DESTINATION bin)
