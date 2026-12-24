#define SDL_MAIN_USE_CALLBACKS 1  /* use the callbacks instead of main() */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <vector>
#include <string>
#include <fstream>
#include <cstdint>
#include <iterator>
#include <iostream>
#include <filesystem>
#include <algorithm>
#include <array>
#include <optional>
#include <format>
#include <map>
#include <mutex>
#include <set>

#include "Graphics.h"
#include "Audio.h"
#include "Timer.h"
#include "VarWidthFont.h"
#include "Keyboard.h"
#include "Palette.h"
#include "TextBox.h"
#include "FpsBox.h"
#include "Hud.h"
#include "InventoryMenu.h"
#include "AssetSource.h"
#include "DialogueBox.h"
#include "RomProvider.h"
#include "DefaultAssets.h"
#include "GameText.h"
#include "NewGame.h"
#include "EntityPlacement.h"
#include "Player.h"
#include "RoomEntities.h"
#include "RoomSession.h"
#include "RoomMusic.h"
#include "RoomView.h"
#include "ScriptResources.h"
#include "TileSwaps.h"
#include "StateMenu.h"
#include "VirtualPad.h"
#include "state/GameRules.h"
#include "state/StateDebug.h"
#include "state/StateDump.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

std::shared_ptr<Graphics> graphics;
std::unique_ptr<Audio> audio;
std::unique_ptr<DefaultAssets> default_assets;
std::vector<std::shared_ptr<IDrawable>> drawables;
std::shared_ptr<TextBox> fps;
std::shared_ptr<Hud> hud;
std::shared_ptr<InventoryMenu> inventory;
#ifdef __EMSCRIPTEN__
// The touch controls' Start button says what it does: open the menu, or go on with the text
EM_JS(void, js_set_start_label, (const char* label),
{
    const button = document.querySelector('button[data-buttons="128"]');
    if (button) button.setAttribute("aria-label", UTF8ToString(label));
});
#endif
// The player's progress (GameState): one for each assets source loaded (Init), shared with the
// player's session (which changes it as rooms load) and the HUD (which shows it). Null if the
// assets can't give one: no HUD, no menu, every flag clear.
std::shared_ptr<GameState> game_state;
FlagNames flag_names; // The flags' names, for the debug keys' logs
// The flag the debug keys 6, 7 and 8 have chosen, of those the room shown reads (StateDebug::
// FlagsRoomReads), and the room it was chosen in
std::optional<uint16_t> debug_flag;
uint16_t debug_flag_room = 0;
std::shared_ptr<DialogueBox> dialogue;
std::shared_ptr<const AssetSource> game_assets;
std::shared_ptr<RoomView> room_view;
uint16_t current_room = 0;

// The player's sprite, drawn in each room shown
struct PlayerGraphics
{
    std::shared_ptr<const SpriteSheet> sheet;
    std::array<uint16_t, 16> palette{};
};
// The player walking about the room shown, and from room to room, with the room's entities, whose
// graphics the room view has
struct PlayerState
{
    PlayerGraphics graphics;
    RoomSession session;
    // The sprites (by sheet key) a frame of which the sheet lacks has been logged: only the first is
    std::set<int> frames_substituted;
};
std::optional<PlayerState> player;
constexpr uint8_t PLAYER_SPRITE = 0; // Nigel

// The room shown first: Verla Mine, B1F. The game state is a new game's, but for where the player
// is: this room, not the start of the game's (NewGameRules), as this prototype shows it first.
constexpr uint16_t DEMO_ROOM = 240;
std::unique_ptr<RomProvider> rom_provider;
// The player's ceiling over the limits a mod's lua.yaml asks for (the settings file and the command
// line: ReadLuaCeiling, docs/lua_api.md)
script::Ceiling lua_ceiling;

// Demo dialogue, using string and character ids from the US ROM
constexpr uint16_t CHR_FRIDAY = 1001;     // Special character
constexpr uint16_t CHR_SHOP_OWNER = 5;    // "Owner"
constexpr uint16_t ITEM_EKEEKE = 0;

static void QueueDemoScript(DialogueBox& box, const AssetSource& assets)
{
    if (!assets.IsEnglish())
    {
        // The string ids are the US release's, so show text written for the engine instead: English,
        // printed with this release's glyphs where it has them, around names from its text
        using Control = TextChar::Control;
        GameText text{TextChar::Ctrl(Control::INSERT_SPEAKER_NAME)};
        for (const auto& part : {TextFromUtf8("This is the engine's own text, in English, with the " + assets.GetDescription() +
            " loaded. Its name for item 0 is "), GameText{TextChar::Ctrl(Control::INSERT_ITEM_NAME)}, TextFromUtf8(".")})
        {
            text.insert(text.end(), part.begin(), part.end());
        }
        text.push_back(TextChar::Ctrl(Control::CONTINUE_PROMPT));
        box.SwitchSpeaker(CHR_FRIDAY);
        box.SetTextItem(1, ITEM_EKEEKE);
        box.DisplayText(std::move(text));
        box.CloseTextbox();
        return;
    }
    box.SwitchSpeaker(CHR_FRIDAY);
    box.DisplayText(1530);   // Fills the box, then waits at the blinking arrow
    box.DisplayText(1531);   // Carries on below, scrolling the box up
    box.DisplayText(1332);   // Has a pause that A/B/C skips
    box.SwitchSpeaker(CHR_SHOP_OWNER);
    box.SetTextItem(1, ITEM_EKEEKE);
    box.SetNumber(20);
    box.DisplayText(80);     // Item name and number
    box.DisplayText(82);
    box.CloseTextbox();
}

// The player's sprite and palette (in the colours of the state's sword and armour, if it has one),
// or nothing (logged) if they can't be read: rooms still show
static std::optional<PlayerGraphics> LoadPlayer(const AssetSource& assets, const GameState* state)
{
    try
    {
        auto sheet = assets.GetSprite(PLAYER_SPRITE);
        const auto [sword, armour] = state ? PlayerPaletteItems(*state) : std::pair<uint16_t, uint16_t>{0, 0};
        const auto palette = assets.GetPlayerPalette(sword, armour);
        // Something to stand: any frame the game would show missing has a stand-in (see ChooseSheetFrame)
        if (!ChooseSheetFrame(sheet, SpritePose{}))
        {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "No player to show: the player's sprite has no frame to stand in");
            return std::nullopt;
        }
        return PlayerGraphics{std::make_shared<const SpriteSheet>(std::move(sheet)), palette};
    }
    catch (const std::exception& e)
    {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "No player to show: %s", e.what());
        return std::nullopt;
    }
}

// The sprite sheets the rooms' entities are drawn with, by sprite id (the room view's keys for
// them), each read from the assets the first time a room needs it, and kept. One that can't be read
// is logged, once, and its entities aren't shown.
static RoomEntities::SheetLookup MakeSpriteSheetLookup(std::shared_ptr<const AssetSource> source,
    std::shared_ptr<const SpriteSheet> player_sheet)
{
    auto sheets = std::make_shared<std::map<uint8_t, std::shared_ptr<const SpriteSheet>>>();
    (*sheets)[PLAYER_SPRITE] = std::move(player_sheet);
    return [source = std::move(source), sheets](uint8_t id) -> std::shared_ptr<const SpriteSheet>
    {
        const auto found = sheets->find(id);
        if (found != sheets->end())
        {
            return found->second;
        }
        std::shared_ptr<const SpriteSheet> sheet;
        try
        {
            sheet = std::make_shared<const SpriteSheet>(source->GetSprite(id));
        }
        catch (const std::exception& e)
        {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Sprite %u can't be shown: %s", id, e.what());
        }
        (*sheets)[id] = sheet;
        return sheet;
    };
}

// What the rooms' entities spawn from (see RoomEntities), or nothing (logged) if the assets haven't
// got it: the rooms show without them. status_bar: AssetSource::GetStatusBarPalette's.
static RoomEntities::Data LoadEntityData(const std::shared_ptr<const AssetSource>& assets,
    std::shared_ptr<const SpriteSheet> player_sheet, const std::array<uint16_t, 16>& status_bar)
{
    RoomEntities::Data data;
    if (!assets->GetEntitiesError().empty())
    {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "No entities to show: %s", assets->GetEntitiesError().c_str());
        return data;
    }
    // Kept by the assets, which these keep
    // An entity's script is part of what it is: without the scripts, no entities either
    data.behaviours = assets->GetBehaviours();
    if (!data.behaviours)
    {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "No entities to show: %s", assets->GetBehavioursError().c_str());
        return data;
    }
    data.types = std::shared_ptr<const EntityTypes>(assets, &assets->GetEntityTypes());
    data.rules = std::shared_ptr<const EntitySpawnRules>(assets, &assets->GetEntitySpawnRules());
    data.status_bar = status_bar;
    data.sheets = MakeSpriteSheetLookup(assets, std::move(player_sheet));
    data.log = [](const std::string& message) { SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s", message.c_str()); };
    // The room actions (rooms/room_actions.yaml), which the rooms' loads run (Init has refused an
    // archive whose actions can't be read: this throws for one, saying why)
    data.room_actions = GameRoomActions(assets);
    // The archive's Lua, its limits under the player's ceiling: without it the rest runs, and only
    // a Lua condition faults
    data.scripts = CeiledScripts(assets->GetScripts(), lua_ceiling);
    if (!data.scripts)
    {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", assets->GetScriptsError().c_str());
    }
    // What they reach besides the game: the archive's files, the mod's storage area
    data.script_resources = MakeScriptResources(assets);
    return data;
}

// Give the view the sprite sheets and palettes of the room the session has just entered or loaded,
// and forget those it no longer needs. Throws if a palette can't be made.
static void SetRoomSprites(RoomView& view, const RoomSession& session)
{
    std::set<int> sheets{PLAYER_SPRITE};
    for (const RoomEntities::Entity& entity : session.GetEntities().GetEntities())
    {
        if (entity.drawable)
        {
            view.SetSpriteSheet(entity.sprite, entity.sheet);
            sheets.insert(entity.sprite);
        }
    }
    view.KeepSpriteSheets(sheets);
    std::set<int> palettes;
    const auto& own = session.GetEntities().GetPalettes();
    for (std::size_t key = 0; key < own.size(); ++key)
    {
        view.SetSpritePalette(static_cast<int>(key), own[key].colours, own[key].undarkened);
        palettes.insert(static_cast<int>(key));
    }
    view.KeepSpritePalettes(palettes);
}

// Draw the player and the room's entities as the session lists them, in the frames the game would
// show, and keep the camera on the player: as in the game, it follows their feet exactly, with no
// lag. (The game keeps them 8 pixels above the middle of its 224 lines, at (160, 104); here they're
// in the middle of the window, which has the HUD over its top and the dialogue over its bottom.)
// Cheap: the view makes each frame once.
static void ShowSprites(RoomView& view, PlayerState& state)
{
    const RoomSession& session = state.session;
    const Player& walker = session.GetPlayer();
    if (!walker.IsInRoom())
    {
        return;
    }
    const auto& entities = session.GetEntities().GetEntities();
    std::vector<RoomView::SpriteDraw> shown;
    for (const RoomSession::ShownSprite& sprite : session.GetSprites())
    {
        const int key = sprite.entity ? entities[*sprite.entity].sprite : PLAYER_SPRITE;
        const SpriteSheet& sheet = sprite.entity ? *entities[*sprite.entity].sheet : *state.graphics.sheet;
        // LoadPlayer checked the player always has a frame to show; an entity's sheet may lack
        // any frame it goes on to, its spawn pose's included
        const auto frame = ChooseSheetFrame(sheet, sprite.pose);
        if (!frame)
        {
            continue;
        }
        if (!frame->exact && state.frames_substituted.insert(key).second)
        {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s has no frame %zu in animation %zu: showing sheet frame %zu instead "
                "(and so on for any others missing)", sprite.entity ? ("Sprite " + std::to_string(key)).c_str() : "The player's sprite",
                sprite.pose.frame, sprite.pose.animation, frame->index);
        }
        shown.push_back(RoomView::SpriteDraw{key, frame->index, sprite.palette, sprite.anchor, sprite.pose.hflip, sprite.high_priority});
    }
    view.ShowSprites(std::move(shown));
    const PixelPosition anchor = walker.GetAnchor();
    view.CentreOn(anchor.x, anchor.y);
}

// The virtual pad's buttons for the tick being run (see VirtualPad::TakeButtons)
static unsigned int touch_buttons = 0;
// Whatever replays the demo dialogue was held in the last tick
static bool text_was_held = false;

// The joypad: on the keyboard, the arrow keys, Z, X and C for A, B and C, and Return for Start;
// and the virtual pad's buttons (the web page's touch controls)
static Joypad ReadJoypad()
{
    auto& keyboard = Keyboard::GetInstance();
    Joypad pad;
    pad.up = keyboard.IsKeyPressed(SDL_SCANCODE_UP) || (touch_buttons & VirtualPad::UP);
    pad.down = keyboard.IsKeyPressed(SDL_SCANCODE_DOWN) || (touch_buttons & VirtualPad::DOWN);
    pad.left = keyboard.IsKeyPressed(SDL_SCANCODE_LEFT) || (touch_buttons & VirtualPad::LEFT);
    pad.right = keyboard.IsKeyPressed(SDL_SCANCODE_RIGHT) || (touch_buttons & VirtualPad::RIGHT);
    pad.a = keyboard.IsKeyPressed(SDL_SCANCODE_Z) || (touch_buttons & VirtualPad::A);
    pad.b = keyboard.IsKeyPressed(SDL_SCANCODE_X) || (touch_buttons & VirtualPad::B);
    pad.c = keyboard.IsKeyPressed(SDL_SCANCODE_C) || (touch_buttons & VirtualPad::C);
    pad.start = keyboard.IsKeyPressed(SDL_SCANCODE_I) || keyboard.IsKeyPressed(SDL_SCANCODE_RETURN) || (touch_buttons & VirtualPad::START);
    return pad;
}

// A room that can't be shown: logged, named as such in the title, and the view left empty. One bad
// room in a ROM hack or an edited archive shouldn't stop the rest from being viewed.
static void ShowNoRoom(RoomView& view, uint16_t index, const char* error, Audio* sound)
{
    view.Clear();
    if (sound)
    {
        sound->PlayRoomMusic(CUBE_STOP);
    }
    const std::string title = std::string(PROJECT_NAME) + " - room " + std::to_string(index) + " can't be shown";
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Unable to show room %u: %s", index, error);
    SDL_SetWindowTitle(graphics->GetWindow(), title.c_str());
}

// Show a room in the view, with the music its load started (RoomSession::Events::music) if any,
// named in the window title. Throws if the view can't show it.
static void ShowRoomInView(RoomView& view, const RoomGraphics& room, Audio* sound, std::optional<uint8_t> music)
{
    view.SetRoom(room);
    if (sound && music)
    {
        sound->PlayRoomMusic(*music);
    }
    // e.g. "Verla Mine/B1F/240 Revolving Spiked Ball Room (Map327)"
    const std::string title = std::string(PROJECT_NAME) + " - " + room.info.display_name + " (" +
        (room.info.display_name == room.info.name ? "" : room.info.name + ", ") + room.info.map + ")";
    SDL_SetWindowTitle(graphics->GetWindow(), title.c_str());
    SDL_Log("Showing room %u: %s, %s (%s)", room.info.index, room.info.name.c_str(), room.info.map.c_str(), room.info.display_name.c_str());
}

// Show a room, with the player standing in it (see FindPlayerStart, but facing facing if given, or
// at start if given), ending any room change they were in the middle of. mode: as the game enters
// it, or for debugging (RoomSession::EnterMode). Without a player, the room's music plays as the
// state's flags choose it (SelectRoomMusicTrack: none while the silent flag is set), or the room's
// own without a state (null).
static void ShowRoom(RoomView& view, const AssetSource& assets, std::optional<PlayerState>& player_state, uint16_t index, Audio* sound,
                     const GameState* state, RoomSession::EnterMode mode, std::optional<EntityPosition> start = std::nullopt,
                     std::optional<Facing> facing = std::nullopt)
{
    view.SetColourState({}, 0);
    try
    {
        RoomGraphics room = assets.GetRoom(index);
        if (!player_state)
        {
            // The room as the state's flags change it as it loads (its tile swaps), as the session
            // loads it for the player
            ApplyRoomLoadTileSwaps(room, [state](uint16_t flag) { return state && state->flags.IsSet(flag); });
            ShowRoomInView(view, room, sound,
                state ? SelectRoomMusicTrack(assets.GetRoomMusic(), room.info.music, state->flags) : std::optional<uint8_t>(room.info.music));
        }
        else
        {
            if (!start)
            {
                start = FindPlayerStart(room);
                if (facing)
                {
                    start->facing = *facing;
                }
            }
            player_state->session.Enter(std::move(room), *start, mode);
            // Dark if the session is stopped for a Life Stock's alarm as the room loads
            view.SetColourState(player_state->session.GetTransition(), player_state->session.GetDarkness());
            // As the session loaded it: its map with the swaps its flags apply
            ShowRoomInView(view, *player_state->session.GetRoom(), sound, player_state->session.GetEvents().music);
            SetRoomSprites(view, player_state->session);
            ShowSprites(view, *player_state);
            const Player& walker = player_state->session.GetPlayer();
            const EntityPosition& position = walker.GetPosition();
            SDL_Log("Player at (%d, %d), z %d, %s priority", position.x, position.y, position.z,
                walker.IsHighPriority() ? "high" : "low");
        }
    }
    catch (const std::exception& e)
    {
        if (player_state)
        {
            player_state->session.Leave();
        }
        ShowNoRoom(view, index, e.what(), sound);
    }
}

// Show what a frame of the player's session did: their sounds, and a room they've gone into
static void ApplySessionEvents(RoomView& view, RoomSession& session, Audio* sound)
{
    const RoomSession::Events& events = session.GetEvents();
    if (sound)
    {
        for (const uint8_t id : events.sounds)
        {
            sound->PlayEffect(id);
        }
        // The music of a room loaded on an earlier tick, which its load held up (see Events::music);
        // a room's that changed this tick starts as it shows, below
        if (events.music && !events.room_changed)
        {
            sound->PlayRoomMusic(*events.music);
        }
    }
    // Darkened before a new room is shown, so it never shows at full brightness first
    view.SetColourState(session.GetTransition(), session.GetDarkness());
    if (hud)
    {
        hud->ShowEffect(session.GetTransition());
    }
    if (events.error)
    {
        current_room = session.GetRoomIndex();
        ShowNoRoom(view, current_room, events.error->c_str(), sound);
        return;
    }
    if ((events.room_changed || events.doors_opened || events.map_changed) && session.GetRoom())
    {
        try
        {
            if (events.room_changed)
            {
                current_room = session.GetRoomIndex();
                ShowRoomInView(view, *session.GetRoom(), sound, events.music);
                SetRoomSprites(view, session);
            }
            else
            {
                view.RefreshMap(*session.GetRoom()); // The same room, a door open or its tiles swapped
            }
        }
        catch (const std::exception& e)
        {
            session.Leave();
            ShowNoRoom(view, session.GetRoomIndex(), e.what(), sound);
            return;
        }
    }
    // The room's animated tiles, as they are now: also after the room is set again for a door,
    // which draws them as they first were (cheap when they haven't changed)
    view.SetTileFrames(session.GetTileFrames());
    // And its colours (its palette animations'), likewise
    if (session.GetRoom())
    {
        view.SetRoomPalette(session.GetPalette());
    }
}

// Open the menu on the game state's items and equipment (there is a menu only with a state)
static void OpenMenu()
{
    inventory->Open(MenuStateFrom(*game_state));
}

// What the menu did as it closed: the gear chosen, all four slots at once, into the state
// (CheckForMenuOpen's _reequipSlot: a new sword empties the sword's charge), and the player's
// colours follow the sword and the armour (UpdateEquipPal). The item used is the menu's own to show
// (nothing more is done with it yet). The room stays as it was.
static void ApplyMenuClose(const MenuResult& result)
{
    const auto old = PlayerPaletteItems(*game_state);
    ApplyMenuResult(*game_state, result);
    const auto worn = PlayerPaletteItems(*game_state);
    if (worn == old)
    {
        return;
    }
    // The menu has every sword and armour it offers in colour (InventoryMenu checks them as it's
    // made), so this can't throw
    player->graphics.palette = game_assets->GetPlayerPalette(worn.first, worn.second);
    room_view->SetPlayerPalette(player->graphics.palette);
}

// Step through the rooms, wrapping round at either end
static void ChangeRoom(int step)
{
    if (!room_view || (player && player->session.IsBusy()) || !game_assets || game_assets->GetRoomCount() == 0)
    {
        return;
    }
    const int count = static_cast<int>(game_assets->GetRoomCount());
    current_room = static_cast<uint16_t>(((current_room + step) % count + count) % count);
    // Browsing the rooms keeps the story's state (no visit flag, no duel restore), but each room
    // starts with its own state afresh, as every room load of the game does, the game's own
    // room-stepping cheat's too (LoadRoom_0's clr.b (g_Flags+FLAGBYTE_SCRATCH), mapload.asm:161;
    // debugcheats.asm:55-79): no scratch flag of the room left is carried in (EnterMode::DEBUG).
    // Without a player the session doesn't, so here, before the room's tile swaps read the flags.
    if (!player && game_state)
    {
        GameRules::ClearRoomScratch(*game_state);
    }
    ShowRoom(*room_view, *game_assets, player, current_room, audio.get(), game_state.get(), RoomSession::EnterMode::DEBUG);
}

// Leave out or draw again the blocks of the rooms' view masks (rooms/view_masks.yaml: where a room
// keeps its tile swaps' sources, which the original game never shows; RoomView::SetViewMasking):
// drawing alone. The room is drawn again, the camera kept.
static void ToggleViewMasking()
{
    if (!room_view)
    {
        return;
    }
    room_view->SetViewMasking(!room_view->IsViewMasking());
    try
    {
        if (player && player->session.GetRoom())
        {
            room_view->RefreshMap(*player->session.GetRoom());
        }
        else if (!player && game_assets && game_assets->GetRoomCount() > 0)
        {
            // No player: the room as the viewer showed it, its music left playing
            ShowRoom(*room_view, *game_assets, player, current_room, nullptr, game_state.get(), RoomSession::EnterMode::DEBUG);
        }
    }
    catch (const std::exception& e)
    {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Unable to draw the room again: %s", e.what());
    }
    SDL_Log("View masks (tile swap sources the original never shows): %s (%d blocks left out in this room)",
            room_view->IsViewMasking() ? "on" : "off", room_view->CountMaskedBlocks());
}

// Place the HUD, the FPS counter and the dialogue in the view, whatever size it is now
static void LayOutUi(Hud& hud_box, TextBox& fps_box, DialogueBox& dialogue_box)
{
    // Whole game pixels (even view units), so each is drawn the same size whatever the view's scale
    const auto snap = [](float units) { return std::floor(units / Graphics::UNITS_PER_GAME_PIXEL) * Graphics::UNITS_PER_GAME_PIXEL; };
    // Lined up against the units wholly on screen, so nothing at the right or bottom is cut off
    const unsigned int view_width = graphics->GetWholeWidth();
    // The HUD runs along the top, as many whole tiles as fit beside the FPS counter (it widens
    // itself to fit its contents)
    const unsigned int fps_width = fps_box.GetExternalWidthPixels();
    const unsigned int hud_tiles = view_width > fps_width ? (view_width - fps_width) / hud_box.tile_width : 0;
    hud_box.SetExternalWidthTiles(std::max(hud_tiles, 2u));
    // The FPS counter goes at the right, beside the HUD (any gap the HUD's whole tiles leave being
    // between them, not at the screen's edge), or below the HUD if the view is too narrow for both
    // with the HUD's parts spaced out, the HUD then having the whole width
    const unsigned int hud_border_tiles = hud_box.GetExternalWidthTiles() - hud_box.GetInternalWidthTiles();
    const bool beside = hud_tiles >= hud_box.GetSpacedInternalWidthTiles() + hud_border_tiles &&
        hud_box.GetExternalWidthPixels() + fps_width <= view_width;
    if (!beside)
    {
        hud_box.SetExternalWidthTiles(std::max(view_width / hud_box.tile_width, 2u));
    }
    fps_box.SetX(view_width > fps_width ? static_cast<unsigned int>(snap(static_cast<float>(view_width - fps_width))) : 0);
    fps_box.SetY(beside ? 0 : hud_box.GetExternalHeightPixels());
    // The textbox sits in the middle of the bottom of the screen, as in the game
    dialogue_box.SetPosition(snap((view_width - dialogue_box.GetWidthPixels()) / 2),
        snap(static_cast<float>(graphics->GetWholeHeight()) - dialogue_box.GetHeightPixels()));
}

// A new game from the assets (MakeNewGame), or none (logged) if they can't give one
static std::shared_ptr<GameState> LoadNewGame(const AssetSource& assets)
{
    try
    {
        return MakeNewGame(assets);
    }
    catch (const std::exception& e)
    {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "No game state: %s", e.what());
        return nullptr;
    }
}

// Set everything up from the ROM or assets archive at path; throws if it can't be used
static void Init(const std::filesystem::path& path)
{
    auto assets = OpenAssetSource(path);
    SDL_Log("Loading assets from: %s", assets->GetDescription().c_str());
    // The game's own per-room fixups can't be left out of a game: an archive with rooms whose room
    // actions can't be read (no rooms/room_actions.yaml, a raw: entry...) is refused, saying why
    GameRoomActions(assets);

    // The engine's fonts, with the release's glyphs in place of their own for each character it has
    auto main_font = std::make_shared<TextFont>(default_assets->main_font);
    auto menu_glyphs = default_assets->menu_font;
    assets->GetTextEncoding().MergeMainFont(*main_font, assets->GetTileImages("MainFont"));
    assets->GetTextEncoding().MergeMenuFont(menu_glyphs, assets->GetTileImages("MenuFont"));

    auto menu_font = std::make_shared<Font>(
        std::make_shared<Texture>(graphics, menu_glyphs.PackTiles(), menu_glyphs.GetGlyphWidth(), menu_glyphs.GetGlyphHeight(), 1),
        menu_glyphs.GetCharacters(), std::unordered_map<char32_t, Font::CONTROL_CHAR>{{U'\n', Font::CONTROL_CHAR::NEWLINE}});
    const auto ui_images = assets->GetTileImages("StatusBarGfx");
    if (ui_images.width != 8 || ui_images.height != 8 || ui_images.bpp != 4)
    {
        throw std::runtime_error("StatusBarGfx is not 8x8 4bpp tiles");
    }
    auto ui_tiles = std::make_shared<Texture>(graphics, ui_images.Pack(), 8, 8, 4);
    auto ui_pal = std::make_shared<Palette>(assets->GetPalette("StatusBarPal"), 10, true);
    // Its colours as palette line 3 has them, which some of the rooms' entities are drawn in
    const auto status_bar = assets->GetStatusBarPalette();
    // As in the game, colour 15 is opaque black, for the outlines (only colour 0 is transparent):
    // InitPalettes, screeninit.asm
    ui_pal->SetSdlColour(15, Palette::GenesisToSdlColour(0x0000));
    ui_tiles->SetColours(ui_pal->GetSdlColours());
    menu_font->SetColours(ui_pal->GetSdlColours());

    // As tall as the menu font: 8px, or 16px with room for accents in the French and German fonts
    auto new_fps = std::make_shared<FpsBox>(ui_tiles, ui_pal, menu_font, 0, 0, 128, menu_font->GetCharHeight() * 2);
    // The game state, which the HUD shows (without one it shows nothing)
    std::shared_ptr<GameState> new_state = LoadNewGame(*assets);
    auto new_hud = std::make_shared<Hud>(ui_tiles, ui_pal, 0, 0, 0, 8);
    new_hud->SetState(new_state);
    auto new_dialogue = std::make_shared<DialogueBox>(graphics, assets, main_font, ui_tiles, ui_pal);
    LayOutUi(*new_hud, *new_fps, *new_dialogue);
    std::unique_ptr<Audio> new_audio;
    try
    {
        new_audio = std::make_unique<Audio>(*assets);
    }
    catch (const std::exception& e)
    {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Continuing without sound: %s", e.what());
    }
    new_dialogue->SetTalkBlipHandler([](uint8_t id)
    {
        if (audio)
        {
            audio->PlayEffect(id);
        }
    });
    QueueDemoScript(*new_dialogue, *assets);

    // The room fills the window, under everything else. A source whose rooms can't be read has
    // none: the rest still works.
    std::shared_ptr<RoomView> new_room_view;
    std::optional<PlayerState> new_player;
    uint16_t new_room = 0;
    if (assets->GetRoomCount() > 0)
    {
        new_room_view = std::make_shared<RoomView>(graphics);
        new_room_view->SetKazaltWarpPalette(assets->GetKazaltWarpPalette());
        // FIX_TS_GLITCH off (the JP release and the beta): the game's stray blocks after an HBlank
        // inside a swap depend on its cycle timing, which the engine doesn't have (TileSwaps.h)
        if (!assets->GetTileSwapsClearPendingBlockCopies())
        {
            SDL_Log("This release's tile swaps don't clear the block copy queue (rooms/tile_swaps.yaml's "
                    "clears_pending_block_copies: false): the stray blocks the game can show then are not reproduced");
        }
        if (auto player_graphics = LoadPlayer(*assets, new_state.get()))
        {
            try
            {
                // The player's sheet, under its sprite id, in the player's palette
                new_room_view->SetSpriteSheet(PLAYER_SPRITE, player_graphics->sheet);
                new_room_view->SetPlayerPalette(player_graphics->palette);
                // Rooms the player walks into come from the same assets, and their entities. The
                // player moves by the release's physics: without them there's no player (this
                // throws, saying why).
                std::shared_ptr<const AssetSource> source = assets;
                const PhysicsRules& physics = assets->GetPhysicsRules();
                auto entity_data = LoadEntityData(assets, player_graphics->sheet, status_bar);
                new_player = PlayerState{std::move(*player_graphics),
                    RoomSession([source](uint16_t index) { return source->GetRoom(index); }, physics, assets->GetRoomMusic(),
                        std::move(entity_data), new_state, assets->GetRoomTransitions()), {}};
            }
            catch (const std::exception& e)
            {
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "No player to show: %s", e.what());
            }
        }
        // The new session's Lua may start as its first room loads (an archive with modules): the
        // old session's is closed first, its finalizers run, as two hosts never live at once
        if (player && new_player)
        {
            player->session.RestartScripts();
        }
        // The demo room, entered as the game enters a room (its load's bookkeeping on the state), the
        // player facing as the new game has them
        new_room = static_cast<uint16_t>(std::min<std::size_t>(DEMO_ROOM, assets->GetRoomCount() - 1));
        ShowRoom(*new_room_view, *assets, new_player, new_room, new_audio.get(), new_state.get(), RoomSession::EnterMode::GAME, std::nullopt,
                 new_state ? std::optional<Facing>(new_state->location.position.facing) : std::nullopt);
        if (new_state)
        {
            // Where the player is, in place of the new game's start (see DEMO_ROOM)
            const bool placed = new_player && new_player->session.GetPlayer().IsInRoom();
            GameRules::CaptureLocation(*new_state, new_room, placed ? new_player->session.GetPlayer().GetPosition() : EntityPosition{});
        }
    }
    else
    {
        if (assets->GetRoomsError().empty())
        {
            SDL_Log("No rooms to show: the assets have none");
        }
        else
        {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "No rooms to show: %s", assets->GetRoomsError().c_str());
        }
        SDL_SetWindowTitle(graphics->GetWindow(), PROJECT_NAME);
    }
    // The menu shows the state's items: without a state, there's none
    std::shared_ptr<InventoryMenu> new_inventory;
    if (new_player && new_state)
    {
        try
        {
            new_inventory = std::make_shared<InventoryMenu>(graphics, assets, menu_glyphs, main_font, ui_tiles, ui_pal);
        }
        catch (const std::exception& e)
        {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Inventory unavailable: %s", e.what());
        }
        // Reserve Start for inventory and Space for the looping demo dialogue.
        new_dialogue->SetAdvanceKeys(new_inventory ? std::vector{SDL_SCANCODE_SPACE}
                                                   : std::vector{SDL_SCANCODE_RETURN, SDL_SCANCODE_SPACE});
    }
    unsigned int advance_buttons = VirtualPad::TEXT;
    if (!new_inventory) advance_buttons |= VirtualPad::START;
#ifdef __EMSCRIPTEN__
    js_set_start_label(new_inventory ? "Start: inventory" : "Start: text");
#endif
    if (!new_player) advance_buttons |= VirtualPad::A | VirtualPad::B | VirtualPad::C;
    new_dialogue->SetAdvanceInput([advance_buttons]() { return (touch_buttons & advance_buttons) != 0; });

    // Only replace the (empty) state once everything has loaded
    fps = new_fps;
    hud = new_hud;
    inventory = std::move(new_inventory);
    game_state = new_state;
    flag_names = new_state ? assets->GetFlagNames() : FlagNames{};
    debug_flag.reset();
    dialogue = new_dialogue;
    audio = std::move(new_audio);
    if (audio && !audio->Start())
    {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Cannot start audio: %s", SDL_GetError());
        audio.reset();
    }
    room_view = new_room_view;
    player = std::move(new_player);
    current_room = new_room;
    game_assets = assets;
    drawables = {dialogue, hud, fps};
    if (room_view)
    {
        drawables.insert(drawables.begin(), room_view);
    }
}

static void ShowError(const std::string& msg)
{
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", msg.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, PROJECT_NAME, msg.c_str(), graphics ? graphics->GetWindow() : nullptr);
}

// Saving the assets as an assets archive, to edit and load in place of the ROM: Ctrl+E, or the
// page's "Export assets" button on the web. From a ROM it's the archive extract_assets makes.
static const char* ARCHIVE_FILE_NAME = "landstalker_assets.zip";

#ifdef __EMSCRIPTEN__
// Hands the archive to the browser as a download
EM_JS(void, js_download, (const uint8_t* data, std::size_t size, const char* name),
{
    const blob = new Blob([HEAPU8.slice(data, data + size)], { type: "application/zip" });
    const url = URL.createObjectURL(blob);
    const link = document.createElement("a");
    link.href = url;
    link.download = UTF8ToString(name);
    document.body.appendChild(link);
    link.click();
    link.remove();
    setTimeout(function () { URL.revokeObjectURL(url); }, 60000);
});

extern "C" EMSCRIPTEN_KEEPALIVE int dds520_export_archive()
{
    if (!game_assets)
    {
        return 0;
    }
    try
    {
        const auto zip = game_assets->MakeArchive();
        js_download(zip.data(), zip.size(), ARCHIVE_FILE_NAME);
        SDL_Log("Exported the assets archive (%zu KiB)", (zip.size() + 1023) / 1024);
        return 1;
    }
    catch (const std::exception& e)
    {
        ShowError(std::string("The assets archive can't be made: ") + e.what());
        return 0;
    }
}
#else
// Where the save dialog said to save the archive; the dialog may call back on another thread
static std::mutex archive_path_mutex;
static std::optional<std::filesystem::path> archive_path;
static std::optional<std::string> archive_dialog_error;

static void SDLCALL OnArchivePathChosen(void*, const char* const* files, int)
{
    if (files == nullptr)
    {
        // Shown by the main thread, from ExportArchiveIfChosen
        std::lock_guard lock(archive_path_mutex);
        archive_dialog_error = SDL_GetError();
    }
    else if (files[0] != nullptr)
    {
        std::lock_guard lock(archive_path_mutex);
        archive_path = std::filesystem::path(reinterpret_cast<const char8_t*>(files[0]));
    }
}

static void AskWhereToExportArchive()
{
    if (!game_assets)
    {
        return;
    }
    // Filters and location must stay valid until the dialog calls back
    static const SDL_DialogFileFilter FILTERS[] = { {"Assets archives", "zip"} };
    static std::string location;
    const char* documents = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS);
    location = documents ? (std::string(documents) + ARCHIVE_FILE_NAME) : std::string(ARCHIVE_FILE_NAME);
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, const_cast<SDL_DialogFileFilter*>(FILTERS));
    SDL_SetNumberProperty(props, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, SDL_arraysize(FILTERS));
    SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, graphics->GetWindow());
    SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_LOCATION_STRING, location.c_str());
    SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_TITLE_STRING, "Export the assets archive");
    SDL_ShowFileDialogWithProperties(SDL_FILEDIALOG_SAVEFILE, &OnArchivePathChosen, nullptr, props);
    SDL_DestroyProperties(props);
}

// Once a place is chosen: make the archive and save it there (under a temporary name until it's whole)
static void ExportArchiveIfChosen()
{
    std::optional<std::filesystem::path> path;
    std::optional<std::string> dialog_error;
    {
        std::lock_guard lock(archive_path_mutex);
        path.swap(archive_path);
        dialog_error.swap(archive_dialog_error);
    }
    if (dialog_error)
    {
        ShowError("The save dialog can't be shown: " + *dialog_error);
    }
    if (!path || !game_assets)
    {
        return;
    }
    if (!path->has_extension())
    {
        // Ctrl+O tells an archive by its extension. The dialog only asked about overwriting the name
        // as typed, so ask about this one
        path->replace_extension(".zip");
        std::error_code ec;
        if (std::filesystem::exists(*path, ec))
        {
            const auto u8 = path->u8string();
            const std::string question = std::string(u8.begin(), u8.end()) + " already exists. Replace it?";
            const SDL_MessageBoxButtonData buttons[] = {
                { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel" },
                { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Replace" },
            };
            const SDL_MessageBoxData box{ SDL_MESSAGEBOX_WARNING, graphics->GetWindow(), PROJECT_NAME,
                question.c_str(), SDL_arraysize(buttons), buttons, nullptr };
            int chosen = 0;
            if (!SDL_ShowMessageBox(&box, &chosen) || chosen != 1)
            {
                return;
            }
        }
    }
    const auto u8 = path->u8string();
    const std::string name(u8.begin(), u8.end());
    try
    {
        const auto zip = game_assets->MakeArchive();
        const std::filesystem::path partial = std::filesystem::path(*path).concat(".partial");
        {
            std::ofstream out(partial, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(zip.data()), static_cast<std::streamsize>(zip.size()));
            out.close(); // Its last bytes may only be written now
            if (!out)
            {
                throw std::runtime_error("Unable to write " + name);
            }
        }
        std::filesystem::rename(partial, *path);
        const std::string msg = "Saved the assets archive to " + name + ".\nEdit its files, then load it with Ctrl+O.";
        SDL_Log("%s", msg.c_str());
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, PROJECT_NAME, msg.c_str(), graphics->GetWindow());
    }
    catch (const std::exception& e)
    {
        std::error_code ec;
        std::filesystem::remove(std::filesystem::path(*path).concat(".partial"), ec);
        ShowError(std::string("The assets archive can't be saved: ") + e.what());
    }
}
#endif

/* This function runs once at startup. */
SDL_AppResult SDL_AppInit(void **appstate, int argc, char *argv[])
{
    // The settings: a mod's Lua limits under the player's ceiling
    lua_ceiling = ReadLuaCeiling(argc, argv);
    try
    {
        /* Create the window */
        graphics = std::make_shared<Graphics>(1024, 768, PROJECT_NAME);
        // The engine's own fonts and charset, used wherever a ROM's lack a character
        default_assets = std::make_unique<DefaultAssets>(LoadDefaultAssets(GetAssetsPath()));
    }
    catch (const std::exception& e)
    {
        ShowError(std::string("Startup failed: ") + e.what());
        return SDL_APP_FAILURE;
    }
    // Find the ROM: this may need the user to pick one, so the game starts from SDL_AppIterate
    rom_provider = std::make_unique<RomProvider>(graphics->GetWindow());
    rom_provider->Start();
    return SDL_APP_CONTINUE;
}

// Load whichever ROM the provider comes up with: the first one, or one picked to replace it.
// Init only replaces the running game once the new ROM has loaded, so a bad pick keeps it.
static SDL_AppResult UpdateRom()
{
    switch (rom_provider->Poll())
    {
    case RomProvider::Status::IDLE:
    case RomProvider::Status::WAITING:
        break;
    case RomProvider::Status::CANCELLED:
    {
        std::string msg = "A Landstalker ROM is needed to play.";
        if (!rom_provider->GetCachePath().empty())
        {
            msg += "\nYou can also copy one to " + rom_provider->GetCachePath().string();
        }
        ShowError(msg);
        return SDL_APP_SUCCESS;
    }
    case RomProvider::Status::READY:
        try
        {
            Init(rom_provider->GetPath());
            rom_provider->Accept();
        }
        catch (const std::exception& e)
        {
            rom_provider->Reject(e.what());
        }
        break;
    }
    return SDL_APP_CONTINUE;
}

// The debug keys on the game state (see SDL_AppEvent): each logs what it did, or that there's no
// state to do it to
static bool HasGameState(const char* what)
{
    if (!game_state)
    {
        SDL_Log("No %s: there is no game state (the assets can't give one: see the log at loading)", what);
    }
    return game_state != nullptr;
}

// G and Shift+G: gold given or taken (a debugging choice)
constexpr uint16_t DEBUG_GOLD_STEP = 100;

// A flag as the logs show it: its id, and its name if it has one
static std::string FlagLabel(uint16_t flag)
{
    const auto name = flag_names.find(flag);
    return std::format("0x{:03X}", flag) + (name != flag_names.end() ? " (" + name->second + ")" : "");
}

static void LogHealth()
{
    SDL_Log("Health 0x%04X of 0x%04X: %u of %u hearts", game_state->health, game_state->max_health,
            GameRules::DisplayedHearts(game_state->health), GameRules::DisplayedHearts(game_state->max_health));
}

// D: where the player is written into the state (it isn't as they move), then the state logged,
// with the player's defence, which the game works out from the armour worn rather than keeping it
static void DumpGameState()
{
    const RoomGraphics* session_room = player && player->session.GetRoom() ? &*player->session.GetRoom() : nullptr;
    if (player && player->session.GetPlayer().IsInRoom())
    {
        GameRules::CaptureLocation(*game_state, player->session.GetRoomIndex(), player->session.GetPlayer().GetPosition());
    }
    DumpNames names;
    names.item = [assets = game_assets](uint16_t item)
    {
        std::u32string name;
        for (const TextChar& c : assets->GetItemOrMenuString(item))
        {
            if (!c.control)
            {
                name.push_back(c.value);
            }
        }
        return Utf32ToUtf8(name);
    };
    names.room = [assets = game_assets, session_room](uint16_t room) -> std::string
    {
        if (session_room && session_room->info.index == room)
        {
            return session_room->info.display_name;
        }
        try
        {
            return assets->GetRoom(room).info.display_name;
        }
        catch (const std::exception&)
        {
            return {};
        }
    };
    const std::string dump = DumpState(*game_state, flag_names, names);
    SDL_Log("The game state:");
    std::size_t start = 0;
    while (start < dump.size())
    {
        const std::size_t end = std::min(dump.find('\n', start), dump.size());
        SDL_Log("%s", dump.substr(start, end - start).c_str());
        start = end + 1;
    }
    if (game_assets->GetEquipmentError().empty())
    {
        SDL_Log("(The player's defence: 0x%04X, from the armour worn)",
                GameRules::PlayerDefence(*game_state, game_assets->GetEquipmentRules()));
    }
    if (game_assets->GetRoomsError().empty())
    {
        // FIX_TS_GLITCH, the release's: nothing in the state depends on it (docs/assets_format.md)
        const bool clears = game_assets->GetTileSwapsClearPendingBlockCopies();
        SDL_Log("(Tile swaps %s the block copy queue: rooms/tile_swaps.yaml's clears_pending_block_copies: %s%s)",
                clears ? "clear" : "don't clear", clears ? "true" : "false",
                clears ? "" : "; the stray blocks the game can then show aren't reproduced");
    }
}

// The flags that choose which of room's story variants shows: those of the room transitions from its
// original room (GetOriginalRoomNum), and from the rooms they lead to after them, in the table's
// order (CheckForRoomTransition follows them so)
static std::vector<uint16_t> StoryRoomFlags(const RoomTransitions& table, uint16_t room)
{
    std::vector<uint16_t> rooms = {OriginalRoom(table, room)};
    std::vector<uint16_t> flags;
    for (const RoomTransition& entry : table)
    {
        if (std::find(rooms.begin(), rooms.end(), entry.room) != rooms.end())
        {
            rooms.push_back(entry.variant);
            flags.push_back(entry.flag);
        }
    }
    return flags;
}

// 6 and 7: the previous or next of the flags the room shown reads (StateDebug::FlagsRoomReads, and
// StoryRoomFlags), logged with its value, for 8 to toggle
static void StepDebugFlag(int step)
{
    std::optional<RoomGraphics> loaded;
    const RoomGraphics* room = player && player->session.GetRoom() ? &*player->session.GetRoom() : nullptr;
    if (!room)
    {
        try
        {
            loaded = game_assets->GetRoom(current_room);
            room = &*loaded;
        }
        catch (const std::exception& e)
        {
            SDL_Log("No flags to choose: room %u can't be read: %s", current_room, e.what());
            return;
        }
    }
    // The flags the room's entities' scripts set, clear or wait on, if the scripts were read
    std::vector<uint16_t> script_flags;
    if (const auto behaviours = game_assets->GetBehaviours())
    {
        for (const RoomEntity& entity : room->entities)
        {
            if (entity.behaviour < behaviours->program.GetScriptCount())
            {
                const std::vector<uint16_t> named = behaviours->program.GetScriptFlags(entity.behaviour);
                script_flags.insert(script_flags.end(), named.begin(), named.end());
            }
        }
    }
    // And those that choose which story variant of the room 8 loads (see ToggleDebugFlag)
    for (const uint16_t flag : StoryRoomFlags(game_assets->GetRoomTransitions(), current_room))
    {
        script_flags.push_back(flag);
    }
    // And those the room actions that may run in it test or write (by the room and the story's
    // original room), if they were read
    std::vector<uint16_t> room_action_flags;
    if (game_assets->GetRoomActionsError().empty())
    {
        room_action_flags = RoomAct::FlagsRead(game_assets->GetRoomActions(), current_room, game_state->original_room,
                                               room->info.has_warp_tree);
    }
    const std::vector<uint16_t> flags = StateDebug::FlagsRoomReads(*game_state, *room, game_assets->GetRoomMusic(), room->info.music,
                                                                   script_flags, room_action_flags);
    if (flags.empty())
    {
        SDL_Log("Room %u reads no flags", current_room);
        debug_flag.reset();
        return;
    }
    const auto count = static_cast<int>(flags.size());
    const auto found = debug_flag && debug_flag_room == current_room ? std::find(flags.begin(), flags.end(), *debug_flag) : flags.end();
    const int index = found == flags.end() ? (step > 0 ? 0 : count - 1)
                                           : ((static_cast<int>(found - flags.begin()) + step) % count + count) % count;
    debug_flag = flags[static_cast<std::size_t>(index)];
    debug_flag_room = current_room;
    SDL_Log("Flag %s is %s (%d of the %d room %u reads: 8 toggles it)", FlagLabel(*debug_flag).c_str(),
            game_state->flags.IsSet(*debug_flag) ? "set" : "clear", index + 1, count, current_room);
}

// 8: the flag 6 or 7 chose toggled, then the room loaded again with the player where they stand,
// changing nothing else in the state (EnterMode::DEBUG_RELOAD: no load bookkeeping, not even the
// scratch flags' clear, so that a scratch flag toggled shows), to show what the flag changes. The
// room as the story now has it, as the game's debug map menu enters a room (MapMenuEnter,
// debugmenu.asm:272-274: g_OriginalRoom the room chosen, then CheckForRoomTransition's variant of
// it to g_CurrentRoom): so a story flag can turn the room into its variant, or back. (The game's
// own flag menu reloads the room as it is, FlagMenuEnter, :371-376.) The room the variant is
// chosen from is the state's original room if the room shown is that room's variant as the flags
// were, else the room shown's original (GetOriginalRoomNum): the room shown came another way.
static void ToggleDebugFlag()
{
    if (!debug_flag || debug_flag_room != current_room)
    {
        SDL_Log("No flag chosen in this room: choose one with 6 or 7");
        return;
    }
    const RoomTransitions& table = game_assets->GetRoomTransitions();
    const auto is_set = [](uint16_t flag) { return game_state->flags.IsSet(flag); };
    const uint16_t original =
        StoryRoom(table, game_state->original_room, is_set) == current_room ? game_state->original_room : OriginalRoom(table, current_room);
    game_state->flags.Toggle(*debug_flag);
    game_state->original_room = original;
    const uint16_t room = StoryRoom(table, original, is_set);
    SDL_Log("Flag %s is now %s: room %u loads%s", FlagLabel(*debug_flag).c_str(), game_state->flags.IsSet(*debug_flag) ? "set" : "clear",
            room, room == current_room ? " again" : " (the story's for it now)");
    std::optional<EntityPosition> start;
    if (player && player->session.GetPlayer().IsInRoom())
    {
        start = player->session.GetPlayer().GetPosition();
    }
    current_room = room;
    debug_flag_room = room;
    ShowRoom(*room_view, *game_assets, player, current_room, audio.get(), game_state.get(), RoomSession::EnterMode::DEBUG_RELOAD, start);
}

/* This function runs when a new event (mouse input, keypresses, etc) occurs. */
SDL_AppResult SDL_AppEvent(void *appstate, SDL_Event *event)
{
    if (event->type == SDL_EVENT_QUIT)
    {
        return SDL_APP_SUCCESS;  /* end the program, reporting success to the OS. */
    }
    else if (event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_KEY_UP)
    {
        auto keycode = SDL_GetKeyFromScancode(event->key.scancode, event->key.mod, false);
#ifndef __EMSCRIPTEN__
        // (Not on the web, where nothing could start the engine again short of reloading the page)
        if(event->type == SDL_EVENT_KEY_DOWN && keycode == SDLK_ESCAPE)
        {
            return SDL_APP_SUCCESS;
        }
#endif
#ifndef __EMSCRIPTEN__
        if (event->type == SDL_EVENT_KEY_DOWN && keycode == SDLK_E && (event->key.mod & SDL_KMOD_CTRL) && !event->key.repeat)
        {
            AskWhereToExportArchive();
            return SDL_APP_CONTINUE;
        }
#endif
        if (event->type == SDL_EVENT_KEY_DOWN && keycode == SDLK_O && (event->key.mod & SDL_KMOD_CTRL) && !event->key.repeat)
        {
            // Change ROM
            rom_provider->Change();
            return SDL_APP_CONTINUE;
        }
        // While the game is stopped (a room change, an effect, the menu), the room viewer's keys are
        // ignored; the key still goes to the keyboard below, so the joypad reads it as held or not
        const bool busy = player && player->session.IsBusy();
        if (event->type == SDL_EVENT_KEY_DOWN && room_view && !busy && !(event->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)))
        {
            const auto key = event->key.scancode;
            if (event->key.mod & SDL_KMOD_SHIFT)
            {
                // Shift+0-9 and Shift+A: preview the visual effects, by VisualFXTable's id. A flash
                // has no length of its own: 8 frames (a debugging choice). They play in the player's
                // session, which stops the game for them: without a player, none.
                if (!event->key.repeat && ((key >= SDL_SCANCODE_1 && key <= SDL_SCANCODE_0) || key == SDL_SCANCODE_A))
                {
                    const auto id = static_cast<VisualEffect::Id>(key == SDL_SCANCODE_A ? 10 : key == SDL_SCANCODE_0 ? 0 : key - SDL_SCANCODE_1 + 1);
                    constexpr int PREVIEW_FLASH_FRAMES = 8;
                    if (player)
                    {
                        player->session.PlayEffect(id, VisualEffect::IsFlash(id) ? PREVIEW_FLASH_FRAMES : 0);
                    }
                    else
                    {
                        SDL_Log("No effect preview: the effects play in the player's game, and there is no player");
                    }
                }
                // Shift+G: take gold (RemoveGold: none if there isn't that much)
                else if (key == SDL_SCANCODE_G && HasGameState("gold to take"))
                {
                    const bool taken = GameRules::RemoveGold(*game_state, DEBUG_GOLD_STEP);
                    SDL_Log("%s %u gold: %u", taken ? "Took" : "Can't take", DEBUG_GOLD_STEP, game_state->gold);
                }
                // Shift+H: a Life Stock's gain (GainLifeStock: GetItem's, which a chest's is taken to be)
                else if (key == SDL_SCANCODE_H && !event->key.repeat && HasGameState("Life Stock"))
                {
                    GameRules::GainLifeStock(*game_state);
                    LogHealth();
                }
            }
            else
            {
                // Room viewer: Page Up/Down step through the rooms, 1 and 2 show or hide the
                // background and foreground layers, 3 shows or hides the entities the game hides, 4
                // freezes or unfreezes the entities' behaviour scripts, 5 logs where each script is
                // (the arrow keys walk the player: see SDL_AppIterate), M hides or draws the tile
                // swaps' sources the original never shows. The game state: D logs it, 6
                // and 7 choose a flag the room reads and 8 toggles it, 9 gives every item, 0 fills
                // or empties the sword's charge, G gives gold and H heals (Shift: see above).
                switch (key)
                {
                case SDL_SCANCODE_D:
                    if (!event->key.repeat && HasGameState("state to log"))
                    {
                        DumpGameState();
                    }
                    break;
                case SDL_SCANCODE_6:
                case SDL_SCANCODE_7:
                    if (HasGameState("flags to choose"))
                    {
                        StepDebugFlag(key == SDL_SCANCODE_6 ? -1 : 1);
                    }
                    break;
                case SDL_SCANCODE_8:
                    if (!event->key.repeat && HasGameState("flag to toggle"))
                    {
                        ToggleDebugFlag();
                    }
                    break;
                case SDL_SCANCODE_9:
                    if (!event->key.repeat && HasGameState("items to give"))
                    {
                        StateDebug::GiveAllItems(*game_state);
                        SDL_Log("Gave every item, as the game's pad-2 Up cheat does (DebugGetAllItems): 9 of each, or its maximum");
                    }
                    break;
                case SDL_SCANCODE_0:
                    if (!event->key.repeat && HasGameState("sword to charge"))
                    {
                        StateDebug::ToggleSwordCharge(*game_state);
                        SDL_Log("The sword's charge: 0x%04X", game_state->transient.sword_charge);
                    }
                    break;
                case SDL_SCANCODE_G:
                    if (HasGameState("gold to give"))
                    {
                        GameRules::AddGold(*game_state, DEBUG_GOLD_STEP);
                        SDL_Log("Gave %u gold: %u", DEBUG_GOLD_STEP, game_state->gold);
                    }
                    break;
                case SDL_SCANCODE_H:
                    if (!event->key.repeat && HasGameState("health to give"))
                    {
                        GameRules::AddHealth(*game_state, game_state->max_health);
                        LogHealth();
                    }
                    break;
                case SDL_SCANCODE_M:
                    if (!event->key.repeat)
                    {
                        ToggleViewMasking();
                    }
                    break;
                case SDL_SCANCODE_PAGEUP:
                    ChangeRoom(-1);
                    break;
                case SDL_SCANCODE_PAGEDOWN:
                    ChangeRoom(1);
                    break;
                case SDL_SCANCODE_1:
                    if (!event->key.repeat)
                    {
                        room_view->SetLayerVisible(RoomLayer::BACKGROUND, !room_view->IsLayerVisible(RoomLayer::BACKGROUND));
                    }
                    break;
                case SDL_SCANCODE_2:
                    if (!event->key.repeat)
                    {
                        room_view->SetLayerVisible(RoomLayer::FOREGROUND, !room_view->IsLayerVisible(RoomLayer::FOREGROUND));
                    }
                    break;
                case SDL_SCANCODE_3:
                    if (!event->key.repeat && player)
                    {
                        RoomSession& session = player->session;
                        session.SetShowHiddenEntities(!session.IsShowingHiddenEntities());
                        SDL_Log("%s the entities the game hides", session.IsShowingHiddenEntities() ? "Showing" : "Hiding");
                    }
                    break;
                case SDL_SCANCODE_4:
                    if (!event->key.repeat && player)
                    {
                        RoomSession& session = player->session;
                        session.SetBehavioursFrozen(!session.AreBehavioursFrozen());
                        SDL_Log("Entity behaviours %s", session.AreBehavioursFrozen() ? "frozen" : "running");
                    }
                    break;
                case SDL_SCANCODE_5:
                    if (!event->key.repeat && player)
                    {
                        const EntityBehaviours& behaviours = player->session.GetBehaviours();
                        const std::size_t count = behaviours.GetEntities().size();
                        SDL_Log("%zu entity behaviour script%s%s", count, count == 1 ? "" : "s",
                                behaviours.IsFrozen() ? " (frozen)" : "");
                        // With the bodies: an entity waiting at WaitForCondition shows its condition's
                        // terms as the room stands (cond::Explain)
                        for (std::size_t i = 0; i < count; ++i)
                        {
                            SDL_Log("%s", behaviours.Describe(i, player->session.GetBodies()).c_str());
                        }
                    }
                    break;
                default:
                    break;
                }
            }
        }
        Keyboard::GetInstance().OnKeyEvent(event->key);
    }
    return SDL_APP_CONTINUE;
}

/* This function runs once per frame, and is the heart of the program. */
SDL_AppResult SDL_AppIterate(void *appstate)
{
    // The window can change size at any time: the view follows it, and what's laid out in it. (The
    // room is drawn about its camera's point whatever the size.)
#ifndef __EMSCRIPTEN__
    ExportArchiveIfChosen();
#endif
    if (graphics->UpdateView() && hud && fps && dialogue)
    {
        LayOutUi(*hud, *fps, *dialogue);
    }
    if (!dialogue)
    {
        // No ROM yet: no room to change and no player, so the touch controls do nothing (rather
        // than all being carried out at once when one is loaded, in the frame it loads). Buttons
        // still held then are sent again by the page.
        while (VirtualPad::TakeCommand())
        {
        }
        VirtualPad::TakeButtons();
    }
    if (const auto result = UpdateRom(); result != SDL_APP_CONTINUE)
    {
        return result;
    }
    if (!dialogue)
    {
        graphics->Render(drawables);
        return SDL_APP_CONTINUE;
    }
    const double delta = Timer::GetDelta();
    if (inventory)
    {
        // The FPS box may sit beside the HUD or on the next row in a narrow view.
        inventory->SetTop(std::max(hud->GetExternalHeightPixels(), fps->GetY() + fps->GetExternalHeightPixels()));
    }
    // While the menu shows, the rest waits
    const auto menu_shown = []() { return inventory && player && player->session.InMenu(); };
    if (menu_shown())
    {
        fps->OnUpdate(delta);
    }
    else
    {
        std::for_each(drawables.begin(), drawables.end(), [delta](auto& d){ d->OnUpdate(delta); });
    }
    // The touch controls' room commands, as the keyboard's: ignored while the game is stopped (the
    // menu, an effect, a room change: see ChangeRoom), rather than all carried out at once after
    while (const auto command = VirtualPad::TakeCommand())
    {
        ChangeRoom(*command == VirtualPad::Command::PREVIOUS_ROOM ? -1 : 1);
    }
    if (player && room_view)
    {
        // The entities in view are listed as the game frames run (see RoomSession::SetViewSize)
        player->session.SetViewSize(static_cast<int>(room_view->GetViewWidth()), static_cast<int>(room_view->GetViewHeight()));
    }
    Timer::ProcessTicks([menu_shown](unsigned int tick_count)
    {
        touch_buttons = VirtualPad::TakeButtons();
        Joypad pad = ReadJoypad();
        // The game reads the joypad and moves the player once a frame, at 60 frames a second, but
        // not while text is showing: the game waits for it, its frames only counted
        if (player && room_view)
        {
            RoomSession& session = player->session;
            // The demo dialogue shows again for a fresh press of what advances it (Space, the touch
            // pad's text button, or Start where there's no inventory), once it has ended and the
            // game isn't stopped
            const bool text_held = Keyboard::GetInstance().IsKeyPressed(SDL_SCANCODE_SPACE) ||
                                   (touch_buttons & VirtualPad::TEXT) || (!inventory && pad.start);
            const bool text_pressed = text_held && !text_was_held;
            text_was_held = text_held;
            if (text_pressed && dialogue->IsIdle() && !session.IsBusy())
            {
                QueueDemoScript(*dialogue, *game_assets);
            }
            const bool reading = !dialogue->IsIdle() && !session.IsBusy();
            // While the menu shows, the joypad is its; the session's frames only count. Once it has
            // closed, the room fades in.
            if (session.InMenu())
            {
                for (const int sound : inventory->Tick(pad))
                {
                    if (audio)
                    {
                        audio->PlayEffect(sound);
                    }
                }
                if (!inventory->IsOpen())
                {
                    if (const auto result = inventory->TakeResult())
                    {
                        ApplyMenuClose(*result);
                    }
                    session.CloseMenu();
                }
                pad = {};
            }
            // Start opens the menu only where there is one (else it goes on with the text)
            pad.start = pad.start && inventory;
            if (reading)
            {
                session.Hold(pad);
            }
            else
            {
                session.OnTick(pad);
                if (session.GetEvents().menu_requested)
                {
                    OpenMenu();
                }
                ApplySessionEvents(*room_view, session, audio.get());
            }
        }
        if (!menu_shown())
        {
            std::for_each(drawables.begin(), drawables.end(), [tick_count](auto& d){ d->OnTick(tick_count); });
        }
        // The frame's VBlank: the next of the sounds queued goes to the driver, and the game's clock
        // counts it (HandleVBlankInterrupt's g_FrameCount, which every frame counts)
        if (audio)
        {
            audio->OnTick();
        }
        if (game_state)
        {
            ++game_state->play_frames;
        }
    });
    if (menu_shown())
    {
        graphics->Render({inventory, hud, fps});
        return SDL_APP_CONTINUE;
    }
    if (player && room_view)
    {
        ShowSprites(*room_view, *player);
    }
    // Without a player, the demo dialogue goes round and round, a second apart (with one, the game
    // waits for the text, and only for the text: see ProcessTicks)
    if (!player && dialogue->IsIdle())
    {
        dialogue->Sleep(60);
        QueueDemoScript(*dialogue, *game_assets);
    }
    graphics->Render(drawables);

    return SDL_APP_CONTINUE;
}

/* This function runs once at shutdown. */
void SDL_AppQuit(void *appstate, SDL_AppResult result)
{
    // Free the textures while the renderer still exists: the globals would otherwise be destroyed
    // in no particular order after SDL has shut down
    drawables.clear();
    room_view.reset();
    player.reset();
    game_state.reset();
    dialogue.reset();
    audio.reset();
    inventory.reset();
    hud.reset();
    fps.reset();
    game_assets.reset();
    rom_provider.reset();
    default_assets.reset();
    graphics.reset();
}
