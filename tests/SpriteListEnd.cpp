// sprite_list_end_test: the sprite list's run-time end (RoomSession::EndSpriteList, SpriteBody::
// list_end: UnlockDoor's $FFFF over the door slot's X:Y, roomspriteflags.asm:246-254) against the
// list ended as the room loads (CheckLockedDoorSpriteFlags, the same table, the door's flag set
// before the load), in each archive given, through RoomSession (design §5.2, C12: no session state
// can be copied at a frame F, so the end is made at F = 0). The archives are the user's, given as
// arguments: not run by ctest.
//
// For each room, two sessions take the same pads for N frames:
//   (a) the room loaded whole (the door's flag clear), then the flag set and EndSpriteList(k) after
//       the load, before the first tick;
//   (b) the room loaded with the flag set: the load pass ends the list at k.
// Every frame, until the player leaves the room, the bodies before the end (the player's and
// entities 0..k-1), their scripts, ListLength, the sprites shown (entity, pose, anchor, priority),
// the sounds and g_RNG must be the same: a walk that missed the end would act on the bodies after
// it in (a), which (b) doesn't have. And (a)'s bodies from the end on, and their poses, stay as
// the end left them (but QueuedAction, which HandleAttack's clear of fixed slots reaches); an entity
// in the middle of an action as the list ends at it keeps its PrevAction and its pose
// (CheckFrozenActing). Without the controller read's entropy: its d6 is the last
// LoadSprites', which in (a) was the whole room's at the load (the game's, had the door opened
// after a LoadSprites), so the frame of the end adds the longer list's H and every later frame the
// shorter's. That is checked on its own: (a) with the entropy against (c), the room loaded whole
// and never ended, whose g_RNG it follows through the first read wherever the two agree without the
// entropy, and against (b), whose it follows from the second read on as the difference of the
// first's.
//
// Also CheckForLifestock's scan (LifeStockNearby) in Room712 with the list ended before, at and
// after its chest, and an entity that changes pose standing still keeping its pose with the list
// ended at it.
//
// And the slots a release without FIX_SPRITE_HIDE keeps behind a load-time flag pass's end
// (RoomEntities::KeptAfterEnd), in the one stock room where they show: Room 4 (the Swamp Shrine's
// bubble room), entered cleared (its multiple_entity_hides entry's flag) with its bubbles alive, the
// charged Ice Sword's projectile (the combat rules' projectile_sword, the meter full) spawns into the
// end slot. Where the release keeps the later slots (spawn_rules' flag_hides_clear_later_slots
// false: JP, the beta) the list reopens on the spawn's frame: ListLength the whole room, Gate S's
// script run from its start that frame (shown, its door-lock sound: the sound the gates play as the
// room loads uncleared), its body never placed (no centre, no box); where it clears them (US, EUR,
// DE, FR) the projectile is the last sprite and nothing comes back. Either way the entity count is
// the release's: all of the room's records behind the end, or none. And Room 324, the other room
// whose kept slots are live (its orcs behind the room-clear end, a Golem Statue before it): with its
// gate (the entity just before the end) hidden by Room 317's switch, FindFreeSpriteSlot takes the
// gate's $7F7F slot first and the list stays ended in every release; with the gate shown the
// projectile takes the end slot, and in JP and the beta the orcs come back (their AI run again).
//
// The rooms: the sprite doors 21, 179, 317 and 228 (their own locked_doors entries), and two rooms
// of enemies (1 and 557) with an entry made for them in a copy of their RoomGraphics, the list
// ended after their first entity. Frames where a spawn takes the end slot (reopening the list in
// (a), which (b) has no slot for) end that room's comparison: the scenarios (L-LISTEND-EVENT-557)
// check that case against the reference model.

#include "Check.h"

#include "AssetSource.h"
#include "ControllerEntropy.h"
#include "NewGame.h"
#include "RoomSession.h"
#include "combat/EnemyDamage.h"
#include "combat/PlayerDamage.h"
#include "combat/Spawn.h"

#include <algorithm>

#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
    constexpr int FRAMES = 150;

    RoomEntities::Data EntityData(const std::shared_ptr<const AssetSource>& assets)
    {
        // The entities as the engine spawns them (main's LoadEntityData), without the player's sheet
        RoomEntities::Data data;
        data.types = std::shared_ptr<const EntityTypes>(assets, &assets->GetEntityTypes());
        data.rules = std::shared_ptr<const EntitySpawnRules>(assets, &assets->GetEntitySpawnRules());
        data.behaviours = assets->GetBehaviours();
        data.status_bar = assets->GetStatusBarPalette();
        auto sheets = std::make_shared<std::map<uint8_t, std::shared_ptr<const SpriteSheet>>>();
        data.sheets = [assets, sheets](uint8_t id) -> std::shared_ptr<const SpriteSheet> {
            auto& sheet = (*sheets)[id];
            if (!sheet)
            {
                sheet = std::make_shared<const SpriteSheet>(assets->GetSprite(id));
            }
            return sheet;
        };
        data.scripts = assets->GetScripts();
        data.log = [](const std::string&) {};
        return data;
    }

    struct Room
    {
        uint16_t index = 0;
        int x = 0, y = 0, z = 0;
        // An entry to make (the enemy rooms): the slot; none for a door room's own
        std::optional<int> made_slot;
    };

    // The pads: SW, then NE, then SE with the sword now and then, then jumps NW
    Joypad Pad(int frame)
    {
        Joypad pad;
        if (frame < 40)
        {
            pad.down = pad.left = true;
        }
        else if (frame < 80)
        {
            pad.up = pad.right = true;
        }
        else if (frame < 115)
        {
            pad.down = pad.right = true;
            pad.a = frame % 12 == 0;
        }
        else
        {
            pad.up = pad.left = true;
            pad.b = frame % 10 == 0;
        }
        return pad;
    }

    // (with_action false: QueuedAction left out, which HandleAttack's clear, over fixed slots, reaches
    // past the end as the game's does)
    std::string Differ(const SpriteBody& a, const SpriteBody& b, bool with_action = true)
    {
        std::string out;
        const auto field = [&](const char* name, long x, long y) {
            if (x != y && out.empty())
            {
                out = std::string(name) + " " + std::to_string(x) + " vs " + std::to_string(y);
            }
        };
        field("cell_x", a.cell_x, b.cell_x);
        field("cell_y", a.cell_y, b.cell_y);
        field("centre_x", a.centre_x, b.centre_x);
        field("centre_y", a.centre_y, b.centre_y);
        field("x_start", a.box.x_start, b.box.x_start);
        field("x_end", a.box.x_end, b.box.x_end);
        field("y_start", a.box.y_start, b.box.y_start);
        field("y_end", a.box.y_end, b.box.y_end);
        field("z", a.box.z, b.box.z);
        field("z_end", a.box.z_end, b.box.z_end);
        field("ground", a.ground, b.ground);
        field("parked", static_cast<long>(a.parked), static_cast<long>(b.parked));
        field("list_end", a.list_end, b.list_end);
        field("facing", a.facing, b.facing);
        field("action", with_action ? a.action : 0, with_action ? b.action : 0);
        field("prev_action", a.prev_action, b.prev_action);
        field("underneath", a.underneath, b.underneath);
        field("state_flags", a.state_flags, b.state_flags);
        field("interact", a.interact, b.interact);
        field("combat_flags", a.combat_flags, b.combat_flags);
        field("graphic", a.graphic, b.graphic);
        field("behaviour_param", a.behaviour_param, b.behaviour_param);
        field("health", a.health, b.health);
        field("fall_rate", a.fall_rate, b.fall_rate);
        field("jump_rate", a.jump_rate, b.jump_rate);
        field("floor_height", a.floor_height, b.floor_height);
        field("moved_dir_flags", a.moved_dir_flags, b.moved_dir_flags);
        return out;
    }

    // What differs between the two sessions' frames (bodies 0..k, scripts 0..k-1, the shown sprites,
    // the sounds, g_RNG), or empty
    std::string Compare(const RoomSession& a, const RoomSession& b, std::size_t k, bool rng)
    {
        const SpriteList& ab = a.GetBodies();
        const SpriteList& bb = b.GetBodies();
        if (a.ListLength() != k || b.ListLength() != k)
        {
            return "ListLength " + std::to_string(a.ListLength()) + " vs " + std::to_string(b.ListLength());
        }
        for (std::size_t i = 0; i <= k; ++i)
        {
            if (i >= ab.size() || i >= bb.size())
            {
                return "body " + std::to_string(i) + " missing";
            }
            const std::string d = Differ(ab[i], bb[i]);
            if (!d.empty())
            {
                return "body " + std::to_string(i) + ": " + d;
            }
        }
        const auto& ae = a.GetBehaviours().GetEntities();
        const auto& be = b.GetBehaviours().GetEntities();
        for (std::size_t i = 0; i < k; ++i)
        {
            if (ae.at(i).state.ptr != be.at(i).state.ptr || ae.at(i).state.cmd != be.at(i).state.cmd ||
                ae.at(i).state.param != be.at(i).state.param)
            {
                return "entity " + std::to_string(i) + "'s script";
            }
        }
        const auto& as = a.GetSprites();
        const auto& bs = b.GetSprites();
        if (as.size() != bs.size())
        {
            return "shown sprites " + std::to_string(as.size()) + " vs " + std::to_string(bs.size());
        }
        for (std::size_t i = 0; i < as.size(); ++i)
        {
            if (as[i].entity != bs[i].entity || as[i].anchor.x != bs[i].anchor.x || as[i].anchor.y != bs[i].anchor.y ||
                as[i].pose.animation != bs[i].pose.animation || as[i].pose.frame != bs[i].pose.frame ||
                as[i].pose.hflip != bs[i].pose.hflip || as[i].high_priority != bs[i].high_priority)
            {
                return "shown sprite " + std::to_string(i);
            }
        }
        // (LoadSpriteFrames' sprite table entries: none for a sprite past the end)
        if (a.GetVdpEntries() != b.GetVdpEntries())
        {
            return "sprite table entries " + std::to_string(a.GetVdpEntries()) + " vs " + std::to_string(b.GetVdpEntries());
        }
        if (a.GetEvents().sounds != b.GetEvents().sounds)
        {
            return "sounds";
        }
        if (rng && a.GetRandom().GetSeed() != b.GetRandom().GetSeed())
        {
            return "g_RNG " + std::to_string(a.GetRandom().GetSeed()) + " vs " + std::to_string(b.GetRandom().GetSeed());
        }
        return {};
    }

    struct Pair
    {
        std::shared_ptr<GameState> state;
        std::optional<RoomSession> session;
    };

    // A session in room (with the entry made, if any), the flag set or not, the entropy on or not
    Pair Make(const std::shared_ptr<const AssetSource>& assets, const RoomEntities::Data& data, const RoomGraphics& room,
              uint16_t flag, bool flag_set, bool entropy, const Room& where)
    {
        Pair p;
        p.state = MakeNewGame(*assets);
        p.state->flags.Set(flag, flag_set);
        const auto loader = [assets](uint16_t index) { return assets->GetRoom(index); };
        p.session.emplace(loader, assets->GetPhysicsRules(), assets->GetInputPlaybackRules(), assets->GetRoomMusic(), data, p.state,
                          assets->GetRoomTransitions());
        if (entropy)
        {
            p.session->SetControllerEntropy(MakeControllerEntropy(assets->GetCombatRules()));
        }
        p.session->Enter(room, EntityPosition{where.x >> 4, where.y >> 4, where.x & 15, where.y & 15, where.z, Facing::SOUTH_WEST});
        return p;
    }

    // CheckForLifestock's scan (the item use's LifeStockNearby: tst.w (a0); bmi) stops at the list's
    // run-time end: Room712's chest (its Thunder Sword, 3) is found with the list ended after it,
    // not with it ended at the chest or before
    void CheckLifeStock(const std::shared_ptr<const AssetSource>& assets, const RoomEntities::Data& data, const std::string& name)
    {
        const auto found = [&](std::optional<std::size_t> end) {
            auto state = MakeNewGame(*assets);
            const auto loader = [assets](uint16_t index) { return assets->GetRoom(index); };
            RoomSession session(loader, assets->GetPhysicsRules(), assets->GetInputPlaybackRules(), assets->GetRoomMusic(), data, state,
                                assets->GetRoomTransitions());
            session.Enter(assets->GetRoom(712), RoomSession::EnterMode::DEBUG);
            if (end)
            {
                session.EndSpriteList(*end);
            }
            return session.GetItemWorld().LifeStockNearby(3, 15);
        };
        const std::size_t count = assets->GetRoom(712).entities.size();
        CHECK_MSG(found(std::nullopt), name + ": Room712's chest found with no end");
        // The chest's entity: the last end that hides it; every end up to it hides it, every later
        // one leaves it found
        std::optional<std::size_t> chest;
        for (std::size_t k = 0; k < count; ++k)
        {
            if (!found(k))
            {
                chest = k;
            }
        }
        CHECK_MSG(chest.has_value(), name + ": Room712's chest still found with the list ended at entity 0");
        for (std::size_t k = 0; chest && k < count; ++k)
        {
            CHECK_MSG(found(k) == (k > *chest), name + ": Room712's chest " + (k > *chest ? "not " : "") +
                                                    "found with the list ended at entity " + std::to_string(k) + " (the chest " +
                                                    std::to_string(*chest) + ")");
        }
    }

    bool InRoom(const RoomSession& s, uint16_t index);

    // An entity that changes pose standing still (the first room, browsed to, where one past entity
    // 0 changes pose in 30 frames without moving or any action) keeps its pose once the list ends at
    // it: neither its script (UpdateEntities) nor the frame updates (UpdateFrames, spriteanimation.asm:9,
    // bmi; the session's per-frame sync) run past the end
    void CheckFrozenPoses(const std::shared_ptr<const AssetSource>& assets, const RoomEntities::Data& data, const std::string& name)
    {
        const auto session = [&](uint16_t index, std::shared_ptr<GameState>& state) {
            state = MakeNewGame(*assets);
            const auto loader = [assets](uint16_t i) { return assets->GetRoom(i); };
            auto s = std::make_unique<RoomSession>(loader, assets->GetPhysicsRules(), assets->GetInputPlaybackRules(), assets->GetRoomMusic(),
                                                   data, state, assets->GetRoomTransitions());
            s->Enter(assets->GetRoom(index), RoomSession::EnterMode::DEBUG);
            return s;
        };
        const auto poses = [](const RoomSession& s) {
            std::vector<std::size_t> out;
            for (const RoomEntities::Entity& e : s.GetEntities().GetEntities())
            {
                out.push_back(e.pose.animation * 1000 + e.pose.frame * 2 + (e.pose.hflip ? 1 : 0));
            }
            return out;
        };
        for (std::size_t index = 0; index < assets->GetRoomCount(); ++index)
        {
            const auto room = static_cast<uint16_t>(index);
            std::shared_ptr<GameState> state;
            std::unique_ptr<RoomSession> s;
            try
            {
                s = session(room, state);
            }
            catch (const std::exception&)
            {
                continue;
            }
            // An entity that stays where it is, doing nothing (no action, the same centre and z), and
            // yet changes pose
            const std::vector<std::size_t> start = poses(*s);
            const SpriteList bodies = s->GetBodies();
            std::vector<bool> still(start.size(), true), changed_pose(start.size(), false);
            for (int frame = 0; frame < 30 && InRoom(*s, room); ++frame)
            {
                s->OnTick({});
                const std::vector<std::size_t> now = poses(*s);
                for (std::size_t e = 1; e < now.size() && e < start.size() && e + 1 < bodies.size() && e + 1 < s->GetBodies().size(); ++e)
                {
                    const SpriteBody& was = bodies[e + 1];
                    const SpriteBody& is = s->GetBodies()[e + 1];
                    still[e] = still[e] && is.action == 0 && is.centre_x == was.centre_x && is.centre_y == was.centre_y && is.box.z == was.box.z;
                    changed_pose[e] = changed_pose[e] || now[e] != start[e];
                }
            }
            std::optional<std::size_t> moving;
            for (std::size_t e = 1; e < start.size() && !moving && InRoom(*s, room); ++e)
            {
                if (still[e] && changed_pose[e])
                {
                    moving = e;
                }
            }
            if (!moving)
            {
                continue;
            }
            // Again, the list ended at it before the first tick: its pose as the load left it
            std::shared_ptr<GameState> ended_state;
            auto ended = session(room, ended_state);
            ended->EndSpriteList(*moving);
            const std::size_t pose = poses(*ended).at(*moving);
            int changed = -1;
            for (int frame = 0; frame < 30 && changed < 0 && InRoom(*ended, room); ++frame)
            {
                ended->OnTick({});
                if (poses(*ended).at(*moving) != pose)
                {
                    changed = frame;
                }
            }
            CHECK_MSG(changed < 0, name + ": room " + std::to_string(room) + "'s entity " + std::to_string(*moving) +
                                       ", the list ended at it, changes pose on frame " + std::to_string(changed));
            std::printf("%s: room %u's entity %zu animates standing still, doing nothing; with the list ended at it, %s\n", name.c_str(),
                        static_cast<unsigned>(room), *moving, changed < 0 ? "its pose stays" : "it doesn't");
            return;
        }
        CHECK_MSG(false, name + ": no room with an entity that animates standing still");
    }

    bool InRoom(const RoomSession& s, uint16_t index) { return s.GetRoom() && s.GetRoom()->info.index == index; }

    // An entity in the middle of an action when the list ends at it (the first rooms, browsed to, with
    // one whose PrevAction has a movement bit within 60 frames) keeps its PrevAction and its pose:
    // UpdateFrames stops before it (spriteanimation.asm:3-10, bmi _ufDone), so UpdateSpriteFrame
    // neither copies its QueuedAction, which HandleAttack's clear of the fixed slots does zero behind
    // the end, nor steps its pose
    void CheckFrozenActing(const std::shared_ptr<const AssetSource>& assets, const RoomEntities::Data& data, const std::string& name)
    {
        constexpr int ROOMS = 20;
        constexpr uint16_t MOVING = 0x000F;
        int rooms = 0;
        for (std::size_t index = 0; index < assets->GetRoomCount() && rooms < ROOMS; ++index)
        {
            const auto room = static_cast<uint16_t>(index);
            auto state = MakeNewGame(*assets);
            const auto loader = [assets](uint16_t i) { return assets->GetRoom(i); };
            RoomSession s(loader, assets->GetPhysicsRules(), assets->GetInputPlaybackRules(), assets->GetRoomMusic(), data, state,
                          assets->GetRoomTransitions());
            try
            {
                s.Enter(assets->GetRoom(room), RoomSession::EnterMode::DEBUG);
            }
            catch (const std::exception&)
            {
                continue;
            }
            std::optional<std::size_t> acting;
            for (int frame = 0; frame < 60 && !acting && InRoom(s, room); ++frame)
            {
                s.OnTick({});
                for (std::size_t k = 0; k < s.ListLength() && !acting; ++k)
                {
                    const SpriteBody& body = s.GetBodies().at(k + 1);
                    if (body.parked == SpriteBody::Parked::NO && (body.prev_action & MOVING))
                    {
                        acting = k;
                    }
                }
            }
            if (!acting || !InRoom(s, room))
            {
                continue;
            }
            const std::string what = name + ": room " + std::to_string(room) + "'s entity " + std::to_string(*acting) + ", acting as the list ended at it, ";
            const uint16_t action = s.GetBodies().at(*acting + 1).prev_action;
            const SpritePose pose = s.GetEntities().GetEntities().at(*acting).pose;
            s.EndSpriteList(*acting);
            bool cleared = false;
            int frames = 0;
            for (; frames < 3 && InRoom(s, room); ++frames)
            {
                s.OnTick({});
                if (!InRoom(s, room) || !s.GetBodies().at(*acting + 1).list_end)
                {
                    break;
                }
                const SpriteBody& body = s.GetBodies().at(*acting + 1);
                const SpritePose& now = s.GetEntities().GetEntities().at(*acting).pose;
                cleared = cleared || body.action != action;
                CHECK_MSG(body.prev_action == action, what + "has PrevAction " + std::to_string(body.prev_action) + ", not " +
                                                          std::to_string(action));
                CHECK_MSG(now.animation == pose.animation && now.frame == pose.frame && now.hflip == pose.hflip, what + "changed pose");
            }
            // (QueuedAction cleared there: what an update of it would have copied)
            rooms += frames == 3 && cleared;
        }
        CHECK_MSG(rooms == ROOMS, name + ": only " + std::to_string(rooms) + " rooms with an entity acting as the list ends at it");
        std::printf("%s: %d rooms with the list ended at an entity in the middle of an action: its PrevAction and its pose stay\n",
                    name.c_str(), rooms);
    }

    // A room entered with flags set (the rest of them clear), the player at start, the charged Ice
    // Sword swung on frame 1: per frame, ListLength, the sounds and the bodies
    struct KeptFrame
    {
        std::size_t list = 0;
        std::vector<uint8_t> sounds;
        SpriteList bodies;
        std::vector<uint16_t> scripts; // each entity's script word (BehavParam:BehavCmd)
    };
    struct KeptRun
    {
        std::vector<KeptFrame> frames;
        std::size_t entities = 0;
        std::size_t load_end = 0;
        // The projectile's frame and body (the first with its SpriteType, placed); -1, none
        int spawn = -1;
        std::size_t slot = 0;
    };
    KeptRun RunCharged(const std::shared_ptr<const AssetSource>& assets, RoomEntities::Data data, uint16_t index,
                       const std::vector<uint16_t>& flags, const EntityPosition& start)
    {
        // The action button's rules: the sword swings
        data.actions = std::shared_ptr<const ActionRules>(assets, &assets->GetActionRules());
        auto state = MakeNewGame(*assets);
        for (const uint16_t flag : flags)
        {
            state->flags.Set(flag);
        }
        const combat::EnemyDamageRules damage = combat::MakeEnemyDamageRules(assets->GetCombatRules(), assets->GetActionRules());
        state->equipped[GameState::SWORD] = damage.projectile_sword;
        state->transient.sword_charge = state->rules->sword_charge_full;
        state->max_health = state->health = 0x6300;
        const auto loader = [assets](uint16_t i) { return assets->GetRoom(i); };
        RoomSession session(loader, assets->GetPhysicsRules(), assets->GetInputPlaybackRules(), assets->GetRoomMusic(), data, state,
                            assets->GetRoomTransitions());
        session.SetPlayerDamage(std::make_shared<const combat::PlayerDamageRules>(
                                    combat::MakePlayerDamageRules(assets->GetCombatRules(), assets->GetInputPlaybackRules())),
                                std::shared_ptr<const EquipmentRules>(assets, &assets->GetEquipmentRules()));
        session.SetEnemyDamage(std::make_shared<const combat::EnemyDamageRules>(damage));
        session.SetSpawnRules(std::make_shared<const combat::SpawnRules>(
            combat::MakeSpawnRules(assets->GetCombatRules(), assets->GetProjectilePalettes(), assets->GetProjectilePalette2())));
        session.Enter(assets->GetRoom(index), start);
        KeptRun run;
        run.entities = session.GetEntities().GetEntities().size();
        run.load_end = session.GetEntities().LoadEnd();
        for (int frame = 0; frame < 40 && InRoom(session, index); ++frame)
        {
            Joypad pad;
            pad.a = frame == 1;
            session.OnTick(pad);
            KeptFrame f;
            f.list = session.ListLength();
            f.sounds = session.GetEvents().sounds;
            f.bodies = session.GetBodies();
            for (const auto& e : session.GetBehaviours().GetEntities())
            {
                f.scripts.push_back(e.state.Word());
            }
            for (std::size_t k = 1; k < f.bodies.size() && run.spawn < 0; ++k)
            {
                const SpriteBody& b = f.bodies[k];
                if (b.sprite_type == damage.projectile_type && b.parked == SpriteBody::Parked::NO && !b.list_end)
                {
                    run.spawn = frame;
                    run.slot = k;
                }
            }
            run.frames.push_back(std::move(f));
        }
        return run;
    }

    // Room 4: its bubbles before the end, Gate N at it, Gate S after it
    void CheckKeptSlots(const std::shared_ptr<const AssetSource>& assets, const RoomEntities::Data& data, const std::string& name)
    {
        const RoomGraphics room = assets->GetRoom(4);
        const std::string what = name + ": room 4";
        if (room.entity_flags.multiple_entity_hides.empty())
        {
            CHECK_MSG(false, what + ": no multiple_entity_hides entry");
            return;
        }
        const auto [flag, end_entity] = room.entity_flags.multiple_entity_hides.front();
        const auto end = static_cast<std::size_t>(end_entity);
        const std::size_t whole = room.entities.size();
        const bool kept = !assets->GetEntitySpawnRules().flag_hides_clear_later_slots;
        const EntityPosition start{26, 26, 0, 0, 32, Facing::NORTH_EAST};
        // The door-lock sound: what the gates (the entities from the end on) play as the room loads
        // uncleared, on the first frame
        const KeptRun open = RunCharged(assets, data, 4, {}, start);
        CHECK_MSG(!open.frames.empty() && !open.frames[0].sounds.empty(), what + ": uncleared, no sound on the first frame");
        if (open.frames.empty() || open.frames[0].sounds.empty())
        {
            return;
        }
        const uint8_t door_lock = open.frames[0].sounds.front();
        CHECK_MSG(open.entities == whole && open.load_end == whole, what + ": uncleared, not every entity placed");
        // Cleared
        const KeptRun run = RunCharged(assets, data, 4, {flag}, start);
        const auto& frames = run.frames;
        CHECK_MSG(run.entities == (kept ? whole : end), what + ": cleared, " + std::to_string(run.entities) + " entities, not " +
                                                            std::to_string(kept ? whole : end));
        CHECK_MSG(run.load_end == end, what + ": the load's end at " + std::to_string(run.load_end) + ", not " + std::to_string(end));
        CHECK_MSG(frames.size() == 40, what + ": the player left the room");
        // The spawn: into the end slot
        CHECK_MSG(run.spawn > 0 && run.slot == end + 1, what + ": no spawn into the end slot");
        if (run.spawn <= 0 || run.slot != end + 1)
        {
            return;
        }
        const auto heard = [door_lock](const KeptFrame& f) { return std::count(f.sounds.begin(), f.sounds.end(), door_lock); };
        const KeptFrame& before = frames[static_cast<std::size_t>(run.spawn) - 1];
        const KeptFrame& at = frames[static_cast<std::size_t>(run.spawn)];
        CHECK_MSG(before.list == end, what + ": the list before the spawn " + std::to_string(before.list));
        std::size_t door_locks = 0;
        for (const KeptFrame& f : frames)
        {
            door_locks += static_cast<std::size_t>(heard(f));
        }
        if (kept)
        {
            // Reopened to the room's end: Gate S (the entity after the end) runs from its start
            const std::size_t gate = end + 1;
            CHECK_MSG(at.list == whole, what + ": the list after the spawn " + std::to_string(at.list) + ", not " + std::to_string(whole));
            CHECK_MSG(heard(at) == 1 && door_locks == 1, what + ": the door-lock sound " + std::to_string(door_locks) +
                                                             " times, on the spawn's frame " + std::to_string(heard(at)));
            CHECK_MSG(before.scripts.at(gate) != at.scripts.at(gate), what + ": Gate S's script doesn't run on the spawn's frame");
            CHECK_MSG(before.scripts.at(gate) == frames.front().scripts.at(gate), what + ": Gate S's script ran before the spawn");
            CHECK_MSG((before.bodies.at(gate + 1).state_flags & SpriteBody::SF_HIDDEN) &&
                          !(at.bodies.at(gate + 1).state_flags & SpriteBody::SF_HIDDEN),
                      what + ": Gate S isn't shown on the spawn's frame");
            // Never placed: no centre, no box (it blocks nothing, drawn at the map's corner)
            for (const KeptFrame& f : frames)
            {
                const SpriteBody& b = f.bodies.at(gate + 1);
                CHECK_MSG(b.centre_x == 0 && b.centre_y == 0 && b.box.x_end == 0 && b.box.y_end == 0 && b.box.z_end == 0 && b.ground == 0 &&
                              b.cell_x != 0 && b.cell_x == frames.front().bodies.at(gate + 1).cell_x,
                          what + ": Gate S's body isn't as the load left it");
            }
        }
        else
        {
            CHECK_MSG(at.list == end + 1, what + ": the list after the spawn " + std::to_string(at.list) + ", not " + std::to_string(end + 1));
            CHECK_MSG(door_locks == 0, what + ": the door-lock sound heard " + std::to_string(door_locks) + " times");
            CHECK_MSG(at.bodies.size() == end + 2, what + ": bodies after the end");
        }
        std::printf("%s: %zu entities, the list cleared at %zu (flag %u): %s; the projectile spawns into slot %zu on frame %d, the list "
                    "then %zu long, the door-lock sound (%u) heard %zu times\n",
                    what.c_str(), whole, end, static_cast<unsigned>(flag), kept ? "the later slots kept" : "the later slots cleared",
                    run.slot, run.spawn, at.list, static_cast<unsigned>(door_lock), door_locks);
    }

    // Room 324: its Golem Statue (hostile, not permanent) before the end, a gate the visibility
    // table hides (its flag: Room 317's switch) just before it, its orcs after it. With the gate
    // hidden (HideSprite: $7F7F, SF_HIDDEN) FindFreeSpriteSlot takes its slot first, and the list
    // stays ended in every release; with the gate shown the projectile takes the end slot, and
    // where the release keeps the later slots the orcs come back (their AI run again, from
    // CentreX/Y 0: never placed).
    void CheckKeptSlots324(const std::shared_ptr<const AssetSource>& assets, const RoomEntities::Data& data, const std::string& name)
    {
        const RoomGraphics room = assets->GetRoom(324);
        const std::string what = name + ": room 324";
        if (room.entity_flags.multiple_entity_hides.empty() || room.entity_flags.visibility.empty())
        {
            CHECK_MSG(false, what + ": no multiple_entity_hides or visibility entry");
            return;
        }
        const auto [flag, end_entity] = room.entity_flags.multiple_entity_hides.front();
        const auto& gate = room.entity_flags.visibility.front();
        const auto end = static_cast<std::size_t>(end_entity);
        const auto hidden = static_cast<std::size_t>(gate.entity);
        const std::size_t whole = room.entities.size();
        const bool kept = !assets->GetEntitySpawnRules().flag_hides_clear_later_slots;
        CHECK_MSG(gate.hide_on_flag_set && hidden + 1 == end, what + ": the visibility entry isn't the gate before the end");
        const EntityPosition start{32, 25, 8, 8, 32, Facing::SOUTH_WEST};
        std::string out;
        for (const bool gate_hidden : {true, false})
        {
            std::vector<uint16_t> flags = {flag};
            if (gate_hidden)
            {
                flags.push_back(gate.flag);
            }
            const KeptRun run = RunCharged(assets, data, 324, flags, start);
            const std::string how = what + (gate_hidden ? ", the gate hidden" : ", the gate shown");
            CHECK_MSG(run.frames.size() == 40, how + ": the player left the room");
            CHECK_MSG(run.entities == (kept ? whole : end) && run.load_end == end, how + ": the load");
            CHECK_MSG(run.spawn > 0, how + ": no spawn");
            if (run.spawn <= 0 || run.frames.size() != 40)
            {
                continue;
            }
            const KeptFrame& at = run.frames[static_cast<std::size_t>(run.spawn)];
            const KeptFrame& last = run.frames.back();
            // The slot it takes: the hidden gate's, or the end's
            CHECK_MSG(run.slot == (gate_hidden ? hidden : end) + 1, how + ": the projectile in slot " + std::to_string(run.slot));
            const bool back = !gate_hidden && kept;
            CHECK_MSG(at.list == (back ? whole : gate_hidden ? end : end + 1), how + ": the list " + std::to_string(at.list) + " long");
            // The orcs after the end move (their AI runs) only where they came back
            bool moved = false;
            for (std::size_t k = end + 1; k < whole && k + 1 < last.bodies.size(); ++k)
            {
                moved = moved || last.bodies[k + 1].centre_x != run.frames.front().bodies.at(k + 1).centre_x ||
                        last.bodies[k + 1].centre_y != run.frames.front().bodies.at(k + 1).centre_y;
            }
            CHECK_MSG(moved == back, how + ": the entities after the end " + (moved ? "move" : "don't move"));
            out += std::string(gate_hidden ? "gate hidden: " : "; gate shown: ") + "slot " + std::to_string(run.slot) + " on frame " +
                   std::to_string(run.spawn) + ", the list " + std::to_string(at.list) + " long" + (back ? ", the orcs back" : "");
        }
        std::printf("%s: %zu entities, the list cleared at %zu (flag %u), the gate %zu hidden by flag %u: %s\n", what.c_str(), whole, end,
                    static_cast<unsigned>(flag), hidden, static_cast<unsigned>(gate.flag), out.c_str());
    }

    void CheckRoom(const std::shared_ptr<const AssetSource>& assets, const RoomEntities::Data& data, const Room& where,
                   const std::string& name)
    {
        RoomGraphics room = assets->GetRoom(where.index);
        const std::string what = name + ": room " + std::to_string(where.index);
        uint16_t flag = 0;
        std::size_t k = 0;
        if (where.made_slot)
        {
            // The last flag (511, which no script of these rooms reads), the entry the room's first
            flag = 511;
            k = static_cast<std::size_t>(*where.made_slot);
            room.entity_flags.locked_doors.insert(room.entity_flags.locked_doors.begin(),
                                                  RoomEntityFlags::FlagEntity{flag, *where.made_slot});
        }
        else
        {
            if (room.entity_flags.locked_doors.empty())
            {
                CHECK_MSG(false, what + ": no locked door");
                return;
            }
            flag = room.entity_flags.locked_doors.front().flag;
            k = static_cast<std::size_t>(room.entity_flags.locked_doors.front().entity);
        }
        const std::size_t whole = room.entities.size();

        // Without the entropy: every frame the same
        Pair a = Make(assets, data, room, flag, false, false, where);
        Pair b = Make(assets, data, room, flag, true, false, where);
        CHECK_MSG(a.session->ListLength() == whole, what + ": (a) loads whole");
        CHECK_MSG(b.session->ListLength() == k, what + ": (b) loads ended at " + std::to_string(k) + ", not " +
                                                    std::to_string(b.session->ListLength()));
        a.state->flags.Set(flag, true);
        a.session->EndSpriteList(k);
        // (a)'s bodies past the end, and their poses: no walk may touch them (UpdateFrames, the
        // collision and gravity walks, the scripts...)
        const SpriteList after_end(a.session->GetBodies().begin() + static_cast<std::ptrdiff_t>(k + 1), a.session->GetBodies().end());
        std::vector<SpritePose> poses;
        for (std::size_t i = k; i < a.session->GetEntities().GetEntities().size(); ++i)
        {
            poses.push_back(a.session->GetEntities().GetEntities()[i].pose);
        }
        int frames = 0;
        std::string stop = "the frames ran out";
        for (int frame = 0; frame < FRAMES; ++frame)
        {
            a.session->OnTick(Pad(frame));
            b.session->OnTick(Pad(frame));
            if (!InRoom(*a.session, where.index) || !InRoom(*b.session, where.index))
            {
                CHECK_MSG(InRoom(*a.session, where.index) == InRoom(*b.session, where.index), what + ": one left the room on frame " +
                                                                                                  std::to_string(frame));
                stop = "the player left the room";
                break;
            }
            // A spawn into the end slot reopens (a)'s list: (b) has no such slot
            if (ListEnd(a.session->GetBodies()) != k + 1)
            {
                stop = "a spawn took the end slot";
                break;
            }
            std::string d = Compare(*a.session, *b.session, k, true);
            for (std::size_t i = 0; i < after_end.size() && d.empty(); ++i)
            {
                const std::string past = Differ(a.session->GetBodies().at(k + 1 + i), after_end[i], false);
                const SpritePose& pose = a.session->GetEntities().GetEntities().at(k + i).pose;
                if (!past.empty() || pose.animation != poses[i].animation || pose.frame != poses[i].frame || pose.hflip != poses[i].hflip)
                {
                    d = "(a)'s entity " + std::to_string(k + i) + ", past the end, changed: " + (past.empty() ? "its pose" : past);
                }
            }
            if (!d.empty())
            {
                CHECK_MSG(false, what + " frame " + std::to_string(frame) + ": " + d);
                break;
            }
            ++frames;
        }
        CHECK_MSG(frames >= 30, what + ": only " + std::to_string(frames) + " frames compared");

        // With the entropy: the first read adds the whole room's H (as (c), never ended), the later
        // ones the ended list's (as (b))
        const ControllerEntropy entropy = MakeControllerEntropy(assets->GetCombatRules());
        Pair ae = Make(assets, data, room, flag, false, true, where);
        Pair be = Make(assets, data, room, flag, true, true, where);
        Pair ce = Make(assets, data, room, flag, false, true, where);
        Pair c = Make(assets, data, room, flag, false, false, where);
        Pair a2 = Make(assets, data, room, flag, false, false, where);
        ae.state->flags.Set(flag, true);
        ae.session->EndSpriteList(k);
        ce.state->flags.Set(flag, true);
        c.state->flags.Set(flag, true);
        a2.state->flags.Set(flag, true);
        a2.session->EndSpriteList(k);
        int first_read = -1;
        std::string entropy_note;
        for (int frame = 0; frame < 12 && first_read < 0; ++frame)
        {
            for (RoomSession* s : {&*ae.session, &*be.session, &*ce.session, &*c.session, &*a2.session})
            {
                s->OnTick(Pad(frame));
            }
            // The frame the pad was first read: (a) then adds what (c) adds, wherever nothing else
            // drew differently (the two agree without the entropy)
            if (ae.session->GetRandom().GetSeed() != a2.session->GetRandom().GetSeed())
            {
                first_read = frame;
                if (c.session->GetRandom().GetSeed() == a2.session->GetRandom().GetSeed())
                {
                    CHECK_MSG(ae.session->GetRandom().GetSeed() == ce.session->GetRandom().GetSeed(),
                              what + ": the first read after the end adds the ended list's d6, not the last LoadSprites'");
                    entropy_note = "first read on frame " + std::to_string(frame) + " adds the whole room's H " +
                                   std::to_string(entropy.High(whole)) + " (the ended list's " + std::to_string(entropy.High(k)) + ")";
                }
                else
                {
                    entropy_note = "first read on frame " + std::to_string(frame) + " (the whole room draws differently: not compared)";
                }
            }
        }
        CHECK_MSG(first_read >= 0, what + ": no controller read in 12 frames");
        std::printf("%s: %zu entities, the end at %zu (flag %u): %d frames the same (%s); %s\n", what.c_str(), whole, k,
                    static_cast<unsigned>(flag), frames, stop.c_str(), entropy_note.c_str());
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: %s ARCHIVE.zip...\n", argv[0]);
        return 2;
    }
    const std::vector<Room> rooms = {
        {21, 488, 628, 32, std::nullopt}, {179, 458, 442, 80, std::nullopt}, {317, 408, 516, 32, std::nullopt},
        {228, 416, 380, 0, std::nullopt}, {1, 392, 392, 32, 1},               {557, 536, 328, 16, 1},
    };
    for (int i = 1; i < argc; ++i)
    {
        const int failed = check::failed;
        try
        {
            const auto assets = OpenAssetSource(argv[i]);
            const RoomEntities::Data data = EntityData(assets);
            for (const Room& room : rooms)
            {
                CheckRoom(assets, data, room, argv[i]);
            }
            CheckLifeStock(assets, data, argv[i]);
            CheckFrozenPoses(assets, data, argv[i]);
            CheckFrozenActing(assets, data, argv[i]);
            CheckKeptSlots(assets, data, argv[i]);
            CheckKeptSlots324(assets, data, argv[i]);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, std::string(argv[i]) + ": " + e.what());
        }
        std::printf("%s: %s\n", argv[i], check::failed == failed ? "passed" : "FAILED");
    }
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
