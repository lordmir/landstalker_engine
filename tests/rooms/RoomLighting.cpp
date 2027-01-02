// room_lighting_test: the rooms the Lantern lights (LightableRooms: the Labyrinth's dark ones), in each
// archive given, through RoomSession. The archives are the user's, given as arguments: not run by ctest.
//
// Every room load sets the room's palette (SetRoomPal, mapload.asm:663): a lit room's (CheckIfRoomIsLit:
// its flag set) LabrynthLitPal, any other's its own. It checks, in each archive:
// - each of the rooms entered with its flag clear, with every other one's set (its own colours), and with
//   its flag set (the lit ones), in the game's own load and in a debug one (Page Up and Down); with no
//   state, its own;
// - the Lantern used in the menu (items/use/): the flag set at once, the room's colours its own until the
//   menu closes, whose LoadRoom shows the lit ones, said (palette_changed) on that frame alone; used again,
//   and in a room it doesn't light, nothing; its flag cleared there, the room's own again;
// - through the stairs from a lit room to an unlit one of the same palette (Room391 to Room397), its own
//   colours. (The game skips the copy, g_CurPalIdx being the same, and leaves it lit: see
//   RoomSession::ApplyRoomLighting);
// - a fall into a lit room (Room367 to Room368): lit as it loads;
// - with own colours (engine only) in Room368's palette file and the lit one: the same, lit with both,
//   the lit one's over the room's.
#include "Check.h"

#include "ArchiveOverlay.h"
#include "AssetSource.h"
#include "NewGame.h"
#include "RoomSession.h"
#include "items/ItemUseRunner.h"
#include "items/MenuWorld.h"
#include "state/GameRules.h"

#include <array>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using Colours = PaletteLine;
    constexpr uint8_t LANTERN = 26;

    struct Game
    {
        std::shared_ptr<const AssetSource> assets;
        RoomEntities::Data data;
        std::string name;

        Game(const std::shared_ptr<const AssetSource>& assets_, std::string name_) : assets(assets_), name(std::move(name_))
        {
            // The entities as the engine spawns them (main's LoadEntityData), without the player's sheet
            data.types = std::shared_ptr<const EntityTypes>(assets, &assets->GetEntityTypes());
            data.rules = std::shared_ptr<const EntitySpawnRules>(assets, &assets->GetEntitySpawnRules());
            data.behaviours = assets->GetBehaviours();
            data.status_bar = assets->GetStatusBarPalette();
            auto sheets = std::make_shared<std::map<uint8_t, std::shared_ptr<const SpriteSheet>>>();
            data.sheets = [source = assets, sheets](uint8_t id) -> std::shared_ptr<const SpriteSheet> {
                auto& sheet = (*sheets)[id];
                if (!sheet)
                {
                    sheet = std::make_shared<const SpriteSheet>(source->GetSprite(id));
                }
                return sheet;
            };
            data.scripts = assets->GetScripts();
            data.log = [](const std::string&) {};
        }

        RoomSession Session(std::shared_ptr<GameState> state) const
        {
            return RoomSession([source = assets](uint16_t index) { return source->GetRoom(index); }, assets->GetPhysicsRules(),
                               assets->GetInputPlaybackRules(), assets->GetRoomMusic(), data, std::move(state), assets->GetRoomTransitions());
        }
    };

    EntityPosition Cell(int x, int y, int z, Facing facing) { return {x, y, 8, 8, z, facing}; }

    void CheckEveryRoom(const Game& game, const std::map<uint16_t, uint16_t>& rooms)
    {
        for (const auto& [index, flag] : rooms)
        {
            const std::string what = game.name + ": Room" + std::to_string(index);
            const RoomGraphics room = game.assets->GetRoom(index);
            CHECK_MSG(room.lit_palette && *room.lit_palette != room.palette, what + ": lit colours of its own");
            if (!room.lit_palette)
            {
                continue;
            }
            for (const RoomSession::EnterMode mode : {RoomSession::EnterMode::GAME, RoomSession::EnterMode::DEBUG})
            {
                for (const bool lit : {false, true})
                {
                    auto state = MakeNewGame(*game.assets);
                    for (const auto& [other, other_flag] : rooms)
                    {
                        state->flags.Set(other_flag, (other == index) == lit);
                    }
                    RoomSession session = game.Session(state);
                    session.Enter(game.assets->GetRoom(index), mode);
                    const Colours& expected = lit ? *room.lit_palette : room.palette;
                    CHECK_MSG(session.GetPalette() == expected && session.GetRoom()->palette == expected,
                              what + (lit ? " entered lit" : " entered unlit") + (mode == RoomSession::EnterMode::DEBUG ? " by the debug keys" : ""));
                }
            }
            RoomSession session = game.Session(nullptr);
            session.Enter(game.assets->GetRoom(index), RoomSession::EnterMode::GAME);
            CHECK_MSG(session.GetPalette() == room.palette, what + " without a state");
        }
    }

    // The Lantern used in the menu, in the room: whether it was spent or refused, by its result, and the
    // colours of every frame
    void CheckMenu(const Game& game, uint16_t index, std::optional<uint16_t> flag, bool lit_before)
    {
        const std::string what = game.name + ": the Lantern in Room" + std::to_string(index) + (lit_before ? " lit" : "");
        auto state = MakeNewGame(*game.assets);
        state->inventory.SetQuantity(LANTERN, 1);
        if (flag)
        {
            state->flags.Set(*flag, lit_before);
        }
        RoomSession session = game.Session(state);
        auto program = std::make_shared<items::ItemUseProgram>();
        program->data = std::make_shared<const Landstalker::ItemUse::ItemUseData>(game.assets->GetItemUse());
        session.SetItemUse(program);
        session.Enter(game.assets->GetRoom(index), RoomSession::EnterMode::GAME);
        const RoomGraphics own = game.assets->GetRoom(index);
        const Colours before = lit_before ? own.lit_palette.value() : own.palette;
        const Colours after = flag ? own.lit_palette.value() : own.palette;
        const bool changes = before != after;
        for (int k = 0; k < 5; ++k)
        {
            session.OnTick({});
        }
        Joypad start;
        start.start = true;
        session.OnTick(start);
        int changed_early = 0;
        const auto tick = [&] {
            session.OnTick({});
            changed_early += session.GetEvents().palette_changed || session.GetPalette() != before;
        };
        for (int k = 0; k < 60 && !session.InMenu(); ++k)
        {
            tick();
        }
        CHECK_MSG(session.InMenu(), what + ": the menu opens");
        items::ItemUseMenu use(program, LANTERN);
        std::vector<int> sounds;
        items::MenuWorld world(session.GetItemWorld(), sounds);
        for (int k = 0; k < 2000; ++k)
        {
            const auto status = use.Tick(*state, world, session.GetRandom());
            if (status == items::ItemUseMenu::Status::DONE)
            {
                break;
            }
            if (status == items::ItemUseMenu::Status::TEXT)
            {
                use.TextDone();
            }
            tick();
        }
        CHECK_MSG((use.GetResult() == items::UseResult::SUCCESS) == changes, what + ": " + use.Describe());
        CHECK_MSG(!flag || state->flags.IsSet(*flag), what + ": its flag set in the menu");
        tick();
        CHECK_MSG(changed_early == 0 && session.InMenu(), what + ": the room's colours as they were while the menu shows");
        session.CloseMenu(use.PostArmed());
        session.OnTick({});
        CHECK_MSG(!session.InMenu() && session.GetPalette() == after, what + ": the colours the menu's close loads");
        CHECK_MSG(session.GetEvents().palette_changed == changes, what + ": their change said as it closes");
        for (int k = 0; k < 60; ++k)
        {
            session.OnTick({});
            CHECK_MSG(!session.GetEvents().palette_changed && session.GetPalette() == after, what + ": and not again");
        }
    }

    // A lit room's flag cleared while the menu shows (by a script, or a mod): its own colours from the close
    void CheckPutOut(const Game& game, uint16_t index, uint16_t flag)
    {
        const std::string what = game.name + ": Room" + std::to_string(index) + " put out in the menu";
        auto state = MakeNewGame(*game.assets);
        state->flags.Set(flag);
        RoomSession session = game.Session(state);
        session.Enter(game.assets->GetRoom(index), RoomSession::EnterMode::GAME);
        const RoomGraphics own = game.assets->GetRoom(index);
        Joypad start;
        start.start = true;
        for (int k = 0; k < 60 && !session.InMenu(); ++k)
        {
            session.OnTick(k == 5 ? start : Joypad{});
        }
        CHECK_MSG(session.InMenu() && session.GetPalette() == own.lit_palette.value(), what + ": lit until then");
        state->flags.Set(flag, false);
        session.CloseMenu(false);
        session.OnTick({});
        CHECK_MSG(!session.InMenu() && session.GetPalette() == own.palette && session.GetEvents().palette_changed, what + ": its own colours");
    }

    // From one room to another, its first frame's colours there
    void CheckWay(const Game& game, uint16_t from, const EntityPosition& at, const Joypad& pad, uint16_t to, uint16_t lit_flag, bool lit)
    {
        const std::string what = game.name + ": Room" + std::to_string(from) + " to Room" + std::to_string(to);
        auto state = MakeNewGame(*game.assets);
        state->flags.Set(lit_flag);
        RoomSession session = game.Session(state);
        session.Enter(game.assets->GetRoom(from), at);
        const RoomGraphics source = game.assets->GetRoom(from), target = game.assets->GetRoom(to);
        CHECK_MSG(session.GetPalette() == (lit ? source.palette : source.lit_palette.value()), what + ": the colours it starts in");
        for (int k = 0; k < 300 && session.GetRoomIndex() != to; ++k)
        {
            session.OnTick(pad);
        }
        CHECK_MSG(session.GetRoomIndex() == to, what + ": gets there (Room" + std::to_string(session.GetRoomIndex()) + ")");
        if (session.GetRoomIndex() == to)
        {
            CHECK_MSG(session.GetPalette() == (lit ? target.lit_palette.value() : target.palette),
                      what + (lit ? ": lit as it loads" : ": its own colours as it loads"));
        }
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: %s ARCHIVE.zip...\n", argv[0]);
        return 2;
    }
    for (int i = 1; i < argc; ++i)
    {
        const int failed = check::failed;
        try
        {
            const Game game(OpenAssetSource(argv[i]), argv[i]);
            std::map<uint16_t, uint16_t> rooms;
            for (std::size_t index = 0; index < game.assets->GetRoomCount(); ++index)
            {
                try
                {
                    if (const auto flag = game.assets->GetRoom(static_cast<uint16_t>(index)).info.lantern_flag)
                    {
                        rooms.emplace(static_cast<uint16_t>(index), *flag);
                    }
                }
                catch (const std::exception&)
                {
                    // (A room no release loads)
                }
            }
            CHECK_MSG(rooms.size() == 12, game.name + ": " + std::to_string(rooms.size()) + " rooms the Lantern lights");
            CheckEveryRoom(game, rooms);
            CheckMenu(game, 368, rooms.at(368), false);
            CheckMenu(game, 368, rooms.at(368), true);
            CheckMenu(game, 387, std::nullopt, false);
            CheckPutOut(game, 368, rooms.at(368));
            Joypad south_west;
            south_west.down = south_west.left = true;
            CheckWay(game, 391, Cell(16, 29, 32, Facing::SOUTH_WEST), south_west, 397, rooms.at(391), false);
            CheckWay(game, 367, Cell(18, 34, 16, Facing::SOUTH_WEST), {}, 368, rooms.at(368), true);
            ArchiveOverlay::Changes changes;
            const ArchiveOverlay files(argv[i], {});
            for (const auto& [palette, own] : {std::pair(game.assets->GetRoom(368).info.palette, "own_colours: [\"#102030\", \"#405060\"]\n"),
                                               std::pair(std::string("LabrynthLitPal"), "own_slots: [65, 66]\nown_colours: [\"#708090\", \"#A0B0C080\"]\n")})
            {
                const auto text = files.ReadRequired("graphics/palettes/" + palette + ".yaml");
                changes["graphics/palettes/" + palette + ".yaml"] = std::string(text.begin(), text.end()) + "\n" + own;
            }
            const Game coloured(ArchiveOverlay::Open(argv[i], changes), std::string(argv[i]) + " with own colours");
            OwnColours both;
            both.Set(64, Rgba(0x10, 0x20, 0x30));
            both.Set(65, Rgba(0x70, 0x80, 0x90));
            both.Set(66, Rgba(0xA0, 0xB0, 0xC0, 0x80));
            CHECK_MSG(coloured.assets->GetRoom(368).lit_palette.value().own == both && coloured.assets->GetRoom(368).palette.own != both, coloured.name);
            CheckEveryRoom(coloured, {{368, rooms.at(368)}});
            CheckMenu(coloured, 368, rooms.at(368), false);
            CheckPutOut(coloured, 368, rooms.at(368));
            CheckWay(coloured, 367, Cell(18, 34, 16, Facing::SOUTH_WEST), {}, 368, rooms.at(368), true);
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
