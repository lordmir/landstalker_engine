// faint_test: the player's collapse and what ends it (src/combat/Faint.h, CB4). First the rules'
// strict read (MakeFaintRules) and combat::LoadPlayerSpecialAnimation on its own RAM, by results
// worked by hand from the asm (playerspecialanim.asm:14-145) with the US release's values
// (entities/combat.yaml's faint and game_over, input_playback.yaml's uses): the count and the poses
// for each facing, IF_NO_ROTATE, the end's branches in the game's order (the duel, the rescue, the
// stall, the revive by the EkeEke count, game over), and ReviveWait's VBlanks. Then in a RoomSession
// on hand-made rooms: a death's collapse and the pad locked (_liveInput), the revive (the EkeEke
// used, Friday's wait, the heal by the item use module's ekeeke_heal, the hurt timer from $10, a hit
// queued during the collapse dropped by it, the flicker's even toggles), game over (the sound
// command, FadeToBlack, the wait, IsGameOver, nothing after), an EkeEke never carried, the stall,
// the Massan rescue (its fades, the room, the cell, the facing, hidden, Friday, the lock), the duel's
// actions logged, the debug faint, and a session without the faint rules. Needs no ROM or archive.
#include "Check.h"
#include "PlaybackFixture.h"

#include "EquipmentRules.h"
#include "Player.h"
#include "RoomSession.h"
#include "combat/CombatRules.h"
#include "combat/Faint.h"
#include "combat/PlayerDamage.h"
#include "friday/Friday.h"
#include "friday/FridayRules.h"
#include "items/ItemUseRunner.h"
#include "state/GameState.h"

#include <landstalker/items/ItemUse.h>

#include <cstdio>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    using Kind = combat::CollapseOutcome::Kind;
    namespace IU = Landstalker::ItemUse;

    // The US release's entities/combat.yaml (its player_damage, death, game_over and faint sections)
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
        combat.values["game_over.sound"] = {0xFFFD};
        combat.values["game_over.wait"] = {0xB4};
        combat.values["faint.animation"] = {0x44};
        combat.values["faint.stages"] = {0x2, 0xF, 0x14, 0x19};
        combat.values["faint.frames"] = {0x4, 0x8, 0xC, 0x10};
        combat.values["faint.end"] = {0x96};
        combat.values["faint.duel_flag"] = {0x2F};
        combat.values["faint.duel_collapse_action"] = {0x32};
        combat.values["faint.duel_resume"] = {0x8C};
        combat.values["faint.duel_end_action"] = {0x33};
        combat.values["faint.rescue_test_room"] = {0x1AA};
        combat.values["faint.rescue_done_flag"] = {0x4};
        combat.values["faint.stall_flag"] = {0x1C8};
        combat.values["faint.revive_item"] = {0};
        combat.values["faint.revive_wait"] = {0x3C};
        combat.values["faint.revive_hurt_timer"] = {0x10};
        combat.values["faint.revive_friday"] = {0x1, 0x11, 0x41, 0x21, 0x31};
        combat.values["faint.rescue_room"] = {0x251};
        combat.values["faint.rescue_x"] = {0x10};
        combat.values["faint.rescue_y"] = {0xF};
        combat.values["faint.rescue_facing"] = {0x80};
        combat.values["faint.rescue_friday"] = {0x21, 0x11};
        return combat;
    }

    const combat::FaintRules& Rules()
    {
        static const combat::FaintRules rules = combat::MakeFaintRules(MakeCombat(), MakeInputPlayback());
        return rules;
    }

    void TestRules()
    {
        const combat::FaintRules& rules = Rules();
        CHECK_EQ(rules.animation, 0x44);
        CHECK_EQ(rules.end, 0x96);
        CHECK_EQ(rules.rescue_facing, 2);
        CHECK_EQ(rules.rescue_lock, std::size_t{9});
        CHECK_EQ(rules.game_over_sound, 0xFD);
        CHECK_EQ(rules.game_over_wait, 0xB4);
        CHECK_EQ(rules.friday_wait_for, friday::PERCH);
        const auto refused = [](CombatRules combat, InputPlaybackRules playback, const std::string& part)
        {
            try
            {
                combat::MakeFaintRules(combat, playback);
            }
            catch (const std::runtime_error& e)
            {
                return std::string(e.what()).find(part) != std::string::npos;
            }
            return false;
        };
        CombatRules odd = MakeCombat();
        odd.values["faint.animation"] = {0x45};
        CHECK(refused(odd, MakeInputPlayback(), "faint.animation isn't a multiple of 4"));
        CombatRules frames = MakeCombat();
        frames.values["faint.frames"] = {4, 8, 0xD, 0x10};
        CHECK(refused(frames, MakeInputPlayback(), "faint.frames isn't a multiple of 4"));
        CombatRules sized = MakeCombat();
        sized.values["faint.rescue_facing"] = {0x81};
        CHECK(refused(sized, MakeInputPlayback(), "rescue_facing has bits past the facing's"));
        CombatRules sound = MakeCombat();
        sound.values["game_over.sound"] = {0x12FD};
        CHECK(refused(sound, MakeInputPlayback(), "game_over.sound has a high byte"));
        InputPlaybackRules short_table = MakeInputPlayback();
        short_table.rescue_lock = 200;
        CHECK(refused(MakeCombat(), short_table, "uses.rescue_lock"));
        // A plain sound command is taken as it is
        CombatRules plain = MakeCombat();
        plain.values["game_over.sound"] = {0xFD};
        CHECK_EQ(combat::MakeFaintRules(plain, MakeInputPlayback()).game_over_sound, 0xFD);
    }

    // From PlayerDeath's 1 to the end, facing f: what each call did
    std::vector<combat::CollapseOutcome> Collapse(uint8_t facing, combat::CollapseRam ram = {})
    {
        ram.special_animation = 1;
        ram.facing = facing;
        std::vector<combat::CollapseOutcome> out;
        for (int n = 0; n < 0x95; ++n)
        {
            out.push_back(combat::LoadPlayerSpecialAnimation(ram, Rules()));
        }
        return out;
    }

    void TestCollapse()
    {
        // The poses at the counts 2, $0F, $14 and $19 (the call that leaves the count there), $44 / 4
        // facing NE or NW, $48 / 4 facing SE or SW; the count stepped on between
        for (uint8_t facing = 0; facing < 4; ++facing)
        {
            combat::CollapseRam ram;
            ram.special_animation = 1;
            ram.facing = facing;
            ram.revive_count = 1;
            for (int count = 2; count <= 0x96; ++count)
            {
                const combat::CollapseOutcome out = combat::LoadPlayerSpecialAnimation(ram, Rules());
                CHECK_EQ(ram.special_animation, count == 0x96 ? 0x96 : count);
                const int stage = count == 2 ? 1 : count == 0xF ? 2 : count == 0x14 ? 3 : count == 0x19 ? 4 : 0;
                if (stage)
                {
                    CHECK_MSG(out.kind == Kind::POSE && out.animation == (facing == 1 || facing == 2 ? 0x12u : 0x11u) &&
                                  out.frame == static_cast<std::size_t>(stage),
                              "facing " + std::to_string(facing) + " count " + std::to_string(count));
                }
                else if (count != 0x96)
                {
                    CHECK_MSG(out.kind == Kind::COUNT && ram.no_rotate, "count " + std::to_string(count));
                }
                else
                {
                    // OnFaint: IF_NO_ROTATE cleared, an EkeEke carried
                    CHECK(out.kind == Kind::REVIVE && !ram.no_rotate);
                }
            }
        }
        // Not running: nothing, IF_NO_ROTATE as it was
        combat::CollapseRam idle;
        CHECK(combat::LoadPlayerSpecialAnimation(idle, Rules()).kind == Kind::NONE && !idle.no_rotate);
        // The end, by the EkeEke count: 9 and 1 revive; 0 and never carried, game over
        for (const int count : {9, 1, 0, -1})
        {
            combat::CollapseRam ram;
            ram.revive_count = count;
            CHECK_MSG(Collapse(0, ram).back().kind == (count > 0 ? Kind::REVIVE : Kind::GAME_OVER), "count " + std::to_string(count));
        }
        {
            // The stall (its flag): back to $95 at each call, IF_NO_ROTATE cleared, and round again
            combat::CollapseRam ram;
            ram.stall = true;
            ram.revive_count = 3;
            CHECK(Collapse(0, ram).back().kind == Kind::STALL);
            ram.special_animation = 0x95;
            for (int n = 0; n < 5; ++n)
            {
                CHECK(combat::LoadPlayerSpecialAnimation(ram, Rules()).kind == Kind::STALL);
                CHECK(ram.special_animation == 0x95 && !ram.no_rotate);
            }
            // Its flag cleared: the revive at the next call
            ram.stall = false;
            CHECK(combat::LoadPlayerSpecialAnimation(ram, Rules()).kind == Kind::REVIVE);
        }
        {
            // The rescue: its room with its flag clear, before the stall and the EkeEke; with the
            // flag set, on to them
            combat::CollapseRam ram;
            ram.room = 0x1AA;
            ram.stall = true;
            ram.revive_count = 0;
            CHECK(Collapse(0, ram).back().kind == Kind::RESCUE);
            ram.rescue_done = true;
            CHECK(Collapse(0, ram).back().kind == Kind::STALL);
            ram.stall = false;
            CHECK(Collapse(0, ram).back().kind == Kind::GAME_OVER);
            ram.room = 0x1AB;
            ram.rescue_done = false;
            CHECK(Collapse(0, ram).back().kind == Kind::GAME_OVER);
        }
        {
            // Fahl's duel: at $19 its pose, CSA_0032 and the count to $8C; at $96 CSA_0033, before
            // OnFaint (IF_NO_ROTATE kept), whatever the rest
            combat::CollapseRam ram;
            ram.special_animation = 0x18;
            ram.duel = true;
            ram.room = 0x1AA;
            const combat::CollapseOutcome at = combat::LoadPlayerSpecialAnimation(ram, Rules());
            CHECK(at.kind == Kind::DUEL_COLLAPSE && at.action == 0x32 && at.frame == 4 && ram.special_animation == 0x8C);
            for (int n = 0x8D; n < 0x96; ++n)
            {
                CHECK(combat::LoadPlayerSpecialAnimation(ram, Rules()).kind == Kind::COUNT);
            }
            const combat::CollapseOutcome end = combat::LoadPlayerSpecialAnimation(ram, Rules());
            CHECK(end.kind == Kind::DUEL_END && end.action == 0x33 && ram.special_animation == 0x96 && ram.no_rotate);
            // On from there as the code leaves it: $97 (no CSA_0033 to clear it)
            CHECK(combat::LoadPlayerSpecialAnimation(ram, Rules()).kind == Kind::COUNT && ram.special_animation == 0x97);
        }
    }

    void TestReviveWait()
    {
        // FLY_UP then HOVER; Sleep(60): 61 VBlanks; SPELL, then one wait; then each VBlank until
        // PERCH, then FLY_DOWN
        friday::State f;
        combat::ReviveWait wait(Rules());
        CHECK(wait.Run(f, true));
        CHECK(f.current == friday::FLY_UP && f.next == friday::HOVER);
        for (int n = 2; n <= 61; ++n)
        {
            CHECK(wait.Run(f, true));
            CHECK(f.next == friday::HOVER);
        }
        CHECK(wait.Run(f, true));
        CHECK(f.next == friday::SPELL);
        CHECK_EQ(wait.VBlanks(), 62);
        // Already perched as the wait starts: one VBlank all the same (the wait comes before the test)
        f.current = friday::PERCH;
        CHECK(!wait.Run(f, true));
        CHECK(f.next == friday::FLY_DOWN);
        CHECK_EQ(wait.VBlanks(), 62);
        friday::State g;
        combat::ReviveWait later(Rules());
        for (int n = 0; n < 62; ++n)
        {
            later.Run(g, true);
        }
        for (int n = 0; n < 40; ++n)
        {
            CHECK(later.Run(g, true));
        }
        g.current = friday::PERCH;
        CHECK(!later.Run(g, true));
        CHECK_EQ(later.VBlanks(), 102);
        {
            // Perched as the spell is written (an archive whose start or then state is PERCH): the
            // wait's VBlank comes first all the same (_waitFriday: WaitUntilVBlank, then cmpi.b)
            friday::State h;
            combat::ReviveWait perched(Rules());
            for (int n = 0; n < 61; ++n)
            {
                CHECK(perched.Run(h, true));
            }
            h.current = friday::PERCH;
            CHECK(perched.Run(h, true));
            CHECK(h.next == friday::SPELL);
            CHECK(!perched.Run(h, true));
            CHECK(h.next == friday::FLY_DOWN);
            CHECK_EQ(perched.VBlanks(), 62);
        }
        {
            // No rules for Friday's animation (she never moves): Sleep's VBlanks and the spell's wait
            // all the same, then _waitFriday's poll ends the wait rather than waiting for ever
            friday::State n;
            combat::ReviveWait alone(Rules());
            for (int v = 0; v < 62; ++v)
            {
                CHECK(alone.Run(n, false));
            }
            CHECK(n.next == friday::SPELL && n.current == friday::FLY_UP);
            CHECK(!alone.Run(n, false));
            CHECK(n.next == friday::FLY_DOWN);
            CHECK_EQ(alone.VBlanks(), 62);
        }
        CHECK_EQ(combat::EndRevive(Rules()).hurt_timer, 0x10);
    }

    // The session's

    constexpr uint8_t FLOOR_NORMAL = 0x00;
    const RoomMusic MUSIC{{0x25}, 0x1D};

    PhysicsRules MakePhysics()
    {
        // The US release's (its entities/physics.yaml), as PlayerDamage.cpp's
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
        physics.spikes_damage = {0x10, 0x100, 6};
        physics.swamp_damage = {0x19, 0x100, {}};
        physics.lava_damage = {0x29, 0x500, 5};
        return physics;
    }

    // A flat room of 9x9 cells at level 0 (map cells 12-20)
    RoomGraphics MakeRoom(uint16_t index)
    {
        RoomGraphics room;
        room.info.index = room.info.original = index;
        room.info.name = "Room" + std::to_string(index);
        room.info.music = 0x25;
        room.map.heightmap_width = room.map.heightmap_height = 9;
        room.map.heightmap.assign(81, FLOOR_NORMAL);
        return room;
    }

    std::shared_ptr<GameState> MakeState()
    {
        GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100};
        auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 9; });
        state->health = 0x100;
        state->max_health = 0x1000;
        return state;
    }

    // items/item_use.yaml's ekeeke_heal, as the US release has it
    std::shared_ptr<items::ItemUseProgram> MakeItemUse()
    {
        const std::string module = "NothingHappened: 0x16\n"
                                   "Helpers:\n"
                                   "  ekeeke_heal:\n"
                                   "    File: itemuse1\n"
                                   "    After: Item000\n"
                                   "    Do:\n"
                                   "      - health: {add: {max_health: {shift: 1}, at_least: 0x0A00}}\n";
        auto program = std::make_shared<items::ItemUseProgram>();
        auto data = std::make_shared<IU::ItemUseData>();
        data->module = IU::ModuleFromYaml(module, IU::RoomNames::Numbered(1000));
        program->data = data;
        return program;
    }

    // entities/friday.yaml's values (the US release's; the paths and the code past the sway table
    // not needed here)
    const FridayRules& Friday()
    {
        static const FridayRules rules = []
        {
            FridayRules r;
            r.size = 0x0A08;
            r.tile = 0xC7F0;
            r.graphic = 0x63;
            r.vram = 0x7F0;
            r.frame_tiles = 4;
            r.fly_up_y = 0xC8;
            r.fly_up_x = 0x118;
            r.fly_up_speed = 2;
            r.sway_step = 4;
            r.sway_centre = 0x118;
            r.sway_end = 0x40;
            const int8_t table[8] = {-3, -7, -10, -12, -13, -14, -15, -16};
            for (std::size_t i = 0; i < 8; ++i)
            {
                r.sway[i] = table[i];
            }
            r.hover_speed = 1;
            r.hover_x = 0x118;
            r.shake_step = 1;
            r.perch_y = 0xA6;
            r.perch_x = 0x115;
            r.fly_down_speed = 2;
            r.spell_tiles = 8;
            r.spell_second_at = 0x0A;
            r.spell_second_frame = 4;
            r.spell_third_at = 0x1E;
            r.spell_third_frame = 8;
            r.spell_sound = 0x76;
            r.spell_end = 0x3C;
            r.flash_colour = 0x0EEE;
            r.flash_cram = {0xC0000000, 0xC01E0000};
            r.path_flap_step = 4;
            for (std::size_t i = 0; i < FridayRules::PATHS; ++i)
            {
                r.paths.push_back({0xA8, 0x1C0, {{2, 0x1C0 - 10, 0xA8 + 7}}});
            }
            return r;
        }();
        return rules;
    }

    struct Session
    {
        std::shared_ptr<GameState> state = MakeState();
        std::vector<std::string> log;
        RoomSession session;

        static RoomEntities::Data Logged(std::vector<std::string>& to)
        {
            RoomEntities::Data data;
            data.log = [&to](const std::string& line) { to.push_back(line); };
            return data;
        }
        explicit Session(Facing facing = Facing::NORTH_EAST, uint16_t room = 1, bool faint = true, int ekeeke = 1, bool friday = false)
            : session([](uint16_t index) { return MakeRoom(index); }, MakePhysics(), MakeInputPlayback(), MUSIC, Logged(log), state)
        {
            if (friday)
            {
                session.SetFridayRules(&Friday());
            }
            auto equipment = std::make_shared<EquipmentRules>();
            equipment->default_armour_defence = 0x100;
            session.SetPlayerDamage(std::make_shared<const combat::PlayerDamageRules>(
                                        combat::MakePlayerDamageRules(MakeCombat(), MakeInputPlayback())),
                                    equipment);
            if (faint)
            {
                session.SetFaintRules(std::make_shared<const combat::FaintRules>(Rules()));
            }
            session.SetItemUse(MakeItemUse());
            state->inventory.SetQuantity(0, ekeeke);
            session.Enter(MakeRoom(room), EntityPosition{16, 16, 3, 5, 0, facing});
            // The death: a contact hit of more than the health, taken at the first tick's :42
            state->transient.combat.pending_hit = {0x80, 0x400};
        }
        bool Logs(const std::string& part) const
        {
            for (const std::string& line : log)
            {
                if (line.find(part) != std::string::npos)
                {
                    return true;
                }
            }
            return false;
        }
        // Ticks until the collapse's end (the call that reaches $96): that tick's events kind
        std::optional<Kind> ToEnd(const Joypad& pad = {})
        {
            std::optional<Kind> last;
            for (int t = 0; t < 0x95; ++t)
            {
                session.OnTick(pad);
                last = session.GetEvents().collapse;
            }
            return last;
        }
    };

    void TestCollapseInSession()
    {
        for (const Facing facing : {Facing::NORTH_EAST, Facing::SOUTH_EAST, Facing::SOUTH_WEST, Facing::NORTH_WEST})
        {
            Session s(facing);
            const SpritePose standing = s.session.GetPlayer().GetPose();
            s.session.OnTick({});
            // The death at :42, then :45 the same frame: the count 2, the first pose, the flip kept
            const auto& damage = s.session.GetEvents().player_damage;
            CHECK(damage && damage->kind == combat::PlayerDamageOutcome::Kind::DEATH);
            CHECK_EQ(s.state->transient.combat.special_animation, 2);
            CHECK(s.state->transient.combat.no_rotate);
            const std::size_t animation = facing == Facing::SOUTH_EAST || facing == Facing::SOUTH_WEST ? 0x12 : 0x11;
            CHECK_EQ(s.session.GetPlayer().GetPose().animation, animation);
            CHECK_EQ(s.session.GetPlayer().GetPose().frame, std::size_t{1});
            CHECK_EQ(s.session.GetPlayer().GetPose().hflip, standing.hflip);
            for (int t = 1; t < 30; ++t)
            {
                s.session.OnTick({});
                const int count = t + 2;
                const std::size_t frame = count >= 0x19 ? 4 : count >= 0x14 ? 3 : count >= 0xF ? 2 : 1;
                CHECK_MSG(s.session.GetPlayer().GetPose().animation == animation && s.session.GetPlayer().GetPose().frame == frame,
                          "tick " + std::to_string(t));
                CHECK_EQ(s.state->transient.combat.special_animation, count);
            }
        }
        {
            // The pad: the death's playback (sequence 8, $81 frames of nothing), then _liveInput's
            // lock: up pressed, nothing read, no step taken
            Session s;
            Joypad up;
            up.up = true;
            for (int t = 0; t < 0x90; ++t)
            {
                s.session.OnTick(up);
            }
            CHECK(!s.session.GetPlayer().IsPlaybackActive());
            const EntityPosition at = s.session.GetPlayer().GetPosition();
            for (int t = 0; t < 4; ++t)
            {
                s.session.OnTick(up);
                CHECK_EQ(s.session.GetPlayer().GetControls(), 0);
            }
            CHECK(s.session.GetPlayer().GetPosition().x == at.x && s.session.GetPlayer().GetPosition().y == at.y &&
                  s.session.GetPlayer().GetPosition().sub_y == at.sub_y);
            // Start doesn't open the menu either
            Joypad start;
            start.start = true;
            s.session.OnTick({});
            s.session.OnTick(start);
            CHECK(!s.session.GetEvents().menu_requested);
        }
    }

    void TestReviveTimed()
    {
        Session s(Facing::SOUTH_EAST, 1, true, 1, true);
        const SpritePose standing = s.session.GetPlayer().GetPose();
        int t = 0;
        for (; t < 120; ++t)
        {
            s.session.OnTick({});
        }
        // ... a hit queued during the collapse
        s.state->transient.combat.pending_hit = {0x80, 0x200};
        for (; t < 148; ++t)
        {
            s.session.OnTick({});
            CHECK(!s.session.IsBusy());
        }
        const bool no_draw = s.state->transient.combat.no_draw;
        s.session.OnTick({}); // tick 148: the count reaches $96
        CHECK(s.session.GetEvents().collapse == Kind::REVIVE);
        CHECK_EQ(s.state->inventory.Quantity(0), 0);
        CHECK(!s.state->transient.combat.no_rotate);
        CHECK(s.session.IsBusy());
        // Sleep(60): 61 VBlanks counting tick 148's, then SPELL and its wait
        for (int n = 2; n <= 61; ++n)
        {
            s.session.OnTick({});
            CHECK_MSG(s.state->transient.friday.next == friday::HOVER, "VBlank " + std::to_string(n));
        }
        s.session.OnTick({});
        CHECK(s.state->transient.friday.next == friday::SPELL);
        for (int n = 0; n < 10; ++n)
        {
            s.session.OnTick({});
            CHECK(s.session.IsBusy());
        }
        s.state->transient.friday.current = friday::PERCH;
        s.session.OnTick({});
        CHECK(!s.session.IsBusy());
        CHECK(s.state->transient.friday.next == friday::FLY_DOWN);
        // The heal: max $1000 >> 1 = $800, at least $A00
        CHECK_EQ(s.state->health, 0xA00);
        CHECK(s.session.GetEvents().revived == std::optional<uint16_t>{0xA00});
        CHECK_EQ(s.state->transient.combat.special_animation, 0);
        CHECK_EQ(s.state->transient.combat.hurt_timer, 0x10);
        // The idle pose by the facing (SE: animation 1, mirrored), as before the death
        CHECK_EQ(s.session.GetPlayer().GetPose().animation, std::size_t{1});
        CHECK_EQ(s.session.GetPlayer().GetPose().frame, std::size_t{0});
        CHECK_EQ(s.session.GetPlayer().GetPose().hflip, standing.hflip);
        // The hit kept since the collapse: dropped by the timer at the next :42 (_UpdateHurtTimer)
        CHECK_EQ(s.state->transient.combat.pending_hit.code, 0x80);
        s.session.OnTick({});
        CHECK_EQ(s.state->transient.combat.pending_hit.code, 0);
        CHECK_EQ(s.state->health, 0xA00);
        CHECK_EQ(s.state->transient.combat.hurt_timer, 0x11);
        // The flicker, $11 to $40: 48 toggles, so the player ends as they were at the death
        int toggles = 1; // (the $11's, just run)
        bool shown = s.state->transient.combat.no_draw;
        while (s.state->transient.combat.hurt_timer != 0)
        {
            s.session.OnTick({});
            toggles += s.state->transient.combat.no_draw != shown;
            shown = s.state->transient.combat.no_draw;
        }
        CHECK_EQ(toggles, 48);
        CHECK_EQ(s.state->transient.combat.no_draw, no_draw);
        // The pad is read again
        Joypad up;
        up.up = true;
        s.session.OnTick(up);
        CHECK(s.session.GetPlayer().GetControls() != 0);
    }

    void TestReviveWithoutFriday()
    {
        // No rules for Friday's animation (an archive without a good entities/friday.yaml: main
        // doesn't set them): she never moves, so _waitFriday's poll ends the wait, said; the revive
        // isn't stuck for ever (the session busy, nothing able to end it)
        Session s;
        for (int t = 0; t < 0x95; ++t)
        {
            s.session.OnTick({});
        }
        CHECK(s.session.GetEvents().collapse == Kind::REVIVE);
        CHECK(s.Logs("the revive without Friday's animation"));
        CHECK_EQ(s.state->inventory.Quantity(0), 0);
        // Sleep(60)'s 61 VBlanks (the end's tick the first), the spell's wait, then the poll
        for (int n = 0; n < 61; ++n)
        {
            s.session.OnTick({});
            CHECK_MSG(s.session.IsBusy(), "VBlank " + std::to_string(n + 2));
        }
        CHECK(s.state->transient.friday.next == friday::SPELL);
        CHECK(s.state->transient.friday.current == friday::FLY_UP);
        s.session.OnTick({});
        CHECK(!s.session.IsBusy());
        CHECK(s.state->transient.friday.next == friday::FLY_DOWN);
        CHECK_EQ(s.state->health, 0xA00);
        CHECK_EQ(s.state->transient.combat.special_animation, 0);
        CHECK_EQ(s.state->transient.combat.hurt_timer, 0x10);
    }

    void TestGameOver()
    {
        for (const int ekeeke : {0, -1})
        {
            Session s(Facing::NORTH_EAST, 1, true, ekeeke);
            for (int t = 0; t < 148; ++t)
            {
                s.session.OnTick({});
            }
            s.session.OnTick({});
            const RoomSession::Events& events = s.session.GetEvents();
            CHECK(events.collapse == Kind::GAME_OVER);
            CHECK(events.action_sounds == std::vector<uint8_t>{0xFD});
            CHECK_EQ(s.session.GetDarkness(), 1);
            // FadeToBlack: a step darker every 2 frames, then black for Sleep(180)'s 181
            for (int n = 1; n < 14; ++n)
            {
                s.session.OnTick({});
                CHECK_MSG(s.session.GetDarkness() == n / 2 + 1, "fade frame " + std::to_string(n));
            }
            for (int n = 0; n < 181; ++n)
            {
                CHECK(!s.session.IsGameOver());
                s.session.OnTick({});
                CHECK_EQ(s.session.GetDarkness(), 7);
            }
            CHECK(s.session.IsGameOver() && s.session.GetEvents().game_over);
            CHECK(s.session.IsBusy() && !s.session.CanOpenMenu());
            // Nothing after (the frames only count); the count stays where the end left it
            const uint16_t frames = s.session.GetFrameCounter();
            s.session.OnTick({});
            CHECK(!s.session.GetEvents().game_over && s.session.GetFrameCounter() == frames + 1);
            CHECK_EQ(s.state->transient.combat.special_animation, 0x96);
            // An EkeEke never carried is still never carried (GetItemQtyAndMaxQty only reads)
            CHECK_EQ(s.state->inventory.Quantity(0), ekeeke);
        }
    }

    void TestStall()
    {
        Session s;
        s.state->flags.Set(0x1C8);
        CHECK(s.ToEnd() == Kind::STALL);
        for (int t = 0; t < 30; ++t)
        {
            s.session.OnTick({});
            CHECK(s.session.GetEvents().collapse == Kind::STALL);
            CHECK(s.state->transient.combat.special_animation == 0x95 && !s.state->transient.combat.no_rotate);
            CHECK(!s.session.IsBusy());
            // Shown as the collapse left it: :73's bclr lets the next :43 run (UpdatePlayerSprite: the
            // standing pose in RAM), but :45's andi.b clears AC_FRAME_DIRTY before LoadSprites, so the
            // last pose's frame stays drawn
            CHECK(s.session.GetPlayer().GetPose().animation == 0x11 && s.session.GetPlayer().GetPose().frame == 4);
        }
        s.state->flags.Clear(0x1C8);
        s.session.OnTick({});
        CHECK(s.session.GetEvents().collapse == Kind::REVIVE);
    }

    void TestRescue()
    {
        Session s(Facing::NORTH_EAST, 0x1AA);
        s.state->transient.combat.hurt_timer = 0;
        CHECK(s.ToEnd() == Kind::RESCUE);
        // The hit held since and the timer: left alone
        s.state->transient.combat.pending_hit = {0x80, 0x123};
        const EntityPosition before = s.session.GetPlayer().GetPosition();
        CHECK(s.session.IsBusy());
        CHECK_EQ(s.session.GetDarkness(), 1);
        int ticks = 1;
        while (s.session.IsBusy() && ticks < 200)
        {
            s.session.OnTick({});
            ++ticks;
        }
        // FadeOutToDarkness, the load, FadeInFromDarkness
        CHECK_EQ(ticks, RoomSession::FADE_FRAMES + RoomSession::LOAD_FRAMES + RoomSession::FADE_FRAMES);
        CHECK_EQ(s.session.GetRoomIndex(), 0x251);
        CHECK_EQ(s.state->original_room, 0x251);
        const EntityPosition& at = s.session.GetPlayer().GetPosition();
        CHECK(at.x == 0x10 && at.y == 0xF && at.sub_x == before.sub_x && at.sub_y == before.sub_y);
        CHECK(at.facing == Facing::SOUTH_WEST);
        CHECK(s.state->transient.combat.no_draw);
        CHECK_EQ(s.state->transient.combat.special_animation, 0);
        CHECK(!s.state->transient.combat.no_rotate);
        CHECK(s.state->transient.friday.current == friday::PERCH && s.state->transient.friday.next == friday::HOVER);
        CHECK(s.session.GetPlayer().IsPlaybackActive());
        CHECK(s.session.GetPlayer().GetPlayback().GetOwner().kind == ControllerPlayback::Owner::Kind::DEATH);
        CHECK_EQ(s.state->transient.combat.pending_hit.code, 0x80);
        CHECK(s.Logs("CSA_001D"));
        // Then the rest of the frame (:46 on), the tick after the fade in's last
        s.session.OnTick({});
        CHECK(!s.session.IsBusy());
    }

    void TestDuel()
    {
        Session s;
        s.state->flags.Set(0x2F);
        for (int t = 0; t < 0x18; ++t)
        {
            s.session.OnTick({});
        }
        CHECK(s.session.GetEvents().collapse == Kind::DUEL_COLLAPSE);
        CHECK_EQ(s.state->transient.combat.special_animation, 0x8C);
        CHECK(s.Logs("CSA_0032"));
        for (int t = 0; t < 10; ++t)
        {
            s.session.OnTick({});
        }
        CHECK(s.session.GetEvents().collapse == Kind::DUEL_END);
        CHECK(s.state->transient.combat.no_rotate);
        CHECK_EQ(s.state->inventory.Quantity(0), 1);
    }

    void TestDebugFaint()
    {
        Session s;
        s.state->transient.combat.pending_hit = {0x80, 0x10};
        s.state->health = 0x800;
        s.state->status = 0x05;
        const auto sound = s.session.Faint();
        CHECK(sound == std::optional<uint8_t>{0x65});
        CHECK_EQ(s.state->transient.combat.special_animation, 1);
        CHECK_EQ(s.state->transient.combat.pending_hit.code, 0);
        CHECK_EQ(s.state->status, 0);
        CHECK(s.session.GetPlayer().GetPlayback().GetOwner().kind == ControllerPlayback::Owner::Kind::DEATH);
        s.session.OnTick({});
        CHECK_EQ(s.state->transient.combat.special_animation, 2);
        CHECK_EQ(s.state->health, 0x800);
        // Refused while the game is stopped
        for (int t = 1; t < 0x95; ++t)
        {
            s.session.OnTick({});
        }
        CHECK(s.session.IsBusy());
        CHECK(!s.session.Faint());
        CHECK(s.Logs("No faint"));
    }

    void TestNoFaintRules()
    {
        // Without the rules the count stays at PlayerDeath's 1 (logged), the pad locked all the same
        Session s(Facing::NORTH_EAST, 1, false);
        for (int t = 0; t < 200; ++t)
        {
            s.session.OnTick({});
        }
        CHECK_EQ(s.state->transient.combat.special_animation, 1);
        CHECK(!s.session.IsBusy());
        CHECK(s.Logs("no faint rules"));
        Joypad up;
        up.up = true;
        s.session.OnTick(up);
        CHECK_EQ(s.session.GetPlayer().GetControls(), 0);
    }
}

int main()
{
    TestRules();
    TestCollapse();
    TestReviveWait();
    TestCollapseInSession();
    TestReviveTimed();
    TestReviveWithoutFriday();
    TestGameOver();
    TestStall();
    TestRescue();
    TestDuel();
    TestDebugFaint();
    TestNoFaintRules();
    std::printf("faint_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
