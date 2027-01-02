#include "LoadScreenModel.h"

#include <algorithm>
#include <utility>

namespace
{
    // The d-pad's directions as the joypad's bits have them (CTRL_UP... in g_Controller1State)
    constexpr uint8_t UP = 1;
    constexpr uint8_t DOWN = 2;
    constexpr uint8_t LEFT = 4;
    constexpr uint8_t RIGHT = 8;
    constexpr uint8_t VERTICAL = UP | DOWN;
    constexpr uint8_t HORIZONTAL = LEFT | RIGHT;

    constexpr int BAR_CHOICES = 3;
    constexpr int ANSWERS = 2;
    constexpr int YES = 0;
    constexpr int NO = 1;

    // The ticks between a press and the next state's first that reads input, which the game spends
    // waiting for the VBlank (into the bar and PICK there are none: their wait ends the press's own
    // tick). "To?": _igsCopy's text, before _pickSlot's own; a question: RunYesNoPrompt's, before
    // _runArrowSelect's; the start sequence: the second of _dimAllButPicked's; the bar after a
    // deletion: _igsErase's
    constexpr int TO_WAIT = 1;
    constexpr int ASK_WAIT = 1;
    constexpr int START_WAIT = 1;
    constexpr int DELETED_WAIT = 1;

    uint8_t Directions(const Joypad& pad)
    {
        return static_cast<uint8_t>((pad.up ? UP : 0) | (pad.down ? DOWN : 0) | (pad.left ? LEFT : 0) | (pad.right ? RIGHT : 0));
    }
}

LoadScreenModel::LoadScreenModel(LoadScreenRules screen_rules, Slots screen_slots, int first_cursor, Grid first_grid)
    : rules(std::move(screen_rules)), slots(std::move(screen_slots))
{
    cursor = std::clamp(first_cursor, 1, std::max(rules.slots, 1));
    darkness = rules.fade.steps;
    SetGrid(first_grid);
    CentreCursor();
}

// ----- The list -----

void LoadScreenModel::SetGrid(Grid wanted)
{
    wanted.columns = std::max(wanted.columns, 1);
    wanted.rows = std::clamp(wanted.rows, 1, std::max((rules.slots + wanted.columns - 1) / wanted.columns, 1));
    if (wanted == grid)
    {
        return;
    }
    grid = wanted;
    scroll_left = 0;
    ClampFirstRow();
}

void LoadScreenModel::ClampFirstRow()
{
    // With rows enough one more shows beyond the cursor's, but at the list's ends; otherwise only the
    // cursor's own has to
    const int row = RowOf(cursor);
    const int ahead = grid.rows >= std::max(rules.scroll.look_ahead_from_rows, 3) ? 1 : 0;
    first_row = std::clamp(first_row, row + ahead - grid.rows + 1, row - ahead);
    first_row = std::clamp(first_row, 0, std::max(0, AllRows() - grid.rows));
}

void LoadScreenModel::CentreCursor()
{
    first_row = std::clamp(RowOf(cursor) - grid.rows / 2, 0, std::max(0, AllRows() - grid.rows));
}

void LoadScreenModel::ShowCursor()
{
    const int row = RowOf(cursor);
    if (row < first_row || row >= first_row + grid.rows)
    {
        CentreCursor();
    }
    ClampFirstRow();
}

int LoadScreenModel::NextEmpty(int slot) const
{
    for (int i = 1; i < rules.slots; ++i)
    {
        const int next = (slot - 1 + i) % rules.slots + 1;
        if (slots.kind(next) == Kind::EMPTY)
        {
            return next;
        }
    }
    return slot;
}

// ----- For drawing -----

double LoadScreenModel::GetScrollRows() const
{
    return scroll_left > 0 ? static_cast<double>(scroll * scroll_left) / scroll_frames : 0.0;
}

int LoadScreenModel::GetArrow() const
{
    return phase == Phase::ASK ? answer : static_cast<int>(action);
}

bool LoadScreenModel::IsArrowShown() const
{
    switch (phase)
    {
    case Phase::FADE_IN:
    case Phase::TO: // HideArrowSprite
        return false;
    case Phase::ASK:
        // Its sprite comes a tick after the question (_runArrowSelect)
        if (wait > 0)
        {
            return false;
        }
        break;
    case Phase::BAR:
        break;
    case Phase::PICK:
    case Phase::START:
    case Phase::FADE_OUT:
    case Phase::DONE:
        // As the press that chose left it
        return true;
    }
    return arrow_ticks % (2 * rules.arrow_blink) < rules.arrow_blink;
}

bool LoadScreenModel::IsScrollUpShown() const
{
    return (phase == Phase::PICK || phase == Phase::TO) && first_row > 0
        && clock % (2 * rules.scroll_arrows_blink) < rules.scroll_arrows_blink;
}

bool LoadScreenModel::IsScrollDownShown() const
{
    return (phase == Phase::PICK || phase == Phase::TO) && first_row + grid.rows < AllRows()
        && clock % (2 * rules.scroll_arrows_blink) < rules.scroll_arrows_blink;
}

int LoadScreenModel::GetStartSteps() const
{
    // DarkenMenuPalettes: a level at fade_from, then one every fade_every frames
    if (phase < Phase::START || start_frame < rules.start.fade_from)
    {
        return 0;
    }
    return std::min((start_frame - rules.start.fade_from) / rules.start.fade_every + 1, rules.fade.steps);
}

int LoadScreenModel::GetWindowTint() const
{
    if (phase == Phase::FADE_IN || phase == Phase::BAR)
    {
        return 0;
    }
    return std::min(dim_ticks / rules.dim.every + GetStartSteps(), rules.fade.steps);
}

int LoadScreenModel::GetBarTint() const
{
    return GetStartSteps();
}

std::optional<LoadScreenModel::Nigel> LoadScreenModel::GetNigel() const
{
    return nigel;
}

// ----- Nigel -----

const LoadScreenRules::Animation& LoadScreenModel::GetAnimation(Script which) const
{
    return which == Script::STILL ? rules.still : which == Script::IDLE ? rules.idle : rules.react;
}

void LoadScreenModel::StartReact()
{
    if (script != Script::REACT)
    {
        script = Script::REACT;
        picture_ticks = picture = 0;
    }
}

void LoadScreenModel::AdvanceNigel()
{
    for (;;)
    {
        const std::vector<int>& durations = GetAnimation(script).durations;
        if (picture >= static_cast<int>(durations.size()))
        {
            // From its beginning again, or idle after the swing
            picture_ticks = picture = 0;
            if (script == Script::REACT)
            {
                script = Script::IDLE;
            }
        }
        else if (picture_ticks >= durations[static_cast<std::size_t>(picture)])
        {
            ++picture;
            picture_ticks = 0;
        }
        else
        {
            break;
        }
    }
    ++picture_ticks;
    nigel = Nigel{GetAnimation(script).animation, picture};
}

// ----- Into the states -----

void LoadScreenModel::EnterBar()
{
    // RunActionBar: the sprites cleared, the windows all lit, the arrow on Start
    phase = Phase::BAR;
    action = Action::START;
    source.reset();
    nigel.reset();
}

void LoadScreenModel::EnterSlots(Phase which, const Joypad& pad)
{
    // _pickSlot: idle, from the picture he was at
    phase = which;
    script = Script::IDLE;
    ignored = Directions(pad);
    directions = held = 0;
}

void LoadScreenModel::EnterAsk()
{
    phase = Phase::ASK;
    wait = ASK_WAIT;
    // On No where a save would be lost (an unreadable one may be a newer version's)
    answer = action == Action::COPY && slots.kind(cursor) == Kind::EMPTY ? YES : NO;
    // DrawSaveNigelStill
    script = Script::STILL;
    picture_ticks = picture = 0;
    AdvanceNigel();
}

void LoadScreenModel::BackOut()
{
    if (source)
    {
        cursor = *source;
        ShowCursor();
    }
    EnterBar();
}

// ----- Choosing -----

void LoadScreenModel::StepDim()
{
    // DarkenWindowPalette
    dim_ticks = std::min(dim_ticks + 1, rules.dim.steps * rules.dim.every);
}

int LoadScreenModel::TickArrow(int at, int choices, const Joypad& pad, const Joypad& last, std::vector<int>& sounds)
{
    const int way = pad.left && !last.left ? -1 : pad.right && !last.right ? 1 : 0;
    const int to = std::clamp(at + way, 0, choices - 1);
    if (to != at)
    {
        arrow_ticks = 0;
        sounds.push_back(rules.sounds.move);
    }
    ++arrow_ticks;
    return to;
}

LoadScreenModel::Move LoadScreenModel::ReadDPad(const Joypad& pad)
{
    ignored &= Directions(pad);
    const uint8_t last = std::exchange(directions, static_cast<uint8_t>(Directions(pad) & ~ignored));
    // Two axes at once: the one pressed last; on one, up and left first (InventoryModel::ReadDPad)
    if (!(last & VERTICAL) && (directions & VERTICAL))
    {
        vertical_pressed = clock;
    }
    if (!(last & HORIZONTAL) && (directions & HORIZONTAL))
    {
        horizontal_pressed = clock;
    }
    uint8_t now = directions;
    if ((now & VERTICAL) && (now & HORIZONTAL))
    {
        now &= horizontal_pressed > vertical_pressed ? HORIZONTAL : VERTICAL;
    }
    now = static_cast<uint8_t>(now & -now); // The lowest bit: up before down, left before right
    const bool fresh = now != held;
    held = now;
    held_for = fresh ? 0 : held_for + 1;
    if (!now || (!fresh && held_for != next_move))
    {
        return {};
    }
    int next = 0;
    for (const LoadScreenRules::Repeat& repeat : rules.repeat)
    {
        if (repeat.held <= held_for)
        {
            next = repeat.next;
        }
    }
    next_move = held_for + next;
    return {now, fresh, next};
}

void LoadScreenModel::MoveCursor(const Move& move, std::vector<int>& sounds)
{
    const int column = (cursor - 1) % grid.columns;
    int to = cursor;
    if (move.direction == UP && cursor > grid.columns)
    {
        to = cursor - grid.columns;
    }
    else if (move.direction == DOWN && RowOf(cursor) + 1 < AllRows())
    {
        // To the last slot where a short last row has none straight below
        to = std::min(cursor + grid.columns, rules.slots);
    }
    else if (move.direction == LEFT && column > 0)
    {
        to = cursor - 1;
    }
    else if (move.direction == RIGHT && column + 1 < grid.columns && cursor < rules.slots)
    {
        to = cursor + 1;
    }
    if (to == cursor)
    {
        return;
    }
    cursor = to;
    if (move.fresh || clock - move_sound >= rules.sound_every)
    {
        move_sound = clock;
        sounds.push_back(rules.sounds.move);
    }
    const int old_first = first_row;
    ClampFirstRow();
    // This tick is the scroll's first. It's over by the next move; where that comes too soon for one,
    // the rows show in their places at once.
    scroll = first_row - old_first;
    scroll_frames = move.next > 0 ? std::min(rules.scroll.frames, move.next) : rules.scroll.frames;
    scroll_left = scroll != 0 && scroll_frames >= rules.scroll.whole_rows_under ? scroll_frames - 1 : 0;
}

bool LoadScreenModel::Choose(const Joypad& pad)
{
    const Kind kind = slots.kind(cursor);
    if (phase == Phase::TO)
    {
        if (cursor == source || kind == Kind::UNREADABLE)
        {
            return false;
        }
        EnterAsk();
        return true;
    }
    switch (action)
    {
    case Action::START:
        if (kind == Kind::UNREADABLE || !slots.can_start(cursor))
        {
            return false;
        }
        phase = Phase::START;
        wait = START_WAIT;
        return true;
    case Action::COPY:
        if (kind != Kind::USED)
        {
            return false;
        }
        source = cursor;
        cursor = NextEmpty(cursor);
        ShowCursor();
        EnterSlots(Phase::TO, pad);
        wait = TO_WAIT;
        return true;
    case Action::DELETE_SLOT:
        if (kind == Kind::EMPTY)
        {
            return false;
        }
        EnterAsk();
        return true;
    }
    return false;
}

bool LoadScreenModel::Act()
{
    if (action == Action::COPY)
    {
        if (!slots.copy(*source, cursor))
        {
            BackOut();
            return false;
        }
        EnterBar();
        return true;
    }
    const bool done = slots.remove(cursor);
    EnterBar();
    wait = done ? DELETED_WAIT : 0;
    return done;
}

// ----- The ticks -----

void LoadScreenModel::StepFade()
{
    // FadeFromBlack and FadeToBlack: a level at once, then after each step's frames
    const int step = fade_ticks++ / rules.fade.frames;
    darkness = phase == Phase::FADE_IN ? rules.fade.steps - 1 - step : std::min(step + 1, rules.fade.steps);
}

void LoadScreenModel::TickBar(const Joypad& pad, const Joypad& last, bool b, bool choose, std::vector<int>& sounds)
{
    if (!b && !choose)
    {
        action = static_cast<Action>(TickArrow(static_cast<int>(action), BAR_CHOICES, pad, last, sounds));
        return;
    }
    arrow_ticks = 1;
    if (b)
    {
        // RunActionBar runs the selector again
        action = Action::START;
        return;
    }
    sounds.push_back(rules.sounds.choose);
    dim_ticks = 0;
    EnterSlots(Phase::PICK, pad);
}

void LoadScreenModel::TickSlots(const Joypad& pad, bool b, bool choose, std::vector<int>& sounds)
{
    const Move move = ReadDPad(pad);
    if (b || choose)
    {
        // A move due on this tick is dropped, and a scroll under way ends
        scroll_left = 0;
        if (b)
        {
            BackOut();
            return;
        }
        sounds.push_back(rules.sounds.choose);
        if (!Choose(pad))
        {
            // _igsCopyPick's buzz, and _pickSlot again: he goes on idle
            sounds.push_back(rules.sounds.refuse);
            script = Script::IDLE;
        }
        return;
    }
    if (move.direction)
    {
        if (move.fresh)
        {
            StartReact();
        }
        MoveCursor(move, sounds);
    }
    StepDim();
    AdvanceNigel();
}

void LoadScreenModel::TickAsk(const Joypad& pad, const Joypad& last, bool b, bool choose, std::vector<int>& sounds)
{
    if (!b && !choose)
    {
        answer = TickArrow(answer, ANSWERS, pad, last, sounds);
        StepDim();
        return;
    }
    arrow_ticks = 1;
    if (choose)
    {
        sounds.push_back(rules.sounds.choose);
        if (answer == YES)
        {
            if (!Act())
            {
                sounds.push_back(rules.sounds.refuse);
            }
            return;
        }
    }
    BackOut();
}

void LoadScreenModel::TickStart(bool button, std::vector<int>& sounds)
{
    // HandleGameStartInput: its frames, or a button, then FadeToBlack at once
    if (start_ticks >= rules.start.frames || button)
    {
        phase = Phase::FADE_OUT;
        fade_ticks = 0;
        StepFade();
        return;
    }
    start_frame = start_ticks++;
    // _nigelSwing
    if (start_frame == rules.start.swing)
    {
        sounds.push_back(rules.sounds.swing);
        StartReact();
        swinging = true;
    }
    else if (swinging && script != Script::REACT)
    {
        swinging = false;
        script = Script::STILL;
        picture_ticks = picture = 0;
    }
    AdvanceNigel();
}

std::vector<int> LoadScreenModel::Tick(const Joypad& pad)
{
    std::vector<int> sounds;
    if (phase == Phase::DONE)
    {
        return sounds;
    }
    ++clock;
    if (scroll_left > 0)
    {
        --scroll_left;
    }
    // Every tick's pad is kept, also where none is read: a button held into a state isn't a press
    const Joypad last = std::exchange(last_pad, pad);
    if (wait > 0)
    {
        --wait;
        ignored = Directions(pad);
        return sounds;
    }
    const bool b = pad.b && !last.b;
    const bool choose = !b && ((pad.a && !last.a) || (pad.c && !last.c) || (pad.start && !last.start));
    const int fade_length = rules.fade.steps * rules.fade.frames;
    switch (phase)
    {
    case Phase::FADE_IN:
        if (fade_ticks < fade_length)
        {
            StepFade();
            break;
        }
        // The bar comes up on a tick that reads nothing (_runArrowSelect's VBlank)
        EnterBar();
        break;
    case Phase::BAR:
        TickBar(pad, last, b, choose, sounds);
        break;
    case Phase::PICK:
    case Phase::TO:
        TickSlots(pad, b, choose, sounds);
        break;
    case Phase::ASK:
        TickAsk(pad, last, b, choose, sounds);
        break;
    case Phase::START:
        TickStart(b || choose, sounds);
        break;
    case Phase::FADE_OUT:
        StepFade();
        if (fade_ticks >= fade_length)
        {
            phase = Phase::DONE;
        }
        break;
    case Phase::DONE:
        break;
    }
    return sounds;
}
