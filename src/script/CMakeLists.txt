cmake_minimum_required(VERSION 3.16)

FetchContent_GetProperties(lua)
if(NOT lua_SOURCE_DIR)
    message(FATAL_ERROR "Lua's sources weren't fetched (dependencies.cmake's InstallLua)")
endif()
# Lua 5.4.9's VM and the libraries the sandbox opens (docs/lua_api.md, The language), nine of its
# files edited below. Not built: linit (the host opens each library), loadlib (package is the
# host's: archive searchers only, no C loaders or paths), liolib (no files), lua.c, onelua.c,
# ltests.c. loslib and ldblib are built, but the host installs only parts of os and debug.
set(LUA_NAMES lapi lcode lctype ldebug ldump llex lmem lobject lopcodes lparser lstate lstring
    ltm lundump lzio lbaselib lmathlib lcorolib loslib ldblib)
set(LUA_EDITED lvm lgc lstrlib ltable lutf8lib ldo ltablib lfunc lauxlib)
list(TRANSFORM LUA_NAMES PREPEND "${lua_SOURCE_DIR}/" OUTPUT_VARIABLE LUA_SOURCES)
list(TRANSFORM LUA_SOURCES APPEND ".c")

# The budget's charges for work some of Lua's code does in C beyond an instruction's (LuaCosts.cpp,
# config/dds520_lua_user.h), so a runaway script stops at its budget wherever it loops:
# - lvm.c: '...' in full copies every value; comparing two strings reads their bytes (here bytewise,
#   not through the locale's strcoll); indexing a table by a long string compares it with the keys
#   it meets (charged its length: what the lookup reads depends on the table's layout, the charge
#   mustn't); converting a string to a number reads it (arithmetic, for limits, checkinteger); a
#   chain of __index or __newindex tables (up to 2000 for one instruction) costs each hop past the
#   first;
# - ltable.c: next (and pairs) walk the empty slots after a key; a key compared with a long-string
#   key of the same length, but another string, reads their bytes (rawget, rawset, next, the C
#   API's lookups: lvm.c's charge covers only t[k]);
# - lgc.c: marking an object for finalization (setmetatable with __gc) walks the list of objects
#   before it; a __gc finalizer runs with hooks on, so the count hook bounds it too; once the
#   running call has been stopped no finalizer is called (each would raise at once: an uncharged
#   throw), those pending wait for a later call, and the state's close drops them; and the
#   collector's passes over weak-keyed tables are bounded (DDS520_EPHEMERON_PASSES: past them the
#   rest of their entries are kept this cycle), so a crafted chain of keys can't make its atomic
#   step quadratic;
# - lfunc.c: once the running call has been stopped no __close method is called (likewise);
# - ltablib.c: table.insert, remove, move, concat and unpack charge each element as they go, raising
#   (the wrappers' estimates could be fooled by a __len that answers differently each time);
# - lstrlib.c: a pattern matcher's steps (each match, each repetition, %b's scan, each class
#   scanned) and a plain find's candidates raise once the budget is spent; tonumber-style
#   conversions of strings in arithmetic are charged their length;
# - lutf8lib.c: utf8.codes's step, and the continuation bytes it skips;
# - ldo.c: each error raised (a C++ throw, as Lua is built as C++: microseconds of unwinding, so a
#   loop of pcall(error) would otherwise run for seconds on a few instructions); each __call hop the
#   values it moves up the stack, raising (a chain of callable tables has no hop limit).
# And one edit that isn't a charge:
# - lauxlib.c: the metatable of its buffer boxes (string.rep's, table.concat's, gsub's... buffers
#   past LUAL_BUFFERSIZE) has __metatable = false, so getmetatable never hands out its __gc, which
#   frees whatever pointer it is given (debug.getlocal hides the dead stack slots where a finished
#   C function's box stays, Sandbox.cpp's CheckLevel: this is the second line of defence).
# Each piece must be found exactly once, as written: a Lua release that changes one stops the
# configure. The edited copies are compiled in place of the originals.
function(lua_patch file_var old new)
    string(FIND "${${file_var}}" "${old}" at)
    string(FIND "${${file_var}}" "${old}" last REVERSE)
    if(at EQUAL -1 OR NOT at EQUAL last)
        message(FATAL_ERROR "Lua's ${file_var} in ${lua_SOURCE_DIR} doesn't have, exactly once, the text the budget's edit replaces:\n${old}")
    endif()
    string(REPLACE "${old}" "${new}" patched "${${file_var}}")
    set(${file_var} "${patched}" PARENT_SCOPE)
endfunction()
foreach(name IN LISTS LUA_EDITED)
    file(READ "${lua_SOURCE_DIR}/${name}.c" ${name})
endforeach()

lua_patch(lvm [[    return l_strcmp(tsvalue(l), tsvalue(r)) < 0;]]
    [[    return dds520_compare(L, getstr(tsvalue(l)), tsslen(tsvalue(l)), getstr(tsvalue(r)), tsslen(tsvalue(r))) < 0;]])
lua_patch(lvm [[    return l_strcmp(tsvalue(l), tsvalue(r)) <= 0;]]
    [[    return dds520_compare(L, getstr(tsvalue(l)), tsslen(tsvalue(l)), getstr(tsvalue(r)), tsslen(tsvalue(r))) <= 0;]])
lua_patch(lvm [[    case LUA_VLNGSTR: return luaS_eqlngstr(tsvalue(t1), tsvalue(t2));]]
    [[    case LUA_VLNGSTR: return tsvalue(t1) == tsvalue(t2) || (tsvalue(t1)->u.lnglen == tsvalue(t2)->u.lnglen &&
        dds520_equal(L, getstr(tsvalue(t1)), getstr(tsvalue(t2)), tsvalue(t1)->u.lnglen));]])
lua_patch(lvm [[        Protect(luaT_getvarargs(L, ci, ra, n));]]
    [[        dds520_charge(L, n < 0 ? cast_sizet(ci->u.l.nextraargs) : 0);  /* '...' in full */
        Protect(luaT_getvarargs(L, ci, ra, n));]])
lua_patch(lvm [[        TValue *rc = vRC(i);
        lua_Unsigned n;]]
    [[        TValue *rc = vRC(i);
        lua_Unsigned n;
        dds520_charge(L, ttislngstring(rc) ? tsvalue(rc)->u.lnglen / DDS520_STRING_BYTES : 0);]])
lua_patch(lvm [[        TValue *rc = RKC(i);  /* value */
        lua_Unsigned n;]]
    [[        TValue *rc = RKC(i);  /* value */
        lua_Unsigned n;
        dds520_charge(L, ttislngstring(rb) ? tsvalue(rb)->u.lnglen / DDS520_STRING_BYTES : 0);]])
lua_patch(lvm [[    TString *st = tsvalue(obj);
    return (luaO_str2num(getstr(st), result) == tsslen(st) + 1);]]
    [[    TString *st = tsvalue(obj);
    dds520_charge(NULL, tsslen(st) / DDS520_STRING_BYTES);  /* the running thread's */
    return (luaO_str2num(getstr(st), result) == tsslen(st) + 1);]])

lua_patch(lvm [[  for (loop = 0; loop < MAXTAGLOOP; loop++) {
    if (slot == NULL) {  /* 't' is not a table? */]]
    [[  for (loop = 0; loop < MAXTAGLOOP; loop++) {
    dds520_charge(L, loop > 0 ? DDS520_HOP : 0);  /* the chain's hops */
    if (slot == NULL) {  /* 't' is not a table? */]])
lua_patch(lvm [[  for (loop = 0; loop < MAXTAGLOOP; loop++) {
    const TValue *tm;  /* '__newindex' metamethod */]]
    [[  for (loop = 0; loop < MAXTAGLOOP; loop++) {
    const TValue *tm;  /* '__newindex' metamethod */
    dds520_charge(L, loop > 0 ? DDS520_HOP : 0);  /* the chain's hops */]])

lua_patch(ltable [[  unsigned int i = findindex(L, t, s2v(key), asize);  /* find original key */]]
    [[  unsigned int i = findindex(L, t, s2v(key), asize);  /* find original key */
  const unsigned int dds520_from = i;  /* the slots walked are charged */]])
lua_patch(ltable [[      setivalue(s2v(key), i + 1);]]
    [[      dds520_charge(L, (i - dds520_from) / DDS520_SLOTS);
      setivalue(s2v(key), i + 1);]])
lua_patch(ltable [[      Node *n = gnode(t, i);
      getnodekey(L, s2v(key), n);]]
    [[      Node *n = gnode(t, i);
      dds520_charge(L, (i + asize - dds520_from) / DDS520_SLOTS);
      getnodekey(L, s2v(key), n);]])
lua_patch(ltable [[      return luaS_eqlngstr(tsvalue(k1), keystrval(n2));]]
    [[      return tsvalue(k1) == keystrval(n2) || (tsvalue(k1)->u.lnglen == keystrval(n2)->u.lnglen &&
        dds520_equal(NULL, getstr(tsvalue(k1)), getstr(keystrval(n2)), tsvalue(k1)->u.lnglen));  /* the running thread's */]])
lua_patch(ltable [[  return 0;  /* no more elements */]]
    [[  dds520_charge(L, (i + asize - dds520_from) / DDS520_SLOTS);
  return 0;  /* no more elements */]])

lua_patch(lgc [[    L->allowhook = 0;  /* stop debug hooks during GC metamethod */]]
    [[    L->allowhook = DDS520_GC_HOOKS;  /* the budget's count hook bounds a finalizer */]])
lua_patch(lgc [[    for (p = &g->allgc; *p != o; p = &(*p)->next) { /* empty */ }]]
    [[    size_t dds520_walked = 0;
    for (p = &g->allgc; *p != o; p = &(*p)->next) { dds520_walked++; }
    dds520_charge(L, dds520_walked / DDS520_SLOTS);]])
lua_patch(lgc [[  if (!notm(tm)) {  /* is there a finalizer? */]]
    [[  if (!notm(tm) && !DDS520_STOPPED(L)) {  /* is there a finalizer? (dropped once stopped: closing) */]])
lua_patch(lgc [[  for (i = 0; i < n && g->tobefnz; i++)]]
    [[  for (i = 0; i < n && g->tobefnz && !DDS520_STOPPED(L); i++)]])
lua_patch(lgc [[  while (g->tobefnz)
    GCTM(L);]]
    [[  while (g->tobefnz && (!DDS520_STOPPED(L) || (g->gcstp & GCSTPCLS)))
    GCTM(L);]])
lua_patch(lgc [[      if (g->tobefnz && !g->gcemergency && luaD_checkminstack(L)) {]]
    [[      if (g->tobefnz && !g->gcemergency && luaD_checkminstack(L) && !DDS520_STOPPED(L)) {]])
lua_patch(lgc [[static void convergeephemerons (global_State *g) {
  int changed;
  int dir = 0;]]
    [[static void convergeephemerons (global_State *g) {
  int changed;
  int dir = 0;
  int dds520_passes = 0;]])
lua_patch(lgc [[  } while (changed);  /* repeat until no more changes */]]
    [[  } while (changed && ++dds520_passes < DDS520_EPHEMERON_PASSES);
  if (dds520_passes > dds520_ephemeron_passes)  /* the most, for the tests */
    dds520_ephemeron_passes = dds520_passes;
  if (changed) {  /* slow to converge: what is left kept whole (keys and values) this cycle */
    GCObject *w;
    while ((w = g->ephemeron) != NULL) {
      Table *h = gco2t(w);
      g->ephemeron = h->gclist;
      nw2black(h);
      traversestrongtable(g, h);
      propagateall(g);
    }
  }]])

lua_patch(lfunc [[  callclosemethod(L, uv, errobj, yy);
}]]
    [[  if (!DDS520_STOPPED(L))  /* once stopped, it would raise at once */
    callclosemethod(L, uv, errobj, yy);
}]])

lua_patch(ltablib [[      for (i = e; i > pos; i--) {  /* move up elements */]]
    [[      for (i = e; i > pos; i--) {  /* move up elements */
        DDS520_MATCH_STEP(L);]])
lua_patch(ltablib [[  for ( ; pos < size; pos++) {]]
    [[  for ( ; pos < size; pos++) {
    DDS520_MATCH_STEP(L);]])
lua_patch(ltablib [[      for (i = 0; i < n; i++) {
        lua_geti(L, 1, f + i);]]
    [[      for (i = 0; i < n; i++) {
        DDS520_MATCH_STEP(L);
        lua_geti(L, 1, f + i);]])
lua_patch(ltablib [[      for (i = n - 1; i >= 0; i--) {
        lua_geti(L, 1, f + i);]]
    [[      for (i = n - 1; i >= 0; i--) {
        DDS520_MATCH_STEP(L);
        lua_geti(L, 1, f + i);]])
lua_patch(ltablib [[  luaL_addvalue(b);
}]]
    [[  dds520_match_step(L, 1 + lua_rawlen(L, -1) / DDS520_STRING_BYTES);  /* an element, its bytes */
  luaL_addvalue(b);
}]])
lua_patch(ltablib [[    luaL_addlstring(&b, sep, lsep);]]
    [[    dds520_charge(L, lsep / DDS520_STRING_BYTES);
    luaL_addlstring(&b, sep, lsep);]])
lua_patch(ltablib [[  for (; i < e; i++) {  /* push arg[i..e - 1] (to avoid overflows) */]]
    [[  for (; i < e; i++) {  /* push arg[i..e - 1] (to avoid overflows) */
    DDS520_MATCH_STEP(L);]])

lua_patch(lstrlib [[    const char *s = lua_tolstring(L, arg, &len);
    return (s != NULL && lua_stringtonumber(L, s) == len + 1);]]
    [[    const char *s = lua_tolstring(L, arg, &len);
    dds520_charge(L, len / DDS520_STRING_BYTES);
    return (s != NULL && lua_stringtonumber(L, s) == len + 1);]])
lua_patch(lstrlib [[  init: /* using goto to optimize tail recursion */]]
    [[  init: /* using goto to optimize tail recursion */
  DDS520_MATCH_STEP(ms->L);]])
lua_patch(lstrlib [[  while (singlematch(ms, s + i, p, ep))
    i++;]]
    [[  while (singlematch(ms, s + i, p, ep)) {
    DDS520_MATCH_STEP(ms->L);
    i++;
  }]])
lua_patch(lstrlib [[    while (++s < ms->src_end) {]]
    [[    while (++s < ms->src_end) {
      DDS520_MATCH_STEP(ms->L);]])
lua_patch(lstrlib [[      case '[': return matchbracketclass(c, p, ep-1);]]
    [[      case '[':
        dds520_match_step(ms->L, 1 + (size_t)(ep - p) / DDS520_STRING_BYTES);
        return matchbracketclass(c, p, ep-1);]])
lua_patch(lstrlib [[    case '[': {
      if (*p == '^') p++;]]
    [[    case '[': {
      const char *dds520_class = p;
      if (*p == '^') p++;]])
lua_patch(lstrlib [[      } while (*p != ']');
      return p+1;]]
    [[      } while (*p != ']');
      dds520_match_step(ms->L, 1 + (size_t)(p - dds520_class) / DDS520_STRING_BYTES);
      return p+1;]])
lua_patch(lstrlib [[    const char *s2 = lmemfind(s + init, ls - init, p, lp);]]
    [[    const char *s2 = dds520_memfind(L, s + init, ls - init, p, lp);]])

lua_patch(ldo [[    L->errorJmp->status = errcode;  /* set status */]]
    [[    dds520_charge(L, DDS520_ERROR_COST);  /* the throw's unwinding */
    L->errorJmp->status = errcode;  /* set status */]])
lua_patch(ldo [[  for (p = L->top.p; p > func; p--)  /* open space for metamethod */]]
    [[  dds520_match_step(L, 1 + cast_sizet(L->top.p - func) / DDS520_STACK_SLOTS);  /* the values moved */
  for (p = L->top.p; p > func; p--)  /* open space for metamethod */]])

lua_patch(lauxlib [[    luaL_setfuncs(L, boxmt, 0);  /* initialize it */]]
    [[    luaL_setfuncs(L, boxmt, 0);  /* initialize it */
    lua_pushboolean(L, 0);  /* getmetatable(box) is false: its __gc frees any pointer it is given */
    lua_setfield(L, -2, "__metatable");]])

lua_patch(lutf8lib [[    while (iscontp(s + n)) n++;  /* go to next character */]]
    [[    lua_Unsigned dds520_from = n;
    while (iscontp(s + n)) n++;  /* go to next character */
    dds520_charge(L, 1 + (size_t)(n - dds520_from) / DDS520_STRING_BYTES);]])

foreach(name IN LISTS LUA_EDITED)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/lua_patched/${name}.c.new" "${${name}}")
    configure_file("${CMAKE_CURRENT_BINARY_DIR}/lua_patched/${name}.c.new" "${CMAKE_CURRENT_BINARY_DIR}/lua_patched/${name}.c" COPYONLY)
    list(APPEND LUA_SOURCES "${CMAKE_CURRENT_BINARY_DIR}/lua_patched/${name}.c")
endforeach()
list(APPEND LUA_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/LuaCosts.cpp")
# As C++: a Lua error raised in a binding then unwinds its C++ frames (as C, longjmp skips their
# destructors, and on the web gave wrong results). Directory-scoped, so the target is made here.
set_source_files_properties(${LUA_SOURCES} PROPERTIES LANGUAGE CXX)
add_library(dds520_lua STATIC ${LUA_SOURCES})
target_include_directories(dds520_lua SYSTEM PUBLIC "${lua_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/config")
# The engine's configuration of Lua, which lua.h includes in every Lua and host file
target_compile_definitions(dds520_lua PUBLIC LUA_USER_H="dds520_lua_user.h")
if(EMSCRIPTEN)
    # Without these the first Lua error aborts the web build
    target_compile_options(dds520_lua PRIVATE -fexceptions -sNO_DISABLE_EXCEPTION_CATCHING)
endif()
if(NOT MSVC)
    target_compile_options(dds520_lua PRIVATE -w) # Not our code
endif()
if(UNIX)
    # loslib.c's os.tmpname (never installed) would warn at link time about tmpnam: mkstemp it is
    target_compile_definitions(dds520_lua PRIVATE LUA_USE_POSIX)
endif()

# dds520_script: the Lua host (the archive's lua/ in a sandboxed VM, API 2 over world::World, the
# archive's files read-only and a per-mod storage area), free of SDL, the asset loader and the
# engine's state (docs/lua_api.md)
add_library(dds520_script STATIC
    ArchiveApi.cpp
    Coroutines.cpp
    DataFormats.cpp
    LuaApi.cpp
    AiApi.cpp
    BodyApi.cpp
    Package.cpp
    Sandbox.cpp
    ScriptHost.cpp
    ScriptLibrary.cpp
    Storage.cpp
    Suggest.cpp
)
target_include_directories(dds520_script PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(dds520_script PUBLIC dds520_world PRIVATE dds520_lua yaml-cpp::yaml-cpp)
if(NOT MSVC)
    target_compile_options(dds520_script PRIVATE -Wall -Wextra)
endif()
if(EMSCRIPTEN)
    target_compile_options(dds520_script PRIVATE -fexceptions -sNO_DISABLE_EXCEPTION_CATCHING)
endif()

# Lua's MIT notice goes with every distribution, browsers' too (the root's licenses/ pattern). The
# release has no LICENSE file: the notice is the comment that ends lua.h.
file(READ "${lua_SOURCE_DIR}/lua.h" LUA_H)
string(REGEX MATCH "Copyright \\(C\\) 1994-[0-9]+ Lua\\.org, PUC-Rio\\..*SOFTWARE\\." LUA_NOTICE "${LUA_H}")
if(NOT LUA_NOTICE)
    message(FATAL_ERROR "Lua's licence notice wasn't found at the end of ${lua_SOURCE_DIR}/lua.h")
endif()
string(REGEX REPLACE "\n\\* ?" "\n" LUA_NOTICE "${LUA_NOTICE}") # the comment's leading "* "
file(WRITE "${CMAKE_BINARY_DIR}/licenses/lua.txt" "${LUA_NOTICE}\n")
install(FILES "${CMAKE_BINARY_DIR}/licenses/lua.txt" DESTINATION bin/licenses)
