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
// The Lantern (ItemUseLantern's CheckIfRoomIsLit, run on the ROM over its own LightableRooms) runs on
// the rooms' lantern_flag of the archive the same way, its room a lightable one three times in four,
// their flags set or clear; without an archive it isn't compared either (counted).
// A Post's cutscene dialogue (the Short Cake's PostUseShortcake: GenerateRandomNumber, the flush,
// PlayCutsceneScript, then the effects) runs where the archive gives the dialogue scripts, as the
// game's program has it (main sets CUTSCENE_DIALOGUE with them; without an archive the item is
// checked refused): the game's PlayCutsceneScript and RunTextCmd run, but for the textbox's routines,
// stubbed as dialogue_oracle stubs them (tests/dialogue/DialogueCode.h's frames, on g_TextboxState's
// up bit: DisplayText recorded with the text items, the number and the voice, OpenTextbox,
// ClearTextbox, j_YesNoPrompt answered by the case's random answers; UpdateEkeEke nothing; the sound
// driver always ready); the engine's pass runs the engine's ScriptedCutsceneDialogue
// (src/cutscenes/ScriptedCutsceneDialogue.h) as the session's world gives it (ItemWorld's
// CutsceneDialogue), over a stub text with the same frames and records and a ScriptWorld on the pass's
// GameState and the same random numbers, with the text items, the number, the voice, the box's up bit
// and the latches random. Compared besides: the dialogue's records, the text items, the number, the
// voice, the up bit, g_YesNoPromptResult and g_RNG as each leaves them.
// The Einstein Whistle (PostUseEinsteinWhistle) runs with them (its dialogue needs the archive too):
// WarpToRoom, which its two room loads are, has its four calls stubbed (the fades and the load) and is
// recorded with the RAM the handler has written by then (g_CurrentRoom, the player's X:Y:SubX:SubY
// long, IF_NO_DRAW, flag $130), the engine's side recording its world's fade and room load the same
// way, no frame taken by either; its CheckBell runs, the engine's items::CheckBell beside it, the
// Bell's count random (never carried, none left, some) and the sprites random (items and chests, Life
// Stocks among them, parked ones, the list's end anywhere), the chime compared with the other sounds.
// The Bell's own use (CheckForLifestock) has the same sprites. g_BGM is random and the SND_LoadFromD0 that sends it again recorded as d0's byte; the room,
// the long and the bit are compared as each leaves them too.
//
// Usage: item_use_oracle_test [--cases N] [--seed N] [ARCHIVE.zip] ROM [[ARCHIVE.zip] ROM]...
#include "AssetSource.h"
#include "combat/CombatRules.h"
#include "combat/Status.h"
#include "conditions/m68k/Cpu.h"

#include "dialogue/DialogueCode.h"

#include "Player.h"
#include "cutscenes/ScriptedCutsceneDialogue.h"
#include "dialogue/ScriptRunner.h"
#include "dialogue/TextPrinter.h"
#include "items/ItemUseRunner.h"
#include "items/LifeStock.h"
#include "state/GameRules.h"
#include "state/GameState.h"

#include <landstalker/items/ItemUseCode.h>
#include <landstalker/main/Rom.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <functional>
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
// The dialogue's (as dialogue_oracle's)
constexpr uint32_t TALK_SFX = 0xFF1154, BGM = 0xFF1156, TEXT_ITEMS = 0xFF1196, ORIGINAL_ROOM = 0xFF1206, NUMBER = 0xFF1878,
                   TEXTBOX_STATE = 0xFF1902, SHOP_ITEM = 0xFF1903, YES_NO = 0xFF1904, PROGRESS = 0xFF1906, PROGRESS_FLOOR = 0xFF190E,
                   PENDING_CUTSCENE = 0xFF1926, Z80_READY = 0xA01303, INTERACT_FLAGS = 0x0C, DIALOGUE = 0x3A;
constexpr int IF_TALKABLE = 4;
// The room loads' (the Einstein Whistle's)
constexpr uint32_t PLAYER_INTERACT_FLAGS = PLAYER_X + INTERACT_FLAGS;
constexpr int IF_NO_DRAW = 6;
constexpr uint16_t WHISTLE_USED = 0x130;
// The slots whose X:Y words are compared: every one FindNextRoomFlagMatch can name (byte 3 & $1F)
constexpr int DOOR_SLOTS = 32;
// A sprite's graphic and what an item or a chest holds (GoldOrChestContents), SpriteB_Item and
// SpriteB_Chest (sprites.inc), and ITM_LIFESTOCK
constexpr uint32_t SPRITE_GRAPHIC = 0x0B, CONTENTS = 0x36;
constexpr uint8_t ITEM_GRAPHIC = 0x23, CHEST_GRAPHIC = 0x24, LIFE_STOCK = 0x3E;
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
    // A cutscene dialogue's: its records (TextRecord's), then (compared when one ran) what the text
    // and the script RAM hold after it
    std::vector<std::string> dialogue;
    std::array<uint16_t, 4> text_items{};
    uint32_t number = 0;
    uint8_t talk_sfx = 0, box_up = 0, yes_no = 0;
    uint16_t rng = 0;
    // The room loads (WarpRecord's), and what the handler's writes around them leave
    std::vector<std::string> warps;
    uint16_t room = 0;
    uint32_t position = 0;
    bool no_draw = false;
};

// A WarpToRoom's record: the RAM as it is called
std::string WarpRecord(uint16_t room, uint32_t position, bool no_draw, bool whistle_used)
{
    char b[96];
    std::snprintf(b, sizeof(b), "room %u at %08X%s%s", room, position, no_draw ? " hidden" : "", whistle_used ? " $130" : "");
    return b;
}

// A DisplayText's record (its string, and the text items, the number and the voice it prints with),
// OpenTextbox's, ClearTextbox's (whether the box was up) and a prompt's (the answer)
std::string TextRecord(uint32_t id, const std::array<uint16_t, 4>& items, uint32_t number, uint8_t sfx)
{
    char b[96];
    std::snprintf(b, sizeof(b), "text %X [%X %X %X %X #%u v%X]", id, items[0], items[1], items[2], items[3], number, sfx);
    return b;
}

std::string Join(const std::vector<int>& v)
{
    std::string s;
    for (const int x : v)
    {
        s += (s.empty() ? "" : " ") + std::to_string(x);
    }
    return "[" + s + "]";
}

std::string Join(const std::vector<std::string>& v)
{
    std::string s;
    for (const std::string& x : v)
    {
        s += (s.empty() ? "" : ", ") + x;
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
        if (text && address == Z80_READY)
        {
            return 1; // (The sound driver ready: RestoreBGM's wait, the engine's MusicReady)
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
            if (text && TextStub(cpu))
            {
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
            if (warp_to_room && cpu.pc == warp_to_room)
            {
                // bsr.w FadeOutToDarkness, bsr.w LookupWarpDestination, clr.b d0, bsr.w LoadRoom_0,
                // bsr.w InitRoomDisplayAndFadeIn: passed over, to its bra.w CheckBell
                constexpr uint32_t CALLS = 18;
                if (Word(cpu.pc) != 0x6100 || Word(cpu.pc + CALLS) != 0x6000)
                {
                    throw m68k::Error(cpu.pc, "WarpToRoom isn't the code this test knows");
                }
                out.warps.push_back(WarpRecord(Word(CURRENT_ROOM), Read(PLAYER_X, 4), (Byte(PLAYER_INTERACT_FLAGS) >> IF_NO_DRAW) & 1,
                                               (Byte(FLAGS + (WHISTLE_USED >> 3)) >> (WHISTLE_USED & 7)) & 1));
                cpu.pc += CALLS;
                continue;
            }
            if (Word(cpu.pc) == 0x4E40) // trap #0; dc.w sound
            {
                // (As dialogue_oracle and the engine's ScriptWorld::Sound have it, and the whistle's
                // restart of g_BGM: SND_LoadFromD0's d0 byte)
                const uint16_t sound = Word(cpu.pc + 2);
                out.sounds.push_back(sound == 0xFFFF ? static_cast<int>(cpu.d[0] & 0xFF) : sound);
                cpu.pc += 4;
                continue;
            }
            cpu.Step();
        }
        return cpu.Flag(m68k::CCR_C);
    }

    // (A cutscene dialogue's case) The textbox's routines, stubbed as dialogue_oracle stubs them
    // (DialogueCode.h's frames, on g_TextboxState's up bit) and recorded, the prompts answered from
    // answers (No past them), UpdateEkeEke nothing inside the dialogue: true if pc is one. Also
    // follows PlayCutsceneScript's call (in_dialogue).
    bool TextStub(m68k::Cpu& cpu)
    {
        const uint32_t pc = cpu.pc;
        if (in_dialogue && pc == dialogue_return && cpu.a[7] == dialogue_sp + 4)
        {
            in_dialogue = false;
        }
        if (!in_dialogue && pc == play_cutscene)
        {
            in_dialogue = true;
            dialogue_sp = cpu.a[7];
            dialogue_return = Read(cpu.a[7], 4);
            return false;
        }
        const bool up = (Byte(TEXTBOX_STATE) & 1) != 0;
        const auto set_up = [&](bool u) { Write(TEXTBOX_STATE, 1, u ? (Byte(TEXTBOX_STATE) | 1u) : (Byte(TEXTBOX_STATE) & ~1u)); };
        if (pc == text->display_text)
        {
            const std::array<uint16_t, 4> items{Word(TEXT_ITEMS), Word(TEXT_ITEMS + 2), Word(TEXT_ITEMS + 4), Word(TEXT_ITEMS + 6)};
            out.dialogue.push_back(TextRecord(cpu.d[0] & 0xFFFF, items, Read(NUMBER, 4), Byte(TALK_SFX)));
            out.frames += (up ? 0 : dialogue_code::LOAD_TEXTBOX_FRAMES) + dialogue_code::DISPLAY_FRAMES;
            set_up(true);
        }
        else if (pc == text->open_textbox)
        {
            out.dialogue.push_back("open");
            out.frames += dialogue_code::OPEN_FRAMES;
        }
        else if (pc == text->clear_textbox)
        {
            out.dialogue.push_back(up ? "clear (up)" : "clear (down)");
            if (up)
            {
                out.frames += dialogue_code::CLEAR_FRAMES;
                set_up(false);
            }
        }
        else if (pc == text->yes_no)
        {
            const bool yes = asked < answers.size() && answers[asked];
            ++asked;
            out.dialogue.push_back(yes ? "prompt Yes" : "prompt No");
            out.frames += dialogue_code::PROMPT_FRAMES;
            cpu.sr = static_cast<uint16_t>(yes ? (cpu.sr | m68k::CCR_C) : (cpu.sr & ~m68k::CCR_C));
        }
        else if (!(in_dialogue && pc == text->update_ekeeke))
        {
            return false;
        }
        cpu.pc = cpu.Pop(4);
        return true;
    }

    Outcome out;
    std::vector<uint8_t> ram = std::vector<uint8_t>(0x10000, 0);
    // (A cutscene dialogue's case) The dialogue's routines (none: not one), PlayCutsceneScript's
    // thunk, and the prompts' answers
    const dialogue_code::Code* text = nullptr;
    uint32_t play_cutscene = 0;
    uint32_t warp_to_room = 0; // (The whistle's) WarpToRoom, recorded (0: not one)
    std::vector<bool> answers;
    std::size_t asked = 0;
    bool in_dialogue = false;
    uint32_t dialogue_sp = 0, dialogue_return = 0;

private:
    const std::vector<uint8_t>& rom;
    m68k::Program program;
    uint32_t wait_vblank, print, tile_swap;
};

// The engine's side: the world from the same RAM
// The archive's door tables, by room (GetRoom's entity_flags and tile_swap_flags), and the flags of the
// rooms the Lantern lights
struct DoorTables
{
    std::map<uint16_t, RoomEntityFlags> sprite;
    std::map<uint16_t, RoomTileSwapFlags> tile_swap;
    std::map<uint16_t, uint16_t> lantern;
};

class RamWorld : public items::ItemWorld, public items::ItemRoomLoads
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
        room = m.Word(CURRENT_ROOM);
        position = static_cast<uint32_t>(m.Word(PLAYER_X) << 16 | m.Word(PLAYER_X + 2));
        no_draw = (m.Byte(PLAYER_INTERACT_FLAGS) >> IF_NO_DRAW) & 1;
    }
    uint16_t GetRoom() const override { return room; }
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
    // The session's scan (RoomItemWorld's), over the RAM's sprites
    bool LifeStockNearby(uint8_t item, int slots) const override
    {
        SpriteList bodies(1);
        for (uint32_t slot = 0; slot < static_cast<uint32_t>(DOOR_SLOTS); ++slot)
        {
            const uint32_t sprite = SPRITE1 + slot * SPRITE_SIZE;
            SpriteBody body;
            body.list_end = (m.Byte(sprite) & 0x80) != 0;
            body.parked = m.Byte(sprite) == 0x7F ? SpriteBody::Parked::X : SpriteBody::Parked::NO;
            body.graphic = m.Byte(sprite + SPRITE_GRAPHIC);
            body.gold = m.Byte(sprite + CONTENTS);
            bodies.push_back(body);
        }
        return items::LifeStockAmong(bodies, DOOR_SLOTS, ITEM_GRAPHIC, CHEST_GRAPHIC, item, slots);
    }
    // g_CurrentRoom's entry in LightableRooms, as the archive has it
    std::optional<uint16_t> LanternFlag() const override
    {
        if (!doors)
        {
            unrun_lantern = true;
            return std::nullopt;
        }
        const auto it = doors->lantern.find(GetRoom());
        return it == doors->lantern.end() ? std::nullopt : std::optional(it->second);
    }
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
    // The cutscene dialogue the case gives (DialogueSide's), as the session's world gives its own
    cutscene::CutsceneDialogue* CutsceneDialogue() override { return dialogue; }
    cutscene::CutsceneDialogue* dialogue = nullptr;
    // The room loads, on this world's copy of the RAM: recorded as the game's WarpToRoom is, no frame
    // taken; each load after its fade, each CheckBell after its load
    items::ItemRoomLoads* RoomLoads() override { return this; }
    uint32_t PlayerPosition() const override { return position; }
    void SetRoom(uint16_t to) override { room = to; }
    void SetPlayerCell(uint8_t x, uint8_t y) override { position = static_cast<uint32_t>(x << 8 | y) << 16 | (position & 0xFFFF); }
    void SetPlayerPosition(uint32_t to) override { position = to; }
    void SetPlayerNoDraw(bool on) override { no_draw = on; }
    int FadeOut() override
    {
        warp_parts += 'f';
        return 0;
    }
    int LoadRoom() override
    {
        warp_parts += 'l';
        out.warps.push_back(WarpRecord(room, position, no_draw, state && state->flags.IsSet(WHISTLE_USED)));
        return 0;
    }
    void CheckBell() override
    {
        warp_parts += 'b';
        const std::size_t before = out.sounds.size();
        items::CheckBell(*module, state->inventory, bell_item, *this);
        ++(out.sounds.size() > before ? bells_rung : state->inventory.HasCarried(bell_item) ? bells_quiet : bells_none);
    }
    // (The whistle's) CheckForLifestock's values and the Bell, as the archive has them; its ways
    const IU::Module* module = nullptr;
    uint8_t bell_item = 0;
    int bells_rung = 0, bells_quiet = 0, bells_none = 0;
    void RestartBgm() override { out.sounds.push_back(m.Byte(BGM)); }
    std::string warp_parts; // "flb" for each WarpToRoom
    uint16_t room = 0;
    uint32_t position = 0;
    bool no_draw = false;
    Outcome out;
    bool unrun_inflict = false; // an inflict with no status rules (no archive)
    mutable bool unrun_door = false; // a door with no tables (no archive)
    mutable bool unrun_lantern = false; // the Lantern likewise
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

// (A cutscene dialogue's case) The engine's textbox: dialogue_oracle's stub text (DialogueCode.h's
// frames), its text items, number, voice and up bit from the case's RAM, recording as the game's
// side does (Machine::TextStub), the prompts answered from the same answers
class RecordingText : public dialogue::ScriptText
{
public:
    RecordingText(const Machine& m, std::vector<std::string>& records_in, std::vector<bool> answers_in)
        : records(records_in), answers(std::move(answers_in))
    {
        for (unsigned int k = 0; k < 4; ++k)
        {
            items[k] = m.Word(TEXT_ITEMS + 2 * k);
        }
        number = static_cast<uint32_t>(m.Word(NUMBER) << 16 | m.Word(NUMBER + 2));
        sfx = m.Byte(TALK_SFX);
        up = (m.Byte(TEXTBOX_STATE) & 1) != 0;
    }
    std::array<uint16_t, 4> items{};
    uint32_t number = 0;
    uint8_t sfx = 0;
    bool up = false;

    void SetTextItem(unsigned int slot, uint16_t value) override { items.at(slot) = value; }
    void SetNumber(uint32_t value) override { number = value; }
    void SetTalkSound(uint8_t value) override { sfx = value; }
    uint16_t GetTextItem(unsigned int slot) const override { return items.at(slot); }
    uint32_t GetNumber() const override { return number; }
    uint8_t GetTalkSound() const override { return sfx; }
    void OpenTextbox() override
    {
        records.push_back("open");
        pending += dialogue_code::OPEN_FRAMES;
    }
    void ClearTextbox() override
    {
        records.push_back(up ? "clear (up)" : "clear (down)");
        if (up)
        {
            pending += dialogue_code::CLEAR_FRAMES;
            up = false;
        }
    }
    void DisplayText(uint16_t id) override
    {
        records.push_back(TextRecord(id, items, number, sfx));
        pending += (up ? 0 : dialogue_code::LOAD_TEXTBOX_FRAMES) + dialogue_code::DISPLAY_FRAMES;
        up = true;
    }
    void Wait(int frames) override { pending += frames; }
    void YesNo() override
    {
        answer = asked < answers.size() && answers[asked];
        ++asked;
        records.push_back(*answer ? "prompt Yes" : "prompt No");
        pending += dialogue_code::PROMPT_FRAMES;
    }
    std::optional<bool> TakeAnswer() override
    {
        const std::optional<bool> a = answer;
        answer.reset();
        return a;
    }
    bool Busy() const override { return pending > 0; }
    bool Step(const dialogue::TextPad&) override
    {
        if (pending > 0)
        {
            --pending;
            return true;
        }
        return false;
    }
    void SetUpTextbox() override { pending += dialogue_code::SET_UP_TEXTBOX_FRAMES; }
    void SetUpTextDisplay() override { pending += dialogue_code::SET_UP_TEXT_DISPLAY_FRAMES; }
    void SetNumberNow(uint32_t value) override { number = value; }
    void ResetTextboxState() override { up = false; }
    void Abort() override
    {
        pending = 0;
        up = false;
        answer.reset();
    }
    std::optional<dialogue::TextPad> LastPad() const override { return std::nullopt; }
    void ForgetPad() override {}

private:
    std::vector<std::string>& records;
    std::vector<bool> answers;
    std::size_t asked = 0;
    int pending = 0;
    std::optional<bool> answer;
};

// (A cutscene dialogue's case) The engine's ScriptWorld, as the session's: the pass's GameState and
// random numbers, the script RAM (the latches, the progress bytes) from the case's RAM, the room's
// speakers and sprites read from it, the voices and prices from the archive, the sounds the pass's
class ScriptRamWorld : public dialogue::ScriptWorld
{
public:
    ScriptRamWorld(const Machine& m_in, GameState& state_in, GameRandom& random_in, const AssetSource& assets_in, std::vector<int>& sounds_in,
                   dialogue::Capabilities capabilities_in)
        : m(m_in), state(state_in), random(random_in), assets(assets_in), sounds(sounds_in), capabilities(capabilities_in)
    {
        ram.yes_no = m.Byte(YES_NO);
        ram.pending_cutscene = m.Word(PENDING_CUTSCENE);
        ram.shop_item = m.Byte(SHOP_ITEM);
        ram.no_money = (m.Byte(TEXTBOX_STATE) & 2) != 0;
        for (uint32_t i = 0; i < 8; ++i)
        {
            ram.progress[i] = m.Byte(PROGRESS + i);
            ram.progress_floor[i] = m.Byte(PROGRESS_FLOOR + i);
        }
    }
    dialogue::ScriptRam ram;

    GameState& State() override { return state; }
    dialogue::ScriptRam& Ram() override { return ram; }
    void Sound(uint16_t command) override { sounds.push_back(command); }
    uint8_t Bgm() const override { return m.Byte(BGM); }
    bool MusicReady() override { return true; }
    std::optional<std::vector<uint16_t>> RoomCharacters() override { return assets.GetRoomCharacters(m.Word(ORIGINAL_ROOM)); }
    std::optional<uint8_t> SpeakerSprite(uint8_t slot) override
    {
        // GetSpeakerSpriteId: the first of the 15 sprites from Sprite1 that is talkable and has the slot
        for (uint32_t k = 0; k < 15; ++k)
        {
            const uint32_t sprite = SPRITE1 + SPRITE_SIZE * k;
            if ((m.Byte(sprite + INTERACT_FLAGS) >> IF_TALKABLE & 1) && (m.Byte(sprite + DIALOGUE) >> 2) == slot)
            {
                return static_cast<uint8_t>(m.Word(sprite + DIALOGUE) & 0x3FF & 0xFF);
            }
        }
        return std::nullopt;
    }
    uint8_t SpriteTalkSfx(uint8_t sprite) override
    {
        const auto& types = assets.GetEntityTypes();
        const auto t = types.find(sprite);
        return t != types.end() ? t->second.talk_sfx : 0;
    }
    uint8_t SpecialCharacterSfx(uint16_t index) override { return assets.GetTalkSoundEffect(static_cast<uint16_t>(1000 + index)); }
    uint16_t Random(uint16_t range) override { return static_cast<uint16_t>(random.Next(range)); }
    uint16_t ItemPrice(uint8_t item) override
    {
        const auto& types = assets.GetEntityTypes();
        const auto mask = assets.GetActionRules().shop.item_mask;
        const auto t = types.find(static_cast<uint16_t>(assets.GetEntitySpawnRules().first_item_type + (item & mask)));
        return t != types.end() && t->second.item_properties ? t->second.item_properties->price : 0;
    }
    std::optional<uint16_t> LifeStockSoldFlag() override { return std::nullopt; }
    dialogue::Capabilities GetCapabilities() const override { return capabilities; }
    // (No set piece: no post-use dialogue reaches one; one would be refused, and fail)
    bool StepSetPiece(const dialogue::SetPiece&, int) override { return false; }

private:
    const Machine& m;
    GameState& state;
    GameRandom& random;
    const AssetSource& assets;
    std::vector<int>& sounds;
    dialogue::Capabilities capabilities;
};

// (A cutscene dialogue's case) What the engine's side runs it with, as the session's CutsceneBox
struct DialogueSide
{
    DialogueSide(const Machine& m, GameState& state, GameRandom& random, const AssetSource& assets, const dialogue::GainItemRules& gain,
                 dialogue::Capabilities capabilities, RamWorld& world, std::vector<bool> answers)
        : text(m, world.out.dialogue, std::move(answers)), script(m, state, random, assets, world.out.sounds, capabilities),
          box(assets.GetDialogue(), gain, text, script)
    {
        world.dialogue = &box;
    }
    RecordingText text;
    ScriptRamWorld script;
    cutscene::ScriptedCutsceneDialogue box;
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
    o.room = m.Word(CURRENT_ROOM);
    o.position = static_cast<uint32_t>(m.Word(PLAYER_X) << 16 | m.Word(PLAYER_X + 2));
    o.no_draw = (m.Byte(PLAYER_INTERACT_FLAGS) >> IF_NO_DRAW) & 1;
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
    o.room = w.room;
    o.position = w.position;
    o.no_draw = w.no_draw;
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
    same(game.warps == engine.warps, "room loads", Join(game.warps), Join(engine.warps));
    same(game.room == engine.room, "g_CurrentRoom", std::to_string(game.room), std::to_string(engine.room));
    same(game.position == engine.position, "the player's X:Y:SubX:SubY", std::to_string(game.position), std::to_string(engine.position));
    same(game.no_draw == engine.no_draw, "IF_NO_DRAW", std::to_string(game.no_draw), std::to_string(engine.no_draw));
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

// Whether the steps light the room (the Lantern's)
bool UsesLantern(const std::vector<IU::Step>& steps)
{
    return std::any_of(steps.begin(), steps.end(), [](const IU::Step& s)
                       { return s.kind == IU::Step::Kind::LIGHT_ROOM || UsesLantern(s.then) || UsesLantern(s.otherwise); });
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

// Whether the steps load rooms (the Einstein Whistle's)
bool UsesRoomLoads(const std::vector<IU::Step>& steps)
{
    return std::any_of(steps.begin(), steps.end(), [](const IU::Step& s)
                       { return s.kind == IU::Step::Kind::LOAD_ROOM || UsesRoomLoads(s.then) || UsesRoomLoads(s.otherwise); });
}

// Whether the steps play a cutscene dialogue (the Short Cake's, the Einstein Whistle's)
bool UsesDialogue(const std::vector<IU::Step>& steps)
{
    return std::any_of(steps.begin(), steps.end(), [](const IU::Step& s)
                       { return s.kind == IU::Step::Kind::DIALOGUE || UsesDialogue(s.then) || UsesDialogue(s.otherwise); });
}

// Whether the test is CheckForLifestock's
bool UsesLifeStock(const std::vector<IU::Step>& steps)
{
    const std::function<bool(const IU::Test&)> uses = [&uses](const IU::Test& t)
    { return t.kind == IU::Test::Kind::LIFE_STOCK_NEARBY || std::any_of(t.children.begin(), t.children.end(), uses); };
    return std::any_of(steps.begin(), steps.end(), [&uses](const IU::Step& s)
                       { return std::any_of(s.test.begin(), s.test.end(), uses) || UsesLifeStock(s.then) || UsesLifeStock(s.otherwise); });
}

// (A cutscene dialogue's case) What the dialogue leaves, the game's from its RAM
void ReadDialogue(const Machine& m, Outcome& o)
{
    for (unsigned int k = 0; k < 4; ++k)
    {
        o.text_items[k] = m.Word(TEXT_ITEMS + 2 * k);
    }
    o.number = static_cast<uint32_t>(m.Word(NUMBER) << 16 | m.Word(NUMBER + 2));
    o.talk_sfx = m.Byte(TALK_SFX);
    o.box_up = m.Byte(TEXTBOX_STATE) & 1;
    o.yes_no = m.Byte(YES_NO);
    o.rng = m.Word(RNG);
}

// The engine's, from its text, script RAM and random numbers
void ReadDialogue(const DialogueSide& side, const GameRandom& random, Outcome& o)
{
    o.text_items = side.text.items;
    o.number = side.text.number;
    o.talk_sfx = side.text.sfx;
    o.box_up = side.text.up ? 1 : 0;
    o.yes_no = side.script.ram.yes_no;
    o.rng = random.GetSeed();
}

void CompareDialogue(const Outcome& game, const Outcome& engine, const std::string& what)
{
    const auto same = [&](bool ok, const std::string& field, const std::string& g, const std::string& e)
    { CHECK_MSG(ok, what + ": " + field + " game " + g + ", engine " + e); };
    const auto join = [](const std::vector<std::string>& v)
    {
        std::string out;
        for (const std::string& x : v)
        {
            out += (out.empty() ? "" : ", ") + x;
        }
        return out;
    };
    same(game.dialogue == engine.dialogue, "dialogue", join(game.dialogue), join(engine.dialogue));
    same(game.text_items == engine.text_items, "text items", std::to_string(game.text_items[0]), std::to_string(engine.text_items[0]));
    same(game.number == engine.number, "g_PrintNumericDwordValue", std::to_string(game.number), std::to_string(engine.number));
    same(game.talk_sfx == engine.talk_sfx, "the voice", std::to_string(game.talk_sfx), std::to_string(engine.talk_sfx));
    same(game.box_up == engine.box_up, "the box's up bit", std::to_string(game.box_up), std::to_string(engine.box_up));
    same(game.yes_no == engine.yes_no, "g_YesNoPromptResult", std::to_string(game.yes_no), std::to_string(engine.yes_no));
    same(game.rng == engine.rng, "g_RNG", std::to_string(game.rng), std::to_string(engine.rng));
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

void CheckRom(const std::string& path, const std::string& archive, int cases, uint32_t seed)
{
    // The archive's status rules (combat.yaml), for an inflict; the rings they name among the inputs
    std::optional<combat::StatusRules> status_rules;
    if (!archive.empty())
    {
        const auto assets = OpenAssetSource(archive);
        status_rules = combat::MakeStatusRules(assets->GetCombatRules());
    }
    int unrun_inflicts = 0, inflicts = 0, unrun_doors = 0, unrun_lanterns = 0;
    // The Lantern's outcomes, as the game took them: its flag set, set already, not a room it lights
    int lantern_lit = 0, lantern_already = 0, lantern_elsewhere = 0;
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
            if (room.info.lantern_flag)
            {
                door_tables->lantern[index] = *room.info.lantern_flag;
            }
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
    // A Post's cutscene dialogue: with the archive's dialogue scripts, as main's program (and the
    // game's routines to stub, the gain rules, the dialogue capabilities the session gives)
    std::shared_ptr<const AssetSource> dialogue_assets;
    std::optional<dialogue_code::Code> text_code;
    dialogue::GainItemRules gain;
    dialogue::Capabilities dialogue_capabilities;
    uint32_t play_cutscene = 0;
    uint8_t bell_item = 0;
    if (!archive.empty())
    {
        dialogue_assets = OpenAssetSource(archive);
        bell_item = dialogue_assets->GetActionRules().room_change.bell_item;
        CHECK_MSG(dialogue_assets->GetDialogueError().empty(), path + ": the archive's dialogue reads: " + dialogue_assets->GetDialogueError());
        if (dialogue_assets->GetDialogueError().empty())
        {
            program->capabilities.set(static_cast<std::size_t>(items::Capability::CUTSCENE_DIALOGUE));
            text_code = dialogue_code::FindCode(bytes, rom);
            gain = dialogue::MakeGainItemRules(dialogue_assets->GetActionRules().gain_item);
            const auto& dialogue_data = dialogue_assets->GetDialogue();
            if (!dialogue_data.item_articles.empty())
            {
                dialogue_capabilities.set(static_cast<std::size_t>(dialogue::Capability::ITEM_ARTICLES));
                if (!dialogue_data.item_found_offsets.empty())
                {
                    dialogue_capabilities.set(static_cast<std::size_t>(dialogue::Capability::ITEM_FOUND_STRING));
                }
            }
            play_cutscene = code.routines.at("j_PlayCutsceneScript");
        }
    }
    int dialogues = 0, whistles = 0, bells_rung = 0, bells_quiet = 0, bells_none = 0;
    std::set<std::string> whistle_ways;
    std::set<std::string> dialogue_ways; // The strings the dialogues showed, each different run of them
    // The maxima: SetItemQuantity(item, 14), clamped
    maxima.assign(0x40, 0);
    for (uint32_t item = 0; item < 0x40; ++item)
    {
        Machine m(bytes, wait_vblank, print, tile_swap);
        m.Run(code.routines.at("j_SetItemQuantity"), item, 14);
        maxima[item] = static_cast<uint8_t>(((m.Byte(INVENTORY + (item >> 1)) >> ((item & 1) ? 4 : 0)) & 0xF) - 1);
    }
    std::mt19937 rng(0x17E3 ^ seed);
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
        // The Lantern's: the rooms it lights and their flags
        const bool lights = entry.pre && UsesLantern(entry.pre->steps);
        if (lights && door_tables)
        {
            for (const auto& [index, flag] : door_tables->lantern)
            {
                rooms.insert(index);
                flags.insert(flag);
            }
        }
        // The Einstein Whistle's: aimed at the Pre's room and window half the time, the sub-positions,
        // IF_NO_DRAW and g_BGM random
        const bool loads = entry.post && UsesRoomLoads(entry.post->steps);
        const bool scans = loads || (entry.pre && UsesLifeStock(entry.pre->steps));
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
            if (scans)
            {
                // Up to 20 sprites, one in six parked, items and chests among them, some Life Stocks
                const int sprites = pick(21);
                for (int slot = 0; slot <= sprites; ++slot)
                {
                    const uint32_t sprite = SPRITE1 + static_cast<uint32_t>(slot) * SPRITE_SIZE;
                    const int x = pick(6) == 0 ? 0x7F : pick(0x7F);
                    m.Write(sprite, 2, slot == sprites ? 0xFFFF : static_cast<uint32_t>(x << 8 | pick(0x100)));
                    const int graphic = pick(4);
                    m.Write(sprite + SPRITE_GRAPHIC, 1, graphic == 0 ? ITEM_GRAPHIC : graphic == 1 ? CHEST_GRAPHIC : static_cast<uint32_t>(pick(0x100)));
                    m.Write(sprite + CONTENTS, 1, pick(5) == 0 ? LIFE_STOCK : static_cast<uint32_t>(pick(0x100)));
                }
            }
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
            if (loads)
            {
                if (pick(2))
                {
                    m.Write(CURRENT_ROOM, 2, 564);
                    m.Write(PLAYER_X, 2, static_cast<uint32_t>((0x2F + pick(4)) << 8 | (0x1E + pick(4))));
                }
                m.Write(PLAYER_X + 2, 2, static_cast<uint32_t>(pick(0x10000)));
                m.Write(PLAYER_INTERACT_FLAGS, 1, static_cast<uint32_t>(pick(0x100)));
                m.Write(BGM, 1, static_cast<uint32_t>(pick(0x100)));
                m.warp_to_room = code.routines.at("WarpToRoom");
                // The Bell's stored count (0 never carried), a nibble of its byte
                const int bell = pick(3) == 0 ? 0 : 1 + pick(maxima[bell_item] + 1);
                const uint32_t at = INVENTORY + (bell_item >> 1);
                m.Write(at, 1, static_cast<uint32_t>((m.Byte(at) & ((bell_item & 1) ? 0x0F : 0xF0)) | bell << ((bell_item & 1) ? 4 : 0)));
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
            // A cutscene dialogue's inputs: the text items, the number, the voice, the box's state
            // (its up bit, the no-money bit), the latches, the prompts' answers, all random; the
            // room's speakers g_OriginalRoom's
            const bool talks = entry.post && UsesDialogue(entry.post->steps) && text_code;
            std::vector<bool> answers;
            if (talks)
            {
                for (uint32_t k = 0; k < 4; ++k)
                {
                    m.Write(TEXT_ITEMS + 2 * k, 2, static_cast<uint32_t>(pick(2) ? pick(0x40) : pick(0x10000)));
                }
                m.Write(NUMBER, 4, static_cast<uint32_t>(pick(0x10000)) << 16 | static_cast<uint32_t>(pick(0x10000)));
                m.Write(TALK_SFX, 1, static_cast<uint32_t>(pick(0x100)));
                m.Write(TEXTBOX_STATE, 1, static_cast<uint32_t>(pick(4)));
                m.Write(YES_NO, 1, static_cast<uint32_t>(pick(2) ? 0xFF : 0));
                m.Write(ORIGINAL_ROOM, 2, m.Word(CURRENT_ROOM));
                for (int k = 0; k < 4; ++k)
                {
                    answers.push_back(pick(2) != 0);
                }
                m.text = &*text_code;
                m.play_cutscene = play_cutscene;
                m.answers = answers;
            }
            // The engine's side first, from the same RAM
            auto state = StateFrom(m);
            RamWorld world(m, state.get(), rules_ptr, door_tables ? &*door_tables : nullptr);
            world.module = &data->module;
            world.bell_item = bell_item;
            GameRandom random(m.Word(RNG));
            std::optional<DialogueSide> side;
            if (talks)
            {
                side.emplace(m, *state, random, *dialogue_assets, gain, dialogue_capabilities, world, answers);
            }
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
            if (world.unrun_lantern)
            {
                // No lantern flags (no archive): CheckIfRoomIsLit can't be compared
                ++unrun_lanterns;
                continue;
            }
            inflicts += world.inflict_calls;
            const uint16_t timer_before = m.Word(GOLDEN_STATUE_TIMER);
            const int ground = m.Byte(GROUND_TYPE) & 0x3F;
            const bool sprite_floor = ground == 0x26 || ground == 0x27;
            const bool carry = m.Run(code.use_item, item);
            if (lights)
            {
                ++(carry ? lantern_lit : door_tables->lantern.count(static_cast<uint16_t>(room)) ? lantern_already : lantern_elsewhere);
            }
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
                    // (The pad nothing: the stub text reads none)
                    while (post.Run(*state, world, random, Joypad{}) != items::ItemPass::Status::DONE)
                    {
                        ++world.out.frames;
                    }
                    CHECK_MSG(post.GetResult() != items::UseResult::FAULT, what + " Post: no fault");
                }
                if (world.unrun_door)
                {
                    ++unrun_doors;
                    continue;
                }
                Outcome game = Read(m, item, false);
                Outcome engine = Read(*state, world, item, false);
                if (side)
                {
                    ++dialogues;
                    std::string shown;
                    for (const std::string& record : game.dialogue)
                    {
                        shown += record.compare(0, 5, "text ") == 0 ? record.substr(0, record.find(' ', 5)) + ";" : "";
                    }
                    (loads ? whistle_ways : dialogue_ways).insert(shown);
                    ReadDialogue(m, game);
                    ReadDialogue(*side, random, engine);
                    CompareDialogue(game, engine, what + " Post");
                }
                Compare(game, engine, what + " Post");
                if (loads)
                {
                    ++whistles;
                    bells_rung += world.bells_rung;
                    bells_quiet += world.bells_quiet;
                    bells_none += world.bells_none;
                    CHECK_MSG(game.warps.size() == 2 && world.warp_parts == "flbflb", what + " Post: two room loads, each its fade, load and bell (" +
                                                                                          world.warp_parts + ")");
                }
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
        while (run.Run(*state, world, random, Joypad{}) != items::ItemPass::Status::DONE)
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
    // The Lantern's outcomes all taken (the archive given): compared above
    CHECK_MSG(!door_tables || (lantern_lit > 0 && lantern_already > 0 && lantern_elsewhere > 0), path + ": the Lantern's outcomes all taken");
    // The Short Cake's dialogue run (the archive given), both its rolls' (each its own entry's records)
    CHECK_MSG(!dialogue_assets || (dialogues > 0 && dialogue_ways.size() >= 2), path + ": the Short Cake's dialogues both run");
    // The Einstein Whistle's Post run (the archive given), its dialogue showing its string
    CHECK_MSG(!dialogue_assets || (whistles > 0 && whistle_ways.size() == 1 && !whistle_ways.begin()->empty()),
              path + ": the Einstein Whistle's room loads and dialogue run");
    CHECK_MSG(!dialogue_assets || (bells_rung > 0 && bells_quiet > 0 && bells_none > 0), path + ": CheckBell's outcomes all taken");
    std::printf("%s: %d items run (%d cases each), %d refused, the Golden Statue's timer set %d times, %d inflicts compared, %d cases "
                "not compared (an inflict without the archive's status rules); the Key (%zu door rooms, %zu with a door floor but no "
                "entry): on a sprite door's floor %d unlockable and %d not, %d sprite doors opened, %d tile-swap doors opened, %d "
                "tile-swap floors with no entry, %d cases not compared (a door without the archive's tables); %d cutscene dialogues "
                "compared (%zu ways), %d of them the Einstein Whistle's with its room loads (CheckBell: %d chimes, %d with no Life Stock "
                "there, %d without the Bell); the Lantern: %d rooms lit, %d lit already, "
                "%d not its rooms, %d cases not compared (no archive)\n",
                path.c_str(), ran, cases, refused, timer_set, inflicts, unrun_inflicts, door_rooms.size(), floor_rooms.size(), pre_unlockable,
                pre_locked_out, sprite_opened, swap_opened, swap_missed, unrun_doors, dialogues, dialogue_ways.size() + whistle_ways.size(), whistles,
                bells_rung, bells_quiet, bells_none,
                lantern_lit, lantern_already, lantern_elsewhere, unrun_lanterns);
}

} // namespace

int main(int argc, char** argv)
{
    int cases = 300;
    uint32_t seed = 0; // (0, the default, the cases the checks run)
    std::vector<std::pair<std::string, std::string>> roms; // (ROM, the archive before it or "")
    std::string archive;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--cases" && i + 1 < argc)
        {
            cases = std::stoi(argv[++i]);
        }
        else if (arg == "--seed" && i + 1 < argc)
        {
            seed = static_cast<uint32_t>(std::stoul(argv[++i]));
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
        std::printf("usage: item_use_oracle_test [--cases N] [--seed N] [ARCHIVE.zip] ROM [[ARCHIVE.zip] ROM]...\n");
        return 2;
    }
    for (const auto& [path, zip] : roms)
    {
        try
        {
            CheckRom(path, zip, cases, seed);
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
