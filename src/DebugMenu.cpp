#include "DebugMenu.h"

#include <algorithm>
#include <utility>

DebugMenu::DebugMenu(std::shared_ptr<const DebugMenuData> data_in) : data(std::move(data_in))
{
}

uint8_t DebugMenu::PadBits(bool up, bool down, bool left, bool right, bool b, bool c, bool a, bool start)
{
    return static_cast<uint8_t>((up ? 0x01 : 0) | (down ? 0x02 : 0) | (left ? 0x04 : 0) | (right ? 0x08 : 0) | (b ? 0x10 : 0) |
                                (c ? 0x20 : 0) | (a ? 0x40 : 0) | (start ? 0x80 : 0));
}

std::size_t DebugMenu::Count(const Level& level) const
{
    return level.menu ? data->menus[*level.menu].Count() : data->menus.size();
}

DebugMenu::Effect DebugMenu::Draw(const Level& level) const
{
    // The level's Open: OpenTextbox, its title, then the cursor's name or number
    Effect draw;
    draw.kind = Effect::Kind::DRAW;
    if (!level.menu)
    {
        // DebugMenuOpen: "DEBUG MENU", then DebugMenuStringTable's name
        draw.texts.push_back({data->title, std::nullopt});
        draw.texts.push_back({data->menus[level.cursor].name, std::nullopt});
        return draw;
    }
    const DebugMenuData::Menu& menu = data->menus[*level.menu];
    draw.texts.push_back({menu.title, std::nullopt});
    switch (menu.kind)
    {
    case DebugMenuData::Kind::MAP:
    case DebugMenuData::Kind::FLAG:
        // MapMenuOpen, FlagMenuOpen: the title's id + the cursor + 1 (option_names + the cursor)
        draw.texts.push_back({static_cast<uint16_t>(menu.option_names + level.cursor), std::nullopt});
        break;
    case DebugMenuData::Kind::SOUND:
    case DebugMenuData::Kind::MUSIC:
        // SoundMenuOpen, MusicMenuLoad: g_PrintNumericDwordValue cleared, its low byte the id (the
        // lists are bytes: DebugMenuData refuses more)
        draw.texts.push_back({menu.number, static_cast<uint32_t>(menu.options[level.cursor])});
        break;
    }
    return draw;
}

void DebugMenu::Enter(Level level, std::vector<Effect>& out)
{
    // JmpToDebugActionTableEntry: the open action, then clr.b g_DebugMenuButtons, clr.b
    // g_DebugMenuFlags
    levels.push_back(level);
    out.push_back(Draw(levels.back()));
    latch = 0;
    redraw = false;
    closed = false;
}

DebugMenu::Effect DebugMenu::CloseText()
{
    Effect effect;
    effect.kind = Effect::Kind::CLOSE_TEXT;
    return effect;
}

std::vector<DebugMenu::Effect> DebugMenu::Open()
{
    levels.clear();
    std::vector<Effect> out;
    if (!data || data->menus.empty())
    {
        closed = true;
        return out;
    }
    Enter(Level{}, out);
    return out;
}

void DebugMenu::RunEnter(std::vector<Effect>& out)
{
    Level& level = levels.back();
    if (!level.menu)
    {
        // DebugMenuEnter: the cursor's menu (DebugMenuJmpTable), the sound and music menus sending
        // SND_FadeOut first
        const std::size_t index = level.cursor;
        const DebugMenuData::Menu& menu = data->menus[index];
        if (menu.kind == DebugMenuData::Kind::SOUND || menu.kind == DebugMenuData::Kind::MUSIC)
        {
            Effect fade;
            fade.kind = Effect::Kind::SOUND;
            fade.sound = menu.fade_out;
            out.push_back(fade);
        }
        Enter(Level{index, 0}, out);
        return;
    }
    const DebugMenuData::Menu& menu = data->menus[*level.menu];
    Effect effect;
    switch (menu.kind)
    {
    case DebugMenuData::Kind::MAP:
        // MapMenuEnter: ClearTextbox, DBGF_CLOSE, then the warp
        out.push_back(CloseText());
        closed = true;
        effect.kind = Effect::Kind::WARP;
        effect.map = menu.maps[level.cursor];
        out.push_back(effect);
        break;
    case DebugMenuData::Kind::FLAG:
    {
        // FlagMenuEnter: ClearTextbox, DBGF_CLOSE; g_Flags' first bytes cleared; FlagMenuOpts'
        // flag negative (blt): none set, else FlagsToSet's from the first up to and including it
        // (cmp.w d1,d0; bne); then the room reloaded
        out.push_back(CloseText());
        closed = true;
        effect.kind = Effect::Kind::FLAGS;
        effect.clear_bytes = menu.clear_bytes;
        const uint16_t last = menu.options[level.cursor];
        if ((last & 0x8000) == 0)
        {
            for (const uint16_t flag : menu.to_set)
            {
                effect.set.push_back(flag);
                if (flag == last)
                {
                    break;
                }
            }
        }
        out.push_back(effect);
        break;
    }
    case DebugMenuData::Kind::SOUND:
    case DebugMenuData::Kind::MUSIC:
        // SoundMenuEnter, MusicMenuPlay: the id to the driver (SND_LoadFromD0); the menu stays
        effect.kind = Effect::Kind::SOUND;
        effect.sound = static_cast<uint8_t>(menu.options[level.cursor]);
        out.push_back(effect);
        break;
    }
}

std::vector<DebugMenu::Effect> DebugMenu::Poll(uint8_t pad)
{
    std::vector<Effect> out;
    if (closed || levels.empty())
    {
        return out;
    }
    // _pollInput: the newly pressed buttons, the latch the pad
    const auto pressed = static_cast<uint8_t>(pad & (pad ^ latch));
    latch = pad;
    if (pressed != 0)
    {
        // The highest bit (moveq #7,d0; btst; dbne) and its action
        int bit = 7;
        while (bit > 0 && !(pressed >> bit & 1))
        {
            --bit;
        }
        Level& level = levels.back();
        const std::size_t count = Count(level);
        switch (data->buttons[static_cast<std::size_t>(bit)])
        {
        case DebugMenuData::Button::NONE:
            break;
        case DebugMenuData::Button::NEXT:
            // IncrementVar: past the last, 0
            level.cursor = level.cursor + 1 >= count ? 0 : level.cursor + 1;
            redraw = true;
            break;
        case DebugMenuData::Button::PREVIOUS:
            // DecrementVar: before 0, the last
            level.cursor = level.cursor == 0 ? count - 1 : level.cursor - 1;
            redraw = true;
            break;
        case DebugMenuData::Button::EXIT:
            // The exits: ClearTextbox, DBGF_CLOSE
            out.push_back(CloseText());
            closed = true;
            break;
        case DebugMenuData::Button::ENTER:
            RunEnter(out);
            break;
        }
    }
    // _chkExit: the close flag ends every level's loop
    if (closed)
    {
        levels.clear();
        return out;
    }
    // The loop's next pass: the redraw first
    if (redraw)
    {
        out.push_back(Draw(levels.back()));
        redraw = false;
    }
    return out;
}
