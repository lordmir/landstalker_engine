// The sandbox's libraries (docs/lua_api.md, The language): standard Lua 5.4 (base, string, table,
// math with the platform's maths library, utf8, the clock and date parts of os, the debug functions
// that can't reach the host), without what reaches the user's files or the process (io, loadfile,
// dofile, os.execute, os.exit, os.getenv, os.remove, os.rename, os.tmpname, binary chunks, the
// debug hooks and registry). The library functions that loop in C are charged to the budget (the
// wrappers below and Lua's edited files); pcall, xpcall and load can't swallow an abort; print, log
// and warn write to the engine's log within limits.log.

#include "Binding.h"

#include "lualib.h"
// A thread's frames (CallInfo), walked to charge the debug functions' walks of a deep stack
#include "lstate.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <string>

namespace script
{
    namespace
    {
        // An integer argument as the stock function reads it (luaL_checkinteger: an integral float
        // or a numeric string too), or otherwise if it isn't one (the stock function then raises)
        lua_Integer IntegerArg(lua_State* L, int arg, lua_Integer otherwise)
        {
            int is_integer = 0;
            const lua_Integer value = lua_tointegerx(L, arg, &is_integer);
            return is_integer ? value : otherwise;
        }

        // The elements from first to last (0 if none), without overflow
        uint64_t Span(lua_Integer first, lua_Integer last)
        {
            return last >= first ? static_cast<uint64_t>(static_cast<lua_Unsigned>(last) - static_cast<lua_Unsigned>(first)) + 1
                                 : 0;
        }

        // A string argument's bytes (0 for anything else)
        std::size_t Bytes(lua_State* L, int arg)
        {
            std::size_t length = 0;
            if (lua_type(L, arg) == LUA_TSTRING)
            {
                lua_tolstring(L, arg, &length);
            }
            return length;
        }

        // string.rep(s, n, sep): a copy each (the result's bytes are the allocator's)
        uint64_t RepCost(lua_State* L)
        {
            return Span(1, IntegerArg(L, 2, 0));
        }

        // string.reverse, lower, upper, utf8.len, utf8.offset, tonumber: the string's bytes
        uint64_t FirstBytesCost(lua_State* L)
        {
            return Bytes(L, 1) / STRING_BYTES;
        }

        // string.char, utf8.char, table.pack, math.min, max: their arguments
        uint64_t ArgumentsCost(lua_State* L)
        {
            return static_cast<uint64_t>(lua_gettop(L));
        }

        // string.find, match, gmatch, gsub: the pattern, which each call scans for specials (the
        // matcher's own steps are charged as it goes: Lua's edited lstrlib.c)
        uint64_t PatternCost(lua_State* L)
        {
            return Bytes(L, 2) / STRING_BYTES + 1;
        }

        // The decimal digits of a number's integer part (1 for one under 1, 0 for inf and nan):
        // from its binary exponent, exactly the same on every platform
        uint64_t IntegerDigits(double x)
        {
            if (!std::isfinite(x))
            {
                return 0;
            }
            const double magnitude = std::fabs(x);
            if (magnitude < 1)
            {
                return 1;
            }
            int exponent = 0;
            std::frexp(magnitude, &exponent);
            return static_cast<uint64_t>(exponent) * 30103 / 100000 + 1;
        }

        // string.format's conversions of numbers to decimal (%f, %e, %g, upper case too): the
        // digits each writes beyond FORMAT_FREE_DIGITS (a %f writes its integer part's and its
        // precision's), FORMAT_DIGIT_COST each. The format is read as lstrlib.c reads it: '%',
        // flags, width, '.' and precision, the conversion; an argument each but "%%".
        uint64_t FormatDigitsCost(lua_State* L)
        {
            std::size_t length = 0;
            const char* format = lua_type(L, 1) == LUA_TSTRING ? lua_tolstring(L, 1, &length) : "";
            const auto digit = [](char c) { return c >= '0' && c <= '9'; };
            uint64_t cost = 0;
            int arg = 1;
            for (std::size_t at = 0; at < length; ++at)
            {
                if (format[at] != '%' || ++at >= length)
                {
                    continue;
                }
                if (format[at] == '%')
                {
                    continue;
                }
                if (++arg > lua_gettop(L))
                {
                    break; // the stock function raises
                }
                while (at < length && (format[at] == '-' || format[at] == '+' || format[at] == ' ' || format[at] == '#' ||
                                       format[at] == '0'))
                {
                    ++at;
                }
                while (at < length && digit(format[at]))
                {
                    ++at;
                }
                uint64_t precision = 6;
                if (at < length && format[at] == '.')
                {
                    precision = 0;
                    while (++at < length && digit(format[at]))
                    {
                        precision = std::min<uint64_t>(precision * 10 + static_cast<uint64_t>(format[at] - '0'), 1000);
                    }
                }
                if (at >= length)
                {
                    break;
                }
                const char conversion = format[at];
                const bool fixed = conversion == 'f' || conversion == 'F';
                if (!fixed && conversion != 'e' && conversion != 'E' && conversion != 'g' && conversion != 'G')
                {
                    continue;
                }
                int is_number = 0;
                const double value = lua_tonumberx(L, arg, &is_number);
                if (!is_number)
                {
                    continue;
                }
                const uint64_t digits = precision + (fixed ? IntegerDigits(value) : 1);
                if (digits > FORMAT_FREE_DIGITS)
                {
                    cost += (digits - FORMAT_FREE_DIGITS) * FORMAT_DIGIT_COST;
                }
            }
            return cost;
        }

        // string.format: the format's bytes, an argument each, the strings it may copy, and the
        // digits it writes (FormatDigitsCost)
        uint64_t FormatCost(lua_State* L)
        {
            uint64_t cost = Bytes(L, 1) / STRING_BYTES + static_cast<uint64_t>(lua_gettop(L));
            for (int arg = 2; arg <= lua_gettop(L); ++arg)
            {
                cost += Bytes(L, arg) / STRING_BYTES;
            }
            return cost + FormatDigitsCost(L);
        }

        // string.pack, unpack, packsize: the format's bytes, an argument each, and the data unpacked
        uint64_t PackCost(lua_State* L)
        {
            return Bytes(L, 1) / STRING_BYTES + static_cast<uint64_t>(lua_gettop(L)) + Bytes(L, 2) / STRING_BYTES;
        }

        // os.date(format): the format's bytes, and each conversion (a strftime call each)
        uint64_t DateCost(lua_State* L)
        {
            std::size_t length = 0;
            const char* format = lua_type(L, 1) == LUA_TSTRING ? lua_tolstring(L, 1, &length) : "";
            const uint64_t conversions = static_cast<uint64_t>(std::count(format, format + length, '%'));
            return length / STRING_BYTES + 1 + conversions * DATE_CONVERSION;
        }

        using Cost = uint64_t (*)(lua_State*);

        template <Cost cost> int ChargedBefore(lua_State* L)
        {
            Charge(L, cost(L));
            return lua_tocfunction(L, lua_upvalueindex(1))(L);
        }

        // Charged before, and then by the values it returns (string.unpack: a format of 100000
        // 'b's pushes 100000 values)
        template <Cost cost> int ChargedBeforeAndResults(lua_State* L)
        {
            Charge(L, cost(L));
            const int results = lua_tocfunction(L, lua_upvalueindex(1))(L);
            Charge(L, static_cast<uint64_t>(results));
            return results;
        }

        // Charged by the values it returns (bounded by the stack's size: done, then paid for):
        // string.byte, utf8.codepoint, select
        int ChargedResults(lua_State* L)
        {
            const int results = lua_tocfunction(L, lua_upvalueindex(1))(L);
            Charge(L, static_cast<uint64_t>(results));
            return results;
        }

        // table.sort's comparison (upvalue: the script's function, or nil for <): an instruction
        // each, and the function's own. The stock sort calls it as it would the script's function,
        // so the order and the errors are its.
        int SortCompare(lua_State* L)
        {
            Charge(L, 1);
            if (lua_isnil(L, lua_upvalueindex(1)))
            {
                lua_pushboolean(L, lua_compare(L, 1, 2, LUA_OPLT));
                return 1;
            }
            lua_settop(L, 2);
            lua_pushvalue(L, lua_upvalueindex(1));
            lua_insert(L, 1);
            lua_call(L, 2, 1);
            return 1;
        }

        int Sort(lua_State* L)
        {
            if (lua_type(L, 1) == LUA_TTABLE && (lua_isnoneornil(L, 2) || lua_type(L, 2) == LUA_TFUNCTION))
            {
                lua_settop(L, 2);
                lua_pushcclosure(L, SortCompare, 1);
            }
            return lua_tocfunction(L, lua_upvalueindex(1))(L);
        }

        // Replaces table[name] (a stock C function) with charged, which calls it (its upvalue)
        void Wrap(lua_State* L, int table, const char* name, lua_CFunction charged)
        {
            table = lua_absindex(L, table);
            lua_getfield(L, table, name);
            lua_pushcclosure(L, charged, 1);
            lua_setfield(L, table, name);
        }

        void Remove(lua_State* L, int table, std::initializer_list<const char*> names)
        {
            table = lua_absindex(L, table);
            for (const char* name : names)
            {
                lua_pushnil(L);
                lua_setfield(L, table, name);
            }
        }

        // pcall and xpcall (lua_pcallk: a yield through them works, as in stock Lua). They catch a
        // script's errors, but not an abort (the budget, the memory cap, UNSUPPORTED): those end the
        // whole call. A memory error is one: each failed allocation runs a full collection, so
        // catching them would let a loop of them run without bound.
        int FinishPCall(lua_State* L, int status, lua_KContext extra)
        {
            if (status == LUA_ERRMEM)
            {
                RaiseAbort(L, Abort::MEMORY, MemoryMessage(HostOf(L)));
            }
            RaiseIfAborted(L);
            if (status != LUA_OK && status != LUA_YIELD)
            {
                lua_pushboolean(L, 0);
                lua_pushvalue(L, -2);
                return 2;
            }
            return lua_gettop(L) - static_cast<int>(extra);
        }

        int PCall(lua_State* L)
        {
            luaL_checkany(L, 1);
            lua_pushboolean(L, 1);
            lua_insert(L, 1);
            const int status = lua_pcallk(L, lua_gettop(L) - 2, LUA_MULTRET, 0, 0, FinishPCall);
            return FinishPCall(L, status, 0);
        }

        int XPCall(lua_State* L)
        {
            const int n = lua_gettop(L);
            luaL_checktype(L, 2, LUA_TFUNCTION);
            lua_pushboolean(L, 1);
            lua_pushvalue(L, 1);
            lua_rotate(L, 3, 2);
            const int status = lua_pcallk(L, n - 2, LUA_MULTRET, 2, 2, FinishPCall);
            return FinishPCall(L, status, 2);
        }

        constexpr const char* BINARY_REFUSED = "binary chunks aren't available to scripts";

        // A reader function's piece, charged its bytes as it comes
        int ChargedReader(lua_State* L)
        {
            lua_pushvalue(L, lua_upvalueindex(1));
            lua_call(L, 0, 1);
            Charge(L, ParseCost(Bytes(L, -1)));
            return 1;
        }

        // load(chunk [, name [, mode [, env]]]): stock, but text only (lundump doesn't check
        // bytecode: a crafted binary chunk could corrupt memory and run code on the user's machine),
        // and charged by the text's size; env defaults to the session's globals
        int Load(lua_State* L)
        {
            if (!lua_isnoneornil(L, 3) && !std::strchr(luaL_checkstring(L, 3), 't'))
            {
                luaL_pushfail(L);
                lua_pushstring(L, BINARY_REFUSED);
                return 2;
            }
            if (lua_gettop(L) < 3)
            {
                lua_settop(L, 3);
            }
            lua_pushliteral(L, "t");
            lua_replace(L, 3);
            if (lua_type(L, 1) == LUA_TSTRING)
            {
                std::size_t length = 0;
                const char* text = lua_tolstring(L, 1, &length);
                if (length > 0 && text[0] == LUA_SIGNATURE[0])
                {
                    luaL_pushfail(L);
                    lua_pushstring(L, BINARY_REFUSED);
                    return 2;
                }
                Charge(L, ParseCost(length));
            }
            else if (lua_type(L, 1) == LUA_TFUNCTION)
            {
                lua_pushvalue(L, 1);
                lua_pushcclosure(L, ChargedReader, 1);
                lua_replace(L, 1);
            }
            const int arguments = lua_gettop(L);
            lua_pushvalue(L, lua_upvalueindex(1));
            lua_insert(L, 1);
            lua_call(L, arguments, LUA_MULTRET);
            // A reader that raised an abort, or the parser out of memory: lua_load made it a message
            // (nil, msg), which mustn't end there. Lua's memory message is one interned string, so a
            // script's own error with its text halts the call as well.
            RaiseIfAborted(L);
            if (lua_isnil(L, 1) && lua_type(L, 2) == LUA_TSTRING && std::strcmp(lua_tostring(L, 2), "not enough memory") == 0)
            {
                RaiseAbort(L, Abort::MEMORY, MemoryMessage(HostOf(L)));
            }
            if (lua_isnil(L, 1) && lua_type(L, 2) == LUA_TSTRING && std::strstr(lua_tostring(L, 2), "binary chunk"))
            {
                lua_pushstring(L, BINARY_REFUSED);
                lua_replace(L, 2);
            }
            return lua_gettop(L);
        }

        // The arguments through tostring (luaL_tolstring: __tostring and __name, Lua code under the
        // budget), joined by separator after prefix, cut to limits.log.bytes, and given to the log
        // (shown: else dropped), the host's copies (the message, and the log's own of it) counted
        // against limits.memory until the log has it
        void LogJoined(lua_State* L, std::string_view prefix, const char* separator, bool shown)
        {
            ScriptHost::Impl& host = HostOf(L);
            const int count = lua_gettop(L);
            Charge(L, static_cast<uint64_t>(count));
            luaL_checkstack(L, count, "too many values to log");
            const std::size_t gap = std::strlen(separator);
            uint64_t total = 0;
            for (int i = 1; i <= count; ++i)
            {
                std::size_t length = 0;
                luaL_tolstring(L, i, &length);
                Charge(L, length / STRING_BYTES);
                total += (i > 1 ? gap : 0) + length;
            }
            const Limit bytes = host.library->limits.log_bytes;
            const std::size_t limit = bytes && *bytes < total ? static_cast<std::size_t>(*bytes) : static_cast<std::size_t>(total);
            const std::size_t size = prefix.size() + limit + 64;
            HostBytes reserved(L, size > SIZE_MAX / 2 ? SIZE_MAX : 2 * size);
            std::string message;
            message.reserve(size);
            message.append(prefix);
            for (int i = 1; i <= count && message.size() - prefix.size() < limit; ++i)
            {
                std::size_t length = 0;
                const char* text = lua_tolstring(L, count + i, &length);
                const std::size_t room = limit - (message.size() - prefix.size());
                if (i > 1)
                {
                    message.append(separator, std::min(gap, room));
                }
                message.append(text, std::min(length, limit - (message.size() - prefix.size())));
            }
            if (total > limit)
            {
                message += "... (" + std::to_string(total - limit) + " more bytes)";
            }
            lua_settop(L, count);
            if (shown)
            {
                host.ScriptMessage(message);
            }
        }

        // log(...): its arguments joined by spaces, to the engine's log
        int LogFunction(lua_State* L)
        {
            LogJoined(L, "Lua: ", " ", true);
            return 0;
        }

        // print(...): as stock, tab-joined, to the engine's log
        int Print(lua_State* L)
        {
            LogJoined(L, "Lua: ", "\t", true);
            return 0;
        }

        // warn(msg, ...): to the log as "Lua warning: ...", unless turned off ("@off"; "@on" again)
        int Warn(lua_State* L)
        {
            const int count = lua_gettop(L);
            luaL_checkstring(L, 1);
            for (int i = 2; i <= count; ++i)
            {
                luaL_checkstring(L, i);
            }
            ScriptHost::Impl& host = HostOf(L);
            std::size_t length = 0;
            const char* first = lua_tolstring(L, 1, &length);
            if (count == 1 && length > 0 && first[0] == '@')
            {
                if (std::strcmp(first, "@on") == 0)
                {
                    host.warnings_on = true;
                }
                else if (std::strcmp(first, "@off") == 0)
                {
                    host.warnings_on = false;
                }
                return 0;
            }
            LogJoined(L, "Lua warning: ", "", host.warnings_on);
            return 0;
        }

        // The collector's parameter at arg kept within [low, high] (0, "unchanged", kept as it is
        // when keep_zero); none given: low when the stock function's default would be 0
        void ClampArg(lua_State* L, int arg, lua_Integer low, lua_Integer high, bool keep_zero)
        {
            if (lua_isnoneornil(L, arg))
            {
                if (!keep_zero)
                {
                    lua_pushinteger(L, low);
                    lua_replace(L, arg);
                }
                return;
            }
            int is_integer = 0;
            const lua_Integer value = lua_tointegerx(L, arg, &is_integer);
            if (!is_integer || (keep_zero && value == 0))
            {
                return; // the stock function's error, or "unchanged"
            }
            lua_pushinteger(L, std::clamp(value, low, high));
            lua_replace(L, arg);
        }

        // collectgarbage(opt, ...): stock, every option, charged: a full collection (collect, and the
        // mode switches, which collect) and a step (which may finish a cycle) the heap / 64; the
        // rest 1. The parameters are kept within bounds in which the collector's work stays in
        // proportion to what the scripts allocate (a pause under 100 with a huge step size made
        // every allocation a full collection, in every later call; a pause of 100 starts each cycle
        // as the last ends, which made a plain allocation loop 35 times slower on a big heap):
        // incremental pause 150-1000, step multiplier up to 1000, step size up to 16 (64 KiB);
        // generational minor multiplier 10-100, major 50-1000. A script's stop holds across its calls (the host restarts the
        // collector only for them).
        int CollectGarbage(lua_State* L)
        {
            ScriptHost::Impl& host = HostOf(L);
            const std::string option = luaL_optstring(L, 1, "collect");
            uint64_t cost = 1;
            if (option == "collect" || option == "step" || option == "generational" || option == "incremental")
            {
                cost += host.used / 64;
            }
            if (option == "incremental")
            {
                lua_settop(L, std::max(lua_gettop(L), 4));
                ClampArg(L, 2, 150, 1000, true);
                ClampArg(L, 3, 1, 1000, true);
                ClampArg(L, 4, 1, 16, true);
            }
            else if (option == "generational")
            {
                lua_settop(L, std::max(lua_gettop(L), 3));
                ClampArg(L, 2, 10, 100, true);
                ClampArg(L, 3, 50, 1000, true);
            }
            else if (option == "setpause")
            {
                lua_settop(L, std::max(lua_gettop(L), 2));
                ClampArg(L, 2, 150, 1000, false);
            }
            else if (option == "setstepmul")
            {
                lua_settop(L, std::max(lua_gettop(L), 2));
                ClampArg(L, 2, 1, 1000, false);
            }
            Charge(L, cost);
            const int results = lua_tocfunction(L, lua_upvalueindex(1))(L);
            if (option == "stop")
            {
                host.script_stopped = true;
            }
            else if (option == "restart")
            {
                host.script_stopped = false;
            }
            return results;
        }

        // os.setlocale: a query only (os.setlocale() or os.setlocale(nil, category)): the locale is
        // the whole process's, and the engine's own number reading depends on it
        int SetLocale(lua_State* L)
        {
            if (!lua_isnoneornil(L, 1))
            {
                return luaL_error(L, "os.setlocale can only read the locale: it is the whole engine's");
            }
            return lua_tocfunction(L, lua_upvalueindex(1))(L);
        }

        // The debug functions that can't reach the host (docs/lua_api.md, debug)
        bool IsUserdata(lua_State* L, int index)
        {
            return lua_type(L, index) == LUA_TUSERDATA || lua_type(L, index) == LUA_TLIGHTUSERDATA;
        }

        // The frames lua_getstack walks to reach level of thread (at most its depth), charged one
        // instruction per FRAMES_WALKED (the walk is O(level): a script 150000 calls deep would
        // otherwise walk it for one instruction)
        void ChargeWalk(lua_State* L, lua_State* thread, lua_Integer level)
        {
            uint64_t walked = 0;
            for (const CallInfo* ci = thread->ci; ci != &thread->base_ci && static_cast<lua_Integer>(walked) < level; ci = ci->previous)
            {
                ++walked;
            }
            Charge(L, walked / FRAMES_WALKED);
        }

        // An integer argument as the stock debug function will read it ((int)luaL_checkinteger),
        // put back as that int: what the wrapper checks is what the stock function then uses (a
        // numeric string, "2", was once a way past the check)
        int IntArg(lua_State* L, int arg)
        {
            const int value = static_cast<int>(luaL_checkinteger(L, arg));
            lua_pushinteger(L, value);
            lua_replace(L, arg);
            return value;
        }

        // Whether a local's name is one of Lua's own slots (in parentheses: "(for state)",
        // "(temporary)", "(C temporary)"), which only the VM reads and writes. "(vararg)" (a
        // vararg, n < 0) is the function's own argument, not one of them.
        bool IsLuasOwnSlot(const char* name)
        {
            return name[0] == '(' && std::strcmp(name, "(vararg)") != 0;
        }

        // getlocal and setlocal ([thread,] level, n [, value]): refused on a C function's frame (its
        // stack slots are the host's C function's, or a library function's, whose pointers into
        // them it still uses). On a Lua frame, a slot Lua names in parentheses (IsLuasOwnSlot) is
        // the VM's: setlocal refuses it ("(for state)": a numeric for's counter, read as an integer
        // whatever is put there; "(temporary)": a table being built), and getlocal gives its name
        // with nil for its value. A "(temporary)" slot past a frame's live values still holds what
        // earlier calls left there: a finished C function's values (lauxlib's buffer box, whose
        // __gc frees whatever pointer it is given; the host's light userdata, metatables and handle
        // cache). getlocal(f, n) (a function's parameters, no frame) and n < 0 (varargs) are stock.
        template <bool setting> int CheckLevel(lua_State* L)
        {
            int arg = 1;
            lua_State* thread = L;
            if (lua_isthread(L, 1))
            {
                thread = lua_tothread(L, 1);
                arg = 2;
            }
            if (!setting && lua_isfunction(L, arg))
            {
                return lua_tocfunction(L, lua_upvalueindex(1))(L);
            }
            const int level = IntArg(L, arg);
            const int n = IntArg(L, arg + 1);
            ChargeWalk(L, thread, level);
            lua_Debug ar;
            // A level counts from the function that called debug's (1), as stock
            if (lua_getstack(thread, level, &ar))
            {
                if (lua_getinfo(thread, "S", &ar) && std::strcmp(ar.what, "C") == 0)
                {
                    return luaL_error(L, "level %d is a C function's: its locals are the engine's", level);
                }
                if (IsStockAiSource(L, ar.source))
                {
                    return luaL_error(L, "level %d is the stock enemy AI's: its locals are the original game's", level);
                }
                // The slot's name first (lua_getlocal pushes its value on thread: room for it)
                if (thread != L && !lua_checkstack(thread, 1))
                {
                    return luaL_error(L, "stack overflow");
                }
                const char* name = lua_getlocal(thread, &ar, n);
                if (name)
                {
                    lua_pop(thread, 1);
                    if (IsLuasOwnSlot(name))
                    {
                        if (setting)
                        {
                            return luaL_error(L, "local %d at level %d is Lua's own %s: only named locals can be set", n,
                                              level, name);
                        }
                        // Its name (a scan of the locals goes on past it), never its value
                        lua_pushstring(L, name);
                        lua_pushnil(L);
                        return 2;
                    }
                }
            }
            return lua_tocfunction(L, lua_upvalueindex(1))(L);
        }

        // getupvalue, setupvalue, upvalueid: of a Lua function only (a C function's are the host's)
        // (API 10) A stock enemy AI body's functions too: their upvalues (its values, ai.common, its
        // own tables) are the original game's
        int LuaFunctionOnly(lua_State* L)
        {
            if (lua_iscfunction(L, 1))
            {
                return luaL_argerror(L, 1, "a C function's upvalues are the engine's");
            }
            if (IsStockAiFunction(L, 1))
            {
                return luaL_argerror(L, 1, "the stock enemy AI's upvalues are the original game's");
            }
            return lua_tocfunction(L, lua_upvalueindex(1))(L);
        }

        int UpvalueJoin(lua_State* L)
        {
            if (lua_iscfunction(L, 1) || lua_iscfunction(L, 3))
            {
                return luaL_error(L, "a C function's upvalues are the engine's");
            }
            if (IsStockAiFunction(L, 1) || IsStockAiFunction(L, 3))
            {
                return luaL_error(L, "the stock enemy AI's upvalues are the original game's");
            }
            return lua_tocfunction(L, lua_upvalueindex(1))(L);
        }

        // getinfo: stock, but no C function handed out ('f' gives nil for one: the host's own C
        // closures trust their arguments); a level's walk charged
        int GetInfo(lua_State* L)
        {
            const int arg = lua_isthread(L, 1) ? 2 : 1;
            lua_State* thread = arg == 2 ? lua_tothread(L, 1) : L;
            int is_integer = 0;
            const lua_Integer level = lua_isfunction(L, arg) ? 0 : lua_tointegerx(L, arg, &is_integer);
            ChargeWalk(L, thread, is_integer ? level : 0);
            const int results = lua_tocfunction(L, lua_upvalueindex(1))(L);
            if (results == 1 && lua_type(L, -1) == LUA_TTABLE)
            {
                if (lua_getfield(L, -1, "func") == LUA_TFUNCTION && lua_iscfunction(L, -1))
                {
                    lua_pushnil(L);
                    lua_setfield(L, -3, "func");
                }
                lua_pop(L, 1);
            }
            return results;
        }

        // traceback([thread,] [message [, level]]): stock, charged its walks of the stack (luaL_traceback
        // finds the last level by an exponential and a binary search of lua_getstack calls, then
        // reads 21 levels: O(depth log depth))
        int Traceback(lua_State* L)
        {
            const int arg = lua_isthread(L, 1) ? 2 : 1;
            lua_State* thread = arg == 2 ? lua_tothread(L, 1) : L;
            if (lua_isnoneornil(L, arg) || lua_type(L, arg) == LUA_TSTRING || lua_type(L, arg) == LUA_TNUMBER)
            {
                uint64_t depth = 0;
                for (const CallInfo* ci = thread->ci; ci != &thread->base_ci; ci = ci->previous)
                {
                    ++depth;
                }
                uint64_t log2 = 0;
                while ((uint64_t{1} << log2) <= depth)
                {
                    ++log2;
                }
                Charge(L, depth * (log2 + 22) / FRAMES_WALKED);
            }
            return lua_tocfunction(L, lua_upvalueindex(1))(L);
        }

        // error(message, level): stock, its level's walk charged (luaL_where)
        int Error(lua_State* L)
        {
            int is_integer = 0;
            const lua_Integer level = lua_tointegerx(L, 2, &is_integer);
            if (is_integer && lua_type(L, 1) == LUA_TSTRING)
            {
                ChargeWalk(L, L, level);
            }
            return lua_tocfunction(L, lua_upvalueindex(1))(L);
        }

        // getmetatable and setmetatable of any value but a userdata (the host's handles)
        int NotUserdata(lua_State* L)
        {
            if (IsUserdata(L, 1))
            {
                return luaL_argerror(L, 1, "a userdata's metatable is the engine's");
            }
            return lua_tocfunction(L, lua_upvalueindex(1))(L);
        }

        // The table at index keeps only names (the rest set to nil)
        void Keep(lua_State* L, int table, std::initializer_list<const char*> names)
        {
            table = lua_absindex(L, table);
            lua_newtable(L);
            for (const char* name : names)
            {
                lua_getfield(L, table, name);
                lua_setfield(L, -2, name);
            }
            lua_replace(L, table);
        }

        // The library table at the top (popped) as the global name and as package.loaded's name
        // (the registry's loaded table, which require and package.loaded read): luaL_requiref put
        // the whole library in both, and only the kept part may stay reachable
        void Install(lua_State* L, int globals, const char* name)
        {
            luaL_getsubtable(L, LUA_REGISTRYINDEX, LUA_LOADED_TABLE);
            lua_pushvalue(L, -2);
            lua_setfield(L, -2, name);
            lua_pop(L, 1);
            lua_setfield(L, globals, name);
        }
    }

    const char* ToString(lua_State* L, int index)
    {
        index = lua_absindex(L, index);
        if (luaL_getmetafield(L, index, "__tostring") != LUA_TNIL)
        {
            lua_pushvalue(L, index);
            lua_call(L, 1, 1);
            if (!lua_isstring(L, -1))
            {
                lua_pop(L, 1);
                lua_pushliteral(L, "(a __tostring that didn't return a string)");
            }
            return lua_tostring(L, -1);
        }
        switch (lua_type(L, index))
        {
        case LUA_TNIL:
            lua_pushliteral(L, "nil");
            break;
        case LUA_TBOOLEAN:
            lua_pushstring(L, lua_toboolean(L, index) ? "true" : "false");
            break;
        case LUA_TNUMBER:
        case LUA_TSTRING:
            lua_pushvalue(L, index);
            lua_tostring(L, -1);
            break;
        default:
        {
            const int type = luaL_getmetafield(L, index, "__name");
            if (type == LUA_TSTRING)
            {
                break;
            }
            if (type != LUA_TNIL)
            {
                lua_pop(L, 1);
            }
            lua_pushstring(L, lua_typename(L, lua_type(L, index)));
            break;
        }
        }
        return lua_tostring(L, -1);
    }

    void OpenSandbox(lua_State* L)
    {
        luaL_requiref(L, "_G", luaopen_base, 1);
        lua_pop(L, 1);
        luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
        lua_pop(L, 1);
        luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
        lua_pop(L, 1);
        luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
        lua_pop(L, 1);
        luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
        lua_pop(L, 1);
        luaL_requiref(L, LUA_OSLIBNAME, luaopen_os, 1);
        lua_pop(L, 1);
        luaL_requiref(L, LUA_DBLIBNAME, luaopen_debug, 1);
        lua_pop(L, 1);
        lua_pushglobaltable(L);
        const int globals = lua_gettop(L);
        // The user's files: no loadfile or dofile (require reads the archive)
        Remove(L, globals, {"loadfile", "dofile"});
        const luaL_Reg replaced[] = {{"pcall", PCall},
                                     {"xpcall", XPCall},
                                     {"log", Guarded<LogFunction>},
                                     {"print", Guarded<Print>},
                                     {"warn", Guarded<Warn>},
                                     {nullptr, nullptr}};
        luaL_setfuncs(L, replaced, 0);
        Wrap(L, globals, "load", Load);
        Wrap(L, globals, "select", ChargedResults);
        Wrap(L, globals, "tonumber", ChargedBefore<FirstBytesCost>);
        Wrap(L, globals, "collectgarbage", CollectGarbage);
        Wrap(L, globals, "error", Error);
        // string: every function, those that loop charged (the pattern matcher's steps in lstrlib.c)
        lua_getfield(L, globals, LUA_STRLIBNAME);
        Wrap(L, -1, "byte", ChargedResults);
        Wrap(L, -1, "char", ChargedBefore<ArgumentsCost>);
        Wrap(L, -1, "rep", ChargedBefore<RepCost>);
        Wrap(L, -1, "reverse", ChargedBefore<FirstBytesCost>);
        Wrap(L, -1, "lower", ChargedBefore<FirstBytesCost>);
        Wrap(L, -1, "upper", ChargedBefore<FirstBytesCost>);
        Wrap(L, -1, "format", ChargedBefore<FormatCost>);
        Wrap(L, -1, "find", ChargedBefore<PatternCost>);
        Wrap(L, -1, "match", ChargedBefore<PatternCost>);
        Wrap(L, -1, "gmatch", ChargedBefore<PatternCost>);
        Wrap(L, -1, "gsub", ChargedBefore<PatternCost>);
        Wrap(L, -1, "pack", ChargedBefore<PackCost>);
        Wrap(L, -1, "unpack", ChargedBeforeAndResults<PackCost>);
        Wrap(L, -1, "packsize", ChargedBefore<PackCost>);
        lua_pop(L, 1);
        // table: sort's comparisons and pack's arguments; concat, insert, move, remove and unpack
        // charge each element as they go (Lua's edited ltablib.c)
        lua_getfield(L, globals, LUA_TABLIBNAME);
        Wrap(L, -1, "sort", Sort);
        Wrap(L, -1, "pack", ChargedBefore<ArgumentsCost>);
        lua_pop(L, 1);
        // math: the platform's maths library, whole
        lua_getfield(L, globals, LUA_MATHLIBNAME);
        Wrap(L, -1, "min", ChargedBefore<ArgumentsCost>);
        Wrap(L, -1, "max", ChargedBefore<ArgumentsCost>);
        lua_pop(L, 1);
        // utf8
        lua_getfield(L, globals, LUA_UTF8LIBNAME);
        Wrap(L, -1, "len", ChargedBefore<FirstBytesCost>);
        Wrap(L, -1, "offset", ChargedBefore<FirstBytesCost>);
        Wrap(L, -1, "codepoint", ChargedResults);
        Wrap(L, -1, "char", ChargedBefore<ArgumentsCost>);
        lua_pop(L, 1);
        // os: the clock and the date; the locale read only. Not execute, exit, getenv (the
        // environment's secrets and paths), remove, rename (the user's files) or tmpname.
        lua_getfield(L, globals, LUA_OSLIBNAME);
        Keep(L, -1, {"time", "clock", "date", "difftime", "setlocale"});
        Wrap(L, -1, "date", ChargedBefore<DateCost>);
        Wrap(L, -1, "setlocale", SetLocale);
        Install(L, globals, LUA_OSLIBNAME);
        // debug: what can't reach the host. Not sethook or gethook (the budget's hook), getregistry
        // (the host's references), the userdata values, debug.debug (it waits on the console) or
        // setcstacklimit (does nothing in 5.4).
        lua_getfield(L, globals, LUA_DBLIBNAME);
        Keep(L, -1, {"traceback", "getinfo", "getlocal", "setlocal", "getupvalue", "setupvalue", "upvalueid",
                     "upvaluejoin", "getmetatable", "setmetatable"});
        Wrap(L, -1, "traceback", Traceback);
        Wrap(L, -1, "getinfo", GetInfo);
        Wrap(L, -1, "getlocal", CheckLevel<false>);
        Wrap(L, -1, "setlocal", CheckLevel<true>);
        Wrap(L, -1, "getupvalue", LuaFunctionOnly);
        Wrap(L, -1, "setupvalue", LuaFunctionOnly);
        Wrap(L, -1, "upvalueid", LuaFunctionOnly);
        Wrap(L, -1, "upvaluejoin", UpvalueJoin);
        Wrap(L, -1, "getmetatable", NotUserdata);
        Wrap(L, -1, "setmetatable", NotUserdata);
        Install(L, globals, LUA_DBLIBNAME);
        lua_pop(L, 1);
    }
}
