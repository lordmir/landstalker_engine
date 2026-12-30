#ifndef _FLAG_SET_H_
#define _FLAG_SET_H_

#include <cstddef>
#include <cstdint>
#include <vector>

// A fixed number of numbered bits, as the game keeps its story flags, chest flags and rooms-visited
// flags: bit n is bit n & 7 of byte n >> 3 (btst #3,($FF1027) tests flag $13B). Its size is the
// archive's (GameStateRules), and doesn't change: an id past it is an error, never a new bit.
class FlagSet
{
public:
    // count: a whole number of bytes (count % 8 == 0), else std::invalid_argument
    explicit FlagSet(std::size_t count);

    std::size_t Count() const { return bytes.size() * 8; }
    // Each throws std::out_of_range for an id at or past Count()
    bool IsSet(uint16_t id) const;
    void Set(uint16_t id, bool value = true);
    void Clear(uint16_t id) { Set(id, false); }
    void Toggle(uint16_t id) { Set(id, !IsSet(id)); }

    // As the game's code reads and writes them (move.b (g_Flags+n)): byte index holds ids
    // index * 8 to index * 8 + 7, bit n holding id index * 8 + n. std::out_of_range past the end.
    std::size_t ByteCount() const { return bytes.size(); }
    uint8_t Byte(std::size_t index) const;
    void SetByte(std::size_t index, uint8_t value);
    // Bytes index and index + 1, big-endian as the 68000 reads a word: Byte(index) << 8 | Byte(index + 1)
    uint16_t Word(std::size_t index) const;

    // The ids set, in order
    std::vector<uint16_t> SetIds() const;

    // Same size and the same bits
    bool operator==(const FlagSet&) const = default;

private:
    std::vector<uint8_t> bytes;
};

#endif // _FLAG_SET_H_
