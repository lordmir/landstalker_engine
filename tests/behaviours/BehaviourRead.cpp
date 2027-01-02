// behaviour_read_test: what the engine runs entities' scripts from, on the user's ROMs, disassembly
// and archives:
// - liblandstalker reads each release's ROM and the disassembly's entry point for it alike: the
//   spawn code's behaviours (the item's script 2, the stagger on script 1, step 3, mask $0F) and the
//   EnemyTable (70 entity types, in the ROM's order); its scripts pack into the disassembly's own
//   behaviour tables (assets_packed/spritedata); and _checkAndHide's FIX_SPRITE_HIDE, the spawn
//   rules' flag_hides_clear_later_slots (the build.yaml's: all but the Japanese release and the
//   beta), from either build's code, the disassembly's from its build options;
// - a ROM whose code the read doesn't know (a changed byte in each place it checks) gives no
//   spawn rules, or no enemy AI types, saying why; one whose script tables can't be unpacked (a goto
//   into a record, a script's length a byte longer) has no scripts, saying why, the rest of its
//   sprite data as it was, and isn't written back; nor is a script that names a 16th sprite;
// - the Apply*Yaml refuse what the code can't hold, changing nothing;
// - changed values are written back into a copy of the ROM and into a copy of the disassembly's
//   code, and read again the same; unchanged ones leave the code as it was;
// - each archive given (landstalker_<release>.zip, as extract_assets makes it) gives the engine the
//   release's program byte for byte (the disassembly's tables), its script starts, the spawn values
//   and the enemy AI types the ROM has;
// - the first archive given, changed in memory (ArchiveOverlay), has no behaviours, the reason
//   naming the file, when any of their files is missing or holds what the game's code can't run,
//   and the rest of it still works.
//
//   behaviour_read_test DISASSEMBLY_DIR [ARCHIVE...]
//
// DISASSEMBLY_DIR holds landstalker_<release>.bin and landstalker_<release>.asm for us, eur, de, fr,
// jp and beta (the disassembly's own builds), and assets_packed/spritedata. Nothing is written to it
// or to the archives: the write back into the disassembly works on a copy of its code, in the
// system's temporary directory, removed after. Exits 1 if a check fails.

#include "../collision/Check.h"
#include "../ArchiveOverlay.h"

#include "BehaviourScripts.h"

#include <landstalker/behaviours/Behaviours.h>
#include <landstalker/main/AsmUtils.h>
#include <landstalker/main/Rom.h>
#include <landstalker/main/RomLabels.h>
#include <landstalker/main/RoomData.h>
#include <landstalker/main/SpriteData.h>
#include <landstalker/misc/Utils.h>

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
    using Landstalker::Behaviours;
    using Landstalker::Rom;
    using Landstalker::SpriteData;
    namespace LS = Landstalker::RomLabels::Sprites;

    // The rooms' names, which the spawn rules' YAML names its item limit's room by
    std::vector<std::string> RoomNames(const Rom& rom)
    {
        const Landstalker::RoomData rooms(rom);
        std::vector<std::string> names;
        for (const auto& room : rooms.GetRoomlist())
        {
            names.push_back(room->name);
        }
        return names;
    }

    constexpr std::array<const char*, 6> RELEASES = {"us", "eur", "de", "fr", "jp", "beta"};

    // InitialiseSprites (loadroomsprites.asm): move.w #BHVS_ITEM,d2; cmpi.w #$0001,d0;
    // addq.b #$03,(g_BehavPhaseStagger).l; andi.b #$0F,(g_BehavPhaseStagger).l
    constexpr uint16_t ITEM_BEHAVIOUR = 2;
    constexpr uint16_t STAGGER_BEHAVIOUR = 1;
    constexpr uint8_t STAGGER_STEP = 3;
    constexpr uint8_t STAGGER_MASK = 0x0F;
    // EnemyTable (enemyaidispatch.asm): SPR_ORC1, SPR_ORC2, SPR_ORC3 first, 70 in all
    constexpr std::size_t ENEMY_AI_TYPES = 70;
    // The opcode words the patches below put in
    constexpr uint16_t NOP = 0x4E71;
    constexpr uint16_t SUBQ_B_3_ABS_L = 0x5739;

    std::string Name(const std::string& release, const std::string& what)
    {
        return release + ": " + what;
    }

    std::vector<uint8_t> ReadFile(const std::filesystem::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }

    std::string ReadText(const std::filesystem::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    }

    // The disassembly's packed behaviour tables for a release (spritedata.asm's incbins)
    struct Tables
    {
        std::vector<uint8_t> offsets;
        std::vector<uint8_t> scripts;
    };
    Tables ReleaseTables(const std::filesystem::path& dir, const std::string& release)
    {
        const auto data = dir / "assets_packed/spritedata";
        const std::map<std::string, std::string> table = {{"us", "behaviourtable.bin"}, {"de", "behaviourtable_frde.bin"},
            {"fr", "behaviourtable_frde.bin"}, {"eur", "behaviourtable_eur.bin"}, {"jp", "behaviourtable_jp.bin"}, {"beta", "behaviourtable_beta.bin"}};
        const std::string offsets = release == "jp" ? "behaviouroffsets_jp.bin" : release == "beta" ? "behaviouroffsets_beta.bin" : "behaviouroffsets.bin";
        return {ReadFile(data / offsets), ReadFile(data / table.at(release))};
    }

    Behaviours::ScriptMap Scripts(const SpriteData& data)
    {
        Behaviours::ScriptMap scripts;
        for (const auto& [id, name] : data.GetScriptNames())
        {
            scripts.emplace(id, data.GetScript(id));
        }
        return scripts;
    }

    // The EnemyTable's words in the ROM, up to its $FFFF
    std::vector<uint8_t> RomEnemyTable(const Rom& rom)
    {
        std::vector<uint8_t> types;
        for (uint32_t at = rom.get_address(LS::ENEMY_AI_TABLE); rom.read<uint16_t>(at) != 0xFFFF && types.size() < 0x200; at += 2)
        {
            types.push_back(static_cast<uint8_t>(rom.read<uint16_t>(at)));
        }
        return types;
    }

    void CheckValues(const SpriteData& data, const Rom& rom, const Tables& tables, const std::string& release, const std::string& what)
    {
        const auto& rules = data.GetEntitySpawnRules();
        CHECK_MSG(rules.has_value(), Name(release, what + " has spawn rules"));
        if (rules)
        {
            CHECK_MSG(rules->item_behaviour == ITEM_BEHAVIOUR && rules->stagger_behaviour == STAGGER_BEHAVIOUR &&
                          rules->stagger_step == STAGGER_STEP && rules->stagger_mask == STAGGER_MASK,
                      Name(release, what + ": the spawn code's behaviours"));
            // FIX_SPRITE_HIDE (build.yaml): a flag pass's end of the list is written over every
            // later slot too in all but the Japanese release and the beta
            const bool later = release != "jp" && release != "beta";
            CHECK_MSG(rules->flag_hides_clear_later_slots == later,
                      Name(release, what + std::string(": a flag pass's end ") + (later ? "clears" : "keeps") + " the later slots"));
        }
        const auto& types = data.GetEnemyAiTypes();
        CHECK_MSG(types.has_value() && data.GetEnemyAiTypesError().empty(), Name(release, what + " has enemy AI types (" + data.GetEnemyAiTypesError() + ")"));
        if (types)
        {
            CHECK_MSG(types->size() == ENEMY_AI_TYPES && types->at(0) == 4 && types->at(1) == 5 && types->at(2) == 6,
                      Name(release, what + ": 70 enemy AI types, the orcs first"));
            CHECK_MSG(*types == RomEnemyTable(rom), Name(release, what + ": the enemy AI types are the ROM's table"));
        }
        const auto packed = Behaviours::Pack(Scripts(data));
        CHECK_MSG(packed.first == tables.offsets && packed.second == tables.scripts,
                  Name(release, what + ": the scripts pack into the disassembly's tables"));
    }

    // The reads of a copy of rom with patch applied: what refused says of them
    void CheckRefused(const Rom& rom, const std::string& release, const std::string& what, const std::function<void(Rom&)>& patch,
                      const std::function<bool(const SpriteData&)>& refused)
    {
        Rom patched(rom);
        patch(patched);
        const SpriteData sprites(patched);
        CHECK_MSG(refused(sprites), Name(release, what));
    }

    bool NoSpawnRules(const SpriteData& sprites)
    {
        return !sprites.GetEntitySpawnRules().has_value();
    }

    bool NoEnemyAi(const SpriteData& sprites)
    {
        return !sprites.GetEnemyAiTypes().has_value() && !sprites.GetEnemyAiTypesError().empty();
    }

    void CheckRomPatches(const Rom& rom, const std::string& release)
    {
        const uint32_t item = rom.get_address(LS::SPAWN_ITEM_BEHAVIOUR);
        const uint32_t stagger = rom.get_address(LS::SPAWN_STAGGER_BEHAVIOUR);
        const uint32_t step = rom.get_address(LS::SPAWN_STAGGER_STEP);
        const uint32_t mask = rom.get_address(LS::SPAWN_STAGGER_MASK);
        const uint32_t clear = rom.get_address(LS::SPAWN_SPEED_TABLE) - 0xAA;
        const uint32_t table = rom.get_address(LS::ENEMY_AI_TABLE);
        const uint32_t dispatch = table - 0x28;
        CHECK_MSG(rom.read<uint16_t>(item - 2) == 0x343C && rom.read<uint16_t>(item) == ITEM_BEHAVIOUR, Name(release, "the item's move.w"));
        CHECK_MSG(rom.read<uint16_t>(clear) == 0x4239 && rom.read<uint32_t>(clear + 2) == rom.read<uint32_t>(step + 2),
                  Name(release, "the stagger's clr.b"));

        // The item's script: its test of the behaviour's low byte, its value, where it goes
        CheckRefused(rom, release, "an item test of the behaviour's high byte gives no spawn rules",
                     [&](Rom& r) { r.write<uint16_t>(0, item - 6); }, NoSpawnRules);
        CheckRefused(rom, release, "an item script of 1024 gives no spawn rules", [&](Rom& r) { r.write<uint16_t>(0x400, item); }, NoSpawnRules);
        CheckRefused(rom, release, "an item script put elsewhere gives no spawn rules",
                     [&](Rom& r) { r.write<uint16_t>(0x0036, item + 4); }, NoSpawnRules);
        // The static sprite's test before the script is loaded, the stagger, and its RAM byte
        CheckRefused(rom, release, "a static test not of BehavParam gives no spawn rules",
                     [&](Rom& r) { r.write<uint16_t>(0x0028, stagger - 0x2E); }, NoSpawnRules);
        CheckRefused(rom, release, "a static test without its bset gives no spawn rules",
                     [&](Rom& r) { r.write<uint16_t>(NOP, stagger - 0x22); }, NoSpawnRules);
        CheckRefused(rom, release, "a script not loaded before the stagger gives no spawn rules",
                     [&](Rom& r) { r.write<uint16_t>(NOP, stagger - 0x0C); }, NoSpawnRules);
        CheckRefused(rom, release, "a stagger that goes down (subq.b) gives no spawn rules",
                     [&](Rom& r) { r.write<uint16_t>(SUBQ_B_3_ABS_L, step); }, NoSpawnRules);
        CheckRefused(rom, release, "a stagger masked in another byte gives no spawn rules",
                     [&](Rom& r) { r.write<uint32_t>(r.read<uint32_t>(mask + 2) + 1, mask + 2); }, NoSpawnRules);
        CheckRefused(rom, release, "a stagger not taken off BehavParam gives no spawn rules",
                     [&](Rom& r) { r.write<uint16_t>(0x002B, stagger + 0x0C); }, NoSpawnRules);
        CheckRefused(rom, release, "a stagger not cleared as the room loads gives no spawn rules",
                     [&](Rom& r) { r.write<uint16_t>(NOP, clear); }, NoSpawnRules);
        // _checkAndHide (roomspriteflags.asm), from CheckFlagsToHideMultipleSprites' lea (+0): bsr.s
        // (+4), bcc.s _hideDone (+6), btst (+8), beq.s _hideDone (+12), _hideLoop's move.w #$FFFF
        // (+14), then FIX_SPRITE_HIDE's addi.w, cmpi.w #ALL_SPRITES_SIZE (+24), bne.s and rts (+30),
        // or the rts alone (+20); CheckLockedDoorSpriteFlags' lea, then bra.s _checkAndHide (+4)
        {
            const uint32_t hide = rom.get_address(LS::ROOM_CLEAR_FLAGS);
            const uint32_t door = rom.get_address(LS::LOCKED_DOOR_SPRITE_FLAGS);
            const bool later = rom.read<uint16_t>(hide + 20) == 0x0642;
            CHECK_MSG(rom.read<uint16_t>(hide + 14) == 0x31BC && rom.read<uint16_t>(hide + (later ? 30 : 20)) == 0x4E75,
                      Name(release, "_checkAndHide's move.w #$FFFF and rts"));
            CheckRefused(rom, release, "a flag pass hide without its $FFFF gives no spawn rules",
                         [&](Rom& r) { r.write<uint16_t>(NOP, hide + 14); }, NoSpawnRules);
            CheckRefused(rom, release, "a door hide that doesn't branch to _checkAndHide gives no spawn rules",
                         [&](Rom& r) { r.write<uint16_t>(static_cast<uint16_t>(r.read<uint16_t>(door + 4) + 2), door + 4); }, NoSpawnRules);
            CheckRefused(rom, release, "a hide where no entry was found (bcs.s) gives no spawn rules",
                         [&](Rom& r) { r.write<uint16_t>(static_cast<uint16_t>(0x6500 | (r.read<uint16_t>(hide + 6) & 0xFF)), hide + 6); },
                         NoSpawnRules);
            CheckRefused(rom, release, "a hide whose bcc.s lands past the rts gives no spawn rules",
                         [&](Rom& r) { r.write<uint16_t>(static_cast<uint16_t>(r.read<uint16_t>(hide + 6) + 2), hide + 6); }, NoSpawnRules);
            CheckRefused(rom, release, "a hide that tests another bit of its flag (btst d1) gives no spawn rules",
                         [&](Rom& r) { r.write<uint16_t>(static_cast<uint16_t>(r.read<uint16_t>(hide + 8) + 0x0200), hide + 8); },
                         NoSpawnRules);
            CheckRefused(rom, release, "a hide on the flag clear (bne.s) gives no spawn rules",
                         [&](Rom& r) { r.write<uint16_t>(static_cast<uint16_t>(0x6600 | (r.read<uint16_t>(hide + 12) & 0xFF)), hide + 12); },
                         NoSpawnRules);
            const auto reads = [](bool clears)
            {
                return [clears](const SpriteData& s)
                { return s.GetEntitySpawnRules() && s.GetEntitySpawnRules()->flag_hides_clear_later_slots == clears; };
            };
            if (later)
            {
                CheckRefused(rom, release, "a hide loop ending at the 15th slot gives no spawn rules",
                             [&](Rom& r) { r.write<uint16_t>(0x0780, hide + 26); }, NoSpawnRules);
                // The code's, not the release's: the other build's shape (rts after the $FFFF, the
                // branches to it) reads as that build
                CheckRefused(rom, release, "a hide without the loop reads as keeping the later slots",
                             [&](Rom& r) { r.write<uint16_t>(0x4E75, hide + 20); r.write<uint16_t>(0x640C, hide + 6); r.write<uint16_t>(0x6706, hide + 12); },
                             reads(false));
            }
            else
            {
                // (The other build's loop has no room here: CheckPermanentSwitchFlags follows the rts.
                // The disassembly's build option is CheckAsmSpriteHideBuildOption's.)
                CheckRefused(rom, release, "a hide without the rts after its $FFFF gives no spawn rules",
                             [&](Rom& r) { r.write<uint16_t>(NOP, hide + 20); }, NoSpawnRules);
                CheckRefused(rom, release, "a hide whose flag test skips to after the rts gives no spawn rules",
                             [&](Rom& r) { r.write<uint16_t>(static_cast<uint16_t>(r.read<uint16_t>(hide + 12) + 2), hide + 12); },
                             NoSpawnRules);
            }
        }
        // Values the code may hold
        CheckRefused(rom, release, "a stagger on script 5, step 8 and mask $07 are read",
                     [&](Rom& r) { r.write<uint16_t>(5, stagger); r.write<uint16_t>(0x5039, step); r.write<uint8_t>(0x07, mask + 1); },
                     [](const SpriteData& s)
                     {
                         const auto& rules = s.GetEntitySpawnRules();
                         return rules && rules->stagger_behaviour == 5 && rules->stagger_step == 8 && rules->stagger_mask == 7;
                     });

        // DispatchEnemyAI: its mask on Dialogue, its index, its handlers; the table's entries
        CheckRefused(rom, release, "a type mask of $1FF gives no enemy AI types", [&](Rom& r) { r.write<uint16_t>(0x01FF, dispatch + 6); }, NoEnemyAi);
        CheckRefused(rom, release, "a step of 4 bytes per type gives no enemy AI types",
                     [&](Rom& r) { r.write<uint16_t>(0x5841, dispatch + 0x10); }, NoEnemyAi);
        CheckRefused(rom, release, "a handler jump indexed by d2 gives no enemy AI types",
                     [&](Rom& r) { r.write<uint16_t>(0x2000, dispatch + 0x26); }, NoEnemyAi);
        CheckRefused(rom, release, "an entry over a byte gives no enemy AI types", [&](Rom& r) { r.write<uint16_t>(0x0104, table); }, NoEnemyAi);
        CheckRefused(rom, release, "a type listed twice gives no enemy AI types", [&](Rom& r) { r.write<uint16_t>(r.read<uint16_t>(table), table + 2); },
                     NoEnemyAi);
        CheckRefused(rom, release, "a table ended early gives no enemy AI types",
                     [&](Rom& r) { r.write<uint16_t>(0xFFFF, table + 2 * (ENEMY_AI_TYPES - 1)); }, NoEnemyAi);
        CheckRefused(rom, release, "a handler that isn't a bra.w gives no enemy AI types",
                     [&](Rom& r) { r.write<uint16_t>(NOP, table + 2 * (ENEMY_AI_TYPES + 1) + 4 * 7); }, NoEnemyAi);
        // A changed type is read
        CheckRefused(rom, release, "a changed type is read", [&](Rom& r) { r.write<uint16_t>(200, table); },
                     [](const SpriteData& s) { return s.GetEnemyAiTypes() && s.GetEnemyAiTypes()->at(0) == 200; });

        // Script tables Behaviours::Unpack refuses: no scripts, saying why, and the rest of the sprite
        // data as it was (the entities, their spawn rules and physics); writing it back refused
        const uint32_t offsets = Landstalker::Disasm::ReadOffset16(rom, LS::SPRITE_BEHAVIOUR_OFFSETS);
        const uint32_t scripts = Landstalker::Disasm::ReadOffset16(rom, LS::SPRITE_BEHAVIOUR_TABLE);
        // Behaviour001's goto (byte 6, $FB: back to its start, as in every release), after script 0
        const uint32_t goto_offset = scripts + rom.read<uint8_t>(offsets) + 6;
        CHECK_MSG(rom.read<uint8_t>(goto_offset - 1) == 0x12 && rom.read<uint8_t>(goto_offset) == 0xFB, Name(release, "Behaviour001's goto"));
        const SpriteData intact(rom);
        constexpr uint16_t ROOM_WITH_ENTITIES = 240;
        const auto scripts_alone = [&intact](const SpriteData& s)
        {
            return s.GetScriptNames().empty() && !s.GetScriptsError().empty() && intact.GetScriptsError().empty() &&
                   s.GetEntitySpawnRules() == intact.GetEntitySpawnRules() && s.GetPhysicsRules() == intact.GetPhysicsRules() &&
                   s.GetEnemyAiTypes() == intact.GetEnemyAiTypes() && !intact.GetRoomEntities(ROOM_WITH_ENTITIES).empty() &&
                   s.GetRoomEntities(ROOM_WITH_ENTITIES).size() == intact.GetRoomEntities(ROOM_WITH_ENTITIES).size();
        };
        const auto goto_into_record = [&](Rom& r) { r.write<uint8_t>(0xFC, goto_offset); };
        const auto longer_script = [&](Rom& r) { r.write<uint8_t>(static_cast<uint8_t>(r.read<uint8_t>(offsets + 5) + 1), offsets + 5); };
        CheckRefused(rom, release, "a goto into the middle of a record gives no scripts, and the rest as it was", goto_into_record,
                     scripts_alone);
        CheckRefused(rom, release, "a script's length one byte longer gives no scripts, and the rest as it was", longer_script,
                     scripts_alone);
        for (const auto& patch : {std::function<void(Rom&)>(goto_into_record), std::function<void(Rom&)>(longer_script)})
        {
            Rom patched(rom);
            patch(patched);
            SpriteData sprites(patched);
            bool refused = false;
            try
            {
                Rom copy(patched);
                sprites.RefreshPendingWrites(copy);
            }
            catch (const std::exception& e)
            {
                refused = std::string(e.what()).find("can't be written") != std::string::npos;
            }
            CHECK_MSG(refused, Name(release, "sprite data whose scripts couldn't be read isn't written back"));
        }

        // A script may name any entity of a room (SetEntitySpeed's slot 15, the 16th), but the
        // game's sprite table has 15: it isn't written back into the game
        SpriteData sprites(rom);
        using Param = Behaviours::Parameter;
        sprites.SetScript(5, {Behaviours::Command{Behaviours::CommandType::SET_ENTITY_SPEED,
                                                  {Param{"Slot", 15, Behaviours::ParamType::SPRITE_SLOT}, Param{"Speed", 1, Behaviours::ParamType::UINT8}}}});
        bool refused = false;
        try
        {
            Rom copy(rom);
            sprites.RefreshPendingWrites(copy);
        }
        catch (const std::exception& e)
        {
            refused = std::string(e.what()).find("Slot 15 names no sprite of the game's 15") != std::string::npos;
        }
        CHECK_MSG(refused, Name(release, "a script naming a 16th sprite isn't written back into the game"));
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

    // What follows from in text, to the end of its line
    std::string Without(const std::string& text, const std::string& from)
    {
        const auto at = text.find(from);
        CHECK_MSG(at != std::string::npos, "the YAML has " + from);
        if (at == std::string::npos)
        {
            return text;
        }
        const auto end = text.find('\n', at);
        return text.substr(0, at) + (end == std::string::npos ? "" : text.substr(end + 1));
    }

    void CheckYaml(const Rom& rom)
    {
        SpriteData data(rom);
        const auto names = RoomNames(rom);
        const std::function<bool(SpriteData&, const std::string&, std::string*)> apply_rules =
            [&](SpriteData& d, const std::string& y, std::string* e) { return d.ApplyEntitySpawnRulesYaml(y, names, e); };
        const std::function<std::string(const SpriteData&)> rules = [&](const SpriteData& d) { return d.GetEntitySpawnRulesYaml(names); };
        const std::function<bool(SpriteData&, const std::string&, std::string*)> apply_types =
            [](SpriteData& d, const std::string& y, std::string* e) { return d.ApplyEnemyAiTypesYaml(y, e); };
        const std::function<std::string(const SpriteData&)> types = [](const SpriteData& d) { return d.GetEnemyAiTypesYaml(); };

        const std::string base_rules = rules(data);
        const std::string item = "  item: 2";
        const std::string stagger = "  stagger: {behaviour: 1, step: 3, mask: 0xf}";
        CHECK_MSG(base_rules.find("behaviours:\n" + item) != std::string::npos && base_rules.find(stagger) != std::string::npos,
                  "us: the spawn rules YAML gives the behaviours (" + base_rules + ")");
        CheckApply(data, apply_rules, rules, base_rules, true, "its own spawn rules YAML");
        CheckApply(data, apply_rules, rules, Without(Without(Without(base_rules, "behaviours:"), item), stagger), false, "no behaviours");
        CheckApply(data, apply_rules, rules, Replace(base_rules, item, "  item: 1024"), false, "an item script of 1024");
        CheckApply(data, apply_rules, rules, Replace(base_rules, "behaviour: 1,", "behaviour: -1,"), false, "a stagger script of -1");
        CheckApply(data, apply_rules, rules, Replace(base_rules, "step: 3", "step: 0"), false, "a stagger step of 0 (an addq's is 1-8)");
        CheckApply(data, apply_rules, rules, Replace(base_rules, "step: 3", "step: 9"), false, "a stagger step of 9");
        CheckApply(data, apply_rules, rules, Replace(base_rules, "mask: 0xf", "mask: 0x100"), false, "a stagger mask of $100");
        CheckApply(data, apply_rules, rules, Replace(base_rules, "mask: 0xf}", "mask: 0xf, extra: 1}"), false, "an unknown stagger key");
        CheckApply(data, apply_rules, rules, Replace(base_rules, ", mask: 0xf", ""), false, "a missing stagger mask");
        CheckApply(data, apply_rules, rules, Replace(base_rules, item, item + "\n  extra: 1"), false, "an unknown behaviours key");
        CheckApply(data, apply_rules, rules, Replace(base_rules, item, item + "\n  item: 3"), false, "the item script given twice");
        CheckApply(data, apply_rules, rules, Without(base_rules, item), false, "a missing item script");
        // FIX_SPRITE_HIDE: read-only, the code's shape
        const std::string hide = "flag_hides_clear_later_slots: true";
        CHECK_MSG(base_rules.find(hide + "  # read-only: FIX_SPRITE_HIDE") != std::string::npos,
                  "us: the spawn rules YAML gives FIX_SPRITE_HIDE, read-only (" + base_rules + ")");
        CheckApply(data, apply_rules, rules, Replace(base_rules, hide, "flag_hides_clear_later_slots: false"), false,
                   "another FIX_SPRITE_HIDE (read-only)");
        CheckApply(data, apply_rules, rules, Without(base_rules, hide), false, "no FIX_SPRITE_HIDE");
        CheckApply(data, apply_rules, rules, Replace(base_rules, hide, "flag_hides_clear_later_slots: 2"), false,
                   "a FIX_SPRITE_HIDE that isn't true or false");
        {
            SpriteData other(rom);
            auto changed = *other.GetEntitySpawnRules();
            changed.flag_hides_clear_later_slots = false;
            CHECK_MSG(!other.SetEntitySpawnRules(changed) && other.CheckEntitySpawnRules(changed) &&
                          other.GetEntitySpawnRules()->flag_hides_clear_later_slots,
                      "us: SetEntitySpawnRules refuses another FIX_SPRITE_HIDE");
        }

        const std::string base_types = types(data);
        CHECK_MSG(base_types.find("types:\n  - 4  # ") != std::string::npos, "us: the enemy AI YAML lists the types (" + base_types + ")");
        CheckApply(data, apply_types, types, base_types, true, "its own enemy AI YAML");
        CheckApply(data, apply_types, types, "types: [4, 5, 6]\n", false, "3 types (the table holds 70)");
        CheckApply(data, apply_types, types, base_types + "  - 200\n", false, "71 types");
        CheckApply(data, apply_types, types, Replace(base_types, "  - 5  #", "  - 4  #"), false, "a type twice");
        CheckApply(data, apply_types, types, Replace(base_types, "  - 5  #", "  - 256  #"), false, "a type of 256");
        CheckApply(data, apply_types, types, base_types + "extra: 1\n", false, "an unknown key");
        CheckApply(data, apply_types, types, "{}", false, "no types");
        CheckApply(data, apply_types, types, "types: [\n", false, "malformed YAML");

        // Changed values: written back into a copy of the ROM, which reads them again the same
        CheckApply(data, apply_rules, rules,
                   Replace(Replace(base_rules, item, "  item: 0x3FF"), stagger, "  stagger: {behaviour: 7, step: 8, mask: 0x7}"), true,
                   "changed behaviours");
        CheckApply(data, apply_types, types, Replace(Replace(base_types, "  - 4  #", "  - 200  #"), "  - 5  #", "  - 4  #"), true,
                   "changed enemy AI types");
        Rom copy(rom);
        data.RefreshPendingWrites(copy);
        CHECK_MSG(data.WillFitInRom(copy), "us: changed sprite data fits the ROM");
        data.InjectIntoRom(copy);
        const SpriteData reread(copy);
        CHECK_MSG(reread.GetEntitySpawnRules() && reread.GetEntitySpawnRules() == data.GetEntitySpawnRules() && reread.GetEntitySpawnRules()->item_behaviour == 0x3FF &&
                      reread.GetEntitySpawnRules()->stagger_behaviour == 7 && reread.GetEntitySpawnRules()->stagger_step == 8 &&
                      reread.GetEntitySpawnRules()->stagger_mask == 7,
                  "us: the changed behaviours read back the same");
        CHECK_MSG(reread.GetEnemyAiTypes() == data.GetEnemyAiTypes() && RomEnemyTable(copy).at(0) == 200 && RomEnemyTable(copy).at(1) == 4 &&
                      RomEnemyTable(copy).size() == ENEMY_AI_TYPES,
                  "us: the changed enemy AI types read back the same, in the ROM's table");
    }

    void CheckUnchangedFits(const Rom& rom, const std::string& release)
    {
        SpriteData data(rom);
        Rom copy(rom);
        data.RefreshPendingWrites(copy);
        CHECK_MSG(data.WillFitInRom(copy), Name(release, "unchanged sprite data fits the ROM"));
        data.InjectIntoRom(copy);
        const SpriteData reread(copy);
        CHECK_MSG(reread.GetEntitySpawnRules() == data.GetEntitySpawnRules() && reread.GetEnemyAiTypes() == data.GetEnemyAiTypes(),
                  Name(release, "unchanged values read back the same"));
        const uint32_t table = rom.get_address(LS::ENEMY_AI_TABLE);
        bool same = true;
        for (uint32_t at = table - 0x28; at < table + 2 * (ENEMY_AI_TYPES + 1); at += 2)
        {
            same = same && copy.read<uint16_t>(at) == rom.read<uint16_t>(at);
        }
        CHECK_MSG(same, Name(release, "unchanged enemy AI types leave DispatchEnemyAI and its table as they were"));
    }

    // The disassembly's sources for one release, in a temporary directory removed when done
    class DisassemblyCopy
    {
    public:
        DisassemblyCopy(const std::filesystem::path& dir, const std::string& stem)
            : root(std::filesystem::temp_directory_path() / ("behaviour_read_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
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

    void CheckAsmWriteBack(const std::filesystem::path& dir)
    {
        const std::string spawn_file = "code/maps/loadroomsprites.asm";
        {
            // Unchanged: the code stays as it is
            const DisassemblyCopy copy(dir, "landstalker_us");
            SpriteData sprites(copy.root / "landstalker_us.asm");
            CHECK_MSG(sprites.Save(copy.root), "us asm: the unchanged sprite data is saved");
            CHECK_MSG(ReadText(copy.root / spawn_file) == ReadText(dir / spawn_file) &&
                          ReadText(copy.root / LS::ENEMY_AI_FILE) == ReadText(dir / LS::ENEMY_AI_FILE),
                      "us asm: unchanged behaviours and enemy AI types leave the code as it was");
        }
        const DisassemblyCopy copy(dir, "landstalker_us");
        const auto asm_file = copy.root / "landstalker_us.asm";
        SpriteData sprites(asm_file);
        // Without them (the disassembly's code unread: CheckValues has said so) there is nothing to change
        CHECK_MSG(sprites.GetEntitySpawnRules() && sprites.GetEnemyAiTypes(), "us asm: the disassembly's spawn rules and enemy AI types read");
        if (!sprites.GetEntitySpawnRules() || !sprites.GetEnemyAiTypes())
        {
            return;
        }
        auto rules = *sprites.GetEntitySpawnRules();
        rules.item_behaviour = 3;
        rules.stagger_behaviour = 4;
        rules.stagger_step = 5;
        rules.stagger_mask = 7;
        CHECK_MSG(sprites.SetEntitySpawnRules(rules), "us asm: changed behaviours are accepted");
        auto types = *sprites.GetEnemyAiTypes();
        std::swap(types[0], types[1]);
        types[2] = 200;
        CHECK_MSG(sprites.SetEnemyAiTypes(types), "us asm: changed enemy AI types are accepted");
        CHECK_MSG(sprites.Save(copy.root), "us asm: the sprite data is saved");
        const SpriteData again(asm_file);
        CHECK_MSG(again.GetEntitySpawnRules() == sprites.GetEntitySpawnRules(), "us asm: the changed behaviours read back the same");
        CHECK_MSG(again.GetEnemyAiTypes() == sprites.GetEnemyAiTypes(), "us asm: the changed enemy AI types read back the same");
        const std::string spawn = ReadText(copy.root / spawn_file);
        CHECK_MSG(spawn.find("move.w\t#$0003,d2") != std::string::npos && spawn.find("cmpi.w\t#$0004,d0") != std::string::npos &&
                      spawn.find("addq.b\t#$05,(g_BehavPhaseStagger).l") != std::string::npos &&
                      spawn.find("andi.b\t#$07,(g_BehavPhaseStagger).l") != std::string::npos,
                  "us asm: the behaviours are written into InitialiseSprites");
        const std::string ai = ReadText(copy.root / LS::ENEMY_AI_FILE);
        CHECK_MSG(ai.find("EnemyTable:\tdc.w SPR_ORC2\n\t\tdc.w SPR_ORC1\n") != std::string::npos,
                  "us asm: the enemy AI types are written as their constants, in order");
    }

    // FIX_SPRITE_HIDE in the disassembly: the build list's, else the entry point's header; a build
    // that gives it nowhere, or a hide whose loop isn't under if FIX_SPRITE_HIDE, has no spawn rules
    void CheckAsmSpriteHideBuildOption(const std::filesystem::path& dir)
    {
        namespace fs = std::filesystem;
        const auto clears = [](const fs::path& asm_file) -> std::optional<bool>
        {
            const SpriteData sprites(asm_file);
            const auto& rules = sprites.GetEntitySpawnRules();
            return rules ? std::optional<bool>(rules->flag_hides_clear_later_slots) : std::nullopt;
        };
        const std::string stem = "landstalker_us";
        {
            const DisassemblyCopy copy(dir, stem);
            const auto entry = copy.root / (stem + ".asm");
            CHECK_MSG(clears(entry) == true, "us asm: FIX_SPRITE_HIDE 1 clears the later slots");
            std::string list = ReadText(copy.root / "build.yaml");
            const std::string on = "FIX_SPRITE_HIDE: 1";
            const auto at = list.find(on);
            CHECK_MSG(at != std::string::npos, "us asm: build.yaml gives " + on);
            if (at != std::string::npos)
            {
                list.replace(at, on.size(), "FIX_SPRITE_HIDE: 0");
                std::ofstream(copy.root / "build.yaml", std::ios::binary) << list;
                CHECK_MSG(clears(entry) == false, "us asm: build.yaml's FIX_SPRITE_HIDE 0 keeps the later slots");
            }
            fs::remove(copy.root / "build.yaml");
            CHECK_MSG(clears(entry) == true, "us asm: the header's FIX_SPRITE_HIDE=1 clears the later slots");
            std::string text = ReadText(entry);
            const std::string define = ";FIX_SPRITE_HIDE=1";
            for (auto found = text.find(define); found != std::string::npos; found = text.find(define))
            {
                text.erase(found, define.size());
            }
            std::ofstream(entry, std::ios::binary) << text;
            CHECK_MSG(!clears(entry).has_value(), "us asm: no FIX_SPRITE_HIDE anywhere gives no spawn rules");
        }
        {
            const DisassemblyCopy copy(dir, stem);
            const auto code = copy.root / LS::SPRITE_HIDE_CODE_FILE;
            std::string text = ReadText(code);
            const std::string condition = "\tif FIX_SPRITE_HIDE\n";
            const auto at = text.find(condition);
            CHECK_MSG(at != std::string::npos, "us asm: _checkAndHide's loop is under if FIX_SPRITE_HIDE");
            if (at != std::string::npos)
            {
                text.replace(at, condition.size(), "\tif 1\n");
                std::ofstream(code, std::ios::binary) << text;
                CHECK_MSG(!clears(copy.root / (stem + ".asm")).has_value(), "us asm: a hide loop not under if FIX_SPRITE_HIDE gives no spawn rules");
            }
        }
        {
            // The build's, not the release's: the Japanese build with FIX_SPRITE_HIDE 1 clears them
            const DisassemblyCopy copy(dir, "landstalker_jp");
            const auto entry = copy.root / "landstalker_jp.asm";
            CHECK_MSG(clears(entry) == false, "jp asm: FIX_SPRITE_HIDE 0 keeps the later slots");
            std::string list = ReadText(copy.root / "build.yaml");
            const std::string off = "FIX_SPRITE_HIDE: 0";
            const auto build = list.find("Source: landstalker_jp.asm\n");
            const auto at = build == std::string::npos ? build : list.find(off, build);
            CHECK_MSG(at != std::string::npos, "jp asm: build.yaml's Japanese build gives " + off);
            if (at != std::string::npos)
            {
                list.replace(at, off.size(), "FIX_SPRITE_HIDE: 1");
                std::ofstream(copy.root / "build.yaml", std::ios::binary) << list;
                CHECK_MSG(clears(entry) == true, "jp asm: build.yaml's FIX_SPRITE_HIDE 1 clears the later slots");
            }
        }
    }

    // An archive's behaviours against the release's ROM and the disassembly's tables
    void CheckArchive(const std::filesystem::path& zip, const std::filesystem::path& dir)
    {
        const std::string stem = zip.stem().string();
        const std::string release = stem.substr(stem.rfind('_') + 1);
        const auto assets = ArchiveOverlay::Open(zip);
        const auto behaviours = assets->GetBehaviours();
        CHECK_MSG(behaviours && assets->GetBehavioursError().empty(), Name(release, "the archive has behaviours (" + assets->GetBehavioursError() + ")"));
        if (!behaviours)
        {
            return;
        }
        const Tables tables = ReleaseTables(dir, release);
        const auto& program = behaviours->program;
        CHECK_MSG(program.GetBytes() == tables.scripts, Name(release, "the archive's program is the disassembly's table, byte for byte"));
        bool starts = program.GetScriptCount() == tables.offsets.size();
        uint32_t start = 0;
        for (std::size_t id = 0; starts && id < tables.offsets.size(); ++id)
        {
            starts = program.GetScriptStart(id) == start && program.GetScriptSize(id) == tables.offsets[id];
            start += tables.offsets[id];
        }
        CHECK_MSG(starts, Name(release, "each script starts where LoadSpriteBehaviour's sum of the lengths says"));
        const Rom rom((dir / ("landstalker_" + release + ".bin")).string());
        const SpriteData sprites(rom);
        CHECK_MSG(behaviours->spawn.item_behaviour == ITEM_BEHAVIOUR && behaviours->spawn.stagger_behaviour == STAGGER_BEHAVIOUR &&
                      behaviours->spawn.stagger_step == STAGGER_STEP && behaviours->spawn.stagger_mask == STAGGER_MASK,
                  Name(release, "the archive's spawn behaviours"));
        CHECK_MSG(sprites.GetEntitySpawnRules() &&
                      assets->GetEntitySpawnRules().flag_hides_clear_later_slots == sprites.GetEntitySpawnRules()->flag_hides_clear_later_slots,
                  Name(release, "the archive's FIX_SPRITE_HIDE is the ROM's"));
        CHECK_MSG(sprites.GetEnemyAiTypes() && behaviours->enemy_ai_types == *sprites.GetEnemyAiTypes(),
                  Name(release, "the archive's enemy AI types are the ROM's"));
        // (The table holds type 0, SPR_NIGEL, paired with Miro's routines)
        CHECK_MSG(behaviours->FindEnemyAi(4) == 0u && behaviours->FindEnemyAi(0) == 39u && !behaviours->FindEnemyAi(1),
                  Name(release, "orcs and type 0 have enemy AI, type 1 hasn't"));
        const auto names = sprites.GetScriptNames();
        bool named = true;
        for (const auto& [id, name] : names)
        {
            named = named && program.GetDisplayName(static_cast<std::size_t>(id)) == Landstalker::wstr_to_utf8(Behaviours::GetDisplayName(id));
        }
        CHECK_MSG(named, Name(release, "the scripts' display names"));
    }

    // The first archive, changed: no behaviours, saying why, and the rest still works
    void CheckArchiveRefusals(const std::filesystem::path& zip)
    {
        const auto base = ArchiveOverlay::Open(zip);
        const std::string folder = "entities/behaviours/";
        const auto read = [&](const std::string& path)
        {
            ZipFiles files(zip);
            const auto bytes = files.Read(path);
            return bytes ? std::string(bytes->begin(), bytes->end()) : std::string();
        };
        const std::string list = read(folder + "behaviours.yaml");
        const std::string script5 = read(folder + "Behaviour005.yaml");
        const std::string spawn = read("entities/spawn_rules.yaml");
        const std::string ai = read("entities/enemy_ai.yaml");
        CHECK_MSG(base->GetBehaviours() && script5.find("Index: 5\n") != std::string::npos, "the archive's Behaviour005.yaml");

        const auto refused = [&](ArchiveOverlay::Changes changes, const std::string& part, const std::string& what)
        {
            const auto assets = ArchiveOverlay::Open(zip, std::move(changes));
            const std::string& error = assets->GetBehavioursError();
            CHECK_MSG(!assets->GetBehaviours() && error.find(part) != std::string::npos, what + " gives no behaviours (" + error + ")");
            CHECK_MSG(assets->GetEntitiesError().empty() && assets->GetRoomsError().empty() && assets->GetPhysicsError().empty() &&
                          assets->GetEquipmentError().empty(),
                      what + ": the rest of the archive still works");
        };
        refused({{folder + "behaviours.yaml", std::nullopt}}, "There is no entities/behaviours/behaviours.yaml", "no behaviours.yaml");
        refused({{folder + "behaviours.yaml", Replace(Replace(list, "Behaviour005\n", "Behaviour00X\n"), "Behaviour006\n", "Behaviour005\n")}},
                "script 5 is Behaviour00X: it must be Behaviour005", "a list out of order");
        refused({{folder + "behaviours.yaml", Without(list, "  - Behaviour1023")}}, "lists 1023 scripts", "a list of 1023 scripts");
        refused({{folder + "behaviours.yaml", list + "extra: 1\n"}}, "extra", "an unknown key in behaviours.yaml");
        refused({{folder + "Behaviour005.yaml", std::nullopt}}, "There is no entities/behaviours/Behaviour005.yaml", "a missing script");
        refused({{folder + "Behaviour005.yaml", Replace(script5, "Index: 5\n", "Index: 6\n")}}, "Behaviour005.yaml in", "another script's Index");
        refused({{folder + "Behaviour005.yaml", Replace(script5, "Script:\n", "Script:\n- Loot\n")}}, "Loot", "a command only the game's code sets");
        refused({{folder + "Behaviour005.yaml", Replace(script5, "Script:\n", "Script:\n- NoSuchCommand\n")}}, "Behaviour005.yaml",
                "an unknown command");
        refused({{folder + "Behaviour005.yaml", script5 + "Extra: 1\n"}}, "Behaviour005.yaml", "an unknown key in a script");
        std::string long_script;
        for (int i = 0; i < 128; ++i)
        {
            long_script += "- MoveTimed:\n    Ticks: 1\n";
        }
        refused({{folder + "Behaviour005.yaml", Replace(script5, "Script:\n", "Script:\n" + long_script)}}, "don't fit", "a script of over 255 bytes");
        refused({{"entities/spawn_rules.yaml", Without(Without(Without(spawn, "behaviours:"), "  item: 2"), "  stagger:")}}, "behaviours must be a map",
                "spawn rules without behaviours");
        refused({{"entities/spawn_rules.yaml", Replace(spawn, "step: 3", "step: 9")}}, "step must be a number from 1 to 8", "a stagger step of 9");
        refused({{"entities/spawn_rules.yaml", Replace(spawn, "  item: 2", "  item: 1024")}}, "item must be a number from 0 to 1023", "an item script of 1024");
        refused({{"entities/spawn_rules.yaml", Replace(spawn, "  item: 2", "  item: 2\n  extra: 1")}}, "extra", "an unknown behaviours key");
        refused({{"entities/enemy_ai.yaml", std::nullopt}}, "enemy_ai.yaml", "no enemy_ai.yaml");
        refused({{"entities/enemy_ai.yaml", Replace(ai, "  - 5  #", "  - 4  #")}}, "lists 4 twice", "a type twice");
        refused({{"entities/enemy_ai.yaml", Replace(ai, "  - 5  #", "  - 256  #")}}, "entity types, 0 to 255", "a type of 256");
        refused({{"entities/enemy_ai.yaml", ai + "extra: 1\n"}}, "extra", "an unknown enemy AI key");
        refused({{"entities/enemy_ai.yaml", "{}\n"}}, "no enemy AI types", "no types");

        // A display name is a label: any is taken
        const auto renamed = ArchiveOverlay::Open(zip, {{folder + "Behaviour005.yaml", Replace(script5, "Name: \"", "Name: \"Renamed ")}});
        CHECK_MSG(renamed->GetBehaviours() && renamed->GetBehaviours()->program.GetDisplayName(5).rfind("Renamed ", 0) == 0,
                  "a renamed script is taken (" + renamed->GetBehavioursError() + ")");
        // The engine's own changes: a shorter enemy table, a different stagger
        const auto changed = ArchiveOverlay::Open(zip, {{"entities/enemy_ai.yaml", std::string("types: [4, 200]\nroutines: [Orc1, Gola]\n")},
                                                       {"entities/spawn_rules.yaml", Replace(spawn, "step: 3", "step: 8")}});
        CHECK_MSG(changed->GetBehaviours() && changed->GetBehaviours()->enemy_ai_types == std::vector<uint8_t>({4, 200}) &&
                      changed->GetBehaviours()->enemy_ai_routines == std::vector<std::string>({"Orc1", "Gola"}) &&
                      changed->GetBehaviours()->spawn.stagger_step == 8,
                  "changed enemy AI types and stagger are taken (" + changed->GetBehavioursError() + ")");
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: %s DISASSEMBLY_DIR [ARCHIVE...]\n", argv[0]);
        return 2;
    }
    const std::filesystem::path dir = argv[1];
    for (const std::string release : RELEASES)
    {
        const std::string stem = "landstalker_" + release;
        try
        {
            const Rom rom((dir / (stem + ".bin")).string());
            const Tables tables = ReleaseTables(dir, release);
            const SpriteData sprites_rom(rom);
            CheckValues(sprites_rom, rom, tables, release, "the ROM");
            const SpriteData sprites_asm(dir / (stem + ".asm"));
            CheckValues(sprites_asm, rom, tables, release, "the disassembly");
            // (The enemy AI YAML's comments name the entities as each was loaded)
            const auto names = RoomNames(rom);
            CHECK_MSG(sprites_rom.GetEntitySpawnRulesYaml(names) == sprites_asm.GetEntitySpawnRulesYaml(names) &&
                          sprites_rom.GetEnemyAiTypes() == sprites_asm.GetEnemyAiTypes(),
                      Name(release, "ROM and disassembly agree"));
            CheckRomPatches(rom, release);
            CheckUnchangedFits(rom, release);
            if (release == "us")
            {
                CheckYaml(rom);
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
        CheckAsmSpriteHideBuildOption(dir);
    }
    catch (const std::exception& e)
    {
        CHECK_MSG(false, std::string("the disassembly write back threw: ") + e.what());
    }
    for (int i = 2; i < argc; ++i)
    {
        try
        {
            CheckArchive(argv[i], dir);
            if (i == 2)
            {
                CheckArchiveRefusals(argv[i]);
            }
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, std::string(argv[i]) + " threw: " + e.what());
        }
    }
    std::printf("behaviour_read_test: %d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed ? 1 : 0;
}
