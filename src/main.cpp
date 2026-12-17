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
#include "HudDemo.h"
#include "InventoryMenu.h"
#include "AssetSource.h"
#include "DialogueBox.h"
#include "RomProvider.h"
#include "DefaultAssets.h"
#include "GameText.h"
#include "EntityPlacement.h"
#include "Player.h"
#include "RoomEntities.h"
#include "RoomSession.h"
#include "RoomView.h"
#include "VirtualPad.h"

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
bool wait_for_jump_release = false;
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

// The room shown first: Verla Mine, B1F
constexpr uint16_t DEMO_ROOM = 240;
std::unique_ptr<RomProvider> rom_provider;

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
        box.Sleep(60);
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
    box.Sleep(60);
}

// The player's sprite and palette, or nothing (logged) if they can't be read: rooms still show
static std::optional<PlayerGraphics> LoadPlayer(const AssetSource& assets)
{
    try
    {
        auto sheet = assets.GetSprite(PLAYER_SPRITE);
        const auto palette = assets.GetPlayerPalette();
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
    data.types = std::shared_ptr<const EntityTypes>(assets, &assets->GetEntityTypes());
    data.rules = std::shared_ptr<const EntitySpawnRules>(assets, &assets->GetEntitySpawnRules());
    data.status_bar = status_bar;
    data.sheets = MakeSpriteSheetLookup(assets, std::move(player_sheet));
    data.log = [](const std::string& message) { SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s", message.c_str()); };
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
        // LoadPlayer checked the player always has a frame to show, and the entities have the
        // frame they spawn in (but maybe not every frame they go on to)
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
        sound->PlayRoomMusic(0xFF);
    }
    const std::string title = std::string(PROJECT_NAME) + " - room " + std::to_string(index) + " can't be shown";
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Unable to show room %u: %s", index, error);
    SDL_SetWindowTitle(graphics->GetWindow(), title.c_str());
}

// Show a room in the view, with its music, named in the window title. Throws if the view can't
// show it.
static void ShowRoomInView(RoomView& view, const RoomGraphics& room, Audio* sound)
{
    view.SetRoom(room);
    if (sound)
    {
        sound->PlayRoomMusic(room.info.bgm);
    }
    // e.g. "Verla Mine/B1F/240 Revolving Spiked Ball Room (Map327)"
    const std::string title = std::string(PROJECT_NAME) + " - " + room.info.display_name + " (" +
        (room.info.display_name == room.info.name ? "" : room.info.name + ", ") + room.info.map + ")";
    SDL_SetWindowTitle(graphics->GetWindow(), title.c_str());
    SDL_Log("Showing room %u: %s, %s (%s)", room.info.index, room.info.name.c_str(), room.info.map.c_str(), room.info.display_name.c_str());
}

// Show a room, with the player standing in it (see FindPlayerStart), ending any room change they
// were in the middle of
static void ShowRoom(RoomView& view, const AssetSource& assets, std::optional<PlayerState>& player_state, uint16_t index, Audio* sound)
{
    view.SetTransition({});
    view.SetBrightness(0);
    try
    {
        RoomGraphics room = assets.GetRoom(index);
        ShowRoomInView(view, room, sound);
        if (player_state)
        {
            player_state->session.Enter(std::move(room));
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
    }
    // Darkened before a new room is shown, so it never shows at full brightness first
    view.SetTransition(session.GetTransition());
    view.SetBrightness(session.GetTransition().Active() ? 0 : session.GetDarkness());
    if (events.error)
    {
        current_room = session.GetRoomIndex();
        ShowNoRoom(view, current_room, events.error->c_str(), sound);
        return;
    }
    if ((events.room_changed || events.doors_opened) && session.GetRoom())
    {
        try
        {
            if (events.room_changed)
            {
                current_room = session.GetRoomIndex();
                ShowRoomInView(view, *session.GetRoom(), sound);
                SetRoomSprites(view, session);
            }
            else
            {
                view.SetRoom(*session.GetRoom()); // The same room, its door open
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

// CheckForMenuOpen applies all four slots together on exit. The room remains loaded.
static void ApplyEquipment(Player::Equipment gear)
{
    const auto old = player->session.GetPlayer().GetEquipment();
    if (old == gear) return;
    player->session.SetEquipment(gear);
    if (old.sword != gear.sword) hud->SetMagicSwordCharge(0);
    if (old.sword == gear.sword && old.armour == gear.armour) return;

    try
    {
        player->graphics.palette = game_assets->GetPlayerPalette(gear.sword, gear.armour);
        room_view->SetPlayerPalette(player->graphics.palette);
    }
    catch (const std::exception& e)
    {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Equipment colours unavailable: %s", e.what());
    }
}

// Step through the rooms, wrapping round at either end
static void ChangeRoom(int step)
{
    if ((inventory && inventory->IsOpen()) || !room_view || room_view->PreviewingEffect() || !game_assets || game_assets->GetRoomCount() == 0)
    {
        return;
    }
    const int count = static_cast<int>(game_assets->GetRoomCount());
    current_room = static_cast<uint16_t>(((current_room + step) % count + count) % count);
    ShowRoom(*room_view, *game_assets, player, current_room, audio.get());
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

// Set everything up from the ROM or assets archive at path; throws if it can't be used
static void Init(const std::filesystem::path& path)
{
    auto assets = OpenAssetSource(path);
    SDL_Log("Loading assets from: %s", assets->GetDescription().c_str());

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
    auto new_hud = std::make_shared<HudDemo>(ui_tiles, ui_pal, 0, 0, 0, 8);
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
        if (auto player_graphics = LoadPlayer(*assets))
        {
            try
            {
                // The player's sheet, under its sprite id, in the player's palette
                new_room_view->SetSpriteSheet(PLAYER_SPRITE, player_graphics->sheet);
                new_room_view->SetPlayerPalette(player_graphics->palette);
                // Rooms the player walks into come from the same assets, and their entities
                std::shared_ptr<const AssetSource> source = assets;
                auto entity_data = LoadEntityData(assets, player_graphics->sheet, status_bar);
                new_player = PlayerState{std::move(*player_graphics),
                    RoomSession([source](uint16_t index) { return source->GetRoom(index); }, std::move(entity_data)), {}};
            }
            catch (const std::exception& e)
            {
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "No player to show: %s", e.what());
            }
        }
        new_room = static_cast<uint16_t>(std::min<std::size_t>(DEMO_ROOM, assets->GetRoomCount() - 1));
        ShowRoom(*new_room_view, *assets, new_player, new_room, new_audio.get());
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
    std::shared_ptr<InventoryMenu> new_inventory;
    if (new_player)
    {
        try
        {
            new_inventory = std::make_shared<InventoryMenu>(graphics, *assets, menu_glyphs, *main_font, ui_tiles);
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
    if (!new_player) advance_buttons |= VirtualPad::A | VirtualPad::B | VirtualPad::C;
    new_dialogue->SetAdvanceInput([advance_buttons]() { return (touch_buttons & advance_buttons) != 0; });

    // Only replace the (empty) state once everything has loaded
    fps = new_fps;
    hud = new_hud;
    inventory = std::move(new_inventory);
    wait_for_jump_release = false;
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
        if (event->type == SDL_EVENT_KEY_DOWN && room_view && !(inventory && inventory->IsOpen()) && !(event->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)))
        {
            if ((event->key.mod & SDL_KMOD_SHIFT) && !event->key.repeat &&
                !room_view->PreviewingEffect() && (!player || !player->session.IsChangingRoom()))
            {
                const auto key = event->key.scancode;
                if ((key >= SDL_SCANCODE_1 && key <= SDL_SCANCODE_0) || key == SDL_SCANCODE_A)
                {
                    const int id = key == SDL_SCANCODE_A ? 10 : key == SDL_SCANCODE_0 ? 0 : key - SDL_SCANCODE_1 + 1;
                    room_view->StartEffect(static_cast<VisualEffect::Id>(id));
                    return SDL_APP_CONTINUE;
                }
            }
            if (room_view->PreviewingEffect())
            {
                return SDL_APP_CONTINUE;
            }
            // Room viewer: Page Up/Down step through the rooms, 1 and 2 show or hide the
            // background and foreground layers, 3 shows or hides the entities the game hides (the
            // arrow keys walk the player: see SDL_AppIterate)
            switch (event->key.scancode)
            {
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
            default:
                break;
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
    if (inventory && inventory->IsOpen())
    {
        fps->OnUpdate(delta);
    }
    else
    {
        std::for_each(drawables.begin(), drawables.end(), [delta](auto& d){ d->OnUpdate(delta); });
    }
    while (const auto command = VirtualPad::TakeCommand())
    {
        ChangeRoom(*command == VirtualPad::Command::PREVIOUS_ROOM ? -1 : 1);
    }
    if (player && room_view)
    {
        // The entities in view are listed as the game frames run (see RoomSession::SetViewSize)
        player->session.SetViewSize(static_cast<int>(room_view->GetViewWidth()), static_cast<int>(room_view->GetViewHeight()));
    }
    Timer::ProcessTicks([](unsigned int tick_count)
    {
        touch_buttons = VirtualPad::TakeButtons();
        Joypad pad = ReadJoypad();
        if (inventory)
        {
            const bool was_open = inventory->IsOpen();
            const int sound = inventory->Tick(pad, !room_view->PreviewingEffect() && !player->session.IsChangingRoom());
            if (was_open || inventory->IsOpen())
            {
                if (!inventory->IsOpen()) ApplyEquipment(inventory->GetEquipment());
                wait_for_jump_release = pad.b;
                if (audio)
                {
                    if (sound) audio->PlayEffect(sound);
                    audio->OnTick();
                }
                return;
            }
            // Closing with B must not also start a jump.
            if (!pad.b) wait_for_jump_release = false;
            if (wait_for_jump_release) pad.b = false;
        }
        if (room_view && room_view->PreviewingEffect())
        {
            const int sound = room_view->TickEffect();
            if (audio)
            {
                if (sound)
                {
                    audio->PlayEffect(sound);
                }
                audio->OnTick();
            }
            return;
        }
        // The game reads the joypad and moves the player once a frame, at 60 frames a second. (It
        // doesn't while text is showing, but the demo dialogue never ends: the player would
        // never move.)
        if (player && room_view)
        {
            player->session.OnTick(pad);
            ApplySessionEvents(*room_view, player->session, audio.get());
        }
        std::for_each(drawables.begin(), drawables.end(), [tick_count](auto& d){ d->OnTick(tick_count); });
        // The frame's VBlank: the next of the sounds queued goes to the driver
        if (audio)
        {
            audio->OnTick();
        }
    });
    if (inventory && inventory->IsOpen())
    {
        graphics->Render({inventory, hud, fps});
        return SDL_APP_CONTINUE;
    }
    if (player && room_view)
    {
        ShowSprites(*room_view, *player);
    }
    if (dialogue->IsIdle())
    {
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
