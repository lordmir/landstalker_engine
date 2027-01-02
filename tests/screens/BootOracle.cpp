// screens_oracle_test's start-up (src/boot) beside DisplaySegaLogo, DisplayClimaxLogo and
// DisplayTitleScreen on the oracle machine:
// --boot: the three called in turn, RAM carried from each to the next as the start-up does, compared at
//         every VBlank: both palettes, g_RNG, the title's stack frame, every pad read with the d6 it adds
//         by, trap #0's words, the frames each takes and how the title ends; and the whole start-up
//         (BootSequence) against the same run. Each with no lag, the engine's own (screens::LagAt) and
//         more. The maps the code builds against the pictures' cells and their places.
// --reset: the whole start-up from the console's reset vector, nothing of it stubbed (Console.h): the RAM
//          clear, the region and SRAM checks, ResetGame's order, the pads' own reads and ResetAll round
//          again, up to the load screen's first VBlank; BootSequence beside it at every VBlank (both
//          palettes, g_RNG, g_VBlankCounter), trap #0's words, the VBlanks of the RAM clears and what it
//          hands over. The VBlanks held through the loads are the engine's (screens::LagAt).
//
// The code copies 16 words of the Sega logo's seven colours: the rest are code, in slots no pixel uses.
// The engine leaves those slots, 7-15, as they were, and they are not compared until the title clears
// them.

#include "Console.h"
#include "PictureCode.h"
#include "ScreensOracle.h"
#include "TestHost.h"

#include "../collision/Check.h"

#include "boot/BootSequence.h"
#include "boot/Logo.h"
#include "boot/TitleScreen.h"

#include <landstalker/main/GameData.h>
#include <landstalker/main/GraphicsData.h>
#include <landstalker/main/Rom.h>

#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>

namespace screens_test
{
namespace
{
    using namespace screens;
    using Locals = boot::TitleScreen::Locals;

    enum Stage
    {
        SEGA,
        CLIMAX,
        TITLE,
        STAGES,
    };
    constexpr const char* ROUTINES[STAGES] = {"DisplaySegaLogo", "DisplayClimaxLogo", "DisplayTitleScreen"};
    // VBlanks with no button pressed
    constexpr int SEGA_IDLE = 269;
    constexpr int CLIMAX_IDLE = 208;

    constexpr int JUNK_FIRST = 7;
    constexpr int JUNK_LAST = 15;
    // A colour's bits. The Climax logo's palette has a word with the others set ($0FFF), which the archive
    // doesn't keep: no colour shows them and nothing but the logos' fades, which go by these, reads them.
    // (The title's words are compared whole.)
    constexpr int COLOUR_BITS = 0x0EEE;

    constexpr uint8_t START = 0x80;
    constexpr uint8_t BUTTON_A = 0x40;
    constexpr uint8_t BUTTON_C = 0x20;
    constexpr uint8_t BUTTON_B = 0x10;
    constexpr uint8_t RIGHT = 0x08;

    // The PAL builds' title is shorter
    int TitleSequence(const Release& r)
    {
        return Is(r, {"eur", "de", "fr"}) ? 352 : 382;
    }
    // The sequence between the load's wait and the finished title's; the wait for Start; the fade
    int TitleIdle(const Release& r)
    {
        return 1 + TitleSequence(r) + 1 + 3600 + 14;
    }

    struct Lags
    {
        std::string name;
        std::function<Lag(LagSite)> at;
    };

    // The pad, by the stage and the VBlanks since it began
    using Pad = std::function<uint8_t(Stage, long)>;
    struct Case
    {
        std::string name;
        Pad pad;
    };

    struct Ram
    {
        PaletteRam palette;
        uint32_t rng, pad1, pad2, buffer, dma_queue, dma_queue_ptr;
        explicit Ram(const Symbols& s)
            : palette(s), rng(s("g_RNG")), pad1(s("g_Controller1State")), pad2(s("g_Controller2State")), buffer(s("g_Buffer")),
              dma_queue(s("g_DMAOpQueue")), dma_queue_ptr(s("g_DMAOpQueuePtr"))
        {
        }
    };

    struct Snapshot
    {
        Stage stage = SEGA;
        Words base{}, active{};
        uint16_t rng = 0;
        std::optional<Locals> locals; // While RunTitleSequence runs
    };
    struct Read
    {
        long frame;
        uint8_t h;
        bool operator==(const Read&) const = default;
    };
    struct Sent
    {
        long frame;
        uint16_t word;
        bool operator==(const Sent&) const = default;
    };
    struct Game
    {
        std::vector<Snapshot> frames;
        std::vector<Read> reads;
        std::map<long, uint8_t> pads; // By VBlank, where it was read
        std::vector<Sent> sounds;
        std::array<long, STAGES> ends{}; // VBlanks by each stage's return
        std::optional<uint16_t> sequence; // RunTitleSequence's d0
        bool started = false;             // The carry
        Words base{}, active{};           // As it returns
        uint16_t rng = 0;
    };

    std::string Hex(uint32_t value, int digits = 4)
    {
        return m68k::Hex(value, digits);
    }
    std::string Text(const Locals& l)
    {
        std::string text = "T " + std::to_string(l.frame) + " hold " + std::to_string(l.hold);
        for (const auto& [name, effect] : {std::pair{"blue", l.blue}, {"ramp", l.ramp}, {"yellow", l.yellow}, {"flash", l.flash}, {"logo", l.logo_fade}, {"text", l.text_fade}})
        {
            text += std::string(" ") + name + " " + std::to_string(effect.step) + "/" + Hex(effect.done, 2);
        }
        return text + (l.revealed ? " revealed" : "") + (l.changed ? " changed" : "");
    }

    // RunTitleSequence's stack frame
    Locals PeekLocals(const Machine& m, uint32_t a6)
    {
        const auto word = [&](uint32_t below) { return static_cast<uint16_t>(m.Peek(a6 - below, 2)); };
        const auto byte = [&](uint32_t below) { return static_cast<uint8_t>(m.Peek(a6 - below, 1)); };
        Locals l;
        l.frame = word(0x02);
        l.hold = word(0x04);
        l.blue = {word(0x06), byte(0x15)};
        l.ramp = {word(0x08), byte(0x16)};
        l.yellow = {word(0x0A), byte(0x17)};
        l.flash = {word(0x0C), byte(0x18)};
        l.logo_fade = {word(0x0E), byte(0x19)};
        l.text_fade = {word(0x10), byte(0x1B)};
        l.revealed = (byte(0x1A) & 0x80) != 0; // (1 while it copies the map)
        l.changed = byte(0x1D) != 0;
        return l;
    }

    void Prepare(Machine& m, const Ram& ram)
    {
        m.Poke(ram.dma_queue_ptr, 4, ram.dma_queue);
        m.Poke(m.names.vram_copy_queue_ptr, 4, m.names.vram_copy_queue);
        m.Poke(ram.palette.hint_line, 2, HINT_BACK);
    }

    // The code's run
    Game Play(const Subject& subject, const Ram& ram, const Case& c, const Lags& lags)
    {
        Machine m(subject.rom, subject.symbols);
        Prepare(m, ram);
        Game game;
        Stage stage = SEGA;
        long began = 0;
        std::optional<uint32_t> locals;
        m.At(subject.symbols("HandleVBlankInterrupt"), [&](Machine& at) {
            Snapshot shot{stage, PeekWords(at, ram.palette.base), PeekWords(at, ram.palette.active), static_cast<uint16_t>(at.Peek(ram.rng, 2)), std::nullopt};
            if (locals)
            {
                shot.locals = PeekLocals(at, *locals);
            }
            game.frames.push_back(shot);
            return false;
        });
        m.At(subject.symbols("UpdateControllerInputs"), [&](Machine& at) {
            // The pads' I/O isn't the machine's: what the read leaves, both pads' bytes (the second none)
            const uint8_t h = static_cast<uint8_t>(at.cpu.d[6] >> 8);
            const uint8_t pressed = c.pad(stage, at.frame - began);
            at.Poke(ram.pad1, 1, pressed);
            at.Poke(ram.pad2, 1, 0);
            at.Poke(ram.rng, 2, static_cast<uint16_t>(at.Peek(ram.rng, 2) + ControllerEntropy::Add(h, pressed, 0)));
            game.reads.push_back({at.frame, h});
            game.pads[at.frame] = pressed;
            at.Return();
            return true;
        });
        for (const char* stub : {"QueueDMAOp", "JmpInstr1"}) // (movep, which the core doesn't have)
        {
            m.At(subject.symbols(stub), [](Machine& at) {
                at.Return();
                return true;
            });
        }
        m.cpu.on_trap = [&](const m68k::Instr& in) {
            if (in.data == 0)
            {
                const uint32_t word_at = m.Peek(m.cpu.a[7] + 2, 4);
                game.sounds.push_back({m.frame, static_cast<uint16_t>(m.Read(word_at, 2))});
            }
        };
        m.At(subject.Local("_rsLoop"), [&](Machine& at) {
            locals = at.cpu.a[6];
            return false;
        });
        m.At(subject.Local("_rsExit"), [&](Machine&) {
            locals.reset();
            return false;
        });
        for (const char* exit : {"_finalTitle", "_startGame"})
        {
            m.At(subject.Local(exit), [&](Machine& at) {
                game.sequence = static_cast<uint16_t>(at.cpu.d[0]);
                return false;
            });
        }
        // The loads' lag, somewhere with interrupts off; the swap's as its copy begins
        m.RaiseAt(subject.Local("LoadSegaLogoTilemap"), lags.at(LagSite::SEGA_LOAD).frames);
        m.At(subject.Local("ReindexDecompTilemap"), [&](Machine& at) {
            at.Raise(lags.at(stage == CLIMAX ? LagSite::CLIMAX_LOAD : LagSite::TITLE_LOAD).frames);
            return false;
        });
        m.RaiseAt(subject.Local("CopyTitleMapToPlaneA"), lags.at(LagSite::TITLE_SWAP).frames);

        for (const Stage s : {SEGA, CLIMAX, TITLE})
        {
            stage = s;
            began = m.frame;
            m.Call(ROUTINES[s]);
            game.ends[s] = m.frame;
        }
        game.started = (m.cpu.sr & 1) != 0;
        game.base = PeekWords(m, ram.palette.base);
        game.active = PeekWords(m, ram.palette.active);
        game.rng = static_cast<uint16_t>(m.Peek(ram.rng, 2));
        return game;
    }

    // What of the palette isn't the game's, but for the slots the Sega logo fills with code
    std::string Differs(const RamPalette& palette, const Words& base, const Words& active, Stage stage)
    {
        std::string text;
        for (int slot = 0; slot < PALETTE_SLOTS; ++slot)
        {
            const auto i = static_cast<std::size_t>(slot);
            if (stage != TITLE && slot >= JUNK_FIRST && slot <= JUNK_LAST)
            {
                continue;
            }
            const int bits = stage == TITLE ? 0xFFFF : COLOUR_BITS;
            if ((palette.base[i] & bits) != (base[i] & bits) || (palette.active[i] & bits) != (active[i] & bits))
            {
                text += ", slot " + std::to_string(slot) + ": " + Hex(palette.base[i]) + "/" + Hex(palette.active[i]) + " for " + Hex(base[i]) + "/" + Hex(active[i]);
            }
        }
        return text;
    }

    uint8_t PadAt(const Game& game, long frame)
    {
        const auto read = game.pads.find(frame);
        return read == game.pads.end() ? uint8_t{0} : read->second;
    }

    // The engine's three programs
    class Screens : public TestHost
    {
    public:
        // The palette, and the seed, as a VBlank held through a load is taken: before the code goes on
        std::function<void()> held;
        void PendingVint() override
        {
            held();
            TestHost::PendingVint();
        }
    };

    void Programs(const Subject& subject, const Game& game, const Lags& lags, const std::string& name)
    {
        const auto where = [&](const std::string& what) { return subject.Where("the start-up, " + name + ": " + what); };
        RamPalette palette;
        Screens host;
        host.lag = lags.at;
        host.pad = [&game](long frame) { return PadAt(game, frame); };
        std::size_t frame = 0;
        Stage stage = SEGA;
        const boot::TitleScreen* title = nullptr;
        const auto compare = [&] {
            const std::string at = std::string(ROUTINES[stage]) + "'s VBlank " + std::to_string(frame) + ": ";
            if (frame >= game.frames.size())
            {
                CHECK_MSG(false, where(at + "the game has returned"));
                ++frame;
                return;
            }
            const Snapshot& shot = game.frames[frame++];
            CHECK_MSG(shot.stage == stage, where(at + "the game is in " + ROUTINES[shot.stage]));
            const std::string wrong = Differs(palette, shot.base, shot.active, stage);
            CHECK_MSG(wrong.empty(), where(at + "the palette" + wrong));
            CHECK_MSG(shot.rng == host.random.GetSeed(), where(at + "g_RNG"));
            if (shot.locals)
            {
                CHECK_MSG(title != nullptr && title->GetLocals() == *shot.locals,
                          where(at + "the title's variables: " + (title ? Text(title->GetLocals()) : "none") + ", the game's " + Text(*shot.locals)));
            }
        };
        host.held = [&] { compare(); };
        const auto run = [&](Stage s, auto& program) {
            stage = s;
            for (Wait wait = program.Step(host); wait != Wait::DONE && frame < 100000; wait = program.Step(host))
            {
                const Shown& shown = program.GetShown();
                CHECK_MSG(shown.black == (wait == Wait::MASKED), where("black with interrupts off, and only then"));
                CHECK_MSG(shown.palette == &palette, where("its palette is the start-up's"));
                host.Frame(Wait::MASKED); // A held VBlank's counters, before this wait's
                if (wait != Wait::MASKED)
                {
                    compare();
                }
                host.Frame(wait);
            }
            CHECK_MSG(static_cast<long>(frame) == game.ends[s],
                      where(std::string(ROUTINES[s]) + " ends after " + std::to_string(frame) + " VBlanks, the game's after " + std::to_string(game.ends[s])));
        };
        boot::Logo sega(subject.data, boot::Logo::Kind::SEGA, palette);
        run(SEGA, sega);
        boot::Logo climax(subject.data, boot::Logo::Kind::CLIMAX, palette);
        run(CLIMAX, climax);
        boot::TitleScreen last(subject.data, palette);
        title = &last;
        run(TITLE, last);
        CHECK_MSG(last.IsStarted() == game.started, where("the carry it returns"));
        CHECK_MSG(game.sequence && last.GetLocals().hold == *game.sequence, where("the sequence's d0: " + Hex(last.GetLocals().hold) + ", the game's " + Hex(game.sequence.value_or(0))));
        const std::string left = Differs(palette, game.base, game.active, TITLE);
        CHECK_MSG(left.empty(), where("the palette it leaves" + left));
        CHECK_MSG(host.random.GetSeed() == game.rng, where("the g_RNG it leaves"));

        const std::size_t reads = std::min(host.reads.size(), game.reads.size());
        std::size_t same = 0;
        while (same < reads && host.reads[same].frame == game.reads[same].frame && host.reads[same].h == game.reads[same].h)
        {
            ++same;
        }
        CHECK_MSG(same == host.reads.size() && same == game.reads.size(),
                  where(std::to_string(host.reads.size()) + " pad reads, the game's " + std::to_string(game.reads.size()) + "; alike up to the one at " +
                        (same < game.reads.size() ? "VBlank " + std::to_string(game.reads[same].frame) + ", d6's high byte " + Hex(game.reads[same].h, 2) : "the end")));
        CHECK_MSG(host.sounds.size() == game.sounds.size() && std::equal(game.sounds.begin(), game.sounds.end(), host.sounds.begin(), [](const Sent& a, const TestHost::Sent& b) {
                      return a.frame == b.frame && a.word == b.word;
                  }), where("trap #0's words"));
        CHECK_MSG(game.sounds.size() == 2u, where("the game's words: two"));
    }

    Joypad PadOf(uint8_t bits)
    {
        Joypad pad;
        pad.up = (bits & 0x01) != 0;
        pad.down = (bits & 0x02) != 0;
        pad.left = (bits & 0x04) != 0;
        pad.right = (bits & RIGHT) != 0;
        pad.b = (bits & BUTTON_B) != 0;
        pad.c = (bits & BUTTON_C) != 0;
        pad.a = (bits & BUTTON_A) != 0;
        pad.start = (bits & START) != 0;
        return pad;
    }

    // The whole start-up, a tick at a time, up to the title's end and the tick after it
    void Whole(const Subject& subject, const Game& game, const Lags& lags, const std::string& name)
    {
        const auto where = [&](const std::string& what) { return subject.Where("BootSequence, " + name + ": " + what); };
        boot::BootSequence boot(subject.data, false, lags.at);
        long frame = 0;
        std::vector<Sent> sounds;
        for (int ticks = 0; ticks < 10000; ++ticks)
        {
            const auto tick = boot.Step(PadOf(PadAt(game, frame)));
            for (const uint16_t word : tick.sounds)
            {
                sounds.push_back({frame, word});
            }
            if (boot.IsDone() || tick.clear_audio_ram)
            {
                const auto& stop = subject.data->startup->rules.handover_stop;
                CHECK_MSG(frame == game.ends[TITLE], where("it ends after " + std::to_string(frame) + " VBlanks, the game's after " + std::to_string(game.ends[TITLE])));
                CHECK_MSG(boot.IsDone() == game.started, where("the game starts, or it begins again"));
                if (boot.IsDone())
                {
                    CHECK_MSG(tick.vblanks == 1 && !sounds.empty() && sounds.back() == (Sent{frame, stop}), where("the load screen's stop, and its VBlank"));
                    CHECK_MSG(boot.GetHandover().rng == static_cast<uint16_t>(game.rng + 1), where("the g_RNG it hands over"));
                    CHECK_MSG(boot.GetHandover().vblank_counter == static_cast<uint16_t>(frame + 1), where("the VBlanks it hands over"));
                    sounds.pop_back();
                }
                CHECK_MSG(sounds == game.sounds, where("trap #0's words"));
                return;
            }
            frame += tick.vblanks;
            if (tick.vblanks == 0)
            {
                continue;
            }
            if (frame > static_cast<long>(game.frames.size()))
            {
                break;
            }
            const Snapshot& shot = game.frames[static_cast<std::size_t>(frame - 1)];
            const std::string wrong = Differs(boot.GetPalette(), shot.base, shot.active, shot.stage);
            CHECK_MSG(wrong.empty(), where("VBlank " + std::to_string(frame - 1) + ": the palette" + wrong));
            CHECK_MSG(boot.GetHandover().rng == static_cast<uint16_t>(shot.rng + 1), where("VBlank " + std::to_string(frame - 1) + ": g_RNG"));
            CHECK_MSG((boot.GetTitle() != nullptr) == (shot.stage == TITLE), where("VBlank " + std::to_string(frame - 1) + ": the title"));
        }
        CHECK_MSG(false, where("it ends with the game's"));
    }

    // ---- From the reset vector

    struct PowerOn
    {
        struct VBlank
        {
            Words base{}, active{};
            uint16_t rng = 0, counter = 0;
            bool title = false;
        };
        std::vector<VBlank> frames;
        std::vector<Sent> sounds;
        std::vector<long> clears; // VBlanks before each RAM clear
        bool started = false;     // It came to the load screen's stop, and the VBlank after it
    };
    struct Stop
    {
    };

    // Until the game starts, or `until` VBlanks
    PowerOn Power(const Subject& subject, const Ram& ram, const std::function<uint8_t(long)>& pad, bool warm, long until)
    {
        Console m(subject.rom, subject.symbols);
        const uint32_t counter = subject.symbols("g_VBlankCounter");
        const uint16_t stop = subject.data->startup->rules.handover_stop;
        PowerOn game;
        bool title = false;
        std::fill(m.ram.begin(), m.ram.end(), uint8_t{0xA5});
        m.warm = warm;
        m.version = Is(subject.release, {"eur", "de", "fr"}) ? 0xC1 : 0x81;
        m.pads = [&pad](int n, long frame) { return n == 0 ? pad(frame) : uint8_t{0}; };
        m.At(subject.symbols("HandleVBlankInterrupt"), [&](Machine& at) {
            game.frames.push_back({PeekWords(at, ram.palette.base), PeekWords(at, ram.palette.active), static_cast<uint16_t>(at.Peek(ram.rng, 2)),
                                   static_cast<uint16_t>(at.Peek(counter, 2)), title});
            if (game.started || at.frame >= until)
            {
                throw Stop();
            }
            return false;
        });
        m.At(subject.symbols("ResetVDPAndClearRAM"), [&](Machine& at) {
            if (!game.clears.empty())
            {
                at.Raise(LagAt(LagSite::RESET_ALL).frames);
            }
            game.clears.push_back(at.frame);
            title = false;
            return false;
        });
        m.At(subject.symbols("DisplayTitleScreen"), [&](Machine&) {
            title = true;
            return false;
        });
        m.RaiseAt(subject.Local("LoadSegaLogoTilemap"), LagAt(LagSite::SEGA_LOAD).frames);
        m.At(subject.Local("ReindexDecompTilemap"), [&](Machine& at) {
            at.Raise(LagAt(title ? LagSite::TITLE_LOAD : LagSite::CLIMAX_LOAD).frames);
            return false;
        });
        m.RaiseAt(subject.Local("CopyTitleMapToPlaneA"), LagAt(LagSite::TITLE_SWAP).frames);
        m.cpu.on_trap = [&](const m68k::Instr& in) {
            if (in.data == 0)
            {
                const auto word = static_cast<uint16_t>(m.Read(m.Peek(m.cpu.a[7] + 2, 4), 2));
                game.sounds.push_back({m.frame, word});
                game.started = word == stop;
            }
        };
        const uint32_t entry = m.Read(4, 4); // The reset vector
        m.At(entry, [](Machine& at) {
            at.cpu.a[7] = at.Read(0, 4); // (Without the place Call would return to)
            return false;
        });
        m.cpu.sr = 0x2700;
        CHECK_MSG(entry == subject.symbols("EntryPoint"), subject.Where("the reset vector"));
        try
        {
            m.Call(entry);
        }
        catch (const Stop&)
        {
        }
        return game;
    }

    void Beside(const Subject& subject, const PowerOn& game, const std::function<uint8_t(long)>& pad, const std::string& name)
    {
        const auto where = [&](long vblank, const std::string& what) {
            return subject.Where("from the reset, " + name + ", VBlank " + std::to_string(vblank) + ": " + what);
        };
        boot::BootSequence boot(subject.data);
        long frame = 0;
        bool masked = false; // The last tick had interrupts off: the VBlank held comes first in the next
        std::vector<Sent> sounds;
        std::vector<long> clears{0};
        const auto count = static_cast<long>(game.frames.size());
        while (frame < count)
        {
            const auto tick = boot.Step(PadOf(pad(frame + (masked ? 1 : 0))));
            masked = tick.vblanks == 0;
            if (tick.clear_audio_ram)
            {
                clears.push_back(frame);
            }
            for (const uint16_t word : tick.sounds)
            {
                sounds.push_back({frame, word});
            }
            frame += tick.vblanks;
            if (tick.vblanks == 0)
            {
                continue;
            }
            if (frame > count)
            {
                break;
            }
            const PowerOn::VBlank& shot = game.frames[static_cast<std::size_t>(frame - 1)];
            const boot::Handover now = boot.GetHandover();
            CHECK_MSG(now.rng == static_cast<uint16_t>(shot.rng + 1) && now.vblank_counter == static_cast<uint16_t>(shot.counter + 1),
                      where(frame - 1, "g_RNG and g_VBlankCounter " + Hex(now.rng) + " " + Hex(now.vblank_counter) + ", the game's " + Hex(static_cast<uint16_t>(shot.rng + 1)) + " " +
                                           Hex(static_cast<uint16_t>(shot.counter + 1))));
            if (boot.IsDone())
            {
                break; // (Its pad is the engine's own: BootTest.cpp)
            }
            const std::string wrong = Differs(boot.GetPalette(), shot.base, shot.active, shot.title ? TITLE : SEGA);
            CHECK_MSG(wrong.empty(), where(frame - 1, "the palette" + wrong));
            CHECK_MSG((boot.GetTitle() != nullptr) == shot.title, where(frame - 1, "the title"));
        }
        CHECK_MSG(frame == count && boot.IsDone() == game.started, where(frame, std::string("it ") + (boot.IsDone() ? "starts" : "goes on") + ", the game " + (game.started ? "starts" : "goes on") + " after " + std::to_string(count)));
        CHECK_MSG(sounds == game.sounds, where(frame, std::to_string(sounds.size()) + " words of trap #0, the game's " + std::to_string(game.sounds.size())));
        CHECK_MSG(clears == game.clears, where(frame, std::to_string(clears.size()) + " RAM clears, the game's " + std::to_string(game.clears.size())));
    }

    // ---- The maps

    // A map as CopyTilemapToVDP and CopyTitleMapToPlaneA take it from g_Buffer, against the layer of
    // the picture's cells it is
    void CheckMap(const Subject& subject, const Machine& m, const Ram& ram, const Landstalker::ScreenPictures& pictures, uint16_t plane,
                  const Landstalker::ScreenPictures::Code::Map& code, const std::string& picture, int layer, const std::string& map)
    {
        const auto& shown = pictures.Get(picture);
        const int width = static_cast<int>(m.Peek(ram.buffer, 1)), height = static_cast<int>(m.Peek(ram.buffer + 1, 1));
        const int corner = ((plane & 0x1FFF) / 2), left = corner % 64 * 8, top = corner / 64 * 8;
        int wrong = 0, count = 0;
        for (const auto& cell : shown.cells)
        {
            count += cell.layer == layer ? 1 : 0;
        }
        for (int i = 0; i < width * height; ++i)
        {
            const auto word = static_cast<uint16_t>(m.Peek(ram.buffer + 2 + 2 * static_cast<uint32_t>(i), 2));
            const int x = left + i % width * 8, y = top + i / width * 8;
            const auto cell = std::find_if(shown.cells.begin(), shown.cells.end(), [&](const auto& of) {
                return of.layer == layer && of.x + shown.x == x && of.y + shown.y == y;
            });
            const bool same = cell != shown.cells.end() && cell->tile == (word & 0x7FF) - code.tiles_vram / 32 && cell->line == (word >> 13 & 3) &&
                              cell->hflip == ((word & 0x800) != 0) && cell->vflip == ((word & 0x1000) != 0) && cell->priority == ((word & 0x8000) != 0);
            wrong += same ? 0 : 1;
        }
        CHECK_MSG(width > 0 && height > 0 && count == width * height, subject.Where(map + ": " + std::to_string(width) + " x " + std::to_string(height) + " cells, " + std::to_string(count) + " in the picture"));
        CHECK_MSG(wrong == 0, subject.Where(map + ": " + std::to_string(wrong) + " cells differ"));
        CHECK_MSG(plane == code.plane, subject.Where(map + " goes to " + Hex(plane)));
    }

    void CheckPictures(const Subject& subject, const Ram& ram)
    {
        const Landstalker::GameData gd{Landstalker::Rom(subject.build.string() + ".bin")};
        const auto code = CodeFor(subject.release);
        const Landstalker::ScreenPictures pictures(*gd.GetGraphicsData(), code);
        int copies = 0, finished = 0;
        Machine m(subject.rom, subject.symbols);
        Prepare(m, ram);
        m.At(subject.Local("CopyTilemapToVDP"), [&](Machine& at) {
            const auto plane = static_cast<uint16_t>(at.cpu.a[1]);
            switch (copies++)
            {
            case 0:
                CheckMap(subject, at, ram, pictures, plane, code.climax, "ClimaxLogo", 0, "the Climax logo's map");
                break;
            case 1:
                CheckMap(subject, at, ram, pictures, plane, code.title1, "TitleLogo", 0, "Title1's map");
                break;
            default:
                CheckMap(subject, at, ram, pictures, plane, code.title2, "TitleLogo", 1, "Title2's map");
                break;
            }
            return false;
        });
        m.At(subject.Local("CopyTitleMapToPlaneA"), [&](Machine& at) {
            ++finished;
            CheckMap(subject, at, ram, pictures, code.plane_a, code.title3, "Title3", 0, "Title3's map");
            // JP's and the beta's code takes its rows to be a screen wide
            CHECK_MSG(at.Peek(ram.buffer, 1) == 40 || !Is(subject.release, {"jp", "beta"}), subject.Where("Title3's map is a screen wide"));
            return false;
        });
        m.At(subject.symbols("QueueDMAOp"), [&](Machine& at) {
            CHECK_MSG(finished == 0 || (at.cpu.a[1] & 0xFFFF) == code.plane_a, subject.Where("the finished title goes to plane A's start"));
            at.Return();
            return true;
        });
        m.At(subject.symbols("JmpInstr1"), [](Machine& at) {
            at.Return();
            return true;
        });
        // Any button ends the title's sequence at once, and the finished one's wait is long: Start then
        bool first = true;
        m.At(subject.symbols("UpdateControllerInputs"), [&](Machine& at) {
            at.Poke(ram.pad1, 1, copies < 3 || first ? BUTTON_A : finished != 0 && at.frame % 2 == 0 ? 0 : START);
            first = first && copies < 3;
            at.Return();
            return true;
        });
        m.Call("DisplayClimaxLogo");
        m.Call("DisplayTitleScreen");
        CHECK_MSG(copies == 3 && finished == 1, subject.Where("the start-up's maps: " + std::to_string(copies) + " and " + std::to_string(finished)));

        const Layout& layout = *subject.data->layout;
        const auto placed = [&](const Layout::Items& items, const std::string& name) {
            const auto& picture = pictures.Get(name);
            CHECK_MSG(items.size() == 1 && items[0].name == name && items[0].at == (Point{picture.x, picture.y}), subject.Where(name + "'s place"));
        };
        placed(layout.sega.pictures, "SegaLogo");
        placed(layout.climax.pictures, "ClimaxLogo");
        placed(layout.title.pictures, "TitleLogo");
        placed(layout.title.after, "Title3");
    }

    // ---- The cases

    uint8_t None(Stage, long)
    {
        return 0;
    }
    // Both logos ended as they can first be, and the title's pad its own
    Pad AtTitle(std::function<uint8_t(long)> title)
    {
        return [title = std::move(title)](Stage stage, long frame) { return stage == TITLE ? title(frame) : BUTTON_A; };
    }
    Pad TitlePress(long from, long until, uint8_t buttons)
    {
        return AtTitle([=](long frame) { return frame >= from && frame < until ? buttons : uint8_t{0}; });
    }

    std::vector<Case> Cases(const Release& release)
    {
        const int sequence = TitleSequence(release);
        std::vector<Case> cases{
            {"nobody presses", None},
            {"A held all through", [](Stage, long) { return BUTTON_A; }},
            {"Right held all through", [](Stage, long) { return RIGHT; }},
            {"Start held all through", [](Stage, long) { return START; }},
            // A direction is a button too: it ends the sequence, and is to be let go before Start
            {"Right and Start for a frame", TitlePress(5, 6, RIGHT | START)},
            {"Right, and Start besides", AtTitle([](long frame) { return frame < 5 ? uint8_t{0} : frame < 9 ? RIGHT : static_cast<uint8_t>(RIGHT | START); })},
            {"Right let go, then with Start", AtTitle([](long frame) { return frame < 5 || (frame >= 9 && frame < 12) ? uint8_t{0} : frame < 9 ? RIGHT : static_cast<uint8_t>(RIGHT | START); })},
            // Held into the finished title, let go, and Start
            {"C let go late, then Start", AtTitle([](long frame) { return frame < 40 ? uint8_t{0} : frame < 90 ? BUTTON_C : frame < 120 ? uint8_t{0} : START; })},
            {"C and then B, then Start", AtTitle([](long frame) { return frame < 40 ? uint8_t{0} : frame < 90 ? BUTTON_C : frame < 95 ? uint8_t{0} : frame < 120 ? BUTTON_B : START; })},
            {"Start as the finished title shows", TitlePress(sequence + 2, sequence + 3, START)},
            {"Start on the last frame", TitlePress(1 + sequence + 1 + 3599, 1 + sequence + 1 + 3600, START)},
            {"Start a frame late", TitlePress(1 + sequence + 1 + 3600, 1 + sequence + 1 + 3605, START)},
            {"A let go as its time is up", AtTitle([=](long frame) { return frame < 20 ? uint8_t{0} : frame < 21 + 3600 ? BUTTON_A : uint8_t{0}; })},
        };
        // Any button, at each part of the sequence and round its end; Start 30 frames later
        for (const int at : {1, 2, 3, 50, 121, 131, 177, 221, 251, 271, 281, 291, 301, 311, 318, sequence - 61, sequence - 60, sequence - 59, sequence - 30, sequence - 1, sequence, sequence + 1})
        {
            cases.push_back({"A in VBlank " + std::to_string(at), AtTitle([at](long frame) { return frame == at ? BUTTON_A : frame > at + 30 ? START : uint8_t{0}; })});
        }
        // The Sega logo's wait and the Climax logo's round their ends
        for (const int at : {14, 15, 100, 253, 254, 255})
        {
            cases.push_back({"the Sega logo, B in VBlank " + std::to_string(at), [at](Stage stage, long frame) { return stage == SEGA ? (frame == at ? BUTTON_B : uint8_t{0}) : stage == CLIMAX ? BUTTON_A : frame % 3 == 1 ? START : uint8_t{0}; }});
        }
        for (const int at : {13, 14, 15, 100, 192, 193, 194})
        {
            cases.push_back({"the Climax logo, Right in VBlank " + std::to_string(at),
                             [at](Stage stage, long frame) { return stage == CLIMAX ? (frame == at ? RIGHT : uint8_t{0}) : stage == SEGA ? BUTTON_A : frame % 3 == 1 ? START : uint8_t{0}; }});
        }
        // Anything at random: few presses, and short
        for (unsigned seed = 1; seed <= 12; ++seed)
        {
            std::mt19937 random(seed);
            std::array<std::vector<uint8_t>, STAGES> pads;
            for (auto& pad : pads)
            {
                while (pad.size() < 3000)
                {
                    pad.insert(pad.end(), random() % 200, 0);
                    pad.insert(pad.end(), 1 + random() % 20, static_cast<uint8_t>(seed % 3 == 0 ? random() : 1u << random() % 8));
                }
            }
            cases.push_back({"random presses " + std::to_string(seed), [pads](Stage stage, long frame) {
                                 const auto& pad = pads[stage];
                                 return static_cast<std::size_t>(frame) < pad.size() ? pad[static_cast<std::size_t>(frame)] : uint8_t{0};
                             }});
        }
        return cases;
    }
}

void CheckBoot(const Subject& subject)
{
    const Ram ram(subject.symbols);
    CheckPictures(subject, ram);
    const Lags all[] = {
        {"", [](LagSite) { return Lag{}; }},
        {", the engine's lag", [](LagSite site) { return LagAt(site); }},
        {", more lag", [](LagSite site) { return site == LagSite::TITLE_SWAP ? Lag{2, false} : site == LagSite::CLIMAX_LOAD ? Lag{} : Lag{3, true}; }},
    };
    for (const Lags& lags : all)
    {
        for (const Case& c : Cases(subject.release))
        {
            const std::string name = c.name + lags.name;
            const Game game = Play(subject, ram, c, lags);
            Programs(subject, game, lags, name);
            Whole(subject, game, lags, name);
            if (c.name == "nobody presses" && lags.name.empty())
            {
                CHECK_MSG(game.ends[SEGA] == SEGA_IDLE && game.ends[CLIMAX] - game.ends[SEGA] == CLIMAX_IDLE && game.ends[TITLE] - game.ends[CLIMAX] == TitleIdle(subject.release),
                          subject.Where("the start-up's VBlanks: " + std::to_string(game.ends[SEGA]) + ", " + std::to_string(game.ends[CLIMAX]) + ", " + std::to_string(game.ends[TITLE])));
                const auto sequence = std::count_if(game.frames.begin(), game.frames.end(), [](const Snapshot& shot) { return shot.locals.has_value(); });
                CHECK_MSG(sequence == TitleSequence(subject.release), subject.Where("the title's sequence: " + std::to_string(sequence) + " VBlanks"));
                CHECK_MSG(!game.started, subject.Where("its time is up"));
            }
        }
    }
}

void CheckReset(const Subject& subject)
{
    const Ram ram(subject.symbols);
    const auto run = [&](const std::string& name, const std::function<uint8_t(long)>& pad, bool warm, long until) {
        const PowerOn game = Power(subject, ram, pad, warm, until);
        Beside(subject, game, pad, name);
        return game;
    };
    // Twice round and into the third
    const auto round = [&](bool warm) {
        const PowerOn idle = run(warm ? "nobody presses, the reset button" : "nobody presses", [](long) { return uint8_t{0}; }, warm, 9300);
        CHECK_MSG(idle.clears.size() == 3 && !idle.started, subject.Where("nobody presses: " + std::to_string(idle.clears.size()) + " RAM clears"));
        return idle;
    };
    const PowerOn idle = round(false);
    round(true);
    if (idle.clears.size() == 3)
    {
        // Start in the second round's title only: what the reset clears and what it doesn't
        const long second = idle.clears[1];
        const PowerOn late = run("Start in the second round", [second](long frame) { return frame > second + 1500 && frame < second + 1560 ? START : uint8_t{0}; }, false, 12000);
        CHECK_MSG(late.started && late.clears.size() == 2, subject.Where("Start in the second round starts the game"));
    }
    // At random: a rest, so each stage is reached with time to spare, then presses
    int started = 0;
    for (unsigned seed = 1; seed <= 12; ++seed)
    {
        std::mt19937 random(seed);
        const auto pad = std::make_shared<std::vector<uint8_t>>(seed % 3 == 0 ? random() % 5200 : seed % 3 == 1 ? random() % 900 : 0);
        while (pad->size() < 9000)
        {
            pad->insert(pad->end(), random() % (seed % 2 == 0 ? 4 : 150), 0);
            pad->insert(pad->end(), 1 + random() % 20, static_cast<uint8_t>(seed % 4 == 0 ? random() : 1u << random() % 8));
        }
        started += run("random presses " + std::to_string(seed), [pad](long frame) {
            return static_cast<std::size_t>(frame) < pad->size() ? (*pad)[static_cast<std::size_t>(frame)] : uint8_t{0};
        }, false, 9000).started ? 1 : 0;
    }
    CHECK_MSG(started > 0, subject.Where("random presses start the game in some of the runs"));
}

} // namespace screens_test
