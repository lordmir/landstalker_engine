#ifndef _SESSION_SPRITES_H_
#define _SESSION_SPRITES_H_

#include "RoomSession.h"
#include "RoomView.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

// What the view is given of a player's session's sprites: the sheets and palettes it draws them
// with, and the session's listed sprites (RoomSession::GetSprites, the game's LoadSprites) as its
// draws. main.cpp's, and the tests' (tests/SessionDraw.h), so that what they check is what the
// engine draws.
namespace session_sprites
{
    // The view's keys for what isn't a room sprite: the player's sheet (sprite 0, Nigel), the
    // status icon's frames (graphics/effects/status), Friday's overlay sprite and the burn overlay
    // (CB10), under keys no sprite id takes
    constexpr int PLAYER_SPRITE = 0;
    constexpr int STATUS_ICON_SPRITE = 0x100;
    constexpr int FRIDAY_SPRITE = 0x101;
    constexpr int BURN_SPRITE = 0x102;

    // Give the view the sprite sheets and palettes of the room the session has just entered or
    // loaded (each drawable entity's sheet under its sprite id, the entities' own palettes under
    // their keys), and forget those it no longer needs. Throws if a palette can't be made.
    void SetRoomSprites(RoomView& view, const RoomSession& session);

    // After a tick that changed the entities' sheets or palettes in the same room
    // (Events::sprites_changed: a spawn, a projectile's colours, a drop, a retype): SetRoomSprites
    // again. Nothing otherwise (a room change is the caller's: SetRoomSprites with the room).
    // Throws as SetRoomSprites.
    void RefreshChangedSprites(RoomView& view, const RoomSession& session);

    // A listed sprite's hit overlay drawn instead of it (main.cpp's burn sheets): its draw, or none
    // to draw the sprite's own frame
    using OverlayDraw = std::function<std::optional<RoomView::SpriteDraw>(const RoomSession::ShownSprite&)>;
    // A listed sprite whose sheet lacks the pose's frame, the stand-in drawn (ChooseSheetFrame):
    // its key, the pose and the frame shown
    using Substituted = std::function<void(int key, const RoomSession::ShownSprite&, const SheetFrame&)>;

    // The session's listed sprites, front first, appended to shown as the view draws them: each
    // entity's frame of its sheet under its sprite id, the player's of player_sheet (theirs, under
    // PLAYER_SPRITE), with the status icon's piece in front of the player; overlay (if given) may
    // put a hit overlay in a sprite's place. One whose sheet has no frame for its pose, nor a
    // stand-in, isn't drawn.
    void AppendListedSprites(std::vector<RoomView::SpriteDraw>& shown, const RoomSession& session, const SpriteSheet& player_sheet,
                             const OverlayDraw& overlay = {}, const Substituted& substituted = {});
}

#endif // _SESSION_SPRITES_H_
