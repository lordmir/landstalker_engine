#include "SessionSprites.h"

#include <set>

namespace session_sprites
{
    void SetRoomSprites(RoomView& view, const RoomSession& session)
    {
        std::set<int> sheets{PLAYER_SPRITE, STATUS_ICON_SPRITE, FRIDAY_SPRITE, BURN_SPRITE};
        for (const RoomEntities::Entity& entity : session.GetEntities().GetEntities())
        {
            if (entity.drawable)
            {
                view.SetSpriteSheet(entity.sprite, entity.sheet);
                sheets.insert(entity.sprite);
            }
        }
        view.KeepSpriteSheets(sheets);
        std::set<int> palettes;
        const auto& own = session.GetEntities().GetPalettes();
        for (std::size_t key = 0; key < own.size(); ++key)
        {
            view.SetSpritePalette(static_cast<int>(key), own[key].colours, own[key].undarkened);
            palettes.insert(static_cast<int>(key));
        }
        view.KeepSpritePalettes(palettes);
    }

    void RefreshChangedSprites(RoomView& view, const RoomSession& session)
    {
        const RoomSession::Events& events = session.GetEvents();
        if (events.sprites_changed && !events.room_changed && session.GetRoom())
        {
            SetRoomSprites(view, session);
        }
    }

    void AppendListedSprites(std::vector<RoomView::SpriteDraw>& shown, const RoomSession& session, const SpriteSheet& player_sheet,
                             const OverlayDraw& overlay, const Substituted& substituted)
    {
        const auto& entities = session.GetEntities().GetEntities();
        for (const RoomSession::ShownSprite& sprite : session.GetSprites())
        {
            const int key = sprite.entity ? entities[*sprite.entity].sprite : PLAYER_SPRITE;
            const SpriteSheet& sheet = sprite.entity ? *entities[*sprite.entity].sheet : player_sheet;
            // LoadPlayer checked the player always has a frame to show; an entity's sheet may lack
            // any frame it goes on to, its spawn pose's included
            const auto frame = ChooseSheetFrame(sheet, sprite.pose);
            if (!frame)
            {
                continue;
            }
            if (!frame->exact && substituted)
            {
                substituted(key, sprite, *frame);
            }
            // The player's status icon: its piece before theirs (in front), in their palette and priority
            if (sprite.status_icon)
            {
                shown.push_back(RoomView::SpriteDraw{STATUS_ICON_SPRITE, *sprite.status_icon, SpritePaletteRef::Player(), sprite.anchor,
                                                     false, sprite.high_priority});
            }
            if (sprite.burn_frame && overlay)
            {
                if (const auto drawn = overlay(sprite))
                {
                    shown.push_back(*drawn);
                    continue;
                }
            }
            shown.push_back(RoomView::SpriteDraw{key, frame->index, sprite.palette, sprite.anchor, sprite.pose.hflip, sprite.high_priority});
        }
    }
}
