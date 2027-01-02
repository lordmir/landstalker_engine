// tests/dialogue/PrinterOracle.cpp: a cutscene dialogue's printing (src/dialogue/TextPrinter.h under
// cutscene::ScriptedCutsceneDialogue) against each release's own, frame by frame. The other dialogue
// oracles stub the textbox, its text and its prompt; this one runs the ROM's LoadCutsceneDialogue
// whole on the WaitForCondition oracle's 68000 interpreter (conditions/m68k/Cpu.h): the script
// interpreter, the Huffman decoder, the glyphs, the scrolls, the pauses, the continue arrow and
// YesNoPrompt. Replaced on the game's side: WaitUntilVBlank (the frame: a VBlank's g_RNG + 1, the
// pending block copies done), UpdateControllerInputs (the case's pad; its adds into g_RNG left out,
// as the engine leaves the texts' out: docs/assets_format.md, controller_read), QueueDMAOp and
// QueueTextboxTilemapDMA (nothing), trap #0 (the sound).
// A sequence is 3 to 8 steps on one machine and one printer, never reset between them: dialogues
// (every entry in turn, and more of those that set no speaker or leave the box up), and what a CSA does
// between them: ClearTextbox, SetUpTextbox, SetUpTextDisplay, a number written, a hold (Sleep). The
// flags, items, gold, status, room, sprites, what the last talk left (the text items, the number, the
// voice, the latch), the registers and the pads (mashed, slow, several buttons at once) are random; now
// and then block copies are pending as a step begins.
// Compared at every VBlank: the text buffer's 288x48 pixels, whether the box shows, the arrows and
// their places, the text items, the number, the voice, the latch, the gold, g_RNG and the sounds in
// order; after every step: the frames, the up bit, the cursor, the flags, the items and the pad last
// read. (The up bit and the cursor only then: the printer sets the one as the box starts to open and
// moves the other as a clear or a scroll starts, the game at their end, and nothing reads them
// between.)
// One thing the engine doesn't reproduce is kept out: entries $11 and $E4, which no cutscene runs, print
// text item 1 in the French release without setting it ({6A} takes item 0 there). With a character
// left in it (1002, say) the game reads past its item names and prints, and writes over RAM (the gold,
// for one), what it finds. The case gives it an item.
//
// Usage: printer_oracle_test [--seqs N] [--seed N] ARCHIVE ROM [ARCHIVE ROM...]
// Exits 1 if a check fails.
#include "conditions/m68k/Cpu.h"
#include "dialogue/DialogueCode.h"
#include "dialogue/DialogueWorld.h"

#include "cutscenes/ScriptedCutsceneDialogue.h"
#include "dialogue/TextPrinter.h"

#include "AssetSource.h"
#include "NewGame.h"
#include "TextFont.h"

#include <landstalker/cutscenes/CutsceneCode.h>
#include <landstalker/main/Rom.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace
{
using namespace dialogue_code;
using namespace dialogue_oracle;

int failures = 0, checks = 0;
#define CHECK_MSG(cond, msg)                                                                                           \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            ++failures;                                                                                                \
            if (failures < 50)                                                                                         \
                std::printf("FAIL %s\n", std::string(msg).c_str());                                                   \
        }                                                                                                              \
    } while (0)

// ram.inc's equates the printer's side needs (every release's)
constexpr uint32_t CONTINUE_ARROW_Y = 0xFF0560, CONTINUE_ARROW_X = 0xFF0566, // g_VDPSpr02
    CONTROLLER = 0xFF0F8E, HINT_LINE = 0xFF0FC4, PENDING_COPIES = 0xFF1128, CURSOR_Y = 0xFF1129, TEXT_COLOUR = 0xFF112A,
                   CURSOR_X = 0xFF1194, SCREEN_BUFFER = 0xFF3900;
constexpr uint32_t SCREEN_BUFFER_SIZE = 3 * 36 * 64; // 3 lines of 36 8x16 cells, 4 bits a pixel
constexpr uint16_t BOX_SHOWN = 0x8AA0, BOX_HIDDEN = 0x8AB8; // VDP register $0A: the line the window starts at
constexpr int WIDTH = 288, HEIGHT = 48;
constexpr uint8_t COPIES = 0x0C; // A tile swap's: foreground and background
// Where WaitForContinue puts the arrow's sprite (the prompt puts it at its answers)
constexpr int CONTINUE_X = 0x1A0, CONTINUE_Y = 0x148;
// The entries that set no speaker, and two that leave the box up, run more often
constexpr std::array<uint16_t, 17> NO_SPEAKER{0x02, 0x11, 0x74, 0x78, 0x7B, 0x7C, 0xC2, 0xCE, 0xE4,
                                              0x100, 0x108, 0x116, 0x11C, 0x133, 0x13F, 0x14B, 0x14F};
constexpr std::array<uint16_t, 2> LEAVES_UP{0x126, 0x2E};
constexpr std::array<uint16_t, 2> FR_ITEM_NOT_SET{0x11, 0xE4};
constexpr uint16_t ITEMS = 0x40;
constexpr int PAD_FRAMES = 60000;
constexpr int DEFAULT_SEQUENCES = 150; // Enough to run every entry

struct Routines
{
    uint32_t dialogue = 0, wait_vblank = 0, read_pad = 0, queue_dma = 0, queue_tilemap = 0, clear_textbox = 0, set_up_textbox = 0,
             set_up_display = 0, sleep = 0;
};

// The one place a pattern is at
uint32_t FindOne(const std::vector<uint8_t>& rom, const std::string& pattern, const char* name)
{
    const auto at = Find(rom, pattern);
    if (at.size() != 1)
    {
        throw std::runtime_error(std::string(name) + " found " + std::to_string(at.size()) + " times");
    }
    return at[0];
}

Routines FindRoutines(const std::vector<uint8_t>& bytes, const Landstalker::Rom& rom)
{
    Landstalker::Cutscenes::RomInfo info;
    Landstalker::Cutscenes::ReadRom(rom, &info);
    const Code code = FindCode(bytes, rom);
    Routines r;
    r.dialogue = info.routines.at("LoadCutsceneDialogue");
    r.wait_vblank = code.wait_vblank;
    r.clear_textbox = code.clear_textbox;
    // movem.w d0,-(sp); bsr.s WaitUntilVBlank; dbf d0
    r.sleep = FindOne(bytes, "48a7 8000 61?? 51c8 fffc 4c9f 0001", "Sleep");
    // movem.l d5-d7/a5-a6,-(sp); move sr,d5; bsr.w DisableInterrupts
    r.read_pad = FindOne(bytes, "48e7 0706 40c5 6100", "UpdateControllerInputs");
    // movem.l d2/d7,-(sp); movem.l d0/a0-a1/a6,-(sp); movea.l (g_DMAOpQueuePtr).l,a6
    r.queue_dma = FindOne(bytes, "48e7 2100 48e7 80c2 2c79 00ff 0fda", "QueueDMAOp");
    // movem.l a6,-(sp); movea.l (g_DMAOpQueuePtr).l,a6; $200 words of g_TextBoxLine1
    r.queue_tilemap = FindOne(bytes, "48e7 0002 2c79 00ff 0fda 2cfc 8f02 9402 2cfc 9300 9693", "QueueTextboxTilemapDMA");
    r.set_up_textbox = FindOne(bytes, "6110 612e 4eb9 0000", "SetUpTextbox");
    r.set_up_display = FindOne(bytes, "303c 8ab8 323c 0001 6118 6140 6000", "SetUpTextDisplay");
    return r;
}

// What the game shows at a VBlank
struct Shot
{
    std::vector<uint8_t> pixels;
    bool visible = false;
    std::array<uint16_t, 4> items{};
    uint32_t number = 0;
    uint8_t sfx = 0, latch = 0;
    int arrow_x = 0, arrow_y = 0; // 0: none
    uint16_t gold = 0, rng = 0;
    std::vector<uint8_t> sounds; // Since the last
};

class Machine : public m68k::Bus
{
public:
    Machine(const std::vector<uint8_t>& rom_, const Routines& routines) : rom(rom_), program(rom), r(routines) {}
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
        for (int i = 0; i < size; ++i)
        {
            const uint32_t at = (address + static_cast<uint32_t>(i)) & 0xFFFFFF;
            if (at >= 0xFF0000)
            {
                ram[at - 0xFF0000] = static_cast<uint8_t>(value >> (8 * (size - 1 - i)));
            }
        }
    }
    uint8_t Peek(uint32_t address) const { return ram[address & 0xFFFF]; }
    uint16_t PeekWord(uint32_t address) const { return static_cast<uint16_t>(Peek(address) << 8 | Peek(address + 1)); }

    // Runs a routine with d0's low word and the other registers random, a pad a frame: false if it
    // is still waiting when the pads run out
    bool Call(uint32_t routine, uint32_t d0, const std::vector<uint8_t>& pads, std::mt19937& registers)
    {
        m68k::Cpu cpu(program, *this);
        for (auto& reg : cpu.d) reg = static_cast<uint32_t>(registers());
        for (auto& reg : cpu.a) reg = static_cast<uint32_t>(registers()) & 0xFFFFFFFE;
        cpu.d[0] = (cpu.d[0] & 0xFFFF0000u) | d0;
        cpu.a[7] = 0xFFFE00 - 4;
        Write(cpu.a[7], 4, RETURN_SENTINEL);
        cpu.pc = routine;
        for (long n = 0; cpu.pc != RETURN_SENTINEL; ++n)
        {
            const uint32_t pc = cpu.pc;
            if (n == MAX_RUN)
            {
                throw m68k::Error(pc, "runs on without returning");
            }
            if (pc == r.wait_vblank)
            {
                if (shots.size() == pads.size())
                {
                    return false;
                }
                shots.push_back(Take());
                Write(RNG, 2, PeekWord(RNG) + 1u);
                Write(PENDING_COPIES, 1, 0);
                cpu.pc = cpu.Pop(4);
            }
            else if (pc == r.read_pad)
            {
                last_read = pads.at(std::min(shots.size(), pads.size() - 1));
                Write(CONTROLLER, 1, *last_read);
                cpu.pc = cpu.Pop(4);
            }
            else if (pc == r.queue_dma || pc == r.queue_tilemap)
            {
                cpu.pc = cpu.Pop(4);
            }
            else if (rom[pc] == 0x4E && rom[pc + 1] == 0x40) // trap #0; dc.w sound
            {
                const uint16_t w = static_cast<uint16_t>(rom[pc + 2] << 8 | rom[pc + 3]);
                sounds.push_back(static_cast<uint8_t>(w == 0xFFFF ? cpu.d[0] : w));
                cpu.pc += 4;
            }
            else
            {
                cpu.Step();
            }
        }
        return true;
    }

    std::vector<uint8_t> ram = std::vector<uint8_t>(0x10000, 0);
    int ready_every = 1;
    std::vector<Shot> shots; // A VBlank each, over all the calls
    std::vector<uint8_t> sounds;
    std::optional<uint8_t> last_read;

private:
    static constexpr long MAX_RUN = 400000000;
    uint8_t Byte(uint32_t address)
    {
        address &= 0xFFFFFF;
        if (address >= 0xFF0000)
        {
            return ram[address - 0xFF0000];
        }
        if (address == Z80_READY)
        {
            return ++z80_reads % ready_every == 0 ? 1 : 0;
        }
        return address < rom.size() ? rom[address] : 0;
    }
    Shot Take()
    {
        Shot s;
        s.pixels.resize(WIDTH * HEIGHT);
        for (int y = 0; y < HEIGHT; ++y)
        {
            for (int x = 0; x < WIDTH; ++x)
            {
                const int cell = (y / 16) * (WIDTH / 8) + x / 8;
                const uint8_t pair = Peek(SCREEN_BUFFER + static_cast<uint32_t>(cell * 64 + (y % 16) * 4 + (x % 8) / 2));
                s.pixels[static_cast<std::size_t>(y * WIDTH + x)] = (x & 1) ? pair & 0xF : pair >> 4;
            }
        }
        s.visible = PeekWord(HINT_LINE) == BOX_SHOWN;
        for (uint32_t k = 0; k < 4; ++k) s.items[k] = PeekWord(TEXT_ITEMS + 2 * k);
        s.number = Read(NUMBER, 4);
        s.sfx = Peek(TALK_SFX);
        s.latch = Peek(YES_NO);
        s.arrow_x = PeekWord(CONTINUE_ARROW_X);
        s.arrow_y = PeekWord(CONTINUE_ARROW_Y);
        s.gold = PeekWord(GOLD);
        s.rng = PeekWord(RNG);
        s.sounds = std::exchange(sounds, {});
        return s;
    }

    const std::vector<uint8_t>& rom;
    m68k::Program program;
    const Routines& r;
    int z80_reads = 0;
};

// The script's sounds with the printer's, in their order
class PrinterWorld : public OracleWorld
{
public:
    std::vector<uint8_t>* log = nullptr;
    void Sound(uint16_t command) override { log->push_back(static_cast<uint8_t>(command)); }
};

Joypad ToPad(uint8_t bits)
{
    return Joypad{.up = (bits & 0x01) != 0, .down = (bits & 0x02) != 0, .left = (bits & 0x04) != 0, .right = (bits & 0x08) != 0,
                  .a = (bits & 0x40) != 0, .b = (bits & 0x10) != 0, .c = (bits & 0x20) != 0, .start = (bits & 0x80) != 0};
}

std::string Bytes(const std::vector<uint8_t>& values)
{
    std::string s;
    for (const uint8_t v : values) s += " " + Hex(v);
    return s.empty() ? " none" : s;
}

enum class Step { DIALOGUE, CLEAR, SET_UP_TEXTBOX, SET_UP_DISPLAY, NUMBER, HOLD };
const char* Name(Step step)
{
    static const char* const NAMES[] = {"dialogue", "ClearTextbox", "SetUpTextbox", "SetUpTextDisplay", "number", "hold"};
    return NAMES[static_cast<int>(step)];
}

struct Totals
{
    long dialogues = 0, frames = 0, box_up = 0, unanswered = 0;
    std::set<int> ids;
};

class Release
{
public:
    Release(const std::string& archive, const std::string& rom_path)
        : name(archive.substr(archive.rfind('/') + 1)), assets(OpenAssetSource(archive)), bytes(LoadRom(rom_path))
    {
        if (!assets->GetDialogueError().empty())
        {
            throw std::runtime_error(assets->GetDialogueError());
        }
        routines = FindRoutines(bytes, Landstalker::Rom(rom_path));
        gain = dialogue::MakeGainItemRules(assets->GetActionRules().gain_item);
        auto glyphs = std::make_shared<TextFont>(16, 15);
        assets->GetTextEncoding().MergeMainFont(*glyphs, assets->GetTileImages("MainFont"));
        font = std::move(glyphs);
        for (uint16_t room = 0; room < assets->GetRoomCount(); ++room)
        {
            if (auto list = assets->GetRoomCharacters(room))
            {
                rooms.emplace_back(room, std::move(*list));
            }
        }
    }

    void Run(int sequences, uint32_t seed)
    {
        rng.seed(seed);
        registers.seed(seed ^ 0x55AA);
        for (int q = 0; q < sequences; ++q)
        {
            Sequence(name + " sequence " + std::to_string(q));
        }
        if (sequences >= DEFAULT_SEQUENCES)
        {
            CHECK_MSG(totals.ids.size() == assets->GetDialogue().cutscenes.size(),
                      name + ": only " + std::to_string(totals.ids.size()) + " of its dialogues ran");
            CHECK_MSG(totals.box_up > 0, name + ": no dialogue began with the box up");
        }
    }

    std::string name;
    Totals totals;

private:
    int Pick(int range) { return static_cast<int>(rng() % static_cast<unsigned>(range)); }
    int MaxQuantity(uint16_t item) const
    {
        const auto& types = assets->GetEntityTypes();
        const auto t = types.find(static_cast<uint16_t>(assets->GetEntitySpawnRules().first_item_type + item));
        return t != types.end() && t->second.item_properties ? t->second.item_properties->max_quantity : 0;
    }

    // The pads: buttons pressed and let go, with directions, in one of four manners
    std::vector<uint8_t> Pads()
    {
        std::vector<uint8_t> pads;
        const int manner = Pick(4); // 0 mashed, 2 several buttons at once
        while (pads.size() < PAD_FRAMES)
        {
            const int gap = 1 + Pick(manner == 0 ? 3 : 40), held = 1 + Pick(manner == 0 ? 3 : 30);
            const int ways = Pick(3) == 0 ? 1 << Pick(4) : Pick(6) == 0 ? Pick(16) : 0;
            int buttons = Pick(3) == 0 ? 0x10 : Pick(2) ? 0x40 : 0x20;
            if (manner == 2 && Pick(3) == 0)
            {
                buttons = Pick(16) << 4;
            }
            pads.insert(pads.end(), static_cast<std::size_t>(gap), static_cast<uint8_t>(ways));
            pads.insert(pads.end(), static_cast<std::size_t>(held), static_cast<uint8_t>(buttons | (Pick(2) ? ways : 0)));
        }
        return pads;
    }

    // The RAM as a game and its last talk may have left it
    void FillRam(Machine& m, PrinterWorld& world)
    {
        for (uint32_t i = 0; i < static_cast<uint32_t>(FLAG_BYTES); ++i)
        {
            m.Write(FLAGS + i, 1, Pick(2) ? static_cast<uint32_t>(rng() & rng()) : 0u);
        }
        for (uint16_t item = 0; item < ITEMS; ++item)
        {
            const uint32_t at = INVENTORY + (item >> 1);
            m.Write(at, 1, m.Peek(at) | static_cast<uint32_t>(Pick(MaxQuantity(item) + 2)) << ((item & 1) ? 4 : 0));
        }
        m.Write(GOLD, 2, static_cast<uint32_t>(Pick(3) ? Pick(1500) : Pick(60)));
        m.Write(STATUS, 1, static_cast<uint32_t>(Pick(16)));
        m.Write(MAX_HEALTH, 2, 0x2000);
        m.Write(HEALTH, 2, 0x1000);
        m.Write(RNG, 2, static_cast<uint32_t>(Pick(0x10000)));
        m.Write(BGM, 1, static_cast<uint32_t>(Pick(0x30)));
        m.Write(CURRENT_ROOM, 2, NO_SOLD_FLAG_ROOM);
        const auto& [room, characters] = rooms.at(static_cast<std::size_t>(Pick(static_cast<int>(rooms.size()))));
        m.Write(ORIGINAL_ROOM, 2, room);
        world.characters = characters;
        for (uint32_t k = 0; k < 4; ++k)
        {
            m.Write(TEXT_ITEMS + 2 * k, 2, static_cast<uint32_t>(Pick(k == 0 ? 30 : 0x30)));
        }
        m.Write(NUMBER, 4, static_cast<uint32_t>(Pick(100000)));
        m.Write(TALK_SFX, 1, static_cast<uint32_t>(0x40 + Pick(16)));
        m.Write(YES_NO, 1, Pick(2) ? 0xFF : 0);
        m.Write(SPEAKER_SLOT, 1, static_cast<uint32_t>(Pick(8)));
        // The box down and empty, its cursor home (InitTextbox's)
        m.Write(HINT_LINE, 2, BOX_HIDDEN);
        m.Write(CURSOR_X, 2, 1);
        m.Write(CURSOR_Y, 1, 1);
        m.Write(TEXT_COLOUR, 1, 0x0B);
        for (uint32_t k = 0; k < SCREEN_BUFFER_SIZE; ++k)
        {
            m.Write(SCREEN_BUFFER + k, 1, 0xAA);
        }
        for (uint32_t k = 0; k < static_cast<uint32_t>(SPRITES); ++k)
        {
            OracleWorld::Sprite s;
            s.talkable = Pick(3) != 0;
            s.slot = static_cast<uint8_t>(Pick(8));
            s.sprite = static_cast<uint16_t>(Pick(0x80));
            world.sprites.push_back(s);
            m.Write(SPRITE1 + SPRITE_SIZE * k + INTERACT_FLAGS, 1, s.talkable ? 1u << IF_TALKABLE : 0u);
            m.Write(SPRITE1 + SPRITE_SIZE * k + DIALOGUE, 2, static_cast<uint32_t>(s.slot << 10 | s.sprite));
        }
        m.ready_every = 1 + Pick(4);
    }

    // The same on the engine's side
    void TakeRam(const Machine& m, PrinterWorld& world, dialogue::TextPrinter& text)
    {
        world.assets = assets.get();
        world.state = MakeNewGame(*assets);
        GameState& state = *world.state;
        for (uint32_t i = 0; i < static_cast<uint32_t>(FLAG_BYTES); ++i)
        {
            state.flags.SetByte(i, m.Peek(FLAGS + i));
        }
        for (uint16_t item = 0; item < ITEMS; ++item)
        {
            state.inventory.SetQuantity(item, ((m.Peek(INVENTORY + (item >> 1)) >> ((item & 1) ? 4 : 0)) & 0xF) - 1);
        }
        state.gold = m.PeekWord(GOLD);
        state.status = m.Peek(STATUS);
        state.health = m.PeekWord(HEALTH);
        state.max_health = m.PeekWord(MAX_HEALTH);
        world.ram.yes_no = m.Peek(YES_NO);
        world.bgm = m.Peek(BGM);
        world.ready_every = m.ready_every;
        world.rng.SetSeed(m.PeekWord(RNG));
        for (unsigned k = 0; k < 4; ++k)
        {
            text.SetTextItem(k, m.PeekWord(TEXT_ITEMS + 2 * k));
        }
        text.SetTalkSound(m.Peek(TALK_SFX));
        CHECK_MSG(!text.Step({}), "the printer's set-up took a frame");
        text.SetNumberNow(static_cast<uint32_t>(m.PeekWord(NUMBER) << 16 | m.PeekWord(NUMBER + 2)));
    }

    // The first differences at a VBlank, "" if none
    static std::string Differs(const Shot& g, const dialogue::TextPrinter& text, const PrinterWorld& world, const std::vector<uint8_t>& sounds)
    {
        std::string diff;
        const auto same = [&diff](const std::string& field, long game, long engine) {
            if (game != engine)
            {
                diff += " " + field + " game " + std::to_string(game) + " engine " + std::to_string(engine);
            }
        };
        const std::vector<uint8_t>& pixels = text.GetBuffer();
        if (g.pixels != pixels)
        {
            const std::size_t both = std::min(g.pixels.size(), pixels.size());
            const auto at = static_cast<std::size_t>(std::mismatch(g.pixels.begin(), g.pixels.begin() + static_cast<long>(both), pixels.begin()).first - g.pixels.begin());
            diff += " pixels from " + std::to_string(at % WIDTH) + "," + std::to_string(at / WIDTH);
        }
        same("shown", g.visible, text.BoxVisible());
        for (unsigned k = 0; k < 4; ++k)
        {
            same("text item " + std::to_string(k), g.items[k], text.GetTextItem(k));
        }
        same("number", g.number, text.GetNumber());
        same("voice", g.sfx, text.GetTalkSound());
        same("latch", g.latch, world.ram.yes_no);
        same("gold", g.gold, world.state->gold);
        same("g_RNG", g.rng, world.rng.GetSeed());
        const auto answer = text.GetYesNoCursor();
        same("arrow", g.arrow_y != 0, answer.has_value() || text.ContinueArrowVisible());
        if (g.arrow_y != 0)
        {
            same("arrow's X", g.arrow_x, answer ? answer->x : CONTINUE_X);
            same("arrow's Y", g.arrow_y, answer ? answer->y : CONTINUE_Y);
        }
        if (g.sounds != sounds)
        {
            diff += " sounds game" + Bytes(g.sounds) + " engine" + Bytes(sounds);
        }
        return diff;
    }

    void Sequence(const std::string& what)
    {
        Machine m(bytes, routines);
        PrinterWorld world;
        FillRam(m, world);
        const std::vector<uint8_t> pads = Pads();
        dialogue::TextPrinter text(assets, font);
        std::vector<uint8_t> sounds;
        world.log = &sounds;
        text.SetSoundHandler([&sounds](uint8_t sound) { sounds.push_back(sound); });
        bool copies = false;
        text.SetBlockCopiesPending([&copies] { return copies; });
        TakeRam(m, world, text);
        cutscene::ScriptedCutsceneDialogue box(assets->GetDialogue(), gain, text, world);

        std::size_t frame = 0;
        const int steps = 3 + Pick(6);
        for (int k = 0; k < steps; ++k)
        {
            const int r = Pick(20);
            const Step step = r < 14 || k == 0 ? Step::DIALOGUE : r < 16 ? Step::CLEAR : r == 16 ? Step::SET_UP_TEXTBOX
                              : r == 17 ? Step::SET_UP_DISPLAY : r == 18 ? Step::NUMBER : Step::HOLD;
            uint32_t arg = 0;
            if (step == Step::DIALOGUE)
            {
                const int which = Pick(6);
                arg = which == 0 ? NO_SPEAKER[static_cast<std::size_t>(Pick(static_cast<int>(NO_SPEAKER.size())))]
                      : which == 1 ? LEAVES_UP[static_cast<std::size_t>(Pick(static_cast<int>(LEAVES_UP.size())))]
                                   : static_cast<uint32_t>(next_id++ % assets->GetDialogue().cutscenes.size());
                if (std::find(FR_ITEM_NOT_SET.begin(), FR_ITEM_NOT_SET.end(), arg) != FR_ITEM_NOT_SET.end() && m.PeekWord(TEXT_ITEMS + 2) >= ITEMS)
                {
                    m.Write(TEXT_ITEMS + 2, 2, 0);
                    text.SetTextItem(1, 0);
                    CHECK_MSG(!text.Step({}), "setting a text item took a frame");
                }
            }
            else if (step == Step::NUMBER || step == Step::HOLD)
            {
                arg = static_cast<uint32_t>(Pick(step == Step::NUMBER ? 100000 : 8));
            }
            const std::string here = what + " step " + std::to_string(k) + " (" + Name(step) + " " + Hex(arg) + ")";
            const std::size_t first = m.shots.size();
            const bool was_up = (m.Peek(TEXTBOX_STATE) & 1) != 0;
            bool answered = true;
            switch (step)
            {
            case Step::DIALOGUE: answered = m.Call(routines.dialogue, arg, pads, registers); break;
            case Step::CLEAR: m.Call(routines.clear_textbox, 0, pads, registers); break;
            case Step::SET_UP_TEXTBOX: m.Call(routines.set_up_textbox, 0, pads, registers); break;
            case Step::SET_UP_DISPLAY: m.Call(routines.set_up_display, 0, pads, registers); break;
            case Step::NUMBER: m.Write(NUMBER, 4, arg); break;
            case Step::HOLD: m.Call(routines.sleep, arg, pads, registers); break;
            }

            // The engine's, a frame at a time beside it; false once they differ
            bool same = true;
            const auto shown = [&] {
                std::string diff = frame < m.shots.size() ? Differs(m.shots[frame], text, world, sounds) : " the game was over";
                same = diff.empty();
                CHECK_MSG(same, here + " frame " + std::to_string(frame - first) + ":" + diff);
                sounds.clear();
                world.rng.OnVBlank();
                copies = false;
                ++frame;
                ++totals.frames;
                return same;
            };
            const auto drain = [&] {
                while (same && text.Step({}))
                {
                    shown();
                }
            };
            switch (step)
            {
            case Step::DIALOGUE:
            {
                ++totals.dialogues;
                totals.ids.insert(static_cast<int>(arg));
                totals.box_up += was_up;
                shown(); // FlushDMACopyQueue's
                cutscene::DialogueRequest request;
                request.id = static_cast<uint16_t>(arg);
                box.Begin(request);
                while (same && frame < pads.size() && !box.Tick(ToPad(pads[frame])))
                {
                    shown();
                }
                CHECK_MSG(box.Result().error.empty(), here + ": " + box.Result().error);
                break;
            }
            case Step::CLEAR: text.ClearTextbox(); drain(); break;
            case Step::SET_UP_TEXTBOX: text.SetUpTextbox(); drain(); break;
            case Step::SET_UP_DISPLAY: text.SetUpTextDisplay(); drain(); break;
            case Step::NUMBER: text.SetNumberNow(arg); break;
            case Step::HOLD:
                for (uint32_t f = 0; same && f <= arg; ++f)
                {
                    shown();
                }
                break;
            }
            if (!same)
            {
                return;
            }
            if (!answered)
            {
                ++totals.unanswered; // (Both still asking as the pads ran out)
                return;
            }
            if (!After(m, text, world, sounds, frame, first, here))
            {
                return;
            }
            m.sounds.clear();
            sounds.clear();
            // A tile swap just before the next step
            if (Pick(10) == 0)
            {
                m.Write(PENDING_COPIES, 1, COPIES);
                copies = true;
            }
        }
    }

    // What the step leaves, which the CSA's next code sees
    bool After(const Machine& m, const dialogue::TextPrinter& text, const PrinterWorld& world, const std::vector<uint8_t>& sounds,
               std::size_t frame, std::size_t first, const std::string& here)
    {
        const int before = failures;
        CHECK_MSG(frame == m.shots.size(), here + ": " + std::to_string(frame - first) + " frames, the game " + std::to_string(m.shots.size() - first));
        CHECK_MSG(m.sounds == sounds, here + ": the sounds after its last frame: game" + Bytes(m.sounds) + " engine" + Bytes(sounds));
        CHECK_MSG(m.Peek(YES_NO) == world.ram.yes_no, here + ": the latch: game " + Hex(m.Peek(YES_NO)) + " engine " + Hex(world.ram.yes_no));
        CHECK_MSG(((m.Peek(TEXTBOX_STATE) & 1) != 0) == text.BoxUp(), here + ": the up bit");
        CHECK_MSG((m.PeekWord(HINT_LINE) == BOX_SHOWN) == text.BoxVisible(), here + ": whether the box shows");
        CHECK_MSG(m.PeekWord(CURSOR_X) == text.GetCursorX() && m.Peek(CURSOR_Y) == text.GetCursorY(),
                  here + ": the cursor: game " + std::to_string(m.PeekWord(CURSOR_X)) + "," + std::to_string(m.Peek(CURSOR_Y)) + " engine " +
                      std::to_string(text.GetCursorX()) + "," + std::to_string(text.GetCursorY()));
        CHECK_MSG(m.PeekWord(GOLD) == world.state->gold, here + ": the gold");
        bool flags = true, items = true;
        for (uint32_t i = 0; i < static_cast<uint32_t>(FLAG_BYTES); ++i)
        {
            flags = flags && m.Peek(FLAGS + i) == world.state->flags.Byte(i);
        }
        for (uint16_t i = 0; i < ITEMS / 2; ++i)
        {
            const auto& inventory = world.state->inventory;
            items = items && m.Peek(INVENTORY + i) == static_cast<uint8_t>(inventory.Stored(static_cast<uint16_t>(2 * i)) |
                                                                           inventory.Stored(static_cast<uint16_t>(2 * i + 1)) << 4);
        }
        CHECK_MSG(flags, here + ": the flags");
        CHECK_MSG(items, here + ": the items");
        const std::optional<dialogue::TextPad> read = text.LastPad();
        CHECK_MSG(read.has_value() == m.last_read.has_value(), here + ": whether the pad was ever read");
        if (read && m.last_read)
        {
            const Joypad g = ToPad(*m.last_read);
            CHECK_MSG(read->up == g.up && read->down == g.down && read->left == g.left && read->right == g.right && read->a == g.a &&
                          read->b == g.b && read->c == g.c && read->start == g.start,
                      here + ": the pad last read");
        }
        return failures == before;
    }

    std::shared_ptr<const AssetSource> assets;
    std::shared_ptr<const TextFont> font;
    std::vector<uint8_t> bytes;
    Routines routines;
    dialogue::GainItemRules gain;
    std::vector<std::pair<uint16_t, std::vector<uint16_t>>> rooms; // Those with speakers
    std::mt19937 rng, registers;
    std::size_t next_id = 0;
};
} // namespace

int main(int argc, char** argv)
{
    int sequences = DEFAULT_SEQUENCES;
    uint32_t seed = 1;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--seqs" && i + 1 < argc)
        {
            sequences = std::stoi(argv[++i]);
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
        std::fprintf(stderr, "usage: %s [--seqs N] [--seed N] ARCHIVE ROM [ARCHIVE ROM...]\n", argv[0]);
        return 2;
    }
    for (std::size_t i = 0; i < args.size(); i += 2)
    {
        try
        {
            Release release(args[i], args[i + 1]);
            release.Run(sequences, seed);
            const Totals& t = release.totals;
            std::printf("%s: %d sequences, %ld dialogues (%zu entries, %ld begun with the box up), %ld frames compared, %ld unanswered\n",
                        args[i].c_str(), sequences, t.dialogues, t.ids.size(), t.box_up, t.frames, t.unanswered);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, args[i] + ": " + e.what());
        }
    }
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
