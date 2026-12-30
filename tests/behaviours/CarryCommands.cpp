// carry_commands_test: the behaviour commands the carry puts an object on (src/BehaviourCarry.cpp,
// spritebehaviours.asm "SB"), on their own in UpdateEntities (EntityBehaviours), on hand-made
// entities. Needs no ROM or archive (the rules are the US release's values, as fixtures).
// - ThrownObject ($10) and ThrownItem ($2F): the phase walked through ThrowSpeedTable, a pixel a
//   speed; riding the player's jump to ride (and from aimed to aimed_ride_end), not after; dropped,
//   in the air to drop_end, on the ground settled from drop_settle; aimed ($17 high byte), to
//   aimed_end, or settled from aimed_settle; stopped by a wall, block_sound and turned round; a vase
//   broken (IF_LIFTABLE cleared, SpecialAnimation, Speed 0); a struck enemy logged (combat's);
//   settled, the saved behaviour back (its pointer, param, command and speed), but a saved carry
//   command's: ThrownObject, PutDownObject and PutDownItem stop (word 0), ThrownItem an item again
//   ($2E), Speed 0 both;
// - PutDownObject ($16) and PutDownItem ($32): the delay's $FF waits a tick, then a step at the
//   object's speed, settled on the ground or by a wall; the restore the other way round:
//   ThrownObject, PutDownObject and ThrownItem stop, PutDownItem an item again, the speed kept;
// - SpecialAnimation ($55): the sound and the first frame, the second at frame_1_at, the third at
//   frame_2_at with the box and height lowered by shrink, then the flicker, hidden at hide_at;
// - Item ($2E), with a fake CarryHost: carried, nothing until the player's previous frame held it
//   ($C0), then the pick-up once a lift (SF_SHOP_LIFTED), its after: used up, parked, the carry
//   ended lowered by consumed_head, the latch; a sequence started stops UpdateEntities after it (the
//   index returned), the rest run from the next; lying on a counter's floor (its z the floor's, not
//   falling) the put-down once (CF_SHOP_PUTDOWN), again once it left and came back, not falling;
//   SF_SHOP_LIFTED cleared once put down;
// - UpdateCarriedSpritePos in OnTick: carried, on the player's head and over them, facing their way
//   (not graphic keeps_facing_graphic); grabbed, the player's SpriteUnderneath;
// - without the rules, none of them bound (their scripts stop, logged).
// Exits 1 if a check fails.
#include "../collision/Check.h"

#include "ActionRules.h"
#include "EntityBehaviours.h"
#include "combat/EnemyDamage.h"
#include "RoomEntities.h"
#include "SpawnRecord.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <vector>

namespace
{
    constexpr uint16_t TYPE = 1;
    constexpr uint16_t ENEMY_TYPE = 2;
    constexpr uint16_t FIRST_ITEM = 0xC0;
    constexpr uint8_t ITEM_ID = 5;
    constexpr uint8_t SPRITE = 1;
    constexpr uint8_t ITEM_SPRITE = 3;
    constexpr uint8_t VASE = 0x59;
    constexpr uint8_t KEEPS_FACING = 0x61;
    constexpr int HEIGHT = 16;

    // The carry's commands at their bytes (BHV_*), and a Pause
    enum Cmd : uint8_t
    {
        PAUSE = 0x00,
        THROWN = 0x10,
        PUT_DOWN = 0x16,
        ITEM = 0x2E,
        THROWN_ITEM = 0x2F,
        PUT_DOWN_ITEM = 0x32,
        SPECIAL_ANIMATION = 0x55,
    };
    // The scripts: a long pause (what a pick-up saves), an item's
    enum Script : uint16_t
    {
        WAIT,
        ITEM_SCRIPT,
        SCRIPTS,
    };

    ActionRules MakeRules()
    {
        ActionRules rules;
        rules.carry.keeps_facing_graphic = KEEPS_FACING;
        rules.carry_commands = {THROWN, PUT_DOWN, ITEM, THROWN_ITEM, PUT_DOWN_ITEM, SPECIAL_ANIMATION};
        rules.thrown.speeds = {8, 4, 4, 4, 4, 4, 4, 4, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 8, 8, 8, 8, 4, 4,
                               4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1};
        rules.thrown.aimed = 0x17;
        rules.thrown.ride = 3;
        rules.thrown.aimed_ride_end = 0x1A;
        rules.thrown.drop_settle = 9;
        rules.thrown.drop_end = 0x17;
        rules.thrown.aimed_settle = 0x20;
        rules.thrown.aimed_end = 0x39;
        rules.thrown.block_sound = 0x4B;
        rules.thrown.break_graphic = VASE;
        rules.item.pose = 0xC0;
        rules.item.consumed_head = 0x10;
        rules.item.counter_floor = 0x0E;
        rules.special_animation = {0x6E, 2, 0x0A, 1, 0x14, 2, 0x0C, 0x1E};
        return rules;
    }

    std::shared_ptr<BehaviourData> MakeBehaviours()
    {
        BehaviourProgram::Commands c;
        c[PAUSE] = BehaviourProgram::Command{"Pause", 2, 0};
        c[THROWN] = BehaviourProgram::Command{"ThrownObject", 2, 0};
        c[PUT_DOWN] = BehaviourProgram::Command{"PutDownObject", 2, 0};
        c[ITEM] = BehaviourProgram::Command{"Item", 1, 0};
        c[THROWN_ITEM] = BehaviourProgram::Command{"ThrownItem", 2, 0};
        c[PUT_DOWN_ITEM] = BehaviourProgram::Command{"PutDownItem", 2, 0};
        c[SPECIAL_ANIMATION] = BehaviourProgram::Command{"SpecialAnimation", 2, 0};
        const std::vector<std::vector<uint8_t>> scripts = {{PAUSE, 0xF0}, {ITEM}};
        std::vector<std::size_t> lengths;
        std::vector<uint8_t> bytes;
        for (const auto& s : scripts)
        {
            lengths.push_back(s.size());
            bytes.insert(bytes.end(), s.begin(), s.end());
        }
        BehaviourSpawnRules spawn;
        spawn.item_behaviour = ITEM_SCRIPT;
        spawn.stagger_behaviour = SCRIPTS; // None
        return std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram(lengths, bytes, c), spawn, {}});
    }

    std::vector<std::string> logs;
    std::size_t CountLogs(const std::string& part)
    {
        return static_cast<std::size_t>(
            std::count_if(logs.begin(), logs.end(), [&part](const std::string& line) { return line.find(part) != std::string::npos; }));
    }

    RoomEntities::Data MakeEntityData(bool with_rules)
    {
        auto types = std::make_shared<EntityTypes>();
        (*types)[TYPE] = EntityType{"Crate", SPRITE, {}, {}, 0, {}, {}};
        EntityType enemy{"Enemy", SPRITE, {}, {}, 0, {}, {}};
        enemy.enemy_stats = EntityType::EnemyStats{0x10, 3, 0, 0, 0, 0}; // (Not 0xFF: invincible)
        (*types)[ENEMY_TYPE] = enemy;
        (*types)[FIRST_ITEM + ITEM_ID] = EntityType{"Item5", ITEM_SPRITE, {}, {}, 0, EntityType::ItemProperties{0, 0, 9, 0}, {}};
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->enemy_stats = {0xFF, 7, 0x7F, 8};
        rules->first_item_type = FIRST_ITEM;
        rules->item_sprite = ITEM_SPRITE;
        rules->speeds = {0, 1, 2, 4, 8, 0, 0, 0};
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = 16;
        sheet->origin_x = sheet->origin_y = 8;
        sheet->size = 8;
        sheet->height = HEIGHT;
        sheet->frames = {std::vector<uint8_t>(256, 1)};
        sheet->animations.assign(10, {0, 0, 0, 0});
        RoomEntities::Data data;
        data.behaviours = MakeBehaviours();
        data.types = types;
        data.rules = rules;
        data.sheets = [sheet](uint8_t) { return sheet; };
        data.log = [](const std::string& line) { logs.push_back(line); };
        if (with_rules)
        {
            data.actions = std::make_shared<const ActionRules>(MakeRules());
        }
        return data;
    }

    RoomEntity Placed(int x, int y, uint16_t type = TYPE, Facing facing = Facing::NORTH_EAST)
    {
        RoomEntity entity;
        entity.type = type;
        entity.position = EntityPosition{x, y, 8, 8, 0, facing};
        entity.behaviour = WAIT;
        entity.speed = 1;
        entity.no_gravity = true;
        return entity;
    }

    // The carry's host, recording its calls
    struct Host : EntityBehaviours::CarryHost
    {
        int pick_ups = 0;
        int put_downs = 0;
        std::vector<uint16_t> ended;
        std::vector<uint8_t> latches;
        bool used_up = false;
        bool sequence = false;
        uint8_t item = 0;
        std::function<void(bool)> pending;

        void ShopItemPickUp(std::size_t, uint8_t id, std::function<void(bool)> after) override
        {
            ++pick_ups;
            item = id;
            Finish(std::move(after));
        }
        void ShopItemPutDown(std::size_t, uint8_t id, std::function<void(bool)> after) override
        {
            ++put_downs;
            item = id;
            Finish(std::move(after));
        }
        void EndCarry(uint16_t lower) override { ended.push_back(lower); }
        void SetButtonLatch(uint8_t latch) override { latches.push_back(latch); }
        bool StartedSequence() const override { return sequence; }
        // A sequence keeps the after until it's over
        void Finish(std::function<void(bool)> after)
        {
            if (sequence)
            {
                pending = std::move(after);
                return;
            }
            after(used_up);
        }
    };

    // A flat room of the entities given (the player at (20, 20)), walls where wall says, their
    // scripts run as UpdateEntities runs them
    struct Room
    {
        RoomEntities::Data data;
        RoomGraphics room;
        RoomEntities entities;
        EntityBehaviours behaviours;
        SpriteList bodies;
        GameRandom random;
        PendingHit hit;
        CollisionRules rules{};
        std::optional<std::pair<int, int>> wall;
        Host host;

        explicit Room(const std::vector<RoomEntity>& placed, bool with_rules = true)
            : data(MakeEntityData(with_rules)), entities(data),
              behaviours(EntityBehaviours::Data{data.behaviours, data.rules, data.types, data.log, data.actions})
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
            SpriteBody& player = bodies[0];
            player.cell_x = player.cell_y = 20;
            player.centre_x = player.centre_y = 20 * 16 + 8;
            player.size = 8;
            player.height = 31;
            player.box = {static_cast<uint16_t>(player.centre_x - 8), static_cast<uint16_t>(player.centre_x + 8),
                          static_cast<uint16_t>(player.centre_y - 8), static_cast<uint16_t>(player.centre_y + 8), 0, 31};
            for (std::size_t k = 0; k < placed.size(); ++k)
            {
                bodies[k + 1] = entities.GetBody(k, room, rules);
            }
            behaviours.Reset(room, entities.GetRecords(), bodies);
            behaviours.SetCarryHost(&host);
        }
        std::optional<std::size_t> Run(std::size_t first = 0)
        {
            const auto at = wall;
            return behaviours.Run(
                bodies, [at](int x, int y) -> uint16_t { return at && at->first == x && at->second == y ? 0x0F00 : 0; }, random, hit,
                rules, 0, first);
        }
        SpriteBody& Body(std::size_t k) { return bodies.at(k + 1); }
        const BehaviourState& State(std::size_t k) const { return behaviours.GetEntities().at(k).state; }
        const EntityBehaviours::Entity::Saved& Saved(std::size_t k) const { return behaviours.GetEntities().at(k).saved; }
        // What the carry does to an object it lets go of: its behaviour saved, a word set
        void Let(std::size_t k, uint16_t word)
        {
            behaviours.SaveBehaviour(k, Body(k).speed);
            behaviours.SetWord(k, word, bodies);
        }
        bool Sounded(uint8_t id) const
        {
            const auto& s = behaviours.GetSounds();
            return std::find(s.begin(), s.end(), id) != s.end();
        }
    };

    int Sum(std::size_t from, std::size_t to)
    {
        const auto& speeds = MakeRules().thrown.speeds;
        return std::accumulate(speeds.begin() + static_cast<std::ptrdiff_t>(from), speeds.begin() + static_cast<std::ptrdiff_t>(to), 0);
    }

    // Dropped, in the air throughout: to drop_end ($17), a pixel a speed of ThrowSpeedTable[0..$16]
    // (61), facing north-east (y down); then the saved behaviour back
    void TestThrownDropped()
    {
        // ThrownObject, and an item's ThrownItem the same
        for (const uint8_t cmd : {THROWN, THROWN_ITEM})
        {
            Room r({Placed(20, 25)});
            SpriteBody& body = r.Body(0);
            body.speed = 3;
            const BehaviourState before = r.State(0);
            r.Let(0, cmd);
            const uint16_t y = body.centre_y;
            const std::string what = cmd == THROWN ? "dropped" : "dropped item";
            for (int tick = 0; tick < 0x17; ++tick)
            {
                body.prev_action = SpriteBody::ACT_FALL;
                CHECK_MSG(r.State(0).cmd == cmd, what + ": still thrown at tick " + std::to_string(tick));
                r.Run();
                CHECK_MSG(body.speed == (tick < 0x16 ? MakeRules().thrown.speeds[static_cast<std::size_t>(tick)] : 3),
                          what + ": the speed at tick " + std::to_string(tick));
            }
            CHECK_MSG(static_cast<int>(y - body.centre_y) == Sum(0, 0x17), what + ": the distance");
            CHECK_MSG(r.State(0).cmd == before.cmd && r.State(0).ptr == before.ptr && r.State(0).param == before.param,
                      what + ": the saved behaviour back");
            CHECK_MSG(body.speed == 3, what + ": the saved speed");
            CHECK_MSG(body.behaviour_param == before.Word(), what + ": its word");
        }
    }

    // On the ground last frame: settled once the phase reaches drop_settle (9 ticks)
    void TestThrownSettles()
    {
        Room r({Placed(20, 25)});
        r.Let(0, THROWN);
        int ticks = 0;
        while (r.State(0).cmd == THROWN && ticks < 80)
        {
            r.Run();
            ++ticks;
        }
        CHECK_EQ(ticks, 9);
        // Aimed ($17 high byte), on the ground: from aimed_settle ($20), 9 ticks; in the air, to
        // aimed_end ($39), 34, the speeds from $17
        for (const bool air : {false, true})
        {
            Room a({Placed(20, 30)});
            SpriteBody& body = a.Body(0);
            a.Let(0, 0x1700 | THROWN);
            const uint16_t y = body.centre_y;
            int n = 0;
            while (a.State(0).cmd == THROWN && n < 80)
            {
                body.prev_action = air ? SpriteBody::ACT_FALL : 0;
                a.Run();
                ++n;
            }
            CHECK_EQ(n, air ? 0x39 - 0x17 : 0x20 - 0x17);
            CHECK_EQ(static_cast<int>(y - body.centre_y), Sum(0x17, 0x17 + static_cast<std::size_t>(n)));
        }
    }

    // Riding the player's jump below ride (and from aimed to aimed_ride_end): its z just above the
    // head, its top its height over that; not once the phase is past, nor with no jump
    void TestThrownRides()
    {
        for (const bool aimed : {false, true})
        {
            // Jumping (Player_Action+1's ACTB_JUMP), falling (not a jump: no ride) or standing
            for (const uint16_t player_action : {SpriteBody::ACT_JUMP, SpriteBody::ACT_FALL, uint16_t{0}})
            {
                const bool jumping = player_action == SpriteBody::ACT_JUMP;
                Room r({Placed(20, 25)});
                SpriteBody& body = r.Body(0);
                SpriteBody& player = r.bodies[0];
                player.action = player_action;
                r.Let(0, static_cast<uint16_t>((aimed ? 0x1700 : 0) | THROWN));
                const int rides = aimed ? 0x1A - 0x17 : 3;
                const std::string what = std::string(aimed ? "aimed" : "dropped") +
                                         (jumping ? ", jumping" : player_action ? ", falling" : ", standing");
                for (int tick = 0; tick < rides + 2; ++tick)
                {
                    body.prev_action = SpriteBody::ACT_FALL;
                    player.box.z_end = static_cast<uint16_t>(0x40 + tick * 4);
                    const uint16_t z_before = body.box.z;
                    r.Run();
                    if (jumping && tick < rides)
                    {
                        CHECK_MSG(body.box.z == player.box.z_end + 1 && body.box.z_end == body.box.z + body.height - 1,
                                  what + ": rides at tick " + std::to_string(tick));
                    }
                    else
                    {
                        CHECK_MSG(body.box.z == z_before, what + ": doesn't ride at tick " + std::to_string(tick));
                    }
                }
            }
        }
    }

    // A wall in front: block_sound, turned round; a vase broken instead
    void TestThrownBlocked()
    {
        for (const bool vase : {false, true})
        {
            Room r({Placed(20, 25)});
            SpriteBody& body = r.Body(0);
            if (vase)
            {
                body.graphic = VASE;
                body.interact |= SpriteBody::IF_LIFTABLE;
            }
            r.wall = std::pair<int, int>{20, 24};
            r.Let(0, THROWN);
            body.prev_action = SpriteBody::ACT_FALL;
            r.Run();
            const std::string what = vase ? "vase" : "crate";
            CHECK_MSG(r.Sounded(0x4B), what + ": the block's sound");
            if (vase)
            {
                CHECK_MSG(r.State(0).cmd == SPECIAL_ANIMATION && r.State(0).param == 0, what + ": breaks");
                CHECK_MSG(!(body.interact & SpriteBody::IF_LIFTABLE), what + ": no longer liftable");
                CHECK_MSG(body.speed == 0 && body.facing == SpriteBody::FACING_NE, what + ": stopped, not turned");
            }
            else
            {
                CHECK_MSG(body.facing == SpriteBody::FACING_SW, what + ": turned round");
                CHECK_MSG(r.State(0).cmd == THROWN && r.State(0).param == 1, what + ": flies on");
            }
        }
        // A struck hostile enemy: without the enemy damage rules logged; not one that isn't hostile
        for (const bool hostile : {true, false})
        {
            logs.clear();
            RoomEntity enemy = Placed(20, 23, ENEMY_TYPE);
            enemy.hostile = hostile;
            Room r({Placed(20, 25), enemy});
            r.Let(0, THROWN);
            for (int tick = 0; tick < 4; ++tick)
            {
                r.Body(0).prev_action = SpriteBody::ACT_FALL;
                r.Run();
            }
            CHECK_MSG(r.Sounded(0x4B) || r.Body(0).facing == SpriteBody::FACING_SW, "the enemy stops it");
            CHECK_MSG((CountLogs("no enemy damage rules") == 1) == hostile, std::string(hostile ? "a hostile" : "a non-hostile") + " struck");
        }
        // (CB7) With the rules: the hostile takes the player's damage (no state: Player_MaxHealth
        // 0, the minimum $100, + Random($60)), its knockback script (the object's facing + the
        // base, 0 here), IF_HURT and the hit sound; or, its health spent, MarkEnemyDead. The object before
        // it in the table leaves its IF_NO_DRAW.
        combat::EnemyDamageRules damage;
        damage.max_health_shift = 2;
        damage.minimum = 0x100;
        damage.spread = 0x60;
        damage.thrown_knockback = 0;
        damage.thrown_sound = 0x67;
        damage.revive_type = 0x25;
        for (const uint16_t health : {uint16_t{0x0500}, uint16_t{0x0100}})
        {
            logs.clear();
            RoomEntity enemy = Placed(20, 23, ENEMY_TYPE);
            enemy.hostile = true;
            Room r({Placed(20, 25), enemy});
            r.behaviours.SetEnemyDamage(std::make_shared<const combat::EnemyDamageRules>(damage));
            r.Body(1).health = health;
            r.Let(0, THROWN);
            bool struck = false;
            uint8_t facing = 0; // the object's as it flew (it turns round after)
            for (int tick = 0; tick < 4 && !struck; ++tick)
            {
                r.Body(0).prev_action = SpriteBody::ACT_FALL;
                facing = r.Body(0).facing;
                r.Run();
                struck = r.Body(1).health != health;
            }
            const std::string what = "a thrown object strikes a hostile at health " + std::to_string(health);
            CHECK_MSG(struck, what + ": damaged");
            if (!struck)
            {
                continue;
            }
            CHECK_MSG(!(r.Body(1).interact & SpriteBody::IF_NO_DRAW), what + ": its IF_NO_DRAW left");
            if (health == 0x0500)
            {
                CHECK_MSG(r.Body(1).health <= 0x0400 && r.Body(1).health >= 0x0500 - 0x0100 - 0x5F, what + ": $100 + Random($60) off");
                CHECK_MSG(r.Body(1).interact & SpriteBody::IF_HURT, what + ": hurt");
                CHECK_MSG(r.Sounded(0x67), what + ": the hit sound");
                const uint16_t index = static_cast<uint16_t>(facing >> 6);
                const BehaviourProgram& program = r.data.behaviours->program;
                CHECK_MSG(index < program.GetScriptCount() && r.State(1).ptr == program.GetScriptStart(index), what + ": its knockback script");
            }
            else
            {
                CHECK_MSG(r.Body(1).combat_flags & SpriteBody::CF_DIED, what + ": dead");
                CHECK_MSG(!(r.Body(1).interact & SpriteBody::IF_HOSTILE), what + ": no longer hostile");
                CHECK_MSG(!r.Sounded(0x67), what + ": no hit sound");
            }
            CHECK_MSG(logs.empty(), what + ": nothing logged");
        }
    }

    // The restores, by the saved command: thrown and put down ones the other way round
    void TestRestores()
    {
        struct Case
        {
            uint8_t saved;
            uint8_t thrown_to;   // EB_ThrownObject's
            uint8_t put_down_to; // EB_PutDownObject's
        };
        const std::vector<Case> cases = {{THROWN, 0, 0}, {PUT_DOWN, 0, 0}, {PUT_DOWN_ITEM, 0, ITEM}, {THROWN_ITEM, ITEM, 0}};
        for (const Case& test : cases)
        {
            for (const bool put_down : {false, true})
            {
                Room r({Placed(20, 25)});
                SpriteBody& body = r.Body(0);
                // The saved behaviour itself a carry command's (caught in flight)
                r.behaviours.SetWord(0, test.saved, r.bodies);
                body.speed = 3;
                r.Let(0, put_down ? PUT_DOWN : THROWN);
                CHECK_EQ(r.Saved(0).cmd, test.saved);
                int n = 0;
                while (r.State(0).cmd == (put_down ? PUT_DOWN : THROWN) && n < 80)
                {
                    r.Run();
                    ++n;
                }
                const std::string what = std::string(put_down ? "put down" : "thrown") + ", saved $" + std::to_string(test.saved);
                const uint8_t to = put_down ? test.put_down_to : test.thrown_to;
                CHECK_MSG(r.State(0).cmd == to && r.State(0).param == 0, what + ": the word");
                if (!put_down)
                {
                    CHECK_MSG(body.speed == 0, what + ": Speed 0");
                }
                else
                {
                    CHECK_MSG(body.speed == 3, what + ": the speed kept");
                }
            }
        }
    }

    // PutDownObject: the delay ($FF) waits a tick, then a step at its own speed; settled the next
    // (on the ground) or stepping while in the air; a wall settles it at once
    void TestPutDown()
    {
        for (const int mode : {0, 1, 2, 3}) // 0: ground, 1: air, 2: wall, 3: an item's PutDownItem on the ground
        {
            Room r({Placed(20, 25)});
            SpriteBody& body = r.Body(0);
            body.speed = 2;
            const BehaviourState before = r.State(0);
            const uint8_t cmd = mode == 3 ? PUT_DOWN_ITEM : PUT_DOWN;
            r.Let(0, static_cast<uint16_t>(0xFF00 | cmd));
            if (mode == 2)
            {
                // (Its box's edge, at 401, crosses into the cell in front with the step)
                r.wall = std::pair<int, int>{20, 24};
            }
            const uint16_t y = body.centre_y;
            const std::string what = mode == 0 ? "ground" : mode == 1 ? "air" : mode == 2 ? "wall" : "item";
            body.prev_action = mode == 1 ? SpriteBody::ACT_FALL : 0;
            r.Run();
            CHECK_MSG(body.centre_y == y && r.State(0).param == 0, what + ": the delay");
            r.Run();
            if (mode == 2)
            {
                CHECK_MSG(r.State(0).cmd == before.cmd && body.speed == 2, what + ": settled at once");
                continue;
            }
            CHECK_MSG(body.centre_y == y - 2 && r.State(0).cmd == cmd, what + ": a step");
            r.Run();
            if (mode == 0 || mode == 3)
            {
                CHECK_MSG(body.centre_y == y - 2 && r.State(0).cmd == before.cmd && r.State(0).ptr == before.ptr, what + ": settled");
            }
            else
            {
                CHECK_MSG(body.centre_y == y - 4 && r.State(0).cmd == PUT_DOWN, what + ": another step");
            }
        }
    }

    // SpecialAnimation's timeline
    void TestSpecialAnimation()
    {
        Room r({Placed(20, 25)});
        SpriteBody& body = r.Body(0);
        const uint16_t z_end = body.box.z_end;
        const uint8_t height = body.height;
        r.Let(0, SPECIAL_ANIMATION);
        int flickers = 0;
        for (int count = 0; count <= 0x1E; ++count)
        {
            const uint8_t interact = body.interact;
            r.Run();
            const auto pose = r.behaviours.TakeSpecialPose(0);
            const std::string at = "count " + std::to_string(count);
            CHECK_MSG(r.Sounded(0x6E) == (count == 0), at + ": the sound");
            if (count == 0 || count == 0x0A || count == 0x14)
            {
                const uint16_t frame = count == 0 ? 0 : count == 0x0A ? 1 : 2;
                CHECK_MSG(pose == std::optional(std::pair<uint16_t, uint16_t>{2, frame}) && body.layout_dirty, at + ": posed");
            }
            else
            {
                CHECK_MSG(!pose, at + ": no pose");
            }
            CHECK_MSG(body.box.z_end == (count >= 0x14 ? z_end - 0x0C : z_end) && body.height == (count >= 0x14 ? height - 0x0C : height),
                      at + ": its box");
            flickers += ((interact ^ body.interact) & SpriteBody::IF_NO_DRAW) != 0;
            CHECK_MSG((body.parked != SpriteBody::Parked::NO) == (count == 0x1E), at + ": hidden");
            body.layout_dirty = false;
        }
        CHECK_EQ(flickers, 0x1E - 0x14);
        CHECK(body.state_flags & SpriteBody::SF_HIDDEN);
    }

    // Item, carried: the pick-up once the player held it, once a lift; used up or not
    void TestItemPickUp()
    {
        for (const bool used_up : {false, true})
        {
            Room r({Placed(20, 25, FIRST_ITEM + ITEM_ID)});
            r.host.used_up = used_up;
            SpriteBody& item = r.Body(0);
            CHECK_EQ(r.State(0).cmd, ITEM);
            item.state_flags |= SpriteBody::SF_CARRIED;
            r.bodies[0].prev_action = 0x80; // Lifting
            r.Run();
            CHECK_EQ(r.host.pick_ups, 0);
            r.bodies[0].prev_action = 0xC0;
            r.Run();
            const std::string what = used_up ? "used up" : "kept";
            CHECK_MSG(r.host.pick_ups == 1 && r.host.item == ITEM_ID, what + ": the pick-up, its item");
            CHECK_MSG(item.state_flags & SpriteBody::SF_SHOP_LIFTED, what + ": SF_SHOP_LIFTED");
            CHECK_MSG(r.host.latches == std::vector<uint8_t>{0x60}, what + ": the latch");
            CHECK_MSG(r.host.ended == (used_up ? std::vector<uint16_t>{0x10} : std::vector<uint16_t>{}), what + ": the carry's end");
            CHECK_MSG((item.parked == SpriteBody::Parked::XY) == used_up, what + ": parked");
            if (used_up)
            {
                continue;
            }
            r.Run();
            CHECK_MSG(r.host.pick_ups == 1, what + ": once a lift");
            // Put down (not carried, not on a counter): SF_SHOP_LIFTED cleared; lifted again, again
            item.state_flags = static_cast<uint8_t>(item.state_flags & ~SpriteBody::SF_CARRIED);
            r.Run();
            CHECK_MSG(!(item.state_flags & SpriteBody::SF_SHOP_LIFTED), what + ": SF_SHOP_LIFTED cleared");
            item.state_flags |= SpriteBody::SF_CARRIED;
            r.Run();
            CHECK_MSG(r.host.pick_ups == 2, what + ": lifted again");
        }
    }

    // Item, a sequence started: UpdateEntities stops after it, the rest run from the next
    void TestItemStops()
    {
        Room r({Placed(20, 22), Placed(20, 25, FIRST_ITEM + ITEM_ID), Placed(20, 28)});
        r.host.sequence = true;
        r.Body(1).state_flags |= SpriteBody::SF_CARRIED;
        r.bodies[0].prev_action = 0xC0;
        const uint8_t first = r.State(0).param, last = r.State(2).param;
        const auto stopped = r.Run();
        CHECK(stopped == std::optional<std::size_t>(1));
        CHECK_EQ(r.State(0).param, static_cast<uint8_t>(first - 1));
        CHECK_EQ(r.State(2).param, last);
        CHECK(r.host.latches.empty());
        // The sequence over: its after, then the rest of the frame from the next
        r.host.sequence = false;
        CHECK(r.host.pending != nullptr);
        if (!r.host.pending)
        {
            return;
        }
        r.host.pending(true);
        CHECK(r.Body(1).parked == SpriteBody::Parked::XY);
        CHECK(r.host.ended == std::vector<uint16_t>{0x10});
        CHECK(!r.Run(2));
        CHECK_EQ(r.State(0).param, static_cast<uint8_t>(first - 1));
        CHECK_EQ(r.State(2).param, static_cast<uint8_t>(last - 1));
    }

    // Item, lying on a counter: the put-down once; again once it left and came back; not falling,
    // nor off the floor's height
    void TestItemCounter()
    {
        Room r({Placed(20, 25, FIRST_ITEM + ITEM_ID)});
        SpriteBody& item = r.Body(0);
        item.ground = 0x020E; // Height 2, a counter
        item.box.z = 0x20;
        r.Run();
        CHECK_EQ(r.host.put_downs, 1);
        CHECK(item.combat_flags & SpriteBody::CF_SHOP_PUTDOWN);
        r.Run();
        CHECK_EQ(r.host.put_downs, 1);
        item.box.z = 0x21; // Above it
        r.Run();
        CHECK(!(item.combat_flags & SpriteBody::CF_SHOP_PUTDOWN));
        item.box.z = 0x20;
        item.action = SpriteBody::ACT_FALL;
        r.Run();
        CHECK_EQ(r.host.put_downs, 1);
        item.action = 0;
        r.Run();
        CHECK_EQ(r.host.put_downs, 2);
        item.ground = 0x020D; // Not a counter
        r.Run();
        CHECK(!(item.combat_flags & SpriteBody::CF_SHOP_PUTDOWN));
        CHECK_EQ(r.host.put_downs, 2);
    }

    // OnTick's UpdateCarriedSpritePos
    void TestCarriedPos()
    {
        for (const bool keeps : {false, true})
        {
            Room r({Placed(22, 25)});
            SpriteBody& body = r.Body(0);
            SpriteBody& player = r.bodies[0];
            if (keeps)
            {
                body.graphic = KEEPS_FACING;
            }
            player.facing = SpriteBody::FACING_SW;
            player.box.z_end = 0x50;
            player.ground = 0x0103;
            body.state_flags |= SpriteBody::SF_CARRIED;
            body.underneath = 4;
            r.Run();
            CHECK(body.box.z_end == 0x50 && body.box.z == 0x50 - body.height + 1);
            CHECK(body.centre_x == player.centre_x && body.centre_y == player.centre_y && body.cell_x == 20 && body.cell_y == 20);
            CHECK(body.ground == 0x0103 && body.underneath == 0);
            CHECK_EQ(body.facing, keeps ? SpriteBody::FACING_NE : SpriteBody::FACING_SW);
        }
        Room r({Placed(22, 25)});
        r.Body(0).state_flags |= SpriteBody::SF_GRABBED;
        r.bodies[0].underneath = 3;
        const uint16_t x = r.Body(0).centre_x;
        r.Run();
        CHECK(r.Body(0).underneath == 3 && r.Body(0).centre_x == x);
    }

    // No rules: not bound
    void TestUnbound()
    {
        logs.clear();
        Room r({Placed(20, 25), Placed(20, 28, FIRST_ITEM + ITEM_ID)}, false);
        r.Let(0, THROWN);
        r.Body(1).state_flags |= SpriteBody::SF_CARRIED;
        r.bodies[0].prev_action = 0xC0;
        const uint16_t y = r.Body(0).centre_y;
        r.Run();
        r.Run();
        CHECK_EQ(r.Body(0).centre_y, y);
        CHECK_EQ(r.State(0).param, 0);
        CHECK_EQ(r.host.pick_ups, 0);
        // (Each script's stop logged, named by where its pointer is)
        CHECK_EQ(CountLogs("doesn't run yet"), 2u);
    }
}

int main()
{
    TestThrownDropped();
    TestThrownSettles();
    TestThrownRides();
    TestThrownBlocked();
    TestRestores();
    TestPutDown();
    TestSpecialAnimation();
    TestItemPickUp();
    TestItemStops();
    TestItemCounter();
    TestCarriedPos();
    TestUnbound();
    std::printf("carry_commands_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
