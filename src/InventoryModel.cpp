#include "InventoryModel.h"
#include "SoundIds.h"

#include <algorithm>

namespace
{
    // The d-pad's directions as the joypad's bits have them (CTRL_UP... in g_Controller1State)
    constexpr uint8_t UP = 1;
    constexpr uint8_t DOWN = 2;
    constexpr uint8_t LEFT = 4;
    constexpr uint8_t RIGHT = 8;
    constexpr uint8_t VERTICAL = UP | DOWN;
    constexpr uint8_t HORIZONTAL = LEFT | RIGHT;

    // A fade's passes last 3 frames each (Sleep(2))
    constexpr int FRAMES_PER_FADE_STEP = 3;
    // The blinks: the cursor 16 frames in 32 (DrawInvCursorSprite), the prompt's arrow likewise
    // (RunUseEquipPrompt: +8 a frame to a byte, hidden from $80), the scroll arrows 32 in 64
    constexpr int CURSOR_BLINK = 32;
    constexpr int ARROW_BLINK = 64;

    // How many frames each move takes, reading no input: the item grid's cursor slides up or down
    // in 8 steps (InvCursorUp/Down), left in 12 and a redraw (InvCursorLeft), right in a redraw,
    // 12 and another (InvCursorRight); its list scrolls a row in 4 sub-rows of 2 frames each
    // (_imScrollUp/Down, _scrollApply); the equip grid's cursor slides in 8 (_equipCursorUp...)
    constexpr int USE_SLIDE_VERTICAL = 8;
    constexpr int USE_SLIDE_LEFT = 13;
    constexpr int USE_SLIDE_RIGHT = 14;
    constexpr int USE_SCROLL = 8;
    constexpr int FRAMES_PER_SUB_ROW = 2;
    constexpr int EQUIP_SLIDE = 8;
    // Redraws: the frames after the one that started them before input is read again (then, for
    // the grids, WaitMenuButtonsRelease). The prompt's preview of a screen (DrawEquipInventory's or
    // ClearInventoryWindow's FlushDMACopyQueue, then _uepTick's vblank); the equip screen's as it
    // opens and after a choice (EquipMenuRefresh: _drawEquipGrid's and DrawEquipCursor's
    // FlushDMACopyQueue, the first ending the frame of the press); the item screen's as it opens
    // (ClearInventoryWindow's, ending the frame of the press)
    constexpr int PROMPT_PREVIEW_FRAMES = 1;
    constexpr int EQUIP_REFRESH_FRAMES = 1;
    constexpr int USE_OPEN_FRAMES = 0;
    // The prompt's first frame after the fade in reads nothing (RunUseEquipPrompt waits for the
    // VBlank before each read: _uepWait)
    constexpr int PROMPT_FIRST_FRAMES = 1;
    // An item chosen: _redrawCursor's frame, then _clearTextbox's two (DMACopyTextboxTiles' and its
    // own FlushDMACopyQueue), the first clearing the textbox (its tiles; LoadTextboxTilemap hides
    // the prompt's arrow); the sound and the message come on the frame after
    constexpr int USE_SELECT_FRAMES = 3;
    // The list's scroll sounds once its first sub-row has shown (_imScrollUp/Down queue it after the
    // first InvScrollUp/Down): its third frame
    constexpr int SCROLL_SOUND_FRAME = FRAMES_PER_SUB_ROW;
    // The rows of the grid from which the list scrolls rather than the cursor moving: with fewer,
    // the cursor keeps to the window as it can
    constexpr int SCROLL_ROWS = 4;

    uint8_t Directions(const Joypad& pad)
    {
        return static_cast<uint8_t>((pad.up ? UP : 0) | (pad.down ? DOWN : 0) | (pad.left ? LEFT : 0) | (pad.right ? RIGHT : 0));
    }
}

InventoryModel::InventoryModel(Tables tables)
    : tables(std::move(tables))
{
}

void InventoryModel::Open(const MenuState& state)
{
    // BuildOwnedItemList: the items carried at least once, in the table's order
    items.clear();
    for (const uint16_t id : tables.use_order)
    {
        const int quantity = state.quantity ? state.quantity(id) : MenuState::NEVER_CARRIED;
        if (quantity >= 0)
        {
            items.push_back({id, quantity});
        }
    }
    selected = std::clamp(selected, 0, std::max(0, static_cast<int>(items.size()) - 1));
    ClampFirstRow();
    // The equip grid: each row's equipped column (its "nothing" cell for none), and the cells
    // whose items have been carried (_drawSlotIcon, EquipMenuSelect)
    for (int row = 0; row < EQUIP_ROWS; ++row)
    {
        int nothing = 0;
        int column = -1;
        for (int col = 0; col < EQUIP_COLUMNS; ++col)
        {
            const uint8_t cell = tables.equip_layout[static_cast<std::size_t>(row * EQUIP_COLUMNS + col)];
            if (cell & EQUIP_NOTHING)
            {
                nothing = col;
            }
            else if (state.equipped[static_cast<std::size_t>(row)] == cell)
            {
                column = col;
            }
        }
        equipped[static_cast<std::size_t>(row)] = column >= 0 ? column : nothing;
    }
    for (std::size_t i = 0; i < equip_available.size(); ++i)
    {
        const uint8_t cell = tables.equip_layout[i];
        equip_available[i] = (cell & EQUIP_NOTHING) || (state.quantity && state.quantity(cell) >= 0);
    }
    phase = Phase::OPENING;
    phase_frame = 0;
    darkness = BLACK;
    clock = 0;
    result.reset();
    // LoadUseEquipPrompt: the arrow on Use, the item screen under it
    show_equip = in_grid = false;
    prompt_ready = Joypad{};
    prompt_blink = 0;
    busy = scroll = slide_ticks = slide_duration = 0;
    buzz_due = scroll_sound_due = false;
    select_wait = 0;
    text_cleared = prompt_cancelled = arrows_shown = false;
    wait_release = release_seen = stamp_pending = false;
    blink_from = 0;
    dpad_last = dpad_held = 0;
    dpad_pressed = vertical_pressed = horizontal_pressed = 0;
    used_item.reset();
    message_done = false;
    post_use = item_used = false;
}

void InventoryModel::SetUseGrid(int new_columns, int new_rows)
{
    new_columns = std::max(new_columns, 1);
    new_rows = std::max(new_rows, 1);
    if (new_columns == columns && new_rows == rows)
    {
        return;
    }
    columns = new_columns;
    rows = new_rows;
    // A move under way shows at its end
    slide_ticks = 0;
    scroll = 0;
    ClampFirstRow();
}

void InventoryModel::ClampFirstRow()
{
    const int last = std::max(0, static_cast<int>(items.size()) - 1) / columns;
    const int row = selected / columns;
    first_row = std::clamp(first_row, std::max(0, row - rows + 1), std::min(row, std::max(0, last + 1 - rows)));
}

std::optional<MenuResult> InventoryModel::TakeResult()
{
    std::optional<MenuResult> taken = std::move(result);
    result.reset();
    return taken;
}

void InventoryModel::FinishMessage()
{
    if (phase == Phase::MESSAGE)
    {
        message_done = true;
    }
}

void InventoryModel::FinishExtraText(bool exit_held)
{
    if (phase != Phase::EXTRA_TEXT)
    {
        return;
    }
    if (exit_held)
    {
        // _useItem: d1 non-zero, straight to _closeMenu
        Close();
        return;
    }
    phase = Phase::USE;
}

void InventoryModel::FinishUse(bool armed)
{
    if (phase != Phase::USE)
    {
        return;
    }
    item_used = true;
    post_use = armed;
    Close();
}

bool InventoryModel::IsCursorShown() const
{
    if (!in_grid || phase == Phase::CLOSED)
    {
        return false;
    }
    // As last drawn once the item's chosen or the menu closes (solid, near enough); solid while it
    // moves (the slides draw it so); blinking otherwise
    if (phase != Phase::GRID || select_wait > 0)
    {
        return true;
    }
    if (busy > 0 && (slide_ticks > 0 || scroll != 0))
    {
        return true;
    }
    return (clock - blink_from) % CURSOR_BLINK < CURSOR_BLINK / 2;
}

bool InventoryModel::IsPromptArrowShown() const
{
    if (prompt_cancelled || text_cleared)
    {
        return false;
    }
    return in_grid || prompt_blink % CURSOR_BLINK < CURSOR_BLINK / 2;
}

int InventoryModel::GetScrollSubRows() const
{
    return scroll * (busy / FRAMES_PER_SUB_ROW);
}

void InventoryModel::StepFade()
{
    // A pass on each third frame from the first: in from 6 to 0, out from 1 to 7
    const int step = phase_frame / FRAMES_PER_FADE_STEP;
    darkness = phase == Phase::OPENING ? std::max(BLACK - 1 - step, 0) : std::min(step + 1, BLACK);
    if (++phase_frame < FADE_FRAMES)
    {
        return;
    }
    phase_frame = 0;
    if (phase == Phase::OPENING)
    {
        phase = Phase::PROMPT;
        busy = PROMPT_FIRST_FRAMES;
        return;
    }
    // Closed: the gear chosen, back to ids
    phase = Phase::CLOSED;
    MenuResult done;
    for (int row = 0; row < EQUIP_ROWS; ++row)
    {
        const uint8_t cell = tables.equip_layout[static_cast<std::size_t>(row * EQUIP_COLUMNS + equipped[static_cast<std::size_t>(row)])];
        if (!(cell & EQUIP_NOTHING))
        {
            done.equipped[static_cast<std::size_t>(row)] = cell;
        }
    }
    done.used_item = used_item;
    done.post_use = post_use;
    done.item_used = item_used;
    result = done;
}

void InventoryModel::Close()
{
    // _closeMenu (or RunEquipMenu's return): FadeOutToDarkness, its first pass on this frame
    phase = Phase::CLOSING;
    phase_frame = 0;
    busy = scroll = slide_ticks = select_wait = 0;
    scroll_sound_due = false;
    StepFade();
}

bool InventoryModel::WaitingForRelease(const Joypad& pad)
{
    // Until A, B, C and Start are all let go, then once more a frame later
    if (pad.a || pad.b || pad.c || pad.start)
    {
        release_seen = false;
        return true;
    }
    if (!release_seen)
    {
        release_seen = true;
        return true;
    }
    wait_release = release_seen = false;
    return false;
}

void InventoryModel::EnterGrid(int frames)
{
    phase = Phase::GRID;
    in_grid = true;
    busy = frames;
    wait_release = true;
    release_seen = false;
    stamp_pending = show_equip;
}

uint8_t InventoryModel::ReadDPad(const Joypad& pad, int delay)
{
    uint8_t now = Directions(pad);
    // Two axes at once: the one pressed last (an engine choice; the game's priority, up, down, left,
    // right, when pressed together)
    if (!(dpad_last & VERTICAL) && (now & VERTICAL))
    {
        vertical_pressed = clock;
    }
    if (!(dpad_last & HORIZONTAL) && (now & HORIZONTAL))
    {
        horizontal_pressed = clock;
    }
    const uint8_t raw = now;
    if ((now & VERTICAL) && (now & HORIZONTAL))
    {
        now &= horizontal_pressed > vertical_pressed ? HORIZONTAL : VERTICAL;
    }
    // UpdateMenuDPadRepeat: a direction newly pressed counts at once, alone; one held counts once
    // it has been for the delay, then every frame
    const uint8_t newly = static_cast<uint8_t>(now & ~dpad_last);
    const uint8_t report = newly ? newly : now;
    dpad_last = raw;
    if (report != dpad_held)
    {
        dpad_held = report;
        dpad_pressed = clock;
        return report;
    }
    return clock - dpad_pressed >= delay ? dpad_held : 0;
}

std::vector<int> InventoryModel::Tick(const Joypad& pad)
{
    std::vector<int> sounds;
    const auto add = [&sounds](int sound) {
        if (sound)
        {
            sounds.push_back(sound);
        }
    };
    if (phase == Phase::CLOSED)
    {
        return sounds;
    }
    ++clock;
    if (slide_ticks > 0)
    {
        --slide_ticks;
    }
    switch (phase)
    {
    case Phase::OPENING:
    case Phase::CLOSING:
        StepFade();
        return sounds;
    case Phase::PROMPT:
        if (busy > 0)
        {
            --busy;
            return sounds;
        }
        add(TickPrompt(pad));
        return sounds;
    case Phase::MESSAGE:
        // The message prints and waits for its prompt, then the buttons are let go
        // (ItemMenuSelect's WaitMenuButtonsRelease), then the item's extra text (if it has one) and
        // its handler (_useItem's UseItem), then the menu closes (_closeMenu)
        if (message_done && !WaitingForRelease(pad))
        {
            phase = Phase::EXTRA_TEXT;
        }
        return sounds;
    case Phase::EXTRA_TEXT:
    case Phase::USE:
        // The menu's owner runs them (InventoryMenu, ItemUseMenu)
        return sounds;
    case Phase::GRID:
        break;
    case Phase::CLOSED:
        return sounds;
    }
    // The grid draws its sprites on each frame (UpdateInvCursorSprites: as it waits for input, and
    // through each slide and scroll), but those that wait for the buttons to be let go, that clear
    // the textbox for an item's message, or that close the menu
    grid_drawn = true;
    TickGrid(pad, sounds);
    if (grid_drawn && phase == Phase::GRID && !show_equip)
    {
        arrows_shown = clock % ARROW_BLINK < ARROW_BLINK / 2;
    }
    return sounds;
}

void InventoryModel::TickGrid(const Joypad& pad, std::vector<int>& sounds)
{
    // A buzz due from the frame before, then the frame goes on as usual (ItemMenuSelect's _imsBuzz
    // goes back to ItemMenuLoop)
    if (buzz_due)
    {
        buzz_due = false;
        sounds.push_back(SoundIds::SND_ERROR_BUZZ);
    }
    if (select_wait > 0)
    {
        // An item chosen: the redraw and the textbox cleared, then its sound and message
        grid_drawn = false;
        text_cleared = true;
        if (--select_wait == 0)
        {
            phase = Phase::MESSAGE;
            message_done = false;
            sounds.push_back(SoundIds::SND_CURSOR_SELECT);
        }
        return;
    }
    if (busy > 0)
    {
        if (--busy == 0)
        {
            scroll = 0;
        }
        if (scroll_sound_due && busy == USE_SCROLL - 1 - SCROLL_SOUND_FRAME)
        {
            scroll_sound_due = false;
            sounds.push_back(SoundIds::SND_CURSOR_MOVE);
        }
        return;
    }
    if (wait_release && WaitingForRelease(pad))
    {
        grid_drawn = false;
        return;
    }
    if (stamp_pending)
    {
        // _emStamp: the repeat and the blink count from here
        stamp_pending = false;
        dpad_pressed = blink_from = clock;
    }
    const uint8_t directions = ReadDPad(pad, show_equip ? EQUIP_REPEAT_DELAY : USE_REPEAT_DELAY);
    if (const int sound = show_equip ? TickEquip(pad, directions) : TickUse(pad, directions))
    {
        sounds.push_back(sound);
    }
}

int InventoryModel::TickPrompt(const Joypad& pad)
{
    // RunUseEquipPrompt: a fresh press of A, B or C (B first) ends it
    const bool a = pad.a && prompt_ready.a;
    const bool b = pad.b && prompt_ready.b;
    const bool c = pad.c && prompt_ready.c;
    if (b)
    {
        // _uepCancel: silent, the arrow hidden
        prompt_cancelled = true;
        Close();
        return 0;
    }
    if (a || c)
    {
        // _uepConfirm, then RunItemMenu or RunEquipMenu
        EnterGrid(show_equip ? EQUIP_REFRESH_FRAMES : USE_OPEN_FRAMES);
        return SoundIds::SND_MENU_OPEN;
    }
    prompt_ready = Joypad{};
    prompt_ready.a = !pad.a;
    prompt_ready.b = !pad.b;
    prompt_ready.c = !pad.c;
    // Right or left points at the other screen, previewing it, and the arrow shows again
    if (pad.right ? !show_equip : (pad.left && show_equip))
    {
        show_equip = pad.right;
        prompt_blink = 0;
        busy = PROMPT_PREVIEW_FRAMES;
        return 0;
    }
    ++prompt_blink;
    return 0;
}

int InventoryModel::MoveUse(int target, int frames, int dy)
{
    const int old_first = first_row;
    const int old = selected;
    selected = target;
    // With rows enough, the list scrolls as the cursor would reach its top or bottom row, the
    // cursor staying where it is on the screen; otherwise the cursor moves, the list scrolling only
    // to keep it in view
    if (rows >= SCROLL_ROWS)
    {
        const int row = selected / columns - first_row;
        if (dy > 0 && row >= rows - 1)
        {
            ++first_row;
        }
        if (dy < 0 && row <= 0)
        {
            --first_row;
        }
    }
    ClampFirstRow();
    if (first_row != old_first)
    {
        // Its sound once the first sub-row has shown
        scroll = first_row > old_first ? 1 : -1;
        busy = USE_SCROLL - 1;
        slide_ticks = slide_duration = 0;
        scroll_sound_due = true;
        return 0;
    }
    busy = frames - 1;
    slide_from = old;
    slide_ticks = slide_duration = frames - 1;
    return SoundIds::SND_CURSOR_MOVE;
}

int InventoryModel::TickUse(const Joypad& pad, uint8_t directions)
{
    // ItemMenuLoop: B or Start closes the menu; A or C chooses the item
    if (pad.b || pad.start)
    {
        Close();
        return 0;
    }
    if (pad.a || pad.c)
    {
        // ItemMenuSelect: an item used up (or none) buzzes, every frame it's chosen, each a frame
        // after the press (after _redrawCursor's frame); one carried has its sound and message
        // after the textbox has been cleared for them
        if (items.empty() || items[static_cast<std::size_t>(selected)].quantity <= 0)
        {
            buzz_due = true;
            return 0;
        }
        used_item = items[static_cast<std::size_t>(selected)].id;
        select_wait = USE_SELECT_FRAMES;
        return 0;
    }
    const int count = static_cast<int>(items.size());
    const int column = selected % columns;
    if (directions & UP)
    {
        return selected >= columns ? MoveUse(selected - columns, USE_SLIDE_VERTICAL, -1) : 0;
    }
    if (directions & DOWN)
    {
        // Straight down, to an item there
        return selected + columns < count ? MoveUse(selected + columns, USE_SLIDE_VERTICAL, 1) : 0;
    }
    if (directions & LEFT)
    {
        return column > 0 ? MoveUse(selected - 1, USE_SLIDE_LEFT, 0) : 0;
    }
    if (directions & RIGHT)
    {
        return column + 1 < columns && selected + 1 < count ? MoveUse(selected + 1, USE_SLIDE_RIGHT, 0) : 0;
    }
    return 0;
}

int InventoryModel::TickEquip(const Joypad& pad, uint8_t directions)
{
    // _emTick: B or Start closes the menu; A or C chooses the gear
    if (pad.b || pad.start)
    {
        Close();
        return 0;
    }
    if (pad.a || pad.c)
    {
        // EquipMenuSelect: the "nothing" cell, or an item carried once; any other is refused
        // silently. Then EquipMenuRefresh.
        int sound = 0;
        if (equip_available[static_cast<std::size_t>(equip_cursor)])
        {
            equipped[static_cast<std::size_t>(equip_cursor / EQUIP_COLUMNS)] = equip_cursor % EQUIP_COLUMNS;
            sound = SoundIds::SND_CURSOR_SELECT;
        }
        EnterGrid(EQUIP_REFRESH_FRAMES);
        return sound;
    }
    const int row = equip_cursor / EQUIP_COLUMNS;
    const int column = equip_cursor % EQUIP_COLUMNS;
    int target = -1;
    if (directions & UP)
    {
        target = row > 0 ? equip_cursor - EQUIP_COLUMNS : -1;
    }
    else if (directions & DOWN)
    {
        target = row + 1 < EQUIP_ROWS ? equip_cursor + EQUIP_COLUMNS : -1;
    }
    else if (directions & LEFT)
    {
        target = column > 0 ? equip_cursor - 1 : -1;
    }
    else if (directions & RIGHT)
    {
        target = column + 1 < EQUIP_COLUMNS ? equip_cursor + 1 : -1;
    }
    else
    {
        return 0;
    }
    // A move, or none at an edge: either way the repeat and the blink count again from its end
    // (_emStamp)
    if (target < 0)
    {
        dpad_pressed = blink_from = clock;
        return 0;
    }
    stamp_pending = true;
    slide_from = equip_cursor;
    equip_cursor = target;
    busy = EQUIP_SLIDE - 1;
    slide_ticks = slide_duration = EQUIP_SLIDE - 1;
    return SoundIds::SND_CURSOR_MOVE;
}
