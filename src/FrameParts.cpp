#include "FrameParts.h"

#include "AssetSource.h"
#include "DefaultAssets.h"
#include "DialogueBox.h"
#include "Font.h"
#include "FpsBox.h"
#include "Graphics.h"
#include "Hud.h"
#include "InventoryMenu.h"
#include "Palette.h"
#include "SessionSprites.h"
#include "StateMenu.h"
#include "Texture.h"
#include "combat/Quake.h"
#include "combat/Spawn.h"
#include "dialogue/SpellBookEffect.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

namespace frame_parts
{
    namespace
    {
        // Friday's overlay sprite (her animation's tiles: RoomSession::GetFridayPose)
        constexpr int FRIDAY_SPRITE = session_sprites::FRIDAY_SPRITE;

        // The Spell Book's ripple for the view's rows (the player's anchor on the centre one), or none
        std::optional<RoomView::RowWarp> MakeRowWarp(const RoomView& view, const RoomSession& session)
        {
            const auto& wave = session.GetScreenWave();
            if (!wave)
            {
                return std::nullopt;
            }
            return RoomView::RowWarp{wave->Offsets(view.GetCentreRow(), static_cast<int>(view.GetViewHeight())), true};
        }
    }

    std::shared_ptr<const SpriteSheet> MakeBurnSheet(const AssetSource& assets, GameState::Transient::Combat::EffectTiles tiles,
                                                     const combat::SpawnRules* rules)
    {
        using Tiles = GameState::Transient::Combat::EffectTiles;
        if (tiles != Tiles::MAGIC && tiles != Tiles::THUNDER && tiles != Tiles::ICE)
        {
            throw std::runtime_error("the tiles there (the Gaia Sword's, or the coin fall's) aren't an overlay's two frames");
        }
        const char* name = tiles == Tiles::MAGIC ? "sword/MagicSwordGfx" : tiles == Tiles::THUNDER ? "sword/ThunderSwordGfx" : "sword/IceSwordGfx";
        const TileImages images = assets.GetEffectTiles(name);
        const std::string what = std::string("graphics/effects/") + name;
        if (images.tiles.size() != 2 || images.width != 32 || images.height != 48)
        {
            throw std::runtime_error(what + " isn't two 32x48 frames");
        }
        auto sheet = std::make_shared<SpriteSheet>();
        // _chkHitOverlay's subi.w #left,d1 (ScreenX) and subi.w #up,d2 (ScreenY): combat.yaml's
        // sword_effect (the game's 16 and 40 without them)
        sheet->origin_x = rules ? static_cast<int16_t>(rules->overlay_left) : 0x10;
        sheet->origin_y = rules ? static_cast<int16_t>(rules->overlay_up) : 0x28;
        AddFrames(*sheet, images, what);
        return sheet;
    }

    std::shared_ptr<RoomView> MakeRoomView(const std::shared_ptr<Graphics>& graphics, const AssetSource& assets)
    {
        auto view = std::make_shared<RoomView>(graphics);
        view->SetKazaltWarpPalette(assets.GetKazaltWarpPalette());
        if (assets.GetSineError().empty())
        {
            view->SetSineTable(assets.GetSineTable());
        }
        else
        {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "The tree and Nole warps show flat: %s", assets.GetSineError().c_str());
        }
        return view;
    }

    std::optional<PlayerGraphics> LoadPlayer(const AssetSource& assets, const GameState* state)
    {
        try
        {
            auto sheet = assets.GetSprite(PLAYER_GRAPHIC);
            if (!sheet.picture_error.empty())
            {
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "The player can't be seen: %s", sheet.picture_error.c_str());
            }
            const auto [sword, armour] = state ? PlayerPaletteItems(*state) : std::pair<uint16_t, uint16_t>{0, 0};
            const auto palette = assets.GetPlayerPalette(sword, armour);
            // Something to stand: any frame the game would show missing has a stand-in (see ChooseSheetFrame)
            if (!ChooseSheetFrame(sheet, SpritePose{}))
            {
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "No player to show: the player's sprite has no frame to stand in");
                return std::nullopt;
            }
            return PlayerGraphics{std::make_shared<const SpriteSheet>(std::move(sheet)), palette};
        }
        catch (const std::exception& e)
        {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "No player to show: %s", e.what());
            return std::nullopt;
        }
    }

    void FrameSprites::Show(RoomView& view, const RoomSession& session, const GameState* game_state, const AssetSource* game_assets)
    {
        shown_last.clear();
        view.SetRowWarp(MakeRowWarp(view, session));
        const Player& walker = session.GetPlayer();
        if (!walker.IsInRoom())
        {
            return;
        }
        std::vector<RoomView::SpriteDraw> shown;
        // Friday's overlay sprite (gVDPSprFriday, the sprite table's entry 7, before the room's
        // sprites: in front of them; the textbox, drawn after the room view, covers her), while her Y
        // isn't 0, in normal and frozen frames alike: the frame her animation last loaded to VRAM
        // (LoadFridayTiles: GetFridayPose), at her VDP position (the screen's top left + 128; the
        // frame's top left, its sheet's origin 8, 16 in), the player's anchor at the screen's
        // (160, 104), her tile word's palette line, flip and priority
        const auto& friday_pose = session.GetFridayPose();
        if (game_state && friday_pose && game_state->transient.friday.y != 0)
        {
            const GameState::Transient::Friday& friday = game_state->transient.friday;
            const auto& lookup = session.GetEntities().GetData().sheets;
            const std::shared_ptr<const SpriteSheet> sheet = lookup ? lookup(friday_pose->graphic) : nullptr;
            const auto frame = sheet ? ChooseSheetFrame(*sheet, friday_pose->pose) : std::nullopt;
            if (frame)
            {
                view.SetSpriteSheet(FRIDAY_SPRITE, sheet);
                constexpr int SCREEN_ANCHOR_X = 160;
                constexpr int SCREEN_ANCHOR_Y = 104;
                constexpr int VDP_OFFSET = 128;
                const PixelPosition player_anchor = session.GetCameraAnchor();
                // The VDP flips a sprite within its own box; a sheet's frame flips about its anchor
                const bool hflip = (friday.tile & 0x0800) != 0;
                const int left = player_anchor.x + friday.x - VDP_OFFSET - SCREEN_ANCHOR_X;
                const PixelPosition anchor{hflip ? left + sheet->frame_width - sheet->origin_x : left + sheet->origin_x,
                                           player_anchor.y + friday.y - VDP_OFFSET + sheet->origin_y - SCREEN_ANCHOR_Y};
                // (Her palette line is 2, the player's, in every release's data)
                shown.push_back(RoomView::SpriteDraw{FRIDAY_SPRITE, frame->index, SpritePaletteRef::Player(), anchor, hflip,
                                                     (friday.tile & 0x8000) != 0});
            }
        }
        // (CB11) The quake's debris (RunQuakeEffect: the entries after the room's sprites' in the
        // table, linked before them: in front of them), $F180's tiles as GaiaSwordGfx's frames (the
        // tile word's index from overlay_enemy_tiles', a frame each 16 tiles), its palette line and
        // priority, at its VDP position from the player's anchor (the screen's (160, 104))
        if (const combat::QuakeDebris* debris = session.GetQuakeDebris(); debris && game_state && game_assets &&
            game_state->transient.combat.effect_tiles.f180 == GameState::Transient::Combat::EffectTiles::GAIA && session.GetSpawnRules())
        {
            if (!rocks && !no_rocks)
            {
                try
                {
                    const TileImages images = game_assets->GetEffectTiles("sword/GaiaSwordGfx");
                    if (images.width != 32 || images.height != 32)
                    {
                        throw std::runtime_error("graphics/effects/sword/GaiaSwordGfx isn't 32x32 frames");
                    }
                    auto sheet = std::make_shared<SpriteSheet>();
                    AddFrames(*sheet, images, "graphics/effects/sword/GaiaSwordGfx");
                    rocks = std::move(sheet);
                }
                catch (const std::exception& e)
                {
                    no_rocks = true;
                    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "No quake debris shown: %s", e.what());
                }
            }
            if (rocks)
            {
                view.SetSpriteSheet(DEBRIS_SPRITE, rocks);
                constexpr int SCREEN_ANCHOR_X = 160;
                constexpr int SCREEN_ANCHOR_Y = 104;
                constexpr int VDP_OFFSET = 128;
                constexpr int TILES_PER_FRAME = 16;
                const PixelPosition player_anchor = session.GetCameraAnchor();
                const int base = session.GetSpawnRules()->overlay_enemy_tiles & 0x7FF;
                for (const combat::QuakeDebris::Piece& piece : debris->GetPieces())
                {
                    const int frame = ((piece.tile & 0x7FF) - base) / TILES_PER_FRAME;
                    if (piece.y == 0 || piece.tile == 0 || frame < 0 || static_cast<std::size_t>(frame) >= rocks->frames.size())
                    {
                        continue;
                    }
                    const int line = (piece.tile >> 13) & 3;
                    const SpritePaletteRef palette = line == 2 ? SpritePaletteRef::Player() : SpritePaletteRef::Room();
                    // (The VDP reads 9 bits of each: a piece above the screen wraps to below it)
                    const PixelPosition anchor{player_anchor.x + (piece.x & 0x1FF) - VDP_OFFSET - SCREEN_ANCHOR_X,
                                               player_anchor.y + (piece.y & 0x1FF) - VDP_OFFSET - SCREEN_ANCHOR_Y};
                    shown.push_back(RoomView::SpriteDraw{DEBRIS_SPRITE, static_cast<std::size_t>(frame), palette, anchor, false,
                                                         (piece.tile & 0x8000) != 0});
                }
            }
        }
        view.SetPlaneShake(session.GetPlaneShake());
        // (CB10) The player's burn: its two pieces instead of theirs, in line 1's colours; (CB11) an
        // entity's, of $F180's tiles, in line 2's (the player's)
        const auto overlay = [this, &view, &session, game_state, game_assets](const RoomSession::ShownSprite& sprite)
            -> std::optional<RoomView::SpriteDraw> {
            if (!game_state || !game_assets)
            {
                return std::nullopt;
            }
            const auto tiles = sprite.overlay_tiles;
            auto& burn = burn_sheets[tiles];
            if (!burn && !unshown.count(tiles))
            {
                try
                {
                    burn = MakeBurnSheet(*game_assets, tiles, session.GetSpawnRules());
                }
                catch (const std::exception& e)
                {
                    unshown.insert(tiles);
                    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "No hit overlay: %s (the sprite shows its own frame)", e.what());
                }
            }
            if (!burn)
            {
                return std::nullopt;
            }
            const int key = OVERLAY_SPRITE_FIRST + static_cast<int>(tiles);
            view.SetSpriteSheet(key, burn);
            return RoomView::SpriteDraw{key, *sprite.burn_frame, sprite.entity ? SpritePaletteRef::Player() : session.GetEntities().GetBurnPalette(),
                                        sprite.anchor, false, sprite.high_priority};
        };
        const auto substituted = [this](int key, const RoomSession::ShownSprite& sprite, const SheetFrame& frame) {
            if (frames_substituted.insert(key).second)
            {
                SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s has no frame %zu in animation %zu: showing sheet frame %zu instead "
                    "(and so on for any others missing)", sprite.entity ? ("Sprite " + std::to_string(key)).c_str() : "The player's sprite",
                    sprite.pose.frame, sprite.pose.animation, frame.index);
            }
        };
        session_sprites::AppendListedSprites(shown, session, overlay, substituted);
        shown_last = shown;
        view.ShowSprites(std::move(shown));
        const PixelPosition anchor = session.GetCameraAnchor();
        view.CentreOn(anchor.x, anchor.y);
    }

    Ui MakeUi(const std::shared_ptr<Graphics>& graphics, const std::shared_ptr<const AssetSource>& assets, const DefaultAssets& defaults,
              std::shared_ptr<const GameState> state)
    {
        // The engine's fonts, with the release's glyphs in place of their own for each character it has
        auto main_font = std::make_shared<TextFont>(defaults.main_font);
        auto menu_glyphs = defaults.menu_font;
        assets->GetTextEncoding().MergeMainFont(*main_font, assets->GetTileImages("MainFont"));
        assets->GetTextEncoding().MergeMenuFont(menu_glyphs, assets->GetTileImages("MenuFont"));

        auto menu_font = std::make_shared<Font>(
            std::make_shared<Texture>(graphics, menu_glyphs.PackTiles(), menu_glyphs.GetGlyphWidth(), menu_glyphs.GetGlyphHeight(), 1),
            menu_glyphs.GetCharacters(), std::unordered_map<char32_t, Font::CONTROL_CHAR>{{U'\n', Font::CONTROL_CHAR::NEWLINE}});
        const auto ui_images = assets->GetTileImages("StatusBarGfx", AllowedColours::RGB);
        if (ui_images.width != 8 || ui_images.height != 8)
        {
            throw std::runtime_error("StatusBarGfx is not 8x8 tiles");
        }
        auto ui_tiles = std::make_shared<Texture>(graphics, ui_images);
        // InitPalettes (screeninit.asm): StatusBarPal's colours in 10-14; as in the game, colour 15 is
        // opaque black, for the outlines (only colour 0 is transparent)
        auto ui_pal = std::make_shared<Palette>(assets->ReadPaletteLine("StatusBarPal", 10, 14, "the status bar's palette", true), 10, 14);
        ui_tiles->Show(ui_pal->Shown());
        menu_font->SetColours(ui_pal->GetSdlColours());

        // As tall as the menu font: 8px, or 16px with room for accents in the French and German fonts
        auto new_fps = std::make_shared<FpsBox>(ui_tiles, ui_pal, menu_font, 0, 0, 128, menu_font->GetCharHeight() * 2);
        // The game state, which the HUD shows (without one it shows nothing)
        auto new_hud = std::make_shared<Hud>(ui_tiles, ui_pal, 0, 0, 0, 8);
        new_hud->SetState(std::move(state));
        auto new_dialogue = std::make_shared<DialogueBox>(graphics, assets, main_font, ui_tiles, ui_pal);
        LayOutUi(*graphics, *new_hud, *new_fps, *new_dialogue);
        return Ui{std::move(main_font), std::move(menu_glyphs), std::move(menu_font), std::move(ui_tiles), std::move(ui_pal),
                  std::move(new_fps), std::move(new_hud), std::move(new_dialogue)};
    }

    std::shared_ptr<InventoryMenu> MakeInventoryMenu(const std::shared_ptr<Graphics>& graphics,
                                                     const std::shared_ptr<const AssetSource>& assets, const Ui& ui)
    {
        return std::make_shared<InventoryMenu>(graphics, assets, ui.menu_glyphs, ui.main_font, ui.tiles, ui.palette);
    }

    void LayOutUi(const Graphics& graphics, Hud& hud_box, TextBox& fps_box, DialogueBox& dialogue_box)
    {
        // Whole game pixels (even view units), so each is drawn the same size whatever the view's scale
        const auto snap = [](float units) { return std::floor(units / Graphics::UNITS_PER_GAME_PIXEL) * Graphics::UNITS_PER_GAME_PIXEL; };
        // Lined up against the units wholly on screen, so nothing at the right or bottom is cut off
        const unsigned int view_width = graphics.GetWholeWidth();
        // The HUD runs along the top, as many whole tiles as fit beside the FPS counter (it widens
        // itself to fit its contents)
        const unsigned int fps_width = fps_box.GetExternalWidthPixels();
        const unsigned int hud_tiles = view_width > fps_width ? (view_width - fps_width) / hud_box.tile_width : 0;
        hud_box.SetExternalWidthTiles(std::max(hud_tiles, 2u));
        // The FPS counter goes at the right, beside the HUD (any gap the HUD's whole tiles leave being
        // between them, not at the screen's edge), or below the HUD if the view is too narrow for both
        // with the HUD's parts spaced out, the HUD then having the whole width
        const unsigned int hud_border_tiles = hud_box.GetExternalWidthTiles() - hud_box.GetInternalWidthTiles();
        const bool beside = hud_tiles >= hud_box.GetSpacedInternalWidthTiles() + hud_border_tiles &&
            hud_box.GetExternalWidthPixels() + fps_width <= view_width;
        if (!beside)
        {
            hud_box.SetExternalWidthTiles(std::max(view_width / hud_box.tile_width, 2u));
        }
        fps_box.SetX(view_width > fps_width ? static_cast<unsigned int>(snap(static_cast<float>(view_width - fps_width))) : 0);
        fps_box.SetY(beside ? 0 : hud_box.GetExternalHeightPixels());
        // The textbox sits in the middle of the bottom of the screen, as in the game
        dialogue_box.SetPosition(snap((view_width - dialogue_box.GetWidthPixels()) / 2),
            snap(static_cast<float>(graphics.GetWholeHeight()) - dialogue_box.GetHeightPixels()));
    }

    void ApplyColourState(RoomView& view, const RoomSession& session, Hud* hud, DialogueBox* dialogue_box)
    {
        session_sprites::ApplyColourState(view, session, [hud, dialogue_box](const VisualEffect& effect, int level) {
            if (hud)
            {
                hud->ShowEffect(effect, level);
            }
            if (dialogue_box)
            {
                dialogue_box->ShowEffect(effect, level);
            }
        });
    }

    void ApplyPlayerColours(RoomView& view, const RoomSession& session, PlayerGraphics& graphics, const GameState* game_state,
                            const AssetSource* game_assets)
    {
        // (CB11) GaiaEffect's sword, worn for the quake and taken off after (UpdateEquipPal): the
        // colours of the equipment the state has now
        if (game_state && game_assets)
        {
            try
            {
                const auto worn = PlayerPaletteItems(*game_state);
                graphics.palette = game_assets->GetPlayerPalette(worn.first, worn.second);
            }
            catch (const std::exception& e)
            {
                SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "The player's colours stay: %s", e.what());
            }
        }
        const auto flashed = session.GetPlayerPaletteFx(graphics.palette);
        view.SetPlayerPalette(flashed ? *flashed : graphics.palette);
    }

    std::vector<std::shared_ptr<IDrawable>> Drawables(const std::shared_ptr<RoomView>& room_view,
                                                      const std::shared_ptr<DialogueBox>& dialogue_box,
                                                      const std::shared_ptr<Hud>& hud, const std::shared_ptr<TextBox>& fps)
    {
        std::vector<std::shared_ptr<IDrawable>> drawables = {dialogue_box, hud, fps};
        if (room_view)
        {
            drawables.insert(drawables.begin(), room_view);
        }
        return drawables;
    }

    std::vector<std::shared_ptr<IDrawable>> MenuDrawables(const std::shared_ptr<InventoryMenu>& inventory, const std::shared_ptr<Hud>& hud,
                                                          const std::shared_ptr<TextBox>& fps)
    {
        return {inventory, hud, fps};
    }
}
