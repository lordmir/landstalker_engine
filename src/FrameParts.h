#ifndef _FRAME_PARTS_H_
#define _FRAME_PARTS_H_

// What main.cpp composes each frame from, moved out of it so that the tests draw what the engine
// draws (tests/limits/VanillaFrames.cpp): the player's graphics, the sprites shown besides the
// session's listed ones (Friday, the quake's debris, the hit overlays), the UI as Init makes it (the
// fonts, the status bar's tiles and colours, the FPS box, the HUD and the dialogue box, and the
// menu), where it is laid out, the colours each frame gives the view, and the order the parts are
// drawn in.

#include "IDrawable.h"
#include "RoomSession.h"
#include "RoomView.h"
#include "SpriteGraphics.h"
#include "TextFont.h"
#include "state/GameState.h"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

class AssetSource;
class DialogueBox;
class Font;
class FpsBox;
class Graphics;
class Hud;
class InventoryMenu;
class Palette;
class TextBox;
class Texture;
struct DefaultAssets;
namespace combat
{
    struct SpawnRules;
}

namespace frame_parts
{
    // The player's own sheet (Nigel's: graphic PLAYER_GRAPHIC, which a new game starts with, a form's
    // being read as it is first shown) and colours
    constexpr uint8_t PLAYER_GRAPHIC = 0;
    struct PlayerGraphics
    {
        std::shared_ptr<const SpriteSheet> sheet;
        PaletteLine palette;
    };

    // The view's keys for (CB11) the others' burn overlays (VRAM $F180's tiles: + EffectTiles) and
    // the quake's debris (RunQuakeEffect's pieces of $F180's tiles), under keys no sprite id takes
    constexpr int OVERLAY_SPRITE_FIRST = 0x110;
    constexpr int DEBRIS_SPRITE = 0x120;

    // (CB10) A sword's effect tiles (graphics/effects/sword/<Name>Gfx: two 32x48 frames, each
    // _chkHitOverlay's 4x4 then 4x2 pieces) as a sheet drawn with its top left 16 left of and 40
    // above the anchor (ScreenX - $10, ScreenY - $28). Throws, saying why, if they can't be read.
    // (CB11) The overlay's pieces: the 4x4 piece overlay_left and overlay_up from the anchor, the 4x2
    // one overlay_low_up above it (the tiles' frames lay them out so: the lower piece's top 32 below
    // the upper's, as with the game's values); other tiles (the Gaia Sword's, the coin fall's) aren't
    // laid out as an overlay: throws, saying why
    std::shared_ptr<const SpriteSheet> MakeBurnSheet(const AssetSource& assets, GameState::Transient::Combat::EffectTiles tiles,
                                                     const combat::SpawnRules* rules);

    // The player's sprite and palette (in the colours of the state's sword and armour, if it has
    // one), or nothing (logged) if they can't be read: rooms still show
    std::optional<PlayerGraphics> LoadPlayer(const AssetSource& assets, const GameState* state);

    // The room view, with what its effects are drawn by: the Nole warp's colours
    // (AssetSource::GetKazaltWarpPalette, which throws without them) and the game's sine table
    // (GetSineTable: the tree warp's waves and the Nole warp's fountain). Without the table both
    // show flat, which is logged.
    std::shared_ptr<RoomView> MakeRoomView(const std::shared_ptr<Graphics>& graphics, const AssetSource& assets);

    // The sprites shown each frame: the session's listed ones, and those main.cpp draws besides
    // them, with the sheets it makes for them as they're first needed (the quake's debris, the
    // burn overlays), kept
    class FrameSprites
    {
    public:
        // Draw the player and the room's entities as the session lists them, in the frames the
        // game would show, and keep the camera on the player: as in the game, it follows their
        // feet exactly, with no lag. (The game keeps them 8 pixels above the middle of its 224
        // lines, at (160, 104); here they're in the middle of the window, which has the HUD over
        // its top and the dialogue over its bottom.) Cheap: the view makes each frame once.
        // state and assets: the game's (none: no Friday, debris or overlays)
        void Show(RoomView& view, const RoomSession& session, const GameState* game_state, const AssetSource* game_assets);
        // The sprites the last Show gave the view, front first (none if the player wasn't in a room)
        const std::vector<RoomView::SpriteDraw>& GetShown() const { return shown_last; }

    private:
        std::shared_ptr<const SpriteSheet> rocks;
        bool no_rocks = false;
        std::map<GameState::Transient::Combat::EffectTiles, std::shared_ptr<const SpriteSheet>> burn_sheets;
        std::set<GameState::Transient::Combat::EffectTiles> unshown;
        // The sprites (by sheet key) a frame of which the sheet lacks has been logged: only the
        // first is
        std::set<int> frames_substituted;
        std::vector<RoomView::SpriteDraw> shown_last;
    };

    // The UI as Init makes it from the assets: the engine's fonts with the release's glyphs in
    // place of their own for each character it has, the status bar's tiles in its colours (colour
    // 15 opaque black), the FPS box, the HUD (showing state: none, nothing) and the dialogue box,
    // laid out in the view (LayOutUi). Throws if StatusBarGfx isn't 8x8 tiles, or a part can't
    // be made.
    struct Ui
    {
        std::shared_ptr<TextFont> main_font;
        TextFont menu_glyphs;
        std::shared_ptr<Font> menu_font;
        std::shared_ptr<Texture> tiles;
        std::shared_ptr<Palette> palette;
        std::shared_ptr<FpsBox> fps;
        std::shared_ptr<Hud> hud;
        std::shared_ptr<DialogueBox> dialogue;
    };
    Ui MakeUi(const std::shared_ptr<Graphics>& graphics, const std::shared_ptr<const AssetSource>& assets, const DefaultAssets& defaults,
              std::shared_ptr<const GameState> state);
    // The inventory menu, of the UI's fonts, tiles and colours. Throws if it can't be made.
    std::shared_ptr<InventoryMenu> MakeInventoryMenu(const std::shared_ptr<Graphics>& graphics,
                                                     const std::shared_ptr<const AssetSource>& assets, const Ui& ui);

    // Place the HUD, the FPS counter and the dialogue in the view, whatever size it is now
    void LayOutUi(const Graphics& graphics, Hud& hud_box, TextBox& fps_box, DialogueBox& dialogue_box);

    // The fade and the effect a frame of the session left, on the view and on the HUD's and the
    // textbox's colours (session_sprites::ApplyColourState): darkened before a new room is shown, so
    // it never shows at full brightness first; a fade of all 64 colours darkens or whitens the
    // status bar's too, the HUD's and the textbox's (FadeToBlack's, the white fades'); the room
    // fades' 58 leave them. hud, dialogue_box: none, none recoloured.
    void ApplyColourState(RoomView& view, const RoomSession& session, Hud* hud, DialogueBox* dialogue_box);

    // The player's colours under a script's flash (the church cure's CurePaletteEffect), and back,
    // after a frame of the session that changed them (Events::player_palette_changed): (CB11)
    // GaiaEffect's sword, worn for the quake and taken off after (UpdateEquipPal), the colours of the
    // equipment the state has now (graphics' palette, if game_state and game_assets are given)
    void ApplyPlayerColours(RoomView& view, const RoomSession& session, PlayerGraphics& graphics, const GameState* game_state,
                            const AssetSource* game_assets);

    // What a frame draws, in order: the room (if there is one) under the dialogue box, the HUD and
    // the FPS box; while the menu shows, the menu, the HUD and the FPS box. (The game's sprites draw
    // over the window plane, so it hides them on the textbox's lines with masking sprites, 3-6, as the
    // HUD's with 0 and 1: here the box, every pixel of it drawn, covers them.)
    std::vector<std::shared_ptr<IDrawable>> Drawables(const std::shared_ptr<RoomView>& room_view,
                                                      const std::shared_ptr<DialogueBox>& dialogue_box,
                                                      const std::shared_ptr<Hud>& hud, const std::shared_ptr<TextBox>& fps);
    std::vector<std::shared_ptr<IDrawable>> MenuDrawables(const std::shared_ptr<InventoryMenu>& inventory, const std::shared_ptr<Hud>& hud,
                                                          const std::shared_ptr<TextBox>& fps);
}

#endif // _FRAME_PARTS_H_
