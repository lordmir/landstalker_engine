#ifndef _TESTS_SCENARIO_TRACE_H_
#define _TESTS_SCENARIO_TRACE_H_

// The per-frame trace of a scenario (design §9.4), the same for the engine's driver (through
// RoomSession, to come with the integration) and the reference model's (ModelDriver.h): one JSON
// object per frame, one frame per line (JSONL), compared field by field.
//
//   {"frame": 0,
//    "player": {"cx": 552, "cy": 616, "z": 16, "head": 46, "facing": 128, "action": 16,
//               "fall_rate": 1, "jump_rate": 0, "speed": 2, "collided": false, "underneath": -1},
//    "slots": [{"z": 47, "z_end": 62, "fall_rate": 1, "action": 16, "underneath": -1, "facing": 0,
//               "pose": [4, 0, 0]}, ...],
//    "pending_hit": {"strength": 512, "slot": 2} | null,
//    "floor_event": {"kind": "PIT", "riding": true, "fall_sound": false} | null,
//    "sounds": ["jump", "land", "climb"]}
//
// - Values are the game's: cx/cy in sixteenths (CentreX/Y), z and head (HitBoxZEnd) as words,
//   facing as RotationAndSize & $C0 (NE 0, SE 64, SW 128, NW 192), action as QueuedAction
//   (Player_Action for the player), underneath as a list index (0 the player, 1 the room's first
//   entity), -1 for none.
// - slots[k] is the room's entity k (list index k + 1), in room order, every entity, parked or not.
// - pose is [animation, frame, hflip] as SpritePose counts them.
// - pending_hit: the player's contact hit this frame, if pending (g_PlayerPendingHit): its strength
//   (Player_AttackStrength) and the sprite that queued it. The slot is compared only when the
//   strength isn't 0 (a later hit of strength 0 in the same frame leaves the hit pending at 0; the
//   model only logs hits of non-zero strength).
// - floor_event: what ProcessFloorType started at :24 (the trace ends there: a room change).
// - sounds: the player's sounds this frame: "jump" (SND_Jump), "land" (the landing sound,
//   playermovement.asm:820-823), "climb" (a ladder step's sound).
// Step 2 will add "action" ({kind, slot, value, source}), "pad_dirs" and "mask".

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace trace
{
    struct Player
    {
        int cx = 0, cy = 0, z = 0, head = 0, facing = 0, action = 0, fall_rate = 0, jump_rate = 0, speed = 0;
        bool collided = false;
        int underneath = -1;
        bool operator==(const Player&) const = default;
    };

    struct Slot
    {
        int z = 0, z_end = 0, fall_rate = 0, action = 0, underneath = -1, facing = 0;
        std::array<int, 3> pose{};
        bool operator==(const Slot&) const = default;
    };

    struct Hit
    {
        int strength = 0;
        int slot = -1;
    };

    struct FloorEvent
    {
        std::string kind; // PIT, ELEVATOR, CLIMB
        bool riding = false;
        bool fall_sound = false;
    };

    struct Frame
    {
        int frame = 0;
        Player player;
        std::vector<Slot> slots;
        std::optional<Hit> pending_hit;
        std::optional<FloorEvent> floor_event;
        std::vector<std::string> sounds;
    };

    inline std::string Bool(bool value)
    {
        return value ? "true" : "false";
    }

    inline std::string ToJson(const Frame& f)
    {
        const Player& p = f.player;
        std::string s = "{\"frame\": " + std::to_string(f.frame) + ", \"player\": {\"cx\": " + std::to_string(p.cx) +
                        ", \"cy\": " + std::to_string(p.cy) + ", \"z\": " + std::to_string(p.z) +
                        ", \"head\": " + std::to_string(p.head) + ", \"facing\": " + std::to_string(p.facing) +
                        ", \"action\": " + std::to_string(p.action) + ", \"fall_rate\": " + std::to_string(p.fall_rate) +
                        ", \"jump_rate\": " + std::to_string(p.jump_rate) + ", \"speed\": " + std::to_string(p.speed) +
                        ", \"collided\": " + Bool(p.collided) + ", \"underneath\": " + std::to_string(p.underneath) +
                        "}, \"slots\": [";
        for (std::size_t i = 0; i < f.slots.size(); ++i)
        {
            const Slot& t = f.slots[i];
            s += (i ? ", " : "") + std::string("{\"z\": ") + std::to_string(t.z) + ", \"z_end\": " + std::to_string(t.z_end) +
                 ", \"fall_rate\": " + std::to_string(t.fall_rate) + ", \"action\": " + std::to_string(t.action) +
                 ", \"underneath\": " + std::to_string(t.underneath) + ", \"facing\": " + std::to_string(t.facing) +
                 ", \"pose\": [" + std::to_string(t.pose[0]) + ", " + std::to_string(t.pose[1]) + ", " +
                 std::to_string(t.pose[2]) + "]}";
        }
        s += "], \"pending_hit\": ";
        s += f.pending_hit ? "{\"strength\": " + std::to_string(f.pending_hit->strength) +
                                 ", \"slot\": " + std::to_string(f.pending_hit->slot) + "}"
                           : std::string("null");
        s += ", \"floor_event\": ";
        s += f.floor_event ? "{\"kind\": \"" + f.floor_event->kind + "\", \"riding\": " + Bool(f.floor_event->riding) +
                                 ", \"fall_sound\": " + Bool(f.floor_event->fall_sound) + "}"
                           : std::string("null");
        s += ", \"sounds\": [";
        for (std::size_t i = 0; i < f.sounds.size(); ++i)
        {
            s += (i ? ", \"" : "\"") + f.sounds[i] + "\"";
        }
        return s + "]}";
    }

    // The first frame and field where two traces differ, with both values
    struct Divergence
    {
        int frame = 0;
        std::string field;
        std::string engine;
        std::string model;
    };

    inline std::optional<Divergence> FirstDivergence(const std::vector<Frame>& engine, const std::vector<Frame>& model)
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
            }
            TRACE_FIELD("pending_hit", e.pending_hit.has_value(), m.pending_hit.has_value());
            if (e.pending_hit)
            {
                TRACE_FIELD("pending_hit.strength", e.pending_hit->strength, m.pending_hit->strength);
                if (e.pending_hit->strength != 0)
                {
                    TRACE_FIELD("pending_hit.slot", e.pending_hit->slot, m.pending_hit->slot);
                }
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
#undef TRACE_FIELD
        }
        if (engine.size() != model.size())
        {
            return Divergence{static_cast<int>(frames), "frames", std::to_string(engine.size()), std::to_string(model.size())};
        }
        return std::nullopt;
    }
}

#endif // _TESTS_SCENARIO_TRACE_H_
