// tests/items/ItemUseOracle.cpp: item use against each release's own code (item-use design §5.3).
// Each ROM's UseItem and RunItemPostUse (itemdispatch.asm, itempostuse.asm) run on the
// WaitForCondition oracle's 68000 interpreter (conditions/m68k/Cpu.h) over a RAM built from random
// inputs (status, health and its maximum, gold, the item's count, the flags the handlers test, the
// room and the player's cell, floor and ground type, g_RNG), with what they call running too, but:
// PrintString (recorded: the menu's texts, answered at once), WaitUntilVBlank (counted: the frames;
// Sleep(n) is n + 1 of them, FlushDMACopyQueue one), DoTileSwap (recorded), and the sound trap
// (recorded). The engine's runner (src/items/ItemUseRunner.h) runs the same item from liblandstalker's
// reading of the same ROM (ItemUse::ReadRom), on a GameState and a world made from the same RAM; what
// each leaves must be the same: the result (carry, bit 7 of g_ItemBeingUsed), the status, health,
// gold, the item's stored count, every flag, the sounds, the texts, the tile swaps and the frames
// (so ItemPass::CONSUME_FRAMES is ClearInventoryWindow's own count). EkeEkeHealthRecover runs alone
// over random maxima too. Items whose steps need what the engine hasn't built are checked refused
// (FindMissing) instead. An inflict (the Death Statue's AddStatusEffect) runs on the engine's
// combat::AddStatusEffect with the archive's status rules (combat.yaml) when an archive comes before
// the ROM, with the equipped ring among the inputs and the poison and paralysis counters compared too;
// without one, a case that inflicts isn't compared (counted). The Key's doors (ItemUseKey's
// CheckUnlockDoor, PostUseKey's UnlockDoor and UnlockDoorTileSwap, run on the ROM; DoTileSwap
// recorded) run on the engine's GameRules over the archive's room tables (rooms/RoomNNN.yaml's
// flags.locked_doors and flags.locked_door_tileswaps, so liblandstalker's reading of each ROM's
// tables is checked too), with the room among the archive's door rooms and those with a door floor
// but no entry, the ground type aimed at the door floors, each door flag set or clear, the first 32
// slots' X:Y words random (UnlockDoor's $FFFF) and a random ground word at a random
// Player_HeightmapOffset (the tile-swap path's refresh): the slots' X:Y words and Player_GroundHeight
// are compared too. Without an archive, a case that reaches a door isn't compared (counted).
//
// Usage: item_use_oracle_test [--cases N] [ARCHIVE.zip] ROM [[ARCHIVE.zip] ROM]...
#include "AssetSource.h"
#include "combat/CombatRules.h"
#include "combat/Status.h"
#include "conditions/m68k/Cpu.h"

#include "items/ItemUseRunner.h"
#include "state/GameRules.h"
#include "state/GameState.h"

#include <landstalker/items/ItemUseCode.h>
#include <landstalker/main/Rom.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace IU = Landstalker::ItemUse;

int failures = 0, checks = 0;
#define CHECK_MSG(cond, msg)                                                                                           \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            ++failures;                                                                                                \
            if (failures < 400)                                                                                        \
                std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, std::string(msg).c_str());                       \
        }                                                                                                              \
    } while (0)

// ram.inc's equates (every release's)
constexpr uint32_t RNG = 0xFF0FAA, FLAGS = 0xFF1000, INVENTORY = 0xFF1040, STATUS = 0xFF1146, ITEM_BEING_USED = 0xFF1152,
                   CURRENT_ROOM = 0xFF1204, GOLD = 0xFF120E, PLAYER_X = 0xFF5400, PLAYER_Y = 0xFF5401, GROUND_TYPE = 0xFF5423,
                   FLOOR_HEIGHT = 0xFF5439, HEALTH = 0xFF543E, MAX_HEALTH = 0xFF547E, SPRITE1 = 0xFF5480,
                   GOLDEN_STATUE_TIMER = 0xFF12EC, POISON_STEPS = 0xFF1148, POISON_HITS_LEFT = 0xFF1149,
                   PARALYSIS_CHECKS = 0xFF114A, EQUIPPED_RING = 0xFF1151, PARALYSIS_TIMER = 0xFF12E2, GROUND_HEIGHT = 0xFF5422,
                   HEIGHTMAP_OFFSET = 0xFF5428, HEIGHTMAP = 0xFFD192, SPRITE_SIZE = 0x80;
// The slots whose X:Y words are compared: every one FindNextRoomFlagMatch can name (byte 3 & $1F)
constexpr int DOOR_SLOTS = 32;
constexpr int FLAG_COUNT = 0x200;
constexpr uint32_t RETURN_SENTINEL = 0xF00000;
constexpr long MAX_STEPS = 2000000;

std::vector<uint8_t> LoadRom(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

// What a run did
struct Outcome
{
    bool carry = false;
    uint8_t being_used = 0;
    uint8_t status = 0;
    uint16_t health = 0, gold = 0;
    uint8_t stored = 0; // the item's nibble
    uint16_t golden_statue_timer = 0;
    uint8_t poison_steps = 0, poison_hits_left = 0, paralysis_checks = 0;
    uint16_t paralysis_timer = 0;
    uint16_t ground_height = 0;    // Player_GroundHeight
    std::vector<uint16_t> slot_xy; // the slots' X:Y words (Sprite1_X + slot * $80)
    std::vector<uint8_t> flags;
    std::vector<int> sounds, texts, swaps;
    int frames = 0;
};

std::string Join(const std::vector<int>& v)
{
    std::string s;
    for (const int x : v)
    {
        s += (s.empty() ? "" : " ") + std::to_string(x);
    }
    return "[" + s + "]";
}

// The ROM, 64 KB of RAM at $FF0000; writes elsewhere dropped (the VDP's)
class Machine : public m68k::Bus
{
public:
    Machine(const std::vector<uint8_t>& rom_, uint32_t wait_vblank_, uint32_t print_, uint32_t tile_swap_)
        : rom(rom_), program(rom), wait_vblank(wait_vblank_), print(print_), tile_swap(tile_swap_)
    {
    }
    uint32_t Read(uint32_t address, int size) override
    {
        uint32_t value = 0;
        for (int i = 0; i < size; ++i)
        {
            value = (value << 8) | Byte(address + static_cast<uint32_t>(i));
        }
        return value;
    }
    void Write(uint32_t address, int size, uint32_t value) override
    {
        for (int i = 0; i < size; ++i)
        {
            const uint32_t at = (address + static_cast<uint32_t>(i)) & 0xFFFFFF;
            if (at >= 0xFF0000)
            {
                ram[at - 0xFF0000] = static_cast<uint8_t>(value >> (8 * (size - 1 - i)));
            }
        }
    }
    uint8_t Byte(uint32_t address) const
    {
        address &= 0xFFFFFF;
        if (address >= 0xFF0000)
        {
            return ram[address - 0xFF0000];
        }
        return address < rom.size() ? rom[address] : 0;
    }
    uint16_t Word(uint32_t address) const { return static_cast<uint16_t>(Byte(address) << 8 | Byte(address + 1)); }

    // A jsr to entry with d0, until it returns: the carry it returns with
    bool Run(uint32_t entry, uint32_t d0, uint32_t d1 = 0)
    {
        m68k::Cpu cpu(program, *this);
        cpu.d[0] = d0;
        cpu.d[1] = d1;
        cpu.a[7] = 0xFFFE00 - 4;
        Write(cpu.a[7], 4, RETURN_SENTINEL);
        cpu.pc = entry;
        const auto rts = [&] { cpu.pc = cpu.Pop(4); };
        for (long n = 0; cpu.pc != RETURN_SENTINEL; ++n)
        {
            if (n == MAX_STEPS)
            {
                throw m68k::Error(cpu.pc, "runs on without returning");
            }
            if (cpu.pc == wait_vblank)
            {
                ++out.frames;
                rts();
                continue;
            }
            if (cpu.pc == print)
            {
                out.texts.push_back(static_cast<int>(cpu.d[0] & 0xFFFF));
                rts();
                continue;
            }
            if (tile_swap && cpu.pc == tile_swap)
            {
                out.swaps.push_back(static_cast<int>(cpu.d[0] & 0xFF));
                rts();
                continue;
            }
            if (Word(cpu.pc) == 0x4E40) // trap #0; dc.w sound
            {
                out.sounds.push_back(Word(cpu.pc + 2));
                cpu.pc += 4;
                continue;
            }
            cpu.Step();
        }
        return cpu.Flag(m68k::CCR_C);
    }

    Outcome out;
    std::vector<uint8_t> ram = std::vector<uint8_t>(0x10000, 0);

private:
    const std::vector<uint8_t>& rom;
    m68k::Program program;
    uint32_t wait_vblank, print, tile_swap;
};

// The engine's side: the world from the same RAM
// The archive's door tables, by room (GetRoom's entity_flags and tile_swap_flags)
struct DoorTables
{
    std::map<uint16_t, RoomEntityFlags> sprite;
    std::map<uint16_t, RoomTileSwapFlags> tile_swap;
};

class RamWorld : public items::ItemWorld
{
public:
    RamWorld(const Machine& m, GameState* state = nullptr, const combat::StatusRules* rules = nullptr, const DoorTables* doors = nullptr)
        : m(m), state(state), rules(rules), doors(doors)
    {
        for (int slot = 0; slot < DOOR_SLOTS; ++slot)
        {
            slot_xy.push_back(m.Word(SPRITE1 + static_cast<uint32_t>(slot) * SPRITE_SIZE));
        }
        ground_height = m.Word(GROUND_HEIGHT);
        ground_word = m.Word(0xFF0000 | m.Word(HEIGHTMAP_OFFSET));
    }
    uint16_t GetRoom() const override { return m.Word(CURRENT_ROOM); }
    int64_t GetPlayer(IU::PlayerField field) const override
    {
        switch (field)
        {
        case IU::PlayerField::X: return m.Byte(PLAYER_X);
        case IU::PlayerField::Y: return m.Byte(PLAYER_Y);
        case IU::PlayerField::FLOOR: return m.Byte(FLOOR_HEIGHT);
        case IU::PlayerField::GROUND_TYPE: return ground_height & 0x3F; // (this world's: the refresh's)
        case IU::PlayerField::STATUS: return m.Byte(STATUS);
        }
        return 0;
    }
    bool LifeStockNearby(uint8_t, int) const override { return false; } // (the sprite table ends at slot 1)
    void PlaySound(uint8_t sound) override { out.sounds.push_back(sound); }
    bool TileSwap(uint8_t trigger) override
    {
        out.swaps.push_back((trigger + 1) * 8); // DoTileSwap's d0
        return true;
    }
    // AddStatusEffect as the session's world runs it (RoomSession::InflictStatus): the engine's
    // combat::AddStatusEffect on the state's status and counters, the ring from the state; its sound
    // the runner's to play (PlaySound)
    bool Inflict(uint8_t bit, std::optional<uint8_t>& sound) override
    {
        if (!state || !rules)
        {
            unrun_inflict = true;
            return false;
        }
        ++inflict_calls;
        GameState::Transient::Combat& combat = state->transient.combat;
        combat::StatusRam ram;
        ram.status = state->status;
        ram.poison_steps = combat.poison_steps;
        ram.poison_hits_left = combat.poison_hits_left;
        ram.paralysis_timer = combat.paralysis_timer;
        ram.paralysis_checks = combat.paralysis_checks;
        ram.ring = static_cast<uint8_t>(state->equipped[GameState::RING].value_or(0));
        std::vector<uint8_t> sounds;
        if (combat::AddStatusEffect(bit, ram, *rules, sounds))
        {
            state->status = ram.status;
            combat.poison_steps = ram.poison_steps;
            combat.poison_hits_left = ram.poison_hits_left;
            combat.paralysis_timer = ram.paralysis_timer;
            combat.paralysis_checks = ram.paralysis_checks;
        }
        if (sounds.size() > 1)
        {
            throw std::logic_error("AddStatusEffect made more than one sound");
        }
        sound = sounds.empty() ? std::nullopt : std::optional<uint8_t>(sounds.front());
        return true;
    }
    // The doors, as RoomSession's world runs them (RoomItemWorld) but over the archive's tables of
    // g_CurrentRoom and this RAM's slots and ground word
    bool LockedDoorUnlockable() const override
    {
        ++door_calls;
        const RoomEntityFlags* room = SpriteDoors();
        return room && state && GameRules::CheckUnlockDoor(*room, state->flags);
    }
    void UnlockDoorSprite() override
    {
        ++door_calls;
        const RoomEntityFlags* room = SpriteDoors();
        const RoomEntityFlags::FlagEntity* door = room && state ? GameRules::FirstLockedDoor(*room) : nullptr;
        if (!door)
        {
            return;
        }
        state->flags.Set(door->flag);
        slot_xy.at(static_cast<std::size_t>(door->entity)) = 0xFFFF;
    }
    void UnlockDoorTileSwap(uint8_t id) override
    {
        ++door_calls;
        if (!doors)
        {
            unrun_door = true;
            return;
        }
        const auto it = doors->tile_swap.find(GetRoom());
        const RoomTileSwapFlags::Entry* entry = it == doors->tile_swap.end() || !state ? nullptr : GameRules::FindLockedDoorTileSwap(it->second, id);
        if (!entry)
        {
            return;
        }
        if (entry->flag)
        {
            state->flags.Set(*entry->flag);
        }
        TileSwap(entry->trigger);
    }
    void RefreshPlayerGround() override { ground_height = ground_word; }
    Outcome out;
    bool unrun_inflict = false; // an inflict with no status rules (no archive)
    mutable bool unrun_door = false; // a door with no tables (no archive)
    int inflict_calls = 0;
    mutable int door_calls = 0;
    std::vector<uint16_t> slot_xy;
    uint16_t ground_height = 0;

private:
    // g_CurrentRoom's sprite doors (none: an empty table); no archive: unrun
    const RoomEntityFlags* SpriteDoors() const
    {
        static const RoomEntityFlags none;
        if (!doors)
        {
            unrun_door = true;
            return nullptr;
        }
        const auto it = doors->sprite.find(GetRoom());
        return it == doors->sprite.end() ? &none : &it->second;
    }

    const Machine& m;
    GameState* state;
    const combat::StatusRules* rules;
    const DoorTables* doors;
    uint16_t ground_word = 0; // the word at Player_HeightmapOffset
};

// Each item's maximum (ItemProperties), as SetItemQuantity clamps to it
std::vector<uint8_t> maxima;

std::shared_ptr<GameState> StateFrom(const Machine& m)
{
    auto rules = std::make_shared<GameStateRules>();
    rules->flags = FLAG_COUNT;
    rules->inventory_items = 0x40;
    rules->rooms_visited = 0x320;
    rules->chests = 0x200;
    rules->gold_limit = 0xFFFF;
    rules->life_stock_item = 0x3E;
    auto state = std::make_shared<GameState>(rules, [](uint16_t item) { return item < maxima.size() ? maxima[item] : uint8_t{14}; });
    for (int f = 0; f < FLAG_COUNT; ++f)
    {
        state->flags.Set(static_cast<uint16_t>(f), (m.Byte(FLAGS + static_cast<uint32_t>(f >> 3)) >> (f & 7)) & 1);
    }
    for (uint16_t item = 0; item < 0x40; ++item)
    {
        const int stored = (m.Byte(INVENTORY + (item >> 1)) >> ((item & 1) ? 4 : 0)) & 0xF;
        state->inventory.SetQuantity(item, stored - 1);
    }
    state->status = m.Byte(STATUS);
    state->health = m.Word(HEALTH);
    state->max_health = m.Word(MAX_HEALTH);
    state->gold = m.Word(GOLD);
    state->transient.combat.golden_statue_timer = m.Word(GOLDEN_STATUE_TIMER);
    state->transient.combat.poison_steps = m.Byte(POISON_STEPS);
    state->transient.combat.poison_hits_left = m.Byte(POISON_HITS_LEFT);
    state->transient.combat.paralysis_timer = m.Word(PARALYSIS_TIMER);
    state->transient.combat.paralysis_checks = m.Byte(PARALYSIS_CHECKS);
    if (m.Byte(EQUIPPED_RING) != 0)
    {
        state->equipped[GameState::RING] = m.Byte(EQUIPPED_RING);
    }
    return state;
}

Outcome Read(const Machine& m, uint8_t item, bool carry)
{
    Outcome o = m.out;
    o.carry = carry;
    o.being_used = m.Byte(ITEM_BEING_USED);
    o.status = m.Byte(STATUS);
    o.health = m.Word(HEALTH);
    o.gold = m.Word(GOLD);
    o.stored = static_cast<uint8_t>((m.Byte(INVENTORY + (item >> 1)) >> ((item & 1) ? 4 : 0)) & 0xF);
    o.golden_statue_timer = m.Word(GOLDEN_STATUE_TIMER);
    o.poison_steps = m.Byte(POISON_STEPS);
    o.poison_hits_left = m.Byte(POISON_HITS_LEFT);
    o.paralysis_timer = m.Word(PARALYSIS_TIMER);
    o.paralysis_checks = m.Byte(PARALYSIS_CHECKS);
    o.ground_height = m.Word(GROUND_HEIGHT);
    for (int slot = 0; slot < DOOR_SLOTS; ++slot)
    {
        o.slot_xy.push_back(m.Word(SPRITE1 + static_cast<uint32_t>(slot) * SPRITE_SIZE));
    }
    for (int f = 0; f < FLAG_COUNT / 8; ++f)
    {
        o.flags.push_back(m.Byte(FLAGS + static_cast<uint32_t>(f)));
    }
    return o;
}

Outcome Read(const GameState& s, const RamWorld& w, uint8_t item, bool carry)
{
    Outcome o = w.out;
    o.carry = carry;
    o.being_used = s.transient.item_being_used;
    o.status = s.status;
    o.health = s.health;
    o.gold = s.gold;
    o.stored = s.inventory.Stored(item);
    o.golden_statue_timer = s.transient.combat.golden_statue_timer;
    o.poison_steps = s.transient.combat.poison_steps;
    o.poison_hits_left = s.transient.combat.poison_hits_left;
    o.paralysis_timer = s.transient.combat.paralysis_timer;
    o.paralysis_checks = s.transient.combat.paralysis_checks;
    o.ground_height = w.ground_height;
    o.slot_xy = w.slot_xy;
    for (int f = 0; f < FLAG_COUNT / 8; ++f)
    {
        uint8_t byte = 0;
        for (int b = 0; b < 8; ++b)
        {
            byte = static_cast<uint8_t>(byte | (s.flags.IsSet(static_cast<uint16_t>(f * 8 + b)) ? 1 << b : 0));
        }
        o.flags.push_back(byte);
    }
    return o;
}

void Compare(const Outcome& game, const Outcome& engine, const std::string& what)
{
    const auto same = [&](bool ok, const std::string& field, const std::string& g, const std::string& e)
    { CHECK_MSG(ok, what + ": " + field + " game " + g + ", engine " + e); };
    same(game.carry == engine.carry, "carry", std::to_string(game.carry), std::to_string(engine.carry));
    same(game.being_used == engine.being_used, "g_ItemBeingUsed", std::to_string(game.being_used), std::to_string(engine.being_used));
    same(game.status == engine.status, "status", std::to_string(game.status), std::to_string(engine.status));
    same(game.health == engine.health, "health", std::to_string(game.health), std::to_string(engine.health));
    same(game.gold == engine.gold, "gold", std::to_string(game.gold), std::to_string(engine.gold));
    same(game.stored == engine.stored, "stored count", std::to_string(game.stored), std::to_string(engine.stored));
    same(game.golden_statue_timer == engine.golden_statue_timer, "g_GoldenStatueTimer", std::to_string(game.golden_statue_timer),
         std::to_string(engine.golden_statue_timer));
    same(game.poison_steps == engine.poison_steps && game.poison_hits_left == engine.poison_hits_left &&
             game.paralysis_timer == engine.paralysis_timer && game.paralysis_checks == engine.paralysis_checks,
         "poison and paralysis counters",
         std::to_string(game.poison_steps) + "/" + std::to_string(game.poison_hits_left) + "/" + std::to_string(game.paralysis_timer) + "/" +
             std::to_string(game.paralysis_checks),
         std::to_string(engine.poison_steps) + "/" + std::to_string(engine.poison_hits_left) + "/" + std::to_string(engine.paralysis_timer) +
             "/" + std::to_string(engine.paralysis_checks));
    same(game.flags == engine.flags, "flags", "", "");
    same(game.ground_height == engine.ground_height, "Player_GroundHeight", std::to_string(game.ground_height), std::to_string(engine.ground_height));
    for (std::size_t slot = 0; slot < game.slot_xy.size() && slot < engine.slot_xy.size(); ++slot)
    {
        same(game.slot_xy[slot] == engine.slot_xy[slot], "slot " + std::to_string(slot) + "'s X:Y", std::to_string(game.slot_xy[slot]),
             std::to_string(engine.slot_xy[slot]));
    }
    same(game.sounds == engine.sounds, "sounds", Join(game.sounds), Join(engine.sounds));
    same(game.texts == engine.texts, "texts", Join(game.texts), Join(engine.texts));
    same(game.swaps == engine.swaps, "tile swaps", Join(game.swaps), Join(engine.swaps));
    same(game.frames == engine.frames, "frames", std::to_string(game.frames), std::to_string(engine.frames));
}

// The rooms, flags and cells an entry's tests name (to aim the random inputs at its branches)
void Collect(const std::vector<IU::Test>& tests, std::set<int64_t>& rooms, std::set<int64_t>& flags, std::set<int64_t>& cells)
{
    for (const IU::Test& t : tests)
    {
        if (t.kind == IU::Test::Kind::ROOM)
        {
            rooms.insert(t.room);
        }
        flags.insert(t.set.begin(), t.set.end());
        flags.insert(t.clear.begin(), t.clear.end());
        for (const auto& [field, c] : t.player)
        {
            if (field == IU::PlayerField::X || field == IU::PlayerField::Y || field == IU::PlayerField::FLOOR)
            {
                for (const int64_t v : c.values)
                {
                    cells.insert(v);
                }
            }
        }
        Collect(t.children, rooms, flags, cells);
    }
}

// Whether the steps (their tests, branches and helpers' calls aside) reach a door: locked_door,
// unlock_door or the ground's refresh
bool UsesDoors(const std::vector<IU::Test>& tests)
{
    for (const IU::Test& t : tests)
    {
        if (t.kind == IU::Test::Kind::LOCKED_DOOR || UsesDoors(t.children))
        {
            return true;
        }
    }
    return false;
}

bool UsesDoors(const std::vector<IU::Step>& steps)
{
    for (const IU::Step& s : steps)
    {
        if (s.kind == IU::Step::Kind::UNLOCK_DOOR || UsesDoors(s.test) || UsesDoors(s.then) || UsesDoors(s.otherwise))
        {
            return true;
        }
        for (const IU::Assignment& a : s.set)
        {
            if (a.target == IU::Assignment::Target::PLAYER_GROUND_HEIGHT)
            {
                return true;
            }
        }
    }
    return false;
}

void Collect(const std::vector<IU::Step>& steps, std::set<int64_t>& rooms, std::set<int64_t>& flags, std::set<int64_t>& cells)
{
    for (const IU::Step& s : steps)
    {
        Collect(s.test, rooms, flags, cells);
        if (s.kind == IU::Step::Kind::SET_FLAG || s.kind == IU::Step::Kind::CLEAR_FLAG)
        {
            flags.insert(s.value);
        }
        Collect(s.then, rooms, flags, cells);
        Collect(s.otherwise, rooms, flags, cells);
    }
}

void CheckRom(const std::string& path, const std::string& archive, int cases)
{
    // The archive's status rules (combat.yaml), for an inflict; the rings they name among the inputs
    std::optional<combat::StatusRules> status_rules;
    if (!archive.empty())
    {
        const auto assets = OpenAssetSource(archive);
        status_rules = combat::MakeStatusRules(assets->GetCombatRules());
    }
    int unrun_inflicts = 0, inflicts = 0, unrun_doors = 0;
    // The Key's ways, as the game took them (compared): the Pre on a sprite door's floor with carry
    // or without, the Post's sprite door opened, a tile-swap door opened, and a tile-swap floor where
    // the room has no entry of the id (the Key spent for nothing)
    int pre_unlockable = 0, pre_locked_out = 0, sprite_opened = 0, swap_opened = 0, swap_missed = 0;
    // The archive's door tables, its door rooms and their flags, and the rooms with a door's floor
    // (a ground type of a locked_door test's or unlock_door's: $1A-$1C, $26, $27) but no entry (159,
    // 210, 226): the Key's inputs
    std::optional<DoorTables> door_tables;
    std::set<int64_t> door_rooms, door_flags, floor_rooms;
    std::vector<int64_t> sprite_rooms, swap_rooms, sprite_floor_rooms, swap_floor_rooms;
    if (!archive.empty())
    {
        const auto assets = OpenAssetSource(archive);
        door_tables.emplace();
        for (std::size_t r = 0; r < assets->GetRoomCount(); ++r)
        {
            const auto index = static_cast<uint16_t>(r);
            const RoomGraphics room = assets->GetRoom(index);
            if (!room.entity_flags.locked_doors.empty() || !room.tile_swap_flags.locked_doors.empty())
            {
                door_tables->sprite[index] = room.entity_flags;
                door_tables->tile_swap[index] = room.tile_swap_flags;
                door_rooms.insert(index);
                (room.entity_flags.locked_doors.empty() ? swap_rooms : sprite_rooms).push_back(index);
                for (const auto& door : room.entity_flags.locked_doors)
                {
                    door_flags.insert(door.flag);
                }
                for (const auto& door : room.tile_swap_flags.locked_doors)
                {
                    if (door.flag)
                    {
                        door_flags.insert(*door.flag);
                    }
                }
            }
            else
            {
                for (const uint16_t word : room.map.heightmap)
                {
                    const int type = word & 0x3F;
                    if ((type >= 0x1A && type <= 0x1C) || type == 0x26 || type == 0x27)
                    {
                        floor_rooms.insert(index);
                        (type >= 0x26 ? sprite_floor_rooms : swap_floor_rooms).push_back(index);
                        break;
                    }
                }
            }
        }
    }
    const std::vector<uint8_t> bytes = LoadRom(path);
    Landstalker::Rom rom(path);
    IU::RomCode code;
    const auto data = std::make_shared<IU::ItemUseData>(IU::ReadRom(rom, &code));
    // WaitUntilVBlank from Sleep's first loop (movem.w d0,-(sp); bsr.s WaitUntilVBlank)
    const uint32_t sleep = code.routines.at("Sleep");
    CHECK_MSG(bytes[sleep + 4] == 0x61 && bytes[sleep + 5] != 0, path + ": Sleep's bsr.s");
    const uint32_t wait_vblank = sleep + 6 + static_cast<uint32_t>(static_cast<int8_t>(bytes[sleep + 5]));
    const uint32_t print = code.routines.at("j_PrintString");
    const uint32_t tile_swap = code.routines.count("DoTileSwap") ? code.routines.at("DoTileSwap") : 0;
    auto program = std::make_shared<items::ItemUseProgram>();
    program->data = data;
    // The maxima: SetItemQuantity(item, 14), clamped
    maxima.assign(0x40, 0);
    for (uint32_t item = 0; item < 0x40; ++item)
    {
        Machine m(bytes, wait_vblank, print, tile_swap);
        m.Run(code.routines.at("j_SetItemQuantity"), item, 14);
        maxima[item] = static_cast<uint8_t>(((m.Byte(INVENTORY + (item >> 1)) >> ((item & 1) ? 4 : 0)) & 0xF) - 1);
    }
    std::mt19937 rng(0x17E3);
    int ran = 0, refused = 0, timer_set = 0;
    const auto rules_ptr = status_rules ? &*status_rules : nullptr;
    for (const auto& [id, entry] : data->entries)
    {
        const auto item = static_cast<uint8_t>(id);
        if (const auto need = items::FindMissing(entry, data->module, program->capabilities))
        {
            // Refused whole: the menu's placeholder, nothing consumed or armed
            ++refused;
            auto state = StateFrom(Machine(bytes, 0, 0, 0));
            state->inventory.SetQuantity(item, 1);
            const int before = state->inventory.Quantity(item);
            items::ItemUseMenu use(program, item);
            Machine none(bytes, 0, 0, 0);
            RamWorld world(none);
            GameRandom random;
            CHECK_MSG(use.Tick(*state, world, random) == items::ItemUseMenu::Status::TEXT && !use.GetTextLiteral().empty(),
                      path + ": item " + std::to_string(id) + " shows the placeholder");
            use.TextDone();
            CHECK_MSG(use.Tick(*state, world, random) == items::ItemUseMenu::Status::DONE && use.GetResult() == items::UseResult::UNSUPPORTED &&
                          state->inventory.Quantity(item) == before && !use.PostArmed() &&
                          state->transient.item_being_used == item,
                      path + ": item " + std::to_string(id) + " refused, nothing done");
            continue;
        }
        ++ran;
        std::set<int64_t> rooms, flags, cells;
        if (entry.pre)
        {
            Collect(entry.pre->steps, rooms, flags, cells);
        }
        if (entry.post)
        {
            Collect(entry.post->steps, rooms, flags, cells);
        }
        for (const auto& [name, helper] : data->module.helpers)
        {
            Collect(helper.steps, rooms, flags, cells);
        }
        // The Key's: the door rooms and the floors' rooms, the door flags, the ground type aimed at the
        // doors' floors, the slots' X:Y and the ground word random
        const bool doors = (entry.pre && UsesDoors(entry.pre->steps)) || (entry.post && UsesDoors(entry.post->steps));
        if (doors)
        {
            rooms.insert(door_rooms.begin(), door_rooms.end());
            rooms.insert(floor_rooms.begin(), floor_rooms.end());
            flags.insert(door_flags.begin(), door_flags.end());
        }
        const std::vector<int64_t> room_list(rooms.begin(), rooms.end()), flag_list(flags.begin(), flags.end()),
            cell_list(cells.begin(), cells.end());
        for (int n = 0; n < cases; ++n)
        {
            Machine m(bytes, wait_vblank, print, tile_swap);
            const auto pick = [&](int range) { return static_cast<int>(rng() % static_cast<unsigned>(range)); };
            m.Write(RNG, 2, static_cast<uint32_t>(pick(0x10000)));
            m.Write(STATUS, 1, static_cast<uint32_t>(pick(0x20)));
            const int max = 0x100 * (1 + pick(99)) + (pick(4) == 0 ? pick(0x100) : 0);
            m.Write(MAX_HEALTH, 2, static_cast<uint32_t>(max));
            m.Write(HEALTH, 2, static_cast<uint32_t>(pick(4) == 0 ? max : pick(max + 1)));
            m.Write(GOLD, 2, static_cast<uint32_t>(pick(4) == 0 ? 0xFFF0 + pick(16) : pick(0x10000)));
            m.Write(GOLDEN_STATUE_TIMER, 2, static_cast<uint32_t>(pick(2) ? 0 : pick(0x10000)));
            const int count = pick(maxima[item] + 2); // stored count + 1, 0 never carried
            m.Write(INVENTORY + (item >> 1), 1, static_cast<uint32_t>(count << ((item & 1) ? 4 : 0)));
            for (const int64_t f : flag_list)
            {
                if (pick(2))
                {
                    m.Write(FLAGS + static_cast<uint32_t>(f >> 3), 1, m.Byte(FLAGS + static_cast<uint32_t>(f >> 3)) | (1u << (f & 7)));
                }
            }
            const int64_t room = !room_list.empty() && pick(4) != 0 ? room_list[static_cast<std::size_t>(pick(static_cast<int>(room_list.size())))] : pick(816);
            m.Write(CURRENT_ROOM, 2, static_cast<uint32_t>(room));
            const auto near = [&]
            {
                return !cell_list.empty() && pick(3) != 0 ? static_cast<int>(cell_list[static_cast<std::size_t>(pick(static_cast<int>(cell_list.size())))]) + pick(3) - 1
                                                          : pick(0x40);
            };
            m.Write(PLAYER_X, 1, static_cast<uint32_t>(near() & 0xFF));
            m.Write(PLAYER_Y, 1, static_cast<uint32_t>(near() & 0xFF));
            m.Write(FLOOR_HEIGHT, 1, static_cast<uint32_t>(pick(2) ? 0x20 : pick(0x100)));
            m.Write(GROUND_TYPE, 1, static_cast<uint32_t>(pick(0x40)));
            m.Write(SPRITE1, 2, 0xFFFF); // the sprite table's end
            if (doors)
            {
                // Half the time a door's floor or one next to it ($19-$1D, $25-$28), the doors' more
                // often; the height byte and the type's top bits random. Three times in four, a room
                // of that kind of door (a sprite door's or a tile swap's), or one with its floor but
                // no entry
                static constexpr uint8_t AIMED[] = {0x19, 0x1A, 0x1A, 0x1B, 0x1B, 0x1C, 0x1D, 0x25, 0x26, 0x26, 0x27, 0x27, 0x28};
                const int type = pick(2) ? AIMED[pick(static_cast<int>(sizeof(AIMED)))] : pick(0x40);
                m.Write(GROUND_HEIGHT, 2, static_cast<uint32_t>(pick(0x100) << 8 | pick(4) << 6 | type));
                std::vector<int64_t> kind = type == 0x26 || type == 0x27 ? sprite_rooms : swap_rooms;
                const std::vector<int64_t>& floors = type == 0x26 || type == 0x27 ? sprite_floor_rooms : swap_floor_rooms;
                kind.insert(kind.end(), floors.begin(), floors.end());
                if (!kind.empty() && pick(4) != 0)
                {
                    m.Write(CURRENT_ROOM, 2, static_cast<uint32_t>(kind[static_cast<std::size_t>(pick(static_cast<int>(kind.size())))]));
                }
                for (int slot = 0; slot < DOOR_SLOTS; ++slot)
                {
                    m.Write(SPRITE1 + static_cast<uint32_t>(slot) * SPRITE_SIZE, 2, static_cast<uint32_t>(pick(8) == 0 ? 0xFFFF : pick(0x10000)));
                }
                // Player_HeightmapOffset: a cell of g_HeightMap (even), a random word there
                const uint32_t cell = HEIGHTMAP + static_cast<uint32_t>(pick(0x800)) * 2;
                m.Write(HEIGHTMAP_OFFSET, 2, cell & 0xFFFF);
                m.Write(cell, 2, static_cast<uint32_t>(pick(0x10000)));
            }
            // AddStatusEffect's inputs: the counters, and the ring (none, or one of the wards)
            m.Write(POISON_STEPS, 1, static_cast<uint32_t>(pick(0x100)));
            m.Write(POISON_HITS_LEFT, 1, static_cast<uint32_t>(pick(0x10)));
            m.Write(PARALYSIS_TIMER, 2, static_cast<uint32_t>(pick(2) ? 0 : pick(0x10000)));
            m.Write(PARALYSIS_CHECKS, 1, static_cast<uint32_t>(pick(0x100)));
            if (status_rules && pick(3) == 0)
            {
                m.Write(EQUIPPED_RING, 1, pick(2) ? status_rules->poison_paralysis_ward_item : status_rules->ailment_ward_item);
            }
            // The engine's side first, from the same RAM
            auto state = StateFrom(m);
            RamWorld world(m, state.get(), rules_ptr, door_tables ? &*door_tables : nullptr);
            GameRandom random(m.Word(RNG));
            items::ItemUseMenu use(program, item);
            items::ItemUseMenu::Status status;
            while ((status = use.Tick(*state, world, random)) != items::ItemUseMenu::Status::DONE)
            {
                if (status == items::ItemUseMenu::Status::TEXT)
                {
                    world.out.texts.push_back(use.GetTextString().value_or(-1));
                    use.TextDone();
                    continue;
                }
                ++world.out.frames;
            }
            const items::UseResult result = use.GetResult();
            const bool engine_carry = result == items::UseResult::SUCCESS || result == items::UseResult::POST;
            const std::string what = path + ": item " + std::to_string(id) + " case " + std::to_string(n);
            if (!entry.pre)
            {
                continue;
            }
            if (world.unrun_inflict)
            {
                // No status rules (no archive): the game's AddStatusEffect can't be compared
                ++unrun_inflicts;
                continue;
            }
            if (world.unrun_door)
            {
                // No door tables (no archive): the game's can't be compared
                ++unrun_doors;
                continue;
            }
            inflicts += world.inflict_calls;
            const uint16_t timer_before = m.Word(GOLDEN_STATUE_TIMER);
            const int ground = m.Byte(GROUND_TYPE) & 0x3F;
            const bool sprite_floor = ground == 0x26 || ground == 0x27;
            const bool carry = m.Run(code.use_item, item);
            if (doors && sprite_floor)
            {
                ++(carry ? pre_unlockable : pre_locked_out);
            }
            timer_set += m.Word(GOLDEN_STATUE_TIMER) != timer_before;
            Compare(Read(m, item, carry), Read(*state, world, item, engine_carry), what + " Pre");
            // RunItemPostUse after it (any item: the scan matches g_ItemBeingUsed exactly)
            if (carry)
            {
                m.out = Outcome{};
                world.out = Outcome{};
                const std::vector<uint8_t> flags_before = Read(m, item, false).flags;
                m.Run(code.run_post_use, m.Byte(ITEM_BEING_USED));
                if (use.PostArmed())
                {
                    items::ItemPass post(*entry.post, IU::Context::POST, data->module, item);
                    while (post.Run(*state, world, random) != items::ItemPass::Status::DONE)
                    {
                        ++world.out.frames;
                    }
                }
                if (world.unrun_door)
                {
                    ++unrun_doors;
                    continue;
                }
                const Outcome game = Read(m, item, false);
                Compare(game, Read(*state, world, item, false), what + " Post");
                if (doors && sprite_floor)
                {
                    // UnlockDoor found the room's entry: its flag set
                    sprite_opened += game.flags != flags_before;
                }
                else if (doors)
                {
                    ++(game.swaps.empty() ? swap_missed : swap_opened);
                }
            }
        }
    }
    // EkeEkeHealthRecover alone (Friday's revive calls it too), over random maxima
    const uint32_t heal = code.fixed.at("EkeEkeHealthRecover").address;
    const auto helper = data->module.helpers.find("ekeeke_heal");
    CHECK_MSG(helper != data->module.helpers.end(), path + ": the ekeeke_heal helper");
    for (int n = 0; n < cases * 4 && helper != data->module.helpers.end(); ++n)
    {
        Machine m(bytes, wait_vblank, print, tile_swap);
        const auto max = static_cast<uint16_t>(rng() & 0xFFFF);
        m.Write(MAX_HEALTH, 2, max);
        m.Write(HEALTH, 2, static_cast<uint32_t>(rng() % (max + 1u)));
        auto state = StateFrom(m);
        IU::Pass pass;
        pass.steps = {IU::Step{}};
        pass.steps[0].kind = IU::Step::Kind::CALL;
        pass.steps[0].name = "ekeeke_heal";
        items::ItemPass run(pass, IU::Context::POST, data->module, 0);
        RamWorld world(m);
        GameRandom random;
        while (run.Run(*state, world, random) != items::ItemPass::Status::DONE)
        {
        }
        m.Run(heal, 0);
        CHECK_MSG(m.Word(HEALTH) == state->health, path + ": EkeEkeHealthRecover at max " + std::to_string(max) + ": game " +
                                                       std::to_string(m.Word(HEALTH)) + ", engine " + std::to_string(state->health));
    }
    // The Golden Statue runs (the sword charge reads its timer: PlayerActions), compared above
    CHECK_MSG(timer_set > 0, path + ": an item set g_GoldenStatueTimer (the Golden Statue run, not refused)");
    // The Death Statue inflicts (the status rules given): compared above
    CHECK_MSG(!status_rules || inflicts > 0, path + ": an item inflicted a status (the Death Statue run, not refused)");
    // The Key's ways all taken (the archive given): compared above
    CHECK_MSG(!door_tables || (pre_unlockable > 0 && pre_locked_out > 0 && sprite_opened > 0 && swap_opened > 0 && swap_missed > 0),
              path + ": the Key's ways all taken");
    std::printf("%s: %d items run (%d cases each), %d refused, the Golden Statue's timer set %d times, %d inflicts compared, %d cases "
                "not compared (an inflict without the archive's status rules); the Key (%zu door rooms, %zu with a door floor but no "
                "entry): on a sprite door's floor %d unlockable and %d not, %d sprite doors opened, %d tile-swap doors opened, %d "
                "tile-swap floors with no entry, %d cases not compared (a door without the archive's tables)\n",
                path.c_str(), ran, cases, refused, timer_set, inflicts, unrun_inflicts, door_rooms.size(), floor_rooms.size(), pre_unlockable,
                pre_locked_out, sprite_opened, swap_opened, swap_missed, unrun_doors);
}

} // namespace

int main(int argc, char** argv)
{
    int cases = 300;
    std::vector<std::pair<std::string, std::string>> roms; // (ROM, the archive before it or "")
    std::string archive;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--cases" && i + 1 < argc)
        {
            cases = std::stoi(argv[++i]);
        }
        else if (arg.size() > 4 && arg.compare(arg.size() - 4, 4, ".zip") == 0)
        {
            archive = arg;
        }
        else
        {
            roms.emplace_back(arg, archive);
            archive.clear();
        }
    }
    if (roms.empty() || !archive.empty())
    {
        std::printf("usage: item_use_oracle_test [--cases N] [ARCHIVE.zip] ROM [[ARCHIVE.zip] ROM]...\n");
        return 2;
    }
    for (const auto& [path, zip] : roms)
    {
        try
        {
            CheckRom(path, zip, cases);
        }
        catch (const std::exception& e)
        {
            ++failures;
            std::printf("FAIL %s: %s\n", path.c_str(), e.what());
        }
    }
    std::printf("%d checks passed, %d failed\n", checks - failures, failures);
    return failures == 0 ? 0 : 1;
}
