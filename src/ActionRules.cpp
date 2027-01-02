#include "ActionRules.h"

#include <yaml-cpp/yaml.h>

#include <map>
#include <set>
#include <stdexcept>

namespace
{
    struct Key
    {
        const char* section;
        const char* key;
        std::size_t count; // 1: a number; more: a list of that many; 0: true or false
        int64_t maximum;
        bool optional = false; // A release's own (one of a pair)
    };

    const std::vector<Key>& Keys()
    {
        static const std::vector<Key> keys = {
            {"probe", "steps", 4, 0xFFFF},
            {"probe", "inset", 1, 8},
            {"probe", "reach", 1, 0xFF},
            {"probe", "talk_reach", 1, 0xFF},
            {"talk", "counter_floor", 1, 0xFF},
            {"talk", "pose_ne_nw", 1, 0xFF},
            {"talk", "pose_se_sw", 1, 0xFF},
            {"chest", "graphic", 1, 0xFF},
            {"chest", "opened", 1, 0xFF},
            {"chest", "empty", 1, 0xFF},
            {"chest", "life_stock", 1, 0xFF},
            {"chest", "max_health_gain", 1, 0xFFFF},
            {"chest", "health_gain", 1, 0xFFFF},
            {"chest", "gold_first", 1, 0xFF},
            {"chest", "gold_amounts", 4, 0xFFFF},
            {"chest", "full_count", 1, 0xFF},
            {"chest", "jingle", 1, 0xFFFF},
            {"chest", "never_marked_room", 1, 0xFFFF},
            {"chest", "refill_room", 1, 0xFFFF},
            {"chest_strings", "found", 1, 0xFFFF, true},
            {"chest_strings", "found_article", 1, 0xFFFF, true},
            {"chest_strings", "full", 1, 0xFFFF, true},
            {"chest_strings", "full_article", 1, 0xFFFF, true},
            {"chest_strings", "empty", 1, 0xFFFF},
            {"chest_strings", "gold", 1, 0xFFFF},
            {"chest_lid", "open", 2, 0x3FFF},
            {"chest_lid", "opened", 1, 0x3FFF},
            {"chest_lid", "empty", 2, 0x3FFF},
            {"chest_lid", "close", 2, 0x3FFF},
            {"chest_lid", "step_wait", 1, 0xFFFF},
            {"chest_lid", "open_height", 1, 0xFF},
            {"chest_lid", "open_raise", 1, 8},
            {"chest_lid", "empty_height", 1, 0xFF},
            {"chest_lid", "empty_raise", 1, 8},
            {"chest_lid", "close_height", 1, 0xFF},
            {"chest_lid", "close_lower", 1, 8},
            {"signs", "first", 2, 0xFF},
            {"signs", "split", 2, 0xFF},
            {"signs", "last", 2, 0xFF},
            {"signs", "base", 2, 0xFF},
            {"signs", "slot_mask", 1, 0xFF},
            {"signs", "offset", 1, 8},
            {"signs", "facing", 1, 0xFF},
            {"sword", "start", 1, 0xFF},
            {"sword", "attack2", 1, 0xFF},
            {"sword", "attack3", 1, 0xFF},
            {"sword", "attack4", 1, 0xFF},
            {"sword", "end", 1, 0xFF},
            {"sword", "wall_reach", 1, 0xFFFF},
            {"sword", "swing_sound", 1, 0xFFFF},
            {"sword", "clink_sound", 1, 0xFFFF},
            {"sword", "cost", 1, 0xFFFF},
            {"sword", "prime_at", 1, 0xFFFF},
            {"sword", "primes", 3, 0xFF},
            {"sword", "prime_default", 1, 0xFF},
            {"sword_charge", "statue_rate", 1, 0xFFFF},
            {"sword_charge", "rings", 2, 0xFF},
            {"sword_charge", "ring_rates", 2, 0xFFFF},
            {"sword_charge", "base_rate", 1, 0xFFFF},
            {"sword_pose", "away", 1, 0x3FFF},
            {"sword_pose", "towards", 1, 0x3FFF},
            {"sword_pose", "frames", 3, 0x3FFF},
            {"text", "waits_for_block_copies", 0, 1},
            {"carry", "start", 1, 0xFF},
            {"carry", "grab", 1, 0xFF},
            {"carry", "lift", 1, 0xFF},
            {"carry", "lift_height", 1, 0xFFFF},
            {"carry", "carried", 1, 0xFF},
            {"carry", "hold", 1, 0xFF},
            {"carry", "held", 1, 0xFF},
            {"carry", "release", 1, 0xFF},
            {"carry", "end", 1, 0xFF},
            {"carry", "grab_sound", 1, 0xFFFF},
            {"carry", "drop_sound", 1, 0xFFFF},
            {"carry", "throw_sound", 1, 0xFF},
            {"carry", "silent_flag", 1, 0x1FFF},
            {"carry", "put_down_step", 1, 0xFFFF},
            {"carry", "put_down_raise", 1, 8},
            {"carry", "delay", 1, 0xFF},
            {"carry", "checks_headroom", 0, 1},
            {"carry", "throw_raise", 1, 0xFFFF, true},
            {"carry", "keeps_facing_graphic", 1, 0xFF},
            {"carry_commands", "thrown", 1, 0xFF},
            {"carry_commands", "put_down", 1, 0xFF},
            {"carry_commands", "item", 1, 0xFF},
            {"carry_commands", "thrown_item", 1, 0xFF},
            {"carry_commands", "put_down_item", 1, 0xFF},
            {"carry_commands", "special_animation", 1, 0xFF},
            {"thrown", "speeds", 57, 0xFF},
            {"thrown", "aimed", 1, 0xFF},
            {"thrown", "ride", 1, 0xFF},
            {"thrown", "aimed_ride_end", 1, 0xFF},
            {"thrown", "drop_settle", 1, 0xFF},
            {"thrown", "drop_end", 1, 0xFF},
            {"thrown", "aimed_settle", 1, 0xFF},
            {"thrown", "aimed_end", 1, 0xFF},
            {"thrown", "block_sound", 1, 0xFFFF},
            {"thrown", "break_graphic", 1, 0xFF},
            {"thrown", "hit_knockback", 1, 0xFF},
            {"thrown", "hit_sound", 1, 0xFFFF},
            {"item", "pose", 1, 0xFF},
            {"item", "consumed_head", 1, 0xFFFF},
            {"item", "counter_floor", 1, 0xFF},
            {"special_animation", "sound", 1, 0xFFFF},
            {"special_animation", "animation", 1, 0x3FFF},
            {"special_animation", "frame_1_at", 1, 0xFF},
            {"special_animation", "frame_1", 1, 0x3FFF},
            {"special_animation", "frame_2_at", 1, 0xFF},
            {"special_animation", "frame_2", 1, 0x3FFF},
            {"special_animation", "shrink", 1, 0xFF},
            {"special_animation", "hide_at", 1, 0xFF},
            {"gain_item", "full", 1, 0xFFFF, true},
            {"gain_item", "intro", 2, 0xFFFF, true},
            {"gain_item", "found", 1, 0xFFFF, true},
            {"gain_item", "got", 1, 0xFFFF, true},
            {"gain_item", "full_article", 1, 0xFF, true},
            {"gain_item", "intro_article", 2, 0xFF, true},
            {"gain_item", "found_article", 1, 0xFF, true},
            {"gain_item", "got_article", 1, 0xFF, true},
            {"gain_item", "intro_flag", 1, 0xFFFF},
            {"gain_item", "intro_sleep", 1, 0xFFFF},
            {"gain_item", "jingle", 1, 0xFFFF},
            {"loot", "found", 1, 0xFFFF, true},
            {"loot", "found_article", 1, 0xFF, true},
            {"shop", "door_events", 0, 1},
            {"shop", "steal_pose", 1, 0xFF},
            {"shop", "stairs_farewell_room", 1, 0xFFFF},
            {"shop", "lifestock", 1, 0xFFFF},
            {"shop", "price_shift", 1, 8},
            {"shop", "item_mask", 1, 0xFFFF},
            {"room_change", "bell_item", 1, 0xFF},
            // UpdatePlayerSprite's cmpi.b and UpdateSpriteFrame's andi.b
            {"sprite", "own_graphic", 1, 0xFF},
            {"sprite", "hurt_flicker_mask", 1, 0xFF},
        };
        return keys;
    }
}

ActionRules ParseActionRules(const YAML::Node& root, const std::string& where)
{
    const auto fail = [&](const std::string& what) { return std::runtime_error(where + ": " + what); };
    if (!root || !root.IsMap())
    {
        throw fail("must be a map of sections");
    }
    std::map<std::string, std::vector<int64_t>> values;
    std::set<std::string> sections;
    for (const auto& key : Keys())
    {
        sections.insert(key.section);
    }
    for (const auto& entry : root)
    {
        const auto section = entry.first.as<std::string>();
        if (sections.count(section) == 0)
        {
            throw fail("unknown section '" + section + "'");
        }
        if (!entry.second.IsMap())
        {
            throw fail(section + " must be a map");
        }
        std::set<std::string> seen;
        for (const auto& item : entry.second)
        {
            const auto name = item.first.as<std::string>();
            const Key* key = nullptr;
            for (const auto& k : Keys())
            {
                if (section == k.section && name == k.key)
                {
                    key = &k;
                }
            }
            if (!key)
            {
                throw fail(section + " has an unknown key '" + name + "'");
            }
            if (!seen.insert(name).second)
            {
                throw fail(section + " has '" + name + "' twice");
            }
            const std::string full = section + "." + name;
            const auto number = [&](const YAML::Node& n) {
                long long value = 0;
                if (!n.IsScalar() || !YAML::convert<long long>::decode(n, value) || value < 0 || value > key->maximum)
                {
                    throw fail(full + " must hold numbers from 0 to " + std::to_string(key->maximum));
                }
                return static_cast<int64_t>(value);
            };
            std::vector<int64_t> list;
            if (key->count == 0)
            {
                bool flag = false;
                if (!item.second.IsScalar() || !YAML::convert<bool>::decode(item.second, flag))
                {
                    throw fail(full + " must be true or false");
                }
                list.push_back(flag ? 1 : 0);
            }
            else if (key->count == 1)
            {
                list.push_back(number(item.second));
            }
            else
            {
                if (!item.second.IsSequence() || item.second.size() != key->count)
                {
                    throw fail(full + " must be a list of " + std::to_string(key->count) + " numbers");
                }
                for (const auto& n : item.second)
                {
                    list.push_back(number(n));
                }
            }
            values[full] = list;
        }
    }
    for (const auto& key : Keys())
    {
        if (!key.optional && values.count(std::string(key.section) + "." + key.key) == 0)
        {
            throw fail(std::string(key.section) + " lacks '" + key.key + "'");
        }
    }
    const auto has = [&](const char* name) { return values.count(std::string("chest_strings.") + name) > 0; };
    if (has("found") == has("found_article") || has("full") == has("full_article") || has("found") != has("full"))
    {
        throw fail("chest_strings must give found and full, or found_article and full_article");
    }
    const auto present = [&](const char* name) { return values.count(name) > 0; };
    if (present("carry.throw_raise") != (values.at("carry.checks_headroom").at(0) != 0))
    {
        throw fail("carry must give throw_raise if (and only if) checks_headroom is true");
    }
    const bool by_id = present("gain_item.full") && present("gain_item.intro") && present("gain_item.found") && present("gain_item.got");
    const bool any_id = present("gain_item.full") || present("gain_item.intro") || present("gain_item.found") || present("gain_item.got");
    const bool by_article = present("gain_item.full_article") && present("gain_item.intro_article") && present("gain_item.found_article") &&
                            present("gain_item.got_article");
    const bool any_article = present("gain_item.full_article") || present("gain_item.intro_article") || present("gain_item.found_article") ||
                             present("gain_item.got_article");
    if (by_id == by_article || any_id != by_id || any_article != by_article)
    {
        throw fail("gain_item must give full, intro, found and got, or full_article, intro_article, found_article and got_article");
    }
    if (present("loot.found") == present("loot.found_article"))
    {
        throw fail("loot must give found or found_article (one of them)");
    }
    const auto get = [&](const std::string& name, std::size_t i = 0) { return values.at(name).at(i); };
    ActionRules r;
    for (std::size_t i = 0; i < 4; ++i)
    {
        r.probe.steps[i] = static_cast<int16_t>(static_cast<uint16_t>(get("probe.steps", i)));
    }
    r.probe.inset = static_cast<int>(get("probe.inset"));
    r.probe.reach = static_cast<int>(get("probe.reach"));
    r.probe.talk_reach = static_cast<int>(get("probe.talk_reach"));
    r.talk.counter_floor = static_cast<uint8_t>(get("talk.counter_floor"));
    r.talk.pose_ne_nw = static_cast<uint8_t>(get("talk.pose_ne_nw"));
    r.talk.pose_se_sw = static_cast<uint8_t>(get("talk.pose_se_sw"));
    auto& c = r.chest;
    c.graphic = static_cast<uint8_t>(get("chest.graphic"));
    c.opened = static_cast<uint8_t>(get("chest.opened"));
    c.empty = static_cast<uint8_t>(get("chest.empty"));
    c.life_stock = static_cast<uint8_t>(get("chest.life_stock"));
    c.max_health_gain = static_cast<uint16_t>(get("chest.max_health_gain"));
    c.health_gain = static_cast<uint16_t>(get("chest.health_gain"));
    c.gold_first = static_cast<uint8_t>(get("chest.gold_first"));
    for (const auto amount : values.at("chest.gold_amounts"))
    {
        c.gold_amounts.push_back(static_cast<uint16_t>(amount));
    }
    c.full_count = static_cast<uint8_t>(get("chest.full_count"));
    c.jingle = static_cast<uint16_t>(get("chest.jingle"));
    c.never_marked_room = static_cast<uint16_t>(get("chest.never_marked_room"));
    c.refill_room = static_cast<uint16_t>(get("chest.refill_room"));
    auto& s = r.chest_strings;
    const auto optional = [&](const char* name) -> std::optional<uint16_t> {
        if (!has(name))
        {
            return std::nullopt;
        }
        return static_cast<uint16_t>(get(std::string("chest_strings.") + name));
    };
    s.found = optional("found");
    s.full = optional("full");
    s.found_article = optional("found_article");
    s.full_article = optional("full_article");
    s.empty = static_cast<uint16_t>(get("chest_strings.empty"));
    s.gold = static_cast<uint16_t>(get("chest_strings.gold"));
    auto& l = r.chest_lid;
    const auto pair = [&](const std::string& name) {
        return std::array<uint8_t, 2>{static_cast<uint8_t>(get(name, 0)), static_cast<uint8_t>(get(name, 1))};
    };
    l.open = pair("chest_lid.open");
    l.opened = static_cast<uint8_t>(get("chest_lid.opened"));
    l.empty = pair("chest_lid.empty");
    l.close = pair("chest_lid.close");
    l.step_wait = static_cast<uint16_t>(get("chest_lid.step_wait"));
    l.open_height = static_cast<uint8_t>(get("chest_lid.open_height"));
    l.open_raise = static_cast<uint8_t>(get("chest_lid.open_raise"));
    l.empty_height = static_cast<uint8_t>(get("chest_lid.empty_height"));
    l.empty_raise = static_cast<uint8_t>(get("chest_lid.empty_raise"));
    l.close_height = static_cast<uint8_t>(get("chest_lid.close_height"));
    l.close_lower = static_cast<uint8_t>(get("chest_lid.close_lower"));
    auto& g = r.signs;
    for (std::size_t i = 0; i < 2; ++i)
    {
        g.first[i] = static_cast<uint8_t>(get("signs.first", i));
        g.split[i] = static_cast<uint8_t>(get("signs.split", i));
        g.last[i] = static_cast<uint8_t>(get("signs.last", i));
        g.base[i] = static_cast<uint8_t>(get("signs.base", i));
    }
    g.slot_mask = static_cast<uint8_t>(get("signs.slot_mask"));
    g.offset = static_cast<uint8_t>(get("signs.offset"));
    g.facing = static_cast<uint8_t>(get("signs.facing"));
    auto& w = r.sword;
    w.start = static_cast<uint8_t>(get("sword.start"));
    w.attack2 = static_cast<uint8_t>(get("sword.attack2"));
    w.attack3 = static_cast<uint8_t>(get("sword.attack3"));
    w.attack4 = static_cast<uint8_t>(get("sword.attack4"));
    w.end = static_cast<uint8_t>(get("sword.end"));
    w.wall_reach = static_cast<uint16_t>(get("sword.wall_reach"));
    w.swing_sound = static_cast<uint16_t>(get("sword.swing_sound"));
    w.clink_sound = static_cast<uint16_t>(get("sword.clink_sound"));
    w.cost = static_cast<uint16_t>(get("sword.cost"));
    w.prime_at = static_cast<uint16_t>(get("sword.prime_at"));
    for (std::size_t i = 0; i < 3; ++i)
    {
        w.primes[i] = static_cast<uint8_t>(get("sword.primes", i));
    }
    w.prime_default = static_cast<uint8_t>(get("sword.prime_default"));
    auto& h = r.sword_charge;
    h.statue_rate = static_cast<uint16_t>(get("sword_charge.statue_rate"));
    for (std::size_t i = 0; i < 2; ++i)
    {
        h.rings[i] = static_cast<uint8_t>(get("sword_charge.rings", i));
        h.ring_rates[i] = static_cast<uint16_t>(get("sword_charge.ring_rates", i));
    }
    h.base_rate = static_cast<uint16_t>(get("sword_charge.base_rate"));
    auto& o = r.sword_pose;
    o.away = static_cast<uint16_t>(get("sword_pose.away"));
    o.towards = static_cast<uint16_t>(get("sword_pose.towards"));
    for (std::size_t i = 0; i < 3; ++i)
    {
        o.frames[i] = static_cast<uint16_t>(get("sword_pose.frames", i));
    }
    r.text.waits_for_block_copies = get("text.waits_for_block_copies") != 0;
    auto& k = r.carry;
    const auto byte = [&](const std::string& name) { return static_cast<uint8_t>(get(name)); };
    const auto word = [&](const std::string& name) { return static_cast<uint16_t>(get(name)); };
    k.start = byte("carry.start");
    k.grab = byte("carry.grab");
    k.lift = byte("carry.lift");
    k.lift_height = word("carry.lift_height");
    k.carried = byte("carry.carried");
    k.hold = byte("carry.hold");
    k.held = byte("carry.held");
    k.release = byte("carry.release");
    k.end = byte("carry.end");
    k.grab_sound = word("carry.grab_sound");
    k.drop_sound = word("carry.drop_sound");
    k.throw_sound = byte("carry.throw_sound");
    k.silent_flag = word("carry.silent_flag");
    k.put_down_step = word("carry.put_down_step");
    k.put_down_raise = byte("carry.put_down_raise");
    k.delay = byte("carry.delay");
    k.checks_headroom = get("carry.checks_headroom") != 0;
    if (present("carry.throw_raise"))
    {
        k.throw_raise = word("carry.throw_raise");
    }
    k.keeps_facing_graphic = byte("carry.keeps_facing_graphic");
    auto& m = r.carry_commands;
    m.thrown = byte("carry_commands.thrown");
    m.put_down = byte("carry_commands.put_down");
    m.item = byte("carry_commands.item");
    m.thrown_item = byte("carry_commands.thrown_item");
    m.put_down_item = byte("carry_commands.put_down_item");
    m.special_animation = byte("carry_commands.special_animation");
    auto& t = r.thrown;
    for (const auto speed : values.at("thrown.speeds"))
    {
        t.speeds.push_back(static_cast<uint8_t>(speed));
    }
    t.aimed = byte("thrown.aimed");
    t.ride = byte("thrown.ride");
    t.aimed_ride_end = byte("thrown.aimed_ride_end");
    t.drop_settle = byte("thrown.drop_settle");
    t.drop_end = byte("thrown.drop_end");
    t.aimed_settle = byte("thrown.aimed_settle");
    t.aimed_end = byte("thrown.aimed_end");
    t.block_sound = word("thrown.block_sound");
    t.break_graphic = byte("thrown.break_graphic");
    t.hit_knockback = byte("thrown.hit_knockback");
    t.hit_sound = word("thrown.hit_sound");
    r.item.pose = byte("item.pose");
    r.item.consumed_head = word("item.consumed_head");
    r.item.counter_floor = byte("item.counter_floor");
    auto& a = r.special_animation;
    a.sound = word("special_animation.sound");
    a.animation = word("special_animation.animation");
    a.frame_1_at = byte("special_animation.frame_1_at");
    a.frame_1 = word("special_animation.frame_1");
    a.frame_2_at = byte("special_animation.frame_2_at");
    a.frame_2 = word("special_animation.frame_2");
    a.shrink = word("special_animation.shrink");
    a.hide_at = byte("special_animation.hide_at");
    auto& n = r.gain_item;
    const auto two = [&](const std::string& name) {
        return std::array<uint16_t, 2>{static_cast<uint16_t>(get(name, 0)), static_cast<uint16_t>(get(name, 1))};
    };
    if (by_id)
    {
        n.full = word("gain_item.full");
        n.intro = two("gain_item.intro");
        n.found = word("gain_item.found");
        n.got = word("gain_item.got");
    }
    else
    {
        n.full_article = word("gain_item.full_article");
        n.intro_article = two("gain_item.intro_article");
        n.found_article = word("gain_item.found_article");
        n.got_article = word("gain_item.got_article");
    }
    n.intro_flag = word("gain_item.intro_flag");
    n.intro_sleep = word("gain_item.intro_sleep");
    n.jingle = word("gain_item.jingle");
    if (present("loot.found"))
    {
        r.loot.found = word("loot.found");
    }
    else
    {
        r.loot.found_article = word("loot.found_article");
    }
    auto& p = r.shop;
    p.door_events = get("shop.door_events") != 0;
    p.steal_pose = byte("shop.steal_pose");
    p.stairs_farewell_room = word("shop.stairs_farewell_room");
    p.lifestock = word("shop.lifestock");
    p.price_shift = static_cast<uint8_t>(get("shop.price_shift"));
    p.item_mask = word("shop.item_mask");
    r.room_change.bell_item = byte("room_change.bell_item");
    r.sprite.own_graphic = byte("sprite.own_graphic");
    r.sprite.hurt_flicker_mask = byte("sprite.hurt_flicker_mask");
    return r;
}
