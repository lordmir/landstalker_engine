#include "InventoryMenu.h"
#include "AssetSource.h"
#include "DialogueBox.h"
#include "Palette.h"
#include "TextFont.h"
#include "UIBox.h"
#include "items/MenuWorld.h"

#include <algorithm>
#include <array>

namespace
{
    std::string MenuText(const GameText& text, bool german = false)
    {
        std::u32string name;
        for (const auto& ch : text)
        {
            if (!ch.control)
            {
                name += ch.value;
            }
            else if (ch.Is(TextChar::Control::HYPHENATION_POINT) || (german && ch.Is(TextChar::Control::BREAK_POINT)))
            {
                name += U"-\n";
            }
            else if (ch.Is(TextChar::Control::BREAKING_SPACE) || ch.Is(TextChar::Control::BREAK_POINT) ||
                     ch.Is(TextChar::Control::NEWLINE))
            {
                name += U'\n';
            }
        }
        return Utf32ToUtf8(name);
    }

    // A slot of the Use screen's grid (GetInvCursorPos: $88 across, $20 down) and its sub-rows
    // (InvScrollUp/Down: 8 pixels)
    constexpr int SLOT_WIDTH = 136;
    constexpr int SLOT_HEIGHT = 32;
    constexpr int SUB_ROW_HEIGHT = 8;
    constexpr int SCALE = Graphics::UNITS_PER_GAME_PIXEL;
    // A step of DarkenPalette takes 2 off each of a colour's components, which
    // Palette::GenesisToSdlColour makes 15 apiece
    constexpr int DARKEN_STEP = 30;

    std::shared_ptr<Texture> FontTexture(std::shared_ptr<Graphics> graphics, const TextFont& glyphs)
    {
        return std::make_shared<Texture>(graphics, glyphs.PackTiles(), glyphs.GetGlyphWidth(), glyphs.GetGlyphHeight(), 1);
    }
}

namespace
{
    // The game's tables for the menu's logic: the Use screen's items in order (without the table's
    // empty slots), and the Equip screen's grid
    InventoryModel::Tables MakeTables(const AssetSource& assets)
    {
        InventoryModel::Tables tables;
        for (const uint8_t id : assets.GetInventoryItems())
        {
            tables.use_order.push_back(id);
        }
        tables.equip_layout = assets.GetEquipInventoryLayout();
        // Each sword and armour the Equip screen offers has the player's colours for it
        // (UpdateEquipPal's lists, entities/equipment.yaml), so that wearing it can't fail
        const EquipmentRules& rules = assets.GetEquipmentRules();
        const auto offered = [&](int row, const std::vector<uint16_t>& list, const char* gear, const char* key)
        {
            std::vector<uint16_t> items;
            for (int col = 0; col < InventoryModel::EQUIP_COLUMNS; ++col)
            {
                const uint8_t cell = tables.equip_layout[static_cast<std::size_t>(row * InventoryModel::EQUIP_COLUMNS + col)];
                // The slot's "nothing" cell: item 0, which the lists hold
                const uint16_t item = (cell & InventoryModel::EQUIP_NOTHING) ? 0 : cell;
                if (std::find(list.begin(), list.end(), item) == list.end())
                {
                    throw std::runtime_error("entities/equip_inventory.bin offers item " + std::to_string(item) + " as " + gear +
                        ", which entities/equipment.yaml's " + key + " doesn't hold: it has no colours");
                }
                items.push_back(item);
            }
            return items;
        };
        constexpr int SWORD_ROW = 0;
        constexpr int ARMOUR_ROW = 1;
        const auto swords = offered(SWORD_ROW, rules.sword_palette_items, "a sword", "sword_palette_items");
        const auto armours = offered(ARMOUR_ROW, rules.armour_palette_items, "an armour", "armour_palette_items");
        for (const uint16_t sword : swords)
        {
            for (const uint16_t armour : armours)
            {
                assets.GetPlayerPalette(sword, armour); // Throws, naming the file, if its colours can't be read
            }
        }
        return tables;
    }
}

InventoryMenu::InventoryMenu(std::shared_ptr<Graphics> view, std::shared_ptr<const AssetSource> source, const TextFont& glyphs,
                             std::shared_ptr<const TextFont> main, std::shared_ptr<Texture> tiles, std::shared_ptr<Palette> text_colours)
    : graphics(std::move(view)), assets(std::move(source)), main_font(std::move(main)), ui(std::move(tiles)),
      text_palette(std::move(text_colours)),
      model(MakeTables(*assets)),
      textbox(assets->GetTextboxTilemap("InventoryTextBoxTilemap")),
      prompt(FontTexture(graphics, *main_font), main_font->GetCharacters(), {}, 4, 2, 0),
      font(FontTexture(graphics, glyphs), glyphs.GetCharacters(), {{U'\n', Font::CONTROL_CHAR::NEWLINE}}),
      depleted_font(FontTexture(graphics, glyphs), glyphs.GetCharacters(), {{U'\n', Font::CONTROL_CHAR::NEWLINE}})
{
    const AssetSource& assets = *this->assets;
    japanese = assets.GetLanguage() == "jp";
    german = assets.GetLanguage() == "de";
    // A menu's palette (docs/assets_format.md, Inventory graphics), which it can't be shown without:
    // throws, naming its file, if it can't be read
    const auto read_line = [&](const char* name, int count)
    {
        const std::string kind = "the inventory menu's palette of " + std::to_string(count) + " colours";
        return assets.ReadPaletteLine(name, 0, count - 1, kind.c_str(), true);
    };
    const auto shown_line = [](const std::array<uint16_t, 16>& words)
    {
        ShownLine line;
        for (const uint16_t word : words) line.code.push_back(Palette::GenesisToSdlColour(word));
        line.code[0].a = 0;
        return line;
    };
    // The menu's line: the status bar's, with InvPalette1 in colours 1-7 (InitInv copies it to line 0)
    PaletteLine menu_line = assets.ReadPaletteLine("StatusBarPal", 10, 14, "the status bar's palette", true);
    const PaletteLine low = read_line("InvPalette1", 8);
    std::copy(low.words.begin() + 1, low.words.begin() + 8, menu_line.words.begin() + 1);
    menu_line.own.Overlay(low.own);
    ShownLine menu_colours = shown_line(menu_line.words);
    menu_colours.own = menu_line.own;
    prompt.SetColours(menu_colours.code, {0, 11});
    use = MenuText(assets.GetMainString(2));
    equip = MenuText(assets.GetMainString(3));

    // LoadMenuCursorGfx expands the two sprite images with different palette indices.
    const auto sprite = [&](const char* name, int size, const ShownLine& line, const std::vector<int>& slots)
    {
        const auto image = assets.GetTileImages(name, AllowedColours::RGB);
        const int bpp = slots.empty() ? 4 : 2;
        // (rgb has no code colours to spread over the line: its bpp is only the ROM's depth)
        if (image.tiles.empty() || image.width != size || image.height != size || (image.colours == ImageColours::SLOTS && image.bpp != bpp))
        {
            throw std::runtime_error(std::string("graphics/tilesets/") + name + " must be a " + std::to_string(size) + "x" +
                std::to_string(size) + " tile of " + std::to_string(bpp) + " bits a pixel, for the inventory menu");
        }
        auto texture = std::make_unique<Texture>(graphics, image);
        texture->Show(line, slots);
        return texture;
    };
    const auto& rules = assets.GetEntitySpawnRules();
    const auto& types = assets.GetEntityTypes();
    const auto sheet = assets.GetSprite(rules.item_sprite);
    // (Pictures that are refused change nothing the game does: the menu is there, without the items')
    if (!sheet.picture_error.empty())
    {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "The inventory menu's items can't be seen: %s", sheet.picture_error.c_str());
    }
    else
    {
        TileImages frames;
        frames.width = sheet.frame_width;
        frames.height = sheet.frame_height;
        frames.bpp = 8;
        frames.tiles = sheet.frames;
        frames.colours = sheet.colours;
        frames.rgba = sheet.rgba;
        frames.own = sheet.own;
        icons = std::make_unique<Texture>(graphics, frames);
    }
    // The items' colours (InvItemPal)
    const PaletteLine items_line = read_line("InvItemPal", 16);
    ShownLine item_colours = shown_line(items_line.words);
    item_colours.own = items_line.own;
    if (icons)
    {
        icons->Show(item_colours);
    }
    font.SetColours(item_colours.code, {0, 1});
    window = assets.GetTextboxTilemap("InvScreenTilemap");
    cursor = sprite("MenuCursor2BPP", 32, item_colours, {0, 5, 10, 15});
    arrow = sprite("ArrowGraphic2BPP", 16, menu_colours, {0, 11, 14, 15});
    pointer = sprite("RightArrowGfx", 16, menu_colours, {});
    // DrawFrame keeps the two columns at either side and the rows at the top and bottom, and
    // repeats the rest
    for (const auto& [map, name] : {std::pair{&window, "InvScreenTilemap"}, std::pair{&textbox, "InventoryTextBoxTilemap"}})
    {
        if (map->width < 5 || map->height < 3)
        {
            throw std::runtime_error(std::string("graphics/tilemaps/") + name +
                ".csv is too small for the inventory menu's frame: it needs at least 5 x 3 tiles");
        }
    }
    text_height = static_cast<int>(textbox.height) * 8;
    // The use messages' text area in it (refused, naming the file, if the tilemap has none)
    DialogueBox(graphics, this->assets, main_font, ui, text_palette, 0.0f, 0.0f, static_cast<float>(SCALE),
                DialogueBox::Layout::MENU);

    // PopulateItemSlot uses a separate palette for the icon, name and count at zero. Its own colours are as
    // the file gives them; those it doesn't give, and rgb pixels, are greyed as the grey flash would.
    const PaletteLine grey_line = read_line("InvPalette2_GreyedOut", 16);
    ShownLine grey = shown_line(grey_line.words);
    grey.shade = GreyRgb;
    grey.own = Shaded(items_line.own, GreyRgb);
    grey.own.Overlay(grey_line.own);
    if (icons)
    {
        depleted_icons = std::make_unique<Texture>(*icons);
        depleted_icons->Show(grey);
    }
    depleted_font.SetColours(grey.code, {0, 1});

    // InitEquipGreyedOutPal derives the unequipped colours from InvItemPal, every colour alike.
    // The separate grey palette is for depleted consumables on the Use screen.
    std::array<uint16_t, 16> dim_words = items_line.words;
    std::transform(dim_words.begin() + 1, dim_words.end(), dim_words.begin() + 1, EquipDimWord);
    ShownLine dim = shown_line(dim_words);
    dim.shade = [tone = EquipDimTone()](uint32_t rgba) { return ToneRgb(rgba, tone); };
    dim.own = Shaded(items_line.own, dim.shade);
    if (icons)
    {
        dim_icons = std::make_unique<Texture>(*icons);
        dim_icons->Show(dim);
    }

    const auto load_item = [&](uint8_t entry)
    {
        const uint8_t id = entry & 0x7F;
        const auto type = types.find(rules.first_item_type + id);
        const bool item = !(entry & InventoryModel::EQUIP_NOTHING) && type != types.end() && type->second.item_properties;
        SpritePose pose;
        pose.animation = (id & rules.item_animation_mask) >> rules.item_animation_shift;
        pose.frame = id & rules.item_frame_mask;
        const auto frame = ChooseSheetFrame(sheet, pose);
        return ItemArt{MenuText(assets.GetItemOrMenuString(id), german), icons && frame ? int(frame->index) : -1,
                       item && type->second.item_properties->max_quantity > 1,
                       item ? type->second.item_properties->use_verb : uint16_t{0}};
    };
    for (uint8_t id : assets.GetInventoryItems())
    {
        use_art[id] = load_item(id);
    }
    const auto layout = assets.GetEquipInventoryLayout();
    std::transform(layout.begin(), layout.end(), gear.begin(), load_item);
}

InventoryMenu::~InventoryMenu() = default;

void InventoryMenu::Open(const MenuState& state)
{
    message.reset();
    model.Open(state);
    Layout();
}

const InventoryMenu::ItemArt& InventoryMenu::GetArt(uint16_t id) const
{
    static const ItemArt none;
    const auto found = use_art.find(id);
    return found != use_art.end() ? found->second : none;
}

void InventoryMenu::SetTop(unsigned int view_units)
{
    top = static_cast<int>((view_units + SCALE - 1) / SCALE);
}

void InventoryMenu::Layout()
{
    width = graphics->GetWholeWidth() / SCALE;
    height = graphics->GetWholeHeight() / SCALE;
    // GetInvCursorPos starts at (32,32), stepping 17 tiles across and four down: as many columns
    // and rows as the view holds (an engine choice: the game's are 2 and 4)
    model.SetUseGrid(std::max(1, (width - 48) / SLOT_WIDTH), std::max(1, (height - top - text_height - 16) / SLOT_HEIGHT));
}

void InventoryMenu::ShowUseMessage(uint16_t id)
{
    // ItemMenuSelect: the textbox cleared (_clearTextbox: the Use/Equip prompt's text and pointer
    // gone), then the item's use string, its name in place of the item code (g_CurrentTextItem),
    // printed as the dialogue prints but into the menu's own textbox - its 2-line text area, with
    // the continue prompt at its end (the menus' layout: see DialogueBox::Layout). (The Oracle
    // Stone's, the Blue Ribbon's and the Spell Book's own messages after it wait for the game's
    // state.) The game's item handlers (UseItem, RunItemPostUse) run once the menu has closed: not yet.
    message = std::make_unique<DialogueBox>(graphics, assets, main_font, ui, text_palette, 0.0f, 0.0f,
                                            static_cast<float>(SCALE), DialogueBox::Layout::MENU);
    message->SetAdvanceKeys({});
    message->SetAdvanceInput([this]() { return pad.a || pad.b || pad.c; });
    message->SetTextItem(0, id);
    message->DisplayText(GetArt(id).use_verb);
    if (!use_program)
    {
        SDL_Log("Used item %u (no item use: nothing done)", id);
    }
}

void InventoryMenu::SetItemUse(std::shared_ptr<const items::ItemUseProgram> program, std::function<ItemUseHost()> host)
{
    use_program = std::move(program);
    use_host = std::move(host);
}

void InventoryMenu::TickExtraText()
{
    if (!use_program)
    {
        model.FinishExtraText(false);
        return;
    }
    if (!use_menu)
    {
        // ItemMenuSelect's _printExploredPercent, _printRibbonText or _printSpellBookText, into the
        // same textbox after the use string
        use_menu = std::make_unique<items::ItemUseMenu>(use_program, static_cast<uint8_t>(*model.GetUsedItem()));
        const auto extra = use_menu->GetExtraText();
        if (!extra)
        {
            model.FinishExtraText(false);
            return;
        }
        const ItemUseHost host = use_host ? use_host() : ItemUseHost{};
        if (host.state)
        {
            message->SetNumber(static_cast<uint32_t>(use_menu->GetExploredPercent(*host.state)));
        }
        message->DisplayText(*extra);
        use_text = true;
    }
    message->OnTick(0);
    if (message->IsIdle())
    {
        // Answered with A, B or C, still held: ItemMenuExit's ReadMenuExitButtons
        use_text = false;
        const bool held = pad.b || pad.start;
        use_menu->Skip(held);
        model.FinishExtraText(held);
        if (held)
        {
            // No UseItem, no post-use
            const auto item = static_cast<uint8_t>(*model.GetUsedItem());
            SDL_Log("%s", items::DescribeUse(item, "Pre", items::UseResult::SKIPPED, false).c_str());
            const ItemUseHost host = use_host ? use_host() : ItemUseHost{};
            if (host.on_use)
            {
                host.on_use(item, items::UseResult::SKIPPED);
            }
            use_menu.reset();
        }
    }
}

void InventoryMenu::TickUse(std::vector<int>& sounds)
{
    const ItemUseHost host = use_program && use_host ? use_host() : ItemUseHost{};
    if (!host.state || !host.world || !host.random)
    {
        model.FinishUse(false);
        use_menu.reset();
        return;
    }
    if (!use_menu)
    {
        use_menu = std::make_unique<items::ItemUseMenu>(use_program, static_cast<uint8_t>(*model.GetUsedItem()));
    }
    use_menu->SetLua(host.lua);
    if (use_text)
    {
        message->OnTick(0);
        if (!message->IsIdle())
        {
            return;
        }
        use_text = false;
        use_menu->TextDone();
    }
    items::MenuWorld world(*host.world, sounds);
    switch (use_menu->Tick(*host.state, world, *host.random))
    {
    case items::ItemUseMenu::Status::FRAME:
        return;
    case items::ItemUseMenu::Status::TEXT:
        // PrintString into the menu's textbox, waiting for its prompt
        if (const auto& id = use_menu->GetTextString())
        {
            message->DisplayText(*id);
        }
        else
        {
            GameText text = TextFromUtf8(use_menu->GetTextLiteral());
            text.push_back(TextChar::Ctrl(TextChar::Control::CONTINUE_PROMPT));
            message->DisplayText(text);
        }
        use_text = true;
        message->OnTick(0);
        return;
    case items::ItemUseMenu::Status::DONE:
        break;
    }
    model.FinishUse(use_menu->PostArmed());
    if (host.on_use)
    {
        host.on_use(static_cast<uint8_t>(*model.GetUsedItem()), use_menu->GetResult());
    }
    use_menu.reset();
}

std::vector<int> InventoryMenu::Tick(const Joypad& joypad)
{
    pad = joypad;
    Layout();
    const bool was_message = model.GetPhase() == InventoryModel::Phase::MESSAGE;
    auto sounds = model.Tick(joypad);
    if (model.GetPhase() == InventoryModel::Phase::MESSAGE)
    {
        if (!was_message)
        {
            ShowUseMessage(*model.GetUsedItem());
        }
        message->OnTick(0);
        if (message->IsIdle())
        {
            model.FinishMessage();
        }
    }
    if (model.GetPhase() == InventoryModel::Phase::EXTRA_TEXT)
    {
        TickExtraText();
    }
    if (model.GetPhase() == InventoryModel::Phase::USE)
    {
        TickUse(sounds);
    }
    else if (model.GetPhase() != InventoryModel::Phase::EXTRA_TEXT)
    {
        use_menu.reset();
        use_text = false;
    }
    return sounds;
}

int InventoryMenu::IconX(int index) const
{
    const int columns = model.GetUseColumns();
    return 32 + (width - 48 - columns * SLOT_WIDTH) / 2 + index % columns * SLOT_WIDTH;
}

int InventoryMenu::IconY(int index) const
{
    return top + 8 + (index / model.GetUseColumns() - model.GetFirstRow()) * SLOT_HEIGHT;
}

// Keep the first and last two columns and the top and bottom rows of the original
// tilemap. Repeat the middle cells to extend the frame without scaling its artwork.
void InventoryMenu::DrawFrame(SDL_Renderer* renderer, const TilemapData& map, int y, int h, bool is_textbox)
{
    const int nx = (width + 7) / 8, ny = (h + 7) / 8;
    const int mw = map.width, mh = map.height;
    for (int row = 0; row < ny; ++row)
    {
        const int sy = row == ny - 1 ? mh - 1 : row == 0 ? 0 : 1 + (row - 1) % (mh - 2);
        for (int col = 0; col < nx; ++col)
        {
            const int sx = col >= nx - 2 ? mw - nx + col : col < 2 ? col : 2 + (col - 2) % (mw - 4);
            const uint16_t word = map.tiles[sy * mw + sx];
            int tile = (word - map.base) & TilemapData::INDEX_MASK;
            // The textbox's glyph-buffer addresses have no HUD tile. Fill them with
            // the background before drawing the variable-width font.
            if (tile >= int(ui->GetTileCount()) || (is_textbox && row && row < ny - 1 && col >= 2 && col < nx - 2))
                tile = int(UIBox::Tiles::BODY);
            const int x = col >= nx - 2 ? width - (nx - col) * 8 : col * 8;
            const int dy = row == ny - 1 ? h - 8 : row * 8;
            ui->DrawTile(renderer, {tile, bool(word & TilemapData::VFLIP), bool(word & TilemapData::HFLIP)},
                         x * SCALE, (y + dy) * SCALE, SCALE, SCALE);
        }
    }
}

void InventoryMenu::Draw(SDL_Renderer* renderer)
{
    Layout();
    const int bottom = height - text_height;
    DrawFrame(renderer, window, top, bottom - top, false);
    DrawFrame(renderer, textbox, bottom, text_height, true);

    if (model.IsEquipScreen()) DrawEquip(renderer);
    else DrawUse(renderer);

    // LoadUseEquipPrompt: the pointer blinks while choosing and stays on the active option. An item
    // used shows its message there instead, until the menu has closed: its text and continue prompt
    // only, over the textbox drawn above, laid out as the textbox's tilemap (centred, as the prompt)
    const int left = std::max(0, (width - 320) / 2);
    const int line = (bottom + 9) * SCALE;
    if (message)
    {
        message->SetPosition(static_cast<float>(std::max(0, (width - static_cast<int>(message->GetWidthPixels()) / SCALE) / 2) * SCALE),
                             static_cast<float>(bottom * SCALE));
        message->Draw(renderer);
    }
    else if (model.IsPromptShown())
    {
        if (model.IsPromptArrowShown())
        {
            const int x = left + (model.IsEquipScreen() ? (german ? 168 : 160) : 80);
            pointer->DrawTile(renderer, 0, x * SCALE, (bottom + (japanese ? 9 : 5)) * SCALE, SCALE, SCALE);
        }
        prompt.PrintString(renderer, (left + 96) * SCALE, line, use, SCALE);
        prompt.PrintString(renderer, (left + (german ? 184 : 176)) * SCALE, line, equip, SCALE);
    }
    DrawDarkness(renderer);
}

void InventoryMenu::DrawDarkness(SDL_Renderer* renderer)
{
    // The fades darken all but the HUD's colours (FadeInFromDarkness, FadeOutToDarkness: DarkenPalette
    // over $3A colours): a step's worth off each component, under the HUD. Exact where the renderer
    // can subtract; otherwise blended towards black.
    const int level = model.GetDarkness();
    if (level <= 0)
    {
        return;
    }
    SDL_Color saved{};
    SDL_BlendMode blend;
    SDL_GetRenderDrawColor(renderer, &saved.r, &saved.g, &saved.b, &saved.a);
    SDL_GetRenderDrawBlendMode(renderer, &blend);
    const auto subtract = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE,
        SDL_BLENDOPERATION_REV_SUBTRACT, SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
    const bool exact = SDL_SetRenderDrawBlendMode(renderer, subtract);
    if (!exact)
    {
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    }
    const Uint8 amount = static_cast<Uint8>(std::min(level, InventoryModel::BLACK) * 255 / InventoryModel::BLACK);
    const Uint8 c = exact ? static_cast<Uint8>(std::min(level * DARKEN_STEP, 255)) : 0;
    SDL_SetRenderDrawColor(renderer, c, c, c, amount);
    const SDL_FRect area{0, static_cast<float>(top * SCALE), static_cast<float>(width * SCALE),
                         static_cast<float>((height - top) * SCALE)};
    SDL_RenderFillRect(renderer, &area);
    SDL_SetRenderDrawBlendMode(renderer, blend);
    SDL_SetRenderDrawColor(renderer, saved.r, saved.g, saved.b, saved.a);
}

void InventoryMenu::DrawIcon(SDL_Renderer* renderer, const ItemArt& item, int x, int y, int size, IconStyle style)
{
    if (item.icon < 0) return;
    Texture& texture = style == IconStyle::UNEQUIPPED ? *dim_icons : style == IconStyle::USED_UP ? *depleted_icons : *icons;
    const float scale = std::min({1.f, float(size) / texture.GetTileWidth(), float(size) / texture.GetTileHeight()});
    const int iw = int(texture.GetTileWidth() * scale);
    const int ih = int(texture.GetTileHeight() * scale);
    texture.DrawTile(renderer, item.icon, (x + (size - iw) / 2) * SCALE, (y + (size - ih) / 2) * SCALE,
                     SCALE * scale, SCALE * scale);
}

void InventoryMenu::DrawName(SDL_Renderer* renderer, const ItemArt& item, int x, int y, int size, bool used_up)
{
    const Font& label = used_up ? depleted_font : font;
    if (japanese)
    {
        int pen = x;
        for (char32_t ch : Utf8ToUtf32(item.name))
        {
            const bool mark = ch == U'゛' || ch == U'゜';
            label.PrintCharacter(renderer, pen * SCALE, (y + size / 2 - (mark ? 8 : 0)) * SCALE, ch, SCALE);
            if (!mark) pen += 8;
        }
    }
    else
    {
        const int line = std::min(int(label.GetCharHeight()), size / 2);
        label.PrintString(renderer, x * SCALE, (y + size / 2 - line) * SCALE,
                         item.name, SCALE, float(line * SCALE) / label.GetCharHeight());
    }
}

void InventoryMenu::DrawCursor(SDL_Renderer* renderer, int x, int y, int from_x, int from_y, int size)
{
    if (!model.IsCursorShown()) return;
    // Sliding from the cell it left
    if (const int duration = model.GetSlideDuration(); duration > 0 && model.GetSlideTicks() > 0)
    {
        x += (from_x - x) * model.GetSlideTicks() / duration;
        y += (from_y - y) * model.GetSlideTicks() / duration;
    }
    const float scale = size * SCALE / 32.f;
    cursor->DrawTile(renderer, 0, x * SCALE, y * SCALE, scale, scale);
}

void InventoryMenu::DrawUse(SDL_Renderer* renderer)
{
    const int bottom = height - text_height;
    const int columns = model.GetUseColumns();
    const int rows = model.GetUseRows();
    const int first_row = model.GetFirstRow();
    const auto& items = model.GetUseItems();
    // The list's scroll still to come: the rows it leaves show meanwhile
    const int scroll = model.GetScrollSubRows() * SUB_ROW_HEIGHT;
    const SDL_Rect grid{0, (top + 8) * SCALE, width * SCALE, rows * SLOT_HEIGHT * SCALE};
    SDL_SetRenderClipRect(renderer, &grid);
    const int begin = std::max(0, (first_row - (scroll > 0)) * columns);
    const int end = (first_row + rows + (scroll < 0)) * columns;
    for (int index = begin; index < std::min(int(items.size()), end); ++index)
    {
        const auto& item = items[index];
        const ItemArt& art = GetArt(item.id);
        const bool used_up = item.quantity == 0;
        const int x = IconX(index), y = IconY(index) + scroll;
        DrawIcon(renderer, art, x, y, 32, used_up ? IconStyle::USED_UP : IconStyle::NORMAL);
        DrawName(renderer, art, x + 40, y, 32, used_up);
        if (art.stackable)
        {
            const auto times = font.IsValid(U'×') ? "×" : "x";
            const Font& count = used_up ? depleted_font : font;
            count.PrintString(renderer, (x + 112) * SCALE, (y + 16) * SCALE,
                             times + std::to_string(item.quantity), SCALE);
        }
    }
    SDL_SetRenderClipRect(renderer, nullptr);
    if (!items.empty())
    {
        const int selected = model.GetSelected();
        const int from = model.GetSlideFrom();
        DrawCursor(renderer, IconX(selected), IconY(selected), IconX(from), IconY(from), 32);
    }
    if (model.AreScrollArrowsShown())
    {
        if (first_row) arrow->DrawTile(renderer, 0, 14 * SCALE, top * SCALE, SCALE, SCALE);
        if ((first_row + rows) * columns < int(items.size()))
            arrow->DrawTile(renderer, {0, true}, 14 * SCALE, (bottom - 16) * SCALE, SCALE, SCALE);
    }
}

InventoryMenu::EquipLayout InventoryMenu::GetEquipLayout() const
{
    const int window_height = height - text_height - top;
    const int size = std::clamp((window_height - 16) / 4, 1, SLOT_HEIGHT);

    // Keep the original spacing on compact screens. On larger ones, distribute
    // the extra space within the central 60% of the item window, including labels.
    constexpr int label_width = 72;
    constexpr int base_width = label_width + 4 * 40 + SLOT_HEIGHT;
    const int extra_x = std::max(0, width * 3 / 5 - base_width) / 5;
    const int extra_y = std::max(0, window_height * 3 / 5 - 4 * size) / 3;
    const int label_x = extra_x ? (width - base_width - 5 * extra_x) / 2 : (width - 320) / 2 + 24;
    const int first_x = label_x + label_width + extra_x + (SLOT_HEIGHT - size) / 2;
    const int first_y = top + std::max(8, (window_height - 4 * size - 3 * extra_y + (extra_y ? 0 : 8)) / 2);
    return {size, label_x, first_x, first_y, 40 + extra_x, size + extra_y};
}

void InventoryMenu::DrawEquip(SDL_Renderer* renderer)
{
    constexpr int ROWS = InventoryModel::EQUIP_ROWS;
    constexpr int COLUMNS = InventoryModel::EQUIP_COLUMNS;
    const auto grid = GetEquipLayout();
    for (int row = 0; row < ROWS; ++row)
    {
        const int y = grid.first_y + row * grid.row_step;
        const int equipped = model.GetEquippedColumn(row);
        DrawName(renderer, gear[row * COLUMNS + equipped], grid.label_x, y, grid.size, false);
        for (int col = 0; col < COLUMNS; ++col)
        {
            // An item never carried isn't shown (_drawSlotIcon)
            if (model.IsEquipCellAvailable(row * COLUMNS + col))
            {
                DrawIcon(renderer, gear[row * COLUMNS + col], grid.first_x + col * grid.column_step, y, grid.size,
                         col == equipped ? IconStyle::NORMAL : IconStyle::UNEQUIPPED);
            }
        }
    }
    const auto cell_x = [&](int cell) { return grid.first_x + cell % COLUMNS * grid.column_step; };
    const auto cell_y = [&](int cell) { return grid.first_y + cell / COLUMNS * grid.row_step; };
    const int cursor_cell = model.GetEquipCursor();
    const int from = model.GetSlideFrom();
    DrawCursor(renderer, cell_x(cursor_cell), cell_y(cursor_cell), cell_x(from), cell_y(from), grid.size);
}
