// sound_queue_tests: the game's sound queue (src/SoundQueue.h: Trap00Handler and ProcessSoundQueue)
// on hand-made words: the four slots and the fifth trap's overwrite, one entry a VBlank, music sent
// and pushed, a repeat of the stack's top dropped at the VBlank that takes it (that VBlank used up),
// checked against the top whatever the depth, the driver's commands ($FD-$FF) leaving the stack, $FB's
// pop (the last byte kept) and resend, $F0's wait, $FC's level, bit 7's fade-in parameter, a word
// whose id is 0, and the depth's cap; and the session's sounds queued in their order
// (QueueSessionSounds). Needs no ROM or archive: sound_queue_oracle_test runs the same against each
// release's own code.
#include "Check.h"
#include "SessionSounds.h"
#include "SoundQueue.h"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace
{
    // The commands the VBlanks wrote to $1FFF, one entry per VBlank (-1: none)
    std::vector<int> Run(SoundQueue& q, int vblanks, bool ready = true)
    {
        std::vector<int> sent;
        for (int i = 0; i < vblanks; ++i)
        {
            const auto s = q.Vblank(ready);
            sent.push_back(s.command ? *s.command : -1);
        }
        return sent;
    }

    std::string Text(const std::vector<int>& values)
    {
        std::string text;
        for (const int v : values)
        {
            text += (text.empty() ? "" : " ") + std::to_string(v);
        }
        return text;
    }
    void CheckSent(const std::vector<int>& got, const std::vector<int>& want, int line)
    {
        check::Report(got == want, __FILE__, line, "sent " + Text(got) + ", not " + Text(want));
    }
// (Each side once: Run changes the queue)
#define CHECK_SENT(got, ...) CheckSent((got), std::vector<int>{__VA_ARGS__}, __LINE__)

    void TestSlots()
    {
        SoundQueue q;
        q.Trap(0); // nothing
        CHECK(q.Words() == (std::array<uint16_t, 4>{}));
        CHECK_SENT(Run(q, 1), -1);
        // Effects, one a VBlank, in order; the fifth over the fourth
        for (const uint16_t id : {0x41, 0x42, 0x43, 0x44, 0x45})
        {
            q.Trap(id);
        }
        CHECK(q.Words() == (std::array<uint16_t, 4>{0x41, 0x42, 0x43, 0x45}));
        CHECK_SENT(Run(q, 5), 0x41, 0x42, 0x43, 0x45, -1);
        CHECK_EQ(q.Top(), 0);
        CHECK_EQ(q.Depth(), 0);
    }

    void TestMusic()
    {
        SoundQueue q;
        // A behaviour's boss music, the effects after it
        q.Trap(0x012F);
        q.Trap(0x41);
        auto s = q.Vblank(true);
        CHECK(s.command == std::optional<uint8_t>(0x2F));
        CHECK(s.fade_in == std::optional<uint8_t>(0x0F));
        CHECK(!s.music_level);
        CHECK_EQ(q.Top(), 0x2F);
        CHECK_EQ(q.Depth(), 1);
        s = q.Vblank(true);
        CHECK(s.command == std::optional<uint8_t>(0x41));
        CHECK(!s.fade_in); // an effect above $40
        CHECK_EQ(q.Top(), 0x2F);
        // The same track again is dropped at its VBlank, which is used: the effect behind it goes a
        // VBlank later (a repeat dropped as it's queued would send it at once)
        q.Trap(0x2F);
        q.Trap(0x42);
        CHECK_SENT(Run(q, 3), -1, 0x42, -1);
        CHECK_EQ(q.Depth(), 1);
        // A room's track: sent and pushed, even though the room's own music (g_BGM) isn't read
        q.Trap(0x03);
        CHECK_SENT(Run(q, 1), 0x03);
        CHECK_EQ(q.Top(), 0x03);
        CHECK_EQ(q.Depth(), 2);
        CHECK(q.Stack()[1] == 0x2F);
        // The ids up to $40 get $0F; $40 is sent but not pushed
        q.Trap(0x40);
        s = q.Vblank(true);
        CHECK(s.command == std::optional<uint8_t>(0x40) && s.fade_in == std::optional<uint8_t>(0x0F));
        CHECK_EQ(q.Top(), 0x03);
        // An effect equal to nothing on the stack is never a repeat
        q.Trap(0x43);
        q.Trap(0x43);
        CHECK_SENT(Run(q, 2), 0x43, 0x43);
    }

    void TestDriverCommands()
    {
        SoundQueue q;
        q.Trap(0x2F);
        Run(q, 1);
        // Fade out, stop, mute: sent, the top left as it was, so the track after them is a repeat
        q.Trap(0xFD);
        q.Trap(0xFE);
        q.Trap(0xFF);
        q.Trap(0x2F);
        CHECK_SENT(Run(q, 4), 0xFD, 0xFE, 0xFF, -1);
        CHECK_EQ(q.Top(), 0x2F);
        CHECK_EQ(q.Depth(), 1);
        // The high byte doesn't matter to them
        q.Trap(0xFFFD);
        CHECK_SENT(Run(q, 1), 0xFD);
    }

    void TestPop()
    {
        SoundQueue q;
        // At depth 0: the top sent again, nothing moved (0 after the RAM clear: written, nothing to
        // the driver)
        q.Trap(0xFB);
        auto s = q.Vblank(true);
        CHECK(s.command == std::optional<uint8_t>(0));
        CHECK(!s.fade_in);
        CHECK_EQ(q.Depth(), 0);
        // Two tracks, then the pop: back to the first, sent with no fade-in
        q.Trap(0x03);
        q.Trap(0x2F);
        q.Trap(0xFB);
        CHECK_SENT(Run(q, 3), 0x03, 0x2F, 0x03);
        CHECK_EQ(q.Top(), 0x03);
        CHECK_EQ(q.Depth(), 1);
        // The pop shifts the rest down and leaves the last byte as it was
        q.SetState({0xFB, 0, 0, 0}, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10}, 10, false);
        s = q.Vblank(true);
        CHECK(s.command == std::optional<uint8_t>(2));
        CHECK(q.Stack() == (std::array<uint8_t, 10>{2, 3, 4, 5, 6, 7, 8, 9, 10, 10}));
        CHECK_EQ(q.Depth(), 9);
        // Popped to depth 0 the top is still a track (whatever the depth), so it's still a repeat
        q.SetState({0xFB, 0x22, 0, 0}, {0x21, 0x22, 0, 0, 0, 0, 0, 0, 0, 0}, 1, false);
        CHECK_SENT(Run(q, 2), 0x22, -1);
        CHECK_EQ(q.Depth(), 0);
        CHECK_EQ(q.Top(), 0x22);
    }

    void TestPush()
    {
        SoundQueue q;
        for (int track = 1; track <= 12; ++track)
        {
            q.Trap(static_cast<uint16_t>(track));
            Run(q, 1);
        }
        CHECK_EQ(q.Depth(), 10);
        CHECK(q.Stack() == (std::array<uint8_t, 10>{12, 11, 10, 9, 8, 7, 6, 5, 4, 3}));
        // A depth past the signed byte's top counts on (cmpi.b #$0A / bge)
        q.SetState({0x05, 0, 0, 0}, {}, 0x80, false);
        Run(q, 1);
        CHECK_EQ(q.Depth(), 0x81);
    }

    void TestWait()
    {
        SoundQueue q;
        q.Trap(0xF0);
        q.Trap(0x41);
        CHECK_SENT(Run(q, 1), -1);
        CHECK(q.Waiting());
        CHECK_SENT(Run(q, 3, false), -1, -1, -1);
        CHECK_SENT(Run(q, 2, true), 0x41, -1);
        CHECK(!q.Waiting());
    }

    void TestParams()
    {
        SoundQueue q;
        // $FC: the param's low nibble to MUSIC_LEVEL, then $FC
        q.Trap(0x37FC);
        auto s = q.Vblank(true);
        CHECK(s.music_level == std::optional<uint8_t>(0x07));
        CHECK(s.command == std::optional<uint8_t>(0xFC));
        CHECK(!s.fade_in);
        // Bit 7: cleared, the param to FADE_IN_PARAMETERS; $AF is track $2F, pushed
        q.Trap(0x05AF);
        s = q.Vblank(true);
        CHECK(s.fade_in == std::optional<uint8_t>(0x05));
        CHECK(s.command == std::optional<uint8_t>(0x2F));
        CHECK_EQ(q.Top(), 0x2F);
        // ... and a repeat of the top whatever its bit 7
        q.Trap(0x09AF);
        CHECK_SENT(Run(q, 1), -1);
        // $F1: effect $71, the param the fade-in
        q.Trap(0x02F1);
        s = q.Vblank(true);
        CHECK(s.command == std::optional<uint8_t>(0x71) && s.fade_in == std::optional<uint8_t>(0x02));
        // $0100 (a behaviour's PlaySound 0): id 0, a track: $0F, 0 written, 0 pushed
        q.Trap(0x0100);
        s = q.Vblank(true);
        CHECK(s.command == std::optional<uint8_t>(0) && s.fade_in == std::optional<uint8_t>(0x0F));
        CHECK_EQ(q.Top(), 0);
        CHECK_EQ(q.Depth(), 2);
        // ... and again: a repeat
        q.Trap(0x0100);
        CHECK(q.Vblank(true) == SoundQueue::Sent{});
        // A hole (the oracle's random states): the first word is taken whatever it is
        q.SetState({0, 0x41, 0, 0}, {0x03}, 1, false);
        s = q.Vblank(true);
        CHECK(s.command == std::optional<uint8_t>(0) && s.fade_in == std::optional<uint8_t>(0x0F));
        CHECK(q.Words() == (std::array<uint16_t, 4>{0x41, 0, 0, 0}));
        CHECK_EQ(q.Top(), 0);
    }

    // A tick's session sounds: its sounds, then its actions', then the room's music
    void TestSessionSounds()
    {
        SoundQueue q;
        RoomSession::Events events;
        events.sounds = {0x2F, 0x41};
        events.action_sounds = {0x05};
        events.music = 0x03;
        // With no places: the sounds, the actions', the room's music
        QueueSessionSounds(events, q);
        CHECK(q.Words() == (std::array<uint16_t, 4>{0x2F, 0x41, 0x05, 0x03}));
        // As the game's code queued them: an action's sound between two others, and the music
        // before, between and after
        const auto queued = [](const std::string& order) {
            // (s: a sound, a: an action's, m: the music, numbered as they come)
            RoomSession::Events e;
            uint8_t next = 0x41;
            for (const char c : order)
            {
                if (c == 's')
                {
                    e.sounds.push_back(next++);
                }
                else if (c == 'a')
                {
                    e.QueueAction(next++);
                }
                else
                {
                    e.QueueMusic(next++);
                }
            }
            SoundQueue r;
            QueueSessionSounds(e, r);
            return r.Words();
        };
        for (const char* order : {"sas", "ssa", "ass", "aas", "msa", "sma", "sam", "asms", "asam", "aams", "mas", "samsa", "m"})
        {
            SoundQueue r;
            for (std::size_t k = 0; k < std::string(order).size(); ++k)
            {
                r.Trap(static_cast<uint16_t>(0x41 + k));
            }
            CHECK_MSG(queued(order) == r.Words(), order);
        }
        // Friday's words whole
        SoundQueue f;
        friday::Frame frame;
        frame.sounds = {0x0164};
        QueueFridaySounds(frame, f);
        CHECK(f.Words() == (std::array<uint16_t, 4>{0x0164, 0, 0, 0}));
    }
}

int main()
{
    TestSlots();
    TestMusic();
    TestDriverCommands();
    TestPop();
    TestPush();
    TestWait();
    TestParams();
    TestSessionSounds();
    std::printf("sound_queue_tests: %d passed, %d failed\n", check::passed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
