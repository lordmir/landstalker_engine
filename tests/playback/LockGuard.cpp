// lock_guard_test: the controller playback's softlock guard (src/PlaybackGuard.h), in the game's
// frame (RoomSession, the guard on), on hand-made rooms and scripts:
// - G1: the lock's owner stops at a command the engine doesn't run, is despawned, or halts (Pause
//   0): the guard stops the playback in that frame, logged; with the guard off the lock stays; a
//   sequence that ends in a hold is let play to its hold first; despawned or halted, it is left
//   alone while another entity can still release it (Room 28's Behaviour130 and 132); past the
//   sprite list's end (EndSpriteList), the same, and no entity past the end counts as one that can;
// - G2: the owner's script goes round a loop that never releases it: stopped once the entity comes
//   back into the loop (on the frame it does: a pause re-run isn't a return, and a loop entered
//   after the lock is only back on its second arrival); a script that releases it later is left
//   alone;
// - G3: a lock carried into a room (a pit fall) where no entity can release it or take it over:
//   stopped as the room loads; where one can (a release, or a lock of its own that takes it over),
//   left alone; once each that could has stopped (one that loops in a tick), stopped;
// - the owner after a release is the guard's, as Lua's game.playback_owner reads it;
// - a lock not a behaviour's (a door's walk...) is left alone;
// - and the room 751 clear (rooms/room_actions.yaml: Room751's entry, if W is $00FE it writes 0,
//   customroomactions1.asm; RoomSession::RunRoomActions writes it through ControllerPlayback): a
//   lock carried into 751 is cleared as the room loads, its owner the room's; a door's walk ($0911) and a played sequence
//   into 751 are kept, a lock into 750 too; a list with the entry on Room750 clears in 750 instead;
// - the static walk on hand-made scripts: a Pause 0 halts (STOPS, the command after it never
//   reached), a release ahead RELEASES, a loop without one CYCLES.
// And, given archives, the engine's static walk (EntityBehaviours::WalkLock, LOCK) from each lock
// site of the archive's scripts (a LockPlayerInput, or a PlaybackInput of a sequence that ends in a
// hold) against a golden file of tools/locks.py's (tests/playback/data/lock_sites.txt): RELEASE, LOOP
// or STOP <command>, the same in every archive. Regenerate the file deliberately when the engine
// binds new commands or answers new conditions.
//
// Usage: lock_guard_test [--golden FILE ARCHIVE.zip...] [--sites ARCHIVE.zip]. ctest runs the
// hand-made rooms; the archives are the user's, given as arguments. --sites prints an archive's
// sites as the golden file lists them (the engine's walk, to regenerate it).
#include "../collision/Check.h"
#include "../collision/PlaybackFixture.h"

#include "AssetSource.h"
#include "RoomActionFiles.h"
#include "RoomSession.h"
#include "TextFont.h"
#include "dialogue/ScriptRunner.h"
#include "dialogue/TextPrinter.h"
#include "world/WorldFields.h"

#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using Owner = ControllerPlayback::Owner;

    constexpr uint16_t TYPE = 1;
    constexpr uint8_t SPRITE = 1;
    constexpr uint16_t ROOM = 1;
    constexpr uint16_t BELOW = 2;       // The pit's destination: no entity
    constexpr uint16_t BELOW_FREED = 3; // Another, with an entity that releases the lock
    constexpr uint16_t BELOW_TAKEN = 4; // Another, with an entity that takes the lock over (TAKEOVER)
    constexpr uint16_t BELOW_LOOPS = 5; // Another, with an entity that would release it but loops
    constexpr uint16_t FLOOR_PIT = 0x0007;
    constexpr std::size_t HOLD_SEQUENCE = 33; // Down-right for 20 frames, then a hold
    // The frames (0-based) the guard releases LOCK_LOOP's and LOCK_ENTERS' locks (G2)
    constexpr int LOOP_RELEASE_FRAME = 2;
    constexpr int ENTERS_RELEASE_FRAME = 7;

    // Command bytes made up for these scripts (but Pause's 0), and their records' sizes
    enum Cmd : uint8_t
    {
        PAUSE = 0x00,
        GOTO = 0x31,
        LOCK = 0x32,
        RESET = 0x33,
        PLAY = 0x34,
        DESPAWN = 0x35,
        UNBOUND = 0x36, // A command the engine doesn't run
    };
    BehaviourProgram::Commands MakeCommands()
    {
        BehaviourProgram::Commands c;
        c[PAUSE] = BehaviourProgram::Command{"Pause", 2, 0};
        c[GOTO] = BehaviourProgram::Command{"GoToInstruction", 2, 1};
        c[LOCK] = BehaviourProgram::Command{"LockPlayerInput", 1, 0};
        c[RESET] = BehaviourProgram::Command{"ResetPlayback", 1, 0};
        c[PLAY] = BehaviourProgram::Command{"PlaybackInput", 2, 0};
        c[DESPAWN] = BehaviourProgram::Command{"DespawnEntity", 1, 0};
        c[UNBOUND] = BehaviourProgram::Command{"StartLoCutscene", 2, 0};
        return c;
    }

    enum Script : uint16_t
    {
        HALT,          // Pause 0
        LOCK_STOP,     // LockPlayerInput, StartLoCutscene 1
        LOCK_DESPAWN,  // LockPlayerInput, DespawnEntity
        LOCK_HALT,     // LockPlayerInput, Pause 0
        LOCK_LOOP,     // LockPlayerInput, Pause 2, GoToInstruction 2: no release
        LOCK_RELEASE,  // LockPlayerInput, Pause 30, ResetPlayback, Pause 1, GoToInstruction 4
        PLAY_STOP,     // PlaybackInput 33, StartLoCutscene 1
        LOCK_STAY,     // LockPlayerInput, Pause 200 (then FREE's bytes: a release)
        FREE,          // Pause 40, ResetPlayback, Pause 1, GoToInstruction 3
        HALT_RESET,    // Pause 0, ResetPlayback: the reset never reached
        TAKE_OVER,     // Pause 40, LockPlayerInput, StartLoCutscene 1
        RESET_LOOP,    // ResetPlayback, GoToInstruction 0: a loop in a tick, undone (Stop::LOOP)
        LOCK_ENTERS,   // LockPlayerInput, Pause 5, Pause 2, GoToInstruction 3: the loop entered later
        SCRIPT_COUNT,
    };
    std::vector<std::vector<uint8_t>> MakeScripts()
    {
        std::vector<std::vector<uint8_t>> s(SCRIPT_COUNT);
        s[HALT] = {PAUSE, 0};
        s[LOCK_STOP] = {LOCK, UNBOUND, 1};
        s[LOCK_DESPAWN] = {LOCK, DESPAWN};
        s[LOCK_HALT] = {LOCK, PAUSE, 0};
        s[LOCK_LOOP] = {LOCK, PAUSE, 2, GOTO, static_cast<uint8_t>(-2)};
        s[LOCK_RELEASE] = {LOCK, PAUSE, 30, RESET, PAUSE, 1, GOTO, static_cast<uint8_t>(-2)};
        s[PLAY_STOP] = {PLAY, static_cast<uint8_t>(HOLD_SEQUENCE), UNBOUND, 1};
        s[LOCK_STAY] = {LOCK, PAUSE, 200};
        s[FREE] = {PAUSE, 40, RESET, PAUSE, 1, GOTO, static_cast<uint8_t>(-2)};
        s[HALT_RESET] = {PAUSE, 0, RESET};
        s[TAKE_OVER] = {PAUSE, 40, LOCK, UNBOUND, 1};
        s[RESET_LOOP] = {RESET, GOTO, static_cast<uint8_t>(-1)};
        s[LOCK_ENTERS] = {LOCK, PAUSE, 5, PAUSE, 2, GOTO, static_cast<uint8_t>(-2)};
        return s;
    }

    std::shared_ptr<BehaviourData> MakeBehaviours()
    {
        std::vector<std::size_t> lengths;
        std::vector<uint8_t> bytes;
        for (const auto& script : MakeScripts())
        {
            lengths.push_back(script.size());
            bytes.insert(bytes.end(), script.begin(), script.end());
        }
        BehaviourSpawnRules spawn;
        spawn.item_behaviour = HALT;
        spawn.stagger_behaviour = SCRIPT_COUNT; // None
        return std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram(lengths, bytes, MakeCommands()), spawn, {}});
    }

    std::vector<std::string> logs;
    std::size_t CountLogs(const std::string& part)
    {
        std::size_t count = 0;
        for (const auto& message : logs)
        {
            count += message.find(part) != std::string::npos;
        }
        return count;
    }

    // A room action list of Room751's stock entry, on room
    std::shared_ptr<const RoomAct::RoomActionList> MakeRoomActions(uint16_t room)
    {
        std::vector<std::string> names;
        for (int i = 0; i < 800; ++i)
        {
            names.push_back("Room" + std::to_string(i));
        }
        const std::string text = "room_actions:\n  - room: Room" + std::to_string(room) +
                                 "\n    if: {playback: {word: 0x00FE}}\n    then:\n      - set: {playback: {word: 0x0000}}\n";
        return std::make_shared<const RoomAct::RoomActionList>(RoomActionFiles::Read(text, names, 0x200, "test"));
    }

    RoomEntities::Data MakeEntityData()
    {
        auto types = std::make_shared<EntityTypes>();
        (*types)[TYPE] = EntityType{"Walker", SPRITE, {}, {}, 0, {}, {}};
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->first_item_type = 0xC0;
        rules->item_sprite = SPRITE;
        rules->speeds = {0, 1, 2, 4, 8, 0, 0, 0};
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = 16;
        sheet->origin_x = sheet->origin_y = 8;
        sheet->size = 8;
        sheet->height = 16;
        sheet->frames = {std::vector<uint8_t>(256, 1)};
        sheet->animations.assign(10, {0, 0, 0, 0});
        RoomEntities::Data data;
        data.behaviours = MakeBehaviours();
        data.types = types;
        data.rules = rules;
        data.sheets = [sheet](uint8_t id) { return id == SPRITE ? sheet : nullptr; };
        data.log = [](const std::string& message) { logs.push_back(message); };
        return data;
    }

    PhysicsRules MakePhysics()
    {
        PhysicsRules physics;
        physics.player_size = 8;
        physics.player_height = 31;
        physics.fall_steps = {1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
        physics.flat_top_sprite = 28;
        return physics;
    }

    // A flat room of 20x20 cells (map cells 12-31) at height 0, walled at height 2 round its edge
    constexpr int ROOM_CELLS = 20;
    constexpr uint16_t WALL = 0x0200;
    RoomGraphics MakeRoom(uint16_t index)
    {
        RoomGraphics room;
        room.info.index = room.info.original = index;
        room.info.name = "Room" + std::to_string(index);
        room.map.heightmap_width = room.map.heightmap_height = ROOM_CELLS;
        room.map.heightmap.assign(ROOM_CELLS * ROOM_CELLS, 0);
        for (int i = 0; i < ROOM_CELLS; ++i)
        {
            room.map.heightmap[i] = room.map.heightmap[(ROOM_CELLS - 1) * ROOM_CELLS + i] = WALL;
            room.map.heightmap[i * ROOM_CELLS] = room.map.heightmap[i * ROOM_CELLS + ROOM_CELLS - 1] = WALL;
        }
        return room;
    }
    void SetCell(RoomGraphics& room, int x, int y, uint16_t word)
    {
        room.map.heightmap[(y - RoomMap::HEIGHTMAP_OFFSET) * ROOM_CELLS + (x - RoomMap::HEIGHTMAP_OFFSET)] = word;
    }

    RoomEntity MakeEntity(int x, int y, uint16_t behaviour)
    {
        RoomEntity entity;
        entity.type = TYPE;
        entity.position = EntityPosition{x, y, 8, 8, 0, Facing::NORTH_EAST};
        entity.behaviour = behaviour;
        entity.speed = 1;
        entity.no_pickup = true;
        entity.no_gravity = true;
        return entity;
    }

    const EntityPosition PLAYER{29, 29, 8, 8, 0, Facing::SOUTH_WEST};

    RoomEntities::Data WithRoomActions(RoomEntities::Data data, std::shared_ptr<const RoomAct::RoomActionList> room_actions)
    {
        data.room_actions = std::move(room_actions);
        return data;
    }

    // A session of a room with an entity of each script given, the guard on or not; the rooms
    // below a pit: BELOW (no entity), BELOW_FREED (an entity whose script releases the lock)
    struct Session
    {
        RoomSession session;
        Session(const std::vector<uint16_t>& scripts, bool guard, const EntityPosition& player = PLAYER, uint16_t pit = 0,
                std::shared_ptr<const RoomAct::RoomActionList> room_actions = nullptr)
            : session(
                  [](uint16_t index) {
                      RoomGraphics room = MakeRoom(index);
                      if (index == BELOW_FREED)
                      {
                          room.entities.push_back(MakeEntity(20, 20, FREE));
                      }
                      if (index == BELOW_TAKEN)
                      {
                          room.entities.push_back(MakeEntity(20, 20, TAKE_OVER));
                      }
                      if (index == BELOW_LOOPS)
                      {
                          room.entities.push_back(MakeEntity(20, 20, RESET_LOOP));
                      }
                      return room;
                  },
                  MakePhysics(), MakeInputPlayback(), RoomMusic{}, WithRoomActions(MakeEntityData(), std::move(room_actions)))
        {
            session.SetPlaybackGuard(guard);
            RoomGraphics room = MakeRoom(ROOM);
            int x = 16;
            for (uint16_t script : scripts)
            {
                room.entities.push_back(MakeEntity(x, 16, script));
                x += 2;
            }
            if (pit)
            {
                SetCell(room, player.x, player.y, FLOOR_PIT);
                room.info.fall_destination = pit;
            }
            session.Enter(std::move(room), player);
        }
        const ControllerPlayback& Playback() { return session.GetPlayback(); }
        void Tick(int frames = 1)
        {
            for (int i = 0; i < frames; ++i)
            {
                session.OnTick(Joypad{});
            }
        }
    };

    // G1: the owner stops at a command the engine doesn't run, despawns or halts, in the frame it
    // takes the lock: stopped that frame, logged once; with the guard off the lock stays
    void CheckOwnerStops()
    {
        for (uint16_t script : {LOCK_STOP, LOCK_DESPAWN, LOCK_HALT})
        {
            logs.clear();
            Session s({script}, true);
            s.Tick();
            CHECK_EQ(s.Playback().Word(), 0);
            CHECK(s.Playback().GetOwner().kind == Owner::Kind::GUARD);
            CHECK_EQ(CountLogs("playback guard: released the lock"), 1u);
            CHECK_EQ(CountLogs("in Room1"), 1u);
            s.Tick(5);
            CHECK_EQ(s.Playback().Word(), 0);
            CHECK_EQ(CountLogs("playback guard"), 1u);

            logs.clear();
            Session off({script}, false);
            off.Tick(10);
            CHECK_EQ(off.Playback().Word(), ControllerPlayback::LOCK_WORD);
            CHECK_EQ(CountLogs("playback guard"), 0u);
        }
        // (xf stage 3) Another entity releases it 40 frames on (FREE): its owner despawned or halted,
        // the ends the game's scripts have, the lock holds till then, as in the game; its owner
        // stopped at a command the engine doesn't run, the guard's at once. One that takes it over
        // the same, its own from then on (stopped where that one's script stops); and one that halts
        // before its release frees nobody
        for (uint16_t script : {LOCK_DESPAWN, LOCK_HALT, LOCK_STOP})
        {
            logs.clear();
            Session s({script, FREE}, true);
            s.Tick();
            const bool ended = script != LOCK_STOP;
            CHECK_EQ(s.Playback().Word(), ended ? ControllerPlayback::LOCK_WORD : 0);
            CHECK_EQ(CountLogs("playback guard"), ended ? 0u : 1u);
            s.Tick(35);
            CHECK_EQ(s.Playback().Word(), ended ? ControllerPlayback::LOCK_WORD : 0);
            s.Tick(10);
            CHECK_EQ(s.Playback().Word(), 0);
            CHECK_EQ(CountLogs("playback guard"), ended ? 0u : 1u);
        }
        {
            logs.clear();
            Session s({LOCK_DESPAWN, TAKE_OVER}, true);
            s.Tick(35);
            CHECK_EQ(s.Playback().Word(), ControllerPlayback::LOCK_WORD);
            CHECK_EQ(CountLogs("playback guard"), 0u);
            s.Tick(10);
            CHECK_EQ(s.Playback().Word(), 0);
            CHECK_EQ(CountLogs("playback guard: released the lock"), 1u);
        }
        {
            logs.clear();
            Session s({LOCK_DESPAWN, HALT_RESET}, true);
            s.Tick();
            CHECK_EQ(s.Playback().Word(), 0);
            CHECK_EQ(CountLogs("playback guard: released the lock"), 1u);
        }
        // The sprite list ended at the owner, which waits with the lock: its script never runs again
        // (UpdateEntities stops before it), so the guard stops the playback the next frame; not with
        // the guard off, nor while FREE, before the end, can release it; FREE past the end can't
        for (const bool guard : {true, false})
        {
            logs.clear();
            Session s({HALT, LOCK_STAY}, guard);
            s.Tick();
            CHECK_EQ(s.Playback().Word(), ControllerPlayback::LOCK_WORD);
            s.session.EndSpriteList(1);
            s.Tick();
            CHECK_EQ(s.Playback().Word(), guard ? 0 : ControllerPlayback::LOCK_WORD);
            CHECK_EQ(CountLogs("playback guard: released the lock"), guard ? 1u : 0u);
            CHECK_EQ(CountLogs("past the end of the sprite list"), guard ? 1u : 0u);
        }
        for (const bool before : {true, false})
        {
            logs.clear();
            Session s({before ? FREE : LOCK_STAY, before ? LOCK_STAY : FREE}, true);
            s.Tick();
            CHECK_EQ(s.Playback().Word(), ControllerPlayback::LOCK_WORD);
            s.session.EndSpriteList(before ? 1 : 0);
            s.Tick();
            CHECK_EQ(s.Playback().Word(), before ? ControllerPlayback::LOCK_WORD : 0);
            CHECK_EQ(CountLogs("playback guard"), before ? 0u : 1u);
            s.Tick(45); // (FREE's release, where it runs)
            CHECK_EQ(s.Playback().Word(), 0);
            CHECK_EQ(CountLogs("playback guard"), before ? 0u : 1u);
        }
    }

    // G1 waits for the hold: the owner's sequence plays to it (20 frames), then the guard stops it
    void CheckWaitsForHold()
    {
        const InputPlaybackRules rules = MakeInputPlayback();
        logs.clear();
        Session s({PLAY_STOP}, true);
        s.Tick();
        const InputPlaybackRules::Step first = rules.sequences[HOLD_SEQUENCE].steps[0];
        CHECK_EQ(s.Playback().Word(), static_cast<uint16_t>(first.buttons << 8 | first.timer));
        int frames = 1;
        while (s.Playback().Word() != 0 && frames < 60)
        {
            CHECK_EQ(CountLogs("playback guard"), 0u);
            s.Tick();
            ++frames;
        }
        CHECK_EQ(s.Playback().Word(), 0);
        CHECK_EQ(frames, static_cast<int>(first.timer) + 1);
        CHECK_EQ(CountLogs("playback guard: released the lock"), 1u);
    }

    // G2: a loop that never releases the lock: stopped once the entity is back in the loop; a
    // script that releases it later is left alone
    void CheckDeadLoop()
    {
        logs.clear();
        Session s({LOCK_LOOP}, true);
        s.Tick();
        CHECK_EQ(s.Playback().Word(), ControllerPlayback::LOCK_WORD);
        s.Tick(8);
        CHECK_EQ(s.Playback().Word(), 0);
        CHECK_EQ(CountLogs("goes round a loop that never releases it"), 1u);

        logs.clear();
        Session off({LOCK_LOOP}, false);
        off.Tick(20);
        CHECK_EQ(off.Playback().Word(), ControllerPlayback::LOCK_WORD);

        logs.clear();
        Session r({LOCK_RELEASE}, true);
        r.Tick(30);
        CHECK_EQ(r.Playback().Word(), ControllerPlayback::LOCK_WORD);
        r.Tick(5);
        CHECK_EQ(r.Playback().Word(), 0);
        CHECK_EQ(CountLogs("playback guard"), 0u);

        // The frame of the release: LOCK_LOOP is in its loop as it locks (back on its first arrival
        // from GoToInstruction, its Pause's second run not one); LOCK_ENTERS walks into its loop
        // after the lock, and is back on its second arrival
        for (const auto& [script, frame] : {std::pair<uint16_t, int>{LOCK_LOOP, LOOP_RELEASE_FRAME},
                                            std::pair<uint16_t, int>{LOCK_ENTERS, ENTERS_RELEASE_FRAME}})
        {
            logs.clear();
            Session t({script}, true);
            int released = -1;
            for (int i = 0; i < 40 && released < 0; ++i)
            {
                t.Tick();
                if (t.Playback().Word() == 0)
                {
                    released = i;
                }
            }
            CHECK_EQ(released, frame);
            CHECK_EQ(CountLogs("goes round a loop that never releases it"), 1u);
        }
    }

    // G3: the lock carried down a pit (the player falls from z 32 onto it, locked on the way) into a
    // room no entity of which can release it: stopped as it loads; into one with an entity that
    // releases it 40 frames on: left to it; into one with an entity that takes it over 40 frames on:
    // left to it, then it's that entity's (stopped once its script does); into one whose only entity
    // that could release it loops in its first tick (undone, Stop::LOOP): stopped then
    void CheckOrphan()
    {
        for (const uint16_t below : {BELOW_TAKEN, BELOW_LOOPS})
        {
            logs.clear();
            const EntityPosition above{25, 25, 8, 8, 32, Facing::SOUTH_WEST};
            Session s({LOCK_STAY}, true, above, below);
            s.Tick();
            CHECK_EQ(s.Playback().Word(), ControllerPlayback::LOCK_WORD);
            for (int i = 0; i < 300 && s.session.GetRoomIndex() == ROOM; ++i)
            {
                s.Tick();
            }
            for (int i = 0; i < 300 && s.session.IsChangingRoom(); ++i)
            {
                s.Tick();
            }
            CHECK_EQ(s.session.GetRoomIndex(), below);
            CHECK_EQ(s.Playback().Word(), ControllerPlayback::LOCK_WORD);
            CHECK_EQ(CountLogs("playback guard"), 0u);
            if (below == BELOW_LOOPS)
            {
                s.Tick();
                CHECK(s.session.GetBehaviours().GetEntities().at(0).state.stopped == BehaviourState::Stop::LOOP);
                CHECK_EQ(s.Playback().Word(), 0);
                CHECK_EQ(CountLogs("no entity of Room5 can release it or take it over"), 1u);
                continue;
            }
            s.Tick(30);
            CHECK_EQ(s.Playback().Word(), ControllerPlayback::LOCK_WORD);
            CHECK_EQ(CountLogs("playback guard"), 0u);
            s.Tick(15);
            CHECK_EQ(s.Playback().Word(), 0);
            CHECK_EQ(CountLogs("playback guard: released the lock B" + std::to_string(TAKE_OVER) + " e0 took in Room4: its script stopped"), 1u);
        }
        for (const bool freed : {false, true})
        {
            logs.clear();
            const EntityPosition above{25, 25, 8, 8, 32, Facing::SOUTH_WEST};
            Session s({LOCK_STAY}, true, above, freed ? BELOW_FREED : BELOW);
            s.Tick();
            CHECK_EQ(s.Playback().Word(), ControllerPlayback::LOCK_WORD);
            for (int i = 0; i < 300 && s.session.GetRoomIndex() == ROOM; ++i)
            {
                s.Tick();
            }
            for (int i = 0; i < 300 && s.session.IsChangingRoom(); ++i)
            {
                s.Tick();
            }
            CHECK_EQ(s.session.GetRoomIndex(), freed ? BELOW_FREED : BELOW);
            if (!freed)
            {
                CHECK_EQ(s.Playback().Word(), 0);
                CHECK_EQ(CountLogs("no entity of Room2 can release it or take it over"), 1u);
                continue;
            }
            CHECK_EQ(s.Playback().Word(), ControllerPlayback::LOCK_WORD);
            CHECK_EQ(CountLogs("playback guard"), 0u);
            s.Tick(60);
            CHECK_EQ(s.Playback().Word(), 0);
            CHECK_EQ(CountLogs("playback guard"), 0u);
        }
    }

    // A lock that isn't a behaviour's is left alone
    void CheckOtherOwners()
    {
        logs.clear();
        Session s({HALT}, true);
        s.session.GetPlayback().Lock(Owner{Owner::Kind::LUA});
        s.Tick(10);
        CHECK_EQ(s.Playback().Word(), ControllerPlayback::LOCK_WORD);
        CHECK_EQ(CountLogs("playback guard"), 0u);
    }

    // Down a pit into room with the playback as set, the list's entry on entry_room: the word once
    // the room has loaded (the next frame's playback not yet read), and its owner then
    uint16_t IntoRoom(uint16_t room, uint16_t entry_room, const std::function<void(ControllerPlayback&)>& set,
                      Owner::Kind* owner = nullptr)
    {
        Session s({HALT}, true, EntityPosition{25, 25, 8, 8, 0, Facing::SOUTH_WEST}, room, MakeRoomActions(entry_room));
        set(s.session.GetPlayback());
        for (int i = 0; i < 300 && s.session.GetRoomIndex() == ROOM; ++i)
        {
            s.Tick();
        }
        CHECK_EQ(s.session.GetRoomIndex(), room);
        if (owner)
        {
            *owner = s.Playback().GetOwner().kind;
        }
        return s.Playback().Word();
    }

    void CheckRoom751()
    {
        logs.clear();
        constexpr uint16_t R750 = 750, R751 = 751;
        const auto lock = [](ControllerPlayback& p) { p.Lock(Owner{Owner::Kind::SCENARIO}); };
        Owner::Kind cleared = Owner::Kind::NONE;
        CHECK_EQ(IntoRoom(R751, R751, lock, &cleared), 0);
        CHECK(cleared == Owner::Kind::ROOM);
        Owner::Kind kept = Owner::Kind::NONE;
        CHECK_EQ(IntoRoom(R750, R751, lock, &kept), ControllerPlayback::LOCK_WORD);
        CHECK(kept == Owner::Kind::SCENARIO);
        CHECK_EQ(IntoRoom(R750, R750, lock), 0);
        CHECK_EQ(IntoRoom(R751, R750, lock), ControllerPlayback::LOCK_WORD);
        // A walk ($0911: a door's) and a played sequence: not the lock word
        const uint16_t walk = IntoRoom(R751, R751, [](ControllerPlayback& p) { p.SetWord(0x0911, Owner{Owner::Kind::SCENARIO}); });
        CHECK(walk != 0);
        CHECK_EQ(walk & 0xFF00, 0x0900);
        CHECK(IntoRoom(R751, R751, [](ControllerPlayback& p) { p.Start(47, Owner{Owner::Kind::SCENARIO}); }) != 0);
        CHECK_EQ(CountLogs("playback guard"), 0u);
    }

    // The static walk (EntityBehaviours::WalkLock): a Pause 0 halts the script for good (STOPS, not
    // a fall through to what follows), a release ahead RELEASES, a loop without one CYCLES
    void CheckWalk()
    {
        const auto behaviours = MakeBehaviours();
        EntityBehaviours::Data data{behaviours, nullptr, nullptr, [](const std::string&) {}};
        const EntityBehaviours walker(data);
        const BehaviourProgram& program = behaviours->program;
        const InputPlaybackRules rules = MakeInputPlayback();
        const uint32_t features = world::GAME_STATE | world::MEMORY | world::LUA_STATE | world::PLAYBACK;
        using Mode = EntityBehaviours::WalkMode;
        using End = BehaviourProgram::WalkEnd;
        const auto walk = [&](uint16_t script, uint32_t skip, Mode mode) {
            return walker.WalkLock(program.GetScriptStart(script) + skip, mode, features, rules);
        };
        const auto halt = walk(LOCK_HALT, 1, Mode::LOCK);
        CHECK(halt.end == End::STOPS);
        CHECK_EQ(halt.at, program.GetScriptStart(LOCK_HALT) + 1);
        CHECK(walk(HALT_RESET, 0, Mode::TAKEOVER).end == End::STOPS);
        CHECK(walk(FREE, 0, Mode::TAKEOVER).end == End::RELEASES);
        CHECK(walk(LOCK_RELEASE, 1, Mode::LOCK).end == End::RELEASES);
        CHECK(walk(LOCK_LOOP, 1, Mode::LOCK).end == End::CYCLES);
    }

    // The lock sites of an archive's scripts, and the walk's result from each, as locks.py writes them.
    // The walk is a session's (RoomSession, with a game state and the archive's cutscenes), so a
    // StartLoCutscene or StartHiCutscene goes on past its record, or releases the lock, as the
    // cutscene it starts would (RoomSession's CutsceneHost), or stops there if the engine can't run it.
    std::vector<std::string> LockSites(const AssetSource& assets)
    {
        const auto behaviours = assets.GetBehaviours();
        const InputPlaybackRules& rules = assets.GetInputPlaybackRules();
        RoomEntities::Data entity_data;
        entity_data.behaviours = behaviours;
        auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(assets.GetGameStateRules()), [](uint16_t) -> uint8_t { return 9; });
        RoomSession session([](uint16_t) -> RoomGraphics { throw std::runtime_error("no rooms"); }, assets.GetPhysicsRules(), rules,
                            assets.GetRoomMusic(), entity_data, state);
        session.SetCutscenes(std::shared_ptr<const Landstalker::Cutscenes::CutsceneSet>(std::shared_ptr<void>(), &assets.GetCutscenes()));
        // Their dialogues as play runs them (the archive's dialogue/, a script textbox): without, every
        // cutscene with a dialogue would stop the walk
        session.SetDialogue(std::shared_ptr<const Landstalker::Dialogue::DialogueData>(std::shared_ptr<void>(), &assets.GetDialogue()),
                            dialogue::MakeGainItemRules(assets.GetActionRules().gain_item), {});
        dialogue::TextPrinter text(std::shared_ptr<const AssetSource>(std::shared_ptr<void>(), &assets), std::make_shared<TextFont>(16, 15));
        session.SetScriptText(&text);
        const EntityBehaviours& walker = session.GetBehaviours();
        const BehaviourProgram& program = behaviours->program;
        // What the engine's conditions read in play: EngineWorld's, with a playback
        const uint32_t features = world::GAME_STATE | world::MEMORY | world::LUA_STATE | world::PLAYBACK;
        const auto holds = [&rules](std::size_t k) {
            return k < rules.sequences.size() && !rules.sequences[k].steps.empty() && rules.sequences[k].steps.back().IsHold();
        };
        std::vector<std::string> sites;
        for (std::size_t id = 0; id < program.GetScriptCount(); ++id)
        {
            const uint32_t start = program.GetScriptStart(id);
            const uint32_t end = start + static_cast<uint32_t>(program.GetScriptSize(id));
            int number = 0;
            for (uint32_t at = start; at < end;)
            {
                const BehaviourProgram::Command* command = program.GetCommand(program.GetByte(at));
                if (!command)
                {
                    break;
                }
                ++number;
                const uint8_t param = program.GetByte(at + 1);
                const bool lock = command->name == "LockPlayerInput";
                if (lock || (command->name == "PlaybackInput" && holds(param >= 0x80 ? 0 : param)))
                {
                    char name[32];
                    std::snprintf(name, sizeof(name), "B%03zu", id);
                    std::string line = std::string(name) + " #" + std::to_string(number) + " " + command->name +
                                       (lock ? "" : " " + std::to_string(param)) + ": ";
                    const auto walk = walker.WalkLock(at + command->size, EntityBehaviours::WalkMode::LOCK, features, rules);
                    if (walk.end == BehaviourProgram::WalkEnd::RELEASES)
                    {
                        line += "RELEASE";
                    }
                    else if (walk.end == BehaviourProgram::WalkEnd::CYCLES)
                    {
                        line += "LOOP";
                    }
                    else if (walk.at >= program.GetSize() || !program.GetCommand(program.GetByte(walk.at)))
                    {
                        line += "STOP end";
                    }
                    else
                    {
                        const std::string& stop = program.GetCommand(program.GetByte(walk.at))->name;
                        line += "STOP " + stop;
                        if (stop == "WaitForCondition" || stop == "Pause")
                        {
                            line += " " + std::to_string(program.GetByte(walk.at + 1));
                        }
                    }
                    sites.push_back(line);
                }
                at += command->size;
            }
        }
        return sites;
    }

    void CheckGolden(const std::string& golden_path, const std::vector<std::string>& archives)
    {
        std::ifstream file(golden_path);
        CHECK(file.good());
        std::vector<std::string> golden;
        for (std::string line; std::getline(file, line);)
        {
            if (!line.empty() && line[0] != '#')
            {
                golden.push_back(line);
            }
        }
        for (const std::string& path : archives)
        {
            const auto assets = OpenAssetSource(path);
            const std::vector<std::string> sites = LockSites(*assets);
            std::size_t differ = 0;
            for (std::size_t i = 0; i < std::max(sites.size(), golden.size()); ++i)
            {
                const std::string ours = i < sites.size() ? sites[i] : "(none)";
                const std::string theirs = i < golden.size() ? golden[i] : "(none)";
                if (ours != theirs && differ++ < 20)
                {
                    std::printf("  %s: engine %s, golden %s\n", path.c_str(), ours.c_str(), theirs.c_str());
                }
            }
            CHECK_EQ(differ, 0u);
            CHECK_EQ(sites.size(), golden.size());
            std::printf("%s: %zu lock sites\n", path.c_str(), sites.size());
        }
    }
}

int main(int argc, char** argv)
{
    std::string golden;
    std::vector<std::string> archives;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--golden" && i + 1 < argc)
        {
            golden = argv[++i];
        }
        else if (arg == "--sites" && i + 1 < argc)
        {
            // The engine's sites of an archive, as the golden file lists them (to regenerate it)
            for (const std::string& line : LockSites(*OpenAssetSource(argv[++i])))
            {
                std::printf("%s\n", line.c_str());
            }
            return 0;
        }
        else if (!arg.empty() && arg[0] == '-')
        {
            std::printf("usage: lock_guard_test [--golden FILE ARCHIVE.zip...] [--sites ARCHIVE.zip]\n");
            return 2;
        }
        else
        {
            archives.push_back(arg);
        }
    }
    CheckOwnerStops();
    CheckWaitsForHold();
    CheckDeadLoop();
    CheckOrphan();
    CheckOtherOwners();
    CheckRoom751();
    CheckWalk();
    if (!golden.empty())
    {
        CheckGolden(golden, archives);
    }
    std::printf("lock_guard_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
