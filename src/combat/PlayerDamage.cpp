#include "PlayerDamage.h"

#include "CombatRules.h"
#include "../InputPlaybackRules.h"

#include <stdexcept>
#include <string>

namespace combat
{
    namespace
    {
        uint8_t Byte(const CombatRules& rules, const char* section, const char* key)
        {
            const int64_t value = rules.Get(section, key);
            if (value < 0 || value > 0xFF)
            {
                throw std::runtime_error(std::string("combat.yaml's ") + section + "." + key + " is past a byte, which the engine's " +
                                         "sound queue holds");
            }
            return static_cast<uint8_t>(value);
        }

        std::size_t Pose(const CombatRules& rules, const char* key)
        {
            const int64_t word = rules.Get("player_damage", key);
            if (word % 4 != 0)
            {
                throw std::runtime_error(std::string("combat.yaml's player_damage.") + key +
                                         " isn't a multiple of 4 (AnimationIndex: 4 a pose)");
            }
            return static_cast<std::size_t>(word / 4);
        }

        std::size_t Sequence(const InputPlaybackRules& playback, std::size_t k, const char* use)
        {
            if (k >= playback.sequences.size())
            {
                throw std::runtime_error(std::string("input_playback.yaml's uses.") + use + " isn't one of its sequences");
            }
            return k;
        }
    }

    PlayerDamageRules MakePlayerDamageRules(const CombatRules& combat, const InputPlaybackRules& playback)
    {
        PlayerDamageRules rules;
        rules.spread = static_cast<uint16_t>(combat.Get("player_damage", "spread"));
        for (std::size_t i = 0; i < rules.paralysis_clear_chance.size(); ++i)
        {
            rules.paralysis_clear_chance[i] = static_cast<uint16_t>(combat.Get("player_damage", "paralysis_clear_chance", i));
        }
        rules.hurt_timer_start = static_cast<uint8_t>(combat.Get("player_damage", "hurt_timer_start"));
        rules.hurt_no_rotate = static_cast<uint8_t>(combat.Get("player_damage", "hurt_no_rotate"));
        rules.hurt_recover = static_cast<uint8_t>(combat.Get("player_damage", "hurt_recover"));
        rules.hurt_end = static_cast<uint8_t>(combat.Get("player_damage", "hurt_end"));
        rules.hurt_flicker_mask = static_cast<uint8_t>(combat.Get("player_damage", "hurt_flicker_mask"));
        if (rules.hurt_timer_start == 0)
        {
            // (A hit that leaves the timer at 0 would be taken again at once, every frame: the game
            // would do as much, but nothing the archive means)
            throw std::runtime_error("combat.yaml's player_damage.hurt_timer_start is 0: the hurt timer would never run");
        }
        rules.hit_sound = Byte(combat, "player_damage", "hit_sound");
        rules.death_sound = Byte(combat, "death", "sound");
        rules.pose_away = Pose(combat, "pose_away");
        rules.pose_towards = Pose(combat, "pose_towards");
        rules.recoil = {Sequence(playback, playback.recoil.ne, "recoil.ne"), Sequence(playback, playback.recoil.se, "recoil.se"),
                        Sequence(playback, playback.recoil.sw, "recoil.sw"), Sequence(playback, playback.recoil.nw, "recoil.nw")};
        rules.death = Sequence(playback, playback.death, "death");
        return rules;
    }

    uint16_t CalculateEnemyDamageOutput(uint16_t strength, uint16_t defence, uint16_t spread, GameRandom& random)
    {
        // moveq #0,d0; move.w strength,d0; beq _edmgDone
        if (strength == 0)
        {
            return 0;
        }
        // mulu.w d1,d0; lsr.l #8,d0; move.w d0,d1 (the low word); lsr.w #8,d0; Random(spread);
        // mulu.w d7,d0; add.w d1,d0
        const uint32_t product = static_cast<uint32_t>(strength) * defence >> 8;
        const auto base = static_cast<uint16_t>(product);
        const auto high = static_cast<uint16_t>(base >> 8);
        const auto roll = static_cast<uint16_t>(random.Next(spread));
        return static_cast<uint16_t>(static_cast<uint32_t>(high) * roll + base);
    }

    namespace
    {
        // _UpdateHurtTimer (combat.asm:857-886)
        void UpdateHurtTimer(PlayerDamageRam& ram, const PlayerDamageRules& rules)
        {
            ram.pending_code = 0;
            ++ram.hurt_timer;
            if (ram.hurt_timer == rules.hurt_no_rotate)
            {
                ram.no_rotate = true;
                return;
            }
            if (ram.hurt_timer < rules.hurt_recover) // bcs _hurtDone
            {
                return;
            }
            if (ram.hurt_timer == rules.hurt_recover)
            {
                ram.hit_effect = 0; // andi.b #($FF-RFBF_HIT_EFFECT),(Player_RenderFlags)
                ram.no_rotate = false;
                return;
            }
            if (ram.hurt_timer == rules.hurt_end)
            {
                ram.hurt_timer = 0;
                ram.hurt = false;
            }
            // _hurtFlicker
            if ((ram.hit_effect & rules.hurt_flicker_mask) == 0)
            {
                ram.no_draw = !ram.no_draw;
            }
        }
    }

    // PlayerDeath (combat.asm:846-855): clr.b g_PlayerHurtTimer, clr.b g_PlayerPendingHit,
    // g_PlayerAnimation = 1, PlaybackInput(8), the sound, clr.b g_PlayerStatus
    void PlayerDeath(PlayerDamageRam& ram, const PlayerDamageRules& rules, PlayerDamageOutcome& outcome)
    {
        ram.hurt_timer = 0;
        ram.pending_code = 0;
        ram.special_animation = 1;
        outcome.playback = rules.death;
        outcome.sounds.push_back(rules.death_sound);
        ram.status = 0;
    }

    PlayerDamageOutcome ProcessPlayerDamage(PlayerDamageRam& ram, const PlayerDamageRules& rules, GameRandom& random, bool remove_health)
    {
        PlayerDamageOutcome outcome;
        if (ram.special_animation != 0)
        {
            outcome.kind = PlayerDamageOutcome::Kind::HELD;
            return outcome;
        }
        if (ram.hurt_timer != 0)
        {
            outcome.kind = PlayerDamageOutcome::Kind::TIMER;
            UpdateHurtTimer(ram, rules);
            return outcome;
        }
        const uint8_t code = ram.pending_code;
        if (code == 0)
        {
            return outcome;
        }
        outcome.code = code;
        outcome.strength = ram.strength;
        outcome.damage = CalculateEnemyDamageOutput(ram.strength, ram.defence, rules.spread, random);
        if (remove_health)
        {
            // RemoveHealth: sub.w; bcc; clr.w
            ram.health = outcome.damage > ram.health ? uint16_t{0} : static_cast<uint16_t>(ram.health - outcome.damage);
        }
        if (ram.health == 0)
        {
            outcome.kind = PlayerDamageOutcome::Kind::DEATH;
            PlayerDeath(ram, rules, outcome);
            return outcome;
        }
        outcome.kind = PlayerDamageOutcome::Kind::HIT;
        if ((ram.status >> STATUS_PARALYSIS) & 1)
        {
            // move.b count,d0; addq.b #2,count; ext.w d0; move.w ParalysisClearChance(pc,d0.w),d6
            const int offset = static_cast<int8_t>(ram.paralysis_checks);
            ram.paralysis_checks = static_cast<uint8_t>(ram.paralysis_checks + 2);
            outcome.paralysis_offset = offset;
            const bool in_table = offset >= 0 && offset % 2 == 0 && offset / 2 < static_cast<int>(rules.paralysis_clear_chance.size());
            const uint16_t chance = in_table ? rules.paralysis_clear_chance[static_cast<std::size_t>(offset / 2)] : uint16_t{1};
            const int roll = random.Next(chance);
            if (!in_table)
            {
                outcome.paralysis_past_table = true;
            }
            else if (roll == 0)
            {
                ram.status = static_cast<uint8_t>(ram.status & ~(1u << STATUS_PARALYSIS));
                outcome.paralysis_cleared = true;
            }
        }
        // _dmgKnockback: a directed hit ($40 | dir: tst.b; bmi) turns the player to face where it
        // came from ((code & 3) ^ 2); a contact ($80 and up) keeps the facing
        if ((code & 0x80) == 0)
        {
            ram.facing = static_cast<uint8_t>((code & 3) ^ 2);
        }
        outcome.playback = rules.recoil[ram.facing & 3];
        ram.hurt_timer = rules.hurt_timer_start;
        ram.action = static_cast<uint16_t>(ram.action | ACTION_DAMAGE);
        outcome.sounds.push_back(rules.hit_sound);
        ram.hurt = true;
        ram.pending_code = 0;
        return outcome;
    }
}
