#ifndef _PALETTE_OPS_H_
#define _PALETTE_OPS_H_

// The engine's colours beside the game's (docs/assets_format.md, Palettes; the limits design §3):
// the code's 16 words of a palette line stay exactly the game's state, and every operation on them
// stays as the game does it; beside them a line has own colours (what a line-relative image's pixel
// values 64-254 show, as authored, at 8 bits a channel with alpha), which no game code reads, and a
// tone (how the code's whole-line operations have moved the line, for colours that have no slot).
// Free of SDL (dds520_core): the room view, the UI and the static screens draw with it.
//
// Colours are 0xRRGGBBAA. D(w) is a word's display colour (GenesisToRgb: 30 a step, bit 0 of each
// nibble dropped, so $EEE shows as 210).

#include "VisualEffect.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <cstdint>
#include <optional>
#include <span>

// 0xRRGGBBAA
constexpr uint32_t Rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 0xFF)
{
    return (static_cast<uint32_t>(r) << 24) | (static_cast<uint32_t>(g) << 16) | (static_cast<uint32_t>(b) << 8) | a;
}
constexpr uint8_t RedOf(uint32_t rgba) { return static_cast<uint8_t>(rgba >> 24); }
constexpr uint8_t GreenOf(uint32_t rgba) { return static_cast<uint8_t>(rgba >> 16); }
constexpr uint8_t BlueOf(uint32_t rgba) { return static_cast<uint8_t>(rgba >> 8); }
constexpr uint8_t AlphaOf(uint32_t rgba) { return static_cast<uint8_t>(rgba); }

// A channel's display value for each 3-bit step of a word (D($002).r), and the brightest (D($EEE).r)
constexpr int COLOUR_STEP = 30;
constexpr int COLOUR_WHITE = 7 * COLOUR_STEP;

// A Genesis word's display colour (0BGR: R bits 1-3, G 5-7, B 9-11; bit 0 of each nibble isn't
// shown), opaque: D(w). Palette::GenesisToSdlColour is this as an SDL_Color.
constexpr uint32_t GenesisToRgb(uint16_t word)
{
    return Rgba(static_cast<uint8_t>((word & 0x000E) * 15), static_cast<uint8_t>(((word & 0x00E0) >> 4) * 15),
                static_cast<uint8_t>(((word & 0x0E00) >> 8) * 15));
}

// The word whose display colour is nearest: each channel's nearest step, round(v / 30), at most 7
constexpr uint16_t NearestWord(uint32_t rgba)
{
    const auto step = [](uint8_t v) { return std::min((v + COLOUR_STEP / 2) / COLOUR_STEP, 7); };
    return static_cast<uint16_t>(step(RedOf(rgba)) << 1 | step(GreenOf(rgba)) << 5 | step(BlueOf(rgba)) << 9);
}

// A line's own colours: what a line-relative image's values 64-254 show, as authored (0xRRGGBBAA).
// Engine-only: no RAM, no slot; nothing in gameplay reads them. Empty in every vanilla archive.
// Indexed by the pixel value (only 64-254 are ever set), with which are set (alpha 0 is a colour:
// a transparent one).
struct OwnColours
{
    static constexpr int FIRST = 64, LAST = 254;
    std::array<uint32_t, 256> rgba{};
    std::bitset<256> set;

    bool Empty() const { return set.none(); }
    bool Has(int value) const { return value >= 0 && value < 256 && set.test(static_cast<std::size_t>(value)); }
    void Set(int value, uint32_t colour)
    {
        rgba[static_cast<std::size_t>(value)] = colour;
        set.set(static_cast<std::size_t>(value));
    }
    // over's set entries replace these. (This and Conflict are here, not in PaletteOps.cpp, as the
    // assets library, which the core is linked over, calls them.)
    void Overlay(const OwnColours& over)
    {
        for (std::size_t value = 0; value < over.rgba.size(); ++value)
        {
            if (over.set.test(value))
            {
                rgba[value] = over.rgba[value];
                set.set(value);
            }
        }
    }
    // The lowest value both give, each another colour, if any
    std::optional<int> Conflict(const OwnColours& other) const
    {
        for (std::size_t value = 0; value < rgba.size(); ++value)
        {
            if (set.test(value) && other.set.test(value) && rgba[value] != other.rgba[value])
            {
                return static_cast<int>(value);
            }
        }
        return std::nullopt;
    }
    bool operator==(const OwnColours&) const = default;
};

// The own colours each as shade (a function of a 0xRRGGBBAA colour) shows it
template <class Shade> OwnColours Shaded(const OwnColours& own, const Shade& shade)
{
    OwnColours shown = own;
    for (std::size_t value = 0; value < own.rgba.size(); ++value)
    {
        if (own.set.test(value))
        {
            shown.rgba[value] = shade(own.rgba[value]);
        }
    }
    return shown;
}

// How a line-relative image gives its pixels (docs/assets_format.md, Bitmaps)
enum class ImageColours : uint8_t
{
    SLOTS, // Each a colour of the palette line it is drawn in: 0 transparent, 1-15 the code's, 64-254 own
    RGB,   // Each its own colour, with alpha
};

// The eight grey words ($000, $222, ... $EEE): one for each 3-bit step of a channel
constexpr std::array<uint16_t, 8> GREY_RAMP = {0x000, 0x222, 0x444, 0x666, 0x888, 0xAAA, 0xCCC, 0xEEE};

// How the code's whole-line operations have moved a line, for colours that have no slot (own
// colours, rgb pixels): GREY_RAMP run through every operation the code applies to the line's colours
// as a whole (never a write to named slots). ramp[c]'s channel is where the operations took a channel
// at step c (2c in the nibble). Every such operation takes each channel on its own (the Equip screen's
// dim only on a palette file's colours, whose nibbles are even: EquipDimTone), so this is exact.
struct LineTone
{
    std::array<uint16_t, 8> ramp = GREY_RAMP;
    bool replaced = false; // The poison's fill: every colour replaced (ramp holds the fill colour)
    bool Identity() const { return !replaced && ramp == GREY_RAMP; }
    bool operator==(const LineTone&) const = default;
};

// A palette line as the engine keeps it: the code's 16 words (exact game state), its own colours, and
// its tone
struct PaletteLine
{
    std::array<uint16_t, 16> words{};
    OwnColours own;
    LineTone tone;
    bool operator==(const PaletteLine&) const = default;
};

// The code's colour operations on a word's three nibbles (R bits 0-3, G 4-7, B 8-11): _palIterate's
// (script_visualfx.asm), which the shop's no-money darkening, the church's cure and the Spell Book run
// on a line's colours 1-14
// _subClampF by 1 (not below 0)
uint16_t SubOne(uint16_t colour);
// _addClampE by 1 (not above $E) then _minChannels with the bound's
uint16_t AddOneBounded(uint16_t colour, uint16_t bound);
// A step for each channel (d1's $00BBGGRR: red, green, blue)
using ChannelSteps = std::array<int, 3>;
// _addClampE: each channel plus its step, then at most $E (a channel at $F comes down even with a step
// of 0)
uint16_t AddClampE(uint16_t colour, const ChannelSteps& step);
// _subClampF then _maxChannels with the saved colour's (not below it)
uint16_t SubToSaved(uint16_t colour, const ChannelSteps& step, uint16_t saved);
// One of _palIterate's runs, as a script's flash chains them (CurePaletteEffect, SpellBook): steps
// times, each channel of its lines' colours 1-14 up by step (_palAdd), or, settling, down by step to
// the colours the flash found (_palSubToSaved); a step shows for sleep + 1 frames (Sleep)
struct PaletteRun
{
    ChannelSteps step{};
    int steps = 0;
    int sleep = 0;
    int lines = 1; // A bit each
    bool settle = false;
    int Frames() const { return steps * (sleep + 1); }
};
int CountSteps(std::span<const PaletteRun> runs);
// How many of the runs' steps are done on a frame of them, counting from 0 (a step is done as its
// first frame begins); before the first, none
int StepsOnFrame(std::span<const PaletteRun> runs, int frame);
// A line's colours after steps of the runs, from saved, the colours the flash found
std::array<uint16_t, 16> RunColours(const std::array<uint16_t, 16>& saved, std::span<const PaletteRun> runs, int steps, int line);
// The same runs on a whole line: its words' colours 1-14 (RunColours) and its tone. Its own colours
// stay as they are: the tone says how they show.
PaletteLine RunLine(const PaletteLine& saved, std::span<const PaletteRun> runs, int steps, int line);
// A step of the shop's darkening (_palIterate with SubOne: NoMoneyDarken), or of its brightening
// (AddOneBounded by the line stashed before: NoMoneyBrighten), likewise
PaletteLine NoMoneyStep(const PaletteLine& line, bool darken, const PaletteLine& stash);
// InitEquipGreyedOutPal (equipmenu.asm): the Equip screen's unequipped gear's colour from an icon's
uint16_t EquipDimWord(uint16_t colour);

// The same operations on a line's tone (each on every ramp word; saved, stash and base are the tone
// the operation started from, as the code's are the line's colours then)
// NoMoneyDarken's and NoMoneyBrighten's step (SubOne; AddOneBounded by the stash)
LineTone NoMoneyTone(const LineTone& tone, bool darken, const LineTone& stash);
// RunColours (the cure's, the Spell Book's)
LineTone RunTone(const LineTone& saved, std::span<const PaletteRun> runs, int steps, int line);
// One AddClampE step, and one SubToSaved step
LineTone AddClampETone(const LineTone& tone, const ChannelSteps& step);
LineTone SubToSavedTone(const LineTone& tone, const ChannelSteps& step, const LineTone& saved);
// The poison's fill (PaletteAnimator::Fill): every colour the fill colour
LineTone FillTone(uint16_t colour);
// InitEquipGreyedOutPal's dim, of the icons' line as its palette file gives it. No tone to start from:
// the menu dims InvItemPal alone, and on a word moved by an odd nibble step (SubOne's) the dim isn't
// channel by channel (its lsr.b #3 brings green's bit 0 down to red's bit 1), so no tone would be exact.
LineTone EquipDimTone();

// A colour that has no slot as a line's tone shows it, alpha kept. Per channel v: its nearest step c
// (round(v / 30), at most 7) and the residual r = v - 30c; d' the ramp's word c's display value.
// Replaced: d'. Untouched (d' = 30c): v. Pinned black (d' = 0): 0. Pinned white (d' = 210 > 30c): 210.
// Otherwise d' + r (0-255). So a display colour of a word w (r = 0) shows exactly as D(op(w)), and
// any other keeps its offset from the nearest code colour.
uint32_t ToneRgb(uint32_t rgba, const LineTone& tone);
// A fade's level k (RoomView::SetColourState's darkness): 1-7 darker (DarkenColour: each channel down
// k steps, black at 7), -1 to -7 brighter (BrightenColour: up -k steps, to 210; a channel above 210
// is never dimmed). Alpha kept. Equal to D(Palette::Shade(w, k)) on every word's display colour.
uint32_t ShadeRgb(uint32_t rgba, int level);
// The white fades' half of ShadeRgb: steps (1-7) brighter, ShadeRgb(rgba, -steps)
uint32_t BrightenRgb(uint32_t rgba, int steps);
// A visual effect that doesn't mix the channels (VisualEffect::MixesChannels) as a tone, in a line of
// that kind: Colour on GREY_RAMP
LineTone EffectTone(const VisualEffect& effect, VisualEffect::Line line);
// A visual effect's colours (VisualEffect::Colour) for a colour that has no slot, in a line of that
// kind: the Nole warp's dim and whitening and the red flash per channel (ToneRgb of the effect on
// GREY_RAMP); the grey and white flashes, which mix the channels, from the nearest word. Alpha kept.
uint32_t EffectRgb(const VisualEffect& effect, uint32_t rgba, VisualEffect::Line line);
// The grey flash's grey of a colour that has no slot (BlackFlash, screenflash.asm), alpha kept: the
// menu's used-up items' (docs/assets_format.md, Inventory graphics)
uint32_t GreyRgb(uint32_t rgba);
// An own colour or rgb pixel as shown, in the view's order: the line's tone, the fade's level (if
// the line's rule shades it: shaded), then the effect
uint32_t ShowOwn(uint32_t rgba, const LineTone& tone, int level, bool shaded, const VisualEffect& effect, VisualEffect::Line line);

// ShowOwn as a table for each channel's 256 values, for a whole rgb image: valid while the effect
// doesn't mix the channels (VisualEffect::MixesChannels: then ShowOwn each pixel)
struct ToneLut
{
    std::array<uint8_t, 256> red{}, green{}, blue{};
    uint32_t operator()(uint32_t rgba) const { return Rgba(red[RedOf(rgba)], green[GreenOf(rgba)], blue[BlueOf(rgba)], AlphaOf(rgba)); }
};
ToneLut MakeToneLut(const LineTone& tone, int level, bool shaded, const VisualEffect& effect, VisualEffect::Line line);

#endif // _PALETTE_OPS_H_
