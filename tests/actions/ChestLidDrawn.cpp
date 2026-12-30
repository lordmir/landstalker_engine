// chest_lid_drawn_test: a chest's lid as the engine DRAWS it, frame by frame, as the action button
// opens it (tests/SessionDraw.h: a RoomView rendered headless, given the session's sprites by
// main.cpp's glue, and read back), in each archive given (the user's: not run by ctest). Each kind
// of chest: an item, gold, the empty chest, and an item with the bag full at the full count (which
// closes again), in the first room with a chest and a tile animation (else the first with a chest).
//
// The game (playeractions.asm): _chestOpenAnim, _chEmpty and _chestCloseAnim write AnimationFrame,
// then _chestAnimStep sets AC_FRAME_DIRTY, calls LoadSprites and UpdateAnimTiles, then Sleep(4)
// (:1018-1027); _chOpenAnim does the same for the opened frame, then FlushDMACopyQueue's VBlank,
// before SetUpTextDisplay closes the box (:952-957). So each lid frame shows from the frame it is
// set: step_wait + 1 frames each step, the last open frame through the text, the opened frame from
// the flush's frame on (the box still up), or after the full bag's text the two closing frames; and
// the room's tile animations step once at each lid step (two steps may write the same frame),
// besides each whole frame's :47.
//
// Checked, with the lid values the archive's (entities/player_actions.yaml's chest_lid): every
// frame the chest shows, in the frame and flip its pose has (the drawing never lags it); the
// sequence of frames above; and the tile animations' frames each tick.
#include "Check.h"

#include "ActionSequence.h"
#include "AssetSource.h"
#include "HeadlessText.h"
#include "NewGame.h"
#include "RoomSession.h"
#include "SessionDraw.h"
#include "SpriteGraphics.h"
#include "TileAnimator.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
    struct Frame
    {
        std::size_t posed = 0;     // The chest entity's pose frame
        bool shown = false;        // Drawn (SessionDraw::Look)...
        bool drawn_posed = false;  // ...in the frame and flip of its pose
        int drawn = -1;            // The sheet frame drawn
        bool text_up = false;
        bool whole = false;        // The frame whole (not stopped mid-frame: :47's UpdateAnimTiles ran)
        std::vector<int> tiles;    // The room's tile animations' frames after it (the session's)
    };

    // A chest opened: the press and the frames after it, the room's tile animations as it loaded
    // and how many whole frames ran before the press
    struct Opened
    {
        std::vector<Frame> frames;
        TileAnimator tiles;
        int whole_before = 0;
    };

    struct ChestRoom
    {
        uint16_t room = 0;
        std::size_t entity = 0;
        bool animated = false;
    };

    // The first room with a chest and a tile animation, else the first with a chest
    std::optional<ChestRoom> FindChestRoom(const AssetSource& assets)
    {
        std::optional<ChestRoom> first;
        for (std::size_t r = 0; r < assets.GetRoomCount(); ++r)
        {
            RoomGraphics room;
            try
            {
                room = assets.GetRoom(static_cast<uint16_t>(r));
            }
            catch (const std::exception&)
            {
                continue;
            }
            for (std::size_t e = 0; e < room.entities.size(); ++e)
            {
                if (!room.entities[e].chest_index)
                {
                    continue;
                }
                const ChestRoom found{static_cast<uint16_t>(r), e, !room.animations.empty()};
                if (found.animated)
                {
                    return found;
                }
                if (!first)
                {
                    first = found;
                }
                break;
            }
        }
        return first;
    }

    // The press and every frame after it until the frame is whole again, then a few more
    Opened Open(const std::shared_ptr<const AssetSource>& assets, const ChestRoom& where, uint8_t contents, bool full,
                            const std::string& name)
    {
        RoomEntities::Data data;
        data.types = std::shared_ptr<const EntityTypes>(assets, &assets->GetEntityTypes());
        data.rules = std::shared_ptr<const EntitySpawnRules>(assets, &assets->GetEntitySpawnRules());
        data.behaviours = assets->GetBehaviours();
        data.status_bar = assets->GetStatusBarPalette();
        data.actions = std::shared_ptr<const ActionRules>(assets, &assets->GetActionRules());
        auto sheets = std::make_shared<std::map<uint8_t, std::shared_ptr<const SpriteSheet>>>();
        data.sheets = [assets, sheets](uint8_t id) -> std::shared_ptr<const SpriteSheet> {
            auto& sheet = (*sheets)[id];
            if (!sheet)
            {
                sheet = std::make_shared<const SpriteSheet>(assets->GetSprite(id));
            }
            return sheet;
        };
        data.scripts = assets->GetScripts();
        RoomGraphics room = assets->GetRoom(where.room);
        room.entities.at(where.entity).chest_found = contents;
        const EntityPosition c = room.entities.at(where.entity).position;
        struct Side
        {
            int dx, dy;
            Facing facing;
        };
        // (Behind the chest first, so the player doesn't cover it)
        for (const Side& side : {Side{0, -1, Facing::SOUTH_WEST}, Side{-1, 0, Facing::SOUTH_EAST}, Side{0, 1, Facing::NORTH_EAST},
                                 Side{1, 0, Facing::NORTH_WEST}})
        {
            auto state = MakeNewGame(*assets);
            state->original_room = where.room;
            if (full)
            {
                state->inventory.SetQuantity(contents, assets->GetActionRules().chest.full_count);
            }
            RoomSession session([assets](uint16_t index) { return assets->GetRoom(index); }, assets->GetPhysicsRules(),
                                assets->GetInputPlaybackRules(), assets->GetRoomMusic(), data, state);
            HeadlessText text(3);
            TestMusicClock clock(2);
            session.SetTextHost(&text);
            session.SetMusicClock(&clock);
            session.Enter(room, EntityPosition{c.x + side.dx, c.y + side.dy, c.sub_x, c.sub_y, c.z, side.facing});
            const auto& entities = session.GetEntities().GetEntities();
            std::optional<std::size_t> chest;
            for (std::size_t i = 0; i < entities.size(); ++i)
            {
                if (entities[i].sprite == assets->GetActionRules().chest.graphic && session.GetBodies()[i + 1].gold == contents)
                {
                    chest = i;
                }
            }
            if (!chest)
            {
                continue;
            }
            SessionDraw draw(*assets, state.get());
            draw.Enter(session);
            Opened opened;
            opened.tiles.Reset(*session.GetRoom());
            const auto tick = [&](const Joypad& pad) {
                session.OnTick(pad);
                draw.ApplyEvents(session);
                draw.Show(session);
            };
            tick({});
            opened.whole_before = session.IsMidFrame() ? 0 : 1;
            Joypad press;
            press.a = true;
            tick(press);
            if (!session.GetEvents().action_started)
            {
                continue;
            }
            std::vector<Frame>& frames = opened.frames;
            const auto capture = [&]() {
                Frame f;
                f.posed = entities[*chest].pose.frame;
                const SessionDraw::Seen seen = draw.Look(session, static_cast<int>(*chest) + 1);
                f.shown = seen.shown;
                f.drawn_posed = seen.posed;
                f.drawn = seen.frame;
                f.text_up = text.opened > text.closed;
                f.whole = !session.IsMidFrame();
                f.tiles = session.GetTileFrames();
                frames.push_back(f);
            };
            capture();
            for (int k = 0; k < 400 && session.IsMidFrame(); ++k)
            {
                tick({});
                capture();
            }
            for (int k = 0; k < 3; ++k)
            {
                tick({});
                capture();
            }
            return opened;
        }
        CHECK_MSG(false, name + ": the chest in room " + std::to_string(where.room) + " couldn't be opened from any side");
        return {};
    }

    void Run(const std::string& archive)
    {
        const auto assets = OpenAssetSource(archive);
        const ActionRules& rules = assets->GetActionRules();
        const auto found = FindChestRoom(*assets);
        CHECK_MSG(found.has_value(), archive + ": no room with a chest");
        if (!found)
        {
            return;
        }
        CHECK_MSG(found->animated, archive + ": no room with a chest and a tile animation (room " + std::to_string(found->room) +
                                   "'s tiles checked still)");
        // The lid's frames as sheet frames (the chest's animation 0)
        const SpriteSheet chest_sheet = assets->GetSprite(static_cast<uint8_t>(rules.chest.graphic));
        const auto sheet_frame = [&chest_sheet](std::size_t lid) {
            const auto frame = ChooseSheetFrame(chest_sheet, SpritePose{0, lid, false});
            return frame ? static_cast<int>(frame->index) : -2;
        };
        const std::size_t step = rules.chest_lid.step_wait + 1u; // Sleep(n): n + 1 VBlanks
        // A full bag needs an item that holds full_count: the first that does
        const auto item = [&]() -> uint8_t {
            auto state = MakeNewGame(*assets);
            for (uint8_t i = 0; i < rules.chest.gold_first; ++i)
            {
                if (state->inventory.MaxQuantity(i) >= rules.chest.full_count)
                {
                    return i;
                }
            }
            return 0;
        }();
        struct Kind
        {
            const char* what;
            uint8_t contents;
            bool full;
        };
        for (const Kind& kind : {Kind{"item", 0x10, false}, Kind{"gold", static_cast<uint8_t>(rules.chest.gold_first + 1), false},
                                 Kind{"empty", rules.chest.empty, false}, Kind{"bag full", item, true}})
        {
            const std::string name = archive + " " + kind.what;
            const Opened opened = Open(assets, *found, kind.contents, kind.full, name);
            const std::vector<Frame>& frames = opened.frames;
            if (frames.empty())
            {
                continue;
            }
            const bool empty = kind.contents == rules.chest.empty;
            // The lid steps, each an UpdateAnimTiles (by the frame captured: 0 the press's), from
            // the game's timing, whatever frames the archive's lid steps write (two steps may write
            // the same one): the first two from the press, step_wait + 1 apart (_chestOpenAnim,
            // _chEmpty); an opened chest's on the last frame its text is up (_chOpenAnim, before
            // SetUpTextDisplay closes the box); a full bag's two closing steps once its box has
            // closed (the text done, then the box's TEXT_CLOSE_FRAMES: _chestCloseAnim), step_wait
            // + 1 apart
            std::vector<std::size_t> steps{0, step};
            if (!empty)
            {
                std::optional<std::size_t> text_from;
                std::optional<std::size_t> text_to;
                for (std::size_t k = 0; k < frames.size(); ++k)
                {
                    if (frames[k].text_up && !text_to)
                    {
                        text_from = text_from.value_or(k);
                    }
                    else if (text_from && !text_to)
                    {
                        text_to = k; // The first frame after the text
                    }
                }
                CHECK_MSG(text_to.has_value(), name + ": the chest's text shown and closed");
                if (text_to && kind.full)
                {
                    steps.push_back(*text_to + ActionSequence::TEXT_CLOSE_FRAMES);
                    steps.push_back(*text_to + ActionSequence::TEXT_CLOSE_FRAMES + step);
                }
                else if (text_to)
                {
                    steps.push_back(*text_to - 1);
                }
            }
            // The lid moves only at those steps
            for (std::size_t k = 1; k < frames.size(); ++k)
            {
                CHECK_MSG(frames[k].posed == frames[k - 1].posed || std::find(steps.begin(), steps.end(), k) != steps.end(),
                          name + ": the lid moves on frame " + std::to_string(k) + ", no lid step's");
            }
            // The game's UpdateAnimTiles: one each whole frame (:47), one each lid step
            TileAnimator tiles = opened.tiles;
            for (int k = 0; k < opened.whole_before; ++k)
            {
                tiles.OnTick();
            }
            std::vector<int> drawn;
            for (std::size_t k = 0; k < frames.size(); ++k)
            {
                const Frame& f = frames[k];
                CHECK_MSG(f.shown, name + ": the chest drawn on frame " + std::to_string(k));
                CHECK_MSG(f.drawn_posed, name + ": frame " + std::to_string(k) + " draws sheet frame " + std::to_string(f.drawn) +
                          ", its pose lid frame " + std::to_string(f.posed) + " (sheet frame " + std::to_string(sheet_frame(f.posed)) +
                          ")");
                if (f.whole)
                {
                    tiles.OnTick();
                }
                for (const std::size_t at : steps)
                {
                    if (at == k)
                    {
                        tiles.OnTick();
                    }
                }
                CHECK_MSG(f.tiles == tiles.GetFrames(), name + ": frame " + std::to_string(k) + "'s tile animations as the game's "
                          "(UpdateAnimTiles at each lid step and each whole frame)");
                drawn.push_back(f.drawn);
            }
            // The frames drawn, each run once: "frame x count"
            std::string runs;
            for (std::size_t k = 0; k < drawn.size();)
            {
                std::size_t n = 1;
                while (k + n < drawn.size() && drawn[k + n] == drawn[k] && frames[k + n].text_up == frames[k].text_up)
                {
                    ++n;
                }
                runs += " " + std::to_string(drawn[k]) + (frames[k].text_up ? "t" : "") + "x" + std::to_string(n);
                k += n;
            }
            std::printf("%s: room %u, drawn (t: the textbox up):%s\n", name.c_str(), found->room, runs.c_str());
            const auto first = empty ? rules.chest_lid.empty : rules.chest_lid.open;
            // The two steps, a frame set each step_wait + 1 frames from the press
            CHECK_MSG(drawn.size() > 2 * step, name + ": long enough");
            for (std::size_t k = 0; k < 2 * step && k < drawn.size(); ++k)
            {
                CHECK_MSG(drawn[k] == sheet_frame(first[k / step]), name + ": step frame " + std::to_string(k) + " draws " +
                          std::to_string(drawn[k]) + ", the game lid frame " + std::to_string(first[k / step]));
            }
            // Then the second until the text (and, opened, the opened frame from the flush's frame,
            // the box still up)
            std::size_t k = 2 * step;
            while (k < drawn.size() && drawn[k] == sheet_frame(first[1]))
            {
                ++k;
            }
            if (empty)
            {
                CHECK_MSG(k == drawn.size(), name + ": the empty lid stays");
                continue;
            }
            if (kind.full)
            {
                // The text done and the box closed, the two closing frames, each step_wait + 1
                CHECK_MSG(k > 0 && !frames[k - 1].text_up, name + ": the lid open through the full bag's text");
                for (std::size_t j = 0; j < 2 * step; ++j)
                {
                    CHECK_MSG(k + j < drawn.size() && drawn[k + j] == sheet_frame(rules.chest_lid.close[j / step]),
                              name + ": closing frame " + std::to_string(j));
                }
                for (std::size_t j = k + 2 * step; j < drawn.size(); ++j)
                {
                    CHECK_MSG(drawn[j] == sheet_frame(rules.chest_lid.close[1]), name + ": closed after");
                }
                continue;
            }
            CHECK_MSG(k < drawn.size() && drawn[k] == sheet_frame(rules.chest_lid.opened) && frames[k].text_up,
                      name + ": the opened frame drawn first with the box still up");
            for (std::size_t j = k; j < drawn.size(); ++j)
            {
                CHECK_MSG(drawn[j] == sheet_frame(rules.chest_lid.opened), name + ": opened after");
            }
        }
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::printf("usage: chest_lid_drawn_test ARCHIVE.zip...\n");
        return 2;
    }
    for (int i = 1; i < argc; ++i)
    {
        const int failed = check::failed;
        try
        {
            Run(argv[i]);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, std::string(argv[i]) + ": " + e.what());
        }
        std::printf("%s: %s\n", argv[i], check::failed == failed ? "passed" : "FAILED");
    }
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
