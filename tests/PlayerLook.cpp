// player_look_test: the player's appearance (GameState::Transient::look) in the state and through
// RoomSession, on hand-made rooms, sheets and rules. Needs no ROM or archive.
// - a new game's is 0, and a load's InitLoadGameState makes it 0 (mapload.asm:96-124);
// - a room's load (GameRules::InitPlayerForRoomLook: CheckPocketsTransform, then InitPlayerForRoom's
//   clear of SpriteType): the form while the flag is set, AnimFlags kept; in a revert room the other
//   word, AnimFlags, the flag and the locks the rule's mask leaves; without the flag, SpriteType alone;
// - the session runs it at a game's load and at a debug one, not at a debug reload nor as the menu
//   closes, and says a revert changed the player's palette;
// - the player's entry of the sprite list: the sheet by their graphic, loaded where the game's
//   LoadSprites loads it (AC_FRAME_DIRTY, while they are drawn), the mark cleared there and not as the
//   sprites are listed again for the debug view; a sheet there isn't: nothing drawn, nothing broken;
// - a form's walk (4 frames, one every 5 frames), idle and jump by its AnimFlags; the sword's swing and
//   the climb leave it as it was;
// - a cutscene's rotation of them (RoomEntities::RotationPose, SetSpriteRotationAnimFlags) goes by
//   their graphic and AnimFlags: a sprite's own pose, the offset, the mirroring;
// - a form's collapse, whose pose lies past its sheet's end: drawn from the sheet of the graphic that has
//   it (ResolveGlobalPose), its pieces counted, the view given that sheet, hidden meanwhile or not; the
//   pose itself the game's words; the form's own sheet again with its next pose;
// - which graphic is their own, the hit effects that stop a form's flicker and the flip a room's load
//   leaves are the rules' values, and no others;
// - in the collapse's stall, AC_FRAME_DIRTY goes and a form's pose stays as the frame made it, its tiles
//   as they were; EB_RotatePlayer's writes, and their undo;
// - UpdatePlayerStatusEffects does nothing while AnimCtrl is the rules' skip_anim_ctrl.
// Exits 1 if a check fails.
#include "collision/Check.h"
#include "collision/PlaybackFixture.h"
#include "HeadlessWindow.h"

#include "ActionRules.h"
#include "RoomEntities.h"
#include "RoomSession.h"
#include "RoomView.h"
#include "SessionSprites.h"
#include "combat/Faint.h"
#include "combat/PlayerDamage.h"
#include "combat/Status.h"
#include "state/GameRules.h"

#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    constexpr uint16_t POCKETS_FLAG = 0x1C;
    constexpr uint8_t NIGEL = 0x00, POCKETS = 0x41, DOG = 0x4D, UNREAD = 0x55;
    constexpr uint8_t SPR_POCKETS = 0x7A;
    constexpr uint8_t MARK = PlayerLook::FRAME_DIRTY;
    constexpr uint16_t ROOM = 1, REVERT_ROOM = 5;
    const PlayerLook AS_DOG{1, DOG, 0, 1};

    std::shared_ptr<const GameStateRules> MakeRules(uint8_t locks_and = 0xF8)
    {
        GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100};
        rules.pockets = {POCKETS_FLAG, 0x0141, SPR_POCKETS, {REVERT_ROOM, 6, 7}, 0x0000, 0x00, locks_and};
        return std::make_shared<const GameStateRules>(rules);
    }

    std::shared_ptr<GameState> MakeState(uint8_t locks_and = 0xF8)
    {
        auto state = std::make_shared<GameState>(MakeRules(locks_and), [](uint16_t) -> uint8_t { return 9; });
        state->health = state->max_health = 0x1000;
        return state;
    }

    void Lock(GameState& state)
    {
        state.transient.pickup_locked = state.transient.attack_locked = state.transient.menu_locked = true;
    }

    void TestGameStart()
    {
        GameState state = GameRules::NewGame(MakeRules(), NewGameRules{}, [](uint16_t) -> uint8_t { return 9; });
        CHECK(state.transient.look == PlayerLook{});
        for (const PlayerLook look : {PlayerLook{1, 0, 0, 0}, PlayerLook{0, 1, 0, 0}, PlayerLook{0, 0, 1, 0}, PlayerLook{0, 0, 0, 1}})
        {
            state.transient.look = look;
            CHECK(!(look == PlayerLook{}));
            GameRules::InitLoadGameState(state);
            CHECK(state.transient.look == PlayerLook{});
        }
    }

    void TestRoomLoadRule()
    {
        {
            // The form, whatever they were: AnimFlags kept (a loaded game's 0, the scene's 1)
            for (const uint8_t flags : {uint8_t{0}, uint8_t{1}})
            {
                auto state = MakeState();
                state->flags.Set(POCKETS_FLAG);
                Lock(*state);
                state->transient.look = PlayerLook{0x80, DOG, 9, flags};
                CHECK(!GameRules::InitPlayerForRoomLook(*state, ROOM));
                CHECK(state->transient.look == (PlayerLook{1, POCKETS, 0, flags}));
                CHECK(state->flags.IsSet(POCKETS_FLAG));
                CHECK(state->transient.menu_locked && state->transient.attack_locked && state->transient.pickup_locked);
            }
        }
        for (const uint16_t room : {uint16_t{REVERT_ROOM}, uint16_t{6}, uint16_t{7}})
        {
            auto state = MakeState();
            state->flags.Set(POCKETS_FLAG);
            Lock(*state);
            state->transient.look = PlayerLook{1, POCKETS, SPR_POCKETS, 1};
            CHECK(GameRules::InitPlayerForRoomLook(*state, room));
            CHECK(state->transient.look == PlayerLook{});
            CHECK(!state->flags.IsSet(POCKETS_FLAG));
            CHECK(!state->transient.menu_locked && !state->transient.attack_locked && !state->transient.pickup_locked);
            // Once: the next such room finds the flag clear
            Lock(*state);
            CHECK(!GameRules::InitPlayerForRoomLook(*state, room));
            CHECK(state->transient.menu_locked);
        }
        {
            // Each lock by its own bit of the rule's mask (attack's left)
            auto state = MakeState(0xFA);
            state->flags.Set(POCKETS_FLAG);
            Lock(*state);
            CHECK(GameRules::InitPlayerForRoomLook(*state, REVERT_ROOM));
            CHECK(!state->transient.menu_locked && state->transient.attack_locked && !state->transient.pickup_locked);
        }
        {
            // The dog, no flag: kept, but for SpriteType
            auto state = MakeState();
            Lock(*state);
            state->transient.look = PlayerLook{0x81, DOG, DOG, 1};
            CHECK(!GameRules::InitPlayerForRoomLook(*state, REVERT_ROOM));
            CHECK(state->transient.look == (PlayerLook{0x81, DOG, 0, 1}));
            CHECK(state->transient.menu_locked);
        }
    }

    // The session's

    PhysicsRules MakePhysics()
    {
        PhysicsRules physics;
        physics.player_size = 8;
        physics.player_height = 31;
        physics.player_tile_source = 0x439E;
        physics.fall_steps = {1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
        physics.flat_top_sprite = 28;
        physics.non_hostile_test_blocks_permanent = true;
        physics.overlapping_player_moves = PhysicsRules::OverlappingMoves::TEST_NON_HOSTILE;
        return physics;
    }

    RoomGraphics MakeRoom(uint16_t index)
    {
        RoomGraphics room;
        room.info.index = room.info.original = index;
        room.map.heightmap_width = room.map.heightmap_height = 20;
        room.map.heightmap.assign(400, 0);
        return room;
    }

    const EntityPosition START{20, 20, 8, 8, 0, Facing::SOUTH_EAST};

    struct Session
    {
        std::shared_ptr<GameState> state = MakeState();
        RoomSession session;

        static RoomEntities::Data Data()
        {
            auto sheet = std::make_shared<SpriteSheet>();
            sheet->frame_width = sheet->frame_height = 16;
            sheet->origin_x = sheet->origin_y = 8;
            sheet->frames = {std::vector<uint8_t>(256, 1)};
            sheet->animations.assign(0x14, std::vector<uint16_t>(8, 0));
            auto actions = std::make_shared<ActionRules>();
            actions->sprite.own_graphic = NIGEL;
            actions->sprite.hurt_flicker_mask = 7;
            RoomEntities::Data data;
            data.rules = std::make_shared<EntitySpawnRules>();
            data.actions = actions;
            data.sheets = [sheet](uint8_t id) { return id == UNREAD ? nullptr : sheet; };
            return data;
        }
        // The forms' own sheets: two animations of four frames, each frame its own number of pieces
        static RoomEntities::Data SmallData()
        {
            RoomEntities::Data data = Data();
            auto sheet = std::make_shared<SpriteSheet>(*data.sheets(NIGEL));
            sheet->frames.assign(8, std::vector<uint8_t>(256, 1));
            sheet->animations = {{0, 1, 2, 3}, {4, 5, 6, 7}};
            sheet->pieces = {1, 2, 3, 4, 5, 6, 7, 8};
            data.sheets = [all = data.sheets, sheet](uint8_t id) { return id < POCKETS ? all(id) : id == UNREAD ? nullptr : sheet; };
            return data;
        }
        explicit Session(const PlayerLook& look = {}, bool pockets = false, RoomEntities::Data data = Data())
            : session([](uint16_t index) { return MakeRoom(index); }, MakePhysics(), MakeInputPlayback(), RoomMusic{}, std::move(data), state)
        {
            state->flags.Set(POCKETS_FLAG, pockets);
            state->transient.look = look;
            session.Enter(MakeRoom(ROOM), START);
        }
        int Drawn() const
        {
            const RoomSession::ShownSprite* shown = session.GetPlayerSprite();
            return shown ? shown->player_graphic : -1;
        }
        PlayerLook& Look() { return state->transient.look; }
    };

    void TestSessionLoads()
    {
        Session s({}, true);
        CHECK(s.Look() == (PlayerLook{1, POCKETS, 0, 0}));
        CHECK(s.session.GetPlayer().GetLook() == s.Look());
        CHECK_EQ(s.Drawn(), POCKETS);
        CHECK(!s.session.GetEvents().player_palette_changed);
        // (LoadRoom_0's UpdatePlayerSprite: a step of the idle cycle, which leaves the pose of a load:
        // unmirrored though they face SE)
        CHECK(!s.session.GetPlayer().GetPose().hflip);
        CHECK_EQ(s.session.GetPlayer().GetAnimation().GetPhase(), 1);
        Lock(*s.state);
        s.session.Enter(MakeRoom(REVERT_ROOM), START);
        CHECK(s.Look() == PlayerLook{});
        CHECK_EQ(s.Drawn(), NIGEL);
        CHECK(s.session.GetPlayer().GetPose().hflip);
        CHECK(s.session.GetEvents().player_palette_changed);
        CHECK(!s.state->transient.menu_locked);
        s.session.OnTick({});
        CHECK(!s.session.GetEvents().player_palette_changed);
        // The debug keys' load runs LoadRoom_0 too (the room cheat's); a reload for the engine's own ends
        // doesn't
        s.state->flags.Set(POCKETS_FLAG);
        s.session.Enter(MakeRoom(ROOM), START, RoomSession::EnterMode::DEBUG_RELOAD);
        CHECK(s.Look() == PlayerLook{});
        s.session.Enter(MakeRoom(ROOM), START, RoomSession::EnterMode::DEBUG);
        CHECK_EQ(s.Look().graphic, POCKETS);
        // The menu's close (LoadRoom) reloads the map, not the player
        s.state->flags.Clear(POCKETS_FLAG);
        s.Look() = PlayerLook{1, DOG, DOG, 1};
        Joypad start;
        start.start = true;
        s.session.OnTick(start);
        for (int i = 0; i < 60 && !s.session.InMenu(); ++i)
        {
            s.session.OnTick({});
        }
        CHECK(s.session.InMenu());
        s.state->flags.Set(POCKETS_FLAG);
        s.session.CloseMenu();
        for (int i = 0; i < 60; ++i)
        {
            s.session.OnTick({});
        }
        CHECK(!s.session.InMenu());
        CHECK(s.Look() == (PlayerLook{1, DOG, DOG, 1}));
        CHECK_EQ(s.Drawn(), DOG);
    }

    void TestSessionTiles()
    {
        Session s;
        CHECK_EQ(s.Drawn(), NIGEL);
        // A scene's word with the mark (move.w #$814D,(Player_AnimCtrl)): loaded by the frame's LoadSprites,
        // which clears the mark
        s.Look() = PlayerLook{MARK | 1, DOG, DOG, 1};
        s.session.OnTick({});
        CHECK(s.Look() == (PlayerLook{1, DOG, DOG, 1}));
        CHECK_EQ(s.Drawn(), DOG);
        CHECK(s.session.GetEvents().sprites_changed); // (The view is given the new graphic's sheet)
        CHECK_EQ(s.session.GetBodies()[0].graphic, DOG);
        CHECK_EQ(s.session.GetBodies()[0].anim_ctrl, 1);
        // Without it, the tiles stay until something marks them
        s.Look().graphic = POCKETS;
        s.session.OnTick({});
        CHECK(!s.session.GetEvents().sprites_changed);
        CHECK_EQ(s.Drawn(), DOG);
        // Listed again for the debug view: no LoadSprites
        s.Look().anim_ctrl = MARK | 1;
        s.session.SetShowHiddenEntities(true);
        CHECK_EQ(s.Look().anim_ctrl, MARK | 1);
        CHECK_EQ(s.Drawn(), DOG);
        s.session.SetShowHiddenEntities(false);
        s.session.OnTick({});
        CHECK_EQ(s.Look().anim_ctrl, 1);
        CHECK_EQ(s.Drawn(), POCKETS);
        // Marked while hidden (IF_NO_DRAW): cleared and not loaded
        s.state->transient.combat.no_draw = true;
        s.Look() = PlayerLook{MARK | 1, DOG, 0, 1};
        s.session.OnTick({});
        CHECK_EQ(s.Look().anim_ctrl, 1);
        CHECK_EQ(s.Drawn(), -1);
        s.state->transient.combat.no_draw = false;
        s.session.OnTick({});
        CHECK_EQ(s.Drawn(), POCKETS);
        // A graphic with no sheet
        s.Look() = PlayerLook{MARK | 1, UNREAD, 0, 1};
        s.session.OnTick({});
        CHECK_EQ(s.Drawn(), UNREAD);
        CHECK(s.session.GetSpriteSheet(UNREAD) == nullptr);
        CHECK(s.session.GetSpriteSheet(DOG) != nullptr);
    }

    void TestSessionPoses()
    {
        Session s(AS_DOG);
        const auto pose = [&s]() -> const SpritePose& { return s.session.GetPlayer().GetPose(); };
        // Idle facing SE: animation 1, mirrored once a pose is worked out (the load's leaves the
        // unmirrored TileSource: nothing changed)
        CHECK_EQ(pose().animation, std::size_t{1});
        Joypad pad;
        pad.right = pad.down = true;
        // Walking SE: AnimPhase counts a frame, a new pose each time it passes 7 by the struct's Speed
        // (0, so never by it: the walk's own steps), 4 frames around
        std::vector<std::size_t> frames;
        std::map<std::size_t, int> seen;
        for (int i = 0; i < 40; ++i)
        {
            s.session.OnTick(pad);
            frames.push_back(pose().frame);
            ++seen[pose().frame];
            CHECK(pose().hflip);
        }
        CHECK_EQ(seen.size(), std::size_t{4});
        for (std::size_t i = 20; i < frames.size(); ++i)
        {
            CHECK_EQ(frames[i], frames[i - 20]); // (4 frames of 5)
        }
        // Airborne, without jump frames (AnimFlags bit 2): as standing
        Joypad jump;
        jump.b = true;
        s.session.OnTick({});
        const SpritePose idle = pose();
        s.session.OnTick(jump);
        s.session.OnTick(jump);
        CHECK(s.session.GetPlayer().GetState().action & PlayerAnimation::JUMP);
        CHECK(pose().animation == idle.animation && pose().frame == idle.frame && pose().hflip == idle.hflip);
    }

    void TestCollapse()
    {
        // LoadPlayerSpecialAnimation's: AnimationIndex $44 or $48, AnimationFrame $4 to $10
        constexpr std::size_t COLLAPSE = 0x44 / 4;
        combat::FaintRules faint;
        faint.animation = 0x44;
        faint.stages = {0x02, 0x04, 0x06, 0x08};
        faint.frames = {0x4, 0x8, 0xC, 0x10};
        faint.end = 0x96;
        const auto start = [&faint](Session& s) {
            s.session.SetPlayerDamage(std::make_shared<const combat::PlayerDamageRules>(), std::make_shared<EquipmentRules>());
            s.session.SetFaintRules(std::make_shared<const combat::FaintRules>(faint));
            s.state->transient.combat.special_animation = 1; // PlayerDeath's
        };
        const auto shown = [](const Session& s) { return s.session.GetPlayerSprite()->pose; };
        {
            // Facing SE: animation 18. Two to a sheet: the ninth graphic after theirs, its first
            Session s(PlayerLook{1, POCKETS, 0, 1}, false, Session::SmallData());
            CHECK_EQ(s.Drawn(), POCKETS);
            start(s);
            for (std::size_t frame = 1; frame <= 3; ++frame)
            {
                s.session.OnTick({});
                CHECK_EQ(s.Drawn(), POCKETS + 9);
                CHECK_EQ(s.session.GetPlayerTilesGraphic(), POCKETS + 9);
                CHECK_EQ(s.session.GetEvents().sprites_changed, frame == 1);
                CHECK_EQ(shown(s).animation, std::size_t{0});
                CHECK_EQ(shown(s).frame, frame);
                CHECK_EQ(s.session.GetVdpEntries(), frame + 1); // (That frame's pieces)
                // The struct's words are the game's
                CHECK_EQ(s.session.GetPlayer().GetPose().animation, COLLAPSE + 1);
                CHECK_EQ(s.session.GetPlayer().GetPose().frame, frame);
                CHECK_EQ(s.Look().graphic, POCKETS);
                s.session.OnTick({});
                CHECK_EQ(s.Drawn(), POCKETS + 9);
                CHECK(!s.session.GetEvents().sprites_changed);
            }
            // The fifth frame of a list of four: the next list's first
            s.session.OnTick({});
            CHECK_EQ(s.Drawn(), POCKETS + 9);
            CHECK(shown(s).animation == 1 && shown(s).frame == 0);
            // The collapse over and a pose of their own
            s.state->transient.combat.special_animation = 0;
            s.state->transient.combat.no_rotate = false;
            s.Look().anim_ctrl |= MARK;
            s.session.OnTick({});
            CHECK_EQ(s.Drawn(), POCKETS);
            CHECK(s.session.GetEvents().sprites_changed);
            CHECK(shown(s).animation == 1 && shown(s).frame == 0);
        }
        {
            // Where the tables lead to a sheet that can't be read: as posed, for the form's own stand-in
            Session s(PlayerLook{1, DOG, 0, 1}, false, Session::SmallData());
            CHECK(DOG + 9 > UNREAD);
            start(s);
            s.session.OnTick({});
            CHECK_EQ(s.Drawn(), DOG);
            CHECK_EQ(shown(s).animation, COLLAPSE + 1);
        }
        {
            // Nigel's are in his own sheet
            Session s({}, false, Session::SmallData());
            start(s);
            s.session.OnTick({});
            CHECK_EQ(s.Drawn(), NIGEL);
            CHECK(shown(s).animation == COLLAPSE + 1 && shown(s).frame == 1);
        }
        {
            // The view keeps the sheet of the tiles loaded while the player is hidden: they show again
            // with nothing said
            Session s(PlayerLook{1, POCKETS, 0, 1}, false, Session::SmallData());
            start(s);
            s.session.OnTick({});
            RoomView view(HeadlessWindow(320, 224, "player look test"));
            const auto drawable = [&view, &s]() {
                std::vector<RoomView::SpriteDraw> draws;
                session_sprites::AppendListedSprites(draws, s.session);
                return draws.size() == 1 && view.HasSpriteGraphics(draws[0]);
            };
            session_sprites::SetRoomSprites(view, s.session);
            CHECK(drawable());
            s.state->transient.combat.no_draw = true;
            s.session.OnTick({});
            CHECK_EQ(s.Drawn(), -1);
            session_sprites::SetRoomSprites(view, s.session); // (Another sprite's change)
            s.state->transient.combat.no_draw = false;
            s.session.OnTick({});
            CHECK_EQ(s.Drawn(), POCKETS + 9);
            CHECK(!s.session.GetEvents().sprites_changed);
            CHECK(drawable());
        }
    }

    void TestRotation()
    {
        EntitySpawnRules rules;
        rules.animation_offset_flags = 0x24;
        rules.animation_offset = 2;
        rules.spawn_poses[DOG] = {6, 3, false};
        SpritePose from;
        from.animation = 4;
        from.frame = 2;
        from.hflip = true;
        const auto is = [&](uint8_t graphic, uint8_t flags, Facing way, bool no_rotate, std::size_t animation, std::size_t frame, bool hflip,
                            bool ambush) {
            const auto [pose, own] = RoomEntities::RotationPose(rules, graphic, flags, way, no_rotate, from);
            return pose.animation == animation && pose.frame == frame && pose.hflip == hflip && own == ambush;
        };
        CHECK(is(POCKETS, 1, Facing::NORTH_EAST, false, 0, 0, false, false));
        CHECK(is(POCKETS, 1, Facing::SOUTH_EAST, false, 1, 0, true, false));
        CHECK(is(POCKETS, 1, Facing::SOUTH_EAST, true, 0, 0, true, false));
        CHECK(is(POCKETS, 0x24, Facing::SOUTH_WEST, false, 3, 0, false, false));
        CHECK(is(POCKETS, SpriteSheet::ANIM_NO_ROTATE, Facing::SOUTH_WEST, false, 1, 0, true, false)); // (Its flip kept)
        CHECK(is(DOG, 1, Facing::SOUTH_WEST, false, 6, 3, true, true));
    }

    void TestSpriteRules()
    {
        const auto data = [](uint8_t own, uint8_t mask) {
            RoomEntities::Data made = Session::Data();
            auto actions = std::make_shared<ActionRules>(*made.actions);
            actions->sprite.own_graphic = own;
            actions->sprite.hurt_flicker_mask = mask;
            made.actions = actions;
            return made;
        };
        Joypad walk;
        walk.right = walk.down = true;
        // Nigel's animator walks with animations 2 and 3 (towards the camera), any other by AnimFlags
        // (here 1, no more than the standing ones: 1)
        for (const uint8_t own : {NIGEL, DOG})
        {
            for (const uint8_t graphic : {NIGEL, DOG})
            {
                Session s(PlayerLook{1, graphic, 0, 1}, false, data(own, 7));
                s.session.OnTick(walk);
                s.session.OnTick(walk);
                CHECK_EQ(s.session.GetPlayer().HasOwnAnimator(), graphic == own);
                CHECK_EQ(s.session.GetPlayer().GetPose().animation == 3, graphic == own);
            }
        }
        // A hurt form's IF_NO_DRAW flips each frame, unless one of the mask's hit effects is on
        for (const uint8_t mask : {uint8_t{7}, uint8_t{2}})
        {
            for (const uint8_t effect : {uint8_t{0}, uint8_t{1}, uint8_t{2}, uint8_t{4}})
            {
                Session s(AS_DOG, false, data(NIGEL, mask));
                s.state->transient.combat.hurt = true;
                s.state->transient.combat.hit_effect = effect;
                s.session.OnTick({});
                CHECK_MSG(s.state->transient.combat.no_draw == ((effect & mask) == 0), std::to_string(mask) + " " + std::to_string(effect));
            }
        }
        // InitPlayerForRoom's TileSource ($439E, $4B9E with TS_HFLIP): a standing form's flip from a load
        for (const uint16_t tile_source : {uint16_t{0x439E}, uint16_t{0x4B9E}})
        {
            PhysicsRules physics = MakePhysics();
            physics.player_tile_source = tile_source;
            auto state = MakeState();
            state->transient.look = AS_DOG;
            RoomSession session([](uint16_t index) { return MakeRoom(index); }, physics, MakeInputPlayback(), RoomMusic{}, Session::Data(), state);
            session.Enter(MakeRoom(ROOM), START);
            CHECK_EQ(session.GetPlayer().GetPose().hflip, tile_source == 0x4B9E);
        }
    }

    void TestCollapseStall()
    {
        // At the collapse's end with the stall's flag set ($1C8) the count only steps back, each frame:
        // IF_NO_ROTATE is clear for the next frame's :43, whose pose LoadPlayerSpecialAnimation then unmarks
        // (AC_FRAME_DIRTY): the form stands in its struct, and its tiles are still the last collapse pose
        constexpr uint16_t STALL = 0x40;
        combat::FaintRules faint;
        faint.animation = 0x44;
        faint.stages = {0x02, 0x03, 0x04, 0x05};
        faint.frames = {0x0, 0x4, 0x8, 0xC};
        faint.end = 0x06;
        faint.stall_flag = STALL;
        Session s(PlayerLook{1, POCKETS, 0, 1}, false, Session::SmallData());
        s.session.SetPlayerDamage(std::make_shared<const combat::PlayerDamageRules>(), std::make_shared<EquipmentRules>());
        s.session.SetFaintRules(std::make_shared<const combat::FaintRules>(faint));
        s.state->flags.Set(STALL);
        s.state->transient.combat.special_animation = 1;
        for (int i = 0; i < 5; ++i)
        {
            s.session.OnTick({});
        }
        CHECK_EQ(s.state->transient.combat.special_animation, 5);
        CHECK_EQ(s.session.GetPlayer().GetPose().animation, std::size_t{18});
        for (int i = 0; i < 3; ++i)
        {
            s.Look().anim_ctrl |= MARK;
            s.session.OnTick({});
            CHECK_EQ(s.state->transient.combat.special_animation, 5);
            CHECK_EQ(s.Look().anim_ctrl, 1);
            CHECK(s.session.GetPlayer().GetPose().animation == 1 && s.session.GetPlayer().GetPose().frame == 0);
            CHECK_EQ(s.Drawn(), POCKETS + 9);
            CHECK_EQ(s.session.GetPlayerSprite()->pose.frame, std::size_t{3});
        }
    }

    void TestRotatePlayer()
    {
        // EB_RotatePlayer on the player's struct: the facing, the idle pose, AC_FRAME_DIRTY; and a failed
        // tick's undo of them
        Player player(MakePhysics(), MakeInputPlayback());
        player.Enter(MakeRoom(ROOM), START);
        player.SetLook(AS_DOG);
        const std::function<void()> undo = player.SaveRotation();
        player.Rotate(0);
        CHECK(player.GetPosition().facing == Facing::NORTH_EAST);
        CHECK(player.GetPose().animation == 0 && !player.GetPose().hflip);
        CHECK(player.GetLook() == (PlayerLook{MARK | 1, DOG, 0, 1}));
        undo();
        CHECK(player.GetPosition().facing == Facing::SOUTH_EAST);
        CHECK(player.GetPose().animation == 1 && player.GetPose().hflip);
        CHECK(player.GetLook() == AS_DOG);
    }

    void TestStatusGate()
    {
        CombatRules combat;
        combat.values["status.skip_anim_ctrl"] = {1};
        combat.values["status.sound"] = {0x7A};
        combat.values["status.poison_hits"] = {8};
        combat.values["status.paralysis_time"] = {1200};
        combat.values["status.poison_paralysis_ward_item"] = {0x0D};
        combat.values["status.ailment_ward_item"] = {0x0E};
        combat.values["status.poison_step_mask"] = {0x7F};
        combat.values["status.poison_damage"] = {0x100};
        combat.values["status.poison_flash_colour"] = {0xEEE};
        combat.values["status.healing_boots_item"] = {7};
        combat.values["status.healing_boots_health"] = {0x100};
        combat.values["status.icon_left"] = {0x10};
        combat.values["status.icon_up"] = {0x40};
        combat.values["status.icon_period_mask"] = {7};
        combat.values["status.icon_frame_mask"] = {0x18};
        combat.values["status.curse_icon_frame_mask"] = {8};
        combat.values["status.confusion"] = {0, 2, 1, 0, 8, 10, 9, 0, 4, 6, 5, 0, 0, 0, 0, 0};
        const auto steps = [&combat](const PlayerLook& look, uint8_t skip) {
            combat.values["status.skip_anim_ctrl"] = {skip};
            Session s(look);
            combat::PlayerDamageRules damage; // (The session runs the status effects with these alone)
            s.session.SetPlayerDamage(std::make_shared<const combat::PlayerDamageRules>(damage), std::make_shared<EquipmentRules>());
            s.session.SetStatusRules(std::make_shared<const combat::StatusRules>(combat::MakeStatusRules(combat)));
            s.state->status = 1; // Poison
            s.state->transient.combat.poison_hits_left = 8;
            s.state->transient.combat.poison_steps = 1; // (No hit, so no flash and its tick of its own)
            Joypad pad;
            pad.right = pad.down = true;
            for (int i = 0; i < 20; ++i)
            {
                s.session.OnTick(pad);
            }
            return s.state->transient.combat.poison_steps - 1;
        };
        CHECK_EQ(steps({}, 1), 20);
        // The form's mark of each walk step is gone by :48 (:46's LoadSprites): none counted
        CHECK_EQ(steps(AS_DOG, 1), 0);
        // The value is the rules'
        CHECK_EQ(steps(AS_DOG, 2), 20);
        CHECK_EQ(steps(PlayerLook{2, DOG, 0, 1}, 2), 0);
    }
}

int main()
{
    TestGameStart();
    TestRoomLoadRule();
    TestSessionLoads();
    TestSessionTiles();
    TestSessionPoses();
    TestCollapse();
    TestRotation();
    TestSpriteRules();
    TestCollapseStall();
    TestRotatePlayer();
    TestStatusGate();
    std::printf("player_look_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
