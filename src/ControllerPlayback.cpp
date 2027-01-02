#include "ControllerPlayback.h"

#include <algorithm>
#include <cstdio>

namespace
{
    // A step's two bytes (buttons, timer), and the $80 that ends a sequence, as the ROM packs them
    constexpr uint32_t STEP_BYTES = 2;
    constexpr uint32_t END_BYTES = 1;
    // A buttons byte with bit 7 set ends the sequence as ProcessControlScript reads it (bmi
    // _scriptEnd, gameloop.asm:79): the $80, or a step holding START, which no archive has
    constexpr uint8_t END_BIT = 0x80;

    std::string Hex(uint32_t value, int digits)
    {
        char text[16];
        std::snprintf(text, sizeof(text), "$%0*X", digits, value);
        return text;
    }
}

ControllerPlayback::ControllerPlayback(std::shared_ptr<const InputPlaybackRules> rules_)
    : rules(std::move(rules_))
{
    uint32_t at = 0;
    if (rules)
    {
        for (const InputPlaybackRules::Sequence& sequence : rules->sequences)
        {
            starts.push_back(at);
            at += static_cast<uint32_t>(sequence.steps.size()) * STEP_BYTES + END_BYTES;
        }
    }
    starts.push_back(at);
}

std::size_t ControllerPlayback::Count() const
{
    return rules ? rules->sequences.size() : 0;
}

uint32_t ControllerPlayback::PackedStart(std::size_t k) const
{
    return starts.at(k);
}

std::optional<std::size_t> ControllerPlayback::SequenceAt(uint32_t at) const
{
    // The last sequence starting at or before it, if its bytes reach it
    const auto after = std::upper_bound(starts.begin(), starts.end() - 1, at);
    if (after == starts.begin())
    {
        return std::nullopt;
    }
    const std::size_t k = static_cast<std::size_t>(after - starts.begin()) - 1;
    if (at >= starts[k + 1])
    {
        return std::nullopt;
    }
    return k;
}

std::optional<std::size_t> ControllerPlayback::Sequence() const
{
    return SequenceAt(offset);
}

std::size_t ControllerPlayback::Step() const
{
    const auto k = SequenceAt(offset);
    if (!k || offset < starts[*k] + STEP_BYTES)
    {
        return 0;
    }
    return (offset - starts[*k]) / STEP_BYTES - 1;
}

std::string ControllerPlayback::SequenceName(std::size_t k) const
{
    std::string text = std::to_string(k);
    if (rules && k < rules->sequences.size() && !rules->sequences[k].name.empty())
    {
        text += " (" + rules->sequences[k].name + ")";
    }
    return text;
}

void ControllerPlayback::Say(const std::string& line) const
{
    if (log)
    {
        log("playback: " + line);
    }
}

void ControllerPlayback::SayEnded()
{
    if (ended)
    {
        Say("sequence " + SequenceName(*ended) + " from " + Name(owner) + " ended");
        ended.reset();
    }
}

bool ControllerPlayback::Start(std::size_t k, const Owner& by)
{
    if (k >= Count())
    {
        Say("sequence " + std::to_string(k) + " from " + Name(by) + " ignored: the table has " + std::to_string(Count()) +
            " sequences");
        return false;
    }
    const InputPlaybackRules::Step& first = rules->sequences[k].steps.at(0);
    // A door that starts its sequence again each frame its gate holds says so once, and so does an
    // ice floor that starts its slide again as it ends
    if (owner == by && ((Active() && started == k) || ended == k))
    {
        ended.reset();
    }
    else
    {
        SayEnded();
        Say("sequence " + SequenceName(k) + " started by " + Name(by));
    }
    word = static_cast<uint16_t>(first.buttons << 8 | first.timer);
    offset = PackedStart(k) + STEP_BYTES;
    owner = by;
    started = k;
    return true;
}

void ControllerPlayback::Lock(const Owner& by)
{
    SayEnded();
    if (!(word == LOCK_WORD && owner == by))
    {
        Say("locked by " + Name(by));
    }
    word = LOCK_WORD;
    owner = by;
    started.reset();
}

void ControllerPlayback::SetWord(uint16_t value, const Owner& by)
{
    if (value == 0)
    {
        Stop(by);
        return;
    }
    if (value == LOCK_WORD)
    {
        Lock(by);
        return;
    }
    SayEnded();
    if (!(word == value && owner == by))
    {
        Say("W set to " + Hex(value, 4) + " by " + Name(by));
    }
    word = value;
    owner = by;
    started.reset();
}

void ControllerPlayback::Stop(const Owner& by)
{
    SayEnded();
    if (Active())
    {
        Say("stopped by " + Name(by) + " (was " + Describe() + ")");
    }
    word = 0;
    owner = by;
    started.reset();
}

void ControllerPlayback::Reset()
{
    SayEnded();
    word = 0;
    owner = {};
    started.reset();
}

std::optional<uint8_t> ControllerPlayback::Read()
{
    if (word == 0)
    {
        SayEnded();
        return std::nullopt;                                   // :71 beq _liveInput
    }
    const uint8_t buttons = Buttons();                         // :72, the pad this frame
    if (Timer() == InputPlaybackRules::HOLD_TIMER)
    {
        return buttons;                                        // :73-74 _keepInput
    }
    const uint8_t timer = static_cast<uint8_t>(Timer() - 1);   // :75 subq.b
    if (timer != 0)
    {
        word = static_cast<uint16_t>(buttons << 8 | timer);    // :76, :85
        return buttons;
    }
    // :77-82: the next step, read from the offset (which isn't moved past the $80 that ends it)
    const auto k = SequenceAt(offset);
    const std::size_t index = k ? (offset - starts[*k]) / STEP_BYTES : 0;
    const InputPlaybackRules::Step* next = k && index < rules->sequences[*k].steps.size() ? &rules->sequences[*k].steps[index] : nullptr;
    if (!next || (next->buttons & END_BIT))
    {
        // :79 bmi _scriptEnd, :91: this frame reads the pad
        if (started)
        {
            ended = started; // Said unless it starts again at once (SayEnded)
        }
        else
        {
            Say("sequence " + (k ? SequenceName(*k) : std::string("?")) + " from " + Name(owner) + " ended");
        }
        word = 0;
        started.reset();
        return std::nullopt;
    }
    word = static_cast<uint16_t>(next->buttons << 8 | next->timer);
    offset += STEP_BYTES;
    return buttons;
}

ControllerPlayback::Saved ControllerPlayback::Snapshot() const
{
    return Saved{word, offset, owner, started, ended};
}

void ControllerPlayback::Restore(const Saved& saved)
{
    word = saved.word;
    offset = saved.offset;
    owner = saved.owner;
    started = saved.started;
    ended = saved.ended;
}

std::string ControllerPlayback::Name(const Owner& owner)
{
    using Kind = Owner::Kind;
    switch (owner.kind)
    {
    case Kind::NONE: return "none";
    case Kind::DOOR: return "door";
    case Kind::ICE: return "ice";
    case Kind::BEHAVIOUR: return "B" + std::to_string(owner.behaviour) + " e" + std::to_string(owner.slot);
    case Kind::CSA: return "cutscene";
    case Kind::RECOIL: return "recoil";
    case Kind::DEATH: return "death";
    case Kind::STUN: return "stun";
    case Kind::ROOM: return "room load";
    case Kind::LUA: return "Lua";
    case Kind::SCENARIO: return "scenario";
    case Kind::DEBUG: return "debug";
    case Kind::GUARD: return "the softlock guard";
    }
    return "?";
}

std::string ControllerPlayback::ButtonLetters(uint8_t buttons)
{
    static constexpr char LETTERS[] = "UDLRBCAS"; // Bits 0-7 (controls.inc's CTRLBF_*)
    std::string text;
    for (int bit = 0; bit < 8; ++bit)
    {
        if (buttons & (1 << bit))
        {
            text += LETTERS[bit];
        }
    }
    return text.empty() ? "-" : text;
}

std::string ControllerPlayback::Describe() const
{
    if (!Active())
    {
        return "off";
    }
    if (Locked())
    {
        return "locked (" + Name(owner) + ")";
    }
    std::string text;
    if (const auto k = Sequence())
    {
        text = "seq " + std::to_string(*k) + " step " + std::to_string(Step() + 1) + "/" +
               std::to_string(rules->sequences[*k].steps.size()) + " ";
    }
    text += ButtonLetters(Buttons()) + " " +
            (Timer() == InputPlaybackRules::HOLD_TIMER ? std::string("hold") : "t=" + std::to_string(Timer())) + " W=" +
            Hex(word, 4) + " off=" + Hex(offset, 1) + " (" + Name(owner) + ")";
    return text;
}
