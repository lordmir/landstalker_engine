#include "FlagSet.h"

#include <stdexcept>
#include <string>

namespace
{
    std::size_t CheckedCount(std::size_t count)
    {
        if (count % 8 != 0)
        {
            throw std::invalid_argument("A flag set holds whole bytes: " + std::to_string(count) + " flags");
        }
        return count / 8;
    }
}

FlagSet::FlagSet(std::size_t count)
    : bytes(CheckedCount(count), 0)
{
}

bool FlagSet::IsSet(uint16_t id) const
{
    return (Byte(id >> 3) >> (id & 7)) & 1;
}

void FlagSet::Set(uint16_t id, bool value)
{
    const uint8_t mask = static_cast<uint8_t>(1 << (id & 7));
    const uint8_t byte = Byte(id >> 3);
    SetByte(id >> 3, static_cast<uint8_t>(value ? byte | mask : byte & ~mask));
}

uint8_t FlagSet::Byte(std::size_t index) const
{
    if (index >= bytes.size())
    {
        throw std::out_of_range("Flag byte " + std::to_string(index) + " is past the " + std::to_string(bytes.size()) +
                                " bytes there are");
    }
    return bytes[index];
}

void FlagSet::SetByte(std::size_t index, uint8_t value)
{
    Byte(index); // Range check
    bytes[index] = value;
}

uint16_t FlagSet::Word(std::size_t index) const
{
    return static_cast<uint16_t>(Byte(index) << 8 | Byte(index + 1));
}

std::vector<uint16_t> FlagSet::SetIds() const
{
    std::vector<uint16_t> ids;
    for (std::size_t i = 0; i < Count(); ++i)
    {
        if ((bytes[i >> 3] >> (i & 7)) & 1)
        {
            ids.push_back(static_cast<uint16_t>(i));
        }
    }
    return ids;
}
