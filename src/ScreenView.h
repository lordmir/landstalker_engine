#ifndef _SCREEN_VIEW_H_
#define _SCREEN_VIEW_H_

#include "Graphics.h"
#include "IDrawable.h"
#include "screens/Screen.h"

#include <memory>

// A static screen (screens::Shown) drawn in the middle of the window, at the rooms' pixel size if it fits
// (Graphics::GetScreenFrame), with the window's black around it. In three parts, as the HUD goes between
// the first two: the island map's Friday flies over it.
class ScreenView
{
public:
    // max_texture: the largest texture to make, for the tests (0: the renderer's own limit)
    explicit ScreenView(std::shared_ptr<Graphics> graphics, int max_texture = 0);
    ~ScreenView();
    ScreenView(const ScreenView&) = delete;
    ScreenView& operator=(const ScreenView&) = delete;

    // What to draw from now on (none: null), with its colours as they are now: to be called before each
    // frame is drawn, and with none as the screen's program or its pictures go. Its pictures have their
    // textures until it's called without them. Throws std::runtime_error if the renderer can't hold one.
    void Show(const screens::Shown* shown);

    // The pictures, back to front; the sprites, the first in front; the overlays, back to front. They draw
    // what they were last shown, beyond the frame too.
    const std::shared_ptr<IDrawable>& GetPictures() const { return pictures; }
    const std::shared_ptr<IDrawable>& GetSprites() const { return sprites; }
    const std::shared_ptr<IDrawable>& GetOverlays() const { return overlays; }

    // Draw slot pictures from 8-bit textures, as is done unless the renderer does better with 32-bit ones
    // (the software one: see RoomView), or from 32-bit ones. For the tests
    void UseIndexedTextures(bool indexed);

private:
    struct State;
    std::shared_ptr<State> state; // The parts' too
    std::shared_ptr<IDrawable> pictures, sprites, overlays;
};

#endif // _SCREEN_VIEW_H_
