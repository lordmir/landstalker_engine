#include "cutscenes/ScriptedCutsceneDialogue.h"

#include "GameText.h"

#include <cstdio>
#include <utility>

namespace cutscene
{
ScriptedCutsceneDialogue::ScriptedCutsceneDialogue(const Landstalker::Dialogue::DialogueData& data_in, dialogue::GainItemRules gain_item_in,
                                                   dialogue::ScriptText& text_in, dialogue::ScriptWorld& world_in, Host* host_in)
    : data(data_in), gain_item(std::move(gain_item_in)), text(text_in), world(world_in), host(host_in)
{
}

ScriptedCutsceneDialogue::~ScriptedCutsceneDialogue() = default;

std::vector<std::string> ScriptedCutsceneDialogue::Missing(uint16_t id) const
{
    if (id >= data.cutscenes.size())
    {
        return {"no cutscene dialogue " + std::to_string(id) + " (dialogue/cutscene_dialogue.yaml has " + std::to_string(data.cutscenes.size()) +
                ")"};
    }
    dialogue::ScriptContext context;
    context.kind = dialogue::ScriptContext::Kind::CUTSCENE;
    return dialogue::ScriptRunner::Missing(data, gain_item, data.cutscenes[id], context, world.GetCapabilities());
}

std::string ScriptedCutsceneDialogue::Label() const
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "cutscene dialogue $%03X", static_cast<unsigned int>(request.id));
    return buffer;
}

void ScriptedCutsceneDialogue::Begin(const DialogueRequest& r)
{
    Drop();
    request = r;
    error.clear();
    texts.clear();
    runner.reset();
    active = true;
    if (host)
    {
        host->Acquire();
        acquired = true;
    }
    if (r.text)
    {
        // cutscene.say: the text in the box, its input wait, the box closed unless kept
        GameText said = TextFromCodes(*r.text);
        if (said.empty() || !said.back().Is(TextChar::Control::WAIT_FOR_INPUT))
        {
            said.push_back(TextChar::Ctrl(TextChar::Control::WAIT_FOR_INPUT));
        }
        if (!text.DisplayCustomText(std::move(said)))
        {
            error = "the textbox can't print a cutscene.say text";
            return;
        }
        if (!r.keep)
        {
            text.ClearTextbox();
        }
        TextRequest shown;
        shown.kind = TextRequest::Kind::CUTSCENE;
        shown.text = *r.text;
        texts.push_back(std::move(shown));
        return;
    }
    // PlayCutsceneScript: the entry, nothing set up before it
    if (r.id >= data.cutscenes.size())
    {
        error = Missing(r.id).front();
        return;
    }
    runner = std::make_unique<dialogue::ScriptRunner>(data, gain_item, text, world);
    if (!runner->StartCutscene(r.id))
    {
        error = Label() + " can't run: " + runner->Error();
        runner.reset();
        return;
    }
    if (host)
    {
        host->Hook(r.id, r.item);
    }
}

bool ScriptedCutsceneDialogue::Tick(const Joypad& pad)
{
    if (!active)
    {
        return true;
    }
    if (!error.empty())
    {
        Finish();
        return true;
    }
    const dialogue::TextPad text_pad{pad.a, pad.b, pad.c, pad.left, pad.right, pad.up, pad.down, pad.start};
    if (!runner)
    {
        // A say: the box's frames until it is idle
        bool took = false;
        while (!took && text.Busy())
        {
            took = text.Step(text_pad);
        }
        if (host)
        {
            host->Record(std::move(texts));
        }
        texts.clear();
        if (took)
        {
            return false;
        }
        Finish();
        return true;
    }
    const dialogue::ScriptRunner::Yield yield = runner->Tick(text_pad);
    for (const dialogue::ScriptEvent& e : runner->TakeEvents())
    {
        if (e.kind != dialogue::ScriptEvent::Kind::STRING)
        {
            continue;
        }
        TextRequest shown;
        shown.kind = TextRequest::Kind::CUTSCENE;
        shown.string_id = static_cast<uint16_t>(e.value);
        shown.speaker = e.items[0];
        shown.talk_sfx = e.sfx;
        if (e.number != 0)
        {
            shown.number = e.number;
        }
        texts.push_back(std::move(shown));
    }
    if (host)
    {
        host->Record(std::move(texts));
    }
    texts.clear();
    switch (yield)
    {
    case dialogue::ScriptRunner::Yield::FRAME:
        return false;
    case dialogue::ScriptRunner::Yield::DONE:
        break;
    case dialogue::ScriptRunner::Yield::UNSUPPORTED:
        error = Label() + " stopped: " + runner->Error();
        break;
    case dialogue::ScriptRunner::Yield::END_GAME:
        error = Label() + " ends the game (EndGame), which the engine doesn't";
        break;
    }
    Finish();
    return true;
}

void ScriptedCutsceneDialogue::Finish()
{
    active = false;
    runner.reset();
    if (!error.empty() && host)
    {
        host->Log("A cutscene dialogue didn't run: " + error);
    }
    if (acquired)
    {
        acquired = false;
        if (host)
        {
            host->Release();
        }
    }
}

void ScriptedCutsceneDialogue::Drop()
{
    active = false;
    runner.reset();
    texts.clear();
    if (acquired)
    {
        acquired = false;
        if (host)
        {
            host->Release();
        }
    }
}
} // namespace cutscene
