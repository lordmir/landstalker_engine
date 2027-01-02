// ui_colours_test (T9, T12): the HUD's, the textbox's and the inventory menu's graphics in own colours
// and in true colour, from each release's archive with some of its files replaced in memory
// (tests/ArchiveOverlay.h), drawn by SDL's software renderer under its dummy video driver.
//
// - Every vanilla UI image and the item sheet read as the code's colours alone.
// - StatusBarGfx, the textbox's arrow and the item sheet with one of the code's colours redrawn in own
//   colour 70 (its PNG's PLTE): each pixel that was that colour shows the own one, moved by the fade, the
//   used-up items' grey and the unequipped gear's dim as docs/assets_format.md says, and no other pixel
//   changes; and the same images in rgb. The palette files' own colours over the images'.
// - The rgb cursor.
// - Refused, naming the file: the values, PNGs and keys an image can't have; own colours and rgb in the
//   fonts. (The sprites' and the rooms' images: sprite_colours_read_test.)
//
//   ui_colours_test RELEASE=ARCHIVE...
//
// The archives are the user's (not run by ctest). Run from build/ (the engine's fonts,
// ENGINE_ASSETS_DIR, are the source tree's).
#include "Check.h"

#include "ArchiveOverlay.h"
#include "limits/ImageChanges.h"

#include "AssetSource.h"
#include "DefaultAssets.h"
#include "DialogueBox.h"
#include "FpsBox.h"
#include "FrameParts.h"
#include "Graphics.h"
#include "Hud.h"
#include "IndexedPng.h"
#include "InventoryMenu.h"
#include "NewGame.h"
#include "Palette.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace image_changes;

namespace
{
    // And a palette file's, over it
    constexpr uint32_t LINE_COLOUR = Rgba(0x0B, 0xC5, 0x37);

    using Pixels = std::vector<uint32_t>;

    Pixels Drawn(Graphics& graphics, const std::function<void(SDL_Renderer*)>& draw)
    {
        SDL_Renderer* renderer = graphics.GetRenderer();
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        draw(renderer);
        SDL_Surface* read = SDL_RenderReadPixels(renderer, nullptr);
        SDL_Surface* rgba = read ? SDL_ConvertSurface(read, SDL_PIXELFORMAT_RGBA32) : nullptr;
        SDL_DestroySurface(read);
        Pixels out;
        for (int y = 0; rgba && y < rgba->h; ++y)
        {
            const auto* row = static_cast<const uint8_t*>(rgba->pixels) + static_cast<std::ptrdiff_t>(y) * rgba->pitch;
            for (int x = 0; x < rgba->w; ++x)
            {
                out.push_back(Rgba(row[4 * x], row[4 * x + 1], row[4 * x + 2]));
            }
        }
        SDL_DestroySurface(rgba);
        CHECK_MSG(!out.empty(), "drawn and read back");
        return out;
    }

    // Pairs of a colour before and after
    using Changes = std::map<std::pair<uint32_t, uint32_t>, int>;
    Changes Compare(const Pixels& before, const Pixels& after)
    {
        Changes changes;
        CHECK_MSG(before.size() == after.size(), "frames of a size");
        for (std::size_t i = 0; i < std::min(before.size(), after.size()); ++i)
        {
            if (before[i] != after[i])
            {
                ++changes[{before[i], after[i]}];
            }
        }
        return changes;
    }

    std::string Text(const Changes& changes)
    {
        std::string text;
        for (const auto& [colours, count] : changes)
        {
            char line[64];
            std::snprintf(line, sizeof line, " %08X->%08X x%d", colours.first, colours.second, count);
            text += line;
        }
        return text.empty() ? " none" : text;
    }

    // The pixels that changed are those of the expected pairs, each some
    void CheckChanges(const Changes& changes, const std::vector<std::pair<uint32_t, uint32_t>>& expected, const std::string& what)
    {
        bool ok = changes.size() == expected.size();
        for (const auto& pair : expected)
        {
            ok = ok && changes.count(pair) != 0;
        }
        std::string wanted;
        for (const auto& [from, to] : expected)
        {
            char pair[32];
            std::snprintf(pair, sizeof pair, " %08X->%08X", from, to);
            wanted += pair;
        }
        CHECK_MSG(ok, what + ": changed" + Text(changes) + ", not" + wanted);
    }

    const DefaultAssets& Fonts()
    {
        static const DefaultAssets fonts = LoadDefaultAssets(ENGINE_ASSETS_DIR);
        return fonts;
    }

    // An archive's UI, as main.cpp makes it
    struct Scene
    {
        std::shared_ptr<const AssetSource> assets;
        frame_parts::Ui ui;
        std::shared_ptr<InventoryMenu> menu;
        std::map<uint16_t, int> stock;

        Scene(const std::shared_ptr<Graphics>& graphics, std::shared_ptr<const AssetSource> source)
            : assets(std::move(source)), ui(frame_parts::MakeUi(graphics, assets, Fonts(), MakeNewGame(*assets)))
        {
            menu = frame_parts::MakeInventoryMenu(graphics, assets, ui);
            menu->SetTop(96);
            ui.dialogue->SetAdvanceKeys({});
        }

        Pixels Hud(Graphics& graphics, int level)
        {
            ui.hud->ShowEffect({}, level);
            return Drawn(graphics, [&](SDL_Renderer* renderer) { ui.hud->Draw(renderer); });
        }

        // The box up with its continue prompt's arrow
        Pixels Box(Graphics& graphics, int level)
        {
            DialogueBox& box = *ui.dialogue;
            if (!box.GetPrinter().ContinueArrowVisible())
            {
                box.DisplayText(GameText{TextChar::Char(U'A'), TextChar::Ctrl(TextChar::Control::CONTINUE_PROMPT)});
                for (int n = 0; n < 300 && !box.GetPrinter().ContinueArrowVisible(); ++n)
                {
                    box.OnTick(0);
                }
                CHECK_MSG(box.GetPrinter().ContinueArrowVisible(), "the continue prompt's arrow shows");
            }
            box.ShowEffect({}, level);
            return Drawn(graphics, [&](SDL_Renderer* renderer) { box.Draw(renderer); });
        }

        // The menu's prompt (its pointer shown), its Use screen (every item carried, used up or not) or its
        // Equip screen (nothing worn, so each row's always-available default is), the cursor shown
        enum class Screen { PROMPT, USE, EQUIP };
        Pixels Menu(Graphics& graphics, Screen screen, bool used_up = false)
        {
            stock.clear();
            for (const uint8_t id : assets->GetInventoryItems())
            {
                stock[id] = used_up ? 0 : 1;
            }
            for (const uint8_t id : assets->GetEquipInventoryLayout())
            {
                stock[static_cast<uint16_t>(id & 0x7F)] = 1;
            }
            MenuState state;
            state.quantity = [this](uint16_t id) {
                const auto found = stock.find(id);
                return found != stock.end() ? found->second : MenuState::NEVER_CARRIED;
            };
            const auto tap = [this](Joypad pad) {
                menu->Tick(pad);
                for (int n = 0; n < 16; ++n)
                {
                    menu->Tick({});
                }
            };
            menu->Open(state);
            for (int n = 0; n < InventoryModel::FADE_FRAMES; ++n)
            {
                menu->Tick({});
            }
            tap({});
            if (screen == Screen::EQUIP)
            {
                tap(Joypad{.right = true});
            }
            if (screen != Screen::PROMPT)
            {
                tap(Joypad{.a = true});
            }
            const InventoryModel& model = menu->GetModel();
            CHECK_MSG((model.GetPhase() == InventoryModel::Phase::PROMPT) == (screen == Screen::PROMPT), "the menu's screen shows");
            const auto marked = [&] { return screen == Screen::PROMPT ? model.IsPromptArrowShown() : model.IsCursorShown(); };
            for (int n = 0; n < 64 && !marked(); ++n) // (They blink)
            {
                menu->Tick({});
            }
            CHECK_MSG(marked(), "its pointer or cursor shows");
            const Pixels shown = Drawn(graphics, [this](SDL_Renderer* renderer) { menu->Draw(renderer); });
            for (int n = 0; n < 200 && menu->IsOpen(); ++n)
            {
                menu->Tick(n % 20 == 0 ? Joypad{.b = true} : Joypad{});
            }
            menu->TakeResult();
            return shown;
        }
    };

    using Screen = Scene::Screen;

    class Run
    {
    public:
        Run(std::shared_ptr<Graphics> graphics, std::string release, std::string zip)
            : graphics(std::move(graphics)), release(std::move(release)), zip(std::move(zip)), files(this->zip),
              vanilla(this->graphics, ArchiveOverlay::Open(this->zip))
        {
            item_sheet = SheetFolder();
        }

        void All()
        {
            VanillaImages();
            HudColours();
            Arrow();
            Icons();
            RefusedIcons();
            Cursor();
            Pointer();
            Refusals();
            YesNo();
        }

    private:
        IndexedPng Png(const std::string& path) const { return DecodeIndexedPng(files.ReadRequired(path), path); }

        std::string SheetFolder() const
        {
            // The item sheet's folder, by its sprite's number in its file
            const int id = vanilla.assets->GetEntitySpawnRules().item_sprite;
            for (const std::string& name : files.List("graphics/sprites").value_or(std::vector<std::string>{}))
            {
                const std::string folder = "graphics/sprites/" + name;
                const auto yaml = files.Read(folder + "sheet.yaml");
                if (yaml && std::string(yaml->begin(), yaml->end()).find("sprite_id: " + std::to_string(id) + "\n") != std::string::npos)
                {
                    return folder;
                }
            }
            CHECK_MSG(false, release + ": the item sheet found");
            return {};
        }

        std::shared_ptr<Scene> Made(const ArchiveOverlay::Changes& changes)
        {
            return std::make_shared<Scene>(graphics, ArchiveOverlay::Open(zip, changes));
        }

        std::string Name(const std::string& what) const { return release + ": " + what; }

        void VanillaImages()
        {
            for (const char* name : {"StatusBarGfx", "DownArrowGfx", "RightArrowGfx", "MenuCursor2BPP", "ArrowGraphic2BPP", "MainFont", "MenuFont"})
            {
                const TileImages images = vanilla.assets->GetTileImages(name, AllowedColours::RGB);
                CHECK_MSG(images.colours == ImageColours::SLOTS && images.own.Empty() && images.rgba.empty() && images.PackedBpp() == images.bpp,
                          Name(std::string(name) + " in the code's colours alone"));
                CHECK_MSG(images.tiles == vanilla.assets->GetTileImages(name).tiles, Name(std::string(name) + " the same read either way"));
            }
            const uint8_t item = static_cast<uint8_t>(vanilla.assets->GetEntitySpawnRules().item_sprite);
            const SpriteSheet sheet = vanilla.assets->GetSprite(item);
            CHECK_MSG(sheet.colours == ImageColours::SLOTS && sheet.own.Empty() && sheet.rgba.empty(), Name("the item sheet in the code's colours alone"));
        }

        void HudColours()
        {
            const std::string base = "graphics/tilesets/StatusBarGfx";
            const IndexedPng image = Png(base + ".png");
            constexpr uint8_t WHITE = 11; // StatusBarPal's white, no other colour of the line the same
            const Palette palette(vanilla.assets->ReadPaletteLine("StatusBarPal", 10, 14, "the status bar's palette", true), 10, 14);
            const auto own = Made({{base + ".png", Indexed(Redrawn(image, WHITE, OWN))}});
            const auto rgb = Made({{base + ".png", InRgb(image, palette.GetGenesisColours(), WHITE)},
                                   {base + ".yaml", With(files.ReadText(base + ".yaml"), "colours: rgb")}});
            const auto line = Made({{base + ".png", Indexed(Redrawn(image, WHITE, OWN))},
                                    {"graphics/palettes/StatusBarPal.yaml",
                                     With(files.ReadText("graphics/palettes/StatusBarPal.yaml"), "own_slots: [70]\nown_colours: [\"#0BC537\"]")}});
            for (const int level : {0, 3, -2, 0})
            {
                const std::string at = " at level " + std::to_string(level);
                const uint32_t was = GenesisToRgb(Palette::Shade(palette.GetGenesisColour(WHITE), level));
                const Pixels before = vanilla.Hud(*graphics, level), shown = own->Hud(*graphics, level);
                CheckChanges(Compare(before, shown), {{was, ShadeRgb(OWN_COLOUR, level)}}, Name("StatusBarGfx in an own colour" + at));
                CHECK_MSG(rgb->Hud(*graphics, level) == shown, Name("StatusBarGfx in rgb, the same" + at));
                CheckChanges(Compare(before, line->Hud(*graphics, level)), {{was, ShadeRgb(LINE_COLOUR, level)}},
                             Name("StatusBarPal's own colour over the image's" + at));
                // The textbox's frame is drawn from the HUD's tiles (as they were made: at full brightness)
                if (level == 0)
                {
                    CheckChanges(Compare(vanilla.Box(*graphics, 0), own->Box(*graphics, 0)), {{was, OWN_COLOUR}}, Name("the textbox's frame"));
                }
            }
            CHECK_MSG(own->Hud(*graphics, 7) == vanilla.Hud(*graphics, 7), Name("all black at level 7"));
        }

        void Arrow()
        {
            const std::string base = "graphics/tilesets/DownArrowGfx";
            const IndexedPng image = Png(base + ".png");
            // The colour most of it is in
            std::map<uint8_t, int> count;
            for (const uint8_t value : image.pixels)
            {
                count[value] += value != 0;
            }
            const uint8_t from = std::max_element(count.begin(), count.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
            const Palette palette(vanilla.assets->ReadPaletteLine("StatusBarPal", 10, 14, "the status bar's palette", true), 10, 14);
            const auto own = Made({{base + ".png", Indexed(Redrawn(image, from, OWN))}});
            const auto rgb = Made({{base + ".png", InRgb(image, palette.GetGenesisColours(), from)},
                                   {base + ".yaml", With(files.ReadText(base + ".yaml"), "colours: rgb")}});
            for (const int level : {0, 2})
            {
                const uint32_t was = GenesisToRgb(Palette::Shade(palette.GetGenesisColour(from), level));
                const Pixels shown = own->Box(*graphics, level);
                CheckChanges(Compare(vanilla.Box(*graphics, level), shown), {{was, ShadeRgb(OWN_COLOUR, level)}},
                             Name("the arrow in an own colour at level " + std::to_string(level)));
                CHECK_MSG(rgb->Box(*graphics, level) == shown, Name("the arrow in rgb, the same"));
            }
        }

        void Icons()
        {
            const std::string png = item_sheet + "sheet.png", yaml = item_sheet + "sheet.yaml";
            const IndexedPng image = Png(png);
            constexpr uint8_t FROM = 4; // A colour of the icons alone (the cursor is in others)
            const std::vector<uint16_t> normal = vanilla.assets->GetPalette("InvItemPal"), grey = vanilla.assets->GetPalette("InvPalette2_GreyedOut");
            const uint32_t was = GenesisToRgb(normal[FROM]), was_grey = GenesisToRgb(grey[FROM]), was_dim = GenesisToRgb(EquipDimWord(normal[FROM]));
            // (Its nearest code colour $EA6: grey ($6 + $A + $E) / 3 = $A; the dim: red and green gone, blue a step down, its offset kept)
            constexpr uint32_t OWN_GREY = Rgba(150, 150, 150), OWN_DIM = Rgba(0, 0, 212);
            CHECK(GreyRgb(OWN_COLOUR) == OWN_GREY && ToneRgb(OWN_COLOUR, EquipDimTone()) == OWN_DIM);

            const std::string redrawn = Indexed(Redrawn(image, FROM, OWN));
            const auto own = Made({{png, redrawn}});
            const Pixels use = vanilla.Menu(*graphics, Screen::USE), used = vanilla.Menu(*graphics, Screen::USE, true), gear = vanilla.Menu(*graphics, Screen::EQUIP);
            const Pixels own_use = own->Menu(*graphics, Screen::USE), own_gear = own->Menu(*graphics, Screen::EQUIP);
            CheckChanges(Compare(use, own_use), {{was, OWN_COLOUR}}, Name("the items in an own colour"));
            CheckChanges(Compare(used, own->Menu(*graphics, Screen::USE, true)), {{was_grey, OWN_GREY}}, Name("the used-up items, greyed"));
            // (The defaults, worn, in their own colours)
            CheckChanges(Compare(gear, own_gear), {{was, OWN_COLOUR}, {was_dim, OWN_DIM}}, Name("the gear not worn, dimmed"));

            // In rgb: the same, but for the used-up items, whose every colour is greyed (InvPalette2_GreyedOut is the
            // code's colours')
            std::string text = files.ReadText(yaml);
            const std::string block = "spritesheet:";
            const auto at = text.find(block);
            CHECK_MSG(at != std::string::npos, Name("the sheet's layout"));
            const auto next = text.find_first_not_of(" ", text.find('\n', at) + 1);
            const std::string indent(next - text.find('\n', at) - 1, ' ');
            text.insert(text.find('\n', at) + 1, indent + "colours: rgb\n");
            const auto rgb = Made({{png, InRgb(image, normal, FROM)}, {yaml, text}});
            CHECK_MSG(rgb->Menu(*graphics, Screen::USE) == own_use, Name("the items in rgb"));
            CHECK_MSG(rgb->Menu(*graphics, Screen::EQUIP) == own_gear, Name("the gear not worn, in rgb"));
            const Changes greyed = Compare(used, rgb->Menu(*graphics, Screen::USE, true));
            CHECK_MSG(!greyed.empty() && std::all_of(greyed.begin(), greyed.end(), [](const auto& change) {
                          const uint32_t to = change.first.second;
                          return RedOf(to) == GreenOf(to) && GreenOf(to) == BlueOf(to);
                      }), Name("the used-up items in rgb are grey:" + Text(greyed)));

            // The palette files' own colours: InvItemPal's over the sheet's, greyed and dimmed as it; the greyed-out
            // palette's as it gives them
            const std::string items = "graphics/palettes/InvItemPal.yaml", greyed_out = "graphics/palettes/InvPalette2_GreyedOut.yaml";
            const std::string line = With(files.ReadText(items), "own_slots: [70]\nown_colours: [\"#0BC537\"]");
            const auto over = Made({{png, redrawn}, {items, line}});
            CheckChanges(Compare(use, over->Menu(*graphics, Screen::USE)), {{was, LINE_COLOUR}}, Name("InvItemPal's own colour"));
            CheckChanges(Compare(used, over->Menu(*graphics, Screen::USE, true)), {{was_grey, GreyRgb(LINE_COLOUR)}}, Name("InvItemPal's, greyed"));
            CheckChanges(Compare(gear, over->Menu(*graphics, Screen::EQUIP)), {{was, LINE_COLOUR}, {was_dim, ToneRgb(LINE_COLOUR, EquipDimTone())}},
                         Name("InvItemPal's, dimmed"));
            const auto both = Made({{png, redrawn}, {items, line}, {greyed_out, With(files.ReadText(greyed_out), "own_slots: [70]\nown_colours: [\"#123456\"]")}});
            CheckChanges(Compare(used, both->Menu(*graphics, Screen::USE, true)), {{was_grey, Rgba(0x12, 0x34, 0x56)}}, Name("InvPalette2_GreyedOut's own colour"));
        }

        // Its pictures refused, the menu is there without them: as with icons of no pixel
        void RefusedIcons()
        {
            const std::string png = item_sheet + "sheet.png";
            IndexedPng image = Png(png);
            std::fill(image.pixels.begin(), image.pixels.end(), uint8_t{0});
            const auto refused = Made({{png, "not a PNG"}}), blank = Made({{png, Indexed(image)}});
            for (const Screen screen : {Screen::PROMPT, Screen::USE, Screen::EQUIP})
            {
                const Pixels shown = refused->Menu(*graphics, screen);
                CHECK_MSG(shown == blank->Menu(*graphics, screen), Name("the menu without the items' pictures"));
                CHECK_MSG(shown != vanilla.Menu(*graphics, screen), Name("which were there"));
            }
        }

        // The box's Yes/No prompt's arrow, the menu's pointer's tiles, in an own colour under a fade
        void YesNo()
        {
            const std::string png = "graphics/tilesets/RightArrowGfx.png";
            constexpr uint8_t WHITE = 11;
            const uint16_t white = vanilla.assets->GetStatusBarPalette()[WHITE];
            const auto was = Made({}), own = Made({{png, Indexed(Redrawn(Png(png), WHITE, OWN))}});
            const auto draw = [this](Scene& scene, int level)
            {
                DialogueBox& box = *scene.ui.dialogue;
                dialogue::TextPrinter& printer = box.GetPrinter();
                if (!printer.InYesNo())
                {
                    printer.LoadTextboxGraphics();
                    printer.YesNo();
                }
                for (int n = 0; n < 300 && !printer.GetYesNoCursor(); ++n)
                {
                    printer.Step({});
                }
                CHECK_MSG(printer.GetYesNoCursor().has_value(), Name("the Yes/No prompt's arrow is up"));
                box.ShowEffect({}, level);
                return Drawn(*graphics, [&box](SDL_Renderer* renderer) { box.Draw(renderer); });
            };
            for (const int level : {0, 2})
            {
                CheckChanges(Compare(draw(*was, level), draw(*own, level)), {{GenesisToRgb(Palette::Shade(white, level)), ShadeRgb(OWN_COLOUR, level)}},
                             Name("the Yes/No prompt's arrow in an own colour at level " + std::to_string(level)));
            }
        }

        void Cursor()
        {
            const std::string base = "graphics/tilesets/MenuCursor2BPP";
            const IndexedPng image = Png(base + ".png");
            // Its four values are colours 0, 5, 10 and 15 of the items' (LoadMenuCursorGfx)
            const std::vector<uint16_t> items = vanilla.assets->GetPalette("InvItemPal");
            const std::vector<uint16_t> words = {items[0], items[5], items[10], items[15]};
            const Pixels before = vanilla.Menu(*graphics, Screen::USE);
            const auto own = Made({{base + ".png", Indexed(Redrawn(image, 1, OWN))}});
            const Pixels shown = own->Menu(*graphics, Screen::USE);
            CheckChanges(Compare(before, shown), {{GenesisToRgb(words[1]), OWN_COLOUR}}, Name("the cursor in an own colour"));
            const auto rgb = Made({{base + ".png", InRgb(image, words, 1)}, {base + ".yaml", With(files.ReadText(base + ".yaml"), "colours: rgb")}});
            CHECK_MSG(rgb->Menu(*graphics, Screen::USE) == shown, Name("the cursor in rgb"));
        }

        // The prompt's pointer, in the menu's line: the status bar's, with InvPalette1's over it
        void Pointer()
        {
            const std::string png = "graphics/tilesets/RightArrowGfx.png", status = "graphics/palettes/StatusBarPal.yaml",
                              menu = "graphics/palettes/InvPalette1.yaml";
            constexpr uint8_t WHITE = 11;
            const uint32_t was = GenesisToRgb(vanilla.assets->GetStatusBarPalette()[WHITE]);
            const std::string redrawn = Indexed(Redrawn(Png(png), WHITE, OWN));
            const std::string line = With(files.ReadText(status), "own_slots: [70]\nown_colours: [\"#0BC537\"]");
            const std::string over = With(files.ReadText(menu), "own_slots: [70]\nown_colours: [\"#123456\"]");
            const Pixels before = vanilla.Menu(*graphics, Screen::PROMPT);
            CheckChanges(Compare(before, Made({{png, redrawn}})->Menu(*graphics, Screen::PROMPT)), {{was, OWN_COLOUR}}, Name("the pointer in an own colour"));
            CheckChanges(Compare(before, Made({{png, redrawn}, {status, line}})->Menu(*graphics, Screen::PROMPT)), {{was, LINE_COLOUR}},
                         Name("StatusBarPal's own colour in the menu"));
            CheckChanges(Compare(before, Made({{png, redrawn}, {status, line}, {menu, over}})->Menu(*graphics, Screen::PROMPT)),
                         {{was, Rgba(0x12, 0x34, 0x56)}}, Name("InvPalette1's own colour over it"));
        }

        void Refused(const ArchiveOverlay::Changes& changes, const std::string& file, const std::string& what,
                     const std::function<void(const AssetSource&)>& read)
        {
            const auto assets = ArchiveOverlay::Open(zip, changes);
            const std::string error = Thrown([&] { read(*assets); });
            CHECK_MSG(error.find(file) != std::string::npos, Name(what + ": refused, naming " + file + ": \"" + error + "\""));
        }

        void Refusals()
        {
            const std::string base = "graphics/tilesets/StatusBarGfx", png = base + ".png", yaml = base + ".yaml";
            const IndexedPng image = Png(png);
            const auto hud = [](const AssetSource& assets) { assets.GetTileImages("StatusBarGfx", AllowedColours::RGB); };
            const auto keyed = [&](const std::string& key) { return With(files.ReadText(yaml), "colours: " + key); };
            const std::string rgb = InRgb(image, std::vector<uint16_t>(16, 0), 11);
            for (const uint8_t value : {uint8_t{16}, uint8_t{63}, uint8_t{255}})
            {
                Refused({{png, Indexed(Redrawn(image, 11, value))}}, png, "value " + std::to_string(value), hud);
            }
            Refused({{png, Indexed(Redrawn(image, 11, OWN), OWN)}}, png, "an own colour the PNG has no entry for", hud);
            Refused({{yaml, keyed("other")}}, yaml, "colours: other", hud);
            Refused({{yaml, keyed("[70]")}}, yaml, "colours: a list", hud);
            Refused({{yaml, keyed("rgb")}}, png, "colours: rgb of an indexed PNG", hud);
            Refused({{png, rgb}}, png, "an RGBA PNG without colours: rgb", hud);
            // Where the depth holds fewer of the code's colours
            const std::string cursor = "graphics/tilesets/MenuCursor2BPP.png";
            Refused({{cursor, Indexed(Redrawn(Png(cursor), 1, 5))}}, cursor, "a 2bpp image's colour 5",
                    [](const AssetSource& assets) { assets.GetTileImages("MenuCursor2BPP", AllowedColours::RGB); });
            // The fonts, in the text's colours
            for (const char* name : {"MainFont", "MenuFont"})
            {
                const std::string font = std::string("graphics/fonts/") + name;
                const auto read = [name](const AssetSource& assets) { assets.GetTileImages(name); };
                const IndexedPng glyphs = Png(font + ".png");
                Refused({{font + ".png", Indexed(Redrawn(glyphs, 1, OWN))}}, font + ".png", "a font in an own colour", read);
                Refused({{font + ".png", InRgb(glyphs, {0, 0xEEE}, 1)}, {font + ".yaml", With(files.ReadText(font + ".yaml"), "colours: rgb")}},
                        font + ".yaml", "a font in rgb", read);
            }
        }

        std::shared_ptr<Graphics> graphics;
        std::string release, zip;
        ZipFiles files;
        Scene vanilla;
        std::string item_sheet;
    };
}

int main(int argc, char* argv[])
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: ui_colours_test RELEASE=ARCHIVE...\n");
        return 2;
    }
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, SDL_SOFTWARE_RENDERER);
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetLogPriorities(SDL_LOG_PRIORITY_ERROR);
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        const auto eq = arg.find('=');
        const std::string release = eq == std::string::npos ? arg : arg.substr(0, eq), zip = eq == std::string::npos ? arg : arg.substr(eq + 1);
        const int failed = check::failed;
        try
        {
            Run(std::make_shared<Graphics>(640, 448, "ui colours"), release, zip).All();
        }
        catch (const std::exception& e)
        {
            CHECK_MSG(false, release + " threw: " + e.what());
        }
        std::printf("%s: %s\n", release.c_str(), check::failed == failed ? "passed" : "FAILED");
    }
    std::printf("%d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
