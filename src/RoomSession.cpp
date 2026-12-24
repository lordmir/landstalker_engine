#include "RoomSession.h"
#include "EngineWorld.h"
#include "RoomMusic.h"
#include "SoundIds.h"
#include "state/GameRules.h"
#include "SpriteOrder.h"
#include "TileSwaps.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <numeric>
#include <sstream>
#include <stdexcept>

namespace
{
    // The sound effects (Audio::PlayEffect's ids, as the game queues them)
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

RoomSession::RoomSession(RoomLoader loader, const PhysicsRules& physics, const RoomMusic& music, RoomEntities::Data entity_data,
                         std::shared_ptr<GameState> state, RoomTransitions transitions)
    : loader(std::move(loader))
    , music(music)
    , statue_effect(static_cast<VisualEffect::Id>(physics.statue_effect))
    , statue_health(physics.statue_health)
    , statue_sound(physics.statue_sound)
    , transitions(std::move(transitions))
    , state(std::move(state))
    , player(physics)
    , entities(std::move(entity_data))
{
    const RoomEntities::Data& data = entities.GetData();
    behaviours = EntityBehaviours(EntityBehaviours::Data{data.behaviours, data.rules, data.types, data.log}, data.extra_bindings);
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

EntityBehaviours::Session RoomSession::LuaSession() const
{
    return EntityBehaviours::Session{state.get(), scripts.get(), room_index, room_serial, bgm.value_or(0)};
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

void RoomSession::EnterAt(RoomGraphics new_room, const EntityPosition& start, const FloorEvent* arrival, EnterMode mode)
{
    LoadRoomMap(new_room, mode);
    player.Enter(new_room, start);
    if (arrival)
    {
        // As Load has them arrive (LoadRoom_0: SetPlayerArrivalZ, then InitSprites)
        player.Arrive(new_room, *arrival);
    }
    tiles.Reset(new_room);
    palettes.Reset(new_room);
    room_index = new_room.info.index;
    room = std::move(new_room);
    transition = {};
    steps.clear();
    step_frame = 0;
    pause = Pause::NONE;
    resume = Pause::NONE;
    menu_closed = false;
    darkness = 0;
    load_beeps = 0;
    load_music.reset();
    events = Events{};
    // The room's sprites, as the game loads the room (InitSprites, then LoadSprites)
    LoadRoomState(mode);
    ListSprites();
    // A Life Stock's alarm, as LoadRoom_0 sounds it (but for a reload, which the game has no
    // such load for)
    if (mode != EnterMode::DEBUG_RELOAD && StartLifeStockAlarm())
    {
        pause = Pause::EFFECT;
        darkness = BLACK;
        steps.push_back({Step::Kind::ALARM, load_beeps + 1});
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
        events.music = load_music;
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
    darkness = 0;
    load_beeps = 0;
    load_music.reset();
    events = Events{};
    // The room_leave hook's sounds, still to play
    events.sounds = leave_sounds;
    room_load_pending = false;
}

void RoomSession::LoadRoomMap(RoomGraphics& new_room, EnterMode mode)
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
    loaded_map = new_room.map;
    ApplyRoomLoadTileSwaps(new_room, [this](uint16_t flag) { return state && state->flags.IsSet(flag); });
}

void RoomSession::ReloadRoomMap()
{
    if (!room)
    {
        return;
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
    room_load_pending = true;
    // The room's track (RoomInfo::music, its music index's) as the flags change it; while the
    // silent flag is set nothing starts and g_BGM stays as it was. With no state, the room's track.
    events.music = state ? SelectRoomMusicTrack(music, room->info.music, state->flags) : std::optional<uint8_t>(room->info.music);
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
    if (playback != load.playback)
    {
        player.SetPlaybackWord(playback);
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
    RunRoomActions(mode);
    entities.ApplyFlagTables(*room, state ? &state->flags : nullptr);
    // Their bodies follow the player's, in room order, up to the end of the list (InitSpritePositions:
    // each placed in turn, lifting the player or parked by what's in the way)
    entities.Place(*room);
    SpriteList& bodies = player.GetSprites();
    bodies.resize(1);
    const auto& spawn_rules = entities.GetData().rules;
    const auto parking = spawn_rules ? std::optional<uint8_t>(spawn_rules->overlap_parking_sprite) : std::nullopt;
    for (std::size_t i = 0; i < entities.GetEntities().size(); ++i)
    {
        player.AddRoomSprite(entities.GetBody(i, *room, player.GetRules()), parking);
    }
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
    if (!room || !player.IsInRoom())
    {
        return;
    }
    SpriteList& bodies = player.GetSprites();
    std::vector<ShownSprite> listed;
    std::vector<SpriteHitbox> boxes;
    // Which of listed are shown: all but those the game lists for RF_LAYOUT_DIRTY alone, hidden or
    // out of the view
    std::vector<bool> shown;
    // Which of listed the game lists (the rest show only in a bigger view, or only when hidden
    // entities are shown), in order
    std::vector<std::size_t> game_listed;
    const PixelPosition centre = player.GetAnchor();
    game_listed.push_back(listed.size());
    listed.push_back(ShownSprite{std::nullopt, player.GetPose(), SpritePaletteRef::Player(), centre, player.IsHighPriority()});
    boxes.push_back(GetSpriteHitbox(player.GetPosition(), player.GetRules().player_size));
    shown.push_back(true);
    const auto& all = entities.GetEntities();
    for (std::size_t i = 0; i < all.size(); ++i)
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
        listed.push_back(ShownSprite{i, entity.pose, entity.palette, anchor, entity.high_priority});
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
    // or hidden, _frameLoadSprite for one shown (spriterender.asm:179, :338)
    for (SpriteBody& body : bodies)
    {
        body.layout_dirty = false;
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
}

void RoomSession::QueueSoundsOfTick()
{
    // As ProcessJumpAndFall plays them (playermovement.asm:820-823, playerjump.asm): the landing,
    // then the jump, both on a frame when a jump starts on landing. Then a step up a ladder's, as
    // the walk plays it, after them (_neLadderAnim, _nwLadderAnim), on this frame's count.
    const auto& state = player.GetState();
    if (state.landed)
    {
        events.sounds.push_back(SND_LAND);
    }
    if (state.jumped)
    {
        events.sounds.push_back(SND_JUMP);
    }
    if (state.climbed && (frame_counter & CLIMB_SOUND_MASK) == 0)
    {
        events.sounds.push_back(SND_CLIMB);
    }
}

void RoomSession::RunGameFrame(const Joypad& pad)
{
    // GameLoop from :25 (gameloop.asm), without the action button (:31), debugging (:28-:29), and
    // what only behaviours, attacks or damage do (:34, :37, :40)
    const Joypad& buttons = player.ReadControls(pad); // :25-:26, which clears the frame's hit
    // :27 CheckForMenuOpen: Start stops the game for the menu, the rest of the frame waiting for it
    if (buttons.start && start_pressed && CanOpenMenu())
    {
        events.menu_requested = true;
        events.sounds.push_back(SND_MENU_OPEN);
        pause = Pause::MENU;
        step_frame = 0;
        menu_closed = false;
        steps.push_back({Step::Kind::FADE_OUT, FADE_FRAMES});
        steps.push_back({Step::Kind::MENU, 0});
        steps.push_back({Step::Kind::FADE_IN, FADE_FRAMES});
        RunStep();
        return;
    }
    ContinueGameFrame();
}

void RoomSession::ContinueGameFrame()
{
    player.JumpOrFall();     // :30
    player.RunMovement();    // :32
    SpriteList& bodies = player.GetSprites();
    PendingHit& hit = player.GetPendingHit();
    const auto cells = [&map = room->map](int x, int y) { return map.GetHeightmapCell(x, y); };
    const auto min_height = static_cast<uint8_t>(room->info.min_level * LEVEL_HEIGHT);
    ClearSpriteActions(bodies);                                             // :33 HandleAttack's clear
    FindSpritesUnderneath(bodies, hit);                                     // :35
    ResetSpriteActions(bodies, cells, min_height, player.GetRules());       // :36 gravity
    // The scripts' flags are the state's, and their tile swaps change the room's map at once, for
    // the entities after them (the cells above read it) and, from the next frame, the player
    behaviours.SetFlags(state ? &state->flags : nullptr);
    // And what their Lua reads and writes besides the room
    behaviours.SetSession(LuaSession());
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
    behaviours.Run(bodies, cells, random, hit, player.GetRules(),           // :37 UpdateEntities
                   static_cast<uint8_t>(frame_counter));
    // The frame hook after the entities, its sounds after theirs (below)
    std::vector<uint8_t> hook_sounds;
    if (scripts && scripts->Peek() && scripts->Peek()->HasHook("frame"))
    {
        const std::size_t before = events.sounds.size();
        DispatchHook("frame", {static_cast<int64_t>(frame_counter)});
        hook_sounds.assign(events.sounds.begin() + static_cast<std::ptrdiff_t>(before), events.sounds.end());
        events.sounds.resize(before);
    }
    if (!behaviours.GetTileSwaps().empty())
    {
        events.tile_swaps = behaviours.GetTileSwaps();
        events.map_changed = true;
        player.SetMap(room->map);
    }
    ValidateSpritesUnderneath(bodies, hit);                                 // :38
    player.FollowSupportZ();                                                // :39 MoveWithPlatformZ
    player.FollowSupportXY();                                               // :40 MoveWithPlatform
    MoveSpritesWithPlatforms(bodies, cells, hit, behaviours.GetPassesPlayerCommand()); // :41
    if (hit.pending)                                                        // :42, recorded only
    {
        events.pending_hit = hit;
    }
    player.Animate(); // :43
    // The entities are drawn where their bodies are, posed for what they did (for :44)
    const auto& all = entities.GetEntities();
    for (std::size_t i = 0; i < all.size(); ++i)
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
    }
    FinishGameFrame();
    // The scripts' sounds (PlaySound) after the player's: the game queues those before
    // UpdateEntities (:30, :32), which QueueSoundsOfTick has queued by now
    const std::vector<uint8_t>& queued = behaviours.GetSounds();
    events.script_sounds_at = events.sounds.size();
    events.script_sound_count = queued.size() + hook_sounds.size();
    events.sounds.insert(events.sounds.end(), queued.begin(), queued.end());
    events.sounds.insert(events.sounds.end(), hook_sounds.begin(), hook_sounds.end());
}

void RoomSession::FinishGameFrame()
{
    // UpdateFrames, LoadSprites, UpdateAnimTiles, then CheckAndDoLavaPaletteFx (gameloop.asm), on
    // the count this frame sees
    entities.OnTick(player.GetSprites());
    ListSprites();
    events.tiles_changed = tiles.OnTick();
    events.palette_changed = palettes.OnTick(frame_counter);
    QueueSoundsOfTick();
}

Joypad RoomSession::ReadButtons(const Joypad& pad)
{
    // The buttons held through the menu's close stay ignored until let go (see CloseMenu). While
    // the menu shows (its last tick included, which ends its step) the joypad is the menu's: the
    // buttons as the session saw them stay as they were, to be let go once it has closed.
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
        start_pressed = live.start && !start_held;
        start_held = live.start;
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
    // The frame is over: the VBlank interrupt counts it (VInt, interrupts.asm), however it went,
    // and moves the random numbers on
    ++frame_counter;
    random.OnVBlank();
}

void RoomSession::Tick(const Joypad& pad)
{
    events = Events{};
    if (!room)
    {
        return;
    }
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
    LogUnrunFloor();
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
    ResolveStoryRoom(change);
    events.room_change = change;
    step_frame = 0;
    pause = Pause::ROOM_CHANGE;
    if (change.opened_door)
    {
        steps.push_back({Step::Kind::OPEN_DOOR, DOOR_OPEN_FRAMES});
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

void RoomSession::LogUnrunFloor()
{
    // What the game's ProcessFloorType does on this floor and the engine doesn't (a spike floor's
    // hits, ice's slide...) would otherwise go unsaid: said once per floor type
    const uint8_t type = player.GetFloorType();
    const char* handler = Player::GetUnrunFloorHandler(type);
    const auto& log = entities.GetData().log;
    if (!handler || !log || (logged_floors >> type & 1) != 0)
    {
        return;
    }
    logged_floors |= uint64_t{1} << type;
    char hex[8];
    std::snprintf(hex, sizeof hex, "$%02X", type);
    log((room ? room->info.name : "The room") + ": the player is on floor type " + hex +
        ", for which the game runs " + handler + "; the engine doesn't run it yet");
}

void RoomSession::RunStep()
{
    const Step step = steps.front();
    const bool first_frame = step_frame == 0;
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
        darkness = 0;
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
        darkness = std::min(step_frame / FRAMES_PER_FADE_STEP + 1, BLACK);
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
        darkness = 0;
        break;
    case Step::Kind::LOAD:
        if (first_frame)
        {
            // Keep Nole's final white frame through loading. Other transitions load in black.
            if (transition.Active() && VisualEffect::IsNoleOut(transition.GetId()))
            {
                darkness = 0;
            }
            else
            {
                transition = {};
                darkness = BLACK;
            }
            Load();
            if (!room)
            {
                return; // Couldn't: the change is over
            }
        }
        // A Life Stock with no sold flag, in the game's debug mode: a beep a frame, then the room's music
        SoundLifeStockAlarm();
        break;
    case Step::Kind::ALARM:
        darkness = BLACK;
        SoundLifeStockAlarm();
        break;
    case Step::Kind::FADE_IN:
        // A step lighter every 3 frames, from 6 to as it was (FadeInFromDarkness)
        darkness = std::max(BLACK - 1 - step_frame / FRAMES_PER_FADE_STEP, 0);
        break;
    case Step::Kind::MENU:
        // The room stays dark under the menu
        darkness = BLACK;
        break;
    case Step::Kind::RESTORE:
        if (first_frame)
        {
            transition.Stop();
            events.palette_changed = palettes.Restore();
        }
        darkness = 0;
        break;
    }
    ++step_frame;
    // (The load's own count: Load may have made it longer. A step of no frames lasts one.)
    if (step.kind == Step::Kind::MENU ? menu_closed : step_frame >= steps.front().frames)
    {
        if (step.kind == Step::Kind::MENU)
        {
            // The menu's close reloads the room (_cmReload, inventorymenu.asm:148-157: LoadRoom)
            ReloadRoomMap();
        }
        steps.pop_front();
        step_frame = 0;
        menu_closed = false;
        if (steps.empty())
        {
            darkness = 0;
            // After a room change or the menu, the rest of the frame that started it; after an
            // effect on its own (between frames) nothing more, but the rest of a frame still to
            // run from before it (an effect played between a room change's or the menu's last
            // step and that rest)
            if (pause != Pause::EFFECT)
            {
                resume = pause;
            }
            pause = Pause::NONE;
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
    // (Not yet: a door first runs CheckShopExit, shopentry.asm:34-58, and the Mercator wholesaler's
    // stairs RunShopFarewell, floortypes.asm:167-170, whose scripts could set flags. When the
    // shops' dialogue runs here, it must come before this.)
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
        LoadRoomMap(next, EnterMode::GAME);
        player.Arrive(next, change);
        // The new room's animations start afresh (LoadAnimTiles, in LoadRoom_0)
        tiles.Reset(next);
        palettes.Reset(next);
        room_index = next.info.index;
        room = std::move(next);
        events.room_changed = true;
        LoadRoomState(EnterMode::GAME);
        ListSprites();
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
        darkness = 0;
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

const std::array<uint16_t, 16>& RoomSession::GetPalette() const
{
    return palettes.GetPalette();
}

int RoomSession::GetDarkness() const
{
    return darkness;
}

bool RoomSession::IsBusy() const
{
    return !steps.empty();
}

bool RoomSession::CanOpenMenu() const
{
    return room && player.IsInRoom() && steps.empty() && !(state && state->transient.menu_locked);
}

bool RoomSession::InMenu() const
{
    return !steps.empty() && steps.front().kind == Step::Kind::MENU;
}

void RoomSession::CloseMenu()
{
    if (!InMenu())
    {
        return;
    }
    menu_closed = true;
    masked = Joypad{};
    masked.a = masked.b = masked.c = masked.start = true;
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

const std::vector<RoomSession::ShownSprite>& RoomSession::GetSprites() const
{
    return sprites;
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
