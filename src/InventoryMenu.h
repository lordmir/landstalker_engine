#pragma once

#include "Drawable.h"
#include "VarWidthFont.h"
#include "AssetSource.h"
#include "Player.h"

#include <map>

class TextFont;

// Each grid remembers its cursor across visits. Game time stops while the menu is open.
class InventoryMenu : public Drawable
{
public:
    InventoryMenu(std::shared_ptr<Graphics> graphics, const AssetSource& assets, const TextFont& glyphs,
                  const TextFont& main, std::shared_ptr<Texture> tiles);
    Player::Equipment GetEquipment() const;
    // Missing ids have never been collected. A zero count keeps the slot visible.
    void SetUseStock(const std::map<uint8_t, int>& quantities);
    void SetTop(unsigned int view_units);
    bool IsOpen() const { return open; }
    int Tick(const Joypad& pad, bool can_open); // sound command, or zero
    void Draw(SDL_Renderer* renderer) override;

private:
    struct Item
    {
        uint8_t id;
        std::string name;
        int icon;
        int quantity;
        bool stackable;
    };
    void Layout();
    void DrawUse(SDL_Renderer* renderer);
    void DrawEquip(SDL_Renderer* renderer);
    void DrawCursor(SDL_Renderer* renderer, int x, int y, int size);
    void DrawIcon(SDL_Renderer* renderer, const Item& item, int x, int y, int size, bool dim);
    void DrawName(SDL_Renderer* renderer, const Item& item, int x, int y, int size);
    int MoveEquip(int move);
    struct EquipLayout
    {
        int size, label_x, first_x, first_y, column_step, row_step;
    };
    EquipLayout GetEquipLayout() const;
    void DrawFrame(SDL_Renderer* renderer, const TilemapData& map, int y, int h, bool textbox);
    int IconX(int index) const;
    int IconY(int index) const;
    void UseItem(const Item& item);

    std::shared_ptr<Graphics> graphics;
    std::shared_ptr<Texture> ui;
    int top = 0;
    TilemapData window, textbox;
    std::unique_ptr<Texture> cursor, arrow, pointer;
    VarWidthFont prompt;
    std::string use, equip;
    Font font, depleted_font;
    std::unique_ptr<Texture> icons, dim_icons, depleted_icons;
    std::array<Item, 20> gear{};
    std::array<int, 4> equipped{};
    int gear_cursor = 0;
    bool show_equip = false, in_grid = false, wait_for_release = false;
    std::vector<Item> use_order, items;
    Joypad previous;
    bool japanese = false, german = false;
    bool open = false;
    int selected = 0, first_row = 0, columns = 1, rows = 1;
    int width = 0, height = 0;
    int slide_x = 0, slide_y = 0, slide_ticks = 0, slide_duration = 1;
    int scroll_offset = 0;
    int direction = 0, repeat = 0, ticks = 0;
    std::string message;
};
