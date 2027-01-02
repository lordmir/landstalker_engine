#ifndef _TESTS_LUA_FAKE_WORLD_H_
#define _TESTS_LUA_FAKE_WORLD_H_

// A world::World over plain values, for the Lua host's tests (LuaHost.cpp): every field of every
// body settable, every call counted, Mark and RollBack by whole copies

#include "world/World.h"

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace fake
{
    struct State
    {
        // [0] the player, [k + 1] entity k
        std::vector<std::array<int64_t, static_cast<std::size_t>(world::Field::COUNT_)>> bodies;
        std::vector<bool> hidden;
        std::vector<bool> flags;
        std::vector<int> items; // -1 never carried
        std::array<int64_t, 14> story{};
        std::map<std::string, int64_t, std::less<>> values[3];
        std::vector<uint8_t> sounds;
        uint16_t rng = 0;
        // API 2 (LUA_STATE)
        std::vector<bool> chests = std::vector<bool>(0x100);
        std::vector<bool> rooms = std::vector<bool>(0x400);
        std::array<std::optional<uint16_t>, 4> equipped{};
        // API 7 (PLAYER_STATUS): the hits queued, strength and direction (-1 a contact)
        std::vector<std::pair<uint16_t, int>> hits;
        // API 8: the faints (player.faint)
        int faints = 0;
        // API 9: the ailments inflicted (game.inflict), and whether a ring wards them off
        std::vector<int> inflicts;
        bool warded = false;
        // API 16: the appearances swapped (cutscene.swap_appearance)
        std::vector<std::pair<int, int>> swaps;
        bool operator==(const State&) const = default;
    };

    class FakeWorld : public world::World
    {
    public:
        explicit FakeWorld(int entities = 3, uint32_t available = world::GAME_STATE | world::MEMORY)
            : available(available)
        {
            state.bodies.resize(static_cast<std::size_t>(entities) + 1);
            state.hidden.resize(static_cast<std::size_t>(entities) + 1);
            state.flags.resize(0x400);
            state.items.assign(0x40, -1);
            for (int k = 0; k < entities; ++k)
            {
                Set(k, world::Field::X, 10 + k);
                Set(k, world::Field::TYPE, 22);
            }
        }

        void Set(int body, world::Field field, int64_t value)
        {
            state.bodies.at(Index(body))[static_cast<std::size_t>(field)] = value;
        }
        int64_t Get(int body, world::Field field) const
        {
            return state.bodies.at(Index(body))[static_cast<std::size_t>(field)];
        }

        uint32_t Available() const override { return available; }
        int EntityCount() const override { return static_cast<int>(state.bodies.size()) - 1; }
        // The list's run-time end (UnlockDoor's $FFFF): the entity it is at, or none (the whole room)
        std::optional<int> list_end;
        int ListLength() const override { return list_end ? std::min(*list_end, EntityCount()) : EntityCount(); }
        int64_t Read(int body, world::Field field) const override
        {
            ++reads;
            if (body >= EntityCount())
            {
                return field == world::Field::STANDING_ON ? world::NOBODY : 0;
            }
            return Get(body, field);
        }
        void Write(int body, world::Field field, int64_t value) override { Set(body, field, value); }
        void Hide(int body) override
        {
            state.hidden.at(Index(body)) = true;
            Set(body, world::Field::PARKED, world::PARKED_XY);
        }
        uint32_t FlagCount() const override { return static_cast<uint32_t>(state.flags.size()); }
        bool Flag(uint32_t id) const override
        {
            if (id == throw_on_flag)
            {
                throw std::out_of_range("flag " + std::to_string(id) + " (the test's)");
            }
            return state.flags.at(id);
        }
        void SetFlag(uint32_t id, bool set) override { state.flags.at(id) = set; }
        uint32_t ItemLimit() const override { return static_cast<uint32_t>(state.items.size()); }
        int ItemCount(uint16_t item) const override { return std::max(state.items.at(item), 0); }
        bool ItemCarried(uint16_t item) const override { return state.items.at(item) >= 0; }
        int64_t Read(world::Story story) const override { return state.story.at(static_cast<std::size_t>(story)); }
        std::optional<int64_t> Value(world::Lifetime lifetime, std::string_view key) const override
        {
            const auto& values = state.values[static_cast<int>(lifetime)];
            const auto found = values.find(key);
            return found == values.end() ? std::nullopt : std::optional<int64_t>(found->second);
        }
        void SetValue(world::Lifetime lifetime, std::string_view key, int64_t value) override
        {
            state.values[static_cast<int>(lifetime)][std::string(key)] = value;
        }
        void Sound(uint8_t id) override
        {
            ++sound_calls;
            state.sounds.push_back(id);
        }
        int Random(int range) override
        {
            state.rng = static_cast<uint16_t>(state.rng * 13u + 7u);
            return static_cast<int>((static_cast<uint32_t>(state.rng) * static_cast<uint16_t>(range)) >> 16);
        }
        std::string Describe(int body) const override
        {
            return body == world::PLAYER ? std::string("player") : "Entity " + std::to_string(body) + " (Crate)";
        }
        void Write(world::Story story, int64_t value) override
        {
            Need(world::LUA_STATE);
            state.story.at(static_cast<std::size_t>(story)) = value;
        }
        uint32_t ChestCount() const override { return static_cast<uint32_t>(state.chests.size()); }
        bool Chest(uint32_t id) const override { return state.chests.at(id); }
        void SetChest(uint32_t id, bool set) override { state.chests.at(id) = set; }
        uint32_t RoomCount() const override { return static_cast<uint32_t>(state.rooms.size()); }
        bool RoomVisited(uint32_t room) const override { return state.rooms.at(room); }
        void SetRoomVisited(uint32_t room, bool set) override { state.rooms.at(room) = set; }
        void GiveItem(uint16_t item) override
        {
            Need(world::LUA_STATE);
            state.items.at(item) = std::max(state.items.at(item), 0) + 1;
        }
        bool TakeItem(uint16_t item) override
        {
            Need(world::LUA_STATE);
            if (state.items.at(item) <= 0)
            {
                return false;
            }
            --state.items.at(item);
            return true;
        }
        std::optional<uint16_t> Equipped(int slot) const override { return state.equipped.at(static_cast<std::size_t>(slot)); }
        void QueueHit(uint16_t strength, std::optional<uint8_t> direction) override
        {
            Need(world::PLAYER_STATUS);
            state.hits.emplace_back(strength, direction ? int{*direction} : -1);
        }
        void Faint() override
        {
            Need(world::PLAYER_STATUS);
            ++state.faints;
        }
        bool Inflict(uint8_t bit) override
        {
            Need(world::PLAYER_STATUS);
            if (state.warded)
            {
                return false;
            }
            state.inflicts.push_back(bit);
            state.story[static_cast<std::size_t>(world::Story::STATUS)] |= int64_t{1} << bit;
            return true;
        }
        void SwapAppearance(int a, int b) override
        {
            Need(world::LUA_STATE);
            state.swaps.emplace_back(a, b);
        }
        std::string TypeName(int type) const override { return type == 22 ? "Crate" : std::string(); }
        FridayView ReadFriday() const override
        {
            if (!friday)
            {
                return World::ReadFriday();
            }
            return *friday;
        }
        std::size_t Mark() override
        {
            marks.push_back(state);
            return marks.size() - 1;
        }
        void RollBack(std::size_t mark) override
        {
            ++rollbacks;
            state = marks.at(mark);
            marks.resize(mark);
        }

        State state;
        std::optional<FridayView> friday; // API 6: none, the base's refusal
        uint32_t available;
        uint32_t throw_on_flag = 0xFFFFFFFF;
        mutable int reads = 0;
        int sound_calls = 0; // never rolled back
        int rollbacks = 0;
        std::vector<State> marks;

    private:
        void Need(uint32_t feature) const
        {
            if (!(available & feature))
            {
                throw world::Unsupported{feature};
            }
        }
        static std::size_t Index(int body) { return body == world::PLAYER ? 0 : static_cast<std::size_t>(body) + 1; }
    };
}

#endif // _TESTS_LUA_FAKE_WORLD_H_
