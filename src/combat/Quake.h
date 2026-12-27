#ifndef _COMBAT_QUAKE_H_
#define _COMBAT_QUAKE_H_

#include "../GameRandom.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

struct CombatRules;

// (CB11) The Gaia Sword's quake (combat.asm, "CB" below): GaiaEffect's set piece after
// _ScreenQuakeAttack, RunQuakeEffect's debris in the sprite table's free entries, the screen's
// shake, by combat.yaml's quake section. The debris and the shake are the game's to the word; the
// session runs GaiaEffect's VBlank waits around them (RoomSession's QUAKE step).
namespace combat
{
    struct QuakeRules
    {
        // GaiaEffect: the sword equipped while it runs (its tiles at $F180, its colours), its rumble
        uint8_t sword = 0;
        uint8_t rumble_sound = 0;
        // RunQuakeEffect: the sprite table's entries from 16 it searches for a free one (Y word 0),
        // the debris it takes at most (the dbf count's cap, + 1)
        uint16_t debris_entries = 0;
        uint16_t debris_max = 0;
        // InitQuakeDebris: the rock tiles (the first, the step, how many, the step back after them),
        // where a piece starts (Y Random(y_range) - y_above, X Random(x_range) + x_left), the wave
        // marker's start (the last piece's Y), the shake (QuakeScreenShake's d4)
        uint16_t rock_tile = 0;
        uint16_t rock_step = 0;
        uint8_t rock_count = 0;
        uint16_t rock_back = 0;
        uint16_t y_range = 0;
        uint16_t y_above = 0;
        uint16_t x_range = 0;
        uint16_t x_left = 0;
        uint16_t wave_start = 0;
        uint16_t shake = 0;
        // UpdateQuakeDebris: the falls (fall_tiles' pieces, then any other's), the bottom, the
        // waves, a recycled piece's Y and X, the wave marker's end and restart
        std::array<uint16_t, 2> fall_tiles{};
        std::array<uint16_t, 3> fall{};
        uint16_t bottom = 0;
        uint8_t waves = 0;
        uint16_t recycle_y = 0;
        uint16_t recycle_x_range = 0;
        uint16_t recycle_x_left = 0;
        uint16_t wave_end = 0;
        uint16_t wave_restart = 0;
    };
    // From combat.yaml's quake section. Throws std::runtime_error for a rumble past a byte.
    QuakeRules MakeQuakeRules(const CombatRules& combat);

    // RunQuakeEffect's debris: the sprite table entries it takes (VDP sprite attribute entries:
    // Y, size, tile word, X; the VDP's coordinates, 128 the screen's left and top), the shake
    class QuakeDebris
    {
    public:
        struct Piece
        {
            uint16_t y = 0;
            uint8_t size = 0;
            uint16_t tile = 0;
            uint16_t x = 0;
            bool operator==(const Piece&) const = default;
        };
        // RunQuakeEffect's search (the first of debris_entries entries from 16 whose Y word is 0:
        // used, the entries the last LoadSprites filled) and InitQuakeDebris (two random numbers a
        // piece). False, and nothing drawn, if none is free (its rts: no shake, no wait).
        bool Start(std::size_t used, const QuakeRules& rules, GameRandom& random);
        // The main loop's pass before its VBlank wait: QuakeScreenShake, UpdateQuakeDebris (a
        // random number for each piece recycled)
        void Frame(const QuakeRules& rules, GameRandom& random);
        // CheckQuakeDone, after the wait: every piece's tile word 0
        bool Done() const;

        const std::vector<Piece>& GetPieces() const { return pieces; }
        // The entry the first piece takes (d3: 16 + the entries used)
        std::size_t GetFirstEntry() const { return first_entry; }
        // The planes' vertical scroll the shake adds (g_VSRAMData's offset)
        int16_t GetShake() const { return offset; }
        // The waves fallen (d5)
        uint8_t GetWaves() const { return waves; }

        // The sprite table's first entry the search starts at (g_VDPSpr16_Y)
        static constexpr std::size_t FIRST_ENTRY = 16;
        // The piece's size byte (InitQuakeDebris' $0F: 4x4 tiles)
        static constexpr uint8_t PIECE_SIZE = 0x0F;

    private:
        std::vector<Piece> pieces;
        std::size_t first_entry = 0;
        int16_t offset = 0;
        int16_t step = 0;
        uint8_t waves = 0;
    };
}

#endif // _COMBAT_QUAKE_H_
