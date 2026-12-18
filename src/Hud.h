#ifndef _HUD_H_
#define _HUD_H_

#include "UIBox.h"
#include "VisualEffect.h"
#include <algorithm>

class Hud : public UIBox
{
public:
    Hud(std::shared_ptr<Texture> ui_tiles, std::shared_ptr<Palette> palette, unsigned int x = 0, unsigned int y = 0, unsigned int width = 38, unsigned int height = 1, float x_scale = 2.0f, float y_scale = 2.0f);
    virtual ~Hud() = default;

    void SetCurrentEkeeke(unsigned int ekeeke) { current_ekeeke = ekeeke; }
    unsigned int GetCurrentEkeeke() const { return current_ekeeke; }
    void SetMagicSwordCharge(double charge) { magic_sword_charge = charge; }
    double GetMagicSwordCharge() const { return magic_sword_charge; }
    void SetGold(unsigned int g) { gold = std::max(0U, g); }
    unsigned int GetGold() const { return gold; }
    void SetCurrentHealth(unsigned int health) { current_health = health; }
    unsigned int GetCurrentHealth() const { return current_health; }
    void SetMaxHealth(unsigned int health) { max_health = health; }
    unsigned int GetMaxHealth() const { return max_health; }

    static constexpr unsigned int GOLD_CAP = 99999;
    static constexpr unsigned int HEALTH_CAP = 200;
    static constexpr unsigned int HEARTS_CAP = 200;
    static constexpr unsigned int EKEEKE_CAP = 99;
    static constexpr unsigned int HP_PER_SMALL_HEART = 1;
    static constexpr unsigned int HP_PER_MEDIUM_HEART = 10;
    static constexpr unsigned int HP_PER_LARGE_HEART = 50;
    // Show its colours as an effect has them (the Nole warp's whitening covers the status bar too:
    // see VisualEffect::Line::STATUS_BAR)
    void ShowEffect(const VisualEffect& effect);
    // The narrowest the HUD can be and still fit everything (at the caps), without the gaps between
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

    unsigned int current_ekeeke = 0;
    double magic_sword_charge = 0.0;
    unsigned int gold = 0;
    unsigned int current_health = 0;
    unsigned int max_health = 0;
};

#endif // _HUD_H_