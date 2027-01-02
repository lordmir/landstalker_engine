#include "SessionSprites.h"

#include "AssetSource.h"
#include "combat/Status.h"

#include <set>
#include <stdexcept>
#include <string>

namespace session_sprites
{
    void SetRoomSprites(RoomView& view, const RoomSession& session)
    {
        std::set<int> sheets{STATUS_ICON_SPRITE, FRIDAY_SPRITE, BURN_SPRITE};
        const auto player = [&view, &session, &sheets](uint8_t graphic) {
            if (const auto sheet = session.GetSpriteSheet(graphic))
            {
                view.SetSpriteSheet(graphic, sheet);
                sheets.insert(graphic);
            }
        };
        player(session.GetPlayer().GetLook().graphic);
        player(session.GetPlayerTilesGraphic()); // (Hidden now or not: they may show again with no change)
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

    void ApplyViewEvents(RoomView& view, const RoomSession& session, const ShowRoom& show_room, const SpritesUnshown& sprites_unshown)
    {
        const RoomSession::Events& events = session.GetEvents();
        if ((events.room_changed || events.doors_opened || events.map_changed) && session.GetRoom())
        {
            if (events.room_changed)
            {
                show_room(*session.GetRoom());
                SetRoomSprites(view, session);
            }
            else
            {
                view.RefreshMap(*session.GetRoom()); // The same room, a door open or its tiles swapped
            }
        }
        // (CB10) A sprite enemy AI spawned, or the projectiles' colours; (CB7) a drop's money bag or
        // item box; (CB13) a cutscene's retype: the entities' sheets and palettes again
        try
        {
            RefreshChangedSprites(view, session);
        }
        catch (const std::exception& e)
        {
            if (!sprites_unshown)
            {
                throw;
            }
            sprites_unshown(e);
        }
        // The room's animated tiles, as they are now: also after the room is set again for a door,
        // which draws them as they first were (cheap when they haven't changed)
        view.SetTileFrames(session.GetTileFrames());
        // And its colours (its palette animations', the CRAM writes), likewise
        ApplyRoomColours(view, session);
    }

    void ApplyRoomColours(RoomView& view, const RoomSession& session)
    {
        if (session.GetRoom())
        {
            view.SetRoomPalette(session.GetShownPalette());
        }
    }

    void ApplyColourState(RoomView& view, const RoomSession& session, const StatusBarColours& status_bar)
    {
        view.SetColourState(session.GetTransition(), session.GetDarkness(), session.IsWholePaletteFade());
        if (status_bar)
        {
            status_bar(session.GetTransition(), session.GetStatusBarDarkness());
        }
    }

    std::shared_ptr<const SpriteSheet> MakeStatusIconSheet(const AssetSource& assets, const combat::StatusRules& rules)
    {
        static const char* const LISTS[combat::STATUS_ICONS] = {"PoisonAnimFrame", "ConfusionAnimFrame", "ParalysisAnimFrame",
                                                                "CurseAnimFrame"};
        auto sheet = std::make_shared<SpriteSheet>();
        sheet->origin_x = static_cast<int16_t>(rules.icon_left);
        sheet->origin_y = static_cast<int16_t>(rules.icon_up);
        for (std::size_t list = 0; list < combat::STATUS_ICONS; ++list)
        {
            for (std::size_t k = 0; k < combat::StatusIconFrames(static_cast<combat::StatusIcon>(list), rules); ++k)
            {
                const std::string name = std::string("status/") + LISTS[list] + std::to_string(k + 1);
                const TileImages tiles = assets.GetEffectTiles(name);
                if (tiles.tiles.size() != 1)
                {
                    throw std::runtime_error("graphics/effects/" + name + " isn't one image");
                }
                AddFrames(*sheet, tiles, "graphics/effects/" + name);
            }
        }
        return sheet;
    }

    void AppendListedSprites(std::vector<RoomView::SpriteDraw>& shown, const RoomSession& session,
                             const OverlayDraw& overlay, const Substituted& substituted)
    {
        const auto& entities = session.GetEntities().GetEntities();
        for (const RoomSession::ShownSprite& sprite : session.GetSprites())
        {
            const int key = sprite.entity ? entities[*sprite.entity].sprite : sprite.player_graphic;
            const std::shared_ptr<const SpriteSheet> sheet =
                sprite.entity ? entities[*sprite.entity].sheet : session.GetSpriteSheet(sprite.player_graphic);
            if (!sheet)
            {
                continue; // (A form's that can't be read: the lookup has said so)
            }
            // LoadPlayer checked Nigel always has a frame to show; an entity's sheet, or a form's, may
            // lack any frame it goes on to, its spawn pose's included
            const auto frame = ChooseSheetFrame(*sheet, sprite.pose);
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
