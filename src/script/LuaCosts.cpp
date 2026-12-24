// The budget's charges for work the VM does in C beyond an instruction's (docs/lua_api.md, The
// budget), declared in config/dds520_lua_user.h and called from Lua's own files as
// src/script/CMakeLists.txt edits them: a vararg expansion's values, the bytes a comparison of two
// strings reads, a string converted to a number, a table's slots walked by next, the objects walked
// to mark one for finalization, the bytes utf8.codes skips, and a pattern matcher's steps. Built
// into dds520_lua, beside Lua's own files.

#include "lstate.h"

#include <cstring>

thread_local lua_State* dds520_running = nullptr;
thread_local size_t dds520_excess = 0;
void (*dds520_charge_raising)(lua_State* L, size_t cost) = nullptr;
int (*dds520_stopped)(lua_State* L) = nullptr;
size_t dds520_ephemeron_passes = 0;

namespace
{
    // The bytes a and b share from the start, of n
    size_t Shared(const char* a, const char* b, size_t n)
    {
        constexpr size_t BLOCK = 64;
        size_t at = 0;
        while (at + BLOCK <= n && std::memcmp(a + at, b + at, BLOCK) == 0)
        {
            at += BLOCK;
        }
        while (at < n && a[at] == b[at])
        {
            ++at;
        }
        return at;
    }
}

void dds520_charge(lua_State* L, size_t cost)
{
    // Only while a count hook (the budget) is armed. Never raises (Lua's callers may be anywhere,
    // the allocator included): past the remaining count, the hook fires at the next instruction, and
    // what the charge took beyond the count is kept for it (dds520_excess). A null L is the running
    // thread's: lvm.c's string-to-number conversion and rawequal's compare have no state at hand.
    if (!L)
    {
        L = dds520_running;
    }
    if (cost == 0 || !L || !(L->hookmask & LUA_MASKCOUNT))
    {
        return;
    }
    if (cost < static_cast<size_t>(L->hookcount))
    {
        L->hookcount -= static_cast<int>(cost);
        return;
    }
    dds520_excess += cost - static_cast<size_t>(L->hookcount - 1);
    L->hookcount = 1;
}

void dds520_match_step(lua_State* L, size_t steps)
{
    // A raising charge: one pattern match can loop without bound (backtracking, %b on a long
    // string), as can table.insert's loop given a __len that answers differently each time, so it
    // must stop inside the C call, not at the next instruction
    if (!L || !(L->hookmask & LUA_MASKCOUNT))
    {
        return;
    }
    if (steps < static_cast<size_t>(L->hookcount))
    {
        L->hookcount -= static_cast<int>(steps);
        return;
    }
    if (dds520_charge_raising)
    {
        dds520_charge_raising(L, steps);
    }
    else
    {
        dds520_charge(L, steps);
    }
}

const char* dds520_memfind(lua_State* L, const char* s1, size_t l1, const char* s2, size_t l2)
{
    // lstrlib.c's lmemfind, its candidates charged as they are tried (the pattern's bytes each) and
    // the bytes it scanned once it ends
    if (l2 == 0)
    {
        return s1;
    }
    if (l2 > l1)
    {
        return nullptr;
    }
    const char* const start = s1;
    const size_t cost = 1 + l2 / DDS520_STRING_BYTES;
    const char* found = nullptr;
    --l2;
    l1 = l1 - l2;
    const char* init = nullptr;
    while (l1 > 0 && (init = static_cast<const char*>(std::memchr(s1, *s2, l1))) != nullptr)
    {
        dds520_match_step(L, cost);
        ++init;
        if (std::memcmp(init, s2 + 1, l2) == 0)
        {
            found = init - 1;
            break;
        }
        l1 -= static_cast<size_t>(init - s1);
        s1 = init;
    }
    const char* const end = found ? found : s1 + l1;
    dds520_charge(L, static_cast<size_t>(end - start) / DDS520_STRING_BYTES);
    return found;
}

int dds520_compare(lua_State* L, const char* a, size_t la, const char* b, size_t lb)
{
    // Bytewise, as strcmp in the C locale (l_strcmp's strcoll followed the locale), '\0' included
    const size_t n = la < lb ? la : lb;
    const size_t shared = Shared(a, b, n);
    dds520_charge(L, shared / DDS520_STRING_BYTES);
    if (shared < n)
    {
        return static_cast<unsigned char>(a[shared]) < static_cast<unsigned char>(b[shared]) ? -1 : 1;
    }
    return la < lb ? -1 : la > lb ? 1 : 0;
}

int dds520_equal(lua_State* L, const char* a, const char* b, size_t length)
{
    // L is null for rawequal (luaV_rawequalobj): the running thread's is charged then
    const size_t shared = Shared(a, b, length);
    dds520_charge(L, shared / DDS520_STRING_BYTES);
    return shared == length;
}
