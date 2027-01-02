// player_actions_test: the action button (PlayerActions, RoomSession's :31 and ACTION step) on
// hand-made rooms, needing no ROM or archive (the rules are the US release's values, as fixtures):
// - the probe in front of the player (_interactScanInit and the scan loops, playeractions.asm:
//   468-496): each facing's sides and steps, the reach, the inset edge, the strict z overlap, the
//   lowest z with ties to the later sprite, the last match, and the $FF low byte read as none;
// - the latch (g_SwordButtonMask) and the masks on the frame's pad: A held, let go and pressed
//   again; the pad's and the playback's masks;
// - the pick-up (CheckPickUpEntity's grab: the head, the saved behaviour, the sound), unless
//   locked; the carry's phases (the grab, the lift, the hold, the poses, the jump and the menu
//   refused until held), the put-down (a cell forward, its ground, the sound, refused where it
//   can't go), the throw (armed in the air, dropped or aimed, released, the crate's behaviour back
//   once it settles; refused with no headroom, FIX_COLL_2); an item lifted outside a shop
//   (GainItem: found, full, the intro; the game stopped inside UpdateEntities and resumed at the
//   next entity) and in a shop's room (logged);
// - the chests: each kind's frames (the lid's Sleeps, the textbox, the text, RestoreBGM's wait, the
//   flush and the close), the gold before the text and the Life Stock's gains after it with no
//   sold flag, a bag full at exactly the full count, the empty chest, an opened one passed over,
//   the room that never marks one opened and the room that closes them again as it loads;
// - talking: the turn, its frame and the turn back, the placeholder text with the speaker and the
//   voice of the first talkable with the slot, the counter crossed (0, 1, 2 and 5 cells), refused
//   in the air, the last match, hidden ones passed over, a no-rotate one, a room with no
//   characters (no text);
// - the wall signs: every floor type and facing against the code's table; read through the session
//   (the slot's character, no turn or frame for one, the talker in front untouched), the wrong
//   facing talking to the talker in front, a slot past the characters silent;
// - the sword: the swing's frames, poses and sound facing each way, the meter spent and primed;
//   the wall check's clink from frame 5 to the last, each facing, and none from behind; the pad
//   masked on the ground only, not under the playback; a ladder freezing the swing; a room's load
//   leaving it to go on; cursed or attack-locked, no swing; the meter's rates, its full, the
//   statue's timer and the cost;
// - the wholesaler's cutscenes (Cutscene240's welcome, Cutscene241's farewell or steal) started by an
//   entity's StartLoCutscene: the shop's event and its frames, the caller on after them, the farewell's
//   FlushDMACopyQueue frame, the steal by Player_Action+1's carry bits, DoorSW played after the box; a
//   failed gate, an event the CSAs haven't, a talk's (refused before it runs; a fault at run time), the
//   room left mid-text.
#include "Check.h"
#include "PlaybackFixture.h"

#include "HeadlessText.h"
#include "Player.h"
#include "PlayerActions.h"
#include "RoomSession.h"
#include "script/ScriptLibrary.h"
#include "state/GameRules.h"

#include <landstalker/cutscenes/Cutscenes.h>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
    constexpr uint16_t ROOM = 1;
    const RoomMusic MUSIC{{0x25}, 0x1D};
    constexpr uint8_t CRATE_TYPE = 1;
    constexpr uint8_t CRATE_SPRITE = 1;
    constexpr uint8_t TALKER_TYPE = 2;
    constexpr uint8_t TALKER_SPRITE = 2;
    constexpr uint8_t CHEST_TYPE = 18;
    constexpr uint8_t CHEST_SPRITE = 0x24;
    constexpr uint8_t TALKER_SFX = 0x77;
    constexpr uint16_t FLOOR_COUNTER = 0x000E;
    constexpr uint16_t ITEM5_PRICE = 20;

    ActionRules MakeRules()
    {
        ActionRules rules;
        rules.probe.steps = {-1, 1, 1, -1};
        rules.probe.inset = 3;
        rules.probe.reach = 2;
        rules.probe.talk_reach = 4;
        rules.talk.counter_floor = 0x0E;
        rules.talk.pose_ne_nw = 0;
        rules.talk.pose_se_sw = 4;
        rules.chest.graphic = CHEST_SPRITE;
        rules.chest.opened = 0xFF;
        rules.chest.empty = 0x3F;
        rules.chest.life_stock = 0x3E;
        rules.chest.max_health_gain = 0x100;
        rules.chest.health_gain = 0x100;
        rules.chest.gold_first = 0x3A;
        rules.chest.gold_amounts = {5, 20, 50, 200};
        rules.chest.full_count = 9;
        rules.chest.jingle = 5;
        rules.chest.never_marked_room = 0x188;
        rules.chest.refill_room = 0x291;
        rules.chest_strings.found = 0x11;
        rules.chest_strings.full = 0x12;
        rules.chest_strings.empty = 0x14;
        rules.chest_strings.gold = 0x15;
        rules.chest_lid.open = {1, 2};
        rules.chest_lid.opened = 3;
        rules.chest_lid.empty = {4, 3};
        rules.chest_lid.close = {1, 0};
        rules.chest_lid.step_wait = 4;
        rules.chest_lid.open_height = 0x18;
        rules.chest_lid.open_raise = 8;
        rules.chest_lid.empty_height = 0x18;
        rules.chest_lid.empty_raise = 8;
        rules.chest_lid.close_height = 0x10;
        rules.chest_lid.close_lower = 8;
        rules.text.waits_for_block_copies = true;
        rules.signs.first = {0x11, 0x1E};
        rules.signs.split = {0x15, 0x22};
        rules.signs.last = {0x18, 0x25};
        rules.signs.base = {0x01, 0x22};
        rules.signs.slot_mask = 3;
        rules.signs.offset = 4;
        rules.signs.facing = 0xC0;
        rules.sword.start = 1;
        rules.sword.attack2 = 5;
        rules.sword.attack3 = 0x0A;
        rules.sword.attack4 = 0x0F;
        rules.sword.end = 0x14;
        rules.sword.wall_reach = 0x10;
        rules.sword.swing_sound = 0x51;
        rules.sword.clink_sound = 0x52;
        rules.sword.cost = 0x6400;
        rules.sword.prime_at = 0x3200;
        rules.sword.primes = {1, 4, 3};
        rules.sword.prime_default = 2;
        rules.sword_charge.statue_rate = 0xA00;
        rules.sword_charge.rings = {0x10, 0x0F};
        rules.sword_charge.ring_rates = {0x60, 0x40};
        rules.sword_charge.base_rate = 0x20;
        rules.sword_pose.away = 14;
        rules.sword_pose.towards = 15;
        rules.sword_pose.frames = {1, 2, 3};
        rules.carry.start = 1;
        rules.carry.grab = 2;
        rules.carry.lift = 8;
        rules.carry.lift_height = 0x18;
        rules.carry.carried = 0x10;
        rules.carry.hold = 0x18;
        rules.carry.held = 0x17;
        rules.carry.release = 0x1E;
        rules.carry.end = 0x26;
        rules.carry.grab_sound = 0x5D;
        rules.carry.drop_sound = 0x63;
        rules.carry.throw_sound = 0x56;
        rules.carry.silent_flag = 0x13B;
        rules.carry.put_down_step = 0x10;
        rules.carry.put_down_raise = 1;
        rules.carry.delay = 0xFF;
        rules.carry.checks_headroom = true;
        rules.carry.throw_raise = 0x20;
        rules.carry.keeps_facing_graphic = 0x61;
        rules.carry_commands = {0x10, 0x16, 0x2E, 0x2F, 0x32, 0x55};
        rules.thrown.speeds = {8, 4, 4, 4, 4, 4, 4, 4, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1,
                               1, 1, 1, 8, 8, 8, 8, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
                               2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1};
        rules.thrown.aimed = 0x17;
        rules.thrown.ride = 3;
        rules.thrown.aimed_ride_end = 0x1A;
        rules.thrown.drop_settle = 9;
        rules.thrown.drop_end = 0x17;
        rules.thrown.aimed_settle = 0x20;
        rules.thrown.aimed_end = 0x39;
        rules.thrown.block_sound = 0x4B;
        rules.thrown.break_graphic = 0x59;
        rules.item.pose = 0xC0;
        rules.item.consumed_head = 0x10;
        rules.item.counter_floor = 0x0E;
        rules.special_animation = {0x6E, 2, 0x0A, 1, 0x14, 2, 0x0C, 0x1E};
        rules.gain_item.full = 0x12;
        rules.gain_item.intro = std::array<uint16_t, 2>{0x17, 0x18};
        rules.gain_item.found = 0x11;
        rules.gain_item.got = 0x13;
        rules.gain_item.intro_flag = 0x13B;
        rules.gain_item.intro_sleep = 0x77;
        rules.gain_item.jingle = 5;
        rules.shop.door_events = true;
        rules.shop.stairs_farewell_room = 0x295;
        rules.shop.steal_pose = 0xC0;
        rules.shop.lifestock = 0x3E;
        rules.shop.price_shift = 4;
        rules.shop.item_mask = 0x3F;
        return rules;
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
        physics.arrival = {8, 0x10, 1, 7};
        return physics;
    }

    std::shared_ptr<GameState> MakeState()
    {
        GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100};
        auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 9; });
        state->health = 0x300;
        state->max_health = 0x400;
        state->original_room = ROOM;
        return state;
    }

    RoomGraphics MakeRoom(uint16_t index)
    {
        RoomGraphics room;
        room.info.index = room.info.original = index;
        room.info.name = "Room" + std::to_string(index);
        room.info.music = 0x25;
        room.map.heightmap_width = room.map.heightmap_height = 9;
        room.map.heightmap.assign(81, 0);
        return room;
    }

    void SetCell(RoomGraphics& room, int x, int y, uint16_t word)
    {
        room.map.heightmap[static_cast<std::size_t>(y - 12) * 9 + (x - 12)] = word;
    }

    struct Fixture
    {
        std::vector<std::string> log;
        std::map<uint16_t, std::vector<uint16_t>> characters;
        std::map<uint16_t, ShopRecord> shops;
    };

    RoomEntities::Data MakeEntityData(Fixture& fixture)
    {
        auto types = std::make_shared<EntityTypes>();
        (*types)[CRATE_TYPE] = EntityType{"Crate", CRATE_SPRITE, {}, {}, 0, {}, {}};
        (*types)[TALKER_TYPE] = EntityType{"Talker", TALKER_SPRITE, {}, {}, TALKER_SFX, {}, {}};
        (*types)[CHEST_TYPE] = EntityType{"Chest", CHEST_SPRITE, {}, {}, 0, {}, {}};
        // An item (first_item_type + 5), drawn with the item sprite, 9 at most
        (*types)[0xC5] = EntityType{"Item5", 3, {}, {}, 0, EntityType::ItemProperties{0, 0, 9, ITEM5_PRICE}, {}};
        (*types)[0xC0 + 0x3E] = EntityType{"LifeStock", 3, {}, {}, 0, EntityType::ItemProperties{0, 0, 1, 0x258}, {}};
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->first_item_type = 0xC0;
        rules->item_sprite = 3;
        rules->chest_sprite = CHEST_SPRITE;
        rules->chest_opened_frame = 3;
        rules->chest_opened_size = 8;
        rules->chest_opened_height = 0x18;
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = 16;
        sheet->origin_x = sheet->origin_y = 8;
        sheet->frames = std::vector<std::vector<uint8_t>>(5, std::vector<uint8_t>(256, 1));
        sheet->animations.assign(8, {0, 1, 2, 3, 4});
        sheet->animation_flags = SpriteSheet::ANIM_ONE_IDLE_FRAME;
        BehaviourProgram::Commands commands;
        commands[0] = BehaviourProgram::Command{"Pause", 2, 0};
        // The carry's commands, at their bytes (BHV_*): script 1 is an item's (Item); script 2 a
        // long pause (a count to read)
        commands[0x10] = BehaviourProgram::Command{"ThrownObject", 2, 0};
        commands[0x16] = BehaviourProgram::Command{"PutDownObject", 2, 0};
        commands[0x2E] = BehaviourProgram::Command{"Item", 1, 0};
        commands[0x2F] = BehaviourProgram::Command{"ThrownItem", 2, 0};
        commands[0x32] = BehaviourProgram::Command{"PutDownItem", 2, 0};
        commands[0x55] = BehaviourProgram::Command{"SpecialAnimation", 2, 0};
        RoomEntities::Data data;
        data.behaviours = std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram({2, 1, 2}, {0, 0, 0x2E, 0, 0xF0}, commands), {}, {}});
        data.types = types;
        data.rules = rules;
        data.sheets = [sheet](uint8_t) { return sheet; };
        data.log = [&fixture](const std::string& line) { fixture.log.push_back(line); };
        data.actions = std::make_shared<const ActionRules>(MakeRules());
        data.room_characters = [&fixture](uint16_t room) -> std::optional<std::vector<uint16_t>> {
            const auto found = fixture.characters.find(room);
            return found == fixture.characters.end() ? std::nullopt : std::optional(found->second);
        };
        data.room_shop = [&fixture](uint16_t room) -> std::optional<ShopRecord> {
            const auto found = fixture.shops.find(room);
            return found == fixture.shops.end() ? std::nullopt : std::optional(found->second);
        };
        return data;
    }

    RoomEntity Placed(uint8_t type, int x, int y, Facing facing = Facing::SOUTH_WEST)
    {
        RoomEntity entity;
        entity.type = type;
        entity.position = EntityPosition{x, y, 8, 8, 0, facing};
        entity.no_pickup = type != CRATE_TYPE;
        entity.has_dialogue = type == TALKER_TYPE;
        return entity;
    }

    RoomEntity Chest(int x, int y, uint8_t index, uint8_t contents)
    {
        RoomEntity chest = Placed(CHEST_TYPE, x, y);
        chest.chest_index = index;
        chest.chest_found = contents;
        return chest;
    }

    struct Run
    {
        Fixture fixture;
        std::shared_ptr<GameState> state = MakeState();
        HeadlessText text;
        TestMusicClock clock;
        std::unique_ptr<RoomSession> session;

        Run(RoomGraphics room, Facing facing, int prompt_frames = 3, int music_frames = 2, EntityPosition at = {16, 16, 8, 8, 0},
            RoomTransitions transitions = {})
            : text(prompt_frames), clock(music_frames)
        {
            session = std::make_unique<RoomSession>([](uint16_t index) { return MakeRoom(index); }, MakePhysics(), MakeInputPlayback(), MUSIC,
                                                    MakeEntityData(fixture), state, std::move(transitions));
            session->SetTextHost(&text);
            session->SetMusicClock(&clock);
            at.facing = facing;
            const uint16_t index = room.info.index;
            state->original_room = index;
            fixture.characters[index] = {300, 301, 302};
            session->Enter(std::move(room), at);
        }
        // Ticks until the game runs again (the action over), with pad held; the frames it took
        int RunAction(const Joypad& pad, int limit = 400)
        {
            int frames = 0;
            session->OnTick(pad);
            ++frames;
            while (session->IsMidFrame() && frames < limit)
            {
                session->OnTick(pad);
                ++frames;
            }
            return frames;
        }
    };

    Joypad A()
    {
        Joypad pad;
        pad.a = true;
        return pad;
    }

    // --- The probe on its own ---

    SpriteBody Body(int cx, int cy, int z = 0, int size = 8, int height = 16, uint8_t facing = 0)
    {
        SpriteBody body;
        body.size = static_cast<uint8_t>(size);
        body.height = static_cast<uint8_t>(height);
        body.box.z = static_cast<uint16_t>(z);
        body.facing = facing;
        body.graphic = 1; // (Not CollisionRules{}'s flat-top sprite, 0)
        CalcSpriteHitbox(body, cx >> 4, cy >> 4, cx & 15, cy & 15, [](int, int) { return uint16_t{0}; }, CollisionRules{});
        body.centre_x = static_cast<uint16_t>(cx);
        body.centre_y = static_cast<uint16_t>(cy);
        return body;
    }

    void TestProbe()
    {
        const ActionRules rules = MakeRules();
        const auto all = [](const SpriteBody&) { return true; };
        constexpr int C = 0x108; // the player's centre, x and y
        const int dx[4] = {0, 1, 0, -1}, dy[4] = {-1, 0, 1, 0};
        for (int facing = 0; facing < 4; ++facing)
        {
            // The target's centre this far from the player's: 15 and 16 are in reach (its facing
            // side at the first and second step), 17 is not; talk reaches 18
            for (int distance = 13; distance <= 20; ++distance)
            {
                SpriteList bodies{Body(C, C, 0, 8, 31, static_cast<uint8_t>(facing << 6)),
                                  Body(C + dx[facing] * distance, C + dy[facing] * distance)};
                const int chest = PlayerActions::Probe(bodies, rules.probe, rules.probe.reach, PlayerActions::Choose::LOWEST_Z, all);
                const int talk = PlayerActions::Probe(bodies, rules.probe, rules.probe.talk_reach, PlayerActions::Choose::LAST, all);
                CHECK_MSG((chest == 1) == (distance == 15 || distance == 16),
                          "facing " + std::to_string(facing) + ", distance " + std::to_string(distance) + ": the chest's reach");
                CHECK_MSG((talk == 1) == (distance >= 15 && distance <= 18),
                          "facing " + std::to_string(facing) + ", distance " + std::to_string(distance) + ": the talk's reach");
            }
            // Sideways: overlapping the player's range inset by 3 on both sides (boxes 15 wide:
            // offsets up to 15 - 3 = 12 overlap, 13 doesn't)
            for (int side = -14; side <= 14; ++side)
            {
                SpriteList bodies{Body(C, C, 0, 8, 31, static_cast<uint8_t>(facing << 6)),
                                  Body(C + dx[facing] * 16 + dy[facing] * side, C + dy[facing] * 16 + dx[facing] * side)};
                const int found = PlayerActions::Probe(bodies, rules.probe, rules.probe.reach, PlayerActions::Choose::LOWEST_Z, all);
                CHECK_MSG((found == 1) == (side >= -11 && side <= 11),
                          "facing " + std::to_string(facing) + ", lateral " + std::to_string(side) + ": the inset");
            }
        }
        // z: strictly overlapping (the player 0-30): a target whose z is the player's top is out (and
        // one whose top is the player's z, which a target 16 high can't be from z 0 up)
        for (int z = -20; z <= 40; ++z)
        {
            SpriteBody target = Body(C, C - 16, 0, 8, 16);
            target.box.z = static_cast<uint16_t>(z);
            target.box.z_end = static_cast<uint16_t>(z + 15);
            SpriteList bodies{Body(C, C, 0, 8, 31), target};
            const int found = PlayerActions::Probe(bodies, rules.probe, rules.probe.reach, PlayerActions::Choose::LOWEST_Z, all);
            // (Unsigned words: a z below 0 is a z above everything, so out too)
            CHECK_MSG((found == 1) == (z >= 0 && z < 30), "z " + std::to_string(z) + ": strictly overlapping");
        }
        // A target whose top is the player's z is out; one a unit higher is in
        for (const int height : {17, 18})
        {
            SpriteList bodies{Body(C, C, 16, 8, 31), Body(C, C - 16, 0, 8, height)};
            const int found = PlayerActions::Probe(bodies, rules.probe, rules.probe.reach, PlayerActions::Choose::LOWEST_Z, all);
            CHECK_EQ(found, height == 17 ? -1 : 1);
        }
        // Two in reach: the lowest z, a tie to the later; the talk's the last
        {
            SpriteList bodies{Body(C, C, 0, 8, 31), Body(C, C - 16, 4), Body(C, C - 15, 2), Body(C, C - 16, 2)};
            CHECK_EQ(PlayerActions::Probe(bodies, rules.probe, 2, PlayerActions::Choose::LOWEST_Z, all), 3);
            CHECK_EQ(PlayerActions::Probe(bodies, rules.probe, 4, PlayerActions::Choose::LAST, all), 3);
            bodies[3].box.z = 6;
            CHECK_EQ(PlayerActions::Probe(bodies, rules.probe, 2, PlayerActions::Choose::LOWEST_Z, all), 2);
            CHECK_EQ(PlayerActions::Probe(bodies, rules.probe, 4, PlayerActions::Choose::LAST, all), 3);
        }
        // The lowest z's low byte $FF reads as none (cmpi.b #$FF,d6)
        {
            SpriteBody target = Body(C, C - 16, 0, 8, 16);
            target.box.z = 0xFF;
            target.box.z_end = 0x120;
            SpriteBody player = Body(C, C, 0, 8, 31);
            player.box.z = 0xF0;
            player.box.z_end = 0x110;
            SpriteList bodies{player, target};
            CHECK_EQ(PlayerActions::Probe(bodies, rules.probe, 2, PlayerActions::Choose::LOWEST_Z, all), -1);
            CHECK_EQ(PlayerActions::Probe(bodies, rules.probe, 4, PlayerActions::Choose::LAST, all), 1);
        }
        // No cap on the sprites scanned: the 40th body is found
        {
            SpriteList bodies{Body(C, C, 0, 8, 31)};
            for (int i = 0; i < 39; ++i)
            {
                bodies.push_back(Body(0x400, 0x400));
            }
            bodies.push_back(Body(C, C - 16));
            CHECK_EQ(PlayerActions::Probe(bodies, rules.probe, 2, PlayerActions::Choose::LOWEST_Z, all), 40);
        }
    }

    // --- Through RoomSession ---

    void TestLatch()
    {
        Run run(MakeRoom(ROOM), Facing::NORTH_EAST);
        const auto mask = [&] { return run.session->GetActions().SwordButtonMask(); };
        const auto swing = [&] { return run.session->GetActions().SwingFrame(); };
        // A pressed: nothing to act on, a swing, latched; held: the latch keeps the buttons held
        // ($40: and.b), the swing steps on (_swingAdvance: no new one); let go: 0; pressed again
        // during the swing: still no new one (g_SwordSwingFrame first); after it, $60 again
        run.session->OnTick(A());
        CHECK_EQ(mask(), 0x60);
        CHECK_EQ(swing(), 1);
        for (int i = 0; i < 9; ++i)
        {
            run.session->OnTick(A());
            CHECK_EQ(mask(), 0x40);
        }
        CHECK_EQ(swing(), 10);
        run.session->OnTick({});
        CHECK_EQ(mask(), 0);
        run.session->OnTick(A());
        CHECK_EQ(mask(), 0);
        CHECK_EQ(swing(), 12);
        while (swing() != 0)
        {
            run.session->OnTick({});
        }
        run.session->OnTick(A());
        CHECK_EQ(mask(), 0x60);
        CHECK_EQ(swing(), 1);
        // The swing's eat of the other buttons (andi.b #CTRLBF_AC): a direction held with the
        // press doesn't walk on that frame, nor through the swing on the ground (_swingTail)
        while (swing() != 0)
        {
            run.session->OnTick({});
        }
        run.session->OnTick({});
        Joypad walk = A();
        walk.up = true;
        const auto at = [&] {
            const EntityPosition p = run.session->GetPlayer().GetPosition();
            return std::pair{p.x * 16 + p.sub_x, p.y * 16 + p.sub_y};
        };
        const auto before = at();
        for (int i = 0; i < 20; ++i)
        {
            run.session->OnTick(walk);
            CHECK_EQ(run.session->GetPlayer().GetControls(), 0x40);
        }
        CHECK(at() == before);
        CHECK_EQ(swing(), 0);
        // Over: the direction is the walk's again (the latch's A no longer eats it)
        run.session->OnTick(walk);
        CHECK(run.session->GetPlayer().GetControls() != 0x40);
        for (int i = 0; i < 3; ++i)
        {
            run.session->OnTick(walk);
        }
        CHECK(at() != before);
    }

    // The pad's masks under the controller playback (g_ControllerPlayback non-zero): the swing's
    // andi.b #CTRLBF_AC is skipped (EatAC's tst.w), the pick-up's clr.b isn't
    void TestPlaybackMasks()
    {
        for (const bool crate : {false, true})
        {
            RoomGraphics room = MakeRoom(ROOM);
            if (crate)
            {
                room.entities.push_back(Placed(CRATE_TYPE, 16, 15));
            }
            Run run(std::move(room), Facing::NORTH_EAST);
            run.session->OnTick({});
            run.session->GetPlayback().SetWord(0x41FE, {}); // A and up played
            run.session->OnTick({});
            CHECK_MSG(run.session->GetPlayer().IsPlaybackActive(), "the playback runs");
            CHECK_EQ(run.session->GetActions().SwordButtonMask(), 0x60);
            CHECK_EQ(run.session->GetPlayer().GetControls(), crate ? 0 : 0x41);
        }
    }

    // --- The carry (CheckPickUpEntity's grab, _carryUpdate, the carried objects' commands) ---

    constexpr uint8_t ITEM_ID = 5;
    constexpr uint16_t ITEM_TYPE = 0xC0 + ITEM_ID; // first_item_type + the item
    constexpr uint16_t ITEM_BEHAVIOUR = 1;          // The fixture's script 1: Item

    Joypad Up(Joypad pad = {})
    {
        pad.up = true;
        return pad;
    }

    Joypad Right(Joypad pad = {})
    {
        pad.right = true;
        return pad;
    }

    RoomEntity Item(int x, int y)
    {
        RoomEntity item = Placed(static_cast<uint8_t>(ITEM_TYPE & 0xFF), x, y);
        item.type = ITEM_TYPE;
        item.behaviour = ITEM_BEHAVIOUR;
        item.no_pickup = false;
        return item;
    }

    uint8_t Param(const RoomSession& session, std::size_t body)
    {
        return static_cast<uint8_t>(session.GetBodies()[body].behaviour_param >> 8);
    }

    bool Played(const RoomSession& session, uint8_t sound)
    {
        const auto& sounds = session.GetEvents().sounds;
        return std::find(sounds.begin(), sounds.end(), sound) != sounds.end();
    }

    // A crate (or what's given) in front of the player, facing north-east, picked up: the session
    // one frame after the grab's
    struct CarryRun : Run
    {
        explicit CarryRun(RoomGraphics room) : Run(std::move(room), Facing::NORTH_EAST)
        {
            session->OnTick({});
            session->OnTick(Up(A()));
        }
        uint8_t Phase() const { return session->GetActions().CarryPhase(); }
        uint16_t Head() const { return session->GetPlayer().GetState().head; }
        uint16_t CarryBits() const { return session->GetPlayer().GetState().action & 0x00C0; }
        const SpriteBody& Object(std::size_t body = 1) const { return session->GetBodies()[body]; }
        // Ticks with nothing pressed until the phase is phase (or limit frames)
        void Until(uint8_t phase, int limit = 64)
        {
            for (int k = 0; k < limit && Phase() != phase; ++k)
            {
                session->OnTick({});
            }
        }
    };

    // CheckPickUpEntity's _puGrab: the carry's first phase, the crate carried (its body), the
    // player's head raised by its height, its behaviour saved, the pad cleared, the latch, the
    // grab's sound; locked, nothing
    void TestPickUp()
    {
        for (const bool locked : {false, true})
        {
            RoomGraphics room = MakeRoom(ROOM);
            room.entities.push_back(Placed(CRATE_TYPE, 16, 15));
            Run run(std::move(room), Facing::NORTH_EAST);
            run.state->transient.pickup_locked = locked;
            run.session->OnTick({});
            const uint16_t head = run.session->GetPlayer().GetState().head;
            const uint8_t height = run.session->GetBodies()[1].height;
            const BehaviourState before = run.session->GetBehaviours().GetEntities()[0].state;
            const uint8_t speed = run.session->GetBodies()[1].speed;
            run.session->OnTick(Up(A()));
            const PlayerActions& actions = run.session->GetActions();
            CHECK_EQ(actions.SwordButtonMask(), 0x60);
            CHECK_EQ(run.session->GetPlayer().GetControls(), locked ? 0x40 : 0);
            CHECK(!run.session->IsMidFrame());
            CHECK_EQ(actions.CarryPhase(), locked ? 0 : 1);
            CHECK(actions.Carried() == (locked ? std::nullopt : std::optional<int>(1)));
            CHECK_EQ(run.session->GetPlayer().GetState().head, locked ? head : head + height);
            CHECK_EQ(run.session->GetBodies()[0].box.z_end, locked ? head : head + height);
            CHECK_EQ(Played(*run.session, 0x5D), !locked);
            if (!locked)
            {
                const auto& saved = run.session->GetBehaviours().GetEntities()[0].saved;
                CHECK_EQ(saved.ptr, before.ptr);
                CHECK_EQ(saved.param, before.param);
                CHECK_EQ(saved.cmd, before.cmd);
                CHECK_EQ(saved.speed, speed);
            }
        }
    }

    // _carryUpdate's phases: grabbed at 2, crouching ($40) to 7; lifted lift_height above the
    // feet with gravity off at 8, lifting ($80) to $F; carried from $10 (on the head: its top
    // the head, its z under it), holding ($C0), the phase then held at $17. The pad's A and C
    // eaten below $18, the latch left; the poses PlayerPickUp gives; HandleJump refuses a jump
    // and CheckForMenuOpen the menu between 0 and $17, not at $17
    void TestCarryPhases()
    {
        RoomGraphics room = MakeRoom(ROOM);
        room.entities.push_back(Placed(CRATE_TYPE, 16, 15));
        CarryRun run(std::move(room));
        const uint8_t height = run.Object().height;
        for (uint8_t phase = 2; phase <= 0x17; ++phase)
        {
            // B held from phase 3 to 5: no jump, no latch
            Joypad pad;
            pad.b = phase >= 3 && phase <= 5;
            pad.c = phase == 6; // eaten (the swing's button)
            run.session->OnTick(pad);
            const std::string at = "phase " + std::to_string(phase);
            CHECK_MSG(run.Phase() == phase, at + ": the phase is " + std::to_string(run.Phase()));
            const SpriteBody& object = run.Object();
            const SpritePose& pose = run.session->GetPlayer().GetPose();
            CHECK_MSG(!run.session->GetPlayer().GetState().jumped && !run.session->GetPlayer().GetState().jump_latch, at + ": no jump");
            if (phase < 8)
            {
                CHECK_MSG(run.CarryBits() == 0x40, at + ": crouching");
                CHECK_MSG((object.state_flags & SpriteBody::SF_GRABBED) && !(object.state_flags & SpriteBody::SF_CARRIED), at + ": grabbed");
                CHECK_MSG(pose.animation == 4 && pose.frame == 2 && !pose.hflip, at + ": the crouch's pose");
            }
            else if (phase < 0x10)
            {
                CHECK_MSG(run.CarryBits() == 0x80, at + ": lifting");
                CHECK_MSG(object.box.z == run.session->GetBodies()[0].box.z + 0x18, at + ": lifted");
                CHECK_MSG(object.fall_rate & SpriteBody::FALL_RATE_NO_GRAVITY, at + ": no gravity");
                CHECK_MSG(pose.animation == 4 && pose.frame == 1, at + ": the lift's pose");
            }
            else
            {
                CHECK_MSG(run.CarryBits() == 0xC0, at + ": holding");
                CHECK_MSG((object.state_flags & SpriteBody::SF_CARRIED) && !(object.state_flags & SpriteBody::SF_GRABBED), at + ": carried");
                CHECK_MSG(object.box.z_end == run.Head() && object.box.z == run.Head() - height + 1, at + ": on the head");
                CHECK_MSG(object.centre_x == run.session->GetBodies()[0].centre_x && object.underneath == 0, at + ": over the player");
                CHECK_MSG(pose.animation == 4 && pose.frame == 0, at + ": the hold's pose");
            }
            CHECK_MSG(!run.session->GetActions().SwingFrame(), at + ": no swing");
            CHECK_MSG(run.session->GetPlayer().GetControls() == (pad.c ? 0x20 : 0), at + ": the pad's A and C only (_eatAC)");
            CHECK_MSG(!run.session->CanOpenMenu() == (phase != 0x17), at + ": the menu");
        }
        // Held: the phase stays, nothing eaten; a jump now starts
        run.session->OnTick({});
        CHECK_EQ(run.Phase(), 0x17);
        Joypad b;
        b.b = true;
        run.session->OnTick(b);
        CHECK(run.session->GetPlayer().GetState().jumped);
        CHECK_EQ(run.Phase(), 0x17);
        // Carrying in the air: animations 10 (both bits, its frame the jump's)
        CHECK_EQ(run.session->GetPlayer().GetPose().animation, 10u);
        // Walking with it (on the ground again): 6
        for (int k = 0; k < 40 && (run.session->GetPlayer().GetState().action & 0x30); ++k)
        {
            run.session->OnTick({});
        }
        run.session->OnTick(Up());
        CHECK_EQ(run.session->GetPlayer().GetPose().animation, 6u);
    }

    // _putDown: on the ground, A once the latch is clear puts it a cell forward (put_down_step),
    // raised put_down_raise, the head lowered by its height, gravity on, its ground the next cell's
    // and its FloorHeight that cell's height, the drop's sound (none with the intro's flag); then the
    // phase runs on to end with no throw ($80, $40) and the carry is over. Somewhere it can't go
    // (a floor above it): nothing but the latch, the phase held
    void TestPutDown()
    {
        for (const int mode : {0, 1, 2}) // 0: put down, 1: silent, 2: blocked
        {
            RoomGraphics room = MakeRoom(ROOM);
            room.entities.push_back(Placed(CRATE_TYPE, 16, 15));
            // The cell in front (where the crate stood); blocked, a wall south-east, turned to
            SetCell(room, 16, 15, 0x0003);
            SetCell(room, 17, 16, 0x0F00);
            CarryRun run(std::move(room));
            if (mode == 1)
            {
                run.state->flags.Set(0x13B, true);
            }
            run.Until(0x17);
            if (mode == 2)
            {
                Joypad right;
                right.right = right.down = true;
                run.session->OnTick(right);
                run.session->OnTick({});
                CHECK_EQ(run.session->GetBodies()[0].facing, SpriteBody::FACING_SE);
            }
            const uint16_t head = run.Head();
            const SpriteBody held = run.Object();
            run.session->OnTick(A());
            const std::string what = mode == 0 ? "put down" : mode == 1 ? "silent" : "blocked";
            const SpriteBody& object = run.Object();
            CHECK_EQ(run.session->GetActions().SwordButtonMask(), 0x60);
            if (mode == 2)
            {
                CHECK_MSG(run.Phase() == 0x17, what + ": the phase held");
                CHECK_MSG(run.Head() == head && (object.state_flags & SpriteBody::SF_CARRIED), what + ": still carried");
                CHECK_MSG(object.box.z == held.box.z && object.centre_x == held.centre_x, what + ": back on the head");
                CHECK_MSG(!Played(*run.session, 0x63), what + ": no sound");
                CHECK_MSG(run.session->GetPlayer().GetControls() == 0x40, what + ": the pad not masked");
                continue;
            }
            CHECK_MSG(run.Phase() == 0x18, what + ": the phase on");
            CHECK_MSG(run.Head() == head - held.height, what + ": the head lowered");
            CHECK_MSG(!(object.state_flags & SpriteBody::SF_CARRIED), what + ": not carried");
            CHECK_MSG(!(object.fall_rate & SpriteBody::FALL_RATE_NO_GRAVITY), what + ": gravity on");
            CHECK_MSG(object.centre_y == held.centre_y - 0x10 && object.cell_y == 15, what + ": a cell forward");
            CHECK_MSG(object.ground == 0x0003 && object.floor_height == 0, what + ": the next cell's ground");
            CHECK_MSG(Played(*run.session, 0x63) == (mode == 0), what + ": the drop's sound");
            CHECK_EQ(run.session->GetActions().ThrowBehaviour(), 0);
            for (uint8_t phase = 0x19; phase < 0x26; ++phase)
            {
                run.session->OnTick({});
                CHECK_MSG(run.Phase() == phase && run.CarryBits() == (phase < 0x1F ? 0x80 : 0x40),
                          what + ": phase " + std::to_string(phase));
            }
            run.session->OnTick({});
            CHECK_MSG(run.Phase() == 0 && !run.session->GetActions().Carried(), what + ": over");
            // It stays put down, falling onto its floor (a free sprite again)
            CHECK_MSG(!(run.Object().state_flags & (SpriteBody::SF_CARRIED | SpriteBody::SF_GRABBED)), what + ": free");
        }
    }

    // In the air, A arms a throw (_armThrow: ThrownObject, with a direction held from aimed), the
    // headroom checked first (FIX_COLL_2); released at release: the word, the player's facing, the
    // head lowered in a byte, the throw's sound. The crate flies (EB_ThrownObject) and, settled,
    // takes back the behaviour the grab saved.
    void TestThrow()
    {
        for (const bool aimed : {false, true})
        {
            RoomGraphics room = MakeRoom(ROOM);
            room.entities.push_back(Placed(CRATE_TYPE, 16, 15));
            CarryRun run(std::move(room));
            run.Until(0x17);
            const auto saved = run.session->GetBehaviours().GetEntities()[0].saved;
            Joypad b;
            b.b = true;
            run.session->OnTick(b);
            Joypad press = A();
            press.b = true;
            press.up = aimed;
            run.session->OnTick(press);
            const std::string what = aimed ? "aimed" : "dropped";
            CHECK_MSG(run.Phase() == 0x18, what + ": armed");
            CHECK_MSG(run.session->GetActions().ThrowBehaviour() == (aimed ? 0x1710 : 0x0010), what + ": the throw's word");
            // The head over the feet: the player's height and the crate's, then the player's (the
            // jump moves both)
            const auto above = [&run]() { return run.Head() - run.session->GetBodies()[0].box.z; };
            const int carrying = above();
            const uint8_t height = run.Object().height;
            run.Until(0x1E);
            CHECK_MSG(Played(*run.session, 0x56), what + ": the throw's sound");
            CHECK_MSG(above() == carrying - height, what + ": the head lowered");
            const SpriteBody& object = run.Object();
            CHECK_MSG(!(object.state_flags & SpriteBody::SF_CARRIED), what + ": released");
            CHECK_MSG((object.behaviour_param & 0xFF) == 0x10, what + ": thrown");
            // The flight: its phase counts up; then the saved behaviour is back
            bool restored = false;
            for (int k = 0; k < 80 && !restored; ++k)
            {
                run.session->OnTick({});
                const BehaviourState& state = run.session->GetBehaviours().GetEntities()[0].state;
                restored = state.cmd == saved.cmd && state.ptr == saved.ptr;
            }
            CHECK_MSG(restored, what + ": the crate's behaviour back");
            CHECK_MSG(run.Phase() == 0, what + ": the carry over");
        }
    }

    // FIX_COLL_2's headroom check: in the air under a sprite the raised object would touch (a crate
    // floating over the player, out of reach unraised), A arms nothing: the object back where it
    // was, the phase held, the latch set
    void TestThrowHeadroom()
    {
        RoomGraphics room = MakeRoom(ROOM);
        room.entities.push_back(Placed(CRATE_TYPE, 16, 15));
        RoomEntity ceiling = Placed(CRATE_TYPE, 16, 16);
        ceiling.position.z = 0x48;
        ceiling.no_gravity = true;
        ceiling.no_pickup = true;
        room.entities.push_back(ceiling);
        CarryRun run(std::move(room));
        run.Until(0x17);
        CHECK_EQ(run.Phase(), 0x17);
        Joypad b;
        b.b = true;
        run.session->OnTick(b);
        const uint16_t z = run.Object().box.z;
        CHECK_MSG(z + 0x20 + run.Object().height > 0x48 && run.Object().box.z_end < 0x48, "the ceiling: in reach raised, not unraised");
        Joypad press = A();
        press.b = true;
        run.session->OnTick(press);
        CHECK_EQ(run.Phase(), 0x17);
        CHECK_EQ(run.session->GetActions().ThrowBehaviour(), 0);
        CHECK_EQ(run.session->GetActions().SwordButtonMask(), 0x60);
        CHECK(run.Object().box.z < z + 0x20);
    }

    // An item lifted outside a shop (EB_Item once the player held it, GainItem): the game stops in
    // UpdateEntities after the item's tick; the jingle, GetItem, the found and got strings,
    // RestoreBGM, the item parked, the head lowered by consumed_head and the carry over, the latch;
    // the entities after it run once it's over. Full: the full string, the item stays carried. The
    // intro: its two strings and the sleep, the item gone but not given.
    void TestGainItem()
    {
        for (const int mode : {0, 1, 2}) // 0: found, 1: full, 2: the intro
        {
            RoomGraphics room = MakeRoom(ROOM);
            // Pausing crates before and after it (their counts read which frames they ran on)
            RoomEntity pauser = Placed(CRATE_TYPE, 18, 18);
            pauser.behaviour = 2;
            room.entities.push_back(pauser);
            room.entities.push_back(Item(16, 15));
            pauser.position.x = pauser.position.y = 13;
            room.entities.push_back(pauser);
            Run run(std::move(room), Facing::NORTH_EAST);
            run.session->OnTick({});
            if (mode == 1)
            {
                run.state->inventory.SetQuantity(ITEM_ID, 9);
            }
            if (mode == 2)
            {
                run.state->flags.Set(0x13B, true);
            }
            const int quantity = run.state->inventory.Quantity(ITEM_ID);
            const uint16_t head = run.session->GetPlayer().GetState().head;
            run.session->OnTick(Up(A()));
            const std::string what = mode == 0 ? "found" : mode == 1 ? "full" : "intro";
            CHECK_MSG(run.session->GetActions().Carried() == std::optional<int>(2), what + ": the item lifted");
            // To the frame it fires: the one after the player's first frame holding ($C0)
            int frames = 0;
            while (!run.session->IsMidFrame() && frames < 40)
            {
                run.session->OnTick({});
                ++frames;
            }
            CHECK_MSG(run.session->IsMidFrame(), what + ": the game stops");
            CHECK_MSG(run.session->GetActions().CarryPhase() == 0x11, what + ": a frame after the hold");
            const uint8_t first = Param(*run.session, 1), last = Param(*run.session, 3);
            std::vector<uint8_t> sounds = run.session->GetEvents().action_sounds;
            int taken = 1;
            while (run.session->IsMidFrame() && taken < 400)
            {
                run.session->OnTick({});
                ++taken;
                const auto& more = run.session->GetEvents().action_sounds;
                sounds.insert(sounds.end(), more.begin(), more.end());
            }
            // The entity before the item ran on the stop's frame, the one after on the frame it's
            // over in, once each
            CHECK_MSG(Param(*run.session, 1) == first, what + ": the entity before ran on the stop's frame only");
            CHECK_MSG(Param(*run.session, 3) == static_cast<uint8_t>(last - 1), what + ": the entity after ran once it was over");
            std::vector<uint16_t> strings;
            for (const TextRequest& text : run.text.printed)
            {
                strings.push_back(text.string_id.value_or(0xFFFF));
                CHECK_MSG(text.item == std::optional<uint16_t>(ITEM_ID) && text.kind == TextRequest::Kind::GAIN_ITEM, what + ": the item's text");
            }
            const SpriteBody& item = run.session->GetBodies()[2];
            CHECK_EQ(run.session->GetActions().SwordButtonMask(), 0x60);
            if (mode == 1)
            {
                CHECK_MSG(strings == std::vector<uint16_t>({0x12}), what + ": the full string");
                CHECK_MSG(sounds.empty(), what + ": no jingle");
                CHECK_MSG(run.state->inventory.Quantity(ITEM_ID) == quantity, what + ": nothing given");
                CHECK_MSG(item.parked == SpriteBody::Parked::NO && run.session->GetActions().Carried(), what + ": still carried");
                continue;
            }
            CHECK_MSG(item.parked == SpriteBody::Parked::XY, what + ": the item parked");
            CHECK_MSG(run.session->GetActions().CarryPhase() == 0 && !run.session->GetActions().Carried(), what + ": the carry over");
            CHECK_MSG(run.session->GetPlayer().GetState().head == head + item.height - 0x10, what + ": the head lowered by $10");
            if (mode == 0)
            {
                CHECK_MSG(strings == std::vector<uint16_t>({0x11, 0x13}), what + ": found and got");
                CHECK_MSG(sounds == std::vector<uint8_t>({5, 0x25}), what + ": the jingle, then the room's music");
                CHECK_MSG(run.state->inventory.Quantity(ITEM_ID) == std::max(quantity, 0) + 1, what + ": given");
            }
            else
            {
                CHECK_MSG(strings == std::vector<uint16_t>({0x17, 0x18}), what + ": the intro's strings");
                CHECK_MSG(sounds.empty(), what + ": no jingle");
                CHECK_MSG(run.state->inventory.Quantity(ITEM_ID) == quantity, what + ": not given");
                // The stop's frame, the box's 3, the two strings' 3 each (HeadlessText's prompt), the
                // sleep's intro_sleep + 1 VBlanks (Sleep(n)), the close's 2
                CHECK_MSG(taken == 1 + 3 + 3 + 3 + (0x77 + 1) + 2, what + ": the sleep: " + std::to_string(taken) + " frames");
            }
        }
    }

    // The Massan shop's record, as the archive has it (ShopScript's first)
    ShopRecord MassanShop()
    {
        ShopRecord shop;
        shop.price_modifier = 0x18;
        shop.lifestock_price_modifier = 0x08;
        shop.on_enter = {ShopAction::Kind::SCRIPT, 1, {}};
        shop.on_leave = {ShopAction::Kind::SCRIPT, 2, {}};
        shop.on_pickup = {ShopAction::Kind::CODE, 0, "ShopPrice_01"};
        shop.on_put_down = {ShopAction::Kind::CODE, 0, "Shop_01"};
        shop.on_steal = {ShopAction::Kind::SCRIPT, 8, {}};
        return shop;
    }

    // In a room whose original has a ShopScript record, the pick-up is RunShopDialogue(+8, +4): the
    // shopkeeper (a talkable sprite with dialogue slot 0, not the first talkable) found, slot 0's
    // character the speaker, its voice; g_ShopItemId the item; the placeholder text (the price,
    // the item's, x the modifier >> 4) stops the game; nothing taken or given, the item carried on.
    // Without the shopkeeper, nothing: the latch set, the item carried.
    void TestShopRoomItem()
    {
        for (const bool keeper : {true, false})
        {
            RoomGraphics room = MakeRoom(ROOM);
            room.entities.push_back(Item(16, 15));
            RoomEntity other = Placed(TALKER_TYPE, 10, 10);
            other.dialogue = 2;
            room.entities.push_back(other);
            if (keeper)
            {
                room.entities.push_back(Placed(TALKER_TYPE, 12, 10));
            }
            Run run(std::move(room), Facing::NORTH_EAST);
            run.fixture.shops[ROOM] = MassanShop();
            run.state->gold = 7;
            const int quantity = run.state->inventory.Quantity(ITEM_ID);
            run.session->OnTick({});
            run.session->OnTick(Up(A()));
            bool stopped = false;
            for (int k = 0; k < 60 && run.text.printed.empty(); ++k)
            {
                run.session->OnTick({});
                stopped = stopped || run.session->IsMidFrame();
            }
            const std::string what = keeper ? "with the shopkeeper" : "without";
            CHECK_MSG(stopped == keeper, what + ": the game stops for the text");
            CHECK_EQ(run.session->GetActions().ShopItem(), ITEM_ID);
            if (keeper)
            {
                CHECK_EQ(run.text.printed.size(), 1u);
                const TextRequest& text = run.text.printed[0];
                CHECK(text.kind == TextRequest::Kind::SHOP);
                CHECK(text.speaker == std::optional<uint16_t>(300));
                CHECK_EQ(text.talk_sfx, TALKER_SFX);
                CHECK(text.item == std::optional<uint16_t>(ITEM_ID));
                CHECK(text.number == std::optional<uint32_t>(ITEM5_PRICE * 0x18 >> 4));
                CHECK_MSG(text.text.rfind("{INSERT_SPEAKER_NAME}OnPickup {INSERT_ITEM_NAME} {INSERT_NUMBER} golds{NEWLINE}"
                                          "Shop 1 (x24/16): code ShopPrice_01", 0) == 0, text.text);
                CHECK_EQ(run.session->GetActions().SpeakerSlot(), 0);
                run.RunAction({});
            }
            else
            {
                CHECK(run.text.printed.empty());
                const bool logged = std::any_of(run.fixture.log.begin(), run.fixture.log.end(), [](const std::string& line) {
                    return line.find("GetSpriteDialogue") != std::string::npos;
                });
                CHECK_MSG(logged, "the missing shopkeeper is logged");
            }
            for (int k = 0; k < 64 && run.session->GetActions().CarryPhase() != 0x17; ++k)
            {
                run.session->OnTick({});
            }
            CHECK_EQ(run.session->GetActions().CarryPhase(), 0x17);
            CHECK(run.session->GetBodies()[1].parked == SpriteBody::Parked::NO);
            CHECK_EQ(run.state->gold, 7);
            CHECK_EQ(run.state->inventory.Quantity(ITEM_ID), quantity);
        }
    }

    // The shop's arithmetic and lookups: GetItemShopSellPrice (muls.w, asr.l #4; Life Stock its own
    // modifier, by the whole id), RunShopSpecialItemScript's first match
    void TestShopPriceAndSpecial()
    {
        ActionRules::Shop rules = MakeRules().shop;
        ShopRecord shop = MassanShop();
        CHECK(PlayerActions::SellPrice(shop, rules, 5, 20) == std::optional<int32_t>(30));
        CHECK(PlayerActions::SellPrice(shop, rules, 0x3E, 0x258) == std::optional<int32_t>(0x258 * 8 >> 4));
        CHECK(PlayerActions::SellPrice(shop, rules, 0x7E, 0x258) == std::optional<int32_t>(0x258 * 0x18 >> 4));
        CHECK(PlayerActions::SellPrice(shop, rules, 5, 0xFFF0) == std::optional<int32_t>(-16 * 0x18 >> 4));
        CHECK(!PlayerActions::SellPrice(shop, rules, 5, std::nullopt));
        shop.special.push_back({7, std::nullopt, {{ShopAction::Kind::CODE, 0, "HandleInnStay"}}, std::nullopt});
        shop.special.push_back({5, std::nullopt, {{ShopAction::Kind::CODE, 0, "GainItem"}}, std::nullopt});
        shop.special.push_back({5, std::nullopt, {{ShopAction::Kind::CODE, 0, "HandleMap"}}, std::nullopt});
        const ShopSpecialItem* found = PlayerActions::FindSpecialItem(shop, 5);
        CHECK(found && found->actions[0].code == "GainItem");
        CHECK(!PlayerActions::FindSpecialItem(shop, 6));
    }

    // The door events' and the steal's dialogue (PlayerActions::RunShopEvent) on a room as the
    // session's: the gates (a parked shopkeeper passed over, a hidden one not), the original room's
    // characters and record; OnSteal's item the stale g_ShopItemId; a special item's GainItem the
    // game's (Room307's); nothing in the state changed by the placeholders
    void TestShopEvents()
    {
        Fixture fixture;
        auto data = MakeEntityData(fixture);
        fixture.characters[0x30] = {5, 6};
        fixture.shops[0x30] = MassanShop();
        PlayerActions actions(PlayerActions::Data{data.actions, data.room_characters, data.types, data.rules, data.room_shop});
        auto state = MakeState();
        state->original_room = 0x30;
        state->gold = 3;
        RoomGraphics graphics = MakeRoom(ROOM);
        graphics.entities.push_back(Placed(TALKER_TYPE, 12, 10));
        graphics.entities.push_back(Placed(TALKER_TYPE, 14, 10));
        SpriteList bodies(3);
        bodies[1].interact = bodies[2].interact = PlayerActions::IF_TALKABLE;
        PlayerActions::Room room;
        room.bodies = &bodies;
        room.graphics = &graphics;
        room.state = state.get();
        room.room = ROOM;
        room.log = [&fixture](const std::string& line) { fixture.log.push_back(line); };
        using Event = PlayerActions::ShopEvent;
        const auto printed = [&actions]() {
            HeadlessText text(1);
            TestMusicClock clock;
            ActionSequence::Frame frame;
            for (int k = 0; k < 100 && actions.Sequence().Step(&text, &clock, Joypad{}, frame); ++k)
            {
            }
            return text.printed;
        };
        // The welcome: the original room's character 0, no item
        CHECK(actions.RunShopEvent(room, Event::ENTER));
        auto texts = printed();
        CHECK_EQ(texts.size(), 1u);
        texts.resize(1);
        CHECK(texts[0].speaker == std::optional<uint16_t>(5));
        CHECK(!texts[0].item);
        CHECK_MSG(texts[0].text == "{INSERT_SPEAKER_NAME}OnEnter{NEWLINE}Shop 48 (x24/16): script $0001{WAIT_FOR_INPUT}", texts[0].text);
        // (xf stage 3) The voice (GetSpeakerSfx): the type Dialogue & $3FF gives, its low byte the
        // body's SpriteType (a swap_appearance's), not the type the room placed (Talker's): here 0,
        // which has none; then Talker's; then a crate's, which has none
        CHECK_EQ(texts[0].talk_sfx, 0);
        for (const auto& [type, sfx] : {std::pair<uint8_t, uint8_t>{TALKER_TYPE, TALKER_SFX}, {CRATE_TYPE, 0}})
        {
            bodies[1].sprite_type = type;
            CHECK(actions.RunShopEvent(room, Event::ENTER));
            texts = printed();
            CHECK(texts.size() == 1 && texts[0].talk_sfx == sfx);
        }
        bodies[1].sprite_type = 0;
        // The first shopkeeper parked ($7F7F): the second; both parked, none
        bodies[1].parked = SpriteBody::Parked::XY;
        CHECK(actions.RunShopEvent(room, Event::LEAVE));
        bodies[2].parked = SpriteBody::Parked::XY;
        CHECK(!actions.RunShopEvent(room, Event::LEAVE));
        // Hidden counts (no SF_HIDDEN test): the hidden one the only one left
        bodies[1].parked = SpriteBody::Parked::NO;
        bodies[1].state_flags |= SpriteBody::SF_HIDDEN;
        CHECK(actions.RunShopEvent(room, Event::LEAVE));
        bodies[2].parked = SpriteBody::Parked::NO;
        // A negative X word (a cutscene's X with bit 7 set, parked) ends the scan there: the
        // shopkeeper after it isn't found (GetSpriteDialogue's bmi); one after it, the first is
        bodies[1].interact = 0;
        bodies[1].parked = SpriteBody::Parked::X;
        bodies[1].list_end = true;
        CHECK(!actions.RunShopEvent(room, Event::LEAVE));
        bodies[1].list_end = false;
        CHECK(actions.RunShopEvent(room, Event::LEAVE));
        bodies[1].interact = PlayerActions::IF_TALKABLE;
        bodies[1].parked = SpriteBody::Parked::NO;
        // No record for the original room (the current room's ignored), no characters: nothing
        state->original_room = ROOM;
        fixture.characters[ROOM] = {9};
        CHECK(!actions.RunShopEvent(room, Event::LEAVE));
        state->original_room = 0x31;
        fixture.shops[0x31] = MassanShop();
        CHECK(!actions.RunShopEvent(room, Event::LEAVE));
        // The steal: g_ShopItemId as the last lift or put-down left it (0 here: none yet), priced
        state->original_room = 0x30;
        CHECK(actions.RunShopEvent(room, Event::STEAL));
        texts = printed();
        CHECK_EQ(texts.size(), 1u);
        texts.resize(1);
        CHECK(texts[0].item == std::optional<uint16_t>(0));
        CHECK_MSG(texts[0].text.find("OnSteal {INSERT_ITEM_NAME} {INSERT_NUMBER} golds{NEWLINE}Shop 48 (x24/16): script $0008") !=
                      std::string::npos, texts[0].text);
        CHECK_EQ(state->gold, 3);
        CHECK_EQ(actions.ShopItem(), 0);
        // A special item's word for the event's column (any room's, the first that matches)
        fixture.shops[0x30].special.push_back({0, std::nullopt, {{ShopAction::Kind::SCRIPT, 0x40, {}},
                                                                 {ShopAction::Kind::SCRIPT, 0x41, {}},
                                                                 {ShopAction::Kind::SCRIPT, 0x42, {}}}, std::nullopt});
        CHECK(actions.RunShopEvent(room, Event::STEAL));
        texts = printed();
        CHECK_MSG(!texts.empty() && texts[0].text.find("special script $0042") != std::string::npos, texts.empty() ? "" : texts[0].text);
        // A record too short for the column: logged, nothing
        fixture.shops[0x30].special.back().actions.resize(1);
        CHECK(!actions.RunShopEvent(room, Event::STEAL));
        // CS_NULL: nothing shown
        fixture.shops[0x30].special.clear();
        fixture.shops[0x30].on_leave = {ShopAction::Kind::CODE, 0, "CS_NULL"};
        CHECK(!actions.RunShopEvent(room, Event::LEAVE));
        // g_ShopItemId with its top bits (a used-up item's): GetItemProperties' andi #$3F, the
        // price item 5's
        bool used_up = false;
        actions.ShopItemPutDown(1, static_cast<uint8_t>(0xC0 | ITEM_ID), [&used_up](bool used) { used_up = used; });
        texts = printed();
        CHECK_EQ(texts.size(), 1u);
        texts.resize(1);
        CHECK(texts[0].item == std::optional<uint16_t>(0xC0 | ITEM_ID));
        CHECK(texts[0].number == std::optional<uint32_t>(ITEM5_PRICE * 0x18 >> 4));
        CHECK(used_up);
        // A special item's GainItem (Room307's), the game's own: given, with its texts
        fixture.shops[0x30].special.push_back({ITEM_ID, std::nullopt, {{ShopAction::Kind::CODE, 0, "GainItem"}}, std::nullopt});
        const int quantity = state->inventory.Quantity(ITEM_ID);
        used_up = false;
        actions.ShopItemPickUp(1, ITEM_ID, [&used_up](bool used) { used_up = used; });
        texts = printed();
        CHECK(!texts.empty() && texts[0].kind == TextRequest::Kind::GAIN_ITEM);
        CHECK_EQ(state->inventory.Quantity(ITEM_ID), std::max(quantity, 0) + 1);
        CHECK(used_up);
        CHECK_EQ(state->gold, 3);
    }

    // A session whose rooms come from rooms (else MakeRoom), the fixture's shops and characters
    struct DoorRun
    {
        Fixture fixture;
        std::shared_ptr<GameState> state = MakeState();
        HeadlessText text{1};
        TestMusicClock clock{2};
        std::map<uint16_t, RoomGraphics> rooms;
        std::unique_ptr<RoomSession> session;
        std::vector<std::string> shop_events;
        std::vector<uint8_t> sounds;      // In order, with the text's place marked 0xFF
        void Start(uint16_t room, EntityPosition at)
        {
            session = std::make_unique<RoomSession>([this](uint16_t index) {
                const auto found = rooms.find(index);
                return found != rooms.end() ? found->second : MakeRoom(index);
            }, MakePhysics(), MakeInputPlayback(), MUSIC, MakeEntityData(fixture), state);
            session->SetTextHost(&text);
            session->SetMusicClock(&clock);
            state->original_room = room;
            session->Enter(rooms.at(room), at);
        }
        // Ticks with pad until the room change starts, then with nothing until it and anything after
        // it are over; false if it never started
        bool Through(const Joypad& pad, const std::function<void()>& before = {})
        {
            if (before)
            {
                before();
            }
            int frames = 0;
            while (frames < 80 && !session->IsChangingRoom())
            {
                Tick(pad);
                ++frames;
            }
            if (!session->IsChangingRoom())
            {
                return false;
            }
            for (int k = 0; k < 400 && (session->IsBusy() || session->IsMidFrame()); ++k)
            {
                Tick({});
            }
            return true;
        }
        void Tick(const Joypad& pad)
        {
            const std::size_t printed = text.printed.size();
            session->OnTick(pad);
            const RoomSession::Events& events = session->GetEvents();
            if (events.shop_event)
            {
                shop_events.push_back(*events.shop_event);
            }
            if (text.printed.size() != printed)
            {
                sounds.push_back(0xFF);
            }
            sounds.insert(sounds.end(), events.sounds.begin(), events.sounds.end());
        }
    };

    constexpr uint16_t SHOP_ROOM = 1, OUTSIDE = 2;

    // The shop: a shopkeeper (dialogue slot 0), in the Shops list, its ShopScript record
    RoomGraphics ShopRoom(uint16_t index)
    {
        RoomGraphics room = MakeRoom(index);
        room.info.is_shop = true;
        room.entities.push_back(Placed(TALKER_TYPE, 13, 13));
        return room;
    }

    // Out of the shop through a south-east door (_doorEnter by FLOOR_DOOR at the end of the door's
    // walk, facing SE): CheckShopExit's farewell before the warp (its text, then the door's sound
    // and the fade out), by the shop's original room (g_OriginalRoom, not yet the outside's);
    // carrying, the steal, with the stale g_ShopItemId; in through a north-east door (facing NE),
    // nothing on the way out, CheckShopEnter's welcome once the shop has faded in, by its original
    // room; out facing SE into a shop, no welcome; at most one event a warp; out of a room not in
    // the Shops list, nothing; onto stairs in the farewell room ($295), its farewell
    void TestShopDoors()
    {
        const auto shop_texts = [](const DoorRun& run) {
            std::vector<TextRequest> out;
            for (const TextRequest& text : run.text.printed)
            {
                if (text.kind == TextRequest::Kind::SHOP)
                {
                    out.push_back(text);
                }
            }
            return out;
        };
        for (const int mode : {0, 1, 2})
        {
            // 0: leave, 1: steal (carrying a crate), 2: leave a room not in the Shops list
            DoorRun run;
            RoomGraphics shop = ShopRoom(SHOP_ROOM);
            shop.info.is_shop = mode != 2;
            SetCell(shop, 16, 16, 0x0002);
            SetCell(shop, 18, 16, 0x0006);
            RoomWarp warp;
            warp.x = 18;
            warp.y = 16;
            warp.target = OUTSIDE;
            warp.target_x = 16;
            warp.target_y = 16;
            shop.warps.push_back(warp);
            if (mode == 1)
            {
                shop.entities.push_back(Placed(CRATE_TYPE, 16, 15));
            }
            run.rooms[SHOP_ROOM] = shop;
            // Out into a shop too: facing SE, no welcome (CheckShopEnter wants NE or NW)
            run.rooms[OUTSIDE] = ShopRoom(OUTSIDE);
            run.fixture.characters[SHOP_ROOM] = {300};
            run.fixture.characters[OUTSIDE] = {400};
            run.fixture.shops[SHOP_ROOM] = MassanShop();
            run.fixture.shops[OUTSIDE] = MassanShop();
            run.Start(SHOP_ROOM, {16, 16, 8, 8, 0, Facing::NORTH_EAST});
            if (mode == 1)
            {
                run.Tick({});
                run.Tick(Up(A()));
                for (int k = 0; k < 40; ++k)
                {
                    run.Tick({});
                }
                CHECK_EQ(run.session->GetActions().CarryPhase(), 0x17);
            }
            Joypad out;
            out.down = out.right = true;
            const std::string what = "mode " + std::to_string(mode);
            CHECK_MSG(run.Through(out), what + ": warped");
            CHECK_EQ(run.session->GetRoomIndex(), OUTSIDE);
            const auto texts = shop_texts(run);
            if (mode == 2)
            {
                CHECK_MSG(texts.empty() && run.shop_events.empty(), what + ": nothing");
                continue;
            }
            CHECK_MSG(run.shop_events == std::vector<std::string>({mode == 1 ? "OnSteal" : "OnLeave"}), what);
            CHECK_EQ(texts.size(), 1u);
            if (texts.size() == 1)
            {
                CHECK(texts[0].speaker == std::optional<uint16_t>(300));
                CHECK_MSG(texts[0].text.find(mode == 1 ? "OnSteal" : "OnLeave") != std::string::npos, texts[0].text);
                CHECK_MSG(texts[0].text.find("Shop 1 ") != std::string::npos, texts[0].text);
                // The steal's item: g_ShopItemId, none lifted (the crate isn't an item): 0
                CHECK(mode != 1 || texts[0].item == std::optional<uint16_t>(0));
            }
            // The text first, then DoorWarp's sound
            const auto marker = std::find(run.sounds.begin(), run.sounds.end(), uint8_t{0xFF});
            const auto door = std::find(run.sounds.begin(), run.sounds.end(), uint8_t{0x55});
            CHECK_MSG(marker != run.sounds.end() && door != run.sounds.end() && marker < door, what + ": the text before the door's sound");
            CHECK_EQ(run.state->original_room, OUTSIDE);
        }
        // Onto the stairs (floor type 5): in the farewell room ($295), RunShopFarewell (OnLeave),
        // whatever the facing or the Shops list; anywhere else, nothing
        for (const uint16_t index : {uint16_t{0x295}, uint16_t{0x296}})
        {
            DoorRun run;
            RoomGraphics stairs = ShopRoom(index);
            stairs.info.is_shop = false;
            SetCell(stairs, 17, 16, 0x0005);
            RoomWarp warp;
            warp.x = 17;
            warp.y = 16;
            warp.target = OUTSIDE;
            warp.target_x = 16;
            warp.target_y = 16;
            stairs.warps.push_back(warp);
            run.rooms[index] = stairs;
            run.fixture.characters[index] = {300};
            run.fixture.shops[index] = MassanShop();
            run.Start(index, {16, 16, 8, 8, 0, Facing::NORTH_WEST});
            Joypad out;
            out.down = out.right = true;
            CHECK(run.Through(out));
            CHECK_EQ(run.session->GetRoomIndex(), OUTSIDE);
            const auto texts = shop_texts(run);
            if (index == 0x295)
            {
                CHECK(run.shop_events == std::vector<std::string>({"OnLeave"}));
                CHECK(texts.size() == 1 && texts[0].text.find("OnLeave") != std::string::npos);
            }
            else
            {
                CHECK(run.shop_events.empty() && texts.empty());
            }
        }
        // In through a north-east door
        {
            DoorRun run;
            RoomGraphics outside = ShopRoom(OUTSIDE);
            SetCell(outside, 16, 13, 0x0001);
            RoomWarp warp;
            warp.x = 16;
            warp.y = 13;
            warp.target = SHOP_ROOM;
            warp.target_x = 16;
            warp.target_y = 18;
            outside.warps.push_back(warp);
            run.rooms[OUTSIDE] = outside;
            run.rooms[SHOP_ROOM] = ShopRoom(SHOP_ROOM);
            run.fixture.characters[SHOP_ROOM] = {300};
            run.fixture.characters[OUTSIDE] = {400};
            run.fixture.shops[SHOP_ROOM] = MassanShop();
            run.fixture.shops[OUTSIDE] = MassanShop();
            run.Start(OUTSIDE, {16, 16, 8, 8, 0, Facing::NORTH_EAST});
            Joypad in;
            in.up = in.right = true;
            CHECK(run.Through(in));
            CHECK_EQ(run.session->GetRoomIndex(), SHOP_ROOM);
            CHECK(run.shop_events == std::vector<std::string>({"OnEnter"}));
            const auto texts = shop_texts(run);
            CHECK_EQ(texts.size(), 1u);
            CHECK(texts.size() == 1 && texts[0].speaker == std::optional<uint16_t>(300) &&
                  texts[0].text.find("OnEnter") != std::string::npos);
            // After the fade in
            const auto marker = std::find(run.sounds.begin(), run.sounds.end(), uint8_t{0xFF});
            const auto door = std::find(run.sounds.begin(), run.sounds.end(), uint8_t{0x55});
            CHECK(marker != run.sounds.end() && door != run.sounds.end() && door < marker);
            CHECK(!run.session->IsBusy() && !run.session->IsMidFrame());
        }
    }

    // A debug menu: a map menu (two maps) and a flag menu (two options)
    std::shared_ptr<const DebugMenuData> SmallDebugMenu()
    {
        auto data = std::make_shared<DebugMenuData>();
        data->title = 0x1D;
        using Button = DebugMenuData::Button;
        data->buttons = {Button::NONE, Button::NONE, Button::PREVIOUS, Button::NEXT, Button::EXIT, Button::ENTER, Button::ENTER, Button::ENTER};
        DebugMenuData::Menu map;
        map.kind = DebugMenuData::Kind::MAP;
        map.name = map.title = 0x21;
        map.option_names = 0x22;
        map.maps = {{0x30, 14, 18}, {0x40, 20, 21}};
        DebugMenuData::Menu flag;
        flag.kind = DebugMenuData::Kind::FLAG;
        flag.name = flag.title = 0x3C;
        flag.option_names = 0x3D;
        flag.clear_bytes = 0x20;
        flag.options = {0xFFFF, 0x14};
        flag.to_set = {0x07, 0x10, 0x11, 0x00, 0x14, 0x06, 0xFFFF};
        data->menus = {map, flag};
        return data;
    }

    // Ticks with pad held until the debug menu has closed and its room change is over
    int RunDebugMenu(Run& run, const std::function<Joypad(int)>& pad, int limit = 200)
    {
        int frames = 0;
        while ((run.session->InDebugMenu() || run.session->IsBusy()) && frames < limit)
        {
            run.session->OnTick(pad(frames));
            ++frames;
        }
        return frames;
    }

    // F1's menu in the session: opened at :31 (its title printed, the game stopped), A held
    // through it the cascade into the map menu and the warp to its first map: g_OriginalRoom the
    // map's room, the room its story variant (chained), the player on the map's cell with their
    // sub-positions kept, no door sound; the rest of the frame run once the room has faded in
    void TestDebugMenuMap()
    {
        const RoomTransitions transitions = {{0x30, 0x31, 0x120}, {0x31, 0x32, 0x121}};
        Run run(MakeRoom(ROOM), Facing::NORTH_EAST, 1, 2, {16, 16, 5, 11, 0}, transitions);
        run.session->SetDebugMenu(SmallDebugMenu());
        run.state->flags.Set(0x120);
        run.state->flags.Set(0x121);
        run.session->OnTick({});
        CHECK(run.session->RequestDebugMenu());
        run.session->OnTick({});
        CHECK(run.session->InDebugMenu());
        CHECK(run.session->IsMidFrame());
        CHECK(!run.session->GetEvents().texts.empty() && run.session->GetEvents().texts[0].kind == TextRequest::Kind::DEBUG &&
              run.session->GetEvents().texts[0].string_id == std::optional<uint16_t>(0x1D));
        CHECK(!run.session->RequestDebugMenu()); // Open already
        std::vector<uint8_t> sounds;
        bool changed = false;
        FloorEvent change;
        const int frames = RunDebugMenu(run, [&](int) {
            for (const uint8_t sound : run.session->GetEvents().sounds)
            {
                sounds.push_back(sound);
            }
            if (run.session->GetEvents().room_change)
            {
                changed = true;
                change = *run.session->GetEvents().room_change;
            }
            return A();
        });
        CHECK(frames < 200);
        CHECK(changed);
        // The change as reported: the map's room the original, its story variant the room
        CHECK(change.kind == FloorEvent::Kind::DEBUG_WARP);
        CHECK(change.original == std::optional<uint16_t>(0x30));
        CHECK_EQ(change.room, 0x32);
        CHECK_EQ(run.state->original_room, 0x30);
        CHECK_EQ(run.session->GetRoomIndex(), 0x32);
        const auto& at = run.session->GetPlayer().GetPosition();
        CHECK_EQ(at.x, 14);
        CHECK_EQ(at.y, 18);
        CHECK_EQ(at.sub_x, 5);
        CHECK_EQ(at.sub_y, 11);
        CHECK(std::find(sounds.begin(), sounds.end(), uint8_t{0x55}) == sounds.end()); // No door sound
        // The printed: the top menu, then the map menu (A's cascade)
        CHECK(run.text.printed.size() >= 4 && run.text.printed[2].string_id == std::optional<uint16_t>(0x21) &&
              run.text.printed[3].string_id == std::optional<uint16_t>(0x22));
    }

    // FLAG: g_Flags' first 32 bytes cleared, the rest kept, the option's flags set (up to and
    // including its own), the same room reloaded, the player where they were
    void TestDebugMenuFlags()
    {
        Run run(MakeRoom(ROOM), Facing::NORTH_EAST, 1, 2, {16, 16, 5, 11, 0});
        run.session->SetDebugMenu(SmallDebugMenu());
        run.state->flags.Set(0x05);
        run.state->flags.Set(0xFF);
        run.state->flags.Set(0x100);
        run.state->flags.Set(0x150);
        run.session->OnTick({});
        CHECK(run.session->RequestDebugMenu());
        run.session->OnTick({});
        CHECK(run.session->InDebugMenu());
        // Right (the flag menu), A (in), Right (option 1), A: each a fresh press
        const std::vector<Joypad> presses = {Right(), A(), Right(), A()};
        RunDebugMenu(run, [&](int frame) {
            // A press every fourth frame (the text out by then)
            const int index = frame / 4;
            return frame % 4 == 3 && index < static_cast<int>(presses.size()) ? presses[static_cast<std::size_t>(index)] : Joypad{};
        });
        CHECK(!run.state->flags.IsSet(0x05));
        CHECK(!run.state->flags.IsSet(0xFF));
        CHECK(run.state->flags.IsSet(0x100));
        CHECK(run.state->flags.IsSet(0x150));
        for (const uint16_t flag : {0x07, 0x10, 0x11, 0x00, 0x14})
        {
            CHECK_MSG(run.state->flags.IsSet(flag), "flag " + std::to_string(flag) + " set");
        }
        CHECK(!run.state->flags.IsSet(0x06));
        CHECK_EQ(run.session->GetRoomIndex(), ROOM);
        CHECK_EQ(run.state->original_room, ROOM);
        CHECK_EQ(run.session->GetPlayer().GetPosition().sub_x, 5);
    }

    // Refused where a talk couldn't start (logged): mid-swing, carrying; and with no menu
    void TestDebugMenuRefused()
    {
        {
            Run run(MakeRoom(ROOM), Facing::NORTH_EAST);
            CHECK(!run.session->RequestDebugMenu());
            run.session->SetDebugMenu(SmallDebugMenu());
            run.session->OnTick({});
            run.session->OnTick(A());
            CHECK(run.session->GetActions().SwingFrame() != 0);
            CHECK(run.session->RequestDebugMenu());
            run.session->OnTick({});
            CHECK(!run.session->InDebugMenu());
            const bool logged = std::any_of(run.fixture.log.begin(), run.fixture.log.end(), [](const std::string& line) {
                return line.find("refused, mid-swing") != std::string::npos;
            });
            CHECK_MSG(logged, "the swing's refusal is logged");
        }
        {
            RoomGraphics room = MakeRoom(ROOM);
            room.entities.push_back(Placed(CRATE_TYPE, 16, 15));
            CarryRun run(std::move(room));
            run.session->SetDebugMenu(SmallDebugMenu());
            run.Until(0x17);
            CHECK(run.session->RequestDebugMenu());
            run.session->OnTick({});
            CHECK(!run.session->InDebugMenu());
            const bool logged = std::any_of(run.fixture.log.begin(), run.fixture.log.end(), [](const std::string& line) {
                return line.find("refused, carrying") != std::string::npos;
            });
            CHECK_MSG(logged, "the carry's refusal is logged");
        }
        {
            // The latch set (A still held after a swing): refused; let go, it opens
            Run run(MakeRoom(ROOM), Facing::NORTH_EAST);
            run.session->SetDebugMenu(SmallDebugMenu());
            run.session->OnTick({});
            for (int k = 0; k < 30; ++k)
            {
                run.session->OnTick(A());
            }
            CHECK_EQ(run.session->GetActions().SwingFrame(), 0);
            CHECK(run.session->GetActions().SwordButtonMask() != 0);
            CHECK(run.session->RequestDebugMenu());
            run.session->OnTick(A());
            CHECK(!run.session->InDebugMenu());
            const bool logged = std::any_of(run.fixture.log.begin(), run.fixture.log.end(), [](const std::string& line) {
                return line.find("refused, the action button's latch is set") != std::string::npos;
            });
            CHECK_MSG(logged, "the latch's refusal is logged");
            run.session->OnTick({});
            CHECK_EQ(run.session->GetActions().SwordButtonMask(), 0);
            CHECK(run.session->RequestDebugMenu());
            run.session->OnTick({});
            CHECK(run.session->InDebugMenu());
        }
    }

    // A chest at (16, 15), the player at (16, 16) facing it (north-east)
    struct ChestRun
    {
        int frames = 0;
        std::shared_ptr<GameState> state;
        std::vector<TextRequest> printed;
        std::vector<uint8_t> clock_commands;
        uint8_t contents_after = 0;
        uint8_t height_after = 0;
        uint16_t z_end_before = 0, z_end_after = 0;
        int controls_after = -1;
        bool stopped = false;
        std::vector<uint8_t> action_sounds;
        int open_text = 0, close_text = 0;
        // Each frame from the press: the lid's pose frame, and the frame the session lists it in
        // (GetSprites: what main.cpp draws; -1 not listed)
        std::vector<int> lid_posed, lid_listed;
    };

    ChestRun OpenChest(uint8_t contents, const std::function<void(GameState&)>& set_up = {}, uint16_t room_index = ROOM,
                       int prompt = 3, int music = 2)
    {
        RoomGraphics room = MakeRoom(room_index);
        room.entities.push_back(Chest(16, 15, 7, contents));
        Run run(std::move(room), Facing::NORTH_EAST, prompt, music);
        if (set_up)
        {
            set_up(*run.state);
        }
        ChestRun out;
        out.state = run.state;
        run.session->OnTick({});
        out.z_end_before = run.session->GetBodies()[1].box.z_end;
        Joypad press = A();
        press.up = true;
        run.session->OnTick(press);
        out.stopped = run.session->GetEvents().action_started;
        out.frames = 1;
        const auto note_lid = [&run, &out]() {
            out.lid_posed.push_back(static_cast<int>(run.session->GetEntities().GetEntities()[0].pose.frame));
            int listed = -1;
            for (const RoomSession::ShownSprite& sprite : run.session->GetSprites())
            {
                if (sprite.entity == 0u)
                {
                    listed = static_cast<int>(sprite.pose.frame);
                }
            }
            out.lid_listed.push_back(listed);
        };
        note_lid();
        std::vector<uint8_t> sounds;
        while (run.session->IsMidFrame() && out.frames < 400)
        {
            run.session->OnTick(press);
            ++out.frames;
            note_lid();
            sounds.insert(sounds.end(), run.session->GetEvents().action_sounds.begin(), run.session->GetEvents().action_sounds.end());
        }
        out.controls_after = run.session->GetPlayer().GetControls();
        out.printed = run.text.printed;
        out.clock_commands = run.clock.commands;
        out.contents_after = run.session->GetBodies()[1].gold;
        out.height_after = run.session->GetBodies()[1].height;
        out.z_end_after = run.session->GetBodies()[1].box.z_end;
        out.action_sounds = sounds;
        out.open_text = run.text.opened;
        out.close_text = run.text.closed;
        return out;
    }

    void TestChests()
    {
        // An item: the lid's two steps (5 frames each: Sleep(4)), the textbox (3), the text (3,
        // HeadlessText's), RestoreBGM's wait (a VBlank, then until the clock's channel is done: 2
        // frames after the jingle, done by then), the opened frame's flush (1), the close (2); then
        // the rest of the frame, from :32, with no buttons
        {
            const ChestRun r = OpenChest(0x10, [](GameState& s) { s.inventory.SetQuantity(0x10, 3); });
            CHECK(r.stopped);
            CHECK_EQ(r.frames, 10 + 3 + 3 + 1 + 1 + 2 + 1);
            CHECK_EQ(r.state->inventory.Quantity(0x10), 4);
            CHECK(r.state->chests.IsSet(7));
            CHECK_EQ(r.contents_after, 0xFF);
            CHECK_EQ(r.height_after, 0x18);
            CHECK_EQ(r.z_end_after, r.z_end_before + 8);
            CHECK_EQ(r.controls_after, 0);
            CHECK(r.printed.size() == 1 && r.printed[0].string_id == 0x11 && r.printed[0].item == 0x10);
            CHECK(r.action_sounds == std::vector<uint8_t>({5, 0x25}));
            CHECK(r.clock_commands == std::vector<uint8_t>({5, 0x25}));
            CHECK(r.open_text == 1 && r.close_text == 1);
            // Drawn as it's set: each lid frame listed from its frame (_chestAnimStep's and
            // _chOpenAnim's LoadSprites), 1 and 2 five frames each, 2 through the text, the opened 3
            // from its flush's frame
            CHECK(r.lid_listed == r.lid_posed);
            std::vector<int> lid(5, 1);
            lid.resize(10, 2);
            lid.resize(static_cast<std::size_t>(r.frames) - 4, 2);
            lid.resize(static_cast<std::size_t>(r.frames), 3);
            CHECK(r.lid_listed == lid);
        }
        // RestoreBGM waits as long as the driver plays: the jingle starts as the text does (4
        // frames before the wait looks first), so 14 frames is 10 more than the least
        {
            const ChestRun quick = OpenChest(0x10, {}, ROOM, 3, 2);
            const ChestRun slow = OpenChest(0x10, {}, ROOM, 3, 14);
            CHECK_EQ(slow.frames - quick.frames, 10);
            const ChestRun longer_text = OpenChest(0x10, {}, ROOM, 13, 2);
            CHECK_EQ(longer_text.frames - quick.frames, 10);
        }
        // Gold: added before the text, saturating; the amount printed
        {
            const ChestRun r = OpenChest(0x3B, [](GameState& s) { s.gold = 0xFFF0; });
            CHECK_EQ(r.state->gold, 0xFFFF);
            CHECK(r.printed.size() == 1 && r.printed[0].string_id == 0x15 && r.printed[0].number == 20u);
            CHECK(r.state->chests.IsSet(7));
        }
        // The Life Stock: the chest's own gains, after the text; no sold flag, nothing carried
        {
            const ChestRun r = OpenChest(0x3E);
            CHECK_EQ(r.state->max_health, 0x500);
            CHECK_EQ(r.state->health, 0x400);
            CHECK_EQ(r.state->inventory.Quantity(0x3E), -1);
            CHECK(r.printed.size() == 1 && r.printed[0].string_id == 0x11);
        }
        // Full at exactly the full count: the full string, the lid closes again (5 + 5), the chest
        // stays closed and holds it; 8 carried takes it
        {
            const ChestRun full = OpenChest(0x10, [](GameState& s) { s.inventory.SetQuantity(0x10, 9); });
            CHECK(full.printed.size() == 1 && full.printed[0].string_id == 0x12);
            CHECK_EQ(full.frames, 10 + 3 + 3 + 2 + 10 + 1);
            // The lid's close drawn as it's set: 1, then 0, five frames each
            CHECK(full.lid_listed == full.lid_posed);
            CHECK(full.lid_listed.size() >= 11 && full.lid_listed[full.lid_listed.size() - 11] == 1 &&
                  full.lid_listed[full.lid_listed.size() - 6] == 0);
            CHECK(!full.state->chests.IsSet(7));
            CHECK_EQ(full.contents_after, 0x10);
            CHECK_EQ(full.height_after, 0x10);
            CHECK_EQ(full.z_end_after, full.z_end_before);
            CHECK(full.action_sounds.empty());
            const ChestRun eight = OpenChest(0x10, [](GameState& s) { s.inventory.SetQuantity(0x10, 8); });
            CHECK(eight.printed.size() == 1 && eight.printed[0].string_id == 0x11);
            CHECK_EQ(eight.state->inventory.Quantity(0x10), 9);
        }
        // Empty: its own lid frames, no jingle and no wait
        {
            const ChestRun r = OpenChest(0x3F);
            CHECK(r.printed.size() == 1 && r.printed[0].string_id == 0x14);
            CHECK_EQ(r.frames, 10 + 3 + 3 + 2 + 1);
            CHECK(r.lid_listed == r.lid_posed);
            CHECK(r.lid_listed.size() > 5 && r.lid_listed[0] == 4 && r.lid_listed[5] == 3);
            CHECK(r.action_sounds.empty());
            CHECK(r.state->chests.IsSet(7));
        }
        // Opened ($FF: its flag set as the room loads): passed over, to the swing (no stop)
        {
            Fixture fixture;
            auto state = MakeState();
            state->chests.Set(7, true);
            RoomSession session([](uint16_t index) { return MakeRoom(index); }, MakePhysics(), MakeInputPlayback(), MUSIC,
                                MakeEntityData(fixture), state);
            RoomGraphics room = MakeRoom(ROOM);
            room.entities.push_back(Chest(16, 15, 7, 0x10));
            session.Enter(std::move(room), EntityPosition{16, 16, 8, 8, 0, Facing::NORTH_EAST});
            CHECK_EQ(session.GetBodies()[1].gold, 0xFF);
            CHECK_EQ(session.GetBodies()[1].height, 0x18);
            CHECK_EQ(session.GetEntities().GetEntities()[0].pose.frame, 3u);
            session.OnTick(A());
            CHECK(!session.GetEvents().action_started);
            CHECK_EQ(session.GetActions().SwordButtonMask(), 0x60);
        }
        // The room that never marks a chest opened (OpenChest's cmpi.w): opened, it holds its
        // contents still, and opens again, its top higher each time
        {
            const ChestRun r = OpenChest(0x10, {}, 0x188);
            CHECK(!r.state->chests.IsSet(7));
            CHECK_EQ(r.contents_after, 0x10);
            CHECK_EQ(r.state->inventory.Quantity(0x10), 1);
        }
        // The refill room: a chest opened before is closed again as the room loads, its flag cleared
        {
            Fixture fixture;
            auto state = MakeState();
            state->chests.Set(7, true);
            RoomSession session([](uint16_t index) { return MakeRoom(index); }, MakePhysics(), MakeInputPlayback(), MUSIC,
                                MakeEntityData(fixture), state);
            RoomGraphics room = MakeRoom(0x291);
            room.entities.push_back(Chest(16, 15, 7, 0x10));
            session.Enter(std::move(room), EntityPosition{16, 16, 8, 8, 0, Facing::NORTH_EAST});
            CHECK(!state->chests.IsSet(7));
            CHECK_EQ(session.GetBodies()[1].gold, 0x10);
        }
    }

    void TestTalk()
    {
        // Each facing: the talker a cell away turns to the player, holds its talk pose for the
        // flush's frame, then the text; it turns back after
        const Facing facings[4] = {Facing::NORTH_EAST, Facing::SOUTH_EAST, Facing::SOUTH_WEST, Facing::NORTH_WEST};
        const int dx[4] = {0, 1, 0, -1}, dy[4] = {-1, 0, 1, 0};
        for (int f = 0; f < 4; ++f)
        {
            RoomGraphics room = MakeRoom(ROOM);
            RoomEntity talker = Placed(TALKER_TYPE, 16 + dx[f], 16 + dy[f], Facing::NORTH_WEST);
            talker.dialogue = 1;
            room.entities.push_back(talker);
            Run run(std::move(room), facings[f]);
            run.session->OnTick({});
            run.session->OnTick(A());
            CHECK(run.session->GetEvents().action_started);
            // The turn's frame: the talker faces the player, in its talk pose
            const uint8_t facing = run.session->GetBodies()[1].facing;
            CHECK_EQ(facing, static_cast<uint8_t>(((f << 6) ^ 0x80) & 0xC0));
            const SpritePose pose = run.session->GetEntities().GetEntities()[0].pose;
            const bool se_sw = ((facing + 0x40) & 0x80) != 0;
            CHECK_EQ(pose.animation, se_sw ? 1u : 0u);
            CHECK_EQ(pose.hflip, (facing & 0x40) != 0);
            int frames = 1;
            while (run.session->IsMidFrame() && frames < 100)
            {
                run.session->OnTick(A());
                ++frames;
            }
            CHECK_EQ(frames, 1 + 3 + 3 + 2 + 1);
            CHECK(run.text.printed.size() == 1);
            if (!run.text.printed.empty())
            {
                const TextRequest& said = run.text.printed[0];
                CHECK(said.kind == TextRequest::Kind::TALK && said.speaker == 301 && said.slot == 1 && said.talk_sfx == TALKER_SFX);
                CHECK_MSG(said.text == "{INSERT_SPEAKER_NAME}Character 301 (slot 1){NEWLINE}Room 1, entity 0{WAIT_FOR_INPUT}",
                          "the placeholder text: " + said.text);
            }
            CHECK_EQ(run.session->GetBodies()[1].facing & 0xC0, 0xC0); // Back to north-west
            CHECK(run.session->GetActions().TalkingEntity() == 1);
            CHECK_EQ(run.session->GetActions().SwordButtonMask(), 0x60);
        }
        // Across counters: 0, 1, 2 and 5 counter cells between, the talker just past them; a cell
        // that isn't a counter in the way stops it
        for (const int counters : {0, 1, 2, 5})
        {
            for (const bool gap : {false, true})
            {
                RoomGraphics room = MakeRoom(ROOM);
                room.map.heightmap_width = 9;
                room.map.heightmap_height = 9;
                for (int i = 1; i <= counters; ++i)
                {
                    if (!(gap && i == counters))
                    {
                        SetCell(room, 13 + i, 19, FLOOR_COUNTER);
                    }
                }
                room.entities.push_back(Placed(TALKER_TYPE, 13 + counters + 1, 19));
                Run run(std::move(room), Facing::SOUTH_EAST, 3, 2, EntityPosition{13, 19, 8, 8, 0});
                run.session->OnTick({});
                run.session->OnTick(A());
                const bool talks = !gap || counters == 0;
                CHECK_MSG(run.session->GetEvents().action_started == talks,
                          std::to_string(counters) + " counters" + (gap ? ", the last not one" : "") + (talks ? ": talks" : ": doesn't"));
            }
        }
        // A variant room talks as its original (g_OriginalRoom): its characters, not its own
        {
            RoomGraphics room = MakeRoom(5);
            RoomEntity talker = Placed(TALKER_TYPE, 16, 15);
            talker.dialogue = 1;
            room.entities.push_back(talker);
            Run run(std::move(room), Facing::NORTH_EAST);
            run.fixture.characters[ROOM] = {400, 401};
            run.state->original_room = ROOM;
            run.session->OnTick({});
            run.RunAction(A());
            CHECK(run.text.printed.size() == 1 && run.text.printed[0].speaker == 401);
        }
        // In the air: refused (it goes to the swing)
        {
            RoomGraphics room = MakeRoom(ROOM);
            room.entities.push_back(Placed(TALKER_TYPE, 16, 15));
            Run run(std::move(room), Facing::NORTH_EAST);
            run.session->OnTick({});
            Joypad jump;
            jump.b = true;
            run.session->OnTick(jump);
            run.session->OnTick(A());
            CHECK(!run.session->GetEvents().action_started);
            CHECK(run.text.printed.empty());
        }
        // Two in reach, side by side (8 either side of the player's line): the later talks
        {
            RoomGraphics room = MakeRoom(ROOM);
            RoomEntity left = Placed(TALKER_TYPE, 16, 15);
            left.position.sub_x = 0;
            left.dialogue = 0;
            RoomEntity right = Placed(TALKER_TYPE, 17, 15);
            right.position.sub_x = 0;
            right.dialogue = 2;
            room.entities.push_back(left);
            room.entities.push_back(right);
            Run run(std::move(room), Facing::NORTH_EAST);
            run.session->OnTick({});
            run.RunAction(A());
            CHECK(run.text.printed.size() == 1 && run.text.printed[0].slot == 2 && run.text.printed[0].entity == 1);
        }
        // A hidden one is passed over: the press goes to the swing
        {
            RoomGraphics room = MakeRoom(ROOM);
            RoomEntity hidden = Placed(TALKER_TYPE, 16, 15);
            hidden.invisible = true;
            room.entities.push_back(hidden);
            Run run(std::move(room), Facing::NORTH_EAST);
            run.session->OnTick({});
            run.session->OnTick(A());
            CHECK(!run.session->GetEvents().action_started);
            CHECK(run.text.printed.empty());
        }
        // No-rotate: no turn and no frame for it; a room with no characters: the turn and its
        // frame, no text
        {
            RoomGraphics room = MakeRoom(ROOM);
            RoomEntity fixed = Placed(TALKER_TYPE, 16, 15, Facing::NORTH_WEST);
            fixed.no_rotate = true;
            room.entities.push_back(fixed);
            Run run(std::move(room), Facing::NORTH_EAST);
            run.session->OnTick({});
            const int frames = run.RunAction(A());
            CHECK_EQ(frames, 3 + 3 + 2 + 1);
            CHECK_EQ(run.session->GetBodies()[1].facing & 0xC0, 0xC0);
        }
        {
            RoomGraphics room = MakeRoom(ROOM);
            room.entities.push_back(Placed(TALKER_TYPE, 16, 15));
            Run run(std::move(room), Facing::NORTH_EAST);
            run.fixture.characters.clear();
            run.session->OnTick({});
            const int frames = run.RunAction(A());
            CHECK_EQ(frames, 2);
            CHECK(run.text.printed.empty());
            CHECK_EQ(run.session->GetActions().SwordButtonMask(), 0x60);
        }
    }

    // --- Wall signs (CheckTalk's first part) ---

    // Every floor type and facing against the code's table (the US values: $11-$14 read facing
    // north-east, $15-$18 north-west, slots (type - 1) & 3; $1E-$21 and $22-$25 the same, slots
    // ((type - $22) & 3) + 4; the rest none)
    void TestSignTable()
    {
        const ActionRules rules = MakeRules();
        for (int type = 0; type < 0x40; ++type)
        {
            for (int f = 0; f < 4; ++f)
            {
                const auto facing = static_cast<uint8_t>(f << 6);
                std::optional<uint8_t> expected;
                if (type >= 0x11 && type <= 0x14 && facing == 0x00)
                {
                    expected = static_cast<uint8_t>((type - 1) & 3);
                }
                else if (type >= 0x15 && type <= 0x18 && facing == 0xC0)
                {
                    expected = static_cast<uint8_t>((type - 1) & 3);
                }
                else if (type >= 0x1E && type <= 0x21 && facing == 0x00)
                {
                    expected = static_cast<uint8_t>(((type - 0x22) & 3) + 4);
                }
                else if (type >= 0x22 && type <= 0x25 && facing == 0xC0)
                {
                    expected = static_cast<uint8_t>(((type - 0x22) & 3) + 4);
                }
                const auto slot = PlayerActions::SignSlot(rules.signs, static_cast<uint8_t>(type), facing);
                CHECK_MSG(slot == expected, "floor type " + std::to_string(type) + " facing " + std::to_string(facing));
            }
        }
        // Changed values whose banks overlap: the first bank's wrong facing goes on to the second's
        // test (bne _talkChkSigns2), the second's to the scan
        ActionRules::Signs overlap = rules.signs;
        overlap.first = {0x11, 0x11};
        overlap.last = {0x18, 0x18};
        overlap.split = {0x15, 0x11};
        overlap.base = {0x01, 0x11};
        CHECK(PlayerActions::SignSlot(overlap, 0x12, 0x00) == std::optional<uint8_t>(1));
        CHECK(PlayerActions::SignSlot(overlap, 0x12, 0xC0) == std::optional<uint8_t>(5));
        CHECK(!PlayerActions::SignSlot(overlap, 0x12, 0x40));
    }

    // Through RoomSession: the sign under the player read, its slot's character, no turn and no
    // frame for one, the talker in front left alone; the wrong facing talks to the talker in front;
    // a slot past the room's characters says nothing, but takes the press
    void TestSigns()
    {
        {
            RoomGraphics room = MakeRoom(ROOM);
            SetCell(room, 16, 16, 0x0013); // Bank A, facing north-east: slot 2
            RoomEntity talker = Placed(TALKER_TYPE, 16, 15, Facing::NORTH_WEST);
            talker.dialogue = 2;
            room.entities.push_back(talker);
            Run run(std::move(room), Facing::NORTH_EAST);
            run.session->OnTick({});
            const int frames = run.RunAction(A());
            CHECK_EQ(frames, 3 + 3 + 2 + 1); // As a no-rotate talker's: no turn's frame
            CHECK(run.text.printed.size() == 1);
            if (!run.text.printed.empty())
            {
                const TextRequest& said = run.text.printed[0];
                CHECK(said.kind == TextRequest::Kind::SIGN && said.speaker == 302 && said.slot == 2 && said.talk_sfx == TALKER_SFX);
                CHECK_MSG(said.text == "Sign 2 (floor $13, room 1): character 302{WAIT_FOR_INPUT}", "the sign's text: " + said.text);
            }
            CHECK_EQ(run.session->GetBodies()[1].facing & 0xC0, 0xC0); // Not turned
            CHECK(run.session->GetActions().TalkingEntity() != 1);
            CHECK_EQ(run.session->GetActions().SwordButtonMask(), 0x60);
            CHECK_EQ(run.session->GetActions().SwingFrame(), 0);
        }
        {
            // The sprite list ended before the talker (EndSpriteList): its voice all the same
            // (GetSpeakerSpriteId counts its slots, a dbf with no end test)
            RoomGraphics room = MakeRoom(ROOM);
            SetCell(room, 16, 16, 0x0013);
            room.entities.push_back(Placed(TALKER_TYPE, 20, 20));
            RoomEntity talker = Placed(TALKER_TYPE, 22, 20);
            talker.dialogue = 2;
            room.entities.push_back(talker);
            Run run(std::move(room), Facing::NORTH_EAST);
            run.session->EndSpriteList(0);
            CHECK_EQ(run.session->ListLength(), 0u);
            run.session->OnTick({});
            run.RunAction(A());
            CHECK(run.text.printed.size() == 1 && run.text.printed[0].kind == TextRequest::Kind::SIGN && run.text.printed[0].slot == 2 &&
                  run.text.printed[0].talk_sfx == TALKER_SFX);
        }
        {
            // Bank B, facing north-west: slot ((type - $22) & 3) + 4; no talkable with the slot, so
            // no voice
            RoomGraphics room = MakeRoom(ROOM);
            SetCell(room, 16, 16, 0x0023);
            Run run(std::move(room), Facing::NORTH_WEST);
            run.fixture.characters[ROOM] = {300, 301, 302, 303, 304, 305, 306};
            run.session->OnTick({});
            run.RunAction(A());
            CHECK(run.text.printed.size() == 1 && run.text.printed[0].slot == 5 && run.text.printed[0].speaker == 305 &&
                  run.text.printed[0].talk_sfx == 0);
        }
        {
            // The wrong facing: the talker in front talks
            RoomGraphics room = MakeRoom(ROOM);
            SetCell(room, 16, 16, 0x0013);
            RoomEntity talker = Placed(TALKER_TYPE, 15, 16);
            talker.dialogue = 1;
            room.entities.push_back(talker);
            Run run(std::move(room), Facing::NORTH_WEST);
            run.session->OnTick({});
            run.RunAction(A());
            CHECK(run.text.printed.size() == 1 && run.text.printed[0].kind == TextRequest::Kind::TALK && run.text.printed[0].speaker == 301);
        }
        {
            // A slot past the characters: nothing said, the press taken (no swing)
            RoomGraphics room = MakeRoom(ROOM);
            SetCell(room, 16, 16, 0x0014);
            Run run(std::move(room), Facing::NORTH_EAST);
            run.fixture.characters[ROOM] = {300};
            run.session->OnTick({});
            run.session->OnTick(A());
            CHECK(!run.session->GetEvents().action_started);
            CHECK(run.text.printed.empty());
            CHECK_EQ(run.session->GetActions().SwordButtonMask(), 0x60);
            CHECK_EQ(run.session->GetActions().SwingFrame(), 0);
        }
    }

    // --- The sword ---

    // The swing through RoomSession on open ground, facing each way: its sound, the frames of its
    // four parts (poses: the away animation 14 facing north-east and north-west, mirrored
    // north-west, the towards one 15 facing south-west and south-east, mirrored south-east; frames
    // 0-3), over at its 20th frame; the charge spent and primed at the press, no fill until it's over
    void TestSwingSession()
    {
        const Facing facings[4] = {Facing::NORTH_EAST, Facing::SOUTH_EAST, Facing::SOUTH_WEST, Facing::NORTH_WEST};
        for (int f = 0; f < 4; ++f)
        {
            Run run(MakeRoom(ROOM), facings[f]);
            run.state->equipped[GameState::SWORD] = 1; // A sword that primes itself
            run.state->transient.sword_charge = 0x3200;
            run.session->OnTick({});
            const bool towards = facings[f] == Facing::SOUTH_EAST || facings[f] == Facing::SOUTH_WEST;
            const bool flip = facings[f] == Facing::SOUTH_EAST || facings[f] == Facing::NORTH_WEST;
            for (int k = 0; k < 20; ++k)
            {
                run.session->OnTick(A());
                const SpritePose& pose = run.session->GetPlayer().GetPose();
                const uint8_t frame = run.session->GetActions().SwingFrame();
                const uint16_t action = run.session->GetPlayer().GetState().action;
                const std::vector<uint8_t>& sounds = run.session->GetEvents().sounds;
                const int count51 = static_cast<int>(std::count(sounds.begin(), sounds.end(), uint8_t{0x51}));
                CHECK_EQ(count51, k == 0 ? 1 : 0);
                if (k == 19)
                {
                    CHECK_EQ(frame, 0);
                    CHECK_EQ(action & 0x0700, 0);
                    CHECK(pose.animation != 14 && pose.animation != 15);
                    continue;
                }
                CHECK_EQ(frame, k + 1);
                const int part = k + 1 < 5 ? 0 : k + 1 < 10 ? 1 : k + 1 < 15 ? 2 : 3;
                CHECK_EQ(action & 0x0700, (part + 1) << 8);
                CHECK_EQ(pose.animation, towards ? std::size_t{15} : std::size_t{14});
                CHECK_EQ(pose.frame, static_cast<std::size_t>(part));
                CHECK_EQ(pose.hflip, flip);
                // Spent at the press (less than the cost: 0), primed with the sword; no fill
                CHECK_EQ(run.state->transient.sword_charge, 0);
                CHECK_EQ(run.state->transient.combat.charged_sword, 1);
            }
            // Held: no new swing, the meter fills
            run.session->OnTick(A());
            CHECK_EQ(run.session->GetActions().SwingFrame(), 0);
            CHECK_EQ(run.state->transient.sword_charge, 0x20);
        }
    }

    // PlayerActions on its own over a player in a hand-made room, as RoomSession runs it at :31 (the
    // frame's action cleared but climbing, as GameLoop :25 clears it)
    struct Direct
    {
        RoomGraphics room = MakeRoom(ROOM);
        Player player{MakePhysics(), MakeInputPlayback()};
        std::shared_ptr<GameState> state = MakeState();
        PlayerActions actions{PlayerActions::Data{std::make_shared<const ActionRules>(MakeRules()), nullptr, nullptr, nullptr, nullptr}};
        std::function<uint16_t(int, int)> cells = [](int, int) { return uint16_t{0}; };
        PlayerActions::Room action_room;

        explicit Direct(Facing facing)
        {
            player.Enter(room, EntityPosition{16, 16, 8, 8, 0, facing});
            state->equipped[GameState::SWORD] = 2;
        }
        // One frame's :31 with pad (the game's bits) and the playback word; the pad after
        uint8_t Frame(uint8_t pad, uint16_t extra_action = 0)
        {
            player.Action() = static_cast<uint16_t>((player.Action() & PlayerAnimation::CLIMB) | extra_action);
            Joypad& frame_pad = player.FramePad();
            frame_pad = Joypad{};
            frame_pad.a = pad & 0x40;
            frame_pad.c = pad & 0x20;
            frame_pad.up = pad & 0x01;
            action_room.player = &player;
            action_room.bodies = &player.GetSprites();
            action_room.cells = cells;
            action_room.state = state.get();
            action_room.graphics = &room;
            action_room.room = ROOM;
            action_room.log = [](const std::string&) {};
            actions.Run(action_room);
            return PlayerActions::Bits(player.FramePad());
        }
    };

    // The wall check's clink from frame 5 to the last, facing each way (a wall a level up one cell
    // in front, and to the side), ending the swing; a wall behind or no higher than z doesn't; in
    // the air and under the playback, no pad mask; a ladder freezes the swing and fills the meter;
    // cursed or attack-locked, no swing
    void TestSwingDirect()
    {
        const Facing facings[4] = {Facing::NORTH_EAST, Facing::SOUTH_EAST, Facing::SOUTH_WEST, Facing::NORTH_WEST};
        const int dx[4] = {0, 1, 0, -1}, dy[4] = {-1, 0, 1, 0};
        for (int f = 0; f < 4; ++f)
        {
            for (int wall_from = 1; wall_from <= 20; ++wall_from)
            {
                Direct d(facings[f]);
                int sounds52 = 0;
                int ended_at = 0;
                for (int k = 0; k < 21 && ended_at == 0; ++k)
                {
                    // The wall rises after the swing's wall_from'th frame
                    const bool wall = k + 1 >= wall_from;
                    d.cells = [wall, f, &dx, &dy](int x, int y) -> uint16_t {
                        return wall && x == 16 + dx[f] && y == 16 + dy[f] ? 0x0200 : 0;
                    };
                    d.Frame(k == 0 ? 0x41 : 0x01);
                    sounds52 += static_cast<int>(std::count(d.actions.Sounds().begin(), d.actions.Sounds().end(), uint8_t{0x52}));
                    if (k > 0 && d.actions.SwingFrame() == 0)
                    {
                        ended_at = k + 1;
                    }
                }
                // From frame 5 on the check runs: a wall there clinks at once
                const int expected = std::max(wall_from, 5);
                CHECK_MSG(ended_at == std::min(expected, 20) && sounds52 == (expected <= 20 ? 1 : 0),
                          "facing " + std::to_string(f) + ", the wall from frame " + std::to_string(wall_from) + ": over at " +
                              std::to_string(ended_at) + ", " + std::to_string(sounds52) + " clinks");
            }
            // The side the box grows to (NE: XEnd, SE and SW: XEnd, NW: XStart; the row ahead or
            // behind as NE grows YStart and the others YEnd) clinks; the other side doesn't
            const int side_x[4] = {17, 17, 17, 15}, side_y[4] = {15, 17, 17, 17};
            const int off_x[4] = {15, 17, 15, 15}, off_y[4] = {15, 15, 17, 15};
            for (const bool grown : {true, false})
            {
                Direct side(facings[f]);
                const int wx = grown ? side_x[f] : off_x[f], wy = grown ? side_y[f] : off_y[f];
                side.cells = [wx, wy](int x, int y) -> uint16_t { return x == wx && y == wy ? 0x0200 : 0; };
                int clinks = 0;
                side.Frame(0x40);
                for (int k = 1; k < 20; ++k)
                {
                    side.Frame(0x40);
                    clinks += static_cast<int>(std::count(side.actions.Sounds().begin(), side.actions.Sounds().end(), uint8_t{0x52}));
                }
                CHECK_MSG(clinks == (grown ? 1 : 0), "facing " + std::to_string(f) + ", a wall at (" + std::to_string(wx) + "," +
                                                         std::to_string(wy) + "): " + std::to_string(clinks) + " clinks");
            }
            // Behind: no clink
            Direct back(facings[f]);
            back.cells = [f, &dx, &dy](int x, int y) -> uint16_t { return x == 16 - dx[f] && y == 16 - dy[f] ? 0x0200 : 0; };
            int frames = 0;
            back.Frame(0x40);
            while (back.actions.SwingFrame() != 0 && frames < 40)
            {
                back.Frame(0x40);
                CHECK(back.actions.Sounds().empty());
                ++frames;
            }
            CHECK_EQ(frames, 19);
        }
        // The pad: masked on the ground (the up dropped), not in the air nor under the playback
        {
            Direct d(Facing::NORTH_EAST);
            CHECK_EQ(d.Frame(0x41), 0x40);
            CHECK_EQ(d.Frame(0x41), 0x40);
            CHECK_EQ(d.Frame(0x41, SpriteBody::ACT_JUMP), 0x41);
            CHECK_EQ(d.Frame(0x41, SpriteBody::ACT_FALL), 0x41);
            d.player.GetPlayback().SetWord(0x0101, {});
            CHECK_EQ(d.Frame(0x41), 0x41);
        }
        {
            // Under the playback the press's mask is skipped too
            Direct d(Facing::NORTH_EAST);
            d.player.GetPlayback().SetWord(0x4101, {});
            CHECK_EQ(d.Frame(0x41), 0x41);
            CHECK_EQ(d.actions.SwingFrame(), 1);
        }
        // A ladder: the swing waits, the meter fills
        {
            Direct d(Facing::NORTH_EAST);
            d.Frame(0x40);
            d.Frame(0x40);
            CHECK_EQ(d.actions.SwingFrame(), 2);
            d.player.Action() = PlayerAnimation::CLIMB;
            d.state->transient.sword_charge = 0x100;
            for (int k = 0; k < 5; ++k)
            {
                d.Frame(0x40);
            }
            CHECK_EQ(d.actions.SwingFrame(), 2);
            CHECK_EQ(d.state->transient.sword_charge, 0x100 + 5 * 0x20);
            d.player.Action() = 0;
            d.Frame(0x40);
            CHECK_EQ(d.actions.SwingFrame(), 3);
        }
        // A room's load mid-swing (InitPlayerForRoom clears the carry, not g_SwordSwingFrame): the
        // swing goes on in the new room (the scenarios' traces end at a room change)
        {
            Direct d(Facing::NORTH_EAST);
            d.Frame(0x40);
            d.Frame(0x40);
            d.actions.OnRoomLoad();
            d.Frame(0x40);
            CHECK_EQ(d.actions.SwingFrame(), 3);
            CHECK_EQ(d.player.Action() & 0x0700, 0x0100);
        }
        // Cursed, or attack-locked: no swing, the meter fills
        for (const bool curse : {false, true})
        {
            Direct d(Facing::NORTH_EAST);
            if (curse)
            {
                d.state->status = static_cast<uint8_t>(1u << GameState::STATUS_CURSE);
            }
            else
            {
                d.state->transient.attack_locked = true;
            }
            d.Frame(0x40);
            CHECK_EQ(d.actions.SwingFrame(), 0);
            CHECK(d.actions.Sounds().empty());
            CHECK_EQ(d.state->transient.sword_charge, 0x20);
        }
    }

    // The meter: base, ring and statue rates, held at full; the cost unless the statue's timer runs
    // or no sword is held (then no fill either); the priming every swing (the swords that prime
    // themselves, others the default; nothing below prime_at)
    void TestCharge()
    {
        const ActionRules rules = MakeRules();
        {
            Direct d(Facing::NORTH_EAST);
            d.Frame(0);
            CHECK_EQ(d.state->transient.sword_charge, 0x20);
            d.state->equipped[GameState::RING] = 0x10;
            d.Frame(0);
            CHECK_EQ(d.state->transient.sword_charge, 0x80);
            d.state->equipped[GameState::RING] = 0x0F;
            d.Frame(0);
            CHECK_EQ(d.state->transient.sword_charge, 0xC0);
            d.state->transient.combat.golden_statue_timer = 2;
            d.Frame(0);
            CHECK_EQ(d.state->transient.sword_charge, 0xAC0);
            CHECK_EQ(d.state->transient.combat.golden_statue_timer, 1);
            d.state->transient.sword_charge = 0x31FF;
            d.Frame(0);
            CHECK_EQ(d.state->transient.sword_charge, 0x3200);
            CHECK_EQ(d.state->transient.combat.golden_statue_timer, 0);
            d.Frame(0);
            CHECK_EQ(d.state->transient.sword_charge, 0x3200);
            // The swing with the statue's timer running: no cost
            d.state->transient.combat.golden_statue_timer = 5;
            d.Frame(0x40);
            CHECK_EQ(d.state->transient.sword_charge, 0x3200);
            CHECK_EQ(d.state->transient.combat.golden_statue_timer, 5);
            CHECK_EQ(d.state->transient.combat.charged_sword, 2);
        }
        {
            // No sword: neither fill nor cost; the swing all the same
            Direct d(Facing::NORTH_EAST);
            d.state->equipped[GameState::SWORD].reset();
            d.state->transient.sword_charge = 0x3200;
            d.Frame(0x40);
            CHECK_EQ(d.actions.SwingFrame(), 1);
            CHECK_EQ(d.state->transient.sword_charge, 0x3200);
            CHECK_EQ(d.state->transient.combat.charged_sword, 2); // The default, the meter full
        }
        for (uint8_t sword = 0; sword < 8; ++sword)
        {
            const bool own = sword == 1 || sword == 3 || sword == 4;
            CHECK_EQ(PlayerActions::PrimedSword(rules.sword, 0x3200, sword), own ? sword : 2);
            CHECK_EQ(PlayerActions::PrimedSword(rules.sword, 0x31FF, sword), 0);
        }
        // The cost: less, or 0 below it
        const auto state = MakeState();
        state->transient.sword_charge = 0x7000;
        PlayerActions::DecreaseSwordCharge(*state, 0x6400);
        CHECK_EQ(state->transient.sword_charge, 0x0C00);
        PlayerActions::DecreaseSwordCharge(*state, 0x6400);
        CHECK_EQ(state->transient.sword_charge, 0);
    }

    void TestTextPress()
    {
        // HeadlessText's prompt: A held from the press doesn't close it; let go, then pressed, it does
        RoomGraphics room = MakeRoom(ROOM);
        room.entities.push_back(Chest(16, 15, 7, 0x3F));
        Run run(std::move(room), Facing::NORTH_EAST, 0, 2);
        run.session->OnTick({});
        int frames = run.RunAction(A(), 60);
        CHECK_EQ(frames, 60); // Still showing
        CHECK(run.session->IsMidFrame());
        run.session->OnTick({});
        run.session->OnTick(A());
        frames = 0;
        while (run.session->IsMidFrame() && frames < 10)
        {
            run.session->OnTick(A());
            ++frames;
        }
        CHECK_EQ(frames, 2 + 0); // The close's 2, then the game: A held through the close doesn't act again
        CHECK(!run.session->GetEvents().action_started);
    }
    // --- The review's gaps: rules each a one-line difference from the disassembly ---

    // A Direct with the archive-like data (characters, types, shops), for the paths that read them
    struct FullDirect : Direct
    {
        Fixture fixture;
        explicit FullDirect(Facing facing) : Direct(facing)
        {
            const RoomEntities::Data entity_data = MakeEntityData(fixture);
            actions = PlayerActions(PlayerActions::Data{entity_data.actions, entity_data.room_characters, entity_data.types,
                                                        entity_data.rules, entity_data.room_shop});
            state->original_room = ROOM;
            fixture.characters[ROOM] = {300, 301};
        }
        SpriteList& Bodies() { return player.GetSprites(); }
    };

    // CheckPickUpEntity's rules on hand-made bodies (the player at (16, 16) facing north-east):
    // - _puUnderLoop takes a liftable sprite resting on the player (SpriteUnderneath 0) unless it
    //   is hidden (btst #SF_HIDDEN: a hidden one is passed over, the press goes on to the swing);
    // - the front scan takes a liftable talkable sprite only if it faces the player (its facing ^ $80
    //   the player's): one facing away is talked to instead (here: no characters' speaker, silent);
    // - _carryUpdate's cmpi.b #$7F,X: a carried sprite parked by its X byte alone ends the carry
    void TestPickUpRules()
    {
        for (const bool hidden : {false, true})
        {
            FullDirect d(Facing::NORTH_EAST);
            SpriteBody crate = Body(264, 264, d.Bodies()[0].box.z_end + 1);
            crate.interact = SpriteBody::IF_LIFTABLE;
            crate.underneath = 0;
            if (hidden)
            {
                crate.state_flags |= SpriteBody::SF_HIDDEN;
            }
            d.Bodies().push_back(crate);
            d.room.entities.push_back(Placed(CRATE_TYPE, 16, 16));
            d.Frame(0x40);
            const std::string what = hidden ? "hidden on the head" : "on the head";
            CHECK_MSG(d.actions.Carried() == (hidden ? std::nullopt : std::optional<int>(1)), what + ": taken unless hidden");
            CHECK_MSG(d.actions.SwingFrame() == (hidden ? 1 : 0), what + ": else the swing");
        }
        for (const uint8_t facing : {SpriteBody::FACING_SW, SpriteBody::FACING_NE, SpriteBody::FACING_SE})
        {
            FullDirect d(Facing::NORTH_EAST);
            SpriteBody talker = Body(264, 248, 0, 8, 16, facing);
            talker.interact = SpriteBody::IF_LIFTABLE | PlayerActions::IF_TALKABLE;
            d.Bodies().push_back(talker);
            d.room.entities.push_back(Placed(TALKER_TYPE, 16, 15));
            d.Frame(0x40);
            const bool faces = facing == SpriteBody::FACING_SW;
            CHECK_MSG(d.actions.Carried() == (faces ? std::optional<int>(1) : std::nullopt),
                      "a liftable talker facing " + std::to_string(facing) + ": lifted only facing the player");
        }
        for (const SpriteBody::Parked parked : {SpriteBody::Parked::X, SpriteBody::Parked::XY})
        {
            FullDirect d(Facing::NORTH_EAST);
            SpriteBody crate = Body(264, 248);
            crate.interact = SpriteBody::IF_LIFTABLE;
            d.Bodies().push_back(crate);
            d.room.entities.push_back(Placed(CRATE_TYPE, 16, 15));
            d.Frame(0x40);
            CHECK(d.actions.Carried() == std::optional<int>(1));
            d.Frame(0);
            CHECK_EQ(d.actions.CarryPhase(), 2);
            d.Bodies()[1].parked = parked;
            d.Frame(0);
            const std::string what = parked == SpriteBody::Parked::X ? "parked by X" : "parked";
            CHECK_MSG(d.actions.CarryPhase() == 0 && !d.actions.Carried(), what + ": the carry over");
        }
    }

    // _putDown on a moving platform: PutDownObject, PutDownItem for an object on Item; the delay
    // ($FF) when the platform faces the other way from the player (comes at them), else 0
    void TestPlatformPutDownWord()
    {
        const ActionRules rules = MakeRules();
        const uint8_t facings[4] = {SpriteBody::FACING_NE, SpriteBody::FACING_SE, SpriteBody::FACING_SW, SpriteBody::FACING_NW};
        for (const uint8_t player : facings)
        {
            for (const uint8_t platform : facings)
            {
                for (const uint8_t command : {uint8_t{0}, uint8_t{0x2E}})
                {
                    const uint16_t word = PlayerActions::PlatformPutDownWord(rules, command, player, platform);
                    const uint8_t expected_cmd = command == 0x2E ? 0x32 : 0x16;
                    const uint8_t expected_param = static_cast<uint8_t>(player ^ 0x80) == platform ? 0xFF : 0;
                    CHECK_MSG(word == (expected_param << 8 | expected_cmd),
                              "player " + std::to_string(player) + ", platform " + std::to_string(platform) + ", command " +
                                  std::to_string(command) + ": " + std::to_string(word));
                }
            }
        }
    }

    // GetSpriteDialogue passes over only a sprite parked at $7F7F (both bytes): a shopkeeper parked
    // by its X byte alone still speaks for the shop
    void TestShopKeeperParked()
    {
        for (const SpriteBody::Parked parked : {SpriteBody::Parked::NO, SpriteBody::Parked::X, SpriteBody::Parked::XY})
        {
            FullDirect d(Facing::NORTH_EAST);
            d.fixture.shops[ROOM] = MassanShop();
            SpriteBody keeper = Body(200, 200);
            keeper.interact = PlayerActions::IF_TALKABLE;
            keeper.parked = parked;
            d.Bodies().push_back(keeper);
            d.room.entities.push_back(Placed(TALKER_TYPE, 12, 12));
            d.Frame(0);
            const bool spoke = d.actions.RunShopEvent(d.action_room, PlayerActions::ShopEvent::ENTER);
            CHECK_MSG(spoke == (parked != SpriteBody::Parked::XY), "a keeper parked " + std::to_string(static_cast<int>(parked)));
        }
    }

    // RoomSession's FinishGameFrame keeps each entity's last action (PrevAction, as UpdateSpriteFrame
    // writes it): a crate falling has ACT_FALL there after the frame
    void TestEntityPrevAction()
    {
        RoomGraphics room = MakeRoom(ROOM);
        RoomEntity crate = Placed(CRATE_TYPE, 14, 14);
        crate.position.z = 0x60;
        room.entities.push_back(crate);
        Run run(std::move(room), Facing::NORTH_EAST);
        bool fell = false;
        for (int k = 0; k < 4; ++k)
        {
            run.session->OnTick({});
            const SpriteBody& body = run.session->GetBodies()[1];
            fell = fell || (body.action & SpriteBody::ACT_FALL);
            CHECK_MSG(body.prev_action == body.action, "frame " + std::to_string(k) + ": the action kept as the previous");
        }
        CHECK_MSG(fell, "the crate fell");
    }

    // InitPlayerForRoom cancels a carry in progress: through a door holding a crate, the player's
    // carry bits ($00C0) are gone as the new room loads, and its frame isn't a carry's pose
    // A talk's queued cutscene (_processPendingDialogue) through the scripts' seam: one that returns
    // lets the talk go on (the talker turned back, the press's mask kept); one that abandons the
    // talk (the cutscene's RTS past it) drops the rest of it (no turn back) and puts the latch and
    // the meter back as they were before the press. A script that queues nothing starts none.
    struct TalkScripts : ActionScripts
    {
        PlayerActions* actions = nullptr;
        uint16_t queue = 0xFFFF;
        bool abandon = false;
        // The cutscene loads a room on its first frame (OnRoomLoad with this), then takes load_frames
        std::optional<bool> load;
        int load_frames = 0;
        int steps = 0; // The cutscene's calls
        std::vector<uint16_t> started;
        Run Character(const Speaker&, std::string&) override
        {
            return [this](const Joypad&, ActionSequence::Frame&) {
                actions->Ram().pending_cutscene = queue; // the script's Cutscene: n
                return false;
            };
        }
        Run Shop(const Speaker&, uint16_t, int, std::optional<int>, std::string& why) override
        {
            why = "none";
            return {};
        }
        Run GainItem(std::string& why) override
        {
            why = "none";
            return {};
        }
        Run Cutscene(uint16_t id, bool, std::function<void()> abandoned, std::string&) override
        {
            started.push_back(id);
            return [this, abandoned](const Joypad&, ActionSequence::Frame&) {
                if (++steps == 1 && load)
                {
                    actions->OnRoomLoad(*load);
                }
                if (load && steps <= load_frames)
                {
                    return true;
                }
                if (abandon && abandoned)
                {
                    abandoned();
                }
                return false;
            };
        }
        std::optional<uint16_t> FoundString(uint16_t, uint16_t) override { return std::nullopt; }
    };

    void TestTalkCutsceneAbandon()
    {
        for (const int how : {0, 1, 2}) // none queued, one that returns, one that abandons
        {
            FullDirect d(Facing::NORTH_EAST);
            TalkScripts scripts;
            scripts.actions = &d.actions;
            scripts.queue = how == 0 ? 0xFFFF : 7;
            scripts.abandon = how == 2;
            d.action_room.scripts = &scripts;
            SpriteBody talker = Body(264, 248, 0, 8, 16, SpriteBody::FACING_NW);
            talker.interact = PlayerActions::IF_TALKABLE;
            d.Bodies().push_back(talker);
            RoomEntity placed = Placed(TALKER_TYPE, 16, 15, Facing::NORTH_WEST);
            placed.dialogue = 1;
            d.room.entities.push_back(placed);
            d.Frame(0x40);
            CHECK(d.actions.TalkingEntity() == 1);
            ActionSequence::Frame frame;
            int frames = 0;
            while (!d.actions.Sequence().Empty() && frames < 50)
            {
                d.actions.Sequence().Step(nullptr, nullptr, Joypad{}, frame);
                ++frames;
            }
            const std::string what = how == 0 ? "no cutscene queued" : how == 1 ? "a cutscene that returns" : "a cutscene that abandons";
            CHECK_MSG(d.actions.Sequence().Empty(), what + ": the talk over");
            CHECK_MSG(scripts.started == (how == 0 ? std::vector<uint16_t>{} : std::vector<uint16_t>{7}), what + ": the cutscenes started");
            const uint8_t facing = d.Bodies()[1].facing & SpriteBody::FACING_MASK;
            CHECK_MSG(facing == (how == 2 ? SpriteBody::FACING_SW : SpriteBody::FACING_NW),
                      what + ": the talker " + (how == 2 ? "still facing the player" : "turned back") + " (" + std::to_string(facing) + ")");
            CHECK_MSG(d.actions.SwordButtonMask() == (how == 2 ? 0x00 : 0x60), what + ": the latch (" + std::to_string(d.actions.SwordButtonMask()) + ")");
        }
    }

    // A talk's cutscene that loads a room and holds its frames: it runs in the talk's sequence, which
    // goes on with it alone (OnRoomLoad's keep_running), the talker not turned back, whether it says
    // it abandons the talk (the pad of the press back too, unmasked, with the latch and the meter) or
    // not; any other room load drops the sequence, what runs in it too
    void TestTalkCutsceneRoomLoad()
    {
        enum class How { ABANDONS, RETURNS, OTHER_LOAD };
        for (const How how : {How::ABANDONS, How::RETURNS, How::OTHER_LOAD})
        {
            const std::string what = how == How::ABANDONS ? "a load and an abandon" : how == How::RETURNS ? "a load alone" : "a door's load";
            FullDirect d(Facing::NORTH_EAST);
            TalkScripts scripts;
            scripts.actions = &d.actions;
            scripts.queue = 7;
            scripts.abandon = how == How::ABANDONS;
            scripts.load = how != How::OTHER_LOAD;
            scripts.load_frames = 3;
            d.action_room.scripts = &scripts;
            SpriteBody talker = Body(264, 248, 0, 8, 16, SpriteBody::FACING_NW);
            talker.interact = PlayerActions::IF_TALKABLE;
            d.Bodies().push_back(talker);
            RoomEntity placed = Placed(TALKER_TYPE, 16, 15, Facing::NORTH_WEST);
            placed.dialogue = 1;
            d.room.entities.push_back(placed);
            d.state->transient.sword_charge = 0x100;
            CHECK_MSG(d.Frame(0x41) == 0x40, what + ": the press's pad masked for the talk");
            ActionSequence::Frame frame;
            int frames = 0;
            while (d.actions.Sequence().Step(nullptr, nullptr, Joypad{}, frame) && frames < 50)
            {
                ++frames;
            }
            CHECK_MSG(d.actions.Sequence().Empty(), what + ": the talk over");
            // The turn's frame, then the load's (another load's: the frame it came in)
            CHECK_MSG(scripts.steps == (how == How::OTHER_LOAD ? 1 : 4), what + ": the cutscene's calls (" + std::to_string(scripts.steps) + ")");
            CHECK_MSG(frames == (how == How::OTHER_LOAD ? 2 : 4), what + ": the frames taken (" + std::to_string(frames) + ")");
            CHECK_MSG((d.Bodies()[1].facing & SpriteBody::FACING_MASK) == SpriteBody::FACING_SW, what + ": the talker not turned back");
            CHECK_MSG(!d.actions.TalkingEntity(), what + ": no talker in the new room");
            const bool abandons = how == How::ABANDONS;
            CHECK_MSG(PlayerActions::Bits(d.player.FramePad()) == (abandons ? 0x41 : 0x40), what + ": the pad (" +
                                                                                               std::to_string(PlayerActions::Bits(d.player.FramePad())) + ")");
            CHECK_MSG(d.actions.SwordButtonMask() == (abandons ? 0x00 : 0x60), what + ": the latch");
            CHECK_MSG(d.state->transient.sword_charge == 0x100 || !abandons, what + ": the meter");
        }
    }

    void TestCarryRoomChange()
    {
        DoorRun run;
        RoomGraphics shop = ShopRoom(SHOP_ROOM);
        shop.info.is_shop = false;
        SetCell(shop, 16, 16, 0x0002);
        SetCell(shop, 18, 16, 0x0006);
        RoomWarp warp;
        warp.x = 18;
        warp.y = 16;
        warp.target = OUTSIDE;
        warp.target_x = 16;
        warp.target_y = 16;
        shop.warps.push_back(warp);
        shop.entities.push_back(Placed(CRATE_TYPE, 16, 15));
        run.rooms[SHOP_ROOM] = shop;
        run.rooms[OUTSIDE] = ShopRoom(OUTSIDE);
        run.Start(SHOP_ROOM, {16, 16, 8, 8, 0, Facing::NORTH_EAST});
        run.Tick({});
        run.Tick(Up(A()));
        for (int k = 0; k < 40; ++k)
        {
            run.Tick({});
        }
        CHECK_EQ(run.session->GetActions().CarryPhase(), 0x17);
        Joypad out;
        out.down = out.right = true;
        bool arrived = false;
        for (int k = 0; k < 200 && !arrived; ++k)
        {
            run.Tick(run.session->IsChangingRoom() ? Joypad{} : out);
            arrived = run.session->GetRoomIndex() == OUTSIDE;
        }
        CHECK(arrived);
        // The load's frame: the bits cleared, the pose not a carry's (animations 4-7, 10-13)
        CHECK_EQ(run.session->GetPlayer().GetState().action & 0x00C0, 0);
        const unsigned animation = run.session->GetPlayer().GetPose().animation;
        CHECK_MSG(!(animation >= 4 && animation <= 7) && !(animation >= 10 && animation <= 13),
                  "the arrival's pose: animation " + std::to_string(animation));
        CHECK_EQ(run.session->GetActions().CarryPhase(), 0);
    }

    // --- (Shop events 240/241) The wholesaler's cutscenes through the session ---
    //
    // The cutscenes (Cutscene240 and Cutscene241's shapes, as the archive has them), by index
    enum ShopCutscene : uint8_t
    {
        CS_WELCOME,    // shop_event: welcome (Cutscene240)
        CS_LEAVE,      // Cutscene241: playback 3, Player_Action+1 & $C0 == $C0 the steal, else a frame and the farewell
        CS_PICK_UP,    // shop_event: pick_up (no such CSA: refused)
        CS_LUA_START,  // Lua: cutscene.start(CS_WELCOME), cutscene.start(CS_LUA_RUN)
        CS_LUA_RUN,    // Lua: cutscene.run(CS_WELCOME)
    };
    std::shared_ptr<const Landstalker::Cutscenes::CutsceneSet> MakeShopCutscenes()
    {
        namespace Cs = Landstalker::Cutscenes;
        const std::vector<std::string> bodies = {
            "  - shop_event: welcome\n",
            "  - playback: {start: 3}\n  - let: {d0: {from: {player: action1}}}\n  - let: {d0: {local: d0, and: 0xC0}}\n"
            "  - if: {local: d0, eq: 0xC0}\n    then:\n      - shop_event: steal\n    else:\n      - wait: 1\n"
            "      - shop_event: farewell\n",
            "  - shop_event: pick_up\n",
            "  - wait: 1\n",
            "  - wait: 1\n",
        };
        auto set = std::make_shared<Cs::CutsceneSet>();
        for (std::size_t k = 0; k < bodies.size(); ++k)
        {
            set->cutscenes.push_back(Cs::FromYaml("Index: " + std::to_string(k) + "\nDo:\n" + bodies[k], Cs::FileName(static_cast<int>(k))));
        }
        set->cutscenes[CS_LUA_START].body = Cs::Value::List();
        set->cutscenes[CS_LUA_START].lua = "cutscene.start(" + std::to_string(CS_WELCOME) + ")\ncutscene.start(" + std::to_string(CS_LUA_RUN) + ")\n";
        set->cutscenes[CS_LUA_RUN].body = Cs::Value::List();
        set->cutscenes[CS_LUA_RUN].lua = "cutscene.run(" + std::to_string(CS_WELCOME) + ")\n";
        return set;
    }

    // The callers' scripts, after MakeEntityData's three: StartLoCutscene n, then SetFlag (flag 8 +
    // the script's place, the caller's next command), Pause 0; the leaver pauses first (time to lift)
    constexpr uint8_t BHV_START_LO = 0x40, BHV_SET_FLAG = 0x41;
    enum ShopCaller : uint16_t
    {
        CALL_WELCOME = 3, // flag 8 after it
        CALL_LEAVE,       // Pause 60 first; flag 9 after it
        CALL_PICK_UP,     // flag 10 after it
        CALL_LUA,         // flag 11 after it
    };
    RoomEntities::Data MakeShopCutsceneData(Fixture& fixture)
    {
        RoomEntities::Data data = MakeEntityData(fixture);
        // MakeEntityData's commands and scripts, and the callers'
        BehaviourProgram::Commands commands;
        commands[0] = BehaviourProgram::Command{"Pause", 2, 0};
        commands[0x10] = BehaviourProgram::Command{"ThrownObject", 2, 0};
        commands[0x16] = BehaviourProgram::Command{"PutDownObject", 2, 0};
        commands[0x2E] = BehaviourProgram::Command{"Item", 1, 0};
        commands[0x2F] = BehaviourProgram::Command{"ThrownItem", 2, 0};
        commands[0x32] = BehaviourProgram::Command{"PutDownItem", 2, 0};
        commands[0x55] = BehaviourProgram::Command{"SpecialAnimation", 2, 0};
        commands[BHV_START_LO] = BehaviourProgram::Command{"StartLoCutscene", 2, 0};
        commands[BHV_SET_FLAG] = BehaviourProgram::Command{"SetFlag", 3, 0};
        const std::vector<std::vector<uint8_t>> scripts = {
            {0, 0},
            {0x2E},
            {0, 0xF0},
            {BHV_START_LO, CS_WELCOME, BHV_SET_FLAG, 1, 0, 0, 0},
            {0, 60, BHV_START_LO, CS_LEAVE, BHV_SET_FLAG, 1, 1, 0, 0},
            {BHV_START_LO, CS_PICK_UP, BHV_SET_FLAG, 1, 2, 0, 0},
            {BHV_START_LO, CS_LUA_START, BHV_SET_FLAG, 1, 3, 0, 0},
        };
        std::vector<std::size_t> lengths;
        std::vector<uint8_t> bytes;
        for (const auto& script : scripts)
        {
            lengths.push_back(script.size());
            bytes.insert(bytes.end(), script.begin(), script.end());
        }
        data.behaviours = std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram(lengths, bytes, commands), {}, {}});
        // The Lua CS_LUA_START and CS_LUA_RUN need (the shop hook is EV-240-hook's, with the archive's scripts)
        auto library = std::make_shared<script::ScriptLibrary>();
        library->api = script::API_LEVEL;
        library->limits.instructions = 5000;
        library->limits.memory = 0x8000000;
        script::Check(*library);
        data.scripts = library;
        return data;
    }

    // A shop room (in the Shops list, the original room's ShopScript record and characters): the
    // shopkeeper (dialogue slot 0) and the caller (no dialogue, behaviour caller); a crate in front of
    // the player (16, 16 facing NE) to lift
    struct ShopCutsceneRun
    {
        Fixture fixture;
        std::shared_ptr<GameState> state = MakeState();
        HeadlessText text;
        TestMusicClock clock{2};
        std::unique_ptr<RoomSession> session;
        std::vector<std::string> shop_events;
        std::vector<int> text_frames; // The ticks (from 0) that printed a text
        int ticks = 0;
        explicit ShopCutsceneRun(uint16_t caller, int prompt_frames = 3, bool record = true) : text(prompt_frames)
        {
            fixture.characters[SHOP_ROOM] = {300};
            if (record)
            {
                fixture.shops[SHOP_ROOM] = MassanShop();
            }
            session = std::make_unique<RoomSession>([](uint16_t index) { return MakeRoom(index); }, MakePhysics(), MakeInputPlayback(), MUSIC,
                                                    MakeShopCutsceneData(fixture), state);
            session->SetTextHost(&text);
            session->SetMusicClock(&clock);
            session->SetCutscenes(MakeShopCutscenes());
            RoomGraphics room = ShopRoom(SHOP_ROOM);
            RoomEntity call = Placed(TALKER_TYPE, 19, 19);
            call.has_dialogue = false;
            call.dialogue = 1;
            call.behaviour = caller;
            room.entities.push_back(call);
            room.entities.push_back(Placed(CRATE_TYPE, 16, 15));
            state->original_room = SHOP_ROOM;
            session->Enter(std::move(room), EntityPosition{16, 16, 8, 8, 0, Facing::NORTH_EAST});
        }
        void Tick(const Joypad& pad = {})
        {
            const std::size_t printed = text.printed.size();
            session->OnTick(pad);
            if (const auto& event = session->GetEvents().shop_event)
            {
                shop_events.push_back(*event);
            }
            if (text.printed.size() != printed)
            {
                text_frames.push_back(ticks);
            }
            ++ticks;
        }
        bool Flag(uint16_t flag) const { return state->flags.IsSet(flag); }
        std::size_t Logs(const std::string& part) const
        {
            return static_cast<std::size_t>(std::count_if(fixture.log.begin(), fixture.log.end(),
                                                           [&part](const std::string& line) { return line.find(part) != std::string::npos; }));
        }
    };

    void TestShopCutscenes()
    {
        // The welcome (Cutscene240, Behaviour602's first command): the shop's event (OnEnter) in
        // the cutscene's first frame, RunShopEvent's frames from it (the box's opening, its text by
        // the original room's character on the 4th, shown 3 frames, its closing), the game stopped
        // through them (the pad not read: no step); the caller's next command (SetFlag) in the frame
        // after the last, not before
        int from_text = 0;
        {
            ShopCutsceneRun run(CALL_WELCOME);
            Joypad walk;
            walk.up = true;
            run.Tick(walk);
            const EntityPosition before = run.session->GetPlayer().GetPosition();
            CHECK(run.shop_events == std::vector<std::string>({"OnEnter"}));
            CHECK(run.session->InCutscene() && !run.Flag(8));
            while (run.session->InCutscene() && run.ticks < 30)
            {
                CHECK_MSG(!run.Flag(8), "tick " + std::to_string(run.ticks) + ": the caller waits for the box");
                run.Tick(walk);
            }
            CHECK_MSG(run.ticks == 9, "the welcome's frames: " + std::to_string(run.ticks) + " ticks to the caller's");
            CHECK(run.text_frames == std::vector<int>({3}));
            CHECK(run.text.printed.size() == 1 && run.text.printed[0].kind == TextRequest::Kind::SHOP &&
                  run.text.printed[0].speaker == std::optional<uint16_t>(300) && run.text.printed[0].text.find("OnEnter") != std::string::npos);
            CHECK(run.Flag(8));
            CHECK(run.shop_events.size() == 1);
            from_text = run.text_frames.empty() ? -1 : run.ticks - run.text_frames.front();
            // (Frozen, the pad held: no step; the last is the rest of the first frame, past its walk)
            CHECK_EQ(run.session->GetPlayer().GetPosition().y, before.y);
        }
        // The same welcome by the door (CheckShopEnter, after DoorWarp's fade in): the same frames
        // from its text to the game's (the opening before it differs: the door's SHOP step)
        {
            DoorRun run;
            RoomGraphics outside = ShopRoom(OUTSIDE);
            SetCell(outside, 16, 13, 0x0001);
            RoomWarp warp;
            warp.x = 16;
            warp.y = 13;
            warp.target = SHOP_ROOM;
            warp.target_x = 16;
            warp.target_y = 18;
            outside.warps.push_back(warp);
            run.rooms[OUTSIDE] = outside;
            run.rooms[SHOP_ROOM] = ShopRoom(SHOP_ROOM);
            run.fixture.characters[SHOP_ROOM] = {300};
            run.fixture.characters[OUTSIDE] = {400};
            run.fixture.shops[SHOP_ROOM] = MassanShop();
            run.text.prompt_frames = 3;
            run.Start(OUTSIDE, {16, 16, 8, 8, 0, Facing::NORTH_EAST});
            Joypad in;
            in.up = in.right = true;
            int frames = 0;
            bool shown = false;
            for (int k = 0; k < 200 && !(shown && !run.session->IsBusy() && !run.session->IsMidFrame()); ++k)
            {
                const std::size_t printed = run.text.printed.size();
                run.Tick(run.session->IsChangingRoom() || shown ? Joypad{} : in);
                shown = shown || run.text.printed.size() != printed;
                frames += shown;
            }
            CHECK(run.shop_events == std::vector<std::string>({"OnEnter"}));
            CHECK_MSG(frames == from_text, "the door's welcome: " + std::to_string(frames) + " frames from its text, the cutscene's " +
                                               std::to_string(from_text));
        }
        // Cutscene241 not carrying: the playback started (DoorSW's word, held through the frames the
        // game is stopped and the caller's frame, the rest of the frame it started in), a frame
        // (FlushDMACopyQueue), then the farewell (OnLeave): the welcome's frames and one; then
        // DoorSW's 17 frames played and the pad live on the 18th. No gold, no flag but the caller's.
        {
            ShopCutsceneRun run(CALL_LEAVE);
            const uint16_t gold = run.state->gold;
            while (!run.session->InCutscene() && run.ticks < 80)
            {
                run.Tick();
            }
            const int start = run.ticks - 1;
            CHECK_EQ(start, 60);
            CHECK(run.shop_events.empty() && run.text.printed.empty());
            CHECK_EQ(run.session->GetPlayback().Word(), 0x0612);
            run.Tick();
            CHECK(run.shop_events == std::vector<std::string>({"OnLeave"}));
            while (run.session->InCutscene() && run.ticks < 120)
            {
                CHECK_EQ(run.session->GetPlayback().Word(), 0x0612);
                run.Tick();
            }
            CHECK(run.text_frames == std::vector<int>({start + 4}));
            CHECK(run.text.printed.size() == 1 && run.text.printed[0].text.find("OnLeave") != std::string::npos);
            CHECK_MSG(run.ticks - start == 10, "the farewell's frames: " + std::to_string(run.ticks - start));
            CHECK(run.Flag(9));
            CHECK_EQ(run.session->GetPlayback().Word(), 0x0612);
            int played = 0;
            for (int k = 0; k < 40; ++k)
            {
                run.Tick();
                if (run.session->GetPlayback().Word() == 0)
                {
                    break;
                }
                ++played;
                CHECK_MSG(run.session->GetPlayer().GetState().action & 2, "DoorSW's frame " + std::to_string(played) + " walks");
            }
            CHECK_MSG(played == 17, "DoorSW's frames after the box: " + std::to_string(played));
            CHECK_EQ(run.state->gold, gold);
            CHECK(run.shop_events.size() == 1);
        }
        // Carrying (Player_Action+1's $C0, the crate held): the steal (OnSteal) in the cutscene's
        // first frame, no FlushDMACopyQueue frame (the welcome's frames); the crate still carried
        {
            ShopCutsceneRun run(CALL_LEAVE);
            run.Tick();
            run.Tick(Up(A()));
            while (!run.session->InCutscene() && run.ticks < 80)
            {
                run.Tick();
            }
            const int start = run.ticks - 1;
            CHECK_EQ(start, 60);
            CHECK_EQ(run.session->GetActions().CarryPhase(), 0x17);
            CHECK(run.shop_events == std::vector<std::string>({"OnSteal"}));
            while (run.session->InCutscene() && run.ticks < 120)
            {
                run.Tick();
            }
            CHECK(run.text_frames == std::vector<int>({start + 3}));
            CHECK(run.text.printed.size() == 1 && run.text.printed[0].text.find("OnSteal") != std::string::npos);
            CHECK_MSG(run.ticks - start == 9, "the steal's frames: " + std::to_string(run.ticks - start));
            CHECK(run.Flag(9));
            CHECK_EQ(run.session->GetActions().CarryPhase(), 0x17);
        }
        // A gate that fails (no ShopScript record for the original room): logged, no frame, no text;
        // the caller's next command in the same tick
        {
            ShopCutsceneRun run(CALL_WELCOME, 3, false);
            run.Tick();
            CHECK(!run.session->InCutscene() && run.Flag(8));
            CHECK(run.text.printed.empty());
            CHECK_EQ(run.Logs("has no ShopScript record"), 1u);
        }
        // An event the game's CSAs haven't (pick_up): the cutscene refused, its caller stopped on it
        {
            ShopCutsceneRun run(CALL_PICK_UP);
            run.Tick();
            run.Tick();
            CHECK(!run.session->InCutscene() && !run.Flag(10) && run.text.printed.empty());
            CHECK_EQ(run.Logs("a shop event other than welcome, farewell or steal"), 1u);
        }
        // Inside a talk (cutscene.start's, a talk's action: run inside the action sequence, which the
        // shop's own would replace): refused before it runs; reached at run time (a Lua body's
        // cutscene.run), a fault with its reason; no shop text either way
        {
            ShopCutsceneRun run(CALL_LUA);
            for (int k = 0; k < 8; ++k)
            {
                run.Tick();
            }
            CHECK(run.Flag(11));
            CHECK_EQ(run.Logs("cutscene.start(" + std::to_string(CS_WELCOME) + ") not run: it has a shop's event inside a talk"), 1u);
            CHECK(run.Logs("a shop's event over a running action sequence") > 0);
            CHECK(run.text.printed.empty() && run.shop_events.empty());
        }
        // The cutscene cut off mid-text (the room left from outside the game, RoomSession::Leave, or
        // another entered): the shop's text steps go with it, never printed
        for (const bool enter : {false, true})
        {
            ShopCutsceneRun run(CALL_WELCOME, 50);
            run.Tick();
            CHECK(run.session->InCutscene() && !run.session->GetActions().Sequence().Empty());
            if (enter)
            {
                run.session->Enter(MakeRoom(OUTSIDE), EntityPosition{16, 16, 8, 8, 0, Facing::NORTH_EAST});
            }
            else
            {
                run.session->Leave();
            }
            CHECK_MSG(!run.session->InCutscene() && run.session->GetActions().Sequence().Empty(),
                      enter ? "a room entered mid-text" : "the room left mid-text");
            for (int k = 0; enter && k < 5; ++k)
            {
                run.Tick();
            }
            CHECK(!run.session->IsMidFrame() && run.text.printed.empty());
        }
    }
}

int main()
{
    TestProbe();
    TestLatch();
    TestPlaybackMasks();
    TestPickUp();
    TestCarryPhases();
    TestPutDown();
    TestThrow();
    TestThrowHeadroom();
    TestGainItem();
    TestShopRoomItem();
    TestShopPriceAndSpecial();
    TestShopEvents();
    TestShopDoors();
    TestDebugMenuMap();
    TestDebugMenuFlags();
    TestDebugMenuRefused();
    TestChests();
    TestTalk();
    TestTextPress();
    TestSignTable();
    TestSigns();
    TestSwingSession();
    TestSwingDirect();
    TestCharge();
    TestPickUpRules();
    TestPlatformPutDownWord();
    TestShopKeeperParked();
    TestEntityPrevAction();
    TestCarryRoomChange();
    TestTalkCutsceneAbandon();
    TestTalkCutsceneRoomLoad();
    TestShopCutscenes();
    std::printf("player_actions_test: %d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed ? 1 : 0;
}
