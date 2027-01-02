#include "SessionDraw.h"

#include "EntityPlacement.h"
#include "Graphics.h"
#include "Hud.h"
#include "Palette.h"
#include "RoomView.h"
#include "SessionSprites.h"
#include "SpriteGraphics.h"
#include "StateMenu.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <utility>

namespace
{
    // RoomView's scale of Graphics' units, main.cpp's (the default)
    constexpr float VIEW_SCALE = 2.0f;
    // How far from where it stands a sprite is looked for (game pixels, each way)
    constexpr int NEAR = 3;

    // The window SDL makes: none shows
    std::shared_ptr<Graphics> MakeHeadlessGraphics(int width, int height)
    {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, SDL_SOFTWARE_RENDERER);
        // (The dummy driver looks for input devices it may not open: no input is read here)
        SDL_SetLogPriority(SDL_LOG_CATEGORY_INPUT, SDL_LOG_PRIORITY_CRITICAL);
        // (Graphics quits SDL as it goes: each one inits it again)
        if (!SDL_Init(SDL_INIT_VIDEO))
        {
            throw std::runtime_error(std::string("SDL_Init: ") + SDL_GetError());
        }
        return std::make_shared<Graphics>(static_cast<unsigned>(width), static_cast<unsigned>(height), "session draw");
    }
}

struct SessionDraw::Shown
{
    std::vector<RoomView::SpriteDraw> draws;
};

SessionDraw::SessionDraw(const AssetSource& assets, const GameState* state, int width, int height)
    : graphics(MakeHeadlessGraphics(width, height)), view(std::make_unique<RoomView>(graphics)),
      assets(assets), state(state), shown(std::make_unique<Shown>())
{
    if (assets.GetSineError().empty())
    {
        view->SetSineTable(assets.GetSineTable());
    }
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
    // main.cpp's Init: the status icon's frames, by the session's status rules
    if (!status_icon_set && session.GetStatusRules())
    {
        view->SetSpriteSheet(session_sprites::STATUS_ICON_SPRITE, session_sprites::MakeStatusIconSheet(assets, *session.GetStatusRules()));
        status_icon_set = true;
    }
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
    session_sprites::ApplyViewEvents(*view, session, [this](const RoomGraphics& room) { view->SetRoom(room); });
    if (events.player_palette_changed)
    {
        const auto [sword, armour] = state ? PlayerPaletteItems(*state) : std::pair<uint16_t, uint16_t>{0, 0};
        const PaletteLine worn = assets.GetPlayerPalette(sword, armour);
        const auto flashed = session.GetPlayerPaletteFx(worn);
        player_colours = flashed ? *flashed : worn;
        view->SetPlayerPalette(player_colours);
    }
}

void SessionDraw::ApplyHeld(const RoomSession& session)
{
    session_sprites::ApplyRoomColours(*view, session);
}

void SessionDraw::Show(const RoomSession& session)
{
    draw_count = 0;
    missing_count = 0;
    SDL_DestroySurface(sprites_only);
    sprites_only = nullptr;
    if (!session.GetPlayer().IsInRoom())
    {
        shown->draws.clear();
        view->HideSprites();
        return;
    }
    std::vector<RoomView::SpriteDraw> draws;
    session_sprites::AppendListedSprites(draws, session);
    draw_count = draws.size();
    missing_count = static_cast<std::size_t>(
        std::count_if(draws.begin(), draws.end(), [this](const RoomView::SpriteDraw& draw) { return !view->HasSpriteGraphics(draw); }));
    shown->draws = draws;
    view->ShowSprites(std::move(draws));
    const PixelPosition anchor = session.GetCameraAnchor();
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

void SessionDraw::MakeHud()
{
    // main.cpp's Init: the status bar's tiles in its colours (colour 15 opaque black)
    auto tiles = std::make_shared<Texture>(graphics, assets.GetTileImages("StatusBarGfx", AllowedColours::RGB));
    auto colours =
        std::make_shared<Palette>(assets.ReadPaletteLine("StatusBarPal", 10, 14, "the status bar's palette", true), 10, 14);
    hud = std::make_shared<Hud>(tiles, colours, 0, 0, 0, 8);
    // (Not owned: the state outlives this)
    hud_state = state ? std::shared_ptr<const GameState>(state, [](const GameState*) {}) : nullptr;
    hud->SetState(hud_state);
    // As wide as the view (main.cpp's LayOutUi gives it the width beside the FPS counter)
    hud->SetExternalWidthTiles(std::max(graphics->GetWholeWidth() / hud->tile_width, 2u));
}

SessionDraw::Screen SessionDraw::LookAtScreen(const RoomSession& session, const std::string& shot)
{
    Screen screen;
    if (!session.GetRoom())
    {
        return screen;
    }
    SDL_Renderer* renderer = graphics->GetRenderer();
    // A render read back as RGBA (null if it can't be)
    const auto read = [renderer]() -> SDL_Surface* {
        SDL_Surface* got = SDL_RenderReadPixels(renderer, nullptr);
        SDL_Surface* rgba = got ? SDL_ConvertSurface(got, SDL_PIXELFORMAT_RGBA32) : nullptr;
        SDL_DestroySurface(got);
        return rgba;
    };
    const auto pixel = [](const SDL_Surface* surface, int x, int y) {
        const uint8_t* p = static_cast<const uint8_t*>(surface->pixels) + static_cast<std::ptrdiff_t>(y) * surface->pitch + x * 4;
        return SDL_Color{p[0], p[1], p[2], 255};
    };
    const auto same = [](SDL_Color a, SDL_Color b) { return a.r == b.r && a.g == b.g && a.b == b.b; };
    const auto genesis = [](SDL_Color c) {
        const uint16_t g = Palette::SdlColourToGenesis(c);
        const SDL_Color back = Palette::GenesisToSdlColour(g);
        return back.r == c.r && back.g == c.g && back.b == c.b ? static_cast<int>(g) : -1;
    };
    // main.cpp's ApplySessionEvents, by the same glue: the fade and the effect, the view's and the
    // HUD's, for these draws
    if (!hud)
    {
        MakeHud();
    }
    session_sprites::ApplyColourState(*view, session, [this](const VisualEffect& effect, int level) { hud->ShowEffect(effect, level); });
    // The backdrop alone: no layer, no sprite
    view->SetLayerVisible(RoomLayer::BACKGROUND, false);
    view->SetLayerVisible(RoomLayer::FOREGROUND, false);
    view->HideSprites();
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    view->Draw(renderer);
    SDL_Surface* backdrop = read();
    // The sprites over it, then the room too
    view->ShowSprites(shown->draws);
    SDL_RenderClear(renderer);
    view->Draw(renderer);
    SDL_Surface* sprites = read();
    view->SetLayerVisible(RoomLayer::BACKGROUND, true);
    view->SetLayerVisible(RoomLayer::FOREGROUND, true);
    SDL_RenderClear(renderer);
    view->Draw(renderer);
    SDL_Surface* whole = read();
    if (backdrop && sprites && whole && whole->w > 0 && whole->h > 0)
    {
        const SDL_Color back = pixel(backdrop, 0, 0);
        screen.backdrop = genesis(back);
        const SDL_Color black{0, 0, 0, 255};
        int sprite_brightest = -1;
        for (int y = 0; y < whole->h; ++y)
        {
            for (int x = 0; x < whole->w; ++x)
            {
                if (const SDL_Color drawn = pixel(sprites, x, y); !same(drawn, back))
                {
                    // A sprite's (in front of the backdrop alone: the room's layers hidden)
                    const int sum = drawn.r + drawn.g + drawn.b;
                    if (sum > sprite_brightest)
                    {
                        sprite_brightest = sum;
                        screen.sprite_brightest = genesis(drawn);
                    }
                    continue;
                }
                const SDL_Color c = pixel(whole, x, y);
                screen.unflashed += same(c, back) ? 0 : 1;
                screen.black += same(c, black) ? 1 : 0;
            }
        }
    }
    // The HUD in its colours (main.cpp: Hud::ShowEffect), alone over a colour no Genesis colour
    // draws as, then over the frame for the shot
    SDL_SetRenderDrawColor(renderer, 1, 2, 3, 255);
    SDL_RenderClear(renderer);
    hud->Draw(renderer);
    if (SDL_Surface* alone = read())
    {
        int brightest = -1, darkest = 0x7FFFFFFF;
        for (int y = 0; y < alone->h; ++y)
        {
            for (int x = 0; x < alone->w; ++x)
            {
                const SDL_Color c = pixel(alone, x, y);
                if (c.r == 1 && c.g == 2 && c.b == 3)
                {
                    continue;
                }
                const int sum = c.r + c.g + c.b;
                if (sum > brightest)
                {
                    brightest = sum;
                    screen.hud_brightest = genesis(c);
                }
                if (sum < darkest)
                {
                    darkest = sum;
                    screen.hud_darkest = genesis(c);
                }
            }
        }
        SDL_DestroySurface(alone);
    }
    if (!shot.empty())
    {
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        view->Draw(renderer);
        hud->Draw(renderer);
        if (SDL_Surface* frame = SDL_RenderReadPixels(renderer, nullptr))
        {
            SDL_SaveBMP(frame, shot.c_str());
            SDL_DestroySurface(frame);
        }
    }
    SDL_DestroySurface(backdrop);
    SDL_DestroySurface(sprites);
    SDL_DestroySurface(whole);
    hud->ShowEffect({}, 0);
    view->SetColourState({}, 0);
    return screen;
}

PaletteLine SessionDraw::Colours(const RoomSession& session, const SpritePaletteRef& palette) const
{
    switch (palette.source)
    {
    case SpritePaletteRef::Source::PLAYER:
        return player_colours;
    case SpritePaletteRef::Source::ROOM:
        return session.GetShownPalette();
    case SpritePaletteRef::Source::OWN:
        break;
    }
    const auto& own = session.GetEntities().GetPalettes();
    return palette.key >= 0 && static_cast<std::size_t>(palette.key) < own.size() ? own[static_cast<std::size_t>(palette.key)].colours
                                                                                    : PaletteLine{};
}

SessionDraw::Seen SessionDraw::Look(const RoomSession& session, int sprite) const
{
    Seen seen;
    if (!sprites_only || !session.GetRoom() || !session.GetPlayer().IsInRoom())
    {
        return seen;
    }
    const SpriteSheet* sheet = nullptr;
    std::shared_ptr<const SpriteSheet> kept_sheet;
    SpritePose pose;
    PixelPosition anchor;
    SpritePaletteRef palette = SpritePaletteRef::Player();
    if (sprite == 0)
    {
        // What they're listed with, or would be (hidden)
        const RoomSession::ShownSprite* listed = session.GetPlayerSprite();
        const uint8_t graphic = listed ? listed->player_graphic : session.GetPlayer().GetLook().graphic;
        kept_sheet = session.GetSpriteSheet(graphic);
        if (!kept_sheet)
        {
            return seen;
        }
        sheet = kept_sheet.get();
        pose = listed ? listed->pose : session.GetPlayer().GetPose();
        anchor = session.GetPlayer().GetAnchor();
        seen.key = graphic;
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
        // The frame it means to show (a slot shared: the one loaded into it last, GetShownPose), as
        // the session listed it (in its window or not)
        pose = session.GetEntities().GetShownPose(index);
        for (const RoomSession::ShownSprite& shown : session.GetSprites())
        {
            if (shown.entity == index)
            {
                pose = shown.pose;
            }
        }
        anchor = GetEntityAnchor(session.GetRoom()->map, entity.position);
        palette = entity.palette;
        seen.key = entity.sprite;
    }
    // By pixel value: the palette's 16, then the own colours, the line's over the sheet's, as its tone
    // leaves them
    using Shown = std::array<SDL_Color, 256>;
    const auto to_sdl = [sheet](const PaletteLine& line) {
        Shown sdl{};
        for (std::size_t i = 0; i < line.words.size(); ++i)
        {
            sdl[i] = Palette::GenesisToSdlColour(line.words[i]);
        }
        OwnColours own = sheet->own;
        own.Overlay(line.own);
        for (int i = OwnColours::FIRST; i <= OwnColours::LAST; ++i)
        {
            sdl[i] = own.Has(i) ? Palette::RgbaToSdl(ToneRgb(own.rgba[i], line.tone)) : SDL_Color{};
        }
        return sdl;
    };
    const PaletteLine line = Colours(session, palette);
    const Shown colours = to_sdl(line);
    // RoomView's camera (CentreOn the player: RoomView::GetCameraX), and the render's pixels per
    // game pixel (Graphics' units, the view's scale of them)
    const PixelPosition centre = session.GetCameraAnchor();
    const float units_x = static_cast<float>(graphics->GetWidth()) / VIEW_SCALE;
    const float units_y = static_cast<float>(graphics->GetHeight()) / VIEW_SCALE;
    const int camera_x = static_cast<int>(std::floor(static_cast<float>(centre.x) - units_x / 2.0f + 0.5f));
    const int camera_y = static_cast<int>(std::floor(static_cast<float>(centre.y) - units_y / 2.0f + 0.5f));
    const float per_x = static_cast<float>(sprites_only->w) / units_x;
    const float per_y = static_cast<float>(sprites_only->h) / units_y;
    const auto* pixels = static_cast<const uint8_t*>(sprites_only->pixels);
    const int w = sheet->frame_width;
    const int h = sheet->frame_height;
    const std::optional<SheetFrame> posed = ChooseSheetFrame(*sheet, pose);
    struct Best
    {
        bool found = false;
        int score = 0;
        int frame = -1;
        bool hflip = false;
        int matched = 0;
        int opaque = 0;
    };
    // How many of frame f's opaque pixels (in the view) show in these colours, mirrored or not,
    // with the anchor at (x, y): {matched, opaque}
    const auto match = [&](std::size_t f, bool hflip, int x, int y, const Shown& in) {
        std::pair<int, int> counts{0, 0};
        const std::vector<uint8_t>& frame = sheet->frames[f];
        if (frame.size() < static_cast<std::size_t>(w * h))
        {
            return counts;
        }
        const int top = y - sheet->origin_y;
        // Mirrored, a frame turns about the anchor's column (RoomView::GetSpriteRect)
        const int left = hflip ? x + sheet->origin_x - w : x - sheet->origin_x;
        for (int fy = 0; fy < h; ++fy)
        {
            for (int fx = 0; fx < w; ++fx)
            {
                const uint8_t c = frame[static_cast<std::size_t>(fy * w + fx)];
                const int sx = left + (hflip ? w - 1 - fx : fx) - camera_x;
                const int sy = top + fy - camera_y;
                // (A true colour pixel its own; one that isn't opaque shows what is behind it too: not counted)
                const SDL_Color colour = sheet->colours == ImageColours::RGB
                                             ? Palette::RgbaToSdl(ToneRgb(sheet->rgba[f][static_cast<std::size_t>(fy * w + fx)], line.tone))
                                             : in[c];
                if (c == 0 || colour.a != 0xFF || sx < 0 || sy < 0 || sx >= static_cast<int>(units_x) || sy >= static_cast<int>(units_y))
                {
                    continue;
                }
                ++counts.second;
                const int px = static_cast<int>((static_cast<float>(sx) + 0.5f) * per_x);
                const int py = static_cast<int>((static_cast<float>(sy) + 0.5f) * per_y);
                const uint8_t* rgba = pixels + static_cast<std::ptrdiff_t>(py) * sprites_only->pitch + px * 4;
                counts.first += rgba[0] == colour.r && rgba[1] == colour.g && rgba[2] == colour.b ? 1 : 0;
            }
        }
        return counts;
    };
    // The frame and flip that show best with the anchor at (x, y)
    const auto best_at = [&](int x, int y) {
        Best best;
        for (const bool hflip : {pose.hflip, !pose.hflip})
        {
            for (std::size_t f = 0; f < sheet->frames.size(); ++f)
            {
                const auto [matched, opaque] = match(f, hflip, x, y, colours);
                if (opaque == 0)
                {
                    continue;
                }
                // Its pixels that show less those that don't: a frame that is only part of the one
                // shown scores less than it, one that is more loses where it isn't drawn (ties: the
                // posed frame in the pose's flip)
                const int score = 2 * matched - opaque;
                const bool is_posed = posed && posed->index == f && hflip == pose.hflip;
                if (!best.found || score > best.score || (score == best.score && is_posed))
                {
                    best = Best{true, score, static_cast<int>(f), hflip, matched, opaque};
                }
            }
        }
        return best;
    };
    const auto shows = [](const Best& best) { return best.found && best.matched > 0 && best.matched * 2 >= best.opaque; };
    Best best = best_at(anchor.x, anchor.y);
    // Not where it stands: drawn a little way off (where the frame's last LoadSprites left it, a
    // frame stopped since), the nearest place first
    for (int reach = 1; reach <= NEAR && !shows(best); ++reach)
    {
        for (int dy = -reach; dy <= reach && !shows(best); ++dy)
        {
            for (int dx = -reach; dx <= reach && !shows(best); ++dx)
            {
                if (std::max(std::abs(dx), std::abs(dy)) != reach)
                {
                    continue;
                }
                const Best near = best_at(anchor.x + dx, anchor.y + dy);
                if (shows(near))
                {
                    best = near;
                    seen.dx = dx;
                    seen.dy = dy;
                }
            }
        }
    }
    seen.matched = best.matched;
    seen.opaque = best.opaque;
    seen.shown = shows(best);
    seen.frame = seen.shown ? best.frame : -1;
    seen.hflip = seen.shown && best.hflip;
    seen.posed = seen.shown && posed && static_cast<int>(posed->index) == best.frame && best.hflip == pose.hflip;
    if (!seen.shown)
    {
        seen.dx = seen.dy = 0;
        return seen;
    }
    // The colours it shows in: of the room's, the player's and each palette of the entities' own,
    // those the frame shown matches most pixels of there (a tie: its own reference's)
    const auto code = [](const SpritePaletteRef& ref) {
        switch (ref.source)
        {
        case SpritePaletteRef::Source::ROOM:
            return 0;
        case SpritePaletteRef::Source::PLAYER:
            return 1;
        case SpritePaletteRef::Source::OWN:
            break;
        }
        return 2 + ref.key;
    };
    std::vector<SpritePaletteRef> candidates{SpritePaletteRef::Room(), SpritePaletteRef::Player()};
    for (std::size_t key = 0; key < session.GetEntities().GetPalettes().size(); ++key)
    {
        candidates.push_back(SpritePaletteRef::Own(static_cast<int>(key)));
    }
    int most = -1;
    for (const SpritePaletteRef& candidate : candidates)
    {
        const int matched = match(static_cast<std::size_t>(best.frame), best.hflip, anchor.x + seen.dx, anchor.y + seen.dy,
                                  to_sdl(Colours(session, candidate))).first;
        if (matched > most || (matched == most && candidate == palette))
        {
            most = matched;
            seen.palette = code(candidate);
        }
    }
    return seen;
}
