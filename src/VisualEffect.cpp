#include "VisualEffect.h"
#include "SoundIds.h"

#include <algorithm>
#include <cmath>

namespace
{
    // The flashes' colour transforms (screenflash.asm), as Colour applies them
    constexpr int BLACK_FLASH = 1;
    constexpr int WHITE_FLASH = 2;
    constexpr int RED_FLASH = 3;

    // The brightness at which every component is at its top: the screen white
    constexpr int WHITE = 7;

    // The Nole warp (nolewarpfx.asm, nolewarpupdate.asm): code operands, the same in every release
    constexpr int NOLE_OUT_TIMER_SKIP = 0x1A4;   // The warp out's timer steps by 2 from here
    constexpr int NOLE_IN_TIMER = 0x168;         // The warp in's timer counts down from here
    constexpr int NOLE_KAZALT_LAST = 0x23A;      // NoleWarpOutTick's d0: the Kazalt flash up to here,
                                                 // the whitening after
    constexpr int NOLE_STROBE_FIRST = 0x172;     // ContinueKazaltWarpFx: the strobe from here
    constexpr int NOLE_WHITEN = 0x1C;            // The whitening's countdown, a pass every 4 frames
    constexpr int NOLE_OUT_FIRST_LEVEL = 1;      // NoleWarpRampUpParams: $200, up $200 a pass
    constexpr int NOLE_IN_FIRST_LEVEL = 6;       // NoleWarpRampDownParams: $C00, down $200 a pass
    constexpr int NOLE_STARS_FROM = 0x3C;        // NoleWarpAnimateStars: none below this timer
    constexpr int NOLE_PRE_ROLL = 0x3C;          // _nwPreRoll's passes (dbf from $3B)
    // The warp in seeds its star count from the word at address 300 ($12C) of the ROM's vector
    // table, $2020 in all six releases: always the most stars
    constexpr int NOLE_IN_STAR_COUNT = 0x2020;
    constexpr int NOLE_MOST_STARS = 0x28;
    constexpr int STAR_RESPAWN_AGE = 0xA0;       // _updateStar
    constexpr int STAR_FIRST_RADIUS = 0x18;      // + rand(8)
    constexpr int STAR_RADIUS_STEP = 2;
    constexpr int STAR_LEAST_RADIUS = 0x10;
    constexpr int STAR_FIRST_RATE = 2;           // + rand(2); the age rises by the rate + 1
    // The alternative warps' (9, A) fountain: centred at VDP ($130, $C8) instead of ($120, $F0)
    constexpr int ALT_CENTRE_X = 0x10;
    constexpr int ALT_CENTRE_Y = -0x28;
    // The tree warp's waves (_twBuildHScroll, treewarpfx.asm): the sine times an amplitude of at
    // most $7F, shifted down 10
    constexpr int WAVE_MOST_AMPLITUDE = 127;
    constexpr int WAVE_SHIFT = 10;
}

int VisualEffect::BandEnd(int tick, int band)
{
    const int phase = std::max(tick - 24 + 6 * band, 0);
    const int row = phase * phase / 16;
    return row >= 183 ? 223 : row;
}

int VisualEffect::Sine(int angle)
{
    return static_cast<int>(std::trunc(256 * std::sin((angle & 255) * 6.283185307179586 / 256)));
}

int VisualEffect::LineOffset(int y, const SineTable& sine) const
{
    const int loop_frame = frame - 1 - TREE_LEAD;
    if (loop_frame < 0)
    {
        return 0;
    }
    const int counter = (id == Id::TREE_OUT ? 255 : 127) - loop_frame;
    const int amplitude = std::min(WAVE_MOST_AMPLITUDE, std::min(counter, 256 - counter));
    return (sine.Sine(counter * 6 + y * 8) * amplitude) >> WAVE_SHIFT;
}

uint16_t VisualEffect::Colour(uint16_t colour, Line line) const
{
    // The Nole warp's darkening covers the room's line alone (_darkenPasses: 16 colours); the
    // brightness and the flashes every line but the status bar's, which only the Nole warp's
    // whitening covers
    if (line == Line::STATUS_BAR && !((IsNoleIn(id) || IsNoleOut(id)) && brightness > 0))
    {
        return colour;
    }
    const int darker = line == Line::ROOM ? dim : 0;
    if (brightness || darker)
    {
        int result = 0;
        for (int shift = 1; shift <= 9; shift += 4)
        {
            result |= std::clamp(std::max(0, ((colour >> shift) & 7) - darker) + brightness, 0, 7) << shift;
        }
        colour = static_cast<uint16_t>(result);
    }
    if (line == Line::STATUS_BAR)
    {
        return colour;
    }
    if (flash == RED_FLASH)
    {
        // RedFlash shifts each byte separately. The remaining blue bit is below
        // the DAC precision and the shifted low byte never reaches bit 5.
        return colour & 14;
    }
    if (flash)
    {
        const int grey = ((colour & 14) + ((colour >> 4) & 14) + ((colour >> 8) & 14)) / 3;
        return ((flash == WHITE_FLASH ? ~grey : grey) & 14) * 0x111;
    }
    return colour;
}

bool VisualEffect::MixesChannels(Line line) const
{
    return flash != 0 && flash != RED_FLASH && line != Line::STATUS_BAR;
}

VisualEffect VisualEffect::WithColours(Id effect, int dim, int brightness, int flash)
{
    VisualEffect state;
    state.id = effect;
    state.frame = 0;
    state.dim = dim;
    state.brightness = brightness;
    state.flash = flash;
    return state;
}

std::optional<int> VisualEffect::KazaltIndex() const
{
    return kazalt >= 0 ? std::optional<int>(kazalt) : std::nullopt;
}

void VisualEffect::AnimateStars(GameRandom& random)
{
    // The stars are parked off screen, then (past $3C) the first star_count / 16 + 1 are moved on
    // and shown. The count's seed rises by 2 a frame on the way out; on the way in it stays put.
    count = 0;
    if (timer < NOLE_STARS_FROM)
    {
        return;
    }
    count = std::min(star_count >> 4, NOLE_MOST_STARS - 1) + 1;
    star_count = IsNoleIn(id) ? std::max(star_count - 1, 0) : star_count + 1;
    for (int i = 0; i < count; ++i)
    {
        Star& star = stars[i];
        // _updateStar: one risen far enough starts again
        if (star.age >= STAR_RESPAWN_AGE)
        {
            star.radius = STAR_FIRST_RADIUS + random.Next(8);
            star.angle = random.Next(256);
            star.age = 0;
            star.rate = STAR_FIRST_RATE + random.Next(2);
        }
        star.radius = std::max(star.radius - STAR_RADIUS_STEP, STAR_LEAST_RADIUS);
        star.age += star.rate + 1;
    }
    star_count += 1;
}

VisualEffect::Offset VisualEffect::Place(const Star& star, const SineTable& sine) const
{
    // On a half-height ellipse about the centre, lifted by its age. The game works this out in
    // unsigned bytes and words, which sends some stars off the screen; here it's signed (an
    // engine choice: every star shows)
    const bool alternative = id >= Id::ALT_OUT;
    const int a = (sine.Sine(star.angle) * star.radius) >> 8;
    const int b = (sine.Sine(star.angle + 64) * star.radius) >> 8;
    return {a - b + (alternative ? ALT_CENTRE_X : 0), ((a + b) >> 1) - star.age + (alternative ? ALT_CENTRE_Y : 0)};
}

int VisualEffect::RunNoleLoop(GameRandom& random)
{
    const bool incoming = IsNoleIn(id);
    int sound = 0;
    AnimateStars(random);
    // NoleWarpInTick: the white steps down to the room's colours, a pass every 4 frames
    if (incoming && whiten > 0 && (--whiten & 3) == 0)
    {
        brightness = level--;
    }
    // NoleWarpOutTick (with $23A, both ways: the warp in's timer never passes it)
    if (timer <= NOLE_KAZALT_LAST)
    {
        // ContinueKazaltWarpFx: 4 frames in 16 white (WhiteFlash), otherwise the colours as they
        // are (CopyBasePaletteToActivePalette)
        if (timer >= NOLE_STROBE_FIRST)
        {
            flash = ((timer >> 2) & 3) == 0 ? WHITE_FLASH : 0;
        }
        // NoleWarpKazaltFlash: the sound every $20 steps of the timer (twice: the timer's bit 0 is
        // left out), and a step of KazaltWarpPalette in colours 13 and 14
        if ((timer & 0x1E) == 0)
        {
            sound = SoundIds::SND_KAZALT_WARP;
        }
        kazalt = (timer >> 2) & 7;
    }
    else if (!incoming && whiten > 0)
    {
        // The whitening: the warp pad's sound as it starts, a pass up every 4 frames, each from
        // the room's (darkened) colours, so the flash and the Kazalt colours go
        if (whiten == NOLE_WHITEN)
        {
            sound = SoundIds::SND_WARP_PAD;
        }
        if ((--whiten & 3) == 0)
        {
            brightness = level++;
            flash = 0;
            kazalt = -1;
        }
    }
    if (incoming)
    {
        timer = std::max(timer - 1, 0);
    }
    else
    {
        // Past $1A4 the timer skips the odd values, so the strobe comes on faster
        timer += timer + 1 >= NOLE_OUT_TIMER_SKIP ? 2 : 1;
    }
    return sound;
}

void VisualEffect::Start(Id effect)
{
    *this = VisualEffect{};
    id = effect;
    frame = 0;
    if (IsFlash(id))
    {
        flash = static_cast<int>(id) - static_cast<int>(Id::BLACK) + BLACK_FLASH;
    }
    else if (IsNoleIn(id))
    {
        timer = NOLE_IN_TIMER;
        star_count = NOLE_IN_STAR_COUNT;
        whiten = NOLE_WHITEN;
        level = NOLE_IN_FIRST_LEVEL;
    }
    else if (IsNoleOut(id))
    {
        whiten = NOLE_WHITEN;
        level = NOLE_OUT_FIRST_LEVEL;
    }
}

void VisualEffect::Stop()
{
    *this = VisualEffect{};
}

int VisualEffect::Tick(GameRandom& random)
{
    if (!Active() || IsFlash(id))
    {
        return 0;
    }
    if (++frame > Duration(id))
    {
        Stop();
        return 0;
    }
    const int f = frame - 1;
    if (id <= Id::PAD_ALT)
    {
        return f == 0 ? SoundIds::SND_WARP_PAD : 0;
    }
    if (Waves())
    {
        // The lead frame shows the room as it was: at full brightness on the way out, still black
        // on the way in (the new room's colours are only in the base palette yet)
        const int g = f - TREE_LEAD;
        brightness = g < 0 ? (id == Id::TREE_OUT ? 0 : -WHITE) :
                     id == Id::TREE_OUT ? -std::clamp((g - 95) / 4, 0, 7) :
                                          std::min(0, (g + 1) / 4 - 7);
        return 0;
    }
    if (IsNoleOut(id))
    {
        if (f >= NOLE_OUT_LEAD)
        {
            return RunNoleLoop(random);
        }
        // The fade to black's first three steps (_fadeStepSleep), between the long waits; the
        // main loop's whitening starts from there (the darkened colours become the base palette)
        dim = f < NOLE_SLEEP_LONG ? 0 : std::min((f - NOLE_SLEEP_LONG) / NOLE_SLEEP_STEP + 1, 3);
        return 0;
    }
    // The warp in. The room's colours are darkened three steps (the base the whitening comes down
    // to) and the screen is white; on the second frame the stars are pre-rolled (and shown, white on
    // white)
    const int loop_start = NOLE_IN_LEAD;
    const int tail_start = loop_start + NOLE_IN_LOOP;
    const int fade_start = tail_start + NOLE_IN_TAIL;
    if (f < loop_start)
    {
        dim = 3;
        brightness = WHITE;
        if (f == loop_start - 1)
        {
            for (int i = 0; i < NOLE_PRE_ROLL; ++i)
            {
                AnimateStars(random);
            }
        }
        return 0;
    }
    if (f < tail_start)
    {
        return RunNoleLoop(random);
    }
    // The wait keeps the last frame's colours, the Kazalt pair included, until the fade in's first
    // passes (from the room's own colours: four at once, then a step every 20 frames)
    if (f >= fade_start)
    {
        kazalt = -1;
        dim = f == fade_start ? 3 : 2 - (f - fade_start - 1) / NOLE_SLEEP_STEP;
    }
    return 0;
}
