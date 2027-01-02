// palette_ops_test (T1): PaletteOps.h's colours against the code's words, with no ROM or archive.
//
// On every word (4096) or every display word (the 512 with bit 0 of each nibble clear, which is all
// a line's colours ever are in a vanilla archive):
//   - GenesisToRgb is Palette::GenesisToSdlColour's D(w), and NearestWord(D(w)) the display word;
//   - ShadeRgb(D(w), k) is D(Palette::Shade(w, k)) at every fade level -7..7;
//   - a tone made by each whole-line operation shows D(w) as D(op(w)): the no-money darkening and
//     brightening (SubOne, AddOneBounded), the cure (RunColours at every step of its runs),
//     the Spell Book's AddClampE and SubToSaved steps, the poison's fill, the Equip screen's dim;
//   - EffectRgb is D(VisualEffect::Colour(w)) in every line kind on every frame of every effect;
//   - ShowOwn is the view's order (tone, fade, effect) and ToneLut is ShowOwn channel by channel;
// and a colour between the code's steps keeps its offset from the nearest one, pinned at black and
// white.
#include "Check.h"

#include "GameRandom.h"
#include "Palette.h"
#include "PaletteOps.h"
#include "VisualEffect.h"

#include <array>
#include <cstdio>
#include <string>
#include <vector>

namespace
{
    std::string Hex(uint32_t value)
    {
        char text[16];
        std::snprintf(text, sizeof text, "%08X", value);
        return text;
    }

    uint32_t Sdl(SDL_Color colour)
    {
        return Rgba(colour.r, colour.g, colour.b, colour.a);
    }

    std::vector<uint16_t> DisplayWords()
    {
        std::vector<uint16_t> words;
        for (uint16_t w = 0; w < 0x1000; ++w)
        {
            if ((w & 0xEEE) == w)
            {
                words.push_back(w);
            }
        }
        return words;
    }

    // The tone shows every display word as the operation leaves it
    // CurePaletteEffect's runs (rules.yaml's CurePalette): on lines 0 and 2
    const std::array<PaletteRun, 3> CURE{{{{0, 1, 2}, 8, 1, 5, false}, {{2, 1, 1}, 8, 1, 5, false}, {{2, 2, 2}, 8, 1, 5, true}}};

    template <class Op> void ToneMatches(const char* what, const LineTone& tone, Op op)
    {
        int bad = 0;
        for (const uint16_t w : DisplayWords())
        {
            const uint32_t expected = GenesisToRgb(op(w));
            const uint32_t shown = ToneRgb(GenesisToRgb(w), tone);
            if (shown != expected && bad++ < 3)
            {
                CHECK_MSG(false, std::string(what) + ": word " + Hex(w) + " shows " + Hex(shown) + ", the code's " + Hex(expected));
            }
        }
        CHECK_MSG(bad == 0, std::string(what) + ": " + std::to_string(bad) + " words differ");
    }

    void Conversions()
    {
        int bad = 0;
        for (uint16_t w = 0; w < 0x1000; ++w)
        {
            const uint32_t d = GenesisToRgb(w);
            const SDL_Color expected{static_cast<uint8_t>((w & 0x000E) * 15), static_cast<uint8_t>(((w & 0x00E0) >> 4) * 15),
                                     static_cast<uint8_t>(((w & 0x0E00) >> 8) * 15), 0xFF};
            bad += d != Sdl(expected) || Sdl(Palette::GenesisToSdlColour(w)) != d || NearestWord(d) != (w & 0xEEE) ||
                   Palette::SdlColourToGenesis(Palette::RgbaToSdl(d)) != (w & 0xEEE);
        }
        CHECK_MSG(bad == 0, "D(w) and NearestWord on all 4096 words: " + std::to_string(bad) + " differ");
        CHECK(GenesisToRgb(0xEEE) == Rgba(COLOUR_WHITE, COLOUR_WHITE, COLOUR_WHITE));
        CHECK(NearestWord(Rgba(255, 255, 255)) == 0xEEE);
        CHECK(NearestWord(Rgba(14, 15, 44)) == 0x220);
    }

    void Shades()
    {
        int bad = 0;
        for (uint16_t w = 0; w < 0x1000; ++w)
        {
            for (int level = -7; level <= 7; ++level)
            {
                const uint32_t shown = ShadeRgb(GenesisToRgb(w), level);
                const uint32_t expected = GenesisToRgb(Palette::Shade(w, level));
                if (shown != expected && bad++ < 3)
                {
                    CHECK_MSG(false, "ShadeRgb(" + Hex(w) + ", " + std::to_string(level) + ") " + Hex(shown) + " vs " + Hex(expected));
                }
            }
        }
        CHECK_MSG(bad == 0, "ShadeRgb on 4096 words x 15 levels: " + std::to_string(bad) + " differ");
        // Between the steps: an offset kept, black at 7, never dimmed above white
        CHECK(ShadeRgb(Rgba(100, 31, 7, 0x80), 1) == Rgba(70, 1, 0, 0x80));
        CHECK(ShadeRgb(Rgba(250, 250, 250), 7) == Rgba(0, 0, 0));
        CHECK(ShadeRgb(Rgba(250, 100, 5), -2) == Rgba(250, 160, 65));
        CHECK(ShadeRgb(Rgba(250, 200, 5), -7) == Rgba(250, 210, 210));
    }

    void Tones()
    {
        // The whole-line operations, from the identity and from a moved tone
        ToneMatches("identity", LineTone{}, [](uint16_t w) { return w; });
        const LineTone dark = NoMoneyTone(LineTone{}, true, LineTone{});
        ToneMatches("no money: darken", dark, [](uint16_t w) { return SubOne(w); });
        LineTone darker = dark;
        for (int i = 0; i < 6; ++i)
        {
            darker = NoMoneyTone(darker, true, LineTone{});
        }
        ToneMatches("no money: darken 7", darker, [](uint16_t w) {
            for (int i = 0; i < 7; ++i)
            {
                w = SubOne(w);
            }
            return w;
        });
        LineTone back = darker;
        for (int i = 0; i < 3; ++i)
        {
            back = NoMoneyTone(back, false, LineTone{});
        }
        ToneMatches("no money: brighten 3 to the stash", back, [](uint16_t w) {
            const uint16_t stash = w;
            for (int i = 0; i < 7; ++i)
            {
                w = SubOne(w);
            }
            for (int i = 0; i < 3; ++i)
            {
                w = AddOneBounded(w, stash);
            }
            return w;
        });
        for (int steps = 0; steps <= 26; ++steps)
        {
            ToneMatches(("cure " + std::to_string(steps)).c_str(), RunTone(LineTone{}, CURE, steps, 2), [&](uint16_t w) {
                std::array<uint16_t, 16> base{};
                base.fill(w);
                return RunColours(base, CURE, steps, 2)[7];
            });
        }
        const LineTone pulse = AddClampETone(AddClampETone(LineTone{}, {1, 2, 0}), {1, 2, 0});
        ToneMatches("AddClampE twice", pulse, [](uint16_t w) { return AddClampE(AddClampE(w, {1, 2, 0}), {1, 2, 0}); });
        ToneMatches("SubToSaved", SubToSavedTone(pulse, {2, 1, 2}, LineTone{}), [](uint16_t w) {
            return SubToSaved(AddClampE(AddClampE(w, {1, 2, 0}), {1, 2, 0}), {2, 1, 2}, w);
        });
        ToneMatches("poison fill", FillTone(0x0A4E), [](uint16_t) { return uint16_t{0x0A4E}; });
        ToneMatches("equip dim", EquipDimTone(), [](uint16_t w) { return EquipDimWord(w); });
        // InitEquipGreyedOutPal (equipmenu.asm): blue down a step, red and green gone. On an odd green
        // (which no palette file's colour has) the shift would bring its bit 0 into red: why the dim's
        // tone starts from the palette alone, never from a tone other operations moved
        CHECK(EquipDimWord(0x0010) == 0x0002);
        CHECK(EquipDimWord(0x0ECA) == 0x0C00);
        CHECK(EquipDimWord(0x0000) == 0x0000);
        // The code's routines themselves (script_visualfx.asm: _subClampF not below 0, _addClampE not above
        // $E even by a step of 0, _minChannels and _maxChannels)
        CHECK(SubOne(0x0234) == 0x0123 && SubOne(0x0E10) == 0x0D00 && SubOne(0x0000) == 0x0000);
        CHECK(AddOneBounded(0x00DE, 0x0EEE) == 0x01EE && AddOneBounded(0x00DE, 0x00CC) == 0x00CC);
        CHECK(AddClampE(0x0C21, {1, 2, 3}) == 0x0E42 && AddClampE(0x000F, {0, 0, 0}) == 0x000E);
        CHECK(SubToSaved(0x0246, {2, 2, 2}, 0x02A0) == 0x02A4 && SubToSaved(0x0001, {2, 0, 0}, 0x0000) == 0x0000);

        // Between the steps: an offset kept, pinned at black and white; alpha kept
        LineTone up = AddClampETone(LineTone{}, {2, 0, 0});
        CHECK(ToneRgb(Rgba(40, 40, 40, 0x7F), up) == Rgba(70, 40, 40, 0x7F));
        CHECK(ToneRgb(Rgba(185, 0, 0), up) == Rgba(210, 0, 0)); // Pinned white: step 6 to $E
        CHECK(ToneRgb(Rgba(200, 0, 0), up) == Rgba(200, 0, 0));
        CHECK(ToneRgb(Rgba(250, 0, 0), up) == Rgba(250, 0, 0)); // Untouched: step 7 stays $E
        CHECK(ToneRgb(Rgba(35, 35, 35), dark) == Rgba(0, 0, 0));
        CHECK(ToneRgb(Rgba(65, 65, 65), dark) == Rgba(35, 35, 35));
        CHECK(ToneRgb(Rgba(17, 140, 250, 3), FillTone(0x0A4E)) == Rgba(210, 60, 150, 3));
        CHECK(LineTone{}.Identity() && !dark.Identity() && !FillTone(0).Identity());
    }

    // Every line kind on every frame of every effect (the flashes as they show)
    void Effects()
    {
        int bad = 0, frames = 0, mixing = 0;
        const auto compare = [&](const VisualEffect& effect, const std::string& where) {
            ++frames;
            for (const auto line : {VisualEffect::Line::ROOM, VisualEffect::Line::STATUS_BAR, VisualEffect::Line::OTHER})
            {
                mixing += effect.MixesChannels(line);
                for (uint16_t w = 0; w < 0x1000; ++w)
                {
                    const uint32_t shown = EffectRgb(effect, (GenesisToRgb(w) & 0xFFFFFF00u) | 0x40u, line);
                    const uint32_t expected = (GenesisToRgb(effect.Colour(w, line)) & 0xFFFFFF00u) | 0x40u;
                    if (shown != expected && bad++ < 3)
                    {
                        CHECK_MSG(false, where + " line " + std::to_string(static_cast<int>(line)) + " word " + Hex(w) + ": " +
                                             Hex(shown) + " vs " + Hex(expected));
                    }
                }
            }
        };
        for (int id = 0; id < VisualEffect::ID_COUNT; ++id)
        {
            VisualEffect effect;
            GameRandom random(1);
            const auto which = static_cast<VisualEffect::Id>(id);
            effect.Start(which);
            const int duration = VisualEffect::IsFlash(which) ? 4 : VisualEffect::Duration(which);
            for (int frame = 0; frame <= duration && effect.Active(); ++frame)
            {
                compare(effect, "effect " + std::to_string(id) + " frame " + std::to_string(frame));
                effect.Tick(random);
            }
        }
        CHECK_MSG(bad == 0, "EffectRgb on " + std::to_string(frames) + " frames: " + std::to_string(bad) + " differ");
        CHECK_MSG(mixing > 0, "the grey flashes mix the channels");

        // Every view-side state (K17: dim with the grey flash, brightness with the white), on all
        // 4096 words, for a Nole warp (whose whitening covers the status bar) and a flash
        bad = 0;
        int states = 0;
        for (const auto id : {VisualEffect::Id::NOLE_OUT, VisualEffect::Id::RED})
        {
            for (int dim = 0; dim <= 7; ++dim)
            {
                for (int brightness = -7; brightness <= 7; ++brightness)
                {
                    for (int flash = 0; flash <= 3; ++flash)
                    {
                        const VisualEffect effect = VisualEffect::WithColours(id, dim, brightness, flash);
                        ++states;
                        for (const auto line : {VisualEffect::Line::ROOM, VisualEffect::Line::STATUS_BAR, VisualEffect::Line::OTHER})
                        {
                            for (uint16_t w = 0; w < 0x1000; ++w)
                            {
                                const uint32_t shown = EffectRgb(effect, GenesisToRgb(w), line);
                                const uint32_t expected = GenesisToRgb(effect.Colour(w, line));
                                if (shown != expected && bad++ < 3)
                                {
                                    CHECK_MSG(false, "dim " + std::to_string(dim) + " brightness " + std::to_string(brightness) + " flash " +
                                                         std::to_string(flash) + " line " + std::to_string(static_cast<int>(line)) +
                                                         " word " + Hex(w) + ": " + Hex(shown) + " vs " + Hex(expected));
                                }
                            }
                        }
                    }
                }
            }
        }
        CHECK_MSG(bad == 0, "EffectRgb in " + std::to_string(states) + " colour states on 4096 words: " + std::to_string(bad) + " differ");
        // An own colour brighter than the code's white isn't dimmed by the whitening, nor by a fade's
        const VisualEffect whitening = VisualEffect::WithColours(VisualEffect::Id::NOLE_IN, 0, 3, 0);
        CHECK(EffectRgb(whitening, Rgba(250, 100, 0, 0x22), VisualEffect::Line::ROOM) == Rgba(250, 190, 90, 0x22));
        CHECK(BrightenRgb(Rgba(250, 0, 0), 3) == Rgba(250, 90, 90));
        CHECK(EffectRgb(whitening, Rgba(250, 100, 0), VisualEffect::Line::STATUS_BAR) == Rgba(250, 190, 90));
        CHECK(EffectRgb(VisualEffect::WithColours(VisualEffect::Id::RED, 0, 3, 3), Rgba(250, 100, 0), VisualEffect::Line::STATUS_BAR) ==
              Rgba(250, 100, 0));
    }

    // The view's order (RoomView: Shade if the line is shaded, then the effect) on the tone's words
    void Shown()
    {
        int bad = 0, bad_lut = 0, mixing = 0;
        VisualEffect effect;
        GameRandom random(1);
        effect.Start(VisualEffect::Id::NOLE_OUT);
        const LineTone tone = RunTone(LineTone{}, CURE, 5, 0);
        for (int frame = 0; frame < VisualEffect::Duration(VisualEffect::Id::NOLE_OUT); frame += 37)
        {
            for (int level = -7; level <= 7; level += 2)
            {
                for (const bool shaded : {false, true})
                {
                    for (const auto line : {VisualEffect::Line::ROOM, VisualEffect::Line::STATUS_BAR, VisualEffect::Line::OTHER})
                    {
                        // (A table for each channel can't hold the flashes that mix them)
                        const bool mixes = effect.MixesChannels(line);
                        mixing += mixes;
                        const ToneLut lut = MakeToneLut(tone, level, shaded, effect, line);
                        for (const uint16_t w : DisplayWords())
                        {
                            uint16_t word = w;
                            std::array<uint16_t, 16> base{};
                            base.fill(word);
                            word = RunColours(base, CURE, 5, 0)[3];
                            word = shaded ? Palette::Shade(word, level) : word;
                            const uint32_t expected = GenesisToRgb(effect.Colour(word, line));
                            const uint32_t shown = ShowOwn(GenesisToRgb(w), tone, level, shaded, effect, line);
                            bad += shown != expected;
                            bad_lut += !mixes && lut(GenesisToRgb(w)) != expected;
                        }
                    }
                }
            }
            for (int i = 0; i < 37; ++i)
            {
                effect.Tick(random);
            }
        }
        CHECK_MSG(bad == 0, "ShowOwn in the view's order: " + std::to_string(bad) + " differ");
        CHECK_MSG(bad_lut == 0, "ToneLut in the view's order: " + std::to_string(bad_lut) + " differ");
        CHECK_MSG(mixing > 0, "the Nole warp's strobe among the frames");
        // The LUT is per channel and keeps alpha
        const ToneLut lut = MakeToneLut(LineTone{}, 2, true, VisualEffect{}, VisualEffect::Line::ROOM);
        CHECK(lut(Rgba(100, 200, 5, 9)) == Rgba(40, 140, 0, 9));
    }

    void Own()
    {
        OwnColours own;
        CHECK(own.Empty() && !own.Has(64));
        own.Set(64, Rgba(1, 2, 3, 0));
        CHECK(!own.Empty() && own.Has(64) && own.rgba[64] == Rgba(1, 2, 3, 0) && !own.Has(-1) && !own.Has(256));
        OwnColours over;
        over.Set(200, Rgba(9, 9, 9));
        over.Set(64, Rgba(7, 7, 7));
        own.Overlay(over);
        CHECK(own.Has(200) && own.rgba[64] == Rgba(7, 7, 7) && own.set.count() == 2);
        PaletteLine a, b;
        CHECK(a == b);
        b.own = own;
        CHECK(!(a == b));
    }
}

int main()
{
    Conversions();
    Shades();
    Tones();
    Effects();
    Shown();
    Own();
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
