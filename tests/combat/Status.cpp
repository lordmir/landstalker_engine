// status_test: the player's status effects (src/combat/Status.h, CB5). First the rules' strict read
// (MakeStatusRules) and the routines on their own RAM, by results worked by hand from the asm with
// the US release's values (entities/combat.yaml's status): AddStatusEffect for each bit and ring
// (playerstats.asm:9-44), UpdatePlayerStatusEffects' poison steps, hits, flash, wear-off and death,
// the paralysis timer and the Healing Boots (combat.asm:953-1016), LoadStatusGfx's count and choice
// (statusanim.asm:11-47), the confusion's directions and _liveInput's mask (gameloop.asm:69-111).
// Then in a RoomSession on a hand-made room: the room load's two icon steps and the icon shown, the
// menu close's steps (the count kept, none in the menu or in the black after it), the
// poison's flash and its restore the next tick, a poison death, the paralysis' hold on the pad, the
// confusion's walk, the debug cycle, Lua's inflict (InflictStatus), an item's inflict through the
// session's item world and through the menu's (items::MenuWorld: the state changed, its sound the
// caller's to play, none in the session's events), "no player damage", and a session without the
// status rules. Needs no ROM or archive.
#include "Check.h"
#include "PlaybackFixture.h"

#include "EquipmentRules.h"
#include "Player.h"
#include "RoomSession.h"
#include "combat/CombatRules.h"
#include "combat/PlayerDamage.h"
#include "combat/Status.h"
#include "items/MenuWorld.h"
#include "script/ScriptLibrary.h"
#include "state/GameState.h"

#include <array>
#include <cstdio>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    using combat::StatusIcon;

    // The US release's entities/combat.yaml (its player_damage, death and status sections)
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
        combat.values["status.sound"] = {0x7A};
        combat.values["status.skip_anim_ctrl"] = {1};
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
        return combat;
    }

    const combat::StatusRules& Rules()
    {
        static const combat::StatusRules rules = combat::MakeStatusRules(MakeCombat());
        return rules;
    }

    constexpr uint8_t POISON = 0x01, CONFUSION = 0x02, PARALYSIS = 0x04, CURSE = 0x08, NOHEAL = 0x10;
    constexpr uint8_t MARS_STONE = 0x0D, MOON_STONE = 0x0E, HEALING_BOOTS = 7;

    void TestRules()
    {
        const combat::StatusRules& rules = Rules();
        CHECK_EQ(rules.sound, 0x7A);
        CHECK_EQ(rules.skip_anim_ctrl, 1);
        CHECK_EQ(rules.poison_hits, 8);
        CHECK_EQ(rules.paralysis_time, 1200);
        CHECK_EQ(rules.icon_left, 0x10);
        CHECK_EQ(rules.icon_up, 0x40);
        CHECK_EQ(rules.icon_frame_mask, 0x18);
        CHECK_EQ(rules.curse_icon_frame_mask, 8);
        CHECK((rules.confusion == std::array<uint8_t, 16>{0, 2, 1, 0, 8, 10, 9, 0, 4, 6, 5, 0, 0, 0, 0, 0}));
        CHECK_EQ(combat::StatusIconFrames(StatusIcon::POISON, rules), std::size_t{4});
        CHECK_EQ(combat::StatusIconFrames(StatusIcon::CURSE, rules), std::size_t{2});
        const auto refused = [](CombatRules combat, const std::string& part)
        {
            try
            {
                combat::MakeStatusRules(combat);
            }
            catch (const std::runtime_error& e)
            {
                return std::string(e.what()).find(part) != std::string::npos;
            }
            return false;
        };
        CombatRules sound = MakeCombat();
        sound.values["status.sound"] = {0x17A};
        CHECK(refused(sound, "status.sound is past a byte"));
        CombatRules frames = MakeCombat();
        frames.values["status.icon_frame_mask"] = {0x1C};
        CHECK(refused(frames, "status.icon_frame_mask has bits below 3"));
        CombatRules curse = MakeCombat();
        curse.values["status.curse_icon_frame_mask"] = {0x0C};
        CHECK(refused(curse, "status.curse_icon_frame_mask has bits below 3"));
        // A wider mask: more frames
        CombatRules wide = MakeCombat();
        wide.values["status.icon_frame_mask"] = {0x38};
        CHECK_EQ(combat::StatusIconFrames(StatusIcon::PARALYSIS, combat::MakeStatusRules(wide)), std::size_t{8});
    }

    void TestAddStatusEffect()
    {
        for (int bit = 0; bit < 10; ++bit)
        {
            for (const uint8_t ring : {uint8_t{0}, MARS_STONE, MOON_STONE, uint8_t{0x0F}})
            {
                combat::StatusRam ram;
                ram.ring = ring;
                ram.status = NOHEAL;
                ram.poison_steps = 0x33;
                ram.poison_hits_left = 0x44;
                ram.paralysis_timer = 0x55;
                ram.paralysis_checks = 4;
                std::vector<uint8_t> sounds;
                const bool applied = combat::AddStatusEffect(static_cast<uint8_t>(bit), ram, Rules(), sounds);
                // tst.b d0 / cmpi.b #2: d0 0 or 2 the Mars Stone's (bit 8 is neither: the Moon Stone's)
                const bool mars = bit == 0 || bit == 2;
                const bool expect = ring != (mars ? MARS_STONE : MOON_STONE);
                const std::string where = "bit " + std::to_string(bit) + " ring " + std::to_string(ring);
                CHECK_MSG(applied == expect, where + ": applied");
                CHECK_MSG(sounds == (expect ? std::vector<uint8_t>{0x7A} : std::vector<uint8_t>{}), where + ": the sound");
                // bset d0 on memory: modulo 8
                CHECK_MSG(ram.status == (expect ? static_cast<uint8_t>(NOHEAL | 1u << (bit & 7)) : NOHEAL), where + ": the status");
                // cmpi.b #1; bcs: only d0 0 starts poison's counts, only 2 paralysis'
                CHECK_MSG(ram.poison_steps == (expect && bit == 0 ? 0 : 0x33), where + ": the step count");
                CHECK_MSG(ram.poison_hits_left == (expect && bit == 0 ? 8 : 0x44), where + ": the hits");
                CHECK_MSG(ram.paralysis_timer == (expect && bit == 2 ? 1200 : 0x55), where + ": the timer");
                CHECK_MSG(ram.paralysis_checks == (expect && bit == 2 ? 0 : 4), where + ": the checks");
            }
        }
        combat::StatusRam ram;
        ram.status = 0xFF;
        combat::ClearPlayerStatus(2, ram);
        CHECK_EQ(ram.status, 0xFB);
        combat::ClearPlayerStatus(8, ram);
        CHECK_EQ(ram.status, 0xFA);
    }

    // A player walking (Player_Action's low nibble set, speed 2), healthy, wearing nothing
    combat::StatusRam Walking(uint8_t status)
    {
        combat::StatusRam ram;
        ram.status = status;
        ram.action = 0x0001;
        ram.speed = 2;
        ram.health = 0x800;
        ram.max_health = 0x1000;
        ram.poison_hits_left = 8;
        return ram;
    }

    void TestPoison()
    {
        // The count before the step decides: $7F steps on, $80 is a hit
        combat::StatusRam ram = Walking(POISON);
        ram.poison_steps = 0x7F;
        combat::StatusOutcome out = combat::UpdatePlayerStatusEffects(ram, Rules());
        CHECK(out.ran && !out.poison_hit && !out.flash);
        CHECK_EQ(ram.poison_steps, 0x80);
        out = combat::UpdatePlayerStatusEffects(ram, Rules());
        CHECK(out.poison_hit && out.flash && !out.died && !out.poison_worn_off);
        CHECK_EQ(ram.poison_steps, 0x81);
        CHECK_EQ(ram.health, 0x700);
        CHECK_EQ(ram.poison_hits_left, 7);
        CHECK_EQ(ram.status, POISON);
        // Step 0 is a hit too ($7F's mask); the last hit clears the bit
        ram.poison_steps = 0;
        ram.poison_hits_left = 1;
        out = combat::UpdatePlayerStatusEffects(ram, Rules());
        CHECK(out.poison_hit && out.flash && out.poison_worn_off);
        CHECK_EQ(ram.status, 0);
        CHECK_EQ(ram.poison_hits_left, 0);
        // A count of 0 as the hit lands wraps (subq.b: $FF, not 0): poison stays
        ram = Walking(POISON);
        ram.poison_steps = 0x80;
        ram.poison_hits_left = 0;
        out = combat::UpdatePlayerStatusEffects(ram, Rules());
        CHECK(out.poison_hit && !out.poison_worn_off);
        CHECK_EQ(ram.poison_hits_left, 0xFF);
        CHECK_EQ(ram.status, POISON);
        // No step: standing (the low nibble 0, whatever the high one), pushing (speed's low byte 1),
        // NOHEAL; a speed of $0100 is a step (the low byte's test)
        for (const auto& [action, speed, status, step] :
             std::vector<std::tuple<uint16_t, uint16_t, uint8_t, bool>>{{0x0000, 2, POISON, false},
                                                                         {0x10F0, 2, POISON, false},
                                                                         {0x0008, 1, POISON, false},
                                                                         {0x0008, 0x0101, POISON, false},
                                                                         {0x0008, 0x0100, POISON, true},
                                                                         {0x0004, 2, POISON | NOHEAL, false},
                                                                         {0x0002, 8, POISON | CURSE, true}})
        {
            combat::StatusRam r = Walking(status);
            r.action = action;
            r.speed = speed;
            r.poison_steps = 0x80;
            const combat::StatusOutcome o = combat::UpdatePlayerStatusEffects(r, Rules());
            CHECK_MSG(o.poison_hit == step && r.poison_steps == (step ? 0x81 : 0x80),
                      "action " + std::to_string(action) + " speed " + std::to_string(speed) + " status " + std::to_string(status));
        }
        // Transformed (Player_AnimCtrl 1): nothing runs
        ram = Walking(POISON | PARALYSIS);
        ram.poison_steps = 0x80;
        ram.paralysis_timer = 1;
        ram.transformed = true;
        out = combat::UpdatePlayerStatusEffects(ram, Rules());
        CHECK(!out.ran && !out.poison_hit && !out.paralysis_worn_off);
        CHECK_EQ(ram.poison_steps, 0x80);
        CHECK_EQ(ram.paralysis_timer, 1);
    }

    void TestPoisonDeath()
    {
        // Less than a heart: RemoveHealth leaves 0 (bcc: clr.w), beq.w PlayerDeath: no flash, the
        // hits not counted, and nothing after (the paralysis timer, the boots)
        combat::StatusRam ram = Walking(POISON | PARALYSIS);
        ram.health = 0x80;
        ram.poison_steps = 0x80;
        ram.paralysis_timer = 1;
        ram.boots = HEALING_BOOTS;
        ram.boots_steps = 0xFF;
        combat::StatusOutcome out = combat::UpdatePlayerStatusEffects(ram, Rules());
        CHECK(out.poison_hit && out.died && !out.flash && !out.paralysis_worn_off && !out.boots_heal);
        CHECK_EQ(ram.health, 0);
        CHECK_EQ(ram.poison_hits_left, 8);
        CHECK_EQ(ram.paralysis_timer, 1);
        CHECK_EQ(ram.boots_steps, 0xFF);
        // Exactly a heart: 0 too
        ram = Walking(POISON);
        ram.health = 0x100;
        ram.poison_steps = 0x80;
        CHECK(combat::UpdatePlayerStatusEffects(ram, Rules()).died);
        // "No player damage": no health taken, so no death, the flash and the count as the game's
        ram = Walking(POISON);
        ram.health = 0x80;
        ram.poison_steps = 0x80;
        out = combat::UpdatePlayerStatusEffects(ram, Rules(), false);
        CHECK(out.poison_hit && out.flash && !out.died);
        CHECK_EQ(ram.health, 0x80);
        CHECK_EQ(ram.poison_hits_left, 7);
    }

    void TestParalysisAndBoots()
    {
        // Every tick, walking or not; at 0 the bit cleared; from 0 it wraps (subq.w: $FFFF)
        combat::StatusRam ram = Walking(PARALYSIS);
        ram.action = 0;
        ram.paralysis_timer = 2;
        CHECK(!combat::UpdatePlayerStatusEffects(ram, Rules()).paralysis_worn_off);
        CHECK_EQ(ram.paralysis_timer, 1);
        CHECK(combat::UpdatePlayerStatusEffects(ram, Rules()).paralysis_worn_off);
        CHECK_EQ(ram.status, 0);
        ram.status = PARALYSIS;
        ram.paralysis_timer = 0;
        combat::UpdatePlayerStatusEffects(ram, Rules());
        CHECK_EQ(ram.paralysis_timer, 0xFFFF);
        CHECK_EQ(ram.status, PARALYSIS);
        // Poison worn off, then the paralysis' count the same tick (bra.s _chkParalysis)
        ram = Walking(POISON | PARALYSIS);
        ram.poison_steps = 0x80;
        ram.poison_hits_left = 1;
        ram.paralysis_timer = 1;
        combat::StatusOutcome out = combat::UpdatePlayerStatusEffects(ram, Rules());
        CHECK(out.poison_worn_off && out.paralysis_worn_off);
        CHECK_EQ(ram.status, 0);
        // The Healing Boots: a step each walking tick, AddHealth as the count wraps to 0
        ram = Walking(0);
        ram.boots = HEALING_BOOTS;
        ram.boots_steps = 0xFE;
        CHECK(!combat::UpdatePlayerStatusEffects(ram, Rules()).boots_heal);
        CHECK_EQ(ram.boots_steps, 0xFF);
        CHECK(combat::UpdatePlayerStatusEffects(ram, Rules()).boots_heal);
        CHECK_EQ(ram.boots_steps, 0);
        CHECK_EQ(ram.health, 0x900);
        // Capped at the maximum (cmp.w; bls), and on a carry (bcs)
        ram.boots_steps = 0xFF;
        ram.health = 0xF80;
        combat::UpdatePlayerStatusEffects(ram, Rules());
        CHECK_EQ(ram.health, 0x1000);
        ram.boots_steps = 0xFF;
        ram.health = 0xFF80;
        ram.max_health = 0xFFF0;
        combat::UpdatePlayerStatusEffects(ram, Rules());
        CHECK_EQ(ram.health, 0xFFF0);
        // Not worn, NOHEAL, standing, pushing: no step (poisoned, the boots still count)
        for (const auto& [boots, status, action, speed, step] :
             std::vector<std::tuple<uint8_t, uint8_t, uint16_t, uint16_t, bool>>{{0, 0, 1, 2, false},
                                                                                  {HEALING_BOOTS, NOHEAL, 1, 2, false},
                                                                                  {HEALING_BOOTS, 0, 0, 2, false},
                                                                                  {HEALING_BOOTS, 0, 1, 1, false},
                                                                                  {HEALING_BOOTS, POISON, 1, 2, true}})
        {
            combat::StatusRam r = Walking(status);
            r.boots = boots;
            r.action = action;
            r.speed = speed;
            r.boots_steps = 0x10;
            r.poison_steps = 1;
            combat::UpdatePlayerStatusEffects(r, Rules());
            CHECK_MSG(r.boots_steps == (step ? 0x11 : 0x10), "boots " + std::to_string(boots) + " status " + std::to_string(status) +
                                                                   " action " + std::to_string(action) + " speed " + std::to_string(speed));
        }
    }

    void TestIcon()
    {
        // A frame on each count whose low 3 bits were 0, ((count + 1) & mask) >> 3
        uint8_t counter = 0;
        std::vector<std::size_t> loaded;
        for (int call = 0; call < 40; ++call)
        {
            const auto frame = combat::StepStatusIcon(counter, POISON, Rules());
            CHECK_MSG(frame.has_value() == (call % 8 == 0), "call " + std::to_string(call));
            if (frame)
            {
                CHECK(frame->icon == StatusIcon::POISON);
                loaded.push_back(frame->index);
            }
        }
        CHECK((loaded == std::vector<std::size_t>{0, 1, 2, 3, 0}));
        CHECK_EQ(counter, 40);
        // The choice: curse first, then paralysis, confusion, poison; the curse's two frames
        const auto at = [](uint8_t count, uint8_t status)
        {
            uint8_t c = count;
            return combat::StepStatusIcon(c, status, Rules());
        };
        CHECK(at(0x08, CURSE | PARALYSIS | POISON)->icon == StatusIcon::CURSE);
        CHECK_EQ(at(0x08, CURSE)->index, std::size_t{1});
        CHECK_EQ(at(0x18, CURSE)->index, std::size_t{1});
        CHECK_EQ(at(0x10, CURSE)->index, std::size_t{0});
        CHECK(at(0x10, PARALYSIS | CONFUSION | POISON)->icon == StatusIcon::PARALYSIS);
        CHECK(at(0x10, CONFUSION | POISON)->icon == StatusIcon::CONFUSION);
        CHECK_EQ(at(0x10, CONFUSION)->index, std::size_t{2});
        CHECK(at(0x10, POISON | NOHEAL)->icon == StatusIcon::POISON);
        CHECK(!at(0x11, POISON));
        // $F8, the last load before the byte wraps: frame 3; $FF wraps to 0 (no load), 0 loads frame 0
        CHECK_EQ(at(0xF8, POISON)->index, std::size_t{3});
        {
            uint8_t c = 0xFF;
            CHECK(!combat::StepStatusIcon(c, POISON, Rules()));
            CHECK_EQ(c, 0);
            CHECK_EQ(combat::StepStatusIcon(c, POISON, Rules())->index, std::size_t{0});
        }
        // The pick reads the count after the addq (_pickFrame's g_StatusAnimCounter), which the game's
        // period (andi.b #7: the count before even) hides; a period of every count shows it: 7 picks
        // 8's frame
        {
            combat::StatusRules every = Rules();
            every.icon_period_mask = 0;
            uint8_t c = 7;
            CHECK_EQ(combat::StepStatusIcon(c, POISON, every)->index, std::size_t{1});
        }
        // The sheet: the lists one after another
        CHECK_EQ(combat::StatusIconSheetIndex({StatusIcon::POISON, 0}, Rules()), std::size_t{0});
        CHECK_EQ(combat::StatusIconSheetIndex({StatusIcon::CONFUSION, 0}, Rules()), std::size_t{4});
        CHECK_EQ(combat::StatusIconSheetIndex({StatusIcon::PARALYSIS, 3}, Rules()), std::size_t{11});
        CHECK_EQ(combat::StatusIconSheetIndex({StatusIcon::CURSE, 1}, Rules()), std::size_t{13});
    }

    void TestPad()
    {
        // Confused: the table; else (or not the confusion bit) the directions as they are
        for (uint8_t d = 0; d < 16; ++d)
        {
            CHECK_EQ(combat::ConfuseDirections(d, 0, Rules()), d);
            CHECK_EQ(combat::ConfuseDirections(d, POISON | PARALYSIS | CURSE | NOHEAL, Rules()), d);
            CHECK_EQ(combat::ConfuseDirections(d, CONFUSION, Rules()), Rules().confusion[d]);
            CHECK_EQ(combat::ConfuseDirections(static_cast<uint8_t>(d | 0xF0), CONFUSION, Rules()), Rules().confusion[d]);
        }
        CHECK_EQ(combat::ConfuseDirections(0x06, CONFUSION, Rules()), 0x09);
        // _liveInput: nothing while g_PlayerAnimation runs, START alone while paralysed
        CHECK_EQ(combat::LiveInput(0xFF, false, false), 0xFF);
        CHECK_EQ(combat::LiveInput(0xFF, false, true), 0x80);
        CHECK_EQ(combat::LiveInput(0x7F, false, true), 0x00);
        CHECK_EQ(combat::LiveInput(0xFF, true, false), 0x00);
        CHECK_EQ(combat::LiveInput(0xFF, true, true), 0x00);
    }

    // The session's

    constexpr uint8_t FLOOR_NORMAL = 0x00;
    const RoomMusic MUSIC{{0x25}, 0x1D};

    PhysicsRules MakePhysics()
    {
        // The US release's (its entities/physics.yaml), as Faint.cpp's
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

    std::shared_ptr<GameState> MakeState(uint8_t status)
    {
        GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100};
        auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 9; });
        state->health = 0x800;
        state->max_health = 0x1000;
        state->status = status;
        return state;
    }

    struct Session
    {
        std::shared_ptr<GameState> state;
        std::vector<std::string> log;
        RoomSession session;

        static RoomEntities::Data Logged(std::vector<std::string>& to, std::shared_ptr<const script::ScriptLibrary> lua)
        {
            RoomEntities::Data data;
            data.log = [&to](const std::string& line) { to.push_back(line); };
            data.scripts = std::move(lua);
            return data;
        }
        explicit Session(uint8_t status = 0, bool rules = true, std::shared_ptr<const script::ScriptLibrary> lua = nullptr)
            : state(MakeState(status)),
              session([](uint16_t index) { return MakeRoom(index); }, MakePhysics(), MakeInputPlayback(), MUSIC, Logged(log, std::move(lua)),
                      state)
        {
            auto equipment = std::make_shared<EquipmentRules>();
            equipment->default_armour_defence = 0x100;
            session.SetPlayerDamage(std::make_shared<const combat::PlayerDamageRules>(
                                        combat::MakePlayerDamageRules(MakeCombat(), MakeInputPlayback())),
                                    equipment);
            if (rules)
            {
                session.SetStatusRules(std::make_shared<const combat::StatusRules>(Rules()));
            }
            session.Enter(MakeRoom(1), EntityPosition{16, 16, 8, 8, 0, Facing::NORTH_EAST});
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
        std::optional<std::size_t> Icon() const
        {
            for (const RoomSession::ShownSprite& sprite : session.GetSprites())
            {
                if (!sprite.entity)
                {
                    return sprite.status_icon;
                }
            }
            return std::nullopt;
        }
    };

    Joypad Pad(bool up, bool down = false, bool start = false)
    {
        Joypad pad;
        pad.up = up;
        pad.down = down;
        pad.start = start;
        return pad;
    }

    void TestSessionIcon()
    {
        // LoadRoom_0: InitPlayerForRoom's clears, then two steps (InitRoomSpriteGfx's
        // BuildVdpSpriteEntry, LoadSprites with the player listed): the first frame loaded
        Session s(PARALYSIS);
        CHECK_EQ(s.state->transient.combat.status_icon_counter, 2);
        CHECK_EQ(s.state->transient.combat.effect_tiles.a280, 9);
        CHECK(s.Icon() == std::optional<std::size_t>{8});
        // A step each tick's :46
        for (int t = 0; t < 6; ++t)
        {
            s.session.OnTick({});
        }
        CHECK_EQ(s.state->transient.combat.status_icon_counter, 8);
        CHECK(s.Icon() == std::optional<std::size_t>{8});
        s.session.OnTick({});
        CHECK_EQ(s.state->transient.combat.status_icon_counter, 9);
        CHECK(s.Icon() == std::optional<std::size_t>{9});
        // A room load again: InitPlayerForRoom's clr.b of both counts (the icon's and the poison's
        // steps), then the two steps: the first frame again
        s.state->transient.combat.poison_steps = 0x55;
        s.session.Enter(MakeRoom(1), EntityPosition{16, 16, 8, 8, 0, Facing::NORTH_EAST});
        CHECK_EQ(s.state->transient.combat.status_icon_counter, 2);
        CHECK_EQ(s.state->transient.combat.poison_steps, 0);
        CHECK(s.Icon() == std::optional<std::size_t>{8});
        // Hidden (IF_NO_DRAW, the hurt flicker): no entry drawn, so no icon, even with the hidden
        // sprites shown (the engine's debug view); drawn again, it is back
        s.session.SetShowHiddenEntities(true);
        s.state->transient.combat.no_draw = true;
        s.session.OnTick({});
        CHECK(s.Icon() == std::nullopt);
        s.state->transient.combat.no_draw = false;
        s.session.OnTick({});
        CHECK(s.Icon().has_value());
        // None without an ailment the icon shows (NOHEAL isn't one), the count kept
        Session plain(NOHEAL);
        CHECK_EQ(plain.state->transient.combat.status_icon_counter, 0);
        CHECK(!plain.Icon());
        plain.session.OnTick({});
        CHECK_EQ(plain.state->transient.combat.status_icon_counter, 0);
    }

    // The inventory menu's close loads the room again (_cmReload's LoadRoom, mapload.asm:281-294):
    // no InitPlayerForRoom, so the icon's count is kept, then InitRoomSpriteGfx's step and, with the
    // player listed, LoadSprites'. Nothing steps it in the menu, in the black or in the fade in
    void TestMenuCloseIcon()
    {
        // hidden: IF_NO_DRAW (the hurt flicker) as the menu closes, so LoadSprites doesn't list the player
        for (const bool hidden : {false, true})
        {
            Session s(CURSE);
            const uint8_t& count = s.state->transient.combat.status_icon_counter;
            const uint8_t& tiles = s.state->transient.combat.effect_tiles.a280;
            for (int t = 0; t < 5; ++t)
            {
                s.session.OnTick({});
            }
            CHECK_EQ(count, 7);
            CHECK_EQ(tiles, 13);
            // (The frame that opens the menu hasn't come to its LoadSprites)
            s.session.OnTick(Pad(false, false, true));
            for (int t = 0; t < 60 && !s.session.InMenu(); ++t)
            {
                s.session.OnTick({});
            }
            CHECK(s.session.InMenu());
            for (int t = 0; t < 5; ++t)
            {
                s.session.OnTick({});
            }
            CHECK_EQ(count, 7);
            s.state->transient.combat.no_draw = hidden;
            s.session.CloseMenu();
            s.session.OnTick({});
            CHECK(!s.session.InMenu());
            // Two steps, 7 and 8: the second loads the curse's other frame. One alone doesn't
            const uint8_t closed = hidden ? 8 : 9;
            CHECK_EQ(count, closed);
            CHECK_EQ(tiles, hidden ? 13 : 14);
            int frames = 0;
            for (; frames < 200 && s.session.IsBusy(); ++frames)
            {
                s.session.OnTick({});
                CHECK_EQ(count, closed);
            }
            CHECK(frames > 19 && frames < 200);
            // The game's frames again: a step each while the player is listed
            s.session.OnTick({});
            CHECK_EQ(count, hidden ? 8 : 10);
            CHECK(s.Icon() == (hidden ? std::nullopt : std::optional<std::size_t>{13}));
        }
    }

    // (CB10) The player's burn: _chkHitOverlay (spriterender.asm:431-467) draws the $9880 tiles'
    // two pieces in place of the player's while IF_HURT is set with a hit effect bit (RenderFlags
    // & 7), $18 tiles on in an odd VBlank; the hurt timer's stage $10 clears the bits, and the
    // flicker's IF_NO_DRAW lists no entry at all
    void TestSessionBurn()
    {
        using Tiles = GameState::Transient::Combat::EffectTiles;
        Session s;
        auto& c = s.state->transient.combat;
        const auto burn = [&s]() -> std::optional<std::size_t> {
            for (const RoomSession::ShownSprite& sprite : s.session.GetSprites())
            {
                if (!sprite.entity)
                {
                    return sprite.burn_frame;
                }
            }
            return std::nullopt;
        };
        s.session.OnTick({});
        CHECK(!burn());
        // Burnt (ApplyContactDamage's RF_HIT_MAGIC, a caster's flames at $9880), the timer running
        c.hurt = true;
        c.hurt_timer = 2;
        c.hit_effect = 1;
        c.effect_tiles.x9880 = Tiles::MAGIC;
        s.session.OnTick({});
        const std::optional<std::size_t> first = burn();
        CHECK(first.has_value());
        s.session.OnTick({});
        const std::optional<std::size_t> second = burn();
        CHECK(second.has_value() && first.has_value() && *second == 1 - *first);
        // Any hit effect bit (RF & 7), not only the burn's
        c.hit_effect = 4;
        s.session.OnTick({});
        CHECK(burn().has_value());
        c.hit_effect = 1;
        // No flames loaded (the engine's: the game's VRAM would hold whatever is there): drawn as is
        c.effect_tiles.x9880 = Tiles::NONE;
        s.session.OnTick({});
        CHECK(!burn());
        c.effect_tiles.x9880 = Tiles::MAGIC;
        // Not hurt: none
        c.hurt = false;
        s.session.OnTick({});
        CHECK(!burn());
        // The timer's stage $10 clears RenderFlags & 7: the burn ends, the flicker follows
        c.hurt = true;
        c.hurt_timer = 0x0E;
        c.hit_effect = 1;
        s.session.OnTick({});
        CHECK(burn().has_value());
        for (int t = 0; t < 2 && c.hit_effect != 0; ++t)
        {
            s.session.OnTick({});
        }
        CHECK_EQ(c.hit_effect, 0);
        CHECK(!burn());
    }

    void TestSessionPoison()
    {
        Session s(POISON);
        s.state->transient.combat.poison_steps = 0x80;
        s.state->transient.combat.poison_hits_left = 8;
        const PaletteLine base = s.session.GetPalette();
        s.session.OnTick(Pad(true));
        CHECK(s.session.GetEvents().status && s.session.GetEvents().status->flash);
        CHECK_EQ(s.state->health, 0x700);
        CHECK_EQ(s.state->transient.combat.poison_hits_left, 7);
        for (const uint16_t colour : s.session.GetPalette().words)
        {
            CHECK_EQ(colour, 0xEEE);
        }
        // (The colours beside them too: every own one the fill's)
        CHECK(s.session.GetPalette().tone.replaced);
        CHECK_EQ(ToneRgb(Rgba(100, 31, 7, 0x80), s.session.GetPalette().tone), Rgba(210, 210, 210, 0x80));
        CHECK(s.session.GetEvents().palette_changed);
        // GameLoop's :58 RestorePalette0: the line back and a VBlank of its own (FlushDMACopyQueue),
        // the next tick, no game code run: the random numbers and the frame count move on, nothing
        // walks, no status step
        CHECK(s.session.IsRestoringPalette0());
        CHECK(s.session.IsBusy());
        const uint16_t seed = s.session.GetRandom().GetSeed();
        const uint16_t counter = s.session.GetFrameCounter();
        const EntityPosition at = s.session.GetPlayer().GetPosition();
        const uint8_t steps = s.state->transient.combat.poison_steps;
        s.session.OnTick(Pad(true));
        CHECK(s.session.GetPalette() == base);
        CHECK(s.session.GetEvents().palette_changed);
        CHECK(!s.session.GetEvents().status);
        CHECK(!s.session.IsRestoringPalette0());
        CHECK_EQ(s.session.GetRandom().GetSeed(), static_cast<uint16_t>(seed + 1));
        CHECK_EQ(s.session.GetFrameCounter(), static_cast<uint16_t>(counter + 1));
        CHECK(s.session.GetPlayer().GetPosition() == at);
        CHECK_EQ(s.state->transient.combat.poison_steps, steps);
        // Then the next frame: a walking step, no flash, no restore
        s.session.OnTick(Pad(true));
        CHECK(s.session.GetEvents().status && !s.session.GetEvents().status->flash);
        CHECK(!(s.session.GetPlayer().GetPosition() == at));
        CHECK_EQ(s.state->transient.combat.poison_steps, static_cast<uint8_t>(steps + 1));
        CHECK(!s.session.IsRestoringPalette0());
        CHECK_EQ(s.state->health, 0x700);

        // "No player damage": the hit takes nothing, the flash all the same
        s.session.SetPlayerDamageOff(true);
        s.state->transient.combat.poison_steps = 0x80;
        s.session.OnTick(Pad(true));
        CHECK(s.session.GetEvents().status->flash);
        CHECK_EQ(s.state->health, 0x700);
        CHECK_EQ(s.state->transient.combat.poison_hits_left, 6);
        // Start held since the restore's VBlank opens the menu on the next frame (the game's
        // CheckForMenuOpen reads it held)
        CHECK(s.session.IsRestoringPalette0());
        s.session.OnTick(Pad(false, false, true));
        CHECK(!s.session.GetEvents().menu_requested);
        s.session.OnTick(Pad(false, false, true));
        CHECK(s.session.GetEvents().menu_requested);
    }

    void TestSessionDeath()
    {
        Session s(POISON | CONFUSION);
        s.state->health = 0x80;
        s.state->transient.combat.poison_steps = 0x80;
        s.state->transient.combat.poison_hits_left = 8;
        const PaletteLine base = s.session.GetPalette();
        s.session.OnTick(Pad(true));
        CHECK(s.session.GetEvents().status && s.session.GetEvents().status->died);
        CHECK_EQ(s.state->health, 0);
        CHECK_EQ(s.state->status, 0);
        CHECK_EQ(s.state->transient.combat.special_animation, 1);
        CHECK(s.session.GetPalette() == base);
        bool died = false;
        for (const uint8_t sound : s.session.GetEvents().sounds)
        {
            died = died || sound == 0x65;
        }
        CHECK(died);
        CHECK(s.session.GetPlayer().GetPlayback().GetOwner().kind == ControllerPlayback::Owner::Kind::DEATH);
    }

    void TestSessionPad()
    {
        // Paralysed: the pad held but START; the timer's last tick still held, then free
        Session s(PARALYSIS);
        s.state->transient.combat.paralysis_timer = 3;
        const EntityPosition start = s.session.GetPlayer().GetPosition();
        s.session.OnTick(Pad(true, false, false));
        CHECK_EQ(s.session.GetPlayer().GetControls(), 0);
        s.session.OnTick(Pad(true));
        s.session.OnTick(Pad(true));
        CHECK_EQ(s.state->status, 0);
        CHECK(s.session.GetPlayer().GetPosition() == start);
        s.session.OnTick(Pad(true));
        CHECK(!(s.session.GetPlayer().GetPosition() == start));
        // Confused: up walks as down does
        Session confused(CONFUSION);
        Session straight(0);
        confused.session.OnTick(Pad(true));
        straight.session.OnTick(Pad(false, true));
        CHECK(confused.session.GetPlayer().GetPosition() == straight.session.GetPlayer().GetPosition());
        Session plain(0);
        plain.session.OnTick(Pad(true));
        CHECK(!(plain.session.GetPlayer().GetPosition() == straight.session.GetPlayer().GetPosition()));
    }

    void TestPoisonedRoomChange()
    {
        // A door's room change: InitPlayerForRoom (mapload.asm:359-360) clears g_PoisonStepCounter
        // and the icon's count, not g_StepCounter (the Healing Boots'), so poisoned, the first
        // walking tick in the room arrived in (the rest of the door's frame, its playback's step) is
        // a hit (design quirk K4), and the boots' count goes on
        Session s(POISON);
        RoomGraphics room = MakeRoom(1);
        room.map.heightmap[static_cast<std::size_t>(13 - 12) * 9 + (16 - 12)] = 0x0001; // FLOOR_DOOR_NE at (16, 13)
        RoomWarp warp;
        warp.x = 16;
        warp.y = 13;
        warp.target = 2;
        warp.target_x = 16;
        warp.target_y = 18;
        room.warps.push_back(warp);
        s.session.Enter(room, EntityPosition{16, 16, 8, 8, 0, Facing::NORTH_EAST});
        s.state->equipped[GameState::BOOTS] = HEALING_BOOTS;
        s.state->transient.combat.poison_steps = 0x20;
        s.state->transient.combat.poison_hits_left = 8;
        s.state->transient.combat.boots_steps = 0x40;
        Joypad walk;
        walk.up = walk.right = true;
        uint8_t boots = 0, steps = 0;
        for (int i = 0; i < 60 && !s.session.IsChangingRoom(); ++i)
        {
            boots = s.state->transient.combat.boots_steps;
            steps = s.state->transient.combat.poison_steps;
            s.session.OnTick(walk);
            CHECK(!s.session.GetEvents().status || !s.session.GetEvents().status->poison_hit);
        }
        CHECK(s.session.IsChangingRoom());
        CHECK(steps > 0x20 && steps < 0x7F);
        // The door's frame: its :24 warped (the old room's frame no further), so the counts are as
        // the last frame left them until the load clears the poison's
        boots = s.state->transient.combat.boots_steps;
        std::optional<combat::StatusOutcome> first;
        for (int i = 0; i < 200 && !first; ++i)
        {
            s.session.OnTick({});
            if (s.session.GetRoomIndex() == 2 && s.session.GetEvents().status && s.session.GetEvents().status->ran)
            {
                first = s.session.GetEvents().status;
            }
        }
        CHECK(first.has_value());
        CHECK(first && first->poison_hit && first->flash);
        CHECK_EQ(s.state->transient.combat.poison_steps, 1);
        CHECK_EQ(s.state->transient.combat.poison_hits_left, 7);
        CHECK_EQ(s.state->health, 0x700);
        CHECK_EQ(s.state->transient.combat.boots_steps, static_cast<uint8_t>(boots + 1));
    }

    // A mod's Lua (lua.yaml at this API level, one module loaded at the start)
    std::shared_ptr<const script::ScriptLibrary> Lua(const std::string& text)
    {
        auto library = std::make_shared<script::ScriptLibrary>();
        library->api = script::API_LEVEL;
        library->limits.instructions = 1000000;
        library->limits.load = 1000000;
        library->limits.memory = 0x4000000;
        library->limits.dispatch = std::nullopt;
        library->modules = {{"rollback", "lua/rollback.lua", text}};
        library->release = "US";
        return library;
    }

    void TestDeathSoundOrder()
    {
        // The poison's death sound comes from :48, after the entities' and the frame hook's of the tick
        // (trap #0 as the code runs), which come before :45
        Session s(POISON, true, Lua("events.on('frame', function() sound(0x41) end)\nreturn {}\n"));
        s.state->health = 0x80;
        s.state->transient.combat.poison_steps = 0x80;
        s.state->transient.combat.poison_hits_left = 8;
        s.session.OnTick(Pad(true));
        CHECK(s.session.GetEvents().status && s.session.GetEvents().status->died);
        CHECK(s.session.GetEvents().sounds == (std::vector<uint8_t>{0x41, 0x65}));
    }

    void TestLuaRollback()
    {
        // A failed call's writes are taken back, through the engine's own world (EngineWorld on the
        // session's state, player and pending hit): game.inflict's, player.queue_hit's and
        // player.faint's, each in a frame hook function that errors after it (and is unregistered)
        const std::string text = "n = 0\n"
                                 "events.on('frame', function() n = n + 1 end)\n"
                                 "events.on('frame', function() if n == 1 then game.inflict('poison') error('inflict undone') end end)\n"
                                 "events.on('frame', function() if n == 2 then player.queue_hit(0x200, 'NE') error('hit undone') end end)\n"
                                 "events.on('frame', function()\n"
                                 "  if n == 3 then player.faint() end\n"
                                 "  if n == 6 then player.queue_hit(0x100) end\n"
                                 "end)\n"
                                 "events.on('frame', function() if n == 9 then player.faint() error('faint undone') end end)\n"
                                 "return {}\n";
        Session s(0, true, Lua(text));
        Joypad up;
        up.up = true;
        // Tick 1: the poison, its counts and its sound taken back
        s.session.OnTick(up);
        CHECK(s.Logs("inflict undone"));
        CHECK_EQ(s.state->status, 0);
        CHECK_EQ(s.state->transient.combat.poison_hits_left, 0);
        for (const uint8_t sound : s.session.GetEvents().sounds)
        {
            CHECK(sound != 0x7A);
        }
        // Tick 2: the hit taken back before :42 could take it
        s.session.OnTick({});
        CHECK(s.Logs("hit undone"));
        CHECK_EQ(s.state->health, 0x800);
        CHECK_EQ(s.state->transient.combat.hurt_timer, 0);
        CHECK(!s.session.GetPlayer().GetPendingHit().pending);
        CHECK(!s.session.GetPlayer().GetPlayback().Active());
        // Tick 3: the faint, kept; tick 6: a hit, held pending through the collapse
        for (int t = 3; t <= 8; ++t)
        {
            s.session.OnTick({});
        }
        CHECK_EQ(s.state->transient.combat.special_animation, 1); // (no faint rules here: no collapse counts it)
        CHECK_EQ(s.state->transient.combat.pending_hit.code, 0x80);
        CHECK_EQ(s.state->transient.combat.pending_hit.strength, 0x100);
        // Tick 9: the faint again, taken back: the pending hit, g_PlayerAnimation and the hurt timer
        // (as set here: PlayerDeath's would be 1 and 0), the status and the death's playback (on from
        // where it was, not started again)
        s.state->status = CONFUSION;
        s.state->transient.combat.special_animation = 5;
        s.state->transient.combat.hurt_timer = 7;
        const uint32_t offset = s.session.GetPlayer().GetPlayback().Offset();
        s.session.OnTick({});
        CHECK(s.Logs("faint undone"));
        CHECK_EQ(s.state->transient.combat.special_animation, 5);
        CHECK_EQ(s.state->transient.combat.hurt_timer, 7);
        CHECK_EQ(s.state->transient.combat.pending_hit.code, 0x80);
        CHECK_EQ(s.state->transient.combat.pending_hit.strength, 0x100);
        CHECK(s.session.GetPlayer().GetPendingHit().pending);
        CHECK_EQ(s.state->status, CONFUSION);
        CHECK(s.session.GetPlayer().GetPlayback().Offset() >= offset);
        // Without the damage rules (so no status effects either: RoomSession::LuaSession) Lua's
        // inflict is unsupported, as the session's own InflictStatus refuses
        const std::string inflict = "events.on('frame', function() game.inflict('poison') end)\nreturn {}\n";
        Session bare(0, true, Lua(inflict));
        bare.session.SetPlayerDamage(nullptr, nullptr);
        bare.session.OnTick({});
        CHECK_EQ(bare.state->status, 0);
        CHECK(!bare.session.InflictStatus(0));
    }

    void TestSessionInflict()
    {
        Session s;
        // The debug cycle: poison, confusion, paralysis, curse, none
        const std::vector<uint8_t> expect = {POISON, CONFUSION, PARALYSIS, CURSE, 0, POISON};
        for (const uint8_t status : expect)
        {
            const auto [line, sound] = s.session.CycleStatus();
            CHECK_MSG(s.state->status == status, line);
            CHECK(sound == (status ? std::optional<uint8_t>{0x7A} : std::nullopt));
        }
        CHECK_EQ(s.state->transient.combat.poison_hits_left, 8);
        // Lua's inflict: the rings' wards
        s.state->status = 0;
        s.state->equipped[GameState::RING] = MARS_STONE;
        CHECK(!s.session.InflictStatus(0));
        CHECK(!s.session.InflictStatus(2));
        CHECK(s.session.InflictStatus(1) == std::optional<uint8_t>{0x7A});
        s.state->equipped[GameState::RING] = MOON_STONE;
        CHECK(!s.session.InflictStatus(3));
        CHECK(s.session.InflictStatus(2) == std::optional<uint8_t>{0x7A});
        CHECK_EQ(s.state->transient.combat.paralysis_timer, 1200);
        CHECK_EQ(s.state->status, CONFUSION | PARALYSIS);
        // An item's inflict (the Death Statue's roll) through the session's item world, and through
        // the menu's: the state's status set, the sound given back for the item runner to play
        // through its world (the menu's sounds), none in the session's events; a ward: no sound
        s.state->status = 0;
        s.state->equipped[GameState::RING].reset();
        const auto session_sounds = s.session.GetEvents().sounds;
        std::optional<uint8_t> item_sound;
        CHECK(s.session.GetItemWorld().Inflict(0, item_sound));
        CHECK(item_sound == std::optional<uint8_t>{0x7A});
        CHECK_EQ(s.state->status, POISON);
        std::vector<int> menu_sounds;
        items::MenuWorld menu(s.session.GetItemWorld(), menu_sounds);
        item_sound.reset();
        CHECK(menu.Inflict(3, item_sound));
        CHECK(item_sound == std::optional<uint8_t>{0x7A});
        CHECK_EQ(s.state->status, POISON | CURSE);
        CHECK(s.session.GetEvents().sounds == session_sounds);
        CHECK(menu_sounds.empty());
        s.state->equipped[GameState::RING] = MARS_STONE;
        item_sound = 0;
        CHECK(menu.Inflict(2, item_sound));
        CHECK(!item_sound);
        CHECK_EQ(s.state->status, POISON | CURSE);
        s.state->equipped[GameState::RING].reset();
        // The cycle's refusal: the ring worn wards the next one off
        s.state->status = 0;
        s.state->equipped[GameState::RING] = MARS_STONE;
        const auto [line, sound] = s.session.CycleStatus();
        CHECK(!sound);
        CHECK(line.find("wards") != std::string::npos);
        // Without the rules: nothing, said
        Session bare(POISON, false);
        CHECK(!bare.session.InflictStatus(0));
        std::optional<uint8_t> bare_sound;
        CHECK(!bare.session.GetItemWorld().Inflict(0, bare_sound));
        CHECK(bare.Logs("No ailment inflicted"));
        bare.state->transient.combat.poison_steps = 0x80;
        bare.session.OnTick(Pad(true));
        CHECK(!bare.session.GetEvents().status);
        CHECK_EQ(bare.state->health, 0x800);
        CHECK(bare.Logs("no status rules"));
        CHECK(!bare.Icon());
        // The status rules but no damage rules: :48 doesn't run either (a poison death is PlayerDeath,
        // by the damage rules), said once
        Session undamaged(POISON);
        undamaged.session.SetPlayerDamage(nullptr, nullptr);
        undamaged.state->health = 0x80;
        undamaged.state->transient.combat.poison_steps = 0x80;
        undamaged.session.OnTick(Pad(true));
        CHECK(!undamaged.session.GetEvents().status);
        CHECK_EQ(undamaged.state->health, 0x80);
        CHECK_EQ(undamaged.state->transient.combat.special_animation, 0);
        CHECK(undamaged.Logs("or damage rules"));
    }
}

int main()
{
    TestRules();
    TestAddStatusEffect();
    TestPoison();
    TestPoisonDeath();
    TestParalysisAndBoots();
    TestIcon();
    TestPad();
    TestSessionIcon();
    TestMenuCloseIcon();
    TestSessionBurn();
    TestSessionPoison();
    TestSessionDeath();
    TestSessionPad();
    TestSessionInflict();
    TestDeathSoundOrder();
    TestLuaRollback();
    TestPoisonedRoomChange();
    std::printf("status_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
