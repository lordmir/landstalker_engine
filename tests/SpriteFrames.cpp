// sprite_frames_test: the sheet frame shown for a pose (ChooseSheetFrame, SpriteGraphics.h) on
// hand-made sheets. Past an animation's end the game reads on into the frame lists after it
// (LoadSpriteFrame doesn't check, spriterender.asm:222-236; SpriteAnimationFrames lays each sprite's
// lists one after another in its animations' order), so those frames are the game's (exact); past
// the sheet's last animation, or a frame the sheet hasn't, a stand-in (not exact). Needs no ROM or
// archive.
#include "Check.h"

#include "SpriteGraphics.h"

#include <cstdint>
#include <cstdio>
#include <optional>
#include <vector>

namespace
{
    SpriteSheet MakeSheet(std::vector<std::vector<uint16_t>> animations, std::size_t frames)
    {
        SpriteSheet sheet;
        sheet.frame_width = sheet.frame_height = 8;
        sheet.frames.assign(frames, std::vector<uint8_t>(64, 1));
        sheet.animations = std::move(animations);
        return sheet;
    }

    // The frame shown for (animation, frame), and whether it's the game's; -1 none
    std::pair<int, bool> Shown(const SpriteSheet& sheet, std::size_t animation, std::size_t frame)
    {
        const std::optional<SheetFrame> shown = ChooseSheetFrame(sheet, SpritePose{animation, frame, false});
        return shown ? std::make_pair(static_cast<int>(shown->index), shown->exact) : std::make_pair(-1, false);
    }

    void CheckOverrun()
    {
        // Spinner-like: animation 1's fifth frame is animation 2's first
        const SpriteSheet sheet = MakeSheet({{0, 1, 0, 2}, {3, 4, 5, 6}, {7, 8}, {9}}, 10);
        CHECK(Shown(sheet, 1, 3) == std::make_pair(6, true));
        CHECK(Shown(sheet, 1, 4) == std::make_pair(7, true));
        CHECK(Shown(sheet, 1, 5) == std::make_pair(8, true));
        CHECK(Shown(sheet, 1, 6) == std::make_pair(9, true));
        CHECK(Shown(sheet, 0, 4) == std::make_pair(3, true));
        CHECK(Shown(sheet, 0, 10) == std::make_pair(9, true));
        // Past the last animation (the next sprite's lists): the same frame counting round its own
        CHECK(Shown(sheet, 1, 7) == std::make_pair(6, false));
        CHECK(Shown(sheet, 3, 1) == std::make_pair(9, false));
        // An empty list in between has no frames to read
        const SpriteSheet gap = MakeSheet({{0}, {}, {2, 3}}, 4);
        CHECK(Shown(gap, 0, 1) == std::make_pair(2, true));
        CHECK(Shown(gap, 0, 2) == std::make_pair(3, true));
        // A frame the sheet hasn't (an edited archive): a stand-in
        const SpriteSheet missing = MakeSheet({{0, 1}, {5, 2}}, 3);
        CHECK(Shown(missing, 0, 2) == std::make_pair(0, false));
        CHECK(Shown(missing, 0, 3) == std::make_pair(2, true));
        CHECK(Shown(missing, 1, 0) == std::make_pair(0, false));
    }
}

int main()
{
    CheckOverrun();
    std::printf("sprite_frames_test: %d checks, %d failed\n", check::passed + check::failed, check::failed);
    return check::failed == 0 ? 0 : 1;
}
