cmake_minimum_required(VERSION 3.16)

# dds520_conditions: the evaluator of the archive's WaitForCondition conditions (ConditionData.h,
# docs/assets_format.md) over a world::World, free of SDL, Lua, liblandstalker and the engine's
# state: the engine runs it over EngineWorld, the tests over the game's RAM against the releases'
# own handlers (tests/conditions/EngineOracle.cpp)
add_library(dds520_conditions STATIC ConditionEval.cpp)
target_include_directories(dds520_conditions PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(dds520_conditions PUBLIC dds520_world)
if(NOT MSVC)
    target_compile_options(dds520_conditions PRIVATE -Wall -Wextra)
endif()
