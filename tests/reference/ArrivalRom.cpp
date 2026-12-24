// arrival_rom_test: the reference model's SetPlayerArrivalZ (game_model.h, mapload.asm:194-243) and
// the InitSpritePositions after it (loadroomsprites.asm:551-597) against each release's ROM's own
// code, run on the 68000 interpreter of the WaitForCondition oracle (conditions/m68k/Cpu.h): the
// player's Z, HitBoxZEnd, FallRate and FloorHeight after each, from random states (the arrival
// modes 0-3 and others, the room's top and the room left's, the player's height above the floor,
// the heightmap's cells under them, their fall rate and floor). As LoadRoom_0 runs them (:167-171):
// CalcSpriteHitbox on the player, SetPlayerArrivalZ, then InitSpritePositions (here with no sprite).
// And by hand: a pit into a room whose top is level 0 leaves the head $0016 (_zApply's byte add,
// :239-240), which InitSpritePositions' CalcSpriteHitbox (:563) replaces with $0116 (a word add)
// before anything reads it, as the engine has it (Player::ResetBody).
//
// The routines are found in each ROM by their code, not their addresses (which differ between
// releases): SetPlayerArrivalZ's start (clr.w d1; move.b (g_RoomMaxHeight).l,d1; move.w #$10,d2;
// subi.b #8,d1; cmpi.b #1,d0; beq.w; movem.w d0/d3,-(sp); lea (Player_X).l,a0; move.w #$FFFF,d7;
// bsr.w), whose g_RoomMaxHeight and Player_X it reads; InitSpritePositions' (lea (Player_X).l,a1;
// move.w #15,d7; move.b (a1),d0; bmi.s; movem.w d7,-(sp); cmpi.b #$7F,d0; beq.s; movem.l a1,-(sp)
// twice; bsr.s CalcSpriteHitbox), whose bsr.s names CalcSpriteHitbox. The heightmap is at
// g_HeightMap ($FFD192, the model's kHeightMapLo).
//
// Usage: arrival_rom_test <rom> [<rom> ...] (the six releases' ROMs, the user's: not run by ctest).
// Exits 1 if a check fails or a ROM's routines can't be found.
#include "game_model.h"
#include "m68k/Cpu.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace
{
    using namespace lsgm;

    constexpr uint32_t RETURN_SENTINEL = 0xF00000; // No code lives there: a run ends at the rts to it
    constexpr long MAX_STEPS = 1000000;
    constexpr uint32_t HEIGHTMAP = 0xFF0000 | kHeightMapLo;
    constexpr int RANDOM_STATES = 20000;

    int failures = 0;

    struct Routines
    {
        uint32_t set_arrival_z = 0, init_positions = 0, calc_hitbox = 0;
        uint32_t room_max_height = 0, player_x = 0;
    };

    uint32_t Long(const std::vector<uint8_t>& rom, std::size_t at)
    {
        return static_cast<uint32_t>(rom[at] << 24 | rom[at + 1] << 16 | rom[at + 2] << 8 | rom[at + 3]);
    }

    // Where the pattern's bytes (-1: any) are, at even addresses
    std::vector<std::size_t> FindAll(const std::vector<uint8_t>& rom, const std::vector<int>& pattern)
    {
        std::vector<std::size_t> found;
        for (std::size_t at = 0; at + pattern.size() <= rom.size(); at += 2)
        {
            std::size_t k = 0;
            while (k < pattern.size() && (pattern[k] < 0 || rom[at + k] == pattern[k]))
            {
                ++k;
            }
            if (k == pattern.size())
            {
                found.push_back(at);
            }
        }
        return found;
    }

    std::optional<Routines> Find(const std::vector<uint8_t>& rom, const std::string& name)
    {
        const std::vector<int> set_z = {0x42, 0x41, 0x12, 0x39, -1,   -1,   -1,   -1,   0x34, 0x3C, 0x00, 0x10,
                                         0x04, 0x01, 0x00, 0x08, 0x0C, 0x00, 0x00, 0x01, 0x67, 0x00, -1,   -1,
                                         0x48, 0xA7, 0x90, 0x00, 0x41, 0xF9, -1,   -1,   -1,   -1,   0x3E, 0x3C,
                                         0xFF, 0xFF, 0x61, 0x00};
        const std::vector<int> init_pos = {0x43, 0xF9, -1,   -1,   -1,   -1,   0x3E, 0x3C, 0x00, 0x0F, 0x10, 0x11,
                                           0x6B, -1,   0x48, 0xA7, 0x01, 0x00, 0x0C, 0x00, 0x00, 0x7F, 0x67, -1,
                                           0x48, 0xE7, 0x00, 0x40, 0x48, 0xE7, 0x00, 0x40, 0x61, -1};
        const auto a = FindAll(rom, set_z);
        const auto b = FindAll(rom, init_pos);
        if (a.size() != 1 || b.size() != 1)
        {
            std::printf("FAIL %s: SetPlayerArrivalZ found %zu times, InitSpritePositions %zu times (once each wanted)\n",
                        name.c_str(), a.size(), b.size());
            return std::nullopt;
        }
        Routines r;
        r.set_arrival_z = static_cast<uint32_t>(a[0]);
        r.room_max_height = Long(rom, a[0] + 4);
        r.player_x = Long(rom, a[0] + 30);
        r.init_positions = static_cast<uint32_t>(b[0]);
        // bsr.s CalcSpriteHitbox: its 8-bit displacement from the next instruction
        const std::size_t bsr = b[0] + 32;
        r.calc_hitbox = static_cast<uint32_t>(bsr + 2 + static_cast<int8_t>(rom[bsr + 1]));
        if (Long(rom, b[0] + 2) != r.player_x)
        {
            std::printf("FAIL %s: the two routines' Player_X differ\n", name.c_str());
            return std::nullopt;
        }
        return r;
    }

    // The ROM's RAM ($FF0000-$FFFFFF) over the ROM's bytes
    struct RamBus : m68k::Bus
    {
        const std::vector<uint8_t>& rom;
        std::vector<uint8_t> ram = std::vector<uint8_t>(0x10000, 0);
        explicit RamBus(const std::vector<uint8_t>& r) : rom(r) {}
        uint32_t Read(uint32_t address, int size) override
        {
            uint32_t value = 0;
            for (int i = 0; i < size; ++i)
            {
                const uint32_t at = (address + static_cast<uint32_t>(i)) & 0xFFFFFF;
                value = value << 8 | (at < 0xFF0000 ? (at < rom.size() ? rom[at] : 0) : ram[at & 0xFFFF]);
            }
            return value;
        }
        void Write(uint32_t address, int size, uint32_t value) override
        {
            for (int i = size - 1; i >= 0; --i)
            {
                const uint32_t at = (address + static_cast<uint32_t>(i)) & 0xFFFFFF;
                if (at < 0xFF0000)
                {
                    throw std::runtime_error("a write to the ROM at " + m68k::Hex(at));
                }
                ram[at & 0xFFFF] = static_cast<uint8_t>(value);
                value >>= 8;
            }
        }
    };

    void Call(m68k::Cpu& cpu, uint32_t entry)
    {
        cpu.a[7] = 0xFFFE00;
        cpu.Push(RETURN_SENTINEL, 4);
        cpu.pc = entry;
        long steps = 0;
        while (cpu.pc != RETURN_SENTINEL)
        {
            cpu.Step();
            if (++steps > MAX_STEPS)
            {
                throw std::runtime_error("no return from " + m68k::Hex(entry));
            }
        }
    }

    // A player's state the ROM and the model both start from: the model's RAM and heightmap
    struct State
    {
        GridHeightmap heightmap;
        Ram ram;
        uint8_t mode = 1;
        uint16_t left_max = 0; // d3: the room left's g_RoomMaxHeight
    };

    // What the routines leave: Z, HitBoxZEnd, FallRate, FloorHeight
    struct Result
    {
        uint16_t z = 0, head = 0;
        uint8_t fall_rate = 0, floor = 0;
        bool operator==(const Result&) const = default;
    };

    std::string Show(const Result& r)
    {
        return "Z " + m68k::Hex(r.z, 4) + ", HitBoxZEnd " + m68k::Hex(r.head, 4) + ", FallRate " + m68k::Hex(r.fall_rate, 2) +
               ", FloorHeight " + m68k::Hex(r.floor, 2);
    }

    // The ROM's run: after SetPlayerArrivalZ, then after InitSpritePositions
    std::pair<Result, Result> RunRom(const std::vector<uint8_t>& rom, m68k::Program& program, const Routines& at,
                                     const State& s)
    {
        RamBus bus(rom);
        for (std::size_t i = 0; i < s.ram.spr.size(); ++i)
        {
            bus.ram[(at.player_x + i) & 0xFFFF] = s.ram.spr[i];
        }
        for (int i = 0; i < GridHeightmap::kBytes; ++i)
        {
            bus.ram[(HEIGHTMAP + static_cast<uint32_t>(i)) & 0xFFFF] = s.heightmap.bytes[static_cast<std::size_t>(i)];
        }
        bus.ram[at.room_max_height & 0xFFFF] = s.ram.roomMaxHeight;
        m68k::Cpu cpu(program, bus);
        const auto read = [&]() {
            return Result{static_cast<uint16_t>(bus.Read(at.player_x + off::Z, 2)),
                          static_cast<uint16_t>(bus.Read(at.player_x + off::HitBoxZEnd, 2)),
                          static_cast<uint8_t>(bus.Read(at.player_x + off::FallRate, 1)),
                          static_cast<uint8_t>(bus.Read(at.player_x + off::FloorHeight, 1))};
        };
        cpu.a[1] = at.player_x;
        Call(cpu, at.calc_hitbox);
        cpu.d[0] = s.mode;
        cpu.d[3] = s.left_max;
        Call(cpu, at.set_arrival_z);
        const Result arrived = read();
        Call(cpu, at.init_positions);
        return {arrived, read()};
    }

    // The model's
    std::pair<Result, Result> RunModel(State s)
    {
        Ram& r = s.ram;
        r.heightmap = [&s](uint16_t rel) { return s.heightmap(rel); };
        const auto read = [&]() {
            return Result{r.w(kPlayer + off::Z), r.w(kPlayer + off::HitBoxZEnd), r.b(kPlayer + off::FallRate),
                          r.b(kPlayer + off::FloorHeight)};
        };
        CalcSpriteHitbox(r, kPlayer);
        SetPlayerArrivalZ(r, s.mode, s.left_max);
        const Result arrived = read();
        const Config config = Config::US(); // InitSpritePositions reads it only to validate a sprite
        InitSpritePositions(r, config);
        return {arrived, read()};
    }

    State MakeState(std::mt19937& rng)
    {
        State s;
        const int cx = 13 + static_cast<int>(rng() % 40), cy = 13 + static_cast<int>(rng() % 40);
        // The cells their box can cover: heights 0-15, sometimes flags and a floor type
        for (int y = cy - 1; y <= cy + 1; ++y)
        {
            for (int x = cx - 1; x <= cx + 1; ++x)
            {
                const uint8_t flags = rng() % 4 == 0 ? static_cast<uint8_t>(rng() & 0xF0) : 0;
                s.heightmap.set(x, y, static_cast<uint8_t>(rng() % 16 | flags), rng() % 4 == 0 ? static_cast<uint8_t>(rng()) : 0);
            }
        }
        s.ram.ClearSpriteTable();
        SpawnSpec p;
        p.x = static_cast<uint8_t>(cx);
        p.y = static_cast<uint8_t>(cy);
        p.subX = static_cast<uint8_t>(rng() % 16);
        p.subY = static_cast<uint8_t>(rng() % 16);
        p.size = 8;
        p.height = 0x1F; // InitPlayerForRoom's
        p.z = static_cast<uint16_t>(rng() % 3 == 0 ? rng() % 0x10000 : rng() % 0x200);
        Spawn(s.ram, 0, p);
        s.ram.sb(kPlayer + off::FallRate, static_cast<uint8_t>(rng()));
        s.ram.sb(kPlayer + off::FloorHeight, static_cast<uint8_t>(rng()));
        s.ram.Terminate(1);
        s.ram.roomMaxHeight = static_cast<uint8_t>(rng() % 16 << 4);
        s.mode = rng() % 5 == 4 ? static_cast<uint8_t>(rng()) : static_cast<uint8_t>(rng() % 4);
        s.left_max = static_cast<uint16_t>(rng() % 16 << 4);
        return s;
    }

    void Check(bool ok, const std::string& what)
    {
        if (!ok)
        {
            ++failures;
            if (failures <= 20)
            {
                std::printf("FAIL %s\n", what.c_str());
            }
        }
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::printf("usage: arrival_rom_test <rom> [<rom> ...]\n");
        return 1;
    }
    for (int i = 1; i < argc; ++i)
    {
        const std::string name = argv[i];
        std::ifstream file(name, std::ios::binary);
        const std::vector<uint8_t> rom((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        if (rom.empty())
        {
            std::printf("FAIL %s: can't read it\n", name.c_str());
            ++failures;
            continue;
        }
        const auto at = Find(rom, name);
        if (!at)
        {
            ++failures;
            continue;
        }
        m68k::Program program(rom);
        const int before = failures;
        try
        {
            // By hand: down a pit (mode 1) into a room whose top is level 0, from Z $30 at (16,16)
            State pit;
            pit.ram.ClearSpriteTable();
            SpawnSpec p;
            p.x = 0x10;
            p.y = 0x10;
            p.subX = 8;
            p.subY = 8;
            p.size = 8;
            p.height = 0x1F;
            p.z = 0x30;
            Spawn(pit.ram, 0, p);
            pit.ram.Terminate(1);
            pit.ram.roomMaxHeight = 0;
            pit.mode = 1;
            const auto [rom_arrived, rom_loaded] = RunRom(rom, program, *at, pit);
            Check(rom_arrived == Result{0xF8, 0x0016, 0x10, 0}, name + ": a pit into a room of top 0: " + Show(rom_arrived) +
                                                                     " after SetPlayerArrivalZ, not Z $00F8, HitBoxZEnd $0016");
            Check(rom_loaded == Result{0xF8, 0x0116, 0x10, 0}, name + ": then " + Show(rom_loaded) +
                                                                   " after InitSpritePositions, not HitBoxZEnd $0116");
            // Random states, the ROM's run and the model's
            std::mt19937 rng(0xA221);
            for (int n = 0; n < RANDOM_STATES; ++n)
            {
                const State s = MakeState(rng);
                const auto [rom_a, rom_b] = RunRom(rom, program, *at, s);
                const auto [model_a, model_b] = RunModel(s);
                const std::string where = name + " state " + std::to_string(n) + " (mode " + std::to_string(s.mode) + ")";
                Check(rom_a == model_a, where + ": after SetPlayerArrivalZ the ROM's " + Show(rom_a) + ", the model's " + Show(model_a));
                Check(rom_b == model_b, where + ": after InitSpritePositions the ROM's " + Show(rom_b) + ", the model's " + Show(model_b));
            }
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL %s: %s\n", name.c_str(), e.what());
            ++failures;
        }
        std::printf("%s %s: SetPlayerArrivalZ at %s, InitSpritePositions at %s, CalcSpriteHitbox at %s; %d random states\n",
                    failures == before ? "ok  " : "FAIL", name.c_str(), m68k::Hex(at->set_arrival_z, 6).c_str(),
                    m68k::Hex(at->init_positions, 6).c_str(), m68k::Hex(at->calc_hitbox, 6).c_str(), RANDOM_STATES);
    }
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
