#include "DialogueBox.h"
#include "Hud.h"
#include "Keyboard.h"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace
{
    // The prompts' arrows: 16x16 sprites (size 5), the continue prompt's at the text area's last
    // 16x16, the Yes/No prompt's where the printer puts it
    constexpr int ARROW_SIZE = 16;
}

std::unique_ptr<Texture> DialogueBox::LoadArrow(std::shared_ptr<Graphics> graphics, const AssetSource& assets,
                                                const char* name, const Palette& palette)
{
    // One 16x16 image (four 8x8 hardware tiles)
    TileImages image = assets.GetTileImages(name);
    if (image.width != ARROW_SIZE || image.height != ARROW_SIZE || image.bpp != 4 || image.tiles.empty())
    {
        throw std::runtime_error(std::string(name) + " is not a 16x16 4bpp image");
    }
    image.tiles.resize(1);
    auto texture = std::make_unique<Texture>(graphics, image.Pack(), ARROW_SIZE, ARROW_SIZE, 4);
    texture->SetColours(palette.GetSdlColours());
    return texture;
}

DialogueBox::DialogueBox(std::shared_ptr<Graphics> graphics, std::shared_ptr<const AssetSource> assets,
    std::shared_ptr<const TextFont> font, std::shared_ptr<Texture> ui_tiles, std::shared_ptr<Palette> palette,
    float x, float y, float scale, Layout layout)
    : graphics(graphics)
    , ui_tiles(ui_tiles)
    , palette(palette)
    , printer(std::make_unique<dialogue::TextPrinter>(assets, std::move(font), layout))
    , layout(layout)
    , x(x)
    , y(y)
    , scale(scale)
{
    tilemap = assets->GetTextboxTilemap(dialogue::TextboxTilemapName(layout));
    arrow = LoadArrow(graphics, *assets, "DownArrowGfx", *palette);
    right_arrow = LoadArrow(graphics, *assets, "RightArrowGfx", *palette);
    // The keys work as A, B and C wherever the printer's frames are run
    printer->SetAdvanceInput([this] { return ReadABCButtons(); });
}

DialogueBox::~DialogueBox()
{
    if (buffer_texture)
    {
        SDL_DestroyTexture(buffer_texture);
    }
}

// ---------------------------------------------------------------------------
// Script actions (scriptfuncs_interpreter.asm)

void DialogueBox::SetSpeaker(uint16_t character, uint8_t sfx)
{
    printer->SetSpeaker(character, sfx);
}

void DialogueBox::OpenTextbox()
{
    printer->ReopenTextbox();
}

void DialogueBox::SetTextItem(unsigned int slot, uint16_t value)
{
    printer->SetTextItem(slot, value);
}

void DialogueBox::SetNumber(uint32_t value)
{
    printer->SetNumber(value);
}

void DialogueBox::DisplayText(uint16_t string_id)
{
    printer->DisplayText(string_id);
}

void DialogueBox::DisplayText(GameText text)
{
    printer->DisplayText(std::move(text));
}

void DialogueBox::CloseTextbox()
{
    printer->ClearTextbox();
}

bool DialogueBox::IsIdle() const
{
    return !printer->Busy();
}

void DialogueBox::OnTick(unsigned int)
{
    if (self_ticking)
    {
        printer->Step({});
    }
}

// The original's A, B and C buttons
bool DialogueBox::ReadABCButtons() const
{
    auto& keyboard = Keyboard::GetInstance();
    for (auto key : advance_keys)
    {
        if (keyboard.IsKeyPressed(key))
        {
            return true;
        }
    }
    return advance_input && advance_input();
}

// ---------------------------------------------------------------------------
// Rendering

float DialogueBox::GetWidthPixels() const
{
    return tilemap.width * 8 * scale;
}

float DialogueBox::GetHeightPixels() const
{
    return tilemap.height * 8 * scale;
}

std::optional<float> DialogueBox::GetSpriteMaskTop(int screen_height) const
{
    if (layout != Layout::DIALOGUE || !printer->BoxVisible())
    {
        return std::nullopt;
    }
    // The VDP's sprite Y is the screen line + $80
    const int line = static_cast<int>(printer->GetRules().textbox_sprite_mask_y) - 0x80;
    return y + GetHeightPixels() - static_cast<float>(screen_height - line) * scale;
}

void DialogueBox::UpdateBufferTexture(SDL_Renderer* renderer)
{
    using dialogue::TextPrinter;
    const auto& buffer = printer->GetBuffer();
    if (!buffer_texture)
    {
        buffer_texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
                                           TextPrinter::BUFFER_WIDTH, printer->GetBufferHeight());
        if (!buffer_texture)
        {
            throw std::runtime_error(std::string("Unable to create textbox texture: ") + SDL_GetError());
        }
        SDL_SetTextureScaleMode(buffer_texture, SDL_SCALEMODE_PIXELART);
    }
    else if (!printer->IsDirty() && !recoloured)
    {
        return;
    }
    recoloured = false;
    const auto& colours = shown_colours.empty() ? palette->GetSdlColours() : shown_colours;
    std::vector<uint8_t> rgba(buffer.size() * 4);
    for (std::size_t i = 0; i < buffer.size(); ++i)
    {
        const SDL_Color c = buffer[i] < colours.size() ? colours[buffer[i]] : SDL_Color{0, 0, 0, 0xFF};
        rgba[i * 4 + 0] = c.r;
        rgba[i * 4 + 1] = c.g;
        rgba[i * 4 + 2] = c.b;
        rgba[i * 4 + 3] = c.a;
    }
    SDL_UpdateTexture(buffer_texture, nullptr, rgba.data(), TextPrinter::BUFFER_WIDTH * 4);
    printer->ClearDirty();
}

void DialogueBox::ShowEffect(const VisualEffect& effect, int level)
{
    std::vector<SDL_Color> colours = StatusBarColours(*palette, effect, level);
    const auto same = [](const std::vector<SDL_Color>& a, const std::vector<SDL_Color>& b) {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](SDL_Color p, SDL_Color q) {
                   return p.r == q.r && p.g == q.g && p.b == q.b && p.a == q.a;
               });
    };
    if (same(colours, shown_colours.empty() ? palette->GetSdlColours() : shown_colours))
    {
        return;
    }
    arrow->SetColours(colours);
    right_arrow->SetColours(colours);
    shown_colours = std::move(colours);
    recoloured = true;
}

void DialogueBox::Draw(SDL_Renderer* renderer)
{
    using dialogue::TextPrinter;
    if (!printer->BoxVisible())
    {
        return;
    }
    UpdateBufferTexture(renderer);

    // Draw the box from its tilemap: glyph buffer tiles map onto the buffer (each 8px column of
    // a line is a top and bottom tile pair), the frame comes from the HUD tileset - in-game only:
    // in a menu, the menu's textbox is the frame
    constexpr uint16_t TEXT_TILE_BASE = 0x528;
    const auto& area = printer->GetTextArea();
    const float tile_size = 8 * scale;
    const uint16_t text_tile_count = static_cast<uint16_t>(TextPrinter::TEXT_COLUMNS * area.lines * 2);
    for (std::size_t ty = 0; ty < tilemap.height; ++ty)
    {
        for (std::size_t tx = 0; tx < tilemap.width; ++tx)
        {
            const uint16_t value = tilemap.tiles[ty * tilemap.width + tx];
            const uint16_t index = value & TilemapData::INDEX_MASK;
            const float dx = x + tx * tile_size;
            const float dy = y + ty * tile_size;
            if (index >= TEXT_TILE_BASE && index < TEXT_TILE_BASE + text_tile_count)
            {
                const int n = index - TEXT_TILE_BASE;
                const int cell = n / 2;
                const SDL_FRect src{
                    static_cast<float>((cell % TextPrinter::TEXT_COLUMNS) * 8),
                    static_cast<float>((cell / TextPrinter::TEXT_COLUMNS) * TextPrinter::LINE_HEIGHT + (n % 2) * 8),
                    8.0f, 8.0f};
                const SDL_FRect dst{dx, dy, tile_size, tile_size};
                SDL_RenderTexture(renderer, buffer_texture, &src, &dst);
            }
            else if (layout == Layout::DIALOGUE)
            {
                const Texture::Tile tile((index - tilemap.base) & TilemapData::INDEX_MASK,
                    (value & TilemapData::VFLIP) != 0, (value & TilemapData::HFLIP) != 0);
                ui_tiles->DrawTile(renderer, tile, dx, dy, scale, scale);
            }
        }
    }

    if (printer->ContinueArrowVisible())
    {
        arrow->DrawTile(renderer, Texture::Tile(0), x + area.arrow_x * scale, y + area.arrow_y * scale, scale, scale);
    }
    // The Yes/No cursor: a sprite, so in screen coordinates (+128), the box's top at its raster split
    if (const auto cursor = printer->GetYesNoCursor())
    {
        const int sx = cursor->x - TextPrinter::SPRITE_ORIGIN;
        const int sy = cursor->y - TextPrinter::SPRITE_ORIGIN - dialogue::TextboxTopLine(layout);
        right_arrow->DrawTile(renderer, Texture::Tile(0), x + sx * scale, y + sy * scale, scale, scale);
    }
}
