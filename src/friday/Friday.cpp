// UpdateFridayAnimation (fridayanimation.asm), step by step as the game's code runs it: the label
// names are its, byte arithmetic where it is .b (the count, the states), word where .w (the sprite).
#include "Friday.h"

namespace friday
{
    namespace
    {
        // The dispatch's last value of each state (cmpi.b #n,d0; bls.w: its own run on from its
        // start), and of the paths, two values a path
        constexpr uint8_t FLY_UP_LAST = 0x10;
        constexpr uint8_t HOVER_LAST = 0x20;
        constexpr uint8_t SHAKE_LAST = 0x30;
        constexpr uint8_t FLY_DOWN_LAST = 0x40;
        constexpr uint8_t SPELL_LAST = 0x50;
        constexpr uint8_t PATH_15_LAST = 0x6E;
        // _hover's count step (addq.b #4: among the code bytes the sway's index can read, so fixed:
        // FridayRules::sway's past_end), and where its index ends the hover (cmpi.b #$20,d0; bcc)
        constexpr uint8_t HOVER_STEP = 4;
        constexpr uint8_t HOVER_END = 0x20;
        // The wing frame's count bits (andi.w #$000C,d3: frames 0, 4, 8, 12)
        constexpr uint8_t WING_FRAMES = 0x0C;

        void LoadFridayTiles(const FridayRules& rules, Frame& out, uint16_t count, uint16_t frame)
        {
            out.tiles.push_back({rules.graphic, rules.vram, count, frame});
        }

        // _flapWings: the wing frame the count is at
        void FlapWings(State& s, const FridayRules& rules, Frame& out)
        {
            LoadFridayTiles(rules, out, rules.frame_tiles, static_cast<uint16_t>(s.framecount & WING_FRAMES));
        }

        // CalcFridaySway: the count's quarter (lsr.b #2), mirrored from 8 (eori.b #$0F), into the
        // table, which the index reads past (up to $3F: FridayRules::sway)
        int8_t CalcFridaySway(State& s, const FridayRules& rules)
        {
            uint8_t d0 = s.framecount;
            s.framecount = static_cast<uint8_t>(s.framecount + rules.sway_step);
            d0 = static_cast<uint8_t>(d0 >> 2);
            if (d0 >= 8)
            {
                d0 ^= 0x0F;
            }
            return rules.sway[d0 & 0x3F];
        }

        // ApplyFridaySwayX: X about the centre; past the count's end the state goes on to next
        void ApplyFridaySwayX(State& s, const FridayRules& rules, int8_t d0)
        {
            s.x = static_cast<uint16_t>(static_cast<int16_t>(d0) + rules.sway_centre);
            if (s.framecount > rules.sway_end)
            {
                s.current = 0;
                s.current = s.next;
            }
        }

        // The four words from (gVDPSprFriday_Y) on
        void Place(State& s, const FridayRules& rules, uint16_t y, uint16_t x)
        {
            s.y = y;
            s.size = rules.size;
            s.tile = rules.tile;
            s.x = x;
        }

        void FlyUp(State& s, const FridayRules& rules, Frame& out)
        {
            if (s.current <= FLY_UP)
            {
                s.framecount = 0;
                s.current = static_cast<uint8_t>(FLY_UP + 1);
                Place(s, rules, rules.fly_up_y, rules.fly_up_x);
                return;
            }
            s.y = static_cast<uint16_t>(s.y - rules.fly_up_speed);
            ApplyFridaySwayX(s, rules, CalcFridaySway(s, rules));
            FlapWings(s, rules, out);
        }

        void Hover(State& s, const FridayRules& rules, Frame& out)
        {
            if (s.current <= HOVER)
            {
                s.framecount = 0;
                s.current = static_cast<uint8_t>(HOVER + 1);
            }
            // _hoverStep
            uint8_t d0 = s.framecount;
            s.framecount = static_cast<uint8_t>(s.framecount + HOVER_STEP);
            d0 = static_cast<uint8_t>(d0 >> 2);
            if (d0 >= HOVER_END)
            {
                s.current = s.next; // _hoverEnd (no frame)
                return;
            }
            bool descend = false;
            if (d0 < 0x08)
            {
                descend = true;
            }
            else if (d0 < 0x10)
            {
                d0 = static_cast<uint8_t>((d0 & 7) ^ 7); // _hoverMirror1
                descend = true;
            }
            else if (d0 < 0x18)
            {
                d0 &= 7;
            }
            else
            {
                d0 = static_cast<uint8_t>((d0 ^ 0x0F) & 7); // _hoverMirror2
            }
            int8_t sway = rules.sway[d0];
            if (descend)
            {
                // _hoverDescend: down, the table's sway negated (neg.b)
                s.y = static_cast<uint16_t>(s.y + rules.hover_speed);
                sway = static_cast<int8_t>(static_cast<uint8_t>(-static_cast<uint8_t>(sway)));
            }
            else
            {
                s.y = static_cast<uint16_t>(s.y - rules.hover_speed); // _hoverAscend
            }
            s.x = static_cast<uint16_t>(static_cast<int16_t>(sway) + rules.hover_x); // _hoverSetX
            FlapWings(s, rules, out);
        }

        void Perch(State& s, const FridayRules& rules, Frame& out)
        {
            Place(s, rules, rules.perch_y, rules.perch_x);
            s.current = s.next;
            s.framecount = static_cast<uint8_t>(s.framecount + 1);
            FlapWings(s, rules, out);
        }

        void Shake(State& s, const FridayRules& rules, Frame& out)
        {
            s.current = s.next;
            s.framecount = static_cast<uint8_t>(s.framecount + 1);
            if (s.framecount & 1)
            {
                s.y = static_cast<uint16_t>(s.y + rules.shake_step);
                s.x = static_cast<uint16_t>(s.x + rules.shake_step);
            }
            else
            {
                s.y = static_cast<uint16_t>(s.y - rules.shake_step); // _shakeBack
                s.x = static_cast<uint16_t>(s.x - rules.shake_step);
            }
            FlapWings(s, rules, out);
        }

        void FlyDown(State& s, const FridayRules& rules, Frame& out)
        {
            if (s.current <= FLY_DOWN)
            {
                s.framecount = 0;
                s.current = static_cast<uint8_t>(FLY_DOWN + 1);
                s.next = OFF;
            }
            // _flyDownStep
            s.y = static_cast<uint16_t>(s.y + rules.fly_down_speed);
            const int8_t sway = CalcFridaySway(s, rules);
            ApplyFridaySwayX(s, rules, static_cast<int8_t>(static_cast<uint8_t>(-static_cast<uint8_t>(sway))));
            if (s.current == OFF)
            {
                s.y = 0; // gone
                return;
            }
            FlapWings(s, rules, out); // _flyDownFlap
        }

        void Spell(State& s, const FridayRules& rules, Frame& out)
        {
            if (s.current <= SPELL)
            {
                s.framecount = 0;
                s.current = static_cast<uint8_t>(SPELL + 1);
            }
            // _spellStep
            const uint8_t d0 = s.framecount;
            s.framecount = static_cast<uint8_t>(s.framecount + 1);
            if (d0 == 0)
            {
                LoadFridayTiles(rules, out, rules.spell_tiles, 0);
                return;
            }
            if (d0 == rules.spell_second_at)
            {
                LoadFridayTiles(rules, out, rules.spell_tiles, rules.spell_second_frame);
                return;
            }
            if (d0 < rules.spell_third_at)
            {
                return;
            }
            if (d0 == rules.spell_third_at)
            {
                out.sounds.push_back(rules.spell_sound);
                LoadFridayTiles(rules, out, rules.spell_tiles, rules.spell_third_frame);
                return;
            }
            if (d0 >= rules.spell_end)
            {
                s.current = PERCH; // _spellEnd
                s.next = PERCH;
                return;
            }
            // _spellFlash: the colour on even counts, black on odd
            const uint16_t colour = (d0 & 1) ? 0 : rules.flash_colour;
            out.cram.push_back({rules.flash_cram[0], colour});
            out.cram.push_back({rules.flash_cram[1], colour});
        }

        // divs.w d0,d1 with d1 a sign-extended word: the quotient's word, or d1 kept on overflow
        // (V set); a zero divisor (the game's exception) can't happen: steps is at least 1 here
        int16_t Divs(int32_t dividend, int16_t divisor)
        {
            if (divisor == 0)
            {
                return static_cast<int16_t>(dividend);
            }
            const int32_t quotient = dividend / divisor;
            if (quotient < -0x8000 || quotient > 0x7FFF)
            {
                return static_cast<int16_t>(dividend);
            }
            return static_cast<int16_t>(quotient);
        }

        // CalcFridayPathDeltas: the step's DX and DY, -(where she is - where the move goes) / steps
        // left, worked out again each tick
        void CalcFridayPathDeltas(State& s, uint16_t target_x, uint16_t target_y)
        {
            const auto delta = [&](uint16_t at, uint16_t target) {
                const int16_t d1 = static_cast<int16_t>(static_cast<uint16_t>(at - target));
                const int16_t q = Divs(d1, static_cast<int16_t>(s.steps));
                return static_cast<uint16_t>(-static_cast<uint16_t>(q));
            };
            s.dx = delta(s.x, target_x);
            s.dy = delta(s.y, target_y);
        }

        void RunPath(State& s, const FridayRules& rules, Frame& out, uint8_t start, std::size_t index)
        {
            if (s.current <= start)
            {
                // _pathInit
                s.framecount = 0;
                s.current = static_cast<uint8_t>(s.current + 1);
                const FridayRules::Path& path = rules.paths[index];
                Place(s, rules, path.y, path.x);
                s.path = static_cast<uint8_t>(index);
                s.moves_read = 0;
                s.steps = 0;
            }
            // _pathRun
            const FridayRules::Path* path = s.path < rules.paths.size() ? &rules.paths[s.path] : nullptr;
            if (s.steps == 0)
            {
                if (!path || s.moves_read >= path->moves.size())
                {
                    s.current = s.next; // _pathEnd: the negative steps word
                    FlapWings(s, rules, out);
                    return;
                }
                s.steps = static_cast<uint16_t>(path->moves[s.moves_read].steps + 1);
                ++s.moves_read;
            }
            // _pathStep: the move just read (-4(a1), -2(a1)); before any, the start's words
            uint16_t target_x = 0;
            uint16_t target_y = 0;
            if (path && s.moves_read > 0)
            {
                target_x = path->moves[s.moves_read - 1].x;
                target_y = path->moves[s.moves_read - 1].y;
            }
            else if (path)
            {
                target_x = path->y;
                target_y = path->x;
            }
            CalcFridayPathDeltas(s, target_x, target_y);
            s.steps = static_cast<uint16_t>(s.steps - 1);
            s.x = static_cast<uint16_t>(s.x + s.dx);
            s.y = static_cast<uint16_t>(s.y + s.dy);
            s.framecount = static_cast<uint8_t>(s.framecount + rules.path_flap_step);
            FlapWings(s, rules, out);
        }
    }

    const char* StateName(uint8_t value)
    {
        static const char* const PATHS[FridayRules::PATHS] = {"PATH_1", "PATH_2", "PATH_3", "PATH_4", "PATH_5",
                                                              "PATH_6", "PATH_7", "PATH_8", "PATH_9", "PATH_10",
                                                              "PATH_11", "PATH_12", "PATH_13", "PATH_14", "PATH_15"};
        if (value == OFF)
        {
            return "OFF";
        }
        if (value <= FLY_UP_LAST)
        {
            return "FLY_UP";
        }
        if (value <= HOVER_LAST)
        {
            return "HOVER";
        }
        switch (value)
        {
        case PERCH:
            return "PERCH";
        case FLAP:
            return "FLAP";
        case FROZEN:
            return "FROZEN";
        case FROZEN2:
            return "FROZEN2";
        default:
            break;
        }
        if (value <= SHAKE_LAST)
        {
            return "SHAKE";
        }
        if (value <= FLY_DOWN_LAST)
        {
            return "FLY_DOWN";
        }
        if (value <= SPELL_LAST)
        {
            return "SPELL";
        }
        if (value <= PATH_15_LAST)
        {
            return PATHS[(value - PATH_1) / 2];
        }
        return "";
    }

    Frame Step(State& s, const FridayRules& rules, Gate gate)
    {
        Frame out;
        const uint8_t d0 = s.current;
        if (d0 == OFF || gate.blanked || gate.window)
        {
            return out;
        }
        out.stepped = true;
        if (d0 <= FLY_UP_LAST)
        {
            FlyUp(s, rules, out);
        }
        else if (d0 <= HOVER_LAST)
        {
            Hover(s, rules, out);
        }
        else if (d0 <= PERCH)
        {
            Perch(s, rules, out);
        }
        else if (d0 <= FLAP)
        {
            FlapWings(s, rules, out);
        }
        else if (d0 <= FROZEN2)
        {
            // FROZEN, FROZEN2: as she is
        }
        else if (d0 <= SHAKE_LAST)
        {
            Shake(s, rules, out);
        }
        else if (d0 <= FLY_DOWN_LAST)
        {
            FlyDown(s, rules, out);
        }
        else if (d0 <= SPELL_LAST)
        {
            Spell(s, rules, out);
        }
        else if (d0 <= PATH_15_LAST)
        {
            // PATH_n's two values ($51-$52 PATH_1, ... $6D-$6E PATH_15)
            const std::size_t index = static_cast<std::size_t>((d0 - PATH_1) / 2);
            RunPath(s, rules, out, Path(static_cast<int>(index) + 1), index);
        }
        else
        {
            s.current = OFF;
        }
        return out;
    }

    void Start(State& state, uint8_t current, uint8_t next)
    {
        state.current = current;
        state.next = next;
    }
}
