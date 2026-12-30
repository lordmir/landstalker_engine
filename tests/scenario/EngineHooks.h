#ifndef _TESTS_SCENARIO_ENGINE_HOOKS_H_
#define _TESTS_SCENARIO_ENGINE_HOOKS_H_

// What scenario_test reads from the engine about behaviour scripts, and the names it reads it by.
// The harness was written before the engine runs behaviour scripts (behaviour design §9.3): each hook
// below is found at compile time (a requires-expression on a template, so the harness builds against
// an engine that hasn't it yet) and, until the engine has it, gives nothing (std::nullopt, false).
// A scenario that runs behaviours then fails on the missing field (trace::HOOK_MISSING), as it must;
// one with behaviours: frozen leaves the field out. An engine with other names adapts this file
// alone.
//
// The hooks, as the behaviour design (§4.2, §5.1-§5.6) names them:
//
// 1. Per entity, its script, as the game keeps it in its sprite struct:
//      session.GetBehaviours().GetEntities()[k].state     (RoomSession, EntityBehaviours::Entity)
//    with state.ptr (BehaviourLUTPtr: a byte offset in the program), state.cmd (BehavCmd),
//    state.param (BehavParam) and state.stopped (an enum with NONE, UNSUPPORTED, LOOP and END), and
//    where a pointer is in the program, as the engine has it (src/BehaviourProgram.h):
//      assets.GetBehaviours()->program.Locate(ptr) -> optional {script, offset, command}
//    whose script is the one whose bytes hold ptr, and offset ptr less that script's start (an empty
//    script holds no bytes: its entity is at the start of the next non-empty one, as in the game).
//    An archive without scripts (GetBehaviours() null) or a pointer past the program reads as the
//    hook missing.
//    The trace's stop is "fault" while stopped is FAULT (a Lua condition failed: for good), and
//    "unsupported" while stopped is UNSUPPORTED (from the tick the entity reached
//    a command the engine doesn't run: it stays there for good, but OnTick's preamble, the pit and
//    the carried sprite, still runs each tick), "loop" while it is LOOP (set on a frame the same-tick
//    guard undid the entity's tick, cleared as the next UpdateEntities starts: the guard retries next
//    tick, behaviour challenge minor 12), "end" while it is END, else "". The guard: a tick that runs
//    any record a fifth time with the same RepeatCount is undone (the engine's LOOP_VISITS; the
//    model's World::loop_visits).
// 2. Freezing the scripts (gameloop.asm:37 skipped, the rest of the frame run):
//      session.SetBehavioursFrozen(bool)                                   (RoomSession)
//    The step-1 scenarios that predate behaviours (A-*) run frozen.
// 3. The X and Y cell bytes of a sprite's body, which a step's crossing moves (not always its
//    centre >> 4: behaviour design §1.6's speed quirk):
//      body.cell_x, body.cell_y                                           (SpriteBody)
// 4. The g_PlayerPendingHit byte of the frame's hit ($80 QueueContactDamage, $40 | facing >> 6 a
//    hostile mover):
//      hit.code                                                           (PendingHit)
// 5. Which of the frame's sounds the behaviour scripts played (PlaySound), which the trace names by
//    their id ("$53") even where a player's sound has the same (the jump's):
//      events.script_sounds_at, events.script_sound_count                 (RoomSession::Events)
// 6. The controller playback (g_ControllerPlayback's word, g_InputPlaybackAddr less the table's
//    start) and the pad the frame read (g_Controller1State, the playback's buttons or the joypad's):
//      session.GetPlayer().GetPlayback().Word(), .Offset()                (ControllerPlayback)
//      session.GetPlayer().GetControls()                                  (Player)
//    and a scenario's set-up of it (player.playback: off, lock, or a sequence started), on the
//    session's playback:
//      session.GetPlayback().Stop(owner), .Lock(owner), .Start(k, owner)
//
// The harness also reads, as the engine has them now: the body's centre_x/centre_y (CentreX/Y),
// action (QueuedAction: walk bits 0-3, fall 4, jump 5, riding 11), the entity's pose, speed (the
// Speed byte), no_rotate (InteractFlags bit 0) and phase (AnimPhase), and the session's random
// numbers (GetRandom: the seed is set before the first frame, read after each). The engine must keep
// these up to date as the scripts move, turn and change them (RoomEntities::Sync, design §5.7).

#include "Trace.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <type_traits>
#include <utility>

namespace hooks
{
    // "fault" for the stop of an entity whose Lua condition failed (Stop::FAULT), if the engine has
    // that stop; else ""
    template <class Stop> const char* FaultName(Stop stop)
    {
        if constexpr (requires { Stop::FAULT; })
        {
            return stop == Stop::FAULT ? "fault" : "";
        }
        else
        {
            return "";
        }
    }

    // Hook 1: the entity k's script, or nothing without the hook
    template <class Session, class Assets>
    std::optional<trace::Behaviour> Behaviour(const Session& session, const Assets& assets, std::size_t k)
    {
        if constexpr (requires {
                          session.GetBehaviours().GetEntities().at(k).state.ptr;
                          session.GetBehaviours().GetEntities().at(k).state.cmd;
                          session.GetBehaviours().GetEntities().at(k).state.param;
                          session.GetBehaviours().GetEntities().at(k).state.stopped;
                          assets.GetBehaviours()->program.Locate(session.GetBehaviours().GetEntities().at(k).state.ptr)->script;
                          assets.GetBehaviours()->program.Locate(session.GetBehaviours().GetEntities().at(k).state.ptr)->offset;
                      })
        {
            const auto data = assets.GetBehaviours();
            const auto& state = session.GetBehaviours().GetEntities().at(k).state;
            const auto at = data ? data->program.Locate(state.ptr) : decltype(data->program.Locate(state.ptr)){};
            using Stop = std::remove_cvref_t<decltype(state.stopped)>;
            const char* stop = state.stopped == Stop::UNSUPPORTED ? "unsupported"
                               : state.stopped == Stop::LOOP      ? "loop"
                               : state.stopped == Stop::END       ? "end"
                                                                  : FaultName(state.stopped);
            if (!at)
            {
                // (M0) A pointer cleared (clr.l BehaviourLUTPtr: the loot's) is script -1, offset -1
                using State = std::remove_cvref_t<decltype(state)>;
                if constexpr (requires { State::NO_SCRIPT; })
                {
                    if (state.ptr == State::NO_SCRIPT)
                    {
                        return trace::Behaviour{-1, -1, static_cast<int>(state.cmd), static_cast<int>(state.param), stop};
                    }
                }
                return std::nullopt;
            }
            const auto& where = *at;
            return trace::Behaviour{static_cast<int>(where.script), static_cast<int>(where.offset),
                                    static_cast<int>(state.cmd), static_cast<int>(state.param), stop};
        }
        else
        {
            return std::nullopt;
        }
    }

    // Hook 2: freezes or runs the scripts; whether the engine can
    template <class Session> bool SetFrozen(Session& session, bool frozen)
    {
        if constexpr (requires { session.SetBehavioursFrozen(frozen); })
        {
            session.SetBehavioursFrozen(frozen);
            return true;
        }
        else
        {
            return false;
        }
    }

    // Hook 3: a body's X and Y cell bytes ($FF each where the list ends: the X:Y word $FFFF)
    template <class Body> std::optional<int> CellX(const Body& body)
    {
        if constexpr (requires { body.cell_x; body.list_end; })
        {
            return body.list_end ? 0xFF : static_cast<int>(static_cast<uint8_t>(body.cell_x)); // the game's byte
        }
        else if constexpr (requires { body.cell_x; })
        {
            return static_cast<int>(static_cast<uint8_t>(body.cell_x)); // the game's byte
        }
        else
        {
            return std::nullopt;
        }
    }
    template <class Body> std::optional<int> CellY(const Body& body)
    {
        if constexpr (requires { body.cell_y; body.list_end; })
        {
            return body.list_end ? 0xFF : static_cast<int>(static_cast<uint8_t>(body.cell_y));
        }
        else if constexpr (requires { body.cell_y; })
        {
            return static_cast<int>(static_cast<uint8_t>(body.cell_y));
        }
        else
        {
            return std::nullopt;
        }
    }

    // Hook 5: whether the frame's sound at index is a script's (without the hook, none is)
    template <class Events> bool ScriptSound(const Events& events, std::size_t index)
    {
        if constexpr (requires {
                          events.script_sounds_at;
                          events.script_sound_count;
                      })
        {
            return index >= events.script_sounds_at && index - events.script_sounds_at < events.script_sound_count;
        }
        else
        {
            return false;
        }
    }

    // Hook 6: the controller playback's word and offset, and the frame's pad
    template <class Session> std::optional<std::pair<int, int>> Playback(const Session& session)
    {
        if constexpr (requires {
                          session.GetPlayer().GetPlayback().Word();
                          session.GetPlayer().GetPlayback().Offset();
                      })
        {
            const auto& playback = session.GetPlayer().GetPlayback();
            return std::pair<int, int>{static_cast<int>(playback.Word()), static_cast<int>(playback.Offset())};
        }
        else
        {
            return std::nullopt;
        }
    }
    template <class Session> std::optional<int> Controls(const Session& session)
    {
        if constexpr (requires { session.GetPlayer().GetControls(); })
        {
            return static_cast<int>(session.GetPlayer().GetControls());
        }
        else
        {
            return std::nullopt;
        }
    }
    // Hook 6's set-up: off, the lock, or sequence k started (by a scenario); whether the engine can
    enum class PlaybackSetUp
    {
        OFF,
        LOCK,
        SEQUENCE,
    };
    template <class Session> bool SetPlayback(Session& session, PlaybackSetUp setup, std::size_t k)
    {
        if constexpr (requires { session.GetPlayback().Start(k, {}); })
        {
            auto& playback = session.GetPlayback();
            using Owner = std::remove_cvref_t<decltype(playback.GetOwner())>;
            const Owner owner{Owner::Kind::SCENARIO};
            switch (setup)
            {
            case PlaybackSetUp::OFF: playback.Stop(owner); return true;
            case PlaybackSetUp::LOCK: playback.Lock(owner); return true;
            case PlaybackSetUp::SEQUENCE: return playback.Start(k, owner);
            }
            return false;
        }
        else
        {
            return false;
        }
    }

    // Hook 4: the hit's g_PlayerPendingHit byte
    template <class Hit> std::optional<int> HitCode(const Hit& hit)
    {
        if constexpr (requires { hit.code; })
        {
            return static_cast<int>(hit.code);
        }
        else
        {
            return std::nullopt;
        }
    }
}

#endif // _TESTS_SCENARIO_ENGINE_HOOKS_H_
