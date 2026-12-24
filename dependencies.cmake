include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

if (${LANDSTALKER_BUILD_SHARED})
    set(LANDSTALKER_BUILD_STATIC OFF CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS ON CACHE BOOL "" FORCE)
    message(STATUS "Configuring dependencies for shared library build")
else()
    set(LANDSTALKER_BUILD_STATIC ON CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    message(STATUS "Configuring dependencies for static library build")
endif()

function(UpdateSubmodules)
    find_package(Git QUIET)
    if(GIT_FOUND)
        message(STATUS "Git found: initializing/updating submodules...")
        execute_process(
            COMMAND ${GIT_EXECUTABLE} submodule update --init --recursive
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            RESULT_VARIABLE _git_submodule_result
            OUTPUT_QUIET ERROR_QUIET
        )
        if(NOT _git_submodule_result EQUAL 0)
            message(WARNING "git submodule update --init --recursive failed with exit code ${_git_submodule_result}")
        endif()
    else()
        message(STATUS "Git not found; skipping automatic git submodule initialization")
    endif()
endfunction()

function(InstallZlib)
    message("Fetching ZLIB sources...")
    FetchContent_Declare(
        zlib
        GIT_REPOSITORY https://github.com/madler/zlib.git
        GIT_TAG "da607da739fa6047df13e66a2af6b8bec7c2a498" # "v1.3.2"
        GIT_SHALLOW TRUE
        EXCLUDE_FROM_ALL
    )
    set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(ZLIB_BUILD_SHARED ${LANDSTALKER_BUILD_SHARED} CACHE BOOL "" FORCE)
    set(ZLIB_BUILD_STATIC ${LANDSTALKER_BUILD_STATIC} CACHE BOOL "" FORCE)
    set(ZLIB_BUILD_MINIZIP OFF CACHE BOOL "" FORCE)
    set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(ZLIB_ OFF CACHE BOOL "" FORCE)
    message("Configuring ZLIB...")
    FetchContent_MakeAvailable(zlib)
    if(${LANDSTALKER_BUILD_STATIC})
        add_library(ZLIB::ZLIB ALIAS zlibstatic)
    endif()
    set(ZLIB_ROOT "${zlib_SOURCE_DIR}" CACHE INTERNAL "Root for the zlib library, used by libpng")
    set(ZLIB_LIBRARY ZLIB::ZLIB PARENT_SCOPE)
    set(ZLIB_LIBRARIES ZLIB::ZLIB PARENT_SCOPE)
    set(ZLIB_INCLUDE_DIR ${zlib_SOURCE_DIR} ${zlib_BINARY_DIR} PARENT_SCOPE)
    set(ZLIB_INCLUDE_DIRS ${zlib_SOURCE_DIR} ${zlib_BINARY_DIR} PARENT_SCOPE)
endfunction()

function(InstallLibpng)
    message("Fetching LIBPNG sources...")
    FetchContent_Declare(
        png
        GIT_REPOSITORY https://github.com/pnggroup/libpng.git
        GIT_TAG "2b978915d82377df13fcbb1fb56660195ded868a" # "v1.6.50"
        GIT_SHALLOW TRUE
        EXCLUDE_FROM_ALL
    )
    set(PNG_SHARED ${LANDSTALKER_BUILD_SHARED} CACHE BOOL "" FORCE)
    set(PNG_STATIC ${LANDSTALKER_BUILD_STATIC} CACHE BOOL "" FORCE)
    set(PNG_TOOLS OFF CACHE BOOL "" FORCE)
    set(PNG_BUILD_ZLIB OFF CACHE BOOL "" FORCE)
    set(PNG_TESTS OFF CACHE BOOL "" FORCE)
    set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
    message("Configuring LIBPNG...")
    FetchContent_MakeAvailable(png)
endfunction()

function(InstallYamlcpp)
    message("Fetching YAML-CPP sources...")
    FetchContent_Declare(
        yaml-cpp
        GIT_REPOSITORY https://github.com/jbeder/yaml-cpp.git
        GIT_TAG "56e3bb550c91fd7005566f19c079cb7a503223cf" # "yaml-cpp-0.9.0"
        GIT_SHALLOW TRUE
        EXCLUDE_FROM_ALL
    )
    set(YAML_CPP_BUILD_CONTRIB ON CACHE BOOL "" FORCE)
    set(YAML_CPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(YAML_BUILD_SHARED_LIBS ${LANDSTALKER_BUILD_SHARED} CACHE BOOL "" FORCE)
    set(YAML_CPP_INSTALL OFF CACHE BOOL "" FORCE)
    set(YAML_CPP_FORMAT_SOURCE OFF CACHE BOOL "" FORCE)
    set(YAML_CPP_DISABLE_UNINSTALL ON CACHE BOOL "" FORCE)
    set(YAML_USE_SYSTEM_GTEST OFF CACHE BOOL "" FORCE)
    set(YAML_ENABLE_PIC ${LANDSTALKER_BUILD_SHARED} CACHE BOOL "" FORCE)
    message("Configuring YAML-CPP...")
    FetchContent_MakeAvailable(yaml-cpp)
endfunction()

function(InstallPugixml)
    message("Fetching Pugixml sources...")
    FetchContent_Declare(
        pugixml
        GIT_REPOSITORY https://github.com/zeux/pugixml
        GIT_TAG "ee86beb30e4973f5feffe3ce63bfa4fbadf72f38" # "v1.15"
        GIT_SHALLOW TRUE
        EXCLUDE_FROM_ALL
    )
    message("Configuring Pugixml...")
    FetchContent_MakeAvailable(pugixml)
endfunction()

function(InstallSdl3)
    message("Fetching SDL3 sources...")
    FetchContent_Declare(
        sdl3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG b31c4b70b3031dc4eb873612d65595a31b439a30 # "preview-3.3.2"
        EXCLUDE_FROM_ALL
    )
    message("Configuring SDL3...")
    FetchContent_MakeAvailable(sdl3)
endfunction()

function(InstallBoost)
    message("Fetching Boost sources...")
    FetchContent_Declare(
        boost
        GIT_REPOSITORY https://github.com/boostorg/boost.git
        GIT_TAG "ef7fea34711a189472893b88205b1dd3c275677b" # "boost-1.89.0"
        GIT_SHALLOW TRUE
        EXCLUDE_FROM_ALL
    )
    message("Configuring Boost...")
    FetchContent_MakeAvailable(boost)
endfunction()

function(InstallMiniz)
    message("Fetching miniz sources...")
    FetchContent_Declare(
        miniz
        GIT_REPOSITORY https://github.com/richgel999/miniz.git
        GIT_TAG "77d0dce8627735138c51770d1799a1ef48f2117d" # "3.1.2"
        GIT_SHALLOW TRUE
        EXCLUDE_FROM_ALL
    )
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(BUILD_FUZZERS OFF CACHE BOOL "" FORCE)
    set(INSTALL_PROJECT OFF CACHE BOOL "" FORCE)
    message("Configuring miniz...")
    FetchContent_MakeAvailable(miniz)
endfunction()

function(InstallLua)
    message("Fetching Lua sources...")
    FetchContent_Declare(
        lua
        GIT_REPOSITORY https://github.com/lua/lua.git
        GIT_TAG "312b9efaa1061c2c4cad08554dbc1351c3270eef" # "v5.4.9"
        GIT_SHALLOW TRUE
        EXCLUDE_FROM_ALL
    )
    # No CMakeLists of its own: this only populates lua_SOURCE_DIR (a flat layout); src/script
    # builds the library from it (dds520_lua)
    FetchContent_MakeAvailable(lua)
endfunction()

function(InstallDependencies)
    # Emscripten has it's own version of libpng
    if(NOT(EMSCRIPTEN))
        InstallZlib()
        InstallLibpng()
    endif()
    # ZIP files: assets archives, which extract_assets writes and the engine reads
    InstallMiniz()
    InstallPugixml()
    InstallYamlcpp()
    # The scripting language of the archive's lua/ (src/script, docs/lua_api.md)
    InstallLua()
    #InstallBoost()
    InstallSdl3()
endfunction()
