// combat_read_test: liblandstalker's read of the combat values the game keeps in its code
// (SpriteData::GetCombatRules, which the assets archive's entities/combat.yaml is written from), the
// damage floors (PhysicsRules' spikes, swamp and lava damage: physics.yaml's floors.damage) and the
// enemy AI routines (SpriteData::GetEnemyAiRoutines: enemy_ai.yaml's routines), on the user's ROMs
// and disassembly (design.checked.md §3, §7 CB0):
// - each release's ROM gives the values the asm holds, and its disassembly the same YAML;
// - a ROM with an operand patched (the sweep's hit sound) reads the patched value; one whose code
//   the read doesn't know (an opcode changed in the sweep, a damage floor's handler, the AI code)
//   gives no rules, saying why;
// - unchanged sprite data writes back no changed byte; changed values (an immediate, a list, the
//   boost, a floor's damage, a type's routines) are written into a copy of the ROM and read again
//   the same;
// - ApplyCombatRulesYaml refuses what the code can't hold (read-only values changed, values past
//   their operand, lists of the wrong size, keys missing, unknown or given twice), changing nothing;
// - saved to a copy of the disassembly, unchanged sprite data leaves every file as it was (byte
//   for byte) and changed values rewrite only their operands' lines, which read back the same;
// - with an archive, the engine's reader (AssetSource) takes its combat.yaml, decodes the enemy
//   stats by it, and refuses it with a key missing, given twice or past its operand.
//
//   combat_read_test DISASSEMBLY_DIR [ARCHIVE.zip]
//
// DISASSEMBLY_DIR holds landstalker_<release>.bin and landstalker_<release>.asm for us, eur, de, fr,
// jp and beta (the disassembly's own builds); ARCHIVE.zip, an assets archive of any release. Nothing
// is written to either (the disassembly is copied to a temporary directory to be saved to). Exits 1
// if a check fails.

#include "../collision/Check.h"

#include "AssetFiles.h"
#include "AssetSource.h"
#include "../ArchiveOverlay.h"

#include <landstalker/main/Rom.h>
#include <landstalker/main/RomLabels.h>
#include <landstalker/main/SpriteData.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    using Landstalker::Rom;
    using Landstalker::SpriteData;
    using Physics = SpriteData::PhysicsRules;
    namespace C = Landstalker::RomLabels::Combat;

    constexpr std::array<const char*, 6> RELEASES = {"us", "eur", "de", "fr", "jp", "beta"};

    std::string Name(const std::string& release, const std::string& what)
    {
        return release + ": " + what;
    }

    // The values the asm holds, the same in every release
    struct Expected
    {
        const char* section;
        const char* key;
        std::vector<int64_t> values;
    };
    const std::vector<Expected> EXPECTED = {
        {"enemy_stats", "invincible_health", {0xFF}},            // GetEnemyStats: cmpi.b #$FF (CB:...)
        {"enemy_stats", "defence_shift", {7}},                   // lsl.w #7
        {"enemy_stats", "attack_mask", {0x7F}},                  // andi.w #$7F
        {"enemy_stats", "attack_shift", {8}},                    // lsl.w #8
        {"player_damage", "paralysis_clear_chance", {3, 2, 1}},  // ParalysisClearChance
        {"player_damage", "hit_sound", {0x61}},                  // SND_PlayerHit
        {"player_damage", "pose_away", {0x44}},                  // PlayerTakeDamage: move.w #$44,AnimationIndex(a0) (twice)
        {"player_damage", "pose_towards", {0x48}},               // and #$48 (twice)
        {"death", "sound", {0x65}},
        {"player_attack", "max_health_shift", {2}},              // CalculatePlayerDamageOutput: lsr.w #2
        {"player_attack", "minimum", {0x100}},
        {"player_attack", "spread", {0x60}},
        {"sweep", "box_wide", {0x20, 0x10, 0x10, 0xFFF8}},
        {"sweep", "z_reach", {0x1F}},
        {"sweep", "clink_flag", {0x143}},
        {"sweep", "clink_sound", {0x52}},
        {"sweep", "knockback", {0x0D, 0x0A, 0x0C, 0x0B}},
        {"sweep", "hit_sound", {0x67}},
        {"charged", "boost", {0x1C0, 0x180, 0x200, 0x140}},      // Magic, Ice, Thunder, Gaia
        {"enemy_death", "sound", {0x66}},
        {"enemy_death", "tree_graphic", {0x26}},   // SpriteB_SacredTree (SetSacredTreeCutFlag, FindTree)
        {"enemy_death", "revive_stages", {8, 0x10, 0x20, 0x28, 0x30, 0x38}},
        {"faint", "stages", {2, 0x0F, 0x14, 0x19}},
        {"spawn", "slots", {0x0F}},                              // FindFreeSpriteSlot: move.w #14,d7 (a dbf count)
        // (CB10) SpawnSmallProjectile: _projectileGraphics (SPR_SMLFIREBALL, SPR_NOLEAXEPROJECTILE,
        // SPR_ZAKBOOMERANG), addi.w #$10 (Z), TileSource $64C0, BHVS_ENEMY_PROJECTILE, Speed 4
        {"spawn", "projectile_types", {0x87, 0xA6, 0xA8}},
        {"spawn", "projectile_z", {0x10}},
        {"spawn", "projectile_tiles", {0x64C0}},
        {"spawn", "projectile_behaviour", {0x21C}},
        {"spawn", "projectile_speed", {4}},
        // TeleportBesidePlayer: random(7) + 3 cells, random(2) twice, Z $100 / HitBoxZEnd $120 refused
        {"teleport", "spread", {7}},
        {"teleport", "near", {3}},
        {"teleport", "side_odds", {2}},
        {"teleport", "axis_odds", {2}},
        {"teleport", "fail_z", {0x100}},
        {"teleport", "fail_z_end", {0x120}},
        // ApplyContactDamage: SPR_SMLFIREBALL, SPR_IFRITFIREBALL, SPR_GOLAFIREBALL set RF_HIT_MAGIC;
        // SPR_GOLAFIREBALLs pass each other
        {"contact", "burn_types", {0x87, 0xA1, 0xAC}},
        {"contact", "burn_bit", {0}},
        {"contact", "pass_type", {0xAC}},
        // (CB12B) CheckZMoveCollision's _zcFireball: SPR_GOLAFIREBALLs pass each other moving up or down
        {"contact", "z_pass_type", {0xAC}},
        // LoadMagicSwordEffect: cmpi.b #ITM_MAGICSWORD, #ITM_THUNDERSWORD
        {"sword_effect", "magic_item", {1}},
        {"sword_effect", "thunder_item", {3}},
        {"status", "paralysis_time", {0x4B0}},
        {"status", "skip_anim_ctrl", {1}},                       // UpdatePlayerStatusEffects: cmpi.b #$01,(Player_AnimCtrl).l
        {"status", "icon_left", {0x10}},                         // BuildVdpSpriteEntry's _chkStatusIcon: subi.w #$10 (ScreenX)
        {"status", "icon_up", {0x40}},                           // and subi.w #$40 (ScreenY)
        {"status", "icon_period_mask", {7}},                     // LoadStatusGfx: andi.b #$07
        {"status", "icon_frame_mask", {0x18}},                   // move.b #$18 (four frames)
        {"status", "curse_icon_frame_mask", {8}},                // move.b #$08 (the curse's two)
        // HandleDirectionalControl's confused half, by the pad's direction bits: up and down swapped,
        // left and right; two opposite buttons, or none, _noMove
        {"status", "confusion", {0, 2, 1, 0, 8, 10, 9, 0, 4, 6, 5, 0, 0, 0, 0, 0}},
        // ProjectAllSprites: move.w #SPRITE_SIZE,d6; addi.w #SPRITE_SIZE,d6; moveq #14,d7 (a dbf
        // count): the d6 the controller reads add into g_RNG
        {"controller_read", "d6_start", {0x80}},
        {"controller_read", "d6_step", {0x80}},
        {"controller_read", "slots", {0x0F}},
        // (CB12B) ScreenShake: moveq #7,d7 (dbf: eight passes), move.w #9,d0 (the first nudge), move.w #7,d6
        // (eight nudges a pass), subq.w #1,d0 (the nudge's fall each pass)
        {"screen_shake", "passes", {8}},
        {"screen_shake", "amplitude", {9}},
        {"screen_shake", "steps", {8}},
        {"screen_shake", "decay", {1}},
    };
    // HandleFloorSpikes, HandleFloorSwamp, HandleLava (floortypes.asm) and FloorTypeDispatch's ids
    constexpr Physics::FloorDamage SPIKES{0x10, 0x100, 6};
    constexpr Physics::FloorDamage SWAMP{0x19, 0x100, std::nullopt}; // HandleFloorSwamp: no boots compare
    constexpr Physics::FloorDamage LAVA{0x29, 0x500, 5};
    constexpr std::size_t ROUTINE_COUNT = 70; // EnemyAIHandlers' pairs, one per EnemyTable type

    void CheckValues(const SpriteData& data, const std::string& release, const std::string& what)
    {
        const auto& rules = data.GetCombatRules();
        CHECK_MSG(rules.has_value(), Name(release, what + " has combat rules (" + data.GetCombatRulesError() + ")"));
        if (rules)
        {
            for (const auto& expected : EXPECTED)
            {
                const auto* values = rules->Find(expected.section, expected.key);
                CHECK_MSG(values && *values == expected.values,
                          Name(release, what + ": " + expected.section + "." + expected.key));
            }
        }
        const auto& physics = data.GetPhysicsRules();
        CHECK_MSG(physics && physics->spikes_damage == SPIKES && physics->swamp_damage == SWAMP && physics->lava_damage == LAVA,
                  Name(release, what + ": the damage floors"));
        const auto& routines = data.GetEnemyAiRoutines();
        CHECK_MSG(routines && routines->size() == ROUTINE_COUNT && routines->front() == "Orc1" && routines->back() == "StoneWarrior" &&
                      (*routines)[44] == "GhostGen" && (*routines)[62] == "Gola",
                  Name(release, what + ": the AI routines (" + data.GetEnemyAiRoutinesError() + ")"));
    }

    // Where bytes are in a section of rom, every place
    std::vector<uint32_t> FindAll(const Rom& rom, const std::string& section, const std::vector<uint8_t>& bytes)
    {
        const auto range = rom.get_section(section);
        std::vector<uint32_t> found;
        for (uint32_t at = range.begin; at + bytes.size() <= range.end; ++at)
        {
            bool same = true;
            for (std::size_t i = 0; i < bytes.size() && same; ++i)
            {
                same = rom.read<uint8_t>(at + static_cast<uint32_t>(i)) == bytes[i];
            }
            if (same)
            {
                found.push_back(at);
            }
        }
        return found;
    }

    void CheckRomPatches(const Rom& rom, const std::string& release)
    {
        // The sweep's hit sound (trap #0; dc.w $67, once for each facing): another sound in all
        // four is read; in one of them only, the operand doesn't hold one value, and is refused
        const auto hit = FindAll(rom, C::SWEEP_CODE, {0x4E, 0x40, 0x00, 0x67});
        CHECK_MSG(hit.size() == 4, Name(release, "the sweep's hit sound is found for each facing"));
        if (hit.size() == 4)
        {
            Rom patched(rom);
            for (const uint32_t at : hit)
            {
                patched.write<uint8_t>(0x6B, at + 3);
            }
            const SpriteData data(patched);
            const auto* sound = data.GetCombatRules() ? data.GetCombatRules()->Find("sweep", "hit_sound") : nullptr;
            CHECK_MSG(sound && *sound == std::vector<int64_t>{0x6B}, Name(release, "a patched hit sound is read"));
            Rom one(rom);
            one.write<uint8_t>(0x6B, hit[2] + 3);
            const SpriteData mixed(one);
            CHECK_MSG(!mixed.GetCombatRules() && !mixed.GetCombatRulesError().empty(),
                      Name(release, "a hit sound patched for one facing only gives no rules"));
        }
        {
            // The status gate's operand (cmpi.b #$01,(Player_AnimCtrl).l) patched: read as it is
            Rom patched(rom);
            patched.write<uint16_t>(0x0081, rom.get_section(C::STATUS_UPDATE_CODE).begin + 2);
            const SpriteData data(patched);
            const auto* gate = data.GetCombatRules() ? data.GetCombatRules()->Find("status", "skip_anim_ctrl") : nullptr;
            CHECK_MSG(gate && *gate == std::vector<int64_t>{0x81}, Name(release, "a patched status gate is read"));
        }
        {
            // The sacred trees' graphic, which the cut's count and the room load's scan (FindTree) hold
            // each: patched in both it is read, in one alone refused, naming both
            const auto cut = FindAll(rom, C::TREE_CUT_CODE, {0x0C, 0x28, 0x00, 0x26, 0x00, 0x0B});
            const auto find = FindAll(rom, C::FIND_TREE_CODE, {0x0C, 0x2D, 0x00, 0x26, 0x00, 0x0B});
            CHECK_MSG(cut.size() == 1 && find.size() == 1, Name(release, "the trees' graphic is found in both routines"));
            if (cut.size() == 1 && find.size() == 1)
            {
                Rom patched(rom);
                patched.write<uint8_t>(0x30, find[0] + 3);
                const SpriteData mixed(patched);
                CHECK_MSG(!mixed.GetCombatRules() && mixed.GetCombatRulesError().find("FindTree") != std::string::npos &&
                              mixed.GetCombatRulesError().find("tree_graphic") != std::string::npos,
                          Name(release, "the trees' graphic patched in FindTree alone gives no rules (" + mixed.GetCombatRulesError() + ")"));
                patched.write<uint8_t>(0x30, cut[0] + 3);
                const SpriteData data(patched);
                const auto* tree = data.GetCombatRules() ? data.GetCombatRules()->Find("enemy_death", "tree_graphic") : nullptr;
                CHECK_MSG(tree && *tree == std::vector<int64_t>{0x30}, Name(release, "the trees' graphic patched in both is read"));
            }
        }
        const auto refused = [&](const std::string& what, uint32_t address, uint16_t word,
                                 const std::function<bool(const SpriteData&)>& none)
        {
            Rom patched(rom);
            patched.write<uint16_t>(word, address);
            const SpriteData data(patched);
            CHECK_MSG(none(data), Name(release, what + " gives none, saying why"));
        };
        const auto no_combat = [](const SpriteData& d) { return !d.GetCombatRules() && !d.GetCombatRulesError().empty(); };
        const auto no_physics = [](const SpriteData& d) { return !d.GetPhysicsRules() && !d.GetPhysicsRulesError().empty(); };
        const auto no_routines = [](const SpriteData& d)
        {
            return !d.GetEnemyAiRoutines() && !d.GetEnemyAiRoutinesError().empty() && d.GetEnemyAiTypes().has_value();
        };
        // HandleDirectionalControl's confused UP entry (17) branching where the normal UP's (1) does:
        // read as UP (the table is read, not assumed); one branching to no normal entry's target
        // (the displacement off by 2) gives no rules
        {
            const uint32_t table = rom.get_section(C::DIRECTIONAL_CONTROL_CODE).begin;
            const auto target = [&](uint32_t entry) { return table + entry * 4 + 2 + static_cast<int16_t>(rom.read<uint16_t>(table + entry * 4 + 2)); };
            Rom patched(rom);
            patched.write<uint16_t>(static_cast<uint16_t>(target(1) - (table + 17 * 4 + 2)), table + 17 * 4 + 2);
            const SpriteData data(patched);
            const auto* confusion = data.GetCombatRules() ? data.GetCombatRules()->Find("status", "confusion") : nullptr;
            CHECK_MSG(confusion && confusion->size() == 16 && (*confusion)[1] == 1 && (*confusion)[2] == 1,
                      Name(release, "a confused UP patched to the normal UP's handler reads as UP"));
            refused("a confused branch to no direction's handler", table + 17 * 4 + 2,
                    static_cast<uint16_t>(rom.read<uint16_t>(table + 17 * 4 + 2) + 2), no_combat);
            refused("a changed status icon piece", rom.get_section(C::STATUS_ICON_CODE).begin, 0x4E71, no_combat);
            refused("a changed LoadStatusGfx", rom.get_section(C::STATUS_GFX_CODE).begin, 0x4E71, no_combat);
            // The controller reads' code: d6 not saved around them (UpdateControllerInputs' movem.l
            // made a nop), one add into g_RNG fewer (ReadControllerInput's neg.b made a nop),
            // another mask (ReadControllerReg's andi.b #$C0 made #$80); ProjectAllSprites' loop on d5
            refused("UpdateControllerInputs not saving d6", rom.get_section(C::CONTROLLER_UPDATE_CODE).begin, 0x4E71, no_combat);
            refused("a changed ReadControllerInput", rom.get_section(C::CONTROLLER_READ_CODE).begin + 14, 0x4E71, no_combat);
            refused("a changed ReadControllerReg", rom.get_section(C::CONTROLLER_REG_CODE).begin + 14, 0x0080, no_combat);
            refused("a changed ProjectAllSprites", rom.get_section(C::PROJECT_SPRITES_CODE).begin + 0x44, 0x0645, no_combat);
        }
        // The sweep's first lea made a lea to a1; the death's sound trap made a nop; the lava's
        // first instruction; the AI code's first word (EnemyAI_Orc1_B)
        refused("a changed sweep", rom.get_section(C::SWEEP_CODE).begin, 0x43F9, no_combat);
        refused("a changed ProcessDeadEnemies", rom.get_section(C::ENEMY_DEATH_CODE).begin, 0x4E71, no_combat);
        refused("a changed HandleLava", rom.get_section(C::LAVA_DAMAGE_CODE).begin, 0x4E71, no_physics);
        refused("changed AI code", rom.get_section(C::ENEMY_AI_CODE).begin, 0x4E71, no_routines);
        // A handler pair branching to no stock routine (the first bra.w's displacement off by 2)
        const uint32_t handlers = rom.get_section(C::ENEMY_AI_HANDLERS_SECTION).begin;
        refused("a handler pair to no stock routine", handlers + 2, static_cast<uint16_t>(rom.read<uint16_t>(handlers + 2) + 2),
                no_routines);
    }

    // Unchanged sprite data writes back nothing different
    void CheckUnchanged(const Rom& rom, const std::string& release)
    {
        SpriteData data(rom);
        Rom copy(rom);
        data.RefreshPendingWrites(copy);
        CHECK_MSG(data.WillFitInRom(copy), Name(release, "unchanged sprite data fits its ROM"));
        data.InjectIntoRom(copy);
        const auto range = rom.get_section(C::ENEMY_AI_CODE);
        bool same = true;
        // (GetEnemyStats' lea of the table aside: the sprite data's own write of the enemy stats
        // table moves the table, and the lea with it)
        const auto lea = FindAll(rom, C::ENEMY_STATS_CODE, {0x41, 0xFA});
        CHECK_MSG(lea.size() == 1, Name(release, "GetEnemyStats' lea is found"));
        const uint32_t table = lea.empty() ? 0 : lea.front() + 2;
        for (const auto& section : {C::ENEMY_STATS_CODE, C::SWEEP_CODE, C::PLAYER_ATTACK_CODE, C::ENEMY_DEATH_CODE, C::REVIVE_CODE,
                                    C::TREE_CUT_CODE, C::FIND_TREE_CODE,
                                    C::LOOT_TIME_CODE, C::FLOOR_DISPATCH_CODE,
                                    C::STATUS_ICON_CODE, C::STATUS_GFX_CODE, C::DIRECTIONAL_CONTROL_CODE, C::SWAMP_DAMAGE_CODE, C::LAVA_DAMAGE_CODE, C::ENEMY_AI_CODE,
                                    C::CONTROLLER_UPDATE_CODE, C::CONTROLLER_READ_CODE, C::CONTROLLER_REG_CODE, C::PROJECT_SPRITES_CODE})
        {
            const auto r = rom.get_section(section);
            for (uint32_t at = r.begin; at < r.end && same; ++at)
            {
                same = (at >= table && at < table + 2) || copy.read<uint8_t>(at) == rom.read<uint8_t>(at);
            }
        }
        CHECK_MSG(same && range.size() > 0, Name(release, "unchanged rules change no byte of their code"));
    }

    std::string Replace(std::string text, const std::string& from, const std::string& to)
    {
        const auto at = text.find(from);
        CHECK_MSG(at != std::string::npos, "the YAML has " + from);
        if (at != std::string::npos)
        {
            text.replace(at, from.size(), to);
        }
        return text;
    }

    // An enemy stats table edit and a combat enemy_stats change in one inject: the table's writer
    // moves the table, and GetEnemyStats' lea to it; the combat write is only the operands that
    // change (the defence shift's lsl), so the lea stays the table writer's and both read back. The
    // inject differs from the stats edit's alone in the defence shift's opcode word only.
    void CheckStatsWithCombat(const Rom& rom, const std::string& release)
    {
        constexpr uint8_t ORC1 = 4;
        const auto inject = [&](bool combat)
        {
            SpriteData data(rom);
            auto stats = data.GetEnemyStats(ORC1);
            stats.health = static_cast<uint8_t>(stats.health + 7);
            data.SetEnemyStats(ORC1, stats);
            if (combat)
            {
                std::string error;
                CHECK_MSG(data.ApplyCombatRulesYaml(Replace(data.GetCombatRulesYaml(), "defence_shift: 0x7", "defence_shift: 0x6"), &error),
                          Name(release, "a changed defence shift is taken (" + error + ")"));
            }
            Rom copy(rom);
            data.RefreshPendingWrites(copy);
            CHECK_MSG(data.WillFitInRom(copy), Name(release, "the stats and combat edits fit the ROM"));
            data.InjectIntoRom(copy);
            return copy;
        };
        const uint8_t health = static_cast<uint8_t>(SpriteData(rom).GetEnemyStats(ORC1).health + 7);
        const Rom stats_only = inject(false);
        const Rom both = inject(true);
        const SpriteData reread(both);
        CHECK_MSG(SpriteData(stats_only).GetEnemyStats(ORC1).health == health, Name(release, "the stats edit alone reads back"));
        CHECK_MSG(reread.GetEnemyStats(ORC1).health == health, Name(release, "the stats edit with a combat change reads back"));
        const auto* shift = reread.GetCombatRules() ? reread.GetCombatRules()->Find("enemy_stats", "defence_shift") : nullptr;
        CHECK_MSG(shift && *shift == std::vector<int64_t>{6}, Name(release, "the defence shift with a stats edit reads back"));
        const auto r = rom.get_section(C::ENEMY_STATS_CODE);
        std::size_t differ = 0;
        for (uint32_t at = 0; at < both.size(); ++at)
        {
            if (both.read<uint8_t>(at) != stats_only.read<uint8_t>(at) && !(at >= 0x18E && at < 0x190)) // (the checksum)
            {
                differ += at >= r.begin && at < r.end ? 1 : 100;
            }
        }
        CHECK_MSG(differ == 1, Name(release, "the combat change writes the defence shift's opcode word alone (" + std::to_string(differ) + ")"));
    }

    // names: what a refusal's reason must name (the key, or the section)
    void CheckApply(SpriteData& data, const std::string& yaml, bool accept, const std::string& what, const std::string& names = "")
    {
        const auto before = data.GetCombatRules();
        std::string error;
        const bool applied = data.ApplyCombatRulesYaml(yaml, &error);
        CHECK_MSG(applied == accept, what + (accept ? " is accepted" : " is refused") + (error.empty() ? "" : " (" + error + ")"));
        if (!applied)
        {
            CHECK_MSG(!error.empty() && data.GetCombatRules() == before, what + " changes nothing and says why");
            CHECK_MSG(error.find(names) != std::string::npos, what + "'s refusal names " + names + " (" + error + ")");
        }
    }

    // The changed values every release takes: an immediate, a dc.w after a trap, a list, the boost
    // (the damage constants) and a quick count
    std::string Changed(const std::string& base)
    {
        std::string changed = Replace(base, "  hit_sound: 0x67", "  hit_sound: 0x6b");
        changed = Replace(changed, "knockback: [0xd, 0xa, 0xc, 0xb]", "knockback: [0xa, 0xb, 0xc, 0xd]");
        changed = Replace(changed, "boost: [0x1c0, 0x180, 0x200, 0x140]", "boost: [0x1c8, 0x180, 0x200, 0x100]");
        changed = Replace(changed, "defence_shift: 0x7", "defence_shift: 0x6");
        changed = Replace(changed, "  z_reach: 0x1f", "  z_reach: 0x2f");
        changed = Replace(changed, "  slots: 0xf", "  slots: 0xe");
        changed = Replace(changed, "  pose_towards: 0x48", "  pose_towards: 0x4c");
        changed = Replace(changed, "  icon_up: 0x40", "  icon_up: 0x48");
        changed = Replace(changed, "  skip_anim_ctrl: 0x1", "  skip_anim_ctrl: 0x2");
        changed = Replace(changed, "  tree_graphic: 0x26", "  tree_graphic: 0x27");
        return changed;
    }

    void CheckYaml(const Rom& rom, const std::string& release)
    {
        SpriteData data(rom);
        const std::string base = data.GetCombatRulesYaml();
        const std::string who = release + ": ";
        CheckApply(data, base, true, who + "its own YAML");
        if (release == "us")
        {
            CheckApply(data, Replace(base, "attack_mask: 0x7f", "attack_mask: 0x3f"), false, who + "a read-only value changed",
                       "enemy_stats.attack_mask");
            // The masks and bit numbers are structure (the engine's RF_HIT_* are the hit effect bits)
            CheckApply(data, Replace(base, "hurt_flicker_mask: 0x7", "hurt_flicker_mask: 0x3"), false, who + "the flicker mask changed",
                       "player_damage.hurt_flicker_mask");
            CheckApply(data, Replace(base, "hit_effect_bits: [0x0, 0x2, 0x1]", "hit_effect_bits: [0x0, 0x1, 0x2]"), false,
                       who + "the hit effect bits changed", "charged.hit_effect_bits");
            CheckApply(data, Replace(base, "blink_mask: 0x3", "blink_mask: 0x7"), false, who + "the blink mask changed", "loot.blink_mask");
            CheckApply(data, Replace(base, "poison_step_mask: 0x7f", "poison_step_mask: 0x3f"), false, who + "the poison step mask changed",
                       "status.poison_step_mask");
            CheckApply(data, Replace(base, "icon_frame_mask: 0x18", "icon_frame_mask: 0x38"), false, who + "the icon frame mask changed",
                       "status.icon_frame_mask");
            CheckApply(data, Replace(base, "confusion: [0x0, 0x2, 0x1,", "confusion: [0x0, 0x1, 0x2,"), false, who + "the confusion changed",
                       "status.confusion");
            // ProjectAllSprites' d6 and its loop: the sprite struct's size and the sprite table's, structure
            CheckApply(data, Replace(base, "d6_step: 0x80", "d6_step: 0x40"), false, who + "the controller read's d6 step changed",
                       "controller_read.d6_step");
            CheckApply(data, Replace(base, "d6_start: 0x80", "d6_start: 0x0"), false, who + "the controller read's d6 start changed",
                       "controller_read.d6_start");
            CheckApply(data, Replace(base, "  d6_step: 0x80  # read-only\n  slots: 0xf", "  d6_step: 0x80  # read-only\n  slots: 0xe"),
                       false, who + "the projected slots changed", "controller_read.slots");
            CheckApply(data, Replace(base, "confusion: [0x0, 0x2, 0x1,", "confusion: [0x2, 0x1,"), false, who + "15 confused directions",
                       "status.confusion");
            // The spawn slots: the dbf count + 1, 1 to the sprite table's 15
            CheckApply(data, Replace(base, "  slots: 0xf", "  slots: 0x10"), false, who + "16 spawn slots", "spawn.slots");
            CheckApply(data, Replace(base, "  slots: 0xf", "  slots: 0x0"), false, who + "no spawn slots", "spawn.slots");
            CheckApply(data, Replace(base, "  hit_sound: 0x67", "  hit_sound: 0x10000"), false, who + "a sound past its word", "sweep.hit_sound");
            CheckApply(data, Replace(base, "  skip_anim_ctrl: 0x1", "  skip_anim_ctrl: 0x100"), false, who + "a status gate past its byte",
                       "status.skip_anim_ctrl");
            CheckApply(data, Replace(base, "  skip_anim_ctrl: 0x1\n", ""), false, who + "no status gate", "skip_anim_ctrl");
            CheckApply(data, Replace(base, "invincible_health: 0xff", "invincible_health: 0x100"), false, who + "a byte past a byte",
                       "enemy_stats.invincible_health");
            CheckApply(data, Replace(base, "defence_shift: 0x7", "defence_shift: 0x9"), false, who + "a shift of 9", "enemy_stats.defence_shift");
            CheckApply(data, Replace(base, "defence_shift: 0x7", "defence_shift: 0x0"), false, who + "a shift of 0", "enemy_stats.defence_shift");
            CheckApply(data, Replace(base, "knockback: [0xd, 0xa, 0xc, 0xb]", "knockback: [0xd, 0xa, 0xc]"), false,
                       who + "three knockbacks", "sweep.knockback");
            CheckApply(data, Replace(base, "  z_reach: 0x1f\n", ""), false, who + "a missing key", "z_reach");
            CheckApply(data, Replace(base, "  z_reach: 0x1f", "  z_reach: 0x1f\n  z_reach: 0x1e"), false, who + "a key given twice", "z_reach");
            CheckApply(data, Replace(base, "  z_reach: 0x1f", "  z_reach: 0x1f\n  z_range: 0x1e"), false, who + "an unknown key", "z_range");
            CheckApply(data, base + "spawn:\n  slots: 0xf\n", false, who + "a section given twice", "spawn");
            CheckApply(data, base + "parry: {}\n", false, who + "an unknown section", "parry");
            CheckApply(data, Replace(base, "death:\n  sound: 0x65\n", ""), false, who + "a missing section", "death");
            CheckApply(data, Replace(base, "  z_reach: 0x1f", "  z_reach: lots"), false, who + "a value not a number", "sweep.z_reach");
            CheckApply(data, "sweep: [\n", false, who + "malformed YAML");
            CheckApply(data, "", false, who + "no rules");
            CHECK_MSG(!data.SetCombatRules(std::nullopt), who + "nullopt is refused while the code has rules");
        }
        // Changed values: written back into a copy of the ROM, which reads them again the same
        CheckApply(data, Changed(base), true, who + "changed values");
        const auto* hit = data.GetCombatRules()->Find("sweep", "hit_sound");
        CHECK_MSG(hit && *hit == std::vector<int64_t>{0x6B}, who + "the changed hit sound is applied");
        Rom copy(rom);
        data.RefreshPendingWrites(copy);
        CHECK_MSG(data.WillFitInRom(copy), who + "changed rules fit the ROM");
        data.InjectIntoRom(copy);
        const SpriteData reread(copy);
        CHECK_MSG(reread.GetCombatRules() == data.GetCombatRules(), who + "the changed rules read back the same");
        CHECK_MSG(FindAll(copy, C::SWEEP_CODE, {0x4E, 0x40, 0x00, 0x6B}).size() == 4, who + "the hit sound's words are rewritten");
        // The status gate: UpdatePlayerStatusEffects' first cmpi.b #$02,(Player_AnimCtrl).l
        const uint32_t gate = copy.get_section(C::STATUS_UPDATE_CODE).begin;
        CHECK_MSG(copy.read<uint16_t>(gate) == 0x0C39 && copy.read<uint16_t>(gate + 2) == 0x0002 && copy.read<uint32_t>(gate + 4) == 0xFF540A,
                  who + "the status gate is rewritten into cmpi.b #imm,(Player_AnimCtrl).l");
        // 14 slots: FindFreeSpriteSlot's move.w #13,d7
        CHECK_MSG(FindAll(copy, C::FREE_SLOT_CODE, {0x3E, 0x3C, 0x00, 0x0D}).size() == 1, who + "14 slots are a dbf count of 13");
        // The damage pose towards the camera: both of PlayerTakeDamage's move.w #$4C,AnimationIndex(a0)
        CHECK_MSG(FindAll(copy, C::DAMAGE_POSE_CODE, {0x31, 0x7C, 0x00, 0x4C, 0x00, 0x24}).size() == 2 &&
                      FindAll(copy, C::DAMAGE_POSE_CODE, {0x31, 0x7C, 0x00, 0x44, 0x00, 0x24}).size() == 2,
                  who + "the damage pose's two towards sites are rewritten, the away ones kept");
        // The status icon's rise: _chkStatusIcon's subi.w #$48,d1 (ScreenY), its subi.w #$10 kept
        CHECK_MSG(FindAll(copy, C::STATUS_ICON_CODE, {0x04, 0x41, 0x00, 0x48}).size() == 1 &&
                      FindAll(copy, C::STATUS_ICON_CODE, {0x04, 0x41, 0x00, 0x10}).size() == 1,
                  who + "the status icon's rise is rewritten, its left kept");
        // The trees' graphic: the cut's cmpi.b and FindTree's
        CHECK_MSG(FindAll(copy, C::TREE_CUT_CODE, {0x0C, 0x28, 0x00, 0x27, 0x00, 0x0B}).size() == 1 &&
                      FindAll(copy, C::FIND_TREE_CODE, {0x0C, 0x2D, 0x00, 0x27, 0x00, 0x0B}).size() == 1,
                  who + "the trees' graphic is rewritten in both routines");
        CHECK_MSG(reread.GetPhysicsRules() == SpriteData(rom).GetPhysicsRules() &&
                      reread.GetEnemyAiRoutines() == SpriteData(rom).GetEnemyAiRoutines(),
                  who + "the floors and the routines are kept");
    }

    void CheckPhysicsAndRoutines(const Rom& rom, const std::string& release)
    {
        const std::string who = release + ": ";
        SpriteData data(rom);
        // floors.damage: the spikes run on into the swamp's code, so they share its strength; the
        // floor ids are FloorTypeDispatch's (read-only)
        auto physics = *data.GetPhysicsRules();
        auto unequal = physics;
        unequal.spikes_damage.strength = 0x200;
        CHECK_MSG(data.CheckPhysicsRules(unequal).has_value(), who + "spikes stronger than the swamp are refused");
        auto moved = physics;
        moved.lava_damage.floor = 0x2A;
        CHECK_MSG(data.CheckPhysicsRules(moved).has_value(), who + "the lava on another floor is refused");
        auto blocked = physics;
        blocked.swamp_damage.blocked_by = 6;
        CHECK_MSG(data.CheckPhysicsRules(blocked).has_value(), who + "boots that block the swamp are refused");
        physics.spikes_damage.strength = physics.swamp_damage.strength = 0x180;
        physics.lava_damage.strength = 0x300;
        physics.lava_damage.blocked_by = 9;
        physics.spikes_damage.blocked_by = 0x15;
        CHECK_MSG(data.SetPhysicsRules(physics), who + "changed floor damage is taken");
        // The routines: a type given another stock routine; one that isn't stock, or a list of
        // the wrong size, refused
        auto routines = *data.GetEnemyAiRoutines();
        auto wrong = routines;
        wrong[0] = "Dragon";
        CHECK_MSG(data.CheckEnemyAiRoutines(wrong).has_value() && !data.SetEnemyAiRoutines(wrong), who + "a routine not stock is refused");
        wrong = routines;
        wrong.pop_back();
        CHECK_MSG(data.CheckEnemyAiRoutines(wrong).has_value(), who + "a routine short is refused");
        routines[0] = "Gola";
        routines[1] = "Orc1";
        CHECK_MSG(data.SetEnemyAiRoutines(routines), who + "changed routines are taken");
        Rom copy(rom);
        data.RefreshPendingWrites(copy);
        CHECK_MSG(data.WillFitInRom(copy), who + "changed floors and routines fit the ROM");
        data.InjectIntoRom(copy);
        const SpriteData reread(copy);
        CHECK_MSG(reread.GetPhysicsRules() == data.GetPhysicsRules(), who + "the changed floor damage reads back the same");
        CHECK_MSG(reread.GetEnemyAiRoutines() == data.GetEnemyAiRoutines(), who + "the changed routines read back the same");
        CHECK_MSG(reread.GetCombatRules() == SpriteData(rom).GetCombatRules(), who + "the combat rules are kept");
    }

    // The disassembly's sources for one release, in a temporary directory removed when done
    class DisassemblyCopy
    {
    public:
        DisassemblyCopy(const std::filesystem::path& dir, const std::string& stem)
            : root(std::filesystem::temp_directory_path() /
                   ("combat_read_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
        {
            namespace fs = std::filesystem;
            fs::remove_all(root);
            fs::create_directories(root);
            for (const char* folder : {"code", "assets_packed"})
            {
                fs::copy(dir / folder, root / folder, fs::copy_options::recursive);
            }
            for (const auto& file : {stem + ".asm", std::string("build.yaml")})
            {
                if (fs::exists(dir / file))
                {
                    fs::copy_file(dir / file, root / file);
                }
            }
        }
        ~DisassemblyCopy()
        {
            std::error_code ignored;
            std::filesystem::remove_all(root, ignored);
        }
        DisassemblyCopy(const DisassemblyCopy&) = delete;
        DisassemblyCopy& operator=(const DisassemblyCopy&) = delete;

        const std::filesystem::path root;
    };

    std::string ReadText(const std::filesystem::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    }

    // The files the combat values, the damage floors and the routines are in, of the copy, by path:
    // code/gamelogic/ (combat.asm, floortypes.asm, playerstats.asm, the AI's), damage.inc (the
    // boost) and the other routines'. (Not the sprite data's other files: its own writers rewrite
    // the sprite frames, animations and palettes in their own layout.)
    std::map<std::string, std::string> Snapshot(const std::filesystem::path& root)
    {
        std::map<std::string, std::string> files;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(root / "code" / "gamelogic"))
        {
            if (entry.is_regular_file())
            {
                files[std::filesystem::relative(entry.path(), root).generic_string()] = ReadText(entry.path());
            }
        }
        for (const char* file : {"code/include/constants/damage.inc", "code/maps/loadroomsprites.asm", "code/maps/roomspriteflags.asm",
                                 "code/sprites/playerspecialanim.asm",
                                 "code/sprites/spritebehaviours.asm", "code/system/startup.asm"})
        {
            files[file] = ReadText(root / file);
        }
        return files;
    }

    std::vector<std::string> Lines(const std::string& text)
    {
        std::vector<std::string> lines;
        std::istringstream in(text);
        for (std::string line; std::getline(in, line);)
        {
            lines.push_back(line);
        }
        return lines;
    }

    // Saved unchanged, every file is as it was, byte for byte; saved changed (combat values, a
    // floor's damage, a type's routines), only the lines of the operands changed differ, and the
    // values read back the same
    void CheckAsmSave(const std::filesystem::path& dir, const std::string& release, bool changed)
    {
        const std::string stem = "landstalker_" + release;
        const DisassemblyCopy copy(dir, stem);
        const auto asm_file = copy.root / (stem + ".asm");
        const auto before = Snapshot(copy.root);
        {
            SpriteData sprites(asm_file);
            CHECK_MSG(sprites.Save(copy.root), Name(release, "asm: unchanged sprite data is saved"));
            CHECK_MSG(Snapshot(copy.root) == before, Name(release, "asm: unchanged, every file is as it was"));
        }
        if (!changed)
        {
            return;
        }
        SpriteData sprites(asm_file);
        std::string error;
        CHECK_MSG(sprites.ApplyCombatRulesYaml(Changed(sprites.GetCombatRulesYaml()), &error),
                  Name(release, "asm: changed values are accepted (" + error + ")"));
        auto physics = *sprites.GetPhysicsRules();
        physics.lava_damage.strength = 0x300;
        CHECK_MSG(sprites.SetPhysicsRules(physics), Name(release, "asm: changed lava damage is taken"));
        auto routines = *sprites.GetEnemyAiRoutines();
        routines[0] = "Gola";
        CHECK_MSG(sprites.SetEnemyAiRoutines(routines), Name(release, "asm: a changed routine is taken"));
        CHECK_MSG(sprites.Save(copy.root), Name(release, "asm: the sprite data is saved"));
        const SpriteData again(asm_file);
        CHECK_MSG(again.GetCombatRules() == sprites.GetCombatRules(), Name(release, "asm: the changed values read back the same"));
        CHECK_MSG(again.GetPhysicsRules() == sprites.GetPhysicsRules(), Name(release, "asm: the changed lava reads back the same"));
        CHECK_MSG(again.GetEnemyAiRoutines() == sprites.GetEnemyAiRoutines(), Name(release, "asm: the changed routine reads back the same"));
        // Which lines changed: the hit sound's four dc.w (one a facing), three of the four knockbacks
        // (the third is the same), the z reach's addi and subi for each facing (8), GetEnemyStats'
        // defence shift, FindFreeSpriteSlot's count, two of the boost's four constants, the lava's
        // strength, the routine's two bra.w and the damage pose's two towards lines (PlayerTakeDamage,
        // playeranim.asm), the status icon's rise (spriterender.asm) and the status gate
        // (UpdatePlayerStatusEffects' cmpi.b, combat.asm), the trees' graphic in both its routines
        // (roomspriteflags.asm): 28, and nothing else
        const auto after = Snapshot(copy.root);
        std::size_t lines_changed = 0;
        std::string where;
        for (const auto& [path, text] : after)
        {
            const auto old = before.find(path);
            if (old == before.end() || old->second == text)
            {
                continue;
            }
            const auto a = Lines(old->second), b = Lines(text);
            CHECK_MSG(a.size() == b.size(), Name(release, "asm: " + path + " keeps its lines"));
            for (std::size_t i = 0; i < a.size() && i < b.size(); ++i)
            {
                if (a[i] != b[i])
                {
                    ++lines_changed;
                    where += "\n    " + path + ": " + b[i];
                }
            }
        }
        CHECK_MSG(before.size() == after.size(), Name(release, "asm: no file is added"));
        CHECK_MSG(lines_changed == 28, Name(release, "asm: only the changed operands' lines differ (" + std::to_string(lines_changed) +
                                                         ")" + where));
    }

    // A disassembly whose EnemyAIHandlers pair two routines' halves (Orc1's A with Orc2's B) has no
    // routines, saying why
    void CheckAsmAiPair(const std::filesystem::path& dir, const std::string& release)
    {
        const std::string stem = "landstalker_" + release;
        const DisassemblyCopy copy(dir, stem);
        const auto file = copy.root / "code" / "gamelogic" / "ai" / "enemyaidispatch.asm";
        const std::string text = ReadText(file);
        const std::string mixed = Replace(text, "bra.w\tEnemyAI_Orc1_B", "bra.w\tEnemyAI_Orc2_B");
        CHECK_MSG(mixed != text, Name(release, "asm: Orc1's handler pair is found"));
        std::ofstream(file, std::ios::binary) << mixed;
        const SpriteData data(copy.root / (stem + ".asm"));
        CHECK_MSG(!data.GetEnemyAiRoutines() && data.GetEnemyAiRoutinesError().find("Orc1, Orc2") != std::string::npos,
                  Name(release, "asm: a pair of two routines' halves gives no routines, naming them (" + data.GetEnemyAiRoutinesError() + ")"));
    }

    // The controller reads' code checked in the disassembly too (ControllerCheckShapes): a changed
    // ReadControllerInput, or UpdateControllerInputs not saving d6, gives no rules, naming the routine
    void CheckAsmControllerRead(const std::filesystem::path& dir, const std::string& release)
    {
        const std::string stem = "landstalker_" + release;
        const auto changed = [&](const std::string& from, const std::string& to, const std::string& what, const std::string& names)
        {
            const DisassemblyCopy copy(dir, stem);
            const auto file = copy.root / "code" / "system" / "systemutil.asm";
            const std::string text = ReadText(file);
            const std::string patched = Replace(text, from, to);
            CHECK_MSG(patched != text, Name(release, "asm: " + what + ": the lines are found"));
            std::ofstream(file, std::ios::binary) << patched;
            const SpriteData data(copy.root / (stem + ".asm"));
            CHECK_MSG(!data.GetCombatRules() && data.GetCombatRulesError().find(names) != std::string::npos,
                      Name(release, "asm: " + what + " gives no rules, naming it (" + data.GetCombatRulesError() + ")"));
        };
        changed("\t\tbsr.s\tReadControllerReg\n\t\tneg.b\td6\n", "\t\tbsr.s\tReadControllerReg\n\t\tnot.b\td6\n",
                "ReadControllerInput's neg.b made not.b", "ReadControllerInput");
        changed("UpdateControllerInputs:\n\t\tmovem.l\td5-d7/a5-a6,-(sp)\n", "UpdateControllerInputs:\n\t\tmovem.l\td5/d7/a5-a6,-(sp)\n",
                "UpdateControllerInputs not saving d6", "UpdateControllerInputs");
    }

    void CheckArchive(const std::filesystem::path& zip)
    {
        const ZipFiles files(zip);
        const std::string yaml = files.ReadText("entities/combat.yaml");
        const auto open = [&](const std::string& combat)
        {
            return ArchiveOverlay::Open(zip, {{"entities/combat.yaml", combat}});
        };
        const auto source = open(yaml);
        CHECK_MSG(source->GetEntitiesError().empty(), "the archive's combat.yaml is read (" + source->GetEntitiesError() + ")");
        if (source->GetEntitiesError().empty())
        {
            CHECK_MSG(source->GetCombatRules().Get("sweep", "hit_sound") == 0x67 &&
                          source->GetCombatRules().GetList("charged", "boost") == std::vector<int64_t>({0x1C0, 0x180, 0x200, 0x140}) &&
                          source->GetCombatRules().GetList("status", "confusion") ==
                              std::vector<int64_t>({0, 2, 1, 0, 8, 10, 9, 0, 4, 6, 5, 0, 0, 0, 0, 0}) &&
                          source->GetCombatRules().Get("status", "skip_anim_ctrl") == 1,
                      "the archive's combat values");
            const auto& stats = source->GetEntitySpawnRules().enemy_stats;
            CHECK_MSG(source->GetEntitySpawnRules().tree_graphic == 0x26 && source->GetCombatRules().Get("enemy_death", "tree_graphic") == 0x26,
                      "the room load counts the sacred trees by combat.yaml's graphic");
            CHECK_MSG(stats.invincible_health == 0xFF && stats.defence_shift == 7 && stats.attack_mask == 0x7F && stats.attack_shift == 8,
                      "the enemy stats decode by combat.yaml");
            const auto& physics = source->GetPhysicsRules();
            CHECK_MSG(physics.spikes_damage.floor == 0x10 && physics.spikes_damage.strength == 0x100 && physics.spikes_damage.blocked_by == 6 &&
                          physics.swamp_damage.floor == 0x19 && physics.lava_damage.strength == 0x500 && physics.lava_damage.blocked_by == 5,
                      "the archive's damage floors");
        }
        const auto changed = open(Replace(yaml, "defence_shift: 0x7", "defence_shift: 0x6"));
        CHECK_MSG(changed->GetEntitiesError().empty() && changed->GetEntitySpawnRules().enemy_stats.defence_shift == 6,
                  "a changed defence shift decodes the stats");
        CHECK_MSG(open(Replace(yaml, "tree_graphic: 0x26", "tree_graphic: 0x27"))->GetEntitySpawnRules().tree_graphic == 0x27,
                  "a changed tree graphic is what the room load counts by");
        // names: what the refusal names (the file, and the key or section)
        const auto refused = [&](const std::string& combat, const std::string& what, const std::string& names)
        {
            const auto broken = open(combat);
            const std::string error = broken->GetEntitiesError();
            CHECK_MSG(!error.empty() && Thrown([&] { broken->GetCombatRules(); }).size() > 0,
                      "the archive with " + what + " is refused (" + error + ")");
            CHECK_MSG(error.find("combat.yaml") != std::string::npos && error.find(names) != std::string::npos,
                      "the archive with " + what + " is refused naming the file and " + names + " (" + error + ")");
        };
        refused(Replace(yaml, "  z_reach: 0x1f\n", ""), "a missing key", "z_reach");
        refused(Replace(yaml, "  z_reach: 0x1f", "  z_reach: 0x1f\n  z_reach: 0x1e"), "a key twice", "z_reach");
        refused(yaml + "sweep:\n  z_reach: 0x1f\n", "a section twice", "sweep");
        refused(Replace(yaml, "  z_reach: 0x1f", "  z_reach: 0x1f\n  parry: 1"), "an unknown key", "parry");
        refused(yaml + "parry: {}\n", "an unknown section", "parry");
        refused(Replace(yaml, "  hit_sound: 0x67", "  hit_sound: 0x10000"), "a sound past its word", "hit_sound");
        refused(Replace(yaml, "  skip_anim_ctrl: 0x1", "  skip_anim_ctrl: 0x100"), "a status gate past its byte", "skip_anim_ctrl");
        refused(Replace(yaml, "  skip_anim_ctrl: 0x1\n", ""), "no status gate", "skip_anim_ctrl");
        refused(Replace(yaml, "defence_shift: 0x7", "defence_shift: 0x9"), "a shift of 9", "defence_shift");
        refused(Replace(yaml, "knockback: [0xd, 0xa, 0xc, 0xb]", "knockback: [0xd]"), "one knockback", "knockback");
        refused(Replace(yaml, "  slots: 0xf", "  slots: 0x10"), "16 spawn slots", "slots");
        refused(Replace(yaml, "  slots: 0xf", "  slots: 0x0"), "no spawn slots", "slots");
        refused(Replace(yaml, "confusion: [0x0, 0x2, 0x1,", "confusion: [0x10, 0x2, 0x1,"), "a confused direction past 15", "confusion");
        refused(Replace(yaml, "confusion: [0x0, 0x2, 0x1,", "confusion: [0x2, 0x1,"), "15 confused directions", "confusion");
        refused(Replace(yaml, "d6_step: 0x80", "d6_step: 0x10000"), "a d6 step past a word", "d6_step");
        refused(Replace(yaml, "  d6_step: 0x80  # read-only\n  slots: 0xf", "  d6_step: 0x80  # read-only\n  slots: 0x0"),
                "no projected slots", "slots");
        // enemy_ai.yaml's routines: names (a label's <Name>), one for each type
        const auto ai_yaml = files.ReadText("entities/enemy_ai.yaml");
        const auto routines = [&](const std::string& from, const std::string& to, const std::string& what)
        {
            const auto broken = ArchiveOverlay::Open(zip, {{"entities/enemy_ai.yaml", Replace(ai_yaml, from, to)}});
            const std::string error = broken->GetBehavioursError();
            CHECK_MSG(error.find("enemy_ai.yaml") != std::string::npos && error.find("routines") != std::string::npos,
                      "the archive with " + what + " is refused naming routines (" + error + ")");
        };
        routines("routines: [Orc1,", "routines: [Orc 1,", "a routine name with a space");
        routines("routines: [Orc1,", "routines: [../Orc1,", "a routine name with a path");
        routines("routines: [Orc1,", "routines: [[Orc1],", "a routine name that is a list");
        routines("routines: [Orc1, Orc2,", "routines: [Orc1,", "a routine short");
        CHECK_MSG(ArchiveOverlay::Open(zip, {{"entities/enemy_ai.yaml", ai_yaml}})->GetBehavioursError().empty(),
                  "the archive's own enemy_ai.yaml is read");
        const auto physics_yaml = files.ReadText("entities/physics.yaml");
        const auto physics = [&](const std::string& from, const std::string& to, const std::string& what)
        {
            const auto broken = ArchiveOverlay::Open(zip, {{"entities/physics.yaml", Replace(physics_yaml, from, to)}});
            CHECK_MSG(!broken->GetPhysicsError().empty(), "the archive with " + what + " is refused");
        };
        physics("swamp: {floor: 0x19, strength: 0x100}", "swamp: {floor: 0x19, strength: 0x200}", "spikes and swamp unequal");
        physics("swamp: {floor: 0x19, strength: 0x100}", "swamp: {floor: 0x19, strength: 0x100, blocked_by: 3}", "a blocked swamp");
        physics("lava: {floor: 0x29,", "lava: {floor: 0x49,", "a floor type past 6 bits");
        physics("    lava:", "    magma:", "no lava");
    }
}

int main(int argc, char** argv)
{
    if (argc != 2 && argc != 3)
    {
        std::fprintf(stderr, "usage: %s DISASSEMBLY_DIR [ARCHIVE.zip]\n", argv[0]);
        return 2;
    }
    if (argc == 3)
    {
        try
        {
            CheckArchive(argv[2]);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, std::string("the archive threw: ") + e.what());
        }
    }
    const std::filesystem::path dir = argv[1];
    for (const std::string release : RELEASES)
    {
        const std::string stem = "landstalker_" + release;
        try
        {
            const Rom rom((dir / (stem + ".bin")).string());
            const SpriteData from_rom(rom);
            CheckValues(from_rom, release, "the ROM");
            const SpriteData from_asm(dir / (stem + ".asm"));
            CheckValues(from_asm, release, "the disassembly");
            CHECK_MSG(from_rom.GetCombatRulesYaml() == from_asm.GetCombatRulesYaml() &&
                          from_rom.GetPhysicsRulesYaml() == from_asm.GetPhysicsRulesYaml() &&
                          from_rom.GetEnemyAiTypesYaml() == from_asm.GetEnemyAiTypesYaml(),
                      Name(release, "ROM and disassembly YAML agree"));
            CheckRomPatches(rom, release);
            CheckUnchanged(rom, release);
            CheckStatsWithCombat(rom, release);
            CheckYaml(rom, release);
            CheckPhysicsAndRoutines(rom, release);
            CheckAsmSave(dir, release, release == "us");
            if (release == "us")
            {
                CheckAsmAiPair(dir, release);
                CheckAsmControllerRead(dir, release);
            }
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, Name(release, std::string("threw: ") + e.what()));
        }
    }
    std::printf("combat_read_test: %d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed ? 1 : 0;
}
