// conditions_engine_test: the engine's WaitForCondition ($36, src/BehaviourConditions.cpp: the
// conditions' evaluator, conditions/ConditionEval.h, over EngineWorld) in UpdateEntities
// (EntityBehaviours::Run), on hand-made rooms. Needs no ROM or archive: the game's 140 conditions are
// liblandstalker's golden set (its tests/data/conditions, the argument), as the engine reads an
// archive's (ConditionFiles::Read).
// - the mapping (design §6.3): for every condition, random engine states (the room's bodies, the
//   flags, the items, $74's memory) mapped into the game's RAM, the engine's run against the
//   reference evaluator over that RAM (tests/conditions/RamWorld.h, which condition_archive_test
//   checks against the releases' own handlers): met or not, every body field and flag written, the
//   memory, the sounds; and, with the engine's mask of what it keeps, the same stops;
// - met: on 2 and the next command in the same tick (two waits chained); not met: the record kept;
// - a switch ($01 / $1E) going round with a body on it and off it;
// - room order: $00 twice in a tick (both met, both sound), and each waiter after an earlier one's
//   writes;
// - $36's latch and $21's cases;
// - $74's memory: kept from tick to tick and through a room load, not kept by a room value;
// - no cap: 40 entities, the 35th deciding;
// - a tick undone (a same-tick loop) undoes the condition's writes: a flag, a body, the memory, a
//   sound;
// - a condition that reads what the engine doesn't keep ($02's health) stops UNSUPPORTED, its writes
//   undone, logged once naming it; one whose answer doesn't hang on it is answered ($02 with no
//   hostile entity, or with every hostile one parked: a term that reads what the engine lacks is
//   passed over where another decides, $02's and $62's parked);
// - a slot past the room's reads as a cleared slot (logged);
// - the debug view (EntityBehaviours::Describe with the bodies: cond::Explain), and a run without
//   it building no text: no heap allocation for a body scan of 40 entities;
// - the controller playback (g_ControllerPlayback: the session's ControllerPlayback): EngineWorld
//   keeps it (PLAYBACK, its word) with one and not without, as EngineMask.h has it; 9, 23, 72 and
//   113 met and not met as the reference has them; without a playback they stop (but where another
//   term decides).
// Exits 1 if a check fails.
#include "../collision/Check.h"

#include "BehaviourContext.h"
#include "ConditionFiles.h"
#include "ControllerPlayback.h"
#include "EngineMask.h"
#include "EngineWorld.h"
#include "RamWorld.h"
#include "SpawnRecord.h"
#include "conditions/ConditionEval.h"
#include "state/GameRules.h"
#include "state/GameState.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

// Heap allocations, counted while g_count_allocations is set (CheckNoAllocations). Not inlined: a
// caller would otherwise see a new-expression's memory go to free (-Wmismatched-new-delete)
#if defined(__GNUC__)
#define NOT_INLINED __attribute__((noinline))
#else
#define NOT_INLINED
#endif
namespace
{
    bool g_count_allocations = false;
    long g_allocations = 0;
}
NOT_INLINED void* operator new(std::size_t size)
{
    if (g_count_allocations)
    {
        ++g_allocations;
    }
    if (void* p = std::malloc(size ? size : 1))
    {
        return p;
    }
    throw std::bad_alloc();
}
NOT_INLINED void* operator new[](std::size_t size)
{
    return operator new(size);
}
NOT_INLINED void operator delete(void* p) noexcept
{
    std::free(p);
}
NOT_INLINED void operator delete[](void* p) noexcept
{
    std::free(p);
}
NOT_INLINED void operator delete(void* p, std::size_t) noexcept
{
    std::free(p);
}
NOT_INLINED void operator delete[](void* p, std::size_t) noexcept
{
    std::free(p);
}

namespace
{
    using Stop = BehaviourState::Stop;
    using cond_oracle::Body;
    using cond_oracle::RamState;
    namespace ram = cond_oracle::ram;
    namespace field = cond_oracle::field;

    constexpr uint16_t TYPE = 1;

    // Command bytes (WaitForCondition's the game's, the others made up: bindings go by name)
    enum Cmd : uint8_t
    {
        PAUSE = 0x00,
        GOTO = 0x01,
        PLAY_SOUND = 0x02,
        WAIT = 0x36,
    };
    BehaviourProgram::Commands MakeCommands()
    {
        BehaviourProgram::Commands c;
        c[PAUSE] = BehaviourProgram::Command{"Pause", 2, 0};
        c[GOTO] = BehaviourProgram::Command{"GoToInstruction", 2, 1};
        c[PLAY_SOUND] = BehaviourProgram::Command{"PlaySound", 2, 0};
        c[WAIT] = BehaviourProgram::Command{"WaitForCondition", 2, 0};
        return c;
    }

    // Script n (0-255): WaitForCondition n, Pause 0. HALT: Pause 0. SWITCH: WaitForCondition 1,
    // PlaySound $41, WaitForCondition 30, PlaySound $42, GoToInstruction 0. LOOP: WaitForCondition
    // LOOP_ID, GoToInstruction 0. CHAIN: WaitForCondition 210, WaitForCondition 211, PlaySound $43,
    // Pause 0.
    constexpr uint16_t HALT = 256, SWITCH = 257, LOOP = 258, CHAIN = 259, SCRIPTS = 260;
    constexpr uint8_t LOOP_ID = 220;
    BehaviourProgram MakeProgram()
    {
        std::vector<std::size_t> lengths;
        std::vector<uint8_t> bytes;
        for (uint16_t n = 0; n < SCRIPTS; ++n)
        {
            std::vector<uint8_t> s;
            switch (n)
            {
            case HALT: s = {PAUSE, 0}; break;
            case SWITCH: s = {WAIT, 1, PLAY_SOUND, 0x41, WAIT, 30, PLAY_SOUND, 0x42, GOTO, static_cast<uint8_t>(-8)}; break;
            case LOOP: s = {WAIT, LOOP_ID, GOTO, static_cast<uint8_t>(-2)}; break;
            case CHAIN: s = {WAIT, 210, WAIT, 211, PLAY_SOUND, 0x43, PAUSE, 0}; break;
            default: s = {WAIT, static_cast<uint8_t>(n), PAUSE, 0}; break;
            }
            lengths.push_back(s.size());
            bytes.insert(bytes.end(), s.begin(), s.end());
        }
        return BehaviourProgram(lengths, bytes, MakeCommands());
    }

    std::vector<std::string> logs;
    std::size_t CountLogs(const std::string& part)
    {
        return static_cast<std::size_t>(std::count_if(logs.begin(), logs.end(), [&part](const std::string& message) {
            return message.find(part) != std::string::npos;
        }));
    }

    std::shared_ptr<GameState> MakeState()
    {
        GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100};
        return std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 9; });
    }

    // A room of count entities, each on a script, behaviours over conditions, a game state
    struct Room
    {
        std::shared_ptr<BehaviourData> data;
        std::shared_ptr<GameState> state;
        std::shared_ptr<ControllerPlayback> playback = std::make_shared<ControllerPlayback>();
        EntityBehaviours behaviours;
        SpriteList bodies;
        RoomGraphics room;
        GameRandom random;
        PendingHit hit;
        CollisionRules rules{};

        Room(const Cond::ConditionSet& conditions, const std::vector<uint16_t>& scripts, std::shared_ptr<GameState> state_in = MakeState())
            : state(std::move(state_in))
        {
            BehaviourSpawnRules spawn;
            spawn.item_behaviour = HALT;
            spawn.stagger_behaviour = SCRIPTS; // None
            data = std::make_shared<BehaviourData>(BehaviourData{MakeProgram(), spawn, {}, 0, {}});
            data->conditions = conditions;
            auto spawn_rules = std::make_shared<EntitySpawnRules>();
            spawn_rules->first_item_type = 0xC0;
            behaviours = EntityBehaviours(EntityBehaviours::Data{data, spawn_rules, nullptr,
                                                                 [](const std::string& message) { logs.push_back(message); }});
            room.info.index = 1;
            room.info.name = "Test";
            bodies.assign(scripts.size() + 1, SpriteBody{});
            for (std::size_t k = 0; k < scripts.size(); ++k)
            {
                RoomEntity entity;
                entity.type = TYPE;
                entity.behaviour = scripts[k];
                room.entities.push_back(entity);
                // Each on a cell of its own, nothing under it
                SpriteBody& body = bodies[k + 1];
                body.cell_x = 10 + static_cast<int>(k % 8) * 3;
                body.cell_y = 10 + static_cast<int>(k / 8) * 3;
                body.centre_x = static_cast<uint16_t>(body.cell_x * 16 + 8);
                body.centre_y = static_cast<uint16_t>(body.cell_y * 16 + 8);
            }
            bodies[0].cell_x = bodies[0].cell_y = 60;
            // The records as the room's load leaves them: the scripts loaded, the spawns where the bodies are
            const std::vector<BehaviourState> loaded = EntityBehaviours::LoadSpawnScripts(*data, spawn_rules.get(), room, nullptr);
            std::vector<SpawnRecord> records(room.entities.size());
            for (std::size_t k = 0; k < records.size(); ++k)
            {
                const SpriteBody& body = bodies[k + 1];
                records[k].type = room.entities[k].type;
                records[k].script = loaded[k];
                records[k].init_script = loaded[k];
                records[k].init = EntityBehaviours::Entity::Spawn{body.cell_x, body.cell_y, 8, 8, body.facing, body.size, body.height,
                                                                  body.graphic, body.interact, body.box.z, body.combat_flags};
            }
            behaviours.Reset(room, records, bodies);
            behaviours.SetFlags(state ? &state->flags : nullptr);
            EntityBehaviours::Session session{state.get(), nullptr, 1, 0, 0, playback.get()};
            session.enemy_damage = state != nullptr; // (CB7: as play has it)
            behaviours.SetSession(session);
        }
        // A session without the enemy damage (CB7's): no entity's health is kept
        void WithoutEnemyDamage()
        {
            EntityBehaviours::Session session = behaviours.GetSession();
            session.enemy_damage = false;
            behaviours.SetSession(session);
        }
        void Run()
        {
            behaviours.Run(bodies, [](int, int) -> uint16_t { return 0; }, random, hit, rules, 0);
        }
        const BehaviourState& State(std::size_t k) const { return behaviours.GetEntities().at(k).state; }
        uint32_t Start(uint16_t script) const { return data->program.GetScriptStart(script); }
        // Whether entity k's wait was met (its script on to Pause 0)
        bool Met(std::size_t k) const { return State(k).cmd == PAUSE; }
    };

    // The golden set, read as the engine reads an archive's
    Cond::ConditionSet ReadGolden(const std::filesystem::path& dir)
    {
        return ConditionFiles::Read(
            [&dir](const std::string& path) -> std::optional<std::string> {
                const std::string folder = ConditionFiles::FOLDER;
                if (path.rfind(folder, 0) != 0)
                {
                    return std::nullopt;
                }
                std::ifstream in(dir / path.substr(folder.size()), std::ios::binary);
                if (!in)
                {
                    return std::nullopt;
                }
                std::stringstream text;
                text << in.rdbuf();
                return text.str();
            },
            dir.string());
    }

    // A condition parsed from YAML as a file of the archive would be (Index id)
    Cond::Condition Parse(int id, const std::string& yaml)
    {
        char name[32];
        std::snprintf(name, sizeof(name), "Condition%03d", id);
        const std::string file = std::string(name) + ".yaml";
        const Cond::ConditionSet set = ConditionFiles::Read(
            [&](const std::string& path) -> std::optional<std::string> {
                if (path == ConditionFiles::INDEX)
                {
                    return "conditions:\n  - " + std::string(name) + "\n";
                }
                if (path == std::string(ConditionFiles::FOLDER) + file)
                {
                    return "Index: " + std::to_string(id) + "\n" + yaml;
                }
                return std::nullopt;
            },
            "test");
        return set.conditions.at(id);
    }

    // ---------------------------------------------------------------------------------------------
    // The mapping: engine states into the game's RAM

    class Rng
    {
    public:
        explicit Rng(uint64_t seed) : state(seed) {}
        uint32_t Below(uint32_t n)
        {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            return n == 0 ? 0 : static_cast<uint32_t>(state % n);
        }
        bool Chance(uint32_t percent) { return Below(100) < percent; }

    private:
        uint64_t state;
    };

    // What a condition names: its numbers (for states near them), its fixed slots (the room must
    // have them: past it the engine reads a cleared slot where the game's table has its end marker),
    // its flags and items
    struct Names
    {
        std::vector<int64_t> numbers;
        std::vector<std::pair<int64_t, int64_t>> cells;
        int max_slot = -1;
        std::set<int64_t> flags, items;
    };
    void Collect(const Cond::Comparison& c, Names& n)
    {
        for (const Cond::Operand& o : c.operands)
        {
            if (o.kind == Cond::Operand::Kind::NUMBER)
            {
                n.numbers.push_back(o.number);
            }
            else if (o.kind == Cond::Operand::Kind::CELL)
            {
                n.cells.emplace_back(o.number, o.y);
            }
            else if (o.reference.base == Cond::Reference::Base::ENTITY)
            {
                n.max_slot = std::max<int>(n.max_slot, static_cast<int>(o.reference.slot));
            }
        }
    }
    void Collect(const Cond::Test& t, Names& n)
    {
        for (const Cond::Test& c : t.children)
        {
            Collect(c, n);
        }
        for (const Cond::FieldTest& f : t.fields)
        {
            Collect(f.comparison, n);
            if (f.field == Cond::Field::STANDING_ON)
            {
                for (const Cond::Operand& o : f.comparison.operands)
                {
                    n.max_slot = std::max<int>(n.max_slot, static_cast<int>(o.number));
                }
            }
        }
        if (t.kind == Cond::Test::Kind::ENTITY)
        {
            n.max_slot = std::max<int>(n.max_slot, static_cast<int>(t.slot));
        }
        if (t.slots)
        {
            for (const int64_t s : *t.slots)
            {
                n.max_slot = std::max<int>(n.max_slot, static_cast<int>(s));
            }
        }
        n.flags.insert(t.set.begin(), t.set.end());
        n.flags.insert(t.clear.begin(), t.clear.end());
        if (t.kind == Cond::Test::Kind::ITEM)
        {
            n.items.insert(t.item);
            if (t.count)
            {
                Collect(*t.count, n);
            }
        }
        for (const Cond::PlaybackTest& p : t.playback)
        {
            Collect(p.comparison, n);
        }
        for (const Cond::MemoryTest& m : t.memory)
        {
            Collect(m.comparison, n);
        }
    }
    void Collect(const std::vector<Cond::Action>& actions, Names& n)
    {
        for (const Cond::Action& a : actions)
        {
            if (a.kind == Cond::Action::Kind::SET_FLAG || a.kind == Cond::Action::Kind::CLEAR_FLAG)
            {
                n.flags.insert(a.value);
            }
            if (a.target == Cond::Action::Target::ENTITY)
            {
                n.max_slot = std::max<int>(n.max_slot, static_cast<int>(a.slot));
            }
            for (const int64_t s : a.slots)
            {
                n.max_slot = std::max<int>(n.max_slot, static_cast<int>(s));
            }
            for (const Cond::Test& t : a.test)
            {
                Collect(t, n);
            }
            Collect(a.then, n);
            Collect(a.otherwise, n);
        }
    }

    // A number near one the condition names, or any in [0, limit)
    int64_t Near(Rng& rng, const Names& n, int64_t limit)
    {
        if (!n.numbers.empty() && rng.Chance(60))
        {
            const int64_t v = n.numbers[rng.Below(static_cast<uint32_t>(n.numbers.size()))] + static_cast<int64_t>(rng.Below(3)) - 1;
            if (v >= 0 && v < limit)
            {
                return v;
            }
        }
        return rng.Below(static_cast<uint32_t>(limit));
    }

    // A body of the engine's at random, as the game's RAM can hold it (cells below $7F, but parked)
    void RandomBody(Rng& rng, const Names& n, SpriteBody& b, int count, bool player, bool waiter)
    {
        b.cell_x = static_cast<int>(Near(rng, n, 0x7F));
        b.cell_y = static_cast<int>(Near(rng, n, 0x7F));
        if (!n.cells.empty() && rng.Chance(40))
        {
            const auto& cell = n.cells[rng.Below(static_cast<uint32_t>(n.cells.size()))];
            b.cell_x = static_cast<int>(cell.first);
            b.cell_y = static_cast<int>(cell.second);
        }
        b.centre_x = static_cast<uint16_t>(b.cell_x * 16 + Near(rng, n, 16));
        b.centre_y = static_cast<uint16_t>(b.cell_y * 16 + Near(rng, n, 16));
        b.parked = SpriteBody::Parked::NO;
        if (!player && !waiter && rng.Chance(15))
        {
            b.parked = rng.Chance(50) ? SpriteBody::Parked::X : SpriteBody::Parked::XY;
            b.cell_x = 0x7F;
            b.cell_y = b.parked == SpriteBody::Parked::XY ? 0x7F : b.cell_y;
        }
        b.box.z = static_cast<uint16_t>(Near(rng, n, 0x400));
        b.box.z_end = static_cast<uint16_t>(rng.Chance(50) ? Near(rng, n, 0x100) : rng.Below(0x10000));
        b.floor_height = static_cast<uint8_t>(rng.Chance(40) ? (b.box.z & 0xFF) : Near(rng, n, 0x100));
        b.facing = static_cast<uint8_t>(rng.Below(4) << 6);
        b.size = static_cast<uint8_t>(rng.Below(0x40) & 0x3E);
        b.action = static_cast<uint16_t>(rng.Chance(40) ? 0 : rng.Chance(50) ? Near(rng, n, 0x10000) : rng.Below(0x10000));
        // PrevAction, often the action (as a frame leaves it), and a chest index (AIState)
        b.prev_action = static_cast<uint16_t>(rng.Chance(30) ? b.action : rng.Chance(40) ? 0 : rng.Below(0x10000));
        b.ai_state = static_cast<uint8_t>(rng.Below(0x100));
        b.interact = static_cast<uint8_t>(rng.Below(0x100));
        b.fall_rate = static_cast<uint8_t>(rng.Below(0x100));
        b.jump_rate = static_cast<uint8_t>(rng.Below(0x100));
        b.ground = static_cast<uint16_t>(rng.Below(0x10000));
        if ((b.ground & 0x3F) == 0x07)
        {
            b.ground ^= 1; // Not a pit: an entity would despawn there before its script (OnTick)
        }
        b.state_flags = static_cast<uint8_t>(rng.Chance(50) ? 0 : rng.Below(0x100));
        // Neither carried nor grabbed: such an entity follows the player before its script
        // (OnTick's UpdateCarriedSpritePos), which the reference doesn't run
        b.state_flags = static_cast<uint8_t>(b.state_flags & ~(SpriteBody::SF_CARRIED | SpriteBody::SF_GRABBED));
        b.combat_flags = static_cast<uint8_t>(rng.Below(0x100));
        b.underneath = rng.Chance(40) ? -1 : static_cast<int>(rng.Below(static_cast<uint32_t>(count + 1)));
        b.box.x_start = static_cast<uint16_t>(rng.Below(0x10000));
        b.box.x_end = static_cast<uint16_t>(rng.Below(0x10000));
    }

    // A body into its sprite slot of the game's RAM (entity.inc's offsets)
    void MapBody(const SpriteBody& b, Body r, uint16_t type)
    {
        // (The list's run-time end: UnlockDoor's $FFFF over its X:Y)
        r.SetCell(b.list_end ? uint8_t{0xFF} : static_cast<uint8_t>(b.cell_x), b.list_end ? uint8_t{0xFF} : static_cast<uint8_t>(b.cell_y));
        r.SetSub(static_cast<uint8_t>(b.centre_x & 15), static_cast<uint8_t>(b.centre_y & 15));
        r.SetU8(field::ROTATION_AND_SIZE, static_cast<uint8_t>(b.facing | b.size));
        r.SetStateFlags(b.state_flags);
        r.SetInteractFlags(b.interact);
        r.SetZ(b.box.z);
        r.SetU16(field::CENTRE_X, b.centre_x);
        r.SetU16(field::CENTRE_Y, b.centre_y);
        r.SetU16(field::HITBOX_X_START, b.box.x_start);
        r.SetU16(field::HITBOX_X_END, b.box.x_end);
        r.SetFallRate(b.fall_rate);
        r.SetJumpRate(b.jump_rate);
        r.SetU16(0x22, b.ground); // GroundHeight:GroundType
        r.SetAction(b.action);
        r.SetPrevAction(b.prev_action);
        r.SetChestIndex(b.ai_state);
        r.SetUnderneath(b.underneath < 0 ? uint16_t{0xFFFF} : static_cast<uint16_t>(b.underneath * ram::SPRITE_SIZE));
        r.SetCombatFlags(b.combat_flags);
        r.SetFloorHeight(b.floor_height);
        r.SetHitBoxZEnd(b.box.z_end);
        r.SetU16(0x3A, type); // Dialogue
    }

    void MapState(const Room& room, int count, RamState& ram_state)
    {
        ram_state.SetEntityCount(count);
        ram_state.SetPlayback(room.playback->Word());
        MapBody(room.bodies[0], ram_state.Player(), 0);
        for (int k = 0; k < count; ++k)
        {
            MapBody(room.bodies[static_cast<std::size_t>(k + 1)], ram_state.Entity(k), TYPE);
        }
        for (int id = 0; id < ram::FLAG_BYTES * 8; ++id)
        {
            ram_state.SetFlag(id, room.state->flags.IsSet(static_cast<uint16_t>(id)));
        }
        for (uint16_t item = 0; item < 0x40; ++item)
        {
            ram_state.SetItemNibble(item, room.state->inventory.Stored(item));
        }
        // g_ChestOpenFlags: the chest indices a byte can name
        for (int chest = 0; chest < 0x100; ++chest)
        {
            ram_state.SetChestOpened(chest, room.state->chests.IsSet(static_cast<uint16_t>(chest)));
        }
        const auto memory = room.state->transient.values.find(cond::MemoryKey(0x74, "last_pos"));
        int64_t x = 0, y = 0;
        if (memory != room.state->transient.values.end())
        {
            cond::UnpackCell(memory->second, x, y);
        }
        ram_state.ram.SetU8(ram::TRIGGER_SPRITE2_LAST_POS, static_cast<uint8_t>(x));
        ram_state.ram.SetU8(ram::TRIGGER_SPRITE2_LAST_POS + 1, static_cast<uint8_t>(y));
    }

    struct Tally
    {
        int met = 0, not_met = 0, stopped = 0, compared = 0;
    };

    void CheckMapping(const Cond::ConditionSet& golden)
    {
        logs.clear();
        constexpr int STATES = 400;
        constexpr uint32_t ENGINE = engine_mask::ENGINE;
        int conditions = 0, both = 0, ended = 0;
        std::string one_sided;
        for (const auto& [id, condition] : golden.conditions)
        {
            Names names;
            for (const Cond::Case& c : condition.cases)
            {
                Collect(c.when, names);
                Collect(c.actions, names);
            }
            Rng rng(0x5EED0000ull + static_cast<uint64_t>(id) * 7919u);
            Tally tally;
            for (int i = 0; i < STATES; ++i)
            {
                const int count = std::max<int>(names.max_slot + 1, 1 + static_cast<int>(rng.Below(15)));
                const int self = static_cast<int>(rng.Below(static_cast<uint32_t>(count)));
                std::vector<uint16_t> scripts(static_cast<std::size_t>(count), HALT);
                scripts[static_cast<std::size_t>(self)] = static_cast<uint16_t>(id);
                Room room(golden, scripts);
                for (int k = 0; k <= count; ++k)
                {
                    RandomBody(rng, names, room.bodies[static_cast<std::size_t>(k)], count, k == 0, k == self + 1);
                }
                // Now and then the list ended at run time at an entity after the one that runs the
                // condition (UnlockDoor's $FFFF over its X:Y): "every entity" stops before it, its X
                // and Y read $FF (the reference: the RAM's negative X byte)
                if (self + 1 < count && rng.Chance(15))
                {
                    const int end = self + 1 + static_cast<int>(rng.Below(static_cast<uint32_t>(count - self - 1)));
                    room.bodies[static_cast<std::size_t>(end + 1)].list_end = true;
                    ++ended;
                }
                for (uint16_t flag = 0; flag < 512; ++flag)
                {
                    room.state->flags.Set(flag, names.flags.contains(flag) ? rng.Chance(70) : rng.Chance(10));
                }
                for (uint16_t item = 0; item < 0x40; ++item)
                {
                    if (names.items.contains(item) ? rng.Chance(80) : rng.Chance(20))
                    {
                        const int quantity = static_cast<int>(rng.Below(5)) - 1; // -1: never carried
                        room.state->inventory.SetQuantity(item, quantity);
                    }
                }
                // g_ControllerPlayback: off, the lock, or a step (buttons, timer)
                const uint32_t pick = rng.Below(4);
                const uint16_t word = pick == 0 ? 0 : pick == 1 ? ControllerPlayback::LOCK_WORD
                                                                : static_cast<uint16_t>(rng.Below(0x80) << 8 | (1 + rng.Below(0xFF)));
                room.playback->SetWord(word, ControllerPlayback::Owner{ControllerPlayback::Owner::Kind::SCENARIO});
                // The chests opened: each body's chest index's bit, set or clear alike
                for (uint16_t chest = 0; chest < 0x100; ++chest)
                {
                    room.state->chests.Set(chest, rng.Chance(50));
                }
                if (id == 0x74 && rng.Chance(70))
                {
                    const SpriteBody& second = room.bodies[2];
                    room.state->transient.values[cond::MemoryKey(0x74, "last_pos")] =
                        rng.Chance(50) ? cond::PackCell(second.cell_x, second.cell_y) : cond::PackCell(rng.Below(0x80), rng.Below(0x80));
                }
                RamState before;
                before.self_entity = self;
                MapState(room, count, before);
                // The reference, with the engine's mask
                RamState reference = before;
                ram_world::Outcome outcome;
                bool reference_stopped = false;
                try
                {
                    outcome = ram_world::Run(condition, reference, ENGINE);
                }
                catch (const world::Unsupported&)
                {
                    reference_stopped = true;
                }
                // The engine
                room.Run();
                const BehaviourState& state = room.State(static_cast<std::size_t>(self));
                const std::string what = "condition " + std::to_string(id) + " " + condition.name + " state " + std::to_string(i);
                ++tally.compared;
                if (reference_stopped)
                {
                    ++tally.stopped;
                    CHECK_MSG(state.stopped == Stop::UNSUPPORTED && state.cmd == WAIT, what + ": the reference stops, the engine doesn't");
                    // Its writes undone: the bodies and flags as they were
                    RamState after = before;
                    MapState(room, count, after);
                    CHECK_MSG(after.ram == before.ram, what + ": a stop leaves writes");
                    continue;
                }
                CHECK_MSG(state.stopped == Stop::NONE, what + ": the engine stops (" + (logs.empty() ? "" : logs.back()) + ")");
                const bool met = state.cmd == PAUSE && state.ptr == room.Start(static_cast<uint16_t>(id)) + 2;
                CHECK_MSG(met == outcome.met, what + ": the reference is " + (outcome.met ? "met" : "not met") + ", the engine not");
                if (!met)
                {
                    CHECK_MSG(state.cmd == WAIT && state.ptr == room.Start(static_cast<uint16_t>(id)), what + ": not met but moved on");
                }
                (outcome.met ? tally.met : tally.not_met) += 1;
                RamState after = before;
                MapState(room, count, after);
                if (!(after.ram == reference.ram))
                {
                    std::string where;
                    for (uint32_t a = ram::BASE; a < ram::BASE + ram::SIZE && where.size() < 200; ++a)
                    {
                        if (after.ram.U8(a) != reference.ram.U8(a))
                        {
                            where += " " + cond_oracle::Symbol(a);
                        }
                    }
                    CHECK_MSG(false, what + ": the writes differ:" + where);
                }
                std::vector<int> sounds(room.behaviours.GetSounds().begin(), room.behaviours.GetSounds().end());
                CHECK_MSG(sounds == outcome.sounds, what + ": the sounds differ");
            }
            ++conditions;
            if (tally.stopped == tally.compared || (tally.met > 0 && tally.not_met > 0))
            {
                ++both;
            }
            else
            {
                one_sided += " " + std::to_string(id) + "(" + std::to_string(tally.met) + "/" + std::to_string(tally.not_met) + ")";
            }
        }
        std::printf("mapping: %d conditions, %d seen met and not met (or always stopped)%s%s; %d states with the list ended at run time\n",
                    conditions, both, one_sided.empty() ? "" : "; one way only:", one_sided.c_str(), ended);
        CHECK_MSG(ended > 0, "no state with the list ended at run time");
        // Most must be seen both ways for the comparison to mean much (the oracle's tests see every
        // branch; these states are only random, biased to the conditions' numbers)
        CHECK_MSG(both >= 120, "only " + std::to_string(both) + " conditions seen both ways");
    }

    // ---------------------------------------------------------------------------------------------
    // The command's own rules

    Cond::ConditionSet With(const Cond::ConditionSet& golden, std::vector<std::pair<int, std::string>> extra)
    {
        Cond::ConditionSet set = golden;
        for (const auto& [id, yaml] : extra)
        {
            set.conditions[id] = Parse(id, yaml);
        }
        return set;
    }

    void CheckChainAndNotMet(const Cond::ConditionSet& golden)
    {
        logs.clear();
        const auto set = With(golden, {{210, "Name: A\nTest:\n  flags: {set: [0x20]}\n"}, {211, "Name: B\nTest:\n  flags: {set: [0x21]}\n"}});
        Room room(set, {CHAIN});
        room.Run();
        CHECK_EQ(room.State(0).ptr, room.Start(CHAIN));
        CHECK(room.behaviours.GetSounds().empty());
        room.state->flags.Set(0x20);
        room.Run();
        // The first met: on to the second, the same tick, which isn't
        CHECK_EQ(room.State(0).ptr, room.Start(CHAIN) + 2);
        CHECK(room.behaviours.GetSounds().empty());
        room.state->flags.Set(0x21);
        room.Run();
        CHECK_EQ(room.State(0).ptr, room.Start(CHAIN) + 6);
        CHECK(room.behaviours.GetSounds() == std::vector<uint8_t>{0x43});
        // Both at once: through both and the sound in one tick
        Room again(set, {CHAIN}, room.state);
        again.Run();
        CHECK_EQ(again.State(0).ptr, again.Start(CHAIN) + 6);
        CHECK(again.behaviours.GetSounds() == std::vector<uint8_t>{0x43});
        CHECK(logs.empty());
    }

    void CheckSwitch(const Cond::ConditionSet& golden)
    {
        logs.clear();
        // $01 SomethingStandsOnMe, then $1E NothingStandsOnMe_2, round
        Room room(golden, {SWITCH});
        room.Run();
        CHECK_EQ(room.State(0).ptr, room.Start(SWITCH));
        room.bodies[0].underneath = 1; // the player stands on it
        room.Run();
        CHECK_EQ(room.State(0).ptr, room.Start(SWITCH) + 4);
        CHECK(room.behaviours.GetSounds() == std::vector<uint8_t>{0x41});
        room.Run();
        CHECK(room.behaviours.GetSounds().empty());
        room.bodies[0].underneath = -1;
        room.Run();
        // Off: the sound, round to the first wait, which isn't met
        CHECK_EQ(room.State(0).ptr, room.Start(SWITCH));
        CHECK(room.behaviours.GetSounds() == std::vector<uint8_t>{0x42});
        CHECK(logs.empty());
    }

    void CheckRoomOrder(const Cond::ConditionSet& golden)
    {
        logs.clear();
        // $00 BoulderTrapRelease twice: entity 0 (no gravity: the trap) and 1; then a third that
        // waits on entity 0's gravity. The first sets gravity on 0-5 and sounds; the second is met
        // too (gravity now on), and sounds again; the third sees it in the same tick
        const auto set = With(golden, {{212, "Name: SeesGravity\nTest:\n  entity: {slot: 0, gravity: true}\n"}});
        Room room(set, {212, 0, 0, HALT, HALT, HALT, HALT});
        for (std::size_t k = 1; k < room.bodies.size(); ++k)
        {
            room.bodies[k].fall_rate = SpriteBody::FALL_RATE_NO_GRAVITY;
        }
        room.bodies[4].fall_rate = 0; // entity 3 has gravity: the trap is met
        room.Run();
        CHECK(!room.Met(0)); // ran before them
        CHECK(room.Met(1) && room.Met(2));
        for (std::size_t k = 1; k <= 6; ++k)
        {
            CHECK_MSG(!(room.bodies[k].fall_rate & SpriteBody::FALL_RATE_NO_GRAVITY), "entity " + std::to_string(k - 1) + " has gravity");
        }
        CHECK(room.behaviours.GetSounds() == (std::vector<uint8_t>{0x59, 0x59}));
        room.Run();
        CHECK(room.Met(0));
        // With GOLAS_EYE_USED set, no rumble
        Room quiet(set, {0, HALT, HALT, HALT, HALT, HALT}, MakeState());
        quiet.state->flags.Set(0x156);
        quiet.Run();
        CHECK(quiet.Met(0));
        CHECK(quiet.behaviours.GetSounds().empty());
        CHECK(logs.empty());
    }

    void CheckLatchAndCases(const Cond::ConditionSet& golden)
    {
        logs.clear();
        // $36 CryptSwitchAwayFromTorches: met while the player avoids its cells; on one, the flag is set and it
        // isn't met (it acts on the not-met path); latched, never met again
        Room room(golden, {0x36});
        room.Run();
        CHECK(room.Met(0));
        Room on(golden, {0x36}, MakeState());
        on.bodies[0].cell_x = 0x13;
        on.bodies[0].cell_y = 0x17;
        on.Run();
        CHECK(!on.Met(0));
        CHECK(on.state->flags.IsSet(0x0AC));
        on.bodies[0].cell_x = 0x30;
        on.Run();
        CHECK(!on.Met(0));
        // $21 GreenpeaTargetRecorded: entity 1 on entity 3 sets flag $00A and is met; on none, not met
        Room cases(golden, {HALT, 0x21, HALT, HALT, HALT});
        cases.Run();
        CHECK(!cases.Met(1));
        CHECK(!cases.state->flags.IsSet(0x009) && !cases.state->flags.IsSet(0x00A) && !cases.state->flags.IsSet(0x00B));
        cases.bodies[2].underneath = 4; // bodies' 4: entity 3
        cases.Run();
        CHECK(cases.Met(1));
        CHECK(!cases.state->flags.IsSet(0x009) && cases.state->flags.IsSet(0x00A) && !cases.state->flags.IsSet(0x00B));
        CHECK(logs.empty());
    }

    void CheckMemory(const Cond::ConditionSet& golden)
    {
        logs.clear();
        // $74 RouletteBallChangedCell: met when entity 1's cell isn't the one it remembers, which it then keeps
        const auto state = MakeState();
        const std::string key = cond::MemoryKey(0x74, "last_pos");
        {
            Room room(golden, {HALT, 0x74}, state);
            room.Run();
            CHECK(room.Met(1)); // (13, 10) isn't the initial (0, 0)
            CHECK_EQ(state->transient.values.at(key), cond::PackCell(13, 10));
        }
        {
            // Another room, the same session: kept; the same cell isn't met
            GameRules::OnRoomLoad(*state, std::nullopt);
            Room room(golden, {HALT, 0x74}, state);
            room.Run();
            CHECK(!room.Met(1));
            room.bodies[2].cell_x = 14;
            room.Run();
            CHECK(room.Met(1));
            CHECK_EQ(state->transient.values.at(key), cond::PackCell(14, 10));
        }
        // A room value: back to its initial value as a room loads
        const auto set = With(golden, {{213, "Name: CountsOnce\nMemory:\n  seen: {type: bool, initial: false, scope: room}\n"
                                             "Test:\n  memory: {seen: false}\nThen:\n  - set: {memory: {seen: true}}\n"}});
        const auto fresh = MakeState();
        {
            Room room(set, {213}, fresh);
            room.Run();
            CHECK(room.Met(0));
            CHECK_EQ(fresh->transient.room_values.at(cond::MemoryKey(213, "seen")), 1);
            Room again(set, {213}, fresh);
            again.Run();
            CHECK(!again.Met(0));
        }
        GameRules::OnRoomLoad(*fresh, std::nullopt);
        Room room(set, {213}, fresh);
        room.Run();
        CHECK(room.Met(0));
        CHECK(logs.empty());
    }

    void CheckNoCap(const Cond::ConditionSet& golden)
    {
        logs.clear();
        // 40 entities; the last waits on every entity being not hostile: the 35th decides
        const auto set = With(golden, {{214, "Name: AllCalm\nTest:\n  entities: {all: {hostile: false}}\n"},
                                       {215, "Name: ThirtyFifth\nTest:\n  entity: {slot: 34, hostile: true}\n"}});
        std::vector<uint16_t> scripts(40, HALT);
        scripts[39] = 214;
        scripts[38] = 215;
        Room room(set, scripts);
        room.bodies[35].interact = SpriteBody::IF_HOSTILE;
        room.Run();
        CHECK(!room.Met(39));
        CHECK(room.Met(38));
        room.bodies[35].interact = 0;
        room.Run();
        CHECK(room.Met(39));
        CHECK(logs.empty());
    }

    void CheckLoopUndo(const Cond::ConditionSet& golden)
    {
        logs.clear();
        // Met every time, round a loop the tick never leaves: a flag, another body, the memory, a sound
        const auto set = With(golden, {{LOOP_ID, "Name: Spin\nMemory:\n  n: {type: u8, initial: 0, scope: session}\n"
                                                 "Test:\n  player: {z: {min: 0}}\n"
                                                 "Then:\n  - set_flag: 0x40\n  - set: {entity: {slot: 0, gravity: false}}\n"
                                                 "  - set: {memory: {n: 1}}\n  - sound: 0x59\n  - hide: [2]\n"}});
        Room room(set, {HALT, LOOP, HALT});
        const SpriteList before = room.bodies;
        room.Run();
        CHECK(room.State(1).stopped == Stop::LOOP);
        CHECK(!room.state->flags.IsSet(0x40));
        CHECK(!room.state->transient.values.contains(cond::MemoryKey(LOOP_ID, "n")));
        CHECK_EQ(room.bodies[1].fall_rate, before[1].fall_rate);
        CHECK(room.bodies[3].parked == SpriteBody::Parked::NO && room.bodies[3].cell_x == before[3].cell_x);
        CHECK(room.behaviours.GetSounds().empty());
        CHECK_EQ(CountLogs("a loop the game would never leave"), 1u);
    }

    void CheckUnsupported(const Cond::ConditionSet& golden)
    {
        logs.clear();
        // $02 NoLiveEnemies with a hostile entity: its health (invincible) is needed, which a
        // session without the enemy damage doesn't keep: stopped, logged once naming it
        Room room(golden, {2, HALT, 2});
        room.WithoutEnemyDamage();
        room.bodies[2].interact = SpriteBody::IF_HOSTILE;
        room.Run();
        room.Run();
        CHECK(room.State(0).stopped == Stop::UNSUPPORTED && room.State(2).stopped == Stop::UNSUPPORTED);
        CHECK_EQ(room.State(0).ptr, room.Start(2));
        CHECK_EQ(CountLogs("WaitForCondition 2 NoLiveEnemies: it reads health, which the engine doesn't keep yet"), 1u);
        CHECK_EQ(logs.size(), 1u);
        // (CB7) With the enemy damage (play's), the health answers: a hostile one at $FF00 is
        // invincible (met), at $0500 alive (not met), and $62 AnyLiveEnemy the other way round
        for (const uint16_t health : {uint16_t{0xFF00}, uint16_t{0x0500}})
        {
            Room kept(golden, {2, HALT, 0x62});
            kept.bodies[2].interact = SpriteBody::IF_HOSTILE;
            kept.bodies[2].health = health;
            kept.Run();
            CHECK(kept.State(0).stopped == Stop::NONE && kept.State(2).stopped == Stop::NONE);
            CHECK_EQ(kept.Met(0), health == 0xFF00);
            CHECK_EQ(kept.Met(2), health != 0xFF00);
        }
        CHECK_EQ(logs.size(), 1u);
        // With none hostile its answer doesn't hang on health: met
        Room calm(golden, {2, HALT, HALT});
        calm.Run();
        CHECK(calm.Met(0));
        // Nor with every hostile one parked ($7F7F: the flag tables' defeated enemies): $02's any
        // and $62's fields read health (invincible) before parked, which decides: $02 met, $62
        // (98 AnyLiveEnemy) not met, neither stopped
        Room parked(golden, {2, HALT, 0x62, HALT});
        for (const std::size_t k : {2u, 4u})
        {
            parked.bodies[k].interact = SpriteBody::IF_HOSTILE;
            parked.bodies[k].parked = SpriteBody::Parked::XY;
        }
        parked.Run();
        CHECK(parked.State(0).stopped == Stop::NONE && parked.Met(0));
        CHECK(parked.State(2).stopped == Stop::NONE && !parked.Met(2));
        CHECK_EQ(logs.size(), 1u);
        // A hostile one only parked in x (or not at all) leaves the answer to its health: stopped
        logs.clear();
        parked.bodies[4].parked = SpriteBody::Parked::X;
        Room half_parked(golden, {2, HALT, 0x62, HALT});
        half_parked.WithoutEnemyDamage();
        half_parked.bodies[2] = parked.bodies[2];
        half_parked.bodies[4] = parked.bodies[4];
        half_parked.Run();
        CHECK(half_parked.State(0).stopped == Stop::UNSUPPORTED);
        CHECK(half_parked.State(2).stopped == Stop::UNSUPPORTED);
        CHECK_EQ(CountLogs("98 AnyLiveEnemy: it reads health"), 1u);
        // $35 tests the attack bits, the sword's: answered (not swinging: not met); $33 the
        // damage bit too ($2730), combat's: stopped (design decision 7)
        logs.clear();
        Room sword(golden, {0x35});
        sword.Run();
        CHECK(sword.State(0).stopped == Stop::NONE && !sword.Met(0));
        CHECK_EQ(logs.size(), 0u);
        Room hurt(golden, {0x33});
        hurt.Run();
        CHECK(hurt.State(0).stopped == Stop::UNSUPPORTED);
        CHECK_EQ(CountLogs("it reads damage_bit"), 1u);
        // A stop's writes are undone: set a flag, then read a health
        logs.clear();
        const auto set = With(golden, {{216, "Name: HalfWay\nCases:\n  - when: {player: {z: {min: 0}}}\n    do: [{set_flag: 0x41}]\n"
                                             "    result: not_met\nOtherwise: met\n"},
                                       {217, "Name: Health\nTest:\n  player: {z: {min: 0}}\nThen:\n  - set_flag: 0x43\n"
                                             "  - if: {entity: {slot: 0, health: {max: 99}}}\n    then: [{sound: 0x01}]\n"}});
        Room half(set, {216, 217});
        half.WithoutEnemyDamage();
        half.Run();
        CHECK(half.state->flags.IsSet(0x41));
        CHECK(half.State(1).stopped == Stop::UNSUPPORTED);
        CHECK(!half.state->flags.IsSet(0x43)); // set, then undone as the health stopped it
        CHECK(half.behaviours.GetSounds().empty());
        // No game state: flags can't be read
        logs.clear();
        Room none(golden, {0x3A}, nullptr);
        none.Run();
        CHECK(none.State(0).stopped == Stop::UNSUPPORTED);
        CHECK_EQ(CountLogs("game_state"), 1u);
    }

    // The chests opened and the previous action, which the engine keeps (a chest's index, its
    // AIState, against the state's chests; PrevAction): $37 (55 AnyChestOpened1to4) and $11 (17
    // PlayerIdleOnRyumaRaft) answered both ways, never stopped
    void CheckChestsAndPreviousAction(const Cond::ConditionSet& golden)
    {
        logs.clear();
        for (const bool opened : {false, true})
        {
            Room room(golden, {0x37, HALT, HALT, HALT});
            for (std::size_t k = 1; k <= 4; ++k)
            {
                room.bodies[k].ai_state = static_cast<uint8_t>(0x40 + k);
            }
            room.state->chests.Set(0x43, opened); // entity 2's (entities 0-3 have 0x41-0x44)
            room.state->chests.Set(0x45, true);   // no entity's
            room.Run();
            CHECK_MSG(room.State(0).stopped == Stop::NONE && room.Met(0) == opened,
                      std::string("55 AnyChestOpened1to4 with entity 2's chest ") + (opened ? "opened: met" : "closed: not met"));
        }
        // In a room of two, slots 2 and 3 are past it: cleared slots, chest index 0, whose bit decides
        for (const bool opened : {false, true})
        {
            Room room(golden, {0x37, HALT});
            room.bodies[1].ai_state = room.bodies[2].ai_state = 0x41;
            room.state->chests.Set(0, opened);
            room.Run();
            CHECK_MSG(room.State(0).stopped == Stop::NONE && room.Met(0) == opened,
                      std::string("55 AnyChestOpened1to4 in a room of two, chest 0 ") + (opened ? "opened: met" : "closed: not met"));
        }
        logs.clear(); // (the reads past the room are logged)
        for (const uint16_t previous : {uint16_t{0}, uint16_t{0x0040}, uint16_t{0x2000}})
        {
            Room room(golden, {0x11});
            room.bodies[0].box.z = 0x08;
            room.bodies[0].action = 0;
            room.bodies[0].prev_action = previous;
            room.Run();
            CHECK_MSG(room.State(0).stopped == Stop::NONE && room.Met(0) == (previous == 0),
                      "17 PlayerIdleOnRyumaRaft with the previous action " + std::to_string(previous));
        }
        CHECK_EQ(CountLogs("doesn't keep"), 0u);
        // A mask over the previous action's damage bit needs combat's damage bit, as one over the
        // action's does: stopped in a session without the player's damage
        const auto hurt = With(golden, {{218, "Name: WasHurt\nTest:\n  player: {previous_action: {any_bits: 0x2000}}\n"},
                                        {219, "Name: WasSwinging\nTest:\n  player: {previous_action: {any_bits: 0x0100}}\n"}});
        Room was_hurt(hurt, {218, 219});
        was_hurt.bodies[0].prev_action = 0x2100;
        was_hurt.Run();
        CHECK(was_hurt.State(0).stopped == Stop::UNSUPPORTED);
        CHECK_EQ(CountLogs("it reads damage_bit"), 1u);
        CHECK(was_hurt.State(1).stopped == Stop::NONE && was_hurt.Met(1));
    }

    // UpdateEntities (spritebehaviours.asm, its walk from Sprite1: move.b (a5),d0; bmi) stops at the
    // list's run-time end: the entity at the end and those after it run nothing until a spawn or a
    // hide (MoveSpriteOffscreen's $7F7F) reopens the list
    void CheckListEnd(const Cond::ConditionSet& golden)
    {
        logs.clear();
        // $1E (met in any room of these) on four entities, the list ended at entity 2
        Room room(golden, {0x1E, 0x1E, 0x1E, 0x1E});
        room.bodies[3].list_end = true;
        room.Run();
        CHECK(room.Met(0) && room.Met(1));
        CHECK(!room.Met(2) && !room.Met(3));
        CHECK(room.State(2).ptr == room.Start(0x1E) && room.State(3).ptr == room.Start(0x1E));
        // Hidden: the list reopens, the entity after it runs on the next tick (the hidden one, parked,
        // is passed by)
        HideSprite(room.bodies[3]);
        room.Run();
        CHECK(!room.Met(2) && room.Met(3));
        // An end at entity 0 stops every entity
        Room first(golden, {0x1E, 0x1E});
        first.bodies[1].list_end = true;
        first.Run();
        CHECK(!first.Met(0) && !first.Met(1));
    }

    void CheckPastTheRoom(const Cond::ConditionSet& golden)
    {
        logs.clear();
        // $81 LabyrinthLizard1Gone reads entity 0's parked; $83 entity 2's, past a room of 2: a cleared
        // slot, not parked: not met, logged
        Room room(golden, {0x83, HALT});
        room.Run();
        CHECK(!room.Met(0));
        CHECK(room.State(0).stopped == Stop::NONE);
        CHECK_EQ(CountLogs("reads entity 2, past the room's 2 entities: a cleared slot"), 1u);
        // $38 hides entities 1-3 once entity 0 isn't hostile and they are: in a room of 3, entity
        // 3 is past it (a cleared slot isn't hostile: not met)
        logs.clear();
        Room hide(golden, {0x38, HALT, HALT});
        hide.bodies[2].interact = hide.bodies[3].interact = SpriteBody::IF_HOSTILE;
        hide.Run();
        CHECK(!hide.Met(0));
        CHECK_EQ(CountLogs("reads entity 3, past the room's 3 entities"), 1u);
    }

    // A world over a room's bodies alone, as EngineWorld reads them (EngineWorld::ReadBody); flags
    // all clear, no items, no values
    class BodiesWorld : public world::World
    {
    public:
        explicit BodiesWorld(const SpriteList& bodies_) : bodies(bodies_) {}
        uint32_t Available() const override { return engine_mask::ENGINE; }
        int EntityCount() const override { return static_cast<int>(bodies.size()) - 1; }
        int ListLength() const override { return static_cast<int>(ListEnd(bodies)) - 1; }
        int64_t Read(int body, world::Field field) const override
        {
            const std::size_t k = body == world::PLAYER ? 0 : static_cast<std::size_t>(body) + 1;
            return EngineWorld::ReadBody(k < bodies.size() ? bodies[k] : SpriteBody{}, field, TYPE);
        }
        void Write(int, world::Field, int64_t) override {}
        void Hide(int) override {}
        uint32_t FlagCount() const override { return 512; }
        bool Flag(uint32_t) const override { return false; }
        void SetFlag(uint32_t, bool) override {}
        uint32_t ItemLimit() const override { return 64; }
        int ItemCount(uint16_t) const override { return 0; }
        bool ItemCarried(uint16_t) const override { return false; }
        int64_t Read(world::Story) const override { return 0; }
        std::optional<int64_t> Value(world::Lifetime, std::string_view) const override { return std::nullopt; }
        void SetValue(world::Lifetime, std::string_view, int64_t) override {}
        void Sound(uint8_t) override {}
        int Random(int) override { return 0; }
        std::string Describe(int) const override { return {}; }
        std::size_t Mark() override { return 0; }
        void RollBack(std::size_t) override {}

    private:
        const SpriteList& bodies;
    };

    void CheckNoAllocations(const Cond::ConditionSet& golden)
    {
        // The body scans ($01 SomethingStandsOnMe, $1E NothingStandsOnMe_2, $02 NoLiveEnemies with
        // none hostile, $62 AnyLiveEnemy) over 40 entities, nothing under any: every entity's field
        // read, and no name or text built for it, no list of the room's entities
        Room room(golden, std::vector<uint16_t>(40, HALT));
        BodiesWorld world(room.bodies);
        for (const int id : {0x01, 0x1E, 0x02, 0x62})
        {
            const Cond::Condition& condition = golden.conditions.at(id);
            g_allocations = 0;
            g_count_allocations = true;
            const cond::Outcome outcome = cond::Evaluate(condition, world, 5);
            g_count_allocations = false;
            CHECK_MSG(g_allocations == 0, "condition " + std::to_string(id) + ": " + std::to_string(g_allocations) +
                                              " heap allocations in a run without the debug view");
            CHECK_EQ(outcome.met, id == 0x1E || id == 0x02);
        }
    }

    void CheckExplain(const Cond::ConditionSet& golden)
    {
        logs.clear();
        // $13 PlayerAshoreAtHideoutRaft (y <= 0x20)
        Room room(golden, {0x13});
        room.bodies[0].cell_y = 0x22;
        room.Run();
        const std::string text = room.behaviours.Describe(0, room.bodies);
        CHECK_MSG(text.find("WaitForCondition") != std::string::npos && text.find("19 PlayerAshoreAtHideoutRaft: player.y 0x22 [max 0x20] no") != std::string::npos &&
                      text.find("not met") != std::string::npos,
                  text);
        std::printf("explain: %s\n", text.c_str());
        // A Cases condition, and one that stops
        Room cases(golden, {HALT, 0x21, HALT, HALT, HALT});
        cases.bodies[2].underneath = 4;
        const std::string two = cases.behaviours.Describe(1, cases.bodies);
        CHECK_MSG(two.find("case 2: entity(1).standing_on 3 [3] yes -> met") != std::string::npos, two);
        std::printf("explain: %s\n", two.c_str());
        Room hostile(golden, {2, HALT});
        hostile.WithoutEnemyDamage();
        hostile.bodies[2].interact = SpriteBody::IF_HOSTILE;
        const std::string three = hostile.behaviours.Describe(0, hostile.bodies);
        CHECK_MSG(three.find("needs health") != std::string::npos, three);
        std::printf("explain: %s\n", three.c_str());
        CHECK(logs.empty());
    }
}

namespace
{
    // EngineWorld over the session's playback; the tests' mask (EngineMask.h) the same as
    // EngineWorld's with a state and a playback
    void CheckPlaybackWorld()
    {
        auto state = MakeState();
        ControllerPlayback playback;
        playback.SetWord(0x0A12, ControllerPlayback::Owner{ControllerPlayback::Owner::Kind::SCENARIO});
        EntityBehaviours behaviours;
        SpriteList bodies(1);
        std::vector<uint8_t> sounds;
        GameRandom random;
        EntityBehaviours::Session session{state.get(), nullptr, 1, 0, 0, &playback};
        session.enemy_damage = true;
        behaviours.SetSession(session);
        EngineWorld world(EngineWorld::Parts{behaviours, bodies, sounds, random});
        CHECK(world.Available() & world::PLAYBACK);
        CHECK_EQ(world.Read(world::Story::PLAYBACK), 0x0A12);
        CHECK_EQ(world.Available() & ~uint32_t{world::LUA_STATE}, engine_mask::ENGINE);
        CHECK_EQ(EngineWorld::SessionFeatures(behaviours.GetSession()) & ~uint32_t{world::LUA_STATE}, engine_mask::ENGINE);
        behaviours.SetSession({state.get(), nullptr, 1});
        CHECK(!(world.Available() & world::PLAYBACK));
        bool threw = false;
        try
        {
            world.Read(world::Story::PLAYBACK);
        }
        catch (const world::Unsupported& unsupported)
        {
            threw = unsupported.missing == world::PLAYBACK;
        }
        CHECK(threw);
    }

    // The four conditions on the playback, met and not, as the reference over the same RAM has them
    void CheckPlaybackConditions(const Cond::ConditionSet& golden)
    {
        struct Case
        {
            int id;
            uint16_t word;
            bool flag_21;
            int player_y;
            bool met;
        };
        const Case cases[] = {
            {9, 0, false, 0x30, true},         {9, 0x00FE, false, 0x30, false}, {9, 0, false, 0x31, false},
            {23, 0x0A05, false, 0, true},      {23, 0x0A05, true, 0, false},    {23, 0x0905, false, 0, false},
            {72, 0x00FE, false, 0, true},      {72, 0x10FE, false, 0, true},    {72, 0x0A05, false, 0, false},
            {113, 0x00FE, false, 0, true},     {113, 0x10FE, false, 0, false},  {113, 0, false, 0, false},
        };
        for (const Case& c : cases)
        {
            for (const bool with_playback : {true, false})
            {
                Room room(golden, {static_cast<uint16_t>(c.id)});
                if (!with_playback)
                {
                    EntityBehaviours::Session session{room.state.get(), nullptr, 1};
                    session.enemy_damage = true;
                    room.behaviours.SetSession(session);
                }
                room.playback->SetWord(c.word, ControllerPlayback::Owner{ControllerPlayback::Owner::Kind::SCENARIO});
                room.state->flags.Set(0x21, c.flag_21);
                room.bodies[0].cell_y = c.player_y;
                room.bodies[0].centre_y = static_cast<uint16_t>(c.player_y * 16 + 8);
                RamState before;
                before.self_entity = 0;
                MapState(room, 1, before);
                RamState reference = before;
                const std::string what = "condition " + std::to_string(c.id) + " on W $" + std::to_string(c.word);
                room.Run();
                if (!with_playback)
                {
                    // (Where another term decides it isn't met, the playback's is passed over)
                    if (c.met)
                    {
                        CHECK_MSG(room.State(0).stopped == Stop::UNSUPPORTED, what + ": without a playback it stops");
                    }
                    continue;
                }
                const ram_world::Outcome outcome = ram_world::Run(golden.conditions.at(c.id), reference, engine_mask::ENGINE);
                CHECK_MSG(outcome.met == c.met, what + ": the reference");
                CHECK_MSG(room.Met(0) == c.met, what + ": the engine");
                CHECK_MSG(room.State(0).stopped == Stop::NONE, what + ": the engine stops");
            }
        }
    }
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        std::fprintf(stderr, "usage: conditions_engine_test GOLDEN_DIR (liblandstalker's tests/data/conditions)\n");
        return 2;
    }
    const Cond::ConditionSet golden = ReadGolden(argv[1]);
    CHECK_EQ(golden.conditions.size(), std::size_t{140});
    CheckMapping(golden);
    CheckChainAndNotMet(golden);
    CheckSwitch(golden);
    CheckRoomOrder(golden);
    CheckLatchAndCases(golden);
    CheckMemory(golden);
    CheckNoCap(golden);
    CheckLoopUndo(golden);
    CheckUnsupported(golden);
    CheckChestsAndPreviousAction(golden);
    CheckPastTheRoom(golden);
    CheckListEnd(golden);
    CheckExplain(golden);
    CheckNoAllocations(golden);
    CheckPlaybackWorld();
    CheckPlaybackConditions(golden);
    std::printf("conditions_engine_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
