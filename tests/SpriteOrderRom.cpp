// sprite_order_rom_test: the engine's sort of the sprites (SortSpritesByDepth, src/SpriteOrder)
// against the game's own, each release's ROM's bytes run on the 68000 interpreter of the
// WaitForCondition oracle (conditions/m68k/Cpu.h), on the same sprite tables: random ones (boxes
// near and far, wrapping round and inside out, sprites standing on others in up to four levels,
// lists of 1 to 16) and room 179's (tests/SpriteOrder.cpp). Both as the engine sorts its own
// boxes (indices into every sprite's) and as RoomSession builds them (only the listed sprites',
// one standing on a sprite not listed pointing past their end).
//
// The routine is found in each ROM by its code, not its address (which differs between releases):
// _overlapOrderFix's start (lea (Player_X).l,a0; lea (g_SpriteDrawList).l,a2; moveq #14,d7; ...,
// spriterender.asm:879-893), whose two addresses the run uses; the _sortMain before it (bsr.s
// _overlapOrderFix; bsr.s _riderOrderFix; rts, :872-875), _riderOrderFix's start (lea
// (g_SpriteDrawList).l,a3; lea (Player_X).l,a1, :935-936); and SortSpritesByDepth (bra.w _sortMain,
// :838), which the run enters. The sprite struct's offsets are entity.inc's (X, Z, the hitbox,
// SpriteUnderneath). The list's 17th word (after 16 sprites) is $FFFF, as InitRoomSpriteGfx leaves
// it after a room of 16.
//
// Usage: sprite_order_rom_test <rom> [<rom> ...] (the six releases' ROMs, the user's: not run by
// ctest). Exits 1 if a check fails or a ROM's routine can't be found.
#include "Check.h"
#include "SpriteOrder.h"
#include "m68k/Cpu.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
    // A sprite as the routine reads it: its struct's X word (negative ends the first pass), Z, box,
    // and SpriteUnderneath (a struct offset, $FFFF for nothing)
    struct Sprite
    {
        uint16_t x_start = 0, x_end = 0, y_start = 0, y_end = 0, z = 0;
        uint16_t underneath = 0xFFFF;
        uint16_t x_word = 0;
    };
    constexpr uint16_t SLOT = 0x80; // SPRITE_SIZE
    constexpr uint32_t X = 0x00, Z = 0x12, HITBOX_X_START = 0x18, HITBOX_X_END = 0x1A, HITBOX_Y_START = 0x1C,
                       HITBOX_Y_END = 0x1E, SPRITE_UNDERNEATH = 0x30;
    constexpr std::size_t LIST_WORDS = 17;
    constexpr uint32_t RETURN_SENTINEL = 0xF00000; // No code lives there: the run ends at the rts to it
    constexpr long MAX_STEPS = 2000000;

    struct Routine
    {
        uint32_t entry = 0;      // SortSpritesByDepth
        uint32_t player_x = 0;   // Player_X, the sprite table
        uint32_t draw_list = 0;  // g_SpriteDrawList
    };

    uint32_t Long(const std::vector<uint8_t>& rom, std::size_t at)
    {
        return static_cast<uint32_t>(rom[at] << 24 | rom[at + 1] << 16 | rom[at + 2] << 8 | rom[at + 3]);
    }

    std::optional<Routine> Find(const std::vector<uint8_t>& rom)
    {
        // _overlapOrderFix: lea (abs).l,a0; lea (abs).l,a2; moveq #14,d7; movem.w d7,-(sp); movea.l
        // a2,a3; tst.w (a3)+; move.w (a2),d2; move.w (a3),d3; tst.w d2 (-1: either address)
        static const int PATTERN[] = {0x41, 0xF9, -1, -1, -1, -1, 0x45, 0xF9, -1, -1, -1, -1, 0x7E, 0x0E, 0x48, 0xA7,
                                      0x01, 0x00, 0x26, 0x4A, 0x4A, 0x5B, 0x34, 0x12, 0x36, 0x13, 0x4A, 0x42};
        constexpr std::size_t LENGTH = sizeof(PATTERN) / sizeof(PATTERN[0]);
        std::vector<std::size_t> found;
        for (std::size_t at = 6; at + LENGTH <= rom.size(); at += 2)
        {
            std::size_t k = 0;
            while (k < LENGTH && (PATTERN[k] < 0 || rom[at + k] == PATTERN[k]))
            {
                ++k;
            }
            if (k == LENGTH)
            {
                found.push_back(at);
            }
        }
        if (found.size() != 1)
        {
            std::printf("  _overlapOrderFix found %zu times\n", found.size());
            return std::nullopt;
        }
        const std::size_t overlap = found[0];
        Routine routine;
        routine.player_x = Long(rom, overlap + 2);
        routine.draw_list = Long(rom, overlap + 8);
        // _sortMain: bsr.s _overlapOrderFix; bsr.s _riderOrderFix; rts
        const std::size_t main = overlap - 6;
        const auto short_target = [&rom](std::size_t at) { return at + 2 + static_cast<int8_t>(rom[at + 1]); };
        if (rom[main] != 0x61 || short_target(main) != overlap || rom[main + 2] != 0x61 || rom[main + 4] != 0x4E ||
            rom[main + 5] != 0x75)
        {
            std::printf("  no _sortMain before _overlapOrderFix\n");
            return std::nullopt;
        }
        const std::size_t rider = short_target(main + 2);
        if (rider + 12 > rom.size() || rom[rider] != 0x47 || rom[rider + 1] != 0xF9 || Long(rom, rider + 2) != routine.draw_list ||
            rom[rider + 6] != 0x43 || rom[rider + 7] != 0xF9 || Long(rom, rider + 8) != routine.player_x)
        {
            std::printf("  _riderOrderFix doesn't start as it should\n");
            return std::nullopt;
        }
        // SortSpritesByDepth: bra.w _sortMain, shortly before it
        for (std::size_t at = main - 2; at + 0x100 > main && at >= 2; at -= 2)
        {
            const auto displacement = static_cast<int16_t>(rom[at + 2] << 8 | rom[at + 3]);
            if (rom[at] == 0x60 && rom[at + 1] == 0x00 && at + 2 + displacement == main)
            {
                routine.entry = static_cast<uint32_t>(at);
                return routine;
            }
        }
        std::printf("  no bra.w _sortMain\n");
        return std::nullopt;
    }

    // The ROM, and 64 KB of work RAM at $FF0000
    struct Bus : m68k::Bus
    {
        const std::vector<uint8_t>& rom;
        std::vector<uint8_t> ram = std::vector<uint8_t>(0x10000, 0);
        explicit Bus(const std::vector<uint8_t>& rom_) : rom(rom_) {}
        uint32_t Read(uint32_t address, int size) override
        {
            uint32_t value = 0;
            for (int i = 0; i < size; ++i)
            {
                const uint32_t at = (address + static_cast<uint32_t>(i)) & 0xFFFFFF;
                value = value << 8 | (at >= 0xFF0000 ? ram[at & 0xFFFF] : at < rom.size() ? rom[at] : 0);
            }
            return value;
        }
        void Write(uint32_t address, int size, uint32_t value) override
        {
            for (int i = size - 1; i >= 0; --i)
            {
                const uint32_t at = (address + static_cast<uint32_t>(i)) & 0xFFFFFF;
                if (at < 0xFF0000)
                {
                    throw std::runtime_error("write outside work RAM");
                }
                ram[at & 0xFFFF] = static_cast<uint8_t>(value);
                value >>= 8;
            }
        }
        void Word(uint32_t address, uint16_t value) { Write(address, 2, value); }
    };

    // The game's order of the listed slots (front first), or none if it didn't return
    std::optional<std::vector<int>> RunRom(m68k::Program& program, const Routine& routine, const std::vector<Sprite>& table,
                                           const std::vector<int>& slots)
    {
        Bus bus(program.Rom());
        for (std::size_t s = 0; s < table.size(); ++s)
        {
            const uint32_t base = routine.player_x + static_cast<uint32_t>(s) * SLOT;
            bus.Word(base + X, table[s].x_word);
            bus.Word(base + Z, table[s].z);
            bus.Word(base + HITBOX_X_START, table[s].x_start);
            bus.Word(base + HITBOX_X_END, table[s].x_end);
            bus.Word(base + HITBOX_Y_START, table[s].y_start);
            bus.Word(base + HITBOX_Y_END, table[s].y_end);
            bus.Word(base + SPRITE_UNDERNEATH, table[s].underneath);
        }
        for (std::size_t i = 0; i < LIST_WORDS; ++i)
        {
            bus.Word(routine.draw_list + static_cast<uint32_t>(2 * i), i < slots.size() ? static_cast<uint16_t>(slots[i] * SLOT) : 0xFFFF);
        }
        m68k::Cpu cpu(program, bus);
        cpu.a[7] = 0xFFFE00;
        cpu.Push(RETURN_SENTINEL, 4);
        cpu.pc = routine.entry;
        for (long steps = 0; cpu.pc != RETURN_SENTINEL; ++steps)
        {
            if (steps == MAX_STEPS)
            {
                return std::nullopt;
            }
            cpu.Step();
        }
        std::vector<int> order;
        for (std::size_t i = 0; i < slots.size(); ++i)
        {
            const auto word = static_cast<uint16_t>(bus.Read(routine.draw_list + static_cast<uint32_t>(2 * i), 2));
            order.push_back(word == 0xFFFF ? -1 : word / SLOT);
        }
        return order;
    }

    SpriteHitbox ToBox(const Sprite& sprite)
    {
        SpriteHitbox box;
        box.x_start = sprite.x_start;
        box.x_end = sprite.x_end;
        box.y_start = sprite.y_start;
        box.y_end = sprite.y_end;
        box.z = sprite.z;
        box.underneath = sprite.underneath == 0xFFFF ? -1 : sprite.underneath / SLOT;
        return box;
    }

    // SortSpritesByDepth on every sprite's box, the list the listed slots
    std::vector<int> EngineAll(const std::vector<Sprite>& table, const std::vector<int>& slots)
    {
        std::vector<SpriteHitbox> boxes;
        for (const Sprite& sprite : table)
        {
            boxes.push_back(ToBox(sprite));
        }
        std::vector<std::size_t> order(slots.begin(), slots.end());
        SortSpritesByDepth(order, boxes);
        return std::vector<int>(order.begin(), order.end());
    }

    // As RoomSession builds them: the listed sprites' boxes alone
    std::vector<int> EngineListed(const std::vector<Sprite>& table, const std::vector<int>& slots)
    {
        std::vector<int> place(table.size(), -1);
        for (std::size_t k = 0; k < slots.size(); ++k)
        {
            place[static_cast<std::size_t>(slots[k])] = static_cast<int>(k);
        }
        std::vector<SpriteHitbox> boxes;
        for (const int slot : slots)
        {
            SpriteHitbox box = ToBox(table[static_cast<std::size_t>(slot)]);
            if (box.underneath >= 0)
            {
                const int listed = place[static_cast<std::size_t>(box.underneath)];
                box.underneath = listed >= 0 ? listed : static_cast<int>(slots.size());
            }
            boxes.push_back(box);
        }
        std::vector<std::size_t> order(slots.size());
        for (std::size_t k = 0; k < order.size(); ++k)
        {
            order[k] = k;
        }
        SortSpritesByDepth(order, boxes);
        std::vector<int> out;
        for (const std::size_t k : order)
        {
            out.push_back(slots[k]);
        }
        return out;
    }

    // A fixed sequence of numbers (the same on every platform)
    struct Random
    {
        uint32_t seed = 12345;
        uint32_t Below(uint32_t n)
        {
            seed = seed * 1103515245u + 12345u;
            return (seed >> 8) % n;
        }
        int Between(int low, int high) { return low + static_cast<int>(Below(static_cast<uint32_t>(high - low + 1))); }
    };

    // 16 sprites: boxes in a small space (overlapping), a middling one or a large one, or wrapping
    // round $FFFF; some inside out, some flat; z mostly multiples of 16. Sprites stand only on those
    // of a lower level, so on none in a ring (the game would go round for ever).
    std::vector<Sprite> RandomTable(Random& random)
    {
        const int mode = random.Between(0, 3);
        std::vector<Sprite> table(16);
        std::vector<int> level(table.size());
        for (std::size_t s = 0; s < table.size(); ++s)
        {
            Sprite& sprite = table[s];
            const int span = mode == 0 ? 40 : mode == 1 ? 200 : 4000;
            const auto base = static_cast<uint16_t>(mode == 3 ? 0xFFF0 : 0);
            sprite.x_start = static_cast<uint16_t>(base + random.Between(0, span));
            sprite.x_end = static_cast<uint16_t>(sprite.x_start + (random.Below(6) == 0 ? random.Between(0, 3) : random.Between(2, 30)));
            sprite.y_start = static_cast<uint16_t>(base + random.Between(0, span));
            sprite.y_end = static_cast<uint16_t>(sprite.y_start + (random.Below(6) == 0 ? random.Between(0, 3) : random.Between(2, 30)));
            if (random.Below(21) == 0)
            {
                std::swap(sprite.x_start, sprite.x_end);
            }
            sprite.z = static_cast<uint16_t>(random.Below(4) == 0 ? random.Between(0, 0xFFFF) : 16 * random.Between(0, 4));
            sprite.x_word = static_cast<uint16_t>(random.Between(0, 0x7FFF));
            level[s] = random.Between(0, 3);
        }
        for (std::size_t s = 0; s < table.size(); ++s)
        {
            if (random.Below(3) == 0)
            {
                std::vector<std::size_t> lower;
                for (std::size_t u = 0; u < table.size(); ++u)
                {
                    if (level[u] < level[s])
                    {
                        lower.push_back(u);
                    }
                }
                if (!lower.empty())
                {
                    table[s].underneath = static_cast<uint16_t>(lower[random.Below(static_cast<uint32_t>(lower.size()))] * SLOT);
                }
            }
        }
        return table;
    }

    std::string Describe(const std::vector<int>& order)
    {
        std::string text;
        for (const int slot : order)
        {
            text += " " + std::to_string(slot);
        }
        return text;
    }

    struct Rom
    {
        std::string path;
        std::vector<uint8_t> bytes;
        Routine routine;
    };

    // The game's order and the engine's (both ways) the same, on every ROM
    bool Compare(const std::vector<Rom>& roms, const std::vector<std::unique_ptr<m68k::Program>>& programs, const std::vector<Sprite>& table,
                 const std::vector<int>& slots, const char* what)
    {
        const std::vector<int> all = EngineAll(table, slots);
        const std::vector<int> listed = EngineListed(table, slots);
        bool same = all == listed;
        CHECK(same);
        for (std::size_t r = 0; r < roms.size(); ++r)
        {
            const auto game = RunRom(*programs[r], roms[r].routine, table, slots);
            CHECK(game.has_value());
            const bool agree = game && *game == all;
            CHECK(agree);
            if (!agree || !same)
            {
                std::printf("%s, %s: list%s: game%s, engine%s (listed alone%s)\n", roms[r].path.c_str(), what,
                            Describe(slots).c_str(), game ? Describe(*game).c_str() : " (no return)", Describe(all).c_str(),
                            Describe(listed).c_str());
            }
            same = same && agree;
        }
        return same;
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::printf("Usage: sprite_order_rom_test <rom> [<rom> ...]\n");
        return 1;
    }
    std::vector<Rom> roms;
    for (int i = 1; i < argc; ++i)
    {
        Rom rom;
        rom.path = argv[i];
        std::ifstream file(rom.path, std::ios::binary);
        rom.bytes.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        std::printf("%s: %zu bytes\n", rom.path.c_str(), rom.bytes.size());
        const auto routine = Find(rom.bytes);
        CHECK(routine.has_value());
        if (!routine)
        {
            std::printf("%s: no SortSpritesByDepth found\n", rom.path.c_str());
            return 1;
        }
        rom.routine = *routine;
        std::printf("  SortSpritesByDepth at $%06X (sprites at $%06X, list at $%06X)\n", rom.routine.entry, rom.routine.player_x,
                    rom.routine.draw_list);
        roms.push_back(std::move(rom));
    }
    // (A Program keeps a pointer to itself: each stays where it is made)
    std::vector<std::unique_ptr<m68k::Program>> programs;
    for (const Rom& rom : roms)
    {
        programs.push_back(std::make_unique<m68k::Program>(rom.bytes));
    }

    // Room 179's ten sprites (tests/SpriteOrder.cpp, CheckRoom179Platforms): the game's seven, and all
    const std::vector<Sprite> room179{
        {451, 465, 435, 449, 80, 0xFFFF, 28}, {321, 335, 449, 463, 80, 0xFFFF, 20}, {465, 495, 353, 383, 72, 0xFFFF, 30},
        {369, 383, 513, 527, 80, 0xFFFF, 23}, {433, 447, 449, 463, 80, 0xFFFF, 27}, {497, 511, 513, 527, 80, 0xFFFF, 31},
        {289, 303, 545, 559, 48, 0xFFFF, 18}, {289, 303, 481, 495, 112, 0xFFFF, 18}, {305, 319, 481, 495, 112, 0xFFFF, 19},
        {689, 719, 385, 415, 16, 0xFFFF, 43}};
    Compare(roms, programs, room179, {0, 1, 2, 3, 4, 5, 8}, "room 179");
    Compare(roms, programs, room179, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9}, "room 179, all");

    Random random;
    constexpr int CASES = 20000;
    int agreed = 0, reordered = 0, full = 0, riding = 0;
    for (int c = 0; c < CASES; ++c)
    {
        const std::vector<Sprite> table = RandomTable(random);
        // The player, then some of the others in slot order (ProjectAllSprites); on every eighth
        // case the first count of them, often all 16
        const auto count = static_cast<std::size_t>(c % 8 == 0 && random.Below(2) == 0 ? 16 : random.Between(1, 16));
        std::vector<int> slots{0};
        for (int s = 1; s < 16 && slots.size() < count; ++s)
        {
            if (c % 8 == 0 || random.Below(4) != 0)
            {
                slots.push_back(s);
            }
        }
        agreed += Compare(roms, programs, table, slots, ("case " + std::to_string(c)).c_str());
        reordered += EngineAll(table, slots) != slots;
        full += slots.size() == 16;
        bool rides = false;
        for (const int slot : slots)
        {
            rides = rides || table[static_cast<std::size_t>(slot)].underneath != 0xFFFF;
        }
        riding += rides;
    }
    CHECK_EQ(agreed, CASES);
    CHECK(reordered > CASES / 2 && full > CASES / 20 && riding > CASES / 2);
    std::printf("%d cases on %zu ROMs: %d agree (%d reordered, %d of 16 sprites, %d with riders)\n", CASES, roms.size(), agreed,
                reordered, full, riding);
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
