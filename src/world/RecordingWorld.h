#ifndef _WORLD_RECORDING_WORLD_H_
#define _WORLD_RECORDING_WORLD_H_

#include "World.h"

#include <string>
#include <vector>

namespace world
{
    // A World that passes every call on to another and records each read and write as a line of
    // text ("entity(7).x=24", "player.facing=1", "set_flag(0x3F0)"), to find where two worlds that
    // should agree first don't (the scenario harness's diagnosis; ScriptHost::Options::record)
    class RecordingWorld : public World
    {
    public:
        RecordingWorld(World& inner, std::vector<std::string>& record) : inner(inner), record(record) {}

        uint32_t Available() const override { return inner.Available(); }
        int EntityCount() const override { return Note("entity_count", inner.EntityCount()); }
        int64_t Read(int body, Field field) const override
        {
            return Note(Body(body) + "." + std::string(GetField(field).name), inner.Read(body, field));
        }
        void Write(int body, Field field, int64_t value) override
        {
            record.push_back(Body(body) + "." + std::string(GetField(field).name) + ":=" + std::to_string(value));
            inner.Write(body, field, value);
        }
        void Hide(int body) override
        {
            record.push_back(Body(body) + ":hide()");
            inner.Hide(body);
        }
        uint32_t FlagCount() const override { return inner.FlagCount(); }
        bool Flag(uint32_t id) const override { return Note("flag(" + Hex(id) + ")", inner.Flag(id)); }
        void SetFlag(uint32_t id, bool set) override
        {
            record.push_back(std::string(set ? "set_flag(" : "clear_flag(") + Hex(id) + ")");
            inner.SetFlag(id, set);
        }
        uint32_t ItemLimit() const override { return inner.ItemLimit(); }
        int ItemCount(uint16_t item) const override
        {
            return Note("item_count(" + Hex(item) + ")", inner.ItemCount(item));
        }
        bool ItemCarried(uint16_t item) const override
        {
            return Note("item_carried(" + Hex(item) + ")", inner.ItemCarried(item));
        }
        int64_t Read(Story story) const override
        {
            return Note(StoryName(story), inner.Read(story));
        }
        void Write(Story story, int64_t value) override
        {
            record.push_back(std::string(StoryName(story)) + ":=" + std::to_string(value));
            inner.Write(story, value);
        }
        uint32_t ChestCount() const override { return inner.ChestCount(); }
        bool Chest(uint32_t id) const override { return Note("chest(" + Hex(id) + ")", inner.Chest(id)); }
        void SetChest(uint32_t id, bool set) override
        {
            record.push_back("set_chest(" + Hex(id) + "," + (set ? "true" : "false") + ")");
            inner.SetChest(id, set);
        }
        uint32_t RoomCount() const override { return inner.RoomCount(); }
        bool RoomVisited(uint32_t room) const override
        {
            return Note("room_visited(" + Hex(room) + ")", inner.RoomVisited(room));
        }
        void SetRoomVisited(uint32_t room, bool set) override
        {
            record.push_back("set_room_visited(" + Hex(room) + "," + (set ? "true" : "false") + ")");
            inner.SetRoomVisited(room, set);
        }
        void GiveItem(uint16_t item) override
        {
            record.push_back("give_item(" + Hex(item) + ")");
            inner.GiveItem(item);
        }
        bool TakeItem(uint16_t item) override { return Note("take_item(" + Hex(item) + ")", inner.TakeItem(item)); }
        std::optional<uint16_t> Equipped(int slot) const override
        {
            const auto item = inner.Equipped(slot);
            record.push_back("equipped(" + std::to_string(slot) + ")=" + (item ? Hex(*item) : std::string("nil")));
            return item;
        }
        std::string TypeName(int type) const override { return inner.TypeName(type); }
        bool Spawning() const override { return inner.Spawning(); }
        void WriteSpawn(int body, SpawnField field, int64_t value) override
        {
            static const char* const names[] = {"x", "y", "z", "hidden", "parked", "behaviour_word", "end_list"};
            record.push_back(Body(body) + "." + names[static_cast<std::size_t>(field)] + ":=" + std::to_string(value));
            inner.WriteSpawn(body, field, value);
        }
        void Retype(int body, const SpawnRetype& retype) override
        {
            record.push_back(Body(body) + ":retype(" + std::to_string(retype.type) + "," + std::to_string(retype.graphic) + "," +
                             std::to_string(retype.palette) + "," + std::to_string(retype.height) + "," +
                             std::to_string(retype.rotation_and_size) + ")");
            inner.Retype(body, retype);
        }
        std::optional<int64_t> Value(Lifetime lifetime, std::string_view key) const override
        {
            const auto value = inner.Value(lifetime, key);
            record.push_back(std::string(key) + "=" + (value ? std::to_string(*value) : std::string("(initial)")));
            return value;
        }
        void SetValue(Lifetime lifetime, std::string_view key, int64_t value) override
        {
            record.push_back(std::string(key) + ":=" + std::to_string(value));
            inner.SetValue(lifetime, key, value);
        }
        void Sound(uint8_t id) override
        {
            record.push_back("sound(" + Hex(id) + ")");
            inner.Sound(id);
        }
        int Random(int range) override { return Note("random(" + std::to_string(range) + ")", inner.Random(range)); }
        std::string Describe(int body) const override { return inner.Describe(body); }
        std::size_t Mark() override { return inner.Mark(); }
        void RollBack(std::size_t mark) override
        {
            record.push_back("rollback");
            inner.RollBack(mark);
        }

    private:
        static const char* StoryName(Story story)
        {
            static const char* const names[] = {"game.gold",   "game.health",      "game.max_health",
                                                "game.room",   "game.playback",    "game.status",
                                                "game.frames", "game.sword_charge", "game.room_serial",
                                                "game.original_room", "game.music"};
            const auto index = static_cast<std::size_t>(story);
            return index < sizeof names / sizeof names[0] ? names[index] : "game.?";
        }
        static std::string Body(int body)
        {
            return body == PLAYER ? std::string("player") : "entity(" + std::to_string(body) + ")";
        }
        static std::string Hex(uint32_t value)
        {
            static const char digits[] = "0123456789ABCDEF";
            std::string text;
            do
            {
                text.insert(text.begin(), digits[value & 15]);
                value >>= 4;
            } while (value);
            return "0x" + text;
        }
        template <class T> T Note(const std::string& what, T value) const
        {
            record.push_back(what + "=" + std::to_string(static_cast<int64_t>(value)));
            return value;
        }

        World& inner;
        std::vector<std::string>& record;
    };
}

#endif // _WORLD_RECORDING_WORLD_H_
