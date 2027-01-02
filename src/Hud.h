#ifndef _HUD_H_
#define _HUD_H_

#include "UIBox.h"
#include "VisualEffect.h"
#include "state/GameState.h"
#include <algorithm>
#include <memory>
#include <vector>

// How many digits the HUD shows each number in: a number that needs more shows as all nines, as the
// game's do (GameRules::SaturateDigits). The defaults are the game's (RefreshGoldHUD,
// UpdateCurrentHealthHUD and RefreshMaxHealthHUD, UpdateEkeEkeHUD: hud.asm), which its HUD's tiles
// have room for; more can be asked for, to see past the game's limits. The hearts' gauge shows as
// many hearts as heart_digits can count.
struct HudOptions
{
    unsigned int gold_digits = 4;
    unsigned int heart_digits = 2;
    unsigned int ekeeke_digits = 1;
};

// The status bar's palette (StatusBarPal: palette line 3, which the HUD and the textbox, the window
// plane's, are drawn in) as the screen shows it: its colours under an effect (VisualEffect::Line::
// STATUS_BAR: the Nole warp's whitening) and a fade of all 64 colours (level: see
// RoomView::SetColourState; FadeToBlack's and the white fades', RoomSession::GetStatusBarDarkness:
// the room fades' 58 leave line 3's 10-15 as they are). Colour 0 stays transparent. Its own colours and
// an image's (StatusBarGfx's, the arrows') follow the same rule (docs/assets_format.md, Palettes).
ShownLine StatusBarColours(const Palette& palette, const VisualEffect& effect, int level);

// The status bar along the top of the screen: the sword's charge, the hearts (current and maximum,
// as a gauge and in digits), the EkeEke carried (the count of the state's GameStateRules::hud_item,
// UpdateEkeEkeHUD's) and the gold, read from the game's state as it is drawn. With no state it
// shows nothing.
class Hud : public UIBox
{
public:
    Hud(std::shared_ptr<Texture> ui_tiles, std::shared_ptr<Palette> palette, unsigned int x = 0, unsigned int y = 0, unsigned int width = 38, unsigned int height = 1, float x_scale = 2.0f, float y_scale = 2.0f, HudOptions options = {});
    virtual ~Hud() = default;

    // The state shown (null: nothing), read each time the HUD is drawn
    void SetState(std::shared_ptr<const GameState> shown) { state = std::move(shown); }
    virtual void Draw(SDL_Renderer* renderer) override;

    // The gauge's layout: a small heart for each of the first 10 hearts, a medium one for each 10
    // up to 50, and a large one for each 50 past that
    static constexpr unsigned int HP_PER_SMALL_HEART = 1;
    static constexpr unsigned int HP_PER_MEDIUM_HEART = 10;
    static constexpr unsigned int HP_PER_LARGE_HEART = 50;
    // Show its colours as an effect and a fade have them (StatusBarColours), on its tiles (which the
    // textbox's frame, the FPS box and the menus are drawn from too)
    void ShowEffect(const VisualEffect& effect, int level = 0);
    // The narrowest the HUD can be and still fit everything (all its digits), without the gaps between
    // its parts: it widens itself to this. (It fits the narrowest view, the Mega Drive's 320 pixels.)
    unsigned int GetMinimumInternalWidthTiles() const;
    // And with every gap between the parts
    unsigned int GetSpacedInternalWidthTiles() const;
protected:
    virtual void PrepareTilemap() override;
private:
    unsigned int GetGoldWidth() const;
    unsigned int GetEkeEkeWidth() const;
    unsigned int GetHealthDigitsWidth() const;
    unsigned int GetHealthSmallHeartsWidth() const;
    unsigned int GetHealthMediumHeartsWidth() const;
    unsigned int GetHealthLargeHeartsWidth() const;
    unsigned int GetTotalHeartWidth() const;

    unsigned int RenderSwordCharge(unsigned int col, unsigned int length);
    unsigned int RenderHealthDigits(unsigned int col);
    unsigned int RenderHealthHearts(unsigned int col);
    unsigned int RenderHealthSmallHearts(unsigned int col);
    unsigned int RenderHealthMediumHearts(unsigned int col);
    unsigned int RenderHealthLargeHearts(unsigned int col);
    unsigned int RenderEkeEke(unsigned int col);
    unsigned int RenderGold(unsigned int col);

    // Gaps between the elements, as in the game: one blank column between the numbers, none between
    // the sword gauge and the hearts (the gauge takes up any space left over)
    static constexpr unsigned int GOLD_RIGHT_PADDING = 0;
    static constexpr unsigned int EKEEKE_RIGHT_PADDING = 1;
    static constexpr unsigned int HEALTH_DIGITS_RIGHT_PADDING = 1;
    static constexpr unsigned int HEARTS_RIGHT_PADDING = 0;
    static constexpr unsigned int SWORD_CHARGE_RIGHT_PADDING = 0;
    static constexpr unsigned int MIN_SWORD_CHARGE_LENGTH = 4;
    // Tile(x, y) counts the border: the first internal column is x = 1
    static constexpr unsigned int BORDER_WIDTH = 1;
    static constexpr unsigned int HEIGHT_TILES = 1; // One row, plus the borders the glyphs' bottom halves overlap

    // The numbers shown, from the state (all 0 without one), each as the HUD's digits show it
    struct Shown
    {
        unsigned int gold = 0;
        unsigned int ekeeke = 0;
        unsigned int hearts = 0;     // GameRules::DisplayedHearts of the health
        unsigned int max_hearts = 0; // And of the maximum
        double sword_charge = 0.0;   // 0 to 1
    };
    Shown GetShown() const;
    // The most hearts the gauge and the digits show
    unsigned int GetHeartsCap() const;

    HudOptions options;
    std::shared_ptr<const GameState> state;
    Shown shown; // As PrepareTilemap last drew it
};

#endif // _HUD_H_