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
        int ListLength() const override { return Note("list_length", inner.ListLength()); }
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
        void SetItemCount(uint16_t item, int count) override
        {
            record.push_back("set_item_count(" + Hex(item) + "," + std::to_string(count) + ")");
            inner.SetItemCount(item, count);
        }
        std::optional<uint16_t> Equipped(int slot) const override
        {
            const auto item = inner.Equipped(slot);
            record.push_back("equipped(" + std::to_string(slot) + ")=" + (item ? Hex(*item) : std::string("nil")));
            return item;
        }
        void QueueHit(uint16_t strength, std::optional<uint8_t> direction) override
        {
            static const char* const ways[] = {"NE", "SE", "SW", "NW"};
            record.push_back("player.queue_hit(" + Hex(strength) + (direction ? std::string(", ") + ways[*direction & 3] : "") + ")");
            inner.QueueHit(strength, direction);
        }
        void Faint() override
        {
            record.push_back("player.faint()");
            inner.Faint();
        }
        bool Inflict(uint8_t bit) override
        {
            const bool applied = inner.Inflict(bit);
            record.push_back("game.inflict(" + std::to_string(bit) + ")=" + (applied ? "true" : "false"));
            return applied;
        }
        bool PlayerInRange(int body, uint16_t x, uint16_t y, uint16_t ahead, uint16_t behind, uint16_t side) const override
        {
            return Note("player_in_range(" + std::to_string(body) + ", " + Hex(x) + ", " + Hex(y) + ", " + Hex(ahead) + ", " +
                            Hex(behind) + ", " + Hex(side) + ")",
                        inner.PlayerInRange(body, x, y, ahead, behind, side));
        }
        bool TryHitPlayer(int body, uint16_t reach, uint16_t behind, uint16_t side) override
        {
            return Note("try_hit_player(" + std::to_string(body) + ", " + Hex(reach) + ", " + Hex(behind) + ", " + Hex(side) + ")",
                        inner.TryHitPlayer(body, reach, behind, side));
        }
        void LoadBehaviour(int body, uint16_t index) override
        {
            inner.LoadBehaviour(body, index);
            record.push_back("load_behaviour(" + std::to_string(body) + ", " + Hex(index) + ")");
        }
        void OnTick(int body) override
        {
            inner.OnTick(body);
            record.push_back("on_tick(" + std::to_string(body) + ")");
        }
        bool OnTickHeld(int body) override
        {
            const bool held = inner.OnTickHeld(body);
            record.push_back("on_tick(" + std::to_string(body) + ")" + (held ? " held" : ""));
            return held;
        }
        // (API 13, CB9)
        bool PositionValid(int body) const override
        {
            return Note("position_valid(" + std::to_string(body) + ")", inner.PositionValid(body));
        }
        void MoveOffscreen(int body) override
        {
            inner.MoveOffscreen(body);
            record.push_back("move_offscreen(" + std::to_string(body) + ")");
        }
        uint16_t RemoveHealth(uint16_t amount) override
        {
            const uint16_t left = inner.RemoveHealth(amount);
            record.push_back("remove_health(" + Hex(amount) + ")=" + Hex(left));
            return left;
        }
        // (API 13, CB10) The casters' kit
        bool SpawnProjectile(int body, uint8_t kind, uint16_t strength) override
        {
            return Note("spawn_projectile(" + std::to_string(body) + ", " + Hex(kind) + ", " + Hex(strength) + ")",
                        inner.SpawnProjectile(body, kind, strength));
        }
        bool TeleportBesidePlayer(int body, uint16_t z) override
        {
            return Note("teleport_beside_player(" + std::to_string(body) + ", " + Hex(z) + ")", inner.TeleportBesidePlayer(body, z));
        }
        void SetPosition(int body, uint16_t x, uint16_t y) override
        {
            inner.SetPosition(body, x, y);
            record.push_back("set_position(" + std::to_string(body) + ", " + Hex(x) + ", " + Hex(y) + ")");
        }
        void CalcHitbox(int body) override
        {
            inner.CalcHitbox(body);
            record.push_back("calc_hitbox(" + std::to_string(body) + ")");
        }
        void SetFacingBits(int body, uint8_t facing) override
        {
            inner.SetFacingBits(body, facing);
            record.push_back("set_facing(" + std::to_string(body) + ", " + Hex(facing) + ")");
        }
        void LoadSwordEffect(uint16_t item, uint8_t variant) override
        {
            inner.LoadSwordEffect(item, variant);
            record.push_back("load_sword_effect(" + Hex(item) + ", " + Hex(variant) + ")");
        }
        void LoadProjectilePalette(uint8_t entry) override
        {
            inner.LoadProjectilePalette(entry);
            record.push_back("load_projectile_palette(" + Hex(entry) + ")");
        }
        // (API 14, CB12)
        void RotationPose(int body, uint8_t way) override
        {
            inner.RotationPose(body, way);
            record.push_back("rotation_pose(" + std::to_string(body) + ", " + std::to_string(way) + ")");
        }
        int SpawnSprite(int body, const SpriteSpawn& spawn) override
        {
            return Note("spawn_sprite(" + std::to_string(body) + ", " + Hex(spawn.type) + ", " + Hex(spawn.fine_x) + ", " +
                            Hex(spawn.fine_y) + ", " + std::to_string(spawn.facing) + ", " + Hex(spawn.strength) + ", " +
                            Hex(spawn.z) + ", " + Hex(spawn.tiles) + ", " + Hex(spawn.behaviour) + ", " + Hex(spawn.speed) +
                            (spawn.gravity ? "" : ", no gravity") + ")",
                        inner.SpawnSprite(body, spawn));
        }
        int LastSpawned() const override { return Note("last_spawned", inner.LastSpawned()); }
        void ScreenShake() override
        {
            inner.ScreenShake();
            record.push_back("screen_shake()");
        }
        void EnemyPlayInput(int body, uint32_t sequence) override
        {
            inner.EnemyPlayInput(body, sequence);
            record.push_back("play_input(" + std::to_string(body) + ", " + Hex(sequence) + ")");
        }
        void TileSwap(uint16_t trigger) override
        {
            inner.TileSwap(trigger);
            record.push_back("tile_swap(" + Hex(trigger) + ")");
        }
        void WriteCram(uint8_t entry, uint16_t colour) override
        {
            inner.WriteCram(entry, colour);
            record.push_back("write_cram(" + Hex(entry) + ", " + Hex(colour) + ")");
        }
        void LoadPal3Low() override
        {
            inner.LoadPal3Low();
            record.push_back("load_pal3_low()");
        }
        // (API 16)
        void SwapAppearance(int a, int b) override
        {
            inner.SwapAppearance(a, b);
            record.push_back("swap_appearance(" + std::to_string(a) + ", " + std::to_string(b) + ")");
        }
        // The playback (API 9) and Friday (API 6), read and run as the inner world has them
        PlaybackView ReadPlayback() const override
        {
            const PlaybackView view = inner.ReadPlayback();
            record.push_back("playback=" + Hex(view.offset) + "," + std::to_string(view.sequence) + "," + std::to_string(view.step) +
                             "," + view.owner);
            return view;
        }
        std::vector<std::vector<PlaybackStep>> PlaybackSequences() const override { return inner.PlaybackSequences(); }
        void PlayInput(uint32_t sequence) override
        {
            inner.PlayInput(sequence);
            record.push_back("play_input(" + Hex(sequence) + ")");
        }
        void LockPlayerInput() override
        {
            inner.LockPlayerInput();
            record.push_back("lock_player_input()");
        }
        FridayView ReadFriday() const override
        {
            const FridayView view = inner.ReadFriday();
            record.push_back("friday=" + view.state + "," + std::to_string(view.framecount));
            return view;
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
                                                "game.original_room", "game.music", "game.defence"};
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
