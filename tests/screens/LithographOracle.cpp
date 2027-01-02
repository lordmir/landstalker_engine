// screens_oracle_test's lithograph (Lithograph) beside DisplayLithograph on the oracle machine:
// --lithograph: from the call to its return, compared at every VBlank: both palettes and the colours
//               that show under the session's darkness, the H-int line, g_RNG, the sprite table (cleared)
//               and Friday's own step; its tiles and map as the code unpacks them, and where it writes
//               them, against the picture, its cells and its place.

#include "PictureCode.h"
#include "ScreensOracle.h"
#include "TestHost.h"

#include "../collision/Check.h"

#include "friday/Friday.h"
#include "screens/Lithograph.h"

#include <landstalker/main/GameData.h>
#include <landstalker/main/GraphicsData.h>
#include <landstalker/main/Rom.h>

#include <algorithm>
#include <array>
#include <random>
#include <string>
#include <vector>

namespace screens_test
{
namespace
{
    using namespace screens;

    constexpr int ROOM_FADE = 21; // VBlanks
    constexpr int WAITS = 44;     // The VBlanks the code waits for
    constexpr int FRAMES = 45;    // and those with its work's, as the engine has them (LagAt)

    struct Ram
    {
        PaletteRam palette;
        uint32_t sprites, rng, window, dma_queue, dma_queue_ptr, friday, friday_count, friday_next;
        explicit Ram(const Symbols& s)
            : palette(s), sprites(s("g_VDPSpr00_Y")), rng(s("g_RNG")), window(s("g_VDPReg18_WindowVPos")), dma_queue(s("g_DMAOpQueue")),
              dma_queue_ptr(s("g_DMAOpQueuePtr")), friday(s("g_FridayAnimation1")), friday_count(s("g_FridayAnimFramecount")),
              friday_next(s("g_FridayAnimation2"))
        {
        }
    };

    // A copy queued for the VDP (QueueDMAOp): the words in RAM as it is queued
    struct Queued
    {
        uint16_t to;
        std::vector<uint16_t> words;
    };

    // The machine about to call DisplayLithograph. Its copies go to queued if given, not to the VDP
    // (their movep isn't in the core, as in the RAM jump Friday's tiles are queued through)
    void Prepare(Machine& m, const Ram& ram, std::vector<Queued>* queued)
    {
        m.Poke(ram.dma_queue_ptr, 4, ram.dma_queue);
        m.Poke(m.names.vram_copy_queue_ptr, 4, m.names.vram_copy_queue);
        m.Poke(ram.palette.hint_line, 2, HINT_BACK);
        m.Poke(ram.window, 2, WINDOW_OFF);
        m.At(m.symbols("QueueDMAOp"), [queued](Machine& at) {
            if (queued != nullptr)
            {
                Queued copy{static_cast<uint16_t>(at.cpu.a[1]), {}};
                for (uint32_t i = 0; i < (at.cpu.d[0] & 0xFFFF); ++i)
                {
                    copy.words.push_back(static_cast<uint16_t>(at.Peek(at.cpu.a[0] + 2 * i, 2)));
                }
                queued->push_back(copy);
            }
            at.Return();
            return true;
        });
        m.At(m.symbols("JmpInstr1"), [](Machine& at) {
            at.Return();
            return true;
        });
    }

    struct Case
    {
        std::string name;
        uint8_t friday = 0; // Friday's states as it is called
        uint8_t friday_next = 0;
        Lag tiles = LagAt(LagSite::LITHO_TILES), fills = LagAt(LagSite::LITHO_FILLS);
    };

    void Run(const Subject& subject, const Ram& ram, const Case& c, uint16_t seed)
    {
        const auto where = [&](const std::string& what) { return subject.Where("the lithograph, " + c.name + ": " + what); };
        std::mt19937 random(seed);
        const auto word = [&random] { return static_cast<uint16_t>(random()); };
        RamPalette entry;
        for (std::size_t slot = 0; slot < entry.base.size(); ++slot)
        {
            entry.base[slot] = word();
            entry.active[slot] = word();
        }
        Table table;
        for (Entry& e : table)
        {
            e = {word(), word(), word(), static_cast<uint8_t>(word())};
        }
        GameState::Transient::Friday friday;
        friday.current = c.friday;
        friday.next = c.friday_next;
        friday.y = table[FRIDAY_SLOT].y;
        friday.size = static_cast<uint16_t>(table[FRIDAY_SLOT].size << 8 | (FRIDAY_SLOT + 1));
        friday.tile = table[FRIDAY_SLOT].tile;
        friday.x = table[FRIDAY_SLOT].x;

        struct Snapshot
        {
            Words base{}, active{};
            uint16_t hint_line = 0, rng = 0;
            Table sprites;
            std::array<uint8_t, 3> friday{};
        };
        const auto snap = [&ram](const Machine& at) {
            const auto byte = [&at](uint32_t address) { return static_cast<uint8_t>(at.Peek(address, 1)); };
            return Snapshot{PeekWords(at, ram.palette.base),
                            PeekWords(at, ram.palette.active),
                            static_cast<uint16_t>(at.Peek(ram.palette.hint_line, 2)),
                            static_cast<uint16_t>(at.Peek(ram.rng, 2)),
                            PeekTable(at, ram.sprites),
                            {byte(ram.friday), byte(ram.friday_count), byte(ram.friday_next)}};
        };
        Machine m(subject.rom, subject.symbols);
        Prepare(m, ram, nullptr);
        PokeWords(m, ram.palette.base, entry.base);
        PokeWords(m, ram.palette.active, entry.active);
        PokeTable(m, ram.sprites, table);
        m.Poke(ram.rng, 2, seed);
        m.Poke(ram.friday, 1, friday.current);
        m.Poke(ram.friday_next, 1, friday.next);
        std::vector<Snapshot> game;
        m.At(subject.symbols("HandleVBlankInterrupt"), [&](Machine& at) {
            game.push_back(snap(at));
            return false;
        });
        // In the tiles' work (as it asks for their wait) and in the masked clear
        m.RaiseAt(subject.Local("LoadLithographTilemap") - 8, c.tiles.frames);
        m.RaiseAt(subject.symbols("ClearAndRefreshVDPSpriteTableDMA"), c.fills.frames);
        m.Call("DisplayLithograph"); // (A read of the pad's ports would throw)

        Lithograph lithograph(subject.data, entry);
        TestHost host;
        host.random.SetSeed(seed);
        host.lag = [&c](LagSite site) { return site == LagSite::LITHO_TILES ? c.tiles : site == LagSite::LITHO_FILLS ? c.fills : Lag{}; };
        const int cleared = ROOM_FADE + c.tiles.frames + 1; // The first VBlank after the sprites' clear
        const auto states = [&friday] { return std::array<uint8_t, 3>{friday.current, friday.framecount, friday.next}; };
        std::size_t frame = 0;
        // One of the game's VBlanks, the engine as it is now
        const auto compare = [&](uint16_t rng) {
            const auto check = [&](bool ok, const std::string& what) { CHECK_MSG(ok, where("VBlank " + std::to_string(frame) + ": " + what)); };
            if (frame >= game.size())
            {
                check(false, "the game has returned");
                ++frame;
                return;
            }
            const Snapshot& shot = game[frame];
            const RamPalette& palette = lithograph.GetPalette();
            const Shown* shown = lithograph.GetShown();
            check(palette.base == shot.base, "the base palette");
            check(palette.active == shot.active, "the palette");
            check(shot.hint_line == (host.blanked ? HINT_PARKED : HINT_BACK), "the H-int line");
            check(shot.rng == rng, "g_RNG");
            check((shown != nullptr) == (static_cast<int>(frame) >= ROOM_FADE), "the lithograph is up");
            bool same = true;
            for (int slot = 0; shown != nullptr && slot < PALETTE_SLOTS; ++slot)
            {
                same = same && shown->GetColour(slot) == shot.active[static_cast<std::size_t>(slot)];
            }
            check(same, "the colours that show");
            Table expected = static_cast<int>(frame) < cleared ? table : Table{};
            expected[FRIDAY_SLOT] = {friday.y, friday.tile, friday.x, static_cast<uint8_t>(friday.size >> 8)};
            check(shot.sprites == expected, "the sprites");
            check(states() == shot.friday, "Friday's own step");
            ++frame;
        };
        for (Wait wait = lithograph.Step(host); wait != Wait::DONE && frame < 1000; wait = lithograph.Step(host))
        {
            lithograph.SetDarkness(host.room_levels.empty() ? 0 : host.room_levels.back().level, false);
            if (static_cast<int>(frame) == cleared)
            {
                friday.y = friday.tile = friday.x = 0;
                friday.size = FRIDAY_SLOT + 1;
            }
            uint16_t rng = host.random.GetSeed();
            if (host.vints_held > 0) // Before the code's wait, so before her step
            {
                compare(rng++);
            }
            if (wait == Wait::VBLANK)
            {
                friday::Step(friday, subject.source.GetFridayRules(), {host.blanked, false});
            }
            if (wait != Wait::MASKED)
            {
                compare(rng);
            }
            host.Frame(wait);
        }

        const int frames = WAITS + c.tiles.frames + (c.fills.frames > 0 ? 1 : 0);
        CHECK_MSG(static_cast<int>(game.size()) == frames && frame == game.size(),
                  where(std::to_string(frame) + " VBlanks, the game's " + std::to_string(game.size()) + ", expected " + std::to_string(frames)));
        const Snapshot left = snap(m);
        CHECK_MSG(lithograph.GetPalette().base == left.base && lithograph.GetPalette().active == left.active, where("the palette it leaves"));
        CHECK_MSG(left.hint_line == HINT_BACK && !host.blanked, where("the H-int line it leaves"));
        CHECK_MSG(left.rng == host.random.GetSeed(), where("the g_RNG it leaves"));
        CHECK_MSG(states() == left.friday, where("Friday as it leaves her"));
        CHECK_MSG(host.reads.empty() && host.sounds.empty(), where("no pad read, no sound"));
    }

    // The tiles and the map as the code has them, and the picture made from them
    void CheckPicture(const Subject& subject, const Ram& ram)
    {
        const Landstalker::GameData gd{Landstalker::Rom(subject.build.string() + ".bin")};
        const auto code = CodeFor(subject.release);
        const Landstalker::ScreenPictures pictures(*gd.GetGraphicsData(), code);

        Machine m(subject.rom, subject.symbols);
        std::vector<Queued> queued;
        Prepare(m, ram, &queued);
        // Each row's VDP command, and the words written from there on
        struct Row
        {
            uint32_t command;
            std::vector<uint16_t> words;
        };
        std::vector<Row> rows;
        m.At(subject.Local("_tmRow"), [&rows](Machine& at) {
            rows.push_back({at.cpu.a[0], {}});
            return false;
        });
        m.At(subject.Local("_tmCell"), [&rows](Machine& at) {
            rows.back().words.push_back(static_cast<uint16_t>(at.Peek(at.cpu.a[1], 2)));
            return false;
        });
        m.Call("DisplayLithograph");

        CHECK_MSG(queued.size() == 1 && queued[0].to == code.lithograph.tiles_vram, subject.Where("the lithograph's tiles are queued once"));
        CHECK_MSG(rows.size() == 14 && rows[0].command == 0x429E0003, subject.Where("the lithograph's first cell"));
        if (queued.empty() || rows.empty())
        {
            return;
        }
        // Where a command writes, on plane A: 64 cells wide, its scroll 0
        const auto at_screen = [&code](uint32_t command) {
            const int cell = (Landstalker::ScreenPictures::VramAddress(command) - code.plane_a) / 2;
            return Point{cell % 64 * 8, cell / 64 * 8};
        };
        const Point corner = at_screen(rows[0].command);
        const auto& placed = subject.data->layout->lithograph.pictures;
        CHECK_MSG(placed.size() == 1 && placed[0].name == "Lithograph" && placed[0].at == corner && corner == (Point{120, 40}),
                  subject.Where("the lithograph's place"));
        const Picture& picture = subject.data->pictures.at("Lithograph");
        CHECK_MSG(picture.width == 80 && picture.height == 112, subject.Where("the lithograph's size"));
        const auto& cells = pictures.Cells("Lithograph");
        CHECK_MSG(cells.size() == 140, subject.Where("the lithograph's cells"));

        int wrong_cells = 0, wrong_pixels = 0, count = 0;
        for (const Row& row : rows)
        {
            const Point left = at_screen(row.command);
            for (std::size_t column = 0; column < row.words.size(); ++column)
            {
                const uint16_t word = row.words[column];
                const int x = left.x - corner.x + 8 * static_cast<int>(column), y = left.y - corner.y;
                const int tile = (word & 0x7FF) - code.lithograph.tiles_vram / 32;
                ++count;
                const auto cell = std::find_if(cells.begin(), cells.end(), [&](const auto& of) { return of.x == x && of.y == y; });
                wrong_cells += cell != cells.end() && cell->tile == tile && cell->line == (word >> 13 & 3) && cell->hflip == ((word & 0x800) != 0) &&
                                       cell->vflip == ((word & 0x1000) != 0) && cell->priority == ((word & 0x8000) != 0) ? 0 : 1;
                for (int pixel = 0; pixel < 64; ++pixel)
                {
                    const int px = (word & 0x800) != 0 ? 7 - pixel % 8 : pixel % 8, py = (word & 0x1000) != 0 ? 7 - pixel / 8 : pixel / 8;
                    const auto from = static_cast<std::size_t>(16 * tile + 2 * py + px / 4);
                    const int colour = from < queued[0].words.size() ? queued[0].words[from] >> (4 * (3 - px % 4)) & 15 : -1;
                    const int expected = colour == 0 ? TRANSPARENT : 16 * (word >> 13 & 3) + colour;
                    const int at_x = x + pixel % 8, at_y = y + pixel / 8;
                    const bool inside = at_x >= 0 && at_x < picture.width && at_y >= 0 && at_y < picture.height;
                    wrong_pixels += inside && picture.slots[static_cast<std::size_t>(at_y * picture.width + at_x)] == expected ? 0 : 1;
                }
            }
        }
        CHECK_MSG(count == 140 && wrong_cells == 0, subject.Where("the lithograph: " + std::to_string(wrong_cells) + " cells differ"));
        CHECK_MSG(wrong_pixels == 0, subject.Where("the lithograph: " + std::to_string(wrong_pixels) + " pixels differ"));
    }
}

void CheckLithograph(const Subject& subject)
{
    const Ram ram(subject.symbols);
    CheckPicture(subject, ram);
    const Lag tiles = LagAt(LagSite::LITHO_TILES), fills = LagAt(LagSite::LITHO_FILLS);
    CHECK_MSG(tiles == (Lag{1, false}) && fills == (Lag{0, true}) && WAITS + tiles.frames + (fills.frames > 0 ? 1 : 0) == FRAMES,
              subject.Where("the lithograph's VBlanks"));
    uint16_t seed = 0x2468;
    for (const Case& c : {
             Case{"as the cutscene calls it"}, // Friday off
             Case{"Friday hovers", friday::HOVER, friday::HOVER},
             Case{"Friday flies up, then hovers", friday::FLY_UP, friday::HOVER},
             Case{"Friday sits, then flies down", friday::PERCH, friday::FLY_DOWN},
             Case{"no lag", friday::HOVER, friday::HOVER, {}, {0, true}},
             Case{"lag in the tiles", friday::HOVER, friday::HOVER, {3, false}, {0, true}},
             Case{"lag in the clear", friday::HOVER, friday::HOVER, {}, {1, true}},
             Case{"lag in both", friday::HOVER, friday::HOVER, {2, false}, {4, true}},
             // (A VBlank held in the clear with Friday's other states too)
             Case{"lag in both, Friday off", 0, 0, {1, false}, {1, true}},
             Case{"lag in both, Friday flies up", friday::FLY_UP, friday::HOVER, {1, false}, {1, true}},
             Case{"lag in both, Friday sits", friday::PERCH, friday::FLY_DOWN, {1, false}, {1, true}},
         })
    {
        // (g_RNG round its end too)
        for (const uint16_t from : {seed, static_cast<uint16_t>(0xFFE0)})
        {
            Run(subject, ram, c, from);
        }
        seed = static_cast<uint16_t>(seed * 41 + 0x2F3);
    }
}

} // namespace screens_test
