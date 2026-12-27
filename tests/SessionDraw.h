#ifndef _TESTS_SESSION_DRAW_H_
#define _TESTS_SESSION_DRAW_H_

// What the engine DRAWS of a player's RoomSession, headless, for the tests and the scenarios
// (watch: drawn): a RoomView in a window of SDL's dummy video driver, drawn by SDL's software
// renderer (no window shows), given the session's room and sprites by the engine's own glue
// (src/SessionSprites.h) as main.cpp gives them: the room and the sheets and palettes at a room
// change, the sheets and palettes again when a tick says they changed (Events::sprites_changed),
// the tile frames and the room's colours after each tick, and each frame the session's listed
// sprites (RoomSession::GetSprites). Then the sprites are read back from the render: which frame of
// its sheet each shows, if any, in its colours where it stands.
//
// Not drawn here: what main.cpp draws besides the listed sprites (Friday, the quake's debris, the
// hit overlays: a sprite whose overlay shows reads as not shown), the HUD and the textbox (and so
// the textbox's sprite mask), and the fades (the colours stay full: SetColourState isn't called).
// The sprites are read from a render without the room's layers, so the room's high-priority tiles
// don't hide them: what is checked is the sprite drawn, not the room over it (room_view_sprites_test
// checks those).

#include "AssetSource.h"
#include "RoomSession.h"
#include "RoomView.h"
#include "state/GameState.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class Graphics;
struct SDL_Surface;

class SessionDraw
{
public:
    // A view of width x height game pixels (even: the session's view, SetViewSize), the player in
    // the assets' sheet and colours (state's sword and armour; none: none). Throws if SDL can't
    // make the window and renderer, or the player's sheet can't be read.
    SessionDraw(const AssetSource& assets, const GameState* state, int width = 320, int height = 224);
    ~SessionDraw();
    SessionDraw(const SessionDraw&) = delete;
    SessionDraw& operator=(const SessionDraw&) = delete;

    // The room the session has just entered (main.cpp's ShowRoom: the room, then SetRoomSprites)
    void Enter(const RoomSession& session);
    // After each of the session's ticks (OnTick, not Hold), what main.cpp's ApplySessionEvents
    // gives the view: a room changed to (SetRoom, SetRoomSprites), a door's or a swap's map
    // (RefreshMap), the sheets and palettes again (RefreshChangedSprites), the tile frames and the
    // room's colours; the player's colours again for a flash or a sword worn (player_palette_changed)
    void ApplyEvents(const RoomSession& session);
    // Draw the frame (main.cpp's ShowSprites: the listed sprites, the camera on the player)
    void Show(const RoomSession& session);

    // Sprite N as the last Show drew it (0 the player, else the 1-based slot: the room's entity
    // N - 1), at the place and in the colours the session has for it now (its entity's, not its
    // listing's): the frame of its sheet that shows best there (unmirrored or mirrored as its pose
    // is), and how much of it shows
    struct Seen
    {
        bool shown = false;   // At least half of that frame's opaque pixels show in its colours
        int frame = -1;       // That frame (an index into its sheet's frames); -1 if not shown
        bool posed = false;   // Shown, and the frame its pose has now (ChooseSheetFrame)
        int matched = 0;      // How many of that frame's opaque pixels show in its colours...
        int opaque = 0;       // ...of how many
        int key = -1;         // Its sprite (sheet) id
    };
    Seen Look(const RoomSession& session, int sprite) const;

    // The draws the glue gave the view in the last Show (front first)
    const std::vector<RoomView::SpriteDraw>& GetDraws() const { return draws; }
    // The last Show's frame drawn whole (the room's layers and the sprites) to a BMP file; false
    // (SDL_GetError says why) if it can't be
    bool SaveBmp(const std::string& path);

private:
    std::shared_ptr<Graphics> graphics;
    std::unique_ptr<RoomView> view;
    std::shared_ptr<const SpriteSheet> player_sheet;
    std::array<uint16_t, 16> player_colours{};
    const AssetSource& assets;
    const GameState* state;
    int width;
    int height;
    std::vector<RoomView::SpriteDraw> draws;
    SDL_Surface* sprites_only = nullptr; // The last Show's sprites, without the room's layers
    void SetPlayerColours();
    // The colours a palette reference draws in now
    std::array<uint16_t, 16> Colours(const RoomSession& session, const SpritePaletteRef& palette) const;
};

#endif // _TESTS_SESSION_DRAW_H_
