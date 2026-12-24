// The reference model of the behaviour commands that read and change the game's state (the story
// flags, the switches and the room's tile swaps), and of the tile swaps a room's flags apply as it
// loads, in behav_model.h's style, transliterated from the disassembly:
//   SB  = code/sprites/spritebehaviours.asm
//   SR  = code/gamelogic/spriterender.asm     (DoTileSwap)
//   MFC = code/maps/mapflagchanges.asm        (CheckRoomGfxFlags .. SwapHMTiles)
// It plugs into lsbm::BRam through its `unmodelled` hook (Dispatch below), with the RAM these
// commands reach beyond the sprite table (StateRam).
#pragma once

#include "behav_model.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace lsbs {
using namespace lsbm;

constexpr uint8_t BHV_SET_FLAG = 0x41, BHV_WAIT_FOR_FLAG_SET = 0x42, BHV_CLEAR_FLAG = 0x43,
                  BHV_WAIT_FOR_FLAG_CLEAR = 0x46, BHV_ACTIVATE_SWITCH = 0x49, BHV_RESET_SWITCH = 0x4A,
                  BHV_TRIGGER_TILE_SWAP = 0x57;
constexpr uint16_t SND_Switch = 0x006C;  // constants/sounds.inc:84 (EB_ActivateSwitch's dc.w)

// The RAM these commands reach, beyond the sprite table
struct StateRam {
    // $FF1000-$FF10FF: what LoadFlagCmdArgs can address (BehavParam is a byte, d6 cleared first,
    // SB:1764-1770): g_Flags $00-$1F, g_AdditionalFlags $20-$3F, then g_Inventory, g_ChestOpenFlags
    // and g_RoomVisitedFlags (ram.inc)
    std::array<uint8_t, 0x100> flagRam{};
    // The game's three 74x74 map buffers (stride $94 bytes): block words of g_ForegroundBlocks and
    // g_BackgroundBlocks (0 outside the room's map: ExtractMap pads them), and g_HeightMap (prefilled
    // $4000, mapload.asm:485-489) as lsgm's GridHeightmap holds it (bytes, big-endian words)
    static constexpr int kStrideCells = 0x94 / 2;
    std::vector<uint16_t> fg = std::vector<uint16_t>(kStrideCells * kStrideCells, 0);
    std::vector<uint16_t> bg = std::vector<uint16_t>(kStrideCells * kStrideCells, 0);
    GridHeightmap* heightmap = nullptr;
    uint16_t currentRoom = 0;                         // g_CurrentRoom
    std::vector<std::array<uint8_t, 16>> tileSwaps;   // TileSwaps (MFC:127-151), the ROM's table, in order
    bool hung = false;                                // LoadTileSwap found nothing: the game beeps forever
    std::vector<std::string> log;                     // "TileSwap:2", in order
    // For a tick that is undone (the harness's loop guard): the buffers as the first swap since
    // the guard armed it found them
    bool saveBeforeSwap = false;
    struct Saved {
        std::vector<uint16_t> fg, bg;
        std::vector<uint8_t> heightmap;
    };
    std::optional<Saved> saved;
};

// LoadFlagCmdArgs, SB:1764-1770: d6 = BehavParam (0-255), d7 = the record's third byte, a6 = g_Flags.
// bset/bclr/btst Dn,<memory> take the bit number modulo 8 (68000 PRM).
inline uint8_t FlagBit(BRam& m, uint32_t a5) { return m.romB(rl(m, a5 + off::BehaviourLUTPtr) + 2) & 7; }

// $41 EB_SetFlag SB:1753-1760 / $43 EB_ClearFlag SB:1773-1776: on by 3 (_flagNext), next command now
inline bool EB_SetFlag(BRam& m, StateRam& s, uint32_t a5, bool set) {
    const uint8_t d6 = Param(m, a5), d7 = FlagBit(m, a5);
    s.flagRam[d6] = set ? uint8_t(s.flagRam[d6] | (1u << d7)) : uint8_t(s.flagRam[d6] & ~(1u << d7));
    LoadNextCmd(m, a5, 3);   // :1758-1759
    return true;             // :1760 bra ProcessNextCmd
}
// $42 EB_WaitForFlagSet SB:1779-1783 / $46 EB_WaitForFlagClear SB:1786-1790: rts (the same record next
// tick) until it holds, then _flagNext
inline bool EB_WaitForFlag(BRam& m, StateRam& s, uint32_t a5, bool want_set) {
    const bool set = (s.flagRam[Param(m, a5)] >> FlagBit(m, a5)) & 1;
    if (set != want_set) return false;
    LoadNextCmd(m, a5, 3);
    return true;
}

// $49 EB_ActivateSwitch SB:1836-1841: EB_TurnSW (EB_SetDirSW: facing SW, on by 1; then
// RefreshFacingIfRotatable), RefreshSpriteFacing again whatever IF_NO_ROTATE says, trap #0 SND_Switch,
// bra ProcessNextCmd. $4A EB_ResetSwitch SB:1844-1847: the same facing NE, no sound.
inline bool EB_Switch(BRam& m, uint32_t a5, bool activate) {
    EB_SetDirAbs(m, a5, activate ? DIR_SW : 0);   // EB_SetDirSW :541-545 / EB_SetDirNE :530-533
    RefreshFacingIfRotatable(m, a5);              // EB_TurnSW :504-506 / EB_TurnNE :496-498
    RefreshSpriteFacing(m, a5);                   // :1838 / :1846
    if (activate) {
        QueueSound(m, SND_Switch);                // :1839-1840 trap #0; dc.w SND_Switch
        m.log.push_back("Sound:" + std::to_string(SND_Switch));
    }
    return true;                                  // :1841 / :1847 bra ProcessNextCmd
}

// GetMapCoordOffset in words: Y * $4A + X (X, Y sign-extended bytes: ext.w)
inline int CellOffset(uint8_t x, uint8_t y) { return int(int8_t(y)) * StateRam::kStrideCells + int(int8_t(x)); }

// LoadTileSwap MFC:130-151: subi.b #8,d0, then the first entry whose room word ($C) is
// g_CurrentRoom and whose byte $E is d0; the end marker (room word negative) means the game hangs
inline const std::array<uint8_t, 16>* LoadTileSwap(StateRam& s, uint8_t d0) {
    d0 = uint8_t(d0 - 8);
    for (const auto& e : s.tileSwaps) {
        const uint16_t room = uint16_t(e[0xC] << 8 | e[0xD]);
        if (room & 0x8000) break;
        if (room == s.currentRoom && e[0xE] == d0) return &e;
    }
    s.hung = true;   // _tsMissing: trap #0 SND_NigelDropObj2 forever
    return nullptr;
}

// DoMapTileSwap MFC:160-215: a copy (not an exchange) of (w+1) x (h+1) cells in both layers, in this
// order (overlap reads what earlier copies wrote). Mode byte $F: 0 rows; 1 rows, the foreground one
// cell on (+2 bytes) and each row one cell on (stride $96); 2+ columns stepping a row at a time, the
// background one row on (+$94), each column one row and one cell on.
inline void MapTileSwap(StateRam& s, const std::array<uint8_t, 16>& e) {
    const int src = CellOffset(e[0], e[1]), dst = CellOffset(e[2], e[3]);
    const int w = int8_t(e[4]), h = int8_t(e[5]);
    const int S = StateRam::kStrideCells;
    auto at = [](std::vector<uint16_t>& v, int i) -> uint16_t& {
        static uint16_t sink = 0;   // past the buffer: other RAM in the game (no release does it)
        return (i >= 0 && i < int(v.size())) ? v[size_t(i)] : sink;
    };
    int a1 = dst, a2 = dst, a3 = src, a4 = src;  // fg dst, bg dst, fg src, bg src
    if (e[0xF] == 0) {
        for (int r = 0; r <= h; ++r, a1 += S, a2 += S, a3 += S, a4 += S)
            for (int c = 0; c <= w; ++c) { at(s.fg, a1 + c) = at(s.fg, a3 + c); at(s.bg, a2 + c) = at(s.bg, a4 + c); }
    } else if (e[0xF] == 1) {
        a1 += 1; a3 += 1;
        for (int r = 0; r <= h; ++r, a1 += S + 1, a2 += S + 1, a3 += S + 1, a4 += S + 1)
            for (int c = 0; c <= w; ++c) { at(s.fg, a1 + c) = at(s.fg, a3 + c); at(s.bg, a2 + c) = at(s.bg, a4 + c); }
    } else {
        a2 += S; a4 += S;
        for (int col = 0; col <= h; ++col, a1 += S + 1, a2 += S + 1, a3 += S + 1, a4 += S + 1)
            for (int i = 0; i <= w; ++i) { at(s.fg, a1 + i * S) = at(s.fg, a3 + i * S); at(s.bg, a2 + i * S) = at(s.bg, a4 + i * S); }
    }
}

// HMTileSwap MFC:113-124 + SwapHMTiles MFC:227-240: bytes 6-7 source, 8-9 destination (buffer
// cells: the room's heightmap cell (x, y) is buffer cell (x + 12, y + 12)), 10-11 size - 1; rows of
// words, stride $94
inline void HMTileSwap(StateRam& s, const std::array<uint8_t, 16>& e) {
    GridHeightmap& hm = *s.heightmap;
    const int src = CellOffset(e[6], e[7]) * 2, dst = CellOffset(e[8], e[9]) * 2;
    const int w = int8_t(e[10]), h = int8_t(e[11]);
    for (int r = 0; r <= h; ++r)
        for (int c = 0; c <= w; ++c) {
            const int so = src + r * 0x94 + c * 2, d = dst + r * 0x94 + c * 2;
            if (d < 0 || d + 1 >= int(hm.bytes.size()) || so < 0 || so + 1 >= int(hm.bytes.size())) continue;
            hm.bytes[size_t(d)] = hm.bytes[size_t(so)];
            hm.bytes[size_t(d + 1)] = hm.bytes[size_t(so + 1)];
        }
}

inline void SaveBeforeSwap(StateRam& s) {
    if (s.saveBeforeSwap && !s.saved) s.saved = StateRam::Saved{s.fg, s.bg, s.heightmap->bytes};
}

// DoTileSwap SR:1096-1119 (d0 = swap id << 3, as the callers pass it): the screen's blocks
// (_swapScreenBlocks: queued VDP copies of the on-screen ones, drawn at the next HInt; display
// only, not modelled), then the heightmap, then both map layers
inline bool DoTileSwap(StateRam& s, uint8_t d0) {
    const auto* e = LoadTileSwap(s, d0);
    if (!e) return false;
    SaveBeforeSwap(s);
    HMTileSwap(s, *e);
    MapTileSwap(s, *e);
    s.log.push_back("TileSwap:" + std::to_string((*e)[0xE] >> 3));
    return true;
}

// $57 EB_TriggerTileSwap SB:2035-2042: lsl.b #3 (a byte: params 0 and 32 alias trigger 31),
// DoTileSwap, EnableDMAQueueProcessing, ProcessNextCmdImmediately_2. With no such swap the game
// hangs (POLICY, the engine's: the script stays on the record, its tick ended).
inline bool EB_TriggerTileSwap(BRam& m, StateRam& s, uint32_t a5) {
    if (!DoTileSwap(s, uint8_t(Param(m, a5) << 3))) return false;
    return Next2(m, a5);
}

// CheckRoomGfxFlags MFC:9-90, at room load (LoadRoomParams, mapload.asm:474, before the player and
// the sprites are placed): RoomGfxSwapFlags then LockedDoorGfxSwapFlags ({room.w, flag byte.b
// (negative: always), swap id << 3 | bit .b}, a negative room word ends), then, if the gate flag is
// set, TreeWarpGfxSwapFlags (flag bit and bit + 1 both set: swap id 1, d0 = 8).
// ApplyTileSwap is MapTileSwap then HMTileSwap (no screen blocks: the screen is drawn later).
inline void ApplyTileSwap(StateRam& s, uint8_t d0) {
    const auto* e = LoadTileSwap(s, d0);
    if (!e) return;
    MapTileSwap(s, *e);
    HMTileSwap(s, *e);
}
using FlagTable = std::vector<std::array<uint8_t, 4>>;
inline void CheckRoomGfxFlags(StateRam& s, const FlagTable& gfx, const FlagTable& doors, const FlagTable& trees,
                              int gate_byte, int gate_bit) {
    auto scan = [&](const FlagTable& table) {          // CheckForGraphicSwapFlags :27-53
        for (const auto& t : table) {
            const uint16_t room = uint16_t(t[0] << 8 | t[1]);
            if (room & 0x8000) return;                  // :29-30
            if (room != s.currentRoom) continue;         // :31-32
            if (!(t[2] & 0x80) && !((s.flagRam[t[2]] >> (t[3] & 7)) & 1)) continue;   // :33-39
            ApplyTileSwap(s, uint8_t(t[3] & 0x78));     // :42-46
        }
    };
    scan(gfx);
    scan(doors);
    if (!((s.flagRam[size_t(gate_byte)] >> gate_bit) & 1)) return;                     // :62-63
    for (const auto& t : trees) {                       // _twScan :66-87
        const uint16_t room = uint16_t(t[0] << 8 | t[1]);
        if (room & 0x8000) return;
        if (room != s.currentRoom) continue;
        const uint8_t byte = s.flagRam[t[2]];           // ext.w: no release has one >= $80
        const int bit = t[3] & 7;
        if (!((byte >> bit) & 1) || !((byte >> ((bit + 1) & 7)) & 1)) continue;       // :74-81
        ApplyTileSwap(s, 0x08);                         // :82-85
    }
}

// The commands, for BRam's unmodelled hook; false (the tick ends there) for any other
inline bool Dispatch(BRam& m, StateRam& s, uint32_t a5, uint8_t cmd) {
    switch (cmd) {
    case BHV_SET_FLAG: return EB_SetFlag(m, s, a5, true);
    case BHV_CLEAR_FLAG: return EB_SetFlag(m, s, a5, false);
    case BHV_WAIT_FOR_FLAG_SET: return EB_WaitForFlag(m, s, a5, true);
    case BHV_WAIT_FOR_FLAG_CLEAR: return EB_WaitForFlag(m, s, a5, false);
    case BHV_ACTIVATE_SWITCH: return EB_Switch(m, a5, true);
    case BHV_RESET_SWITCH: return EB_Switch(m, a5, false);
    case BHV_TRIGGER_TILE_SWAP: return EB_TriggerTileSwap(m, s, a5);
    default: m.anomaly = true; return false;
    }
}

}  // namespace lsbs
