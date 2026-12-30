cmake_minimum_required(VERSION 3.16)

# dds520_world: what conditions and scripts read and write of the game (the field table, the World
# interface), free of SDL, Lua, liblandstalker and the engine's state: the engine (EngineWorld), the
# Lua host (src/script) and the tests' reference model (RamWorld) all build on it
add_library(dds520_world STATIC WorldFields.cpp)
target_include_directories(dds520_world PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
if(NOT MSVC)
    target_compile_options(dds520_world PRIVATE -Wall -Wextra)
endif()
