// warp_pads_test: room changes through warp pads (RoomSession), on hand-made rooms: which effect each
// takes, their steps and sounds; and the effects PlayEffect shows on their own, which stop the game
// (its physics too) while the frame counter and the random numbers go on. Needs no ROM or archive.
#include "Check.h"
#include "PlaybackFixture.h"
#include "RoomSession.h"
#include "SoundIds.h"

#include <cstdio>

using Id = VisualEffect::Id;
using Line = VisualEffect::Line;

namespace
{
    constexpr uint16_t DESTINATION = 222;
    constexpr uint8_t CRATE_TYPE = 1;
    constexpr uint8_t CRATE_SPRITE = 1;
    // Made-up music, not the game's, so that the session can only have its warps from the data:
    // the tree warp plays while TREE_TRACK does (the game's is $1D), and other rooms play OTHER_TRACK
    constexpr uint8_t TREE_TRACK = 0x0A;
    constexpr uint8_t OTHER_TRACK = 0x1D;
    const RoomMusic MUSIC{{0x25, TREE_TRACK, OTHER_TRACK}, TREE_TRACK};

    // A flat room of 9x9 cells (map cells 12-20), playing music, a warp pad all round the middle
    // cell (16, 16), which leads to room DESTINATION; its pads take the Nole warp if nole_warp_pad
    RoomGraphics MakeRoom(uint16_t index, uint8_t music, bool nole_warp_pad = false)
    {
        RoomGraphics room;
        room.info.index = room.info.original = index;
        room.info.music = music;
        room.info.nole_warp_pad = nole_warp_pad;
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
        return room;
    }

    // The rooms are flat, so the physics only gives the player a size: the US release's (its
    // entities/physics.yaml), as a fixture of this test, not something the engine falls back on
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

    // One entity type, a crate that falls, and hurts if it's hostile, drawn with a one-frame sprite
    RoomEntities::Data MakeEntityData()
    {
        auto types = std::make_shared<EntityTypes>();
        EntityType::EnemyStats stats;
        stats.health = 1;
        stats.attack = 4;
        (*types)[CRATE_TYPE] = EntityType{"Crate", CRATE_SPRITE, {}, {}, 0, {}, stats};
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->enemy_stats = {0xFF, 7, 0x7F, 8}; // combat.yaml's enemy_stats: GetEnemyStats' decode
        rules->first_item_type = 0xC0;
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = 16;
        sheet->origin_x = sheet->origin_y = 8;
        sheet->frames = {std::vector<uint8_t>(256, 1)};
        sheet->animations.assign(8, {0});
        // One script, which halts at once (Pause 0): the crates stand
        BehaviourProgram::Commands commands;
        commands[0] = BehaviourProgram::Command{"Pause", 2, 0};
        RoomEntities::Data data;
        data.behaviours = std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram({2}, {0, 0}, commands), {}, {}});
        data.types = types;
        data.rules = rules;
        data.sheets = [sheet](uint8_t id) { return id == CRATE_SPRITE ? sheet : nullptr; };
        return data;
    }

    // A warp pad in room index, which plays music, its pads taking the Nole warp if nole_warp_pad:
    // the effects out and in (none in: the fade in). The destination's music and pads are the other
    // way round, as the game chooses both effects in the room left.
    void CheckPad(uint16_t index, uint8_t music, bool nole_warp_pad, Id out, std::optional<Id> in)
    {
        RoomSession session([&](uint16_t destination) {
            CHECK_EQ(destination, DESTINATION);
            return MakeRoom(destination, music == TREE_TRACK ? OTHER_TRACK : TREE_TRACK, !nole_warp_pad);
        }, MakePhysics(), MakeInputPlayback(), MUSIC);
        session.Enter(MakeRoom(index, music, nole_warp_pad), EntityPosition{16, 16});
        Joypad pad;
        pad.right = true;
        for (int i = 0; i < 60 && !session.IsChangingRoom(); ++i)
        {
            session.OnTick(pad);
        }
        CHECK(session.IsChangingRoom() && session.IsBusy());
        const auto& fx = session.GetTransition();
        int pad_sounds = 0, kazalt_sounds = 0;
        for (int i = 0; i < VisualEffect::Duration(out); ++i)
        {
            CHECK(fx.Active() && fx.GetId() == out && session.GetRoomIndex() == index);
            CHECK_EQ(session.GetDarkness(), 0);
            for (auto sound : session.GetEvents().sounds)
            {
                pad_sounds += sound == SoundIds::SND_WARP_PAD;
                kazalt_sounds += sound == SoundIds::SND_KAZALT_WARP;
            }
            session.OnTick({});
        }
        // A pad's sweep starts with the sound; the Nole warp's whitening too. The Kazalt sound comes
        // on the timer's values up to $23A whose bits 1-4 are clear: twice each 32 up to $1A3, then
        // once (the timer skips the even values from $1A4)
        CHECK_EQ(pad_sounds, out == Id::TREE_OUT ? 0 : 1);
        CHECK_EQ(kazalt_sounds, out == Id::NOLE_OUT ? 32 : 0);
        CHECK(session.GetEvents().room_changed && session.GetRoomIndex() == DESTINATION);
        for (int i = 0; i < RoomSession::LOAD_FRAMES; ++i)
        {
            if (out == Id::NOLE_OUT) CHECK_EQ(fx.Colour(0, Line::ROOM), 0xEEE);
            else CHECK(!fx.Active() && session.GetDarkness() == 7);
            session.OnTick({});
        }
        const int frames = in ? VisualEffect::Duration(*in) : RoomSession::FADE_FRAMES;
        kazalt_sounds = 0;
        for (int i = 0; i < frames; ++i)
        {
            if (in) CHECK(fx.Active() && fx.GetId() == *in);
            else CHECK(!fx.Active() && session.GetDarkness() == 6 - i / 3);
            for (auto sound : session.GetEvents().sounds)
            {
                kazalt_sounds += sound == SoundIds::SND_KAZALT_WARP;
            }
            session.OnTick({});
        }
        // The warp in's: twice each 32 steps down from 360
        CHECK_EQ(kazalt_sounds, in == Id::NOLE_IN ? 24 : 0);
        CHECK(!session.IsChangingRoom() && !fx.Active() && session.GetDarkness() == 0);
        session.OnTick({});
        CHECK(!session.IsChangingRoom() && !session.IsBusy());
    }

    // An effect on its own stops the game: the player doesn't move, a falling crate hangs in the
    // air, and the player doesn't walk into a hostile one, while the frame counter and the random
    // numbers go on. Then the game goes on where it was.
    void CheckPlayEffect(Id id, int frames)
    {
        RoomSession session([](uint16_t destination) { return MakeRoom(destination, OTHER_TRACK); }, MakePhysics(), MakeInputPlayback(), MUSIC,
            MakeEntityData());
        RoomGraphics room = MakeRoom(100, OTHER_TRACK);
        RoomEntity crate;
        crate.type = CRATE_TYPE;
        crate.speed = 1;
        crate.position = EntityPosition{13, 13, 8, 8, 80};
        room.entities.push_back(crate);
        // In the way of the player walking up (Joypad::right: towards -y)
        crate.hostile = true;
        crate.position = EntityPosition{16, 15, 8, 8, 0};
        room.entities.push_back(crate);
        session.Enter(std::move(room), EntityPosition{16, 16});
        CHECK_EQ(session.GetBodies().size(), 3u);
        // It falls a while
        for (int i = 0; i < 4; ++i)
        {
            session.OnTick({});
        }
        const int falling_z = session.GetBodies()[1].box.z;
        CHECK(falling_z < 80 && falling_z > 0);
        session.PlayEffect(id, frames);
        CHECK(session.IsBusy() && !session.IsChangingRoom());
        const EntityPosition player = session.GetPlayer().GetPosition();
        const uint16_t counter = session.GetFrameCounter();
        const uint16_t seed = session.GetRandom().GetSeed();
        Joypad up;
        up.right = true;
        const int length = frames > 0 ? frames : VisualEffect::Duration(id);
        for (int i = 0; i < length; ++i)
        {
            session.OnTick(up);
            const auto& fx = session.GetTransition();
            CHECK(fx.Active() && fx.GetId() == id);
            CHECK_EQ(session.GetBodies()[1].box.z, falling_z);
            CHECK_EQ(session.GetEntities().GetEntities()[0].position.z, falling_z);
            CHECK(!session.GetEvents().pending_hit);
            CHECK(!session.GetEvents().room_change);
            CHECK_EQ(session.GetPlayer().GetPosition().y, player.y);
            CHECK_EQ(session.GetPlayer().GetPosition().sub_y, player.sub_y);
            CHECK_EQ(session.GetDarkness(), 0);
            if (id == Id::WHITE) CHECK_EQ(fx.Colour(0x00E, Line::OTHER), 0xAAA);
        }
        CHECK_EQ(session.GetFrameCounter(), static_cast<uint16_t>(counter + length));
        // The VBlank's +1 a frame, and the stars' draws for the Nole warp
        if (id == Id::NOLE_OUT) CHECK(session.GetRandom().GetSeed() != static_cast<uint16_t>(seed + length));
        else CHECK_EQ(session.GetRandom().GetSeed(), static_cast<uint16_t>(seed + length));
        CHECK(!session.IsBusy());
        // Then the game goes on: the crate falls, and the player walks into the hostile one
        session.OnTick(up);
        CHECK(!session.GetTransition().Active());
        CHECK(session.GetBodies()[1].box.z < falling_z);
        bool hit = false;
        for (int i = 0; i < 30 && !hit; ++i)
        {
            hit = session.GetEvents().pending_hit.has_value();
            session.OnTick(up);
        }
        CHECK(hit);
        CHECK(!session.IsChangingRoom());
    }
}

int main()
{
    // The room's own index, as the game's Nole warp room (170) and the tree warp's music index (7),
    // makes no difference: only its data does
    CheckPad(100, OTHER_TRACK, false, Id::PAD, std::nullopt);
    CheckPad(170, 0x25, false, Id::PAD, std::nullopt);
    CheckPad(100, TREE_TRACK, false, Id::TREE_OUT, Id::TREE_IN);
    CheckPad(100, TREE_TRACK, true, Id::NOLE_OUT, Id::NOLE_IN);
    CheckPad(100, OTHER_TRACK, true, Id::NOLE_OUT, Id::NOLE_IN);
    CheckPlayEffect(Id::NOLE_OUT, 0);
    CheckPlayEffect(Id::WHITE, 1);
    CheckPlayEffect(Id::RED, 8);
    CheckPlayEffect(Id::TREE_IN, 0);
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
