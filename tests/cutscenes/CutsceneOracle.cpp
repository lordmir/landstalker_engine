// cutscene_oracle_test: the cutscene runner (src/cutscenes/CutsceneRunner) against each ROM's own
// handlers (the cutscene design §8.4). For every cutscene action $000-$15A, on random game RAM (the
// entity the cutscene runs for, a5, one of the 15 slots; g_TalkingSprite another), with the
// dialogue answered No and Yes and its box taking 1 to 3 frames:
// Every third case's RAM holds only $00, $01, $02, $80 and $FF, so that comparisons tie.
// - the game's side runs the handler on the 68000 core (tests/conditions/m68k/Cpu.h) from
//   ProcessDialogueScriptAction, d0 the id and the other registers random, its stack as
//   EB_StartLoCutscene's _runScript leaves it (a5, UpdateEntities' return, its d7/a5), so a normal
//   return and the abandon (four movem pops, then the rts into UpdateEntities' caller) end apart;
// - the engine's side runs the cutscene liblandstalker read (the archive's cutscenes/, or with --rom
//   alone the ROM's) with the runner over the same RAM (RamWorld.h), its events done by the game's
//   own routines on a second core over that RAM, as the templates have them (the World the engine
//   must give: tests/cutscenes/RamWorld.h's names);
// - both sides share the stubs: WaitUntilVBlank and FlushDMACopyQueue count a frame and do the
//   VBlank side (g_RNG + 1); LoadCutsceneDialogue records the id, writes the latch (clr.b, or st
//   under the Yes switch) and counts 1 + K frames (the engine's side: the tests' double,
//   FixedCutsceneDialogue.h, its K frames then over with no frame); the routines that drive the
//   VDP, DMA, sound driver or room loading record their call (name, d0 where it is the argument,
//   frame) and count a fixed number of frames; trap #0 records its sound. RAM-only routines
//   (HideSprite, AddGold, CheckAndConsumeItem, GenerateRandomNumber, SetSpriteRotationAnimFlags,
//   PlaybackInput, CheckForRoomTransition, LoadSpriteBehaviour...) run;
// - the two agree on the frames, the trace of recorded calls, whether it abandoned, and all of RAM
//   but the stack page.
// A cutscene the runner refuses (UNSUPPORTED: a step the oracle's world, as the engine's, doesn't
// run) is listed; one of tiers A and B (synthesis §6.1), or of MustRun's (CB13), refused is a
// failure. A case the game's code itself can't run (an address error on the random RAM, a loop past
// the frame cap) is skipped and counted, on both sides alike.
// (CB13) Then the dojo's two actions from the player's collapse (Collapse, below): GameLoop's own
// code from :41 to :46 on random RAM, the action's a5 checked to be the sprite list's end, and the
// runner from that RAM with that self against the rest of the game's run.
//
// --composed (real cutscene dialogue design §6.2, K1, K18; the archive's dialogue/ needed): the same
// cases, but LoadCutsceneDialogue isn't stubbed. The game's side runs its FlushDMACopyQueue frame and
// PlayCutsceneScript inside the CSA, with the CSA's registers live, through RunTextCmd and what it
// calls, but for the textbox's routines, stubbed as dialogue_oracle stubs them (tests/dialogue/
// DialogueCode.h's frames, on g_TextboxState's up bit): DisplayText (recorded with the text items,
// the number and the voice), OpenTextbox, ClearTextbox (no frames with the box down), j_YesNoPrompt
// (answered by the case's pattern: all Yes, all No, or in turn; No past 24 prompts), the CSA's own
// j_ClearTextbox, SetUpTextbox and SetUpTextDisplay alike (neither touching the bit), and the HUD's
// (UpdateEkeEke, AddGold's and RemoveGold's RefreshGoldHUD: nothing; the other HUD stubs taken
// silently inside the dialogue); RestoreBGM runs, the sound driver's ready byte ready every 1-3 reads.
// The engine's side: the runner with the engine's ScriptedCutsceneDialogue
// (src/cutscenes/ScriptedCutsceneDialogue.h) over a stub text on the same RAM (RamText: the same
// frames and records, the prompts by the same pattern) and a ScriptWorld over the RAM (RamScriptWorld:
// the GameState and ScriptRam mapped from RAM before each of the dialogue's calls and the changes
// back after, g_RNG, the room's speakers and the sprites read from RAM), the CSA's textbox steps on
// the same text. Compared as above, so the dialogue's frames (the flush, the script, the hold, the
// steps after in the frame of its last), its strings, prompts, sounds, and what it leaves in RAM (the
// latch as the CSA then reads it, the flags, gold, items, g_RNG...), but the speaker's RAM the engine
// doesn't keep (SpeakerRam). The printer's own frames stay stubbed: printer_oracle
// (dialogue/PrinterOracle.cpp) checks them against the game's. With the full count of cases, fewer
// dialogues or prompts than the stock cutscenes reach (REACHED_DIALOGUES, REACHED_PROMPTS) is a failure.
//
// Usage: cutscene_oracle_test [--cases N] [--quick] [--seed N] [--composed] (ARCHIVE --rom ROM | --rom ROM)...
// (--seed: other random cases; 0, the default, the ones the checks run)
// Exits 1 if a check fails.
#include "conditions/m68k/Cpu.h"
#include "cutscenes/FixedCutsceneDialogue.h"
#include "cutscenes/RamWorld.h"
#include "dialogue/DialogueCode.h"

#include "assets/AssetSource.h"
#include "cutscenes/ScriptedCutsceneDialogue.h"
#include "GameRandom.h"
#include "NewGame.h"

#include <landstalker/cutscenes/CutsceneCode.h>
#include <landstalker/main/Rom.h>

#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace
{
namespace Cs = Landstalker::Cutscenes;
using cutscene::Runner;
using cutscene_test::RamWorld;
using cutscene_test::Symbol;

constexpr uint32_t NORMAL_RETURN = 0xF00000;
constexpr uint32_t ABANDON_RETURN = 0xF00010;
constexpr uint32_t CALL_RETURN = 0xF00020;
constexpr long MAX_STEPS = 4000000;
constexpr int MAX_FRAMES = 4000;
constexpr uint32_t STACK_LOW = 0xFC00; // RAM from here on is the stack: not compared
constexpr uint32_t Z80_READY = 0xA01303; // Z80_MEM+$1303: the sound driver's ready byte

// (Composed) The answer patterns: every prompt Yes, every prompt No, Yes and No in turn; a prompt
// past dialogue_code::MAX_PROMPTS in a case is answered No on both sides (XS_0064 repeats while Yes)
constexpr int PATTERNS = 3;
const char* PatternName(int pattern)
{
    return pattern == 0 ? "all Yes" : pattern == 1 ? "all No" : "Yes and No in turn";
}
bool Answer(int pattern, int asked)
{
    if (asked >= dialogue_code::MAX_PROMPTS)
    {
        return false;
    }
    return pattern == 0 || (pattern == 2 && asked % 2 == 0);
}

int checks = 0;
int failures = 0;
void Fail(const std::string& message)
{
    ++failures;
    if (failures <= 40)
    {
        std::printf("FAIL %s\n", message.c_str());
    }
}

// Tiers A and B (synthesis §6.1): what the runner must run
const std::set<int>& TierAB()
{
    static const std::set<int> ids = []
    {
        std::set<int> out;
        // Not A or B: C (Friday's waits) and D
        const int not_ab[] = {0x0010, 0x001D, 0x002F, 0x0053, 0x0055, 0x0063, 0x00C2, 0x00C8, 0x00DF, 0x0105, 0x0111, 0x0112, 0x0000, 0x0033,
                              0x00F5, 0x0031, 0x0032, 0x003D, 0x0043, 0x0125, 0x0129, 0x0009, 0x000A, 0x000C, 0x00E3, 0x0153, 0x0068, 0x00D2,
                              0x00D3, 0x0113, 0x0117, 0x0118, 0x0119, 0x011A, 0x011B, 0x011D, 0x011E, 0x011F, 0x0120, 0x0121, 0x0122, 0x0154,
                              0x00F0, 0x00F1};
        for (int id = 0; id <= 0x15A; ++id)
        {
            if (std::find(std::begin(not_ab), std::end(not_ab), id) == std::end(not_ab))
            {
                out.insert(id);
            }
        }
        return out;
    }();
    return ids;
}

// (CB13) Cutscenes of tiers C and D that must run: the combat design's cutscene-tied pieces (§7
// CB13), the dojo's (CSA_0031 and CSA_0032's retypes, CSA_0033), the sword's effect tiles (CSA_00E3,
// CSA_0153), Zak's carry (CSA_00F5), the rescue's (CSA_0000, CSA_001D) and CSA_0063's collapse
// loop (CSA_0057, CSA_008C and CSA_00F6 are tier A/B's); the wholesaler's welcome and farewell or
// steal (CSA_00F0, CSA_00F1: Behaviour602's) and the chicken toss's respawn (CSA_0157)
const std::set<int>& MustRun()
{
    static const std::set<int> ids = {0x0000, 0x001D, 0x0031, 0x0032, 0x0033, 0x0063, 0x00E3, 0x00F0, 0x00F1, 0x00F5, 0x0153, 0x0157};
    return ids;
}

struct Call
{
    int frame = 0;
    std::string name;
    uint32_t arg = 0;
    bool operator==(const Call&) const = default;
};
std::string Text(const Call& c)
{
    char buffer[160];
    std::snprintf(buffer, sizeof(buffer), "%d:%s(%X)", c.frame, c.name.c_str(), c.arg);
    return buffer;
}

// (Composed) A DisplayText's record: its string is the call's argument; the name has the text items,
// the number and the voice it prints with (read: RAM)
std::string TextCall(const std::function<uint32_t(uint32_t, int)>& read)
{
    const uint32_t items = Symbol("g_CurrentTextItem");
    char buffer[96];
    std::snprintf(buffer, sizeof(buffer), "text[%X,%X,%X,%X #%u v%X]", read(items, 2), read(items + 2, 2), read(items + 4, 2), read(items + 6, 2),
                  read(Symbol("g_PrintNumericDwordValue"), 4), read(Symbol("g_TalkSoundEffect"), 1));
    return buffer;
}

// The stubbed routines: name, the frames they count, whether d0's low byte is their argument
struct Stub
{
    const char* name;
    int frames;
    bool arg;
};
constexpr Stub STUBS[] = {
    {"LoadSprites", 0, false}, {"EnableDMAQueueProcessing", 0, false}, {"EnableVRAMCopyQueueProcessing", 0, false},
    {"QueueScrollUpdates", 0, false}, {"RestoreBGM", 0, false}, {"FadeOutToDarkness", 2, false}, {"FadeToWhite", 2, false},
    {"FadeToBlack", 2, false}, {"FadeFromWhite", 2, false}, {"FadeInFromDarkness", 2, false}, {"DoVisualEffect", 1, true},
    {"WarpPadFx", 1, false}, {"ClearTextbox", 1, false}, {"SetUpTextbox", 1, false}, {"SetUpTextDisplay", 1, false},
    {"LoadPlayerPalette", 0, false}, {"UpdateEquipPal", 0, false}, {"CopyBasePaletteToActivePalette", 0, false},
    {"InitFadeToBlackParams", 0, false}, {"DarkenPalette", 0, false}, {"MarkHUDForUpdate", 0, false}, {"RefreshHUD", 0, false},
    {"RefreshCurrentHealthHUD", 0, false}, {"UpdateEkeEkeHUD", 0, false}, {"QueueFullHUDTilemapDMA", 0, false},
    {"DoTileSwap", 0, true}, {"CheckForDoorNW", 0, false}, {"LookupWarpDestination", 0, false}, {"LoadRoom_0", 3, true},
    {"InitRoomDisplay", 1, false}, {"InitRoomDisplayAndFadeIn", 2, false}, {"StartGame", 1, false},
    {"QueueFullPaletteDMA", 0, false}, {"QueuePartialHUDTilemapDMA", 0, false}, {"QueueVSRAMUpdate", 0, false},
    {"LoadMagicSwordEffect", 0, false}, {"LoadMagicSwordGfx", 0, false}, {"GetSpritePalette", 0, false}, {"MaskVDPReg", 0, false},
    {"DisplayIslandMap", 1, true}, {"DisplayLithograph", 1, false}, {"PlayEndCredits", 1, false}, {"EndGame", 1, false},
    {"RunShopWelcome", 0, false}, {"RunShopSteal", 0, false}, {"RunShopFarewell", 0, false}, {"RunEnemyAI_B", 0, false},
    {"PlayCutsceneScript", 0, false},
};

class Machine : public m68k::Bus
{
public:
    Machine(const std::vector<uint8_t>& rom_in, m68k::Program& program_in, std::vector<uint8_t>& ram_in) : rom(rom_in), program(program_in), ram(ram_in) {}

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
        if (composed && address == Z80_READY)
        {
            return Z80Ready() ? 1 : 0;
        }
        return address < rom.size() ? rom[address] : 0;
    }
    // (Composed) The sound driver's ready byte (WaitUntilZ80Ready's, the engine's MusicReady): ready
    // at every ready_every'th read
    bool Z80Ready() const { return ++z80_reads % ready_every == 0; }
    uint16_t Word(uint32_t address) const { return static_cast<uint16_t>(Byte(address) << 8 | Byte(address + 1)); }

    // Where a routine's code is: through its j_ thunk (jmp abs.l / jmp d16(pc))
    uint32_t Resolve(uint32_t address) const
    {
        if (Word(address) == 0x4EF9)
        {
            return (static_cast<uint32_t>(Word(address + 2)) << 16 | Word(address + 4)) & 0xFFFFFF;
        }
        if (Word(address) == 0x4EFA)
        {
            return address + 2 + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(Word(address + 2))));
        }
        if (Word(address) == 0x6000)
        {
            return address + 2 + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(Word(address + 2))));
        }
        return address;
    }
    void AddStub(uint32_t address, const Stub& stub) { stubs[Resolve(address)] = stub; }

    // One frame waited
    void Frame()
    {
        ++frame;
        if (vblank)
        {
            VBlank();
        }
    }
    // The VBlank side of a frame: WaitUntilVBlank's UpdateFridayAnimation, then the interrupt's
    // g_RNG + 1
    void VBlank()
    {
        if (friday_update)
        {
            StepFriday();
        }
        const uint32_t rng = Symbol("g_RNG");
        Write(rng, 2, (Read(rng, 2) + 1) & 0xFFFF);
    }
    // UpdateFridayAnimation on the RAM: what it calls outside its own code (LoadSpriteTilesQueued,
    // EnableDMAQueueProcessing) returns at once, trap #0 is passed over (tests/friday has its sounds)
    void StepFriday()
    {
        m68k::Cpu cpu(program, *this);
        cpu.a[7] = 0xFFFC00 - 4;
        Write(cpu.a[7], 4, CALL_RETURN);
        cpu.pc = friday_update;
        for (long n = 0; cpu.pc != CALL_RETURN; ++n)
        {
            if (n == MAX_STEPS)
            {
                throw m68k::Error(cpu.pc, "Friday runs on");
            }
            if (cpu.pc < friday_update || cpu.pc >= friday_end)
            {
                cpu.pc = cpu.Pop(4);
                continue;
            }
            if (Word(cpu.pc) == 0x4E40)
            {
                cpu.pc += 4;
                continue;
            }
            cpu.Step();
        }
    }
    uint32_t friday_update = 0, friday_end = 0;

    // Runs from cpu.pc until it reaches one of the ends; false if it couldn't (skipped)
    bool Run(m68k::Cpu& cpu, std::initializer_list<uint32_t> ends)
    {
        const auto rts = [&] { cpu.pc = cpu.Pop(4); };
        const uint32_t load_ram = Symbol("g_YesNoPromptResult");
        for (long n = 0;; ++n)
        {
            if (in_dialogue && cpu.pc == dialogue_return && cpu.a[7] == dialogue_sp + 4)
            {
                in_dialogue = false; // LoadCutsceneDialogue returned
            }
            if (std::find(ends.begin(), ends.end(), cpu.pc) != ends.end())
            {
                return true;
            }
            if (n == MAX_STEPS || frame > MAX_FRAMES)
            {
                throw m68k::Error(cpu.pc, "runs on");
            }
            if (cpu.pc == wait_vblank || cpu.pc == flush)
            {
                Frame();
                rts();
                continue;
            }
            if (cpu.pc == dialogue && composed)
            {
                // (Composed) The dialogue's own code runs: its call recorded as the stub's
                calls.push_back({frame, "dialogue", cpu.d[0] & 0xFFFF});
                in_dialogue = true;
                dialogue_sp = cpu.a[7];
                dialogue_return = Read(cpu.a[7], 4);
                cpu.Step();
                continue;
            }
            if (composed && TextStub(cpu))
            {
                continue;
            }
            if (cpu.pc == dialogue)
            {
                calls.push_back({frame, "dialogue", cpu.d[0] & 0xFFFF});
                for (int k = 0; k < 1 + box_frames; ++k)
                {
                    Frame();
                }
                Write(load_ram, 1, yes ? 0xFF : 0x00);
                rts();
                continue;
            }
            const auto stub = stubs.find(cpu.pc);
            if (stub != stubs.end())
            {
                uint32_t arg = stub->second.arg ? (cpu.d[0] & 0xFF) : 0;
                if (std::string(stub->second.name) == "CheckForDoorNW")
                {
                    arg = Read(Symbol("Player_X") + Symbol("HeightmapOffset"), 2);
                }
                if (!in_dialogue) // (The dialogue's HUD calls are the session's own state diff's: not the engine's runner's)
                {
                    calls.push_back({frame, stub->second.name, arg});
                }
                for (int k = 0; k < stub->second.frames; ++k)
                {
                    Frame();
                }
                rts();
                continue;
            }
            if (Word(cpu.pc) == 0x4E40) // trap #0; dc.w sound
            {
                // (In the dialogue, as dialogue_oracle and the engine's ScriptWorld::Sound have it: d0's byte)
                const uint16_t sound = Word(cpu.pc + 2);
                const uint32_t from_d0 = (in_dialogue ? 0 : 0x10000u) | (cpu.d[0] & 0xFF);
                calls.push_back({frame, "sound", sound == load_from_d0 ? from_d0 : sound});
                cpu.pc += 4;
                continue;
            }
            cpu.Step();
        }
    }

    // (Composed) The textbox's routines, the dialogue's and the CSA's own (j_ClearTextbox,
    // SetUpTextbox, SetUpTextDisplay), stubbed as dialogue_oracle stubs the dialogue's
    // (DialogueCode.h's frames) on g_TextboxState's up bit, and recorded: true if pc is one
    bool TextStub(m68k::Cpu& cpu)
    {
        const uint32_t pc = cpu.pc;
        const uint32_t state = Symbol("g_TextboxState");
        const bool up = (Read(state, 1) & 1) != 0;
        const auto set_up = [&](bool u) { Write(state, 1, u ? (Read(state, 1) | 1u) : (Read(state, 1) & ~1u)); };
        int frames = 0;
        if (pc == text.display_text)
        {
            calls.push_back({frame, TextCall([this](uint32_t a, int size) { return Read(a, size); }), cpu.d[0] & 0xFFFF});
            frames = (up ? 0 : dialogue_code::LOAD_TEXTBOX_FRAMES) + dialogue_code::DISPLAY_FRAMES;
            set_up(true);
        }
        else if (pc == text.open_textbox)
        {
            calls.push_back({frame, "open", 0});
            frames = dialogue_code::OPEN_FRAMES;
        }
        else if (pc == text.clear_textbox)
        {
            calls.push_back({frame, "clear", up ? 1u : 0u});
            if (up)
            {
                frames = dialogue_code::CLEAR_FRAMES;
                set_up(false);
            }
        }
        else if (pc == text.yes_no)
        {
            const bool yes = Answer(pattern, asked++);
            calls.push_back({frame, "prompt", yes ? 1u : 0u});
            frames = dialogue_code::PROMPT_FRAMES;
            cpu.sr = static_cast<uint16_t>(yes ? (cpu.sr | m68k::CCR_C) : (cpu.sr & ~m68k::CCR_C));
        }
        else if (pc == set_up_textbox)
        {
            calls.push_back({frame, "SetUpTextbox", 0});
            frames = dialogue_code::SET_UP_TEXTBOX_FRAMES;
        }
        else if (pc == set_up_text_display)
        {
            calls.push_back({frame, "SetUpTextDisplay", 0});
            frames = dialogue_code::SET_UP_TEXT_DISPLAY_FRAMES;
        }
        else if (pc != text.update_ekeeke && !(in_dialogue && pc == gold_hud))
        {
            // (The dialogue's HUD routines do nothing, as in dialogue_oracle: UpdateEkeEke, and
            // AddGold's and RemoveGold's RefreshGoldHUD; the session draws the HUD from its state)
            return false;
        }
        for (int k = 0; k < frames; ++k)
        {
            Frame();
        }
        cpu.pc = cpu.Pop(4);
        return true;
    }

    // A jsr to a routine (the runner's events), the registers as given
    m68k::Cpu CallRoutine(uint32_t entry, const std::map<int, uint32_t>& regs)
    {
        m68k::Cpu cpu(program, *this);
        for (const auto& [r, v] : regs)
        {
            if (r < 8)
            {
                cpu.d[static_cast<std::size_t>(r)] = v;
            }
            else
            {
                cpu.a[static_cast<std::size_t>(r - 8)] = v;
            }
        }
        cpu.a[7] = 0xFFFE00 - 4;
        Write(cpu.a[7], 4, CALL_RETURN);
        cpu.pc = entry;
        Run(cpu, {CALL_RETURN});
        return cpu;
    }

    const std::vector<uint8_t>& rom;
    m68k::Program& program;
    std::vector<uint8_t>& ram;
    std::map<uint32_t, Stub> stubs;
    uint32_t wait_vblank = 0, flush = 0, dialogue = 0;
    uint16_t load_from_d0 = 0;
    int frame = 0;
    bool vblank = true;
    bool yes = false;
    int box_frames = 1;
    std::vector<Call> calls;
    // (Composed) LoadCutsceneDialogue runs the game's PlayCutsceneScript, its textbox, prompt and
    // HUD routines stubbed (TextStub), the prompts answered by the pattern; the sound driver's ready
    // byte read
    bool composed = false;
    dialogue_code::Code text;
    uint32_t set_up_textbox = 0, set_up_text_display = 0;
    uint32_t gold_hud = 0; // RefreshGoldHUD
    int pattern = 0;
    int asked = 0;
    int ready_every = 1;
    mutable int z80_reads = 0;
    bool in_dialogue = false;
    uint32_t dialogue_sp = 0, dialogue_return = 0;
};

// The engine's side: the runner's events, done as the templates have them
class OracleWorld : public RamWorld
{
public:
    explicit OracleWorld(const std::map<std::string, uint32_t>& routines_in) : routines(routines_in)
    {
        on_event = [this](std::string_view name, const cutscene::Value& v) { return Do(std::string(name), v); };
    }
    // ((CB13) retype_enemy and sword_effect_tiles run: CSA_0031/0032's pieces, CSA_00E3/0153's; (xf
    // stage 3) swap_appearance: CSA_0009/000A/000C's)
    // (shop_event runs: its three RunShop routines are stubs on both sides)
    std::set<std::string> refused = {"intro_text", "island_map", "lithograph", "ending", "credits", "end_game"};
    // (CB13) The set, for _fahlApplySprite's sound (CSA_0031's piece reads it; CSA_0032 calls it too)
    const Cs::CutsceneSet* set = nullptr;
    bool Supports(std::string_view event) const override { return !refused.count(std::string(event)); }
    int runner_frame = 0;
    int scan_ends = 0; // (CSA_0157) The respawns that ended their scan (the caller's box over the player's)

private:
    uint32_t R(const std::string& name) const
    {
        const auto it = routines.find(name);
        if (it == routines.end())
        {
            throw std::runtime_error("no routine " + name);
        }
        return it->second;
    }
    void Jsr(const std::string& name, const std::map<int, uint32_t>& regs = {}, uint32_t offset = 0)
    {
        last.emplace(m->CallRoutine(R(name) + offset, regs));
    }
    uint32_t EntityBase(const cutscene::Value& who)
    {
        if (who.IsStr() && who.text == "self")
        {
            return self;
        }
        if (who.IsStr() && who.text == "player")
        {
            return Symbol("Player_X");
        }
        const cutscene::Value* slot = who.IsMap() ? who.Find("slot") : nullptr;
        const int64_t n = slot ? slot->number : who.number;
        return Symbol("Sprite1_X") + 0x80u * static_cast<uint32_t>(n);
    }
    static const cutscene::Value* Key(const cutscene::Value& v, const char* key) { return v.IsMap() ? v.Find(key) : nullptr; }
    static bool Is(const cutscene::Value& v, const char* word) { return v.IsStr() && v.text == word; }

    cutscene::EventResult Do(const std::string& name, const cutscene::Value& v)
    {
        m->frame = runner_frame;
        m->vblank = false; // The runner's frames do the VBlank side
        uint32_t value = 0;
        const uint32_t player = Symbol("Player_X");
        const auto field = [&](uint32_t base, const char* f) { return base + Symbol(f); };
        if (name == "sound")
        {
            m->calls.push_back({m->frame, "sound", static_cast<uint32_t>(v.number)});
        }
        else if (name == "restart_bgm")
        {
            Jsr("_restartBGM");
        }
        else if (name == "restore_bgm")
        {
            Jsr("j_RestoreBGM");
        }
        else if (name == "redraw")
        {
            if (Is(v, "dma"))
            {
                Jsr("j_EnableDMAQueueProcessing");
            }
            else
            {
                Jsr("j_LoadSprites");
                if (Is(v, "full"))
                {
                    Jsr("j_QueueScrollUpdates");
                    Jsr("j_EnableVRAMCopyQueueProcessing");
                    Jsr("j_EnableDMAQueueProcessing");
                }
            }
        }
        else if (name == "refresh")
        {
            if (Is(v, "idle_pose"))
            {
                Jsr("j_SetPlayerIdlePose", {{8, player}});
            }
            else if (Is(v, "pose_target"))
            {
                Write(field(player, "AnimCtrl"), 1, Read(field(player, "AnimCtrl"), 1) | 0x80);
            }
            else if (const auto* who = Key(v, "idle_frame"))
            {
                Jsr("ForceIdleFrame", {{8, EntityBase(*who)}});
            }
            else
            {
                throw std::runtime_error("refresh " + Cs::FlowText(v));
            }
        }
        else if (name == "rotate")
        {
            const cutscene::Value& target = *Key(v, "target");
            const cutscene::Value& facing = *Key(v, "facing");
            const uint32_t a1 = EntityBase(target);
            uint32_t d1 = 0;
            if (Is(facing, "current"))
            {
                d1 = Read(a1 + Symbol("RotationAndSize"), 1);
            }
            else if (facing.IsStr())
            {
                Write(a1 + Symbol("RotationAndSize"), 1, Read(a1 + Symbol("RotationAndSize"), 1) & 0x3F);
                d1 = 0;
            }
            else
            {
                d1 = static_cast<uint32_t>(facing.number);
            }
            Jsr("SetSpriteRotationAnimFlags", {{1, d1}, {9, a1}, {13, self}});
        }
        else if (name == "hud")
        {
            if (Is(v, "mark")) Jsr("MarkHUDForUpdate");
            else if (Is(v, "refresh")) Jsr("RefreshHUD");
            else if (Is(v, "health")) Jsr("RefreshCurrentHealthHUD");
            else if (Is(v, "ekeeke")) Jsr("j_UpdateEkeEkeHUD");
            else if (const auto* fill = Key(v, "fill"))
            {
                const uint32_t row = Symbol("g_HUD_Row1");
                const int64_t words = Key(v, "words")->number;
                for (int64_t k = 0; k < words; ++k)
                {
                    Write(row + 2u * static_cast<uint32_t>(k), 2, static_cast<uint32_t>(fill->number));
                }
                Jsr("j_QueueFullHUDTilemapDMA");
            }
        }
        else if (name == "gold")
        {
            const auto* add = Key(v, "add");
            Jsr(add ? "AddGold" : "RemoveGold", {{0, static_cast<uint32_t>((add ? add : Key(v, "remove"))->number)}, {13, self}});
        }
        else if (name == "health")
        {
            const auto* add = Key(v, "add");
            Jsr(add ? "AddHealth" : "RemoveHealth", {{0, static_cast<uint32_t>((add ? add : Key(v, "remove"))->number)}, {13, player}});
        }
        else if (name == "take_item")
        {
            Jsr("j_CheckAndConsumeItem", {{0, static_cast<uint32_t>(v.number)}, {13, self}});
        }
        else if (name == "hide")
        {
            for (const auto& who : v.items)
            {
                Jsr("j_HideSprite", {{13, EntityBase(who)}});
            }
        }
        else if (name == "tile_swap")
        {
            Jsr("j_DoTileSwap", {{0, static_cast<uint32_t>((v.number + 1) * 8)}});
        }
        else if (name == "open_door")
        {
            const auto& cell = Key(v, "cell")->items;
            const uint32_t at = field(player, "HeightmapOffset");
            const uint32_t old = Read(at, 2);
            Write(at, 2, (Symbol("g_HeightMap") + static_cast<uint32_t>(cell[1].number) * 0x94 + static_cast<uint32_t>(cell[0].number) * 2) & 0xFFFF);
            Jsr("j_CheckForDoorNW");
            Write(at, 2, old);
        }
        else if (name == "fade")
        {
            const auto* out = Key(v, "out");
            const auto* in = Key(v, "in");
            if (out) Jsr(Is(*out, "white") ? "j_FadeToWhite" : Is(*out, "black") ? "j_FadeToBlack" : "j_FadeOutToDarkness");
            else Jsr(Is(*in, "white") ? "j_FadeFromWhite" : "j_FadeInFromDarkness");
        }
        else if (name == "darken")
        {
            if (Is(v, "prepare")) Jsr("j_InitFadeToBlackParams");
            else Jsr("_fadeSteps", {{6, static_cast<uint32_t>(Key(v, "steps")->number - 1)}});
        }
        else if (name == "palette")
        {
            if (Is(v, "player")) Jsr("j_LoadPlayerPalette");
            if (Is(v, "equipment")) Jsr("j_UpdateEquipPal");
            Jsr("j_CopyBasePaletteToActivePalette");
        }
        else if (name == "visual_effect")
        {
            if (Is(v, "warp_pad")) Jsr("j_WarpPadFx");
            else Jsr("j_DoVisualEffect", {{0, static_cast<uint32_t>(v.number)}});
        }
        else if (name == "textbox" && text)
        {
            // (Composed) The dialogue's box: its frames, taken in the event (no input: the same as polled)
            if (Is(v, "clear"))
            {
                text->ClearTextbox();
            }
            else if (Is(v, "open"))
            {
                text->SetUpTextbox();
            }
            else
            {
                text->SetUpTextDisplay();
            }
            while (text->Step({}))
            {
                ++m->frame;
            }
        }
        else if (name == "textbox")
        {
            Jsr(Is(v, "clear") ? "j_ClearTextbox" : Is(v, "open") ? "j_SetUpTextbox" : "j_SetUpTextDisplay");
        }
        else if (name == "load_room")
        {
            const cutscene::Value& display = *Key(v, "display");
            const auto* lookup = Key(v, "lookup_warp");
            const bool look = !lookup || lookup->number != 0;
            if (Is(display, "fade_in") && Key(v, "bell"))
            {
                if (const auto* reload = Key(v, "reload_graphics"); reload && reload->number)
                {
                    for (const char* g : {"g_PriBlockset", "g_SecBlockset", "g_CurrentTileset", "g_CurPalIdx"})
                    {
                        Write(Symbol(g), 1, 0xFF);
                    }
                }
                Jsr("j_WarpToRoomNoFade");
            }
            else
            {
                if (look) Jsr("j_LookupWarpDestination");
                Jsr("j_LoadRoom_0", {{0, 0}});
                Jsr(Is(display, "start_game") ? "j_StartGame" : Is(display, "fade_in") ? "j_InitRoomDisplayAndFadeIn" : "j_InitRoomDisplay");
            }
        }
        else if (name == "heightmap")
        {
            const uint32_t k = static_cast<uint32_t>(Key(v, "or")->number);
            for (int64_t row = 0; row < Key(v, "rows")->number; ++row)
            {
                for (const auto& column : Key(v, "columns")->items)
                {
                    // (CB12B) each column's first cell [x, y] of g_HeightMap's (74 words a row)
                    const uint32_t first = Symbol("g_HeightMap") + 0x94u * static_cast<uint32_t>(column.items.at(1).number) +
                                           2u * static_cast<uint32_t>(column.items.at(0).number);
                    const uint32_t at = 0xFF0000u | ((first + 0x94u * static_cast<uint32_t>(row)) & 0xFFFF);
                    Write(at, 2, Read(at, 2) | k);
                }
            }
        }
        else if (name == "motion_program")
        {
            // CSA_00B2's piece: the pair's hitboxes moved, then each [routine, count] of the program
            // run count + 1 times (the routine, ZakFlapWings, LoadSprites, a frame), to a negative count
            const uint32_t base = EntityBase(*Key(v, "pair"));
            const uint32_t h = static_cast<uint32_t>(Key(v, "hitbox_offset")->number);
            for (uint32_t e : {base, base + 0x80u})
            {
                for (const char* f : {"HitBoxXStart", "HitBoxXEnd", "HitBoxYStart", "HitBoxYEnd"})
                {
                    Write(e + Symbol(f), 2, (Read(e + Symbol(f), 2) + h) & 0xFFFF);
                }
            }
            for (const auto& pair : Key(v, "program")->items)
            {
                const uint32_t routine = static_cast<uint32_t>(pair.items.at(0).number) & 0xFF;
                const uint32_t count = static_cast<uint32_t>(pair.items.at(1).number) & 0xFF;
                if (count & 0x80)
                {
                    break;
                }
                for (uint32_t k = 0; k <= count; ++k)
                {
                    const uint32_t d0 = static_cast<uint32_t>(static_cast<int16_t>(static_cast<int8_t>(routine * 2)));
                    Jsr("j_CSA_00B2_ZakOnlyFlyUp", {{0, d0}, {7, count - k}, {13, self}}, d0 & 0xFFFF);
                    Jsr("ZakFlapWings", {{13, self}});
                    Jsr("j_LoadSprites");
                    Jsr("j_FlushDMACopyQueue");
                }
            }
        }
        else if (name == "retype_enemy")
        {
            // (CB13) CSA_0031's piece (by_wins: the counter byte's entry of the list) and CSA_0032's head
            // (to): Sprite1 retyped, as the templates have them; the game's lookups run on the second core
            const uint32_t a1 = Symbol("Sprite1_X") + 0x80u * static_cast<uint32_t>(Key(v, "slot")->number);
            const auto bits = [&](const char* f, uint32_t set_bits, uint32_t clear_bits) {
                Write(a1 + Symbol(f), 1, (Read(a1 + Symbol(f), 1) & ~clear_bits & 0xFF) | set_bits);
            };
            const uint32_t hostile = 1u << Symbol("IF_HOSTILE");
            const cutscene::Value* wins = Key(v, "by_wins");
            uint32_t type = 0;
            if (wins)
            {
                Write(a1 + Symbol("Speed"), 1, static_cast<uint32_t>(Key(v, "speed")->number));
                bits("InteractFlags", hostile, 0);
                bits("InitInteractFlags", hostile, 0);
                bits("InteractFlags", 0, 1u << Symbol("IF_TALKABLE"));
                const uint32_t n = ReadFlagByte(static_cast<int>(wins->number / 8));
                const auto& list = Key(v, "enemies")->items;
                if (n >= list.size())
                {
                    throw std::runtime_error("retype_enemy: the win count past the list");
                }
                type = static_cast<uint32_t>(list[n].number) & 0xFF;
            }
            else
            {
                Write(a1 + Symbol("BehavParam"), 2, 0);
                bits("InteractFlags", 0, hostile);
                bits("InitInteractFlags", 0, hostile);
                type = static_cast<uint32_t>(Key(v, "to")->number) & 0xFF;
            }
            Write(a1 + Symbol("SpriteType"), 1, type);
            Jsr("LookupSpriteGfxIndex", {{0, type}, {9, a1}, {13, self}});
            uint32_t d0 = Read(a1 + Symbol("SpriteGraphic"), 1);
            if (wins)
            {
                Jsr("GetEnemyStats", {{0, d0}, {9, a1}, {13, self}});
                d0 = last->d[0]; // (GetSpriteDims takes what GetEnemyStats left in d0)
            }
            // _fahlApplySprite
            Jsr("GetSpriteDims", {{0, d0}, {9, a1}, {13, self}});
            Jsr("LookupSpriteAnimFlags", {{9, a1}, {13, self}});
            Jsr("SetSpriteRotationAnimFlags", {{1, Read(a1 + Symbol("RotationAndSize"), 1)}, {9, a1}, {13, self}});
            Jsr("j_GetSpritePalette", {{0, type}, {8, a1}, {9, a1}, {13, self}});
            const cutscene::Value* sound = Key(v, "sound");
            for (std::size_t k = 0; !sound && set && k < set->cutscenes.size(); ++k)
            {
                const cutscene::Value& body = set->cutscenes[k].body;
                if (body.IsList() && !body.items.empty() && body.items[0].Op() == "retype_enemy")
                {
                    sound = Key(body.items[0].fields[0].second, "sound");
                }
            }
            if (!sound)
            {
                throw std::runtime_error("retype_enemy: no _fahlApplySprite sound");
            }
            m->calls.push_back({m->frame, "sound", static_cast<uint32_t>(sound->number)});
            Jsr("j_CopyBasePaletteToActivePalette");
            const uint32_t layout = Symbol("Sprite1_X") + Symbol("RenderFlags");
            Write(layout, 1, Read(layout, 1) | (1u << Symbol("RF_LAYOUT_DIRTY")));
            Jsr("j_LoadSprites");
            if (const auto* ai = Key(v, "run_ai"); ai && ai->number)
            {
                Jsr("j_RunEnemyAI_B", {{13, self}});
            }
        }
        else if (name == "sword_effect_tiles")
        {
            // (CB13) CSA_00E3's and CSA_0153's: LoadMagicSwordEffect into $F180 (and $9880), the
            // colours 13-14 of a line's base and active palettes (the CRAM's own writes aren't RAM)
            const uint32_t line = static_cast<uint32_t>(Key(v, "palette")->number);
            const auto& colours = Key(v, "colours")->items;
            Jsr("j_LoadMagicSwordEffect", {{0, 1}, {10, 0xF180}});
            for (std::size_t k = 0; k < 2; ++k)
            {
                for (const char* p : {"Base", "Active"})
                {
                    Write(Symbol("g_Pal" + std::to_string(line) + p) + 0x1Au + 2u * static_cast<uint32_t>(k), 2,
                          static_cast<uint32_t>(colours.at(k).number));
                }
            }
            if (const auto* second = Key(v, "second_copy"); second && second->number)
            {
                Jsr("j_LoadMagicSwordEffect", {{0, 1}, {10, 0x9880}});
            }
        }
        else if (name == "swap_appearance")
        {
            // (xf stage 3) CSA_0009's, CSA_000A's and CSA_000C's piece, as the templates have it: d0
            // and d1 bytes (move.b #n; or (a5 - Player_X) >> 7 - 1, then addi.b #k), then
            // SwapSpriteAppearance on the second core (RAM alone: the piece buffers, the struct words)
            const uint32_t own = ((self - player) >> 7) - 1;
            const auto slot = [&](const cutscene::Value& item) -> uint32_t {
                if (item.IsInt())
                {
                    return static_cast<uint32_t>(item.number) & 0xFF;
                }
                if (Is(item, "self"))
                {
                    return own & 0xFF;
                }
                return (own + static_cast<uint32_t>(Key(item, "self_plus")->number)) & 0xFF;
            };
            Jsr("SwapSpriteAppearance", {{0, slot(v.items.at(0))}, {1, slot(v.items.at(1))}, {13, self}});
        }
        else if (name == "room_transition")
        {
            const uint32_t room = Symbol("g_CurrentRoom");
            Jsr("j_CheckForRoomTransition", {{0, Read(room, 2)}});
            Write(room, 2, last->d[0] & 0xFFFF);
        }
        else if (name == "playback")
        {
            Jsr("PlaybackInput", {{0, static_cast<uint32_t>(Key(v, "start")->number)}, {13, self}});
        }
        else if (name == "playback_word")
        {
            Write(Symbol("g_ControllerPlayback"), 2, static_cast<uint32_t>(v.number));
        }
        else if (name == "ground_from_heightmap")
        {
            const uint32_t at = 0xFF0000u | Read(field(player, "HeightmapOffset"), 2);
            Write(field(player, "GroundHeight"), 2, m->Read(at, 2));
        }
        else if (name == "handover" || name == "skip_records")
        {
            const uint32_t to = Symbol("Sprite1_X") + 0x80u * static_cast<uint32_t>(Key(v, name == "handover" ? "to" : "slot")->number);
            const uint32_t lut = Symbol("BehaviourLUTPtr");
            uint32_t ptr = 0;
            if (name == "handover")
            {
                ptr = Read(self + lut, 4) + static_cast<uint32_t>(Key(v, "at")->number);
                if (const auto* skip = Key(v, "caller_skip"))
                {
                    Write(self + lut, 4, Read(self + lut, 4) + static_cast<uint32_t>(skip->number));
                }
            }
            else
            {
                ptr = Read(to + lut, 4) + static_cast<uint32_t>(Key(v, "bytes")->number);
            }
            Write(to + lut, 4, ptr);
            Write(to + Symbol("BehavCmd"), 1, m->Byte(ptr));
            Write(to + Symbol("BehavParam"), 1, m->Byte(ptr + 1));
        }
        else if (name == "set_behaviour")
        {
            const uint32_t to = Symbol("Sprite1_X") + 0x80u * static_cast<uint32_t>(Key(v, "slot")->number);
            Write(to + Symbol("BehaviourLUTIndex"), 2, static_cast<uint32_t>(Key(v, "behaviour")->number));
            Jsr("j_LoadSpriteBehaviour", {{13, to}});
        }
        else if (name == "shop_event")
        {
            // The CSA's tail jmp: RunShopDialogue's routine for the event (stubbed: its call recorded)
            Jsr(Is(v, "welcome") ? "j_RunShopWelcome" : Is(v, "steal") ? "j_RunShopSteal" : "j_RunShopFarewell", {{13, self}});
        }
        else if (name == "respawn")
        {
            const uint32_t a1 = EntityBase(v);
            Write(a1 + Symbol("X"), 2, Read(a1 + Symbol("InitX"), 2));
            Write(a1 + Symbol("SubX"), 2, Read(a1 + Symbol("InitSubX"), 2));
            Write(a1 + Symbol("RotationAndSize"), 2, Read(a1 + Symbol("InitRotAndSize"), 2));
            Write(a1 + Symbol("Z"), 2, Read(a1 + Symbol("InitZ"), 2));
            Jsr("j_CalcSpriteHitbox", {{9, a1}, {13, self}});
            const m68k::Cpu after = *last;
            Jsr("j_ValidateSpritePosition", {{9, a1}, {13, self}, {0, after.d[0]}, {1, after.d[1]}, {8, after.a[0]}});
            // (CSA_0157's loop counter is what the routine leaves in d7: 0, after a collision with
            // the player alone, ends its scan at this slot's dbf)
            value = !last->Flag(m68k::CCR_C) ? 1 : (last->d[7] & 0xFFFF) == 0 ? 2 : 0;
            scan_ends += value == 2;
        }
        else if (name == "random")
        {
            Jsr("j_GenerateRandomNumber", {{6, static_cast<uint32_t>(v.number)}});
            value = last->d[7];
        }
        else
        {
            throw std::runtime_error("the oracle's world has no " + name);
        }
        const int frames = m->frame - runner_frame;
        m->vblank = true;
        return cutscene::EventResult{frames, value};
    }

    const std::map<std::string, uint32_t>& routines;
    std::optional<m68k::Cpu> last;

public:
    Machine* m = nullptr;
    dialogue::ScriptText* text = nullptr; // (Composed) The dialogue's box, the textbox steps' too
};

// The dialogue recorded where LoadCutsceneDialogue is called (the frame before the runner's Begin),
// as the game's side records it; then the stub mode's double, or (composed) the scripted dialogue
// with its world synced from RAM before each call and back after (sync)
class RecordingDialogue : public cutscene::CutsceneDialogue
{
public:
    RecordingDialogue(cutscene::CutsceneDialogue& box_in, std::vector<Call>& calls_in, const int& frame_in, std::function<void(bool)> sync_in = {})
        : box(box_in), calls(calls_in), frame(frame_in), sync(std::move(sync_in)) {}
    void Begin(const cutscene::DialogueRequest& r) override
    {
        calls.push_back({frame - 1, "dialogue", r.id});
        Sync(true);
        box.Begin(r);
        Sync(false);
    }
    bool Tick(const Joypad& pad) override
    {
        Sync(true);
        const bool over = box.Tick(pad);
        Sync(false);
        return over;
    }
    cutscene::DialogueResult Result() const override { return box.Result(); }

private:
    void Sync(bool in)
    {
        if (sync)
        {
            sync(in);
        }
    }
    cutscene::CutsceneDialogue& box;
    std::vector<Call>& calls;
    const int& frame;
    std::function<void(bool)> sync;
};

// (Composed) What the engine's dialogue side needs of a release: its archive's dialogue data and
// the rest the session's world reads from it
struct Release
{
    std::shared_ptr<const AssetSource> assets;
    dialogue::GainItemRules gain;
    std::map<uint16_t, std::vector<uint16_t>> room_characters; // By room, the rooms with speakers
    std::vector<uint16_t> rooms;
    dialogue::Capabilities capabilities;
    uint8_t MaxQuantity(uint16_t item) const
    {
        const auto& types = assets->GetEntityTypes();
        const auto t = types.find(static_cast<uint16_t>(assets->GetEntitySpawnRules().first_item_type + item));
        return t != types.end() && t->second.item_properties ? t->second.item_properties->max_quantity : 0;
    }
};

// (Composed) The engine's textbox: dialogue_oracle's stub text (DialogueCode.h's frames) over the
// game's RAM (the text items, the number, the voice, g_TextboxState's up bit), every call recorded
// as the game's side records its stubs (TextStub), the prompts answered by the pattern
class RamText : public dialogue::ScriptText
{
public:
    RamText(RamWorld& world_in, Machine& m_in, int pattern_in) : world(world_in), m(m_in), pattern(pattern_in) {}

    void SetTextItem(unsigned int slot, uint16_t value) override { world.Write(Symbol("g_CurrentTextItem") + 2 * slot, 2, value); }
    void SetNumber(uint32_t value) override { world.Write(Symbol("g_PrintNumericDwordValue"), 4, value); }
    void SetTalkSound(uint8_t value) override { world.Write(Symbol("g_TalkSoundEffect"), 1, value); }
    uint16_t GetTextItem(unsigned int slot) const override { return static_cast<uint16_t>(world.Read(Symbol("g_CurrentTextItem") + 2 * slot, 2)); }
    uint32_t GetNumber() const override { return world.Read(Symbol("g_PrintNumericDwordValue"), 4); }
    uint8_t GetTalkSound() const override { return static_cast<uint8_t>(world.Read(Symbol("g_TalkSoundEffect"), 1)); }
    void OpenTextbox() override
    {
        m.calls.push_back({m.frame, "open", 0});
        pending += dialogue_code::OPEN_FRAMES;
    }
    void ClearTextbox() override
    {
        const bool up = Up();
        m.calls.push_back({m.frame, "clear", up ? 1u : 0u});
        if (up)
        {
            pending += dialogue_code::CLEAR_FRAMES;
            SetUp(false);
        }
    }
    void DisplayText(uint16_t id) override
    {
        m.calls.push_back({m.frame, TextCall([this](uint32_t a, int size) { return world.Read(a, size); }), id});
        pending += (Up() ? 0 : dialogue_code::LOAD_TEXTBOX_FRAMES) + dialogue_code::DISPLAY_FRAMES;
        SetUp(true);
    }
    void Wait(int frames) override { pending += frames; }
    void YesNo() override
    {
        answer = Answer(pattern, asked++);
        m.calls.push_back({m.frame, "prompt", *answer ? 1u : 0u});
        pending += dialogue_code::PROMPT_FRAMES;
    }
    std::optional<bool> TakeAnswer() override
    {
        const std::optional<bool> a = answer;
        answer.reset();
        return a;
    }
    bool Busy() const override { return pending > 0; }
    bool Step(const dialogue::TextPad&) override
    {
        if (pending > 0)
        {
            --pending;
            return true;
        }
        return false;
    }
    void SetUpTextbox() override
    {
        m.calls.push_back({m.frame, "SetUpTextbox", 0});
        pending += dialogue_code::SET_UP_TEXTBOX_FRAMES;
    }
    void SetUpTextDisplay() override
    {
        m.calls.push_back({m.frame, "SetUpTextDisplay", 0});
        pending += dialogue_code::SET_UP_TEXT_DISPLAY_FRAMES;
    }
    void SetNumberNow(uint32_t value) override { SetNumber(value); }
    void ResetTextboxState() override { SetUp(false); }
    void Abort() override
    {
        pending = 0;
        SetUp(false);
        answer.reset();
    }
    std::optional<dialogue::TextPad> LastPad() const override { return std::nullopt; }
    void ForgetPad() override {}

private:
    bool Up() const { return (world.Read(Symbol("g_TextboxState"), 1) & 1) != 0; }
    void SetUp(bool up)
    {
        const uint32_t state = Symbol("g_TextboxState");
        world.Write(state, 1, up ? (world.Read(state, 1) | 1u) : (world.Read(state, 1) & ~1u));
    }
    RamWorld& world;
    Machine& m;
    int pattern;
    int asked = 0;
    int pending = 0;
    std::optional<bool> answer;
};

// (Composed) The engine's ScriptWorld over the game's RAM: the GameState and ScriptRam the runner
// changes are the RAM's, mapped in before each of the dialogue's calls and the changes mapped back
// after (Sync), as the session's GameState is the game's RAM; g_RNG, the room's speakers and the
// sprites read from RAM as the game reads them; the sounds recorded as the game's side records them
class RamScriptWorld : public dialogue::ScriptWorld
{
public:
    static constexpr int FLAG_BYTES = 0x40; // g_Flags (g_Inventory follows)
    static constexpr int ITEMS = 0x40;

    RamScriptWorld(RamWorld& world_in, Machine& m_in, const Release& release_in)
        : world(world_in), m(m_in), release(release_in), state(MakeNewGame(*release_in.assets)) {}

    // in: RAM to the state (and its copy, to see what the dialogue changed); else the changes back
    void Sync(bool in)
    {
        if (in)
        {
            for (int i = 0; i < FLAG_BYTES; ++i)
            {
                state->flags.SetByte(static_cast<std::size_t>(i), static_cast<uint8_t>(world.ReadFlagByte(i)));
            }
            for (uint16_t item = 0; item < ITEMS && item < state->inventory.Count(); ++item)
            {
                state->inventory.SetQuantity(item, Stored(item) - 1);
            }
            state->gold = static_cast<uint16_t>(world.Read(Symbol("g_Gold"), 2));
            state->status = static_cast<uint8_t>(world.Read(Symbol("g_PlayerStatus"), 1));
            state->health = static_cast<uint16_t>(world.Read(Symbol("Player_X") + Symbol("CurrentHealth"), 2));
            state->max_health = static_cast<uint16_t>(world.Read(Symbol("Player_MaxHealth"), 2));
            ram.yes_no = static_cast<uint8_t>(world.Read(Symbol("g_YesNoPromptResult"), 1));
            ram.pending_cutscene = static_cast<uint16_t>(world.Read(Symbol("g_PendingCutsceneAction"), 2));
            ram.shop_item = static_cast<uint8_t>(world.Read(Symbol("g_ShopItemId"), 1));
            ram.no_money = (world.Read(Symbol("g_TextboxState"), 1) & 2) != 0;
            for (uint32_t i = 0; i < 8; ++i)
            {
                ram.progress[i] = static_cast<uint8_t>(world.Read(Symbol("g_GameFlagProgress1") + i, 1));
                ram.progress_floor[i] = static_cast<uint8_t>(world.Read(Symbol("g_GameFlagProgressFloor") + i, 1));
            }
            before = std::make_unique<GameState>(*state);
            return;
        }
        for (int i = 0; i < FLAG_BYTES; ++i)
        {
            if (state->flags.Byte(static_cast<std::size_t>(i)) != before->flags.Byte(static_cast<std::size_t>(i)))
            {
                world.WriteFlagByte(i, state->flags.Byte(static_cast<std::size_t>(i)));
            }
        }
        for (uint16_t item = 0; item < ITEMS && item < state->inventory.Count(); ++item)
        {
            if (state->inventory.Stored(item) != before->inventory.Stored(item))
            {
                const uint32_t at = Symbol("g_Inventory") + item / 2u;
                const uint32_t shift = (item & 1) ? 4 : 0;
                world.Write(at, 1, (world.Read(at, 1) & ~(0xFu << shift)) | ((state->inventory.Stored(item) & 0xFu) << shift));
            }
        }
        const auto put = [&](uint32_t at, int size, uint32_t now, uint32_t was) {
            if (now != was)
            {
                world.Write(at, size, now);
            }
        };
        put(Symbol("g_Gold"), 2, state->gold, before->gold);
        put(Symbol("g_PlayerStatus"), 1, state->status, before->status);
        put(Symbol("Player_X") + Symbol("CurrentHealth"), 2, state->health, before->health);
        put(Symbol("Player_MaxHealth"), 2, state->max_health, before->max_health);
        world.Write(Symbol("g_YesNoPromptResult"), 1, ram.yes_no);
        world.Write(Symbol("g_PendingCutsceneAction"), 2, ram.pending_cutscene);
        world.Write(Symbol("g_ShopItemId"), 1, ram.shop_item);
        const uint32_t box = Symbol("g_TextboxState");
        world.Write(box, 1, ram.no_money ? (world.Read(box, 1) | 2u) : (world.Read(box, 1) & ~2u));
        for (uint32_t i = 0; i < 8; ++i)
        {
            world.Write(Symbol("g_GameFlagProgress1") + i, 1, ram.progress[i]);
            world.Write(Symbol("g_GameFlagProgressFloor") + i, 1, ram.progress_floor[i]);
        }
    }

    GameState& State() override { return *state; }
    dialogue::ScriptRam& Ram() override { return ram; }
    void Sound(uint16_t command) override { m.calls.push_back({m.frame, "sound", command}); }
    uint8_t Bgm() const override { return static_cast<uint8_t>(world.Read(Symbol("g_BGM"), 1)); }
    bool MusicReady() override { return m.Z80Ready(); }
    std::optional<std::vector<uint16_t>> RoomCharacters() override
    {
        const auto it = release.room_characters.find(static_cast<uint16_t>(world.Read(Symbol("g_OriginalRoom"), 2)));
        return it != release.room_characters.end() ? std::optional<std::vector<uint16_t>>(it->second) : std::nullopt;
    }
    std::optional<uint8_t> SpeakerSprite(uint8_t slot) override
    {
        // GetSpeakerSpriteId: the first of the 15 sprites from Sprite1 that is talkable and has the slot
        for (uint32_t k = 0; k < 15; ++k)
        {
            const uint32_t sprite = Symbol("Sprite1_X") + 0x80u * k;
            if ((world.Read(sprite + Symbol("InteractFlags"), 1) >> Symbol("IF_TALKABLE") & 1) &&
                (world.Read(sprite + Symbol("Dialogue"), 1) >> 2) == slot)
            {
                return static_cast<uint8_t>(world.Read(sprite + Symbol("Dialogue"), 2) & 0x3FF & 0xFF);
            }
        }
        return std::nullopt;
    }
    uint8_t SpriteTalkSfx(uint8_t sprite) override
    {
        const auto& types = release.assets->GetEntityTypes();
        const auto t = types.find(sprite);
        return t != types.end() ? t->second.talk_sfx : 0;
    }
    uint8_t SpecialCharacterSfx(uint16_t index) override { return release.assets->GetTalkSoundEffect(static_cast<uint16_t>(1000 + index)); }
    uint16_t Random(uint16_t range) override
    {
        // GenerateRandomNumber on g_RNG as the RAM has it (the VBlank side moves it every frame)
        GameRandom rng(static_cast<uint16_t>(world.Read(Symbol("g_RNG"), 2)));
        const auto value = static_cast<uint16_t>(rng.Next(range));
        world.Write(Symbol("g_RNG"), 2, rng.GetSeed());
        return value;
    }
    uint16_t ItemPrice(uint8_t item) override
    {
        const auto& types = release.assets->GetEntityTypes();
        const auto mask = release.assets->GetActionRules().shop.item_mask;
        const auto t = types.find(static_cast<uint16_t>(release.assets->GetEntitySpawnRules().first_item_type + (item & mask)));
        return t != types.end() && t->second.item_properties ? t->second.item_properties->price : 0;
    }
    // (No stock cutscene dialogue gives the Life Stock: the RAM's compare would show one)
    std::optional<uint16_t> LifeStockSoldFlag() override { return std::nullopt; }
    dialogue::Capabilities GetCapabilities() const override { return release.capabilities; }
    bool StepSetPiece(const dialogue::SetPiece&, int) override { return false; }

private:
    // g_Inventory's nibble for an item (an even id the low one)
    int Stored(uint16_t item) const
    {
        return static_cast<int>(world.Read(Symbol("g_Inventory") + item / 2u, 1) >> ((item & 1) ? 4 : 0) & 0xF);
    }

    RamWorld& world;
    Machine& m;
    const Release& release;
    std::shared_ptr<GameState> state;
    std::unique_ptr<GameState> before;
    dialogue::ScriptRam ram;
};

// UpdateFridayAnimation and the end of the code it runs, by their bytes (as tests/friday finds them)
std::optional<uint32_t> Find(const std::vector<uint8_t>& rom, const std::vector<int>& pattern, uint32_t from = 0)
{
    for (std::size_t a = from; a + pattern.size() <= rom.size(); a += 2)
    {
        bool ok = true;
        for (std::size_t k = 0; k < pattern.size() && ok; ++k)
        {
            ok = pattern[k] < 0 || rom[a + k] == static_cast<uint8_t>(pattern[k]);
        }
        if (ok)
        {
            return static_cast<uint32_t>(a);
        }
    }
    return std::nullopt;
}
std::pair<uint32_t, uint32_t> FindFriday(const std::vector<uint8_t>& rom)
{
    const auto update = Find(rom, {0x48, 0xE7, 0xFF, 0xFE, 0x10, 0x39, 0x00, 0xFF, 0x11, 0x4B, 0x67, 0x00, -1, -1, 0x0C, 0x79, 0x8A, 0x18});
    if (!update)
    {
        throw std::runtime_error("no UpdateFridayAnimation");
    }
    const auto end = Find(rom, {0x33, 0xC1, 0x00, 0xFF, 0x12, 0xEA, 0x4E, 0x75, 0x13, 0xF9, 0x00, 0xFF, 0x11, 0x4D, 0x00, 0xFF, 0x11, 0x4B, 0x60, 0x00}, *update);
    if (!end)
    {
        throw std::runtime_error("no CalcFridayPathDeltas");
    }
    return {*update, *end + 22};
}

// (Composed) What FULL_CASES cases of each cutscene reach at least, in every release (305 dialogues
// and 788 prompts with the checks' seed): fewer, and cutscenes no longer get to their dialogue
constexpr int FULL_CASES = 24;
constexpr std::size_t REACHED_DIALOGUES = 300;
constexpr int REACHED_PROMPTS = 600;
// A cutscene that has to run gets up to this many times the cases until one of them is a case the
// game's own code can run (with few cases, none may be)
constexpr int MORE_TRIES = 16;

struct Totals
{
    int ran = 0, skipped = 0, refused = 0;
    int collapse_ran = 0; // (CB13) The dojo's actions from the collapse
    int scan_ends = 0;    // (CSA_0157) The scans the player's box ended
    std::set<int> refused_ids;
    std::set<int> never_ran; // Every case skipped
    // (Composed) The cases that called LoadCutsceneDialogue, the prompts answered, the dialogues run
    int with_dialogue = 0, prompts = 0;
    std::set<int> dialogue_ids;
};

// (CB13) The dojo's actions from the player's collapse (LoadPlayerSpecialAnimation, at GameLoop's
// :45, playerspecialanim.asm:55-70): CSA_0032 by bsr at the last pose (health 0: the collapse's
// own), then the count set on; CSA_0033 by a tail bra at the end. Neither runs for an entity: a5 is
// what the frame's code before :45 left in it. The game's side runs GameLoop from its jsr
// j_MoveSpritesWithPlatforms (:41) through ProcessPlayerDamage, UpdatePlayerSprite, UpdateFrames and
// LoadPlayerSpecialAnimation to the next jsr (LoadSprites, :46), the collapse's count and the duel's
// flag set; at ProcessDialogueScriptAction its RAM and registers are taken. The check: a5 there is
// the list's end MoveSpritesWithPlatforms stops at (the first slot from Sprite1 whose X byte is
// negative, or past the 15th), as the engine has it; then the runner, from that RAM with that self,
// agrees with the rest of the game's run (the frames, the calls, all of RAM but the stack).
struct Collapse
{
    uint32_t loop_from = 0, loop_to = 0; // GameLoop's jsr j_MoveSpritesWithPlatforms, its jsr LoadSprites
    uint32_t duel_flag_byte = 0;         // TestFlag FLAG_FAHL_DUEL_ACTIVE's g_Flags byte (an address)
    uint8_t duel_flag_bit = 0;
    struct Action
    {
        int id = 0;          // move.b #id,d0
        uint8_t count = 0;   // g_PlayerAnimation's stage (cmpi.b #count) where it runs
        int resume = -1;     // The count it is set to after the call's return (bsr), or none (bra)
    };
    std::vector<Action> actions;
};

std::optional<Collapse> FindCollapse(const std::vector<uint8_t>& rom, const Machine& m)
{
    // LoadPlayerSpecialAnimation's start, as tests/combat/FaintOracle.cpp finds it
    const auto entry = Find(rom, {0x4A, 0x39, 0x00, 0xFF, 0x11, 0x45, 0x67, 0x00, -1, -1, 0x08, 0xF9, 0x00, 0x00, 0x00, 0xFF, 0x54, 0x0C,
                                  0x02, 0x39, 0x00, 0x7F, 0x00, 0xFF, 0x54, 0x0A, 0x10, 0x39, 0x00, 0xFF, 0x54, 0x04});
    if (!entry)
    {
        return std::nullopt;
    }
    Collapse c;
    const auto word = [&](uint32_t at) { return static_cast<uint16_t>(rom[at] << 8 | rom[at + 1]); };
    std::vector<uint8_t> stages; // cmpi.b #n,(g_PlayerAnimation).l
    for (uint32_t at = *entry; at < *entry + 0x200; at += 2)
    {
        if (word(at) == 0x0C39 && rom[at + 2] == 0 && word(at + 4) == 0x00FF && word(at + 6) == 0x1145)
        {
            stages.push_back(rom[at + 3]);
        }
        else if (word(at) == 0x0839 && rom[at + 2] == 0 && word(at + 4) == 0x00FF && c.duel_flag_byte == 0)
        {
            c.duel_flag_bit = rom[at + 3];
            c.duel_flag_byte = 0xFF0000u | word(at + 6);
        }
        else if (word(at) == 0x103C && rom[at + 2] == 0 && (word(at + 4) == 0x6100 || word(at + 4) == 0x6000) && !stages.empty())
        {
            Collapse::Action a;
            a.id = rom[at + 3];
            a.count = stages.back();
            if (word(at + 4) == 0x6100 && word(at + 8) == 0x13FC && word(at + 12) == 0x00FF && word(at + 14) == 0x1145)
            {
                a.resume = rom[at + 11];
            }
            c.actions.push_back(a);
        }
    }
    // GameLoop's jsr j_MoveSpritesWithPlatforms; jsr j_ProcessPlayerDamage; bsr.w UpdatePlayerSprite;
    // jsr j_UpdateFrames; jsr j_LoadPlayerSpecialAnimation; jsr LoadSprites
    for (uint32_t at = 0x200; at + 34 < rom.size(); at += 2)
    {
        if (word(at) == 0x4EB9 && word(at + 6) == 0x4EB9 && word(at + 12) == 0x6100 && word(at + 16) == 0x4EB9 && word(at + 22) == 0x4EB9 &&
            word(at + 28) == 0x4EB9 &&
            m.Resolve((static_cast<uint32_t>(word(at + 24)) << 16 | word(at + 26)) & 0xFFFFFF) == *entry)
        {
            c.loop_from = at;
            c.loop_to = at + 28;
            break;
        }
    }
    if (!c.loop_from || !c.duel_flag_byte || c.actions.size() != 2)
    {
        return std::nullopt;
    }
    return c;
}

// (Composed) The speaker's RAM the dialogue's code writes and the engine doesn't keep, not compared:
// g_SpeakerCharId and g_SpeakerSpriteId (SwitchCharacter's, GetSpeakerSfx's), which nothing reads,
// and g_currentSpeakerScriptID (LoadNextCharacterFromRoomTbl's), which only GetSpeakerCharacter
// reads, after a talk (playeractions.asm) or a shop (shopactions.asm) has written it
bool SpeakerRam(uint32_t at)
{
    const auto in = [at](const char* name, uint32_t size) {
        const uint32_t from = Symbol(name) & 0xFFFF;
        return at >= from && at < from + size;
    };
    return in("g_SpeakerCharId", 2) || in("g_SpeakerSpriteId", 2) || in("g_currentSpeakerScriptID", 1);
}

// All of RAM but the stack (and, composed, the speaker's: SpeakerRam) the same on both sides; else a
// failure listing the first bytes that differ
bool SameRam(const std::string& what, const std::vector<uint8_t>& engine, const std::vector<uint8_t>& game, const std::vector<uint8_t>& was,
             bool composed)
{
    std::string diff;
    int count = 0;
    for (uint32_t at = 0; at < STACK_LOW; ++at)
    {
        if (engine[at] != game[at] && !(composed && SpeakerRam(at)) && count++ < 4)
        {
            char buffer[96];
            std::snprintf(buffer, sizeof(buffer), "%s RAM $FF%04X = $%02X, the game $%02X (was $%02X)", diff.empty() ? ":" : ";", at, engine[at],
                          game[at], was[at]);
            diff += buffer;
        }
    }
    if (count == 0)
    {
        return true;
    }
    Fail(what + diff + (count > 4 ? " (" + std::to_string(count) + " bytes)" : std::string()));
    return false;
}

// (Composed) A release's dialogue side, from its archive
Release MakeRelease(const std::shared_ptr<const AssetSource>& assets)
{
    Release out;
    out.assets = assets;
    out.gain = dialogue::MakeGainItemRules(assets->GetActionRules().gain_item);
    for (uint16_t room = 0; room < assets->GetRoomCount(); ++room)
    {
        if (auto list = assets->GetRoomCharacters(room))
        {
            out.rooms.push_back(room);
            out.room_characters[room] = std::move(*list);
        }
    }
    // The session's (RoomSession's DialogueScripts) but the set pieces, which no cutscene dialogue
    // reaches: a run that did would be refused, and fail
    const auto& data = assets->GetDialogue();
    if (!data.item_articles.empty())
    {
        out.capabilities.set(static_cast<std::size_t>(dialogue::Capability::ITEM_ARTICLES));
        if (!data.item_found_offsets.empty())
        {
            out.capabilities.set(static_cast<std::size_t>(dialogue::Capability::ITEM_FOUND_STRING));
        }
    }
    return out;
}

// The cutscenes against the ROM's handlers: the stub mode (release null: the dialogue the tests'
// double, LoadCutsceneDialogue stubbed), or the composed mode (the release's dialogue data: the
// game's PlayCutsceneScript run, the engine's ScriptedCutsceneDialogue over the same RAM)
void CheckRom(const Cs::CutsceneSet& set, const std::string& rom_path, const std::string& label, int cases, uint32_t seed,
              Totals& totals, const Release* release = nullptr)
{
    const Landstalker::Rom rom(rom_path);
    const std::vector<uint8_t>& bytes = rom.get_vec();
    Cs::RomInfo info;
    Cs::ReadRom(rom, &info);
    m68k::Program program(bytes);
    const auto& r = info.routines;
    std::vector<uint8_t> scratch(0x10000);
    Machine probe(bytes, program, scratch);
    // WaitUntilVBlank from Sleep's first loop (movem.w d0,-(sp); bsr.s WaitUntilVBlank)
    const uint32_t sleep = probe.Resolve(r.at("j_Sleep"));
    if (bytes[sleep + 4] != 0x61 || bytes[sleep + 5] == 0)
    {
        Fail(label + ": Sleep's bsr.s");
        return;
    }
    const auto friday = FindFriday(bytes);
    const bool composed = release != nullptr;
    std::optional<dialogue_code::Code> text_code;
    if (composed)
    {
        text_code = dialogue_code::FindCode(bytes, rom);
        if (probe.Resolve(r.at("j_ClearTextbox")) != text_code->clear_textbox)
        {
            Fail(label + ": j_ClearTextbox isn't the dialogue's ClearTextbox");
            return;
        }
    }
    const auto routine = [&](const std::string& name) { return probe.Resolve(r.count("j_" + name) ? r.at("j_" + name) : r.at(name)); };
    // (Composed) RefreshGoldHUD, by AddGold's bsr.w (add.w d0,(g_Gold).l; bcc.s; move.w #$FFFF,(g_Gold).l; bsr.w)
    uint32_t gold_hud = 0;
    if (composed)
    {
        const uint32_t add_gold = routine("AddGold");
        if (probe.Word(add_gold) != 0xD179 || probe.Word(add_gold + 16) != 0x6100)
        {
            Fail(label + ": AddGold's bsr.w RefreshGoldHUD isn't where it should be");
            return;
        }
        gold_hud = add_gold + 18 + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(probe.Word(add_gold + 18))));
    }
    const auto setup = [&](Machine& m)
    {
        m.friday_update = friday.first;
        m.friday_end = friday.second;
        m.wait_vblank = sleep + 6 + static_cast<uint32_t>(static_cast<int8_t>(bytes[sleep + 5]));
        m.flush = m.Resolve(r.at("j_FlushDMACopyQueue"));
        m.dialogue = r.at("LoadCutsceneDialogue");
        m.load_from_d0 = static_cast<uint16_t>(Symbol("SND_LoadFromD0"));
        if (composed)
        {
            m.composed = true;
            m.text = *text_code;
            m.set_up_textbox = routine("SetUpTextbox");
            m.set_up_text_display = routine("SetUpTextDisplay");
            m.gold_hud = gold_hud;
        }
        for (const Stub& s : STUBS)
        {
            // (Composed: the dialogue's code runs, RestoreBGM waiting for the driver; TextStub has the box's)
            const std::string stub_name = s.name;
            if (composed && (stub_name == "PlayCutsceneScript" || stub_name == "RestoreBGM" || stub_name == "ClearTextbox" ||
                             stub_name == "SetUpTextbox" || stub_name == "SetUpTextDisplay"))
            {
                continue;
            }
            for (const std::string& name : {std::string("j_") + s.name, std::string(s.name)})
            {
                if (r.count(name))
                {
                    m.AddStub(r.at(name), s);
                }
            }
        }
        if (m.Resolve(r.at("j_WaitUntilVBlank")) != m.wait_vblank)
        {
            Fail(label + ": j_WaitUntilVBlank isn't Sleep's");
        }
    };
    std::mt19937 rng(0xC5A0 ^ seed);
    // The engine's side of a case, world's RAM and self set and em over it: the runner from cutscene
    // id, its dialogue the tests' double (box_frames, yes) or the scripted dialogue (the pattern)
    struct EngineCase
    {
        Runner::Status status = Runner::Status::FAULT;
        std::string thrown, error;
        bool abandoned = false;
        int frames = 0;
    };
    const auto run_engine = [&](OracleWorld& world, Machine& em, int id, bool yes, int box_frames, int pattern)
    {
        world.set = &set;
        setup(em);
        world.m = &em;
        cutscene_test::FixedCutsceneDialogue box(box_frames);
        box.AnswerYes(yes);
        int frame = 0;
        std::unique_ptr<RamText> text;
        std::unique_ptr<RamScriptWorld> script_world;
        std::unique_ptr<cutscene::ScriptedCutsceneDialogue> scripted;
        std::unique_ptr<RecordingDialogue> spy;
        if (composed)
        {
            text = std::make_unique<RamText>(world, em, pattern);
            script_world = std::make_unique<RamScriptWorld>(world, em, *release);
            scripted = std::make_unique<cutscene::ScriptedCutsceneDialogue>(release->assets->GetDialogue(), release->gain, *text, *script_world);
            spy = std::make_unique<RecordingDialogue>(*scripted, em.calls, frame, [&](bool in) { script_world->Sync(in); });
            world.text = text.get();
        }
        else
        {
            spy = std::make_unique<RecordingDialogue>(box, em.calls, frame);
        }
        Runner runner(set, world, *spy);
        EngineCase out;
        out.status = runner.Start(id);
        try
        {
            while (frame <= MAX_FRAMES)
            {
                world.runner_frame = frame;
                em.frame = frame;
                out.status = runner.Step();
                if (out.status != Runner::Status::FRAME)
                {
                    break;
                }
                ++frame;
                em.frame = frame;
                em.VBlank();
            }
        }
        catch (const std::exception& e)
        {
            out.thrown = e.what();
        }
        out.error = runner.Error();
        out.abandoned = runner.Abandoned();
        out.frames = frame;
        return out;
    };
    // What a case is, for its failures
    const auto case_text = [&](bool yes, int box_frames, int pattern) {
        return composed ? std::string(" (") + PatternName(pattern) + ")"
                        : std::string(yes ? " (Yes, " : " (No, ") + std::to_string(box_frames) + "-frame box)";
    };
    // (Composed) The random RAM made what the game's dialogue code and the engine's state both hold:
    // each item's count within its maximum (+ 1 stored), and g_OriginalRoom mostly a room with speakers
    const auto dialogue_ram = [&](std::vector<uint8_t>& ram)
    {
        if (!composed)
        {
            return;
        }
        for (uint16_t item = 0; item < RamScriptWorld::ITEMS; ++item)
        {
            uint8_t& b = ram[(Symbol("g_Inventory") + item / 2u) & 0xFFFF];
            const uint8_t stored = static_cast<uint8_t>(rng() % (release->MaxQuantity(item) + 2u));
            b = static_cast<uint8_t>((item & 1) ? ((b & 0x0F) | stored << 4) : ((b & 0xF0) | stored));
        }
        const uint32_t room = Symbol("g_OriginalRoom") & 0xFFFF;
        if (!release->rooms.empty() && rng() % 8 != 0)
        {
            const uint16_t r = release->rooms[rng() % release->rooms.size()];
            ram[room] = static_cast<uint8_t>(r >> 8);
            ram[room + 1] = static_cast<uint8_t>(r);
        }
    };
    const auto count_dialogues = [&](const std::vector<Call>& calls) {
        bool any = false;
        for (const Call& call : calls)
        {
            if (call.name == "dialogue")
            {
                any = true;
                totals.dialogue_ids.insert(static_cast<int>(call.arg));
            }
            totals.prompts += call.name == "prompt";
        }
        totals.with_dialogue += any;
    };
    for (int id = 0; id < static_cast<int>(set.cutscenes.size()); ++id)
    {
        {
            RamWorld probe_world;
            OracleWorld refusing(r);
            cutscene_test::FixedCutsceneDialogue box;
            const Runner probe_runner(set, refusing, box);
            const std::string missing = probe_runner.Missing(id);
            if (!missing.empty())
            {
                ++totals.refused;
                totals.refused_ids.insert(id);
                if (TierAB().count(id) || MustRun().count(id))
                {
                    Fail(label + " " + Cs::CutsceneName(id) + (TierAB().count(id) ? " (tier A/B)" : " (CB13's)") + " refused: needs " + missing);
                }
                continue;
            }
        }
        // (xf stage 3) Each cutscene's cases from a seed of its own: one more or less refused
        // (009, 010 and 012 run since swap_appearance does) moves no other's cases
        rng.seed((0xC5A0u + static_cast<unsigned>(id)) ^ seed);
        const bool required = TierAB().count(id) || MustRun().count(id);
        int ran = 0;
        for (int c = 0; c < cases || (required && ran == 0 && c < cases * MORE_TRIES); ++c)
        {
            const bool yes = (c & 1) != 0;
            const int box_frames = 1 + static_cast<int>(rng() % 3);
            const int pattern = c % PATTERNS;
            // Every third case from a few values only, so that comparisons tie and fields match
            std::vector<uint8_t> ram(0x10000);
            static const uint8_t FEW[] = {0x00, 0x01, 0x02, 0x80, 0xFF};
            for (auto& b : ram)
            {
                b = c % 3 == 2 ? FEW[rng() % 5] : static_cast<uint8_t>(rng());
            }
            dialogue_ram(ram);
            const int ready_every = composed ? 1 + static_cast<int>(rng() % 3) : 1;
            // (CB13) A retype by the win count (CSA_0031): the count within FahlEnemyList (past it the
            // game reads CSA_0032's code as types, which the engine refuses)
            if (const cutscene::Value& body = set.cutscenes[static_cast<std::size_t>(id)].body;
                body.IsList() && !body.items.empty() && body.items[0].Op() == "retype_enemy")
            {
                const cutscene::Value& op = body.items[0].fields[0].second;
                if (const auto* wins = op.Find("by_wins"); wins && op.Find("enemies") && !op.Find("enemies")->items.empty())
                {
                    uint8_t& count = ram[(Symbol("g_Flags") + static_cast<uint32_t>(wins->number / 8)) & 0xFFFF];
                    count = static_cast<uint8_t>(count % op.Find("enemies")->items.size());
                }
            }
            // CSA_00F1's test of Player_Action+1 (andi.b #$C0; cmpi.b #$C0): the carry's bits each
            // way, and with others (the steal for $C0 and $C3 only)
            if (id == 0x00F1)
            {
                static const uint8_t CARRY[] = {0x00, 0x40, 0x80, 0xC0, 0xC3};
                ram[(Symbol("Player_Action") + 1) & 0xFFFF] = CARRY[c % 5];
            }
            const uint32_t sprite1 = Symbol("Sprite1_X");
            uint32_t self = sprite1 + 0x80u * (rng() % 15);
            const uint32_t talker = sprite1 + 0x80u * (rng() % 15);
            // CSA_0157's scan ended by the player: every other case, the caller entity 0 with its box
            // the player's, entities 2 and 3 at Z 0 (the second left as it is), 4 and 5 off it, the
            // list's end after them
            if (id == 0x0157 && c % 2 == 1)
            {
                self = sprite1;
                const uint32_t player = Symbol("Player_X");
                const auto put = [&ram](uint32_t at, const std::vector<int>& data) {
                    for (std::size_t k = 0; k < data.size(); ++k)
                    {
                        ram[(at + k) & 0xFFFF] = static_cast<uint8_t>(data[k]);
                    }
                };
                for (const uint32_t body : {player, self})
                {
                    put(body, {0x11, 0x11});
                    put(body + Symbol("StateFlags"), {0});
                    put(body + Symbol("Z"), {0x00, 0x20});
                    put(body + Symbol("HitBoxXStart"), {0x01, 0x10, 0x01, 0x20, 0x01, 0x10, 0x01, 0x20});
                    put(body + Symbol("HitBoxZEnd"), {0x00, 0x3F});
                }
                for (uint32_t k = 1; k < 6; ++k)
                {
                    put(sprite1 + 0x80u * k, {0x20, 0x20});
                    put(sprite1 + 0x80u * k + Symbol("Z"), {0x00, k == 2 || k == 3 ? 0x00 : 0x20});
                }
                put(sprite1 + 0x80u * 6, {0xFF, 0xFF});
            }
            std::vector<uint8_t> game_ram = ram;
            // The game's side
            Machine a(bytes, program, game_ram);
            setup(a);
            a.yes = yes;
            a.box_frames = box_frames;
            a.pattern = pattern;
            a.ready_every = ready_every;
            a.Write(Symbol("g_TalkingSprite"), 4, talker);
            m68k::Cpu cpu(program, a);
            for (auto& reg : cpu.d) reg = rng();
            for (auto& reg : cpu.a) reg = rng();
            // d0's high word: what EB_StartLoCutscene's clr.w kept (0 here, as the runner has it)
            cpu.d[0] = static_cast<uint32_t>(id);
            cpu.a[5] = self;
            // _runScript's frame: [return][a5] then OnTick's caller: [return into UpdateEntities][d7][a5], then UpdateEntities' caller
            uint32_t sp = 0xFFFE00;
            const auto push = [&](uint32_t v) { sp -= 4; a.Write(sp, 4, v); };
            push(ABANDON_RETURN);
            push(self);         // UpdateEntities' a5
            push(rng());        // its d7
            push(NORMAL_RETURN - 0x100); // OnTick's return (never taken)
            push(self);         // _runScript's a5
            push(NORMAL_RETURN);
            cpu.a[7] = sp;
            cpu.pc = info.dispatch;
            bool game_abandoned = false;
            try
            {
                a.Run(cpu, {NORMAL_RETURN, ABANDON_RETURN});
                game_abandoned = cpu.pc == ABANDON_RETURN;
            }
            catch (const m68k::Error&)
            {
                ++totals.skipped;
                continue;
            }
            // The engine's side
            OracleWorld world(r);
            world.ram = ram;
            world.self = self;
            world.Write(Symbol("g_TalkingSprite"), 4, talker);
            Machine em(bytes, program, world.ram);
            em.ready_every = ready_every;
            ++ran;
            ++checks;
            ++totals.ran;
            if (composed)
            {
                count_dialogues(a.calls);
            }
            const EngineCase e = run_engine(world, em, id, yes, box_frames, pattern);
            totals.scan_ends += world.scan_ends;
            const int frame = e.frames;
            const std::string what = label + " " + Cs::CutsceneName(id) + " case " + std::to_string(c) + case_text(yes, box_frames, pattern);
            if (!e.thrown.empty() || e.status != Runner::Status::DONE)
            {
                Fail(what + ": the runner " + (e.thrown.empty() ? "stopped: " + e.error : "threw: " + e.thrown));
                break;
            }
            bool ok = true;
            if (frame != a.frame)
            {
                Fail(what + ": " + std::to_string(frame) + " frames, the game " + std::to_string(a.frame));
                ok = false;
            }
            if (e.abandoned != game_abandoned)
            {
                Fail(what + std::string(": the runner ") + (e.abandoned ? "abandoned" : "returned") + ", the game " +
                     (game_abandoned ? "abandoned" : "returned"));
                ok = false;
            }
            if (em.calls != a.calls)
            {
                std::string diff;
                for (std::size_t k = 0; k < std::max(em.calls.size(), a.calls.size()); ++k)
                {
                    const std::string x = k < em.calls.size() ? Text(em.calls[k]) : "-";
                    const std::string y = k < a.calls.size() ? Text(a.calls[k]) : "-";
                    if (x != y)
                    {
                        diff = "call " + std::to_string(k) + ": " + x + ", the game " + y;
                        break;
                    }
                }
                Fail(what + ": " + diff);
                ok = false;
            }
            ok = SameRam(what, world.ram, game_ram, ram, composed) && ok;
            if (!ok)
            {
                break;
            }
        }
        if (id == 0x0157 && ran > 1 && totals.scan_ends == 0)
        {
            Fail(label + " Cutscene343: no case's scan ended at the player");
        }
        if (ran == 0)
        {
            totals.never_ran.insert(id);
            if (required)
            {
                Fail(label + " " + Cs::CutsceneName(id) + " (tier A/B, or CB13's): the game's code ran no case");
            }
        }
    }
    // (CB13) The dojo's actions from the collapse
    const std::optional<Collapse> collapse = FindCollapse(bytes, probe);
    if (!collapse)
    {
        Fail(label + ": LoadPlayerSpecialAnimation's dojo calls or GameLoop's :41-:46 not found");
        return;
    }
    for (const Collapse::Action& action : collapse->actions)
    {
        int ran = 0;
        for (int c = 0; c < cases || (ran == 0 && c < cases * MORE_TRIES); ++c)
        {
            const bool yes = (c & 1) != 0;
            const int box_frames = 1 + static_cast<int>(rng() % 3);
            const int pattern = c % PATTERNS;
            std::vector<uint8_t> ram(0x10000);
            static const uint8_t FEW[] = {0x00, 0x01, 0x02, 0x80, 0xFF};
            for (auto& b : ram)
            {
                b = c % 3 == 2 ? FEW[rng() % 5] : static_cast<uint8_t>(rng());
            }
            dialogue_ram(ram);
            const int ready_every = composed ? 1 + static_cast<int>(rng() % 3) : 1;
            const auto put = [&](uint32_t at, int size, uint32_t v) {
                for (int k = size - 1; k >= 0; --k, v >>= 8)
                {
                    ram[(at + static_cast<uint32_t>(k)) & 0xFFFF] = static_cast<uint8_t>(v);
                }
            };
            // The room's sprites: those before the list's end placed (X bytes below $80, some parked
            // at $7F), the end ($FFFF) at a random slot, or none (15 placed)
            const uint32_t sprite1 = Symbol("Sprite1_X");
            const uint32_t end_slot = rng() % 16;
            for (uint32_t k = 0; k < 15; ++k)
            {
                if (k < end_slot)
                {
                    put(sprite1 + 0x80u * k, 1, rng() % 5 == 0 ? 0x7F : rng() % 0x7F);
                }
                else if (k == end_slot)
                {
                    put(sprite1 + 0x80u * k, 2, 0xFFFF);
                }
            }
            put(Symbol("g_PlayerAnimation"), 1, static_cast<uint32_t>(action.count - 1));
            ram[collapse->duel_flag_byte & 0xFFFF] |= static_cast<uint8_t>(1u << collapse->duel_flag_bit);
            if (action.resume >= 0)
            {
                put(Symbol("Player_X") + Symbol("CurrentHealth"), 2, 0); // The collapse's: health 0
            }
            put(Symbol("g_ControllerPlayback"), 2, 0);
            // The list's end, as MoveSpritesWithPlatforms' loop finds it (its X bytes as they were)
            uint32_t list_end = sprite1 + 0x80u * 15;
            for (uint32_t k = 0; k < 15; ++k)
            {
                if (ram[(sprite1 + 0x80u * k) & 0xFFFF] & 0x80)
                {
                    list_end = sprite1 + 0x80u * k;
                    break;
                }
            }
            std::vector<uint8_t> game_ram = ram;
            Machine a(bytes, program, game_ram);
            setup(a);
            a.yes = yes;
            a.box_frames = box_frames;
            a.pattern = pattern;
            a.ready_every = ready_every;
            m68k::Cpu cpu(program, a);
            for (auto& reg : cpu.d) reg = rng();
            for (auto& reg : cpu.a) reg = rng();
            cpu.a[7] = 0xFFFE00;
            cpu.pc = collapse->loop_from;
            std::vector<uint8_t> at_action;
            uint32_t stale_a5 = 0;
            try
            {
                a.Run(cpu, {info.dispatch, collapse->loop_to});
                if (cpu.pc != info.dispatch || (cpu.d[0] & 0xFFFF) != static_cast<uint32_t>(action.id))
                {
                    ++totals.skipped; // (The random RAM took another way)
                    continue;
                }
                at_action = game_ram;
                stale_a5 = cpu.a[5];
                a.calls.clear();
                a.frame = 0;
                a.asked = 0;
                a.z80_reads = 0;
                a.Run(cpu, {collapse->loop_to});
            }
            catch (const m68k::Error&)
            {
                ++totals.skipped;
                continue;
            }
            ++ran;
            ++checks;
            ++totals.ran;
            const std::string what = label + " " + Cs::CutsceneName(action.id) + " from the collapse, case " + std::to_string(c) +
                                     case_text(yes, box_frames, pattern);
            if (stale_a5 != list_end)
            {
                char buffer[96];
                std::snprintf(buffer, sizeof buffer, ": a5 $%06X at its call, the list's end $%06X", stale_a5, list_end);
                Fail(what + buffer);
                break;
            }
            OracleWorld world(r);
            world.ram = at_action;
            world.self = list_end;
            Machine em(bytes, program, world.ram);
            em.ready_every = ready_every;
            // (The game's side's Z80 reads before the action are the collapse's own: none)
            if (composed)
            {
                count_dialogues(a.calls);
            }
            const EngineCase e = run_engine(world, em, action.id, yes, box_frames, pattern);
            const int frame = e.frames;
            if (!e.thrown.empty() || e.status != Runner::Status::DONE || e.abandoned)
            {
                Fail(what + ": the runner " + (e.thrown.empty() ? (e.abandoned ? std::string("abandoned") : "stopped: " + e.error) : "threw: " + e.thrown));
                break;
            }
            if (action.resume >= 0)
            {
                world.Write(Symbol("g_PlayerAnimation"), 1, static_cast<uint32_t>(action.resume)); // move.b #resume after the bsr
            }
            bool ok = true;
            if (frame != a.frame)
            {
                Fail(what + ": " + std::to_string(frame) + " frames, the game " + std::to_string(a.frame));
                ok = false;
            }
            if (em.calls != a.calls)
            {
                std::string diff;
                for (std::size_t k = 0; k < std::max(em.calls.size(), a.calls.size()); ++k)
                {
                    const std::string x = k < em.calls.size() ? Text(em.calls[k]) : "-";
                    const std::string y = k < a.calls.size() ? Text(a.calls[k]) : "-";
                    if (x != y)
                    {
                        diff = "call " + std::to_string(k) + ": " + x + ", the game " + y;
                        break;
                    }
                }
                Fail(what + ": " + diff);
                ok = false;
            }
            ok = SameRam(what, world.ram, game_ram, at_action, composed) && ok;
            if (!ok)
            {
                break;
            }
        }
        totals.collapse_ran += ran;
        if (ran == 0)
        {
            Fail(label + " " + Cs::CutsceneName(action.id) + " from the collapse: the game's code ran no case");
        }
    }
}
} // namespace

int main(int argc, char** argv)
{
    int cases = FULL_CASES;
    uint32_t seed = 0;
    bool composed = false;
    std::vector<std::pair<std::string, std::string>> inputs; // (archive or "", ROM)
    std::string archive;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--cases" && i + 1 < argc)
        {
            cases = std::stoi(argv[++i]);
        }
        else if (arg == "--quick")
        {
            cases = 6;
        }
        else if (arg == "--seed" && i + 1 < argc)
        {
            seed = static_cast<uint32_t>(std::stoul(argv[++i]));
        }
        else if (arg == "--composed")
        {
            composed = true;
        }
        else if (arg == "--rom" && i + 1 < argc)
        {
            inputs.push_back({archive, argv[++i]});
            archive.clear();
        }
        else
        {
            archive = arg;
        }
    }
    if (inputs.empty())
    {
        std::printf("usage: cutscene_oracle_test [--cases N] [--quick] [--seed N] [--composed] (ARCHIVE --rom ROM | --rom ROM)...\n");
        return 2;
    }
    for (const auto& [arc, rom_path] : inputs)
    {
        const std::string label = arc.empty() ? rom_path : arc;
        try
        {
            Cs::CutsceneSet set;
            std::optional<Release> release;
            if (arc.empty())
            {
                if (composed)
                {
                    throw std::runtime_error("the composed mode needs the archive (its dialogue/)");
                }
                const Landstalker::Rom rom(rom_path);
                set = Cs::ReadRom(rom);
            }
            else
            {
                const auto source = OpenAssetSource(arc);
                if (!source->GetCutscenesError().empty())
                {
                    throw std::runtime_error(source->GetCutscenesError());
                }
                set = source->GetCutscenes();
                if (composed)
                {
                    if (!source->GetDialogueError().empty())
                    {
                        throw std::runtime_error(source->GetDialogueError());
                    }
                    release.emplace(MakeRelease(source));
                }
            }
            Totals totals;
            CheckRom(set, rom_path, label, cases, seed, totals, release ? &*release : nullptr);
            std::string ids;
            for (int id : totals.refused_ids)
            {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), " %04X", id);
                ids += buffer;
            }
            std::string never;
            for (int id : totals.never_ran)
            {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), " %04X", id);
                never += buffer;
            }
            std::printf("%s: %d cases run (%d of them the dojo's from the collapse), %d skipped (the game's code can't run them; no case of:%s), %d cutscenes refused:%s\n",
                        label.c_str(), totals.ran, totals.collapse_ran, totals.skipped, never.empty() ? " none" : never.c_str(),
                        static_cast<int>(totals.refused_ids.size()), ids.c_str());
            if (composed)
            {
                std::printf("%s: composed: %d cases ran the game's PlayCutsceneScript, %d distinct dialogues, %d prompts answered\n", label.c_str(),
                            totals.with_dialogue, static_cast<int>(totals.dialogue_ids.size()), totals.prompts);
                if (cases >= FULL_CASES && (totals.dialogue_ids.size() < REACHED_DIALOGUES || totals.prompts < REACHED_PROMPTS))
                {
                    Fail(label + ": the cutscenes reached fewer than " + std::to_string(REACHED_DIALOGUES) + " dialogues or " +
                         std::to_string(REACHED_PROMPTS) + " prompts");
                }
            }
        }
        catch (const std::exception& e)
        {
            Fail(label + ": " + e.what());
        }
    }
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
