// code_tables_read_test: liblandstalker's read of the values the game keeps in its code for warp
// pads, room music and equipment (RoomData::GetRoomEffects' nole_warp_pad, RoomData::GetRoomMusic,
// SpriteData::GetEquipmentRules), which the assets archive is written from, on the user's ROMs and
// disassembly:
// - each release's ROM gives the stock values (the same in all six), and the disassembly's entry
//   point for the release the same YAML;
// - a ROM whose code the read doesn't know (a changed byte in each place it checks) gives no
//   values, saying why;
// - the Apply*Yaml refuse what the code can't hold (and keys given twice), changing nothing;
// - unchanged data fits the ROM it came from and reads back the same; changed values are written
//   back into a copy of the ROM and read again the same;
// - changed values are written back into a copy of the disassembly's code, as constants where the
//   disassembly has them, and read again the same;
// - the warp pad's room operand in a copy of the disassembly's code is read whatever constant of
//   the disassembly's names it; one the library can't evaluate leaves the routine unrecognised,
//   and the archive's room effects (extract_assets' AssetExporter) are refused, naming it;
// - the exporter refuses, saying why, values liblandstalker reads but the engine can't use (a room
//   music track that is neither music nor a driver command, a room's music index past the table, a
//   colour list without the empty slot's item 0), which the engine would refuse on reading;
// - the room transitions (RoomTransitionLookup, which the rooms' flags.room_transitions carry, each
//   entry with its place in the table): each release's table, its 580 bytes, the same in the rooms'
//   lists merged by their places; CheckForRoomTransition and GetOriginalRoomNum recognised from the
//   ROM and the disassembly, and a ROM whose code differs (a byte of either routine, a lea not
//   reaching the table) or whose table has a flag bit past 7 refused, saying why; the rooms' YAML
//   imported back unchanged keeps the table; an edit of one room's list keeps the table's order
//   (the chain 59 to 60 to 61 still works), and one out of order, or whose orders aren't the places
//   the import gives its entries, is refused;
// - the state commands' code values (SpriteData::GetBehaviourCodeRules: EB_ActivateSwitch's sound;
//   RoomData::GetTileSwapRules: CheckTreeWarpFlags' gate flag and swap, and whether DoTileSwap clears
//   its block copy queue, FIX_TS_GLITCH: all but JP and the beta) the same from each ROM and
//   the disassembly; a changed gate flag read as it is; code the read doesn't know (the trap
//   replaced, the gate's btst replaced, a swap id that is no multiple of 8) gives no rules, saying
//   why; DoTileSwap's start patched to the other build's reads as that build (the code decides, not
//   the release), and in a copy of the US disassembly build.yaml's FIX_TS_GLITCH, else the entry
//   point's BUILDOPTS header, decides it, and with neither giving it, or the clear not under
//   if FIX_TS_GLITCH, there are no rules, the error naming FIX_TS_GLITCH.
//
// - the input playback's uses (SpriteData::GetInputPlaybackUses), read from the code that plays
//   and tests the table, the same from the ROM and the disassembly (and the same YAML), in each
//   release; with the code changed where the read doesn't know it (HandleFloorDoorNE's lock test
//   removed, the recoil's table read from elsewhere) there are no uses, saying why, and the export
//   refuses the file.
//
//   code_tables_read_test DISASSEMBLY_DIR
//
// DISASSEMBLY_DIR holds landstalker_<release>.bin and landstalker_<release>.asm for us, eur, de, fr,
// jp and beta (the disassembly's own builds). Nothing is written to it: the write-back into the
// disassembly works on a copy of its code, in the system's temporary directory, removed after.
// Exits 1 if a check fails.

#include "../collision/Check.h"

#include "../RoomTransitionLookup.h"
#include "AssetExporter.h"

#include <landstalker/3d_maps/RoomToYaml.h>
#include <landstalker/main/AsmUtils.h>
#include <landstalker/main/GameData.h>
#include <landstalker/main/Rom.h>
#include <landstalker/main/RomLabels.h>
#include <landstalker/main/RoomData.h>
#include <landstalker/main/SpriteData.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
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
    using Landstalker::RoomData;
    using Landstalker::SpriteData;
    using Music = RoomData::RoomMusic;
    using Equipment = SpriteData::EquipmentRules;
    namespace LR = Landstalker::RomLabels::Rooms;
    namespace LS = Landstalker::RomLabels::Sprites;
    namespace LG = Landstalker::RomLabels::Graphics;

    constexpr std::array<const char*, 6> RELEASES = {"us", "eur", "de", "fr", "jp", "beta"};

    // The stock values, the same in every release. HandleFloorWarpPad (floortypes.asm):
    // cmpi.w #ROOM_NOLE_WARP,(g_CurrentRoom).l and cmpi.b #SND_MusicTreeWarp,(g_BGM).l.
    constexpr uint16_t NOLE_WARP_ROOM = 0xAA;
    constexpr uint8_t TREE_WARP_TRACK = 0x1D;
    // LoadRoomMusic's RoomMusicLUT (mapload.asm)
    constexpr std::array<uint8_t, RoomData::ROOM_MUSIC_TRACKS> TRACKS = {
        0x25, 0x03, 0x13, 0x01, 0x02, 0x21, 0x23, 0x1D, 0x13, 0x26, 0x27, 0x0A, 0x14, 0x2B, 0x2A, 0x22, 0x15, 0x29, 0xFD, 0xFF};
    // UpdatePlayerDefence (inventorymenu.asm): subi.b #ITM_STEELBREAST,d0, and ArmourDefence
    // (damage.inc); UpdateEquipPal's SwordPalSwapIdx and ArmourPalSwapIdx (equipmentpaletteswap.asm)
    constexpr uint8_t FIRST_BREASTPLATE = 9;
    constexpr std::array<uint16_t, SpriteData::ARMOUR_DEFENCE_COUNT> ARMOUR_DEFENCE = {0x100, 0xE6, 0xCC, 0xB3, 0x80};
    constexpr std::array<uint8_t, SpriteData::EQUIP_PALETTE_ITEMS> SWORD_ITEMS = {0, 1, 3, 2, 4, 5};
    constexpr std::array<uint8_t, SpriteData::EQUIP_PALETTE_ITEMS> ARMOUR_ITEMS = {0, 9, 10, 11, 12, 0};

    // Opcode words the patches below put in place of the stock code
    constexpr uint16_t NOP = 0x4E71;

    std::string Name(const std::string& release, const std::string& what)
    {
        return release + ": " + what;
    }

    void CheckRoomValues(const RoomData& data, const std::string& release, const std::string& what)
    {
        const auto& effects = data.GetRoomEffects();
        CHECK_MSG(data.HasRoomEffectsCode(), Name(release, what + " has the room effects code"));
        CHECK_MSG(effects.nole_warp_pad && effects.nole_warp_pad->room == NOLE_WARP_ROOM, Name(release, what + ": Nole warp room"));
        const auto& music = data.GetRoomMusic();
        CHECK_MSG(music.has_value() && data.GetRoomMusicError().empty(), Name(release, what + " has room music (" + data.GetRoomMusicError() + ")"));
        if (music)
        {
            CHECK_MSG(music->tracks == TRACKS, Name(release, what + ": tracks"));
            CHECK_MSG(music->tree_warp_track == TREE_WARP_TRACK, Name(release, what + ": tree warp track"));
        }
    }

    void CheckEquipmentValues(const SpriteData& data, const std::string& release, const std::string& what)
    {
        const auto rules = data.GetEquipmentRules();
        CHECK_MSG(rules.has_value() && data.GetEquipmentRulesError().empty(),
                  Name(release, what + " has equipment rules (" + data.GetEquipmentRulesError() + ")"));
        if (!rules)
        {
            return;
        }
        CHECK_MSG(rules->first_breastplate == FIRST_BREASTPLATE, Name(release, what + ": first breastplate"));
        CHECK_MSG(rules->armour_defence == ARMOUR_DEFENCE, Name(release, what + ": armour defence"));
        CHECK_MSG(rules->sword_palette_items == SWORD_ITEMS, Name(release, what + ": sword palette items"));
        CHECK_MSG(rules->armour_palette_items == ARMOUR_ITEMS, Name(release, what + ": armour palette items"));
    }

    // The reads of a copy of rom with patch applied: what refused says of them
    void CheckRefused(const Rom& rom, const std::string& release, const std::string& what, const std::function<void(Rom&)>& patch,
                      const std::function<bool(const RoomData&, const SpriteData&)>& refused)
    {
        Rom patched(rom);
        patch(patched);
        const RoomData rooms(patched);
        const SpriteData sprites(patched);
        CHECK_MSG(refused(rooms, sprites), Name(release, what));
    }

    bool NoMusic(const RoomData& rooms, const SpriteData&)
    {
        return !rooms.GetRoomMusic().has_value() && !rooms.GetRoomMusicError().empty();
    }

    bool NoWarpPadCode(const RoomData& rooms, const SpriteData& sprites)
    {
        return NoMusic(rooms, sprites) && !rooms.HasRoomEffectsCode() && !rooms.GetRoomEffects().nole_warp_pad &&
               rooms.GetRoomEffects().palette_animation.has_value();
    }

    bool NoEquipment(const RoomData&, const SpriteData& sprites)
    {
        return !sprites.GetEquipmentRules().has_value() && !sprites.GetEquipmentRulesError().empty();
    }

    void CheckRomPatches(const Rom& rom, const std::string& release)
    {
        const uint32_t room = rom.get_address(LR::NOLE_WARP_ROOM_CHECK);
        const uint32_t track = rom.get_address(LR::TREE_WARP_TRACK_CHECK);
        const uint32_t load = rom.get_address(LR::ROOM_MUSIC_TABLE_LOAD);
        const uint32_t first = rom.get_address(LS::EQUIP_FIRST_BREASTPLATE);
        const uint32_t equip_pal = rom.get_address(LG::ARMOUR_PAL_SWAPS) - 10;
        const auto armour_items = rom.get_section(LS::EQUIP_ARMOUR_PAL_ITEMS_SECTION);
        // HandleFloorWarpPad: its room test's opcode, its branch sent elsewhere, and its track test's branch
        CheckRefused(rom, release, "a changed room test gives no warp pad code and no music",
                     [&](Rom& r) { r.write<uint16_t>(NOP, room - 2); }, NoWarpPadCode);
        CheckRefused(rom, release, "a room test not branching to the track test gives no warp pad code",
                     [&](Rom& r) { r.write<uint8_t>(static_cast<uint8_t>(r.read<uint8_t>(room + 7) + 2), room + 7); }, NoWarpPadCode);
        CheckRefused(rom, release, "a track test ending in bne.s gives no warp pad code",
                     [&](Rom& r) { r.write<uint8_t>(0x66, track + 6); }, NoWarpPadCode);
        CheckRefused(rom, release, "a track word over a byte gives no music", [&](Rom& r) { r.write<uint16_t>(0x011D, track); }, NoMusic);
        // LoadRoomMusic: the load indexed by d1, and the ext.w before it
        CheckRefused(rom, release, "a table load indexed by d1 gives no music", [&](Rom& r) { r.write<uint8_t>(0x10, load + 2); }, NoMusic);
        CheckRefused(rom, release, "a table load without ext.w gives no music", [&](Rom& r) { r.write<uint16_t>(NOP, load - 2); }, NoMusic);
        // UpdatePlayerDefence: six defences, and a table elsewhere
        CheckRefused(rom, release, "a defence count of 6 gives no equipment rules", [&](Rom& r) { r.write<uint16_t>(6, first + 6); }, NoEquipment);
        CheckRefused(rom, release, "a defence table elsewhere gives no equipment rules",
                     [&](Rom& r) { r.write<uint8_t>(static_cast<uint8_t>(r.read<uint8_t>(first + 17) + 2), first + 17); }, NoEquipment);
        // UpdateEquipPal: the armour list's lea, the scan routine, and the sword read from the
        // armour's slot
        CheckRefused(rom, release, "an armour list elsewhere gives no equipment rules",
                     [&](Rom& r) { r.write<uint16_t>(static_cast<uint16_t>(r.read<uint16_t>(equip_pal + 2) + 1), equip_pal + 2); }, NoEquipment);
        CheckRefused(rom, release, "a changed list scan gives no equipment rules", [&](Rom& r) { r.write<uint16_t>(NOP, equip_pal + 40); },
                     NoEquipment);
        CheckRefused(rom, release, "the sword read from the armour's slot gives no equipment rules",
                     [&](Rom& r) { r.write<uint32_t>(r.read<uint32_t>(equip_pal + 16), equip_pal + 32); }, NoEquipment);
        // ArmourPalSwapIdx's last entry selecting a sixth colour pair, which ArmourPalSwaps lacks
        CheckRefused(rom, release, "an armour list selecting a missing colour pair gives no equipment rules",
                     [&](Rom& r) { r.write<uint8_t>(13, armour_items.end - 1); }, NoEquipment);
    }

    // EB_ActivateSwitch's trap #0; dc.w SND_Switch (spritebehaviours.asm), and CheckTreeWarpFlags'
    // TestFlag FLAG_TREE_WARPS_OPEN and move.b #$08,d0 (mapflagchanges.asm, flags.inc): the swap
    // id 8 is trigger 0
    constexpr uint16_t SWITCH_SOUND = 0x6C;
    constexpr uint16_t TREE_WARPS_OPEN = 0x127;
    constexpr uint8_t TREE_WARP_TRIGGER = 0;

    void CheckStateCommandValues(const RoomData& rooms, const SpriteData& sprites, const std::string& release, const std::string& what)
    {
        const auto& code = sprites.GetBehaviourCodeRules();
        CHECK_MSG(code && code->switch_sound == SWITCH_SOUND && sprites.GetBehaviourCodeRulesError().empty(),
                  Name(release, what + ": switch sound (" + sprites.GetBehaviourCodeRulesError() + ")"));
        const auto& swaps = rooms.GetTileSwapRules();
        CHECK_MSG(swaps && swaps->tree_warp_gate_flag == TREE_WARPS_OPEN && swaps->tree_warp_trigger == TREE_WARP_TRIGGER &&
                      rooms.GetTileSwapRulesError().empty(),
                  Name(release, what + ": tree warp gate flag and swap (" + rooms.GetTileSwapRulesError() + ")"));
        // FIX_TS_GLITCH (build.yaml): DoTileSwap clears the block copy queue in all but the
        // Japanese release and the beta
        const bool clears = release != "jp" && release != "beta";
        CHECK_MSG(swaps && swaps->clears_pending_block_copies == clears,
                  Name(release, what + std::string(": DoTileSwap ") + (clears ? "clears" : "doesn't clear") + " the block copy queue"));
    }

    void CheckStateCommandPatches(const Rom& rom, const std::string& release)
    {
        const uint32_t activate = rom.get_section(LS::SWITCH_SOUND_CODE).begin;
        const uint32_t tree = rom.get_section(LR::TREE_WARP_SWAP_CODE).begin;
        const auto no_switch = [](const RoomData&, const SpriteData& sprites)
        { return !sprites.GetBehaviourCodeRules() && !sprites.GetBehaviourCodeRulesError().empty(); };
        const auto no_tree = [](const RoomData& rooms, const SpriteData&)
        { return !rooms.GetTileSwapRules() && !rooms.GetTileSwapRulesError().empty(); };
        // bsr.w EB_TurnSW, bsr.w RefreshSpriteFacing, trap #0 (+8), dc.w sound (+10), bra.w
        CheckRefused(rom, release, "EB_ActivateSwitch without its trap gives no switch sound",
                     [&](Rom& r) { r.write<uint16_t>(NOP, activate + 8); }, no_switch);
        CheckRefused(rom, release, "EB_ActivateSwitch ending in rts gives no switch sound",
                     [&](Rom& r) { r.write<uint16_t>(0x4E75, activate + 12); }, no_switch);
        // lea (+0), btst #bit,(abs).l (+4: its bit +6, its address +8) ... move.b #$08,d0 (+54)
        CheckRefused(rom, release, "CheckTreeWarpFlags without its gate's btst gives no tile swap rules",
                     [&](Rom& r) { r.write<uint16_t>(NOP, tree + 4); }, no_tree);
        CheckRefused(rom, release, "a tree warp swap id of 9 gives no tile swap rules",
                     [&](Rom& r) { r.write<uint16_t>(0x0009, tree + 56); }, no_tree);
        // DoTileSwap: move.b (+0) ... then clr.b (+10) or movem.w (+10)
        const uint32_t swap = rom.get_address(LR::DO_TILE_SWAP_CODE);
        CheckRefused(rom, release, "DoTileSwap without its queue save gives no tile swap rules",
                     [&](Rom& r) { r.write<uint16_t>(NOP, swap); }, no_tree);
        CheckRefused(rom, release, "DoTileSwap with neither build's next instruction gives no tile swap rules",
                     [&](Rom& r) { r.write<uint16_t>(NOP, swap + 10); }, no_tree);
        // The queue clear is the code's, not the release's: the other build's instructions at +10
        // (clr.b (g_PendingBlockCopies).l; movem.w d0,-(sp), or movem.w alone) read as that build
        {
            Rom other(rom);
            const bool clears = rom.read<uint16_t>(swap + 10) == 0x4239;
            if (clears)
            {
                other.write<uint16_t>(0x48A7, swap + 10);
                other.write<uint16_t>(0x8000, swap + 12);
            }
            else
            {
                const std::array<uint16_t, 5> clear_then_push = {0x4239, 0x00FF, 0x1128, 0x48A7, 0x8000};
                for (std::size_t i = 0; i < clear_then_push.size(); ++i)
                {
                    other.write<uint16_t>(clear_then_push[i], static_cast<uint32_t>(swap + 10 + 2 * i));
                }
            }
            const RoomData other_rooms(other);
            const auto& other_rules = other_rooms.GetTileSwapRules();
            CHECK_MSG(other_rules && other_rules->clears_pending_block_copies == !clears,
                      Name(release, std::string("DoTileSwap patched to the other build's start reads as ") +
                                        (clears ? "not clearing" : "clearing") + " the block copy queue (" +
                                        other_rooms.GetTileSwapRulesError() + ")"));
        }
        // The gate flag and the swap as the code has them, whatever they are
        Rom changed(rom);
        changed.write<uint16_t>(6, tree + 6);
        changed.write<uint16_t>(0x0018, tree + 56);
        const RoomData rooms(changed);
        const auto& rules = rooms.GetTileSwapRules();
        CHECK_MSG(rules && rules->tree_warp_gate_flag == TREE_WARPS_OPEN - 1 && rules->tree_warp_trigger == 2,
                  Name(release, "a changed gate flag and swap are read as the code has them (" + rooms.GetTileSwapRulesError() + ")"));
    }

    // The input playback's uses: the code's (the same in all six)
    void CheckInputPlaybackUses(const SpriteData& sprites, const std::string& release, const std::string& what)
    {
        const auto& uses = sprites.GetInputPlaybackUses();
        CHECK_MSG(uses.has_value() && sprites.GetInputPlaybackUsesError().empty(),
                  Name(release, what + ": the input playback's uses read (" + sprites.GetInputPlaybackUsesError() + ")"));
        if (!uses)
        {
            return;
        }
        const auto ways = [](const Landstalker::InputPlayback::Uses::Ways& w) { return std::array<std::size_t, 4>{w.ne, w.se, w.sw, w.nw}; };
        CHECK_MSG(ways(uses->doors) == (std::array<std::size_t, 4>{2, 0, 3, 1}) && uses->door_warp_timer == 2 &&
                      ways(uses->ice) == (std::array<std::size_t, 4>{54, 55, 56, 57}) &&
                      ways(uses->recoil) == (std::array<std::size_t, 4>{7, 5, 6, 4}) && uses->death == 8 &&
                      uses->enemy_stun.gola == 8 && uses->enemy_stun.stone_warrior == 8 && uses->lock == 9 && uses->rescue_lock == 9,
                  Name(release, what + ": the input playback's uses are the code's"));
        CHECK_MSG(sprites.GetInputPlaybackTable().sequences.size() == 61, Name(release, what + ": 61 input playback sequences"));
    }

    void CheckInputPlaybackPatches(const Rom& rom, const std::string& release)
    {
        const auto no_uses = [](const RoomData&, const SpriteData& sprites)
        { return !sprites.GetInputPlaybackUses() && !sprites.GetInputPlaybackUsesError().empty(); };
        // HandleFloorDoorNE: ... cmpi.w #$00FE,(g_ControllerPlayback).l (+26) ...
        const uint32_t ne = rom.get_section(LS::PLAYBACK_DOOR_NE_CODE).begin;
        CheckRefused(rom, release, "HandleFloorDoorNE without its lock test gives no input playback uses",
                     [&](Rom& r) { r.write<uint16_t>(NOP, ne + 26); }, no_uses);
        // ParalysisClearChance's move.b DamageRecoilCmd(pc,d1.w),d0 (+10: 103b 102a)
        const uint32_t recoil = rom.get_section(LS::PLAYBACK_RECOIL_CODE).begin;
        CheckRefused(rom, release, "the recoil read from elsewhere gives no input playback uses",
                     [&](Rom& r) { r.write<uint16_t>(0x102C, recoil + 12); }, no_uses);
    }

    template <class Data>
    void CheckApply(Data& data, const std::function<bool(Data&, const std::string&, std::string*)>& apply,
                    const std::function<std::string(const Data&)>& get, const std::string& yaml, bool accept, const std::string& what)
    {
        const std::string before = get(data);
        std::string error;
        const bool applied = apply(data, yaml, &error);
        CHECK_MSG(applied == accept, "us: " + what + (accept ? " is accepted" : " is refused") + (error.empty() ? "" : " (" + error + ")"));
        if (!applied)
        {
            CHECK_MSG(!error.empty() && get(data) == before, "us: " + what + " changes nothing and says why");
        }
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

    // RoomTransitionLookup as the rooms' lists give it: each room's GetTransitions, put at its
    // GetTransitionPositions (every place given once, and the same entry from each of its rooms)
    RoomTransitions MergedTransitions(const RoomData& data, bool& consistent)
    {
        std::map<std::size_t, RoomTransition> table;
        consistent = true;
        for (const auto& room : data.GetRoomlist())
        {
            const auto list = data.GetTransitions(room->index);
            const auto places = data.GetTransitionPositions(room->index);
            consistent = consistent && list.size() == places.size();
            for (std::size_t i = 0; i < list.size() && i < places.size(); ++i)
            {
                const RoomTransition entry{list[i].src_rm, list[i].dst_rm, list[i].flag};
                const auto [at, added] = table.emplace(places[i], entry);
                consistent = consistent && at->second == entry && (i == 0 || places[i] > places[i - 1]);
            }
        }
        RoomTransitions out;
        for (const auto& [place, entry] : table)
        {
            consistent = consistent && place == out.size();
            out.push_back(entry);
        }
        return out;
    }

    // The table's bytes as the game reads them (roomwarps.asm:286-338)
    std::vector<uint8_t> TransitionBytes(const RoomTransitions& table)
    {
        std::vector<uint8_t> bytes;
        for (const RoomTransition& entry : table)
        {
            for (const int value : {entry.room >> 8, entry.room & 0xFF, entry.variant >> 8, entry.variant & 0xFF, entry.flag >> 3, entry.flag & 7})
            {
                bytes.push_back(static_cast<uint8_t>(value));
            }
        }
        bytes.insert(bytes.end(), {0xFF, 0xFF, 0xFF, 0xFF});
        return bytes;
    }

    void CheckRoomTransitions(const Rom& rom, const RoomData& rooms_rom, const RoomData& rooms_asm, const std::string& release)
    {
        CHECK_MSG(rooms_rom.GetRoomTransitionsError().empty(), Name(release, "the ROM's room transition code is known (" +
                                                                    rooms_rom.GetRoomTransitionsError() + ")"));
        CHECK_MSG(rooms_asm.GetRoomTransitionsError().empty(), Name(release, "the disassembly's room transition code is known (" +
                                                                    rooms_asm.GetRoomTransitionsError() + ")"));
        const auto section = rom.get_section(LR::ROOM_TRANSITIONS);
        const auto bytes = rom.read_array<uint8_t>(section.begin, section.size());
        CHECK_MSG(bytes.size() == 580 && bytes == TransitionBytes(ROOM_TRANSITION_LOOKUP), Name(release, "the ROM's RoomTransitionLookup"));
        for (const auto* data : {&rooms_rom, &rooms_asm})
        {
            bool consistent = false;
            CHECK_MSG(MergedTransitions(*data, consistent) == ROOM_TRANSITION_LOOKUP && consistent,
                      Name(release, std::string(data == &rooms_rom ? "the ROM's" : "the disassembly's") +
                                        " rooms' lists, merged by their places, are the table"));
        }
        // Code the engine's StoryRoom and OriginalRoom don't mean: refused, saying which
        const uint32_t check = rom.get_section(LR::ROOM_TRANSITION_CHECK_CODE).begin;
        const uint32_t original = rom.get_section(LR::ROOM_TRANSITION_ORIGINAL_CODE).begin;
        const auto refused = [&](const std::string& what, const std::function<void(Rom&)>& patch, const std::string& says)
        {
            Rom patched(rom);
            patch(patched);
            const RoomData data(patched);
            const std::string& error = data.GetRoomTransitionsError();
            CHECK_MSG(error.find(says) != std::string::npos, Name(release, what + " is refused (\"" + error + "\")"));
        };
        refused("CheckForRoomTransition's beq.s made bra.s", [&](Rom& r) { r.write<uint8_t>(0x60, check + 0x24); }, "CheckForRoomTransition");
        refused("CheckForRoomTransition's btst bit from d3", [&](Rom& r) { r.write<uint8_t>(0x07, check + 0x20); }, "CheckForRoomTransition");
        refused("GetOriginalRoomNum's move.w (a0),d3 made d4", [&](Rom& r) { r.write<uint16_t>(0x3810, original + 0x1A); }, "GetOriginalRoomNum");
        refused("CheckForRoomTransition's lea past the table",
                [&](Rom& r) { r.write<uint16_t>(static_cast<uint16_t>(r.read<uint16_t>(check + 6) + 6), check + 6); }, "reads a table at");
        refused("a flag bit of 8", [&](Rom& r) { r.write<uint8_t>(8, section.begin + 5); }, "bit past 7");
        // A table moved but read by both routines is fine: liblandstalker writes both displacements
        // (RomPrepareInjectWarpData). Unchanged, the code fits and reads back the same.
    }

    // The rooms' YAML (RoomToYaml) round trip on the ROM's data: imported back unchanged, the
    // table is kept; an edit of one room's list keeps it in place
    void CheckRoomTransitionYaml(const Rom& rom)
    {
        const auto gd = std::make_shared<Landstalker::GameData>(rom);
        const auto rd = gd->GetRoomData();
        const auto table_now = [&] { bool consistent = false; return MergedTransitions(*rd, consistent); };
        const auto yaml = [&](uint16_t room)
        {
            YAML::Emitter out;
            Landstalker::RoomToYaml::EmitYaml(out, *rd->GetRoom(room), gd);
            return std::string(out.c_str());
        };
        const auto import = [&](const std::string& text, uint16_t room)
        {
            return Landstalker::RoomToYaml::ImportFromYamlText(text, Landstalker::RoomToYaml::RoomKey{room}, gd);
        };
        const std::string room59 = yaml(59);
        CHECK_MSG(room59.find("{flag: 145, on_flag_set: true, destination: Room059, order: 9}") == std::string::npos &&
                      room59.find("{flag: 145, on_flag_set: true, destination: Room060, order: 9}") != std::string::npos,
                  "us: Room059's YAML gives its first entry's place in the table (" + room59.substr(room59.find("room_transitions")).substr(0, 300) + ")");
        for (const auto& room : rd->GetRoomlist())
        {
            CHECK_MSG(import(yaml(room->index), room->index), "us: " + room->name + "'s YAML imports");
        }
        CHECK_MSG(table_now() == ROOM_TRANSITION_LOOKUP, "us: every room's YAML imported back keeps the table");
        // The chests: the room's chests list is the one source. An entity's chest_contents is a copy of
        // its entry, refused when it differs; the index and contents the game finds are the engine's
        // to derive, not written
        {
            const std::string room712 = yaml(712);
            CHECK_MSG(room712.find("chest_contents: 63") != std::string::npos && room712.find("chest_index") == std::string::npos &&
                          room712.find("chest_found") == std::string::npos,
                      "us: Room712's chest has its list's entry, and no derived keys");
            std::string differs = room712;
            if (differs.find("chest_contents: 63") != std::string::npos)
            {
                differs.replace(differs.find("chest_contents: 63"), 18, "chest_contents: 64");
            }
            const auto chests_before = rd->GetChestsForRoom(712);
            bool imported = false;
            std::string error;
            try
            {
                imported = import(differs, 712);
            }
            catch (const std::exception& e)
            {
                error = e.what();
            }
            CHECK_MSG(!imported && error.find("chest_contents") != std::string::npos && rd->GetChestsForRoom(712) == chests_before,
                      "us: a chest_contents that isn't the chests list's entry is refused (" + error + ")");
            CHECK_MSG(import(room712, 712) && rd->GetChestsForRoom(712) == chests_before, "us: Room712's YAML imports, keeping its list");
        }
        // A room has no shop block (a ShopScript record is dialogue/shops.yaml's alone): RoomToYaml
        // writes none, and a room given one is refused rather than the block dropped
        {
            const std::string room41 = yaml(41);
            CHECK_MSG(room41.find("  shop:") == std::string::npos, "us: Room041's YAML has no shop block");
            CHECK_MSG(import(room41, 41), "us: Room041's YAML imports");
            const auto at = room41.find("  is_shop: false\n");
            CHECK_MSG(at != std::string::npos, "us: Room041's YAML has is_shop");
            bool imported = false;
            std::string error;
            try
            {
                imported = import(std::string(room41).insert(at, "  shop: {price_modifier: 0x10}\n"), 41);
            }
            catch (const std::exception& e)
            {
                error = e.what();
            }
            CHECK_MSG(!imported && error.find("dialogue/shops.yaml") != std::string::npos, "us: a room's shop block is refused (" + error + ")");
        }
        // Room 59's entry 59 to 62 on flag 261 changed to 262: in place, so 59 still goes to 60 on 145
        // and on to 61 on 191 (UpdateTransitionsForRoom used to move 59's entries to the end, after
        // 60 to 61, breaking the chain)
        const std::string from = "{flag: 261, on_flag_set: true, destination: Room062, order: 42}";
        std::string edited = room59;
        CHECK_MSG(edited.find(from) != std::string::npos, "us: Room059 has its entry to Room062");
        edited.replace(edited.find(from), from.size(), "{flag: 262, on_flag_set: true, destination: Room062, order: 42}");
        CHECK_MSG(import(edited, 59), "us: Room059's edited YAML imports");
        RoomTransitions expected = ROOM_TRANSITION_LOOKUP;
        expected[42].flag = 262;
        CHECK_MSG(table_now() == expected, "us: the edit is in place");
        const auto story = [](const RoomTransitions& table, std::initializer_list<uint16_t> flags)
        {
            return StoryRoom(table, 59, [&](uint16_t flag) { return std::find(flags.begin(), flags.end(), flag) != flags.end(); });
        };
        CHECK_MSG(story(table_now(), {145, 191}) == 61 && story(table_now(), {145}) == 60 && story(table_now(), {262}) == 62 &&
                      story(table_now(), {261}) == 59 && story(table_now(), {145, 191, 261}) == 62,
                  "us: the chain from Room059 still works after its edit");
        // A list out of the table's order is refused
        std::string swapped = yaml(55);
        const auto first = swapped.find("order: 26}");
        CHECK_MSG(first != std::string::npos, "us: Room055 lists order 26");
        if (first != std::string::npos)
        {
            swapped.replace(first, 10, "order: 99}");
            const RoomTransitions before = table_now();
            bool imported = false;
            try
            {
                imported = import(swapped, 55);
            }
            catch (const std::exception&)
            {
            }
            CHECK_MSG(!imported && table_now() == before, "us: a list whose orders aren't ascending is refused, changing nothing");
        }
        // Each order must be the place the import (in place, a new entry at the end) gives its entry,
        // as the engine merges the lists by order: Room057's list is 56 to 57 (27), 55 to 57 (28),
        // 57 to 58 (29)
        const auto refused = [&](const std::string& text, uint16_t room, const std::string& what)
        {
            const RoomTransitions before = table_now();
            bool imported = false;
            std::string error;
            try
            {
                imported = import(text, room);
            }
            catch (const std::exception& e)
            {
                error = e.what();
            }
            CHECK_MSG(!imported && table_now() == before, "us: " + what + " is refused, changing nothing (" + error + ")");
        };
        const auto replaced = [](std::string text, const std::string& from, const std::string& to)
        {
            const auto at = text.find(from);
            CHECK_MSG(at != std::string::npos, "us: the YAML has \"" + from + "\"");
            return at == std::string::npos ? text : text.replace(at, from.size(), to);
        };
        const std::string room57 = yaml(57);
        const std::string e56 = "{flag: 191, on_flag_set: false, destination: Room056, order: 27}";
        const std::string e55 = "{flag: 191, on_flag_set: false, destination: Room055, order: 28}";
        const std::string e58 = "{flag: 261, on_flag_set: true, destination: Room058, order: 29}";
        refused(replaced(room57, e58, "{flag: 261, on_flag_set: true, destination: Room058, order: 30}"), 57,
                "an order past the place its entry keeps (29)");
        // 57 to 58 put first, given 27, and the others after it: placed so, the orders are their places
        std::string first57 = replaced(room57, e56, "{flag: 261, on_flag_set: true, destination: Room058, order: 27}");
        first57 = replaced(first57, e55, "{flag: 191, on_flag_set: false, destination: Room056, order: 28}");
        first57 = replaced(first57, e58, "{flag: 191, on_flag_set: false, destination: Room055, order: 29}");
        const RoomTransitions before_first = table_now();
        CHECK_MSG(import(first57, 57), "us: Room057's entries reordered in their places, orders to match, import");
        RoomTransitions reordered = before_first;
        reordered[27] = before_first[29];
        reordered[28] = before_first[27];
        reordered[29] = before_first[28];
        CHECK_MSG(table_now() == reordered, "us: in those places");
        CHECK_MSG(import(room57, 57) && table_now() == before_first, "us: and back");
        // A new entry goes at the end: its order the table's length
        const std::string room0 = yaml(0);
        const std::string none = "room_transitions:\n      []";
        const std::string self = "room_transitions:\n      - {flag: 1, on_flag_set: true, destination: Room000, order: ";
        refused(replaced(room0, none, self + "97}"), 0, "a new entry's order past the table's end");
        CHECK_MSG(import(replaced(room0, none, self + std::to_string(before_first.size()) + "}"), 0) &&
                      table_now().size() == before_first.size() + 1 && table_now().back() == (RoomTransition{0, 0, 1}),
                  "us: a new entry at the end imports, there");
        CHECK_MSG(import(room0, 0) && table_now() == before_first, "us: and goes again");
    }

    void CheckRoomYaml(const Rom& rom)
    {
        RoomData data(rom);
        const std::string nole = data.GetRoomlist().at(NOLE_WARP_ROOM)->name;
        const std::string other = data.GetRoomlist().at(1)->name;
        const std::function<bool(RoomData&, const std::string&, std::string*)> apply_effects =
            [](RoomData& d, const std::string& y, std::string* e) { return d.ApplyRoomEffectsYaml(y, e); };
        const std::function<std::string(const RoomData&)> effects = [](const RoomData& d) { return d.GetRoomEffectsYaml(); };
        const std::function<bool(RoomData&, const std::string&, std::string*)> apply_music =
            [](RoomData& d, const std::string& y, std::string* e) { return d.ApplyRoomMusicYaml(y, e); };
        const std::function<std::string(const RoomData&)> music = [](const RoomData& d) { return d.GetRoomMusicYaml(); };

        const std::string base_effects = effects(data);
        CHECK_MSG(base_effects.find(nole + ":\n  warp_pad: nole_warp") != std::string::npos, "us: the room effects YAML gives the Nole warp room");
        CheckApply(data, apply_effects, effects, base_effects, true, "its own room effects YAML");
        CheckApply(data, apply_effects, effects, Replace(base_effects, "warp_pad: nole_warp", "warp_pad: tree_warp"), false,
                   "a warp pad other than nole_warp");
        CheckApply(data, apply_effects, effects, base_effects + other + ":\n  warp_pad: nole_warp\n", false, "two Nole warp rooms");
        CheckApply(data, apply_effects, effects, Replace(base_effects, "warp_pad: nole_warp", "warp_pad: nole_warp\n  warp_pad: nole_warp"),
                   false, "the warp pad given twice");

        const std::string base_music = music(data);
        const std::string tracks = "[0x25, 0x03, 0x13, 0x01, 0x02, 0x21, 0x23, 0x1D, 0x13, 0x26, 0x27, 0x0A, 0x14, 0x2B, 0x2A, 0x22, 0x15, 0x29, 0xFD, 0xFF]";
        CHECK_MSG(base_music.find("tracks: " + tracks) != std::string::npos && base_music.find("tree_warp_track: 0x1D") != std::string::npos,
                  "us: the room music YAML gives the tracks and the tree warp track (" + base_music + ")");
        CheckApply(data, apply_music, music, base_music, true, "its own room music YAML");
        CheckApply(data, apply_music, music, Replace(base_music, "0xFD, 0xFF]", "0xFD]"), false, "19 tracks");
        CheckApply(data, apply_music, music, Replace(base_music, "0xFD, 0xFF]", "0xFD, 0x100]"), false, "a track of 256");
        CheckApply(data, apply_music, music, Replace(base_music, "tree_warp_track: 0x1D", "tree_warp_track: -1"), false, "a tree warp track of -1");
        CheckApply(data, apply_music, music, base_music + "tree_warp_track: 0x1E\n", false, "the tree warp track given twice");
        CheckApply(data, apply_music, music, base_music + "extra: 1\n", false, "an unknown key");
        CheckApply(data, apply_music, music, "tracks: " + tracks + "\n", false, "a missing tree warp track");
        CheckApply(data, apply_music, music, "{}", false, "no music (the code always plays it)");
        CheckApply(data, apply_music, music, "tracks: [\n", false, "malformed YAML");

        // Changed values: written back into a copy of the ROM, which reads them again the same
        CheckApply(data, apply_music, music,
                   Replace(Replace(base_music, "[0x25, 0x03", "[0x26, 0x04"), "tree_warp_track: 0x1D", "tree_warp_track: 0x21"), true,
                   "changed tracks and tree warp track");
        CheckApply(data, apply_effects, effects, Replace(base_effects, nole + ":\n  warp_pad", other + ":\n  warp_pad"), true,
                   "the Nole warp in another room");
        Rom copy(rom);
        data.RefreshPendingWrites(copy);
        CHECK_MSG(data.WillFitInRom(copy), "us: changed room data fits the ROM");
        data.InjectIntoRom(copy);
        const RoomData reread(copy);
        CHECK_MSG(reread.GetRoomMusic() == data.GetRoomMusic() && reread.GetRoomMusic()->tracks[1] == 0x04 &&
                      reread.GetRoomMusic()->tree_warp_track == 0x21,
                  "us: the changed music reads back the same");
        CHECK_MSG(reread.GetRoomEffects() == data.GetRoomEffects() && reread.GetRoomEffects().nole_warp_pad->room == 1,
                  "us: the moved Nole warp reads back the same");

        // Switched off: the routine tests a room that never occurs, and is still recognised
        RoomData off(rom);
        auto no_nole = off.GetRoomEffects();
        no_nole.nole_warp_pad.reset();
        CHECK_MSG(off.SetRoomEffects(no_nole), "us: the Nole warp can be switched off");
        Rom off_copy(rom);
        off.RefreshPendingWrites(off_copy);
        off.InjectIntoRom(off_copy);
        CHECK_MSG(off_copy.read<uint16_t>(off_copy.get_address(LR::NOLE_WARP_ROOM_CHECK)) == 0xFFFF, "us: a switched off Nole warp tests room $FFFF");
        const RoomData off_reread(off_copy);
        CHECK_MSG(off_reread.HasRoomEffectsCode() && !off_reread.GetRoomEffects().nole_warp_pad, "us: the switched off Nole warp reads back off");
    }

    void CheckEquipmentYaml(const Rom& rom)
    {
        SpriteData data(rom);
        const std::function<bool(SpriteData&, const std::string&, std::string*)> apply =
            [](SpriteData& d, const std::string& y, std::string* e) { return d.ApplyEquipmentRulesYaml(y, e); };
        const std::function<std::string(const SpriteData&)> get = [](const SpriteData& d) { return d.GetEquipmentRulesYaml(); };
        const std::string base = get(data);
        const std::string items = "{9: 0xE6, 10: 0xCC, 11: 0xB3, 12: 0x80}";
        const std::string swords = "sword_palette_items: [0, 1, 3, 2, 4, 5]";
        const std::string armours = "armour_palette_items: [0, 9, 10, 11, 12, 0]";
        CHECK_MSG(base.find("default: 0x100") != std::string::npos && base.find("items: " + items) != std::string::npos &&
                      base.find(swords) != std::string::npos && base.find(armours) != std::string::npos,
                  "us: the equipment YAML gives the stock rules (" + base + ")");
        CheckApply(data, apply, get, base, true, "its own equipment YAML");
        CheckApply(data, apply, get, Replace(base, items, "{9: 0xE6, 10: 0xCC, 11: 0xB3, 13: 0x80}"), false, "breastplates that aren't consecutive");
        CheckApply(data, apply, get, Replace(base, items, "{9: 0xE6, 10: 0xCC, 11: 0xB3}"), false, "three breastplates");
        CheckApply(data, apply, get, Replace(base, items, "{9: 0xE6, 10: 0xCC, 11: 0xB3, 11: 0x80}"), false, "a breastplate given twice");
        CheckApply(data, apply, get, Replace(base, items, "{61: 0xE6, 62: 0xCC, 63: 0xB3, 64: 0x80}"), false, "a breastplate past the items");
        CheckApply(data, apply, get, Replace(base, "default: 0x100", "default: 0x10000"), false, "a defence over a word");
        CheckApply(data, apply, get, Replace(base, swords, "sword_palette_items: [0, 1, 3, 2, 4, 64]"), false, "a sword list entry past the items");
        CheckApply(data, apply, get, Replace(base, swords, "sword_palette_items: [0, 1, 3, 2, 4]"), false, "a sword list of 5");
        CheckApply(data, apply, get, Replace(base, armours, "armour_palette_items: [0, 9, 10, 11, 12, 13]"), false,
                   "an armour list selecting a sixth colour pair, which its palette lacks");
        CheckApply(data, apply, get, Replace(base, armours, "armour_palette_items: [0, 9, 10, 11, 12, 9]"), true,
                   "an armour list's last entry repeating an item (never selected)");
        CheckApply(data, apply, get, base + "extra: 1\n", false, "an unknown key");
        CheckApply(data, apply, get, base + swords + "\n", false, "the sword list given twice");
        CheckApply(data, apply, get, "{}", false, "no rules (the code always applies them)");

        // Changed rules: written back into a copy of the ROM, which reads them again the same
        std::string changed = Replace(base, items, "{8: 0xF0, 9: 0xE0, 10: 0xD0, 11: 0xC0}");
        changed = Replace(changed, "default: 0x100", "default: 0x0FF");
        changed = Replace(changed, swords, "sword_palette_items: [0, 2, 1, 3, 4, 5]");
        changed = Replace(changed, armours, "armour_palette_items: [0, 8, 9, 10, 11, 0]");
        CheckApply(data, apply, get, changed, true, "changed breastplates, defences and palette items");
        CHECK_MSG(data.GetDamageConstant("STEEL_BREAST_DEFENCE") == 0xF0 && data.GetDamageConstant("LEATHER_BREAST_DEFENCE") == 0xFF,
                  "us: the defences are the damage constants");
        Rom copy(rom);
        data.RefreshPendingWrites(copy);
        CHECK_MSG(data.WillFitInRom(copy), "us: changed equipment rules fit the ROM");
        data.InjectIntoRom(copy);
        const SpriteData reread(copy);
        CHECK_MSG(reread.GetEquipmentRules() == data.GetEquipmentRules() && reread.GetEquipmentRules()->first_breastplate == 8,
                  "us: the changed equipment rules read back the same");
        CHECK_MSG(reread.GetPhysicsRulesYaml() == SpriteData(rom).GetPhysicsRulesYaml(), "us: the physics rules are kept");
    }

    // Unchanged data fits the ROM it came from, and writing it back changes none of it
    void CheckUnchangedFits(const Rom& rom, const std::string& release)
    {
        RoomData rooms(rom);
        SpriteData sprites(rom);
        Rom copy(rom);
        rooms.RefreshPendingWrites(copy);
        sprites.RefreshPendingWrites(copy);
        CHECK_MSG(rooms.WillFitInRom(copy) && sprites.WillFitInRom(copy), Name(release, "unchanged data fits its ROM"));
        rooms.InjectIntoRom(copy);
        sprites.InjectIntoRom(copy);
        const RoomData rooms_again(copy);
        const SpriteData sprites_again(copy);
        CHECK_MSG(rooms_again.GetRoomEffectsYaml() == rooms.GetRoomEffectsYaml() && rooms_again.GetRoomMusicYaml() == rooms.GetRoomMusicYaml() &&
                      sprites_again.GetEquipmentRulesYaml() == sprites.GetEquipmentRulesYaml(),
                  Name(release, "unchanged values read back the same"));
        for (const auto& label : {LR::ROOM_MUSIC_TABLE_SECTION, LS::EQUIP_SWORD_PAL_ITEMS_SECTION, LS::EQUIP_ARMOUR_PAL_ITEMS_SECTION})
        {
            const auto section = rom.get_section(label);
            CHECK_MSG(copy.read_array<uint8_t>(section.begin, section.size()) == rom.read_array<uint8_t>(section.begin, section.size()),
                      Name(release, label + " is unchanged"));
        }
    }

    std::string ReadText(const std::filesystem::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    }

    // The disassembly's sources for one release, in a temporary directory removed when done
    class DisassemblyCopy
    {
    public:
        DisassemblyCopy(const std::filesystem::path& dir, const std::string& stem)
            : root(std::filesystem::temp_directory_path() / ("code_tables_read_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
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

    // HandleFloorWarpPad's room operand (floortypes.asm) in a copy of the disassembly, written as
    // operand, with define added to the release's defines (if not empty): the Nole warp room it
    // gives, or none if the routine isn't recognised
    std::optional<uint16_t> ReadWarpRoom(const std::filesystem::path& dir, const std::string& operand, const std::string& define,
                                         bool check_export)
    {
        const DisassemblyCopy copy(dir, "landstalker_us");
        const auto code = copy.root / LR::WARP_PAD_CODE_FILE;
        const std::string stock = "cmpi.w\t#ROOM_NOLE_WARP,(g_CurrentRoom).l";
        std::string text = ReadText(code);
        const auto at = text.find(stock);
        CHECK_MSG(at != std::string::npos, "us asm: the warp pad's room test is " + stock);
        if (at == std::string::npos)
        {
            return std::nullopt;
        }
        text.replace(at, stock.size(), "cmpi.w\t#" + operand + ",(g_CurrentRoom).l");
        std::ofstream(code, std::ios::binary) << text;
        if (!define.empty())
        {
            std::ofstream(copy.root / "code/include/landstalker_us.inc", std::ios::binary | std::ios::app) << define << "\n";
        }
        const auto asm_file = copy.root / "landstalker_us.asm";
        const RoomData rooms(asm_file);
        const auto unrecognised = rooms.GetUnrecognisedRoomEffectsRoutines();
        CHECK_MSG(rooms.HasRoomEffectsCode() == unrecognised.empty(), "us asm (" + operand + "): the routines not recognised are listed");
        if (check_export)
        {
            const AssetExporter exporter(asm_file);
            std::string error;
            bool written = false;
            try
            {
                exporter.Produce("rooms/room_effects.yaml", [&](const std::string& path, const std::vector<uint8_t>&) {
                    written = written || path == "rooms/room_effects.yaml";
                });
            }
            catch (const std::runtime_error& e)
            {
                error = e.what();
            }
            CHECK_MSG(written == rooms.HasRoomEffectsCode(), "us asm (" + operand + "): the room effects are exported only if read");
            CHECK_MSG(rooms.HasRoomEffectsCode() || error.find(LR::WARP_PAD_ROUTINE) != std::string::npos,
                      "us asm (" + operand + "): the export says which routine isn't known (" + error + ")");
        }
        if (!rooms.HasRoomEffectsCode())
        {
            CHECK_MSG(unrecognised == std::vector<std::string>{LR::WARP_PAD_ROUTINE}, "us asm (" + operand + "): only the warp pad's routine isn't known");
            CHECK_MSG(!rooms.GetRoomEffects().nole_warp_pad, "us asm (" + operand + "): no Nole warp room");
            return std::nullopt;
        }
        CHECK_MSG(rooms.GetRoomEffects().nole_warp_pad.has_value(), "us asm (" + operand + "): a Nole warp room");
        return rooms.GetRoomEffects().nole_warp_pad ? std::optional<uint16_t>(rooms.GetRoomEffects().nole_warp_pad->room) : std::nullopt;
    }

    // DoTileSwap's queue clear in a copy of the US disassembly: the build's FIX_TS_GLITCH decides it
    // (build.yaml's, else the entry point's ;; BUILDOPTS header), and an entry point neither of them
    // gives it for, or a DoTileSwap without the clear under if FIX_TS_GLITCH, has no tile swap rules
    void CheckAsmTileSwapBuildOption(const std::filesystem::path& dir)
    {
        namespace fs = std::filesystem;
        const auto clears = [](const fs::path& asm_file) -> std::optional<bool>
        {
            const RoomData rooms(asm_file);
            const auto& rules = rooms.GetTileSwapRules();
            CHECK_MSG(rules.has_value() != !rooms.GetTileSwapRulesError().empty(), "us asm: tile swap rules or an error, not both");
            if (!rules)
            {
                CHECK_MSG(rooms.GetTileSwapRulesError().find(LR::TS_GLITCH_FIX) != std::string::npos,
                          "us asm: the tile swap rules' error names " + LR::TS_GLITCH_FIX + " (" + rooms.GetTileSwapRulesError() + ")");
                return std::nullopt;
            }
            return rules->clears_pending_block_copies;
        };
        const std::string stem = "landstalker_us";
        {
            const DisassemblyCopy copy(dir, stem);
            CHECK_MSG(clears(copy.root / (stem + ".asm")) == true, "us asm: FIX_TS_GLITCH 1 clears the block copy queue");
            // The US build's define, the first in build.yaml
            std::string list = ReadText(copy.root / "build.yaml");
            const std::string on = "FIX_TS_GLITCH: 1";
            const auto at = list.find(on);
            CHECK_MSG(at != std::string::npos, "us asm: build.yaml gives " + on);
            if (at != std::string::npos)
            {
                list.replace(at, on.size(), "FIX_TS_GLITCH: 0");
                std::ofstream(copy.root / "build.yaml", std::ios::binary) << list;
                CHECK_MSG(clears(copy.root / (stem + ".asm")) == false, "us asm: build.yaml's FIX_TS_GLITCH 0 doesn't clear the queue");
            }
            // Without the build list, the header's BUILDOPTS (FIX_TS_GLITCH=1); without it there either, none
            fs::remove(copy.root / "build.yaml");
            CHECK_MSG(clears(copy.root / (stem + ".asm")) == true, "us asm: the header's FIX_TS_GLITCH=1 clears the queue");
            std::string entry = ReadText(copy.root / (stem + ".asm"));
            const std::string define = ";FIX_TS_GLITCH=1";
            for (auto found = entry.find(define); found != std::string::npos; found = entry.find(define))
            {
                entry.erase(found, define.size());
            }
            std::ofstream(copy.root / (stem + ".asm"), std::ios::binary) << entry;
            CHECK_MSG(!clears(copy.root / (stem + ".asm")).has_value(), "us asm: no FIX_TS_GLITCH anywhere gives no tile swap rules");
        }
        {
            // The clear no longer under if FIX_TS_GLITCH
            const DisassemblyCopy copy(dir, stem);
            const auto code = copy.root / LR::DO_TILE_SWAP_CODE_FILE;
            std::string text = ReadText(code);
            const std::string condition = "\tif FIX_TS_GLITCH\n";
            const auto at = text.find(condition);
            CHECK_MSG(at != std::string::npos, "us asm: DoTileSwap's clear is under if FIX_TS_GLITCH");
            if (at != std::string::npos)
            {
                text.replace(at, condition.size(), "\tif 1\n");
                std::ofstream(code, std::ios::binary) << text;
                CHECK_MSG(!clears(copy.root / (stem + ".asm")).has_value(), "us asm: a DoTileSwap clear not under if FIX_TS_GLITCH gives no rules");
            }
        }
    }

    // A copy of rom with patch applied, written to a temporary file, through the exporter: the
    // error producing path gives (empty if it was produced)
    std::string ExportError(const Rom& rom, const std::function<void(Rom&)>& patch, const std::string& path)
    {
        Rom patched(rom);
        patch(patched);
        const auto file = std::filesystem::temp_directory_path() /
            ("code_tables_read_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bin");
        patched.writeFile(file.string());
        std::string error;
        try
        {
            const AssetExporter exporter(file);
            bool written = false;
            exporter.Produce(path, [&](const std::string& p, const std::vector<uint8_t>&) { written = written || p == path; });
            CHECK_MSG(written, "us: " + path + " is produced when not refused");
        }
        catch (const std::exception& e)
        {
            error = e.what();
        }
        std::error_code ignored;
        std::filesystem::remove(file, ignored);
        return error;
    }

    void CheckExportRefusals(const Rom& rom)
    {
        const auto tracks = rom.get_section(LR::ROOM_MUSIC_TABLE_SECTION);
        const auto swords = rom.get_section(LS::EQUIP_SWORD_PAL_ITEMS_SECTION);
        // Room 0's record: its map's address, then 4 bytes, the last's low 5 bits its music index
        const uint32_t room_data = rom.read<uint32_t>(rom.get_address(LR::ROOM_DATA_PTR));
        const uint32_t track_test = rom.get_address(LR::TREE_WARP_TRACK_CHECK);
        const auto none = [](Rom&) {};
        CHECK_MSG(ExportError(rom, none, "sound/room_music.yaml").empty(), "us: the stock room music is exported");
        CHECK_MSG(ExportError(rom, none, "entities/equipment.yaml").empty(), "us: the stock equipment rules are exported");
        const auto refused = [&](const std::function<void(Rom&)>& patch, const std::string& path, const std::string& says, const std::string& what)
        {
            const std::string error = ExportError(rom, patch, path);
            CHECK_MSG(error.find(says) != std::string::npos, "us: " + what + " is refused, saying so (" + error + ")");
        };
        refused([&](Rom& r) { r.write<uint8_t>(0x00, tracks.begin); }, "sound/room_music.yaml", "RoomMusicLUT's entry 0 is 0",
                "a room music track of 0");
        refused([&](Rom& r) { r.write<uint8_t>(0x41, tracks.begin + 3); }, "sound/room_music.yaml", "RoomMusicLUT's entry 3 is 65",
                "a room music track that is a sound effect");
        refused([&](Rom& r) { r.write<uint16_t>(0x00, track_test); }, "sound/room_music.yaml", "tree warp track is 0", "a tree warp track of 0");
        refused([&](Rom& r) { r.write<uint8_t>(static_cast<uint8_t>((r.read<uint8_t>(room_data + 7) & 0xE0) | 20), room_data + 7); },
                "sound/room_music.yaml", "music index, 20, is past the 20 entries", "a room's music index past the table");
        refused([&](Rom& r) { r.write<uint8_t>(0x01, swords.begin); }, "entities/equipment.yaml", "sword_palette_items",
                "a sword colour list without item 0");
        CHECK_MSG(ExportError(rom, none, "entities/input_playback.yaml").empty(), "us: the stock input playback is exported");
        // HandleFloorDoorNE's cmpi.w #$00FE,(g_ControllerPlayback).l (+26) removed: no uses to export
        const uint32_t door_ne = rom.get_section(LS::PLAYBACK_DOOR_NE_CODE).begin;
        refused([&](Rom& r) { r.write<uint16_t>(NOP, door_ne + 26); }, "entities/input_playback.yaml", "input playback's uses can't be read",
                "an input playback whose uses can't be read");
    }

    void CheckAsmOperands(const std::filesystem::path& dir)
    {
        // A constant of the disassembly's own, a number, and a sum the defines' parser takes
        CHECK_MSG(ReadWarpRoom(dir, "MY_WARP_ROOM", "MY_WARP_ROOM:\t equ $000000AB", false) == uint16_t{0xAB},
                  "us asm: a constant of the disassembly's own names the Nole warp room");
        CHECK_MSG(ReadWarpRoom(dir, "$AB", "", false) == uint16_t{0xAB}, "us asm: a number gives the Nole warp room");
        CHECK_MSG(ReadWarpRoom(dir, "(ROOM_NOLE_WARP+1)", "", true) == uint16_t{0xAB}, "us asm: a parenthesised sum gives the Nole warp room");
        // An expression it can't evaluate (the assembler can): not recognised, and not exported
        CHECK_MSG(!ReadWarpRoom(dir, "ROOM_NOLE_WARP+0", "", true), "us asm: an operand it can't evaluate leaves the routine unrecognised");
    }

    // Changed values written back into a copy of the disassembly, and read again the same
    void CheckAsmWriteBack(const std::filesystem::path& dir)
    {
        const DisassemblyCopy copy(dir, "landstalker_us");
        const auto asm_file = copy.root / "landstalker_us.asm";
        {
            RoomData rooms(asm_file);
            auto music = *rooms.GetRoomMusic();
            music.tracks[0] = 0x26;  // SND_MusicPalace2
            music.tracks[19] = 0x30; // no constant: written in hex
            music.tree_warp_track = 0x21;
            CHECK_MSG(rooms.SetRoomMusic(music), "us asm: changed music is accepted");
            auto effects = rooms.GetRoomEffects();
            effects.nole_warp_pad->room = 1;
            CHECK_MSG(rooms.SetRoomEffects(effects), "us asm: a moved Nole warp is accepted");
            CHECK_MSG(rooms.Save(copy.root), "us asm: the room data is saved");
            const RoomData again(asm_file);
            CHECK_MSG(again.GetRoomMusic() == rooms.GetRoomMusic() && again.GetRoomEffects() == rooms.GetRoomEffects(),
                      "us asm: the changed music and Nole warp read back the same");
            const std::string mapload = ReadText(copy.root / LR::ROOM_MUSIC_CODE_FILE);
            const std::string floortypes = ReadText(copy.root / LR::WARP_PAD_CODE_FILE);
            CHECK_MSG(mapload.find("RoomMusicLUT:\tdc.b SND_MusicPalace2") != std::string::npos && mapload.find("dc.b $30") != std::string::npos,
                      "us asm: the tracks are written as their constants, or in hex");
            CHECK_MSG(floortypes.find("cmpi.b\t#SND_MusicChurch,(g_BGM).l") != std::string::npos, "us asm: the tree warp track is written as its constant");
            CHECK_MSG(floortypes.find("cmpi.w\t#ROOM_NOLE_WARP,") == std::string::npos, "us asm: the Nole warp room is rewritten");
        }
        {
            SpriteData sprites(asm_file);
            auto rules = *sprites.GetEquipmentRules();
            rules.first_breastplate = 8;
            rules.armour_defence = {0xFF, 0xF0, 0xE0, 0xD0, 0xC0};
            rules.sword_palette_items = {0, 2, 1, 3, 4, 5};
            rules.armour_palette_items = {0, 8, 9, 10, 11, 0};
            CHECK_MSG(sprites.SetEquipmentRules(rules), "us asm: changed equipment rules are accepted");
            CHECK_MSG(sprites.Save(copy.root), "us asm: the sprite data is saved");
            const SpriteData again(asm_file);
            CHECK_MSG(again.GetEquipmentRules() == sprites.GetEquipmentRules(), "us asm: the changed equipment rules read back the same");
            const std::string menu = ReadText(copy.root / LS::EQUIP_DEFENCE_FILE);
            const std::string palette = ReadText(copy.root / LS::EQUIP_PAL_FILE);
            CHECK_MSG(menu.find("subi.b\t#ITM_SNOWSPIKES,d0") != std::string::npos, "us asm: the first breastplate is written as its constant");
            CHECK_MSG(palette.find("dc.b ITM_ICESWORD") != std::string::npos, "us asm: the palette items are written as their constants");
        }
    }
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        std::fprintf(stderr, "usage: %s DISASSEMBLY_DIR\n", argv[0]);
        return 2;
    }
    const std::filesystem::path dir = argv[1];
    for (const std::string release : RELEASES)
    {
        const std::string stem = "landstalker_" + release;
        try
        {
            const Rom rom((dir / (stem + ".bin")).string());
            const RoomData rooms_rom(rom);
            const SpriteData sprites_rom(rom);
            CheckRoomValues(rooms_rom, release, "the ROM");
            CheckEquipmentValues(sprites_rom, release, "the ROM");
            const RoomData rooms_asm(dir / (stem + ".asm"));
            const SpriteData sprites_asm(dir / (stem + ".asm"));
            CheckRoomValues(rooms_asm, release, "the disassembly");
            CheckEquipmentValues(sprites_asm, release, "the disassembly");
            CheckStateCommandValues(rooms_rom, sprites_rom, release, "the ROM");
            CheckStateCommandValues(rooms_asm, sprites_asm, release, "the disassembly");
            CHECK_MSG(rooms_rom.GetTileSwapRulesYaml() == rooms_asm.GetTileSwapRulesYaml() &&
                          sprites_rom.GetBehaviourCodeRulesYaml() == sprites_asm.GetBehaviourCodeRulesYaml(),
                      Name(release, "ROM and disassembly state command YAML agree"));
            CheckStateCommandPatches(rom, release);
            CheckInputPlaybackUses(sprites_rom, release, "the ROM");
            CheckInputPlaybackUses(sprites_asm, release, "the disassembly");
            CHECK_MSG(sprites_rom.GetInputPlaybackYaml() == sprites_asm.GetInputPlaybackYaml(),
                      Name(release, "ROM and disassembly input playback YAML agree"));
            CheckInputPlaybackPatches(rom, release);
            CHECK_MSG(rooms_rom.GetRoomEffectsYaml() == rooms_asm.GetRoomEffectsYaml() &&
                          rooms_rom.GetRoomMusicYaml() == rooms_asm.GetRoomMusicYaml() &&
                          sprites_rom.GetEquipmentRulesYaml() == sprites_asm.GetEquipmentRulesYaml(),
                      Name(release, "ROM and disassembly YAML agree"));
            CheckRomPatches(rom, release);
            CheckRoomTransitions(rom, rooms_rom, rooms_asm, release);
            CheckUnchangedFits(rom, release);
            if (release == "us")
            {
                CheckRoomTransitionYaml(rom);
                CheckRoomYaml(rom);
                CheckEquipmentYaml(rom);
                CheckExportRefusals(rom);
            }
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, Name(release, std::string("threw: ") + e.what()));
        }
    }
    try
    {
        CheckAsmWriteBack(dir);
    }
    catch (const std::exception& e)
    {
        CHECK_MSG(false, std::string("the disassembly write back threw: ") + e.what());
    }
    try
    {
        CheckAsmOperands(dir);
    }
    catch (const std::exception& e)
    {
        CHECK_MSG(false, std::string("the disassembly operand checks threw: ") + e.what());
    }
    try
    {
        CheckAsmTileSwapBuildOption(dir);
    }
    catch (const std::exception& e)
    {
        CHECK_MSG(false, std::string("the disassembly's FIX_TS_GLITCH checks threw: ") + e.what());
    }
    std::printf("code_tables_read_test: %d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed ? 1 : 0;
}
