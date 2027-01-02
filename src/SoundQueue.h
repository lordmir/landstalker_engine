#ifndef _SOUND_QUEUE_H_
#define _SOUND_QUEUE_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

// The game's sound queue, byte for byte the same code in every release: trap #0 fills it
// (Trap00Handler, startup.asm:276-294) and each VBlank sends one entry on to the Z80 sound driver's
// mailbox (ProcessSoundQueue, interrupts.asm:208-307, called at :58). Every sound the game starts
// goes this way: effects, music and the driver's commands alike, sorted only here.
//
// A word is the param byte (high) and the id (low). Each VBlank takes the first word and:
//  - $FB: pops g_BGMStack (if deep) and sends the track left on top again;
//  - $FD-$FF (fade out, stop, mute): sent as they are, the stack untouched;
//  - $F0: holds the queue until the driver says it's ready (Z80 $1283);
//  - $FC: the param's low nibble to MUSIC_LEVEL, then $FC;
//  - an id (bit 7 ignored) equal to g_BGMStack's top (whatever its depth) is dropped, the VBlank
//    used up: so the music last sent doesn't start again;
//  - else, bit 7 set: cleared, the param to FADE_IN_PARAMETERS; an id up to $40: $0F to it. The id
//    is sent, and one below $40 (a track) pushed onto g_BGMStack.
// g_BGM, the room's music that RestoreBGM sends again, is not this queue's: it never reads it.
//
// Pure logic: what goes to the driver is what Vblank returns (Audio sends it).
class SoundQueue
{
public:
    static constexpr std::size_t SLOTS = 4;  // g_SoundQueue's words (ram.inc)
    static constexpr std::size_t STACK = 10; // g_BGMStack's bytes (ram.inc)

    // ProcessSoundQueue's operands (interrupts.asm)
    static constexpr uint8_t POP = 0xFB;          // cmpi.b #$FB: back to the track before
    static constexpr uint8_t FIRST_DIRECT = 0xFD; // cmpi.b #$FD / bcs: fade out, stop, mute
    static constexpr uint8_t WAIT = 0xF0;         // cmpi.b #$F0: wait for the driver
    static constexpr uint8_t LEVEL = 0xFC;        // cmpi.b #$FC: the music's level
    static constexpr uint8_t LEVEL_MASK = 0x0F;   // andi.b #$0F,d1
    static constexpr uint8_t REPEAT_MASK = 0x7F;  // andi.b #$7F,d0
    static constexpr uint8_t PARAM_BIT = 0x80;    // bclr #7,d0: the param is the fade-in's
    static constexpr uint8_t TRACKS_END = 0x40;   // cmpi.b #$40: ids up to it get FULL_FADE_IN, below it are tracks
    static constexpr uint8_t FULL_FADE_IN = 0x0F; // move.b #$0F,(Z80_MEM+$1FFC)

    // What one VBlank wrote to the Z80's mailbox (audio/ram.asm), in the order written
    struct Sent
    {
        std::optional<uint8_t> fade_in;     // $1FFC FADE_IN_PARAMETERS
        std::optional<uint8_t> music_level; // $1FFD MUSIC_LEVEL
        std::optional<uint8_t> command;     // $1FFF NEW_OPERATION (0: written, but the Z80 takes it as none)
        bool operator==(const Sent&) const = default;
    };

    // trap #0 with this word (the trap's word, or d0.w for $FFFF): into the first free (zero) slot,
    // or over the last when all four are taken. A zero word changes nothing.
    void Trap(uint16_t word);
    // ProcessSoundQueue at a VBlank. driver_ready: Z80 $1283, read only while a $F0 holds the queue.
    Sent Vblank(bool driver_ready);

    // g_BGMStack's top: the track last sent (0 after the RAM clear), whatever the depth
    uint8_t Top() const { return stack[0]; }

    // The whole state, for the oracle and the tests
    const std::array<uint16_t, SLOTS>& Words() const { return words; }
    const std::array<uint8_t, STACK>& Stack() const { return stack; }
    uint8_t Depth() const { return depth; }
    bool Waiting() const { return waiting; }
    void SetState(const std::array<uint16_t, SLOTS>& words_, const std::array<uint8_t, STACK>& stack_, uint8_t depth_,
                  bool waiting_)
    {
        words = words_;
        stack = stack_;
        depth = depth_;
        waiting = waiting_;
    }

private:
    std::array<uint16_t, SLOTS> words{};
    std::array<uint8_t, STACK> stack{};
    uint8_t depth = 0;    // g_BGMStackDepth
    bool waiting = false; // g_SndQueueWait
};

#endif // _SOUND_QUEUE_H_
