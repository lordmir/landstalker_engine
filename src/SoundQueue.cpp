#include "SoundQueue.h"

#include <algorithm>

// Trap00Handler (startup.asm:276-294): tst.w (a0)+ / dbeq d0 over the four slots, then
// move.w d1,-2(a0): the first zero slot, or the last when none is
void SoundQueue::Trap(uint16_t word)
{
    const auto free = std::find(words.begin(), words.end(), 0);
    *(free == words.end() ? words.end() - 1 : free) = word;
}

// ProcessSoundQueue (interrupts.asm:208-307)
SoundQueue::Sent SoundQueue::Vblank(bool driver_ready)
{
    Sent sent;
    // (:213-218) A $F0 holds the queue until the driver's $1283 is set
    if (waiting)
    {
        if (!driver_ready)
        {
            return sent;
        }
        waiting = false;
    }
    // (:220-230) Nothing if all eight bytes are clear; else the first word, the rest moved up
    if (std::all_of(words.begin(), words.end(), [](uint16_t word) { return word == 0; }))
    {
        return sent;
    }
    const uint8_t param = static_cast<uint8_t>(words[0] >> 8);
    uint8_t id = static_cast<uint8_t>(words[0]);
    std::move(words.begin() + 1, words.end(), words.begin());
    words.back() = 0;
    // (:231-247) $FB: pop (stack[9] stays as it was), then the top again
    if (id == POP)
    {
        if (depth != 0)
        {
            std::move(stack.begin() + 1, stack.end(), stack.begin());
            --depth;
        }
        sent.command = stack[0];
        return sent;
    }
    // (:249-253) Fade out, stop, mute: as they are
    if (id >= FIRST_DIRECT)
    {
        sent.command = id;
        return sent;
    }
    // (:255-259)
    if (id == WAIT)
    {
        waiting = true;
        return sent;
    }
    // (:261-267)
    if (id == LEVEL)
    {
        sent.music_level = static_cast<uint8_t>(param & LEVEL_MASK);
        sent.command = id;
        return sent;
    }
    // (:269-275) The track on top again: dropped, this VBlank used
    if ((id & REPEAT_MASK) == stack[0])
    {
        return sent;
    }
    // (:277-286)
    if (id & PARAM_BIT)
    {
        id = static_cast<uint8_t>(id & ~PARAM_BIT);
        sent.fade_in = param;
    }
    else if (id <= TRACKS_END) // (cmpi.b / bgt: signed, but the id is below $80 here)
    {
        sent.fade_in = FULL_FADE_IN;
    }
    // (:288-303) Sent; a track pushed (stack[9] lost), the depth counted up to 10 (a signed bge)
    sent.command = id;
    if (id < TRACKS_END)
    {
        std::move_backward(stack.begin(), stack.end() - 1, stack.end());
        stack[0] = id;
        if (static_cast<int8_t>(depth) < static_cast<int8_t>(STACK))
        {
            ++depth;
        }
    }
    return sent;
}
