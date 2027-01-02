// player_animation_test: the player's walk cycle (PlayerAnimation::OnTick) against a transliteration
// of the game's (PlayerMove, playeranim.asm:127-197), on random walks: the phase stepped by the
// speed, the frame stepped on (or back, walking backwards: CF_WALK_BACKWARDS) when the phase was a
// multiple of 8, a change of direction restarting the phase, and the pose chosen by the facing (the
// opposite one walking backwards: eori.b #DIR_FLIP). And through Player, in a hand-made room: the
// player's body's CombatFlags (which a behaviour script's or a condition's walk_backwards sets)
// turn the walk backwards, and a room's load clears them (InitPlayerForRoom, mapload.asm:398).
// The sword's swing against PlayerAttack (playeranim.asm:255-292) on random mixes of attacks
// (ACT_ATTACK1-4 and the other values of $0700), walks and jumps: the attack outranks the jump and
// the walk, each part's frame, the facings' animations and mirroring, and the walk stepping on from
// the attack's frame. Needs no ROM or archive (the attack poses are the US archive's).
#include "Check.h"
#include "PlaybackFixture.h"

#include "Player.h"
#include "PlayerAnimation.h"
#include "SpriteCollision.h"

#include <cstdint>
#include <cstdio>
#include <random>
#include <string>

namespace
{
    // The game's player sprite, as PlayerMove reads and writes it
    struct GameSprite
    {
        uint8_t anim_phase = 0;       // AnimPhase
        uint8_t animation_frame1 = 0; // AnimationFrame1: the frame * 4 in bits 2-4
        uint16_t animation_index = 0; // AnimationIndex: the animation * 4
        bool hflip = false;           // TileSource's TS_HFLIP
    };

    // PlayerMove (playeranim.asm:127-197), not carrying (d0's bits 6-7 clear: :133-140): d1 the new
    // action's walk bits, d2 the last frame's action (Player_PrevAction), speed g_PlayerSpeed+1,
    // rotation RotationAndSize, backwards CombatFlags' CF_WALK_BACKWARDS
    void PlayerMove(GameSprite& s, uint8_t d1, uint16_t d2, uint8_t speed, uint8_t rotation, bool backwards)
    {
        if (static_cast<uint8_t>(d2 & 0x0F) != d1) // :128-130
        {
            s.anim_phase = 0; // :131
        }
        s.animation_index = 0x08; // _walkAnim :134
        uint8_t d0 = s.anim_phase; // _walkPhase :143-144
        uint8_t phase = d0;
        uint8_t d7 = speed != 0 ? speed : 2; // :145-147
        phase = static_cast<uint8_t>(phase + d7); // _walkStep :150
        d7 = static_cast<uint8_t>(-d7);           // :151
        phase &= d7;                              // :152
        s.anim_phase = phase;                     // :153
        if ((d0 & 0x07) == 0) // :154-155
        {
            uint8_t frame = s.animation_frame1; // :156-157
            s.animation_frame1 &= 0xE0;          // :158
            frame = static_cast<uint8_t>(backwards ? frame - 4 : frame + 4); // :159-165
            frame &= 0x1C;                       // _walkSetFrame :168
            s.animation_frame1 |= frame;         // :169
        }
        uint8_t facing = rotation; // _walkFacing :174
        if (backwards)             // :175-176
        {
            facing ^= 0x80; // :177 eori.b #DIR_FLIP
        }
        facing &= 0xC0; // _walkFace :180
        if (facing == 0) // _walkNE
        {
            s.animation_index |= 0x08;
            s.hflip = false;
        }
        else if (facing == 0x80) // _walkSW
        {
            s.animation_index |= 0x0C;
            s.hflip = false;
        }
        else if (facing > 0x80) // _walkNW
        {
            s.animation_index |= 0x08;
            s.hflip = true;
        }
        else // SE
        {
            s.animation_index |= 0x0C;
            s.hflip = true;
        }
    }

    // PlayerAttack (playeranim.asm:255-292): d1 the action's attack bits; AnimationFrame a word (the
    // frame * 4, its high bits cleared too), AnimationIndex $38 away from the camera, $3C towards
    void PlayerAttack(GameSprite& s, uint16_t d1, uint8_t rotation)
    {
        s.animation_frame1 = d1 == 0x100 ? 0 : d1 == 0x200 ? 4 : d1 == 0x300 ? 8 : 0x0C;
        const uint8_t facing = rotation & 0xC0;
        s.animation_index = facing == 0 || facing > 0x80 ? 0x38 : 0x3C;
        s.hflip = facing == 0x40 || facing == 0xC0;
    }

    uint8_t RotationOf(Facing facing)
    {
        return static_cast<uint8_t>(static_cast<int>(facing) << 6);
    }

    void TestAgainstGame()
    {
        std::mt19937 random(520);
        for (int run = 0; run < 200; ++run)
        {
            PlayerAnimation engine;
            Facing facing = static_cast<Facing>(random() % 4);
            engine.Reset(facing);
            GameSprite game;
            uint16_t previous = 0;
            bool backwards = random() % 2 != 0;
            for (int tick = 0; tick < 100; ++tick)
            {
                // Mostly the same way, sometimes another; the speed the game's (2), slowed by a wall
                // (1), or another's (0, 3, 4); walking backwards now and then switched
                if (random() % 8 == 0)
                {
                    facing = static_cast<Facing>(random() % 4);
                }
                if (random() % 16 == 0)
                {
                    backwards = !backwards;
                }
                constexpr uint8_t SPEEDS[] = {2, 2, 2, 1, 0, 3, 4};
                const uint8_t speed = SPEEDS[random() % 7];
                const uint16_t action = PlayerAnimation::GetWalkAction(facing);
                engine.OnTick(action, speed, facing, backwards);
                PlayerMove(game, static_cast<uint8_t>(action & 0x0F), previous, speed, RotationOf(facing), backwards);
                previous = action;
                const SpritePose& pose = engine.GetPose();
                const bool same = pose.animation == game.animation_index / 4u && pose.frame == (game.animation_frame1 & 0x1Cu) / 4u &&
                                  pose.hflip == game.hflip;
                CHECK_MSG(same, "run " + std::to_string(run) + ", tick " + std::to_string(tick) + ": engine " +
                                    std::to_string(pose.animation) + "/" + std::to_string(pose.frame) + "/" + std::to_string(pose.hflip) +
                                    ", game " + std::to_string(game.animation_index / 4) + "/" +
                                    std::to_string((game.animation_frame1 & 0x1C) / 4) + "/" + std::to_string(game.hflip));
                if (!same)
                {
                    return;
                }
            }
        }
    }

    // Swings among walks: random attack values (every $0700 combination, with a walk's bits or a
    // jump's too, as in the air), and walks between them stepping the cycle on from the attack's frame
    void TestAttackAgainstGame()
    {
        std::mt19937 random(5200);
        for (int run = 0; run < 200; ++run)
        {
            PlayerAnimation engine;
            engine.SetAttackPose({14, 15, {0, 1, 2, 3}});
            Facing facing = static_cast<Facing>(random() % 4);
            engine.Reset(facing);
            GameSprite game;
            uint16_t previous = 0;
            int checked_attacks = 0;
            for (int tick = 0; tick < 100; ++tick)
            {
                if (random() % 8 == 0)
                {
                    facing = static_cast<Facing>(random() % 4);
                }
                uint16_t action = PlayerAnimation::GetWalkAction(facing);
                const bool attack = random() % 3 == 0;
                if (attack)
                {
                    action = static_cast<uint16_t>((random() % 7 + 1) << 8);
                    if (random() % 2 == 0)
                    {
                        action |= PlayerAnimation::GetWalkAction(facing);
                    }
                    if (random() % 4 == 0)
                    {
                        action |= PlayerAnimation::JUMP;
                    }
                }
                engine.OnTick(action, 2, facing, false);
                if (attack)
                {
                    PlayerAttack(game, action & 0x0700, RotationOf(facing));
                    ++checked_attacks;
                }
                else
                {
                    PlayerMove(game, static_cast<uint8_t>(action & 0x0F), previous, 2, RotationOf(facing), false);
                }
                previous = action;
                const SpritePose& pose = engine.GetPose();
                const bool same = pose.animation == game.animation_index / 4u && pose.frame == (game.animation_frame1 & 0x1Cu) / 4u &&
                                  pose.hflip == game.hflip;
                CHECK_MSG(same, "attack run " + std::to_string(run) + ", tick " + std::to_string(tick) + " (action " +
                                    std::to_string(action) + "): engine " + std::to_string(pose.animation) + "/" +
                                    std::to_string(pose.frame) + "/" + std::to_string(pose.hflip) + ", game " +
                                    std::to_string(game.animation_index / 4) + "/" + std::to_string((game.animation_frame1 & 0x1C) / 4) +
                                    "/" + std::to_string(game.hflip));
                if (!same)
                {
                    return;
                }
            }
            CHECK(checked_attacks > 0);
        }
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

    // A flat room of 9x9 cells at level 0 (map cells 12-20)
    RoomGraphics MakeRoom()
    {
        RoomGraphics room;
        room.info.index = room.info.original = 1;
        room.map.heightmap_width = room.map.heightmap_height = 9;
        room.map.heightmap.assign(81, 0);
        return room;
    }

    void TestThroughPlayer()
    {
        Player player(MakePhysics(), MakeInputPlayback());
        const RoomGraphics room = MakeRoom();
        player.Enter(room, EntityPosition{16, 16, 8, 8, 0, Facing::SOUTH_EAST});
        Joypad south_east;
        south_east.right = south_east.down = true;
        // Walking south-east, backwards: drawn as walking north-west (animation 2, mirrored), the
        // cycle counting down from 0: 7 on the first frame, 6 four frames later
        player.GetSprites()[0].combat_flags |= SpriteBody::CF_WALK_BACKWARDS;
        player.OnTick(south_east);
        CHECK_EQ(player.GetPose().animation, std::size_t{2});
        CHECK(player.GetPose().hflip);
        CHECK_EQ(player.GetPose().frame, std::size_t{7});
        for (int tick = 0; tick < 4; ++tick)
        {
            player.OnTick(south_east);
        }
        CHECK_EQ(player.GetPose().frame, std::size_t{6});
        CHECK(player.GetPosition().x > 16 || player.GetPosition().sub_x > 8);
        // A room's load clears it: forwards again, drawn as walking south-east (animation 3,
        // mirrored), the cycle counting up
        player.Enter(room, EntityPosition{16, 16, 8, 8, 0, Facing::SOUTH_EAST});
        CHECK_EQ(player.GetSprites()[0].combat_flags & SpriteBody::CF_WALK_BACKWARDS, 0);
        player.OnTick(south_east);
        CHECK_EQ(player.GetPose().animation, std::size_t{3});
        CHECK(player.GetPose().hflip);
        CHECK_EQ(player.GetPose().frame, std::size_t{1});
    }

    // The climb's start (_neLadder: clr.w AnimationFrame, move.b #$FF,AnimPhase) is in the pose at once:
    // nothing else poses a player in another form (their animator has no climb)
    void TestClimbStart()
    {
        PlayerAnimation animation;
        animation.SetFrame(SpritePose{1, 3, true}, 5, 0);
        animation.StartClimb();
        CHECK_EQ(animation.GetPose().frame, std::size_t{0});
        CHECK_EQ(animation.GetPose().animation, std::size_t{1});
        CHECK_EQ(animation.GetPhase(), 0xFF);
    }
}

int main()
{
    TestAgainstGame();
    TestAttackAgainstGame();
    TestThroughPlayer();
    TestClimbStart();
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
