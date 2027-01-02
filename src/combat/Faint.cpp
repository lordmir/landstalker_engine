#include "Faint.h"

#include "CombatRules.h"
#include "../InputPlaybackRules.h"

#include <stdexcept>
#include <string>

namespace combat
{
    namespace
    {
        const char* const SECTION = "faint";

        uint8_t Byte(const CombatRules& rules, const char* key, std::size_t index = 0)
        {
            // (CombatRules' ranges keep each faint byte in a byte)
            return static_cast<uint8_t>(rules.Get(SECTION, key, index));
        }

        uint16_t Word(const CombatRules& rules, const char* section, const char* key)
        {
            return static_cast<uint16_t>(rules.Get(section, key));
        }

        uint16_t Pose(int64_t word, const std::string& what)
        {
            if (word % 4 != 0)
            {
                throw std::runtime_error("combat.yaml's faint." + what + " isn't a multiple of 4 (AnimationIndex and " +
                                         "AnimationFrame: 4 a pose)");
            }
            return static_cast<uint16_t>(word);
        }
    }

    FaintRules MakeFaintRules(const CombatRules& combat, const InputPlaybackRules& playback)
    {
        FaintRules rules;
        rules.animation = Pose(combat.Get(SECTION, "animation"), "animation");
        for (std::size_t i = 0; i < rules.stages.size(); ++i)
        {
            rules.stages[i] = Byte(combat, "stages", i);
            rules.frames[i] = Pose(combat.Get(SECTION, "frames", i), "frames");
        }
        rules.end = Byte(combat, "end");
        rules.duel_flag = Word(combat, SECTION, "duel_flag");
        rules.duel_collapse_action = Byte(combat, "duel_collapse_action");
        rules.duel_resume = Byte(combat, "duel_resume");
        rules.duel_end_action = Byte(combat, "duel_end_action");
        rules.rescue_test_room = Word(combat, SECTION, "rescue_test_room");
        rules.rescue_done_flag = Word(combat, SECTION, "rescue_done_flag");
        rules.stall_flag = Word(combat, SECTION, "stall_flag");
        rules.revive_item = Byte(combat, "revive_item");
        rules.revive_wait = Word(combat, SECTION, "revive_wait");
        rules.revive_hurt_timer = Byte(combat, "revive_hurt_timer");
        rules.friday_start = Byte(combat, "revive_friday", 0);
        rules.friday_then = Byte(combat, "revive_friday", 1);
        rules.friday_spell = Byte(combat, "revive_friday", 2);
        rules.friday_wait_for = Byte(combat, "revive_friday", 3);
        rules.friday_after = Byte(combat, "revive_friday", 4);
        rules.rescue_room = Word(combat, SECTION, "rescue_room");
        rules.rescue_x = Byte(combat, "rescue_x");
        rules.rescue_y = Byte(combat, "rescue_y");
        const uint8_t facing = Byte(combat, "rescue_facing");
        if ((facing & 0x3F) != 0)
        {
            // (andi.b #$3F then ori.b: a bit below the DIR bits would set the sprite's size)
            throw std::runtime_error("combat.yaml's faint.rescue_facing has bits past the facing's (RotationAndSize's top two)");
        }
        rules.rescue_facing = static_cast<uint8_t>(facing >> 6);
        rules.rescue_friday_current = Byte(combat, "rescue_friday", 0);
        rules.rescue_friday_next = Byte(combat, "rescue_friday", 1);
        if (playback.rescue_lock >= playback.sequences.size())
        {
            throw std::runtime_error("input_playback.yaml's uses.rescue_lock isn't one of its sequences");
        }
        rules.rescue_lock = playback.rescue_lock;
        const uint16_t sound = Word(combat, "game_over", "sound");
        if ((sound >> 8) != 0 && (sound >> 8) != 0xFF)
        {
            // (trap #0 queues the word's low byte: a high byte of anything else would be lost)
            throw std::runtime_error("combat.yaml's game_over.sound has a high byte the sound queue doesn't keep");
        }
        rules.game_over_sound = static_cast<uint8_t>(sound);
        rules.game_over_wait = Word(combat, "game_over", "wait");
        return rules;
    }

    CollapseOutcome LoadPlayerSpecialAnimation(CollapseRam& ram, const FaintRules& rules)
    {
        using Kind = CollapseOutcome::Kind;
        CollapseOutcome outcome;
        // tst.b (g_PlayerAnimation).l; beq.w _done
        if (ram.special_animation == 0)
        {
            return outcome;
        }
        // bset #IF_NO_ROTATE; andi.b #~AC_FRAME_DIRTY (the pose shown kept unless set below)
        ram.no_rotate = true;
        // move.b RotationAndSize,d0; addi.b #$40,d0; andi.b #$80,d0; lsr.b #5,d0; addi.w #animation,d0:
        // + 4 facing SE or SW (the DIR bits 1 or 2)
        const uint16_t index = static_cast<uint16_t>(rules.animation + ((((ram.facing << 6) + 0x40) & 0x80) >> 5));
        // addq.b #1
        ram.special_animation = static_cast<uint8_t>(ram.special_animation + 1);
        outcome.kind = Kind::COUNT;
        for (std::size_t i = 0; i < rules.stages.size(); ++i)
        {
            if (ram.special_animation != rules.stages[i])
            {
                continue;
            }
            outcome.kind = Kind::POSE;
            outcome.animation = index / 4;
            outcome.frame = rules.frames[i] / 4;
            // The last pose: Fahl's duel (TestFlag FLAG_FAHL_DUEL_ACTIVE; beq.s _stage4Done), its
            // action (bsr.w ProcessDialogueScriptAction), then the count set on
            if (i + 1 == rules.stages.size() && ram.duel)
            {
                outcome.kind = Kind::DUEL_COLLAPSE;
                outcome.action = rules.duel_collapse_action;
                ram.special_animation = rules.duel_resume;
            }
            return outcome;
        }
        // _chkFaintEnd: cmpi.b #end; bne.w _done
        if (ram.special_animation != rules.end)
        {
            return outcome;
        }
        if (ram.duel)
        {
            // bra.w ProcessDialogueScriptAction (OnFaint isn't reached: IF_NO_ROTATE stays)
            outcome.kind = Kind::DUEL_END;
            outcome.action = rules.duel_end_action;
            return outcome;
        }
        // OnFaint: bclr #IF_NO_ROTATE
        ram.no_rotate = false;
        if (ram.room == rules.rescue_test_room && !ram.rescue_done)
        {
            outcome.kind = Kind::RESCUE;
            return outcome;
        }
        // EkeEkeRecover: TestFlag FLAG_EKEEKE_REVIVE_BLOCKED; bne.w _stall (subq.b #1)
        if (ram.stall)
        {
            ram.special_animation = static_cast<uint8_t>(ram.special_animation - 1);
            outcome.kind = Kind::STALL;
            return outcome;
        }
        // GetItemQtyAndMaxQty; tst.b d1; beq.w _death; bmi.w _death
        const auto count = static_cast<int8_t>(ram.revive_count);
        outcome.kind = count <= 0 ? Kind::GAME_OVER : Kind::REVIVE;
        return outcome;
    }

    bool ReviveWait::Run(friday::State& friday, bool friday_steps)
    {
        if (phase == 0)
        {
            // move.b #FLY_UP,(g_FridayAnimation1); move.b #HOVER,(g_FridayAnimation2); Sleep(wait)
            friday::Start(friday, rules->friday_start, rules->friday_then);
            phase = 1;
        }
        if (phase == 1)
        {
            // Sleep(n): n + 1 VBlanks (its dbf)
            if (slept < rules->revive_wait + 1)
            {
                ++slept;
                ++vblanks;
                return true;
            }
            // move.b #SPELL,(g_FridayAnimation2); _waitFriday: WaitUntilVBlank
            friday.next = rules->friday_spell;
            phase = 2;
            ++vblanks;
            return true;
        }
        if (phase == 2)
        {
            // cmpi.b #PERCH,(g_FridayAnimation1); bne.s _waitFriday
            if (friday_steps && friday.current != rules->friday_wait_for)
            {
                ++vblanks;
                return true;
            }
            // move.b #FLY_DOWN,(g_FridayAnimation2)
            friday.next = rules->friday_after;
            phase = 3;
        }
        return false;
    }

    ReviveEnd EndRevive(const FaintRules& rules)
    {
        // clr.b (g_PlayerAnimation); move.b #$10,(g_PlayerHurtTimer)
        return ReviveEnd{0, rules.revive_hurt_timer};
    }
}
