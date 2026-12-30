// room_action_oracle_test: the engine's room actions (src/rooms/RoomActions.h over a SpawnWorld), as
// the engine reads them from an archive (AssetSource: rooms/room_actions.yaml, which liblandstalker
// read from that release's code), against that release's own DoCustomRoomActions run by the 68000
// oracle (RoomActionOracle.h) on generated states: on every state, every byte of work RAM the ROM
// writes is the engine's (the sprite table's fields, the flags, the playback word: RoomActionRam.h),
// and the engine asks for a pose exactly where the ROM's SetSpriteRotationAnimFlags sets one. That
// closes the loop "liblandstalker's reader + the engine's evaluator == the ROM's code" per release.
//
// The states: for every room the ROM's guards compare g_CurrentRoom and g_OriginalRoom with (the
// hints the oracle gives, and their neighbours), every big-tree room and some others, the room's
// entities as many as the archive's room has (any number from 0 to 15 for a room it hasn't: 15, no
// end marker, the full tree-warp walk), the sprite table, the flags, the player's arrival cell and
// facing, g_BGM, the playback word and both pads random; then each compare the run made turned
// both ways (the oracle's hints), twice over. Every conditional branch the chain and its helpers
// reach must be seen taken and not taken.
//
//   room_action_oracle_test [--quick] [--seed N] ARCHIVE --rom ROM [ARCHIVE --rom ROM...]
//
// --seed gives the random states another seed (default 0x5EED; decimal or 0x hex), to try new ones.
// The archives and ROMs are the user's, given as arguments: not run by ctest. Exits 0 when every
// check passes.

#include "ArchiveOverlay.h"
#include "RoomActionRam.h"
#include "conditions/m68k/Generators.h"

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
    // A room no archive has, and an unused byte of work RAM where a state keeps its entity count
    constexpr uint16_t NO_ROOM = 0x7FFF;
    constexpr uint32_t COUNT_BYTE = 0xFFF000;

    std::shared_ptr<GameState> MakeState(const GameStateRules& rules)
    {
        return std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 9; });
    }

    // What the archive says of a room (its entity count, whether it is a big-tree room)
    struct RoomFacts
    {
        int entities = -1; // -1: no such room (a random count)
        bool has_warp_tree = false;
    };

    class Comparer
    {
    public:
        Comparer(const ro::Oracle& oracle_, const AssetSource& assets_, uint64_t seed, int random_states_)
            : oracle(oracle_), assets(assets_), list(assets_.GetRoomActions()), rules(assets_.GetEntitySpawnRules()),
              state_rules(assets_.GetGameStateRules()), rng(seed), random_states(random_states_), coverage(oracle_)
        {
        }

        void RunAll()
        {
            // The rooms: those the guards compare with (the hints of a run in no room), their
            // neighbours, the rooms the archive keys, its big-tree rooms, a few more
            std::set<uint16_t> rooms, originals;
            std::set<uint8_t> tracks;
            RamState none;
            none.ram.SetU16(ro::address::CURRENT_ROOM, 0xFFFF);
            none.ram.SetU16(ro::address::ORIGINAL_ROOM, 0xFFFF);
            const Result seed = oracle.Run(none, true);
            for (const Hint& h : seed.hints)
            {
                if (h.address == ro::address::CURRENT_ROOM && h.size == 2)
                {
                    rooms.insert(static_cast<uint16_t>(h.value));
                }
                else if (h.address == ro::address::ORIGINAL_ROOM && h.size == 2)
                {
                    originals.insert(static_cast<uint16_t>(h.value));
                }
                else if (h.address == ro::address::BGM)
                {
                    tracks.insert(static_cast<uint8_t>(h.value));
                }
            }
            Expect(!rooms.empty() && !originals.empty() && !tracks.empty(),
                   oracle.Release() + ": the guards give rooms, original rooms and a track to compare with");
            for (const RoomAct::Entry& e : list.entries)
            {
                if (e.key == RoomAct::Entry::Key::ROOM)
                {
                    rooms.insert(e.room);
                }
                else if (e.key == RoomAct::Entry::Key::ORIGINAL_ROOM)
                {
                    originals.insert(e.room);
                }
            }
            for (uint16_t r = 0; r < assets.GetRoomCount(); ++r)
            {
                if (Facts(r).has_warp_tree)
                {
                    rooms.insert(r);
                }
            }
            for (const uint16_t r : {uint16_t{808}, uint16_t{812}, uint16_t{0}, uint16_t{999}, NO_ROOM})
            {
                rooms.insert(r);
            }
            room_list.assign(rooms.begin(), rooms.end());
            original_list.assign(originals.begin(), originals.end());
            track_list.assign(tracks.begin(), tracks.end());
            for (const uint16_t room : room_list)
            {
                for (int i = 0; i < random_states; ++i)
                {
                    RamState s = RandomState(room);
                    Explore(s, 2);
                }
            }
            // The tree-warp clearing's full walk: a room the archive hasn't, of 15 entities none of
            // which ends the list, entered to a guard's track
            for (int i = 0; i < random_states; ++i)
            {
                RamState s = RandomState(NO_ROOM);
                s.ram.SetU8(COUNT_BYTE, SLOTS);
                s.ram.SetU8(ro::address::BGM, track_list[rng.Below(static_cast<uint32_t>(track_list.size()))]);
                for (int k = 0; k < SLOTS; ++k)
                {
                    Body b = s.Entity(k);
                    if (b.U8(field::X) & 0x80)
                    {
                        b.SetU8(field::X, static_cast<uint8_t>(rng.Below(0x7F)));
                    }
                }
                Explore(s, 2);
            }
        }

        uint64_t runs = 0;
        uint64_t differing = 0;
        std::string first;
        std::set<std::size_t> entries_run;
        uint64_t full_walks = 0;
        const ro::Coverage& GetCoverage() const { return coverage; }

    private:
        const ro::Oracle& oracle;
        const AssetSource& assets;
        const RoomAct::RoomActionList& list;
        const EntitySpawnRules& rules;
        GameStateRules state_rules;
        Rng rng;
        int random_states;
        ro::Coverage coverage;
        std::vector<uint16_t> room_list, original_list;
        std::vector<uint8_t> track_list;
        std::map<uint16_t, RoomFacts> facts;

        RoomFacts Facts(uint16_t room)
        {
            const auto found = facts.find(room);
            if (found != facts.end())
            {
                return found->second;
            }
            RoomFacts f;
            if (room < assets.GetRoomCount())
            {
                const RoomGraphics graphics = assets.GetRoom(room);
                f.entities = static_cast<int>(std::min<std::size_t>(graphics.entities.size(), SLOTS));
                f.has_warp_tree = graphics.info.has_warp_tree;
            }
            facts[room] = f;
            return f;
        }

        uint8_t Byte()
        {
            return static_cast<uint8_t>(rng.Next());
        }

        // The room's entity count, its end marker after them and cleared slots past it, as
        // InitialiseSprites leaves the table; the slots' state one the records can hold
        int Normalise(RamState& s)
        {
            const uint16_t room = s.ram.U16(ro::address::CURRENT_ROOM);
            RoomFacts f = Facts(room);
            int count = f.entities;
            if (count < 0)
            {
                // A room the archive hasn't: the count kept in an unused byte of the state
                count = s.ram.U8(COUNT_BYTE) % (SLOTS + 1);
            }
            for (int k = count; k < SLOTS; ++k)
            {
                const uint32_t base = RamState::SpriteBase(k + 1);
                for (uint32_t i = 0; i < ram::SPRITE_SIZE; ++i)
                {
                    s.ram.SetU8(base + i, 0);
                }
                s.Entity(k).SetStandingOnNothing();
            }
            if (count < SLOTS)
            {
                s.SetEntityCount(count);
            }
            rr::Representable(s, count);
            return count;
        }

        RamState RandomState(uint16_t room)
        {
            RamState s;
            s.ram.SetU16(ro::address::CURRENT_ROOM, room);
            const uint32_t pick = rng.Below(4);
            s.ram.SetU16(ro::address::ORIGINAL_ROOM,
                         pick == 0 || original_list.empty() ? room
                         : pick == 1                        ? original_list[rng.Below(static_cast<uint32_t>(original_list.size()))]
                                                            : static_cast<uint16_t>(pick == 2 ? room : rng.Below(1000)));
            s.ram.SetU8(COUNT_BYTE, Byte());
            s.ram.SetU8(ro::address::BGM, rng.Below(2) && !track_list.empty() ? track_list[rng.Below(static_cast<uint32_t>(track_list.size()))]
                                                                              : Byte());
            static const uint16_t playbacks[] = {0x0000, 0x00FE, 0x01FE, 0xFE00, 0x00FF};
            s.ram.SetU16(ram::CONTROLLER_PLAYBACK, rng.Below(6) < 5 ? playbacks[rng.Below(5)] : static_cast<uint16_t>(rng.Next()));
            s.ram.SetU8(ro::address::CONTROLLER1_STATE, Byte());
            s.ram.SetU8(ro::address::CONTROLLER2_STATE, rng.Below(3) == 0 ? 0xE0 : rng.Below(2) ? 0 : Byte());
            for (int b = 0; b < ram::FLAG_BYTES; ++b)
            {
                // Mostly a story's mix, sometimes all set or all clear
                const uint32_t mode = rng.Below(8);
                s.ram.SetU8(ram::FLAGS + static_cast<uint32_t>(b), mode == 0 ? 0 : mode == 1 ? 0xFF : Byte());
            }
            Body p = s.Player();
            p.SetCell(static_cast<uint8_t>(rng.Below(0x40)), static_cast<uint8_t>(rng.Below(0x40)));
            p.SetSub(static_cast<uint8_t>(rng.Below(16)), static_cast<uint8_t>(rng.Below(16)));
            p.SetU8(field::ROTATION_AND_SIZE, Byte());
            p.SetZ(static_cast<uint16_t>(rng.Below(0x200)));
            for (int k = 0; k < SLOTS; ++k)
            {
                Body b = s.Entity(k);
                const uint32_t kind = rng.Below(16);
                const uint8_t x = kind == 0 ? 0x7F : kind == 1 ? static_cast<uint8_t>(0x80 | Byte()) : static_cast<uint8_t>(rng.Below(0x7F));
                const uint8_t y = kind == 0 && rng.Below(2) ? 0x7F : Byte();
                b.SetCell(x, y);
                b.SetSub(Byte(), Byte());
                b.SetZ(static_cast<uint16_t>(rng.Next()));
                for (const uint32_t o : {field::ROTATION_AND_SIZE, field::HEIGHT, ro::offset::TILE_SOURCE, ro::offset::TILE_SOURCE + 1,
                                         field::STATE_FLAGS, ro::offset::SPRITE_GRAPHIC, field::INTERACT_FLAGS, field::COMBAT_FLAGS,
                                         field::FALL_RATE, ro::offset::BEHAV_PARAM, ro::offset::BEHAV_CMD, ro::offset::DIALOGUE,
                                         ro::offset::SPRITE_TYPE, ro::offset::RENDER_FLAGS, ro::offset::ANIM_FLAGS, ro::offset::AI_STATE,
                                         ro::offset::ANIMATION_INDEX, ro::offset::ANIMATION_INDEX + 1, ro::offset::ANIMATION_FRAME,
                                         ro::offset::ANIMATION_FRAME + 1, field::CENTRE_X, field::CENTRE_Y, field::HITBOX_X_START,
                                         field::HITBOX_X_END})
                {
                    b.SetU8(o, Byte());
                }
                // The ambush sprites, and SetSpriteRotationAnimFlags' AnimFlags 3, now and then
                if (rng.Below(8) == 0 && !rules.spawn_poses.empty())
                {
                    auto it = rules.spawn_poses.begin();
                    std::advance(it, rng.Below(static_cast<uint32_t>(rules.spawn_poses.size())));
                    b.SetU8(ro::offset::SPRITE_GRAPHIC, it->first);
                }
                if (rng.Below(8) == 0)
                {
                    b.SetU8(ro::offset::ANIM_FLAGS, 3);
                }
            }
            return s;
        }

        // Runs the ROM and the engine on s; then each hint's state, depth more times over
        void Explore(RamState s, int depth)
        {
            const int count = Normalise(s);
            const Result r = oracle.Run(s, depth > 0);
            const bool adds = coverage.Adds(r);
            coverage.Add(r);
            Compare(s, r, count);
            if (depth <= 0 || (depth < 2 && !adds))
            {
                return;
            }
            for (const Hint& h : r.hints)
            {
                RamState child = s;
                uint32_t value = 0;
                for (int i = 0; i < h.size; ++i)
                {
                    value = (value << 8) | child.ram.U8(h.address + static_cast<uint32_t>(i));
                }
                value = (value & ~h.mask) | (h.value & h.mask);
                for (int i = 0; i < h.size; ++i)
                {
                    child.ram.SetU8(h.address + static_cast<uint32_t>(i), static_cast<uint8_t>(value >> (8 * (h.size - 1 - i))));
                }
                Explore(child, depth - 1);
            }
        }

        void Compare(RamState& s, const Result& r, int count)
        {
            ++runs;
            std::vector<SpawnRecord> records = rr::Records(s, count);
            const SpriteBody player = rr::Player(s);
            const auto state = MakeState(state_rules);
            rr::CopyFlags(s, *state);
            uint16_t playback = s.ram.U16(ram::CONTROLLER_PLAYBACK);
            const RoomAct::Inputs inputs = rr::Inputs(s, Facts(s.ram.U16(ro::address::CURRENT_ROOM)).has_warp_tree);
            RoomAct::SpawnWorld world(RoomAct::SpawnWorld::Parts{records, player, state.get(), &playback, &rules, inputs.room, "room"});
            std::string why;
            try
            {
                const RoomAct::Report report = RoomAct::Run(list, world, inputs);
                entries_run.insert(report.run.begin(), report.run.end());
                full_walks += report.full_tree_walk;
                why = rr::Compare(s, r, records, *state, playback);
            }
            catch (const std::exception& e)
            {
                why = std::string(" the engine throws: ") + e.what();
            }
            if (!why.empty())
            {
                ++differing;
                if (first.empty())
                {
                    first = "room " + std::to_string(inputs.room) + " (original " + std::to_string(inputs.original_room) + ", music " +
                            m68k::Hex(inputs.music, 2) + ", " + std::to_string(count) + " entities):" + why;
                }
            }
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
    int random_states = 64;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--quick")
        {
            random_states = 16;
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
        std::cerr << "usage: room_action_oracle_test [--quick] [--seed N] ARCHIVE --rom ROM [ARCHIVE --rom ROM...]\n";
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
            Comparer comparer(oracle, *assets, seed ^ std::hash<std::string>{}(name), random_states);
            comparer.RunAll();
            std::string missing;
            for (const auto& [site, taken] : comparer.GetCoverage().Missing())
            {
                missing += " " + m68k::Hex(site, 6) + (taken ? " taken" : " not taken");
            }
            const std::size_t entries = assets->GetRoomActions().entries.size();
            std::cout << name << ": the chain at " << m68k::Hex(oracle.Head(), 6) << " (CheckFlags " << m68k::Hex(oracle.CheckFlags(), 6) << "), "
                      << oracle.InstructionCount() << " instructions, " << oracle.BranchSites().size() << " branches; " << comparer.runs
                      << " states, " << comparer.differing << " differing; " << comparer.entries_run.size() << " of " << entries
                      << " entries run; " << comparer.full_walks << " full tree-warp walks\n";
            Expect(comparer.differing == 0, name + ": " + std::to_string(comparer.differing) + " of " + std::to_string(comparer.runs) +
                                                " states differ from the code, the first: " + comparer.first);
            Expect(missing.empty(), name + ": branches never seen:" + missing);
            Expect(comparer.entries_run.size() == entries, name + ": not every entry ran");
            Expect(comparer.full_walks > 0, name + ": no full tree-warp walk was seen");
        }
        catch (const std::exception& e)
        {
            Expect(false, name + ": " + e.what());
        }
    }
    std::cout << g_checks - g_failures << "/" << g_checks << " checks passed\n";
    return g_failures == 0 ? 0 : 1;
}
