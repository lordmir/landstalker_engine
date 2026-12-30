/* The engine's configuration of Lua (LUA_USER_H, src/script/CMakeLists.txt): included by lua.h,
   after luaconf.h, in every Lua and host file. Lua is stock 5.4 for scripts (floats, string
   coercion, the platform's maths library): what is here keeps the engine safe from a runaway mod
   (the budget's charges for work done in C) and keeps runs repeatable where that costs nothing
   (docs/lua_api.md, The budget, Determinism). */
#ifndef DDS520_LUA_USER_H
#define DDS520_LUA_USER_H
#include <stddef.h>
/* A fixed string-hash seed: stock Lua mixes time(NULL) and addresses. pairs() order over string and
   integer keys is then the same run to run on one build (bug reports, the scenarios' engine-model
   comparison). Not a defence against crafted collisions: integer keys collide whatever the seed
   (docs/lua_api.md, What the limits don't cover). */
#define luai_makeseed(L) 0x4c414e44u
/* table.sort's pivot not randomised from clock() and time() (ltablib.c): the same reason */
#define l_randomizePivot() 0u
/* Lua's own limit on nested C calls (pcall in pcall, gsub callbacks, metamethods, resumes, the
   parser): stated so it is visible. The web build's stack (-sSTACK_SIZE, CMakeLists.txt) and MSVC's
   (/STACK) are sized for it with the host's own frames. */
#define LUAI_MAXCCALLS 200

/* The budget's charges for the VM's work in C beyond an instruction's (src/script/LuaCosts.cpp, and
   the edits src/script/CMakeLists.txt makes to lvm.c, lgc.c, lstrlib.c, ltable.c, lutf8lib.c and
   ldo.c):
   one instruction per DDS520_STRING_BYTES of a string compared, converted to a number, indexed by
   or walked, and per DDS520_SLOTS table slots or objects walked. dds520_charge is quiet (it never
   raises: past what is left, the count hook fires at the next instruction, and the excess is kept
   for it); L may be null: the running thread's (dds520_running). dds520_match_step is a raising
   step, for a loop in C that one call or instruction can make as long as it likes (a pattern
   matcher's, table.insert's, remove's, move's, concat's and unpack's, a chain of __call
   metamethods): it raises once the budget is spent. dds520_compare is also the order of strings:
   bytewise, as in the C locale, whatever the locale (l_strcmp used strcoll). */
#define DDS520_STRING_BYTES 16
#define DDS520_SLOTS 16
/* A hop of a chain of __index or __newindex metamethods past the first (luaV_finishget and
   finishset: up to 2000 tables for one instruction, each a metatable lookup) */
#define DDS520_HOP 2
/* The values a __call hop moves up the stack (tryfuncTM: one call through a chain of K callable
   tables moves K^2/2 of them), one instruction per this many */
#define DDS520_STACK_SLOTS 16
/* The passes over the weak-keyed (ephemeron) tables a collection makes before it keeps the rest of
   their entries for this cycle (convergeephemerons): each pass may resolve one link of a chain of
   keys, so a crafted chain would make the collector's atomic step, which the budget can't stop,
   quadratic in its length */
#define DDS520_EPHEMERON_PASSES 16
/* The most passes past the first that one convergence of the ephemeron tables has made (lgc.c's
   edit): the tests read it (set it to 0 first) to see that the passes stop at the bound */
extern size_t dds520_ephemeron_passes;
/* An error raised (luaD_throw, ldo.c's edit): Lua built as C++ unwinds with a C++ exception, some
   microseconds each (more on the web), so a loop of pcall(error) costs this many instructions an
   error rather than a few */
#define DDS520_ERROR_COST 1000
/* GCTM runs a __gc finalizer with debug hooks on (stock Lua turns them off), so the budget's count
   hook bounds a finalizer too (lgc.c's edit) */
#define DDS520_GC_HOOKS 1
struct lua_State;
/* The thread running under the budget (the host's armed scopes and coroutine switches set it), or
   null outside script code */
extern thread_local struct lua_State *dds520_running;
/* What a quiet charge took past the armed count, for the host's hook (per thread of the OS) */
extern thread_local size_t dds520_excess;
/* The host's raising charge (ScriptHost.cpp sets it): past the budget it raises the budget's error */
extern void (*dds520_charge_raising)(struct lua_State *L, size_t cost);
/* Whether the running call has been stopped (its budget, the memory cap: ScriptHost.cpp sets it;
   null: never). Once it has, no __gc finalizer or __close method is called: each would raise at its
   first instruction, an uncharged C++ throw each (lgc.c's and lfunc.c's edits). Finalizers still
   pending wait for a later call (the state's close drops them). */
extern int (*dds520_stopped)(struct lua_State *L);
#define DDS520_STOPPED(L) (dds520_stopped && dds520_stopped(L))
void dds520_charge(struct lua_State *L, size_t cost);
void dds520_match_step(struct lua_State *L, size_t steps);
#define DDS520_MATCH_STEP(L) dds520_match_step((L), 1)
const char *dds520_memfind(struct lua_State *L, const char *s1, size_t l1, const char *s2, size_t l2);
int dds520_compare(struct lua_State *L, const char *a, size_t la, const char *b, size_t lb);
int dds520_equal(struct lua_State *L, const char *a, const char *b, size_t length);
#endif
