#ifndef _TESTS_FIXED_CUTSCENE_DIALOGUE_H_
#define _TESTS_FIXED_CUTSCENE_DIALOGUE_H_

#include "cutscenes/CutsceneDialogue.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

// The tests' cutscene dialogue (the seam's double, never shipped): every dialogue takes `frames`
// frozen frames (Tick false), then is over with no frame (Tick true), and leaves `latch` as the
// Yes/No answer when it has one (none: the latch is left as it is). `error` faults the cutscene
// at the dialogue's end; `missing` answers the capability check (none: every dialogue can run). It
// records the requests it got, and the ids the capability check asked about.
namespace cutscene_test
{
class FixedCutsceneDialogue : public cutscene::CutsceneDialogue
{
public:
    explicit FixedCutsceneDialogue(int frames_in = 1, std::optional<uint8_t> latch_in = std::nullopt)
        : frames(frames_in), latch(latch_in) {}

    int frames;                   // K: the frozen frames each dialogue takes
    std::optional<uint8_t> latch; // g_YesNoPromptResult as each leaves it ($FF Yes, 0 No), or none
    std::string error;            // Result's error
    std::vector<cutscene::DialogueRequest> seen;
    int ticks = 0;                // The Ticks of the last dialogue (the frames, and the one with none)
    std::function<std::string(std::optional<uint16_t>)> missing;
    mutable std::vector<std::optional<uint16_t>> asked;

    // A fixed answer, as a prompt leaves the latch: Yes $FF (st), No 0 (clr.b)
    void AnswerYes(bool yes) { latch = static_cast<uint8_t>(yes ? 0xFF : 0x00); }

    void Begin(const cutscene::DialogueRequest& request) override
    {
        seen.push_back(request);
        ticks = 0;
    }
    bool Tick(const Joypad&) override
    {
        return ++ticks > frames;
    }
    cutscene::DialogueResult Result() const override { return {latch, error}; }
    std::string Missing(std::optional<uint16_t> id) const override
    {
        asked.push_back(id);
        return missing ? missing(id) : std::string();
    }
};
} // namespace cutscene_test

#endif // _TESTS_FIXED_CUTSCENE_DIALOGUE_H_
