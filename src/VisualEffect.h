#pragma once

#include "GameRandom.h"
#include "SineTable.h"

#include <array>
#include <cstdint>
#include <optional>

// The game's visual effects, in VisualFXTable's order (DoVisualEffect): the warp pads' sweep, the
// tree warp's waves, the screen flashes, and the Nole (Kazalt) warp's star fountain. Each frame of
// one is a Tick, the game stopped meanwhile; this says what to show (the colours, the stars, the
// waves) and the sounds to start. Nothing here draws or plays.
class VisualEffect
{
public:
    enum class Id { PAD, PAD_ALT, TREE_OUT, TREE_IN, BLACK, WHITE, RED, NOLE_OUT, NOLE_IN, ALT_OUT, ALT_IN };
    // How many there are: an index from the game's data (DoVisualEffect's d0) is an Id below this
    static constexpr int ID_COUNT = static_cast<int>(Id::ALT_IN) + 1;
    // A colour's palette line: the room's (line 0: its tiles, and the sprites drawn in its
    // palette), the status bar's (line 3's colours 10-15), or any other (the player's, the
    // entities' own). The status bar's are left alone but by the Nole warp's whitening, the only
    // pass over all 64 colours (_brightenPass and the white fill: the flashes cover 58, the tree
    // and pad warps 56, the fades $3A)
    enum class Line { ROOM, STATUS_BAR, OTHER };
    // A star of the Nole warp's fountain (a record of NoleWarp's _nw_stars)
    struct Star
    {
        int radius = 0, angle = 0, age = 255, rate = 0;
    };

    // NoleWarp's waits (nolewarpfx.asm), in frames: Sleep(n) waits n + 1 frames (WaitUntilVBlank,
    // then dbf: vdpcopy.asm), and FlushDMACopyQueue one
    static constexpr int NOLE_SLEEP_LONG = 0x3C + 1;  // moveq #$3C,d0 before and after the fade steps
    static constexpr int NOLE_SLEEP_STEP = 19 + 1;    // _fadeStepSleep
    static constexpr int NOLE_SLEEP_TAIL = 0x1E + 1;  // _nwFadeIn
    // Warp out: 60 frames, three fade steps, 60 more, the star tile's upload, then the main loop
    static constexpr int NOLE_OUT_LEAD = NOLE_SLEEP_LONG + 3 * NOLE_SLEEP_STEP + NOLE_SLEEP_LONG + 1;
    static constexpr int NOLE_OUT_LOOP = 0x258 + 1;
    // Warp in: the white palette's upload and the star tile's, the main loop, a wait, then the fade
    // in from black: four passes at once, then three steps
    static constexpr int NOLE_IN_LEAD = 2;
    static constexpr int NOLE_IN_LOOP = 0x168 + 1;
    static constexpr int NOLE_IN_TAIL = NOLE_SLEEP_TAIL;
    static constexpr int NOLE_IN_FADE = 1 + 3 * NOLE_SLEEP_STEP;
    // TreeWarpFx (treewarpfx.asm), both ways: the unwaved scroll table's upload (FlushDMACopyQueue,
    // a frame showing the screen as the effect found it), then the wave loop (d7 $FF down to $80
    // out, dbf from $7F in)
    static constexpr int TREE_LEAD = 1;
    static constexpr int TREE_LOOP = 0x80;

    static constexpr bool IsFlash(Id effect) { return effect >= Id::BLACK && effect <= Id::RED; }
    static constexpr bool IsNoleIn(Id effect) { return effect == Id::NOLE_IN || effect == Id::ALT_IN; }
    static constexpr bool IsNoleOut(Id effect) { return effect == Id::NOLE_OUT || effect == Id::ALT_OUT; }
    // How many frames the effect lasts; 0 for a flash, which holds the screen's colours until it is
    // stopped (the game's flashes rewrite the palette and return: screenflash.asm)
    static constexpr int Duration(Id effect)
    {
        if (effect <= Id::PAD_ALT) return 81;
        if (effect <= Id::TREE_IN) return TREE_LEAD + TREE_LOOP;
        if (IsFlash(effect)) return 0;
        return IsNoleIn(effect) ? NOLE_IN_LEAD + NOLE_IN_LOOP + NOLE_IN_TAIL + NOLE_IN_FADE : NOLE_OUT_LEAD + NOLE_OUT_LOOP;
    }

    Id GetId() const { return id; }
    // Start the effect afresh. A flash shows at once; the others from their first Tick.
    void Start(Id effect);
    // End it (a flash, say), the screen as it was
    void Stop();
    bool Active() const { return frame >= 0; }
    // The next frame (1/60s), drawing any random numbers from random: the sound to start, or zero.
    // The effect ends on the tick after its Duration (a flash goes on until Stop).
    int Tick(GameRandom& random);

    // The tree warp: how far line y of the screen is shifted to the right (_twBuildHScroll adds it to the
    // planes' H-scroll), by the game's sine table
    int LineOffset(int y, const SineTable& sine) const;
    bool Waves() const { return Active() && (id == Id::TREE_OUT || id == Id::TREE_IN); }
    // The warp pad's sweep: its frame (see BandEnd), or -1
    int Sweep() const { return Active() && id <= Id::PAD_ALT ? frame - 1 : -1; }
    // The screen line a band of the warp pad's sweep (0-7, darkest first) ends above, on a frame
    static int BandEnd(int tick, int band);
    // A colour of a palette line as the effect shows it now
    uint16_t Colour(uint16_t colour, Line line) const;
    // Whether Colour mixes a colour's channels in a line of that kind now (the black and white
    // flashes' grey: every line but the status bar's), rather than changing each on its own
    bool MixesChannels(Line line) const;
    // An effect showing these colours (for the colour tests): the room line's dim (0-7), the
    // brightness (-7 to 7) and the flash (0 none, 1 black, 2 white, 3 red), as effect's frame 0
    static VisualEffect WithColours(Id effect, int dim, int brightness, int flash);
    // The Nole warp's step of KazaltWarpPalette that replaces the room line's colours 13 and 14
    // (NoleWarpKazaltFlash, whatever else the effect does to the palette), or none
    std::optional<int> KazaltIndex() const;
    // The stars to show (the Nole warp's), the first Count() of Stars()
    const Star* Stars() const { return stars.data(); }
    int Count() const { return count; }
    // A star's sprite's top left, from the middle of the game's screen (160, 112), which is 8 pixels
    // below the player's anchor, by the game's sine table
    struct Offset
    {
        int x = 0, y = 0;
    };
    Offset Place(const Star& star, const SineTable& sine) const;
    // Changes whenever the colours shown do
    int PaletteKey() const { return (((brightness + 7) + 16 * dim) * 4 + flash) * 16 + kazalt + 1; }

    // The game's sine table, computed (256 steps to a turn, in 256ths, rounded towards zero): the Spell
    // Book's only, until it takes the archive's (RoomDialogue.cpp's GameSine). The effects here read
    // the table they are given.
    static int Sine(int angle);

private:
    // The Nole warp's main loop, a frame of it (_nwMainLoop): the stars, the whitening, the Kazalt
    // strobe and its colours, then the timer
    int RunNoleLoop(GameRandom& random);
    // NoleWarpAnimateStars
    void AnimateStars(GameRandom& random);

    Id id = Id::PAD;
    int frame = -1, brightness = 0, dim = 0, flash = 0;
    int kazalt = -1;
    // The Nole warp's state (NoleWarp's stack frame): its timer, the whitening's countdown and
    // level (in steps of a colour component), and the star count's seed
    int timer = 0, whiten = 0, level = 0, star_count = 0;
    int count = 0;
    std::array<Star, 40> stars{};
};
