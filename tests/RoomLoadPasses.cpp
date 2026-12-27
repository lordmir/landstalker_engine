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
// - a record's BehavParam and BehavCmd written between the spawn and the behaviours' reset (as
//   DoCustomRoomActions' clr.w BehavParam does) is what its script runs with, and its body's word; a
//   record moved there (as MoveSprite does) has its body where it was moved, and its Init* where it
//   spawned (_saveInitState runs before CheckFlags).
// Needs no ROM or archive: the rules and rooms are fixtures of the test. Exits 1 if a check fails.
#include "../collision/Check.h"
#include "../collision/PlaybackFixture.h"

#include "RoomSession.h"

#include <cstdio>
#include <exception>
#include <memory>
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
    // The spawn rules' wide sprites (the game's: size $0C and over, moved on half a cell)
    constexpr int WIDE_MIN_SIZE = 0x0C;
    constexpr int WIDE_OFFSET = 8;
    // The scripts: Pause 0 (halts), and Pause 40 (counts down)
    constexpr uint16_t HALT = 0;
    constexpr uint16_t WAIT = 1;
    constexpr uint8_t WAIT_PARAM = 40;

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
                                      std::pair{"CheckRecordWrites", &CheckRecordWrites}})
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
