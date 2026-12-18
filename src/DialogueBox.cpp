#include "DialogueBox.h"
#include "Keyboard.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <string>

namespace
{
    using Control = TextChar::Control;
    constexpr char32_t CHR_SPACE = U' ';

    // Control handlers (HandleControlChars slots)
    constexpr uint16_t CTRL_ABORT = 0x00;
    constexpr uint16_t CTRL_NEWLINE = 0x01;
    constexpr uint16_t CTRL_POP_NAME = 0x02;
    constexpr uint16_t CTRL_ITEM_NAME = 0x03;
    constexpr uint16_t CTRL_WAIT_FOR_INPUT = 0x04;
    constexpr uint16_t CTRL_SPEAKER_NAME = 0x05;
    constexpr uint16_t CTRL_PAUSE_1S_OR_INPUT = 0x08;
    constexpr uint16_t CTRL_PAUSE_1_5S_OR_INPUT = 0x09;
    constexpr uint16_t CTRL_PAUSE_2S_OR_INPUT = 0x0A;
    constexpr uint16_t CTRL_PAUSE_1S = 0x0B;
    constexpr uint16_t CTRL_NUMBER = 0x0C;
    constexpr uint16_t CTRL_NEWLINE_AND_PROMPT = 0x0D;
    constexpr uint16_t CTRL_NEWLINE_UNLESS_HOME = 0x0E;
    constexpr uint16_t CTRL_CONTINUE_PROMPT = 0x0F;
    constexpr uint16_t CTRL_NO_OP_ARROW = 0x15;
    constexpr uint16_t CTRL_TEXT_COLOUR_FIRST = 0x16; // $16-$18 fall through to $19
    constexpr uint16_t CTRL_TEXT_COLOUR = 0x19;
    constexpr char32_t CTRL_INVALID = 0xFFFF;

    // ControlChars: handler for each control code from SELECTION_POINT on
    constexpr std::array<uint16_t, 19> CONTROL_CHARS =
    {
        CTRL_NO_OP_ARROW, CTRL_NEWLINE_UNLESS_HOME, CTRL_NEWLINE, CTRL_PAUSE_1S, CTRL_NUMBER,
        CTRL_SPEAKER_NAME, 0x07, 0x06, CTRL_WAIT_FOR_INPUT, CTRL_ITEM_NAME, CTRL_POP_NAME,
        0x18, CTRL_CONTINUE_PROMPT, CTRL_NEWLINE_AND_PROMPT, CTRL_PAUSE_1S_OR_INPUT,
        CTRL_PAUSE_1_5S_OR_INPUT, CTRL_PAUSE_2S_OR_INPUT, 0x17, CTRL_TEXT_COLOUR
    };

    // Glyph buffer: 36 8px columns ($40-byte cells, $900 bytes a line) by the box's 16px lines -
    // three at most (_lineCellOffsets). The cursor scrolls the box once it moves below its last line
    // ($30 in-game, $20 in menus: _newLine).
    constexpr int TEXT_COLUMNS = 36;
    constexpr int MAX_TEXT_LINES = 3;
    constexpr int LINE_HEIGHT = 16;
    constexpr int BUFFER_WIDTH = TEXT_COLUMNS * 8;
    constexpr int WRAP_X = 0x114;      // New line before any character past this
    constexpr int SCROLL_STEPS = 8;    // 2px per frame
    constexpr int SCROLL_STEP_ROWS = 2;
    constexpr uint16_t TEXT_TILE_BASE = 0x528; // VRAM tile the glyph buffer is copied to
    constexpr uint8_t BACKGROUND_COLOUR = 0x0A;
    constexpr uint8_t DEFAULT_TEXT_COLOUR = 0x0B;

    // MainFont: 16x15 glyphs, of which the leftmost 12 pixels are drawn
    constexpr int GLYPH_WIDTH = 16;
    constexpr int GLYPH_HEIGHT = 15;
    constexpr int GLYPH_COLUMNS = 12;
    constexpr int OVERLAY_ROWS = 4;    // An accent's rows (_dgOverlay)

    // Continue prompt: a 16x16 sprite at VDP ($1A0, $148) = screen (288, 200) (_updateContinueArrow),
    // in either box: the text area's last 16x16, as the in-game box's top is at screen line 160 and
    // the menus' at 176 (SetTextboxHInt), each with its text 8px down
    constexpr int ARROW_SIZE = 16;

    // Pause lengths in frames (Sleep and the pause loops run d0+1 times)
    constexpr int FRAMES_1S = 60;
    constexpr int FRAMES_1_5S = 90;
    constexpr int FRAMES_2S = 120;

    const char* TilemapName(DialogueBox::Layout layout)
    {
        return layout == DialogueBox::Layout::MENU ? "InventoryTextBoxTilemap" : "TextBoxTilemap";
    }

    // The text area: where the tilemap has the glyph buffer's tiles (each 8px column of a line a top
    // and bottom tile pair, from TEXT_TILE_BASE), and the continue prompt in its last 16x16
    DialogueBox::TextArea FindTextArea(const TilemapData& map, const char* name)
    {
        DialogueBox::TextArea area;
        bool found = false;
        for (std::size_t ty = 0; ty < map.height; ++ty)
        {
            for (std::size_t tx = 0; tx < map.width; ++tx)
            {
                const int n = (map.tiles[ty * map.width + tx] & TilemapData::INDEX_MASK) - TEXT_TILE_BASE;
                if (n < 0 || n >= TEXT_COLUMNS * MAX_TEXT_LINES * 2)
                {
                    continue;
                }
                const int cell = n / 2;
                if (n == 0)
                {
                    area.x = static_cast<int>(tx) * 8;
                    area.y = static_cast<int>(ty) * 8;
                    found = true;
                }
                area.columns = std::max(area.columns, cell % TEXT_COLUMNS + 1);
                area.lines = std::max(area.lines, cell / TEXT_COLUMNS + 1);
            }
        }
        if (!found)
        {
            throw std::runtime_error(std::string("graphics/tilemaps/") + name +
                ".csv has no text area: none of its tiles is the glyph buffer's first");
        }
        area.arrow_x = area.x + BUFFER_WIDTH - ARROW_SIZE;
        area.arrow_y = area.y + area.lines * LINE_HEIGHT - ARROW_SIZE;
        return area;
    }
}

DialogueBox::DialogueBox(std::shared_ptr<Graphics> graphics, std::shared_ptr<const AssetSource> assets,
    std::shared_ptr<const TextFont> font, std::shared_ptr<Texture> ui_tiles, std::shared_ptr<Palette> palette,
    float x, float y, float scale, Layout layout)
    : graphics(graphics)
    , assets(assets)
    , font(font)
    , ui_tiles(ui_tiles)
    , palette(palette)
    , layout(layout)
    , x(x)
    , y(y)
    , scale(scale)
    , text_colour(DEFAULT_TEXT_COLOUR)
{
    if (font->GetGlyphWidth() != GLYPH_WIDTH || font->GetGlyphHeight() != GLYPH_HEIGHT)
    {
        throw std::runtime_error("The dialogue needs a 16x15 font");
    }
    tilemap = assets->GetTextboxTilemap(TilemapName(layout));
    area = FindTextArea(tilemap, TilemapName(layout));
    buffer_height = area.lines * LINE_HEIGHT;
    // One 16x16 image (four 8x8 hardware tiles)
    TileImages arrow_image = assets->GetTileImages("DownArrowGfx");
    if (arrow_image.width != ARROW_SIZE || arrow_image.height != ARROW_SIZE || arrow_image.bpp != 4 || arrow_image.tiles.empty())
    {
        throw std::runtime_error("DownArrowGfx is not a 16x16 4bpp image");
    }
    arrow_image.tiles.resize(1);
    arrow = std::make_unique<Texture>(graphics, arrow_image.Pack(), ARROW_SIZE, ARROW_SIZE, 4);
    arrow->SetColours(palette->GetSdlColours());
    buffer.assign(static_cast<std::size_t>(BUFFER_WIDTH * buffer_height), BACKGROUND_COLOUR);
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

void DialogueBox::SwitchSpeaker(uint16_t character)
{
    script.push_back([this, character]
    {
        // SwitchCharacter: the speaker is also the first item, popped by the speaker name code.
        // (Ids below 1000 are taken as character name ids: the room character table isn't used yet.)
        text_items[0] = character;
        talk_sound_effect = assets->GetTalkSoundEffect(character);
        // OpenTextbox
        ReloadTextbox();
        PushWait(1); // Tilemap DMA
    });
}

void DialogueBox::SetTextItem(unsigned int slot, uint16_t value)
{
    script.push_back([this, slot, value] { text_items.at(slot) = value; });
}

void DialogueBox::SetNumber(uint32_t value)
{
    script.push_back([this, value] { numeric_value = value; });
}

void DialogueBox::DisplayText(uint16_t string_id)
{
    script.push_back([this, string_id]
    {
        LoadTextboxGraphics();
        StartString(assets->GetMainString(string_id));
    });
}

void DialogueBox::DisplayText(GameText text)
{
    script.push_back([this, text = std::move(text)]
    {
        LoadTextboxGraphics();
        StartString(text);
    });
}

void DialogueBox::CloseTextbox()
{
    script.push_back([this]
    {
        if (box_up)
        {
            // SetUpTextDisplay: wait for vblank, move the raster split back down, then reset the box
            PushWait(1);
            frame_ops.push_back({FrameOp::Type::HIDE});
            ReloadTextbox();
            box_up = false;
        }
    });
}

void DialogueBox::Sleep(unsigned int frames)
{
    script.push_back([this, frames] { PushWait(static_cast<int>(frames)); });
}

bool DialogueBox::IsIdle() const
{
    return script.empty() && frame_ops.empty() && !printing;
}

// Bring the box up if it isn't already: clear it, copy the glyph buffer and tilemap to VRAM, and
// set the raster split that makes it visible, each step waiting for vblank.
void DialogueBox::LoadTextboxGraphics()
{
    if (!box_up)
    {
        ReloadTextbox();
        PushWait(1); // Tilemap DMA
        PushWait(1); // SetVDPForTextbox
        frame_ops.push_back({FrameOp::Type::SHOW});
        box_up = true;
    }
}

// Reset the cursor and colour, clear the glyph buffer and copy it to VRAM
void DialogueBox::ReloadTextbox()
{
    cursor_x = 1;
    cursor_y = 1;
    text_colour = DEFAULT_TEXT_COLOUR;
    frame_ops.push_back({FrameOp::Type::CLEAR});
    PushWait(1);
}

// ---------------------------------------------------------------------------
// String printer (stringprint.asm), typewriter mode

void DialogueBox::StartString(GameText text)
{
    // InitStringVars: line home back to $01, talk mode off, items popped from the first slot again
    string = std::move(text);
    string_pos = 0;
    inserted.clear();
    talk_mode = false;
    talk_blip_counter = 0;
    text_item_ptr = 0;
    printing = true;
    first_char = true;
}

// One iteration of the print loop: fetch a character and process it, queueing any frame operations
void DialogueBox::PrintStep()
{
    Char c;
    if (!GetNextChar(c))
    {
        printing = false;
        return;
    }
    if (first_char)
    {
        // A leading down-arrow code continues on the current line; anything else starts a new one
        first_char = false;
        if (c.control && c.value == CTRL_NO_OP_ARROW)
        {
            return;
        }
        InsertNewline();
    }
    ProcessCharWithWrap(c);
}

bool DialogueBox::GetNextChar(Char& c)
{
    // Inserted names/numbers are drained first; their word-wrap hints are dropped
    while (!inserted.empty())
    {
        const TextChar word = inserted.front();
        inserted.pop_front();
        if (word.control)
        {
            // A breaking space is a plain space; other codes would be printed as whatever glyph has
            // their number, which no name relies on
            if (word.Is(Control::BREAKING_SPACE))
            {
                c = {false, CHR_SPACE};
                return true;
            }
            continue;
        }
        c = {false, word.value};
        return true;
    }
    if (string_pos >= string.size())
    {
        return false;
    }
    const TextChar next = string[string_pos++];
    if (!next.control)
    {
        c = {false, next.value};
        return true;
    }
    if (next.Is(Control::STRING_BEGIN))
    {
        return false;
    }
    const std::size_t index = next.value - static_cast<char32_t>(Control::SELECTION_POINT);
    c = {true, index < CONTROL_CHARS.size() ? CONTROL_CHARS[index] : CTRL_INVALID};
    return true;
}

// Wrap first if the cursor is past the right edge - except before the continue prompt and the
// 1.5s pause, which therefore never cause a new line
void DialogueBox::ProcessCharWithWrap(const Char& c)
{
    const bool no_wrap = c.control && (c.value == CTRL_CONTINUE_PROMPT || c.value == CTRL_PAUSE_1_5S_OR_INPUT);
    if (!no_wrap && cursor_x > WRAP_X)
    {
        NewLine();
    }
    ProcessChar(c);
}

void DialogueBox::ProcessChar(const Char& c)
{
    if (c.control)
    {
        HandleControl(c.value);
        return;
    }
    // A character no font has prints as the replacement (U+007F's box)
    const TextFont::Glyph* glyph = font->FindOrReplacement(c.value);
    if (!glyph)
    {
        return; // Not even that
    }
    if (!glyph->printed_as.empty())
    {
        // e.g. the German ss, printed as two capital S
        for (const char32_t replacement : glyph->printed_as)
        {
            if (replacement != c.value)
            {
                ProcessChar({false, replacement});
            }
        }
        return;
    }
    if (glyph->begins_talk)
    {
        // Lines now start at $11, and the speaker's voice blips start
        talk_mode = true;
        talk_blip_counter = 1;
    }
    TalkTick(*glyph);
    DrawGlyph(*glyph);
    PushWait(1); // The glyph buffer is copied to VRAM after every character, waiting for vblank
}

void DialogueBox::HandleControl(uint16_t code)
{
    if (code >= CTRL_TEXT_COLOUR_FIRST && code <= CTRL_TEXT_COLOUR)
    {
        text_colour = static_cast<uint8_t>(PopItem());
        return;
    }
    switch (code)
    {
    case CTRL_ABORT:
        printing = false;
        inserted.clear();
        break;
    case CTRL_NEWLINE:
        NewLine();
        break;
    case CTRL_POP_NAME:
        // Pops an item but reuses leftover registers from an earlier lookup (see PopName): no output
        PopItem();
        break;
    case CTRL_ITEM_NAME:
    {
        const auto name = assets->GetItemOrMenuString(PopItem());
        inserted.assign(name.begin(), name.end());
        break;
    }
    case CTRL_WAIT_FOR_INPUT:
        frame_ops.push_back({FrameOp::Type::WAIT_FOR_INPUT});
        break;
    case CTRL_SPEAKER_NAME:
    {
        // "Name: " on a fresh line - the colon then switches talk mode on
        InsertNewline();
        const auto name = assets->GetCharacterName(PopItem());
        inserted.assign(name.begin(), name.end());
        inserted.push_back(TextChar::Char(font->GetTalkMarker()));
        inserted.push_back(TextChar::Char(CHR_SPACE));
        break;
    }
    case CTRL_PAUSE_1S_OR_INPUT:
        frame_ops.push_back({FrameOp::Type::PAUSE_OR_INPUT, FRAMES_1S});
        break;
    case CTRL_PAUSE_1_5S_OR_INPUT:
        frame_ops.push_back({FrameOp::Type::PAUSE_OR_INPUT, FRAMES_1_5S});
        break;
    case CTRL_PAUSE_2S_OR_INPUT:
        frame_ops.push_back({FrameOp::Type::PAUSE_OR_INPUT, FRAMES_2S});
        break;
    case CTRL_PAUSE_1S:
        PushWait(FRAMES_1S);
        break;
    case CTRL_NUMBER:
        // Decimal without leading zeroes
        inserted.clear();
        for (const char digit : std::to_string(numeric_value))
        {
            inserted.push_back(TextChar::Char(static_cast<char32_t>(digit)));
        }
        break;
    case CTRL_NEWLINE_AND_PROMPT:
        NewLine();
        frame_ops.push_back({FrameOp::Type::CONTINUE_PROMPT});
        break;
    case CTRL_NEWLINE_UNLESS_HOME:
        InsertNewline();
        break;
    case CTRL_CONTINUE_PROMPT:
        frame_ops.push_back({FrameOp::Type::CONTINUE_PROMPT});
        break;
    default:
        // $06, $07, $10-$15: no-ops
        break;
    }
}

// Voice blips in talk mode: two characters on, two off, not counting spaces or ellipsis dots
void DialogueBox::TalkTick(const TextFont::Glyph& glyph)
{
    if (talk_blip_counter == 0 || glyph.silent)
    {
        return;
    }
    ++talk_blip_counter;
    if (talk_blip_counter & 0x02)
    {
        FrameOp op{FrameOp::Type::TALK_BLIP};
        op.count = talk_sound_effect;
        frame_ops.push_back(op);
    }
}

// _drawGlyph: draw at the cursor and advance it - by the glyph's measured width, or a fixed amount
// (the space, which draws nothing). An accent's top rows are drawn where the next character goes,
// leaving the cursor where it was (_dgOverlay takes back exactly what PrintChar added).
void DialogueBox::DrawGlyph(const TextFont::Glyph& glyph)
{
    FrameOp op{FrameOp::Type::DRAW_GLYPH};
    op.glyph = &glyph;
    op.count = glyph.overlay ? OVERLAY_ROWS : GLYPH_HEIGHT;
    op.x = cursor_x;
    op.y = cursor_y;
    op.colour = text_colour;
    frame_ops.push_back(op);
    if (!glyph.overlay)
    {
        cursor_x += glyph.advance.value_or(MeasureAdvance(glyph));
    }
}

// Back to the line home on the next line, scrolling the box up a line if it was the last
void DialogueBox::NewLine()
{
    cursor_x = GetLineHome();
    cursor_y += LINE_HEIGHT;
    if (cursor_y > buffer_height)
    {
        for (int i = 0; i < SCROLL_STEPS; ++i)
        {
            frame_ops.push_back({FrameOp::Type::SCROLL_STEP});
        }
        cursor_y -= LINE_HEIGHT;
    }
}

void DialogueBox::InsertNewline()
{
    if (cursor_x != GetLineHome())
    {
        NewLine();
    }
}

uint16_t DialogueBox::PopItem()
{
    return text_item_ptr < text_items.size() ? text_items[text_item_ptr++] : 0;
}

// ---------------------------------------------------------------------------
// Frame operations

void DialogueBox::OnTick(unsigned int total_ticks)
{
    const bool abc_held = ReadABCButtons();
    while (true)
    {
        if (!frame_ops.empty())
        {
            bool done = false;
            const bool frame_used = RunFrameOp(frame_ops.front(), abc_held, done);
            if (done)
            {
                frame_ops.pop_front();
            }
            if (frame_used)
            {
                return;
            }
        }
        else if (printing)
        {
            PrintStep();
        }
        else if (!script.empty())
        {
            auto action = std::move(script.front());
            script.pop_front();
            action();
        }
        else
        {
            return;
        }
    }
}

// Run (part of) an operation. Returns true if it used up this frame, i.e. waited for vblank.
bool DialogueBox::RunFrameOp(FrameOp& op, bool abc_held, bool& done)
{
    switch (op.type)
    {
    case FrameOp::Type::WAIT:
        done = --op.count <= 0;
        return true;
    case FrameOp::Type::PAUSE_OR_INPUT:
        // A/B/C held ends the pause at once
        if (abc_held)
        {
            done = true;
            return false;
        }
        done = --op.count <= 0;
        return true;
    case FrameOp::Type::WAIT_FOR_INPUT:
    case FrameOp::Type::CONTINUE_PROMPT:
    {
        // Wait for A/B/C to be released, then pressed, reading them after each vblank. The prompt
        // blinks the down arrow meanwhile.
        const bool prompt = op.type == FrameOp::Type::CONTINUE_PROMPT;
        if (op.count == 0)
        {
            arrow_blink = 0;
            op.count = 1;
            return true;
        }
        if (prompt)
        {
            UpdateContinueArrow();
        }
        if (op.count == 1)
        {
            if (!abc_held)
            {
                op.count = 2;
            }
            return true;
        }
        if (abc_held)
        {
            done = true;
            arrow_visible = false;
            return false;
        }
        return true;
    }
    case FrameOp::Type::DRAW_GLYPH:
        RenderGlyph(op);
        break;
    case FrameOp::Type::SCROLL_STEP:
        ScrollStep();
        done = true;
        return true;
    case FrameOp::Type::CLEAR:
        ClearBuffer();
        break;
    case FrameOp::Type::SHOW:
        box_visible = true;
        break;
    case FrameOp::Type::HIDE:
        box_visible = false;
        break;
    case FrameOp::Type::TALK_BLIP:
        if (talk_blip_handler)
        {
            talk_blip_handler(static_cast<uint8_t>(op.count));
        }
        break;
    }
    done = true;
    return false;
}

void DialogueBox::PushWait(int frames)
{
    if (frames > 0)
    {
        frame_ops.push_back({FrameOp::Type::WAIT, frames});
    }
}

// Draw a glyph's set pixels in the given colour; the background shows through the rest
void DialogueBox::RenderGlyph(const FrameOp& op)
{
    if (!op.glyph)
    {
        return;
    }
    const uint8_t* pixels = op.glyph->pixels.data();
    for (int row = 0; row < op.count && row < GLYPH_HEIGHT; ++row)
    {
        const int py = op.y + row;
        for (int col = 0; col < GLYPH_COLUMNS; ++col)
        {
            const int px = op.x + col;
            if (pixels[row * GLYPH_WIDTH + col] && px >= 0 && px < BUFFER_WIDTH && py >= 0 && py < buffer_height)
            {
                buffer[py * BUFFER_WIDTH + px] = op.colour;
            }
        }
    }
    buffer_dirty = true;
}

// Move the text up 2px, feeding in background at the bottom
void DialogueBox::ScrollStep()
{
    const std::size_t shift = SCROLL_STEP_ROWS * BUFFER_WIDTH;
    std::move(buffer.begin() + shift, buffer.end(), buffer.begin());
    std::fill(buffer.end() - shift, buffer.end(), BACKGROUND_COLOUR);
    buffer_dirty = true;
}

void DialogueBox::ClearBuffer()
{
    std::fill(buffer.begin(), buffer.end(), BACKGROUND_COLOUR);
    buffer_dirty = true;
}

// The blink timer advances 8 a frame; the arrow shows while its top bit is clear
void DialogueBox::UpdateContinueArrow()
{
    arrow_blink += 8;
    arrow_visible = (arrow_blink & 0x80) == 0;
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

// Advance of a glyph (PrintChar/_measureRowWidth): for each row, the rightmost set pixel's column + 2
// (1 for an empty row); the widest row + 1
int DialogueBox::MeasureAdvance(const TextFont::Glyph& glyph)
{
    int widest = 0;
    for (int row = 0; row < GLYPH_HEIGHT; ++row)
    {
        int row_width = 1;
        for (int col = GLYPH_COLUMNS - 1; col >= 0; --col)
        {
            if (glyph.pixels[row * GLYPH_WIDTH + col])
            {
                row_width = col + 2;
                break;
            }
        }
        widest = std::max(widest, row_width);
    }
    return widest + 1;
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

void DialogueBox::UpdateBufferTexture(SDL_Renderer* renderer)
{
    if (!buffer_texture)
    {
        buffer_texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, BUFFER_WIDTH, buffer_height);
        if (!buffer_texture)
        {
            throw std::runtime_error(std::string("Unable to create textbox texture: ") + SDL_GetError());
        }
        SDL_SetTextureScaleMode(buffer_texture, SDL_SCALEMODE_PIXELART);
        buffer_dirty = true;
    }
    if (!buffer_dirty)
    {
        return;
    }
    const auto& colours = palette->GetSdlColours();
    std::vector<uint8_t> rgba(buffer.size() * 4);
    for (std::size_t i = 0; i < buffer.size(); ++i)
    {
        const SDL_Color c = buffer[i] < colours.size() ? colours[buffer[i]] : SDL_Color{0, 0, 0, 0xFF};
        rgba[i * 4 + 0] = c.r;
        rgba[i * 4 + 1] = c.g;
        rgba[i * 4 + 2] = c.b;
        rgba[i * 4 + 3] = c.a;
    }
    SDL_UpdateTexture(buffer_texture, nullptr, rgba.data(), BUFFER_WIDTH * 4);
    buffer_dirty = false;
}

void DialogueBox::Draw(SDL_Renderer* renderer)
{
    if (!box_visible)
    {
        return;
    }
    UpdateBufferTexture(renderer);

    // Draw the box from its tilemap: glyph buffer tiles map onto the buffer (each 8px column of
    // a line is a top and bottom tile pair), the frame comes from the HUD tileset - in-game only:
    // in a menu, the menu's textbox is the frame
    const float tile_size = 8 * scale;
    const uint16_t text_tile_count = static_cast<uint16_t>(TEXT_COLUMNS * area.lines * 2);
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
                    static_cast<float>((cell % TEXT_COLUMNS) * 8),
                    static_cast<float>((cell / TEXT_COLUMNS) * LINE_HEIGHT + (n % 2) * 8),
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

    if (arrow_visible)
    {
        arrow->DrawTile(renderer, Texture::Tile(0), x + area.arrow_x * scale, y + area.arrow_y * scale, scale, scale);
    }
}
