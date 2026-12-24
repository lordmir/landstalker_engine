#ifndef _ROOM_SESSION_H_
#define _ROOM_SESSION_H_

#include "EntityBehaviours.h"
#include "GameRandom.h"
#include "PhysicsRules.h"
#include "Player.h"
#include "VisualEffect.h"
#include "RoomEntities.h"
#include "RoomGraphics.h"
#include "RoomTransitions.h"
#include "PaletteAnimator.h"
#include "SpriteGraphics.h"
#include "TileAnimator.h"
#include "rooms/RoomActions.h"
#include "script/ScriptHost.h"
#include "state/GameState.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <set>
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
// the frame. So does an effect shown on its own (PlayEffect), and a Goddess Statue's heal (its
// flash, then the room's colours, then the rest of the frame). The entities, tiles and colours don't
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
// The game's state (GameState), if it has one, decides which entities show (RoomEntities::Spawn
// and ApplyFlagTables), which music each room starts (LoadRoomMusic: Events::music), and whether
// the menu may open; and
// each room the game loads does its bookkeeping (GameRules::OnRoomLoad). The session shares the
// state with its owner (main), which changes it between frames.
class RoomSession
{
public:
    // Load a room by index; throws if it can't
    using RoomLoader = std::function<RoomGraphics(uint16_t)>;
    // Each room's entities spawn from entities (with none, a room has none), for state (see
    // RoomEntities::Spawn). The player and the entities move by physics (copied), the release's
    // (AssetSource::GetPhysicsRules): there's no player without it. Rooms start music's tracks
    // (copied, AssetSource::GetRoomMusic: see Events::music), and warp pads take the tree warp
    // while its tree_warp_track plays. state may be null: no game state, so every flag is clear, no
    // item is hidden as a room loads, rooms start the track of their music index, and nothing is
    // kept of the rooms gone through.
    // A room change goes to the story's variant of the room it leads to, by transitions (copied,
    // AssetSource::GetRoomTransitions: see ResolveStoryRoom) and the state's flags: with none, or
    // no state, to the room itself.
    // The Goddess Statue's floor heals the player by physics' statue rules.
    RoomSession(RoomLoader loader, const PhysicsRules& physics, const RoomMusic& music, RoomEntities::Data entities = {},
                std::shared_ptr<GameState> state = nullptr, RoomTransitions transitions = {});

    // How a room is entered from outside the game: as the game loads one (GAME: LoadRoom_0's
    // bookkeeping, GameRules::OnRoomLoad, on the state); or browsing to it for debugging (DEBUG:
    // Page Up and Down), which keeps the story's state (no visit flag, no duel restore) but starts
    // the room's own state afresh (GameRules::ClearRoomScratch), as every room load of the game
    // does, its own debug room warps too (they go through LoadRoom_0): no scratch flag of the room
    // left is carried in; or reloading it for debugging (DEBUG_RELOAD: after a flag is toggled),
    // which changes nothing in the state, so that a scratch flag toggled shows. Each starts the
    // room's music as the state's flags choose it (Events::music).
    enum class EnterMode
    {
        GAME,
        DEBUG,
        DEBUG_RELOAD,
    };
    // Show this room, with the player standing in it (see Player::Enter), ending any room change
    void Enter(RoomGraphics room, EnterMode mode = EnterMode::GAME);
    // Or standing at start instead, which should be over the floor
    void Enter(RoomGraphics room, const EntityPosition& start, EnterMode mode = EnterMode::GAME);
    // Or as a room change of arrival's kind brings them in: from start, where they were in the room
    // left, placed as Player::Arrive places them (SetPlayerArrivalZ's mode: down a pit, half a level
    // under the room's top, falling at $10), before the room's sprites. The room left is taken to be
    // as high as this one (an ELEVATOR's rise keeps its height above it).
    void Enter(RoomGraphics room, const EntityPosition& start, const FloorEvent& arrival, EnterMode mode = EnterMode::GAME);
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
        // GetRoom()'s map (its layers and heightmap) changed: the scripts' tile swaps (tile_swaps),
        // or the room's reload as the menu closes. Show it again.
        bool map_changed = false;
        // The triggers of the tile swaps the scripts applied this tick (TriggerTileSwap), in order
        std::vector<uint8_t> tile_swaps;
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
        // frame waits for the new room, the story's variant of the one the floor leads to, and
        // original says which that was (see ResolveStoryRoom)
        std::optional<FloorEvent> room_change;
        // Start opened the inventory menu this frame (CheckForMenuOpen): the screen fades to black,
        // then the menu shows (InMenu) until CloseMenu, then the room fades in and the rest of this
        // frame runs, its buttons let go. Open the menu now, so it's ready as the fade ends.
        bool menu_requested = false;
        // The room entered or loaded this tick started this music (LoadRoomMusic: Audio::
        // PlayRoomMusic's track, the room's music index's as the flags change it, see
        // SelectRoomMusic), or none: no room, or the state's silent flag is set (the intro), when
        // the game starts nothing and the music playing goes on. Usually with room_changed; a load
        // the Life Stock's beeps hold up (its alarm, in the game's debug mode only) starts it on a
        // later tick.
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
    // Whether the game is part-way through a frame that reached a Goddess Statue below full health
    // (StartStatueHeal): stopped for its effect, or the rest of the frame still to run
    bool IsStatueHealing() const { return pause == Pause::STATUE || resume == Pause::STATUE; }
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
    // The room actions (RoomEntities::Data::room_actions) as the room last loaded ran them, at
    // CheckFlags' point (ResetEntities): what they read and what they did. With none in the data,
    // or no room loaded, ran is false and the rest empty.
    struct RoomActionLoad
    {
        bool ran = false;
        RoomAct::Inputs inputs;
        // The records as InitialiseSprites left them (and a session_start run at this spawn), and
        // as the room actions and room_spawn left them, before the flag tables; the story's flags
        // as the room actions read them (with a state)
        std::vector<SpawnRecord> spawned;
        std::vector<SpawnRecord> after;
        std::optional<FlagSet> flags;
        SpriteBody player;                // the player as they arrived
        uint16_t playback = 0;            // g_ControllerPlayback before them
        RoomAct::Report report;
    };
    const RoomActionLoad& GetRoomActionLoad() const { return room_action_load; }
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
    // the camera on the player) or would show in the view (see SetViewSize), sorted by depth. The
    // game also lists a sprite it culls or hides whose RF_LAYOUT_DIRTY is set (SpriteBody::
    // layout_dirty: a turn this frame), for this frame alone (_offScreen, :177-182, clears it), and
    // sorts it with the others, so it can change their order; it is shown only where it would be
    // without the bit. Made again on each game frame, after the entities' idle cycles step on and
    // before the tiles animate, as the game does (UpdateFrames, LoadSprites, UpdateAnimTiles:
    // GameLoop), and as a room is entered or loaded; kept as it is while a room change stops the
    // game. Empty with no room.
    const std::vector<ShownSprite>& GetSprites() const;
    // The view the sprites are shown in, in game pixels, centred on the player's anchor. Besides
    // those the game lists, every sprite whose frame reaches into the view is shown, at any size of
    // view, the game's screen (320x224) too: the game lists a sprite by its anchor alone (from 192
    // pixels left of the player's to 191 right, 104 up to 127 down), so even at its size it leaves
    // out some whose frames show at the edge. Showing them changes only what is drawn, never the
    // game's play: they are not in the game's list, so not in its sort. Any sprite in the list can
    // change how two others end up, however far from them it is (see SortSpritesByDepth), so the
    // sprites the game lists are ordered among themselves alone, exactly as the game orders them;
    // the others (and the hidden ones, when shown) go among those, each behind or in front of any
    // the game always draws it behind or in front of, and otherwise where a sort of the whole list
    // puts it (OrderWithUnlisted). Taken into account from the next frame.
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
    // A new game or a load: the session's Lua starts afresh (its globals gone, its modules run again
    // at the next frame, the failed lua: room actions tried again). Also how a session gives up its
    // Lua before another session's first room loads (main.cpp's Init: two hosts never live at once)
    void RestartScripts();
    // The session's Lua (null without scripts)
    script::ScriptSession* GetScripts() const { return scripts.get(); }
    GameRandom& GetRandom() { return random; }

    // Frames the screen stays black while the next room loads. The game spends 17 frames at least
    // (waiting for the display to take the new room's graphics), plus however long its CPU takes to
    // unpack them: about 20-28 frames in all. A load here takes about a frame.
    static constexpr int LOAD_FRAMES = 20;
    // Hold the black for this many frames instead (at least 1), from the next room change: e.g. 17,
    // the game's least, to keep in step with a model of it
    void SetLoadFrames(int frames);
    // In the game's debug mode only (the state's rules' debug_mode_enable not negative: tst.w
    // (DebugModeEnable).w; bmi.s _setBehaviour, loadroomsprites.asm:147-148, which every release's
    // header, $FFFF, takes), a room that places a Life Stock but has no sold flag, loaded with the
    // maximum health below the spawn rules' limit, sounds the spawn rules' Life Stock alarm for that
    // Life Stock as it loads (RoomEntities::LifeStockAlarms; InitialiseSprites' _lsBeepLoop,
    // loadroomsprites.asm:149-158: move.w #29,d7; trap #0 SND_SwordHit; WaitUntilVBlank; dbf in
    // every release: EntitySpawnRules::life_stock_alarm_beeps and life_stock_alarm_sound), a beep a
    // frame, and its load takes that much longer: the room's music starts after them, as
    // LoadRoomMusic follows InitSprites. As the game loads a room (a door, a pit...), and as a room is
    // entered as the game loads one (Enter's GAME and DEBUG: LoadRoom_0, from loading a game or the
    // debug room warp, debugcheats.asm:78): the game stopped, the screen black, for the beeps and the
    // frame that starts the music.
    static constexpr int DOOR_OPEN_FRAMES = 7;   // Sleep(6)
    static constexpr int FADE_FRAMES = 21;       // 7 steps of 3 frames
    static constexpr int WARP_PAD_FRAMES = VisualEffect::Duration(VisualEffect::Id::PAD);   // WarpPadFx

    // Stop the game to show a visual effect from the next tick, for its Duration, or for frames
    // (at least 1) if given (a flash has none of its own: it holds the colours until it's over), with
    // its sounds; then the game goes on as it was. As the game's DoVisualEffect, called between game
    // frames: e.g. by the scripts (the Nole warp, the Mir's red flash) or the effects' preview (the
    // Goddess Statue's white flash, part-way through a frame, is StartStatueHeal's). Nothing happens
    // if the game is already stopped (IsBusy).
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
    // The game reloads the room as the menu closes (_cmReload, inventorymenu.asm:148-157: LoadRoom):
    // its map is loaded again, with the swaps its flags apply (ReloadRoomMap), so a swap a
    // behaviour script made is lost unless a flag now applies it; its entities stay as they were.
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
            EFFECT,      // An effect: on its own (PlayEffect), or the Goddess Statue's
            MENU,        // The menu shows, until CloseMenu
            RESTORE,     // The room's own colours back after an effect, the game still stopped
            ALARM,       // The Life Stock's alarm as a room is entered (Enter), the screen black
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
    // The room change event asks for: the story's variant of its room (CheckForRoomTransition),
    // with its original (FloorEvent::original, and the state's original_room), for the floors the
    // game does it for. As the change starts, before it is published (Events::room_change).
    void ResolveStoryRoom(FloorEvent& event);
    // Enter's: arrival null for the player standing at start
    void EnterAt(RoomGraphics new_room, const EntityPosition& start, const FloorEvent* arrival, EnterMode mode);
    // The room just loaded sounds the Life Stock's alarm (RoomEntities::LifeStockAlarms, the spawn
    // rules' beeps): its beeps to come, and the music held back for them. False if it doesn't.
    bool StartLifeStockAlarm();
    // A frame of the beeps, or once they're over the music they held back
    void SoundLifeStockAlarm();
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
    // What the game does to the state as it loads a room (GAME: GameRules::OnRoomLoad; DEBUG: its
    // GameRules::ClearRoomScratch; DEBUG_RELOAD: nothing), then the room's map as it loads
    // (LoadRoomParams): the tile swaps its flags apply (see ApplyRoomLoadTileSwaps), the map before
    // them kept for the menu's reload. Before the player is put in it, which takes the map.
    void LoadRoomMap(RoomGraphics& new_room, EnterMode mode);
    // The room's map reloaded as the menu closes (LoadRoom: GetTilemap, CheckRoomGfxFlags): the
    // scripts' tile swaps undone, those of the flags as they are now applied
    void ReloadRoomMap();
    // Then the room's entities spawn, with their bodies, and its music is chosen
    void LoadRoomState(EnterMode mode);
    // The room's entities spawn, the room actions change their records (a debug load, DEBUG or
    // DEBUG_RELOAD, logs the flags they change), and their bodies follow
    void ResetEntities(EnterMode mode);
    // DoCustomRoomActions (RoomAct::Run) over the records Spawn made, each lua: entry in its place
    // (RunLuaEntry), then the room_spawn hook (docs/lua_api.md, Room spawn), over the same world: the
    // session's Lua made first if the archive lists modules (StartScripts)
    void RunRoomActions(EnterMode mode);
    // A lua: room action's body (entry, index in the list) as a Lua call over world (all or
    // nothing): the session's host made if it isn't yet, open called with it (the load's dispatch).
    // One that fails (its Lua didn't load or compile, a fault) is logged and not run again this
    // session (lua_entries_failed); one the dispatch's total stopped is undone and logged once.
    void RunLuaEntry(const RoomAct::Entry& entry, std::size_t index, RoomAct::SpawnWorld& world, const RoomAct::Inputs& inputs,
                     const std::function<void(script::ScriptHost*)>& open);
    // The session's Lua, if the archive lists modules, made now if it isn't yet; and session_start
    // on world, once a host is there, if it hasn't run
    void StartScripts(world::World& world);
    // What the scripts' Lua reads besides the room (EntityBehaviours::SetSession)
    EntityBehaviours::Session LuaSession() const;
    // List the sprites to show (see GetSprites)
    void ListSprites();
    // The Goddess Statue the player reached (Player::ReachedStatue) heals them if their health is
    // below the maximum (HandleGoddessStatue, floortypes.asm:513-528): the game stops for its effect
    // (DoVisualEffect, then FlushDMACopyQueue: a frame), the room's colours back (another), then the
    // health and the sound, and the rest of the frame (STATUE). Whether it did.
    bool StartStatueHeal();
    // Log the floor the player is on, if the game runs a handler for it that BeginTick doesn't
    // (Player::GetUnrunFloorHandler): once per floor type in the session
    void LogUnrunFloor();
    // Whether the game would list a sprite whose anchor is offset by (dx, dy) from the player's
    // (ProjectSpriteToScreen)
    static bool IsInGameWindow(int dx, int dy);
    // Whether an entity's sprite, its anchor offset by (dx, dy) from the player's, shows in the view
    bool IsInView(int dx, int dy, const SpriteSheet& sheet) const;

    RoomLoader loader;
    RoomMusic music;
    // The Goddess Statue's heal (PhysicsRules::statue_effect, statue_health, statue_sound)
    VisualEffect::Id statue_effect = VisualEffect::Id::WHITE;
    uint16_t statue_health = 0;
    uint8_t statue_sound = 0;
    RoomTransitions transitions;
    std::shared_ptr<GameState> state;
    std::optional<uint8_t> bgm; // g_BGM: see GetMusic
    RoomActionLoad room_action_load;
    Player player;
    TileAnimator tiles;
    PaletteAnimator palettes;
    RoomEntities entities;
    EntityBehaviours behaviours;
    // The archive's Lua (RoomEntities::Data::scripts): one VM for the game session, made as its
    // first room's entities spawn if the scripts list modules (or, restarted, at the next frame),
    // else at the first lua: room action or Lua condition (ScriptSession); null without scripts.
    // Its hooks (events.on) run as it is made (session_start), as each room's entities spawn
    // (room_spawn: RunRoomActions), as a room's first frame starts (room_load), as a room is left
    // (room_leave) and after the entities each frame (frame): DispatchHook.
    std::unique_ptr<script::ScriptSession> scripts;
    bool scripts_started = false;     // session_start has run
    bool room_load_pending = false;   // room_load runs at the room's first frame
    // The lua: room actions (their indices in the list) that failed this session, passed over at
    // later loads; those the dispatch's total stopped, logged once
    std::set<std::size_t> lua_entries_failed;
    std::set<std::size_t> lua_entries_logged;
    uint64_t logged_floors = 0;       // the floor types LogUnrunFloor has logged, by bit
    uint32_t room_serial = 0;         // the rooms entered (game.room_serial: an entity handle's room)
    // A hook's functions on the room (no-op without a host or one registered), their sounds after
    // the frame's
    void DispatchHook(std::string_view hook, std::initializer_list<int64_t> args);
    std::vector<ShownSprite> sprites;
    int view_width = GAME_SCREEN_WIDTH;
    int view_height = GAME_SCREEN_HEIGHT;
    bool show_hidden = false;
    std::optional<RoomGraphics> room;
    RoomMap loaded_map; // room's map as it was loaded, before the tile swaps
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
        STATUE,
    };
    Pause pause = Pause::NONE;
    // The room change, the menu or the statue's effect is over, but the rest of the frame that
    // started it still has to run (ROOM_CHANGE, MENU, STATUE), or nothing (NONE)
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
    // The Life Stock's beeps still to sound in the load (or alarm) step, their sound, and the music
    // it holds back until they have
    int load_beeps = 0;
    uint8_t load_beep_sound = 0;
    std::optional<uint8_t> load_music;
    uint16_t frame_counter = 0;
    GameRandom random;
};

#endif // _ROOM_SESSION_H_
