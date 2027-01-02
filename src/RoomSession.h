#ifndef _ROOM_SESSION_H_
#define _ROOM_SESSION_H_

#include "ActionSequence.h"
#include "DebugMenu.h"
#include "EntityBehaviours.h"
#include "GameRandom.h"
#include "MusicClock.h"
#include "PhysicsRules.h"
#include "PlaybackGuard.h"
#include "Player.h"
#include "PlayerActions.h"
#include "VisualEffect.h"
#include "ControllerEntropy.h"
#include "EquipmentRules.h"
#include "combat/EnemyDamage.h"
#include "combat/Faint.h"
#include "combat/Quake.h"
#include "combat/PlayerDamage.h"
#include "combat/Status.h"
#include "dialogue/SpellBookEffect.h"
#include "friday/Friday.h"
#include "RoomEntities.h"
#include "RoomGraphics.h"
#include "RoomTransitions.h"
#include "PaletteAnimator.h"
#include "SpriteGraphics.h"
#include "TileAnimator.h"
#include "items/ItemUseRunner.h"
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
#include <utility>
#include <vector>

// The player in a room, with the room's entities (see RoomEntities) and its tiles and colours
// animating (see TileAnimator, PaletteAnimator), going from room to room through its doors, stairs,
// warp pads, pits and ladders as the game takes them (ProcessFloorType and what it calls: DoorWarp,
// HandleFloorPit, HandleFloorLadder, the fades, LoadRoom_0). Ticked once a frame. A room change
// stops the game for its frames, as in the game: a door's graphic opening (7 frames), the fade to
// black (21), loading (LOAD_FRAMES), then the fade in (21). Pads replace the first fade
// with a sweep, or both fades with tree or Nole effects. The rest of the frame that started it
// then runs in the new room. The inventory menu stops the game likewise (CheckForMenuOpen): the
// fade to black, the menu for as long as it's open (see InMenu), the room's reload in black
// (GetReloadFrames), then the fade in, and the rest of the frame. So does an effect shown on its own
// (PlayEffect), and a Goddess Statue's heal (its flash, then the room's colours, then the rest of
// the frame). The entities, tiles and colours don't animate while the game is stopped (the frame
// counter and the random numbers go on), and a fade or an effect puts the room's own colours back.
// Nothing here draws or plays: each tick says what to show and play (GetEvents, GetSprites,
// GetDarkness...), so it can be tested without a window.
//
// The room's entities stand, fall, walk, carry what stands on them and get in the player's way as
// the game's sprites do (see SpriteCollision), running their behaviour scripts (see
// EntityBehaviours: so far their moves and turns): each game frame runs the game's steps for the
// player and the sprites in GameLoop's order (gameloop.asm). The player's hits (contact, the damage
// floors) are kept as the game state's pending hit until ProcessPlayerDamage takes it at :42 (see
// SetPlayerDamage): the damage, the recoil, the hurt timer and its flicker.
//
// The game's state (GameState), if it has one, decides which entities show (RoomEntities::Spawn
// and ApplyFlagTables), which music each room starts (LoadRoomMusic: Events::music), and whether
// the menu may open; and
// each room the game loads does its bookkeeping (GameRules::OnRoomLoad). The session shares the
// state with its owner (main), which changes it between frames.
namespace cutscene
{
class Runner;
class CutsceneDialogue;
}
namespace Landstalker::Cutscenes
{
struct CutsceneSet;
}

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
    // The Goddess Statue's floor heals the player by physics' statue rules. The buttons played for
    // the player (Player::GetPlayback: the doors' walks...) are playback's (copied, the release's
    // AssetSource::GetInputPlaybackRules).
    RoomSession(RoomLoader loader, const PhysicsRules& physics, const InputPlaybackRules& playback, const RoomMusic& music,
                RoomEntities::Data entities = {}, std::shared_ptr<GameState> state = nullptr, RoomTransitions transitions = {});

    // How a room is entered from outside the game: as the game loads one (GAME: LoadRoom_0's
    // bookkeeping, GameRules::OnRoomLoad, on the state); or browsing to it for debugging (DEBUG:
    // Page Up and Down), which keeps the story's state (no visit flag, no duel restore) but starts
    // the room's own state afresh (GameRules::ClearRoomScratch), as every room load of the game
    // does, its own debug room warps too (they go through LoadRoom_0): no scratch flag of the room
    // left is carried in; or reloading it for debugging (DEBUG_RELOAD: after a flag is toggled),
    // which changes nothing in the state, so that a scratch flag toggled shows (but that either debug
    // mode shows a player left hidden: IF_NO_DRAW, which what hid them won't clear now). Each starts
    // the room's music as the state's flags choose it (Events::music).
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
    // The game proper's start once the intro is over (GameStart.h makes it from the intro's end):
    // CSA_0113's LoadRoom_0 of the room, with the game's bookkeeping (EnterMode::GAME), the player
    // arriving as its mode 0 has them: at position (its cell, sub-position and facing; the Z the
    // intro's end set), as high above the floor under them as that Z was above left_floor, the
    // Player_FloorHeight the room left gave them (SetPlayerArrivalZ's _zKeepDelta). The controller
    // playback word the intro left, if any, held through the load (LoadRoom_0 doesn't clear it) for
    // the room's actions to read. Then StartGame (screeninit.asm): the screen black until
    // FadeFromBlack lights all 64 colours, the HUD's included, from 6 levels dark, a level every
    // 2 frames. CSA_0113's pops then return to GameLoop after its UpdateEntities (gameloop.asm:37,
    // as a cutscene's load and abandon do): the next tick is the rest of that frame in this room
    // (:38 on, its Sleep a VBlank), and the one after it the first whole game frame.
    struct GameStart
    {
        uint16_t room = 0;
        EntityPosition position;
        int left_floor = 0;
        std::optional<uint16_t> playback_word;
        bool operator==(const GameStart&) const = default;
    };
    void StartGame(RoomGraphics room, const GameStart& start);
    // No room
    void Leave();

    // One frame (1/60s): of the game, or of a room change
    void OnTick(const Joypad& pad);
    // One frame in which nothing of the game's runs, as when the game waits for its dialogue: the
    // frame is counted, and the random numbers move on, as the VBlank interrupt does (see OnTick).
    // The buttons let go of in it are seen (the menu's masks: see CloseMenu).
    void Hold(const Joypad& pad);

    // What the last tick did, besides moving the player
    struct Events
    {
        // The sounds to start, in order: trap #0 commands (effects, music, the driver's commands:
        // SoundQueue sorts them; QueueSessionSounds queues them)
        std::vector<uint8_t> sounds;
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
        // The player's palette line (2) changed under a script's flash: see GetPlayerPaletteFx
        bool player_palette_changed = false;
        // The room to go to couldn't be loaded (why): the player is in no room now
        std::optional<std::string> error;
        // The player's hit pending at :42, where the game's ProcessPlayerDamage takes it
        // (g_PlayerPendingHit with Player_AttackStrength): queued as they touched a hostile sprite,
        // stood on one, or one stood on them, or by a damage floor, this frame or before, the last
        // hit's strength and sprite (GetBodies' index), as it was before ProcessPlayerDamage
        std::optional<PendingHit> pending_hit;
        // What ProcessPlayerDamage did at :42 (see SetPlayerDamage), if it ran: none without a
        // state or the rules
        std::optional<combat::PlayerDamageOutcome> player_damage;
        // The floor started a room change this frame (Player::BeginTick): the rest of the game's
        // frame waits for the new room, the story's variant of the one the floor leads to, and
        // original says which that was (see ResolveStoryRoom)
        std::optional<FloorEvent> room_change;
        // Start opened the inventory menu this frame (CheckForMenuOpen): the screen fades to black,
        // then the menu shows (InMenu) until CloseMenu, then the room fades in and the rest of this
        // frame runs, its buttons let go. Open the menu now, so it's ready as the fade ends.
        bool menu_requested = false;
        // The room entered or loaded this tick started this music (LoadRoomMusic's trap #0: a
        // track or a driver command, the room's music index's as the flags change it, see
        // SelectRoomMusic), or none: no room, or the state's silent flag is set (the intro), when
        // the game starts nothing and the music playing goes on. Usually with room_changed; a load
        // the Life Stock's beeps hold up (its alarm, in the game's debug mode only) starts it on a
        // later tick.
        std::optional<uint8_t> music;
        // The sound commands an action sent part-way through the game (a chest's jingle, then
        // RestoreBGM's g_BGM again; a cutscene's, a dialogue's), in order, each a trap #0 command.
        // The room's music (GetMusic) is unchanged.
        std::vector<uint8_t> action_sounds;
        // Their places among sounds, as the game's code would have queued them all
        // (QueueSessionSounds): how many of sounds came before each of action_sounds, and of both
        // before music. One with no place comes after all of them.
        std::vector<std::size_t> action_sounds_at;
        std::optional<std::pair<std::size_t, std::size_t>> music_at;
        void QueueAction(uint8_t sound)
        {
            action_sounds_at.resize(action_sounds.size(), sounds.size());
            action_sounds_at.push_back(sounds.size());
            action_sounds.push_back(sound);
        }
        void QueueMusic(std::optional<uint8_t> track)
        {
            music = track;
            music_at = std::pair{sounds.size(), action_sounds.size()};
        }
        // The texts the action button's sequence printed this tick (see SetTextHost)
        std::vector<TextRequest> texts;
        // The action button started a sequence this tick (a chest, a talk): the game stops for it
        bool action_started = false;
        // A shop's door event was checked this tick, its gates passed or not ("OnLeave", "OnSteal",
        // "OnEnter": CheckShopExit's and CheckShopEnter's room and facing tests passed)
        std::optional<std::string> shop_event;
        // What the collapse (LoadPlayerSpecialAnimation, :45: see SetFaintRules) did this tick, if
        // it ran: the count stepped, a pose, or its end's branch
        std::optional<combat::CollapseOutcome::Kind> collapse;
        // The revive's end (EkeEkeHealthRecover): the health it gave
        std::optional<uint16_t> revived;
        // Game over's wait ended this tick (IsGameOver)
        bool game_over = false;
        // What :48's UpdatePlayerStatusEffects did this tick, if it ran (see SetStatusRules)
        std::optional<combat::StatusOutcome> status;
        // A cutscene action started this tick (its id: see SetCutscenes), and one ended (its id, and
        // whether it abandoned the script that started it)
        std::optional<uint16_t> cutscene_started;
        std::optional<std::pair<uint16_t, bool>> cutscene_ended;
        // (CB7) What :33's HandleAttack and :34's ProcessDeadEnemies did, if they ran (see
        // SetEnemyDamage)
        std::optional<combat::AttackOutcome> attack;
        std::optional<combat::DeathOutcome> deaths;
        // (CB10) The entities' sheets or palettes changed this tick (enemy AI spawned a sprite,
        // or loaded a projectile's colours; a killed enemy became a money bag or an item box, CB7;
        // a cutscene's retype_enemy, CB13; the player's graphic, loaded by LoadSprites): give the view GetEntities()' sheets and palettes again
        // (SessionSprites.h's RefreshChangedSprites)
        bool sprites_changed = false;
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
    // its own colours as it is entered or loaded. Its words are the game's; beside them its palette
    // file's own colours and its tone, which only the view reads (as in the two below).
    const PaletteLine& GetPalette() const;
    // That line as the frame is drawn (the view's: RoomView::SetRoomPalette): GetPalette, then the
    // CRAM writes Friday's next step will make (her spell's flashes). The game's WaitUntilVBlank runs
    // UpdateFridayAnimation before it waits (vdpcopy.asm); while her spell runs the game only waits
    // (FridayWait, the revive's _waitFriday), so each write lands at the top of the field it shows in,
    // a field before the tiles and the sprite table queued with it (DMAed at that field's VBlank): the
    // field that shows a frame's state shows the next step's writes.
    PaletteLine GetShownPalette() const;
    // The player's palette line (Nigel's, line 2) as a script's flash leaves it, base being the
    // player's own colours: the church cure's CurePaletteEffect (script_visualfx.asm: lines 0 and 2
    // brighter in two ramps, then back down to the saved palette: rules.yaml's CurePalette). None
    // while no flash runs on it. Line 0 is GetPalette's.
    std::optional<PaletteLine> GetPlayerPaletteFx(const PaletteLine& base) const;
    // The screen's ripple this frame (SpellBook, the Destel church's), if it runs: the room's layers
    // moved across line by line (RoomView::SetRowWarp), the sprites and the status bar not
    const std::optional<dialogue::ScreenWave>& GetScreenWave() const { return screen_wave; }
    // How dark the room should be shown (see RoomView::SetColourState): 0 but in a fade; below 0,
    // how much whiter (a cutscene's white fades)
    int GetDarkness() const;
    // Whether the fade (GetDarkness, not 0) is of all 64 colours, as FadeToBlack, FadeFromBlack,
    // FadeToWhite and FadeFromWhite darken or brighten them (palette.asm: d5 63), palette line 3's
    // 10-15 (the status bar's, the HUD's) included; else of the first 58 (FadeOutToDarkness,
    // FadeInFromDarkness, _fadeSteps: d5 $39), which leave those as they are
    bool IsWholePaletteFade() const { return darkness != 0 && whole_palette_fade; }
    // The fade's level as the HUD shows it (Hud::ShowEffect): GetDarkness under a fade of all 64
    // colours (IsWholePaletteFade), else 0
    int GetStatusBarDarkness() const { return IsWholePaletteFade() ? darkness : 0; }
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
    // Whether the next tick is RestorePalette0's VBlank (the last frame's :58 after a poison
    // flash): a frame of the game's with no game code, the flash's frame's second VBlank
    bool IsRestoringPalette0() const { return !steps.empty() && steps.front().kind == Step::Kind::PALETTE0; }
    // Whether the game is part-way through a frame: stopped for the statue's effect or an action
    // (a chest, a talk), or the rest of the statue's frame still to run. Nothing else (a text of
    // the engine's own) should take the frames meanwhile.
    bool IsMidFrame() const
    {
        return IsStatueHealing() || pause == Pause::ACTION || pause == Pause::DEBUG_MENU || pause == Pause::CUTSCENE;
    }

    // The game's debug menu (DebugMenu, its data state/debug_menu.yaml's: null, none), which the
    // engine opens on a key of its own (F1, the virtual pad's command): the game's way in, talking
    // with pad 2's Down held in its debug mode, is never taken (no release's header has it).
    void SetDebugMenu(std::shared_ptr<const DebugMenuData> menu) { debug_menu_data = std::move(menu); }
    // Ask for the menu: it opens at the next frame's :31, where a talk could start (no carry, no
    // swing, the action button's latch clear, not climbing or in the air, no controller playback,
    // no lock), and stops the game there until it closes, the rest of that frame then run (from
    // :32). Refused (false, and logged) now if the game is stopped (a room change, the menu, a text,
    // an effect) or there's no menu; refused (logged) at :31 if a talk couldn't start there. The
    // menu reads the live pad; its text goes to the text host (TextRequest::Kind::DEBUG, the main
    // strings), its sounds to Events::action_sounds; MAP warps as MapMenuEnter (original_room the
    // map's room, the current room its story variant, the player on its cell, sub-positions kept,
    // then LoadRoom_0's full bookkeeping: no door sound, no shop welcome), FLAG clears the flags'
    // first bytes and sets the option's, then reloads the room (FlagMenuEnter).
    bool RequestDebugMenu();
    bool InDebugMenu() const { return debug_menu.has_value(); }
    const DebugMenu* GetDebugMenu() const { return debug_menu ? &*debug_menu : nullptr; }
    // The action button (ProcessActionButton, GameLoop's :31): its latch, and what it is doing
    const PlayerActions& GetActions() const { return actions; }
    // The textbox the actions' texts show in (main's DialogueBox, the tests' HeadlessText), or none:
    // a text then takes a frame. Not owned.
    void SetTextHost(ActionTextHost* host) { text_host = host; }
    // The sound driver as the actions wait for it (RestoreBGM), moved on a frame at each tick's
    // end, or none: a wait then takes a frame. Not owned.
    void SetMusicClock(MusicClock* clock) { music_clock = clock; }
    // The dialogue scripts (the archive's dialogue/: Landstalker::Dialogue::DialogueData), GainItem's
    // strings (dialogue::MakeGainItemRules) and the special characters' voices (by character id,
    // AssetSource::GetTalkSoundEffect), which the talks, the signs, the shops and the lifts outside a
    // shop run (RoomDialogue.cpp: a dialogue::ScriptRunner in the action's frames, its set pieces the
    // no-money darkening and the fades); and the textbox they print in (main's DialogueBox's
    // printer, a test's TextPrinter: not owned), running told true as a script starts and false as
    // it ends (the box then doesn't run its own frames). Without either, or for a script the
    // capability check refuses (the church's cure flash, the island map, the Spell Book, saving),
    // the action's placeholder text, logged.
    void SetDialogue(std::shared_ptr<const Landstalker::Dialogue::DialogueData> data, dialogue::GainItemRules gain_item,
                     std::function<uint8_t(uint16_t)> special_sfx);
    void SetScriptText(dialogue::ScriptText* text, std::function<void(bool running)> running = {});
    bool IsChangingRoom() const;
    const Player& GetPlayer() const;
    // The player's controller playback, to start, lock or stop (the debug keys, a test's set-up)
    ControllerPlayback& GetPlayback() { return player.GetPlayback(); }
    // The room's entities: their sprites and their own palettes (RoomEntities::GetPalettes), set
    // as the room is entered or loaded
    const RoomEntities& GetEntities() const;
    // The sprites' bodies, as the game's sprite table has them (Player::GetSprites): the player's,
    // then each of the room's entities' in room order, GetEntities()' index + 1
    const SpriteList& GetBodies() const;
    // The entities in the sprite list: those before its first end (SpriteBody::list_end: made at run
    // time, or as the room loaded where the release keeps the slots after a flag pass's end,
    // RoomEntities::KeptAfterEnd; any other load-time end is GetEntities()' size), which every walk
    // that tests for the end visits.
    // The bodies after it keep everything (GetBodies, GetEntities: they exist, and come back if a
    // spawn reopens the list).
    std::size_t ListLength() const;
    // The sprite list ends at the entity (UnlockDoor's move.w #$FFFF over its X:Y, roomspriteflags.asm:
    // 246-254; a cutscene's X write with bit 7, Cutscene234's CSA_00EA): its body's list_end (its X
    // and Y read $FF; nothing else changes), so it and every later entity are out of the room until
    // a spawn into its slot reopens the list. None there: nothing (the list already ended before
    // it). Logged.
    void EndSpriteList(std::size_t entity);
    // Between two ticks, the player placed from outside the game (scenario_test's player_places): their
    // box, head and ground cell as CalcSpriteHitbox makes them (loadroomsprites.asm), the rest as it was
    void PlacePlayer(const EntityPosition& place);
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
    // The controller playback's softlock guard (PlaybackGuard: the engine's, not the game's): off
    // by default, as the tests run the game; on in play. Its messages go to the entities' log.
    void SetPlaybackGuard(bool on) { guard.SetEnabled(on); }
    bool IsPlaybackGuarded() const { return guard.IsEnabled(); }
    // For debugging: no entity's script runs (the rest of each frame does)
    void SetBehavioursFrozen(bool frozen) { behaviours.SetFrozen(frozen); }
    bool AreBehavioursFrozen() const { return behaviours.IsFrozen(); }

    // A sprite to show: the player, or one of the room's entities
    struct ShownSprite
    {
        // Its index in GetEntities().GetEntities(), or none for the player
        std::optional<std::size_t> entity;
        // The pose whose frame it shows: its own, but for an entity that shares its tiles with
        // others (RoomEntities::GetShownPose: the frame loaded into them last)
        SpritePose pose;
        SpritePaletteRef palette;
        PixelPosition anchor; // In the room's layer image pixels (GetEntityAnchor)
        bool high_priority = true;
        // The player's status icon over them (BuildVdpSpriteEntry's _chkStatusIcon: in front of
        // them, in their palette and priority, its top left StatusRules::icon_left and icon_up from
        // the anchor), as the frame VRAM's $A280 holds (an index among the status icon's frames,
        // combat::StatusIconSheetIndex); none for an entity, or with no ailment the icon shows, the
        // player not drawn this frame, or no frame loaded yet (what VRAM held there isn't kept)
        std::optional<std::size_t> status_icon;
        // (CB10) The player's burn (BuildVdpSpriteEntry's _chkHitOverlay: IF_HURT with a hit effect
        // bit, RF_HIT_MAGIC, set): drawn instead of them, the tiles VRAM's $9880 holds
        // (GameState's combat.effect_tiles.x9880, a sword's effect), this frame (0 or 1: the
        // VBlank count's low bit, +$18 tiles) of them, in RoomEntities::GetBurnPalette's colours
        // (palette line 1); none for an entity, or with no burn or nothing loaded there
        // (CB11) An entity's too: its overlay from the tiles VRAM's $F180 holds
        // (effect_tiles.f180: LoadMagicSwordGfx's, a cutscene's), in the player's palette (line 2)
        std::optional<std::size_t> burn_frame;
        // (CB11) Which tiles burn_frame's are (x9880's for the player, f180's for an entity)
        GameState::Transient::Combat::EffectTiles overlay_tiles = GameState::Transient::Combat::EffectTiles::NONE;
        // The player's sheet (GetSpriteSheet), by the graphic their tiles were last loaded from
        // (GetPlayerTilesGraphic); an entity's is its own (RoomEntities::Entity::sheet)
        uint8_t player_graphic = 0;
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
    // The player's entry of GetSprites, or null if they aren't listed
    const ShownSprite* GetPlayerSprite() const;
    // The graphic the player's tiles were last loaded from, listed now or not: SpriteGraphic's
    // (Nigel's, or a form's), or a later one's for a pose past its sheet's end (ResolveGlobalPose: a
    // form's collapse)
    uint8_t GetPlayerTilesGraphic() const { return player_tiles_graphic; }
    // A sprite's sheet, by its graphic (RoomEntities::Data::sheets), or null: the player's, whose
    // graphic is ShownSprite::player_graphic as listed and Player::GetLook's now
    std::shared_ptr<const SpriteSheet> GetSpriteSheet(uint8_t graphic) const;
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
    // unpack them: measured (BlastEm, ten rooms), 44 to 56 frames in all, by the room and the release's
    // clock. A load here takes about a frame: this has three for the unpacking.
    static constexpr int LOAD_FRAMES = 20;
    // The frames the game's code waits for in them, at least: LoadRoom_0's three FlushDMACopyQueue
    // (mapload.asm:176-182), then InitRoomDisplay's: the textbox's (RefreshAndClearTextbox:
    // DMACopyTextboxTiles), and InitBlocks' flush and twelve WaitUntilVBlank
    static constexpr int LOAD_WAITS = 17;
    // Hold the black for this many frames instead (at least 1), from the next room change or the next
    // close of the menu (GetReloadFrames): e.g. LOAD_WAITS, the game's least, to keep in step with a
    // model of it
    void SetLoadFrames(int frames);
    // The same for LoadRoom, which reloads the room the player is in as the menu closes: GetTileset's
    // FlushDMACopyQueue (always: g_CurrentTileset is $FF, mapload.asm:284,647) and its own (:290), then
    // InitRoomDisplay's fourteen
    static constexpr int RELOAD_WAITS = 16;
    // Frames the screen stays black as the menu closes, before it fades in: RELOAD_WAITS, and what a
    // room change's frames (LOAD_FRAMES, SetLoadFrames) have past LOAD_WAITS. The same in every room
    // (19 as it is): the game's own count also goes by the room's sprites, up to 3 frames more, which
    // the engine leaves out
    int GetReloadFrames() const;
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
    // stopped, the state's menu not locked (LPA_NO_MENU in g_LockPlayerActions:
    // GameState::Transient::menu_locked), no sword swing under way (g_SwordSwingFrame) and no lift
    // (g_CarryPhase 0, or the carry's held: ActionRules::Carry), which PlayerActions keeps.
    bool CanOpenMenu() const;
    // Whether the menu shows: the game stopped for it, the screen faded out, until CloseMenu. The
    // joypad is the menu's meanwhile (InventoryModel::Tick), and this session's ticks only count.
    bool InMenu() const;
    // The menu has closed (its own fade out ended): from the next tick the screen stays black while
    // the room loads again (GetReloadFrames), then the room fades in (21 frames), then the rest of the
    // frame that opened it runs with no buttons (CheckForMenuOpen's
    // clr.b g_Controller1State). Any of A, B, C and Start still held are then ignored until let go
    // (an engine choice: a B held through the menu's close doesn't jump, nor a Start reopen it).
    // The game reloads the room as the menu closes (_cmReload, inventorymenu.asm:148-157: LoadRoom):
    // its map is loaded again, with the swaps its flags apply (ReloadRoomMap), so a swap a
    // behaviour script made is lost unless a flag now applies it; its entities stay as they were.
    //
    // The close goes on as _cmReload does: LoadRoom and InitRoomDisplay (RELOAD: nothing moves, the
    // screen blanked, so Friday neither; the frame counter, the random numbers, the clock and the
    // music go on, and the joypad isn't read), FadeInFromDarkness (FADE_IN), then
    // LoadMagicSwordGfx (a frame, two with a sword worn as it closes: FlushDMACopyQueue, and with a
    // sword its graphics' decompression and a second flush), then RunItemPostUse: with post_use
    // (the menu's MenuResult::post_use) the item's Post pass (items/ItemUseRunner.h) on the frozen
    // frames of the reloaded room (nothing else moves; its waits are frames, its sounds and tile
    // swaps the frames' events) - and only then the rest of the frame, with no buttons.
    void CloseMenu(bool post_use = false);
    // The item use the post-use pass runs from (null: none)
    void SetItemUse(std::shared_ptr<const items::ItemUseProgram> program) { item_use = std::move(program); }

    // Friday's overlay animation (friday/Friday.h), run at the end of every frame the session
    // counts (OnTick's and Hold's, as the start of the game's WaitUntilVBlank runs it), on the
    // state's GameState::Transient::friday by these rules (null, or no state: not run). Gated as the
    // game's: not while the screen is blanked (from a fade out's last frame, or the menu's close
    // reloading the room, to a fade in's first frame: IsScreenBlanked) nor while the menu shows.
    void SetFridayRules(const FridayRules* rules) { friday_rules = rules; }
    // The player side of combat (combat/PlayerDamage.h), run at :42 on the state (none, or no
    // state: the hit is only recorded, Events::pending_hit): ProcessPlayerDamage by these rules, the
    // defence the armour worn gives (equipment.yaml's, GameRules::PlayerDefence), and the damage
    // pose. The damage floors queue their hits whatever is set (Player::BeginTick).
    void SetPlayerDamage(std::shared_ptr<const combat::PlayerDamageRules> rules, std::shared_ptr<const EquipmentRules> equipment);
    // The engine's "no player damage" (not the game's): the hits are taken as the game's, their
    // random numbers drawn, the recoil, the hurt timer and its flicker run, but no health is lost
    // (so no death). Off as a session starts (every test); main turns it on for play until a death
    // can return to a save, with a debug key.
    void SetPlayerDamageOff(bool off) { player_damage_off = off; }
    bool IsPlayerDamageOff() const { return player_damage_off; }
    // The player's collapse and what ends it (combat/Faint.h), run at :45 on the state with the
    // damage rules (none, or no state: g_PlayerAnimation stays as PlayerDeath left it, logged once).
    // While g_PlayerAnimation isn't 0 the frame reads no buttons (Player::SetInputLocked). Its end:
    // - the stall (the flag) steps the count back, each frame;
    // - Fahl's duel's actions (CSA_0032, CSA_0033) aren't run: logged, the count as the code leaves it;
    // - the Massan rescue: the fade out (21 frames, blanked after), g_PlayerAnimation cleared, the
    //   rescue's room (no story variant: LoadRoom_0 with g_CurrentRoom written) and g_OriginalRoom,
    //   the player on its cell (sub-positions kept), hidden (IF_NO_DRAW), facing its way, the room
    //   loaded (LOAD), Friday's states and the rescue's lock (owner DEATH), the fade in, then the
    //   rest of the frame (from :46) in the next tick. The lock is CSA_001D's to release, which the
    //   engine doesn't run: logged (F2 stops it);
    // - the revive (an EkeEke carried): one used (CheckAndConsumeItem), then the game stopped for
    //   Friday's flight (combat::ReviveWait: Sleep's VBlanks, then until she perches, each a tick,
    //   her animation stepped at each), then the idle pose, the sprites listed (LoadSprites), the
    //   heal (the item use module's ekeeke_heal helper), g_PlayerAnimation 0, the hurt timer, and
    //   the rest of that frame (from :46) in the same tick;
    // - game over (none carried): the rest of the frame isn't run; the sound command (trap #0's
    //   byte: Events::action_sounds), FadeToBlack (7 steps of 2 frames), Sleep(wait) (wait + 1
    //   frames, black), then IsGameOver: what follows (the RAM cleared, g_RNG 0, the save's reload)
    //   is the session's owner's (a new session: main.cpp's new game, as no save exists).
    void SetFaintRules(std::shared_ptr<const combat::FaintRules> rules) { faint_rules = std::move(rules); }
    // (CB7) The enemies' side of combat (combat/EnemyDamage.h), on the state: :33's HandleAttack
    // (the player's sweep: the clink, the damage, the hitstun and knockback script, MarkEnemyDead),
    // :34's ProcessDeadEnemies (the duel, the Sacred Trees, the respawn of the permanent ones, the
    // drops, the Mummy 3's revive), and the entities' EB_Loot ($2D Loot) and EB_ThrownObject hits.
    // None (or no state): no enemy takes damage, the conditions on an entity's health can't be read.
    void SetEnemyDamage(std::shared_ptr<const combat::EnemyDamageRules> rules);
    // What each frame that reads the pad adds to the random numbers (ControllerEntropy, combat.yaml's
    // controller_read): the joypad's buttons as the session got them (OnTick, the second pad
    // absent), with d6's high byte as the last frame's LoadSprites left it: by the room's entities
    // before the end of the list (the game's at most 15, the loop's bound past them). None: no
    // entropy (the engine's tests that don't read it).
    void SetControllerEntropy(std::optional<ControllerEntropy> entropy) { controller_entropy = entropy; }
    // The player's status effects (combat/Status.h), run on the state with the damage rules (none, or
    // no state or damage rules: no ailment runs, logged once if one is set): :48's
    // UpdatePlayerStatusEffects after the tiles animate (the poison's hits on walking steps, a death
    // from one through PlayerDeath, the flash of the room's line, which the next tick's start puts
    // back: RestorePalette0, :58; the paralysis' timer; the Healing Boots), the status icon's count
    // and frame at each LoadSprites (and the room loads': their counts cleared, InitPlayerForRoom),
    // and the pad's hold while paralysed or confused (Player::SetStatusInput)
    void SetStatusRules(std::shared_ptr<const combat::StatusRules> rules) { status_rules = std::move(rules); }
    // (CB10) What enemy AI's spawns and teleports run by (combat.yaml's spawn, teleport, contact
    // and sword_effect, the projectiles' palettes): without them, SpawnProjectile and
    // TeleportBesidePlayer are refused (the routine's tick fails, logged) and no step burns
    void SetSpawnRules(std::shared_ptr<const combat::SpawnRules> rules);
    const combat::SpawnRules* GetSpawnRules() const { return spawn_rules.get(); }
    // (CB11) What the Gaia Sword's quake runs by (combat.yaml's quake): without them a quake that
    // would run GaiaEffect doesn't (said once)
    void SetQuakeRules(std::shared_ptr<const combat::QuakeRules> rules) { quake_rules = std::move(rules); }
    // (CB11) GaiaEffect's debris while it shows (RunQuakeEffect's pieces: the VDP's coordinates,
    // the screen's top left at 128, 128), none else; the planes' scroll the shake adds
    const combat::QuakeDebris* GetQuakeDebris() const { return gaia && gaia->debris_shown ? &gaia->debris : nullptr; }
    // (CB12B) and the bosses' ScreenShake (the SHAKE step's frame: its nudge, or 0)
    int GetPlaneShake() const
    {
        if (shake && spawn_rules)
        {
            return spawn_rules->screen_shake.Offset(shake->frame);
        }
        return gaia && gaia->debris_shown ? gaia->debris.GetShake() : 0;
    }
    // (CB12B) A boss's ScreenShake is showing (the SHAKE step)
    bool ShakeRunning() const { return shake.has_value(); }
    // (CB11) GaiaEffect's set piece is running (the QUAKE step)
    bool QuakeRunning() const { return gaia.has_value(); }
    // (CB11) The sprite table entries the last LoadSprites filled from 16 (RunQuakeEffect's search)
    std::size_t GetVdpEntries() const { return vdp_entries; }
    const combat::StatusRules* GetStatusRules() const { return status_rules.get(); }
    // AddStatusEffect of the bit (g_PlayerStatus' STATUS_*) now, between frames: the ring's ward, the
    // sound (returned, the caller's to play), the counters. Without a state or the status rules,
    // nothing (logged). The engine's debug key and item use run it.
    std::optional<uint8_t> InflictStatus(uint8_t bit);
    // The engine's debug key: the next ailment of poison, confusion, paralysis and curse (the first
    // after the lowest one set, none after the curse), each set cleared (ClearPlayerStatus) and the
    // next one added (AddStatusEffect: a ring's ward refuses it, as the game's); a line saying what
    // it did, and the sound
    std::pair<std::string, std::optional<uint8_t>> CycleStatus();
    // Game over's wait has ended: the session does nothing more (its ticks only count)
    bool IsGameOver() const { return game_over; }
    // The engine's debug key: PlayerDeath now, between frames (as a grab drain's, which runs it at
    // :37): the hurt timer and the pending hit cleared, g_PlayerAnimation 1, the death's playback,
    // g_PlayerStatus cleared; its sound returned (the caller plays it). Refused (none, logged)
    // without a room, a state or the damage rules, or while the game is stopped.
    std::optional<uint8_t> Faint();
    // What the last frame's step did (stepped false if it didn't run): its tiles, its sounds (the
    // spell's; trap #0 commands, which the session's events don't carry: play them after the
    // frame's, Hold's frames too) and its colours
    const friday::Frame& GetFridayFrame() const { return friday_frame; }
    // Whether the game's screen is blanked (g_VDPReg10_HIntLine $8A18)
    bool IsScreenBlanked() const { return blanked; }
    // Where the view is centred: the player (Player::GetAnchor, the player in a room), but for an
    // item's Post or a cutscene that wrote their place, which leaves the view (and the sprites drawn)
    // as they were until the room it loads next, as the game scrolls in the game loop and the room's
    // display (InitScrollRegs) alone, not at the VBlanks of the fade out or the effect between
    PixelPosition GetCameraAnchor() const { return camera_hold ? *camera_hold : player.GetAnchor(); }
    // The room as item use sees it (g_CurrentRoom, the player's cell, floor and ground type, the
    // sprites CheckForLifestock scans), its sounds this frame's events, its tile swaps the room's
    items::ItemWorld& GetItemWorld()
    {
        item_world = RoomItemWorld(this);
        return item_world;
    }
    // The post-use pass running, for the debug overlay ("Item049 Post step 3/5 wait"), or ""
    std::string DescribeItemUse() const;
    bool InItemPostUse() const;
    // (Lua API 5) The item_use hook's functions (item, result: item.SUCCESS...), observe-only: the
    // menu calls it as the item's menu part ends
    void DispatchItemUse(uint8_t item, items::UseResult result);
    // The runner of the item passes written in Lua, on this session's script host and world
    items::ItemLuaFactory MakeItemLua();

    // The cutscene actions (the archive's cutscenes/: AssetSource::GetCutscenes; null, none) that the
    // entities' StartLoCutscene and StartHiCutscene start (cutscene::Runner: the cutscene design,
    // §5). The game stops inside UpdateEntities at the entity that started one (Pause::CUTSCENE):
    // its steps run up to their first wait in that frame, each wait a frozen frame (no game code but
    // the VBlank side: Friday's step, the counter, the random numbers, the sound driver), the sprites
    // drawn as the last LoadSprites listed them until a `redraw` lists them again; the steps after
    // its last wait run in the frame it ends in, then the entity's script goes on (its record done)
    // and the entities after it, or after an `abandon` the frame goes on at :38 (the record kept).
    // Its dialogue is the game's (cutscene::ScriptedCutsceneDialogue: the archive's
    // dialogue/cutscene_dialogue.yaml entry run by the talks' script world, in the script textbox,
    // SetDialogue and SetScriptText; a cutscene with a dialogue isn't run without them): the box is
    // the talks' one, held by the session from the cutscene's start to its end and left as the
    // cutscene leaves it (the speaker, the items, the number, the up bit and the Yes/No latch carry
    // over, as the game's RAM does), and its `textbox:` steps run on it.
    // A cutscene the engine can't run whole (a step, a field or a form of a step its world hasn't:
    // the capability check, before anything of it runs) isn't started: the entity's script stops on
    // the record (logged once), as for a command the engine doesn't run. A room it loads (`load_room`)
    // is loaded as LoadRoom_0 loads it, with the engine's load frames (SetLoadFrames), and after
    // the cutscene the frame goes on at :38 in the new room.
    void SetCutscenes(std::shared_ptr<const Landstalker::Cutscenes::CutsceneSet> set);
    bool InCutscene() const { return pause == Pause::CUTSCENE; }
    // The cutscene running, for the debug overlay ("Cutscene022 (CSA_0016) at Do[3]: dialogue, frame
    // 12, for Room601's entity 2"), or ""
    std::string DescribeCutscene() const;
    // The cutscene running (its index), if one is
    std::optional<uint16_t> GetCutsceneId() const;
    // Why cutscene id wouldn't run now (the capability check's reason), or "" if it would
    std::string CutsceneMissing(uint16_t id) const;
    // The same for a talk's (sign's) queued cutscene action and (queued) cutscene.start's: also
    // what a talk's action can't have (TalkRuleMissing)
    std::string TalkCutsceneMissing(uint16_t id, bool sign, bool queued = false) const;
    // That alone, whether the engine runs the rest or not: `self`, the caller's rotation or
    // handover, a respawn, a shop's event; from a sign, an abandon; a room load from a sign or
    // cutscene.start, and in a talk's a load some path from which returns to the talk with no abandon,
    // reads the talker or jumps
    std::string TalkRuleMissing(uint16_t id, bool sign, bool queued) const;
    // A talk's queued cutscene action (_processPendingDialogue, PlayerActions' ACTION step): its
    // run, or none (why: TalkCutsceneMissing's); abandoned is called once it ends in an abandon
    // (queued: cutscene.start's, at the ACTION point)
    ActionScripts::Run TalkCutscene(uint16_t id, bool sign, std::function<void()> abandoned, std::string& why, bool queued = false);
    // Friday's sprite as the last tile load of her animation left VRAM ($FE00: LoadFridayTiles):
    // the graphic (SpriteGfx099), its animation and frame (the sheet's), or none before any load
    struct FridayPose
    {
        uint8_t graphic = 0;
        SpritePose pose;
    };
    const std::optional<FridayPose>& GetFridayPose() const { return friday_pose; }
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
            RELOAD,      // The menu's close: LoadRoom's and InitRoomDisplay's frames, in black
            RESTORE,     // The room's own colours back after an effect, the game still stopped
            ALARM,       // The Life Stock's alarm as a room is entered (Enter), the screen black
            SWORD_GFX,   // The menu's close: LoadMagicSwordGfx's frames
            ITEM_POST_USE, // The menu's close: RunItemPostUse's pass, until it ends
            ACTION,      // An action's frames (PlayerActions::Sequence), until it's over
            DEBUG_MENU,  // The debug menu, until it closes
            // A shop's door event (CheckShopExit or the Wholesaler's stairs before the fade out,
            // CheckShopEnter after the fade in: PlayerActions::RunShopEvent), its sequence's frames
            // within the room change; once over, the change goes on in the same frame
            SHOP,
            // The revive's wait (combat::ReviveWait), until Friday perches; then the rest of the
            // frame the collapse stopped (from :46), in the same tick
            REVIVE,
            // Game over: FadeToBlack, then the Sleep, then IsGameOver
            GAME_OVER_FADE,
            GAME_OVER_SLEEP,
            // A cutscene action's frames (cutscene::Runner), until it returns (RoomCutscenes.cpp)
            CUTSCENE,
            // RestorePalette0 (GameLoop's :58) after a frame that left g_Pal0Active's colour 0 not 0
            // (the poison's flash): the room's line back, and its VBlank (FlushDMACopyQueue), a
            // frame with no game code
            PALETTE0,
            // (CB11) GaiaEffect's VBlank waits (combat::QuakeDebris' frames among them), after
            // _ScreenQuakeAttack; then the rest of the frame (:34 on), in the tick it's over in
            QUAKE,
            // (CB12B) A boss's ScreenShake (its 128 VBlanks, inside an enemy AI's tick): frozen frames
            // but for the planes' nudge, Friday and the music; then the entities after it, in the
            // tick it's over in
            SHAKE,
            // StartGame's FadeFromBlack (StartGame): all 64 colours from 6 levels dark to the room's,
            // a level every FadeToBlack step's frames; no game code runs, Friday does. Then the rest
            // of the frame CSA_0113 ran in (Pause::GAME_START: :38 on, in the next tick)
            START_FADE,
        };
        Kind kind;
        int frames;
        VisualEffect::Id effect = VisualEffect::Id::PAD;
    };
    VisualEffect transition;
    // The frame, but for counting it
    void Tick(const Joypad& pad);
    // The buttons as the frame takes them (the menu's masks), as OnTick and Hold read them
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
    // Enter's: arrival null for the player standing at start; game_start for StartGame's
    void EnterAt(RoomGraphics new_room, const EntityPosition& start, const FloorEvent* arrival, EnterMode mode,
                 const GameStart* game_start = nullptr);
    // The room just loaded sounds the Life Stock's alarm (RoomEntities::LifeStockAlarms, the spawn
    // rules' beeps): its beeps to come, and the music held back for them. False if it doesn't.
    bool StartLifeStockAlarm();
    // A frame of the beeps, or once they're over the music they held back
    void SoundLifeStockAlarm();
    void QueueSoundsOfTick();
    // A sound of an action, a cutscene or a dialogue, queued now (Events::action_sounds): after those
    // the ACTION sequence's frame under way has gathered so far (action_frame, FlushActionSounds)
    void QueueActionSound(uint8_t sound);
    void FlushActionSounds();
    ActionSequence::Frame* action_frame = nullptr;
    // A game frame after ProcessFloorType (GameLoop, gameloop.asm:25-49): the player's controls,
    // Start opening the menu, then ContinueGameFrame
    void RunGameFrame(const Joypad& pad);
    // The rest of it, from ProcessJumpAndFall (:30): the player's jump or fall, then the action
    // button (:31), which may stop the game for an action's frames (ACTION), then
    // ContinueFromMovement
    void ContinueGameFrame();
    // From :32: the player's walk, the sprites' steps, the player's ride and animation, then
    // FinishGameFrame
    void ContinueFromMovement();
    // :33 HandleAttack (SetEnemyDamage): true when GaiaEffect starts (a QUAKE step), the rest of
    // the frame (ContinueAfterAttack) once it's over
    bool RunAttack(SpriteList& bodies);
    // From :34 ProcessDeadEnemies on
    void ContinueAfterAttack();
    // (CB11) GaiaEffect (combat.asm:1039-1065) from HandleAttack (StartQuake: up to its first
    // VBlank wait), then a VBlank wait a tick (StepQuake: false once it has returned)
    void StartQuake();
    bool StepQuake();
    // (CB11) LoadMagicSwordGfx's tiles at $F180 for the equipped sword (none for none: as they were)
    void LoadSwordGfx();
    // :37 UpdateEntities from entity first on, then AfterEntities. A command that stops the game
    // (EB_Item's GainItem) ends the frame there, its sequence run as an ACTION step; once it's
    // over, the entities after it run (resume_entities), then the rest of that frame.
    void RunEntitiesFrom(std::size_t first);
    // (CB10) The behaviours' spawn hooks over this session's room (EntityBehaviours::SpawnHooks)
    void SetSpawnHooks();
    // From :38 on: the sprites' supports and platforms, the player's ride and animation, then
    // FinishGameFrame
    void AfterEntities();
    // A frame of the action's sequence: true while it takes frames
    bool StepAction();
    // The action button's view of the room (PlayerActions::Room), as :31 and the shop events see it
    PlayerActions::Room ActionRoom();
    // At :31, a debug menu asked for: opened (true: the frame stops there) if a talk could start
    bool OpenDebugMenu();
    // A frame of the debug menu: its text printing, or a poll; true while it's open
    bool StepDebugMenu();
    void ApplyDebugMenu(const std::vector<DebugMenu::Effect>& effects);
    // The menu closed on a warp or the flags: the room change (FADE_OUT, LOAD, FADE_IN)
    void StartDebugWarp();
    void DebugLog(const std::string& message);
    // _doorEnter's CheckShopExit (a door, the player facing SE or SW, the room in the Shops list:
    // RunShopSteal carrying, else RunShopFarewell) or HandleFloorStairs' RunShopFarewell (the
    // Wholesaler's stairs), as change starts, before its room is resolved (by g_OriginalRoom as it
    // was): true if a sequence started, the SHOP step to run before the fade out
    bool StartShopExit();
    // _doorEnter's CheckShopEnter after the fade in (a door, the player facing NE or NW, the new
    // room in the Shops list: RunShopWelcome): true if it started a SHOP step
    bool StartShopEnter();
    // The rest of a game frame, once the player and the sprites have moved: the entities' poses
    // (UpdateFrames), the frame's sounds (the scripts', then hook_sounds, the frame hook's, and
    // damage_sounds, :42's), the player's collapse (:45, RunCollapse), then unless that stopped the
    // frame, FinishFromSprites. pose: the player's before :43 (Player::Animate).
    void FinishGameFrame(const SpritePose& pose, const std::vector<uint8_t>& hook_sounds, const std::vector<uint8_t>& damage_sounds);
    // From :46: the sprites listed (LoadSprites), the room's tiles animate (UpdateAnimTiles,
    // GameLoop) and its colours
    void FinishFromSprites();
    // :45 LoadPlayerSpecialAnimation (combat/Faint.h, SetFaintRules): false if the frame stops there
    // (the revive's wait, the rescue's fades, game over). pose: the player's before :43, shown
    // again where :45 clears AC_FRAME_DIRTY (the stall, whose :43 ran unfrozen) and writes none.
    bool RunCollapse(const SpritePose& pose);
    void StartRevive();
    void FinishRevive();
    void StartRescue();
    // The rescue's writes before LoadRoom_0, and after it (Friday, the lock)
    void PrepareRescueLoad();
    void FinishRescueLoad();
    void StartGameOver();
    // The faint's hooks (API 8): player_death as the collapse starts, faint_end at its end's branch,
    // revive as the revive ends, game_over as its wait ends; observe only
    enum class DeathCause : int64_t
    {
        HIT = 0,    // ProcessPlayerDamage (:42)
        SCRIPT = 1, // anything else that set g_PlayerAnimation to 1 (Lua's player.faint)
        DEBUG = 2,  // the engine's debug key (Faint)
        POISON = 3, // :48's poison hit (UpdatePlayerStatusEffects' beq.w PlayerDeath)
    };
    // The player's pending hit is the state's (GameState::Transient::Combat::pending_hit, the
    // game's RAM, which only its takers clear: a load, and ProcessPlayerDamage, PlayerDeath and
    // cutscenes when they come). The collision routines queue it into the player's copy
    // (Player::GetPendingHit) through the frame: LoadPendingHit takes the state's into it as a tick
    // starts (as it is, if the state's is still the copy's), StorePendingHit writes it back as every
    // tick ends (a damage floor's hit queued at :24 outlives a menu or a room change that stops the
    // frame there). Without a state the copy is all there is.
    void LoadPendingHit();
    void StorePendingHit();
    // Combat's player flags into the player (Player::SetCombatGates, SetCombatFlags): the hurt
    // timer's gates, the boots worn, IF_HURT, IF_NO_ROTATE and IF_NO_DRAW, as the state has them; and
    // their appearance (Player::SetLook: GameState::Transient::look)
    void SyncPlayerCombat();
    // What UpdatePlayerSprite left (Player::Animate, Arrive) back into the state: AnimCtrl's mark, and
    // IF_NO_DRAW, which a form's hurt flicker flips there
    void StorePlayerSprite();
    // :42, ProcessPlayerDamage (see SetPlayerDamage): its sounds into sounds, the recoil or the death
    // playback started
    void ProcessPlayerDamage(std::vector<uint8_t>& sounds);
    // What the game does to the state as it loads a room (GAME: GameRules::OnRoomLoad; DEBUG: its
    // GameRules::ClearRoomScratch; DEBUG_RELOAD: nothing), then the room's map as it loads
    // (LoadRoomParams): the tile swaps its flags apply (see ApplyRoomLoadTileSwaps), the map before
    // them kept for the menu's reload. Then, as GAME and DEBUG (LoadRoom_0), the player's appearance in
    // it (GameRules::InitPlayerForRoomLook): true if it loaded their palette
    // (Events::player_palette_changed is the caller's to set). Before the player is put in it, which
    // takes the map.
    bool LoadRoomMap(RoomGraphics& new_room, EnterMode mode);
    // The room's map reloaded as the menu closes (LoadRoom: GetTilemap, CheckRoomGfxFlags): the
    // scripts' tile swaps undone, those of the flags as they are now applied. Its colours first
    // (SetRoomPal): a Lantern used in the menu lights the room as it closes.
    void ReloadRoomMap();
    // SetRoomPal: the colours the room loads, a lit room's (RoomGraphics::lit_palette) if its Lantern's
    // flag is set, or its own (loaded_palette)
    void ApplyRoomLighting(RoomGraphics& r) const;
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
    // What the scripts (their commands and Lua) reach besides the room (EntityBehaviours::
    // SetSession): the player's controller playback and the player among it
    EntityBehaviours::Session LuaSession();
    // The room's name for messages ("Room 148" if it has none)
    std::string RoomName() const;
    // List the sprites to show (see GetSprites)
    void ListSprites();
    // The game's LoadSprites: the player's frame loaded if it is marked (AC_FRAME_DIRTY, which goes),
    // the sprites listed (ListSprites), the status icon's step. Every place the game runs it.
    void LoadSprites();
    // InitRoomSpriteGfx's load of the player's frame, marked or not (a room load, the menu's close)
    void LoadPlayerTiles();
    // InitRoomSpriteGfx's IF_NO_ROTATE for the sprites it loaded, the player's too
    // (RoomEntities::StopCompressedRotating): after a room's load and the menu's close
    void StopCompressedRotating();
    // ori.b #(1<<AC_FRAME_DIRTY),(Player_AnimCtrl)
    void MarkPlayerFrame();
    // :48 UpdatePlayerStatusEffects (see SetStatusRules) on the state: a death from it through
    // PlayerDeath; whether the room's line flashed (the caller fills it, after the lava's writes)
    bool RunStatusEffects();
    // LoadStatusGfx as BuildVdpSpriteEntry runs it for the player (built: their entry built,
    // InitRoomSpriteGfx's always, LoadSprites' when they are listed: ListSprites' player_listed),
    // then the player's ShownSprite::status_icon as it shows
    void StepStatusIcon(bool built);
    void ShowStatusIcon();
    // InitPlayerForRoom's clears of the icon's and the poison's counts (LoadRoom_0)
    void ClearStatusCounts();
    // The Goddess Statue the player reached (Player::ReachedStatue) heals them if their health is
    // below the maximum (HandleGoddessStatue, floortypes.asm:513-528): the game stops for its effect
    // (DoVisualEffect, then FlushDMACopyQueue: a frame), the room's colours back (another), then the
    // health and the sound, and the rest of the frame (STATUE). Whether it did.
    bool StartStatueHeal();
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
    PlayerActions actions;
    // The entity to run on from once the ACTION step's sequence is over, if a command stopped
    // UpdateEntities (RunEntitiesFrom); none, the sequence was the action button's (:31)
    std::optional<std::size_t> resume_entities;
    ActionTextHost* text_host = nullptr;
    std::shared_ptr<const DebugMenuData> debug_menu_data;
    bool debug_menu_requested = false;
    std::optional<DebugMenu> debug_menu;
    bool debug_printing = false;
    // The menu's warp (MAP) or reload (FLAG), the room change to come as it closes
    std::optional<FloorEvent> debug_warp;
    MusicClock* music_clock = nullptr;
    Joypad live_pad; // The joypad this tick, as the frame takes it (ReadButtons)
    Joypad raw_pad;  // The joypad as OnTick or Hold got it, before the menu's close masks it (the texts', the entropy's)
    std::optional<ControllerEntropy> controller_entropy; // SetControllerEntropy
    PlaybackGuard guard; // See SetPlaybackGuard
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
    PaletteLine loaded_palette; // and its own colours, unlit (ApplyRoomLighting)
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
        ACTION,
        DEBUG_MENU, // The debug menu, and its warp's or flags' room change (the rest of the frame: :32)
        REVIVE,     // The revive's wait (the rest of the frame: :46, in the tick it ends)
        RESCUE,     // The Massan rescue's fades and load (the rest of the frame: :46)
        GAME_OVER,  // Game over's fade and wait (no rest of the frame)
        CUTSCENE,   // A cutscene action inside UpdateEntities (the rest of the frame: :37's entities, or :38)
        QUAKE,      // (CB11) GaiaEffect, from HandleAttack (the rest of the frame: :34)
        SHAKE,      // (CB12B) A boss's ScreenShake (the rest of the frame: :37's entities after it)
        GAME_START, // StartGame's fade (the rest of the frame CSA_0113 ran in: :38, in the next tick)
    };
    Pause pause = Pause::NONE;
    // The room change, the menu or the statue's effect is over, but the rest of the frame that
    // started it still has to run (ROOM_CHANGE, MENU, STATUE), or nothing (NONE)
    Pause resume = Pause::NONE;
    // CloseMenu was called: the menu's step ends with this tick
    bool menu_closed = false;
    // The buttons ignored until they're let go (see CloseMenu)
    Joypad masked;
    int darkness = 0;
    bool whole_palette_fade = false; // See IsWholePaletteFade
    // The fade's level now (GetDarkness), and whether it is of all 64 colours (FadeToBlack's,
    // FadeFromBlack's and the white fades') or the room fades' 58 (FadeOutToDarkness')
    void SetDarkness(int level, bool whole = false)
    {
        darkness = level;
        whole_palette_fade = whole;
    }
    int load_frames = LOAD_FRAMES;
    // The Life Stock's beeps still to sound in the load (or alarm) step, their sound, and the music
    // it holds back until they have
    int load_beeps = 0;
    uint8_t load_beep_sound = 0;
    std::optional<uint8_t> load_music;
    uint16_t frame_counter = 0;
    GameRandom random;
    // Item use: the program, the world it sees, and the post-use pass running. (GetItemWorld makes
    // the world anew on each call: what it keeps between frames is the session's, the post_ members.)
    class RoomItemWorld : public items::ItemWorld, public items::ItemRoomLoads
    {
    public:
        explicit RoomItemWorld(RoomSession* session) : session(session) {}
        uint16_t GetRoom() const override;
        int64_t GetPlayer(Landstalker::ItemUse::PlayerField field) const override;
        bool LifeStockNearby(uint8_t item, int slots) const override;
        // (Only a Pre has the Lantern's test, so the room is the one we're in, never post_room's)
        std::optional<uint16_t> LanternFlag() const override
        {
            return session->room ? session->room->info.lantern_flag : std::nullopt;
        }
        void PlaySound(uint8_t sound) override;
        bool TileSwap(uint8_t trigger) override;
        bool Inflict(uint8_t bit, std::optional<uint8_t>& sound) override;
        bool AnyHostileEnemies() const override;
        bool LockedDoorUnlockable() const override;
        void UnlockDoorSprite() override;
        void UnlockDoorTileSwap(uint8_t id) override;
        void RefreshPlayerGround() override;
        // The session's cutscene dialogue (DialogueSeam: the cutscene runner's seam, in the script
        // textbox)
        cutscene::CutsceneDialogue* CutsceneDialogue() override;
        // The Einstein Whistle's room loads
        items::ItemRoomLoads* RoomLoads() override { return this; }
        uint32_t PlayerPosition() const override;
        void SetRoom(uint16_t room) override;
        void SetPlayerCell(uint8_t x, uint8_t y) override;
        void SetPlayerPosition(uint32_t position) override;
        void SetPlayerNoDraw(bool on) override;
        int FadeOut() override;
        int LoadRoom() override;
        void CheckBell() override;
        void RestartBgm() override;

    private:
        // The player's X, Y and sub-positions written, the view held where it is
        void MovePlayer(const EntityPosition& place);
        RoomSession* session;
    };
    std::shared_ptr<const items::ItemUseProgram> item_use;
    RoomItemWorld item_world{this}; // (its session set again on each use: a session may move)
    std::unique_ptr<items::ItemPass> post_pass;
    bool post_done = false;
    // Run a frame of the post-use pass (ITEM_POST_USE)
    void RunItemPostUse();
    // A Post's room loads (RoomItemWorld): g_CurrentRoom as it wrote it, until the load (none: the
    // room we're in); its fades' darkness and blanking, by the ITEM_POST_USE step's frames
    struct ScreenShade
    {
        int from = 0, dir = 0, steps = 0, step_frames = 1, start = 0;
        int blank_at = -1;   // FadeOutToDarkness blanks the screen after this frame
        int unblank_at = -1; // FadeInFromDarkness unblanks it as this frame starts
        int Shade(int frame) const;
    };
    std::optional<uint16_t> post_room;
    ScreenShade post_screen;
    // Whether the pass under way left the player hidden (IF_NO_DRAW): a fault shows them again
    bool post_hidden = false;
    // The view held (GetCameraAnchor) where it is, before a Post or a cutscene writes the player's
    // place: until a room loads, or the pass or the cutscene is over
    std::optional<PixelPosition> camera_hold;
    void HoldView();
    // CheckBell (floortypes.asm:549): the Bell's chime as a room change ends, with a Life Stock in the
    // room (items::CheckBell), this frame's sound; without the item use's rules, none
    void CheckBell();
    // A room change's fade in is over: CheckBell at the next frame's start
    bool bell_due = false;
    // All of it gone (the pass over, dropped, or its load failed)
    void ResetPostLoads();
    // The frame's darkness and blanking, and a load's Life Stock beeps
    void PostUseColours();
    // LookupWarpDestination at the player's cell, then LoadRoom_0 of current_room (the warp's room,
    // written to it, where there is one) with mode 0: the frames the screen stays black, or none if
    // the room couldn't load (Load cleared the session)
    std::optional<int> LoadRoomOrWarp(uint16_t& current_room);
    // The post-use pass cut off from outside the game (a room entered, left): its dialogue dropped
    // (its hold on the printer let go) and the printer's box with it (Abort), as DropCutscene's
    void DropItemPostUse();
    // Friday's: the rules, the last frame's step, the screen blanked (and blanked from the next
    // frame: FadeOutToDarkness writes it after its last wait), and the menu's window over it (from
    // its first frame to its close)
    const FridayRules* friday_rules = nullptr;
    // SetPlayerDamage's, and SetPlayerDamageOff's
    std::shared_ptr<const combat::PlayerDamageRules> damage_rules;
    std::shared_ptr<const EquipmentRules> equipment_rules;
    bool player_damage_off = false;
    // A paralysis roll read past ParalysisClearChance's words, and a death whose collapse isn't
    // run: said once a session
    bool logged_paralysis_past = false;
    bool logged_collapse = false;
    // The faint (SetFaintRules), the revive's wait, game over's end, the death's cause for the
    // player_death hook, the hooks to dispatch at the frame's end, and what's been said once
    std::shared_ptr<const combat::FaintRules> faint_rules;
    std::shared_ptr<const combat::EnemyDamageRules> enemy_rules;
    bool logged_release = false;
    std::optional<combat::ReviveWait> revive;
    bool game_over = false;
    DeathCause death_cause = DeathCause::SCRIPT;
    bool collapse_started = false;
    bool logged_duel = false;
    bool logged_duel_crash = false; // (CB13) An abandon from the collapse's cutscene (the game's crash)
    bool logged_rescue = false;
    bool logged_heal = false;
    // The status effects (SetStatusRules); the player's entry built by the last ListSprites (listed
    // by the game) and drawn (not hidden); the ailments without rules, said once. (The room's line
    // the flash wrote is put back by the PALETTE0 step, RestorePalette0's VBlank.)
    std::shared_ptr<const combat::StatusRules> status_rules;
    std::shared_ptr<const combat::SpawnRules> spawn_rules; // (CB10)
    // (CB11) The quake (SetQuakeRules), GaiaEffect's place in its code and what it keeps (the
    // sword it saved, the debris); the sprite table entries the last LoadSprites filled from 16
    // (each listed, shown sprite's pieces, the status icon's, an overlay's two) and the sprites it
    // projected into the game's window (ScreenX:ScreenY not 0), by body
    std::shared_ptr<const combat::QuakeRules> quake_rules;
    struct GaiaRun
    {
        enum class Phase : uint8_t
        {
            TILES,      // LoadMagicSwordGfx's graphics and second flush (the quake's sword)
            START,      // UpdateEquipPal, the rumble, RunQuakeEffect's search and first pass
            LOOP,       // CheckQuakeDone after a wait, the next pass
            RESTORE,    // The sword back, LoadMagicSwordGfx's first flush
            RESTORE_TILES, // Its graphics and second flush, with a sword
            PALETTE,    // UpdateEquipPal, CopyBasePaletteToActivePalette, FlushDMACopyQueue
            DONE,       // Returned: the rest of the frame
        };
        Phase phase = Phase::TILES;
        std::optional<uint16_t> saved_sword;
        combat::QuakeDebris debris;
        bool debris_shown = false;
    };
    std::optional<GaiaRun> gaia;
    // (CB12B) The bosses' ScreenShake (EntityBehaviours::TakeScreenShake): its frames and the one
    // showing; and the VBlanks whose g_RNG step the AI's tick took already (EndFrame skips them)
    struct ShakeRun
    {
        uint32_t frames = 0;
        uint32_t frame = 0;
    };
    std::optional<ShakeRun> shake;
    uint32_t shake_prepaid = 0;
    // The run's tile swaps StartShake showed (on the shake's first frame): the rest of the frame
    // (AfterEntities, after the shake) shows only those after them
    std::size_t shake_swaps_shown = 0;
    void StartShake(uint32_t frames, std::size_t next);
    std::size_t vdp_entries = 0;
    std::vector<bool> on_screen;
    // (CB10) The spawns of the frame's run, each slot's room lists as they were before (none:
    // appended), for a failed AI call's undo (SetSpawnHooks)
    std::vector<std::pair<std::size_t, std::optional<RoomEntities::Slot>>> spawn_undo;
    bool player_listed = false;
    bool player_drawn = false;
    // What the player's tiles hold: the frame LoadSprites last loaded, which shows until it loads
    // another (_frameLoadSprite), by the sheet that has it (ResolveGlobalPose). Kept for a form, whose frames UpdateSpriteFrame marks one by one (one
    // marked while the flicker hides them is never loaded: _offScreen clears the mark); with their own
    // animator, the pose as it is
    uint8_t player_tiles_graphic = 0;
    SpritePose player_tiles;
    // The entities the last ListSprites projected (ProjectAllSprites' d6, to the list's end), which
    // the next controller read adds into g_RNG (ControllerEntropy::High); none until the room's first
    std::optional<std::size_t> projected;
    bool logged_status = false;
    friday::Frame friday_frame;
    // Her next step's CRAM writes to line 0 (LookAheadFriday): entry and colour
    std::vector<std::pair<std::size_t, uint16_t>> friday_next_cram;
    bool blanked = false;
    bool blank_after_frame = false;
    bool window = false;
    std::optional<FridayPose> friday_pose; // GetFridayPose

    // The cutscenes (RoomCutscenes.cpp): the set, the runner, its world and its dialogue, and the
    // running one's state (Cutscene)
    class CutsceneWorld;
    struct Cutscene;
    // (xf stage 3, RoomCutscenes.cpp) SwapSpriteAppearance on entities a and b of the room, a
    // cutscene's swap_appearance and Lua's: RoomEntities::SwapAppearance, with what goes with it here
    // (the running cutscene's frame marks, the scripts' marks, poses and types), the view told
    void SwapAppearance(std::size_t a, std::size_t b);
    class CutsceneBox;
    // (Their types are RoomCutscenes.cpp's alone)
    struct CutsceneDelete
    {
        void operator()(CutsceneWorld* p) const;
        void operator()(Cutscene* p) const;
        void operator()(CutsceneBox* p) const;
        void operator()(cutscene::Runner* p) const;
    };
    std::shared_ptr<const Landstalker::Cutscenes::CutsceneSet> cutscene_set;
    std::unique_ptr<CutsceneWorld, CutsceneDelete> cutscene_world;
    // The cutscene dialogue at the runner's seam (RoomDialogue.cpp): made with the dialogue scripts'
    // world, not the runner, so that item post-use has it too; it outlives the runner
    std::unique_ptr<CutsceneBox, CutsceneDelete> cutscene_box;
    std::unique_ptr<cutscene::Runner, CutsceneDelete> cutscene_runner;
    std::unique_ptr<Cutscene, CutsceneDelete> cutscene;
    // Made on first need (the runner holds the set, the world and the dialogue)
    void MakeCutsceneRunner();
    // (API 12) The cutscene hooks (cutscene, cutscene_end) and cutscene.running; cutscene.start's
    // requests run at the ACTION point
    void CutsceneStarted(uint16_t id, int64_t caller);
    void CutsceneEnded(uint16_t id, bool abandoned);
    void StartQueuedCutscenes();

    // The dialogue scripts (RoomDialogue.cpp): the actions' ActionScripts, and a run dropped (a room
    // entered from outside the game)
    class DialogueScripts;
    struct DialogueDelete
    {
        void operator()(DialogueScripts* p) const;
    };
    std::unique_ptr<DialogueScripts, DialogueDelete> dialogue_scripts;
    // (RoomDialogue.cpp) The dialogue scripts made if there are none yet (SetDialogue's, SetScriptText's)
    DialogueScripts& EnsureDialogueScripts();
    // The cutscene dialogue at the seam (made on first need: CutsceneBox)
    cutscene::CutsceneDialogue& DialogueSeam();
    // The script textbox (SetScriptText's), or none
    dialogue::ScriptText* ScriptTextbox() const;
    // A cutscene's hold on the script textbox, from its start to its end (the session steps the box
    // in its frozen frames: the dialogues', and the `textbox:` steps' between them)
    void HoldTextbox(bool hold);
    // The cutscene dialogue under way dropped (a cutscene cut off from outside the game): its hold let
    // go; true if one was
    bool DropCutsceneDialogue();
    // The cutscene dialogue under way (its id), for the overlay
    std::optional<uint16_t> CutsceneDialogueId() const;
    // The archive's cutscene dialogues (dialogue/cutscene_dialogue.yaml's table), if the session has them
    std::optional<std::size_t> CutsceneDialogueCount() const;
    // Where the cutscene dialogue's strings go: a talk-queued cutscene's into the talk's frame (its
    // order with the talk's own), none: the tick's events
    void RouteCutsceneTexts(ActionSequence::Frame* frame);
    // A script's palette flash while it shows (CurePaletteEffect's, SpellBook's): its runs, and how
    // many of their steps are done (GetPlayerPaletteFx)
    struct PaletteFlash
    {
        std::vector<PaletteRun> runs;
        int steps = 0;
        bool OnPlayer() const; // On line 2
    };
    std::optional<PaletteFlash> palette_flash;
    std::optional<dialogue::ScreenWave> screen_wave; // See GetScreenWave
    // (CB11) A cutscene's sword_effect_tiles colours in line 2's 13-14 (GetPlayerPaletteFx), and
    // whether CRAM alone holds them (the palette's next DMA puts them back) or g_Pal2Base too
    // (UpdateEquipPal does); none after a room's load
    std::optional<std::array<uint16_t, 2>> sword_colours;
    bool sword_colours_cram = false;
    ActionScripts* Scripts();
    // The running scripts dropped, with their flash and wave; whether the player's colours, which the
    // flash had, are to be put back (Events::player_palette_changed, the caller's to set)
    bool DropScripts();
    // PrintText ($59): the behaviours' host (BindPrintText, at each entity pass); UpdateEntities
    // stopped inside it (StartPrintText: the ACTION step's frames, resume_text set), and the
    // entity's tick past its record once they're over (ResumeAfterText)
    void BindPrintText();
    void StartPrintText();
    void ResumeAfterText();
    bool resume_text = false;
    // The behaviours' CutsceneHost: the capability check, and what a cutscene does to a lock
    void BindCutscenes();
    // UpdateEntities stopped at entity index for a cutscene (EntityBehaviours::GetSuspended): it
    // starts, and its steps run up to their first wait
    void StartCutscene(std::size_t index);
    // Its next frame begins, whoever steps it (StepCutscene, a talk's run): the CheckBell due in it, if any
    void NextCutsceneFrame();
    // A frame of it (CUTSCENE)
    void StepCutscene();
    // What the runner said: a frame waited (true), or its end (the rest of the frame then runs)
    bool OnCutsceneStatus(int status);
    void EndCutscene();
    // (CB13) The dojo's actions from the player's collapse (:45 LoadPlayerSpecialAnimation:
    // CSA_0032 by bsr at the collapse's last pose, CSA_0033 by bra at its end): no caller, `self`
    // the stale a5 (the sprite list's end MoveSpritesWithPlatforms stopped at). True if the frame
    // goes on (it returned, or didn't run: refused, logged once), false while it holds frames: at its
    // end, the rest of the frame from :46 (FinishFromSprites)
    bool StartCollapseCutscene(uint16_t id);
    // A room entered or left from outside the game while one runs: it's gone, and so is its box (the
    // script textbox aborted: nothing of it shows or prints in the next room)
    void DropCutscene();
    // The running cutscene's state made (the script textbox held for it), and dropped (its hold let
    // go; cut: cut off, its dialogue under way dropped with it, logged)
    void NewCutscene();
    void ClearCutscene(bool cut);
    // A talk's cutscene (or cutscene.start's) is the one running: it runs in the ACTION sequence,
    // whose op goes on through its room load (Load)
    bool TalkCutsceneRunning() const;
    // After a step's frame: the colours of the cutscene's fades
    void CutsceneColours();
    // UpdateEntities' stop at entity stopped (Run's or Resume's): a cutscene, an action's sequence,
    // or on with the next entity
    void OnEntitiesStopped(std::size_t stopped);
    // Friday's tiles as the frame's step loaded them (friday_frame: GetFridayPose)
    void TakeFridayPose();
    // Friday's CRAM writes as the frame's step made them (friday_frame: the spell's flashes), to the
    // room's line as the screen shows it (GetPalette)
    void ApplyFridayCram();
    // Those her next step will make, on a copy of her state, gated by the screen as this frame left
    // it (friday_next_cram: GetShownPalette)
    void LookAheadFriday();
};

#endif // _ROOM_SESSION_H_
