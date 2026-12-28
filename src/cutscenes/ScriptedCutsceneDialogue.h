#ifndef _SCRIPTED_CUTSCENE_DIALOGUE_H_
#define _SCRIPTED_CUTSCENE_DIALOGUE_H_

#include "ActionSequence.h"
#include "cutscenes/CutsceneDialogue.h"
#include "dialogue/ScriptRunner.h"

#include <landstalker/dialogue/Dialogue.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// The cutscene dialogue as the game plays it (LoadCutsceneDialogue's PlayCutsceneScript,
// scriptfuncs_dispatch.asm: CutsceneScriptTable's entry run by RunTextCmd) behind the runner's seam:
// the archive's dialogue/cutscene_dialogue.yaml entry run by its own dialogue::ScriptRunner, a frozen
// frame a Tick, on any ScriptText (the session's printer, the oracles' stub text) and ScriptWorld (the
// session's, the oracles' over the game's RAM).
//
// It sets nothing up first, as PlayCutsceneScript doesn't: the speaker, the voice, the text items,
// the number, the box (its up bit, cursor and contents) and the Yes/No latch are as the last talk,
// item or dialogue left them, and the entry's own words and functions change them. The latch is the
// world's (ScriptRam::yes_no), written by the entry itself, so Result has none; it has an error when
// the entry can't run (an id past the table, a capability the world lacks), stops on what can't run
// (UNSUPPORTED) or ends the game (EndGame, which the engine doesn't): the cutscene faults.
//
// A say (the request's text, a Lua body's cutscene.say) runs no entry: the text is printed in the
// same box (its {CODES} parsed), with an input wait at its end unless it has one, then the box is
// closed (ClearTextbox) unless the request keeps it. It fires no hook and writes no latch.
namespace cutscene
{
class ScriptedCutsceneDialogue final : public CutsceneDialogue
{
public:
    // What the dialogue's host gives it (the session's DialogueScripts; none in the tests and oracles)
    class Host
    {
    public:
        virtual ~Host() = default;
        // The printer held for the dialogue's run (the session steps it in the frozen frames) and
        // let go at its end, each once
        virtual void Acquire() = 0;
        virtual void Release() = 0;
        // The Lua dialogue hook (kind 4) as the entry starts: its id, and the item whose post-use runs
        // it (-1: a cutscene's)
        virtual void Hook(uint16_t id, int item) = 0;
        // Each frame's strings, as the box printed them (TextRequests of kind CUTSCENE: the string,
        // the first text item as the speaker, the number, the voice), for the frame's record with the
        // world's sounds of the frame. Called after each Tick that ran the dialogue, with none too.
        virtual void Record(std::vector<TextRequest> texts) = 0;
        virtual void Log(const std::string& message) = 0;
    };

    // Each kept by reference (data, text, world and host outlive the dialogue); host may be null
    ScriptedCutsceneDialogue(const Landstalker::Dialogue::DialogueData& data, dialogue::GainItemRules gain_item, dialogue::ScriptText& text,
                             dialogue::ScriptWorld& world, Host* host = nullptr);
    ~ScriptedCutsceneDialogue() override;

    // What entry id needs that the world's capabilities lack (ScriptRunner::Missing, as a cutscene
    // dialogue): empty, it can run; an id past the table says so
    std::vector<std::string> Missing(uint16_t id) const;
    // (The seam's capability check: none here; the session's host folds it in, CutsceneBox)
    using CutsceneDialogue::Missing;

    void Begin(const DialogueRequest& request) override;
    // The entry's next frozen frame (its ScriptRunner's Tick, the box read with pad's A, B, C, the
    // directions and Start): false when it took one, true once it is over, with no frame
    bool Tick(const Joypad& pad) override;
    DialogueResult Result() const override { return {std::nullopt, error}; }

    // Whether a dialogue is under way (begun, not over)
    bool Running() const { return active; }
    // The run dropped from outside the game (a cutscene cut off): its hold on the printer let go,
    // nothing else (the box is the printer's: its Abort)
    void Drop();

private:
    void Finish();
    std::string Label() const;

    const Landstalker::Dialogue::DialogueData& data;
    dialogue::GainItemRules gain_item;
    dialogue::ScriptText& text;
    dialogue::ScriptWorld& world;
    Host* host;

    DialogueRequest request;
    std::unique_ptr<dialogue::ScriptRunner> runner;
    std::vector<TextRequest> texts; // The say's text, for the first Tick's record
    bool active = false;
    bool acquired = false;
    std::string error;
};
} // namespace cutscene

#endif // _SCRIPTED_CUTSCENE_DIALOGUE_H_
