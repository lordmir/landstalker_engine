#include "PlaybackGuard.h"

#include "EntityBehaviours.h"

namespace
{
    using Owner = ControllerPlayback::Owner;

    // A hold: the lock, or a sequence's hold reached (the timer byte $FE)
    bool Holds(const ControllerPlayback& playback)
    {
        return playback.Active() && playback.Timer() == InputPlaybackRules::HOLD_TIMER;
    }

    // Why entity slot's script runs no more (G1), or nothing: it stopped for good, a tick of it went
    // round a loop the game would never leave, it is despawned (on DespawnEntity), halted (on Pause 0:
    // a command word of 0), it is past the sprite list's end (UpdateEntities stops before it), or it
    // is gone
    std::optional<std::string> Stopped(const EntityBehaviours& behaviours, int slot, std::size_t list_length)
    {
        using Stop = BehaviourState::Stop;
        const auto& entities = behaviours.GetEntities();
        if (slot < 0 || static_cast<std::size_t>(slot) >= entities.size())
        {
            return "the entity has gone";
        }
        const BehaviourState& state = entities[static_cast<std::size_t>(slot)].state;
        if (state.stopped != Stop::NONE)
        {
            return behaviours.Describe(static_cast<std::size_t>(slot));
        }
        const BehaviourProgram::Command* command = behaviours.GetData().behaviours->program.GetCommand(state.cmd);
        if (command && command->name == "DespawnEntity")
        {
            return behaviours.Describe(static_cast<std::size_t>(slot)) + " (despawned)";
        }
        if (state.Word() == 0)
        {
            return behaviours.Describe(static_cast<std::size_t>(slot)) + " (halted: Pause 0)";
        }
        if (static_cast<std::size_t>(slot) >= list_length)
        {
            return behaviours.Describe(static_cast<std::size_t>(slot)) + " (past the end of the sprite list)";
        }
        return std::nullopt;
    }

    // Whether a slot Stopped names came to an end of the game's (DespawnEntity, Pause 0, the sprite
    // list's end before it), not one of the engine's
    bool Ended(const EntityBehaviours& behaviours, int slot)
    {
        const auto& entities = behaviours.GetEntities();
        return slot >= 0 && static_cast<std::size_t>(slot) < entities.size() &&
               entities[static_cast<std::size_t>(slot)].state.stopped == BehaviourState::Stop::NONE;
    }
}

void PlaybackGuard::SetEnabled(bool on)
{
    enabled = on;
    owner.reset();
    owner_room.clear();
    cycle_arrivals = 0;
    orphan_room.reset();
    rescuers.clear();
}

void PlaybackGuard::Forget(EntityBehaviours& behaviours)
{
    owner.reset();
    cycle_arrivals = 0;
    behaviours.Unwatch();
}

void PlaybackGuard::Release(ControllerPlayback& playback, EntityBehaviours& behaviours, const std::string& why)
{
    if (!Holds(playback))
    {
        return; // the owner's sequence still walks: at the hold
    }
    if (log)
    {
        log("playback guard: released the lock " + ControllerPlayback::Name(playback.GetOwner()) + " took" +
            (owner_room.empty() ? std::string() : " in " + owner_room) + ": " + why);
    }
    playback.Stop(Owner{Owner::Kind::GUARD});
    Forget(behaviours);
    owner_room.clear();
    orphan_room.reset();
    rescuers.clear();
}

void PlaybackGuard::Track(ControllerPlayback& playback, EntityBehaviours& behaviours, uint32_t features, const std::string& room)
{
    Forget(behaviours);
    owner = playback.GetOwner();
    owner_room = room;
    const auto& entities = behaviours.GetEntities();
    if (!behaviours.HasData() || !playback.GetRules() || owner->slot < 0 || static_cast<std::size_t>(owner->slot) >= entities.size())
    {
        return;
    }
    // G2: from where its script stands now, past the command that took the lock
    const std::size_t slot = static_cast<std::size_t>(owner->slot);
    const uint32_t at = entities[slot].state.ptr;
    const BehaviourProgram::WalkResult walk = behaviours.WalkLock(at, EntityBehaviours::WalkMode::LOCK, features, *playback.GetRules());
    if (walk.end == BehaviourProgram::WalkEnd::CYCLES)
    {
        // Back into the cycle: its first record's next run from another, or, if it isn't there yet,
        // the one after it walks in
        behaviours.Watch(slot, walk.at);
        cycle_arrivals = walk.at == at ? 1 : 2;
    }
}

void PlaybackGuard::OnRoomLoad(ControllerPlayback& playback, EntityBehaviours& behaviours, std::size_t list_length,
                               uint32_t room_serial, uint32_t features, const std::string& room)
{
    orphan_room.reset();
    rescuers.clear();
    cycle_arrivals = 0;
    if (!enabled)
    {
        return;
    }
    const Owner& now = playback.GetOwner();
    if (!playback.Active() || now.kind != Owner::Kind::BEHAVIOUR || now.room_serial == room_serial || !playback.GetRules() ||
        !behaviours.HasData())
    {
        return;
    }
    // G3: a lock carried in. Each entity whose script, from where it stands, can come to a release
    // or take the lock over may yet free the player.
    orphan_room = room_serial;
    rescuers = Rescuers(playback, behaviours, list_length, features);
    if (rescuers.empty())
    {
        Release(playback, behaviours, "no entity of " + room + " can release it or take it over");
    }
}

std::vector<std::size_t> PlaybackGuard::Rescuers(const ControllerPlayback& playback, const EntityBehaviours& behaviours,
                                                 std::size_t list_length, uint32_t features)
{
    std::vector<std::size_t> found;
    const auto& entities = behaviours.GetEntities();
    for (std::size_t k = 0; k < entities.size(); ++k)
    {
        if (Stopped(behaviours, static_cast<int>(k), list_length))
        {
            continue;
        }
        const BehaviourProgram::WalkResult walk =
            behaviours.WalkLock(entities[k].state.ptr, EntityBehaviours::WalkMode::TAKEOVER, features, *playback.GetRules());
        if (walk.end == BehaviourProgram::WalkEnd::RELEASES)
        {
            found.push_back(k);
        }
    }
    return found;
}

void PlaybackGuard::AfterEntities(ControllerPlayback& playback, EntityBehaviours& behaviours, std::size_t list_length,
                                  uint32_t room_serial, uint32_t features, const std::string& room)
{
    if (!enabled)
    {
        return;
    }
    const Owner now = playback.GetOwner();
    // (A stopped or ended playback keeps who stopped or started it: nothing to release)
    if (!playback.Active() || now.kind != Owner::Kind::BEHAVIOUR)
    {
        if (owner)
        {
            Forget(behaviours);
        }
        owner_room.clear();
        orphan_room.reset();
        rescuers.clear();
        return;
    }
    if (now.room_serial != room_serial)
    {
        // G3: once none of the room's entities that could free the player can any more
        if (orphan_room != room_serial)
        {
            OnRoomLoad(playback, behaviours, list_length, room_serial, features, room);
            return;
        }
        std::erase_if(rescuers, [&behaviours, list_length](std::size_t k)
                      { return Stopped(behaviours, static_cast<int>(k), list_length).has_value(); });
        if (rescuers.empty())
        {
            Release(playback, behaviours, "no entity of " + room + " can release it or take it over");
        }
        return;
    }
    orphan_room.reset();
    rescuers.clear();
    if (!owner || !(*owner == now))
    {
        Track(playback, behaviours, features, room);
    }
    // G1
    if (const auto why = Stopped(behaviours, now.slot, list_length))
    {
        if (Ended(behaviours, now.slot) && behaviours.HasData() && playback.GetRules() &&
            !Rescuers(playback, behaviours, list_length, features).empty())
        {
            return; // another entity's release, as in the game
        }
        Release(playback, behaviours, "its script stopped: " + *why);
        return;
    }
    // G2
    if (cycle_arrivals > 0 && behaviours.GetArrivals() >= cycle_arrivals)
    {
        Release(playback, behaviours, "its script goes round a loop that never releases it: " +
                                          behaviours.Describe(static_cast<std::size_t>(now.slot)));
    }
}
