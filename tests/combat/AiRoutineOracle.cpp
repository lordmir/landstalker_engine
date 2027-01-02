// tests/combat/AiRoutineOracle.cpp: ported enemy AI routines (CB8), each named by --routines,
// against each release's own code, routine by routine, as tests/combat/AiOracle.cpp does Orc1's
// (CB6's harness: combat/AiRom.h runs DispatchEnemyAI with d1 = 0 and RunEnemyAI_B on the 68000
// interpreter, combat/AiEngine.h the engine's Lua bodies through script::ScriptHost::CallAi, on the
// same AiRam and stubs, and every run must leave the same log of stub calls and the same RAM). For
// each routine named:
// - the archive's body is stock, and its values are the ROM's (liblandstalker's read) and the stock
//   ones;
// - the types that run it (the archive's entities/enemy_ai.yaml: Golem2's are Golem 2 and Golem 3),
//   the case's sprite one of them, so the ROM's dispatch picks the routine by its type;
// - random states and runs (every facing, ring, AIState, the hurt bit, the airborne bits, the hurt
//   timer; the player's action word, whose attack number a Knight's guard reads, and the sprite's
//   CombatFlags, whose CF_INVINCIBLE a Knight's guard sets and clears; its BehavParam, which a
//   Lizard3's or Skeleton3's rush reads), the registers scrambled
//   every third case;
// - (CB8C) BehavCmd and the sprite's PrevAction too, the BehavParam word 0 now and then (a hopper's
//   roll; a ninja's stance and a bubble write PrevAction);
// - every AIState with every AnimPhase, the hurt bit set and clear;
// - aimed g_RNG: each roll's bound (the schema's max_roll, below and split, against their odds) and
//   either side of it, and a sweep of seeds; each aimed case, of up to 256 tried, one whose ROM run
//   turns on the roll (the neighbouring value's seed runs otherwise: the box passed, the bound
//   deciding), or failing that draws one and loads a behaviour the values name, or draws one (so
//   a bound one off in a body, Golem1's >= made >, fails even the quick corpus);
// - each state the routine sets aimed at, cases run on the ROM until one leaves the routine in it
//   (its coverage below doesn't rest on the generator's seed: --seed N changes it);
// - a fresh host for each of some cases (the bodies keep no state);
// - re-tuned values: random sets, and each value at its least and its most, the ROM's code patched by
//   liblandstalker's EncodeRom and the engine's body given them; ai_common re-tuned too;
// - what the runs reached: a hit, the AnimPhase count, $2B, each behaviour the routine's values name
//   loaded, the states the routine sets left (its table below), CF_INVINCIBLE written where the
//   routine writes it;
// - the cost of the engine's ticks.
//
// Usage: ai_routine_oracle_test [--quick] [--cases N] [--seed N] --routines R1,R2,... ARCHIVE.zip ROM.bin [...]
#include "AiEngine.h"
#include "AiRom.h"

#include "AssetSource.h"
#include "combat/ScreenShake.h"
#include "conditions/m68k/ConditionOracle.h"

#include <landstalker/enemy_ai/EnemyAi.h>
#include <landstalker/main/Rom.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    int failures = 0;
    uint64_t checks = 0;
    std::string current;
    uint32_t seed_mix = 0; // --seed: mixed into the generators' seeds

    void Check(bool ok, const std::string& what)
    {
        ++checks;
        if (!ok)
        {
            ++failures;
            if (failures < 40)
            {
                std::printf("FAIL %s: %s\n", current.c_str(), what.c_str());
            }
        }
    }

    // The states each routine's code sets (its AIState codes: the code's structure), which the runs
    // must leave; and whether it writes CF_INVINCIBLE (a guard). A routine not here is held to the
    // chase state only (a run counts a state it ends in, not one it started in).
    struct Expect
    {
        std::vector<uint8_t> states;
        bool invulnerable = false;
        bool hits = true; // (a bubble never strikes)
        // (CB9) AnimPhase changes and the chase state reached (a ghost generator only stands)
        bool phases = true;
        bool chase = true;
        // (CB9) The calls out of the bank its runs must reach (the stubs' log: "valid", "health",
        // "death", "status", "sound")
        std::vector<std::string> calls = {};
        // (CB10) Sets CF_INVINCIBLE and never clears it (a fireball)
        bool always_invulnerable = false;
        // (CB12A) Takes MakeCase's pose fields (Mir's and Zak's: AnimFlags, TileSource, AnimationIndex
        // and AnimationFrame, IF_NO_ROTATE, RenderFlags, RepeatPtr, now and then an ambusher's graphic)
        bool pose = false;
        // (CB12B) Clears CF_INVINCIBLE (its reset's bclr) and never sets it (Gola)
        bool only_clears_invulnerable = false;
        // (EB fix-up) Its B routine has no tick of its own (Ifrit's: reset, then the teleport), so a
        // $2B run at all counts as one (the others' need a tick more than the case's)
        bool b_without_tick = false;
    };
    const std::map<std::string, Expect>& Expected()
    {
        static const std::map<std::string, Expect> expected = {
            {"Giant1", {{0x20, 0x21, 0x22, 0x23, 0x24}}},
            {"Giant2", {{0x20, 0x21, 0x22, 0x23, 0x24}}},
            {"Giant3", {{0x20, 0x21, 0x22, 0x23, 0x24}}},
            {"Knight1", {{0x20, 0x21, 0x22, 0x23, 0x24}, true}},
            {"Knight2", {{0x20, 0x21, 0x22, 0x23, 0x24}, true}},
            {"Knight3", {{0x20, 0x21, 0x22, 0x23, 0x24}, true}},
            {"Golem1", {{0x22, 0x23}}},
            {"Golem2", {{0x22, 0x23}}},
            {"Orc2", {{0x20, 0x21, 0x22, 0x23, 0x24}}},
            {"Orc3", {{0x20, 0x21, 0x22, 0x23, 0x24}}},
            {"Lizard1", {{0x20, 0x21, 0x22, 0x23, 0x24}}},
            {"Lizard2", {{0x20, 0x21, 0x22, 0x23, 0x24}}},
            {"Lizard3", {{0x20, 0x21, 0x22, 0x23, 0x24}}},
            {"Skeleton1", {{0x20, 0x21, 0x22, 0x23, 0x24}}},
            {"Skeleton2", {{0x20, 0x21, 0x22, 0x23, 0x24}, true}},
            {"Skeleton3", {{0x20, 0x21, 0x22, 0x23, 0x24}, true}},
            {"Unicorn1", {{0x20, 0x21, 0x22, 0x23, 0x24}}},
            {"Unicorn2", {{0x20, 0x21, 0x22, 0x23, 0x24}}},
            {"Unicorn3", {{0x20, 0x21, 0x22, 0x23, 0x24}}},
            {"Ninja1", {{0x20, 0x21, 0x22, 0x23, 0x24}}},
            {"Bubble1", {{}, false, false}},
            {"Bubble2", {{}, false, false}},
            {"Bubble3", {{}, false, false}},
            {"Harpy1", {{0x20, 0x21, 0x22, 0x23, 0x24}}},
            {"Harpy2", {{0x20, 0x21, 0x22, 0x23, 0x24}}},
            {"Harpy3", {{0x20, 0x21, 0x22, 0x23, 0x24}}},
            // (CB9) The ambushers and the drainers (a mimic and Ghost1 never strike)
            {"Mushroom1", {{0x20, 0x21, 0x22, 0x23, 0x24}, false, true, true, true, {"valid"}}},
            {"Mushroom2", {{0x20, 0x21, 0x22, 0x23, 0x24}, false, true, true, true, {"valid", "status"}}},
            {"Mushroom3", {{0x20, 0x21, 0x22, 0x23, 0x24}, false, true, true, true, {"valid", "status"}}},
            {"Worm1", {{0x20, 0x21, 0x22, 0x23}, false, true, true, true, {"valid"}}},
            {"Worm2", {{0x20, 0x21, 0x22, 0x23}, false, true, true, true, {"valid", "status"}}},
            {"Worm3", {{0x20, 0x21, 0x22, 0x23}, false, true, true, true, {"valid", "status"}}},
            {"Mimic1", {{0x20, 0x21, 0x22, 0x23}, false, false, true, true, {"valid", "health", "death", "sound"}}},
            {"Mimic2", {{0x20, 0x21, 0x22, 0x23, 0x24}, false, false, true, true, {"valid", "health", "death", "sound"}}},
            {"Mimic3", {{0x20, 0x21, 0x22, 0x23, 0x24}, false, false, true, true, {"valid", "health", "death", "sound"}}},
            {"Ghost1", {{0x20, 0x21}, false, false, true, true, {"health", "death", "sound"}}},
            {"Ghost2", {{0x20, 0x21, 0x22}, false, true, true, true, {"health", "death", "sound"}}},
            {"Ghost3", {{0x20, 0x21, 0x22}, false, true, true, true, {"health", "death", "sound"}}},
            {"GhostGen", {{}, false, false, false, false}},
            {"Mummy1", {{0x20, 0x21, 0x22, 0x23, 0x24}, false, true, true, true, {"health", "death", "sound"}}},
            {"Mummy2", {{0x20, 0x21, 0x22, 0x23, 0x24}, false, true, true, true, {"health", "death", "sound"}}},
            {"Mummy3", {{0x21, 0x22, 0x23, 0x24}, false, true, true, true, {"health", "death", "sound"}}},
            // (CB10) The casters and the teleporters (a reaper never strikes: its fireball does)
            {"Spectre1", {{0x22, 0x23}, false, true, true, true, {"spawn", "sword", "palette", "valid", "hitbox"}}},
            {"Spectre2", {{0x22, 0x23}, false, true, true, true, {"spawn", "sword", "palette", "valid", "hitbox"}}},
            {"Spectre3", {{0x22, 0x23}, false, true, true, true, {"spawn", "sword", "palette", "valid", "hitbox"}}},
            {"Reaper1", {{0x20, 0x21, 0x22}, false, false, true, true, {"spawn", "sword", "palette", "valid", "hitbox"}}},
            {"Reaper2", {{0x20, 0x21, 0x22}, false, false, true, true, {"spawn", "sword", "palette", "valid", "hitbox"}}},
            {"Reaper3", {{0x20, 0x21, 0x22}, false, false, true, true, {"spawn", "sword", "palette", "valid", "hitbox"}}},
            {"Ninja2", {{0x20, 0x21, 0x22, 0x23, 0x24}, false, true, true, true, {"valid", "hitbox"}}},
            {"Ninja3", {{0x20, 0x21, 0x22, 0x23, 0x24}, false, true, true, true, {"valid", "hitbox"}}},
            {"SmallFireball", {{}, false, false, false, false, {}, true}},
            // (CB12A) The bosses: Miro (Nigel's too; its counts are AICounter's, its state $25
            // unreachable), Duke (a guard), Spinner (a guard: the ball and the claw; its swing's sound)
            {"Miro", {{0x20, 0x21, 0x22, 0x23, 0x24, 0x26}, false, true, false}},
            {"Duke", {{0x20, 0x21, 0x22, 0x23, 0x24}, true}},
            {"Spinner", {{0x20, 0x21, 0x22, 0x23, 0x24}, true, true, false, true, {"sound"}}},
            // (CB12A) Mir (a caster that never strikes: its fireball does; its counts are AICounter's)
            {"Mir", {{0x20}, false, false, false, true, {"spawn", "sword", "palette"}, false, true}},
            // (CB12A) Zak (the fly-up's and the dive's FallRate, Z and RepeatPtr; the boomerang's spawn;
            // the dive's CalcSpriteHitbox; the wing beats', the fall's, the landing's and the throw's sounds)
            {"Zak", {{0x20, 0x21, 0x22, 0x23, 0x24, 0x25}, false, true, true, true, {"spawn", "hitbox", "sound"}, false, true}},
            // (CB12B) The bosses: Ifrit (its own fireballs: no hit of its own; its teleport's box),
            // Nole (its axes, its teleport), the Stone Warrior's and Gold Warrior's (the shake, the
            // stun), Gola (its fireballs, the quake's swaps, shake and stun, its glows and CRAM writes)
            {"Ifrit", {{0x10, 0x21, 0x22, 0x23, 0x24}, true, false, false, true, {"spawn", "sword", "palette", "hitbox"}, false, false, false, true}},
            {"Nole", {{0x20, 0x23, 0x25}, true, true, true, true, {"spawn", "valid", "hitbox", "sound"}}},
            {"StoneWarrior", {{0x23, 0x24}, true, true, false, true, {"sound", "shake", "stun"}}},
            {"Gola", {{0x10, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27}, false, false, false, true,
                      {"spawn", "sword", "palette", "pal3", "cram", "shake", "stun", "swap", "hitbox", "sound"}, false, false, true}},
        };
        return expected;
    }

    // The ROM's side of a case
    class RomMemory : public ai_rom::Memory
    {
    public:
        RomMemory(ai_corpus::AiRam& ram, ai_corpus::Stubs& stubs) : ram(ram), stubs(stubs) {}
        uint8_t& Sprite(uint32_t offset) override
        {
            if (offset >= ram.spr.size())
            {
                throw std::runtime_error("the AI reaches sprite byte " + std::to_string(offset));
            }
            return ram.spr[offset];
        }
        uint16_t& Rng() override { return ram.rng; }
        uint8_t& HurtTimer() override { return ram.hurt; }
        uint8_t& PendingHit() override { return ram.pending; }
        void OnTick(uint32_t a5) override { stubs.OnTick(ram, a5); }
        void LoadBehaviour(uint32_t a5) override { stubs.LoadBehaviour(ram, a5); }
        // (CB9)
        uint8_t& PlayerAnimation() override { return ram.anim; }
        bool ValidatePosition(uint32_t a5) override { return stubs.ValidatePosition(ram, a5); }
        void RemoveHealth(uint32_t a5, uint16_t amount) override { stubs.RemoveHealth(ram, a5, amount); }
        void AddStatusEffect(uint8_t bit) override { stubs.AddStatusEffect(ram, bit); }
        void PlayerDeath() override { stubs.PlayerDeath(ram); }
        void Sound(uint16_t id) override { stubs.Sound(ram, id); }
        // (CB10)
        void CalcHitbox(uint32_t a1) override { stubs.CalcHitbox(ram, a1); }
        void InitSpawned(uint32_t a1, uint8_t type) override { stubs.InitSpawned(ram, a1, type); }
        void LoadSwordEffect(uint32_t a2, uint8_t item) override { stubs.LoadSwordEffect(ram, a2, item); }
        void LoadProjectilePalette(uint8_t entry) override { stubs.LoadProjectilePalette(ram, entry); }
        // (CB12B)
        void ScreenShake() override { stubs.ScreenShake(ram); }
        void PlaybackInput(uint8_t sequence) override { stubs.PlaybackInput(ram, sequence); }
        void TileSwap(uint8_t swap) override { stubs.TileSwap(ram, swap); }
        void LoadPal3Low() override { stubs.LoadPal3Low(ram); }
        void WriteCram(uint8_t entry, uint16_t colour) override { stubs.WriteCram(ram, entry, colour); }
        uint8_t& Playback(int byte) override { return ram.playback.at(static_cast<std::size_t>(byte)); }

    private:
        ai_corpus::AiRam& ram;
        ai_corpus::Stubs& stubs;
    };

    uint64_t rom_steps = 0;
    int rom_b_runs = 0; // (CB12B) the last RunRom's $2B runs (Cover's)

    ai_engine::Result RunRom(ai_rom::Runner& runner, const ai_corpus::Case& c)
    {
        ai_engine::Result result{c.ram, {}};
        ai_corpus::Stubs stubs;
        stubs.log = &result.log;
        RomMemory memory(result.ram, stubs);
        rom_b_runs = 0;
        stubs.b = [&](uint32_t a5) { ++rom_b_runs; runner.RunB(memory, a5); };
        for (int tick = 0; tick < c.ticks; ++tick)
        {
            if (tick > 0 && ai_corpus::ListEnds(result.ram)) // (CB10) as ai_engine::Run
            {
                break;
            }
            runner.RunA(memory, ai_corpus::SPRITE);
            rom_steps += runner.Steps();
            ai_corpus::BetweenTicks(result.ram);
        }
        return result;
    }

    std::string Show(const ai_engine::Result& result)
    {
        std::string text;
        for (const std::string& line : result.log)
        {
            text += "\n      " + line;
        }
        char tail[200];
        std::snprintf(tail, sizeof(tail), "\n      ram %08X rng %04X pending %02X state %02X phase %02X action %04X combat %02X",
                      result.ram.Hash(), result.ram.rng, result.ram.pending, result.ram.spr[ai_corpus::SPRITE + ai_corpus::off::AI_STATE],
                      result.ram.spr[ai_corpus::SPRITE + ai_corpus::off::ANIM_PHASE], result.ram.W(ai_corpus::SPRITE + ai_corpus::off::QUEUED),
                      result.ram.spr[ai_corpus::SPRITE + ai_corpus::off::COMBAT]);
        return text + tail;
    }

    struct Coverage
    {
        uint64_t hits = 0, swings = 0, b_runs = 0, invulnerable_set = 0, invulnerable_cleared = 0;
        std::map<uint16_t, uint64_t> loads;
        std::map<uint8_t, uint64_t> states;
        std::map<std::string, uint64_t> calls; // (CB9) the stubs' "valid", "health", "death", "status", "sound"
    } coverage;

    void Cover(const std::string& routine, const ai_corpus::Case& c, const ai_engine::Result& rom)
    {
        coverage.hits += rom.ram.pending != 0 && c.ram.pending == 0;
        const uint32_t s = ai_corpus::SPRITE;
        coverage.swings += rom.ram.spr[s + ai_corpus::off::ANIM_PHASE] != c.ram.spr[s + ai_corpus::off::ANIM_PHASE];
        const bool was = c.ram.spr[s + ai_corpus::off::COMBAT] & 0x01;
        const bool is = rom.ram.spr[s + ai_corpus::off::COMBAT] & 0x01;
        coverage.invulnerable_set += !was && is;
        coverage.invulnerable_cleared += was && !is;
        for (const std::string& line : rom.log)
        {
            if (line.rfind("load ", 0) == 0)
            {
                ++coverage.loads[static_cast<uint16_t>(std::stoi(line.substr(7)))];
            }
            for (const char* call : {"valid", "health", "death", "status", "sound", /* (CB10) */ "spawn", "sword", "palette", "hitbox",
                                     /* (CB12B) */ "shake", "stun", "swap", "pal3", "cram"})
            {
                if (line.rfind(std::string(call) + " ", 0) == 0)
                {
                    ++coverage.calls[call];
                }
            }
        }
        const int ticks = static_cast<int>(std::count_if(rom.log.begin(), rom.log.end(), [](const std::string& l) { return l.rfind("tick", 0) == 0; }));
        // (CB12B) or, for a B routine with no tick of its own (Ifrit's: reset, then the teleport: no
        // tick line), a $2B run at all
        const auto expect = Expected().find(routine);
        const bool b_without_tick = expect != Expected().end() && expect->second.b_without_tick;
        coverage.b_runs += ticks > c.ticks + 1 || (b_without_tick && rom_b_runs > 0);
        if (rom.ram.spr[s + ai_corpus::off::AI_STATE] != c.ram.spr[s + ai_corpus::off::AI_STATE])
        {
            ++coverage.states[rom.ram.spr[s + ai_corpus::off::AI_STATE]];
        }
    }

    void Compare(ai_rom::Runner& runner, script::ScriptHost& host, const std::string& routine, const ai_corpus::Case& c,
                 const std::string& what)
    {
        ai_engine::Result rom;
        try
        {
            rom = RunRom(runner, c);
        }
        catch (const std::exception& e)
        {
            Check(false, routine + " " + what + ": the ROM's run: " + e.what());
            return;
        }
        Cover(routine, c, rom);
        const ai_engine::Result engine = ai_engine::Run(host, c, routine);
        Check(rom.log == engine.log && rom.ram == engine.ram, routine + " " + what + ":\n    ROM:" + Show(rom) + "\n    engine:" + Show(engine));
    }

    // A case for routine: the corpus's, the sprite one of the routine's types; the player's action
    // word (its attack number half the time: a Knight's guard reads it), previous action and facing
    // (RotationAndSize); the sprite's CombatFlags
    // (CB9) Whether the routine being checked takes the point-blank share of cases (MakeCase): the
    // routines with calls out of the bank to reach (Expect::calls), set by RunRoutine
    bool point_blank_cases = false;
    // (CB9) MakeCase's own generator (the draws CB9 added), seeded by RunRoutine for each routine and
    // release, so a routine's cases are the same whichever routines ran before it
    std::mt19937 extra(0xCB9);
    // (CB10) Whether the routine being checked takes MakeCase's spawn fields: the routines whose
    // calls out of the bank include CalcSpriteHitbox (the teleporters and casters), set by RunRoutine
    bool spawn_cases = false;
    // (CB12A) Whether the routine being checked takes MakeCase's pose fields (Expect::pose), set by RunRoutine
    bool pose_cases = false;
    // (CB12B) Whether the routine being checked takes MakeCase's boss fields: the routines that stun
    // (Expect::calls has "stun"), set by RunRoutine
    bool boss_cases = false;
    std::vector<uint8_t> boss_states; // (CB12B) the routine's own states (Expect::states)

    // The library with the kit's body and the routine's alone (the cases call no other)
    std::shared_ptr<script::ScriptLibrary> Only(std::shared_ptr<script::ScriptLibrary> library, const std::string& routine)
    {
        std::erase_if(library->ai_bodies, [&](const script::ScriptLibrary::AiBody& b) { return b.name != "ai_common" && b.name != routine; });
        return library;
    }

    ai_corpus::Case MakeCase(std::mt19937& rng, const std::vector<uint16_t>& types, uint8_t state, int anim_phase = -1)
    {
        ai_corpus::Case c = ai_corpus::RandomCase(rng, state, anim_phase);
        c.ram.SetW(ai_corpus::SPRITE + ai_corpus::off::DIALOGUE, types[rng() % types.size()]);
        const uint16_t attack = rng() % 2 ? static_cast<uint16_t>((rng() % 8) << 8) : 0;
        c.ram.SetW(ai_corpus::off::QUEUED, static_cast<uint16_t>(attack | (rng() & 0xF8FF)));
        c.ram.SetW(ai_corpus::off::PREV_ACTION, static_cast<uint16_t>(rng()));
        c.ram.spr[ai_corpus::off::ROT] = static_cast<uint8_t>(rng());
        c.ram.spr[ai_corpus::SPRITE + ai_corpus::off::COMBAT] = static_cast<uint8_t>(rng());
        c.ram.spr[ai_corpus::SPRITE + ai_corpus::off::BEHAV_PARAM] = static_cast<uint8_t>(rng() % 0x30); // a rush's count left
        // BehavCmd (its script's command: a hopper rolls only with the word 0), now and then the word
        // 0; the sprite's PrevAction (a ninja's stance and a bubble write it)
        c.ram.spr[ai_corpus::SPRITE + ai_corpus::off::BEHAV_CMD] = static_cast<uint8_t>(rng() % 3 == 0 ? rng() : 0);
        if (rng() % 4 == 0)
        {
            c.ram.SetW(ai_corpus::SPRITE + ai_corpus::off::BEHAV_PARAM, 0);
        }
        c.ram.SetW(ai_corpus::SPRITE + ai_corpus::off::PREV_ACTION, static_cast<uint16_t>(rng()));
        // (CB9) From a generator of their own (the draws above unchanged): the player's health (now
        // and then a drain's worth or less, a death), g_PlayerAnimation (now and then a collapse), the
        // sprite's Height, AnimCtrl (AC_FRAME_DIRTY), AICounter (a drain's count), the cell bytes
        const auto pick = [](uint32_t n) { return static_cast<int>(extra() % n); };
        c.ram.SetW(ai_corpus::off::HEALTH, static_cast<uint16_t>(pick(4) == 0 ? pick(0x120) : pick(0x1000)));
        c.ram.anim = static_cast<uint8_t>(pick(8) == 0 ? 1 + pick(3) : 0);
        c.ram.spr[ai_corpus::SPRITE + ai_corpus::off::HEIGHT] = static_cast<uint8_t>(pick(0x40));
        c.ram.spr[ai_corpus::SPRITE + ai_corpus::off::ANIM_CTRL] = static_cast<uint8_t>(extra());
        c.ram.spr[ai_corpus::SPRITE + ai_corpus::off::AI_COUNTER] = static_cast<uint8_t>(pick(3) == 0 ? 0 : extra());
        c.ram.spr[ai_corpus::SPRITE + ai_corpus::off::X] = static_cast<uint8_t>(pick(0x40));
        c.ram.spr[ai_corpus::SPRITE + ai_corpus::off::Y] = static_cast<uint8_t>(pick(0x40));
        // (CB10) From a generator of its own: the spawn slots (Sprite2 on: occupied, the table's
        // $FFFF end at one, none at all now and then, a hidden $7F7F slot FindFreeSpriteSlot takes),
        // the sprite's SubX and SubY, FloorHeight, FallRate, SpriteGraphic and RotationAndSize's size;
        // seeded by the case so far (a case is the same whichever routines and releases run), and
        // only for the teleporters and casters (spawn_cases), so the other routines' cases are as
        // they were
        if (spawn_cases)
        {
            std::mt19937 more(c.ram.Hash() ^ 0xCB10u);
            const auto roll = [&more](uint32_t n) { return static_cast<int>(more() % n); };
            const int end = 2 + roll(17); // 18: every slot taken
            for (int slot = 2; slot <= 16; ++slot)
            {
                const uint32_t at = static_cast<uint32_t>(slot) * ai_corpus::SPRITE;
                if (slot == end)
                {
                    c.ram.SetW(at, 0xFFFF);
                    break;
                }
                const bool hidden = roll(6) == 0;
                c.ram.SetW(at, hidden ? 0x7F7F : static_cast<uint16_t>(0x0101 + roll(0x3F3F)));
                c.ram.spr[at + ai_corpus::off::STATE_FLAGS] = static_cast<uint8_t>(roll(0x100) | (hidden && roll(2) ? 0x01 : 0x00));
                if (hidden && (c.ram.spr[at + ai_corpus::off::STATE_FLAGS] & 0x01) == 0)
                {
                    c.ram.spr[at + ai_corpus::off::STATE_FLAGS] = 0x02;
                }
            }
            const uint32_t s = ai_corpus::SPRITE;
            c.ram.spr[s + ai_corpus::off::SUB_X] = static_cast<uint8_t>(roll(0x10));
            c.ram.spr[s + ai_corpus::off::SUB_X + 1] = static_cast<uint8_t>(roll(0x10));
            c.ram.spr[s + ai_corpus::off::FLOOR] = static_cast<uint8_t>(roll(0x40));
            c.ram.spr[s + ai_corpus::off::FALL_RATE] = static_cast<uint8_t>(roll(0x100));
            c.ram.spr[s + ai_corpus::off::GRAPHIC] = static_cast<uint8_t>(roll(8) == 0 ? 0x1C : roll(0x40));
            c.ram.spr[s + ai_corpus::off::ROT] = static_cast<uint8_t>((c.ram.spr[s + ai_corpus::off::ROT] & 0xC1) | (roll(0x20) << 1));
        }
        // (CB12A) From a generator of its own, seeded by the case so far, only for pose_cases: AnimFlags
        // (now and then 3, the second bank's offset, or with AF_SINGLE_ORIENT), TileSource's high byte,
        // AnimationIndex, AnimationFrame, IF_NO_ROTATE, RenderFlags, RepeatPtr's high word, and now and
        // then a mimic's or a mushroom's graphic (SetSpriteRotationAnimFlags' ambush pose)
        if (pose_cases)
        {
            std::mt19937 more(c.ram.Hash() ^ 0xCB12Au);
            const auto roll = [&more](uint32_t n) { return static_cast<int>(more() % n); };
            const uint32_t s = ai_corpus::SPRITE;
            const int flags = roll(4);
            c.ram.spr[s + ai_corpus::off::ANIM_FLAGS] = static_cast<uint8_t>(flags == 0 ? 3 : flags == 1 ? (0x10 | roll(0x100)) : roll(0x100));
            c.ram.spr[s + ai_corpus::off::TILE_SOURCE] = static_cast<uint8_t>(roll(0x100));
            c.ram.SetW(s + ai_corpus::off::ANIMATION, static_cast<uint16_t>(roll(0x20)));
            c.ram.SetW(s + ai_corpus::off::ANIMATION_FRAME, static_cast<uint16_t>(roll(0x20)));
            c.ram.spr[s + ai_corpus::off::INTERACT] = static_cast<uint8_t>((c.ram.spr[s + ai_corpus::off::INTERACT] & ~0x01) | roll(2));
            c.ram.spr[s + ai_corpus::off::RENDER_FLAGS] = static_cast<uint8_t>(roll(0x100));
            c.ram.SetW(s + ai_corpus::off::REPEAT_PTR, static_cast<uint16_t>(roll(0x10000)));
            if (roll(10) == 0)
            {
                c.ram.spr[s + ai_corpus::off::GRAPHIC] = static_cast<uint8_t>(roll(2) ? 0x1B : 0x1C);
            }
        }
        // (CB12B) From a generator of its own, seeded by the case so far, only for boss_cases:
        // g_ControllerPlayback (half the time 0: Gola's dive or reset), the player on the floor half
        // the time (Player_Z's low byte FloorHeight: the stun's test), TileSource's high byte (Gola's
        // TS_HFLIP)
        if (boss_cases)
        {
            std::mt19937 more(c.ram.Hash() ^ 0xCB12Bu);
            const auto roll = [&more](uint32_t n) { return static_cast<int>(more() % n); };
            if (roll(2) == 0)
            {
                c.ram.playback = {static_cast<uint8_t>(roll(0x100)), static_cast<uint8_t>(roll(0x100))};
            }
            if (roll(2) == 0)
            {
                c.ram.spr[ai_corpus::off::FLOOR] = c.ram.spr[ai_corpus::off::Z + 1];
            }
            c.ram.spr[ai_corpus::SPRITE + ai_corpus::off::TILE_SOURCE] = static_cast<uint8_t>(roll(0x100));
            // A quarter of them in one of the routine's own states (Gola's dive, $26, and triple, $27,
            // which ai_corpus::States() hasn't)
            if (!boss_states.empty() && roll(4) == 0)
            {
                c.ram.spr[ai_corpus::SPRITE + ai_corpus::off::AI_STATE] = boss_states[static_cast<std::size_t>(roll(static_cast<uint32_t>(boss_states.size())))];
            }
        }
        // A quarter of the cases close: half point-blank (a grab's and a drain's boxes, $10 or less),
        // half within $40 (a band ahead: a mushroom's wait, $30-$38 in front), the top now and then
        // just above the player's (a mimic's leap: its top's reach over theirs): only for the
        // routines with calls to reach (point_blank_cases), from a generator seeded by the case so
        // far, so the other routines' cases are as they were
        if (point_blank_cases)
        {
            std::mt19937 near(c.ram.Hash() ^ 0xCB9Bu);
            const auto roll = [&near](uint32_t n) { return static_cast<int>(near() % n); };
            if (roll(4) == 0)
            {
                const uint32_t s = ai_corpus::SPRITE;
                const int reach = roll(2) == 0 ? 0x10 : 0x40;
                c.ram.SetW(s + ai_corpus::off::CX, static_cast<uint16_t>(c.ram.W(ai_corpus::off::CX) + roll(2 * reach + 1) - reach));
                c.ram.SetW(s + ai_corpus::off::CY, static_cast<uint16_t>(c.ram.W(ai_corpus::off::CY) + roll(2 * reach + 1) - reach));
                if (roll(2) == 0)
                {
                    c.ram.SetW(s + ai_corpus::off::HZE, static_cast<uint16_t>(c.ram.W(ai_corpus::off::HZE) + roll(0x40)));
                }
            }
        }
        return c;
    }

    ai_engine::Params Retune(const std::string& module, std::mt19937& rng, int index = -1, bool low = false)
    {
        ai_engine::Params params;
        const std::vector<Landstalker::EnemyAi::Value> schema = Landstalker::EnemyAi::Schema(module);
        const ai_engine::Params stock = Landstalker::EnemyAi::StockParams(module);
        for (std::size_t i = 0; i < schema.size(); ++i)
        {
            const Landstalker::EnemyAi::Value& value = schema[i];
            int64_t v = stock[i].second;
            if (index < 0)
            {
                const int64_t span = value.max - value.min;
                if (rng() % 4 == 0)
                {
                    v = value.min + static_cast<int64_t>(rng() % static_cast<uint64_t>(span + 1));
                }
                else
                {
                    v = std::clamp<int64_t>(v + static_cast<int64_t>(rng() % 33) - 16, value.min, value.max);
                }
            }
            else if (static_cast<int>(i) == index)
            {
                v = low ? value.min : value.max;
            }
            params.emplace_back(value.name, v);
        }
        return params;
    }

    std::vector<uint8_t> Patched(const std::vector<uint8_t>& rom, const std::string& module, const ai_engine::Params& params)
    {
        std::vector<uint8_t> bytes = rom;
        const Landstalker::Rom lib_rom(rom);
        for (const auto& [address, data] : Landstalker::EnemyAi::EncodeRom(lib_rom, module, params))
        {
            std::copy(data.begin(), data.end(), bytes.begin() + address);
        }
        return bytes;
    }

    int64_t ValueOf(const ai_engine::Params& params, const std::string& name)
    {
        for (const auto& [key, value] : params)
        {
            if (key == name)
            {
                return value;
            }
        }
        return -1;
    }

    // The routine's rolls: each bound (a max_roll, below or split) against its odds, from the schema
    std::vector<std::pair<uint16_t, uint16_t>> Rolls(const std::string& routine)
    {
        const ai_engine::Params stock = Landstalker::EnemyAi::StockParams(routine);
        std::vector<std::pair<uint16_t, uint16_t>> rolls;
        for (const auto& [name, value] : stock)
        {
            const std::size_t dot = name.rfind('.');
            const std::string leaf = name.substr(dot + 1);
            const auto ends = [&](const std::string& tail)
            { return leaf.size() > tail.size() && leaf.compare(leaf.size() - tail.size(), tail.size(), tail) == 0; };
            // (and a <what>_below or <what>_max: a unicorn's charge_max, a bubble's move_below)
            if (dot == std::string::npos || (leaf != "max_roll" && leaf != "below" && leaf != "split" && !ends("_below") && !ends("_max")))
            {
                continue;
            }
            const int64_t odds = ValueOf(stock, name.substr(0, dot) + ".odds");
            if (odds <= 0)
            {
                continue;
            }
            // (with the low byte's wraps: a bubble's cmpi.b of its roll)
            for (int64_t wrap = 0; wrap < odds; wrap += 0x100)
            {
                for (int64_t t = value + wrap - 1; t <= value + wrap + 1; ++t)
                {
                    if (t >= 0 && t < odds)
                    {
                        rolls.emplace_back(static_cast<uint16_t>(odds), static_cast<uint16_t>(t));
                    }
                }
                if (value >= 0x100)
                {
                    break;
                }
            }
        }
        return rolls;
    }

    void RunRoutine(const std::string& routine, const std::vector<uint16_t>& types, const std::vector<uint8_t>& rom,
                    ai_rom::Runner& runner, script::ScriptHost& host, const std::shared_ptr<const script::ScriptLibrary>& scripts, int cases,
                    bool quick)
    {
        const auto log = [](const std::string& message) { std::printf("  host: %s\n", message.c_str()); };
        const auto& states = ai_corpus::States();
        std::mt19937 rng((0xC8B + static_cast<uint32_t>(rom.size()) + static_cast<uint32_t>(std::hash<std::string>{}(routine) & 0xFFFF)) ^ seed_mix);
        {
            const auto expected = Expected().find(routine);
            point_blank_cases = expected != Expected().end() && !expected->second.calls.empty();
            extra.seed((0xCB9 + static_cast<uint32_t>(rom.size()) + static_cast<uint32_t>(std::hash<std::string>{}(routine) & 0xFFFF)) ^ seed_mix);
            spawn_cases = expected != Expected().end() &&
                          std::find(expected->second.calls.begin(), expected->second.calls.end(), "hitbox") != expected->second.calls.end();
            // (CB12A) and the spawners with no hitbox call (Mir); the pose fields
            spawn_cases = spawn_cases || (expected != Expected().end() &&
                                          std::find(expected->second.calls.begin(), expected->second.calls.end(), "spawn") != expected->second.calls.end());
            pose_cases = expected != Expected().end() && expected->second.pose;
            boss_cases = expected != Expected().end() &&
                         std::find(expected->second.calls.begin(), expected->second.calls.end(), "stun") != expected->second.calls.end();
            boss_states = boss_cases ? expected->second.states : std::vector<uint8_t>{};
        }
        const uint64_t before = checks;
        const int failed_before = failures;
        for (int i = 0; i < cases; ++i)
        {
            const ai_corpus::Case c = MakeCase(rng, types, states[rng() % states.size()]);
            const bool scramble = i % 3 == 0;
            for (int r = 0; r < 8; ++r)
            {
                runner.d_in[static_cast<std::size_t>(r)] = scramble ? static_cast<uint32_t>(rng()) : 0;
                runner.a_in[static_cast<std::size_t>(r)] = scramble ? static_cast<uint32_t>(rng()) : 0;
            }
            Compare(runner, host, routine, c, "random case " + std::to_string(i));
        }
        runner.d_in = {};
        runner.a_in = {};
        for (const uint8_t state : states)
        {
            for (int phase = 0; phase < 256; phase += quick ? 15 : 1)
            {
                ai_corpus::Case c = MakeCase(rng, types, state, phase);
                c.ram.spr[ai_corpus::SPRITE + ai_corpus::off::INTERACT] &= 0xFD;
                Compare(runner, host, routine, c, "state " + std::to_string(state) + " phase " + std::to_string(phase));
                c.ram.spr[ai_corpus::SPRITE + ai_corpus::off::INTERACT] |= 0x02;
                Compare(runner, host, routine, c, "state " + std::to_string(state) + " phase " + std::to_string(phase) + " hurt");
            }
        }
        // Each aimed case the first of a few with its seed whose ROM run loads a behaviour the routine's
        // values name, if one does: the roll taken with the player in its box
        std::set<int64_t> named;
        for (const auto& [name, value] : Landstalker::EnemyAi::StockParams(routine))
        {
            if (name.size() >= 9 && name.compare(name.size() - 9, 9, "behaviour") == 0)
            {
                named.insert(value);
            }
        }
        // 3: the ROM's run turns on the roll (a seed giving the neighbouring value runs otherwise: the
        // roll is reached, its box passed, and its bound decides); 2: it draws a roll and loads a
        // named behaviour; 1: it draws one; 0: neither
        const auto aim = [&](const ai_corpus::Case& c, const std::vector<uint16_t>& neighbour) {
            const ai_engine::Result run = RunRom(runner, c);
            if (run.ram.rng == c.ram.rng)
            {
                return 0;
            }
            if (!neighbour.empty())
            {
                ai_corpus::Case other = c;
                other.ram.rng = neighbour[0];
                const ai_engine::Result moved = RunRom(runner, other);
                if (moved.log != run.log || moved.ram.spr != run.ram.spr)
                {
                    return 3;
                }
            }
            for (const std::string& line : run.log)
            {
                if (line.rfind("load ", 0) == 0 && named.count(std::stoi(line.substr(7))))
                {
                    return 2;
                }
            }
            return 1;
        };
        std::vector<std::vector<uint16_t>> aimed_seeds;
        for (const auto& [range, target] : Rolls(routine))
        {
            const std::vector<uint16_t> seeds = ai_corpus::AimedSeeds(range, target);
            if (!seeds.empty())
            {
                aimed_seeds.push_back(seeds);
            }
            const std::vector<uint16_t> neighbour =
                ai_corpus::AimedSeeds(range, static_cast<uint16_t>(target + 1 < range ? target + 1 : target - 1));
            for (int i = 0; i < (quick ? 40 : 400) && !seeds.empty(); ++i)
            {
                ai_corpus::Case c;
                std::optional<ai_corpus::Case> best;
                int best_aim = 0;
                // (a roll behind a narrow box, Golem1's approach band 8 wide: enough tries that a
                // case turning on it is found, whatever the seed)
                for (int tries = 0; tries < 256 && best_aim < 3; ++tries)
                {
                    // (half in the chase's state, half in any: a stare-down's roll, an idle bubble's)
                    c = MakeCase(rng, types, i % 2 ? states[rng() % states.size()] : 0x10);
                    c.ram.hurt = 0;
                    c.ram.rng = seeds[rng() % seeds.size()];
                    const int aimed = aim(c, neighbour);
                    if (aimed > best_aim)
                    {
                        best = c;
                        best_aim = aimed;
                    }
                }
                Compare(runner, host, routine, best ? *best : c, "aimed " + std::to_string(target) + "/" + std::to_string(range));
            }
        }
        // Each state the routine sets: cases (from the chase, or any state; g_RNG at one of its rolls'
        // bounds half the time, any value otherwise) run on the ROM until one leaves the routine in it,
        // compared (and every 50th on the way), so the coverage below holds whatever the seed
        if (const auto expected = Expected().find(routine); expected != Expected().end())
        {
            const uint32_t at = ai_corpus::SPRITE + ai_corpus::off::AI_STATE;
            for (const uint8_t state : expected->second.states)
            {
                for (int i = 0; i < (quick ? 20000 : 40000) && coverage.states[state] == 0; ++i)
                {
                    ai_corpus::Case c = MakeCase(rng, types, i % 3 ? 0x10 : states[rng() % states.size()]);
                    c.ram.hurt = 0;
                    if (i % 2 == 0 && !aimed_seeds.empty())
                    {
                        const auto& seeds = aimed_seeds[rng() % aimed_seeds.size()];
                        c.ram.rng = seeds[rng() % seeds.size()];
                    }
                    else
                    {
                        c.ram.rng = static_cast<uint16_t>(rng());
                    }
                    const ai_engine::Result run = RunRom(runner, c);
                    if ((run.ram.spr[at] == state && c.ram.spr[at] != state) || i % 50 == 0)
                    {
                        Compare(runner, host, routine, c, "aimed at state " + std::to_string(state) + ", case " + std::to_string(i));
                    }
                }
            }
        }
        // (CB9) Each call out of the bank the routine makes (Expect::calls) aimed at: point-blank cases
        // in each of its states, every AnimPhase in turn (a breath's status lands on one count),
        // run on the ROM until one reaches the call, compared
        if (const auto expected = Expected().find(routine); expected != Expected().end())
        {
            for (const std::string& call : expected->second.calls)
            {
                for (int round = 0; round < (quick ? 40 : 80) && coverage.calls[call] == 0; ++round)
                {
                    for (const uint8_t state : expected->second.states)
                    {
                        for (int phase = round % 3; phase < 256 && coverage.calls[call] == 0; phase += quick ? 3 : 1)
                        {
                            ai_corpus::Case c = MakeCase(rng, types, state, phase);
                            const uint32_t sp = ai_corpus::SPRITE;
                            c.ram.SetW(sp + ai_corpus::off::CX, static_cast<uint16_t>(c.ram.W(ai_corpus::off::CX) + static_cast<int>(rng() % 9) - 4));
                            c.ram.SetW(sp + ai_corpus::off::CY, static_cast<uint16_t>(c.ram.W(ai_corpus::off::CY) + static_cast<int>(rng() % 9) - 4));
                            c.ram.spr[sp + ai_corpus::off::INTERACT] &= 0xFD;
                            c.ram.hurt = 0;
                            const ai_engine::Result run = RunRom(runner, c);
                            if (std::any_of(run.log.begin(), run.log.end(), [&](const std::string& l) { return l.rfind(call + " ", 0) == 0; }))
                            {
                                Compare(runner, host, routine, c, "aimed at " + call + ", state " + std::to_string(state) + " phase " + std::to_string(phase));
                            }
                        }
                    }
                }
            }
        }
        for (uint32_t seed = 0; seed < 0x10000; seed += quick ? 997 : 7)
        {
            ai_corpus::Case c = MakeCase(rng, types, 0x10);
            c.ram.hurt = 0;
            c.ram.rng = static_cast<uint16_t>(seed);
            Compare(runner, host, routine, c, "seed " + std::to_string(seed));
        }
        const auto alone = Only(std::make_shared<script::ScriptLibrary>(*scripts), routine);
        for (int i = 0; i < (quick ? 30 : 300); ++i)
        {
            const ai_corpus::Case c = MakeCase(rng, types, states[rng() % states.size()]);
            const ai_engine::Result kept = ai_engine::Run(host, c, routine);
            script::ScriptHost fresh(alone, log);
            const ai_engine::Result made = ai_engine::Run(fresh, c, routine);
            Check(kept.log == made.log && kept.ram == made.ram, routine + " fresh host, case " + std::to_string(i));
        }
        std::vector<std::pair<std::string, ai_engine::Params>> tunings;
        for (int i = 0; i < (quick ? 4 : 40); ++i)
        {
            tunings.emplace_back("random tuning " + std::to_string(i), Retune(routine, rng));
        }
        const std::vector<Landstalker::EnemyAi::Value> schema = Landstalker::EnemyAi::Schema(routine);
        for (std::size_t v = 0; v < schema.size(); ++v)
        {
            tunings.emplace_back(schema[v].name + " least", Retune(routine, rng, static_cast<int>(v), true));
            tunings.emplace_back(schema[v].name + " most", Retune(routine, rng, static_cast<int>(v), false));
        }
        for (const auto& [name, params] : tunings)
        {
            const std::vector<uint8_t> patched = Patched(rom, routine, params);
            ai_rom::Runner tuned_runner(patched);
            script::ScriptHost tuned_host(Only(ai_engine::MakeLibrary({{routine, params}}), routine), log);
            for (int i = 0; i < (quick ? 20 : 200); ++i)
            {
                const ai_corpus::Case c = MakeCase(rng, types, states[rng() % states.size()]);
                Compare(tuned_runner, tuned_host, routine, c, name + " case " + std::to_string(i));
            }
        }
        for (int i = 0; i < 4; ++i)
        {
            const ai_engine::Params params = Retune("ai_common", rng, i % 2, i >= 2);
            const std::vector<uint8_t> patched = Patched(rom, "ai_common", params);
            ai_rom::Runner tuned_runner(patched);
            script::ScriptHost tuned_host(Only(ai_engine::MakeLibrary({{"ai_common", params}}), routine), log);
            for (int k = 0; k < (quick ? 30 : 300); ++k)
            {
                const ai_corpus::Case c = MakeCase(rng, types, states[rng() % states.size()]);
                Compare(tuned_runner, tuned_host, routine, c, "ai_common tuning " + std::to_string(i));
            }
        }
        // The cost: the engine's ticks over a corpus of the routine's cases
        {
            std::mt19937 corpus_rng(0xC0B8);
            std::vector<ai_corpus::Case> corpus;
            int ticks = 0;
            for (int i = 0; i < 2000; ++i)
            {
                corpus.push_back(MakeCase(corpus_rng, types, states[static_cast<std::size_t>(i) % states.size()], i % 256));
                ticks += corpus.back().ticks;
            }
            const auto start = std::chrono::steady_clock::now();
            for (const ai_corpus::Case& c : corpus)
            {
                ai_engine::Run(host, c, routine);
            }
            const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count();
            rom_steps = 0;
            for (const ai_corpus::Case& c : corpus)
            {
                RunRom(runner, c);
            }
            std::printf("  %s: %d ticks, %.0f ns a tick (the game's code: %.1f 68000 instructions a tick, the stubs' callbacks inside)\n",
                        routine.c_str(), ticks, ns / ticks, static_cast<double>(rom_steps) / ticks);
        }
        {
            std::string loads, left;
            for (const auto& [index, n] : coverage.loads)
            {
                loads += " " + std::to_string(index) + ":" + std::to_string(n);
            }
            for (const auto& [state, n] : coverage.states)
            {
                char text[32];
                std::snprintf(text, sizeof(text), " %02X:%llu", state, static_cast<unsigned long long>(n));
                left += text;
            }
            std::printf("  %s reached: %llu hits, %llu AnimPhase changes, %llu runs with $2B, CF_INVINCIBLE set %llu cleared %llu; "
                        "loads%s; states left%s\n",
                        routine.c_str(), static_cast<unsigned long long>(coverage.hits), static_cast<unsigned long long>(coverage.swings),
                        static_cast<unsigned long long>(coverage.b_runs), static_cast<unsigned long long>(coverage.invulnerable_set),
                        static_cast<unsigned long long>(coverage.invulnerable_cleared), loads.c_str(), left.c_str());
            const auto expect = Expected().find(routine);
            Check((coverage.hits > 0 || (expect != Expected().end() && !expect->second.hits)) &&
                      (coverage.swings > 0 || (expect != Expected().end() && !expect->second.phases)) && coverage.b_runs > 0,
                  routine + ": the runs reach a hit, AnimPhase and $2B");
            for (const auto& [name, value] : Landstalker::EnemyAi::StockParams(routine))
            {
                if (name.size() >= 9 && name.compare(name.size() - 9, 9, "behaviour") == 0)
                {
                    Check(coverage.loads[static_cast<uint16_t>(value)] > 0, routine + ": the runs load " + name + " (" + std::to_string(value) + ")");
                }
            }
            std::vector<uint8_t> want = {0x10}; // (a run that ends in a state it didn't start in: 0 is no routine's)
            const auto expected = Expected().find(routine);
            if (expected != Expected().end() && !expected->second.chase)
            {
                want.clear();
            }
            if (expected != Expected().end())
            {
                want.insert(want.end(), expected->second.states.begin(), expected->second.states.end());
                if (expected->second.always_invulnerable)
                {
                    Check(coverage.invulnerable_set > 0 && coverage.invulnerable_cleared == 0, routine + ": the runs set CF_INVINCIBLE, none clears it");
                }
                else if (expected->second.invulnerable)
                {
                    Check(coverage.invulnerable_set > 0 && coverage.invulnerable_cleared > 0, routine + ": the runs set and clear CF_INVINCIBLE");
                }
                else if (expected->second.only_clears_invulnerable)
                {
                    // (CB12B) Gola's reset: bclr #CF_INVINCIBLE, and no set
                    Check(coverage.invulnerable_set == 0 && coverage.invulnerable_cleared > 0, routine + ": the runs clear CF_INVINCIBLE, none sets it");
                }
                else if (expected->second.pose)
                {
                    // (CB12A) SetSpriteRotationAnimFlags' ambush pose (a mimic's or a mushroom's graphic,
                    // which the pose cases give now and then) writes CombatFlags $40: a clear, never a set
                    Check(coverage.invulnerable_set == 0, routine + ": no run sets CF_INVINCIBLE");
                }
                else
                {
                    Check(coverage.invulnerable_set == 0 && coverage.invulnerable_cleared == 0, routine + ": no run writes CF_INVINCIBLE");
                }
            }
            for (const uint8_t state : want)
            {
                Check(coverage.states[state] > 0, routine + ": a run leaves state " + std::to_string(state));
            }
            std::string calls;
            for (const auto& [call, n] : coverage.calls)
            {
                calls += " " + call + ":" + std::to_string(n);
            }
            std::printf("  %s's calls out of the bank:%s\n", routine.c_str(), calls.c_str());
            if (expected != Expected().end())
            {
                for (const std::string& call : expected->second.calls)
                {
                    Check(coverage.calls[call] > 0, routine + ": the runs reach " + call);
                }
            }
        }
        coverage = {};
        std::printf("  %s: %llu checks, %d failed\n", routine.c_str(), static_cast<unsigned long long>(checks - before), failures - failed_before);
    }

    void RunRelease(const std::string& archive, const std::string& rom_path, const std::vector<std::string>& routines, int cases, bool quick)
    {
        current = rom_path;
        const auto assets = OpenAssetSource(archive);
        const auto scripts = assets->GetScripts();
        // (CB12B) ScreenShake's VBlanks, as the archive's combat values have them
        ai_engine::shake_frames = combat::MakeScreenShakeRules(assets->GetCombatRules()).Frames();
        const auto behaviours = assets->GetBehaviours();
        if (!scripts || scripts->ai_bodies.empty() || !behaviours)
        {
            Check(false, archive + " has no enemy AI bodies: " + (scripts ? scripts->ai_error : std::string("no Lua")));
            return;
        }
        const std::vector<uint8_t> rom = cond_oracle::LoadRom(rom_path);
        ai_rom::Runner runner(rom);
        const auto log = [](const std::string& message) { std::printf("  host: %s\n", message.c_str()); };
        script::ScriptHost host(scripts, log);
        const uint64_t before = checks;
        const int failed_before = failures;
        const Landstalker::Rom lib_rom(rom);
        for (const std::string& routine : routines)
        {
            Check(host.HasAi(routine) && host.IsStockAi(routine), "the archive's " + routine + " is stock");
            for (const auto& body : scripts->ai_bodies)
            {
                if (body.name == routine)
                {
                    Check(body.params == Landstalker::EnemyAi::ReadRom(lib_rom, routine), routine + "'s values are the ROM's");
                    Check(body.params == Landstalker::EnemyAi::StockParams(routine), routine + "'s values are the stock ones");
                }
            }
            // The types whose routine it is (the archive's), each in the ROM's EnemyTable
            std::vector<uint16_t> types;
            const std::vector<uint16_t> table = runner.Types();
            for (std::size_t i = 0; i < behaviours->enemy_ai_types.size() && i < behaviours->enemy_ai_routines.size(); ++i)
            {
                if (behaviours->enemy_ai_routines[i] == routine)
                {
                    types.push_back(behaviours->enemy_ai_types[i]);
                    Check(i < table.size() && table[i] == behaviours->enemy_ai_types[i], routine + "'s type in the ROM's EnemyTable");
                }
            }
            Check(!types.empty(), routine + " is a type's routine");
            if (types.empty())
            {
                continue;
            }
            RunRoutine(routine, types, rom, runner, host, scripts, cases, quick);
        }
        std::printf("%s: %llu checks, %d failed\n", rom_path.c_str(), static_cast<unsigned long long>(checks - before), failures - failed_before);
    }
}

int main(int argc, char** argv)
{
    int cases = 50000;
    bool quick = false;
    std::vector<std::string> routines;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--cases" && i + 1 < argc)
        {
            cases = std::stoi(argv[++i]);
        }
        else if (arg == "--seed" && i + 1 < argc)
        {
            seed_mix = static_cast<uint32_t>(std::stoul(argv[++i], nullptr, 0));
        }
        else if (arg == "--quick")
        {
            quick = true;
        }
        else if (arg == "--routines" && i + 1 < argc)
        {
            std::string list = argv[++i];
            for (std::size_t start = 0; start <= list.size();)
            {
                const std::size_t comma = std::min(list.find(',', start), list.size());
                if (comma > start)
                {
                    routines.push_back(list.substr(start, comma - start));
                }
                start = comma + 1;
            }
        }
        else
        {
            args.push_back(arg);
        }
    }
    if (quick && cases == 50000)
    {
        cases = 2000;
    }
    if (args.empty() || args.size() % 2 != 0 || routines.empty())
    {
        std::printf("usage: ai_routine_oracle_test [--quick] [--cases N] [--seed N] --routines R1,R2,... ARCHIVE.zip ROM.bin [ARCHIVE.zip ROM.bin]...\n");
        return 2;
    }
    for (const std::string& routine : routines)
    {
        if (!Landstalker::EnemyAi::IsModule(routine) || routine == "ai_common")
        {
            std::printf("%s isn't a ported routine\n", routine.c_str());
            return 2;
        }
    }
    for (std::size_t i = 0; i < args.size(); i += 2)
    {
        try
        {
            RunRelease(args[i], args[i + 1], routines, cases, quick);
        }
        catch (const std::exception& e)
        {
            current = args[i + 1];
            Check(false, std::string("stopped: ") + e.what());
        }
    }
    std::printf("ai_routine_oracle_test: %llu checks, %d failed\n", static_cast<unsigned long long>(checks), failures);
    return failures == 0 ? 0 : 1;
}
