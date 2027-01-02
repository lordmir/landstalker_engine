#include "RoomSession.h"
#include "EngineWorld.h"
#include "RoomMusic.h"
#include "SoundIds.h"
#include "state/GameRules.h"
#include "SpriteOrder.h"
#include "TileSwaps.h"
#include "dialogue/TextPrinter.h"
#include "items/LifeStock.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <numeric>
#include <sstream>
#include <stdexcept>

namespace
{
    // The sound effects (trap #0 commands, as the game queues them)
    using namespace SoundIds;
    // A step up a ladder sounds when the frame counter's low bits are all clear: every 4th frame
    constexpr uint16_t CLIMB_SOUND_MASK = 3;

    constexpr int LEVEL_HEIGHT = 16; // z per heightmap level (g_RoomMinHeight is a level's)

    constexpr int BLACK = 7;
    constexpr int FRAMES_PER_FADE_STEP = 3; // Sleep(2)

    // Where the game projects a sprite (ProjectSpriteToScreen, spriterender.asm), its anchor
    // relative to the player's, which its camera keeps at (160, 104) on its 320x224 screen: from
    // 192 pixels left of it to 191 right (32 past either side of the screen, ScreenX $60-$1DF),
    // and from 104 up (the top of the screen, ScreenY $80) to 127 down (where the sum of its
    // distances from the camera along x and y reaches $100, the other test it makes). Code, the
    // same in every release. (The game's sum is off by one on every other frame, g_VScrollParity:
    // so this is right to within a pixel.)
    constexpr int GAME_SPRITES_LEFT = -192;
    constexpr int GAME_SPRITES_RIGHT = 192;
    constexpr int GAME_SPRITES_TOP = -104;
    constexpr int GAME_SPRITES_BOTTOM = 128;
}

RoomSession::RoomSession(RoomLoader loader, const PhysicsRules& physics, const InputPlaybackRules& playback,
                         const RoomMusic& music, RoomEntities::Data entity_data, std::shared_ptr<GameState> state,
                         RoomTransitions transitions)
    : loader(std::move(loader))
    , music(music)
    , statue_effect(static_cast<VisualEffect::Id>(physics.statue_effect))
    , statue_health(physics.statue_health)
    , statue_sound(physics.statue_sound)
    , transitions(std::move(transitions))
    , state(std::move(state))
    , player(physics, playback)
    , entities(std::move(entity_data))
{
    const RoomEntities::Data& data = entities.GetData();
    actions = PlayerActions(PlayerActions::Data{data.actions, data.room_characters, data.types, data.rules, data.room_shop});
    if (data.actions)
    {
        player.SetSpriteRules(data.actions->sprite.own_graphic, data.actions->sprite.hurt_flicker_mask);
        const ActionRules::SwordPose& pose = data.actions->sword_pose;
        player.SetAttackPose({pose.away, pose.towards, {0, pose.frames[0], pose.frames[1], pose.frames[2]}});
    }
    behaviours = EntityBehaviours(EntityBehaviours::Data{data.behaviours, data.rules, data.types, data.log, data.actions},
                                  data.extra_bindings);
    guard.SetLog(data.log);
    if (data.scripts)
    {
        scripts = std::make_unique<script::ScriptSession>(data.scripts, data.log, data.script_resources, data.script_options);
    }
}

void RoomSession::RestartScripts()
{
    if (scripts)
    {
        scripts->Restart();
    }
    scripts_started = false;
    room_load_pending = room.has_value();
    lua_entries_failed.clear();
    lua_entries_logged.clear();
}

EntityBehaviours::Session RoomSession::LuaSession()
{
    const bool damage = state && damage_rules && equipment_rules;
    EntityBehaviours::Session session{state.get(), scripts.get(), room_index, room_serial, bgm.value_or(0),
                                      &player.GetPlayback(), &player, damage,
                                      damage ? GameRules::PlayerDefence(*state, *equipment_rules) : uint16_t{0}, &player.GetPendingHit(),
                                      damage ? damage_rules.get() : nullptr, damage && status_rules ? status_rules.get() : nullptr,
                                      state && enemy_rules, player_damage_off, {}};
    session.load_sprites = [this]() {
        // ProjectAllSprites from the sprite table as UpdateEntities has left it so far: each entity
        // where its body is now (its pose as last drawn: UpdateFrames hasn't run), the player as
        // EB_RotatePlayer turned them; then the status icon's step (LoadSprites)
        if (!room)
        {
            return;
        }
        const SpriteList& bodies = player.GetSprites();
        const std::size_t count = ListLength(); // (ProjectAllSprites stops at the list's end)
        for (std::size_t i = 0; i < count && i + 1 < bodies.size(); ++i)
        {
            entities.Sync(i, bodies[i + 1], room->map, false);
        }
        LoadSprites();
    };
    return session;
}

std::string RoomSession::RoomName() const
{
    return !room || room->info.name.empty() ? "Room " + std::to_string(room_index) : room->info.name;
}

void RoomSession::StartScripts(world::World& world)
{
    if (!scripts)
    {
        return;
    }
    if (scripts->StartsAtFirstFrame())
    {
        scripts->Get();
    }
    script::ScriptHost* host = scripts->Peek();
    if (!host || scripts_started)
    {
        return;
    }
    scripts_started = true;
    if (host->HasHook("session_start"))
    {
        host->CallHook("session_start", world);
    }
}

void RoomSession::DispatchHook(std::string_view hook, std::initializer_list<int64_t> args)
{
    script::ScriptHost* host = scripts ? scripts->Peek() : nullptr;
    if (!host || !host->HasHook(hook))
    {
        return;
    }
    behaviours.SetSession(LuaSession());
    std::vector<uint8_t> sounds;
    EngineWorld world(EngineWorld::Parts{behaviours, player.GetSprites(), sounds, random});
    const std::vector<int64_t> values(args);
    host->CallHook(hook, world, values);
    // Kept only for a call's own rollback
    behaviours.GetJournal().Clear();
    events.sounds.insert(events.sounds.end(), sounds.begin(), sounds.end());
}

void RoomSession::Enter(RoomGraphics new_room, EnterMode mode)
{
    const EntityPosition start = FindPlayerStart(new_room);
    Enter(std::move(new_room), start, mode);
}

void RoomSession::Enter(RoomGraphics new_room, const EntityPosition& start, EnterMode mode)
{
    EnterAt(std::move(new_room), start, nullptr, mode);
}

void RoomSession::Enter(RoomGraphics new_room, const EntityPosition& start, const FloorEvent& arrival, EnterMode mode)
{
    EnterAt(std::move(new_room), start, &arrival, mode);
}

void RoomSession::StartGame(RoomGraphics new_room, const GameStart& start)
{
    // CSA_0113: LookupWarpDestination (GameStart.h's), clr.b d0, LoadRoom_0: mode 0's arrival,
    // where they stand, from the floor the room left gave them
    FloorEvent arrival;
    arrival.kind = FloorEvent::Kind::DEBUG_WARP;
    arrival.room = new_room.info.index;
    arrival.left_floor = start.left_floor;
    EnterAt(std::move(new_room), start.position, &arrival, EnterMode::GAME, &start);
}

void RoomSession::EnterAt(RoomGraphics new_room, const EntityPosition& start, const FloorEvent* arrival, EnterMode mode,
                          const GameStart* game_start)
{
    const bool player_palette = LoadRoomMap(new_room, mode);
    if (state && mode != EnterMode::GAME)
    {
        // A debug key leaves behind whatever had hidden the player (an item's post-use, the Massan
        // rescue, a cutscene), and what would have shown them again: IF_NO_DRAW cleared
        state->transient.combat.no_draw = false;
    }
    // (Their flags and appearance, which their arrival reads)
    SyncPlayerCombat();
    player.Enter(new_room, start);
    actions.OnEnter();
    if (arrival)
    {
        // As Load has them arrive (LoadRoom_0: SetPlayerArrivalZ, then InitSprites)
        player.Arrive(new_room, *arrival);
    }
    else
    {
        player.LoadPose(); // (LoadRoom_0's, as every load of a room)
    }
    StorePlayerSprite();
    if (game_start && game_start->playback_word)
    {
        // The intro's lock (CSA_0112's move.w #$FE,(g_ControllerPlayback).l), which CSA_0113's load
        // keeps: LoadRoom_0 doesn't run InitLoadGameState
        player.SetPlaybackWord(*game_start->playback_word, ControllerPlayback::Owner::Kind::CSA);
    }
    tiles.Reset(new_room);
    palettes.Reset(new_room);
    friday_next_cram.clear();
    room_index = new_room.info.index;
    room = std::move(new_room);
    transition = {};
    steps.clear();
    gaia.reset();
    shake.reset(); // (CB12B)
    shake_swaps_shown = 0;
    // (EB fix-up) A shake's VBlanks paid ahead and the entities owed after it go with it (a room
    // change can't come while its frames run: IsBusy; kept consistent all the same)
    shake_prepaid = 0;
    resume_entities.reset();
    sword_colours.reset();
    DropCutscene();
    DropItemPostUse();
    const bool player_flashed = DropScripts();
    resume_text = false;
    step_frame = 0;
    pause = Pause::NONE;
    resume = Pause::NONE;
    menu_closed = false;
    bell_due = false;
    SetDarkness(0);
    blanked = false;
    blank_after_frame = false;
    window = false;
    load_beeps = 0;
    load_music.reset();
    events = Events{};
    events.player_palette_changed = player_palette || player_flashed;
    ClearStatusCounts();
    // The room's sprites, as the game loads the room (InitSprites, then LoadSprites)
    LoadRoomState(mode);
    // The player's entry built by InitRoomSpriteGfx (always), then by LoadSprites (listed)
    LoadPlayerTiles();
    StopCompressedRotating();
    StepStatusIcon(true);
    LoadSprites();
    // A Life Stock's alarm, as LoadRoom_0 sounds it (but for a reload, which the game has no
    // such load for)
    if (mode != EnterMode::DEBUG_RELOAD && StartLifeStockAlarm())
    {
        pause = Pause::EFFECT;
        SetDarkness(BLACK);
        steps.push_back({Step::Kind::ALARM, load_beeps + 1});
    }
    if (game_start)
    {
        // StartGame, after the load: the screen black (CSA_0113's FadeOutToDarkness), then
        // FadeFromBlack (screeninit.asm:29), seven steps of DarkenActivePalette and Sleep(1), as
        // GameOver's FadeToBlack; then the rest of the frame CSA_0113 ran in (GAME_START: Tick)
        pause = Pause::GAME_START;
        SetDarkness(BLACK, true);
        steps.push_back({Step::Kind::START_FADE, combat::FADE_TO_BLACK_STEPS * combat::FADE_TO_BLACK_STEP_FRAMES});
    }
}

bool RoomSession::StartLifeStockAlarm()
{
    const auto& rules = entities.GetData().rules;
    if (entities.LifeStockAlarms() == 0 || !rules)
    {
        return false;
    }
    load_beeps = entities.LifeStockAlarms() * rules->life_stock_alarm_beeps;
    load_beep_sound = rules->life_stock_alarm_sound;
    load_music = events.music;
    events.music.reset();
    return true;
}

void RoomSession::SoundLifeStockAlarm()
{
    if (load_beeps > 0)
    {
        events.sounds.push_back(load_beep_sound);
        --load_beeps;
    }
    else if (load_music)
    {
        events.QueueMusic(load_music);
        load_music.reset();
    }
}

void RoomSession::Leave()
{
    const std::size_t before_leave = events.sounds.size();
    if (room)
    {
        DispatchHook("room_leave", {room_index});
    }
    const std::vector<uint8_t> leave_sounds(events.sounds.begin() + static_cast<std::ptrdiff_t>(before_leave), events.sounds.end());
    player.Leave();
    tiles.Reset(RoomGraphics{});
    palettes.Reset(RoomGraphics{});
    friday_next_cram.clear();
    entities.Clear();
    behaviours.Clear();
    sprites.clear();
    room.reset();
    transition = {};
    steps.clear();
    gaia.reset();
    shake.reset(); // (CB12B)
    shake_swaps_shown = 0;
    // (EB fix-up) A shake's VBlanks paid ahead and the entities owed after it go with it (a room
    // change can't come while its frames run: IsBusy; kept consistent all the same)
    shake_prepaid = 0;
    resume_entities.reset();
    sword_colours.reset();
    DropCutscene();
    DropItemPostUse();
    DropScripts();
    resume_text = false;
    step_frame = 0;
    pause = Pause::NONE;
    resume = Pause::NONE;
    menu_closed = false;
    bell_due = false;
    SetDarkness(0);
    blanked = false;
    blank_after_frame = false;
    window = false;
    load_beeps = 0;
    load_music.reset();
    events = Events{};
    // The room_leave hook's sounds, still to play
    events.sounds = leave_sounds;
    room_load_pending = false;
}

bool RoomSession::LoadRoomMap(RoomGraphics& new_room, EnterMode mode)
{
    // LoadRoom_0 (mapload.asm:157-184): the state's bookkeeping first (the scratch flags, the duel's
    // health, the room visited), then the room's map with the swaps its flags apply
    // (LoadRoomParams' CheckRoomGfxFlags), then the player and the sprites (InitSprites), then the
    // music (LoadRoomMusic). With no state every flag is clear: only the swaps that always apply.
    if (state && mode == EnterMode::GAME)
    {
        GameRules::OnRoomLoad(*state, new_room.info.visit_flag);
    }
    else if (state && mode == EnterMode::DEBUG)
    {
        // mapload.asm:161, which the game's own room-stepping cheat runs too (debugcheats.asm:78)
        GameRules::ClearRoomScratch(*state);
    }
    // (SetRoomPal comes first, for every kind of load: LoadRoomParams)
    loaded_palette = new_room.palette;
    ApplyRoomLighting(new_room);
    loaded_map = new_room.map;
    ApplyRoomLoadTileSwaps(new_room, [this](uint16_t flag) { return state && state->flags.IsSet(flag); });
    // InitPlayerForRoom, which the game's room-stepping cheat's LoadRoom_0 comes to too
    return state && mode != EnterMode::DEBUG_RELOAD && GameRules::InitPlayerForRoomLook(*state, new_room.info.index);
}

void RoomSession::ApplyRoomLighting(RoomGraphics& r) const
{
    // SetRoomPal (mapload.asm:663): CheckIfRoomIsLit's carry loads LabrynthLitPal in place of the room's
    // palette. The game skips the copy of a palette it has already (g_CurPalIdx), and a lit room keeps its
    // own's index there: a door from a lit room to an unlit one of the same palette leaves it lit. Not done
    // here (it's only the look): each room shows as its flag says.
    const bool lit = state && GameRules::CheckIfRoomIsLit(r.info.lantern_flag, state->flags) == GameRules::Lantern::LIT;
    r.palette = lit && r.lit_palette ? *r.lit_palette : loaded_palette;
}

void RoomSession::ReloadRoomMap()
{
    if (!room)
    {
        return;
    }
    const PaletteLine palette = room->palette;
    ApplyRoomLighting(*room);
    if (room->palette != palette)
    {
        events.palette_changed = palettes.SetBase(room->palette) || events.palette_changed;
    }
    const RoomMap before = room->map;
    room->map = loaded_map;
    ApplyRoomLoadTileSwaps(*room, [this](uint16_t flag) { return state && state->flags.IsSet(flag); });
    if (room->map.foreground != before.foreground || room->map.background != before.background ||
        room->map.heightmap != before.heightmap)
    {
        player.SetMap(room->map);
        events.map_changed = true;
    }
}

void RoomSession::LoadRoomState(EnterMode mode)
{
    // A new room's serial as its entities spawn: the handles room_spawn makes are the room's
    ++room_serial;
    ResetEntities(mode);
    // A lock carried in that no entity here can release or take over (the room 751 clear, a room
    // action, has run)
    behaviours.SetSession(LuaSession());
    guard.OnRoomLoad(player.GetPlayback(), behaviours, ListLength(), room_serial, EngineWorld::SessionFeatures(LuaSession()), RoomName());
    room_load_pending = true;
    // The room's track (RoomInfo::music, its music index's) as the flags change it; while the
    // silent flag is set nothing starts and g_BGM stays as it was. With no state, the room's track.
    events.QueueMusic(state ? SelectRoomMusicTrack(music, room->info.music, state->flags) : std::optional<uint8_t>(room->info.music));
    if (events.music)
    {
        bgm = events.music;
    }
}

void RoomSession::RunRoomActions(EnterMode mode)
{
    room_action_load = RoomActionLoad{};
    if (!entities.HasData())
    {
        return;
    }
    const auto& list = entities.GetData().room_actions;
    RoomActionLoad& load = room_action_load;
    load.ran = list != nullptr;
    // What the chain reads (customroomactions1.asm): g_CurrentRoom, the story's variant loaded;
    // g_OriginalRoom, as the room change left it (with no state, the room); g_BGM, the previous
    // room's track still (LoadRoomMusic comes after InitSprites; 0 before any track has started,
    // where the game's intro has left its own: script music doesn't write g_BGM, only LoadRoomMusic,
    // StartGame's intro and CSA_010F do);
    // whether it is a big-tree room; the second pad, which the engine never holds
    load.inputs.room = room_index;
    load.inputs.original_room = state ? state->original_room : room_index;
    load.inputs.music = bgm.value_or(0);
    load.inputs.has_warp_tree = room->info.has_warp_tree;
    const SpriteList& bodies = player.GetSprites();
    load.player = bodies.empty() ? SpriteBody{} : bodies.front();
    load.playback = player.GetPlaybackWord();
    uint16_t playback = load.playback;
    const std::string name = room->info.name.empty() ? "Room " + std::to_string(room_index) : room->info.name;
    // For the mods' Lua (docs/lua_api.md, Room spawn) the rest of the story is the session's
    // (EngineWorld: declared values, the story's writes, items, chests, sounds, random numbers, in
    // the behaviours' journal), its sounds the load's
    behaviours.SetSession(LuaSession());
    std::vector<uint8_t> lua_sounds;
    EngineWorld story(EngineWorld::Parts{behaviours, player.GetSprites(), lua_sounds, random});
    RoomAct::SpawnWorld world(RoomAct::SpawnWorld::Parts{entities.GetRecords(), load.player, state.get(), &playback,
                                                         entities.GetData().rules.get(), room_index, name, &story,
                                                         load.inputs.original_room, load.inputs.music});
    const auto& log = entities.GetData().log;
    // The session's Lua, if the archive lists modules: made as its first room's entities spawn,
    // then session_start, before any of the room's Lua (seeing the room as room_spawn does)
    StartScripts(world);
    // What the room actions read: the records and the flags as InitialiseSprites and that
    // session_start left them
    load.spawned = entities.GetRecords();
    if (state)
    {
        load.flags = state->flags;
    }
    // The room's Lua (its lua: room actions, then room_spawn) is one dispatch: one limits.dispatch
    // of its own, opened at its first call
    struct Dispatch
    {
        script::ScriptHost* host = nullptr;
        void Open(script::ScriptHost* with)
        {
            if (!host && with)
            {
                host = with;
                host->BeginOneShot();
            }
        }
        ~Dispatch()
        {
            if (host)
            {
                host->EndOneShot();
            }
        }
    } dispatch;
    const RoomAct::LuaEntry lua = [&](std::size_t index) {
        RunLuaEntry(list->entries.at(index), index, world, load.inputs,
                    [&dispatch](script::ScriptHost* host) { dispatch.Open(host); });
    };
    if (list)
    {
        try
        {
            RoomAct::Run(*list, world, load.inputs, load.report, lua);
        }
        catch (const std::exception& e)
        {
            // An entry the reader should have refused: what it wrote is kept, as far as it got, and
            // what it did before (load.report) is logged below
            if (log)
            {
                log(name + "'s room actions stopped: " + e.what());
            }
        }
    }
    // A host a lua: entry made (an archive without modules): its session_start now
    StartScripts(world);
    // The room_spawn hook, after the room actions, before the flag tables (CheckFlags' point); a
    // debug load logs the flags it changes, as the room actions'
    std::optional<FlagSet> before_hook;
    if (script::ScriptHost* host = scripts ? scripts->Peek() : nullptr; host && host->HasHook("room_spawn"))
    {
        dispatch.Open(host);
        if (mode != EnterMode::GAME && state && log)
        {
            before_hook = state->flags;
        }
        const int64_t args[] = {load.inputs.room, load.inputs.original_room};
        host->CallHook("room_spawn", world, args);
    }
    // Kept only for a call's own rollback
    behaviours.GetJournal().Clear();
    events.sounds.insert(events.sounds.end(), lua_sounds.begin(), lua_sounds.end());
    // The word as the room actions and the spawn-time Lua left it, its owner the last of them
    if (world.PlaybackWrittenBy() != RoomAct::SpawnWorld::PlaybackWriter::NONE)
    {
        player.SetPlaybackWord(playback, world.PlaybackWrittenBy() == RoomAct::SpawnWorld::PlaybackWriter::LUA
                                             ? ControllerPlayback::Owner::Kind::LUA
                                             : ControllerPlayback::Owner::Kind::ROOM);
    }
    load.after = entities.GetRecords();
    if (!log)
    {
        return;
    }
    for (const std::string& note : load.report.notes)
    {
        log(name + ": " + note);
    }
    // A record the Lua gave a Y of $7F under an X that isn't (the game's parked by Y alone: its
    // FindSpritesUnderneath passes it over) is placed as a cell; said, as the engine doesn't keep it
    for (std::size_t k = 0; dispatch.host && k < load.after.size() && !load.after[k].ends_list; ++k)
    {
        if (load.after[k].parked == SpriteBody::Parked::NO && load.after[k].y == 0x7F)
        {
            log(name + ": entity " + std::to_string(k) +
                "'s Lua left it y 0x7F under an x that isn't 0x7F (the game's parked by Y alone): placed as a cell; "
                "hide() it, or set x = 0x7F too");
        }
    }
    // A debug load (Page Up and Down, or a flag toggled) says what the room's actions did to the
    // story's flags, which the debug keys show
    if (mode != EnterMode::GAME && list)
    {
        for (const RoomAct::Report::FlagChange& change : load.report.flag_changes)
        {
            std::ostringstream message;
            message << name << ": room action " << list->entries.at(change.entry).where << " " << (change.set ? "sets" : "clears")
                    << " flag 0x" << std::hex << std::uppercase << change.flag;
            log(message.str());
        }
    }
    for (std::size_t flag = 0; before_hook && flag < state->flags.Count(); ++flag)
    {
        const bool set = state->flags.IsSet(static_cast<uint16_t>(flag));
        if (set != before_hook->IsSet(static_cast<uint16_t>(flag)))
        {
            std::ostringstream message;
            message << name << ": the room_spawn hook " << (set ? "sets" : "clears") << " flag 0x" << std::hex << std::uppercase << flag;
            log(message.str());
        }
    }
}

void RoomSession::RunLuaEntry(const RoomAct::Entry& entry, std::size_t index, RoomAct::SpawnWorld& world,
                              const RoomAct::Inputs& inputs, const std::function<void(script::ScriptHost*)>& open)
{
    const auto& log = entities.GetData().log;
    const auto say = [&log](const std::string& message) {
        if (log)
        {
            log(message);
        }
    };
    if (!entry.lua || lua_entries_failed.contains(index))
    {
        return; // failed before (logged then): passed over, its key and continue kept
    }
    // Every message names the entry by its short name: the host's (a fault, a syntax error) as
    // its chunk, "<name> (Lua) line 2: ...", already; the others are given it. The suffixes on the
    // first line, then the traceback.
    const std::string& shown = entry.name.empty() ? entry.where : entry.name;
    const auto named = [&shown](const std::string& message) {
        return message.starts_with(shown) ? message : shown + ": " + message;
    };
    const auto fail = [&](const std::string& why, const std::string& traceback = {}) {
        lua_entries_failed.insert(index);
        say("Lua: " + named(why) + " (not run again this session)" + (traceback.empty() ? "" : "\n" + traceback));
    };
    // The session's Lua made now if it isn't yet (an archive without modules: at its first lua:)
    script::ScriptHost* host = scripts ? scripts->Get() : nullptr;
    if (!host)
    {
        fail(scripts && !scripts->Error().empty() ? scripts->Error() : "the archive's Lua didn't load (see the log)");
        return;
    }
    open(host);
    script::ScriptHost::FunctionRef function;
    try
    {
        function = host->RoomAction(entry.where, *entry.lua, shown);
    }
    catch (const std::exception& e)
    {
        fail(e.what());
        return;
    }
    const int64_t args[] = {inputs.room, inputs.original_room};
    const script::ScriptHost::Outcome outcome = host->CallRoomAction(function, world, args);
    switch (outcome.kind)
    {
    case script::ScriptHost::Outcome::Kind::MET:
        return;
    case script::ScriptHost::Outcome::Kind::NOT_MET:
        // Stopped by the dispatch's total, not its own budget (undone), or not run (it was spent
        // already): run again at the next load
        if (lua_entries_logged.insert(index).second)
        {
            say("Lua: " + named(outcome.message) +
                (outcome.instructions > 0 ? " (undone; run again at the next load)" : " (run at the next load)"));
        }
        return;
    case script::ScriptHost::Outcome::Kind::FAULT:
    case script::ScriptHost::Outcome::Kind::UNSUPPORTED:
        break;
    }
    fail(outcome.message + " (its writes undone)", outcome.traceback);
}

void RoomSession::ResetEntities(EnterMode mode)
{
    // InitSprites (loadroomsprites.asm:6-12): InitialiseSprites spawns the entities' records, their
    // scripts loaded and their Init* fields saved; then CheckFlags (:655-663) changes them:
    // DoCustomRoomActions (the room actions), then the flag tables
    entities.Spawn(*room, state.get());
    // The refill room's opened chests closed again (LookupSpriteGfxIndex's bclr)
    if (state)
    {
        for (const uint8_t chest : entities.RefilledChests())
        {
            state->chests.Set(chest, false);
        }
    }
    RunRoomActions(mode);
    entities.ApplyFlagTables(*room, state ? &state->flags : nullptr);
    // Their bodies follow the player's, in room order, up to the end of the list (InitSpritePositions:
    // each placed in turn, lifting the player or parked by what's in the way)
    entities.Place(*room);
    SpriteList& bodies = player.GetSprites();
    bodies.resize(1);
    // (CB10) Room for the spawn slots past the room's entities (EntityBehaviours::SPAWN_SLOTS)
    bodies.reserve(1 + std::max(entities.GetEntities().size(), EntityBehaviours::SPAWN_SLOTS));
    const auto& spawn_rules = entities.GetData().rules;
    const auto parking = spawn_rules ? std::optional<uint8_t>(spawn_rules->overlap_parking_sprite) : std::nullopt;
    for (std::size_t i = 0; i < entities.GetEntities().size(); ++i)
    {
        // Those behind the load's end (a release that keeps them: RoomEntities::LoadEnd) as the game
        // leaves them, InitSpritePositions stopped before them
        if (i >= entities.LoadEnd())
        {
            bodies.push_back(entities.GetBody(i, *room, player.GetRules()));
            continue;
        }
        player.AddRoomSprite(entities.GetBody(i, *room, player.GetRules()), parking);
    }
    projected.reset();
    // Their scripts and spawns, from the records
    behaviours.Reset(*room, entities.GetRecords(), bodies);
}

bool RoomSession::IsInGameWindow(int dx, int dy)
{
    return dx >= GAME_SPRITES_LEFT && dx < GAME_SPRITES_RIGHT && dy >= GAME_SPRITES_TOP && dy < GAME_SPRITES_BOTTOM;
}

bool RoomSession::IsInView(int dx, int dy, const SpriteSheet& sheet) const
{
    // Anywhere its frame shows in the view (mirrored or not), with a pixel to spare for the view's
    // rounding
    const int reach = std::max(sheet.origin_x, sheet.frame_width - sheet.origin_x); // Across, from the anchor
    const int top = dy - sheet.origin_y;
    const int half_width = view_width / 2 + 1;
    const int half_height = view_height / 2 + 1;
    return dx - reach < half_width && dx + reach > -half_width && top < half_height && top + sheet.frame_height > -half_height;
}

void RoomSession::ListSprites()
{
    // The player, then the room's entities in order (ProjectAllSprites), each with its box and what
    // it stands on, then put in order by those (SortSpritesByDepth)
    sprites.clear();
    // ProjectAllSprites' d6: the entities projected, to the list's end (tst.b (a6); bmi _projDone,
    // spriterender.asm:107-108), for the next controller read's g_RNG
    projected = ListLength();
    if (!room || !player.IsInRoom())
    {
        return;
    }
    SpriteList& bodies = player.GetSprites();
    // The entities after the list's end are out of the room: not projected, sorted or drawn (in a
    // bigger view, or with hidden entities shown, too), their marks left as they are
    const std::size_t in_list = ListLength();
    std::vector<ShownSprite> listed;
    std::vector<SpriteHitbox> boxes;
    // Which of listed are shown: all but those the game lists for RF_LAYOUT_DIRTY alone, hidden or
    // out of the view
    std::vector<bool> shown;
    // Which of listed the game lists (the rest show only in a bigger view, or only when hidden
    // entities are shown), in order
    std::vector<std::size_t> game_listed;
    // Which of listed reload their tiles (_frameLoadSprite: an entity the game lists, not hidden,
    // RF_LAYOUT_DIRTY set in the window or AC_FRAME_DIRTY: RoomEntities::TilesToReload)
    std::vector<bool> reloads;
    // Which of listed are in the game's window (what they show: RoomEntities::GetShownPose)
    std::vector<bool> windowed;
    // Which entities' AC_FRAME_DIRTY LoadSprites leaves (by index: one hidden it lists for
    // RF_LAYOUT_DIRTY, see RoomEntities::Entity::frame_dirty); every other's it takes, reloaded or not
    std::vector<bool> kept(entities.GetEntities().size(), false);
    const PixelPosition centre = player.GetAnchor();
    // The player's IF_NO_DRAW (the hurt flicker): ProjectSpriteToScreen skips them (_offScreen)
    // unless their RF_LAYOUT_DIRTY lists them this frame
    SyncPlayerCombat();
    if (player.HasOwnAnimator())
    {
        LoadPlayerTiles();
    }
    const bool player_hidden = (bodies[0].interact & SpriteBody::IF_NO_DRAW) != 0;
    player_listed = !player_hidden || bodies[0].layout_dirty;
    player_drawn = !player_hidden;
    if (player_listed || show_hidden)
    {
        if (player_listed)
        {
            game_listed.push_back(listed.size());
        }
        listed.push_back(ShownSprite{std::nullopt, player_tiles, SpritePaletteRef::Player(), centre, player.IsHighPriority(), std::nullopt, std::nullopt});
        listed.back().player_graphic = player_tiles_graphic;
        boxes.push_back(GetSpriteHitbox(player.GetPosition(), player.GetRules().player_size));
        shown.push_back(!player_hidden || show_hidden);
        reloads.push_back(false);
        windowed.push_back(false);
    }
    const auto& all = entities.GetEntities();
    // (xf stage 3) ScreenX as the last ProjectAllSprites left it, the sprites' PrevScreenX (not 0:
    // on screen): one that wasn't has its priority worked out again (_keepPriority's tst.l)
    const std::vector<bool> was_on_screen = on_screen;
    // (CB11) ProjectAllSprites' ScreenX:ScreenY for every sprite, drawn or not: not 0 for one in
    // the game's window, not hidden (SF_HIDDEN, IF_NO_DRAW, parked); _ScreenQuakeAttack reads it
    // at the next frame's HandleAttack. And the sprite table entries LoadSpriteFrames fills from
    // 16: each listed sprite but a hidden one (SF_HIDDEN) gives its frame's pieces (at most 8),
    // or a hit overlay's two; the player's status icon one more.
    on_screen.assign(bodies.size(), false);
    on_screen[0] = !player_hidden;
    vdp_entries = 0;
    using EffectTiles = GameState::Transient::Combat::EffectTiles;
    const EffectTiles f180 = state ? state->transient.combat.effect_tiles.f180 : EffectTiles::NONE;
    const auto pieces_of = [](const SpriteSheet* sheet, const SpritePose& pose) -> std::size_t {
        if (!sheet || pose.animation >= sheet->animations.size() || pose.frame >= sheet->animations[pose.animation].size())
        {
            return 0;
        }
        const std::size_t index = sheet->animations[pose.animation][pose.frame];
        return index < sheet->pieces.size() ? std::min<std::size_t>(sheet->pieces[index], SpriteSheet::MAX_PIECES) : 0;
    };
    const auto overlaid = [](const SpriteBody& body) {
        return (body.interact & SpriteBody::IF_HURT) != 0 && (body.hit_effect & SpriteBody::RF_HIT_EFFECT) != 0;
    };
    if (player_listed)
    {
        const GameState::Transient::Combat* combat = state ? &state->transient.combat : nullptr;
        const bool burn = combat && combat->hurt && (combat->hit_effect & SpriteBody::RF_HIT_EFFECT) != 0;
        const auto sheet = GetSpriteSheet(player_tiles_graphic);
        vdp_entries += burn ? 2 : pieces_of(sheet.get(), player_tiles);
        vdp_entries += state && (state->status & combat::STATUS_ICON_AILMENTS) != 0 ? 1 : 0;
    }
    for (std::size_t i = 0; i < all.size() && i < in_list && i + 1 < bodies.size(); ++i)
    {
        const RoomEntities::Entity& entity = all[i];
        const bool sf_hidden = entity.hidden || entity.hidden_by_flags || entity.parked;
        const bool hidden = sf_hidden || entity.no_draw;
        const PixelPosition anchor = GetEntityAnchor(room->map, entity.position);
        const bool in_window = !hidden && IsInGameWindow(anchor.x - centre.x, anchor.y - centre.y);
        on_screen[i + 1] = in_window;
        kept[i] = bodies[i + 1].layout_dirty && (bodies[i + 1].state_flags & SpriteBody::SF_HIDDEN) != 0;
        if ((in_window || bodies[i + 1].layout_dirty) && !sf_hidden)
        {
            vdp_entries += overlaid(bodies[i + 1]) ? 2 : pieces_of(entity.drawable ? entity.sheet.get() : nullptr, entity.pose);
        }
    }
    for (std::size_t i = 0; i < all.size() && i < in_list; ++i)
    {
        const RoomEntities::Entity& entity = all[i];
        // (Parked out of the room by a pit, it shows where it was, as a hidden one)
        // (IF_NO_DRAW too: ProjectSpriteToScreen skips it as it does SF_HIDDEN)
        const bool hidden = entity.hidden || entity.no_draw || entity.hidden_by_flags || entity.parked;
        // One the game culls or hides it lists all the same while its RF_LAYOUT_DIRTY is set
        // (_offScreen, spriterender.asm:177-182)
        const bool dirty = i + 1 < bodies.size() && bodies[i + 1].layout_dirty;
        if (!entity.drawable || (!show_hidden && hidden && !dirty))
        {
            continue;
        }
        const PixelPosition anchor = GetEntityAnchor(room->map, entity.position);
        const int dx = anchor.x - centre.x;
        const int dy = anchor.y - centre.y;
        const bool in_window = !hidden && IsInGameWindow(dx, dy);
        const bool game_lists = in_window || dirty;
        const bool show = (!hidden || show_hidden) && (in_window || IsInView(dx, dy, *entity.sheet));
        if (!game_lists && !show)
        {
            continue;
        }
        if (game_lists)
        {
            game_listed.push_back(listed.size());
        }
        // (LoadSpriteFrames skips SF_HIDDEN; _offScreen has cleared RF_LAYOUT_DIRTY for one culled)
        const bool sf_hidden = entity.hidden || entity.hidden_by_flags || entity.parked;
        const bool reload = game_lists && !sf_hidden && ((in_window && dirty) || entities.TilesToReload(i));
        // (xf stage 3) BuildVdpSpriteEntry's _rebuild (spriterender.asm:373-406): a listed sprite
        // LoadSpriteFrames reloads has its priority worked out again, and _buildIfMoved's: one with
        // ACT_REFRESH queued, carried (SF_CARRIED), on a sprite whose Speed's low nibble isn't 0,
        // with AnimAction1 & $3F (PrevAction's low byte: it moved), or that wasn't on screen the
        // frame before (PrevScreenX 0); one that moved has too (Sync). Any other keeps the one its
        // piece buffer holds (_keepPriority: after a swap, the other sprite's). ACT_REFRESH goes as it
        // is read there (bclr), so for one rebuild only; a reload doesn't come to it
        SpriteBody& listed_body = bodies[i + 1];
        constexpr uint16_t ACT_REFRESH = 0x4000;
        const bool support_moving = listed_body.underneath >= 0 && static_cast<std::size_t>(listed_body.underneath) < bodies.size() &&
                                    (bodies[static_cast<std::size_t>(listed_body.underneath)].speed & 0x0F) != 0;
        const bool moved = (listed_body.action & ACT_REFRESH) || (listed_body.state_flags & SpriteBody::SF_CARRIED) ||
                           support_moving || (listed_body.prev_action & 0x3F);
        if (game_lists && !sf_hidden && (reload || moved || i + 1 >= was_on_screen.size() || !was_on_screen[i + 1]))
        {
            entities.RebuildPriority(i, room->map);
        }
        if (game_lists && !sf_hidden && !reload)
        {
            listed_body.action = static_cast<uint16_t>(listed_body.action & ~ACT_REFRESH);
        }
        reloads.push_back(reload);
        windowed.push_back(in_window);
        listed.push_back(ShownSprite{i, entity.pose, entity.palette, anchor, entity.high_priority, std::nullopt, std::nullopt});
        // (CB11) _chkHitOverlay for an entity: the tiles at $F180, this VBlank's half
        if (i + 1 < bodies.size() && overlaid(bodies[i + 1]) && f180 != EffectTiles::NONE)
        {
            listed.back().burn_frame = static_cast<std::size_t>(frame_counter & 1);
            listed.back().overlay_tiles = f180;
        }
        shown.push_back(show);
        if (entity.parked && game_lists)
        {
            // The game sorts it by its box where it is parked
            const SpriteBox& box = bodies[i + 1].box;
            SpriteHitbox parked;
            parked.x_start = box.x_start;
            parked.x_end = box.x_end;
            parked.y_start = box.y_start;
            parked.y_end = box.y_end;
            parked.z = box.z;
            boxes.push_back(parked);
        }
        else
        {
            boxes.push_back(GetSpriteHitbox(entity.position, entity.size));
        }
    }
    // LoadSprites leaves every sprite's RF_LAYOUT_DIRTY clear: _offScreen clears it for one culled
    // or hidden, _frameLoadSprite for one shown (spriterender.asm:179, :338); to the list's end
    for (std::size_t i = 0; i < bodies.size() && i <= in_list; ++i)
    {
        bodies[i].layout_dirty = false;
    }
    // What each stands on (its body's, the player's body first, then the entities'), as an index
    // into boxes: one not among them past their end
    std::vector<int> box_of_body(bodies.size(), static_cast<int>(boxes.size()));
    for (std::size_t k = 0; k < listed.size(); ++k)
    {
        box_of_body.at(listed[k].entity ? *listed[k].entity + 1 : 0) = static_cast<int>(k);
    }
    for (std::size_t k = 0; k < listed.size(); ++k)
    {
        const int underneath = bodies.at(listed[k].entity ? *listed[k].entity + 1 : 0).underneath;
        boxes[k].underneath = underneath < 0 ? -1 : box_of_body.at(static_cast<std::size_t>(underneath));
    }
    // The sprites the game lists, in its order: sorted with no others in the list, as any other
    // sprite can change how they end up (SortSpritesByDepth). Then those it lists that aren't
    // shown go.
    std::vector<std::size_t> order = game_listed;
    SortSpritesByDepth(order, boxes);
    // LoadSpriteFrames' reloads in that order (a slot shared holds the last one's frame), then each
    // listed entity shows its slot's frame (RoomEntities::GetShownPose; one shown in a bigger view
    // alone, as it would show in the game's, unless its pose has changed since it last loaded it)
    std::vector<std::size_t> reloaded;
    for (const std::size_t index : order)
    {
        if (reloads[index])
        {
            reloaded.push_back(*listed[index].entity);
        }
    }
    entities.ReloadSpriteTiles(reloaded, kept, in_list);
    for (std::size_t k = 0; k < listed.size(); ++k)
    {
        ShownSprite& sprite = listed[k];
        if (sprite.entity)
        {
            sprite.pose = entities.GetShownPose(*sprite.entity, windowed[k]);
        }
    }
    std::erase_if(order, [&shown](std::size_t index) { return !shown[index]; });
    std::vector<std::size_t> to_show;
    for (std::size_t k = 0; k < listed.size(); ++k)
    {
        if (shown[k])
        {
            to_show.push_back(k);
        }
    }
    if (order.size() < to_show.size())
    {
        // The others among them, the game's order kept, each on the right side of any it must be
        // in front of or behind
        order = OrderWithUnlisted(order, to_show, boxes);
    }
    sprites.reserve(order.size());
    for (const std::size_t index : order)
    {
        sprites.push_back(std::move(listed[index]));
    }
    ShowStatusIcon();
}

void RoomSession::MarkPlayerFrame()
{
    if (state)
    {
        state->transient.look.anim_ctrl |= PlayerLook::FRAME_DIRTY;
        SyncPlayerCombat();
    }
}

void RoomSession::LoadPlayerTiles()
{
    const GlobalPose tiles = ResolveGlobalPose(entities.GetData().sheets, player.GetLook().graphic, player.GetPose());
    if (player_tiles_graphic != tiles.graphic)
    {
        events.sprites_changed = true; // (The view may not have this graphic's sheet)
    }
    player_tiles_graphic = tiles.graphic;
    player_tiles = tiles.pose;
}

void RoomSession::StopCompressedRotating()
{
    entities.StopCompressedRotating(player.GetSprites(), ListLength());
    const auto& sheets = entities.GetData().sheets;
    const auto sheet = sheets ? sheets(player_tiles_graphic) : nullptr;
    if (state && sheet && sheet->IsCompressed(player_tiles))
    {
        state->transient.combat.no_rotate = true;
        SyncPlayerCombat();
    }
}

void RoomSession::LoadSprites()
{
    if (room && player.IsInRoom())
    {
        if (player.GetLook().anim_ctrl & PlayerLook::FRAME_DIRTY)
        {
            MarkPlayerFrame(); // (EB_RotatePlayer's, which the player keeps)
        }
        SyncPlayerCombat();
        // ProjectSpriteToScreen, _offScreen and _frameLoadSprite for the player (spriterender.asm:120,
        // :177-186, :337-351): drawn, either mark (RF_LAYOUT_DIRTY, AC_FRAME_DIRTY) loads their frame;
        // hidden, AC_FRAME_DIRTY goes and nothing is loaded, but for RF_LAYOUT_DIRTY, which lists them
        // all the same and is cleared as it does: the frame is then loaded for AC_FRAME_DIRTY alone.
        // Only one SF_HIDDEN that it lists keeps its mark (LoadSpriteFrames leaves it out)
        const SpriteBody& body = player.GetSprites()[0];
        PlayerLook look = player.GetLook();
        const bool marked = (look.anim_ctrl & PlayerLook::FRAME_DIRTY) != 0;
        const bool sf_hidden = (body.state_flags & SpriteBody::SF_HIDDEN) != 0;
        const bool no_draw = (body.interact & SpriteBody::IF_NO_DRAW) != 0;
        if (!sf_hidden && (no_draw ? body.layout_dirty && marked : body.layout_dirty || marked))
        {
            LoadPlayerTiles();
        }
        if (!sf_hidden || !body.layout_dirty)
        {
            look.anim_ctrl = static_cast<uint8_t>(look.anim_ctrl & ~PlayerLook::FRAME_DIRTY);
            player.SetLook(look);
            StorePlayerSprite();
        }
    }
    ListSprites();
    StepStatusIcon(player_listed);
}

void RoomSession::StepStatusIcon(bool built)
{
    // _chkStatusIcon: the player's entry, an ailment the icon shows (andi.b #$0F); LoadStatusGfx
    if (state && status_rules && damage_rules && built && (state->status & combat::STATUS_ICON_AILMENTS) != 0)
    {
        GameState::Transient::Combat& combat = state->transient.combat;
        if (const auto frame = combat::StepStatusIcon(combat.status_icon_counter, state->status, *status_rules))
        {
            combat.effect_tiles.a280 = static_cast<uint8_t>(1 + combat::StatusIconSheetIndex(*frame, *status_rules));
        }
    }
    ShowStatusIcon();
}

void RoomSession::ShowStatusIcon()
{
    std::optional<std::size_t> icon;
    if (state && status_rules && damage_rules && player_drawn && (state->status & combat::STATUS_ICON_AILMENTS) != 0 &&
        state->transient.combat.effect_tiles.a280 != 0)
    {
        icon = state->transient.combat.effect_tiles.a280 - 1u;
    }
    // (CB10) _chkHitOverlay (spriterender.asm:431-467): the player hurt (IF_HURT) with a hit
    // effect bit (RF & 7) shows the burn's two pieces instead of their own, $18 tiles on in an odd
    // VBlank
    std::optional<std::size_t> burn;
    if (state && player_drawn && state->transient.combat.hurt && (state->transient.combat.hit_effect & SpriteBody::RF_HIT_EFFECT) != 0 &&
        state->transient.combat.effect_tiles.x9880 != GameState::Transient::Combat::EffectTiles::NONE)
    {
        burn = static_cast<std::size_t>(frame_counter & 1);
    }
    for (ShownSprite& sprite : sprites)
    {
        if (!sprite.entity)
        {
            sprite.status_icon = icon;
            sprite.burn_frame = burn;
            sprite.overlay_tiles = state ? state->transient.combat.effect_tiles.x9880 : GameState::Transient::Combat::EffectTiles::NONE;
        }
    }
}

void RoomSession::ClearStatusCounts()
{
    // InitPlayerForRoom: clr.b g_StatusAnimCounter; clr.b g_PoisonStepCounter
    if (state)
    {
        state->transient.combat.status_icon_counter = 0;
        state->transient.combat.poison_steps = 0;
    }
}

void RoomSession::QueueSoundsOfTick()
{
    // A step up a ladder's, as the walk plays it (_neLadderAnim, _nwLadderAnim), after the jump's
    // and the action button's (ContinueGameFrame), on this frame's count
    const auto& state = player.GetState();
    if (state.climbed && (frame_counter & CLIMB_SOUND_MASK) == 0)
    {
        events.sounds.push_back(SND_CLIMB);
    }
}

void RoomSession::QueueActionSound(uint8_t sound)
{
    FlushActionSounds();
    events.QueueAction(sound);
}

void RoomSession::FlushActionSounds()
{
    if (action_frame)
    {
        for (const uint8_t sound : action_frame->sounds)
        {
            events.QueueAction(sound);
        }
        action_frame->sounds.clear();
    }
}

void RoomSession::RunGameFrame(const Joypad& pad)
{
    // GameLoop from :25 (gameloop.asm), without the action button (:31), debugging (:28-:29), and
    // what only behaviours, attacks or damage do (:34, :37, :40)
    const Joypad& buttons = player.ReadControls(pad); // :25-:26
    if (controller_entropy && player.ReadPad())
    {
        // UpdateControllerInputs' adds into g_RNG: the pad as it is, d6 as the last LoadSprites
        // (ProjectAllSprites) left it, by the entities it projected (those before the list's end)
        random.Add(ControllerEntropy::Add(controller_entropy->High(projected.value_or(ListLength())), Player::PadBits(raw_pad), 0));
    }
    // :27 CheckForMenuOpen: Start stops the game for the menu, the rest of the frame waiting for it. Held
    // is enough (tst.b g_Controller1State, bpl), since before a text or an effect too; only one held
    // since the menu's close isn't (ReadButtons)
    if (buttons.start && CanOpenMenu())
    {
        events.menu_requested = true;
        events.sounds.push_back(SND_MENU_OPEN);
        pause = Pause::MENU;
        step_frame = 0;
        menu_closed = false;
        steps.push_back({Step::Kind::FADE_OUT, FADE_FRAMES});
        steps.push_back({Step::Kind::MENU, 0});
        steps.push_back({Step::Kind::RELOAD, RELOAD_WAITS}); // (The menu's end counts its frames)
        steps.push_back({Step::Kind::FADE_IN, FADE_FRAMES});
        steps.push_back({Step::Kind::SWORD_GFX, 1}); // (CloseMenu counts its frames)
        RunStep();
        return;
    }
    ContinueGameFrame();
}

void RoomSession::ContinueGameFrame()
{
    // HandleJump starts no jump while something is being picked up (0 < g_CarryPhase < held)
    const RoomEntities::Data& entity_data = entities.GetData();
    const uint8_t carry_phase = actions.CarryPhase();
    player.SetJumpBlocked(entity_data.actions && carry_phase != 0 && carry_phase < entity_data.actions->carry.held);
    player.JumpOrFall();     // :30
    // As ProcessJumpAndFall plays them (playermovement.asm:820-823, playerjump.asm): the landing,
    // then the jump, both on a frame when a jump starts on landing; then the action button's
    const auto& jumped = player.GetState();
    if (jumped.landed)
    {
        events.sounds.push_back(SND_LAND);
    }
    if (jumped.jumped)
    {
        events.sounds.push_back(SND_JUMP);
    }
    // :31 ProcessActionButton, on the frame's pad, which it may mask; or (the engine's key) the
    // debug menu, as a talk would open it (PlayerTalk)
    if (debug_menu_requested && OpenDebugMenu())
    {
        return;
    }
    actions.Run(ActionRoom());
    events.sounds.insert(events.sounds.end(), actions.Sounds().begin(), actions.Sounds().end());
    if (actions.Sequence().Empty())
    {
        StartQueuedCutscenes(); // (API 12: cutscene.start's, when no action of the button's runs)
    }
    if (!actions.Sequence().Empty())
    {
        events.action_started = true;
        pause = Pause::ACTION;
        step_frame = 0;
        steps.push_back({Step::Kind::ACTION, 0});
        if (StepAction())
        {
            return;
        }
        // (Nothing in it took a frame)
        steps.clear();
        pause = Pause::NONE;
        if (!room)
        {
            return; // A room load inside it failed
        }
    }
    ContinueFromMovement();
}

PlayerActions::Room RoomSession::ActionRoom()
{
    PlayerActions::Room action_room;
    action_room.player = &player;
    action_room.bodies = &player.GetSprites();
    action_room.cells = [&map = room->map](int x, int y) { return map.GetHeightmapCell(x, y); };
    action_room.entities = &entities;
    action_room.graphics = &*room;
    action_room.state = state.get();
    action_room.room = room_index;
    action_room.chest_room = OriginalRoom(transitions, room_index);
    action_room.restore_music = [this]() {
        // RestoreBGM: g_BGM to the driver again
        if (bgm)
        {
            QueueActionSound(*bgm);
            if (music_clock)
            {
                music_clock->Command(*bgm);
            }
        }
    };
    action_room.log = entities.GetData().log;
    action_room.behaviours = &behaviours;
    action_room.scripts = Scripts();
    action_room.load_sprites = [this]() {
        // LoadSprites: the sprites listed again, the status icon's step
        LoadSprites();
    };
    action_room.update_anim_tiles = [this]() {
        // UpdateAnimTiles: the tile animations a step on
        events.tiles_changed = tiles.OnTick() || events.tiles_changed;
    };
    return action_room;
}

void RoomSession::DebugLog(const std::string& message)
{
    if (const auto& log = entities.GetData().log)
    {
        log(message);
    }
}

bool RoomSession::RequestDebugMenu()
{
    if (!debug_menu_data)
    {
        DebugLog("The debug menu: no menu (state/debug_menu.yaml) to open");
        return false;
    }
    if (!room || !steps.empty() || pause != Pause::NONE || resume != Pause::NONE)
    {
        DebugLog("The debug menu: refused, the game is stopped (a room change, the menu, a text or an effect)");
        return false;
    }
    debug_menu_requested = true;
    return true;
}

bool RoomSession::OpenDebugMenu()
{
    debug_menu_requested = false;
    // Where a talk could start (ProcessActionButton's way to CheckTalk): not climbing, no carry, no
    // swing, the latch clear, not in the air; and no controller playback, no lock
    std::string refused;
    const uint16_t action = player.GetState().action;
    if (action & PlayerAnimation::CLIMB)
    {
        refused = "climbing";
    }
    else if (actions.CarryPhase() != 0)
    {
        refused = "carrying";
    }
    else if (actions.SwingFrame() != 0)
    {
        refused = "mid-swing";
    }
    else if (actions.SwordButtonMask() != 0)
    {
        refused = "the action button's latch is set";
    }
    else if (action & (SpriteBody::ACT_FALL | SpriteBody::ACT_JUMP))
    {
        refused = "in the air";
    }
    else if (player.GetPlaybackWord() != 0)
    {
        refused = "the controller playback runs";
    }
    else if (state && (state->transient.menu_locked || state->transient.pickup_locked || state->transient.attack_locked))
    {
        refused = "the player's actions are locked";
    }
    if (!refused.empty())
    {
        DebugLog("The debug menu: refused, " + refused + " (it opens only where a talk could start)");
        return false;
    }
    debug_menu.emplace(debug_menu_data);
    debug_printing = false;
    debug_warp.reset();
    pause = Pause::DEBUG_MENU;
    step_frame = 0;
    steps.push_back({Step::Kind::DEBUG_MENU, 0});
    events.action_started = true;
    ApplyDebugMenu(debug_menu->Open());
    return true;
}

bool RoomSession::StepDebugMenu()
{
    if (!debug_menu)
    {
        return false;
    }
    // Its text printing (DisplayText) takes the frames it takes
    if (debug_printing)
    {
        if (text_host)
        {
            text_host->Tick(live_pad);
        }
        debug_printing = text_host && !text_host->Done();
        return true;
    }
    // _pollInput: a frame (WaitUntilVBlank), then the pad (the live pad 1)
    const Joypad& pad = live_pad;
    ApplyDebugMenu(debug_menu->Poll(DebugMenu::PadBits(pad.up, pad.down, pad.left, pad.right, pad.b, pad.c, pad.a, pad.start)));
    return !debug_menu->Closed();
}

void RoomSession::ApplyDebugMenu(const std::vector<DebugMenu::Effect>& effects)
{
    using Kind = DebugMenu::Effect::Kind;
    for (const DebugMenu::Effect& effect : effects)
    {
        switch (effect.kind)
        {
        case Kind::DRAW:
            // OpenTextbox, then each string (DisplayText)
            if (text_host)
            {
                text_host->Reopen();
            }
            for (const DebugMenu::Text& text : effect.texts)
            {
                TextRequest request;
                request.kind = TextRequest::Kind::DEBUG;
                request.string_id = text.string_id;
                request.number = text.number;
                if (text_host)
                {
                    text_host->Print(request);
                }
                events.texts.push_back(request);
            }
            debug_printing = text_host != nullptr;
            break;
        case Kind::CLOSE_TEXT:
            if (text_host)
            {
                text_host->Close();
            }
            debug_printing = false;
            break;
        case Kind::SOUND:
            // trap #0 (SND_LoadFromD0): the driver's command
            QueueActionSound(effect.sound);
            if (music_clock)
            {
                music_clock->Command(effect.sound);
            }
            break;
        case Kind::WARP:
        {
            // MapMenuEnter: Player_X and Y the map's cell, g_OriginalRoom its room, g_CurrentRoom
            // its story variant (CheckForRoomTransition)
            FloorEvent warp;
            warp.kind = FloorEvent::Kind::DEBUG_WARP;
            warp.original = effect.map.room;
            warp.room = StoryRoom(transitions, effect.map.room, [this](uint16_t flag) { return state && state->flags.IsSet(flag); });
            EntityPosition cell;
            cell.x = effect.map.x;
            cell.y = effect.map.y;
            warp.arrival = cell;
            if (state)
            {
                state->original_room = effect.map.room;
            }
            debug_warp = warp;
            break;
        }
        case Kind::FLAGS:
        {
            // FlagMenuEnter: g_Flags' first bytes cleared, the option's flags set; the same room
            // reloaded (CheckForRoomTransition's result unused), the player where they are
            if (state)
            {
                for (std::size_t i = 0; i < effect.clear_bytes && i < state->flags.ByteCount(); ++i)
                {
                    state->flags.SetByte(i, 0);
                }
                for (const uint16_t flag : effect.set)
                {
                    if (flag < state->flags.Count())
                    {
                        state->flags.Set(flag);
                    }
                    else
                    {
                        DebugLog("The debug menu's flag " + std::to_string(flag) + " is past the game's flags: not set");
                    }
                }
            }
            FloorEvent reload;
            reload.kind = FloorEvent::Kind::DEBUG_WARP;
            reload.room = room_index;
            debug_warp = reload;
            break;
        }
        }
    }
}

void RoomSession::StartDebugWarp()
{
    change = std::move(*debug_warp);
    debug_warp.reset();
    events.room_change = change;
    pause = Pause::DEBUG_MENU;
    step_frame = 0;
    steps.push_back({Step::Kind::FADE_OUT, FADE_FRAMES});
    steps.push_back({Step::Kind::LOAD, load_frames});
    steps.push_back({Step::Kind::FADE_IN, FADE_FRAMES});
    RunStep();
}

bool RoomSession::StartShopExit()
{
    const ActionRules* rules = entities.GetData().actions.get();
    if (!rules || !room)
    {
        return false;
    }
    using Event = PlayerActions::ShopEvent;
    std::optional<Event> event;
    if (change.kind == FloorEvent::Kind::STAIRS && room_index == rules->shop.stairs_farewell_room)
    {
        // HandleFloorStairs: in the Wholesaler's room, RunShopFarewell, then DoorWarp; no facing or
        // carry test
        event = Event::LEAVE;
    }
    else if (change.kind == FloorEvent::Kind::DOOR && rules->shop.door_events && room->info.is_shop)
    {
        // CheckShopExit: (RotationAndSize + $40) & DIR_MASK at least DIR_SW (facing SE or SW), the
        // room (g_CurrentRoom) in Shops; Player_Action's carry bits all set, the steal
        const uint8_t facing = static_cast<uint8_t>((player.GetSprites()[0].facing + 0x40) & SpriteBody::FACING_MASK);
        if (facing >= SpriteBody::FACING_SW)
        {
            const uint8_t action = static_cast<uint8_t>(player.GetState().action);
            event = (action & rules->shop.steal_pose) == rules->shop.steal_pose ? Event::STEAL : Event::LEAVE;
        }
    }
    if (!event)
    {
        return false;
    }
    events.shop_event = PlayerActions::ShopEventName(*event);
    return actions.RunShopEvent(ActionRoom(), *event);
}

bool RoomSession::StartShopEnter()
{
    const ActionRules* rules = entities.GetData().actions.get();
    if (!rules || !room || !rules->shop.door_events || change.kind != FloorEvent::Kind::DOOR || !room->info.is_shop)
    {
        return false;
    }
    // CheckShopEnter: (RotationAndSize + $40) & DIR_MASK below DIR_SW (facing NE or NW), the new
    // room (g_CurrentRoom) in Shops
    const uint8_t facing = static_cast<uint8_t>((player.GetSprites()[0].facing + 0x40) & SpriteBody::FACING_MASK);
    if (facing >= SpriteBody::FACING_SW)
    {
        return false;
    }
    events.shop_event = PlayerActions::ShopEventName(PlayerActions::ShopEvent::ENTER);
    if (!actions.RunShopEvent(ActionRoom(), PlayerActions::ShopEvent::ENTER))
    {
        return false;
    }
    step_frame = 0;
    steps.push_back({Step::Kind::SHOP, 0});
    return true;
}

bool RoomSession::StepAction()
{
    ActionSequence::Frame frame;
    // (Its text reads the hardware pad, UpdateControllerInputs': not through the menu's mask)
    action_frame = &frame;
    const bool taken = actions.Sequence().Step(text_host, music_clock, raw_pad, frame);
    FlushActionSounds();
    action_frame = nullptr;
    events.texts.insert(events.texts.end(), frame.texts.begin(), frame.texts.end());
    return taken;
}

namespace
{
    // The sprite table's slots past the bodies, for HandleAttack's and ProcessDeadEnemies' writes
    // outside UpdateEntities: the scripts (EntityBehaviours) and the drawing (RoomEntities)
    class SessionSlots : public combat::EnemySlots
    {
    public:
        // sprites_changed: the tick's Events::sprites_changed, which a drop's new graphic sets
        SessionSlots(EntityBehaviours& behaviours, RoomEntities& entities, SpriteList& bodies, bool& sprites_changed)
            : behaviours(behaviours), entities(entities), bodies(bodies), sprites_changed(sprites_changed)
        {
        }
        uint8_t SpriteType(std::size_t slot) const override
        {
            return static_cast<uint8_t>(behaviours.GetEntities().at(slot - 1).type & 0xFF);
        }
        void SetDialogue(std::size_t slot, uint16_t dialogue) override
        {
            // move.w #dialogue,Dialogue(a5): the Dialogue byte and SpriteType, the type (Dialogue & $3FF)
            behaviours.SetEntityType(slot - 1, static_cast<uint16_t>(dialogue & 0x3FF));
            if (slot < bodies.size())
            {
                bodies[slot].sprite_type = static_cast<uint8_t>(dialogue & 0xFF); // (CB10) SpriteType
            }
        }
        void SetInitHostile(std::size_t slot, bool hostile) override { behaviours.SetInitHostile(slot - 1, hostile); }
        Load LoadBehaviour(std::size_t slot, uint16_t index) override { return behaviours.LoadBehaviourNow(slot - 1, index, bodies); }
        void SetBehaviourWord(std::size_t slot, uint16_t word) override { behaviours.SetWord(slot - 1, word, bodies); }
        void RunEnemyAiB(std::size_t slot) override
        {
            // (CB9) With the frame's parts (SetRun): the B routine and OnTick run (_MummyRevive's)
            if (run)
            {
                behaviours.RunEnemyAiB(slot - 1, bodies, *run->heightmap, *run->random, *run->hit, *run->rules);
                return;
            }
            behaviours.RunEnemyAiB(slot - 1, bodies);
        }
        struct Run
        {
            const HeightmapCells* heightmap = nullptr;
            GameRandom* random = nullptr;
            PendingHit* hit = nullptr;
            const CollisionRules* rules = nullptr;
        };
        void SetRun(const Run& parts) { run = parts; }
        std::optional<std::size_t> SpawnChargeProjectile(const ChargeProjectile& spawn) override
        {
            // (CB11) Outside the entities' run: HandleAttack's, with the frame's parts (SetRun)
            if (!run)
            {
                return std::nullopt;
            }
            const std::optional<std::size_t> index = behaviours.SpawnChargeProjectile(spawn, bodies, *run->heightmap, *run->rules);
            return index ? std::optional<std::size_t>(*index + 1) : std::nullopt;
        }
        void BecameLoot(std::size_t slot) override
        {
            behaviours.MarkLootFrameDirty(slot - 1);
            behaviours.ClearScriptPosition(slot - 1); // _dropFinish's clr.l BehaviourLUTPtr
            if (slot - 1 < entities.GetEntities().size())
            {
                entities.BecomeLoot(slot - 1, bodies[slot]);
                // _dropItemBox's or _dropMoney's SpriteGraphic, which LoadSprites reads that frame
                // (LoadSpriteFrame, spriterender.asm): a sheet the view may not have yet
                sprites_changed = true;
            }
        }

    private:
        EntityBehaviours& behaviours;
        RoomEntities& entities;
        SpriteList& bodies;
        bool& sprites_changed;
        std::optional<Run> run;
    };
}

bool RoomSession::RunAttack(SpriteList& bodies)
{
    // :33 HandleAttack (after its clear of the actions), by the enemy damage rules on the state
    // (SetEnemyDamage): none, nothing runs
    if (!enemy_rules || !state || !room)
    {
        return false;
    }
    SessionSlots slots(behaviours, entities, bodies, events.sprites_changed);
    const HeightmapCells cells = [&map = room->map](int x, int y) { return map.GetHeightmapCell(x, y); };
    slots.SetRun({&cells, &random, &player.GetPendingHit(), &player.GetRules()});
    // (CB11) The charged Ice Sword's projectile is spawned here: the room's lists told of it
    SetSpawnHooks();
    GameState::Transient::Combat& combat = state->transient.combat;
    combat::AttackRam ram;
    ram.charged_sword = combat.charged_sword;
    ram.gaia_attack_queued = combat.gaia_attack_queued;
    ram.swing_frame = actions.SwingFrame();
    ram.player_action = player.GetState().action;
    ram.player_max_health = state->max_health;
    ram.flags = &state->flags;
    ram.room = room_index;
    ram.on_screen = &on_screen;
    events.attack = combat::HandleAttack(bodies, slots, *enemy_rules, ram, random);
    combat.charged_sword = ram.charged_sword;
    combat.gaia_attack_queued = ram.gaia_attack_queued;
    events.sounds.insert(events.sounds.end(), events.attack->sounds.begin(), events.attack->sounds.end());
    const auto& log = entities.GetData().log;
    if (events.attack->kind == combat::AttackOutcome::Kind::PROJECTILE && events.attack->spawned)
    {
        events.sprites_changed = true;
    }
    if (events.attack->gaia_effect)
    {
        if (!quake_rules)
        {
            if (log && !logged_release)
            {
                logged_release = true;
                log(RoomName() + ": the quake runs GaiaEffect, which needs combat.yaml's quake rules (SetQuakeRules): it doesn't run "
                                 "(said once)");
            }
            return false;
        }
        StartQuake();
        return true;
    }
    return false;
}

void RoomSession::ContinueAfterAttack()
{
    SpriteList& bodies = player.GetSprites();
    PendingHit& hit = player.GetPendingHit();
    const auto cells = [&map = room->map](int x, int y) { return map.GetHeightmapCell(x, y); };
    const auto min_height = static_cast<uint8_t>(room->info.min_level * LEVEL_HEIGHT);
    // :34 ProcessDeadEnemies
    if (enemy_rules && state)
    {
        SessionSlots slots(behaviours, entities, bodies, events.sprites_changed);
        const HeightmapCells heightmap = cells;
        slots.SetRun({&heightmap, &random, &hit, &player.GetRules()});
        combat::DeathRam death;
        death.state = state.get();
        death.sacred_trees = &room->entity_flags.sacred_trees;
        death.heightmap = &heightmap;
        death.collision = &player.GetRules();
        events.deaths = combat::ProcessDeadEnemies(bodies, slots, *enemy_rules, death, random);
        events.sounds.insert(events.sounds.end(), events.deaths->sounds.begin(), events.deaths->sounds.end());
    }
    FindSpritesUnderneath(bodies, hit);                                     // :35
    ResetSpriteActions(bodies, cells, min_height, player.GetRules());       // :36 gravity
    // The scripts' flags are the state's, and their tile swaps change the room's map at once, for
    // the entities after them (the cells above read it) and, from the next frame, the player
    behaviours.SetFlags(state ? &state->flags : nullptr);
    // And what their Lua reads and writes besides the room
    behaviours.SetSession(LuaSession());
    // And what it asks of the room's sprites (room_load's calls too)
    SetSpawnHooks();
    // The session's Lua: made at its first frame if it has modules; then its hooks
    if (scripts)
    {
        if (scripts->StartsAtFirstFrame())
        {
            scripts->Get();
        }
        if (script::ScriptHost* host = scripts->Peek())
        {
            host->BeginFrame();
        }
        // (Once there is a host: one a Lua condition made, or a lua: entry, gets its session_start
        // at the next frame or room load, whichever comes first)
        if (!scripts_started && scripts->Peek())
        {
            scripts_started = true;
            DispatchHook("session_start", {});
        }
        if (room_load_pending)
        {
            room_load_pending = false;
            DispatchHook("room_load", {room_index});
        }
        behaviours.SetSession(LuaSession());
    }
    behaviours.SetTileSwapper([&map = room->map, &swaps = room->tile_swaps](uint8_t trigger, TileSwapJournal& journal) {
        const RoomTileSwap* swap = FindTileSwap(swaps, trigger);
        if (swap)
        {
            ApplyTileSwap(map, *swap, &journal);
        }
        return swap != nullptr;
    });
    RunEntitiesFrom(0);
}

void RoomSession::ContinueFromMovement()
{
    player.RunMovement();    // :32
    SpriteList& bodies = player.GetSprites();
    ClearSpriteActions(bodies);                                             // :33 HandleAttack's clear
    if (RunAttack(bodies))                                                  // :33 HandleAttack
    {
        return; // GaiaEffect's waits first (QUAKE): the rest once it's over
    }
    ContinueAfterAttack();
}

void RoomSession::LoadSwordGfx()
{
    // LoadMagicSwordGfx (inventorymenu.asm:166-195): by g_EquippedSword, its graphics into VRAM
    // $F180 (any other item's CoinFallGfx); none, nothing loaded (what was there stays)
    if (!state || !spawn_rules)
    {
        return;
    }
    const uint16_t sword = state->equipped[GameState::SWORD].value_or(0) & 0xFF; // (a byte)
    if (sword == 0)
    {
        return;
    }
    using Tiles = GameState::Transient::Combat::EffectTiles;
    const auto& items = spawn_rules->gfx_items;
    state->transient.combat.effect_tiles.f180 = sword == items[0] ? Tiles::MAGIC
                                              : sword == items[1] ? Tiles::THUNDER
                                              : sword == items[2] ? Tiles::GAIA
                                              : sword == items[3] ? Tiles::ICE : Tiles::COIN_FALL;
}

void RoomSession::StartQuake()
{
    // GaiaEffect (combat.asm:1039-1065): the sword saved, the quake's equipped (its colours follow
    // at UpdateEquipPal: the state's equipment), LoadMagicSwordGfx's first flush the frame's VBlank
    gaia.emplace();
    gaia->saved_sword = state->equipped[GameState::SWORD];
    state->equipped[GameState::SWORD] = quake_rules->sword;
    gaia->phase = quake_rules->sword != 0 ? GaiaRun::Phase::TILES : GaiaRun::Phase::START;
    pause = Pause::QUAKE;
    step_frame = 0;
    steps.push_back({Step::Kind::QUAKE, 0});
}

bool RoomSession::StepQuake()
{
    using Phase = GaiaRun::Phase;
    for (;;)
    {
        switch (gaia->phase)
        {
        case Phase::TILES:
            // The graphics (DecompressAndQueueGfxCopy), the second flush
            LoadSwordGfx();
            gaia->phase = Phase::START;
            return true;
        case Phase::START:
            // UpdateEquipPal and CopyBasePaletteToActivePalette (the room's own colours, the
            // player's for the quake's sword), the VSRAM saved, the rumble, RunQuakeEffect
            events.palette_changed = palettes.Restore() || events.palette_changed;
            events.player_palette_changed = true;
            sword_colours.reset(); // (UpdateEquipPal: a cutscene's sword colours gone)
            events.sounds.push_back(quake_rules->rumble_sound);
            if (gaia->debris.Start(vdp_entries, *quake_rules, random))
            {
                gaia->debris_shown = true;
                gaia->debris.Frame(*quake_rules, random);
                gaia->phase = Phase::LOOP;
                return true; // FlushDMACopyQueue
            }
            gaia->phase = Phase::RESTORE;
            continue;
        case Phase::LOOP:
            if (!gaia->debris.Done())
            {
                gaia->debris.Frame(*quake_rules, random);
                return true;
            }
            gaia->debris_shown = false;
            gaia->phase = Phase::RESTORE;
            continue;
        case Phase::RESTORE:
            // The links and VSRAM put back, the sword back, LoadMagicSwordGfx's first flush
            state->equipped[GameState::SWORD] = gaia->saved_sword;
            gaia->phase = gaia->saved_sword.value_or(0) != 0 ? Phase::RESTORE_TILES : Phase::PALETTE;
            return true;
        case Phase::RESTORE_TILES:
            LoadSwordGfx();
            gaia->phase = Phase::PALETTE;
            return true;
        case Phase::PALETTE:
            // UpdateEquipPal, CopyBasePaletteToActivePalette, then jmp FlushDMACopyQueue
            events.palette_changed = palettes.Restore() || events.palette_changed;
            events.player_palette_changed = true;
            sword_colours.reset(); // (UpdateEquipPal: a cutscene's sword colours gone)
            gaia->phase = Phase::DONE;
            return true;
        case Phase::DONE:
            return false;
        }
    }
}

void RoomSession::SetSpawnHooks()
{
    // (CB10) What enemy AI's spawns ask of the room: the type's look, the room's lists (the
    // entities' draw data and records) made to hold the spawned slot or put back (a failed AI
    // call's undo, newest first), and LoadProjectilePalette's colours
    EntityBehaviours::SpawnHooks hooks;
    hooks.look = [this](uint16_t type) { return entities.LookUpSpawn(type); };
    hooks.spawned = [this](std::size_t index, int line, bool undo) {
        if (undo)
        {
            if (!spawn_undo.empty() && spawn_undo.back().first == index)
            {
                entities.Unspawn(index, spawn_undo.back().second);
                spawn_undo.pop_back();
            }
            events.sprites_changed = true;
            return;
        }
        spawn_undo.emplace_back(index, entities.GetSlot(index));
        const SpriteList& bodies = player.GetSprites();
        const uint16_t type = index < behaviours.GetEntities().size() ? behaviours.GetEntities()[index].type : 0;
        if (room && index + 1 < bodies.size())
        {
            entities.Spawned(index, type, line, bodies[index + 1], *room);
        }
        events.sprites_changed = true;
    };
    // (EB fix-up) A ghost CheckRespawnGhost brought back into a slot a spawn took: drawn as the room
    // placed it again
    hooks.respawned = [this](std::size_t index) {
        entities.Respawned(index);
        events.sprites_changed = true;
    };
    hooks.projectile_palette = [this](uint8_t entry) {
        std::optional<std::array<uint16_t, 2>> colours;
        if (entry > 0 && spawn_rules && entry <= spawn_rules->projectile_palettes.size())
        {
            colours = spawn_rules->projectile_palettes[entry - 1u];
        }
        else if (entry > 0)
        {
            behaviours.LogOnce("LoadProjectilePalette's entry " + std::to_string(entry) + " is past the projectiles' palettes "
                               "(graphics/palettes' ProjectilePalette1_<n>): the colours stay",
                               "projectile palette " + std::to_string(entry));
            return;
        }
        entities.SetProjectilePalette(colours);
        events.sprites_changed = true;
    };
    // (CB12B) Gola's CRAM writes (line 0: the room's line as the screen shows it; other lines'
    // aren't the engine's, said once), LoadPal3Low's colours, and the entities' palette lines
    // (TileSource's)
    hooks.cram = [this](uint8_t entry, uint16_t colour) -> uint16_t {
        if (entry >= 16)
        {
            behaviours.LogOnce("Enemy AI writes CRAM entry " + std::to_string(entry) + " (line " + std::to_string(entry / 16) +
                                   "): the engine shows only line 0's writes",
                               "cram " + std::to_string(entry));
            return colour;
        }
        const uint16_t was = palettes.WriteCram(entry, colour);
        events.palette_changed = events.palette_changed || was != colour;
        return was;
    };
    hooks.pal3_low = [this](bool loaded) {
        entities.SetLine3Low(loaded && spawn_rules ? spawn_rules->pal3_low : std::nullopt);
        events.sprites_changed = true;
    };
    hooks.line = [this](std::size_t index) { return entities.GetLine(index); };
    hooks.set_line = [this](std::size_t index, int line) {
        if (room)
        {
            entities.SetLine(index, line, *room);
        }
        events.sprites_changed = true;
    };
    behaviours.SetSpawnHooks(std::move(hooks));
    spawn_undo.clear();
    // (CB12A) Enemy AI's pose reads and SetSpriteRotationAnimFlags (Mir's, Zak's): the entities' poses
    EntityBehaviours::PoseHooks poses;
    poses.pose = [this](std::size_t index) {
        EntityBehaviours::AiPose pose;
        if (index < entities.GetEntities().size())
        {
            const SpritePose& now = entities.GetEntities()[index].pose;
            pose.animation = static_cast<uint16_t>(now.animation * 4);
            pose.frame = static_cast<uint16_t>(now.frame * 4);
            pose.hflip = now.hflip;
        }
        return pose;
    };
    poses.rotation = [this](std::size_t index, uint8_t way, bool no_rotate, const EntityBehaviours::AiPose& from) {
        if (index >= entities.GetEntities().size())
        {
            return std::pair<EntityBehaviours::AiPose, bool>{from, false};
        }
        const SpritePose start{static_cast<std::size_t>(from.animation / 4), static_cast<std::size_t>(from.frame / 4), from.hflip};
        const auto [pose, ambush] = entities.RotationPoseFor(index, static_cast<Facing>(way & 3), no_rotate, start);
        EntityBehaviours::AiPose words{static_cast<uint16_t>(pose.animation * 4), static_cast<uint16_t>(pose.frame * 4), pose.hflip};
        return std::pair<EntityBehaviours::AiPose, bool>{words, ambush};
    };
    // (API 16) Lua's anim_flags and cutscene.swap_appearance: as the cutscenes' steps
    poses.anim_flags = [this](std::size_t index) {
        return index < entities.GetEntities().size() ? entities.GetEntities()[index].animation_flags : uint8_t{0};
    };
    poses.set_anim_flags = [this](std::size_t index, uint8_t flags) {
        if (index < entities.GetEntities().size())
        {
            entities.SetAnimationFlags(index, flags);
        }
    };
    poses.swap = [this](std::size_t a, std::size_t b) { SwapAppearance(a, b); };
    behaviours.SetPoseHooks(std::move(poses));
}

void RoomSession::SetSpawnRules(std::shared_ptr<const combat::SpawnRules> rules)
{
    spawn_rules = std::move(rules);
    behaviours.SetSpawnRules(spawn_rules);
}

void RoomSession::StartShake(uint32_t frames, std::size_t next)
{
    // (CB12B) ScreenShake's VBlanks (their g_RNG steps taken in the AI's tick: EndFrame skips them),
    // the first shown at this tick's end. The tile swaps the run applied so far show with it (the
    // shake's flushes run the DMA queue): the rest of the run adds to them (AfterEntities)
    shake = ShakeRun{frames, 0};
    shake_prepaid += frames;
    pause = Pause::SHAKE;
    step_frame = 0;
    resume_entities = next;
    steps.push_back({Step::Kind::SHAKE, 0});
    if (behaviours.GetTileSwaps().size() > shake_swaps_shown)
    {
        events.tile_swaps.assign(behaviours.GetTileSwaps().begin() + static_cast<std::ptrdiff_t>(shake_swaps_shown),
                                 behaviours.GetTileSwaps().end());
        events.map_changed = true;
        player.SetMap(room->map);
    }
    shake_swaps_shown = behaviours.GetTileSwaps().size();
}

void RoomSession::RunEntitiesFrom(std::size_t first)
{
    SpriteList& bodies = player.GetSprites();
    PendingHit& hit = player.GetPendingHit();
    const auto cells = [&map = room->map](int x, int y) { return map.GetHeightmapCell(x, y); };
    // :37 UpdateEntities; a lifted item's shop routines are the action button's (EB_Item), its
    // cutscene actions the session's (RoomCutscenes.cpp)
    behaviours.SetCarryHost(&actions);
    BindCutscenes();
    BindPrintText();
    const std::optional<std::size_t> stopped = behaviours.Run(bodies, cells, random, hit, player.GetRules(),
                                                              static_cast<uint8_t>(frame_counter), first);
    if (stopped)
    {
        OnEntitiesStopped(*stopped);
        return;
    }
    AfterEntities();
}

void RoomSession::OnEntitiesStopped(std::size_t stopped_at)
{
    const std::optional<std::size_t> stopped = stopped_at;
    {
        // The game stops inside UpdateEntities: the sounds of the entities that ran play on this
        // frame; the frame then waits for the sequence (or the cutscene), and the rest of
        // UpdateEntities, from the next entity, runs on the frame it ends in
        const std::vector<uint8_t>& queued = behaviours.GetSounds();
        events.sounds.insert(events.sounds.end(), queued.begin(), queued.end());
        if (behaviours.GetSuspended())
        {
            if (behaviours.GetSuspended()->kind == EntityBehaviours::Suspended::Kind::PRINT_TEXT)
            {
                StartPrintText();
                return;
            }
            StartCutscene(behaviours.GetSuspended()->index);
            return;
        }
        // (CB12B) A boss's ScreenShake inside its AI's tick: its frames, then the entities after it
        if (const uint32_t frames = behaviours.TakeScreenShake())
        {
            StartShake(frames, *stopped + 1);
            return;
        }
        if (!actions.Sequence().Empty())
        {
            events.action_started = true;
            pause = Pause::ACTION;
            step_frame = 0;
            resume_entities = *stopped + 1;
            steps.push_back({Step::Kind::ACTION, 0});
            if (StepAction())
            {
                return;
            }
            steps.clear();
            pause = Pause::NONE;
            resume_entities.reset();
        }
        RunEntitiesFrom(*stopped + 1);
    }
}

void RoomSession::AfterEntities()
{
    SpriteList& bodies = player.GetSprites();
    PendingHit& hit = player.GetPendingHit();
    const auto cells = [&map = room->map](int x, int y) { return map.GetHeightmapCell(x, y); };
    guard.AfterEntities(player.GetPlayback(), behaviours, ListLength(), room_serial, EngineWorld::SessionFeatures(LuaSession()), RoomName());
    // The frame hook after the entities, its sounds after theirs (below)
    std::vector<uint8_t> hook_sounds;
    if (scripts && scripts->Peek() && scripts->Peek()->HasHook("frame"))
    {
        const std::size_t before = events.sounds.size();
        DispatchHook("frame", {static_cast<int64_t>(frame_counter)});
        hook_sounds.assign(events.sounds.begin() + static_cast<std::ptrdiff_t>(before), events.sounds.end());
        events.sounds.resize(before);
    }
    if (behaviours.GetTileSwaps().size() > shake_swaps_shown)
    {
        // (CB12B) those a shake showed already left out
        events.tile_swaps.assign(behaviours.GetTileSwaps().begin() + static_cast<std::ptrdiff_t>(shake_swaps_shown),
                                 behaviours.GetTileSwaps().end());
        events.map_changed = true;
        player.SetMap(room->map);
    }
    shake_swaps_shown = 0;
    ValidateSpritesUnderneath(bodies, hit);                                 // :38
    player.FollowSupportZ();                                                // :39 MoveWithPlatformZ
    player.FollowSupportXY();                                               // :40 MoveWithPlatform
    const RoomEntities::Data& entity_data = entities.GetData();
    MoveSpritesWithPlatforms(bodies, cells, hit, behaviours.GetPassesPlayerCommand(),  // :41
                             entity_data.actions ? entity_data.actions->carry.keeps_facing_graphic : -1,
                             state && state->transient.combat.hurt_timer != 0);
    // :42, its sounds after the scripts' and the hook's (below)
    std::vector<uint8_t> damage_sounds;
    ProcessPlayerDamage(damage_sounds);
    // :43, the walk's animation reading g_CarryPhase
    if (entity_data.actions)
    {
        player.SetCarryPhase(actions.CarryPhase(), entity_data.actions->carry.hold);
    }
    const SpritePose before_animate = player.GetPose();
    SyncPlayerCombat();
    player.Animate(); // :43
    StorePlayerSprite();
    // The entities are drawn where their bodies are, posed for what they did (for :44), to the
    // list's end (UpdateFrames' bmi): those after it keep what they had
    const auto& all = entities.GetEntities();
    const std::size_t in_list = ListLength();
    for (std::size_t i = 0; i < all.size() && i < in_list; ++i)
    {
        if (behaviours.TakeSpawnFlip(i))
        {
            entities.FlipAsSpawned(i);
        }
        if (behaviours.TakeAnimationRestart(i))
        {
            entities.RestartAnimation(i);
        }
        entities.Sync(i, bodies[i + 1], room->map, behaviours.TakePoseReset(i));
        if (behaviours.TakeRotationPose(i))
        {
            entities.SetRotationPose(i);
        }
        // EB_SpecialAnimation's AnimationIndex and AnimationFrame (a vase breaking)
        if (const auto special = behaviours.TakeSpecialPose(i))
        {
            SpritePose pose = entities.GetEntities()[i].pose;
            pose.animation = special->first;
            pose.frame = special->second;
            entities.SetPose(i, pose);
        }
        // (CB12A) Enemy AI's AnimationIndex, AnimationFrame and TS_HFLIP (Mir's)
        if (const auto ai = behaviours.TakeAiPose(i))
        {
            entities.SetAiPose(i, SpritePose{static_cast<std::size_t>(ai->animation / 4), static_cast<std::size_t>(ai->frame / 4), ai->hflip});
        }
    }
    FinishGameFrame(before_animate, hook_sounds, damage_sounds);
    // The hit, for the session's Lua (observe only)
    if (events.player_damage && scripts && scripts->Peek() && scripts->Peek()->HasHook("player_hit"))
    {
        using Kind = combat::PlayerDamageOutcome::Kind;
        const combat::PlayerDamageOutcome& taken = *events.player_damage;
        if (taken.kind == Kind::HIT || taken.kind == Kind::DEATH)
        {
            const int64_t attacker = events.pending_hit ? events.pending_hit->attacker : -1;
            DispatchHook("player_hit", {taken.damage, taken.strength, taken.code, attacker < 0 ? -1 : attacker - 1,
                                        taken.kind == Kind::DEATH ? 1 : 0});
        }
    }
    // (API 8) The collapse started at :45, and its end's branch, for the session's Lua (observe only)
    if (collapse_started)
    {
        collapse_started = false;
        DispatchHook("player_death", {static_cast<int64_t>(death_cause)});
        death_cause = DeathCause::SCRIPT;
    }
    if (events.collapse)
    {
        using Kind = combat::CollapseOutcome::Kind;
        const Kind kind = *events.collapse;
        const int64_t branch = kind == Kind::DUEL_END ? 0 : kind == Kind::RESCUE ? 1 : kind == Kind::STALL ? 2
                             : kind == Kind::REVIVE   ? 3 : kind == Kind::GAME_OVER ? 4 : -1;
        if (branch >= 0)
        {
            DispatchHook("faint_end", {branch});
        }
    }
}

void RoomSession::SetEnemyDamage(std::shared_ptr<const combat::EnemyDamageRules> rules)
{
    enemy_rules = std::move(rules);
    behaviours.SetEnemyDamage(enemy_rules);
}

void RoomSession::SetPlayerDamage(std::shared_ptr<const combat::PlayerDamageRules> rules, std::shared_ptr<const EquipmentRules> equipment)
{
    damage_rules = std::move(rules);
    equipment_rules = std::move(equipment);
    if (damage_rules)
    {
        player.SetDamagePose(damage_rules->pose_away, damage_rules->pose_towards);
    }
}

void RoomSession::SyncPlayerCombat()
{
    if (!state)
    {
        return;
    }
    const GameState::Transient::Combat& combat = state->transient.combat;
    player.SetCombatGates(combat.hurt_timer != 0, state->equipped[GameState::BOOTS].value_or(0));
    player.SetCombatFlags(combat.hurt, combat.no_rotate, combat.no_draw, combat.hit_effect);
    player.SetLook(state->transient.look);
    player.SetInputLocked(combat.special_animation != 0);
    // The ailments' hold on the pad, while the status effects run (RunStatusEffects' gates)
    const bool status = status_rules && damage_rules;
    player.SetStatusInput(status && (state->status & (1u << combat::STATUS_PARALYSIS)) != 0,
                          status && (state->status & (1u << combat::STATUS_CONFUSION)) != 0 ? &status_rules->confusion : nullptr);
}

void RoomSession::StorePlayerSprite()
{
    if (state)
    {
        state->transient.look = player.GetLook();
        state->transient.combat.no_draw = (player.GetSprites()[0].interact & SpriteBody::IF_NO_DRAW) != 0;
    }
}

void RoomSession::ProcessPlayerDamage(std::vector<uint8_t>& sounds)
{
    PendingHit& hit = player.GetPendingHit();
    if (hit.pending)
    {
        events.pending_hit = hit;
    }
    // (CB10) A fireball's step into the player set Player_RenderFlags' RF_HIT_MAGIC as it hit
    // (ApplyContactDamage's bset, in UpdateEntities): the burn overlay's bit, which the hurt
    // timer's stage $10 clears (combat::ProcessPlayerDamage)
    if (state && hit.render_bits)
    {
        state->transient.combat.hit_effect = static_cast<uint8_t>(state->transient.combat.hit_effect | (hit.render_bits & 7));
    }
    hit.render_bits = 0;
    if (!state || !damage_rules || !equipment_rules)
    {
        // (Recorded only: nothing takes the hit)
        StorePendingHit();
        return;
    }
    GameState::Transient::Combat& combat = state->transient.combat;
    combat::PlayerDamageRam ram;
    ram.special_animation = combat.special_animation;
    ram.hurt_timer = combat.hurt_timer;
    ram.pending_code = hit.pending ? hit.code : uint8_t{0};
    ram.strength = hit.strength;
    ram.health = state->health;
    ram.defence = GameRules::PlayerDefence(*state, *equipment_rules);
    ram.status = state->status;
    ram.paralysis_checks = combat.paralysis_checks;
    ram.facing = static_cast<uint8_t>(player.GetPosition().facing);
    ram.action = player.GetState().action;
    ram.hurt = combat.hurt;
    ram.no_rotate = combat.no_rotate;
    ram.no_draw = combat.no_draw;
    ram.hit_effect = combat.hit_effect;
    const uint16_t action = ram.action;
    const uint8_t facing = ram.facing;
    combat::PlayerDamageOutcome outcome = combat::ProcessPlayerDamage(ram, *damage_rules, random, !player_damage_off);
    using Kind = combat::PlayerDamageOutcome::Kind;
    if (outcome.kind == Kind::NONE || outcome.kind == Kind::HELD)
    {
        if (outcome.kind == Kind::HELD)
        {
            events.player_damage = std::move(outcome);
        }
        StorePendingHit();
        return;
    }
    combat.special_animation = ram.special_animation;
    combat.hurt_timer = ram.hurt_timer;
    combat.paralysis_checks = ram.paralysis_checks;
    combat.hurt = ram.hurt;
    combat.no_rotate = ram.no_rotate;
    combat.no_draw = ram.no_draw;
    combat.hit_effect = ram.hit_effect;
    state->health = ram.health;
    state->status = ram.status;
    // The hit taken or dropped: clr.b g_PlayerPendingHit (Player_AttackStrength stays)
    if (ram.pending_code == 0)
    {
        hit.pending = false;
        hit.code = 0;
    }
    if (ram.facing != facing)
    {
        player.SetFacing(static_cast<Facing>(ram.facing & 3));
    }
    if (ram.action != action)
    {
        player.AddAction(static_cast<uint16_t>(ram.action & ~action));
    }
    if (outcome.playback)
    {
        using Owner = ControllerPlayback::Owner;
        player.GetPlayback().Start(*outcome.playback, Owner{outcome.kind == Kind::DEATH ? Owner::Kind::DEATH : Owner::Kind::RECOIL});
    }
    sounds.insert(sounds.end(), outcome.sounds.begin(), outcome.sounds.end());
    const auto& log = entities.GetData().log;
    if (outcome.kind == Kind::DEATH)
    {
        // clr.b g_PlayerStatus: the movement bits too
        player.ClearMovementStatus();
        death_cause = DeathCause::HIT;
        if (log && !faint_rules && !logged_collapse)
        {
            logged_collapse = true;
            log(RoomName() + ": the player died (PlayerDeath: g_PlayerAnimation 1, the death playback, sound $" +
                [](uint8_t v) { char t[4]; std::snprintf(t, sizeof t, "%02X", v); return std::string(t); }(damage_rules->death_sound) +
                "); the session has no faint rules (combat.yaml's faint), so the collapse and what follows "
                "(LoadPlayerSpecialAnimation) aren't run: the player stands, their buttons locked");
        }
    }
    if (outcome.paralysis_past_table && log && !logged_paralysis_past)
    {
        logged_paralysis_past = true;
        log(RoomName() + ": a hit while paralysed read ParalysisClearChance at byte " + std::to_string(*outcome.paralysis_offset) +
            ", past its three words (g_ParalysisCheckCount): the game reads its code's bytes as the chance there; the engine draws "
            "the random number but doesn't clear the paralysis (said once)");
    }
    events.player_damage = std::move(outcome);
    SyncPlayerCombat();
    StorePendingHit();
}

void RoomSession::FinishGameFrame(const SpritePose& pose, const std::vector<uint8_t>& hook_sounds, const std::vector<uint8_t>& damage_sounds)
{
    // UpdateFrames, LoadSprites, UpdateAnimTiles, then CheckAndDoLavaPaletteFx (gameloop.asm), on
    // the count this frame sees. UpdateSpriteFrame's PrevAction = QueuedAction, for each entity
    // not parked by its X (spriteanimation.asm:3-35), which EB_Item and the carry's commands read
    // next frame (AnimAction1), to the list's end (_ufLoop's bmi _ufDone, :9): the ones after it
    // keep theirs, as they keep their pose (RoomEntities::OnTick)
    SpriteList& sprite_list = player.GetSprites();
    // (PrevAction as it was, UpdateSpriteFrame's d2, which the pick-up pose reads: an enemy AI's write)
    std::vector<uint16_t> previous_actions(sprite_list.size());
    for (std::size_t i = 1; i < sprite_list.size() && !PastListEnd(sprite_list, i); ++i)
    {
        previous_actions[i] = sprite_list[i].prev_action;
        if (sprite_list[i].parked == SpriteBody::Parked::NO)
        {
            sprite_list[i].prev_action = sprite_list[i].action;
        }
    }
    entities.OnTick(player.GetSprites(), &previous_actions);
    // (The frame's sounds are the game's trap #0 calls before :45, which may stop the frame there)
    QueueSoundsOfTick();
    // The scripts' sounds (PlaySound) after the player's, which the game queues before UpdateEntities
    // (:30, :32); then the frame hook's and :42's, all before the collapse's (:45) and the poison's (:48)
    const std::vector<uint8_t>& queued = behaviours.GetSounds();
    events.script_sounds_at = events.sounds.size();
    events.script_sound_count = queued.size() + hook_sounds.size();
    events.sounds.insert(events.sounds.end(), queued.begin(), queued.end());
    events.sounds.insert(events.sounds.end(), hook_sounds.begin(), hook_sounds.end());
    events.sounds.insert(events.sounds.end(), damage_sounds.begin(), damage_sounds.end());
    if (RunCollapse(pose)) // :45
    {
        FinishFromSprites();
    }
}

void RoomSession::FinishFromSprites()
{
    LoadSprites();                                          // :46
    events.tiles_changed = tiles.OnTick() || events.tiles_changed; // :47 UpdateAnimTiles
    const bool flash = RunStatusEffects();                  // :48 UpdatePlayerStatusEffects
    events.palette_changed = palettes.OnTick(frame_counter); // :49 CheckAndDoLavaPaletteFx
    // The flash's full palette DMA (QueueFullPaletteDMA) lands at the VBlank, after the lava's CRAM
    // writes: the whole line as it left g_Pal0Active
    if (flash)
    {
        events.palette_changed = palettes.Fill(status_rules->poison_flash_colour) || events.palette_changed;
    }
    // :58 RestorePalette0, after the frame's Sleep: g_Pal0Active's colour 0 not 0 (the flash; a
    // room's own is 0, SetRoomPal) puts the line back and waits for a VBlank of its own, the next
    // tick (PALETTE0)
    // ((CB12B) g_Pal0Active's: a colour written to CRAM alone, Gola's backdrop, isn't tested)
    for (int vblank = combat::RestorePalette0VBlanks(palettes.GetActive()[0]); vblank > 0; --vblank)
    {
        steps.push_back({Step::Kind::PALETTE0, 1});
    }
}

bool RoomSession::RunStatusEffects()
{
    if (!state || !status_rules || !damage_rules)
    {
        if (state && (state->status & 0x1F) != 0 && !logged_status && entities.GetData().log)
        {
            logged_status = true;
            char status[4];
            std::snprintf(status, sizeof status, "%02X", state->status);
            entities.GetData().log(RoomName() + ": the player has an ailment (g_PlayerStatus $" + status + ") but the session has no status rules (combat.yaml's status) or damage rules: "
                                   "UpdatePlayerStatusEffects doesn't run (said once)");
        }
        return false;
    }
    GameState::Transient::Combat& combat = state->transient.combat;
    combat::StatusRam ram;
    ram.status = state->status;
    ram.poison_steps = combat.poison_steps;
    ram.poison_hits_left = combat.poison_hits_left;
    ram.paralysis_timer = combat.paralysis_timer;
    ram.paralysis_checks = combat.paralysis_checks;
    ram.boots_steps = combat.boots_steps;
    ram.health = state->health;
    ram.max_health = state->max_health;
    ram.action = player.GetState().action;
    ram.speed = static_cast<uint16_t>(player.GetState().speed);
    ram.ring = state->equipped[GameState::RING].value_or(0);
    ram.boots = state->equipped[GameState::BOOTS].value_or(0);
    // In a form, whose AnimCtrl is 1 once :46's LoadSprites has cleared its mark (gameloop.asm:46-48)
    ram.transformed = state->transient.look.anim_ctrl == status_rules->skip_anim_ctrl;
    const combat::StatusOutcome outcome = combat::UpdatePlayerStatusEffects(ram, *status_rules, !player_damage_off);
    state->status = ram.status;
    combat.poison_steps = ram.poison_steps;
    combat.poison_hits_left = ram.poison_hits_left;
    combat.paralysis_timer = ram.paralysis_timer;
    combat.boots_steps = ram.boots_steps;
    state->health = ram.health;
    events.status = outcome;
    if (outcome.died)
    {
        // beq.w PlayerDeath: as the hit's (ProcessPlayerDamage), its sound after the frame's
        combat::PlayerDamageRam death;
        death.special_animation = combat.special_animation;
        death.hurt_timer = combat.hurt_timer;
        death.pending_code = combat.pending_hit.code;
        death.status = state->status;
        combat::PlayerDamageOutcome dead;
        combat::PlayerDeath(death, *damage_rules, dead);
        combat.special_animation = death.special_animation;
        combat.hurt_timer = death.hurt_timer;
        combat.pending_hit.code = death.pending_code;
        PendingHit& hit = player.GetPendingHit();
        hit.pending = false;
        hit.code = 0;
        state->status = death.status;
        player.GetPlayback().Start(*dead.playback, ControllerPlayback::Owner{ControllerPlayback::Owner::Kind::DEATH});
        player.ClearMovementStatus();
        events.sounds.insert(events.sounds.end(), dead.sounds.begin(), dead.sounds.end());
        death_cause = DeathCause::POISON;
    }
    SyncPlayerCombat();
    return outcome.flash;
}

std::optional<uint8_t> RoomSession::InflictStatus(uint8_t bit)
{
    const auto& log = entities.GetData().log;
    if (!state || !status_rules || !damage_rules)
    {
        if (log)
        {
            log("No ailment inflicted: " + std::string(!state ? "no game state" : "no status rules or damage rules"));
        }
        return std::nullopt;
    }
    GameState::Transient::Combat& combat = state->transient.combat;
    combat::StatusRam ram;
    ram.status = state->status;
    ram.poison_steps = combat.poison_steps;
    ram.poison_hits_left = combat.poison_hits_left;
    ram.paralysis_timer = combat.paralysis_timer;
    ram.paralysis_checks = combat.paralysis_checks;
    ram.ring = state->equipped[GameState::RING].value_or(0);
    std::vector<uint8_t> sounds;
    if (!combat::AddStatusEffect(bit, ram, *status_rules, sounds))
    {
        return std::nullopt;
    }
    state->status = ram.status;
    combat.poison_steps = ram.poison_steps;
    combat.poison_hits_left = ram.poison_hits_left;
    combat.paralysis_timer = ram.paralysis_timer;
    combat.paralysis_checks = ram.paralysis_checks;
    SyncPlayerCombat();
    ShowStatusIcon();
    return sounds.front();
}

std::pair<std::string, std::optional<uint8_t>> RoomSession::CycleStatus()
{
    static const char* const NAMES[] = {"poison", "confusion", "paralysis", "curse"};
    if (!room || !state || !status_rules || !damage_rules || IsBusy() || resume != Pause::NONE)
    {
        return {std::string("No ailment: ") + (!room ? "no room" : !state ? "no game state" : !status_rules || !damage_rules
                                                                                    ? "no status rules or damage rules" : "the game is stopped"),
                std::nullopt};
    }
    // The first ailment after the lowest one set (poison with none; none after the curse)
    int next = 0;
    for (int bit = combat::STATUS_CURSE; bit >= combat::STATUS_POISON; --bit)
    {
        if ((state->status & (1u << bit)) != 0)
        {
            next = bit + 1;
        }
    }
    combat::StatusRam ram;
    ram.status = state->status;
    for (int bit = combat::STATUS_POISON; bit <= combat::STATUS_CURSE; ++bit)
    {
        combat::ClearPlayerStatus(static_cast<uint8_t>(bit), ram);
    }
    state->status = ram.status;
    SyncPlayerCombat();
    ShowStatusIcon();
    if (next > combat::STATUS_CURSE)
    {
        return {"No ailment (ClearPlayerStatus)", std::nullopt};
    }
    const auto sound = InflictStatus(static_cast<uint8_t>(next));
    return {sound ? std::string("Inflicted ") + NAMES[next] + " (AddStatusEffect)"
                  : std::string("No ") + NAMES[next] + ": the ring worn wards it off (AddStatusEffect)",
            sound};
}

bool RoomSession::RunCollapse(const SpritePose& pose)
{
    if (!state || !damage_rules || !faint_rules || state->transient.combat.special_animation == 0)
    {
        return true;
    }
    const combat::FaintRules& rules = *faint_rules;
    GameState::Transient::Combat& combat = state->transient.combat;
    const auto flag = [this](uint16_t id) { return id < state->flags.Count() && state->flags.IsSet(id); };
    combat::CollapseRam ram;
    ram.special_animation = combat.special_animation;
    ram.no_rotate = combat.no_rotate;
    ram.facing = static_cast<uint8_t>(player.GetPosition().facing);
    ram.room = room_index;
    ram.duel = flag(rules.duel_flag);
    ram.rescue_done = flag(rules.rescue_done_flag);
    ram.stall = flag(rules.stall_flag);
    ram.revive_count = state->inventory.Quantity(rules.revive_item);
    // PlayerDeath's 1: the collapse starts with this call (the player_death hook)
    collapse_started = collapse_started || combat.special_animation == 1;
    const combat::CollapseOutcome outcome = combat::LoadPlayerSpecialAnimation(ram, rules);
    combat.special_animation = ram.special_animation;
    combat.no_rotate = ram.no_rotate;
    // andi.b #($FF-(1<<AC_FRAME_DIRTY)),(Player_AnimCtrl)
    state->transient.look.anim_ctrl = static_cast<uint8_t>(state->transient.look.anim_ctrl & ~PlayerLook::FRAME_DIRTY);
    SyncPlayerCombat();
    events.collapse = outcome.kind;
    using Kind = combat::CollapseOutcome::Kind;
    switch (outcome.kind)
    {
    case Kind::NONE:
        return true;
    case Kind::POSE:
        player.SetSpecialPose(outcome.animation, outcome.frame);
        MarkPlayerFrame();
        return true;
    case Kind::COUNT:
    case Kind::STALL:
    {
        // AC_FRAME_DIRTY cleared and no pose written: what :43 did this frame (the stall's, whose
        // :43 ran with IF_NO_ROTATE clear) isn't loaded; its flip shows (TileSource's TS_HFLIP).
        // (A form's tiles are kept apart: player_tiles)
        const SpritePose& now = player.GetPose();
        if (!player.HasOwnAnimator())
        {
            return true;
        }
        if (now.animation != pose.animation || now.frame != pose.frame)
        {
            player.SetSpecialPose(pose.animation, pose.frame);
        }
        return true;
    }
    case Kind::DUEL_COLLAPSE:
    case Kind::DUEL_END:
        // (CB13) The duel's actions: CSA_0032 at the last pose (Fahl back, the count set on), CSA_0033
        // at the end (health back, Fahl's dialogue), the frame on at :46 once they return
        if (outcome.kind == Kind::DUEL_COLLAPSE)
        {
            player.SetSpecialPose(outcome.animation, outcome.frame);
            MarkPlayerFrame();
        }
        return StartCollapseCutscene(outcome.action);
    case Kind::RESCUE:
        StartRescue();
        return false;
    case Kind::REVIVE:
        StartRevive();
        return false;
    case Kind::GAME_OVER:
        StartGameOver();
        return false;
    }
    return true;
}

void RoomSession::StartRevive()
{
    // CheckAndConsumeItem, then the code up to Sleep's first VBlank (Friday started)
    state->inventory.Consume(faint_rules->revive_item);
    revive.emplace(*faint_rules);
    pause = Pause::REVIVE;
    step_frame = 0;
    steps.push_back({Step::Kind::REVIVE, 0});
    if (!friday_rules && entities.GetData().log)
    {
        // (main sets them only when entities/friday.yaml reads: without, she never moves)
        entities.GetData().log(RoomName() + ": the revive without Friday's animation (no rules for it): _waitFriday doesn't wait for her to perch");
    }
    revive->Run(state->transient.friday, friday_rules != nullptr);
}

void RoomSession::FinishRevive()
{
    const combat::FaintRules& rules = *faint_rules;
    // bset #AC_FRAME_DIRTY; bset #RF_LAYOUT_DIRTY; SetPlayerIdlePose; LoadSprites; UpdateEkeEkeHUD
    // (the HUD reads the state)
    MarkPlayerFrame();
    player.GetSprites()[0].layout_dirty = true;
    player.SetIdlePose();
    LoadSprites();
    // EkeEkeHealthRecover: the item use module's helper (Item000's too)
    const uint16_t before = state->health;
    const items::IU::ItemUseData* data = item_use ? item_use->data.get() : nullptr;
    const char* const HEAL = "ekeeke_heal";
    if (data && data->module.helpers.count(HEAL))
    {
        items::IU::Pass pass;
        pass.steps.resize(1);
        pass.steps[0].kind = items::IU::Step::Kind::CALL;
        pass.steps[0].name = HEAL;
        items::ItemPass heal(pass, items::IU::Context::POST, data->module, rules.revive_item);
        heal.SetLog(entities.GetData().log);
        // (The game's helper takes no frame: a wait in an archive's would be run through here)
        for (int guard = 0; heal.Run(*state, GetItemWorld(), random, Joypad{}) != items::ItemPass::Status::DONE && guard < 0x10000; ++guard)
        {
        }
    }
    else if (const auto& log = entities.GetData().log; log && !logged_heal)
    {
        logged_heal = true;
        log(RoomName() + ": the revive's heal (items/item_use.yaml's ekeeke_heal helper) isn't there: no health given (said once)");
    }
    // clr.b (g_PlayerAnimation); move.b #$10,(g_PlayerHurtTimer)
    const combat::ReviveEnd end = combat::EndRevive(rules);
    state->transient.combat.special_animation = end.special_animation;
    state->transient.combat.hurt_timer = end.hurt_timer;
    SyncPlayerCombat();
    revive.reset();
    const auto healed = static_cast<uint16_t>(state->health - before);
    events.revived = healed;
    DispatchHook("revive", {rules.revive_item, healed});
}

void RoomSession::StartRescue()
{
    // _massanRescue: FadeOutToDarkness, the writes and LoadRoom_0 (LOAD: PrepareRescueLoad,
    // FinishRescueLoad), FadeInFromDarkness, then the rest of the frame (resume)
    const combat::FaintRules& rules = *faint_rules;
    FloorEvent rescue;
    rescue.kind = FloorEvent::Kind::DEBUG_WARP; // (the cell written alone: the sub-positions kept)
    rescue.room = rules.rescue_room;
    rescue.original = rules.rescue_room;
    EntityPosition cell;
    cell.x = rules.rescue_x;
    cell.y = rules.rescue_y;
    rescue.arrival = cell;
    change = rescue;
    pause = Pause::RESCUE;
    step_frame = 0;
    steps.push_back({Step::Kind::FADE_OUT, FADE_FRAMES});
    steps.push_back({Step::Kind::LOAD, load_frames});
    steps.push_back({Step::Kind::FADE_IN, FADE_FRAMES});
    RunStep();
}

void RoomSession::PrepareRescueLoad()
{
    // clr.b (g_PlayerAnimation); g_CurrentRoom and g_OriginalRoom; Player_X, Player_Y (change);
    // bset #IF_NO_DRAW; the facing (andi.b #$3F; ori.b)
    const combat::FaintRules& rules = *faint_rules;
    state->transient.combat.special_animation = 0;
    state->original_room = rules.rescue_room;
    state->transient.combat.no_draw = true;
    player.SetFacing(static_cast<Facing>(rules.rescue_facing & 3));
    SyncPlayerCombat();
}

void RoomSession::FinishRescueLoad()
{
    // InitRoomDisplay done; Friday's states; PlaybackInput(rescue_lock)
    const combat::FaintRules& rules = *faint_rules;
    friday::Start(state->transient.friday, rules.rescue_friday_current, rules.rescue_friday_next);
    player.GetPlayback().Start(rules.rescue_lock, ControllerPlayback::Owner{ControllerPlayback::Owner::Kind::DEATH});
    if (const auto& log = entities.GetData().log; log && !logged_rescue)
    {
        logged_rescue = true;
        log(RoomName() + ": the Massan rescue's lock (input_playback.yaml's uses.rescue_lock) holds until CSA_001D, which the room's "
            "entity script starts, releases it (said once)");
    }
}

void RoomSession::StartGameOver()
{
    // _death: GameLoop returns carry, and _mainLoop goes to GameOver: the sound command, FadeToBlack,
    // Sleep(wait)
    const combat::FaintRules& rules = *faint_rules;
    QueueActionSound(rules.game_over_sound);
    if (music_clock)
    {
        music_clock->Command(rules.game_over_sound);
    }
    pause = Pause::GAME_OVER;
    step_frame = 0;
    steps.push_back({Step::Kind::GAME_OVER_FADE, combat::FADE_TO_BLACK_STEPS * combat::FADE_TO_BLACK_STEP_FRAMES});
    steps.push_back({Step::Kind::GAME_OVER_SLEEP, rules.game_over_wait + 1});
    RunStep();
}

std::optional<uint8_t> RoomSession::Faint()
{
    const auto& log = entities.GetData().log;
    if (!room || !state || !damage_rules || IsBusy() || resume != Pause::NONE)
    {
        if (log)
        {
            log("No faint: " + std::string(!room ? "no room" : !state ? "no game state" : !damage_rules ? "no damage rules"
                                                                                                         : "the game is stopped"));
        }
        return std::nullopt;
    }
    GameState::Transient::Combat& combat = state->transient.combat;
    combat::PlayerDamageRam ram;
    ram.special_animation = combat.special_animation;
    ram.hurt_timer = combat.hurt_timer;
    ram.pending_code = combat.pending_hit.code;
    ram.status = state->status;
    combat::PlayerDamageOutcome outcome;
    combat::PlayerDeath(ram, *damage_rules, outcome);
    combat.special_animation = ram.special_animation;
    combat.hurt_timer = ram.hurt_timer;
    combat.pending_hit.code = ram.pending_code;
    PendingHit& hit = player.GetPendingHit();
    hit.pending = false;
    hit.code = 0;
    state->status = ram.status;
    player.GetPlayback().Start(*outcome.playback, ControllerPlayback::Owner{ControllerPlayback::Owner::Kind::DEATH});
    player.ClearMovementStatus();
    death_cause = DeathCause::DEBUG;
    SyncPlayerCombat();
    return damage_rules->death_sound;
}

Joypad RoomSession::ReadButtons(const Joypad& pad)
{
    // The buttons held through the menu's close stay ignored until let go (see CloseMenu). While
    // the menu shows (its last tick included, which ends its step) the joypad is the menu's: the
    // buttons as the session saw them stay as they were, to be let go once it has closed.
    raw_pad = pad;
    Joypad live = pad;
    if (!InMenu())
    {
        const auto mask = [](bool held, bool& masked, bool& button) {
            masked = masked && held;
            button = button && !masked;
        };
        mask(pad.a, masked.a, live.a);
        mask(pad.b, masked.b, live.b);
        mask(pad.c, masked.c, live.c);
        mask(pad.start, masked.start, live.start);
    }
    return live;
}

void RoomSession::OnTick(const Joypad& pad)
{
    Tick(ReadButtons(pad));
    EndFrame();
}

void RoomSession::Hold(const Joypad& pad)
{
    ReadButtons(pad);
    EndFrame();
}

void RoomSession::EndFrame()
{
    // The frame waits for its VBlank: WaitUntilVBlank's UpdateFridayAnimation first (vdpcopy.asm),
    // gated by the screen as the frame left it; a fade out's last wait blanks it only after
    friday_frame = {};
    if (state && friday_rules)
    {
        friday_frame = friday::Step(state->transient.friday, *friday_rules, {blanked, window});
        TakeFridayPose();
        ApplyFridayCram();
    }
    if (blank_after_frame)
    {
        blanked = true;
        blank_after_frame = false;
    }
    // What the field that shows this frame shows of her next step (GetShownPalette)
    LookAheadFriday();
    // The frame is over: the VBlank interrupt counts it (VInt, interrupts.asm), however it went,
    // and moves the random numbers on
    ++frame_counter;
    // (CB12B) A boss's ScreenShake took its VBlanks' steps in the AI's tick (EngineWorld::ScreenShake)
    if (shake_prepaid > 0)
    {
        --shake_prepaid;
    }
    else
    {
        random.OnVBlank();
    }
    // The sound driver plays on through it
    if (music_clock)
    {
        music_clock->Advance();
    }
}

void RoomSession::LoadPendingHit()
{
    if (!state)
    {
        return;
    }
    PendingHit& hit = player.GetPendingHit();
    const GameState::Transient::Combat::Hit& kept = state->transient.combat.pending_hit;
    const bool pending = kept.code != 0;
    if (hit.pending != pending || hit.code != kept.code || hit.strength != kept.strength)
    {
        hit = PendingHit{pending, kept.strength, -1, kept.code};
    }
}

void RoomSession::StorePendingHit()
{
    if (!state)
    {
        return;
    }
    const PendingHit& hit = player.GetPendingHit();
    state->transient.combat.pending_hit = {hit.pending ? hit.code : uint8_t{0}, hit.strength};
}

void RoomSession::Tick(const Joypad& pad)
{
    events = Events{};
    live_pad = pad;
    if (!room || game_over)
    {
        return;
    }
    LoadPendingHit();
    SyncPlayerCombat();
    // The room change's fade in returned from its last wait: its CheckBell, before the shop's welcome
    // (CheckShopEnter) and the rest of the frame
    if (std::exchange(bell_due, false))
    {
        CheckBell();
    }
    // However the tick ends (a floor's hit queued at :24, then a menu or a room change), the hit
    // queued so far is the state's
    struct StoreHit
    {
        RoomSession& session;
        ~StoreHit() { session.StorePendingHit(); }
    } store_hit{*this};
    if (!steps.empty())
    {
        RunStep();
        return;
    }
    // The effect is over (it showed until the last frame of its steps)
    if (transition.Active())
    {
        transition.Stop();
    }
    if (resume == Pause::ROOM_CHANGE)
    {
        // The rest of the frame that changed rooms, in the new room: a door's first step through
        resume = Pause::NONE;
        RunGameFrame(pad);
        return;
    }
    if (resume == Pause::GAME_START)
    {
        // StartGame returned: CSA_0113's pops unwind to GameLoop after UpdateEntities (:37), so
        // the rest of that frame runs in the new room (:38 on, as after a cutscene's load and
        // abandon: no entity's record to resume here, the room's entities freshly loaded)
        resume = Pause::NONE;
        AfterEntities();
        return;
    }
    if (resume == Pause::RESCUE)
    {
        // The rest of the frame the rescue stopped (FadeInFromDarkness returned: :46 on), in its room
        resume = Pause::NONE;
        FinishFromSprites();
        return;
    }
    if (resume == Pause::DEBUG_MENU)
    {
        // The rest of the frame the debug menu stopped, in the room it warped to (from :32)
        resume = Pause::NONE;
        ContinueFromMovement();
        return;
    }
    if (resume == Pause::MENU)
    {
        // The rest of the frame that opened the menu, with no buttons
        resume = Pause::NONE;
        player.ClearControls();
        ContinueGameFrame();
        return;
    }
    if (resume == Pause::STATUE)
    {
        // The statue's heal (AddHealth, the status bar shows it: MarkHUDForUpdate, RefreshHUD) and
        // its sound (trap #0), then the rest of the frame
        resume = Pause::NONE;
        GameRules::AddHealth(*state, statue_health);
        events.sounds.push_back(statue_sound);
        RunGameFrame(pad);
        return;
    }
    auto floor = player.BeginTick();
    if (!floor)
    {
        if (!StartStatueHeal())
        {
            RunGameFrame(pad);
        }
        return;
    }
    // The floor starts a room change: the game does it all before the rest of this frame
    change = std::move(*floor);
    // A shop's farewell or steal first (_doorEnter: CheckShopExit before DoorWarp; the stairs'
    // RunShopFarewell), by the rooms as they are (its text is made now: a script that set flags
    // would need its frames run before the room is resolved)
    const bool shop_exit = StartShopExit();
    ResolveStoryRoom(change);
    events.room_change = change;
    step_frame = 0;
    pause = Pause::ROOM_CHANGE;
    if (change.opened_door)
    {
        steps.push_back({Step::Kind::OPEN_DOOR, DOOR_OPEN_FRAMES});
    }
    if (shop_exit)
    {
        steps.push_back({Step::Kind::SHOP, 0});
    }
    // HandleFloorWarpPad selects both halves in the departure room, before looking up the exit: the
    // Nole warp in its room (cmpi.w #ROOM_NOLE_WARP,(g_CurrentRoom)), else the tree warp while its
    // track plays (cmpi.b #SND_MusicTreeWarp,(g_BGM): the music the rooms last started, which a room
    // entered while the story keeps them silent leaves as it was)
    using Id = VisualEffect::Id;
    const auto warp = [](Id id) { return Step{Step::Kind::WARP_EFFECT, VisualEffect::Duration(id), id}; };
    Step out{Step::Kind::FADE_OUT, FADE_FRAMES};
    Step in{Step::Kind::FADE_IN, FADE_FRAMES};
    if (change.kind == FloorEvent::Kind::WARP_PAD)
    {
        if (room->info.nole_warp_pad)
        {
            out = warp(Id::NOLE_OUT);
            in = warp(Id::NOLE_IN);
        }
        else if (bgm == music.tree_warp_track)
        {
            out = warp(Id::TREE_OUT);
            in = warp(Id::TREE_IN);
        }
        else
        {
            out = warp(Id::PAD);
        }
    }
    steps.push_back(out);
    steps.push_back({Step::Kind::LOAD, load_frames});
    steps.push_back(in);
    RunStep();
}

bool RoomSession::StartStatueHeal()
{
    // Only below full health (cmp.w (Player_MaxHealth).l,d0; beq: none above it either, as
    // AddHealth keeps it). Without a game state there's no health to restore.
    if (!player.ReachedStatue() || !state || state->health == state->max_health)
    {
        return false;
    }
    // The effect, shown from this frame, for as long as it lasts (a flash has nothing of its own to
    // wait for: DoVisualEffect returns at once) and the frame FlushDMACopyQueue waits for; then the
    // room's own colours (CopyBasePaletteToActivePalette), shown for the frame the second waits for
    pause = Pause::STATUE;
    step_frame = 0;
    steps.push_back({Step::Kind::EFFECT, VisualEffect::Duration(statue_effect) + 1, statue_effect});
    steps.push_back({Step::Kind::RESTORE, 1});
    RunStep();
    return true;
}

void RoomSession::RunStep()
{
    const Step step = steps.front();
    const bool first_frame = step_frame == 0;
    if (step.kind == Step::Kind::PALETTE0)
    {
        // The last frame's RestorePalette0: g_Pal0Base's line back (QueueFullPaletteDMA), its DMA
        // landing at this VBlank (FlushDMACopyQueue), no game code run
        steps.pop_front();
        events.palette_changed = palettes.Restore();
        return;
    }
    if (step.kind == Step::Kind::ACTION)
    {
        // The action's next frame; once it's over, the rest of the frame it's over in, from :32
        // (the game's code runs on from its last VBlank wait)
        ++step_frame;
        if (!StepAction())
        {
            if (steps.empty() || !room)
            {
                return; // A room load inside it failed: Load cleared the session
            }
            steps.pop_front();
            step_frame = 0;
            pause = Pause::NONE;
            // PrintText's frames over: the entity's tick goes on past its record
            if (std::exchange(resume_text, false))
            {
                ResumeAfterText();
                return;
            }
            // A command's stop resumes UpdateEntities at the next entity (RunEntitiesFrom)
            if (const std::optional<std::size_t> resume = std::exchange(resume_entities, std::nullopt))
            {
                RunEntitiesFrom(*resume);
                return;
            }
            ContinueFromMovement();
        }
        return;
    }
    if (step.kind == Step::Kind::CUTSCENE)
    {
        // A cutscene's next frame; once it returns, the rest of the frame it returns in
        ++step_frame;
        StepCutscene();
        return;
    }
    if (step.kind == Step::Kind::REVIVE)
    {
        // A VBlank of the revive's wait; once over, the revive's end and the rest of the frame (:46
        // on), in the tick it's over in (the game's code runs on from its last VBlank wait)
        ++step_frame;
        SetDarkness(0);
        if (revive->Run(state->transient.friday, friday_rules != nullptr))
        {
            return;
        }
        steps.pop_front();
        step_frame = 0;
        pause = Pause::NONE;
        FinishRevive();
        FinishFromSprites();
        return;
    }
    if (step.kind == Step::Kind::QUAKE)
    {
        // (CB11) A VBlank of GaiaEffect's; once it has returned, the rest of the frame (:34 on), in
        // the tick it returns in (the game's code runs on from its last VBlank wait)
        ++step_frame;
        SetDarkness(0);
        if (StepQuake())
        {
            return;
        }
        steps.pop_front();
        step_frame = 0;
        pause = Pause::NONE;
        gaia.reset();
        ContinueAfterAttack();
        return;
    }
    if (step.kind == Step::Kind::SHAKE)
    {
        // (CB12B) A VBlank of ScreenShake's, frozen but for its nudge; once its last has shown, the
        // entities after the one that shook, then the rest of the frame (:38 on), in this tick (the
        // game's code runs on from its last VBlank wait)
        ++step_frame;
        SetDarkness(0);
        if (++shake->frame < shake->frames)
        {
            return;
        }
        steps.pop_front();
        step_frame = 0;
        pause = Pause::NONE;
        shake.reset();
        if (const std::optional<std::size_t> resume = std::exchange(resume_entities, std::nullopt))
        {
            RunEntitiesFrom(*resume);
            return;
        }
        AfterEntities();
        return;
    }
    if (step.kind == Step::Kind::DEBUG_MENU)
    {
        ++step_frame;
        if (StepDebugMenu())
        {
            return;
        }
        steps.pop_front();
        step_frame = 0;
        debug_menu.reset();
        if (debug_warp)
        {
            // MapMenuEnter, FlagMenuEnter: the fade out, LoadRoom_0, the fade in, then the rest of
            // the frame the menu stopped (from :32)
            StartDebugWarp();
            return;
        }
        pause = Pause::NONE;
        ContinueFromMovement();
        return;
    }
    if (step.kind == Step::Kind::SHOP)
    {
        // The shop's text over the room (before the fade out, or after the fade in)
        SetDarkness(0);
        ++step_frame;
        if (StepAction())
        {
            return;
        }
        steps.pop_front();
        step_frame = 0;
        if (!steps.empty())
        {
            // DoorWarp goes on in the frame the text closed in: the fade out's first
            RunStep();
            return;
        }
        // The welcome over: the rest of the frame (as the room change's resume)
        pause = Pause::NONE;
        resume = Pause::NONE;
        RunGameFrame(live_pad);
        return;
    }
    switch (step.kind)
    {
    case Step::Kind::OPEN_DOOR:
        // The door's blocks go, so the doorway is open (CheckForDoorNE/NW, doors.asm)
        if (first_frame)
        {
            for (const auto& [x, y] : *change.opened_door)
            {
                room->map.foreground[static_cast<std::size_t>(y) * room->map.width + x] = 0;
            }
            events.doors_opened = true;
            events.sounds.push_back(SND_DOOR_OPEN);
        }
        SetDarkness(0);
        break;
    case Step::Kind::FADE_OUT:
        // A step darker every 3 frames, from the first, to black (FadeOutToDarkness, screeninit.asm).
        // A door's or stairway's sound as it starts (DoorWarp, roomwarps.asm), or a pit's
        // (HandleFloorPit, floortypes.asm); none for a ladder or a platform.
        if (first_frame && pause == Pause::ROOM_CHANGE)
        {
            switch (change.kind)
            {
            case FloorEvent::Kind::DOOR:
            case FloorEvent::Kind::STAIRS:
                events.sounds.push_back(SND_DOOR);
                break;
            case FloorEvent::Kind::FALL:
                // Not standing on a sprite (HandleFloorPit, floortypes.asm:298-301)
                if (!change.riding)
                {
                    events.sounds.push_back(SND_FALL);
                }
                break;
            default:
                break;
            }
        }
        if (first_frame)
        {
            // Each fade step darkens the room's own colours (DarkenPalette, from g_Pal0Base)
            events.palette_changed = palettes.Restore();
        }
        SetDarkness(std::min(step_frame / FRAMES_PER_FADE_STEP + 1, BLACK));
        break;
    case Step::Kind::WARP_EFFECT:
    case Step::Kind::EFFECT:
        // The effect darkens or lightens the screen itself, from the room's own colours
        if (first_frame)
        {
            transition.Start(step.effect);
            events.palette_changed = palettes.Restore();
        }
        if (const int sound = transition.Tick(random))
        {
            events.sounds.push_back(static_cast<uint8_t>(sound));
        }
        SetDarkness(0);
        break;
    case Step::Kind::LOAD:
        if (first_frame)
        {
            // Keep Nole's final white frame through loading. Other transitions load in black.
            if (transition.Active() && VisualEffect::IsNoleOut(transition.GetId()))
            {
                SetDarkness(0);
            }
            else
            {
                transition = {};
                SetDarkness(BLACK);
            }
            if (pause == Pause::RESCUE)
            {
                PrepareRescueLoad();
            }
            Load();
            if (!room)
            {
                return; // Couldn't: the change is over
            }
            if (pause == Pause::RESCUE)
            {
                FinishRescueLoad();
            }
        }
        // A Life Stock with no sold flag, in the game's debug mode: a beep a frame, then the room's music
        SoundLifeStockAlarm();
        break;
    case Step::Kind::ACTION: // (Above)
    case Step::Kind::CUTSCENE:
    case Step::Kind::SHOP:
    case Step::Kind::DEBUG_MENU:
    case Step::Kind::REVIVE:
    case Step::Kind::QUAKE:
    case Step::Kind::SHAKE: // (CB12B, above)
    case Step::Kind::PALETTE0:
        break;
    case Step::Kind::GAME_OVER_FADE:
        // FadeToBlack: DarkenActivePalette, then Sleep(1), seven times (from the room's own colours)
        if (first_frame)
        {
            events.palette_changed = palettes.Restore();
        }
        SetDarkness(std::min(step_frame / combat::FADE_TO_BLACK_STEP_FRAMES + 1, BLACK), true);
        break;
    case Step::Kind::GAME_OVER_SLEEP:
        SetDarkness(BLACK, true); // FadeToBlack's black
        break;
    case Step::Kind::START_FADE:
        // FadeFromBlack: InitFadeFromBlackParams (6 levels dark), a level lighter each step, all 64
        // colours. InitHUD has unblanked the screen ($8AB8) before it.
        if (first_frame)
        {
            blanked = false;
            blank_after_frame = false;
        }
        SetDarkness(std::max(BLACK - 1 - step_frame / combat::FADE_TO_BLACK_STEP_FRAMES, 0), true);
        break;
    case Step::Kind::ALARM:
        SetDarkness(BLACK);
        SoundLifeStockAlarm();
        break;
    case Step::Kind::FADE_IN:
        // FadeInFromDarkness: the screen unblanked as it starts ($8AB8), before its first wait
        if (first_frame)
        {
            blanked = false;
            blank_after_frame = false;
        }
        // A step lighter every 3 frames, from 6 to as it was (FadeInFromDarkness)
        SetDarkness(std::max(BLACK - 1 - step_frame / FRAMES_PER_FADE_STEP, 0));
        break;
    case Step::Kind::MENU:
        // The room stays dark under the menu, its window over the screen (InitInvDisplay: $921C)
        SetDarkness(BLACK);
        window = true;
        break;
    case Step::Kind::RELOAD:
        // _cmReload's LoadRoom and InitRoomDisplay (the room's own changes are made as the menu's
        // step ends): the screen black and blanked until FadeInFromDarkness
        SetDarkness(BLACK);
        break;
    case Step::Kind::SWORD_GFX:
        // LoadMagicSwordGfx: the room shown, its frames waited; with a sword, its graphics at
        // $F180 after the first (CB11)
        SetDarkness(0);
        if (step_frame == 1)
        {
            LoadSwordGfx();
        }
        break;
    case Step::Kind::ITEM_POST_USE:
        RunItemPostUse();
        if (!room)
        {
            // A room it loaded couldn't: Load cleared the session, the pass and the frame are over
            post_pass.reset();
            post_done = false;
            ResetPostLoads();
            return;
        }
        PostUseColours();
        break;
    case Step::Kind::RESTORE:
        if (first_frame)
        {
            transition.Stop();
            events.palette_changed = palettes.Restore();
        }
        SetDarkness(0);
        break;
    }
    ++step_frame;
    // (The load's own count: Load may have made it longer. A step of no frames lasts one.)
    if (step.kind == Step::Kind::MENU ? menu_closed : step.kind == Step::Kind::ITEM_POST_USE ? post_done : step_frame >= steps.front().frames)
    {
        if (step.kind == Step::Kind::MENU)
        {
            // The menu's close reloads the room (_cmReload, inventorymenu.asm:148-157: LoadRoom),
            // which blanks the screen ($8A18) until the fade in
            ReloadRoomMap();
            window = false;
            blanked = true;
            // LoadRoom's InitRoomSpriteGfx: every sprite's frame loaded again in slot order, a
            // shared slot's last one's (a pressed switch's copies' own, unpressed, until it reloads);
            // the slots given out by index again (a swap's undone), each priority worked out again
            entities.LoadAllSpriteTiles(ListLength(), room ? &room->map : nullptr);
            // LoadRoom's InitRoomSpriteGfx (the player's entry built always), then its LoadSprites
            // (as the player is listed: not IF_NO_DRAW, or RF_LAYOUT_DIRTY)
            const SpriteBody& body = player.GetSprites()[0];
            LoadPlayerTiles();
            StopCompressedRotating();
            StepStatusIcon(true);
            StepStatusIcon((body.interact & SpriteBody::IF_NO_DRAW) == 0 || body.layout_dirty);
            steps[1].frames = GetReloadFrames();
        }
        else if (step.kind == Step::Kind::FADE_OUT)
        {
            // FadeOutToDarkness blanks it after its last wait
            blank_after_frame = true;
        }
        steps.pop_front();
        step_frame = 0;
        menu_closed = false;
        if (step.kind == Step::Kind::GAME_OVER_SLEEP)
        {
            // GameOver's wait is over: what follows (the RAM cleared, RestartFromSave) is the owner's
            game_over = true;
            events.game_over = true;
            DispatchHook("game_over", {});
            return;
        }
        // CheckBell, the last of WarpToRoom (a door, the stairs), of a pit, an elevator and a ladder; not
        // of a warp pad or Nole's (HandleFloorWarpPad), nor the debug menu's warps. It runs as the fade's
        // last wait returns, in the next frame (Tick), as an item's pass has it
        if (steps.empty() && step.kind == Step::Kind::FADE_IN && pause == Pause::ROOM_CHANGE && change.kind != FloorEvent::Kind::WARP_PAD &&
            change.kind != FloorEvent::Kind::DEBUG_WARP)
        {
            bell_due = true;
        }
        // The door's CheckShopEnter, after DoorWarp's fade in (and CheckBell)
        if (steps.empty() && step.kind == Step::Kind::FADE_IN && pause == Pause::ROOM_CHANGE && StartShopEnter())
        {
            SetDarkness(0);
            return;
        }
        if (steps.empty())
        {
            SetDarkness(0);
            // After a room change or the menu, the rest of the frame that started it; after an
            // effect on its own (between frames) nothing more, but the rest of a frame still to
            // run from before it (an effect played between a room change's or the menu's last
            // step and that rest)
            if (pause != Pause::EFFECT)
            {
                resume = pause;
            }
            pause = Pause::NONE;
            if (step.kind == Step::Kind::ITEM_POST_USE)
            {
                // RunItemPostUse returns and the frame goes on (GL:28 on), in the frame the pass
                // ended in, with g_Controller1State as it was left: _closeMenu's clr.b (no buttons),
                // or a dialogue's last read of the pad (UpdateControllerInputs: its input waits, its
                // pauses' and prompts' polls), which ProcessJumpAndFall, ProcessActionButton and
                // HandleDirectionalInput then read
                post_pass.reset();
                ResetPostLoads(); // (the game loop scrolls to the player again)
                resume = Pause::NONE;
                player.ClearControls();
                const dialogue::ScriptText* text = ScriptTextbox();
                if (const std::optional<dialogue::TextPad> read = text ? text->LastPad() : std::nullopt)
                {
                    player.FramePad() = Joypad{read->up, read->down, read->left, read->right, read->a, read->b, read->c, read->start};
                }
                ContinueGameFrame();
            }
        }
    }
}

void RoomSession::RunItemPostUse()
{
    // RunItemPostUse: g_ItemBeingUsed (bit 7 armed) against the post-use entries ($80|id)
    if (!post_pass)
    {
        const uint8_t used = state ? state->transient.item_being_used : 0;
        const auto* entry = item_use && (used & 0x80) ? item_use->Find(static_cast<uint8_t>(used & 0x7F)) : nullptr;
        if (!entry || !entry->post || !item_use->data)
        {
            post_done = true;
            return;
        }
        post_pass = std::make_unique<items::ItemPass>(*entry->post, Landstalker::ItemUse::Context::POST, item_use->data->module,
                                                      static_cast<uint8_t>(used & 0x7F), MakeItemLua());
        post_pass->SetLog(item_use->log);
        post_hidden = false;
    }
    // Its waits are frames; nothing else moves meanwhile
    // Its dialogue (the Short Cake's) reads the hardware pad, not the post-menu mask's (ReadButtons)
    if (post_pass->Run(*state, GetItemWorld(), random, raw_pad) == items::ItemPass::Status::DONE)
    {
        post_done = true;
        const auto item = static_cast<uint8_t>(state->transient.item_being_used & 0x7F);
        item_use->Log(items::DescribeUse(item, "Post", post_pass->GetResult(), false));
        if (post_pass->GetResult() == items::UseResult::FAULT)
        {
            item_use->disabled[item] = true;
            if (post_hidden)
            {
                // The step that would have shown the player again isn't run
                state->transient.combat.no_draw = false;
                SyncPlayerCombat();
            }
            // Nor the load that would have lit the screen its fade blanked
            blanked = false;
            blank_after_frame = false;
            post_screen = {};
        }
        DispatchHook("item_post_use", {item});
    }
}

void RoomSession::DropItemPostUse()
{
    // (The engine's only: a room entered or left from outside the game, the debug keys.) A dialogue
    // under way leaves no box behind, as DropCutscene's
    post_pass.reset();
    post_done = false;
    post_hidden = false;
    ResetPostLoads();
    if (!cutscene && DropCutsceneDialogue())
    {
        if (dialogue::ScriptText* text = ScriptTextbox())
        {
            text->Abort();
        }
    }
}

int RoomSession::ScreenShade::Shade(int frame) const
{
    const int t = frame - start;
    return dir == 0 || t < 0 ? from : from + dir * std::min(t / step_frames + 1, steps);
}

void RoomSession::ResetPostLoads()
{
    post_room.reset();
    post_screen = {};
    camera_hold.reset();
}

void RoomSession::PostUseColours()
{
    SetDarkness(post_screen.Shade(step_frame));
    if (post_screen.blank_at >= 0 && step_frame >= post_screen.blank_at)
    {
        blank_after_frame = true;
        post_screen.blank_at = -1;
    }
    if (post_screen.unblank_at >= 0 && step_frame >= post_screen.unblank_at)
    {
        blanked = false;
        blank_after_frame = false;
        post_screen.unblank_at = -1;
    }
    SoundLifeStockAlarm();
}

std::optional<int> RoomSession::LoadRoomOrWarp(uint16_t& current_room)
{
    // (As CutsceneWorld::LoadRoom's) LookupWarpDestination (roomwarps.asm:218): with an entry at the
    // player's cell, g_OriginalRoom its room, g_CurrentRoom the story's variant of it and the player on
    // its cell at $0808; without one, nothing written. Then LoadRoom_0, mode 0: the player's height
    // above the floor kept
    FloorEvent load;
    load.kind = FloorEvent::Kind::DEBUG_WARP;
    load.room = current_room;
    const EntityPosition& p = player.GetPosition();
    if (const std::vector<WarpEntry> warps = BuildWarpTable(room->warps); const WarpEntry* entry = FindWarp(warps, p.x, p.y))
    {
        load.kind = FloorEvent::Kind::DOOR;
        load.room = entry->room;
        load.arrival = EntityPosition{entry->target_x, entry->target_y, 8, 8, p.z, p.facing};
        ResolveStoryRoom(load);
        current_room = load.room;
    }
    transition = {};
    change = load;
    Load();
    if (!room)
    {
        return std::nullopt;
    }
    return load_frames + load_beeps;
}

void RoomSession::DispatchItemUse(uint8_t item, items::UseResult result)
{
    DispatchHook("item_use", {item, static_cast<int64_t>(result)});
}

namespace {
// An item's Lua pass, on the session's host, run as a coroutine (API 12: ScriptHost::StartBody): each
// segment (to a cutscene.wait or the end) one call, then what its item.* calls asked for, in order
// (ConsumeItem's frames, the texts), then the wait's frames (limits.item_frames in all), then the
// next segment
class SessionItemLua : public items::ItemLuaPass
{
public:
    // The session's part: the host (null: error says why), the body's function, and the world the
    // segments run on (a segment's sounds to play)
    struct Host
    {
        std::function<script::ScriptHost*(std::string& error, script::ScriptHost::FunctionRef& fn)> open;
        std::function<script::ScriptHost::Outcome(script::ScriptHost&, int body, script::ScriptHost::BodyCall&, std::vector<uint8_t>& sounds)>
            resume;
    };
    SessionItemLua(Host host_in, uint8_t item, bool pre, std::function<void(const std::string&)> log)
        : host(std::move(host_in)), log(std::move(log))
    {
        item_call.item = item;
        item_call.pre = pre;
    }
    ~SessionItemLua() override { Close(); }
    Status Resume(GameState&, items::ItemWorld& world, GameRandom&) override
    {
        text.reset();
        literal.clear();
        while (true)
        {
            if (wait > 0 && --wait > 0)
            {
                return Status::FRAME;
            }
            while (!pending.empty())
            {
                const auto effect = pending.front();
                pending.erase(pending.begin());
                switch (effect.kind)
                {
                case script::ScriptHost::ItemCall::Effect::Kind::CONSUME:
                    wait = items::ItemPass::CONSUME_FRAMES;
                    return Status::FRAME;
                case script::ScriptHost::ItemCall::Effect::Kind::MESSAGE:
                    text = static_cast<uint16_t>(effect.value);
                    return Status::TEXT;
                case script::ScriptHost::ItemCall::Effect::Kind::SAY:
                    literal = effect.text;
                    return Status::TEXT;
                }
            }
            if (waiting > 0)
            {
                // The body's cutscene.wait, after its effects
                wait = waiting + 1;
                waiting = 0;
                continue;
            }
            if (ended)
            {
                return Status::DONE;
            }
            if (!Segment(world))
            {
                return Status::DONE;
            }
        }
    }
    const std::optional<uint16_t>& GetTextString() const override { return text; }
    const std::string& GetTextLiteral() const override { return literal; }
    items::UseResult GetResult() const override { return result; }

private:
    // The body's next segment: false once it failed (the pass faults)
    bool Segment(items::ItemWorld& world)
    {
        std::string error;
        if (!running)
        {
            script::ScriptHost::FunctionRef fn;
            running = host.open(error, fn);
            if (running)
            {
                script::ScriptHost::BodyInfo info;
                info.kind = script::ScriptHost::BodyKind::ITEM;
                info.id = item_call.item;
                info.item = &item_call;
                body = running->StartBody(fn, info);
                if (body == 0)
                {
                    error = "the Lua VM has no room for its coroutine";
                }
            }
            if (!running || body == 0)
            {
                return Fault(error);
            }
        }
        std::vector<uint8_t> sounds;
        script::ScriptHost::BodyCall call;
        item_call.effects.clear();
        const script::ScriptHost::Outcome outcome = host.resume(*running, body, call, sounds);
        for (const uint8_t sound : sounds)
        {
            world.PlaySound(sound);
        }
        if (outcome.kind != script::ScriptHost::Outcome::Kind::MET)
        {
            return Fault(outcome.message);
        }
        pending.assign(item_call.effects.begin(), item_call.effects.end());
        using Request = script::ScriptHost::BodyCall::Request;
        if (call.request.kind == Request::Kind::WAIT)
        {
            frames += static_cast<uint64_t>(call.request.value);
            if (const script::Limit cap = running->BodyFrames(script::ScriptHost::BodyKind::ITEM); cap && frames > *cap)
            {
                return Fault("waited past limits.item_frames (" + std::to_string(*cap) + " frames)");
            }
            waiting = static_cast<int>(call.request.value);
            return true;
        }
        if (call.request.kind != Request::Kind::END)
        {
            return Fault("an item's Lua pass can only wait (cutscene.wait, wait_until)");
        }
        ended = true;
        Close();
        result = !item_call.pre                                                   ? items::UseResult::SUCCESS
                 : item_call.exit == script::ScriptHost::ItemCall::Exit::FAIL ? items::UseResult::FAILURE
                 : item_call.exit == script::ScriptHost::ItemCall::Exit::POST ? items::UseResult::POST
                                                                                : items::UseResult::SUCCESS;
        if (result == items::UseResult::FAILURE)
        {
            // item.fail(): Nothing happened, after its texts
            pending.push_back({script::ScriptHost::ItemCall::Effect::Kind::MESSAGE, 0x16, {}});
        }
        return true;
    }
    bool Fault(const std::string& why)
    {
        Close();
        ended = true;
        pending.clear();
        result = items::UseResult::FAULT;
        if (log)
        {
            log("Item " + std::to_string(item_call.item) + "'s Lua pass failed (disabled for the session): " + why);
        }
        return false;
    }
    void Close()
    {
        if (running && body != 0)
        {
            running->EndBody(body);
        }
        body = 0;
    }

    Host host;
    std::function<void(const std::string&)> log;
    script::ScriptHost::ItemCall item_call;
    std::vector<script::ScriptHost::ItemCall::Effect> pending;
    script::ScriptHost* running = nullptr;
    int body = 0;
    bool ended = false;
    int wait = 0;
    int waiting = 0;
    uint64_t frames = 0;
    std::optional<uint16_t> text;
    std::string literal;
    items::UseResult result = items::UseResult::SUCCESS;
};
} // namespace

items::ItemLuaFactory RoomSession::MakeItemLua()
{
    return [this](const Landstalker::ItemUse::Pass& pass, Landstalker::ItemUse::Context context, uint8_t item) -> std::unique_ptr<items::ItemLuaPass>
    {
        const bool pre = context == Landstalker::ItemUse::Context::PRE;
        const std::string where = "items/use/" + Landstalker::ItemUse::GetFileName(item) + (pre ? " Pre" : " Post");
        SessionItemLua::Host host;
        host.open = [this, &pass, where](std::string& error, script::ScriptHost::FunctionRef& fn) -> script::ScriptHost*
        {
            script::ScriptHost* lua = scripts ? scripts->Get() : nullptr;
            if (!lua || !pass.lua)
            {
                error = scripts && !scripts->Error().empty() ? scripts->Error() : "the archive has no Lua host";
                return nullptr;
            }
            try
            {
                fn = lua->ItemPass(where, *pass.lua);
                return lua;
            }
            catch (const std::exception& e)
            {
                error = e.what();
                return nullptr;
            }
        };
        host.resume = [this](script::ScriptHost& lua, int body, script::ScriptHost::BodyCall& call, std::vector<uint8_t>& sounds)
        {
            behaviours.SetSession(LuaSession());
            script::ScriptHost::Outcome outcome;
            {
                EngineWorld world(EngineWorld::Parts{behaviours, player.GetSprites(), sounds, random});
                outcome = lua.ResumeBody(body, world, call);
            }
            behaviours.GetJournal().Clear();
            return outcome;
        };
        return std::make_unique<SessionItemLua>(std::move(host), item, pre, item_use ? item_use->log : nullptr);
    };
}

bool RoomSession::InItemPostUse() const
{
    return !steps.empty() && steps.front().kind == Step::Kind::ITEM_POST_USE;
}

std::string RoomSession::DescribeItemUse() const
{
    if (!post_pass || !state)
    {
        return {};
    }
    const unsigned item = state->transient.item_being_used & 0x7Fu;
    return "Item" + std::string(item < 100 ? (item < 10 ? "00" : "0") : "") + std::to_string(item) + " Post " + post_pass->Describe();
}

uint16_t RoomSession::RoomItemWorld::GetRoom() const
{
    return session->post_room.value_or(session->GetRoomIndex());
}

int64_t RoomSession::RoomItemWorld::GetPlayer(Landstalker::ItemUse::PlayerField field) const
{
    using F = Landstalker::ItemUse::PlayerField;
    const SpriteBody& body = session->player.GetSprites().front();
    switch (field)
    {
    case F::X: return body.cell_x;           // Player_X
    case F::Y: return body.cell_y;           // Player_Y
    case F::FLOOR: return session->player.GetState().floor; // Player_FloorHeight
    case F::GROUND_TYPE: return session->player.GetFloorType(); // Player_GroundType & $3F
    case F::STATUS: return session->state ? session->state->status : 0;
    }
    return 0;
}

bool RoomSession::RoomItemWorld::LifeStockNearby(uint8_t item, int slots) const
{
    const auto& rules = session->entities.GetData().rules;
    return rules && session->room &&
           items::LifeStockAmong(session->player.GetSprites(), session->entities.GetRecords().size(), rules->item_sprite, rules->chest_sprite,
                                 item, slots);
}

void RoomSession::RoomItemWorld::PlaySound(uint8_t sound)
{
    session->events.sounds.push_back(sound);
}

bool RoomSession::RoomItemWorld::AnyHostileEnemies() const
{
    // (CB11) The Statue of Gaia's test (ItemUseGaiaStatue's AnyHostileEnemies), over the room's bodies
    return session->player.IsInRoom() && combat::AnyHostileEnemies(session->player.GetSprites());
}

bool RoomSession::RoomItemWorld::Inflict(uint8_t bit, std::optional<uint8_t>& sound)
{
    if (!session->state || !session->status_rules || !session->damage_rules)
    {
        return false;
    }
    // (A ring's ward: applied all the same, as the game's silent rts: no sound.) The runner plays the
    // sound through its world's PlaySound: this one's, or the menu's (MenuWorld)
    sound = session->InflictStatus(bit);
    return true;
}

bool RoomSession::RoomItemWorld::TileSwap(uint8_t trigger)
{
    // DoTileSwap: the room's swap, at once
    if (!session->room)
    {
        return false;
    }
    const RoomTileSwap* swap = FindTileSwap(session->room->tile_swaps, trigger);
    if (!swap)
    {
        return false;
    }
    ApplyTileSwap(session->room->map, *swap);
    session->events.tile_swaps.push_back(trigger);
    session->events.map_changed = true;
    session->player.SetMap(session->room->map);
    return true;
}

bool RoomSession::RoomItemWorld::LockedDoorUnlockable() const
{
    // CheckUnlockDoor: the room's first LockedDoorSpriteFlags entry, its flag clear
    return session->room && session->state && GameRules::CheckUnlockDoor(session->room->entity_flags, session->state->flags);
}

void RoomSession::RoomItemWorld::UnlockDoorSprite()
{
    // UnlockDoor: the room's first entry (none: nothing); bset of its flag, then $FFFF over its door
    // slot's X:Y (entity n's slot is body n + 1): the list ends there, the door and every entity
    // after it out of the room (EndSpriteList). No ground refresh on this path (_pukScripted).
    if (!session->room || !session->state)
    {
        return;
    }
    const RoomEntityFlags::FlagEntity* door = GameRules::FirstLockedDoor(session->room->entity_flags);
    if (!door)
    {
        return;
    }
    session->state->flags.Set(door->flag);
    if (door->entity >= 0)
    {
        session->EndSpriteList(static_cast<std::size_t>(door->entity));
    }
}

void RoomSession::RoomItemWorld::UnlockDoorTileSwap(uint8_t id)
{
    // UnlockDoorTileSwap: the room's first LockedDoorGfxSwapFlags entry of the id; its flag set
    // (bset), then DoTileSwap of its swap. None: it returns silently (Rooms 159 and 226: the Key
    // spent, nothing opened).
    if (!session->room || !session->state)
    {
        return;
    }
    const RoomTileSwapFlags::Entry* entry = GameRules::FindLockedDoorTileSwap(session->room->tile_swap_flags, id);
    if (!entry)
    {
        session->DebugLog(session->RoomName() + ": the Key opens nothing here (no locked-door tile swap of id " + std::to_string(id) + ")");
        return;
    }
    if (entry->flag)
    {
        session->state->flags.Set(*entry->flag);
    }
    else
    {
        // (No release has one: the flag byte's ext.w puts the game's bset below g_Flags)
        session->DebugLog(session->RoomName() + ": a locked-door tile swap with no flag: the game's bset lands below g_Flags");
    }
    if (!TileSwap(entry->trigger))
    {
        // (AssetSource refuses an entry whose swap the room lacks: LoadTileSwap's hang)
        session->DebugLog(session->RoomName() + ": no tile swap " + std::to_string(entry->trigger) + " (the game hangs there)");
    }
}

void RoomSession::RoomItemWorld::RefreshPlayerGround()
{
    // Player_GroundHeight from (Player_HeightmapOffset): the cell's word, its type with it (the
    // cutscene's ground_from_heightmap)
    session->player.RefreshGround();
}

cutscene::CutsceneDialogue* RoomSession::RoomItemWorld::CutsceneDialogue()
{
    // The cutscene runner's seam (CutsceneBox): the archive's entry in the script textbox, its strings
    // the tick's, the dialogue hook's kind 4 with the item; without the dialogue scripts or the
    // textbox it is over at once with the error, and the pass faults
    return &session->DialogueSeam();
}

uint32_t RoomSession::RoomItemWorld::PlayerPosition() const
{
    const EntityPosition& p = session->player.GetPosition();
    return static_cast<uint32_t>(p.x & 0xFF) << 24 | static_cast<uint32_t>(p.y & 0xFF) << 16 | static_cast<uint32_t>(p.sub_x & 0xFF) << 8 |
           static_cast<uint32_t>(p.sub_y & 0xFF);
}

void RoomSession::RoomItemWorld::SetRoom(uint16_t room)
{
    session->post_room = room;
}

void RoomSession::HoldView()
{
    if (!camera_hold && player.IsInRoom())
    {
        camera_hold = player.GetAnchor();
    }
}

void RoomSession::RoomItemWorld::MovePlayer(const EntityPosition& place)
{
    session->HoldView();
    session->player.SetPosition(place);
}

void RoomSession::RoomItemWorld::SetPlayerCell(uint8_t x, uint8_t y)
{
    EntityPosition p = session->player.GetPosition();
    p.x = x;
    p.y = y;
    MovePlayer(p);
}

void RoomSession::RoomItemWorld::SetPlayerPosition(uint32_t position)
{
    EntityPosition p = session->player.GetPosition();
    p.x = static_cast<int>(position >> 24);
    p.y = static_cast<int>(position >> 16 & 0xFF);
    p.sub_x = static_cast<int>(position >> 8 & 0xFF);
    p.sub_y = static_cast<int>(position & 0xFF);
    MovePlayer(p);
}

void RoomSession::RoomItemWorld::SetPlayerNoDraw(bool on)
{
    // (They stay drawn as the last LoadSprites listed them, until the room's load lists them again)
    session->state->transient.combat.no_draw = on;
    session->post_hidden = on;
    session->SyncPlayerCombat();
}

int RoomSession::RoomItemWorld::FadeOut()
{
    // FadeOutToDarkness (screeninit.asm:107): from the room's own colours, 7 steps darker, Sleep(2)
    // after each, then the screen blanked
    RoomSession& s = *session;
    s.events.palette_changed = s.palettes.Restore() || s.events.palette_changed;
    s.post_screen = ScreenShade{.dir = 1, .steps = BLACK, .step_frames = FRAMES_PER_FADE_STEP, .start = s.step_frame};
    s.post_screen.blank_at = s.step_frame + FADE_FRAMES - 1;
    return FADE_FRAMES;
}

int RoomSession::RoomItemWorld::LoadRoom()
{
    RoomSession& s = *session;
    uint16_t current_room = GetRoom();
    const std::optional<int> frames = s.LoadRoomOrWarp(current_room);
    if (!frames)
    {
        return -1;
    }
    // g_CurrentRoom is the room loaded, the view the player's (InitScrollRegs)
    s.ResetPostLoads();
    // Black for the load, then FadeInFromDarkness: the screen unblanked as it starts ($8AB8), before
    // its first wait, then from 6 steps darker to the room's own
    s.blanked = true;
    s.post_screen = ScreenShade{.from = BLACK, .dir = -1, .steps = BLACK, .step_frames = FRAMES_PER_FADE_STEP, .start = s.step_frame + *frames};
    s.post_screen.unblank_at = s.post_screen.start;
    return *frames + FADE_FRAMES;
}

void RoomSession::RoomItemWorld::CheckBell()
{
    session->CheckBell();
}

void RoomSession::CheckBell()
{
    const ActionRules* rules = entities.GetData().actions.get();
    if (rules && state && room && item_use && item_use->data)
    {
        items::CheckBell(item_use->data->module, state->inventory, rules->room_change.bell_item, GetItemWorld());
    }
}

void RoomSession::RoomItemWorld::RestartBgm()
{
    // As the cutscenes' restart_bgm: g_BGM queued, whatever it is, the music clock told. With the
    // pass's own sounds, so before those of the frame that goes on after it (a sword swing's)
    if (session->bgm)
    {
        PlaySound(*session->bgm);
        if (session->music_clock)
        {
            session->music_clock->Command(*session->bgm);
        }
    }
}

void RoomSession::ResolveStoryRoom(FloorEvent& event)
{
    // As the story has it: a warp's room only when the doorway had a WarpTbl entry
    // (LookupWarpDestination, roomwarps.asm:230-233: without one it writes neither room, and the
    // same room loads again), a pit's, a platform's and a ladder's always (HandleFloorPit,
    // floortypes.asm:295-297; HandleFloorElevator, :320-322; HandleFloorLadder, :341-343): each
    // writes g_OriginalRoom, then CheckForRoomTransition's room to g_CurrentRoom, with the flags of
    // the frame that started the change (nothing between changes them: the fades and effects only
    // wait). The variant is then loaded, and its own visit flag set (SetRoomVisited(g_CurrentRoom)),
    // after the flags were read, as LoadRoom_0 does.
    // (A door's CheckShopExit, shopentry.asm:34-58, and the Mercator wholesaler's stairs'
    // RunShopFarewell, floortypes.asm:167-170, come first: StartShopExit, whose placeholders set
    // no flags. When the shops' scripts run, their frames must come before this.)
    const bool kind_always = event.kind == FloorEvent::Kind::FALL || event.kind == FloorEvent::Kind::CLIMB ||
                             event.kind == FloorEvent::Kind::ELEVATOR;
    if (!kind_always && !event.arrival)
    {
        return;
    }
    event.original = event.room;
    event.room = StoryRoom(transitions, event.room, [this](uint16_t flag) { return state && state->flags.IsSet(flag); });
    if (state)
    {
        state->original_room = *event.original;
    }
}

void RoomSession::Load()
{
    // The room the doorway leads to; with no entry for it in the room's table, the game loads the
    // same room again, the player where they are (LookupWarpDestination, roomwarps.asm). Or the
    // room below a pit, or above a ladder; the player arrives as they came (Player::Arrive).
    try
    {
        // The room left: its hook, on it still
        DispatchHook("room_leave", {room_index});
        // (Already the story's variant: ResolveStoryRoom)
        RoomGraphics next = loader(change.room);
        const bool player_palette = LoadRoomMap(next, EnterMode::GAME);
        // (Their flags and appearance, which their arrival reads)
        SyncPlayerCombat();
        player.Arrive(next, change);
        StorePlayerSprite();
        // (A talk's or cutscene.start's cutscene runs in the ACTION sequence: its op goes on in the
        // new room)
        actions.OnRoomLoad(TalkCutsceneRunning());
        // The new room's animations start afresh (LoadAnimTiles, in LoadRoom_0)
        tiles.Reset(next);
        palettes.Reset(next);
        room_index = next.info.index;
        room = std::move(next);
        events.room_changed = true;
        camera_hold.reset(); // (InitScrollRegs, in the room's display)
        if (sword_colours)
        {
            // (CB11) The room's load puts the player's colours back (UpdateEquipPal)
            sword_colours.reset();
            events.player_palette_changed = true;
        }
        events.player_palette_changed = events.player_palette_changed || player_palette;
        ClearStatusCounts();
        LoadRoomState(EnterMode::GAME);
        // The player's entry built by InitRoomSpriteGfx (always), then by LoadSprites (listed)
        LoadPlayerTiles();
        StopCompressedRotating();
        StepStatusIcon(true);
        LoadSprites();
        // Only in the game's debug mode (RoomEntities::LifeStockAlarms): each such Life Stock's beeps
        if (StartLifeStockAlarm())
        {
            steps.front().frames += load_beeps;
        }
    }
    catch (const std::exception& e)
    {
        events.error = e.what();
        room_index = change.room;
        player.Leave();
        tiles.Reset(RoomGraphics{});
        palettes.Reset(RoomGraphics{});
        entities.Clear();
        behaviours.Clear();
        sprites.clear();
        room.reset();
        transition = {};
        steps.clear();
        step_frame = 0;
        pause = Pause::NONE;
        resume = Pause::NONE;
        menu_closed = false;
        SetDarkness(0);
        blanked = false;
        blank_after_frame = false;
        load_beeps = 0;
        load_music.reset();
    }
}

void RoomSession::PlayEffect(VisualEffect::Id id, int frames)
{
    if (!room || IsBusy())
    {
        return;
    }
    if (frames <= 0)
    {
        frames = std::max(VisualEffect::Duration(id), 1);
    }
    pause = Pause::EFFECT;
    step_frame = 0;
    steps.push_back({Step::Kind::EFFECT, frames, id});
}

const RoomSession::Events& RoomSession::GetEvents() const
{
    return events;
}

const std::optional<RoomGraphics>& RoomSession::GetRoom() const
{
    return room;
}

uint16_t RoomSession::GetRoomIndex() const
{
    return room_index;
}

const std::vector<int>& RoomSession::GetTileFrames() const
{
    return tiles.GetFrames();
}

const PaletteLine& RoomSession::GetPalette() const
{
    return palettes.GetPalette();
}

PaletteLine RoomSession::GetShownPalette() const
{
    PaletteLine shown = palettes.GetPalette();
    for (const auto& [entry, colour] : friday_next_cram)
    {
        shown.words[entry] = colour;
    }
    return shown;
}

int RoomSession::GetDarkness() const
{
    return darkness;
}

bool RoomSession::IsBusy() const
{
    return !steps.empty() || game_over;
}

bool RoomSession::CanOpenMenu() const
{
    // (bne on g_SwordSwingFrame; g_CarryPhase 0 or held)
    const RoomEntities::Data& data = entities.GetData();
    const uint8_t held = data.actions ? data.actions->carry.held : 0;
    return room && player.IsInRoom() && steps.empty() && !game_over && !(state && state->transient.menu_locked) &&
           actions.SwingFrame() == 0 && (actions.CarryPhase() == 0 || actions.CarryPhase() == held);
}

bool RoomSession::InMenu() const
{
    return !steps.empty() && steps.front().kind == Step::Kind::MENU;
}

void RoomSession::CloseMenu(bool post_use)
{
    if (!InMenu())
    {
        return;
    }
    menu_closed = true;
    post_done = false;
    post_pass.reset();
    for (auto it = steps.begin(); it != steps.end(); ++it)
    {
        if (it->kind == Step::Kind::SWORD_GFX)
        {
            // LoadMagicSwordGfx: a flush, and with a sword its graphics and another flush
            it->frames = state && state->equipped[GameState::SWORD] ? 2 : 1;
            if (post_use && item_use)
            {
                steps.insert(it + 1, {Step::Kind::ITEM_POST_USE, 0});
            }
            break;
        }
    }
    masked = Joypad{};
    masked.a = masked.b = masked.c = masked.start = true;
    // _closeMenu's clr.b (g_Controller1State): a post-use dialogue's reads of the pad are its own
    // from here (the pass's end takes the last of them: ITEM_POST_USE)
    if (dialogue::ScriptText* text = ScriptTextbox())
    {
        text->ForgetPad();
    }
}

bool RoomSession::IsChangingRoom() const
{
    return pause == Pause::ROOM_CHANGE && !steps.empty();
}

const Player& RoomSession::GetPlayer() const
{
    return player;
}

const RoomEntities& RoomSession::GetEntities() const
{
    return entities;
}

const SpriteList& RoomSession::GetBodies() const
{
    return player.GetSprites();
}

std::size_t RoomSession::ListLength() const
{
    const SpriteList& bodies = player.GetSprites();
    const std::size_t end = bodies.empty() ? 0 : ListEnd(bodies) - 1;
    return std::min(entities.GetEntities().size(), end);
}

void RoomSession::EndSpriteList(std::size_t entity)
{
    SpriteList& bodies = player.GetSprites();
    if (entity + 1 >= bodies.size() || entity >= entities.GetEntities().size())
    {
        return;
    }
    // (A body behind an earlier end is marked too: it ends the list if that one is reopened)
    bodies[entity + 1].list_end = true;
    const std::size_t out = entities.GetEntities().size() - entity;
    if (const auto& log = entities.GetData().log)
    {
        log(RoomName() + ": the sprite list ends at entity " + std::to_string(entity) + " (" + std::to_string(out) +
            (out == 1 ? " entity" : " entities") + " out of the room)");
    }
}

void RoomSession::PlacePlayer(const EntityPosition& place)
{
    player.SetPosition(place);
    player.RefreshGround();
    player.SetHead(static_cast<uint16_t>(place.z + player.GetSprites().front().height - 1));
}

const std::vector<RoomSession::ShownSprite>& RoomSession::GetSprites() const
{
    return sprites;
}

const RoomSession::ShownSprite* RoomSession::GetPlayerSprite() const
{
    const auto found = std::find_if(sprites.begin(), sprites.end(), [](const ShownSprite& sprite) { return !sprite.entity; });
    return found == sprites.end() ? nullptr : &*found;
}

std::shared_ptr<const SpriteSheet> RoomSession::GetSpriteSheet(uint8_t graphic) const
{
    const RoomEntities::SheetLookup& sheets = entities.GetData().sheets;
    return sheets ? sheets(graphic) : nullptr;
}

void RoomSession::SetViewSize(int width, int height)
{
    view_width = std::max(width, 0);
    view_height = std::max(height, 0);
}

void RoomSession::SetShowHiddenEntities(bool show)
{
    if (show != show_hidden)
    {
        show_hidden = show;
        ListSprites();
    }
}

bool RoomSession::IsShowingHiddenEntities() const
{
    return show_hidden;
}

uint16_t RoomSession::GetFrameCounter() const
{
    return frame_counter;
}

void RoomSession::SetFrameCounter(uint16_t value)
{
    frame_counter = value;
}

void RoomSession::SetLoadFrames(int frames)
{
    load_frames = std::max(frames, 1);
}

int RoomSession::GetReloadFrames() const
{
    return RELOAD_WAITS + std::max(load_frames - LOAD_WAITS, 0);
}
