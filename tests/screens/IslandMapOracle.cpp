// screens_oracle_test's island map (IslandMap, IslandMapLabel) beside DisplayIslandMap on the oracle
// machine:
// --location:  GetIslandMapLocation for every room: the place's name and index.
// --islandmap: DisplayIslandMap from the call to its return, compared at every VBlank: both palettes,
//              the H-int line, the routine's stack frame, g_RNG, every pad read with the d6 it adds by,
//              the sprite table through an adapter, and Friday's own step; the maps it queues for the
//              planes against the picture's cells; the name's glyphs as the game draws them.
//
// The adapter: the game's sprites are VDP entries (a dot for waypoint w in slot w, Friday in 16, her
// place's name in 17 and 18, and 20 on the German ROM), 128 further both ways, which the VDP takes
// modulo 512. Two things the engine leaves out are put back: where half Friday's radius is odd the
// game's mulu takes a negative sine as unsigned, 256 too low; and at a place the map doesn't know the
// game shows its name sprites, with nothing in them.

#include "PictureCode.h"
#include "ScreensOracle.h"
#include "TestHost.h"

#include "../collision/Check.h"

#include "TextEncoding.h"
#include "TextFont.h"
#include "friday/Friday.h"
#include "screens/IslandMap.h"
#include "screens/IslandMapLabel.h"

#include <landstalker/main/GameData.h>
#include <landstalker/main/GraphicsData.h>
#include <landstalker/main/Rom.h>

#include <algorithm>
#include <functional>
#include <random>

namespace screens_test
{
namespace
{
    using namespace screens;
    using Pad = std::function<uint8_t(long frame)>;

    constexpr int NOWHERE = 1; // A room the map has no place for
    // VBlanks before the routine's own part: the room's fade, and the loads
    constexpr int ROOM_FADE = 21;
    constexpr int PROLOGUE = 28;

    std::string Text(const Entry& e)
    {
        return m68k::Hex(e.y, 4) + " " + m68k::Hex(e.size, 2) + " " + m68k::Hex(e.tile, 4) + " " + m68k::Hex(e.x, 4);
    }

    struct Ram
    {
        PaletteRam palette;
        uint32_t sprites, rng, room, pad1, pad2, window, dma_queue, dma_queue_ptr, text_buffer, fg_map, bg_map;
        uint32_t friday, friday_count, friday_next, friday_steps, friday_dx, friday_dy;
        explicit Ram(const Symbols& s)
            : palette(s), sprites(s("g_VDPSpr00_Y")), rng(s("g_RNG")), room(s("g_OriginalRoom")), pad1(s("g_Controller1State")),
              pad2(s("g_Controller2State")), window(s("g_VDPReg18_WindowVPos")), dma_queue(s("g_DMAOpQueue")), dma_queue_ptr(s("g_DMAOpQueuePtr")),
              text_buffer(s("g_ScreenBuffer")), fg_map(s("g_InventoryTilemap")), bg_map(s("g_ForegroundBlocks") + 0x17E),
              friday(s("g_FridayAnimation1")), friday_count(s("g_FridayAnimFramecount")), friday_next(s("g_FridayAnimation2")),
              friday_steps(s("g_FridayPathSteps")), friday_dx(s("g_FridayPathDX")), friday_dy(s("g_FridayPathDY"))
        {
        }
    };

    // DisplayIslandMap's variables, at their offsets from a6
    struct StackFrame
    {
        uint32_t a6 = 0;
        int Word(const Machine& m, uint32_t below) const { return static_cast<int16_t>(m.Peek(a6 - below, 2)); }
        int Byte(const Machine& m, uint32_t below) const { return static_cast<int>(m.Peek(a6 - below, 1)); }
    };

    struct Snapshot
    {
        Words base{}, active{};
        uint16_t hint_line = 0;
        uint16_t rng = 0;
        Table sprites;
        int location = 0, held = 0, waypoint = 0, dot_frame = 0, delay_or_angle = 0, radius = 0, fades = 0, counter = 0, done = 0;
        uint8_t friday = 0, friday_count = 0, friday_next = 0;
    };

    struct Case
    {
        std::string name;
        int mode = 0;
        int room = 0;
        uint16_t seed = 0;
        Pad pad = [](long) { return uint8_t{0}; };
        int frames = 0;          // VBlanks expected, 0: whatever the game takes
        uint8_t friday = 0;      // Friday's states as it is called
        uint8_t friday_next = 0;
        bool lag = false;        // In the loads, the dots planted and the busy wait
        bool own = false;        // The loads' frames the archive's: otherwise none (but for lag's)
    };

    class Runner
    {
    public:
        Runner(const Subject& of)
            : subject(of), ram(of.symbols), outline(of.Local("_outlineName")), busy_wait(of.Local("_busyWait")),
              planted(of.Local("_loadPal") - 12), font(16, 15) // (_loadPal's three instructions before: _preplantRoute's return)
        {
            of.source.GetTextEncoding().MergeMainFont(font, of.source.GetTileImages("MainFont"));
            german = std::string(of.release.name) == "de";
        }

        void Run(const Case& c);
        void CheckMaps();
        int GetCompared() const { return compared; }

    private:
        struct Game
        {
            std::vector<Snapshot> frames;
            Snapshot left;
            std::vector<TestHost::Read> reads;
            std::vector<uint8_t> glyphs; // g_ScreenBuffer as the name is drawn
        };
        Game RunGame(const Case& c, int loading, const GameState::Transient::Friday& friday, const Table& table, const RamPalette& entry);
        // The sprite table the engine's sprites would be
        Table Adapt(const IslandMap::Locals& locals, const std::vector<Placed>& sprites) const;
        void CheckGlyphs(const Case& c, const std::vector<uint8_t>& buffer, const std::optional<Picture>& label);

        const Subject& subject;
        Ram ram;
        uint32_t outline, busy_wait, planted;
        TextFont font;
        bool german;
        int compared = 0;
    };

    Runner::Game Runner::RunGame(const Case& c, int loading, const GameState::Transient::Friday& friday, const Table& table, const RamPalette& entry)
    {
        const Symbols& s = subject.symbols;
        Machine m(subject.rom, s);
        PokeWords(m, ram.palette.base, entry.base);
        PokeWords(m, ram.palette.active, entry.active);
        PokeTable(m, ram.sprites, table);
        m.Poke(ram.dma_queue_ptr, 4, ram.dma_queue);
        m.Poke(m.names.vram_copy_queue_ptr, 4, m.names.vram_copy_queue);
        m.Poke(ram.palette.hint_line, 2, HINT_BACK);
        m.Poke(ram.window, 2, WINDOW_OFF);
        m.Poke(ram.room, 2, static_cast<uint32_t>(c.room));
        m.Poke(ram.rng, 2, c.seed);
        m.Poke(ram.friday, 1, friday.current);
        m.Poke(ram.friday_count, 1, friday.framecount);
        m.Poke(ram.friday_next, 1, friday.next);

        Game game;
        const StackFrame frame{m.cpu.a[7] - 8}; // Under the return address, link's a6
        const auto snap = [&](const Machine& at) {
            Snapshot shot;
            shot.base = PeekWords(at, ram.palette.base);
            shot.active = PeekWords(at, ram.palette.active);
            shot.hint_line = static_cast<uint16_t>(at.Peek(ram.palette.hint_line, 2));
            shot.rng = static_cast<uint16_t>(at.Peek(ram.rng, 2));
            shot.sprites = PeekTable(at, ram.sprites);
            shot.location = frame.Word(at, 0x84);
            shot.held = frame.Byte(at, 0x85);
            shot.waypoint = frame.Word(at, 0x88);
            shot.dot_frame = frame.Word(at, 0x8A);
            shot.delay_or_angle = frame.Word(at, 0x8C);
            shot.radius = frame.Word(at, 0x8E);
            shot.fades = frame.Byte(at, 0x8F);
            shot.counter = frame.Word(at, 0x92);
            shot.done = frame.Word(at, 0x96);
            shot.friday = static_cast<uint8_t>(at.Peek(ram.friday, 1));
            shot.friday_count = static_cast<uint8_t>(at.Peek(ram.friday_count, 1));
            shot.friday_next = static_cast<uint8_t>(at.Peek(ram.friday_next, 1));
            return shot;
        };
        // Its copies are the VDP's (and its movep isn't in the core): CheckMaps has the maps'
        for (const char* copy : {"QueueDMAOp", "JmpInstr1"}) // (The RAM jump Friday's tiles are queued through)
        {
            m.At(s(copy), [](Machine& at) {
                at.Return();
                return true;
            });
        }
        m.At(s("HandleVBlankInterrupt"), [&](Machine& at) {
            game.frames.push_back(snap(at));
            return false;
        });
        m.At(s("UpdateControllerInputs"), [&](Machine& at) {
            // The pads' I/O isn't the machine's: what the read leaves, both pads' bytes (the second none)
            const uint8_t h = static_cast<uint8_t>(at.cpu.d[6] >> 8);
            const uint8_t pressed = c.pad(at.frame);
            at.Poke(ram.pad1, 1, pressed);
            at.Poke(ram.pad2, 1, 0);
            at.Poke(ram.rng, 2, static_cast<uint16_t>(at.Peek(ram.rng, 2) + ControllerEntropy::Add(h, pressed, 0)));
            game.reads.push_back({at.frame, h});
            at.Return();
            return true;
        });
        m.At(outline, [&](Machine& at) {
            for (uint32_t i = 0; i < 2560; ++i)
            {
                game.glyphs.push_back(static_cast<uint8_t>(at.Peek(ram.text_buffer + i, 1)));
            }
            return false;
        });
        m.RaiseAt(outline, loading);
        if (c.lag)
        {
            m.RaiseAt(planted, c.mode == 1 ? 2 : 0);
            m.RaiseAt(busy_wait, 1);
        }
        m.cpu.d[0] = static_cast<uint32_t>(c.mode);
        m.Call("DisplayIslandMap");
        game.left = snap(m);
        return game;
    }

    Table Runner::Adapt(const IslandMap::Locals& locals, const std::vector<Placed>& sprites) const
    {
        const IslandMapRules& rules = subject.data->islandmap->rules;
        const auto word = [](int value) { return static_cast<uint16_t>(value); };
        Table table{};
        const auto name = [&](int x, int y, bool hidden) {
            const int y_word = hidden ? 0xFFFF : y + 128;
            table[17] = {word(y_word), 0x0D, word(x + 128), 0x0D};
            table[18] = {word(y_word), 0x15, word(x + 128 + 32), 0x0D};
            if (german)
            {
                table[20] = {word(y_word), 0x1D, word(x + 128 + 64), 0x09};
            }
        };
        for (const Placed& p : sprites)
        {
            switch (p.role)
            {
            case Role::DOT:
                table[static_cast<std::size_t>(p.index)] = {word(p.y + 128), word(0x2001 + p.frame), word(p.x + 128), 0};
                break;
            case Role::FRIDAY:
            {
                const int angle = locals.angle - 1; // (The next frame's by now)
                const bool low = ((locals.radius >> 1) & 1) != 0 && subject.data->islandmap->sine.Sine(angle << rules.flight.angle_shift) < 0;
                table[16] = {word(p.y + 128 + (low ? 256 : 0)), word(0x4005 + 4 * p.frame), word(p.x + 128), 0x05};
                if (locals.location < 0)
                {
                    // The last of Friday's points, which the names' table follows
                    name(rules.friday_coords.back().x, rules.friday_coords.back().y, (angle & 63) >= 48);
                }
                break;
            }
            case Role::LABEL:
                name(p.x, p.y, p.hidden);
                break;
            case Role::NONE:
                break;
            }
        }
        return table;
    }

    void Runner::Run(const Case& c)
    {
        ++compared;
        const auto where = [&](const std::string& what) { return subject.Where(c.name + ": " + what); };
        std::mt19937 random(c.seed);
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
        // Hers, and hers as the game has her: in an entry the map writes too
        const FridayRules& friday_rules = subject.source.GetFridayRules();
        GameState::Transient::Friday friday;
        friday.current = c.friday;
        friday.next = c.friday_next;
        friday.y = table[FRIDAY_SLOT].y;
        friday.size = static_cast<uint16_t>(table[FRIDAY_SLOT].size << 8 | (FRIDAY_SLOT + 1));
        friday.tile = table[FRIDAY_SLOT].tile;
        friday.x = table[FRIDAY_SLOT].x;
        GameState::Transient::Friday shared = friday;
        const auto clear_shared = [&shared] {
            shared.y = shared.tile = shared.x = 0;
            shared.size = FRIDAY_SLOT + 1;
        };

        const IslandMapRules& rules = subject.data->islandmap->rules;
        const int loading = c.lag ? 3 : c.own ? rules.GetLoading(rules.Find(c.room).location) : 0;
        const Game game = RunGame(c, loading, friday, table, entry);

        auto data = subject.data;
        if (!c.own)
        {
            auto timed = std::make_shared<ScreenData>(*subject.data);
            timed->islandmap->rules.loading = {std::vector<int>(rules.friday_coords.size(), loading), loading};
            data = timed;
        }
        const auto label = MakeIslandMapLabel(rules, c.room, font, [&](int id) { return subject.source.GetItemOrMenuString(static_cast<uint16_t>(id)); });
        CheckGlyphs(c, game.glyphs, label);
        IslandMap map(data, c.mode, c.room, label, entry);
        TestHost host;
        host.pad = c.pad;
        host.random.SetSeed(c.seed);
        if (c.lag)
        {
            host.lag = [](LagSite site) {
                return site == LagSite::MAP_PREPLANT ? Lag{2, false} : site == LagSite::MAP_EPILOGUE ? Lag{1, false} : Lag{};
            };
        }

        const int setup = PROLOGUE + loading; // The first VBlank after the sprites' clear
        const bool flight = c.mode == 3;
        std::vector<Placed> before;
        bool ended = false;
        std::size_t frame = 0;
        int wrong = 0;
        // A frame's checks, one failure told a kind; a case stops at the tenth
        const auto check = [&](bool ok, const std::string& what) {
            CHECK_MSG(ok, where("VBlank " + std::to_string(frame) + ": " + what));
            wrong += ok ? 0 : 1;
        };
        while (true)
        {
            const Wait wait = map.Step(host);
            if (wait == Wait::DONE || wrong >= 10)
            {
                break;
            }
            if (frame >= game.frames.size())
            {
                check(false, "the game has returned");
                break;
            }
            const Snapshot& shot = game.frames[frame];
            const IslandMap::Locals& locals = map.GetLocals();
            const Shown* shown = map.GetShown();
            const std::vector<Placed> sprites = shown ? shown->sprites : std::vector<Placed>();
            check((shown != nullptr) == (static_cast<int>(frame) >= ROOM_FADE), "the map is up");

            // The map's writes to the entry Friday has
            const auto dot = [](const std::vector<Placed>& of) {
                return std::find_if(of.begin(), of.end(), [](const Placed& p) { return p.role == Role::DOT && p.index == FRIDAY_SLOT; });
            };
            if (static_cast<int>(frame) == setup || (!ended && static_cast<int>(frame) > setup && shown && shown->pictures.empty()))
            {
                clear_shared();
                ended = static_cast<int>(frame) > setup;
            }
            if (const auto now = dot(sprites); now != sprites.end())
            {
                const auto was = dot(before);
                if (was == before.end() || was->frame != now->frame)
                {
                    shared.y = static_cast<uint16_t>(now->y + 128);
                    shared.size = FRIDAY_SLOT + 1;
                    shared.tile = static_cast<uint16_t>(0x2001 + now->frame);
                    shared.x = static_cast<uint16_t>(now->x + 128);
                }
            }
            before = sprites;
            if (wait == Wait::VBLANK)
            {
                friday::Step(friday, friday_rules, {host.blanked, false});
                friday::Step(shared, friday_rules, {host.blanked, false});
            }
            const auto states = [](const GameState::Transient::Friday& f) { return std::array<uint8_t, 3>{f.current, f.framecount, f.next}; };
            const std::array<uint8_t, 3> hers{shot.friday, shot.friday_count, shot.friday_next};
            check(states(friday) == hers && states(shared) == hers, "Friday's own step");

            check(map.GetPalette().base == shot.base, "the base palette");
            check(map.GetPalette().active == shot.active, "the palette");
            check(shot.hint_line == (host.blanked ? HINT_PARKED : HINT_BACK), "the H-int line");
            check(shot.rng == host.random.GetSeed(), "g_RNG");

            Table expected = static_cast<int>(frame) < setup ? table : Adapt(locals, sprites);
            expected[FRIDAY_SLOT] = {shared.y, shared.tile, shared.x, static_cast<uint8_t>(shared.size >> 8)};
            for (std::size_t slot = 0; slot < expected.size(); ++slot)
            {
                Entry a = expected[slot], b = shot.sprites[slot];
                if (slot >= 16 && slot <= 20 && a.y != 0xFFFF && b.y != 0xFFFF)
                {
                    a.y &= 0x1FF;
                    b.y &= 0x1FF;
                    a.x &= 0x1FF;
                    b.x &= 0x1FF;
                }
                check(a == b, a == b ? std::string() : "sprite " + std::to_string(slot) + ": " + Text(a) + ", the game's " + Text(b));
            }

            if (static_cast<int>(frame) >= setup && !ended)
            {
                check(locals.location == shot.location, "the place");
                if (flight)
                {
                    check(static_cast<int16_t>(locals.angle) == shot.delay_or_angle, "the angle");
                    check(locals.radius == shot.radius, "the radius");
                    check((locals.held != 0) == (shot.held != 0), "the buttons held");
                    check(locals.fades == shot.fades, "the fades");
                    check(locals.counter == shot.counter, "the fade's counter");
                }
                else
                {
                    check(locals.waypoint == shot.waypoint, "the waypoint");
                    check(locals.dot_frame == shot.dot_frame, "the dot's frame");
                    check(locals.dot_delay == shot.delay_or_angle, "the dot's wait");
                }
                check(locals.done == (shot.done != 0), "done");
            }
            host.Frame(wait);
            ++frame;
        }

        CHECK_MSG(frame == game.frames.size(), where(std::to_string(frame) + " VBlanks, the game's " + std::to_string(game.frames.size())));
        CHECK_MSG(c.frames == 0 || static_cast<int>(game.frames.size()) == c.frames,
                  where("the game's " + std::to_string(game.frames.size()) + " VBlanks, expected " + std::to_string(c.frames)));
        CHECK_MSG(host.reads == game.reads, where("the pad's reads"));
        const Snapshot& left = game.left;
        CHECK_MSG(map.GetPalette().base == left.base && left.base == entry.base, where("the base palette it leaves"));
        CHECK_MSG(map.GetPalette().active == left.active, where("the palette it leaves"));
        CHECK_MSG(left.hint_line == (host.blanked ? HINT_PARKED : HINT_BACK) && left.hint_line == HINT_PARKED, where("the H-int line it leaves"));
        CHECK_MSG(left.rng == host.random.GetSeed(), where("the g_RNG it leaves"));
    }

    // The game's glyphs are the label picture's in the first slot. (It blits whole bytes: an even pixel
    // with nothing to its right leaves colour 10 there, which its outline then takes for a glyph's.)
    void Runner::CheckGlyphs(const Case& c, const std::vector<uint8_t>& buffer, const std::optional<Picture>& label)
    {
        const IslandMapRules& rules = subject.data->islandmap->rules;
        CHECK_MSG(buffer.size() == 2560, subject.Where(c.name + ": the name is drawn once"));
        CHECK_MSG(label.has_value() == (rules.Find(c.room).location >= 0), subject.Where(c.name + ": a name"));
        if (buffer.size() != 2560)
        {
            return;
        }
        int wrong = 0;
        for (int y = 0; y < 16; ++y)
        {
            for (int x = 0; x < 320; ++x)
            {
                // Cells in columns, two tiles high
                const auto at = [&](int column) {
                    const uint8_t byte = buffer[static_cast<std::size_t>(column / 8 * 64 + y * 4 + column % 8 / 2)];
                    return column % 2 == 0 ? byte >> 4 : byte & 15;
                };
                const int left = label ? x + label->origin_x : -1, top = label ? y + label->origin_y : -1;
                const bool set = label && left >= 0 && left < label->width && top >= 0 && top < label->height &&
                                 label->slots[static_cast<std::size_t>(top * label->width + left)] == rules.label.colour;
                const int pixel = at(x);
                const bool ok = set ? pixel == rules.label.colour : pixel == 0 || (pixel == 10 && x % 2 == 1 && at(x - 1) == rules.label.colour);
                wrong += ok ? 0 : 1;
            }
        }
        CHECK_MSG(wrong == 0, subject.Where(c.name + ": " + std::to_string(wrong) + " of the name's pixels differ"));
    }

    // The two maps as the code queues them for the planes, and the picture made from them
    void Runner::CheckMaps()
    {
        const Landstalker::GameData gd{Landstalker::Rom(subject.build.string() + ".bin")};
        const auto code = CodeFor(subject.release);
        const Landstalker::ScreenPictures pictures(*gd.GetGraphicsData(), code);
        const auto& cells = pictures.Cells("IslandMap");
        CHECK_MSG(cells.size() == 2 * 40 * 25, subject.Where("the map's cells"));
        Machine m(subject.rom, subject.symbols);
        m.Poke(ram.dma_queue_ptr, 4, ram.dma_queue);
        m.Poke(m.names.vram_copy_queue_ptr, 4, m.names.vram_copy_queue);
        m.Poke(ram.palette.hint_line, 2, HINT_BACK);
        m.Poke(ram.window, 2, WINDOW_OFF);
        int planes = 0;
        m.At(subject.symbols("QueueDMAOp"), [&](Machine& at) {
            const auto plane = static_cast<uint16_t>(at.cpu.a[1]);
            if (plane < 0xC000) // Tiles
            {
                at.Return();
                return true;
            }
            const int layer = planes++;
            const auto& map = layer == 0 ? code.island_fg : code.island_bg;
            const uint32_t from = layer == 0 ? ram.fg_map : ram.bg_map;
            CHECK_MSG(layer < 2 && plane == map.plane && (at.cpu.a[0] & 0xFFFFFF) == from && (at.cpu.d[0] & 0xFFFF) == 25 * 64,
                      subject.Where("plane " + m68k::Hex(plane, 4) + "'s copy"));
            int wrong = 0, count = 0;
            for (const auto& cell : cells)
            {
                if (cell.layer != layer)
                {
                    continue;
                }
                ++count;
                const auto word = at.Peek(from + static_cast<uint32_t>(cell.y / 8 * 128 + cell.x / 8 * 2), 2);
                const auto expected = static_cast<uint32_t>(cell.line << 13 | cell.hflip << 11 | cell.vflip << 12 | cell.priority << 15 |
                                                            (cell.tile + map.tiles_vram / 32));
                wrong += word == expected ? 0 : 1;
            }
            CHECK_MSG(count == 40 * 25 && wrong == 0, subject.Where("plane " + m68k::Hex(plane, 4) + ": " + std::to_string(wrong) + " cells differ"));
            // Its first cell on the screen: a plane is 64 cells wide, its scroll 0
            const int first = (plane & 0x1FFF) / 2;
            const Point at_screen{first % 64 * 8, first / 64 * 8};
            const auto& placed = subject.data->layout->islandmap.pictures;
            CHECK_MSG(placed.size() == 1 && placed[0].at.x == at_screen.x && placed[0].at.y == at_screen.y, subject.Where("the picture's place"));
            at.Return();
            return true;
        });
        m.cpu.d[0] = 0;
        m.Call("DisplayIslandMap");
        CHECK_MSG(planes == 2, subject.Where("both planes are copied"));
    }

    // Pressed in the loop's frame p (its first read is the frame the setup ends in)
    Pad PressIn(int p, uint8_t button = 0x10)
    {
        return [p, button](long frame) { return frame == PROLOGUE + p - 1 ? button : uint8_t{0}; };
    }
}

void CheckLocations(const Subject& subject)
{
    const Symbols& s = subject.symbols;
    const IslandMapRules& rules = subject.data->islandmap->rules;
    Machine m(subject.rom, s);
    int name = -1;
    m.At(s("LoadUncompressedString"), [&name](Machine& at) {
        name = static_cast<uint16_t>(at.cpu.d[1]);
        return false;
    });
    int known = 0;
    for (int room = 0; room < 0x400; ++room)
    {
        m.Poke(s("g_OriginalRoom"), 2, static_cast<uint32_t>(room));
        name = -1;
        m.Call("GetIslandMapLocation");
        const int location = static_cast<int8_t>(m.cpu.d[6]);
        const auto& found = rules.Find(room);
        known += location >= 0 ? 1 : 0;
        CHECK_MSG(found.location == location && found.name == name,
                  subject.Where("room " + std::to_string(room) + ": place " + std::to_string(found.location) + ", name " + std::to_string(found.name) +
                                "; the game's " + std::to_string(location) + ", " + std::to_string(name)));
    }
    CHECK_MSG(known == static_cast<int>(rules.locations.size()), subject.Where(std::to_string(known) + " rooms with a place"));
}

void CheckIslandMap(const Subject& subject)
{
    Runner runner(subject);
    runner.CheckMaps();

    std::vector<int> rooms;
    for (const auto& place : subject.data->islandmap->rules.locations)
    {
        rooms.push_back(place.room);
    }
    rooms.push_back(NOWHERE);
    const int home = rooms.front();

    uint16_t seed = 0x1357;
    const auto run = [&](Case c) {
        c.name = "mode " + std::to_string(c.mode) + ", room " + std::to_string(c.room) + ", " + c.name;
        c.seed = seed;
        seed = static_cast<uint16_t>(seed * 41 + 0x2F3);
        runner.Run(c);
    };

    // The voyages: the pad is nothing to them
    for (const int mode : {0, 1})
    {
        const int frames = mode == 0 ? 366 : 302;
        Case c{"", mode, home};
        c.frames = frames;
        run(c);
        c.room = NOWHERE;
        c.pad = [](long) { return uint8_t{0xFF}; };
        run(c);
        c.lag = true;
        c.name = "lag";
        c.frames = frames + (mode == 0 ? 4 : 6);
        run(c);
        c = {"Friday hovers", mode, home};
        c.friday = friday::HOVER;
        c.friday_next = friday::HOVER;
        run(c);
        c = {"Friday flies up, then hovers", mode, home};
        c.friday = friday::FLY_UP;
        c.friday_next = friday::HOVER;
        run(c);
        c = {"Friday sits, then flies down", mode, home};
        c.friday = friday::PERCH;
        c.friday_next = friday::FLY_DOWN;
        run(c);
    }

    // Every place, whatever the pad does
    const auto any_pad = [](unsigned script) {
        return [script](long frame) {
            std::mt19937 random(script * 65537u + static_cast<unsigned>(frame / 5));
            const auto drawn = random();
            return (drawn & 7) < 5 ? uint8_t{0} : static_cast<uint8_t>(drawn >> 8);
        };
    };
    unsigned script = 1;
    for (const int mode : {0, 1, 2, 3, 3})
    {
        for (const int room : rooms)
        {
            Case c{"pad script " + std::to_string(script), mode, room};
            c.pad = any_pad(script++);
            run(c);
        }
    }

    // Still: held for a while or not, then pressed, any button or direction
    constexpr int LIT = PROLOGUE + 21;
    for (const uint8_t button : {0x80, 0x10, 0x01, 0x08})
    {
        Case c{"held 7, pressed after 12", 2, home};
        c.pad = [button](long frame) { return frame < LIT + 7 || frame >= LIT + 19 ? button : uint8_t{0}; };
        c.frames = 71 + 19;
        run(c);
        c.name = "pressed after 1";
        c.pad = [button](long frame) { return frame > LIT ? button : uint8_t{0}; };
        c.frames = 71 + 1;
        run(c);
    }

    // The flight, at each place
    for (const int room : rooms)
    {
        for (const int press : {29, 48, 100})
        {
            Case c{"pressed in " + std::to_string(press), 3, room};
            c.pad = PressIn(press);
            run(c);
        }
    }
    // Pressed in each of its first frames
    for (int press = 1; press <= 60; ++press)
    {
        Case c{"pressed in " + std::to_string(press), 3, rooms[static_cast<std::size_t>(press) % rooms.size()]};
        // (Before it has faded in a press does nothing: another then)
        c.pad = [press](long frame) { return PressIn(press)(frame) != 0 || frame == 150 ? uint8_t{0x40} : uint8_t{0}; };
        run(c);
    }
    Case c{"a direction", 3, home};
    c.pad = PressIn(70, 0x02);
    run(c);
    c = {"held from the start, let go, pressed", 3, home};
    c.pad = [](long frame) { return frame < 90 || frame == 120 ? uint8_t{0x20} : uint8_t{0}; };
    run(c);
    c = {"held from the start, another button, let go, pressed", 3, home};
    c.pad = [](long frame) { return frame < 60 ? uint8_t{0x20} : frame < 90 || frame >= 120 ? uint8_t{0x01} : uint8_t{0}; };
    run(c);
    c = {"no press for 5000 frames", 3, home};
    c.pad = PressIn(5000);
    run(c);
    c = {"lag", 3, home};
    c.pad = PressIn(80);
    c.lag = true;
    run(c);
    // With the release's own loads, at each place
    const IslandMapRules& rules = subject.data->islandmap->rules;
    for (const int room : rooms)
    {
        const int loading = rules.GetLoading(rules.Find(room).location);
        c = {"its own loads", 0, room};
        c.own = true;
        c.frames = 366 + loading;
        run(c);
        c.mode = 1;
        c.name = "its own loads";
        c.frames = 302 + loading;
        run(c);
        c.mode = 2;
        c.name = "its own loads";
        c.frames = 0;
        c.pad = PressIn(40 + loading);
        run(c);
        c.mode = 3;
        c.name = "its own loads";
        c.frames = 0;
        c.pad = PressIn(60 + loading);
        run(c);
    }
    CHECK_MSG(runner.GetCompared() == 12 + 8 + 12 * static_cast<int>(rooms.size()) + 60 + 5, subject.Where("every case ran"));
}

} // namespace screens_test
