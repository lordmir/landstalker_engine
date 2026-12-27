#pragma once

#include "Drawable.h"
#include "VarWidthFont.h"
#include "AssetSource.h"
#include "InventoryModel.h"
#include "items/ItemUseRunner.h"

#include <functional>
#include <map>

class DialogueBox;
class Palette;
class TextFont;

// The inventory menu drawn: the game's (InventoryModel) on the menu's screen, its window, the
// Use/Equip prompt in its textbox, the Use screen's items and the Equip screen's gear, the cursor,
// and an item's use message, printed into that textbox by the dialogue's text engine (DialogueBox,
// in its menu layout), all darkened as the menu fades in and out. The HUD is left alone, as the
// game's fades leave it.
class InventoryMenu : public Drawable
{
public:
    // The assets' item tables, names, icons and menu graphics (glyphs: the menu font; main: the
    // dialogue's, for the prompt and the use messages, in text_palette with tiles: the status
    // bar's)
    InventoryMenu(std::shared_ptr<Graphics> graphics, std::shared_ptr<const AssetSource> assets, const TextFont& glyphs,
                  std::shared_ptr<const TextFont> main, std::shared_ptr<Texture> tiles, std::shared_ptr<Palette> text_palette);
    ~InventoryMenu() override;

    // Open it with the player's items and gear (see InventoryModel::Open)
    void Open(const MenuState& state);
    bool IsOpen() const { return model.IsOpen(); }
    // A frame of it: the sounds it starts, in order (see InventoryModel::Tick)
    std::vector<int> Tick(const Joypad& pad);
    // What it did, once it has closed
    std::optional<MenuResult> TakeResult() { return model.TakeResult(); }
    // Item use: the game's handlers (ItemUseMenu), run on what host gives as each frame needs it
    // (the state, the room's world, the random numbers). Without a program the menu closes after the
    // use message, using nothing.
    struct ItemUseHost
    {
        GameState* state = nullptr;
        items::ItemWorld* world = nullptr;
        GameRandom* random = nullptr;
        items::ItemLuaFactory lua;                                // the Lua passes' runner
        std::function<void(uint8_t item, items::UseResult)> on_use; // the item_use hook
    };
    void SetItemUse(std::shared_ptr<const items::ItemUseProgram> program, std::function<ItemUseHost()> host);
    // The handler running, for the debug overlay ("Item050 Pre step 2/4 consume"), or ""
    std::string DescribeItemUse() const { return use_menu ? use_menu->Describe() : std::string{}; }
    const InventoryModel& GetModel() const { return model; }
    // The top of the menu's window, in view units (under the HUD)
    void SetTop(unsigned int view_units);
    void Draw(SDL_Renderer* renderer) override;

private:
    // What an item (or a layout entry: with bit 7, a slot's "nothing") looks like
    struct ItemArt
    {
        std::string name;
        int icon = -1;
        bool stackable = false;
        uint16_t use_verb = 0; // The main string its use prints
    };
    enum class IconStyle { NORMAL, UNEQUIPPED, USED_UP };
    void Layout();
    void DrawUse(SDL_Renderer* renderer);
    void DrawEquip(SDL_Renderer* renderer);
    void DrawCursor(SDL_Renderer* renderer, int x, int y, int from_x, int from_y, int size);
    void DrawIcon(SDL_Renderer* renderer, const ItemArt& item, int x, int y, int size, IconStyle style);
    void DrawName(SDL_Renderer* renderer, const ItemArt& item, int x, int y, int size, bool used_up);
    void DrawDarkness(SDL_Renderer* renderer);
    struct EquipLayout
    {
        int size, label_x, first_x, first_y, column_step, row_step;
    };
    EquipLayout GetEquipLayout() const;
    void DrawFrame(SDL_Renderer* renderer, const TilemapData& map, int y, int h, bool textbox);
    int IconX(int index) const;
    int IconY(int index) const;
    const ItemArt& GetArt(uint16_t id) const;
    // Print the item's use message in the menu's textbox
    void ShowUseMessage(uint16_t id);
    // The extra text and the handler (EXTRA_TEXT, USE)
    void TickExtraText();
    void TickUse(std::vector<int>& sounds);

    std::shared_ptr<Graphics> graphics;
    std::shared_ptr<const AssetSource> assets;
    std::shared_ptr<const TextFont> main_font;
    std::shared_ptr<Texture> ui;
    std::shared_ptr<Palette> text_palette;
    InventoryModel model;
    int top = 0;
    int text_height = 0; // The textbox's, from its tilemap
    TilemapData window, textbox;
    std::unique_ptr<Texture> cursor, arrow, pointer;
    VarWidthFont prompt;
    std::string use, equip;
    Font font, depleted_font;
    std::unique_ptr<Texture> icons, dim_icons, depleted_icons;
    std::map<uint16_t, ItemArt> use_art;
    std::array<ItemArt, InventoryModel::EQUIP_ROWS * InventoryModel::EQUIP_COLUMNS> gear{};
    bool japanese = false, german = false;
    int width = 0, height = 0;
    // The use message, and the joypad it reads (the menu's)
    std::unique_ptr<DialogueBox> message;
    Joypad pad;
    std::shared_ptr<const items::ItemUseProgram> use_program;
    std::function<ItemUseHost()> use_host;
    std::unique_ptr<items::ItemUseMenu> use_menu;
    bool use_text = false; // A text of the use's shows, waiting for its prompt
};
