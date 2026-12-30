#ifndef _DEBUG_MENU_H_
#define _DEBUG_MENU_H_

#include "DebugMenuData.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

// The game's debug menu (misc/debugmenu.asm) as logic, over the menu's data (state/debug_menu.yaml):
// what it draws, and what it does, poll by poll. Free of the session: RoomSession runs it (the
// text, the sounds, the warp and the flags).
//
// The top menu and each menu are JmpToDebugActionTableEntry's loop: drawn as they open (their
// Open: OpenTextbox, then the title and the option), the button latch (g_DebugMenuButtons) and the
// flags (g_DebugMenuFlags) then cleared; each poll (_pollInput, a frame) takes the pad's newly
// pressed buttons (pad & (pad ^ latch)), the latch the pad, and runs the highest one's action
// (_buttonActions: Up, Down, Left, Right, B, C, A, Start from bit 0): next and previous wrap the
// cursor (IncrementVar, DecrementVar) and ask for a redraw, which comes before the next poll;
// enter opens the cursor's menu (from the top) or runs its option; exit closes the textbox and
// sets the close flag. The flags are shared: a menu's close closes the top menu too, and as the
// latch is cleared, not seeded, as each menu opens, a button held as it opens is a new press at
// its first poll (a held A goes on into the map menu and warps to its first map).
class DebugMenu
{
public:
    // A string the menu prints: a main string by id, and the number it prints (the number string)
    struct Text
    {
        uint16_t string_id = 0;
        std::optional<uint32_t> number;
        bool operator==(const Text&) const = default;
    };
    // What a poll (or the open) does, in order
    struct Effect
    {
        enum class Kind
        {
            DRAW,        // OpenTextbox (the box cleared, opened if it isn't), then texts printed
            CLOSE_TEXT,  // ClearTextbox
            SOUND,       // A sound command (trap #0: SND_FadeOut, an effect or a track by id)
            WARP,        // MapMenuEnter: the map's room and cell
            FLAGS,       // FlagMenuEnter: flags cleared and set, the room reloaded
        };
        Kind kind = Kind::DRAW;
        std::vector<Text> texts;     // DRAW
        uint8_t sound = 0;           // SOUND
        DebugMenuData::Map map;      // WARP
        // FLAGS: g_Flags' first clear_bytes bytes cleared, then each of set set in order
        uint16_t clear_bytes = 0;
        std::vector<uint16_t> set;
        bool operator==(const Effect& other) const
        {
            return kind == other.kind && texts == other.texts && sound == other.sound && map.room == other.map.room &&
                   map.x == other.map.x && map.y == other.map.y && clear_bytes == other.clear_bytes && set == other.set;
        }
    };

    explicit DebugMenu(std::shared_ptr<const DebugMenuData> data);

    // DebugMenu: the top menu opened (drawn), its cursor 0
    std::vector<Effect> Open();
    // A _pollInput on the pad (g_Controller1State's bits: Up, Down, Left, Right, B, C, A, Start
    // from bit 0), its action run, and the redraw it asks for. Nothing once closed.
    std::vector<Effect> Poll(uint8_t pad);
    // The close flag is set: the menu (every level) is over
    bool Closed() const { return closed; }
    // The open menus, the top's first: the menu's index (none for the top) and its cursor
    struct Level
    {
        std::optional<std::size_t> menu;
        std::size_t cursor = 0;
    };
    const std::vector<Level>& Levels() const { return levels; }
    uint8_t Latch() const { return latch; }

    // The pad's bits as the game holds them (Up, Down, Left, Right, B, C, A, Start from bit 0)
    static uint8_t PadBits(bool up, bool down, bool left, bool right, bool b, bool c, bool a, bool start);

private:
    std::size_t Count(const Level& level) const;
    // A level's Open action: its texts
    Effect Draw(const Level& level) const;
    // JmpToDebugActionTableEntry's start: the level drawn, the latch and the flags cleared
    void Enter(Level level, std::vector<Effect>& out);
    void RunEnter(std::vector<Effect>& out);
    static Effect CloseText();

    std::shared_ptr<const DebugMenuData> data;
    std::vector<Level> levels;
    uint8_t latch = 0;   // g_DebugMenuButtons
    bool redraw = false; // g_DebugMenuFlags: DBGF_REDRAW
    bool closed = false; // DBGF_CLOSE
};

#endif // _DEBUG_MENU_H_
