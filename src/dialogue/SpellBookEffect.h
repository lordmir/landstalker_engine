#pragma once

// The Destel church's set piece (SpellBook, script_visualfx.asm: the SpellBook statement) as frames, by
// the archive's dialogue/rules.yaml (SpellBook): what shows on each, nothing drawn. And the church
// cure's flash (CurePaletteEffect, rules.yaml's CurePalette), which shares its palette runs. Neither
// touches anything of the game but the palette it puts back: they only take time.

#include "PaletteOps.h"
#include "SineTable.h"

#include <landstalker/dialogue/Dialogue.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace dialogue
{
// The palette lines the engine shows a flash on: the room's and the player's (lines 0 and 2)
constexpr int FLASH_LINES = 0b0101;

// CurePaletteEffect's three runs, or nothing, why saying why (lines the engine doesn't show)
std::optional<std::vector<PaletteRun>> MakeCureRuns(const Landstalker::Dialogue::CurePalette& rules, std::string& why);

// SpellBook's frames (each a WaitUntilVBlank), counting from 0: _saveVDPState's; the palette's pulse up;
// the ripple's; the palette's way down; _restoreVDPState's (the colours and the scroll put back)
class SpellBookEffect
{
public:
    // Or nothing, why saying why (values the code can't run, lines the engine doesn't show)
    static std::optional<SpellBookEffect> Make(const Landstalker::Dialogue::SpellBook& rules, const SineTable& sine, std::string& why);

    int Frames() const { return settle_frame + runs[1].Frames() + 1; }
    // The last one: the saved colours back
    int RestoreFrame() const { return Frames() - 1; }
    // The pulse's and the settling's runs, and how many of their steps are done on a frame (RestoreFrame:
    // all of them, whose colours the saved ones replace)
    const std::vector<PaletteRun>& Runs() const { return runs; }
    int Steps(int frame) const;
    // A line's colours on a frame, from those it had as the effect began
    std::array<uint16_t, 16> Colours(int frame, int line, const std::array<uint16_t, 16>& saved) const;

    // Whether the ripple runs on a frame
    bool Rippling(int frame) const { return frame >= ripple_frame && frame < settle_frame; }
    // The words the game shifts down by GetShift and adds to the scroll of its screen's lines from
    // GetFirstLine on that frame (pixels to the right), none outside the ripple
    std::span<const int16_t> Rows(int frame) const;
    int GetFirstLine() const { return first_line; }
    int GetShift() const { return shift; }
    // The same word for any line, the wave going on above and below the game's band (the view shows more
    // than its screen): 0 where the buffer has none, and outside the ripple
    int16_t Word(int frame, int line) const;
    // g_Buffer's words as _buildWaveTable leaves them (the first Clear)
    const std::vector<int16_t>& Buffer() const { return buffer; }

private:
    std::vector<PaletteRun> runs;
    std::vector<int16_t> buffer;
    int ripple_frame = 0, settle_frame = 0;
    int first_line = 0, rows = 0, shift = 0;
};

// The screen's ripple on a frame, as the session gives it to the view
struct ScreenWave
{
    std::shared_ptr<const SpellBookEffect> effect;
    int frame = 0;
    // How far a line of the game's screen moves to the right, in pixels: the fraction the game's shift
    // drops is kept
    float Offset(int line) const { return static_cast<float>(effect->Word(frame, line)) / static_cast<float>(1 << effect->GetShift()); }
    // Likewise for each of a view's rows, which has the player's anchor on anchor_row, where the game's
    // screen has it on its line 104
    std::vector<float> Offsets(int anchor_row, int rows) const;
};
} // namespace dialogue
