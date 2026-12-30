// friday_tests: Friday's overlay animation (src/friday/Friday.h) frame by frame on hand-made rules
// with the game's values (fridayanimation.asm's operands, its sway table, short paths): each state's
// start, steps and end, the wing frames, the flight up's 17th step reading past the table, the
// hover's quadrants, the spell's frames, sound, flashes and end, a path's DIVS steps landing on
// each point, the gate, the values past PATH_15; the journal's entry undone; and the strict read of
// entities/friday.yaml (ParseFridayRules) refusing what the game can't hold. Needs no ROM or
// archive: friday_oracle_test runs the same against each release's own code.
#include "Check.h"
#include "TickJournal.h"
#include "friday/Friday.h"
#include "friday/FridayRules.h"

#include <yaml-cpp/yaml.h>

#include <stdexcept>
#include <string>
#include <vector>

namespace
{
    // The game's values (entities/friday.yaml as liblandstalker reads every release)
    FridayRules Rules()
    {
        FridayRules r;
        r.size = 0x0A08;
        r.tile = 0xC7F0;
        r.graphic = 0x63;
        r.vram = 0x7F0;
        r.frame_tiles = 4;
        r.fly_up_y = 0xC8;
        r.fly_up_x = 0x118;
        r.fly_up_speed = 2;
        r.sway_step = 4;
        r.sway_centre = 0x118;
        r.sway_end = 0x40;
        const int8_t table[8] = {-3, -7, -10, -12, -13, -14, -15, -16};
        // The code after the table, as the index reads it (past_end)
        const int8_t past[56] = {12, 0, 0, 17, 98, 14, 66, 57, 0, -1, 17, 76, 19, -4, 0, 18, 0, -1, 17, 75, 16, 57, 0, -1, 17, 76, 88, 57,
                                 0, -1, 17, 76, -28, 8, 12, 0, 0, 32, 100, 78, 2, 64, 0, 31, 12, 0, 0, 8, 101, 22, 12, 0, 0, 16, 101, 8};
        for (int i = 0; i < 8; ++i)
        {
            r.sway[static_cast<std::size_t>(i)] = table[i];
        }
        for (int i = 0; i < 56; ++i)
        {
            r.sway[static_cast<std::size_t>(8 + i)] = past[i];
        }
        r.hover_speed = 1;
        r.hover_x = 0x118;
        r.shake_step = 1;
        r.perch_y = 0xA6;
        r.perch_x = 0x115;
        r.fly_down_speed = 2;
        r.spell_tiles = 8;
        r.spell_second_at = 0x0A;
        r.spell_second_frame = 4;
        r.spell_third_at = 0x1E;
        r.spell_third_frame = 8;
        r.spell_sound = 0x76;
        r.spell_end = 0x3C;
        r.flash_colour = 0x0EEE;
        r.flash_cram = {0xC0000000, 0xC01E0000};
        r.path_flap_step = 4;
        for (std::size_t i = 0; i < FridayRules::PATHS; ++i)
        {
            r.paths.push_back({0xA8, 0x1C0, {{2, 0x1C0 - 10, 0xA8 + 7}, {0, 0x100, 0x90}}});
        }
        return r;
    }

    void FlyUpAndDown(const FridayRules& r)
    {
        friday::State s;
        friday::Start(s, friday::FLY_UP, friday::HOVER);
        // The start: placed, no wing frame
        auto f = friday::Step(s, r);
        CHECK(f.stepped && f.tiles.empty());
        CHECK_EQ(s.current, 2);
        CHECK_EQ(s.y, 0xC8);
        CHECK_EQ(s.x, 0x118);
        CHECK_EQ(s.size, 0x0A08);
        CHECK_EQ(s.tile, 0xC7F0);
        // 17 steps up, swaying, a wing frame each; the 17th reads the table's index $1F: the code's $FF
        std::vector<uint16_t> xs;
        for (int i = 0; i < 17; ++i)
        {
            f = friday::Step(s, r);
            CHECK_EQ(f.tiles.size(), std::size_t{1});
            xs.push_back(s.x);
        }
        CHECK_EQ(xs[0], 0x118 - 3);  // index 0
        CHECK_EQ(xs[7], 0x118 - 16); // index 7
        CHECK_EQ(xs[8], 0x118 - 16); // index 8 mirrored: 7
        CHECK_EQ(xs[15], 0x118 - 3); // index $F: 0
        CHECK_EQ(xs[16], 0x117);     // index $10 mirrored: $1F, past the table
        CHECK_EQ(s.y, 0xC8 - 2 * 17);
        CHECK_EQ(s.current, friday::HOVER); // past the count's $40: on to next
        CHECK_EQ(s.framecount, 0x44);
        // Wing frames: the count's bits 2-3 (andi #$C), after its step
        CHECK_EQ(f.tiles[0].frame, 0x44 & 0x0C);
        CHECK_EQ(f.tiles[0].count, 4);
        CHECK_EQ(f.tiles[0].graphic, 0x63u);
        CHECK_EQ(f.tiles[0].vram, 0x7F0);
        // Hover: the count restarts; 32 steps then on to next with no frame
        friday::Start(s, friday::HOVER, friday::FLY_DOWN);
        int framed = 0;
        int steps = 0;
        while (s.current != friday::FLY_DOWN && steps < 100)
        {
            f = friday::Step(s, r);
            framed += static_cast<int>(f.tiles.size());
            ++steps;
        }
        CHECK_EQ(steps, 33);
        CHECK_EQ(framed, 32);
        // Down and gone: Y cleared, off, next cleared
        const uint16_t y = s.y;
        steps = 0;
        while (s.current != friday::OFF && steps < 100)
        {
            f = friday::Step(s, r);
            ++steps;
        }
        CHECK_EQ(steps, 17);
        CHECK(f.tiles.empty());
        CHECK_EQ(s.y, 0);
        CHECK_EQ(s.next, 0);
        (void)y;
        // Off: nothing
        f = friday::Step(s, r);
        CHECK(!f.stepped);
    }

    void Spell(const FridayRules& r)
    {
        friday::State s;
        friday::Start(s, friday::SPELL, friday::FLY_DOWN);
        std::vector<friday::Frame> frames;
        while (s.current != friday::PERCH && frames.size() < 200)
        {
            frames.push_back(friday::Step(s, r));
        }
        CHECK_EQ(frames.size(), std::size_t{0x3D}); // counts 0 to $3C
        CHECK_EQ(s.next, friday::PERCH);
        CHECK(frames[0].tiles.size() == 1 && frames[0].tiles[0].frame == 0 && frames[0].tiles[0].count == 8);
        CHECK(frames[0x0A].tiles.size() == 1 && frames[0x0A].tiles[0].frame == 4);
        CHECK(frames[0x1E].tiles.size() == 1 && frames[0x1E].tiles[0].frame == 8);
        CHECK(frames[0x1E].sounds == std::vector<uint16_t>{0x76});
        CHECK(frames[0x1D].tiles.empty() && frames[0x1D].cram.empty());
        CHECK(frames[0x1F].cram.size() == 2 && frames[0x1F].cram[0].colour == 0 && frames[0x1F].cram[1].command == 0xC01E0000);
        CHECK(frames[0x20].cram.size() == 2 && frames[0x20].cram[0].colour == 0x0EEE && frames[0x20].cram[0].command == 0xC0000000);
        CHECK(frames[0x3C].cram.empty() && frames[0x3C].tiles.empty());
        // Then the perch: placed, on to next (PERCH again), a wing frame
        const auto f = friday::Step(s, r);
        CHECK(s.y == 0xA6 && s.x == 0x115 && s.current == friday::PERCH && f.tiles.size() == 1);
    }

    void Paths(const FridayRules& r)
    {
        friday::State s;
        friday::Start(s, friday::Path(3), friday::FLAP);
        // The start, and the first step at once: 10 left over 3 steps, then 7 down
        auto f = friday::Step(s, r);
        CHECK_EQ(s.current, friday::Path(3) + 1);
        CHECK_EQ(s.path, 2);
        CHECK_EQ(s.moves_read, 1);
        std::vector<uint16_t> xs = {s.x}, ys = {s.y};
        for (int i = 0; i < 2; ++i)
        {
            f = friday::Step(s, r);
            xs.push_back(s.x);
            ys.push_back(s.y);
        }
        // DIVS truncates: -10/3 = -3, -7/2 = -3, -4/1 = -4; 7/3 = 2, 5/2 = 2, 3/1 = 3
        CHECK(xs == (std::vector<uint16_t>{0x1C0 - 3, 0x1C0 - 6, 0x1C0 - 10}));
        CHECK(ys == (std::vector<uint16_t>{0xA8 + 2, 0xA8 + 4, 0xA8 + 7}));
        CHECK_EQ(s.steps, 0);
        // The second move: one step there
        f = friday::Step(s, r);
        CHECK(s.x == 0x100 && s.y == 0x90 && s.moves_read == 2);
        CHECK_EQ(s.framecount, 16);
        // The end word: on to next, a wing frame
        f = friday::Step(s, r);
        CHECK(s.current == friday::FLAP && f.tiles.size() == 1);
        // PATH_15's second value runs on; past it ($6F) the state is cleared
        friday::Start(s, 0x6F, friday::PERCH);
        friday::Step(s, r);
        CHECK_EQ(s.current, friday::OFF);
        // A path never started ends at once
        friday::State fresh;
        friday::Start(fresh, friday::Path(1) + 1, friday::PERCH);
        f = friday::Step(fresh, r);
        CHECK(fresh.current == friday::PERCH && f.tiles.size() == 1);
    }

    void ShakeAndGate(const FridayRules& r)
    {
        friday::State s;
        friday::Start(s, friday::PERCH, friday::SHAKE);
        friday::Step(s, r);
        CHECK(s.current == friday::SHAKE && s.framecount == 1);
        friday::Step(s, r); // count 2: back
        CHECK(s.y == 0xA6 - 1 && s.x == 0x115 - 1);
        friday::Step(s, r); // count 3: on
        CHECK(s.y == 0xA6 && s.x == 0x115);
        // Gated: nothing at all
        const friday::State before = s;
        CHECK(!friday::Step(s, r, {true, false}).stepped);
        CHECK(!friday::Step(s, r, {false, true}).stepped);
        CHECK(s == before);
        // FROZEN: stepped, unchanged
        friday::Start(s, friday::FROZEN, friday::PERCH);
        const friday::State frozen = s;
        const auto f = friday::Step(s, r);
        CHECK(f.stepped && f.tiles.empty() && s == frozen);
        CHECK(std::string(friday::StateName(0x52)) == "PATH_1" && std::string(friday::StateName(0x6D)) == "PATH_15" &&
              std::string(friday::StateName(0x6F)).empty() && std::string(friday::StateName(0x12)) == "HOVER");
    }

    void Journal()
    {
        GameStateRules rules{512, 64, 512, 800, 0x01, 0x02F, 0xFFFF, 0x3200, 62, 0x100, 0x100};
        GameState state(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 9; });
        TickJournal journal;
        SpriteList bodies;
        std::vector<uint8_t> sounds;
        GameRandom random;
        const auto mark = journal.Here(sounds, random);
        journal.Friday(state);
        friday::Start(state.transient.friday, friday::FLY_UP, friday::HOVER);
        state.transient.friday.framecount = 9;
        journal.Friday(state); // (once per mark)
        CHECK_EQ(journal.Size(), std::size_t{1});
        journal.RollBack(mark, bodies, sounds, random);
        CHECK(state.transient.friday == GameState::Transient::Friday{});
    }

    std::string Refusal(const std::string& yaml)
    {
        try
        {
            ParseFridayRules(YAML::Load(yaml), "friday.yaml");
        }
        catch (const std::exception& e)
        {
            return e.what();
        }
        return {};
    }

    void Read()
    {
        // A file as liblandstalker writes it, with one path of one move
        std::string good =
            "sprite: {size: 0xa08, tile: 0xc7f0, graphic: 0x63, vram: 0x7f0, frame_tiles: 4}\n"
            "fly_up: {y: 0xc8, x: 0x118, speed: 2}\n"
            "sway: {step: 4, centre: 0x118, end: 0x40, table: [-3, -7, -10, -12, -13, -14, -15, -16], past_end: [";
        for (int i = 0; i < 56; ++i)
        {
            good += (i ? ", " : "") + std::to_string(i - 20);
        }
        good += "]}\nhover: {speed: 1, x: 0x118}\nshake: {step: 1}\nperch: {y: 0xa6, x: 0x115}\nfly_down: {speed: 2}\n"
                "spell: {tiles: 8, second_at: 10, second_frame: 4, third_at: 30, third_frame: 8, sound: 0x76, end: 60, "
                "flash_colour: 0xeee, flash_cram: [0xc0000000, 0xc01e0000]}\npath: {flap_step: 4}\npaths:\n";
        for (int i = 0; i < 15; ++i)
        {
            good += "  - start: {y: 168, x: 448}\n    moves: [{steps: 5, x: 416, y: 176}]\n";
        }
        CHECK_MSG(Refusal(good).empty(), Refusal(good));
        const FridayRules r = ParseFridayRules(YAML::Load(good), "friday.yaml");
        CHECK(r.sway[8] == -20 && r.sway[63] == 35 && r.paths.size() == 15 && r.paths[14].moves[0].x == 416);
        const auto refused = [&](const std::string& from, const std::string& to, const std::string& why)
        {
            std::string yaml = good;
            const auto at = yaml.find(from);
            CHECK_MSG(at != std::string::npos, from);
            yaml.replace(at, from.size(), to);
            const std::string message = Refusal(yaml);
            CHECK_MSG(message.find(why) != std::string::npos, "'" + why + "' in '" + message + "'");
        };
        refused("fly_down: {speed: 2}", "fly_down: {speed: 9}", "fly_down.speed must hold numbers from 1 to 8");
        refused("shake: {step: 1}\n", "", "friday.yaml lacks shake");
        refused("hover: {speed: 1, x: 0x118}", "hover: {speed: 1, x: 0x118, y: 3}", "hover has an unknown key y");
        refused("table: [-3,", "table: [-300,", "sway.table must hold numbers from -128 to 127");
        refused("past_end: [-20, ", "past_end: [", "sway.past_end must be a list of 56 numbers");
        refused("{steps: 5,", "{steps: 32768,", "paths[0].moves[0].steps must hold numbers from 0 to 32767");
        refused("paths:\n  - start: {y: 168, x: 448}\n    moves: [{steps: 5, x: 416, y: 176}]\n", "paths:\n", "paths must be a list of 15 paths");
        refused("graphic: 0x63", "graphic: -1", "sprite.graphic must hold numbers");
        refused("path: {flap_step: 4}\n", "path: {flap_step: 4}\nwings: {}\n", "unknown key wings");
    }
}

int main()
{
    const FridayRules rules = Rules();
    FlyUpAndDown(rules);
    Spell(rules);
    Paths(rules);
    ShakeAndGate(rules);
    Journal();
    Read();
    std::printf("%d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
