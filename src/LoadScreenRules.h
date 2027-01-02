#ifndef _LOAD_SCREEN_RULES_H_
#define _LOAD_SCREEN_RULES_H_

#include <vector>

// What the load screen's logic (LoadScreenModel) reads of the archive: the game's values from
// screens/loadgame.yaml and screens/fades.yaml, the engine's own from screens/layout.yaml's loadgame.
// Nothing here has a default: a screen without its data isn't opened. Where things are drawn isn't
// here (the drawing's rules). Times are in frames, sounds are trap #0 commands.
// Whoever reads them refuses a 0 for the frames between two steps or blinks (fade.frames, dim.every,
// arrow_blink, start.fade_every, scroll_arrows_blink), which the model divides by.
struct LoadScreenRules
{
    // ----- The game's -----
    // FadeFromBlack, FadeToBlack: the colour levels from black to full, and the frames each stays
    struct Fade
    {
        int steps = 0;
        int frames = 0;
    };
    Fade fade;
    // The windows out of the light: levels they lose once choosing begins, one every so many frames
    struct Dim
    {
        int steps = 0;
        int every = 0;
    };
    Dim dim;
    int arrow_blink = 0; // The bar's arrow: frames shown, then as many hidden
    // HandleGameStartInput, in its frame counter
    struct Start
    {
        int frames = 0;     // Then the fade to black
        int fade_from = 0;  // All but the chosen window lose a level here
        int fade_every = 0; // and again every so many frames
        int swing = 0;      // The sword's sound and Nigel's swing
    };
    Start start;
    // Nigel's scripts: the sprite's animation, and the frames each of its pictures stays (one picture
    // or more, each at least 1 frame)
    struct Animation
    {
        int animation = 0;
        std::vector<int> durations;
    };
    Animation still; // At Yes/No, and once he has swung in the start sequence
    Animation idle;
    Animation react; // A direction pressed, and the start's swing
    struct Sounds
    {
        int move = 0;
        int choose = 0;
        int refuse = 0;
        int swing = 0;
    };
    Sounds sounds;

    // ----- The engine's -----
    int slots = 0;
    struct Scroll
    {
        int frames = 0;              // A row's scroll, when no move comes sooner
        int look_ahead_from_rows = 0; // Rows shown from which one more stays in sight ahead
        int whole_rows_under = 0;     // No scroll is drawn when the next move comes in fewer frames
    };
    Scroll scroll;
    // A direction held: for so long, the frames to its next move. By held, the first 0.
    struct Repeat
    {
        int held = 0;
        int next = 0;
    };
    std::vector<Repeat> repeat;
    int sound_every = 0;         // The frames between two move sounds of a direction held, at least
    int scroll_arrows_blink = 0; // Frames shown, then as many hidden
};

#endif // _LOAD_SCREEN_RULES_H_
