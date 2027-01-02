// check_flags_oracle_test: the room load's flag passes as the engine runs them (the room actions,
// RoomAct::Run over a SpawnWorld, then RoomEntities::ApplyFlagTables: the visibility and one-time
// tables' HideSprite, the cleared room's and the locked door's end of the list, the permanent
// switches, the sacred trees already cut), from an archive's tables (which liblandstalker read from
// that release's code), against that release's own CheckFlags (loadroomsprites.asm:655-663) run whole
// by the 68000 oracle (RoomActionOracle.h, Chain::CHECK_FLAGS) on generated states. The independent
// check of the load passes (ModelDriver's tables_end is the engine's own copy).
//
// The states: every room of the archive with at most 15 entities (the game's table), its entities
// as many as the room has, each slot's fields random (an X without bit 7: InitialiseSprites' end
// marker comes after them, cleared slots past it), the flags and the rest random; then, for a room
// with entries in its flag tables, those tables' flags all clear, all set, and each set alone. A room
// with sacred trees has as many sprites drawn with the tree's graphic as it has flags, or more, in
// the room's own slots or any others (with fewer FindTree runs on past the sprite table: no release's
// room has), and more random states. On every state the ROM's writes are the engine's over all of
// work RAM (RoomActionRam.h's mapping), but for what the engine keeps otherwise:
// - a flag pass's end of the list: the game writes $FFFF over the slot's X:Y (the engine's record
//   says ends_list and keeps its cell, which nothing reads past the end), and with FIX_SPRITE_HIDE
//   over each later one up to ALL_SPRITES_SIZE (the 16th, at EndOfSpriteTable, too): the records'
//   are compared, and those of the slots past the room's entities as the release's
//   entities/spawn_rules.yaml's flag_hides_clear_later_slots says. Each such run is counted as
//   "cleared" or "kept"; a release is all one or all the other (its code's). The engine keeps the
//   records after the end (RoomEntities::KeptAfterEnd: Place makes them bodies behind it) only where a
//   flag pass ended the list: always where the code keeps the slots, and where it clears them if a
//   cut tree's HideSprite wrote $7F7F behind the end. The rooms whose flag pass ends the list before
//   some of their entities are listed (those a spawn into the end slot brings back where the later
//   slots are kept);
// - the pose: the ROM sets AnimationIndex or AnimationFrame exactly where the engine asks for a pose
//   (SpawnRecord::pose_refresh: SetSpriteRotationAnimFlags) or for the pressed switch's
//   AnimationIndex (SpawnRecord::animation_index), and the switch's word is the record's.
// Every conditional branch of CheckFlags' passes from CheckRoomFlagsToHideSprites to
// CheckSacredTreeFlags (and their helpers) must be seen taken and not taken. The stock tables
// have no one-time event whose first condition holds when its flag is clear (every on_flag_set is
// true), so one more run patches a copy of the ROM: the first OneTimeEventFlags room's entries have
// their first flag byte's bit 7 flipped, and the engine's on_flag_set with them. Every sprite door of
// the archive must have ended the list at its door on both sides (its record's ends_list, the ROM's
// X with bit 7: under an earlier end too). Every sacred tree flag of every room must have been seen
// set (its tree hidden) and clear, and trees hidden over the slot that ended the list (which reopens
// it) and behind the end. The room actions' own branches are room_action_oracle_test's.
//
//   check_flags_oracle_test [--quick] [--seed N] ARCHIVE --rom ROM [ARCHIVE --rom ROM...]
//
// The archives and ROMs are the user's, given as arguments: not run by ctest. Exits 0 when every
// check passes.

#include "ArchiveOverlay.h"
#include "RoomActionRam.h"
#include "RoomEntities.h"
#include "conditions/m68k/Generators.h"
#include "state/GameRules.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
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
    // _hideLoop's last slot: cmpi.w #ALL_SPRITES_SIZE,d2 (entity.inc:303, $800 from Sprite1_X): 16
    // X:Y words, the last at EndOfSpriteTable
    constexpr int HIDE_LOOP_SLOTS = 16;
    constexpr uint8_t END_BYTE = 0xFF;

    std::shared_ptr<GameState> MakeState(const GameStateRules& rules)
    {
        return std::make_shared<GameState>(std::make_shared<const GameStateRules>(rules), [](uint16_t) -> uint8_t { return 9; });
    }

    uint32_t XAddress(int entity)
    {
        return ram::SPRITE1_X + static_cast<uint32_t>(entity) * ram::SPRITE_SIZE;
    }

    // The flags a room's tables read (those CheckFlags' passes 2-6 test)
    std::vector<uint16_t> TableFlags(const RoomEntityFlags& tables)
    {
        std::set<uint16_t> flags;
        for (const auto& v : tables.visibility)
        {
            flags.insert(v.flag);
        }
        for (const auto& e : tables.one_time_events)
        {
            flags.insert(e.on_flag);
            flags.insert(e.off_flag);
        }
        for (const auto* table : {&tables.multiple_entity_hides, &tables.locked_doors, &tables.permanent_switches})
        {
            for (const auto& entry : *table)
            {
                flags.insert(entry.flag);
            }
        }
        flags.insert(tables.sacred_trees.begin(), tables.sacred_trees.end());
        return {flags.begin(), flags.end()};
    }

    struct Release
    {
        uint64_t runs = 0;
        uint64_t differing = 0;
        std::string first;
        uint64_t cleared = 0; // runs a flag pass ended the list in, the slots past the room's entities written $FFFF
        uint64_t kept = 0;    // and those with them kept
        uint64_t reopened = 0;     // runs where a tree's HideSprite wrote over the slot that ended the list
        uint64_t trees_behind = 0; // runs where one wrote behind the list's end
        std::map<std::pair<uint16_t, uint16_t>, std::pair<bool, bool>> tree_flags; // (room, flag): seen set, seen clear
        uint64_t engine_kept = 0; // runs whose RoomEntities keeps the records after it (KeptAfterEnd)
        // By room: the earliest slot a flag pass ended the list at with room entities after it, and
        // whether the room-clear table's (else the locked door's)
        std::map<uint16_t, std::pair<int, bool>> ends_before_entities;
        std::set<uint16_t> door_rooms_ended; // sprite door rooms whose door ended the list, on both sides
        std::set<uint16_t> door_rooms;       // sprite door rooms whose door is one of the room's entities
        uint64_t rooms = 0;
        uint64_t rooms_skipped = 0;
        uint64_t tree_rooms = 0;
    };

    class Comparer
    {
    public:
        Comparer(const ro::Oracle& oracle_, const AssetSource& assets_, uint64_t seed, int random_states_)
            : oracle(oracle_), assets(assets_), list(assets_.GetRoomActions()), rules(assets_.GetEntitySpawnRules()),
              state_rules(assets_.GetGameStateRules()), rng(seed), random_states(random_states_), coverage(oracle_)
        {
            // The spawn rules alone: ApplyFlagTables reads their flag_hides_clear_later_slots
            // (KeptAfterEnd) and tree_graphic
            entity_data.rules = std::shared_ptr<const EntitySpawnRules>(std::shared_ptr<const EntitySpawnRules>{}, &rules);
        }

        Release out;
        const ro::Coverage& GetCoverage() const { return coverage; }

        void RunAll()
        {
            for (uint16_t r = 0; r < assets.GetRoomCount(); ++r)
            {
                RoomGraphics room;
                try
                {
                    room = assets.GetRoom(r);
                }
                catch (const std::exception&)
                {
                    ++out.rooms_skipped;
                    continue;
                }
                if (room.entities.size() > static_cast<std::size_t>(SLOTS))
                {
                    ++out.rooms_skipped;
                    continue;
                }
                ++out.rooms;
                out.tree_rooms += !room.entity_flags.sacred_trees.empty();
                if (const auto* door = GameRules::FirstLockedDoor(room.entity_flags);
                    door && door->entity >= 0 && static_cast<std::size_t>(door->entity) < room.entities.size())
                {
                    out.door_rooms.insert(r);
                }
                RunRoom(r, room, oracle);
            }
        }

        // Random states of room r, then its tables' flags all clear, all set, each set alone, run
        // by code (oracle's, or a patched copy's)
        void RunRoom(uint16_t r, const RoomGraphics& room, const ro::Oracle& code)
        {
            const int count = static_cast<int>(room.entities.size());
            const std::size_t trees = room.entity_flags.sacred_trees.size();
            for (int i = 0; i < random_states * (trees ? TREE_ROOM_STATES : 1); ++i)
            {
                RamState s = RandomState(r, room);
                Run(s, room, count, code);
            }
            const std::vector<uint16_t> flags = TableFlags(room.entity_flags);
            if (flags.empty())
            {
                return;
            }
            for (int mode = 0; mode < 2; ++mode)
            {
                RamState s = RandomState(r, room);
                for (const uint16_t f : flags)
                {
                    SetFlag(s, f, mode == 1);
                }
                Run(s, room, count, code);
            }
            for (const uint16_t only : flags)
            {
                RamState s = RandomState(r, room);
                for (const uint16_t f : flags)
                {
                    SetFlag(s, f, f == only);
                }
                Run(s, room, count, code);
            }
        }

    private:
        static constexpr int TREE_ROOM_STATES = 16; // times random_states, in a room with sacred trees
        const ro::Oracle& oracle;
        const AssetSource& assets;
        const RoomAct::RoomActionList& list;
        const EntitySpawnRules& rules;
        RoomEntities::Data entity_data;
        GameStateRules state_rules;
        Rng rng;
        int random_states;
        ro::Coverage coverage;

        uint8_t Byte()
        {
            return static_cast<uint8_t>(rng.Next());
        }

        static void SetFlag(RamState& s, uint16_t flag, bool value)
        {
            // btst d0,(a1,d1.w): the byte past g_Flags too (the tables' flags reach 2047)
            const uint32_t at = ram::FLAGS + static_cast<uint32_t>(flag >> 3);
            const uint8_t mask = static_cast<uint8_t>(1 << (flag & 7));
            s.ram.SetU8(at, static_cast<uint8_t>(value ? s.ram.U8(at) | mask : s.ram.U8(at) & ~mask));
        }

        // The room as InitialiseSprites leaves it before CheckFlags: count entities (their fields
        // random, an X without bit 7, now and then parked at $7F by the item rules), the end marker,
        // cleared slots past it; the rest of work RAM the chain reads random
        RamState RandomState(uint16_t room, const RoomGraphics& graphics)
        {
            const int count = static_cast<int>(graphics.entities.size());
            RamState s;
            s.ram.SetU16(ro::address::CURRENT_ROOM, room);
            s.ram.SetU16(ro::address::ORIGINAL_ROOM, rng.Below(2) ? room : static_cast<uint16_t>(rng.Below(1000)));
            s.ram.SetU8(ro::address::BGM, Byte());
            static const uint16_t playbacks[] = {0x0000, 0x00FE, 0x01FE, 0xFE00, 0x00FF};
            s.ram.SetU16(ram::CONTROLLER_PLAYBACK, playbacks[rng.Below(5)]);
            s.ram.SetU8(ro::address::CONTROLLER1_STATE, Byte());
            s.ram.SetU8(ro::address::CONTROLLER2_STATE, rng.Below(2) ? 0 : Byte());
            const uint32_t mode = rng.Below(8);
            for (int b = 0; b < ram::FLAG_BYTES; ++b)
            {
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
                if (k >= count)
                {
                    const uint32_t base = RamState::SpriteBase(k + 1);
                    for (uint32_t i = 0; i < ram::SPRITE_SIZE; ++i)
                    {
                        s.ram.SetU8(base + i, 0);
                    }
                    b.SetStandingOnNothing();
                    continue;
                }
                const uint8_t x = rng.Below(10) == 0 ? rr::PARKED : static_cast<uint8_t>(rng.Below(0x7F));
                b.SetCell(x, Byte());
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
                if (rng.Below(8) == 0 && !rules.spawn_poses.empty())
                {
                    auto it = rules.spawn_poses.begin();
                    std::advance(it, rng.Below(static_cast<uint32_t>(rules.spawn_poses.size())));
                    b.SetU8(ro::offset::SPRITE_GRAPHIC, it->first);
                }
            }
            PlaceTrees(s, graphics);
            if (count < SLOTS)
            {
                s.SetEntityCount(count);
            }
            rr::Representable(s, count);
            return s;
        }

        // As many sprites with the tree's graphic as the room has sacred tree flags, at least: in the
        // slots of the room's own trees (by their types' sprite), or half the time in any
        void PlaceTrees(RamState& s, const RoomGraphics& room)
        {
            const std::size_t wanted = room.entity_flags.sacred_trees.size();
            if (wanted == 0)
            {
                return;
            }
            std::vector<int> slots;
            for (int k = 0; k < static_cast<int>(room.entities.size()); ++k)
            {
                const auto type = assets.GetEntityTypes().find(room.entities[static_cast<std::size_t>(k)].type);
                if (type != assets.GetEntityTypes().end() && type->second.sprite == rules.tree_graphic)
                {
                    slots.push_back(k);
                }
            }
            Expect(slots.size() == wanted, "room " + std::to_string(room.info.index) + " has " + std::to_string(slots.size()) +
                                               " sacred trees and " + std::to_string(wanted) + " flags");
            if (rng.Below(2) || slots.size() < wanted)
            {
                std::vector<int> any;
                for (int k = 0; k < static_cast<int>(room.entities.size()); ++k)
                {
                    any.insert(any.begin() + static_cast<std::ptrdiff_t>(rng.Below(static_cast<uint32_t>(k + 1))), k);
                }
                any.resize(wanted);
                slots = any;
            }
            for (const int k : slots)
            {
                s.Entity(k).SetU8(ro::offset::SPRITE_GRAPHIC, rules.tree_graphic);
            }
        }

        void Run(RamState& s, const RoomGraphics& room, int count, const ro::Oracle& code)
        {
            const Result r = code.Run(s);
            coverage.Add(r);
            ++out.runs;
            std::string why;
            try
            {
                why = Compare(s, r, room, count);
            }
            catch (const std::exception& e)
            {
                why = std::string(" the engine throws: ") + e.what();
            }
            if (!why.empty())
            {
                ++out.differing;
                if (out.first.empty())
                {
                    out.first = "room " + std::to_string(s.ram.U16(ro::address::CURRENT_ROOM)) + " (" + std::to_string(count) +
                                " entities):" + why;
                }
            }
        }

        std::string Compare(const RamState& before, const Result& rom, const RoomGraphics& room, int count)
        {
            RamState source = before;
            std::vector<SpawnRecord> records = rr::Records(source, count);
            const SpriteBody player = rr::Player(source);
            const auto state = MakeState(state_rules);
            rr::CopyFlags(source, *state);
            uint16_t playback = source.ram.U16(ram::CONTROLLER_PLAYBACK);
            const RoomAct::Inputs inputs = rr::Inputs(source, room.info.has_warp_tree);
            // CheckFlags: DoCustomRoomActions, then the flag tables
            RoomAct::SpawnWorld world(RoomAct::SpawnWorld::Parts{records, player, state.get(), &playback, &rules, inputs.room, "room"});
            RoomAct::Run(list, world, inputs);
            RoomEntities entities(entity_data);
            entities.GetRecords() = records;
            std::vector<bool> ended_before;
            for (const SpawnRecord& record : records)
            {
                ended_before.push_back(record.ends_list);
            }
            entities.ApplyFlagTables(room, &state->flags);
            records = entities.GetRecords();
            // A flag pass's end: $FFFF over its X:Y, as each record's the engine says it wrote
            for (std::size_t k = 0; k < records.size(); ++k)
            {
                if (records[k].ends_list && !ended_before[k])
                {
                    records[k].x = END_BYTE;
                    records[k].y = END_BYTE;
                }
            }
            // The first slot a flag pass's entry, its flag set, names among the records
            std::optional<int> pass_end;
            bool room_clear = false;
            for (const auto* table : {&room.entity_flags.multiple_entity_hides, &room.entity_flags.locked_doors})
            {
                if (!table->empty() && state->flags.IsSet(table->front().flag) && table->front().entity >= 0 &&
                    table->front().entity < count && (!pass_end || table->front().entity < *pass_end))
                {
                    pass_end = table->front().entity;
                    room_clear = table == &room.entity_flags.multiple_entity_hides;
                }
            }
            RamState code = before;
            rom.ApplyTo(code);
            RamState engine = before;
            rr::Apply(engine, records, *state, playback);
            // HideSprite's other bytes stay under a later $FFFF over its X:Y
            for (std::size_t k = 0; k < records.size(); ++k)
            {
                if (records[k].ends_list && records[k].parked == SpriteBody::Parked::XY)
                {
                    rr::ParkBytes(engine.Entity(static_cast<int>(k)));
                }
            }
            // The slots past the room's entities, which the engine has no records of: _hideLoop's, with
            // FIX_SPRITE_HIDE
            for (int k = count; pass_end && rules.flag_hides_clear_later_slots && k < HIDE_LOOP_SLOTS; ++k)
            {
                engine.ram.SetU8(XAddress(k), END_BYTE);
                engine.ram.SetU8(XAddress(k) + 1, END_BYTE);
            }
            std::ostringstream why;
            int shown = 0;
            for (uint32_t a = ram::BASE; a < ram::BASE + ram::SIZE && shown < 4; ++a)
            {
                uint8_t mask = 0xFF;
                if (a >= ram::SPRITE1_X && a < ram::END_OF_SPRITE_TABLE)
                {
                    mask = static_cast<uint8_t>(~rr::PoseMask((a - ram::PLAYER_X) % ram::SPRITE_SIZE));
                }
                if ((code.ram.U8(a) & mask) != (engine.ram.U8(a) & mask))
                {
                    why << " " << Symbol(a) << " code " << m68k::Hex(code.ram.U8(a), 2) << " engine " << m68k::Hex(engine.ram.U8(a), 2)
                        << ";";
                    ++shown;
                }
            }
            // FIX_SPRITE_HIDE: whether the code went on over the slots past the room's end marker (the
            // slot after it, which every state has cleared; the 16th holds $FFFF from the start)
            if (pass_end && *pass_end + 1 < count &&
                (!out.ends_before_entities.count(inputs.room) || *pass_end < out.ends_before_entities[inputs.room].first))
            {
                out.ends_before_entities[inputs.room] = {*pass_end, room_clear};
            }
            if (pass_end && count + 1 < SLOTS)
            {
                ++(code.ram.U8(XAddress(count + 1)) == END_BYTE ? out.cleared : out.kept);
            }
            // The trees hidden: each flag's state seen, and where the ROM's HideSprite fell
            std::vector<int> trees;
            for (int k = 0; k < count; ++k)
            {
                if (code.Entity(k).U8(ro::offset::SPRITE_GRAPHIC) == rules.tree_graphic)
                {
                    trees.push_back(k);
                }
            }
            bool over_end = false;
            bool behind = false;
            for (std::size_t n = 0; n < room.entity_flags.sacred_trees.size(); ++n)
            {
                const uint16_t flag = room.entity_flags.sacred_trees[n];
                auto& seen = out.tree_flags[{inputs.room, flag}];
                const bool set = state->flags.IsSet(flag);
                (set ? seen.first : seen.second) = true;
                if (!set)
                {
                    continue;
                }
                if (n >= trees.size() || code.ram.U8(XAddress(trees[n])) != rr::PARKED || code.ram.U8(XAddress(trees[n]) + 1) != rr::PARKED)
                {
                    why << " the code doesn't hide tree " << n << ", its flag set;";
                    continue;
                }
                over_end = over_end || (pass_end && trees[n] == *pass_end);
                behind = behind || (pass_end && trees[n] > *pass_end);
            }
            out.reopened += over_end;
            out.trees_behind += behind;
            // The engine keeps the records after the end (Place: bodies behind it) only where a flag
            // pass's first entry, its flag set, names one of the records (an end made there, or over
            // an end already there): always where the code keeps the later slots, else where one of
            // them isn't an end
            bool later_open = false;
            bool past_end = false;
            for (int k = 0; k < count; ++k)
            {
                const bool end = code.ram.U8(XAddress(k)) & 0x80;
                later_open = later_open || (past_end && !end);
                past_end = past_end || end;
            }
            const bool keeps = pass_end && (!rules.flag_hides_clear_later_slots || later_open);
            out.engine_kept += entities.KeptAfterEnd();
            if (entities.KeptAfterEnd() != keeps)
            {
                why << " the engine " << (entities.KeptAfterEnd() ? "keeps" : "drops") << " the records after the end (KeptAfterEnd), "
                    << (pass_end ? "a flag pass ended the list" : "no flag pass ended the list") << ";";
            }
            // The pose: set by the ROM exactly where the engine asks for one, or for the pressed
            // switch's AnimationIndex (the ROM's word then the record's)
            for (std::size_t k = 0; k < records.size(); ++k)
            {
                const uint32_t base = RamState::SpriteBase(static_cast<int>(k) + 1);
                bool posed = false;
                for (const RamWrite& w : rom.writes)
                {
                    if (w.address >= base + ro::offset::ANIMATION_INDEX && w.address < base + ro::offset::ANIMATION_FRAME + 2)
                    {
                        posed = true;
                    }
                }
                const bool asked = records[k].pose_refresh || records[k].animation_index.has_value();
                if (posed != asked)
                {
                    why << " entity " << k << "'s pose: the code " << (posed ? "sets" : "doesn't set") << " it, the engine "
                        << (asked ? "does" : "doesn't") << ";";
                }
                if (records[k].animation_index && code.ram.U16(base + ro::offset::ANIMATION_INDEX) != *records[k].animation_index)
                {
                    why << " entity " << k << "'s AnimationIndex: code " << m68k::Hex(code.ram.U16(base + ro::offset::ANIMATION_INDEX), 4)
                        << " engine " << m68k::Hex(*records[k].animation_index, 4) << ";";
                }
            }
            // The end of the list: the first X with bit 7, the ROM's and the engine's (EndOfList)
            int rom_end = SLOTS;
            for (int k = 0; k < SLOTS; ++k)
            {
                if (code.ram.U8(XAddress(k)) & 0x80)
                {
                    rom_end = k;
                    break;
                }
            }
            const int engine_end = static_cast<int>(EndOfList(records));
            if (std::min(rom_end, count) != engine_end)
            {
                why << " the list ends at entity " << rom_end << " in the code, " << engine_end << " in the engine;";
            }
            if (const auto* door = GameRules::FirstLockedDoor(room.entity_flags); why.str().empty() && door && door->entity >= 0 &&
                                                                                    door->entity < count && state->flags.IsSet(door->flag) &&
                                                                                    records[static_cast<std::size_t>(door->entity)].ends_list &&
                                                                                    (code.ram.U8(XAddress(door->entity)) & 0x80))
            {
                out.door_rooms_ended.insert(inputs.room);
            }
            return why.str();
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
    int random_states = 12;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--quick")
        {
            random_states = 4;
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
        std::cerr << "usage: check_flags_oracle_test [--quick] [--seed N] ARCHIVE --rom ROM [ARCHIVE --rom ROM...]\n";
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
            const std::vector<uint8_t> rom = LoadRom(input.rom->string());
            const ro::Oracle oracle(rom, input.rom->stem().string(), ro::Chain::CHECK_FLAGS);
            Comparer comparer(oracle, *assets, seed ^ std::hash<std::string>{}(name), random_states);
            comparer.RunAll();
            // The patched copy: CheckRoomFlagsToHideSprites' second call is CheckOneTimeEventFlags,
            // whose lea OneTimeEventFlags(pc),a0 gives the table ({room.w, flag byte A.b, bit A |
            // sprite.b, flag byte B.b, bit B.b}, ended by a negative room word)
            {
                m68k::Program program(rom);
                const m68k::Instr& second = program.At(oracle.Passes()[1] + program.At(oracle.Passes()[1]).length);
                const m68k::Instr& lea = program.At(second.target);
                if (second.op != m68k::Op::BSR || lea.op != m68k::Op::LEA || lea.src.mode != m68k::Mode::PC_DISP)
                {
                    throw std::runtime_error("CheckOneTimeEventFlags isn't CheckRoomFlagsToHideSprites' second call, from its lea");
                }
                std::vector<uint8_t> patched = rom;
                const uint32_t table = lea.src.value;
                const uint16_t room = static_cast<uint16_t>(rom.at(table) << 8 | rom.at(table + 1));
                RoomGraphics graphics = assets->GetRoom(room);
                std::size_t flipped = 0;
                for (uint32_t at = table; !(rom.at(at) & 0x80); at += 6)
                {
                    if ((rom.at(at) << 8 | rom.at(at + 1)) == room)
                    {
                        patched.at(at + 2) ^= 0x80;
                        ++flipped;
                    }
                }
                for (auto& event : graphics.entity_flags.one_time_events)
                {
                    event.on_flag_set = !event.on_flag_set;
                }
                Expect(flipped > 0 && flipped == graphics.entity_flags.one_time_events.size(),
                       name + ": Room " + std::to_string(room) + "'s OneTimeEventFlags entries are the archive's");
                const ro::Oracle patched_oracle(patched, input.rom->stem().string() + " (patched)", ro::Chain::CHECK_FLAGS);
                comparer.RunRoom(room, graphics, patched_oracle);
                std::cout << name << ": patched Room " << room << "'s " << flipped << " one-time events (OneTimeEventFlags at "
                          << m68k::Hex(table, 6) << ")\n";
            }
            const Release& out = comparer.out;
            // The flag passes' branches (CheckRoomFlagsToHideSprites to CheckSacredTreeFlags)
            std::set<uint32_t> sites;
            for (std::size_t pass = 1; pass < ro::Oracle::PASS_COUNT; ++pass)
            {
                for (const uint32_t site : oracle.BranchSitesFrom(oracle.Passes()[pass]))
                {
                    sites.insert(site);
                }
            }
            std::string missing;
            for (const auto& [site, taken] : comparer.GetCoverage().Missing())
            {
                if (sites.count(site))
                {
                    missing += " " + m68k::Hex(site, 6) + (taken ? " taken" : " not taken");
                }
            }
            std::cout << name << ": CheckFlags at " << m68k::Hex(oracle.CheckFlags(), 6) << ", " << oracle.InstructionCount()
                      << " instructions, " << sites.size() << " branches in its flag passes; " << out.rooms << " rooms (" << out.rooms_skipped
                      << " skipped, " << out.tree_rooms << " with sacred trees), " << out.runs << " states, " << out.differing
                      << " differing; after a flag pass's end the later X:Y " << out.cleared << " runs cleared ($FFFF), " << out.kept
                      << " kept (the engine keeps them in " << out.engine_kept << "); " << out.door_rooms_ended.size() << " of " << out.door_rooms.size() << " sprite doors ended the list\n";
            std::size_t both_ways = 0;
            for (const auto& [which, seen] : out.tree_flags)
            {
                both_ways += seen.first && seen.second;
            }
            std::cout << "  " << both_ways << " of " << out.tree_flags.size() << " sacred tree flags seen set and clear; a cut tree over the end in "
                      << out.reopened << " runs, behind it in " << out.trees_behind << "\n";
            if (!missing.empty())
            {
                std::cout << "  never seen:" << missing << "\n";
            }
            const bool clears_later = assets->GetEntitySpawnRules().flag_hides_clear_later_slots;
            std::cout << "  flag_hides_clear_later_slots: " << (clears_later ? "true" : "false") << "; "
                      << out.ends_before_entities.size() << " rooms' flag pass ends the list before some of their entities"
                      << (clears_later ? " (their slots cleared)" : " (their slots kept):");
            if (!clears_later)
            {
                for (const auto& [r, end] : out.ends_before_entities)
                {
                    std::cout << " " << r << (end.second ? "" : " (door)") << "@" << end.first;
                }
            }
            std::cout << "\n";
            Expect(out.differing == 0, name + ": " + std::to_string(out.differing) + " of " + std::to_string(out.runs) +
                                           " states differ from the code, the first: " + out.first);
            Expect(missing.empty(), name + ": the flag passes' branches never seen:" + missing);
            Expect((out.cleared == 0) != (out.kept == 0), name + ": the slots after a flag pass's end are " +
                                                              (out.cleared && out.kept ? "cleared in some runs, kept in others"
                                                                                       : "never seen"));
            Expect(!out.door_rooms.empty() && out.door_rooms_ended == out.door_rooms, name + ": not every sprite door ended the list");
            Expect(!out.tree_flags.empty() && both_ways == out.tree_flags.size(), name + ": not every sacred tree flag was seen set and clear");
            Expect(out.reopened > 0 && out.trees_behind > 0, name + ": no cut tree was over the list's end, or none behind it");
            // FIX_SPRITE_HIDE as the archive gives it (spawn_rules.yaml, read from the code): the code's
            Expect(clears_later ? out.cleared > 0 && out.kept == 0 : out.kept > 0 && out.cleared == 0,
                   name + ": the code " + (out.kept ? "keeps" : "clears") + " the slots after a flag pass's end, the archive's "
                       "flag_hides_clear_later_slots says " + (clears_later ? "true" : "false"));
        }
        catch (const std::exception& e)
        {
            Expect(false, name + ": " + e.what());
        }
    }
    std::cout << g_checks - g_failures << "/" << g_checks << " checks passed\n";
    return g_failures == 0 ? 0 : 1;
}
