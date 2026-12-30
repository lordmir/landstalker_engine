// combat_state_test: the combat state the engine keeps before anything reads it (design.checked.md
// §2.5, §4, §7 CB1):
// - an entity's body as it spawns (RoomEntities::Spawn, GetBody): a hostile one's enemy stats
//   (GetEnemyStats: health, defence, gold, attack, drop), its MaxHealth its CurrentHealth
//   (_saveInitState: 0 for one that isn't hostile), an item's id its gold (InitialiseSprites), an
//   ambush's CombatFlags CF_ALT_ANIM_BANK and AIState $10 (_initAmbush); its spawn record keeps its
//   gold and its type
//   (InitGoldOrChestCont, InitDialogue);
// - MakeHostile loads the stats but leaves MaxHealth; ResetToInitParams puts back the health (from
//   MaxHealth), the gold, the CombatFlags and the type (its enemy AI with it), AIState 0; a tick undone
//   for a loop (LOOP_VISITS) leaves all of that as it was before the tick;
// - the combat RAM (GameState::Transient::Combat): 0 in a new game, 0 again after a load's
//   InitLoadGameState (the rest of the state kept), and put back by the tick journal's Combat and
//   Story entries, nested marks included;
// - with each release's archive and ROM: the engine's ApplyEnemyStats against the reference model's
//   GetEnemyStats (tests/reference/behav_model.h) on the ROM's own EnemyStats table (found by
//   GetEnemyStats' code) for every type in it, the archive's drop chances and the model's the ROM's
//   ItemDropProbabilityLookup, and the archive's types with stats those of the table.
//
//   combat_state_test [ARCHIVE.zip ROM.bin]...
//
// Without arguments, the hand-made checks alone (ctest). Exits 1 if a check fails.
#include "../collision/Check.h"

#include "../collision/PlaybackFixture.h"

#include "AssetSource.h"
#include "EnemyStats.h"
#include "EntityBehaviours.h"
#include "RoomEntities.h"
#include "RoomSession.h"
#include "SpawnRecord.h"
#include "TickJournal.h"
#include "state/GameRules.h"

#include "behav_model.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace
{
    using Stop = BehaviourState::Stop;
    using Combat = GameState::Transient::Combat;

    constexpr uint16_t ENEMY = 1;    // A type with enemy stats
    constexpr uint16_t RETYPED = 2;  // Another
    constexpr uint16_t AMBUSH = 3;   // Drawn with AMBUSH_SPRITE, with enemy stats
    constexpr uint16_t AI_ENEMY = 4; // A type with enemy stats and enemy AI
    constexpr uint16_t FIRST_ITEM = 0xC0;
    constexpr uint8_t ITEM_ID = 5;
    constexpr uint8_t SPRITE = 1;
    constexpr uint8_t AMBUSH_SPRITE = 2;
    const EntityType::EnemyStats STATS{5, 3, 2, 7, 9, 2};    // health, attack, defence, gold, item, chance
    const EntityType::EnemyStats RETYPED_STATS{8, 1, 1, 0, 0, 7};
    const std::array<uint16_t, 8> CHANCES = {64, 128, 256, 512, 1024, 2048, 0, 1};

    // Command bytes made up for these scripts, and their records' sizes as liblandstalker gives them
    enum Cmd : uint8_t
    {
        PAUSE = 0x00,
        GOTO = 0x01,
        MAKE_HOSTILE = 0x02,
        RESET = 0x03,
    };
    enum Script : uint16_t
    {
        HALT,          // Pause 0
        HOSTILE_RESET, // MakeHostile, Pause 2, ResetToInitParams, Pause 0
        RESET_NOW,     // ResetToInitParams, Pause 0
        RESET_LOOP,    // ResetToInitParams, GoToInstruction back to it: a tick that never ends
        HOSTILE_LOOP,  // MakeHostile, GoToInstruction back to it
        SCRIPTS
    };

    std::shared_ptr<BehaviourData> MakeBehaviours()
    {
        BehaviourProgram::Commands c;
        c[PAUSE] = BehaviourProgram::Command{"Pause", 2, 0};
        c[GOTO] = BehaviourProgram::Command{"GoToInstruction", 2, 1};
        c[MAKE_HOSTILE] = BehaviourProgram::Command{"MakeHostile", 1, 0};
        c[RESET] = BehaviourProgram::Command{"ResetToInitParams", 1, 0};
        std::vector<std::vector<uint8_t>> s(SCRIPTS);
        s[HALT] = {PAUSE, 0};
        s[HOSTILE_RESET] = {MAKE_HOSTILE, PAUSE, 2, RESET, PAUSE, 0};
        s[RESET_NOW] = {RESET, PAUSE, 0};
        s[RESET_LOOP] = {RESET, GOTO, static_cast<uint8_t>(-1)};
        s[HOSTILE_LOOP] = {MAKE_HOSTILE, GOTO, static_cast<uint8_t>(-1)};
        std::vector<std::size_t> lengths;
        std::vector<uint8_t> bytes;
        for (const auto& script : s)
        {
            lengths.push_back(script.size());
            bytes.insert(bytes.end(), script.begin(), script.end());
        }
        BehaviourSpawnRules spawn;
        spawn.item_behaviour = HALT;
        spawn.stagger_behaviour = SCRIPTS; // None
        auto data = std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram(lengths, bytes, c), spawn, {}});
        data->enemy_ai_types = {static_cast<uint8_t>(AI_ENEMY)};
        data->enemy_ai_routines = {"Test"};
        return data;
    }

    std::vector<std::string> logs;

    RoomEntities::Data MakeEntityData()
    {
        auto types = std::make_shared<EntityTypes>();
        EntityType enemy{"Enemy", SPRITE, {}, {}, 0, {}, {}};
        enemy.enemy_stats = STATS;
        (*types)[ENEMY] = enemy;
        EntityType retyped{"Retyped", SPRITE, {}, {}, 0, {}, {}};
        retyped.enemy_stats = RETYPED_STATS;
        (*types)[RETYPED] = retyped;
        EntityType ambush{"Ambush", AMBUSH_SPRITE, {}, {}, 0, {}, {}};
        ambush.enemy_stats = STATS;
        (*types)[AMBUSH] = ambush;
        EntityType ai{"AI", SPRITE, {}, {}, 0, {}, {}};
        ai.enemy_stats = STATS;
        (*types)[AI_ENEMY] = ai;
        (*types)[FIRST_ITEM + ITEM_ID] = EntityType{"Item", SPRITE, {}, {}, 0, {}, {}};
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->enemy_stats = {0xFF, 7, 0x7F, 8}; // combat.yaml's enemy_stats: GetEnemyStats' decode
        rules->item_drop_chances = CHANCES;
        rules->first_item_type = FIRST_ITEM;
        rules->item_sprite = SPRITE;
        rules->speeds = {0, 1, 2, 4, 8, 0, 0, 0};
        rules->spawn_poses[AMBUSH_SPRITE] = {6, 3, false};
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = 16;
        sheet->origin_x = sheet->origin_y = 8;
        sheet->size = 8;
        sheet->height = 16;
        sheet->frames = {std::vector<uint8_t>(256, 1)};
        sheet->animations.assign(10, {0, 0, 0, 0});
        RoomEntities::Data data;
        data.behaviours = MakeBehaviours();
        data.types = types;
        data.rules = rules;
        data.sheets = [sheet](uint8_t id) { return id == SPRITE || id == AMBUSH_SPRITE ? sheet : nullptr; };
        data.log = [](const std::string& message) { logs.push_back(message); };
        return data;
    }

    RoomEntity MakeEntity(int x, uint16_t type, uint16_t behaviour, bool hostile)
    {
        RoomEntity entity;
        entity.type = type;
        entity.position = EntityPosition{x, 20, 8, 8, 0, Facing::NORTH_EAST};
        entity.behaviour = behaviour;
        entity.speed = 1;
        entity.no_pickup = true;
        entity.no_gravity = true;
        entity.hostile = hostile;
        return entity;
    }

    // A flat room of the entities given, spawned as a room load spawns them (RoomEntities::Spawn,
    // GetBody), their scripts run as UpdateEntities runs them (EntityBehaviours)
    struct Room
    {
        RoomEntities::Data data = MakeEntityData();
        RoomGraphics room;
        RoomEntities entities{data};
        EntityBehaviours behaviours{EntityBehaviours::Data{data.behaviours, data.rules, data.types, data.log}};
        SpriteList bodies;
        GameRandom random;
        PendingHit hit;
        CollisionRules rules{};

        explicit Room(const std::vector<RoomEntity>& placed)
        {
            room.info.index = room.info.original = 1;
            room.info.name = "Test";
            room.map.heightmap_width = room.map.heightmap_height = 40;
            room.map.heightmap.assign(40 * 40, 0);
            room.entities = placed;
            entities.Spawn(room, nullptr);
            entities.ApplyFlagTables(room, nullptr);
            entities.Place(room);
            bodies.assign(placed.size() + 1, SpriteBody{});
            bodies[0].cell_x = bodies[0].cell_y = 60;
            for (std::size_t k = 0; k < placed.size(); ++k)
            {
                bodies[k + 1] = entities.GetBody(k, room, rules);
            }
        }
        // The records' behaviours as the room's load leaves them
        void Start() { behaviours.Reset(room, entities.GetRecords(), bodies); }
        void Run()
        {
            behaviours.Run(bodies, [](int, int) -> uint16_t { return 0; }, random, hit, rules, 0);
        }
        SpriteBody& Body(std::size_t k) { return bodies.at(k + 1); }
        const EntityBehaviours::Entity& Entity(std::size_t k) const { return behaviours.GetEntities().at(k); }
    };

    // A spawn: a hostile enemy's stats and MaxHealth, a non-hostile one's none, an item's id as its
    // gold, an ambush's CF_ALT_ANIM_BANK and AIState; the records' gold and type
    void CheckSpawn()
    {
        Room r({MakeEntity(10, ENEMY, HALT, true), MakeEntity(13, ENEMY, HALT, false), MakeEntity(16, FIRST_ITEM + ITEM_ID, HALT, false),
                MakeEntity(19, AMBUSH, HALT, true)});
        const SpriteBody& enemy = r.Body(0);
        CHECK_EQ(enemy.health, STATS.health << 8);
        CHECK_EQ(enemy.max_health, STATS.health << 8);
        CHECK_EQ(enemy.defence, STATS.defence << 7);
        CHECK_EQ(enemy.gold, STATS.gold_drop);
        CHECK_EQ(enemy.attack_strength, STATS.attack << 8);
        CHECK_EQ(enemy.drop_chance, CHANCES[2]);
        CHECK_EQ(enemy.item_drop, STATS.item_drop);
        CHECK_EQ(enemy.combat_flags, 0);
        CHECK_EQ(enemy.ai_state, 0);
        CHECK_EQ(r.entities.GetRecords()[0].init.gold, STATS.gold_drop);
        CHECK_EQ(r.entities.GetRecords()[0].init.type, ENEMY);
        const SpriteBody& calm = r.Body(1);
        CHECK_EQ(calm.health, 0);
        CHECK_EQ(calm.max_health, 0);
        CHECK_EQ(calm.gold, 0);
        CHECK_EQ(calm.attack_strength, 0);
        const SpriteBody& item = r.Body(2);
        CHECK_EQ(item.gold, ITEM_ID);
        CHECK_EQ(item.max_health, 0);
        CHECK_EQ(r.entities.GetRecords()[2].init.gold, ITEM_ID);
        CHECK_EQ(r.entities.GetRecords()[2].init.type, FIRST_ITEM + ITEM_ID);
        const SpriteBody& ambush = r.Body(3);
        CHECK_EQ(ambush.combat_flags, SpriteBody::CF_ALT_ANIM_BANK);
        CHECK_EQ(ambush.ai_state, SpriteBody::AI_STATE_AMBUSH);
        CHECK_EQ(calm.ai_state, 0);
        CHECK_EQ(item.ai_state, 0);
        CHECK_EQ(r.entities.GetRecords()[3].init.combat, SpriteBody::CF_ALT_ANIM_BANK);
        CHECK_EQ(ambush.max_health, STATS.health << 8);
        // Invincible stats ($FF): CF_INVINCIBLE with the ambush's bank
        auto types = std::make_shared<EntityTypes>(*r.data.types);
        (*types)[AMBUSH].enemy_stats->health = 0xFF;
        RoomEntities::Data data = MakeEntityData();
        data.types = types;
        RoomEntities invincible(data);
        RoomGraphics room = r.room;
        room.entities = {MakeEntity(19, AMBUSH, HALT, true)};
        invincible.Spawn(room, nullptr);
        invincible.ApplyFlagTables(room, nullptr);
        invincible.Place(room);
        CHECK_EQ(invincible.GetRecords()[0].combat, SpriteBody::CF_ALT_ANIM_BANK | SpriteBody::CF_INVINCIBLE);
        CHECK_EQ(invincible.GetBody(0, room, r.rules).max_health, 0xFF00);
    }

    // MakeHostile on one that spawned calm: its stats, MaxHealth still 0; ResetToInitParams then puts
    // its health back to that 0 and its gold to its spawn's (its InteractFlags as MakeHostile left
    // InitInteractFlags: hostile)
    void CheckMakeHostileAndReset()
    {
        Room r({MakeEntity(10, ENEMY, HOSTILE_RESET, false)});
        r.Start();
        r.Run();
        CHECK(r.Body(0).interact & SpriteBody::IF_HOSTILE);
        CHECK_EQ(r.Body(0).health, STATS.health << 8);
        CHECK_EQ(r.Body(0).max_health, 0);
        CHECK_EQ(r.Body(0).gold, STATS.gold_drop);
        CHECK_EQ(r.Body(0).attack_strength, STATS.attack << 8);
        r.Body(0).ai_state = 3;
        r.Run();
        r.Run();
        r.Run();
        CHECK_EQ(r.Body(0).health, 0);
        CHECK_EQ(r.Body(0).max_health, 0);
        CHECK_EQ(r.Body(0).gold, 0);
        CHECK_EQ(r.Body(0).ai_state, 0);
        CHECK(r.Body(0).interact & SpriteBody::IF_HOSTILE);
        CHECK(r.Entity(0).state.stopped == Stop::NONE);
    }

    // ResetToInitParams on one retyped since it spawned (a room action's retype: InitDialogue keeps
    // the type it spawned as), from a type with enemy AI to one without (so its script runs though it
    // is hostile), its health, gold, CombatFlags and AIState changed since: all as it spawned, its
    // health its MaxHealth, its type and enemy AI its spawn's. A tick that loops over it is undone:
    // all of that as it was before the tick.
    void CheckReset()
    {
        for (const bool loop : {false, true})
        {
            Room r({MakeEntity(10, AI_ENEMY, loop ? RESET_LOOP : RESET_NOW, true)});
            r.entities.GetRecords()[0].type = RETYPED;
            r.Start();
            CHECK_EQ(r.Entity(0).type, RETYPED);
            CHECK(!r.Entity(0).enemy_ai);
            SpriteBody& body = r.Body(0);
            body.health = 0x0180;
            body.gold = 99;
            body.ai_state = 3;
            body.combat_flags = SpriteBody::CF_DIED;
            body.permanent = true;
            const SpriteBody before = body;
            r.Run();
            if (loop)
            {
                CHECK(r.Entity(0).state.stopped == Stop::LOOP);
                CHECK_EQ(r.Entity(0).type, RETYPED);
                CHECK(!r.Entity(0).enemy_ai);
                CHECK_EQ(body.health, before.health);
                CHECK_EQ(body.gold, before.gold);
                CHECK_EQ(body.ai_state, before.ai_state);
                CHECK_EQ(body.combat_flags, before.combat_flags);
                CHECK(body.permanent);
                continue;
            }
            CHECK(r.Entity(0).state.stopped == Stop::NONE);
            CHECK_EQ(r.Entity(0).type, AI_ENEMY);
            CHECK(r.Entity(0).enemy_ai);
            CHECK_EQ(body.health, STATS.health << 8);
            CHECK_EQ(body.max_health, STATS.health << 8);
            CHECK_EQ(body.gold, STATS.gold_drop);
            CHECK_EQ(body.ai_state, 0);
            CHECK_EQ(body.combat_flags, 0);
            CHECK(!body.permanent);
        }
        // A loop of MakeHostile: undone, no stats, not hostile
        Room r({MakeEntity(10, ENEMY, HOSTILE_LOOP, false)});
        r.Start();
        r.Run();
        CHECK(r.Entity(0).state.stopped == Stop::LOOP);
        CHECK(!(r.Body(0).interact & SpriteBody::IF_HOSTILE));
        CHECK_EQ(r.Body(0).health, 0);
        CHECK_EQ(r.Body(0).gold, 0);
        CHECK(!r.Entity(0).InitiallyHostile());
    }

    std::shared_ptr<const GameStateRules> MakeRules()
    {
        return std::make_shared<const GameStateRules>(GameStateRules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100});
    }

    // Every field of the combat RAM not 0
    Combat Filled(uint8_t base)
    {
        Combat c;
        c.hurt_timer = base;
        c.special_animation = static_cast<uint8_t>(base + 1);
        c.pending_hit = {0x80, static_cast<uint16_t>(base << 8)};
        c.charged_sword = static_cast<uint8_t>(base + 2);
        c.poison_steps = static_cast<uint8_t>(base + 3);
        c.poison_hits_left = static_cast<uint8_t>(base + 4);
        c.paralysis_timer = static_cast<uint16_t>(base + 0x100);
        c.paralysis_checks = static_cast<uint8_t>(base + 5);
        c.boots_steps = static_cast<uint8_t>(base + 6);
        c.status_icon_counter = static_cast<uint8_t>(base + 7);
        c.golden_statue_timer = static_cast<uint16_t>(base + 0x200);
        c.gaia_attack_queued = 1;
        c.effect_tiles = {Combat::EffectTiles::THUNDER, Combat::EffectTiles::COIN_FALL, static_cast<uint8_t>(base + 8)};
        c.hurt = true;
        c.no_rotate = true;
        c.no_draw = true;
        c.hit_effect = static_cast<uint8_t>((base + 9) & 7);
        return c;
    }

    // A new game's combat RAM is 0; a load's InitLoadGameState zeroes it, keeping the rest
    void CheckGameStart()
    {
        GameState state = GameRules::NewGame(MakeRules(), NewGameRules{}, [](uint16_t) -> uint8_t { return 9; });
        CHECK(state.transient.combat == Combat{});
        state.transient.combat = Filled(1);
        state.gold = 77;
        state.transient.sword_charge = 5;
        CHECK(!(state.transient.combat == Combat{}));
        GameRules::InitLoadGameState(state);
        CHECK(state.transient.combat == Combat{});
        CHECK_EQ(state.gold, 77);
        CHECK_EQ(state.transient.sword_charge, 5);
        // Every field (a field left out of operator== would pass the above)
        GameState each = state;
        const Combat filled = Filled(1);
        const auto zeroed = [&](auto Combat::*field)
        {
            each.transient.combat = {};
            each.transient.combat.*field = filled.*field;
            CHECK(!(each.transient.combat == Combat{}));
            GameRules::InitLoadGameState(each);
            CHECK(each.transient.combat.*field == Combat{}.*field);
        };
        zeroed(&Combat::hurt_timer);
        zeroed(&Combat::special_animation);
        zeroed(&Combat::pending_hit);
        zeroed(&Combat::charged_sword);
        zeroed(&Combat::poison_steps);
        zeroed(&Combat::poison_hits_left);
        zeroed(&Combat::paralysis_timer);
        zeroed(&Combat::paralysis_checks);
        zeroed(&Combat::boots_steps);
        zeroed(&Combat::status_icon_counter);
        zeroed(&Combat::golden_statue_timer);
        zeroed(&Combat::gaia_attack_queued);
        zeroed(&Combat::effect_tiles);
        zeroed(&Combat::hurt);
        zeroed(&Combat::no_rotate);
        zeroed(&Combat::no_draw);
        zeroed(&Combat::hit_effect);
    }

    // The pending hit is the state's (Transient::Combat::pending_hit): a room session takes the
    // state's into the player's copy as each tick starts (LoadPendingHit), and writes the copy back
    // at :42 (StorePendingHit), so what changes the state between ticks (a load's
    // InitLoadGameState, a rollback) is what the next frame has; the copy keeps it while pending
    void CheckPendingHitSync()
    {
        PhysicsRules physics;
        physics.player_size = 8;
        physics.player_height = 31;
        physics.fall_steps = {1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
        physics.flat_top_sprite = 28;
        const auto make_room = [](uint16_t)
        {
            constexpr int CELLS = 20;
            RoomGraphics room;
            room.info.index = room.info.original = 1;
            room.info.name = "Test";
            room.map.heightmap_width = room.map.heightmap_height = CELLS;
            room.map.heightmap.assign(CELLS * CELLS, 0);
            return room;
        };
        GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100};
        auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 1; });
        RoomSession session(make_room, physics, MakeInputPlayback(), RoomMusic{}, MakeEntityData(), state);
        session.Enter(make_room(1), EntityPosition{20, 20, 8, 8, 0, Facing::SOUTH_WEST});
        session.OnTick(Joypad{});
        CHECK(!session.GetEvents().pending_hit);
        // Pending in the state (as a rollback leaves it): the frame has it, and keeps it
        const Combat::Hit hit{0x80, 0x0300};
        state->transient.combat.pending_hit = hit;
        for (int frame = 0; frame < 2; ++frame)
        {
            session.OnTick(Joypad{});
            const auto& pending = session.GetEvents().pending_hit;
            CHECK(pending && pending->pending && pending->code == hit.code && pending->strength == hit.strength);
            CHECK(state->transient.combat.pending_hit == hit);
        }
        // A load's InitLoadGameState clears it: the next frame has none
        GameRules::InitLoadGameState(*state);
        session.OnTick(Joypad{});
        CHECK(!session.GetEvents().pending_hit);
        CHECK(state->transient.combat.pending_hit == Combat::Hit{});
    }

    // The journal's Combat entry (one a mark, however many writes) and its Story entry put the
    // combat RAM back, nested marks to the RAM each saw
    void CheckJournal()
    {
        GameState state = GameRules::NewGame(MakeRules(), NewGameRules{}, [](uint16_t) -> uint8_t { return 9; });
        TickJournal journal;
        SpriteList bodies(1);
        std::vector<uint8_t> sounds;
        GameRandom random;
        const TickJournal::Mark outer = journal.Here(sounds, random);
        journal.Combat(state);
        state.transient.combat = Filled(1);
        journal.Combat(state);
        state.transient.combat = Filled(2);
        CHECK_EQ(journal.Size(), 1u);
        const TickJournal::Mark inner = journal.Here(sounds, random);
        journal.Combat(state);
        state.transient.combat = Filled(3);
        journal.RollBack(inner, bodies, sounds, random);
        CHECK(state.transient.combat == Filled(2));
        journal.RollBack(outer, bodies, sounds, random);
        CHECK(state.transient.combat == Combat{});
        CHECK_EQ(journal.Size(), 0u);
        // The story's entry keeps it too (a Lua write of the story)
        state.transient.combat = Filled(4);
        const TickJournal::Mark story = journal.Here(sounds, random);
        journal.Story(state);
        state.transient.combat = Filled(5);
        journal.RollBack(story, bodies, sounds, random);
        CHECK(state.transient.combat == Filled(4));
        // A body's combat fields go back with the body
        bodies[0].health = 0x0300;
        bodies[0].max_health = 0x0400;
        const TickJournal::Mark body = journal.Here(sounds, random);
        journal.Body(bodies, 0);
        bodies[0].health = 0;
        bodies[0].gold = 9;
        bodies[0].ai_state = 2;
        journal.RollBack(body, bodies, sounds, random);
        CHECK_EQ(bodies[0].health, 0x0300);
        CHECK_EQ(bodies[0].max_health, 0x0400);
        CHECK_EQ(bodies[0].gold, 0);
        CHECK_EQ(bodies[0].ai_state, 0);
    }

    // A release's ROM, its EnemyStats table and ItemDropProbabilityLookup found by GetEnemyStats'
    // code: move.b SpriteType(a1),d0; lea EnemyStats(pc),a0 ... move.w
    // ItemDropProbabilityLookup(pc,d0.w),ItemDropProbability(a1)
    struct RomStats
    {
        std::vector<uint8_t> table; // to its $FF, included
        std::array<uint16_t, 8> chances{};
    };
    std::optional<RomStats> ReadRomStats(const std::vector<uint8_t>& rom, const std::string& name)
    {
        const std::vector<uint8_t> code = {0x10, 0x29, 0x00, lsgm::off::SpriteType, 0x41, 0xFA};
        std::vector<std::size_t> found;
        for (std::size_t i = 0; i + code.size() + 2 <= rom.size(); i += 2)
        {
            if (std::equal(code.begin(), code.end(), rom.begin() + static_cast<std::ptrdiff_t>(i)))
            {
                found.push_back(i);
            }
        }
        CHECK_MSG(found.size() == 1, name + ": GetEnemyStats' code found once (" + std::to_string(found.size()) + ")");
        if (found.size() != 1)
        {
            return std::nullopt;
        }
        const auto word = [&rom](std::size_t at) { return static_cast<uint16_t>(rom.at(at) << 8 | rom.at(at + 1)); };
        RomStats stats;
        // lea d16(pc): the displacement from its own word (the instruction's second)
        const std::size_t displacement = found[0] + code.size();
        std::size_t at = displacement + static_cast<std::size_t>(static_cast<int16_t>(word(displacement)));
        while (at < rom.size() && rom[at] != 0xFF)
        {
            stats.table.insert(stats.table.end(), rom.begin() + static_cast<std::ptrdiff_t>(at), rom.begin() + static_cast<std::ptrdiff_t>(at + 6));
            at += 6;
        }
        stats.table.push_back(0xFF);
        std::optional<std::size_t> lookup;
        for (std::size_t i = found[0]; i < found[0] + 0x80 && i + 6 <= rom.size(); i += 2)
        {
            if (word(i) == 0x337B && rom[i + 2] == 0x00 && word(i + 4) == lsgm::off::ItemDropProbability)
            {
                lookup = i + 2 + static_cast<std::size_t>(static_cast<int8_t>(rom[i + 3]));
            }
        }
        CHECK_MSG(lookup.has_value(), name + ": GetEnemyStats' ItemDropProbabilityLookup found");
        if (!lookup)
        {
            return std::nullopt;
        }
        for (std::size_t k = 0; k < stats.chances.size(); ++k)
        {
            stats.chances[k] = word(*lookup + 2 * k);
        }
        return stats;
    }

    void CheckRelease(const std::string& zip, const std::string& rom_path)
    {
        const std::string name = rom_path;
        std::ifstream file(rom_path, std::ios::binary);
        const std::vector<uint8_t> rom((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        CHECK_MSG(!rom.empty(), name + ": the ROM is read");
        const auto assets = OpenAssetSource(zip);
        CHECK_MSG(assets && assets->GetEntitiesError().empty(), zip + ": the archive's entities are read");
        const auto stats = ReadRomStats(rom, name);
        if (!stats || !assets || !assets->GetEntitiesError().empty())
        {
            return;
        }
        const EntityTypes& types = assets->GetEntityTypes();
        const EntitySpawnRules& rules = assets->GetEntitySpawnRules();
        CHECK_MSG(rules.item_drop_chances == stats->chances, name + ": the archive's drop chances are ItemDropProbabilityLookup's");
        // _initAmbush's code: move.b #AI_STATE_AMBUSH,AIState(a1); move.b #CF_ALT_ANIM_BANK,CombatFlags(a1); rts
        {
            const std::vector<uint8_t> code = {0x13, 0x7C, 0x00, SpriteBody::AI_STATE_AMBUSH, 0x00, lsgm::off::AIState,
                                               0x13, 0x7C, 0x00, SpriteBody::CF_ALT_ANIM_BANK, 0x00, lsgm::off::CombatFlags, 0x4E, 0x75};
            int count = 0;
            for (std::size_t i = 0; i + code.size() <= rom.size(); i += 2)
            {
                count += std::equal(code.begin(), code.end(), rom.begin() + static_cast<std::ptrdiff_t>(i)) ? 1 : 0;
            }
            CHECK_MSG(count == 1, name + ": _initAmbush sets AIState AI_STATE_AMBUSH and CombatFlags CF_ALT_ANIM_BANK (" +
                                      std::to_string(count) + ")");
        }
        // The model's own lookup, the asm's, the ROM's too: an entry of each index (attack bit 7 and
        // the item byte's top two bits)
        for (uint8_t index = 0; index < 8; ++index)
        {
            lsbm::BRam m;
            m.enemyStats = {0x10, 1, 0, 0, static_cast<uint8_t>((index & 4) << 5), static_cast<uint8_t>((index & 3) << 6), 0xFF};
            const uint32_t a1 = lsgm::SPRITE_SIZE;
            m.sb(a1 + lsgm::off::SpriteType, 0x10);
            lsbm::GetEnemyStats(m, a1);
            CHECK_MSG(m.w(a1 + lsgm::off::ItemDropProbability) == stats->chances[index],
                      name + ": the model's drop chance " + std::to_string(index) + " is the ROM's");
        }
        std::set<uint16_t> seen;
        int compared = 0;
        for (std::size_t i = 0; i + 6 <= stats->table.size(); i += 6)
        {
            const uint8_t type = stats->table[i];
            if (!seen.insert(type).second)
            {
                continue; // GetEnemyStats takes the first
            }
            const std::string what = name + ": type " + std::to_string(type);
            const auto found = types.find(type);
            CHECK_MSG(found != types.end() && found->second.enemy_stats, what + " has the archive's enemy stats");
            if (found == types.end() || !found->second.enemy_stats)
            {
                continue;
            }
            lsbm::BRam m;
            m.enemyStats = stats->table;
            const uint32_t a1 = lsgm::SPRITE_SIZE;
            m.sb(a1 + lsgm::off::SpriteType, type);
            lsbm::GetEnemyStats(m, a1);
            CHECK_MSG(!m.anomaly, what + ": the model reads the table");
            SpriteBody body;
            ApplyEnemyStats(body, found->second, rules);
            const bool same = body.health == m.w(a1 + lsbm::boff::CurrentHealth) &&
                              body.defence == m.w(a1 + lsbm::boff::Defence) && body.gold == m.b(a1 + lsgm::off::GoldOrChestContents) &&
                              body.attack_strength == m.w(a1 + lsgm::off::AttackStrength) &&
                              body.drop_chance == m.w(a1 + lsgm::off::ItemDropProbability) &&
                              body.item_drop == m.b(a1 + lsbm::boff::ItemDrop) &&
                              body.combat_flags == m.b(a1 + lsgm::off::CombatFlags) &&
                              body.permanent == (body.drop_chance == 1 && body.gold == 0) && body.max_health == 0;
            CHECK_MSG(same, what + ": ApplyEnemyStats is GetEnemyStats (health " + std::to_string(body.health) + " vs " +
                                std::to_string(m.w(a1 + lsbm::boff::CurrentHealth)) + ", attack " +
                                std::to_string(body.attack_strength) + " vs " + std::to_string(m.w(a1 + lsgm::off::AttackStrength)) +
                                ", drop " + std::to_string(body.drop_chance) + " vs " +
                                std::to_string(m.w(a1 + lsgm::off::ItemDropProbability)) + ")");
            ++compared;
        }
        // And the archive has no stats the table hasn't
        for (const auto& [type, entry] : types)
        {
            if (entry.enemy_stats)
            {
                CHECK_MSG(seen.count(type), name + ": type " + std::to_string(type) + "'s enemy stats are the table's");
            }
        }
        CHECK_MSG(compared > 0, name + ": the table has types");
        std::printf("%s: %d types' stats compared\n", name.c_str(), compared);
    }
}

int main(int argc, char** argv)
{
    CheckSpawn();
    CheckMakeHostileAndReset();
    CheckReset();
    CheckGameStart();
    CheckJournal();
    CheckPendingHitSync();
    if (argc % 2 == 0)
    {
        std::printf("usage: combat_state_test [ARCHIVE.zip ROM.bin]...\n");
        return 1;
    }
    for (int i = 1; i + 1 < argc; i += 2)
    {
        CheckRelease(argv[i], argv[i + 1]);
    }
    std::printf("combat_state_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
