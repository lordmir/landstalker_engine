// tests/combat/PlayerDamageOracle.cpp: the player side of combat against each release's own code.
// Each ROM's ProcessPlayerDamage (code/gamelogic/combat.asm:785-886: the hit, PlayerDeath and
// _UpdateHurtTimer), found by its own bytes, runs on the WaitForCondition oracle's 68000 interpreter
// (conditions/m68k/Cpu.h, through CombatOracle.h's machine) over a RAM holding the player, with what
// it calls running too (CalculateEnemyDamageOutput, RemoveHealth, ClearPlayerStatus and
// GenerateRandomNumber, from the same ROM) but RefreshCurrentHealthHUD (returned from at once) and
// PlaybackInput (its sequence recorded, returned from); the sound trap is recorded. The engine's
// combat::ProcessPlayerDamage (src/combat/PlayerDamage.h) runs on the same state by the rules the
// release's archive holds (entities/combat.yaml, input_playback.yaml's uses), and what each leaves
// must be the same: g_PlayerAnimation, g_PlayerHurtTimer, g_PlayerPendingHit, the health, g_PlayerStatus,
// g_ParalysisCheckCount, the facing (and the rest of RotationAndSize), Player_Action,
// InteractFlags' IF_NO_ROTATE, IF_HURT and IF_NO_DRAW (and the rest), RenderFlags' hit effect bits
// (and the rest), the seed (g_RNG), the sounds and the playback's sequence. Over random states
// (every gate, every timer stage, the four facings and codes, strengths of 0, deaths, paralysis
// rolls) and a sweep of every seed over a hit while paralysed (the spread's draw and the roll).
//
// The roll past ParalysisClearChance's three words (g_ParalysisCheckCount past 4, or negative)
// reads the routine's own code as the chance; the engine draws the number but clears nothing (a
// deviation, docs/assets_format.md's combat.yaml): there the paralysis bit isn't compared, and the
// cases where the game would have cleared it are counted.
//
// Then whole hurt cycles (80 frames from the hit), each frame's ProcessPlayerDamage (:42) and
// UpdatePlayerSprite (:43), then LoadSprites' clears: the player as Nigel, whom _hurtFlicker alone
// toggles (48 times: they end visible), and as Pockets and the dog, whom UpdateSpriteFrame's toggle
// flips too while IF_HURT is set unless a hit effect runs (RenderFlags & 7): they end hidden. Each also
// with a room's load (LoadRoom_0's UpdatePlayerSprite: one toggle more) at a frame of the cycle. The
// engine's side is a Player (src/Player.h) given the look and the flags, as RoomSession runs it.
//
// Usage: player_damage_oracle_test [--cases N] ARCHIVE.zip ROM.bin [ARCHIVE.zip ROM.bin]...
#include "CombatOracle.h"

#include "AssetSource.h"
#include "GameRandom.h"
#include "InputPlaybackRules.h"
#include "Player.h"
#include "combat/CombatRules.h"
#include "combat/PlayerDamage.h"

#include <cstdio>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace
{
    int failures = 0, checks = 0;
    std::string current;

    void Check(bool ok, const std::string& what)
    {
        ++checks;
        if (!ok)
        {
            ++failures;
            if (failures < 200)
            {
                std::printf("FAIL %s: %s\n", current.c_str(), what.c_str());
            }
        }
    }

    std::string Hex(uint32_t value)
    {
        char text[16];
        std::snprintf(text, sizeof(text), "$%X", value);
        return text;
    }

    int16_t Signed(uint16_t word) { return static_cast<int16_t>(word); }

    // The sprite struct's fields the routines use (entity.inc)
    constexpr uint32_t ROTATION = 0x04, INTERACT_FLAGS = 0x0C, QUEUED_ACTION = 0x2C, ATTACK_STRENGTH = 0x3C,
                       CURRENT_HEALTH = 0x3E, RENDER_FLAGS = 0x48, DEFENCE = 0x7C;
    constexpr uint8_t IF_NO_ROTATE = 0x01, IF_HURT = 0x02, IF_NO_DRAW = 0x40, HIT_EFFECT = 0x07;

    // ProcessPlayerDamage's routines and RAM in one ROM
    struct Found
    {
        uint32_t process = 0;          // ProcessPlayerDamage
        uint32_t animation = 0;        // g_PlayerAnimation
        uint32_t hurt_timer = 0;       // g_PlayerHurtTimer
        uint32_t pending = 0;          // g_PlayerPendingHit
        uint32_t player = 0;           // Player_X
        uint32_t status = 0;           // g_PlayerStatus
        uint32_t checks = 0;           // g_ParalysisCheckCount
        uint32_t table = 0;            // ParalysisClearChance
        uint32_t playback_input = 0;   // PlaybackInput
        uint32_t hud = 0;              // RefreshCurrentHealthHUD
    };

    uint16_t Word(const std::vector<uint8_t>& rom, std::size_t at) { return static_cast<uint16_t>(rom[at] << 8 | rom[at + 1]); }

    // By its start (combat.asm:785-794): tst.b (abs).l; bne.w; tst.b (abs).l; bne.w; move.b (abs).l,d1;
    // beq.w; movem.w d1,-(sp); lea (abs).l,a5; bsr.w CalculateEnemyDamageOutput; bsr.w RemoveHealth;
    // then the paralysis roll's btst/move.b/addq.b/ext.w/move.w (pc,d0.w),d6 and the recoil's
    // ext.w d1; move.b (pc,d1.w),d0; bsr.w PlaybackInput at the offsets every release has
    Found Find(const std::vector<uint8_t>& rom)
    {
        const std::vector<int> start = {0x4A, 0x39, -1, -1, -1, -1, 0x66, 0x00, -1, -1, 0x4A, 0x39, -1, -1, -1, -1,
                                        0x66, 0x00, -1, -1, 0x12, 0x39, -1, -1, -1, -1, 0x67, 0x00, -1, -1, 0x48, 0xA7,
                                        0x40, 0x00, 0x4B, 0xF9, -1, -1, -1, -1, 0x61, 0x00, -1, -1, 0x61, 0x00};
        const auto at = CombatOracle::FindAll(rom, start);
        if (at.size() != 1)
        {
            throw std::runtime_error("ProcessPlayerDamage found " + std::to_string(at.size()) + " times");
        }
        const std::size_t a = at[0];
        const auto expect = [&](std::size_t offset, uint16_t word, const char* what)
        {
            if (Word(rom, a + offset) != word)
            {
                throw std::runtime_error(std::string("ProcessPlayerDamage's ") + what + " isn't where it is in every release");
            }
        };
        expect(0x3C, 0x0839, "btst #STATUS_PARALYSIS");
        expect(0x46, 0x1039, "move.b (g_ParalysisCheckCount)");
        expect(0x54, 0x3C3B, "move.w ParalysisClearChance(pc,d0.w),d6");
        expect(0x98, 0x4881, "ext.w d1");
        expect(0x9E, 0x6100, "bsr.w PlaybackInput");
        Found f;
        f.process = static_cast<uint32_t>(a);
        f.animation = CombatOracle::Long(rom, a + 2);
        f.hurt_timer = CombatOracle::Long(rom, a + 0x0C);
        f.pending = CombatOracle::Long(rom, a + 0x16);
        f.player = CombatOracle::Long(rom, a + 0x24);
        f.status = CombatOracle::Long(rom, a + 0x40);
        f.checks = CombatOracle::Long(rom, a + 0x48);
        f.table = static_cast<uint32_t>(a + 0x56 + static_cast<int8_t>(rom[a + 0x57]));
        f.playback_input = static_cast<uint32_t>(a + 0xA0 + Signed(Word(rom, a + 0xA0)));
        // RemoveHealth (playerstats.asm:105-116): sub.w d0,CurrentHealth(a5); bcc.s; clr.w; cmpa.l
        // #Player_X,a5; bne.s; bsr.w RefreshCurrentHealthHUD
        const std::size_t remove = a + 0x2E + static_cast<std::size_t>(Signed(Word(rom, a + 0x2E)));
        if (Word(rom, remove) != 0x916D || Word(rom, remove + 0x12) != 0x6100)
        {
            throw std::runtime_error("RemoveHealth isn't what ProcessPlayerDamage's second bsr.w reaches");
        }
        f.hud = static_cast<uint32_t>(remove + 0x14 + static_cast<std::size_t>(Signed(Word(rom, remove + 0x14))));
        return f;
    }

    struct State
    {
        uint8_t animation = 0, hurt_timer = 0, pending = 0, status = 0, checks = 0, rotation = 0, interact = 0, render = 0;
        uint16_t strength = 0, health = 0, defence = 0, action = 0, seed = 0;
    };

    struct Result
    {
        State state;
        std::vector<uint8_t> sounds;
        std::optional<std::size_t> playback;
    };

    Result RunRom(const std::vector<uint8_t>& rom, const Found& f, const State& s)
    {
        CombatOracle::Machine m(rom);
        m.SetByte(f.animation, s.animation);
        m.SetByte(f.hurt_timer, s.hurt_timer);
        m.SetByte(f.pending, s.pending);
        m.SetByte(f.status, s.status);
        m.SetByte(f.checks, s.checks);
        m.SetByte(f.player + ROTATION, s.rotation);
        m.SetByte(f.player + INTERACT_FLAGS, s.interact);
        m.SetByte(f.player + RENDER_FLAGS, s.render);
        m.SetWord(f.player + ATTACK_STRENGTH, s.strength);
        m.SetWord(f.player + CURRENT_HEALTH, s.health);
        m.SetWord(f.player + DEFENCE, s.defence);
        m.SetWord(f.player + QUEUED_ACTION, s.action);
        m.SetWord(CombatOracle::RNG, s.seed);
        Result out;
        m.intercept = [&](m68k::Cpu& cpu)
        {
            if (cpu.pc == f.playback_input)
            {
                out.playback = static_cast<std::size_t>(cpu.d[0] & 0xFF);
                m.Rts(cpu);
                return true;
            }
            if (cpu.pc == f.hud)
            {
                m.Rts(cpu);
                return true;
            }
            return false;
        };
        m.Run(f.process);
        State& r = out.state;
        r.animation = m.Byte(f.animation);
        r.hurt_timer = m.Byte(f.hurt_timer);
        r.pending = m.Byte(f.pending);
        r.status = m.Byte(f.status);
        r.checks = m.Byte(f.checks);
        r.rotation = m.Byte(f.player + ROTATION);
        r.interact = m.Byte(f.player + INTERACT_FLAGS);
        r.render = m.Byte(f.player + RENDER_FLAGS);
        r.strength = m.Word(f.player + ATTACK_STRENGTH);
        r.health = m.Word(f.player + CURRENT_HEALTH);
        r.defence = m.Word(f.player + DEFENCE);
        r.action = m.Word(f.player + QUEUED_ACTION);
        r.seed = m.Word(CombatOracle::RNG);
        for (const uint16_t sound : m.sounds)
        {
            out.sounds.push_back(static_cast<uint8_t>(sound));
        }
        return out;
    }

    struct EngineResult
    {
        Result result;
        combat::PlayerDamageOutcome outcome;
    };

    EngineResult RunEngine(const combat::PlayerDamageRules& rules, const State& s)
    {
        combat::PlayerDamageRam ram;
        ram.special_animation = s.animation;
        ram.hurt_timer = s.hurt_timer;
        ram.pending_code = s.pending;
        ram.strength = s.strength;
        ram.health = s.health;
        ram.defence = s.defence;
        ram.status = s.status;
        ram.paralysis_checks = s.checks;
        ram.facing = static_cast<uint8_t>(s.rotation >> 6);
        ram.action = s.action;
        ram.hurt = (s.interact & IF_HURT) != 0;
        ram.no_rotate = (s.interact & IF_NO_ROTATE) != 0;
        ram.no_draw = (s.interact & IF_NO_DRAW) != 0;
        ram.hit_effect = static_cast<uint8_t>(s.render & HIT_EFFECT);
        GameRandom random(s.seed);
        EngineResult out;
        out.outcome = combat::ProcessPlayerDamage(ram, rules, random);
        State& r = out.result.state;
        r.animation = ram.special_animation;
        r.hurt_timer = ram.hurt_timer;
        r.pending = ram.pending_code;
        r.status = ram.status;
        r.checks = ram.paralysis_checks;
        r.rotation = static_cast<uint8_t>((s.rotation & 0x3F) | (ram.facing << 6));
        r.interact = static_cast<uint8_t>((s.interact & ~(IF_HURT | IF_NO_ROTATE | IF_NO_DRAW)) | (ram.hurt ? IF_HURT : 0) |
                                          (ram.no_rotate ? IF_NO_ROTATE : 0) | (ram.no_draw ? IF_NO_DRAW : 0));
        r.render = static_cast<uint8_t>((s.render & ~HIT_EFFECT) | (ram.hit_effect & HIT_EFFECT));
        r.strength = ram.strength;
        r.health = ram.health;
        r.defence = ram.defence;
        r.action = ram.action;
        r.seed = random.GetSeed();
        out.result.sounds = out.outcome.sounds;
        out.result.playback = out.outcome.playback;
        return out;
    }

    std::string Describe(const State& s)
    {
        return "anim " + Hex(s.animation) + " timer " + Hex(s.hurt_timer) + " hit " + Hex(s.pending) + " strength " +
               Hex(s.strength) + " health " + Hex(s.health) + " defence " + Hex(s.defence) + " status " + Hex(s.status) +
               " count " + Hex(s.checks) + " rotation " + Hex(s.rotation) + " interact " + Hex(s.interact) + " render " +
               Hex(s.render) + " action " + Hex(s.action) + " seed " + Hex(s.seed);
    }

    // Counts of what the cases covered
    struct Coverage
    {
        int held = 0, timer = 0, none = 0, hit = 0, death = 0, zero = 0, roll = 0, cleared = 0, past = 0, past_would_clear = 0;
        int timer_stage[5] = {}; // 2, $10, $40, flicker, below $10 (none)
        int facing[4] = {};
        int directed = 0;
    };

    // One state on both: everything compared (the paralysis bit not past the table's end)
    void Compare(const std::vector<uint8_t>& rom, const Found& f, const combat::PlayerDamageRules& rules, const State& s,
                 Coverage& coverage)
    {
        const Result game = RunRom(rom, f, s);
        const EngineResult engine = RunEngine(rules, s);
        const State& g = game.state;
        const State& e = engine.result.state;
        const std::string where = Describe(s);
        using Kind = combat::PlayerDamageOutcome::Kind;
        const Kind kind = engine.outcome.kind;
        coverage.held += kind == Kind::HELD;
        coverage.timer += kind == Kind::TIMER;
        coverage.none += kind == Kind::NONE;
        coverage.hit += kind == Kind::HIT;
        coverage.death += kind == Kind::DEATH;
        if (kind == Kind::HIT || kind == Kind::DEATH)
        {
            coverage.zero += s.strength == 0;
            coverage.facing[e.rotation >> 6] += kind == Kind::HIT;
            coverage.directed += (s.pending & 0x80) == 0;
        }
        if (kind == Kind::TIMER)
        {
            // The timer's stage: IF_NO_ROTATE set (2), recovered ($10), ended ($40), the flicker, none
            const int t = (s.hurt_timer + 1) & 0xFF;
            coverage.timer_stage[t == 2 ? 0 : t == 0x10 ? 1 : t == 0x40 ? 2 : t > 0x10 ? 3 : 4] += 1;
        }
        bool status_compared = true;
        if (engine.outcome.paralysis_offset)
        {
            ++coverage.roll;
            coverage.cleared += engine.outcome.paralysis_cleared;
            if (engine.outcome.paralysis_past_table)
            {
                ++coverage.past;
                status_compared = false;
                coverage.past_would_clear += (g.status & 0x04) == 0;
            }
        }
        Check(g.animation == e.animation, where + ": g_PlayerAnimation " + Hex(g.animation) + " vs " + Hex(e.animation));
        Check(g.hurt_timer == e.hurt_timer, where + ": g_PlayerHurtTimer " + Hex(g.hurt_timer) + " vs " + Hex(e.hurt_timer));
        Check(g.pending == e.pending, where + ": g_PlayerPendingHit " + Hex(g.pending) + " vs " + Hex(e.pending));
        Check(g.health == e.health, where + ": health " + Hex(g.health) + " vs " + Hex(e.health));
        const uint8_t mask = status_compared ? 0xFF : static_cast<uint8_t>(~0x04);
        Check((g.status & mask) == (e.status & mask), where + ": g_PlayerStatus " + Hex(g.status) + " vs " + Hex(e.status));
        Check(g.checks == e.checks, where + ": g_ParalysisCheckCount " + Hex(g.checks) + " vs " + Hex(e.checks));
        Check(g.rotation == e.rotation, where + ": RotationAndSize " + Hex(g.rotation) + " vs " + Hex(e.rotation));
        Check(g.interact == e.interact, where + ": InteractFlags " + Hex(g.interact) + " vs " + Hex(e.interact));
        Check(g.render == e.render, where + ": RenderFlags " + Hex(g.render) + " vs " + Hex(e.render));
        Check(g.strength == e.strength, where + ": AttackStrength " + Hex(g.strength) + " vs " + Hex(e.strength));
        Check(g.defence == e.defence, where + ": Defence " + Hex(g.defence) + " vs " + Hex(e.defence));
        Check(g.action == e.action, where + ": Player_Action " + Hex(g.action) + " vs " + Hex(e.action));
        Check(g.seed == e.seed, where + ": g_RNG " + Hex(g.seed) + " vs " + Hex(e.seed));
        Check(game.sounds == engine.result.sounds, where + ": the sounds");
        Check(game.playback == engine.result.playback,
              where + ": PlaybackInput " + (game.playback ? std::to_string(*game.playback) : "none") + " vs " +
                  (engine.result.playback ? std::to_string(*engine.result.playback) : "none"));
        if (kind == Kind::HIT || kind == Kind::DEATH)
        {
            const uint16_t taken = static_cast<uint16_t>(s.health - g.health);
            Check(engine.outcome.damage >= taken, where + ": the damage " + Hex(engine.outcome.damage) + " less than the health taken");
        }
    }

    State RandomState(std::mt19937& rng)
    {
        const auto pick = [&](uint32_t n) { return static_cast<uint32_t>(rng() % n); };
        State s;
        s.animation = pick(8) == 0 ? static_cast<uint8_t>(1 + pick(255)) : 0;
        switch (pick(4))
        {
        case 0:
        case 1: s.hurt_timer = 0; break;
        case 2: s.hurt_timer = static_cast<uint8_t>(pick(0x42)); break;
        default: s.hurt_timer = static_cast<uint8_t>(pick(256)); break;
        }
        switch (pick(5))
        {
        case 0: s.pending = 0; break;
        case 1:
        case 2: s.pending = 0x80; break;
        case 3: s.pending = static_cast<uint8_t>(0x40 | pick(4)); break;
        default: s.pending = static_cast<uint8_t>(pick(256)); break;
        }
        switch (pick(6))
        {
        case 0: s.strength = 0; break;
        case 1: s.strength = 0x100; break;
        case 2: s.strength = static_cast<uint16_t>(pick(0x800)); break;
        default: s.strength = static_cast<uint16_t>(pick(0x10000)); break;
        }
        s.health = pick(4) == 0 ? static_cast<uint16_t>(pick(0x300)) : static_cast<uint16_t>(pick(0x10000));
        s.defence = pick(3) == 0 ? 0x100 : static_cast<uint16_t>(pick(0x10000));
        s.status = static_cast<uint8_t>(pick(256));
        if (pick(2) == 0)
        {
            s.status |= 0x04;
        }
        s.checks = pick(3) != 0 ? static_cast<uint8_t>(pick(3) * 2) : static_cast<uint8_t>(pick(256));
        s.rotation = static_cast<uint8_t>(pick(256));
        s.interact = static_cast<uint8_t>(pick(256));
        s.render = static_cast<uint8_t>(pick(256));
        if (pick(2) == 0)
        {
            s.render &= static_cast<uint8_t>(~HIT_EFFECT);
        }
        s.action = static_cast<uint16_t>(pick(0x10000));
        s.seed = static_cast<uint16_t>(pick(0x10000));
        return s;
    }

    // IF_NO_DRAW after each frame of a cycle, as '-' shown and 'x' hidden, on both sides
    void CompareCycle(const std::vector<uint8_t>& rom, const Found& f, uint32_t update, const AssetSource& assets,
                      const combat::PlayerDamageRules& rules, uint8_t graphic, uint8_t effect, std::optional<int> load_at)
    {
        constexpr int FRAMES = 80;
        constexpr uint32_t ANIM_CTRL = 0x0A, GRAPHIC = 0x0B, STOOD_ACTION = 0;
        const std::string where = "graphic " + Hex(graphic) + " effect " + Hex(effect) + (load_at ? " load at " + std::to_string(*load_at) : "");
        CombatOracle::Machine m(rom);
        m.intercept = [&](m68k::Cpu& cpu)
        {
            if (cpu.pc == f.playback_input || cpu.pc == f.hud)
            {
                m.Rts(cpu);
                return true;
            }
            return false;
        };
        State s;
        s.pending = 0x80;
        s.health = 0x1000;
        s.defence = 0x100;
        m.SetByte(f.pending, s.pending);
        m.SetWord(f.player + CURRENT_HEALTH, s.health);
        m.SetWord(f.player + DEFENCE, s.defence);
        m.SetByte(f.player + GRAPHIC, graphic);
        m.SetByte(f.player + ANIM_CTRL, graphic ? 1 : 0);

        RoomGraphics room; // (A flat one: where they stand doesn't matter)
        room.map.heightmap_width = room.map.heightmap_height = 9;
        room.map.heightmap.assign(81, 0);
        Player player(assets.GetPhysicsRules(), assets.GetInputPlaybackRules());
        player.Enter(room, EntityPosition{16, 16, 8, 8, 0, Facing::NORTH_EAST});
        player.SetSpriteRules(assets.GetActionRules().sprite.own_graphic, assets.GetActionRules().sprite.hurt_flicker_mask);
        player.SetLook(PlayerLook{static_cast<uint8_t>(graphic ? 1 : 0), graphic, 0, 0});
        const auto animate = [&player, &s]
        {
            player.Action() = s.action;
            player.SetCombatFlags((s.interact & IF_HURT) != 0, (s.interact & IF_NO_ROTATE) != 0, (s.interact & IF_NO_DRAW) != 0,
                                  s.render & HIT_EFFECT);
            player.Animate();
            const bool hidden = (player.GetSprites()[0].interact & SpriteBody::IF_NO_DRAW) != 0;
            s.interact = static_cast<uint8_t>((s.interact & ~IF_NO_DRAW) | (hidden ? IF_NO_DRAW : 0));
        };
        std::string game, engine;
        for (int frame = 0; frame < FRAMES; ++frame)
        {
            m.SetWord(f.player + QUEUED_ACTION, STOOD_ACTION); // (:25 clears it)
            s.action = STOOD_ACTION;
            m.Run(f.process);
            s = RunEngine(rules, s).result.state;
            if (frame == 0) // (What an enemy's charged attack leaves with the hit: EB_SwordMagic*)
            {
                m.SetByte(f.player + RENDER_FLAGS, effect);
                s.render = effect;
            }
            for (int pass = 0; pass < (load_at == frame ? 2 : 1); ++pass)
            {
                m.Run(update);
                animate();
            }
            m.SetByte(f.player + ANIM_CTRL, m.Byte(f.player + ANIM_CTRL) & 0x7F); // :46
            game += m.Byte(f.player + INTERACT_FLAGS) & IF_NO_DRAW ? 'x' : '-';
            engine += s.interact & IF_NO_DRAW ? 'x' : '-';
            Check(m.Byte(f.player + INTERACT_FLAGS) == s.interact && m.Byte(f.hurt_timer) == s.hurt_timer,
                  where + " frame " + std::to_string(frame) + ": InteractFlags " + Hex(m.Byte(f.player + INTERACT_FLAGS)) + " vs " +
                      Hex(s.interact) + ", timer " + Hex(m.Byte(f.hurt_timer)) + " vs " + Hex(s.hurt_timer));
        }
        Check(game == engine, where + "\n    game   " + game + "\n    engine " + engine);
        // How it ends, by the toggles. _hurtFlicker's 48 leave it as it was; a form's own are one a frame
        // while IF_HURT is set (63 frames), from the hit or, with an effect, from the frame the timer's $10
        // ends it (frame 15: 48); a load's one more, if it comes while they run
        constexpr int HURT_FRAMES = 63, EFFECT_FRAMES = 15;
        const int from = (effect & HIT_EFFECT) != 0 ? EFFECT_FRAMES : 0;
        const int toggles = graphic == 0 ? 0 : HURT_FRAMES - from + (load_at && *load_at >= from && *load_at < HURT_FRAMES ? 1 : 0);
        const bool hidden = toggles % 2 != 0;
        Check(game.back() == (hidden ? 'x' : '-'), where + ": ends " + game);
        Check(!game.empty() && game.find('x') != std::string::npos, where + ": never hidden");
    }

    void CheckCycles(const std::vector<uint8_t>& rom, const Found& f, const AssetSource& assets, const combat::PlayerDamageRules& rules)
    {
        // UpdatePlayerSprite: lea (Player_X).l,a0; cmpi.b #n,SpriteGraphic(a0); beq.s; jsr; rts
        const auto at = CombatOracle::FindAll(rom, {0x41, 0xF9, -1, -1, -1, -1, 0x0C, 0x28, 0x00, -1, 0x00, 0x0B, 0x67, 0x08, 0x4E,
                                                    0xB9, -1, -1, -1, -1, 0x4E, 0x75});
        Check(at.size() == 1, "UpdatePlayerSprite found " + std::to_string(at.size()) + " times");
        if (at.size() != 1)
        {
            return;
        }
        const uint32_t update = static_cast<uint32_t>(at[0]);
        for (const uint8_t graphic : {uint8_t{0x00}, uint8_t{0x41}, uint8_t{0x4D}}) // Nigel, SpriteB_Pockets, SpriteB_Dog
        {
            for (const uint8_t effect : {uint8_t{0}, uint8_t{1}, uint8_t{2}, uint8_t{4}})
            {
                CompareCycle(rom, f, update, assets, rules, graphic, effect, std::nullopt);
                for (int load = 0; load < 70; ++load)
                {
                    CompareCycle(rom, f, update, assets, rules, graphic, effect, load);
                }
            }
        }
    }

    void CheckRelease(const std::string& archive, const std::string& rom_path, int cases)
    {
        current = rom_path;
        const auto rom = CombatOracle::LoadRom(rom_path);
        const Found f = Find(rom);
        const auto assets = OpenAssetSource(archive);
        const combat::PlayerDamageRules rules = combat::MakePlayerDamageRules(assets->GetCombatRules(), assets->GetInputPlaybackRules());
        Coverage coverage;
        const int before = failures;
        CheckCycles(rom, f, *assets, rules);
        // Every stage of the hurt timer (no hit, a hit dropped), each with the hit effect bits and
        // without, from the frame after a hit to past its wrap
        for (int timer = 1; timer < 256; ++timer)
        {
            for (const uint8_t render : {uint8_t{0x00}, uint8_t{0x05}})
            {
                for (const uint8_t interact : {uint8_t{0x00}, uint8_t{0x43}})
                {
                    State s;
                    s.hurt_timer = static_cast<uint8_t>(timer);
                    s.pending = timer % 3 == 0 ? 0x80 : 0;
                    s.render = render;
                    s.interact = interact;
                    s.seed = static_cast<uint16_t>(timer * 77);
                    Compare(rom, f, rules, s, coverage);
                }
            }
        }
        // Each code (each facing, contact and directed), strength 0 and not, a death
        for (int code = 0; code < 256; ++code)
        {
            for (int facing = 0; facing < 4; ++facing)
            {
                for (const uint16_t strength : {uint16_t{0}, uint16_t{0x100}, uint16_t{0x2345}})
                {
                    State s;
                    s.pending = static_cast<uint8_t>(code);
                    s.rotation = static_cast<uint8_t>(facing << 6 | 0x08);
                    s.strength = strength;
                    s.health = strength == 0x2345 ? 0x0200 : 0x0400;
                    s.defence = 0x100;
                    s.seed = static_cast<uint16_t>(code * 4 + facing);
                    Compare(rom, f, rules, s, coverage);
                }
            }
        }
        // The paralysis roll at each count, in the table and past it, either side of 0
        for (int count = 0; count < 256; ++count)
        {
            for (const uint16_t seed : {uint16_t{0}, uint16_t{1}, uint16_t{0x1000}, uint16_t{0xFFFF}})
            {
                State s;
                s.pending = 0x80;
                s.strength = 0x100;
                s.health = 0x1000;
                s.defence = 0x100;
                s.status = 0x04;
                s.checks = static_cast<uint8_t>(count);
                s.seed = seed;
                Compare(rom, f, rules, s, coverage);
            }
        }
        // Every seed: a hit of $0280 against defence $0180 while paralysed, at counts 0, 2 and 4
        // (the spread's draw, then the roll's)
        for (uint32_t seed = 0; seed < 0x10000; ++seed)
        {
            State s;
            s.pending = 0x41;
            s.strength = 0x280;
            s.health = 0x8000;
            s.defence = 0x180;
            s.status = 0x04;
            s.checks = static_cast<uint8_t>((seed % 3) * 2);
            s.seed = static_cast<uint16_t>(seed);
            Compare(rom, f, rules, s, coverage);
        }
        std::mt19937 rng(0x5EED);
        for (int n = 0; n < cases; ++n)
        {
            Compare(rom, f, rules, RandomState(rng), coverage);
        }
        // What the cases reached
        Check(coverage.held > 0 && coverage.timer > 0 && coverage.none > 0 && coverage.hit > 0 && coverage.death > 0,
              "every outcome reached");
        Check(coverage.zero > 0 && coverage.directed > 0, "strength 0 and a directed hit reached");
        for (int i = 0; i < 4; ++i)
        {
            Check(coverage.facing[i] > 0, "a hit leaving facing " + std::to_string(i));
        }
        for (int i = 0; i < 5; ++i)
        {
            Check(coverage.timer_stage[i] > 0, "hurt timer stage " + std::to_string(i));
        }
        Check(coverage.cleared > 0 && coverage.roll > coverage.cleared, "the roll both ways");
        Check(coverage.past > 0, "a roll past the table");
        std::printf("%s: ProcessPlayerDamage at %s, %d cases (held %d, timer %d, none %d, hit %d, death %d; rolls %d, %d "
                    "cleared; %d past the table, of which the game cleared %d: not compared)%s\n",
                    rom_path.c_str(), Hex(f.process).c_str(),
                    coverage.held + coverage.timer + coverage.none + coverage.hit + coverage.death, coverage.held, coverage.timer,
                    coverage.none, coverage.hit, coverage.death, coverage.roll, coverage.cleared, coverage.past,
                    coverage.past_would_clear, failures == before ? "" : " FAILED");
    }
}

int main(int argc, char** argv)
{
    int cases = 200000;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--cases" && i + 1 < argc)
        {
            cases = std::stoi(argv[++i]);
        }
        else
        {
            args.push_back(arg);
        }
    }
    if (args.empty() || args.size() % 2 != 0)
    {
        std::printf("usage: player_damage_oracle_test [--cases N] ARCHIVE.zip ROM.bin [ARCHIVE.zip ROM.bin]...\n");
        return 2;
    }
    for (std::size_t i = 0; i < args.size(); i += 2)
    {
        try
        {
            CheckRelease(args[i], args[i + 1], cases);
        }
        catch (const std::exception& e)
        {
            current = args[i + 1];
            Check(false, e.what());
        }
    }
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
