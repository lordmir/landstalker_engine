#!/bin/sh
# run_wasm_golden.sh WORK: lua_host_test built with Emscripten and run under node, so its golden
# digest (LuaHost.cpp's GOLDEN) is checked on the web as it is natively: the same Lua, sandbox and
# host must give the same pairs order, sort, formatting, stack overflow depth and budget stop. Manual
# (the tests target is native-only); headless; writes only under WORK. Needs emsdk's environment
# (source emsdk_env.sh) and node.
set -e
if [ $# -ne 1 ]; then
    echo "usage: $0 WORK" >&2
    exit 2
fi
SOURCE=$(cd "$(dirname "$0")/../.." && pwd)
BUILD=$1/lua_wasm_build
mkdir -p "$BUILD"
emcmake cmake -S "$SOURCE" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DDDS520_BUILD_LUA_WASM_TEST=ON > "$BUILD/configure.log" 2>&1 ||
    { tail -20 "$BUILD/configure.log"; exit 1; }
cmake --build "$BUILD" --target lua_host_test -j16 > "$BUILD/build.log" 2>&1 || { tail -40 "$BUILD/build.log"; exit 1; }
cd "$BUILD/tests/lua"
node lua_host_test.js
