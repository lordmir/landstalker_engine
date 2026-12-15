#include "DialogueBox.h"
#include "Keyboard.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <string>

namespace
{
    // English character codes (code/include/constants/charset/charset_en.inc)
    constexpr uint16_t CHR_SPACE = 0x00;
    constexpr uint16_t CHR_ELLIPSIS_DOT = 0x40;
    constexpr uint16_t CHR_BEGIN_TALK = 0x47;        // ':' - arms talk mode wherever it is printed
    constexpr uint16_t CHR_STR_BEGIN = 0x55;         // End of string
    constexpr uint16_t CHR_SELECTION_POINT = 0x56;   // First control code
    constexpr uint16_t CHR_HYPHENATION_POINT = 0x69; // Word-wrap hints, found in inserted names
    constexpr uint16_t CHR_BREAKING_SPACE = 0x6A;
    constexpr uint16_t CHR_BREAK_POINT = 0x6B;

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
    constexpr uint16_t CTRL_INVALID = 0xFFFF;

    // ControlChars: handler for each code from CHR_SELECTION_POINT on
    constexpr std::array<uint16_t, 19> CONTROL_CHARS =
    {
        CTRL_NO_OP_ARROW, CTRL_NEWLINE_UNLESS_HOME, CTRL_NEWLINE, CTRL_PAUSE_1S, CTRL_NUMBER,
        CTRL_SPEAKER_NAME, 0x07, 0x06, CTRL_WAIT_FOR_INPUT, CTRL_ITEM_NAME, CTRL_POP_NAME,
        0x18, CTRL_CONTINUE_PROMPT, CTRL_NEWLINE_AND_PROMPT, CTRL_PAUSE_1S_OR_INPUT,
        CTRL_PAUSE_1_5S_OR_INPUT, CTRL_PAUSE_2S_OR_INPUT, 0x17, CTRL_TEXT_COLOUR
    };

    // Glyph buffer: 36 8px columns by 3 16px lines
    constexpr int TEXT_COLUMNS = 36;
    constexpr int TEXT_LINES = 3;
    constexpr int LINE_HEIGHT = 16;
    constexpr int BUFFER_WIDTH = TEXT_COLUMNS * 8;
    constexpr int BUFFER_HEIGHT = TEXT_LINES * LINE_HEIGHT;
    constexpr int WRAP_X = 0x114;      // New line before any character past this
    constexpr int LAST_LINE_Y = 0x30;  // Scroll when the cursor moves below this
    constexpr int SCROLL_STEPS = 8;    // 2px per frame
    constexpr int SCROLL_STEP_ROWS = 2;
    constexpr uint16_t TEXT_TILE_BASE = 0x528; // VRAM tile the glyph buffer is copied to
    constexpr uint8_t BACKGROUND_COLOUR = 0x0A;
    constexpr uint8_t DEFAULT_TEXT_COLOUR = 0x0B;

    // MainFont: 15 rows of 16 bits per glyph, of which the leftmost 12 pixels are drawn
    constexpr int GLYPH_BYTES = 30;
    constexpr int GLYPH_ROWS = 15;
    constexpr int GLYPH_COLUMNS = 12;
    constexpr int SPACE_ADVANCE = 8;

    // Continue prompt: 16x16 sprite at VDP ($1A0, $148) = screen (288, 200), box at screen line 160
    constexpr int ARROW_SIZE = 16;
    constexpr int ARROW_X = 288;
    constexpr int ARROW_Y = 40;

    // Pause lengths in frames (Sleep and the pause loops run d0+1 times)
    constexpr int FRAMES_1S = 60;
    constexpr int FRAMES_1_5S = 90;
    constexpr int FRAMES_2S = 120;

    // Rearrange a 2x2-tile VDP sprite (tiles in column order) into a linear 16px-wide 4bpp image
    std::vector<uint8_t> SpriteToLinear(const std::vector<uint8_t>& vdp)
    {
        constexpr int TILE_BYTES = 32, TILE_ROW_BYTES = 4, ROW_BYTES = ARROW_SIZE / 2;
        std::vector<uint8_t> out(ARROW_SIZE * ROW_BYTES);
        for (int tile = 0; tile < 4 && (tile + 1) * TILE_BYTES <= static_cast<int>(vdp.size()); ++tile)
        {
            const int tile_x = tile / 2;
            const int tile_y = tile % 2;
            for (int row = 0; row < 8; ++row)
            {
                std::memcpy(&out[(tile_y * 8 + row) * ROW_BYTES + tile_x * TILE_ROW_BYTES],
                    &vdp[tile * TILE_BYTES + row * TILE_ROW_BYTES], TILE_ROW_BYTES);
            }
        }
        return out;
    }
}

DialogueBox::DialogueBox(std::shared_ptr<Graphics> graphics, std::shared_ptr<const AssetLoader> assets,
    std::shared_ptr<Texture> ui_tiles, std::shared_ptr<Palette> palette, float x, float y, float scale)
    : graphics(graphics)
    , assets(assets)
    , ui_tiles(ui_tiles)
    , palette(palette)
    , x(x)
    , y(y)
    , scale(scale)
    , text_colour(DEFAULT_TEXT_COLOUR)
{
    if (!assets->IsEnglish())
    {
        throw std::runtime_error("The dialogue engine only supports English (US/UK) ROMs so far");
    }
    tilemap = assets->GetTextboxTilemap("TextBoxTilemap");
    font = assets->GetTilesetPixels("MainFont");
    BuildGlyphWidths();
    arrow = std::make_unique<Texture>(graphics, SpriteToLinear(assets->GetTilesetPixels("DownArrowGfx")), ARROW_SIZE, ARROW_SIZE, 4);
    arrow->SetColours(palette->GetSdlColours());
    buffer.assign(BUFFER_WIDTH * BUFFER_HEIGHT, BACKGROUND_COLOUR);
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
        StartString(string_id);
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

void DialogueBox::StartString(uint16_t string_id)
{
    // InitStringVars: line home back to $01, talk mode off, items popped from the first slot again
    string = assets->GetMainString(string_id);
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
        uint16_t word = inserted.front();
        inserted.pop_front();
        if (word == CHR_HYPHENATION_POINT || word == CHR_BREAK_POINT)
        {
            continue;
        }
        if (word == CHR_BREAKING_SPACE)
        {
            word = CHR_SPACE;
        }
        c = {false, word};
        return true;
    }
    if (string_pos >= string.size())
    {
        return false;
    }
    const uint16_t code = string[string_pos++];
    if (code == CHR_STR_BEGIN)
    {
        return false;
    }
    if (code < CHR_STR_BEGIN)
    {
        c = {false, code};
        return true;
    }
    const std::size_t index = code - CHR_SELECTION_POINT;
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
    if (c.value == CHR_BEGIN_TALK)
    {
        // Lines now start at $11, and the speaker's voice blips start
        talk_mode = true;
        talk_blip_counter = 1;
    }
    TalkTick(c.value);
    DrawGlyph(c.value);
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
        inserted.push_back(CHR_BEGIN_TALK);
        inserted.push_back(CHR_SPACE);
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
        // Decimal without leading zeroes; digit glyphs "0"-"9" are codes 1-10
        inserted.clear();
        for (const char digit : std::to_string(numeric_value))
        {
            inserted.push_back(static_cast<uint16_t>(digit - '0' + 1));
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
void DialogueBox::TalkTick(uint16_t glyph)
{
    if (talk_blip_counter == 0 || glyph == CHR_SPACE || glyph == CHR_ELLIPSIS_DOT)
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

void DialogueBox::DrawGlyph(uint16_t glyph)
{
    if (glyph == CHR_SPACE)
    {
        cursor_x += SPACE_ADVANCE;
        return;
    }
    FrameOp op{FrameOp::Type::DRAW_GLYPH};
    op.glyph = glyph;
    op.x = cursor_x;
    op.y = cursor_y;
    op.colour = text_colour;
    frame_ops.push_back(op);
    cursor_x += glyph < glyph_advance.size() ? glyph_advance[glyph] : 0;
}

// Back to the line home on the next line, scrolling the box up a line if it was the last
void DialogueBox::NewLine()
{
    cursor_x = GetLineHome();
    cursor_y += LINE_HEIGHT;
    if (cursor_y > LAST_LINE_Y)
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
    if ((op.glyph + 1) * GLYPH_BYTES > static_cast<int>(font.size()))
    {
        return;
    }
    const uint8_t* rows = font.data() + op.glyph * GLYPH_BYTES;
    for (int row = 0; row < GLYPH_ROWS; ++row)
    {
        const uint16_t bits = static_cast<uint16_t>((rows[row * 2] << 8) | rows[row * 2 + 1]);
        const int py = op.y + row;
        for (int col = 0; col < GLYPH_COLUMNS; ++col)
        {
            const int px = op.x + col;
            if ((bits & (0x8000 >> col)) && px >= 0 && px < BUFFER_WIDTH && py >= 0 && py < BUFFER_HEIGHT)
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
bool DialogueBox::ReadABCButtons()
{
    auto& keyboard = Keyboard::GetInstance();
    for (auto key : {SDL_SCANCODE_Z, SDL_SCANCODE_X, SDL_SCANCODE_C, SDL_SCANCODE_RETURN, SDL_SCANCODE_SPACE})
    {
        if (keyboard.IsKeyPressed(key))
        {
            return true;
        }
    }
    return false;
}

// Advance of each glyph (PrintChar/_measureRowWidth): for each row, the rightmost set pixel's
// column + 2 (1 for an empty row); the widest row + 1. A space advances 8.
void DialogueBox::BuildGlyphWidths()
{
    const std::size_t glyph_count = font.size() / GLYPH_BYTES;
    glyph_advance.assign(glyph_count, SPACE_ADVANCE);
    for (std::size_t glyph = 1; glyph < glyph_count; ++glyph)
    {
        int widest = 0;
        for (int row = 0; row < GLYPH_ROWS; ++row)
        {
            const uint8_t* bytes = font.data() + glyph * GLYPH_BYTES + row * 2;
            const uint16_t bits = static_cast<uint16_t>((bytes[0] << 8) | bytes[1]);
            int row_width = 1;
            for (int col = GLYPH_COLUMNS - 1; col >= 0; --col)
            {
                if (bits & (0x8000 >> col))
                {
                    row_width = col + 2;
                    break;
                }
            }
            widest = std::max(widest, row_width);
        }
        glyph_advance[glyph] = static_cast<uint8_t>(widest + 1);
    }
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
        buffer_texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, BUFFER_WIDTH, BUFFER_HEIGHT);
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
    // a line is a top and bottom tile pair), the frame comes from the HUD tileset
    const float tile_size = 8 * scale;
    const uint16_t text_tile_count = TEXT_COLUMNS * TEXT_LINES * 2;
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
            else
            {
                const Texture::Tile tile((index - tilemap.base) & TilemapData::INDEX_MASK,
                    (value & TilemapData::VFLIP) != 0, (value & TilemapData::HFLIP) != 0);
                ui_tiles->DrawTile(renderer, tile, dx, dy, scale, scale);
            }
        }
    }

    if (arrow_visible)
    {
        arrow->DrawTile(renderer, Texture::Tile(0), x + ARROW_X * scale, y + ARROW_Y * scale, scale, scale);
    }
}
