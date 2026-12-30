// room_action_rooms_test: the room actions as the engine's room loads run them (RoomSession:
// ResetEntities, between the spawn and the flag tables), against the release's own DoCustomRoomActions
// run by the 68000 oracle (RoomActionOracle.h) on the same inputs: every byte of work RAM the ROM
// writes is what the session's run wrote (the records, the flags, the playback word:
// RoomActionRam.h), and the session asks for a pose exactly where the ROM's SetSpriteRotationAnimFlags
// sets one.
//
// Each room that an entry is keyed on (by room, and by original room with that original), every
// big-tree room and Tibor's rooms (808-815) is entered through a RoomSession built as main builds
// it (the archive's entities, behaviours, sheets and room actions), as the game loads it (GAME), as
// Page Up and Down browse to it (DEBUG) and as a flag toggle reloads it (DEBUG_RELOAD); with the
// new game's flags, all clear, all set and random ones; after a room playing the tree warp's track
// and after one playing another; with the player at the room's start and at the cells the chain's
// compares name (the oracle's hints, and their neighbours). What the session read (its inputs, the
// records as InitialiseSprites left them, the flags, the player, the playback word: RoomSession::
// GetRoomActionLoad) is the oracle's state. Every entry must run somewhere, and every room
// must load.
//
//   room_action_rooms_test [--quick] [--seed N] ARCHIVE --rom ROM [ARCHIVE --rom ROM...]
//
// --seed gives the random states another seed (default 0x5EED; decimal or 0x hex), to try new ones.
// The archives and ROMs are the user's, given as arguments: not run by ctest. Exits 0 when every
// check passes.

#include "ArchiveOverlay.h"
#include "RoomActionRam.h"
#include "conditions/m68k/Generators.h"

#include "AssetSource.h"
#include "EngineWorld.h"
#include "EntityPlacement.h"
#include "NewGame.h"
#include "RoomMusic.h"
#include "RoomSession.h"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

using namespace cond_oracle;
namespace ro = room_action_oracle;
namespace rr = room_action_ram;

namespace
{
    int g_failures = 0;
    int g_checks = 0;

    void Expect(bool ok, const std::string& what)
    {
        ++g_checks;
        if (!ok)
        {
            ++g_failures;
            std::cout << "FAIL " << what << "\n";
        }
    }

    constexpr int SLOTS = 15;
    // Tibor's rooms: the tree warp's hostiles (customroomactions2.asm)
    constexpr uint16_t TIBOR_FIRST = 808, TIBOR_LAST = 815;

    RoomEntities::Data EntityData(const std::shared_ptr<const AssetSource>& assets)
    {
        // As main's LoadEntityData builds it, without the player's sheet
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
        data.log = [](const std::string&) {};
        data.room_actions = std::shared_ptr<const RoomAct::RoomActionList>(assets, &assets->GetRoomActions());
        return data;
    }

    // The game's RAM as the session's load had it when the chain ran
    RamState StateOf(const RoomSession::RoomActionLoad& load)
    {
        RamState s;
        const int count = static_cast<int>(load.spawned.size());
        if (count < SLOTS)
        {
            s.SetEntityCount(count);
        }
        s.ram.SetU16(ro::address::CURRENT_ROOM, load.inputs.room);
        s.ram.SetU16(ro::address::ORIGINAL_ROOM, load.inputs.original_room);
        s.ram.SetU8(ro::address::BGM, load.inputs.music);
        s.ram.SetU8(ro::address::CONTROLLER1_STATE, load.inputs.ports.state[0]);
        s.ram.SetU8(ro::address::CONTROLLER2_STATE, load.inputs.ports.state[1]);
        Body p = s.Player();
        p.SetU8(field::X, static_cast<uint8_t>(body_fields::X(load.player)));
        p.SetU8(field::Y, static_cast<uint8_t>(body_fields::Y(load.player)));
        p.SetU8(field::SUB_X, static_cast<uint8_t>(body_fields::SubX(load.player)));
        p.SetU8(field::SUB_Y, static_cast<uint8_t>(body_fields::SubY(load.player)));
        p.SetU16(field::Z, static_cast<uint16_t>(body_fields::Z(load.player)));
        p.SetU8(field::ROTATION_AND_SIZE, load.player.facing);
        return s;
    }

    class Checker
    {
    public:
        Checker(const std::shared_ptr<const AssetSource>& assets_, const ro::Oracle& oracle_, std::string name_, bool quick_, uint64_t seed)
            : assets(assets_), oracle(oracle_), name(std::move(name_)), quick(quick_), data(EntityData(assets_)), rng(seed)
        {
        }

        void Run()
        {
            const RoomAct::RoomActionList& list = assets->GetRoomActions();
            // The rooms, each with the original rooms to load it with
            std::map<uint16_t, std::set<uint16_t>> rooms;
            for (const RoomAct::Entry& e : list.entries)
            {
                if (e.key == RoomAct::Entry::Key::ROOM)
                {
                    rooms[e.room].insert(e.room);
                }
                else if (e.key == RoomAct::Entry::Key::ORIGINAL_ROOM)
                {
                    rooms[e.room].insert(e.room);
                    // Its story variants, loaded from it (RoomTransitions)
                    for (uint16_t r = 0; r < assets->GetRoomCount(); ++r)
                    {
                        if (r != e.room && Room(r) && Variants(e.room).count(r))
                        {
                            rooms[r].insert(e.room);
                        }
                    }
                }
            }
            for (uint16_t r = 0; r < assets->GetRoomCount(); ++r)
            {
                if (Room(r) && Room(r)->info.has_warp_tree)
                {
                    rooms[r].insert(r);
                }
            }
            for (uint16_t r = TIBOR_FIRST; r <= TIBOR_LAST && r < assets->GetRoomCount(); ++r)
            {
                rooms[r].insert(r);
            }
            FindMusicRooms();
            Expect(other_room.has_value(), name + ": a room plays a track");
            for (const auto& [room, originals] : rooms)
            {
                if (!Room(room))
                {
                    Expect(false, name + ": room " + std::to_string(room) + " can't be read");
                    continue;
                }
                for (const uint16_t original : originals)
                {
                    CheckRoom(room, original);
                }
            }
            for (std::size_t k = 0; k < list.entries.size(); ++k)
            {
                Expect(entries_run.count(k) > 0, name + ": " + list.entries[k].where + " never ran");
            }
            std::cout << name << ": " << rooms.size() << " rooms, " << loads << " loads, " << differing << " differing, "
                      << entries_run.size() << " of " << list.entries.size() << " entries run, " << flag_writes << " flag writes, "
                      << posed << " poses set, " << hidden << " entities hidden, " << retyped << " retyped\n";
            Expect(differing == 0, name + ": " + std::to_string(differing) + " of " + std::to_string(loads) +
                                       " loads differ from the code, the first: " + first);
        }

    private:
        std::shared_ptr<const AssetSource> assets;
        const ro::Oracle& oracle;
        std::string name;
        bool quick;
        RoomEntities::Data data;
        Rng rng;
        std::map<uint16_t, std::optional<RoomGraphics>> cache;
        std::map<uint16_t, std::set<uint16_t>> variants;
        std::optional<RoomGraphics> tree_warp_room, other_room;
        std::set<std::size_t> entries_run;
        uint64_t loads = 0, differing = 0, flag_writes = 0, posed = 0, hidden = 0, retyped = 0;
        std::string first;

        const RoomGraphics* Room(uint16_t index)
        {
            auto found = cache.find(index);
            if (found == cache.end())
            {
                std::optional<RoomGraphics> room;
                try
                {
                    room = assets->GetRoom(index);
                }
                catch (const std::exception&)
                {
                }
                found = cache.emplace(index, std::move(room)).first;
            }
            return found->second ? &*found->second : nullptr;
        }

        // The story's variants of a room (the rooms its transitions lead to)
        const std::set<uint16_t>& Variants(uint16_t room)
        {
            auto found = variants.find(room);
            if (found != variants.end())
            {
                return found->second;
            }
            std::set<uint16_t> to;
            for (const RoomTransition& t : assets->GetRoomTransitions())
            {
                if (t.room == room)
                {
                    to.insert(t.variant);
                }
            }
            return variants.emplace(room, std::move(to)).first->second;
        }

        // A room whose track (RoomInfo::music) isn't the tree warp's, with every flag clear; and the
        // same room playing the tree warp's track (no room does: the warp's script starts it)
        void FindMusicRooms()
        {
            const RoomMusic& music = assets->GetRoomMusic();
            const FlagSet clear(assets->GetGameStateRules().flags);
            for (uint16_t r = 0; r < assets->GetRoomCount() && !other_room; ++r)
            {
                const RoomGraphics* room = Room(r);
                const auto track = room ? SelectRoomMusicTrack(music, room->info.music, clear) : std::nullopt;
                if (track && *track != music.tree_warp_track)
                {
                    other_room = *room;
                    tree_warp_room = *room;
                    tree_warp_room->info.music = music.tree_warp_track;
                }
            }
        }

        std::shared_ptr<GameState> FlagsState(int kind)
        {
            auto state = MakeNewGame(*assets);
            if (kind == 0)
            {
                return state;
            }
            for (std::size_t b = 0; b < state->flags.ByteCount(); ++b)
            {
                state->flags.SetByte(b, kind == 1 ? 0 : kind == 2 ? 0xFF : static_cast<uint8_t>(rng.Next()));
            }
            return state;
        }

        void CheckRoom(uint16_t room, uint16_t original)
        {
            const RoomGraphics& graphics = *Room(room);
            // The player's cells: the room's start, then the cells the chain compares with
            std::vector<std::optional<EntityPosition>> starts{std::nullopt};
            std::set<std::pair<int, int>> cells;
            const int states = quick ? 3 : 6;
            for (int kind = 0; kind < 3 + states; ++kind)
            {
                for (const bool tree_music : {true, false})
                {
                    for (const RoomSession::EnterMode mode :
                         {RoomSession::EnterMode::GAME, RoomSession::EnterMode::DEBUG, RoomSession::EnterMode::DEBUG_RELOAD})
                    {
                        for (std::size_t i = 0; i < starts.size(); ++i)
                        {
                            const auto hints = Load(graphics, room, original, kind, tree_music, mode, starts[i]);
                            for (const Hint& h : hints)
                            {
                                // Player_X and Player_Y compares: that cell and its neighbours
                                if (h.address == ram::PLAYER_X + field::X || h.address == ram::PLAYER_X + field::Y)
                                {
                                    const bool x = h.address == ram::PLAYER_X + field::X;
                                    for (const int d : {-1, 0, 1})
                                    {
                                        const int v = static_cast<int>(h.value & 0xFF) + d;
                                        if (v >= 0 && v < 0x7F && cells.insert({x ? v : -1, x ? -1 : v}).second)
                                        {
                                            EntityPosition p = FindPlayerStart(graphics);
                                            (x ? p.x : p.y) = v;
                                            starts.push_back(p);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        std::vector<Hint> Load(const RoomGraphics& graphics, uint16_t room, uint16_t original, int kind, bool tree_music,
                               RoomSession::EnterMode mode, const std::optional<EntityPosition>& start)
        {
            auto state = FlagsState(1);
            const auto loader = [this](uint16_t index) {
                const RoomGraphics* r = Room(index);
                if (!r)
                {
                    throw std::runtime_error("room " + std::to_string(index) + " can't be read");
                }
                return *r;
            };
            RoomSession session(loader, assets->GetPhysicsRules(), assets->GetInputPlaybackRules(), assets->GetRoomMusic(), data, state, assets->GetRoomTransitions());
            // g_BGM: the room before's track, entered with every flag clear (no silence)
            const std::optional<RoomGraphics>& before = tree_music ? tree_warp_room : other_room;
            if (before)
            {
                session.Enter(*before, RoomSession::EnterMode::DEBUG_RELOAD);
            }
            const auto flags = FlagsState(kind);
            state->flags = flags->flags;
            state->original_room = original;
            if (start)
            {
                session.Enter(graphics, *start, mode);
            }
            else
            {
                session.Enter(graphics, mode);
            }
            const RoomSession::RoomActionLoad& load = session.GetRoomActionLoad();
            ++loads;
            std::string why;
            std::vector<Hint> hints;
            // What the chain reads: the room loaded, the original room the state has, the room
            // before's track (g_BGM still), no big-tree room but those the archive says, pad 2 never held
            const std::optional<RoomGraphics>& previous = tree_music ? tree_warp_room : other_room;
            if (!load.ran || !load.flags)
            {
                why = " the room actions didn't run";
            }
            else if (load.inputs.room != room || load.inputs.original_room != original ||
                     load.inputs.music != (previous ? previous->info.music : 0) || load.inputs.has_warp_tree != graphics.info.has_warp_tree ||
                     load.inputs.ports.state[0] != 0 || load.inputs.ports.state[1] != 0)
            {
                why = " the chain read room " + std::to_string(load.inputs.room) + ", original " + std::to_string(load.inputs.original_room) +
                      ", music " + m68k::Hex(load.inputs.music, 2);
            }
            else
            {
                RamState s = StateOf(load);
                rr::Apply(s, load.spawned, *state, load.playback);
                for (std::size_t b = 0; b < load.flags->ByteCount() && b < static_cast<std::size_t>(ram::FLAG_BYTES); ++b)
                {
                    s.ram.SetU8(ram::FLAGS + static_cast<uint32_t>(b), load.flags->Byte(b));
                }
                rr::Representable(s, static_cast<int>(load.spawned.size()));
                const Result r = oracle.Run(s, true);
                hints = r.hints;
                why = rr::Compare(s, r, load.after, *state, session.GetPlayer().GetPlaybackWord());
                entries_run.insert(load.report.run.begin(), load.report.run.end());
                flag_writes += load.report.flag_changes.size();
                for (std::size_t k = 0; k < load.after.size(); ++k)
                {
                    posed += load.after[k].pose_refresh;
                    retyped += load.after[k].layout_dirty;
                    hidden += load.after[k].parked == SpriteBody::Parked::XY && load.spawned[k].parked != SpriteBody::Parked::XY;
                }
            }
            if (!why.empty())
            {
                ++differing;
                if (first.empty())
                {
                    first = "room " + std::to_string(room) + " (original " + std::to_string(original) + ", flags " + std::to_string(kind) +
                            ", music " + m68k::Hex(load.inputs.music, 2) + "):" + why;
                }
            }
            return hints;
        }
    };
}

int main(int argc, char** argv)
{
    struct Input
    {
        std::filesystem::path archive;
        std::optional<std::filesystem::path> rom;
    };
    std::vector<Input> inputs;
    uint64_t seed = 0x5EED;
    bool quick = false;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--quick")
        {
            quick = true;
        }
        else if (arg == "--seed")
        {
            char* end = nullptr;
            const char* text = i + 1 < argc ? argv[i + 1] : "";
            seed = std::strtoull(text, &end, 0);
            if (end == text || *end != '\0')
            {
                std::cerr << "--seed names a number\n";
                return 2;
            }
            ++i;
        }
        else if (arg == "--rom")
        {
            if (inputs.empty() || i + 1 >= argc)
            {
                std::cerr << "--rom follows the archive it was exported from, and names a ROM\n";
                return 2;
            }
            inputs.back().rom = argv[++i];
        }
        else
        {
            inputs.push_back({arg, std::nullopt});
        }
    }
    if (inputs.empty())
    {
        std::cerr << "usage: room_action_rooms_test [--quick] [--seed N] ARCHIVE --rom ROM [ARCHIVE --rom ROM...]\n";
        return 2;
    }
    for (const Input& input : inputs)
    {
        const std::string name = input.archive.filename().string();
        if (!input.rom)
        {
            Expect(false, name + ": no --rom");
            continue;
        }
        try
        {
            const auto assets = ArchiveOverlay::Open(input.archive);
            Expect(assets->GetRoomActionsError().empty(), name + ": the room actions don't load: " + assets->GetRoomActionsError());
            if (!assets->GetRoomActionsError().empty())
            {
                continue;
            }
            const ro::Oracle oracle(LoadRom(input.rom->string()), input.rom->stem().string());
            Checker(assets, oracle, name, quick, seed).Run();
        }
        catch (const std::exception& e)
        {
            Expect(false, name + ": " + e.what());
        }
    }
    std::cout << g_checks - g_failures << "/" << g_checks << " checks passed\n";
    return g_failures == 0 ? 0 : 1;
}
