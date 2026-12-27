#ifndef _INVENTORY_MODEL_H_
#define _INVENTORY_MODEL_H_

#include "Player.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

// What the inventory menu reads as it opens: the player's items and equipment, from whatever keeps
// them (GameState, when there is one)
struct MenuState
{
    static constexpr int NEVER_CARRIED = -1;
    // How many of an item (by id) the player has: NEVER_CARRIED, or 0 up to its max (an item
    // carried once and used up shows, greyed: GetItemQtyAndMaxQty's -1 and 0)
    std::function<int(uint16_t item)> quantity;
    // The item equipped in each slot, in the game's order (g_EquippedSword...: sword, armour,
    // boots, ring), or none
    std::array<std::optional<uint16_t>, 4> equipped;
};

// What the menu did, once it has closed
struct MenuResult
{
    std::array<std::optional<uint16_t>, 4> equipped; // As MenuState::equipped
    std::optional<uint16_t> used_item;               // The item chosen on the Use screen, if any
    // Its handler armed the post-use pass (ReturnSuccessAndEnablePostUse), which runs after the
    // close (RunItemPostUse); and whether UseItem ran at all (not the B-skip, not the Equip screen)
    bool post_use = false;
    bool item_used = false;
};

// The inventory menu's logic, as the game runs it once the room has faded out (CheckForMenuOpen and
// what it calls: inventorymenu.asm, textprompts.asm's RunUseEquipPrompt, itemmenu.asm,
// itemmenuassets.asm, equipmenu.asm, equipmenudraw.asm), free of SDL: its fade in and out, the
// Use/Equip prompt, the Use screen's item grid and the Equip screen's 4x5 grid, their cursors
// (remembered from visit to visit, as the game keeps them), the cursor's slides and the list's
// scrolling, which take the game's frames and read no input meanwhile, the d-pad's repeat
// (UpdateMenuDPadRepeat), and the sounds. Ticked once a frame while open; InventoryMenu draws it.
//
// As the game: the prompt reads fresh presses of A, B and C only (B closes the menu, A or C
// chooses), and previews the screen it points at; the grids read the buttons as they are, once all
// have been let go after the screen came up (WaitMenuButtonsRelease): B or Start closes the menu,
// A or C chooses (and A or C held on a used-up item buzzes every frame); closing is silent. An
// item used shows its message (the item's use_verb string, which the drawing side prints and ends:
// FinishMessage), then the menu closes.
//
// Engine choices: the Use screen's grid is as wide and tall as the view allows (SetUseGrid); its
// cursor stays on the items listed (the game's can reach empty cells, which buzz), and with 4 rows
// or more the list scrolls as the cursor would reach its top or bottom row, as the game's 4 rows
// do. A d-pad held in two directions at once (a touch pad's diagonal) counts as the one pressed
// last, then as the game would have it.
class InventoryModel
{
public:
    // The game's tables, from the assets: the Use screen's items in order (entities/inventory.bin,
    // without its empty slots), and the Equip screen's grid, a row of 5 for each slot
    // (entities/equip_inventory.bin: an item id, or with bit 7 set the slot's "nothing" cell)
    static constexpr int EQUIP_ROWS = 4;
    static constexpr int EQUIP_COLUMNS = 5;
    struct Tables
    {
        std::vector<uint16_t> use_order;
        std::array<uint8_t, EQUIP_ROWS * EQUIP_COLUMNS> equip_layout{};
    };
    static constexpr uint8_t EQUIP_NOTHING = 0x80; // EquipInventoryLayout's bit 7
    // FadeInFromDarkness and FadeOutToDarkness (screeninit.asm): 7 passes, Sleep(2) after each
    static constexpr int FADE_FRAMES = 21;
    static constexpr int BLACK = 7;

    explicit InventoryModel(Tables tables);

    enum class Phase
    {
        CLOSED,
        OPENING, // Fading in from black
        PROMPT,  // Choosing Use or Equip, the screen pointed at previewed
        GRID,    // Choosing an item or the gear
        MESSAGE, // An item's use message shows (see FinishMessage)
        EXTRA_TEXT, // Its extra text (ItemMenuSelect's MenuText), if it has one (FinishExtraText)
        USE,     // Its handler runs, the menu still shown (UseItem: FinishUse)
        CLOSING, // Fading out to black
    };
    // Open on the prompt (Use pointed at) with the player's items and equipment, fading in from the
    // next Tick
    void Open(const MenuState& state);
    // A frame: the sounds it starts, in the order the game queues them (two at most: a buzz due
    // from the frame before, then the frame's own)
    std::vector<int> Tick(const Joypad& pad);
    // The use message has printed and been answered (its continue prompt): the menu closes once
    // the buttons are let go
    void FinishMessage();
    // The extra text has been answered (or the item has none): B or Start held then (ItemMenuExit's
    // ReadMenuExitButtons) closes the menu with no UseItem (the B-skip); else USE
    void FinishExtraText(bool exit_held);
    // The handler is done (UseItem's return): the menu closes; post_use: it armed the post-use pass
    void FinishUse(bool post_use);
    Phase GetPhase() const { return phase; }
    bool IsOpen() const { return phase != Phase::CLOSED; }
    // What it did, once it has closed (then none until it closes again)
    std::optional<MenuResult> TakeResult();
    // How dark the menu shows, 0 to BLACK (DarkenPalette's passes: see RoomView::SetColourState)
    int GetDarkness() const { return darkness; }

    // The Use screen's grid as shown: columns of items, and rows of them shown at once (each at
    // least 1). The list scrolls to keep the cursor in view.
    void SetUseGrid(int columns, int rows);

    // For drawing. The screen showing: the Equip screen's, or the Use screen's
    bool IsEquipScreen() const { return show_equip; }
    // Whether the cursor is in a grid (chosen on the prompt), and shows on this frame: solid while
    // it slides or the list scrolls, otherwise blinking (16 frames in 32)
    bool InGrid() const { return in_grid; }
    bool IsCursorShown() const;
    // Whether the prompt's arrow shows: blinking while choosing, steady once chosen, gone once B
    // has closed the menu (_uepCancel)
    bool IsPromptArrowShown() const;
    // Whether the prompt (its words and arrow) shows: until an item chosen clears the textbox for its
    // message (ItemMenuSelect's _clearTextbox)
    bool IsPromptShown() const { return !text_cleared; }
    // Whether the Use screen's scroll arrows show, where there's more of the list: as the item grid
    // last drew them (32 frames in 64), none before it first has (they're sprites the grid's loop
    // draws, UpdateInvCursorSprites: not the prompt's)
    bool AreScrollArrowsShown() const { return arrows_shown; }
    struct UseItem
    {
        uint16_t id = 0;
        int quantity = 0; // 0: used up, greyed
    };
    const std::vector<UseItem>& GetUseItems() const { return items; }
    int GetSelected() const { return selected; }
    int GetFirstRow() const { return first_row; }
    int GetUseColumns() const { return columns; }
    int GetUseRows() const { return rows; }
    // The list's scroll still to show, in sub-rows of 8 pixels (InvScrollUp/Down: 4 to a row, 2
    // frames each): positive while the list moves up the screen, negative down
    int GetScrollSubRows() const;
    // The cursor's slide still to show: from which cell (the Use list's index, or the Equip
    // grid's), the frames left of how many (0 when there's none)
    int GetSlideFrom() const { return slide_from; }
    int GetSlideTicks() const { return slide_ticks; }
    int GetSlideDuration() const { return slide_duration; }
    // The Equip grid (row * EQUIP_COLUMNS + column): its layout entry, whether its item has been
    // carried (or it's the "nothing" cell), the column equipped in a row, the cursor
    uint8_t GetEquipCell(int index) const { return tables.equip_layout[static_cast<std::size_t>(index)]; }
    bool IsEquipCellAvailable(int index) const { return equip_available[static_cast<std::size_t>(index)]; }
    int GetEquippedColumn(int row) const { return equipped[static_cast<std::size_t>(row)]; }
    int GetEquipCursor() const { return equip_cursor; }
    // The item being used, whose message shows until the menu has closed
    std::optional<uint16_t> GetUsedItem() const { return used_item; }

    // UpdateMenuDPadRepeat's delays: frames from a direction's press (the item grid) or from the
    // end of the cursor's last move (the equip grid) until it repeats
    static constexpr int USE_REPEAT_DELAY = 0x0F;
    static constexpr int EQUIP_REPEAT_DELAY = 6;

private:
    // A frame of the grids', its sounds added to sounds
    void TickGrid(const Joypad& pad, std::vector<int>& sounds);
    int TickPrompt(const Joypad& pad);
    int TickUse(const Joypad& pad, uint8_t directions);
    int TickEquip(const Joypad& pad, uint8_t directions);
    // The item grid's cursor to target, the move taking frames; dy: the row's way (-1 up, 1 down, 0
    // the same row)
    int MoveUse(int target, int frames, int dy);
    // UpdateMenuDPadRepeat: the directions (bits: up 1, down 2, left 4, right 8) that count on this
    // frame
    uint8_t ReadDPad(const Joypad& pad, int delay);
    // Keep first_row so the selection shows
    void ClampFirstRow();
    // Into a grid from the prompt, after the frames it takes to draw
    void EnterGrid(int frames);
    // WaitMenuButtonsRelease: whether it's still waiting, on this frame
    bool WaitingForRelease(const Joypad& pad);
    // Fade out, from this frame
    void Close();
    void StepFade();

    Tables tables;
    Phase phase = Phase::CLOSED;
    int phase_frame = 0;
    int darkness = BLACK;
    int clock = 0; // Frames since it opened (g_VBlankCounter's, as the menu reads it)
    std::optional<MenuResult> result;

    std::vector<UseItem> items;
    std::array<bool, EQUIP_ROWS * EQUIP_COLUMNS> equip_available{};
    std::array<int, EQUIP_ROWS> equipped{};
    int equip_cursor = 0;
    int selected = 0, first_row = 0, columns = 1, rows = 1;
    bool show_equip = false, in_grid = false;
    // RunUseEquipPrompt: the buttons that count if pressed (those let go when it last looked), and
    // its arrow's blink
    Joypad prompt_ready;
    int prompt_blink = 0;
    // Frames still to come that read no input (a slide, a scroll, a redraw), and what they are
    int busy = 0;
    int scroll = 0; // The list's scroll: 1 up the screen, -1 down, 0 none
    // Sounds the game queues after the frame that read the press: a used-up item's buzz (after
    // _redrawCursor's frame), the scroll's move (after its first sub-row's two frames)
    bool buzz_due = false, scroll_sound_due = false;
    // An item chosen: the frames still to come before its message (ItemMenuSelect's redraw and
    // textbox clear), and whether the prompt has been cleared from the textbox
    int select_wait = 0;
    bool text_cleared = false;
    // B closed the menu from the prompt, hiding its arrow
    bool prompt_cancelled = false;
    // The scroll arrows: as last drawn (whether the grid's loop drew any yet, and their blink then)
    bool arrows_shown = false;
    // Whether this frame's grid drew its sprites (the cursor and the scroll arrows)
    bool grid_drawn = false;
    int slide_from = 0, slide_ticks = 0, slide_duration = 0;
    // WaitMenuButtonsRelease: waiting, and the buttons seen let go once already
    bool wait_release = false, release_seen = false;
    // The equip grid times its repeat and its cursor's blink from the end of a move (_emStamp)
    bool stamp_pending = false;
    int blink_from = 0;
    // UpdateMenuDPadRepeat's state: the directions last read, the ones it reports held, and when
    // they were pressed; and when each axis was last pressed (for two at once)
    uint8_t dpad_last = 0, dpad_held = 0;
    int dpad_pressed = 0;
    int vertical_pressed = 0, horizontal_pressed = 0;
    std::optional<uint16_t> used_item;
    bool message_done = false;
    bool post_use = false, item_used = false;
};

#endif // _INVENTORY_MODEL_H_
