// (API 12) The bodies run as coroutines (ScriptHost::StartBody: docs/lua_api.md, Lua cutscenes):
// the cutscene table. A blocking call (a wait, a dialogue, a fade, a room load, a run) records what
// it asks for in the segment's BodyCall and yields the body's coroutine: the segment's call ends
// there, and the engine resumes the body once it has done it (a DIALOGUE's Yes/No the call's
// result). A non-blocking one records its effect, which the engine
// does as the segment ends, in order. Each needs the body's own thread: from a coroutine of the
// script's own, the yield would go to it, so they raise there.

#include "Binding.h"

#include <cstring>

namespace script
{
    namespace
    {
        using Kind = ScriptHost::BodyKind;
        using Request = ScriptHost::BodyCall::Request;
        using Effect = ScriptHost::BodyCall::Effect;

        // What a call may run in (a mask of BodyKind bits), for its refusal's words
        constexpr unsigned CUTSCENE = 1u << static_cast<unsigned>(Kind::CUTSCENE);
        constexpr unsigned ITEM = 1u << static_cast<unsigned>(Kind::ITEM);
        constexpr unsigned ANY = CUTSCENE | ITEM;

        const char* KindsText(unsigned kinds)
        {
            switch (kinds)
            {
            case CUTSCENE: return "a Lua: cutscene (cutscenes/CutsceneNNN.yaml)";
            default: return "a body run as a coroutine (a Lua: cutscene, an item's Lua pass)";
            }
        }

        ScriptHost::Impl::Body& NeedBody(lua_State* L, const char* what, unsigned kinds)
        {
            ScriptHost::Impl& host = HostOf(L);
            if (!host.body || !host.body_call || !(kinds & (1u << static_cast<unsigned>(host.body->info.kind))))
            {
                luaL_error(L, "%s is only for %s", what, KindsText(kinds));
            }
            return *host.body;
        }

        // The segment ends here: what it asked for is in the call, the body's next resume returns
        // from this
        int Yield(lua_State* L, const char* what)
        {
            ScriptHost::Impl& host = HostOf(L);
            if (L != host.body->thread)
            {
                return luaL_error(L, "%s waits: call it from the body itself, not inside a coroutine of the script's own", what);
            }
            return lua_yield(L, 0);
        }

        int64_t CheckRange(lua_State* L, int arg, int64_t low, int64_t high, const char* what)
        {
            const lua_Integer value = luaL_checkinteger(L, arg);
            if (value < low || value > high)
            {
                luaL_error(L, "%s takes %I to %I, not %I", what, static_cast<LUAI_UACINT>(low), static_cast<LUAI_UACINT>(high),
                           static_cast<LUAI_UACINT>(value));
            }
            return value;
        }

        // An integer field of a table argument (absent: nullopt), in range
        std::optional<int64_t> Field(lua_State* L, int arg, const char* key, int64_t low, int64_t high, const char* what)
        {
            lua_getfield(L, arg, key);
            if (lua_isnil(L, -1))
            {
                lua_pop(L, 1);
                return std::nullopt;
            }
            if (!lua_isinteger(L, -1))
            {
                luaL_error(L, "%s: %s is an integer", what, key);
            }
            const lua_Integer value = lua_tointeger(L, -1);
            lua_pop(L, 1);
            if (value < low || value > high)
            {
                luaL_error(L, "%s: %s is %I to %I, not %I", what, key, static_cast<LUAI_UACINT>(low), static_cast<LUAI_UACINT>(high),
                           static_cast<LUAI_UACINT>(value));
            }
            return value;
        }

        // The table's keys must be among keys
        void OnlyKeys(lua_State* L, int arg, std::initializer_list<const char*> keys, const char* what)
        {
            lua_pushnil(L);
            for (int n = 0; lua_next(L, arg); ++n)
            {
                Charge(L, 1);
                lua_pop(L, 1);
                bool known = false;
                if (lua_type(L, -1) == LUA_TSTRING)
                {
                    for (const char* key : keys)
                    {
                        known = known || std::strcmp(lua_tostring(L, -1), key) == 0;
                    }
                }
                if (!known)
                {
                    luaL_error(L, "%s: %s isn't one of its keys", what, lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "a key that isn't a name");
                }
            }
        }

        // A string field among names (absent: nullopt): its index in names
        std::optional<int> Option(lua_State* L, int arg, const char* key, std::initializer_list<const char*> names, const char* what)
        {
            lua_getfield(L, arg, key);
            if (lua_isnil(L, -1))
            {
                lua_pop(L, 1);
                return std::nullopt;
            }
            const char* text = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
            int index = 0;
            for (const char* name : names)
            {
                if (std::strcmp(text, name) == 0)
                {
                    lua_pop(L, 1);
                    return index;
                }
                ++index;
            }
            std::string known;
            for (const char* name : names)
            {
                known += (known.empty() ? "\"" : ", \"") + std::string(name) + "\"";
            }
            luaL_error(L, "%s: %s is one of %s", what, key, known.c_str());
            return std::nullopt;
        }

        Request& Ask(lua_State* L, Request::Kind kind)
        {
            Request& request = HostOf(L).body_call->request;
            request = Request{};
            request.kind = kind;
            return request;
        }

        // ---- cutscene.*

        // cutscene.wait(n): n frames (0: none)
        int Wait(lua_State* L)
        {
            NeedBody(L, "wait", ANY);
            const int64_t frames = CheckRange(L, 1, 0, 0xFFFF, "wait");
            if (frames == 0)
            {
                return 0;
            }
            Ask(L, Request::Kind::WAIT).value = frames;
            return Yield(L, "wait");
        }

        // cutscene.wait_until(fn): a frame, then fn(); again until it gives a true value (the
        // steps' wait_until: a frame before each test)
        int WaitUntilTest(lua_State* L, int status, lua_KContext context);
        int WaitUntilFrame(lua_State* L, int, lua_KContext)
        {
            // Resumed after the frame: the test
            lua_settop(L, 1);
            lua_pushvalue(L, 1);
            lua_callk(L, 0, 1, 0, WaitUntilTest);
            return WaitUntilTest(L, LUA_OK, 0);
        }
        int WaitUntilTest(lua_State* L, int, lua_KContext)
        {
            if (lua_toboolean(L, -1))
            {
                return 0;
            }
            lua_settop(L, 1);
            HostOf(L).body_call->request = Request{Request::Kind::WAIT, 1, {}, false, {}};
            return lua_yieldk(L, 0, 0, WaitUntilFrame);
        }
        int WaitUntil(lua_State* L)
        {
            NeedBody(L, "wait_until", ANY);
            luaL_checktype(L, 1, LUA_TFUNCTION);
            lua_settop(L, 1);
            if (L != HostOf(L).body->thread)
            {
                return luaL_error(L, "wait_until waits: call it from the body itself, not inside a coroutine of the script's own");
            }
            Ask(L, Request::Kind::WAIT).value = 1;
            return lua_yieldk(L, 0, 0, WaitUntilFrame);
        }

        // cutscene.dialogue(id): cutscene dialogue id's script at the seam (dialogue/cutscene_dialogue.yaml's
        // entry, in the box as it was left); g_YesNoPromptResult after it, as a boolean
        int CutsceneDialogue(lua_State* L)
        {
            NeedBody(L, "cutscene.dialogue", CUTSCENE);
            const int64_t id = CheckRange(L, 1, 0, 0xFFFF, "cutscene.dialogue");
            if (const std::optional<int64_t> count = HostOf(L).cutscene_dialogues; count && id >= *count)
            {
                // (API 15) An id past the archive's table
                return luaL_error(L, "cutscene.dialogue: no cutscene dialogue %I (dialogue/cutscene_dialogue.yaml has %I)",
                                  static_cast<LUAI_UACINT>(id), static_cast<LUAI_UACINT>(*count));
            }
            Ask(L, Request::Kind::DIALOGUE).value = id;
            return Yield(L, "cutscene.dialogue");
        }

        std::string CheckText(lua_State* L, int arg)
        {
            std::size_t length = 0;
            const char* text = luaL_checklstring(L, arg, &length);
            Charge(L, length / STRING_BYTES);
            return std::string(text, std::min<std::size_t>(length, 1024));
        }

        // cutscene.say(text [, {keep = true}]): text in the game's box (its {CODES}, the speaker and
        // voice as left), until it's answered; then the box closed, unless kept (API 15)
        int CutsceneSay(lua_State* L)
        {
            NeedBody(L, "cutscene.say", CUTSCENE);
            std::string text = CheckText(L, 1);
            bool keep = false;
            if (!lua_isnoneornil(L, 2))
            {
                luaL_checktype(L, 2, LUA_TTABLE);
                OnlyKeys(L, 2, {"keep"}, "cutscene.say");
                lua_getfield(L, 2, "keep");
                if (!lua_isnil(L, -1) && !lua_isboolean(L, -1))
                {
                    return luaL_error(L, "cutscene.say: keep is a boolean");
                }
                keep = lua_toboolean(L, -1) != 0;
                lua_pop(L, 1);
            }
            Request& request = Ask(L, Request::Kind::SAY);
            request.text = std::move(text);
            request.flag = keep;
            return Yield(L, "cutscene.say");
        }

        // cutscene.fade{out = "dark" | "white"} or {in = ...}: the steps' fade
        int CutsceneFade(lua_State* L)
        {
            NeedBody(L, "cutscene.fade", CUTSCENE);
            luaL_checktype(L, 1, LUA_TTABLE);
            OnlyKeys(L, 1, {"out", "in"}, "cutscene.fade");
            static const char* const shades[] = {"dark", "white", "black"};
            const auto out = Option(L, 1, "out", {"dark", "white", "black"}, "cutscene.fade");
            const auto in = Option(L, 1, "in", {"dark", "white", "black"}, "cutscene.fade");
            if (out.has_value() == in.has_value())
            {
                return luaL_error(L, "cutscene.fade takes {out = shade} or {in = shade} (shade \"dark\" or \"white\")");
            }
            Request& request = Ask(L, Request::Kind::FADE);
            request.text = shades[out ? *out : *in];
            request.flag = !out;
            return Yield(L, "cutscene.fade");
        }

        // cutscene.load_room{room =, original_room =, x =, y =, display =}: the room set (and the
        // original, and the player's cell), then the steps' load_room; the cutscene ends there,
        // abandoned (the caller's room is gone)
        int CutsceneLoadRoom(lua_State* L)
        {
            NeedBody(L, "cutscene.load_room", CUTSCENE);
            luaL_checktype(L, 1, LUA_TTABLE);
            OnlyKeys(L, 1, {"room", "original_room", "x", "y", "display"}, "cutscene.load_room");
            const auto room = Field(L, 1, "room", 0, 0x3FF, "cutscene.load_room");
            if (!room)
            {
                return luaL_error(L, "cutscene.load_room needs its room");
            }
            const auto original = Field(L, 1, "original_room", 0, 0x3FF, "cutscene.load_room");
            const auto x = Field(L, 1, "x", 0, 0xFF, "cutscene.load_room");
            const auto y = Field(L, 1, "y", 0, 0xFF, "cutscene.load_room");
            if (x.has_value() != y.has_value())
            {
                return luaL_error(L, "cutscene.load_room: give the cell's x and y together");
            }
            static const char* const displays[] = {"fade_in", "plain"};
            const int display = Option(L, 1, "display", {"fade_in", "plain"}, "cutscene.load_room").value_or(0);
            Request& request = Ask(L, Request::Kind::LOAD_ROOM);
            request.fields.emplace_back("room", *room);
            if (original)
            {
                request.fields.emplace_back("original_room", *original);
            }
            if (x)
            {
                request.fields.emplace_back("x", *x);
                request.fields.emplace_back("y", *y);
            }
            request.text = displays[display];
            return Yield(L, "cutscene.load_room");
        }

        // cutscene.run(id): another cutscene (steps or Lua), inline, then this one goes on
        int CutsceneRun(lua_State* L)
        {
            NeedBody(L, "cutscene.run", CUTSCENE);
            Ask(L, Request::Kind::RUN).value = CheckRange(L, 1, 0, 511, "cutscene.run");
            return Yield(L, "cutscene.run");
        }

        // cutscene.abandon(): the cutscene ends here, as the steps' abandon (the caller's record kept)
        int CutsceneAbandon(lua_State* L)
        {
            NeedBody(L, "cutscene.abandon", CUTSCENE);
            Ask(L, Request::Kind::END).flag = true;
            return Yield(L, "cutscene.abandon");
        }

        int CutsceneRedraw(lua_State* L)
        {
            NeedBody(L, "cutscene.redraw", CUTSCENE);
            HostOf(L).body_call->effects.push_back({Effect::Kind::REDRAW, 0, 0});
            return 0;
        }

        // cutscene.friday{current =, next =}: g_FridayAnimation1 and 2 (fridayanim.inc's values)
        int CutsceneFriday(lua_State* L)
        {
            NeedBody(L, "cutscene.friday", CUTSCENE);
            luaL_checktype(L, 1, LUA_TTABLE);
            OnlyKeys(L, 1, {"current", "next"}, "cutscene.friday");
            const auto current = Field(L, 1, "current", 0, 0xFF, "cutscene.friday");
            const auto next = Field(L, 1, "next", 0, 0xFF, "cutscene.friday");
            HostOf(L).body_call->effects.push_back({Effect::Kind::FRIDAY, current.value_or(-1), next.value_or(-1)});
            return 0;
        }

        // cutscene.swap_appearance(a, b): SwapSpriteAppearance on two entities now (API 16), as the
        // steps' swap_appearance; not the player (the steps refuse them too)
        int CutsceneSwapAppearance(lua_State* L)
        {
            NeedBody(L, "cutscene.swap_appearance", CUTSCENE);
            int bodies[2];
            for (int arg = 1; arg <= 2; ++arg)
            {
                bodies[arg - 1] = static_cast<const int32_t*>(luaL_checkudata(L, arg, "dds520.body"))[0];
                if (bodies[arg - 1] == world::PLAYER)
                {
                    return luaL_error(L, "cutscene.swap_appearance swaps two entities: not the player");
                }
                // The handle's room checked as its fields are (a handle from a room since left raises)
                lua_getfield(L, arg, "slot");
                lua_pop(L, 1);
            }
            NeedFeatures(L, "cutscene.swap_appearance", world::LUA_STATE).SwapAppearance(bodies[0], bodies[1]);
            return 0;
        }

        // cutscene.start(id): queued for the next frame's ACTION point (any call with a world)
        int CutsceneStart(lua_State* L)
        {
            NeedWorld(L, "cutscene.start");
            const int64_t id = CheckRange(L, 1, 0, 511, "cutscene.start");
            HostOf(L).started_cutscenes.push_back(id);
            return 0;
        }

        // cutscene.self (the caller's handle, nil off the behaviour path), cutscene.running (the
        // cutscene running, or nil)
        int CutsceneIndex(lua_State* L)
        {
            ScriptHost::Impl& host = HostOf(L);
            const std::string_view key = lua_type(L, 2) == LUA_TSTRING ? std::string_view(lua_tostring(L, 2)) : std::string_view();
            if (key == "self")
            {
                if (host.body && host.body->info.kind == Kind::CUTSCENE && host.body->info.self && host.world)
                {
                    PushBody(L, *host.body->info.self);
                    return 1;
                }
                lua_pushnil(L);
                return 1;
            }
            if (key == "running")
            {
                if (host.running_cutscene)
                {
                    lua_pushinteger(L, *host.running_cutscene);
                }
                else
                {
                    lua_pushnil(L);
                }
                return 1;
            }
            lua_pushnil(L);
            return 1;
        }
    }

    void OpenBodies(lua_State* L)
    {
        lua_pushglobaltable(L);
        const luaL_Reg cutscene[] = {{"wait", Guarded<Wait>},
                                     {"wait_until", Guarded<WaitUntil>},
                                     {"dialogue", Guarded<CutsceneDialogue>},
                                     {"say", Guarded<CutsceneSay>},
                                     {"fade", Guarded<CutsceneFade>},
                                     {"load_room", Guarded<CutsceneLoadRoom>},
                                     {"run", Guarded<CutsceneRun>},
                                     {"abandon", Guarded<CutsceneAbandon>},
                                     {"redraw", Guarded<CutsceneRedraw>},
                                     {"friday", Guarded<CutsceneFriday>},
                                     {"swap_appearance", Guarded<CutsceneSwapAppearance>},
                                     {"start", Guarded<CutsceneStart>},
                                     {nullptr, nullptr}};
        luaL_newlib(L, cutscene);
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, Guarded<CutsceneIndex>);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, -2);
        lua_setfield(L, -2, "cutscene");
        lua_pop(L, 1);
    }
}
