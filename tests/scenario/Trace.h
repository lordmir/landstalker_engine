#ifndef _TESTS_SCENARIO_TRACE_H_
#define _TESTS_SCENARIO_TRACE_H_

// The per-frame trace of a scenario (design §9.4), the same for the engine's driver (through
// RoomSession, scenario_test.cpp) and the reference model's (ModelDriver.h): one JSON object per
// frame, one frame per line (JSONL), compared field by field.
//
//   {"frame": 0, "rng": 4660,
//    "player": {"cx": 552, "cy": 616, "z": 16, "head": 46, "facing": 128, "action": 16,
//               "fall_rate": 1, "jump_rate": 0, "speed": 2, "collided": false, "underneath": -1,
//               "floor": 16, "ground": 256},
//    "slots": [{"z": 47, "z_end": 62, "fall_rate": 1, "action": 16, "underneath": -1, "facing": 0,
//               "pose": [4, 0, 0], "cx": 568, "cy": 676, "speed": 4, "no_rotate": false,
//               "phase": 0, "jump_rate": 0, "state_flags": 0, "interact": 0, "x": 35, "y": 42,
//               "bhv": {"script": 48, "offset": 0, "cmd": 17, "param": 63, "stop": ""},
//               "health": 1024, "combat": 0, "ai_state": 0, "ai_counter": 0, "end": 0}, ...],
//    "pending_hit": {"strength": 512, "slot": 2, "code": 64} | null,
//    "floor_event": {"kind": "PIT", "riding": true, "fall_sound": false, "room": 193,
//                    "original": 192 | null} | null,
//    "sounds": ["jump", "land", "climb"], "effects": [5], "health": 1280,
//    "flags": "+313 -41", "tile_swaps": [0], "heightmap_hash": 2166136261, "map_hash": 2166136261,
//    "hurt_timer": 0, "special_animation": 0, "status": 0,
//    "controls": 9, "playback": {"word": 2321, "offset": 23} | null}
//
// - Values are the game's: cx/cy in sixteenths (CentreX/Y, so the sub-position is cx & 15), z and
//   head (HitBoxZEnd) as words, facing as RotationAndSize & $C0 (NE 0, SE 64, SW 128, NW 192),
//   action as QueuedAction (Player_Action for the player: its low nibble the walk bits, bit 4
//   falling, bit 5 jumping, bit 11 riding), underneath as a list index (0 the player, 1 the room's
//   first entity), -1 for none; floor the player's FloorHeight byte (the floor under them when
//   gravity last looked), ground their GroundHeight word (the heightmap word of their cell: its
//   level in the high byte, its floor type in the low).
// - rng: g_RNG after the frame (its VBlank included).
// - slots[k] is the room's entity k (list index k + 1), in room order, every entity, parked or not.
//   pose is [animation, frame, hflip] as SpritePose counts them (AnimationIndex / 4,
//   AnimationFrame / 4, TS_HFLIP); speed the Speed byte; no_rotate InteractFlags bit 0; phase
//   AnimPhase (the idle and walk cycles' count); jump_rate JumpRate (bit 7 a jump to start, bits
//   0-4 frames risen); state_flags StateFlags (bit 0 SF_HIDDEN); interact InteractFlags (bit 6
//   IF_NO_DRAW, bit 7 hostile); end 1 where the sprite list ends at the slot at run time (its X
//   word negative: UnlockDoor's $FFFF, a list_end_events entry; the engine's SpriteBody::list_end),
//   or as the room loaded where the release keeps the slots after a flag pass's end (no
//   FIX_SPRITE_HIDE: the slots behind it are listed too), the slot and those after it out of the
//   room until a spawn into it reopens the list.
// - x, y and bhv come from engine hooks (EngineHooks.h); null when the engine has none:
//   - x, y: the X and Y cell bytes (which a step's crossing moves, so not always cx >> 4);
//   - bhv: the behaviour script (BehaviourLUTPtr as the script whose bytes hold it and the byte
//     offset in it, BehavCmd, BehavParam; script -1, offset -1 for a cleared pointer, the loot's
//     clr.l BehaviourLUTPtr), and stop: "unsupported" from the tick the entity reached
//     a command the engine doesn't run (it stays on it for good), "loop" on a frame the same-tick
//     guard ended its tick (a goto chain that never reaches a command that ends a tick), "end" once
//     it ran past the last script, else "".
// - pending_hit: the player's contact hit pending after the frame (g_PlayerPendingHit, which the
//   game keeps until ProcessPlayerDamage, PlayerDeath, a cutscene or a load takes it: both sides
//   run ProcessPlayerDamage at :42, which takes or drops it the frame it's queued, so it's pending
//   after the frame only while g_PlayerAnimation holds it, or with no damage rules): its strength
//   (Player_AttackStrength, the last writer's), the sprite that last queued it, and the
//   g_PlayerPendingHit byte (code: $80 from QueueContactDamage, $40 | facing >> 6 from a hostile
//   mover; null when the engine has no hook). The slot is compared only when the strength isn't 0
//   (a later contact of strength 0 leaves the hit pending at 0; the model only logs hits of
//   non-zero strength).
// - floor_event: what ProcessFloorType started at :24 (the trace ends there: a room change): PIT,
//   ELEVATOR, CLIMB, DOOR (the doorways, FLOOR_DOOR and the edge exits), STAIRS or WARP_PAD. The
//   game changes rooms within that frame's GameLoop call, over many VBlanks; the frame traced ends
//   at the first (so a door's graphic's sound, SND_DoorLock, but not DoorWarp's after its Sleep).
//   room: g_CurrentRoom once the change has looked its room up (LookupWarpDestination, or the
//   pit's, platform's or ladder's, then CheckForRoomTransition: the story's variant), whenever in the
//   change that is; original: g_OriginalRoom as the change wrote it, null if it wrote none (a
//   doorway with no WarpTbl entry, which loads the same room again).
// - sounds: the player's sounds this frame: "jump" (SND_Jump), "land" (the landing sound,
//   playermovement.asm:820-823), "climb" (a ladder step's sound).
// - effects: the visual effects the frame started part-way through it (DoVisualEffect's ids: the
//   goddess statue's flash; a warp pad's, as the room change starts, is left out: the trace ends
//   there); health: the player's (Player_CurrentHealth) after the frame.
// - flags: the game's flags (g_Flags) the frame set ("+n") and cleared ("-n"), in flag order
//   (FlagChanges); tile_swaps: the triggers of the tile swaps the frame's scripts applied
//   (TriggerTileSwap), in order.
// - heightmap_hash, map_hash: the room's heightmap and map layers as the frame left them, hashed as
//   the game's 74x74 map buffers hold them (HashHeightmap, HashLayers: map space, $4000 and 0
//   outside the room's).
// - hurt_timer, special_animation, status: g_PlayerHurtTimer, g_PlayerAnimation and g_PlayerStatus'
//   ailments (its bits 0-4: STATUS_POISON to STATUS_NOHEAL) after the frame; a slot's health its
//   CurrentHealth word (CurrentSubHealth low), combat its CombatFlags (bit 0 CF_INVINCIBLE, 1
//   CF_WALK_BACKWARDS, 2 CF_DIED, 6 CF_ALT_ANIM_BANK), ai_state and ai_counter its AIState and
//   AICounter (API 10: the enemy AI's; a chest's AIState is its ChestIndex).
// - hit_taken: the hit ProcessPlayerDamage took at :42 (g_PlayerPendingHit as it found it, set:
//   a hit or the player's death), its strength (Player_AttackStrength), the slot it came from (-1
//   a damage floor's), code, and damage (CalculateEnemyDamageOutput's); null on other frames.
// - player_flags: the player's InteractFlags that combat keeps, after the frame: IF_NO_ROTATE ($01),
//   IF_HURT ($02) and IF_NO_DRAW ($40) (Player_InteractFlags & $43).
// - hit_effect: (CB10) the player's hit effect bits after the frame (Player_RenderFlags & 7:
//   RF_HIT_MAGIC, a fireball's burn, set by ApplyContactDamage, cleared at hurt stage $10).
// - controls: g_Controller1State as the frame's ProcessControlScript (:26) left it: the pad's
//   buttons (controls.inc's CTRLBF_*), or those the controller playback played; on the frame that
//   changes rooms (the trace ends at :24) the frame before's, which nothing has changed. playback:
//   the controller playback after the frame, g_ControllerPlayback's word and g_InputPlaybackAddr
//   less the table's start (InputPlayback, the archive's packed as the ROM holds it): on the frame
//   that changes rooms, as :24 left it (a door's walk started, the new room's :26 not yet run). Both
//   from engine hook 6 (EngineHooks.h).
// - watched: what the scenario watches (its watch:), by name, after the frame: "flag.<id>" (0 or 1,
//   the id as the scenario writes it) and "var.<name>" (a Lua variable's value, its initial while
//   unset); written only when there are any. watched_text: likewise, as text, the engine's alone
//   (not compared with the model).
// A field the engine has no hook for is compared only where the scenario runs behaviours (see
// FirstDivergence): there, a missing hook is a difference.

#include <algorithm>
#include <array>
#include <map>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace trace
{
    struct Player
    {
        int cx = 0, cy = 0, z = 0, head = 0, facing = 0, action = 0, fall_rate = 0, jump_rate = 0, speed = 0;
        bool collided = false;
        int underneath = -1;
        int floor = 0, ground = 0;
        bool operator==(const Player&) const = default;
    };

    // A room entity's behaviour script (see the top)
    struct Behaviour
    {
        int script = 0, offset = 0, cmd = 0, param = 0;
        std::string stop;
        bool operator==(const Behaviour&) const = default;
    };

    struct Slot
    {
        int z = 0, z_end = 0, fall_rate = 0, action = 0, underneath = -1, facing = 0;
        std::array<int, 3> pose{};
        int cx = 0, cy = 0, speed = 0;
        bool no_rotate = false;
        int phase = 0;
        int jump_rate = 0, state_flags = 0, interact = 0;
        std::optional<int> x, y;          // engine hook
        std::optional<Behaviour> bhv;     // engine hook
        int health = 0, combat = 0;
        int ai_state = 0, ai_counter = 0; // (API 10) AIState, AICounter: the enemy AI's
        int end = 0;                      // the list ends here (X word negative)
        bool operator==(const Slot&) const = default;
    };

    struct Hit
    {
        int strength = 0;
        int slot = -1;
        std::optional<int> code; // engine hook
    };

    struct FloorEvent
    {
        std::string kind; // PIT, ELEVATOR, CLIMB, DOOR, STAIRS, WARP_PAD
        bool riding = false;
        bool fall_sound = false;
        int room = -1;
        std::optional<int> original;
    };

    struct Frame
    {
        int frame = 0;
        int rng = 0;
        Player player;
        std::vector<Slot> slots;
        std::optional<Hit> pending_hit;
        std::optional<Hit> hit_taken;
        int hit_damage = 0; // hit_taken's damage
        std::optional<FloorEvent> floor_event;
        std::vector<std::string> sounds;
        std::vector<int> effects;
        int health = 0;
        std::string flags;
        std::vector<int> tile_swaps;
        uint32_t heightmap_hash = 0, map_hash = 0;
        std::map<std::string, int64_t> watched;
        std::map<std::string, std::string> watched_text; // the engine's alone (watch: sound's sound.sent)
        int hurt_timer = 0, special_animation = 0, status = 0;
        int player_flags = 0;
        int hit_effect = 0; // (CB10)
        std::optional<int> controls;                   // engine hook 6
        std::optional<std::pair<int, int>> playback;   // engine hook 6: word, offset
    };

    // The game's map buffers' cells a side (g_ForegroundBlocks, g_BackgroundBlocks, g_HeightMap:
    // a row is $94 bytes)
    constexpr int MAP_BUFFER_CELLS = 0x94 / 2;

    // FNV-1a, a word's bytes high first
    inline uint32_t HashWord(uint32_t hash, uint16_t word)
    {
        hash = (hash ^ static_cast<uint8_t>(word >> 8)) * 16777619u;
        return (hash ^ static_cast<uint8_t>(word)) * 16777619u;
    }
    constexpr uint32_t HASH_START = 2166136261u;
    // cell(x, y): the heightmap word at buffer cell (x, y) (map space), row by row
    template <class Cell> uint32_t HashHeightmap(const Cell& cell)
    {
        uint32_t hash = HASH_START;
        for (int y = 0; y < MAP_BUFFER_CELLS; ++y)
        {
            for (int x = 0; x < MAP_BUFFER_CELLS; ++x)
            {
                hash = HashWord(hash, cell(x, y));
            }
        }
        return hash;
    }
    // cell(background, x, y): a layer's block word, the foreground's buffer then the background's
    template <class Cell> uint32_t HashLayers(const Cell& cell)
    {
        uint32_t hash = HASH_START;
        for (const bool background : {false, true})
        {
            for (int y = 0; y < MAP_BUFFER_CELLS; ++y)
            {
                for (int x = 0; x < MAP_BUFFER_CELLS; ++x)
                {
                    hash = HashWord(hash, cell(background, x, y));
                }
            }
        }
        return hash;
    }

    // "+313 -41": the flags set and cleared, in flag order
    inline std::string FlagChanges(std::vector<uint16_t> set, std::vector<uint16_t> cleared)
    {
        std::vector<std::pair<uint16_t, char>> all;
        for (const uint16_t flag : set)
        {
            all.emplace_back(flag, '+');
        }
        for (const uint16_t flag : cleared)
        {
            all.emplace_back(flag, '-');
        }
        std::sort(all.begin(), all.end());
        std::string out;
        for (const auto& [flag, sign] : all)
        {
            out += (out.empty() ? "" : " ") + std::string(1, sign) + std::to_string(flag);
        }
        return out;
    }

    inline std::string Join(const std::vector<int>& values)
    {
        std::string out;
        for (const int value : values)
        {
            out += (out.empty() ? "" : " ") + std::to_string(value);
        }
        return out;
    }

    inline std::string Bool(bool value)
    {
        return value ? "true" : "false";
    }

    inline std::string Optional(const std::optional<int>& value)
    {
        return value ? std::to_string(*value) : "null";
    }

    inline std::string ToJson(const Frame& f)
    {
        const Player& p = f.player;
        std::string s = "{\"frame\": " + std::to_string(f.frame) + ", \"rng\": " + std::to_string(f.rng) +
                        ", \"player\": {\"cx\": " + std::to_string(p.cx) +
                        ", \"cy\": " + std::to_string(p.cy) + ", \"z\": " + std::to_string(p.z) +
                        ", \"head\": " + std::to_string(p.head) + ", \"facing\": " + std::to_string(p.facing) +
                        ", \"action\": " + std::to_string(p.action) + ", \"fall_rate\": " + std::to_string(p.fall_rate) +
                        ", \"jump_rate\": " + std::to_string(p.jump_rate) + ", \"speed\": " + std::to_string(p.speed) +
                        ", \"collided\": " + Bool(p.collided) + ", \"underneath\": " + std::to_string(p.underneath) +
                        ", \"floor\": " + std::to_string(p.floor) + ", \"ground\": " + std::to_string(p.ground) +
                        "}, \"slots\": [";
        for (std::size_t i = 0; i < f.slots.size(); ++i)
        {
            const Slot& t = f.slots[i];
            s += (i ? ", " : "") + std::string("{\"z\": ") + std::to_string(t.z) + ", \"z_end\": " + std::to_string(t.z_end) +
                 ", \"fall_rate\": " + std::to_string(t.fall_rate) + ", \"action\": " + std::to_string(t.action) +
                 ", \"underneath\": " + std::to_string(t.underneath) + ", \"facing\": " + std::to_string(t.facing) +
                 ", \"pose\": [" + std::to_string(t.pose[0]) + ", " + std::to_string(t.pose[1]) + ", " +
                 std::to_string(t.pose[2]) + "], \"cx\": " + std::to_string(t.cx) + ", \"cy\": " + std::to_string(t.cy) +
                 ", \"speed\": " + std::to_string(t.speed) + ", \"no_rotate\": " + Bool(t.no_rotate) +
                 ", \"phase\": " + std::to_string(t.phase) + ", \"jump_rate\": " + std::to_string(t.jump_rate) +
                 ", \"state_flags\": " + std::to_string(t.state_flags) + ", \"interact\": " + std::to_string(t.interact) +
                 ", \"x\": " + Optional(t.x) + ", \"y\": " + Optional(t.y) +
                 ", \"bhv\": " +
                 (t.bhv ? "{\"script\": " + std::to_string(t.bhv->script) + ", \"offset\": " + std::to_string(t.bhv->offset) +
                              ", \"cmd\": " + std::to_string(t.bhv->cmd) + ", \"param\": " + std::to_string(t.bhv->param) +
                              ", \"stop\": \"" + t.bhv->stop + "\"}"
                        : std::string("null")) +
                 ", \"health\": " + std::to_string(t.health) + ", \"combat\": " + std::to_string(t.combat) +
                 ", \"ai_state\": " + std::to_string(t.ai_state) + ", \"ai_counter\": " + std::to_string(t.ai_counter) +
                 ", \"end\": " + std::to_string(t.end) + "}";
        }
        s += "], \"pending_hit\": ";
        s += f.pending_hit ? "{\"strength\": " + std::to_string(f.pending_hit->strength) +
                                 ", \"slot\": " + std::to_string(f.pending_hit->slot) +
                                 ", \"code\": " + Optional(f.pending_hit->code) + "}"
                           : std::string("null");
        s += ", \"floor_event\": ";
        s += f.floor_event ? "{\"kind\": \"" + f.floor_event->kind + "\", \"riding\": " + Bool(f.floor_event->riding) +
                                 ", \"fall_sound\": " + Bool(f.floor_event->fall_sound) +
                                 ", \"room\": " + std::to_string(f.floor_event->room) +
                                 ", \"original\": " + Optional(f.floor_event->original) + "}"
                           : std::string("null");
        s += ", \"sounds\": [";
        for (std::size_t i = 0; i < f.sounds.size(); ++i)
        {
            s += (i ? ", \"" : "\"") + f.sounds[i] + "\"";
        }
        s += "], \"effects\": [";
        for (std::size_t i = 0; i < f.effects.size(); ++i)
        {
            s += (i ? ", " : "") + std::to_string(f.effects[i]);
        }
        s += "], \"health\": " + std::to_string(f.health);
        s += ", \"flags\": \"" + f.flags + "\", \"tile_swaps\": [";
        for (std::size_t i = 0; i < f.tile_swaps.size(); ++i)
        {
            s += (i ? ", " : "") + std::to_string(f.tile_swaps[i]);
        }
        s += "], \"heightmap_hash\": " + std::to_string(f.heightmap_hash) + ", \"map_hash\": " + std::to_string(f.map_hash);
        s += ", \"hurt_timer\": " + std::to_string(f.hurt_timer) + ", \"special_animation\": " +
             std::to_string(f.special_animation) + ", \"status\": " + std::to_string(f.status) +
             ", \"player_flags\": " + std::to_string(f.player_flags) + ", \"hit_effect\": " + std::to_string(f.hit_effect);
        s += ", \"hit_taken\": ";
        s += f.hit_taken ? "{\"strength\": " + std::to_string(f.hit_taken->strength) + ", \"slot\": " +
                               std::to_string(f.hit_taken->slot) + ", \"code\": " + Optional(f.hit_taken->code) +
                               ", \"damage\": " + std::to_string(f.hit_damage) + "}"
                         : std::string("null");
        s += ", \"controls\": " + Optional(f.controls) + ", \"playback\": " +
             (f.playback ? "{\"word\": " + std::to_string(f.playback->first) + ", \"offset\": " +
                               std::to_string(f.playback->second) + "}"
                         : std::string("null"));
        if (!f.watched.empty())
        {
            s += ", \"watched\": {";
            bool first = true;
            for (const auto& [name, value] : f.watched)
            {
                s += (first ? "\"" : ", \"") + name + "\": " + std::to_string(value);
                first = false;
            }
            s += "}";
        }
        if (!f.watched_text.empty())
        {
            s += ", \"watched_text\": {";
            bool first = true;
            for (const auto& [name, value] : f.watched_text)
            {
                s += (first ? "\"" : ", \"") + name + "\": \"" + value + "\"";
                first = false;
            }
            s += "}";
        }
        return s + "}";
    }

    // The first frame and field where two traces differ, with both values
    struct Divergence
    {
        int frame = 0;
        std::string field;
        std::string engine;
        std::string model;
    };

    // The text of an engine hook's missing value (see EngineHooks.h)
    inline const std::string HOOK_MISSING = "(no engine hook)";

    // hooks: whether a field the engine has no hook for (null in its trace) is a difference (where
    // the scenario runs behaviours) or left out of the comparison (where it doesn't, or the model
    // runs without them: what the engine can't show then can't differ)
    inline std::optional<Divergence> FirstDivergence(const std::vector<Frame>& engine, const std::vector<Frame>& model,
                                                     bool hooks)
    {
        const std::size_t frames = std::min(engine.size(), model.size());
        for (std::size_t n = 0; n < frames; ++n)
        {
            const Frame& e = engine[n];
            const Frame& m = model[n];
            const auto differ = [&](const std::string& field, const std::string& a, const std::string& b)
            { return std::optional<Divergence>(Divergence{e.frame, field, a, b}); };
            const auto num = [](int v) { return std::to_string(v); };
#define TRACE_FIELD(name, a, b)                                                                                        \
    if ((a) != (b))                                                                                                    \
    return differ(name, num(a), num(b))
            // An engine hook's field: compared if the engine has it, else a difference only with hooks
#define TRACE_HOOK(name, a, b)                                                                                         \
    if ((a).has_value() || hooks)                                                                                      \
    {                                                                                                                  \
        if (!(a).has_value() && (b).has_value())                                                                       \
            return differ(name, HOOK_MISSING, num(*(b)));                                                              \
        if ((a) != (b))                                                                                                \
            return differ(name, (a) ? num(*(a)) : "null", (b) ? num(*(b)) : "null");                                   \
    }
            TRACE_FIELD("rng", e.rng, m.rng);
            // What the frame played, before what it did with it
            TRACE_HOOK("controls", e.controls, m.controls);
            if (e.playback || hooks)
            {
                if (!e.playback && m.playback)
                {
                    return differ("playback", HOOK_MISSING, num(m.playback->first));
                }
                if (e.playback && m.playback)
                {
                    TRACE_FIELD("playback.word", e.playback->first, m.playback->first);
                    TRACE_FIELD("playback.offset", e.playback->second, m.playback->second);
                }
            }
            TRACE_FIELD("player.cx", e.player.cx, m.player.cx);
            TRACE_FIELD("player.cy", e.player.cy, m.player.cy);
            TRACE_FIELD("player.z", e.player.z, m.player.z);
            TRACE_FIELD("player.head", e.player.head, m.player.head);
            TRACE_FIELD("player.facing", e.player.facing, m.player.facing);
            TRACE_FIELD("player.action", e.player.action, m.player.action);
            TRACE_FIELD("player.fall_rate", e.player.fall_rate, m.player.fall_rate);
            TRACE_FIELD("player.jump_rate", e.player.jump_rate, m.player.jump_rate);
            TRACE_FIELD("player.speed", e.player.speed, m.player.speed);
            TRACE_FIELD("player.collided", e.player.collided, m.player.collided);
            TRACE_FIELD("player.underneath", e.player.underneath, m.player.underneath);
            TRACE_FIELD("player.ground", e.player.ground, m.player.ground);
            TRACE_FIELD("slots", static_cast<int>(e.slots.size()), static_cast<int>(m.slots.size()));
            for (std::size_t k = 0; k < e.slots.size(); ++k)
            {
                const Slot& a = e.slots[k];
                const Slot& b = m.slots[k];
                const std::string at = "slots[" + std::to_string(k) + "].";
                TRACE_FIELD(at + "z", a.z, b.z);
                TRACE_FIELD(at + "z_end", a.z_end, b.z_end);
                TRACE_FIELD(at + "fall_rate", a.fall_rate, b.fall_rate);
                TRACE_FIELD(at + "action", a.action, b.action);
                TRACE_FIELD(at + "underneath", a.underneath, b.underneath);
                TRACE_FIELD(at + "facing", a.facing, b.facing);
                TRACE_FIELD(at + "pose.animation", a.pose[0], b.pose[0]);
                TRACE_FIELD(at + "pose.frame", a.pose[1], b.pose[1]);
                TRACE_FIELD(at + "pose.hflip", a.pose[2], b.pose[2]);
                TRACE_FIELD(at + "cx", a.cx, b.cx);
                TRACE_FIELD(at + "cy", a.cy, b.cy);
                TRACE_FIELD(at + "speed", a.speed, b.speed);
                TRACE_FIELD(at + "no_rotate", a.no_rotate, b.no_rotate);
                TRACE_FIELD(at + "phase", a.phase, b.phase);
                TRACE_FIELD(at + "jump_rate", a.jump_rate, b.jump_rate);
                TRACE_FIELD(at + "state_flags", a.state_flags, b.state_flags);
                TRACE_FIELD(at + "interact", a.interact, b.interact);
                TRACE_FIELD(at + "health", a.health, b.health);
                TRACE_FIELD(at + "combat", a.combat, b.combat);
                TRACE_FIELD(at + "ai_state", a.ai_state, b.ai_state);
                TRACE_FIELD(at + "ai_counter", a.ai_counter, b.ai_counter);
                TRACE_FIELD(at + "end", a.end, b.end);
                TRACE_HOOK(at + "x", a.x, b.x);
                TRACE_HOOK(at + "y", a.y, b.y);
                if (a.bhv || hooks)
                {
                    if (!a.bhv && b.bhv)
                    {
                        return differ(at + "bhv", HOOK_MISSING, "script " + num(b.bhv->script));
                    }
                    if (a.bhv && b.bhv)
                    {
                        TRACE_FIELD(at + "bhv.script", a.bhv->script, b.bhv->script);
                        TRACE_FIELD(at + "bhv.offset", a.bhv->offset, b.bhv->offset);
                        TRACE_FIELD(at + "bhv.cmd", a.bhv->cmd, b.bhv->cmd);
                        TRACE_FIELD(at + "bhv.param", a.bhv->param, b.bhv->param);
                        if (a.bhv->stop != b.bhv->stop)
                        {
                            return differ(at + "bhv.stop", a.bhv->stop, b.bhv->stop);
                        }
                    }
                }
            }
            TRACE_FIELD("pending_hit", e.pending_hit.has_value(), m.pending_hit.has_value());
            if (e.pending_hit)
            {
                TRACE_FIELD("pending_hit.strength", e.pending_hit->strength, m.pending_hit->strength);
                if (e.pending_hit->strength != 0)
                {
                    TRACE_FIELD("pending_hit.slot", e.pending_hit->slot, m.pending_hit->slot);
                }
                TRACE_HOOK("pending_hit.code", e.pending_hit->code, m.pending_hit->code);
            }
            TRACE_FIELD("floor_event", e.floor_event.has_value(), m.floor_event.has_value());
            if (e.floor_event)
            {
                if (e.floor_event->kind != m.floor_event->kind)
                {
                    return differ("floor_event.kind", e.floor_event->kind, m.floor_event->kind);
                }
                TRACE_FIELD("floor_event.riding", e.floor_event->riding, m.floor_event->riding);
                TRACE_FIELD("floor_event.fall_sound", e.floor_event->fall_sound, m.floor_event->fall_sound);
                TRACE_FIELD("floor_event.room", e.floor_event->room, m.floor_event->room);
                TRACE_FIELD("floor_event.original", e.floor_event->original.value_or(-1), m.floor_event->original.value_or(-1));
            }
            if (e.sounds != m.sounds)
            {
                const auto join = [](const std::vector<std::string>& v)
                {
                    std::string s;
                    for (const auto& x : v)
                    {
                        s += (s.empty() ? "" : " ") + x;
                    }
                    return s;
                };
                return differ("sounds", join(e.sounds), join(m.sounds));
            }
            if (e.effects != m.effects)
            {
                return differ("effects", Join(e.effects), Join(m.effects));
            }
            TRACE_FIELD("health", e.health, m.health);
            TRACE_FIELD("hurt_timer", e.hurt_timer, m.hurt_timer);
            TRACE_FIELD("special_animation", e.special_animation, m.special_animation);
            TRACE_FIELD("status", e.status, m.status);
            TRACE_FIELD("player_flags", e.player_flags, m.player_flags);
            TRACE_FIELD("hit_effect", e.hit_effect, m.hit_effect);
            TRACE_FIELD("hit_taken", e.hit_taken.has_value(), m.hit_taken.has_value());
            if (e.hit_taken)
            {
                TRACE_FIELD("hit_taken.strength", e.hit_taken->strength, m.hit_taken->strength);
                TRACE_FIELD("hit_taken.slot", e.hit_taken->slot, m.hit_taken->slot);
                TRACE_FIELD("hit_taken.code", e.hit_taken->code.value_or(-1), m.hit_taken->code.value_or(-1));
                TRACE_FIELD("hit_taken.damage", e.hit_damage, m.hit_damage);
            }
            if (e.flags != m.flags)
            {
                return differ("flags", e.flags, m.flags);
            }
            if (e.tile_swaps != m.tile_swaps)
            {
                return differ("tile_swaps", Join(e.tile_swaps), Join(m.tile_swaps));
            }
            if (e.heightmap_hash != m.heightmap_hash)
            {
                return differ("heightmap_hash", std::to_string(e.heightmap_hash), std::to_string(m.heightmap_hash));
            }
            if (e.map_hash != m.map_hash)
            {
                return differ("map_hash", std::to_string(e.map_hash), std::to_string(m.map_hash));
            }
            for (const auto& [name, value] : e.watched)
            {
                // (What the engine draws, watch: drawn: the model draws nothing)
                if (name.rfind("drawn.", 0) == 0)
                {
                    continue;
                }
                const auto found = m.watched.find(name);
                if (found == m.watched.end() || found->second != value)
                {
                    return differ(name, std::to_string(value), found == m.watched.end() ? "(none)" : std::to_string(found->second));
                }
            }
#undef TRACE_FIELD
#undef TRACE_HOOK
        }
        if (engine.size() != model.size())
        {
            return Divergence{static_cast<int>(frames), "frames", std::to_string(engine.size()), std::to_string(model.size())};
        }
        return std::nullopt;
    }
}

#endif // _TESTS_SCENARIO_TRACE_H_
