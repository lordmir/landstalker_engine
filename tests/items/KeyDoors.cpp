// key_doors_test: the session's own doors (RoomSession's ItemWorld: LockedDoorUnlockable,
// UnlockDoorSprite, UnlockDoorTileSwap, RefreshPlayerGround; design §5.2, C15), in each archive
// given, on its own rooms and tables. ItemUseOracle checks the oracle's RAM world against each ROM's
// code and the I-KEY scenarios are the engine's own recording, so this is what checks the session's
// mapping: the door entry's slot n to body n + 1 (UnlockDoor's Sprite1_X + slot * $80), the id to the
// entry's swap trigger (UnlockDoorTileSwap's byte 3 & $78), the flags the archive's tables name, the
// list's end (ListLength, the draw), a second unlock changing nothing, the menu's world (MenuWorld)
// reaching the session's doors, and the ground word refreshed from the swapped heightmap.
//
// The rooms: Room 21 (the sprite door last, entity 11), Room 228 (the sprite door entity 0, the
// Giants after it), Room 1 (a tile-swap door, trigger 0, on floor $1A), Room 638 (trigger 1, floor
// $1B) and Room 226 (floor $1A, no entry: the Key opens nothing). The archives are the user's, given
// as arguments: not run by ctest.
//
// Usage: key_doors_test ARCHIVE.zip...

#include "Check.h"

#include "AssetSource.h"
#include "NewGame.h"
#include "RoomSession.h"
#include "items/MenuWorld.h"
#include "state/GameRules.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
    RoomEntities::Data EntityData(const std::shared_ptr<const AssetSource>& assets)
    {
        // The entities as the engine spawns them (main's LoadEntityData), without the player's sheet
        RoomEntities::Data data;
        data.types = std::shared_ptr<const EntityTypes>(assets, &assets->GetEntityTypes());
        data.rules = std::shared_ptr<const EntitySpawnRules>(assets, &assets->GetEntitySpawnRules());
        data.behaviours = assets->GetBehaviours();
        data.status_bar = assets->GetStatusBarPalette();
        auto sheets = std::make_shared<std::map<uint8_t, std::shared_ptr<const SpriteSheet>>>();
        data.sheets = [assets, sheets](uint8_t id) -> std::shared_ptr<const SpriteSheet> {
            auto& sheet = (*sheets)[id];
            if (!sheet)
            {
                sheet = std::make_shared<const SpriteSheet>(assets->GetSprite(id));
            }
            return sheet;
        };
        data.scripts = assets->GetScripts();
        data.log = [](const std::string&) {};
        return data;
    }

    struct Session
    {
        std::shared_ptr<GameState> state;
        std::unique_ptr<RoomSession> session;
        RoomGraphics room;
    };

    // A new game's state in the room, the player on map cell (x, y) at its floor; the view wide
    // enough that every sprite of the room is listed
    Session Enter(const std::shared_ptr<const AssetSource>& assets, const RoomEntities::Data& data, uint16_t index, int x, int y)
    {
        Session s;
        s.state = MakeNewGame(*assets);
        s.room = assets->GetRoom(index);
        const auto loader = [assets](uint16_t i) { return assets->GetRoom(i); };
        s.session = std::make_unique<RoomSession>(loader, assets->GetPhysicsRules(), assets->GetInputPlaybackRules(), assets->GetRoomMusic(),
                                                  data, s.state, assets->GetRoomTransitions());
        s.session->SetViewSize(4096, 4096);
        const int z = ((s.room.map.GetHeightmapCell(x, y) >> 8) & 0xF) * 16;
        s.session->Enter(s.room, EntityPosition{x, y, 8, 8, z, Facing::SOUTH_WEST}, RoomSession::EnterMode::DEBUG);
        return s;
    }

    bool Drawn(const RoomSession& session, std::size_t entity)
    {
        for (const RoomSession::ShownSprite& sprite : session.GetSprites())
        {
            if (sprite.entity == entity)
            {
                return true;
            }
        }
        return false;
    }

    std::vector<uint16_t> SetFlags(const GameState& state)
    {
        std::vector<uint16_t> out;
        for (uint16_t f = 0; f < state.flags.Count(); ++f)
        {
            if (state.flags.IsSet(f))
            {
                out.push_back(f);
            }
        }
        return out;
    }

    // A sprite door's room: its first locked_doors entry (the archive's), the player on cell (x, y).
    // The door unlockable; UnlockDoorSprite through the menu's world: the flag set, body slot + 1
    // the list's end (not body slot), ListLength the slot, the door and those after it no longer
    // drawn nor updated, a second unlock and the test after it changing nothing
    void CheckSpriteDoor(const std::shared_ptr<const AssetSource>& assets, const RoomEntities::Data& data, uint16_t index, int x, int y,
                         std::size_t expected_slot, uint16_t expected_flag, const std::string& name)
    {
        const std::string what = name + ": Room" + std::to_string(index);
        Session s = Enter(assets, data, index, x, y);
        RoomSession& session = *s.session;
        const RoomEntityFlags::FlagEntity* door = GameRules::FirstLockedDoor(s.room.entity_flags);
        CHECK_MSG(door != nullptr, what + ": a sprite door");
        if (!door)
        {
            return;
        }
        const auto slot = static_cast<std::size_t>(door->entity);
        CHECK_MSG(slot == expected_slot && door->flag == expected_flag,
                  what + ": the door is entity " + std::to_string(slot) + ", flag " + std::to_string(door->flag));
        const std::size_t count = session.GetEntities().GetEntities().size();
        CHECK_MSG(slot < count && session.ListLength() == count, what + ": the whole room listed before");
        session.OnTick(Joypad{});
        CHECK_MSG(Drawn(session, slot), what + ": the door drawn before");
        std::vector<int> menu_sounds;
        items::MenuWorld world(session.GetItemWorld(), menu_sounds);
        CHECK_MSG(world.LockedDoorUnlockable(), what + ": unlockable, its flag clear");
        const std::vector<uint16_t> before = SetFlags(*s.state);
        // The bodies from the door on, as they are (the end changes none of their fields)
        const SpriteList bodies_before = session.GetBodies();
        world.UnlockDoorSprite();
        std::vector<uint16_t> expected = before;
        expected.push_back(door->flag);
        std::sort(expected.begin(), expected.end());
        CHECK_MSG(SetFlags(*s.state) == expected, what + ": the door's flag set, no other");
        const SpriteList& bodies = session.GetBodies();
        CHECK_MSG(bodies.size() == bodies_before.size(), what + ": no body removed");
        for (std::size_t b = 0; b < bodies.size(); ++b)
        {
            CHECK_MSG(bodies[b].list_end == (b == slot + 1), what + ": body " + std::to_string(b) + (b == slot + 1 ? " ends" : " doesn't end") +
                                                                  " the list (the door is body " + std::to_string(slot + 1) + ")");
            CHECK_MSG(bodies[b].cell_x == bodies_before[b].cell_x && bodies[b].cell_y == bodies_before[b].cell_y &&
                          bodies[b].box.z == bodies_before[b].box.z,
                      what + ": body " + std::to_string(b) + " where it was");
        }
        CHECK_MSG(session.ListLength() == slot, what + ": ListLength " + std::to_string(session.ListLength()) + ", the door's slot");
        CHECK_MSG(menu_sounds.empty(), what + ": the unlock plays nothing (PostUseKey's sound is the step's)");
        // Out of the room from the next frame on: not drawn, not moved, their scripts stopped
        std::vector<RoomEntities::Entity> entities_before = session.GetEntities().GetEntities();
        for (int frame = 0; frame < 60; ++frame)
        {
            session.OnTick(Joypad{});
            for (std::size_t k = slot; k < count; ++k)
            {
                CHECK_MSG(!Drawn(session, k), what + ": entity " + std::to_string(k) + " not drawn after the end, frame " + std::to_string(frame));
                const SpriteBody& body = session.GetBodies()[k + 1];
                CHECK_MSG(body.cell_x == bodies_before[k + 1].cell_x && body.cell_y == bodies_before[k + 1].cell_y &&
                              body.box.z == bodies_before[k + 1].box.z,
                          what + ": entity " + std::to_string(k) + " stays where it was");
            }
        }
        // A second unlock (the flag already set) and the test: nothing changes
        CHECK_MSG(!world.LockedDoorUnlockable(), what + ": no longer unlockable");
        const std::vector<uint16_t> flags_after = SetFlags(*s.state);
        world.UnlockDoorSprite();
        CHECK_MSG(SetFlags(*s.state) == flags_after && session.ListLength() == slot, what + ": a second unlock changes nothing");
        for (std::size_t b = 0; b < session.GetBodies().size(); ++b)
        {
            CHECK_MSG(session.GetBodies()[b].list_end == (b == slot + 1), what + ": the end unchanged by a second unlock");
        }
        std::printf("%s: the door entity %zu (flag $%03X) ended the list at body %zu, %zu %s out of the room\n", what.c_str(), slot,
                    static_cast<unsigned>(door->flag), slot + 1, count - slot, count - slot == 1 ? "entity" : "entities");
    }

    // A tile-swap door's room: UnlockDoorTileSwap with the id of the ground type the player stands on
    // (the step's base, $1A, as Item050.yaml's), through the menu's world: the entry's swap (trigger)
    // applied, its flag set, nothing else; the ground refreshed from the swapped heightmap. With no
    // entry of the id (expected_trigger none), nothing at all
    void CheckTileSwapDoor(const std::shared_ptr<const AssetSource>& assets, const RoomEntities::Data& data, uint16_t index, int x, int y,
                           uint8_t expected_ground, std::optional<uint8_t> expected_trigger, std::optional<uint16_t> expected_flag,
                           const std::string& name)
    {
        const std::string what = name + ": Room" + std::to_string(index);
        Session s = Enter(assets, data, index, x, y);
        RoomSession& session = *s.session;
        session.OnTick(Joypad{});
        const uint8_t ground = session.GetPlayer().GetFloorType();
        CHECK_MSG(ground == expected_ground, what + ": the player on ground type " + std::to_string(ground));
        std::vector<int> menu_sounds;
        items::MenuWorld world(session.GetItemWorld(), menu_sounds);
        CHECK_MSG(!world.LockedDoorUnlockable(), what + ": no sprite door");
        const std::vector<uint16_t> before = SetFlags(*s.state);
        const std::vector<uint16_t> heightmap_before = s.session->GetRoom()->map.heightmap;
        const uint16_t cell_before = session.GetPlayer().GetState().ground;
        world.UnlockDoorTileSwap(GameRules::LockedDoorSwapId(ground, 0x1A));
        const std::vector<uint8_t>& swaps = session.GetEvents().tile_swaps;
        std::vector<uint16_t> expected = before;
        if (expected_flag)
        {
            expected.push_back(*expected_flag);
            std::sort(expected.begin(), expected.end());
        }
        CHECK_MSG(SetFlags(*s.state) == expected, what + ": the flags (the entry's set, no other)");
        if (!expected_trigger)
        {
            CHECK_MSG(swaps.empty() && !session.GetEvents().map_changed && s.session->GetRoom()->map.heightmap == heightmap_before,
                      what + ": no swap, the map unchanged");
        }
        else
        {
            CHECK_MSG(swaps == std::vector<uint8_t>{*expected_trigger} && session.GetEvents().map_changed,
                      what + ": the swap of trigger " + std::to_string(*expected_trigger) + " applied");
            CHECK_MSG(s.session->GetRoom()->map.heightmap != heightmap_before, what + ": the heightmap swapped");
        }
        // The ground word: the cell's until the refresh, then the (swapped) heightmap's
        CHECK_MSG(session.GetPlayer().GetState().ground == cell_before, what + ": the ground word not refreshed by the swap itself");
        world.RefreshPlayerGround();
        const uint16_t cell = s.session->GetRoom()->map.GetHeightmapCell(x, y);
        CHECK_MSG(session.GetPlayer().GetState().ground == cell, what + ": the ground refreshed to the cell's word");
        CHECK_MSG(!expected_trigger || (cell & 0x3F) != expected_ground, what + ": the door's floor gone from the cell");
        CHECK_MSG(menu_sounds.empty(), what + ": the unlock plays nothing (PostUseKey's sound is the step's)");
        std::printf("%s: ground $%02X, id $%02X: %s; the cell's word $%04X to $%04X\n", what.c_str(), ground,
                    GameRules::LockedDoorSwapId(ground, 0x1A),
                    expected_trigger ? ("trigger " + std::to_string(*expected_trigger) + " swapped").c_str() : "no entry, nothing",
                    cell_before, cell);
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: %s ARCHIVE.zip...\n", argv[0]);
        return 2;
    }
    for (int i = 1; i < argc; ++i)
    {
        const int failed = check::failed;
        try
        {
            const auto assets = OpenAssetSource(argv[i]);
            const RoomEntities::Data data = EntityData(assets);
            CheckSpriteDoor(assets, data, 21, 30, 39, 11, 0x033, argv[i]);
            CheckSpriteDoor(assets, data, 228, 32, 24, 0, 0x042, argv[i]);
            CheckTileSwapDoor(assets, data, 1, 39, 19, 0x1A, 0, 0x034, argv[i]);
            CheckTileSwapDoor(assets, data, 638, 18, 21, 0x1B, 1, 0x03E, argv[i]);
            CheckTileSwapDoor(assets, data, 226, 17, 22, 0x1A, std::nullopt, std::nullopt, argv[i]);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, std::string(argv[i]) + ": " + e.what());
        }
        std::printf("%s: %s\n", argv[i], check::failed == failed ? "passed" : "FAILED");
    }
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
