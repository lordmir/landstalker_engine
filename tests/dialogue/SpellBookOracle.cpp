// tests/dialogue/SpellBookOracle.cpp: the Destel church's set piece (dialogue::SpellBookEffect, by the
// archive's dialogue/rules.yaml) against each release's own SpellBook (script_visualfx.asm), run on the
// 68000 interpreter (dialogue/SpellBookCode.h), on random RAM: the palette's 64 colours (every nibble,
// so the clamps are met), both planes' scroll, its lines and columns all different. Compared, frame by
// frame as the VBlank leaves the screen:
// - the frames (WaitUntilVBlank) it takes;
// - palette line 0 (colours 0 and 15 never touched), lines 1 to 3 as the effect has them (the stock
//   values leave them alone);
// - each of the 256 lines' scroll, on both planes: _saveVDPState has flattened them to plane A's first
//   (g_FxBaseHScroll), to which the ripple adds the engine's words, shifted, on its rows; the columns
//   flattened to VSRAM's first. (Nothing flattens the rows after the ripple's last frame, whose words the
//   stock wave has brought back to 0: that is checked. With other values they stay till the end, where the
//   engine shows none.)
// - g_Buffer's words, and that they stay as they are once made;
// - at the end: the palette as it was, the first line's and column's scroll too (_restoreVDPState puts
//   back no others: full-screen scroll reads only those), and no other byte of RAM changed but the
//   effect's own (g_Buffer, the saved block, the palette shown, the DMA queue, the interrupt flags, the
//   VDP registers' shadows) and the stack: g_RNG, the pad, the flags, the gold, the sprites untouched.
// Then the same with other values: the archive's rules changed at random (the lines shown, the steps,
// the wave, the rows, the shift), written into the ROM by liblandstalker (Dialogue::EncodeRom), the
// engine's effect made from them.
//
// Usage: spellbook_oracle_test [--cases N] [--seed N] ARCHIVE ROM [ARCHIVE ROM...]
#include "dialogue/SpellBookCode.h"
#include "dialogue/DialogueWorld.h"

#include "AssetSource.h"
#include "VisualEffect.h"
#include "dialogue/SpellBookEffect.h"

#include <landstalker/dialogue/DialogueCode.h>
#include <landstalker/main/Rom.h>

#include <algorithm>
#include <cstdio>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace
{
namespace D = Landstalker::Dialogue;
using namespace dialogue_code;
using dialogue_oracle::Hex;
using dialogue_oracle::LoadRom;

int failures = 0, checks = 0;
#define CHECK_MSG(cond, msg)                                                                                           \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            ++failures;                                                                                                \
            if (failures < 100)                                                                                        \
                std::printf("FAIL %s\n", std::string(msg).c_str());                                                   \
        }                                                                                                              \
    } while (0)

// ram.inc's equates (every release's)
constexpr uint32_t INTERRUPT_FLAGS = 0xFF0F8B, VDP_REGISTERS = 0xFF0FB0, VDP_REGISTERS_END = 0xFF0FD6, FX_SAVED = 0xFF1A7E,
                   FX_SAVED_END = 0xFF1B0C, BUFFER = 0xFF2C00;
constexpr int LINES = 256;

// The engine's sines, as the session gives them (RoomDialogue.cpp's GameSine)
SineTable GameSine()
{
    SineTable table;
    for (std::size_t angle = 0; angle < SineTable::STEPS; ++angle)
    {
        table.values[angle] = static_cast<int16_t>(VisualEffect::Sine(static_cast<int>(angle)));
    }
    return table;
}

std::array<uint16_t, 16> Line(const std::array<uint16_t, 64>& colours, int line)
{
    std::array<uint16_t, 16> out{};
    std::copy_n(colours.begin() + 16 * line, 16, out.begin());
    return out;
}

// One run of the ROM's against the effect. stock: the game's own values
void CheckCase(const std::vector<uint8_t>& rom, const Code& code, const dialogue::SpellBookEffect& effect, std::mt19937& rng, bool stock,
               const std::string& what)
{
    SpellBookMachine m(rom, code);
    for (uint8_t& byte : m.ram)
    {
        byte = static_cast<uint8_t>(rng());
    }
    std::array<uint16_t, 64> saved{};
    for (std::size_t k = 0; k < saved.size(); ++k)
    {
        saved[k] = static_cast<uint16_t>(rng() & 0x0FFF);
        m.Set(PAL0_BASE + 2 * static_cast<uint32_t>(k), saved[k]);
    }
    // (The planes' first lines differ; GetVDPReg's shadows hold their own registers)
    m.Set(H_SCROLL_DATA + 2, static_cast<uint16_t>(m.Word(H_SCROLL_DATA) + 1 + rng() % 0x1000));
    m.Set(VSRAM_DATA + 2, static_cast<uint16_t>(m.Word(VSRAM_DATA) + 1 + rng() % 0x1000));
    for (const uint32_t reg : {1u, 11u, 15u})
    {
        m.Set(VDP_REGISTERS + 2 * reg, static_cast<uint16_t>(0x8000 | reg << 8 | (rng() & 0xFF)));
    }
    const std::vector<uint8_t> before = m.ram;
    const auto word_before = [&before](uint32_t at) { return static_cast<uint16_t>(before[at & 0xFFFF] << 8 | before[(at + 1) & 0xFFFF]); };
    const uint16_t scroll = word_before(H_SCROLL_DATA), column = word_before(VSRAM_DATA);

    const auto& buffer = effect.Buffer();
    bool buffer_ok = true;
    int colour_wrong = -1, scroll_wrong = -1, column_wrong = -1, moved_frames = 0;
    std::vector<uint16_t> rows(LINES, 0); // what the ripple's last frame added to each line
    const int frames = m.Run([&](int frame) {
        const bool restored = frame == effect.RestoreFrame();
        for (int line = 0; line < 4; ++line)
        {
            // (CRAM holds nothing of the effect's until its first CopyBasePaletteToActivePalette)
            if (frame > 0 && colour_wrong < 0 && Line(m.cram, line) != effect.Colours(frame, line, Line(saved, line)))
            {
                colour_wrong = frame;
            }
        }
        if (effect.Rippling(frame))
        {
            const auto words = effect.Rows(frame);
            for (std::size_t k = 0; k < words.size(); ++k)
            {
                rows[static_cast<std::size_t>(effect.GetFirstLine()) + k] = static_cast<uint16_t>(words[k] >> effect.GetShift());
            }
            moved_frames += std::any_of(rows.begin(), rows.end(), [](uint16_t word) { return word != 0; });
            for (std::size_t k = 0; k < buffer.size() && buffer_ok; ++k)
            {
                buffer_ok = m.Word(BUFFER + 2 * static_cast<uint32_t>(k)) == static_cast<uint16_t>(buffer[k]);
            }
        }
        for (int line = 0; line < LINES && scroll_wrong < 0; ++line)
        {
            const auto at = static_cast<std::size_t>(line);
            const uint16_t moved = static_cast<uint16_t>(scroll + rows[at]);
            const bool first_back = restored && line == 0;
            const uint16_t a = first_back ? scroll : moved;
            const uint16_t b = first_back ? word_before(H_SCROLL_DATA + 2) : moved;
            if (m.h_scroll[2 * at] != a || m.h_scroll[2 * at + 1] != b)
            {
                scroll_wrong = frame;
            }
        }
        for (std::size_t k = 0; k < m.vsram.size() && column_wrong < 0; ++k)
        {
            if (m.vsram[k] != (restored && k == 1 ? word_before(VSRAM_DATA + 2) : column))
            {
                column_wrong = frame;
            }
        }
    });
    CHECK_MSG(frames == effect.Frames(), what + ": " + std::to_string(frames) + " frames, the engine's " + std::to_string(effect.Frames()));
    CHECK_MSG(colour_wrong < 0, what + ": the colours differ from frame " + std::to_string(colour_wrong));
    CHECK_MSG(scroll_wrong < 0, what + ": the lines' scroll differs from frame " + std::to_string(scroll_wrong));
    CHECK_MSG(column_wrong < 0, what + ": the columns' scroll differs from frame " + std::to_string(column_wrong));
    CHECK_MSG(buffer_ok, what + ": g_Buffer isn't the engine's");
    if (stock)
    {
        CHECK_MSG(moved_frames > 900, what + ": the ripple moves the lines on " + std::to_string(moved_frames) + " frames");
        CHECK_MSG(std::all_of(rows.begin(), rows.end(), [](uint16_t word) { return word == 0; }), what + ": the ripple's last frame is flat");
    }

    // What it leaves
    const auto within = [](uint32_t at, uint32_t from, uint32_t to) { return at >= from && at < to; };
    std::string changed;
    int count = 0;
    for (uint32_t k = 0; k < 0x10000; ++k)
    {
        const uint32_t at = 0xFF0000 | k;
        if (m.ram[k] == before[k] || within(at, H_SCROLL_DATA + 4, H_SCROLL_DATA + 4 * LINES) || within(at, VSRAM_DATA + 4, VSRAM_DATA + 80) ||
            within(at, DMA_OP_QUEUE, DMA_OP_QUEUE + 64) || within(at, PAL0_ACTIVE, PAL0_ACTIVE + 128) || at == INTERRUPT_FLAGS ||
            at == NUM_QUEUED_DMA_OPS || within(at, VDP_REGISTERS, VDP_REGISTERS_END) || within(at, DMA_OP_QUEUE_PTR, DMA_OP_QUEUE_PTR + 4) ||
            within(at, FX_SAVED, FX_SAVED_END) || within(at, BUFFER, BUFFER + 2 * static_cast<uint32_t>(buffer.size())) ||
            within(at, SPELL_BOOK_STACK - 0x100, SPELL_BOOK_STACK))
        {
            continue;
        }
        if (++count <= 8)
        {
            changed += " " + Hex(at);
        }
    }
    CHECK_MSG(count == 0, what + ": " + std::to_string(count) + " other bytes of RAM changed:" + changed);
}

// The rules with other values the code can run, on the lines the engine shows
D::SpellBook OtherRules(std::mt19937& rng)
{
    const auto pick = [&rng](int from, int to) { return static_cast<int64_t>(from + static_cast<int>(rng() % static_cast<unsigned>(to - from + 1))); };
    D::SpellBook r;
    r.clear = pick(900, 1120);
    r.wave = pick(0, 200);
    r.first = {pick(0, 0xFFFF), pick(0, 0xFFFF), pick(0, 0x40), pick(0, 0xFFFF), pick(0, 0xFFFF), pick(0, 0xFFFF), pick(0, 400)};
    r.second_amplitude_step = pick(0, 0xFFFF);
    r.second_count = pick(0, 250);
    const auto ramp = [&] {
        static constexpr int LINES_SHOWN[] = {1, 4, 5};
        return D::SpellBook::Ramp{pick(-3, 5), pick(-3, 5), pick(-3, 5), LINES_SHOWN[pick(0, 2)], pick(0, 3), pick(1, 12)};
    };
    r.pulse = ramp();
    r.settle = ramp();
    r.frames = pick(1, 300);
    r.first_row = pick(0, 60);
    r.rows = pick(1, 190);
    r.shift = pick(1, 8);
    return r;
}

void CheckRelease(const std::string& archive, const std::string& rom_path, int cases, uint32_t seed)
{
    const auto assets = OpenAssetSource(archive);
    CHECK_MSG(assets->GetDialogueError().empty(), archive + ": the dialogue reads: " + assets->GetDialogueError());
    if (!assets->GetDialogueError().empty())
    {
        return;
    }
    const std::vector<uint8_t> bytes = LoadRom(rom_path);
    const Landstalker::Rom rom(rom_path);
    const Code code = FindCode(bytes, rom);
    std::mt19937 rng(0x5B00C ^ seed);
    std::string why;
    const auto effect = dialogue::SpellBookEffect::Make(assets->GetDialogue().rules.spell_book, GameSine(), why);
    CHECK_MSG(effect.has_value(), archive + ": " + why);
    if (!effect)
    {
        return;
    }
    for (int n = 0; n < cases; ++n)
    {
        CheckCase(bytes, code, *effect, rng, true, archive + " case " + std::to_string(n));
    }
    const D::DialogueData data = D::ReadRom(rom);
    for (int n = 0; n < 2 * cases; ++n)
    {
        D::DialogueData other = data;
        other.rules.spell_book = OtherRules(rng);
        const std::string what = archive + " other values " + std::to_string(n);
        const auto made = dialogue::SpellBookEffect::Make(other.rules.spell_book, GameSine(), why);
        CHECK_MSG(made.has_value(), what + ": " + why);
        if (!made)
        {
            continue;
        }
        std::vector<uint8_t> patched = bytes;
        for (const auto& [address, run] : D::EncodeRom(rom, other))
        {
            std::copy(run.begin(), run.end(), patched.begin() + address);
        }
        CheckCase(patched, code, *made, rng, false, what);
    }
    std::printf("%s: %d frames, %d cases and %d with other values\n", archive.c_str(), effect->Frames(), cases, 2 * cases);
}
} // namespace

int main(int argc, char** argv)
{
    int cases = 4;
    uint32_t seed = 0;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--cases" && i + 1 < argc)
        {
            cases = std::atoi(argv[++i]);
        }
        else if (arg == "--seed" && i + 1 < argc)
        {
            seed = static_cast<uint32_t>(std::stoul(argv[++i]));
        }
        else
        {
            args.push_back(arg);
        }
    }
    if (args.empty() || args.size() % 2)
    {
        std::fprintf(stderr, "usage: %s [--cases N] [--seed N] ARCHIVE ROM [ARCHIVE ROM...]\n", argv[0]);
        return 2;
    }
    for (std::size_t i = 0; i < args.size(); i += 2)
    {
        try
        {
            CheckRelease(args[i], args[i + 1], cases, seed);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, args[i] + ": " + e.what());
        }
    }
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
