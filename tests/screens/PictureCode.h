#ifndef _TESTS_SCREENS_PICTURE_CODE_H_
#define _TESTS_SCREENS_PICTURE_CODE_H_

#include "ReleaseData.h"

#include <landstalker/main/ScreenPictures.h>

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

namespace screens_test
{
    inline bool Is(const Release& r, std::initializer_list<const char*> names)
    {
        return std::any_of(names.begin(), names.end(), [&](const char* n) { return std::string(r.name) == n; });
    }

    // The values the static screens' code places and colours its graphics with, as the disassembly
    // writes them (by hand: what ScreenRules::GetPictureCode must read)
    inline Landstalker::ScreenPictures::Code CodeFor(const Release& r)
    {
        Landstalker::ScreenPictures::Code c;
        // InitVDPRegs: plane A at $C000 ($8230), plane B at $E000 ($8407), 64 x 32 cells ($9001)
        c.plane_a = 0xC000;
        c.plane_b = 0xE000;
        c.plane_width = 64;
        c.plane_height = 32;
        // DisplayIslandMap: IslandMapFg to VRAM $1000, its map re-indexed (andi.w #$3FF, subi.w #$100,
        // add.w d5 = $80, or.w d4 = 0) to plane A $C180; IslandMapBg to $6000, d5 $300, d4 $2000, plane B $E180
        c.island_fg = { 0x3FF, 0x100, 0x80, 0x0000, 0x1000, 0xC180 };
        c.island_bg = { 0x3FF, 0x100, 0x300, 0x2000, 0x6000, 0xE180 };
        // MapDots to $20, the dot's tile word $2001 + frame, the table's size 0; MapFriday to $A0,
        // her word $4005 (+4 with the wing bit), size 5
        c.dots = { 0x20, 0x2001, 0, 1 };
        c.friday = { 0xA0, 0x4005, 5, 4 };
        // DisplayLithograph: tiles to $2000, the map's words written as they are from $429E0003 (VRAM $C29E)
        c.lithograph = { 0xFFFF, 0, 0, 0, 0x2000, 0xC29E };
        // DisplaySegaLogo: tiles to $20; rows of 12 from tile 1
        c.sega_tiles_vram = 0x20;
        c.sega_first_tile = 1;
        c.sega_row_tiles = 12;
        c.sega_rows = Is(r, { "jp", "fr", "de" }) ? std::vector<uint32_t>{ 0x451C0003, 0x459C0003, 0x461C0003, 0x469C0003 }
                                                  : std::vector<uint32_t>{ 0x461C0003, 0x469C0003, 0x471C0003, 0x479C0003 };
        // DisplayClimaxLogo: tiles to 0, ReindexDecompTilemap with d0 0, to $C410
        c.climax = { 0xFFFF, 0x100, 0, 0, 0, 0xC410 };
        // DisplayTitle: Title1 to 0, d0 0, $C184; Title2 to $2000, d0 $2100, $E084; Title3 to $5000, d0 $280,
        // plane A at the swap ($C000)
        c.title1 = { 0xFFFF, 0x100, 0, 0, 0, 0xC184 };
        c.title2 = { 0xFFFF, 0x100, 0x2100, 0, 0x2000, 0xE084 };
        c.title3 = { 0xFFFF, 0x100, 0x280, 0, 0x5000, 0xC000 };
        // SetTilemapRectPalette: andi.w #$1FFF, or.w d2 ($2000); (d0, d1, d6 + 1, d7 + 1) each
        c.rect_mask = 0x1FFF;
        c.rect_palette = 0x2000;
        if (Is(r, { "jp" }))
        {
            c.rectangles = { { 19, 14, 15, 3 }, { 14, 19, 15, 1 }, { 10, 22, 20, 2 } };
            c.moves = { { 19, 14, 17, 13, 17, 5 } }; // CopyTitle3BlockJP
        }
        else if (Is(r, { "de" }))
        {
            c.rectangles = { { 16, 13, 21, 5 }, { 14, 19, 15, 2 }, { 10, 22, 20, 2 } };
        }
        else if (Is(r, { "fr" }))
        {
            c.rectangles = { { 16, 13, 20, 5 }, { 12, 18, 16, 2 }, { 10, 22, 20, 2 } };
        }
        else if (Is(r, { "beta" }))
        {
            c.rectangles = { { 19, 11, 13, 6 }, { 19, 14, 18, 3 }, { 14, 19, 15, 1 }, { 10, 22, 20, 2 } };
        }
        else
        {
            c.rectangles = { { 16, 13, 20, 5 }, { 14, 19, 15, 1 }, { 10, 22, 20, 2 } };
        }
        return c;
    }
}

#endif // _TESTS_SCREENS_PICTURE_CODE_H_
