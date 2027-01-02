// API 10 (docs/lua_api.md, Enemy AI): the ai table and the entities' kit methods the enemy AI's
// routines run on, the stock bodies' (entities/enemy_ai/<Routine>.lua, liblandstalker's canonical
// text) and the mods'. Every value a routine reads or writes is the game's bytes, through
// world::World (journalled): the bodies keep no state between calls but their values (P, read-only)
// and the kit.

#include "Binding.h"

#include <cstring>
#include <string>
#include <vector>

namespace script
{
    namespace
    {
        // Registry keys: the ai table (ai.common is set in it once ai_common loads); the stock
        // bodies' environment (OpenStockEnv), and its ai table's data (its common set as the stock
        // ai_common loads)
        constexpr const char* AI_TABLE = "dds520.ai";
        constexpr const char* STOCK_ENV = "dds520.stock_env";
        constexpr const char* STOCK_AI = "dds520.stock_ai";

        // A read-only table's writes: refused, naming it
        int ReadOnlyNewIndex(lua_State* L)
        {
            return luaL_error(L, "%s is read-only (the original game's AI runs on its own copy)", lua_tostring(L, lua_upvalueindex(1)));
        }

        // Pushes a read-only proxy over the table at data (an empty table whose __index is data)
        void PushReadOnly(lua_State* L, int data, const char* name)
        {
            data = lua_absindex(L, data);
            lua_newtable(L);
            lua_createtable(L, 0, 3);
            lua_pushvalue(L, data);
            lua_setfield(L, -2, "__index");
            lua_pushstring(L, name);
            lua_pushcclosure(L, ReadOnlyNewIndex, 1);
            lua_setfield(L, -2, "__newindex");
            lua_pushboolean(L, 0);
            lua_setfield(L, -2, "__metatable");
            lua_setmetatable(L, -2);
        }

        // Pushes a shallow copy of the table at index (raw: its own keys)
        void PushCopy(lua_State* L, int index)
        {
            index = lua_absindex(L, index);
            lua_newtable(L);
            lua_pushnil(L);
            while (lua_next(L, index))
            {
                lua_pushvalue(L, -2);
                lua_insert(L, -2);
                lua_rawset(L, -4);
            }
        }

        // Pushes a read-only copy of the table at index, as it is now
        void PushFrozenCopy(lua_State* L, int index, const char* name)
        {
            PushCopy(L, index);
            PushReadOnly(L, -1, name);
            lua_remove(L, -2);
        }

        // An integer argument 0-65535 (a word the game's code passes in a register): Lua's
        // integers only (a float, even 3.0, is refused: the routines' arithmetic is the game's)
        uint16_t CheckWord(lua_State* L, int arg, const char* what)
        {
            if (!lua_isinteger(L, arg) || lua_tointeger(L, arg) < 0 || lua_tointeger(L, arg) > 0xFFFF)
            {
                luaL_error(L, "%s is an integer 0-65535, not %s", what, Shown(ToString(L, arg)).c_str());
            }
            return static_cast<uint16_t>(lua_tointeger(L, arg));
        }

        // The entity a kit method is called on (e:method(...)): an entity's handle
        int CheckEntity(lua_State* L, const char* method)
        {
            const int body = static_cast<const int32_t*>(luaL_checkudata(L, 1, "dds520.body"))[0];
            if (body == world::PLAYER)
            {
                luaL_error(L, "%s is an entity's (e:%s): the player has none", method, method);
            }
            // The handle's room checked as its fields are (a handle from a room since left raises)
            lua_getfield(L, 1, "slot");
            lua_pop(L, 1);
            return body;
        }

        // e:on_tick(): bsr j_j_OnTick, the entity's behaviour script ticks now (World::OnTick)
        int OnTick(lua_State* L)
        {
            const int body = CheckEntity(L, "on_tick");
            world::World& world = NeedFeatures(L, "e:on_tick", world::ENEMY_AI);
            // (A cutscene or text that script starts runs there, inside the call: the AI's tick waits for
            // it. Only the tick itself can: not a coroutine of the script's own, whose yield would go to
            // it, nor a call through C, table.sort's or a B routine's)
            ScriptHost::Impl::AiTick& tick = HostOf(L).ai_tick;
            if (!tick.running || L != tick.thread || !lua_isyieldable(L))
            {
                world.OnTick(body);
                return 0;
            }
            if (!world.OnTickHeld(body))
            {
                return 0;
            }
            tick.held = true;
            return lua_yield(L, 0);
        }

        // e:load_behaviour(n): move.w #n,BehaviourLUTIndex(a5); bsr j_j_LoadSpriteBehaviour
        int LoadBehaviour(lua_State* L)
        {
            const int body = CheckEntity(L, "load_behaviour");
            const uint16_t index = CheckWord(L, 2, "a behaviour");
            NeedFeatures(L, "e:load_behaviour", world::ENEMY_AI).LoadBehaviour(body, index);
            return 0;
        }

        // e:player_in_range(x, y, ahead, behind, side): CheckPlayerInRange with (x, y) in
        // g_Scratch1800/1804 and the box in d5, d6, d7: whether the carry came back set
        int PlayerInRange(lua_State* L)
        {
            const int body = CheckEntity(L, "player_in_range");
            const uint16_t x = CheckWord(L, 2, "x");
            const uint16_t y = CheckWord(L, 3, "y");
            const uint16_t ahead = CheckWord(L, 4, "ahead");
            const uint16_t behind = CheckWord(L, 5, "behind");
            const uint16_t side = CheckWord(L, 6, "side");
            lua_pushboolean(L, NeedFeatures(L, "e:player_in_range", world::ENEMY_AI).PlayerInRange(body, x, y, ahead, behind, side));
            return 1;
        }

        // e:try_hit_player(reach, behind, side): TryHitPlayer with the box in d1, d2, d3: whether
        // it hit (the player's pending hit queued)
        int TryHitPlayer(lua_State* L)
        {
            const int body = CheckEntity(L, "try_hit_player");
            const uint16_t reach = CheckWord(L, 2, "reach");
            const uint16_t behind = CheckWord(L, 3, "behind");
            const uint16_t side = CheckWord(L, 4, "side");
            lua_pushboolean(L, NeedFeatures(L, "e:try_hit_player", world::ENEMY_AI).TryHitPlayer(body, reach, behind, side));
            return 1;
        }

        // (API 13) e:spawn_projectile(kind, strength): SpawnSmallProjectile with d0 the kind (1-3,
        // _projectileGraphics') and d1 the attack strength: whether a slot took it (the carry clear);
        // (API 14, CB12B) taken, the new sprite's handle too
        int SpawnProjectile(lua_State* L)
        {
            const int body = CheckEntity(L, "spawn_projectile");
            const uint16_t kind = CheckWord(L, 2, "a projectile kind");
            luaL_argcheck(L, kind >= 1 && kind <= 0xFF, 2, "a projectile kind is 1-255 (SpawnSmallProjectile's d0)");
            const uint16_t strength = CheckWord(L, 3, "a strength");
            world::World& w = NeedFeatures(L, "e:spawn_projectile", world::ENEMY_AI);
            const bool spawned = w.SpawnProjectile(body, static_cast<uint8_t>(kind), strength);
            lua_pushboolean(L, spawned);
            if (!spawned)
            {
                return 1;
            }
            // (API 14, CB12B) and the new sprite's handle (a1: Zak's and Nole's TileSource and Speed
            // writes after it)
            PushBody(L, w.LastSpawned());
            return 2;
        }

        // (API 13) e:teleport_beside_player(height): TeleportBesidePlayer with d1 the box's height:
        // whether the place was valid (the carry set)
        int TeleportBesidePlayer(lua_State* L)
        {
            const int body = CheckEntity(L, "teleport_beside_player");
            const uint16_t height = CheckWord(L, 2, "a height");
            lua_pushboolean(L, NeedFeatures(L, "e:teleport_beside_player", world::ENEMY_AI).TeleportBesidePlayer(body, height));
            return 1;
        }

        // (API 13) e:set_position(fine_x, fine_y): the move.w/move.b writes of X, SubX, Y and SubY
        // (each word cell * 16 + sub, as fine_x/fine_y read)
        int SetPosition(lua_State* L)
        {
            const int body = CheckEntity(L, "set_position");
            const uint16_t x = CheckWord(L, 2, "a fine x");
            const uint16_t y = CheckWord(L, 3, "a fine y");
            NeedFeatures(L, "e:set_position", world::ENEMY_AI).SetPosition(body, x, y);
            return 0;
        }

        // (API 13) e:calc_hitbox(): bsr j_j_CalcSpriteHitbox
        int CalcHitbox(lua_State* L)
        {
            const int body = CheckEntity(L, "calc_hitbox");
            NeedFeatures(L, "e:calc_hitbox", world::ENEMY_AI).CalcHitbox(body);
            return 0;
        }

        // (API 13) e:set_facing(way): RotationAndSize's facing bits written ("NE", "SE", "SW", "NW"),
        // as RotateFacingCW/CCW and the teleports' andi/or write them: no new pose
        int SetFacing(lua_State* L)
        {
            static constexpr const char* WAYS[] = {"NE", "SE", "SW", "NW"};
            const int body = CheckEntity(L, "set_facing");
            const char* text = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : nullptr;
            int way = -1;
            for (int n = 0; text && n < 4; ++n)
            {
                if (std::strcmp(text, WAYS[n]) == 0)
                {
                    way = n;
                }
            }
            luaL_argcheck(L, way >= 0, 2, "a facing is \"NE\", \"SE\", \"SW\" or \"NW\"");
            NeedFeatures(L, "e:set_facing", world::ENEMY_AI).SetFacingBits(body, static_cast<uint8_t>(way));
            return 0;
        }

        // (API 13) ai.load_sword_effect(vram, item): jsr j_LoadMagicSwordEffect with a2 the VRAM
        // address and d0 the sword item (ITM_*)
        int LoadSwordEffect(lua_State* L)
        {
            const uint16_t vram = CheckWord(L, 1, "a VRAM address");
            const uint16_t item = CheckWord(L, 2, "a sword item");
            luaL_argcheck(L, item <= 0xFF, 2, "an item is 0-255");
            NeedFeatures(L, "ai.load_sword_effect", world::ENEMY_AI).LoadSwordEffect(vram, static_cast<uint8_t>(item));
            return 0;
        }

        // (API 13) ai.load_projectile_palette(n): LoadProjectilePalette with d0 = n (1-based)
        int LoadProjectilePalette(lua_State* L)
        {
            const uint16_t entry = CheckWord(L, 1, "a palette entry");
            luaL_argcheck(L, entry >= 1 && entry <= 0xFF, 1, "a projectile palette entry is 1-255 (1-based)");
            NeedFeatures(L, "ai.load_projectile_palette", world::ENEMY_AI).LoadProjectilePalette(static_cast<uint8_t>(entry));
            return 0;
        }

        // (API 14, CB12A) The facings as RotationAndSize's top bits count them (0-3)
        constexpr const char* FACING_NAMES[] = {"NE", "SE", "SW", "NW"};

        // (API 14, CB12A) e:direction_to_player(): GetDirToPlayer (mir.asm), d2 >> 6 as a facing: from
        // the slot's centre less the player's (dx, dy, words), dx + dy negative (the player south of
        // it, the isometric diagonal) SW unless dx - dy is negative (SE); otherwise NW unless dx - dy is
        // negative (NE)
        int DirectionToPlayer(lua_State* L)
        {
            const int body = CheckEntity(L, "direction_to_player");
            world::World& w = NeedFeatures(L, "e:direction_to_player", world::ENEMY_AI);
            const auto dx = static_cast<uint16_t>(w.Read(body, world::Field::CENTRE_X) - w.Read(world::PLAYER, world::Field::CENTRE_X));
            const auto dy = static_cast<uint16_t>(w.Read(body, world::Field::CENTRE_Y) - w.Read(world::PLAYER, world::Field::CENTRE_Y));
            const bool sum_negative = static_cast<int16_t>(static_cast<uint16_t>(dx + dy)) < 0;
            const bool difference_negative = static_cast<int16_t>(static_cast<uint16_t>(dx - dy)) < 0;
            const int way = sum_negative ? (difference_negative ? 1 : 2) : (difference_negative ? 0 : 3);
            lua_pushstring(L, FACING_NAMES[way]);
            return 1;
        }

        // (API 14, CB12A) e:rotation_pose(way): jsr j_SetSpriteRotationAnimFlags with d1 the way's
        // facing bits ("NE", "SE", "SW", "NW"): the pose for that way (World::RotationPose), the facing
        // itself unchanged
        int RotationPose(lua_State* L)
        {
            const int body = CheckEntity(L, "rotation_pose");
            const char* text = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : nullptr;
            int way = -1;
            for (int n = 0; text && n < 4; ++n)
            {
                if (std::strcmp(text, FACING_NAMES[n]) == 0)
                {
                    way = n;
                }
            }
            luaL_argcheck(L, way >= 0, 2, "a way is \"NE\", \"SE\", \"SW\" or \"NW\"");
            NeedFeatures(L, "e:rotation_pose", world::ENEMY_AI).RotationPose(body, static_cast<uint8_t>(way));
            return 0;
        }

        // (API 13, CB9) e:position_valid(): jsr j_ValidateSpritePosition for the slot as it stands:
        // whether the carry came back clear (no sprite in its box, no floor above its z)
        int PositionValid(lua_State* L)
        {
            const int body = CheckEntity(L, "position_valid");
            lua_pushboolean(L, NeedFeatures(L, "e:position_valid", world::ENEMY_AI).PositionValid(body));
            return 1;
        }

        // (API 13, CB9) e:move_offscreen(): bsr MoveSpriteOffscreen (X, Y and the centre's and the box's
        // x high bytes $7F: parked, not hidden)
        int MoveOffscreen(lua_State* L)
        {
            const int body = CheckEntity(L, "move_offscreen");
            NeedFeatures(L, "e:move_offscreen", world::ENEMY_AI).MoveOffscreen(body);
            return 0;
        }

        // (API 13, CB9) player:load_behaviour(n): a drain's tail with the player's struct in a5 (lea
        // Player_X,a5; ...; move.w #n,BehaviourLUTIndex(a5); bsr j_j_LoadSpriteBehaviour)
        int PlayerLoadBehaviour(lua_State* L)
        {
            const int body = static_cast<const int32_t*>(luaL_checkudata(L, 1, "dds520.body"))[0];
            luaL_argcheck(L, body == world::PLAYER, 1, "player:load_behaviour is the player's");
            const uint16_t index = CheckWord(L, 2, "a behaviour");
            NeedFeatures(L, "player:load_behaviour", world::ENEMY_AI).LoadBehaviour(world::PLAYER, index);
            return 0;
        }

        // (API 13, CB9) ai.sound(id): trap #0 with dc.w id (the AI's sounds: a drain's, a fade's)
        int AiSound(lua_State* L)
        {
            const uint16_t id = CheckWord(L, 1, "a sound");
            luaL_argcheck(L, id <= 0xFF, 1, "a sound is 0-255 (trap #0's byte)");
            NeedFeatures(L, "ai.sound", world::ENEMY_AI).Sound(static_cast<uint8_t>(id));
            return 0;
        }

        // (API 13, CB9) ai.inflict(bit): moveq #bit,d0; bsr j_j_AddStatusEffect (g_PlayerStatus' bit:
        // 0 poison, 1 confusion, 2 paralysis, 3 curse): whether it took (a ring's ward refuses it)
        int Inflict(lua_State* L)
        {
            const uint16_t bit = CheckWord(L, 1, "a status bit");
            luaL_argcheck(L, bit <= 7, 1, "a status bit is 0-7 (g_PlayerStatus')");
            lua_pushboolean(L, NeedFeatures(L, "ai.inflict", world::ENEMY_AI | world::PLAYER_STATUS).Inflict(static_cast<uint8_t>(bit)));
            return 1;
        }

        // (API 13, CB9) ai.remove_health(n): lea Player_X,a5; move.w #n,d0; bsr j_j_RemoveHealth: the
        // player's health less n (0 at least), returned (tst.w CurrentHealth(a5))
        int RemoveHealth(lua_State* L)
        {
            const uint16_t amount = CheckWord(L, 1, "an amount");
            lua_pushinteger(L, NeedFeatures(L, "ai.remove_health", world::ENEMY_AI | world::PLAYER_STATUS).RemoveHealth(amount));
            return 1;
        }

        // (API 14, CB12B) The facing named at arg ("NE", "SE", "SW", "NW"), 0-3
        int CheckWay(lua_State* L, int arg, const char* what)
        {
            const char* text = lua_type(L, arg) == LUA_TSTRING ? lua_tostring(L, arg) : nullptr;
            for (int n = 0; text && n < 4; ++n)
            {
                if (std::strcmp(text, FACING_NAMES[n]) == 0)
                {
                    return n;
                }
            }
            return luaL_error(L, "%s is \"NE\", \"SE\", \"SW\" or \"NW\", not %s", what, Shown(ToString(L, arg)).c_str());
        }

        // (API 14, CB12B) e:spawn_sprite{type, fine_x, fine_y, facing, strength, z, tiles, behaviour,
        // speed, gravity}: Ifrit's and Gola's own _spawnFireball (FindFreeSpriteSlot, the writes,
        // InitSpawnedSprite, CF_INVINCIBLE and IF_HOSTILE: World::SpawnSprite): the new sprite's
        // handle, or false (the carry: every slot taken). gravity is optional (true: FallRate as
        // InitSpawnedSprite leaves it; false: FallRate $80)
        int AiSpawnSprite(lua_State* L)
        {
            const int body = CheckEntity(L, "spawn_sprite");
            luaL_checktype(L, 2, LUA_TTABLE);
            const auto word = [L](const char* key) {
                lua_getfield(L, 2, key);
                if (lua_isnil(L, -1))
                {
                    luaL_error(L, "e:spawn_sprite's table has no %s", key);
                }
                const uint16_t value = CheckWord(L, -1, key);
                lua_pop(L, 1);
                return value;
            };
            world::World::SpriteSpawn spawn;
            const uint16_t type = word("type");
            luaL_argcheck(L, type <= 0xFF, 2, "a sprite type is 0-255 (move.b #type,d2)");
            spawn.type = static_cast<uint8_t>(type);
            spawn.fine_x = word("fine_x");
            spawn.fine_y = word("fine_y");
            lua_getfield(L, 2, "facing");
            spawn.facing = static_cast<uint8_t>(CheckWay(L, lua_gettop(L), "e:spawn_sprite's facing"));
            lua_pop(L, 1);
            spawn.strength = word("strength");
            spawn.z = word("z");
            spawn.tiles = word("tiles");
            spawn.behaviour = word("behaviour");
            const uint16_t speed = word("speed");
            luaL_argcheck(L, speed <= 0xFF, 2, "a speed is 0-255 (Speed's byte)");
            spawn.speed = static_cast<uint8_t>(speed);
            lua_getfield(L, 2, "gravity");
            if (!lua_isnil(L, -1))
            {
                luaL_argcheck(L, lua_isboolean(L, -1), 2, "e:spawn_sprite's gravity is true or false");
                spawn.gravity = lua_toboolean(L, -1) != 0;
            }
            lua_pop(L, 1);
            const int slot = NeedFeatures(L, "e:spawn_sprite", world::ENEMY_AI).SpawnSprite(body, spawn);
            if (slot == world::NOBODY)
            {
                lua_pushboolean(L, 0);
                return 1;
            }
            PushBody(L, slot);
            return 1;
        }

        // (API 14, CB12B) e:play_input(n): move.b #n,d0; jsr j_PlaybackInput by the slot's AI (the
        // stun: World::EnemyPlayInput)
        int AiPlayInput(lua_State* L)
        {
            const int body = CheckEntity(L, "play_input");
            const uint16_t sequence = CheckWord(L, 2, "a playback sequence");
            luaL_argcheck(L, sequence <= 0xFF, 2, "a playback sequence is 0-255 (PlaybackInput's d0 byte)");
            NeedFeatures(L, "e:play_input", world::ENEMY_AI | world::PLAYBACK).EnemyPlayInput(body, sequence);
            return 0;
        }

        // (API 14, CB12B) ai.screen_shake(): bsr ScreenShake, its 128 VBlanks run inside the call
        int AiScreenShake(lua_State* L)
        {
            NeedFeatures(L, "ai.screen_shake", world::ENEMY_AI).ScreenShake();
            return 0;
        }

        // (API 14, CB12B) ai.tile_swap(n): move.b #n,d0; jsr j_DoTileSwap
        int AiTileSwap(lua_State* L)
        {
            const uint16_t swap = CheckWord(L, 1, "a tile swap");
            luaL_argcheck(L, swap <= 0xFF, 1, "a tile swap is 0-255 (DoTileSwap's d0 byte)");
            NeedFeatures(L, "ai.tile_swap", world::ENEMY_AI).TileSwap(swap);
            return 0;
        }

        // (API 14, CB12B) ai.write_cram(entry, colour): move.l #$C0000000 | entry * 2 << 16,
        // (VDP_CTRL_REG); move.w #colour,(VDP_DATA_REG): CRAM alone (entry 0-63; the colour any word,
        // the VDP keeping the bits of $0EEE)
        int AiWriteCram(lua_State* L)
        {
            const uint16_t entry = CheckWord(L, 1, "a CRAM entry");
            luaL_argcheck(L, entry < 64, 1, "a CRAM entry is 0-63 (line * 16 + colour)");
            const uint16_t colour = CheckWord(L, 2, "a colour");
            NeedFeatures(L, "ai.write_cram", world::ENEMY_AI).WriteCram(static_cast<uint8_t>(entry), colour);
            return 0;
        }

        // (API 14, CB12B) ai.load_pal3_low(): bsr LoadPal3Low
        int AiLoadPal3Low(lua_State* L)
        {
            NeedFeatures(L, "ai.load_pal3_low", world::ENEMY_AI).LoadPal3Low();
            return 0;
        }

        // (API 14, CB12B) ai.playback(): g_ControllerPlayback's word (tst.w: a stun still playing)
        int AiPlayback(lua_State* L)
        {
            lua_pushinteger(L, NeedFeatures(L, "ai.playback", world::ENEMY_AI | world::PLAYBACK).Read(world::Story::PLAYBACK));
            return 1;
        }

        bool IsRoutineName(std::string_view name)
        {
            if (name.empty() || name.size() > MAX_NAME || (name[0] >= '0' && name[0] <= '9'))
            {
                return false;
            }
            for (const char c : name)
            {
                if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
                {
                    return false;
                }
            }
            return true;
        }

        bool IsStockName(const ScriptHost::Impl& host, std::string_view name)
        {
            for (const ScriptLibrary::AiBody& body : host.library->ai_bodies)
            {
                if (body.name == name)
                {
                    return true;
                }
            }
            return false;
        }

        // ai.define(name, {tick = fn, reset = fn}): the routine name runs (its tick each frame, its
        // reset for the behaviour command $2B), as a module or an AI body loads. A body defines its
        // own name; a lua/ module any name but a stock body's (edit entities/enemy_ai/<Name>.lua to
        // change one). Returns the table.
        int Define(lua_State* L)
        {
            ScriptHost::Impl& host = HostOf(L);
            const std::string name(CheckName(L, 1));
            luaL_checktype(L, 2, LUA_TTABLE);
            // As the session starts only: a module that a call requires loads in the call, and a
            // routine defined then would appear mid-session (and outlive the call's undo)
            if ((host.ai_loading.empty() && host.loading.empty()) || host.world)
            {
                return luaL_error(L, "ai.define runs as a module loads (its top level) as the session starts, not in a call "
                                     "(nor in a module a call requires)");
            }
            if (!IsRoutineName(name))
            {
                return luaL_error(L, "ai.define: '%s' isn't a routine name ([A-Za-z_][A-Za-z0-9_]*)", Shown(name).c_str());
            }
            lua_getfield(L, 2, "tick");
            if (!lua_isfunction(L, -1))
            {
                return luaL_error(L, "ai.define(\"%s\"): its tick must be a function", name.c_str());
            }
            lua_getfield(L, 2, "reset");
            if (!lua_isfunction(L, -1) && !lua_isnil(L, -1))
            {
                return luaL_error(L, "ai.define(\"%s\"): its reset must be a function or nil", name.c_str());
            }
            if (!host.ai_loading.empty())
            {
                if (name != host.ai_loading)
                {
                    return luaL_error(L, "entities/enemy_ai/%s.lua defines '%s': a body defines its own routine, %s",
                                      host.ai_loading.c_str(), Shown(name).c_str(), host.ai_loading.c_str());
                }
            }
            else if (IsStockName(host, name))
            {
                return luaL_error(L,
                                  "ai.define(\"%s\"): %s is a stock routine: edit entities/enemy_ai/%s.lua to change it "
                                  "(ai.stock(\"%s\") is liblandstalker's)",
                                  name.c_str(), name.c_str(), name.c_str(), name.c_str());
            }
            if (!host.ai_loading_canonical && host.ai_routines.count(name))
            {
                return luaL_error(L, "ai.define(\"%s\"): it is defined already", name.c_str());
            }
            if (host.ai_loading_canonical || (!host.ai_loading.empty() && host.ai_loading_stock))
            {
                lua_pushvalue(L, 2);
                host.ai_stock[name] = luaL_ref(L, LUA_REGISTRYINDEX);
            }
            if (!host.ai_loading_canonical)
            {
                ScriptHost::Impl::AiRoutine routine;
                routine.reset = lua_isfunction(L, -1) ? luaL_ref(L, LUA_REGISTRYINDEX) : (lua_pop(L, 1), LUA_NOREF);
                routine.tick = luaL_ref(L, LUA_REGISTRYINDEX);
                routine.stock = !host.ai_loading.empty() && host.ai_loading_stock;
                routine.where = !host.ai_loading.empty() ? "entities/enemy_ai/" + host.ai_loading + ".lua" : host.loading;
                host.ai_routines.emplace(name, routine);
            }
            lua_settop(L, 2);
            return 1;
        }

        // ai.stock(name): liblandstalker's canonical routine's table ({tick, reset}), whatever the
        // archive's entities/enemy_ai/<name>.lua holds (ai_common's: its module table)
        int Stock(lua_State* L)
        {
            ScriptHost::Impl& host = HostOf(L);
            const std::string_view name = CheckName(L, 1);
            const auto found = host.ai_stock.find(name);
            if (found == host.ai_stock.end())
            {
                std::string names;
                for (const auto& [stock, ref] : host.ai_stock)
                {
                    names += (names.empty() ? "" : ", ") + stock;
                }
                return luaL_error(L, "ai.stock: no stock routine '%s' (%s)", Shown(name).c_str(), names.c_str());
            }
            lua_rawgeti(L, LUA_REGISTRYINDEX, found->second);
            return 1;
        }

        // ai.random(range): GenerateRandomNumber (j_GenerateRandomNumber: d6 the range, d7 the
        // result), g_RNG stepped: 0 to range - 1 (0 for a range of 0, the game's too)
        int Random(lua_State* L)
        {
            const uint16_t range = CheckWord(L, 1, "a range");
            lua_pushinteger(L, NeedFeatures(L, "ai.random", world::ENEMY_AI).Random(range));
            return 1;
        }

        // P's tables: read-only, and a key they haven't raises (a misspelt value is an error, not nil)
        int ParamsIndex(lua_State* L)
        {
            lua_pushvalue(L, 2);
            if (lua_rawget(L, lua_upvalueindex(1)) == LUA_TNIL)
            {
                return luaL_error(L, "%s has no value '%s'", lua_tostring(L, lua_upvalueindex(2)), Shown(ToString(L, 2)).c_str());
            }
            return 1;
        }
        int ParamsNewIndex(lua_State* L)
        {
            return luaL_error(L, "%s is read-only (the archive's values: entities/enemy_ai/)", lua_tostring(L, lua_upvalueindex(1)));
        }

        // A tree of the dotted names' values
        struct Node
        {
            std::vector<std::pair<std::string, Node>> children;
            int64_t value = 0;
            bool leaf = false;
            Node& Child(const std::string& key)
            {
                for (auto& [name, child] : children)
                {
                    if (name == key)
                    {
                        return child;
                    }
                }
                return children.emplace_back(key, Node{}).second;
            }
        };

        // node as a read-only table (an empty proxy whose __index reads the data)
        void PushNode(lua_State* L, const Node& node, const std::string& path)
        {
            lua_createtable(L, 0, static_cast<int>(node.children.size())); // the data
            for (const auto& [name, child] : node.children)
            {
                if (child.leaf)
                {
                    lua_pushinteger(L, child.value);
                }
                else
                {
                    PushNode(L, child, path + "." + name);
                }
                lua_setfield(L, -2, name.c_str());
            }
            const int data = lua_gettop(L);
            lua_newtable(L); // the proxy
            lua_createtable(L, 0, 3);
            lua_pushvalue(L, data);
            lua_pushstring(L, path.c_str());
            lua_pushcclosure(L, ParamsIndex, 2);
            lua_setfield(L, -2, "__index");
            lua_pushstring(L, path.c_str());
            lua_pushcclosure(L, ParamsNewIndex, 1);
            lua_setfield(L, -2, "__newindex");
            lua_pushboolean(L, 0);
            lua_setfield(L, -2, "__metatable");
            lua_setmetatable(L, -2);
            lua_remove(L, data);
        }
    }

    lua_CFunction AiMethod(std::string_view key)
    {
        if (key == "on_tick")
        {
            return Guarded<OnTick>;
        }
        if (key == "load_behaviour")
        {
            return Guarded<LoadBehaviour>;
        }
        if (key == "player_in_range")
        {
            return Guarded<PlayerInRange>;
        }
        if (key == "try_hit_player")
        {
            return Guarded<TryHitPlayer>;
        }
        if (key == "spawn_projectile")
        {
            return Guarded<SpawnProjectile>;
        }
        if (key == "teleport_beside_player")
        {
            return Guarded<TeleportBesidePlayer>;
        }
        if (key == "set_position")
        {
            return Guarded<SetPosition>;
        }
        if (key == "calc_hitbox")
        {
            return Guarded<CalcHitbox>;
        }
        if (key == "set_facing")
        {
            return Guarded<SetFacing>;
        }
        if (key == "position_valid")
        {
            return Guarded<PositionValid>;
        }
        if (key == "move_offscreen")
        {
            return Guarded<MoveOffscreen>;
        }
        // (API 14, CB12A)
        if (key == "direction_to_player")
        {
            return Guarded<DirectionToPlayer>;
        }
        if (key == "rotation_pose")
        {
            return Guarded<RotationPose>;
        }
        // (API 14, CB12B)
        if (key == "spawn_sprite")
        {
            return Guarded<AiSpawnSprite>;
        }
        if (key == "play_input")
        {
            return Guarded<AiPlayInput>;
        }
        return nullptr;
    }

    lua_CFunction AiPlayerMethod(std::string_view key)
    {
        return key == "load_behaviour" ? Guarded<PlayerLoadBehaviour> : nullptr;
    }

    void OpenAi(lua_State* L)
    {
        const luaL_Reg functions[] = {{"define", Guarded<Define>}, {"stock", Guarded<Stock>}, {"random", Guarded<Random>},
                                     {"load_sword_effect", Guarded<LoadSwordEffect>}, {"load_projectile_palette", Guarded<LoadProjectilePalette>},
                                     {"sound", Guarded<AiSound>}, {"inflict", Guarded<Inflict>}, {"remove_health", Guarded<RemoveHealth>},
                                     // (API 14, CB12B)
                                     {"screen_shake", Guarded<AiScreenShake>}, {"tile_swap", Guarded<AiTileSwap>},
                                     {"write_cram", Guarded<AiWriteCram>}, {"load_pal3_low", Guarded<AiLoadPal3Low>},
                                     {"playback", Guarded<AiPlayback>},
                                     {nullptr, nullptr}};
        luaL_newlib(L, functions);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, AI_TABLE);
        lua_setglobal(L, "ai");
    }

    void OpenStockEnv(lua_State* L)
    {
        // What a stock body may name: Lua's base functions (not load, require, collectgarbage or
        // the log), its string, table, math and utf8 (copies, read-only), the engine's player
        // and the ai table (a copy: define, stock, random; common once the stock ai_common loads)
        static constexpr const char* BASE[] = {"assert", "error", "getmetatable", "ipairs", "next", "pairs", "pcall", "rawequal",
                                               "rawget", "rawlen", "select", "setmetatable", "tonumber", "tostring", "type",
                                               "xpcall", "_VERSION", "player"};
        static constexpr const char* LIBRARIES[] = {"string", "table", "math", "utf8"};
        lua_newtable(L); // the environment's data
        const int data = lua_gettop(L);
        lua_pushglobaltable(L);
        const int globals = lua_gettop(L);
        for (const char* name : BASE)
        {
            lua_getfield(L, globals, name);
            lua_setfield(L, data, name);
        }
        for (const char* name : LIBRARIES)
        {
            if (lua_getfield(L, globals, name) == LUA_TTABLE)
            {
                PushFrozenCopy(L, -1, (std::string("the stock enemy AI's ") + name).c_str());
                lua_setfield(L, data, name);
            }
            lua_pop(L, 1);
        }
        lua_getfield(L, LUA_REGISTRYINDEX, AI_TABLE);
        PushCopy(L, -1);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, STOCK_AI);
        PushReadOnly(L, -1, "the stock enemy AI's ai");
        lua_setfield(L, data, "ai");
        lua_pop(L, 3); // the copy, the ai table, the globals
        PushReadOnly(L, data, "the stock enemy AI's globals");
        lua_pushvalue(L, -1);
        lua_setfield(L, data, "_G");
        lua_setfield(L, LUA_REGISTRYINDEX, STOCK_ENV);
        lua_pop(L, 1);
    }

    bool IsStockAiSource(lua_State* L, const char* source)
    {
        const ScriptHost::Impl& host = HostOf(L);
        return source && host.ai_stock_chunks.find(std::string_view(source)) != host.ai_stock_chunks.end();
    }

    bool IsStockAiFunction(lua_State* L, int index)
    {
        if (!lua_isfunction(L, index) || lua_iscfunction(L, index) || HostOf(L).ai_stock_chunks.empty())
        {
            return false;
        }
        lua_Debug ar;
        lua_pushvalue(L, index);
        lua_getinfo(L, ">S", &ar);
        return IsStockAiSource(L, ar.source);
    }

    int RunAiBody(lua_State* L)
    {
        ScriptHost::Impl& host = HostOf(L);
        const auto* body = static_cast<const ScriptLibrary::AiBody*>(lua_touserdata(L, 1));
        const bool canonical = lua_toboolean(L, 2);
        const std::string& text = canonical ? body->canonical : body->text;
        const std::string chunk = canonical ? "=liblandstalker's " + body->name + ".lua" : "=" + body->path;
        Charge(L, ParseCost(text.size()));
        if (luaL_loadbufferx(L, text.data(), text.size(), chunk.c_str(), "t") != LUA_OK)
        {
            return lua_error(L);
        }
        // A body loaded as stock (the canonical text, or the archive's body that is it, with a stock
        // ai_common) runs in the stock environment: its _ENV, the chunk's only upvalue
        const bool stock = canonical || host.ai_loading_stock;
        if (stock)
        {
            host.ai_stock_chunks.insert(chunk);
            lua_getfield(L, LUA_REGISTRYINDEX, STOCK_ENV);
            if (!lua_setupvalue(L, -2, 1))
            {
                lua_pop(L, 1);
            }
        }
        // P: the values as nested read-only tables
        Node root;
        for (const auto& [name, value] : body->params)
        {
            Node* node = &root;
            std::size_t start = 0;
            for (std::size_t dot = name.find('.'); dot != std::string::npos; dot = name.find('.', start))
            {
                node = &node->Child(name.substr(start, dot - start));
                start = dot + 1;
            }
            Node& leaf = node->Child(name.substr(start));
            leaf.leaf = true;
            leaf.value = value;
        }
        PushNode(L, root, "P (" + body->name + ".yaml)");
        lua_call(L, 1, 1);
        if (body->name == "ai_common")
        {
            if (!lua_istable(L, -1))
            {
                return luaL_error(L, "%s returns no module table", body->path.c_str());
            }
            if (canonical || body->stock)
            {
                lua_pushvalue(L, -1);
                host.ai_stock["ai_common"] = luaL_ref(L, LUA_REGISTRYINDEX);
            }
            if (stock)
            {
                // The stock bodies' ai.common: a read-only copy, as it is now
                lua_getfield(L, LUA_REGISTRYINDEX, STOCK_AI);
                PushFrozenCopy(L, -2, "the stock enemy AI's ai.common");
                lua_setfield(L, -2, "common");
                lua_pop(L, 1);
            }
            if (!canonical)
            {
                lua_getfield(L, LUA_REGISTRYINDEX, AI_TABLE);
                lua_pushvalue(L, -2);
                lua_setfield(L, -2, "common");
                lua_pop(L, 1);
            }
        }
        else if (canonical ? !host.ai_stock.count(body->name) : !host.ai_routines.count(body->name))
        {
            return luaL_error(L, "%s doesn't define its routine (return ai.define(\"%s\", {tick = ..., reset = ...}))",
                              canonical ? ("liblandstalker's " + body->name + ".lua").c_str() : body->path.c_str(), body->name.c_str());
        }
        lua_pop(L, 1);
        return 0;
    }
}
