// scratch_flag_rooms_test: no room's scratch flags are carried into the next room the debug keys
// browse to (Page Up and Down: RoomSession::EnterMode::DEBUG), in each archive given, through
// RoomSession. The archives are the user's, given as arguments: not run by ctest.
//
// The game clears the scratch flag byte (flags 8 to 15, FLAGBYTE_SCRATCH: per room, not the story's,
// flags.inc:81-98) as every room loads (LoadRoom_0: clr.b (g_Flags+FLAGBYTE_SCRATCH).l,
// mapload.asm:161, before InitSprites at :171), in every release, its own debug room loaders too:
// the controller-2 next-room warp (debugcheats.asm:55-79, bsr.w LoadRoom_0 at :78) and the debug
// menu's map and flag warps (debugmenu.asm:277, :375). So no script of a newly loaded room ever
// sees a scratch flag the room left set. The engine's browse once kept them all (no load
// bookkeeping at all): room 22's large concrete block (Behaviour213: WaitForFlagSet 8,
// MoveDownUntilCollision, ...) sank at once when room 21's switch (flag 8) had been pressed just
// before Page Down, as did any entity whose script starts by waiting on a scratch flag (some 100
// rooms).
//
// It checks, in each archive:
// - room 21's switch pressed (flag 8 set), then Page Down to room 22: flag 8 is clear and the block
//   in slot 2 stays at z 64 with its script waiting on its first command; and room 22's switch
//   pressed, then Page Up to room 21: its bridge blocks (slots 6 and 10, Behaviour098:
//   WaitForFlagSet 8, ShowWhenCollisionClear, ...) stay hidden;
// - every room, browsed to with the whole scratch byte set: the byte is clear once it loads, the
//   story's bookkeeping isn't done (no visited flag set), and its entities' scripts and bodies run
//   exactly as when the game enters it (GAME: GameRules::OnRoomLoad) with the same byte set, frame
//   by frame for TICKS frames. It counts the rooms where some entity's script starts by waiting on
//   a scratch flag (WaitForFlagSet or WaitForFlagClear): those the carried flags changed.
// And, through the same sessions, that a chest is what it holds as the game set it up
// (GoldOrChestContents), not its room's own list: CheckForLifestock's scan (the item use's
// LifeStockNearby) finds Room712's chest holding Room711's Thunder Sword (3, its original's), not
// the 63 its own list gives.
#include "Check.h"

#include "AssetSource.h"
#include "NewGame.h"
#include "RoomSession.h"

#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace
{
    constexpr int TICKS = 8;

    RoomEntities::Data EntityData(const std::shared_ptr<const AssetSource>& assets)
    {
        // The entities as the engine spawns them (main's LoadEntityData), without the player's sheet
        RoomEntities::Data data;
        data.types = std::shared_ptr<const EntityTypes>(assets, &assets->GetEntityTypes());
        data.rules = std::shared_ptr<const EntitySpawnRules>(assets, &assets->GetEntitySpawnRules());
        data.behaviours = assets->GetBehaviours();
        data.status_bar = assets->GetStatusBarPalette();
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
        data.log = [](const std::string&) {};
        return data;
    }

    RoomSession MakeSession(const std::shared_ptr<const AssetSource>& assets, const RoomEntities::Data& data,
                            std::shared_ptr<GameState> state)
    {
        const auto loader = [assets](uint16_t index) { return assets->GetRoom(index); };
        return RoomSession(loader, assets->GetPhysicsRules(), assets->GetInputPlaybackRules(), assets->GetRoomMusic(), data, std::move(state),
                           assets->GetRoomTransitions());
    }

    EntityPosition Position(int cx, int cy, int z)
    {
        return {cx >> 4, cy >> 4, cx & 15, cy & 15, z, Facing::NORTH_EAST};
    }

    // Ticks until the flag is set, at most limit; whether it was
    bool TickUntilSet(RoomSession& session, const GameState& state, uint16_t flag, int limit)
    {
        for (int i = 0; i < limit && !state.flags.IsSet(flag); ++i)
        {
            session.OnTick({});
        }
        return state.flags.IsSet(flag);
    }

    // Room 21's switch (slot 5, Behaviour118) pressed, then Page Down to room 22; room 22's switch
    // (slot 1, Behaviour211) pressed, then Page Up to room 21. The positions are the scenarios'
    // (S-WC1, S-SF1): dropped onto the switches.
    void CheckRooms21And22(const std::shared_ptr<const AssetSource>& assets, const RoomEntities::Data& data, const std::string& name)
    {
        constexpr uint16_t FLAG = 8;
        {
            auto state = MakeNewGame(*assets);
            RoomSession session = MakeSession(assets, data, state);
            session.Enter(assets->GetRoom(21), Position(392, 504, 40));
            CHECK_MSG(TickUntilSet(session, *state, FLAG, 60), name + ": room 21's switch sets flag 8");
            session.Enter(assets->GetRoom(22), RoomSession::EnterMode::DEBUG);
            CHECK_MSG(!state->flags.IsSet(FLAG), name + ": Page Down to room 22 clears flag 8");
            const BehaviourState first = session.GetBehaviours().GetEntities().at(1).state;
            int sank_at = -1;
            for (int frame = 0; frame < 120 && sank_at < 0; ++frame)
            {
                session.OnTick({});
                const SpriteBody& block = session.GetBodies().at(2);
                if (block.box.z != 64 || session.GetBehaviours().GetEntities().at(1).state.ptr != first.ptr || state->flags.IsSet(FLAG))
                {
                    sank_at = frame;
                }
            }
            CHECK_MSG(sank_at < 0, name + ": room 22's block (slot 2) stays up, waiting on flag 8: moved on frame " +
                                       std::to_string(sank_at));
        }
        {
            auto state = MakeNewGame(*assets);
            RoomSession session = MakeSession(assets, data, state);
            session.Enter(assets->GetRoom(22), Position(696, 456, 100));
            CHECK_MSG(TickUntilSet(session, *state, FLAG, 60), name + ": room 22's switch sets flag 8");
            session.Enter(assets->GetRoom(21), RoomSession::EnterMode::DEBUG);
            CHECK_MSG(!state->flags.IsSet(FLAG), name + ": Page Up to room 21 clears flag 8");
            int shown_at = -1;
            for (int frame = 0; frame < 60 && shown_at < 0; ++frame)
            {
                session.OnTick({});
                for (const std::size_t slot : {6u, 10u})
                {
                    if (!(session.GetBodies().at(slot).state_flags & SpriteBody::SF_HIDDEN))
                    {
                        shown_at = frame;
                    }
                }
            }
            CHECK_MSG(shown_at < 0, name + ": room 21's bridge blocks (slots 6 and 10) stay hidden: shown on frame " +
                                        std::to_string(shown_at));
        }
    }

    // What a frame leaves of the room's entities: their scripts and bodies
    struct Frame
    {
        std::vector<uint32_t> ptr;
        std::vector<int> cmd, param, stopped, cx, cy, z, state_flags;
        bool operator==(const Frame&) const = default;
    };

    Frame Capture(const RoomSession& session)
    {
        Frame f;
        for (const EntityBehaviours::Entity& entity : session.GetBehaviours().GetEntities())
        {
            f.ptr.push_back(entity.state.ptr);
            f.cmd.push_back(entity.state.cmd);
            f.param.push_back(entity.state.param);
            f.stopped.push_back(static_cast<int>(entity.state.stopped));
        }
        const SpriteList& bodies = session.GetBodies();
        for (std::size_t i = 1; i < bodies.size(); ++i)
        {
            f.cx.push_back(bodies[i].cell_x);
            f.cy.push_back(bodies[i].cell_y);
            f.z.push_back(bodies[i].box.z);
            f.state_flags.push_back(bodies[i].state_flags);
        }
        return f;
    }

    // Whether some entity's script, as the room loads, starts by waiting on a scratch flag
    bool WaitsOnScratchFlag(const RoomSession& session, const BehaviourData& behaviours, uint16_t scratch_byte)
    {
        const BehaviourProgram& program = behaviours.program;
        for (const EntityBehaviours::Entity& entity : session.GetBehaviours().GetEntities())
        {
            const auto at = program.Locate(entity.state.ptr);
            const BehaviourProgram::Command* command = program.GetCommand(program.GetByte(entity.state.ptr));
            if (!at || at->offset != 0 || !command || (command->name != "WaitForFlagSet" && command->name != "WaitForFlagClear"))
            {
                continue;
            }
            const std::vector<uint16_t> flags = program.GetScriptFlags(at->script);
            if (!flags.empty() && flags.front() / 8u == scratch_byte)
            {
                return true;
            }
        }
        return false;
    }

    // Every room browsed to with the scratch byte full, against the game's entry with it full
    void CheckEveryRoom(const std::shared_ptr<const AssetSource>& assets, const RoomEntities::Data& data, const std::string& name)
    {
        int rooms = 0, unreadable = 0, waiting = 0, differ = 0;
        std::string differing;
        const auto behaviours = assets->GetBehaviours();
        for (std::size_t index = 0; index < assets->GetRoomCount(); ++index)
        {
            const uint16_t room = static_cast<uint16_t>(index);
            std::vector<Frame> runs[2];
            std::string error;
            bool waits = false;
            for (const RoomSession::EnterMode mode : {RoomSession::EnterMode::GAME, RoomSession::EnterMode::DEBUG})
            {
                auto state = MakeNewGame(*assets);
                const uint16_t scratch = state->rules->scratch_flag_byte;
                state->flags.SetByte(scratch, 0xFF);
                RoomSession session = MakeSession(assets, data, state);
                std::vector<Frame>& run = runs[mode == RoomSession::EnterMode::DEBUG];
                try
                {
                    RoomGraphics graphics = assets->GetRoom(room);
                    const std::optional<uint16_t> visit = graphics.info.visit_flag;
                    session.Enter(std::move(graphics), mode);
                    if (mode == RoomSession::EnterMode::DEBUG)
                    {
                        CHECK_MSG(state->flags.Byte(scratch) == 0,
                                  name + ": room " + std::to_string(room) + " browsed to: the scratch flags clear");
                        CHECK_MSG(!visit || !state->rooms_visited.IsSet(*visit),
                                  name + ": room " + std::to_string(room) + " browsed to: not marked visited");
                    }
                    else if (behaviours)
                    {
                        waits = WaitsOnScratchFlag(session, *behaviours, scratch);
                    }
                    run.push_back(Capture(session));
                    for (int tick = 0; tick < TICKS; ++tick)
                    {
                        session.OnTick({});
                        run.push_back(Capture(session));
                    }
                }
                catch (const std::exception& e)
                {
                    error = e.what();
                    break;
                }
            }
            if (!error.empty())
            {
                ++unreadable;
                continue;
            }
            ++rooms;
            waiting += waits;
            if (runs[0] != runs[1])
            {
                std::size_t frame = 0;
                while (frame < runs[0].size() && frame < runs[1].size() && runs[0][frame] == runs[1][frame])
                {
                    ++frame;
                }
                ++differ;
                differing += " " + std::to_string(room);
                CHECK_MSG(false, name + ": room " + std::to_string(room) + " browsed to runs as the game enters it: differs " +
                                     (frame == 0 ? std::string("as it loads") : "after tick " + std::to_string(frame)));
            }
        }
        CHECK_MSG(rooms > 0 && waiting > 0, name + ": rooms whose scripts wait on a scratch flag first");
        std::printf("  %d rooms (%d not loaded), %d with a script starting on a scratch flag; %d browsed differently%s%s\n", rooms,
                    unreadable, waiting, differ, differ ? ":" : "", differing.c_str());
    }
}

namespace
{
    void CheckChestHeld(const std::shared_ptr<const AssetSource>& assets, const RoomEntities::Data& data, const std::string& name)
    {
        auto state = MakeNewGame(*assets);
        RoomSession session = MakeSession(assets, data, state);
        session.Enter(assets->GetRoom(712), RoomSession::EnterMode::DEBUG);
        items::ItemWorld& world = session.GetItemWorld();
        CHECK_MSG(world.LifeStockNearby(3, 15) && !world.LifeStockNearby(63, 15),
                  name + ": Room712's chest holds its original's Thunder Sword, not its own list's 63");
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
            const auto assets = OpenAssetSource(argv[i]);
            const RoomEntities::Data data = EntityData(assets);
            CheckRooms21And22(assets, data, argv[i]);
            CheckEveryRoom(assets, data, argv[i]);
            CheckChestHeld(assets, data, argv[i]);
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
