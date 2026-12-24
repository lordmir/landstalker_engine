// json and yaml (docs/lua_api.md, Data formats): json.decode, json.encode, json.null and
// yaml.decode, for the archive's files and the mod's storage. JSON is strict RFC 8259 (its own
// parser: no comments, no trailing commas, a number an integer if it has no fraction or exponent
// and fits, else a float); YAML is yaml-cpp's event parser (anchors and aliases refused: an alias
// can multiply a small file into a huge value). Both nest at most MAX_DEPTH deep (C recursion: the
// web's stack) and are charged as they go.

#include "Binding.h"

#include <yaml-cpp/eventhandler.h>
#include <yaml-cpp/exceptions.h>
#include <yaml-cpp/parser.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace script
{
    namespace
    {
        constexpr const char* NULL_KEY = "dds520.json.null";

        void PushNull(lua_State* L)
        {
            lua_getfield(L, LUA_REGISTRYINDEX, NULL_KEY);
        }

        bool IsNull(lua_State* L, int index)
        {
            index = lua_absindex(L, index);
            PushNull(L);
            const bool same = lua_rawequal(L, index, -1);
            lua_pop(L, 1);
            return same;
        }

        // ----- JSON decoding -----

        class JsonReader
        {
        public:
            JsonReader(lua_State* L_in, std::string_view text_in)
                : L(L_in), text(text_in)
            {
            }

            void Document()
            {
                Space();
                Value(0);
                Space();
                if (at != text.size())
                {
                    Fail("more after the value");
                }
            }

        private:
            lua_State* L;
            std::string_view text;
            std::size_t at = 0;

            [[noreturn]] void Fail(const char* what)
            {
                // Line and column of at
                std::size_t line = 1;
                std::size_t column = 1;
                for (std::size_t i = 0; i < at && i < text.size(); ++i)
                {
                    if (text[i] == '\n')
                    {
                        ++line;
                        column = 1;
                    }
                    else
                    {
                        ++column;
                    }
                }
                luaL_error(L, "json.decode: %s at line %d column %d", what, static_cast<int>(line), static_cast<int>(column));
                std::abort();
            }

            void Space()
            {
                while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r'))
                {
                    ++at;
                }
            }

            bool Literal(std::string_view word)
            {
                if (text.substr(at, word.size()) == word)
                {
                    at += word.size();
                    return true;
                }
                return false;
            }

            void Value(int depth)
            {
                if (depth >= MAX_DEPTH)
                {
                    Fail("nested too deep");
                }
                Charge(L, 1);
                luaL_checkstack(L, 4, "json.decode");
                if (at >= text.size())
                {
                    Fail("a value expected");
                }
                const char c = text[at];
                if (c == '{')
                {
                    Object(depth);
                }
                else if (c == '[')
                {
                    Array(depth);
                }
                else if (c == '"')
                {
                    String();
                }
                else if (Literal("true"))
                {
                    lua_pushboolean(L, 1);
                }
                else if (Literal("false"))
                {
                    lua_pushboolean(L, 0);
                }
                else if (Literal("null"))
                {
                    PushNull(L);
                }
                else if (c == '-' || (c >= '0' && c <= '9'))
                {
                    Number();
                }
                else
                {
                    Fail("a value expected");
                }
            }

            void Object(int depth)
            {
                ++at;
                Charge(L, NEST_COST);
                lua_newtable(L);
                Space();
                if (at < text.size() && text[at] == '}')
                {
                    ++at;
                    return;
                }
                while (true)
                {
                    Space();
                    if (at >= text.size() || text[at] != '"')
                    {
                        Fail("a key (a string) expected");
                    }
                    String();
                    Space();
                    if (at >= text.size() || text[at] != ':')
                    {
                        Fail("':' expected");
                    }
                    ++at;
                    Space();
                    Value(depth + 1);
                    lua_rawset(L, -3);
                    Space();
                    if (at < text.size() && text[at] == ',')
                    {
                        ++at;
                        continue;
                    }
                    if (at < text.size() && text[at] == '}')
                    {
                        ++at;
                        return;
                    }
                    Fail("',' or '}' expected");
                }
            }

            void Array(int depth)
            {
                ++at;
                Charge(L, NEST_COST);
                lua_newtable(L);
                Space();
                if (at < text.size() && text[at] == ']')
                {
                    ++at;
                    return;
                }
                for (lua_Integer n = 1;; ++n)
                {
                    Space();
                    Value(depth + 1);
                    lua_rawseti(L, -2, n);
                    Space();
                    if (at < text.size() && text[at] == ',')
                    {
                        ++at;
                        continue;
                    }
                    if (at < text.size() && text[at] == ']')
                    {
                        ++at;
                        return;
                    }
                    Fail("',' or ']' expected");
                }
            }

            unsigned Hex4()
            {
                if (at + 4 > text.size())
                {
                    Fail("a \\u escape needs 4 hex digits");
                }
                unsigned value = 0;
                for (int i = 0; i < 4; ++i)
                {
                    const char c = text[at++];
                    value <<= 4;
                    if (c >= '0' && c <= '9')
                    {
                        value |= static_cast<unsigned>(c - '0');
                    }
                    else if (c >= 'a' && c <= 'f')
                    {
                        value |= static_cast<unsigned>(c - 'a' + 10);
                    }
                    else if (c >= 'A' && c <= 'F')
                    {
                        value |= static_cast<unsigned>(c - 'A' + 10);
                    }
                    else
                    {
                        Fail("a \\u escape needs 4 hex digits");
                    }
                }
                return value;
            }

            static void Utf8(luaL_Buffer& buffer, unsigned code)
            {
                char bytes[4];
                int n = 0;
                if (code < 0x80)
                {
                    bytes[n++] = static_cast<char>(code);
                }
                else if (code < 0x800)
                {
                    bytes[n++] = static_cast<char>(0xC0 | (code >> 6));
                    bytes[n++] = static_cast<char>(0x80 | (code & 0x3F));
                }
                else if (code < 0x10000)
                {
                    bytes[n++] = static_cast<char>(0xE0 | (code >> 12));
                    bytes[n++] = static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                    bytes[n++] = static_cast<char>(0x80 | (code & 0x3F));
                }
                else
                {
                    bytes[n++] = static_cast<char>(0xF0 | (code >> 18));
                    bytes[n++] = static_cast<char>(0x80 | ((code >> 12) & 0x3F));
                    bytes[n++] = static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                    bytes[n++] = static_cast<char>(0x80 | (code & 0x3F));
                }
                luaL_addlstring(&buffer, bytes, static_cast<std::size_t>(n));
            }

            void String()
            {
                ++at;
                const std::size_t start = at;
                luaL_Buffer buffer;
                luaL_buffinit(L, &buffer);
                while (true)
                {
                    if (at >= text.size())
                    {
                        Fail("a string without its closing '\"'");
                    }
                    const unsigned char c = static_cast<unsigned char>(text[at]);
                    if (c == '"')
                    {
                        ++at;
                        break;
                    }
                    if (c < 0x20)
                    {
                        Fail("a control character in a string");
                    }
                    if (c != '\\')
                    {
                        luaL_addchar(&buffer, static_cast<char>(c));
                        ++at;
                        continue;
                    }
                    ++at;
                    if (at >= text.size())
                    {
                        Fail("a string without its closing '\"'");
                    }
                    const char e = text[at++];
                    switch (e)
                    {
                    case '"':
                    case '\\':
                    case '/':
                        luaL_addchar(&buffer, e);
                        break;
                    case 'b':
                        luaL_addchar(&buffer, '\b');
                        break;
                    case 'f':
                        luaL_addchar(&buffer, '\f');
                        break;
                    case 'n':
                        luaL_addchar(&buffer, '\n');
                        break;
                    case 'r':
                        luaL_addchar(&buffer, '\r');
                        break;
                    case 't':
                        luaL_addchar(&buffer, '\t');
                        break;
                    case 'u':
                    {
                        unsigned code = Hex4();
                        if (code >= 0xD800 && code < 0xDC00 && text.substr(at, 2) == "\\u")
                        {
                            const std::size_t back = at;
                            at += 2;
                            const unsigned low = Hex4();
                            if (low >= 0xDC00 && low < 0xE000)
                            {
                                code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                            }
                            else
                            {
                                at = back;
                            }
                        }
                        Utf8(buffer, code);
                        break;
                    }
                    default:
                        --at;
                        Fail("an unknown escape in a string");
                    }
                }
                Charge(L, (at - start) / STRING_BYTES);
                luaL_pushresult(&buffer);
            }

            void Number()
            {
                const std::size_t start = at;
                if (text[at] == '-')
                {
                    ++at;
                }
                const auto digits = [&] {
                    const std::size_t first = at;
                    while (at < text.size() && text[at] >= '0' && text[at] <= '9')
                    {
                        ++at;
                    }
                    return at - first;
                };
                const std::size_t integer_start = at;
                if (digits() == 0)
                {
                    Fail("a digit expected");
                }
                if (text[integer_start] == '0' && at - integer_start > 1)
                {
                    at = integer_start + 1;
                    Fail("a number with a leading 0");
                }
                bool real = false;
                if (at < text.size() && text[at] == '.')
                {
                    ++at;
                    real = true;
                    if (digits() == 0)
                    {
                        Fail("a digit expected after '.'");
                    }
                }
                if (at < text.size() && (text[at] == 'e' || text[at] == 'E'))
                {
                    ++at;
                    real = true;
                    if (at < text.size() && (text[at] == '+' || text[at] == '-'))
                    {
                        ++at;
                    }
                    if (digits() == 0)
                    {
                        Fail("a digit expected in the exponent");
                    }
                }
                Charge(L, (at - start) / STRING_BYTES);
                const std::string number(text.substr(start, at - start));
                if (!real)
                {
                    errno = 0;
                    char* end = nullptr;
                    const long long value = std::strtoll(number.c_str(), &end, 10);
                    if (errno == 0 && end && *end == '\0')
                    {
                        lua_pushinteger(L, static_cast<lua_Integer>(value));
                        return;
                    }
                }
                // Locale-independent: the C locale's '.' is the engine's (os.setlocale can't change it)
                std::istringstream stream(number);
                stream.imbue(std::locale::classic());
                double value = 0;
                stream >> value;
                lua_pushnumber(L, static_cast<lua_Number>(value));
            }
        };

        int JsonDecode(lua_State* L)
        {
            std::size_t length = 0;
            const char* text = luaL_checklstring(L, 1, &length);
            Charge(L, length / STRING_BYTES + 1);
            lua_settop(L, 1);
            JsonReader reader(L, std::string_view(text, length));
            reader.Document();
            return 1;
        }

        // ----- JSON encoding -----

        // The text json.encode builds, counted against limits.memory as it grows
        class Out
        {
        public:
            explicit Out(lua_State* L_in)
                : L(L_in), host(HostOf(L_in))
            {
            }
            ~Out()
            {
                host.used -= reserved;
            }
            Out(const Out&) = delete;
            Out& operator=(const Out&) = delete;

            void Add(std::string_view piece)
            {
                if (text.size() + piece.size() > reserved)
                {
                    const std::size_t more = std::max<std::size_t>(text.size() + piece.size() - reserved, reserved + 256);
                    {
                        HostBytes check(L, more); // the collection and the abort past the cap
                    }
                    if (more > host.cap || host.used > host.cap - more)
                    {
                        RaiseAbort(L, Abort::MEMORY, MemoryMessage(host));
                    }
                    host.used += more;
                    reserved += more;
                    text.reserve(reserved);
                }
                text.append(piece);
            }
            void Add(char c)
            {
                Add(std::string_view(&c, 1));
            }
            const std::string& Text() const
            {
                return text;
            }

        private:
            lua_State* L;
            ScriptHost::Impl& host;
            std::string text;
            std::size_t reserved = 0;
        };

        void EncodeString(lua_State* L, Out& buffer, const char* text, std::size_t length)
        {
            Charge(L, length / STRING_BYTES + 1);
            buffer.Add('"');
            for (std::size_t i = 0; i < length; ++i)
            {
                const unsigned char c = static_cast<unsigned char>(text[i]);
                switch (c)
                {
                case '"':
                    buffer.Add("\\\"");
                    break;
                case '\\':
                    buffer.Add("\\\\");
                    break;
                case '\n':
                    buffer.Add("\\n");
                    break;
                case '\r':
                    buffer.Add("\\r");
                    break;
                case '\t':
                    buffer.Add("\\t");
                    break;
                default:
                    if (c < 0x20 || c == 0x7F)
                    {
                        char escape[8];
                        std::snprintf(escape, sizeof escape, "\\u%04x", c);
                        buffer.Add(escape);
                    }
                    else
                    {
                        buffer.Add(static_cast<char>(c));
                    }
                }
            }
            buffer.Add('"');
        }

        // The JSON of the value at index, added to buffer
        class JsonWriter
        {
        public:
            JsonWriter(lua_State* L_in, Out& buffer_in, bool sorted_in)
                : L(L_in), buffer(buffer_in), sorted(sorted_in)
            {
            }

            void Value(int index, int depth)
            {
                index = lua_absindex(L, index);
                if (depth >= MAX_DEPTH)
                {
                    luaL_error(L, "json.encode: nested too deep (or a table that holds itself)");
                }
                Charge(L, 1);
                luaL_checkstack(L, 6, "json.encode");
                switch (lua_type(L, index))
                {
                case LUA_TNIL:
                    buffer.Add("null");
                    return;
                case LUA_TBOOLEAN:
                    buffer.Add(lua_toboolean(L, index) ? "true" : "false");
                    return;
                case LUA_TNUMBER:
                    Number(index);
                    return;
                case LUA_TSTRING:
                {
                    std::size_t length = 0;
                    const char* text = lua_tolstring(L, index, &length);
                    EncodeString(L, buffer, text, length);
                    return;
                }
                case LUA_TTABLE:
                    Table(index, depth);
                    return;
                default:
                    if (IsNull(L, index))
                    {
                        buffer.Add("null");
                        return;
                    }
                    luaL_error(L, "json.encode: a %s can't be JSON", luaL_typename(L, index));
                }
            }

        private:
            lua_State* L;
            Out& buffer;
            bool sorted;

            void Number(int index)
            {
                char text[64];
                if (lua_isinteger(L, index))
                {
                    std::snprintf(text, sizeof text, "%lld", static_cast<long long>(lua_tointeger(L, index)));
                }
                else
                {
                    const double value = static_cast<double>(lua_tonumber(L, index));
                    if (!std::isfinite(value))
                    {
                        luaL_error(L, "json.encode: %s can't be JSON", std::isnan(value) ? "nan" : "an infinite number");
                    }
                    // The shortest of 15, 16 and 17 significant digits ("%g") that reads back the same,
                    // '.' whatever the locale (Lua's reading accepts '.' in any)
                    Charge(L, FLOAT_TEXT_COST);
                    const char point = std::localeconv()->decimal_point[0];
                    for (int precision = 15; precision <= 17; ++precision)
                    {
                        std::snprintf(text, sizeof text - 2, "%.*g", precision, value);
                        if (char* at = point != '.' ? std::strchr(text, point) : nullptr)
                        {
                            *at = '.';
                        }
                        if (lua_stringtonumber(L, text) != 0)
                        {
                            const bool same = lua_tonumber(L, -1) == value;
                            lua_pop(L, 1);
                            if (same)
                            {
                                break;
                            }
                        }
                    }
                    if (!std::strpbrk(text, ".eE"))
                    {
                        std::strcat(text, ".0");
                    }
                }
                buffer.Add(text);
            }

            // An array: a table whose keys are exactly 1..n (n > 0), or an empty table
            bool IsArray(int index, lua_Integer& count)
            {
                count = 0;
                lua_Integer largest = 0;
                lua_pushnil(L);
                while (lua_next(L, index))
                {
                    Charge(L, 1);
                    lua_pop(L, 1);
                    if (!lua_isinteger(L, -1) || lua_tointeger(L, -1) < 1)
                    {
                        lua_pop(L, 1);
                        return false;
                    }
                    largest = std::max(largest, lua_tointeger(L, -1));
                    ++count;
                }
                return largest == count;
            }

            void Table(int index, int depth)
            {
                Charge(L, NEST_COST);
                lua_Integer count = 0;
                if (IsArray(index, count))
                {
                    buffer.Add('[');
                    for (lua_Integer n = 1; n <= count; ++n)
                    {
                        if (n > 1)
                        {
                            buffer.Add(',');
                        }
                        lua_rawgeti(L, index, n);
                        const int value = lua_gettop(L);
                        Value(value, depth + 1);
                        lua_remove(L, value);
                    }
                    buffer.Add(']');
                    return;
                }
                // An object: string keys only (a number key isn't JSON's), in key order if sorted
                std::vector<std::string> keys;
                lua_pushnil(L);
                while (lua_next(L, index))
                {
                    Charge(L, 1);
                    lua_pop(L, 1);
                    if (lua_type(L, -1) != LUA_TSTRING)
                    {
                        luaL_error(L, "json.encode: a table with a %s key is neither an array nor an object",
                                   luaL_typename(L, -1));
                    }
                    std::size_t length = 0;
                    const char* key = lua_tolstring(L, -1, &length);
                    keys.emplace_back(key, length);
                }
                if (sorted)
                {
                    Charge(L, keys.size());
                    std::sort(keys.begin(), keys.end());
                }
                buffer.Add('{');
                bool first = true;
                for (const std::string& key : keys)
                {
                    if (!first)
                    {
                        buffer.Add(',');
                    }
                    first = false;
                    EncodeString(L, buffer, key.data(), key.size());
                    buffer.Add(':');
                    lua_pushlstring(L, key.data(), key.size());
                    lua_rawget(L, index);
                    const int value = lua_gettop(L);
                    Value(value, depth + 1);
                    lua_remove(L, value);
                }
                buffer.Add('}');
            }
        };

        // json.encode(value [, {sorted = true}]): an object's keys in byte order unless sorted is false
        int JsonEncode(lua_State* L)
        {
            luaL_checkany(L, 1);
            bool sorted = true;
            if (lua_type(L, 2) == LUA_TTABLE)
            {
                lua_getfield(L, 2, "sorted");
                sorted = lua_isnil(L, -1) || lua_toboolean(L, -1);
                lua_pop(L, 1);
            }
            lua_settop(L, 1);
            Out out(L);
            JsonWriter writer(L, out, sorted);
            writer.Value(1, 0);
            Charge(L, out.Text().size() / STRING_BYTES);
            lua_pushlstring(L, out.Text().data(), out.Text().size());
            return 1;
        }

        // ----- YAML decoding -----

        // Builds Lua values from yaml-cpp's events: a stack of open collections, each with a pending
        // key for a map. Scalars are strings, unless plain (unquoted) and one of YAML 1.2's core
        // schema's: null, true, false, an integer (decimal, 0x, 0o) or a float (.inf, .nan).
        class YamlBuilder : public YAML::EventHandler
        {
        public:
            explicit YamlBuilder(lua_State* L_in)
                : L(L_in)
            {
            }

            int documents = 0;

            void OnDocumentStart(const YAML::Mark&) override
            {
                ++documents;
                if (documents > 1)
                {
                    luaL_error(L, "yaml.decode: more than one document");
                }
            }
            void OnDocumentEnd() override {}

            void OnNull(const YAML::Mark& mark, YAML::anchor_t anchor) override
            {
                NoAnchor(mark, anchor);
                PushNull(L);
                Add(mark);
            }

            void OnAlias(const YAML::Mark& mark, YAML::anchor_t) override
            {
                Fail(mark, "an alias (*name): the data formats don't follow them");
            }

            void OnScalar(const YAML::Mark& mark, const std::string& tag, YAML::anchor_t anchor, const std::string& value) override
            {
                NoAnchor(mark, anchor);
                Charge(L, value.size() / STRING_BYTES + 1);
                if (tag == "?")
                {
                    PushPlain(value);
                }
                else
                {
                    lua_pushlstring(L, value.data(), value.size());
                }
                Add(mark);
            }

            void OnSequenceStart(const YAML::Mark& mark, const std::string&, YAML::anchor_t anchor, YAML::EmitterStyle::value) override
            {
                Open(mark, anchor, false);
            }
            void OnSequenceEnd() override
            {
                Close();
            }

            void OnMapStart(const YAML::Mark& mark, const std::string&, YAML::anchor_t anchor, YAML::EmitterStyle::value) override
            {
                Open(mark, anchor, true);
            }
            void OnMapEnd() override
            {
                Close();
            }

        private:
            struct Open_
            {
                bool map = false;
                bool has_key = false;
                lua_Integer count = 0;
            };
            lua_State* L;
            std::vector<Open_> open;

            [[noreturn]] void Fail(const YAML::Mark& mark, const char* what)
            {
                luaL_error(L, "yaml.decode: %s at line %d column %d", what, mark.line + 1, mark.column + 1);
                std::abort();
            }

            void NoAnchor(const YAML::Mark& mark, YAML::anchor_t anchor)
            {
                if (anchor != YAML::NullAnchor)
                {
                    Fail(mark, "an anchor (&name): the data formats don't follow aliases");
                }
            }

            void Open(const YAML::Mark& mark, YAML::anchor_t anchor, bool map)
            {
                NoAnchor(mark, anchor);
                if (open.size() >= static_cast<std::size_t>(MAX_DEPTH))
                {
                    Fail(mark, "nested too deep");
                }
                Charge(L, 1 + NEST_COST);
                luaL_checkstack(L, 4, "yaml.decode");
                lua_newtable(L);
                open.push_back({map, false, 0});
            }

            void Close()
            {
                open.pop_back();
                Add(YAML::Mark::null_mark());
            }

            // The value at the top into its collection (a key held until its value comes)
            void Add(const YAML::Mark& mark)
            {
                if (open.empty())
                {
                    return; // the document's value: left on the stack
                }
                Open_& top = open.back();
                if (!top.map)
                {
                    lua_rawseti(L, -2, ++top.count);
                    return;
                }
                if (!top.has_key)
                {
                    if (lua_isnil(L, -1) || IsNull(L, -1) || (lua_type(L, -1) == LUA_TNUMBER && std::isnan(lua_tonumber(L, -1))))
                    {
                        Fail(mark, "a key that can't be a table key (null or nan)");
                    }
                    if (lua_type(L, -1) == LUA_TTABLE)
                    {
                        Fail(mark, "a key that is a collection");
                    }
                    top.has_key = true;
                    return;
                }
                lua_rawset(L, -3);
                top.has_key = false;
            }

            void PushPlain(const std::string& value)
            {
                if (value.empty() || value == "~" || value == "null" || value == "Null" || value == "NULL")
                {
                    PushNull(L);
                    return;
                }
                if (value == "true" || value == "True" || value == "TRUE")
                {
                    lua_pushboolean(L, 1);
                    return;
                }
                if (value == "false" || value == "False" || value == "FALSE")
                {
                    lua_pushboolean(L, 0);
                    return;
                }
                if (value == ".inf" || value == ".Inf" || value == ".INF" || value == "+.inf" || value == "+.Inf" || value == "+.INF")
                {
                    lua_pushnumber(L, HUGE_VAL);
                    return;
                }
                if (value == "-.inf" || value == "-.Inf" || value == "-.INF")
                {
                    lua_pushnumber(L, -HUGE_VAL);
                    return;
                }
                if (value == ".nan" || value == ".NaN" || value == ".NAN")
                {
                    lua_pushnumber(L, std::nan(""));
                    return;
                }
                // Integers: [-+]?[0-9]+, 0x[0-9a-fA-F]+, 0o[0-7]+
                const auto all = [&](std::size_t from, auto ok) {
                    return from < value.size() && std::all_of(value.begin() + static_cast<std::ptrdiff_t>(from), value.end(), ok);
                };
                const auto decimal = [](char c) { return c >= '0' && c <= '9'; };
                const std::size_t sign = value[0] == '-' || value[0] == '+' ? 1 : 0;
                errno = 0;
                char* end = nullptr;
                if (all(sign, decimal))
                {
                    const long long number = std::strtoll(value.c_str(), &end, 10);
                    if (errno == 0)
                    {
                        lua_pushinteger(L, static_cast<lua_Integer>(number));
                        return;
                    }
                }
                if (value.size() > 2 && value[0] == '0' && value[1] == 'x' && all(2, [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }))
                {
                    const unsigned long long number = std::strtoull(value.c_str() + 2, &end, 16);
                    if (errno == 0 && number <= static_cast<unsigned long long>(INT64_MAX))
                    {
                        lua_pushinteger(L, static_cast<lua_Integer>(number));
                        return;
                    }
                }
                if (value.size() > 2 && value[0] == '0' && value[1] == 'o' && all(2, [](char c) { return c >= '0' && c <= '7'; }))
                {
                    const unsigned long long number = std::strtoull(value.c_str() + 2, &end, 8);
                    if (errno == 0 && number <= static_cast<unsigned long long>(INT64_MAX))
                    {
                        lua_pushinteger(L, static_cast<lua_Integer>(number));
                        return;
                    }
                }
                // Floats: [-+]?(\.[0-9]+|[0-9]+(\.[0-9]*)?)([eE][-+]?[0-9]+)?
                {
                    std::size_t at = sign;
                    std::size_t digits = 0;
                    while (at < value.size() && decimal(value[at]))
                    {
                        ++at;
                        ++digits;
                    }
                    if (at < value.size() && value[at] == '.')
                    {
                        ++at;
                        while (at < value.size() && decimal(value[at]))
                        {
                            ++at;
                            ++digits;
                        }
                    }
                    bool ok = digits > 0;
                    if (ok && at < value.size() && (value[at] == 'e' || value[at] == 'E'))
                    {
                        ++at;
                        if (at < value.size() && (value[at] == '-' || value[at] == '+'))
                        {
                            ++at;
                        }
                        std::size_t exponent = 0;
                        while (at < value.size() && decimal(value[at]))
                        {
                            ++at;
                            ++exponent;
                        }
                        ok = exponent > 0;
                    }
                    if (ok && at == value.size())
                    {
                        std::istringstream stream(value);
                        stream.imbue(std::locale::classic());
                        double number = 0;
                        stream >> number;
                        lua_pushnumber(L, static_cast<lua_Number>(number));
                        return;
                    }
                }
                lua_pushlstring(L, value.data(), value.size());
            }
        };

        int YamlDecode(lua_State* L)
        {
            std::size_t length = 0;
            const char* text = luaL_checklstring(L, 1, &length);
            // yaml-cpp's scanner costs about as much a byte as an instruction (comments included)
            Charge(L, length + 1);
            lua_settop(L, 1);
            // yaml-cpp's copy of the text and its parser's tokens: the host's while it parses
            HostBytes reserved(L, length * 4 + 1024);
            std::istringstream stream(std::string(text, length));
            YamlBuilder builder(L);
            try
            {
                YAML::Parser parser(stream);
                parser.HandleNextDocument(builder);
                if (parser.HandleNextDocument(builder))
                {
                    return luaL_error(L, "yaml.decode: more than one document");
                }
            }
            catch (const YAML::Exception& e)
            {
                return luaL_error(L, "yaml.decode: %s at line %d column %d", e.msg.c_str(), e.mark.line + 1, e.mark.column + 1);
            }
            if (lua_gettop(L) == 1)
            {
                PushNull(L); // an empty document
            }
            return 1;
        }

        int NullToString(lua_State* L)
        {
            lua_pushliteral(L, "json.null");
            return 1;
        }
    }

    void OpenDataFormats(lua_State* L)
    {
        // json.null: a unique value, as yaml's null too (nil can't be a table's value)
        lua_newuserdatauv(L, 0, 0);
        lua_createtable(L, 0, 2);
        lua_pushcfunction(L, NullToString);
        lua_setfield(L, -2, "__tostring");
        lua_pushliteral(L, "json.null");
        lua_setfield(L, -2, "__name");
        lua_pushliteral(L, "json.null is read-only");
        lua_setfield(L, -2, "__metatable");
        lua_setmetatable(L, -2);
        lua_setfield(L, LUA_REGISTRYINDEX, NULL_KEY);
        const luaL_Reg json[] = {{"decode", Guarded<JsonDecode>}, {"encode", Guarded<JsonEncode>}, {nullptr, nullptr}};
        luaL_newlib(L, json);
        PushNull(L);
        lua_setfield(L, -2, "null");
        lua_setglobal(L, "json");
        const luaL_Reg yaml[] = {{"decode", Guarded<YamlDecode>}, {nullptr, nullptr}};
        luaL_newlib(L, yaml);
        PushNull(L);
        lua_setfield(L, -2, "null");
        lua_setglobal(L, "yaml");
    }
}
