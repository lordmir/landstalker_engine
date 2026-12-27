#include "SessionDraw.h"

#include "EntityPlacement.h"
#include "Graphics.h"
#include "Palette.h"
#include "SessionSprites.h"
#include "SpriteGraphics.h"
#include "StateMenu.h"

#include <SDL3/SDL.h>

#include <cmath>
#include <optional>
#include <stdexcept>
#include <utility>

namespace
{
    // The window SDL makes: none shows
    std::shared_ptr<Graphics> MakeHeadlessGraphics(int width, int height)
    {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, SDL_SOFTWARE_RENDERER);
        // (Graphics quits SDL as it goes: each one inits it again)
        if (!SDL_Init(SDL_INIT_VIDEO))
        {
            throw std::runtime_error(std::string("SDL_Init: ") + SDL_GetError());
        }
        return std::make_shared<Graphics>(static_cast<unsigned>(width), static_cast<unsigned>(height), "session draw");
    }
}

SessionDraw::SessionDraw(const AssetSource& assets, const GameState* state, int width, int height)
    : graphics(MakeHeadlessGraphics(width, height)), view(std::make_unique<RoomView>(graphics, 1.0f)),
      player_sheet(std::make_shared<const SpriteSheet>(assets.GetSprite(session_sprites::PLAYER_SPRITE))), assets(assets), state(state),
      width(width), height(height)
{
    view->SetSpriteSheet(session_sprites::PLAYER_SPRITE, player_sheet);
    SetPlayerColours();
}

SessionDraw::~SessionDraw()
{
    SDL_DestroySurface(sprites_only);
    view.reset();
}

void SessionDraw::SetPlayerColours()
{
    const auto [sword, armour] = state ? PlayerPaletteItems(*state) : std::pair<uint16_t, uint16_t>{0, 0};
    player_colours = assets.GetPlayerPalette(sword, armour);
    view->SetPlayerPalette(player_colours);
}

void SessionDraw::Enter(const RoomSession& session)
{
    if (!session.GetRoom())
    {
        return;
    }
    view->SetRoom(*session.GetRoom());
    session_sprites::SetRoomSprites(*view, session);
}

void SessionDraw::ApplyEvents(const RoomSession& session)
{
    const RoomSession::Events& events = session.GetEvents();
    if ((events.room_changed || events.doors_opened || events.map_changed) && session.GetRoom())
    {
        if (events.room_changed)
        {
            Enter(session);
        }
        else
        {
            view->RefreshMap(*session.GetRoom());
        }
    }
    session_sprites::RefreshChangedSprites(*view, session);
    view->SetTileFrames(session.GetTileFrames());
    if (session.GetRoom())
    {
        view->SetRoomPalette(session.GetPalette());
    }
    if (events.player_palette_changed)
    {
        const auto [sword, armour] = state ? PlayerPaletteItems(*state) : std::pair<uint16_t, uint16_t>{0, 0};
        const std::array<uint16_t, 16> worn = assets.GetPlayerPalette(sword, armour);
        const auto flashed = session.GetPlayerPaletteFx(worn);
        player_colours = flashed ? *flashed : worn;
        view->SetPlayerPalette(player_colours);
    }
}

void SessionDraw::Show(const RoomSession& session)
{
    draws.clear();
    SDL_DestroySurface(sprites_only);
    sprites_only = nullptr;
    if (!session.GetPlayer().IsInRoom())
    {
        view->HideSprites();
        return;
    }
    session_sprites::AppendListedSprites(draws, session, *player_sheet);
    view->ShowSprites(draws);
    const PixelPosition anchor = session.GetPlayer().GetAnchor();
    view->CentreOn(anchor.x, anchor.y);
    // The sprites alone, read back
    SDL_Renderer* renderer = graphics->GetRenderer();
    view->SetLayerVisible(RoomLayer::BACKGROUND, false);
    view->SetLayerVisible(RoomLayer::FOREGROUND, false);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    view->Draw(renderer);
    if (SDL_Surface* read = SDL_RenderReadPixels(renderer, nullptr))
    {
        sprites_only = SDL_ConvertSurface(read, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(read);
    }
    view->SetLayerVisible(RoomLayer::BACKGROUND, true);
    view->SetLayerVisible(RoomLayer::FOREGROUND, true);
}

bool SessionDraw::SaveBmp(const std::string& path)
{
    SDL_Renderer* renderer = graphics->GetRenderer();
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    view->Draw(renderer);
    SDL_Surface* shot = SDL_RenderReadPixels(renderer, nullptr);
    if (!shot)
    {
        return false;
    }
    const bool saved = SDL_SaveBMP(shot, path.c_str());
    SDL_DestroySurface(shot);
    return saved;
}

std::array<uint16_t, 16> SessionDraw::Colours(const RoomSession& session, const SpritePaletteRef& palette) const
{
    switch (palette.source)
    {
    case SpritePaletteRef::Source::PLAYER:
        return player_colours;
    case SpritePaletteRef::Source::ROOM:
        return session.GetPalette();
    case SpritePaletteRef::Source::OWN:
        break;
    }
    const auto& own = session.GetEntities().GetPalettes();
    return palette.key >= 0 && static_cast<std::size_t>(palette.key) < own.size() ? own[static_cast<std::size_t>(palette.key)].colours
                                                                                    : std::array<uint16_t, 16>{};
}

SessionDraw::Seen SessionDraw::Look(const RoomSession& session, int sprite) const
{
    Seen seen;
    if (!sprites_only || !session.GetRoom() || !session.GetPlayer().IsInRoom())
    {
        return seen;
    }
    const SpriteSheet* sheet = nullptr;
    SpritePose pose;
    PixelPosition anchor;
    SpritePaletteRef palette = SpritePaletteRef::Player();
    if (sprite == 0)
    {
        sheet = player_sheet.get();
        pose = session.GetPlayer().GetPose();
        anchor = session.GetPlayer().GetAnchor();
        seen.key = session_sprites::PLAYER_SPRITE;
    }
    else
    {
        const auto& entities = session.GetEntities().GetEntities();
        const auto index = static_cast<std::size_t>(sprite - 1);
        if (sprite < 0 || index >= entities.size() || !entities[index].sheet)
        {
            return seen;
        }
        const RoomEntities::Entity& entity = entities[index];
        sheet = entity.sheet.get();
        pose = entity.pose;
        anchor = GetEntityAnchor(session.GetRoom()->map, entity.position);
        palette = entity.palette;
        seen.key = entity.sprite;
    }
    const std::array<uint16_t, 16> genesis = Colours(session, palette);
    std::array<SDL_Color, 16> colours{};
    for (std::size_t i = 0; i < colours.size(); ++i)
    {
        colours[i] = Palette::GenesisToSdlColour(genesis[i]);
    }
    // RoomView's camera (CentreOn the player, at scale 1), and the render's pixels per game pixel
    const PixelPosition centre = session.GetPlayer().GetAnchor();
    const int camera_x = static_cast<int>(std::floor(static_cast<float>(centre.x) - static_cast<float>(width) / 2.0f + 0.5f));
    const int camera_y = static_cast<int>(std::floor(static_cast<float>(centre.y) - static_cast<float>(height) / 2.0f + 0.5f));
    const float per_x = static_cast<float>(sprites_only->w) / static_cast<float>(width);
    const float per_y = static_cast<float>(sprites_only->h) / static_cast<float>(height);
    const auto* pixels = static_cast<const uint8_t*>(sprites_only->pixels);
    const int w = sheet->frame_width;
    const int h = sheet->frame_height;
    // Mirrored, a frame turns about the anchor's column (RoomView::GetSpriteRect)
    const int left = pose.hflip ? anchor.x + sheet->origin_x - w : anchor.x - sheet->origin_x;
    const int top = anchor.y - sheet->origin_y;
    const std::optional<SheetFrame> posed = ChooseSheetFrame(*sheet, pose);
    int best_score = 0;
    bool found = false;
    for (std::size_t f = 0; f < sheet->frames.size(); ++f)
    {
        const std::vector<uint8_t>& frame = sheet->frames[f];
        if (frame.size() < static_cast<std::size_t>(w * h))
        {
            continue;
        }
        int matched = 0;
        int opaque = 0;
        for (int fy = 0; fy < h; ++fy)
        {
            for (int fx = 0; fx < w; ++fx)
            {
                const uint8_t c = frame[static_cast<std::size_t>(fy * w + fx)];
                const int sx = left + (pose.hflip ? w - 1 - fx : fx) - camera_x;
                const int sy = top + fy - camera_y;
                if (c == 0 || c >= colours.size() || sx < 0 || sy < 0 || sx >= width || sy >= height)
                {
                    continue;
                }
                ++opaque;
                const int px = static_cast<int>((static_cast<float>(sx) + 0.5f) * per_x);
                const int py = static_cast<int>((static_cast<float>(sy) + 0.5f) * per_y);
                const uint8_t* rgba = pixels + static_cast<std::ptrdiff_t>(py) * sprites_only->pitch + px * 4;
                matched += rgba[0] == colours[c].r && rgba[1] == colours[c].g && rgba[2] == colours[c].b ? 1 : 0;
            }
        }
        if (opaque == 0)
        {
            continue;
        }
        // Its pixels that show less those that don't: a frame that is only part of the one shown
        // scores less than it, one that is more loses where it isn't drawn (ties: the posed frame)
        const int score = 2 * matched - opaque;
        const bool better = !found || score > best_score || (score == best_score && posed && posed->index == f);
        if (better)
        {
            found = true;
            best_score = score;
            seen.frame = static_cast<int>(f);
            seen.matched = matched;
            seen.opaque = opaque;
        }
    }
    seen.shown = found && seen.matched * 2 >= seen.opaque && seen.matched > 0;
    if (!seen.shown)
    {
        seen.frame = -1;
    }
    seen.posed = seen.shown && posed && static_cast<int>(posed->index) == seen.frame;
    return seen;
}
