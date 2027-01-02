// action_rules_read_test: liblandstalker's read of the values the player's action button code keeps
// (SpriteData::GetPlayerActionRules, which the assets archive's entities/player_actions.yaml is
// written from), on the user's ROMs and disassembly:
// - each release's ROM gives the values its disassembly holds, and the same YAML: the US values,
//   the DE chest strings by article (GetItemFoundString), JP's and the beta's textbox without the
//   block copies' wait; the wall signs' ranges, the sword's swing, charge and poses (the same in
//   every release);
// - a ROM whose chest code the read doesn't know (CheckOpenChest's first word a nop) gives none,
//   saying why;
// - unchanged sprite data writes back no changed byte of the action code; changed values (the
//   inset, the counter floor, the jingle, the gold amounts, the lid's wait, the second sign bank's
//   offset, the swing's wall reach and cost, the charge's base rate, the attack's towards
//   animation) are written into a copy of the ROM and read again the same;
// - ApplyPlayerActionRulesYaml refuses read-only values changed, values past their operand, lists
//   of the wrong size, keys missing, unknown or given twice, changing nothing;
// - saved to a copy of the disassembly, unchanged sprite data leaves the action code's files as
//   they were (byte for byte) and changed values rewrite only their operands' lines, which read
//   back the same;
// - with an archive, the engine's reader (AssetSource::GetActionRules) takes its
//   player_actions.yaml, and refuses it with a key missing, unknown or past its operand.
//
//   action_rules_read_test DISASSEMBLY_DIR [ARCHIVE.zip]
//
// DISASSEMBLY_DIR holds landstalker_<release>.bin and landstalker_<release>.asm for us, eur, de, fr,
// jp and beta; ARCHIVE.zip, a US assets archive. Nothing is written to either. Exits 1 if a check
// fails.

#include "../collision/Check.h"

#include "AssetFiles.h"
#include "AssetSource.h"
#include "../ArchiveOverlay.h"

#include <landstalker/main/Rom.h>
#include <landstalker/main/RomLabels.h>
#include <landstalker/main/SpriteData.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    using Landstalker::Rom;
    using Landstalker::SpriteData;
    namespace A = Landstalker::RomLabels::Actions;

    constexpr std::array<const char*, 6> RELEASES = {"us", "eur", "de", "fr", "jp", "beta"};

    struct Expected
    {
        const char* section;
        const char* key;
        std::vector<int64_t> values;
    };
    // playeractions.asm, openchest.asm, loadroomsprites.asm as the disassembly has them
    const std::vector<Expected> EXPECTED = {
        {"probe", "steps", {0xFFFF, 1, 1, 0xFFFF}}, // _InteractOffsets' steps
        {"probe", "inset", {3}},                    // addq.w #3,a2 / subq.w #3,a3
        {"probe", "reach", {2}},
        {"probe", "talk_reach", {4}},
        {"talk", "counter_floor", {0x0E}},          // FLOOR_COUNTER
        {"talk", "pose_se_sw", {4}},                // _setNpcTalkPose: move.b #$04,d0
        {"chest", "graphic", {0x24}},               // SpriteB_Chest
        {"chest", "empty", {0x3F}},
        {"chest", "life_stock", {0x3E}},
        {"chest", "max_health_gain", {0x100}},
        {"chest", "health_gain", {0x100}},
        {"chest", "gold_first", {0x3A}},            // ITM_BROADSWORD
        {"chest", "gold_amounts", {5, 20, 50, 200}},
        {"chest", "full_count", {9}},
        {"chest", "jingle", {5}},                   // SND_MusicChestOpen
        {"chest", "never_marked_room", {0x188}},    // ROOM_LABRYNTH_CHURCH
        {"chest", "refill_room", {0x291}},          // ROOM_CRYPT_6_LARSON_E
        {"chest_strings", "empty", {0x14}},
        {"chest_strings", "gold", {0x15}},
        {"chest_lid", "open", {1, 2}},
        {"chest_lid", "opened", {3}},
        {"chest_lid", "empty", {4, 3}},
        {"chest_lid", "close", {1, 0}},
        {"chest_lid", "step_wait", {4}},
        {"chest_lid", "open_height", {0x18}},
        {"chest_lid", "close_height", {0x10}},
        // CheckTalk's wall signs (FLOOR_SIGN_NW1-NE8)
        {"signs", "first", {0x11, 0x1E}},
        {"signs", "split", {0x15, 0x22}},
        {"signs", "last", {0x18, 0x25}},
        {"signs", "base", {0x01, 0x22}},
        {"signs", "slot_mask", {3}},
        {"signs", "offset", {4}},
        {"signs", "facing", {0xC0}},
        // SwordSwing, _swingAdvance, _swordWallCheck, ProcessActionButton's cost
        {"sword", "start", {1}},
        {"sword", "attack2", {5}},
        {"sword", "attack3", {0x0A}},
        {"sword", "attack4", {0x0F}},
        {"sword", "end", {0x14}},
        {"sword", "wall_reach", {0x10}},
        {"sword", "swing_sound", {0x51}},           // SND_SwordSwing
        {"sword", "clink_sound", {0x52}},           // SND_SwordHit
        {"sword", "cost", {0x6400}},
        {"sword", "prime_at", {0x3200}},
        {"sword", "primes", {1, 4, 3}},             // ITM_MAGICSWORD, ITM_GAIASWORD, ITM_THUNDERSWORD
        {"sword", "prime_default", {2}},            // ITM_ICESWORD
        // IncrementSwordCharge
        {"sword_charge", "statue_rate", {0xA00}},
        {"sword_charge", "rings", {0x10, 0x0F}},    // ITM_VENUSSTONE, ITM_SATURNSTONE
        {"sword_charge", "ring_rates", {0x60, 0x40}},
        {"sword_charge", "base_rate", {0x20}},
        // PlayerAttack (AnimationIndex and AnimationFrame / 4)
        {"sword_pose", "away", {0x0E}},
        {"sword_pose", "towards", {0x0F}},
        {"sword_pose", "frames", {1, 2, 3}},
        // CheckPickUpEntity's grab, _carryUpdate, HandleJump's and CheckForMenuOpen's tests,
        // UpdateCarriedSpritePos (g_CarryPhase's CARRYPHASE_* values, the sounds, the put-down)
        {"carry", "start", {1}},
        {"carry", "grab", {2}},
        {"carry", "lift", {8}},
        {"carry", "lift_height", {0x18}},
        {"carry", "carried", {0x10}},
        {"carry", "hold", {0x18}},
        {"carry", "held", {0x17}},
        {"carry", "release", {0x1E}},
        {"carry", "end", {0x26}},
        {"carry", "grab_sound", {0x5D}},            // SND_JumpLand
        {"carry", "drop_sound", {0x63}},            // SND_NigelDropObj1
        {"carry", "throw_sound", {0x56}},           // SND_Throw
        {"carry", "silent_flag", {0x13B}},          // FLAG_INTRO_IN_PROGRESS
        {"carry", "put_down_step", {0x10}},
        {"carry", "put_down_raise", {1}},
        {"carry", "delay", {0xFF}},                 // PUTDOWNPHASE_DELAY
        {"carry", "keeps_facing_graphic", {0x61}},
        // The behaviour commands the carry sets (BHV_*)
        {"carry_commands", "thrown", {0x10}},
        {"carry_commands", "put_down", {0x16}},
        {"carry_commands", "item", {0x2E}},
        {"carry_commands", "thrown_item", {0x2F}},
        {"carry_commands", "put_down_item", {0x32}},
        {"carry_commands", "special_animation", {0x55}},
        // EB_ThrownObject: ThrowSpeedTable and the THROWPHASE_* values, SND_SpeakerPitch1, SpriteB_Vase
        {"thrown", "speeds", {8, 4, 4, 4, 4, 4, 4, 4, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 8, 8, 8, 8, 4, 4,
                              4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1}},
        {"thrown", "aimed", {0x17}},
        {"thrown", "ride", {3}},
        {"thrown", "aimed_ride_end", {0x1A}},
        {"thrown", "drop_settle", {9}},
        {"thrown", "drop_end", {0x17}},
        {"thrown", "aimed_settle", {0x20}},
        {"thrown", "aimed_end", {0x39}},
        {"thrown", "block_sound", {0x4B}},
        {"thrown", "break_graphic", {0x59}},
        {"thrown", "hit_knockback", {0x0A}},
        {"thrown", "hit_sound", {0x67}},          // SND_EnemyHit1
        // EB_Item
        {"item", "pose", {0xC0}},
        {"item", "consumed_head", {0x10}},
        {"item", "counter_floor", {0x0E}},          // FLOOR_COUNTER
        // EB_SpecialAnimation (AnimationIndex and AnimationFrame / 4)
        {"special_animation", "sound", {0x6E}},     // SND_Thud
        {"special_animation", "animation", {2}},
        {"special_animation", "frame_1_at", {0x0A}},
        {"special_animation", "frame_1", {1}},
        {"special_animation", "frame_2_at", {0x14}},
        {"special_animation", "frame_2", {2}},
        {"special_animation", "shrink", {0x0C}},
        {"special_animation", "hide_at", {0x1E}},
        // GainItem's own values
        {"gain_item", "intro_flag", {0x13B}},
        {"gain_item", "intro_sleep", {0x77}},
        {"gain_item", "jingle", {5}},               // SND_MusicChestOpen
        // The shops (shopentry.asm, floortypes.asm, shoppricing.asm, scriptfuncs_items.asm)
        {"shop", "door_events", {1}},
        {"shop", "steal_pose", {0xC0}},             // ACT_PICKUP_MASK
        {"shop", "stairs_farewell_room", {0x295}},  // ROOM_MERCATOR_WHOLESALER
        {"shop", "lifestock", {0x3E}},              // ITM_LIFESTOCK
        {"shop", "price_shift", {4}},
        {"shop", "item_mask", {0x3F}},
        {"room_change", "bell_item", {0x35}},       // CheckBell (floortypes.asm): ITM_BELL
        // UpdatePlayerSprite (playeranim.asm): cmpi.b #SpriteB_Nigel,Player_SpriteGraphic-Player_X(a0)
        // (the player's own graphic, whose frames UpdatePlayerSpriteFrame runs); UpdateSpriteFrame
        // (spriteanimation.asm): andi.b #7,d1 (the hit effect bits that stop the hurt flicker)
        {"sprite", "own_graphic", {0}},
        {"sprite", "hurt_flicker_mask", {7}},
    };

    std::string Name(const std::string& release, const std::string& what)
    {
        return release + ": " + what;
    }

    void CheckValues(const SpriteData& data, const std::string& release, const std::string& what)
    {
        const auto& rules = data.GetPlayerActionRules();
        CHECK_MSG(rules.has_value(), Name(release, what + " has action rules (" + data.GetPlayerActionRulesError() + ")"));
        if (!rules)
        {
            return;
        }
        for (const auto& expected : EXPECTED)
        {
            const auto* values = rules->Find(expected.section, expected.key);
            CHECK_MSG(values && *values == expected.values, Name(release, what + ": " + expected.section + "." + expected.key));
        }
        const bool de = release == "de";
        const auto* found = rules->Find("chest_strings", de ? "found_article" : "found");
        const auto* full = rules->Find("chest_strings", de ? "full_article" : "full");
        CHECK_MSG(found && *found == std::vector<int64_t>{de ? 0 : 0x11} && full && *full == std::vector<int64_t>{de ? 1 : 0x12},
                  Name(release, what + ": the found and full strings"));
        const bool waits = release != "jp" && release != "beta";
        const auto* wait = rules->Find("text", "waits_for_block_copies");
        CHECK_MSG(wait && *wait == std::vector<int64_t>{waits ? 1 : 0}, Name(release, what + ": the textbox's block copy wait"));
        // FIX_COLL_2's headroom check before a throw: not in JP and the beta, whose code has no raise
        const auto* headroom = rules->Find("carry", "checks_headroom");
        const auto* raise = rules->Find("carry", "throw_raise");
        CHECK_MSG(headroom && *headroom == std::vector<int64_t>{waits ? 1 : 0}, Name(release, what + ": the throw's headroom check"));
        CHECK_MSG(waits ? raise && *raise == std::vector<int64_t>{0x20} : raise == nullptr, Name(release, what + ": the throw's raise"));
        // GainItem's strings: FR and DE by GetItemFoundString's index, the others by id
        const bool articles = release == "de" || release == "fr";
        const std::vector<std::pair<const char*, std::vector<int64_t>>> strings =
            articles ? std::vector<std::pair<const char*, std::vector<int64_t>>>{{"full_article", {1}}, {"intro_article", {6, 7}},
                                                                                  {"found_article", {0}}, {"got_article", {2}}}
                     : std::vector<std::pair<const char*, std::vector<int64_t>>>{{"full", {0x12}}, {"intro", {0x17, 0x18}},
                                                                                  {"found", {0x11}}, {"got", {0x13}}};
        for (const auto& [key, values] : strings)
        {
            const auto* read = rules->Find("gain_item", key);
            CHECK_MSG(read && *read == values, Name(release, what + ": gain_item." + key));
        }
        CHECK_MSG(rules->Find("gain_item", articles ? "found" : "found_article") == nullptr,
                  Name(release, what + ": GainItem's strings one way only"));
        // EB_Loot's: DE by GetItemFoundString's index (2), the others by id ($13)
        const auto* loot = rules->Find("loot", de ? "found_article" : "found");
        CHECK_MSG(loot && *loot == std::vector<int64_t>{de ? 2 : 0x13} && rules->Find("loot", de ? "found" : "found_article") == nullptr,
                  Name(release, what + ": EB_Loot's found string"));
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

    void CheckRom(const Rom& rom, const std::string& release)
    {
        // Unchanged: no byte of the action code differs
        {
            SpriteData data(rom);
            Rom copy(rom);
            data.RefreshPendingWrites(copy);
            data.InjectIntoRom(copy);
            bool same = true;
            // (Not at namespace scope: the labels are another file's statics)
            const std::vector<std::string> sections = {A::INTERACT_SCAN_CODE, A::PICK_UP_CODE,    A::TALK_CODE,        A::CHEST_CODE,
                                                       A::CHEST_GIVE_CODE,    A::OPEN_CHEST_CODE, A::CHEST_REFILL_CODE, A::ACTION_HEAD_CODE,
                                                       A::SWORD_SWING_CODE,   A::SWING_CODE,      A::CHARGE_CODE,      A::ATTACK_POSE_CODE,
                                                       A::CARRY_CODE,         A::CARRY_NO_CHECK_CODE, A::CARRY_TAIL_CODE, A::JUMP_CARRY_CODE,
                                                       A::MENU_CARRY_CODE,    A::CARRIED_POS_CODE, A::THROW_SPEED_CODE,  A::THROWN_CODE,
                                                       A::PUT_DOWN_OBJECT_CODE, A::ITEM_CODE,     A::SPECIAL_ANIMATION_CODE,
                                                       A::GAIN_ITEM_CODE,     A::GAIN_ITEM_ARTICLE_CODE};
            for (const auto& section : sections)
            {
                // (The carry's and GainItem's forms: each release has one of the two)
                if ((section == A::CARRY_CODE || section == A::CARRY_NO_CHECK_CODE || section == A::GAIN_ITEM_CODE ||
                     section == A::GAIN_ITEM_ARTICLE_CODE) &&
                    !Landstalker::RomOffsets::GetSection(section, rom.get_region()))
                {
                    continue;
                }
                const auto r = rom.get_section(section);
                for (uint32_t at = r.begin; at < r.end && same; ++at)
                {
                    same = copy.read<uint8_t>(at) == rom.read<uint8_t>(at);
                }
            }
            CHECK_MSG(same, Name(release, "unchanged rules change no byte of their code"));
        }
        // CheckOpenChest's first word changed: no rules
        {
            Rom patched(rom);
            patched.write<uint16_t>(0x4E71, rom.get_section(A::CHEST_CODE).begin);
            const SpriteData data(patched);
            CHECK_MSG(!data.GetPlayerActionRules() && !data.GetPlayerActionRulesError().empty(),
                      Name(release, "a changed CheckOpenChest gives no rules, saying why"));
        }
        // UpdateSpriteFrame's head, to its bchg: each byte but the flicker mask's operand changed, no rules
        if (release == "us")
        {
            constexpr uint32_t LENGTH = 36, MASK = 26;
            const uint32_t begin = rom.get_section(A::SPRITE_FRAME_CODE).begin;
            CHECK_MSG(rom.read<uint16_t>(begin + MASK - 2) == 0x0201 && rom.read<uint16_t>(begin + LENGTH - 6) == 0x0868,
                      "us: UpdateSpriteFrame's andi.b and bchg are where the shape has them");
            for (uint32_t at = 0; at < LENGTH; ++at)
            {
                if (at == MASK || at == MASK + 1)
                {
                    continue;
                }
                Rom patched(rom);
                patched.write<uint8_t>(static_cast<uint8_t>(rom.read<uint8_t>(begin + at) ^ 1), begin + at);
                CHECK_MSG(!SpriteData(patched).GetPlayerActionRules(), "us: UpdateSpriteFrame's byte " + std::to_string(at) + " changed: no rules");
            }
        }
    }

    std::string Changed(const std::string& base)
    {
        std::string changed = Replace(base, "  inset: 0x3", "  inset: 0x2");
        changed = Replace(changed, "  counter_floor: 0xe", "  counter_floor: 0xf");
        changed = Replace(changed, "  jingle: 0x5", "  jingle: 0x6");
        changed = Replace(changed, "gold_amounts: [0x5, 0x14, 0x32, 0xc8]", "gold_amounts: [0x6, 0x14, 0x32, 0x12c]");
        changed = Replace(changed, "  step_wait: 0x4", "  step_wait: 0x3");
        changed = Replace(changed, "  offset: 0x4", "  offset: 0x5");
        changed = Replace(changed, "  wall_reach: 0x10", "  wall_reach: 0xc");
        changed = Replace(changed, "  cost: 0x6400", "  cost: 0x6000");
        changed = Replace(changed, "  base_rate: 0x20", "  base_rate: 0x24");
        changed = Replace(changed, "  towards: 0xf", "  towards: 0x10");
        // The carry's: the lift's height, the drop's sound, the throw's speeds' first, the vase's
        // break sound, the item's consumed head
        changed = Replace(changed, "  lift_height: 0x18", "  lift_height: 0x20");
        changed = Replace(changed, "  drop_sound: 0x63", "  drop_sound: 0x64");
        changed = Replace(changed, "speeds: [0x8, 0x4,", "speeds: [0x6, 0x4,");
        changed = Replace(changed, "  consumed_head: 0x10", "  consumed_head: 0x12");
        changed = Replace(changed, "  hide_at: 0x1e", "  hide_at: 0x20");
        changed = Replace(changed, "  intro_sleep: 0x77", "  intro_sleep: 0x78");
        changed = Replace(changed, "  own_graphic: 0x0", "  own_graphic: 0x1");
        changed = Replace(changed, "  bell_item: 0x35", "  bell_item: 0x36");
        return changed;
    }

    void CheckApply(SpriteData& data, const std::string& yaml, bool accept, const std::string& what, const std::string& names = "")
    {
        const auto before = data.GetPlayerActionRules();
        std::string error;
        const bool applied = data.ApplyPlayerActionRulesYaml(yaml, &error);
        CHECK_MSG(applied == accept, what + (accept ? " is accepted" : " is refused") + (error.empty() ? "" : " (" + error + ")"));
        if (!applied)
        {
            CHECK_MSG(!error.empty() && data.GetPlayerActionRules() == before, what + " changes nothing and says why");
            CHECK_MSG(error.find(names) != std::string::npos, what + "'s refusal names " + names + " (" + error + ")");
        }
    }

    void CheckYaml(const Rom& rom, const std::string& release)
    {
        SpriteData data(rom);
        const std::string base = data.GetPlayerActionRulesYaml();
        const std::string who = release + ": ";
        CheckApply(data, base, true, who + "its own YAML");
        if (release == "us")
        {
            CheckApply(data, Replace(base, "  reach: 0x2", "  reach: 0x3"), false, who + "a read-only reach changed", "probe.reach");
            CheckApply(data, Replace(base, "  inset: 0x3", "  inset: 0x9"), false, who + "an inset past addq's 8", "probe.inset");
            CheckApply(data, Replace(base, "  jingle: 0x5", "  jingle: 0x10000"), false, who + "a jingle past its word", "chest.jingle");
            CheckApply(data, Replace(base, "gold_amounts: [0x5, 0x14, 0x32, 0xc8]", "gold_amounts: [0x5, 0x14]"), false,
                       who + "two gold amounts", "chest.gold_amounts");
            CheckApply(data, Replace(base, "  inset: 0x3\n", ""), false, who + "a missing key", "inset");
            CheckApply(data, Replace(base, "  inset: 0x3", "  inset: 0x3\n  inset: 0x2"), false, who + "a key given twice", "inset");
            CheckApply(data, Replace(base, "  inset: 0x3", "  inset: 0x3\n  outset: 0x2"), false, who + "an unknown key", "outset");
            CheckApply(data, base + "shop: {}\n", false, who + "an unknown section", "shop");
            CheckApply(data, Replace(base, "  offset: 0x4", "  offset: 0x9"), false, who + "a sign offset past addq's 8", "signs.offset");
            CheckApply(data, Replace(base, "  start: 0x1", "  start: 0x100"), false, who + "a swing start past its byte", "sword.start");
            CheckApply(data, Replace(base, "  away: 0xe", "  away: 0x4000"), false, who + "an attack animation past its word / 4",
                       "sword_pose.away");
            CheckApply(data, Replace(base, "primes: [0x1, 0x4, 0x3]", "primes: [0x1, 0x4]"), false, who + "two primed swords",
                       "sword.primes");
            CheckApply(data, Replace(base, "  hurt_flicker_mask: 0x7", "  hurt_flicker_mask: 0x3"), false, who + "the sprite flicker mask changed",
                       "sprite.hurt_flicker_mask");
            CheckApply(data, Replace(base, "  own_graphic: 0x0", "  own_graphic: 0x100"), false, who + "an own graphic past its byte",
                       "sprite.own_graphic");
            CheckApply(data, Replace(base, "  own_graphic: 0x0\n", ""), false, who + "no own graphic", "own_graphic");
            CheckApply(data, Replace(base, "  bell_item: 0x35", "  bell_item: 0x100"), false, who + "a bell item past its byte",
                       "room_change.bell_item");
            CheckApply(data, Replace(base, "room_change:\n  bell_item: 0x35\n", ""), false, who + "no room_change", "room_change");
            CheckApply(data, "", false, who + "no rules");
            CHECK_MSG(!data.SetPlayerActionRules(std::nullopt), who + "nullopt is refused while the code has rules");
        }
        CheckApply(data, Changed(base), true, who + "changed values");
        Rom copy(rom);
        data.RefreshPendingWrites(copy);
        CHECK_MSG(data.WillFitInRom(copy), who + "changed rules fit the ROM");
        data.InjectIntoRom(copy);
        const SpriteData reread(copy);
        CHECK_MSG(reread.GetPlayerActionRules() == data.GetPlayerActionRules(), who + "the changed rules read back the same");
        const auto* jingle = reread.GetPlayerActionRules() ? reread.GetPlayerActionRules()->Find("chest", "jingle") : nullptr;
        CHECK_MSG(jingle && *jingle == std::vector<int64_t>{6}, who + "the changed jingle is in the ROM");
        const auto* reach = reread.GetPlayerActionRules() ? reread.GetPlayerActionRules()->Find("sword", "wall_reach") : nullptr;
        CHECK_MSG(reach && *reach == std::vector<int64_t>{0x0C}, who + "the changed wall reach is in the ROM");
        // UpdatePlayerSprite's cmpi.b #1,$B(a0), the rest of it as it was
        const uint32_t sprite = copy.get_section(A::PLAYER_SPRITE_CODE).begin;
        CHECK_MSG(copy.read<uint16_t>(sprite + 6) == 0x0C28 && copy.read<uint16_t>(sprite + 8) == 0x0001 &&
                      copy.read<uint16_t>(sprite + 10) == 0x000B &&
                      copy.read_array<uint8_t>(sprite + 12, 10) == rom.read_array<uint8_t>(sprite + 12, 10),
                  who + "the own graphic is written into UpdatePlayerSprite's cmpi.b");
        // CheckBell's move.b #$36,d0, the rest of it as it was
        const uint32_t bell = copy.get_section(A::BELL_CODE).begin;
        CHECK_MSG(copy.read<uint32_t>(bell) == 0x103C0036 && copy.read_array<uint8_t>(bell + 4, 16) == rom.read_array<uint8_t>(bell + 4, 16),
                  who + "the bell item is written into CheckBell's move.b");
    }

    class DisassemblyCopy
    {
    public:
        DisassemblyCopy(const std::filesystem::path& dir, const std::string& stem)
            : root(std::filesystem::temp_directory_path() /
                   ("action_rules_read_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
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

    const std::vector<std::string> FILES = {"code/gamelogic/playeractions.asm", "code/maps/openchest.asm", "code/maps/loadroomsprites.asm",
                                            "code/text/textbox.asm", "code/gamelogic/playerstats.asm", "code/gamelogic/playeranim.asm",
                                            "code/gamelogic/playerjump.asm", "code/sprites/spritebehaviours.asm",
                                            "code/scripthandling/shops/shopactions.asm", "code/scripthandling/shops/shoppricing.asm",
                                            "code/inventory/inventorymenu.asm", "code/sprites/spriteanimation.asm",
                                            "code/gamelogic/floortypes.asm"};

    std::map<std::string, std::string> Snapshot(const std::filesystem::path& root)
    {
        std::map<std::string, std::string> files;
        for (const auto& file : FILES)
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

    void CheckAsmSave(const std::filesystem::path& dir, const std::string& release, bool changed)
    {
        const std::string stem = "landstalker_" + release;
        const DisassemblyCopy copy(dir, stem);
        const auto asm_file = copy.root / (stem + ".asm");
        const auto before = Snapshot(copy.root);
        {
            SpriteData sprites(asm_file);
            CHECK_MSG(sprites.Save(copy.root), Name(release, "asm: unchanged sprite data is saved"));
            CHECK_MSG(Snapshot(copy.root) == before, Name(release, "asm: unchanged, the action code's files are as they were"));
        }
        if (!changed)
        {
            return;
        }
        SpriteData sprites(asm_file);
        std::string error;
        CHECK_MSG(sprites.ApplyPlayerActionRulesYaml(Changed(sprites.GetPlayerActionRulesYaml()), &error),
                  Name(release, "asm: changed values are accepted (" + error + ")"));
        CHECK_MSG(sprites.Save(copy.root), Name(release, "asm: the sprite data is saved"));
        const SpriteData again(asm_file);
        CHECK_MSG(again.GetPlayerActionRules() == sprites.GetPlayerActionRules(), Name(release, "asm: the changed values read back the same"));
        // The inset's addq and subq, the counter floor's cmpi, the jingle's dc.w (the gold's and
        // _chGive's), two of the gold amounts' dc.w, the lid step's move.w: 8 lines; the sign
        // offset's addq, the wall reach's six subi/addi, the cost's move.w, the base rate's move.w,
        // the towards animation's two move.w: 11 more; the lift's addi.w, the drop sound's dc.w,
        // ThrowSpeedTable's first dc.b line, EB_Item's subi.w, EB_SpecialAnimation's cmpi.b and
        // GainItem's ScriptSleep word: 6 more; UpdatePlayerSprite's cmpi.b and CheckBell's move.b: 2 more
        const auto after = Snapshot(copy.root);
        std::size_t lines_changed = 0;
        std::string where;
        for (const auto& [path, text] : after)
        {
            const auto a = Lines(before.at(path)), b = Lines(text);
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
        CHECK_MSG(lines_changed == 27, Name(release, "asm: only the changed operands' lines differ (" + std::to_string(lines_changed) + ")" + where));
    }

    // The release an archive was extracted from, by its manifest's region
    std::string ArchiveRelease(const ZipFiles& files)
    {
        const std::string manifest = files.ReadText("manifest.yaml");
        const std::vector<std::pair<std::string, std::string>> regions = {
            {"region: USA Beta", "beta"}, {"region: USA", "us"}, {"region: UK", "eur"},
            {"region: German", "de"},     {"region: French", "fr"}, {"region: Japanese", "jp"}};
        for (const auto& [region, release] : regions)
        {
            if (manifest.find(region) != std::string::npos)
            {
                return release;
            }
        }
        return "";
    }

    void CheckArchive(const std::filesystem::path& zip)
    {
        const ZipFiles files(zip);
        const std::string release = ArchiveRelease(files);
        CHECK_MSG(!release.empty(), "the archive's release is known from its manifest");
        const bool german = release == "de";
        const bool waits = release != "jp" && release != "beta";
        const std::string yaml = files.ReadText("entities/player_actions.yaml");
        const auto open = [&](const std::string& text) { return ArchiveOverlay::Open(zip, {{"entities/player_actions.yaml", text}}); };
        const auto source = open(yaml);
        CHECK_MSG(source->GetActionRulesError().empty(), "the archive's player_actions.yaml is read (" + source->GetActionRulesError() + ")");
        if (source->GetActionRulesError().empty())
        {
            const ActionRules& rules = source->GetActionRules();
            CHECK_MSG(rules.probe.inset == 3 && rules.probe.reach == 2 && rules.probe.talk_reach == 4 && rules.probe.steps[0] == -1 &&
                          rules.probe.steps[1] == 1 && rules.talk.counter_floor == 0x0E && rules.chest.graphic == 0x24 &&
                          rules.chest.gold_amounts == std::vector<uint16_t>({5, 20, 50, 200}) &&
                          (german ? rules.chest_strings.found_article == 0 && rules.chest_strings.full_article == 1 && !rules.chest_strings.found
                                  : rules.chest_strings.found == 0x11 && rules.chest_strings.full == 0x12 && !rules.chest_strings.found_article) &&
                          rules.chest_lid.step_wait == 4 && rules.chest.refill_room == 0x291 && rules.text.waits_for_block_copies == waits,
                      Name(release, "the archive's action values"));
            const bool sword = rules.signs.first == std::array<uint8_t, 2>{0x11, 0x1E} && rules.signs.base == std::array<uint8_t, 2>{0x01, 0x22} &&
                               rules.signs.offset == 4 && rules.signs.facing == 0xC0 && rules.sword.end == 0x14 && rules.sword.wall_reach == 0x10 &&
                               rules.sword.cost == 0x6400 && rules.sword.primes == std::array<uint8_t, 3>{1, 4, 3} &&
                               rules.sword_charge.ring_rates == std::array<uint16_t, 2>{0x60, 0x40} && rules.sword_pose.towards == 15 &&
                               rules.sword_pose.frames == std::array<uint16_t, 3>{1, 2, 3};
            CHECK_MSG(sword, Name(release, "the archive's sign and sword values"));
            const bool shop = rules.shop.door_events && rules.shop.steal_pose == 0xC0 && rules.shop.stairs_farewell_room == 0x295 &&
                              rules.shop.lifestock == 0x3E && rules.shop.price_shift == 4 && rules.shop.item_mask == 0x3F;
            CHECK_MSG(shop, Name(release, "the archive's shop values"));
            CHECK_MSG(rules.sprite.own_graphic == 0 && rules.sprite.hurt_flicker_mask == 7,
                      Name(release, "the archive's player graphic and hurt flicker mask"));
            CHECK_MSG(rules.room_change.bell_item == 0x35, Name(release, "the archive's Bell"));
            const bool loot = rules.thrown.hit_knockback == 0x0A && rules.thrown.hit_sound == 0x67 &&
                              (german ? rules.loot.found_article == 2 && !rules.loot.found : rules.loot.found == 0x13 && !rules.loot.found_article);
            CHECK_MSG(loot, Name(release, "the archive's thrown hit and loot string values"));
        }
        // The chests as the game finds them (LookupChestContents): by the room the room stands in
        // for. Room712's chest is its original's: the Thunder Sword, at index 194 (193 in the
        // Japanese release and the beta), though Room712's own list says 63 (No63)
        {
            const RoomGraphics room = source->GetRoom(712);
            const auto chest = std::find_if(room.entities.begin(), room.entities.end(), [](const RoomEntity& e) { return e.chest_contents.has_value(); });
            CHECK_MSG(chest != room.entities.end() && chest->chest_contents == 63 && chest->chest_index == (waits ? 194 : 193) &&
                          chest->chest_found == 3,
                      Name(release, "Room712's chest is its original's (index and contents)"));
            std::size_t chests = 0, indexed = 0;
            for (std::size_t index = 0; index < source->GetRoomCount(); ++index)
            {
                for (const RoomEntity& entity : source->GetRoom(static_cast<uint16_t>(index)).entities)
                {
                    chests += entity.chest_contents.has_value();
                    indexed += entity.chest_index.has_value();
                }
            }
            CHECK_MSG(indexed > 200 && indexed >= chests, Name(release, "the chests have their indices (" + std::to_string(indexed) + " of " +
                                                                           std::to_string(chests) + ")"));
        }
        const auto changed = open(Replace(yaml, "  inset: 0x3", "  inset: 0x2"));
        CHECK_MSG(changed->GetActionRulesError().empty() && changed->GetActionRules().probe.inset == 2, "a changed inset is read");
        const auto graphic = open(Replace(yaml, "  own_graphic: 0x0", "  own_graphic: 0x1"));
        CHECK_MSG(graphic->GetActionRulesError().empty() && graphic->GetActionRules().sprite.own_graphic == 1, "a changed own graphic is read");
        const auto mask = open(Replace(yaml, "  hurt_flicker_mask: 0x7", "  hurt_flicker_mask: 0x3"));
        CHECK_MSG(mask->GetActionRulesError().empty() && mask->GetActionRules().sprite.hurt_flicker_mask == 3, "a changed flicker mask is read");
        const auto refused = [&](const std::string& text, const std::string& what, const std::string& names) {
            const auto broken = open(text);
            const std::string error = broken->GetActionRulesError();
            CHECK_MSG(!error.empty() && error.find("player_actions.yaml") != std::string::npos && error.find(names) != std::string::npos,
                      "the archive with " + what + " is refused naming the file and " + names + " (" + error + ")");
        };
        refused(Replace(yaml, "  inset: 0x3\n", ""), "a missing key", "inset");
        refused(Replace(yaml, "  inset: 0x3", "  inset: 0x3\n  outset: 0x2"), "an unknown key", "outset");
        refused(Replace(yaml, "  jingle: 0x5", "  jingle: 0x10000"), "a jingle past its word", "jingle");
        refused(Replace(yaml, "  own_graphic: 0x0", "  own_graphic: 0x100"), "an own graphic past its byte", "own_graphic");
        refused(Replace(yaml, "  own_graphic: 0x0\n", ""), "no own graphic", "own_graphic");
        refused(Replace(yaml, "room_change:\n  bell_item: 0x35\n", ""), "no Bell", "room_change");
        refused(Replace(yaml, "  hurt_flicker_mask: 0x7", ""), "no hurt flicker mask", "hurt_flicker_mask");
        refused(Replace(yaml, "  wall_reach: 0x10", "  wall_reach: 0x10000"), "a wall reach past its word", "wall_reach");
        refused(Replace(yaml, "  towards: 0xf\n", ""), "no towards animation", "towards");
        refused(german ? Replace(yaml, "  found_article: 0x0  # read-only\n", "") : Replace(yaml, "  found: 0x11\n", ""), "neither found string",
                "found");
        refused(german ? Replace(yaml, "loot:\n  found_article: 0x2\n", "loot:\n  found_article: 0x2\n  found: 0x13\n")
                       : Replace(yaml, "loot:\n  found: 0x13\n", "loot:\n  found: 0x13\n  found_article: 0x2\n"),
                "both loot strings", "loot");
        const auto none = ArchiveOverlay::Open(zip, {{"entities/player_actions.yaml", std::nullopt}});
        CHECK_MSG(!none->GetActionRulesError().empty(), "an archive without player_actions.yaml has no action rules");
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
            CHECK_MSG(from_rom.GetPlayerActionRulesYaml() == from_asm.GetPlayerActionRulesYaml(), Name(release, "ROM and disassembly YAML agree"));
            CheckRom(rom, release);
            CheckYaml(rom, release);
            CheckAsmSave(dir, release, release == "us" || release == "de");
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, Name(release, std::string("threw: ") + e.what()));
        }
    }
    std::printf("action_rules_read_test: %d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed ? 1 : 0;
}
