#include "StateDump.h"

#include "GameRules.h"

#include <array>
#include <cstdio>
#include <sstream>

namespace
{
    std::string Hex(unsigned value, int digits)
    {
        char text[16];
        std::snprintf(text, sizeof(text), "0x%0*X", digits, value);
        return text;
    }

    // A name as a comment: on one line
    std::string Comment(const std::string& name)
    {
        if (name.empty())
        {
            return {};
        }
        std::string line = name;
        for (char& c : line)
        {
            if (c == '\n' || c == '\r')
            {
                c = ' ';
            }
        }
        return "  # " + line;
    }

    std::string Named(const std::function<std::string(uint16_t)>& names, uint16_t id)
    {
        return names ? Comment(names(id)) : std::string();
    }

    const char* FacingName(Facing facing)
    {
        switch (facing)
        {
        case Facing::NORTH_EAST: return "NE";
        case Facing::SOUTH_EAST: return "SE";
        case Facing::SOUTH_WEST: return "SW";
        case Facing::NORTH_WEST: return "NW";
        }
        return "?";
    }

    void IdList(std::ostream& out, const char* key, const FlagSet& set, int digits)
    {
        out << key << ": [";
        const char* separator = "";
        for (const uint16_t id : set.SetIds())
        {
            out << separator << Hex(id, digits);
            separator = ", ";
        }
        out << "]\n";
    }
}

std::string DumpState(const GameState& state, const FlagNames& flag_names, const DumpNames& names)
{
    std::ostringstream out;
    out << "# The game state (DumpState)\n";

    const StateLocation& at = state.location;
    out << "location: {room: " << Hex(at.room, 3) << ", x: " << Hex(static_cast<unsigned>(at.position.x), 2)
        << ", y: " << Hex(static_cast<unsigned>(at.position.y), 2) << ", sub_x: " << at.position.sub_x << ", sub_y: " << at.position.sub_y
        << ", z: " << Hex(static_cast<unsigned>(at.position.z), 4) << ", facing: " << FacingName(at.position.facing) << "}"
        << Named(names.room, at.room) << "\n";
    out << "original_room: " << Hex(state.original_room, 3) << Named(names.room, state.original_room) << "\n";
    out << "health: " << Hex(state.health, 4) << "  # " << GameRules::DisplayedHearts(state.health) << " hearts\n";
    out << "max_health: " << Hex(state.max_health, 4) << "  # " << GameRules::DisplayedHearts(state.max_health)
        << " hearts\n";
    out << "gold: " << state.gold << "\n";
    out << "status: " << Hex(state.status, 2) << "\n";
    out << "play_frames: " << state.play_frames << "\n";

    out << "equipped:\n";
    static constexpr std::array<const char*, 4> SLOTS = {"sword", "armour", "boots", "ring"};
    for (std::size_t slot = 0; slot < SLOTS.size(); ++slot)
    {
        out << "  " << SLOTS[slot] << ": ";
        if (const auto& item = state.equipped[slot])
        {
            out << Hex(*item, 2) << Named(names.item, *item) << "\n";
        }
        else
        {
            out << "~\n";
        }
    }

    out << "inventory:  # item: count, for each item carried\n";
    for (std::size_t item = 0; item < state.inventory.Count(); ++item)
    {
        const auto id = static_cast<uint16_t>(item);
        if (state.inventory.HasCarried(id))
        {
            out << "  " << Hex(id, 2) << ": " << state.inventory.Quantity(id) << Named(names.item, id) << "\n";
        }
    }

    out << "flags:  # set\n";
    for (const uint16_t id : state.flags.SetIds())
    {
        const auto name = flag_names.find(id);
        out << "  - " << Hex(id, 3) << (name != flag_names.end() ? Comment(name->second) : std::string()) << "\n";
    }
    out << "flag_bytes:  # every byte of the flags that isn't 0\n";
    for (std::size_t byte = 0; byte < state.flags.ByteCount(); ++byte)
    {
        if (const uint8_t value = state.flags.Byte(byte))
        {
            out << "  " << Hex(static_cast<unsigned>(byte), 2) << ": " << Hex(value, 2) << "\n";
        }
    }
    IdList(out, "chests", state.chests, 3);
    IdList(out, "rooms_visited", state.rooms_visited, 3);
    // The engine's declared values, by key, where any differs from its declaration's start
    const auto values = [](const GameState::Values& map)
    {
        std::string text;
        for (const auto& [key, value] : map)
        {
            text += (text.empty() ? "" : ", ") + key + ": " + std::to_string(value);
        }
        return "{" + text + "}";
    };
    if (!state.values.empty())
    {
        out << "values: " << values(state.values) << "\n";
    }

    out << "transient: {sword_charge: " << Hex(state.transient.sword_charge, 4)
        << ", temp_health: " << Hex(state.transient.temp_health, 4)
        << ", menu_locked: " << (state.transient.menu_locked ? "true" : "false");
    if (state.transient.item_being_used != 0)
    {
        out << ", item_being_used: " << Hex(state.transient.item_being_used, 2);
    }
    // Friday's animation, when she is animating or shown
    const auto& friday = state.transient.friday;
    if (friday.current != 0 || friday.y != 0)
    {
        out << ", friday: {current: " << Hex(friday.current, 2) << ", next: " << Hex(friday.next, 2)
            << ", framecount: " << Hex(friday.framecount, 2) << ", x: " << Hex(friday.x, 4) << ", y: " << Hex(friday.y, 4) << "}";
    }
    if (!state.transient.values.empty())
    {
        out << ", values: " << values(state.transient.values);
    }
    if (!state.transient.room_values.empty())
    {
        out << ", room_values: " << values(state.transient.room_values);
    }
    out << "}\n";
    return out.str();
}
