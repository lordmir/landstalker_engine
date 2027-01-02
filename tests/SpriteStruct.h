#ifndef _TESTS_SPRITE_STRUCT_H_
#define _TESTS_SPRITE_STRUCT_H_

// What the oracles of a sprite's pose share (SpriteFrameOracle.cpp, PlayerSpriteOracle.cpp): the game's
// sprite table as bytes, random structs of it, and sprite_frame::AnimatedSprite read out of a struct
// and written back into it

#include "ActionRules.h"
#include "SpriteCollision.h"
#include "SpriteFrame.h"
#include "scenario/ModelDriver.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>

namespace sprite_struct
{
    namespace off = lsgm::off;
    using Rng = std::mt19937;

    constexpr uint32_t ANIM_FLAGS = scenario::ANIM_FLAGS;
    constexpr uint32_t STRUCT_SIZE = lsgm::SPRITE_SIZE;
    constexpr int SLOTS = 15; // UpdateFrames' (moveq #14,d7)
    constexpr uint8_t PARKED_X = 0x7F, END_X = 0xFF;
    constexpr uint8_t TS_HFLIP = 0x08, AC_FRAME_DIRTY = 0x80, RF_LAYOUT_DIRTY = 0x80;
    constexpr uint8_t STOCK_MASK = 0x07; // The reference model's (every release's)

    // Player_X and Sprite1 to Sprite15, as bytes
    using Table = std::array<uint8_t, (SLOTS + 1) * STRUCT_SIZE>;

    inline uint16_t Word(const Table& t, uint32_t at) { return static_cast<uint16_t>(t[at] << 8 | t[at + 1]); }
    inline void SetWord(Table& t, uint32_t at, uint16_t value)
    {
        t[at] = static_cast<uint8_t>(value >> 8);
        t[at + 1] = static_cast<uint8_t>(value);
    }

    template <class T, std::size_t N> inline T Pick(Rng& rng, const T (&from)[N]) { return from[rng() % N]; }
    inline bool OneIn(Rng& rng, uint32_t n) { return rng() % n == 0; }
    inline uint8_t Byte(Rng& rng) { return static_cast<uint8_t>(rng()); }

    // QueuedAction, of every kind the routine tells apart
    inline uint16_t RandomAction(Rng& rng)
    {
        constexpr uint16_t WALK[] = {0x0001, 0x0002, 0x0004, 0x0008};
        constexpr uint16_t AIR[] = {0x0010, 0x0020};
        constexpr uint16_t REST[] = {0x0040, 0x0080, 0x00C0, 0x0800, 0x1000, 0x4000};
        const auto walk = static_cast<uint16_t>(OneIn(rng, 2) ? Pick(rng, WALK) : 0);
        switch (rng() % 12)
        {
        case 0: case 1: return 0;
        case 2: case 3: case 4: return Pick(rng, WALK);
        case 5: case 6: return static_cast<uint16_t>(Pick(rng, AIR) | walk);
        case 7: return static_cast<uint16_t>((rng() % 7 + 1) << 8 | walk | (OneIn(rng, 4) ? Pick(rng, AIR) : 0));
        case 8: return static_cast<uint16_t>(0x2000 | walk | (OneIn(rng, 4) ? 0x0100 : 0));
        case 9: return static_cast<uint16_t>(0x00FF | (OneIn(rng, 2) ? 0 : rng() & 0x7F00));
        case 10: return static_cast<uint16_t>(Pick(rng, REST) | walk);
        default: return static_cast<uint16_t>(rng());
        }
    }

    inline uint16_t RandomPrevious(Rng& rng, uint16_t action)
    {
        switch (rng() % 8)
        {
        case 0: case 1: case 2: return action;
        case 3: return sprite_frame::ACTION_NONE;
        case 4: return static_cast<uint16_t>(rng() & 0x07C0);
        default: return RandomAction(rng);
        }
    }

    inline uint8_t RandomSpeed(Rng& rng)
    {
        constexpr uint8_t SPEEDS[] = {0, 1, 2, 4, 8};
        return OneIn(rng, 6) ? Byte(rng) : Pick(rng, SPEEDS);
    }

    inline uint8_t RandomFlags(Rng& rng)
    {
        constexpr uint8_t STOCK[] = {0x00, 0x01, 0x03, 0x05, 0x08, 0x09, 0x11, 0x25, 0x45};
        return OneIn(rng, 3) ? Pick(rng, STOCK) : static_cast<uint8_t>(rng() & 0x7F);
    }

    // The slot's fields a frame reads, at random, in a struct of random bytes
    inline void RandomStruct(Table& t, uint32_t a, Rng& rng)
    {
        for (uint32_t i = 0; i < STRUCT_SIZE; ++i)
        {
            t[a + i] = Byte(rng);
        }
        const uint16_t action = RandomAction(rng);
        SetWord(t, a + off::QueuedAction, action);
        SetWord(t, a + off::PrevAction, RandomPrevious(rng, action));
        // (A pose SpritePose holds: whole animations and frames)
        SetWord(t, a + off::AnimationIndex, static_cast<uint16_t>(rng() % 0x12 * 4));
        SetWord(t, a + off::AnimationFrame, static_cast<uint16_t>(rng() % 8 * 4));
        t[a + off::Speed] = RandomSpeed(rng);
        t[a + off::AnimPhase] = OneIn(rng, 2) ? static_cast<uint8_t>(rng() % 0x48) : Byte(rng);
        t[a + off::AnimCtrl] = OneIn(rng, 12) ? static_cast<uint8_t>(rng() & AC_FRAME_DIRTY)
                                              : static_cast<uint8_t>(1 | (OneIn(rng, 6) ? AC_FRAME_DIRTY : 0));
        t[a + ANIM_FLAGS] = RandomFlags(rng);
        t[a + off::InteractFlags] = static_cast<uint8_t>((Byte(rng) & 0xFC) | (OneIn(rng, 6) ? 1 : 0) | (OneIn(rng, 4) ? 2 : 0));
        t[a + off::CombatFlags] = static_cast<uint8_t>((Byte(rng) & 0xBD) | (OneIn(rng, 4) ? 0x02 : 0) | (OneIn(rng, 4) ? 0x40 : 0));
        t[a + off::RenderFlags] = static_cast<uint8_t>((Byte(rng) & 0xF8) | (OneIn(rng, 2) ? rng() & 7 : 0));
    }

    inline sprite_frame::AnimatedSprite Read(const Table& t, uint32_t a)
    {
        sprite_frame::AnimatedSprite s;
        s.pose.animation = Word(t, a + off::AnimationIndex) / 4u;
        s.pose.frame = Word(t, a + off::AnimationFrame) / 4u;
        s.pose.hflip = t[a + off::TileSource] & TS_HFLIP;
        s.phase = t[a + off::AnimPhase];
        s.previous = Word(t, a + off::PrevAction);
        s.frame_dirty = t[a + off::AnimCtrl] & AC_FRAME_DIRTY;
        s.no_draw = t[a + off::InteractFlags] & SpriteBody::IF_NO_DRAW;
        s.action = Word(t, a + off::QueuedAction);
        s.speed = t[a + off::Speed];
        s.flags = t[a + ANIM_FLAGS];
        s.facing = static_cast<Facing>(t[a + off::RotationAndSize] >> 6);
        s.animates = (t[a + off::AnimCtrl] & ~AC_FRAME_DIRTY) != 0;
        s.no_rotate = t[a + off::InteractFlags] & SpriteBody::IF_NO_ROTATE;
        s.hurt = t[a + off::InteractFlags] & SpriteBody::IF_HURT;
        s.alt_bank = t[a + off::CombatFlags] & SpriteBody::CF_ALT_ANIM_BANK;
        s.walk_backwards = t[a + off::CombatFlags] & SpriteBody::CF_WALK_BACKWARDS;
        s.render_flags = t[a + off::RenderFlags];
        return s;
    }

    inline void SetBit(uint8_t& byte, uint8_t bit, bool on) { byte = static_cast<uint8_t>(on ? byte | bit : byte & ~bit); }

    inline void WritePose(Table& t, uint32_t a, const SpritePose& pose)
    {
        SetWord(t, a + off::AnimationIndex, static_cast<uint16_t>(pose.animation * 4));
        SetWord(t, a + off::AnimationFrame, static_cast<uint16_t>(pose.frame * 4));
        SetBit(t[a + off::TileSource], TS_HFLIP, pose.hflip);
    }

    // What Update writes
    inline void Write(Table& t, uint32_t a, const sprite_frame::AnimatedSprite& s)
    {
        WritePose(t, a, s.pose);
        t[a + off::AnimPhase] = s.phase;
        SetWord(t, a + off::PrevAction, s.previous);
        SetBit(t[a + off::AnimCtrl], AC_FRAME_DIRTY, s.frame_dirty);
        SetBit(t[a + off::InteractFlags], SpriteBody::IF_NO_DRAW, s.no_draw);
    }

    inline std::string Show(const Table& t, uint32_t a)
    {
        char text[240];
        std::snprintf(text, sizeof(text),
                      "action $%04X prev $%04X flags $%02X ctrl $%02X interact $%02X combat $%02X render $%02X facing $%02X speed $%02X "
                      "phase $%02X index $%X frame $%X flip %d",
                      Word(t, a + off::QueuedAction), Word(t, a + off::PrevAction), t[a + ANIM_FLAGS], t[a + off::AnimCtrl],
                      t[a + off::InteractFlags], t[a + off::CombatFlags], t[a + off::RenderFlags],
                      t[a + off::RotationAndSize] & 0xC0, t[a + off::Speed], t[a + off::AnimPhase], Word(t, a + off::AnimationIndex),
                      Word(t, a + off::AnimationFrame), (t[a + off::TileSource] & TS_HFLIP) != 0);
        return text;
    }
}

#endif // _TESTS_SPRITE_STRUCT_H_
