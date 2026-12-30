#ifndef _VIRTUAL_PAD_H_
#define _VIRTUAL_PAD_H_

#include <optional>

// A joypad pressed by something other than the keyboard: the web page's touch controls
// (src/web/shell.html), through the functions VirtualPad.cpp exports to the page. Its buttons add
// to the keyboard's. Nothing presses it in a native build.
namespace VirtualPad
{
    // The buttons, as bits of a mask. The page's controls use the same numbers.
    enum Button : unsigned int
    {
        UP = 1 << 0,
        DOWN = 1 << 1,
        LEFT = 1 << 2,
        RIGHT = 1 << 3,
        A = 1 << 4,
        B = 1 << 5,
        C = 1 << 6,
        START = 1 << 7,
        TEXT = 1 << 8, // Tap the canvas to advance dialogue independently of Start
        ALL_BUTTONS = (1 << 9) - 1
    };

    // What the page's other buttons ask for, once per press. The page uses the same numbers.
    enum class Command : int
    {
        PREVIOUS_ROOM = 0,
        NEXT_ROOM = 1,
        STOP_PLAYBACK = 2, // F2's: the controller playback stopped (the way out of a lock)
        DEBUG_MENU = 3,    // F1's: the game's debug menu asked for (RoomSession::RequestDebugMenu)
    };

    // Hold exactly these buttons from now on
    void SetButtons(unsigned int buttons);
    // The buttons to read for one tick of the game: those held now, and any pressed since the last
    // tick's were taken, so a tap shorter than a tick still counts as pressed for one
    unsigned int TakeButtons();
    // Ask for a command, to be carried out before the next frame that shows a room (commands given
    // while there's none are dropped)
    void PushCommand(int command);
    // The oldest command not yet carried out, if any
    std::optional<Command> TakeCommand();
}

#endif // _VIRTUAL_PAD_H_
