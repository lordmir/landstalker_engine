#include "RoomSession.h"
#include <cassert>

using Id = VisualEffect::Id;

static RoomGraphics MakeRoom(uint16_t index, uint8_t bgm)
{
    RoomGraphics room;
    room.info.index = room.info.original = index;
    room.info.bgm = bgm;
    room.map.heightmap_width = room.map.heightmap_height = 9;
    room.map.heightmap.assign(81, 8);
    room.map.heightmap[40] = 0;
    for (int x = 15; x <= 17; ++x)
    {
        for (int y = 15; y <= 17; ++y)
        {
            room.warps.push_back({x, y, 1, 1, 222, 15, 15});
        }
    }
    return room;
}

static void CheckPad(uint16_t index, uint8_t bgm, Id out, std::optional<Id> in)
{
    RoomSession session([&](uint16_t destination) {
        assert(destination == 222);
        return MakeRoom(destination, bgm == 7 ? 0 : 7);
    });
    session.Enter(MakeRoom(index, bgm), EntityPosition{16, 16});
    Joypad pad;
    pad.right = true;
    for (int i = 0; i < 60 && !session.IsChangingRoom(); ++i)
    {
        session.OnTick(pad);
    }
    assert(session.IsChangingRoom());
    const auto& fx = session.GetTransition();
    int padSounds = 0, kazaltSounds = 0;
    for (int i = 0; i < VisualEffect::Duration(out); ++i)
    {
        assert(fx.Active() && fx.GetId() == out && session.GetRoomIndex() == index);
        for (auto sound : session.GetEvents().sounds)
        {
            padSounds += sound == 0x4D;
            kazaltSounds += sound == 0x6B;
        }
        session.OnTick({});
    }
    assert(padSounds == (out == Id::TREE_OUT ? 0 : 1));
    assert((kazaltSounds > 0) == (out == Id::NOLE_OUT));
    assert(session.GetEvents().room_changed && session.GetRoomIndex() == 222);
    for (int i = 0; i < RoomSession::LOAD_FRAMES; ++i)
    {
        if (out == Id::NOLE_OUT) assert(fx.Colour(0) == 0xEEE);
        else assert(!fx.Active() && session.GetDarkness() == 7);
        session.OnTick({});
    }
    const int frames = in ? VisualEffect::Duration(*in) : RoomSession::FADE_FRAMES;
    for (int i = 0; i < frames; ++i)
    {
        if (in) assert(fx.Active() && fx.GetId() == *in);
        else assert(!fx.Active() && session.GetDarkness() == 6 - i / 3);
        session.OnTick({});
    }
    assert(!session.IsChangingRoom() && !fx.Active() && session.GetDarkness() == 0);
    session.OnTick({});
    assert(!session.IsChangingRoom());
}

int main()
{
    CheckPad(100, 0, Id::PAD, std::nullopt);
    CheckPad(100, 7, Id::TREE_OUT, Id::TREE_IN);
    CheckPad(170, 7, Id::NOLE_OUT, Id::NOLE_IN);
    CheckPad(170, 0, Id::NOLE_OUT, Id::NOLE_IN);
}
