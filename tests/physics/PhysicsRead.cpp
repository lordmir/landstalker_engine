// physics_read_test: liblandstalker's read of the physics rules (SpriteData::GetPhysicsRules, which
// the assets archive's entities/physics.yaml is written from) on the user's ROMs and disassembly,
// design_v3 §4.6 and §9.7:
// - each release's ROM gives §4.6's values and its own collision build options (FIX_COLL_1/2);
// - the disassembly's entry point for the release gives the same YAML;
// - a ROM whose code the read doesn't know (a changed byte in each place it reads) gives no rules,
//   saying why;
// - ApplyPhysicsRulesYaml refuses what the rules can't hold (and keys given twice), changing nothing;
// - changed rules fit the ROM, are written back and read again the same, as is unchanged sprite
//   data (its spawn rules' tables included);
// - with an archive, the engine's reader (AssetSource) takes its physics.yaml, and refuses it with a
//   key or a section given twice (the archive's other files as they are, read in memory).
//
//   physics_read_test DISASSEMBLY_DIR [ARCHIVE.zip]
//
// DISASSEMBLY_DIR holds landstalker_<release>.bin and landstalker_<release>.asm for us, eur, de, fr,
// jp and beta (the disassembly's own builds); ARCHIVE.zip, an assets archive of any release. Nothing
// is written to either. Exits 1 if a check fails.

#include "../collision/Check.h"

#include "AssetFiles.h"
#include "AssetSource.h"

#include <landstalker/main/Rom.h>
#include <landstalker/main/RomLabels.h>
#include <landstalker/main/RoomData.h>
#include <landstalker/main/SpriteData.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using Landstalker::Rom;
    using Landstalker::SpriteData;
    using Rules = SpriteData::PhysicsRules;
    using Moves = Rules::OverlappingMoves;
    namespace L = Landstalker::RomLabels::Sprites;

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

    struct Release
    {
        const char* name;
        bool blocks_permanent; // FIX_COLL_1
        Moves moves;           // FIX_COLL_2
    };
    // design_v3 §4.2
    constexpr std::array<Release, 6> RELEASES = {{
        {"us", true, Moves::TEST_NON_HOSTILE},
        {"eur", true, Moves::TEST_NON_HOSTILE},
        {"de", true, Moves::TEST_NON_HOSTILE},
        {"fr", true, Moves::TEST_NON_HOSTILE},
        {"jp", false, Moves::UNTESTED},
        {"beta", true, Moves::UNTESTED},
    }};
    // design_v3 §4.6: the same in every release
    constexpr uint8_t PLAYER_SIZE = 8;
    constexpr uint8_t PLAYER_HEIGHT = 31;
    constexpr std::array<uint8_t, SpriteData::FALL_STEP_COUNT> FALL_STEPS = {1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
    constexpr uint8_t FLAT_TOP_SPRITE = 28;

    // The shape of _neCollide (playermovement.asm) the read checks: the bne.s that picks the build
    // option at +8, the bcc.s to the commit at +14, and the test-and-push (_neHurtPush) 6 bytes
    // before the label
    constexpr uint32_t COLLIDE_BNE = 8;
    constexpr uint32_t COLLIDE_BCC = 14;
    constexpr uint32_t HURT_PUSH_SIZE = 6;
    constexpr uint16_t NOP = 0x4E71;

    std::string Name(const Release& release, const std::string& what)
    {
        return std::string(release.name) + ": " + what;
    }

    void CheckValues(const std::optional<Rules>& rules, const Release& release, const std::string& what)
    {
        CHECK_MSG(rules.has_value(), Name(release, what + " has physics rules"));
        if (!rules)
        {
            return;
        }
        CHECK_MSG(rules->player_size == PLAYER_SIZE, Name(release, what + ": player size"));
        CHECK_MSG(rules->player_height == PLAYER_HEIGHT, Name(release, what + ": player height"));
        CHECK_MSG(rules->fall_steps == FALL_STEPS, Name(release, what + ": fall steps"));
        CHECK_MSG(rules->flat_top_sprite == FLAT_TOP_SPRITE, Name(release, what + ": flat-top sprite"));
        CHECK_MSG(rules->non_hostile_test_blocks_permanent == release.blocks_permanent, Name(release, what + ": FIX_COLL_1"));
        CHECK_MSG(rules->overlapping_player_moves == release.moves, Name(release, what + ": FIX_COLL_2"));
    }

    // The read of a copy of rom with patch applied gives no rules, and says why
    void CheckRefused(const Rom& rom, const Release& release, const std::string& what, const std::function<void(Rom&)>& patch)
    {
        Rom patched(rom);
        patch(patched);
        const SpriteData data(patched);
        CHECK_MSG(!data.GetPhysicsRules().has_value() && !data.GetPhysicsRulesError().empty(),
                  Name(release, what + " gives no rules"));
    }

    void CheckRomPatches(const Rom& rom, const Release& release)
    {
        const uint32_t size = rom.get_address(L::PHYS_PLAYER_SIZE);
        const uint32_t load = rom.get_address(L::PHYS_FALL_ACCEL_LOAD);
        const auto steps = rom.get_section(L::PHYS_FALL_ACCEL_SECTION);
        const uint32_t flat = rom.get_address(L::PHYS_FLAT_TOP_CMP);
        const uint32_t hostile = rom.get_address(L::PHYS_NON_HOSTILE_HOSTILE);
        const uint32_t ne = rom.get_address(L::PHYS_COLLIDE_NE);
        // InitPlayerForRoom's ori.b operand word: a high byte, and an odd size (the facing's bit)
        CheckRefused(rom, release, "a size word over a byte", [&](Rom& r) { r.write<uint16_t>(0x0108, size); });
        CheckRefused(rom, release, "an odd size", [&](Rom& r) { r.write<uint16_t>(0x0009, size); });
        // FallAcceleration: a step of 0, the $FF after the table, and the index register of the load
        CheckRefused(rom, release, "a fall step of 0", [&](Rom& r) { r.write<uint8_t>(0, steps.begin); });
        CheckRefused(rom, release, "a table not ended by $FF", [&](Rom& r) { r.write<uint8_t>(0, steps.end); });
        CheckRefused(rom, release, "a load indexed by d1", [&](Rom& r) { r.write<uint8_t>(0x10, load + 2); });
        // CalcSpriteHitbox's compare: no sprite 255
        CheckRefused(rom, release, "a flat-top sprite of 255", [&](Rom& r) { r.write<uint16_t>(0x00FF, flat); });
        // _cnHostile, in either build's shape (FIX_COLL_1 or not), its first word changed
        CheckRefused(rom, release, "a changed _cnHostile", [&](Rom& r) { r.write<uint16_t>(NOP, hostile); });
        // _neCollide's bne.s sent the other build's way (FIX_COLL_2), the other three left: mixed
        CheckRefused(rom, release, "mixed _xxCollide", [&](Rom& r)
        {
            const uint32_t bne = ne + COLLIDE_BNE;
            const auto commit = static_cast<uint32_t>(ne + COLLIDE_BCC + 2 + static_cast<int8_t>(r.read<uint8_t>(ne + COLLIDE_BCC + 1)));
            const uint32_t target = release.moves == Moves::TEST_NON_HOSTILE ? commit : ne - HURT_PUSH_SIZE;
            r.write<uint8_t>(static_cast<uint8_t>(target - (bne + 2)), bne + 1);
        });
        // _neCollide's own test changed
        CheckRefused(rom, release, "a changed _neCollide", [&](Rom& r) { r.write<uint16_t>(NOP, ne); });
    }

    // ApplyPhysicsRulesYaml on yaml: accepted or not, and when refused, the rules unchanged
    void CheckApply(SpriteData& data, const std::string& yaml, bool accept, const std::string& what)
    {
        const auto before = data.GetPhysicsRules();
        std::string error;
        const bool applied = data.ApplyPhysicsRulesYaml(yaml, &error);
        CHECK_MSG(applied == accept, "us: " + what + (accept ? " is accepted" : " is refused") + (error.empty() ? "" : " (" + error + ")"));
        if (!applied)
        {
            CHECK_MSG(!error.empty() && data.GetPhysicsRules() == before, "us: " + what + " changes nothing and says why");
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

    void CheckYaml(const Rom& rom)
    {
        SpriteData data(rom);
        const std::string base = data.GetPhysicsRulesYaml();
        const std::string steps = "[1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8]";
        CheckApply(data, base, true, "its own YAML");
        CheckApply(data, Replace(base, "size: 8", "size: 7"), false, "an odd size");
        CheckApply(data, Replace(base, "size: 8", "size: 64"), false, "a size of 64");
        CheckApply(data, Replace(base, "height: 31", "height: 0"), false, "a height of 0");
        CheckApply(data, Replace(base, "height: 31", "height: 256"), false, "a height of 256");
        CheckApply(data, Replace(base, steps, "[1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8]"), false, "16 fall steps");
        CheckApply(data, Replace(base, steps, "[0, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8]"), false, "a fall step of 0");
        CheckApply(data, Replace(base, "SpriteGfx028", "SpriteGfx027"), false, "another flat-top sprite (read-only)");
        CheckApply(data, Replace(base, "non_hostile_test_blocks_permanent: true", "non_hostile_test_blocks_permanent: false"), false,
                   "another FIX_COLL_1 (read-only)");
        CheckApply(data, Replace(base, "overlapping_player_moves: test_non_hostile", "overlapping_player_moves: untested"), false,
                   "another FIX_COLL_2 (read-only)");
        CheckApply(data, base + "extra: 1\n", false, "an unknown section");
        CheckApply(data, Replace(base, "  height: 31\n", ""), false, "a missing height");
        CheckApply(data, Replace(base, "  height: 31", "  height: 31\n  size: 10"), false, "a size given twice");
        CheckApply(data, base + "player:\n  size: 10\n  height: 40\n", false, "the player given twice");
        CheckApply(data, "player: [\n", false, "malformed YAML");

        // Changed rules: written back into a copy of the ROM, which reads them again the same
        std::string changed = Replace(base, "size: 8", "size: 10");
        changed = Replace(changed, "height: 31", "height: 40");
        changed = Replace(changed, steps, "[2, 3, 4, 5, 6, 7, 8, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9]");
        CheckApply(data, changed, true, "a changed size, height and fall");
        Rom copy(rom);
        data.RefreshPendingWrites(copy);
        CHECK_MSG(data.WillFitInRom(copy), "us: changed rules fit the ROM");
        data.InjectIntoRom(copy);
        const SpriteData reread(copy);
        CHECK_MSG(reread.GetPhysicsRules() == data.GetPhysicsRules(), "us: the changed rules read back the same");
        const auto names = RoomNames(rom);
        CHECK_MSG(reread.GetEntitySpawnRulesYaml(names) == SpriteData(rom).GetEntitySpawnRulesYaml(names), "us: the spawn rules are kept");
    }

    // An archive's files, but for its entities/physics.yaml, which is the given text
    class PhysicsOverlay : public AssetFiles
    {
    public:
        PhysicsOverlay(const std::filesystem::path& zip, std::string physics)
            : files(zip), physics(std::move(physics))
        {
        }
        std::optional<std::vector<uint8_t>> Read(const std::string& path) const override
        {
            if (path == PATH)
            {
                return std::vector<uint8_t>(physics.begin(), physics.end());
            }
            return files.Read(path);
        }
        std::string GetName() const override
        {
            return files.GetName();
        }
        static constexpr const char* PATH = "entities/physics.yaml";

    private:
        ZipFiles files;
        std::string physics;
    };

    void CheckArchive(const std::filesystem::path& zip)
    {
        const ZipFiles files(zip);
        const std::string yaml = files.ReadText(PhysicsOverlay::PATH);
        const auto open = [&](const std::string& physics)
        {
            return std::make_shared<const AssetSource>(std::make_unique<PhysicsOverlay>(zip, physics));
        };
        CHECK_MSG(open(yaml)->GetPhysicsError().empty(), "the archive's physics.yaml is read");
        const auto refused = [&](const std::string& physics, const std::string& what)
        {
            const std::string error = open(physics)->GetPhysicsError();
            CHECK_MSG(error.find("twice") != std::string::npos, "the archive with " + what + " is refused (" + error + ")");
        };
        const auto height = yaml.find("  height:");
        CHECK_MSG(height != std::string::npos, "the archive's physics.yaml has the player's height");
        if (height != std::string::npos)
        {
            refused(std::string(yaml).insert(height, "  size: 30\n"), "the player's size twice");
        }
        refused(yaml + "player:\n  size: 30\n  height: 99\n", "the player twice");
    }

    // Unchanged sprite data, the spawn rules' tables (6 speeds, 8 drop chance words) and the physics
    // rules included, fits the ROM it came from, and writing it back changes no byte of them
    void CheckUnchangedFits(const Rom& rom, const Release& release)
    {
        SpriteData data(rom);
        Rom copy(rom);
        data.RefreshPendingWrites(copy);
        CHECK_MSG(data.WillFitInRom(copy), Name(release, "unchanged sprite data fits its ROM"));
        data.InjectIntoRom(copy);
        const SpriteData reread(copy);
        const auto names = RoomNames(rom);
        CHECK_MSG(reread.GetEntitySpawnRulesYaml(names) == data.GetEntitySpawnRulesYaml(names) &&
                      reread.GetPhysicsRulesYaml() == data.GetPhysicsRulesYaml(),
                  Name(release, "unchanged rules read back the same"));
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
    for (const Release& release : RELEASES)
    {
        const std::string stem = std::string("landstalker_") + release.name;
        try
        {
            const Rom rom((dir / (stem + ".bin")).string());
            const SpriteData from_rom(rom);
            CheckValues(from_rom.GetPhysicsRules(), release, "the ROM");
            const SpriteData from_asm(dir / (stem + ".asm"));
            CheckValues(from_asm.GetPhysicsRules(), release, "the disassembly");
            CHECK_MSG(from_rom.GetPhysicsRulesYaml() == from_asm.GetPhysicsRulesYaml(), Name(release, "ROM and disassembly YAML agree"));
            CheckRomPatches(rom, release);
            CheckUnchangedFits(rom, release);
            if (std::string(release.name) == "us")
            {
                CheckYaml(rom);
            }
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, Name(release, std::string("threw: ") + e.what()));
        }
    }
    std::printf("physics_read_test: %d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed ? 1 : 0;
}
