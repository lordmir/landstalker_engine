#ifndef _ACTION_SEQUENCE_H_
#define _ACTION_SEQUENCE_H_

#include "Player.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class MusicClock;

// What an action asks the textbox to show (the game's PrintString and its text script)
struct TextRequest
{
    enum class Kind
    {
        CHEST,
        TALK,
        SIGN,
        SHOP,
        GAIN_ITEM,
        DEBUG,
        CUTSCENE,   // A cutscene dialogue's string (cutscene::ScriptedCutsceneDialogue: the speaker, the first text item)
        PRINT_TEXT, // EB_PrintText's string (an entity's PrintText)
    };
    Kind kind = Kind::CHEST;
    // A string of the game's (the main strings, by id), or (DE's chest) GetItemFoundString's index
    // by the item's article; or the engine's own text, the placeholders' (in the dialogue's
    // control codes: {INSERT_SPEAKER_NAME}, {INSERT_ITEM_NAME}, {INSERT_NUMBER}, {NEWLINE},
    // {WAIT_FOR_INPUT})
    std::optional<uint16_t> string_id;
    std::optional<uint16_t> article_index;
    std::string text;
    // The speaker (g_SpeakerCharId) and their voice (g_TalkSoundEffect)
    std::optional<uint16_t> speaker;
    uint8_t talk_sfx = 0;
    // g_CurrentTextItem (after the speaker's name, if there's a speaker: g_TextItemSlot1) and
    // g_PrintNumericDwordValue, as the string prints them
    std::optional<uint16_t> item;
    std::optional<uint32_t> number;
    // The dialogue slot spoken as, and the entity (its body's index - 1), if any
    int slot = -1;
    int entity = -1;
};

const char* KindName(TextRequest::Kind kind);

// The textbox the actions' text shows in: main's DialogueBox, or the tests' HeadlessText. Open and
// Close start the box's opening and closing (the sequence counts their frames); Print shows a
// request and waits for the player (Done); Tick is each frame while printing, with the joypad as
// read live (the text reads the joypad itself, not the game's pad).
class ActionTextHost
{
public:
    virtual ~ActionTextHost() = default;
    virtual void Open() = 0;
    virtual void Print(const TextRequest& request) = 0;
    virtual void Tick(const Joypad& live) = 0;
    virtual bool Done() const = 0;
    virtual void Close() = 0;
    // OpenTextbox (the debug menu's redraw): the box's text cleared, its cursor home, the box shown
    virtual void Reopen() { Open(); }
};

// The frames an action stops the game for, scripted (the game's code runs them inline, waiting for
// VBlanks: Sleep, the textbox's set-up and close, RestoreBGM's wait for the sound driver): each op
// one or more whole frames, or none (Sound, Apply: done as the next op starts). The frame the
// action starts on is the first op's first: Step is called once on it and once a tick after,
// until it says it's done; the rest of that last frame then runs from :32.
class ActionSequence
{
public:
    // The frames the textbox's set-up takes (SetUpTextbox: ClearTextboxTiles, DMACopyTextboxTiles,
    // LoadTextboxGraphics' FlushDMACopyQueue and ReloadTextboxSprites' VBlank, textbox.asm:65-100:
    // three WaitUntilVBlanks), one more if it waits for the block copies (ActionRules::Text), and
    // its close (SetUpTextDisplay: CloseTextbox's two)
    static constexpr int TEXT_OPEN_FRAMES = 3;
    static constexpr int TEXT_CLOSE_FRAMES = 2;

    // What a frame of it did
    struct Frame
    {
        std::vector<uint8_t> sounds;
        std::vector<TextRequest> texts; // Printed this frame
    };

    struct Op
    {
        enum class Kind
        {
            WAIT,       // frames
            OPEN_TEXT,  // frames (TEXT_OPEN_FRAMES, + 1 for the block copies' wait)
            PRINT,      // text: until the host is Done, at least a frame
            CLOSE_TEXT, // frames
            MUSIC_WAIT, // channel: at least a frame, until the clock says it's done
            SOUND,      // sound (none)
            APPLY,      // apply (none)
            RUN,        // run: a frame of it each frame (from the one it starts in) until it says it's over
        };
        Kind kind = Kind::WAIT;
        int frames = 0;
        TextRequest text;
        uint8_t channel = 0;
        uint8_t sound = 0;
        std::function<void()> apply;
        std::string label; // For the record (Apply's)
        std::function<bool(const Joypad&, Frame&)> run;
    };

    void Wait(int frames);
    void OpenText(int frames);
    void Print(TextRequest request);
    void CloseText();
    void MusicWait(uint8_t channel);
    void Sound(uint8_t id);
    void Apply(std::function<void()> apply, std::string label = {});
    // Something that runs frame by frame (a dialogue script, a cutscene a talk queued): called as the
    // sequence gets to it and on each frame after, with the joypad as read live and the frame's
    // record (its sounds, its texts), until it returns false (over: no frame taken by that call,
    // the next op starts in the same frame); true, it took the frame
    void Run(std::function<bool(const Joypad& live, Frame& frame)> run, std::string label = {});

    bool Empty() const { return ops.empty() && !current; }
    void Clear();
    // The running op goes on, the rest is dropped: a talk's cutscene that loads a room, whose pops
    // skip the rest of the talk
    void DropQueued() { ops.clear(); }

    // Runs it for a frame: true if it took the frame (the game still stopped), false once it's
    // over (its last instant ops run; nothing more to wait for). host may be null (the text then
    // closes at once, and a print takes a frame); clock null (a music wait takes a frame).
    bool Step(ActionTextHost* host, MusicClock* clock, const Joypad& live, Frame& frame);
    // The frames taken so far
    int FramesTaken() const { return taken; }

private:
    std::deque<Op> ops;
    std::optional<Op> current; // The op taking frames, and how many it has left
    int left = 0;
    bool started = false;
    int taken = 0;
};

#endif // _ACTION_SEQUENCE_H_
