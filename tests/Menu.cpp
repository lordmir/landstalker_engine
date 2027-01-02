// menu_tests: the inventory menu's logic (InventoryModel) on hand-made tables, frame by frame as the
// game runs it (inventorymenu.asm, textprompts.asm's RunUseEquipPrompt, itemmenu.asm, equipmenu.asm):
// the fades, the prompt, the grids' moves, repeats, choices and sounds; and the menu's place in the
// game's frame (RoomSession): the room's fades round it, the frame it opened on finished with no
// buttons, the buttons held as it closed ignored until let go. Needs no ROM or archive.
#include "Check.h"
#include "PlaybackFixture.h"
#include "InventoryModel.h"
#include "RoomSession.h"
#include "SoundIds.h"

#include <algorithm>
#include <cstdio>
#include <map>

namespace
{
    using Phase = InventoryModel::Phase;
    constexpr int FADE = InventoryModel::FADE_FRAMES;

    // The Use screen's items 0-9; the Equip screen's rows, each with its "nothing" cell first, then
    // items 20-23, 30-33, 40-43, 50-53
    InventoryModel::Tables MakeTables()
    {
        InventoryModel::Tables tables;
        for (uint16_t id = 0; id < 10; ++id)
        {
            tables.use_order.push_back(id);
        }
        for (int row = 0; row < InventoryModel::EQUIP_ROWS; ++row)
        {
            tables.equip_layout[static_cast<std::size_t>(row * 5)] = static_cast<uint8_t>(InventoryModel::EQUIP_NOTHING | row);
            for (int col = 1; col < 5; ++col)
            {
                tables.equip_layout[static_cast<std::size_t>(row * 5 + col)] = static_cast<uint8_t>(20 + row * 10 + col - 1);
            }
        }
        return tables;
    }

    // Items 0-9 but 4 (never carried), 3 used up; the gear carried: 20, 21, 30 and 31 (21 equipped)
    MenuState MakeState(std::map<uint16_t, int>* stock = nullptr)
    {
        static std::map<uint16_t, int> defaults{{0, 1}, {1, 2}, {2, 1}, {3, 0}, {5, 1}, {6, 1}, {7, 1}, {8, 1}, {9, 1},
                                                {20, 1}, {21, 1}, {30, 1}, {31, 1}};
        std::map<uint16_t, int>* items = stock ? stock : &defaults;
        MenuState state;
        state.quantity = [items](uint16_t id) {
            const auto found = items->find(id);
            return found != items->end() ? found->second : MenuState::NEVER_CARRIED;
        };
        state.equipped = {uint16_t{21}, std::nullopt, std::nullopt, std::nullopt};
        return state;
    }

    const Joypad NONE{};
    const Joypad A{.a = true}, B{.b = true}, C{.c = true}, START{.start = true};
    const Joypad UP{.up = true}, DOWN{.down = true}, LEFT{.left = true}, RIGHT{.right = true};

    // A frame with the pad: its sound (one at most here), or 0
    int Step(InventoryModel& menu, const Joypad& pad)
    {
        const std::vector<int> sounds = menu.Tick(pad);
        CHECK(sounds.size() <= 1);
        return sounds.empty() ? 0 : sounds.front();
    }

    // Tick n frames with the pad, returning the sounds
    std::vector<int> Run(InventoryModel& menu, const Joypad& pad, int frames)
    {
        std::vector<int> sounds;
        for (int i = 0; i < frames; ++i)
        {
            for (const int sound : menu.Tick(pad))
            {
                sounds.push_back(sound);
            }
        }
        return sounds;
    }

    // A press, then let go long enough for any move to end and the d-pad to be seen let go (the
    // game reads it only between moves): its sound
    int Tap(InventoryModel& menu, const Joypad& pad)
    {
        const int sound = Step(menu, pad);
        Run(menu, NONE, 16);
        return sound;
    }

    // Open it and fade in, up to the prompt
    void OpenToPrompt(InventoryModel& menu, const MenuState& state)
    {
        menu.Open(state);
        CHECK(menu.GetPhase() == Phase::OPENING && menu.GetDarkness() == InventoryModel::BLACK);
        for (int i = 0; i < FADE; ++i)
        {
            // A button pressed while it fades in is read by nothing
            CHECK_EQ(Step(menu, A), 0);
            CHECK_EQ(menu.GetDarkness(), std::max(6 - i / 3, 0));
        }
        CHECK(menu.GetPhase() == Phase::PROMPT && menu.GetDarkness() == 0);
        // The prompt's first frame reads nothing (its VBlank wait, _uepWait, comes before each read)
        CHECK_EQ(Step(menu, RIGHT), 0);
        CHECK(!menu.IsEquipScreen() && menu.IsPromptShown() && menu.IsPromptArrowShown());
    }

    // From the prompt (Use pointed at) into the Use grid, its buttons let go
    void EnterUse(InventoryModel& menu)
    {
        Run(menu, NONE, 1);
        CHECK_EQ(Step(menu, C), SoundIds::SND_MENU_OPEN);
        CHECK(menu.InGrid() && !menu.IsEquipScreen());
        Run(menu, NONE, 2); // WaitMenuButtonsRelease: let go, then a frame
    }

    void CheckFadesAndPrompt()
    {
        InventoryModel menu(MakeTables());
        menu.SetUseGrid(2, 4);
        OpenToPrompt(menu, MakeState());
        // The items carried, in order: not 4
        CHECK_EQ(menu.GetUseItems().size(), std::size_t{9});
        CHECK_EQ(menu.GetUseItems()[4].id, 5);
        CHECK_EQ(menu.GetUseItems()[3].quantity, 0);
        // A held since the fade in isn't a press; nor is Start, ever
        CHECK(Run(menu, A, 5).empty() && menu.GetPhase() == Phase::PROMPT && !menu.InGrid());
        CHECK(Run(menu, START, 5).empty() && menu.GetPhase() == Phase::PROMPT);
        // The arrow blinks 16 frames in 32
        int shown = 0;
        for (int i = 0; i < 32; ++i)
        {
            shown += menu.IsPromptArrowShown();
            Run(menu, NONE, 1);
        }
        CHECK_EQ(shown, 16);
        // Right previews the Equip screen, taking a frame; Left goes back
        Run(menu, RIGHT, 1);
        CHECK(menu.IsEquipScreen() && menu.IsPromptArrowShown());
        Run(menu, NONE, 1);
        Run(menu, LEFT, 1);
        CHECK(!menu.IsEquipScreen());
        Run(menu, NONE, 1);
        // B closes it, silently, fading out, the arrow (showing until then) hidden (_uepCancel)
        CHECK(menu.IsPromptArrowShown());
        CHECK_EQ(Step(menu, B), 0);
        CHECK(menu.GetPhase() == Phase::CLOSING);
        CHECK_EQ(menu.GetDarkness(), 1);
        for (int i = 1; i < FADE; ++i)
        {
            CHECK(!menu.IsPromptArrowShown() && !menu.AreScrollArrowsShown());
            CHECK(menu.IsOpen() && !menu.TakeResult());
            CHECK_EQ(Step(menu, A), 0);
            CHECK_EQ(menu.GetDarkness(), std::min(i / 3 + 1, InventoryModel::BLACK));
        }
        CHECK(!menu.IsOpen());
        const auto result = menu.TakeResult();
        CHECK(result && !result->used_item && result->equipped == MakeState().equipped);
        CHECK(!menu.TakeResult());
        CHECK_EQ(Step(menu, B), 0);
    }

    void CheckUseGrid()
    {
        InventoryModel menu(MakeTables());
        menu.SetUseGrid(2, 2); // Fewer than 4 rows: the cursor moves, the list scrolling to show it
        OpenToPrompt(menu, MakeState());
        Run(menu, NONE, 1);
        // A held as the grid comes up: nothing until all are let go, then a frame
        CHECK_EQ(Step(menu, A), SoundIds::SND_MENU_OPEN);
        CHECK(Run(menu, A, 10).empty() && menu.GetPhase() == Phase::GRID);
        // A let go (the d-pad isn't waited for): seen, and looked at again a frame later, when the
        // d-pad is read. Down held: moves at once, then after 15 frames, then as each 8-frame slide
        // ends. The first move's sound is at once; the others scroll the list, sounding once its
        // first sub-row has shown, two frames on.
        CHECK(Run(menu, DOWN, 1).empty() && menu.GetSelected() == 0);
        std::vector<int> moved, sounded;
        for (int i = 0; i < 40; ++i)
        {
            const int before = menu.GetSelected();
            const int sound = Step(menu, DOWN);
            if (menu.GetSelected() != before)
            {
                moved.push_back(i);
            }
            if (sound)
            {
                CHECK_EQ(sound, SoundIds::SND_CURSOR_MOVE);
                sounded.push_back(i);
            }
        }
        CHECK(moved == (std::vector<int>{0, 15, 23, 31}));
        CHECK(sounded == (std::vector<int>{0, 17, 25, 33}));
        // Rows 0-4 (9 items, 2 columns): at the bottom row, item 8, which shows
        CHECK_EQ(menu.GetSelected(), 8);
        CHECK_EQ(menu.GetFirstRow(), 3);
        Run(menu, NONE, 10);
        // Right from 8: nothing at 9's cell (no item), so no move
        CHECK(Tap(menu, RIGHT) == 0 && menu.GetSelected() == 8);
        // Up, and Right: 13 frames left, 14 right, 8 up and down
        CHECK_EQ(Step(menu, UP), SoundIds::SND_CURSOR_MOVE);
        CHECK_EQ(menu.GetSelected(), 6);
        CHECK(menu.IsCursorShown() && menu.GetSlideTicks() == 7 && menu.GetSlideFrom() == 8);
        Run(menu, NONE, 16);
        CHECK_EQ(Step(menu, RIGHT), SoundIds::SND_CURSOR_MOVE);
        CHECK_EQ(menu.GetSelected(), 7);
        CHECK(Run(menu, NONE, 13).empty());
        Run(menu, NONE, 1);
        CHECK_EQ(Step(menu, LEFT), SoundIds::SND_CURSOR_MOVE);
        CHECK(Run(menu, RIGHT, 12).empty() && menu.GetSelected() == 6);
        Run(menu, NONE, 16);
        // To item 3, used up: A buzzes each frame it's held
        Tap(menu, UP);
        Tap(menu, UP);
        Tap(menu, RIGHT);
        CHECK_EQ(menu.GetSelected(), 3);
        // (each a frame after its press, after the cursor's redraw: ItemMenuSelect)
        for (int i = 0; i < 3; ++i)
        {
            CHECK_EQ(Step(menu, A), i ? SoundIds::SND_ERROR_BUZZ : 0);
        }
        CHECK_EQ(Step(menu, NONE), SoundIds::SND_ERROR_BUZZ);
        CHECK(menu.GetPhase() == Phase::GRID);
        // Its buzz and a move pressed on the frame it sounds: both, in order
        CHECK_EQ(Step(menu, A), 0);
        CHECK(menu.Tick(LEFT) == (std::vector<int>{SoundIds::SND_ERROR_BUZZ, SoundIds::SND_CURSOR_MOVE}));
        CHECK_EQ(menu.GetSelected(), 2);
        Run(menu, NONE, 16);
        Tap(menu, RIGHT);
        CHECK_EQ(menu.GetSelected(), 3);
        // To item 1, then C uses it: its message, then (once answered and let go) the menu closes
        Run(menu, NONE, 1);
        Tap(menu, UP);
        CHECK_EQ(menu.GetSelected(), 1);
        // Its sound and message after the cursor's redraw and the textbox's clearing (three frames),
        // the prompt gone from the second, no input read meanwhile
        CHECK(Run(menu, C, 1).empty() && menu.GetPhase() == Phase::GRID && menu.IsPromptShown());
        CHECK(Run(menu, B, 2).empty() && menu.GetPhase() == Phase::GRID);
        CHECK(!menu.IsPromptShown() && !menu.IsPromptArrowShown() && menu.IsCursorShown());
        CHECK(Run(menu, NONE, 1) == std::vector<int>{SoundIds::SND_CURSOR_SELECT});
        CHECK(menu.GetPhase() == Phase::MESSAGE && menu.GetUsedItem() == uint16_t{1});
        CHECK(Run(menu, NONE, 50).empty() && menu.GetPhase() == Phase::MESSAGE);
        menu.FinishMessage();
        Run(menu, A, 3);
        CHECK(menu.GetPhase() == Phase::MESSAGE);
        // Let go: the item's extra text (ItemMenuSelect's MenuText), then its handler (UseItem), the
        // menu shown for each until its owner says it's done; then the close
        Run(menu, NONE, 2);
        CHECK(menu.GetPhase() == Phase::EXTRA_TEXT);
        CHECK(Run(menu, NONE, 20).empty() && menu.GetPhase() == Phase::EXTRA_TEXT);
        menu.FinishUse(true);
        CHECK(menu.GetPhase() == Phase::EXTRA_TEXT);
        menu.FinishExtraText(false);
        CHECK(menu.GetPhase() == Phase::USE);
        CHECK(Run(menu, NONE, 20).empty() && menu.GetPhase() == Phase::USE);
        menu.FinishUse(true);
        CHECK(menu.GetPhase() == Phase::CLOSING);
        Run(menu, NONE, FADE);
        const auto result = menu.TakeResult();
        CHECK(result && result->used_item == uint16_t{1} && result->item_used && result->post_use);
        // The B-skip: B or Start held as the extra text is answered closes it with no UseItem
        {
            InventoryModel skip(MakeTables());
            OpenToPrompt(skip, MakeState());
            EnterUse(skip);
            for (int i = 0; i < 40 && skip.GetPhase() != Phase::MESSAGE; ++i)
            {
                Run(skip, i == 20 ? C : NONE, 1);
            }
            CHECK(skip.GetPhase() == Phase::MESSAGE);
            skip.FinishMessage();
            Run(skip, NONE, 2);
            CHECK(skip.GetPhase() == Phase::EXTRA_TEXT);
            skip.FinishExtraText(true);
            CHECK(skip.GetPhase() == Phase::CLOSING);
            Run(skip, NONE, FADE);
            const auto skipped = skip.TakeResult();
            CHECK(skipped && skipped->used_item && !skipped->item_used && !skipped->post_use);
        }

        // The cursor stays where it was for the next visit
        OpenToPrompt(menu, MakeState());
        EnterUse(menu);
        CHECK_EQ(menu.GetSelected(), 1);
        // B or Start held closes it
        CHECK_EQ(Step(menu, START), 0);
        CHECK(menu.GetPhase() == Phase::CLOSING);
        Run(menu, NONE, FADE);
        CHECK(!menu.IsOpen());
        // With fewer items, it's kept to them
        std::map<uint16_t, int> few{{0, 1}};
        OpenToPrompt(menu, MakeState(&few));
        CHECK_EQ(menu.GetSelected(), 0);
        EnterUse(menu);
        CHECK(Run(menu, DOWN, 1).empty() && Run(menu, RIGHT, 1).empty());
        // None at all: A does nothing but buzz
        std::map<uint16_t, int> none;
        Step(menu, B);
        Run(menu, NONE, FADE);
        OpenToPrompt(menu, MakeState(&none));
        EnterUse(menu);
        CHECK(Run(menu, A, 1).empty());
        CHECK(Run(menu, NONE, 1) == std::vector<int>{SoundIds::SND_ERROR_BUZZ});
    }

    void CheckScroll()
    {
        InventoryModel menu(MakeTables());
        menu.SetUseGrid(1, 4); // As the game's 4 rows: the list scrolls as the cursor would reach the bottom row
        OpenToPrompt(menu, MakeState());
        EnterUse(menu);
        Tap(menu, DOWN);
        Tap(menu, DOWN);
        CHECK(menu.GetSelected() == 2 && menu.GetFirstRow() == 0);
        // To row 3, the bottom: the list scrolls a row instead, 4 sub-rows of 2 frames each, its
        // sound once the first sub-row has shown (_imScrollDown)
        CHECK(Run(menu, DOWN, 1).empty());
        CHECK(menu.GetSelected() == 3 && menu.GetFirstRow() == 1);
        CHECK_EQ(menu.GetSlideTicks(), 0);
        CHECK_EQ(menu.GetScrollSubRows(), 3);
        CHECK(menu.IsCursorShown());
        CHECK(Run(menu, DOWN, 1).empty());
        CHECK(Run(menu, DOWN, 1) == std::vector<int>{SoundIds::SND_CURSOR_MOVE});
        CHECK(Run(menu, DOWN, 4).empty());
        CHECK_EQ(menu.GetScrollSubRows(), 0);
        CHECK(Run(menu, DOWN, 1).empty()); // Held: it repeats 15 frames from the press
        // Down held through: on to the end, the last rows shown without scrolling past them
        for (int i = 0; i < 100; ++i)
        {
            Step(menu, DOWN);
        }
        CHECK(menu.GetSelected() == 8 && menu.GetFirstRow() == 5);
        // Up: the cursor moves up the window until it would reach its top row
        Run(menu, NONE, 10);
        Tap(menu, UP);
        CHECK(menu.GetSelected() == 7 && menu.GetFirstRow() == 5);
        // Up from the window's third row: the cursor moves; from its second, the list scrolls, as
        // the game's 4 rows (_imUp: up from rows 0-1 scrolls)
        Step(menu, UP);
        CHECK(menu.GetSelected() == 6 && menu.GetFirstRow() == 5 && menu.GetSlideTicks() == 7);
        Run(menu, NONE, 16);
        Step(menu, UP);
        CHECK(menu.GetSelected() == 5 && menu.GetFirstRow() == 4 && menu.GetScrollSubRows() == -3);
    }

    // The Use screen's scroll arrows are the grid's sprites: none on the prompt or as the grid comes
    // up, then blinking 32 frames in 64 from the grid's first frame, and as last drawn once it's done
    void CheckScrollArrows()
    {
        InventoryModel menu(MakeTables());
        menu.SetUseGrid(1, 4);
        menu.Open(MakeState());
        for (int i = 0; i < FADE + 64; ++i)
        {
            CHECK(!menu.AreScrollArrowsShown());
            Step(menu, NONE);
        }
        CHECK_EQ(Step(menu, C), SoundIds::SND_MENU_OPEN);
        CHECK(!menu.AreScrollArrowsShown());
        Run(menu, C, 5); // Held: waiting for it to be let go
        Run(menu, NONE, 1);
        CHECK(!menu.AreScrollArrowsShown());
        int shown = 0;
        for (int i = 0; i < 64; ++i)
        {
            Step(menu, NONE);
            shown += menu.AreScrollArrowsShown();
        }
        CHECK_EQ(shown, 32);
        while (!menu.AreScrollArrowsShown())
        {
            Step(menu, NONE);
        }
        Step(menu, B);
        for (int i = 0; i < 40; ++i)
        {
            CHECK(menu.AreScrollArrowsShown());
            Step(menu, NONE);
        }
    }

    void CheckEquipGrid()
    {
        InventoryModel menu(MakeTables());
        OpenToPrompt(menu, MakeState());
        Run(menu, NONE, 1);
        Run(menu, RIGHT, 1);
        Run(menu, NONE, 1);
        CHECK_EQ(Step(menu, A), SoundIds::SND_MENU_OPEN);
        CHECK(menu.InGrid() && menu.IsEquipScreen());
        // The cells of items never carried aren't available; "nothing" always is
        CHECK(menu.IsEquipCellAvailable(0) && menu.IsEquipCellAvailable(1) && menu.IsEquipCellAvailable(2));
        CHECK(!menu.IsEquipCellAvailable(3) && menu.IsEquipCellAvailable(5) && !menu.IsEquipCellAvailable(8));
        CHECK(menu.GetEquippedColumn(0) == 2 && menu.GetEquippedColumn(1) == 0);
        Run(menu, NONE, 3); // EquipMenuRefresh, then the buttons let go
        // Right held: a move, then one every 14 frames (8 sliding, 6 from the slide's end)
        std::vector<int> moved;
        for (int i = 0; i < 60; ++i)
        {
            const int before = menu.GetEquipCursor();
            const int sound = Step(menu, RIGHT);
            if (menu.GetEquipCursor() != before)
            {
                CHECK_EQ(sound, SoundIds::SND_CURSOR_MOVE);
                moved.push_back(i);
            }
        }
        CHECK(moved == (std::vector<int>{0, 14, 28, 42}));
        CHECK_EQ(menu.GetEquipCursor(), 4);
        // At the edge, no move and no sound
        CHECK(Run(menu, RIGHT, 20).empty());
        // Item 23 never carried: refused, silently
        Run(menu, NONE, 1);
        CHECK(Run(menu, A, 1).empty());
        CHECK_EQ(menu.GetEquippedColumn(0), 2);
        Run(menu, NONE, 3);
        // Down, then left to 30, chosen
        Tap(menu, DOWN);
        CHECK_EQ(menu.GetEquipCursor(), 9);
        for (int i = 0; i < 3; ++i)
        {
            CHECK_EQ(Tap(menu, LEFT), SoundIds::SND_CURSOR_MOVE);
        }
        CHECK_EQ(menu.GetEquipCursor(), 6);
        CHECK(Run(menu, C, 1) == std::vector<int>{SoundIds::SND_CURSOR_SELECT});
        CHECK_EQ(menu.GetEquippedColumn(1), 1);
        // Held: refreshed, then waiting for it to be let go
        CHECK(Run(menu, C, 5).empty());
        Run(menu, NONE, 2);
        // The sword's "nothing": up and left
        Tap(menu, UP);
        Tap(menu, LEFT);
        CHECK_EQ(menu.GetEquipCursor(), 0);
        CHECK(Run(menu, A, 1) == std::vector<int>{SoundIds::SND_CURSOR_SELECT});
        // B on the frame the buttons are looked at again is still waited out (WaitMenuButtonsRelease)
        CHECK(Run(menu, NONE, 2).empty() && Run(menu, B, 1).empty() && menu.GetPhase() == Phase::GRID);
        Run(menu, NONE, 2);
        CHECK(Run(menu, B, 1).empty() && menu.GetPhase() == Phase::CLOSING);
        Run(menu, NONE, FADE);
        const auto result = menu.TakeResult();
        CHECK(result && !result->used_item);
        CHECK(result && result->equipped == (std::array<std::optional<uint16_t>, 4>{std::nullopt, uint16_t{30}, std::nullopt, std::nullopt}));
        // Next time, on the cell it was left on, the prompt on Use
        OpenToPrompt(menu, MakeState());
        CHECK(!menu.IsEquipScreen() && menu.GetEquipCursor() == 0);
    }

    void CheckDiagonal()
    {
        InventoryModel menu(MakeTables());
        OpenToPrompt(menu, MakeState());
        Run(menu, NONE, 1);
        Run(menu, RIGHT, 1);
        Run(menu, NONE, 1);
        Step(menu, A);
        Run(menu, NONE, 3);
        // Down held, then Right as well: Right counts, being pressed last
        Run(menu, DOWN, 1);
        Run(menu, DOWN, 7);
        CHECK_EQ(menu.GetEquipCursor(), 5);
        Run(menu, Joypad{.down = true, .right = true}, 1);
        CHECK_EQ(menu.GetEquipCursor(), 6);
        // Both at once: up and down first, as the game's order
        Run(menu, NONE, 10);
        Run(menu, Joypad{.down = true, .left = true}, 1);
        CHECK_EQ(menu.GetEquipCursor(), 11);
    }

    // The session's side, in a flat room
    RoomGraphics MakeRoom()
    {
        RoomGraphics room;
        room.info.index = room.info.original = 1;
        room.map.heightmap_width = room.map.heightmap_height = 9;
        room.map.heightmap.assign(81, 8);
        return room;
    }

    PhysicsRules MakePhysics()
    {
        // The US release's (its entities/physics.yaml), a fixture of this test
        PhysicsRules physics;
        physics.player_size = 8;
        physics.player_height = 31;
        physics.fall_steps = {1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8};
        physics.flat_top_sprite = 28;
        return physics;
    }

    bool Played(const RoomSession& session, int sound)
    {
        const auto& sounds = session.GetEvents().sounds;
        return std::find(sounds.begin(), sounds.end(), sound) != sounds.end();
    }

    void CheckSession()
    {
        RoomSession session([](uint16_t) { return MakeRoom(); }, MakePhysics(), MakeInputPlayback(), RoomMusic{});
        session.Enter(MakeRoom(), EntityPosition{16, 16});
        session.OnTick(NONE);
        CHECK(session.CanOpenMenu() && !session.InMenu());
        // Start: the menu's sound, the room fading out from this frame
        session.OnTick(START);
        CHECK(session.GetEvents().menu_requested && Played(session, SoundIds::SND_MENU_OPEN));
        CHECK(session.IsBusy() && !session.InMenu() && !session.CanOpenMenu());
        CHECK_EQ(session.GetDarkness(), 1);
        for (int i = 1; i < RoomSession::FADE_FRAMES; ++i)
        {
            CHECK(!session.InMenu());
            session.OnTick(START);
            CHECK(!session.GetEvents().menu_requested);
            CHECK_EQ(session.GetDarkness(), std::min(i / 3 + 1, 7));
        }
        // The menu's: as long as it's open
        const uint16_t frames = session.GetFrameCounter();
        for (int i = 0; i < 100; ++i)
        {
            CHECK(session.InMenu());
            session.OnTick(NONE);
            CHECK_EQ(session.GetDarkness(), 7);
        }
        CHECK_EQ(static_cast<uint16_t>(session.GetFrameCounter() - frames), 100);
        // Closed with B and Start held: the room loads again in black, then fades in, then the frame
        // the menu opened on goes on, with no buttons; those held stay ignored until let go
        const Joypad held{.b = true, .start = true};
        session.CloseMenu();
        session.OnTick(held);
        CHECK(!session.InMenu() && session.IsBusy());
        CHECK_EQ(session.GetReloadFrames(), 19);
        for (int i = 0; i < 19; ++i)
        {
            session.OnTick(held);
            CHECK_EQ(session.GetDarkness(), 7);
            CHECK(!session.InMenu() && session.IsBusy() && session.IsScreenBlanked());
        }
        for (int i = 0; i < RoomSession::FADE_FRAMES; ++i)
        {
            session.OnTick(held);
            CHECK_EQ(session.GetDarkness(), std::max(6 - i / 3, 0));
        }
        // LoadMagicSwordGfx: a frame with no sword (FlushDMACopyQueue)
        CHECK(session.IsBusy());
        session.OnTick(held);
        CHECK_EQ(session.GetDarkness(), 0);
        CHECK(!session.IsBusy());
        for (int i = 0; i < 30; ++i)
        {
            session.OnTick(held);
            CHECK(!session.GetPlayer().GetState().jumped && !session.GetEvents().menu_requested);
        }
        // Let go and pressed again: a jump, and the menu
        session.OnTick(NONE);
        session.OnTick(B);
        CHECK(session.GetPlayer().GetState().jumped);
        // As the game, the menu opens in the air too
        session.OnTick(START);
        CHECK(session.GetEvents().menu_requested);
        // As main runs it: the menu's last tick closes it, the session's tick with no buttons (the
        // joypad was the menu's); B held through that, and through the fade in, still doesn't jump
        RoomSession again([](uint16_t) { return MakeRoom(); }, MakePhysics(), MakeInputPlayback(), RoomMusic{});
        again.Enter(MakeRoom(), EntityPosition{16, 16});
        again.OnTick(NONE);
        again.OnTick(START);
        for (int i = 0; i < RoomSession::FADE_FRAMES + 50; ++i)
        {
            again.OnTick(NONE);
        }
        CHECK(again.InMenu());
        again.CloseMenu();
        again.OnTick(NONE);
        CHECK(!again.InMenu());
        for (int i = 0; i < again.GetReloadFrames() + RoomSession::FADE_FRAMES + 30; ++i)
        {
            again.OnTick(B);
            CHECK(!again.GetPlayer().GetState().jumped);
        }
        CHECK(!again.IsBusy());
        again.OnTick(NONE);
        again.OnTick(B);
        CHECK(again.GetPlayer().GetState().jumped);
        // An effect played between the fade in's last tick and the rest of the frame that opened the
        // menu (main plays the effect previews between ticks) leaves that rest to run after it, with
        // no buttons: B pressed then doesn't jump
        for (const bool effect : {false, true})
        {
            RoomSession later([](uint16_t) { return MakeRoom(); }, MakePhysics(), MakeInputPlayback(), RoomMusic{});
            later.Enter(MakeRoom(), EntityPosition{16, 16});
            later.OnTick(NONE);
            later.OnTick(START);
            while (!later.InMenu())
            {
                later.OnTick(NONE);
            }
            later.CloseMenu();
            later.OnTick(NONE);
            while (later.IsBusy())
            {
                later.OnTick(NONE);
            }
            if (effect)
            {
                later.PlayEffect(VisualEffect::Id::WHITE, 8);
                CHECK(later.IsBusy());
                while (later.IsBusy())
                {
                    later.OnTick(NONE);
                }
            }
            later.OnTick(B);
            CHECK_MSG(!later.GetPlayer().GetState().jumped, effect ? "the menu's frame goes on after an effect" : "the menu's frame goes on");
            later.OnTick(NONE);
            later.OnTick(B);
            CHECK(later.GetPlayer().GetState().jumped);
        }
        // CloseMenu outside the menu does nothing
        RoomSession idle([](uint16_t) { return MakeRoom(); }, MakePhysics(), MakeInputPlayback(), RoomMusic{});
        idle.Enter(MakeRoom(), EntityPosition{16, 16});
        idle.CloseMenu();
        idle.OnTick(START);
        CHECK(idle.GetEvents().menu_requested);
    }
}

int main()
{
    CheckFadesAndPrompt();
    CheckUseGrid();
    CheckScroll();
    CheckScrollArrows();
    CheckEquipGrid();
    CheckDiagonal();
    CheckSession();
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
