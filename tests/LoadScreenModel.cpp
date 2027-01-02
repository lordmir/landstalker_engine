// load_screen_model_test: the load screen's logic (LoadScreenModel) on hand-made rules and slots, frame by
// frame as the game runs its save-select screen (saveselectmain.asm, saveselectmenu.asm, gamestartseq.asm):
// the states and when each first reads input, the cursor, the list's scroll, a direction held, the
// questions, the fades, the start sequence, Nigel and the sounds; and a new grid in every state. Needs no
// ROM or archive.
#include "Check.h"
#include "LoadScreenModel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using Phase = LoadScreenModel::Phase;
    using Kind = LoadScreenModel::Kind;
    using Action = LoadScreenModel::Action;
    using Grid = LoadScreenModel::Grid;
    using Nigel = LoadScreenModel::Nigel;
    using Sounds = std::vector<int>;

    constexpr int MOVE = 0x42, CHOOSE = 0x43, REFUSE = 0x44, SWING = 0x51;
    constexpr int FADE = 14;
    constexpr int SLOTS = 256;

    LoadScreenRules MakeRules(int slots = SLOTS)
    {
        LoadScreenRules rules;
        rules.fade = {7, 2};
        rules.dim = {3, 6};
        rules.arrow_blink = 16;
        rules.start = {121, 10, 6, 71};
        rules.still = {1, {1}};
        rules.idle = {3, std::vector<int>(8, 10)};
        rules.react = {15, std::vector<int>(4, 6)};
        rules.sounds = {MOVE, CHOOSE, REFUSE, SWING};
        rules.slots = slots;
        rules.scroll = {8, 4, 4};
        rules.repeat = {{0, 15}, {15, 8}, {60, 4}, {120, 2}};
        rules.sound_every = 8;
        rules.scroll_arrows_blink = 32;
        return rules;
    }

    // The slots: empty but for those listed; what was asked of them, and whether it's refused
    struct Disk
    {
        std::map<int, Kind> kinds;
        bool refuse_start = false, refuse_copy = false, refuse_remove = false;
        std::vector<int> started, removed;
        std::vector<std::pair<int, int>> copied;

        Kind At(int slot) const
        {
            CHECK(slot >= 1 && slot <= SLOTS);
            const auto found = kinds.find(slot);
            return found != kinds.end() ? found->second : Kind::EMPTY;
        }
        LoadScreenModel::Slots Slots()
        {
            return {[this](int slot) { return At(slot); },
                    [this](int slot) {
                        started.push_back(slot);
                        return !refuse_start;
                    },
                    [this](int from, int to) {
                        copied.push_back({from, to});
                        if (!refuse_copy)
                        {
                            kinds[to] = At(from);
                        }
                        return !refuse_copy;
                    },
                    [this](int slot) {
                        removed.push_back(slot);
                        if (!refuse_remove)
                        {
                            kinds.erase(slot);
                        }
                        return !refuse_remove;
                    }};
        }
        static Disk Full(int count = SLOTS)
        {
            Disk disk;
            for (int slot = 1; slot <= count; ++slot)
            {
                disk.kinds[slot] = Kind::USED;
            }
            return disk;
        }
    };

    const Joypad NONE{};
    const Joypad A{.a = true}, B{.b = true}, C{.c = true}, START{.start = true};
    const Joypad UP{.up = true}, DOWN{.down = true}, LEFT{.left = true}, RIGHT{.right = true};

    Joypad operator|(Joypad a, const Joypad& b)
    {
        a.up |= b.up;
        a.down |= b.down;
        a.left |= b.left;
        a.right |= b.right;
        a.a |= b.a;
        a.b |= b.b;
        a.c |= b.c;
        a.start |= b.start;
        return a;
    }

    Sounds Run(LoadScreenModel& model, const Joypad& pad, int ticks)
    {
        Sounds all;
        for (int i = 0; i < ticks; ++i)
        {
            const Sounds sounds = model.Tick(pad);
            all.insert(all.end(), sounds.begin(), sounds.end());
        }
        return all;
    }

    // A press of one tick, and two with nothing pressed (the longest a state takes to read input)
    Sounds Press(LoadScreenModel& model, const Joypad& pad)
    {
        Sounds sounds = model.Tick(pad);
        const Sounds after = Run(model, NONE, 2);
        sounds.insert(sounds.end(), after.begin(), after.end());
        return sounds;
    }

    // Up to the tick before the bar's first that reads input
    LoadScreenModel AtBar(Disk& disk, int cursor = 1, Grid grid = {2, 2}, const LoadScreenRules& rules = MakeRules())
    {
        LoadScreenModel model(rules, disk.Slots(), cursor, grid);
        Run(model, NONE, FADE + 1);
        CHECK(model.GetPhase() == Phase::BAR);
        return model;
    }

    // The action chosen on the bar: PICK's next tick reads input
    LoadScreenModel AtPick(Disk& disk, Action action = Action::START, int cursor = 1, Grid grid = {2, 2},
                           const LoadScreenRules& rules = MakeRules())
    {
        LoadScreenModel model = AtBar(disk, cursor, grid, rules);
        for (int i = 0; i < static_cast<int>(action); ++i)
        {
            Press(model, RIGHT);
        }
        CHECK(model.GetAction() == action);
        CHECK(model.Tick(A) == Sounds{CHOOSE});
        CHECK(model.GetPhase() == Phase::PICK);
        return model;
    }

    // At "To?" from a source; its next tick reads input
    LoadScreenModel AtTo(Disk& disk, int source, Grid grid = {2, 2})
    {
        LoadScreenModel model = AtPick(disk, Action::COPY, source, grid);
        model.Tick(NONE);
        CHECK(model.Tick(A) == Sounds{CHOOSE});
        CHECK(model.GetPhase() == Phase::TO);
        CHECK(model.Tick(NONE).empty());
        return model;
    }

    // At a question whose next tick reads input
    LoadScreenModel AtDelete(Disk& disk, int slot, Grid grid = {2, 2})
    {
        LoadScreenModel model = AtPick(disk, Action::DELETE_SLOT, slot, grid);
        model.Tick(NONE);
        CHECK(model.Tick(A) == Sounds{CHOOSE});
        CHECK(model.GetPhase() == Phase::ASK);
        CHECK(model.Tick(NONE).empty());
        return model;
    }

    // ----- The fade in, and the bar -----

    void FadeIn()
    {
        Disk disk;
        LoadScreenModel model(MakeRules(), disk.Slots(), 1, {2, 2});
        CHECK(model.GetPhase() == Phase::FADE_IN);
        CHECK_EQ(model.GetDarkness(), 7);
        for (int tick = 1; tick <= FADE; ++tick)
        {
            CHECK(model.Tick(NONE).empty());
            CHECK(model.GetPhase() == Phase::FADE_IN);
            CHECK_EQ(model.GetDarkness(), 6 - (tick - 1) / 2);
            CHECK(!model.IsArrowShown());
            CHECK(!model.GetNigel());
        }
        // The bar's first tick reads nothing (a press on it is taken as held), its second does
        LoadScreenModel late = model;
        CHECK(model.Tick(A).empty());
        CHECK(model.GetPhase() == Phase::BAR);
        CHECK(model.IsArrowShown());
        CHECK(Run(model, A, 30).empty());
        CHECK(model.GetPhase() == Phase::BAR);
        late.Tick(NONE);
        CHECK(late.Tick(A) == Sounds{CHOOSE});
        CHECK(late.GetPhase() == Phase::PICK);
    }

    void HeldFromTheTitle()
    {
        Disk disk;
        for (const Joypad& button : {A, B, C, START})
        {
            LoadScreenModel model(MakeRules(), disk.Slots(), 1, {2, 2});
            CHECK(Run(model, button, 60).empty());
            CHECK(model.GetPhase() == Phase::BAR);
            model.Tick(NONE);
            model.Tick(button);
            CHECK(model.GetPhase() == (button.b ? Phase::BAR : Phase::PICK));
        }
        // A direction too; another button beside one held counts
        LoadScreenModel model(MakeRules(), disk.Slots(), 1, {2, 2});
        CHECK(Run(model, START | RIGHT, 60).empty());
        CHECK(model.GetAction() == Action::START);
        CHECK(model.Tick(START | RIGHT | A) == Sounds{CHOOSE});
    }

    void Bar()
    {
        Disk disk;
        LoadScreenModel model = AtBar(disk);
        CHECK(model.GetAction() == Action::START);
        CHECK_EQ(model.GetArrow(), 0);
        // Fresh presses only, clamped, the edges silent
        CHECK(model.Tick(LEFT).empty());
        CHECK_EQ(model.GetArrow(), 0);
        CHECK(Run(model, RIGHT, 40) == Sounds{MOVE});
        CHECK(model.GetAction() == Action::COPY);
        model.Tick(NONE);
        CHECK(model.Tick(RIGHT) == Sounds{MOVE});
        CHECK(model.GetAction() == Action::DELETE_SLOT);
        model.Tick(NONE);
        CHECK(model.Tick(RIGHT).empty());
        CHECK_EQ(model.GetArrow(), 2);
        // Left pressed while right is held; both at once: left
        CHECK(model.Tick(RIGHT | LEFT) == Sounds{MOVE});
        CHECK(model.GetAction() == Action::COPY);
        model.Tick(NONE);
        model.Tick(RIGHT | LEFT);
        CHECK(model.GetAction() == Action::START);
        // Up and down do nothing
        model.Tick(NONE);
        CHECK(model.Tick(UP).empty());
        CHECK(model.Tick(DOWN).empty());
        CHECK_EQ(model.GetCursor(), 1);
        // B: back to Start, silent, and the next tick reads
        Press(model, RIGHT);
        CHECK(model.GetAction() == Action::COPY);
        CHECK(model.Tick(B).empty());
        CHECK(model.GetPhase() == Phase::BAR);
        CHECK(model.GetAction() == Action::START);
        CHECK(model.Tick(B | RIGHT) == Sounds{MOVE});
        // B before the others, and a button before a direction
        model.Tick(NONE);
        CHECK(model.Tick(B | A | RIGHT).empty());
        CHECK(model.GetPhase() == Phase::BAR);
        CHECK(model.GetAction() == Action::START);
        model.Tick(NONE);
        CHECK(model.Tick(C | RIGHT) == Sounds{CHOOSE});
        CHECK(model.GetPhase() == Phase::PICK);
        CHECK(model.GetAction() == Action::START);
    }

    void ArrowBlink()
    {
        Disk disk = Disk::Full();
        LoadScreenModel model = AtBar(disk);
        // From the bar's first ticks: the count starts at 1
        for (int tick = 1; tick <= 70; ++tick)
        {
            model.Tick(NONE);
            CHECK_EQ(model.IsArrowShown(), tick % 32 < 16);
        }
        // A move starts it again, an edge doesn't
        for (int i = 0; i < 20; ++i)
        {
            model.Tick(NONE);
        }
        CHECK(!model.IsArrowShown());
        model.Tick(LEFT);
        CHECK(!model.IsArrowShown());
        model.Tick(RIGHT);
        for (int tick = 1; tick <= 40; ++tick)
        {
            CHECK_EQ(model.IsArrowShown(), tick % 32 < 16);
            model.Tick(NONE);
        }
        // So does B
        while (model.IsArrowShown())
        {
            model.Tick(NONE);
        }
        model.Tick(B);
        CHECK(model.IsArrowShown());
        // Chosen: it stays in PICK however long, and is gone in "To?"
        Press(model, RIGHT);
        while (model.IsArrowShown())
        {
            model.Tick(NONE);
        }
        model.Tick(A);
        for (int i = 0; i < 40; ++i)
        {
            CHECK(model.IsArrowShown());
            CHECK_EQ(model.GetArrow(), 1);
            model.Tick(NONE);
        }
        model.Tick(A);
        CHECK(model.GetPhase() == Phase::TO);
        for (int i = 0; i < 40; ++i)
        {
            CHECK(!model.IsArrowShown());
            model.Tick(NONE);
        }
        // At the question from its second tick; the count goes on from the press that chose (1)
        model.Tick(RIGHT);
        model.Tick(NONE);
        model.Tick(A);
        CHECK(model.GetPhase() == Phase::ASK);
        CHECK(!model.IsArrowShown());
        for (int tick = 0; tick <= 40; ++tick)
        {
            model.Tick(NONE);
            // The last button was the bar's choice: 1 then, and one more with each tick since
            CHECK_EQ(model.IsArrowShown(), (1 + tick) % 32 < 16);
        }
        // Backing out shows it at once
        while (model.IsArrowShown())
        {
            model.Tick(NONE);
        }
        model.Tick(B);
        CHECK(model.GetPhase() == Phase::BAR);
        CHECK(model.IsArrowShown());
    }

    // ----- Choosing a slot -----

    // Each line of the plan's table of when a state first reads input: the press that gets there is one
    // tick, then that many read nothing. Seen by a button pressed on tick n after it.
    void FirstTicks()
    {
        const auto first = [](const LoadScreenModel& before, const Joypad& press, const Joypad& probe, auto&& noticed) {
            for (int n = 1; n <= 5; ++n)
            {
                LoadScreenModel model = before;
                model.Tick(press);
                Run(model, NONE, n - 1);
                const Phase phase = model.GetPhase();
                const Sounds sounds = model.Tick(probe);
                if (noticed(model, phase, sounds))
                {
                    return n;
                }
            }
            return 0;
        };
        const auto sounded = [](const LoadScreenModel&, Phase, const Sounds& sounds) { return !sounds.empty(); };
        Disk full = Disk::Full();
        // BAR from PICK, TO, ASK
        LoadScreenModel pick = AtPick(full);
        pick.Tick(NONE);
        CHECK_EQ(first(pick, B, A, sounded), 1);
        LoadScreenModel to = AtTo(full, 1);
        CHECK_EQ(first(to, B, A, sounded), 1);
        LoadScreenModel ask = AtDelete(full, 1);
        CHECK_EQ(first(ask, B, A, sounded), 1);
        CHECK_EQ(first(ask, A, C, sounded), 1); // No
        // after a deletion
        ask.Tick(LEFT);
        CHECK_EQ(ask.GetArrow(), 0);
        CHECK_EQ(first(ask, A, C, sounded), 2);
        // and a copy
        full = Disk::Full();
        LoadScreenModel copy = AtTo(full, 1);
        copy.Tick(RIGHT);
        Press(copy, A);
        copy.Tick(LEFT);
        CHECK(copy.GetPhase() == Phase::ASK);
        CHECK_EQ(copy.GetArrow(), 0);
        CHECK_EQ(first(copy, A, C, sounded), 1);
        CHECK(!full.copied.empty());
        full = Disk::Full();
        // PICK
        LoadScreenModel bar = AtBar(full);
        CHECK_EQ(first(bar, A, RIGHT, sounded), 1);
        // TO, ASK
        LoadScreenModel source = AtPick(full, Action::COPY);
        source.Tick(NONE);
        CHECK_EQ(first(source, A, RIGHT, sounded), 2);
        CHECK_EQ(first(source, A, C, sounded), 2);
        LoadScreenModel doomed = AtPick(full, Action::DELETE_SLOT);
        doomed.Tick(NONE);
        CHECK_EQ(first(doomed, A, C, sounded), 2);
        LoadScreenModel target = AtTo(full, 1);
        target.Tick(RIGHT);
        target.Tick(NONE);
        CHECK_EQ(first(target, A, C, sounded), 2);
        // START: frame 0, which a button already ends
        CHECK_EQ(first(pick, A, C, [](const LoadScreenModel& model, Phase, const Sounds&) { return model.GetPhase() == Phase::FADE_OUT; }), 2);
        // A press on a tick that reads nothing is lost until it's let go
        source.Tick(A);
        CHECK(Run(source, C | RIGHT, 30).empty());
        CHECK(source.GetPhase() == Phase::TO);
        CHECK_EQ(source.GetCursor(), 1);
        source.Tick(NONE);
        CHECK(source.Tick(RIGHT) == Sounds{MOVE});
    }

    void PickStart()
    {
        for (const Kind kind : {Kind::EMPTY, Kind::USED, Kind::UNREADABLE})
        {
            for (const bool refused : {false, true})
            {
                for (const Joypad& button : {A, C, START})
                {
                    Disk disk;
                    disk.kinds[3] = kind;
                    disk.refuse_start = refused;
                    LoadScreenModel model = AtPick(disk, Action::START, 3);
                    model.Tick(NONE);
                    const Sounds sounds = model.Tick(button);
                    const bool starts = kind != Kind::UNREADABLE && !refused;
                    CHECK(sounds == (starts ? Sounds{CHOOSE} : Sounds{CHOOSE, REFUSE}));
                    CHECK(model.GetPhase() == (starts ? Phase::START : Phase::PICK));
                    CHECK(disk.started == (kind == Kind::UNREADABLE ? std::vector<int>{} : std::vector<int>{3}));
                    CHECK_EQ(model.GetCursor(), 3);
                    if (!starts)
                    {
                        // It stays, reading the next tick
                        CHECK(model.Tick(LEFT).empty());
                        CHECK(model.Tick(RIGHT) == Sounds{MOVE});
                        CHECK_EQ(model.GetCursor(), 4);
                        CHECK(model.Tick(button) == Sounds{CHOOSE} || refused);
                    }
                }
            }
        }
        // B: the bar, silent, the cursor where it is
        Disk disk = Disk::Full();
        LoadScreenModel model = AtPick(disk, Action::DELETE_SLOT);
        Press(model, DOWN);
        CHECK(model.Tick(B | A).empty());
        CHECK(model.GetPhase() == Phase::BAR);
        CHECK(model.GetAction() == Action::START);
        CHECK_EQ(model.GetCursor(), 3);
        CHECK(disk.removed.empty());
    }

    void PickCopyAndDelete()
    {
        for (const Kind kind : {Kind::EMPTY, Kind::USED, Kind::UNREADABLE})
        {
            Disk disk;
            disk.kinds[2] = kind;
            LoadScreenModel copy = AtPick(disk, Action::COPY, 2);
            copy.Tick(NONE);
            CHECK(!copy.GetSource());
            const bool copies = kind == Kind::USED;
            CHECK(copy.Tick(A) == (copies ? Sounds{CHOOSE} : Sounds{CHOOSE, REFUSE}));
            CHECK(copy.GetPhase() == (copies ? Phase::TO : Phase::PICK));
            CHECK(copy.GetSource() == (copies ? std::optional<int>(2) : std::nullopt));
            CHECK_EQ(copy.GetCursor(), copies ? 3 : 2);
            CHECK(copy.GetAction() == Action::COPY);

            LoadScreenModel erase = AtPick(disk, Action::DELETE_SLOT, 2);
            erase.Tick(NONE);
            const bool erases = kind != Kind::EMPTY;
            CHECK(erase.Tick(A) == (erases ? Sounds{CHOOSE} : Sounds{CHOOSE, REFUSE}));
            CHECK(erase.GetPhase() == (erases ? Phase::ASK : Phase::PICK));
            CHECK(!erase.GetSource());
            CHECK_EQ(erase.GetCursor(), 2);
            // Nothing that would be lost is offered first
            if (erases)
            {
                CHECK_EQ(erase.GetArrow(), 1);
            }
            CHECK(disk.started.empty() && disk.copied.empty() && disk.removed.empty());
        }
    }

    void NextEmptySlot()
    {
        struct Case
        {
            int source;
            std::vector<int> empty;
            int target;
        };
        for (const Case& c : {Case{1, {2}, 2}, Case{1, {256}, 256}, Case{5, {4, 9, 12}, 9}, Case{200, {7, 30}, 7}, Case{256, {1}, 1},
                              Case{256, {255}, 255}, Case{128, {127}, 127}, Case{77, {}, 77}})
        {
            Disk disk = Disk::Full();
            for (const int slot : c.empty)
            {
                disk.kinds.erase(slot);
            }
            const LoadScreenModel model = AtTo(disk, c.source, {3, 4});
            CHECK_EQ(model.GetCursor(), c.target);
            CHECK(model.GetSource() == c.source);
            const int row = (c.target - 1) / 3;
            CHECK(row >= model.GetFirstRow() && row < model.GetFirstRow() + 4);
        }
        // An unreadable slot isn't a free one
        Disk disk = Disk::Full();
        disk.kinds[8] = Kind::UNREADABLE;
        disk.kinds.erase(9);
        CHECK_EQ(AtTo(disk, 7).GetCursor(), 9);
        // A jump puts the row in the middle; if it's in view already, only the row ahead is brought in.
        // No scroll is shown.
        disk = Disk::Full();
        disk.kinds.erase(100);
        LoadScreenModel far = AtTo(disk, 2, {2, 5});
        CHECK_EQ(far.GetFirstRow(), 49 - 2);
        CHECK(far.GetScrollRows() == 0.0);
        far.Tick(B);
        CHECK_EQ(far.GetCursor(), 2);
        CHECK_EQ(far.GetFirstRow(), 0);
        disk.kinds.erase(50);
        LoadScreenModel near = AtPick(disk, Action::COPY, 45, {2, 5});
        CHECK_EQ(near.GetFirstRow(), 20);
        Press(near, UP);
        CHECK_EQ(near.GetFirstRow(), 20);
        Press(near, DOWN);
        near.Tick(A);
        CHECK_EQ(near.GetCursor(), 50);
        CHECK_EQ(near.GetFirstRow(), 21); // One more in sight below
    }

    void To()
    {
        // The same slot, or an unreadable one: a buzz, and it stays
        Disk disk = Disk::Full();
        disk.kinds[2] = Kind::UNREADABLE;
        LoadScreenModel model = AtTo(disk, 1);
        CHECK_EQ(model.GetCursor(), 1);
        CHECK(model.Tick(A) == (Sounds{CHOOSE, REFUSE}));
        CHECK(model.GetPhase() == Phase::TO);
        CHECK(model.Tick(RIGHT) == Sounds{MOVE});
        CHECK(model.Tick(C) == (Sounds{CHOOSE, REFUSE}));
        CHECK(model.GetPhase() == Phase::TO);
        CHECK(model.GetSource() == 1);
        // B: the bar, silent, the cursor back on the source
        CHECK(model.Tick(B).empty());
        CHECK(model.GetPhase() == Phase::BAR);
        CHECK(model.GetAction() == Action::START);
        CHECK_EQ(model.GetCursor(), 1);
        CHECK(!model.GetSource());
        CHECK(disk.copied.empty());
        // A, A, A copies to the next free slot and nothing else
        disk = Disk::Full();
        disk.kinds.erase(4);
        model = AtPick(disk, Action::COPY);
        model.Tick(NONE);
        Press(model, A);
        Press(model, A);
        CHECK(model.GetPhase() == Phase::ASK);
        CHECK(model.GetSource() == 1);
        CHECK_EQ(model.GetArrow(), 0);
        CHECK(model.Tick(A) == Sounds{CHOOSE});
        CHECK(disk.copied == (std::vector<std::pair<int, int>>{{1, 4}}));
        CHECK(model.GetPhase() == Phase::BAR);
        CHECK(model.GetAction() == Action::START);
        // The cursor stays on the copy
        CHECK_EQ(model.GetCursor(), 4);
        CHECK(!model.GetSource());
    }

    void CopyOverASave()
    {
        // Full: the cursor stays on the source, and any other asks with the arrow on No
        Disk disk = Disk::Full();
        LoadScreenModel model = AtTo(disk, 10);
        CHECK_EQ(model.GetCursor(), 10);
        model.Tick(DOWN);
        CHECK_EQ(model.GetCursor(), 12);
        model.Tick(A);
        CHECK(model.GetPhase() == Phase::ASK);
        CHECK_EQ(model.GetArrow(), 1);
        model.Tick(NONE);
        const LoadScreenModel question = model;
        // No, and B: the cursor back on the source
        CHECK(model.Tick(A) == Sounds{CHOOSE});
        CHECK(model.GetPhase() == Phase::BAR);
        CHECK_EQ(model.GetCursor(), 10);
        CHECK(!model.GetSource());
        model = question;
        CHECK(model.Tick(B | C).empty());
        CHECK(model.GetPhase() == Phase::BAR);
        CHECK_EQ(model.GetCursor(), 10);
        CHECK(disk.copied.empty());
        // Yes
        model = question;
        CHECK(model.Tick(RIGHT).empty());
        CHECK(model.Tick(LEFT) == Sounds{MOVE});
        CHECK_EQ(model.GetArrow(), 0);
        model.Tick(NONE);
        CHECK(model.Tick(LEFT).empty());
        CHECK(model.Tick(START) == Sounds{CHOOSE});
        CHECK(disk.copied == (std::vector<std::pair<int, int>>{{10, 12}}));
        CHECK_EQ(model.GetCursor(), 12);
        // A copy that fails: a buzz, and back to the source
        disk.copied.clear();
        disk.refuse_copy = true;
        model = question;
        model.Tick(LEFT);
        CHECK(model.Tick(A) == (Sounds{CHOOSE, REFUSE}));
        CHECK_EQ(disk.copied.size(), std::size_t{1});
        CHECK(model.GetPhase() == Phase::BAR);
        CHECK_EQ(model.GetCursor(), 10);
        CHECK(!model.GetSource());
        CHECK(model.Tick(C) == Sounds{CHOOSE});
    }

    void Delete()
    {
        for (const Kind kind : {Kind::USED, Kind::UNREADABLE})
        {
            Disk disk = Disk::Full();
            disk.kinds[7] = kind;
            LoadScreenModel model = AtDelete(disk, 7);
            CHECK_EQ(model.GetArrow(), 1);
            const LoadScreenModel question = model;
            CHECK(model.Tick(A) == Sounds{CHOOSE}); // No
            CHECK(model.GetPhase() == Phase::BAR);
            model = question;
            CHECK(model.Tick(B).empty());
            CHECK(model.GetPhase() == Phase::BAR);
            CHECK(disk.removed.empty());
            CHECK_EQ(model.GetCursor(), 7);
            model = question;
            CHECK(model.Tick(LEFT) == Sounds{MOVE});
            CHECK(model.Tick(C) == Sounds{CHOOSE});
            CHECK(disk.removed == std::vector<int>{7});
            CHECK(model.GetPhase() == Phase::BAR);
            CHECK(model.GetAction() == Action::START);
            CHECK_EQ(model.GetCursor(), 7);
            // One that fails
            disk.refuse_remove = true;
            model = question;
            model.Tick(LEFT);
            CHECK(model.Tick(C) == (Sounds{CHOOSE, REFUSE}));
            CHECK(model.GetPhase() == Phase::BAR);
            CHECK_EQ(model.GetCursor(), 7);
            CHECK(model.Tick(A) == Sounds{CHOOSE});
        }
    }

    // ----- The cursor and the list -----

    // The original's four places
    void TwoByTwo()
    {
        Disk disk;
        const LoadScreenRules rules = MakeRules(4);
        const std::array<std::array<int, 4>, 4> moves{{{1, 3, 1, 2}, {2, 4, 1, 2}, {1, 3, 3, 4}, {2, 4, 3, 4}}};
        const std::array<Joypad, 4> pads{UP, DOWN, LEFT, RIGHT};
        for (int from = 1; from <= 4; ++from)
        {
            for (std::size_t way = 0; way < 4; ++way)
            {
                LoadScreenModel model = AtPick(disk, Action::START, from, {2, 2}, rules);
                const int to = moves[static_cast<std::size_t>(from - 1)][way];
                CHECK(model.Tick(pads[way]) == (to != from ? Sounds{MOVE} : Sounds{}));
                CHECK_EQ(model.GetCursor(), to);
                CHECK_EQ(model.GetFirstRow(), 0);
                CHECK(model.GetScrollRows() == 0.0);
                CHECK(!model.IsScrollUpShown() && !model.IsScrollDownShown());
                // Nigel swings, at an edge too
                CHECK(model.GetNigel() == (Nigel{15, 0}));
            }
        }
    }

    void Opening()
    {
        Disk disk;
        const auto first = [&disk](int cursor, Grid grid, int slots = SLOTS) {
            const LoadScreenModel model(MakeRules(slots), disk.Slots(), cursor, grid);
            CHECK_EQ(model.GetCursor(), cursor);
            return model.GetFirstRow();
        };
        CHECK_EQ(first(1, {4, 4}), 0);
        CHECK_EQ(first(9, {4, 4}), 0);  // Row 2 in the middle of 0-3
        CHECK_EQ(first(13, {4, 4}), 1);
        CHECK_EQ(first(100, {4, 4}), 22); // Row 24
        CHECK_EQ(first(100, {4, 5}), 22);
        CHECK_EQ(first(256, {4, 4}), 60);
        CHECK_EQ(first(256, {6, 6}), 37); // 43 rows
        CHECK_EQ(first(200, {1, 1}), 199);
        CHECK_EQ(first(3, {5, 3}, 3), 0);
        // A cursor that isn't a slot
        CHECK_EQ(LoadScreenModel(MakeRules(), disk.Slots(), 0, {2, 2}).GetCursor(), 1);
        CHECK_EQ(LoadScreenModel(MakeRules(), disk.Slots(), 999, {2, 2}).GetCursor(), 256);
        // The grid: at least 1 x 1, no rows past the last slot's
        const auto grid = [&disk](Grid wanted, int slots = SLOTS) {
            return LoadScreenModel(MakeRules(slots), disk.Slots(), 1, wanted).GetGrid();
        };
        CHECK(grid({0, -3}) == (Grid{1, 1}));
        CHECK(grid({17, 40}) == (Grid{17, 16}));
        CHECK(grid({16, 40}) == (Grid{16, 16}));
        CHECK(grid({5, 4}, 3) == (Grid{5, 1}));
        CHECK(grid({2, 4}, 3) == (Grid{2, 2}));
    }

    void ShortLastRow()
    {
        Disk disk;
        for (const int columns : {3, 5, 6, 7, 13, 17})
        {
            const int last_row = (SLOTS - 1) / columns;
            const int in_last = SLOTS - last_row * columns;
            CHECK(in_last < columns);
            for (int column = 0; column < columns; ++column)
            {
                const int above = (last_row - 1) * columns + column + 1;
                LoadScreenModel model = AtPick(disk, Action::START, above, {columns, 2});
                CHECK(model.Tick(DOWN) == Sounds{MOVE});
                CHECK_EQ(model.GetCursor(), std::min(above + columns, SLOTS));
                model.Tick(NONE);
                // Nothing below it, and up goes straight up
                const int there = model.GetCursor();
                CHECK(model.Tick(DOWN).empty());
                CHECK_EQ(model.GetCursor(), there);
                model.Tick(UP);
                CHECK_EQ(model.GetCursor(), there - columns);
            }
            // Right ends at the last slot, and left at its row's first
            LoadScreenModel model = AtPick(disk, Action::START, SLOTS, {columns, 2});
            CHECK(model.Tick(RIGHT).empty());
            CHECK_EQ(model.GetCursor(), SLOTS);
            for (int i = 0; i < columns; ++i)
            {
                Press(model, LEFT);
            }
            CHECK_EQ(model.GetCursor(), last_row * columns + 1);
        }
        // A list shorter than the grid's row
        LoadScreenModel model = AtPick(disk, Action::START, 1, {5, 3}, MakeRules(3));
        for (const int slot : {2, 3, 3})
        {
            Press(model, RIGHT);
            CHECK_EQ(model.GetCursor(), slot);
        }
        CHECK(model.Tick(DOWN).empty());
        CHECK(model.Tick(UP).empty());
        CHECK_EQ(model.GetCursor(), 3);
    }

    void CheckInView(const LoadScreenModel& model)
    {
        const Grid grid = model.GetGrid();
        const int row = (model.GetCursor() - 1) / grid.columns;
        const int all = (SLOTS + grid.columns - 1) / grid.columns;
        const int first = model.GetFirstRow();
        CHECK(model.GetCursor() >= 1 && model.GetCursor() <= SLOTS);
        CHECK(first >= 0 && first + grid.rows <= all);
        CHECK(row >= first && row < first + grid.rows);
        if (grid.rows >= 4)
        {
            CHECK((row > first || first == 0) && (row < first + grid.rows - 1 || first + grid.rows == all));
        }
    }

    // Every slot from slot 1 by single presses, at each size; with 4 rows or more, another always in
    // sight above and below but at the list's ends
    void EverySlot()
    {
        Disk disk;
        for (int columns = 1; columns <= 17; ++columns)
        {
            for (int rows = 1; rows <= 16; ++rows)
            {
                const Grid grid{columns, rows};
                const LoadScreenModel start = AtPick(disk, Action::START, 1, grid);
                const int all = (SLOTS + columns - 1) / columns;
                std::vector<bool> seen(SLOTS + 1);
                const auto visit = [&](const LoadScreenModel& model) {
                    CheckInView(model);
                    seen[static_cast<std::size_t>(model.GetCursor())] = true;
                    const int row = (model.GetCursor() - 1) / columns - model.GetFirstRow();
                    if (model.GetGrid().rows >= 4)
                    {
                        CHECK(row > 0 || model.GetFirstRow() == 0);
                        CHECK(row < model.GetGrid().rows - 1 || model.GetFirstRow() + model.GetGrid().rows == all);
                    }
                };
                // Down the first column, and along each row
                LoadScreenModel down = start;
                for (int row = 0; row < all; ++row)
                {
                    LoadScreenModel along = down;
                    for (int column = 0; column < columns; ++column)
                    {
                        visit(along);
                        along.Tick(RIGHT);
                        along.Tick(NONE);
                    }
                    down.Tick(DOWN);
                    down.Tick(NONE);
                }
                CHECK_EQ(std::count(seen.begin() + 1, seen.end(), true), SLOTS);
                // And up again from the last
                LoadScreenModel up = AtPick(disk, Action::START, SLOTS, grid);
                for (int row = 0; row < all; ++row)
                {
                    visit(up);
                    up.Tick(UP);
                    up.Tick(NONE);
                }
                CHECK(up.GetCursor() <= columns);
                CHECK_EQ(up.GetFirstRow(), 0);
            }
        }
    }

    void LookAhead()
    {
        Disk disk;
        // 4 rows: it scrolls as the cursor would reach the 4th; back, as it would reach the 1st
        LoadScreenModel model = AtPick(disk, Action::START, 1, {2, 4});
        const auto rows = [&model](const Joypad& pad, int presses) {
            std::vector<int> first;
            for (int i = 0; i < presses; ++i)
            {
                Press(model, pad);
                first.push_back(model.GetFirstRow());
            }
            return first;
        };
        CHECK(rows(DOWN, 5) == (std::vector<int>{0, 0, 1, 2, 3}));
        CHECK(rows(UP, 5) == (std::vector<int>{3, 2, 1, 0, 0}));
        // 3 rows: only to keep it in view
        model = AtPick(disk, Action::START, 1, {2, 3});
        CHECK(rows(DOWN, 5) == (std::vector<int>{0, 0, 1, 2, 3}));
        CHECK(rows(UP, 5) == (std::vector<int>{3, 3, 2, 1, 0}));
        // The scroll arrows, where there's more, blinking
        model = AtPick(disk, Action::START, 1, {2, 4});
        int shown = 0;
        for (int i = 0; i < 128; ++i)
        {
            model.Tick(NONE);
            CHECK(!model.IsScrollUpShown());
            shown += model.IsScrollDownShown();
        }
        CHECK_EQ(shown, 64);
        rows(DOWN, 3);
        int up = 0, down = 0, changes = 0;
        bool last = model.IsScrollUpShown();
        for (int i = 0; i < 128; ++i)
        {
            model.Tick(NONE);
            up += model.IsScrollUpShown();
            down += model.IsScrollDownShown();
            changes += std::exchange(last, model.IsScrollUpShown()) != last;
        }
        CHECK_EQ(up, 64);
        CHECK_EQ(down, 64);
        CHECK_EQ(changes, 4);
        // At the end only up; none in the bar
        model = AtPick(disk, Action::START, SLOTS, {2, 4});
        up = down = 0;
        for (int i = 0; i < 64; ++i)
        {
            model.Tick(NONE);
            up += model.IsScrollUpShown();
            down += model.IsScrollDownShown();
        }
        CHECK_EQ(up, 32);
        CHECK_EQ(down, 0);
        model.Tick(B);
        for (int i = 0; i < 64; ++i)
        {
            model.Tick(NONE);
            CHECK(!model.IsScrollUpShown() && !model.IsScrollDownShown());
        }
    }

    bool Near(double a, double b)
    {
        return std::abs(a - b) < 1e-9;
    }

    void Scroll()
    {
        Disk disk;
        // A single press: 8 frames, the move's own the first; the list lower after a move down
        for (const bool down : {true, false})
        {
            LoadScreenModel model = AtPick(disk, Action::START, 101, {2, 2});
            if (down)
            {
                Press(model, DOWN); // To the view's last row, whichever it opened on
                Run(model, NONE, 10);
            }
            else
            {
                Press(model, UP);
                Run(model, NONE, 10);
            }
            const int first = model.GetFirstRow();
            CHECK(model.Tick(down ? DOWN : UP) == Sounds{MOVE});
            CHECK_EQ(model.GetFirstRow(), first + (down ? 1 : -1));
            for (int left = 7; left >= 0; --left)
            {
                CHECK(Near(model.GetScrollRows(), (down ? 1 : -1) * left / 8.0));
                model.Tick(NONE);
            }
            CHECK(Near(model.GetScrollRows(), 0));
        }
        LoadScreenModel model = AtPick(disk, Action::START, 101, {2, 2});
        Press(model, DOWN);
        Run(model, NONE, 10);
        model.Tick(DOWN);
        model.Tick(NONE);
        CHECK(Near(model.GetScrollRows(), 6 / 8.0));
        const LoadScreenModel scrolling = model;
        // An edge's press leaves it, the next move ends it
        model.Tick(LEFT);
        CHECK(Near(model.GetScrollRows(), 5 / 8.0));
        model.Tick(RIGHT);
        CHECK(Near(model.GetScrollRows(), 0));
        // A quick second press scrolls from the start again; the cursor never waits
        model = scrolling;
        const int cursor = model.GetCursor();
        model.Tick(DOWN);
        CHECK_EQ(model.GetCursor(), cursor + 2);
        CHECK(Near(model.GetScrollRows(), 7 / 8.0));
        // A button ends it, chosen, refused or backing out
        for (const Joypad& button : {A, B})
        {
            model = scrolling;
            model.Tick(button);
            CHECK(Near(model.GetScrollRows(), 0));
        }
        disk.refuse_start = true;
        model = scrolling;
        model.Tick(A);
        CHECK(model.GetPhase() == Phase::PICK);
        CHECK(Near(model.GetScrollRows(), 0));
        // So does a new grid, but not the same again
        model = scrolling;
        model.SetGrid({2, 2});
        CHECK(Near(model.GetScrollRows(), 6 / 8.0));
        model.SetGrid({2, 3});
        CHECK(Near(model.GetScrollRows(), 0));
    }

    // ----- A direction held -----

    // The frames at which the cursor moves while held, and those that sound, counted from the press
    struct Held
    {
        std::vector<int> moves, sounds;
    };
    Held Hold(LoadScreenModel& model, const Joypad& pad, int frames)
    {
        Held held;
        for (int frame = 0; frame < frames; ++frame)
        {
            const int before = model.GetCursor();
            const Sounds sounds = model.Tick(pad);
            if (model.GetCursor() != before)
            {
                held.moves.push_back(frame);
            }
            if (!sounds.empty())
            {
                CHECK(sounds == Sounds{MOVE});
                held.sounds.push_back(frame);
            }
        }
        return held;
    }

    void Repeat()
    {
        Disk disk;
        std::vector<int> expected{0, 15, 23, 31, 39, 47, 55, 63};
        for (int frame = 67; frame <= 119; frame += 4)
        {
            expected.push_back(frame);
        }
        for (int frame = 123; frame < 200; frame += 2)
        {
            expected.push_back(frame);
        }
        for (const Joypad& way : {DOWN, UP})
        {
            LoadScreenModel model = AtPick(disk, Action::START, 128, {1, 4});
            const Held held = Hold(model, way, 200);
            CHECK(held.moves == expected);
            // The sound at most once in 8 frames
            CHECK_EQ(held.sounds.front(), 0);
            CHECK(std::vector<int>(held.sounds.begin(), held.sounds.begin() + 10)
                  == (std::vector<int>{0, 15, 23, 31, 39, 47, 55, 63, 71, 79}));
            for (std::size_t i = 1; i < held.sounds.size(); ++i)
            {
                CHECK(held.sounds[i] - held.sounds[i - 1] >= 8);
                CHECK(held.sounds[i] - held.sounds[i - 1] <= 15);
            }
            // Let go and pressed again: from the beginning, with its sound however soon
            model.Tick(NONE);
            const Held again = Hold(model, way, 30);
            CHECK(again.moves == (std::vector<int>{0, 15, 23}));
            CHECK(again.sounds == again.moves);
        }
        // Left and right too, as far as the row goes
        LoadScreenModel model = AtPick(disk, Action::START, 1, {5, 4});
        CHECK(Hold(model, RIGHT, 100).moves == (std::vector<int>{0, 15, 23, 31}));
        CHECK_EQ(model.GetCursor(), 5);
        // The whole list, as long as the design says (section 2's table): 2 columns 5.5 s, 8 2.3 s
        for (const auto& [columns, tenths] : std::vector<std::pair<int, int>>{{2, 55}, {3, 41}, {4, 34}, {5, 30}, {6, 27}, {8, 23}, {13, 18}, {17, 15}})
        {
            LoadScreenModel whole = AtPick(disk, Action::START, 1, {columns, 4});
            const int frames = Hold(whole, DOWN, 600).moves.back();
            CHECK_EQ((SLOTS - 1) / columns, (whole.GetCursor() - 1) / columns);
            CHECK_EQ(static_cast<int>(std::lround(frames / 6.0)), tenths);
        }
    }

    void HeldScroll()
    {
        // What's drawn: 8 frames a row, then 4 as the next move comes sooner, then whole rows
        Disk disk;
        LoadScreenModel model = AtPick(disk, Action::START, 20, {1, 1});
        for (int frame = 0; frame < 160; ++frame)
        {
            model.Tick(DOWN);
            const double scroll = model.GetScrollRows();
            double wanted = 0;
            if (frame < 15)
            {
                wanted = std::max(0, 7 - frame) / 8.0;
            }
            else if (frame < 63)
            {
                wanted = (7 - (frame - 15) % 8) / 8.0;
            }
            else if (frame < 123)
            {
                wanted = (3 - (frame - 63) % 4) / 4.0;
            }
            CHECK_MSG(Near(scroll, wanted), "scroll at frame " + std::to_string(frame));
        }
    }

    void TwoDirections()
    {
        Disk disk;
        // The last pressed counts, afresh; let go, the other goes on afresh
        LoadScreenModel model = AtPick(disk, Action::START, 101, {5, 4});
        Run(model, DOWN, 10);
        CHECK_EQ(model.GetCursor(), 106);
        CHECK(Hold(model, DOWN | RIGHT, 20).moves == (std::vector<int>{0, 15}));
        CHECK_EQ(model.GetCursor(), 108);
        CHECK(Hold(model, DOWN, 20).moves == (std::vector<int>{0, 15}));
        CHECK_EQ(model.GetCursor(), 118);
        Run(model, NONE, 1);
        Run(model, LEFT, 3);
        CHECK_EQ(model.GetCursor(), 117);
        model.Tick(LEFT | UP);
        CHECK_EQ(model.GetCursor(), 112);
        // Pressed together: up or down; up before down, left before right
        const auto both = [&disk](const Joypad& pad) {
            LoadScreenModel fresh = AtPick(disk, Action::START, 103, {5, 4});
            fresh.Tick(pad);
            return fresh.GetCursor();
        };
        CHECK_EQ(both(DOWN | RIGHT), 108);
        CHECK_EQ(both(UP | LEFT), 98);
        CHECK_EQ(both(UP | DOWN), 98);
        CHECK_EQ(both(LEFT | RIGHT), 102);
        // Down beside up: up goes on as it was
        model = AtPick(disk, Action::START, 101, {5, 4});
        Run(model, UP, 5);
        CHECK(Hold(model, UP | DOWN, 20).moves == (std::vector<int>{10, 18})); // 15 and 23 since the press
        CHECK_EQ(model.GetCursor(), 86);
    }

    void HeldIntoAState()
    {
        Disk disk = Disk::Full();
        disk.kinds.erase(100);
        // Into PICK: nothing until let go
        LoadScreenModel model = AtBar(disk, 11);
        Run(model, DOWN, 5);
        model.Tick(DOWN | A);
        CHECK(model.GetPhase() == Phase::PICK);
        CHECK(Run(model, DOWN | A, 200).empty());
        CHECK_EQ(model.GetCursor(), 11);
        CHECK(model.GetNigel()->animation == 3);
        // Another direction counts beside it, and back to that one alone is no press of it
        CHECK(model.Tick(DOWN | RIGHT) == Sounds{MOVE});
        CHECK_EQ(model.GetCursor(), 12);
        CHECK(Run(model, DOWN, 50).empty());
        model.Tick(NONE);
        CHECK(Hold(model, DOWN, 20).moves == (std::vector<int>{0, 15}));
        CHECK_EQ(model.GetCursor(), 16);
        // Into "To?": the slot it picked stays picked
        model = AtPick(disk, Action::COPY, 1);
        Run(model, DOWN, 130);
        const int source = model.GetCursor();
        CHECK(source > 40 && source < 90);
        model.Tick(DOWN | A);
        CHECK(model.GetPhase() == Phase::TO);
        CHECK_EQ(model.GetCursor(), 100);
        CHECK(Run(model, DOWN, 100).empty());
        CHECK_EQ(model.GetCursor(), 100);
        model.Tick(NONE);
        CHECK(model.Tick(DOWN) == Sounds{MOVE});
        CHECK_EQ(model.GetCursor(), 102);
        // And into the bar and the question
        model = AtPick(disk, Action::START, 1);
        model.Tick(RIGHT);
        model.Tick(RIGHT | B);
        CHECK(Run(model, RIGHT, 30).empty());
        CHECK(model.GetAction() == Action::START);
        model = AtPick(disk, Action::DELETE_SLOT, 2);
        model.Tick(LEFT);
        CHECK_EQ(model.GetCursor(), 1);
        model.Tick(LEFT | A);
        CHECK(Run(model, LEFT, 30).empty());
        CHECK_EQ(model.GetArrow(), 1);
    }

    void ButtonsWhileHeld()
    {
        Disk disk = Disk::Full();
        disk.refuse_start = true;
        // A button works with a direction down; a move due on its tick is dropped, the next comes in time
        LoadScreenModel model = AtPick(disk, Action::START, 1, {1, 4});
        Run(model, DOWN, 15);
        CHECK_EQ(model.GetCursor(), 2);
        CHECK(model.Tick(DOWN | A) == (Sounds{CHOOSE, REFUSE}));
        CHECK_EQ(model.GetCursor(), 2);
        CHECK(Hold(model, DOWN | A, 20).moves == (std::vector<int>{7, 15}));
        // A button held isn't pressed again, another is, and the same once let go
        CHECK(Run(model, A, 10).empty());
        CHECK(model.Tick(A | C) == (Sounds{CHOOSE, REFUSE}));
        CHECK(model.Tick(A).empty());
        model.Tick(NONE);
        CHECK(model.Tick(A) == (Sounds{CHOOSE, REFUSE}));
        // A direction pressed with a button doesn't move, nor does he swing
        model = AtPick(disk, Action::START, 1, {1, 4});
        model.Tick(NONE);
        model.Tick(DOWN | START);
        CHECK_EQ(model.GetCursor(), 1);
        CHECK(model.GetNigel() == (Nigel{3, 0}));
        // An edge: the held time goes on
        LoadScreenRules rules = MakeRules();
        disk.refuse_start = false;
        model = AtPick(disk, Action::START, 255, {1, 1}, rules);
        CHECK(Hold(model, DOWN, 40).moves == std::vector<int>{0});
    }

    // ----- Pictures -----

    void Dim()
    {
        Disk disk = Disk::Full();
        LoadScreenModel model = AtPick(disk, Action::COPY);
        CHECK_EQ(model.GetWindowTint(), 0);
        // Moving doesn't change it
        for (int tick = 1; tick <= 30; ++tick)
        {
            model.Tick(tick % 2 ? RIGHT : LEFT);
            CHECK_EQ(model.GetWindowTint(), std::min(tick / 6, 3));
            CHECK_EQ(model.GetBarTint(), 0);
        }
        model.Tick(B);
        CHECK_EQ(model.GetWindowTint(), 0);
        // It goes on through "To?" and the question, the presses' own ticks and the waits not counted
        model = AtPick(disk, Action::COPY);
        Run(model, NONE, 5);
        Press(model, A); // The press, the wait, and one counted
        CHECK(model.GetPhase() == Phase::TO);
        CHECK_EQ(model.GetWindowTint(), 1);
        Run(model, NONE, 4);
        model.Tick(RIGHT);
        CHECK_EQ(model.GetWindowTint(), 1);
        model.Tick(A);
        model.Tick(NONE);
        CHECK(model.GetPhase() == Phase::ASK);
        CHECK_EQ(model.GetWindowTint(), 1);
        model.Tick(NONE);
        CHECK_EQ(model.GetWindowTint(), 2);
        Run(model, NONE, 5);
        CHECK_EQ(model.GetWindowTint(), 2);
        model.Tick(NONE);
        CHECK_EQ(model.GetWindowTint(), 3);
        Run(model, NONE, 50);
        CHECK_EQ(model.GetWindowTint(), 3);
        // Anew the next time
        model.Tick(B);
        model.Tick(A);
        Run(model, NONE, 5);
        CHECK_EQ(model.GetWindowTint(), 0);
        model.Tick(NONE);
        CHECK_EQ(model.GetWindowTint(), 1);
    }

    std::vector<Nigel> Pictures(LoadScreenModel& model, const Joypad& pad, int ticks)
    {
        std::vector<Nigel> pictures;
        for (int i = 0; i < ticks; ++i)
        {
            model.Tick(pad);
            CHECK(model.GetNigel().has_value());
            pictures.push_back(model.GetNigel().value_or(Nigel{}));
        }
        return pictures;
    }

    void NigelWalks()
    {
        Disk disk = Disk::Full();
        LoadScreenModel model = AtPick(disk, Action::COPY);
        CHECK(!model.GetNigel());
        std::vector<Nigel> pictures = Pictures(model, NONE, 170);
        for (int tick = 0; tick < 170; ++tick)
        {
            CHECK((pictures[static_cast<std::size_t>(tick)] == Nigel{3, tick / 10 % 8}));
        }
        // A press: he swings, then idles from the beginning. A second press, or a direction held, doesn't
        // start it again.
        pictures = Pictures(model, LEFT, 3);
        const std::vector<Nigel> more = Pictures(model, NONE, 7);
        pictures.insert(pictures.end(), more.begin(), more.end());
        const std::vector<Nigel> held = Pictures(model, RIGHT, 40);
        pictures.insert(pictures.end(), held.begin(), held.end());
        for (int tick = 0; tick < 50; ++tick)
        {
            const Nigel wanted = tick < 24 ? Nigel{15, tick / 6} : Nigel{3, (tick - 24) / 10};
            CHECK(pictures[static_cast<std::size_t>(tick)] == wanted);
        }
        // His walk goes on from its picture over the bar
        model.Tick(B);
        CHECK(!model.GetNigel());
        Press(model, NONE);
        model.Tick(A);
        CHECK(!model.GetNigel());
        model.Tick(NONE);
        CHECK((model.GetNigel() == Nigel{3, 2}));
        // The question: still from its first tick, and the last one drawn while "To?" comes up
        model = AtPick(disk, Action::COPY);
        model.Tick(DOWN);
        Run(model, NONE, 8);
        CHECK((model.GetNigel() == Nigel{15, 1}));
        model.Tick(A);
        CHECK((model.GetNigel() == Nigel{15, 1}));
        model.Tick(NONE);
        CHECK((model.GetNigel() == Nigel{15, 1}));
        model.Tick(NONE); // Idle from where the swing was: 4 of the picture's frames gone
        CHECK((model.GetNigel() == Nigel{3, 1}));
        Run(model, NONE, 6);
        CHECK((model.GetNigel() == Nigel{3, 1}));
        model.Tick(NONE);
        CHECK((model.GetNigel() == Nigel{3, 2}));
        // A refusal puts him back to idle too, from the next tick
        model = AtTo(disk, 1);
        CHECK_EQ(model.GetCursor(), 1);
        model.Tick(LEFT);
        CHECK((model.GetNigel() == Nigel{15, 0}));
        CHECK(model.Tick(A) == (Sounds{CHOOSE, REFUSE}));
        CHECK((model.GetNigel() == Nigel{15, 0}));
        model.Tick(NONE);
        CHECK((model.GetNigel() == Nigel{3, 0}));
        model = AtDelete(disk, 1);
        CHECK((model.GetNigel() == Nigel{1, 0}));
        Run(model, NONE, 50);
        CHECK((model.GetNigel() == Nigel{1, 0}));
        model.Tick(B);
        CHECK(!model.GetNigel());
    }

    // ----- The start -----

    void StartSequence()
    {
        Disk disk;
        LoadScreenModel model = AtPick(disk, Action::START, 9);
        Run(model, NONE, 30);
        CHECK_EQ(model.GetWindowTint(), 3);
        CHECK(model.Tick(A) == Sounds{CHOOSE});
        CHECK(model.GetPhase() == Phase::START);
        const Nigel before = *model.GetNigel();
        // A direction doesn't end it, nor the button still held; frame 0 two ticks after the press
        CHECK(model.Tick(A | UP).empty());
        CHECK(*model.GetNigel() == before);
        for (int frame = 0; frame <= 120; ++frame)
        {
            CHECK(model.Tick(frame % 20 < 10 ? A | DOWN : A) == (frame == 71 ? Sounds{SWING} : Sounds{}));
            CHECK(model.GetPhase() == Phase::START);
            CHECK_EQ(model.GetStartFrame(), frame);
            CHECK_EQ(model.GetCursor(), 9);
            const int steps = frame < 10 ? 0 : std::min((frame - 10) / 6 + 1, 7);
            CHECK_EQ(model.GetWindowTint(), std::min(3 + steps, 7));
            CHECK_EQ(model.GetBarTint(), steps);
            CHECK_EQ(model.GetDarkness(), 0);
            // His walk goes on from tick 31 of PICK, the swing, one frame of it again, then still
            const Nigel nigel = frame < 71 ? Nigel{3, (30 + frame) / 10 % 8}
                              : frame < 95 ? Nigel{15, (frame - 71) / 6}
                              : frame < 96 ? Nigel{3, 0}
                                           : Nigel{1, 0};
            CHECK_MSG(model.GetNigel() == nigel, "Nigel at frame " + std::to_string(frame));
        }
        // The fade, its first level at once, then done
        for (int tick = 0; tick < FADE; ++tick)
        {
            CHECK(model.GetPhase() != Phase::DONE);
            CHECK(model.Tick(tick % 2 ? B : A).empty()); // A still held: the frames have run out
            CHECK_EQ(model.GetDarkness(), tick / 2 + 1);
            CHECK_EQ(model.GetStartFrame(), 120);
            CHECK_EQ(model.GetWindowTint(), 7);
            CHECK((model.GetNigel() == Nigel{1, 0}));
        }
        CHECK(model.GetPhase() == Phase::DONE);
        // Nothing more happens
        for (const Joypad& pad : {A, B, DOWN, NONE, START})
        {
            CHECK(model.Tick(pad).empty());
            CHECK(model.GetPhase() == Phase::DONE);
            CHECK_EQ(model.GetCursor(), 9);
            CHECK_EQ(model.GetDarkness(), 7);
        }
        CHECK(disk.started == std::vector<int>{9});
        CHECK(disk.copied.empty() && disk.removed.empty());
    }

    void StartSkipped()
    {
        Disk disk;
        // Any fresh button, at any frame: the fade begins on that tick, from the frame last shown
        for (const Joypad& button : {A, B, C, START})
        {
            for (const int frame : {0, 1, 30, 71, 120})
            {
                LoadScreenModel model = AtPick(disk);
                Run(model, NONE, 3);
                model.Tick(A);
                Run(model, NONE, 1 + frame);
                CHECK(model.GetPhase() == Phase::START);
                CHECK(model.Tick(button).empty());
                CHECK(model.GetPhase() == Phase::FADE_OUT);
                CHECK_EQ(model.GetDarkness(), 1);
                CHECK_EQ(model.GetStartFrame(), std::max(frame - 1, 0));
                Run(model, NONE, FADE - 2);
                CHECK(model.GetPhase() == Phase::FADE_OUT);
                model.Tick(NONE);
                CHECK(model.GetPhase() == Phase::DONE);
            }
        }
        // Chosen before the windows were dark: on from the level they had
        LoadScreenModel model = AtPick(disk);
        Run(model, NONE, 7);
        model.Tick(A);
        Run(model, NONE, 1 + 10);
        CHECK_EQ(model.GetWindowTint(), 1);
        model.Tick(NONE);
        CHECK_EQ(model.GetWindowTint(), 2);
        CHECK_EQ(model.GetBarTint(), 1);
        Run(model, NONE, 60);
        CHECK_EQ(model.GetWindowTint(), 7);
    }

    // ----- A new grid, in every state -----

    void Resize()
    {
        Disk disk = Disk::Full();
        disk.kinds.erase(90);
        std::vector<LoadScreenModel> states;
        states.emplace_back(MakeRules(), disk.Slots(), 77, Grid{4, 4});
        states.push_back(AtBar(disk, 77, {4, 4}));
        states.push_back(AtPick(disk, Action::COPY, 77, {4, 4}));
        states.push_back(AtTo(disk, 77, {4, 4}));
        states.push_back(states.back());
        Press(states.back(), A);
        states.push_back(AtPick(disk, Action::START, 77, {4, 4}));
        states.back().Tick(NONE);
        states.back().Tick(A);
        Run(states.back(), NONE, 20);
        states.push_back(states.back());
        states.back().Tick(B);
        states.push_back(states.back());
        Run(states.back(), NONE, FADE);
        for (std::size_t i = 0; i < states.size(); ++i)
        {
            const LoadScreenModel& was = states[i];
            CHECK_EQ(static_cast<int>(was.GetPhase()), static_cast<int>(i));
            CheckInView(was);
            for (int columns = 1; columns <= 17; ++columns)
            {
                for (int rows = 1; rows <= 16; rows += 3)
                {
                    LoadScreenModel model = was;
                    model.SetGrid({columns, rows});
                    CheckInView(model);
                    CHECK(model.GetPhase() == was.GetPhase());
                    CHECK_EQ(model.GetCursor(), was.GetCursor());
                    CHECK(model.GetSource() == was.GetSource());
                    CHECK_EQ(model.GetArrow(), was.GetArrow());
                    CHECK_EQ(model.GetDarkness(), was.GetDarkness());
                    CHECK_EQ(model.GetWindowTint(), was.GetWindowTint());
                    CHECK_EQ(model.GetStartFrame(), was.GetStartFrame());
                    CHECK(model.GetNigel() == was.GetNigel());
                    // The list moves as little as needed: not at all where the cursor still shows, and
                    // with four rows or more the one ahead of it
                    const int row = (was.GetCursor() - 1) / columns;
                    const int all = (SLOTS + columns - 1) / columns;
                    const int shown = model.GetGrid().rows;
                    const int old = was.GetFirstRow();
                    const int ahead = shown >= 4 ? 1 : 0;
                    const int first = model.GetFirstRow();
                    if (old + shown <= all && (row >= old + ahead || old == 0) && (row < old + shown - ahead || old + shown == all))
                    {
                        CHECK_EQ(first, old);
                    }
                    else
                    {
                        CHECK(row == first + ahead || row == first + shown - 1 - ahead || first == 0 || first + shown == all);
                    }
                    // And it goes on as if nothing had happened
                    LoadScreenModel other = was;
                    for (int tick = 0; tick < 20; ++tick)
                    {
                        CHECK(model.Tick(tick == 3 ? B : NONE) == other.Tick(tick == 3 ? B : NONE));
                        CHECK(model.GetPhase() == other.GetPhase());
                        CHECK_EQ(model.GetCursor(), other.GetCursor());
                        CheckInView(model);
                    }
                }
            }
        }
        // While a direction is held: the repeat goes on
        LoadScreenModel model = AtPick(disk, Action::START, 1, {4, 4});
        Run(model, DOWN, 10);
        model.SetGrid({2, 3});
        CHECK(Hold(model, DOWN, 14).moves == (std::vector<int>{5, 13}));
        CHECK_EQ(model.GetCursor(), 9);
    }

    // A row ahead is in sight also after a jump to the edge of the view, and goes on being
    void AheadAfterJump()
    {
        Disk disk = Disk::Full(6);
        LoadScreenModel model = AtTo(disk, 1, {2, 4});
        CHECK_EQ(model.GetCursor(), 7);
        CHECK_EQ(model.GetFirstRow(), 1);
        for (int row = 4; row < 127; ++row)
        {
            Press(model, DOWN);
            CHECK_EQ(model.GetFirstRow(), row - 2);
        }
        Press(model, DOWN);
        CHECK_EQ(model.GetCursor(), 255);
        CHECK_EQ(model.GetFirstRow(), 124);
        // A jump to the first row out of sight puts it in the middle, as any other out of sight
        disk = Disk::Full(10);
        CHECK_EQ(AtTo(disk, 1, {2, 5}).GetFirstRow(), 3);
        // With too few rows for one on each side there is none, whatever the rules ask
        LoadScreenRules rules = MakeRules();
        rules.scroll.look_ahead_from_rows = 1;
        for (const int rows : {1, 2, 3})
        {
            model = AtPick(disk, Action::START, 1, {1, rows}, rules);
            for (int slot = 2; slot <= 10; ++slot)
            {
                Press(model, DOWN);
                CHECK_EQ(model.GetFirstRow(), rows == 3 ? slot - 2 : slot - rows);
            }
        }
    }

    // Values a mod may choose: tints that begin with the sequence, and fades of a step or none
    void OtherRules()
    {
        Disk disk = Disk::Full();
        LoadScreenRules rules = MakeRules();
        rules.start.fade_from = 0;
        LoadScreenModel model = AtBar(disk, 1, {2, 2}, rules);
        CHECK(model.GetBarTint() == 0 && model.GetWindowTint() == 0);
        Press(model, A);
        CHECK(model.GetPhase() == Phase::PICK && model.GetBarTint() == 0 && model.GetWindowTint() == 0);
        Press(model, A);
        CHECK(model.GetPhase() == Phase::START && model.GetBarTint() == 1);
        for (const int steps : {0, 1})
        {
            rules = MakeRules();
            rules.fade = {steps, 1};
            model = LoadScreenModel(rules, disk.Slots(), 1, {2, 2});
            CHECK_EQ(model.GetDarkness(), steps);
            Run(model, NONE, steps + 1);
            CHECK(model.GetPhase() == Phase::BAR && model.GetDarkness() == 0);
            Press(model, A);
            Press(model, A);
            Press(model, A);
            CHECK(model.GetPhase() == Phase::DONE);
            CHECK_EQ(model.GetDarkness(), steps);
        }
    }

    // What the review's mutants showed to be unchecked
    void Review()
    {
        // The scroll arrows: in PICK and "To?" alike, not at a question, on and off from the opening
        Disk disk = Disk::Full();
        for (const Phase phase : {Phase::PICK, Phase::TO, Phase::ASK})
        {
            LoadScreenModel model = phase == Phase::PICK ? AtPick(disk, Action::COPY, 101, {2, 4})
                                  : phase == Phase::TO   ? AtTo(disk, 101, {2, 4})
                                                         : AtDelete(disk, 101, {2, 4});
            CHECK(model.GetPhase() == phase);
            // Ticks so far: the fade and the bar's first, the way to the action, the press; the next press and wait
            int clock = FADE + 1 + (phase == Phase::ASK ? 6 : 3) + 1 + (phase == Phase::PICK ? 0 : 3);
            for (int i = 0; i < 130; ++i)
            {
                model.Tick(NONE);
                const bool shown = phase != Phase::ASK && ++clock % 64 < 32;
                CHECK_EQ(model.IsScrollUpShown(), shown);
                CHECK_EQ(model.IsScrollDownShown(), shown);
            }
        }
        // B works with a direction down
        LoadScreenModel model = AtPick(disk, Action::START, 1, {1, 4});
        Run(model, DOWN, 5);
        CHECK(model.Tick(DOWN | B).empty());
        CHECK(model.GetPhase() == Phase::BAR);
        // Let go in the wait before "To?" reads, and pressed on its first tick: a press
        model = AtPick(disk, Action::COPY, 1, {1, 4});
        Run(model, DOWN, 3);
        model.Tick(DOWN | A);
        model.Tick(NONE);
        CHECK(model.Tick(DOWN) == Sounds{MOVE});
        // At an edge the held time goes on
        model = AtPick(disk, Action::START, 255, {1, 1});
        Run(model, RIGHT, 20);
        model.SetGrid({2, 1});
        CHECK(Hold(model, RIGHT, 20).moves == std::vector<int>{3});
        // No repeat table: no repeat, and a whole scroll
        LoadScreenRules rules = MakeRules();
        rules.repeat.clear();
        model = AtPick(disk, Action::START, 1, {1, 1}, rules);
        model.Tick(DOWN);
        CHECK(Near(model.GetScrollRows(), 7 / 8.0));
        CHECK(Hold(model, DOWN, 200).moves.empty());
        // The press that ends a question starts the arrow's count as the bar's does
        model = AtDelete(disk, 1);
        model.Tick(B);
        for (int tick = 2; tick <= 40; ++tick)
        {
            model.Tick(NONE);
            CHECK_EQ(model.IsArrowShown(), tick % 32 < 16);
        }
        // No direction ends the start sequence
        model = AtPick(disk);
        model.Tick(NONE);
        model.Tick(A);
        for (int i = 0; i < 60; ++i)
        {
            model.Tick(i % 2 ? NONE : i % 8 == 0 ? UP : i % 8 == 2 ? DOWN : i % 8 == 4 ? LEFT : RIGHT);
            CHECK(model.GetPhase() == Phase::START);
        }
        // A refusal leaves his picture and its time as they are
        model = AtTo(disk, 1);
        model.Tick(LEFT);
        Run(model, NONE, 13); // The third picture's second tick
        model.Tick(A);
        for (int tick = 0; tick < 9; ++tick)
        {
            model.Tick(NONE);
            CHECK(model.GetNigel() == (Nigel{3, tick < 8 ? 2 : 3}));
        }
        // More columns than any other test
        CHECK(LoadScreenModel(MakeRules(), disk.Slots(), 1, {26, 2}).GetGrid() == (Grid{26, 2}));
    }

    // Anything pressed, any size at any time: the cursor in view, the sounds the game's, nothing asked of
    // the slots that isn't allowed, and no save lost but by Yes on a question
    void Random()
    {
        std::mt19937 random(20270101);
        const auto pick = [&random](int n) { return static_cast<int>(random() % static_cast<unsigned>(n)); };
        int done = 0, copies = 0, deletions = 0;
        for (int run = 0; run < 300; ++run)
        {
            Disk disk;
            for (int slot = 1; slot <= SLOTS; ++slot)
            {
                disk.kinds[slot] = static_cast<Kind>(pick(run % 3 == 0 ? 2 : 3));
            }
            LoadScreenModel model(MakeRules(), disk.Slots(), 1 + pick(SLOTS), {1 + pick(17), 1 + pick(16)});
            Joypad pad;
            for (int tick = 0; tick < 2000; ++tick)
            {
                if (pick(6) == 0)
                {
                    bool* const keys[]{&pad.up, &pad.down, &pad.left, &pad.right, &pad.a, &pad.b, &pad.c, &pad.start};
                    bool& key = *keys[pick(pick(3) ? 4 : 8)];
                    key = !key;
                }
                if (pick(100) == 0)
                {
                    model.SetGrid({1 + pick(17), 1 + pick(16)});
                    CheckInView(model);
                }
                if (model.GetPhase() == Phase::BAR && model.GetAction() == Action::START && pick(4))
                {
                    pad.a = pad.c = pad.start = false; // Or nearly all would start at once
                }
                const Phase before = model.GetPhase();
                const int arrow = model.GetArrow();
                const int cursor = model.GetCursor();
                const std::optional<int> source = model.GetSource();
                const Kind kind = disk.At(cursor);
                const Sounds sounds = model.Tick(pad);
                CheckInView(model);
                CHECK(sounds.size() <= 1 || sounds == (Sounds{CHOOSE, REFUSE}));
                CHECK(std::abs(model.GetScrollRows()) < 1);
                CHECK(model.GetSource().has_value() == (model.GetPhase() == Phase::TO || (model.GetPhase() == Phase::ASK && model.GetAction() == Action::COPY)));
                CHECK(model.GetNigel() || model.GetPhase() != Phase::ASK);
                for (const auto& [from, to] : disk.copied)
                {
                    CHECK(before == Phase::ASK && arrow == 0 && source == from && to == cursor && from != to && kind != Kind::UNREADABLE);
                    ++copies;
                }
                for (const int slot : disk.removed)
                {
                    CHECK(before == Phase::ASK && arrow == 0 && slot == cursor && !source && kind != Kind::EMPTY);
                    ++deletions;
                }
                for (const int slot : disk.started)
                {
                    CHECK(before == Phase::PICK && slot == cursor && kind != Kind::UNREADABLE);
                }
                disk.copied.clear();
                disk.removed.clear();
                disk.started.clear();
            }
            done += model.GetPhase() == Phase::DONE;
        }
        CHECK(done > 50 && copies > 20 && deletions > 20);
        std::printf("random: %d of 300 started, %d copies, %d deletions\n", done, copies, deletions);
    }
}

int main()
{
    FadeIn();
    HeldFromTheTitle();
    Bar();
    ArrowBlink();
    FirstTicks();
    PickStart();
    PickCopyAndDelete();
    NextEmptySlot();
    To();
    CopyOverASave();
    Delete();
    TwoByTwo();
    Opening();
    ShortLastRow();
    EverySlot();
    LookAhead();
    Scroll();
    Repeat();
    HeldScroll();
    TwoDirections();
    HeldIntoAState();
    ButtonsWhileHeld();
    Dim();
    NigelWalks();
    StartSequence();
    StartSkipped();
    Resize();
    AheadAfterJump();
    OtherRules();
    Review();
    Random();
    std::printf("load_screen_model_test: %d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
