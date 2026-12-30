// controller_read_oracle_test: what each frame's controller read adds to the random numbers
// (g_RNG), the engine's (src/ControllerEntropy.h: d6's high byte by the slots ProjectAllSprites
// projected, the formula of ReadControllerInput's three add.w; whether the frame reads the pad, the
// playback's ControllerPlayback::Read and _liveInput's lock, as Player::ReadButtons has it) against
// the reference model's (reference/game_model.h: LoadSpritesClearDirty's ProjectAllSpritesD6,
// ProcessControlScript's UpdateControllerInputs) and, given the releases' ROMs, against each ROM's
// own ProjectAllSprites and ProcessControlScript (UpdateControllerInputs, ReadControllerInput,
// ReadControllerReg: the pads' ports emulated, a 3-button pad's TH-toggled reads) run on the 68000
// interpreter (conditions/m68k/Cpu.h), the routines found in each ROM by their code. Compared after
// every frame: g_RNG's change, g_Controller1State, the playback word and d6 as the ROM's code leaves
// it.
//
// Each frame, at random: the sprite table's slots in use before its end (0-15: X bytes below $80,
// a parked $7F among them, then $FF), which ProjectAllSprites runs on (the model's LoadSprites too,
// the engine's High by the count); the two pads' buttons (the second the model's controller2: the
// engine's session holds it released); g_PlayerAnimation (the collapse's lock: _animLock) and the
// paralysis bit (START alone kept, the RNG's adds unchanged). The frames run with no playback, then
// each sequence of the archive's table from its start to some frames past its end (the frame a
// sequence ends reads the pad with the H the last frame's ProjectAllSprites left), then a lock.
// Then, the engine's alone: the formula by hand (both pads idle, $300 H + $1FE), and a room of more
// than 15 entities (the loop's bound: H as 15's).
//
// Usage: controller_read_oracle_test [--archive RELEASE=archive.zip --rom RELEASE=rom.bin]...
// Without arguments (ctest): the engine's against the model's, the formula by hand. The archives
// and ROMs are the user's, given as arguments. Exits 1 if a check fails.
#include "Check.h"

#include "AssetSource.h"
#include "ControllerEntropy.h"
#include "ControllerPlayback.h"
#include "combat/Status.h"
#include "game_model.h"
#include "m68k/Cpu.h"

#include <array>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace
{
    constexpr uint32_t RETURN_SENTINEL = 0xF00000; // No code lives there: a run ends at the rts to it
    constexpr long MAX_STEPS = 200000;
    // RAM (include/ram.inc), the same in all six releases: the routines' patterns hold them
    constexpr uint32_t RNG = 0xFF0FAA;
    constexpr uint32_t CONTROLLER1 = 0xFF0F8E;
    constexpr uint32_t CONTROLLER_PLAYBACK = 0xFF12DE;
    constexpr uint32_t INPUT_PLAYBACK_ADDR = 0xFF1870;
    constexpr uint32_t PLAYER_ANIMATION = 0xFF1145;
    constexpr uint32_t PLAYER_STATUS = 0xFF1146;
    constexpr uint32_t SPRITE1_X = 0xFF5480;
    constexpr uint32_t SPRITE_SIZE = 0x80;
    constexpr int SLOTS = 15;
    // The pads' data ports (SEGA_CTRL1_DATA_REG, its +2) and the Z80's bus request
    constexpr uint32_t PAD1_PORT = 0xA10003;
    constexpr uint32_t PAD2_PORT = 0xA10005;
    constexpr uint32_t Z80_BUSREQ = 0xA11100;
    constexpr uint8_t TH = 0x40;
    constexpr uint8_t STATUS_PARALYSIS_BIT = 1 << 2;
    // Frames per run: with no playback, and past a sequence's end
    constexpr int LIVE_FRAMES = 400;
    constexpr int AFTER_END = 6;
    constexpr int MAX_SEQUENCE_FRAMES = 2000;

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

    // One frame's input, each side's to run
    struct Input
    {
        std::vector<uint8_t> xs; // The slots in use' X bytes (below $80), then the end
        uint8_t pad1 = 0;        // Pressed buttons (g_Controller1State's bits)
        uint8_t pad2 = 0;
        bool animation = false;  // g_PlayerAnimation not 0
        bool paralysed = false;
    };

    // One frame's result
    struct Result
    {
        uint16_t rng_added = 0;
        uint8_t controller1 = 0;
        uint16_t word = 0;
        uint8_t h = 0; // d6's high byte as the frame's controller read used it
        bool operator==(const Result&) const = default;
    };

    std::string Show(const Result& r)
    {
        char text[96];
        std::snprintf(text, sizeof(text), "g_RNG +$%04X, controls $%02X, W $%04X, H $%02X", r.rng_added, r.controller1, r.word, r.h);
        return text;
    }

    class Side
    {
    public:
        virtual ~Side() = default;
        virtual void Start(uint8_t k) = 0;
        virtual void Lock() = 0;
        // The frame's read with d6 as the last frame's sprites left it, then those of this frame
        // projected for the next (LoadSprites at :46)
        virtual Result Frame(const Input& in, const Input& next) = 0;
        virtual void Project(const Input& in) = 0;
    };

    class EngineSide : public Side
    {
    public:
        EngineSide(std::shared_ptr<const Rules> rules, const ControllerEntropy& entropy_) : playback(std::move(rules)), entropy(entropy_) {}
        void Start(uint8_t k) override { CHECK(playback.Start(k, {ControllerPlayback::Owner::Kind::SCENARIO})); }
        void Lock() override { playback.Lock({ControllerPlayback::Owner::Kind::SCENARIO}); }
        void Project(const Input& in) override { in_use = in.xs.size(); }
        Result Frame(const Input& in, const Input& next) override
        {
            Result r;
            r.h = entropy.High(in_use);
            // Player::ReadButtons: the buttons played, else the pad read (unless locked), its
            // entropy RoomSession's
            const auto played = playback.Read();
            const bool read = !played && !in.animation;
            if (played)
            {
                r.controller1 = *played;
            }
            else
            {
                r.controller1 = combat::LiveInput(in.pad1, in.animation, in.paralysed);
            }
            if (read)
            {
                r.rng_added = ControllerEntropy::Add(r.h, in.pad1, in.pad2);
            }
            r.word = playback.Word();
            Project(next);
            return r;
        }

    private:
        ControllerPlayback playback;
        ControllerEntropy entropy;
        std::size_t in_use = 0;
    };

    // The model's sprite table from the input: X bytes, then the terminator
    void PutSprites(lsgm::Ram& r, const Input& in)
    {
        for (int slot = 1; slot <= SLOTS; ++slot)
        {
            const std::size_t k = static_cast<std::size_t>(slot - 1);
            r.sb(static_cast<uint32_t>(slot) * SPRITE_SIZE, k < in.xs.size() ? in.xs[k] : 0xFF);
        }
    }

    class ModelSide : public Side
    {
    public:
        explicit ModelSide(std::vector<uint8_t> table) { r.inputPlayback = std::move(table); }
        void Start(uint8_t k) override { lsgm::PlaybackInput(r, k); }
        void Lock() override { r.controllerPlayback = 0x00FE; }
        void Project(const Input& in) override
        {
            PutSprites(r, in);
            lsgm::LoadSpritesClearDirty(r);
        }
        Result Frame(const Input& in, const Input& next) override
        {
            Result out;
            out.h = static_cast<uint8_t>(r.d6 >> 8);
            r.playerAnimation = in.animation ? 1 : 0;
            r.playerStatus = in.paralysed ? STATUS_PARALYSIS_BIT : 0;
            r.controller2 = in.pad2;
            r.rngAdded = 0;
            lsgm::ProcessControlScript(r, in.pad1);
            out.rng_added = r.rngAdded;
            out.controller1 = r.controller1;
            out.word = r.controllerPlayback;
            Project(next);
            return out;
        }

    private:
        lsgm::Ram r;
    };

    // The routines, found in a ROM by their code
    struct Routines
    {
        uint32_t playback_input = 0, process_control_script = 0, project_all_sprites = 0, table = 0;
    };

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
        // PlaybackInput (playbackinput.asm:7-22)
        const std::vector<int> input = {0x48, 0x80, 0x41, 0xFA, -1,   -1,   0x53, 0x40, 0x6B, 0x0A, 0x0C, 0x18, 0x00, 0x80,
                                        0x66, 0xFA, 0x51, 0xC8, 0xFF, 0xF8, 0x13, 0xD8, 0x00, 0xFF, 0x12, 0xDE, 0x13, 0xD8,
                                        0x00, 0xFF, 0x12, 0xDF, 0x23, 0xC8, 0x00, 0xFF, 0x18, 0x70, 0x4E, 0x75};
        // ProcessControlScript (gameloop.asm:69-106), whole: its bsr.w UpdateControllerInputs any
        const std::vector<int> control = {
            0x30, 0x39, 0x00, 0xFF, 0x12, 0xDE, 0x67, 0x36, 0x13, 0xF9, 0x00, 0xFF, 0x12, 0xDE, 0x00, 0xFF, 0x0F, 0x8E,
            0x0C, 0x00, 0x00, 0xFE, 0x67, 0x1E, 0x53, 0x00, 0x66, 0x14, 0x20, 0x79, 0x00, 0xFF, 0x18, 0x70, 0x10, 0x18,
            0x6B, 0x12, 0xE1, 0x48, 0x10, 0x18, 0x23, 0xC8, 0x00, 0xFF, 0x18, 0x70, 0x33, 0xC0, 0x00, 0xFF, 0x12, 0xDE,
            0x4E, 0x75, 0x42, 0x79, 0x00, 0xFF, 0x12, 0xDE, 0x4A, 0x39, 0x00, 0xFF, 0x11, 0x45, 0x66, 0x18, 0x61, 0x00,
            -1,   -1,   0x08, 0x39, 0x00, 0x02, 0x00, 0xFF, 0x11, 0x46, 0x67, 0x08, 0x02, 0x39, 0x00, 0x80, 0x00, 0xFF,
            0x0F, 0x8E, 0x4E, 0x75, 0x42, 0x39, 0x00, 0xFF, 0x0F, 0x8E, 0x4E, 0x75};
        // ProjectAllSprites (spriterender.asm:93-118): its two bsr.w ProjectSpriteToScreen any
        const std::vector<int> project = {
            0x45, 0xF9, 0x00, 0xFF, 0x11, 0xDE, 0x4D, 0xF9, 0x00, 0xFF, 0x54, 0x00, 0x42, 0x46, 0x3A, 0x7C, 0x00, 0x00,
            0x38, 0x3C, 0x01, 0x00, 0x3A, 0x3C, 0x02, 0x00, 0x61, 0x00, -1,   -1,   0x36, 0x39, 0x00, 0xFF, 0x11, 0x80,
            0x0A, 0x43, 0x00, 0x01, 0x3A, 0x43, 0x4D, 0xF9, 0x00, 0xFF, 0x54, 0x80, 0x3C, 0x3C, 0x00, 0x80, 0x7E, 0x0E,
            0x4A, 0x16, 0x6B, 0x16, 0x2D, 0x6E, 0x00, 0x0E, 0x00, 0x4E, 0x61, 0x00, -1,   -1,   0x06, 0x46, 0x00, 0x80,
            0x4D, 0xEE, 0x00, 0x80, 0x51, 0xCF, 0xFF, 0xE8, 0x4E, 0x75};
        const auto a = FindAll(rom, input);
        const auto b = FindAll(rom, control);
        const auto c = FindAll(rom, project);
        if (a.size() != 1 || b.size() != 1 || c.size() != 1)
        {
            std::printf("FAIL %s: PlaybackInput found %zu times, ProcessControlScript %zu times, ProjectAllSprites %zu times (once each wanted)\n",
                        name.c_str(), a.size(), b.size(), c.size());
            return std::nullopt;
        }
        Routines r;
        r.playback_input = static_cast<uint32_t>(a[0]);
        r.table = static_cast<uint32_t>(a[0] + 4 + static_cast<int16_t>(rom[a[0] + 4] << 8 | rom[a[0] + 5]));
        r.process_control_script = static_cast<uint32_t>(b[0]);
        r.project_all_sprites = static_cast<uint32_t>(c[0]);
        return r;
    }

    // The ROM, the RAM and the pads: a 3-button pad reads ?1CBRLDU with TH set, ?0SA00DU with it
    // clear (active low); an absent pad, or a released one, $FF through its pull-ups but for those 0 bits
    struct Machine : m68k::Bus
    {
        const std::vector<uint8_t>& rom;
        std::vector<uint8_t> ram = std::vector<uint8_t>(0x10000, 0);
        uint8_t th[2] = {TH, TH};
        uint8_t pad[2] = {0, 0}; // Pressed buttons, SACBRLDU
        explicit Machine(const std::vector<uint8_t>& r) : rom(r) {}
        uint8_t Port(int p) const
        {
            const uint8_t raw = static_cast<uint8_t>(~pad[p]);
            if (th[p] & TH)
            {
                return static_cast<uint8_t>(TH | (raw & 0x3F));
            }
            return static_cast<uint8_t>(((raw >> 2) & 0x30) | (raw & 0x03));
        }
        uint8_t Byte(uint32_t at) const
        {
            at &= 0xFFFFFF;
            if (at >= 0xFF0000)
            {
                return ram[at & 0xFFFF];
            }
            if (at == PAD1_PORT)
            {
                return Port(0);
            }
            if (at == PAD2_PORT)
            {
                return Port(1);
            }
            if (at == Z80_BUSREQ || at == Z80_BUSREQ + 1)
            {
                return 0; // The Z80's bus granted at once
            }
            return at < rom.size() ? rom[at] : 0;
        }
        uint32_t Read(uint32_t address, int size) override
        {
            uint32_t value = 0;
            for (int i = 0; i < size; ++i)
            {
                value = value << 8 | Byte(address + static_cast<uint32_t>(i));
            }
            return value;
        }
        void Write(uint32_t address, int size, uint32_t value) override
        {
            for (int i = size - 1; i >= 0; --i)
            {
                const uint32_t at = (address + static_cast<uint32_t>(i)) & 0xFFFFFF;
                const uint8_t byte = static_cast<uint8_t>(value);
                value >>= 8;
                if (at >= 0xFF0000)
                {
                    ram[at & 0xFFFF] = byte;
                }
                else if (at == PAD1_PORT)
                {
                    th[0] = byte;
                }
                else if (at == PAD2_PORT)
                {
                    th[1] = byte;
                }
                else if (at != Z80_BUSREQ && at != Z80_BUSREQ + 1)
                {
                    throw std::runtime_error("a write to " + m68k::Hex(at));
                }
            }
        }
    };

    class RomSide : public Side
    {
    public:
        RomSide(const std::vector<uint8_t>& rom, const Routines& at_, uint32_t seed)
            : at(at_), program(rom), bus(rom), cpu(program, bus), garbage(seed)
        {
            bus.Write(INPUT_PLAYBACK_ADDR, 4, at.table);
        }
        void Start(uint8_t k) override
        {
            cpu.d[0] = k;
            Call(at.playback_input);
        }
        void Lock() override { bus.Write(CONTROLLER_PLAYBACK, 2, 0x00FE); }
        void Project(const Input& in) override
        {
            for (int slot = 1; slot <= SLOTS; ++slot)
            {
                const std::size_t k = static_cast<std::size_t>(slot - 1);
                bus.Write(SPRITE1_X + static_cast<uint32_t>(slot - 1) * SPRITE_SIZE, 1, k < in.xs.size() ? in.xs[k] : 0xFF);
            }
            // d6's high word and the other registers as whatever came before
            cpu.d[6] = garbage();
            Call(at.project_all_sprites);
        }
        Result Frame(const Input& in, const Input& next) override
        {
            Result r;
            r.h = static_cast<uint8_t>(cpu.d[6] >> 8);
            const uint32_t d6 = cpu.d[6];
            bus.Write(PLAYER_ANIMATION, 1, in.animation ? 1 : 0);
            bus.Write(PLAYER_STATUS, 1, in.paralysed ? STATUS_PARALYSIS_BIT : 0);
            bus.pad[0] = in.pad1;
            bus.pad[1] = in.pad2;
            const uint16_t before = static_cast<uint16_t>(bus.Read(RNG, 2));
            Call(at.process_control_script);
            r.rng_added = static_cast<uint16_t>(bus.Read(RNG, 2) - before);
            r.controller1 = static_cast<uint8_t>(bus.Read(CONTROLLER1, 1));
            r.word = static_cast<uint16_t>(bus.Read(CONTROLLER_PLAYBACK, 2));
            // UpdateControllerInputs puts d6 back (movem.l)
            CHECK_MSG(cpu.d[6] == d6, "the ROM's ProcessControlScript leaves d6 as it was");
            Project(next);
            return r;
        }

    private:
        void Call(uint32_t entry)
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

        Routines at;
        m68k::Program program;
        Machine bus;
        m68k::Cpu cpu;
        std::mt19937 garbage;
    };

    struct Sides
    {
        std::vector<std::unique_ptr<Side>> sides;
        std::vector<std::string> names;
    };

    Input RandomInput(std::mt19937& rng)
    {
        Input in;
        const int n = static_cast<int>(rng() % (SLOTS + 1));
        for (int k = 0; k < n; ++k)
        {
            // X bytes below $80, sometimes a parked one ($7F)
            in.xs.push_back(rng() % 8 == 0 ? 0x7F : static_cast<uint8_t>(rng() % 0x7F));
        }
        // Mostly idle or one button, sometimes any byte
        const auto pad = [&rng]() -> uint8_t
        {
            switch (rng() % 4)
            {
            case 0: return 0;
            case 1: return static_cast<uint8_t>(1u << (rng() % 8));
            default: return static_cast<uint8_t>(rng());
            }
        };
        in.pad1 = pad();
        in.pad2 = rng() % 4 == 0 ? pad() : 0;
        in.animation = rng() % 10 == 0;
        in.paralysed = rng() % 6 == 0;
        return in;
    }

    // What the frames covered: reads by H, and frames that read nothing
    struct Coverage
    {
        std::array<int, 256> reads{};
        int unread = 0;
    };
    Coverage coverage;

    // Runs frames on every side, comparing each; false at the first difference
    bool RunFrames(Sides& s, std::mt19937& rng, int frames, const std::string& where, Input& current,
                   const std::function<bool(const Result&)>& stop = {})
    {
        for (int frame = 0; frame < frames; ++frame)
        {
            const Input next = RandomInput(rng);
            std::vector<Result> results;
            for (auto& side : s.sides)
            {
                results.push_back(side->Frame(current, next));
            }
            current = next;
            bool same = true;
            for (std::size_t i = 1; i < results.size(); ++i)
            {
                if (results[i] != results[0])
                {
                    CHECK_MSG(false, where + " frame " + std::to_string(frame) + ": " + s.names[0] + " " + Show(results[0]) + ", " +
                                         s.names[i] + " " + Show(results[i]));
                    same = false;
                }
            }
            if (!same)
            {
                return false;
            }
            CHECK(true);
            if (results[0].rng_added != 0)
            {
                ++coverage.reads[results[0].h];
            }
            else
            {
                ++coverage.unread;
            }
            if (stop && stop(results[0]))
            {
                return true;
            }
        }
        return true;
    }

    // Live frames, then each sequence from its start to some frames past its end, then a lock
    void Run(Sides& s, const Rules& rules, uint32_t seed, const std::string& name)
    {
        coverage = Coverage{};
        std::mt19937 rng(seed);
        Input current = RandomInput(rng);
        for (auto& side : s.sides)
        {
            side->Project(current);
        }
        if (!RunFrames(s, rng, LIVE_FRAMES, name + " live", current))
        {
            return;
        }
        for (std::size_t k = 0; k < rules.sequences.size(); ++k)
        {
            for (auto& side : s.sides)
            {
                side->Start(static_cast<uint8_t>(k));
            }
            const std::string where = name + " sequence " + std::to_string(k);
            // To its end (W 0; a hold never gets there), then some frames more
            if (!RunFrames(s, rng, MAX_SEQUENCE_FRAMES, where, current, [](const Result& r) { return r.word == 0; }) ||
                !RunFrames(s, rng, AFTER_END, where + " after its end", current))
            {
                return;
            }
        }
        for (auto& side : s.sides)
        {
            side->Lock();
        }
        RunFrames(s, rng, 50, name + " locked", current);
        // Every H the game's table gives (0-8), and frames that read nothing (played, locked)
        for (int h = 0; h <= 8; ++h)
        {
            CHECK_MSG(coverage.reads[static_cast<std::size_t>(h)] > 0, name + ": no read with H " + std::to_string(h));
        }
        CHECK_MSG(coverage.unread > 50, name + ": too few frames without a read");
    }

    // The engine's alone: the formula by hand, more than 15 entities
    void ByHand(const ControllerEntropy& entropy)
    {
        // Both pads idle: $300 H + $1FE (raw $FF, its neg.b's $00 + 1... : $FF + $00 + $FF)
        for (int h = 0; h < 0x100; h += 0x11)
        {
            CHECK_EQ(ControllerEntropy::Add(static_cast<uint8_t>(h), 0, 0), static_cast<uint16_t>(0x300 * h + 0x1FE));
        }
        // raw1 + ((raw1 + 1) & $FF) + raw2: A on pad 1 (raw $BF), C on pad 2 (raw $DF)
        CHECK_EQ(ControllerEntropy::Add(2, 0x40, 0x20), static_cast<uint16_t>(0x600 + 0xBF + 0xC0 + 0xDF));
        // All pressed on pad 1 (raw 0: its neg.b of $FF is 1)
        CHECK_EQ(ControllerEntropy::Add(0, 0xFF, 0), static_cast<uint16_t>(0x00 + 0x01 + 0xFF));
        if (entropy.d6_step != 0x80 || entropy.d6_start != 0x80 || entropy.slots != 15)
        {
            return;
        }
        // H = (n + 1) >> 1 for the game's 0-15 slots; past them, the loop's bound
        for (std::size_t n = 0; n <= 15; ++n)
        {
            CHECK_EQ(entropy.High(n), (n + 1) >> 1);
        }
        for (std::size_t n = 16; n <= 64; ++n)
        {
            CHECK_EQ(entropy.High(n), 8u);
        }
    }

    std::vector<uint8_t> ReadFile(const std::string& path)
    {
        std::ifstream file(path, std::ios::binary);
        return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    }

    int Usage()
    {
        std::printf("usage: controller_read_oracle_test [--archive RELEASE=archive.zip --rom RELEASE=rom.bin]...\n");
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
    {
        // Without data: the stock values (combat.yaml's), a synthetic table, engine against model
        const ControllerEntropy stock{0x80, 0x80, 15};
        ByHand(stock);
        auto rules = std::make_shared<Rules>();
        rules->sequences.push_back(Rules::Sequence{"", {{0x09, 4}, {0x00, 3}, {0x0A, 2}}});
        rules->sequences.push_back(Rules::Sequence{"", {{0x01, 1}}});
        rules->sequences.push_back(Rules::Sequence{"", {{0x02, 5}, {0x00, Rules::HOLD_TIMER}}});
        Sides s;
        s.sides.push_back(std::make_unique<EngineSide>(rules, stock));
        s.names.push_back("engine");
        s.sides.push_back(std::make_unique<ModelSide>(Pack(*rules)));
        s.names.push_back("model");
        Run(s, *rules, 0x5EED, "(no ROM)");
    }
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
            const ControllerEntropy entropy = MakeControllerEntropy(source->GetCombatRules());
            const std::vector<uint8_t> table = Pack(*rules);
            const bool same = at->table + table.size() <= rom.size() && std::equal(table.begin(), table.end(), rom.begin() + at->table);
            CHECK_MSG(same, release + ": the archive's table, packed, isn't the ROM's bytes at " + m68k::Hex(at->table));
            ByHand(entropy);
            Sides s;
            s.sides.push_back(std::make_unique<EngineSide>(rules, entropy));
            s.names.push_back("engine");
            s.sides.push_back(std::make_unique<ModelSide>(table));
            s.names.push_back("model");
            s.sides.push_back(std::make_unique<RomSide>(rom, *at, 0xD6));
            s.names.push_back("ROM");
            if (same)
            {
                Run(s, *rules, 0xC0FFEE, release);
            }
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL %s: %s\n", release.c_str(), e.what());
            ++check::failed;
        }
        std::printf("%s %s: ProcessControlScript at %s, ProjectAllSprites at %s\n", check::failed == before ? "ok  " : "FAIL", release.c_str(),
                    m68k::Hex(at->process_control_script, 6).c_str(), m68k::Hex(at->project_all_sprites, 6).c_str());
    }
    std::printf("%d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed ? 1 : 0;
}
