// tests/dialogue/DialogueOracle.cpp: the dialogue script runner (src/dialogue/ScriptRunner.h)
// against each release's own interpreter (dialogue scripts design §4, DS6). For every entry of the
// archive's tables (the characters, the cutscene dialogues, each shop's five actions, each special
// record's three), on random RAM (the flags, aimed at the ProgressDependent records too; the items,
// the gold, the status, the health, the text items and number, the voice, the speaker's room and
// the sprites, g_BGM, g_RNG, the latches) and an answer pattern, the ROM's RunTextCmd runs on the
// WaitForCondition oracle's 68000 interpreter (conditions/m68k/Cpu.h) as its own callers set it up
// (the table in a0, a shop's record in a1, a special record in a0), with what it calls running too,
// but: DisplayText (recorded with the text items, the number and the voice: the box brought up, 3
// frames if it was down, then 1), OpenTextbox (2 frames), ClearTextbox (2 if the box is up),
// j_YesNoPrompt (answered from the pattern, 2 frames), the set pieces (NoMoneyEffect and
// RestoreFromNoMoneyEffect past their latches, the fades, CurePaletteEffect, DisplayIslandMap,
// SpellBook, SaveGame: recorded, 4 frames; LoadRoom and InitRoomDisplayAndFadeIn after the map: nothing),
// UpdateEkeEke (nothing) and EndGame (the run's end); WaitUntilVBlank counts the frames (Sleep's
// n + 1, RestoreBGM's wait for the driver, whose ready byte the case sets), trap #0 records the sound
// (SND_LoadFromD0: d0's byte). The engine's runner runs the same entry from the archive's data on a
// GameState and a world made from the same RAM, with a textbox taking the same frames; what each
// leaves must be the same: the events in order (strings with their items, number and voice, box
// opens and clears, prompts, sounds, set pieces, the end), the flags, the items' stored counts, the
// gold, the status, the health and its maximum, the latches (Yes/No, the pending cutscene action,
// the shop item, the no-money bit), the text items, the number, the voice, the progress bytes, g_RNG
// and the frames. FR and DE's item found strings (GetItemFoundString) run where the archive has
// their tables, as in the session; entries the engine refuses (the capability check) are counted,
// not run.
//
// Usage: dialogue_oracle_test [--cases N] ARCHIVE ROM [ARCHIVE ROM...]
#include "conditions/m68k/Cpu.h"

#include "dialogue/ScriptRunner.h"

#include "AssetSource.h"
#include "GameRandom.h"
#include "NewGame.h"
#include "state/GameRules.h"

#include <landstalker/dialogue/DialogueCode.h>
#include <landstalker/main/Rom.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace
{
namespace D = Landstalker::Dialogue;
using dialogue::ScriptEvent;

int failures = 0, checks = 0;
#define CHECK_MSG(cond, msg)                                                                                           \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            ++failures;                                                                                                \
            if (failures < 200)                                                                                        \
                std::printf("FAIL %s\n", std::string(msg).c_str());                                                   \
        }                                                                                                              \
    } while (0)

// ram.inc's equates (every release's)
constexpr uint32_t RNG = 0xFF0FAA, FLAGS = 0xFF1000, INVENTORY = 0xFF1040, SPEAKER_SLOT = 0xFF1141, STATUS = 0xFF1146,
                   TALK_SFX = 0xFF1154, BGM = 0xFF1156, TEXT_ITEMS = 0xFF1196, CURRENT_ROOM = 0xFF1204, ORIGINAL_ROOM = 0xFF1206,
                   GOLD = 0xFF120E, NUMBER = 0xFF1878, TEXTBOX_STATE = 0xFF1902, SHOP_ITEM = 0xFF1903, YES_NO = 0xFF1904,
                   PROGRESS = 0xFF1906, PROGRESS_FLOOR = 0xFF190E, SPEAKER = 0xFF1924, PENDING_CUTSCENE = 0xFF1926,
                   HEALTH = 0xFF543E, MAX_HEALTH = 0xFF547E, SPRITE1 = 0xFF5480, Z80_READY = 0xA01303;
constexpr uint32_t SPRITE_SIZE = 0x80, INTERACT_FLAGS = 0x0C, DIALOGUE = 0x3A;
constexpr int IF_TALKABLE = 4, SPRITES = 15;
constexpr int FLAG_BYTES = 0x40;
constexpr int SET_PIECE_FRAMES = 4, DISPLAY_FRAMES = 1, LOAD_TEXTBOX_FRAMES = 3, OPEN_FRAMES = 2, CLEAR_FRAMES = 2,
              PROMPT_FRAMES = 2, MAX_PROMPTS = 24;
constexpr uint32_t RETURN_SENTINEL = 0xF00000;
constexpr long MAX_STEPS = 4000000;
// No LifestockSoldFlags entry has this room (g_CurrentRoom): GetItem's Life Stock sets no flag
constexpr uint16_t NO_SOLD_FLAG_ROOM = 0x7FF;

std::vector<uint8_t> LoadRom(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

std::string Hex(uint32_t v)
{
    char b[16];
    std::snprintf(b, sizeof(b), "$%X", v);
    return b;
}

// The routines and tables the oracle finds in a ROM
struct Code
{
    uint32_t run_text_cmd = 0, display_text = 0, open_textbox = 0, clear_textbox = 0, yes_no = 0, wait_vblank = 0;
    uint32_t no_money = 0, restore_no_money = 0, fade_out = 0, fade_in = 0, cure = 0, island_map = 0, load_room = 0,
             init_room = 0, spellbook = 0, save_game = 0, end_game = 0, update_ekeeke = 0;
    uint32_t character_table = 0, cutscene_table = 0, shop_table = 0, special_table = 0;
};

int32_t S16(const std::vector<uint8_t>& b, uint32_t at)
{
    return static_cast<int16_t>(b[at] << 8 | b[at + 1]);
}

uint32_t U32(const std::vector<uint8_t>& b, uint32_t at)
{
    return static_cast<uint32_t>(b[at] << 24 | b[at + 1] << 16 | b[at + 2] << 8 | b[at + 3]);
}

// Every match of a pattern ("41fa ???? d040"), ? a wild nibble pair
std::vector<uint32_t> Find(const std::vector<uint8_t>& rom, const std::string& pattern)
{
    std::vector<int> bytes;
    std::string hex;
    for (const char c : pattern)
    {
        if (c != ' ') hex += c;
    }
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2)
    {
        bytes.push_back(hex[i] == '?' ? -1 : std::stoi(hex.substr(i, 2), nullptr, 16));
    }
    std::vector<uint32_t> out;
    for (std::size_t at = 0; at + bytes.size() <= rom.size(); at += 2)
    {
        bool ok = true;
        for (std::size_t k = 0; k < bytes.size() && ok; ++k)
        {
            ok = bytes[k] < 0 || rom[at + k] == bytes[k];
        }
        if (ok) out.push_back(static_cast<uint32_t>(at));
    }
    return out;
}

Code FindCode(const std::vector<uint8_t>& b, const Landstalker::Rom& rom)
{
    const auto r = D::FindRoutines(rom);
    Code c;
    c.run_text_cmd = r.at("RunTextCmd");
    c.clear_textbox = r.at("ClearTextbox");
    c.no_money = r.at("NoMoneyEffect");
    c.restore_no_money = r.at("RestoreFromNoMoneyEffect");
    c.fade_out = r.at("ScriptFadeToBlack");
    c.fade_in = r.at("ScriptFadeFromBlack");
    c.cure = r.at("CurePaletteEffect");
    c.island_map = r.at("DisplayIslandMap");
    c.load_room = r.at("LoadRoom");
    c.init_room = r.at("InitRoomDisplayAndFadeIn");
    c.spellbook = r.at("SpellBook");
    c.save_game = r.at("SaveGame");
    c.end_game = r.at("EndGame");
    c.update_ekeeke = r.at("UpdateEkeEke");
    // GetYesNoAnswer: movem.l; clr.b (latch); bsr.w j_YesNoPrompt; move sr,-(sp); bcc.s; st (latch);
    // bsr.s OpenTextbox. DisplayText is the routine before it (movem.l; bsr.s; bsr.w j_PrintString;
    // movem.l; rts: 16 bytes).
    const uint32_t gyna = r.at("GetYesNoAnswer");
    if (b[gyna + 10] != 0x61 || b[gyna + 11] != 0x00 || b[gyna + 24] != 0x61)
    {
        throw std::runtime_error("GetYesNoAnswer's calls aren't where they should be");
    }
    c.yes_no = gyna + 12 + static_cast<uint32_t>(S16(b, gyna + 12));
    c.open_textbox = gyna + 26 + static_cast<uint32_t>(static_cast<int8_t>(b[gyna + 25]));
    c.display_text = gyna - 16;
    if (U32(b, c.display_text) != 0x48E7FFFE || b[c.display_text + 4] != 0x61)
    {
        throw std::runtime_error("DisplayText isn't before GetYesNoAnswer");
    }
    // WaitUntilVBlank from Sleep (ScriptSleep: ...; jsr (j_Sleep).l; j_Sleep: jmp (Sleep).l; Sleep:
    // movem.w d0,-(sp); bsr.s WaitUntilVBlank)
    const auto sleeps = Find(b, "48e7 8080 206f 0008 3018");
    if (sleeps.empty()) throw std::runtime_error("no ScriptSleep");
    uint32_t at = sleeps[0] + 10;
    while (!(b[at] == 0x4E && b[at + 1] == 0xB9)) at += 2;
    const uint32_t j_sleep = U32(b, at + 2);
    const uint32_t sleep = U32(b, j_sleep + 2);
    if (b[sleep + 4] != 0x61) throw std::runtime_error("Sleep's bsr.s");
    c.wait_vblank = sleep + 6 + static_cast<uint32_t>(static_cast<int8_t>(b[sleep + 5]));
    // The tables, by the code that reads them: lea T(pc),a0; add.w d0,d0; move.w (a0,d0.w),d0;
    // PlayerTalk's after its bcs.s, PlayCutsceneScript's after its movem.l
    for (const uint32_t x : Find(b, "41fa ???? d040 3030 0000"))
    {
        const uint32_t table = x + 2 + static_cast<uint32_t>(S16(b, x + 2));
        if (b[x - 2] == 0x65) c.character_table = table;
        if (b[x - 2] == 0x80 && b[x - 1] == 0x80) c.cutscene_table = table;
    }
    // RunShopDialogue: move.w (a1,d1.w),d0; lea ShopScript(pc),a0
    const auto shop = Find(b, "3031 1000 41fa");
    // RunShopSpecialItemScript: lea ShopSpecialItemsScript(pc),a0; move.b (a0),d1; blt.s
    const auto special = Find(b, "41fa ???? 1210 6d");
    if (!c.character_table || !c.cutscene_table || shop.size() != 1 || special.size() != 1)
    {
        throw std::runtime_error("the tables weren't found");
    }
    c.shop_table = shop[0] + 6 + static_cast<uint32_t>(S16(b, shop[0] + 6));
    c.special_table = special[0] + 2 + static_cast<uint32_t>(S16(b, special[0] + 2));
    return c;
}

// What a run did
struct Outcome
{
    std::vector<ScriptEvent> events;
    bool ended = false; // EndGame
    bool looped = false;
    std::vector<uint8_t> flags, inventory;
    uint16_t gold = 0, health = 0, max_health = 0, rng = 0, pending = 0;
    uint8_t status = 0, yes_no = 0, shop_item = 0, sfx = 0;
    bool no_money = false;
    std::array<uint16_t, 4> items{};
    uint32_t number = 0;
    std::array<uint8_t, 8> progress{};
    int frames = 0;
};

class Machine : public m68k::Bus
{
public:
    Machine(const std::vector<uint8_t>& rom_, const Code& code_) : rom(rom_), program(rom), code(code_) {}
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
    uint8_t Byte(uint32_t address)
    {
        address &= 0xFFFFFF;
        if (address >= 0xFF0000)
        {
            return ram[address - 0xFF0000];
        }
        if (address == Z80_READY)
        {
            // The driver's ready byte: ready at every ready_every'th read
            return (++z80_reads % ready_every) == 0 ? 1 : 0;
        }
        return address < rom.size() ? rom[address] : 0;
    }
    uint8_t Peek(uint32_t address) const { return ram[(address & 0xFFFF)]; }
    uint16_t PeekWord(uint32_t address) const { return static_cast<uint16_t>(Peek(address) << 8 | Peek(address + 1)); }

    void Run(uint32_t d0, uint32_t a0, uint32_t a1, const std::vector<bool>& answers, bool otherwise)
    {
        m68k::Cpu cpu(program, *this);
        cpu.d[0] = d0;
        cpu.a[0] = a0;
        cpu.a[1] = a1;
        cpu.a[7] = 0xFFFE00 - 4;
        Write(cpu.a[7], 4, RETURN_SENTINEL);
        cpu.pc = code.run_text_cmd;
        const auto rts = [&] { cpu.pc = cpu.Pop(4); };
        const auto box_up = [&] { return (Peek(TEXTBOX_STATE) & 1) != 0; };
        const auto set_box = [&](bool up) { Write(TEXTBOX_STATE, 1, up ? (Peek(TEXTBOX_STATE) | 1u) : (Peek(TEXTBOX_STATE) & ~1u)); };
        const auto set_piece = [&](dialogue::SetPiece::Kind kind, int64_t arg)
        {
            ScriptEvent e{ScriptEvent::Kind::SET_PIECE, static_cast<uint32_t>(kind), arg};
            out.events.push_back(e);
            out.frames += SET_PIECE_FRAMES;
            rts();
        };
        std::size_t asked = 0;
        for (long n = 0; cpu.pc != RETURN_SENTINEL; ++n)
        {
            if (n == MAX_STEPS)
            {
                throw m68k::Error(cpu.pc, "runs on without returning");
            }
            const uint32_t pc = cpu.pc;
            if (pc == code.wait_vblank)
            {
                ++out.frames;
                rts();
                continue;
            }
            if (pc == code.display_text)
            {
                ScriptEvent e{ScriptEvent::Kind::STRING, cpu.d[0] & 0xFFFF};
                for (int s = 0; s < 4; ++s) e.items[s] = PeekWord(TEXT_ITEMS + 2 * s);
                e.number = static_cast<uint32_t>(PeekWord(NUMBER) << 16 | PeekWord(NUMBER + 2));
                e.sfx = Peek(TALK_SFX);
                out.events.push_back(e);
                out.frames += (box_up() ? 0 : LOAD_TEXTBOX_FRAMES) + DISPLAY_FRAMES;
                set_box(true);
                rts();
                continue;
            }
            if (pc == code.open_textbox)
            {
                out.events.push_back({ScriptEvent::Kind::OPEN});
                out.frames += OPEN_FRAMES;
                rts();
                continue;
            }
            if (pc == code.clear_textbox)
            {
                out.events.push_back({ScriptEvent::Kind::CLEAR});
                if (box_up())
                {
                    out.frames += CLEAR_FRAMES;
                    set_box(false);
                }
                rts();
                continue;
            }
            if (pc == code.yes_no)
            {
                if (asked == MAX_PROMPTS)
                {
                    out.looped = true;
                    return;
                }
                const bool yes = asked < answers.size() ? answers[asked] : otherwise;
                ++asked;
                out.events.push_back({ScriptEvent::Kind::PROMPT, yes ? 1u : 0u});
                out.frames += PROMPT_FRAMES;
                cpu.sr = static_cast<uint16_t>(yes ? (cpu.sr | m68k::CCR_C) : (cpu.sr & ~m68k::CCR_C));
                rts();
                continue;
            }
            if (pc == code.no_money || pc == code.restore_no_money)
            {
                const bool on = pc == code.no_money;
                const bool latched = (Peek(TEXTBOX_STATE) & 2) != 0;
                if (on != latched)
                {
                    Write(TEXTBOX_STATE, 1, on ? (Peek(TEXTBOX_STATE) | 2u) : (Peek(TEXTBOX_STATE) & ~2u));
                    set_piece(on ? dialogue::SetPiece::Kind::NO_MONEY_DARKEN : dialogue::SetPiece::Kind::NO_MONEY_BRIGHTEN, 0);
                }
                else
                {
                    rts();
                }
                continue;
            }
            if (pc == code.fade_out) { set_piece(dialogue::SetPiece::Kind::FADE_OUT, 0); continue; }
            if (pc == code.fade_in) { set_piece(dialogue::SetPiece::Kind::FADE_IN, 0); continue; }
            if (pc == code.cure) { set_piece(dialogue::SetPiece::Kind::CURE_PALETTE, 0); continue; }
            if (pc == code.spellbook) { set_piece(dialogue::SetPiece::Kind::SPELLBOOK, 0); continue; }
            if (pc == code.save_game) { set_piece(dialogue::SetPiece::Kind::SAVE_GAME, 0); continue; }
            if (pc == code.island_map) { set_piece(dialogue::SetPiece::Kind::ISLAND_MAP, static_cast<int64_t>(cpu.d[0] & 0xFFFF)); continue; }
            if (pc == code.load_room || pc == code.init_room || pc == code.update_ekeeke)
            {
                rts();
                continue;
            }
            if (pc == code.end_game)
            {
                out.events.push_back({ScriptEvent::Kind::END_GAME});
                out.ended = true;
                return;
            }
            if (rom[pc] == 0x4E && rom[pc + 1] == 0x40) // trap #0; dc.w sound
            {
                const uint16_t w = static_cast<uint16_t>(rom[pc + 2] << 8 | rom[pc + 3]);
                out.events.push_back({ScriptEvent::Kind::SOUND, w == 0xFFFF ? (cpu.d[0] & 0xFF) : w});
                cpu.pc += 4;
                continue;
            }
            cpu.Step();
        }
    }

    Outcome out;
    std::vector<uint8_t> ram = std::vector<uint8_t>(0x10000, 0);
    int ready_every = 1;
    int z80_reads = 0;

private:
    const std::vector<uint8_t>& rom;
    m68k::Program program;
    const Code& code;
};

// The engine's textbox: the oracle's frames
class OracleText : public dialogue::ScriptText
{
public:
    std::array<uint16_t, 4> items{};
    uint32_t number = 0;
    uint8_t sfx = 0;
    bool up = false;
    std::vector<bool> answers;
    bool otherwise = false;
    std::size_t asked = 0;
    bool looped = false;

    void SetTextItem(unsigned int slot, uint16_t value) override { items.at(slot) = value; }
    void SetNumber(uint32_t value) override { number = value; }
    void SetTalkSound(uint8_t value) override { sfx = value; }
    uint16_t GetTextItem(unsigned int slot) const override { return items.at(slot); }
    uint32_t GetNumber() const override { return number; }
    uint8_t GetTalkSound() const override { return sfx; }
    void OpenTextbox() override { pending += OPEN_FRAMES; }
    void ClearTextbox() override
    {
        if (up)
        {
            pending += CLEAR_FRAMES;
            up = false;
        }
    }
    void DisplayText(uint16_t) override
    {
        pending += (up ? 0 : LOAD_TEXTBOX_FRAMES) + DISPLAY_FRAMES;
        up = true;
    }
    void Wait(int frames) override { pending += frames; }
    void YesNo() override
    {
        if (asked == MAX_PROMPTS)
        {
            looped = true;
        }
        answer = asked < answers.size() ? answers[asked] : otherwise;
        ++asked;
        pending += PROMPT_FRAMES;
    }
    std::optional<bool> TakeAnswer() override
    {
        auto a = answer;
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
    // (A CSA's and the engine's: no table entry calls them)
    void SetUpTextbox() override { pending += LOAD_TEXTBOX_FRAMES; }
    void SetUpTextDisplay() override { pending += CLEAR_FRAMES; }
    void SetNumberNow(uint32_t value) override { number = value; }
    void ResetTextboxState() override { up = false; }
    void Abort() override
    {
        pending = 0;
        up = false;
        answer.reset();
    }
    std::optional<dialogue::TextPad> LastPad() const override { return std::nullopt; }
    void ForgetPad() override {}

private:
    int pending = 0;
    std::optional<bool> answer;
};

class OracleWorld : public dialogue::ScriptWorld
{
public:
    std::shared_ptr<GameState> state;
    dialogue::ScriptRam ram;
    uint8_t bgm = 0;
    int ready_every = 1;
    int reads = 0;
    std::optional<std::vector<uint16_t>> characters;
    struct Sprite
    {
        bool talkable = false;
        uint8_t slot = 0;
        uint16_t sprite = 0;
    };
    std::vector<Sprite> sprites;
    const AssetSource* assets = nullptr;
    GameRandom rng;
    std::vector<uint16_t> sounds;
    dialogue::Capabilities capabilities = dialogue::AllCapabilities();

    GameState& State() override { return *state; }
    dialogue::ScriptRam& Ram() override { return ram; }
    void Sound(uint16_t command) override { sounds.push_back(command); }
    uint8_t Bgm() const override { return bgm; }
    bool MusicReady() override { return (++reads % ready_every) == 0; }
    std::optional<std::vector<uint16_t>> RoomCharacters() override { return characters; }
    std::optional<uint8_t> SpeakerSprite(uint8_t slot) override
    {
        for (const Sprite& s : sprites)
        {
            if (s.talkable && s.slot == slot) return static_cast<uint8_t>(s.sprite & 0xFF);
        }
        return std::nullopt;
    }
    uint8_t SpriteTalkSfx(uint8_t sprite) override
    {
        const auto& types = assets->GetEntityTypes();
        const auto t = types.find(sprite);
        return t != types.end() ? t->second.talk_sfx : 0;
    }
    uint8_t SpecialCharacterSfx(uint16_t index) override { return assets->GetTalkSoundEffect(static_cast<uint16_t>(1000 + index)); }
    uint16_t Random(uint16_t range) override { return static_cast<uint16_t>(rng.Next(range)); }
    uint16_t ItemPrice(uint8_t item) override
    {
        const auto& types = assets->GetEntityTypes();
        // GetItemProperties: the id & the release's mask
        const auto mask = assets->GetActionRules().shop.item_mask;
        const auto t = types.find(static_cast<uint16_t>(assets->GetEntitySpawnRules().first_item_type + (item & mask)));
        return t != types.end() && t->second.item_properties ? t->second.item_properties->price : 0;
    }
    std::optional<uint16_t> LifeStockSoldFlag() override { return std::nullopt; }
    dialogue::Capabilities GetCapabilities() const override { return capabilities; }
    bool StepSetPiece(const dialogue::SetPiece&, int frame) override { return frame < SET_PIECE_FRAMES; }
};

Outcome ReadGame(Machine& m)
{
    Outcome o = m.out;
    for (int i = 0; i < FLAG_BYTES; ++i) o.flags.push_back(m.Peek(FLAGS + static_cast<uint32_t>(i)));
    for (int i = 0; i < 0x20; ++i) o.inventory.push_back(m.Peek(INVENTORY + static_cast<uint32_t>(i)));
    o.gold = m.PeekWord(GOLD);
    o.health = m.PeekWord(HEALTH);
    o.max_health = m.PeekWord(MAX_HEALTH);
    o.rng = m.PeekWord(RNG);
    o.pending = m.PeekWord(PENDING_CUTSCENE);
    o.status = m.Peek(STATUS);
    o.yes_no = m.Peek(YES_NO);
    o.shop_item = m.Peek(SHOP_ITEM);
    o.sfx = m.Peek(TALK_SFX);
    o.no_money = (m.Peek(TEXTBOX_STATE) & 2) != 0;
    for (int s = 0; s < 4; ++s) o.items[s] = m.PeekWord(TEXT_ITEMS + 2 * static_cast<uint32_t>(s));
    o.number = static_cast<uint32_t>(m.PeekWord(NUMBER) << 16 | m.PeekWord(NUMBER + 2));
    for (int i = 0; i < 8; ++i) o.progress[i] = m.Peek(PROGRESS + static_cast<uint32_t>(i));
    return o;
}

std::string Events(const std::vector<ScriptEvent>& events)
{
    std::string s;
    for (const auto& e : events) s += "\n      " + dialogue::ToString(e);
    return s;
}

void Compare(const Outcome& g, const Outcome& e, const std::string& what)
{
    const auto same = [&](bool ok, const std::string& field, const std::string& gs, const std::string& es)
    { CHECK_MSG(ok, what + ": " + field + " game " + gs + ", engine " + es); };
    same(g.events == e.events, "events", Events(g.events), Events(e.events));
    same(g.ended == e.ended, "end game", std::to_string(g.ended), std::to_string(e.ended));
    for (int i = 0; i < FLAG_BYTES; ++i)
    {
        same(g.flags[i] == e.flags[i], "flag byte " + Hex(static_cast<uint32_t>(i)), Hex(g.flags[i]), Hex(e.flags[i]));
    }
    for (int i = 0; i < 0x20; ++i)
    {
        same(g.inventory[i] == e.inventory[i], "inventory byte " + Hex(static_cast<uint32_t>(i)), Hex(g.inventory[i]), Hex(e.inventory[i]));
    }
    same(g.gold == e.gold, "gold", std::to_string(g.gold), std::to_string(e.gold));
    same(g.health == e.health && g.max_health == e.max_health, "health", Hex(g.health) + "/" + Hex(g.max_health),
         Hex(e.health) + "/" + Hex(e.max_health));
    same(g.status == e.status, "status", Hex(g.status), Hex(e.status));
    same(g.rng == e.rng, "g_RNG", Hex(g.rng), Hex(e.rng));
    same(g.pending == e.pending, "pending cutscene", Hex(g.pending), Hex(e.pending));
    same(g.yes_no == e.yes_no, "Yes/No latch", Hex(g.yes_no), Hex(e.yes_no));
    same(g.shop_item == e.shop_item, "shop item", Hex(g.shop_item), Hex(e.shop_item));
    same(g.no_money == e.no_money, "no money latch", std::to_string(g.no_money), std::to_string(e.no_money));
    same(g.items == e.items, "text items", Hex(g.items[0]) + "," + Hex(g.items[1]) + "," + Hex(g.items[2]) + "," + Hex(g.items[3]),
         Hex(e.items[0]) + "," + Hex(e.items[1]) + "," + Hex(e.items[2]) + "," + Hex(e.items[3]));
    same(g.number == e.number, "number", std::to_string(g.number), std::to_string(e.number));
    same(g.sfx == e.sfx, "voice", Hex(g.sfx), Hex(e.sfx));
    same(g.progress == e.progress, "progress bytes", "", "");
    same(g.frames == e.frames, "frames", std::to_string(g.frames), std::to_string(e.frames));
}

struct Totals
{
    int entries = 0, cases = 0, compared = 0, refused = 0, looped = 0, ended = 0;
};

void CheckRelease(const std::string& archive, const std::string& rom_path, int cases, Totals& total)
{
    const auto assets = OpenAssetSource(archive);
    if (!assets->GetDialogueError().empty())
    {
        CHECK_MSG(false, archive + ": " + assets->GetDialogueError());
        return;
    }
    const D::DialogueData& data = assets->GetDialogue();
    const std::vector<uint8_t> bytes = LoadRom(rom_path);
    Landstalker::Rom rom(rom_path);
    const Code code = FindCode(bytes, rom);
    const auto max_quantity = [&](uint16_t item)
    {
        const auto& types = assets->GetEntityTypes();
        const auto t = types.find(static_cast<uint16_t>(assets->GetEntitySpawnRules().first_item_type + item));
        return t != types.end() && t->second.item_properties ? t->second.item_properties->max_quantity : 0;
    };
    // The items a shop can hold: those with properties in the archive (entity type 255, item $3F,
    // has none: no shop sprite is that type)
    std::vector<uint8_t> shop_items;
    for (uint16_t item = 0; item < 0x40; ++item)
    {
        const auto& types = assets->GetEntityTypes();
        const auto t = types.find(static_cast<uint16_t>(assets->GetEntitySpawnRules().first_item_type + item));
        if (t != types.end() && t->second.item_properties) shop_items.push_back(static_cast<uint8_t>(item));
    }
    // The rooms with speakers
    std::vector<uint16_t> rooms;
    std::map<uint16_t, std::vector<uint16_t>> room_characters;
    for (uint16_t room = 0; room < assets->GetRoomCount(); ++room)
    {
        if (auto list = assets->GetRoomCharacters(room))
        {
            rooms.push_back(room);
            room_characters[room] = std::move(*list);
        }
    }
    const dialogue::GainItemRules gain = dialogue::MakeGainItemRules(assets->GetActionRules().gain_item);

    struct Entry
    {
        std::string what;
        D::Action action;
        dialogue::ScriptContext context;
        uint32_t word = 0, a0 = 0, a1 = 0;
        std::optional<uint8_t> shop_item;
    };
    std::vector<Entry> entries;
    for (std::size_t i = 0; i < data.characters.size(); ++i)
    {
        entries.push_back({"character " + std::to_string(i), data.characters[i], {},
                           static_cast<uint16_t>(S16(bytes, code.character_table + 2 * static_cast<uint32_t>(i))), code.character_table, 0, {}});
    }
    for (std::size_t i = 0; i < data.cutscenes.size(); ++i)
    {
        dialogue::ScriptContext c;
        c.kind = dialogue::ScriptContext::Kind::CUTSCENE;
        entries.push_back({"cutscene dialogue " + std::to_string(i), data.cutscenes[i], c,
                           static_cast<uint16_t>(S16(bytes, code.cutscene_table + 2 * static_cast<uint32_t>(i))), code.cutscene_table, 0, {}});
    }
    for (std::size_t s = 0; s < data.shops.size(); ++s)
    {
        const D::Shop& shop = data.shops[s];
        const uint32_t record = code.shop_table + 0xE * static_cast<uint32_t>(s);
        CHECK_MSG(S16(bytes, record) == shop.room, archive + ": shop " + std::to_string(s) + "'s room");
        dialogue::ScriptContext c;
        c.kind = dialogue::ScriptContext::Kind::SHOP;
        c.shop = &shop;
        const D::Action* actions[] = {&shop.on_enter, &shop.on_leave, &shop.on_pick_up, &shop.on_put_down, &shop.on_steal};
        for (uint32_t k = 0; k < 5; ++k)
        {
            entries.push_back({"shop " + std::to_string(shop.room) + " action " + std::to_string(k), *actions[k], c,
                               static_cast<uint16_t>(S16(bytes, record + 4 + 2 * k)), code.shop_table, record, {}});
        }
    }
    uint32_t record = code.special_table;
    for (const D::SpecialItem& special : data.special_items)
    {
        CHECK_MSG(bytes[record] == special.item, archive + ": special record " + std::to_string(special.item) + "'s item");
        dialogue::ScriptContext c;
        c.kind = dialogue::ScriptContext::Kind::SHOP;
        c.record = &special;
        c.shop = &data.shops.front();
        for (const int64_t column : {D::PICK_UP_COLUMN, D::PUT_DOWN_COLUMN, D::STEAL_COLUMN})
        {
            const auto it = special.columns.find(column);
            if (it == special.columns.end() || !it->second.action) continue;
            entries.push_back({"special record " + std::to_string(special.item) + " column " + std::to_string(column), *it->second.action, c,
                               static_cast<uint16_t>(S16(bytes, record + static_cast<uint32_t>(column))), record, code.shop_table,
                               static_cast<uint8_t>(special.item)});
        }
        record += bytes[record + 1];
    }

    // GetItemFoundString (FR, DE): run where the archive has its tables, as the session does
    // (RoomDialogue: strings/item_articles.yaml's FoundStringOffsets)
    const bool found_strings = !data.item_found_offsets.empty() && !data.item_articles.empty();
    std::mt19937 rng(0xD1A5);
    const auto pick = [&](int range) { return static_cast<int>(rng() % static_cast<unsigned>(range)); };
    const std::vector<std::vector<bool>> patterns{{}, {true}, {true, false, false}, {false, true}, {true, true, false}};
    for (const Entry& e : entries)
    {
        ++total.entries;
        {
            OracleWorld probe;
            if (!found_strings)
            {
                probe.capabilities.reset(static_cast<std::size_t>(dialogue::Capability::ITEM_FOUND_STRING));
            }
            if (!dialogue::ScriptRunner::Missing(data, gain, e.action, e.context, probe.capabilities).empty())
            {
                ++total.refused;
                continue;
            }
        }
        for (int n = 0; n < cases; ++n)
        {
            ++total.cases;
            Machine m(bytes, code);
            // The game's state
            const int density = pick(4);
            for (int i = 0; i < FLAG_BYTES; ++i)
            {
                uint8_t byte = 0;
                for (int b = 0; b < 8; ++b)
                {
                    if (density && pick(16) < (density == 1 ? 1 : density == 2 ? 4 : 8)) byte |= static_cast<uint8_t>(1 << b);
                }
                m.ram[(FLAGS & 0xFFFF) + i] = byte;
            }
            if (pick(2))
            {
                // Aimed at the progress records: in each quest, a flag set and the ones before clear
                for (const D::Quest& q : data.progress)
                {
                    if (q.flags.empty()) continue;
                    const int k = pick(static_cast<int>(q.flags.size()) + 1);
                    for (int f = 0; f < static_cast<int>(q.flags.size()); ++f)
                    {
                        const auto flag = static_cast<uint32_t>(q.flags[f].flag);
                        uint8_t& byte = m.ram[(FLAGS & 0xFFFF) + (flag >> 3)];
                        if (f < k) byte = static_cast<uint8_t>(byte & ~(1 << (flag & 7)));
                        if (f == k) byte = static_cast<uint8_t>(byte | (1 << (flag & 7)));
                    }
                }
            }
            for (uint16_t item = 0; item < 0x40; ++item)
            {
                const int stored = pick(max_quantity(item) + 2);
                m.ram[(INVENTORY & 0xFFFF) + (item >> 1)] |= static_cast<uint8_t>(stored << ((item & 1) ? 4 : 0));
            }
            m.Write(GOLD, 2, static_cast<uint32_t>(pick(3) == 0 ? pick(50) : pick(3) == 0 ? 0xFFF0 + pick(16) : pick(2000)));
            m.Write(STATUS, 1, static_cast<uint32_t>(pick(0x100)));
            const int max = 0x100 * (1 + pick(60));
            m.Write(MAX_HEALTH, 2, static_cast<uint32_t>(max));
            m.Write(HEALTH, 2, static_cast<uint32_t>(pick(max + 1)));
            m.Write(RNG, 2, static_cast<uint32_t>(pick(0x10000)));
            m.Write(BGM, 1, static_cast<uint32_t>(pick(0x30)));
            m.Write(CURRENT_ROOM, 2, NO_SOLD_FLAG_ROOM);
            const bool listed = !rooms.empty() && pick(8) != 0;
            const uint16_t room = listed ? rooms[static_cast<std::size_t>(pick(static_cast<int>(rooms.size())))] : static_cast<uint16_t>(assets->GetRoomCount() + pick(0x400 - static_cast<int>(assets->GetRoomCount())));
            m.Write(ORIGINAL_ROOM, 2, room);
            for (int s = 0; s < 4; ++s)
            {
                m.Write(TEXT_ITEMS + 2 * static_cast<uint32_t>(s), 2, static_cast<uint32_t>(pick(2) ? pick(0x40) : 1000 + pick(30)));
            }
            m.Write(NUMBER, 4, static_cast<uint32_t>(pick(1000)));
            m.Write(TALK_SFX, 1, static_cast<uint32_t>(pick(0x100)));
            m.Write(TEXTBOX_STATE, 1, static_cast<uint32_t>(pick(4)));
            m.Write(SHOP_ITEM, 1, e.shop_item ? *e.shop_item : shop_items[static_cast<std::size_t>(pick(static_cast<int>(shop_items.size())))]);
            m.Write(YES_NO, 1, static_cast<uint32_t>(pick(2) ? 0xFF : 0));
            m.Write(PENDING_CUTSCENE, 2, 0xFFFF);
            m.Write(SPEAKER_SLOT, 1, static_cast<uint32_t>(pick(8)));
            std::vector<OracleWorld::Sprite> sprites;
            for (int s = 0; s < SPRITES; ++s)
            {
                OracleWorld::Sprite sp;
                sp.talkable = pick(2);
                sp.slot = static_cast<uint8_t>(pick(8));
                sp.sprite = static_cast<uint16_t>(pick(0x100));
                sprites.push_back(sp);
                const uint32_t base = SPRITE1 + SPRITE_SIZE * static_cast<uint32_t>(s);
                m.Write(base + INTERACT_FLAGS, 1, sp.talkable ? (1u << IF_TALKABLE) : 0u);
                m.Write(base + DIALOGUE, 2, static_cast<uint32_t>(sp.slot << 10 | sp.sprite));
            }
            m.ready_every = 1 + pick(3);
            const auto& answers = patterns[static_cast<std::size_t>(n) % patterns.size()];
            const bool otherwise = n % 2 == 1;

            // The engine's side, from the same RAM
            OracleWorld world;
            world.assets = assets.get();
            world.state = MakeNewGame(*assets);
            GameState& state = *world.state;
            for (int i = 0; i < FLAG_BYTES; ++i) state.flags.SetByte(static_cast<std::size_t>(i), m.Peek(FLAGS + static_cast<uint32_t>(i)));
            for (uint16_t item = 0; item < 0x40; ++item)
            {
                const int stored = (m.Peek(INVENTORY + (item >> 1)) >> ((item & 1) ? 4 : 0)) & 0xF;
                state.inventory.SetQuantity(item, stored - 1);
            }
            state.gold = m.PeekWord(GOLD);
            state.status = m.Peek(STATUS);
            state.health = m.PeekWord(HEALTH);
            state.max_health = m.PeekWord(MAX_HEALTH);
            world.ram.yes_no = m.Peek(YES_NO);
            world.ram.pending_cutscene = m.PeekWord(PENDING_CUTSCENE);
            world.ram.shop_item = m.Peek(SHOP_ITEM);
            world.ram.no_money = (m.Peek(TEXTBOX_STATE) & 2) != 0;
            for (int i = 0; i < 8; ++i)
            {
                world.ram.progress[i] = m.Peek(PROGRESS + static_cast<uint32_t>(i));
                world.ram.progress_floor[i] = m.Peek(PROGRESS_FLOOR + static_cast<uint32_t>(i));
            }
            world.bgm = m.Peek(BGM);
            world.ready_every = m.ready_every;
            if (const auto c = room_characters.find(room); c != room_characters.end()) world.characters = c->second;
            world.sprites = sprites;
            world.rng.SetSeed(m.PeekWord(RNG));
            if (!found_strings)
            {
                world.capabilities.reset(static_cast<std::size_t>(dialogue::Capability::ITEM_FOUND_STRING));
            }
            OracleText text;
            for (int s = 0; s < 4; ++s) text.items[s] = m.PeekWord(TEXT_ITEMS + 2 * static_cast<uint32_t>(s));
            text.number = static_cast<uint32_t>(m.PeekWord(NUMBER) << 16 | m.PeekWord(NUMBER + 2));
            text.sfx = m.Peek(TALK_SFX);
            text.up = (m.Peek(TEXTBOX_STATE) & 1) != 0;
            text.answers = answers;
            text.otherwise = otherwise;

            const std::string what = archive + " " + e.what + " case " + std::to_string(n) + " (room " + std::to_string(room) + ")";
            try
            {
                m.Run(e.word, e.a0, e.a1, answers, otherwise);
            }
            catch (const std::exception& ex)
            {
                CHECK_MSG(false, what + ": the game's code: " + ex.what());
                continue;
            }
            const Outcome game = ReadGame(m);
            dialogue::ScriptRunner runner(data, gain, text, world);
            CHECK_MSG(runner.Start(e.action, e.context), what + ": refused: " + runner.Error());
            Outcome engine;
            dialogue::ScriptRunner::Yield y = dialogue::ScriptRunner::Yield::FRAME;
            for (int frame = 0; frame < 200000 && !text.looped; ++frame)
            {
                y = runner.Tick({});
                if (y != dialogue::ScriptRunner::Yield::FRAME) break;
                ++engine.frames;
            }
            if (game.looped || text.looped)
            {
                CHECK_MSG(game.looped && text.looped, what + ": only one side asked more than " + std::to_string(MAX_PROMPTS) + " questions");
                ++total.looped;
                continue;
            }
            CHECK_MSG(y == dialogue::ScriptRunner::Yield::DONE || y == dialogue::ScriptRunner::Yield::END_GAME,
                      what + ": the runner stopped: " + runner.Error());
            for (const auto& ev : runner.TakeEvents())
            {
                if (ev.kind != ScriptEvent::Kind::CUTSCENE) engine.events.push_back(ev);
            }
            engine.ended = y == dialogue::ScriptRunner::Yield::END_GAME;
            for (int i = 0; i < FLAG_BYTES; ++i) engine.flags.push_back(state.flags.Byte(static_cast<std::size_t>(i)));
            for (uint16_t i = 0; i < 0x20; ++i)
            {
                engine.inventory.push_back(static_cast<uint8_t>(state.inventory.Stored(static_cast<uint16_t>(2 * i)) |
                                                                state.inventory.Stored(static_cast<uint16_t>(2 * i + 1)) << 4));
            }
            engine.gold = state.gold;
            engine.health = state.health;
            engine.max_health = state.max_health;
            engine.rng = world.rng.GetSeed();
            engine.pending = world.ram.pending_cutscene;
            engine.status = state.status;
            engine.yes_no = world.ram.yes_no;
            engine.shop_item = world.ram.shop_item;
            engine.sfx = text.sfx;
            engine.no_money = world.ram.no_money;
            engine.items = text.items;
            engine.number = text.number;
            engine.progress = world.ram.progress;
            if (game.ended) ++total.ended;
            Compare(game, engine, what);
            ++total.compared;
        }
    }
}
} // namespace

int main(int argc, char** argv)
{
    int cases = 10;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--cases" && i + 1 < argc)
        {
            cases = std::atoi(argv[++i]);
            continue;
        }
        args.push_back(arg);
    }
    if (args.empty() || args.size() % 2)
    {
        std::fprintf(stderr, "usage: %s [--cases N] ARCHIVE ROM [ARCHIVE ROM...]\n", argv[0]);
        return 2;
    }
    for (std::size_t i = 0; i < args.size(); i += 2)
    {
        Totals total;
        try
        {
            CheckRelease(args[i], args[i + 1], cases, total);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, args[i] + ": " + e.what());
        }
        std::printf("%s: %d entries, %d refused by the capability check; %d cases: %d compared (%d ending the game), %d "
                    "answer loops past %d questions on both sides\n",
                    args[i].c_str(), total.entries, total.refused, total.cases, total.compared, total.ended, total.looped, MAX_PROMPTS);
        // Every entry of every release runs (FR and DE's found strings too): none left uncompared
        CHECK_MSG(total.refused == 0, args[i] + ": " + std::to_string(total.refused) + " entries refused, not compared");
    }
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
