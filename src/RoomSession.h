#ifndef _ROOM_SESSION_H_
#define _ROOM_SESSION_H_

#include "EntityBehaviours.h"
#include "GameRandom.h"
#include "PhysicsRules.h"
#include "Player.h"
#include "VisualEffect.h"
#include "RoomEntities.h"
#include "RoomGraphics.h"
#include "PaletteAnimator.h"
#include "SpriteGraphics.h"
#include "TileAnimator.h"
#include "state/GameState.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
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
// then runs in the new room. The inventory menu stops the game likewise (CheckForMenuOpen): the
// fade to black, the menu for as long as it's open (see InMenu), then the fade in, and the rest of
// the frame. So does an effect shown on its own (PlayEffect). The entities, tiles and colours don't
// animate while the game is stopped (the frame counter and the random numbers go on), and a fade or
// an effect puts the room's own colours back. Nothing here draws or plays: each tick says what to
// show and play (GetEvents, GetSprites, GetDarkness...), so it can be tested without a window.
//
// The room's entities stand, fall, walk, carry what stands on them and get in the player's way as
// the game's sprites do (see SpriteCollision), running their behaviour scripts (see
// EntityBehaviours: so far their moves and turns): each game frame runs the game's steps for the
// player and the sprites in GameLoop's order (gameloop.asm), and records the player's contact hit
// without applying it (Events::pending_hit).
//
// The game's state (GameState), if it has one, decides which entities show (RoomEntities::Reset),
// which music each room starts (LoadRoomMusic: Events::music), and whether the menu may open; and
// each room the game loads does its bookkeeping (GameRules::OnRoomLoad). The session shares the
// state with its owner (main), which changes it between frames.
class RoomSession
{
public:
    // Load a room by index; throws if it can't
    using RoomLoader = std::function<RoomGraphics(uint16_t)>;
    // Each room's entities spawn from entities (with none, a room has none), for state (see
    // RoomEntities::Reset). The player and the entities move by physics (copied), the release's
    // (AssetSource::GetPhysicsRules): there's no player without it. Rooms start music's tracks
    // (copied, AssetSource::GetRoomMusic: see Events::music), and warp pads take the tree warp
    // while its tree_warp_track plays. state may be null: no game state, so every flag is clear, no
    // item is hidden as a room loads, rooms start the track of their music index, and nothing is
    // kept of the rooms gone through.
    RoomSession(RoomLoader loader, const PhysicsRules& physics, const RoomMusic& music, RoomEntities::Data entities = {},
                std::shared_ptr<GameState> state = nullptr);

    // How a room is entered from outside the game: as the game loads one (LoadRoom_0's bookkeeping,
    // GameRules::OnRoomLoad, on the state), or for debugging (Page Up and Down, a reload after a
    // flag is changed), which changes nothing in the state. Either starts the room's music as the
    // state's flags choose it (Events::music).
    enum class EnterMode
    {
        GAME,
        DEBUG,
    };
    // Show this room, with the player standing in it (see Player::Enter), ending any room change
    void Enter(RoomGraphics room, EnterMode mode = EnterMode::GAME);
    // Or standing at start instead, which should be over the floor
    void Enter(RoomGraphics room, const EntityPosition& start, EnterMode mode = EnterMode::GAME);
    // No room
    void Leave();

    // One frame (1/60s): of the game, or of a room change
    void OnTick(const Joypad& pad);
    // One frame in which nothing of the game's runs, as when the game waits for its dialogue: the
    // frame is counted, and the random numbers move on, as the VBlank interrupt does (see OnTick).
    // The buttons held are seen, so that one held through it isn't pressed afresh after it (Start
    // opens the menu only for a fresh press).
    void Hold(const Joypad& pad);

    // What the last tick did, besides moving the player
    struct Events
    {
        std::vector<uint8_t> sounds; // Sound effects to start, in order (Audio::PlayEffect's ids)
        // Where the behaviour scripts' sounds (PlaySound, any id) start in sounds, and how many: they
        // follow the player's
        std::size_t script_sounds_at = 0;
        std::size_t script_sound_count = 0;
        bool room_changed = false;   // GetRoom() has been loaded: show it (it may be the same room again)
        bool doors_opened = false;   // A door's graphic was cleared from GetRoom()'s map: show it again
        bool tiles_changed = false;  // An animation of the room's tiles moved on: see GetTileFrames
        bool palette_changed = false; // A colour of the room's palette changed: see GetPalette
        // The room to go to couldn't be loaded (why): the player is in no room now
        std::optional<std::string> error;
        // The player touched a hostile sprite this frame, or stands on one, or one stands on them
        // (g_PlayerPendingHit with Player_AttackStrength, which the game's ProcessPlayerDamage takes
        // in the same frame): the last hit's strength and sprite (GetBodies' index). Recorded, not
        // applied: nothing hurts the player yet.
        std::optional<PendingHit> pending_hit;
        // The floor started a room change this frame (Player::BeginTick): the rest of the game's
        // frame waits for the new room
        std::optional<FloorEvent> room_change;
        // Start opened the inventory menu this frame (CheckForMenuOpen): the screen fades to black,
        // then the menu shows (InMenu) until CloseMenu, then the room fades in and the rest of this
        // frame runs, its buttons let go. Open the menu now, so it's ready as the fade ends.
        bool menu_requested = false;
        // The room entered or loaded this tick started this music (LoadRoomMusic: Audio::
        // PlayRoomMusic's track, the room's music index's as the flags change it, see
        // SelectRoomMusic), or none: no room, or the state's silent flag is set (the intro), when
        // the game starts nothing and the music playing goes on. Usually with room_changed; a load
        // the Life Stock's beeps hold up (LIFE_STOCK_BEEPS) starts it on a later tick.
        std::optional<uint8_t> music;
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
    // How dark the room should be shown (see RoomView::SetColourState): 0 but in a fade
    int GetDarkness() const;
    // The visual effect showing (a warp's, or one PlayEffect started), if Active: what it does to
    // the colours, and what it draws
    const VisualEffect& GetTransition() const { return transition; }
    // The music the rooms last started (g_BGM: see Events::music), if any has. Warp pads take the
    // tree warp while it is the tree warp's.
    std::optional<uint8_t> GetMusic() const { return bgm; }
    // Whether the game is stopped: for a room change, the menu, or an effect PlayEffect started
    bool IsBusy() const;
    bool IsChangingRoom() const;
    const Player& GetPlayer() const;
    // The room's entities: their sprites and their own palettes (RoomEntities::GetPalettes), set
    // as the room is entered or loaded
    const RoomEntities& GetEntities() const;
    // The sprites' bodies, as the game's sprite table has them (Player::GetSprites): the player's,
    // then each of the room's entities' in room order, GetEntities()' index + 1
    const SpriteList& GetBodies() const;
    // The room's entities' behaviour scripts, in the same order as GetEntities()
    const EntityBehaviours& GetBehaviours() const { return behaviours; }
    // For debugging: no entity's script runs (the rest of each frame does)
    void SetBehavioursFrozen(bool frozen) { behaviours.SetFrozen(frozen); }
    bool AreBehavioursFrozen() const { return behaviours.IsFrozen(); }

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
    // The game's random numbers (g_RNG), which every tick moves on (see GameRandom), the frozen ones
    // too
    const GameRandom& GetRandom() const { return random; }
    GameRandom& GetRandom() { return random; }

    // Frames the screen stays black while the next room loads. The game spends 17 frames at least
    // (waiting for the display to take the new room's graphics), plus however long its CPU takes to
    // unpack them: about 20-28 frames in all. A load here takes about a frame.
    static constexpr int LOAD_FRAMES = 20;
    // Hold the black for this many frames instead (at least 1), from the next room change: e.g. 17,
    // the game's least, to keep in step with a model of it
    void SetLoadFrames(int frames);
    // A room that places a Life Stock but has no sold flag, loaded with the maximum health below the
    // spawn rules' limit, beeps this many times as it loads (InitialiseSprites' _lsBeepLoop,
    // loadroomsprites.asm:149-158: move.w #$001D,d7; trap #0 SND_SwordHit; WaitUntilVBlank; dbf), a
    // beep a frame, and its load takes that much longer: the room's music starts after them, as
    // LoadRoomMusic follows InitSprites. Only as the game loads a room (a door, a pit...): Enter has
    // no load time. (Code, the same in every release; the game skips it in its debug mode.)
    static constexpr int LIFE_STOCK_BEEPS = 30;
    static constexpr int DOOR_OPEN_FRAMES = 7;   // Sleep(6)
    static constexpr int FADE_FRAMES = 21;       // 7 steps of 3 frames
    static constexpr int WARP_PAD_FRAMES = VisualEffect::Duration(VisualEffect::Id::PAD);   // WarpPadFx

    // Stop the game to show a visual effect from the next tick, for its Duration, or for frames
    // (at least 1) if given (a flash has none of its own: it holds the colours until it's over), with
    // its sounds; then the game goes on as it was. As the game's DoVisualEffect, called between game
    // frames: e.g. by the scripts (the Nole warp, the Mir's red flash), the Goddess Statue's white
    // flash, or the effects' preview. Nothing happens if the game is already stopped (IsBusy).
    void PlayEffect(VisualEffect::Id id, int frames = 0);

    // Whether Start would open the menu now (CheckForMenuOpen's tests): in a room, the game not
    // stopped, and the state's menu not locked (LPA_NO_MENU in g_LockPlayerActions:
    // GameState::Transient::menu_locked). Not done yet, as nothing sets them: the game also won't
    // while the player swings their sword (g_SwordSwingFrame), or while a lift is under way
    // (g_CarryPhase other than 0 or $17).
    bool CanOpenMenu() const;
    // Whether the menu shows: the game stopped for it, the screen faded out, until CloseMenu. The
    // joypad is the menu's meanwhile (InventoryModel::Tick), and this session's ticks only count.
    bool InMenu() const;
    // The menu has closed (its own fade out ended): from the next tick the room fades in (21
    // frames), then the rest of the frame that opened it runs with no buttons (CheckForMenuOpen's
    // clr.b g_Controller1State). Any of A, B, C and Start still held are then ignored until let go
    // (an engine choice: a B held through the menu's close doesn't jump, nor a Start reopen it).
    // The game reloads the room as the menu closes (LoadRoom); here it stays as it was.
    void CloseMenu();
private:
    // A step of a room change, which lasts some frames
    struct Step
    {
        enum class Kind
        {
            OPEN_DOOR,
            FADE_OUT,
            WARP_EFFECT, // A warp pad's effect, the room changing
            LOAD,
            FADE_IN,
            EFFECT,      // An effect on its own (PlayEffect)
            MENU,        // The menu shows, until CloseMenu
        };
        Kind kind;
        int frames;
        VisualEffect::Id effect = VisualEffect::Id::PAD;
    };
    VisualEffect transition;
    // The frame, but for counting it
    void Tick(const Joypad& pad);
    // The buttons as the frame takes them (the menu's masks, Start pressed afresh), as OnTick and
    // Hold read them
    Joypad ReadButtons(const Joypad& pad);
    // The frame's VBlank
    void EndFrame();
    // Show the next frame of the room change
    void RunStep();
    // Load the room the player is going to, and put them in it
    void Load();
    void QueueSoundsOfTick();
    // A game frame after ProcessFloorType (GameLoop, gameloop.asm:25-49): the player's controls,
    // Start opening the menu, then ContinueGameFrame
    void RunGameFrame(const Joypad& pad);
    // The rest of it, from ProcessJumpAndFall (:30): the player's jump or fall and walk, the
    // sprites' steps, the player's ride and animation, then FinishGameFrame
    void ContinueGameFrame();
    // The rest of a game frame, once the player and the sprites have moved: the entities' poses
    // (UpdateFrames), the sprites listed (LoadSprites), the room's tiles animate (UpdateAnimTiles,
    // GameLoop), then the frame's sounds
    void FinishGameFrame();
    // What the game does to the state as it loads a room (GAME), then the room's entities spawn,
    // with their bodies, and its music is chosen
    void LoadRoomState(EnterMode mode);
    // The room's entities spawn, with their bodies
    void ResetEntities();
    // List the sprites to show (see GetSprites)
    void ListSprites();
    // Whether the game would list a sprite whose anchor is offset by (dx, dy) from the player's
    // (ProjectSpriteToScreen)
    static bool IsInGameWindow(int dx, int dy);
    // Whether an entity's sprite, its anchor offset by (dx, dy) from the player's, shows in the view
    bool IsInView(int dx, int dy, const SpriteSheet& sheet) const;

    RoomLoader loader;
    RoomMusic music;
    std::shared_ptr<GameState> state;
    std::optional<uint8_t> bgm; // g_BGM: see GetMusic
    Player player;
    TileAnimator tiles;
    PaletteAnimator palettes;
    RoomEntities entities;
    EntityBehaviours behaviours;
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
    // What the steps are for: a room change or the menu, after which the rest of the frame that
    // started it runs; or an effect on its own, between frames
    enum class Pause
    {
        NONE,
        ROOM_CHANGE,
        MENU,
        EFFECT,
    };
    Pause pause = Pause::NONE;
    // The room change or the menu is over, but the rest of the frame that started it still has to
    // run (ROOM_CHANGE, MENU), or nothing (NONE)
    Pause resume = Pause::NONE;
    // CloseMenu was called: the menu's step ends with this tick
    bool menu_closed = false;
    // The buttons ignored until they're let go (see CloseMenu), and whether Start was held on the
    // last tick (the menu opens on a press of it)
    Joypad masked;
    bool start_held = false;
    bool start_pressed = false; // Pressed on this tick, not the last
    int darkness = 0;
    int load_frames = LOAD_FRAMES;
    // The Life Stock's beeps still to sound in the load step (LIFE_STOCK_BEEPS), and the music it
    // holds back until they have
    int load_beeps = 0;
    std::optional<uint8_t> load_music;
    uint16_t frame_counter = 0;
    GameRandom random;
};

#endif // _ROOM_SESSION_H_
