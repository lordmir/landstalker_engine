#include "Quake.h"

#include "CombatRules.h"

#include <stdexcept>
#include <string>

namespace combat
{
    QuakeRules MakeQuakeRules(const CombatRules& combat)
    {
        // (CombatRules' ranges keep each value in its operand's width)
        const auto get = [&combat](const char* key, std::size_t index = 0) { return combat.Get("quake", key, index); };
        QuakeRules r;
        r.sword = static_cast<uint8_t>(get("sword"));
        if (get("rumble_sound") > 0xFF)
        {
            throw std::runtime_error("combat.yaml's quake.rumble_sound is past a byte, which the engine's sound queue holds");
        }
        r.rumble_sound = static_cast<uint8_t>(get("rumble_sound"));
        r.debris_entries = static_cast<uint16_t>(get("debris_entries"));
        r.debris_max = static_cast<uint16_t>(get("debris_max"));
        r.rock_tile = static_cast<uint16_t>(get("rock_tile"));
        r.rock_step = static_cast<uint16_t>(get("rock_step"));
        r.rock_count = static_cast<uint8_t>(get("rock_count"));
        r.rock_back = static_cast<uint16_t>(get("rock_back"));
        r.y_range = static_cast<uint16_t>(get("y_range"));
        r.y_above = static_cast<uint16_t>(get("y_above"));
        r.x_range = static_cast<uint16_t>(get("x_range"));
        r.x_left = static_cast<uint16_t>(get("x_left"));
        r.wave_start = static_cast<uint16_t>(get("wave_start"));
        r.shake = static_cast<uint16_t>(get("shake"));
        for (std::size_t i = 0; i < r.fall_tiles.size(); ++i)
        {
            r.fall_tiles[i] = static_cast<uint16_t>(get("fall_tiles", i));
        }
        for (std::size_t i = 0; i < r.fall.size(); ++i)
        {
            r.fall[i] = static_cast<uint16_t>(get("fall", i));
        }
        r.bottom = static_cast<uint16_t>(get("bottom"));
        r.waves = static_cast<uint8_t>(get("waves"));
        r.recycle_y = static_cast<uint16_t>(get("recycle_y"));
        r.recycle_x_range = static_cast<uint16_t>(get("recycle_x_range"));
        r.recycle_x_left = static_cast<uint16_t>(get("recycle_x_left"));
        r.wave_end = static_cast<uint16_t>(get("wave_end"));
        r.wave_restart = static_cast<uint16_t>(get("wave_restart"));
        return r;
    }

    bool QuakeDebris::Start(std::size_t used, const QuakeRules& rules, GameRandom& random)
    {
        pieces.clear();
        offset = 0;
        waves = 0;
        // _findFreeSpr: move.w #entries - 1,d7; the first entry with Y 0, d7 counting down
        if (rules.debris_entries == 0 || used >= rules.debris_entries)
        {
            return false;
        }
        uint16_t d7 = static_cast<uint16_t>(rules.debris_entries - 1 - used);
        first_entry = FIRST_ENTRY + used;
        // _clampDebrisCount: cmpi.b #max - 1,d7; bcs; move.b (bytes)
        const auto cap = static_cast<uint8_t>(rules.debris_max - 1);
        if (static_cast<uint8_t>(d7) >= cap)
        {
            d7 = static_cast<uint16_t>((d7 & 0xFF00) | cap);
        }
        // InitQuakeDebris: d7 + 1 pieces (dbf), d4 the shake, d5 the waves
        step = static_cast<int16_t>(rules.shake);
        uint16_t tile = rules.rock_tile;
        uint8_t rocks = 0;
        for (uint32_t n = 0; n <= d7; ++n)
        {
            Piece piece;
            piece.y = static_cast<uint16_t>(random.Next(rules.y_range) - rules.y_above);
            piece.size = PIECE_SIZE;
            piece.tile = tile;
            piece.x = static_cast<uint16_t>(random.Next(rules.x_range) + rules.x_left);
            pieces.push_back(piece);
            tile = static_cast<uint16_t>(tile + rules.rock_step);
            ++rocks;
            if (rocks >= rules.rock_count) // cmpi.b; bcs
            {
                rocks = 0;
                tile = static_cast<uint16_t>(tile - rules.rock_back);
            }
        }
        pieces.back().y = rules.wave_start; // move.w #1,-$8(a0)
        return true;
    }

    void QuakeDebris::Frame(const QuakeRules& rules, GameRandom& random)
    {
        // QuakeScreenShake: add.w d4 to both planes' scroll; neg.w d4
        offset = static_cast<int16_t>(offset + step);
        step = static_cast<int16_t>(-step);
        // UpdateQuakeDebris
        for (Piece& piece : pieces)
        {
            if (piece.tile == 0 && piece.x == 0) // tst.l $4(a0)
            {
                continue;
            }
            const uint16_t fall = piece.tile == rules.fall_tiles[0] ? rules.fall[0]
                                : piece.tile == rules.fall_tiles[1] ? rules.fall[1] : rules.fall[2];
            piece.y = static_cast<uint16_t>(piece.y + fall);
            if ((piece.y & 0x8000) != 0 || piece.y < rules.bottom) // bmi; cmpi.w; bcs
            {
                continue;
            }
            if (waves == rules.waves) // cmpi.b; bne _debrisRecycle
            {
                piece = Piece{};
                continue;
            }
            piece.y = rules.recycle_y;
            piece.x = static_cast<uint16_t>(random.Next(rules.recycle_x_range) + rules.recycle_x_left);
        }
        // The last piece, the wave marker: past wave_end, a wave more (cmpi.w; bcs)
        Piece& marker = pieces.back();
        if (marker.y >= rules.wave_end)
        {
            marker.y = rules.wave_restart;
            ++waves;
            if (waves >= rules.waves) // cmpi.b; bcs
            {
                marker = Piece{};
            }
        }
    }

    bool QuakeDebris::Done() const
    {
        for (const Piece& piece : pieces)
        {
            if (piece.tile != 0)
            {
                return false;
            }
        }
        return true;
    }
}
