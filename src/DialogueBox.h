#ifndef _DIALOGUE_BOX_H_
#define _DIALOGUE_BOX_H_

#include "Drawable.h"
#include "AssetSource.h"
#include "GameText.h"
#include "TextFont.h"
#include "Graphics.h"
#include "Palette.h"
#include "Texture.h"
#include "VisualEffect.h"
#include "dialogue/TextPrinter.h"

#include <SDL3/SDL_scancode.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

// The in-game dialogue textbox: draws a dialogue::TextPrinter (the port of the original text
// engine, code/text/stringprint.asm, glyphrender.asm, textbox.asm, the Yes/No prompt and the
// textbox side of the script interpreter), which it owns.
//
// The box is laid out by its tilemap: in-game the 3-line TextBoxTilemap, drawn whole; with a menu
// open the 2-line text area of InventoryTextBoxTilemap, printed into the menu's own textbox (Layout).
//
// The printer runs a frame at a time: from OnTick (60Hz) while the box ticks itself (the default),
// else from whoever runs the game's frozen frames (the script and cutscene runners, through
// GetPrinter: see SetSelfTicking). The requests below are the printer's, queued and run in order.
class DialogueBox : public Drawable
{
public:
    using Layout = dialogue::TextLayout;
    using TextArea = dialogue::TextArea;

    DialogueBox(std::shared_ptr<Graphics> graphics, std::shared_ptr<const AssetSource> assets,
        std::shared_ptr<const TextFont> font, std::shared_ptr<Texture> ui_tiles, std::shared_ptr<Palette> palette,
        float x = 0.0f, float y = 0.0f, float scale = 2.0f, Layout layout = Layout::DIALOGUE);
    ~DialogueBox() override;

    // Script actions, run in the order queued
    // The speaker as PlayerTalk sets them: g_SpeakerCharId (the first item, which the speaker name
    // code pops) and g_TalkSoundEffect (GetSpeakerSfx's, from the room's sprite), the box as it is
    void SetSpeaker(uint16_t character, uint8_t sfx);
    void SetTextItem(unsigned int slot, uint16_t value); // Actions 0-3: names/items popped by the string
    void SetNumber(uint32_t value);                   // Action 4: value printed by the number code
    void DisplayText(uint16_t string_id);             // Print a main string, opening the box if needed
    void DisplayText(GameText text);                  // Print text written for the engine, likewise
    void CloseTextbox();                              // Script word bit 14 (ClearTextbox)
    // The box cleared, the cursor home, and shown if it wasn't (the engine's reopen: see
    // TextPrinter::ReopenTextbox; the game's OpenTextbox is the printer's)
    void OpenTextbox();

    // No script actions queued and nothing being printed
    bool IsIdle() const;

    // The printer the box draws
    dialogue::TextPrinter& GetPrinter() { return *printer; }
    const dialogue::TextPrinter& GetPrinter() const { return *printer; }
    // Whether OnTick runs the printer's frame (true, the default), or something else does
    void SetSelfTicking(bool self) { self_ticking = self; }

    // The keys that work as the game's A, B and C buttons: going on past prompts and pauses. Z, X,
    // C, Return and Space unless set.
    void SetAdvanceKeys(std::vector<SDL_Scancode> keys) { advance_keys = std::move(keys); }
    // Something else that works as those buttons while it returns true, as well as the keys (e.g.
    // on-screen buttons). Asked once a tick.
    void SetAdvanceInput(std::function<bool()> held) { advance_input = std::move(held); }

    // Called with the speaker's sound effect id for each voice blip (and the prompts' sounds)
    void SetTalkBlipHandler(std::function<void(uint8_t)> handler) { printer->SetSoundHandler(std::move(handler)); }

    // The box's tilemap's size, drawn or not, in view units
    float GetWidthPixels() const;
    float GetHeightPixels() const;
    const TextArea& GetTextArea() const { return printer->GetTextArea(); }
    Layout GetLayout() const { return layout; }
    void SetPosition(float x, float y) { this->x = x; this->y = y; }
    // (M0) The game's textbox sprite mask while the in-game box is drawn (the rules'
    // textbox_sprite_mask_y, TextBoxSprites' sprite 4: SetTextboxHInt arms masking sprites 4 and 6,
    // which hide every later sprite on their lines, to the screen's bottom, textbox.asm:43-62): the
    // first line no sprite shows on, in view units, the box at the view's bottom as the game's is at
    // the screen's (screen_height, the game's: the line's distance from the bottom kept). None while
    // no box is drawn, or in a menu's layout.
    std::optional<float> GetSpriteMaskTop(int screen_height) const;

    // Show the box in the status bar's colours as an effect and a fade have them (StatusBarColours,
    // as the HUD's: Hud::ShowEffect): the in-game box is the window plane's, in palette line 3, its
    // frame, its text and its prompts' arrows alike, so a fade of all 64 colours (the inn's
    // FadeToBlack, the box still up) fades all of it
    void ShowEffect(const VisualEffect& effect, int level = 0);

    void OnTick(unsigned int total_ticks) override;
    void Draw(SDL_Renderer* renderer) override;

private:
    bool ReadABCButtons() const;
    void UpdateBufferTexture(SDL_Renderer* renderer);
    static std::unique_ptr<Texture> LoadArrow(std::shared_ptr<Graphics> graphics, const AssetSource& assets,
                                              const char* name, const Palette& palette);

    std::shared_ptr<Graphics> graphics;
    std::shared_ptr<Texture> ui_tiles;
    std::shared_ptr<Palette> palette;
    std::unique_ptr<dialogue::TextPrinter> printer;
    std::unique_ptr<Texture> arrow;       // DownArrowGfx: the continue prompt
    std::unique_ptr<Texture> right_arrow; // RightArrowGfx: the Yes/No prompt's cursor
    Layout layout;
    TilemapData tilemap;
    float x;
    float y;
    float scale;
    bool self_ticking = true;

    SDL_Texture* buffer_texture = nullptr;
    std::vector<SDL_Color> shown_colours; // ShowEffect's (none: the palette's own)
    bool recoloured = false;              // The text's colours changed since the buffer was last drawn

    std::vector<SDL_Scancode> advance_keys{SDL_SCANCODE_Z, SDL_SCANCODE_X, SDL_SCANCODE_C, SDL_SCANCODE_RETURN, SDL_SCANCODE_SPACE};
    std::function<bool()> advance_input;
};

#endif // _DIALOGUE_BOX_H_
