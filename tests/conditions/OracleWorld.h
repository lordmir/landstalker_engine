// tests/conditions/OracleWorld.h: world::World over the game's RAM as the 68000 oracle holds it
// (m68k/RamState.h): what the engine's condition evaluator (conditions/ConditionEval.h) reads and
// writes when it runs on the same state as a release's own handler, so that the two can be compared
// byte for byte (EngineOracle.cpp). Each field reads what docs/assets_format.md says it is in the
// game's RAM (entity.inc's offsets, ram.inc's addresses): independent of the engine's EngineWorld.
//
// The room's entities are the sprite table's up to its end marker (an X word with bit 15 set: the
// scans' tst.w (a0); bmi), at most 15; a slot up to 14 reads and writes the table whatever the
// marker (the game's fixed-slot handlers do). Declared memory is the one value the game keeps,
// $74's g_TriggerSprite2LastPos (ram.inc:631). available: the features to answer for (the engine's
// mask, to see where the engine stops); a read of another throws world::Unsupported.
//
// Header-only, C++20.
#pragma once

#include "RamWorld.h"
#include "conditions/ConditionEval.h"
#include "m68k/RamState.h"
#include "world/World.h"

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace oracle_world
{
    using cond_oracle::Body;
    using cond_oracle::RamState;
    namespace ram = cond_oracle::ram;
    namespace field = cond_oracle::field;

    class OracleWorld : public world::World
    {
    public:
        OracleWorld(RamState& state_, uint32_t available_ = world::ALL_FEATURES) : state(state_), available(available_) {}

        // trap #0's ids, in order
        std::vector<int> sounds;

        uint32_t Available() const override { return available; }
        int EntityCount() const override
        {
            int count = 0;
            while (count < 15 && !(state.Entity(count).U16(field::X) & 0x8000))
            {
                ++count;
            }
            return count;
        }
        // (EntityCount already stops at the first negative X word: the RAM has no bodies kept after it)
        int ListLength() const override { return EntityCount(); }

        int64_t Read(int body, world::Field f) const override
        {
            using F = world::Field;
            Need(world::GetField(f).needs);
            Body b = BodyOf(body);
            switch (f)
            {
            case F::X: return b.X();
            case F::Y: return b.Y();
            case F::SUB_X: return b.SubX();
            case F::SUB_Y: return b.SubY();
            case F::FINE_X: return b.X() * 16 + b.SubX();
            case F::FINE_Y: return b.Y() * 16 + b.SubY();
            case F::Z: return b.Z();
            case F::Z_LOW: return b.Z() & 0xFF;
            case F::FLOOR: return b.FloorHeight();
            case F::ON_FLOOR: return (b.Z() & 0xFF) == b.FloorHeight() ? 1 : 0;
            case F::FACING: return b.Facing() >> 6;
            case F::ACTION: return b.Action();
            case F::PREVIOUS_ACTION: return b.PrevAction();
            case F::FALL_JUMP_RATE: return b.U16(field::FALL_RATE);
            case F::HURT_TIMER: return state.PlayerHurtTimer();
            case F::SPECIAL_ANIMATION: return state.PlayerAnimation();
            case F::STANDING_ON:
            {
                const uint16_t w = b.Underneath();
                if (w & 0x8000)
                {
                    return world::NOBODY;
                }
                if (w % ram::SPRITE_SIZE != 0 || w / ram::SPRITE_SIZE >= ram::SPRITE_SLOTS)
                {
                    throw ram_world::Unrepresentable("SpriteUnderneath is no sprite's offset");
                }
                return w == 0 ? world::PLAYER : static_cast<int64_t>(w / ram::SPRITE_SIZE) - 1;
            }
            case F::HOSTILE: return b.Hostile() ? 1 : 0;
            case F::INVINCIBLE: return (b.Health() >> 8) == 0xFF ? 1 : 0;
            case F::HEALTH: return b.Health() >> 8;
            case F::PARKED: return b.X() != 0x7F ? world::PARKED_NO : b.Y() == 0x7F ? world::PARKED_XY : world::PARKED_X;
            case F::GRAVITY: return b.Gravity() ? 1 : 0;
            case F::GROUND_TYPE: return b.GroundType() & 0x3F;
            case F::HITBOX_Z_END_LOW: return b.HitBoxZEnd() & 0xFF;
            case F::CHEST_OPENED: return state.ChestOpened(b.ChestIndex()) ? 1 : 0;
            case F::NOT_SOLID: return (b.StateFlags() >> 4) & 1;
            case F::WALK_BACKWARDS: return (b.CombatFlags() >> 1) & 1;
            case F::TYPE: return b.U16(0x3A) & 0x3FF;
            case F::COUNT_: break;
            default: break; // the Lua API's own (LUA_STATE): not the oracle's
            }
            throw std::logic_error("no such field");
        }

        void Write(int body, world::Field f, int64_t value) override
        {
            Body b = BodyOf(body);
            switch (f)
            {
            case world::Field::GRAVITY: b.SetGravity(value != 0); return;
            case world::Field::NOT_SOLID:
                b.SetStateFlags(static_cast<uint8_t>((b.StateFlags() & ~0x10) | (value ? 0x10 : 0)));
                return;
            case world::Field::WALK_BACKWARDS:
                b.SetCombatFlags(static_cast<uint8_t>((b.CombatFlags() & ~0x02) | (value ? 0x02 : 0)));
                return;
            default: break;
            }
            throw std::logic_error("a field that can't be written");
        }

        // HideSprite (enemyaicommon.asm:9-22): StateFlags bit 0, then $7F into X, Y and the high
        // bytes of CentreX, CentreY, HitBoxXStart and HitBoxXEnd
        void Hide(int body) override
        {
            Body b = BodyOf(body);
            b.SetStateFlags(static_cast<uint8_t>(b.StateFlags() | 1));
            for (const uint32_t at : {field::X, field::Y, field::CENTRE_X, field::CENTRE_Y, field::HITBOX_X_START, field::HITBOX_X_END})
            {
                b.SetU8(at, 0x7F);
            }
        }

        uint32_t FlagCount() const override { return ram::FLAG_BYTES * 8; }
        bool Flag(uint32_t id) const override
        {
            Need(world::GAME_STATE);
            return state.Flag(static_cast<int>(id));
        }
        void SetFlag(uint32_t id, bool set) override
        {
            Need(world::GAME_STATE);
            state.SetFlag(static_cast<int>(id), set);
        }
        uint32_t ItemLimit() const override { return 0x40; }
        // GetItemQtyAndMaxQty: the nibble - 1; never carried (nibble 0) counts 0
        int ItemCount(uint16_t item) const override
        {
            Need(world::GAME_STATE);
            const int nibble = state.ItemNibble(item);
            return nibble == 0 ? 0 : nibble - 1;
        }
        bool ItemCarried(uint16_t item) const override
        {
            Need(world::GAME_STATE);
            return state.ItemNibble(item) != 0;
        }
        int64_t Read(world::Story story) const override
        {
            if (story == world::Story::PLAYBACK)
            {
                Need(world::PLAYBACK);
                return state.Playback();
            }
            throw ram_world::Unrepresentable("the oracle's RAM holds no gold, health or room");
        }
        std::optional<int64_t> Value(world::Lifetime lifetime, std::string_view key) const override
        {
            Need(world::MEMORY);
            const uint32_t address = MemoryAddress(lifetime, key);
            return cond::PackCell(state.ram.U8(address), state.ram.U8(address + 1));
        }
        void SetValue(world::Lifetime lifetime, std::string_view key, int64_t value) override
        {
            Need(world::MEMORY);
            const uint32_t address = MemoryAddress(lifetime, key);
            int64_t x = 0, y = 0;
            cond::UnpackCell(value, x, y);
            state.ram.SetU8(address, static_cast<uint8_t>(x));
            state.ram.SetU8(address + 1, static_cast<uint8_t>(y));
        }
        void Sound(uint8_t id) override { sounds.push_back(id); }
        int Random(int) override { throw ram_world::Unrepresentable("no condition draws a random number"); }
        std::string Describe(int body) const override { return body == world::PLAYER ? "player" : "entity " + std::to_string(body); }
        std::size_t Mark() override
        {
            marks.push_back(Saved{state, sounds.size()});
            return marks.size() - 1;
        }
        void RollBack(std::size_t mark) override
        {
            state = marks.at(mark).state;
            sounds.resize(marks.at(mark).sounds);
            marks.resize(mark);
        }

    private:
        struct Saved
        {
            RamState state;
            std::size_t sounds;
        };
        RamState& state;
        uint32_t available;
        std::vector<Saved> marks;

        void Need(uint32_t features) const
        {
            if (features & ~available)
            {
                throw world::Unsupported{features & ~available};
            }
        }
        Body BodyOf(int body) const
        {
            if (body == world::PLAYER)
            {
                return state.Player();
            }
            if (body < 0 || body > 14)
            {
                throw ram_world::Unrepresentable("slot " + std::to_string(body) + " is past the game's sprite table");
            }
            return state.Entity(body);
        }
        // $74's last position: the one declared value the game has (session-long, X then Y bytes)
        static uint32_t MemoryAddress(world::Lifetime lifetime, std::string_view key)
        {
            if (lifetime == world::Lifetime::SESSION && key == cond::MemoryKey(0x74, "last_pos"))
            {
                return ram::TRIGGER_SPRITE2_LAST_POS;
            }
            throw ram_world::Unrepresentable("declared value " + std::string(key) + " has no RAM");
        }
    };
} // namespace oracle_world
