#ifndef _WORLD_WORLD_H_
#define _WORLD_WORLD_H_

#include "WorldFields.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace world
{
    // The story's numbers besides the flags and the items: g_Gold, Player_CurrentHealth and
    // Player_MaxHealth (GAME_STATE: in the game's units, $100 a heart), and the room's index; and
    // g_ControllerPlayback's word (PLAYBACK: the input byte, then g_ControllerPlaybackTimer), which
    // the conditions read, and the Lua API from level 3 (game.playback: written only as a room's
    // entities spawn)
    // API 2 adds (LUA_STATE) the player's status byte (STATUS_NOHEAL...), the frames played, the
    // sword's charge, and the serial of the room (counts the rooms entered this session: a handle's)
    // API 3 adds (LUA_STATE) g_OriginalRoom (the room asked for at the last room change that wrote
    // it) and g_BGM (the track playing: as a room's entities spawn, still the previous room's)
    enum class Story : uint8_t
    {
        GOLD, HEALTH, MAX_HEALTH, ROOM, PLAYBACK, STATUS, PLAY_FRAMES, SWORD_CHARGE, ROOM_SERIAL, ORIGINAL_ROOM, MUSIC
    };
    // API 3's writes of a room's spawn records (docs/lua_api.md, Room spawn), which only a world over
    // them takes (World::Spawning: room_spawn and the room actions' lua: entries), each as the game's
    // code writes the record: X and Y the cell bytes (the sub-cell and Init* kept; an X with bit 7
    // ends the list, $7F parks it by X), Z the word, HIDDEN StateFlags' SF_HIDDEN alone (a BOOL),
    // PARKED_X the X byte $7F (the value ignored), BEHAVIOUR_WORD the BehavParam:BehavCmd word,
    // END_LIST the X:Y word $FFFF (the value ignored)
    enum class SpawnField : uint8_t { X, Y, Z, HIDDEN, PARKED_X, BEHAVIOUR_WORD, END_LIST };
    // A retype's values (the room actions' retype): SpriteType (Dialogue's low byte), SpriteGraphic,
    // the palette line (0-3; the game's ORs TSBF_PALETTE: 3), Height and RotationAndSize, raw
    struct SpawnRetype
    {
        int64_t type = 0, graphic = 0, palette = 3, height = 0, rotation_and_size = 0;
    };
    // Thrown by a spawn-time write (SpawnField, SpawnRetype) to a world that isn't over the spawn
    // records (the Lua API checks Spawning first, naming what was written)
    struct NotSpawning : std::logic_error
    {
        NotSpawning() : std::logic_error("written only as the room's entities spawn (room_spawn)") {}
    };
    // A write a world refuses by design, its message whole ("entity.hostile can't be written as the
    // room's entities spawn ..."): the Lua API raises it as it is, not as an engine error
    struct Refused : std::invalid_argument
    {
        using std::invalid_argument::invalid_argument;
    };
    // How long a declared value lasts: saved with the game; kept from the game's start (or a load)
    // to its end, not saved; or back to its initial value as each room loads
    enum class Lifetime : uint8_t { SAVED, SESSION, ROOM };

    // One frame's view of the game for a condition or a script: reads, writes, and their undo. The
    // engine's is EngineWorld (src/EngineWorld.h, over a behaviour command's Context); the tests'
    // reference model has RamWorld (tests/reference/ram_world.h, over the game's RAM). Every write
    // is kept until RollBack or the end of the frame: a Lua call is all or nothing (Mark, then
    // RollBack(mark) if it fails), and so is a behaviour tick that is undone.
    class World
    {
    public:
        virtual ~World() = default;
        // The Feature bits this world keeps: a read or write of another throws Unsupported (the
        // callers check, from FieldInfo::needs and each call's own)
        virtual uint32_t Available() const = 0;
        // Every room entity, in room order: no cap
        virtual int EntityCount() const = 0;
        // A field of a body (PLAYER, or a slot) in the field's encoding (Kind). The caller checks
        // that the field is on that body. A slot at or past EntityCount reads as a cleared slot:
        // zero fields, not hostile, not parked, standing on nothing.
        virtual int64_t Read(int body, Field field) const = 0;
        // A writable field (FieldInfo::writable: a BOOL, 0 or 1) of a body in the room. Any slot at
        // or past EntityCount changes nothing: one past the room's a condition can name, and any
        // other a stale Lua handle (an entity of another room) can, in a world without LUA_STATE
        virtual void Write(int body, Field field, int64_t value) = 0;
        // HideSprite (enemyaicommon.asm:20-22) on a slot in the room (likewise)
        virtual void Hide(int body) = 0;
        // g_Flags (GAME_STATE): ids below FlagCount
        virtual uint32_t FlagCount() const = 0;
        virtual bool Flag(uint32_t id) const = 0;
        virtual void SetFlag(uint32_t id, bool set) = 0;
        // g_Inventory (GAME_STATE): how many of item (0 for one never carried), and whether it has
        // ever been carried; item below ItemLimit
        virtual uint32_t ItemLimit() const = 0;
        virtual int ItemCount(uint16_t item) const = 0;
        virtual bool ItemCarried(uint16_t item) const = 0;
        virtual int64_t Read(Story story) const = 0;
        // A declared value (MEMORY) by its key ("lua.<name>", "condition.<id>.<name>"): nullopt if
        // never written (its declared initial value then)
        virtual std::optional<int64_t> Value(Lifetime lifetime, std::string_view key) const = 0;
        virtual void SetValue(Lifetime lifetime, std::string_view key, int64_t value) = 0;
        // A sound command (trap #0): after the frame's earlier ones, in order
        virtual void Sound(uint8_t id) = 0;
        // A number from 0 to range - 1 (range 1-$FFFF), from the game's g_RNG in the frame's order
        // (GenerateRandomNumber: GameRandom::Next)
        virtual int Random(int range) = 0;
        // A body for messages: "player", "Entity 3 (Crate)"; any slot, at or past EntityCount too
        virtual std::string Describe(int body) const = 0;

        // API 2's (docs/lua_api.md), LUA_STATE: a world without them (the tests' reference model)
        // throws Unsupported. A story value written (GOLD, HEALTH, MAX_HEALTH, STATUS: in range,
        // the caller checks); g_ChestOpenFlags and g_RoomVisitedFlags by index; an item given as
        // the game's GetItem gives it, or taken (one of it; false if there is none); the item in an
        // equipment slot (0-3: sword, armour, boots, ring), or nullopt; an entity type's name
        virtual void Write(Story, int64_t) { throw Unsupported{LUA_STATE}; }
        virtual uint32_t ChestCount() const { throw Unsupported{LUA_STATE}; }
        virtual bool Chest(uint32_t) const { throw Unsupported{LUA_STATE}; }
        virtual void SetChest(uint32_t, bool) { throw Unsupported{LUA_STATE}; }
        virtual uint32_t RoomCount() const { throw Unsupported{LUA_STATE}; }
        virtual bool RoomVisited(uint32_t) const { throw Unsupported{LUA_STATE}; }
        virtual void SetRoomVisited(uint32_t, bool) { throw Unsupported{LUA_STATE}; }
        virtual void GiveItem(uint16_t) { throw Unsupported{LUA_STATE}; }
        virtual bool TakeItem(uint16_t) { throw Unsupported{LUA_STATE}; }
        virtual std::optional<uint16_t> Equipped(int) const { throw Unsupported{LUA_STATE}; }
        virtual std::string TypeName(int) const { return {}; }
        // API 3's: whether this world is over a room's spawn records as its entities spawn (the
        // room_spawn hook, the room actions' lua: entries), and their writes (SpawnField,
        // SpawnRetype), on a slot below EntityCount (the caller's check). Any other world throws
        // NotSpawning: mid-frame such a write would need the body's position, hitbox and lift
        // worked out again. (Story::PLAYBACK's write, Write(Story), likewise.)
        virtual bool Spawning() const { return false; }
        virtual void WriteSpawn(int, SpawnField, int64_t) { throw NotSpawning{}; }
        virtual void Retype(int, const SpawnRetype&) { throw NotSpawning{}; }
        // Where the writes stand now, and the undo of every write since (newest first: bodies,
        // flags, values, sounds and the random numbers)
        virtual std::size_t Mark() = 0;
        virtual void RollBack(std::size_t mark) = 0;
    };
}

#endif // _WORLD_WORLD_H_
