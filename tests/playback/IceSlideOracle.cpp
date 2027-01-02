// ice_slide_oracle_test: the ice floors (HandleIceNE, SE, SW and NW, floortypes.asm:458-500). The
// engine's Player (BeginTick, then ReadControls), with the archive's physics.yaml and
// input_playback.yaml, against the reference model's HandleIce (reference/damage_model.h) and
// ProcessControlScript and, given the releases' ROMs, against each ROM's own ProcessFloorType and
// ProcessControlScript (its pads' reads emulated) run on the 68000 interpreter
// (conditions/m68k/Cpu.h), found in each ROM by their code. Compared after every frame: the playback
// word and its offset, g_Controller1State, whether the pad was read, and g_RNG's change.
//
// Each frame, at random: the floor type under the player (ice, or one the game does nothing on), the
// boots worn (0, 5-8 or any byte), their height, the hurt timer, the pads, g_PlayerAnimation, the
// paralysis; and between frames a sequence started, a lock, a stop or a word written. Each way's slide
// must have been started, blocked by the boots, and kept back by a playback and by a lock.
// With a ROM, also: liblandstalker's floors.ice and uses.ice read from it are the archive's.
//
// Usage: ice_slide_oracle_test [--archive RELEASE=archive.zip --rom RELEASE=rom.bin]...
// Without arguments (ctest): the engine's against the model's, on the fixture's playback table. The
// archives and ROMs are the user's, given as arguments. Exits 1 if a check fails.
#include "Check.h"
#include "PlaybackFixture.h"
#include "RomRoutines.h"

#include "AssetSource.h"
#include "ControllerEntropy.h"
#include "Player.h"
#include "damage_model.h"

#include <landstalker/main/Rom.h>
#include <landstalker/main/SpriteData.h>

#include <array>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace
{
    using namespace rom_routines;

    constexpr int FRAMES = 60000;
    // The other RAM the ice floors' dispatch and handlers read, or mustn't
    constexpr uint32_t PLAYER_GROUND_TYPE = 0xFF5423;
    constexpr uint32_t EQUIPPED_BOOTS = 0xFF1150;
    constexpr uint32_t PLAYER_HURT_TIMER = 0xFF1142;
    constexpr uint8_t FLOOR_ICE_NE = 0x2A, FLOOR_ICE_NW = 0x2D;
    constexpr uint8_t SNOW_SPIKES = 8;

    struct Input
    {
        uint8_t ground = 0; // Player_GroundType, its top two bits set or not
        uint8_t boots = 0;  // g_EquippedBoots
        int z = 0;
        bool hurt = false;  // g_PlayerHurtTimer not 0
        uint8_t h = 0;      // d6's high byte as the frame starts
        uint8_t pad1 = 0;
        uint8_t pad2 = 0;
        bool animation = false; // g_PlayerAnimation not 0
        bool paralysed = false;
    };

    struct Result
    {
        uint16_t word = 0;
        uint32_t offset = 0;
        uint8_t controller1 = 0;
        bool read = false;
        uint16_t rng_added = 0;
        bool operator==(const Result&) const = default;
    };

    std::string Show(const Result& r)
    {
        char text[112];
        std::snprintf(text, sizeof(text), "W $%04X offset $%X controls $%02X %s g_RNG +$%04X", r.word, r.offset, r.controller1,
                      r.read ? "read" : "unread", r.rng_added);
        return text;
    }

    class Side
    {
    public:
        virtual ~Side() = default;
        virtual void Start(uint8_t k) = 0;
        virtual void Write(uint16_t word) = 0; // A lock ($00FE), a stop (0) or any word
        virtual Result Frame(const Input& in) = 0;
    };

    Joypad Pad(uint8_t buttons)
    {
        Joypad pad;
        pad.up = buttons & 0x01;
        pad.down = buttons & 0x02;
        pad.left = buttons & 0x04;
        pad.right = buttons & 0x08;
        pad.b = buttons & 0x10;
        pad.c = buttons & 0x20;
        pad.a = buttons & 0x40;
        pad.start = buttons & 0x80;
        return pad;
    }

    class EngineSide : public Side
    {
    public:
        EngineSide(const PhysicsRules& physics, const InputPlaybackRules& playback) : player(physics, playback)
        {
            // A flat room of 9x9 cells at level 0
            room.info.index = room.info.original = 1;
            room.map.heightmap_width = room.map.heightmap_height = 9;
            room.map.heightmap.assign(81, 0);
            player.Enter(room, EntityPosition{16, 16, 8, 8, 0, Facing::NORTH_EAST});
        }
        void Start(uint8_t k) override { CHECK(player.GetPlayback().Start(k, {ControllerPlayback::Owner::Kind::SCENARIO})); }
        void Write(uint16_t word) override { player.GetPlayback().SetWord(word, {ControllerPlayback::Owner::Kind::SCENARIO}); }
        Result Frame(const Input& in) override
        {
            room.map.heightmap.assign(81, in.ground);
            player.SetMap(room.map);
            player.SetPosition(EntityPosition{16, 16, 8, 8, in.z, Facing::NORTH_EAST});
            player.RefreshGround();
            player.SetCombatGates(in.hurt, in.boots);
            player.SetInputLocked(in.animation);
            player.SetStatusInput(in.paralysed, nullptr);
            CHECK(!player.BeginTick());
            player.ReadControls(Pad(in.pad1));
            Result r;
            r.word = player.GetPlaybackWord();
            r.offset = player.GetPlayback().Offset();
            r.controller1 = player.GetControls();
            r.read = player.ReadPad();
            // (The session's read of it: RoomSession::RunGameFrame)
            r.rng_added = r.read ? ControllerEntropy::Add(in.h, in.pad1, in.pad2) : uint16_t{0};
            return r;
        }

    private:
        RoomGraphics room;
        Player player;
    };

    class ModelSide : public Side
    {
    public:
        explicit ModelSide(std::vector<uint8_t> table) { r.inputPlayback = std::move(table); }
        void Start(uint8_t k) override { lsgm::PlaybackInput(r, k); }
        void Write(uint16_t word) override { r.controllerPlayback = word; }
        Result Frame(const Input& in) override
        {
            lsdm::DamageRam damage;
            damage.equippedBoots = in.boots;
            r.sb(lsgm::kPlayer + lsgm::off::GroundType, in.ground);
            r.playerHurtTimer = in.hurt ? 1 : 0;
            r.playerAnimation = in.animation ? 1 : 0;
            r.playerStatus = in.paralysed ? STATUS_PARALYSIS_BIT : 0;
            r.controller2 = in.pad2;
            r.d6 = static_cast<uint16_t>(in.h << 8);
            r.rngAdded = 0;
            lsdm::HandleIce(r, damage);
            lsgm::ProcessControlScript(r, in.pad1);
            return Result{r.controllerPlayback, r.inputPlaybackAddr, r.controller1, r.rngAdded != 0, r.rngAdded};
        }

    private:
        lsgm::Ram r;
    };

    struct Routines
    {
        uint32_t playback_input = 0, process_control_script = 0, process_floor_type = 0, table = 0;
    };

    std::optional<Routines> Find(const std::vector<uint8_t>& rom, const std::string& release)
    {
        // ProcessFloorType (floortypes.asm:4-8): move.b (Player_GroundType).l,d0; andi.w #$3F,d0;
        // lsl.b #2,d0; jmp FloorTypeDispatch(pc,d0.w)
        const std::vector<int> dispatch = {0x10, 0x39, 0x00, 0xFF, 0x54, 0x23, 0x02, 0x40, 0x00, 0x3F, 0xE5, 0x08, 0x4E, 0xFB, 0x00, -1};
        const auto input = FindOnce(rom, PLAYBACK_INPUT, release, "PlaybackInput");
        const auto control = FindOnce(rom, PROCESS_CONTROL_SCRIPT, release, "ProcessControlScript");
        const auto floor = FindOnce(rom, dispatch, release, "ProcessFloorType");
        if (!input || !control || !floor)
        {
            return std::nullopt;
        }
        return Routines{*input, *control, *floor, PlaybackTable(rom, *input)};
    }

    class RomSide : public Side
    {
    public:
        RomSide(const std::vector<uint8_t>& rom, const Routines& at_) : at(at_), program(rom), bus(rom), cpu(program, bus)
        {
            // g_InputPlaybackAddr at the table's start, as the other sides' offset 0
            bus.Write(INPUT_PLAYBACK_ADDR, 4, at.table);
        }
        void Start(uint8_t k) override
        {
            cpu.d[0] = k;
            Call(cpu, at.playback_input);
        }
        void Write(uint16_t word) override { bus.Write(CONTROLLER_PLAYBACK, 2, word); }
        Result Frame(const Input& in) override
        {
            bus.Write(PLAYER_GROUND_TYPE, 1, in.ground);
            bus.Write(EQUIPPED_BOOTS, 1, in.boots);
            bus.Write(PLAYER_HURT_TIMER, 1, in.hurt ? 1 : 0);
            bus.Write(PLAYER_ANIMATION, 1, in.animation ? 1 : 0);
            bus.Write(PLAYER_STATUS, 1, in.paralysed ? STATUS_PARALYSIS_BIT : 0);
            bus.pad[0] = in.pad1;
            bus.pad[1] = in.pad2;
            bus.pad_reads = 0;
            cpu.d[6] = static_cast<uint32_t>(in.h) << 8;
            const uint16_t rng = static_cast<uint16_t>(bus.Read(RNG, 2));
            Call(cpu, at.process_floor_type);
            Call(cpu, at.process_control_script);
            Result r;
            r.word = static_cast<uint16_t>(bus.Read(CONTROLLER_PLAYBACK, 2));
            r.offset = bus.Read(INPUT_PLAYBACK_ADDR, 4) - at.table;
            r.controller1 = static_cast<uint8_t>(bus.Read(CONTROLLER1, 1));
            r.read = bus.pad_reads != 0;
            r.rng_added = static_cast<uint16_t>(bus.Read(RNG, 2) - rng);
            return r;
        }

    private:
        Routines at;
        m68k::Program program;
        Machine bus;
        m68k::Cpu cpu;
    };

    struct Sides
    {
        std::vector<std::unique_ptr<Side>> sides;
        std::vector<std::string> names;
    };

    Input RandomInput(std::mt19937& rng, uint8_t ground)
    {
        Input in;
        in.ground = ground;
        constexpr uint8_t BOOTS[] = {0, 0, 5, 6, 7, SNOW_SPIKES, SNOW_SPIKES};
        const std::size_t pick = rng() % (std::size(BOOTS) + 1);
        in.boots = pick < std::size(BOOTS) ? BOOTS[pick] : static_cast<uint8_t>(rng());
        in.z = rng() % 2 ? static_cast<int>(rng() % 100) : 0;
        in.hurt = rng() % 3 == 0;
        in.h = static_cast<uint8_t>(rng() % 9);
        in.pad1 = rng() % 3 ? static_cast<uint8_t>(rng()) : 0;
        in.pad2 = rng() % 4 ? 0 : static_cast<uint8_t>(rng());
        in.animation = rng() % 10 == 0;
        in.paralysed = rng() % 6 == 0;
        return in;
    }

    // What the frames on each way's ice covered
    struct Coverage
    {
        int slid = 0, blocked = 0, playing = 0, locked = 0;
    };

    // Frames at random on every side, comparing each; to the first difference
    void Run(Sides& s, std::size_t sequences, uint32_t seed, const std::string& name)
    {
        std::array<Coverage, 4> covered{};
        std::mt19937 rng(seed);
        uint16_t word = 0; // As the frame starts
        uint8_t ground = 0;
        for (int frame = 0; frame < FRAMES; ++frame)
        {
            const uint32_t operation = rng() % 100;
            const auto k = static_cast<uint8_t>(rng() % sequences);
            const auto written = static_cast<uint16_t>(rng());
            for (auto& side : s.sides)
            {
                if (operation < 2)
                {
                    side->Start(k);
                }
                else if (operation < 7)
                {
                    // (Mostly stops: a lock or a long sequence would last)
                    side->Write(operation < 3 ? ControllerPlayback::LOCK_WORD : operation < 4 ? written : uint16_t{0});
                }
            }
            if (operation < 7)
            {
                word = operation < 2 ? uint16_t{1} : operation < 3 ? ControllerPlayback::LOCK_WORD : operation < 4 ? written : uint16_t{0};
            }
            // The same floor for some frames, so that slides end on ice and off it
            if (rng() % 6 == 0)
            {
                constexpr uint8_t PLAIN[] = {0x00, 0x0E, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18};
                ground = rng() % 4 ? static_cast<uint8_t>(FLOOR_ICE_NE + rng() % 4) : PLAIN[rng() % std::size(PLAIN)];
                ground = static_cast<uint8_t>(ground | (rng() % 4) << 6); // The bits the dispatch masks off
            }
            const Input in = RandomInput(rng, ground);
            std::vector<Result> results;
            for (auto& side : s.sides)
            {
                results.push_back(side->Frame(in));
            }
            const uint8_t type = ground & 0x3F;
            if (type >= FLOOR_ICE_NE && type <= FLOOR_ICE_NW)
            {
                Coverage& c = covered[type - FLOOR_ICE_NE];
                const bool spikes = in.boots == SNOW_SPIKES;
                c.blocked += spikes && word == 0;
                c.slid += !spikes && word == 0;
                c.playing += !spikes && word != 0 && word != ControllerPlayback::LOCK_WORD;
                c.locked += !spikes && word == ControllerPlayback::LOCK_WORD;
            }
            bool same = true;
            for (std::size_t i = 1; i < results.size(); ++i)
            {
                if (results[i] != results[0])
                {
                    CHECK_MSG(false, name + " frame " + std::to_string(frame) + " (floor " + m68k::Hex(ground) + ", boots " +
                                         std::to_string(in.boots) + ", W " + m68k::Hex(word) + "): " + s.names[0] + " " + Show(results[0]) +
                                         ", " + s.names[i] + " " + Show(results[i]));
                    same = false;
                }
            }
            if (!same)
            {
                return;
            }
            CHECK(true);
            word = results[0].word;
        }
        for (std::size_t way = 0; way < covered.size(); ++way)
        {
            const Coverage& c = covered[way];
            CHECK_MSG(c.slid > 50 && c.blocked > 50 && c.playing > 50 && c.locked > 50,
                      name + " way " + std::to_string(way) + ": " + std::to_string(c.slid) + " slides, " + std::to_string(c.blocked) +
                          " blocked, " + std::to_string(c.playing) + " under a playback, " + std::to_string(c.locked) + " under a lock");
        }
    }

    // liblandstalker's read of the ROM, its floors and slides, is what the archive holds
    void CheckData(const std::string& rom_path, const PhysicsRules& physics, const InputPlaybackRules& playback, const std::string& name)
    {
        const Landstalker::SpriteData sprites{Landstalker::Rom(rom_path)};
        const auto rules = sprites.GetPhysicsRules();
        const auto uses = sprites.GetInputPlaybackUses();
        CHECK_MSG(rules && uses, name + ": the ROM's ice floors and slides are read");
        if (!rules || !uses)
        {
            return;
        }
        for (std::size_t way = 0; way < physics.ice.size(); ++way)
        {
            CHECK_MSG(physics.ice[way].floor == rules->ice[way].floor && physics.ice[way].blocked_by == rules->ice[way].blocked_by,
                      name + ": floors.ice, way " + std::to_string(way));
        }
        CHECK_MSG(playback.ice.ne == uses->ice.ne && playback.ice.se == uses->ice.se && playback.ice.sw == uses->ice.sw &&
                      playback.ice.nw == uses->ice.nw,
                  name + ": uses.ice");
    }

    int Usage()
    {
        std::printf("usage: ice_slide_oracle_test [--archive RELEASE=archive.zip --rom RELEASE=rom.bin]...\n");
        return 1;
    }
}

int main(int argc, char** argv)
{
    std::map<std::string, std::string> archives, roms;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        const std::string pair = i + 1 < argc ? argv[i + 1] : "";
        const auto eq = pair.find('=');
        if ((arg != "--archive" && arg != "--rom") || eq == std::string::npos)
        {
            return Usage();
        }
        (arg == "--archive" ? archives : roms)[pair.substr(0, eq)] = pair.substr(eq + 1);
        ++i;
    }
    {
        // Without data: the game's floors and boots (the same in every release)
        PhysicsRules physics;
        physics.player_size = 8;
        physics.player_height = 31;
        physics.ice = {{{FLOOR_ICE_NE, SNOW_SPIKES}, {0x2B, SNOW_SPIKES}, {0x2C, SNOW_SPIKES}, {FLOOR_ICE_NW, SNOW_SPIKES}}};
        const InputPlaybackRules playback = MakeInputPlayback();
        Sides s;
        s.sides.push_back(std::make_unique<EngineSide>(physics, playback));
        s.names.push_back("engine");
        s.sides.push_back(std::make_unique<ModelSide>(Pack(playback)));
        s.names.push_back("model");
        Run(s, playback.sequences.size(), 0x5EED, "(no ROM)");
    }
    for (const auto& [release, rom_path] : roms)
    {
        const int before = check::failed;
        const std::vector<uint8_t> rom = ReadFile(rom_path);
        const auto at = Find(rom, release);
        const auto archive = archives.find(release);
        CHECK_MSG(at && archive != archives.end(), release + ": its archive, and its ROM's routines");
        if (!at || archive == archives.end())
        {
            continue;
        }
        try
        {
            const auto source = OpenAssetSource(archive->second);
            const PhysicsRules physics = source->GetPhysicsRules();
            const InputPlaybackRules playback = source->GetInputPlaybackRules();
            CheckData(rom_path, physics, playback, release);
            Sides s;
            s.sides.push_back(std::make_unique<EngineSide>(physics, playback));
            s.names.push_back("engine");
            s.sides.push_back(std::make_unique<ModelSide>(Pack(playback)));
            s.names.push_back("model");
            s.sides.push_back(std::make_unique<RomSide>(rom, *at));
            s.names.push_back("ROM");
            Run(s, playback.sequences.size(), 0xC0FFEE, release);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, release + ": " + e.what());
        }
        std::printf("%s %s: ProcessFloorType at %s, ProcessControlScript at %s\n", check::failed == before ? "ok  " : "FAIL", release.c_str(),
                    m68k::Hex(at->process_floor_type, 6).c_str(), m68k::Hex(at->process_control_script, 6).c_str());
    }
    std::printf("%d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed ? 1 : 0;
}
