// enemy_ai_engine_test: the enemy AI in the game's frame (CB6: EntityBehaviours::RunAi, RunSpecialAi,
// AiOnTick, AiLoadBehaviour; EngineWorld's kit), on hand-made rooms and scripts, the AI bodies
// liblandstalker's canonical ones (or edited) with the stock values. Needs no ROM or archive.
// - dispatch by the entity's current type: a hostile entity whose type has a routine runs it each
//   frame in its place, its script only through the routine's OnTick; a type without one, or one not
//   hostile, runs its script; a type whose routine the engine has no body for stands, logged once;
// - the stock Orc1 in the frame: idle (OnTick each frame) until the player is in its detection box,
//   then the chase (AIState $10, behaviour 6 loaded); at point-blank range the swing (AIState $23 or
//   $24, AnimPhase counting), its strike hitting the player: the frame's pending hit ($40 | facing,
//   its AttackStrength, its sprite) that ProcessPlayerDamage takes with the damage on;
// - the behaviour command $2B (RunSpecialAI): the B routine, then OnTick; a type without a routine
//   ticks twice; a routine with no body stops the script UNSUPPORTED, logged;
// - a failure (an edited body's error) undoes the tick's writes (the body's fields, the behaviour it
//   loaded), and the entity stands from then on, logged once with the routine's name; nesting past
//   MAX_AI_DEPTH ($2B inside an OnTick inside the AI, again and again) fails the same way;
// - an edited stock body runs as mod Lua under its routine's name, logged once; under limits.ai
//   (a tiny one stops it), where the stock body's own budget doesn't (the stock one runs whatever
//   limits.ai and the ceiling are);
// - the enemy_tick hook: called after each AI tick with the entity's index, its writes undone, the
//   kit's methods that change the room refused there;
// - a mod routine's reset stopped by the frame's total: not run that frame, its $2B reached again
//   the next; a routine's load_behaviour sets the body's behaviour word at once;
// - the level 11 kit's fields: behaviour_param (the script's BehavParam byte, read only) and
//   invulnerable (CombatFlags' CF_INVINCIBLE, read and written);
// - the archive without AI bodies (its error): AI entities stand, logged once;
// - the stock AI under scripts reaching $2B inside $2B: the $2B's script stops, not the AI.
// Exits 1 if a check fails.
#include "../collision/Check.h"
#include "../collision/PlaybackFixture.h"
#include "../combat/AiEngine.h"

#include "EquipmentRules.h"
#include "RoomSession.h"
#include "combat/CombatRules.h"
#include "combat/PlayerDamage.h"
#include "combat/Spawn.h"
#include "script/ScriptHost.h"
#include "script/ScriptLibrary.h"
#include "state/GameRules.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using Stop = BehaviourState::Stop;

    constexpr uint16_t PLAIN = 1;  // no enemy AI
    constexpr uint16_t ORC = 4;    // SPR_ORC1: Orc1
    constexpr uint16_t ORC2 = 5;   // a routine the engine has no body for (Mir, its body left out of the library: CB12A)
    constexpr uint8_t SPRITE = 1;

    enum Cmd : uint8_t
    {
        PAUSE = 0x00,
        GOTO = 0x01,
        PLAY_SOUND = 0x02,
        RUN_SPECIAL_AI = 0x2B,
    };
    BehaviourProgram::Commands MakeCommands()
    {
        BehaviourProgram::Commands c;
        c[PAUSE] = BehaviourProgram::Command{"Pause", 2, 0};
        c[GOTO] = BehaviourProgram::Command{"GoToInstruction", 2, 1};
        c[PLAY_SOUND] = BehaviourProgram::Command{"PlaySound", 2, 0};
        c[RUN_SPECIAL_AI] = BehaviourProgram::Command{"RunSpecialAI", 1, 0};
        return c;
    }

    // Script n (< 16): PlaySound $50 + n, Pause 1, GoToInstruction 0 (a sound each tick, n naming
    // the script that runs); SPECIAL: RunSpecialAI. $2B doesn't move the script on (jmp
    // j_RunEnemyAI_B): its B routine loads another script, which its OnTick runs; one that doesn't
    // runs $2B again inside $2B, on and on (the game's stack would overflow)
    constexpr uint16_t SPECIAL = 16;
    constexpr uint16_t SCRIPTS = 17;
    // (CheckStockFaults) The chase's script (6, the stock Orc1's StartEnemyChase loads) is $2B too
    bool chase_special = false;
    std::shared_ptr<BehaviourData> MakeBehaviours()
    {
        std::vector<std::size_t> lengths;
        std::vector<uint8_t> bytes;
        for (uint16_t n = 0; n < SCRIPTS; ++n)
        {
            std::vector<uint8_t> s;
            if (n == SPECIAL || (chase_special && n == 6))
            {
                s = {RUN_SPECIAL_AI};
            }
            else
            {
                s = {PLAY_SOUND, static_cast<uint8_t>(0x50 + n), PAUSE, 1, GOTO, static_cast<uint8_t>(-4)};
            }
            lengths.push_back(s.size());
            bytes.insert(bytes.end(), s.begin(), s.end());
        }
        BehaviourSpawnRules spawn;
        spawn.item_behaviour = 0;
        spawn.stagger_behaviour = SCRIPTS;
        auto data = std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram(lengths, bytes, MakeCommands()), spawn, {}, 0, {}});
        data->enemy_ai_types = {ORC, ORC2};
        data->enemy_ai_routines = {"Orc1", "Mir"};
        return data;
    }

    std::vector<std::string> logs;
    std::size_t CountLogs(const std::string& part)
    {
        return static_cast<std::size_t>(std::count_if(logs.begin(), logs.end(), [&part](const std::string& message) {
            return message.find(part) != std::string::npos;
        }));
    }
    void Reset() { logs.clear(); }

    // The library: the AI bodies (Orc1's text replaced by orc1, if given), modules a mod's
    std::shared_ptr<const script::ScriptLibrary> MakeLibrary(const std::string& orc1 = {}, const std::string& module = {},
                                                             script::Limit ai = 100000)
    {
        std::map<std::string, std::string> text;
        if (!orc1.empty())
        {
            text["Orc1"] = orc1;
        }
        auto library = ai_engine::MakeLibrary({}, text);
        // (CB12A) Mir has its body now (as every routine of the bank does): the library without it,
        // an archive without entities/enemy_ai/Mir.lua, keeps it the routine with no body
        std::erase_if(library->ai_bodies, [](const script::ScriptLibrary::AiBody& body) { return body.name == "Mir"; });
        library->limits.instructions = 5000;
        library->limits.ai = ai;
        if (!module.empty())
        {
            library->modules = {{"mod", "lua/mod.lua", module}};
        }
        script::Check(*library);
        return library;
    }

    RoomEntities::Data MakeEntityData(std::shared_ptr<const script::ScriptLibrary> library)
    {
        auto types = std::make_shared<EntityTypes>();
        for (const uint16_t type : {PLAIN, ORC, ORC2})
        {
            (*types)[type] = EntityType{type == PLAIN ? "Crate" : type == ORC ? "Orc1" : "Mir", SPRITE, {}, {}, 0, {}, {}};
            (*types)[type].enemy_stats = EntityType::EnemyStats{5, 3, 0, 0, 0, 0};
        }
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->enemy_stats = {0xFF, 7, 0x7F, 8};
        rules->first_item_type = 0xC0;
        rules->item_sprite = SPRITE;
        rules->speeds = {0, 1, 2, 4, 8, 0, 0, 0};
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = 16;
        sheet->origin_x = sheet->origin_y = 8;
        sheet->size = 8;
        sheet->height = 16;
        sheet->frames = {std::vector<uint8_t>(256, 1)};
        sheet->animations.assign(16, {0, 0, 0, 0});
        RoomEntities::Data data;
        data.behaviours = MakeBehaviours();
        data.types = types;
        data.rules = rules;
        data.sheets = [sheet](uint8_t id) { return id == SPRITE ? sheet : nullptr; };
        data.log = [](const std::string& message) { logs.push_back(message); };
        data.scripts = std::move(library);
        return data;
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

    std::shared_ptr<GameState> MakeState()
    {
        GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100};
        auto state = std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 1; });
        state->health = state->max_health = 0x3FF;
        return state;
    }

    constexpr int ROOM_CELLS = 56;
    RoomGraphics MakeRoom()
    {
        RoomGraphics room;
        room.info.index = room.info.original = 1;
        room.info.name = "Test";
        room.map.left = room.map.top = RoomMap::HEIGHTMAP_OFFSET;
        room.map.width = room.map.height = ROOM_CELLS;
        room.map.foreground.assign(ROOM_CELLS * ROOM_CELLS, 0);
        room.map.background.assign(ROOM_CELLS * ROOM_CELLS, 0);
        room.map.heightmap_width = room.map.heightmap_height = ROOM_CELLS;
        room.map.heightmap.assign(ROOM_CELLS * ROOM_CELLS, 0);
        for (int i = 0; i < ROOM_CELLS; ++i)
        {
            room.map.heightmap[i] = room.map.heightmap[(ROOM_CELLS - 1) * ROOM_CELLS + i] = 0x0200;
            room.map.heightmap[i * ROOM_CELLS] = room.map.heightmap[i * ROOM_CELLS + ROOM_CELLS - 1] = 0x0200;
        }
        return room;
    }

    struct Spec
    {
        uint16_t type = ORC;
        int x = 20, y = 20;
        uint16_t behaviour = 3;
        bool hostile = true;
        Facing facing = Facing::NORTH_EAST;
        int sub_y = 8;
    };
    RoomGraphics MakeRoomWith(const std::vector<Spec>& specs)
    {
        RoomGraphics room = MakeRoom();
        for (const Spec& spec : specs)
        {
            RoomEntity entity;
            entity.type = spec.type;
            entity.position = EntityPosition{spec.x, spec.y, 8, spec.sub_y, 0, spec.facing};
            entity.behaviour = spec.behaviour;
            entity.speed = 0;
            entity.no_pickup = true;
            entity.no_gravity = true;
            entity.hostile = spec.hostile;
            room.entities.push_back(entity);
        }
        return room;
    }

    const EntityPosition PLAYER{40, 40, 8, 8, 0, Facing::SOUTH_WEST};

    // The US release's entities/combat.yaml's player_damage and death: the player side of combat
    // on (the tests run with it on), so the player's hurt timer is kept for the AI to read
    std::shared_ptr<const combat::PlayerDamageRules> MakeDamageRules()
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
        return std::make_shared<const combat::PlayerDamageRules>(combat::MakePlayerDamageRules(combat, MakeInputPlayback()));
    }

    struct Session
    {
        std::shared_ptr<GameState> state;
        RoomSession session;
        explicit Session(RoomGraphics room, std::shared_ptr<const script::ScriptLibrary> library = MakeLibrary(),
                         EntityPosition player = PLAYER)
            : state(MakeState()),
              session([](uint16_t) { return MakeRoom(); }, MakePhysics(), MakeInputPlayback(), RoomMusic{},
                      MakeEntityData(std::move(library)), state)
        {
            auto equipment = std::make_shared<EquipmentRules>();
            equipment->default_armour_defence = 0x100;
            session.SetPlayerDamage(MakeDamageRules(), equipment);
            session.Enter(std::move(room), player);
        }
        SpriteList& Bodies() { return const_cast<SpriteList&>(session.GetBodies()); }
        const BehaviourState& State(std::size_t k) const { return session.GetBehaviours().GetEntities().at(k).state; }
        const SpriteBody& Body(std::size_t k) const { return session.GetBodies().at(k + 1); }
        std::vector<uint8_t> Sounds() const
        {
            const auto& e = session.GetEvents();
            return std::vector<uint8_t>(e.sounds.begin() + static_cast<std::ptrdiff_t>(e.script_sounds_at),
                                        e.sounds.begin() + static_cast<std::ptrdiff_t>(e.script_sounds_at + e.script_sound_count));
        }
        void Tick(int frames = 1)
        {
            for (int i = 0; i < frames; ++i)
            {
                session.OnTick(Joypad{});
            }
        }
    };

    uint32_t Start(uint16_t script)
    {
        static const auto data = MakeBehaviours();
        return data->program.GetScriptStart(script);
    }

    // An edited Orc1 body (a mod's): tick, then reset, as Lua function bodies of (e)
    std::string Body(const std::string& tick, const std::string& reset = {})
    {
        return "local P = ...\nreturn ai.define(\"Orc1\", {tick = function(e)\n" + tick + "\nend" +
               (reset.empty() ? std::string() : ", reset = function(e)\n" + reset + "\nend") + "})\n";
    }

    // A hostile entity whose type has a routine runs it, its script only through OnTick; others
    // run their scripts; a routine the engine has no body for stands, logged once
    void CheckDispatch()
    {
        Reset();
        // Orc1 edited to count its ticks in AIState and tick its script every other frame
        const auto library = MakeLibrary(Body("e.ai_state = (e.ai_state + 1) & 0xFF\nif e.ai_state % 2 == 0 then e:on_tick() end"));
        Session s(MakeRoomWith({{ORC, 14, 14, 3}, {PLAIN, 20, 14, 4}, {ORC, 26, 14, 5, false}, {ORC2, 32, 14, 6}, {ORC2, 38, 14, 7}}));
        Session m(MakeRoomWith({{ORC, 14, 14, 3}, {PLAIN, 20, 14, 4}, {ORC, 26, 14, 5, false}, {ORC2, 32, 14, 6}, {ORC2, 38, 14, 7}}),
                  library);
        std::vector<std::vector<uint8_t>> sounds;
        for (int i = 0; i < 4; ++i)
        {
            m.Tick();
            sounds.push_back(m.Sounds());
        }
        CHECK_EQ(m.Body(0).ai_state, 4);
        // Frames 1-4: the orc's script on 2 and 4 only; the plain and the friendly orc each frame;
        // the Orc2s never
        CHECK(sounds[0] == (std::vector<uint8_t>{0x54, 0x55}));
        CHECK(sounds[1] == (std::vector<uint8_t>{0x53, 0x54, 0x55}));
        CHECK(sounds[3] == (std::vector<uint8_t>{0x53, 0x54, 0x55}));
        CHECK_EQ(CountLogs("run enemy AI routine Mir in the game, which the engine has no body for yet: until it has, they stand"), 1u);
        CHECK_EQ(CountLogs("Orc1.lua isn't liblandstalker's canonical body"), 1u);
        // The stock Orc1, far from the player: idle (its script each frame), AIState 0
        Reset();
        s.Tick(3);
        CHECK_EQ(s.Body(0).ai_state, 0);
        CHECK(s.Sounds() == (std::vector<uint8_t>{0x53, 0x54, 0x55}));
        CHECK_EQ(CountLogs("isn't liblandstalker's canonical body"), 0u);
    }

    // The stock Orc1 in the frame: the player in its detection box starts the chase (AIState $10,
    // behaviour 6 loaded and run from the next OnTick); point-blank, the swing and its strike
    void CheckStockOrc()
    {
        Reset();
        // 36 pixels north-east of the player, facing it (south-west: ahead is +Y): inside the
        // detection box (ahead $60), inside the pounce's, the standoff's and the retreat's inner
        // boxes and short of the swing's (ahead $20): the chase, the move rolls never made
        Session s(MakeRoomWith({{ORC, 40, 38, 3, true, Facing::SOUTH_WEST, 4}}));
        s.Tick();
        CHECK_EQ(s.Body(0).ai_state, 0x10);
        CHECK_EQ(s.State(0).ptr, Start(6));
        s.Tick(3);
        CHECK_EQ(s.Body(0).ai_state, 0x10);
        CHECK(s.Sounds() == std::vector<uint8_t>{0x56});
        // Point-blank: the swing (AIState $23 or $24), AnimPhase counting to $1E, a hit on the player
        // with the strike
        Session close(MakeRoomWith({{ORC, 40, 39, 3, true, Facing::SOUTH_WEST}}));
        close.Bodies()[1].ai_state = 0x10;
        bool swung = false, hit = false;
        int phase_max = 0;
        for (int i = 0; i < 80; ++i)
        {
            close.Tick();
            const uint8_t state = close.Body(0).ai_state;
            swung |= state == 0x23 || state == 0x24;
            phase_max = std::max<int>(phase_max, close.Body(0).anim_phase);
            const auto& pending = close.session.GetEvents().pending_hit;
            if (pending && pending->attacker == 1 && (pending->code & 0xFC) == 0x40)
            {
                hit = true;
                CHECK(pending->strength == close.Body(0).attack_strength && pending->strength != 0);
            }
        }
        CHECK(swung);
        CHECK(hit);
        CHECK_MSG(phase_max >= 0xF, "the swing's count reached its strike: " + std::to_string(phase_max));
        CHECK_EQ(CountLogs("Enemy AI"), 0u);
        if (std::getenv("AI_DEBUG"))
        {
            for (const std::string& l : logs) std::printf("LOG %s\n", l.c_str());
        }
    }

    // $2B: the B routine (the reset) then OnTick; a type without a routine ticks twice; a routine
    // with no body (CB7's interim) clears IF_HURT and stands, logged
    void CheckRunSpecialAi()
    {
        Reset();
        // The reset counts in AICounter and loads script 5; the tick runs OnTick each frame
        const auto library = MakeLibrary(Body("e:on_tick()", "e.ai_counter = (e.ai_counter + 1) & 0xFF\ne:load_behaviour(5)"));
        Session s(MakeRoomWith({{ORC, 14, 14, SPECIAL}, {ORC2, 26, 14, SPECIAL, false}}), library);
        // The Orc2 hurt, as a hit leaves it before its knockback script's $2B
        s.Bodies().at(2).interact = static_cast<uint8_t>(s.Bodies().at(2).interact | SpriteBody::IF_HURT);
        std::vector<uint8_t> sounds;
        for (int i = 0; i < 4; ++i)
        {
            s.Tick();
            const std::vector<uint8_t> frame = s.Sounds();
            sounds.insert(sounds.end(), frame.begin(), frame.end());
        }
        // The orc: its first tick's OnTick reaches $2B: the reset (script 5), then OnTick (its
        // sound); then script 5 each frame
        CHECK_EQ(s.Body(0).ai_counter, 1);
        CHECK_EQ(std::count(sounds.begin(), sounds.end(), uint8_t{0x55}), 4);
        // The friendly Orc2: its script's $2B has no B routine to run: (CB7's interim) IF_HURT
        // cleared there, standing on the record, logged once
        CHECK(s.State(1).stopped == Stop::NONE);
        CHECK_EQ(CountLogs("runs enemy AI routine Mir's B routine, which the engine has no body for yet"), 1u);
        CHECK(!(s.Body(1).interact & SpriteBody::IF_HURT));
        // The stock Orc1's B routine (StartEnemyChase): the chase (AIState $10, script 6) and its
        // first tick, at once
        Reset();
        Session stock(MakeRoomWith({{ORC, 14, 14, SPECIAL}}));
        stock.Tick();
        CHECK_EQ(stock.Body(0).ai_state, 0x10);
        CHECK(stock.Sounds() == std::vector<uint8_t>{0x56});
        // A type without a routine: OnTick twice, each running $2B again: past MAX_AI_DEPTH the
        // script stops, logged
        Session plain(MakeRoomWith({{PLAIN, 14, 14, SPECIAL, false}}));
        plain.Tick();
        CHECK(plain.State(0).stopped == Stop::FAULT);
        CHECK_EQ(CountLogs("nests more than 16 deep"), 1u);
        CHECK(logs.size() == 1);
    }

    // A failure undoes the tick's writes and the entity stands from then on, logged once; nesting
    // past MAX_AI_DEPTH the same
    void CheckFailures()
    {
        Reset();
        const auto library = MakeLibrary(Body("e.ai_state = 0x55\ne.anim_phase = 9\ne.action = 0x100\ne:load_behaviour(7)\nerror('boom')"));
        Session s(MakeRoomWith({{ORC, 14, 14, 3}, {ORC, 20, 14, 3}}), library);
        s.Tick(3);
        CHECK_EQ(s.Body(0).ai_state, 0);
        CHECK_EQ(s.Body(0).anim_phase, 0);
        CHECK_EQ(s.State(0).ptr, Start(3));
        CHECK_EQ(CountLogs("Enemy AI Orc1 failed: "), 1u);
        // Both stand from then on: not called again
        CHECK(s.session.GetBehaviours().GetEntities().at(0).ai_stopped && s.session.GetBehaviours().GetEntities().at(1).ai_stopped);
        CHECK_EQ(CountLogs("boom"), 1u);
        CHECK(s.Sounds().empty());
        // Depth: the tick's OnTick reaches $2B, whose OnTick reaches $2B again, and so on: the game's
        // stack would overflow; the engine stops the script where the nesting passes MAX_AI_DEPTH
        // (the calls outside it finish: the resets counted)
        Reset();
        const auto deep = MakeLibrary(Body("e.ai_state = 1\ne:on_tick()", "e.ai_counter = (e.ai_counter + 1) & 0xFF"));
        Session d(MakeRoomWith({{ORC, 14, 14, SPECIAL}}), deep);
        d.Tick(2);
        CHECK_EQ(d.Body(0).ai_state, 1);
        CHECK(d.State(0).stopped == Stop::FAULT);
        CHECK_MSG(d.Body(0).ai_counter > 0 && d.Body(0).ai_counter <= script::MAX_AI_DEPTH, std::to_string(d.Body(0).ai_counter));
        CHECK_EQ(CountLogs("nest"), 1u);
    }

    // (EB fix-up, review F-C) A failure undoes the bosses' kit's writes too: AnimCtrl's AC_FRAME_DIRTY
    // (frame_dirty, the pose's refresh) and RepeatPtr's high word, as the next entity's tick sees them
    // the same frame (before UpdateSpriteFrame takes the dirty bit); a tick that doesn't fail keeps them
    void CheckFailuresUndoTheKit()
    {
        const std::string tick = "if e.slot == 1 then log('seen ' .. tostring(entity(0).frame_dirty) .. ' ' .. entity(0).repeat_word .. "
                                 "' ' .. entity(0).anim_ctrl) end\n"
                                 "e.anim_ctrl = 0x83\ne.repeat_word = 0x1234\n";
        Reset();
        Session s(MakeRoomWith({{ORC, 14, 14, 3}, {ORC, 20, 14, 3}}), MakeLibrary(Body(tick + "error('boom')")));
        const uint8_t anim_ctrl = s.Body(0).anim_ctrl;
        s.Tick();
        CHECK_EQ(CountLogs("Lua: seen false 0 " + std::to_string(anim_ctrl)), 1u);
        CHECK_EQ(CountLogs("Lua: seen"), 1u);
        CHECK(!s.session.GetBehaviours().GetEntities().at(0).ai_frame_dirty);
        CHECK_EQ(s.session.GetBehaviours().GetEntities().at(0).ai_repeat_word, 0);
        CHECK_EQ(s.Body(0).anim_ctrl, anim_ctrl);
        // The control: kept
        Reset();
        Session k(MakeRoomWith({{ORC, 14, 14, 3}, {ORC, 20, 14, 3}}), MakeLibrary(Body(tick)));
        k.Tick();
        CHECK_EQ(CountLogs("Lua: seen true 4660 131"), 1u);
        CHECK_EQ(k.session.GetBehaviours().GetEntities().at(0).ai_repeat_word, 0x1234);
    }

    // An edited body runs under limits.ai: a tiny one stops it; the stock body's budget is its own
    void CheckBudgets()
    {
        Reset();
        const auto tiny = MakeLibrary(Body("for i = 1, 1000 do e.ai_state = i & 0xFF end"), {}, 50);
        Session s(MakeRoomWith({{ORC, 14, 14, 3}}), tiny);
        s.Tick(2);
        CHECK_EQ(s.Body(0).ai_state, 0);
        CHECK_EQ(CountLogs("limits.ai"), 2u); // the edited body's notice, and the stop
        Reset();
        const auto stock = MakeLibrary({}, {}, 1);
        Session t(MakeRoomWith({{ORC, 40, 38, 3, true, Facing::SOUTH_WEST, 4}}), stock);
        t.Tick();
        CHECK_EQ(t.Body(0).ai_state, 0x10);
        CHECK(logs.empty());
    }

    // enemy_tick: after each AI tick, the entity's index; its writes undone
    void CheckEnemyTickHook()
    {
        Reset();
        const auto library = MakeLibrary({}, "events.on('enemy_tick', function(i) log('enemy ' .. i .. ' ' .. entity(i).ai_state) "
                                             "entity(i).ai_state = 0x77 end)\nreturn {}\n");
        Session s(MakeRoomWith({{PLAIN, 14, 14, 3}, {ORC, 20, 14, 3}, {ORC, 40, 38, 3, true, Facing::SOUTH_WEST, 4}}), library);
        s.Tick(2);
        CHECK_EQ(CountLogs("Lua: enemy 1 0"), 2u);
        CHECK_EQ(CountLogs("Lua: enemy 2 16"), 2u);
        CHECK_EQ(CountLogs("Lua: enemy 0"), 0u);
        CHECK_EQ(s.Body(1).ai_state, 0);
        CHECK_EQ(s.Body(2).ai_state, 0x10);
        // It observes only: the kit's methods that change the room (a script's tick, a script
        // loaded, a hit) are refused there, since what a tick does outside the journal (a tile
        // swap, a cutscene) wouldn't be undone
        Reset();
        const auto acting = MakeLibrary({}, "events.on('enemy_tick', function(i) local e = entity(i)\n"
                                            "for _, f in ipairs({function() e:on_tick() end, function() e:load_behaviour(5) end, "
                                            "function() e:try_hit_player(0x40, 0x40, 0x40) end}) do\n"
                                            "local ok, err = pcall(f) log('acted ' .. tostring(ok) .. ' ' .. tostring(err)) end end)\nreturn {}\n");
        Session a(MakeRoomWith({{ORC, 20, 14, 3}}), acting);
        a.Tick();
        CHECK_EQ(CountLogs("acted false"), 3u);
        CHECK_EQ(CountLogs("isn't available in the enemy_tick hook"), 3u);
        CHECK(a.Sounds() == std::vector<uint8_t>{0x53}); // the AI's own OnTick only
        // (EB fix-up) And the effect tiles and the colours, the room's (as the CRAM writes are)
        Reset();
        const auto effects = MakeLibrary({}, "events.on('enemy_tick', function(i)\n"
                                             "for _, f in ipairs({function() ai.load_sword_effect(0xF180, 2) end, "
                                             "function() ai.load_projectile_palette(1) end}) do\n"
                                             "local ok, err = pcall(f) log('acted ' .. tostring(ok) .. ' ' .. tostring(err)) end end)\nreturn {}\n");
        Session v(MakeRoomWith({{ORC, 20, 14, 3}}), effects);
        v.Tick();
        CHECK_EQ(CountLogs("acted false"), 2u);
        CHECK_EQ(CountLogs("e:load_sword_effect isn't available in the enemy_tick hook"), 1u);
        CHECK_EQ(CountLogs("e:load_projectile_palette isn't available in the enemy_tick hook"), 1u);
    }

    // A mod's routine's reset that the frame's total (limits.dispatch) stops isn't run that frame:
    // $2B doesn't move the script on, so the next frame reaches it again (not a FAULT)
    void CheckSpecialOutOfTheTotal()
    {
        Reset();
        auto library = std::make_shared<script::ScriptLibrary>(
            *MakeLibrary(Body("e:on_tick()", "N = (N or 0) + 1\nif N == 1 then for i = 1, 1000000 do end end\ne:load_behaviour(5)")));
        library->limits.dispatch = 20000;
        Session s(MakeRoomWith({{ORC, 14, 14, SPECIAL, false}}), library);
        s.Tick();
        CHECK(s.State(0).stopped != Stop::FAULT);
        CHECK_EQ(s.State(0).ptr, Start(SPECIAL));
        CHECK(s.Sounds().empty());
        s.Tick();
        CHECK(s.State(0).stopped != Stop::FAULT);
        CHECK(s.Sounds() == std::vector<uint8_t>{0x55});
        CHECK_EQ(CountLogs("B routine (behaviour command $2B) failed"), 0u);
    }

    // e:set_position's X byte is what the walks read of the slot: with bit 7 set the sprite list ends
    // there (the entities from it on don't run, from that very frame), $7F parks it (it alone doesn't
    // run), and a cell over an end reopens the list. And a spawn into an end slot undone with its AI
    // call leaves the slot after it, at cell (0, 0), as it was: InitSpawnedSprite's $FFFF there
    // (CloseListAfterSpawn) goes too
    void CheckPlacesAndListEnd()
    {
        Reset();
        const auto library = MakeLibrary(Body("N = (N or 0) + 1\n"
                                              "local x = ({[2] = 0xFE8, [4] = 0x148, [5] = 0x7F8, [6] = 0x148})[N]\n"
                                              "if x then entity(1):set_position(x, 0xE8) end"));
        Session s(MakeRoomWith({{ORC, 14, 14, 3}, {PLAIN, 20, 14, 4}, {PLAIN, 26, 14, 5}}), library);
        const std::vector<uint8_t> both{0x54, 0x55}, none, last{0x55};
        const struct
        {
            const std::vector<uint8_t>& sounds;
            std::size_t length;
            SpriteBody::Parked parked;
        } frames[] = {{both, 3, SpriteBody::Parked::NO}, {none, 1, SpriteBody::Parked::NO}, {none, 1, SpriteBody::Parked::NO},
                      {both, 3, SpriteBody::Parked::NO}, {last, 3, SpriteBody::Parked::X}, {both, 3, SpriteBody::Parked::NO}};
        int frame = 0;
        for (const auto& want : frames)
        {
            s.Tick();
            const std::string what = "set_position frame " + std::to_string(++frame);
            CHECK_MSG(s.Sounds() == want.sounds, what + ": the scripts that ran");
            CHECK_MSG(s.session.ListLength() == want.length, what + ": ListLength " + std::to_string(s.session.ListLength()));
            CHECK_MSG(s.Body(1).parked == want.parked && s.Body(1).list_end == (want.length == 1), what + ": the slot");
        }
        CHECK(logs.empty() || CountLogs("Enemy AI Orc1 failed") == 0);

        for (const bool fails : {false, true})
        {
            Reset();
            const auto spawner = MakeLibrary(Body("N = (N or 0) + 1\nif N == 1 then log('spawned ' .. tostring(e:spawn_projectile(1, 0x100)))\n" +
                                                  std::string(fails ? "error('broken')\n" : "") + "end"));
            Session u(MakeRoomWith({{ORC, 14, 14, 3}, {PLAIN, 20, 14, 4}, {PLAIN, 26, 14, 5}}), spawner);
            auto rules = std::make_shared<combat::SpawnRules>();
            rules->projectile_types = {static_cast<uint8_t>(PLAIN)};
            rules->projectile_behaviour = 6;
            u.session.SetSpawnRules(rules);
            u.session.EndSpriteList(1);
            SpriteBody& after = u.Bodies().at(3);
            after.cell_x = after.cell_y = 0;
            after.centre_x = after.centre_y = 8;
            u.Tick();
            CHECK_EQ(CountLogs("spawned true"), 1u);
            CHECK_EQ(CountLogs("Enemy AI Orc1 failed"), fails ? 1u : 0u);
            CHECK_EQ(u.Body(1).list_end, fails);
            CHECK_EQ(u.Body(2).list_end, !fails);
            CHECK_EQ(u.session.ListLength(), fails ? 1u : 2u);
        }
    }

    // A routine that loads a script and doesn't tick it: the body's behaviour word (BehavCmd and
    // BehavParam, which collision reads) is the new script's at once, as LoadSpriteBehaviour writes it
    void CheckLoadedWord()
    {
        Reset();
        const auto library = MakeLibrary(Body("e:load_behaviour(5)"));
        Session s(MakeRoomWith({{ORC, 14, 14, 3}}), library);
        s.Tick();
        CHECK_EQ(s.State(0).ptr, Start(5));
        CHECK_EQ(s.Body(0).behaviour_param, s.State(0).Word());
        CHECK_EQ(s.Body(0).behaviour_param, 0x5502); // PlaySound $55
    }

    // The level 11 kit's fields (CB8A): behaviour_param, BehavParam's byte (the script's, read only:
    // Lizard3's and Skeleton3's rushes read it), and invulnerable, CombatFlags' CF_INVINCIBLE (the
    // Skeletons' blocks set it, their chase clears it)
    void CheckKitFields()
    {
        Reset();
        // Each tick: the script ticked, its param kept in AICounter; CF_INVINCIBLE set on odd
        // ticks, cleared on even ones (AIState counting them)
        const auto library = MakeLibrary(Body("e:on_tick()\ne.ai_counter = e.behaviour_param\n"
                                              "e.ai_state = e.ai_state + 1\ne.invulnerable = e.ai_state % 2 == 1"));
        Session s(MakeRoomWith({{ORC, 14, 14, 3}}), library);
        for (int tick = 1; tick <= 4; ++tick)
        {
            s.Tick();
            CHECK_EQ(s.Body(0).ai_state, tick);
            CHECK_EQ(s.Body(0).ai_counter, s.State(0).param);
            CHECK_EQ(s.Body(0).combat_flags & SpriteBody::CF_INVINCIBLE, tick % 2 == 1 ? SpriteBody::CF_INVINCIBLE : 0);
        }
        CHECK_MSG(s.State(0).param != 0, "the script's param");
        CHECK(logs.size() == 1); // the edited body's notice
        // A read of the flag: set by the body, read back
        Reset();
        const auto read = MakeLibrary(Body("e.invulnerable = true\ne.ai_state = e.invulnerable and 7 or 9"));
        Session r(MakeRoomWith({{ORC, 14, 14, 3}}), read);
        r.Tick();
        CHECK_EQ(r.Body(0).ai_state, 7);
        // behaviour_param is the script's: a write fails the tick
        Reset();
        const auto write = MakeLibrary(Body("e.behaviour_param = 3"));
        Session w(MakeRoomWith({{ORC, 14, 14, 3}}), write);
        w.Tick();
        CHECK_EQ(CountLogs("Enemy AI Orc1 failed: "), 1u);
        CHECK_EQ(CountLogs("behaviour_param"), 1u);
    }

    // The level 11 kit's fields for CB8C's routines: behaviour_command, BehavParam's low byte (BehavCmd,
    // the script's command: a bubble rolls only with the word 0), read only; an entity's
    // walk_backwards (CombatFlags' CF_WALK_BACKWARDS: a unicorn's dodge) and previous_action
    // (PrevAction: a ninja's stance frame, a bubble's $FFFF) written by the AI
    void CheckKitFieldsCB8C()
    {
        Reset();
        // (each write read back: AIState counts the ticks only while they read back)
        const auto library = MakeLibrary(Body("e:on_tick()\ne.ai_counter = e.behaviour_command\n"
                                              "e.previous_action = 0x1234\ne.walk_backwards = e.ai_state % 2 == 0\n"
                                              "local ok = e.previous_action == 0x1234 and e.walk_backwards == (e.ai_state % 2 == 0)\n"
                                              "e.ai_state = e.ai_state + (ok and 1 or 100)"));
        Session s(MakeRoomWith({{ORC, 14, 14, 3}}), library);
        bool command = false;
        for (int tick = 1; tick <= 4; ++tick)
        {
            s.Tick();
            CHECK_EQ(s.Body(0).ai_state, tick);
            CHECK_EQ(s.Body(0).ai_counter, s.State(0).cmd);
            command = command || s.State(0).cmd != 0;
            CHECK_EQ(s.Body(0).combat_flags & SpriteBody::CF_WALK_BACKWARDS, tick % 2 == 1 ? SpriteBody::CF_WALK_BACKWARDS : 0);
        }
        CHECK_MSG(command, "the script's command");
        CHECK(logs.size() == 1); // the edited body's notice
        // A ninja's stance frame: QueuedAction's low byte $FF with PrevAction written ($40), and
        // UpdateSpriteFrame's _pickupFrame clears PrevAction (after taking QueuedAction into it)
        Reset();
        const auto stance = MakeLibrary(Body("e.previous_action = 0x40\ne.action = 0xFF"));
        Session p(MakeRoomWith({{ORC, 14, 14, 3}}), stance);
        p.Tick();
        CHECK_EQ(p.Body(0).action, 0xFF);
        CHECK_EQ(p.Body(0).prev_action, 0);
        // behaviour_command is the script's: a write fails the tick
        Reset();
        const auto write = MakeLibrary(Body("e.behaviour_command = 3"));
        Session w(MakeRoomWith({{ORC, 14, 14, 3}}), write);
        w.Tick();
        CHECK_EQ(CountLogs("Enemy AI Orc1 failed: "), 1u);
        CHECK_EQ(CountLogs("behaviour_command"), 1u);
    }

    // The stock AI under the archive's data: its scripts reaching $2B inside $2B past MAX_AI_DEPTH
    // stop the $2B's script there (logged, naming the command), not the stock body (no "engine bug")
    void CheckStockFaults()
    {
        Reset();
        chase_special = true;
        Session s(MakeRoomWith({{ORC, 14, 14, SPECIAL}}));
        chase_special = false;
        s.Tick();
        CHECK(s.State(0).stopped == Stop::FAULT);
        CHECK_EQ(CountLogs("(behaviour command $2B): on_tick nests more than 16 deep"), 1u);
        CHECK_EQ(CountLogs("an engine bug"), 0u);
        CHECK(!s.session.GetBehaviours().GetEntities().at(0).ai_stopped);
    }

    // No AI bodies (the archive's entities/enemy_ai/ unreadable): AI entities stand, logged once
    void CheckNoBodies()
    {
        Reset();
        auto library = std::make_shared<script::ScriptLibrary>(*MakeLibrary());
        library->ai_bodies.clear();
        library->ai_error = "The enemy AI (entities/enemy_ai/) in test can't be read: gone";
        Session s(MakeRoomWith({{ORC, 14, 14, 3}, {ORC, 20, 14, 3}}), library);
        s.Tick(3);
        CHECK(s.Sounds().empty());
        CHECK_EQ(CountLogs("run enemy AI routine Orc1 in the game"), 1u);
        CHECK_EQ(CountLogs("can't be read: gone"), 1u);
    }
}

int main()
{
    if (std::getenv("AI_DEBUG"))
    {
        check::print_limit = 1000;
    }
    CheckDispatch();
    CheckStockOrc();
    CheckRunSpecialAi();
    CheckFailures();
    CheckFailuresUndoTheKit();
    CheckBudgets();
    CheckEnemyTickHook();
    CheckSpecialOutOfTheTotal();
    CheckLoadedWord();
    CheckPlacesAndListEnd();
    CheckKitFields();
    CheckKitFieldsCB8C();
    CheckNoBodies();
    CheckStockFaults();
    std::printf("enemy_ai_engine_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
