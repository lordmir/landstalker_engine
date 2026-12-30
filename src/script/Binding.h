#ifndef _SCRIPT_BINDING_H_
#define _SCRIPT_BINDING_H_

#include "HostImpl.h"

#include <exception>
#include <new>

namespace script
{
    // A binding that can't let a C++ exception reach Lua (Lua, built as C++, would take it for its
    // own error and give a call the status -1): world::Unsupported becomes the host's UNSUPPORTED,
    // std::bad_alloc the memory abort, world::Refused a Lua error of its message alone, any other
    // std::exception a Lua error a script's pcall can catch ("engine error in flag: ..."). Lua's own
    // errors (luaL_error's) pass through.
    template <lua_CFunction F> int Guarded(lua_State* L)
    {
        try
        {
            return F(L);
        }
        catch (const world::Unsupported& unsupported)
        {
            RaiseUnsupported(L, "the game", unsupported.missing);
        }
        catch (const std::bad_alloc&)
        {
            RaiseAbort(L, Abort::MEMORY, MemoryMessage(HostOf(L)));
        }
        catch (const world::Refused& refused)
        {
            luaL_error(L, "%s", refused.what());
        }
        catch (const std::exception& e)
        {
            lua_Debug ar;
            const char* name = "a binding";
            if (lua_getstack(L, 0, &ar) && lua_getinfo(L, "n", &ar) && ar.name)
            {
                name = ar.name;
            }
            luaL_error(L, "engine error in %s: %s", name, e.what());
        }
        return 0;
    }
}

#endif // _SCRIPT_BINDING_H_
