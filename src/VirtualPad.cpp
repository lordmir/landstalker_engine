#include "VirtualPad.h"

#include <deque>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif

namespace
{
    unsigned int held = 0;
    unsigned int pressed = 0; // Pressed since the last tick, whether or not still held
    std::deque<VirtualPad::Command> commands;
    // More than anyone could tap between two frames: a page gone wrong can't fill the memory
    constexpr std::size_t MAX_COMMANDS = 16;
}

void VirtualPad::SetButtons(unsigned int buttons)
{
    buttons &= ALL_BUTTONS;
    pressed |= buttons & ~held;
    held = buttons;
}

unsigned int VirtualPad::TakeButtons()
{
    const unsigned int buttons = held | pressed;
    pressed = 0;
    return buttons;
}

void VirtualPad::PushCommand(int command)
{
    if (command < static_cast<int>(Command::PREVIOUS_ROOM) || command > static_cast<int>(Command::DEBUG_MENU) ||
        commands.size() >= MAX_COMMANDS)
    {
        return;
    }
    commands.push_back(static_cast<Command>(command));
}

std::optional<VirtualPad::Command> VirtualPad::TakeCommand()
{
    if (commands.empty())
    {
        return std::nullopt;
    }
    const Command command = commands.front();
    commands.pop_front();
    return command;
}

#ifdef __EMSCRIPTEN__
// For the page: Module._dds520_set_pad(buttons) and Module._dds520_command(command)
extern "C"
{
    EMSCRIPTEN_KEEPALIVE void dds520_set_pad(unsigned int buttons)
    {
        VirtualPad::SetButtons(buttons);
    }

    EMSCRIPTEN_KEEPALIVE void dds520_command(int command)
    {
        VirtualPad::PushCommand(command);
    }
}
#endif
