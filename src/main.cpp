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

#include "Graphics.h"
#include "Timer.h"
#include "VarWidthFont.h"
#include "Keyboard.h"
#include "Palette.h"
#include "TextBox.h"
#include "FpsBox.h"
#include "HudDemo.h"
#include "AssetSource.h"
#include "DialogueBox.h"
#include "RomProvider.h"
#include "DefaultAssets.h"
#include "GameText.h"
#include "EntityPlacement.h"
#include "RoomView.h"

std::shared_ptr<Graphics> graphics;
std::unique_ptr<DefaultAssets> default_assets;
std::vector<std::shared_ptr<IDrawable>> drawables;
std::shared_ptr<TextBox> fps;
std::shared_ptr<Hud> hud;
std::shared_ptr<DialogueBox> dialogue;
std::shared_ptr<const AssetSource> game_assets;
std::shared_ptr<RoomView> room_view;
uint16_t current_room = 0;

// The player's sprite, drawn in each room shown
struct PlayerGraphics
{
    SpriteSheet sheet;
    std::array<uint16_t, 16> palette{};
};
std::optional<PlayerGraphics> player;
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

// Show a room, named in the window title. A room that can't be shown is logged, named as such in
// the title, and leaves the view empty: one bad room in a ROM hack or an edited archive shouldn't
// stop the rest from being viewed.
// The player's sprite and palette, or nothing (logged) if the source hasn't got them: rooms still show
static std::optional<PlayerGraphics> LoadPlayer(const AssetSource& assets)
{
    try
    {
        auto sheet = assets.GetSprite(PLAYER_SPRITE);
        const auto palette = assets.GetPlayerPalette();
        if (!sheet || !palette)
        {
            SDL_Log("No player to show: the assets have no %s", sheet ? "player palette" : "sprites");
            return std::nullopt;
        }
        if (sheet->animations.empty() || sheet->animations.front().empty())
        {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "No player to show: the player's sprite has no animations");
            return std::nullopt;
        }
        return PlayerGraphics{std::move(*sheet), *palette};
    }
    catch (const std::exception& e)
    {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "No player to show: %s", e.what());
        return std::nullopt;
    }
}

// Stand the player somewhere sensible in the room (see FindPlayerStart), and centre the view on them
static void PlacePlayer(RoomView& view, const PlayerGraphics& player_graphics, const RoomGraphics& room)
{
    const EntityPosition position = FindPlayerStart(room);
    // Standing still: the first frame of the idle animation for the way the player faces. The
    // game has one for facing away from the camera (animation 0) and one for facing it (1), and
    // mirrors them for the other two directions (playeranim.asm).
    const bool towards_camera = position.facing == Facing::SOUTH_EAST || position.facing == Facing::SOUTH_WEST;
    const bool mirrored = position.facing == Facing::SOUTH_EAST || position.facing == Facing::NORTH_WEST;
    const auto& animations = player_graphics.sheet.animations;
    const auto& animation = animations[towards_camera && animations.size() > 1 && !animations[1].empty() ? 1 : 0];
    const PixelPosition anchor = GetEntityAnchor(room.map, position);
    const bool high_priority = IsSpriteHighPriority(room.map, position);
    view.SetSprite(player_graphics.sheet, animation.front(), mirrored, player_graphics.palette, anchor, high_priority);
    // On the player's middle rather than their feet: about one level up
    view.CentreOn(anchor.x, anchor.y - 16);
    SDL_Log("Player at (%d, %d), z %d, %s priority", position.x, position.y, position.z, high_priority ? "high" : "low");
}

static void ShowRoom(RoomView& view, const AssetSource& assets, const std::optional<PlayerGraphics>& player_graphics, uint16_t index)
{
    std::string title;
    try
    {
        const RoomGraphics room = assets.GetRoom(index);
        view.SetRoom(room);
        if (player_graphics)
        {
            PlacePlayer(view, *player_graphics, room);
        }
        // e.g. "Verla Mine/B1F/240 Revolving Spiked Ball Room (Map327)"
        title = std::string(PROJECT_NAME) + " - " + room.info.display_name + " (" +
            (room.info.display_name == room.info.name ? "" : room.info.name + ", ") + room.info.map + ")";
        SDL_Log("Showing room %u: %s, %s (%s)", index, room.info.name.c_str(), room.info.map.c_str(), room.info.display_name.c_str());
    }
    catch (const std::exception& e)
    {
        view.Clear();
        title = std::string(PROJECT_NAME) + " - room " + std::to_string(index) + " can't be shown";
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Unable to show room %u: %s", index, e.what());
    }
    SDL_SetWindowTitle(graphics->GetWindow(), title.c_str());
}

// Step through the rooms, wrapping round at either end
static void ChangeRoom(int step)
{
    if (!room_view || !game_assets || game_assets->GetRoomCount() == 0)
    {
        return;
    }
    const int count = static_cast<int>(game_assets->GetRoomCount());
    current_room = static_cast<uint16_t>(((current_room + step) % count + count) % count);
    ShowRoom(*room_view, *game_assets, player, current_room);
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
    ui_pal->SetSdlColour(15, {0, 0, 0, 0}); // Make index 15 fully transparent
    ui_tiles->SetColours(ui_pal->GetSdlColours());
    menu_font->SetColours(ui_pal->GetSdlColours());

    // As tall as the menu font: 8px, or 16px with room for accents in the French and German fonts
    auto new_fps = std::make_shared<FpsBox>(ui_tiles, ui_pal, menu_font, 0, 0, 128, menu_font->GetCharHeight() * 2);
    const int hud_width = static_cast<int>(graphics->GetWidth()) - static_cast<int>(new_fps->GetExternalWidthPixels()) - 32;
    auto new_hud = std::make_shared<HudDemo>(ui_tiles, ui_pal, 0, 0, static_cast<unsigned int>(std::max(hud_width, 0)), 8);
    // The FPS counter goes right of the HUD, or below it at the right if the window is too narrow
    // for both (the HUD widens itself to fit its contents)
    if (new_hud->GetExternalWidthPixels() + new_fps->GetExternalWidthPixels() <= graphics->GetWidth())
    {
        new_fps->SetX(new_hud->GetExternalWidthPixels());
    }
    else
    {
        new_fps->SetX(graphics->GetWidth() - new_fps->GetExternalWidthPixels());
        new_fps->SetY(new_hud->GetExternalHeightPixels());
    }

    // The textbox sits at the bottom of the screen, as in the game
    auto new_dialogue = std::make_shared<DialogueBox>(graphics, assets, main_font, ui_tiles, ui_pal);
    new_dialogue->SetPosition((graphics->GetWidth() - new_dialogue->GetWidthPixels()) / 2,
        graphics->GetHeight() - new_dialogue->GetHeightPixels());
    QueueDemoScript(*new_dialogue, *assets);

    // The room fills the window, under everything else. An assets archive made before rooms were
    // added has none: the rest still works.
    std::shared_ptr<RoomView> new_room_view;
    std::optional<PlayerGraphics> new_player;
    uint16_t new_room = 0;
    if (assets->GetRoomCount() > 0)
    {
        new_room_view = std::make_shared<RoomView>(graphics);
        new_player = LoadPlayer(*assets);
        new_room = static_cast<uint16_t>(std::min<std::size_t>(DEMO_ROOM, assets->GetRoomCount() - 1));
        ShowRoom(*new_room_view, *assets, new_player, new_room);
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

    // Only replace the (empty) state once everything has loaded
    fps = new_fps;
    hud = new_hud;
    dialogue = new_dialogue;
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
        if(event->type == SDL_EVENT_KEY_DOWN && keycode == SDLK_ESCAPE)
        {
            return SDL_APP_SUCCESS;
        }
        if (event->type == SDL_EVENT_KEY_DOWN && keycode == SDLK_O && (event->key.mod & SDL_KMOD_CTRL) && !event->key.repeat)
        {
            // Change ROM
            rom_provider->Change();
            return SDL_APP_CONTINUE;
        }
        if (event->type == SDL_EVENT_KEY_DOWN && room_view && !(event->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)))
        {
            // Room viewer: Page Up/Down step through the rooms, 1 and 2 show or hide the
            // background and foreground layers (the arrow keys scroll: see RoomView)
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
    if (const auto result = UpdateRom(); result != SDL_APP_CONTINUE)
    {
        return result;
    }
    if (!dialogue)
    {
        // No ROM yet
        graphics->Render(drawables);
        return SDL_APP_CONTINUE;
    }
    const double delta = Timer::GetDelta();
    std::for_each(drawables.begin(), drawables.end(), [delta](auto& d){ d->OnUpdate(delta); });
    Timer::ProcessTicks([](unsigned int tick_count)
    {
        std::for_each(drawables.begin(), drawables.end(), [tick_count](auto& d){ d->OnTick(tick_count); });
    });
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
    hud.reset();
    fps.reset();
    game_assets.reset();
    rom_provider.reset();
    default_assets.reset();
    graphics.reset();
}
