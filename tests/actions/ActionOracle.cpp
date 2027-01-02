// action_oracle_test: the action button's sign and sword pieces (src/PlayerActions.h's static
// helpers), as the engine reads their values from an archive (AssetSource: entities/
// player_actions.yaml's signs, sword and sword_charge, and state.yaml's sword_charge_full, which
// liblandstalker read from that release's code), against that release's own routines run by the
// 68000 interpreter (conditions/m68k/Cpu.h, combat/CombatOracle.h's Machine):
// - the wall signs: CheckTalk (playeractions.asm:633-649, 748-795) from its start on every floor
//   type (with the type byte's high bits random) and every facing (with RotationAndSize's low bits
//   random), PlayerTalk and the NPC scan (_talkScan) cut to an rts: the slot it writes to
//   g_currentSpeakerScriptID, or none, against PlayerActions::SignSlot;
// - the charge's fill: IncrementSwordCharge (playerstats.asm:133-161) on meters about full and at
//   random, the Golden Statue's timer 0, 1 and random, each ring and others: the meter and the timer
//   after, against PlayerActions::IncrementSwordCharge; and DecreaseSwordCharge's (:164-171), the
//   swing's cost, against PlayerActions::DecreaseSwordCharge;
// - the swing's start: SwordSwing (playeractions.asm:335-373) with every sword byte and meters about
//   prime_at, the playback on and off, random pads and actions: g_SwordSwingFrame, Player_Action,
//   the pad, the latch, the sound and g_ChargedSwordW against the archive's sword values and
//   PlayerActions::PrimedSword;
// - the swing's frames: _swingAdvance and _swordWallCheck (:379-462) from every frame, with random
//   actions (in the air or not), playbacks and pads, the player's box at random places and facings
//   over a random heightmap (g_HeightMap) at random heights: the frame, the action, the pad, the
//   clink's sound and the box put back, against PlayerActions::AdvanceSwing over
//   PlayerActions::SwordWallClinks;
// - the pick-up's scans: CheckPickUpEntity's _puUnderLoop (playeractions.asm:510-535, run from
//   _puChkUnder with _puScan cut to an rts: g_CarriedEntity once _puGrab has run) and its probe in
//   front (_puScan, _interactScanInit and _puLoop, :537-584, run with _puResolve cut to an rts: d6's
//   low byte $FF for none, else a4), over random sprite tables (up to 15 slots, the list's end
//   marker after them) whose boxes are often in reach, liftable or not, talking and facing either
//   way, thrown or put down, hidden, on the player or not, against PlayerActions::PickUpUnder and
//   PickUpFront;
// - ValidateSpritePosition (gravity.asm:241-265) on random sprite tables over random heightmaps, the
//   player's and others', on raft tracks or not: refused or not, and the sprite it collides with (a1,
//   0 for a floor), against ValidateSpritePosition and CheckForCollision;
// - CheckOpenChest's scan (:838-871, _chResolve cut to an rts) over random tables of chests and
//   others, in reach or not, hidden or not, against PlayerActions::ChestInFront;
// - the carry: ProcessActionButton run frame after frame from a pick-up through _carryUpdate
//   (:65-240: the grab, lift and hold, a put-down in front or refused, a throw armed, aimed or
//   dropped, released, the end), random pads, in the air or not, over random heightmaps and tables,
//   against PlayerActions::Run on the same: the carry's RAM, the player's action, pad, latch and
//   head, the sounds, the behaviour words written and every sprite's body, each frame;
// - (Cutscene343, the chicken toss) CSA_0157 whole (dialogueactions.asm: from Sprite3, each slot at
//   Z 0 back to its Init fields, its box worked out again, ValidateSpritePosition of a5, the caller,
//   the count byte up for a valid place, else Z cleared; the scan ended by the list's end, or after a
//   slot whose validation collided with the player, CheckForCollision's d7 0) on random sprite tables
//   (random Init fields, parked cells, a run-time end, a random caller, the count about to wrap) over
//   random heightmaps, against EntityBehaviours::PlaceAtSpawn in the same loop: every slot's X, Y,
//   subs, RotationAndSize, Height, Z, centre, box, top and ground (not a parked cell's: off the
//   heightmap), and the count byte; and the scan's end on a player collision, directed.
// The routines are found in each ROM by their code, not their address.
//
//   action_oracle_test [--seed N] ARCHIVE --rom ROM [ARCHIVE --rom ROM...]
//
// The archives and ROMs are the user's, given as arguments: not run by ctest. Exits 0 when every
// check passes.

#include "ArchiveOverlay.h"
#include "EntityBehaviours.h"
#include "Player.h"
#include "PlayerActions.h"
#include "SpriteCollision.h"
#include "combat/CombatOracle.h"
#include "state/GameState.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace
{
    int g_failures = 0;
    int g_checks = 0;

    bool Expect(bool ok, const std::string& what)
    {
        ++g_checks;
        if (!ok)
        {
            ++g_failures;
            if (g_failures <= 40)
            {
                std::cout << "FAIL " << what << "\n";
            }
        }
        return ok;
    }

    std::string Hex(uint32_t value)
    {
        return m68k::Hex(value);
    }

    // RAM the routines use (ram.inc, entity.inc: the same in every release)
    constexpr uint32_t PLAYER = 0xFF5400;               // Player_X
    constexpr uint32_t ROTATION = PLAYER + 0x04;        // RotationAndSize
    constexpr uint32_t Z = PLAYER + 0x12;
    constexpr uint32_t X_START = PLAYER + 0x18, X_END = PLAYER + 0x1A, Y_START = PLAYER + 0x1C, Y_END = PLAYER + 0x1E;
    constexpr uint32_t GROUND_TYPE = PLAYER + 0x23;     // Player_GroundType
    constexpr uint32_t ACTION = PLAYER + 0x2C;          // Player_Action
    constexpr uint32_t PAD = 0xFF0F8E;                  // g_Controller1State
    constexpr uint32_t BUTTON_MASK = 0xFF113D;          // g_SwordButtonMask
    constexpr uint32_t SWING_FRAME = 0xFF113F;          // g_SwordSwingFrame
    constexpr uint32_t SPEAKER = 0xFF1141;              // g_currentSpeakerScriptID
    constexpr uint32_t EQUIPPED_SWORD = 0xFF114E;       // g_EquippedSword
    constexpr uint32_t EQUIPPED_RING = 0xFF1151;        // g_EquippedRing
    constexpr uint32_t METER = 0xFF120A;                // g_SwordChargeMeter
    constexpr uint32_t PLAYBACK = 0xFF12DE;             // g_ControllerPlayback
    constexpr uint32_t CHARGED_SWORD_W = 0xFF12E4;      // g_ChargedSwordW
    constexpr uint32_t STATUE_TIMER = 0xFF12EC;         // g_GoldenStatueTimer
    constexpr uint32_t HEIGHTMAP_ROW = 0x94;            // g_HeightMap's row, in bytes
    constexpr int HEIGHTMAP_ROWS = 64;
    constexpr uint8_t NO_SPEAKER = 0xEE;

    struct Routines
    {
        uint32_t check_talk = 0;
        uint32_t player_talk = 0;    // j_PlayerTalk, as _signTalk calls it
        uint32_t talk_scan = 0;      // _talkScan
        uint32_t pending_action = 0; // g_PendingCutsceneAction, as _processPendingDialogue reads it
        uint32_t increment = 0;      // IncrementSwordCharge
        uint32_t decrement = 0;      // DecreaseSwordCharge
        uint32_t swing = 0;          // SwordSwing
        uint32_t advance = 0;        // _swingAdvance
        uint32_t heightmap = 0;      // g_HeightMap, as GetHighestFloorUnder reads it
        uint32_t pu_under = 0;       // _puChkUnder
        uint32_t pu_scan = 0;        // _puScan
        uint32_t pu_resolve = 0;     // _puResolve
        uint32_t carry_phase = 0;    // g_CarryPhase, as _puGrab writes it
        uint32_t carried_entity = 0; // g_CarriedEntity
        uint32_t validate = 0;       // ValidateSpritePosition, as CheckPickUpEntity calls it
        uint32_t chest_scan = 0;     // CheckOpenChest
        uint32_t chest_resolve = 0;  // its _chResolve
        uint32_t action_button = 0;  // ProcessActionButton
        uint32_t respawn = 0;        // CSA_0157
        uint32_t respawn_count = 0;  // its count byte (g_Flags+FLAGBYTE_CHICKEN_TOSS_COUNT)
    };

    std::optional<Routines> Find(const std::vector<uint8_t>& rom, std::string& why)
    {
        using CombatOracle::FindAll;
        using CombatOracle::Long;
        const auto one = [&](const char* name, const std::vector<int>& pattern) -> std::optional<uint32_t> {
            const auto found = FindAll(rom, pattern);
            if (found.size() != 1)
            {
                why += std::string(why.empty() ? "" : ", ") + name + " found " + std::to_string(found.size()) + " times";
                return std::nullopt;
            }
            return static_cast<uint32_t>(found[0]);
        };
        // CheckTalk: move.w (Player_Action).l,d0; andi.b #$30,d0; bne.w; move.b (Player_GroundType).l,d0;
        // andi.b #$3F,d0; cmpi.b #,d0; bcs.s; cmpi.b #,d0; bls.w; (_talkChkSigns2) cmpi.b #,d0; bcs.s
        // _talkScan
        const auto talk = one("CheckTalk", {0x30, 0x39, 0x00, 0xFF, 0x54, 0x2C, 0x02, 0x00, 0x00, 0x30, 0x66, 0x00, -1, -1,
                                            0x10, 0x39, 0x00, 0xFF, 0x54, 0x23, 0x02, 0x00, 0x00, 0x3F, 0x0C, 0x00, 0x00, -1,
                                            0x65, -1, 0x0C, 0x00, 0x00, -1, 0x63, 0x00, -1, -1, 0x0C, 0x00, 0x00, -1, 0x65, -1});
        // _signTalk: move.b d0,(g_currentSpeakerScriptID).l; jsr (j_PlayerTalk).l; bsr.w
        // _processPendingDialogue; bra.w _talkFinish
        const auto sign = one("_signTalk", {0x13, 0xC0, 0x00, 0xFF, 0x11, 0x41, 0x4E, 0xB9, -1, -1, -1, -1, 0x61, 0x00, -1, -1, 0x60, 0x00});
        // IncrementSwordCharge: move.w (g_GoldenStatueTimer).l,d0; beq.s; subq.w #1,(g_GoldenStatueTimer).l
        const auto increment = one("IncrementSwordCharge", {0x30, 0x39, 0x00, 0xFF, 0x12, 0xEC, 0x67, -1, 0x53, 0x79, 0x00, 0xFF, 0x12, 0xEC});
        // DecreaseSwordCharge: sub.w d0,(g_SwordChargeMeter).l; bpl.s; clr.w (g_SwordChargeMeter).l
        const auto decrement = one("DecreaseSwordCharge", {0x91, 0x79, 0x00, 0xFF, 0x12, 0x0A, 0x6A, -1, 0x42, 0x79, 0x00, 0xFF, 0x12, 0x0A});
        // SwordSwing: move.b #,(g_SwordSwingFrame).l; andi.w #$F8FF,(Player_Action).l
        const auto swing = one("SwordSwing", {0x13, 0xFC, 0x00, -1, 0x00, 0xFF, 0x11, 0x3F, 0x02, 0x79, 0xF8, 0xFF, 0x00, 0xFF, 0x54, 0x2C});
        // _swingAdvance: addq.b #1,d0; move.b d0,(g_SwordSwingFrame).l; andi.w #$F8FF,(Player_Action).l
        const auto advance = one("_swingAdvance", {0x52, 0x00, 0x13, 0xC0, 0x00, 0xFF, 0x11, 0x3F, 0x02, 0x79, 0xF8, 0xFF, 0x00, 0xFF, 0x54, 0x2C});
        // GetHighestFloorUnder's _floorScan: clr.w d4; move.w HitBoxXStart(a0),d1; move.w
        // HitBoxYStart(a0),d2; move.w HitBoxYEnd(a0),d6; ...; jsr (MultiplyD2By148).l; lea (g_HeightMap).l,a6
        const auto scan = one("_floorScan", {0x42, 0x44, 0x32, 0x28, 0x00, 0x18, 0x34, 0x28, 0x00, 0x1C, 0x3C, 0x28, 0x00, 0x1E,
                                             0x3A, 0x02, 0xE8, 0x4D, 0xE8, 0x4E, 0x9C, 0x45, 0xE8, 0x4A, 0x4E, 0xB9, -1, -1, -1, -1,
                                             0x4D, 0xF9});
        // CheckPickUpEntity: lea (Player_X).l,a5; bsr.w ValidateSpritePosition; bcc.s _puChkUnder;
        // btst #IF_LIFTABLE,InteractFlags(a1); bne.w; (_puChkUnder) lea (Sprite1_X).l,a4; moveq #14,d7;
        // (_puUnderLoop) tst.w (a4); bmi.s _puScan
        const auto pick_up = one("CheckPickUpEntity", {0x4B, 0xF9, 0x00, 0xFF, 0x54, 0x00, 0x61, 0x00, -1, -1, 0x64, -1, 0x08, 0x29, 0x00,
                                                       0x05, 0x00, 0x0C, 0x66, 0x00, -1, -1, 0x49, 0xF9, 0x00, 0xFF, 0x54, 0x80, 0x7E, 0x0E,
                                                       0x4A, 0x54, 0x6B});
        // CheckOpenChest: bsr.w _interactScanInit; add.w d2,d3; (_chLoop) tst.w (a0); bmi.s; cmpi.b
        // #SpriteB_Chest,SpriteGraphic(a0); bne.s; btst #SF_HIDDEN,StateFlags(a0); bne.s
        const auto chest = one("CheckOpenChest", {0x61, 0x00, -1, -1, 0xD6, 0x42, 0x4A, 0x50, 0x6B, -1, 0x0C, 0x28, 0x00, -1, 0x00, 0x0B,
                                                  0x66, -1, 0x08, 0x28, 0x00, 0x00, 0x00, 0x08, 0x66, -1});
        // ProcessActionButton: btst #4,(Player_Action).l; bne.w; move.b (g_Controller1State).l,d1;
        // and.b d1,(g_SwordButtonMask).l; move.b (g_CarryPhase).l,d0; bne.w _carryUpdate
        const auto button = one("ProcessActionButton", {0x08, 0x39, 0x00, 0x04, 0x00, 0xFF, 0x54, 0x2C, 0x66, 0x00, -1, -1, 0x12, 0x39, 0x00,
                                                        0xFF, 0x0F, 0x8E, 0xC3, 0x39, 0x00, 0xFF, 0x11, 0x3D, 0x10, 0x39, 0x00, 0xFF, 0x11,
                                                        0x33, 0x66, 0x00});
        // CSA_0157: lea (Sprite3_X).l,a1; moveq #13,d7; (_c0157Scan) tst.b (a1); bmi.s; tst.w $12(a1);
        // bne.s; move.w InitX(a1),X(a1); move.w InitSubX(a1),SubX(a1); move.w
        // InitRotAndSize(a1),RotationAndSize(a1); move.w InitZ(a1),Z(a1); movem.l a1/a5,-(sp); jsr
        // (j_CalcSpriteHitbox).l; jsr (j_ValidateSpritePosition).l; movem.l (sp)+,a1/a5; bcc.s; clr.w
        // Z(a1); bra.s; (_c0157Count) addq.b #1,(abs).l; (_c0157Next) lea SPRITE_SIZE(a1),a1; dbf d7
        const auto respawn = one("CSA_0157", {0x43, 0xF9, 0x00, 0xFF, 0x55, 0x80, 0x7E, 0x0D, 0x4A, 0x11, 0x6B, -1, 0x4A, 0x69, 0x00, 0x12,
                                              0x66, -1, 0x32, 0xA9, 0x00, 0x40, 0x33, 0x69, 0x00, 0x42, 0x00, 0x02, 0x33, 0x69, 0x00, 0x44,
                                              0x00, 0x04, 0x33, 0x69, 0x00, 0x52, 0x00, 0x12, 0x48, 0xE7, 0x00, 0x44, 0x4E, 0xB9, -1, -1,
                                              -1, -1, 0x4E, 0xB9, -1, -1, -1, -1, 0x4C, 0xDF, 0x22, 0x00, 0x64, -1, 0x42, 0x69, 0x00, 0x12,
                                              0x60, -1, 0x52, 0x39, -1, -1, -1, -1, 0x43, 0xE9, 0x00, 0x80, 0x51, 0xCF});
        if (!talk || !sign || !increment || !decrement || !swing || !advance || !scan || !pick_up || !chest || !button || !respawn)
        {
            return std::nullopt;
        }
        // In CheckPickUpEntity, past _puScan: _puResolve's cmpi.b #$FF,d6; beq.s, _puGrab's move.b
        // #1,(g_CarryPhase).l, and its suba.l #Player_X,a4; move.w a4,(g_CarriedEntity).l
        const auto within = [&](uint32_t from, const std::vector<int>& pattern) -> std::optional<uint32_t> {
            for (uint32_t at = from; at < from + 0x200 && at + pattern.size() <= rom.size(); ++at)
            {
                bool same = true;
                for (std::size_t i = 0; i < pattern.size() && same; ++i)
                {
                    same = pattern[i] < 0 || rom[at + i] == pattern[i];
                }
                if (same)
                {
                    return at;
                }
            }
            return std::nullopt;
        };
        const uint32_t pu_scan = static_cast<uint32_t>(*pick_up + 34 + static_cast<int8_t>(rom[*pick_up + 33]));
        const auto resolve = within(pu_scan, {0x0C, 0x06, 0x00, 0xFF, 0x67});
        const auto grab = within(pu_scan, {0x13, 0xFC, 0x00, 0x01, 0x00, 0xFF});
        const auto carried = within(pu_scan, {0x99, 0xFC, 0x00, 0xFF, 0x54, 0x00, 0x33, 0xCC});
        // CheckOpenChest's _chResolve: cmpi.b #$FF,d6; beq.w _chNone
        const auto chest_resolve = within(*chest, {0x0C, 0x06, 0x00, 0xFF, 0x67, 0x00});
        // ValidateSpritePosition (CheckPickUpEntity's bsr.w): movem.l a5,-(sp); move.l a5,d0; subi.l
        // #Player_X,d0; bsr.w CheckForCollision
        const uint32_t validate = static_cast<uint32_t>(*pick_up + 8 + static_cast<int16_t>(rom[*pick_up + 8] << 8 | rom[*pick_up + 9]));
        const std::vector<uint8_t> validate_code = {0x48, 0xE7, 0x00, 0x04, 0x20, 0x0D, 0x04, 0x80, 0x00, 0xFF, 0x54, 0x00, 0x61, 0x00};
        if (!chest_resolve || validate + validate_code.size() > rom.size() ||
            !std::equal(validate_code.begin(), validate_code.end(), rom.begin() + validate))
        {
            why = "CheckOpenChest's _chResolve or ValidateSpritePosition isn't as expected";
            return std::nullopt;
        }
        // _puScan: bsr.w _interactScanInit; add.w d2,d3
        if (!resolve || !grab || !carried || rom[pu_scan] != 0x61 || rom[pu_scan + 4] != 0xD6 || rom[pu_scan + 5] != 0x42)
        {
            why = "CheckPickUpEntity's _puScan, _puResolve or _puGrab isn't as expected";
            return std::nullopt;
        }
        Routines r;
        r.check_talk = *talk;
        r.talk_scan = static_cast<uint32_t>(*talk + 44 + static_cast<int8_t>(rom[*talk + 43]));
        r.player_talk = Long(rom, *sign + 8);
        const uint32_t pending = static_cast<uint32_t>(*sign + 14 + static_cast<int16_t>(rom[*sign + 14] << 8 | rom[*sign + 15]));
        // _processPendingDialogue: move.w (abs).l,d0
        if (rom[pending] != 0x30 || rom[pending + 1] != 0x39)
        {
            why = "_processPendingDialogue doesn't read a word first";
            return std::nullopt;
        }
        r.pending_action = Long(rom, pending + 2);
        r.increment = *increment;
        r.decrement = *decrement;
        r.swing = *swing;
        r.advance = *advance;
        r.heightmap = Long(rom, *scan + 32);
        r.pu_under = *pick_up + 22;
        r.pu_scan = pu_scan;
        r.pu_resolve = *resolve;
        r.carry_phase = Long(rom, *grab + 4);
        r.carried_entity = Long(rom, *carried + 8);
        r.validate = validate;
        r.chest_scan = *chest;
        r.chest_resolve = *chest_resolve;
        r.action_button = *button;
        // CSA_0157's jsr (j_ValidateSpritePosition).l: a jmp to the routine CheckPickUpEntity calls
        const uint32_t j_validate = Long(rom, *respawn + 52);
        if (j_validate + 6 > rom.size() || rom[j_validate] != 0x4E || rom[j_validate + 1] != 0xF9 || Long(rom, j_validate + 2) != validate)
        {
            why = "CSA_0157's j_ValidateSpritePosition isn't ValidateSpritePosition";
            return std::nullopt;
        }
        r.respawn = *respawn;
        r.respawn_count = Long(rom, *respawn + 70);
        return r;
    }

    class Comparer
    {
    public:
        Comparer(const std::vector<uint8_t>& rom_, const Routines& routines_, const AssetSource& assets, uint64_t seed)
            : rom(rom_), pristine(rom_), routines(routines_), rules(assets.GetActionRules()),
              state_rules(std::make_shared<const GameStateRules>(assets.GetGameStateRules())), random(seed)
        {
            // PlayerTalk and the NPC scan cut short: a run of CheckTalk ends at the sign's slot
            rom[routines.player_talk] = 0x4E;
            rom[routines.player_talk + 1] = 0x75;
            rom[routines.talk_scan] = 0x4E;
            rom[routines.talk_scan + 1] = 0x75;
        }

        void Signs(const std::string& name)
        {
            int matched = 0, wrong_facing = 0;
            for (int type = 0; type < 0x40; ++type)
            {
                for (int facing = 0; facing < 4; ++facing)
                {
                    for (int trial = 0; trial < 3; ++trial)
                    {
                        CombatOracle::Machine m(rom);
                        const auto ground = static_cast<uint8_t>(type | (trial == 0 ? 0 : (random() & 0xC0)));
                        const auto rotation = static_cast<uint8_t>(facing << 6 | (trial == 0 ? 0 : (random() & 0x3F)));
                        m.SetByte(GROUND_TYPE, ground);
                        m.SetByte(ROTATION, rotation);
                        m.SetWord(ACTION, 0);
                        m.SetByte(SPEAKER, NO_SPEAKER);
                        m.SetWord(routines.pending_action, 0xFFFF);
                        m.Run(routines.check_talk);
                        // The slot, or -1 for none
                        const uint8_t written = m.Byte(SPEAKER);
                        const int code = written == NO_SPEAKER ? -1 : written;
                        const auto slot = PlayerActions::SignSlot(rules.signs, ground & 0x3F, rotation & 0xC0);
                        const int engine = slot ? *slot : -1;
                        Expect(engine == code, name + ": floor type " + Hex(ground) + " facing " + Hex(rotation) + ": the code's slot " +
                                                   std::to_string(code) + ", the engine's " + std::to_string(engine));
                        if (trial == 0 && code >= 0)
                        {
                            ++matched;
                        }
                        if (trial == 0 && code < 0 && type >= rules.signs.first[0] && type <= rules.signs.last[1])
                        {
                            ++wrong_facing;
                        }
                    }
                }
            }
            std::cout << name << ": signs: " << matched << " floor type and facing pairs read a sign, " << wrong_facing
                      << " sign floors faced wrongly fall through\n";
            Expect(matched > 0 && wrong_facing > 0, name + ": no sign read, or none passed over");
        }

        void Charge(const std::string& name)
        {
            const uint16_t full = state_rules->sword_charge_full;
            const std::vector<uint8_t> rings = {0, rules.sword_charge.rings[0], rules.sword_charge.rings[1], 0x11, 0x3F};
            int filled = 0, held = 0;
            for (int n = 0; n < 4000; ++n)
            {
                uint16_t meter = 0;
                switch (n % 6)
                {
                case 0: meter = 0; break;
                case 1: meter = static_cast<uint16_t>(full - (random() % 0x0C00)); break;
                case 2: meter = full; break;
                case 3: meter = static_cast<uint16_t>(full + 1 + random() % 0x100); break;
                case 4: meter = static_cast<uint16_t>(random()); break;
                default: meter = static_cast<uint16_t>(random() % (full + 1u)); break;
                }
                const uint16_t timer = n % 3 == 0 ? 0 : n % 3 == 1 ? 1 : static_cast<uint16_t>(random());
                const uint8_t ring = rings[random() % rings.size()];
                CombatOracle::Machine m(rom);
                m.SetWord(METER, meter);
                m.SetWord(STATUE_TIMER, (n / 3) % 2 == 0 ? 0 : timer);
                m.SetByte(EQUIPPED_RING, ring);
                GameState state(state_rules, [](uint16_t) -> uint8_t { return 9; });
                state.transient.sword_charge = meter;
                state.transient.combat.golden_statue_timer = m.Word(STATUE_TIMER);
                if (ring != 0)
                {
                    state.equipped[GameState::RING] = ring;
                }
                m.Run(routines.increment);
                PlayerActions::IncrementSwordCharge(state, rules.sword_charge);
                const bool same = state.transient.sword_charge == m.Word(METER) && state.transient.combat.golden_statue_timer == m.Word(STATUE_TIMER);
                Expect(same, name + ": IncrementSwordCharge from meter " + Hex(meter) + ", timer " + Hex(m.Word(STATUE_TIMER)) + " ring " +
                                 Hex(ring) + ": the code's " + Hex(m.Word(METER)) + "/" + Hex(m.Word(STATUE_TIMER)) + ", the engine's " +
                                 Hex(state.transient.sword_charge) + "/" + Hex(state.transient.combat.golden_statue_timer));
                if (m.Word(METER) == full && meter < full)
                {
                    ++filled;
                }
                if (m.Word(METER) == meter && meter >= full)
                {
                    ++held;
                }
                // The swing's cost (d0 the cost)
                CombatOracle::Machine c(rom);
                c.SetWord(METER, meter);
                std::array<uint32_t, 8> d{};
                d[0] = rules.sword.cost;
                c.Run(routines.decrement, d);
                GameState spent(state_rules, [](uint16_t) -> uint8_t { return 9; });
                spent.transient.sword_charge = meter;
                PlayerActions::DecreaseSwordCharge(spent, rules.sword.cost);
                Expect(spent.transient.sword_charge == c.Word(METER), name + ": DecreaseSwordCharge of " + Hex(rules.sword.cost) + " from " +
                                                                           Hex(meter) + ": the code's " + Hex(c.Word(METER)) + ", the engine's " +
                                                                           Hex(spent.transient.sword_charge));
            }
            Expect(filled > 0 && held > 0, name + ": the meter never reached full, or was never held there");
        }

        void Swing(const std::string& name)
        {
            int primed = 0, unprimed = 0;
            for (int n = 0; n < 3000; ++n)
            {
                const auto sword = static_cast<uint8_t>(n < 256 ? n : random() % 8);
                const uint16_t meter = static_cast<uint16_t>(rules.sword.prime_at + static_cast<int>(random() % 5) - 2 +
                                                             (n % 4 == 0 ? static_cast<int>(random() % 0x2000) - 0x1000 : 0));
                const uint16_t playback = n % 2 == 0 ? 0 : static_cast<uint16_t>(random() | 1);
                const auto pad = static_cast<uint8_t>(random());
                const auto action = static_cast<uint16_t>(random());
                CombatOracle::Machine m(rom);
                m.SetWord(METER, meter);
                m.SetByte(EQUIPPED_SWORD, sword);
                m.SetWord(PLAYBACK, playback);
                m.SetByte(PAD, pad);
                m.SetWord(ACTION, action);
                m.SetWord(CHARGED_SWORD_W, 0xFFFF);
                m.Run(routines.swing);
                const uint8_t charged = PlayerActions::PrimedSword(rules.sword, meter, sword);
                const auto engine_action = static_cast<uint16_t>((action & ~PlayerActions::ATTACK_MASK) | PlayerActions::ATTACK1);
                const auto engine_pad = static_cast<uint8_t>(playback != 0 ? pad : pad & 0x60);
                const bool same = m.Byte(SWING_FRAME) == rules.sword.start && m.Word(ACTION) == engine_action && m.Byte(PAD) == engine_pad &&
                                  m.Byte(BUTTON_MASK) == 0x60 && m.sounds == std::vector<uint16_t>{rules.sword.swing_sound} &&
                                  m.Word(CHARGED_SWORD_W) == charged;
                Expect(same, name + ": SwordSwing with sword " + Hex(sword) + ", meter " + Hex(meter) + ": the code's charged sword " +
                                 Hex(m.Word(CHARGED_SWORD_W)) + ", the engine's " + Hex(charged) + "; frame " + Hex(m.Byte(SWING_FRAME)) +
                                 " action " + Hex(m.Word(ACTION)) + " pad " + Hex(m.Byte(PAD)));
                (charged != 0 ? primed : unprimed) += 1;
            }
            Expect(primed > 0 && unprimed > 0, name + ": no swing primed, or none unprimed");
        }

        void Advance(const std::string& name)
        {
            int clinks = 0, ends = 0, steps = 0;
            for (int n = 0; n < 20000; ++n)
            {
                CombatOracle::Machine m(rom);
                // A random heightmap, its rows as g_HeightMap has them (words, $94 bytes a row)
                std::vector<uint16_t> cells(static_cast<std::size_t>(HEIGHTMAP_ROW / 2 * HEIGHTMAP_ROWS));
                const int base = static_cast<int>(random() % 8);
                for (uint16_t& cell : cells)
                {
                    const int level = std::clamp(base + static_cast<int>(random() % 5) - 2, 0, 15);
                    cell = static_cast<uint16_t>((random() & 0xF0) << 8 | level << 8 | (random() & 0xFF));
                }
                for (std::size_t i = 0; i < cells.size(); ++i)
                {
                    m.SetWord(routines.heightmap + static_cast<uint32_t>(i * 2), cells[i]);
                }
                const auto at = [&cells](int x, int y) -> uint16_t {
                    if (x < 0 || y < 0 || x >= static_cast<int>(HEIGHTMAP_ROW / 2) || y >= HEIGHTMAP_ROWS)
                    {
                        return 0;
                    }
                    return cells[static_cast<std::size_t>(y) * (HEIGHTMAP_ROW / 2) + static_cast<std::size_t>(x)];
                };
                // The player's box: a sprite's size, 2 to 60 cells in from the edges
                const auto x = static_cast<uint16_t>(0x20 + random() % 0x380);
                const auto y = static_cast<uint16_t>(0x20 + random() % 0x340);
                const auto size = static_cast<uint16_t>(4 + random() % 13);
                SpriteList bodies(1);
                SpriteBody& player = bodies[0];
                player.box.x_start = static_cast<uint16_t>(x - size);
                player.box.x_end = static_cast<uint16_t>(x + size - 1);
                player.box.y_start = static_cast<uint16_t>(y - size);
                player.box.y_end = static_cast<uint16_t>(y + size - 1);
                player.box.z = static_cast<uint16_t>((base + static_cast<int>(random() % 5) - 2) * 16 + static_cast<int>(random() % 3) - 1) &
                               0x00FF;
                const auto rotation = static_cast<uint8_t>(random());
                player.facing = rotation;
                m.SetWord(X_START, player.box.x_start);
                m.SetWord(X_END, player.box.x_end);
                m.SetWord(Y_START, player.box.y_start);
                m.SetWord(Y_END, player.box.y_end);
                m.SetWord(Z, player.box.z);
                m.SetByte(ROTATION, rotation);
                const auto frame = static_cast<uint8_t>(n % 24 < 21 ? n % 24 : random());
                const auto action = static_cast<uint16_t>(random());
                const uint16_t playback = n % 3 == 0 ? static_cast<uint16_t>(random() | 1) : 0;
                const auto pad = static_cast<uint8_t>(random());
                m.SetByte(SWING_FRAME, frame);
                m.SetWord(ACTION, action);
                m.SetWord(PLAYBACK, playback);
                m.SetByte(PAD, pad);
                std::array<uint32_t, 8> d{};
                d[0] = frame;
                d[7] = static_cast<uint32_t>(random()) & 0xFF00; // d7's high byte: whatever it was
                m.Run(routines.advance, d);
                bool asked = false;
                const PlayerActions::SwingStep step = PlayerActions::AdvanceSwing(rules.sword, frame, action, [&] {
                    asked = true;
                    return PlayerActions::SwordWallClinks(bodies, at, rules.sword.wall_reach);
                });
                std::vector<uint16_t> sounds;
                if (step.clink)
                {
                    sounds.push_back(rules.sword.clink_sound);
                }
                const auto engine_pad = static_cast<uint8_t>(step.eat && playback == 0 ? pad & 0x60 : pad);
                const bool box_back = m.Word(X_START) == player.box.x_start && m.Word(X_END) == player.box.x_end &&
                                      m.Word(Y_START) == player.box.y_start && m.Word(Y_END) == player.box.y_end;
                const bool same = m.Byte(SWING_FRAME) == step.frame && m.Word(ACTION) == step.action && m.Byte(PAD) == engine_pad &&
                                  m.sounds == sounds && box_back;
                Expect(same, name + ": _swingAdvance from frame " + Hex(frame) + ", action " + Hex(action) + ", facing " + Hex(rotation) +
                                 ", box " + Hex(player.box.x_start) + "-" + Hex(player.box.x_end) + " x " + Hex(player.box.y_start) + "-" +
                                 Hex(player.box.y_end) + " z " + Hex(player.box.z) + ": the code's frame " + Hex(m.Byte(SWING_FRAME)) +
                                 " action " + Hex(m.Word(ACTION)) + " pad " + Hex(m.Byte(PAD)) + " sounds " + std::to_string(m.sounds.size()) +
                                 ", the engine's " + Hex(step.frame) + " " + Hex(step.action) + " " + Hex(engine_pad) + " " +
                                 std::to_string(sounds.size()));
                clinks += step.clink;
                ends += !step.clink && step.frame == 0 && frame != 0xFF;
                steps += asked;
            }
            std::cout << name << ": swing frames: " << steps << " wall checks, " << clinks << " clinks, " << ends << " swings ended\n";
            Expect(clinks > 0 && ends > 0 && steps > clinks, name + ": no clink, no end, or no check passed");
        }

        void PickUp(const std::string& name)
        {
            constexpr uint32_t SIZE = 0x80; // SPRITE_SIZE
            // Sprite fields (entity.inc), from a slot's start
            constexpr uint32_t HEIGHT = 0x05, STATE_FLAGS = 0x08, INTERACT = 0x0C, BEHAVIOUR = 0x2A, UNDERNEATH = 0x30, Z_END = 0x54;
            // _InteractOffsets by facing: the player's side, the step, the sprite's side (box words
            // from X_START = 0x18)
            struct Facing
            {
                uint32_t own;
                int step;
                uint32_t target;
            };
            const Facing facings[4] = {{0x1C, -1, 0x1E}, {0x1A, 1, 0x18}, {0x1E, 1, 0x1C}, {0x18, -1, 0x1A}};
            std::vector<uint8_t> under_rom = pristine, front_rom = pristine;
            under_rom[routines.pu_scan] = 0x4E;
            under_rom[routines.pu_scan + 1] = 0x75;
            front_rom[routines.pu_resolve] = 0x4E;
            front_rom[routines.pu_resolve + 1] = 0x75;
            const ActionRules::CarryCommands& commands = rules.carry_commands;
            int under_found = 0, front_found = 0, front_none = 0, ended = 0;
            for (int n = 0; n < 20000; ++n)
            {
                const int count = 1 + static_cast<int>(random() % 14);
                SpriteList bodies(static_cast<std::size_t>(count) + 1);
                const auto side = [](const SpriteBody& b, uint32_t field) -> uint16_t {
                    switch (field)
                    {
                    case 0x18: return b.box.x_start;
                    case 0x1A: return b.box.x_end;
                    case 0x1C: return b.box.y_start;
                    default: return b.box.y_end;
                    }
                };
                const auto set_side = [](SpriteBody& b, uint32_t field, uint16_t value) {
                    switch (field)
                    {
                    case 0x18: b.box.x_start = value; break;
                    case 0x1A: b.box.x_end = value; break;
                    case 0x1C: b.box.y_start = value; break;
                    default: b.box.y_end = value; break;
                    }
                };
                const auto box = [&](SpriteBody& b) {
                    const auto x = static_cast<uint16_t>(0x100 + random() % 0x30);
                    const auto y = static_cast<uint16_t>(0x100 + random() % 0x30);
                    const auto size = static_cast<uint16_t>(2 + random() % 10);
                    b.box.x_start = static_cast<uint16_t>(x - size);
                    b.box.x_end = static_cast<uint16_t>(x + size - 1);
                    b.box.y_start = static_cast<uint16_t>(y - size);
                    b.box.y_end = static_cast<uint16_t>(y + size - 1);
                    b.box.z = static_cast<uint16_t>(random() % 0x60);
                    b.box.z_end = static_cast<uint16_t>(b.box.z + 1 + random() % 0x40);
                    if (random() % 16 == 0)
                    {
                        b.box.z = static_cast<uint16_t>(random() % 2 ? 0x00FF : random());
                    }
                };
                SpriteBody& player = bodies[0];
                box(player);
                player.facing = static_cast<uint8_t>(random());
                const Facing& facing = facings[(player.facing >> 6) & 3];
                for (int k = 1; k <= count; ++k)
                {
                    SpriteBody& b = bodies[static_cast<std::size_t>(k)];
                    box(b);
                    // Often at the probe's first or second step, or just past it
                    if (random() % 3 != 0)
                    {
                        const int steps = 1 + static_cast<int>(random() % 3);
                        const auto at = static_cast<uint16_t>(side(player, facing.own) + facing.step * steps);
                        const int16_t shift = static_cast<int16_t>(at - side(b, facing.target));
                        for (const uint32_t field : {0x18u, 0x1Au, 0x1Cu, 0x1Eu})
                        {
                            if ((field <= 0x1A) == (facing.target <= 0x1A))
                            {
                                set_side(b, field, static_cast<uint16_t>(side(b, field) + shift));
                            }
                        }
                    }
                    b.facing = static_cast<uint8_t>(random());
                    b.height = static_cast<uint8_t>(random());
                    b.interact = static_cast<uint8_t>(random() % 4 ? (random() & 0xFF) | (random() % 2 ? SpriteBody::IF_LIFTABLE : 0) : 0);
                    b.state_flags = static_cast<uint8_t>(random() % 3 == 0 ? random() : 0);
                    const uint8_t pick = static_cast<uint8_t>(random() % 6);
                    const uint8_t command = pick == 0 ? commands.thrown : pick == 1 ? commands.put_down : static_cast<uint8_t>(random());
                    b.behaviour_param = static_cast<uint16_t>((random() & 0xFF) << 8 | command);
                    const int under = static_cast<int>(random() % (static_cast<uint32_t>(count) + 3)) - 1;
                    b.underneath = random() % 4 == 0 ? 0 : std::min(under, count);
                }
                // Now and then the list ended at run time at one of them (UnlockDoor's $FFFF over its
                // X:Y): the scans stop before it
                const int end = count >= 2 && random() % 5 == 0 ? 1 + static_cast<int>(random() % static_cast<uint32_t>(count)) : 0;
                if (end != 0)
                {
                    bodies[static_cast<std::size_t>(end)].list_end = true;
                    ++ended;
                }
                const auto load = [&](CombatOracle::Machine& m) {
                    for (int k = 0; k <= count; ++k)
                    {
                        const SpriteBody& b = bodies[static_cast<std::size_t>(k)];
                        const uint32_t at = PLAYER + static_cast<uint32_t>(k) * SIZE;
                        m.SetWord(at, static_cast<uint16_t>(random() & 0x7F7F));
                        m.SetByte(at + 0x04, b.facing);
                        m.SetByte(at + HEIGHT, b.height);
                        m.SetByte(at + STATE_FLAGS, b.state_flags);
                        m.SetByte(at + INTERACT, b.interact);
                        m.SetWord(at + 0x12, b.box.z);
                        m.SetWord(at + 0x18, b.box.x_start);
                        m.SetWord(at + 0x1A, b.box.x_end);
                        m.SetWord(at + 0x1C, b.box.y_start);
                        m.SetWord(at + 0x1E, b.box.y_end);
                        m.SetWord(at + BEHAVIOUR, b.behaviour_param);
                        m.SetWord(at + UNDERNEATH, b.underneath < 0 ? uint16_t{0xFFFF} : static_cast<uint16_t>(b.underneath * SIZE));
                        m.SetWord(at + Z_END, b.box.z_end);
                    }
                    // The list's end marker, and the run-time end's
                    m.SetWord(PLAYER + static_cast<uint32_t>(count + 1) * SIZE, 0xFFFF);
                    if (end != 0)
                    {
                        m.SetWord(PLAYER + static_cast<uint32_t>(end) * SIZE, 0xFFFF);
                    }
                };
                const std::string what = name + ": " + std::to_string(count) + " sprites, facing " + Hex(player.facing) + " (trial " +
                                         std::to_string(n) + ")";
                {
                    CombatOracle::Machine m(under_rom);
                    load(m);
                    m.SetByte(routines.carry_phase, 0);
                    m.SetWord(routines.carried_entity, 0xFFFF);
                    m.Run(routines.pu_under);
                    const int code = m.Byte(routines.carry_phase) == 1 ? m.Word(routines.carried_entity) / static_cast<int>(SIZE) : -1;
                    const int engine = PlayerActions::PickUpUnder(bodies, rules);
                    Expect(code == engine, what + ": _puUnderLoop takes " + std::to_string(code) + ", the engine " + std::to_string(engine));
                    under_found += code >= 0;
                }
                {
                    CombatOracle::Machine m(front_rom);
                    load(m);
                    const m68k::Cpu cpu = m.Run(routines.pu_scan);
                    const int code = (cpu.d[6] & 0xFF) == 0xFF ? -1 : static_cast<int>((cpu.a[4] - PLAYER) / SIZE);
                    const int engine = PlayerActions::PickUpFront(bodies, rules);
                    Expect(code == engine, what + ": _puLoop finds " + std::to_string(code) + ", the engine " + std::to_string(engine));
                    (code >= 0 ? front_found : front_none) += 1;
                }
            }
            std::cout << name << ": pick-up: " << under_found << " taken from on the player, " << front_found << " found in front, "
                      << front_none << " none in front; " << ended << " tables with the list ended at run time\n";
            Expect(under_found > 0 && front_found > 1000 && front_none > 1000, name + ": the pick-up's scans weren't both ways");
            Expect(ended > 1000, name + ": too few tables with the list ended at run time");
        }

        // A body into the sprite table at slot k (entity.inc), its X and Y the centre's cells
        static void LoadBody(CombatOracle::Machine& m, int k, const SpriteBody& b, uint32_t heightmap)
        {
            const uint32_t at = PLAYER + static_cast<uint32_t>(k) * SPRITE;
            m.SetByte(at + 0x00, static_cast<uint8_t>(b.cell_x));
            m.SetByte(at + 0x01, static_cast<uint8_t>(b.cell_y));
            m.SetByte(at + 0x02, static_cast<uint8_t>(b.centre_x & 0x0F));
            m.SetByte(at + 0x03, static_cast<uint8_t>(b.centre_y & 0x0F));
            m.SetByte(at + 0x04, static_cast<uint8_t>(b.facing | b.size));
            m.SetByte(at + 0x05, b.height);
            m.SetByte(at + 0x08, b.state_flags);
            m.SetByte(at + 0x09, b.speed);
            m.SetByte(at + 0x0B, b.graphic);
            m.SetByte(at + 0x0C, b.interact);
            m.SetWord(at + 0x12, b.box.z);
            m.SetWord(at + 0x14, b.centre_x);
            m.SetWord(at + 0x16, b.centre_y);
            m.SetWord(at + 0x18, b.box.x_start);
            m.SetWord(at + 0x1A, b.box.x_end);
            m.SetWord(at + 0x1C, b.box.y_start);
            m.SetWord(at + 0x1E, b.box.y_end);
            m.SetByte(at + 0x20, b.fall_rate);
            m.SetWord(at + 0x22, b.ground);
            m.SetWord(at + 0x28, static_cast<uint16_t>(heightmap + static_cast<uint32_t>(b.cell_y) * HEIGHTMAP_ROW +
                                                       static_cast<uint32_t>(b.cell_x) * 2));
            m.SetWord(at + 0x2A, b.behaviour_param);
            m.SetWord(at + 0x2C, b.action);
            m.SetWord(at + 0x30, b.underneath < 0 ? uint16_t{0xFFFF} : static_cast<uint16_t>(b.underneath * static_cast<int>(SPRITE)));
            m.SetByte(at + 0x36, b.gold);
            m.SetByte(at + 0x39, b.floor_height);
            m.SetWord(at + 0x54, b.box.z_end);
        }

        // A random heightmap (levels base to base + 2, a barrier bit now and then, floor type 0: no
        // sign, no counter), into the machine's g_HeightMap; the cells as the engine reads them
        std::vector<uint16_t> Heightmap(CombatOracle::Machine& m, int base, int barriers)
        {
            std::vector<uint16_t> cells(static_cast<std::size_t>(HEIGHTMAP_ROW / 2 * HEIGHTMAP_ROWS));
            for (uint16_t& cell : cells)
            {
                const int level = std::clamp(base + static_cast<int>(random() % 3), 0, 15);
                const uint8_t flags = random() % static_cast<uint32_t>(barriers) == 0 ? static_cast<uint8_t>(random() & 0xF0) : 0;
                cell = static_cast<uint16_t>((flags | level) << 8);
            }
            for (std::size_t i = 0; i < cells.size(); ++i)
            {
                m.SetWord(routines.heightmap + static_cast<uint32_t>(i * 2), cells[i]);
            }
            return cells;
        }
        static HeightmapCells Cells(const std::vector<uint16_t>& cells)
        {
            return [&cells](int x, int y) -> uint16_t {
                if (x < 0 || y < 0 || x >= static_cast<int>(HEIGHTMAP_ROW / 2) || y >= HEIGHTMAP_ROWS)
                {
                    return 0;
                }
                return cells[static_cast<std::size_t>(y) * (HEIGHTMAP_ROW / 2) + static_cast<std::size_t>(x)];
            };
        }
        // A body at (x, y) of half-size size, its z range from z
        void Place(SpriteBody& b, int x, int y, int size, uint16_t z, uint8_t height)
        {
            b.centre_x = static_cast<uint16_t>(x);
            b.centre_y = static_cast<uint16_t>(y);
            b.cell_x = x >> 4;
            b.cell_y = y >> 4;
            b.size = static_cast<uint8_t>((size * 2) & 0x3E);
            b.box.x_start = static_cast<uint16_t>(x - size);
            b.box.x_end = static_cast<uint16_t>(x + size - 1);
            b.box.y_start = static_cast<uint16_t>(y - size);
            b.box.y_end = static_cast<uint16_t>(y + size - 1);
            b.box.z = z;
            b.height = height;
            b.box.z_end = static_cast<uint16_t>(z + height);
        }

        // ValidateSpritePosition (gravity.asm:241-265, CheckForCollision and GetHighestFloorUnder
        // under it) on random sprite tables over random heightmaps, for the player and the others,
        // on a raft track or not: its carry and, on a collision, the sprite (a1; 0 for a floor's
        // block), against ValidateSpritePosition and CheckForCollision
        void Validate(const std::string& name)
        {
            int collided = 0, floor_blocked = 0, valid = 0;
            for (int n = 0; n < 20000; ++n)
            {
                CombatOracle::Machine m(pristine);
                const int base = static_cast<int>(random() % 4);
                const std::vector<uint16_t> cells = Heightmap(m, base, 6 + static_cast<int>(random() % 40));
                const int count = static_cast<int>(random() % 15);
                SpriteList bodies(static_cast<std::size_t>(count) + 1);
                for (SpriteBody& b : bodies)
                {
                    const int x = 0x100 + static_cast<int>(random() % 0x40), y = 0x100 + static_cast<int>(random() % 0x40);
                    const uint16_t z = static_cast<uint16_t>(base * 16 + static_cast<int>(random() % 0x30) - 8) & 0xFF;
                    Place(b, x, y, 2 + static_cast<int>(random() % 10), z, static_cast<uint8_t>(1 + random() % 0x30));
                    b.state_flags = random() % 3 == 0 ? static_cast<uint8_t>(random()) : 0;
                    b.ground = static_cast<uint16_t>(random() % 4 == 0 ? 0x1000 : 0);
                }
                const int self = static_cast<int>(random() % static_cast<uint32_t>(count + 1));
                for (int k = 0; k <= count; ++k)
                {
                    LoadBody(m, k, bodies[static_cast<std::size_t>(k)], routines.heightmap);
                }
                m.SetWord(PLAYER + static_cast<uint32_t>(count + 1) * SPRITE, 0xFFFF);
                std::array<uint32_t, 8> a{};
                a[5] = PLAYER + static_cast<uint32_t>(self) * SPRITE;
                const m68k::Cpu cpu = m.Run(routines.validate, {}, a);
                const bool refused = cpu.sr & 1;
                const bool engine = ValidateSpritePosition(bodies, self, Cells(cells));
                const int hit = CheckForCollision(bodies, self, bodies[static_cast<std::size_t>(self)].box);
                const std::string what = name + ": ValidateSpritePosition of slot " + std::to_string(self) + " of " + std::to_string(count + 1) +
                                         " (trial " + std::to_string(n) + ")";
                Expect(refused == !engine, what + ": the code " + (refused ? "refuses" : "accepts") + " it, the engine " +
                                               (engine ? "accepts" : "refuses"));
                if (refused && hit >= 0)
                {
                    Expect(cpu.a[1] == PLAYER + static_cast<uint32_t>(hit) * SPRITE,
                           what + ": the code collides with " + Hex(cpu.a[1]) + ", the engine with slot " + std::to_string(hit));
                    ++collided;
                }
                else if (refused)
                {
                    Expect(cpu.a[1] == 0, what + ": the floor's block leaves a1 " + Hex(cpu.a[1]));
                    ++floor_blocked;
                }
                valid += !refused;
            }
            std::cout << name << ": ValidateSpritePosition: " << collided << " collisions, " << floor_blocked << " floors in the way, " << valid
                      << " valid\n";
            Expect(collided > 1000 && floor_blocked > 1000 && valid > 1000, name + ": ValidateSpritePosition wasn't tried every way");
        }

        // (Cutscene343) CSA_0157 on random sprite tables over random heightmaps, a5 a random entity:
        // RAM after the run against EntityBehaviours::PlaceAtSpawn in CSA_0157's loop (from Sprite3,
        // slot 3, to the list's end; a slot at Z 0 placed, the count up for YES, else Z cleared and,
        // for NO_SCAN_ENDS, the scan over), every slot's fields and the count byte. Directed: the
        // caller overlapping the player with two slots at Z 0 after it, the first respawned with Z
        // cleared, the second left as it was, nothing counted.
        void Respawn(const std::string& name, const AssetSource& assets)
        {
            const CollisionRules collision = MakeCollisionRules(assets.GetPhysicsRules());
            constexpr uint32_t INIT_X = 0x40, INIT_SUB_X = 0x42, INIT_ROTATION = 0x44, INIT_HEIGHT = 0x45, INIT_Z = 0x52;
            constexpr int PARKED = 0x7F;
            constexpr std::size_t FIRST = 3; // Sprite3: room entity 2
            int placed = 0, refused = 0, ended_early = 0, wrapped = 0, run_ends = 0, full = 0;
            const auto run = [&](int n, int count, int self, SpriteList bodies, std::vector<EntityBehaviours::Entity::Spawn> spawns,
                                 int end, uint8_t start, CombatOracle::Machine& m, const std::vector<uint16_t>& cells, bool directed) {
                for (int k = 0; k <= count; ++k)
                {
                    LoadBody(m, k, bodies[static_cast<std::size_t>(k)], routines.heightmap);
                    if (k == 0)
                    {
                        continue;
                    }
                    const EntityBehaviours::Entity::Spawn& spawn = spawns[static_cast<std::size_t>(k - 1)];
                    const uint32_t at = PLAYER + static_cast<uint32_t>(k) * SPRITE;
                    m.SetByte(at + INIT_X, static_cast<uint8_t>(spawn.cell_x));
                    m.SetByte(at + INIT_X + 1, static_cast<uint8_t>(spawn.cell_y));
                    m.SetByte(at + INIT_SUB_X, spawn.sub_x);
                    m.SetByte(at + INIT_SUB_X + 1, spawn.sub_y);
                    m.SetByte(at + INIT_ROTATION, static_cast<uint8_t>(spawn.facing | spawn.size));
                    m.SetByte(at + INIT_HEIGHT, spawn.height);
                    m.SetWord(at + INIT_Z, spawn.z);
                }
                // The list's end marker after the last (slot 16: EndOfSpriteTable), and a run-time end
                m.SetWord(PLAYER + static_cast<uint32_t>(count + 1) * SPRITE, 0xFFFF);
                if (end != 0)
                {
                    bodies[static_cast<std::size_t>(end)].list_end = true;
                    m.SetWord(PLAYER + static_cast<uint32_t>(end) * SPRITE, 0xFFFF);
                }
                m.SetByte(routines.respawn_count, start);
                std::array<uint32_t, 8> a{};
                a[5] = PLAYER + static_cast<uint32_t>(self) * SPRITE;
                std::array<uint32_t, 8> d{};
                for (uint32_t& reg : d)
                {
                    reg = static_cast<uint32_t>(random());
                }
                m.Run(routines.respawn, d, a);
                // The engine's side: CSA_0157's loop over PlaceAtSpawn
                uint8_t counted = start;
                std::vector<bool> moved(bodies.size());
                bool early = false;
                for (std::size_t s = FIRST; s < bodies.size() && !PastListEnd(bodies, s); ++s)
                {
                    if (bodies[s].box.z != 0)
                    {
                        continue;
                    }
                    moved[s] = true;
                    const auto result = EntityBehaviours::PlaceAtSpawn(bodies, s - 1, spawns[s - 1], static_cast<std::size_t>(self - 1),
                                                                       Cells(cells), collision);
                    if (result == EntityBehaviours::Placed::YES)
                    {
                        ++counted;
                        ++placed;
                        wrapped += counted == 0;
                        continue;
                    }
                    bodies[s].box.z = 0; // clr.w Z(a1)
                    ++refused;
                    if (result == EntityBehaviours::Placed::NO_SCAN_ENDS)
                    {
                        // Only an early end counts as one: a slot at Z 0 left after it
                        for (std::size_t t = s + 1; t < bodies.size() && !PastListEnd(bodies, t); ++t)
                        {
                            if (t >= FIRST && bodies[t].box.z == 0)
                            {
                                early = true;
                                break;
                            }
                        }
                        break;
                    }
                }
                ended_early += early;
                run_ends += end != 0;
                full += count == 15;
                const std::string what = name + ": CSA_0157 with " + std::to_string(count) + " entities, a5 slot " + std::to_string(self) +
                                         (end ? ", ended at " + std::to_string(end) : std::string()) + " (trial " + std::to_string(n) + ")";
                Expect(m.Byte(routines.respawn_count) == counted, what + ": the count " + Hex(m.Byte(routines.respawn_count)) +
                                                                  ", the engine's " + Hex(counted));
                for (int k = 0; k <= count; ++k)
                {
                    if (k == end && end != 0)
                    {
                        continue;
                    }
                    const SpriteBody& b = bodies[static_cast<std::size_t>(k)];
                    const uint32_t at = PLAYER + static_cast<uint32_t>(k) * SPRITE;
                    // A parked cell's GroundHeight is read off the heightmap (the game's RAM past its
                    // row, or past g_HeightMap): not the engine's to match
                    const bool ground = !(moved[static_cast<std::size_t>(k)] && b.parked != SpriteBody::Parked::NO);
                    const bool same = m.Byte(at) == static_cast<uint8_t>(b.cell_x) && m.Byte(at + 1) == static_cast<uint8_t>(b.cell_y) &&
                                      m.Byte(at + 2) == (b.centre_x & 0x0F) && m.Byte(at + 3) == (b.centre_y & 0x0F) &&
                                      m.Byte(at + 4) == (b.facing | b.size) && m.Byte(at + 5) == b.height && m.Word(at + 0x12) == b.box.z &&
                                      m.Word(at + 0x14) == b.centre_x && m.Word(at + 0x16) == b.centre_y &&
                                      m.Word(at + 0x18) == b.box.x_start && m.Word(at + 0x1A) == b.box.x_end &&
                                      m.Word(at + 0x1C) == b.box.y_start && m.Word(at + 0x1E) == b.box.y_end &&
                                      m.Word(at + 0x54) == b.box.z_end && (!ground || m.Word(at + 0x22) == b.ground);
                    Expect(same, what + ": slot " + std::to_string(k) + (moved[static_cast<std::size_t>(k)] ? " (respawned)" : "") +
                                     ": the code's X:Y " + Hex(m.Word(at)) + " sub " + Hex(m.Word(at + 2)) + " rot " + Hex(m.Word(at + 4)) +
                                     " z " + Hex(m.Word(at + 0x12)) + " centre " + Hex(m.Word(at + 0x14)) + "," + Hex(m.Word(at + 0x16)) +
                                     " box " + Hex(m.Word(at + 0x18)) + "-" + Hex(m.Word(at + 0x1A)) + "," + Hex(m.Word(at + 0x1C)) + "-" +
                                     Hex(m.Word(at + 0x1E)) + " top " + Hex(m.Word(at + 0x54)) + " ground " + Hex(m.Word(at + 0x22)) +
                                     "; the engine's " + Hex(static_cast<uint32_t>(b.cell_x)) + ":" + Hex(static_cast<uint32_t>(b.cell_y)) +
                                     " z " + Hex(b.box.z) + " centre " + Hex(b.centre_x) + "," + Hex(b.centre_y) + " box " +
                                     Hex(b.box.x_start) + "-" + Hex(b.box.x_end) + "," + Hex(b.box.y_start) + "-" + Hex(b.box.y_end) +
                                     " top " + Hex(b.box.z_end) + " ground " + Hex(b.ground));
                }
                if (directed)
                {
                    // The caller (slot 1) overlaps the player: slot 3 respawned, its Z cleared, the
                    // scan over: slot 4 as it was, nothing counted
                    Expect(m.Byte(routines.respawn_count) == start && m.Word(PLAYER + 3 * SPRITE + 0x12) == 0 &&
                               m.Byte(PLAYER + 3 * SPRITE) == static_cast<uint8_t>(spawns[2].cell_x) &&
                               m.Byte(PLAYER + 4 * SPRITE) != static_cast<uint8_t>(spawns[3].cell_x) && !moved[4],
                           what + ": the scan doesn't end after a player collision");
                }
            };
            for (int n = 0; n < 20000; ++n)
            {
                CombatOracle::Machine m(pristine);
                const int base = static_cast<int>(random() % 4);
                const std::vector<uint16_t> cells = Heightmap(m, base, 6 + static_cast<int>(random() % 40));
                const int count = n % 4 == 0 ? 15 : 2 + static_cast<int>(random() % 14);
                SpriteList bodies(static_cast<std::size_t>(count) + 1);
                std::vector<EntityBehaviours::Entity::Spawn> spawns(static_cast<std::size_t>(count));
                for (std::size_t k = 0; k < bodies.size(); ++k)
                {
                    SpriteBody& b = bodies[k];
                    const int x = 0x100 + static_cast<int>(random() % 0x40), y = 0x100 + static_cast<int>(random() % 0x40);
                    const uint16_t z = random() % 2 == 0 && k >= FIRST ? 0
                                       : static_cast<uint16_t>(base * 16 + static_cast<int>(random() % 0x30) - 8) & 0xFF;
                    Place(b, x, y, 2 + static_cast<int>(random() % 10), z, static_cast<uint8_t>(1 + random() % 0x30));
                    b.facing = static_cast<uint8_t>(random() & 0xC0);
                    b.state_flags = random() % 4 == 0 ? static_cast<uint8_t>(random()) : 0;
                    b.ground = static_cast<uint16_t>(random() % 4 == 0 ? 0x1000 : 0);
                    b.graphic = random() % 8 == 0 ? collision.flat_top_sprite : static_cast<uint8_t>(random());
                    if (k == 0)
                    {
                        continue;
                    }
                    // Its spawn: near the others mostly, now and then parked ($7F in X, or X and Y)
                    EntityBehaviours::Entity::Spawn& spawn = spawns[k - 1];
                    const int parked = random() % 10;
                    spawn.cell_x = parked == 0 || parked == 1 ? PARKED : 0x10 + static_cast<int>(random() % 4);
                    spawn.cell_y = parked == 0 ? PARKED : 0x10 + static_cast<int>(random() % 4);
                    spawn.sub_x = static_cast<uint8_t>(random() % 16);
                    spawn.sub_y = static_cast<uint8_t>(random() % 16);
                    spawn.facing = static_cast<uint8_t>(random() & 0xC0);
                    spawn.size = static_cast<uint8_t>((2 + random() % 10) * 2 & 0x3E);
                    spawn.height = static_cast<uint8_t>(1 + random() % 0x30);
                    spawn.z = random() % 6 == 0 ? 0 : static_cast<uint16_t>(base * 16 + static_cast<int>(random() % 0x30)) & 0xFF;
                }
                const int self = 1 + static_cast<int>(random() % static_cast<uint32_t>(count));
                // The caller's own spawn never parked: respawned there (at Z 0 in the scan), its
                // floor would be read off the heightmap (the game's RAM past it)
                if (spawns[static_cast<std::size_t>(self - 1)].cell_x == PARKED)
                {
                    spawns[static_cast<std::size_t>(self - 1)].cell_x = spawns[static_cast<std::size_t>(self - 1)].cell_y = 0x11;
                }
                const int end = count >= 4 && random() % 5 == 0 ? 2 + static_cast<int>(random() % static_cast<uint32_t>(count - 1)) : 0;
                const uint8_t start = random() % 3 == 0 ? static_cast<uint8_t>(0xF8 + random() % 8) : static_cast<uint8_t>(random());
                run(n, count, self == end ? 1 : self, bodies, spawns, end, start, m, cells, false);
            }
            // Directed: a flat level-0 room; the caller (slot 1, outside the scan) on the player;
            // slots 3 and 4 at Z 0 with spawns elsewhere, slot 2 above
            for (int n = 0; n < 200; ++n)
            {
                CombatOracle::Machine m(pristine);
                std::vector<uint16_t> cells(static_cast<std::size_t>(HEIGHTMAP_ROW / 2 * HEIGHTMAP_ROWS), 0);
                for (std::size_t i = 0; i < cells.size(); ++i)
                {
                    m.SetWord(routines.heightmap + static_cast<uint32_t>(i * 2), 0);
                }
                const int count = 4 + static_cast<int>(random() % 4);
                SpriteList bodies(static_cast<std::size_t>(count) + 1);
                std::vector<EntityBehaviours::Entity::Spawn> spawns(static_cast<std::size_t>(count));
                Place(bodies[0], 0x180, 0x180, 8, 0, 31);
                Place(bodies[1], 0x180 + static_cast<int>(random() % 8), 0x180, 6, 0x10, 0x10);
                for (int k = 2; k <= count; ++k)
                {
                    Place(bodies[static_cast<std::size_t>(k)], 0x200 + 0x30 * k, 0x200, 6, k == 3 || k == 4 ? 0 : 0x20, 0x10);
                    EntityBehaviours::Entity::Spawn& spawn = spawns[static_cast<std::size_t>(k - 1)];
                    spawn.cell_x = 0x30 + k;
                    spawn.cell_y = 0x10;
                    spawn.sub_x = spawn.sub_y = 8;
                    spawn.size = 12;
                    spawn.height = 0x10;
                    spawn.z = 0x20;
                }
                spawns[0] = {0x18, 0x18, 8, 8, 0, 12, 0x10, 0, 0, 0x10, 0, 0, 0};
                run(n, count, 1, bodies, spawns, 0, static_cast<uint8_t>(random()), m, cells, true);
            }
            std::cout << name << ": CSA_0157: " << placed << " slots placed and counted, " << refused << " refused (Z cleared), " << ended_early
                      << " scans ended early by a player collision, " << wrapped << " counts wrapped, " << run_ends
                      << " tables ended at run time, " << full << " with 15 entities\n";
            Expect(placed > 5000 && refused > 10000 && ended_early > 1000 && wrapped > 100 && run_ends > 1000 && full > 1000,
                   name + ": CSA_0157 wasn't tried every way");
        }

        // CheckOpenChest's scan (_interactScanInit and _chLoop, playeractions.asm:838-871, run with
        // _chResolve cut to an rts: d6's low byte $FF for none, else a4) over random sprite tables
        // with chests in reach and not, hidden or not, other graphics, against
        // PlayerActions::ChestInFront (CheckOpenChest's own scan)
        void Chest(const std::string& name)
        {
            std::vector<uint8_t> chest_rom = pristine;
            chest_rom[routines.chest_resolve] = 0x4E;
            chest_rom[routines.chest_resolve + 1] = 0x75;
            const struct
            {
                uint32_t own;
                int step;
                bool x;
            } facings[4] = {{0x1C, -1, false}, {0x1A, 1, true}, {0x1E, 1, false}, {0x18, -1, true}};
            int found = 0, none = 0, ended = 0;
            for (int n = 0; n < 20000; ++n)
            {
                CombatOracle::Machine m(chest_rom);
                const int count = 1 + static_cast<int>(random() % 14);
                SpriteList bodies(static_cast<std::size_t>(count) + 1);
                SpriteBody& player = bodies[0];
                Place(player, 0x110 + static_cast<int>(random() % 0x10), 0x110 + static_cast<int>(random() % 0x10), 2 + static_cast<int>(random() % 8),
                      static_cast<uint16_t>(random() % 0x40), static_cast<uint8_t>(1 + random() % 0x30));
                player.facing = static_cast<uint8_t>(random() & 0xC0);
                const auto& facing = facings[player.facing >> 6];
                for (int k = 1; k <= count; ++k)
                {
                    SpriteBody& b = bodies[static_cast<std::size_t>(k)];
                    const int size = 2 + static_cast<int>(random() % 10);
                    int x = 0x100 + static_cast<int>(random() % 0x40), y = 0x100 + static_cast<int>(random() % 0x40);
                    // Often with its near side at the probe's first, second or third step
                    if (random() % 3 != 0)
                    {
                        const auto edge = [&](uint32_t field) {
                            switch (field)
                            {
                            case 0x18: return static_cast<int>(player.box.x_start);
                            case 0x1A: return static_cast<int>(player.box.x_end);
                            case 0x1C: return static_cast<int>(player.box.y_start);
                            default: return static_cast<int>(player.box.y_end);
                            }
                        };
                        const int at = edge(facing.own) + facing.step * (1 + static_cast<int>(random() % 3));
                        // Its near side: x_start (or y_start) stepping up, x_end (y_end) stepping down
                        const int centre = facing.step > 0 ? at + size : at - size + 1;
                        (facing.x ? x : y) = centre;
                    }
                    const uint16_t z = static_cast<uint16_t>(random() % 0x60);
                    Place(b, x, y, size, random() % 16 == 0 ? static_cast<uint16_t>(random() % 2 ? 0x00FF : random()) : z,
                          static_cast<uint8_t>(1 + random() % 0x40));
                    b.graphic = random() % 3 == 0 ? static_cast<uint8_t>(random()) : rules.chest.graphic;
                    b.state_flags = random() % 4 == 0 ? static_cast<uint8_t>(random()) : 0;
                    b.facing = static_cast<uint8_t>(random() & 0xC0);
                }
                for (int k = 0; k <= count; ++k)
                {
                    LoadBody(m, k, bodies[static_cast<std::size_t>(k)], routines.heightmap);
                }
                m.SetWord(PLAYER + static_cast<uint32_t>(count + 1) * SPRITE, 0xFFFF);
                // Now and then the list ended at run time at one of them (UnlockDoor's $FFFF over its
                // X:Y): the scan stops before it
                if (count >= 2 && random() % 5 == 0)
                {
                    const int end = 1 + static_cast<int>(random() % static_cast<uint32_t>(count));
                    bodies[static_cast<std::size_t>(end)].list_end = true;
                    m.SetWord(PLAYER + static_cast<uint32_t>(end) * SPRITE, 0xFFFF);
                    ++ended;
                }
                const m68k::Cpu cpu = m.Run(routines.chest_scan);
                const int code = (cpu.d[6] & 0xFF) == 0xFF ? -1 : static_cast<int>((cpu.a[4] - PLAYER) / SPRITE);
                const int engine = PlayerActions::ChestInFront(bodies, rules);
                Expect(code == engine, name + ": CheckOpenChest's scan, " + std::to_string(count) + " sprites, facing " + Hex(player.facing) +
                                           " (trial " + std::to_string(n) + "): the code finds " + std::to_string(code) + ", the engine " +
                                           std::to_string(engine));
                (code >= 0 ? found : none) += 1;
            }
            std::cout << name << ": chests: " << found << " found in front, " << none << " none; " << ended
                      << " tables with the list ended at run time\n";
            Expect(found > 1000 && none > 1000, name + ": the chest scan wasn't tried both ways");
            Expect(ended > 1000, name + ": too few tables with the list ended at run time");
        }

        // The carry (_carryUpdate, playeractions.asm:65-240, from ProcessActionButton :7-18 each
        // frame): a liftable sprite in front picked up (CheckPickUpEntity), then frames of random
        // pads (A, C, with a direction or not, none), on the ground and in the air, through the grab,
        // the lift and the hold to a put-down in front (_placeCarriedFwd, refused by a sprite or a
        // floor in the way; on a platform that moves) or a throw (armed under FIX_COLL_2 only with
        // the headroom; aimed or dropped) to the carry's end, over random heightmaps and tables; the
        // engine's PlayerActions::Run on the same: each frame, g_CarryPhase, g_CarriedEntity,
        // Player_Action, the pad, the latch, g_ThrowBehaviour, the swing's frame, the player's head
        // (Player_HitBoxZEnd), the sounds, and each sprite's box, centre, cells, state, fall rate,
        // queued action, facing, speed, ground and floor height; and the behaviour words written
        // (the throw's release, a put-down on a moving platform) against PlayerActions::WordWrites,
        // which are then made on the engine's bodies as EntityBehaviours::SetWord makes them (a
        // thrown object isn't liftable until its word changes again)
        void Carry(const std::string& name, const AssetSource& assets)
        {
            const auto action_rules = std::make_shared<const ActionRules>(rules);
            constexpr uint32_t THROW_BEHAVIOUR = 0xFF12E0; // g_ThrowBehaviour
            constexpr uint32_t FLAGS = 0xFF1000;           // g_Flags
            constexpr uint16_t SND_FROM_D0 = 0xFFFF;       // SND_LoadFromD0: the sound in d0
            int grabbed = 0, put_down = 0, thrown = 0, refused_put = 0, ended = 0, words_written = 0;
            for (int n = 0; n < 3000; ++n)
            {
                CombatOracle::Machine m(pristine);
                // The sound trap's word, or with SND_LoadFromD0 d0's byte
                std::vector<uint16_t> code_sounds;
                m.intercept = [&](m68k::Cpu& cpu) {
                    if (m.Word(cpu.pc) != 0x4E40)
                    {
                        return false;
                    }
                    const uint16_t word = m.Word(cpu.pc + 2);
                    code_sounds.push_back(word == SND_FROM_D0 ? static_cast<uint16_t>(cpu.d[0] & 0xFF) : word);
                    cpu.pc += 4;
                    return true;
                };
                const int base = static_cast<int>(random() % 3);
                const std::vector<uint16_t> cells = Heightmap(m, base, n % 2 ? 1000000 : 12);
                Player player(assets.GetPhysicsRules(), assets.GetInputPlaybackRules());
                SpriteList& bodies = player.GetSprites();
                const int count = 1 + static_cast<int>(random() % 6);
                bodies.assign(static_cast<std::size_t>(count) + 1, SpriteBody{});
                SpriteBody& me = bodies[0];
                const uint16_t floor = static_cast<uint16_t>(base * 16 + 0x20);
                Place(me, 0x118 + static_cast<int>(random() % 0x10), 0x118 + static_cast<int>(random() % 0x10), 8, floor, 0x20);
                me.facing = static_cast<uint8_t>(random() & 0xC0);
                me.underneath = -1;
                const int way = me.facing >> 6;
                const int dx[4] = {0, 1, 0, -1}, dy[4] = {-1, 0, 1, 0};
                // The object: in front, its near side one step away, at the player's feet
                const int object_size = 4 + static_cast<int>(random() % 5);
                for (int k = 1; k <= count; ++k)
                {
                    SpriteBody& b = bodies[static_cast<std::size_t>(k)];
                    int x = me.centre_x + dx[way] * (8 + object_size + 1), y = me.centre_y + dy[way] * (8 + object_size + 1);
                    int size = object_size;
                    uint16_t z = floor;
                    if (k > 1)
                    {
                        // The others: somewhere near, often where a put-down or a throw would go
                        const int reach = static_cast<int>(random() % 4);
                        x = me.centre_x + dx[way] * (8 + 16 * reach) + static_cast<int>(random() % 24) - 12;
                        y = me.centre_y + dy[way] * (8 + 16 * reach) + static_cast<int>(random() % 24) - 12;
                        size = 2 + static_cast<int>(random() % 8);
                        z = static_cast<uint16_t>(floor + static_cast<int>(random() % 0x50) - 0x10);
                    }
                    Place(b, x, y, size, z, static_cast<uint8_t>(4 + random() % 0x1C));
                    b.ground = cells[static_cast<std::size_t>(b.cell_y) * (HEIGHTMAP_ROW / 2) + static_cast<std::size_t>(b.cell_x)];
                    b.floor_height = static_cast<uint8_t>((b.ground >> 8) << 4);
                    b.graphic = static_cast<uint8_t>(rules.chest.graphic + 1);
                    b.facing = static_cast<uint8_t>(random() & 0xC0);
                    b.speed = static_cast<uint8_t>(random());
                    b.fall_rate = static_cast<uint8_t>(random() & 0x1F);
                    b.behaviour_param = static_cast<uint16_t>((random() & 0xFF00) | (random() % 2 ? rules.carry_commands.item : 0x01));
                    b.interact = k == 1 ? SpriteBody::IF_LIFTABLE : 0;
                    b.action = static_cast<uint16_t>(random() % 3 == 0 ? (random() & 0x000F) : 0);
                }
                // On a platform now and then (another sprite under the player, walking or not)
                if (count > 1 && random() % 4 == 0)
                {
                    me.underneath = count;
                }
                for (int k = 0; k <= count; ++k)
                {
                    LoadBody(m, k, bodies[static_cast<std::size_t>(k)], routines.heightmap);
                }
                m.SetWord(PLAYER + static_cast<uint32_t>(count + 1) * SPRITE, 0xFFFF);
                auto state = std::make_shared<GameState>(state_rules, [](uint16_t) -> uint8_t { return 9; });
                if (random() % 4 == 0)
                {
                    state->flags.Set(rules.carry.silent_flag);
                    m.SetByte(FLAGS + rules.carry.silent_flag / 8,
                              static_cast<uint8_t>(m.Byte(FLAGS + rules.carry.silent_flag / 8) | 1 << (rules.carry.silent_flag % 8)));
                }
                PlayerActions actions(PlayerActions::Data{action_rules, nullptr, nullptr, nullptr, nullptr});
                PlayerActions::Room room;
                room.player = &player;
                room.bodies = &bodies;
                room.cells = Cells(cells);
                room.state = state.get();
                room.room = 1;
                room.chest_room = 1;
                room.log = [](const std::string&) {};
                player.SetHead(me.box.z_end);
                // Where the object is held: between frames the game's UpdateCarriedSpritePos puts a
                // carried sprite back over the player (a refused put-down keeps its step forward
                // until then); here, back where it started on both sides
                const SpriteBody held = bodies[1];
                const auto put_back = [&]() {
                    SpriteBody& b = bodies[1];
                    if (!(b.state_flags & SpriteBody::SF_CARRIED))
                    {
                        return;
                    }
                    b.centre_x = held.centre_x;
                    b.centre_y = held.centre_y;
                    b.cell_x = held.cell_x;
                    b.cell_y = held.cell_y;
                    b.box.x_start = held.box.x_start;
                    b.box.x_end = held.box.x_end;
                    b.box.y_start = held.box.y_start;
                    b.box.y_end = held.box.y_end;
                    const uint32_t at = PLAYER + SPRITE;
                    m.SetByte(at + 0x00, static_cast<uint8_t>(b.cell_x));
                    m.SetByte(at + 0x01, static_cast<uint8_t>(b.cell_y));
                    m.SetByte(at + 0x02, static_cast<uint8_t>(b.centre_x & 0x0F));
                    m.SetByte(at + 0x03, static_cast<uint8_t>(b.centre_y & 0x0F));
                    m.SetWord(at + 0x14, b.centre_x);
                    m.SetWord(at + 0x16, b.centre_y);
                    m.SetWord(at + 0x18, b.box.x_start);
                    m.SetWord(at + 0x1A, b.box.x_end);
                    m.SetWord(at + 0x1C, b.box.y_start);
                    m.SetWord(at + 0x1E, b.box.y_end);
                };
                bool was_carrying = false;
                for (int frame = 0; frame < 60; ++frame)
                {
                    // The frame's pad: A first, then at random; in the air now and then
                    uint8_t pad = 0x40;
                    if (frame > 0)
                    {
                        switch (random() % 6)
                        {
                        case 0: pad = 0x40; break;
                        case 1: pad = 0x20; break;
                        case 2: pad = static_cast<uint8_t>((random() % 2 ? 0x40 : 0x20) | 1 << (random() % 4)); break;
                        case 3: pad = static_cast<uint8_t>(1 << (random() % 4)); break;
                        default: pad = 0; break;
                        }
                    }
                    const uint16_t air = random() % 5 == 0 ? static_cast<uint16_t>(random() % 2 ? SpriteBody::ACT_FALL : SpriteBody::ACT_JUMP) : 0;
                    uint16_t& action = player.Action();
                    action = static_cast<uint16_t>((action & ~(SpriteBody::ACT_FALL | SpriteBody::ACT_JUMP)) | air);
                    m.SetWord(ACTION, action);
                    m.SetByte(PAD, pad);
                    Joypad& frame_pad = player.FramePad();
                    frame_pad = Joypad{};
                    frame_pad.a = pad & 0x40;
                    frame_pad.c = pad & 0x20;
                    frame_pad.up = pad & 0x01;
                    frame_pad.down = pad & 0x02;
                    frame_pad.left = pad & 0x04;
                    frame_pad.right = pad & 0x08;
                    code_sounds.clear();
                    std::vector<uint16_t> words_before;
                    for (int k = 0; k <= count; ++k)
                    {
                        words_before.push_back(m.Word(PLAYER + static_cast<uint32_t>(k) * SPRITE + 0x2A));
                    }
                    m.Run(routines.action_button);
                    actions.Run(room);
                    const std::string what = name + ": carry trial " + std::to_string(n) + " frame " + std::to_string(frame) + " (pad " +
                                             Hex(pad) + ", action " + Hex(m.Word(ACTION)) + ")";
                    const uint8_t phase = m.Byte(routines.carry_phase);
                    bool same = Expect(phase == actions.CarryPhase(), what + ": g_CarryPhase " + Hex(phase) + ", the engine's " +
                                                                          Hex(actions.CarryPhase()));
                    if (phase != 0)
                    {
                        const int code = m.Word(routines.carried_entity) / static_cast<int>(SPRITE);
                        same &= Expect(actions.Carried() == std::optional<int>(code), what + ": carries " + std::to_string(code));
                    }
                    same &= Expect(m.Word(ACTION) == player.Action(), what + ": Player_Action " + Hex(m.Word(ACTION)) + ", the engine's " +
                                                                          Hex(player.Action()));
                    same &= Expect(m.Byte(PAD) == PlayerActions::Bits(player.FramePad()),
                                   what + ": the pad " + Hex(m.Byte(PAD)) + ", the engine's " + Hex(PlayerActions::Bits(player.FramePad())));
                    same &= Expect(m.Byte(BUTTON_MASK) == actions.SwordButtonMask(), what + ": the latch");
                    same &= Expect(m.Word(THROW_BEHAVIOUR) == actions.ThrowBehaviour(),
                                   what + ": g_ThrowBehaviour " + Hex(m.Word(THROW_BEHAVIOUR)) + ", the engine's " + Hex(actions.ThrowBehaviour()));
                    same &= Expect(m.Byte(SWING_FRAME) == actions.SwingFrame(), what + ": the swing's frame");
                    std::vector<uint16_t> engine_sounds(actions.Sounds().begin(), actions.Sounds().end());
                    same &= Expect(code_sounds == engine_sounds, what + ": the sounds (" + std::to_string(code_sounds.size()) + ", the engine's " +
                                                                    std::to_string(engine_sounds.size()) + ")");
                    // The behaviour words written (BehavParam and BehavCmd: the throw's release, a
                    // put-down on a moving platform), each body's that changed, against the
                    // engine's writes (EntityBehaviours::SetWord's), which are then made as it makes
                    // them: the body's behaviour word
                    for (int k = 1; k <= count; ++k)
                    {
                        const uint16_t word = m.Word(PLAYER + static_cast<uint32_t>(k) * SPRITE + 0x2A);
                        std::optional<uint16_t> engine_word;
                        for (const auto& write : actions.WordWrites())
                        {
                            if (write.body == k)
                            {
                                engine_word = write.word;
                            }
                        }
                        const bool code_wrote = word != words_before[static_cast<std::size_t>(k)];
                        const bool engine_wrote = engine_word && *engine_word != words_before[static_cast<std::size_t>(k)];
                        same &= Expect(code_wrote == engine_wrote && (!code_wrote || *engine_word == word),
                                       what + ": slot " + std::to_string(k) + "'s behaviour word " + Hex(word) + ", the engine's " +
                                           (engine_word ? Hex(*engine_word) : std::string("none")));
                        if (engine_word)
                        {
                            bodies[static_cast<std::size_t>(k)].behaviour_param = *engine_word;
                        }
                        words_written += code_wrote;
                    }
                    for (int k = 0; k <= count && same; ++k)
                    {
                        const SpriteBody& b = bodies[static_cast<std::size_t>(k)];
                        const uint32_t at = PLAYER + static_cast<uint32_t>(k) * SPRITE;
                        const bool body_same =
                            m.Word(at + 0x12) == b.box.z && m.Word(at + 0x54) == b.box.z_end && m.Word(at + 0x18) == b.box.x_start &&
                            m.Word(at + 0x1A) == b.box.x_end && m.Word(at + 0x1C) == b.box.y_start && m.Word(at + 0x1E) == b.box.y_end &&
                            m.Word(at + 0x14) == b.centre_x && m.Word(at + 0x16) == b.centre_y &&
                            (k == 0 || (m.Byte(at) == static_cast<uint8_t>(b.cell_x) && m.Byte(at + 1) == static_cast<uint8_t>(b.cell_y))) &&
                            m.Byte(at + 0x08) == b.state_flags && m.Byte(at + 0x20) == b.fall_rate &&
                            (k == 0 || m.Word(at + 0x2C) == b.action) && (m.Byte(at + 0x04) & 0xC0) == b.facing && m.Byte(at + 0x09) == b.speed &&
                            m.Word(at + 0x22) == b.ground && m.Byte(at + 0x39) == b.floor_height;
                        same &= Expect(body_same, what + ": slot " + std::to_string(k) + ": the code's z " + Hex(m.Word(at + 0x12)) + "-" +
                                                      Hex(m.Word(at + 0x54)) + " x " + Hex(m.Word(at + 0x18)) + " y " + Hex(m.Word(at + 0x1C)) +
                                                      " state " + Hex(m.Byte(at + 0x08)) + " fall " + Hex(m.Byte(at + 0x20)) + " ground " +
                                                      Hex(m.Word(at + 0x22)) + ", the engine's " + Hex(b.box.z) + "-" + Hex(b.box.z_end) + " x " +
                                                      Hex(b.box.x_start) + " y " + Hex(b.box.y_start) + " state " + Hex(b.state_flags) + " fall " +
                                                      Hex(b.fall_rate) + " ground " + Hex(b.ground));
                    }
                    if (!same)
                    {
                        break;
                    }
                    // What happened: a grab, a put-down (its sound, or the phase past the hold on
                    // the ground), a throw's release, a put-down refused, the carry's end
                    if (phase == rules.carry.start && !was_carrying)
                    {
                        ++grabbed;
                    }
                    if (!engine_sounds.empty() && engine_sounds.back() == rules.carry.drop_sound && phase != 0)
                    {
                        ++put_down;
                    }
                    if (!engine_sounds.empty() && engine_sounds.back() == rules.carry.throw_sound)
                    {
                        ++thrown;
                    }
                    if (phase == rules.carry.hold && (pad & 0x60) && actions.SwordButtonMask() && !(m.Word(ACTION) & 0x30) &&
                        engine_sounds.empty())
                    {
                        ++refused_put;
                    }
                    if (was_carrying && phase == 0)
                    {
                        ++ended;
                    }
                    was_carrying = phase != 0;
                    put_back();
                }
            }
            std::cout << name << ": carry: " << grabbed << " grabs, " << put_down << " put down, " << refused_put << " put-downs refused or silent, "
                      << thrown << " thrown, " << ended << " ended, " << words_written << " behaviour words written\n";
            Expect(grabbed > 1000 && put_down > 100 && thrown > 100 && ended > 100 && words_written > 100, name + ": the carry wasn't tried every way");
        }

    private:
        static constexpr uint32_t SPRITE = 0x80; // SPRITE_SIZE
        std::vector<uint8_t> rom;
        std::vector<uint8_t> pristine; // Uncut
        Routines routines;
        const ActionRules& rules;
        std::shared_ptr<const GameStateRules> state_rules;
        std::mt19937_64 random;
    };
}

int main(int argc, char** argv)
{
    struct Input
    {
        std::filesystem::path archive;
        std::optional<std::filesystem::path> rom;
    };
    std::vector<Input> inputs;
    uint64_t seed = 0xAC7;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--seed" && i + 1 < argc)
        {
            seed = std::strtoull(argv[++i], nullptr, 0);
        }
        else if (arg == "--rom" && i + 1 < argc && !inputs.empty())
        {
            inputs.back().rom = argv[++i];
        }
        else
        {
            inputs.push_back({arg, std::nullopt});
        }
    }
    if (inputs.empty())
    {
        std::cerr << "usage: action_oracle_test [--seed N] ARCHIVE --rom ROM [ARCHIVE --rom ROM...]\n";
        return 2;
    }
    for (const Input& input : inputs)
    {
        const std::string name = input.archive.filename().string();
        if (!input.rom)
        {
            Expect(false, name + ": no --rom");
            continue;
        }
        try
        {
            const auto assets = ArchiveOverlay::Open(input.archive);
            if (!Expect(assets->GetActionRulesError().empty(), name + ": the action rules don't load: " + assets->GetActionRulesError()))
            {
                continue;
            }
            const std::vector<uint8_t> rom = CombatOracle::LoadRom(input.rom->string());
            std::string why;
            const auto routines = Find(rom, why);
            if (!Expect(routines.has_value(), name + ": " + why))
            {
                continue;
            }
            std::cout << name << ": CheckTalk at " << Hex(routines->check_talk) << ", IncrementSwordCharge at " << Hex(routines->increment)
                      << ", SwordSwing at " << Hex(routines->swing) << ", _swingAdvance at " << Hex(routines->advance) << ", g_HeightMap "
                      << Hex(routines->heightmap) << "\n";
            Comparer comparer(rom, *routines, *assets, seed ^ std::hash<std::string>{}(name));
            comparer.Signs(name);
            comparer.Charge(name);
            comparer.Swing(name);
            comparer.Advance(name);
            comparer.PickUp(name);
            comparer.Validate(name);
            comparer.Respawn(name, *assets);
            comparer.Chest(name);
            comparer.Carry(name, *assets);
        }
        catch (const std::exception& e)
        {
            Expect(false, name + ": " + e.what());
        }
    }
    std::cout << "action_oracle_test: " << g_checks << " checks, " << g_failures << " failed\n";
    return g_failures == 0 ? 0 : 1;
}
