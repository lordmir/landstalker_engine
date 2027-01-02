// room_load_passes_test: the room load's passes over the entities' records (SpawnRecord:
// RoomEntities::Spawn, ApplyFlagTables and Place, then the bodies and EntityBehaviours::Reset), as
// RoomSession runs them (InitSprites, loadroomsprites.asm:6-12), on hand-made rooms:
// - the end of the list: a record that ends it leaves it and every later one out of the room: no
//   entity, no body, no script, as InitSpritePositions and every later walk of the sprite table stop
//   at an X byte with bit 7 set. The game's own case, through RoomSession: an item the item rules
//   park at X $7F (move.b #$7F,X) whose sprite is wide and which stands half a cell along X is then
//   centred to X $80 (_centreWide's addq.b #1,(a1), after the park), which ends the list;
// - a HideSprite over that record (the flag tables' HideSpriteAtD0) writes $7F over its X and Y,
//   which brings the later ones back;
// - the cleared rooms' table (multiple_entity_hides, CheckFlagsToHideMultipleSprites): the room's
//   first entry, its flag set, ends the list at the entity it names, after the visibility table;
// - the locked doors' table (locked_doors, CheckLockedDoorSpriteFlags): the room's first entry, its
//   flag set (the Key opened the door), ends the list at the door, after the visibility table and
//   the cleared rooms' table; a later entry, the flag clear, or a door past the records does nothing;
// - after either pass's end, a release without FIX_SPRITE_HIDE (spawn_rules' flag_hides_clear_later_
//   slots false) keeps the later records behind the end: entities, bodies never placed (no box) and
//   scripts not run, the end's body list_end, which a spawn into the end slot reopens; one with it
//   drops them;
// - the sacred trees already cut (CheckSacredTreeFlags): the nth flag, set, HideSprites the nth entity
//   drawn with the tree's graphic, those hidden before or behind the list's end counted too; over the
//   slot that ended the list it reopens it, to the next slot if the later ones were cleared;
// - a record's BehavParam and BehavCmd written between the spawn and the behaviours' reset (as
//   DoCustomRoomActions' clr.w BehavParam does) is what its script runs with, and its body's word; a
//   record moved there (as MoveSprite does) has its body where it was moved, and its Init* where it
//   spawned (_saveInitState runs before CheckFlags);
// - the permanent switches (CheckPermanentSwitchFlags): a switch whose flag is set faces SW, its
//   AnimationIndex 4 (animation 1, its frame and flip kept), unhidden, its script's word cleared and
//   RF_LAYOUT_DIRTY set; and the tile slots InitRoomSpriteGfx gives the entities (tile_copy: a copy
//   draws from its copy_source's slot, a chain of them from the first's, one naming itself or a
//   later sprite its own), the frame each slot holds (the last of its sprites to load it, at the
//   load and at LoadSprites) and the pose each shows from it; a sprite LoadSprites doesn't list
//   loses its AC_FRAME_DIRTY unreloaded (_clrAnimBit), a hidden one listed for RF_LAYOUT_DIRTY
//   keeps it, a spawn's tiles are its own (the switch's Init* keep its script: _saveInitState);
// - the same reloads through RoomSession (ListSprites): in the sorted draw list's order, none
//   hidden, and a culled one listed for RF_LAYOUT_DIRTY reloading for its AC_FRAME_DIRTY alone.
// Needs no ROM or archive: the rules and rooms are fixtures of the test. Exits 1 if a check fails.
#include "../collision/Check.h"
#include "../collision/PlaybackFixture.h"

#include "RoomSession.h"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
    constexpr uint16_t CRATE_TYPE = 1;
    constexpr uint8_t CRATE_SPRITE = 1;
    constexpr uint8_t ITEM_SPRITE = 2;
    constexpr uint16_t FIRST_ITEM_TYPE = 0xC0;
    constexpr uint16_t LIFE_STOCK = 62;
    constexpr uint16_t LIFE_STOCK_MAX_HEALTH = 0x62FF;
    constexpr uint16_t ROOM = 100;
    constexpr uint16_t HIDE_FLAG = 0x20; // Clear: the visibility table hides the Life Stock
    constexpr uint16_t CLEARED_FLAG = 0x31; // Set: the room's entities are cleared (multiple_entity_hides)
    constexpr uint16_t DOOR_FLAG = 0x33;    // Set: the room's locked door is open (locked_doors)
    // The spawn rules' wide sprites (the game's: size $0C and over, moved on half a cell)
    constexpr int WIDE_MIN_SIZE = 0x0C;
    constexpr int WIDE_OFFSET = 8;
    // The scripts: Pause 0 (halts), and Pause 40 (counts down)
    constexpr uint16_t HALT = 0;
    constexpr uint16_t WAIT = 1;
    constexpr uint8_t WAIT_PARAM = 40;
    // The switches' room: a two-frame sprite (animation 0 frame 0 unpressed, animation 1 frame 1
    // pressed) and another sprite, and the switch's flag
    constexpr uint16_t OTHER_TYPE = 2;
    constexpr uint8_t OTHER_SPRITE = 3;
    constexpr uint16_t SWITCH_FLAG = 0x87;

    std::shared_ptr<GameState> MakeState(bool max_health)
    {
        GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, LIFE_STOCK, 0x100, 0x100};
        auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 9; });
        state->max_health = max_health ? LIFE_STOCK_MAX_HEALTH : 0x3FF;
        state->health = state->max_health;
        return state;
    }

    PhysicsRules MakePhysics()
    {
        PhysicsRules physics;
        physics.player_size = 8;
        physics.player_height = 31;
        physics.fall_steps = {1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
        physics.flat_top_sprite = 28;
        physics.non_hostile_test_blocks_permanent = true;
        physics.overlapping_player_moves = PhysicsRules::OverlappingMoves::TEST_NON_HOSTILE;
        return physics;
    }

    // Crates on a sprite of size 8, the Life Stock on a wide one (size wide_item_size)
    RoomEntities::Data MakeEntityData(int wide_item_size = 0x10)
    {
        auto types = std::make_shared<EntityTypes>();
        (*types)[CRATE_TYPE] = EntityType{"Crate", CRATE_SPRITE, {}, {}, 0, {}, {}};
        EntityType item{"Life Stock", ITEM_SPRITE, {}, {}, 0, {}, {}};
        item.item_properties = EntityType::ItemProperties{};
        (*types)[FIRST_ITEM_TYPE + LIFE_STOCK] = item;
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->first_item_type = FIRST_ITEM_TYPE;
        rules->item_sprite = ITEM_SPRITE;
        rules->life_stock_item = LIFE_STOCK;
        rules->life_stock_max_health = LIFE_STOCK_MAX_HEALTH;
        rules->item_limit_exempt_room = 0xFFFF;
        rules->wide_min_size = WIDE_MIN_SIZE;
        rules->wide_offset = WIDE_OFFSET;
        rules->speeds = {0, 1, 2, 4, 8, 0, 0, 0};
        auto crate = std::make_shared<SpriteSheet>();
        crate->frame_width = crate->frame_height = 16;
        crate->origin_x = crate->origin_y = 8;
        crate->size = 8;
        crate->height = 16;
        crate->frames = {std::vector<uint8_t>(256, 1)};
        crate->animations.assign(8, {0});
        auto wide = std::make_shared<SpriteSheet>(*crate);
        wide->size = static_cast<uint8_t>(wide_item_size);
        BehaviourProgram::Commands commands;
        commands[0] = BehaviourProgram::Command{"Pause", 2, 0};
        RoomEntities::Data data;
        data.behaviours =
            std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram({2, 2}, {0, 0, 0, WAIT_PARAM}, commands), {}, {}});
        data.types = types;
        data.rules = rules;
        data.sheets = [crate, wide](uint8_t id) { return id == CRATE_SPRITE ? crate : id == ITEM_SPRITE ? wide : nullptr; };
        return data;
    }

    RoomEntity MakeCrate(int x, int y, uint16_t behaviour = WAIT)
    {
        RoomEntity entity;
        entity.type = CRATE_TYPE;
        entity.position = EntityPosition{x, y, 8, 8, 0, Facing::NORTH_EAST};
        entity.behaviour = behaviour;
        entity.speed = 1;
        entity.no_pickup = true;
        entity.no_gravity = true;
        return entity;
    }

    // A flat room of 20x20 cells (map cells 12-31): a crate, the Life Stock half a cell along X (sub
    // X 8, as a room's half-cell flag places it), then two crates
    RoomGraphics MakeRoom()
    {
        RoomGraphics room;
        room.info.index = room.info.original = ROOM;
        room.info.lifestock_flag = 0x160;
        room.map.heightmap_width = room.map.heightmap_height = 20;
        room.map.heightmap.assign(400, 0);
        room.entities.push_back(MakeCrate(14, 14));
        RoomEntity stock = MakeCrate(18, 14, HALT);
        stock.type = FIRST_ITEM_TYPE + LIFE_STOCK;
        room.entities.push_back(stock);
        room.entities.push_back(MakeCrate(22, 14));
        room.entities.push_back(MakeCrate(26, 14));
        return room;
    }

    const EntityPosition PLAYER{29, 29, 8, 8, 0, Facing::SOUTH_WEST};

    struct Session
    {
        RoomSession session;
        Session(RoomGraphics room, std::shared_ptr<GameState> state, RoomEntities::Data data = MakeEntityData())
            : session([](uint16_t) { return MakeRoom(); }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, std::move(data), std::move(state))
        {
            session.Enter(std::move(room), PLAYER);
        }
        std::size_t Entities() const { return session.GetEntities().GetEntities().size(); }
        std::size_t Bodies() const { return session.GetBodies().size(); }
        std::size_t Scripts() const { return session.GetBehaviours().GetEntities().size(); }
    };

    // The Life Stock the item rules park, on its wide sprite, half a cell along X: _centreWide makes
    // its X $80, so the list ends at it. Not parked (health below the limit), or not wide, or on a
    // whole cell, it doesn't.
    void CheckItemEndsList()
    {
        {
            Session s(MakeRoom(), MakeState(true));
            CHECK_EQ(s.Entities(), 1u);
            CHECK_EQ(s.Bodies(), 2u);
            CHECK_EQ(s.Scripts(), 1u);
            const auto& records = s.session.GetEntities().GetRecords();
            CHECK_EQ(records.size(), 4u);
            CHECK(records[1].ends_list);
            CHECK(records[1].hidden_by_items);
            CHECK_EQ(EndOfList(records), 1u);
            // The crate after it runs no script: the first still counts down
            s.session.OnTick({});
            CHECK_EQ(s.session.GetBehaviours().GetEntities().at(0).state.param, WAIT_PARAM - 1);
        }
        {
            Session s(MakeRoom(), MakeState(false));
            CHECK_EQ(s.Entities(), 4u);
            CHECK_EQ(s.Bodies(), 5u);
            CHECK_EQ(s.Scripts(), 4u);
        }
        {
            Session s(MakeRoom(), MakeState(true), MakeEntityData(8));
            CHECK_EQ(s.Entities(), 4u);
            CHECK(s.session.GetBodies().at(2).parked == SpriteBody::Parked::X);
            CHECK_EQ(s.Scripts(), 4u);
        }
        {
            RoomGraphics room = MakeRoom();
            room.entities[1].position.sub_x = 0;
            Session s(std::move(room), MakeState(true));
            CHECK_EQ(s.Entities(), 4u);
            CHECK(s.session.GetBodies().at(2).parked == SpriteBody::Parked::X);
        }
    }

    // The visibility table hides the Life Stock that ended the list (HideSpriteAtD0, after
    // InitialiseSprites): X and Y $7F, so the list goes on past it
    void CheckHideReExtends()
    {
        RoomGraphics room = MakeRoom();
        room.entity_flags.visibility.push_back(RoomEntityFlags::Visibility{HIDE_FLAG, 1, false});
        Session s(std::move(room), MakeState(true));
        CHECK_EQ(s.Entities(), 4u);
        CHECK_EQ(s.Bodies(), 5u);
        CHECK_EQ(s.Scripts(), 4u);
        CHECK(s.session.GetBodies().at(2).parked == SpriteBody::Parked::XY);
        CHECK(s.session.GetBodies().at(2).state_flags & SpriteBody::SF_HIDDEN);
        CHECK(s.session.GetEntities().GetEntities().at(1).hidden_by_flags);
        CHECK(s.session.GetBodies().at(3).parked == SpriteBody::Parked::NO);
        CHECK_EQ(s.session.GetBodies().at(3).cell_x, 22);
    }

    // CheckFlagsToHideMultipleSprites: the room's first entry, its flag set, ends the list at the
    // entity it names (the cleared room's entities from it on are gone), after the visibility table's
    // HideSprite (which doesn't bring it back); a later entry, or the flag clear, does nothing
    void CheckMultipleHides()
    {
        const auto with = [](std::vector<RoomEntityFlags::FlagEntity> entries, bool set, bool hide_first = false)
        {
            RoomGraphics room = MakeRoom();
            room.entity_flags.multiple_entity_hides = std::move(entries);
            if (hide_first)
            {
                room.entity_flags.visibility.push_back(RoomEntityFlags::Visibility{HIDE_FLAG, 2, false});
            }
            auto state = MakeState(false);
            state->flags.Set(CLEARED_FLAG, set);
            return std::make_unique<Session>(std::move(room), state);
        };
        auto s = with({{CLEARED_FLAG, 2}}, true);
        CHECK_EQ(s->Entities(), 2u);
        CHECK_EQ(s->Bodies(), 3u);
        CHECK_EQ(s->Scripts(), 2u);
        CHECK(s->session.GetEntities().GetRecords().at(2).ends_list);
        CHECK_EQ(with({{CLEARED_FLAG, 2}}, false)->Entities(), 4u);
        CHECK_EQ(with({{CLEARED_FLAG, 0}}, true)->Entities(), 0u);
        CHECK_EQ(with({{CLEARED_FLAG, 2}}, true, true)->Entities(), 2u);
        CHECK_EQ(with({{HIDE_FLAG, 1}, {CLEARED_FLAG, 2}}, true)->Entities(), 4u);
        // An entity the room hasn't: past the end marker, nothing
        CHECK_EQ(with({{CLEARED_FLAG, 9}}, true)->Entities(), 4u);
    }

    // CheckLockedDoorSpriteFlags (roomspriteflags.asm:170-195): the room's first entry, its flag set,
    // ends the list at the door, and it and every later entity are gone; after the visibility table's
    // HideSprite (which doesn't bring it back) and the cleared rooms' table (the earlier end wins); the
    // permanent switches' pass still writes a switch's record behind it (the game's writes the slot)
    void CheckLockedDoors()
    {
        struct Setup
        {
            std::vector<RoomEntityFlags::FlagEntity> doors;
            std::vector<uint16_t> set;
            std::vector<RoomEntityFlags::FlagEntity> cleared;
            std::optional<int> hidden;
            std::vector<RoomEntityFlags::FlagEntity> switches;
        };
        const auto with = [](const Setup& setup)
        {
            RoomGraphics room = MakeRoom();
            room.entity_flags.locked_doors = setup.doors;
            room.entity_flags.multiple_entity_hides = setup.cleared;
            room.entity_flags.permanent_switches = setup.switches;
            if (setup.hidden)
            {
                room.entity_flags.visibility.push_back(RoomEntityFlags::Visibility{HIDE_FLAG, *setup.hidden, false});
            }
            auto state = MakeState(false);
            for (const uint16_t flag : setup.set)
            {
                state->flags.Set(flag);
            }
            return std::make_unique<Session>(std::move(room), state);
        };
        auto s = with({{{DOOR_FLAG, 2}}, {DOOR_FLAG}, {}, {}, {}});
        CHECK_EQ(s->Entities(), 2u);
        CHECK_EQ(s->Bodies(), 3u);
        CHECK_EQ(s->Scripts(), 2u);
        CHECK(s->session.GetEntities().GetRecords().at(2).ends_list);
        // And every later slot's X:Y $FFFF too (_hideLoop, FIX_SPRITE_HIDE: the fixture's rules)
        CHECK(s->session.GetEntities().GetRecords().at(3).ends_list);
        // The flag clear: the door stands
        CHECK_EQ(with({{{DOOR_FLAG, 2}}, {}, {}, {}, {}})->Entities(), 4u);
        // The door at slot 0 (Rooms 228 and 317): the room is empty
        CHECK_EQ(with({{{DOOR_FLAG, 0}}, {DOOR_FLAG}, {}, {}, {}})->Entities(), 0u);
        // Only the first entry: a later one's flag set does nothing; the first's set ends the list
        // at its door, whatever the later one's
        CHECK_EQ(with({{{DOOR_FLAG + 1, 1}, {DOOR_FLAG, 2}}, {DOOR_FLAG}, {}, {}, {}})->Entities(), 4u);
        CHECK_EQ(with({{{DOOR_FLAG, 3}, {DOOR_FLAG + 1, 1}}, {DOOR_FLAG}, {}, {}, {}})->Entities(), 3u);
        // After the visibility table: its HideSprite of the door doesn't bring the list back
        CHECK_EQ(with({{{DOOR_FLAG, 2}}, {DOOR_FLAG}, {}, 2, {}})->Entities(), 2u);
        // With the cleared rooms' table: the earlier end
        CHECK_EQ(with({{{DOOR_FLAG, 3}}, {DOOR_FLAG, CLEARED_FLAG}, {{CLEARED_FLAG, 1}}, {}, {}})->Entities(), 1u);
        CHECK_EQ(with({{{DOOR_FLAG, 1}}, {DOOR_FLAG, CLEARED_FLAG}, {{CLEARED_FLAG, 3}}, {}, {}})->Entities(), 1u);
        // A door the room hasn't: past the end marker, nothing
        CHECK_EQ(with({{{DOOR_FLAG, 9}}, {DOOR_FLAG}, {}, {}, {}})->Entities(), 4u);
        // A switch behind the door: its record is still pressed (CheckPermanentSwitchFlags runs after)
        s = with({{{DOOR_FLAG, 1}}, {DOOR_FLAG, SWITCH_FLAG}, {}, {}, {{SWITCH_FLAG, 3}}});
        CHECK_EQ(s->Entities(), 1u);
        CHECK(s->session.GetEntities().GetRecords().at(3).animation_index == std::optional<uint16_t>(4));
    }

    // _checkAndHide's later slots (FIX_SPRITE_HIDE, EntitySpawnRules::flag_hides_clear_later_slots):
    // with it (true) a cleared room's or opened door's end drops every later entity; without it (the
    // Japanese release, the beta) the game keeps them behind the end (RoomEntities::KeptAfterEnd):
    // every record an entity, a body and a script, the end's body list_end, those from the end on
    // never placed (InitSpritePositions stopped at the end: the record's cell and Z, no centre, box,
    // top or ground) and given no tile slot, their scripts not run while the list ends before them;
    // a spawn into the end slot brings them back (their X:Y isn't zero: InitSpawnedSprite leaves
    // it). Any flag pass's end, over the item rules' or not; not where the flag is clear or the entry
    // names no record; the same at every load
    void CheckKeptSlots()
    {
        struct Run
        {
            std::unique_ptr<Session> s;
            const RoomEntities& Entities() const { return s->session.GetEntities(); }
            const SpriteList& Bodies() const { return s->session.GetBodies(); }
        };
        const auto run = [](bool clears, const std::vector<RoomEntityFlags::FlagEntity>& cleared,
                            const std::vector<RoomEntityFlags::FlagEntity>& doors, const std::vector<uint16_t>& set, int enters = 1,
                            bool max_health = false)
        {
            RoomEntities::Data data = MakeEntityData();
            auto rules = std::make_shared<EntitySpawnRules>(*data.rules);
            rules->flag_hides_clear_later_slots = clears;
            data.rules = rules;
            RoomGraphics room = MakeRoom();
            room.info.name = "RoomX";
            room.entities[2].position.z = 16; // (Its Z, which a body behind the end keeps)
            room.entity_flags.multiple_entity_hides = cleared;
            room.entity_flags.locked_doors = doors;
            auto state = MakeState(max_health);
            for (const uint16_t flag : set)
            {
                state->flags.Set(flag);
            }
            Run r{std::make_unique<Session>(room, state, std::move(data))};
            for (int i = 1; i < enters; ++i)
            {
                r.s->session.Enter(room, PLAYER);
            }
            return r;
        };
        // The cleared room's end at entity 1, the later slots kept
        for (const int enters : {1, 3})
        {
            const Run r = run(false, {{CLEARED_FLAG, 1}}, {}, {CLEARED_FLAG}, enters);
            CHECK(r.Entities().KeptAfterEnd());
            CHECK_EQ(r.Entities().LoadEnd(), 1u);
            CHECK_EQ(r.Entities().GetEntities().size(), 4u);
            CHECK_EQ(r.s->Bodies(), 5u);
            CHECK_EQ(r.s->Scripts(), 4u);
            CHECK_EQ(r.s->session.ListLength(), 1u);
            const SpriteList& bodies = r.Bodies();
            CHECK(!bodies[1].list_end);
            CHECK(bodies[2].list_end);
            CHECK(!bodies[3].list_end && !bodies[4].list_end);
            // Entity 0 placed (CalcSpriteHitbox); entity 2, behind the end, as InitialiseSprites left it
            CHECK_EQ(bodies[1].centre_x, 14 * 16 + 8);
            CHECK_EQ(bodies[1].box.z_end, 15);
            CHECK_EQ(bodies[3].cell_x, 22);
            CHECK_EQ(bodies[3].cell_y, 14);
            CHECK_EQ(bodies[3].box.z, 16);
            CHECK(bodies[3].parked == SpriteBody::Parked::NO);
            CHECK_EQ(bodies[3].centre_x, 0);
            CHECK_EQ(bodies[3].centre_y, 0);
            CHECK_EQ(bodies[3].box.x_start, 0);
            CHECK_EQ(bodies[3].box.x_end, 0);
            CHECK_EQ(bodies[3].box.y_start, 0);
            CHECK_EQ(bodies[3].box.y_end, 0);
            CHECK_EQ(bodies[3].box.z_end, 0);
            CHECK_EQ(bodies[3].ground, 0);
            CHECK_EQ(bodies[3].graphic, CRATE_SPRITE);
            // No tile slot behind the end (InitRoomSpriteGfx's dbmi)
            CHECK(r.Entities().GetEntities()[0].built.has_value());
            CHECK(!r.Entities().GetEntities()[2].built.has_value());
            // UpdateEntities stops at the end: entity 0 counts down, 2 and 3 don't
            r.s->session.OnTick({});
            const auto& scripts = r.s->session.GetBehaviours().GetEntities();
            CHECK_EQ(scripts.at(0).state.param, WAIT_PARAM - 1);
            CHECK_EQ(scripts.at(2).state.param, WAIT_PARAM);
            CHECK_EQ(scripts.at(3).state.param, WAIT_PARAM);
            // A spawn into the end slot (its list_end gone) leaves the next slot's X:Y, which isn't
            // zero: the list reopens to the room's end
            SpriteList spawned = r.Bodies();
            spawned[2].list_end = false;
            CloseListAfterSpawn(spawned, 2);
            CHECK_EQ(ListEnd(spawned), spawned.size());
        }
        // The FIX build's code: every later slot cleared, the entities gone
        {
            const Run r = run(true, {{CLEARED_FLAG, 1}}, {}, {CLEARED_FLAG});
            CHECK(!r.Entities().KeptAfterEnd());
            CHECK_EQ(r.Entities().LoadEnd(), 1u);
            CHECK_EQ(r.Entities().GetEntities().size(), 1u);
            CHECK_EQ(r.s->Bodies(), 2u);
            CHECK(!r.Bodies()[1].list_end);
        }
        // The door's end at 2: one entity behind it
        {
            const Run r = run(false, {}, {{DOOR_FLAG, 2}}, {DOOR_FLAG});
            CHECK(r.Entities().KeptAfterEnd());
            CHECK_EQ(r.s->Bodies(), 5u);
            CHECK_EQ(r.s->session.ListLength(), 2u);
            CHECK(r.Bodies()[3].list_end);
            CHECK(!r.Bodies()[4].list_end);
            CHECK_EQ(r.Bodies()[4].cell_x, 26);
            CHECK_EQ(r.Bodies()[4].centre_x, 0);
        }
        // Both: the cleared room's end at 1, the door's at 2, each $FFFF
        {
            const Run r = run(false, {{CLEARED_FLAG, 1}}, {{DOOR_FLAG, 2}}, {CLEARED_FLAG, DOOR_FLAG});
            CHECK_EQ(r.s->Bodies(), 5u);
            CHECK(r.Bodies()[2].list_end && r.Bodies()[3].list_end && !r.Bodies()[4].list_end);
        }
        // Nothing ended by a flag pass: the flag clear, the entry past the records
        for (const Run& r : {run(false, {{CLEARED_FLAG, 1}}, {}, {}), run(false, {}, {{DOOR_FLAG, 5}}, {DOOR_FLAG})})
        {
            CHECK(!r.Entities().KeptAfterEnd());
            CHECK_EQ(r.Entities().LoadEnd(), 4u);
            CHECK_EQ(r.s->Bodies(), 5u);
            CHECK_EQ(r.s->session.ListLength(), 4u);
            for (std::size_t k = 1; k < r.Bodies().size(); ++k)
            {
                CHECK(!r.Bodies()[k].list_end);
                CHECK(r.Bodies()[k].centre_x != 0);
            }
        }
        // The Life Stock's end (the item rules, before the flag passes) at 1, the cleared room's at 2:
        // the list ends at the item, both slots ended ($80 and $FFFF), the rest kept; the FIX build's
        // drops them all, as for the item's end alone
        {
            const Run r = run(false, {{CLEARED_FLAG, 2}}, {}, {CLEARED_FLAG}, 1, true);
            CHECK(r.Entities().KeptAfterEnd());
            CHECK_EQ(r.Entities().LoadEnd(), 1u);
            CHECK_EQ(r.s->Bodies(), 5u);
            CHECK(r.Bodies()[2].list_end && r.Bodies()[2].parked == SpriteBody::Parked::X);
            CHECK(r.Bodies()[3].list_end && !r.Bodies()[4].list_end);
            CHECK_EQ(r.s->session.ListLength(), 1u);
            const Run fixed = run(true, {{CLEARED_FLAG, 2}}, {}, {CLEARED_FLAG}, 1, true);
            CHECK(!fixed.Entities().KeptAfterEnd());
            CHECK_EQ(fixed.s->Bodies(), 2u);
        }
        // The item's end alone keeps nothing (InitialiseSprites' end, in every build: not modelled)
        {
            const Run r = run(false, {}, {}, {}, 1, true);
            CHECK(!r.Entities().KeptAfterEnd());
            CHECK_EQ(r.s->Bodies(), 2u);
        }
    }

    // CheckSacredTreeFlags (roomspriteflags.asm:297-342), last: the room's nth flag hides the nth
    // entity drawn with the tree's graphic (spawn_rules' tree_graphic), counted from the first slot by
    // the graphic alone. Entities 1, 3 and 4 are the trees, 0, 2 and 5 crates
    void CheckSacredTrees()
    {
        constexpr uint16_t TREE_FLAG = 0x170;
        constexpr std::size_t COUNT = 6;
        const auto run = [](bool clears, const std::vector<int>& cut, std::optional<int> cleared_from = {}, std::optional<int> hidden = {},
                            int flag_count = 3)
        {
            RoomEntities::Data data = MakeEntityData();
            auto types = std::make_shared<EntityTypes>(*data.types);
            (*types)[OTHER_TYPE] = EntityType{"Tree", OTHER_SPRITE, {}, {}, 0, {}, {}};
            data.types = types;
            auto rules = std::make_shared<EntitySpawnRules>(*data.rules);
            rules->flag_hides_clear_later_slots = clears;
            rules->tree_graphic = OTHER_SPRITE;
            data.rules = rules;
            const auto crate = data.sheets(CRATE_SPRITE);
            data.sheets = [crate](uint8_t id) { return id == CRATE_SPRITE || id == OTHER_SPRITE ? crate : nullptr; };
            RoomGraphics room = MakeRoom();
            room.entities.clear();
            for (int k = 0; k < static_cast<int>(COUNT); ++k)
            {
                room.entities.push_back(MakeCrate(13 + 2 * k, 14));
            }
            for (const std::size_t tree : {1u, 3u, 4u})
            {
                room.entities[tree].type = OTHER_TYPE;
            }
            for (int k = 0; k < flag_count; ++k)
            {
                room.entity_flags.sacred_trees.push_back(static_cast<uint16_t>(TREE_FLAG + k));
            }
            auto state = MakeState(false);
            for (const int tree : cut)
            {
                state->flags.Set(static_cast<uint16_t>(TREE_FLAG + tree));
            }
            if (cleared_from)
            {
                room.entity_flags.multiple_entity_hides = {{CLEARED_FLAG, *cleared_from}};
                state->flags.Set(CLEARED_FLAG);
            }
            if (hidden)
            {
                room.entity_flags.visibility.push_back(RoomEntityFlags::Visibility{HIDE_FLAG, *hidden, false});
            }
            return std::make_unique<Session>(std::move(room), state, std::move(data));
        };
        // Which entities are hidden: '1' a body parked by X and Y, '$' one that ends the list
        const auto shown = [](const Session& s)
        {
            std::string text;
            for (std::size_t k = 1; k < s.Bodies(); ++k)
            {
                const SpriteBody& body = s.session.GetBodies()[k];
                text += body.list_end ? '$' : body.parked == SpriteBody::Parked::XY ? '1' : '0';
            }
            return text;
        };
        for (const bool clears : {true, false})
        {
            CHECK_MSG(shown(*run(clears, {})) == "000000", std::string("the trees hidden: ") + shown(*run(clears, {})) + ", not " + "000000");
            CHECK_MSG(shown(*run(clears, {0})) == "010000", std::string("the trees hidden: ") + shown(*run(clears, {0})) + ", not " + "010000");
            CHECK_MSG(shown(*run(clears, {1})) == "000100", std::string("the trees hidden: ") + shown(*run(clears, {1})) + ", not " + "000100");
            CHECK_MSG(shown(*run(clears, {0, 2})) == "010010", std::string("the trees hidden: ") + shown(*run(clears, {0, 2})) + ", not " + "010010");
            CHECK_MSG(shown(*run(clears, {0, 1, 2})) == "010110", std::string("the trees hidden: ") + shown(*run(clears, {0, 1, 2})) + ", not " + "010110");
            // A tree the visibility table hid counts: the second flag is still entity 3's
            CHECK_MSG(shown(*run(clears, {1}, {}, 1)) == "010100", std::string("the trees hidden: ") + shown(*run(clears, {1}, {}, 1)) + ", not " + "010100");
            // A crate hidden doesn't
            CHECK_MSG(shown(*run(clears, {1}, {}, 0)) == "100100", std::string("the trees hidden: ") + shown(*run(clears, {1}, {}, 0)) + ", not " + "100100");
            // A flag past the trees hides nothing here (the game's scan runs on past the table)
            CHECK_MSG(shown(*run(clears, {3}, {}, {}, 4)) == "000000", std::string("the trees hidden: ") + shown(*run(clears, {3}, {}, {}, 4)) + ", not " + "000000");
            CHECK(!run(clears, {0, 1, 2})->session.GetEntities().KeptAfterEnd());
        }
        // Hidden as HideSprite hides: SF_HIDDEN, and the engine's hidden_by_flags
        {
            const auto s = run(true, {1});
            CHECK(s->session.GetBodies().at(4).state_flags & SpriteBody::SF_HIDDEN);
            CHECK(s->session.GetEntities().GetEntities().at(3).hidden_by_flags);
            CHECK_EQ(s->session.GetBodies().at(4).graphic, OTHER_SPRITE);
        }
        // Over the slot the cleared room's entry ended the list at: reopened. The FIX build's next slot
        // ends it again, unless it is a cut tree's too; the others keep the whole room
        {
            const auto s = run(true, {0}, 1);
            CHECK_MSG(shown(*s) == "01", std::string("the trees hidden: ") + shown(*s) + ", not " + "01");
            CHECK_EQ(s->session.GetEntities().LoadEnd(), 2u);
            CHECK(!s->session.GetEntities().KeptAfterEnd());
            CHECK_MSG(shown(*run(true, {1, 2}, 3)) == "00011", std::string("the trees hidden: ") + shown(*run(true, {1, 2}, 3)) + ", not " + "00011");
            const auto kept = run(false, {0}, 1);
            CHECK_MSG(shown(*kept) == "010000", std::string("the trees hidden: ") + shown(*kept) + ", not " + "010000");
            CHECK_EQ(kept->session.GetEntities().LoadEnd(), COUNT);
            CHECK_EQ(kept->session.ListLength(), COUNT);
            CHECK(kept->session.GetBodies().at(3).centre_x != 0);
        }
        // Behind the end: counted there, and hidden, the list ended before it as it was. The FIX
        // build's cleared slots are then kept, each an end but the tree's
        {
            const auto s = run(true, {1}, 2);
            CHECK_MSG(shown(*s) == "00$1$$", std::string("the trees hidden: ") + shown(*s) + ", not " + "00$1$$");
            CHECK(s->session.GetEntities().KeptAfterEnd());
            CHECK_EQ(s->session.GetEntities().LoadEnd(), 2u);
            CHECK_EQ(s->session.ListLength(), 2u);
            const auto kept = run(false, {1}, 2);
            CHECK_MSG(shown(*kept) == "00$100", std::string("the trees hidden: ") + shown(*kept) + ", not " + "00$100");
            CHECK_EQ(kept->session.ListLength(), 2u);
        }
    }

    // CheckPermanentSwitchFlags, then InitRoomSpriteGfx's tile slots and LoadSprites' reloads into
    // them, by hand: entity 0 the switch (its flag set), 1 another sprite drawing from 0's slot, 2 a
    // copy of 0 facing NW (mirrored), 3 a copy of 2 (0's slot), 4 a copy of itself, 5 a copy of the
    // later 6
    void CheckSwitchesAndTileSlots()
    {
        RoomEntities::Data data = MakeEntityData();
        auto types = std::make_shared<EntityTypes>(*data.types);
        (*types)[OTHER_TYPE] = EntityType{"Other", OTHER_SPRITE, {}, {}, 0, {}, {}};
        data.types = types;
        auto two = std::make_shared<SpriteSheet>();
        two->frame_width = two->frame_height = 16;
        two->origin_x = two->origin_y = 8;
        two->size = 8;
        two->height = 16;
        two->frames = {std::vector<uint8_t>(256, 1), std::vector<uint8_t>(256, 2)};
        two->animations = {{0}, {1}};
        auto other = std::make_shared<SpriteSheet>(*two);
        data.sheets = [two, other](uint8_t id) { return id == CRATE_SPRITE ? two : id == OTHER_SPRITE ? other : nullptr; };
        RoomGraphics room = MakeRoom();
        room.entities.clear();
        for (int k = 0; k < 7; ++k)
        {
            room.entities.push_back(MakeCrate(14 + 2 * k, 14));
        }
        const auto copy = [&room](std::size_t index, int source) {
            room.entities[index].tile_copy = true;
            room.entities[index].copy_source = source;
        };
        room.entities[1].type = OTHER_TYPE;
        copy(1, 0);
        room.entities[2].position.facing = Facing::NORTH_WEST;
        copy(2, 0);
        copy(3, 2);
        copy(4, 4);
        copy(5, 6);
        // The switch's entry (its flag set), one whose flag is clear, one naming no entity
        room.entity_flags.permanent_switches = {{SWITCH_FLAG, 0}, {SWITCH_FLAG + 1, 6}, {SWITCH_FLAG, 9}};
        const auto state = MakeState(false);
        state->flags.Set(SWITCH_FLAG);
        RoomEntities entities(data);
        entities.Spawn(room, state.get());
        std::vector<SpawnRecord>& records = entities.GetRecords();
        records[0].state_flags |= SpriteBody::SF_HIDDEN;
        entities.ApplyFlagTables(room, &state->flags);
        CHECK_EQ(records[0].facing, SpriteBody::FACING_SW);
        CHECK(records[0].animation_index == std::optional<uint16_t>(4));
        CHECK(!(records[0].state_flags & SpriteBody::SF_HIDDEN));
        CHECK_EQ(records[0].script.Word(), 0);
        CHECK(records[0].layout_dirty);
        CHECK_EQ(records[6].facing, SpriteBody::FACING_NE);
        CHECK(!records[6].animation_index);
        CHECK_EQ(records[6].script.param, WAIT_PARAM);
        CHECK(!records[6].layout_dirty);
        entities.Place(room);
        const auto& placed = entities.GetEntities();
        CHECK(!placed.at(0).hidden);
        CHECK(placed.at(0).position.facing == Facing::SOUTH_WEST);
        CHECK_EQ(placed.at(0).pose.animation, 1u);
        CHECK_EQ(placed.at(0).pose.frame, 0u);
        CHECK(!placed.at(0).pose.hflip);
        CHECK_EQ(placed.at(6).pose.animation, 0u);
        // Its script never runs (EB_NULL); its body's RF_LAYOUT_DIRTY set
        const CollisionRules physics = MakeCollisionRules(MakePhysics());
        SpriteList bodies(1);
        for (std::size_t k = 0; k < placed.size(); ++k)
        {
            bodies.push_back(entities.GetBody(k, room, physics));
        }
        EntityBehaviours behaviours(EntityBehaviours::Data{data.behaviours, data.rules, nullptr, nullptr});
        behaviours.Reset(room, entities.GetRecords(), bodies);
        CHECK_EQ(behaviours.GetEntities().at(0).state.Word(), 0);
        // (_saveInitState saved its Init* before CheckFlags: InitBehavParam keeps its script)
        CHECK_EQ(behaviours.GetEntities().at(0).init_script.param, WAIT_PARAM);
        CHECK(bodies.at(1).layout_dirty);
        // The slots
        const std::vector<std::size_t> owners{0, 0, 0, 0, 4, 5, 6};
        for (std::size_t k = 0; k < owners.size(); ++k)
        {
            CHECK_EQ(entities.TileOwner(k), owners[k]);
        }
        CHECK(entities.SharesTiles(0) && entities.SharesTiles(1) && entities.SharesTiles(3));
        CHECK(!entities.SharesTiles(4) && !entities.SharesTiles(5) && !entities.SharesTiles(6));
        // InitRoomSpriteGfx: slot 0 holds 3's frame (the last to load it), unpressed: the switch,
        // pressed, shows it in its own flip; 1 (another sprite) its own; 2 its own flip
        const auto shows = [&entities](std::size_t index, std::size_t animation, bool hflip) {
            const SpritePose pose = entities.GetShownPose(index);
            return pose.animation == animation && pose.frame == 0 && pose.hflip == hflip;
        };
        CHECK(shows(0, 0, false));
        CHECK(shows(1, 0, false));
        CHECK(shows(2, 0, true));
        CHECK(shows(4, 0, false));
        for (std::size_t k = 0; k < placed.size(); ++k)
        {
            CHECK(!entities.TilesToReload(k));
        }
        // The switch reloads (its RF_LAYOUT_DIRTY): its copies show it pressed, each in its own flip
        entities.ReloadSpriteTiles({0});
        CHECK(shows(0, 1, false));
        CHECK(shows(2, 1, true));
        CHECK(shows(3, 1, false));
        CHECK(shows(1, 0, false));
        CHECK(shows(6, 0, false));
        // Two reload in one LoadSprites: the later one's frame (3's, unpressed)
        entities.ReloadSpriteTiles({0, 3});
        CHECK(shows(0, 0, false));
        CHECK(shows(2, 0, true));
        // Another sprite's tiles in the slot: each shows its own frame
        entities.ReloadSpriteTiles({0, 1});
        CHECK(shows(0, 1, false));
        CHECK(shows(2, 0, true));
        // A pose set by the action button's code (SetPose: AC_FRAME_DIRTY) is to be reloaded, its
        // frame the same or not, until LoadSprites; LoadRoom's InitRoomSpriteGfx again: 3's
        entities.ReloadSpriteTiles({0});
        entities.SetPose(3, SpritePose{});
        CHECK(entities.TilesToReload(3));
        entities.ReloadSpriteTiles({});
        CHECK(!entities.TilesToReload(3));
        CHECK(shows(2, 1, true));
        // With the list's end at 1 only the switch loads (its dbmi); to the last, 3's again
        entities.LoadAllSpriteTiles(1);
        CHECK(shows(0, 1, false));
        CHECK(shows(2, 1, true));
        entities.LoadAllSpriteTiles();
        CHECK(shows(0, 0, false));
        CHECK(shows(2, 0, true));
        CHECK(!entities.TilesToReload(0));
        // A pose not reloaded yet (LoadSprites hasn't listed it): its own out of the game's window
        // (a bigger view), the slot's in it
        entities.SetAiPose(2, SpritePose{1, 0, false});
        CHECK(entities.TilesToReload(2));
        CHECK_EQ(entities.GetShownPose(2, false).animation, 1u);
        CHECK(shows(2, 0, false));
        CHECK(shows(3, 0, false));
        // Not listed (culled): LoadSprites takes its AC_FRAME_DIRTY without a reload (_clrAnimBit),
        // so it isn't reloaded as it comes back in: it shows the slot's frame (3's)
        entities.ReloadSpriteTiles({});
        CHECK(!entities.TilesToReload(2));
        CHECK(shows(2, 0, false));
        CHECK(shows(0, 0, false));
        // Listed hidden for RF_LAYOUT_DIRTY: its mark stays
        entities.SetAiPose(2, SpritePose{1, 0, true});
        entities.ReloadSpriteTiles({}, {false, false, true});
        CHECK(entities.TilesToReload(2));
        // Nor is one's behind the list's end taken (the end at 2: ProjectAllSprites stops there)
        entities.ReloadSpriteTiles({}, {}, 2);
        CHECK(entities.TilesToReload(2));
        // A spawn over 3 (SpawnSmallProjectile's TileSource: a VRAM place of its own): its frame
        // doesn't go into the slot 0 and 2 draw from, which keeps 0's (pressed)
        entities.ReloadSpriteTiles({0});
        CHECK(shows(2, 1, true));
        SpriteBody projectile;
        projectile.graphic = CRATE_SPRITE;
        projectile.facing = SpriteBody::FACING_NE;
        projectile.centre_x = projectile.centre_y = 20 * 16 + 8;
        entities.Spawned(3, CRATE_TYPE, 0, projectile, room);
        CHECK_EQ(entities.GetShownPose(3).animation, 0u);
        entities.ReloadSpriteTiles({0, 3});
        CHECK(shows(0, 1, false));
        CHECK(shows(2, 1, true));
        CHECK(shows(3, 0, false));
    }

    // LoadSprites' reloads through RoomSession (ListSprites): the sprites a frame reloads, in the
    // sorted draw list's order (front first: the one furthest back loads last, its frame the one a
    // shared slot holds), none hidden (SF_HIDDEN: LoadSpriteFrames skips it, its RF_LAYOUT_DIRTY
    // listing it or not), and one culled that its RF_LAYOUT_DIRTY lists reloads for its AC_FRAME_DIRTY
    // alone, its frame the same or not. Each a room of crates sharing tiles, drawn with a sheet whose
    // NE pose is animation 0 and SW animation 1, and scripts that turn them on the first frame.
    void CheckSharedTilesInSession()
    {
        RoomEntities::Data data = MakeEntityData();
        auto two = std::make_shared<SpriteSheet>();
        two->frame_width = two->frame_height = 16;
        two->origin_x = two->origin_y = 8;
        two->size = 8;
        two->height = 16;
        two->animation_flags = SpriteSheet::ANIM_ONE_IDLE_FRAME;
        two->frames = {std::vector<uint8_t>(256, 1), std::vector<uint8_t>(256, 2)};
        two->animations = {{0}, {1}};
        data.sheets = [two](uint8_t id) { return id == CRATE_SPRITE ? two : nullptr; };
        // Scripts 2 and 3: TurnSW or TurnNE, then halt (a word of 0)
        constexpr uint16_t TURN_SW = 2;
        constexpr uint16_t TURN_NE = 3;
        BehaviourProgram::Commands commands;
        commands[0] = BehaviourProgram::Command{"Pause", 2, 0};
        commands[1] = BehaviourProgram::Command{"TurnSW", 1, 0};
        commands[2] = BehaviourProgram::Command{"TurnNE", 1, 0};
        data.behaviours = std::make_shared<BehaviourData>(
            BehaviourData{BehaviourProgram({2, 2, 3, 3}, {0, 0, 0, WAIT_PARAM, 1, 0, 0, 2, 0, 0}, commands), {}, {}});
        struct Placed
        {
            int x, y;
            Facing facing;
            uint16_t behaviour;
            int copy_source; // -1: tiles of its own
            bool hidden;
        };
        const auto run = [&data](const std::vector<Placed>& placed) {
            RoomGraphics room = MakeRoom();
            room.entities.clear();
            for (const Placed& p : placed)
            {
                RoomEntity entity = MakeCrate(p.x, p.y, p.behaviour);
                entity.position.facing = p.facing;
                entity.tile_copy = p.copy_source >= 0;
                entity.copy_source = std::max(p.copy_source, 0);
                entity.invisible = p.hidden;
                room.entities.push_back(entity);
            }
            auto s = std::make_unique<Session>(std::move(room), MakeState(false), data);
            s->session.OnTick({});
            return s;
        };
        const auto shown = [](const Session& s, std::size_t index) -> std::optional<SpritePose> {
            for (const RoomSession::ShownSprite& sprite : s.session.GetSprites())
            {
                if (sprite.entity == index)
                {
                    return sprite.pose;
                }
            }
            return std::nullopt;
        };
        const auto shows = [&shown](const Session& s, std::size_t index, std::size_t animation, bool hflip) {
            const auto pose = shown(s, index);
            return pose && pose->animation == animation && pose->hflip == hflip;
        };
        // 0 further back turns SW, 1 (in front, its copy, facing SW: the slot holds its frame from
        // the load) turns NE: both reload, 0 last
        {
            const auto s = run({{26, 26, Facing::NORTH_EAST, TURN_SW, -1, false}, {27, 27, Facing::SOUTH_WEST, TURN_NE, 0, false}});
            CHECK_EQ(s->session.GetEntities().GetEntities().at(0).pose.animation, 1u);
            CHECK_EQ(s->session.GetEntities().GetEntities().at(1).pose.animation, 0u);
            CHECK(shows(*s, 0, 1, false));
            CHECK(shows(*s, 1, 1, false));
        }
        // 2, a copy of 0 hidden, turns SW: it isn't reloaded, the slot keeps 2's frame from the load
        // (NE), which 0 and 1 show
        {
            const auto s = run({{26, 26, Facing::NORTH_EAST, HALT, -1, false},
                                {27, 27, Facing::NORTH_EAST, HALT, 0, false},
                                {27, 25, Facing::NORTH_EAST, TURN_SW, 0, true}});
            CHECK_EQ(s->session.GetEntities().GetEntities().at(2).pose.animation, 1u);
            CHECK(shows(*s, 0, 0, false));
            CHECK(shows(*s, 1, 0, false));
        }
        // 0, culled, turns NE as it faces (its pose as it was; RF_LAYOUT_DIRTY lists it, AC_FRAME_DIRTY
        // reloads it): the slot, which held its copy 1's frame from the load (SW), holds 0's, which 1
        // shows
        {
            const auto s = run({{14, 14, Facing::NORTH_EAST, TURN_NE, -1, false}, {27, 27, Facing::SOUTH_WEST, HALT, 0, false}});
            CHECK(!s->session.GetSprites().empty());
            CHECK(!shown(*s, 0));
            CHECK_EQ(s->session.GetEntities().GetEntities().at(0).pose.animation, 0u);
            CHECK(shows(*s, 1, 0, false));
        }
    }

    // The passes run by hand, as RoomSession::ResetEntities runs them, with a write to the records
    // between the spawn and the flag tables (where DoCustomRoomActions writes them)
    void CheckRecordWrites()
    {
        RoomEntities entities(MakeEntityData());
        EntityBehaviours behaviours(EntityBehaviours::Data{MakeEntityData().behaviours, MakeEntityData().rules, nullptr, nullptr});
        const RoomGraphics room = MakeRoom();
        const auto state = MakeState(false);
        entities.Spawn(room, state.get());
        std::vector<SpawnRecord>& records = entities.GetRecords();
        CHECK_EQ(records.size(), 4u);
        CHECK_EQ(records[2].script.param, WAIT_PARAM);
        // clr.w BehavParam(a5): BehavParam and BehavCmd
        records[2].script.param = 0;
        records[2].script.cmd = 0;
        // MoveSprite: the cell, the sub-cell and Init* kept
        records[3].x = 16;
        records[3].y = 20;
        // set: {entity: {slot: 1, hidden: true}}: bset #SF_HIDDEN alone
        CHECK(!(records[1].state_flags & SpriteBody::SF_HIDDEN));
        records[1].state_flags |= SpriteBody::SF_HIDDEN;
        entities.ApplyFlagTables(room, &state->flags);
        entities.Place(room);
        // Placed hidden, as its StateFlags say (before any tick syncs it from its body)
        CHECK(entities.GetEntities().at(1).hidden);
        CHECK(!entities.GetEntities().at(0).hidden);
        const CollisionRules physics = MakeCollisionRules(MakePhysics());
        SpriteList bodies(1);
        for (std::size_t k = 0; k < entities.GetEntities().size(); ++k)
        {
            bodies.push_back(entities.GetBody(k, room, physics));
        }
        behaviours.Reset(room, entities.GetRecords(), bodies);
        CHECK_EQ(behaviours.GetEntities().size(), 4u);
        CHECK_EQ(behaviours.GetEntities().at(2).state.Word(), 0);
        CHECK_EQ(behaviours.GetEntities().at(2).init_script.param, WAIT_PARAM);
        CHECK_EQ(bodies.at(3).behaviour_param, 0);
        CHECK_EQ(behaviours.GetEntities().at(0).state.param, WAIT_PARAM);
        CHECK_EQ(bodies.at(4).cell_x, 16);
        CHECK_EQ(bodies.at(4).cell_y, 20);
        CHECK_EQ(bodies.at(4).centre_x, 16 * 16 + 8);
        CHECK_EQ(entities.GetEntities().at(3).position.x, 16);
        CHECK_EQ(behaviours.GetEntities().at(3).spawn.cell_x, 26);
        CHECK_EQ(behaviours.GetEntities().at(3).spawn.cell_y, 14);
        // A record that ends the list: no entity, body or script from it on
        entities.Spawn(room, state.get());
        entities.GetRecords()[2].ends_list = true;
        entities.ApplyFlagTables(room, &state->flags);
        entities.Place(room);
        CHECK_EQ(entities.GetEntities().size(), 2u);
        bodies.resize(1);
        for (std::size_t k = 0; k < entities.GetEntities().size(); ++k)
        {
            bodies.push_back(entities.GetBody(k, room, physics));
        }
        behaviours.Reset(room, entities.GetRecords(), bodies);
        CHECK_EQ(behaviours.GetEntities().size(), 2u);
        // HideSprite over it: back
        entities.Spawn(room, state.get());
        entities.GetRecords()[2].ends_list = true;
        HideRecord(entities.GetRecords()[2]);
        entities.Place(room);
        CHECK_EQ(entities.GetEntities().size(), 4u);
        CHECK(entities.GetEntities().at(2).hidden_by_flags);
    }
}

int main()
{
    for (const auto& [name, check] : {std::pair{"CheckItemEndsList", &CheckItemEndsList}, std::pair{"CheckHideReExtends", &CheckHideReExtends},
                                      std::pair{"CheckMultipleHides", &CheckMultipleHides},
                                      std::pair{"CheckLockedDoors", &CheckLockedDoors},
                                      std::pair{"CheckKeptSlots", &CheckKeptSlots},
                                      std::pair{"CheckSacredTrees", &CheckSacredTrees},
                                      std::pair{"CheckRecordWrites", &CheckRecordWrites},
                                      std::pair{"CheckSwitchesAndTileSlots", &CheckSwitchesAndTileSlots},
                                      std::pair{"CheckSharedTilesInSession", &CheckSharedTilesInSession}})
    {
        try
        {
            check();
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, std::string(name) + " threw: " + e.what());
        }
    }
    std::printf("room_load_passes_test: %d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
