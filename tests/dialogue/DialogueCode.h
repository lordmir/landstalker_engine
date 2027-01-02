// tests/dialogue/DialogueCode.h: what the dialogue oracles find of the game's dialogue code in a ROM
// (by its shape, never by addresses: liblandstalker's Dialogue::FindRoutines and the code around
// GetYesNoAnswer, Sleep and the table readers), and the frames their textbox stubs take, shared by
// dialogue_oracle (DialogueOracle.cpp) and cutscene_oracle's composed mode (CutsceneOracle.cpp): the
// game's DisplayText brings the box up (3 frames if it was down) then counts 1, OpenTextbox 2,
// ClearTextbox 2 if the box is up (none if down), j_YesNoPrompt 2, a set piece 4 (the Spell Book's
// is the dialogue oracle's to choose: its own frames, SpellBookCode.h); a CSA's
// SetUpTextbox 3 and SetUpTextDisplay 2, neither touching the up bit.
#pragma once

#include <landstalker/dialogue/DialogueCode.h>
#include <landstalker/main/Rom.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace dialogue_code
{
constexpr int SET_PIECE_FRAMES = 4, DISPLAY_FRAMES = 1, LOAD_TEXTBOX_FRAMES = 3, OPEN_FRAMES = 2, CLEAR_FRAMES = 2,
              PROMPT_FRAMES = 2, MAX_PROMPTS = 24;
// A CSA's own SetUpTextbox and SetUpTextDisplay (textbox.asm), as the stubs count them
constexpr int SET_UP_TEXTBOX_FRAMES = LOAD_TEXTBOX_FRAMES, SET_UP_TEXT_DISPLAY_FRAMES = CLEAR_FRAMES;


// The routines and tables the oracle finds in a ROM
struct Code
{
    uint32_t run_text_cmd = 0, display_text = 0, open_textbox = 0, clear_textbox = 0, yes_no = 0, wait_vblank = 0;
    uint32_t no_money = 0, restore_no_money = 0, fade_out = 0, fade_in = 0, cure = 0, island_map = 0, load_room = 0,
             init_room = 0, spellbook = 0, save_game = 0, end_game = 0, update_ekeeke = 0;
    uint32_t character_table = 0, cutscene_table = 0, shop_table = 0, special_table = 0;
};

inline int32_t S16(const std::vector<uint8_t>& b, uint32_t at)
{
    return static_cast<int16_t>(b[at] << 8 | b[at + 1]);
}

inline uint32_t U32(const std::vector<uint8_t>& b, uint32_t at)
{
    return static_cast<uint32_t>(b[at] << 24 | b[at + 1] << 16 | b[at + 2] << 8 | b[at + 3]);
}

// Every match of a pattern ("41fa ???? d040"), ? a wild nibble pair
inline std::vector<uint32_t> Find(const std::vector<uint8_t>& rom, const std::string& pattern)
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

inline Code FindCode(const std::vector<uint8_t>& b, const Landstalker::Rom& rom)
{
    const auto r = Landstalker::Dialogue::FindRoutines(rom);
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
} // namespace dialogue_code
