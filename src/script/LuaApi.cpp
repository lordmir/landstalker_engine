// API 2 (docs/lua_api.md): the player and the room's entities as handles, the story (flags, items,
// gold, health, the room, chests, rooms visited, the equipment), the scripts' declared values,
// sounds, the game's random numbers, the hooks (events) and the engine's own facts, all read and
// written through world::World

#include "Binding.h"

#include <algorithm>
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
                for (const char* method : {"on_tick", "load_behaviour", "player_in_range", "try_hit_player"})
                {
                    names.push_back(method);
                }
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

        // API 7: player.queue_hit(strength, direction|nil): the player's pending hit as the game's
        // sources write it (World::QueueHit): a contact without a direction ("NE", "SE", "SW", "NW":
        // the way the hit moves, as a hostile mover's)
        int QueueHit(lua_State* L)
        {
            const lua_Integer strength = luaL_checkinteger(L, 1);
            luaL_argcheck(L, strength >= 0 && strength <= 0xFFFF, 1, "a strength is 0-65535 (Player_AttackStrength)");
            std::optional<uint8_t> direction;
            if (!lua_isnoneornil(L, 2))
            {
                const char* text = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : nullptr;
                for (std::size_t n = 0; text && n < FACINGS.size(); ++n)
                {
                    if (std::strcmp(text, FACINGS[n]) == 0)
                    {
                        direction = static_cast<uint8_t>(n);
                    }
                }
                luaL_argcheck(L, direction.has_value(), 2, "a direction is \"NE\", \"SE\", \"SW\", \"NW\" or nil (a contact)");
            }
            NeedFeatures(L, "player.queue_hit", world::PLAYER_STATUS | world::LUA_STATE)
                .QueueHit(static_cast<uint16_t>(strength), direction);
            return 0;
        }

        // API 8: player.faint(): PlayerDeath now (World::Faint), as the grab drains run it
        int Faint(lua_State* L)
        {
            NeedFeatures(L, "player.faint", world::PLAYER_STATUS | world::LUA_STATE).Faint();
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

        // What a read of the field on that body needs: (API 16) the player's appearance is the game
        // state's (PlayerLook), not the enemy AI's
        uint32_t FieldNeeds(const world::FieldInfo& info, int body)
        {
            return info.player_look && body == world::PLAYER ? uint32_t{world::LUA_STATE} : info.needs;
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
            if (body == world::PLAYER && key == "queue_hit")
            {
                lua_pushcfunction(L, Guarded<QueueHit>);
                return 1;
            }
            if (body == world::PLAYER && key == "faint")
            {
                lua_pushcfunction(L, Guarded<Faint>);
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
            // (API 10) The enemy AI's kit (AiApi.cpp)
            if (body != world::PLAYER)
            {
                if (const lua_CFunction method = AiMethod(key))
                {
                    lua_pushcfunction(L, method);
                    return 1;
                }
            }
            else if (const lua_CFunction method = AiPlayerMethod(key))
            {
                lua_pushcfunction(L, method);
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
            world::World& world = NeedFeatures(L, what.c_str(), FieldNeeds(*info, body));
            if (body != world::PLAYER && world.Spawning() &&
                (info->field == world::Field::FLOOR || info->field == world::Field::ON_FLOOR ||
                 info->field == world::Field::GROUND_TYPE || info->field == world::Field::HITBOX_Z_END_LOW ||
                 info->field == world::Field::SPEED || info->field == world::Field::ANIM_FLAGS))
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
                // (API 13) z in an enemy AI's call is the field's write (Z(a5): an ambusher's, a
                // mimic's), the spawn's elsewhere
                const bool ai_z = spawn.field == world::SpawnField::Z && HostOf(L).ai_depth > 0 && HostOf(L).world &&
                                  !HostOf(L).world->Spawning();
                if (body != world::PLAYER && key == spawn.name && !ai_z)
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
            if (!info->writable && !info->lua_writable && !(info->player_look && body == world::PLAYER))
            {
                if (info->field == world::Field::GRAPHIC)
                {
                    return luaL_error(L, "entity.graphic can't be set: an entity takes another's sprite in a cutscene "
                                         "(cutscene.swap_appearance), or as the room's entities spawn (retype)");
                }
                return luaL_error(L, "%s.%s can't be set (docs/lua_api.md lists the fields scripts set)", body_name,
                                  std::string(key).c_str());
            }
            const std::string what = std::string(body_name) + "." + std::string(key);
            // (The enemy AI's writes, API 10, need ENEMY_AI: the action word's too, and API 11's PrevAction)
            // (API 13) and Z and the player's hurt timer: the ambushers' and the drains' writes
            const uint32_t own = FieldNeeds(*info, body);
            const bool ai_write = (own & world::ENEMY_AI) != 0 || info->field == world::Field::ACTION ||
                                  info->field == world::Field::PREVIOUS_ACTION || info->field == world::Field::Z ||
                                  info->field == world::Field::HURT_TIMER;
            const uint32_t needs =
                own | (info->writable ? 0u : ai_write ? uint32_t{world::ENEMY_AI} : uint32_t{world::LUA_STATE});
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
                if (!lua_isinteger(L, 3) || lua_tointeger(L, 3) < 0 || lua_tointeger(L, 3) > info->max)
                {
                    return luaL_error(L, "%s is set to an integer 0-%d, not %s", what.c_str(), static_cast<int>(info->max),
                                      Shown(ToString(L, 3)).c_str());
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

        // (entity_count and entities: to the list's end, ListLength; entity(k) any body the room has,
        // EntityCount)
        int EntityCount(lua_State* L)
        {
            lua_pushinteger(L, NeedWorld(L, "entity_count").ListLength());
            return 1;
        }

        int NextEntity(lua_State* L)
        {
            const lua_Integer k = lua_tointeger(L, lua_upvalueindex(1));
            world::World& world = NeedWorld(L, "entities");
            if (k >= world.ListLength())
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

        // API 5: set_item_count(id, n), n -1 (never carried) up
        int SetItemCount(lua_State* L)
        {
            world::World& world = NeedFeatures(L, "set_item_count", world::GAME_STATE | world::LUA_STATE);
            const uint16_t id = ItemId(L, world);
            const lua_Integer count = luaL_checkinteger(L, 2);
            if (count < -1 || count > 15)
            {
                return luaL_error(L, "set_item_count's count is -1 (never carried) to 15, not %I", static_cast<LUAI_UACINT>(count));
            }
            world.SetItemCount(id, static_cast<int>(count));
            return 0;
        }

        // API 5: game.add_health(n), AddHealth's (up to the maximum, which a 16-bit carry gives too)
        int GameAddHealth(lua_State* L)
        {
            const lua_Integer amount = luaL_checkinteger(L, 1);
            if (amount < 0 || amount > 0xFFFF)
            {
                return luaL_error(L, "game.add_health takes 0-65535, not %I", static_cast<LUAI_UACINT>(amount));
            }
            world::World& world = NeedFeatures(L, "game.add_health", world::GAME_STATE | world::LUA_STATE);
            const int64_t sum = world.Read(world::Story::HEALTH) + amount;
            const int64_t max = world.Read(world::Story::MAX_HEALTH);
            world.Write(world::Story::HEALTH, sum > 0xFFFF || sum > max ? max : sum);
            return 0;
        }

        // API 5: game.cure(name), ClearPlayerStatus's (status.inc's ailment names)
        int GameCure(lua_State* L)
        {
            static const char* const ailments[] = {"poison", "confusion", "paralysis", "curse", "no_heal", nullptr};
            const int bit = luaL_checkoption(L, 1, nullptr, ailments);
            world::World& world = NeedFeatures(L, "game.cure", world::GAME_STATE | world::LUA_STATE);
            world.Write(world::Story::STATUS, world.Read(world::Story::STATUS) & ~(int64_t{1} << bit));
            return 0;
        }

        // API 9: game.inflict(name), AddStatusEffect's (a ring's ward refuses it: false)
        int GameInflict(lua_State* L)
        {
            static const char* const ailments[] = {"poison", "confusion", "paralysis", "curse", "no_heal", nullptr};
            const int bit = luaL_checkoption(L, 1, nullptr, ailments);
            world::World& world = NeedFeatures(L, "game.inflict", world::GAME_STATE | world::LUA_STATE | world::PLAYER_STATUS);
            lua_pushboolean(L, world.Inflict(static_cast<uint8_t>(bit)));
            return 1;
        }

        // API 5: the item.* functions, for an item's Lua pass only
        ScriptHost::ItemCall& NeedItemCall(lua_State* L, const char* what, bool pre_only)
        {
            ScriptHost::ItemCall* call = HostOf(L).item_call;
            if (!call)
            {
                luaL_error(L, "item.%s is only for an item's Lua pass (items/use/)", what);
            }
            if (pre_only && !call->pre)
            {
                luaL_error(L, "item.%s is only for a Pre pass (the menu shown)", what);
            }
            return *call;
        }

        int ItemConsume(lua_State* L)
        {
            ScriptHost::ItemCall& call = NeedItemCall(L, "consume", true);
            // ConsumeItem: CheckAndConsumeItem now, ClearInventoryWindow's frames after the call
            NeedFeatures(L, "item.consume", world::GAME_STATE | world::LUA_STATE).TakeItem(call.item);
            call.effects.push_back({ScriptHost::ItemCall::Effect::Kind::CONSUME, 0, {}});
            return 0;
        }

        int ItemMessage(lua_State* L)
        {
            ScriptHost::ItemCall& call = NeedItemCall(L, "message", true);
            const lua_Integer id = luaL_checkinteger(L, 1);
            if (id < 0 || id > 0xFFFF)
            {
                return luaL_error(L, "item.message takes a main string id 0-65535, not %I", static_cast<LUAI_UACINT>(id));
            }
            call.effects.push_back({ScriptHost::ItemCall::Effect::Kind::MESSAGE, id, {}});
            return 0;
        }

        int ItemSay(lua_State* L)
        {
            ScriptHost::ItemCall& call = NeedItemCall(L, "say", true);
            std::size_t length = 0;
            const char* text = luaL_checklstring(L, 1, &length);
            call.effects.push_back({ScriptHost::ItemCall::Effect::Kind::SAY, 0, std::string(text, std::min<std::size_t>(length, 1024))});
            return 0;
        }

        int ItemSucceed(lua_State* L)
        {
            ScriptHost::ItemCall& call = NeedItemCall(L, "succeed", true);
            bool post = false;
            if (lua_istable(L, 1))
            {
                lua_getfield(L, 1, "post");
                post = lua_toboolean(L, -1);
                lua_pop(L, 1);
            }
            call.exit = post ? ScriptHost::ItemCall::Exit::POST : ScriptHost::ItemCall::Exit::SUCCEED;
            return 0;
        }

        int ItemFail(lua_State* L)
        {
            NeedItemCall(L, "fail", true).exit = ScriptHost::ItemCall::Exit::FAIL;
            return 0;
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
            bool spawn_needs_only = false; // as they spawn, written with needs alone (no lua_state)
        };
        // API 4: the playback's own fields and functions besides its word (World::ReadPlayback...)
        constexpr std::array<std::string_view, 7> PLAYBACK_EXTRAS = {
            "playback_offset", "playback_sequence", "playback_step", "playback_owner", "playback_sequences", "play_input",
            "lock_player_input"};
        constexpr std::array<StoryName, 14> STORY = {{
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
            // API 3 (written only as a room's entities spawn, needing playback alone); API 4:
            // written any time (lua_state too)
            {"playback", world::Story::PLAYBACK, world::PLAYBACK, 0xFFFF, false, true},
            // API 7
            {"defence", world::Story::DEFENCE, world::GAME_STATE | world::PLAYER_STATUS, 0},
            // API 9
            {"paralysis_timer", world::Story::PARALYSIS_TIMER, world::GAME_STATE | world::PLAYER_STATUS, 0},
            {"poison_hits_left", world::Story::POISON_HITS_LEFT, world::GAME_STATE | world::PLAYER_STATUS, 0},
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
            names.insert(names.end(), PLAYBACK_EXTRAS.begin(), PLAYBACK_EXTRAS.end());
            names.push_back("friday");
            const std::string suggestion = Suggest(key, names);
            luaL_error(L, "game has no '%s'%s", Shown(key).c_str(),
                       suggestion.empty() ? " (gold, health, max_health, room, status, frames, sword_charge, room_serial, "
                                            "original_room, music, playback, defence, playback_offset, playback_sequence, "
                                            "playback_step, playback_owner, playback_sequences, play_input, lock_player_input, "
                                            "friday)"
                                          : (" (did you mean '" + suggestion + "'?)").c_str());
            std::abort();
        }

        bool IsPlaybackExtra(std::string_view key)
        {
            return std::find(PLAYBACK_EXTRAS.begin(), PLAYBACK_EXTRAS.end(), key) != PLAYBACK_EXTRAS.end();
        }

        // game.play_input(k): EB_PlaybackInput's PlaybackInput, sequence k of the archive's (0 up to
        // their count: no ext.w), played from the next frame's ProcessControlScript
        int PlayInput(lua_State* L)
        {
            world::World& world = NeedFeatures(L, "game.play_input", world::PLAYBACK | world::LUA_STATE);
            const lua_Integer k = luaL_checkinteger(L, 1);
            const std::size_t count = world.PlaybackSequences().size();
            if (k < 0 || static_cast<uint64_t>(k) >= count)
            {
                return luaL_error(L, "game.play_input: sequence %I is past the archive's %d", static_cast<LUAI_UACINT>(k),
                                  static_cast<int>(count));
            }
            world.PlayInput(static_cast<uint32_t>(k));
            return 0;
        }

        // game.lock_player_input(): EB_LockPlayerInput's (the lock, the player's action cleared)
        int LockPlayerInput(lua_State* L)
        {
            NeedFeatures(L, "game.lock_player_input", world::PLAYBACK | world::LUA_STATE).LockPlayerInput();
            return 0;
        }

        int PlaybackExtra(lua_State* L, std::string_view key)
        {
            if (key == "play_input")
            {
                lua_pushcfunction(L, Guarded<PlayInput>);
                return 1;
            }
            if (key == "lock_player_input")
            {
                lua_pushcfunction(L, Guarded<LockPlayerInput>);
                return 1;
            }
            const std::string what = "game." + std::string(key);
            world::World& world = NeedFeatures(L, what.c_str(), world::PLAYBACK);
            if (key == "playback_sequences")
            {
                // [k + 1]: sequence k's steps, each {buttons = b, timer = t} ($FE a hold)
                const auto sequences = world.PlaybackSequences();
                lua_createtable(L, static_cast<int>(sequences.size()), 0);
                for (std::size_t k = 0; k < sequences.size(); ++k)
                {
                    lua_createtable(L, static_cast<int>(sequences[k].size()), 0);
                    for (std::size_t i = 0; i < sequences[k].size(); ++i)
                    {
                        lua_createtable(L, 0, 2);
                        lua_pushinteger(L, sequences[k][i].buttons);
                        lua_setfield(L, -2, "buttons");
                        lua_pushinteger(L, sequences[k][i].timer);
                        lua_setfield(L, -2, "timer");
                        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
                    }
                    lua_rawseti(L, -2, static_cast<lua_Integer>(k + 1));
                }
                return 1;
            }
            const world::World::PlaybackView view = world.ReadPlayback();
            if (key == "playback_offset")
            {
                lua_pushinteger(L, view.offset);
            }
            else if (key == "playback_sequence")
            {
                if (view.sequence < 0)
                {
                    lua_pushnil(L);
                }
                else
                {
                    lua_pushinteger(L, view.sequence);
                }
            }
            else if (key == "playback_step")
            {
                lua_pushinteger(L, view.step);
            }
            else
            {
                lua_pushlstring(L, view.owner.data(), view.owner.size());
            }
            return 1;
        }

        // game.friday (API 6): Friday's animation as it stands, a table read afresh at each read
        // (World::ReadFriday): {state = "HOVER", current = 0x12, next = 0x21, framecount = 8, x = ...,
        // y = ...}
        int Friday(lua_State* L)
        {
            const world::World::FridayView view = NeedFeatures(L, "game.friday", world::GAME_STATE | world::LUA_STATE).ReadFriday();
            lua_createtable(L, 0, 6);
            lua_pushlstring(L, view.state.data(), view.state.size());
            lua_setfield(L, -2, "state");
            lua_pushinteger(L, view.current);
            lua_setfield(L, -2, "current");
            lua_pushinteger(L, view.next);
            lua_setfield(L, -2, "next");
            lua_pushinteger(L, view.framecount);
            lua_setfield(L, -2, "framecount");
            lua_pushinteger(L, view.x);
            lua_setfield(L, -2, "x");
            lua_pushinteger(L, view.y);
            lua_setfield(L, -2, "y");
            return 1;
        }

        int GameIndex(lua_State* L)
        {
            if (lua_type(L, 2) == LUA_TSTRING && std::string_view(lua_tostring(L, 2)) == "friday")
            {
                return Friday(L);
            }
            if (lua_type(L, 2) == LUA_TSTRING && IsPlaybackExtra(lua_tostring(L, 2)))
            {
                return PlaybackExtra(L, lua_tostring(L, 2));
            }
            if (lua_type(L, 2) == LUA_TSTRING && (std::string_view(lua_tostring(L, 2)) == "add_health" || std::string_view(lua_tostring(L, 2)) == "cure"))
            {
                lua_pushcfunction(L, std::string_view(lua_tostring(L, 2)) == "cure" ? Guarded<GameCure> : Guarded<GameAddHealth>);
                return 1;
            }
            if (lua_type(L, 2) == LUA_TSTRING && std::string_view(lua_tostring(L, 2)) == "inflict")
            {
                lua_pushcfunction(L, Guarded<GameInflict>);
                return 1;
            }
            const StoryName& entry = CheckStory(L);
            const std::string what = "game." + std::string(entry.name);
            lua_pushinteger(L, NeedFeatures(L, what.c_str(), entry.needs).Read(entry.story));
            return 1;
        }

        int GameNewIndex(lua_State* L)
        {
            if (lua_type(L, 2) == LUA_TSTRING && (IsPlaybackExtra(lua_tostring(L, 2)) || std::string_view(lua_tostring(L, 2)) == "friday"))
            {
                return luaL_error(L, "game.%s can't be set", lua_tostring(L, 2));
            }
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
            const bool spawn_only = entry.at_spawn || (entry.spawn_needs_only && NeedWorld(L, what.c_str()).Spawning());
            NeedFeatures(L, what.c_str(), entry.needs | (spawn_only ? 0u : uint32_t{world::LUA_STATE}))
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
                                      {"set_item_count", Guarded<SetItemCount>},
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
        // API 5: item.*, the item passes' (and the hooks' result codes)
        const luaL_Reg item[] = {{"consume", Guarded<ItemConsume>}, {"message", Guarded<ItemMessage>}, {"say", Guarded<ItemSay>},
                                 {"succeed", Guarded<ItemSucceed>}, {"fail", Guarded<ItemFail>}, {nullptr, nullptr}};
        luaL_newlib(L, item);
        static const char* const results[] = {"SUCCESS", "POST", "FAILURE", "NO_HANDLER", "SKIPPED", "UNSUPPORTED", "FAULT"};
        for (int code = 0; code < 7; ++code)
        {
            lua_pushinteger(L, code);
            lua_setfield(L, -2, results[code]);
        }
        lua_setfield(L, -2, "item");
        const luaL_Reg events[] = {{"on", Guarded<EventsOn>}, {"off", Guarded<EventsOff>}, {nullptr, nullptr}};
        luaL_newlib(L, events);
        lua_setfield(L, -2, "events");
        lua_pop(L, 1);
    }
}
