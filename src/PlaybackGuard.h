#ifndef _PLAYBACK_GUARD_H_
#define _PLAYBACK_GUARD_H_

#include "ControllerPlayback.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class EntityBehaviours;

// The controller playback's softlock guard: the engine's, not the game's. A behaviour script that
// locks the player's controls (LockPlayerInput, or a PlaybackInput of a sequence that ends in a
// hold) is released by a later command of its own or another script, or by a cutscene the engine
// doesn't run yet: where the engine runs out of implemented commands, the player would be locked for
// good. The guard stops the playback (ControllerPlayback::Stop, owner GUARD), logging each time:
// - G1, its owner stops: the entity that took it stops for good (a command the engine doesn't run,
//   its script out of the program, its Lua failed), goes round a loop the game would never leave
//   (Stop::LOOP), is despawned (its script on DespawnEntity) or halts (on Pause 0: a command word
//   of 0, which the game never leaves);
// - G2, a dead loop: its owner's script, walked from where it stands as it takes the lock
//   (EntityBehaviours::WalkLock, LOCK), goes round a cycle that never releases it: once the entity
//   comes back into the cycle;
// - G3, an orphan: the lock was carried into another room (the owner's room serial isn't the
//   room's), and no entity there can release it or take it over (WalkLock from each one's script,
//   TAKEOVER, as the room loads), or none can any more (each that could has stopped).
// Each acts only on a hold (the timer byte $FE: a lock, or a sequence's hold reached): a trigger met
// while the owner's sequence still walks waits for the hold, after that frame's behaviours have
// run (so a condition waiting on the hold sees it once). A sequence that ends live releases itself.
// A lock of anything but a behaviour (a door, a room action, Lua, the debug keys) is left alone.
// Not covered: an owner that waits for ever on a flag or a condition only unimplemented code would
// satisfy (the game would wait too): the debug key F2 stops the playback.
class PlaybackGuard
{
public:
    using Log = std::function<void(const std::string&)>;

    // Off by default (the tests, the scenarios: the game's behaviour); on in play (main.cpp)
    void SetEnabled(bool on);
    bool IsEnabled() const { return enabled; }
    void SetLog(Log to) { log = std::move(to); }

    // A room's entities have loaded (after its room actions, before its first UpdateEntities): G3
    // for a lock carried in. features: what the engine's conditions read (EngineWorld's), for the
    // walk; room: the room's name, for the log.
    void OnRoomLoad(ControllerPlayback& playback, EntityBehaviours& behaviours, uint32_t room_serial, uint32_t features,
                    const std::string& room);
    // After a frame's UpdateEntities: G1, G2, and G3's check again
    void AfterEntities(ControllerPlayback& playback, EntityBehaviours& behaviours, uint32_t room_serial, uint32_t features,
                       const std::string& room);

private:
    // The guard's stop, if the playback holds, with why (else it waits for the hold)
    void Release(ControllerPlayback& playback, EntityBehaviours& behaviours, const std::string& why);
    // Start watching the owner (G1, G2) in this room
    void Track(ControllerPlayback& playback, EntityBehaviours& behaviours, uint32_t features, const std::string& room);
    void Forget(EntityBehaviours& behaviours);

    bool enabled = false;
    Log log;
    // The behaviour owner watched, the room it took the lock in, and G2's cycle: the arrivals at the
    // cycle's record that mean it came back
    std::optional<ControllerPlayback::Owner> owner;
    std::string owner_room;
    int cycle_arrivals = 0;
    // G3: the entities of the room that can still release or take over an orphan's lock, and
    // whether this room's check has been made
    std::optional<uint32_t> orphan_room;
    std::vector<std::size_t> rescuers;
};

#endif // _PLAYBACK_GUARD_H_
