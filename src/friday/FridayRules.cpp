#include "FridayRules.h"

#include <yaml-cpp/yaml.h>

#include <functional>
#include <map>
#include <set>
#include <stdexcept>

namespace
{
    struct Key
    {
        const char* section;
        const char* key;
        std::size_t count; // 1: a number; more: a list of that many
        int64_t minimum;
        int64_t maximum;
        std::function<void(FridayRules&, const std::vector<int64_t>&)> set;
    };

    template <class T>
    std::function<void(FridayRules&, const std::vector<int64_t>&)> One(T FridayRules::* field)
    {
        return [field](FridayRules& r, const std::vector<int64_t>& v) { r.*field = static_cast<T>(v[0]); };
    }

    // The keys of friday.yaml, in its order, as liblandstalker writes it. The operands' widths: a
    // byte (0xFF), a word (0xFFFF), a long, a quick count (1-8, addq/subq), a signed byte.
    const std::vector<Key>& Keys()
    {
        constexpr int64_t B = 0xFF, W = 0xFFFF, L = 0xFFFFFFFF;
        static const std::vector<Key> keys = {
            {"sprite", "size", 1, 0, W, One(&FridayRules::size)},
            {"sprite", "tile", 1, 0, W, One(&FridayRules::tile)},
            {"sprite", "graphic", 1, 0, L, One(&FridayRules::graphic)},
            {"sprite", "vram", 1, 0, W, One(&FridayRules::vram)},
            {"sprite", "frame_tiles", 1, 0, W, One(&FridayRules::frame_tiles)},
            {"fly_up", "y", 1, 0, W, One(&FridayRules::fly_up_y)},
            {"fly_up", "x", 1, 0, W, One(&FridayRules::fly_up_x)},
            {"fly_up", "speed", 1, 1, 8, One(&FridayRules::fly_up_speed)},
            {"sway", "step", 1, 1, 8, One(&FridayRules::sway_step)},
            {"sway", "centre", 1, 0, W, One(&FridayRules::sway_centre)},
            {"sway", "end", 1, 0, B, One(&FridayRules::sway_end)},
            {"sway", "table", FridayRules::SWAY_TABLE, -0x80, 0x7F,
             [](FridayRules& r, const std::vector<int64_t>& v) {
                 for (std::size_t i = 0; i < v.size(); ++i)
                 {
                     r.sway[i] = static_cast<int8_t>(v[i]);
                 }
             }},
            {"sway", "past_end", 0x40 - FridayRules::SWAY_TABLE, -0x80, 0x7F,
             [](FridayRules& r, const std::vector<int64_t>& v) {
                 for (std::size_t i = 0; i < v.size(); ++i)
                 {
                     r.sway[FridayRules::SWAY_TABLE + i] = static_cast<int8_t>(v[i]);
                 }
             }},
            {"hover", "speed", 1, 1, 8, One(&FridayRules::hover_speed)},
            {"hover", "x", 1, 0, W, One(&FridayRules::hover_x)},
            {"shake", "step", 1, 1, 8, One(&FridayRules::shake_step)},
            {"perch", "y", 1, 0, W, One(&FridayRules::perch_y)},
            {"perch", "x", 1, 0, W, One(&FridayRules::perch_x)},
            {"fly_down", "speed", 1, 1, 8, One(&FridayRules::fly_down_speed)},
            {"spell", "tiles", 1, 0, W, One(&FridayRules::spell_tiles)},
            {"spell", "second_at", 1, 0, B, One(&FridayRules::spell_second_at)},
            {"spell", "second_frame", 1, 0, W, One(&FridayRules::spell_second_frame)},
            {"spell", "third_at", 1, 0, B, One(&FridayRules::spell_third_at)},
            {"spell", "third_frame", 1, 0, W, One(&FridayRules::spell_third_frame)},
            {"spell", "sound", 1, 0, W, One(&FridayRules::spell_sound)},
            {"spell", "end", 1, 0, B, One(&FridayRules::spell_end)},
            {"spell", "flash_colour", 1, 0, W, One(&FridayRules::flash_colour)},
            {"spell", "flash_cram", 2, 0, L,
             [](FridayRules& r, const std::vector<int64_t>& v) {
                 r.flash_cram = {static_cast<uint32_t>(v[0]), static_cast<uint32_t>(v[1])};
             }},
            {"path", "flap_step", 1, 1, 8, One(&FridayRules::path_flap_step)},
        };
        return keys;
    }

    int64_t Number(const YAML::Node& n, const std::string& name, int64_t minimum, int64_t maximum)
    {
        long long v = 0;
        if (!n || !n.IsScalar() || !YAML::convert<long long>::decode(n, v) || v < minimum || v > maximum)
        {
            throw std::runtime_error(name + " must hold numbers from " + std::to_string(minimum) + " to " + std::to_string(maximum));
        }
        return static_cast<int64_t>(v);
    }

    // A map of exactly these keys
    void CheckKeys(const YAML::Node& node, const std::set<std::string>& keys, const std::string& name)
    {
        if (!node || !node.IsMap())
        {
            throw std::runtime_error(name + " must be a map");
        }
        std::set<std::string> seen;
        for (const auto& item : node)
        {
            const std::string key = item.first.as<std::string>();
            if (keys.count(key) == 0)
            {
                throw std::runtime_error(name + " has an unknown key " + key);
            }
            if (!seen.insert(key).second)
            {
                throw std::runtime_error(name + " has " + key + " twice");
            }
        }
        for (const auto& key : keys)
        {
            if (seen.count(key) == 0)
            {
                throw std::runtime_error(name + " lacks " + key);
            }
        }
    }
}

FridayRules ParseFridayRules(const YAML::Node& root, const std::string& where)
{
    if (!root.IsMap() || root.size() == 0)
    {
        throw std::runtime_error(where + " has no Friday rules");
    }
    std::map<std::string, std::set<std::string>> sections;
    for (const auto& key : Keys())
    {
        sections[key.section].insert(key.key);
    }
    std::set<std::string> all;
    for (const auto& [section, _] : sections)
    {
        all.insert(section);
    }
    all.insert("paths");
    CheckKeys(root, all, where);
    FridayRules rules;
    for (const auto& [section, keys] : sections)
    {
        CheckKeys(root[section], keys, where + ": " + section);
    }
    for (const auto& k : Keys())
    {
        const YAML::Node value = root[k.section][k.key];
        const std::string name = where + ": " + k.section + "." + k.key;
        std::vector<int64_t> values;
        if (k.count == 1)
        {
            values.push_back(Number(value, name, k.minimum, k.maximum));
        }
        else
        {
            if (!value.IsSequence() || value.size() != k.count)
            {
                throw std::runtime_error(name + " must be a list of " + std::to_string(k.count) + " numbers");
            }
            for (const auto& n : value)
            {
                values.push_back(Number(n, name, k.minimum, k.maximum));
            }
        }
        k.set(rules, values);
    }
    const YAML::Node paths = root["paths"];
    if (!paths.IsSequence() || paths.size() != FridayRules::PATHS)
    {
        throw std::runtime_error(where + ": paths must be a list of " + std::to_string(FridayRules::PATHS) + " paths");
    }
    for (std::size_t i = 0; i < paths.size(); ++i)
    {
        const std::string name = where + ": paths[" + std::to_string(i) + "]";
        CheckKeys(paths[i], {"start", "moves"}, name);
        CheckKeys(paths[i]["start"], {"y", "x"}, name + ".start");
        FridayRules::Path path;
        path.y = static_cast<uint16_t>(Number(paths[i]["start"]["y"], name + ".start.y", 0, 0xFFFF));
        path.x = static_cast<uint16_t>(Number(paths[i]["start"]["x"], name + ".start.x", 0, 0xFFFF));
        const YAML::Node moves = paths[i]["moves"];
        if (!moves.IsSequence())
        {
            throw std::runtime_error(name + ".moves must be a list");
        }
        for (std::size_t m = 0; m < moves.size(); ++m)
        {
            const std::string at = name + ".moves[" + std::to_string(m) + "]";
            CheckKeys(moves[m], {"steps", "x", "y"}, at);
            // (A steps word with bit 15 set ends the path)
            path.moves.push_back({static_cast<uint16_t>(Number(moves[m]["steps"], at + ".steps", 0, 0x7FFF)),
                                  static_cast<uint16_t>(Number(moves[m]["x"], at + ".x", 0, 0xFFFF)),
                                  static_cast<uint16_t>(Number(moves[m]["y"], at + ".y", 0, 0xFFFF))});
        }
        rules.paths.push_back(std::move(path));
    }
    return rules;
}
