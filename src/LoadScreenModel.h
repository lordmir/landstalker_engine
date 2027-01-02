#ifndef _LOAD_SCREEN_MODEL_H_
#define _LOAD_SCREEN_MODEL_H_

#include "LoadScreenRules.h"
#include "Player.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

// The load screen's logic, free of SDL: the game's save-select screen (InitGameSelectScreen and what
// it calls: saveselectmain.asm, saveselectmenu.asm, gamestartseq.asm) with as many slots as the rules
// have, in a grid of any size that scrolls. Ticked once a frame; the screen that owns it draws it.
// Slots are numbered from 1, as drawn, left to right, then down.
//
// Engine choices: a direction held repeats, ever faster; the list scrolls by rows with the light
// where it was on the screen; buttons count on their own fresh press, a direction held or not; a
// copy's target begins on the next empty slot, and backing out of one goes back to its source; empty
// slots can't be copied or deleted; the arrow begins on No where a save would be lost.
class LoadScreenModel
{
public:
    enum class Kind
    {
        EMPTY, // No file: starts a new game
        USED,
        UNREADABLE, // A file that can only be deleted
    };
    // The slots, kept by the screen's owner. Each is asked as it's needed, never remembered; a copy's
    // target is looked for through all of them in one tick, so kind answers from memory.
    struct Slots
    {
        std::function<Kind(int slot)> kind;
        // At the press that would start a slot, used or empty: whether it can be. If not, it buzzes
        // and the screen stays (the slot may be UNREADABLE from then on).
        std::function<bool(int slot)> can_start;
        // Do it, now: whether it was done. If not, it buzzes.
        std::function<bool(int from, int to)> copy;
        std::function<bool(int slot)> remove;
    };
    // The windows that fit, whoever worked it out: the whole view's, or those between touch controls.
    // At least 1 of each; rows past the last slot's aren't counted (GetGrid).
    struct Grid
    {
        int columns = 1;
        int rows = 1;
        bool operator==(const Grid&) const = default;
    };
    // cursor: 1 as the program starts, the slot played after a game
    LoadScreenModel(LoadScreenRules rules, Slots slots, int cursor, Grid grid);

    enum class Phase
    {
        FADE_IN,  // No input
        BAR,      // Start, Copy or Delete
        PICK,     // The slot for it
        TO,       // Where the source is copied
        ASK,      // Yes or No
        START,    // The start sequence
        FADE_OUT, // No input
        DONE,     // Black: the cursor's slot starts
    };
    enum class Action
    {
        START,
        COPY,
        DELETE_SLOT,
    };
    // At every tick and draw (a resize): the cursor keeps its slot, the list moves as little as needed
    // to show it (and one more row ahead), a scroll ends
    void SetGrid(Grid grid);
    // A frame: the sounds it starts, in the order the game queues them
    std::vector<int> Tick(const Joypad& pad);

    // ----- For drawing -----
    Phase GetPhase() const { return phase; }
    // The bar's choice, which PICK, TO and ASK are for
    Action GetAction() const { return action; }
    int GetCursor() const { return cursor; }
    // The slot being copied, in TO and its ASK
    std::optional<int> GetSource() const { return source; }
    Grid GetGrid() const { return grid; }
    int GetFirstRow() const { return first_row; } // From 0
    // The scroll still to show: the list is drawn this part of a row lower (after a move down;
    // negative: higher) than where it rests, the light and Nigel staying where they are. 0: none.
    double GetScrollRows() const;
    // The bar's arrow: on which of its choices (the action; in ASK 0 Yes, 1 No), and whether it shows
    int GetArrow() const;
    bool IsArrowShown() const;
    // The scroll arrows: only while choosing a slot and where there's more of the list, blinking
    bool IsScrollUpShown() const;
    bool IsScrollDownShown() const;
    // Colour levels lost, 0 to the fade's steps: the whole screen in the fades; the windows out of
    // the light (all but the cursor's and the source's; in START all but the cursor's); the bar
    int GetDarkness() const { return darkness; }
    int GetWindowTint() const;
    int GetBarTint() const;
    // The start sequence's frame, 0 to the rules' frames - 1 (the last one in FADE_OUT when it ran to
    // its end, the one it was left on otherwise)
    int GetStartFrame() const { return start_frame; }
    // Nigel in the light: the sprite's animation and its picture, or none (FADE_IN, BAR)
    struct Nigel
    {
        int animation = 0;
        int picture = 0;
        bool operator==(const Nigel&) const = default;
    };
    std::optional<Nigel> GetNigel() const;

private:
    // Nigel's scripts (_nigelAnimStill, _nigelAnimIdle, _nigelAnimReact)
    enum class Script
    {
        STILL,
        IDLE,
        REACT,
    };
    // A move that's due: its direction (a bit, 0: none), whether it's the press's, and the frames to
    // the next if it's held on
    struct Move
    {
        uint8_t direction = 0;
        bool fresh = false;
        int next = 0;
    };

    // ----- The states' ticks: b and choose are fresh presses (choose: A, C or Start, without B) -----
    void TickBar(const Joypad& pad, const Joypad& last, bool b, bool choose, std::vector<int>& sounds);
    // PICK and TO (_pickSlot)
    void TickSlots(const Joypad& pad, bool b, bool choose, std::vector<int>& sounds);
    void TickAsk(const Joypad& pad, const Joypad& last, bool b, bool choose, std::vector<int>& sounds);
    void TickStart(bool button, std::vector<int>& sounds);
    void StepFade();

    // ----- Into the states -----
    void EnterBar();
    void EnterSlots(Phase which, const Joypad& pad);
    void EnterAsk();
    // Out of a copy that isn't done: the cursor on its source again, and the bar
    void BackOut();

    // ----- Choosing -----
    // The slot chosen in PICK or TO, for the action: whether it can be
    bool Choose(const Joypad& pad);
    // Yes: whether it was done
    bool Act();
    // The arrow's tick with no button pressed (_alMove): its place after it
    int TickArrow(int at, int choices, const Joypad& pad, const Joypad& last, std::vector<int>& sounds);
    Move ReadDPad(const Joypad& pad);
    void MoveCursor(const Move& move, std::vector<int>& sounds);
    int NextEmpty(int slot) const;

    // ----- The list -----
    int RowOf(int slot) const { return (slot - 1) / grid.columns; }
    int AllRows() const { return (rules.slots + grid.columns - 1) / grid.columns; }
    // Moves the list as little as needed to show the cursor, with rows enough one more ahead
    void ClampFirstRow();
    // The cursor's row in the middle of the rows shown, where the list allows
    void CentreCursor();
    // After a jump: the same if the cursor isn't in view, otherwise at most the row ahead
    void ShowCursor();

    void StepDim();
    int GetStartSteps() const;
    const LoadScreenRules::Animation& GetAnimation(Script which) const;
    // StartSaveNigelAnim, _advanceNigelAnim
    void StartReact();
    void AdvanceNigel();

    LoadScreenRules rules;
    Slots slots;
    Grid grid;
    Phase phase = Phase::FADE_IN;
    Action action = Action::START;
    int cursor = 1;
    std::optional<int> source;
    int first_row = 0;
    int darkness = 0;
    int start_frame = 0;

    int clock = 0;      // Ticks since the screen came up
    int wait = 0;       // Ticks still to come that read no input
    int fade_ticks = 0; // Of the fade under way
    Joypad last_pad;    // The tick before's
    int answer = 0;     // The arrow in ASK
    int arrow_ticks = 0; // Its blink's (-$0A of the screen's stack frame)
    int dim_ticks = 0;
    int start_ticks = 0; // Frames of the start sequence run
    bool swinging = false;

    // The d-pad in PICK and TO: the directions that don't count until let go, the ones that did on the
    // tick before, when each axis was last pressed, and the one that counts: for how long, and when
    // its next move comes
    uint8_t ignored = 0, directions = 0, held = 0;
    int vertical_pressed = 0, horizontal_pressed = 0;
    int held_for = 0, next_move = 0;
    int move_sound = 0; // The clock at the last move's sound

    // The scroll still to show: its way (1 after a move down), its frames, and those left of them
    int scroll = 0, scroll_frames = 0, scroll_left = 0;

    // Nigel's script (-$16), the frames its picture has been up (-$17) and the picture (-$18), and what
    // was last drawn of it, which stays on the screen through ticks that draw nothing
    Script script = Script::STILL;
    int picture_ticks = 0, picture = 0;
    std::optional<Nigel> nigel;
};

#endif // _LOAD_SCREEN_MODEL_H_
