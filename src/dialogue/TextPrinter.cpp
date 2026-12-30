#include "dialogue/TextPrinter.h"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace dialogue
{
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

    // The glyph buffer's lines: three at most (_lineCellOffsets). The cursor scrolls the box once it
    // moves below its last line ($30 in-game, $20 in menus: _newLine).
    constexpr int MAX_TEXT_LINES = 3;
    constexpr int WRAP_X = 0x114;      // New line before any character past this
    constexpr int SCROLL_STEPS = 8;    // 2px per frame
    constexpr int SCROLL_STEP_ROWS = 2;
    constexpr uint16_t TEXT_TILE_BASE = 0x528; // VRAM tile the glyph buffer is copied to

    // MainFont: 16x15 glyphs, of which the leftmost 12 pixels are drawn
    constexpr int GLYPH_WIDTH = 16;
    constexpr int GLYPH_HEIGHT = 15;
    constexpr int GLYPH_COLUMNS = 12;
    constexpr int OVERLAY_ROWS = 4;    // An accent's rows (_dgOverlay)

    // The continue prompt's 16x16 sprite at VDP ($1A0, $148) = screen (288, 200)
    // (_updateContinueArrow), in either box: the text area's last 16x16, as the in-game box's top is
    // at screen line 160 and the menus' at 176 (SetTextboxHInt), each with its text 8px down
    constexpr int ARROW_SIZE = 16;

    // Pause lengths in frames (Sleep and the pause loops run d0+1 times)
    constexpr int FRAMES_1S = 60;
    constexpr int FRAMES_1_5S = 90;
    constexpr int FRAMES_2S = 120;

    Landstalker::Dialogue::Rules RulesOf(const AssetSource& assets)
    {
        // The archive's, if its dialogue reads; else the defaults (the US release's)
        if (assets.GetDialogueError().empty())
        {
            try
            {
                return assets.GetDialogue().rules;
            }
            catch (const std::exception&)
            {
            }
        }
        return {};
    }
}

const char* TextboxTilemapName(TextLayout layout)
{
    return layout == TextLayout::MENU ? "InventoryTextBoxTilemap" : "TextBoxTilemap";
}

int TextboxTopLine(TextLayout layout)
{
    return layout == TextLayout::MENU ? 0xB0 : 0xA0;
}

TextArea FindTextArea(const TilemapData& map, const std::string& name)
{
    TextArea area;
    bool found = false;
    for (std::size_t ty = 0; ty < map.height; ++ty)
    {
        for (std::size_t tx = 0; tx < map.width; ++tx)
        {
            const int n = (map.tiles[ty * map.width + tx] & TilemapData::INDEX_MASK) - TEXT_TILE_BASE;
            if (n < 0 || n >= TextPrinter::TEXT_COLUMNS * MAX_TEXT_LINES * 2)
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
            area.columns = std::max(area.columns, cell % TextPrinter::TEXT_COLUMNS + 1);
            area.lines = std::max(area.lines, cell / TextPrinter::TEXT_COLUMNS + 1);
        }
    }
    if (!found)
    {
        throw std::runtime_error("graphics/tilemaps/" + name + ".csv has no text area: none of its tiles is the glyph buffer's first");
    }
    area.arrow_x = area.x + TextPrinter::BUFFER_WIDTH - ARROW_SIZE;
    area.arrow_y = area.y + area.lines * TextPrinter::LINE_HEIGHT - ARROW_SIZE;
    return area;
}

TextPrinter::TextPrinter(std::shared_ptr<const AssetSource> assets, std::shared_ptr<const TextFont> font, TextLayout layout)
    : assets(std::move(assets))
    , font(std::move(font))
    , layout(layout)
{
    if (this->font->GetGlyphWidth() != GLYPH_WIDTH || this->font->GetGlyphHeight() != GLYPH_HEIGHT)
    {
        throw std::runtime_error("The dialogue needs a 16x15 font");
    }
    area = FindTextArea(this->assets->GetTextboxTilemap(TextboxTilemapName(layout)), TextboxTilemapName(layout));
    rules = RulesOf(*this->assets);
    buffer_height = area.lines * LINE_HEIGHT;
    buffer.assign(static_cast<std::size_t>(BUFFER_WIDTH * buffer_height), BACKGROUND_COLOUR);
}

// ---------------------------------------------------------------------------
// Requests (scriptfuncs_interpreter.asm)

void TextPrinter::SetSpeaker(uint16_t character, uint8_t sfx)
{
    Queue([this, character, sfx]
    {
        text_items[0] = character;
        talk_sound_effect = sfx;
    });
}

void TextPrinter::SetTalkSound(uint8_t sfx)
{
    Queue([this, sfx] { talk_sound_effect = sfx; });
}

void TextPrinter::SetTextItem(unsigned int slot, uint16_t value)
{
    Queue([this, slot, value] { text_items.at(slot) = value; });
}

void TextPrinter::SetNumber(uint32_t value)
{
    Queue([this, value] { numeric_value = value; });
}

void TextPrinter::LoadTextboxGraphics()
{
    Queue([this] { DoLoadTextboxGraphics(); });
}

void TextPrinter::OpenTextbox()
{
    Queue([this]
    {
        // ReloadTextbox, then the tilemap's DMA (QueueTextboxTilemapDMA, FlushDMACopyQueue). The
        // raster split isn't touched: a box that's down stays down.
        ReloadTextbox();
        PushWait(1);
    });
}

void TextPrinter::ReopenTextbox()
{
    Queue([this]
    {
        if (!box_up)
        {
            DoLoadTextboxGraphics();
            return;
        }
        ReloadTextbox();
        PushWait(1);
    });
}

void TextPrinter::ClearTextbox()
{
    Queue([this]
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

void TextPrinter::SetUpTextbox()
{
    Queue([this]
    {
        // RefreshAndClearTextbox (ReloadTextbox: the tiles' DMA flushed), SetTextboxHInt (a vblank,
        // then the raster split: the box shows), the tilemap's DMA flushed. g_TextboxState isn't
        // touched.
        ReloadTextbox();
        PushWait(1);
        frame_ops.push_back({FrameOp::Type::SHOW});
        PushWait(1);
    });
}

void TextPrinter::SetUpTextDisplay()
{
    Queue([this]
    {
        // SetVDPForTextbox (a vblank, then the raster split back down: the box hidden), then
        // ReloadTextbox. g_TextboxState isn't touched.
        PushWait(1);
        frame_ops.push_back({FrameOp::Type::HIDE});
        ReloadTextbox();
    });
}

void TextPrinter::Abort()
{
    actions.clear();
    frame_ops.clear();
    printing = false;
    first_char = false;
    instant = false;
    string.clear();
    string_pos = 0;
    inserted.clear();
    answer.reset();
    cursor_shown = false;
    arrow_visible = false;
    box_visible = false;
    box_up = false;
    // As LoadTextboxTilemap and ClearTextboxTiles leave it: what a box brought up next starts from
    cursor_x = 1;
    cursor_y = 1;
    text_colour = DEFAULT_TEXT_COLOUR;
    ClearBuffer();
}

void TextPrinter::DisplayText(uint16_t string_id)
{
    Queue([this, string_id]
    {
        DoLoadTextboxGraphics();
        StartString(assets->GetMainString(string_id), false);
    });
}

void TextPrinter::DisplayText(GameText text)
{
    Queue([this, text = std::move(text)]
    {
        DoLoadTextboxGraphics();
        StartString(text, false);
    });
}

bool TextPrinter::PrintTextInstantly(uint16_t string_id)
{
    Queue([this, string_id]
    {
        ReloadTextbox();
        StartString(assets->GetMainString(string_id), true);
    });
    return true;
}

void TextPrinter::Wait(int frames)
{
    Queue([this, frames] { PushWait(frames); });
}

void TextPrinter::YesNo()
{
    // YesNoPrompt: "Yes" at the yes column and "No" at the no column, each printed at once
    // (PrintStringInstantly: drawn whole, then one copy to VRAM), on the line the cursor is on
    Queue([this]
    {
        answer.reset();
        cursor_x = static_cast<int>(rules.yes_no.yes_x);
        StartString(assets->GetMainString(static_cast<std::size_t>(rules.yes_no.yes_string)), true);
    });
    Queue([this]
    {
        cursor_x = static_cast<int>(rules.yes_no.no_x);
        StartString(assets->GetMainString(static_cast<std::size_t>(rules.yes_no.no_string)), true);
    });
    Queue([this]
    {
        // The arrow at the text line's Y (a byte, sign-extended) + CursorY, on Yes; the blink and
        // the fresh-press mask cleared
        prompt_y = static_cast<int8_t>(cursor_y) + static_cast<int>(rules.yes_no.cursor_y);
        prompt_x = static_cast<int>(rules.yes_no.cursor_yes_x);
        arrow_blink = 0;
        prompt_mask = {};
        frame_ops.push_back({FrameOp::Type::YES_NO});
    });
}

void TextPrinter::Call(std::function<void()> action)
{
    Queue(std::move(action));
}

std::optional<bool> TextPrinter::TakeAnswer()
{
    std::optional<bool> taken = answer;
    answer.reset();
    return taken;
}

bool TextPrinter::Busy() const
{
    return !actions.empty() || !frame_ops.empty() || printing;
}

// Bring the box up if it isn't already: clear it, copy the glyph buffer and tilemap to VRAM, and
// set the raster split that makes it visible, each step waiting for vblank.
void TextPrinter::DoLoadTextboxGraphics()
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

// Reset the cursor and colour (LoadTextboxTilemap), clear the glyph buffer (ClearTextboxTiles) and
// copy it to VRAM (DMACopyTextboxTiles)
void TextPrinter::ReloadTextbox()
{
    cursor_x = 1;
    cursor_y = 1;
    text_colour = DEFAULT_TEXT_COLOUR;
    ClearTextboxTiles();
    PushWait(1);
}

void TextPrinter::ClearTextboxTiles()
{
    // US, EUR, DE, FR: a frame first if the game has block copies pending
    if (rules.textbox_waits_for_block_copies)
    {
        frame_ops.push_back({FrameOp::Type::WAIT, -1});
    }
    frame_ops.push_back({FrameOp::Type::CLEAR});
}

// ---------------------------------------------------------------------------
// String printer (stringprint.asm)

void TextPrinter::StartString(GameText text, bool instant_mode)
{
    // InitStringVars: line home back to $01, talk mode off, items popped from the first slot again
    // (PrintString: g_TextFlags 0; PrintStringInstantly: 1, the instant bit)
    string = std::move(text);
    string_pos = 0;
    inserted.clear();
    talk_mode = false;
    instant = instant_mode;
    talk_blip_counter = 0;
    text_item_ptr = 0;
    // An empty string prints nothing: no first character's new line, no copy (_psExit)
    printing = !string.empty() && !string.front().Is(Control::STRING_BEGIN);
    first_char = true;
}

// One iteration of the print loop: fetch a character and process it, queueing any frame operations
void TextPrinter::PrintStep()
{
    Char c;
    if (!GetNextChar(c))
    {
        EndString();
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

// The string's end (or an abort): in instant mode, the buffer's one copy to VRAM
void TextPrinter::EndString()
{
    printing = false;
    if (instant)
    {
        PushWait(1);
    }
}

bool TextPrinter::GetNextChar(Char& c)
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
void TextPrinter::ProcessCharWithWrap(const Char& c)
{
    const bool no_wrap = c.control && (c.value == CTRL_CONTINUE_PROMPT || c.value == CTRL_PAUSE_1_5S_OR_INPUT);
    if (!no_wrap && cursor_x > WRAP_X)
    {
        NewLine();
    }
    ProcessChar(c);
}

void TextPrinter::ProcessChar(const Char& c)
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
    if (!instant)
    {
        PushWait(1); // The glyph buffer is copied to VRAM after every character, waiting for vblank
    }
}

void TextPrinter::HandleControl(uint16_t code)
{
    if (code >= CTRL_TEXT_COLOUR_FIRST && code <= CTRL_TEXT_COLOUR)
    {
        text_colour = static_cast<uint8_t>(PopItem());
        return;
    }
    switch (code)
    {
    case CTRL_ABORT:
        inserted.clear();
        EndString();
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
        // HandleSpeakerName, by the release's rules: on a fresh line, followed by the talk
        // character (which then switches talk mode on) and a space; FR and DE first put the cursor
        // at 0 and pop the items from the first again; JP and BETA print the name only
        const auto& form = rules.speaker_name;
        if (form.newline)
        {
            InsertNewline();
        }
        if (form.reset_items)
        {
            cursor_x = 0;
            text_item_ptr = 0;
        }
        const auto name = assets->GetCharacterName(PopItem());
        inserted.assign(name.begin(), name.end());
        if (form.talk_mode)
        {
            inserted.push_back(TextChar::Char(font->GetTalkMarker()));
            inserted.push_back(TextChar::Char(CHR_SPACE));
        }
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
void TextPrinter::TalkTick(const TextFont::Glyph& glyph)
{
    if (talk_blip_counter == 0 || glyph.silent)
    {
        return;
    }
    ++talk_blip_counter;
    if (talk_blip_counter & 0x02)
    {
        FrameOp op{FrameOp::Type::SOUND};
        op.count = talk_sound_effect;
        frame_ops.push_back(op);
    }
}

// _drawGlyph: draw at the cursor and advance it - by the glyph's measured width, or a fixed amount
// (the space, which draws nothing). An accent's top rows are drawn where the next character goes,
// leaving the cursor where it was (_dgOverlay takes back exactly what PrintChar added).
void TextPrinter::DrawGlyph(const TextFont::Glyph& glyph)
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

// Back to the line home on the next line, scrolling the box up a line if it was the last (in
// instant mode, the buffer copied to VRAM first)
void TextPrinter::NewLine()
{
    if (instant)
    {
        PushWait(1);
    }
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

void TextPrinter::InsertNewline()
{
    if (cursor_x != GetLineHome())
    {
        NewLine();
    }
}

uint16_t TextPrinter::PopItem()
{
    return text_item_ptr < text_items.size() ? text_items[text_item_ptr++] : 0;
}

// ---------------------------------------------------------------------------
// Frame operations

bool TextPrinter::Step(const TextPad& pad)
{
    frame_pad = pad;
    TextPad input = pad;
    if (advance_input && advance_input())
    {
        input.a = true;
    }
    while (true)
    {
        if (!frame_ops.empty())
        {
            bool done = false;
            const bool frame_used = RunFrameOp(frame_ops.front(), input, done);
            if (done)
            {
                frame_ops.pop_front();
            }
            if (frame_used)
            {
                return true;
            }
        }
        else if (printing)
        {
            PrintStep();
        }
        else if (!actions.empty())
        {
            auto action = std::move(actions.front());
            actions.pop_front();
            action();
        }
        else
        {
            return false;
        }
    }
}

// Run (part of) an operation. Returns true if it used up this frame, i.e. waited for vblank.
bool TextPrinter::RunFrameOp(FrameOp& op, const TextPad& pad, bool& done)
{
    const bool abc_held = pad.Abc();
    switch (op.type)
    {
    case FrameOp::Type::WAIT:
        if (op.count < 0)
        {
            // ClearTextboxTiles' wait for the block copies: a frame if there are some
            done = true;
            return block_copies_pending && block_copies_pending();
        }
        done = --op.count <= 0;
        return true;
    case FrameOp::Type::PAUSE_OR_INPUT:
        // A/B/C held ends the pause at once
        ReadPad();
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
        ReadPad();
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
    case FrameOp::Type::YES_NO:
        return RunYesNo(op, pad, done);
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
    case FrameOp::Type::SOUND:
        if (sound_handler)
        {
            sound_handler(static_cast<uint8_t>(op.count));
        }
        break;
    }
    done = true;
    return false;
}

// YesNoPrompt's loop (_ynTick): the arrow shown (or not, in its blink's off half), a vblank, then
// the pad: a fresh B answers No, a fresh A or C where the arrow is (the confirm sound); otherwise
// the buttons held are the ones that can't count next frame, and Right or Left moves the arrow (the
// blink restarting) or, already there, the blink goes on
bool TextPrinter::RunYesNo(FrameOp& op, const TextPad& pad, bool& done)
{
    const auto& prompt = rules.yes_no;
    if (op.count == 0)
    {
        op.count = 1;
        cursor_shown = (arrow_blink & 0x80) == 0;
        return true;
    }
    ReadPad();
    const bool fresh_a = pad.a && prompt_mask.a;
    const bool fresh_b = pad.b && prompt_mask.b;
    const bool fresh_c = pad.c && prompt_mask.c;
    if (fresh_a || fresh_b || fresh_c)
    {
        cursor_shown = false;
        if (fresh_b)
        {
            answer = false; // _ynCancel: B first, silently
        }
        else
        {
            // _ynConfirm: the sound, then carry set for the arrow on Yes (cmpi.w #$D1: X below it)
            if (sound_handler)
            {
                sound_handler(static_cast<uint8_t>(prompt.confirm_sound));
            }
            answer = prompt_x <= prompt.cursor_yes_x;
        }
        done = true;
        return false;
    }
    prompt_mask = {!pad.a, !pad.b, !pad.c, false, false};
    const auto step = static_cast<uint8_t>(prompt.blink_step);
    if (pad.right)
    {
        if (prompt_x == prompt.cursor_no_x)
        {
            arrow_blink = static_cast<uint8_t>(arrow_blink + step);
        }
        else
        {
            prompt_x = static_cast<int>(prompt.cursor_no_x);
            arrow_blink = 0;
        }
    }
    else if (pad.left)
    {
        if (prompt_x == prompt.cursor_yes_x)
        {
            arrow_blink = static_cast<uint8_t>(arrow_blink + step);
        }
        else
        {
            prompt_x = static_cast<int>(prompt.cursor_yes_x);
            arrow_blink = 0;
        }
    }
    else
    {
        arrow_blink = static_cast<uint8_t>(arrow_blink + step);
    }
    cursor_shown = (arrow_blink & 0x80) == 0;
    return true;
}

std::optional<TextPrinter::Cursor> TextPrinter::GetYesNoCursor() const
{
    if (!cursor_shown)
    {
        return std::nullopt;
    }
    return Cursor{prompt_x, prompt_y};
}

void TextPrinter::PushWait(int frames)
{
    if (frames > 0)
    {
        frame_ops.push_back({FrameOp::Type::WAIT, frames});
    }
}

// Draw a glyph's set pixels in the given colour; the background shows through the rest
void TextPrinter::RenderGlyph(const FrameOp& op)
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
void TextPrinter::ScrollStep()
{
    const std::size_t shift = SCROLL_STEP_ROWS * BUFFER_WIDTH;
    std::move(buffer.begin() + shift, buffer.end(), buffer.begin());
    std::fill(buffer.end() - shift, buffer.end(), BACKGROUND_COLOUR);
    buffer_dirty = true;
}

void TextPrinter::ClearBuffer()
{
    std::fill(buffer.begin(), buffer.end(), BACKGROUND_COLOUR);
    buffer_dirty = true;
}

// The blink timer advances 8 a frame; the arrow shows while its top bit is clear
void TextPrinter::UpdateContinueArrow()
{
    arrow_blink += 8;
    arrow_visible = (arrow_blink & 0x80) == 0;
}

// Advance of a glyph (PrintChar/_measureRowWidth): for each row, the rightmost set pixel's column + 2
// (1 for an empty row); the widest row + 1
int TextPrinter::MeasureAdvance(const TextFont::Glyph& glyph)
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
} // namespace dialogue
