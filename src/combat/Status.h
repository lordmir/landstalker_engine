#ifndef _COMBAT_STATUS_H_
#define _COMBAT_STATUS_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

struct CombatRules;

// The player's status effects (design CB5): AddStatusEffect and ClearPlayerStatus
// (playerstats.asm:9-50), GameLoop's :48 UpdatePlayerStatusEffects (combat.asm:953-1016: the
// poison's hits and its flash, the paralysis' timer, the Healing Boots), the status icon over the
// player's head (BuildVdpSpriteEntry's _chkStatusIcon, spriterender.asm:409-429, and
// LoadStatusGfx, statusanim.asm), the confusion's swap of the pad's directions
// (HandleDirectionalInput's confused half of HandleDirectionalControl) and the paralysis' mask of
// the pad (ProcessControlScript's _liveInput), on the RAM they read and write, by the archive's
// values (entities/combat.yaml's status). Free of the session: RoomSession runs them on the game
// state and the player, tests on their own RAM.
namespace combat
{
    struct StatusRules
    {
        uint8_t skip_anim_ctrl = 0;             // UpdatePlayerStatusEffects does nothing while Player_AnimCtrl is this
        uint8_t sound = 0;                      // AddStatusEffect's trap #0 (SND_Poison)
        uint8_t poison_hits = 0;                // g_PoisonHitsLeft as poison starts
        uint16_t paralysis_time = 0;            // g_ParalysisTimer as paralysis starts
        uint8_t poison_paralysis_ward_item = 0; // the ring that wards off poison and paralysis (the Mars Stone)
        uint8_t ailment_ward_item = 0;          // and the one for the others (the Moon Stone)
        uint8_t poison_step_mask = 0;           // a poison hit when the walking step count & this is 0
        uint16_t poison_damage = 0;             // RemoveHealth's
        uint16_t poison_flash_colour = 0;       // the room's line (g_Pal0Active) as a poison hit lands
        uint8_t healing_boots_item = 0;         // g_EquippedBoots that heal
        uint16_t healing_boots_health = 0;      // AddHealth's, each 256 walking steps
        // The icon's piece: its top left from the player's ScreenX / ScreenY (subi.w), LoadStatusGfx's
        // period (a frame loaded when the count before & this is 0) and the frame masks (the count
        // after & mask, >> 3, picks the frame: four for the others, two for the curse)
        uint16_t icon_left = 0;
        uint16_t icon_up = 0;
        uint8_t icon_period_mask = 0;
        uint8_t icon_frame_mask = 0;
        uint8_t curse_icon_frame_mask = 0;
        // HandleDirectionalControl's confused half: by the pad's direction bits (UP 1, DOWN 2, LEFT 4,
        // RIGHT 8), those whose handler the confused entry branches to (0 none: _noMove)
        std::array<uint8_t, 16> confusion{};
    };
    // The rules from the archive's values. Throws std::runtime_error, saying why, for what the
    // engine can't run: a sound past a byte (the engine's sound queue holds bytes), an icon frame
    // mask with bits below 3 (LoadStatusGfx's lsr.b #1 of it indexes longword pointers: such a
    // mask reads between them).
    StatusRules MakeStatusRules(const CombatRules& combat);

    // g_PlayerStatus' bits (status.inc): STATUS_PARALYSIS is PlayerDamage.h's
    constexpr int STATUS_POISON = 0;
    constexpr int STATUS_CONFUSION = 1;
    constexpr int STATUS_CURSE = 3;
    constexpr int STATUS_NOHEAL = 4;
    // _chkStatusIcon's andi.b #$0F: the ailments the icon shows (poison, confusion, paralysis, curse)
    constexpr uint8_t STATUS_ICON_AILMENTS = 0x0F;

    // The status icon's frames, as graphics/effects/status holds them: the lists LoadStatusGfx
    // picks from (PoisonAnim, ConfusionAnim, ParalysisAnim, CurseAnim), in that order
    enum class StatusIcon : uint8_t
    {
        POISON,
        CONFUSION,
        PARALYSIS,
        CURSE,
    };
    constexpr std::size_t STATUS_ICONS = 4;
    // The frames each list needs by the rules (its mask's >> 3, + 1)
    std::size_t StatusIconFrames(StatusIcon icon, const StatusRules& rules);

    // What the status code reads and writes
    struct StatusRam
    {
        uint8_t status = 0;            // g_PlayerStatus
        uint8_t poison_steps = 0;      // g_PoisonStepCounter
        uint8_t poison_hits_left = 0;  // g_PoisonHitsLeft
        uint16_t paralysis_timer = 0;  // g_ParalysisTimer
        uint8_t paralysis_checks = 0;  // g_ParalysisCheckCount
        uint8_t boots_steps = 0;       // g_StepCounter
        uint16_t health = 0;           // Player_CurrentHealth
        uint16_t max_health = 0;       // Player_MaxHealth
        uint16_t action = 0;           // Player_Action (its low byte's low nibble: a walking step)
        uint16_t speed = 0;            // g_PlayerSpeed (its low byte 1: no step)
        uint8_t ring = 0;              // g_EquippedRing
        uint8_t boots = 0;             // g_EquippedBoots
        bool transformed = false;      // Player_AnimCtrl is skip_anim_ctrl (1): the status code skipped
    };

    // AddStatusEffect (playerstats.asm:9-44) of bit (d0): refused, silently, while the ring that
    // wards it off is worn (poison and paralysis: poison_paralysis_ward_item; any other bit:
    // ailment_ward_item); else the sound (into sounds), the bit set, and poison's or paralysis'
    // counters started. Whether it was applied.
    bool AddStatusEffect(uint8_t bit, StatusRam& ram, const StatusRules& rules, std::vector<uint8_t>& sounds);
    // ClearPlayerStatus (playerstats.asm:47-50): bclr d0
    void ClearPlayerStatus(uint8_t bit, StatusRam& ram);

    // What a frame's UpdatePlayerStatusEffects did
    struct StatusOutcome
    {
        bool ran = false;               // Not transformed
        bool poison_hit = false;        // A walking step whose count & poison_step_mask was 0: RemoveHealth
        bool died = false;              // That left no health: beq.w PlayerDeath (the caller's to run; nothing after it)
        bool flash = false;             // g_Pal0Active filled with poison_flash_colour (QueueFullPaletteDMA)
        bool poison_worn_off = false;   // g_PoisonHitsLeft reached 0: the poison cleared
        bool paralysis_worn_off = false;// g_ParalysisTimer reached 0: the paralysis cleared
        bool boots_heal = false;        // The Healing Boots' AddHealth
    };
    // UpdatePlayerStatusEffects (combat.asm:953-1016), on ram. remove_health false is the engine's
    // "no player damage" (RoomSession::SetPlayerDamageOff): the poison's hit takes no health, the
    // rest is as the game's (a health of 0 still dies).
    StatusOutcome UpdatePlayerStatusEffects(StatusRam& ram, const StatusRules& rules, bool remove_health = true);

    // LoadStatusGfx's count and choice, as BuildVdpSpriteEntry runs it for the player with an
    // ailment the icon shows: the count stepped; on its period, the frame loaded into $A280 (its
    // list and index in it, by curse, paralysis, confusion, else poison), else none (the tiles
    // there stay as they were)
    struct StatusIconFrame
    {
        StatusIcon icon = StatusIcon::POISON;
        std::size_t index = 0;
    };
    std::optional<StatusIconFrame> StepStatusIcon(uint8_t& counter, uint8_t status, const StatusRules& rules);
    // A frame's index among the status icon's frames: the lists' frames one after another, in
    // StatusIcon's order, each with StatusIconFrames of them
    std::size_t StatusIconSheetIndex(const StatusIconFrame& frame, const StatusRules& rules);

    // HandleDirectionalInput's dispatch: the pad's direction bits as the walk sees them, swapped by
    // the confused half while confused (not while buttons are played: the caller's)
    uint8_t ConfuseDirections(uint8_t directions, uint8_t status, const StatusRules& rules);
    // The same by the table alone (confused: the caller's)
    uint8_t ConfuseDirections(uint8_t directions, const std::array<uint8_t, 16>& confusion);

    // ProcessControlScript's _liveInput (gameloop.asm:69-111): the pad (controls.inc's CTRLBF_* bits)
    // as the frame reads it while nothing is played: none while g_PlayerAnimation isn't 0
    // (_animLock's clr.b), START alone while paralysed (andi.b #CTRLBF_START: structure, the mask
    // the code shape pins)
    uint8_t LiveInput(uint8_t pad, bool animation, bool paralysed);

    // RestorePalette0 (combat.asm:1019-1030), GameLoop's :58 after the frame's Sleep: while
    // g_Pal0Active's colour 0 isn't 0 (the poison's flash) it puts g_Pal0Base's line back
    // (QueueFullPaletteDMA) and waits for a VBlank of its own (FlushDMACopyQueue's WaitUntilVBlank),
    // a frame with no game code. The VBlanks it waits for, by that colour (structure: the code
    // shape status_oracle_test pins).
    int RestorePalette0VBlanks(uint16_t colour0);
}

#endif // _COMBAT_STATUS_H_
