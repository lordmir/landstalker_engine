#include "DebugMenuData.h"

#include <yaml-cpp/yaml.h>

#include <set>
#include <stdexcept>

namespace
{
    long long Number(const YAML::Node& node, long long maximum, const std::string& what)
    {
        long long value = 0;
        if (!node || !node.IsScalar() || !YAML::convert<long long>::decode(node, value) || value < 0 || value > maximum)
        {
            throw std::runtime_error(what + " must be a number from 0 to " + std::to_string(maximum));
        }
        return value;
    }

    std::vector<uint16_t> Numbers(const YAML::Node& node, long long maximum, const std::string& what)
    {
        if (!node || !node.IsSequence() || node.size() == 0)
        {
            throw std::runtime_error(what + " must be a list of numbers");
        }
        std::vector<uint16_t> out;
        for (const auto& n : node)
        {
            out.push_back(static_cast<uint16_t>(Number(n, maximum, what)));
        }
        return out;
    }
}

DebugMenuData ParseDebugMenu(const YAML::Node& root, const std::string& where)
{
    const auto fail = [&](const std::string& what) { return std::runtime_error(where + ": " + what); };
    try
    {
        if (!root || !root.IsMap())
        {
            throw std::runtime_error("must be a map");
        }
        for (const auto& entry : root)
        {
            const auto key = entry.first.as<std::string>();
            if (key != "title" && key != "buttons" && key != "menus")
            {
                throw std::runtime_error("has an unknown key '" + key + "'");
            }
        }
        DebugMenuData data;
        data.title = static_cast<uint16_t>(Number(root["title"], 0xFFFF, "title"));
        const YAML::Node buttons = root["buttons"];
        if (!buttons || !buttons.IsSequence() || buttons.size() != DebugMenuData::BUTTON_COUNT)
        {
            throw std::runtime_error("buttons must be a list of 8 actions");
        }
        for (std::size_t i = 0; i < data.buttons.size(); ++i)
        {
            const std::string name = buttons[i].IsScalar() ? buttons[i].Scalar() : std::string();
            if (name == "none") data.buttons[i] = DebugMenuData::Button::NONE;
            else if (name == "enter") data.buttons[i] = DebugMenuData::Button::ENTER;
            else if (name == "exit") data.buttons[i] = DebugMenuData::Button::EXIT;
            else if (name == "next") data.buttons[i] = DebugMenuData::Button::NEXT;
            else if (name == "previous") data.buttons[i] = DebugMenuData::Button::PREVIOUS;
            else throw std::runtime_error("buttons[" + std::to_string(i) + "] must be none, enter, exit, next or previous");
        }
        const YAML::Node menus = root["menus"];
        if (!menus || !menus.IsSequence())
        {
            throw std::runtime_error("menus must be a list");
        }
        std::set<DebugMenuData::Kind> kinds;
        for (std::size_t i = 0; i < menus.size(); ++i)
        {
            const std::string at = "menus[" + std::to_string(i) + "]";
            const YAML::Node m = menus[i];
            if (!m.IsMap())
            {
                throw std::runtime_error(at + " must be a map");
            }
            DebugMenuData::Menu menu;
            const std::string kind = m["kind"] && m["kind"].IsScalar() ? m["kind"].Scalar() : std::string();
            std::set<std::string> keys = {"kind", "name", "title", "options"};
            if (kind == "map") { menu.kind = DebugMenuData::Kind::MAP; keys.insert("option_names"); }
            else if (kind == "flag") { menu.kind = DebugMenuData::Kind::FLAG; keys.insert({"option_names", "clear_bytes", "to_set"}); }
            else if (kind == "sound") { menu.kind = DebugMenuData::Kind::SOUND; keys.insert({"number", "fade_out"}); }
            else if (kind == "music") { menu.kind = DebugMenuData::Kind::MUSIC; keys.insert({"number", "fade_out"}); }
            else throw std::runtime_error(at + ".kind must be map, flag, sound or music");
            if (!kinds.insert(menu.kind).second)
            {
                throw std::runtime_error("menus has " + kind + " twice");
            }
            for (const auto& entry : m)
            {
                const auto key = entry.first.as<std::string>();
                if (keys.count(key) == 0)
                {
                    throw std::runtime_error(at + " has an unknown key '" + key + "'");
                }
            }
            menu.name = static_cast<uint16_t>(Number(m["name"], 0xFFFF, at + ".name"));
            menu.title = static_cast<uint16_t>(Number(m["title"], 0xFFFF, at + ".title"));
            switch (menu.kind)
            {
            case DebugMenuData::Kind::MAP:
            {
                menu.option_names = static_cast<uint16_t>(Number(m["option_names"], 0xFFFF, at + ".option_names"));
                const YAML::Node options = m["options"];
                if (!options || !options.IsSequence() || options.size() == 0)
                {
                    throw std::runtime_error(at + ".options must be a list of { room, x, y }");
                }
                for (const auto& o : options)
                {
                    if (!o.IsMap() || o.size() != 3)
                    {
                        throw std::runtime_error(at + ".options must be a list of { room, x, y }");
                    }
                    menu.maps.push_back({static_cast<uint16_t>(Number(o["room"], 0xFFFF, at + ".options' room")),
                                         static_cast<uint8_t>(Number(o["x"], 0xFF, at + ".options' x")),
                                         static_cast<uint8_t>(Number(o["y"], 0xFF, at + ".options' y"))});
                }
                break;
            }
            case DebugMenuData::Kind::FLAG:
                menu.option_names = static_cast<uint16_t>(Number(m["option_names"], 0xFFFF, at + ".option_names"));
                menu.clear_bytes = static_cast<uint16_t>(Number(m["clear_bytes"], 0xFFFF, at + ".clear_bytes"));
                menu.options = Numbers(m["options"], 0xFFFF, at + ".options");
                menu.to_set = Numbers(m["to_set"], 0xFFFF, at + ".to_set");
                break;
            case DebugMenuData::Kind::SOUND:
            case DebugMenuData::Kind::MUSIC:
                menu.number = static_cast<uint16_t>(Number(m["number"], 0xFFFF, at + ".number"));
                menu.fade_out = static_cast<uint8_t>(Number(m["fade_out"], 0xFF, at + ".fade_out"));
                menu.options = Numbers(m["options"], 0xFF, at + ".options");
                break;
            }
            data.menus.push_back(menu);
        }
        if (data.menus.empty())
        {
            throw std::runtime_error("menus must give a menu or more");
        }
        return data;
    }
    catch (const YAML::Exception& e)
    {
        throw fail(e.what());
    }
    catch (const std::runtime_error& e)
    {
        throw fail(e.what());
    }
}
