#ifndef _CUTSCENE_DIALOGUE_H_
#define _CUTSCENE_DIALOGUE_H_

#include "ActionSequence.h"
#include "GameText.h"
#include "Player.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>

namespace dialogue
{
class TextPrinter;
}

// The seam between the cutscene runner and LoadCutsceneDialogue (dialogueactions.asm): the game
// plays the cutscene dialogue's script there (PlayCutsceneScript: its text, its Yes/No prompt and
// its own actions) and leaves the prompt's answer in g_YesNoPromptResult ($FF for Yes, 0 for No).
// The runner never touches the box itself: after LoadCutsceneDialogue's flush frame it calls Begin,
// then Tick once a Step. Each Tick that returns false took a frozen frame; the one that returns
// true took none, and the cutscene goes on in that same Step (the CSA's code runs on in the frame
// of the script's last VBlank, as ScriptRunner's DONE: "no frame taken by this call"). So a
// dialogue of K frames costs the cutscene 1 + K frames, and a timed one (hold) 1 + K + hold. Then
// the runner faults the cutscene on Result's error, and writes the latch from Result when it has
// one (a test's double: a scripted dialogue writes the RAM latch itself).
namespace cutscene
{
struct DialogueRequest
{
    uint16_t id = 0;              // The cutscene dialogue id
    std::optional<uint32_t> hold; // ShowCutsceneDialogueAndWait: frames the box stays up after, with no input (d1 + 1, at least 1)
    uint16_t cutscene = 0;        // The CSA id, for the log and the debug overlay
    // (API 12) A Lua body's cutscene.say: the box shows this text (the text format's {CODES}), no
    // table entry
    std::optional<std::string> text;
};

struct DialogueResult
{
    std::optional<uint8_t> yes_no; // The latch to write (g_YesNoPromptResult), or none to leave it
    std::string error;             // Why the dialogue couldn't run (or stopped): the cutscene faults
};

class CutsceneDialogue
{
public:
    virtual ~CutsceneDialogue() = default;
    virtual void Begin(const DialogueRequest& request) = 0;
    // The dialogue's next frozen frame: false when this call took one, true once the dialogue is
    // over (this call took no frame)
    virtual bool Tick(const Joypad& pad) = 0;
    virtual DialogueResult Result() const = 0;
};

// The stub the user chose until the cutscene dialogue scripts run (the cutscene design, §3): a box
// that shows the dialogue's id and its cutscene, and answers every Yes/No question No (the latch
// cleared, as clr.b g_YesNoPromptResult does). The dialogue's script is never run: no items, gold or
// flags from it. A debug switch makes it answer Yes instead ($FF, as st does): logged, never saved.
//
// With a TextPrinter it prints the text at the printer's speed; an untimed box waits for A, B or C
// on the real pad, read by the printer. With a text host instead (SetTextHost: play's DialogueBox,
// RoomSession's) the text is a TextRequest of kind CUTSCENE (its lines in {NEWLINE}, the wait
// {WAIT_FOR_INPUT}), the box done when the host is; the box stays up after it until CloseText (the
// cutscene's `textbox: clear`, or its end). Without either (the scenarios) every box takes a fixed
// number of frames (at least 1). Each way, the frame in which the box gets done is its last: the
// Tick after it says it's over, with no frame.
class PlaceholderCutsceneDialogue final : public CutsceneDialogue
{
public:
    using LogFunction = std::function<void(const std::string&)>;

    // printer: none for the fixed frame count
    explicit PlaceholderCutsceneDialogue(dialogue::TextPrinter* printer = nullptr, int frames = 1, LogFunction log = {});

    // The text host the box prints in (not owned; null: the printer, or the fixed frames)
    void SetTextHost(ActionTextHost* host) { text_host = host; }
    // The box the host shows, closed (Close: the host's own frames): whether one was up
    bool CloseText();
    // The text as a TextRequest's (in the control codes' braces)
    std::string RequestText(const DialogueRequest& request) const;
    // The last box's text, for the debug overlay ("" before any)
    const DialogueRequest* Current() const { return begun ? &request : nullptr; }

    // The box's text: "Cutscene dialogue $01B / Cutscene022 (CSA_0016)", the input wait only when
    // the box isn't timed
    GameText Text(const DialogueRequest& request) const;

    // The debug switch: answer Yes (true) or No (the default)
    void SetAnswerYes(bool yes);
    bool AnswersYes() const { return yes; }
    void SetFrames(int frames);

    void Begin(const DialogueRequest& request) override;
    bool Tick(const Joypad& pad) override;
    DialogueResult Result() const override;

private:
    // The box's frame: true if it got done in it
    bool TickFrame(const Joypad& pad);

    dialogue::TextPrinter* printer;
    ActionTextHost* text_host = nullptr;
    bool text_open = false;
    bool begun = false;
    int frames;
    LogFunction log;
    bool yes = false;
    DialogueRequest request;
    int ticks = 0;
    bool started = false;
    bool finished = false; // The box got done in the last Tick's frame
    std::set<uint16_t> logged;
};
} // namespace cutscene

#endif // _CUTSCENE_DIALOGUE_H_
