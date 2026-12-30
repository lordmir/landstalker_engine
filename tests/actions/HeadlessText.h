#ifndef _TESTS_ACTIONS_HEADLESS_TEXT_H_
#define _TESTS_ACTIONS_HEADLESS_TEXT_H_

// The textbox and sound driver the tests run an action's frames against (RoomSession::SetTextHost,
// SetMusicClock), without a window or sound:
// - HeadlessText: a text shows for prompt_frames frames if that's set; else until the player lets
//   go of A, B and C and then presses one (the press that started the action doesn't count: it
//   must be let go first, as the game's prompt wants a fresh press). Each text printed is kept.
// - TestMusicClock: a channel is done done_after frames after the last command (0: at once).

#include "ActionSequence.h"
#include "MusicClock.h"

#include <vector>

class HeadlessText : public ActionTextHost
{
public:
    explicit HeadlessText(int prompt_frames = 0) : prompt_frames(prompt_frames) {}
    void Open() override { ++opened; }
    void Print(const TextRequest& request) override
    {
        printed.push_back(request);
        frames = 0;
        released = false;
        done = false;
    }
    void Tick(const Joypad& live) override
    {
        ++frames;
        const bool held = live.a || live.b || live.c;
        if (prompt_frames > 0)
        {
            done = frames >= prompt_frames;
            return;
        }
        if (!held)
        {
            released = true;
        }
        else if (released)
        {
            done = true;
        }
    }
    bool Done() const override { return done; }
    void Close() override { ++closed; }

    int prompt_frames = 0;
    std::vector<TextRequest> printed;
    int opened = 0;
    int closed = 0;

private:
    int frames = 0;
    bool released = false;
    bool done = false;
};

class TestMusicClock : public MusicClock
{
public:
    explicit TestMusicClock(int done_after = 0) : done_after(done_after) {}
    void Command(uint8_t command) override
    {
        commands.push_back(command);
        since = 0;
    }
    void Advance() override { ++since; }
    bool ChannelDone(uint8_t) const override { return since >= done_after; }

    int done_after = 0;
    std::vector<uint8_t> commands;

private:
    int since = 1 << 20;
};

#endif // _TESTS_ACTIONS_HEADLESS_TEXT_H_
