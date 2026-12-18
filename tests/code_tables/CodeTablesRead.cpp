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
//   colour list without the empty slot's item 0), which the engine would refuse on reading.
//
//   code_tables_read_test DISASSEMBLY_DIR
//
// DISASSEMBLY_DIR holds landstalker_<release>.bin and landstalker_<release>.asm for us, eur, de, fr,
// jp and beta (the disassembly's own builds). Nothing is written to it: the write-back into the
// disassembly works on a copy of its code, in the system's temporary directory, removed after.
// Exits 1 if a check fails.

#include "../collision/Check.h"

#include "AssetExporter.h"

#include <landstalker/main/AsmUtils.h>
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
            CHECK_MSG(rooms_rom.GetRoomEffectsYaml() == rooms_asm.GetRoomEffectsYaml() &&
                          rooms_rom.GetRoomMusicYaml() == rooms_asm.GetRoomMusicYaml() &&
                          sprites_rom.GetEquipmentRulesYaml() == sprites_asm.GetEquipmentRulesYaml(),
                      Name(release, "ROM and disassembly YAML agree"));
            CheckRomPatches(rom, release);
            CheckUnchangedFits(rom, release);
            if (release == "us")
            {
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
    std::printf("code_tables_read_test: %d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed ? 1 : 0;
}
