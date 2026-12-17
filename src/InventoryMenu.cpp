#include "InventoryMenu.h"
#include "AssetSource.h"
#include "Palette.h"
#include "TextFont.h"
#include "UIBox.h"

#include <algorithm>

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

    constexpr int TEXT_HEIGHT = 48;
    constexpr int SLOT_WIDTH = 136;
    constexpr int SLOT_HEIGHT = 32;
    constexpr int SCALE = Graphics::UNITS_PER_GAME_PIXEL;

    std::shared_ptr<Texture> FontTexture(std::shared_ptr<Graphics> graphics, const TextFont& glyphs)
    {
        return std::make_shared<Texture>(graphics, glyphs.PackTiles(), glyphs.GetGlyphWidth(), glyphs.GetGlyphHeight(), 1);
    }
}

InventoryMenu::InventoryMenu(std::shared_ptr<Graphics> view, const AssetSource& assets, const TextFont& glyphs,
                             const TextFont& main, std::shared_ptr<Texture> tiles)
    : graphics(std::move(view)), ui(std::move(tiles)),
      textbox(assets.GetTextboxTilemap("InventoryTextBoxTilemap")),
      prompt(FontTexture(graphics, main), main.GetCharacters(), {}, 4, 2, 0),
      font(FontTexture(graphics, glyphs), glyphs.GetCharacters(), {{U'\n', Font::CONTROL_CHAR::NEWLINE}}),
      depleted_font(FontTexture(graphics, glyphs), glyphs.GetCharacters(), {{U'\n', Font::CONTROL_CHAR::NEWLINE}})
{
    japanese = assets.GetLanguage() == "jp";
    german = assets.GetLanguage() == "de";
    const auto status_palette = assets.GetStatusBarPalette();
    std::vector<SDL_Color> colours;
    for (auto word : status_palette) colours.push_back(Palette::GenesisToSdlColour(word));
    colours[0].a = 0;
    prompt.SetColours(colours, {0, 11});
    use = MenuText(assets.GetMainString(2));
    equip = MenuText(assets.GetMainString(3));

    // LoadMenuCursorGfx expands the two sprite images with different palette indices.
    const auto sprite = [&](const char* name, int size, const std::vector<SDL_Color>& pal, std::vector<int> slots)
    {
        const auto image = assets.GetTileImages(name);
        if (image.tiles.empty() || image.width != size || image.height != size ||
            image.bpp != (slots.empty() ? 4 : 2))
        {
            throw std::runtime_error(std::string("Invalid inventory sprite: ") + name);
        }
        auto texture = std::make_unique<Texture>(graphics, image.Pack(), size, size, image.bpp);
        texture->SetColours(pal, slots);
        return texture;
    };
    const auto& rules = assets.GetEntitySpawnRules();
    const auto& types = assets.GetEntityTypes();
    const auto sheet = assets.GetSprite(rules.item_sprite);
    std::vector<uint8_t> pixels;
    for (const auto& frame : sheet.frames)
    {
        pixels.insert(pixels.end(), frame.begin(), frame.end());
    }
    icons = std::make_unique<Texture>(graphics, std::move(pixels), sheet.frame_width, sheet.frame_height, 8);
    std::vector<SDL_Color> palette;
    try
    {
        const auto colours = assets.GetPalette("InvItemPal");
        for (auto colour : colours)
        {
            palette.push_back(Palette::GenesisToSdlColour(colour));
        }
    }
    catch (const std::exception&)
    {
        // Old archives only have the sprite palettes.
        for (auto colour : assets.GetPlayerPalette())
        {
            palette.push_back(Palette::GenesisToSdlColour(colour));
        }
    }
    palette.resize(16);
    palette[0].a = 0;
    icons->SetColours(palette);
    font.SetColours(palette, {0, 1});
    try
    {
        window = assets.GetTextboxTilemap("InvScreenTilemap");
        const auto low = assets.GetPalette("InvPalette1");
        for (std::size_t i = 1; i < std::min<std::size_t>(8, low.size()); ++i)
        {
            colours[i] = Palette::GenesisToSdlColour(low[i]);
        }
        cursor = sprite("MenuCursor2BPP", 32, palette, {0, 5, 10, 15});
        arrow = sprite("ArrowGraphic2BPP", 16, colours, {0, 11, 14, 15});
        pointer = sprite("RightArrowGfx", 16, colours, {});
    }
    catch (const std::exception& e)
    {
        // Older archives still have the two-line textbox and HUD tiles.
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Using inventory fallback graphics: %s", e.what());
    }
    if (window.width < 5 || window.height < 3) window = textbox;
    if (textbox.width < 5 || textbox.height < 3) throw std::runtime_error("Invalid inventory textbox");


    // PopulateItemSlot uses a separate palette for the icon, name and count at zero.
    auto grey = palette;
    try
    {
        const auto words = assets.GetPalette("InvPalette2_GreyedOut");
        if (words.size() != grey.size()) throw std::runtime_error("Expected 16 depleted item colours");
        std::transform(words.begin(), words.end(), grey.begin(), Palette::GenesisToSdlColour);
    }
    catch (const std::exception& e)
    {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Using fallback grey item colours: %s", e.what());
        for (auto& c : grey)
        {
            c.r = c.g = c.b = (c.r + c.g + c.b) / 3;
        }
        grey[1] = {0, 0, 0, 255};
    }
    grey[0].a = 0;
    depleted_icons = std::make_unique<Texture>(*icons);
    depleted_icons->SetColours(grey);
    depleted_font.SetColours(grey, {0, 1});

    // InitEquipGreyedOutPal derives the unequipped colours from InvItemPal.
    // The separate grey palette is for depleted consumables on the Use screen.
    dim_icons = std::make_unique<Texture>(*icons);
    for (std::size_t i = 1; i < palette.size(); ++i)
    {
        const int colour = Palette::SdlColourToGenesis(palette[i]);
        const int blue = std::max(0, (colour & 0xE00) - 0x200);
        palette[i] = Palette::GenesisToSdlColour(blue | (((colour & 255) >> 3) & 0x22));
    }
    dim_icons->SetColours(palette);

    const auto load_item = [&](uint8_t entry)
    {
        const uint8_t id = entry & 0x7F;
        const auto type = types.find(rules.first_item_type + id);
        const bool available = (entry & 0x80) || (type != types.end() && type->second.item_properties);
        const int max = available && !(entry & 0x80) ? type->second.item_properties->max_quantity : 1;
        SpritePose pose;
        pose.animation = (id & rules.item_animation_mask) >> rules.item_animation_shift;
        pose.frame = id & rules.item_frame_mask;
        const auto frame = ChooseSheetFrame(sheet, pose);
        // Demo stock until the player owns an inventory.
        return Item{entry, MenuText(assets.GetItemOrMenuString(id), german), frame ? int(frame->index) : -1,
                    available ? std::clamp(max, 1, 3) : -1, max > 1};
    };
    std::map<uint8_t, int> demo;
    for (uint8_t id : assets.GetInventoryItems())
    {
        auto item = load_item(id);
        if (item.quantity < 0) continue;
        demo[id] = id == 18 ? 0 : item.quantity; // Show Detox Grass as depleted in the demo.
        use_order.push_back(std::move(item));
    }
    SetUseStock(demo);
    const auto layout = assets.GetEquipInventoryLayout();
    std::transform(layout.begin(), layout.end(), gear.begin(), load_item);
}

void InventoryMenu::SetUseStock(const std::map<uint8_t, int>& quantities)
{
    // BuildOwnedItemList preserves the layout table's order, including exhausted stacks.
    items.clear();
    for (const auto& entry : use_order)
    {
        const auto it = quantities.find(entry.id);
        if (it == quantities.end() || it->second < 0) continue;
        items.push_back(entry);
        items.back().quantity = it->second;
    }
    selected = std::min(selected, std::max(0, int(items.size()) - 1));
    slide_ticks = scroll_offset = 0;
    message.clear();
    Layout();
}

Player::Equipment InventoryMenu::GetEquipment() const
{
    const auto slot = [&](int row) -> uint8_t
    {
        const auto entry = gear[row * 5 + equipped[row]].id;
        return entry & 0x80 ? 0 : entry;
    };
    return {slot(0), slot(1), slot(2), slot(3)};
}

void InventoryMenu::SetTop(unsigned int view_units)
{
    const int next = (view_units + SCALE - 1) / SCALE;
    if (top != next)
    {
        top = next;
        slide_ticks = scroll_offset = 0;
    }
}

void InventoryMenu::Layout()
{
    const int w = graphics->GetWholeWidth() / SCALE;
    const int h = graphics->GetWholeHeight() / SCALE;
    if (w != width || h != height) slide_ticks = scroll_offset = 0;
    width = w;
    height = h;
    // GetInvCursorPos starts at (32,32), stepping 17 tiles across and four down.
    columns = std::max(1, (width - 48) / SLOT_WIDTH);
    rows = std::max(1, (height - top - TEXT_HEIGHT - 16) / SLOT_HEIGHT);
    const int last = std::max(0, int(items.size()) - 1) / columns;
    first_row = std::clamp(first_row, std::max(0, selected / columns - rows + 1),
                           std::min(selected / columns, std::max(0, last + 1 - rows)));
}

void InventoryMenu::UseItem(const Item& item)
{
    // Stub for the game's item handlers. Keep both the player and inventory unchanged.
    message = item.name;
    std::replace(message.begin(), message.end(), '\n', ' ');
}

int InventoryMenu::Tick(const Joypad& pad, bool can_open)
{
    const Joypad last = previous;
    previous = pad;
    const bool start = pad.start && !last.start;
    if (!open)
    {
        if (!start || !can_open) return 0;
        open = true;
        show_equip = in_grid = wait_for_release = false;
        ticks = direction = repeat = slide_ticks = scroll_offset = 0;
        message.clear();
        Layout();
        return 0x68; // SND_MenuOpen
    }
    if (start || (pad.b && !last.b))
    {
        open = false;
        return 0x43;
    }
    Layout();
    ++ticks;
    if (slide_ticks) --slide_ticks;
    // InvScrollUp/Down advances one 8-pixel sub-row at a time.
    if (scroll_offset) scroll_offset += scroll_offset > 0 ? -8 : 8;
    const bool confirm = (pad.a && !last.a) || (pad.c && !last.c);
    if (!in_grid)
    {
        // RunUseEquipPrompt previews the highlighted screen before enabling its cursor.
        if (confirm)
        {
            in_grid = wait_for_release = true;
            ticks = 0;
            return 0x68;
        }
        if (pad.right || pad.left)
        {
            if (show_equip != pad.right) ticks = 0;
            show_equip = pad.right;
        }
        return 0;
    }
    // WaitMenuButtonsRelease prevents a held confirm from choosing an item.
    if (wait_for_release)
    {
        if (pad.a || pad.c) return 0;
        wait_for_release = false;
    }
    if (!show_equip && items.empty()) return 0;
    if (confirm)
    {
        slide_ticks = scroll_offset = ticks = 0;
        if (show_equip)
        {
            wait_for_release = true;
            if (gear[gear_cursor].quantity < 0) return 0;
            equipped[gear_cursor / 5] = gear_cursor % 5;
        }
        else
        {
            if (items[selected].quantity == 0) return 0x44; // SND_ErrorBuzz
            UseItem(items[selected]);
        }
        return 0x43;
    }

    const int move = pad.up ? -2 : pad.down ? 2 : pad.left ? -1 : pad.right ? 1 : 0;
    const bool changed = move != direction;
    if (changed)
    {
        direction = move;
        repeat = 0;
    }
    if (!move) return 0;
    if (repeat > 0)
    {
        --repeat;
        return 0;
    }
    if (scroll_offset || (slide_ticks && !changed)) return 0;
    repeat = changed ? (show_equip ? 6 : 15) : 0;
    if (show_equip) return MoveEquip(move);
    const int old_first = first_row;
    const int old = selected;
    const int old_x = IconX(old);
    const int old_y = IconY(old);
    if (move == -2 && selected >= columns) selected -= columns;
    if (move == 2 && (selected / columns + 1) * columns < int(items.size()))
        selected = std::min(selected + columns, int(items.size()) - 1);
    if (move == -1 && selected % columns) --selected;
    if (move == 1 && selected % columns < columns - 1 && selected + 1 < int(items.size())) ++selected;
    if (selected == old) return 0;
    message.clear();
    // ItemMenuLoop scrolls before the cursor reaches the last visible row.
    // Keep one row in reserve at either edge of taller windows, too.
    if (rows >= 4)
    {
        const int row = selected / columns - first_row;
        if (move == 2 && row >= rows - 1) ++first_row;
        if (move == -2 && row <= 0) --first_row;
    }
    Layout();
    scroll_offset = (first_row - old_first) * SLOT_HEIGHT;
    slide_x = old_x - IconX(selected);
    slide_y = old_y - IconY(selected);
    slide_duration = slide_x ? 12 : 8;
    slide_ticks = scroll_offset ? 0 : slide_duration;
    return 0x42; // SND_CursorMove
}

int InventoryMenu::IconX(int index) const
{
    return 32 + (width - 48 - columns * SLOT_WIDTH) / 2 + index % columns * SLOT_WIDTH;
}

int InventoryMenu::IconY(int index) const
{
    return top + 8 + (index / columns - first_row) * SLOT_HEIGHT;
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
    const int bottom = height - TEXT_HEIGHT;
    DrawFrame(renderer, window, top, bottom - top, false);
    DrawFrame(renderer, textbox, bottom, TEXT_HEIGHT, true);

    if (show_equip) DrawEquip(renderer);
    else DrawUse(renderer);

    // LoadUseEquipPrompt: the pointer blinks while choosing and stays on the active option.
    const int left = std::max(0, (width - 320) / 2);
    const int line = (bottom + 9) * SCALE;
    if (message.empty())
    {
        if (in_grid || ticks % 32 < 16)
        {
            const int x = left + (show_equip ? (german ? 168 : 160) : 80);
            if (pointer)
                pointer->DrawTile(renderer, 0, x * SCALE, (bottom + (japanese ? 9 : 5)) * SCALE, SCALE, SCALE);
            else
                font.PrintString(renderer, x * SCALE, line, ">", SCALE);
        }
        prompt.PrintString(renderer, (left + 96) * SCALE, line, use, SCALE);
        prompt.PrintString(renderer, (left + (german ? 184 : 176)) * SCALE, line, equip, SCALE);
    }
    else
    {
        prompt.PrintString(renderer, (left + 24) * SCALE, line, message, SCALE);
    }
}

void InventoryMenu::DrawIcon(SDL_Renderer* renderer, const Item& item, int x, int y, int size, bool dim)
{
    if (item.icon < 0 || item.quantity < 0) return;
    Texture& texture = dim ? *dim_icons : item.quantity == 0 ? *depleted_icons : *icons;
    const float scale = std::min({1.f, float(size) / texture.GetTileWidth(), float(size) / texture.GetTileHeight()});
    const int iw = int(texture.GetTileWidth() * scale);
    const int ih = int(texture.GetTileHeight() * scale);
    texture.DrawTile(renderer, item.icon, (x + (size - iw) / 2) * SCALE, (y + (size - ih) / 2) * SCALE,
                     SCALE * scale, SCALE * scale);
}

void InventoryMenu::DrawName(SDL_Renderer* renderer, const Item& item, int x, int y, int size)
{
    const Font& label = item.quantity == 0 ? depleted_font : font;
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

void InventoryMenu::DrawCursor(SDL_Renderer* renderer, int x, int y, int size)
{
    if (!in_grid || (!slide_ticks && !scroll_offset && ticks % 32 >= 16)) return;
    x += slide_x * slide_ticks / slide_duration;
    y += slide_y * slide_ticks / slide_duration;
    if (cursor)
    {
        const float scale = size * SCALE / 32.f;
        cursor->DrawTile(renderer, 0, x * SCALE, y * SCALE, scale, scale);
    }
    else
    {
        SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
        SDL_FRect rect{float(x * SCALE), float(y * SCALE), float(size * SCALE), float(size * SCALE)};
        SDL_RenderRect(renderer, &rect);
    }
}

void InventoryMenu::DrawUse(SDL_Renderer* renderer)
{
    const int bottom = height - TEXT_HEIGHT;
    const SDL_Rect grid{0, (top + 8) * SCALE, width * SCALE, rows * SLOT_HEIGHT * SCALE};
    SDL_SetRenderClipRect(renderer, &grid);
    const int begin = (first_row - (scroll_offset > 0)) * columns;
    const int end = (first_row + rows + (scroll_offset < 0)) * columns;
    for (int index = begin; index < std::min(int(items.size()), end); ++index)
    {
        const auto& item = items[index];
        const int x = IconX(index), y = IconY(index) + scroll_offset;
        DrawIcon(renderer, item, x, y, 32, false);
        DrawName(renderer, item, x + 40, y, 32);
        if (item.stackable)
        {
            const auto times = font.IsValid(U'×') ? "×" : "x";
            const Font& count = item.quantity == 0 ? depleted_font : font;
            count.PrintString(renderer, (x + 112) * SCALE, (y + 16) * SCALE,
                             times + std::to_string(item.quantity), SCALE);
        }
    }
    SDL_SetRenderClipRect(renderer, nullptr);
    if (!items.empty()) DrawCursor(renderer, IconX(selected), IconY(selected), 32);
    if (arrow && ticks % 64 < 32)
    {
        if (first_row) arrow->DrawTile(renderer, 0, 14 * SCALE, top * SCALE, SCALE, SCALE);
        if ((first_row + rows) * columns < int(items.size()))
            arrow->DrawTile(renderer, {0, true}, 14 * SCALE, (bottom - 16) * SCALE, SCALE, SCALE);
    }

}

InventoryMenu::EquipLayout InventoryMenu::GetEquipLayout() const
{
    const int window_height = height - TEXT_HEIGHT - top;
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

int InventoryMenu::MoveEquip(int move)
{
    const int row = gear_cursor / 5, col = gear_cursor % 5;
    const int next_row = std::clamp(row + (move == 2) - (move == -2), 0, 3);
    const int next_col = std::clamp(col + (move == 1) - (move == -1), 0, 4);
    const int next = next_row * 5 + next_col;
    if (next == gear_cursor) return 0;
    gear_cursor = next;
    const auto grid = GetEquipLayout();
    slide_x = (col - next_col) * grid.column_step;
    slide_y = (row - next_row) * grid.row_step;
    slide_ticks = slide_duration = 8;
    ticks = 0;
    return 0x42;
}

void InventoryMenu::DrawEquip(SDL_Renderer* renderer)
{
    const auto grid = GetEquipLayout();
    for (int row = 0; row < 4; ++row)
    {
        const int y = grid.first_y + row * grid.row_step;
        DrawName(renderer, gear[row * 5 + equipped[row]], grid.label_x, y, grid.size);
        for (int col = 0; col < 5; ++col)
        {
            DrawIcon(renderer, gear[row * 5 + col], grid.first_x + col * grid.column_step, y,
                     grid.size, col != equipped[row]);
        }
    }
    DrawCursor(renderer, grid.first_x + gear_cursor % 5 * grid.column_step,
               grid.first_y + gear_cursor / 5 * grid.row_step, grid.size);
}
