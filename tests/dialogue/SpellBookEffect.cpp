// spell_book_effect_test: the Destel church's set piece (dialogue::SpellBookEffect) by its stock values
// and by others: its frames, its palette steps, _buildWaveTable's words (those a model of the routine
// on the ROM's own SineTable gives), the words each line of the screen takes, and what is refused; and
// the church cure's runs (MakeCureRuns). Needs no ROM or archive.
#include "collision/Check.h"

#include "VisualEffect.h"
#include "dialogue/SpellBookEffect.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>

namespace D = Landstalker::Dialogue;
using dialogue::SpellBookEffect;

namespace
{
SineTable Sines()
{
    SineTable table;
    for (std::size_t angle = 0; angle < SineTable::STEPS; ++angle)
    {
        table.values[angle] = static_cast<int16_t>(VisualEffect::Sine(static_cast<int>(angle)));
    }
    return table;
}

SpellBookEffect Made(const D::SpellBook& rules)
{
    std::string why;
    auto effect = SpellBookEffect::Make(rules, Sines(), why);
    CHECK_MSG(effect.has_value(), why);
    return effect ? std::move(*effect) : *SpellBookEffect::Make({}, Sines(), why);
}

void Wave()
{
    const SpellBookEffect effect = Made({});
    const auto& buffer = effect.Buffer();
    CHECK_EQ(buffer.size(), std::size_t{1120});
    const auto moves = [](int16_t word) { return (word >> 8) != 0; };
    const auto set = [](int16_t word) { return word != 0; };
    CHECK_EQ(std::find_if(buffer.begin(), buffer.end(), set) - buffer.begin(), 173);
    CHECK_EQ(buffer.rend() - std::find_if(buffer.rbegin(), buffer.rend(), set) - 1, 959);
    CHECK_EQ(std::find_if(buffer.begin(), buffer.end(), moves) - buffer.begin(), 193);
    CHECK_EQ(*std::max_element(buffer.begin(), buffer.end()), int16_t{2738});
    CHECK_EQ(*std::min_element(buffer.begin(), buffer.end()), int16_t{-2759});
    uint32_t hash = 0;
    for (const int16_t word : buffer)
    {
        hash = hash * 31 + static_cast<uint16_t>(word);
    }
    CHECK_EQ(hash, 0xEFAEDD79u);
    for (const auto& [at, word] : {std::pair{192, 220}, {300, -383}, {799, -813}, {800, -1441}, {801, -2199}, {959, 172}})
    {
        CHECK_EQ(int{buffer[static_cast<std::size_t>(at)]}, word);
    }
}

void Frames()
{
    const SpellBookEffect effect = Made({});
    CHECK_EQ(effect.Frames(), 994);
    CHECK_EQ(effect.RestoreFrame(), 993);
    CHECK(!effect.Rippling(16) && effect.Rippling(17) && effect.Rippling(976) && !effect.Rippling(977));
    // A step every other frame, 8 up then 8 down
    for (const auto& [frame, steps] : {std::pair{0, 0}, {1, 1}, {2, 1}, {3, 2}, {15, 8}, {16, 8}, {17, 8}, {976, 8}, {977, 9}, {978, 9}, {979, 10},
                                       {991, 16}, {992, 16}, {993, 16}})
    {
        CHECK_MSG(effect.Steps(frame) == steps, "frame " + std::to_string(frame) + ": " + std::to_string(effect.Steps(frame)) + " steps");
    }
    std::array<uint16_t, 16> saved{};
    saved[0] = 0x222;
    saved[1] = 0xCCC;
    saved[2] = 0x246;
    saved[3] = 0xFFF;
    saved[15] = 0x0EE;
    CHECK(effect.Colours(0, 0, saved) == saved);
    CHECK_EQ(effect.Colours(1, 0, saved)[2], uint16_t{0x347});
    CHECK_EQ(effect.Colours(16, 0, saved)[2], uint16_t{0xA4E});
    CHECK_EQ(effect.Colours(500, 0, saved)[1], uint16_t{0xECE});
    CHECK_EQ(effect.Colours(977, 0, saved)[2], uint16_t{0x94D});
    // (_addClampE takes an odd top channel down to $E, _maxChannels then back to the saved $F)
    CHECK_EQ(effect.Colours(1, 0, saved)[3], uint16_t{0xEEE});
    CHECK_EQ(effect.Colours(977, 0, saved)[3], uint16_t{0xFFF});
    CHECK(effect.Colours(991, 0, saved) == saved && effect.Colours(993, 0, saved) == saved);
    // Colours 0 and 15, and the player's line, as they were
    CHECK_EQ(effect.Colours(500, 0, saved)[0], saved[0]);
    CHECK_EQ(effect.Colours(500, 0, saved)[15], saved[15]);
    CHECK(effect.Colours(500, 2, saved) == saved);
}

void Lines()
{
    const SpellBookEffect effect = Made({});
    const auto& buffer = effect.Buffer();
    CHECK(effect.Rows(16).empty() && effect.Rows(977).empty());
    bool same = true;
    for (int frame = 17; frame <= 976; ++frame)
    {
        const auto rows = effect.Rows(frame);
        same = same && rows.size() == 161;
        for (int row = 0; same && row < 161; ++row)
        {
            same = rows[static_cast<std::size_t>(row)] == buffer[static_cast<std::size_t>(frame - 17 + row)] &&
                   effect.Word(frame, 24 + row) == rows[static_cast<std::size_t>(row)];
        }
    }
    CHECK_MSG(same, "each frame's 161 words, from the next word of the buffer, on lines 24 to 184");
    // Above and below the game's band: the buffer's, 0 past its ends and outside the ripple
    CHECK_EQ(effect.Word(417, 0), buffer[376]);
    CHECK_EQ(effect.Word(417, 250), buffer[626]);
    CHECK_EQ(effect.Word(17, 23), int16_t{0});
    CHECK_EQ(effect.Word(976, 24 + 161), int16_t{0});
    CHECK_EQ(effect.Word(16, 100), int16_t{0});
    CHECK_EQ(effect.Word(977, 100), int16_t{0});
    const dialogue::ScreenWave wave{std::make_shared<const SpellBookEffect>(effect), 417};
    CHECK(wave.Offset(60) == static_cast<float>(buffer[436]) / 256.0f);
    // A view with the player's anchor on its row 150 shows the game's line 104 there
    const auto offsets = wave.Offsets(150, 300);
    CHECK(offsets.size() == 300 && offsets[150] == wave.Offset(104) && offsets[0] == wave.Offset(-46) && offsets[299] == wave.Offset(253));
    CHECK(wave.Offset(104) != 0.0f && wave.Offset(104) != wave.Offset(105));
}

// Every value the data's, none the code's
void Values()
{
    D::SpellBook rules;
    rules.clear = 50;
    rules.wave = 3;
    rules.first = {0x4000, 0, 0, 0x100, 0x10, 1, 3};
    rules.second_amplitude_step = 0x20;
    rules.second_count = 1;
    rules.pulse = {2, 0, 0, 4, 0, 3};
    rules.frames = 10;
    rules.first_row = 5;
    rules.rows = 7;
    rules.shift = 4;
    rules.settle = {1, 0, 0, 5, 2, 2};
    const SpellBookEffect effect = Made(rules);
    // sin(sin(64)) = sin(256) = 0 at that phase: a phase whose sine's sine isn't
    CHECK(std::all_of(effect.Buffer().begin(), effect.Buffer().end(), [](int16_t word) { return word == 0; }));
    rules.first.phase = 0x1000;
    const SpellBookEffect waves = Made(rules);
    const int value = VisualEffect::Sine(VisualEffect::Sine(0x10));
    CHECK(value != 0);
    // The amplitude steps by 16, 17, 18, 19, then by 32, 33
    const std::array<int, 6> amplitudes{0x100, 0x110, 0x121, 0x133, 0x146, 0x166};
    for (std::size_t i = 0; i < waves.Buffer().size(); ++i)
    {
        const int expected = i >= 3 && i < 9 ? (value * amplitudes[i - 3]) >> 8 : 0;
        CHECK_MSG(waves.Buffer()[i] == expected, "word " + std::to_string(i));
    }
    // 1 + 3 steps of 1 frame + 10 + 2 steps of 3 + 1
    CHECK_EQ(waves.Frames(), 21);
    CHECK(!waves.Rippling(3) && waves.Rippling(4) && waves.Rippling(13) && !waves.Rippling(14));
    CHECK_EQ(waves.Rows(4).size(), std::size_t{7});
    CHECK_EQ(waves.Word(4, 5 + 3), waves.Buffer()[3]);
    CHECK_EQ(waves.Steps(3), 3);
    CHECK_EQ(waves.Steps(14), 4);
    CHECK_EQ(waves.Steps(16), 4);
    CHECK_EQ(waves.Steps(17), 5);
    std::array<uint16_t, 16> saved{};
    CHECK_EQ(waves.Colours(4, 2, saved)[1], uint16_t{6});
    CHECK_EQ(waves.Colours(4, 0, saved)[1], uint16_t{0});
    CHECK_EQ(waves.Colours(14, 2, saved)[1], uint16_t{5});
    const dialogue::ScreenWave wave{std::make_shared<const SpellBookEffect>(waves), 4};
    CHECK(wave.Offset(8) == static_cast<float>(waves.Buffer()[3]) / 16.0f);
}

void Refused()
{
    const auto why_not = [](const D::SpellBook& rules) {
        std::string why;
        CHECK(!SpellBookEffect::Make(rules, Sines(), why));
        return why;
    };
    D::SpellBook line;
    line.settle.lines = 2;
    CHECK_MSG(why_not(line).find("line 1 or 3") != std::string::npos, why_not(line));
    D::SpellBook past;
    past.clear = 800; // (The wave's words end at 960)
    CHECK(!why_not(past).empty());

    std::string why;
    const auto cure = dialogue::MakeCureRuns({}, why);
    CHECK(cure && cure->size() == 3 && CountSteps(*cure) == 24);
    D::CurePalette rules;
    rules.lines = 9;
    CHECK(!dialogue::MakeCureRuns(rules, why) && why.find("CurePalette") != std::string::npos);
    rules = {};
    rules.steps = 0;
    CHECK(!dialogue::MakeCureRuns(rules, why));
}
} // namespace

int main()
{
    Wave();
    Frames();
    Lines();
    Values();
    Refused();
    std::printf("spell_book_effect_test: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
