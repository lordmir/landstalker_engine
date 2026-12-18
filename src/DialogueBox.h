#ifndef _DIALOGUE_BOX_H_
#define _DIALOGUE_BOX_H_

#include "Drawable.h"
#include "AssetSource.h"
#include "GameText.h"
#include "TextFont.h"
#include "Graphics.h"
#include "Palette.h"
#include "Texture.h"

#include <SDL3/SDL_scancode.h>

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <vector>

// The in-game dialogue textbox: a port of the original text engine (code/text/stringprint.asm,
// glyphrender.asm, textbox.asm and the textbox side of the script interpreter).
//
// As in the original, text is drawn glyph by glyph into a pixel buffer of 36 8px columns by the
// box's 16px lines in typewriter fashion, one character per frame, with proportional spacing
// measured from the font, per-character wrapping, an animated scroll when the box is full, and the
// control codes for speaker/item names, numbers, prompts and pauses. The box is laid out by its
// tilemap: in-game the 3-line TextBoxTilemap, drawn whole; with a menu open the 2-line text area of
// InventoryTextBoxTilemap, printed into the menu's own textbox (Layout).
//
// Text is GameText - characters rather than a ROM's character codes - and glyphs are looked up by
// character in the merged main font (TextFont), so the box prints the engine's own text and any
// release's strings alike. The printer itself follows the US release: the other releases' differences
// (e.g. where the speaker's name goes) aren't ported yet.
//
// The original prints synchronously, waiting for vblank between steps. Here every step that waits
// is queued as a frame operation and run from OnTick (60Hz), so the timing matches frame for frame.
// Script-level actions (cf. ProcessScriptWord) are queued too and run in order once the box is idle.
class DialogueBox : public Drawable
{
public:
    // The game's two textboxes (LoadTextboxTilemap, which picks by whether a menu is open)
    enum class Layout
    {
        DIALOGUE, // TextBoxTilemap's 3 lines, with its frame
        MENU,     // InventoryTextBoxTilemap's 2 lines: only the text and the continue prompt are
                  // drawn, the frame being the menu's own textbox
    };
    // Where the text goes in the box (its tilemap's glyph-buffer tiles) and the continue prompt, in
    // game pixels from the box's top left
    struct TextArea
    {
        int x = 0, y = 0;
        int columns = 0, lines = 0; // 8px columns, 16px lines
        int arrow_x = 0, arrow_y = 0;
    };

    DialogueBox(std::shared_ptr<Graphics> graphics, std::shared_ptr<const AssetSource> assets,
        std::shared_ptr<const TextFont> font, std::shared_ptr<Texture> ui_tiles, std::shared_ptr<Palette> palette,
        float x = 0.0f, float y = 0.0f, float scale = 2.0f, Layout layout = Layout::DIALOGUE);
    ~DialogueBox() override;

    // Script actions, run in the order queued
    void SwitchSpeaker(uint16_t character);           // Action 6: new speaker, box cleared
    void SetTextItem(unsigned int slot, uint16_t value); // Actions 0-3: names/items popped by the string
    void SetNumber(uint32_t value);                   // Action 4: value printed by the number code
    void DisplayText(uint16_t string_id);             // Print a main string, opening the box if needed
    void DisplayText(GameText text);                  // Print text written for the engine, likewise
    void CloseTextbox();                              // Script word bit 14
    void Sleep(unsigned int frames);

    // No script actions queued and nothing being printed
    bool IsIdle() const;

    // The keys that work as the game's A, B and C buttons: going on past prompts and pauses. Z, X,
    // C, Return and Space unless set.
    void SetAdvanceKeys(std::vector<SDL_Scancode> keys) { advance_keys = std::move(keys); }
    // Something else that works as those buttons while it returns true, as well as the keys (e.g.
    // on-screen buttons). Asked once a tick.
    void SetAdvanceInput(std::function<bool()> held) { advance_input = std::move(held); }

    // Called with the speaker's sound effect id for each voice blip
    void SetTalkBlipHandler(std::function<void(uint8_t)> handler) { talk_blip_handler = std::move(handler); }

    // The box's tilemap's size, drawn or not, in view units
    float GetWidthPixels() const;
    float GetHeightPixels() const;
    const TextArea& GetTextArea() const { return area; }
    Layout GetLayout() const { return layout; }
    void SetPosition(float x, float y) { this->x = x; this->y = y; }

    void OnTick(unsigned int total_ticks) override;
    void Draw(SDL_Renderer* renderer) override;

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
        enum class Type { WAIT, PAUSE_OR_INPUT, WAIT_FOR_INPUT, CONTINUE_PROMPT,
                          DRAW_GLYPH, SCROLL_STEP, CLEAR, SHOW, HIDE, TALK_BLIP };
        Type type;
        int count = 0;   // WAIT/PAUSE_OR_INPUT: frames left; prompts: wait phase; DRAW_GLYPH: rows
        const TextFont::Glyph* glyph = nullptr;
        int x = 0;
        int y = 0;
        uint8_t colour = 0;
    };

    // Script layer (scriptfuncs_interpreter.asm)
    void LoadTextboxGraphics();
    void ReloadTextbox();

    // String printer (stringprint.asm)
    void StartString(GameText text);
    void PrintStep();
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
    bool RunFrameOp(FrameOp& op, bool abc_held, bool& done);
    void PushWait(int frames);
    void RenderGlyph(const FrameOp& op);
    void ScrollStep();
    void ClearBuffer();
    void UpdateContinueArrow();
    bool ReadABCButtons() const;

    static int MeasureAdvance(const TextFont::Glyph& glyph);
    void UpdateBufferTexture(SDL_Renderer* renderer);

    std::shared_ptr<Graphics> graphics;
    std::shared_ptr<const AssetSource> assets;
    std::shared_ptr<const TextFont> font;
    std::shared_ptr<Texture> ui_tiles;
    std::shared_ptr<Palette> palette;
    std::unique_ptr<Texture> arrow;
    Layout layout;
    TilemapData tilemap;
    TextArea area;
    float x;
    float y;
    float scale;

    // Glyph buffer (g_ScreenBuffer), one palette index per pixel: 36 columns by the box's lines
    std::vector<uint8_t> buffer;
    int buffer_height = 0;
    bool buffer_dirty = true;
    SDL_Texture* buffer_texture = nullptr;

    // Textbox state
    bool box_up = false;    // g_TextboxState bit 0
    bool box_visible = false;
    bool arrow_visible = false;
    uint8_t arrow_blink = 0;

    // Printer state
    int cursor_x = 1;       // g_TextCursorX
    int cursor_y = 1;       // g_TextCursorY
    uint8_t text_colour;    // g_TextColour
    bool talk_mode = false; // g_TextFlags bit 5 (line home $11)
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

    std::deque<FrameOp> frame_ops;
    std::deque<std::function<void()>> script;
    std::function<void(uint8_t)> talk_blip_handler;
    std::vector<SDL_Scancode> advance_keys{SDL_SCANCODE_Z, SDL_SCANCODE_X, SDL_SCANCODE_C, SDL_SCANCODE_RETURN, SDL_SCANCODE_SPACE};
    std::function<bool()> advance_input;
};

#endif // _DIALOGUE_BOX_H_
