#include "ActionSequence.h"

#include "MusicClock.h"

const char* KindName(TextRequest::Kind kind)
{
    switch (kind)
    {
    case TextRequest::Kind::CHEST: return "chest";
    case TextRequest::Kind::TALK: return "talk";
    case TextRequest::Kind::SIGN: return "sign";
    case TextRequest::Kind::SHOP: return "shop";
    case TextRequest::Kind::GAIN_ITEM: return "gain_item";
    case TextRequest::Kind::DEBUG: return "debug";
    case TextRequest::Kind::CUTSCENE: return "cutscene";
    case TextRequest::Kind::PRINT_TEXT: return "print_text";
    }
    return "?";
}

void ActionSequence::Wait(int frames)
{
    if (frames > 0)
    {
        Op op;
        op.kind = Op::Kind::WAIT;
        op.frames = frames;
        ops.push_back(std::move(op));
    }
}

void ActionSequence::OpenText(int frames)
{
    Op op;
    op.kind = Op::Kind::OPEN_TEXT;
    op.frames = frames;
    ops.push_back(std::move(op));
}

void ActionSequence::Print(TextRequest request)
{
    Op op;
    op.kind = Op::Kind::PRINT;
    op.text = std::move(request);
    ops.push_back(std::move(op));
}

void ActionSequence::CloseText()
{
    Op op;
    op.kind = Op::Kind::CLOSE_TEXT;
    op.frames = TEXT_CLOSE_FRAMES;
    ops.push_back(std::move(op));
}

void ActionSequence::MusicWait(uint8_t channel)
{
    Op op;
    op.kind = Op::Kind::MUSIC_WAIT;
    op.channel = channel;
    ops.push_back(std::move(op));
}

void ActionSequence::Sound(uint8_t id)
{
    Op op;
    op.kind = Op::Kind::SOUND;
    op.sound = id;
    ops.push_back(std::move(op));
}

void ActionSequence::Apply(std::function<void()> apply, std::string label)
{
    Op op;
    op.kind = Op::Kind::APPLY;
    op.apply = std::move(apply);
    op.label = std::move(label);
    ops.push_back(std::move(op));
}

void ActionSequence::Run(std::function<bool(const Joypad& live, Frame& frame)> run, std::string label)
{
    Op op;
    op.kind = Op::Kind::RUN;
    op.run = std::move(run);
    op.label = std::move(label);
    ops.push_back(std::move(op));
}

void ActionSequence::Clear()
{
    ops.clear();
    current.reset();
    left = 0;
    started = false;
    taken = 0;
}

bool ActionSequence::Step(ActionTextHost* host, MusicClock* clock, const Joypad& live, Frame& frame)
{
    for (;;)
    {
        if (current)
        {
            // The op taking frames: this frame is one of them, unless it's over
            switch (current->kind)
            {
            case Op::Kind::PRINT:
                if (started)
                {
                    if (host)
                    {
                        host->Tick(live);
                    }
                    if (!host || host->Done())
                    {
                        current.reset();
                        continue;
                    }
                }
                started = true;
                ++taken;
                return true;
            case Op::Kind::RUN:
            {
                // (Run on a copy: it may clear the sequence, as a cutscene that abandons the talk
                // does)
                const auto run = current->run;
                if (run && run(live, frame))
                {
                    ++taken;
                    return true;
                }
                if (current && current->kind == Op::Kind::RUN)
                {
                    current.reset();
                }
                continue;
            }
            case Op::Kind::MUSIC_WAIT:
                // WaitUntilZ80Ready: a VBlank, then the flag; again until it's set
                if (started && (!clock || clock->ChannelDone(current->channel)))
                {
                    current.reset();
                    continue;
                }
                started = true;
                ++taken;
                return true;
            default:
                if (left > 0)
                {
                    --left;
                    ++taken;
                    return true;
                }
                current.reset();
                continue;
            }
        }
        if (ops.empty())
        {
            return false;
        }
        Op op = std::move(ops.front());
        ops.pop_front();
        started = false;
        switch (op.kind)
        {
        case Op::Kind::SOUND:
            frame.sounds.push_back(op.sound);
            if (clock)
            {
                clock->Command(op.sound);
            }
            break;
        case Op::Kind::APPLY:
            if (op.apply)
            {
                op.apply();
            }
            break;
        case Op::Kind::OPEN_TEXT:
            if (host)
            {
                host->Open();
            }
            left = op.frames;
            current = std::move(op);
            break;
        case Op::Kind::CLOSE_TEXT:
            if (host)
            {
                host->Close();
            }
            left = op.frames;
            current = std::move(op);
            break;
        case Op::Kind::PRINT:
            if (host)
            {
                host->Print(op.text);
            }
            frame.texts.push_back(op.text);
            current = std::move(op);
            break;
        case Op::Kind::WAIT:
            left = op.frames;
            current = std::move(op);
            break;
        case Op::Kind::MUSIC_WAIT:
        case Op::Kind::RUN:
            current = std::move(op);
            break;
        }
    }
}
