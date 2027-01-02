#ifndef _WORLD_WORLD_H_
#define _WORLD_WORLD_H_

#include "WorldFields.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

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
        GOLD, HEALTH, MAX_HEALTH, ROOM, PLAYBACK, STATUS, PLAY_FRAMES, SWORD_CHARGE, ROOM_SERIAL, ORIGINAL_ROOM, MUSIC,
        DEFENCE, // (API 7) Player_Defence: the armour worn's (GameRules::PlayerDefence), read only
        // (API 9) g_ParalysisTimer and g_PoisonHitsLeft (combat/Status.h), read only, with the status
        // effects run (PLAYER_STATUS)
        PARALYSIS_TIMER,
        POISON_HITS_LEFT,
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
        // Every room entity, in room order: no cap. The existence bound: a body below it is in the
        // room's table, its bytes kept, whether or not the list ends before it (Read, Write, Hide).
        virtual int EntityCount() const = 0;
        // The entities in the sprite list: those before the first whose X:Y word ends it (a negative
        // X: SpriteBody::list_end, made at run time by UnlockDoor or a cutscene), at most EntityCount.
        // The bound of a walk that stops at the end (the game's bmi on the X word: TA_01, TA_02 and
        // TA_62's scans, the conditions' "every entity"; Lua's entity_count and entities).
        virtual int ListLength() const = 0;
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
        // (API 5) SetItemQuantity: count (-1 never carried, or more), clamped to the item's maximum
        virtual void SetItemCount(uint16_t, int) { throw Unsupported{LUA_STATE}; }
        virtual std::optional<uint16_t> Equipped(int) const { throw Unsupported{LUA_STATE}; }
        virtual std::string TypeName(int) const { return {}; }
        // API 3's: whether this world is over a room's spawn records as its entities spawn (the
        // room_spawn hook, the room actions' lua: entries), and their writes (SpawnField,
        // SpawnRetype), on a slot below EntityCount (the caller's check). Any other world throws
        // NotSpawning: mid-frame such a write would need the body's position, hitbox and lift
        // worked out again.
        virtual bool Spawning() const { return false; }
        virtual void WriteSpawn(int, SpawnField, int64_t) { throw NotSpawning{}; }
        virtual void Retype(int, const SpawnRetype&) { throw NotSpawning{}; }
        // API 4's, PLAYBACK (a world without the player's controller playback throws Unsupported):
        // where the playback stands (its offset in the table, the sequence and step it is in, or
        // -1 and 0, and who last started, wrote or stopped it: "none", "door", "ice", "behaviour:2"
        // (a room slot), "cutscene", "recoil", "death", "stun", "room", "lua", "scenario", "debug",
        // "guard"); the archive's sequences, each step's buttons and timer ($FE a hold); and the
        // behaviours' two commands by Lua: PlaybackInput (sequence below the sequences' count, the
        // caller's check) and LockPlayerInput, the player's action cleared with it. Its word,
        // g_ControllerPlayback, is Read and Write(Story::PLAYBACK) (the cutscenes' raw write: the
        // offset kept). Every write's owner is Lua's.
        struct PlaybackView
        {
            uint32_t offset = 0;
            int64_t sequence = -1;
            int64_t step = 0;
            std::string owner;
        };
        struct PlaybackStep
        {
            uint8_t buttons = 0;
            uint8_t timer = 0;
        };
        virtual PlaybackView ReadPlayback() const { throw Unsupported{PLAYBACK}; }
        virtual std::vector<std::vector<PlaybackStep>> PlaybackSequences() const { throw Unsupported{PLAYBACK}; }
        virtual void PlayInput(uint32_t) { throw Unsupported{PLAYBACK}; }
        virtual void LockPlayerInput() { throw Unsupported{PLAYBACK}; }
        // (API 7) The player's pending hit written as the game's sources write it (g_PlayerPendingHit,
        // Player_AttackStrength): a contact ($80, the recoil from the facing they have) without a
        // direction, else a directed hit ($40 | direction, 0-3: NE, SE, SW, NW, the way it moves, as
        // ApplyContactDamage's), which :42's ProcessPlayerDamage takes (or the hurt timer drops)
        virtual void QueueHit(uint16_t, std::optional<uint8_t>) { throw Unsupported{PLAYER_STATUS}; }
        // (API 8) PlayerDeath now, as the grab drains run it (combat.asm:846-855): the hurt timer and
        // the pending hit cleared, g_PlayerAnimation 1 (the collapse from the next :45), the death's
        // playback and sound, g_PlayerStatus cleared
        virtual void Faint() { throw Unsupported{PLAYER_STATUS}; }
        // (API 9) AddStatusEffect of g_PlayerStatus' bit now (playerstats.asm:9-44): refused,
        // silently, while the ring that wards it off is worn; else its sound, the bit set, the
        // poison's or the paralysis' counters started. Whether it was applied.
        virtual bool Inflict(uint8_t) { throw Unsupported{PLAYER_STATUS}; }
        // (API 10) The enemy AI's kit (ENEMY_AI: docs/lua_api.md, Enemy AI), on the slot whose AI runs:
        // CheckPlayerInRange (enemyaicommon.asm:183-271): whether the player's centre is in the box
        // around (x, y) that reaches ahead along the slot's facing, behind it and to either side (X
        // and Y only); TryHitPlayer (:48-180): the slot's attack box (reach ahead, behind, each side,
        // its Z span) against the player's hitbox, and on a hit the player's pending hit ($40 | its
        // facing) and the slot's AttackStrength queued (true); LoadSpriteBehaviour: the behaviour
        // script of that index from its start; and OnTick: the slot's behaviour script ticks now (its
        // $2B, RunSpecialAI, runs its AI's B routine inside)
        virtual bool PlayerInRange(int, uint16_t, uint16_t, uint16_t, uint16_t, uint16_t) const { throw Unsupported{ENEMY_AI}; }
        virtual bool TryHitPlayer(int, uint16_t, uint16_t, uint16_t) { throw Unsupported{ENEMY_AI}; }
        virtual void LoadBehaviour(int, uint16_t) { throw Unsupported{ENEMY_AI}; }
        virtual void OnTick(int) { throw Unsupported{ENEMY_AI}; }
        // OnTick for a caller that can wait (an enemy AI's own tick): true if a cutscene or a text its
        // script starts holds the frame inside the slot's tick, where OnTick would refuse the command.
        // The caller then waits (ScriptHost::ResumeAi), the slot's tick over by the time it goes on.
        virtual bool OnTickHeld(int body)
        {
            OnTick(body);
            return false;
        }
        // (API 13, CB9) ValidateSpritePosition (gravity.asm:241-265) for the slot as it stands: no
        // sprite overlapping its box (CheckForCollision) and no floor above its z (GetHighestFloorUnder):
        // true where the game's carry is clear. MoveSpriteOffscreen (enemyaicommon.asm:9-16): X, Y
        // and the high bytes of its centre and its box's x range at $7F (parked; not hidden). And
        // RemoveHealth on the player (stats.asm: Player_CurrentHealth less the amount, 0 at least),
        // their health left: the drains' (with lea Player_X,a5)
        virtual bool PositionValid(int) const { throw Unsupported{ENEMY_AI}; }
        virtual void MoveOffscreen(int) { throw Unsupported{ENEMY_AI}; }
        virtual uint16_t RemoveHealth(uint16_t) { throw Unsupported{PLAYER_STATUS}; }
        // (API 13, CB10) The casters' kit. SpawnProjectile (SpawnSmallProjectile, enemyai.asm): a free
        // sprite slot (FindFreeSpriteSlot, the spawn slots combat.yaml's spawn.slots counts) made the
        // projectile of that kind (1-based: _projectileGraphics' types) one cell ahead of the slot,
        // with its facing, that attack strength, its behaviour ($21C) and InitSpawnedSprite's set
        // up; false (carry) when every slot is taken. TeleportBesidePlayer (enemyai.asm): the slot
        // put 3-9 cells (random) to one side of the player at their Z, its box that height, and
        // whether ValidateSpritePosition took it (true: the game's carry set; false: Z $100, the
        // place kept). SetPosition: X/SubX and Y/SubY from fine words (x*16 + sub). CalcHitbox:
        // CalcSpriteHitbox (its centre and box from X, Y and Z). SetFacingBits: RotationAndSize's
        // facing bits alone (RotateFacingCW/CCW's write: no pose). LoadSwordEffect:
        // LoadMagicSwordEffect of that sword item into VRAM at that address ($9880: the flames the
        // burn overlay draws). LoadProjectilePalette: LoadProjectilePalette's entry (1-based) into
        // CRAM lines 3 and 1.
        virtual bool SpawnProjectile(int, uint8_t, uint16_t) { throw Unsupported{ENEMY_AI}; }
        virtual bool TeleportBesidePlayer(int, uint16_t) { throw Unsupported{ENEMY_AI}; }
        virtual void SetPosition(int, uint16_t, uint16_t) { throw Unsupported{ENEMY_AI}; }
        virtual void CalcHitbox(int) { throw Unsupported{ENEMY_AI}; }
        virtual void SetFacingBits(int, uint8_t) { throw Unsupported{ENEMY_AI}; }
        virtual void LoadSwordEffect(uint16_t, uint8_t) { throw Unsupported{ENEMY_AI}; }
        virtual void LoadProjectilePalette(uint8_t) { throw Unsupported{ENEMY_AI}; }
        // (API 14, CB12A) RotationPose: jsr j_SetSpriteRotationAnimFlags with a1 the slot and d1 the
        // way (0-3: NE, SE, SW, NW, the facing bits' order): AnimationIndex 0, or 4 facing the camera
        // (SE, SW) unless IF_NO_ROTATE as it is now, 8 more with AnimFlags 3, AnimationFrame 0, and
        // TS_HFLIP for SE and NW unless AF_SINGLE_ORIENT; a mimic's or a mushroom's graphic its
        // ambush pose instead (AnimationIndex $18, AIState $10, CombatFlags $40). RotationAndSize
        // isn't written (Mir's and Zak's poses toward the player)
        virtual void RotationPose(int, uint8_t) { throw Unsupported{ENEMY_AI}; }
        // (API 14, CB12B) The bosses' kit. SpawnSprite: FindFreeSpriteSlot (as SpawnProjectile's) and
        // the slot made a sprite as Ifrit's and Gola's own _spawnFireball write it: X and SubX from
        // fine_x ((fine_x >> 4) & $FF, fine_x & $F; Y alike), RotationAndSize the facing (0-3) alone,
        // AttackStrength, Z, TileSource (its palette line bits 13-14, TS_HFLIP bit 11),
        // BehaviourLUTIndex, Speed, FallRate $80 without gravity, InitSpawnedSprite of the type, then
        // CF_INVINCIBLE and IF_HOSTILE (InteractFlags and InitInteractFlags): the slot, or NOBODY (the
        // carry: every slot taken). LastSpawned: the slot the last SpawnProjectile or SpawnSprite of
        // this AI call took (NOBODY before one). ScreenShake (screenshake.asm): the 128-VBlank block,
        // run inside the call (the frames after it frozen; each VBlank's g_RNG step taken now).
        // EnemyPlayInput: PlaybackInput of that sequence by the slot's AI (the stun: its owner the
        // enemy's). TileSwap: j_DoTileSwap with that d0 ((trigger + 1) * 8: the room's tile swap of that
        // trigger, as a script's; another byte names none, the game hangs: refused). WriteCram:
        // a VDP write of a colour to CRAM line 0's entry (Gola's backdrop and colour 15: CRAM alone,
        // the palettes in RAM keep theirs, until the next palette upload). LoadPal3Low: LoadPal3Low
        // (projectilepal2.asm): ProjectilePalette2's four colours into line 3's colours 2-5 (CRAM and
        // g_Pal3Base/g_Pal3Active)
        struct SpriteSpawn
        {
            uint8_t type = 0;
            uint16_t fine_x = 0;
            uint16_t fine_y = 0;
            uint8_t facing = 0;
            uint16_t strength = 0;
            uint16_t z = 0;
            uint16_t tiles = 0;
            uint16_t behaviour = 0;
            uint8_t speed = 0;
            bool gravity = true;
        };
        virtual int SpawnSprite(int, const SpriteSpawn&) { throw Unsupported{ENEMY_AI}; }
        virtual int LastSpawned() const { throw Unsupported{ENEMY_AI}; }
        virtual void ScreenShake() { throw Unsupported{ENEMY_AI}; }
        virtual void EnemyPlayInput(int, uint32_t) { throw Unsupported{PLAYBACK}; }
        virtual void TileSwap(uint16_t) { throw Unsupported{ENEMY_AI}; }
        virtual void WriteCram(uint8_t, uint16_t) { throw Unsupported{ENEMY_AI}; }
        virtual void LoadPal3Low() { throw Unsupported{ENEMY_AI}; }
        // (API 16) SwapSpriteAppearance (dialogueactionshelpers.asm:24-70) on two entities of the room, as
        // a cutscene's swap_appearance runs it: everything they look like goes across, where they are and
        // their scripts stay. Entities only (the caller's check)
        virtual void SwapAppearance(int, int) { throw Unsupported{LUA_STATE}; }
        // API 6's, GAME_STATE (and LUA_STATE in Lua): Friday's overlay animation as it stands
        // (GameState::Transient::Friday, friday/Friday.h), read only: her state (g_FridayAnimation1,
        // fridayanim.inc's values, and its name: "OFF", "FLY_UP", ... "PATH_15"), the state to go to,
        // the count, and her sprite's X and Y (Y 0: not shown)
        struct FridayView
        {
            uint8_t current = 0;
            uint8_t next = 0;
            uint8_t framecount = 0;
            uint16_t x = 0;
            uint16_t y = 0;
            std::string state;
        };
        virtual FridayView ReadFriday() const { throw Unsupported{GAME_STATE}; }
        // Where the writes stand now, and the undo of every write since (newest first: bodies,
        // flags, values, sounds and the random numbers)
        virtual std::size_t Mark() = 0;
        virtual void RollBack(std::size_t mark) = 0;
    };
}

#endif // _WORLD_WORLD_H_
