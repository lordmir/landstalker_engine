#include "BehaviourContext.h"
#include "combat/EnemyDamage.h"
#include "state/GameRules.h"
#include "state/GameState.h"

#include <algorithm>
#include <utility>

// The behaviour commands the carry puts an object on (spritebehaviours.asm, "SB" below, byte for
// byte): a thrown or dropped object's flight ($10 EB_ThrownObject, $2F the item's), an object put
// down on a moving platform sliding off ($16 EB_PutDownObject, $32 the item's), a lifted item's
// shop routines ($2E EB_Item) and a vase breaking ($55 EB_SpecialAnimation). None of them moves the
// script on: each stays on its word until it puts back what the pick-up saved, or another one. Their
// values (ThrowSpeedTable, the phases, the sounds, the vase) are the archive's (ActionRules: thrown,
// item, special_animation, carry_commands), the same code in every release.

namespace
{
    using namespace behaviour;
    using Stop = BehaviourState::Stop;

    constexpr Flow STAY = Flow::END_TICK;
    // AnimAction1's ACT_AIR_MASK ($30: ACT_FALL, ACT_JUMP): the object was in the air last frame
    constexpr uint16_t AIR = SpriteBody::ACT_FALL | SpriteBody::ACT_JUMP;
    // DIR_FLIP: a bounce turns it round
    constexpr uint8_t DIR_FLIP = 0x80;
    // GroundType's floor bits (GroundHeight's low byte & $3F)
    constexpr uint16_t FLOOR_TYPE_BITS = 0x3F;
    // The latch EB_Item sets (move.b #$60,(g_SwordButtonMask): CTRLBF_AC)
    constexpr uint8_t BUTTONS_AC = 0x60;

    const ActionRules& Rules(Context& c)
    {
        // (Bound only with the rules: EntityBehaviours' constructor)
        return *c.GetData().actions;
    }

    // The saved behaviour put back (SavedBehaviourLUTPtr, SavedBehavParam, SavedBehavCmd, SavedSpeed),
    // with the engine's stop it was saved with
    void PutBackSaved(Context& c)
    {
        const EntityBehaviours::Entity::Saved& saved = c.entity.saved;
        c.state.ptr = saved.ptr;
        c.state.param = saved.param;
        c.state.cmd = saved.cmd;
        c.state.stopped = saved.stopped;
        c.Body().speed = saved.speed;
    }

    void SetWord(Context& c, uint8_t cmd, uint8_t param = 0)
    {
        c.state.cmd = cmd;
        c.state.param = param;
    }

    // The sprite table's slots past the bodies for combat's writes inside a tick (the struck
    // enemy's script and hostility: EntityBehaviours'), each kept for the tick's undo
    class TickSlots : public combat::EnemySlots
    {
    public:
        explicit TickSlots(Context& c) : c(c) {}
        uint8_t SpriteType(std::size_t slot) const override
        {
            return static_cast<uint8_t>(c.Entities().at(slot - 1).type & 0xFF);
        }
        void SetDialogue(std::size_t slot, uint16_t dialogue) override
        {
            // (Not from a tick: ProcessDeadEnemies')
            (void)slot;
            (void)dialogue;
        }
        void SetInitHostile(std::size_t slot, bool hostile) override
        {
            uint8_t& interact = c.Entities().at(slot - 1).spawn.interact;
            c.Journal().Byte(interact);
            interact = static_cast<uint8_t>(hostile ? interact | SpriteBody::IF_HOSTILE : interact & ~SpriteBody::IF_HOSTILE);
        }
        Load LoadBehaviour(std::size_t slot, uint16_t index) override
        {
            c.owner.AiLoadBehaviour(slot - 1, index);
            return {};
        }
        void SetBehaviourWord(std::size_t slot, uint16_t word) override
        {
            EntityBehaviours::Entity& entity = c.Entities().at(slot - 1);
            c.Journal().Undo(&entity.state, [&state = entity.state, was = entity.state] { state = was; });
            entity.state.cmd = static_cast<uint8_t>(word & 0xFF);
            entity.state.param = static_cast<uint8_t>(word >> 8);
            entity.state.stopped = Stop::NONE;
        }
        void RunEnemyAiB(std::size_t) override {}
        void BecameLoot(std::size_t) override {}

    private:
        Context& c;
    };

    // The enemy hit of a thrown object (EB_ThrownObject's _toHitEnemy, SB:647-680: a struck hostile,
    // not hurt and not invincible, that isn't a permanent one, takes the player's damage as from an
    // attack, g_ChargedSword's boost and hit effect too): combat::ThrownObjectHit, by the session's
    // rules (none: logged once)
    void ThrownObjectHit(Context& c, int blocker)
    {
        if (blocker <= 0 || static_cast<std::size_t>(blocker) >= c.bodies.size())
        {
            return;
        }
        const combat::EnemyDamageRules* rules = c.owner.GetEnemyDamage();
        if (!rules)
        {
            const SpriteBody& struck = c.bodies[static_cast<std::size_t>(blocker)];
            if ((struck.interact & (SpriteBody::IF_HOSTILE | SpriteBody::IF_HURT)) == SpriteBody::IF_HOSTILE)
            {
                c.Log("A thrown object struck an enemy, which takes damage in the game: this session has no enemy damage rules "
                      "(first: " + c.Name() + ")",
                      "thrown object hit");
            }
            return;
        }
        const GameState* state = c.GetSession().state;
        const uint8_t charged = state ? state->transient.combat.charged_sword : 0;
        const uint16_t max_health = state ? state->max_health : 0;
        c.Journal().Body(c.bodies, static_cast<std::size_t>(blocker));
        TickSlots slots(c);
        combat::ThrownObjectHit(c.bodies, static_cast<std::size_t>(c.self), static_cast<std::size_t>(blocker), slots, *rules, charged,
                                max_health, c.random, c.sounds);
    }

    // (CB11) $5A EB_ProjectileHitEnemies (SB:2056-2096): a step; not stopped, the count
    // (BehavParam) down, the next command at once at 0 (ProcessNextCmdImmediately_2). Stopped, it
    // despawns (EB_DespawnEntity: HideSprite), then a sprite that stopped it takes the hit
    // (combat::ProjectileHit, by g_ChargedSword as it is now: the swing's, until the next), by the
    // session's rules (none: logged once)
    Flow ProjectileHitEnemies(Context& c)
    {
        const SpriteStep step = Step(c, false);
        if (!step.blocked)
        {
            if (CountDown(c) != 0)
            {
                return STAY;
            }
            return Next(c, 2);
        }
        HideSprite(c.Body());
        // tst.b d7; bpl _phDone: a sprite (a0) stopped it
        if (!step.by_sprite || step.blocker < 0 || static_cast<std::size_t>(step.blocker) >= c.bodies.size())
        {
            return STAY;
        }
        const combat::EnemyDamageRules* rules = c.owner.GetEnemyDamage();
        if (!rules)
        {
            const SpriteBody& struck = c.bodies[static_cast<std::size_t>(step.blocker)];
            if ((struck.interact & (SpriteBody::IF_HOSTILE | SpriteBody::IF_HURT)) == SpriteBody::IF_HOSTILE)
            {
                c.Log("The charged sword's projectile struck an enemy, which takes damage in the game: this session has no enemy "
                      "damage rules (first: " + c.Name() + ")",
                      "projectile hit");
            }
            return STAY;
        }
        const GameState* state = c.GetSession().state;
        const uint8_t charged = state ? state->transient.combat.charged_sword : 0;
        const uint16_t max_health = state ? state->max_health : 0;
        c.Journal().Body(c.bodies, static_cast<std::size_t>(step.blocker));
        TickSlots slots(c);
        combat::ProjectileHit(c.bodies, static_cast<std::size_t>(step.blocker), slots, *rules, charged, max_health, c.random, c.sounds);
        return STAY;
    }

    // $10 EB_ThrownObject, $2F the item's (SB:612-741): the phase (BehavParam) on by one a tick. While
    // the phase was below ride, or from aimed to aimed_ride_end, it rides the player's jump (its z
    // just above their head). It moves at ThrowSpeedTable[phase]; stopped (MoveSpriteForward's carry),
    // block_sound, the enemy hit (ThrownObjectHit), then a vase breaks (no longer liftable,
    // SpecialAnimation) and anything else turns round. Then, by the new phase: from aimed_settle, or from drop_settle
    // below aimed, it settles once it wasn't in the air last frame; from aimed_end, or at drop_end,
    // it stops. Settled or stopped, the pick-up's saved behaviour comes back: but one that was
    // itself a carry's command stops dead (ThrownObject, PutDownObject, PutDownItem: the word
    // cleared) or (ThrownItem) is an item again, its Speed 0 either way.
    Flow Thrown(Context& c)
    {
        const ActionRules& rules = Rules(c);
        const ActionRules::Thrown& t = rules.thrown;
        const ActionRules::CarryCommands& commands = rules.carry_commands;
        SpriteBody& body = c.Body();
        const SpriteBody& player = c.bodies[0];
        const uint8_t phase = c.state.param;
        c.state.param = static_cast<uint8_t>(phase + 1);
        const bool rides = phase < t.ride || (phase >= t.aimed && phase < t.aimed_ride_end);
        if (rides && (player.action & SpriteBody::ACT_JUMP))
        {
            const auto z = static_cast<uint16_t>(player.box.z_end + 1);
            body.box.z = z;
            body.box.z_end = static_cast<uint16_t>(z + body.height - 1);
        }
        // ext.w d0: the table read by the signed phase
        const int index = static_cast<int8_t>(phase);
        uint8_t speed = 0;
        if (index >= 0 && static_cast<std::size_t>(index) < t.speeds.size())
        {
            speed = t.speeds[static_cast<std::size_t>(index)];
        }
        else
        {
            c.Log("A thrown object's phase " + std::to_string(phase) +
                      " reads past ThrowSpeedTable, into the code after it in the game: it stands (first: " + c.Name() + ")",
                  "thrown speed");
        }
        body.speed = speed;
        const SpriteStep step = Step(c, false);
        if (step.blocked)
        {
            c.sounds.push_back(static_cast<uint8_t>(t.block_sound));
            if (step.by_sprite && step.blocker >= 0)
            {
                ThrownObjectHit(c, step.blocker);
            }
            if (body.graphic == t.break_graphic)
            {
                body.interact = static_cast<uint8_t>(body.interact & ~SpriteBody::IF_LIFTABLE);
                SetWord(c, commands.special_animation);
                body.speed = 0;
                return STAY;
            }
            body.facing = static_cast<uint8_t>(body.facing ^ DIR_FLIP);
        }
        const uint8_t now = c.state.param;
        const bool settles = now >= t.aimed_settle || (now < t.aimed && now >= t.drop_settle);
        const bool settled = settles && (body.prev_action & AIR) == 0;
        if (!settled && now < t.aimed_end && now != t.drop_end)
        {
            return STAY;
        }
        const uint8_t saved = c.entity.saved.cmd;
        if (saved == commands.thrown || saved == commands.put_down || saved == commands.put_down_item)
        {
            SetWord(c, 0);
            body.speed = 0;
        }
        else if (saved == commands.thrown_item)
        {
            SetWord(c, commands.item);
            body.speed = 0;
        }
        else
        {
            PutBackSaved(c);
        }
        return STAY;
    }

    // $16 EB_PutDownObject, $32 the item's (SB:743-781): put down on a platform that moves, it slides
    // the platform's way at its speed. The phase on by one a tick: at 0 it steps; negative (the
    // put-down's delay) it waits; else, not in the air last frame, it settles, and otherwise steps.
    // A step stopped settles it. Settled, the pick-up's saved behaviour comes back, but one that was
    // a carry's command stops (ThrownObject, PutDownObject, ThrownItem: the word cleared) or
    // (PutDownItem) is an item again, its Speed kept either way.
    Flow PutDownObject(Context& c)
    {
        const ActionRules::CarryCommands& commands = Rules(c).carry_commands;
        SpriteBody& body = c.Body();
        const uint8_t phase = c.state.param;
        c.state.param = static_cast<uint8_t>(phase + 1);
        bool settle = false;
        if (phase != 0)
        {
            if (phase & 0x80)
            {
                return STAY;
            }
            settle = (body.prev_action & AIR) == 0;
        }
        if (!settle)
        {
            settle = Step(c, false).blocked;
        }
        if (!settle)
        {
            return STAY;
        }
        const uint8_t saved = c.entity.saved.cmd;
        if (saved == commands.thrown || saved == commands.put_down || saved == commands.thrown_item)
        {
            SetWord(c, 0);
        }
        else if (saved == commands.put_down_item)
        {
            SetWord(c, commands.item);
        }
        else
        {
            PutBackSaved(c);
        }
        return STAY;
    }

    // $2E EB_Item (SB:1449-1499): a shop's or a room's item. Carried, once the player's previous
    // frame had both carry bits (Player_AnimAction1 & pose), the first time each lift
    // (SF_SHOP_LIFTED): the shop's pick-up (RunShopItemPickUp: the shopkeeper's, or GainItem outside
    // a shop), which may stop the game; then, if it used the item up (g_ShopItemId negative), the
    // item parked, the player's head lowered by consumed_head and the carry over; and the latch.
    // Not carried: lying on a counter floor (GroundType), not falling, its z the floor's, the first
    // time (CF_SHOP_PUTDOWN) the shop's put-down (RunShopItemPutDown), the item parked if used up;
    // anywhere else CF_SHOP_PUTDOWN cleared. Its word is never moved on.
    Flow Item(Context& c)
    {
        const ActionRules& rules = Rules(c);
        SpriteBody& body = c.Body();
        EntityBehaviours::CarryHost* host = c.Host();
        const std::size_t index = static_cast<std::size_t>(c.self - 1);
        SpriteList* bodies = &c.bodies;
        const int self = c.self;
        if (body.state_flags & SpriteBody::SF_CARRIED)
        {
            if ((c.bodies[0].prev_action & rules.item.pose) != rules.item.pose)
            {
                return STAY;
            }
            if (body.state_flags & SpriteBody::SF_SHOP_LIFTED)
            {
                return STAY;
            }
            body.state_flags |= SpriteBody::SF_SHOP_LIFTED;
            if (!host)
            {
                c.Log("A lifted item's shop routines need the player's actions, which this room has none of (first: " +
                          c.Name() + ")",
                      "item host");
                return STAY;
            }
            const uint16_t lower = rules.item.consumed_head;
            host->ShopItemPickUp(index, body.gold, [bodies, self, host, lower](bool used_up) {
                if (used_up)
                {
                    MoveSpriteOffscreen(bodies->at(static_cast<std::size_t>(self)));
                    host->EndCarry(lower);
                }
                host->SetButtonLatch(BUTTONS_AC);
            });
            if (host->StartedSequence())
            {
                c.StopForSequence();
            }
            return STAY;
        }
        body.state_flags = static_cast<uint8_t>(body.state_flags & ~SpriteBody::SF_SHOP_LIFTED);
        const auto floor_z = static_cast<uint16_t>(static_cast<uint8_t>((body.ground >> 8) << 4));
        const bool on_counter = (body.ground & FLOOR_TYPE_BITS) == rules.item.counter_floor &&
                                !(body.action & SpriteBody::ACT_FALL) && body.box.z == floor_z;
        if (!on_counter)
        {
            body.combat_flags = static_cast<uint8_t>(body.combat_flags & ~SpriteBody::CF_SHOP_PUTDOWN);
            return STAY;
        }
        if (body.combat_flags & SpriteBody::CF_SHOP_PUTDOWN)
        {
            return STAY;
        }
        body.combat_flags |= SpriteBody::CF_SHOP_PUTDOWN;
        if (!host)
        {
            return STAY;
        }
        host->ShopItemPutDown(index, body.gold, [bodies, self](bool used_up) {
            if (used_up)
            {
                MoveSpriteOffscreen(bodies->at(static_cast<std::size_t>(self)));
            }
        });
        if (host->StartedSequence())
        {
            c.StopForSequence();
        }
        return STAY;
    }

    // $55 EB_SpecialAnimation (SB:1972-2010), a vase breaking: the counter (BehavParam) on by one a
    // tick. At 0 the sound and the animation's first frame; at frame_1_at its second; at frame_2_at
    // its third, its box's top and height lowered by shrink; after that it flickers (IF_NO_DRAW
    // toggled) and from hide_at it is hidden (HideSprite), a tick at a time.
    Flow SpecialAnimation(Context& c)
    {
        const ActionRules::SpecialAnimation& rules = Rules(c).special_animation;
        SpriteBody& body = c.Body();
        const uint8_t count = c.state.param;
        c.state.param = static_cast<uint8_t>(count + 1);
        const auto pose = [&](uint16_t frame) {
            c.state.special_pose = std::pair<uint16_t, uint16_t>{rules.animation, frame};
            body.layout_dirty = true;
        };
        if (count == 0)
        {
            c.sounds.push_back(static_cast<uint8_t>(rules.sound));
            pose(0);
            return STAY;
        }
        if (count == rules.frame_1_at)
        {
            pose(rules.frame_1);
            return STAY;
        }
        if (count < rules.frame_2_at)
        {
            return STAY;
        }
        if (count == rules.frame_2_at)
        {
            pose(rules.frame_2);
            body.box.z_end = static_cast<uint16_t>(body.box.z_end - rules.shrink);
            body.height = static_cast<uint8_t>(body.height - rules.shrink);
            return STAY;
        }
        body.interact = static_cast<uint8_t>(body.interact ^ SpriteBody::IF_NO_DRAW);
        if (count >= rules.hide_at)
        {
            HideSprite(body);
        }
        return STAY;
    }
}

namespace
{
    // $2D EB_Loot (SB:1324-1442): a dropped item box or money bag (ProcessDeadEnemies' _dropCommon).
    // Not the tick its drop marked its pose (AC_FRAME_DIRTY: Entity::loot_frame_dirty); else the
    // player or a hostile within reach takes it (the player's gold: AddGold; an item: GetItem and
    // the found text, CarryHost::LootItem, which stops the game; a hostile's: its gold, or the item
    // gone), or its timer (CurrentHealth) counts on, blinking, until it is gone. Its word is never
    // moved on.
    Flow Loot(Context& c)
    {
        const combat::EnemyDamageRules* rules = c.owner.GetEnemyDamage();
        if (!rules)
        {
            c.Log("A dropped item (EB_Loot) needs the enemy damage rules, which this session has none of: it stands (first: " +
                      c.Name() + ")",
                  "loot rules");
            return STAY;
        }
        const bool dirty = std::exchange(c.entity.loot_frame_dirty, false);
        using Kind = combat::LootOutcome::Kind;
        const std::size_t self = static_cast<std::size_t>(c.self);
        std::vector<uint8_t> gold_before(c.bodies.size());
        std::transform(c.bodies.begin(), c.bodies.end(), gold_before.begin(), [](const SpriteBody& b) { return b.gold; });
        combat::LootOutcome taken = combat::EbLoot(c.bodies, self, dirty, *rules);
        if (taken.kind == Kind::GOLD_ENEMY)
        {
            // (The hostile's gold, kept for the tick's undo as it was)
            SpriteBody& enemy = c.bodies[taken.picker];
            const uint8_t now = enemy.gold;
            enemy.gold = gold_before[taken.picker];
            c.Journal().Body(c.bodies, taken.picker);
            enemy.gold = now;
        }
        c.sounds.insert(c.sounds.end(), taken.sounds.begin(), taken.sounds.end());
        GameState* state = c.GetSession().state;
        if (taken.kind == Kind::GOLD_PLAYER && state)
        {
            c.Journal().Story(*state);
            GameRules::AddGold(*state, taken.gold);
        }
        if (taken.kind == Kind::ITEM_PLAYER)
        {
            EntityBehaviours::CarryHost* host = c.Host();
            SpriteList* bodies = &c.bodies;
            const auto despawn = [bodies, self]() { MoveSpriteOffscreen(bodies->at(self)); };
            if (!host)
            {
                if (state && taken.item < state->inventory.Count())
                {
                    c.Journal().Story(*state);
                    GameRules::GiveItem(*state, taken.item, std::nullopt);
                }
                despawn();
                return STAY;
            }
            host->LootItem(self - 1, taken.item, despawn);
            if (host->StartedSequence())
            {
                c.StopForSequence();
            }
        }
        return STAY;
    }
}

namespace behaviour
{
    const std::vector<Binding>& CarryBindings()
    {
        static const std::vector<Binding> bindings = {
            {"ThrownObject", 2, &Thrown},
            {"ThrownItem", 2, &Thrown},
            {"PutDownObject", 2, &PutDownObject},
            {"PutDownItem", 2, &PutDownObject},
            {"Item", 1, &Item},
            {"SpecialAnimation", 2, &SpecialAnimation},
            {"Loot", 1, &Loot},
        };
        return bindings;
    }

    const std::vector<Binding>& CombatBindings()
    {
        static const std::vector<Binding> bindings = {
            {"ProjectileHitEnemies", 2, &ProjectileHitEnemies},
        };
        return bindings;
    }
}
