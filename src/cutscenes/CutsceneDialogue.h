#ifndef _CUTSCENE_DIALOGUE_H_
#define _CUTSCENE_DIALOGUE_H_

#include "Player.h"

#include <cstdint>
#include <optional>
#include <string>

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
    // (say) The box left up after the text, for another say or dialogue to go on in it (else it is
    // closed, as a script word with bit 14 closes it)
    bool keep = false;
    // The item whose post-use runs the dialogue (PostUseShortcake's PlayCutsceneScript), -1 for a
    // cutscene's: the Lua dialogue hook's argument
    int item = -1;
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
    // What dialogue id needs that the seam can't give it (the capability check's, before anything of
    // the cutscene runs): "" if it can run. A computed id (a `{local}`: id none) needs what any of
    // the table's entries needs.
    virtual std::string Missing(std::optional<uint16_t> /*id*/) const { return {}; }
};

} // namespace cutscene

#endif // _CUTSCENE_DIALOGUE_H_
