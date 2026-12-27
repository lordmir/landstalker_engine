#include "cutscenes/CutsceneDialogue.h"

#include "dialogue/TextPrinter.h"

#include <cstdio>

namespace cutscene
{
namespace
{
    std::string Hex3(unsigned int value)
    {
        char buffer[16];
        std::snprintf(buffer, sizeof(buffer), "$%03X", value);
        return buffer;
    }
    std::string CutsceneLabel(unsigned int id)
    {
        char buffer[48];
        std::snprintf(buffer, sizeof(buffer), "Cutscene%03u (CSA_%04X)", id, id);
        return buffer;
    }
} // namespace

PlaceholderCutsceneDialogue::PlaceholderCutsceneDialogue(dialogue::TextPrinter* printer_in, int frames_in, LogFunction log_in)
    : printer(printer_in), frames(frames_in < 1 ? 1 : frames_in), log(std::move(log_in))
{
}

std::string PlaceholderCutsceneDialogue::RequestText(const DialogueRequest& r) const
{
    if (r.text)
    {
        return *r.text + "{WAIT_FOR_INPUT}";
    }
    std::string text = "Cutscene dialogue " + Hex3(r.id) + "{NEWLINE}" + CutsceneLabel(r.cutscene);
    if (r.answer_tested && !r.hold)
    {
        text += yes ? "{NEWLINE}Yes/No: Yes" : "{NEWLINE}Yes/No: No";
    }
    if (!r.hold)
    {
        text += "{WAIT_FOR_INPUT}";
    }
    return text;
}

bool PlaceholderCutsceneDialogue::CloseText()
{
    if (!text_host || !text_open)
    {
        return false;
    }
    text_open = false;
    text_host->Close();
    return true;
}

GameText PlaceholderCutsceneDialogue::Text(const DialogueRequest& r) const
{
    if (r.text)
    {
        GameText said = TextFromUtf8(*r.text);
        said.push_back(TextChar::Ctrl(TextChar::Control::WAIT_FOR_INPUT));
        return said;
    }
    std::string text = "Cutscene dialogue " + Hex3(r.id) + "\n" + CutsceneLabel(r.cutscene);
    if (r.answer_tested && !r.hold)
    {
        text += yes ? "\nYes/No: Yes" : "\nYes/No: No";
    }
    GameText out = TextFromUtf8(text);
    if (!r.hold)
    {
        out.push_back(TextChar::Ctrl(TextChar::Control::WAIT_FOR_INPUT));
    }
    return out;
}

void PlaceholderCutsceneDialogue::SetAnswerYes(bool answer_yes)
{
    if (answer_yes != yes && log)
    {
        log(std::string("Cutscene dialogue placeholder: Yes/No questions now answered ") + (answer_yes ? "Yes" : "No") + " (debug)");
    }
    yes = answer_yes;
}

void PlaceholderCutsceneDialogue::SetFrames(int frames_in)
{
    frames = frames_in < 1 ? 1 : frames_in;
}

void PlaceholderCutsceneDialogue::Begin(const DialogueRequest& r)
{
    request = r;
    ticks = 0;
    started = false;
    begun = true;
    if (log && !r.text && logged.insert(r.id).second)
    {
        log("Cutscene dialogue " + Hex3(r.id) + " in " + CutsceneLabel(r.cutscene) + ": placeholder box; Yes/No answered " +
            (yes ? "Yes" : "No") + " (placeholder); the dialogue script's own actions were not run");
    }
}

bool PlaceholderCutsceneDialogue::Tick(const Joypad& pad)
{
    ++ticks;
    if (text_host)
    {
        if (!started)
        {
            started = true;
            text_open = true;
            TextRequest text;
            text.kind = TextRequest::Kind::CUTSCENE;
            text.text = RequestText(request);
            text_host->Print(text);
        }
        text_host->Tick(pad);
        return text_host->Done();
    }
    if (!printer)
    {
        return ticks >= frames;
    }
    if (!started)
    {
        started = true;
        printer->DisplayText(Text(request));
    }
    dialogue::TextPad text_pad;
    text_pad.a = pad.a;
    text_pad.b = pad.b;
    text_pad.c = pad.c;
    text_pad.left = pad.left;
    text_pad.right = pad.right;
    printer->Step(text_pad);
    return !printer->Busy();
}

DialogueResult PlaceholderCutsceneDialogue::Result() const
{
    return DialogueResult{static_cast<uint8_t>(yes ? 0xFF : 0x00)};
}
} // namespace cutscene
