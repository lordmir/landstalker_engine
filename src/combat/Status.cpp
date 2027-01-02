#include "Status.h"

#include "CombatRules.h"
#include "PlayerDamage.h"

#include <stdexcept>
#include <string>

namespace combat
{
    namespace
    {
        const char* const SECTION = "status";

        uint8_t Byte(const CombatRules& rules, const char* key)
        {
            // (CombatRules' ranges keep the byte operands in a byte)
            return static_cast<uint8_t>(rules.Get(SECTION, key));
        }

        uint16_t Word(const CombatRules& rules, const char* key)
        {
            return static_cast<uint16_t>(rules.Get(SECTION, key));
        }

        // bset / bclr d0 on a memory byte: the bit number modulo 8
        uint8_t Bit(uint8_t bit)
        {
            return static_cast<uint8_t>(1u << (bit & 7));
        }

        // LoadStatusGfx's pointer lists are longwords: (count & mask) >> 1 is the byte offset, >> 3 the frame
        constexpr int FRAME_SHIFT = 3;
    }

    StatusRules MakeStatusRules(const CombatRules& combat)
    {
        StatusRules rules;
        const int64_t sound = combat.Get(SECTION, "sound");
        if (sound > 0xFF)
        {
            throw std::runtime_error("combat.yaml's status.sound is past a byte, which the engine's sound queue holds");
        }
        rules.sound = static_cast<uint8_t>(sound);
        rules.skip_anim_ctrl = Byte(combat, "skip_anim_ctrl");
        rules.poison_hits = Byte(combat, "poison_hits");
        rules.paralysis_time = Word(combat, "paralysis_time");
        rules.poison_paralysis_ward_item = Byte(combat, "poison_paralysis_ward_item");
        rules.ailment_ward_item = Byte(combat, "ailment_ward_item");
        rules.poison_step_mask = Byte(combat, "poison_step_mask");
        rules.poison_damage = Word(combat, "poison_damage");
        rules.poison_flash_colour = Word(combat, "poison_flash_colour");
        rules.healing_boots_item = Byte(combat, "healing_boots_item");
        rules.healing_boots_health = Word(combat, "healing_boots_health");
        rules.icon_left = Word(combat, "icon_left");
        rules.icon_up = Word(combat, "icon_up");
        rules.icon_period_mask = Byte(combat, "icon_period_mask");
        rules.icon_frame_mask = Byte(combat, "icon_frame_mask");
        rules.curse_icon_frame_mask = Byte(combat, "curse_icon_frame_mask");
        for (const char* key : {"icon_frame_mask", "curse_icon_frame_mask"})
        {
            if ((combat.Get(SECTION, key) & ((1 << FRAME_SHIFT) - 1)) != 0)
            {
                throw std::runtime_error(std::string("combat.yaml's status.") + key +
                                         " has bits below 3: LoadStatusGfx would read between its frame pointers");
            }
        }
        for (std::size_t i = 0; i < rules.confusion.size(); ++i)
        {
            rules.confusion[i] = static_cast<uint8_t>(combat.Get(SECTION, "confusion", i));
        }
        return rules;
    }

    std::size_t StatusIconFrames(StatusIcon icon, const StatusRules& rules)
    {
        const uint8_t mask = icon == StatusIcon::CURSE ? rules.curse_icon_frame_mask : rules.icon_frame_mask;
        return static_cast<std::size_t>(mask >> FRAME_SHIFT) + 1;
    }

    bool AddStatusEffect(uint8_t bit, StatusRam& ram, const StatusRules& rules, std::vector<uint8_t>& sounds)
    {
        // tst.b d0; beq _chkMarsStone; cmpi.b #STATUS_PARALYSIS,d0; bne _chkMoonStone
        const bool mars = bit == STATUS_POISON || bit == STATUS_PARALYSIS;
        if (ram.ring == (mars ? rules.poison_paralysis_ward_item : rules.ailment_ward_item))
        {
            return false; // _blocked: rts
        }
        // _applyStatus: trap #0 (SND_Poison); bset d0,(g_PlayerStatus)
        sounds.push_back(rules.sound);
        ram.status |= Bit(bit);
        // cmpi.b #$01,d0; bcs _initPoison
        if (bit < 1)
        {
            ram.poison_steps = 0;
            ram.poison_hits_left = rules.poison_hits;
        }
        else if (bit == STATUS_PARALYSIS)
        {
            ram.paralysis_timer = rules.paralysis_time;
            ram.paralysis_checks = 0;
        }
        return true;
    }

    void ClearPlayerStatus(uint8_t bit, StatusRam& ram)
    {
        ram.status &= static_cast<uint8_t>(~Bit(bit));
    }

    StatusOutcome UpdatePlayerStatusEffects(StatusRam& ram, const StatusRules& rules, bool remove_health)
    {
        StatusOutcome out;
        // cmpi.b #$01,(Player_AnimCtrl); beq.w _statusDone
        if (ram.transformed)
        {
            return out;
        }
        out.ran = true;
        // A walking step: (Player_Action+1) & $0F, and g_PlayerSpeed's low byte not 1
        const bool walking = (ram.action & 0x0F) != 0 && static_cast<uint8_t>(ram.speed) != 1;
        // Poisoned, and not NOHEAL: andi.b #$11; cmpi.b #$01
        if ((ram.status & (Bit(STATUS_POISON) | Bit(STATUS_NOHEAL))) == Bit(STATUS_POISON) && walking)
        {
            const uint8_t steps = ram.poison_steps++;
            if ((steps & rules.poison_step_mask) == 0)
            {
                out.poison_hit = true;
                // RemoveHealth: sub.w; bcc; clr.w
                if (remove_health)
                {
                    ram.health = rules.poison_damage > ram.health ? uint16_t{0} : static_cast<uint16_t>(ram.health - rules.poison_damage);
                }
                // tst.w Player_CurrentHealth; beq.w PlayerDeath: a branch, the routine's end
                if (ram.health == 0)
                {
                    out.died = true;
                    return out;
                }
                // The flash: g_Pal0Active's 16 colours, QueueFullPaletteDMA
                out.flash = true;
                // subq.b #1,g_PoisonHitsLeft; beq _poisonWornOff (ClearPlayerStatus, then _chkParalysis)
                if (--ram.poison_hits_left == 0)
                {
                    ClearPlayerStatus(STATUS_POISON, ram);
                    out.poison_worn_off = true;
                }
            }
        }
        // _chkParalysis: every frame while paralysed
        if ((ram.status & Bit(STATUS_PARALYSIS)) != 0 && --ram.paralysis_timer == 0)
        {
            ClearPlayerStatus(STATUS_PARALYSIS, ram);
            out.paralysis_worn_off = true;
        }
        // _chkHealBoots: worn, not NOHEAL, a walking step; AddHealth as g_StepCounter wraps to 0
        if (ram.boots == rules.healing_boots_item && (ram.status & Bit(STATUS_NOHEAL)) == 0 && walking && ++ram.boots_steps == 0)
        {
            const uint32_t sum = static_cast<uint32_t>(ram.health) + rules.healing_boots_health;
            ram.health = sum > 0xFFFF || sum > ram.max_health ? ram.max_health : static_cast<uint16_t>(sum);
            out.boots_heal = true;
        }
        return out;
    }

    std::optional<StatusIconFrame> StepStatusIcon(uint8_t& counter, uint8_t status, const StatusRules& rules)
    {
        // move.b g_StatusAnimCounter,d0; addq.b #1; andi.b #period,d0; bne _done
        const uint8_t before = counter++;
        if ((before & rules.icon_period_mask) != 0)
        {
            return std::nullopt;
        }
        StatusIconFrame frame;
        uint8_t mask = rules.icon_frame_mask;
        if ((status & Bit(STATUS_CURSE)) != 0)
        {
            frame.icon = StatusIcon::CURSE;
            mask = rules.curse_icon_frame_mask;
        }
        else if ((status & Bit(STATUS_PARALYSIS)) != 0)
        {
            frame.icon = StatusIcon::PARALYSIS;
        }
        else if ((status & Bit(STATUS_CONFUSION)) != 0)
        {
            frame.icon = StatusIcon::CONFUSION;
        }
        // _pickFrame: the count after the addq, & mask, lsr.b #1: a longword pointer's offset
        frame.index = static_cast<std::size_t>((counter & mask) >> FRAME_SHIFT);
        return frame;
    }

    std::size_t StatusIconSheetIndex(const StatusIconFrame& frame, const StatusRules& rules)
    {
        std::size_t index = frame.index;
        for (std::size_t list = 0; list < static_cast<std::size_t>(frame.icon); ++list)
        {
            index += StatusIconFrames(static_cast<StatusIcon>(list), rules);
        }
        return index;
    }

    uint8_t ConfuseDirections(uint8_t directions, uint8_t status, const StatusRules& rules)
    {
        // andi.b #$02,d1; lsl.b #3,d1; or.b d1,d0: the table's confused half
        directions &= 0x0F;
        return (status & Bit(STATUS_CONFUSION)) != 0 ? ConfuseDirections(directions, rules.confusion) : directions;
    }

    uint8_t ConfuseDirections(uint8_t directions, const std::array<uint8_t, 16>& confusion)
    {
        return confusion[directions & 0x0F];
    }

    uint8_t LiveInput(uint8_t pad, bool animation, bool paralysed)
    {
        constexpr uint8_t CTRLBF_START = 0x80;
        if (animation)
        {
            return 0;
        }
        return paralysed ? static_cast<uint8_t>(pad & CTRLBF_START) : pad;
    }

    int RestorePalette0VBlanks(uint16_t colour0)
    {
        // tst.w (g_Pal0Active).l; beq.s _palDone; ...; jsr (j_FlushDMACopyQueue).l
        return colour0 != 0 ? 1 : 0;
    }
}
