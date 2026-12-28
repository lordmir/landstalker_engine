// equipment_test: the inventory menu (InventoryMenu over InventoryModel) on a ROM or an assets
// archive, drawn in a window as it fades in and out, with its use message, and the player's palettes
// for the gear chosen. With an archive, also that the menu can't be made without each of the files
// it is drawn from (or with one of its palettes the wrong size), or with gear on its Equip screen
// that has no colours for the player, the error naming the file. The use message's layout in the
// menu's textbox (DialogueBox's menu layout) against the game's, and that it draws no frame of its
// own, (M0) the in-game box's sprite mask, and the in-game box faded whole under a fade of all 64
// colours, its text too (CheckTextboxFade). Run from build/ (for the engine's fonts in assets/), with SDL_VIDEO_DRIVER=dummy for no
// window on screen:
//
//   equipment_test ROM_OR_ARCHIVE
#include "ArchiveOverlay.h"
#include "DefaultAssets.h"
#include "DialogueBox.h"
#include "Hud.h"
#include "InventoryMenu.h"
#include "Palette.h"
#include "SoundIds.h"

#include "Check.h"

#include <cstdio>
#include <cstring>
#include <map>
#include <optional>

constexpr int SCALE = Graphics::UNITS_PER_GAME_PIXEL;

// What was drawn, read back from an offscreen target (nothing is shown)
struct Snapshot
{
    int width = 0, height = 0;
    std::vector<uint32_t> pixels;
    uint32_t At(int x, int y) const { return pixels[static_cast<std::size_t>(y * width + x)]; }
};
static constexpr uint32_t MAGENTA = 0xFFFF00FF; // The target's colour before drawing (ABGR in memory: RGBA32)

template <class F> static Snapshot Draw(Graphics& graphics, F draw)
{
    SDL_Renderer* renderer = graphics.GetRenderer();
    Snapshot shot{static_cast<int>(graphics.GetWholeWidth()), static_cast<int>(graphics.GetWholeHeight()), {}};
    SDL_Texture* target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, shot.width, shot.height);
    SDL_Texture* previous = SDL_GetRenderTarget(renderer);
    SDL_SetRenderTarget(renderer, target);
    SDL_SetRenderDrawColor(renderer, 255, 0, 255, 255);
    SDL_RenderClear(renderer);
    draw(renderer);
    SDL_Surface* read = SDL_RenderReadPixels(renderer, nullptr);
    SDL_SetRenderTarget(renderer, previous);
    SDL_DestroyTexture(target);
    SDL_Surface* rgba = read ? SDL_ConvertSurface(read, SDL_PIXELFORMAT_RGBA32) : nullptr;
    if (rgba)
    {
        shot.pixels.resize(static_cast<std::size_t>(shot.width * shot.height));
        for (int y = 0; y < std::min(shot.height, rgba->h); ++y)
        {
            std::memcpy(&shot.pixels[static_cast<std::size_t>(y * shot.width)], static_cast<const uint8_t*>(rgba->pixels) + y * rgba->pitch,
                        static_cast<std::size_t>(std::min(shot.width, rgba->w)) * 4);
        }
    }
    SDL_DestroySurface(rgba);
    SDL_DestroySurface(read);
    CHECK_MSG(!shot.pixels.empty(), std::string("drawn and read back (") + SDL_GetError() + ")");
    return shot;
}

// What the menu is drawn with besides the assets: a window, the fonts and the HUD's tiles and colours
struct MenuParts
{
    std::shared_ptr<Graphics> graphics;
    DefaultAssets fonts;
    std::shared_ptr<const TextFont> main_font;
    std::shared_ptr<Texture> tiles;
    std::shared_ptr<Palette> palette;

    explicit MenuParts(const AssetSource& assets)
        : graphics(std::make_shared<Graphics>(640, 448, "Equipment test")), fonts(LoadDefaultAssets(ENGINE_ASSETS_DIR))
    {
        assets.GetTextEncoding().MergeMainFont(fonts.main_font, assets.GetTileImages("MainFont"));
        assets.GetTextEncoding().MergeMenuFont(fonts.menu_font, assets.GetTileImages("MenuFont"));
        main_font = std::make_shared<const TextFont>(fonts.main_font);
        tiles = std::make_shared<Texture>(graphics, assets.GetTileImages("StatusBarGfx").Pack(), 8, 8, 4);
        palette = std::make_shared<Palette>(assets.GetPalette("StatusBarPal"), 10, true);
    }

    std::unique_ptr<InventoryMenu> MakeMenu(std::shared_ptr<const AssetSource> assets) const
    {
        return std::make_unique<InventoryMenu>(graphics, std::move(assets), fonts.menu_font, main_font, tiles, palette);
    }
};

// The use message's box against the game's two (LoadTextboxTilemap and the printer, which pick by
// whether a menu is open): in game pixels from the box's top left
static void CheckMessageLayout(std::shared_ptr<const AssetSource> assets)
{
    using Layout = DialogueBox::Layout;
    const MenuParts parts(*assets);
    const auto make = [&](Layout layout)
    {
        auto box = std::make_unique<DialogueBox>(parts.graphics, assets, parts.main_font, parts.tiles, parts.palette, 0.0f, 0.0f,
                                                 static_cast<float>(SCALE), layout);
        box->SetAdvanceKeys({});
        return box;
    };
    // The continue arrow is a sprite at screen (288, 200) in both (_updateContinueArrow: VDP
    // ($1A0, $148)): 40px into the in-game box, whose top is at the raster split on line 160, 24px
    // into the menus', on line 176 (SetTextboxHInt). In-game: TextBoxTilemap's 8 rows, 3 lines.
    const auto game = make(Layout::DIALOGUE);
    const auto& in_game = game->GetTextArea();
    CHECK(in_game.x == 16 && in_game.y == 8 && in_game.columns == 36 && in_game.lines == 3);
    CHECK(in_game.arrow_x == 288 && in_game.arrow_y == 200 - 160);
    // In menus: InventoryTextBoxTilemap's 6 rows (LoadTextboxTilemap: d7 = 5), a 320x48 box at the
    // foot of the 224-line screen, its glyph buffer 2 lines ($900 words: ClearTextboxTiles), from
    // the same column 2, row 1
    const auto menu = make(Layout::MENU);
    const auto& in_menu = menu->GetTextArea();
    CHECK(menu->GetWidthPixels() == 320 * SCALE && menu->GetHeightPixels() == 48 * SCALE && 224 - 48 == 176);
    CHECK(in_menu.x == 16 && in_menu.y == 8 && in_menu.columns == 36 && in_menu.lines == 2);
    CHECK(in_menu.arrow_x == 288 && in_menu.arrow_y == 200 - 176);
    // (M0) The textbox's sprite mask (the rules' TextboxSpriteMaskY: TextBoxSprites' sprite 4 at VDP
    // Y $121, line 161): none before the box is up; in-game one line into the box, whose top is on
    // line 160; none in the menus' layout, box up or not
    CHECK(!game->GetSpriteMaskTop(224) && !menu->GetSpriteMaskTop(224));
    for (DialogueBox* box : {game.get(), menu.get()})
    {
        box->GetPrinter().LoadTextboxGraphics();
        while (box->GetPrinter().Step({}))
        {
        }
    }
    CHECK(game->GetPrinter().BoxVisible() && menu->GetPrinter().BoxVisible());
    CHECK(game->GetSpriteMaskTop(224) == std::optional<float>(static_cast<float>((161 - 160) * SCALE)));
    CHECK(!menu->GetSpriteMaskTop(224));

    // Printed frame for frame alike but for the scrolls: the menus' box scrolls on its third line,
    // eight frames of 2px (ScrollTextboxUp), the in-game box on its fourth (_newLine: past $20, $30)
    const auto text = [](int lines, bool prompt)
    {
        GameText out;
        for (int line = 0; line < lines; ++line)
        {
            if (line) out.push_back(TextChar::Ctrl(TextChar::Control::NEWLINE));
            for (const char32_t ch : std::u32string(U"12 34"))
            {
                out.push_back(TextChar::Char(ch));
            }
        }
        if (prompt) out.push_back(TextChar::Ctrl(TextChar::Control::CONTINUE_PROMPT));
        return out;
    };
    const auto frames = [&](Layout layout, int lines)
    {
        const auto box = make(layout);
        box->DisplayText(text(lines, false));
        int n = 0;
        for (; n < 1000 && !box->IsIdle(); ++n) box->OnTick(0);
        return n;
    };
    for (int lines = 1; lines <= 2; ++lines)
    {
        CHECK_EQ(frames(Layout::MENU, lines), frames(Layout::DIALOGUE, lines));
    }
    CHECK_EQ(frames(Layout::MENU, 3), frames(Layout::DIALOGUE, 3) + 8);
    CHECK_EQ(frames(Layout::MENU, 4), frames(Layout::DIALOGUE, 4) + 8);

    // Drawn: in-game its frame and the text; in a menu the text area only (the menu's textbox
    // being the frame), the arrow in it
    const auto drawn = [&](Layout layout)
    {
        const auto box = make(layout);
        box->DisplayText(text(2, true));
        for (int n = 0; n < 100; ++n) box->OnTick(0);
        return Draw(*parts.graphics, [&](SDL_Renderer* renderer) { box->Draw(renderer); });
    };
    const auto outside = [&](const Snapshot& shot, const DialogueBox::TextArea& area)
    {
        int drawn_outside = 0, drawn_inside = 0;
        for (int y = 0; y < shot.height; ++y)
        {
            for (int x = 0; x < shot.width; ++x)
            {
                const bool inside = x >= area.x * SCALE && x < (area.x + area.columns * 8) * SCALE &&
                                    y >= area.y * SCALE && y < (area.y + area.lines * 16) * SCALE;
                if (shot.At(x, y) != MAGENTA) ++(inside ? drawn_inside : drawn_outside);
            }
        }
        return std::pair{drawn_outside, drawn_inside};
    };
    const Snapshot game_shot = drawn(Layout::DIALOGUE), menu_shot = drawn(Layout::MENU);
    if (game_shot.pixels.empty() || menu_shot.pixels.empty()) return;
    const auto [game_frame, game_text] = outside(game_shot, in_game);
    const auto [menu_frame, menu_text] = outside(menu_shot, in_menu);
    CHECK_MSG(game_frame > 0 && game_text > 0, "the in-game box draws its frame");
    CHECK_MSG(menu_frame == 0, "the menus' box draws nothing outside its text area: " + std::to_string(menu_frame) + " pixels");
    CHECK_MSG(menu_text == in_menu.columns * 8 * in_menu.lines * 16 * SCALE * SCALE, "the menus' text area drawn whole");
}

// The in-game textbox under a fade of all 64 colours (FadeToBlack's: the inn's, the box still up,
// HandleInnStay_2): the box is the window plane's, its frame and its text in palette line 3
// (LoadTextboxTilemap's $6000), its arrows sprites, so every pixel of it fades. main.cpp gives the
// status bar's colours to the HUD (whose tiles the frame is drawn from) and to the box alike
// (session_sprites::ApplyColourState); here so too: each pixel drawn at a level is its colour at
// level 0 that many steps darker (DarkenColour), black at 7, and as it was once the fade is over.
static void CheckTextboxFade(std::shared_ptr<const AssetSource> assets)
{
    const MenuParts parts(*assets);
    Hud hud(parts.tiles, parts.palette);
    auto box = std::make_unique<DialogueBox>(parts.graphics, assets, parts.main_font, parts.tiles, parts.palette, 0.0f, 0.0f,
                                             static_cast<float>(SCALE), DialogueBox::Layout::DIALOGUE);
    box->SetAdvanceKeys({});
    GameText text;
    for (const char32_t ch : std::u32string(U"Rest well"))
    {
        text.push_back(TextChar::Char(ch));
    }
    text.push_back(TextChar::Ctrl(TextChar::Control::CONTINUE_PROMPT));
    box->DisplayText(text);
    // Printed, and the continue prompt's arrow (a sprite, in the same colours) blinking on
    int ticks = 0;
    for (; ticks < 300 && !(box->GetPrinter().ContinueArrowVisible() && ticks >= 100); ++ticks) box->OnTick(0);
    CHECK_MSG(box->GetPrinter().ContinueArrowVisible(), "the continue prompt's arrow shows");
    const auto shot = [&](int level)
    {
        hud.ShowEffect({}, level);
        box->ShowEffect({}, level);
        return Draw(*parts.graphics, [&](SDL_Renderer* renderer) { box->Draw(renderer); });
    };
    const auto genesis = [](uint32_t pixel)
    {
        return Palette::SdlColourToGenesis(SDL_Color{static_cast<uint8_t>(pixel), static_cast<uint8_t>(pixel >> 8),
                                                     static_cast<uint8_t>(pixel >> 16), 255});
    };
    const Snapshot lit = shot(0);
    if (lit.pixels.empty()) return;
    const auto area = box->GetTextArea();
    for (const int level : {3, 7})
    {
        const Snapshot faded = shot(level);
        if (faded.pixels.size() != lit.pixels.size()) return;
        int drawn = 0, wrong = 0, wrong_text = 0, text_lit = 0;
        for (int y = 0; y < lit.height; ++y)
        {
            for (int x = 0; x < lit.width; ++x)
            {
                const uint32_t was = lit.At(x, y);
                if (was == MAGENTA)
                {
                    continue;
                }
                ++drawn;
                const bool in_text = x >= area.x * SCALE && x < (area.x + area.columns * 8) * SCALE &&
                                     y >= area.y * SCALE && y < (area.y + area.lines * 16) * SCALE;
                const uint16_t expected = Palette::Shade(genesis(was), level);
                const bool right = faded.At(x, y) != MAGENTA && genesis(faded.At(x, y)) == expected;
                wrong += right ? 0 : 1;
                wrong_text += !right && in_text ? 1 : 0;
                text_lit += in_text && genesis(was) != 0 ? 1 : 0;
            }
        }
        CHECK_MSG(drawn > 0 && text_lit > 0, "the box and its text drawn");
        CHECK_MSG(wrong == 0, "a fade of 64 colours, level " + std::to_string(level) + ": the box's every pixel faded (" +
                                  std::to_string(wrong) + " of " + std::to_string(drawn) + " not, " + std::to_string(wrong_text) +
                                  " of them in the text area)");
    }
    const Snapshot again = shot(0);
    CHECK_MSG(again.pixels == lit.pixels, "the fade over, the box as it was");
}

static void Check(std::shared_ptr<const AssetSource> assets)
{
    const MenuParts parts(*assets);
    const auto owned = parts.MakeMenu(assets);
    InventoryMenu& menu = *owned;
    menu.SetTop(96);
    SDL_Renderer* renderer = parts.graphics->GetRenderer();

    // Everything carried once, Detox Grass (18) used up, nothing equipped
    std::map<uint16_t, int> stock;
    for (const uint8_t id : assets->GetInventoryItems())
    {
        stock[id] = id == 18 ? 0 : 1;
    }
    const auto layout = assets->GetEquipInventoryLayout();
    for (const uint8_t id : layout)
    {
        if (!(id & InventoryModel::EQUIP_NOTHING)) stock[id] = 1;
    }
    MenuState state;
    state.quantity = [&stock](uint16_t id) {
        const auto found = stock.find(id);
        return found != stock.end() ? found->second : MenuState::NEVER_CARRIED;
    };
    // A press, then let go until any move or redraw is over; the first sound it started (some
    // come a few frames after the press)
    const auto tap = [&](Joypad pad)
    {
        std::vector<int> sounds = menu.Tick(pad);
        for (int n = 0; n < 16; ++n)
        {
            const std::vector<int> more = menu.Tick({});
            sounds.insert(sounds.end(), more.begin(), more.end());
        }
        return sounds.empty() ? 0 : sounds.front();
    };
    const Joypad right{.right = true}, down{.down = true};
    const Joypad confirm{.a = true}, cancel{.b = true};

    // In: drawn darkening as it fades
    menu.Open(state);
    for (int n = 0; n < InventoryModel::FADE_FRAMES; ++n)
    {
        menu.Tick({});
        if (n == 10)
        {
            CHECK(menu.GetModel().GetDarkness() == 3);
            menu.Draw(renderer);
        }
    }
    CHECK(menu.GetModel().GetPhase() == InventoryModel::Phase::PROMPT);
    tap({});
    tap(right);
    menu.Draw(renderer);
    // The gear in the third column of each row (US: the Magic Sword, Steel Breast, Pegasus Boots
    // and Life Ring... as the release has them)
    CHECK(tap(confirm) == SoundIds::SND_MENU_OPEN);
    tap(right);
    tap(right);
    CHECK(tap(confirm) == SoundIds::SND_CURSOR_SELECT);
    tap(down);
    CHECK(tap(Joypad{.c = true}) == SoundIds::SND_CURSOR_SELECT);
    tap(down);
    tap(confirm);
    tap(down);
    tap(confirm);
    menu.Draw(renderer);
    CHECK(tap(cancel) == 0);
    for (int n = 0; n < InventoryModel::FADE_FRAMES; ++n) menu.Tick({});
    CHECK(!menu.IsOpen());
    const auto chosen = menu.TakeResult();
    CHECK(chosen.has_value());
    if (!chosen) return;
    for (int row = 0; row < InventoryModel::EQUIP_ROWS; ++row)
    {
        CHECK(chosen->equipped[static_cast<std::size_t>(row)] == layout[static_cast<std::size_t>(row * 5 + 2)]);
    }
    CHECK(!chosen->used_item);
    // The sword and armour's colours
    const auto sword = static_cast<uint8_t>(chosen->equipped[0].value_or(0));
    const auto armour = static_cast<uint8_t>(chosen->equipped[1].value_or(0));
    CHECK(sword == 3 && armour == 10);
    const auto colours = assets->GetPlayerPalette(sword, armour);
    CHECK(colours[13] == assets->GetPalette("SwordPalSwaps_2")[0]);
    CHECK(colours[11] == assets->GetPalette("ArmourPalSwaps_2")[0]);

    // Use: Detox Grass used up buzzes; the first item is used, its message printed and answered
    state.equipped = chosen->equipped;
    menu.Open(state);
    for (int n = 0; n < InventoryModel::FADE_FRAMES; ++n) menu.Tick({});
    tap({});
    CHECK(tap(confirm) == SoundIds::SND_MENU_OPEN);
    const auto& items = menu.GetModel().GetUseItems();
    const auto used_up = std::find_if(items.begin(), items.end(), [](const auto& item) { return item.id == 18; });
    CHECK(used_up != items.end() && used_up->quantity == 0);
    menu.Draw(renderer);
    CHECK(!items.empty() && menu.GetModel().GetSelected() == 0);
    if (items.empty()) return;
    const uint16_t first = items.front().id;
    // Chosen: the cursor redrawn, then the textbox cleared (ItemMenuSelect's _clearTextbox: the
    // prompt's text and pointer gone), the menu's own textbox, empty, until the message prints
    std::vector<int> select = menu.Tick(confirm);
    Snapshot cleared;
    for (int n = 0; n < 16; ++n)
    {
        if (cleared.pixels.empty() && !menu.GetModel().IsPromptShown())
        {
            cleared = Draw(*parts.graphics, [&](SDL_Renderer* r) { menu.Draw(r); });
        }
        const std::vector<int> more = menu.Tick({});
        select.insert(select.end(), more.begin(), more.end());
    }
    CHECK(!cleared.pixels.empty());
    CHECK(!select.empty() && select.front() == SoundIds::SND_CURSOR_SELECT);
    CHECK(menu.GetModel().GetPhase() == InventoryModel::Phase::MESSAGE);
    // The textbox: 48 lines at the foot of the view, its text area (16, 8) in from the left of the
    // middle 320 pixels, 288x32
    const int box_top = (cleared.height / SCALE - 48) * SCALE;
    const int area_left = (std::max(0, (cleared.width / SCALE - 320) / 2) + 16) * SCALE;
    const auto in_area = [&](int x, int y)
    {
        return x >= area_left && x < area_left + 288 * SCALE && y >= box_top + 8 * SCALE && y < box_top + 40 * SCALE;
    };
    if (!cleared.pixels.empty())
    {
        int printed = 0;
        for (int y = box_top + 8 * SCALE; y < box_top + 40 * SCALE; ++y)
        {
            for (int x = area_left; x < area_left + 288 * SCALE; ++x)
            {
                printed += cleared.At(x, y) != cleared.At(area_left, box_top + 8 * SCALE);
            }
        }
        CHECK_MSG(printed == 0, "the textbox cleared for the message: " + std::to_string(printed) + " pixels left");
    }
    // Printed into it, then answered on its continue prompt, then let go: the textbox around the
    // text area as it was, with no frame of the message's own
    const auto answer = [&](Joypad button, bool look)
    {
        int frames = 0;
        bool looked = false;
        for (; frames < 2000 && menu.GetModel().GetPhase() == InventoryModel::Phase::MESSAGE; ++frames)
        {
            menu.Tick(frames % 40 == 39 ? button : Joypad{});
            // Printed, waiting on its prompt (answered on the next frame)
            if (look && frames == 38 && !cleared.pixels.empty())
            {
                looked = true;
                const Snapshot message = Draw(*parts.graphics, [&](SDL_Renderer* r) { menu.Draw(r); });
                int changed = 0, printed = 0;
                for (int y = box_top; y < message.height && !message.pixels.empty(); ++y)
                {
                    for (int x = 0; x < message.width; ++x)
                    {
                        if (message.At(x, y) != cleared.At(x, y)) ++(in_area(x, y) ? printed : changed);
                    }
                }
                CHECK_MSG(changed == 0, "the message changes nothing of the textbox but its text area: " + std::to_string(changed) + " pixels");
                CHECK_MSG(printed > 0, "the message printed in the textbox's text area");
            }
        }
        CHECK(looked || !look);
        CHECK(menu.GetModel().GetPhase() == InventoryModel::Phase::CLOSING);
        for (int n = 0; n < InventoryModel::FADE_FRAMES; ++n) menu.Tick({});
        const auto used = menu.TakeResult();
        CHECK(used && used->used_item == first && used->equipped == chosen->equipped);
        return frames;
    };
    // Any of A, B and C answers it, the message taking as long
    const int frames = answer(confirm, true);
    for (const Joypad button : {Joypad{.b = true}, Joypad{.c = true}})
    {
        menu.Open(state);
        for (int n = 0; n < InventoryModel::FADE_FRAMES; ++n) menu.Tick({});
        tap({});
        tap(confirm);
        CHECK(tap(confirm) == SoundIds::SND_CURSOR_SELECT);
        CHECK_EQ(answer(button, false), frames);
    }
}

// The menu refuses an archive without each of the files it is drawn from, naming the file
static void CheckRefusals(const std::filesystem::path& zip)
{
    const auto whole = ArchiveOverlay::Open(zip);
    const MenuParts parts(*whole);
    const auto refused = [&](ArchiveOverlay::Changes changes, const std::string& file)
    {
        const std::string error = Thrown([&] { parts.MakeMenu(ArchiveOverlay::Open(zip, std::move(changes))); });
        CHECK_MSG(!error.empty() && error.find(file) != std::string::npos, "the menu refused, naming " + file + " (\"" + error + "\")");
    };
    for (const std::string file : {"entities/inventory.bin", "entities/equip_inventory.bin", "graphics/palettes/InvItemPal.yaml",
             "graphics/palettes/InvPalette1.yaml", "graphics/palettes/InvPalette2_GreyedOut.yaml",
             "graphics/tilemaps/InvScreenTilemap.csv", "graphics/tilemaps/InventoryTextBoxTilemap.csv"})
    {
        refused({{file, std::nullopt}}, file);
    }
    for (const std::string tiles : {"MenuCursor2BPP", "ArrowGraphic2BPP", "RightArrowGfx"})
    {
        refused({{"graphics/tilesets/" + tiles + ".png", std::nullopt}}, tiles);
        refused({{"graphics/tilesets/" + tiles + ".yaml", std::nullopt}}, tiles);
    }
    // A textbox with no text area for the use messages (none of the glyph buffer's tiles)
    refused({{"graphics/tilemaps/InventoryTextBoxTilemap.csv",
              "0,1716,0,0\n0x0000,0x0001,0x0002,0x0801,0x0000\n0x0000,0x0003,0x0002,0x0803,0x0000\n"
              "0x1000,0x1001,0x1002,0x1801,0x1000\n"}},
            "InventoryTextBoxTilemap");
    const std::string seven = "colours: [\"#000000\", \"#000048\", \"#002490\", \"#B4FCFC\", \"#002490\", \"#00006C\", \"#00006C\"]\n";
    refused({{"graphics/palettes/InvPalette1.yaml", seven}}, "InvPalette1");
    refused({{"graphics/palettes/InvItemPal.yaml", seven}}, "InvItemPal");
    refused({{"graphics/palettes/InvPalette2_GreyedOut.yaml", seven}}, "InvPalette2_GreyedOut");
    // A sword or armour the Equip screen offers but has no colours for (the release's equipment.yaml
    // less the last entries of its lists): refused, naming both files
    const std::string defence = "armour_defence: {default: 0x100, items: {9: 0xE6, 10: 0xCC, 11: 0xB3, 12: 0x80}}\n";
    for (const std::string lists : {"sword_palette_items: [0, 1, 3, 2]\narmour_palette_items: [0, 9, 10, 11, 12, 0]\n",
                                    "sword_palette_items: [0, 1, 3, 2, 4, 5]\narmour_palette_items: [0, 9, 10, 11]\n"})
    {
        const std::string error = Thrown([&] { parts.MakeMenu(ArchiveOverlay::Open(zip, {{"entities/equipment.yaml", defence + lists}})); });
        CHECK_MSG(error.find("equip_inventory.bin") != std::string::npos && error.find("equipment.yaml") != std::string::npos,
                  "gear without colours refused, naming both files (\"" + error + "\")");
    }
    CHECK_MSG(Thrown([&] { parts.MakeMenu(whole); }).empty(), "the whole archive's menu is made");
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        std::fprintf(stderr, "usage: %s ROM_OR_ARCHIVE\n", argv[0]);
        return 2;
    }
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 2;
    }
    CheckMessageLayout(OpenAssetSource(argv[1]));
    CheckTextboxFade(OpenAssetSource(argv[1]));
    Check(OpenAssetSource(argv[1]));
    if (ZipFiles::IsZipFile(argv[1]))
    {
        CheckRefusals(argv[1]);
    }
    SDL_Quit();
    std::printf("%d checks passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
