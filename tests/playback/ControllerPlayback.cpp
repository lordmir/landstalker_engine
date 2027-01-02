// controller_playback_test: the engine's controller playback (src/ControllerPlayback.h) against the
// reference model's PlaybackInput and ProcessControlScript (reference/game_model.h) and, given the
// releases' ROMs, against each ROM's own PlaybackInput and ProcessControlScript run on the 68000
// interpreter of the WaitForCondition oracle (conditions/m68k/Cpu.h): three sides, compared after
// every frame on W (g_ControllerPlayback), the offset (g_InputPlaybackAddr less the table's start),
// whether the frame read the real pad (the ROM's run reaching _liveInput), and the buttons played.
//
// - Every sequence k of the release's table: Start(k), then 2000 frames.
// - A seeded fuzz interleaving starts, locks, stops, raw writes of the word and frames.
// - By hand: a refused start, a lock, a stop, a raw write, Snapshot and Restore, the debug line and
//   the owner each keeps, the log's lines.
// - Synthetic tables for what the release's has none of: a last step of timer 1 (no frame played),
//   a hold with buttons, timers 0 and $FF (counted to the hold), a step of no buttons and timer 0
//   (W 0 after its fetch); and, the engine's alone (the ROM's byte-wise seek can't hold it), 128
//   frames. Engine against model always; against each ROM given, its table's bytes replaced.
//
// The engine plays the archive's table (AssetSource::GetInputPlaybackRules), the model and the ROM
// the ROM's bytes (InputPlayback, found through PlaybackInput's lea): the archive's, packed, must be
// those bytes. The routines are found in each ROM by their code, not their addresses.
//
// Usage: controller_playback_test [--archive RELEASE=archive.zip --rom RELEASE=rom.bin]...
// Without arguments (ctest): the synthetic tables, engine against model. The archives and ROMs are the
// user's, given as arguments. Exits 1 if a check fails.
#include "Check.h"

#include "AssetSource.h"
#include "ControllerPlayback.h"
#include "game_model.h"
#include "m68k/Cpu.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace
{
    constexpr int FRAMES = 2000;
    constexpr int FUZZ_OPERATIONS = 40000;
    constexpr uint32_t RETURN_SENTINEL = 0xF00000; // No code lives there: a run ends at the rts to it
    constexpr long MAX_STEPS = 100000;
    // The model's pad on a frame that reads it (against 0 on a copy: see ModelSide::Read)
    constexpr uint8_t LIVE_PAD = 0xFF;
    // RAM (include/ram.inc): the same in all six releases, checked against the routines' operands
    constexpr uint32_t CONTROLLER_PLAYBACK = 0xFF12DE;
    constexpr uint32_t INPUT_PLAYBACK_ADDR = 0xFF1870;

    using Rules = InputPlaybackRules;

    // The table packed as the ROM holds it: each step's buttons and timer, each sequence's $80, the $FF pad
    std::vector<uint8_t> Pack(const Rules& rules)
    {
        std::vector<uint8_t> bytes;
        for (const Rules::Sequence& sequence : rules.sequences)
        {
            for (const Rules::Step& step : sequence.steps)
            {
                bytes.push_back(step.buttons);
                bytes.push_back(step.timer);
            }
            bytes.push_back(0x80);
        }
        bytes.push_back(0xFF);
        return bytes;
    }

    // One frame's result, as each side gives it
    struct Frame
    {
        uint16_t word = 0;
        uint32_t offset = 0;
        bool live = false;
        uint8_t buttons = 0; // On a frame that played the table (not live)
        bool operator==(const Frame&) const = default;
    };

    std::string Show(const Frame& f)
    {
        char text[96];
        std::snprintf(text, sizeof(text), "W $%04X offset $%X %s", f.word, f.offset, f.live ? "live" : "played");
        std::string out = text;
        if (!f.live)
        {
            std::snprintf(text, sizeof(text), " buttons $%02X", f.buttons);
            out += text;
        }
        return out;
    }

    // A side: the operations, and the state after each
    class Side
    {
    public:
        virtual ~Side() = default;
        virtual void Start(uint8_t k) = 0;
        virtual void Write(uint16_t word) = 0; // A lock ($00FE), a stop (0) or any word
        virtual Frame Read() = 0;
        virtual Frame State() = 0;
    };

    class EngineSide : public Side
    {
    public:
        explicit EngineSide(std::shared_ptr<const Rules> rules) : playback(std::move(rules)) {}
        void Start(uint8_t k) override
        {
            CHECK(playback.Start(k, {ControllerPlayback::Owner::Kind::SCENARIO}));
        }
        void Write(uint16_t word) override
        {
            const ControllerPlayback::Owner owner{ControllerPlayback::Owner::Kind::SCENARIO};
            if (word == 0)
            {
                playback.Stop(owner);
            }
            else if (word == ControllerPlayback::LOCK_WORD)
            {
                playback.Lock(owner);
            }
            else
            {
                playback.SetWord(word, owner);
            }
        }
        Frame Read() override
        {
            const auto buttons = playback.Read();
            Frame f = State();
            f.live = !buttons;
            f.buttons = buttons.value_or(0);
            return f;
        }
        Frame State() override { return Frame{playback.Word(), playback.Offset(), false, 0}; }
        ControllerPlayback playback;
    };

    class ModelSide : public Side
    {
    public:
        explicit ModelSide(std::vector<uint8_t> table) { r.inputPlayback = std::move(table); }
        void Start(uint8_t k) override { lsgm::PlaybackInput(r, k); }
        void Write(uint16_t word) override { r.controllerPlayback = word; }
        Frame Read() override
        {
            // A frame that reads the pad is one whose g_Controller1State follows it: run on a copy
            // with another pad
            lsgm::Ram other = r;
            lsgm::ProcessControlScript(other, 0x00);
            lsgm::ProcessControlScript(r, LIVE_PAD);
            Frame f = State();
            f.live = r.controller1 != other.controller1;
            f.buttons = f.live ? 0 : r.controller1;
            return f;
        }
        Frame State() override { return Frame{r.controllerPlayback, r.inputPlaybackAddr, false, 0}; }
        lsgm::Ram r;
    };

    // The routines, found in a ROM by their code
    struct Routines
    {
        uint32_t playback_input = 0, process_control_script = 0, live_input = 0, table = 0, controller1 = 0;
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
        // PlaybackInput (playbackinput.asm:7-22): ext.w d0; lea InputPlayback(pc),a0; subq.w #1,d0;
        // bmi.s; cmpi.b #$80,(a0)+; bne.s; dbf d0; move.b (a0)+,(g_ControllerPlayback).l;
        // move.b (a0)+,(g_ControllerPlaybackTimer).l; move.l a0,(g_InputPlaybackAddr).l; rts
        const std::vector<int> input = {0x48, 0x80, 0x41, 0xFA, -1,   -1,   0x53, 0x40, 0x6B, 0x0A, 0x0C, 0x18, 0x00, 0x80,
                                        0x66, 0xFA, 0x51, 0xC8, 0xFF, 0xF8, 0x13, 0xD8, 0x00, 0xFF, 0x12, 0xDE, 0x13, 0xD8,
                                        0x00, 0xFF, 0x12, 0xDF, 0x23, 0xC8, 0x00, 0xFF, 0x18, 0x70, 0x4E, 0x75};
        // ProcessControlScript (gameloop.asm:69-92), to _liveInput's tst.b (g_PlayerAnimation).l
        const std::vector<int> control = {
            0x30, 0x39, 0x00, 0xFF, 0x12, 0xDE, 0x67, 0x36, 0x13, 0xF9, 0x00, 0xFF, 0x12, 0xDE, -1,   -1,   -1,   -1,
            0x0C, 0x00, 0x00, 0xFE, 0x67, 0x1E, 0x53, 0x00, 0x66, 0x14, 0x20, 0x79, 0x00, 0xFF, 0x18, 0x70, 0x10, 0x18,
            0x6B, 0x12, 0xE1, 0x48, 0x10, 0x18, 0x23, 0xC8, 0x00, 0xFF, 0x18, 0x70, 0x33, 0xC0, 0x00, 0xFF, 0x12, 0xDE,
            0x4E, 0x75, 0x42, 0x79, 0x00, 0xFF, 0x12, 0xDE, 0x4A, 0x39};
        const auto a = FindAll(rom, input);
        const auto b = FindAll(rom, control);
        if (a.size() != 1 || b.size() != 1)
        {
            std::printf("FAIL %s: PlaybackInput found %zu times, ProcessControlScript %zu times (once each wanted)\n",
                        name.c_str(), a.size(), b.size());
            return std::nullopt;
        }
        Routines r;
        r.playback_input = static_cast<uint32_t>(a[0]);
        // lea d16(pc): from the extension word's address
        r.table = static_cast<uint32_t>(a[0] + 4 + static_cast<int16_t>(rom[a[0] + 4] << 8 | rom[a[0] + 5]));
        r.process_control_script = static_cast<uint32_t>(b[0]);
        // beq.s _liveInput's target, the tst.b at its end
        r.live_input = static_cast<uint32_t>(b[0] + 8 + rom[b[0] + 7]);
        r.controller1 = Long(rom, b[0] + 14);
        if (r.live_input != b[0] + control.size() - 2)
        {
            std::printf("FAIL %s: ProcessControlScript's beq.s doesn't reach _liveInput\n", name.c_str());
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

    class RomSide : public Side
    {
    public:
        RomSide(const std::vector<uint8_t>& rom_, const Routines& at_) : rom(rom_), at(at_), program(rom), bus(rom), cpu(program, bus)
        {
            // g_InputPlaybackAddr at the table's start, as the other sides' offset 0
            bus.Write(INPUT_PLAYBACK_ADDR, 4, at.table);
        }
        void Start(uint8_t k) override
        {
            cpu.d[0] = k;
            Call(at.playback_input);
        }
        void Write(uint16_t word) override { bus.Write(CONTROLLER_PLAYBACK, 2, word); }
        Frame Read() override
        {
            const bool live = Call(at.process_control_script);
            Frame f = State();
            f.live = live;
            f.buttons = live ? 0 : static_cast<uint8_t>(bus.Read(at.controller1, 1));
            return f;
        }
        Frame State() override
        {
            return Frame{static_cast<uint16_t>(bus.Read(CONTROLLER_PLAYBACK, 2)), bus.Read(INPUT_PLAYBACK_ADDR, 4) - at.table, false, 0};
        }

    private:
        // Runs the routine to its rts, or to _liveInput (the real pad, which the interpreter has
        // none of): whether it reached it
        bool Call(uint32_t entry)
        {
            cpu.a[7] = 0xFFFE00;
            cpu.Push(RETURN_SENTINEL, 4);
            cpu.pc = entry;
            long steps = 0;
            while (cpu.pc != RETURN_SENTINEL)
            {
                if (cpu.pc == at.live_input)
                {
                    return true;
                }
                cpu.Step();
                if (++steps > MAX_STEPS)
                {
                    throw std::runtime_error("no return from " + m68k::Hex(entry));
                }
            }
            return false;
        }

        const std::vector<uint8_t>& rom;
        Routines at;
        m68k::Program program;
        RamBus bus;
        m68k::Cpu cpu;
    };

    // The sides' states after an operation, the engine's first: whether they agree (the first
    // differences printed)
    bool Agree(const std::vector<Frame>& frames, const std::vector<std::string>& names, const std::string& where)
    {
        bool ok = true;
        for (std::size_t i = 1; i < frames.size(); ++i)
        {
            if (frames[i] != frames[0])
            {
                CHECK_MSG(false, where + ": " + names[0] + " " + Show(frames[0]) + ", " + names[i] + " " + Show(frames[i]));
                ok = false;
            }
        }
        if (ok)
        {
            CHECK(true);
        }
        return ok;
    }

    struct Sides
    {
        std::vector<std::unique_ptr<Side>> sides;
        std::vector<std::string> names;

        bool Start(uint8_t k, const std::string& where)
        {
            std::vector<Frame> frames;
            for (auto& side : sides)
            {
                side->Start(k);
                frames.push_back(side->State());
            }
            return Agree(frames, names, where);
        }
        bool Write(uint16_t word, const std::string& where)
        {
            std::vector<Frame> frames;
            for (auto& side : sides)
            {
                side->Write(word);
                frames.push_back(side->State());
            }
            return Agree(frames, names, where);
        }
        bool Read(const std::string& where, Frame* first = nullptr)
        {
            std::vector<Frame> frames;
            for (auto& side : sides)
            {
                frames.push_back(side->Read());
            }
            if (first)
            {
                *first = frames[0];
            }
            return Agree(frames, names, where);
        }
    };

    Sides MakeSides(std::shared_ptr<const Rules> rules, const std::vector<uint8_t>& table, const std::vector<uint8_t>* rom,
                    const Routines* at)
    {
        Sides s;
        s.sides.push_back(std::make_unique<EngineSide>(rules));
        s.names.push_back("engine");
        s.sides.push_back(std::make_unique<ModelSide>(table));
        s.names.push_back("model");
        if (rom)
        {
            s.sides.push_back(std::make_unique<RomSide>(*rom, *at));
            s.names.push_back("ROM");
        }
        return s;
    }

    // Every sequence from its start, FRAMES frames
    void EachSequence(std::shared_ptr<const Rules> rules, const std::vector<uint8_t>& table, const std::vector<uint8_t>* rom,
                      const Routines* at, const std::string& name)
    {
        for (std::size_t k = 0; k < rules->sequences.size(); ++k)
        {
            Sides s = MakeSides(rules, table, rom, at);
            const std::string where = name + " sequence " + std::to_string(k);
            if (!s.Start(static_cast<uint8_t>(k), where + " started"))
            {
                continue;
            }
            for (int frame = 0; frame < FRAMES; ++frame)
            {
                if (!s.Read(where + " frame " + std::to_string(frame)))
                {
                    break;
                }
            }
        }
    }

    // Starts, locks, stops, writes and frames, at random
    void Fuzz(std::shared_ptr<const Rules> rules, const std::vector<uint8_t>& table, const std::vector<uint8_t>* rom,
              const Routines* at, const std::string& name, uint32_t seed)
    {
        Sides s = MakeSides(rules, table, rom, at);
        std::mt19937 rng(seed);
        for (int n = 0; n < FUZZ_OPERATIONS; ++n)
        {
            const std::string where = name + " fuzz " + std::to_string(n);
            const int pick = static_cast<int>(rng() % 100);
            bool ok = true;
            if (pick < 8)
            {
                ok = s.Start(static_cast<uint8_t>(rng() % rules->sequences.size()), where + " (start)");
            }
            else if (pick < 11)
            {
                ok = s.Write(ControllerPlayback::LOCK_WORD, where + " (lock)");
            }
            else if (pick < 14)
            {
                ok = s.Write(0, where + " (stop)");
            }
            else if (pick < 16)
            {
                ok = s.Write(static_cast<uint16_t>(rng()), where + " (write)");
            }
            else
            {
                ok = s.Read(where + " (frame)");
            }
            if (!ok)
            {
                return;
            }
        }
    }

    // A table of the steps given, as one sequence each
    std::shared_ptr<const Rules> MakeRules(const std::vector<std::vector<Rules::Step>>& sequences)
    {
        auto rules = std::make_shared<Rules>();
        for (const auto& steps : sequences)
        {
            rules->sequences.push_back(Rules::Sequence{"", steps});
        }
        return rules;
    }

    // The frames played from a start, the engine's alone: the buttons of each until the first live
    // frame (at most limit)
    std::vector<int> Played(std::shared_ptr<const Rules> rules, std::size_t k, int limit)
    {
        ControllerPlayback playback(std::move(rules));
        playback.Start(k, {ControllerPlayback::Owner::Kind::SCENARIO});
        std::vector<int> played;
        while (static_cast<int>(played.size()) < limit)
        {
            const auto buttons = playback.Read();
            if (!buttons)
            {
                break;
            }
            played.push_back(*buttons);
        }
        return played;
    }

    // What the log says: an owner that starts its sequence again as it ends (an ice floor's slide)
    // says neither; any other end is said, by the next frame at the latest
    void Logs(std::shared_ptr<const Rules> rules)
    {
        using Kind = ControllerPlayback::Owner::Kind;
        using Lines = std::vector<std::string>;
        Lines lines;
        ControllerPlayback playback(std::move(rules));
        playback.SetLog([&lines](const std::string& line) { lines.push_back(line); });
        const auto to_end = [&playback]()
        {
            while (playback.Read())
            {
            }
        };
        const auto took = [&lines](const Lines& wanted, const std::string& what)
        {
            std::string got;
            for (const std::string& line : lines)
            {
                got += "\n  " + line;
            }
            CHECK_MSG(lines == wanted, what + ":" + got);
            lines.clear();
        };
        const std::string started = "playback: sequence 6 started by ice", ended = "playback: sequence 6 from ice ended";
        playback.Start(6, {Kind::ICE});
        took({started}, "a start");
        for (int cycle = 0; cycle < 5; ++cycle)
        {
            to_end();
            playback.Start(6, {Kind::ICE});
        }
        took({}, "a sequence its owner starts again as it ends");
        to_end();
        took({}, "an end, on its frame");
        playback.Read();
        took({ended}, "an end, a frame later");
        playback.Read();
        playback.Start(6, {Kind::ICE});
        took({started}, "a start after a frame of the pad's");
        to_end();
        playback.Start(6, {Kind::DOOR});
        took({ended, "playback: sequence 6 started by door"}, "another owner's start as it ends");
        to_end();
        playback.Start(1, {Kind::DOOR});
        took({"playback: sequence 6 from door ended", "playback: sequence 1 started by door"}, "another sequence as it ends");
        to_end();
        playback.Lock({Kind::CSA});
        took({"playback: sequence 1 from door ended", "playback: locked by cutscene"}, "a lock as it ends");
        // Undone (Restore), an unsaid end is still to be said
        playback.Start(6, {Kind::ICE});
        lines.clear();
        to_end();
        const ControllerPlayback::Saved saved = playback.Snapshot();
        playback.Start(6, {Kind::ICE});
        playback.Restore(saved);
        playback.Read();
        took({ended}, "an end after a start undone");
    }

    // The synthetic tables: by hand, then on every side
    void Synthetic(const std::vector<uint8_t>* rom, const Routines* at, const std::string& name)
    {
        const std::vector<std::vector<Rules::Step>> steps = {
            {{0x08, 1}},                                 // 0: a last step of timer 1: no frame played
            {{0x01, 3}, {0x02, 1}},                      // 1: likewise after another step
            {{0x01, 2}, {0x05, Rules::HOLD_TIMER}},      // 2: a hold with buttons
            {{0x02, 0}},                                 // 3: timer 0: 0, $FF, $FE, then held
            {{0x04, 0xFF}},                              // 4: timer $FF: one frame, then held
            {{0x10, 2}, {0x00, 0}, {0x01, 5}},           // 5: a step of no buttons and timer 0: W 0
            {{0x09, 4}, {0x00, 3}, {0x0A, 2}},           // 6: a pause step between two
            {{0x00, Rules::HOLD_TIMER}},                 // 7: the lock's
        };
        const auto rules = MakeRules(steps);
        const std::vector<uint8_t> table = Pack(*rules);
        if (!rom)
        {
            // By hand (the engine's), once
            CHECK(Played(rules, 0, 10).empty());
            CHECK((Played(rules, 1, 10) == std::vector<int>{1, 1, 1}));
            CHECK((Played(rules, 2, 10) == std::vector<int>{1, 1, 5, 5, 5, 5, 5, 5, 5, 5}));
            CHECK((Played(rules, 3, 6) == std::vector<int>{2, 2, 2, 2, 2, 2}));
            CHECK((Played(rules, 4, 4) == std::vector<int>{4, 4, 4, 4}));
            CHECK((Played(rules, 5, 10) == std::vector<int>{0x10, 0x10}));
            CHECK((Played(rules, 6, 10) == std::vector<int>{9, 9, 9, 9, 0, 0, 0, 0x0A}));
            {
                ControllerPlayback playback(rules);
                playback.Start(3, {ControllerPlayback::Owner::Kind::SCENARIO});
                playback.Read();
                CHECK_EQ(playback.Word(), 0x02FF);
                playback.Read();
                CHECK_EQ(playback.Word(), 0x02FE);
                playback.Read();
                CHECK_EQ(playback.Word(), 0x02FE);
            }
            // 128 frames, the archive's (the ROM's byte-wise seek would read it as the end): 127
            // frames, then the pad
            const auto long_step = MakeRules({{{0x01, 128}}, {{0x02, 3}}});
            const auto played = Played(long_step, 0, 300);
            CHECK_EQ(played.size(), 127u);
            CHECK(played == std::vector<int>(127, 1));
            CHECK((Played(long_step, 1, 10) == std::vector<int>{2, 2}));
            // A sequence past the table: nothing changes
            ControllerPlayback playback(rules);
            playback.Start(6, {ControllerPlayback::Owner::Kind::SCENARIO});
            playback.Read();
            const ControllerPlayback::Saved before = playback.Snapshot();
            CHECK(!playback.Start(rules->sequences.size(), {ControllerPlayback::Owner::Kind::SCENARIO}));
            CHECK(playback.Snapshot() == before);
            // A lock and a stop keep the offset, and a read after a lock written over a finished
            // sequence's W stays held
            playback.Lock({ControllerPlayback::Owner::Kind::SCENARIO});
            CHECK_EQ(playback.Word(), 0x00FE);
            CHECK_EQ(playback.Offset(), before.offset);
            CHECK_EQ(*playback.Read(), 0);
            CHECK_EQ(playback.Word(), 0x00FE);
            playback.Stop();
            CHECK_EQ(playback.Word(), 0);
            CHECK_EQ(playback.Offset(), before.offset);
            CHECK(!playback.Read());
            // A word written mid-sequence counts down, then goes on from the offset
            playback.Start(6, {ControllerPlayback::Owner::Kind::SCENARIO});
            playback.SetWord(0x0402, {ControllerPlayback::Owner::Kind::SCENARIO});
            CHECK_EQ(*playback.Read(), 4);
            CHECK_EQ(*playback.Read(), 4);
            CHECK_EQ(playback.Word(), 0x0003);
            // Restore puts back what Snapshot took
            const ControllerPlayback::Saved mid = playback.Snapshot();
            playback.Read();
            playback.Restore(mid);
            CHECK(playback.Snapshot() == mid);
            // The debug line
            CHECK(ControllerPlayback().Describe() == "off");
            CHECK_MSG(playback.Describe() == "seq 6 step 2/3 - t=3 W=$0003 off=$1E (scenario)", playback.Describe());
            playback.Lock({ControllerPlayback::Owner::Kind::BEHAVIOUR, 0, 138, 1});
            CHECK_MSG(playback.Describe() == "locked (B138 e0)", playback.Describe());
            // The owner: who last started, locked, wrote or stopped it; kept as a sequence ends on
            // its own; none after Reset (a new game, a load, a debug room load)
            using Kind = ControllerPlayback::Owner::Kind;
            playback.Stop({Kind::GUARD});
            CHECK(playback.GetOwner().kind == Kind::GUARD);
            playback.SetWord(0, {Kind::ROOM});
            CHECK(playback.GetOwner().kind == Kind::ROOM);
            playback.Start(1, {Kind::DOOR});
            for (int frame = 0; frame < 300 && playback.Active(); ++frame)
            {
                playback.Read();
            }
            CHECK(!playback.Active());
            CHECK(playback.GetOwner().kind == Kind::DOOR);
            playback.Reset();
            CHECK(playback.GetOwner().kind == Kind::NONE);
            Logs(rules);
        }
        std::vector<uint8_t> patched;
        if (rom)
        {
            // The ROM's table replaced by these sequences
            patched = *rom;
            std::copy(table.begin(), table.end(), patched.begin() + at->table);
        }
        const std::string where = name + " synthetic";
        EachSequence(rules, table, rom ? &patched : nullptr, at, where);
        Fuzz(rules, table, rom ? &patched : nullptr, at, where, 0x5EED);
    }

    std::vector<uint8_t> ReadFile(const std::string& path)
    {
        std::ifstream file(path, std::ios::binary);
        return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    }

    int Usage()
    {
        std::printf("usage: controller_playback_test [--archive RELEASE=archive.zip --rom RELEASE=rom.bin]...\n");
        return 1;
    }
}

int main(int argc, char** argv)
{
    std::map<std::string, std::string> archives, roms;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if ((arg == "--archive" || arg == "--rom") && i + 1 < argc)
        {
            const std::string pair = argv[++i];
            const auto eq = pair.find('=');
            if (eq == std::string::npos)
            {
                return Usage();
            }
            (arg == "--archive" ? archives : roms)[pair.substr(0, eq)] = pair.substr(eq + 1);
        }
        else
        {
            return Usage();
        }
    }
    // Engine against model, synthetic tables
    Synthetic(nullptr, nullptr, "(no ROM)");
    for (const auto& [release, rom_path] : roms)
    {
        const int before = check::failed;
        const std::vector<uint8_t> rom = ReadFile(rom_path);
        const auto at = Find(rom, release);
        if (!at)
        {
            ++check::failed;
            continue;
        }
        const auto found = archives.find(release);
        if (found == archives.end())
        {
            std::printf("FAIL %s: no archive given\n", release.c_str());
            ++check::failed;
            continue;
        }
        try
        {
            const auto source = OpenAssetSource(found->second);
            const auto rules = std::make_shared<const Rules>(source->GetInputPlaybackRules());
            const std::vector<uint8_t> table = Pack(*rules);
            // The archive's table is the ROM's bytes, so the offsets are the same
            const bool same = at->table + table.size() <= rom.size() &&
                              std::equal(table.begin(), table.end(), rom.begin() + at->table);
            CHECK_MSG(same, release + ": the archive's table, packed, isn't the ROM's bytes at " + m68k::Hex(at->table));
            if (!same)
            {
                continue;
            }
            EachSequence(rules, table, &rom, &*at, release);
            Fuzz(rules, table, &rom, &*at, release, 0xC0FFEE);
            Synthetic(&rom, &*at, release);
            // By hand: sequence 0 (the door SE's walk, down-right for 18) plays 17 frames, then the
            // 18th reads the pad, the offset at its $80
            ControllerPlayback playback(rules);
            playback.Start(0, {ControllerPlayback::Owner::Kind::DOOR});
            int played = 0;
            while (playback.Read())
            {
                ++played;
            }
            CHECK_EQ(played, 17);
            CHECK_EQ(playback.Offset(), 2u);
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL %s: %s\n", release.c_str(), e.what());
            ++check::failed;
        }
        std::printf("%s %s: PlaybackInput at %s, ProcessControlScript at %s (_liveInput %s), InputPlayback at %s\n",
                    check::failed == before ? "ok  " : "FAIL", release.c_str(), m68k::Hex(at->playback_input, 6).c_str(),
                    m68k::Hex(at->process_control_script, 6).c_str(), m68k::Hex(at->live_input, 6).c_str(),
                    m68k::Hex(at->table, 6).c_str());
    }
    std::printf("%d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed ? 1 : 0;
}
