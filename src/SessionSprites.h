#ifndef _SESSION_SPRITES_H_
#define _SESSION_SPRITES_H_

#include "RoomSession.h"
#include "RoomView.h"

#include <cstddef>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class AssetSource;
namespace combat
{
    struct StatusRules;
}

// What the view is given of a player's session's sprites: the sheets and palettes it draws them
// with, and the session's listed sprites (RoomSession::GetSprites, the game's LoadSprites) as its
// draws. main.cpp's, and the tests' (tests/SessionDraw.h), so that what they check is what the
// engine draws.
namespace session_sprites
{
    // The view's keys for what isn't drawn by its SpriteGraphic (the player's sheet and the room's
    // sprites are): the
    // status icon's frames (graphics/effects/status), Friday's overlay sprite and the burn overlay
    // (CB10), under keys no sprite id takes
    constexpr int STATUS_ICON_SPRITE = 0x100;
    constexpr int FRIDAY_SPRITE = 0x101;
    constexpr int BURN_SPRITE = 0x102;

    // Give the view the sprite sheets and palettes of the room the session has just entered or
    // loaded (the player's sheets, as they are listed and as they are now, each drawable entity's sheet under its sprite id, the entities' own palettes under
    // their keys), and forget those it no longer needs. Throws if a palette can't be made.
    void SetRoomSprites(RoomView& view, const RoomSession& session);

    // After a tick that changed the entities' sheets or palettes in the same room
    // (Events::sprites_changed: a spawn, a projectile's colours, a drop, a retype): SetRoomSprites
    // again. Nothing otherwise (a room change is the caller's: SetRoomSprites with the room).
    // Throws as SetRoomSprites.
    void RefreshChangedSprites(RoomView& view, const RoomSession& session);

    // What a tick of the session changed that the view shows (main.cpp's ApplySessionEvents and
    // the tests' SessionDraw::ApplyEvents both give it so): a room changed to (show_room puts the
    // room in the view, then SetRoomSprites), a door's or a swap's map in the same room (RefreshMap),
    // the entities' sheets and palettes again (RefreshChangedSprites), then the room's animated
    // tiles and colours as they are now. Throws if the room can't be shown (nothing after it is
    // done: the caller leaves the room); a changed sprite's palette that can't be made goes to
    // sprites_unshown, if given (the rest is still done), else is thrown too.
    using ShowRoom = std::function<void(const RoomGraphics&)>;
    using SpritesUnshown = std::function<void(const std::exception&)>;
    void ApplyViewEvents(RoomView& view, const RoomSession& session, const ShowRoom& show_room,
                         const SpritesUnshown& sprites_unshown = {});

    // The room's line as the session's frame is drawn (RoomSession::GetShownPalette: its colours,
    // the CRAM writes, Friday's next step's), to the view: after each tick (ApplyViewEvents' last
    // step) and after each frame the game holds for text (RoomSession::Hold: its VBlank's CRAM writes
    // still show, UpdateFridayAnimation running in every WaitUntilVBlank). Nothing without a room.
    void ApplyRoomColours(RoomView& view, const RoomSession& session);

    // The fade and the effect a tick of the session left (main.cpp's ApplySessionEvents, the tests'
    // SessionDraw::LookAtScreen): the view's (RoomView::SetColourState: whole for a fade of all 64
    // colours, RoomSession::IsWholePaletteFade), and the status bar's palette's, line 3's, which the
    // HUD and the textbox are drawn in: status_bar (if given) is given the effect and the level
    // RoomSession::GetStatusBarDarkness says (0 but under a fade of all 64 colours)
    using StatusBarColours = std::function<void(const VisualEffect&, int level)>;
    void ApplyColourState(RoomView& view, const RoomSession& session, const StatusBarColours& status_bar = {});

    // The status icon's frames as a sheet (combat::StatusIconSheetIndex's order: each list's frames
    // the rules pick from, from graphics/effects/status' <List>AnimFrame<n>, 1 first), each drawn
    // with its top left icon_left and icon_up from the player's anchor: the view's under
    // STATUS_ICON_SPRITE. Throws, saying why, if a frame is missing or doesn't go with the others
    // (AddFrames).
    std::shared_ptr<const SpriteSheet> MakeStatusIconSheet(const AssetSource& assets, const combat::StatusRules& rules);

    // A listed sprite's hit overlay drawn instead of it (main.cpp's burn sheets): its draw, or none
    // to draw the sprite's own frame
    using OverlayDraw = std::function<std::optional<RoomView::SpriteDraw>(const RoomSession::ShownSprite&)>;
    // A listed sprite whose sheet lacks the pose's frame, the stand-in drawn (ChooseSheetFrame):
    // its key, the pose and the frame shown
    using Substituted = std::function<void(int key, const RoomSession::ShownSprite&, const SheetFrame&)>;

    // The session's listed sprites, front first, appended to shown as the view draws them: each
    // entity's frame of its sheet under its sprite id, the player's of their graphic's under it
    // (ShownSprite::player_graphic: Nigel's, a form's, or the one a form's pose runs into) in their
    // own palette, with the status icon's piece in front of them; overlay (if given) may put a hit
    // overlay in a sprite's place. One whose sheet has no frame for its pose, nor a stand-in, isn't
    // drawn.
    void AppendListedSprites(std::vector<RoomView::SpriteDraw>& shown, const RoomSession& session,
                             const OverlayDraw& overlay = {}, const Substituted& substituted = {});
}

#endif // _SESSION_SPRITES_H_
