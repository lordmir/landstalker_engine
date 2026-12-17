#include "RoomSession.h"

#include <algorithm>
#include <cmath>
#include <exception>

namespace
{
    // Sound effects (Audio::PlayEffect's ids, as the game queues them)
    constexpr uint8_t SND_WARP_PAD = 0x4D;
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
}

RoomSession::RoomSession(RoomLoader loader)
    : loader(std::move(loader))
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
    room_index = new_room.info.index;
    room = std::move(new_room);
    steps.clear();
    step_frame = 0;
    finish_tick = false;
    darkness = 0;
    events = Events{};
}

void RoomSession::Leave()
{
    player.Leave();
    room.reset();
    steps.clear();
    step_frame = 0;
    finish_tick = false;
    darkness = 0;
    events = Events{};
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
        // The rest of the frame that changed rooms, in the new room: a door's first step through
        finish_tick = false;
        player.EndTick(pad);
        QueueSoundsOfTick();
        return;
    }
    auto floor = player.BeginTick();
    if (!floor)
    {
        player.EndTick(pad);
        QueueSoundsOfTick();
        return;
    }
    // The floor starts a room change: the game does it all before the rest of this frame
    change = std::move(*floor);
    step_frame = 0;
    if (change.opened_door)
    {
        steps.push_back({Step::Kind::OPEN_DOOR, DOOR_OPEN_FRAMES});
    }
    if (change.kind == FloorEvent::Kind::WARP_PAD)
    {
        steps.push_back({Step::Kind::WARP_PAD_SWEEP, WARP_PAD_FRAMES});
    }
    else
    {
        steps.push_back({Step::Kind::FADE_OUT, FADE_FRAMES});
    }
    steps.push_back({Step::Kind::LOAD, load_frames});
    steps.push_back({Step::Kind::FADE_IN, FADE_FRAMES});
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
        darkness = std::min(step_frame / FRAMES_PER_FADE_STEP + 1, BLACK);
        break;
    case Step::Kind::WARP_PAD_SWEEP:
        if (first_frame)
        {
            events.sounds.push_back(SND_WARP_PAD);
        }
        darkness = GetWarpPadDarkness(step_frame);
        break;
    case Step::Kind::LOAD:
        darkness = BLACK;
        if (first_frame)
        {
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
        room = std::move(next);
        room_index = change.room;
        events.room_changed = true;
    }
    catch (const std::exception& e)
    {
        events.error = e.what();
        room_index = change.room;
        player.Leave();
        room.reset();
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
    constexpr int BOTTOM = 183;
    int total = 0;
    for (int line = FIRST_LINE; line < LINES; ++line)
    {
        int level = 0;
        for (int k = 0; k < 8; ++k)
        {
            const int phase = std::max(frame - 24 + 6 * k, 0);
            int row = phase * phase >> 4;
            if (row >= BOTTOM)
            {
                row = LINES - 1; // $DF: the band covers the rest of the screen (bar its last line)
            }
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
