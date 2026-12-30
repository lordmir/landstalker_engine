cmake_minimum_required(VERSION 3.16)

# dds520_state: the player's progress (GameState: flags, inventory, equipment, gold, health) and the
# game's routines that change it (GameRules), free of SDL and of the asset loader: StateRules.h, the
# plain data the assets give it, is all the loader needs. Linked by dds520_core and its tests.
add_library(dds520_state STATIC
    FlagSet.cpp
    GameRules.cpp
    GameState.cpp
    Inventory.cpp
    StateDebug.cpp
    StateDump.cpp
)
# "state/GameState.h" from src/, and the room's and equipment's plain data headers (RoomGraphics.h,
# EquipmentRules.h) there
target_include_directories(dds520_state PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
if(NOT MSVC)
    target_compile_options(dds520_state PRIVATE -Wall -Wextra)
endif()
