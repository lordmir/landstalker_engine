// physics_read_test: liblandstalker's read of the physics rules (SpriteData::GetPhysicsRules, which
// the assets archive's entities/physics.yaml is written from) on the user's ROMs and disassembly,
// design_v3 §4.6 and §9.7:
// - each release's ROM gives §4.6's values and its own collision build options (FIX_COLL_1/2), and
//   the floors' (the Nole staircase's moves, the goddess statue's heal, the ice), and the arrival's
//   (SetPlayerArrivalZ: down a pit, up a ladder, carried up);
// - the disassembly's entry point for the release gives the same YAML;
// - a ROM whose code the read doesn't know (a changed byte in each place it reads) gives no rules,
//   saying why;
// - ApplyPhysicsRulesYaml refuses what the rules can't hold (and keys given twice), changing nothing;
// - changed rules fit the ROM, are written back and read again the same, as is unchanged sprite
//   data (its spawn rules' tables included); and saved to a copy of the disassembly, read again
//   the same;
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
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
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
    constexpr uint16_t PLAYER_TILE_SOURCE = 0x439E; // InitPlayerForRoom: move.w #$439E,(a1)+ (bit 11, the hflip, clear)
    constexpr std::array<uint8_t, SpriteData::FALL_STEP_COUNT> FALL_STEPS = {1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
    constexpr uint8_t FLAT_TOP_SPRITE = 28;
    // HandleNoleStaircase and HandleGoddessStatue (floortypes.asm): the same in every release
    constexpr Rules::StaircaseMove STAIRCASE_UP{8, 0x11, 0x1C, 0x70, 9, 0x90};
    constexpr Rules::StaircaseMove STAIRCASE_DOWN{6, 0x11, 0x1C, 0x70, 2, 0x20};
    constexpr uint16_t STATUE_EFFECT = 5;      // VFX_WHITE_FLASH
    constexpr uint16_t STATUE_HEALTH = 0xFFFF; // all of it (AddHealth caps it)
    constexpr uint16_t STATUE_SOUND = 0x5A;    // SND_HealthRecover2
    // HandleIceNE, SE, SW and NW: the floor types $2A-$2D, the Snow Spikes (8), in every release
    const std::array<Rules::IceFloor, 4> ICE = {{{0x2A, 8}, {0x2B, 8}, {0x2C, 8}, {0x2D, 8}}};
    // Their slides (the input playback's uses.ice)
    constexpr std::array<std::size_t, 4> ICE_SLIDES = {54, 55, 56, 57};
    // SetPlayerArrivalZ (mapload.asm): the same in every release. Down a pit half a level under the
    // room's top (subi.b #$08), falling at $10 (move.w #$10,d2); up a ladder 1 over the floor
    // (addq.b #1); carried up 7 more (addi.b #$07)
    constexpr Rules::Arrival ARRIVAL{8, 0x10, 1, 7};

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
        CHECK_MSG(rules->player_tile_source == PLAYER_TILE_SOURCE, Name(release, what + ": player tile source"));
        CHECK_MSG(rules->fall_steps == FALL_STEPS, Name(release, what + ": fall steps"));
        CHECK_MSG(rules->flat_top_sprite == FLAT_TOP_SPRITE, Name(release, what + ": flat-top sprite"));
        CHECK_MSG(rules->non_hostile_test_blocks_permanent == release.blocks_permanent, Name(release, what + ": FIX_COLL_1"));
        CHECK_MSG(rules->overlapping_player_moves == release.moves, Name(release, what + ": FIX_COLL_2"));
        CHECK_MSG(rules->staircase_up == STAIRCASE_UP, Name(release, what + ": the staircase's way up"));
        CHECK_MSG(rules->staircase_down == STAIRCASE_DOWN, Name(release, what + ": the staircase's way down"));
        CHECK_MSG(rules->statue_effect == STATUE_EFFECT && rules->statue_health == STATUE_HEALTH && rules->statue_sound == STATUE_SOUND,
                  Name(release, what + ": the statue's heal"));
        CHECK_MSG(rules->arrival == ARRIVAL, Name(release, what + ": the arrival"));
        CHECK_MSG(rules->ice == ICE, Name(release, what + ": the ice floors"));
    }

    // The slides' sequences, read from what follows the boots' test in the same handlers
    void CheckIceSlides(const SpriteData& data, const std::string& what)
    {
        const auto& uses = data.GetInputPlaybackUses();
        CHECK_MSG(uses.has_value(), what + ": the input playback's uses are read (" + data.GetInputPlaybackUsesError() + ")");
        if (uses)
        {
            CHECK_MSG((std::array<std::size_t, 4>{uses->ice.ne, uses->ice.se, uses->ice.sw, uses->ice.nw} == ICE_SLIDES),
                      what + ": the ice's slides");
        }
    }

    // Where bytes are in a section of rom (the first), or nullopt
    std::optional<uint32_t> Find(const Rom& rom, const std::string& section, const std::vector<uint8_t>& bytes)
    {
        const auto range = rom.get_section(section);
        for (uint32_t at = range.begin; at + bytes.size() <= range.end; ++at)
        {
            bool same = true;
            for (std::size_t i = 0; i < bytes.size() && same; ++i)
            {
                same = rom.read<uint8_t>(at + static_cast<uint32_t>(i)) == bytes[i];
            }
            if (same)
            {
                return at;
            }
        }
        return std::nullopt;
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
        // InitPlayerForRoom's TileSource reset: another word is read as it is (the archive's value);
        // the andi.w before it, or its own move.w, another instruction gives no rules
        const uint32_t height = rom.get_address(L::PHYS_PLAYER_HEIGHT);
        {
            Rom patched(rom);
            patched.write<uint16_t>(0x4B9E, height + 8);
            const SpriteData data(patched);
            CHECK_MSG(data.GetPhysicsRules() && data.GetPhysicsRules()->player_tile_source == 0x4B9E,
                      Name(release, "another player tile source is read"));
        }
        CheckRefused(rom, release, "a TileSource reset without its andi.w", [&](Rom& r) { r.write<uint16_t>(NOP, height + 2); });
        CheckRefused(rom, release, "a TileSource reset not a move.w to (a1)+", [&](Rom& r) { r.write<uint16_t>(0x3290, height + 6); });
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
        // HandleNoleStaircase's flattened x on the way up (addi.b #$0A,(g_PlayerXFlattened).l), one
        // more than x - z / 16; and its camera y on the way down (addi.w #$230,(g_CameraFineY).l)
        const auto x_flat = Find(rom, L::PHYS_NOLE_STAIRCASE_CODE, {0x06, 0x39, 0x00, 0x0A, 0x00, 0xFF, 0x11, 0x24});
        const auto cam_y = Find(rom, L::PHYS_NOLE_STAIRCASE_CODE, {0x06, 0x79, 0x02, 0x30, 0x00, 0xFF, 0x12, 0x02});
        CHECK_MSG(x_flat && cam_y, Name(release, "the staircase's flattened x and camera y operands are found"));
        if (x_flat && cam_y)
        {
            CheckRefused(rom, release, "a staircase's flattened x not x - z / 16", [&](Rom& r) { r.write<uint8_t>(0x0B, *x_flat + 3); });
            CheckRefused(rom, release, "a staircase's camera y not 16 y + z", [&](Rom& r) { r.write<uint16_t>(0x0231, *cam_y + 2); });
        }
        // HandleGoddessStatue's latch on another floor type (cmpi.b #$2F,d1)
        const auto latch = Find(rom, L::PHYS_GODDESS_STATUE_CODE, {0x0C, 0x01, 0x00, 0x2E});
        CHECK_MSG(latch.has_value(), Name(release, "the statue's latch is found"));
        if (latch)
        {
            CheckRefused(rom, release, "a statue latched on another floor", [&](Rom& r) { r.write<uint8_t>(0x2F, *latch + 3); });
        }
        // The ice handlers' boots test (cmpi.b #ITM_SNOWSPIKES,(g_EquippedBoots).l; beq.s), each in
        // turn: on the ring worn ($FF1151), and a bne.s
        for (const std::string& section : {Landstalker::RomLabels::Combat::ICE_NE_BOOTS_CODE, Landstalker::RomLabels::Combat::ICE_SE_BOOTS_CODE,
                                           Landstalker::RomLabels::Combat::ICE_SW_BOOTS_CODE, Landstalker::RomLabels::Combat::ICE_NW_BOOTS_CODE})
        {
            const auto test = Find(rom, section, {0x0C, 0x39, 0x00, 0x08, 0x00, 0xFF, 0x11, 0x50, 0x67});
            CHECK_MSG(test.has_value(), Name(release, section + " is found"));
            if (test)
            {
                CheckRefused(rom, release, section + " testing another byte", [&](Rom& r) { r.write<uint8_t>(0x51, *test + 7); });
                CheckRefused(rom, release, section + " with a bne.s", [&](Rom& r) { r.write<uint8_t>(0x66, *test + 8); });
            }
        }
        // SetPlayerArrivalZ: its addq.b #1,d1 made an addq.w (the count's opcode, its size bits
        // changed), and its mode test changed (cmpi.b #$01,d0 made #$03)
        const auto addq = Find(rom, L::PHYS_ARRIVAL_CODE, {0x52, 0x01, 0x42, 0x42});
        const auto mode = Find(rom, L::PHYS_ARRIVAL_CODE, {0x0C, 0x00, 0x00, 0x01});
        CHECK_MSG(addq && mode, Name(release, "the arrival's addq and mode test are found"));
        if (addq && mode)
        {
            CheckRefused(rom, release, "an arrival addq.w", [&](Rom& r) { r.write<uint16_t>(0x5241, *addq); });
            CheckRefused(rom, release, "an arrival mode test changed", [&](Rom& r) { r.write<uint8_t>(0x03, *mode + 3); });
        }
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
        CheckApply(data, Replace(base, "tile_source: 0x439E", "tile_source: 0x4B9E"), false, "another tile source (read-only)");
        CheckApply(data, Replace(base, "  tile_source: 0x439E", "  tile_source: 0x10000"), false, "a tile source past its word");
        CheckApply(data, Replace(base, steps, "[1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8]"), false, "16 fall steps");
        CheckApply(data, Replace(base, steps, "[0, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8]"), false, "a fall step of 0");
        CheckApply(data, Replace(base, "SpriteGfx028", "SpriteGfx027"), false, "another flat-top sprite (read-only)");
        CheckApply(data, Replace(base, "non_hostile_test_blocks_permanent: true", "non_hostile_test_blocks_permanent: false"), false,
                   "another FIX_COLL_1 (read-only)");
        CheckApply(data, Replace(base, "overlapping_player_moves: test_non_hostile", "overlapping_player_moves: untested"), false,
                   "another FIX_COLL_2 (read-only)");
        CheckApply(data, base + "extra: 1\n", false, "an unknown section");
        CheckApply(data, Replace(base, "  height: 31\n", ""), false, "a missing height");
        {
            const auto at = base.find("  tile_source:");
            CHECK_MSG(at != std::string::npos, "us: the physics YAML gives the player's tile source");
            if (at != std::string::npos)
            {
                CheckApply(data, std::string(base).erase(at, base.find('\n', at) + 1 - at), false, "a missing tile source");
            }
        }
        CheckApply(data, Replace(base, "  height: 31", "  height: 31\n  size: 10"), false, "a size given twice");
        CheckApply(data, base + "player:\n  size: 10\n  height: 40\n", false, "the player given twice");
        CheckApply(data, "player: [\n", false, "malformed YAML");
        // The floors: a staircase move the code can't hold, keys missing or unknown, values past
        // what their operands hold
        const std::string up = "up: {sub_y: 8, x: 17, y: 28, z: 112, level: 9, floor: 144}";
        const std::string down = "down: {sub_y: 6, x: 17, y: 28, z: 112, level: 2, floor: 32}";
        const std::string statue = "goddess_statue: {effect: 5, health: 0xffff, sound: 0x5a}";
        CheckApply(data, Replace(base, up, "up: {sub_y: 8, x: 17, y: 28, z: 120, level: 9, floor: 144}"), false,
                   "a staircase z not a multiple of 16");
        CheckApply(data, Replace(base, down, "down: {sub_y: 6, x: 17, y: 28, z: 288, level: 2, floor: 32}"), false,
                   "a staircase z over 16 x");
        CheckApply(data, Replace(base, up, "up: {sub_y: 8, x: 17, y: 250, z: 112, level: 9, floor: 144}"), false,
                   "a staircase y + z / 16 over 255");
        CheckApply(data, Replace(base, down, "down: {sub_y: 6, x: 17, y: 0, z: 0, level: 2, floor: 32}"), false,
                   "a staircase heightmap move below 0");
        CheckApply(data, Replace(base, up, "up: {sub_y: 256, x: 17, y: 28, z: 112, level: 9, floor: 144}"), false,
                   "a staircase sub-position over a byte");
        CheckApply(data, Replace(base, up, "up: {sub_y: 8, x: 17, y: 28, z: 112, floor: 144}"), false, "a staircase move without its level");
        CheckApply(data, Replace(base, statue, "goddess_statue: {effect: 5, health: 0x10000, sound: 0x5a}"), false,
                   "a statue's health over a word");
        CheckApply(data, Replace(base, statue, "goddess_statue: {effect: 5, health: 0xffff}"), false, "a statue without its sound");
        CheckApply(data, Replace(base, statue, statue + "\n  mud: {}"), false, "an unknown floor");
        const std::string ice_ne = "ne: {floor: 0x2a, blocked_by: 8}", ice_nw = "nw: {floor: 0x2d, blocked_by: 8}";
        CheckApply(data, Replace(base, ice_ne, "ne: {floor: 0x2b, blocked_by: 8}"), false, "another ice floor (read-only)");
        CheckApply(data, Replace(base, ice_ne, "ne: {floor: 0x2a}"), false, "an ice floor without its boots");
        CheckApply(data, Replace(base, ice_ne, "ne: {floor: 0x2a, blocked_by: 256}"), false, "an ice floor's boots over a byte");
        CheckApply(data, Replace(base, "\n    " + ice_nw, ""), false, "three ice floors");
        CheckApply(data, Replace(base, "floors:", "floorz:"), false, "no floors");
        // The arrival: an addq's count (1-8), bytes, its keys
        const std::string arrival = "arrival: {pit_drop: 8, pit_fall_rate: 0x10, climb_lift: 1, elevator_lift: 7}";
        CheckApply(data, Replace(base, arrival, "arrival: {pit_drop: 8, pit_fall_rate: 0x10, climb_lift: 0, elevator_lift: 7}"), false,
                   "a ladder's lift of 0");
        CheckApply(data, Replace(base, arrival, "arrival: {pit_drop: 8, pit_fall_rate: 0x10, climb_lift: 9, elevator_lift: 7}"), false,
                   "a ladder's lift of 9");
        CheckApply(data, Replace(base, arrival, "arrival: {pit_drop: 256, pit_fall_rate: 0x10, climb_lift: 1, elevator_lift: 7}"), false,
                   "a pit's drop over a byte");
        CheckApply(data, Replace(base, arrival, "arrival: {pit_drop: 8, pit_fall_rate: 0x10, climb_lift: 1}"), false,
                   "an arrival without its elevator lift");
        CheckApply(data, Replace(base, arrival, "arrivals: {}"), false, "no arrival");

        // Changed rules: written back into a copy of the ROM, which reads them again the same
        std::string changed = Replace(base, "size: 8", "size: 10");
        changed = Replace(changed, "height: 31", "height: 40");
        changed = Replace(changed, steps, "[2, 3, 4, 5, 6, 7, 8, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9]");
        changed = Replace(changed, up, "up: {sub_y: 10, x: 20, y: 30, z: 160, level: 10, floor: 160}");
        changed = Replace(changed, down, "down: {sub_y: 4, x: 3, y: 1, z: 48, level: 1, floor: 16}");
        changed = Replace(changed, statue, "goddess_statue: {effect: 4, health: 0x100, sound: 0x5b}");
        changed = Replace(changed, arrival, "arrival: {pit_drop: 24, pit_fall_rate: 3, climb_lift: 8, elevator_lift: 2}");
        changed = Replace(changed, ice_ne, "ne: {floor: 0x2a, blocked_by: 6}");
        changed = Replace(changed, ice_nw, "nw: {floor: 0x2d, blocked_by: 0}");
        CheckApply(data, changed, true, "a changed size, height, fall, floors and arrival");
        const auto& applied = *data.GetPhysicsRules();
        CHECK_MSG(applied.staircase_up == (Rules::StaircaseMove{10, 20, 30, 160, 10, 160}) &&
                      applied.staircase_down == (Rules::StaircaseMove{4, 3, 1, 48, 1, 16}) && applied.statue_effect == 4 &&
                      applied.statue_health == 0x100 && applied.statue_sound == 0x5B,
                  "us: the changed floors are applied");
        CHECK_MSG(applied.arrival == (Rules::Arrival{24, 3, 8, 2}), "us: the changed arrival is applied");
        CHECK_MSG(applied.ice == (std::array<Rules::IceFloor, 4>{{{0x2A, 6}, {0x2B, 8}, {0x2C, 8}, {0x2D, 0}}}), "us: the changed ice is applied");
        Rom copy(rom);
        data.RefreshPendingWrites(copy);
        CHECK_MSG(data.WillFitInRom(copy), "us: changed rules fit the ROM");
        data.InjectIntoRom(copy);
        const SpriteData reread(copy);
        CHECK_MSG(reread.GetPhysicsRules() == data.GetPhysicsRules(), "us: the changed rules read back the same");
        CheckIceSlides(reread, "us, with other boots on the ice");
        CHECK_MSG(copy.read<uint16_t>(rom.get_address(L::PHYS_PLAYER_HEIGHT) + 8) == PLAYER_TILE_SOURCE &&
                      reread.GetPhysicsRules()->player_tile_source == PLAYER_TILE_SOURCE,
                  "us: the player's tile source is kept");
        // A ladder's lift of 8: the addq's count bits 0 (addq.b #8,d1 = $5001)
        const auto addq8 = Find(copy, L::PHYS_ARRIVAL_CODE, {0x50, 0x01, 0x42, 0x42});
        CHECK_MSG(addq8.has_value(), "us: a ladder's lift of 8 is written as addq.b #8,d1 ($5001)");
        const auto names = RoomNames(rom);
        CHECK_MSG(reread.GetEntitySpawnRulesYaml(names) == SpriteData(rom).GetEntitySpawnRulesYaml(names), "us: the spawn rules are kept");
    }

    // The disassembly's sources for one release, in a temporary directory removed when done
    class DisassemblyCopy
    {
    public:
        DisassemblyCopy(const std::filesystem::path& dir, const std::string& stem)
            : root(std::filesystem::temp_directory_path() /
                   ("physics_read_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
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

    // Changed floors saved to a copy of the disassembly (floortypes.asm) read back the same, the
    // statue's effect and sound written as their constants; unchanged, the file is as it was
    void CheckAsmSave(const std::filesystem::path& dir)
    {
        const DisassemblyCopy copy(dir, "landstalker_us");
        const auto asm_file = copy.root / "landstalker_us.asm";
        const auto floor_file = copy.root / Landstalker::RomLabels::Sprites::PHYS_FLOOR_FILE;
        const std::string original = ReadText(floor_file);
        {
            SpriteData sprites(asm_file);
            CHECK_MSG(sprites.Save(copy.root), "us asm: unchanged sprite data is saved");
            CHECK_MSG(ReadText(floor_file) == original, "us asm: unchanged floors leave floortypes.asm as it was");
        }
        SpriteData sprites(asm_file);
        std::string yaml = sprites.GetPhysicsRulesYaml();
        yaml = Replace(yaml, "up: {sub_y: 8, x: 17, y: 28, z: 112, level: 9, floor: 144}",
                       "up: {sub_y: 10, x: 20, y: 30, z: 160, level: 10, floor: 160}");
        yaml = Replace(yaml, "goddess_statue: {effect: 5, health: 0xffff, sound: 0x5a}",
                       "goddess_statue: {effect: 4, health: 0x100, sound: 0x5b}");
        yaml = Replace(yaml, "arrival: {pit_drop: 8, pit_fall_rate: 0x10, climb_lift: 1, elevator_lift: 7}",
                       "arrival: {pit_drop: 24, pit_fall_rate: 0x10, climb_lift: 5, elevator_lift: 7}");
        yaml = Replace(yaml, "se: {floor: 0x2b, blocked_by: 8}", "se: {floor: 0x2b, blocked_by: 6}");
        std::string error;
        CHECK_MSG(sprites.ApplyPhysicsRulesYaml(yaml, &error), "us asm: changed floors are accepted (" + error + ")");
        CHECK_MSG(sprites.Save(copy.root), "us asm: the sprite data is saved");
        const SpriteData again(asm_file);
        CHECK_MSG(again.GetPhysicsRules() == sprites.GetPhysicsRules(), "us asm: the changed floors read back the same");
        CheckIceSlides(again, "us asm, with other boots on the ice");
        const std::string floortypes = ReadText(floor_file);
        const auto ice_se = floortypes.find("HandleIceSE:");
        CHECK_MSG(ice_se != std::string::npos && floortypes.find("cmpi.b\t#ITM_IRONBOOTS,(g_EquippedBoots).l", ice_se) <
                                                     floortypes.find("HandleIceSW:"),
                  "us asm: the ice's boots are written as their constant");
        CHECK_MSG(floortypes.find("move.w\t#VFX_BLACK_FLASH,d0") != std::string::npos,
                  "us asm: the statue's effect is written as its constant");
        CHECK_MSG(floortypes.find("dc.w SND_DogTransform") != std::string::npos, "us asm: the statue's sound is written as its constant");
        CHECK_MSG(floortypes.find("subi.w\t#$0280,(g_CameraFineY).l") != std::string::npos &&
                      floortypes.find("addi.w\t#$230,(g_CameraFineY).l") != std::string::npos,
                  "us asm: the staircase's way up is rewritten, its way down kept");
        const std::string mapload = ReadText(copy.root / Landstalker::RomLabels::Sprites::PHYS_PLAYER_FILE);
        CHECK_MSG(mapload.find("subi.b\t#$18,d1") != std::string::npos && mapload.find("addq.b\t#$05,d1") != std::string::npos &&
                      mapload.find("move.w\t#$10,d2") != std::string::npos && mapload.find("addi.b\t#$07,d1") != std::string::npos,
                  "us asm: the arrival's pit drop and ladder lift are rewritten, the rest kept");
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
        CHECK_MSG(open(yaml)->GetPhysicsError().empty() && open(yaml)->GetPhysicsRules().player_tile_source == 0x439E,
                  "the archive's player tile source is InitPlayerForRoom's");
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
        // The floors: the engine's own limits (an effect it has, a sound in a byte) and keys
        const auto statue = yaml.find("goddess_statue: {effect: 5, health: 0xffff, sound: 0x5a}");
        CHECK_MSG(statue != std::string::npos, "the archive's physics.yaml has the statue's heal");
        const auto refuses = [&](const std::string& from, const std::string& to, const std::string& what)
        {
            const auto at = yaml.find(from);
            CHECK_MSG(at != std::string::npos, "the archive's physics.yaml has " + from);
            if (at != std::string::npos)
            {
                const std::string error = open(std::string(yaml).replace(at, from.size(), to))->GetPhysicsError();
                CHECK_MSG(!error.empty(), "the archive with " + what + " is refused");
            }
        };
        refuses("effect: 5", "effect: 99", "a statue effect the engine hasn't");
        refuses("tile_source: 0x439E", "tile_source: 0x10000", "a player tile source past a word");
        refuses("tile_source: 0x439E", "", "no player tile source");
        refuses("tile_source: 0x439E", "tile_source: 0x439E\n  tile_source: 0x439E", "the player tile source twice");
        refuses("sound: 0x5a", "sound: 0x100", "a statue sound over a byte");
        refuses("z: 112, level: 9", "z: 70000, level: 9", "a staircase z over a word");
        refuses("floors:", "floorz:", "no floors");
        refuses("goddess_statue:", "goddess_statues:", "no statue");
        const std::string ice_ne = "ne: {floor: 0x2a, blocked_by: 8}";
        refuses("  ice:", "  snow:", "a floor the engine doesn't know");
        const auto ice_at = yaml.find("\n  ice:");
        const auto ice_end = ice_at == std::string::npos ? ice_at : yaml.find('\n', yaml.find("nw: {", ice_at));
        CHECK_MSG(ice_end != std::string::npos, "the archive's physics.yaml has the ice floors");
        if (ice_end != std::string::npos)
        {
            const std::string error = open(std::string(yaml).erase(ice_at, ice_end - ice_at))->GetPhysicsError();
            CHECK_MSG(error.find("lacks ice") != std::string::npos, "the archive with no ice is refused (" + error + ")");
        }
        refuses(ice_ne, "", "three ice floors");
        refuses(ice_ne, "ne: {floor: 0x2a}", "an ice floor without its boots");
        refuses(ice_ne, "ne: {floor: 0x2b, blocked_by: 8}", "two ways on one ice floor");
        refuses(ice_ne, "ne: {floor: 0x10, blocked_by: 8}", "ice on the spikes' floor");
        refuses(ice_ne, "ne: {floor: 0x40, blocked_by: 8}", "an ice floor type past 63");
        refuses(ice_ne, "ne: {floor: 0x2a, blocked_by: 256}", "ice boots over a byte");
        const auto accepted = open(Replace(yaml, "effect: 5", "effect: 6"));
        CHECK_MSG(accepted->GetPhysicsError().empty() && accepted->GetPhysicsRules().statue_effect == 6,
                  "the archive with another statue effect is read");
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
            CheckIceSlides(from_rom, Name(release, "the ROM"));
            CheckIceSlides(from_asm, Name(release, "the disassembly"));
            CHECK_MSG(from_asm.GetPhysicsRulesError().empty(), Name(release, "the disassembly's physics: " + from_asm.GetPhysicsRulesError()));
            CHECK_MSG(from_rom.GetPhysicsRulesYaml() == from_asm.GetPhysicsRulesYaml(), Name(release, "ROM and disassembly YAML agree"));
            CheckRomPatches(rom, release);
            CheckUnchangedFits(rom, release);
            if (std::string(release.name) == "us")
            {
                CheckYaml(rom);
                CheckAsmSave(dir);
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
