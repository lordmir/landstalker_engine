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
// the textbox's sprite mask), and the fades (the colours stay full: SetColourState isn't called),
// but for LookAtScreen, which draws the frame in its colours, the HUD over it.
// The sprites are read from a render without the room's layers, so the room's high-priority tiles
// don't hide them: what is checked is the sprite drawn, not the room over it (room_view_sprites_test
// checks those).

#include "AssetSource.h"
#include "RoomSession.h"
#include "state/GameState.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class Graphics;
class Hud;
class RoomView;
struct SDL_Surface;

class SessionDraw
{
public:
    // A view of width x height game pixels (the session's view, SetViewSize), the player in
    // the assets' sheet and colours (state's sword and armour; none: none). Throws if SDL can't
    // make the window and renderer, or the player's sheet can't be read.
    SessionDraw(const AssetSource& assets, const GameState* state, int width = 320, int height = 224);
    ~SessionDraw();
    SessionDraw(const SessionDraw&) = delete;
    SessionDraw& operator=(const SessionDraw&) = delete;

    // The room the session has just entered (main.cpp's ShowRoom: the room, then SetRoomSprites;
    // first, main.cpp's Init's status icon sheet, by the session's status rules if it has them)
    void Enter(const RoomSession& session);
    // After each of the session's ticks (OnTick, not Hold), what main.cpp's ApplySessionEvents
    // gives the view, by the same glue (session_sprites::ApplyViewEvents: a room changed to,
    // SetRoom and SetRoomSprites; a door's or a swap's map, RefreshMap; the sheets and palettes
    // again, RefreshChangedSprites; the tile frames and the room's colours); then the player's
    // colours again for a flash or a sword worn (player_palette_changed)
    void ApplyEvents(const RoomSession& session);
    // After each frame the session holds for text (Hold, not OnTick), what main.cpp gives the view, by
    // the same glue: the room's colours (session_sprites::ApplyRoomColours: a CRAM write still shows)
    void ApplyHeld(const RoomSession& session);
    // Draw the frame (main.cpp's ShowSprites: the listed sprites, the camera on the player)
    void Show(const RoomSession& session);

    // Sprite N as the last Show drew it (0 the player, else the 1-based slot: the room's entity
    // N - 1), at the place and in the colours the session has for it now (its entity's, not its
    // listing's): the frame of its sheet that shows best there, unmirrored or mirrored, and how
    // much of it shows; if none shows there, the nearest place within 3 pixels where one does
    struct Seen
    {
        bool shown = false;   // At least half of that frame's opaque pixels show in its colours
        int frame = -1;       // That frame (an index into its sheet's frames); -1 if not shown
        bool hflip = false;   // Shown mirrored
        int dx = 0, dy = 0;   // Shown this far from where it stands (looked for within 3 pixels)
        bool posed = false;   // Shown, in the frame and the flip its pose has now (ChooseSheetFrame; an
                              // entity's shown pose: in a slot shared, the frame loaded there last,
                              // RoomEntities::GetShownPose)
        int palette = -1;     // The colours that frame shows in (most of its pixels there): 0 the
                              // room's, 1 the player's (Nigel's, the game's line 2), 2 + K the
                              // entities' own palette K; -1 not shown
        int matched = 0;      // How many of that frame's opaque pixels show in its colours...
        int opaque = 0;       // ...of how many
        int key = -1;         // Its sprite (sheet) id
    };
    Seen Look(const RoomSession& session, int sprite) const;

    // How many draws the glue gave the view in the last Show
    std::size_t CountDraws() const { return draw_count; }
    // How many of those the view hadn't the sheet, the frame or the palette for (RoomView::
    // HasSpriteGraphics: not drawn, as main.cpp's view wouldn't draw them)
    std::size_t CountMissing() const { return missing_count; }
    // The last Show's frame drawn whole (the room's layers and the sprites) to a BMP file; false
    // (SDL_GetError says why) if it can't be
    bool SaveBmp(const std::string& path);

    // The last Show's frame in the colours main.cpp shows it in (watch: screen): the session's fade
    // and effect (session_sprites::ApplyColourState, main.cpp's, for these draws alone), the room's
    // line as ApplyEvents or ApplyHeld last gave it (CRAM line 0: the poison's flash, Gola's and
    // Friday's writes), and the HUD over it (main.cpp's, in its colours under the fade:
    // RoomSession::GetStatusBarDarkness)
    struct Screen
    {
        int backdrop = -1;     // The Genesis colour drawn where neither layer nor sprite is (-1 none)
        int unflashed = 0;     // The pixels no sprite draws whose colour isn't the backdrop's
        int black = 0;         // The pixels no sprite draws that are black
        int sprite_brightest = -1; // The sprites' brightest colour drawn (Genesis; -1 none), the room's
                                   // layers hidden
        int hud_brightest = -1; // The HUD's brightest and darkest colours drawn (Genesis; -1 none)
        int hud_darkest = -1;
    };
    // (shot: also saves the frame, the HUD over it, to that BMP file.) The sprites are those the
    // last Show drew (a pixel a sprite draws is one that differs from the backdrop with the
    // room's layers hidden).
    Screen LookAtScreen(const RoomSession& session, const std::string& shot = {});

private:
    std::shared_ptr<Graphics> graphics;
    std::unique_ptr<RoomView> view;
    std::shared_ptr<const SpriteSheet> player_sheet;
    std::array<uint16_t, 16> player_colours{};
    const AssetSource& assets;
    const GameState* state;
    std::size_t draw_count = 0;
    std::size_t missing_count = 0;
    bool status_icon_set = false; // The status icon's sheet given to the view (Enter)
    SDL_Surface* sprites_only = nullptr; // The last Show's sprites, without the room's layers
    struct Shown;                  // Those sprites (LookAtScreen draws them again)
    std::unique_ptr<Shown> shown;
    // The HUD as main.cpp makes it (Init: StatusBarGfx in StatusBarPal, colour 15 black), the
    // session's state in it; made as LookAtScreen first needs it
    std::shared_ptr<Hud> hud;
    std::shared_ptr<const GameState> hud_state;
    void MakeHud();
    void SetPlayerColours();
    // The colours a palette reference draws in now
    std::array<uint16_t, 16> Colours(const RoomSession& session, const SpritePaletteRef& palette) const;
};

#endif // _TESTS_SESSION_DRAW_H_
