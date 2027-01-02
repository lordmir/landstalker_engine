// palette_lines_test (T4): the palette lines the session keeps, the own colours and the tone beside the
// game's words, with no ROM or archive.
//
//   - PaletteAnimator: an animation of own colours steps on the game's frames as one of words does, with
//     or without words beside it, and its words as before; Restore puts the base's back; the poison's
//     Fill makes the tone the fill's, over every colour; SetBase keeps the tone it is given, which
//     Restore and the animations leave; WriteCram writes a word alone; what g_Pal0Active holds
//     (GetActive) is the same with own colours or without.
//   - RoomEntities: an entity's line has its type's own colours, in line 1 and in line 3, the status
//     bar's words and a projectile's glow as they were; two types of the same words and other own
//     colours have a line each; the burn overlay's line has none.
#include "Check.h"

#include "PaletteAnimator.h"
#include "PaletteOps.h"
#include "RoomEntities.h"

#include <array>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace
{
    constexpr int A = 64, B = 70, LAST = OwnColours::LAST;

    PaletteLine MakeLine()
    {
        PaletteLine line;
        for (std::size_t i = 0; i < line.words.size(); ++i)
        {
            line.words[i] = static_cast<uint16_t>(i * 0x022 & 0xEEE);
        }
        line.own.Set(A, 0x102030FFu);
        line.own.Set(B, 0x405060FFu);
        return line;
    }

    RoomGraphics MakeRoom(std::vector<RoomPaletteAnimation> animations)
    {
        RoomGraphics room;
        room.palette = MakeLine();
        room.palette_animations = std::move(animations);
        return room;
    }

    RoomPaletteAnimation Words()
    {
        RoomPaletteAnimation words;
        words.slots = {8, 9, 24}; // (24: line 1's, which the room's line hasn't)
        words.steps = {{0x002, 0x004, 0x006}, {0x020, 0x040, 0x060}, {0x200, 0x400, 0x600}};
        words.delay = 4;
        return words;
    }

    RoomPaletteAnimation Own()
    {
        RoomPaletteAnimation own;
        own.own_slots = {B, LAST};
        own.own_steps = {{0x010101FFu, 0x02020280u}, {0x030303FFu, 0x04040480u}, {0x050505FFu, 0x06060680u}};
        own.delay = 4;
        return own;
    }

    void Animations()
    {
        RoomPaletteAnimation both = Words();
        both.own_slots = Own().own_slots;
        both.own_steps = Own().own_steps;
        for (const bool with_words : {false, true})
        {
            const std::string what = with_words ? "own colours beside words" : "own colours alone";
            PaletteAnimator animator;
            animator.Reset(MakeRoom({with_words ? both : Own()}));
            CHECK_MSG(animator.GetPalette() == MakeLine() && animator.GetBase() == MakeLine(), what + ": the room's as it is set");
            PaletteLine expected = MakeLine();
            for (const uint16_t counter : {uint16_t{1}, uint16_t{2}, uint16_t{3}, uint16_t{4}, uint16_t{5}, uint16_t{8}, uint16_t{12}, uint16_t{15}, uint16_t{16}, uint16_t{0xFFFC}})
            {
                const PaletteLine before = expected;
                if (counter % 4 == 0)
                {
                    const std::size_t step = (counter / 4) % 3;
                    expected.own.Set(B, Own().own_steps[step][0]);
                    expected.own.Set(LAST, Own().own_steps[step][1]);
                    if (with_words)
                    {
                        expected.words[8] = Words().steps[step][0];
                        expected.words[9] = Words().steps[step][1];
                    }
                }
                CHECK_MSG(animator.OnTick(counter) == (expected != before), what + ": whether frame " + std::to_string(counter) + " changed it");
                CHECK_MSG(animator.GetPalette() == expected, what + ": on frame " + std::to_string(counter));
            }
            CHECK_MSG(animator.GetActive() == MakeLine().words && animator.GetBase() == MakeLine(), what + ": nothing of it in the game's RAM");
            CHECK_MSG(animator.Restore() && animator.GetPalette() == MakeLine(), what + ": restored");
            CHECK_MSG(!animator.GetPalette().own.Has(LAST), what + ": a colour the line hasn't of its own gone again");
            CHECK(!animator.Restore());
        }
        // An animation with neither
        PaletteAnimator still;
        still.Reset(MakeRoom({RoomPaletteAnimation{}}));
        CHECK(!still.OnTick(0) && still.GetPalette() == MakeLine());
    }

    void FillAndBase()
    {
        PaletteAnimator animator;
        animator.Reset(MakeRoom({Own()}));
        // The poison's flash: the tone replaced, the own colours themselves as they are
        CHECK(animator.Fill(0xEEE));
        CHECK(!animator.Fill(0xEEE));
        CHECK(animator.GetPalette().tone == FillTone(0xEEE) && animator.GetPalette().own == MakeLine().own);
        CHECK_EQ(ToneRgb(animator.GetPalette().own.rgba[B], animator.GetPalette().tone), GenesisToRgb(0xEEE));
        CHECK_EQ(animator.GetActive()[0], 0xEEE);
        CHECK(animator.GetBase() == MakeLine());
        CHECK(animator.OnTick(4) && animator.GetPalette().tone.replaced); // (A step meanwhile shows the fill too)
        CHECK(animator.Restore() && animator.GetPalette() == MakeLine() && animator.GetActive() == MakeLine().words);

        // A changed base: its tone kept, by an animation's step and by the next effect's Restore too
        const PaletteLine dark = NoMoneyStep(MakeLine(), true, MakeLine());
        CHECK(!dark.tone.Identity() && dark.own == MakeLine().own);
        CHECK(animator.SetBase(dark));
        CHECK(animator.GetBase() == dark && animator.GetPalette() == dark && animator.GetActive() == dark.words);
        CHECK(!animator.SetBase(dark));
        CHECK(animator.OnTick(4) && animator.GetPalette().tone == dark.tone);
        CHECK(animator.Fill(0xEEE) && animator.Restore() && animator.GetPalette() == dark);
        // The tone alone changed: a change of the colours shown
        PaletteLine tone = MakeLine();
        tone.tone = dark.tone;
        animator.SetBase(MakeLine());
        CHECK(animator.SetBase(tone));
        // A CRAM write: that word alone, the RAM's as it was
        CHECK_EQ(animator.WriteCram(0, 0x00E), MakeLine().words[0]);
        PaletteLine written = tone;
        written.words[0] = 0x00E;
        CHECK(animator.GetPalette() == written && animator.GetActive() == tone.words);
        // Another room: nothing of it is left
        animator.Reset(MakeRoom({}));
        CHECK(animator.GetPalette() == MakeLine() && animator.GetBase().tone.Identity());
    }

    // The shop's steps by the line: colours 1-14 of the words (_palIterate), 0 and 15 never
    void NoMoney()
    {
        PaletteLine line = MakeLine();
        line.words[0] = 0x222;
        line.words[15] = 0x0EE;
        PaletteLine step = NoMoneyStep(line, true, line);
        CHECK(step.words[0] == 0x222 && step.words[15] == 0x0EE);
        for (std::size_t i = 1; i < 15; ++i)
        {
            CHECK_EQ(step.words[i], SubOne(line.words[i]));
            CHECK_EQ(ToneRgb(GenesisToRgb(line.words[i]), step.tone), GenesisToRgb(step.words[i]));
        }
        step = NoMoneyStep(step, false, line);
        CHECK(step.words[0] == 0x222 && step.words[15] == 0x0EE);
        CHECK(step.own == line.own);
    }

    // ---- RoomEntities

    constexpr uint16_t RED_TYPE = 1, BLUE_TYPE = 2, PLAIN_TYPE = 3;
    constexpr uint8_t SPRITE = 1;
    constexpr uint16_t STATUS_COLOUR = 0x0E8;

    EntityType MakeType(uint32_t own)
    {
        EntityType type;
        type.name = "Type";
        type.sprite = SPRITE;
        type.low_palette = std::array<uint16_t, 6>{0x002, 0x004, 0x006, 0x008, 0x00A, 0x00C};
        type.high_palette = std::array<uint16_t, 7>{0x020, 0x040, 0x060, 0x080, 0x0A0, 0x0C0, 0x0E0};
        if (own != 0)
        {
            type.own.Set(B, own);
        }
        return type;
    }

    void Entities()
    {
        constexpr uint32_t RED = 0xE1102AFFu, BLUE = 0x1020E1FFu;
        auto types = std::make_shared<EntityTypes>();
        (*types)[RED_TYPE] = MakeType(RED);
        (*types)[BLUE_TYPE] = MakeType(BLUE);
        (*types)[PLAIN_TYPE] = MakeType(0);
        auto rules = std::make_shared<EntitySpawnRules>();
        rules->first_item_type = 0xC0;
        rules->item_sprite = 2;
        rules->wide_min_size = 0x40;
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->frame_width = sheet->frame_height = 8;
        sheet->frames = {std::vector<uint8_t>(64, 1)};
        sheet->animations.assign(8, {0});
        BehaviourProgram::Commands commands;
        commands[0] = BehaviourProgram::Command{"Pause", 2, 0};
        RoomEntities::Data data;
        data.behaviours = std::make_shared<BehaviourData>(BehaviourData{BehaviourProgram({2}, {0, 40}, commands), {}, {}});
        data.types = types;
        data.rules = rules;
        data.sheets = [sheet](uint8_t) { return sheet; };
        data.status_bar[10] = STATUS_COLOUR;

        RoomGraphics room = MakeRoom({});
        room.map.heightmap_width = room.map.heightmap_height = 20;
        room.map.heightmap.assign(400, 0);
        // Red in line 1 twice, blue in line 1 and in line 3, a type without own colours in line 1, red in the room's line
        for (const auto& [type, line] : std::vector<std::pair<uint16_t, int>>{{RED_TYPE, 1}, {RED_TYPE, 1}, {BLUE_TYPE, 1}, {BLUE_TYPE, 3}, {PLAIN_TYPE, 1}, {RED_TYPE, 0}})
        {
            RoomEntity entity;
            entity.type = type;
            entity.position = EntityPosition{14 + static_cast<int>(room.entities.size()) * 2, 14, 8, 8, 0, Facing::NORTH_EAST};
            entity.palette = static_cast<uint8_t>(line);
            entity.no_pickup = entity.no_gravity = true;
            room.entities.push_back(entity);
        }
        RoomEntities entities(data);
        entities.Spawn(room, nullptr);
        entities.ApplyFlagTables(room, nullptr);
        entities.Place(room);
        CHECK_EQ(entities.GetEntities().size(), std::size_t{6});
        if (entities.GetEntities().size() != 6)
        {
            return;
        }
        const auto ref = [&](std::size_t k) { return entities.GetEntities()[k].palette; };
        const auto line = [&](const SpritePaletteRef& palette) { return entities.GetPalettes().at(static_cast<std::size_t>(palette.key)).colours; };
        CHECK(ref(5) == SpritePaletteRef::Room());
        CHECK(ref(0) == ref(1)); // The same colours: one palette
        CHECK(ref(0) != ref(2) && ref(0) != ref(4) && ref(2) != ref(4)); // The same words, other own colours
        CHECK_EQ(entities.GetPalettes().size(), std::size_t{4});
        CHECK(line(ref(0)).words == line(ref(2)).words && line(ref(0)).words == line(ref(4)).words);
        CHECK(line(ref(0)).own == (*types)[RED_TYPE].own && line(ref(2)).own == (*types)[BLUE_TYPE].own && line(ref(4)).own.Empty());
        // Line 3: the status bar's words in the high palette's place; its type's own colours all the same
        CHECK(line(ref(3)).own == (*types)[BLUE_TYPE].own);
        CHECK(line(ref(3)).words[10] == STATUS_COLOUR && line(ref(3)).words[2] == 0x002);
        CHECK(!entities.GetPalettes()[0].colours.own.Has(A)); // (None of the room's line's)

        // A projectile's glow: two words of each line, the own colours as they were; the burn overlay in
        // line 1's words, without the type's own colours
        entities.SetProjectilePalette(std::array<uint16_t, 2>{0xE0E, 0xC0C});
        CHECK(line(ref(0)).words[13] == 0xE0E && line(ref(0)).words[14] == 0xC0C && line(ref(0)).own == (*types)[RED_TYPE].own);
        CHECK(line(ref(3)).words[8] == 0xE0E && line(ref(3)).own == (*types)[BLUE_TYPE].own);
        const PaletteLine burn = line(entities.GetBurnPalette());
        CHECK(burn.own.Empty() && burn.words == line(ref(0)).words);
        entities.SetProjectilePalette(std::nullopt);
        CHECK(line(ref(0)).words[13] == 0x0C0 && line(ref(0)).own == (*types)[RED_TYPE].own);

        // LoadPal3Low's: colours 2-5 of line 3 alone
        const PaletteLine before = line(ref(3)), other = line(ref(0));
        entities.SetLine3Low(std::array<uint16_t, 4>{0x222, 0x444, 0x666, 0x888});
        PaletteLine low = before;
        std::copy_n(std::array<uint16_t, 4>{0x222, 0x444, 0x666, 0x888}.begin(), 4, low.words.begin() + 2);
        CHECK(line(ref(3)) == low && line(ref(0)) == other);
        entities.SetLine3Low(std::nullopt);
        CHECK(line(ref(3)) == before);
    }
}

int main()
{
    Animations();
    FillAndBase();
    NoMoney();
    Entities();
    std::printf("palette_lines_test: %d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
