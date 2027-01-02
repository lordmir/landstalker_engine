#include "Hud.h"
#include "state/GameRules.h"
#include <cassert>
#include <format>

static constexpr unsigned int GetHealthSmallHeartsCount(unsigned int health)
{
    return std::min(health, Hud::HP_PER_MEDIUM_HEART / Hud::HP_PER_SMALL_HEART);
}

static constexpr unsigned int GetHealthMediumHeartsCount(unsigned int health)
{
    return health <= Hud::HP_PER_MEDIUM_HEART ? 0U :
        std::min(health - 1, Hud::HP_PER_LARGE_HEART - Hud::HP_PER_MEDIUM_HEART) / Hud::HP_PER_MEDIUM_HEART;
}

static constexpr unsigned int GetHealthLargeHeartsCount(unsigned int health)
{
    return health <= Hud::HP_PER_LARGE_HEART ? 0U : (health - 1) / Hud::HP_PER_LARGE_HEART;
}

static constexpr unsigned int GetHealthSmallHeartsFilled(unsigned int health)
{
    return health == 0U ? 0U : 1 + (health - 1) % (Hud::HP_PER_MEDIUM_HEART / Hud::HP_PER_SMALL_HEART);
}

static constexpr unsigned int GetHealthMediumHeartsFilled(unsigned int health)
{
    const unsigned int medium_heart_health = (health - GetHealthSmallHeartsFilled(health) * Hud::HP_PER_SMALL_HEART) % Hud::HP_PER_LARGE_HEART;
    return health == 0U ? 0U : (medium_heart_health + Hud::HP_PER_MEDIUM_HEART - 1) / Hud::HP_PER_MEDIUM_HEART;
}

static constexpr unsigned int GetHealthLargeHeartsFilled(unsigned int health)
{
    return health == 0U ? 0U : (health - 1) / Hud::HP_PER_LARGE_HEART;
}

ShownLine StatusBarColours(const Palette& palette, const VisualEffect& effect, int level)
{
    ShownLine shown = palette.Shown();
    // Colour 0 is transparent
    for (std::size_t i = 1; i < shown.code.size(); ++i)
    {
        const uint16_t colour = palette.GetGenesisColour(static_cast<unsigned int>(i));
        shown.code[i] = Palette::GenesisToSdlColour(effect.Colour(Palette::Shade(colour, level), VisualEffect::Line::STATUS_BAR));
    }
    // No effect mixes this line's channels (VisualEffect::MixesChannels), so ShowOwn is these two
    shown.shade = [level, tone = EffectTone(effect, VisualEffect::Line::STATUS_BAR)](uint32_t rgba) {
        return ToneRgb(ShadeRgb(rgba, level), tone);
    };
    shown.own = Shaded(shown.own, shown.shade);
    return shown;
}

void Hud::ShowEffect(const VisualEffect& effect, int level)
{
    ui_tiles->Show(StatusBarColours(*palette, effect, level));
}

Hud::Hud(std::shared_ptr<Texture> ui_tiles, std::shared_ptr<Palette> palette, unsigned int x, unsigned int y, unsigned int width, unsigned int height, float x_scale, float y_scale, HudOptions options)
    : UIBox(ui_tiles, palette, x, y, width, height, x_scale, y_scale),
      options(options)
{
    // The base class laid the box out before this class's PrepareTilemap could run
    PrepareTilemap();
}

void Hud::Draw(SDL_Renderer* renderer)
{
    if (state)
    {
        UIBox::Draw(renderer);
    }
}

unsigned int Hud::GetHeartsCap() const
{
    return GameRules::SaturateDigits(~0u, options.heart_digits);
}

Hud::Shown Hud::GetShown() const
{
    Shown values;
    if (!state)
    {
        return values;
    }
    // As the game's HUD shows them: the gold, the hearts of the health and the maximum, and the
    // EkeEke carried (none if never carried), each in its digits; the charge's level of full
    values.gold = GameRules::SaturateDigits(state->gold, options.gold_digits);
    values.hearts = GameRules::SaturateDigits(GameRules::DisplayedHearts(state->health), options.heart_digits);
    values.max_hearts = GameRules::SaturateDigits(GameRules::DisplayedHearts(state->max_health), options.heart_digits);
    const int ekeeke = state->inventory.Quantity(state->rules->hud_item); // Within the items: AssetSource checks it
    values.ekeeke = GameRules::SaturateDigits(static_cast<unsigned int>(std::max(ekeeke, 0)), options.ekeeke_digits);
    values.sword_charge = GameRules::SwordChargeFraction(*state);
    return values;
}

unsigned int Hud::GetMinimumInternalWidthTiles() const
{
    return GetGoldWidth() + GetEkeEkeWidth() + GetHealthDigitsWidth() + GetTotalHeartWidth() + MIN_SWORD_CHARGE_LENGTH;
}

unsigned int Hud::GetSpacedInternalWidthTiles() const
{
    return GetMinimumInternalWidthTiles() + HEALTH_DIGITS_RIGHT_PADDING + HEARTS_RIGHT_PADDING + SWORD_CHARGE_RIGHT_PADDING +
        EKEEKE_RIGHT_PADDING + GOLD_RIGHT_PADDING;
}

void Hud::PrepareTilemap()
{
    // Too narrow for everything (e.g. given what's left of a small window): widen to fit, rather than
    // laying the elements out over each other. Setting the size prepares the tilemap again.
    if (GetInternalWidthTiles() < GetMinimumInternalWidthTiles())
    {
        SetInternalWidthTiles(GetMinimumInternalWidthTiles());
        return;
    }
    // The glyphs' bottom halves are drawn over the bottom border, so the HUD is always one row tall
    if (GetInternalHeightTiles() != HEIGHT_TILES)
    {
        SetInternalHeightTiles(HEIGHT_TILES);
        return;
    }

    // Call base class to setup basic tilemap
    UIBox::PrepareTilemap();
    shown = GetShown();

    // Additional HUD-specific tile preparations can be done here
    // The gaps between the parts, as many as there's room for, the one between the health digits
    // and the EkeEke first, and the one before the gold (which has room in its own digits) last.
    // The sword charge gets whatever is left.
    unsigned int spare = GetInternalWidthTiles() - GetMinimumInternalWidthTiles();
    const auto take = [&spare](unsigned int tiles)
    {
        const unsigned int given = std::min(tiles, spare);
        spare -= given;
        return given;
    };
    const unsigned int health_digits_padding = take(HEALTH_DIGITS_RIGHT_PADDING);
    const unsigned int hearts_padding = take(HEARTS_RIGHT_PADDING);
    const unsigned int sword_charge_padding = take(SWORD_CHARGE_RIGHT_PADDING);
    const unsigned int ekeeke_padding = take(EKEEKE_RIGHT_PADDING);
    const unsigned int gold_padding = take(GOLD_RIGHT_PADDING);
    auto col = RenderGold(GetInternalWidthTiles() - gold_padding);
    col = RenderEkeEke(col - ekeeke_padding);
    col = RenderHealthDigits(col - health_digits_padding);
    col = RenderHealthHearts(col - hearts_padding);
    col = RenderSwordCharge(BORDER_WIDTH, col - sword_charge_padding - BORDER_WIDTH);
}

unsigned int Hud::GetGoldWidth() const
{
    return options.gold_digits + 1; // Num digits + 1 tile for symbol
}

unsigned int Hud::GetEkeEkeWidth() const
{
    return options.ekeeke_digits + 2; // Num digits + 2 tiles for symbol
}

unsigned int Hud::GetHealthDigitsWidth() const
{
    return options.heart_digits * 2 + 1; // current health digits + slash + max health digits
}

unsigned int Hud::GetHealthSmallHeartsWidth() const
{
    return (GetHealthSmallHeartsCount(GetHeartsCap()) + 1) / 2;
}

unsigned int Hud::GetHealthMediumHeartsWidth() const
{
    const unsigned int num_medium_hearts = GetHealthMediumHeartsCount(GetHeartsCap());
    return num_medium_hearts == 0 ? 0U : num_medium_hearts + 1U;
}

unsigned int Hud::GetHealthLargeHeartsWidth() const
{
    return GetHealthLargeHeartsCount(GetHeartsCap()) * 2U;
}

unsigned int Hud::GetTotalHeartWidth() const
{
    return GetHealthSmallHeartsWidth() + GetHealthMediumHeartsWidth() + GetHealthLargeHeartsWidth();
}

unsigned int Hud::RenderSwordCharge(unsigned int col, unsigned int length)
{
    assert(length >= MIN_SWORD_CHARGE_LENGTH); // Minimum length to render sword charge
    Tile(col, 1) = static_cast<unsigned int>(Tiles::SWORD_HILT_LEFT);
    Tile(col + 1, 0) = static_cast<unsigned int>(Tiles::SWORD_HILT_TOP);
    Tile(col + 1, 1) = static_cast<unsigned int>(Tiles::SWORD_HILT_MIDDLE);
    Tile(col + 1, 2) = static_cast<unsigned int>(Tiles::SWORD_HILT_BOTTOM);

    const int body_segments = std::max(static_cast<int>(length) - 3, 0);
    const int max_pixels = body_segments * 8 + 2; // 8 pixels per segment + 2 for tip
    // Rounded down, as the game shows the meter's high byte: the tip only shows fully charged once
    // the charge is full (the epsilon keeps exact fractions, e.g. 0.5 of 50 px, from losing a pixel)
    const int charge_pixels = std::clamp(static_cast<int>(shown.sword_charge * max_pixels + 1e-9), 0, max_pixels);
    const int full_segments = (charge_pixels - 1) / 8;
    const int partial_segment = (charge_pixels - 1) % 8;

    for(int i = 0; i < body_segments; ++i)
    {
        unsigned int tile_index = static_cast<unsigned int>(Tiles::SWORD_CHARGE_BODY_0);
        if(charge_pixels > 0)
        {
            if(i < full_segments)
            {
                tile_index += 9;
            }
            else if(i == full_segments)
            {
                tile_index += partial_segment + 1;
            }
        }
        Tile(col + i + 2, 1) = tile_index;
    }
    // The tip's two pixels fill last: TIP_1 one short of full, TIP_2 (fully charged) at full
    Tiles tip = Tiles::SWORD_CHARGE_TIP_0;
    if(charge_pixels == max_pixels)
    {
        tip = Tiles::SWORD_CHARGE_TIP_2;
    }
    else if(charge_pixels == max_pixels - 1)
    {
        tip = Tiles::SWORD_CHARGE_TIP_1;
    }
    Tile(col + length - 1, 1) = static_cast<unsigned int>(tip);
    return col + length;
}

unsigned int Hud::RenderHealthDigits(unsigned int col)
{
    const unsigned int health_digits = options.heart_digits;
    const unsigned int start_col = col - health_digits * 2 - 1; // current health digits + slash + max health digits
    std::string health_str = std::format("{0:>{2}}/{1:>{2}}", shown.hearts, shown.max_hearts, health_digits);
    unsigned int cur_col = start_col;
    for (char c : health_str)
    {
        unsigned int tile_top = static_cast<unsigned int>(Tiles::C0_TOP);
        unsigned int tile_bottom = static_cast<unsigned int>(Tiles::C0_BOTTOM);
        if (c >= '0' && c <= '9')
        {
            tile_top += static_cast<unsigned int>(c - '0');
            tile_bottom += static_cast<unsigned int>(c - '0');
            Tile(cur_col, 1) = tile_top;
            Tile(cur_col, 2) = tile_bottom;
        }
        else if (c == '/')
        {
            Tile(cur_col, 1) = static_cast<unsigned int>(Tiles::SLASH_TOP);
            Tile(cur_col, 2) = static_cast<unsigned int>(Tiles::SLASH_BOTTOM);
        }
        ++cur_col;
    }
    return start_col;
}

unsigned int Hud::RenderHealthHearts(unsigned int col)
{
    col = RenderHealthSmallHearts(col);
    col = RenderHealthMediumHearts(col);
    col = RenderHealthLargeHearts(col);
    return col;
}

unsigned int Hud::RenderHealthSmallHearts(unsigned int col)
{
    const unsigned int num_small_hearts = GetHealthSmallHeartsCount(shown.max_hearts);
    const unsigned int filled_small_hearts = GetHealthSmallHeartsFilled(shown.hearts);
    const unsigned int small_hearts_width = GetHealthSmallHeartsWidth();

    for(unsigned int i = 0; i < small_hearts_width; ++i)
    {
        // Left to right: heart 1 next to the medium hearts, as in the game
        unsigned int cur_col = col - small_hearts_width + i;
        bool top_heart_filled = i < filled_small_hearts;
        bool bottom_heart_filled = (i + small_hearts_width) < filled_small_hearts;
        if(i >= num_small_hearts)
        {
            break;
        }
        else if(i + small_hearts_width >= num_small_hearts) // Single heart
        {
            Tile(cur_col, 1) = {static_cast<int>(top_heart_filled ? Tiles::SMALL_HEART_SINGLE_TOP_ROW_FULL : Tiles::SMALL_HEART_SINGLE_TOP_ROW_EMPTY), false, false};
        }
        else
        {
            Tile(cur_col, 1) = {static_cast<int>(top_heart_filled ? Tiles::SMALL_HEART_DOUBLE_TOP_ROW_FULL : Tiles::SMALL_HEART_DOUBLE_TOP_ROW_EMPTY), false, false};
            Tile(cur_col, 2) = {static_cast<int>(bottom_heart_filled ? Tiles::SMALL_HEART_BOTTOM_ROW_FULL : Tiles::SMALL_HEART_BOTTOM_ROW_EMPTY), false, false};
        }
    }

    return col - small_hearts_width;
}

unsigned int Hud::RenderHealthMediumHearts(unsigned int col)
{
    const unsigned int num_medium_hearts = GetHealthMediumHeartsCount(shown.max_hearts);
    const unsigned int filled_medium_hearts = GetHealthMediumHeartsFilled(shown.hearts);
    const unsigned int medium_hearts_width = GetHealthMediumHeartsWidth();

    if(num_medium_hearts > 0)
    {
        unsigned int cur_col = col - num_medium_hearts - 1;
        bool heart_filled = num_medium_hearts == filled_medium_hearts;
        Texture::Tile tl = {static_cast<int>(heart_filled ? Tiles::MEDIUM_HEART_TOP_LEFT_FULL : Tiles::MEDIUM_HEART_TOP_LEFT_EMPTY), false, false};
        Texture::Tile tr = {static_cast<int>(heart_filled ? Tiles::MEDIUM_HEART_BOTTOM_LEFT_FULL : Tiles::MEDIUM_HEART_BOTTOM_LEFT_EMPTY), false, false};
        Tile(cur_col, 1) = tl;
        Tile(cur_col, 2) = tr;
        ++cur_col;
        for(unsigned int i = num_medium_hearts; i > 1; --i)
        {
            bool right_heart_filled = filled_medium_hearts >= i - 1;
            if(heart_filled)
            {
                Tile(cur_col, 1) = {static_cast<int>(Tiles::MEDIUM_HEART_TOP_OVERLAPPING_BOTH_FULL), false, false};
                Tile(cur_col, 2) = {static_cast<int>(Tiles::MEDIUM_HEART_BOTTOM_OVERLAPPING_BOTH_FULL), false, false};
            }
            else if (right_heart_filled)
            {
                Tile(cur_col, 1) = {static_cast<int>(Tiles::MEDIUM_HEART_TOP_OVERLAPPING_ONE_FULL), false, false};
                Tile(cur_col, 2) = {static_cast<int>(Tiles::MEDIUM_HEART_BOTTOM_OVERLAPPING_ONE_FULL), false, false};
            }
            else
            {
                Tile(cur_col, 1) = {static_cast<int>(Tiles::MEDIUM_HEART_TOP_OVERLAPPING_BOTH_EMPTY), false, false};
                Tile(cur_col, 2) = {static_cast<int>(Tiles::MEDIUM_HEART_BOTTOM_OVERLAPPING_BOTH_EMPTY), false, false};
            }
            heart_filled = right_heart_filled;
            ++cur_col;
        }
        tl = {static_cast<int>(heart_filled ? Tiles::MEDIUM_HEART_RIGHT_EDGE_TOP_FULL : Tiles::MEDIUM_HEART_RIGHT_EDGE_TOP_EMPTY), false, false};
        tr = {static_cast<int>(heart_filled ? Tiles::MEDIUM_HEART_RIGHT_EDGE_BOTTOM_FULL : Tiles::MEDIUM_HEART_RIGHT_EDGE_BOTTOM_EMPTY), false, false};
        Tile(cur_col, 1) = tl;
        Tile(cur_col, 2) = tr;
        ++cur_col;
    }

    return col - medium_hearts_width;
}

unsigned int Hud::RenderHealthLargeHearts(unsigned int col)
{
    const unsigned int num_large_hearts = GetHealthLargeHeartsCount(shown.max_hearts);
    const unsigned int filled_large_hearts = GetHealthLargeHeartsFilled(shown.hearts);
    const unsigned int large_hearts_width = GetHealthLargeHeartsWidth();

    unsigned int cur_col = col - 2;
    for(unsigned int i = 0; i < num_large_hearts; ++i)
    {
        bool heart_filled = i < filled_large_hearts;
        // The right half is the left half mirrored (UpdateBigHeartHUD)
        const auto top = static_cast<int>(heart_filled ? Tiles::LARGE_HEART_FULL_TOP_LEFT : Tiles::LARGE_HEART_EMPTY_TOP_LEFT);
        const auto bottom = static_cast<int>(heart_filled ? Tiles::LARGE_HEART_FULL_BOTTOM_LEFT : Tiles::LARGE_HEART_EMPTY_BOTTOM_LEFT);
        Tile(cur_col, 1) = {top, false, false};
        Tile(cur_col + 1, 1) = {top, false, true};
        Tile(cur_col, 2) = {bottom, false, false};
        Tile(cur_col + 1, 2) = {bottom, false, true};
        cur_col -= 2;
    }
    return col - large_hearts_width;
}

unsigned int Hud::RenderEkeEke(unsigned int col)
{
    const unsigned int start_col = col - options.ekeeke_digits - 2; // symbol + dash + digits

    Tile(start_col, 1) = static_cast<unsigned int>(Tiles::EKEEKE_SYM_TOP);
    Tile(start_col, 2) = static_cast<unsigned int>(Tiles::EKEEKE_SYM_BOTTOM);
    Tile(start_col + 1, 1) = static_cast<unsigned int>(Tiles::DASH);

    std::string ekeeke_str = std::to_string(shown.ekeeke);
    unsigned int cur_col = start_col + 2;
    for (char c : ekeeke_str)
    {
        unsigned int tile_top = static_cast<unsigned int>(Tiles::C0_TOP);
        unsigned int tile_bottom = static_cast<unsigned int>(Tiles::C0_BOTTOM);
        if (c >= '0' && c <= '9')
        {
            tile_top += static_cast<unsigned int>(c - '0');
            tile_bottom += static_cast<unsigned int>(c - '0');
            Tile(cur_col, 1) = tile_top;
            Tile(cur_col, 2) = tile_bottom;
        }
        ++cur_col;
    }
    return start_col;
}

unsigned int Hud::RenderGold(unsigned int col)
{
    const unsigned int start_col = col - options.gold_digits;

    Tile(col, 1)= static_cast<unsigned int>(Tiles::GOLD_SYM_TOP);
    Tile(col, 2) = static_cast<unsigned int>(Tiles::GOLD_SYM_BOTTOM);

    std::string gold_str = std::to_string(shown.gold);
    unsigned int cur_col = col - gold_str.length();
    for (char c : gold_str)
    {
        unsigned int tile_top = static_cast<unsigned int>(Tiles::C0_TOP);
        unsigned int tile_bottom = static_cast<unsigned int>(Tiles::C0_BOTTOM);
        if (c >= '0' && c <= '9')
        {
            tile_top += static_cast<unsigned int>(c - '0');
            tile_bottom += static_cast<unsigned int>(c - '0');
            Tile(cur_col, 1) = tile_top;
            Tile(cur_col, 2) = tile_bottom;
        }
        ++cur_col;
    }
    return start_col;
}
