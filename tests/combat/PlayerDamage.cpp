// player_damage_test: the player side of combat (src/combat/PlayerDamage.h, CB3). First
// combat::ProcessPlayerDamage on its own RAM, by results worked by hand from the asm
// (combat.asm:785-886, :921-938) with the US release's values (entities/combat.yaml,
// input_playback.yaml's uses): a contact hit and a directed one, each facing's recoil, a hit of
// strength 0, a death, the hit held while g_PlayerAnimation is set, each stage of the hurt timer,
// the paralysis roll in its table and past it, and the engine's "no player damage". Then in a
// RoomSession on hand-made rooms: the damage floors (spikes, swamp, lava; the boots that block them;
// standing on the floor itself; the hurt timer's gate, one hit every 64 frames), a floor hit kept
// through a menu opened on its frame, the damage pose and its freeze, the flicker (the player not
// listed while IF_NO_DRAW is set), the "no player damage" switch, and the rules' strict read
// (MakePlayerDamageRules). Needs no ROM or archive.
#include "Check.h"
#include "PlaybackFixture.h"

#include "EquipmentRules.h"
#include "GameRandom.h"
#include "Player.h"
#include "RoomSession.h"
#include "combat/CombatRules.h"
#include "combat/PlayerDamage.h"
#include "state/GameState.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    using combat::PlayerDamageOutcome;
    using combat::PlayerDamageRam;
    using Kind = PlayerDamageOutcome::Kind;

    // The US release's entities/combat.yaml (its player_damage and death sections)
    CombatRules MakeCombat()
    {
        CombatRules combat;
        combat.values["player_damage.spread"] = {0x60};
        combat.values["player_damage.paralysis_clear_chance"] = {3, 2, 1};
        combat.values["player_damage.hurt_timer_start"] = {1};
        combat.values["player_damage.hurt_no_rotate"] = {2};
        combat.values["player_damage.hurt_recover"] = {0x10};
        combat.values["player_damage.hurt_end"] = {0x40};
        combat.values["player_damage.hurt_flicker_mask"] = {7};
        combat.values["player_damage.hit_sound"] = {0x61};
        combat.values["player_damage.pose_away"] = {0x44};
        combat.values["player_damage.pose_towards"] = {0x48};
        combat.values["death.sound"] = {0x65};
        return combat;
    }

    const combat::PlayerDamageRules& Rules()
    {
        static const combat::PlayerDamageRules rules = combat::MakePlayerDamageRules(MakeCombat(), MakeInputPlayback());
        return rules;
    }

    // A hit pending on a player at full health $400, defence $100, facing NE
    PlayerDamageRam Hit(uint8_t code, uint16_t strength)
    {
        PlayerDamageRam ram;
        ram.pending_code = code;
        ram.strength = strength;
        ram.health = 0x400;
        ram.defence = 0x100;
        return ram;
    }

    void TestRules()
    {
        const combat::PlayerDamageRules& rules = Rules();
        CHECK_EQ(rules.spread, 0x60);
        CHECK_EQ(rules.pose_away, std::size_t{0x11});
        CHECK_EQ(rules.pose_towards, std::size_t{0x12});
        CHECK(rules.recoil == (std::array<std::size_t, 4>{7, 5, 6, 4}));
        CHECK_EQ(rules.death, std::size_t{8});
        CHECK_EQ(rules.hit_sound, 0x61);
        CHECK_EQ(rules.death_sound, 0x65);
        // What the engine can't run is refused, saying why
        const auto refused = [](CombatRules combat, InputPlaybackRules playback, const std::string& part)
        {
            try
            {
                combat::MakePlayerDamageRules(combat, playback);
            }
            catch (const std::runtime_error& e)
            {
                return std::string(e.what()).find(part) != std::string::npos;
            }
            return false;
        };
        CombatRules odd = MakeCombat();
        odd.values["player_damage.pose_towards"] = {0x4A};
        CHECK(refused(odd, MakeInputPlayback(), "pose_towards isn't a multiple of 4"));
        CombatRules loud = MakeCombat();
        loud.values["death.sound"] = {0x165};
        CHECK(refused(loud, MakeInputPlayback(), "death.sound is past a byte"));
        CombatRules never = MakeCombat();
        never.values["player_damage.hurt_timer_start"] = {0};
        CHECK(refused(never, MakeInputPlayback(), "hurt_timer_start is 0"));
        InputPlaybackRules short_table = MakeInputPlayback();
        short_table.recoil.sw = 200;
        CHECK(refused(MakeCombat(), short_table, "uses.recoil.sw"));
        InputPlaybackRules no_death = MakeInputPlayback();
        no_death.death = 200;
        CHECK(refused(MakeCombat(), no_death, "uses.death"));
    }

    void TestDamageOutput()
    {
        // 0 for strength 0, no number drawn
        GameRandom random(0x1234);
        CHECK_EQ(combat::CalculateEnemyDamageOutput(0, 0x100, 0x60, random), 0);
        CHECK_EQ(random.GetSeed(), 0x1234);
        // base = (strength * defence) >> 8, low word; + (base >> 8) * Random($60)
        // $2345 * $180 = $34E780 >> 8 = $34E7; seed $1234 * 13 + 7 = $ECAB; ($ECAB * $60) >> 16 = $58;
        // $34E7 + $34 * $58 = $34E7 + $11E0 = $46C7
        CHECK_EQ(combat::CalculateEnemyDamageOutput(0x2345, 0x180, 0x60, random), 0x46C7);
        CHECK_EQ(random.GetSeed(), 0xECAB);
        // In a word: $FFFF * $FFFF >> 8 = $FFFE00 (low word $FE00), + $FE * Random($60)
        GameRandom wrap(0);
        // seed 7: (7 * $60) >> 16 = 0
        CHECK_EQ(combat::CalculateEnemyDamageOutput(0xFFFF, 0xFFFF, 0x60, wrap), 0xFE00);
    }

    void TestContactHit()
    {
        // $80 from facing NE: the damage, the facing kept, DamageRecoilCmd[NE] (7), the timer at 1,
        // ACT_DAMAGE, the hit sound, IF_HURT, the hit cleared (the strength kept)
        PlayerDamageRam ram = Hit(0x80, 0x100);
        ram.action = 0x0001;
        GameRandom random(0);
        const PlayerDamageOutcome out = combat::ProcessPlayerDamage(ram, Rules(), random);
        CHECK(out.kind == Kind::HIT);
        CHECK_EQ(out.damage, 0x100);
        CHECK_EQ(ram.health, 0x300);
        CHECK_EQ(ram.facing, 0);
        CHECK(out.playback == std::optional<std::size_t>{7});
        CHECK_EQ(ram.hurt_timer, 1);
        CHECK_EQ(ram.action, 0x2001);
        CHECK(out.sounds == std::vector<uint8_t>{0x61});
        CHECK(ram.hurt);
        CHECK_EQ(ram.pending_code, 0);
        CHECK_EQ(ram.strength, 0x100);
        CHECK_EQ(random.GetSeed(), 7);
        CHECK(!out.paralysis_offset);
        // Each facing's recoil ($80 keeps it): NE 7, SE 5, SW 6, NW 4
        const std::size_t recoil[] = {7, 5, 6, 4};
        for (uint8_t facing = 0; facing < 4; ++facing)
        {
            PlayerDamageRam each = Hit(0x80, 0x100);
            each.facing = facing;
            GameRandom r(0);
            const PlayerDamageOutcome taken = combat::ProcessPlayerDamage(each, Rules(), r);
            CHECK_EQ(each.facing, facing);
            CHECK(taken.playback == std::optional<std::size_t>{recoil[facing]});
        }
    }

    void TestDirectedHit()
    {
        // $40 | the mover's direction: the player turned to face it ((code & 3) ^ 2), then that
        // facing's recoil (away from it)
        const uint8_t faces[] = {2, 3, 0, 1};
        const std::size_t recoil[] = {7, 5, 6, 4};
        for (uint8_t direction = 0; direction < 4; ++direction)
        {
            PlayerDamageRam ram = Hit(static_cast<uint8_t>(0x40 | direction), 0x100);
            ram.facing = 1;
            GameRandom random(0);
            const PlayerDamageOutcome out = combat::ProcessPlayerDamage(ram, Rules(), random);
            CHECK_EQ(ram.facing, faces[direction]);
            CHECK(out.playback == std::optional<std::size_t>{recoil[faces[direction]]});
        }
        // Any code without bit 7 is directed (only its low two bits read): $03 faces SE
        PlayerDamageRam odd = Hit(0x03, 0x100);
        GameRandom random(0);
        combat::ProcessPlayerDamage(odd, Rules(), random);
        CHECK_EQ(odd.facing, 1);
    }

    void TestStrengthZero()
    {
        // A hit of 0: no number drawn, no health lost, but the recoil, the timer and the sound
        PlayerDamageRam ram = Hit(0x80, 0);
        GameRandom random(0x4321);
        const PlayerDamageOutcome out = combat::ProcessPlayerDamage(ram, Rules(), random);
        CHECK(out.kind == Kind::HIT);
        CHECK_EQ(out.damage, 0);
        CHECK_EQ(ram.health, 0x400);
        CHECK_EQ(random.GetSeed(), 0x4321);
        CHECK_EQ(ram.hurt_timer, 1);
        CHECK(out.sounds == std::vector<uint8_t>{0x61});
    }

    void TestDeath()
    {
        // Health to 0 (RemoveHealth clamps): PlayerDeath: the timer and the hit cleared,
        // g_PlayerAnimation 1, PlaybackInput(8), the death sound, g_PlayerStatus cleared; no recoil,
        // no ACT_DAMAGE, no IF_HURT
        PlayerDamageRam ram = Hit(0x80, 0x100);
        ram.health = 0x80;
        ram.status = 0x15;
        GameRandom seed(0);
        const PlayerDamageOutcome out = combat::ProcessPlayerDamage(ram, Rules(), seed);
        CHECK(out.kind == Kind::DEATH);
        CHECK_EQ(ram.health, 0);
        CHECK_EQ(ram.special_animation, 1);
        CHECK(out.playback == std::optional<std::size_t>{8});
        CHECK(out.sounds == std::vector<uint8_t>{0x65});
        CHECK_EQ(ram.status, 0);
        CHECK_EQ(ram.hurt_timer, 0);
        CHECK_EQ(ram.pending_code, 0);
        CHECK_EQ(ram.action, 0);
        CHECK(!ram.hurt);
        // Exactly the health left is a death too
        PlayerDamageRam exact = Hit(0x80, 0x100);
        exact.health = 0x100;
        GameRandom random(0);
        CHECK(combat::ProcessPlayerDamage(exact, Rules(), random).kind == Kind::DEATH);
    }

    void TestHeld()
    {
        // g_PlayerAnimation set: nothing at all, the hit kept, the timer not run
        PlayerDamageRam ram = Hit(0x80, 0x100);
        ram.special_animation = 2;
        ram.hurt_timer = 5;
        GameRandom random(9);
        const PlayerDamageOutcome out = combat::ProcessPlayerDamage(ram, Rules(), random);
        CHECK(out.kind == Kind::HELD);
        CHECK_EQ(ram.pending_code, 0x80);
        CHECK_EQ(ram.hurt_timer, 5);
        CHECK_EQ(ram.health, 0x400);
        CHECK_EQ(random.GetSeed(), 9);
        // No hit, no timer: nothing
        PlayerDamageRam idle;
        CHECK(combat::ProcessPlayerDamage(idle, Rules(), random).kind == Kind::NONE);
    }

    void TestHurtTimer()
    {
        // The timer running: the frame's hit dropped, the timer on by one
        const auto step = [](PlayerDamageRam ram)
        {
            GameRandom random(0);
            const PlayerDamageOutcome out = combat::ProcessPlayerDamage(ram, Rules(), random);
            CHECK(out.kind == Kind::TIMER);
            CHECK(out.sounds.empty());
            CHECK_EQ(random.GetSeed(), 0);
            return ram;
        };
        PlayerDamageRam ram = Hit(0x80, 0x100);
        ram.hurt_timer = 1;
        ram.hurt = true;
        ram.hit_effect = 3;
        // 2: IF_NO_ROTATE (and nothing more)
        ram = step(ram);
        CHECK_EQ(ram.hurt_timer, 2);
        CHECK(ram.no_rotate && !ram.no_draw);
        CHECK_EQ(ram.pending_code, 0);
        CHECK_EQ(ram.health, 0x400);
        // 3 to $0F: nothing
        ram.hurt_timer = 0x0E;
        ram = step(ram);
        CHECK(ram.no_rotate && !ram.no_draw && ram.hit_effect == 3);
        // $10: the hit effect bits and IF_NO_ROTATE cleared, no flicker yet
        ram = step(ram);
        CHECK_EQ(ram.hurt_timer, 0x10);
        CHECK(!ram.no_rotate && !ram.no_draw);
        CHECK_EQ(ram.hit_effect, 0);
        // $11 on: IF_NO_DRAW turned over each frame
        ram = step(ram);
        CHECK(ram.no_draw);
        ram = step(ram);
        CHECK(!ram.no_draw);
        // ...but not while a hit effect shows (RenderFlags & 7)
        ram.hit_effect = 1;
        ram = step(ram);
        CHECK(!ram.no_draw);
        ram.hit_effect = 0;
        // $40: the timer and IF_HURT cleared, and the flicker's turn too
        ram.hurt_timer = 0x3F;
        ram.no_draw = true;
        ram = step(ram);
        CHECK_EQ(ram.hurt_timer, 0);
        CHECK(!ram.hurt);
        CHECK(!ram.no_draw);
        // The next hit is taken again
        ram.pending_code = 0x80;
        GameRandom random(0);
        CHECK(combat::ProcessPlayerDamage(ram, Rules(), random).kind == Kind::HIT);
        // Past $40 (a timer the game never reaches but a state could hold) it runs to the byte's
        // wrap, flickering
        PlayerDamageRam past;
        past.hurt_timer = 0xFF;
        past = step(past);
        CHECK_EQ(past.hurt_timer, 0);
    }

    void TestParalysis()
    {
        // STATUS_PARALYSIS: the count's word of ParalysisClearChance, the count on by 2, cleared if
        // Random(chance) is 0. Seed 0 -> 7: (7 * 3) >> 16 = 0: cleared
        PlayerDamageRam ram = Hit(0x80, 0);
        ram.status = 0x04 | 0x01;
        GameRandom random(0);
        PlayerDamageOutcome out = combat::ProcessPlayerDamage(ram, Rules(), random);
        CHECK(out.paralysis_offset == std::optional<int>{0});
        CHECK(out.paralysis_cleared);
        CHECK_EQ(ram.status, 0x01);
        CHECK_EQ(ram.paralysis_checks, 2);
        CHECK_EQ(random.GetSeed(), 7);
        // Count 2: chance 2. Seed $C000 -> $C000 * 13 + 7 = $9C007, $C007: ($C007 * 2) >> 16 = 1: kept
        PlayerDamageRam kept = Hit(0x80, 0);
        kept.status = 0x04;
        kept.paralysis_checks = 2;
        GameRandom high(0xC000);
        out = combat::ProcessPlayerDamage(kept, Rules(), high);
        CHECK(out.paralysis_offset == std::optional<int>{2});
        CHECK(!out.paralysis_cleared);
        CHECK_EQ(kept.status, 0x04);
        CHECK_EQ(kept.paralysis_checks, 4);
        // Count 4: chance 1, always cleared
        PlayerDamageRam last = Hit(0x80, 0);
        last.status = 0x04;
        last.paralysis_checks = 4;
        GameRandom any(0xFFFF);
        out = combat::ProcessPlayerDamage(last, Rules(), any);
        CHECK(out.paralysis_cleared && last.status == 0);
        // Past the table (count 6): the number drawn, nothing cleared, said
        PlayerDamageRam past = Hit(0x80, 0);
        past.status = 0x04;
        past.paralysis_checks = 6;
        GameRandom drawn(0);
        out = combat::ProcessPlayerDamage(past, Rules(), drawn);
        CHECK(out.paralysis_past_table);
        CHECK(!out.paralysis_cleared);
        CHECK_EQ(past.status, 0x04);
        CHECK_EQ(drawn.GetSeed(), 7);
        CHECK_EQ(past.paralysis_checks, 8);
        // Negative (count $FE: offset -2), before it: the same
        PlayerDamageRam before = Hit(0x80, 0);
        before.status = 0x04;
        before.paralysis_checks = 0xFE;
        GameRandom r(0);
        out = combat::ProcessPlayerDamage(before, Rules(), r);
        CHECK(out.paralysis_offset == std::optional<int>{-2});
        CHECK(out.paralysis_past_table);
        CHECK_EQ(before.paralysis_checks, 0);
        // Not paralysed: no roll, no number
        PlayerDamageRam free = Hit(0x80, 0);
        GameRandom none(5);
        out = combat::ProcessPlayerDamage(free, Rules(), none);
        CHECK(!out.paralysis_offset);
        CHECK_EQ(none.GetSeed(), 5);
        // A death rolls nothing
        PlayerDamageRam dying = Hit(0x80, 0x500);
        dying.status = 0x04;
        GameRandom d(0);
        out = combat::ProcessPlayerDamage(dying, Rules(), d);
        CHECK(out.kind == Kind::DEATH && !out.paralysis_offset);
        CHECK_EQ(dying.paralysis_checks, 0);
    }

    void TestNoPlayerDamage()
    {
        // remove_health false: everything but the health (the number still drawn)
        PlayerDamageRam ram = Hit(0x80, 0x500);
        GameRandom random(0);
        const PlayerDamageOutcome out = combat::ProcessPlayerDamage(ram, Rules(), random, false);
        CHECK(out.kind == Kind::HIT);
        CHECK_EQ(out.damage, 0x500);
        CHECK_EQ(ram.health, 0x400);
        CHECK_EQ(ram.hurt_timer, 1);
        CHECK_EQ(random.GetSeed(), 7);
    }

    // The session's

    constexpr uint8_t FLOOR_NORMAL = 0x00, FLOOR_SPIKES = 0x10, FLOOR_SWAMP = 0x19, FLOOR_LAVA = 0x29;
    constexpr uint16_t IRON_BOOTS = 6, FIREPROOF_BOOTS = 5;
    const RoomMusic MUSIC{{0x25}, 0x1D};

    PhysicsRules MakePhysics()
    {
        // The US release's (its entities/physics.yaml), as SpecialFloors.cpp's
        PhysicsRules physics;
        physics.player_size = 8;
        physics.player_height = 31;
        physics.fall_steps = {1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
        physics.flat_top_sprite = 28;
        physics.non_hostile_test_blocks_permanent = true;
        physics.overlapping_player_moves = PhysicsRules::OverlappingMoves::TEST_NON_HOSTILE;
        physics.staircase_up = {8, 0x11, 0x1C, 0x70, 9, 0x90};
        physics.staircase_down = {6, 0x11, 0x1C, 0x70, 2, 0x20};
        physics.statue_effect = static_cast<uint8_t>(VisualEffect::Id::WHITE);
        physics.statue_health = 0xFFFF;
        physics.statue_sound = 0x5A;
        physics.spikes_damage = {FLOOR_SPIKES, 0x100, IRON_BOOTS};
        physics.swamp_damage = {FLOOR_SWAMP, 0x100, {}};
        physics.lava_damage = {FLOOR_LAVA, 0x500, FIREPROOF_BOOTS};
        return physics;
    }

    // A flat room of 9x9 cells at level 0 (map cells 12-20), every cell of the given floor type
    RoomGraphics MakeRoom(uint16_t index, uint8_t floor_type)
    {
        RoomGraphics room;
        room.info.index = room.info.original = index;
        room.info.name = "Room" + std::to_string(index);
        room.info.music = 0x25;
        room.map.heightmap_width = room.map.heightmap_height = 9;
        room.map.heightmap.assign(81, floor_type);
        return room;
    }

    std::shared_ptr<GameState> MakeState()
    {
        GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100};
        auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 0; });
        state->health = 0x1000;
        state->max_health = 0x1000;
        return state;
    }

    struct Session
    {
        std::shared_ptr<GameState> state = MakeState();
        RoomSession session;

        Session(uint8_t floor, EntityPosition start = {16, 16, 8, 8, 0, Facing::NORTH_EAST}, std::optional<uint16_t> boots = {},
                bool damage = true)
            : session([](uint16_t index) { return MakeRoom(index, FLOOR_NORMAL); }, MakePhysics(), MakeInputPlayback(), MUSIC, {}, state)
        {
            state->equipped[GameState::BOOTS] = boots;
            if (damage)
            {
                auto equipment = std::make_shared<EquipmentRules>();
                equipment->default_armour_defence = 0x100;
                session.SetPlayerDamage(std::make_shared<const combat::PlayerDamageRules>(Rules()), equipment);
            }
            session.Enter(MakeRoom(1, floor), start);
        }
        // Ticks with pad, the hits taken (each tick's)
        std::vector<int> Run(int ticks, const Joypad& pad = {})
        {
            std::vector<int> hits;
            for (int t = 0; t < ticks; ++t)
            {
                session.OnTick(pad);
                const auto& taken = session.GetEvents().player_damage;
                if (taken && (taken->kind == Kind::HIT || taken->kind == Kind::DEATH))
                {
                    hits.push_back(t);
                }
            }
            return hits;
        }
    };

    void TestDamageFloors()
    {
        {
            // Spikes: a contact hit of $100 at :24, taken at :42 the same tick; then one every 64
            // ticks while the timer gates the floor (it runs 1 to $3F, cleared at $40)
            Session s(FLOOR_SPIKES);
            const std::vector<int> hits = s.Run(200);
            CHECK(hits == (std::vector<int>{0, 64, 128, 192}));
            const auto& taken = s.session.GetEvents();
            CHECK(!taken.player_damage || taken.player_damage->kind == Kind::TIMER);
            CHECK(s.state->health < 0x1000 - 4 * 0x100 + 1);
        }
        {
            Session s(FLOOR_SPIKES);
            s.session.OnTick({});
            const auto& events = s.session.GetEvents();
            CHECK(events.pending_hit && events.pending_hit->code == 0x80 && events.pending_hit->strength == 0x100 &&
                  events.pending_hit->attacker == -1);
            CHECK(events.player_damage && events.player_damage->kind == Kind::HIT);
            CHECK_EQ(s.state->transient.combat.hurt_timer, 1);
            // clr.b g_PlayerPendingHit: the code cleared, Player_AttackStrength kept
            CHECK_EQ(s.state->transient.combat.pending_hit.code, 0);
            CHECK_EQ(s.state->transient.combat.pending_hit.strength, 0x100);
            CHECK(std::find(events.sounds.begin(), events.sounds.end(), 0x61) != events.sounds.end());
            // While the timer runs the floor writes nothing (_floorDamage's tst.b g_PlayerHurtTimer):
            // Player_AttackStrength left as another writer left it, until the hit at tick 64
            s.state->transient.combat.pending_hit.strength = 0x1234;
            for (int t = 1; t < 64; ++t)
            {
                s.session.OnTick({});
                CHECK_MSG(s.state->transient.combat.pending_hit.strength == 0x1234 && !s.session.GetEvents().pending_hit,
                          "tick " + std::to_string(t) + ": the floor gated by the timer");
            }
            s.session.OnTick({});
            CHECK(s.session.GetEvents().pending_hit && s.session.GetEvents().pending_hit->strength == 0x100);
            CHECK_EQ(s.state->transient.combat.pending_hit.strength, 0x100);
        }
        // Iron Boots block the spikes, not the swamp; Fireproof Boots the lava, not the spikes
        CHECK(Session(FLOOR_SPIKES, {16, 16, 8, 8, 0, Facing::NORTH_EAST}, IRON_BOOTS).Run(10).empty());
        CHECK(Session(FLOOR_SWAMP, {16, 16, 8, 8, 0, Facing::NORTH_EAST}, IRON_BOOTS).Run(10) == std::vector<int>{0});
        CHECK(Session(FLOOR_SWAMP).Run(10) == std::vector<int>{0});
        CHECK(Session(FLOOR_LAVA, {16, 16, 8, 8, 0, Facing::NORTH_EAST}, FIREPROOF_BOOTS).Run(10).empty());
        CHECK(Session(FLOOR_SPIKES, {16, 16, 8, 8, 0, Facing::NORTH_EAST}, FIREPROOF_BOOTS).Run(10) == std::vector<int>{0});
        {
            // Lava: $500
            Session s(FLOOR_LAVA);
            s.session.OnTick({});
            CHECK(s.session.GetEvents().pending_hit && s.session.GetEvents().pending_hit->strength == 0x500);
        }
        {
            // Only standing on the floor itself (_chkStandingOnFloor): from z 40 the player falls
            // and is hit once landed
            Session s(FLOOR_SPIKES, {16, 16, 8, 8, 40, Facing::NORTH_EAST});
            const std::vector<int> hits = s.Run(30);
            CHECK(!hits.empty() && hits.front() > 0);
            CHECK_EQ(s.session.GetPlayer().GetPosition().z, 0);
        }
        {
            // The normal floor: nothing
            CHECK(Session(FLOOR_NORMAL).Run(10).empty());
        }
        {
            // Without the damage rules (or a state) the floor's hit is only recorded
            Session s(FLOOR_SPIKES, {16, 16, 8, 8, 0, Facing::NORTH_EAST}, {}, false);
            s.session.OnTick({});
            CHECK(s.session.GetEvents().pending_hit.has_value());
            CHECK(!s.session.GetEvents().player_damage);
            CHECK_EQ(s.state->health, 0x1000);
        }
    }

    void TestMenuKeepsTheHit()
    {
        // Start on the tick the floor queues the hit (:24): the menu stops the frame at :27, the hit
        // stays the state's, and the tick after the menu takes it
        Session s(FLOOR_SPIKES);
        Joypad start;
        start.start = true;
        s.session.OnTick(start);
        CHECK(s.session.GetEvents().menu_requested);
        CHECK(!s.session.GetEvents().player_damage);
        CHECK(s.state->transient.combat.pending_hit.code == 0x80);
        CHECK_EQ(s.state->health, 0x1000);
        for (int t = 0; t < 40 && !s.session.InMenu(); ++t)
        {
            s.session.OnTick({});
        }
        CHECK(s.session.InMenu());
        s.session.CloseMenu();
        bool taken = false;
        int amount = 0;
        for (int t = 0; t < 80 && !taken; ++t)
        {
            s.session.OnTick({});
            const auto& damage = s.session.GetEvents().player_damage;
            taken = damage && damage->kind == Kind::HIT;
            amount = taken ? damage->damage : 0;
        }
        CHECK(taken);
        // $100 and a random part below the spread ($60), which goes by the frames the menu took
        CHECK(amount >= 0x100 && amount < 0x160);
        CHECK_EQ(s.state->health, 0x1000 - amount);
    }

    void TestNoPlayerDamageSwitch()
    {
        Session s(FLOOR_SPIKES);
        s.session.SetPlayerDamageOff(true);
        CHECK(s.session.IsPlayerDamageOff());
        CHECK(s.Run(70) == (std::vector<int>{0, 64}));
        CHECK_EQ(s.state->health, 0x1000);
        CHECK(s.state->transient.combat.hurt_timer != 0);
    }

    void TestPoseAndFlicker()
    {
        // Facing NE: the pose away ($44 / 4), not mirrored; frozen while IF_NO_ROTATE (2 to $0F)
        // though the recoil walks them SW; then the flicker: not listed every other tick
        Session s(FLOOR_SPIKES);
        s.session.OnTick({});
        CHECK_EQ(s.session.GetPlayer().GetPose().animation, std::size_t{0x11});
        CHECK(!s.session.GetPlayer().GetPose().hflip);
        for (int t = 1; t < 15; ++t)
        {
            s.session.OnTick({});
            CHECK_MSG(s.session.GetPlayer().GetPose().animation == 0x11, "frozen at tick " + std::to_string(t));
        }
        int shown = 0, hidden = 0;
        for (int t = 15; t < 63; ++t)
        {
            s.session.OnTick({});
            bool listed = false;
            for (const auto& sprite : s.session.GetSprites())
            {
                listed = listed || !sprite.entity;
            }
            const bool no_draw = s.state->transient.combat.no_draw;
            CHECK_MSG(listed == !no_draw, "tick " + std::to_string(t) + ": listed as IF_NO_DRAW says");
            (no_draw ? hidden : shown) += 1;
        }
        CHECK(shown > 20 && hidden > 20);
        {
            // Hidden with RF_LAYOUT_DIRTY set (a write to their sprite): _offScreen lists them for the
            // reload but clears ScreenX, so they still don't show
            Session d(FLOOR_SPIKES);
            d.Run(20);
            int dirty_hidden = 0;
            for (int t = 20; t < 60; ++t)
            {
                const_cast<SpriteList&>(d.session.GetBodies())[0].layout_dirty = true;
                d.session.OnTick({});
                bool listed = false;
                for (const auto& sprite : d.session.GetSprites())
                {
                    listed = listed || !sprite.entity;
                }
                const bool no_draw = d.state->transient.combat.no_draw;
                CHECK_MSG(listed == !no_draw, "tick " + std::to_string(t) + ": dirty, shown as IF_NO_DRAW says");
                dirty_hidden += no_draw;
            }
            CHECK(dirty_hidden > 10);
        }
        // Shown hidden entities (the debug view): the player too
        s.session.SetShowHiddenEntities(true);
        for (int t = 0; t < 3; ++t)
        {
            s.session.OnTick({});
            bool listed = false;
            for (const auto& sprite : s.session.GetSprites())
            {
                listed = listed || !sprite.entity;
            }
            CHECK(listed);
        }
        {
            // Facing SE: towards ($48 / 4), mirrored; SW: towards, not; NW: away, mirrored
            const std::pair<Facing, std::pair<std::size_t, bool>> poses[] = {
                {Facing::SOUTH_EAST, {0x12, true}}, {Facing::SOUTH_WEST, {0x12, false}}, {Facing::NORTH_WEST, {0x11, true}}};
            for (const auto& [facing, pose] : poses)
            {
                Session each(FLOOR_SPIKES, {16, 16, 8, 8, 0, facing});
                each.session.OnTick({});
                CHECK_EQ(each.session.GetPlayer().GetPose().animation, pose.first);
                CHECK_EQ(each.session.GetPlayer().GetPose().hflip, pose.second);
            }
        }
    }
}

int main()
{
    TestRules();
    TestDamageOutput();
    TestContactHit();
    TestDirectedHit();
    TestStrengthZero();
    TestDeath();
    TestHeld();
    TestHurtTimer();
    TestParalysis();
    TestNoPlayerDamage();
    TestDamageFloors();
    TestMenuKeepsTheHit();
    TestNoPlayerDamageSwitch();
    TestPoseAndFlicker();
    std::printf("player_damage_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
