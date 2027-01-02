// room_action_load_test: the room actions as RoomSession's room loads run them (ResetEntities: after
// the spawn, before the flag tables, InitSpritePositions and the behaviours' reset), on a hand-made
// room and entries read as the engine reads an archive's rooms/room_actions.yaml:
// - the order: a room action's un-hide doesn't undo the flag tables' HideSprite (they come after),
//   and their HideSprite over a record a room action ended the list at brings the list back;
// - what Place and the bodies take from the records: a facing a room action set poses the entity
//   for it (SetSpriteRotationAnimFlags), a move puts its body there; a retype draws it with its new
//   sprite, in its new type's colours on palette line 3, with the record's size and height, its pose
//   and animation flags as it spawned, and its behaviours follow the new type (DispatchEnemyAI reads
//   it every tick), whichever line it spawned on (the stock racers spawn on the room's, line 0);
// - a facing on an ambush sprite (a mimic) leaves its body as _initAmbush's CombatFlags left it:
//   no longer invincible, though its type's health is $FF;
// - the behaviour word a room action clears is what the behaviours' reset gives the script and body;
// - the playback word a room action writes is the player's;
// - what the session read (GetRoomActionLoad): the room, the original room, the previous room's
//   track (g_BGM as the load runs), the big-tree flag; with no room actions in the data, none run;
// - a debug load (DEBUG, DEBUG_RELOAD) logs each flag a room action changed, those of a chain that
//   stopped before its end too; a game load doesn't.
// Needs no ROM or archive: the rules and rooms are fixtures of the test. Exits 1 if a check fails.
#include "../collision/Check.h"
#include "../collision/PlaybackFixture.h"

#include "RoomActionFiles.h"
#include "RoomSession.h"

#include <algorithm>
#include <array>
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
    constexpr uint16_t CHICKEN_TYPE = 0x0F;
    constexpr uint8_t CHICKEN_SPRITE = 0x4F;
    constexpr uint16_t ROOM = 100;
    constexpr uint16_t BEFORE = 101;   // the room entered before, for g_BGM
    constexpr uint8_t TRACK = 0x1D;    // its track
    constexpr uint8_t ROOM_TRACK = 0x05; // the room's own, which starts after its entities spawn
    constexpr uint16_t HIDE_FLAG = 0x20; // Clear: the visibility table hides an entity
    constexpr uint16_t FLAGS = 512;
    constexpr uint8_t CRATE_ANIM_FLAGS = 0x00;
    constexpr uint8_t CHICKEN_ANIM_FLAGS = 0x10;
    constexpr uint16_t CHICKEN_COLOUR = 0x0ACE;
    constexpr int CRATE_ATTACK = 0x23;
    constexpr uint16_t MIMIC_TYPE = 2;
    constexpr uint8_t MIMIC_SPRITE = 3;
    constexpr int MIMIC_ATTACK = 0x31;
    // The status bar's colours, which line 3's slots 10-14 have
    constexpr std::array<uint16_t, 16> STATUS_BAR{0, 0x0111, 0, 0, 0, 0, 0, 0, 0, 0, 0x0E00, 0x0E02, 0x0E04, 0x0E06, 0x0E08, 0x0EEE};

    std::vector<std::string> RoomNames()
    {
        std::vector<std::string> names;
        for (int i = 0; i < 1000; ++i)
        {
            char buffer[16];
            std::snprintf(buffer, sizeof(buffer), "Room%03d", i);
            names.push_back(buffer);
        }
        return names;
    }

    std::shared_ptr<const RoomAct::RoomActionList> Read(const std::string& body)
    {
        return std::make_shared<const RoomAct::RoomActionList>(RoomActionFiles::Read("room_actions:\n" + body, RoomNames(), FLAGS, "test"));
    }

    std::shared_ptr<GameState> MakeState()
    {
        GameStateRules rules{FLAGS, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100};
        auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 9; });
        state->max_health = state->health = 0x3FF;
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

    std::shared_ptr<SpriteSheet> MakeSheet(int size, int height, uint8_t animation_flags, std::size_t animations = 8)
    {
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = 16;
        sheet->origin_x = sheet->origin_y = 8;
        sheet->size = static_cast<uint8_t>(size);
        sheet->height = static_cast<uint8_t>(height);
        sheet->animation_flags = animation_flags;
        sheet->frames = {std::vector<uint8_t>(256, 1)};
        sheet->animations.assign(animations, {0});
        return sheet;
    }

    struct Fixture
    {
        std::shared_ptr<SpriteSheet> crate = MakeSheet(8, 16, CRATE_ANIM_FLAGS);
        std::shared_ptr<SpriteSheet> chicken = MakeSheet(0x0C, 0x20, CHICKEN_ANIM_FLAGS);
        std::shared_ptr<SpriteSheet> mimic = MakeSheet(8, 16, 0x00, 0x19); // Its ambush pose is animation $18
        std::vector<std::string> logged;
    };

    // Crates, which never rotate (speed 0, no pick-up) unless told; and the chicken type, with
    // colours of its own
    RoomEntities::Data MakeEntityData(Fixture& f, std::shared_ptr<const RoomAct::RoomActionList> actions)
    {
        auto types = std::make_shared<EntityTypes>();
        EntityType crate{"Crate", CRATE_SPRITE, {}, {}, 0, {}, {}};
        crate.enemy_stats = EntityType::EnemyStats{10, CRATE_ATTACK, 0, 0, 0, 0};
        (*types)[CRATE_TYPE] = crate;
        EntityType chicken{"Chicken", CHICKEN_SPRITE, {}, {}, 0, {}, {}};
        chicken.enemy_stats = EntityType::EnemyStats{0xFF, 1, 0, 0, 0, 0};
        chicken.low_palette = std::array<uint16_t, 6>{CHICKEN_COLOUR, 0, 0, 0, 0, 0};
        (*types)[CHICKEN_TYPE] = chicken;
        EntityType mimic{"Mimic", MIMIC_SPRITE, {}, {}, 0, {}, {}};
        mimic.enemy_stats = EntityType::EnemyStats{0xFF, MIMIC_ATTACK, 0, 0, 0, 0};
        (*types)[MIMIC_TYPE] = mimic;
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->enemy_stats = {0xFF, 7, 0x7F, 8}; // combat.yaml's enemy_stats: GetEnemyStats' decode
        rules->first_item_type = 0xC0;
        rules->item_sprite = 2;
        rules->item_limit_exempt_room = 0xFFFF;
        rules->wide_min_size = 0x40;
        rules->speeds = {0, 1, 2, 4, 8, 0, 0, 0};
        rules->spawn_poses[MIMIC_SPRITE] = EntitySpawnRules::SpawnPose{0x18, 0, false};
        BehaviourProgram::Commands commands;
        commands[0] = BehaviourProgram::Command{"Pause", 2, 0};
        RoomEntities::Data data;
        data.behaviours = std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram({2}, {0, 40}, commands), {}, {}});
        data.types = types;
        data.rules = rules;
        data.sheets = [crate = f.crate, chicken = f.chicken, mimic = f.mimic](uint8_t id) -> std::shared_ptr<const SpriteSheet> {
            return id == CRATE_SPRITE ? crate : id == CHICKEN_SPRITE ? chicken : id == MIMIC_SPRITE ? mimic : nullptr;
        };
        data.status_bar = STATUS_BAR;
        data.log = [&f](const std::string& message) { f.logged.push_back(message); };
        data.room_actions = std::move(actions);
        return data;
    }

    RoomEntity MakeCrate(int x, int y)
    {
        RoomEntity entity;
        entity.type = CRATE_TYPE;
        entity.position = EntityPosition{x, y, 8, 8, 0, Facing::NORTH_EAST};
        entity.speed = 1;
        entity.no_pickup = true;
        entity.no_gravity = true;
        entity.palette = 1;
        entity.hostile = true;
        return entity;
    }

    // A flat room of 20x20 cells (map cells 12-31), five crates
    RoomGraphics MakeRoom(uint16_t index = ROOM)
    {
        RoomGraphics room;
        room.info.index = room.info.original = index;
        room.info.music = index == BEFORE ? TRACK : ROOM_TRACK;
        room.map.heightmap_width = room.map.heightmap_height = 20;
        room.map.heightmap.assign(400, 0);
        for (int k = 0; k < 5; ++k)
        {
            room.entities.push_back(MakeCrate(14 + 3 * k, 14));
        }
        return room;
    }

    const EntityPosition PLAYER{29, 29, 8, 8, 0, Facing::SOUTH_WEST};

    struct Session
    {
        Fixture fixture;
        std::shared_ptr<GameState> state = MakeState();
        RoomSession session;
        Session(std::shared_ptr<const RoomAct::RoomActionList> actions, RoomGraphics room = MakeRoom(),
                RoomSession::EnterMode mode = RoomSession::EnterMode::GAME)
            : session([](uint16_t index) { return MakeRoom(index); }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, MakeEntityData(fixture, std::move(actions)),
                      state)
        {
            session.Enter(MakeRoom(BEFORE), PLAYER, RoomSession::EnterMode::DEBUG_RELOAD);
            state->original_room = 630;
            session.Enter(std::move(room), PLAYER, mode);
        }
        const RoomEntities::Entity& Entity(std::size_t k) const { return session.GetEntities().GetEntities().at(k); }
        const SpriteBody& Body(std::size_t k) const { return session.GetBodies().at(k + 1); }
    };

    // CheckFlags: the room actions, then the flag tables
    void CheckOrder()
    {
        {
            // A room action shows entity 1, which the visibility table then hides
            RoomGraphics room = MakeRoom();
            room.entity_flags.visibility.push_back(RoomEntityFlags::Visibility{HIDE_FLAG, 1, false});
            room.entities[1].invisible = true;
            Session s(Read("  - room: Room100\n    do: [{set: {entity: {slot: 1, hidden: false}}}]\n"), std::move(room));
            CHECK(s.Entity(1).hidden_by_flags);
            CHECK(s.Body(1).parked == SpriteBody::Parked::XY);
            CHECK(s.session.GetRoomActionLoad().after.at(1).parked == SpriteBody::Parked::NO);
        }
        {
            // A room action ends the list at entity 2; the visibility table's HideSprite over it
            // brings it back
            RoomGraphics room = MakeRoom();
            room.entity_flags.visibility.push_back(RoomEntityFlags::Visibility{HIDE_FLAG, 2, false});
            Session s(Read("  - room: Room100\n    do: [{end_list: 2}]\n"), std::move(room));
            CHECK_EQ(s.session.GetEntities().GetEntities().size(), 5u);
            CHECK(s.session.GetRoomActionLoad().after.at(2).ends_list);
        }
        {
            Session s(Read("  - room: Room100\n    do: [{end_list: 2}]\n"));
            CHECK_EQ(s.session.GetEntities().GetEntities().size(), 2u);
            CHECK_EQ(s.session.GetBodies().size(), 3u);
            CHECK_EQ(s.session.GetBehaviours().GetEntities().size(), 2u);
        }
    }

    // A facing posed, a move, the behaviour word, the playback word
    void CheckWrites()
    {
        Session s(Read("  - room: Room100\n"
                       "    do:\n"
                       "      - set: {entity: {slot: 0, facing: SE}}\n"
                       "      - set: {entity: {slot: 3, cell: [0x10, 0x1A], z: 0x10, behaviour_word: 0}}\n"
                       "      - set: {playback: {word: 0x0105}}\n"));
        // SetSpriteRotationAnimFlags for SE: towards the camera (animation 1), mirrored
        CHECK(s.Entity(0).position.facing == Facing::SOUTH_EAST);
        CHECK_EQ(s.Entity(0).pose.animation, 1u);
        CHECK(s.Entity(0).pose.hflip);
        CHECK_EQ(s.Body(0).facing, SpriteBody::FACING_MASK & 0x40);
        // The crate that kept its facing keeps its spawn pose
        CHECK_EQ(s.Entity(1).pose.animation, 0u);
        CHECK(!s.Entity(1).pose.hflip);
        CHECK_EQ(s.Body(3).cell_x, 0x10);
        CHECK_EQ(s.Body(3).cell_y, 0x1A);
        CHECK_EQ(s.Body(3).box.z, 0x10);
        CHECK_EQ(s.Entity(3).position.x, 0x10);
        CHECK_EQ(s.session.GetBehaviours().GetEntities().at(3).state.Word(), 0);
        CHECK_EQ(s.Body(3).behaviour_param, 0);
        CHECK(s.session.GetBehaviours().GetEntities().at(2).state.Word() != 0);
        CHECK_EQ(s.session.GetBehaviours().GetEntities().at(3).spawn.cell_x, 14 + 9);
        CHECK_EQ(s.session.GetPlayer().GetPlaybackWord(), 0x0105);
    }

    // Its colours on line 3: the type's low palette, and the status bar's slots 10-14 (no high palette)
    void CheckLine3(const RoomSession& session, const RoomEntities::Entity& e)
    {
        CHECK(e.palette == SpritePaletteRef::Own(e.palette.key));
        if (!(e.palette == SpritePaletteRef::Own(e.palette.key)))
        {
            return;
        }
        const auto& palette = session.GetEntities().GetPalettes().at(static_cast<std::size_t>(e.palette.key));
        CHECK_EQ(palette.colours.words[EntityType::LOW_PALETTE_FIRST_SLOT], CHICKEN_COLOUR);
        for (int slot = EntityType::HIGH_PALETTE_FIRST_SLOT; slot < 15; ++slot)
        {
            CHECK_EQ(palette.colours.words[static_cast<std::size_t>(slot)], STATUS_BAR[static_cast<std::size_t>(slot)]);
        }
    }

    // #27's retype
    void CheckRetype()
    {
        const auto retype = Read("  - room: Room100\n"
                                 "    do: [{retype: {slots: [2], type: 0x0F, graphic: 0x4F, palette: 3, height: 0x0B, rotation_and_size: 0xC8}}]\n");
        {
            // Spawned on the room's line, as the stock racers (room 665) are: drawn on line 3
            RoomGraphics room = MakeRoom();
            room.entities[2].palette = 0;
            Session s(retype, std::move(room));
            CheckLine3(s.session, s.Entity(2));
        }
        Session s(retype);
        const RoomEntities::Entity& e = s.Entity(2);
        CHECK(e.drawable);
        CHECK_EQ(e.sprite, CHICKEN_SPRITE);
        CHECK(e.sheet == s.fixture.chicken);
        CHECK_EQ(e.size, 8);
        CHECK_EQ(e.height, 0x0B);
        // Its pose and animation flags as it spawned: no refresh for the facing NW
        CHECK_EQ(e.pose.animation, 0u);
        CHECK(!e.pose.hflip);
        CHECK(e.position.facing == Facing::NORTH_WEST);
        CHECK_EQ(e.animation_flags, CRATE_ANIM_FLAGS);
        // Its colours: the chicken's, on line 3 (the status bar's high slots), not line 1's
        CheckLine3(s.session, e);
        CHECK(!(s.Entity(1).palette == e.palette));
        // Its body: the record's size, height and graphic
        CHECK_EQ(s.Body(2).size, 8);
        CHECK_EQ(s.Body(2).height, 0x0B);
        CHECK_EQ(s.Body(2).graphic, CHICKEN_SPRITE);
        // Its stats its spawn type's (GetEnemyStats ran in InitialiseSprites): the crate's attack,
        // not the chicken's invincibility
        CHECK_EQ(s.Body(2).attack_strength, CRATE_ATTACK << 8);
        CHECK(!(s.Body(2).combat_flags & SpriteBody::CF_INVINCIBLE));
        CHECK(s.session.GetRoomActionLoad().after.at(2).layout_dirty);
        // Its behaviours follow the new type; its Init* the old
        CHECK_EQ(s.session.GetBehaviours().GetEntities().at(2).type, CHICKEN_TYPE);
        CHECK_EQ(s.session.GetBehaviours().GetEntities().at(2).spawn.graphic, CRATE_SPRITE);
        CHECK_EQ(s.Entity(2).type, CRATE_TYPE);
    }

    // A facing on an ambush sprite: _initAmbush (loadroomsprites.asm:303-307) writes CombatFlags $40
    // after InitialiseSprites' GetEnemyStats, so a mimic whose type's health is $FF is no longer
    // invincible; its attack is still its type's
    void CheckAmbushFacing()
    {
        const auto mimic_room = []
        {
            RoomGraphics room = MakeRoom();
            room.entities[1].type = MIMIC_TYPE;
            return room;
        };
        Session faced(Read("  - room: Room100\n    do: [{set: {entity: {slot: 1, facing: SW}}}]\n"), mimic_room());
        CHECK(!(faced.session.GetRoomActionLoad().after.at(1).combat & SpriteBody::CF_INVINCIBLE));
        CHECK(!(faced.Body(1).combat_flags & SpriteBody::CF_INVINCIBLE));
        CHECK_EQ(faced.Body(1).attack_strength, MIMIC_ATTACK << 8);
        CHECK_EQ(faced.Entity(1).pose.animation, 0x18u);
        // Not faced: as GetEnemyStats left it
        Session spawned(Read("  - room: Room100\n    do: [{set: {entity: {slot: 0, facing: SW}}}]\n"), mimic_room());
        CHECK(spawned.Body(1).combat_flags & SpriteBody::CF_INVINCIBLE);
        CHECK_EQ(spawned.Body(1).attack_strength, MIMIC_ATTACK << 8);
    }

    // What the load read; none without room actions
    void CheckInputs()
    {
        RoomGraphics room = MakeRoom();
        room.info.has_warp_tree = true;
        Session s(Read("  - original_room: Room630\n    do: [{hide: [4]}]\n"), std::move(room));
        const auto& load = s.session.GetRoomActionLoad();
        CHECK(load.ran);
        CHECK_EQ(load.inputs.room, ROOM);
        CHECK_EQ(load.inputs.original_room, 630);
        CHECK_EQ(load.inputs.music, TRACK);
        CHECK(load.inputs.has_warp_tree);
        CHECK(load.flags.has_value());
        CHECK_EQ(load.spawned.size(), 5u);
        CHECK(load.spawned.at(4).parked == SpriteBody::Parked::NO);
        CHECK(load.after.at(4).parked == SpriteBody::Parked::XY);
        CHECK(s.Body(4).parked == SpriteBody::Parked::XY);
        CHECK_EQ(load.report.run.size(), 1u);
        Session none(nullptr);
        CHECK(!none.session.GetRoomActionLoad().ran);
        CHECK(none.Body(4).parked == SpriteBody::Parked::NO);
    }

    // A debug load logs the flags the room actions changed
    void CheckDebugLog()
    {
        const auto list = Read("  - room: Room100\n    do: [{set_flag: 0x0B3}, {clear_flag: 0x14B}, {clear_flag: 0x14C}]\n");
        const auto count = [](const std::vector<std::string>& logged)
        {
            int n = 0;
            for (const std::string& message : logged)
            {
                n += message.find("flag 0x") != std::string::npos;
            }
            return n;
        };
        for (const RoomSession::EnterMode mode : {RoomSession::EnterMode::DEBUG, RoomSession::EnterMode::DEBUG_RELOAD})
        {
            Session s(list, MakeRoom(), mode);
            CHECK(s.state->flags.IsSet(0x0B3));
            // 0x14B and 0x14C were clear: only the set is a change
            CHECK_EQ(count(s.fixture.logged), 1);
            CHECK_EQ(s.session.GetRoomActionLoad().report.flag_changes.size(), 1u);
        }
        Session game(list);
        CHECK(game.state->flags.IsSet(0x0B3));
        CHECK_EQ(count(game.fixture.logged), 0);
        // A chain that stops (an action the reader refuses): what it did before is still logged
        auto stops = std::make_shared<RoomAct::RoomActionList>(*Read("  - room: Room100\n    do: [{set_flag: 0x0B3}]\n"));
        Cond::Action sound;
        sound.kind = Cond::Action::Kind::SOUND;
        stops->entries[0].body.push_back(sound);
        Session stopped(stops, MakeRoom(), RoomSession::EnterMode::DEBUG);
        CHECK(stopped.state->flags.IsSet(0x0B3));
        CHECK_EQ(count(stopped.fixture.logged), 1);
        CHECK_EQ(stopped.session.GetRoomActionLoad().report.flag_changes.size(), 1u);
        CHECK(std::any_of(stopped.fixture.logged.begin(), stopped.fixture.logged.end(),
                          [](const std::string& m) { return m.find("room actions stopped") != std::string::npos; }));
    }
}

int main()
{
    for (const auto& [name, check] : {std::pair{"CheckOrder", &CheckOrder}, std::pair{"CheckWrites", &CheckWrites},
                                      std::pair{"CheckRetype", &CheckRetype}, std::pair{"CheckAmbushFacing", &CheckAmbushFacing},
                                      std::pair{"CheckInputs", &CheckInputs},
                                      std::pair{"CheckDebugLog", &CheckDebugLog}})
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
    std::printf("room_action_load_test: %d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
