// state_session_test: the game state in the player's session (RoomSession), on hand-made rooms:
// what a room's load does to it (GameRules::OnRoomLoad: as the game enters a room; the debug keys'
// browse only its GameRules::ClearRoomScratch, their reload none of it), which entities it hides as
// the room loads (the flag tables, and the items InitialiseSprites parks at X $7F:
// loadroomsprites.asm:141-190), the music each room starts
// (LoadRoomMusic's flags) and the tree warp it chooses, the beeps of a Life Stock with no sold flag
// as its room loads in the game's debug mode only (loadroomsprites.asm:147-158), and the menu's lock. With no state, nothing
// is hidden by the items and every flag is clear. Needs no ROM or archive: the rules and rooms here
// are fixtures of the test, made up where the game's values don't matter.
#include "../collision/Check.h"
#include "../collision/PlaybackFixture.h"

#include "RoomSession.h"
#include "SoundIds.h"

#include <cstdio>
#include <memory>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

namespace
{
    constexpr uint8_t CRATE_TYPE = 1;
    constexpr uint8_t CRATE_SPRITE = 1;
    constexpr uint8_t ITEM_SPRITE = 2;
    constexpr uint16_t FIRST_ITEM_TYPE = 0xC0;
    constexpr uint16_t ITEM = 5;            // Up to 2 carried
    constexpr uint16_t LIFE_STOCK = 62;     // Up to 1
    constexpr uint16_t LIFE_STOCK_MAX_HEALTH = 0x62FF;
    constexpr uint16_t EXEMPT_ROOM = 421;
    constexpr uint16_t ROOM = 100;
    constexpr uint16_t DESTINATION = 222;
    constexpr uint16_t VISIT_FLAG = 7;
    constexpr uint16_t DESTINATION_VISIT_FLAG = 9;
    constexpr uint16_t SOLD_FLAG = 352;
    constexpr uint16_t CRATE_FLAG = 0x20;   // Hides the crate once set
    constexpr uint16_t ITEM_FLAG = 0x21;    // Hides the third item once set
    // LoadRoomMusic's tests (the game's values)
    constexpr uint16_t INTRO_FLAG = 0x13B;
    constexpr uint16_t VILLAGE_FLAG = 0x015;
    constexpr uint16_t OVERWORLD_FLAG = 0x144;
    constexpr uint8_t VILLAGE = 0x23, HAPPY_VILLAGE = 0x24, OVERWORLD = 0x13, OVERWORLD2 = 0x12, TREE = 0x1D;
    const RoomMusic MUSIC = [] {
        RoomMusic music;
        music.tracks = {VILLAGE, OVERWORLD, TREE};
        music.tree_warp_track = TREE;
        music.silent_while_flag = INTRO_FLAG;
        music.swaps = {{{VILLAGE, VILLAGE_FLAG, HAPPY_VILLAGE}, {OVERWORLD, OVERWORLD_FLAG, OVERWORLD2}}};
        return music;
    }();

    // The ROM header's DebugModeEnable in every release: not the debug mode
    constexpr uint16_t RELEASE_DEBUG_MODE_ENABLE = 0xFFFF;
    // The spawn rules' Life Stock alarm: not the releases' (30 of SND_SwordHit $52), so that the
    // engine is seen to take them from the rules
    constexpr int ALARM_BEEPS = 12;
    constexpr uint8_t ALARM_SOUND = 0x61;

    std::shared_ptr<GameState> MakeState(uint16_t debug_mode_enable = RELEASE_DEBUG_MODE_ENABLE)
    {
        GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, LIFE_STOCK, 0x100, 0x100};
        rules.debug_mode_enable = debug_mode_enable;
        auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t item) -> uint8_t {
            return item == ITEM ? 2 : item == LIFE_STOCK ? 1 : 0;
        });
        state->health = state->max_health = 0x3FF;
        return state;
    }

    PhysicsRules MakePhysics()
    {
        // The US release's (its entities/physics.yaml), as a fixture of this test
        PhysicsRules physics;
        physics.player_size = 8;
        physics.player_height = 31;
        physics.fall_steps = {1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
        physics.flat_top_sprite = 28;
        physics.non_hostile_test_blocks_permanent = true;
        physics.overlapping_player_moves = PhysicsRules::OverlappingMoves::TEST_NON_HOSTILE;
        return physics;
    }

    // A crate, the item, the Life Stock, all drawn with one-frame sprites, whose scripts halt at once
    RoomEntities::Data MakeEntityData()
    {
        auto types = std::make_shared<EntityTypes>();
        (*types)[CRATE_TYPE] = EntityType{"Crate", CRATE_SPRITE, {}, {}, 0, {}, {}};
        for (const uint16_t item : {ITEM, LIFE_STOCK})
        {
            EntityType type{"Item", ITEM_SPRITE, {}, {}, 0, {}, {}};
            type.item_properties = EntityType::ItemProperties{};
            (*types)[FIRST_ITEM_TYPE + item] = type;
        }
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->first_item_type = FIRST_ITEM_TYPE;
        rules->item_sprite = ITEM_SPRITE;
        rules->life_stock_item = LIFE_STOCK;
        rules->life_stock_max_health = LIFE_STOCK_MAX_HEALTH;
        rules->item_limit_exempt_room = EXEMPT_ROOM;
        rules->life_stock_alarm_beeps = ALARM_BEEPS;
        rules->life_stock_alarm_sound = ALARM_SOUND;
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = 16;
        sheet->origin_x = sheet->origin_y = 8;
        sheet->frames = {std::vector<uint8_t>(256, 1)};
        sheet->animations.assign(8, {0});
        BehaviourProgram::Commands commands;
        commands[0] = BehaviourProgram::Command{"Pause", 2, 0};
        RoomEntities::Data data;
        data.behaviours = std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram({2}, {0, 0}, commands), {}, {}});
        data.types = types;
        data.rules = rules;
        data.sheets = [sheet](uint8_t id) { return id == CRATE_SPRITE || id == ITEM_SPRITE ? sheet : nullptr; };
        return data;
    }

    // A flat room of 9x9 cells (map cells 12-20) playing track: a crate the flag tables hide once
    // CRATE_FLAG is set, three of ITEM (the third hidden by the tables once ITEM_FLAG is set) and a
    // Life Stock, along the north-west edge; and a warp pad all round the middle cell (16, 16), which
    // leads to DESTINATION
    RoomGraphics MakeRoom(uint16_t index, uint8_t track)
    {
        RoomGraphics room;
        room.info.index = room.info.original = index;
        room.info.music = track;
        room.info.visit_flag = index == DESTINATION ? DESTINATION_VISIT_FLAG : VISIT_FLAG;
        room.info.lifestock_flag = SOLD_FLAG;
        room.map.heightmap_width = room.map.heightmap_height = 9;
        room.map.heightmap.assign(81, 8);
        room.map.heightmap[40] = 0;
        for (int x = 15; x <= 17; ++x)
        {
            for (int y = 15; y <= 17; ++y)
            {
                room.warps.push_back({x, y, 1, 1, DESTINATION, 15, 15});
            }
        }
        int y = 12;
        for (const uint16_t type : {uint16_t{CRATE_TYPE}, uint16_t(FIRST_ITEM_TYPE + ITEM), uint16_t(FIRST_ITEM_TYPE + ITEM),
                                    uint16_t(FIRST_ITEM_TYPE + ITEM), uint16_t(FIRST_ITEM_TYPE + LIFE_STOCK)})
        {
            RoomEntity entity;
            entity.type = type;
            entity.position = EntityPosition{12, y++, 8, 8, 0};
            room.entities.push_back(entity);
        }
        room.entity_flags.visibility = {{CRATE_FLAG, 0, true}, {ITEM_FLAG, 3, true}};
        return room;
    }

    RoomSession MakeSession(std::shared_ptr<GameState> state)
    {
        return RoomSession([](uint16_t index) { return MakeRoom(index, OVERWORLD); }, MakePhysics(), MakeInputPlayback(), MUSIC, MakeEntityData(),
                           std::move(state));
    }

    const EntityPosition START{16, 18};

    // Which of the room's entities are hidden by the item rules and by the flag tables
    std::vector<bool> ByItems(const RoomSession& session)
    {
        std::vector<bool> out;
        for (const auto& entity : session.GetEntities().GetEntities())
        {
            out.push_back(entity.hidden_by_items);
        }
        return out;
    }
    std::vector<bool> ByFlags(const RoomSession& session)
    {
        std::vector<bool> out;
        for (const auto& entity : session.GetEntities().GetEntities())
        {
            out.push_back(entity.hidden_by_flags);
        }
        return out;
    }
    bool Listed(const RoomSession& session, std::size_t entity)
    {
        for (const auto& sprite : session.GetSprites())
        {
            if (sprite.entity == entity)
            {
                return true;
            }
        }
        return false;
    }

    // No state: nothing hidden by the items, the flags all clear, the room's own track
    void CheckNoState()
    {
        RoomSession session = MakeSession(nullptr);
        session.Enter(MakeRoom(ROOM, VILLAGE), START);
        CHECK(ByItems(session) == std::vector<bool>(5, false));
        CHECK(ByFlags(session) == std::vector<bool>(5, false));
        CHECK(session.GetEvents().music == VILLAGE && session.GetMusic() == VILLAGE);
        CHECK(session.CanOpenMenu());
    }

    // The item limit: as many of an item show as can still be carried, and the rest are parked by
    // their X; in the exempt room none is. The Life Stock: hidden once sold, or at the maximum health.
    void CheckItemHides()
    {
        auto state = MakeState();
        RoomSession session = MakeSession(state);
        // None carried: two more can be, so the third is parked
        session.Enter(MakeRoom(ROOM, VILLAGE), START);
        CHECK(ByItems(session) == (std::vector<bool>{false, false, false, true, false}));
        const SpriteBody& parked = session.GetBodies()[4];
        CHECK(parked.parked == SpriteBody::Parked::X && parked.cell_x == 0x7F && parked.cell_y == 15);
        CHECK(!(parked.state_flags & SpriteBody::SF_HIDDEN));
        CHECK(session.GetEntities().GetEntities()[3].parked);
        CHECK(Listed(session, 2) && !Listed(session, 3) && Listed(session, 4));
        session.SetShowHiddenEntities(true);
        CHECK(Listed(session, 3));
        session.SetShowHiddenEntities(false);
        // It stays parked as the frames run (its script doesn't bring it back)
        for (int i = 0; i < 10; ++i)
        {
            session.OnTick({});
        }
        CHECK(session.GetBodies()[4].parked == SpriteBody::Parked::X && !Listed(session, 3));
        // One carried: one more can be
        state->inventory.SetQuantity(ITEM, 1);
        session.Enter(MakeRoom(ROOM, VILLAGE), START, RoomSession::EnterMode::DEBUG);
        CHECK(ByItems(session) == (std::vector<bool>{false, false, true, true, false}));
        // At the maximum: none; but all of them in the exempt room
        state->inventory.SetQuantity(ITEM, 2);
        session.Enter(MakeRoom(ROOM, VILLAGE), START, RoomSession::EnterMode::DEBUG);
        CHECK(ByItems(session) == (std::vector<bool>{false, true, true, true, false}));
        session.Enter(MakeRoom(EXEMPT_ROOM, VILLAGE), START, RoomSession::EnterMode::DEBUG);
        CHECK(ByItems(session) == std::vector<bool>(5, false));
        // The flag tables come after, and park by X and Y (HideSprite)
        state->flags.Set(ITEM_FLAG);
        session.Enter(MakeRoom(ROOM, VILLAGE), START, RoomSession::EnterMode::DEBUG);
        CHECK(ByFlags(session) == (std::vector<bool>{false, false, false, true, false}));
        CHECK(session.GetBodies()[4].parked == SpriteBody::Parked::XY);
        // The Life Stock: sold here
        state->flags.Set(SOLD_FLAG);
        session.Enter(MakeRoom(ROOM, VILLAGE), START, RoomSession::EnterMode::DEBUG);
        CHECK(ByItems(session)[4]);
        // Not sold, but the maximum health at the limit; one short of it, shown
        state->flags.Clear(SOLD_FLAG);
        state->max_health = LIFE_STOCK_MAX_HEALTH;
        session.Enter(MakeRoom(ROOM, VILLAGE), START, RoomSession::EnterMode::DEBUG);
        CHECK(ByItems(session)[4]);
        state->max_health = LIFE_STOCK_MAX_HEALTH - 1;
        session.Enter(MakeRoom(ROOM, VILLAGE), START, RoomSession::EnterMode::DEBUG);
        CHECK(!ByItems(session)[4]);
        // The flag tables' crate
        state->flags.Set(CRATE_FLAG);
        session.Enter(MakeRoom(ROOM, VILLAGE), START, RoomSession::EnterMode::DEBUG);
        CHECK(ByFlags(session)[0] && !Listed(session, 0));
    }

    // A room's load as the game's (GAME) clears the scratch flags and the room-lifetime values,
    // restores the duel's health and marks the room visited. Browsing to a room (DEBUG: Page Up and
    // Down) clears the scratch flags and the room-lifetime values too, as every room load of the
    // game does (LoadRoom_0, mapload.asm:161; the game's own room-stepping cheat goes through it,
    // debugcheats.asm:78), but not the story's: so a room's switch flag isn't carried into the next
    // room browsed to (room 22's block sank at once, carrying room 21's flag 8). The debug flag
    // toggle's reload (DEBUG_RELOAD) changes nothing.
    void CheckRoomLoad()
    {
        auto state = MakeState();
        RoomSession session = MakeSession(state);
        const uint16_t scratch = state->rules->scratch_flag_byte;
        const auto fill = [&] {
            state->flags.SetByte(scratch, 0xFF);
            state->transient.room_values["lua.r"] = 5;
            state->flags.Set(state->rules->duel_flag);
            state->transient.temp_health = 0x300;
        };
        const auto filled = [&] {
            return state->flags.Byte(scratch) == 0xFF && state->transient.room_values.contains("lua.r");
        };
        fill();
        session.Enter(MakeRoom(ROOM, VILLAGE), START, RoomSession::EnterMode::DEBUG_RELOAD);
        CHECK(filled() && !state->rooms_visited.IsSet(VISIT_FLAG) && state->flags.IsSet(state->rules->duel_flag));
        session.Enter(MakeRoom(DESTINATION, VILLAGE), START, RoomSession::EnterMode::DEBUG);
        CHECK(state->flags.Byte(scratch) == 0 && state->transient.room_values.empty());
        CHECK(!state->rooms_visited.IsSet(VISIT_FLAG) && !state->rooms_visited.IsSet(DESTINATION_VISIT_FLAG));
        CHECK(state->flags.IsSet(state->rules->duel_flag) && state->health != 0x300);
        // Only the scratch byte: the flags either side of it are the story's
        state->flags.SetByte(scratch - 1, 0xFF);
        state->flags.SetByte(scratch + 1, 0xFF);
        fill();
        session.Enter(MakeRoom(ROOM, VILLAGE), START, RoomSession::EnterMode::DEBUG);
        CHECK(state->flags.Byte(scratch) == 0 && state->flags.Byte(scratch - 1) == 0xFF && state->flags.Byte(scratch + 1) == 0xFF);
        state->flags.SetByte(scratch - 1, 0);
        state->flags.SetByte(scratch + 1, 0);
        state->flags.Clear(state->rules->duel_flag);
        state->flags.SetByte(scratch, 0xFF);
        state->transient.room_values["lua.r"] = 5;
        session.Enter(MakeRoom(ROOM, VILLAGE), START);
        CHECK(state->flags.Byte(scratch) == 0 && state->rooms_visited.IsSet(VISIT_FLAG) && state->transient.room_values.empty());
        // The duel: its flag set, the menu locked, the health parked
        state->flags.Set(state->rules->duel_flag);
        state->transient.menu_locked = true;
        state->transient.temp_health = 0x200;
        state->status = 1 << GameState::STATUS_NOHEAL;
        CHECK(!session.CanOpenMenu());
        session.Enter(MakeRoom(ROOM, VILLAGE), START);
        CHECK(!state->flags.IsSet(state->rules->duel_flag) && !state->transient.menu_locked && state->health == 0x200 &&
              state->status == 0);
        CHECK(session.CanOpenMenu());
    }

    // The menu's lock: Start opens nothing while it is set
    void CheckMenuLock()
    {
        auto state = MakeState();
        RoomSession session = MakeSession(state);
        session.Enter(MakeRoom(ROOM, VILLAGE), START);
        state->transient.menu_locked = true;
        Joypad start;
        start.start = true;
        session.OnTick(start);
        CHECK(!session.GetEvents().menu_requested && !session.InMenu());
        // Let go of by the lock with Start still held: it opens (the game tests the button held)
        state->transient.menu_locked = false;
        session.OnTick(start);
        CHECK(session.GetEvents().menu_requested);
    }

    // The music each room starts, by the flags: the swaps, in order, and nothing while the intro's
    // flag is set, the music before going on
    void CheckMusic()
    {
        auto state = MakeState();
        RoomSession session = MakeSession(state);
        const auto enter = [&](uint8_t track) {
            session.Enter(MakeRoom(ROOM, track), START, RoomSession::EnterMode::DEBUG);
            return session.GetEvents().music;
        };
        CHECK(enter(VILLAGE) == VILLAGE && enter(OVERWORLD) == OVERWORLD && enter(TREE) == TREE);
        state->flags.Set(VILLAGE_FLAG);
        CHECK(enter(VILLAGE) == HAPPY_VILLAGE && enter(OVERWORLD) == OVERWORLD);
        state->flags.Set(OVERWORLD_FLAG);
        CHECK(enter(VILLAGE) == HAPPY_VILLAGE && enter(OVERWORLD) == OVERWORLD2);
        state->flags.Set(INTRO_FLAG);
        CHECK(!enter(VILLAGE) && session.GetMusic() == OVERWORLD2);
    }

    // What a room change through a warp pad's load records, tick by tick: the tick the room
    // changed, the music each tick started, and the tick of each sound
    struct ChangeTrace
    {
        int room_changed = -1;
        std::vector<std::pair<int, uint8_t>> music;
        std::vector<std::pair<int, uint8_t>> sounds;
        int ticks = 0; // Until the session wasn't busy
        VisualEffect::Id effect = VisualEffect::Id::PAD; // The change's first step's, if an effect
    };
    ChangeTrace WalkOntoPad(RoomSession& session)
    {
        Joypad pad;
        pad.right = true;
        for (int i = 0; i < 60 && !session.IsChangingRoom(); ++i)
        {
            session.OnTick(pad);
        }
        CHECK(session.IsChangingRoom());
        ChangeTrace trace;
        trace.effect = session.GetTransition().GetId();
        for (int tick = 0; tick < 1000 && session.IsBusy(); ++tick)
        {
            session.OnTick({});
            const auto& events = session.GetEvents();
            if (events.room_changed)
            {
                trace.room_changed = tick;
            }
            if (events.music)
            {
                trace.music.emplace_back(tick, *events.music);
            }
            for (const uint8_t sound : events.sounds)
            {
                trace.sounds.emplace_back(tick, sound);
            }
            trace.ticks = tick + 1;
        }
        return trace;
    }

    // The tree warp is chosen by the music last started (g_BGM): a room entered while the intro's
    // flag keeps the music still takes it if the tree warp's track was playing. The room the pad
    // leads to loads as the game's (LoadRoom_0): its scratch flag byte cleared, the duel's health
    // restored, its visited flag set, and its track, as the flags change it, started as it shows.
    void CheckTreeWarpAndLoad()
    {
        auto state = MakeState();
        RoomSession session = MakeSession(state);
        session.Enter(MakeRoom(ROOM, TREE), EntityPosition{16, 16});
        state->flags.Set(INTRO_FLAG);
        session.Enter(MakeRoom(ROOM, VILLAGE), EntityPosition{16, 16});
        CHECK(session.GetMusic() == TREE && !session.GetEvents().music);
        // Before the pad: the intro over (the music plays again), the second overworld's flag set,
        // the scratch flags and the duel's
        state->flags.Clear(INTRO_FLAG);
        state->flags.Set(OVERWORLD_FLAG);
        state->flags.SetByte(state->rules->scratch_flag_byte, 0xFF);
        state->flags.Set(state->rules->duel_flag);
        state->transient.menu_locked = true;
        state->transient.temp_health = 0x180;
        const ChangeTrace trace = WalkOntoPad(session);
        CHECK(trace.effect == VisualEffect::Id::TREE_OUT);
        CHECK(session.GetRoomIndex() == DESTINATION && state->rooms_visited.IsSet(DESTINATION_VISIT_FLAG));
        CHECK(state->flags.Byte(state->rules->scratch_flag_byte) == 0);
        CHECK(!state->flags.IsSet(state->rules->duel_flag) && !state->transient.menu_locked && state->health == 0x180);
        // The destination plays the overworld's track, which the flag changes; it starts as the
        // room shows
        CHECK(trace.room_changed >= 0 && trace.music == (std::vector<std::pair<int, uint8_t>>{{trace.room_changed, OVERWORLD2}}));
        CHECK(session.GetMusic() == OVERWORLD2);
    }

    // A room that places a Life Stock but has no sold flag, loaded as the game loads it with the
    // maximum health below the limit: the Life Stock stays. Only in the game's debug mode (the
    // rules' debug_mode_enable not negative: tst.w (DebugModeEnable).w; bmi.s, loadroomsprites.asm:
    // 147-148) does it sound the spawn rules' alarm (ALARM_BEEPS of ALARM_SOUND), one a tick from the
    // tick it loads, the load that much longer, and its music after them; for each such Life Stock;
    // and entering the room as the game loads one (Enter), the game stopped as long. With a
    // release's header ($FFFF), or any negative word, there are none, the load as with the sold
    // flag: as the retail game loads Kazalt's shop (Room747), whose Life Stock has no sold flag.
    // None either with the sold flag there, or at the limit.
    void CheckLifeStockBeeps()
    {
        // The room without a sold flag, with life_stocks Life Stocks (the second further down the
        // column, after the others)
        const auto unsold_room = [](uint16_t index, uint8_t track, int life_stocks)
        {
            RoomGraphics room = MakeRoom(index, track);
            room.info.lifestock_flag.reset();
            for (int extra = 1; extra < life_stocks; ++extra)
            {
                RoomEntity entity = room.entities.back();
                entity.position.y = static_cast<uint8_t>(entity.position.y + 1 + extra);
                room.entities.push_back(entity);
            }
            return room;
        };
        const auto session_for = [&](std::shared_ptr<GameState> state, bool sold_flag, int life_stocks = 1)
        {
            RoomSession session([sold_flag, life_stocks, unsold_room](uint16_t index) {
                return sold_flag ? MakeRoom(index, OVERWORLD) : unsold_room(index, OVERWORLD, life_stocks);
            }, MakePhysics(), MakeInputPlayback(), MUSIC, MakeEntityData(), std::move(state));
            session.SetLoadFrames(17);
            return session;
        };
        const auto beeps = [](const ChangeTrace& trace)
        {
            std::vector<int> ticks;
            for (const auto& [tick, sound] : trace.sounds)
            {
                if (sound == ALARM_SOUND)
                {
                    ticks.push_back(tick);
                }
            }
            return ticks;
        };
        // With the sold flag: no beeps (the reference)
        auto state = MakeState();
        RoomSession with_flag = session_for(state, true);
        with_flag.Enter(MakeRoom(ROOM, VILLAGE), EntityPosition{16, 16});
        const ChangeTrace reference = WalkOntoPad(with_flag);
        CHECK(beeps(reference).empty() && reference.music.size() == 1 && reference.music[0].first == reference.room_changed);

        // Without, as every release's header has it ($FFFF), or any negative word: no beeps, the
        // load as long as the reference's and the music as it shows; the Life Stock stays
        for (const uint16_t word : {RELEASE_DEBUG_MODE_ENABLE, uint16_t{0x8000}})
        {
            state = MakeState(word);
            RoomSession release = session_for(state, false);
            release.Enter(unsold_room(ROOM, VILLAGE, 1), EntityPosition{16, 16});
            const ChangeTrace trace = WalkOntoPad(release);
            CHECK_MSG(release.GetEntities().LifeStockWithoutFlag() && release.GetEntities().LifeStockAlarms() == 0,
                      "debug_mode_enable " + std::to_string(word) + ": a Life Stock without a sold flag, no alarm");
            CHECK_MSG(beeps(trace).empty() && trace.sounds == reference.sounds, "debug_mode_enable " + std::to_string(word) + ": no beeps");
            CHECK_MSG(trace.room_changed == reference.room_changed && trace.music == reference.music && trace.ticks == reference.ticks,
                      "debug_mode_enable " + std::to_string(word) + ": the load as with the sold flag");
            CHECK(!ByItems(release)[4]);
        }

        // In the debug mode (the word 0, or $7FFF: not negative): the beeps, a tick each from the
        // load's first, then the music; 30 ticks longer for each Life Stock without the flag
        for (const uint16_t word : {uint16_t{0}, uint16_t{0x7FFF}})
        {
            for (const int life_stocks : {1, 2})
            {
                const std::string what = "debug_mode_enable " + std::to_string(word) + ", " + std::to_string(life_stocks) + " Life Stocks: ";
                state = MakeState(word);
                RoomSession without = session_for(state, false, life_stocks);
                without.Enter(unsold_room(ROOM, VILLAGE, life_stocks), EntityPosition{16, 16});
                // Entered as the game loads a room, the alarm as LoadRoom_0 sounds it: the game stopped
                // and the screen black for the beeps, a tick each from the first tick, then a tick
                // that starts the music; then the game runs
                CHECK_MSG(without.GetEntities().LifeStockAlarms() == life_stocks && without.GetEvents().sounds.empty() &&
                              !without.GetEvents().music && without.IsBusy(),
                          what + "entered: the alarm to come");
                const int alarm = life_stocks * ALARM_BEEPS;
                std::vector<int> entered_beeps;
                std::vector<std::pair<int, uint8_t>> entered_music;
                int ticks = 0;
                for (; ticks < 1000 && without.IsBusy(); ++ticks)
                {
                    without.OnTick({});
                    CHECK_MSG(ticks == alarm || without.GetDarkness() > 0, what + "entered: black through the beeps");
                    for (const uint8_t sound : without.GetEvents().sounds)
                    {
                        if (sound == ALARM_SOUND)
                        {
                            entered_beeps.push_back(ticks);
                        }
                    }
                    if (without.GetEvents().music)
                    {
                        entered_music.emplace_back(ticks, *without.GetEvents().music);
                    }
                }
                std::vector<int> each_tick(static_cast<std::size_t>(alarm));
                std::iota(each_tick.begin(), each_tick.end(), 0);
                CHECK_MSG(entered_beeps == each_tick && ticks == alarm + 1 &&
                              (entered_music == std::vector<std::pair<int, uint8_t>>{{alarm, VILLAGE}}),
                          what + "entered: the beeps, then the music");
                const ChangeTrace trace = WalkOntoPad(without);
                const int count = life_stocks * ALARM_BEEPS;
                std::vector<int> expected;
                for (int i = 0; i < count; ++i)
                {
                    expected.push_back(trace.room_changed + i);
                }
                CHECK_MSG(trace.room_changed == reference.room_changed, what + "the room changes as without them");
                CHECK_MSG(beeps(trace) == expected, what + "the beeps");
                CHECK_MSG((trace.music == std::vector<std::pair<int, uint8_t>>{{trace.room_changed + count, OVERWORLD}}), what + "the music");
                CHECK_MSG(trace.ticks == reference.ticks + count, what + "the load's length");
                CHECK_MSG(without.GetEntities().LifeStockAlarms() == life_stocks && !ByItems(without)[4], what + "the Life Stock stays");
            }
        }

        // At the maximum health's limit, even in the debug mode: hidden, and no beeps (the health is
        // tested first)
        state = MakeState(0);
        state->max_health = LIFE_STOCK_MAX_HEALTH;
        RoomSession at_limit = session_for(state, false);
        at_limit.Enter(MakeRoom(ROOM, VILLAGE), EntityPosition{16, 16});
        const ChangeTrace hidden = WalkOntoPad(at_limit);
        CHECK(beeps(hidden).empty() && hidden.ticks == reference.ticks && ByItems(at_limit)[4] &&
              at_limit.GetEntities().LifeStockAlarms() == 0);
    }
}

int main()
{
    CheckNoState();
    CheckItemHides();
    CheckRoomLoad();
    CheckMenuLock();
    CheckMusic();
    CheckTreeWarpAndLoad();
    CheckLifeStockBeeps();
    std::printf("state_session_test: %d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
