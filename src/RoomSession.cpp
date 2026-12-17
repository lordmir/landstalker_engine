#include "RoomSession.h"
#include "SpriteOrder.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <numeric>

namespace
{
    // Sound effects (Audio::PlayEffect's ids, as the game queues them)
    constexpr uint16_t ROOM_NOLE_WARP = 0xAA;
    constexpr uint8_t TREE_WARP_BGM = 7; // RoomMusicLUT[7] = SND_MusicTreeWarp ($1D)
    constexpr uint8_t SND_JUMP = 0x53;
    constexpr uint8_t SND_DOOR = 0x55;
    constexpr uint8_t SND_DOOR_OPEN = 0x58; // SND_DoorLock
    constexpr uint8_t SND_FALL = 0x54;      // Down a pit
    // The landing: the disassembly calls it SND_LadderClimb, the names of $5D and $5E being the
    // wrong way round (climbing a ladder plays $5D, playermovement.asm:269-270)
    constexpr uint8_t SND_LAND = 0x5E;
    constexpr uint8_t SND_CLIMB = 0x5D;
    // A step up a ladder sounds when the frame counter's low bits are all clear: every 4th frame
    constexpr uint16_t CLIMB_SOUND_MASK = 3;

    constexpr int BLACK = 7;
    constexpr int FRAMES_PER_FADE_STEP = 3; // Sleep(2)

    // The player's hitbox half-size (its RotationAndSize & 0x3E, as for every sprite: see
    // GetSpriteHitbox), the same in every release, as IsSpriteHighPriority takes it by default
    constexpr int PLAYER_SIZE = 8;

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

RoomSession::RoomSession(RoomLoader loader, RoomEntities::Data entity_data)
    : loader(std::move(loader))
    , entities(std::move(entity_data))
{
}

void RoomSession::Enter(RoomGraphics new_room)
{
    const EntityPosition start = FindPlayerStart(new_room);
    Enter(std::move(new_room), start);
}

void RoomSession::Enter(RoomGraphics new_room, const EntityPosition& start)
{
    player.Enter(new_room, start);
    tiles.Reset(new_room);
    palettes.Reset(new_room);
    room_index = new_room.info.index;
    room = std::move(new_room);
    transition = {};
    steps.clear();
    step_frame = 0;
    finish_tick = false;
    darkness = 0;
    events = Events{};
    // The room's sprites, as the game loads the room (InitSprites, then LoadSprites)
    ResetEntities();
    ListSprites();
}

void RoomSession::Leave()
{
    player.Leave();
    tiles.Reset(RoomGraphics{});
    palettes.Reset(RoomGraphics{});
    entities.Clear();
    sprites.clear();
    room.reset();
    transition = {};
    steps.clear();
    step_frame = 0;
    finish_tick = false;
    darkness = 0;
    events = Events{};
}

void RoomSession::ResetEntities()
{
    entities.Reset(*room, story);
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
    // The player, then the room's entities in order (ProjectAllSprites), each with its box, then
    // put in order by those (SortSpritesByDepth)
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
    boxes.push_back(GetSpriteHitbox(player.GetPosition(), PLAYER_SIZE));
    const auto& all = entities.GetEntities();
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        const RoomEntities::Entity& entity = all[i];
        const bool hidden = entity.hidden || entity.hidden_by_flags;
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

void RoomSession::OnTick(const Joypad& pad)
{
    Tick(pad);
    // The frame is over: the VBlank interrupt counts it (VInt, interrupts.asm), however it went
    ++frame_counter;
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
    if (finish_tick)
    {
        transition = {};
        // The rest of the frame that changed rooms, in the new room: a door's first step through
        finish_tick = false;
        player.EndTick(pad);
        FinishGameFrame();
        return;
    }
    auto floor = player.BeginTick();
    if (!floor)
    {
        player.EndTick(pad);
        FinishGameFrame();
        return;
    }
    // The floor starts a room change: the game does it all before the rest of this frame
    change = std::move(*floor);
    step_frame = 0;
    if (change.opened_door)
    {
        steps.push_back({Step::Kind::OPEN_DOOR, DOOR_OPEN_FRAMES});
    }
    // HandleFloorWarpPad selects both halves in the departure room, before looking up the exit.
    using Id = VisualEffect::Id;
    const auto warp = [](Id id) { return Step{Step::Kind::WARP_EFFECT, VisualEffect::Duration(id), id}; };
    Step out{Step::Kind::FADE_OUT, FADE_FRAMES};
    Step in{Step::Kind::FADE_IN, FADE_FRAMES};
    if (change.kind == FloorEvent::Kind::WARP_PAD)
    {
        if (room_index == ROOM_NOLE_WARP)
        {
            out = warp(Id::NOLE_OUT);
            in = warp(Id::NOLE_IN);
        }
        else if (room->info.bgm == TREE_WARP_BGM)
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
        if (first_frame)
        {
            switch (change.kind)
            {
            case FloorEvent::Kind::DOOR:
            case FloorEvent::Kind::STAIRS:
                events.sounds.push_back(SND_DOOR);
                break;
            case FloorEvent::Kind::FALL:
                events.sounds.push_back(SND_FALL);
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
        if (first_frame)
        {
            transition.Start(step.effect);
            events.palette_changed = palettes.Restore();
        }
        if (const int sound = transition.Tick())
        {
            events.sounds.push_back(static_cast<uint8_t>(sound));
        }
        darkness = transition.Sweep() >= 0 ? GetWarpPadDarkness(step_frame) : 0;
        break;
    case Step::Kind::LOAD:
        if (first_frame)
        {
            // Keep Nole's final white frame through loading. Other transitions load in black.
            if (transition.Active() && transition.GetId() == VisualEffect::Id::NOLE_OUT)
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
        break;
    case Step::Kind::FADE_IN:
        // A step lighter every 3 frames, from 6 to as it was (FadeInFromDarkness)
        darkness = std::max(BLACK - 1 - step_frame / FRAMES_PER_FADE_STEP, 0);
        break;
    }
    if (++step_frame == step.frames)
    {
        steps.pop_front();
        step_frame = 0;
        if (steps.empty())
        {
            darkness = 0;
            finish_tick = true;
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
        ResetEntities();
        ListSprites();
    }
    catch (const std::exception& e)
    {
        events.error = e.what();
        room_index = change.room;
        player.Leave();
        tiles.Reset(RoomGraphics{});
        palettes.Reset(RoomGraphics{});
        entities.Clear();
        sprites.clear();
        room.reset();
        transition = {};
        steps.clear();
        step_frame = 0;
        finish_tick = false;
        darkness = 0;
    }
}

int RoomSession::GetWarpPadDarkness(int frame)
{
    // The sweep (WarpPadFx, warppadfx.asm): on frame f, band k (0-7) of the screen is 7 - k steps
    // dark, down to line row(k) = max(f - 24 + 6k, 0)^2 / 16 (off the bottom from line 183), each band
    // starting where the last ended and the first shown at the top; a band that ends above line 23
    // isn't shown. Below the last band the room is as it was. Averaged over the 200 lines under the
    // HUD, which the game leaves alone.
    constexpr int FIRST_LINE = 24;
    constexpr int LINES = 224;
    int total = 0;
    for (int line = FIRST_LINE; line < LINES; ++line)
    {
        int level = 0;
        for (int k = 0; k < 8; ++k)
        {
            const int row = VisualEffect::BandEnd(frame, k);
            if (row >= 23 && line < row)
            {
                level = BLACK - k;
                break;
            }
        }
        total += level;
    }
    return static_cast<int>(std::lround(static_cast<double>(total) / (LINES - FIRST_LINE)));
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

bool RoomSession::IsChangingRoom() const
{
    return !steps.empty();
}

const Player& RoomSession::GetPlayer() const
{
    return player;
}

const RoomEntities& RoomSession::GetEntities() const
{
    return entities;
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
