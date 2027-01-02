#ifndef _ITEMS_MENU_WORLD_H_
#define _ITEMS_MENU_WORLD_H_

#include "items/ItemUseRunner.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace items
{
// The world an item's use runs in from the menu (InventoryMenu::TickUse): the room's, every call
// forwarded to it, its sounds the menu's (PlaySound's, and so an ailment's: the runner plays
// Inflict's sound through PlaySound). Each of ItemWorld's methods is forwarded here, so that what
// the room's world does is done from the menu too.
class MenuWorld : public ItemWorld
{
public:
    MenuWorld(ItemWorld& room, std::vector<int>& sounds) : room(room), sounds(sounds) {}
    uint16_t GetRoom() const override { return room.GetRoom(); }
    int64_t GetPlayer(Landstalker::ItemUse::PlayerField field) const override { return room.GetPlayer(field); }
    bool AnyHostileEnemies() const override { return room.AnyHostileEnemies(); }
    bool LifeStockNearby(uint8_t item, int slots) const override { return room.LifeStockNearby(item, slots); }
    std::optional<uint16_t> LanternFlag() const override { return room.LanternFlag(); }
    void PlaySound(uint8_t sound) override { sounds.push_back(sound); }
    bool TileSwap(uint8_t trigger) override { return room.TileSwap(trigger); }
    bool Inflict(uint8_t bit, std::optional<uint8_t>& sound) override { return room.Inflict(bit, sound); }
    bool LockedDoorUnlockable() const override { return room.LockedDoorUnlockable(); }
    void UnlockDoorSprite() override { room.UnlockDoorSprite(); }
    void UnlockDoorTileSwap(uint8_t id) override { room.UnlockDoorTileSwap(id); }
    void RefreshPlayerGround() override { room.RefreshPlayerGround(); }
    cutscene::CutsceneDialogue* CutsceneDialogue() override { return room.CutsceneDialogue(); }
    ItemRoomLoads* RoomLoads() override { return room.RoomLoads(); }

private:
    ItemWorld& room;
    std::vector<int>& sounds;
};
}

#endif // _ITEMS_MENU_WORLD_H_
