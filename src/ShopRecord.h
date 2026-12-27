#ifndef _SHOP_RECORD_H_
#define _SHOP_RECORD_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// A shop table word as RunTextCmd runs it (scriptfuncs_dispatch.asm): a line of the script (a
// ScriptID: its index) or a routine (a ScriptJump: the disassembly's label, e.g. ShopPrice_01,
// HandleInnStay, GainItem, CS_NULL)
struct ShopAction
{
    enum class Kind
    {
        SCRIPT,
        CODE,
    };
    Kind kind = Kind::SCRIPT;
    uint16_t script = 0;
    std::string code;
    bool operator==(const ShopAction&) const = default;
};

// A ShopSpecialItemsScript record: for the shop item item in room (any room if none), its words
// from the record's +4 (RunShopSpecialItemScript runs the one at the event's column: pick-up +4,
// put-down +6, steal +8: actions[0], [1], [2]), and its data word if it ends with one
struct ShopSpecialItem
{
    uint8_t item = 0;
    std::optional<uint16_t> room;
    std::vector<ShopAction> actions;
    std::optional<uint16_t> data;
    bool operator==(const ShopSpecialItem&) const = default;
};

// A room's ShopScript record (FindShopForRoom's, by g_OriginalRoom; the room YAML's shop): the
// price modifiers (GetItemShopSellPrice: price * modifier >> the shift, Life Stock by its own),
// the five events' words (RunShopWelcome +4, RunShopFarewell +6, RunShopItemPickUp +8,
// RunShopPutDown +$A, RunShopSteal +$C), and the special items RunShopSpecialItemScript can find
// in the room, in the table's order (the first whose item is the shop item's runs)
struct ShopRecord
{
    uint8_t price_modifier = 0;
    uint8_t lifestock_price_modifier = 0;
    ShopAction on_enter;
    ShopAction on_leave;
    ShopAction on_pickup;
    ShopAction on_put_down;
    ShopAction on_steal;
    std::vector<ShopSpecialItem> special;
    bool operator==(const ShopRecord&) const = default;
};

#endif // _SHOP_RECORD_H_
