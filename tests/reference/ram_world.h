#ifndef _TESTS_REFERENCE_RAM_WORLD_H_
#define _TESTS_REFERENCE_RAM_WORLD_H_

// world::World over the game's RAM as the reference model holds it: what a Lua condition reads and
// writes when the model runs it (scenario_test's model side), independent of the engine's
// EngineWorld (src/EngineWorld.h). The sprite table is the game's (16 x $80 bytes from Player_X,
// entity.inc's offsets as game_model.h names them); the flags are g_Flags' bytes ($FF1000,
// ram.inc:482); the rest of the story (ram_story.h: g_Inventory's nibbles, gold, health, the
// declared values by lifetime) as the engine's new game had it; g_RNG; and the model's log, where a
// sound is "Sound:<id>" as the model's PlaySound logs it (behav_model.h:1075). Mark and RollBack
// copy and restore all of it.

#include "game_model.h"
#include "ram_story.h"
#include "world/World.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace reference
{
    class RamWorld : public world::World
    {
    public:
        // sprites: the sprite table (Player_X on); count: the room's sprites (the player not counted);
        // flags: from g_Flags; available: the engine's mask, so both sides stop UNSUPPORTED alike
        RamWorld(std::span<uint8_t> sprites, int count, std::span<uint8_t> flags, Story& story, uint16_t& rng,
                 std::vector<std::string>& log, uint32_t available)
            : sprites(sprites), count(count), flags(flags), story(story), rng(rng), log(log), available(available)
        {
        }

        uint32_t Available() const override { return available; }
        int EntityCount() const override { return count; }
        // The slots before the first whose X byte is negative (a run-time end: UnlockDoor's $FFFF,
        // Ram::Terminate), at most count
        int ListLength() const override
        {
            for (int k = 0; k < count; ++k)
            {
                if (sprites[Address(k)] & 0x80)
                {
                    return k;
                }
            }
            return count;
        }

        int64_t Read(int body, world::Field field) const override
        {
            if (field == world::Field::CHEST_OPENED)
            {
                // Its ChestIndex byte (AIState's, $37) against g_ChestOpenFlags; a slot past the
                // room's entities, a cleared slot's: chest 0's
                if (!(available & world::CHEST_INDEX))
                {
                    throw world::Unsupported{world::CHEST_INDEX};
                }
                const uint8_t index = body >= 0 && body >= count ? 0 : sprites[Address(body) + lsgm::off::AIState];
                const std::size_t at = index >> 3;
                return at < story.chests.size() ? (story.chests[at] >> (index & 7)) & 1 : 0;
            }
            if (body >= 0 && body >= count)
            {
                // World::Read: a slot past the room's entities reads as a cleared slot (zeros,
                // standing on nothing), as the engine's EngineWorld::Read gives
                std::array<uint8_t, lsgm::SPRITE_SIZE> cleared{};
                cleared[lsgm::off::SpriteUnderneath] = cleared[lsgm::off::SpriteUnderneath + 1] = 0xFF;
                return ReadSprite(cleared.data(), field);
            }
            return ReadSprite(&sprites[Address(body)], field);
        }

        // A field of the sprite at s ($80 bytes, entity.inc's offsets)
        static int64_t ReadSprite(const uint8_t* s, world::Field field)
        {
            using world::Field;
            namespace off = lsgm::off;
            const auto b = [s](uint32_t at) -> uint8_t { return s[at]; };
            const auto w = [s](uint32_t at) -> uint16_t { return static_cast<uint16_t>(s[at] << 8 | s[at + 1]); };
            switch (field)
            {
            case Field::X: return b(off::X);
            case Field::Y: return b(off::Y);
            case Field::SUB_X: return b(off::SubX);
            case Field::SUB_Y: return b(off::SubY);
            case Field::FINE_X: return b(off::X) * 16 + b(off::SubX);
            case Field::FINE_Y: return b(off::Y) * 16 + b(off::SubY);
            case Field::Z: return w(off::Z);
            case Field::Z_LOW: return b(off::Z + 1);
            case Field::FLOOR: return b(off::FloorHeight);
            case Field::ON_FLOOR: return b(off::Z + 1) == b(off::FloorHeight) ? 1 : 0;
            case Field::FACING: return b(off::RotationAndSize) >> 6;
            case Field::ACTION: return w(off::QueuedAction);
            case Field::PREVIOUS_ACTION: return w(off::PrevAction);
            case Field::FALL_JUMP_RATE: return w(off::FallRate);
            case Field::STANDING_ON:
            {
                const uint16_t under = w(off::SpriteUnderneath);
                if (under & 0x8000)
                {
                    return world::NOBODY;
                }
                const int index = under / lsgm::SPRITE_SIZE;
                return index == 0 ? world::PLAYER : index - 1;
            }
            case Field::HOSTILE: return (b(off::InteractFlags) & 0x80) ? 1 : 0;
            case Field::PARKED:
                return w(off::X) == 0x7F7F ? world::PARKED_XY : b(off::X) == 0x7F ? world::PARKED_X : world::PARKED_NO;
            case Field::GRAVITY: return (b(off::FallRate) & 0x80) ? 0 : 1;
            case Field::GROUND_TYPE: return b(off::GroundType) & 0x3F;
            case Field::HITBOX_Z_END_LOW: return b(off::HitBoxZEnd + 1);
            case Field::NOT_SOLID: return (b(off::StateFlags) & 0x10) ? 1 : 0;
            case Field::WALK_BACKWARDS: return (b(off::CombatFlags) & 0x02) ? 1 : 0;
            case Field::TYPE: return w(off::Dialogue) & 0x03FF;
            // (API 10) The enemy AI's fields
            case Field::AI_STATE: return b(off::AIState);
            case Field::AI_COUNTER: return b(off::AICounter);
            case Field::ANIM_PHASE: return b(off::AnimPhase);
            case Field::HURT: return (b(off::InteractFlags) & 0x02) ? 1 : 0;
            case Field::CENTRE_X: return w(off::CentreX);
            case Field::CENTRE_Y: return w(off::CentreY);
            // (API 11) BehavParam, and CombatFlags' CF_INVINCIBLE
            case Field::BEHAVIOUR_PARAM: return b(off::BehavParam);
            case Field::INVULNERABLE: return (b(off::CombatFlags) & 0x01) ? 1 : 0;
            // (CB7) CurrentHealth's high byte, $FF invincible (the condition handlers' cmpi.b #$FF)
            case Field::INVINCIBLE: return b(off::CurrentHealth) == 0xFF ? 1 : 0;
            case Field::HEALTH: return b(off::CurrentHealth);
            // (API 13, CB9) HitBoxZEnd, CombatFlags' CF_ALT_ANIM_BANK
            case Field::Z_END: return w(off::HitBoxZEnd);
            case Field::ALT_ANIM_BANK: return (b(off::CombatFlags) & 0x40) ? 1 : 0;
            // (API 14, CB12A) FallRate's byte, RenderFlags' RF_LAYOUT_DIRTY (bit 7)
            case Field::FALL_RATE: return b(off::FallRate);
            case Field::LAYOUT_DIRTY: return (b(off::RenderFlags) & 0x80) ? 1 : 0;
            default: break;
            }
            throw world::Unsupported{world::GetField(field).needs};
        }

        void Write(int body, world::Field field, int64_t value) override
        {
            if (body >= 0 && body >= count)
            {
                return; // World::Write: past the room's entities, nothing changes
            }
            namespace off = lsgm::off;
            const uint32_t a = Address(body);
            const auto bit = [&](uint32_t at, uint8_t mask, bool set) {
                sprites[at] = set ? static_cast<uint8_t>(sprites[at] | mask) : static_cast<uint8_t>(sprites[at] & ~mask);
            };
            switch (field)
            {
            case world::Field::GRAVITY: bit(a + off::FallRate, 0x80, value == 0); return; // FALLR_NO_GRAVITY
            case world::Field::NOT_SOLID: bit(a + off::StateFlags, 0x10, value != 0); return;
            case world::Field::WALK_BACKWARDS: bit(a + off::CombatFlags, 0x02, value != 0); return;
            default: break;
            }
            throw std::invalid_argument(std::string(world::GetField(field).name) + " can't be written");
        }

        void Hide(int body) override
        {
            if (body == world::PLAYER)
            {
                throw std::invalid_argument("the player can't be hidden");
            }
            if (body >= count)
            {
                return; // World::Hide: likewise
            }
            // HideSprite (enemyaicommon.asm:20-22): through a copy of the RAM the model's routine takes
            lsgm::Ram ram;
            std::copy(sprites.begin(), sprites.begin() + static_cast<std::ptrdiff_t>(ram.spr.size()), ram.spr.begin());
            lsgm::HideSprite(ram, Address(body));
            std::copy(ram.spr.begin(), ram.spr.end(), sprites.begin());
        }

        uint32_t FlagCount() const override { return story.flag_count; }
        bool Flag(uint32_t id) const override { return (flags[id >> 3] >> (id & 7)) & 1; }
        void SetFlag(uint32_t id, bool set) override
        {
            const uint8_t mask = static_cast<uint8_t>(1u << (id & 7));
            flags[id >> 3] = set ? static_cast<uint8_t>(flags[id >> 3] | mask) : static_cast<uint8_t>(flags[id >> 3] & ~mask);
        }
        uint32_t ItemLimit() const override { return story.item_count; }
        int ItemCount(uint16_t item) const override { return std::max(Stored(item) - 1, 0); }
        bool ItemCarried(uint16_t item) const override { return Stored(item) > 0; }
        int64_t Read(world::Story which) const override
        {
            switch (which)
            {
            case world::Story::GOLD: return story.gold;
            case world::Story::HEALTH: return story.health;
            case world::Story::MAX_HEALTH: return story.max_health;
            case world::Story::PLAYBACK:
                if (!(available & world::PLAYBACK))
                {
                    throw world::Unsupported{world::PLAYBACK};
                }
                return story.playback;
            case world::Story::ROOM: return story.room;
            default: break;
            }
            throw world::Unsupported{world::LUA_STATE};
        }
        std::optional<int64_t> Value(world::Lifetime lifetime, std::string_view key) const override
        {
            const auto& values = story.values[static_cast<int>(lifetime)];
            const auto found = values.find(key);
            return found == values.end() ? std::nullopt : std::optional<int64_t>(found->second);
        }
        void SetValue(world::Lifetime lifetime, std::string_view key, int64_t value) override
        {
            story.values[static_cast<int>(lifetime)].insert_or_assign(std::string(key), value);
        }
        void Sound(uint8_t id) override { log.push_back("Sound:" + std::to_string(id)); }
        // GenerateRandomNumber (systemutil.asm:171-179): the swapped result's low word
        int Random(int range) override
        {
            rng = static_cast<uint16_t>(rng * 13u + 7u);
            return static_cast<int>((uint32_t{rng} * static_cast<uint16_t>(range)) >> 16);
        }
        std::string Describe(int body) const override
        {
            return body == world::PLAYER ? "player" : "Entity " + std::to_string(body) + " (type " + std::to_string(Read(body, world::Field::TYPE)) + ")";
        }
        std::size_t Mark() override
        {
            marks.push_back(Saved{std::vector<uint8_t>(sprites.begin(), sprites.end()), std::vector<uint8_t>(flags.begin(), flags.end()),
                                  story, rng, log.size()});
            return marks.size() - 1;
        }
        void RollBack(std::size_t mark) override
        {
            const Saved& saved = marks.at(mark);
            std::copy(saved.sprites.begin(), saved.sprites.end(), sprites.begin());
            std::copy(saved.flags.begin(), saved.flags.end(), flags.begin());
            story = saved.story;
            rng = saved.rng;
            log.resize(saved.log_size);
            marks.resize(mark);
        }

    private:
        struct Saved
        {
            std::vector<uint8_t> sprites, flags;
            Story story;
            uint16_t rng;
            std::size_t log_size;
        };

        uint32_t Address(int body) const
        {
            if (body == world::PLAYER)
            {
                return lsgm::kPlayer;
            }
            if (body < 0 || body >= count)
            {
                throw std::out_of_range("no body " + std::to_string(body) + " in the room's " + std::to_string(count));
            }
            return static_cast<uint32_t>(body + 1) * lsgm::SPRITE_SIZE;
        }
        uint8_t b(uint32_t a) const { return sprites[a]; }
        uint16_t w(uint32_t a) const { return static_cast<uint16_t>(sprites[a] << 8 | sprites[a + 1]); }
        int Stored(uint16_t item) const
        {
            if (item >= story.item_count)
            {
                throw std::out_of_range("no item " + std::to_string(item));
            }
            const std::size_t at = item / 2u;
            const uint8_t byte = at < story.inventory.size() ? story.inventory[at] : 0;
            return (item & 1) ? byte >> 4 : byte & 0x0F;
        }

        std::span<uint8_t> sprites;
        int count;
        std::span<uint8_t> flags;
        Story& story;
        uint16_t& rng;
        std::vector<std::string>& log;
        uint32_t available;
        std::vector<Saved> marks;
    };
}

#endif // _TESTS_REFERENCE_RAM_WORLD_H_
