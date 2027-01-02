#ifndef _ROOM_VIEW_H_
#define _ROOM_VIEW_H_

#include "Drawable.h"
#include "VisualEffect.h"
#include "EntityPlacement.h"
#include "RoomLayers.h"
#include "SpriteGraphics.h"

#include <SDL3/SDL.h>

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

class Graphics;

// Draws a room's map layers, with sprites (the player, the room's entities) among them, filling the
// window, seen through a camera the game moves (see CentreOn). As on the Mega Drive, each layer is
// split by its tiles' priority bit and a sprite goes between the low and high tiles, or over
// everything if its own priority is high (see TilePriority). Each part is drawn flat once, when it
// is set, into an 8-bit texture coloured by its palette, so a frame is a handful of draws; and each
// sprite frame the first time it's shown, in each palette it's shown in. A sprite sheet with own
// colours or in true colour (SpriteSheet::NeedsRgba) has 32-bit textures, made again as its colours
// change; a room's own colours are in its 8-bit palette, beside the code's.
class RoomView : public Drawable
{
public:
    explicit RoomView(std::shared_ptr<Graphics> graphics, float scale = 2.0f);
    ~RoomView() override;
    RoomView(const RoomView&) = delete;
    RoomView& operator=(const RoomView&) = delete;

    // Replace the room shown, hiding the sprites, and centre the camera on it, its tile animations
    // on frame 0 (the tileset's own tiles). Throws if its textures can't be made, leaving the old
    // room showing.
    void SetRoom(const RoomGraphics& room);
    // Show the map of the room shown (SetRoom's) as it is now, its cells changed (a tile swap, a
    // door's graphic cleared): only the blocks that differ from those shown are drawn again, and
    // the camera, the sprites, the palettes and the tile animations' frames stay as they are. A map
    // of another size or place is set as SetRoom sets it, the camera kept. Throws as SetRoom does.
    void RefreshMap(const RoomGraphics& room);
    // Show each of the room's tile animations on this frame (in RoomGraphics::animations' order; one
    // left out shows frame 0): only the tiles that change are drawn again. Cheap when nothing changes.
    void SetTileFrames(const std::vector<int>& frames);
    // Show no room, and hide the sprites
    void Clear();

    // Whether to leave out the blocks of the room's view masks (RoomGraphics::view_masks,
    // rooms/view_masks.yaml): where it keeps its tile swaps' sources, which the original game never
    // shows and a view bigger than its screen would. On unless turned off. Drawing alone: the room,
    // its map and everything else that reads it are unchanged. Takes effect as a room is set, or at
    // the next RefreshMap, which then sets the room again (the camera kept).
    void SetViewMasking(bool on);
    bool IsViewMasking() const { return mask_view; }
    // The blocks left out of the room shown, in both layers (each layer's cells once; block 0, blank,
    // not counted)
    int CountMaskedBlocks() const { return masked_blocks; }

    // Sprites: frames of sprite sheets, each given to the view under a key of the caller's choosing
    // (say, the game's sprite graphic id), shown in a palette (see SpritePaletteRef). Sheets and
    // palettes stay from room to room, until they're replaced or not kept (KeepSpriteSheets,
    // KeepSpritePalettes).

    // Give the sheet for key, replacing any it had (nullptr: none). Cheap: each frame is made into
    // a texture when it's first shown, in each palette it's shown in.
    void SetSpriteSheet(int key, std::shared_ptr<const SpriteSheet> sheet);
    // Forget every sheet but these, and their textures
    void KeepSpriteSheets(const std::set<int>& keys);
    // A palette of a sprite's own, SpritePaletteRef::Own(key), as Genesis colours (colour 0 is
    // transparent), replacing any it had. A fade darkens it as it does the room's, except for the
    // colours in undarkened (bit n: colour n), which stay as they are until the screen is black (as
    // the game leaves palette line 3's colours 10-15, the status bar's: FadeOutToDarkness darkens
    // only the first 58 of the 64 colours, d5 = $39 in DarkenPalette's dbf loop; that line's mask
    // is 0xFC00; a fade of all 64, SetColourState's whole, darkens them too). Cheap with 8-bit
    // textures; otherwise the frames in it are coloured again as they're next shown.
    // The line's own colours show instead of the sheets' of the same numbers, and its tone moves both,
    // and true colour pixels (ShowOwn). A fade darkens them whatever undarkened says.
    void SetSpritePalette(int key, const PaletteLine& line, uint16_t undarkened = 0);
    // Forget every sprite palette of their own but these, and the textures in them
    void KeepSpritePalettes(const std::set<int>& keys);
    // The player's palette, SpritePaletteRef::Player(), likewise
    void SetPlayerPalette(const PaletteLine& line);

    // A sprite to show
    // (CB11) The planes' vertical scroll on top of the camera's (the quake's shake: g_VSRAMData's
    // offset, the planes moving up by it), the sprites unmoved
    void SetPlaneShake(int pixels) { plane_shake = pixels; }
    // The room's layers with each row moved across on its own (the per-line H-scroll: SpellBook's
    // ripple, the tree warp's waves), the sprites unmoved
    struct RowWarp
    {
        // How far each of the view's rows, from its top, moves to the right, in game pixels: the last
        // one's for any after it
        std::vector<float> offsets;
        // Each row of the output moves by its own place between the game rows' offsets, rather than
        // all of a game row's by the row's
        bool smooth = false;
    };
    // Until the next call; none: as they are. (A visual effect with waves has its own: SetColourState.)
    void SetRowWarp(std::optional<RowWarp> warp) { row_warp = std::move(warp); }
    // A warped layer's rows: each a strip of the layer's image (whole texels, one high) and where it
    // is drawn, in the output's pixels. view: the part of the image in view (whole pixels, over its
    // edges or not), width and height the image's, scale the output's pixels to a game pixel.
    struct WarpedRow
    {
        SDL_FRect src{}, dst{};
    };
    static std::vector<WarpedRow> WarpRows(const RowWarp& warp, const SDL_FRect& view, int width, int height, float scale);
    // The view's row (from its top, in game pixels) that CentreOn's point is on
    int GetCentreRow() const;
    struct SpriteDraw
    {
        int sheet = 0;         // Its key (see SetSpriteSheet)
        std::size_t frame = 0; // An index into its SpriteSheet::frames
        SpritePaletteRef palette;
        PixelPosition anchor;  // In the room's layer image pixels (see GetEntityAnchor)
        bool hflip = false;    // Mirrored about the anchor
        bool high_priority = true;
    };
    // Show these sprites, replacing those shown: the first drawn over all the others, and so on (see
    // SortSpritesByDepth). Low-priority sprites go behind the room's high-priority tiles; high-
    // priority ones over all its tiles. As on the Mega Drive, a sprite's priority is only against
    // the tiles: where sprites cover each other, the one in front shows (or the high-priority tiles
    // over it, if it's a low-priority one), whatever the priority of those behind. Cheap, so it can
    // be done every frame. One whose sheet, frame or palette the view hasn't got, or whose texture
    // can't be made, isn't drawn (and is logged, once).
    void ShowSprites(std::vector<SpriteDraw> front_first);
    void HideSprites();
    // Whether the view has the sheet, the frame and the palette to draw this sprite (ShowSprites
    // draws none it hasn't)
    bool HasSpriteGraphics(const SpriteDraw& sprite) const;

    // Move the camera so this point of the room is in the middle of the view. As in the game, the
    // camera isn't kept over the room: what's beyond its edges shows as the backdrop.
    void CentreOn(int x, int y);

    // How much of the room the view shows, in game pixels (whole ones: a part of one at an edge
    // counts), whatever is in it
    float GetViewWidth() const;
    float GetViewHeight() const;

    void SetLayerVisible(RoomLayer layer, bool visible);
    bool IsLayerVisible(RoomLayer layer) const;

    // Show the room and the sprites as a visual effect (RoomSession::GetTransition) and a fade have
    // them now. The fade darkens them as the game does (DarkenPalette, palette.asm): each of a
    // colour's three components down by darkness (of 7), 0 being as they are and 7 black; below 0,
    // up by -darkness (a cutscene's white fades, BrightenColour: -7 white). The effect
    // changes the colours its way (VisualEffect::Colour: the Nole warp darkens the room's palette
    // line alone, and puts KazaltWarpPalette's colours in its colours 13 and 14), and draws its
    // sweep, waves or stars. Rooms, sprites and palettes set later are coloured likewise. Cheap with
    // 8-bit textures when the colours change (a palette change); otherwise each change makes the
    // textures again. To be called once a frame, with the state the session has then. whole: the
    // fade is of all 64 colours (FadeToBlack's, RoomSession::IsWholePaletteFade), which darkens the
    // colours a sprite palette leaves undarkened (SetSpritePalette) too.
    void SetColourState(const VisualEffect& effect, int darkness, bool whole = false);
    // The Nole warp's colours (AssetSource::GetKazaltWarpPalette): a pair for each of its steps
    void SetKazaltWarpPalette(std::vector<std::array<uint16_t, 2>> pairs);
    // The game's sine table (AssetSource::GetSineTable), which shapes the tree warp's waves and the
    // Nole warp's fountain (flat without it)
    void SetSineTable(const SineTable& table) { sine_table = table; }
    // The room's palette line as it is now (RoomSession::GetPalette: its palette animations'),
    // shown at the room's brightness, and by the sprites in the room's palette. Cheap when nothing
    // changed, and with 8-bit textures; otherwise the parts of the layers in the animations' colours
    // are coloured again (and those sprites as they're next shown). Its own colours show instead of the
    // tileset's and the sprites' of the same numbers, and its tone moves them (as SetSpritePalette's).
    void SetRoomPalette(const PaletteLine& line);
    static constexpr int BLACK = 7;
    static constexpr int WHITE = 7; // darkness -7

    // For testing: whether to make 8-bit textures (as it does unless the renderer is the software
    // one, or turns out not to manage them) or 32-bit ones. To be called before SetRoom.
    void UseIndexedTextures(bool use);

    void Draw(SDL_Renderer* renderer) override;

private:
    int plane_shake = 0;
    std::optional<RowWarp> row_warp; // See SetRowWarp
    // SDL's software renderer: it takes a mesh apart again, into the rectangles it is made of, by way
    // of texture coordinates that lose the last column of some
    bool software_renderer = false;
    // The effect showing (see SetColourState), and the Nole warp's colours
    VisualEffect effect;
    std::vector<std::array<uint16_t, 2>> kazalt_pairs;
    SineTable sine_table;
    void RefreshColours();
    void DrawEffect(SDL_Renderer* renderer) const;
    // Colours as SDL draws them: a palette, padded to 256 entries
    using Colours = std::array<SDL_Color, 256>;

    // The room's layers, split by tile priority, in the order they're drawn
    enum LayerPart
    {
        BACKGROUND_LOW,
        FOREGROUND_LOW,
        BACKGROUND_HIGH,
        FOREGROUND_HIGH,
        LAYER_PART_COUNT,
    };

    // A palette the view draws in: the room's, the player's, or a sprite's own
    struct PaletteColours
    {
        // Undarkened: its words, its own colours (its palette files'), which show over an image's, and
        // its tone, for both of those
        PaletteLine colours;
        uint16_t undarkened = 0;            // See SetSpritePalette
        // The room's: the tileset's and its animations' own colours (RoomGraphics::own), which its
        // layers show. No sprite's: each has its sheet's.
        OwnColours layer_own;
        SDL_Palette* palette = nullptr;     // As shown (darkened): the 8-bit textures' colours
        uint64_t version = 0;               // Changed whenever the colours shown do
        VisualEffect::Line line = VisualEffect::Line::OTHER;
    };
    // A sprite frame's texture in one palette
    struct FrameTexture
    {
        SDL_Texture* texture = nullptr;
        bool indexed = false;  // 8-bit, coloured by its palette as it's drawn
        uint64_t version = 0;  // 32-bit: the palette's version it was coloured in
        bool failed = false;   // It couldn't be made: not tried again
    };
    struct SheetTextures
    {
        std::shared_ptr<const SpriteSheet> sheet;
        std::map<SpritePaletteRef, std::vector<FrameTexture>> frames; // Indexed by frame, made as shown
    };
    // A high-priority sprite's frame with holes where low-priority sprites in front of it cover it
    // (see DrawSprites), in its palette: made when it's first drawn so, kept while it's drawn so
    struct MaskedTexture
    {
        SpritePaletteRef palette;
        // Its sheet, frame and flip, then each covering sprite's, where it is from it and which of its
        // pixels cover nothing
        std::vector<int> key;
        FrameTexture made;
        bool used = false; // In the last high-priority sprites drawn
    };

    // One of the room's tile animations, and where its tiles are drawn
    struct AnimatedTiles
    {
        RoomTileAnimation animation;
        std::array<std::vector<RoomTilePlacement>, LAYER_PART_COUNT> placements;
        int frame = 0; // The frame drawn
    };

    // A palette's colours as shown (see SetColourState); the room's palette line also has the Nole
    // warp's colours. Entries 64-254: an image's own colours, under the line's, as shown.
    Colours ToColours(const PaletteColours& palette, const OwnColours& image_own) const;
    // The room's layers'
    Colours LayerColours() const { return ToColours(room_palette, room_palette.layer_own); }
    // An own colour or an rgb pixel drawn in this palette, as shown
    uint32_t ShowInLine(uint32_t rgba, const PaletteColours& palette) const;
    // Send the part of a layer part's image in rect to its texture again
    void UpdateLayerPart(LayerPart part, const SDL_Rect& rect);
    // Send pixels (pitch bytes a row) to area of a layer part's texture, coloured as the room's
    // palette is shown; false if SDL can't (SDL_GetError says why)
    bool UploadLayerPixels(LayerPart part, const SDL_Rect& area, const uint8_t* pixels, int pitch);
    // Make the textures again from the images kept for them (32-bit textures, after a fade step)
    void RecolourTextures();
    // Throws if image can't be a texture: it has no size, or is bigger than the renderer allows
    void CheckImageSize(const RoomLayerImage& image) const;
    // An 8-bit texture of image coloured by image_palette, or nullptr (SDL_GetError says why)
    SDL_Texture* CreateIndexedTexture(const RoomLayerImage& image, SDL_Palette* image_palette) const;
    // An 8-bit texture, unless they're off (use_indexed), or turn out not to work, which turns them
    // off; else 32-bit. Throws if it can't be made.
    SDL_Texture* CreateImageTexture(const RoomLayerImage& image, SDL_Palette* image_palette, const Colours& image_colours);
    SDL_Texture* CreateRgbaTexture(const RoomLayerImage& image, const Colours& image_colours) const;
    // A 32-bit texture of these pixels (width x height). Throws if it can't be made.
    SDL_Texture* CreateRgbaTexture(const std::vector<SDL_Color>& pixels, int width, int height) const;
    void DestroyTextures();
    static void DestroyFrameTextures(std::vector<FrameTexture>& textures);
    void DestroySpriteTextures();
    // Show these colours in palette, and change its version
    void SetPaletteColours(PaletteColours& palette, const PaletteLine& colours, uint16_t undarkened);
    PaletteColours* FindPalette(const SpritePaletteRef& ref);
    // The texture to draw a sprite with, made or coloured again if need be; nullptr if it can't be
    SDL_Texture* GetSpriteTexture(const SpriteDraw& sprite);
    // Make made a texture of image (the values of frame of sheet, some of them cleared to 0 where
    // another sprite covers them) in colours: 8-bit if it can be (the sheet needs no more than the
    // line's 16 colours). Throws if it can't be made.
    void MakeSpriteTexture(FrameTexture& made, const RoomLayerImage& image, const SpriteSheet& sheet, std::size_t frame,
                           const PaletteColours& colours);
    // Where a sprite's frame is drawn, in the room's layer image pixels (unmirrored or not)
    static SDL_Rect GetSpriteRect(const SpriteDraw& sprite, const SpriteSheet& sheet);
    // The texture to draw sprites[index], a high-priority one, with: GetSpriteTexture's, less what
    // the low-priority sprites in front of it cover (see DrawSprites); nullptr if it can't be drawn
    SDL_Texture* GetHighSpriteTexture(std::size_t index);
    void DestroyMaskedTextures();
    void LogOnce(const std::string& message);
    float GetCameraX() const;
    float GetCameraY() const;
    void DrawLayerPart(SDL_Renderer* renderer, LayerPart part) const;
    // The waves of the effect showing, as a warp
    RowWarp GetWaveWarp() const;
    // Draw a warped layer's rows, as one mesh
    void DrawWarpedRows(SDL_Renderer* renderer, SDL_Texture* texture, const std::vector<WarpedRow>& rows) const;
    // Draw the sprites of this priority, back to front. The high-priority ones are drawn after the
    // high-priority tiles, each less what the low-priority sprites in front of it cover: the VDP
    // shows a pixel's front sprite (the first in the list that isn't transparent there), and only
    // then puts that sprite's pixel behind or over the tiles by its priority, so a high-priority
    // sprite never shows through a low-priority one in front of it.
    void DrawSprites(SDL_Renderer* renderer, bool high_priority);

    std::shared_ptr<Graphics> graphics;
    float scale;
    PaletteColours room_palette;   // Shared by the sprites in SpritePaletteRef::Room()
    PaletteColours player_palette;
    std::map<int, PaletteColours> sprite_palettes;
    uint64_t colour_changes = 0;   // For PaletteColours::version
    // 8-bit textures, unless the renderer turns out not to manage them, or draws them slowly
    bool use_indexed = true;
    std::array<SDL_Texture*, LAYER_PART_COUNT> layer_parts{};
    std::array<bool, 2> layer_visible{true, true}; // Indexed by RoomLayer
    std::map<int, SheetTextures> sprite_sheets;
    std::vector<SpriteDraw> sprites; // Front first
    std::vector<MaskedTexture> masked_textures; // See GetHighSpriteTexture
    std::set<std::string> logged;    // See LogOnce
    int darkness = 0; // See SetColourState
    bool whole_fade = false; // Likewise
    // The images the textures were made from: with 32-bit textures, to colour them again for a
    // fade; and in a room with animated tiles, to draw those again
    std::array<RoomLayerImage, LAYER_PART_COUNT> layer_images;
    std::vector<AnimatedTiles> animated;
    // The room's palette animations' colours (by pixel value: the code's and own ones), and with
    // 32-bit textures, the part of each layer part's image that may be in them, to colour again when
    // they change
    std::bitset<256> animated_colours;
    std::array<SDL_Rect, LAYER_PART_COUNT> animated_colour_areas{};
    // The map whose blocks are drawn (its layers and place: no heightmap; the view masks' blocks
    // blank when they are left out), for RefreshMap
    RoomMap shown_map;
    // Whether the view masks' blocks are left out (SetViewMasking), whether that changed since the
    // room was set, and how many the room shown has left out
    bool mask_view = true;
    bool mask_setting_changed = false;
    int masked_blocks = 0;
    int width = 0;
    int height = 0;
    // The point of the room's layer images in the middle of the view, in game pixels
    int centre_x = 0;
    int centre_y = 0;
};

#endif // _ROOM_VIEW_H_
