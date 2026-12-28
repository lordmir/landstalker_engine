#ifndef _DIALOGUE_TEXT_PRINTER_H_
#define _DIALOGUE_TEXT_PRINTER_H_

#include "AssetSource.h"
#include "GameText.h"
#include "TextFont.h"

#include <landstalker/dialogue/Dialogue.h>

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The game's text engine without its drawing: a port of code/text/stringprint.asm, glyphrender.asm,
// textbox.asm, textprompts.asm's YesNoPrompt and the textbox side of the script interpreter
// (scriptfuncs_interpreter.asm), headless (no SDL), so that whatever runs the game's frozen frames
// (the script runner, the cutscene runner, DialogueBox in its own ticks) runs it a frame at a time
// and tests can time it. DialogueBox draws what it holds (Buffer, BoxVisible, the arrows).
//
// Text is drawn glyph by glyph into a pixel buffer of 36 8px columns by the box's 16px lines in
// typewriter fashion, one character per frame, with proportional spacing measured from the font,
// per-character wrapping, an animated scroll when the box is full, and the control codes for
// speaker/item names, numbers, prompts and pauses. Text is GameText (characters, not a ROM's codes),
// and glyphs are looked up by character in the merged main font (TextFont).
//
// The release's own rules (the archive's dialogue/rules.yaml, liblandstalker's Dialogue::Rules) set
// what differs between releases: the speaker name's form (HandleSpeakerName: JP and BETA print the
// name only; FR and DE also put the cursor at 0 and pop the items from the first again), the Yes/No
// prompt's strings, places, blink and sound, and whether ClearTextboxTiles waits a frame for the
// pending block copies (US, EUR, DE, FR: SetBlockCopiesPending says when there are some).
//
// The original prints synchronously, waiting for vblank between steps. Here every step that waits
// is queued as a frame operation, and Step runs one frame of them. Every request (DisplayText,
// OpenTextbox...) is queued too and runs in order once the printer gets to it, so a caller may queue
// a whole script's worth, or one at a time when it is idle (the script runner).
namespace dialogue
{
// The joypad as the text reads it (g_Controller1State, UpdateControllerInputs): the real pad, never
// controller playback. The text reads A, B, C, Left and Right; Up, Down and Start ride along for
// LastPad (what g_Controller1State holds after the text's last read).
struct TextPad
{
    bool a = false;
    bool b = false;
    bool c = false;
    bool left = false;
    bool right = false;
    bool up = false;
    bool down = false;
    bool start = false;
    bool Abc() const { return a || b || c; }
    bool operator==(const TextPad&) const = default;
};

// The game's two textboxes (LoadTextboxTilemap, which picks by whether a menu is open)
enum class TextLayout
{
    DIALOGUE, // TextBoxTilemap's 3 lines, with its frame (the screen's lines 160 down)
    MENU,     // InventoryTextBoxTilemap's 2 lines (176 down): only the text and the prompts are
              // drawn, the frame being the menu's own textbox
};
const char* TextboxTilemapName(TextLayout layout);
// The screen line the box's top is at (SetTextboxHInt's raster split: $A0 in-game, $B0 in menus)
int TextboxTopLine(TextLayout layout);

// Where the text goes in the box (its tilemap's glyph-buffer tiles) and the continue prompt, in game
// pixels from the box's top left
struct TextArea
{
    int x = 0, y = 0;
    int columns = 0, lines = 0; // 8px columns, 16px lines
    int arrow_x = 0, arrow_y = 0;
};
// The text area of a textbox tilemap: where its tiles are the glyph buffer's (each 8px column of a
// line a top and bottom tile pair, from the buffer's first VRAM tile), the continue prompt in its last
// 16x16. Throws if it has none.
TextArea FindTextArea(const TilemapData& map, const std::string& name);

// What the script runner (ScriptRunner) asks of the textbox: TextPrinter's requests, and the text
// variables it reads back (the box's RAM: g_CurrentTextItem..., g_PrintNumericDwordValue). Setters
// are queued as the printer's requests are: a read is current once the box is idle. Then what a
// cutscene (a CSA's own calls) and the engine ask of the same box, the game's one: the box's set-up
// and close without its up bit, the number written at once, the box's state reset, the box
// dropped, and the pad the text read last.
class ScriptText
{
public:
    virtual ~ScriptText() = default;
    virtual void SetTextItem(unsigned int slot, uint16_t value) = 0;
    virtual void SetNumber(uint32_t value) = 0;
    virtual void SetTalkSound(uint8_t sfx) = 0;
    virtual uint16_t GetTextItem(unsigned int slot) const = 0;
    virtual uint32_t GetNumber() const = 0;
    virtual uint8_t GetTalkSound() const = 0;
    virtual void OpenTextbox() = 0;
    virtual void ClearTextbox() = 0;
    virtual void DisplayText(uint16_t string_id) = 0;
    virtual void Wait(int frames) = 0;
    virtual void YesNo() = 0;
    virtual std::optional<bool> TakeAnswer() = 0;
    virtual bool Busy() const = 0;
    virtual bool Step(const TextPad& pad) = 0;
    // EB_PrintText's (a behaviour command's, not a script's): ReloadTextbox, then the main string
    // printed at once (PrintStringInstantly), the box up or not. A text that can't: false (the
    // default), nothing queued.
    virtual bool PrintTextInstantly(uint16_t) { return false; }
    virtual bool PrintsInstantly() const { return false; }
    // A text of the engine's own, not one of the ROM's strings (a Lua body's cutscene.say): as
    // DisplayText, LoadTextboxGraphics then the text printed. A textbox that can't: false (the
    // default), nothing queued.
    virtual bool DisplayCustomText(GameText) { return false; }

    // SetUpTextbox (CSA_0058's: textbox.asm): the box emptied and shown, its up bit not set (3
    // frames, or 4 waiting for the block copies). Queued.
    virtual void SetUpTextbox() = 0;
    // SetUpTextDisplay (CSA_0059's): the box hidden and emptied, its up bit not cleared (2 frames,
    // or 3). Queued.
    virtual void SetUpTextDisplay() = 0;
    // g_PrintNumericDwordValue written at once (a CSA's move.l between dialogues), not queued: a
    // queued SetNumber still to run overrides it
    virtual void SetNumberNow(uint32_t value) = 0;
    // ResetTextboxState (LoadGame's): clr.b g_TextboxState, at once. The printer's bit is the up bit;
    // the other, TBS_SHOP_NOMONEY, is the world's (ScriptRam::no_money): its caller clears it beside.
    // Nothing shown changes.
    virtual void ResetTextboxState() = 0;
    // The engine's own, for a run cut off from outside the game (a room left by the debug keys): the
    // requests, the frame operations and the string printing dropped, the box hidden and its up bit
    // cleared, at once (no frames). The text variables (items, number, voice) stay.
    virtual void Abort() = 0;
    // g_Controller1State as the text's input reads left it: the pad of the last frame that read it
    // (UpdateControllerInputs: the input waits, the pauses that A, B or C cut short, the Yes/No
    // prompt's polls), none since ForgetPad. Frames that read nothing (glyphs, scrolls, flushes,
    // Sleep) leave it. (Each such read also adds the pad to g_RNG in the game, ReadControllerInput's
    // entropy, which the engine doesn't for the text's frames: a known gap, docs/assets_format.md's
    // controller_read.)
    virtual std::optional<TextPad> LastPad() const = 0;
    virtual void ForgetPad() = 0;
};

class TextPrinter : public ScriptText
{
public:
    // Glyph buffer (g_ScreenBuffer): 36 columns, one palette index per pixel
    static constexpr int TEXT_COLUMNS = 36;
    static constexpr int BUFFER_WIDTH = TEXT_COLUMNS * 8;
    static constexpr int LINE_HEIGHT = 16;
    static constexpr uint8_t BACKGROUND_COLOUR = 0x0A;
    static constexpr uint8_t DEFAULT_TEXT_COLOUR = 0x0B;
    // VDP sprite coordinates are the screen's + 128
    static constexpr int SPRITE_ORIGIN = 0x80;

    // The strings come from assets (main strings, character, item and menu names), the glyphs from
    // font (16x15, else std::runtime_error), the box from its tilemap (FindTextArea). The rules are
    // the archive's dialogue rules if it has them (AssetSource::GetDialogue), else the US release's
    // (Dialogue::Rules' defaults).
    TextPrinter(std::shared_ptr<const AssetSource> assets, std::shared_ptr<const TextFont> font, TextLayout layout = TextLayout::DIALOGUE);

    void SetRules(const Landstalker::Dialogue::Rules& rules) { this->rules = rules; }
    const Landstalker::Dialogue::Rules& GetRules() const { return rules; }
    TextLayout GetLayout() const { return layout; }
    const TextArea& GetTextArea() const { return area; }

    // Called with each sound the text plays (trap #0): the speaker's voice blips, the prompt's
    // confirm sound
    void SetSoundHandler(std::function<void(uint8_t)> handler) { sound_handler = std::move(handler); }
    // Whether the game has block copies pending (g_PendingBlockCopies), which ClearTextboxTiles waits
    // a frame for where the rules say so (TextboxWaitsForBlockCopies). None: never. (M0: the engine
    // sets none: whether copies are still pending there depends on whether the 68000 has reached
    // the HBlank that empties the queue that frame, cycle timing it has none of; assets_format.md)
    void SetBlockCopiesPending(std::function<bool()> pending) { block_copies_pending = std::move(pending); }
    // Something more that works as A, B or C while it returns true (DialogueBox's keys, on-screen
    // buttons), besides the pad Step is given. Asked once a frame.
    void SetAdvanceInput(std::function<bool()> held) { advance_input = std::move(held); }

    // The requests, run in order (each when the printer gets to it)
    // The speaker as PlayerTalk sets them: g_SpeakerCharId (the first item, which the speaker name
    // code pops) and g_TalkSoundEffect, the box as it is
    void SetSpeaker(uint16_t character, uint8_t sfx);
    void SetTalkSound(uint8_t sfx) override;
    void SetTextItem(unsigned int slot, uint16_t value) override; // g_CurrentTextItem, g_TextItemSlot1-3
    void SetNumber(uint32_t value) override;                       // g_PrintNumericDwordValue
    // LoadTextboxGraphics: the box brought up if it isn't (3 frames, or 4 waiting for the block copies)
    void LoadTextboxGraphics();
    // OpenTextbox: the box cleared, the cursor home, its tilemap copied again (2 frames, or 3), up or not
    void OpenTextbox() override;
    // The engine's own (the debug menu's reopen): OpenTextbox if the box is up, else
    // LoadTextboxGraphics
    void ReopenTextbox();
    // ClearTextbox: the box taken down if it is up (SetUpTextDisplay: 2 frames, or 3)
    void ClearTextbox() override;
    void SetUpTextbox() override;
    void SetUpTextDisplay() override;
    // DisplayText: LoadTextboxGraphics, then the string printed (PrintString, typewriter)
    void DisplayText(uint16_t string_id) override;
    void DisplayText(GameText text);
    bool DisplayCustomText(GameText text) override
    {
        DisplayText(std::move(text));
        return true;
    }
    // Frames waited (Sleep(n) waits n + 1)
    void Wait(int frames) override;
    // YesNoPrompt: Yes and No printed at once on the current line, the arrow cursor beside them
    // until A or C answers where it is (with the confirm sound) or B answers No. Only presses after
    // the prompt starts count (a button held then must be let go first). TakeAnswer gives the answer.
    void YesNo() override;
    // Something of the caller's own, run in order with the requests
    void Call(std::function<void()> action);
    // EB_PrintText: ReloadTextbox (the tiles cleared and copied: a frame, or 2 waiting for the block
    // copies), then main string string_id printed at once (a copy a line), the box up or not
    bool PrintTextInstantly(uint16_t string_id) override;
    bool PrintsInstantly() const override { return true; }

    // The last prompt's answer (true Yes), once: nullopt until it has answered
    std::optional<bool> TakeAnswer() override;

    void SetNumberNow(uint32_t value) override { numeric_value = value; }
    void ResetTextboxState() override { box_up = false; }
    void Abort() override;
    std::optional<TextPad> LastPad() const override { return last_pad; }
    void ForgetPad() override { last_pad.reset(); }

    // Anything queued, printing or prompting
    bool Busy() const override;
    // One frame: runs the queue until something takes the frame (true: it waits for vblank), or
    // there's nothing left (false: idle, and no frame taken)
    bool Step(const TextPad& pad) override;

    // What there is to draw
    const std::vector<uint8_t>& GetBuffer() const { return buffer; }
    int GetBufferHeight() const { return buffer_height; }
    // Whether the buffer changed since the last ClearDirty
    bool IsDirty() const { return buffer_dirty; }
    void ClearDirty() { buffer_dirty = false; }
    bool BoxVisible() const { return box_visible; }
    bool BoxUp() const { return box_up; } // g_TextboxState bit 0
    bool ContinueArrowVisible() const { return arrow_visible; }
    // The Yes/No prompt's arrow (sprite 2) while it shows, in VDP sprite coordinates, and the rules'
    // size and tile word
    struct Cursor
    {
        int x = 0;
        int y = 0;
    };
    std::optional<Cursor> GetYesNoCursor() const;
    // Whether the Yes/No prompt is waiting for its answer
    bool InYesNo() const { return !frame_ops.empty() && frame_ops.front().type == FrameOp::Type::YES_NO; }
    int GetCursorX() const { return cursor_x; }
    // The text variables, as the requests run so far left them
    uint16_t GetTextItem(unsigned int slot) const override { return text_items.at(slot); }
    uint32_t GetNumber() const override { return numeric_value; }
    uint8_t GetTalkSound() const override { return talk_sound_effect; }
    int GetCursorY() const { return cursor_y; }

private:
    // A character fetched from the string: a printable character, or a control handler code
    struct Char
    {
        bool control = false;
        char32_t value = 0;
    };

    // Work that has to happen on a particular frame
    struct FrameOp
    {
        enum class Type { WAIT, PAUSE_OR_INPUT, WAIT_FOR_INPUT, CONTINUE_PROMPT, YES_NO,
                          DRAW_GLYPH, SCROLL_STEP, CLEAR, SHOW, HIDE, SOUND };
        Type type;
        int count = 0;   // WAIT/PAUSE_OR_INPUT: frames left; prompts: wait phase; DRAW_GLYPH: rows; SOUND: the id
        const TextFont::Glyph* glyph = nullptr;
        int x = 0;
        int y = 0;
        uint8_t colour = 0;
    };

    void Queue(std::function<void()> action) { actions.push_back(std::move(action)); }

    // Script layer (scriptfuncs_interpreter.asm, textbox.asm)
    void DoLoadTextboxGraphics();
    void ReloadTextbox();
    void ClearTextboxTiles();

    // String printer (stringprint.asm)
    void StartString(GameText text, bool instant);
    void PrintStep();
    void EndString();
    bool GetNextChar(Char& c);
    void ProcessCharWithWrap(const Char& c);
    void ProcessChar(const Char& c);
    void HandleControl(uint16_t code);
    void TalkTick(const TextFont::Glyph& glyph);
    void DrawGlyph(const TextFont::Glyph& glyph);
    void NewLine();
    void InsertNewline();
    uint16_t PopItem();
    int GetLineHome() const { return talk_mode ? 0x11 : 0x01; }

    // Frame operations
    bool RunFrameOp(FrameOp& op, const TextPad& pad, bool& done);
    // The frame's pad read (UpdateControllerInputs): LastPad
    void ReadPad() { last_pad = frame_pad; }
    bool RunYesNo(FrameOp& op, const TextPad& pad, bool& done);
    void PushWait(int frames);
    void RenderGlyph(const FrameOp& op);
    void ScrollStep();
    void ClearBuffer();
    void UpdateContinueArrow();

    static int MeasureAdvance(const TextFont::Glyph& glyph);

    std::shared_ptr<const AssetSource> assets;
    std::shared_ptr<const TextFont> font;
    TextLayout layout;
    TextArea area;
    Landstalker::Dialogue::Rules rules;

    // Glyph buffer (g_ScreenBuffer), one palette index per pixel: 36 columns by the box's lines
    std::vector<uint8_t> buffer;
    int buffer_height = 0;
    bool buffer_dirty = true;

    // Textbox state
    bool box_up = false;    // g_TextboxState bit 0
    bool box_visible = false;
    bool arrow_visible = false;
    uint8_t arrow_blink = 0; // g_Scratch1800: the continue prompt's and the Yes/No prompt's blink

    // Printer state
    int cursor_x = 1;       // g_TextCursorX
    int cursor_y = 1;       // g_TextCursorY
    uint8_t text_colour = DEFAULT_TEXT_COLOUR; // g_TextColour
    bool talk_mode = false; // g_TextFlags bit 5 (line home $11)
    bool instant = false;   // g_TextFlags bit 0 (PrintStringInstantly)
    uint8_t talk_blip_counter = 0;
    uint8_t talk_sound_effect = 0;
    std::array<uint16_t, 4> text_items{}; // g_CurrentTextItem, g_TextItemSlot1-3
    unsigned int text_item_ptr = 0;
    uint32_t numeric_value = 0;           // g_PrintNumericDwordValue
    bool printing = false;
    bool first_char = false;
    GameText string;
    std::size_t string_pos = 0;
    std::deque<TextChar> inserted;        // g_InsertedString

    // The Yes/No prompt: the arrow (g_VDPSpr02_X/Y), the fresh-press mask (d2), the answer
    bool cursor_shown = false;
    int prompt_x = 0;
    int prompt_y = 0;
    TextPad prompt_mask{};
    std::optional<bool> answer;

    std::deque<FrameOp> frame_ops;
    std::deque<std::function<void()>> actions;
    TextPad frame_pad{};                 // The pad Step was given this frame (not SetAdvanceInput's)
    std::optional<TextPad> last_pad;     // LastPad
    std::function<void(uint8_t)> sound_handler;
    std::function<bool()> block_copies_pending;
    std::function<bool()> advance_input;
};
} // namespace dialogue

#endif // _DIALOGUE_TEXT_PRINTER_H_
