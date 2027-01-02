// menu_reload_test: the frames the inventory menu's close takes to load the room again (_cmReload,
// inventorymenu.asm:148-160: LoadRoom, InitRoomDisplay; RoomSession's RELOAD, GetReloadFrames), on
// hand-made rooms:
// - how many: RoomSession::RELOAD_WAITS (16) with what a room change's load frames have past the
//   game's own waits (LOAD_WAITS): 19 as the engine is, whatever the room holds;
// - what goes on in them: the screen is black, the frame counter, the random numbers (by one: no pad
//   is read) and the sound driver's clock go on, and Friday, the entities and the player stand still.
//
// Usage: menu_reload_test. Exits 1 if a check fails.
#include "Check.h"
#include "PlaybackFixture.h"

#include "ControllerEntropy.h"
#include "MusicClock.h"
#include "RoomSession.h"
#include "friday/FridayRules.h"

#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
    constexpr uint16_t FIRST_TYPE = 1; // Type n's sprite is n
    const Joypad NONE;
    const Joypad START{.start = true};

    // One sprite of a room; copies: the slot (from 0) whose frames it shows (tile_copy)
    struct Sprite
    {
        std::optional<int> copies{};
    };

    RoomGraphics MakeRoom(const std::vector<Sprite>& sprites)
    {
        RoomGraphics room;
        room.info.index = room.info.original = 1;
        room.map.heightmap_width = room.map.heightmap_height = 20;
        room.map.heightmap.assign(400, 0);
        for (std::size_t i = 0; i < sprites.size(); ++i)
        {
            RoomEntity entity;
            entity.type = static_cast<uint16_t>(FIRST_TYPE + i);
            entity.position = EntityPosition{13 + 2 * (static_cast<int>(i) % 8), 24 + 2 * (static_cast<int>(i) / 8), 8, 8, 0, Facing::NORTH_EAST};
            entity.no_pickup = true;
            entity.tile_copy = sprites[i].copies.has_value();
            entity.copy_source = sprites[i].copies.value_or(0);
            room.entities.push_back(entity);
        }
        return room;
    }

    RoomEntities::Data MakeEntityData(const std::vector<Sprite>& sprites)
    {
        auto types = std::make_shared<EntityTypes>();
        auto sheets = std::make_shared<std::vector<std::shared_ptr<const SpriteSheet>>>();
        for (std::size_t i = 0; i < sprites.size(); ++i)
        {
            (*types)[static_cast<uint16_t>(FIRST_TYPE + i)] = EntityType{"Sprite", static_cast<uint8_t>(i), {}, {}, 0, {}, {}};
            auto sheet = std::make_shared<SpriteSheet>();
            sheet->frame_width = sheet->frame_height = 16;
            sheet->origin_x = sheet->origin_y = 8;
            sheet->frames = {std::vector<uint8_t>(256, 1)};
            sheet->animations.assign(8, {0});
            sheets->push_back(sheet);
        }
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->first_item_type = 0xC0;
        rules->item_sprite = 0xFF;
        rules->item_limit_exempt_room = 0xFFFF;
        rules->wide_min_size = 0x40;
        // One script, which halts at once (Pause 0)
        BehaviourProgram::Commands commands;
        commands[0] = BehaviourProgram::Command{"Pause", 2, 0};
        RoomEntities::Data data;
        data.behaviours = std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram({2}, {0, 0}, commands), {}, {}});
        data.types = types;
        data.rules = rules;
        data.sheets = [sheets](uint8_t id) { return id < sheets->size() ? sheets->at(id) : nullptr; };
        return data;
    }

    PhysicsRules MakePhysics()
    {
        // The US release's (its entities/physics.yaml), as a fixture of this test
        PhysicsRules physics;
        physics.player_size = 8;
        physics.player_height = 31;
        physics.fall_steps = {1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
        physics.flat_top_sprite = 28;
        return physics;
    }

    std::shared_ptr<GameState> MakeState()
    {
        GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100};
        auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 0; });
        state->health = state->max_health = 0x3FF;
        return state;
    }

    std::unique_ptr<RoomSession> MakeSession(const std::vector<Sprite>& sprites, std::shared_ptr<GameState> state = MakeState())
    {
        auto session = std::make_unique<RoomSession>([sprites](uint16_t) { return MakeRoom(sprites); }, MakePhysics(), MakeInputPlayback(),
                                                     RoomMusic{}, MakeEntityData(sprites), std::move(state));
        session->Enter(MakeRoom(sprites), EntityPosition{16, 16, 8, 8, 0, Facing::NORTH_EAST});
        return session;
    }

    // Into the menu; then its close's last frame, after which the reload's come
    void OpenAndClose(RoomSession& session)
    {
        session.OnTick(NONE);
        session.OnTick(START);
        for (int i = 0; i < 60 && !session.InMenu(); ++i)
        {
            session.OnTick(NONE);
        }
        CHECK(session.InMenu());
        session.CloseMenu();
        session.OnTick(NONE);
        CHECK(!session.InMenu());
    }

    // The frames from there to the fade in's first (which unblanks the screen)
    int CountReload(RoomSession& session)
    {
        int frames = 0;
        for (; frames < 200; ++frames)
        {
            session.OnTick(NONE);
            if (!session.IsScreenBlanked())
            {
                break;
            }
        }
        return frames;
    }

    void TestFrames()
    {
        // The same in every room: empty, full, and with sprites that show another's frames
        const std::vector<std::vector<Sprite>> rooms = {
            {},
            {{}},
            {{}, {0}, {0}},
            {{}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}},
            {{}, {0}, {}, {2}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}},
        };
        for (std::size_t i = 0; i < rooms.size(); ++i)
        {
            const std::string name = "room " + std::to_string(i);
            const auto session = MakeSession(rooms[i]);
            CHECK_MSG(session->GetEntities().GetEntities().size() == rooms[i].size(), name + "'s sprites");
            // With a room change's frames as they are, three over the game's waits
            CHECK_MSG(session->GetReloadFrames() == 19, name);
            OpenAndClose(*session);
            const int frames = CountReload(*session);
            CHECK_MSG(frames == 19, name + " black for " + std::to_string(frames));
        }
        // With a room change's frames the game's waits (SetLoadFrames(LOAD_WAITS)), the close's own; with
        // fewer, those still; with more, as many more
        CHECK_EQ(RoomSession::RELOAD_WAITS, 16);
        for (const auto& [load, reload] : {std::pair{17, 16}, {18, 17}, {1, 16}, {40, 39}})
        {
            const auto session = MakeSession({{}, {0}});
            session->SetLoadFrames(load);
            CHECK_EQ(session->GetReloadFrames(), reload);
            OpenAndClose(*session);
            CHECK_EQ(CountReload(*session), reload);
        }
    }

    // The sound driver's, counting its frames
    struct CountingClock : MusicClock
    {
        int frames = 0;
        void Command(uint8_t) override {}
        void Advance() override { ++frames; }
        bool ChannelDone(uint8_t) const override { return true; }
    };

    void TestWhatGoesOn()
    {
        auto state = MakeState();
        const auto session = MakeSession({{}, {}, {0}}, state);
        CountingClock clock;
        session->SetMusicClock(&clock);
        session->SetControllerEntropy(ControllerEntropy{0x1234, 0x100, 15});
        // Friday hovering: her count goes up by 4 a frame
        FridayRules friday;
        session->SetFridayRules(&friday);
        state->transient.friday.current = 0x12;
        session->OnTick(NONE);
        CHECK_EQ(state->transient.friday.framecount, 4);
        OpenAndClose(*session);

        const auto hovering = state->transient.friday;
        const auto position = session->GetPlayer().GetPosition();
        const Joypad held{.up = true, .b = true, .start = true};
        for (int i = 0; i < 19; ++i)
        {
            const uint16_t counter = session->GetFrameCounter(), seed = session->GetRandom().GetSeed();
            const int played = clock.frames;
            session->OnTick(held);
            CHECK_EQ(static_cast<uint16_t>(session->GetFrameCounter() - counter), 1);
            CHECK_EQ(static_cast<uint16_t>(session->GetRandom().GetSeed() - seed), 1);
            CHECK_EQ(clock.frames - played, 1);
            CHECK_EQ(session->GetDarkness(), 7);
            CHECK(session->IsScreenBlanked() && session->IsBusy());
            CHECK(session->GetEvents().sounds.empty() && !session->GetEvents().menu_requested);
            CHECK(state->transient.friday == hovering);
        }
        // The fade in's first: the screen lit, and Friday with it
        session->OnTick(held);
        CHECK(!session->IsScreenBlanked());
        CHECK_EQ(state->transient.friday.framecount, static_cast<uint8_t>(hovering.framecount + 4));
        for (int i = 0; i < 60 && session->IsBusy(); ++i)
        {
            session->OnTick(held);
        }
        // The rest of the frame ran with no buttons; those held since are ignored until let go
        CHECK(!session->IsBusy() && !session->GetPlayer().GetState().jumped);
        const auto after = session->GetPlayer().GetPosition();
        CHECK(after.x == position.x && after.y == position.y && after.sub_x == position.sub_x && after.sub_y == position.sub_y);
    }
}

int main()
{
    TestFrames();
    TestWhatGoesOn();
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
