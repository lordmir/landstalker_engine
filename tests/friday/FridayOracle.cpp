// tests/friday/FridayOracle.cpp: Friday's overlay animation against each release's own code. Each
// ROM's UpdateFridayAnimation (fridayanimation.asm), found by its own bytes, runs on the
// WaitForCondition oracle's 68000 interpreter (conditions/m68k/Cpu.h), a call a frame, over a RAM
// holding Friday's state, with what it calls running too but LoadSpriteTilesQueued (recorded: d0-d3)
// and EnableDMAQueueProcessing (counted), the sound trap (recorded) and the VDP's ports (the CRAM
// writes recorded); the screen's gate is the RAM's g_VDPReg10_HIntLine and g_VDPReg18_WindowVPos.
// The engine's friday::Step (src/friday/Friday.h) runs the same frames by the rules liblandstalker
// reads from the same ROM (SpriteData::GetFridayRulesYaml, parsed as the engine parses
// entities/friday.yaml), on a GameState::Transient::Friday mapped from the same RAM. Each frame,
// what each leaves must be the same: her state, count, next state, sprite words, path steps and
// deltas, the path pointer (the engine's path and moves read, at the ROM's path's address), the
// tiles, sounds and colours. Over: the revive's sequence (FLY_UP, HOVER, SPELL, PERCH, FLY_DOWN),
// the rescue's (PERCH, HOVER), each path to its end, SHAKE, FLAP and the FROZEN states, the gates,
// and random states and writes (every value of her state, random counts, positions, steps, the
// sway's reads past its table, DIVS's overflow).
//
// Usage: friday_oracle_test [--cases N] ROM...
#include "conditions/m68k/Cpu.h"

#include "friday/Friday.h"
#include "friday/FridayRules.h"

#include <landstalker/main/Rom.h>
#include <landstalker/main/SpriteData.h>

#include <yaml-cpp/yaml.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace {

int failures = 0, checks = 0;
#define CHECK_MSG(cond, msg)                                                                                           \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            ++failures;                                                                                                \
            if (failures < 200)                                                                                        \
                std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, std::string(msg).c_str());                       \
        }                                                                                                              \
    } while (0)

// ram.inc's equates (every release's)
constexpr uint32_t SPR_Y = 0xFF0588, SPR_SIZE = 0xFF058A, SPR_TILE = 0xFF058C, SPR_X = 0xFF058E, HINT_LINE = 0xFF0FC4,
                   WINDOW_POS = 0xFF0FD4, ANIMATION1 = 0xFF114B, FRAMECOUNT = 0xFF114C, ANIMATION2 = 0xFF114D,
                   PATH_STEPS = 0xFF12E6, PATH_DX = 0xFF12E8, PATH_DY = 0xFF12EA, ANIM_PTR = 0xFF1880;
constexpr uint16_t HINT_BLANKED = 0x8A18, HINT_LIT = 0x8AB8, WINDOW_OPEN = 0x921C, WINDOW_CLOSED = 0x9203;
constexpr uint32_t VDP_DATA = 0xC00000, VDP_CTRL = 0xC00004;
constexpr uint32_t RETURN_SENTINEL = 0xF00000;
constexpr long MAX_STEPS = 200000;

std::vector<uint8_t> LoadRom(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

// The first address of pattern (bytes, -1 any) at or after from, or nullopt
std::optional<uint32_t> Find(const std::vector<uint8_t>& rom, const std::vector<int>& pattern, uint32_t from = 0)
{
    for (std::size_t at = from; at + pattern.size() <= rom.size(); ++at)
    {
        bool match = true;
        for (std::size_t i = 0; i < pattern.size() && match; ++i)
        {
            match = pattern[i] < 0 || rom[at + i] == pattern[i];
        }
        if (match)
        {
            return static_cast<uint32_t>(at);
        }
    }
    return std::nullopt;
}

// What the ROM's code is: UpdateFridayAnimation's address, the end of the code it runs
// (_pathEnd's bra.w after CalcFridayPathDeltas), and each path's
struct Code
{
    uint32_t update = 0;
    uint32_t end = 0;
    std::vector<uint32_t> paths;
};

std::optional<Code> FindCode(const std::vector<uint8_t>& rom, std::string& why)
{
    Code code;
    // movem.l d0-a6,-(sp); move.b (g_FridayAnimation1).l,d0; beq.w _done;
    // cmpi.w #$8A18,(g_VDPReg10_HIntLine).l
    const auto update = Find(rom, {0x48, 0xE7, 0xFF, 0xFE, 0x10, 0x39, 0x00, 0xFF, 0x11, 0x4B, 0x67, 0x00, -1, -1, 0x0C, 0x79, 0x8A, 0x18});
    if (!update)
    {
        why = "no UpdateFridayAnimation";
        return std::nullopt;
    }
    code.update = *update;
    // CalcFridayPathDeltas' last move (move.w d1,(g_FridayPathDY).l; rts), then _pathEnd (move.b
    // (g_FridayAnimation2).l,(g_FridayAnimation1).l; bra.w _flapWings)
    const auto deltas_end = Find(rom, {0x33, 0xC1, 0x00, 0xFF, 0x12, 0xEA, 0x4E, 0x75, 0x13, 0xF9, 0x00, 0xFF, 0x11, 0x4D, 0x00, 0xFF, 0x11, 0x4B, 0x60, 0x00},
                                 code.update);
    if (!deltas_end)
    {
        why = "no CalcFridayPathDeltas";
        return std::nullopt;
    }
    code.end = *deltas_end + 22;
    // Each path: lea FridayAnimationN(pc),a1; move.b #start,d1
    for (int n = 0; n < 15; ++n)
    {
        const auto lea = Find(rom, {0x43, 0xFA, -1, -1, 0x12, 0x3C, 0x00, friday::Path(n + 1)}, code.update);
        if (!lea || *lea >= code.end)
        {
            why = "no lea of path " + std::to_string(n + 1);
            return std::nullopt;
        }
        const auto disp = static_cast<int16_t>(rom[*lea + 2] << 8 | rom[*lea + 3]);
        code.paths.push_back(static_cast<uint32_t>(static_cast<int64_t>(*lea) + 2 + disp));
    }
    return code;
}

// The ROM, 64 KB of RAM at $FF0000, the VDP's ports recorded; other writes dropped
class Machine : public m68k::Bus
{
public:
    Machine(const std::vector<uint8_t>& rom_, const Code& code_) : rom(rom_), program(rom), code(code_) {}
    uint32_t Read(uint32_t address, int size) override
    {
        uint32_t value = 0;
        for (int i = 0; i < size; ++i)
        {
            value = (value << 8) | Byte(address + static_cast<uint32_t>(i));
        }
        return value;
    }
    void Write(uint32_t address, int size, uint32_t value) override
    {
        address &= 0xFFFFFF;
        if (address == VDP_CTRL && size == 4)
        {
            command = value;
            return;
        }
        if (address == VDP_DATA && size == 2)
        {
            out.cram.push_back({command, static_cast<uint16_t>(value)});
            return;
        }
        for (int i = 0; i < size; ++i)
        {
            const uint32_t at = (address + static_cast<uint32_t>(i)) & 0xFFFFFF;
            if (at >= 0xFF0000)
            {
                ram[at - 0xFF0000] = static_cast<uint8_t>(value >> (8 * (size - 1 - i)));
            }
        }
    }
    uint8_t Byte(uint32_t address) const
    {
        address &= 0xFFFFFF;
        if (address >= 0xFF0000)
        {
            return ram[address - 0xFF0000];
        }
        return address < rom.size() ? rom[address] : 0;
    }
    uint16_t Word(uint32_t address) const { return static_cast<uint16_t>(Byte(address) << 8 | Byte(address + 1)); }
    uint32_t Long(uint32_t address) const { return static_cast<uint32_t>(Word(address)) << 16 | Word(address + 2); }

    // One WaitUntilVBlank's UpdateFridayAnimation, the screen's gate in RAM as gate says
    friday::Frame Frame(friday::Gate gate)
    {
        out = {};
        Write(HINT_LINE, 2, gate.blanked ? HINT_BLANKED : HINT_LIT);
        Write(WINDOW_POS, 2, gate.window ? WINDOW_OPEN : WINDOW_CLOSED);
        const uint8_t before = Byte(ANIMATION1);
        m68k::Cpu cpu(program, *this);
        cpu.a[7] = 0xFFFE00 - 4;
        Write(cpu.a[7], 4, RETURN_SENTINEL);
        cpu.pc = code.update;
        m68k::Op last = m68k::Op::NOP;
        cpu.on_step = [&](const m68k::Instr& in) { last = in.op; };
        for (long n = 0; cpu.pc != RETURN_SENTINEL; ++n)
        {
            if (n == MAX_STEPS)
            {
                throw m68k::Error(cpu.pc, "runs on without returning");
            }
            if (cpu.pc < code.update || cpu.pc >= code.end)
            {
                // Out of Friday's code: LoadSpriteTilesQueued (bsr.w), or EnableDMAQueueProcessing
                // (LoadFridayTiles' bra.w to it, returning to LoadFridayTiles' caller)
                if (last == m68k::Op::BSR || last == m68k::Op::JSR)
                {
                    out.tiles.push_back({cpu.d[0], static_cast<uint16_t>(cpu.d[1]), static_cast<uint16_t>(cpu.d[2]),
                                         static_cast<uint16_t>(cpu.d[3])});
                }
                else
                {
                    ++dma_enables;
                }
                cpu.pc = cpu.Pop(4);
                last = m68k::Op::RTS;
                continue;
            }
            if (Word(cpu.pc) == 0x4E40) // trap #0; dc.w sound
            {
                out.sounds.push_back(Word(cpu.pc + 2));
                cpu.pc += 4;
                continue;
            }
            cpu.Step();
        }
        out.stepped = before != 0 && !gate.blanked && !gate.window;
        return out;
    }

    friday::Frame out;
    int dma_enables = 0;
    std::vector<uint8_t> ram = std::vector<uint8_t>(0x10000, 0);

private:
    const std::vector<uint8_t>& rom;
    m68k::Program program;
    const Code& code;
    uint32_t command = 0;
};

// The engine's rules: liblandstalker's reading of the ROM, as the engine parses the archive's file
FridayRules ReadRules(const std::string& path)
{
    const Landstalker::SpriteData sd(Landstalker::Rom{path});
    if (!sd.GetFridayRules())
    {
        throw std::runtime_error(path + ": liblandstalker reads no Friday rules: " + sd.GetFridayRulesError());
    }
    return ParseFridayRules(YAML::Load(sd.GetFridayRulesYaml()), path);
}

// The RAM's state, and the engine's from it
void ToRam(Machine& m, const friday::State& s, const Code& code)
{
    m.Write(ANIMATION1, 1, s.current);
    m.Write(FRAMECOUNT, 1, s.framecount);
    m.Write(ANIMATION2, 1, s.next);
    m.Write(SPR_Y, 2, s.y);
    m.Write(SPR_SIZE, 2, s.size);
    m.Write(SPR_TILE, 2, s.tile);
    m.Write(SPR_X, 2, s.x);
    m.Write(PATH_STEPS, 2, s.steps);
    m.Write(PATH_DX, 2, s.dx);
    m.Write(PATH_DY, 2, s.dy);
    m.Write(ANIM_PTR, 4, s.path < code.paths.size() ? code.paths[s.path] + 4 + 6u * s.moves_read : 0);
}

std::string Describe(const friday::State& s)
{
    char text[200];
    std::snprintf(text, sizeof text, "{%02X fc %02X next %02X y %04X size %04X tile %04X x %04X path %d read %d steps %04X dx %04X dy %04X}",
                  s.current, s.framecount, s.next, s.y, s.size, s.tile, s.x, s.path == friday::State::NO_PATH ? -1 : s.path,
                  s.moves_read, s.steps, s.dx, s.dy);
    return text;
}

std::string Describe(const friday::Frame& f)
{
    std::string text = f.stepped ? "stepped" : "not stepped";
    for (const auto& t : f.tiles)
    {
        char one[64];
        std::snprintf(one, sizeof one, " tiles(%X,%X,%X,%X)", t.graphic, t.vram, t.count, t.frame);
        text += one;
    }
    for (const auto s : f.sounds)
    {
        text += " sound " + std::to_string(s);
    }
    for (const auto& c : f.cram)
    {
        char one[64];
        std::snprintf(one, sizeof one, " cram(%08X,%04X)", c.command, c.colour);
        text += one;
    }
    return text;
}

// The ROM's and the engine's, frame by frame
class Pair
{
public:
    Pair(const std::vector<uint8_t>& rom, const Code& code, const FridayRules& rules, const std::string& name)
        : m(rom, code), code(code), rules(rules), name(name)
    {
    }
    void Set(const friday::State& state)
    {
        s = state;
        ToRam(m, s, code);
    }
    void Start(uint8_t current, uint8_t next)
    {
        friday::Start(s, current, next);
        m.Write(ANIMATION1, 1, current);
        m.Write(ANIMATION2, 1, next);
    }
    void SetNext(uint8_t next)
    {
        s.next = next;
        m.Write(ANIMATION2, 1, next);
    }
    // A frame of each; false (and a failure) at the first difference
    bool Frame(friday::Gate gate = {})
    {
        const friday::State before = s;
        friday::Frame game;
        try
        {
            game = m.Frame(gate);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, name + ": the ROM's code from " + Describe(before) + ": " + e.what());
            return false;
        }
        const friday::Frame engine = friday::Step(s, rules, gate);
        friday::State ram = s;
        ram.current = m.Byte(ANIMATION1);
        ram.framecount = m.Byte(FRAMECOUNT);
        ram.next = m.Byte(ANIMATION2);
        ram.y = m.Word(SPR_Y);
        ram.size = m.Word(SPR_SIZE);
        ram.tile = m.Word(SPR_TILE);
        ram.x = m.Word(SPR_X);
        ram.steps = m.Word(PATH_STEPS);
        ram.dx = m.Word(PATH_DX);
        ram.dy = m.Word(PATH_DY);
        const uint32_t ptr = m.Long(ANIM_PTR);
        const uint32_t engine_ptr = s.path < code.paths.size() ? code.paths[s.path] + 4 + 6u * s.moves_read : 0;
        const bool same = ram == s && ptr == engine_ptr && game == engine;
        ++frames;
        CHECK_MSG(same, name + ": from " + Describe(before) + (gate.blanked ? " blanked" : "") + (gate.window ? " window" : "") +
                            "\n  game   " + Describe(ram) + " ptr " + std::to_string(ptr) + " " + Describe(game) + "\n  engine " +
                            Describe(s) + " ptr " + std::to_string(engine_ptr) + " " + Describe(engine));
        if (same)
        {
            for (const auto& t : engine.tiles)
            {
                ++tiles;
                (void)t;
            }
            sounds += static_cast<int>(engine.sounds.size());
            cram += static_cast<int>(engine.cram.size());
        }
        return same;
    }
    const friday::State& State() const { return s; }
    int frames = 0, tiles = 0, sounds = 0, cram = 0;

private:
    Machine m;
    const Code& code;
    const FridayRules& rules;
    std::string name;
    friday::State s;
};

void CheckRom(const std::string& path, int cases)
{
    const std::vector<uint8_t> bytes = LoadRom(path);
    std::string why;
    const auto code = FindCode(bytes, why);
    CHECK_MSG(code.has_value(), path + ": " + why);
    if (!code)
    {
        return;
    }
    const FridayRules rules = ReadRules(path);
    int frames = 0, tiles = 0, sounds = 0, cram = 0, runs = 0;
    const auto tally = [&](const Pair& p) {
        frames += p.frames;
        tiles += p.tiles;
        sounds += p.sounds;
        cram += p.cram;
        ++runs;
    };

    // The revive (playerspecialanim.asm:89-99): FLY_UP then HOVER; 60 frames; SPELL next; until she
    // perches; FLY_DOWN next, until she's gone. Her flight up's 17th frame reads past the table.
    {
        Pair p(bytes, *code, rules, path + " revive");
        p.Start(friday::FLY_UP, friday::HOVER);
        bool ok = true;
        uint16_t x17 = 0;
        for (int i = 0; i < 60 && ok; ++i)
        {
            ok = p.Frame();
            if (i == 17)
            {
                x17 = p.State().x;
            }
        }
        CHECK_MSG(x17 == 0x117, path + ": the flight up's 17th step is at X $117 (the table's index $1F, the code's $FF)");
        p.SetNext(friday::SPELL);
        int waited = 0;
        while (ok && p.State().current != friday::PERCH && waited < 1000)
        {
            ok = p.Frame();
            ++waited;
        }
        CHECK_MSG(p.State().current == friday::PERCH, path + ": she perches after the spell");
        p.SetNext(friday::FLY_DOWN);
        for (int i = 0; i < 100 && ok; ++i)
        {
            ok = p.Frame();
        }
        CHECK_MSG(p.State().current == friday::OFF && p.State().y == 0, path + ": she has flown down and gone");
        tally(p);
    }
    // The rescue (playerspecialanim.asm:141-142): PERCH then HOVER, until it's over
    {
        Pair p(bytes, *code, rules, path + " rescue");
        p.Start(friday::PERCH, friday::HOVER);
        bool ok = true;
        for (int i = 0; i < 60 && ok; ++i)
        {
            ok = p.Frame();
        }
        tally(p);
    }
    // Each path, from its start to the perch it goes to and on
    for (int n = 1; n <= 15; ++n)
    {
        Pair p(bytes, *code, rules, path + " PATH_" + std::to_string(n));
        p.Start(friday::Path(n), friday::PERCH);
        int length = 4;
        for (const auto& move : rules.paths[static_cast<std::size_t>(n - 1)].moves)
        {
            length += move.steps + 1;
        }
        bool ok = true;
        for (int i = 0; i < length && ok; ++i)
        {
            ok = p.Frame();
        }
        CHECK_MSG(p.State().current == friday::FLAP || p.State().current == friday::PERCH, path + ": PATH_" + std::to_string(n) + " ends");
        tally(p);
    }
    // SHAKE, FLAP, FROZEN, FROZEN2 and the dispatch's values past PATH_15, from a perch
    for (const uint8_t state : {friday::SHAKE, uint8_t(0x2A), friday::FLAP, friday::FROZEN, friday::FROZEN2, uint8_t(0x6F), uint8_t(0xFF)})
    {
        Pair p(bytes, *code, rules, path + " state " + std::to_string(state));
        p.Start(friday::PERCH, state);
        bool ok = true;
        for (int i = 0; i < 20 && ok; ++i)
        {
            ok = p.Frame();
        }
        tally(p);
    }
    // Random states, frames, gates and writes
    std::mt19937 rng(0xF41D);
    const auto pick = [&](uint32_t range) { return static_cast<uint32_t>(rng() % range); };
    const std::vector<uint8_t> starts = {friday::FLY_UP, friday::HOVER, friday::PERCH, friday::FLAP, friday::FROZEN, friday::FROZEN2,
                                         friday::SHAKE, friday::FLY_DOWN, friday::SPELL, friday::OFF};
    for (int c = 0; c < cases; ++c)
    {
        Pair p(bytes, *code, rules, path + " case " + std::to_string(c));
        friday::State s;
        s.current = static_cast<uint8_t>(pick(4) == 0 ? starts[pick(static_cast<uint32_t>(starts.size()))] : pick(0x100));
        s.next = static_cast<uint8_t>(pick(2) == 0 ? starts[pick(static_cast<uint32_t>(starts.size()))] : pick(0x100));
        s.framecount = static_cast<uint8_t>(pick(0x100));
        s.y = static_cast<uint16_t>(pick(3) == 0 ? pick(0x10000) : 0x60 + pick(0x100));
        s.x = static_cast<uint16_t>(pick(3) == 0 ? pick(0x10000) : 0x80 + pick(0x140));
        s.size = static_cast<uint16_t>(pick(0x10000));
        s.tile = static_cast<uint16_t>(pick(0x10000));
        s.path = static_cast<uint8_t>(pick(15));
        const auto& moves = rules.paths[s.path].moves;
        s.moves_read = static_cast<uint16_t>(pick(static_cast<uint32_t>(moves.size()) + 1));
        s.steps = static_cast<uint16_t>(pick(4) == 0 ? pick(0x10000) : (pick(2) ? 0 : 1 + pick(12)));
        s.dx = static_cast<uint16_t>(pick(0x10000));
        s.dy = static_cast<uint16_t>(pick(0x10000));
        p.Set(s);
        bool ok = true;
        const int length = 1 + static_cast<int>(pick(80));
        for (int i = 0; i < length && ok; ++i)
        {
            if (pick(16) == 0)
            {
                p.Start(static_cast<uint8_t>(pick(3) == 0 ? pick(0x100) : starts[pick(static_cast<uint32_t>(starts.size()))]),
                        static_cast<uint8_t>(pick(0x100)));
            }
            if (pick(24) == 0)
            {
                p.Start(friday::Path(1 + static_cast<int>(pick(15))), starts[pick(static_cast<uint32_t>(starts.size()))]);
            }
            friday::Gate gate;
            gate.blanked = pick(8) == 0;
            gate.window = pick(8) == 0;
            ok = p.Frame(gate);
        }
        tally(p);
    }
    std::printf("%s: %d runs, %d frames, %d tile loads, %d sounds, %d colours the same\n", path.c_str(), runs, frames, tiles, sounds, cram);
}

} // namespace

int main(int argc, char** argv)
{
    int cases = 3000;
    std::vector<std::string> roms;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--cases" && i + 1 < argc)
        {
            cases = std::stoi(argv[++i]);
        }
        else
        {
            roms.push_back(arg);
        }
    }
    if (roms.empty())
    {
        std::printf("usage: friday_oracle_test [--cases N] ROM...\n");
        return 2;
    }
    for (const auto& rom : roms)
    {
        try
        {
            CheckRom(rom, cases);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, rom + ": " + e.what());
        }
    }
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
