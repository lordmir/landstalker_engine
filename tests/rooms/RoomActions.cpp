// room_actions_test: the room actions' evaluator (src/rooms/RoomActions.h) over a room's spawn records
// (src/rooms/SpawnWorld.h), on hand-made records and entries read as the engine reads an archive's
// rooms/room_actions.yaml (RoomActionFiles):
// - each action as the game's code writes the record: hide (HideSprite), un-hide (bclr #SF_HIDDEN
//   alone), park (move.b #$7F,X: Y kept), end_list ($FFFF over X:Y), a HideSprite or a move that
//   brings a list ended there back, a move that keeps the sub-cell and the Init* snapshot, Z, a
//   facing (SetSpriteFacing: its size kept, its pose refreshed, an ambush sprite's CombatFlags), the
//   behaviour word (clr.w BehavParam: BehavParam and BehavCmd), a retype (SpriteType, Dialogue's low
//   byte; the graphic, palette select 3, Height, RotationAndSize raw, RF_LAYOUT_DIRTY; no pose
//   refresh; the script, InteractFlags, CombatFlags and Init* as spawned), the playback word, and the
//   flag writes;
// - the tests: flags, the arrival's cell and facing, any and not, flag_number and pad;
// - the chain's flow: a key that doesn't hold passes, one that does ends the chain whether its tests
//   held or not unless continue, original_room against g_OriginalRoom; the tree-warp clearing's exits
//   (another track, a big-tree room, the flag clear, the end of the list met, all its slots walked:
//   the chain goes on, logged) and whom it hides (hostile, not invincible);
// - a slot past the room's logged and not written; a lua: entry with nothing to run it logged, its
//   key and continue kept, and run in its place by the caller's LuaEntry (its flag changes
//   reported); the Lua API's spawn-time writes (World::WriteSpawn, Retype) of the records;
// - an end_list at the room's count changes nothing, quietly; a run that stops (an action the reader
//   refuses) keeps what it did in its report;
// - the writes journaled (Mark, RollBack); the entries and flags a room reads (EntriesFor, FlagsRead:
//   up to a met key, the tree-warp clearing's flag but in a big-tree room); the list's index by room,
//   and a list not indexed refused;
// - given liblandstalker's golden file (the stock chain) as its argument, every stock entry runs over
//   records of 15 entities in its room, with its flags all set and all clear.
// Exits 1 if a check fails.
#include "../collision/Check.h"

#include "EntityTypes.h"
#include "RoomActionFiles.h"
#include "rooms/RoomActions.h"
#include "state/GameState.h"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    constexpr int ROOMS = 1000;
    constexpr int FLAGS = 0x200;
    constexpr uint8_t MIMIC = 0x30; // an ambush sprite (its spawn pose doesn't flip with facing)

    std::vector<std::string> RoomNames()
    {
        std::vector<std::string> names;
        for (int i = 0; i < ROOMS; ++i)
        {
            char buffer[16];
            std::snprintf(buffer, sizeof(buffer), "Room%03d", i);
            names.push_back(buffer);
        }
        return names;
    }

    RoomAct::RoomActionList Read(const std::string& body)
    {
        return RoomActionFiles::Read("room_actions:\n" + body, RoomNames(), FLAGS, "test");
    }

    std::shared_ptr<GameState> MakeState()
    {
        GameStateRules rules{FLAGS, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100};
        return std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 9; });
    }

    SpawnRecord MakeRecord(int x, int y)
    {
        SpawnRecord r;
        r.x = x;
        r.y = y;
        r.sub_x = 8;
        r.sub_y = 4;
        r.z = 0x20;
        r.facing = SpriteBody::FACING_MASK & 0x40; // SE
        r.size = 0x10;
        r.height = 0x20;
        r.graphic = 0x11;
        r.type = 0x129; // a type past 255: a retype writes its low byte alone
        r.palette = 1;
        r.interact = SpriteBody::IF_HOSTILE;
        r.combat = SpriteBody::CF_INVINCIBLE;
        r.script.param = 0x12;
        r.script.cmd = 0x34;
        r.init.cell_x = x;
        r.init.cell_y = y;
        r.init.graphic = 0x11;
        return r;
    }

    // A room's records, the player and the state, and the chain run over them
    struct Room
    {
        std::vector<SpawnRecord> records;
        SpriteBody player;
        std::shared_ptr<GameState> state = MakeState();
        uint16_t playback = 0;
        EntitySpawnRules rules;
        RoomAct::Inputs inputs;

        explicit Room(int count, uint16_t index = 100)
        {
            for (int k = 0; k < count; ++k)
            {
                records.push_back(MakeRecord(0x10 + k, 0x20 + k));
            }
            player.cell_x = 0x20;
            player.cell_y = 0x22;
            player.facing = 0x00; // NE
            inputs.room = index;
            inputs.original_room = index;
            rules.spawn_poses[MIMIC] = EntitySpawnRules::SpawnPose{6, 0, false};
        }
        RoomAct::SpawnWorld World()
        {
            return RoomAct::SpawnWorld(RoomAct::SpawnWorld::Parts{records, player, state.get(), &playback, &rules, inputs.room, "Room"});
        }
        RoomAct::Report Run(const RoomAct::RoomActionList& list)
        {
            RoomAct::SpawnWorld world = World();
            return RoomAct::Run(list, world, inputs);
        }
    };

    void TestWrites()
    {
        const auto list = Read(
            "  - room: Room100\n"
            "    do:\n"
            "      - hide: [0]\n"
            "      - set: {entity: {slot: 1, hidden: false}}\n"
            "      - set: {entities: {slots: [2, 3], parked: x}}\n"
            "      - set: {entity: {slot: 4, cell: [0x31, 0x32], z: 0x10, facing: NW, behaviour_word: 0}}\n"
            "      - end_list: 5\n"
            "      - retype: {slots: [6], type: 0x0F, graphic: 0x4F, palette: 3, height: 0x0B, rotation_and_size: 0xC8}\n"
            "      - set_flag: 0x0B3\n"
            "      - clear_flag: 0x14B\n"
            "      - set: {playback: {word: 0}}\n");
        Room room(8);
        room.records[1].state_flags = SpriteBody::SF_HIDDEN | 0x10;
        room.records[3].parked = SpriteBody::Parked::XY;
        room.state->flags.Set(0x14B);
        room.state->flags.Set(0x0B3); // already set: no change to report
        room.playback = 0x00FE;
        const std::vector<SpawnRecord> before = room.records;
        const RoomAct::Report report = room.Run(list);
        CHECK_EQ(report.run.size(), 1u);
        // hide: SF_HIDDEN, X and Y $7F
        CHECK(room.records[0].state_flags & SpriteBody::SF_HIDDEN);
        CHECK(room.records[0].parked == SpriteBody::Parked::XY);
        CHECK(room.records[0].hidden_by_flags);
        // un-hide: SF_HIDDEN alone cleared, the rest kept
        CHECK_EQ(room.records[1].state_flags, 0x10);
        CHECK(room.records[1].parked == SpriteBody::Parked::NO);
        // park: X $7F, Y kept, no SF_HIDDEN; one parked by X and Y stays so
        CHECK(room.records[2].parked == SpriteBody::Parked::X);
        CHECK_EQ(room.records[2].y, before[2].y);
        CHECK(!(room.records[2].state_flags & SpriteBody::SF_HIDDEN));
        CHECK(room.records[3].parked == SpriteBody::Parked::XY);
        // move, z, facing, word: in the field order; sub-cell and Init* kept; posed; size kept
        const SpawnRecord& moved = room.records[4];
        CHECK_EQ(moved.x, 0x31);
        CHECK_EQ(moved.y, 0x32);
        CHECK_EQ(moved.sub_x, before[4].sub_x);
        CHECK_EQ(moved.sub_y, before[4].sub_y);
        CHECK_EQ(moved.init.cell_x, before[4].init.cell_x);
        CHECK_EQ(moved.init.cell_y, before[4].init.cell_y);
        CHECK_EQ(moved.z, 0x10);
        CHECK_EQ(moved.facing, 0xC0);
        CHECK_EQ(moved.size, before[4].size);
        CHECK(moved.pose_refresh);
        CHECK_EQ(moved.script.param, 0);
        CHECK_EQ(moved.script.cmd, 0);
        CHECK_EQ(moved.script.Word(), 0);
        CHECK_EQ(moved.combat, before[4].combat);
        // end_list: X:Y $FFFF, the list ends there
        CHECK(room.records[5].ends_list);
        CHECK_EQ(EndOfList(room.records), 5u);
        // retype: SpriteType (the low byte), graphic, palette 3, height, RotationAndSize raw, layout
        // dirty, no refresh; the script, InteractFlags, CombatFlags and Init* as spawned
        const SpawnRecord& chicken = room.records[6];
        CHECK_EQ(chicken.type, 0x10F);
        CHECK_EQ(chicken.graphic, 0x4F);
        CHECK_EQ(chicken.palette, 3);
        CHECK_EQ(chicken.height, 0x0B);
        CHECK_EQ(chicken.facing, 0xC0);
        CHECK_EQ(chicken.size, 8);
        CHECK(chicken.layout_dirty);
        CHECK(!chicken.pose_refresh);
        CHECK_EQ(chicken.script.Word(), before[6].script.Word());
        CHECK_EQ(chicken.interact, before[6].interact);
        CHECK_EQ(chicken.combat, before[6].combat);
        CHECK_EQ(chicken.init.graphic, before[6].init.graphic);
        CHECK_EQ(chicken.init.cell_x, before[6].init.cell_x);
        // Untouched
        CHECK_EQ(room.records[7].x, before[7].x);
        CHECK(!room.records[7].pose_refresh);
        // Flags and playback; only the flag that changed is reported
        CHECK(room.state->flags.IsSet(0x0B3));
        CHECK(!room.state->flags.IsSet(0x14B));
        CHECK_EQ(report.flag_changes.size(), 1u);
        CHECK(report.flag_changes.size() == 1 && report.flag_changes[0].flag == 0x14B && !report.flag_changes[0].set);
        CHECK_EQ(room.playback, 0);
        CHECK(report.notes.empty());
    }

    // The fields of a set are written in the table's order (cell, z, facing, hidden, parked,
    // behaviour_word...) whatever the entry's: the reader sorts them, and the evaluator too, for an
    // entry made some other way (the Lua step's)
    void TestFieldOrder()
    {
        auto list = Read("  - room: Room100\n    do:\n      - set: {entity: {slot: 0, cell: [0x05, 0x06], parked: x}}\n");
        std::vector<std::pair<Cond::Field, Cond::Operand>>& fields = list.entries.at(0).body.at(0).fields;
        CHECK_EQ(fields.size(), 2u);
        CHECK(fields.at(0).first == Cond::Field::CELL);
        std::reverse(fields.begin(), fields.end());
        Room room(2);
        room.Run(list);
        // Moved, then parked by X: Y the move's
        CHECK(room.records[0].parked == SpriteBody::Parked::X);
        CHECK_EQ(room.records[0].y, 0x06);
    }

    void TestEndAndBringBack()
    {
        // end_list, then a park, a HideSprite or a move over that record brings the list back
        const auto end = Read("  - room: Room100\n    do:\n      - end_list: 1\n");
        {
            Room room(4);
            room.Run(end);
            CHECK_EQ(EndOfList(room.records), 1u);
            // The flag tables' HideSprite (HideRecord) writes $7F over X and Y
            HideRecord(room.records[1]);
            CHECK_EQ(EndOfList(room.records), 4u);
        }
        const auto end_then = [](const char* then)
        {
            return Read(std::string("  - room: Room100\n    do:\n      - end_list: 1\n") + then);
        };
        {
            Room room(4);
            room.Run(end_then("      - set: {entity: {slot: 1, parked: x}}\n"));
            CHECK_EQ(EndOfList(room.records), 4u);
            CHECK(room.records[1].parked == SpriteBody::Parked::X);
            // Y as the end marker left it ($FF)
            CHECK_EQ(room.records[1].y, 0xFF);
            RoomAct::SpawnWorld world = room.World();
            CHECK_EQ(world.Read(1, world::Field::X), 0x7F);
            CHECK_EQ(world.Read(1, world::Field::Y), 0xFF);
        }
        {
            Room room(4);
            room.Run(end_then("      - set: {entity: {slot: 1, cell: [0x12, 0x13]}}\n"));
            CHECK_EQ(EndOfList(room.records), 4u);
            CHECK_EQ(room.records[1].x, 0x12);
            CHECK(room.records[1].parked == SpriteBody::Parked::NO);
        }
        {
            Room room(4);
            room.Run(end_then("      - hide: [1]\n"));
            CHECK_EQ(EndOfList(room.records), 4u);
        }
        // A move brings back a record parked by HideSprite
        {
            Room room(4);
            room.Run(Read("  - room: Room100\n    do:\n      - hide: [2]\n      - set: {entity: {slot: 2, cell: [0x05, 0x06]}}\n"));
            CHECK(room.records[2].parked == SpriteBody::Parked::NO);
            CHECK(room.records[2].state_flags & SpriteBody::SF_HIDDEN); // HideSprite's SF_HIDDEN stays
        }
    }

    void TestFacingOfAnAmbush()
    {
        const auto list = Read("  - room: Room100\n    do:\n      - set: {entity: {slot: 0, facing: SW}}\n");
        Room room(2);
        room.records[0].graphic = MIMIC;
        room.records[0].combat = SpriteBody::CF_INVINCIBLE | SpriteBody::CF_WALK_BACKWARDS;
        room.records[0].size = 0x0C;
        room.Run(list);
        // _initAmbush's move.b #$10,AIState; move.b #$40,CombatFlags: CF_ALT_ANIM_BANK alone
        CHECK_EQ(room.records[0].combat, SpriteBody::CF_ALT_ANIM_BANK);
        CHECK_EQ(room.records[0].ai_state, SpriteBody::AI_STATE_AMBUSH);
        CHECK_EQ(room.records[0].facing, 0x80);
        CHECK_EQ(room.records[0].size, 0x0C);
        CHECK(room.records[0].pose_refresh);
    }

    void TestTests()
    {
        // The arrival cell (a range, a bound), facing, flags, any, not
        const auto list = Read(
            "  - room: Room100\n"
            "    if:\n"
            "      - player: {x: {max: 0x24}, facing: NE}\n"
            "      - any: [{flags: {clear: [0x105]}}, {flags: {set: [0x139]}}]\n"
            "      - not: {player: {y: [0x22, 0x27]}}\n"
            "    then: [{hide: [0]}]\n"
            "    else: [{hide: [1]}]\n");
        const auto hidden = [&](auto setup)
        {
            Room room(2);
            room.player.cell_y = 0x28;
            setup(room);
            room.Run(list);
            return (room.records[0].parked == SpriteBody::Parked::XY ? 1 : 0) | (room.records[1].parked == SpriteBody::Parked::XY ? 2 : 0);
        };
        CHECK_EQ(hidden([](Room&) {}), 1);
        CHECK_EQ(hidden([](Room& r) { r.player.cell_x = 0x25; }), 2);
        CHECK_EQ(hidden([](Room& r) { r.player.cell_x = 0x24; }), 1);
        CHECK_EQ(hidden([](Room& r) { r.player.facing = 0x40; }), 2);
        CHECK_EQ(hidden([](Room& r) { r.state->flags.Set(0x105); }), 2);
        CHECK_EQ(hidden([](Room& r) { r.state->flags.Set(0x105); r.state->flags.Set(0x139); }), 1);
        CHECK_EQ(hidden([](Room& r) { r.player.cell_y = 0x22; }), 2);
        CHECK_EQ(hidden([](Room& r) { r.player.cell_y = 0x27; }), 2);
        CHECK_EQ(hidden([](Room& r) { r.player.cell_y = 0x21; }), 1);

        // flag_number: flags 0x09D-0x09F, 0x09D the least significant, at least 3; pad 2's state
        const auto number = Read(
            "  - room: Room100\n"
            "    if: {flag_number: {low: 0x09D, bits: 3, value: {min: 3}}}\n"
            "    then: [{set: {entity: {slot: 1, z: 0}}}]\n");
        for (int value = 0; value < 8; ++value)
        {
            Room room(2);
            for (int bit = 0; bit < 3; ++bit)
            {
                room.state->flags.Set(static_cast<uint16_t>(0x09D + bit), (value >> bit) & 1);
            }
            room.Run(number);
            CHECK_EQ(room.records[1].z == 0, value >= 3);
        }
        const auto pad = Read(
            "  - room: Room100\n"
            "    if: {not: {pad: {port: 2, state: 0xE0}}}\n"
            "    then: [{retype: {slots: [0], type: 0x0F, graphic: 0x4F, palette: 3, height: 0x0B, rotation_and_size: 0xC8}}]\n");
        for (const uint8_t state : {0x00, 0xE0, 0xE1})
        {
            Room room(2);
            room.inputs.ports.state[1] = state;
            room.Run(pad);
            CHECK_EQ(room.records[0].graphic == 0x4F, state != 0xE0);
        }
        {
            // Port 1 isn't port 2
            Room room(2);
            room.inputs.ports.state[0] = 0xE0;
            room.Run(pad);
            CHECK_EQ(room.records[0].graphic, 0x4F);
        }
        // The playback word's test
        const auto playback = Read(
            "  - room: Room100\n"
            "    if: {playback: {word: 0x00FE}}\n"
            "    then:\n"
            "      - set: {playback: {word: 0}}\n");
        for (const uint16_t word : {0x0000, 0x00FE, 0x01FE, 0xFE00})
        {
            Room room(1);
            room.playback = word;
            room.Run(playback);
            CHECK_EQ(room.playback, word == 0x00FE ? 0 : word);
        }
    }

    void TestFlow()
    {
        const auto list = Read(
            "  - original_room: Room630\n"
            "    continue: true\n"
            "    do:\n"
            "      - clear_flag: 0x14B\n"
            "  - room: Room100\n"
            "    if: {flags: {set: [0x010]}}\n"
            "    then: [{hide: [0]}]\n"
            "  - room: Room100\n"
            "    do: [{hide: [1]}]\n"
            "  - room: Room101\n"
            "    do: [{hide: [2]}]\n"
            "  - room: Room631\n"
            "    do: [{hide: [3]}]\n");
        {
            // Room 100: the first of its entries ends the chain, its test false or not
            Room room(4);
            const RoomAct::Report report = room.Run(list);
            CHECK(report.run == std::vector<std::size_t>{1});
            CHECK(room.records[0].parked == SpriteBody::Parked::NO);
            CHECK(room.records[1].parked == SpriteBody::Parked::NO);
        }
        {
            Room room(4, 101);
            const RoomAct::Report report = room.Run(list);
            CHECK(report.run == std::vector<std::size_t>{3});
            CHECK(room.records[2].parked == SpriteBody::Parked::XY);
        }
        {
            // The original room asked for: 630's entry runs and goes on to the room's
            Room room(4, 631);
            room.inputs.original_room = 630;
            room.state->flags.Set(0x14B);
            const RoomAct::Report report = room.Run(list);
            CHECK(report.run == (std::vector<std::size_t>{0, 4}));
            CHECK(!room.state->flags.IsSet(0x14B));
            CHECK(room.records[3].parked == SpriteBody::Parked::XY);
        }
        {
            // A warp straight into 631 (g_OriginalRoom 631): 630's entry doesn't run
            Room room(4, 631);
            room.state->flags.Set(0x14B);
            room.Run(list);
            CHECK(room.state->flags.IsSet(0x14B));
        }
        {
            // A room no entry is keyed on
            Room room(4, 7);
            const RoomAct::Report report = room.Run(list);
            CHECK(report.run.empty());
        }
    }

    void TestTreeWarp()
    {
        const auto list = Read(
            "  - tree_warp_clearing: {music: 0x1D, flag: 0x127, scan: 4}\n"
            "  - room: Room100\n"
            "    do: [{set: {entity: {slot: 0, hidden: false}}}]\n");
        const auto setup = [](Room& room)
        {
            room.inputs.music = 0x1D;
            room.state->flags.Set(0x127);
            for (SpawnRecord& r : room.records)
            {
                r.combat = 0;
                r.state_flags = SpriteBody::SF_HIDDEN;
            }
            room.records[1].interact = 0;                      // not hostile: kept
            room.records[2].combat = SpriteBody::CF_INVINCIBLE; // invincible: kept
        };
        const auto hidden = [](const Room& room, std::size_t k) { return room.records[k].parked == SpriteBody::Parked::XY; };
        {
            // Hostile, not invincible: hidden; the end of the list met (slot 3 ends it): the chain ends
            Room room(5);
            setup(room);
            room.records[3].ends_list = true;
            const RoomAct::Report report = room.Run(list);
            CHECK(hidden(room, 0));
            CHECK(!hidden(room, 1));
            CHECK(!hidden(room, 2));
            CHECK(!hidden(room, 4));
            CHECK(!report.full_tree_walk);
            CHECK(report.run == std::vector<std::size_t>{0});
            CHECK(room.records[0].state_flags & SpriteBody::SF_HIDDEN); // room 100's un-hide didn't run
        }
        {
            // Fewer records than the scan: the marker after them ends it
            Room room(3);
            setup(room);
            const RoomAct::Report report = room.Run(list);
            CHECK(hidden(room, 0));
            CHECK(!report.full_tree_walk);
            CHECK(report.run == std::vector<std::size_t>{0});
        }
        {
            // All its slots walked: the chain goes on (logged), the later entry runs; past the scan
            // nothing is hidden
            Room room(6);
            setup(room);
            const RoomAct::Report report = room.Run(list);
            CHECK(report.full_tree_walk);
            CHECK(report.run == (std::vector<std::size_t>{0, 1}));
            CHECK_EQ(report.notes.size(), 1u);
            CHECK(!(room.records[0].state_flags & SpriteBody::SF_HIDDEN));
            CHECK(hidden(room, 3));
            CHECK(!hidden(room, 4));
            CHECK(!hidden(room, 5));
        }
        {
            // A parked record (X $7F) doesn't end the walk
            Room room(5);
            setup(room);
            room.records[1].parked = SpriteBody::Parked::X;
            room.Run(list);
            CHECK(hidden(room, 3));
        }
        {
            // Another track: passed over
            Room room(5);
            setup(room);
            room.inputs.music = 0x1C;
            const RoomAct::Report report = room.Run(list);
            CHECK(!hidden(room, 0));
            CHECK(report.run == std::vector<std::size_t>{1});
        }
        {
            // A big-tree room: the chain ends, nothing hidden
            Room room(5);
            setup(room);
            room.inputs.has_warp_tree = true;
            const RoomAct::Report report = room.Run(list);
            CHECK(!hidden(room, 0));
            CHECK(report.run == std::vector<std::size_t>{0});
        }
        {
            // The flag clear: likewise
            Room room(5);
            setup(room);
            room.state->flags.Clear(0x127);
            const RoomAct::Report report = room.Run(list);
            CHECK(!hidden(room, 0));
            CHECK(report.run == std::vector<std::size_t>{0});
        }
    }

    void TestPastTheRoomAndLua()
    {
        const auto list = Read(
            "  - room: Room100\n"
            "    do:\n"
            "      - hide: [2]\n"
            "      - set: {entity: {slot: 3, z: 0x10}}\n"
            "      - end_list: 4\n"
            "      - hide: [0]\n");
        Room room(2);
        const std::vector<SpawnRecord> before = room.records;
        const RoomAct::Report report = room.Run(list);
        CHECK_EQ(report.notes.size(), 3u);
        CHECK_EQ(room.records.size(), 2u);
        CHECK(room.records[0].parked == SpriteBody::Parked::XY);
        CHECK_EQ(room.records[1].z, before[1].z);
        {
            // An end_list at the room's count writes $FFFF over the end marker: nothing changes, and
            // nothing is logged
            Room at_count(2);
            const RoomAct::Report quiet = at_count.Run(Read("  - room: Room100\n    do: [{end_list: 2}]\n"));
            CHECK(quiet.notes.empty());
            CHECK(!at_count.records[0].ends_list && !at_count.records[1].ends_list);
            CHECK(quiet.run == std::vector<std::size_t>{0});
        }
        {
            // What a run did before it stopped (an action the reader refuses) is kept in its report
            RoomAct::RoomActionList stops = Read("  - room: Room100\n    do: [{set_flag: 0x0B3}, {hide: [5]}]\n");
            Cond::Action sound;
            sound.kind = Cond::Action::Kind::SOUND;
            stops.entries[0].body.push_back(sound);
            Room stopped(2);
            RoomAct::SpawnWorld world = stopped.World();
            RoomAct::Report partial;
            bool threw = false;
            try
            {
                RoomAct::Run(stops, world, stopped.inputs, partial);
            }
            catch (const std::logic_error&)
            {
                threw = true;
            }
            CHECK(threw);
            CHECK(stopped.state->flags.IsSet(0x0B3));
            CHECK(partial.run == std::vector<std::size_t>{0});
            CHECK_EQ(partial.flag_changes.size(), 1u);
            CHECK_EQ(partial.notes.size(), 1u);
        }

        const auto lua = Read(
            "  - room: Room100\n"
            "    continue: true\n"
            "    lua: |\n"
            "      entity(0):hide()\n"
            "  - room: Room100\n"
            "    do: [{hide: [1]}]\n");
        Room second(2);
        const RoomAct::Report lua_report = second.Run(lua);
        CHECK(lua_report.run == (std::vector<std::size_t>{0, 1}));
        CHECK_EQ(lua_report.notes.size(), 1u);
        CHECK(second.records[0].parked == SpriteBody::Parked::NO);
        CHECK(second.records[1].parked == SpriteBody::Parked::XY);
    }

    void TestRollBackAndReads()
    {
        Room room(3);
        room.state->flags.Set(0x20);
        room.playback = 0x00FE;
        const std::vector<SpawnRecord> before = room.records;
        RoomAct::SpawnWorld world = room.World();
        const std::size_t mark = world.Mark();
        world.Hide(0);
        world.MoveTo(1, 3, 4);
        world.EndList(2);
        world.SetFlag(0x20, false);
        world.SetFlag(0x21, true);
        world.SetPlayback(0);
        world.RollBack(mark);
        CHECK_EQ(room.records[0].parked == SpriteBody::Parked::NO, true);
        CHECK_EQ(room.records[1].x, before[1].x);
        CHECK(!room.records[2].ends_list);
        CHECK(room.state->flags.IsSet(0x20));
        CHECK(!room.state->flags.IsSet(0x21));
        CHECK_EQ(room.playback, 0x00FE);
        // An entity's record as the game has it here; the player as they arrived
        CHECK_EQ(world.Read(0, world::Field::X), before[0].x);
        CHECK_EQ(world.Read(0, world::Field::STANDING_ON), world::NOBODY);
        CHECK_EQ(world.Read(0, world::Field::HOSTILE), 1);
        CHECK_EQ(world.Read(world::PLAYER, world::Field::X), 0x20);
        world.Hide(0);
        CHECK_EQ(world.Read(0, world::Field::X), 0x7F);
        CHECK_EQ(world.Read(0, world::Field::Y), 0x7F);
        CHECK_EQ(world.Read(0, world::Field::PARKED), world::PARKED_XY);
        bool refused = false;
        try
        {
            world.Read(1, world::Field::FLOOR);
        }
        catch (const std::invalid_argument&)
        {
            refused = true;
        }
        CHECK(refused);
        // No state: every flag clear, none written
        RoomAct::SpawnWorld stateless(RoomAct::SpawnWorld::Parts{room.records, room.player, nullptr, nullptr, nullptr, 100, "Room"});
        CHECK(!stateless.Flag(0x20));
        stateless.SetFlag(0x20, true);
        CHECK(!stateless.Flag(0x20));
        CHECK(!(stateless.Available() & world::PLAYBACK));
    }

    // A lua: entry runs in its place (RoomAct::LuaEntry: the engine's Lua call over the same world):
    // after the entries before it, before those after it, its key and continue the chain's; the
    // flags it changes are reported as an action's
    void TestLuaInPlace()
    {
        const auto list = Read(
            "  - room: Room100\n"
            "    continue: true\n"
            "    do: [{hide: [0]}, {set_flag: 0x30}]\n"
            "  - room: Room100\n"
            "    continue: true\n"
            "    lua: |\n"
            "      clear_flag(0x30) set_flag(0x31)\n"
            "  - room: Room100\n"
            "    do: [{hide: [1]}]\n"
            "  - room: Room100\n"
            "    lua: |\n"
            "      never()\n");
        Room room(3);
        room.state->flags.Set(0x32);
        RoomAct::SpawnWorld world = room.World();
        std::vector<std::string> seen;
        RoomAct::Report report;
        RoomAct::Run(list, world, room.inputs, report, [&](std::size_t entry) {
            // What the entries before it wrote is there, not what those after it write
            seen.push_back(std::to_string(entry) + (room.records[0].parked == SpriteBody::Parked::XY ? " 0 hidden" : " 0 shown") +
                           (room.records[1].parked == SpriteBody::Parked::XY ? " 1 hidden" : " 1 shown"));
            world.SetFlag(0x30, false);
            world.SetFlag(0x31, true);
            world.SetFlag(0x32, true); // as it was: not a change
        });
        CHECK(seen == std::vector<std::string>{"1 0 hidden 1 shown"});
        CHECK(report.run == (std::vector<std::size_t>{0, 1, 2}));
        CHECK(room.records[1].parked == SpriteBody::Parked::XY);
        CHECK(report.notes.empty());
        CHECK_EQ(report.flag_changes.size(), 3u);
        if (report.flag_changes.size() == 3)
        {
            CHECK(report.flag_changes[0].flag == 0x30 && report.flag_changes[0].set && report.flag_changes[0].entry == 0);
            CHECK(report.flag_changes[1].flag == 0x30 && !report.flag_changes[1].set && report.flag_changes[1].entry == 1);
            CHECK(report.flag_changes[2].flag == 0x31 && report.flag_changes[2].set && report.flag_changes[2].entry == 1);
        }
    }

    // The Lua API's spawn-time writes (World::WriteSpawn, Retype), each one of the room actions'
    // writes: an X or Y byte keeps the other as the record has it; X $7F parks by X; an X with bit
    // 7 ends the list there (Y kept); a Y on a record parked by X or ending the list keeps its X
    void TestLuaSpawnWrites()
    {
        using F = world::SpawnField;
        Room room(5);
        const std::vector<SpawnRecord> before = room.records;
        RoomAct::SpawnWorld world = room.World();
        CHECK(world.Spawning());
        world.WriteSpawn(0, F::X, 0x05);
        CHECK(room.records[0].x == 0x05 && room.records[0].y == before[0].y && room.records[0].sub_x == before[0].sub_x);
        world.WriteSpawn(0, F::Y, 0x06);
        CHECK(room.records[0].x == 0x05 && room.records[0].y == 0x06 && room.records[0].init.cell_x == before[0].init.cell_x);
        world.WriteSpawn(1, F::X, 0x7F);
        CHECK(room.records[1].parked == SpriteBody::Parked::X && room.records[1].y == before[1].y);
        CHECK_EQ(world.Read(1, world::Field::X), 0x7F);
        world.WriteSpawn(1, F::Y, 0x09);
        CHECK(room.records[1].parked == SpriteBody::Parked::X && room.records[1].y == 0x09);
        world.WriteSpawn(2, F::X, 0xFF);
        CHECK(room.records[2].ends_list && room.records[2].y == before[2].y);
        CHECK_EQ(EndOfList(room.records), 2u);
        world.WriteSpawn(2, F::Y, 0x01);
        CHECK(room.records[2].ends_list && room.records[2].y == 0x01);
        world.WriteSpawn(2, F::X, 0x0A);
        CHECK(!room.records[2].ends_list && room.records[2].x == 0x0A && room.records[2].y == 0x01);
        HideRecord(room.records[3]);
        world.WriteSpawn(3, F::Y, 0x0B);
        CHECK(room.records[3].parked == SpriteBody::Parked::X && room.records[3].y == 0x0B);
        world.WriteSpawn(4, F::Z, 0x1234);
        world.WriteSpawn(4, F::HIDDEN, 1);
        world.WriteSpawn(4, F::BEHAVIOUR_WORD, 0);
        CHECK(room.records[4].z == 0x1234 && (room.records[4].state_flags & SpriteBody::SF_HIDDEN));
        CHECK(room.records[4].script.param == 0 && room.records[4].script.cmd == 0);
        world.Retype(4, world::SpawnRetype{0x07, 0x22, 2, 0x0C, 0x48});
        CHECK(room.records[4].type == 0x107 && room.records[4].graphic == 0x22 && room.records[4].palette == 2);
        CHECK(room.records[4].layout_dirty && room.records[4].facing == SpriteBody::FACING_SE && room.records[4].size == 0x08);
        world.WriteSpawn(4, F::END_LIST, 0);
        CHECK(room.records[4].ends_list);
        // X:Y $7F7F written by bytes (a Y of $7F under an X of $7F, or an X of $7F over a Y of $7F)
        // reads as parked by X and by Y (FindSpritesUnderneath tests the Y byte), but keeps its other
        // fields, unlike HideSprite's: a record parked by X, its Y $7F
        world.WriteSpawn(1, F::Y, 0x7F);
        CHECK(room.records[1].parked == SpriteBody::Parked::X && room.records[1].y == 0x7F);
        CHECK_EQ(world.Read(1, world::Field::PARKED), world::PARKED_XY);
        world.WriteSpawn(1, F::Y, 0x08);
        CHECK(room.records[1].parked == SpriteBody::Parked::X && world.Read(1, world::Field::PARKED) == world::PARKED_X);
        world.WriteSpawn(0, F::Y, 0x7F);
        CHECK(room.records[0].parked == SpriteBody::Parked::NO && room.records[0].y == 0x7F);
        CHECK_EQ(world.Read(0, world::Field::PARKED), world::PARKED_NO);
        world.WriteSpawn(0, F::X, 0x7F);
        CHECK(room.records[0].parked == SpriteBody::Parked::X && world.Read(0, world::Field::Y) == 0x7F);
        CHECK_EQ(world.Read(0, world::Field::PARKED), world::PARKED_XY);
        bool refused = false;
        try
        {
            world.WriteSpawn(world::PLAYER, F::X, 1);
        }
        catch (const std::invalid_argument&)
        {
            refused = true;
        }
        CHECK(refused);
    }

    void TestEntriesAndFlags()
    {
        const auto list = Read(
            "  - original_room: Room630\n"
            "    continue: true\n"
            "    do:\n"
            "      - clear_flag: 0x14B\n"
            "  - room: Room647\n"
            "    if: {flags: {set: [0x0A8, 0x0A9]}}\n"
            "    then:\n"
            "      - set_flag: 0x0B3\n"
            "      - if: {flags: {clear: [0x0A6]}}\n"
            "        then: [{hide: [2, 3]}]\n"
            "        else: [{end_list: 1}]\n"
            "    else: [{end_list: 1}]\n"
            "  - tree_warp_clearing: {music: 0x1D, flag: 0x127, scan: 15}\n"
            "  - room: Room694\n"
            "    if: {flag_number: {low: 0x09D, bits: 3, value: {min: 3}}}\n"
            "    then: [{set: {entity: {slot: 1, z: 0}}}]\n");
        // Room 647's met key ends the chain: the tree-warp clearing isn't reached
        CHECK(RoomAct::EntriesFor(list, 647, 647) == (std::vector<std::size_t>{1}));
        CHECK(RoomAct::EntriesFor(list, 631, 630) == (std::vector<std::size_t>{0, 2}));
        CHECK(RoomAct::EntriesFor(list, 694, 630) == (std::vector<std::size_t>{0, 2, 3}));
        CHECK(RoomAct::FlagsRead(list, 647, 647, false) == (std::vector<uint16_t>{0x0A8, 0x0A9, 0x0B3, 0x0A6}));
        CHECK(RoomAct::FlagsRead(list, 694, 630, false) == (std::vector<uint16_t>{0x14B, 0x127, 0x09D, 0x09E, 0x09F}));
        CHECK(RoomAct::FlagsRead(list, 5, 5, false) == (std::vector<uint16_t>{0x127}));
        // A big-tree room ends the chain before the tree-warp clearing tests its flag
        CHECK(RoomAct::EntriesFor(list, 5, 5) == (std::vector<std::size_t>{2}));
        CHECK(RoomAct::FlagsRead(list, 5, 5, true).empty());
        CHECK(RoomAct::FlagsRead(list, 694, 694, true) == (std::vector<uint16_t>{0x09D, 0x09E, 0x09F}));
        // The index: each entry under its key, in the chain's order
        CHECK(list.index.entries == 4);
        CHECK(list.index.original_room.at(630) == (std::vector<std::size_t>{0}));
        CHECK(list.index.room.at(647) == (std::vector<std::size_t>{1}));
        CHECK(list.index.room.at(694) == (std::vector<std::size_t>{3}));
        CHECK(list.index.other == (std::vector<std::size_t>{2}));
        CHECK_EQ(list.index.room.size(), 2u);
        // A list whose index isn't its own isn't run
        RoomAct::RoomActionList unindexed = list;
        unindexed.entries.push_back(unindexed.entries.back());
        Room room(2, 694);
        bool refused = false;
        try
        {
            room.Run(unindexed);
        }
        catch (const std::logic_error&)
        {
            refused = true;
        }
        CHECK(refused);
    }

    // Every stock entry (liblandstalker's golden file) runs in its room over 15 records, with every
    // flag set, then clear, the player at a few cells, facing each way
    void TestStockChain(const std::string& path)
    {
        std::ifstream file(path);
        std::stringstream text;
        text << file.rdbuf();
        CHECK_MSG(file.good() || file.eof(), "can't read " + path);
        const RoomAct::RoomActionList list = RoomActionFiles::Read(text.str(), RoomNames(), FLAGS, path);
        CHECK_EQ(list.entries.size(), 36u);
        int runs = 0;
        for (std::size_t index = 0; index < list.entries.size(); ++index)
        {
            const RoomAct::Entry& entry = list.entries[index];
            const bool tree_warp = entry.key == RoomAct::Entry::Key::TREE_WARP_CLEARING;
            for (int flags = 0; flags < 2; ++flags)
            {
                for (int facing = 0; facing < 4; ++facing)
                {
                    for (const int cell : {0x0F, 0x22, 0x28})
                    {
                        Room room(15, tree_warp ? 808 : entry.room);
                        room.player.cell_x = cell;
                        room.player.cell_y = cell;
                        room.player.facing = static_cast<uint8_t>(facing << 6);
                        room.inputs.music = tree_warp ? 0x1D : 0;
                        if (flags)
                        {
                            for (uint16_t f = 0; f < FLAGS; ++f)
                            {
                                room.state->flags.Set(f);
                            }
                        }
                        try
                        {
                            const RoomAct::Report report = room.Run(list);
                            CHECK_MSG(std::find(report.run.begin(), report.run.end(), index) != report.run.end(),
                                      entry.where + " doesn't run in its room");
                            ++runs;
                        }
                        catch (const std::exception& e)
                        {
                            CHECK_MSG(false, entry.where + ": " + e.what());
                        }
                    }
                }
            }
        }
        std::printf("%d stock runs\n", runs);
    }
}

int main(int argc, char** argv)
{
    try
    {
        TestWrites();
        TestFieldOrder();
        TestEndAndBringBack();
        TestFacingOfAnAmbush();
        TestTests();
        TestFlow();
        TestTreeWarp();
        TestPastTheRoomAndLua();
        TestRollBackAndReads();
        TestLuaInPlace();
        TestLuaSpawnWrites();
        TestEntriesAndFlags();
        if (argc > 1)
        {
            TestStockChain(argv[1]);
        }
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
