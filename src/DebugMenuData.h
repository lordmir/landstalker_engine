#ifndef _DEBUG_MENU_DATA_H_
#define _DEBUG_MENU_DATA_H_

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace YAML
{
class Node;
}

// The debug menu (state/debug_menu.yaml, liblandstalker's SpriteData::GetDebugMenuYaml): what
// misc/debugmenu.asm's routines and lists keep. The top menu shows title, then the cursor's menu
// name; each menu shows its title, then its option: a string (map and flag: option_names + the
// cursor) or the number string with the option's id (sound and music).
struct DebugMenuData
{
    // _buttonActions: what the highest newly pressed button runs (JmpToDebugActionTableEntry)
    enum class Button
    {
        NONE,
        ENTER,
        EXIT,
        NEXT,
        PREVIOUS,
    };
    // The pad's bits, as g_Controller1State holds them (Up, Down, Left, Right, B, C, A, Start)
    static constexpr int BUTTON_COUNT = 8;
    enum class Kind
    {
        MAP,
        FLAG,
        SOUND,
        MUSIC,
    };
    struct Map
    {
        uint16_t room = 0;
        uint8_t x = 0;
        uint8_t y = 0;
    };
    struct Menu
    {
        Kind kind = Kind::MAP;
        uint16_t name = 0;  // In the top menu
        uint16_t title = 0; // Its own
        uint16_t option_names = 0; // Map, flag: the first option's string
        uint16_t number = 0;       // Sound, music: the string printing the option's id
        uint8_t fade_out = 0;      // Sound, music: the sound command sent as it opens (SND_FadeOut)
        std::vector<Map> maps;          // Map
        std::vector<uint16_t> options;  // Flag: the last flag set (negative: none); sound, music: ids
        uint16_t clear_bytes = 0;       // Flag: the bytes of g_Flags cleared first
        std::vector<uint16_t> to_set;   // Flag: the flags set in order, up to the option's
        // The options' count: the cursor wraps within it
        std::size_t Count() const { return kind == Kind::MAP ? maps.size() : options.size(); }
    };
    uint16_t title = 0;
    std::array<Button, BUTTON_COUNT> buttons{};
    std::vector<Menu> menus; // The top menu's, in its order
};

// The menu in a parsed debug_menu.yaml. Throws, naming where and what, unless it is the format
// (docs/assets_format.md): a menu of each kind, each with an option or more.
DebugMenuData ParseDebugMenu(const YAML::Node& root, const std::string& where);

#endif // _DEBUG_MENU_DATA_H_
