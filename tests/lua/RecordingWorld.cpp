// recording_world_test (EB fix-up): world::RecordingWorld, the harness's diagnosis around a script
// call (ScriptHost::Options::record), passes every call a world can take on to the world inside it
// and records it. A World's optional calls throw Unsupported (or NotSpawning) unless overridden:
// one the recorder lacks would throw under it while the inner world has it, so a script runs
// differently recorded. Each optional call is made through a recorder over a probe world that
// counts them. Needs no ROM or archive.

#include "../collision/Check.h"

#include "world/RecordingWorld.h"

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace
{
    // Every call a World has, each counted (its name)
    struct Probe : world::World
    {
        mutable std::vector<std::string> calls;
        void Call(const char* name) const { calls.emplace_back(name); }

        uint32_t Available() const override { return ~0u; }
        int EntityCount() const override { return 4; }
        int ListLength() const override { return 4; }
        int64_t Read(int, world::Field) const override { return 0; }
        void Write(int, world::Field, int64_t) override {}
        void Hide(int) override {}
        uint32_t FlagCount() const override { return 8; }
        bool Flag(uint32_t) const override { return false; }
        void SetFlag(uint32_t, bool) override {}
        uint32_t ItemLimit() const override { return 64; }
        int ItemCount(uint16_t) const override { return 0; }
        bool ItemCarried(uint16_t) const override { return false; }
        int64_t Read(world::Story) const override { return 0; }
        std::optional<int64_t> Value(world::Lifetime, std::string_view) const override { return {}; }
        void SetValue(world::Lifetime, std::string_view, int64_t) override {}
        void Sound(uint8_t) override {}
        int Random(int) override { return 0; }
        std::string Describe(int) const override { return {}; }
        std::size_t Mark() override { return 0; }
        void RollBack(std::size_t) override {}

        void Write(world::Story, int64_t) override { Call("Write(Story)"); }
        uint32_t ChestCount() const override { return Call("ChestCount"), 1; }
        bool Chest(uint32_t) const override { return Call("Chest"), false; }
        void SetChest(uint32_t, bool) override { Call("SetChest"); }
        uint32_t RoomCount() const override { return Call("RoomCount"), 1; }
        bool RoomVisited(uint32_t) const override { return Call("RoomVisited"), false; }
        void SetRoomVisited(uint32_t, bool) override { Call("SetRoomVisited"); }
        void GiveItem(uint16_t) override { Call("GiveItem"); }
        bool TakeItem(uint16_t) override { return Call("TakeItem"), false; }
        void SetItemCount(uint16_t, int) override { Call("SetItemCount"); }
        std::optional<uint16_t> Equipped(int) const override { return Call("Equipped"), std::nullopt; }
        bool Spawning() const override { return Call("Spawning"), true; }
        void WriteSpawn(int, world::SpawnField, int64_t) override { Call("WriteSpawn"); }
        void Retype(int, const world::SpawnRetype&) override { Call("Retype"); }
        PlaybackView ReadPlayback() const override { return Call("ReadPlayback"), PlaybackView{}; }
        std::vector<std::vector<PlaybackStep>> PlaybackSequences() const override
        {
            Call("PlaybackSequences");
            return {};
        }
        void PlayInput(uint32_t) override { Call("PlayInput"); }
        void LockPlayerInput() override { Call("LockPlayerInput"); }
        void QueueHit(uint16_t, std::optional<uint8_t>) override { Call("QueueHit"); }
        void Faint() override { Call("Faint"); }
        bool Inflict(uint8_t) override { return Call("Inflict"), false; }
        bool PlayerInRange(int, uint16_t, uint16_t, uint16_t, uint16_t, uint16_t) const override { return Call("PlayerInRange"), false; }
        bool TryHitPlayer(int, uint16_t, uint16_t, uint16_t) override { return Call("TryHitPlayer"), false; }
        void LoadBehaviour(int, uint16_t) override { Call("LoadBehaviour"); }
        void OnTick(int) override { Call("OnTick"); }
        bool OnTickHeld(int) override { return Call("OnTickHeld"), true; }
        bool PositionValid(int) const override { return Call("PositionValid"), true; }
        void MoveOffscreen(int) override { Call("MoveOffscreen"); }
        uint16_t RemoveHealth(uint16_t) override { return Call("RemoveHealth"), 0; }
        bool SpawnProjectile(int, uint8_t, uint16_t) override { return Call("SpawnProjectile"), true; }
        bool TeleportBesidePlayer(int, uint16_t) override { return Call("TeleportBesidePlayer"), true; }
        void SetPosition(int, uint16_t, uint16_t) override { Call("SetPosition"); }
        void CalcHitbox(int) override { Call("CalcHitbox"); }
        void SetFacingBits(int, uint8_t) override { Call("SetFacingBits"); }
        void LoadSwordEffect(uint16_t, uint8_t) override { Call("LoadSwordEffect"); }
        void LoadProjectilePalette(uint8_t) override { Call("LoadProjectilePalette"); }
        void RotationPose(int, uint8_t) override { Call("RotationPose"); }
        int SpawnSprite(int, const SpriteSpawn&) override { return Call("SpawnSprite"), 2; }
        int LastSpawned() const override { return Call("LastSpawned"), 2; }
        void ScreenShake() override { Call("ScreenShake"); }
        void EnemyPlayInput(int, uint32_t) override { Call("EnemyPlayInput"); }
        void TileSwap(uint16_t) override { Call("TileSwap"); }
        void WriteCram(uint8_t, uint16_t) override { Call("WriteCram"); }
        void LoadPal3Low() override { Call("LoadPal3Low"); }
        void SwapAppearance(int, int) override { Call("SwapAppearance"); }
        FridayView ReadFriday() const override { return Call("ReadFriday"), FridayView{}; }
    };

    using Calls = std::vector<std::pair<const char*, std::function<void(world::World&)>>>;
    const Calls& OptionalCalls()
    {
        static const Calls calls = {
            {"Write(Story)", [](world::World& w) { w.Write(world::Story::GOLD, 1); }},
            {"ChestCount", [](world::World& w) { (void)w.ChestCount(); }},
            {"Chest", [](world::World& w) { (void)w.Chest(0); }},
            {"SetChest", [](world::World& w) { w.SetChest(0, true); }},
            {"RoomCount", [](world::World& w) { (void)w.RoomCount(); }},
            {"RoomVisited", [](world::World& w) { (void)w.RoomVisited(0); }},
            {"SetRoomVisited", [](world::World& w) { w.SetRoomVisited(0, true); }},
            {"GiveItem", [](world::World& w) { w.GiveItem(1); }},
            {"TakeItem", [](world::World& w) { (void)w.TakeItem(1); }},
            {"SetItemCount", [](world::World& w) { w.SetItemCount(1, 2); }},
            {"Equipped", [](world::World& w) { (void)w.Equipped(0); }},
            {"Spawning", [](world::World& w) { (void)w.Spawning(); }},
            {"WriteSpawn", [](world::World& w) { w.WriteSpawn(0, world::SpawnField::X, 1); }},
            {"Retype", [](world::World& w) { w.Retype(0, world::SpawnRetype{}); }},
            {"ReadPlayback", [](world::World& w) { (void)w.ReadPlayback(); }},
            {"PlaybackSequences", [](world::World& w) { (void)w.PlaybackSequences(); }},
            {"PlayInput", [](world::World& w) { w.PlayInput(0); }},
            {"LockPlayerInput", [](world::World& w) { w.LockPlayerInput(); }},
            {"QueueHit", [](world::World& w) { w.QueueHit(1, 0); }},
            {"Faint", [](world::World& w) { w.Faint(); }},
            {"Inflict", [](world::World& w) { (void)w.Inflict(0); }},
            {"PlayerInRange", [](world::World& w) { (void)w.PlayerInRange(0, 1, 2, 3, 4, 5); }},
            {"TryHitPlayer", [](world::World& w) { (void)w.TryHitPlayer(0, 1, 2, 3); }},
            {"LoadBehaviour", [](world::World& w) { w.LoadBehaviour(0, 1); }},
            {"OnTick", [](world::World& w) { w.OnTick(0); }},
            {"OnTickHeld", [](world::World& w) { CHECK(w.OnTickHeld(0)); }}, // (its answer the world's)
            {"PositionValid", [](world::World& w) { (void)w.PositionValid(0); }},
            {"MoveOffscreen", [](world::World& w) { w.MoveOffscreen(0); }},
            {"RemoveHealth", [](world::World& w) { (void)w.RemoveHealth(1); }},
            {"SpawnProjectile", [](world::World& w) { (void)w.SpawnProjectile(0, 1, 0x100); }},
            {"TeleportBesidePlayer", [](world::World& w) { (void)w.TeleportBesidePlayer(0, 0); }},
            {"SetPosition", [](world::World& w) { w.SetPosition(0, 0x120, 0x130); }},
            {"CalcHitbox", [](world::World& w) { w.CalcHitbox(0); }},
            {"SetFacingBits", [](world::World& w) { w.SetFacingBits(0, 0x40); }},
            {"LoadSwordEffect", [](world::World& w) { w.LoadSwordEffect(2, 0); }},
            {"LoadProjectilePalette", [](world::World& w) { w.LoadProjectilePalette(1); }},
            {"RotationPose", [](world::World& w) { w.RotationPose(0, 1); }},
            {"SpawnSprite", [](world::World& w) { (void)w.SpawnSprite(0, world::World::SpriteSpawn{}); }},
            {"LastSpawned", [](world::World& w) { (void)w.LastSpawned(); }},
            {"ScreenShake", [](world::World& w) { w.ScreenShake(); }},
            {"EnemyPlayInput", [](world::World& w) { w.EnemyPlayInput(0, 1); }},
            {"TileSwap", [](world::World& w) { w.TileSwap(8); }},
            {"WriteCram", [](world::World& w) { w.WriteCram(0, 0x0EEE); }},
            {"LoadPal3Low", [](world::World& w) { w.LoadPal3Low(); }},
            {"SwapAppearance", [](world::World& w) { w.SwapAppearance(0, 1); }},
            {"ReadFriday", [](world::World& w) { (void)w.ReadFriday(); }},
        };
        return calls;
    }
}

int main()
{
    for (const auto& [name, call] : OptionalCalls())
    {
        Probe probe;
        std::vector<std::string> record;
        world::RecordingWorld recording(probe, record);
        std::string error;
        try
        {
            call(recording);
        }
        catch (const std::exception& e)
        {
            error = e.what();
        }
        CHECK_MSG(error.empty(), std::string(name) + " through the recorder threw: " + error);
        CHECK_MSG(probe.calls.size() == 1 && probe.calls[0] == name, std::string(name) + " didn't reach the world inside the recorder");
        // The calls that change the world, or whose answer a script reads, leave a line (the
        // read-only lookups of the world's tables need not)
        const std::string n = name;
        if (n != "PlaybackSequences" && n != "Spawning" && n != "ChestCount" && n != "RoomCount")
        {
            CHECK_MSG(!record.empty(), std::string(name) + " left no line in the record");
        }
    }
    std::printf("recording_world: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
