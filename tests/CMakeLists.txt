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

# A step-1 scenario on the reference model, traced frame by frame (scenario/Trace.h) for comparison
# with the engine's trace. Its rooms are snapshots of the user's archive (scenario/snapshot.py),
# written outside the repository and given as an argument: not run by ctest.
add_executable(model_trace scenario/model_trace.cpp)
target_include_directories(model_trace PRIVATE reference)

foreach(target IN ITEMS collision_tests reference_model_test model_trace)
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endforeach()
