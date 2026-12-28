#include "EnemyDamage.h"

#include "CombatRules.h"
#include "../ActionRules.h"
#include "../state/FlagSet.h"
#include "../state/GameState.h"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace combat
{
    namespace
    {
        uint8_t Sound(const CombatRules& rules, const char* section, const char* key)
        {
            const int64_t value = rules.Get(section, key);
            if (value < 0 || value > 0xFF)
            {
                throw std::runtime_error(std::string("combat.yaml's ") + section + "." + key + " is past a byte, which the engine's " +
                                         "sound queue holds");
            }
            return static_cast<uint8_t>(value);
        }

        template <typename T>
        T Value(const CombatRules& rules, const char* section, const char* key, std::size_t index = 0)
        {
            return static_cast<T>(rules.Get(section, key, index));
        }

        // The loops' first count (moveq #14,d7: the 15 slots of the game's table), or the room's
        // entities' less one past them
        uint16_t FirstCount(const SpriteList& bodies)
        {
            const std::size_t entities = bodies.empty() ? 0 : bodies.size() - 1;
            return static_cast<uint16_t>(std::max<std::size_t>(15, entities) - 1);
        }

        // dbf: the count down, true while it hasn't gone past 0
        bool Dbf(uint16_t& d7)
        {
            d7 = static_cast<uint16_t>(d7 - 1);
            return d7 != 0xFFFF;
        }

        // The X byte $7F (MoveSpriteOffscreen, the item rules, a pit): a slot the loops skip
        bool Parked(const SpriteBody& body)
        {
            return body.parked != SpriteBody::Parked::NO;
        }

        // ItemDropProbability 1 and no GoldOrChestContents: the permanent ones (the Sacred Tree, the balls)
        bool Permanent(const SpriteBody& body)
        {
            return body.drop_chance == 1 && body.gold == 0;
        }

        bool IsFlagSet(const FlagSet* flags, uint16_t flag)
        {
            return flags && flag < flags->Count() && flags->IsSet(flag);
        }

        void SetFlag(FlagSet* flags, uint16_t flag)
        {
            if (flags && flag < flags->Count())
            {
                flags->Set(flag);
            }
        }
    }

    EnemyDamageRules MakeEnemyDamageRules(const CombatRules& combat, const ActionRules& actions)
    {
        EnemyDamageRules r;
        r.max_health_shift = Value<uint8_t>(combat, "player_attack", "max_health_shift");
        r.minimum = Value<uint16_t>(combat, "player_attack", "minimum");
        r.spread = Value<uint16_t>(combat, "player_attack", "spread");
        for (std::size_t i = 0; i < 4; ++i)
        {
            r.boost[i] = Value<uint16_t>(combat, "charged", "boost", i);
            r.box[i] = Value<uint16_t>(combat, "sweep", "box_wide", i);
        }
        r.z_reach = Value<uint16_t>(combat, "sweep", "z_reach");
        r.clink_flag = Value<uint16_t>(combat, "sweep", "clink_flag");
        r.clink_sound = Sound(combat, "sweep", "clink_sound");
        // The archive's order (NW, NE, SW, SE) by the facing's number (NE 0, SE 1, SW 2, NW 3)
        r.knockback = {Value<uint16_t>(combat, "sweep", "knockback", 1), Value<uint16_t>(combat, "sweep", "knockback", 3),
                       Value<uint16_t>(combat, "sweep", "knockback", 2), Value<uint16_t>(combat, "sweep", "knockback", 0)};
        r.ghost_graphic = Value<uint8_t>(combat, "sweep", "ghost_graphic");
        r.ghost_behaviour = Value<uint16_t>(combat, "sweep", "ghost_behaviour");
        r.gola_graphic = Value<uint8_t>(combat, "sweep", "gola_graphic");
        r.gola_behaviour = Value<uint16_t>(combat, "sweep", "gola_behaviour");
        r.hit_sound = Sound(combat, "sweep", "hit_sound");
        r.release_frame = Value<uint8_t>(combat, "charged", "release_frame");
        r.projectile_sword = Value<uint8_t>(combat, "charged", "projectile_sword");
        r.quake_sword = Value<uint8_t>(combat, "charged", "quake_sword");
        r.statue_sword = Value<uint8_t>(combat, "charged", "statue_sword");
        r.projectile_x = Value<uint16_t>(combat, "charged", "projectile_x");
        r.projectile_y = Value<uint8_t>(combat, "charged", "projectile_y");
        r.projectile_z = Value<uint16_t>(combat, "charged", "projectile_z");
        r.projectile_type = Value<uint8_t>(combat, "charged", "projectile_d2");
        r.projectile_tiles = Value<uint16_t>(combat, "charged", "projectile_tiles");
        r.projectile_behaviour = Value<uint16_t>(combat, "charged", "projectile_behaviour");
        r.projectile_speed = Value<uint8_t>(combat, "charged", "projectile_speed");
        r.projectile_hitstun = Value<uint16_t>(combat, "charged", "projectile_hitstun");
        r.projectile_hit_sound = Sound(combat, "charged", "projectile_hit_sound");
        r.quake_knockback = Value<uint16_t>(combat, "charged", "quake_knockback");
        r.quake_room = Value<uint16_t>(combat, "charged", "quake_room");
        for (std::size_t i = 0; i < 3; ++i)
        {
            r.effect_swords[i] = Value<uint8_t>(combat, "charged", "hit_effect_swords", i);
            r.effect_bits[i] = Value<uint8_t>(combat, "charged", "hit_effect_bits", i);
            if (r.effect_bits[i] > 7)
            {
                throw std::runtime_error("combat.yaml's charged.hit_effect_bits holds a bit past a byte's");
            }
        }
        r.duel_flag_byte = Value<uint16_t>(combat, "enemy_death", "duel_flag_byte");
        r.scripted_flag = Value<uint16_t>(combat, "enemy_death", "scripted_flag");
        r.tree_flag = Value<uint16_t>(combat, "enemy_death", "tree_flag");
        r.tree_graphic = Value<uint8_t>(combat, "enemy_death", "tree_graphic");
        r.respawn_health = Value<uint16_t>(combat, "enemy_death", "respawn_health");
        r.death_sound = Sound(combat, "enemy_death", "sound");
        r.revive_type = Value<uint8_t>(combat, "enemy_death", "revive_type");
        r.revive_range = Value<uint16_t>(combat, "enemy_death", "revive_range");
        r.revive_below = Value<uint16_t>(combat, "enemy_death", "revive_below");
        for (std::size_t i = 0; i < 6; ++i)
        {
            r.revive_stages[i] = Value<uint8_t>(combat, "enemy_death", "revive_stages", i);
        }
        r.item_box_graphic = Value<uint8_t>(combat, "loot", "item_box_graphic");
        r.item_box_dialogue = Value<uint16_t>(combat, "loot", "item_box_dialogue");
        r.moneybag_graphic = Value<uint8_t>(combat, "loot", "moneybag_graphic");
        r.moneybag_dialogue = Value<uint16_t>(combat, "loot", "moneybag_dialogue");
        r.loot_word = Value<uint16_t>(combat, "loot", "behaviour");
        r.tall_height = Value<uint8_t>(combat, "loot", "tall_height");
        r.drop_z = Value<uint16_t>(combat, "loot", "drop_z");
        r.drop_size = Value<uint8_t>(combat, "loot", "drop_size");
        r.drop_height = Value<uint8_t>(combat, "loot", "drop_height");
        r.reach = Value<uint16_t>(combat, "loot", "reach");
        r.item_sound = Sound(combat, "loot", "item_sound");
        r.gold_sound = Sound(combat, "loot", "gold_sound");
        r.gold_cap = Value<uint8_t>(combat, "loot", "gold_cap");
        r.blink = Value<uint16_t>(combat, "loot", "blink");
        r.blink_mask = Value<uint8_t>(combat, "loot", "blink_mask");
        r.fast_blink = Value<uint16_t>(combat, "loot", "fast_blink");
        r.expire = Value<uint16_t>(combat, "loot", "expire");
        r.thrown_knockback = actions.thrown.hit_knockback;
        if (actions.thrown.hit_sound > 0xFF)
        {
            throw std::runtime_error("player_actions.yaml's thrown.hit_sound is past a byte, which the engine's sound queue holds");
        }
        r.thrown_sound = static_cast<uint8_t>(actions.thrown.hit_sound);
        r.found = actions.loot.found;
        r.found_article = actions.loot.found_article;
        return r;
    }

    uint16_t PlayerDamageOutput(uint16_t defence, uint16_t player_max_health, uint8_t charged_sword, const EnemyDamageRules& rules,
                                GameRandom& random)
    {
        // move.w (Player_MaxHealth).l,d0; lsr.w #shift,d0; sub.w d1,d0; bmi _clampMin;
        // cmpi.w #minimum,d0; bcc _rollDamage; _clampMin: move.w #minimum,d0
        uint16_t base = static_cast<uint16_t>((player_max_health >> rules.max_health_shift) - defence);
        if ((base & 0x8000) != 0 || base < rules.minimum)
        {
            base = rules.minimum;
        }
        // move.w d0,d1; lsr.w #8,d0; GenerateRandomNumber(spread); mulu.w d7,d0; add.w d1,d0
        const auto roll = static_cast<uint32_t>(random.Next(rules.spread));
        uint16_t damage = static_cast<uint16_t>(((base >> 8) * roll + base) & 0xFFFF);
        // The boost: ext.w; add.b d1,d1; ChargedSwordBoost-2(pc,d1.w): the swords 1-4 (no release
        // sets another)
        if (charged_sword >= 1 && charged_sword <= rules.boost.size())
        {
            // mulu.w d1,d0; divu.w #$100,d0: a quotient past a word leaves d0 as the product
            const uint32_t product = static_cast<uint32_t>(damage) * rules.boost[charged_sword - 1u];
            const uint32_t quotient = product / 0x100;
            damage = static_cast<uint16_t>(quotient > 0xFFFF ? product & 0xFFFF : quotient);
        }
        return damage;
    }

    void StartEnemyHitstun(SpriteBody& body, uint8_t charged_sword, const EnemyDamageRules& rules)
    {
        body.action = static_cast<uint16_t>(body.action | ACT_HIT);
        body.ai_state = 0;
        body.interact = static_cast<uint8_t>(body.interact | SpriteBody::IF_HURT);
        body.hit_effect = static_cast<uint8_t>(body.hit_effect & ~SpriteBody::RF_HIT_EFFECT);
        if (charged_sword == 0)
        {
            return;
        }
        for (std::size_t i = 0; i < rules.effect_swords.size(); ++i)
        {
            if (charged_sword == rules.effect_swords[i])
            {
                body.hit_effect = static_cast<uint8_t>(body.hit_effect | (1u << rules.effect_bits[i]));
                return;
            }
        }
    }

    void MarkEnemyDead(SpriteList& bodies, std::size_t slot, EnemySlots& slots, const EnemyDamageRules& rules, GameRandom& random,
                       uint16_t& d6, uint16_t& d7)
    {
        SpriteBody& body = bodies[slot];
        body.interact = static_cast<uint8_t>(body.interact & ~SpriteBody::IF_HOSTILE);
        slots.SetBehaviourWord(slot, 0);
        body.behaviour_param = 0;
        body.combat_flags = static_cast<uint8_t>(body.combat_flags | SpriteBody::CF_DIED);
        body.ai_counter = 0;
        const bool mummy = slots.SpriteType(slot) == rules.revive_type;
        if (mummy)
        {
            d6 = rules.revive_range;
            d7 = static_cast<uint16_t>(random.Next(rules.revive_range));
            if (d7 >= rules.revive_below)
            {
                body.ai_counter = 1;
                slots.SetInitHostile(slot, false);
            }
        }
        // ResetSpriteActions keeps a reviving Mummy 3's attack bits (SpriteType and AICounter)
        body.keep_attack_actions = mummy && body.ai_counter != 0;
    }

    bool AnyHostileEnemies(const SpriteList& bodies)
    {
        uint16_t d7 = FirstCount(bodies);
        for (std::size_t slot = 1; slot < bodies.size(); ++slot)
        {
            const SpriteBody& body = bodies[slot];
            if (body.list_end)
            {
                break;
            }
            if (!Parked(body) && (body.interact & (SpriteBody::IF_HOSTILE | SpriteBody::IF_HURT)) == SpriteBody::IF_HOSTILE &&
                !Permanent(body))
            {
                return true;
            }
            if (!Dbf(d7))
            {
                break;
            }
        }
        return false;
    }

    namespace
    {
        // _SpawnChargeProjectile (:536-577)
        void SpawnChargeProjectile(SpriteList& bodies, EnemySlots& slots, const EnemyDamageRules& rules, AttackOutcome& out)
        {
            if (!AnyHostileEnemies(bodies))
            {
                return;
            }
            const SpriteBody& player = bodies[0];
            // move.w (Player_X).l,d0: X the high byte, Y the low; by the facing (andi.b #DIR_MASK)
            uint16_t word = static_cast<uint16_t>((player.cell_x & 0xFF) << 8 | (player.cell_y & 0xFF));
            const uint8_t facing = static_cast<uint8_t>(player.facing & SpriteBody::FACING_MASK);
            switch (facing)
            {
            case SpriteBody::FACING_NE: // subq.b #y,d0
                word = static_cast<uint16_t>((word & 0xFF00) | ((word - rules.projectile_y) & 0xFF));
                break;
            case SpriteBody::FACING_SE: // addi.w #x,d0
                word = static_cast<uint16_t>(word + rules.projectile_x);
                break;
            case SpriteBody::FACING_SW: // addq.b #y,d0
                word = static_cast<uint16_t>((word & 0xFF00) | ((word + rules.projectile_y) & 0xFF));
                break;
            default: // subi.w #x,d0
                word = static_cast<uint16_t>(word - rules.projectile_x);
                break;
            }
            EnemySlots::ChargeProjectile spawn;
            spawn.cell_x = static_cast<uint8_t>(word >> 8);
            spawn.cell_y = static_cast<uint8_t>(word & 0xFF);
            spawn.facing = facing;
            spawn.z = static_cast<uint16_t>(player.box.z + rules.projectile_z);
            spawn.sub_x = static_cast<uint8_t>(player.centre_x & 0x0F);
            spawn.sub_y = static_cast<uint8_t>(player.centre_y & 0x0F);
            spawn.type = rules.projectile_type;
            spawn.tiles = rules.projectile_tiles;
            spawn.behaviour = rules.projectile_behaviour;
            spawn.speed = rules.projectile_speed;
            out.spawned = slots.SpawnChargeProjectile(spawn);
        }

        // _ScreenQuakeAttack (:461-513): from Sprite1, d7 = 14 (FirstCount), d6 cleared
        void ScreenQuakeAttack(SpriteList& bodies, EnemySlots& slots, const EnemyDamageRules& rules, AttackRam& ram, GameRandom& random,
                               AttackOutcome& out)
        {
            uint16_t d6 = 0;
            uint16_t d7 = FirstCount(bodies);
            for (std::size_t slot = 1; slot < bodies.size(); ++slot)
            {
                SpriteBody& body = bodies[slot];
                if (body.list_end) // move.b (a5),d5; bmi _quakeCheckRoom
                {
                    break;
                }
                if (!Parked(body) && (body.interact & (SpriteBody::IF_HOSTILE | SpriteBody::IF_HURT)) == SpriteBody::IF_HOSTILE &&
                    !Permanent(body))
                {
                    // tst.l ScreenX(a5); beq _quakeMark: off the screen, or invincible, only marked
                    const bool on_screen = ram.on_screen && slot < ram.on_screen->size() && (*ram.on_screen)[slot];
                    if (on_screen && !(body.combat_flags & SpriteBody::CF_INVINCIBLE))
                    {
                        const uint16_t damage = PlayerDamageOutput(body.defence, ram.player_max_health, ram.charged_sword, rules, random);
                        const uint16_t health = body.health;
                        body.health = static_cast<uint16_t>(health - damage);
                        if (health > damage)
                        {
                            StartEnemyHitstun(body, ram.charged_sword, rules);
                            slots.LoadBehaviour(slot, rules.quake_knockback);
                            out.hit.push_back(slot);
                        }
                        else
                        {
                            // (Mummy 3's roll leaves d6 and d7 as MarkEnemyDead does: the loop
                            // counts on from its roll)
                            MarkEnemyDead(bodies, slot, slots, rules, random, d6, d7);
                            out.killed.push_back(slot);
                        }
                    }
                    d6 = 1; // _quakeMark: move.b #$01,d6
                    out.marked.push_back(slot);
                }
                if (!Dbf(d7))
                {
                    break;
                }
            }
            // cmpi.w #ROOM_LAVA_STATUE,(g_CurrentRoom).l; beq; tst.b d6; beq
            out.gaia_effect = ram.room == rules.quake_room || (d6 & 0xFF) != 0;
        }
    }

    AttackOutcome HandleAttack(SpriteList& bodies, EnemySlots& slots, const EnemyDamageRules& rules, AttackRam& ram, GameRandom& random)
    {
        AttackOutcome out;
        if (bodies.empty())
        {
            return out;
        }
        // bclr #0,(g_GaiaAttackQueued).l; bne _GaiaStatueQuake
        if (ram.gaia_attack_queued & 1)
        {
            ram.gaia_attack_queued = static_cast<uint8_t>(ram.gaia_attack_queued & ~1);
            ram.charged_sword = rules.statue_sword;
            out.kind = AttackOutcome::Kind::QUAKE;
            ScreenQuakeAttack(bodies, slots, rules, ram, random, out);
            return out;
        }
        const uint16_t attack = ram.player_action & ACT_ATTACK_MASK;
        if (attack < ACT_ATTACK2)
        {
            return out;
        }
        if (attack == ACT_ATTACK3 && ram.charged_sword == rules.projectile_sword && ram.swing_frame == rules.release_frame)
        {
            out.kind = AttackOutcome::Kind::PROJECTILE;
            SpawnChargeProjectile(bodies, slots, rules, out);
            return out;
        }
        // _CheckFullCharge: the wide box, whatever the attack
        if (ram.charged_sword == rules.quake_sword && ram.swing_frame == rules.release_frame)
        {
            out.kind = AttackOutcome::Kind::QUAKE;
            ScreenQuakeAttack(bodies, slots, rules, ram, random, out);
            return out;
        }
        out.kind = AttackOutcome::Kind::SWEEP;
        const SpriteBody& player = bodies[0];
        // _SweepAttackHitbox
        uint16_t d1 = player.centre_y, d2 = player.centre_y, d3 = player.centre_x, d4 = player.centre_x;
        uint16_t d6 = player.box.z;
        uint16_t d7 = FirstCount(bodies);
        const uint16_t fwd = rules.box[0], side1 = rules.box[1], side2 = rules.box[2], near = rules.box[3];
        const int facing = player.facing >> 6; // NE 0, SE 1, SW 2, NW 3
        const auto add = [](uint16_t a, uint16_t b) { return static_cast<uint16_t>(a + b); };
        const auto sub = [](uint16_t a, uint16_t b) { return static_cast<uint16_t>(a - b); };
        switch (facing)
        {
        case 0: // _SweepFacingNE
            d1 = add(d1, near);
            d2 = sub(d2, fwd);
            d3 = sub(d3, side2);
            d4 = add(d4, side1);
            break;
        case 1: // _SweepFacingSE
            d1 = sub(d1, side2);
            d2 = add(d2, side1);
            d3 = sub(d3, near);
            d4 = add(d4, fwd);
            break;
        case 2: // _SweepFacingSW
            d1 = sub(d1, near);
            d2 = add(d2, fwd);
            d3 = sub(d3, side2);
            d4 = add(d4, side1);
            break;
        default: // _SweepFacingNW
            d1 = sub(d1, side2);
            d2 = add(d2, side1);
            d3 = add(d3, near);
            d4 = sub(d4, fwd);
            break;
        }
        for (std::size_t slot = 1;; ++slot)
        {
            // move.b (a5),d5; bmi: the end of the table (past the bodies, or a run-time end)
            if (slot >= bodies.size() || PastListEnd(bodies, slot))
            {
                break;
            }
            SpriteBody& body = bodies[slot];
            bool next = Parked(body) || (body.interact & (SpriteBody::IF_HOSTILE | SpriteBody::IF_HURT)) != SpriteBody::IF_HOSTILE;
            if (!next)
            {
                // The box's tests, each facing's own (unsigned words)
                const SpriteBox& box = body.box;
                if (facing == 0)
                {
                    next = d2 > box.y_end || d1 < box.y_start || d3 > box.x_end || d4 < box.x_start;
                }
                else if (facing == 3)
                {
                    next = d2 < box.y_start || d1 > box.y_end || d3 < box.x_start || d4 > box.x_end;
                }
                else
                {
                    next = d2 < box.y_start || d1 > box.y_end || d3 > box.x_end || d4 < box.x_start;
                }
            }
            if (!next)
            {
                // cmp.w HitBoxZEnd(a5),d6; bcc next; addi.w #z_reach,d6; cmp.w Z(a5),d6; bcc hit
                if (d6 >= body.box.z_end)
                {
                    next = true;
                }
                else
                {
                    d6 = add(d6, rules.z_reach);
                    if (d6 < body.box.z)
                    {
                        d6 = sub(d6, rules.z_reach); // _sweepZRestore
                        next = true;
                    }
                }
            }
            if (!next)
            {
                if (body.combat_flags & SpriteBody::CF_INVINCIBLE)
                {
                    SetFlag(ram.flags, rules.clink_flag);
                    out.sounds.push_back(rules.clink_sound);
                    out.clinked.push_back(slot);
                    d6 = sub(d6, rules.z_reach);
                }
                else
                {
                    const uint16_t damage = PlayerDamageOutput(body.defence, ram.player_max_health, ram.charged_sword, rules, random);
                    const uint16_t health = body.health;
                    body.health = sub(health, damage);
                    if (health > damage) // sub.w; bhi
                    {
                        StartEnemyHitstun(body, ram.charged_sword, rules);
                        uint16_t index = rules.knockback[static_cast<std::size_t>(facing)];
                        if (body.graphic == rules.ghost_graphic)
                        {
                            index = rules.ghost_behaviour;
                        }
                        else if (body.graphic == rules.gola_graphic)
                        {
                            index = rules.gola_behaviour;
                        }
                        // LoadSpriteBehaviour clobbers d1 and d2 (the box's y or x bounds)
                        const EnemySlots::Load load = slots.LoadBehaviour(slot, index);
                        d1 = static_cast<uint16_t>(load.offset);
                        if (load.length)
                        {
                            d2 = *load.length;
                        }
                        out.sounds.push_back(rules.hit_sound);
                        out.hit.push_back(slot);
                    }
                    else
                    {
                        MarkEnemyDead(bodies, slot, slots, rules, random, d6, d7);
                        out.killed.push_back(slot);
                    }
                }
            }
            if (!Dbf(d7))
            {
                break;
            }
        }
        out.d = {0, d1, d2, d3, d4, 0, d6, d7};
        return out;
    }

    namespace
    {
        // SetSacredTreeCutFlag (roomspriteflags.asm:348-387): the trees before the cut one (the
        // slots drawn with the tree's sprite), the room's nth tree flag set; d7 as it leaves it
        void SetSacredTreeCutFlag(const SpriteList& bodies, std::size_t slot, const EnemyDamageRules& rules, const DeathRam& ram,
                                  uint16_t& d7)
        {
            d7 = 0;
            for (std::size_t k = 1; k < slot && k < bodies.size(); ++k)
            {
                if (PastListEnd(bodies, k)) // cmpi.b #$FF,X(a0); beq _tcFindEntry (the end's $FFFF)
                {
                    break;
                }
                if (bodies[k].graphic == rules.tree_graphic)
                {
                    d7 = static_cast<uint16_t>((d7 & 0xFF00) | ((d7 + 1) & 0xFF)); // addq.b
                }
            }
            if (!ram.sacred_trees)
            {
                return;
            }
            for (const uint16_t flag : *ram.sacred_trees)
            {
                if (!Dbf(d7))
                {
                    SetFlag(ram.state ? &ram.state->flags : nullptr, flag);
                    return;
                }
            }
        }

        // _dropCommon (:688-731)
        void DropCommon(SpriteList& bodies, std::size_t slot, EnemySlots& slots, const EnemyDamageRules& rules, const DeathRam& ram)
        {
            SpriteBody& body = bodies[slot];
            slots.SetBehaviourWord(slot, rules.loot_word);
            body.behaviour_param = rules.loot_word;
            if (body.height < rules.tall_height)
            {
                body.box.z_end = static_cast<uint16_t>(body.box.z + rules.drop_z);
            }
            else
            {
                const auto z = static_cast<uint16_t>(body.box.z_end - rules.drop_z);
                if (static_cast<uint8_t>(z) < body.floor_height) // cmp.b FloorHeight(a5),d0; bcs _dropShort
                {
                    body.box.z_end = static_cast<uint16_t>(body.box.z + rules.drop_z);
                }
                else
                {
                    body.box.z = z;
                }
            }
            // move.b #size,RotationAndSize(a5) (then its DIR bits cleared)
            body.size = static_cast<uint8_t>(rules.drop_size & ~SpriteBody::FACING_MASK);
            body.facing = 0;
            body.height = rules.drop_height;
            body.health = 0;
            body.combat_flags = 0;
            body.fall_rate = 0;
            body.jump_rate = 0;
            body.interact = static_cast<uint8_t>((body.interact & ~(SpriteBody::IF_HOSTILE | SpriteBody::IF_NO_DRAW)) |
                                                 SpriteBody::IF_NO_ROTATE);
            body.layout_dirty = true;
            body.keep_attack_actions = false;
            slots.BecameLoot(slot);
            // CalcSpriteHitbox from its X and Y bytes, as they are (a parked one's $7F too)
            if (ram.heightmap && ram.collision)
            {
                CalcSpriteHitbox(body, body.cell_x, body.cell_y, body.centre_x & 0x0F, body.centre_y & 0x0F, *ram.heightmap,
                                 *ram.collision);
            }
        }

        DeathOutcome::Kind HandleEnemyDeath(SpriteList& bodies, std::size_t slot, EnemySlots& slots, const EnemyDamageRules& rules,
                                            const DeathRam& ram, GameRandom& random, uint16_t& d7, std::vector<uint8_t>& sounds)
        {
            using Kind = DeathOutcome::Kind;
            SpriteBody& body = bodies[slot];
            FlagSet* flags = ram.state ? &ram.state->flags : nullptr;
            // tst.b (g_Flags+duel_flag_byte).l; bmi _deathScripted
            if (IsFlagSet(flags, static_cast<uint16_t>(rules.duel_flag_byte * 8 + 7)))
            {
                sounds.push_back(rules.death_sound);
                body.interact = static_cast<uint8_t>(body.interact & ~SpriteBody::IF_HOSTILE);
                SetFlag(flags, rules.scripted_flag);
                return Kind::SCRIPTED;
            }
            const uint16_t d6 = body.drop_chance;
            if (Permanent(body))
            {
                if (IsFlagSet(flags, rules.tree_flag))
                {
                    SetSacredTreeCutFlag(bodies, slot, rules, ram, d7);
                    HideSprite(body);
                    return Kind::TREE_CUT;
                }
                body.interact = static_cast<uint8_t>(body.interact | SpriteBody::IF_HOSTILE);
                body.health = rules.respawn_health;
                return Kind::RESPAWN;
            }
            sounds.push_back(rules.death_sound);
            bool item_box = false;
            if (d6 != 0)
            {
                d7 = static_cast<uint16_t>(random.Next(d6));
                if (d7 == 0)
                {
                    // _boxScanLoop: another item box in the table (any slot but a parked one, to
                    // the table's end) and the money instead
                    item_box = true;
                    d7 = FirstCount(bodies);
                    for (std::size_t k = 1; k < bodies.size(); ++k)
                    {
                        if (PastListEnd(bodies, k)) // move.b (a0),d0; bmi _dropItemBox (combat.asm:665-667)
                        {
                            break;
                        }
                        if (!Parked(bodies[k]) && bodies[k].graphic == rules.item_box_graphic)
                        {
                            item_box = false;
                            break;
                        }
                        if (!Dbf(d7))
                        {
                            break;
                        }
                    }
                }
            }
            if (item_box)
            {
                // GetRemainingItemAllowedCount: none more allowed, the money instead (the inventory's
                // nibble by the item's low 6 bits: GetItemInventoryQty's andi.w #$3F)
                int remaining = 1;
                const uint16_t item = body.item_drop & 0x3F;
                if (ram.state && item < ram.state->inventory.Count())
                {
                    remaining = ram.state->inventory.Remaining(item);
                }
                if (remaining != 0)
                {
                    slots.SetDialogue(slot, rules.item_box_dialogue);
                    body.graphic = rules.item_box_graphic;
                    body.gold = 0;
                    body.permanent = Permanent(body);
                    DropCommon(bodies, slot, slots, rules, ram);
                    return Kind::ITEM_BOX;
                }
            }
            if (body.gold == 0)
            {
                HideSprite(body);
                return Kind::HIDDEN;
            }
            slots.SetDialogue(slot, rules.moneybag_dialogue);
            body.graphic = rules.moneybag_graphic;
            DropCommon(bodies, slot, slots, rules, ram);
            return Kind::MONEYBAG;
        }

        DeathOutcome::Kind MummyRevive(SpriteList& bodies, std::size_t slot, EnemySlots& slots, const EnemyDamageRules& rules)
        {
            static constexpr uint16_t ACTIONS[6] = {ACT_ATTACK3, ACT_ATTACK4, ACT_ATTACK5, ACT_ATTACK4, ACT_ATTACK3, ACT_ATTACK2};
            SpriteBody& body = bodies[slot];
            body.ai_counter = static_cast<uint8_t>(body.ai_counter + 1);
            for (std::size_t stage = 0; stage < rules.revive_stages.size(); ++stage)
            {
                body.action = ACTIONS[stage];
                if (body.ai_counter < rules.revive_stages[stage])
                {
                    body.combat_flags = static_cast<uint8_t>(body.combat_flags | SpriteBody::CF_DIED);
                    return DeathOutcome::Kind::REVIVING;
                }
            }
            body.interact = static_cast<uint8_t>(body.interact | SpriteBody::IF_HOSTILE);
            slots.SetInitHostile(slot, true);
            body.health = body.max_health;
            slots.RunEnemyAiB(slot);
            return DeathOutcome::Kind::REVIVED;
        }
    }

    DeathOutcome ProcessDeadEnemies(SpriteList& bodies, EnemySlots& slots, const EnemyDamageRules& rules, const DeathRam& ram,
                                    GameRandom& random)
    {
        DeathOutcome out;
        uint16_t d7 = FirstCount(bodies);
        for (std::size_t slot = 1; slot < bodies.size(); ++slot)
        {
            if (PastListEnd(bodies, slot)) // tst.w (a5); bmi _deadDone (combat.asm:614-615)
            {
                break;
            }
            SpriteBody& body = bodies[slot];
            if (body.combat_flags & SpriteBody::CF_DIED)
            {
                body.combat_flags = static_cast<uint8_t>(body.combat_flags & ~SpriteBody::CF_DIED);
                const DeathOutcome::Kind kind = body.ai_counter != 0 ? MummyRevive(bodies, slot, slots, rules)
                                                                     : HandleEnemyDeath(bodies, slot, slots, rules, ram, random, d7, out.sounds);
                out.deaths.push_back({slot, kind});
            }
            if (!Dbf(d7))
            {
                break;
            }
        }
        out.d7 = d7;
        return out;
    }

    bool ThrownObjectHit(SpriteList& bodies, std::size_t object, std::size_t struck, EnemySlots& slots, const EnemyDamageRules& rules,
                         uint8_t charged_sword, uint16_t player_max_health, GameRandom& random, std::vector<uint8_t>& sounds)
    {
        if (struck == 0 || struck >= bodies.size() || object >= bodies.size())
        {
            return false;
        }
        SpriteBody& body = bodies[struck];
        if ((body.interact & (SpriteBody::IF_HOSTILE | SpriteBody::IF_HURT)) != SpriteBody::IF_HOSTILE ||
            (body.combat_flags & SpriteBody::CF_INVINCIBLE) || Permanent(body))
        {
            return false;
        }
        // andi.w #DIR_MASK,d0; rol.b #2,d0; addi.b #knockback,d0
        const auto index = static_cast<uint16_t>(static_cast<uint8_t>((bodies[object].facing >> 6) + rules.thrown_knockback));
        // cmpa.l a0,a5; bcs: the object before the struck one leaves its IF_NO_DRAW
        if (!(object < struck))
        {
            body.interact = static_cast<uint8_t>(body.interact ^ SpriteBody::IF_NO_DRAW);
        }
        slots.LoadBehaviour(struck, index);
        const uint16_t damage = PlayerDamageOutput(body.defence, player_max_health, charged_sword, rules, random);
        const uint16_t health = body.health;
        body.health = static_cast<uint16_t>(health - damage);
        if (health > damage)
        {
            StartEnemyHitstun(body, charged_sword, rules);
            sounds.push_back(rules.thrown_sound);
        }
        else
        {
            uint16_t d6 = 0, d7 = 0; // (EB_ThrownObject reads neither after)
            MarkEnemyDead(bodies, struck, slots, rules, random, d6, d7);
        }
        return true;
    }

    bool ProjectileHit(SpriteList& bodies, std::size_t struck, EnemySlots& slots, const EnemyDamageRules& rules, uint8_t charged_sword,
                       uint16_t player_max_health, GameRandom& random, std::vector<uint8_t>& sounds)
    {
        if (struck >= bodies.size())
        {
            return false;
        }
        SpriteBody& body = bodies[struck];
        if ((body.combat_flags & SpriteBody::CF_INVINCIBLE) ||
            (body.interact & (SpriteBody::IF_HOSTILE | SpriteBody::IF_HURT)) != SpriteBody::IF_HOSTILE)
        {
            return false;
        }
        const uint16_t damage = PlayerDamageOutput(body.defence, player_max_health, charged_sword, rules, random);
        const uint16_t health = body.health;
        body.health = static_cast<uint16_t>(health - damage);
        if (health > damage)
        {
            StartEnemyHitstun(body, charged_sword, rules);
            slots.LoadBehaviour(struck, rules.projectile_hitstun);
            sounds.push_back(rules.projectile_hit_sound);
        }
        else
        {
            uint16_t d6 = 0, d7 = 0; // (the command reads neither after)
            MarkEnemyDead(bodies, struck, slots, rules, random, d6, d7);
        }
        return true;
    }

    LootOutcome EbLoot(SpriteList& bodies, std::size_t self, bool frame_dirty, const EnemyDamageRules& rules)
    {
        LootOutcome out;
        if (frame_dirty) // tst.b AnimCtrl(a5); bmi _lootRts
        {
            out.kind = LootOutcome::Kind::WAIT;
            return out;
        }
        SpriteBody& loot = bodies[self];
        const auto sub = [](uint16_t a, uint16_t b) { return static_cast<uint16_t>(a - b); };
        const auto add = [](uint16_t a, uint16_t b) { return static_cast<uint16_t>(a + b); };
        const uint16_t d0 = sub(loot.centre_x, rules.reach), d2 = add(loot.centre_x, rules.reach);
        const uint16_t d1 = sub(loot.centre_y, rules.reach), d3 = add(loot.centre_y, rules.reach);
        const uint16_t d4 = add(loot.box.z_end, 1), d5 = loot.box.z;
        // From the player (lea (Player_X).l,a0; moveq #15,d7; ... dbmi): to the table's end
        const std::size_t last = std::max<std::size_t>(15, bodies.size() - 1);
        for (std::size_t k = 0; k < bodies.size() && k <= last; ++k)
        {
            if (PastListEnd(bodies, k)) // tst.b (a0); dbmi d7,_lootLoop (spritebehaviours.asm:1412-1414)
            {
                break;
            }
            const SpriteBody& other = bodies[k];
            if (d0 > other.centre_x || d2 < other.centre_x || d1 > other.centre_y || d3 < other.centre_y || d4 < other.box.z ||
                d5 > other.box.z_end || k == self)
            {
                continue;
            }
            if (!(other.interact & SpriteBody::IF_HOSTILE) && k != 0)
            {
                continue;
            }
            // _lootGive
            out.picker = k;
            if (loot.gold != 0)
            {
                out.sounds.push_back(rules.gold_sound);
                out.gold = loot.gold;
                if (k == 0)
                {
                    out.kind = LootOutcome::Kind::GOLD_PLAYER;
                }
                else
                {
                    out.kind = LootOutcome::Kind::GOLD_ENEMY;
                    SpriteBody& enemy = bodies[k];
                    const unsigned sum = enemy.gold + loot.gold;
                    enemy.gold = static_cast<uint8_t>(sum > 0xFF ? rules.gold_cap : sum);
                    enemy.permanent = Permanent(enemy);
                }
                MoveSpriteOffscreen(loot);
                return out;
            }
            out.sounds.push_back(rules.item_sound);
            out.item = loot.item_drop;
            if (k != 0)
            {
                out.kind = LootOutcome::Kind::ITEM_ENEMY;
                MoveSpriteOffscreen(loot);
                return out;
            }
            out.kind = LootOutcome::Kind::ITEM_PLAYER;
            return out;
        }
        // The timer (CurrentHealth), the blink, the expiry
        loot.health = add(loot.health, 1);
        const uint16_t t = loot.health;
        out.kind = LootOutcome::Kind::TICK;
        if (t < rules.blink)
        {
            return out;
        }
        loot.interact = static_cast<uint8_t>(loot.interact & ~SpriteBody::IF_NO_DRAW);
        if ((t & rules.blink_mask) == 0)
        {
            loot.interact = static_cast<uint8_t>(loot.interact | SpriteBody::IF_NO_DRAW);
        }
        if (t >= rules.fast_blink)
        {
            // andi.b #$01,d1; ror.b #2,d1: bit 0 to IF_NO_DRAW's bit 6
            loot.interact = static_cast<uint8_t>((loot.interact & ~SpriteBody::IF_NO_DRAW) | ((t & 1) << 6));
        }
        if (t >= rules.expire)
        {
            MoveSpriteOffscreen(loot);
            out.kind = LootOutcome::Kind::EXPIRED;
        }
        return out;
    }
}
