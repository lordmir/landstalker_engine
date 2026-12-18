#include "RoomSession.h"
#include "RoomMusic.h"
#include "SoundIds.h"
#include "state/GameRules.h"
#include "SpriteOrder.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <numeric>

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
                         std::shared_ptr<GameState> state)
    : loader(std::move(loader))
    , music(music)
    , state(std::move(state))
    , player(physics)
    , entities(std::move(entity_data))
{
    const RoomEntities::Data& data = entities.GetData();
    behaviours = EntityBehaviours(EntityBehaviours::Data{data.behaviours, data.rules, data.types, data.log});
}

void RoomSession::Enter(RoomGraphics new_room, EnterMode mode)
{
    const EntityPosition start = FindPlayerStart(new_room);
    Enter(std::move(new_room), start, mode);
}

void RoomSession::Enter(RoomGraphics new_room, const EntityPosition& start, EnterMode mode)
{
    player.Enter(new_room, start);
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
}

void RoomSession::Leave()
{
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
}

void RoomSession::LoadRoomState(EnterMode mode)
{
    // LoadRoom_0 (mapload.asm:157-184): the state's bookkeeping first (the scratch flags, the duel's
    // health, the room visited), then the sprites (InitSprites), then the music (LoadRoomMusic)
    if (state && mode == EnterMode::GAME)
    {
        GameRules::OnRoomLoad(*state, room->info.visit_flag);
    }
    ResetEntities();
    // The room's track (RoomInfo::music, its music index's) as the flags change it; while the
    // silent flag is set nothing starts and g_BGM stays as it was. With no state, the room's track.
    events.music = state ? SelectRoomMusicTrack(music, room->info.music, state->flags) : std::optional<uint8_t>(room->info.music);
    if (events.music)
    {
        bgm = events.music;
    }
}

void RoomSession::ResetEntities()
{
    // Their bodies follow the player's, in room order (InitSprites)
    entities.Reset(*room, state.get());
    SpriteList& bodies = player.GetSprites();
    bodies.resize(1);
    for (std::size_t i = 0; i < entities.GetEntities().size(); ++i)
    {
        bodies.push_back(entities.GetBody(i, *room, player.GetRules()));
    }
    // Then their scripts (InitialiseSprites loads each as it goes, after what decides gravity)
    behaviours.Reset(*room, bodies);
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
    std::vector<ShownSprite> listed;
    std::vector<SpriteHitbox> boxes;
    // Which of listed the game lists (the rest show only in a bigger view, or only when hidden
    // entities are shown), in order
    std::vector<std::size_t> game_listed;
    const PixelPosition centre = player.GetAnchor();
    game_listed.push_back(listed.size());
    listed.push_back(ShownSprite{std::nullopt, player.GetPose(), SpritePaletteRef::Player(), centre, player.IsHighPriority()});
    boxes.push_back(GetSpriteHitbox(player.GetPosition(), player.GetRules().player_size));
    const auto& all = entities.GetEntities();
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        const RoomEntities::Entity& entity = all[i];
        // (Parked out of the room by a pit, it shows where it was, as a hidden one)
        // (IF_NO_DRAW too: ProjectSpriteToScreen skips it as it does SF_HIDDEN)
        const bool hidden = entity.hidden || entity.no_draw || entity.hidden_by_flags || entity.parked;
        if (!entity.drawable || (!show_hidden && hidden))
        {
            continue;
        }
        const PixelPosition anchor = GetEntityAnchor(room->map, entity.position);
        const int dx = anchor.x - centre.x;
        const int dy = anchor.y - centre.y;
        const bool game_lists = !hidden && IsInGameWindow(dx, dy);
        if (!game_lists && !IsInView(dx, dy, *entity.sheet))
        {
            continue;
        }
        if (game_lists)
        {
            game_listed.push_back(listed.size());
        }
        listed.push_back(ShownSprite{i, entity.pose, entity.palette, anchor, entity.high_priority});
        boxes.push_back(GetSpriteHitbox(entity.position, entity.size));
    }
    // What each stands on (its body's, the player's body first, then the entities'), as an index
    // into boxes: one not among them past their end
    const SpriteList& bodies = player.GetSprites();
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
    // sprite can change how they end up (SortSpritesByDepth)
    std::vector<std::size_t> order = game_listed;
    SortSpritesByDepth(order, boxes);
    if (game_listed.size() < listed.size())
    {
        // The others go where sorting them all would put them, among the game's in the game's order:
        // each place the full sort gives one of the game's sprites takes the next of the game's order
        std::vector<std::size_t> full(listed.size());
        std::iota(full.begin(), full.end(), std::size_t{0});
        SortSpritesByDepth(full, boxes);
        std::vector<bool> is_game(listed.size(), false);
        for (const std::size_t index : game_listed)
        {
            is_game[index] = true;
        }
        auto next = order.begin();
        for (std::size_t& index : full)
        {
            if (is_game[index])
            {
                index = *next++;
            }
        }
        order = std::move(full);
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
    behaviours.Run(bodies, cells, random, hit, player.GetRules(),           // :37 UpdateEntities
                   static_cast<uint8_t>(frame_counter));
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
    events.script_sound_count = queued.size();
    events.sounds.insert(events.sounds.end(), queued.begin(), queued.end());
}

void RoomSession::FinishGameFrame()
{
    // UpdateFrames, LoadSprites, UpdateAnimTiles, then CheckAndDoLavaPaletteFx (gameloop.asm), on
    // the count this frame sees
    entities.OnTick();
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
    auto floor = player.BeginTick();
    if (!floor)
    {
        RunGameFrame(pad);
        return;
    }
    // The floor starts a room change: the game does it all before the rest of this frame
    change = std::move(*floor);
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
        // A Life Stock with no sold flag: a beep a frame, then the room's music
        if (load_beeps > 0)
        {
            events.sounds.push_back(SND_SWORD_HIT);
            --load_beeps;
        }
        else if (load_music)
        {
            events.music = load_music;
            load_music.reset();
        }
        break;
    case Step::Kind::FADE_IN:
        // A step lighter every 3 frames, from 6 to as it was (FadeInFromDarkness)
        darkness = std::max(BLACK - 1 - step_frame / FRAMES_PER_FADE_STEP, 0);
        break;
    case Step::Kind::MENU:
        // The room stays dark under the menu
        darkness = BLACK;
        break;
    }
    ++step_frame;
    // (The load's own count: Load may have made it longer)
    if (step.kind == Step::Kind::MENU ? menu_closed : step_frame == steps.front().frames)
    {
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

void RoomSession::Load()
{
    // The room the doorway leads to; with no entry for it in the room's table, the game loads the
    // same room again, the player where they are (LookupWarpDestination, roomwarps.asm). Or the
    // room below a pit, or above a ladder; the player arrives as they came (Player::Arrive).
    try
    {
        RoomGraphics next = loader(change.room);
        player.Arrive(next, change);
        // The new room's animations start afresh (LoadAnimTiles, in LoadRoom_0)
        tiles.Reset(next);
        palettes.Reset(next);
        room = std::move(next);
        room_index = change.room;
        events.room_changed = true;
        LoadRoomState(EnterMode::GAME);
        ListSprites();
        if (entities.LifeStockWithoutFlag())
        {
            load_beeps = LIFE_STOCK_BEEPS;
            load_music = events.music;
            events.music.reset();
            steps.front().frames += LIFE_STOCK_BEEPS;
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
