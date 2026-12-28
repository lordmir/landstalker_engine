// ll_state_read_test: liblandstalker's read of the game state's data the game keeps in its code
// (RoomData::GetGameStateRules and GetNewGameRules, RoomMusic's flag tests, the spawn rules' item
// limits, the "flags" labels), which the archive's state/ files are written from, on the user's ROMs,
// disassembly and archives:
// - each release's ROM gives the stock values (the same in all six), and the disassembly's entry
//   point for the release the same YAML;
// - a ROM whose code the read doesn't know (a changed byte in each routine it checks) gives no
//   rules, saying why; so does a disassembly built with DISABLE_INTRO;
// - the Set* and Apply*Yaml refuse what the code can't hold (a flag past the game's, a third music
//   swap, a changed RAM size, a key missing or unknown), changing nothing;
// - unchanged data fits the ROM it came from and leaves its bytes as they were; changed values are
//   written back into a copy of the ROM and into a copy of the disassembly's code (as constants
//   where the disassembly has them), and read again the same;
// - the "flags" labels are flags.inc's, without their FLAG_ prefix;
// - each archive given has the state files with the stock values, and the engine (AssetSource)
//   refuses them, naming the file, when one is missing or holds what the game's code can't mean.
//
//   ll_state_read_test DISASSEMBLY_DIR [ARCHIVE.zip...]
//
// DISASSEMBLY_DIR holds landstalker_<release>.bin and landstalker_<release>.asm for us, eur, de, fr,
// jp and beta (the disassembly's own builds). Nothing is written to it or to the archives: the
// write-back into the disassembly works on a copy of its code, in the system's temporary directory,
// removed after. Exits 1 if a check fails.

#include "../collision/Check.h"
#include "../ArchiveOverlay.h"

#include <landstalker/main/Rom.h>
#include <landstalker/main/RomLabels.h>
#include <landstalker/main/RoomData.h>
#include <landstalker/main/SpriteData.h>
#include <landstalker/misc/Labels.h>
#include <landstalker/misc/Utils.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    using Landstalker::Rom;
    using Landstalker::RoomData;
    using Landstalker::SpriteData;
    using State = RoomData::GameStateRules;
    using NewGame = RoomData::NewGameRules;
    using Music = RoomData::RoomMusic;
    namespace LR = Landstalker::RomLabels::Rooms;
    namespace LS = Landstalker::RomLabels::Sprites;

    constexpr std::array<const char*, 6> RELEASES = {"us", "eur", "de", "fr", "jp", "beta"};

    // The stock values, the same in every release (brief section 2; each operand at the addresses
    // RomOffsets gives, read byte by byte by the brief's ops.py)
    State StockState()
    {
        State s;
        s.flags = 512;            // g_Flags + g_AdditionalFlags: 2 x $20 bytes (SaveGameRamPtrs)
        s.inventory_items = 64;   // andi.w #$003F (GetItemInventoryQty)
        s.chests = 512;           // g_ChestOpenFlags: $40 bytes
        s.rooms_visited = 800;    // g_RoomVisitedFlags: $64 bytes
        s.scratch_flag_byte = 1;  // clr.b (g_Flags+1).l (LoadRoom_0)
        s.duel_flag = 0x2F;       // bclr #7,(g_Flags+5).l (CheckTempHealthRestore)
        s.gold_limit = 0xFFFF;    // AddGold
        s.sword_charge_full = 0x3200;
        s.life_stock_item = 62;   // cmpi.b #ITM_LIFESTOCK,d0 (GetItem)
        s.life_stock_max_health_gain = 0x100;
        s.life_stock_health_gain = 0x100;
        s.hud_item = 0;           // move.b #ITM_EKEEKE,d0 (UpdateEkeEkeHUD)
        s.debug_mode_enable = 0xFFFF; // The ROM header's DebugModeEnable (header_<release>.asm: dc.w $FFFF)
        return s;
    }
    NewGame StockNewGame()
    {
        NewGame n;
        // ClearGameData: ROOM_INTRO_START; InitLoadGameState: move.b #$08,(Player_SubX).l and SubY;
        // the blank slot's facing (0: NE)
        n.location = {139, 0x3E, 0x18, 8, 8, 0x90, 0x90, 0};
        n.health = 0x3FF;
        n.max_health = 0x3FF;
        n.controls_locked = true; // move.w #$00FE,(g_ControllerPlayback).l (ClearGameData)
        n.flags_set = {0x13B};    // SetFlag FLAG_INTRO_IN_PROGRESS (LoadGame)
        n.flag_bytes = {{0x3B, 3}}; // move.b #$03,(g_Flags+FLAGBYTE_CHICKEN_TOSS_BEST).l
        n.intro_end.cutscenes = {0x112, 0x113}; // CSA_0112, CSA_0113: what the intro's end changes is read from their steps
        return n;
    }
    // LoadRoomMusic (mapload.asm)
    constexpr uint16_t SILENT_WHILE_FLAG = 0x13B;
    const std::array<Music::Swap, RoomData::ROOM_MUSIC_SWAPS> SWAPS = {Music::Swap{0x23, 0x15, 0x24}, Music::Swap{0x13, 0x144, 0x12}};
    // InitialiseSprites (loadroomsprites.asm)
    constexpr uint8_t SPAWN_LIFE_STOCK_ITEM = 62;
    constexpr uint16_t SPAWN_LIFE_STOCK_MAX_HEALTH = 0x62FF;
    constexpr uint16_t ITEM_LIMIT_EXEMPT_ROOM = 421; // ROOM_PALACE_STAIRCASE
    // InitSpritePositions' (loadroomsprites.asm:584)
    constexpr uint8_t OVERLAP_PARKING_SPRITE = 0x18; // SpriteB_Ghost
    // InitialiseSprites' Life Stock alarm (loadroomsprites.asm:149-158: move.w #29,d7; trap #0;
    // dc.w SND_SwordHit; dbf)
    constexpr uint32_t LIFE_STOCK_ALARM_BEEPS = 30;
    constexpr uint16_t LIFE_STOCK_ALARM_SOUND = 0x52;
    // The flags.inc entries
    constexpr std::size_t FLAG_NAMES = 368;

    // Opcode word put in place of the stock code
    constexpr uint16_t NOP = 0x4E71;

    std::string Name(const std::string& release, const std::string& what)
    {
        return release + ": " + what;
    }

    std::vector<std::string> RoomNames(const RoomData& rooms)
    {
        std::vector<std::string> names;
        for (const auto& room : rooms.GetRoomlist())
        {
            names.push_back(room->name);
        }
        return names;
    }

    void CheckValues(const RoomData& rooms, const SpriteData& sprites, const std::string& release, const std::string& what)
    {
        CHECK_MSG(rooms.GetGameStateRules() == StockState(), Name(release, what + " gives the state's rules (" +
                  rooms.GetGameStateRulesError() + ")"));
        CHECK_MSG(rooms.GetNewGameRules() == StockNewGame(), Name(release, what + " gives the new game (" + rooms.GetNewGameRulesError() + ")"));
        const auto& music = rooms.GetRoomMusic();
        CHECK_MSG(music && music->silent_while_flag == SILENT_WHILE_FLAG && music->swaps == SWAPS,
                  Name(release, what + " gives the room music's flag tests"));
        const auto& spawn = sprites.GetEntitySpawnRules();
        CHECK_MSG(spawn && spawn->life_stock_item == SPAWN_LIFE_STOCK_ITEM && spawn->life_stock_max_health == SPAWN_LIFE_STOCK_MAX_HEALTH &&
                      spawn->item_limit_exempt_room == ITEM_LIMIT_EXEMPT_ROOM,
                  Name(release, what + " gives the spawn rules' item limits"));
        CHECK_MSG(spawn && spawn->overlap_parking_sprite == OVERLAP_PARKING_SPRITE,
                  Name(release, what + " gives InitSpritePositions' overlap parking sprite (SpriteB_Ghost)"));
        CHECK_MSG(spawn && spawn->life_stock_alarm_beeps == LIFE_STOCK_ALARM_BEEPS && spawn->life_stock_alarm_sound == LIFE_STOCK_ALARM_SOUND,
                  Name(release, what + " gives the Life Stock alarm (30 of SND_SwordHit)"));
    }

    // A copy of rom with the word at label's start (a section) plus offset replaced
    Rom Patched(const Rom& rom, const std::string& label, uint32_t offset = 0, uint16_t word = NOP)
    {
        Rom copy(rom);
        copy.write<uint16_t>(word, copy.get_section(label).begin + offset);
        return copy;
    }

    // Each routine's code changed in turn: the rule sets that read it have none, saying why
    void CheckRomPatches(const Rom& rom, const std::string& release)
    {
        struct Case
        {
            std::string label;
            uint32_t offset;
            bool state, new_game;
        };
        // (An opcode word of each: the first, or one past the operands)
        const std::vector<Case> cases = {
            {LR::STATE_CLEAR_GAME_DATA, 0x1E, true, true},
            {LR::STATE_SET_ROOM_VISITED, 0, true, false},
            {LR::STATE_GET_ITEM_QTY, 0, true, false},
            {LR::STATE_SET_ITEM_QTY, 0, true, false},
            {LR::STATE_LOAD_ROOM, 0, true, false},
            {LR::STATE_TEMP_HEALTH_RESTORE, 6, true, false},
            {LR::STATE_ADD_GOLD, 6, true, false},
            {LR::STATE_SWORD_CHARGE, 8, true, false},
            {LR::STATE_GET_ITEM, 0, true, false},
            {LR::STATE_LOAD_GAME_NEW, 0, false, true},
            {LR::STATE_INIT_LOAD_GAME, 0x10, false, true},
            {LR::STATE_HUD_ITEM, 0, true, false},
        };
        for (const auto& c : cases)
        {
            const RoomData rooms(Patched(rom, c.label, c.offset));
            CHECK_MSG(rooms.GetGameStateRules().has_value() != c.state && rooms.GetNewGameRules().has_value() != c.new_game,
                      Name(release, c.label + " changed: the rules that read it have none"));
            const std::string& error = c.state ? rooms.GetGameStateRulesError() : rooms.GetNewGameRulesError();
            CHECK_MSG(error.find("isn't the code this library knows") != std::string::npos, Name(release, c.label + " changed: says why (" + error + ")"));
        }
        {
            // SaveGameRamPtrs without its end: no sizes, so no state rules
            Rom copy(rom);
            const uint32_t table = copy.get_address(LR::STATE_SAVE_RAM_PTRS);
            for (uint32_t at = table; copy.read<uint32_t>(at) != 0; at += 6)
            {
                copy.write<uint32_t>(0xFF2000, at);
            }
            const RoomData rooms(copy);
            CHECK_MSG(!rooms.GetGameStateRules() && rooms.GetGameStateRulesError().find("g_Flags") != std::string::npos,
                      Name(release, "SaveGameRamPtrs without the flags: no state rules (" + rooms.GetGameStateRulesError() + ")"));
        }
        {
            // The inventory's mask (andi.w #$003F,d0), a bit wider, still reads: 128 items, a
            // nibble each of the 64 bytes the save holds...
            Rom copy(rom);
            copy.write<uint16_t>(0x007F, copy.get_section(LR::STATE_GET_ITEM_QTY).begin + 0x0C);
            copy.write<uint16_t>(0x007F, copy.get_section(LR::STATE_SET_ITEM_QTY).begin + 0x0C);
            const RoomData rooms(copy);
            CHECK_MSG(rooms.GetGameStateRules() && rooms.GetGameStateRules()->inventory_items == 128,
                      Name(release, "a wider inventory mask gives more items (" + rooms.GetGameStateRulesError() + ")"));
            // ...but not one past the saved inventory
            copy.write<uint16_t>(0x00FF, copy.get_section(LR::STATE_GET_ITEM_QTY).begin + 0x0C);
            copy.write<uint16_t>(0x00FF, copy.get_section(LR::STATE_SET_ITEM_QTY).begin + 0x0C);
            CHECK_MSG(!RoomData(copy).GetGameStateRules(), Name(release, "an inventory mask past the saved inventory: no state rules"));
            // ...but not one the two routines disagree on, nor one that isn't a power of two less one
            copy.write<uint16_t>(0x003F, copy.get_section(LR::STATE_GET_ITEM_QTY).begin + 0x0C);
            copy.write<uint16_t>(0x007F, copy.get_section(LR::STATE_SET_ITEM_QTY).begin + 0x0C);
            CHECK_MSG(!RoomData(copy).GetGameStateRules(), Name(release, "inventory masks that disagree: no state rules"));
            copy.write<uint16_t>(0x002F, copy.get_section(LR::STATE_GET_ITEM_QTY).begin + 0x0C);
            copy.write<uint16_t>(0x002F, copy.get_section(LR::STATE_SET_ITEM_QTY).begin + 0x0C);
            CHECK_MSG(!RoomData(copy).GetGameStateRules(), Name(release, "an inventory mask that isn't 2^n - 1: no state rules"));
        }
        {
            // The music's code changed: no music; the spawn code's item limit changed: no spawn rules
            const RoomData rooms(Patched(rom, LR::ROOM_MUSIC_CODE, 0x0A));
            CHECK_MSG(!rooms.GetRoomMusic(), Name(release, "LoadRoomMusic changed: no room music"));
            const SpriteData sprites(Patched(rom, LS::SPAWN_ITEM_LIMIT_CODE, 0x04));
            CHECK_MSG(!sprites.GetEntitySpawnRules(), Name(release, "InitialiseSprites' item limit changed: no spawn rules"));
            // Its item sprite test is the item sprite's
            const SpriteData other_sprite(Patched(rom, LS::SPAWN_ITEM_LIMIT_CODE, 0x5A, 0x0024));
            CHECK_MSG(!other_sprite.GetEntitySpawnRules(), Name(release, "an item limit counting another sprite: no spawn rules"));
            // InitSpritePositions' overlap test changed (the player's lift, its bne.s _chkGhost to a
            // nop): no spawn rules; its sprite operand changed: read as it is
            const SpriteData overlap(Patched(rom, LS::SPAWN_OVERLAP_CODE, 0x10));
            CHECK_MSG(!overlap.GetEntitySpawnRules(), Name(release, "InitSpritePositions' overlap test changed: no spawn rules"));
            const SpriteData other_ghost(Patched(rom, LS::SPAWN_OVERLAP_CODE, 0x34, 0x0011));
            CHECK_MSG(other_ghost.GetEntitySpawnRules() && other_ghost.GetEntitySpawnRules()->overlap_parking_sprite == 0x11,
                      Name(release, "another overlap parking sprite is read"));
            // A music flag past the game's (a flag byte past g_AdditionalFlags): no music
            const RoomData far_flag(Patched(rom, LR::ROOM_MUSIC_CODE, 0x06, 0x1040));
            CHECK_MSG(!far_flag.GetRoomMusic() && far_flag.GetRoomMusicError().find("flags") != std::string::npos,
                      Name(release, "a music flag past the game's: no room music (" + far_flag.GetRoomMusicError() + ")"));
        }
    }

    // Unchanged data fits the ROM and leaves each routine's bytes as they were
    void CheckUnchangedFits(const Rom& rom, const std::string& release)
    {
        RoomData rooms(rom);
        SpriteData sprites(rom);
        Rom copy(rom);
        rooms.RefreshPendingWrites(copy);
        sprites.RefreshPendingWrites(copy);
        CHECK_MSG(rooms.WillFitInRom(copy) && sprites.WillFitInRom(copy), Name(release, "unchanged data fits its ROM"));
        rooms.InjectIntoRom(copy);
        sprites.InjectIntoRom(copy);
        for (const auto& label : {LR::ROOM_MUSIC_CODE, LR::STATE_LOAD_GAME_NEW, LR::STATE_CLEAR_GAME_DATA, LR::STATE_LOAD_ROOM,
                 LR::STATE_SET_ROOM_VISITED, LR::STATE_TEMP_HEALTH_RESTORE, LR::STATE_GET_ITEM_QTY, LR::STATE_SET_ITEM_QTY,
                 LR::STATE_ADD_GOLD, LR::STATE_SWORD_CHARGE, LR::STATE_GET_ITEM,
                 LR::STATE_INIT_LOAD_GAME, LR::STATE_HUD_ITEM, LR::STATE_DEBUG_MODE_ENABLE, LS::SPAWN_ITEM_LIMIT_CODE, LS::SPAWN_OVERLAP_CODE})
        {
            const auto section = rom.get_section(label);
            CHECK_MSG(copy.read_array<uint8_t>(section.begin, section.size()) == rom.read_array<uint8_t>(section.begin, section.size()),
                      Name(release, label + " is unchanged"));
        }
    }

    // Values changed within what the code holds
    State ChangedState()
    {
        State s = StockState();
        s.scratch_flag_byte = 0x13; // Past the first $10 bytes
        s.duel_flag = 0x1FD; // (No flags.inc name: written in hex)
        s.sword_charge_full = 0x2800;
        s.life_stock_item = 61;
        s.life_stock_max_health_gain = 0x200;
        s.life_stock_health_gain = 0x180;
        s.debug_mode_enable = 0x0000; // The debug mode
        return s;
    }
    NewGame ChangedNewGame()
    {
        NewGame n = StockNewGame();
        n.location = {140, 0x10, 0x11, 4, 11, 0x40, 0x41, 0};
        n.health = 0x200;
        n.max_health = 0x500;
        n.controls_locked = false; // ClearGameData's move.w #$0000,(g_ControllerPlayback).l
        n.flags_set = {0x144};
        n.flag_bytes = {{0x3F, 0xA5}};
        return n;
    }
    Music ChangedMusic(Music music)
    {
        music.silent_while_flag = 0x100;
        music.swaps = {Music::Swap{0x13, 0x1FF, 0x12}, Music::Swap{0x25, 0x000, 0x26}};
        return music;
    }

    // Changed values written into a copy of the ROM, and read again the same
    void CheckRomWriteBack(const Rom& rom)
    {
        RoomData rooms(rom);
        SpriteData sprites(rom);
        CHECK_MSG(rooms.SetGameStateRules(ChangedState()), "us: changed state rules are accepted");
        CHECK_MSG(rooms.SetNewGameRules(ChangedNewGame()), "us: a changed new game is accepted");
        CHECK_MSG(rooms.SetRoomMusic(ChangedMusic(*rooms.GetRoomMusic())), "us: changed music flags are accepted");
        auto spawn = *sprites.GetEntitySpawnRules();
        spawn.life_stock_item = 60;
        spawn.life_stock_max_health = 0x4000;
        spawn.item_limit_exempt_room = 7;
        spawn.overlap_parking_sprite = 0x11;
        spawn.life_stock_alarm_beeps = 0x10000;
        spawn.life_stock_alarm_sound = 0x5B;
        CHECK_MSG(sprites.SetEntitySpawnRules(spawn), "us: changed item limits are accepted");
        Rom copy(rom);
        rooms.RefreshPendingWrites(copy);
        sprites.RefreshPendingWrites(copy);
        CHECK_MSG(rooms.WillFitInRom(copy) && sprites.WillFitInRom(copy), "us: changed values fit the ROM");
        rooms.InjectIntoRom(copy);
        sprites.InjectIntoRom(copy);
        const RoomData again(copy);
        const SpriteData sprites_again(copy);
        CHECK_MSG(again.GetGameStateRules() == ChangedState(), "us: the changed state rules read back the same");
        CHECK_MSG(again.GetNewGameRules() == ChangedNewGame(), "us: the changed new game reads back the same");
        CHECK_MSG(again.GetRoomMusic() == rooms.GetRoomMusic(), "us: the changed music flags read back the same");
        CHECK_MSG(sprites_again.GetEntitySpawnRules() == sprites.GetEntitySpawnRules(), "us: the changed item limits read back the same");
        CHECK_MSG(copy.read<uint16_t>(copy.get_section(LS::SPAWN_OVERLAP_CODE).begin + 0x34) == 0x0011,
                  "us: the overlap parking sprite is written into cmpi.b #imm,InitSpriteGraphic(a1)");
        // 65536 beeps: the dbf's word $FFFF
        const uint32_t item_limit = copy.get_section(LS::SPAWN_ITEM_LIMIT_CODE).begin;
        CHECK_MSG(copy.read<uint16_t>(item_limit + 0x20) == 0xFFFF && copy.read<uint16_t>(item_limit + 0x24) == 0x005B,
                  "us: the alarm is written into move.w #beeps - 1,d7 and the trap's dc.w");
        // The flag operand is the bit and its byte's address (bclr #b,(g_Flags+n).l)
        const uint32_t duel = copy.get_section(LR::STATE_TEMP_HEALTH_RESTORE).begin;
        CHECK_MSG(copy.read<uint16_t>(duel + 2) == 5 && copy.read<uint32_t>(duel + 4) == 0xFF103F, "us: the duel flag is written as bit 5 of $FF103F");
        // DebugModeEnable is the header's word at $210, the bytes around it as they were
        CHECK_MSG(copy.read<uint16_t>(0x210) == 0x0000 && copy.read_array<uint8_t>(0x200, 0x10) == rom.read_array<uint8_t>(0x200, 0x10) &&
                      copy.read<uint16_t>(0x212) == rom.read<uint16_t>(0x212),
                  "us: DebugModeEnable is written into the header's word at $210");
    }

    template <class Data>
    void CheckApply(Data& data, const std::function<bool(Data&, const std::string&, std::string*)>& apply,
                    const std::function<std::string(const Data&)>& get, const std::string& yaml, bool accepted, const std::string& what)
    {
        const std::string before = get(data);
        std::string error;
        const bool ok = apply(data, yaml, &error);
        CHECK_MSG(ok == accepted, "us: " + what + (accepted ? " is accepted (" + error + ")" : " is refused"));
        if (!accepted)
        {
            CHECK_MSG(!error.empty() && get(data) == before, "us: " + what + ": says why and changes nothing");
        }
    }

    std::string Replace(std::string text, const std::string& from, const std::string& to)
    {
        const auto at = text.find(from);
        if (at == std::string::npos)
        {
            CHECK_MSG(false, "the YAML has \"" + from + "\"");
            return text;
        }
        return text.replace(at, from.size(), to);
    }

    // What the Set* and Apply*Yaml accept and refuse
    void CheckRefusals(const Rom& rom)
    {
        RoomData rooms(rom);
        SpriteData sprites(rom);
        // Set: a flag past the game's, a changed RAM size, the gold limit, the HUD's item, a second
        // flag set, a new game's facing (no code sets it)
        auto state = StockState();
        state.duel_flag = 0x200;
        CHECK_MSG(!rooms.SetGameStateRules(state), "us: a duel flag past the game's is refused");
        state = StockState();
        state.scratch_flag_byte = 0x40;
        CHECK_MSG(!rooms.SetGameStateRules(state), "us: a scratch byte past the flags is refused");
        state = StockState();
        state.flags = 1024;
        CHECK_MSG(!rooms.SetGameStateRules(state), "us: more flags than the RAM holds is refused");
        state = StockState();
        state.gold_limit = 9999;
        CHECK_MSG(!rooms.SetGameStateRules(state), "us: a gold limit other than the word's carry is refused");
        state = StockState();
        state.life_stock_item = 64;
        CHECK_MSG(!rooms.SetGameStateRules(state), "us: a Life Stock item past the inventory is refused");
        state = StockState();
        state.hud_item = 1;
        CHECK_MSG(!rooms.SetGameStateRules(state), "us: another HUD item (read only) is refused");
        CHECK_MSG(!rooms.SetGameStateRules(std::nullopt), "us: no state rules is refused");
        auto start = StockNewGame();
        start.flags_set = {0x200};
        CHECK_MSG(!rooms.SetNewGameRules(start), "us: a new game flag past the game's is refused");
        start = StockNewGame();
        start.flags_set = {0x13B, 0x13C};
        CHECK_MSG(!rooms.SetNewGameRules(start), "us: a second flag set (the code sets one) is refused");
        start = StockNewGame();
        start.location.facing = 2;
        CHECK_MSG(!rooms.SetNewGameRules(start), "us: a new game's facing no code sets is refused");
        start = StockNewGame();
        start.location.room = 2000;
        CHECK_MSG(!rooms.SetNewGameRules(start), "us: a room there isn't is refused");
        start = StockNewGame();
        start.intro_end.cutscenes = {0x113};
        CHECK_MSG(!rooms.SetNewGameRules(start), "us: an intro's end other than the code's cutscenes is refused");
        start = StockNewGame();
        start.flag_bytes = {{0x40, 1}};
        CHECK_MSG(!rooms.SetNewGameRules(start), "us: a flag byte past the flags is refused");
        auto music = *rooms.GetRoomMusic();
        music.swaps[1].flag = 0x200;
        CHECK_MSG(!rooms.SetRoomMusic(music), "us: a music swap's flag past the game's is refused");
        CHECK_MSG(rooms.GetGameStateRules() == StockState() && rooms.GetNewGameRules() == StockNewGame() && rooms.GetRoomMusic()->swaps == SWAPS,
                  "us: the refusals changed nothing");

        // YAML: its own, then changed
        const std::function<bool(RoomData&, const std::string&, std::string*)> apply_state =
            [](RoomData& d, const std::string& y, std::string* e) { return d.ApplyGameStateRulesYaml(y, e); };
        const std::function<std::string(const RoomData&)> get_state = [](const RoomData& d) { return d.GetGameStateRulesYaml(); };
        const std::function<bool(RoomData&, const std::string&, std::string*)> apply_new =
            [](RoomData& d, const std::string& y, std::string* e) { return d.ApplyNewGameRulesYaml(y, e); };
        const std::function<std::string(const RoomData&)> get_new = [](const RoomData& d) { return d.GetNewGameRulesYaml(); };
        const std::function<bool(RoomData&, const std::string&, std::string*)> apply_music =
            [](RoomData& d, const std::string& y, std::string* e) { return d.ApplyRoomMusicYaml(y, e); };
        const std::function<std::string(const RoomData&)> get_music = [](const RoomData& d) { return d.GetRoomMusicYaml(); };
        const std::string state_yaml = get_state(rooms), new_yaml = get_new(rooms), music_yaml = get_music(rooms);
        CHECK_MSG(state_yaml.find("duel_flag: 0x02F  # CheckTempHealthRestore: if set, cleared and the health restored (FAHL_DUEL_ACTIVE)") !=
                      std::string::npos, "us: the state YAML names the duel flag (" + state_yaml + ")");
        CHECK_MSG(new_yaml.find("intro_end: {cutscenes: [Cutscene274, Cutscene275]}") != std::string::npos,
                  "us: the new game YAML names the intro's end's cutscenes (" + new_yaml + ")");
        CheckApply(rooms, apply_state, get_state, state_yaml, true, "its own state YAML");
        CheckApply(rooms, apply_new, get_new, new_yaml, true, "its own new game YAML");
        CheckApply(rooms, apply_music, get_music, music_yaml, true, "its own music YAML");
        CheckApply(rooms, apply_state, get_state, Replace(state_yaml, "duel_flag: 0x02F", "duel_flag: 0x200"), false, "a duel flag past the game's");
        CheckApply(rooms, apply_state, get_state, Replace(state_yaml, "flags: 512", "flags: 1024"), false, "more flags");
        CheckApply(rooms, apply_state, get_state, Replace(state_yaml, "gold_limit: 0xFFFF", "gold_limit: 9999"), false, "another gold limit");
        CheckApply(rooms, apply_state, get_state, Replace(state_yaml, "gold_limit: 0xFFFF", "gold_cap: 0xFFFF"), false, "an unknown key");
        CheckApply(rooms, apply_state, get_state, Replace(state_yaml, "  health_gain: 0x100", "  health_gain: 0x100\n  health_gain: 0x100"),
                   false, "a key twice");
        CheckApply(rooms, apply_state, get_state, Replace(state_yaml, "sword_charge_full: 0x3200", "sword_charge_full: 0x3000"), true,
                   "another full sword charge");
        CheckApply(rooms, apply_new, get_new, Replace(new_yaml, "room: Room139", "room: NoSuchRoom"), false, "a room there isn't");
        CheckApply(rooms, apply_new, get_new, Replace(new_yaml, "[Cutscene274, Cutscene275]", "[Cutscene275]"), false,
                   "an intro's end other than the code's cutscenes");
        CheckApply(rooms, apply_new, get_new, Replace(new_yaml, "[Cutscene274, Cutscene275]", "[Cutscene274, Room148]"), false,
                   "an intro's end naming no cutscene");
        CheckApply(rooms, apply_new, get_new, Replace(new_yaml, "flags_set: [0x13B]", "flags_set: [0x200]"), false, "a flag set past the game's");
        CheckApply(rooms, apply_new, get_new, Replace(new_yaml, "flags_set: [0x13B]", "flags_set: [0x13B, 0x13C]"), false, "two flags set");
        CheckApply(rooms, apply_new, get_new, Replace(new_yaml, "floor: 0x90, facing: NE}", "floor: 0x90, facing: SW}"), false,
                   "a new game's facing no code sets");
        CheckApply(rooms, apply_new, get_new, Replace(new_yaml, "y: 0x18, sub_x: 0x08,", "y: 0x18,"), false, "a new game without its sub-position");
        CheckApply(rooms, apply_state, get_state, Replace(state_yaml, "hud_item: 0", "hud_item: 1"), false, "another HUD item");
        CheckApply(rooms, apply_state, get_state, Replace(state_yaml, "debug_mode_enable: 0xFFFF", "debug_mode_enable: 0x10000"), false,
                   "a DebugModeEnable past a word");
        CheckApply(rooms, apply_state, get_state, Replace(state_yaml, "debug_mode_enable: 0xFFFF", "debug_mode: 0xFFFF"), false,
                   "the state without DebugModeEnable");
        CheckApply(rooms, apply_state, get_state, Replace(state_yaml, "debug_mode_enable: 0xFFFF", "debug_mode_enable: 0"), true,
                   "the debug mode's DebugModeEnable");
        CheckApply(rooms, apply_state, get_state, Replace(state_yaml, "scratch_flags: 0x01", "scratch_flags: 0x40"), false,
                   "a scratch byte past the flags");
        CheckApply(rooms, apply_new, get_new, Replace(new_yaml, "health: 0x3FF  #", "health: 0x400  #"), true, "a new game's health");
        CheckApply(rooms, apply_music, get_music, Replace(music_yaml, "silent_while_flag: 0x13B", "silent_while_flag: 0x200"), false,
                   "a silent flag past the game's");
        const std::string swap = "  - {track: 0x13, flag: 0x144, plays: 0x12}";
        const auto line_end = music_yaml.find('\n', music_yaml.find(swap));
        const std::string swap_line = music_yaml.substr(music_yaml.find(swap), line_end - music_yaml.find(swap) + 1);
        CheckApply(rooms, apply_music, get_music, Replace(music_yaml, swap_line, ""), false, "one music swap");
        CheckApply(rooms, apply_music, get_music, Replace(music_yaml, swap_line, swap_line + swap_line), false, "three music swaps");
        CheckApply(rooms, apply_music, get_music, Replace(music_yaml, "flag: 0x144, plays", "plays"), false, "a swap without its flag");

        // The spawn rules' YAML names the item limit's room by its name
        const auto names = RoomNames(rooms);
        const std::function<bool(SpriteData&, const std::string&, std::string*)> apply_spawn =
            [&](SpriteData& d, const std::string& y, std::string* e) { return d.ApplyEntitySpawnRulesYaml(y, names, e); };
        const std::function<std::string(const SpriteData&)> get_spawn = [&](const SpriteData& d) { return d.GetEntitySpawnRulesYaml(names); };
        const std::string spawn_yaml = get_spawn(sprites);
        CHECK_MSG(spawn_yaml.find("item_limit_exempt_room: Room421") != std::string::npos &&
                      spawn_yaml.find("life_stock_max_health: 0x62FF") != std::string::npos,
                  "us: the spawn rules YAML gives the item limits (" + spawn_yaml + ")");
        CheckApply(sprites, apply_spawn, get_spawn, spawn_yaml, true, "its own spawn rules YAML");
        CheckApply(sprites, apply_spawn, get_spawn, Replace(spawn_yaml, "Room421", "NoSuchRoom"), false, "an exempt room there isn't");
        CheckApply(sprites, apply_spawn, get_spawn, Replace(spawn_yaml, "life_stock_item: 62", "life_stock_item: 256"), false,
                   "a Life Stock item past a byte");
        CheckApply(sprites, apply_spawn, get_spawn, Replace(spawn_yaml, "Room421", "Room139"), true, "another exempt room");
        CHECK_MSG(spawn_yaml.find("overlap_parking_sprite: SpriteGfx024") != std::string::npos,
                  "us: the spawn rules YAML gives the overlap parking sprite");
        CheckApply(sprites, apply_spawn, get_spawn, Replace(spawn_yaml, "overlap_parking_sprite: SpriteGfx024", "overlap_parking_sprite: SpriteGfx017"),
                   true, "another overlap parking sprite");
        CheckApply(sprites, apply_spawn, get_spawn, Replace(spawn_yaml, "overlap_parking_sprite: SpriteGfx024", "overlap_parking_sprite: NoSprite"),
                   false, "an overlap parking sprite there isn't");
        CheckApply(sprites, apply_spawn, get_spawn, Replace(spawn_yaml, "overlap_parking_sprite: SpriteGfx024", ""), false,
                   "no overlap parking sprite");
        const std::string alarm = "life_stock_alarm: {beeps: 30, sound: 0x52}";
        CHECK_MSG(spawn_yaml.find(alarm) != std::string::npos, "us: the spawn rules YAML gives the Life Stock alarm");
        CheckApply(sprites, apply_spawn, get_spawn, Replace(spawn_yaml, alarm, "life_stock_alarm: {beeps: 65536, sound: 0x52}"), true,
                   "65536 beeps");
        CheckApply(sprites, apply_spawn, get_spawn, Replace(spawn_yaml, alarm, "life_stock_alarm: {beeps: 0, sound: 0x52}"), false,
                   "no beeps");
        CheckApply(sprites, apply_spawn, get_spawn, Replace(spawn_yaml, alarm, "life_stock_alarm: {beeps: 65537, sound: 0x52}"), false,
                   "beeps past a dbf's word");
        CheckApply(sprites, apply_spawn, get_spawn, Replace(spawn_yaml, alarm, "life_stock_alarm: {beeps: 30, sound: 0x10000}"), false,
                   "a sound past a word");
        CheckApply(sprites, apply_spawn, get_spawn, Replace(spawn_yaml, alarm, "life_stock_alarm: {beeps: 30}"), false,
                   "an alarm without its sound");
        CheckApply(sprites, apply_spawn, get_spawn, Replace(spawn_yaml, alarm, ""), false, "no alarm");
    }

    std::string ReadText(const std::filesystem::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    }

    // The disassembly's sources for one release, in a temporary directory removed when done
    class DisassemblyCopy
    {
    public:
        DisassemblyCopy(const std::filesystem::path& dir, const std::string& stem)
            : root(std::filesystem::temp_directory_path() / ("ll_state_read_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
        {
            namespace fs = std::filesystem;
            fs::remove_all(root);
            fs::create_directories(root);
            for (const char* folder : {"code", "assets_packed"})
            {
                fs::copy(dir / folder, root / folder, fs::copy_options::recursive);
            }
            for (const auto& file : {stem + ".asm", std::string("build.yaml")})
            {
                if (fs::exists(dir / file))
                {
                    fs::copy_file(dir / file, root / file);
                }
            }
        }
        ~DisassemblyCopy()
        {
            std::error_code ignored;
            std::filesystem::remove_all(root, ignored);
        }
        DisassemblyCopy(const DisassemblyCopy&) = delete;
        DisassemblyCopy& operator=(const DisassemblyCopy&) = delete;

        const std::filesystem::path root;
    };

    // The cutscene actions: no longer the new game's (its intro's end is read from the cutscenes),
    // so no save of the state's rules writes them
    const std::string CUTSCENE_CODE_FILE = "code/scripthandling/dialogueactions.asm";

    // The code files the state's rules are read from
    const std::vector<std::string>& CodeFiles()
    {
        static const std::vector<std::string> files = {LR::ROOM_MUSIC_CODE_FILE, LR::STATE_SAVE_CODE_FILE, LR::STATE_STATS_CODE_FILE,
            LR::STATE_ITEMS_CODE_FILE, CUTSCENE_CODE_FILE, LR::STATE_HUD_CODE_FILE, LS::SPAWN_CODE_FILE};
        return files;
    }

    // Unchanged data saved leaves the code as it was; changed values are written into a copy of the
    // disassembly, and read again the same
    void CheckAsmWriteBack(const std::filesystem::path& dir)
    {
        const DisassemblyCopy copy(dir, "landstalker_us");
        const auto asm_file = copy.root / "landstalker_us.asm";
        // The header the US entry point includes, which defines DebugModeEnable
        const std::string header_file = "code/system/header_us.asm";
        std::map<std::string, std::string> before;
        for (const auto& file : CodeFiles())
        {
            before[file] = ReadText(copy.root / file);
        }
        before[header_file] = ReadText(copy.root / header_file);
        {
            RoomData rooms(asm_file);
            SpriteData sprites(asm_file);
            CHECK_MSG(rooms.Save(copy.root) && sprites.Save(copy.root), "us asm: unchanged data is saved");
            for (const auto& [file, text] : before)
            {
                CHECK_MSG(ReadText(copy.root / file) == text, "us asm: unchanged data leaves " + file + " as it was");
            }
        }
        {
            RoomData rooms(asm_file);
            SpriteData sprites(asm_file);
            // Without them (the disassembly's code unread: the release checks have said so) there is
            // nothing to change
            CHECK_MSG(rooms.GetRoomMusic() && sprites.GetEntitySpawnRules(), "us asm: the disassembly's music flags and spawn rules read");
            if (!rooms.GetRoomMusic() || !sprites.GetEntitySpawnRules())
            {
                return;
            }
            CHECK_MSG(rooms.SetGameStateRules(ChangedState()), "us asm: changed state rules are accepted");
            CHECK_MSG(rooms.SetNewGameRules(ChangedNewGame()), "us asm: a changed new game is accepted");
            CHECK_MSG(rooms.SetRoomMusic(ChangedMusic(*rooms.GetRoomMusic())), "us asm: changed music flags are accepted");
            auto spawn = *sprites.GetEntitySpawnRules();
            spawn.life_stock_item = 60;
            spawn.life_stock_max_health = 0x4000;
            spawn.item_limit_exempt_room = 7;
            spawn.overlap_parking_sprite = 0x11;
            spawn.life_stock_alarm_beeps = 3;
            spawn.life_stock_alarm_sound = 0x5A;
            CHECK_MSG(sprites.SetEntitySpawnRules(spawn), "us asm: changed item limits are accepted");
            CHECK_MSG(rooms.Save(copy.root), "us asm: the room data is saved");
            CHECK_MSG(sprites.Save(copy.root), "us asm: the sprite data is saved");
            const RoomData again(asm_file);
            const SpriteData sprites_again(asm_file);
            CHECK_MSG(again.GetGameStateRules() == ChangedState(), "us asm: the changed state rules read back the same (" +
                      again.GetGameStateRulesError() + ")");
            CHECK_MSG(again.GetNewGameRules() == ChangedNewGame(), "us asm: the changed new game reads back the same (" +
                      again.GetNewGameRulesError() + ")");
            CHECK_MSG(again.GetRoomMusic() == rooms.GetRoomMusic(), "us asm: the changed music flags read back the same (" +
                      again.GetRoomMusicError() + ")");
            CHECK_MSG(sprites_again.GetEntitySpawnRules() == sprites.GetEntitySpawnRules(), "us asm: the changed item limits read back the same");
            // As constants where the disassembly has them: flags.inc's names, the items' and the
            // directions'; else in hex
            const std::string mapload = ReadText(copy.root / LR::ROOM_MUSIC_CODE_FILE);
            CHECK_MSG(ReadText(copy.root / CUTSCENE_CODE_FILE) == before[CUTSCENE_CODE_FILE],
                      "us asm: the cutscene actions are left as they were (the intro's end is the cutscenes')");
            const std::string spawn_code = ReadText(copy.root / LS::SPAWN_CODE_FILE);
            const std::regex flag_set(R"(setflag\s+FLAG_\w+)", std::regex::icase);
            CHECK_MSG(std::regex_search(mapload, flag_set), "us asm: the new game's flag is written as its constant");
            const std::regex duel(R"(clearflag\s+\$1FD\b)", std::regex::icase);
            CHECK_MSG(std::regex_search(mapload, duel), "us asm: a flag without a name is written in hex");
            CHECK_MSG(mapload.find("#$04,(Player_SubX).l") != std::string::npos && mapload.find("#$0B,(Player_SubY).l") != std::string::npos,
                      "us asm: the new game's sub-position is written into InitLoadGameState");
            CHECK_MSG(spawn_code.find("#$0007,(g_CurrentRoom).l") != std::string::npos, "us asm: the exempt room is written in hex");
            CHECK_MSG(spawn_code.find("#SpriteB_GhostGen,InitSpriteGraphic(a1)") != std::string::npos,
                      "us asm: the overlap parking sprite is written as its constant");
            CHECK_MSG(spawn_code.find("#$0002,d7") != std::string::npos && spawn_code.find("dc.w SND_HealthRecover2") != std::string::npos,
                      "us asm: the alarm's count is written in hex, its sound as its constant");
            // DebugModeEnable's dc.w in the header, the rest of the file as it was
            const std::string header = ReadText(copy.root / header_file);
            const std::string stock_line = "DebugModeEnable:\tdc.w $FFFF";
            const auto at = before[header_file].find(stock_line);
            CHECK_MSG(at != std::string::npos, "us asm: " + header_file + " defines DebugModeEnable as dc.w $FFFF");
            if (at != std::string::npos)
            {
                std::string expected = before[header_file];
                expected.replace(at, stock_line.size(), "DebugModeEnable:\tdc.w $0000");
                CHECK_MSG(header == expected, "us asm: DebugModeEnable is written into the header's dc.w ($0000), nothing else");
            }
        }
    }

    // A disassembly built with DISABLE_INTRO (build.yaml's defines) has no new game: its code differs
    void CheckDisableIntro(const std::filesystem::path& dir)
    {
        const DisassemblyCopy copy(dir, "landstalker_us");
        std::string build = ReadText(copy.root / "build.yaml");
        const std::string defines = "        Source: landstalker_us.asm\n";
        const auto at = build.find(defines);
        CHECK_MSG(at != std::string::npos, "build.yaml lists landstalker_us.asm");
        if (at == std::string::npos)
        {
            return;
        }
        const auto list = build.find("        Defines:\n", at);
        build.insert(list + std::string("        Defines:\n").size(), "            DISABLE_INTRO: 1\n");
        std::ofstream(copy.root / "build.yaml", std::ios::binary) << build;
        const RoomData rooms(copy.root / "landstalker_us.asm");
        CHECK_MSG(!rooms.GetNewGameRules() && rooms.GetNewGameRulesError().find("DISABLE_INTRO") != std::string::npos,
                  "us asm: a DISABLE_INTRO build has no new game (" + rooms.GetNewGameRulesError() + ")");
    }

    // The "flags" labels are flags.inc's, without their prefix
    void CheckFlagLabels(const std::filesystem::path& dir)
    {
        Landstalker::Labels::InitDefaults();
        std::ifstream in(dir / "code" / "include" / "constants" / "flags.inc");
        const std::regex entry(R"(^FLAG_([A-Z0-9_]+):?\s+equ\s+\$([0-9A-Fa-f]+))");
        std::string line;
        std::size_t count = 0, same = 0;
        while (std::getline(in, line))
        {
            std::smatch match;
            if (std::regex_search(line, match, entry))
            {
                ++count;
                const auto label = Landstalker::Labels::Get(Landstalker::Labels::C_FLAGS, std::stoi(match[2].str(), nullptr, 16));
                same += label && Landstalker::wstr_to_utf8(*label) == match[1].str();
            }
        }
        CHECK_MSG(count == FLAG_NAMES && same == count, "the flags labels are flags.inc's " + std::to_string(same) + " of " + std::to_string(count));
    }

    // what refused, naming file
    void CheckRefused(const std::string& error, const std::string& file, const std::string& what)
    {
        CHECK_MSG(!error.empty() && error.find(file) != std::string::npos, what + ": refused, naming " + file + " (\"" + error + "\")");
    }

    // An archive's state files: the stock values, and the engine's refusals
    void CheckArchive(const std::filesystem::path& zip)
    {
        const std::string where = zip.filename().string() + ": ";
        const auto assets = ArchiveOverlay::Open(zip);
        CHECK_MSG(assets->GetGameStateError().empty(), where + "the state reads (" + assets->GetGameStateError() + ")");
        if (!assets->GetGameStateError().empty())
        {
            return;
        }
        const auto& state = assets->GetGameStateRules();
        const auto stock = StockState();
        CHECK_MSG(state.flags == stock.flags && state.inventory_items == stock.inventory_items && state.chests == stock.chests &&
                      state.rooms_visited == stock.rooms_visited && state.scratch_flag_byte == stock.scratch_flag_byte &&
                      state.duel_flag == stock.duel_flag && state.gold_limit == stock.gold_limit &&
                      state.sword_charge_full == stock.sword_charge_full && state.life_stock_item == stock.life_stock_item &&
                      state.life_stock_max_health_gain == stock.life_stock_max_health_gain &&
                      state.life_stock_health_gain == stock.life_stock_health_gain && state.hud_item == stock.hud_item,
                  where + "the state's rules are the game's");
        const auto& start = assets->GetNewGameRules();
        CHECK_MSG(start.location.room == 139 && start.location.position.x == 0x3E && start.location.position.y == 0x18 &&
                      start.location.position.sub_x == 8 && start.location.position.sub_y == 8 && start.location.position.z == 0x90 &&
                      start.location.position.facing == Facing::NORTH_EAST && start.health == 0x3FF && start.max_health == 0x3FF && start.flags_set == std::vector<uint16_t>{0x13B} &&
                      (start.flag_bytes == std::map<uint16_t, uint8_t>{{0x3B, 3}}),
                  where + "the new game is the game's");
        const auto& end = start.intro_end;
        CHECK_MSG(end.consume_item == 29 && end.location.room == 148 && end.location.position.x == 0x20 && end.location.position.y == 0x26 &&
                      end.location.position.sub_x == 8 && end.location.position.sub_y == 8 && end.location.position.z == 0x90 &&
                      end.location.position.facing == Facing::SOUTH_WEST && end.flags_cleared == std::vector<uint16_t>{0x13B},
                  where + "the intro's end is the game's");
        // CSA_0112's room and place (the room the game proper's load leaves), g_OriginalRoom, Friday
        // and lock, as GameStart.h starts the game proper with them
        CHECK_MSG(end.left == std::optional<StateLocation>(StateLocation{143, {0x21, 0x19, 8, 8, 0, Facing::SOUTH_WEST}}) &&
                      end.original_room == std::optional<uint16_t>(143) && end.friday_current == std::optional<uint8_t>(0x21) &&
                      end.friday_next == std::optional<uint8_t>(0x21) && end.playback_word == std::optional<uint16_t>(0x00FE),
                  where + "the intro's end's room left, g_OriginalRoom, Friday and lock are the game's");
        CHECK_MSG(assets->GetFlagNames().size() == FLAG_NAMES && assets->GetFlagNames().at(0x13B) == "INTRO_IN_PROGRESS",
                  where + "the flags are named");
        const auto& music = assets->GetRoomMusic();
        CHECK_MSG(music.silent_while_flag == SILENT_WHILE_FLAG && music.swaps[0].track == 0x23 && music.swaps[0].flag == 0x15 &&
                      music.swaps[0].plays == 0x24 && music.swaps[1].track == 0x13 && music.swaps[1].flag == 0x144 && music.swaps[1].plays == 0x12,
                  where + "the music's flag tests are the game's");
        const auto& spawn = assets->GetEntitySpawnRules();
        CHECK_MSG(spawn.life_stock_item == SPAWN_LIFE_STOCK_ITEM && spawn.life_stock_max_health == SPAWN_LIFE_STOCK_MAX_HEALTH &&
                      spawn.item_limit_exempt_room == ITEM_LIMIT_EXEMPT_ROOM, where + "the spawn rules' item limits are the game's");
        CHECK_MSG(spawn.overlap_parking_sprite == OVERLAP_PARKING_SPRITE, where + "the spawn rules' overlap parking sprite is the game's ghost");
        CHECK_MSG(spawn.life_stock_alarm_beeps == static_cast<int>(LIFE_STOCK_ALARM_BEEPS) && spawn.life_stock_alarm_sound == LIFE_STOCK_ALARM_SOUND,
                  where + "the spawn rules' Life Stock alarm is the game's");
        const auto room = assets->GetRoom(596);
        CHECK_MSG(room.info.visit_flag == uint16_t{492} && room.info.lifestock_flag == uint16_t{352}, where + "Room596's visit and Life Stock flags");
        const auto no_flags = assets->GetRoom(0);
        CHECK_MSG(!no_flags.info.lifestock_flag, where + "Room000 has no Life Stock flag");

        // Refusals
        const ZipFiles files(zip);
        const std::string state_file = "state/state.yaml", new_file = "state/new_game.yaml", names_file = "state/flag_names.yaml";
        const std::string music_file = "sound/room_music.yaml", spawn_file = "entities/spawn_rules.yaml";
        const std::string state_text = files.ReadText(state_file), new_text = files.ReadText(new_file), names_text = files.ReadText(names_file);
        const std::string music_text = files.ReadText(music_file), spawn_text = files.ReadText(spawn_file);
        const auto state_refused = [&](ArchiveOverlay::Changes changes, const std::string& file, const std::string& what)
        {
            const auto changed = ArchiveOverlay::Open(zip, std::move(changes));
            CheckRefused(changed->GetGameStateError(), file, where + what);
            CheckRefused(Thrown([&] { changed->GetNewGameRules(); }), file, where + what + " (the new game)");
            CHECK_MSG(changed->GetRoomsError().empty() && changed->GetEntitiesError().empty(), where + what + ": the rest reads");
        };
        for (const auto& file : {state_file, new_file, names_file})
        {
            state_refused({{file, std::nullopt}}, file, "no " + file);
        }
        state_refused({{state_file, Replace(state_text, "flags: 512", "flags: 500")}}, state_file, "flags not whole bytes");
        state_refused({{state_file, Replace(state_text, "gold_limit:", "gold_cap:")}}, state_file, "an unknown key");
        state_refused({{state_file, Replace(state_text, "duel_flag: 0x02F", "duel_flag: 0x200")}}, state_file, "a duel flag past the flags");
        state_refused({{state_file, Replace(state_text, "  item: 62", "  item: 64")}}, state_file, "a Life Stock past the items");
        state_refused({{state_file, Replace(state_text, "hud_item: 0", "hud_item: 64")}}, state_file, "a HUD item past the items");
        state_refused({{state_file, Replace(state_text, "scratch_flags: 0x01", "scratch_flags: 0x40")}}, state_file,
                      "a scratch byte past the flags");
        // Fewer items than the item entities (types first_item_type up) and the spawn rules' Life
        // Stock name: the inventory would be indexed past its end
        state_refused({{state_file, Replace(Replace(state_text, "inventory_items: 64", "inventory_items: 32"), "  item: 62", "  item: 30")}},
                      state_file, "fewer items than the item entities");
        state_refused({{new_file, Replace(new_text, "room: Room139", "room: NoSuchRoom")}}, new_file, "a room there isn't");
        state_refused({{new_file, Replace(new_text, "sub_x: 0x08", "sub_x: 0x10")}}, new_file, "a sub-position past the cell");
        state_refused({{new_file, Replace(new_text, "facing: NE", "facing: N")}}, new_file, "a new game facing there isn't");
        state_refused({{new_file, Replace(new_text, "y: 0x18, sub_x: 0x08,", "y: 0x18,")}}, new_file, "a new game without its sub-position");
        state_refused({{new_file, Replace(new_text, "floor: 0x90, facing: NE", "floor: 0x90")}}, new_file, "a new game without its facing");
        state_refused({{new_file, Replace(new_text, "flags_set: [0x13B]", "flags_set: [0x200]")}}, new_file, "a flag past the flags");
        state_refused({{new_file, Replace(new_text, "flag_bytes: {0x3B: 0x03}", "flag_bytes: {0x40: 0x03}")}}, new_file, "a flag byte past the flags");
        // The intro's end: its cutscenes named, the rest read from their steps (CutsceneFiles::ReadIntroEnd)
        const std::string intro = "intro_end: {cutscenes: [Cutscene274, Cutscene275]}";
        state_refused({{new_file, Replace(new_text, intro, "intro_end: {cutscenes: [Cutscene274, Cutscene999]}")}}, new_file,
                      "an intro's end cutscene there isn't");
        state_refused({{new_file, Replace(new_text, intro, "intro_end: {cutscenes: [Cutscene275]}")}}, new_file,
                      "an intro's end that takes no item");
        state_refused({{new_file, Replace(new_text, intro, "intro_end: {consume_item: 29}")}}, new_file, "the intro's end's old form");
        {
            const std::string file = "cutscenes/Cutscene275.yaml";
            state_refused({{file, std::string("Index: 275\nRaw: {reason: test, bytes: \"4E75\"}\n")}}, file, "an intro's end cutscene in Raw code");
            // Its room edited: the game proper starts there
            const auto moved = ArchiveOverlay::Open(zip, {{file, Replace(files.ReadText(file), "set: {room: Room148}", "set: {room: Room149}")}});
            CHECK_MSG(moved->GetGameStateError().empty() && moved->GetCutscenesError().empty(), where + "a cutscene's room edited reads");
            CHECK_MSG(Thrown([&] { CHECK_MSG(moved->GetNewGameRules().intro_end.location.room == 149, where + "the intro's end moves with Cutscene275's room"); })
                          .empty(), where + "the moved intro's end reads");
        }
        state_refused({{names_file, names_text + "0x200: PAST\n"}}, names_file, "a name for a flag past the flags");
        state_refused({{names_file, names_text + "0x001: lower_case\n"}}, names_file, "a name that isn't one");
        state_refused({{names_file, names_text + "0x000: AGAIN\n"}}, names_file, "a flag named twice");
        state_refused({{music_file, Replace(music_text, "silent_while_flag: 0x13B", "silent_while_flag: 0x200")}}, music_file,
                      "a music flag past the flags");
        {
            // The music and the spawn rules: the rooms and entities, which hold them
            const auto no_swaps = ArchiveOverlay::Open(zip, {{music_file, Replace(music_text, "swaps:", "swapped:")}});
            CheckRefused(no_swaps->GetRoomsError(), music_file, where + "music without its swaps");
            const auto one_room = ArchiveOverlay::Open(zip, {{spawn_file, Replace(spawn_text, "Room421", "NoSuchRoom")}});
            CheckRefused(one_room->GetEntitiesError(), spawn_file, where + "an exempt room there isn't");
            const auto no_key = ArchiveOverlay::Open(zip, {{spawn_file, Replace(spawn_text, "life_stock_max_health:", "max_health:")}});
            CheckRefused(no_key->GetEntitiesError(), spawn_file, where + "a spawn rule key there isn't");
            const auto loud = ArchiveOverlay::Open(zip, {{spawn_file, Replace(spawn_text, "sound: 0x52", "sound: 0x100")}});
            CheckRefused(loud->GetEntitiesError(), spawn_file, where + "an alarm sound past a byte");
            const auto silent = ArchiveOverlay::Open(zip, {{spawn_file, Replace(spawn_text, "beeps: 30", "beeps: 0")}});
            CheckRefused(silent->GetEntitiesError(), spawn_file, where + "an alarm of no beeps");
        }
        {
            // A room's flags past the state's: the room is refused
            const std::string room_file = "rooms/Room596.yaml";
            const std::string room_text = files.ReadText(room_file);
            const auto visit = ArchiveOverlay::Open(zip, {{room_file, Replace(room_text, "room_visit_flag: 492", "room_visit_flag: 800")}});
            CheckRefused(Thrown([&] { visit->GetRoom(596); }), "Room596.yaml", where + "a visit flag past the rooms visited");
            const auto sold = ArchiveOverlay::Open(zip, {{room_file, Replace(room_text, "lifestock_flag: 352", "lifestock_flag: 512")}});
            CheckRefused(Thrown([&] { sold->GetRoom(596); }), "Room596.yaml", where + "a Life Stock flag past the flags");
            const auto missing = ArchiveOverlay::Open(zip, {{room_file, Replace(room_text, "lifestock_flag: 352", "")}});
            CheckRefused(Thrown([&] { missing->GetRoom(596); }), "Room596.yaml", where + "no Life Stock flag key");
            // Without a state, the rooms' flags aren't checked against it
            const auto stateless = ArchiveOverlay::Open(zip, {{state_file, std::nullopt},
                {room_file, Replace(room_text, "lifestock_flag: 352", "lifestock_flag: 512")}});
            CHECK_MSG(Thrown([&] { stateless->GetRoom(596); }).empty(), where + "without a state, a room's flags read");
        }
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: %s DISASSEMBLY_DIR [ARCHIVE.zip...]\n", argv[0]);
        return 2;
    }
    const std::filesystem::path dir = argv[1];
    // The flags' names, for the YAML's comments, as the exporter has them
    Landstalker::Labels::InitDefaults();
    for (const std::string release : RELEASES)
    {
        const std::string stem = "landstalker_" + release;
        try
        {
            const Rom rom((dir / (stem + ".bin")).string());
            const RoomData rooms_rom(rom);
            const SpriteData sprites_rom(rom);
            CheckValues(rooms_rom, sprites_rom, release, "the ROM");
            const RoomData rooms_asm(dir / (stem + ".asm"));
            const SpriteData sprites_asm(dir / (stem + ".asm"));
            CheckValues(rooms_asm, sprites_asm, release, "the disassembly");
            const auto names = RoomNames(rooms_rom);
            CHECK_MSG(rooms_rom.GetGameStateRulesYaml() == rooms_asm.GetGameStateRulesYaml() &&
                          rooms_rom.GetNewGameRulesYaml() == rooms_asm.GetNewGameRulesYaml() &&
                          rooms_rom.GetRoomMusicYaml() == rooms_asm.GetRoomMusicYaml() &&
                          sprites_rom.GetEntitySpawnRulesYaml(names) == sprites_asm.GetEntitySpawnRulesYaml(names),
                      Name(release, "ROM and disassembly YAML agree"));
            CheckRomPatches(rom, release);
            CheckUnchangedFits(rom, release);
            if (release == "us")
            {
                CheckRomWriteBack(rom);
                CheckRefusals(rom);
            }
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, Name(release, std::string("threw: ") + e.what()));
        }
    }
    for (const auto& [what, run] : std::vector<std::pair<std::string, std::function<void()>>>{
             {"the disassembly write back", [&] { CheckAsmWriteBack(dir); }},
             {"the DISABLE_INTRO build", [&] { CheckDisableIntro(dir); }},
             {"the flag labels", [&] { CheckFlagLabels(dir); }}})
    {
        try
        {
            run();
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, what + " threw: " + e.what());
        }
    }
    for (int i = 2; i < argc; ++i)
    {
        try
        {
            CheckArchive(argv[i]);
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, std::string(argv[i]) + " threw: " + e.what());
        }
    }
    std::printf("ll_state_read_test: %d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed ? 1 : 0;
}
