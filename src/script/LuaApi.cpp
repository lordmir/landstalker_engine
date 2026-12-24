// API 2 (docs/lua_api.md): the player and the room's entities as handles, the story (flags, items,
// gold, health, the room, chests, rooms visited, the equipment), the scripts' declared values,
// sounds, the game's random numbers, the hooks (events) and the engine's own facts, all read and
// written through world::World

#include "Binding.h"

#include <array>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace script
{
    namespace
    {
        constexpr const char* BODY = "dds520.body";
        constexpr const char* GAME = "dds520.game";
        constexpr const char* VARS = "dds520.vars";
        // Registry keys: the player's handle (the global's)
        constexpr const char* PLAYER_HANDLE = "dds520.player";

        constexpr std::array<const char*, 4> FACINGS = {"NE", "SE", "SW", "NW"};

        // A handle: the body, and the serial of the room it was made in (0: the player's, or a
        // world without serials). A room's entity handles are its own: once it is left they raise.
        struct Handle
        {
            int32_t body = 0;
            uint32_t serial = 0;
        };

        // The world's room serial (0 if it keeps none)
        uint32_t RoomSerial(const world::World& world)
        {
            if (!(world.Available() & world::LUA_STATE))
            {
                return 0;
            }
            return static_cast<uint32_t>(world.Read(world::Story::ROOM_SERIAL));
        }

        const Handle& CheckHandle(lua_State* L, int index)
        {
            return *static_cast<const Handle*>(luaL_checkudata(L, index, BODY));
        }

        int CheckBody(lua_State* L, int index)
        {
            const Handle& handle = CheckHandle(L, index);
            ScriptHost::Impl& host = HostOf(L);
            if (handle.body != world::PLAYER && host.world && handle.serial != RoomSerial(*host.world))
            {
                luaL_error(L, "entity(%d) is a handle from a room since left: a room's entity handles are its own",
                           static_cast<int>(handle.body));
            }
            return handle.body;
        }

        std::string BodyName(int body)
        {
            return body == world::PLAYER ? std::string("player") : "entity(" + std::to_string(body) + ")";
        }

        // The names a body has, for suggestions
        std::vector<std::string_view> BodyNames(bool player)
        {
            std::vector<std::string_view> names;
            for (const world::FieldInfo& info : world::Fields())
            {
                if (player ? info.player : info.entity)
                {
                    names.push_back(info.name);
                }
            }
            if (!player)
            {
                names.push_back("slot");
                names.push_back("hide");
                names.push_back("type_name");
                names.push_back("behaviour_word");
                names.push_back("end_list");
                names.push_back("retype");
            }
            return names;
        }

        [[noreturn]] void NoField(lua_State* L, int body, std::string_view key_view)
        {
            const std::string key = Shown(key_view);
            const bool player = body == world::PLAYER;
            const world::FieldInfo* info = world::FindField(key_view);
            if (info && player && info->entity)
            {
                luaL_error(L, "'%s' is an entity's field, not the player's", key.c_str());
            }
            if (info && !player && info->player)
            {
                luaL_error(L, "'%s' is the player's field, not an entity's", key.c_str());
            }
            if ((key_view == "slot" || key_view == "hide") && player)
            {
                luaL_error(L, "the player has no '%s': an entity has", key.c_str());
            }
            const std::string suggestion = Suggest(key_view, BodyNames(player));
            luaL_error(L, "%s has no field '%s'%s", player ? "the player" : "an entity", key.c_str(),
                       suggestion.empty() ? "" : (" (did you mean '" + suggestion + "'?)").c_str());
            std::abort(); // luaL_error doesn't return
        }

        int Hide(lua_State* L)
        {
            const int body = CheckBody(L, 1);
            luaL_argcheck(L, body != world::PLAYER, 1, "the player can't be hidden: an entity can");
            NeedWorld(L, "entity:hide").Hide(body);
            return 0;
        }

        // API 3: the world, if it is over the room's spawn records (World::Spawning: room_spawn, a
        // room action's lua:); else what was written raises, naming it
        world::World& NeedSpawning(lua_State* L, const std::string& what)
        {
            world::World& world = NeedWorld(L, what.c_str());
            if (!world.Spawning())
            {
                luaL_error(L, "%s is set only as the room's entities spawn (room_spawn, or a room action's lua:)", what.c_str());
            }
            return world;
        }

        // An entity's fields only a spawn-time write sets (World::WriteSpawn), by their Lua names
        struct SpawnName
        {
            std::string_view name;
            world::SpawnField field;
        };
        constexpr std::array<SpawnName, 6> SPAWN_FIELDS = {{
            {"x", world::SpawnField::X},
            {"y", world::SpawnField::Y},
            {"z", world::SpawnField::Z},
            {"hidden", world::SpawnField::HIDDEN},
            {"parked", world::SpawnField::PARKED_X},
            {"behaviour_word", world::SpawnField::BEHAVIOUR_WORD},
        }};

        // entity.<field> = value at spawn (SPAWN_FIELDS): x, y a byte; z, behaviour_word a word;
        // hidden a boolean; parked "x" alone (the X byte $7F: move.b #$7F)
        int WriteSpawnField(lua_State* L, int body, const SpawnName& spawn)
        {
            const std::string what = "entity." + std::string(spawn.name);
            world::World& world = NeedSpawning(L, what);
            int64_t value = 0;
            switch (spawn.field)
            {
            case world::SpawnField::HIDDEN:
                if (!lua_isboolean(L, 3))
                {
                    return luaL_error(L, "%s is set to true or false, not %s", what.c_str(), Shown(ToString(L, 3)).c_str());
                }
                value = lua_toboolean(L, 3) ? 1 : 0;
                break;
            case world::SpawnField::PARKED_X:
                if (lua_type(L, 3) != LUA_TSTRING || std::strcmp(lua_tostring(L, 3), "x") != 0)
                {
                    return luaL_error(L, "%s is set to \"x\" alone (its X byte $7F), not %s", what.c_str(),
                                      Shown(ToString(L, 3)).c_str());
                }
                break;
            default:
            {
                const lua_Integer maximum = spawn.field == world::SpawnField::X || spawn.field == world::SpawnField::Y ? 0xFF : 0xFFFF;
                if (!lua_isinteger(L, 3) || lua_tointeger(L, 3) < 0 || lua_tointeger(L, 3) > maximum)
                {
                    return luaL_error(L, "%s is set to an integer 0-%d, not %s", what.c_str(), static_cast<int>(maximum),
                                      Shown(ToString(L, 3)).c_str());
                }
                value = lua_tointeger(L, 3);
                break;
            }
            }
            world.WriteSpawn(body, spawn.field, value);
            return 0;
        }

        // e:end_list(): the room's entity list ends at e (X:Y $FFFF), as a room action's end_list
        int EndList(lua_State* L)
        {
            const int body = CheckBody(L, 1);
            luaL_argcheck(L, body != world::PLAYER, 1, "the player doesn't end the list: an entity does");
            NeedSpawning(L, "entity:end_list").WriteSpawn(body, world::SpawnField::END_LIST, 0);
            return 0;
        }

        // e:retype{type =, graphic =, palette =, height =, rotation_and_size =}: as a room action's
        // retype (palette 0-3, 3 if not given; the others required, each a byte)
        int Retype(lua_State* L)
        {
            const int body = CheckBody(L, 1);
            luaL_argcheck(L, body != world::PLAYER, 1, "the player isn't retyped: an entity is");
            luaL_checktype(L, 2, LUA_TTABLE);
            world::World& world = NeedSpawning(L, "entity:retype");
            static constexpr std::array<const char*, 5> keys = {"type", "graphic", "palette", "height", "rotation_and_size"};
            lua_pushnil(L);
            while (lua_next(L, 2) != 0)
            {
                Charge(L, 1);
                lua_pop(L, 1);
                bool known = false;
                for (const char* key : keys)
                {
                    known = known || (lua_type(L, -1) == LUA_TSTRING && std::strcmp(lua_tostring(L, -1), key) == 0);
                }
                if (!known)
                {
                    return luaL_error(L, "entity:retype has no %s (type, graphic, palette, height, rotation_and_size)",
                                      Shown(ToString(L, -1)).c_str());
                }
            }
            int64_t values[keys.size()] = {};
            for (std::size_t n = 0; n < keys.size(); ++n)
            {
                const bool palette = n == 2;
                const lua_Integer maximum = palette ? 3 : 0xFF;
                lua_getfield(L, 2, keys[n]);
                if (lua_isnil(L, -1) && palette)
                {
                    values[n] = 3; // the game's: ori.b #TSBF_PALETTE
                }
                else if (!lua_isinteger(L, -1) || lua_tointeger(L, -1) < 0 || lua_tointeger(L, -1) > maximum)
                {
                    return luaL_error(L, "entity:retype's %s is an integer 0-%d, not %s", keys[n], static_cast<int>(maximum),
                                      Shown(ToString(L, -1)).c_str());
                }
                else
                {
                    values[n] = lua_tointeger(L, -1);
                }
                lua_pop(L, 1);
            }
            world.Retype(body, world::SpawnRetype{values[0], values[1], values[2], values[3], values[4]});
            return 0;
        }

        int BodyIndex(lua_State* L)
        {
            const int body = CheckBody(L, 1);
            const std::string_view key = CheckName(L, 2);
            if (body != world::PLAYER && key == "slot")
            {
                lua_pushinteger(L, body);
                return 1;
            }
            if (body != world::PLAYER && key == "hide")
            {
                lua_pushcfunction(L, Guarded<Hide>);
                return 1;
            }
            if (body != world::PLAYER && key == "end_list")
            {
                lua_pushcfunction(L, Guarded<EndList>);
                return 1;
            }
            if (body != world::PLAYER && key == "retype")
            {
                lua_pushcfunction(L, Guarded<Retype>);
                return 1;
            }
            if (body != world::PLAYER && key == "behaviour_word")
            {
                return luaL_error(L, "entity.behaviour_word is set (as the room's entities spawn), not read");
            }
            if (body != world::PLAYER && key == "type_name")
            {
                world::World& world = NeedWorld(L, "entity.type_name");
                const std::string name = world.TypeName(static_cast<int>(world.Read(body, world::Field::TYPE)));
                lua_pushlstring(L, name.data(), name.size());
                return 1;
            }
            const world::FieldInfo* info = world::FindField(key);
            if (!info || !(body == world::PLAYER ? info->player : info->entity))
            {
                NoField(L, body, key);
            }
            const std::string what = (body == world::PLAYER ? "player." : "entity.") + std::string(key);
            world::World& world = NeedFeatures(L, what.c_str(), info->needs);
            if (body != world::PLAYER && world.Spawning() &&
                (info->field == world::Field::FLOOR || info->field == world::Field::ON_FLOOR ||
                 info->field == world::Field::GROUND_TYPE || info->field == world::Field::HITBOX_Z_END_LOW ||
                 info->field == world::Field::SPEED))
            {
                return luaL_error(L, "%s isn't set until the room's entities are placed (read it at room_load)", what.c_str());
            }
            const int64_t value = world.Read(body, info->field);
            switch (info->kind)
            {
            case world::Kind::INT:
                lua_pushinteger(L, value);
                break;
            case world::Kind::BOOL:
                lua_pushboolean(L, value != 0);
                break;
            case world::Kind::FACING:
                lua_pushstring(L, FACINGS[static_cast<std::size_t>(value & 3)]);
                break;
            case world::Kind::PARKED:
                if (value == world::PARKED_NO)
                {
                    lua_pushboolean(L, 0);
                }
                else
                {
                    lua_pushstring(L, value == world::PARKED_XY ? "xy" : "x");
                }
                break;
            case world::Kind::BODY:
                if (value == world::NOBODY || (value >= 0 && value >= world.EntityCount()))
                {
                    lua_pushnil(L);
                }
                else
                {
                    PushBody(L, static_cast<int>(value));
                }
                break;
            }
            return 1;
        }

        int BodyNewIndex(lua_State* L)
        {
            const int body = CheckBody(L, 1);
            const std::string_view key = CheckName(L, 2);
            for (const SpawnName& spawn : SPAWN_FIELDS)
            {
                if (body != world::PLAYER && key == spawn.name)
                {
                    return WriteSpawnField(L, body, spawn);
                }
            }
            const world::FieldInfo* info = world::FindField(key);
            if (!info || !(body == world::PLAYER ? info->player : info->entity))
            {
                NoField(L, body, key);
            }
            const char* body_name = body == world::PLAYER ? "player" : "entity";
            if (!info->writable && !info->lua_writable)
            {
                return luaL_error(L, "%s.%s can't be set (docs/lua_api.md lists the fields scripts set)", body_name,
                                  std::string(key).c_str());
            }
            const std::string what = std::string(body_name) + "." + std::string(key);
            const uint32_t needs = info->needs | (info->writable ? 0u : uint32_t{world::LUA_STATE});
            int64_t value = 0;
            switch (info->kind)
            {
            case world::Kind::BOOL:
                if (!lua_isboolean(L, 3))
                {
                    return luaL_error(L, "%s is set to true or false, not %s", what.c_str(), Shown(ToString(L, 3)).c_str());
                }
                value = lua_toboolean(L, 3) ? 1 : 0;
                break;
            case world::Kind::FACING:
            {
                const char* text = lua_tostring(L, 3);
                value = -1;
                for (std::size_t n = 0; text && lua_type(L, 3) == LUA_TSTRING && n < FACINGS.size(); ++n)
                {
                    if (std::strcmp(text, FACINGS[n]) == 0)
                    {
                        value = static_cast<int64_t>(n);
                    }
                }
                if (value < 0)
                {
                    return luaL_error(L, "%s is set to \"NE\", \"SE\", \"SW\" or \"NW\", not %s", what.c_str(),
                                      Shown(ToString(L, 3)).c_str());
                }
                break;
            }
            default:
                if (!lua_isinteger(L, 3) || lua_tointeger(L, 3) < 0 || lua_tointeger(L, 3) > 0xFF)
                {
                    return luaL_error(L, "%s is set to an integer 0-255, not %s", what.c_str(), Shown(ToString(L, 3)).c_str());
                }
                value = lua_tointeger(L, 3);
                break;
            }
            NeedFeatures(L, what.c_str(), needs).Write(body, info->field, value);
            return 0;
        }

        int BodyEq(lua_State* L)
        {
            const Handle& a = CheckHandle(L, 1);
            const Handle& b = CheckHandle(L, 2);
            lua_pushboolean(L, a.body == b.body && a.serial == b.serial);
            return 1;
        }

        int BodyToString(lua_State* L)
        {
            const int body = CheckHandle(L, 1).body;
            ScriptHost::Impl& host = HostOf(L);
            lua_pushstring(L, host.world ? host.world->Describe(body).c_str() : BodyName(body).c_str());
            return 1;
        }

        int Entity(lua_State* L)
        {
            const lua_Integer k = luaL_checkinteger(L, 1);
            if (k < 0)
            {
                return luaL_error(L, "entity(%I): the room's entities count from 0", static_cast<LUAI_UACINT>(k));
            }
            world::World& world = NeedWorld(L, "entity");
            if (k >= world.EntityCount())
            {
                lua_pushnil(L);
                return 1;
            }
            PushBody(L, static_cast<int>(k));
            return 1;
        }

        int EntityCount(lua_State* L)
        {
            lua_pushinteger(L, NeedWorld(L, "entity_count").EntityCount());
            return 1;
        }

        int NextEntity(lua_State* L)
        {
            const lua_Integer k = lua_tointeger(L, lua_upvalueindex(1));
            world::World& world = NeedWorld(L, "entities");
            if (k >= world.EntityCount())
            {
                lua_pushnil(L);
                return 1;
            }
            lua_pushinteger(L, k + 1);
            lua_replace(L, lua_upvalueindex(1));
            PushBody(L, static_cast<int>(k));
            return 1;
        }

        int Entities(lua_State* L)
        {
            NeedWorld(L, "entities");
            lua_pushinteger(L, 0);
            lua_pushcclosure(L, Guarded<NextEntity>, 1);
            return 1;
        }

        // A flag's id: a number below the game's count, or a name of state/flag_names.yaml
        uint32_t FlagId(lua_State* L, world::World& world)
        {
            if (lua_type(L, 1) == LUA_TSTRING)
            {
                const std::string_view name = CheckName(L, 1);
                const auto& names = HostOf(L).library->flag_names;
                const auto found = names.find(name);
                if (found == names.end())
                {
                    std::vector<std::string_view> all;
                    for (const auto& [known, id] : names)
                    {
                        all.push_back(known);
                    }
                    const std::string suggestion = Suggest(name, all);
                    luaL_error(L, "no flag named '%s'%s", Shown(name).c_str(),
                               suggestion.empty() ? " (state/flag_names.yaml)" : (" (did you mean '" + suggestion + "'?)").c_str());
                }
                return found->second;
            }
            const lua_Integer id = luaL_checkinteger(L, 1);
            if (id < 0 || static_cast<uint64_t>(id) >= world.FlagCount())
            {
                luaL_error(L, "flag %I is past the game's %d flags", static_cast<LUAI_UACINT>(id),
                           static_cast<int>(world.FlagCount()));
            }
            return static_cast<uint32_t>(id);
        }

        int Flag(lua_State* L)
        {
            world::World& world = NeedFeatures(L, "flag", world::GAME_STATE);
            lua_pushboolean(L, world.Flag(FlagId(L, world)));
            return 1;
        }

        int SetFlag(lua_State* L)
        {
            world::World& world = NeedFeatures(L, "set_flag", world::GAME_STATE);
            world.SetFlag(FlagId(L, world), true);
            return 0;
        }

        int ClearFlag(lua_State* L)
        {
            world::World& world = NeedFeatures(L, "clear_flag", world::GAME_STATE);
            world.SetFlag(FlagId(L, world), false);
            return 0;
        }

        uint16_t ItemId(lua_State* L, world::World& world)
        {
            const lua_Integer id = luaL_checkinteger(L, 1);
            if (id < 0 || static_cast<uint64_t>(id) >= world.ItemLimit())
            {
                luaL_error(L, "item %I is past the game's %d items", static_cast<LUAI_UACINT>(id),
                           static_cast<int>(world.ItemLimit()));
            }
            return static_cast<uint16_t>(id);
        }

        int ItemCount(lua_State* L)
        {
            world::World& world = NeedFeatures(L, "item_count", world::GAME_STATE);
            lua_pushinteger(L, world.ItemCount(ItemId(L, world)));
            return 1;
        }

        int ItemCarried(lua_State* L)
        {
            world::World& world = NeedFeatures(L, "item_carried", world::GAME_STATE);
            lua_pushboolean(L, world.ItemCarried(ItemId(L, world)));
            return 1;
        }

        struct StoryName
        {
            std::string_view name;
            world::Story story;
            uint32_t needs;
            int64_t maximum; // writable up to it (0: read-only)
            bool at_spawn = false; // written only as the room's entities spawn (World::Spawning)
        };
        constexpr std::array<StoryName, 11> STORY = {{
            {"gold", world::Story::GOLD, world::GAME_STATE, 0xFFFF},
            {"health", world::Story::HEALTH, world::GAME_STATE, 0xFFFF},
            {"max_health", world::Story::MAX_HEALTH, world::GAME_STATE, 0xFFFF},
            {"room", world::Story::ROOM, 0, 0},
            {"status", world::Story::STATUS, world::GAME_STATE | world::LUA_STATE, 0xFF},
            {"frames", world::Story::PLAY_FRAMES, world::GAME_STATE | world::LUA_STATE, 0},
            {"sword_charge", world::Story::SWORD_CHARGE, world::GAME_STATE | world::LUA_STATE, 0},
            {"room_serial", world::Story::ROOM_SERIAL, world::LUA_STATE, 0},
            // API 3
            {"original_room", world::Story::ORIGINAL_ROOM, world::GAME_STATE | world::LUA_STATE, 0},
            {"music", world::Story::MUSIC, world::LUA_STATE, 0},
            {"playback", world::Story::PLAYBACK, world::PLAYBACK, 0xFFFF, true},
        }};

        const StoryName& CheckStory(lua_State* L)
        {
            const std::string_view key = CheckName(L, 2);
            std::vector<std::string_view> names;
            for (const StoryName& entry : STORY)
            {
                if (entry.name == key)
                {
                    return entry;
                }
                names.push_back(entry.name);
            }
            const std::string suggestion = Suggest(key, names);
            luaL_error(L, "game has no '%s'%s", Shown(key).c_str(),
                       suggestion.empty() ? " (gold, health, max_health, room, status, frames, sword_charge, room_serial, "
                                            "original_room, music, playback)"
                                          : (" (did you mean '" + suggestion + "'?)").c_str());
            std::abort();
        }

        int GameIndex(lua_State* L)
        {
            const StoryName& entry = CheckStory(L);
            const std::string what = "game." + std::string(entry.name);
            lua_pushinteger(L, NeedFeatures(L, what.c_str(), entry.needs).Read(entry.story));
            return 1;
        }

        int GameNewIndex(lua_State* L)
        {
            const StoryName& entry = CheckStory(L);
            const std::string what = "game." + std::string(entry.name);
            if (entry.maximum == 0)
            {
                return luaL_error(L, "%s can't be set", what.c_str());
            }
            if (entry.at_spawn)
            {
                NeedSpawning(L, what);
            }
            if (!lua_isinteger(L, 3) || lua_tointeger(L, 3) < 0 || lua_tointeger(L, 3) > entry.maximum)
            {
                return luaL_error(L, "%s is set to an integer 0-%d, not %s", what.c_str(), static_cast<int>(entry.maximum),
                                  Shown(ToString(L, 3)).c_str());
            }
            NeedFeatures(L, what.c_str(), entry.needs | (entry.at_spawn ? 0u : uint32_t{world::LUA_STATE}))
                .Write(entry.story, lua_tointeger(L, 3));
            return 0;
        }

        // chest(id), set_chest(id, opened), room_visited(id), set_room_visited(id, visited)
        uint32_t CountedId(lua_State* L, const char* what, uint32_t count)
        {
            const lua_Integer id = luaL_checkinteger(L, 1);
            if (id < 0 || static_cast<uint64_t>(id) >= count)
            {
                luaL_error(L, "%s %I is past the game's %d", what, static_cast<LUAI_UACINT>(id), static_cast<int>(count));
            }
            return static_cast<uint32_t>(id);
        }

        int Chest(lua_State* L)
        {
            world::World& world = NeedFeatures(L, "chest", world::GAME_STATE | world::LUA_STATE);
            lua_pushboolean(L, world.Chest(CountedId(L, "chest", world.ChestCount())));
            return 1;
        }

        int SetChest(lua_State* L)
        {
            world::World& world = NeedFeatures(L, "set_chest", world::GAME_STATE | world::LUA_STATE);
            const uint32_t id = CountedId(L, "chest", world.ChestCount());
            luaL_checktype(L, 2, LUA_TBOOLEAN);
            world.SetChest(id, lua_toboolean(L, 2));
            return 0;
        }

        int RoomVisited(lua_State* L)
        {
            world::World& world = NeedFeatures(L, "room_visited", world::GAME_STATE | world::LUA_STATE);
            lua_pushboolean(L, world.RoomVisited(CountedId(L, "room", world.RoomCount())));
            return 1;
        }

        int SetRoomVisited(lua_State* L)
        {
            world::World& world = NeedFeatures(L, "set_room_visited", world::GAME_STATE | world::LUA_STATE);
            const uint32_t id = CountedId(L, "room", world.RoomCount());
            luaL_checktype(L, 2, LUA_TBOOLEAN);
            world.SetRoomVisited(id, lua_toboolean(L, 2));
            return 0;
        }

        uint16_t ItemId(lua_State* L, world::World& world);

        int GiveItem(lua_State* L)
        {
            world::World& world = NeedFeatures(L, "give_item", world::GAME_STATE | world::LUA_STATE);
            world.GiveItem(ItemId(L, world));
            return 0;
        }

        int TakeItem(lua_State* L)
        {
            world::World& world = NeedFeatures(L, "take_item", world::GAME_STATE | world::LUA_STATE);
            lua_pushboolean(L, world.TakeItem(ItemId(L, world)));
            return 1;
        }

        int Equipped(lua_State* L)
        {
            static const char* const slots[] = {"sword", "armour", "boots", "ring", nullptr};
            const int slot = luaL_checkoption(L, 1, nullptr, slots);
            const auto item = NeedFeatures(L, "equipped", world::GAME_STATE | world::LUA_STATE).Equipped(slot);
            if (item)
            {
                lua_pushinteger(L, *item);
            }
            else
            {
                lua_pushnil(L);
            }
            return 1;
        }

        const ScriptLibrary::Variable& CheckVariable(lua_State* L)
        {
            const std::string_view name = CheckName(L, 2);
            const ScriptLibrary& library = *HostOf(L).library;
            const ScriptLibrary::Variable* variable = library.FindVariable(name);
            if (!variable)
            {
                std::vector<std::string_view> names;
                for (const auto& known : library.variables)
                {
                    names.push_back(known.name);
                }
                const std::string suggestion = Suggest(name, names);
                luaL_error(L, "no variable '%s'%s", Shown(name).c_str(),
                           suggestion.empty() ? " (lua.yaml variables declares them)"
                                              : (" (did you mean '" + suggestion + "'?)").c_str());
            }
            return *variable;
        }

        void PushVariable(lua_State* L, const ScriptLibrary::Variable& variable, int64_t value)
        {
            switch (variable.type)
            {
            case ScriptLibrary::Variable::Type::BOOL:
                lua_pushboolean(L, value != 0);
                break;
            case ScriptLibrary::Variable::Type::F64:
                lua_pushnumber(L, static_cast<lua_Number>(BitsFloat(value)));
                break;
            default:
                lua_pushinteger(L, value);
                break;
            }
        }

        int VarsIndex(lua_State* L)
        {
            const ScriptLibrary::Variable& variable = CheckVariable(L);
            const std::string what = "vars." + variable.name;
            world::World& world = NeedFeatures(L, what.c_str(), world::MEMORY);
            const int64_t value = world.Value(variable.lifetime, VariableKey(variable.name)).value_or(variable.initial);
            PushVariable(L, variable, value);
            return 1;
        }

        // pairs(vars): each declared variable, in lua.yaml's order, and its value
        int NextVariable(lua_State* L)
        {
            const ScriptLibrary& library = *HostOf(L).library;
            const lua_Integer n = lua_tointeger(L, lua_upvalueindex(1));
            if (n >= static_cast<lua_Integer>(library.variables.size()))
            {
                lua_pushnil(L);
                return 1;
            }
            lua_pushinteger(L, n + 1);
            lua_replace(L, lua_upvalueindex(1));
            const ScriptLibrary::Variable& variable = library.variables[static_cast<std::size_t>(n)];
            const std::string what = "vars." + variable.name;
            world::World& world = NeedFeatures(L, what.c_str(), world::MEMORY);
            lua_pushstring(L, variable.name.c_str());
            PushVariable(L, variable, world.Value(variable.lifetime, VariableKey(variable.name)).value_or(variable.initial));
            return 2;
        }

        int VarsPairs(lua_State* L)
        {
            lua_pushinteger(L, 0);
            lua_pushcclosure(L, Guarded<NextVariable>, 1);
            return 1;
        }

        int VarsNewIndex(lua_State* L)
        {
            const ScriptLibrary::Variable& variable = CheckVariable(L);
            const std::string what = "vars." + variable.name;
            int64_t value = 0;
            if (variable.type == ScriptLibrary::Variable::Type::BOOL)
            {
                if (!lua_isboolean(L, 3))
                {
                    return luaL_error(L, "%s is a bool: set it to true or false, not %s", what.c_str(), Shown(ToString(L, 3)).c_str());
                }
                value = lua_toboolean(L, 3) ? 1 : 0;
            }
            else if (variable.type == ScriptLibrary::Variable::Type::F64)
            {
                if (lua_type(L, 3) != LUA_TNUMBER)
                {
                    return luaL_error(L, "%s is an f64: set it to a number, not %s", what.c_str(), Shown(ToString(L, 3)).c_str());
                }
                value = FloatBits(static_cast<double>(lua_tonumber(L, 3)));
            }
            else
            {
                // An integer, or a float with an exact integer value (2.0), as Lua's own integer
                // arguments take; not a string
                int exact = 0;
                const lua_Integer integer = lua_type(L, 3) == LUA_TNUMBER ? lua_tointegerx(L, 3, &exact) : 0;
                if (!exact)
                {
                    return luaL_error(L, "%s is a %s: set it to an integer, not %s", what.c_str(),
                                      std::string(TypeName(variable.type)).c_str(), Shown(ToString(L, 3)).c_str());
                }
                value = integer;
                int64_t minimum = 0;
                int64_t maximum = 0;
                TypeRange(variable.type, minimum, maximum);
                if (value < minimum || value > maximum)
                {
                    return luaL_error(L, "%s = %I is outside a %s's range, %I to %I (values never wrap)", what.c_str(),
                                      static_cast<LUAI_UACINT>(value), std::string(TypeName(variable.type)).c_str(),
                                      static_cast<LUAI_UACINT>(minimum), static_cast<LUAI_UACINT>(maximum));
                }
            }
            NeedFeatures(L, what.c_str(), world::MEMORY).SetValue(variable.lifetime, VariableKey(variable.name), value);
            return 0;
        }

        int Sound(lua_State* L)
        {
            const lua_Integer id = luaL_checkinteger(L, 1);
            luaL_argcheck(L, id >= 0 && id <= 0xFF, 1, "a sound is 0-255 (trap #0's byte)");
            NeedWorld(L, "sound").Sound(static_cast<uint8_t>(id));
            return 0;
        }

        int Random(lua_State* L)
        {
            const lua_Integer range = luaL_checkinteger(L, 1);
            luaL_argcheck(L, range >= 1 && range <= 0xFFFF, 1, "a range is 1-65535 (the game's random numbers)");
            lua_pushinteger(L, NeedWorld(L, "random").Random(static_cast<int>(range)));
            return 1;
        }

        // events.on(name, fn): fn runs at each of the hook's dispatches (docs/lua_api.md, Hooks), in
        // the order registered; events.off(name, fn): no longer (true if it was registered)
        std::string_view CheckHook(lua_State* L)
        {
            const std::string_view name = CheckName(L, 1);
            for (const std::string_view hook : HOOK_NAMES)
            {
                if (hook == name)
                {
                    return hook;
                }
            }
            const std::string suggestion = Suggest(name, HOOK_NAMES);
            luaL_error(L, "no hook '%s'%s", Shown(name).c_str(),
                       suggestion.empty() ? (" (" + std::string(HOOK_LIST) + ")").c_str()
                                          : (" (did you mean '" + suggestion + "'?)").c_str());
            std::abort();
        }

        int EventsOn(lua_State* L)
        {
            const std::string_view hook = CheckHook(L);
            luaL_checktype(L, 2, LUA_TFUNCTION);
            PushHooks(L, hook);
            const lua_Integer size = static_cast<lua_Integer>(lua_rawlen(L, -1));
            Charge(L, static_cast<uint64_t>(size));
            for (lua_Integer n = 1; n <= size; ++n)
            {
                lua_rawgeti(L, -1, n);
                const bool same = lua_rawequal(L, -1, 2);
                lua_pop(L, 1);
                if (same)
                {
                    return 0; // once each
                }
            }
            lua_pushvalue(L, 2);
            lua_rawseti(L, -2, size + 1);
            return 0;
        }

        int EventsOff(lua_State* L)
        {
            const std::string_view hook = CheckHook(L);
            luaL_checktype(L, 2, LUA_TFUNCTION);
            PushHooks(L, hook);
            const lua_Integer size = static_cast<lua_Integer>(lua_rawlen(L, -1));
            Charge(L, static_cast<uint64_t>(size));
            for (lua_Integer n = 1; n <= size; ++n)
            {
                lua_rawgeti(L, -1, n);
                const bool same = lua_rawequal(L, -1, 2);
                lua_pop(L, 1);
                if (same)
                {
                    for (lua_Integer m = n; m < size; ++m)
                    {
                        lua_rawgeti(L, -1, m + 1);
                        lua_rawseti(L, -2, m);
                    }
                    lua_pushnil(L);
                    lua_rawseti(L, -2, size);
                    lua_pushboolean(L, 1);
                    return 1;
                }
            }
            lua_pushboolean(L, 0);
            return 1;
        }

        int Has(lua_State* L)
        {
            const std::string_view name = CheckName(L, 1);
            const uint32_t feature = world::FindFeature(name);
            if (!feature)
            {
                return luaL_error(L, "engine.has: no feature '%s' (%s)", Shown(name).c_str(),
                                  world::FeatureNames(world::ALL_FEATURES).c_str());
            }
            lua_pushboolean(L, (NeedWorld(L, "engine.has").Available() & feature) != 0);
            return 1;
        }

        void NewMetatable(lua_State* L, const char* name, const luaL_Reg* functions)
        {
            luaL_newmetatable(L, name);
            luaL_setfuncs(L, functions, 0);
            lua_pushboolean(L, 0);
            lua_setfield(L, -2, "__metatable");
            lua_pop(L, 1);
        }

        int NamedToString(lua_State* L)
        {
            lua_pushstring(L, lua_tostring(L, lua_upvalueindex(1)));
            return 1;
        }

        // A global that is a userdata of the metatable name, shown as text
        void PushObject(lua_State* L, const char* metatable, const char* text)
        {
            lua_newuserdatauv(L, 0, 0);
            luaL_setmetatable(L, metatable);
            luaL_getmetatable(L, metatable);
            lua_pushstring(L, text);
            lua_pushcclosure(L, NamedToString, 1);
            lua_setfield(L, -2, "__tostring");
            lua_pop(L, 1);
        }
    }

    std::string_view CheckName(lua_State* L, int arg)
    {
        std::size_t length = 0;
        const char* text = luaL_checklstring(L, arg, &length);
        Charge(L, length / STRING_BYTES);
        return std::string_view(text, length);
    }

    std::string Shown(std::string_view name)
    {
        return name.size() <= MAX_NAME ? std::string(name)
                                       : std::string(name.substr(0, MAX_NAME)) + "... (" + std::to_string(name.size()) + " bytes)";
    }

    world::World& NeedWorld(lua_State* L, const char* what)
    {
        ScriptHost::Impl& host = HostOf(L);
        if (!host.world)
        {
            luaL_error(L, "%s isn't available while %s loads: use it inside a function (or a hook: events.on)", what,
                   host.loading.c_str());
        }
        return *host.world;
    }

    world::World& NeedFeatures(lua_State* L, const char* what, uint32_t needs)
    {
        world::World& world = NeedWorld(L, what);
        if (const uint32_t missing = needs & ~world.Available())
        {
            RaiseUnsupported(L, what, missing);
        }
        return world;
    }

    void RaiseUnsupported(lua_State* L, const std::string& what, uint32_t missing)
    {
        ScriptHost::Impl& host = HostOf(L);
        host.missing |= missing;
        // Where the script read it (the calling Lua function's line), as luaL_error has it
        luaL_where(L, 1);
        std::string message = lua_tostring(L, -1);
        lua_pop(L, 1);
        message += "reads " + what + ", which this engine doesn't keep yet (" + world::FeatureNames(missing) + ")";
        RaiseAbort(L, Abort::UNSUPPORTED, ReadablePosition(message));
    }

    void PushBody(lua_State* L, int body)
    {
        if (body == world::PLAYER)
        {
            lua_getfield(L, LUA_REGISTRYINDEX, PLAYER_HANDLE);
            return;
        }
        // The room's handles, one per entity (the same object each call in the room): the cache
        // starts afresh in each room
        ScriptHost::Impl& host = HostOf(L);
        const uint32_t serial = host.world ? RoomSerial(*host.world) : 0;
        if (serial != host.handles_serial)
        {
            lua_newtable(L);
            lua_rawseti(L, LUA_REGISTRYINDEX, host.handles_ref);
            host.handles_serial = serial;
        }
        lua_rawgeti(L, LUA_REGISTRYINDEX, host.handles_ref);
        if (lua_rawgeti(L, -1, body) == LUA_TUSERDATA)
        {
            lua_remove(L, -2);
            return;
        }
        lua_pop(L, 1);
        auto* handle = static_cast<Handle*>(lua_newuserdatauv(L, sizeof(Handle), 0));
        handle->body = body;
        handle->serial = serial;
        luaL_setmetatable(L, BODY);
        lua_pushvalue(L, -1);
        lua_rawseti(L, -3, body);
        lua_remove(L, -2);
    }

    void OpenApi(lua_State* L)
    {
        const luaL_Reg body[] = {{"__index", Guarded<BodyIndex>},
                                 {"__newindex", Guarded<BodyNewIndex>},
                                 {"__eq", BodyEq},
                                 {"__tostring", Guarded<BodyToString>},
                                 {nullptr, nullptr}};
        NewMetatable(L, BODY, body);
        const luaL_Reg game[] = {{"__index", Guarded<GameIndex>}, {"__newindex", Guarded<GameNewIndex>}, {nullptr, nullptr}};
        NewMetatable(L, GAME, game);
        const luaL_Reg vars[] = {{"__index", Guarded<VarsIndex>},
                                 {"__newindex", Guarded<VarsNewIndex>},
                                 {"__pairs", Guarded<VarsPairs>},
                                 {nullptr, nullptr}};
        NewMetatable(L, VARS, vars);

        lua_pushglobaltable(L);
        *static_cast<Handle*>(lua_newuserdatauv(L, sizeof(Handle), 0)) = Handle{world::PLAYER, 0};
        luaL_setmetatable(L, BODY);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, PLAYER_HANDLE);
        lua_setfield(L, -2, "player");
        const luaL_Reg functions[] = {{"entity", Guarded<Entity>},
                                      {"entity_count", Guarded<EntityCount>},
                                      {"entities", Guarded<Entities>},
                                      {"flag", Guarded<Flag>},
                                      {"set_flag", Guarded<SetFlag>},
                                      {"clear_flag", Guarded<ClearFlag>},
                                      {"item_count", Guarded<ItemCount>},
                                      {"item_carried", Guarded<ItemCarried>},
                                      {"sound", Guarded<Sound>},
                                      {"random", Guarded<Random>},
                                      {"chest", Guarded<Chest>},
                                      {"set_chest", Guarded<SetChest>},
                                      {"room_visited", Guarded<RoomVisited>},
                                      {"set_room_visited", Guarded<SetRoomVisited>},
                                      {"give_item", Guarded<GiveItem>},
                                      {"take_item", Guarded<TakeItem>},
                                      {"equipped", Guarded<Equipped>},
                                      {nullptr, nullptr}};
        luaL_setfuncs(L, functions, 0);
        PushObject(L, GAME, "game");
        lua_setfield(L, -2, "game");
        PushObject(L, VARS, "vars");
        lua_setfield(L, -2, "vars");
        ScriptHost::Impl& host = HostOf(L);
        lua_createtable(L, 0, 5);
        lua_pushinteger(L, API_LEVEL);
        lua_setfield(L, -2, "api");
        lua_pushcfunction(L, Guarded<Has>);
        lua_setfield(L, -2, "has");
        lua_pushstring(L, host.library->release.c_str());
        lua_setfield(L, -2, "release");
        lua_pushstring(L, host.resources.platform.c_str());
        lua_setfield(L, -2, "platform");
        lua_pushstring(L, host.resources.version.c_str());
        lua_setfield(L, -2, "version");
        lua_setfield(L, -2, "engine");
        const luaL_Reg events[] = {{"on", Guarded<EventsOn>}, {"off", Guarded<EventsOff>}, {nullptr, nullptr}};
        luaL_newlib(L, events);
        lua_setfield(L, -2, "events");
        lua_pop(L, 1);
    }
}
