#ifndef _ROOM_SESSION_H_
#define _ROOM_SESSION_H_

#include "Player.h"
#include "VisualEffect.h"
#include "RoomEntities.h"
#include "RoomGraphics.h"
#include "PaletteAnimator.h"
#include "SpriteGraphics.h"
#include "StoryFlags.h"
#include "TileAnimator.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// The player in a room, with the room's entities (see RoomEntities) and its tiles and colours
// animating (see TileAnimator, PaletteAnimator), going from room to room through its doors, stairs,
// warp pads, pits and ladders as the game takes them (ProcessFloorType and what it calls: DoorWarp,
// HandleFloorPit, HandleFloorLadder, the fades, LoadRoom_0). Ticked once a frame. A room change
// stops the game for its frames, as in the game: a door's graphic opening (7 frames), the fade to
// black (21), loading (LOAD_FRAMES), then the fade in (21). Pads replace the first fade
// with a sweep, or both fades with tree or Nole effects. The rest of the frame that started it
// then runs in the new room. The entities, tiles and colours don't animate while the game is
// stopped, and a fade or warp pad sweep puts the room's own colours back. Nothing here draws or
// plays: each tick says what to show and play (GetEvents, GetSprites, GetDarkness...), so it can be
// tested without a window.
class RoomSession
{
public:
    // Load a room by index; throws if it can't
    using RoomLoader = std::function<RoomGraphics(uint16_t)>;
    // Each room's entities spawn from entities (with none, a room has none), with the story as it
    // is at the start of a game
    explicit RoomSession(RoomLoader loader, RoomEntities::Data entities = {});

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
        bool tiles_changed = false;  // An animation of the room's tiles moved on: see GetTileFrames
        bool palette_changed = false; // A colour of the room's palette changed: see GetPalette
        // The room to go to couldn't be loaded (why): the player is in no room now
        std::optional<std::string> error;
    };
    const Events& GetEvents() const;

    // The room the player is in (as changed by doors opening), if any
    const std::optional<RoomGraphics>& GetRoom() const;
    // Its index, or the one that couldn't be loaded
    uint16_t GetRoomIndex() const;
    // The frame each of its tile animations shows (RoomGraphics::animations' order): all 0 as a
    // room is entered or loaded
    const std::vector<int>& GetTileFrames() const;
    // The room's palette line as the screen shows it now (its palette animations'), undarkened:
    // its own colours as it is entered or loaded
    const std::array<uint16_t, 16>& GetPalette() const;
    // How dark the room should be shown (see RoomView::SetBrightness): 0 but in a room change
    int GetDarkness() const;
    const VisualEffect& GetTransition() const { return transition; }
    bool IsChangingRoom() const;
    const Player& GetPlayer() const;
    void SetEquipment(Player::Equipment value) { player.SetEquipment(value); }
    // The room's entities: their sprites and their own palettes (RoomEntities::GetPalettes), set
    // as the room is entered or loaded
    const RoomEntities& GetEntities() const;

    // A sprite to show: the player, or one of the room's entities
    struct ShownSprite
    {
        // Its index in GetEntities().GetEntities(), or none for the player
        std::optional<std::size_t> entity;
        SpritePose pose;
        SpritePaletteRef palette;
        PixelPosition anchor; // In the room's layer image pixels (GetEntityAnchor)
        bool high_priority = true;
    };
    // The sprites to show, the one in front first, as the game lists and orders them each frame
    // (LoadSprites, spriterender.asm: ProjectAllSprites, then SortSpritesByDepth): the player, then
    // the room's entities in order, each that isn't hidden (but see SetShowHiddenEntities) and is
    // where the game would project it (ProjectSpriteToScreen: on its screen, give or take a margin,
    // the camera on the player) or would show in the view (see SetViewSize), sorted by depth. Made
    // again on each game frame, after the entities' idle cycles step on and before the tiles
    // animate, as the game does (UpdateFrames, LoadSprites, UpdateAnimTiles: GameLoop), and as a
    // room is entered or loaded; kept as it is while a room change stops the game. Empty with no
    // room.
    const std::vector<ShownSprite>& GetSprites() const;
    // The view the sprites are shown in, in game pixels, centred on the player's anchor. Where it's
    // bigger than the game's screen (320x224), the sprites that would show in it beyond where the
    // game projects them are listed too. Any sprite in the list can change how two others end up,
    // however far from them it is (see SortSpritesByDepth), so the sprites the game lists are
    // ordered among themselves alone, exactly as the game orders them; the others (and the hidden
    // ones, when shown) take the places a sort of the whole list gives them, around those. Taken
    // into account from the next frame.
    static constexpr int GAME_SCREEN_WIDTH = 320;
    static constexpr int GAME_SCREEN_HEIGHT = 224;
    void SetViewSize(int width, int height);
    // For debugging: also show the entities that are hidden, by their own flag or the story (as
    // the Landstalker Editor shows them). The sprites are listed again at once.
    void SetShowHiddenEntities(bool show);
    bool IsShowingHiddenEntities() const;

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
    static constexpr int WARP_PAD_FRAMES = VisualEffect::Duration(VisualEffect::Id::PAD);   // WarpPadFx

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
            WARP_EFFECT,
            LOAD,
            FADE_IN,
        };
        Kind kind;
        int frames;
        VisualEffect::Id effect = VisualEffect::Id::PAD;
    };
    VisualEffect transition;
    // The frame, but for counting it
    void Tick(const Joypad& pad);
    // Show the next frame of the room change
    void RunStep();
    // Load the room the player is going to, and put them in it
    void Load();
    void QueueSoundsOfTick();
    // The rest of a game frame, once the player has moved: the entities' idle cycles (UpdateFrames),
    // the sprites listed (LoadSprites), the room's tiles animate (UpdateAnimTiles, GameLoop), then
    // the frame's sounds
    void FinishGameFrame();
    // The room's entities spawn
    void ResetEntities();
    // List the sprites to show (see GetSprites)
    void ListSprites();
    // Whether the game would list a sprite whose anchor is offset by (dx, dy) from the player's
    // (ProjectSpriteToScreen)
    static bool IsInGameWindow(int dx, int dy);
    // Whether an entity's sprite, its anchor offset by (dx, dy) from the player's, shows in the view
    bool IsInView(int dx, int dy, const SpriteSheet& sheet) const;

    RoomLoader loader;
    Player player;
    TileAnimator tiles;
    PaletteAnimator palettes;
    RoomEntities entities;
    StoryFlags story; // All clear: a new game's
    std::vector<ShownSprite> sprites;
    int view_width = GAME_SCREEN_WIDTH;
    int view_height = GAME_SCREEN_HEIGHT;
    bool show_hidden = false;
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
