#ifndef _ROOM_SESSION_H_
#define _ROOM_SESSION_H_

#include "Player.h"
#include "RoomGraphics.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// The player in a room, going from room to room through its doors, stairs, warp pads, pits and
// ladders as the game takes them (ProcessFloorType and what it calls: DoorWarp, HandleFloorPit,
// HandleFloorLadder, the fades, LoadRoom_0). Ticked once a frame. A room change stops the game for
// its frames, as in the game: a door's graphic opening (7 frames), the fade to black (21; a warp
// pad's sweep to black instead, 81), the next room loading in the dark (LOAD_FRAMES, see
// SetLoadFrames), and the fade in (21). The rest of the frame that started it then runs in the new
// room. Nothing here draws or plays: each tick says what to show and play (GetEvents, GetDarkness),
// so it can be tested without a window.
class RoomSession
{
public:
    // Load a room by index; throws if it can't
    using RoomLoader = std::function<RoomGraphics(uint16_t)>;
    explicit RoomSession(RoomLoader loader);

    // Show this room, with the player standing in it (see Player::Enter), ending any room change
    void Enter(RoomGraphics room);
    // Or standing at start instead, which should be over the floor
    void Enter(RoomGraphics room, const EntityPosition& start);
    // No room
    void Leave();

    // One frame (1/60s): of the game, or of a room change
    void OnTick(const Joypad& pad);

    // What the last tick did, besides moving the player
    struct Events
    {
        std::vector<uint8_t> sounds; // Sound effects to start, in order (Audio::PlayEffect's ids)
        bool room_changed = false;   // GetRoom() has been loaded: show it (it may be the same room again)
        bool doors_opened = false;   // A door's graphic was cleared from GetRoom()'s map: show it again
        // The room to go to couldn't be loaded (why): the player is in no room now
        std::optional<std::string> error;
    };
    const Events& GetEvents() const;

    // The room the player is in (as changed by doors opening), if any
    const std::optional<RoomGraphics>& GetRoom() const;
    // Its index, or the one that couldn't be loaded
    uint16_t GetRoomIndex() const;
    // How dark the room should be shown (see RoomView::SetBrightness): 0 but in a room change
    int GetDarkness() const;
    bool IsChangingRoom() const;
    const Player& GetPlayer() const;

    // The game's count of frames (g_VBlankCounter, counted by its VBlank interrupt): every tick
    // counts, the frozen ones of a room change too. Climbing a ladder makes a sound only on frames
    // where it's a multiple of 4, so where it starts decides which.
    uint16_t GetFrameCounter() const;
    void SetFrameCounter(uint16_t value);

    // Frames the screen stays black while the next room loads. The game spends 17 frames at least
    // (waiting for the display to take the new room's graphics), plus however long its CPU takes to
    // unpack them: about 20-28 frames in all. A load here takes about a frame.
    static constexpr int LOAD_FRAMES = 20;
    // Hold the black for this many frames instead (at least 1), from the next room change: e.g. 17,
    // the game's least, to keep in step with a model of it
    void SetLoadFrames(int frames);
    static constexpr int DOOR_OPEN_FRAMES = 7;   // Sleep(6)
    static constexpr int FADE_FRAMES = 21;       // 7 steps of 3 frames
    static constexpr int WARP_PAD_FRAMES = 81;   // WarpPadFx

    // How dark the warp pad's sweep makes the room on a frame of it, 0 to 80: an average over the
    // screen, as the game darkens it in bands from the top down
    static int GetWarpPadDarkness(int frame);

private:
    // A step of a room change, which lasts some frames
    struct Step
    {
        enum class Kind
        {
            OPEN_DOOR,
            FADE_OUT,
            WARP_PAD_SWEEP,
            LOAD,
            FADE_IN,
        };
        Kind kind;
        int frames;
    };
    // The frame, but for counting it
    void Tick(const Joypad& pad);
    // Show the next frame of the room change
    void RunStep();
    // Load the room the player is going to, and put them in it
    void Load();
    void QueueSoundsOfTick();

    RoomLoader loader;
    Player player;
    std::optional<RoomGraphics> room;
    uint16_t room_index = 0;
    Events events;
    // The room change: its steps still to come, the frame of the first, and where it leads
    std::deque<Step> steps;
    int step_frame = 0;
    FloorEvent change;
    // The room change is over, but the rest of the frame that started it still has to run
    bool finish_tick = false;
    int darkness = 0;
    int load_frames = LOAD_FRAMES;
    uint16_t frame_counter = 0;
};

#endif // _ROOM_SESSION_H_
