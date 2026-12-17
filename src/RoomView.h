#ifndef _ROOM_VIEW_H_
#define _ROOM_VIEW_H_

#include "Drawable.h"
#include "EntityPlacement.h"
#include "RoomLayers.h"
#include "SpriteGraphics.h"

#include <SDL3/SDL.h>

#include <array>
#include <memory>
#include <vector>

class Graphics;

// Draws a room's map layers, with a sprite (the player) among them, filling the window, seen
// through a camera the game moves (see CentreOn). As on the Mega Drive, each layer is split by
// its tiles' priority bit and the sprite goes between the low and high tiles, or over everything
// if its own priority is high (see TilePriority). Each part is drawn flat once, when it is set,
// into an 8-bit texture coloured by its palette, so a frame is a handful of draws.
class RoomView : public Drawable
{
public:
    explicit RoomView(std::shared_ptr<Graphics> graphics, float scale = 2.0f);
    ~RoomView() override;
    RoomView(const RoomView&) = delete;
    RoomView& operator=(const RoomView&) = delete;

    // Replace the room shown, hiding the sprite, and centre the camera on it. Throws if its
    // textures can't be made, leaving the old room showing.
    void SetRoom(const RoomGraphics& room);
    // Show no room, and hide the sprite
    void Clear();

    // Give the sprite its graphics: every frame of sheet, coloured by palette (Genesis colours;
    // colour 0 is transparent). Each frame is made into a texture now, so changing frame costs
    // nothing. Hides the sprite. Throws if a texture can't be made, leaving the old graphics.
    void SetSpriteGraphics(const SpriteSheet& sheet, const std::array<uint16_t, 16>& palette);
    // Show the sprite: frame of its sheet (an index into SpriteSheet::frames), mirrored if hflip,
    // with its anchor at anchor (in the room's layer image pixels, see GetEntityAnchor). Cheap, so
    // it can be done every frame. Throws std::out_of_range for a frame the sheet hasn't got.
    void ShowSprite(std::size_t frame, PixelPosition anchor, bool hflip, bool high_priority);
    void HideSprite();

    // Move the camera so this point of the room is in the middle of the view. As in the game, the
    // camera isn't kept over the room: what's beyond its edges shows as the backdrop.
    void CentreOn(int x, int y);

    void SetLayerVisible(RoomLayer layer, bool visible);
    bool IsLayerVisible(RoomLayer layer) const;

    // Darken the room and the sprite as the game fades them (DarkenPalette, palette.asm): each of
    // a colour's three components down by level (of 7), 0 being as they are and 7 black. Rooms and
    // sprite graphics set later are darkened likewise. Cheap with 8-bit textures (a palette change);
    // otherwise each change makes the textures again.
    void SetBrightness(int level);
    static constexpr int BLACK = 7;

    void Draw(SDL_Renderer* renderer) override;

private:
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

    // The sprite's graphics: a texture for each frame of its sheet, all the same size
    struct SpriteFrames
    {
        std::vector<SDL_Texture*> textures;
        int width = 0;
        int height = 0;
        int origin_x = 0; // The anchor's place in a frame, unmirrored
        int origin_y = 0;
    };
    // Where the sprite is shown, if it is
    struct Sprite
    {
        bool shown = false;
        std::size_t frame = 0;
        int x = 0; // Top-left of its frame, in layer image pixels
        int y = 0;
        bool hflip = false;
        bool high_priority = true;
    };

    static Colours ToColours(const std::array<uint16_t, 16>& palette, int darkness = 0);
    // Make the textures again from the images kept for them (32-bit textures, after a fade step)
    void RecolourTextures();
    SDL_Texture* CreateImageTexture(const RoomLayerImage& image, SDL_Palette* image_palette, const Colours& image_colours);
    SDL_Texture* CreateRgbaTexture(const RoomLayerImage& image, const Colours& image_colours) const;
    void DestroyTextures();
    static void DestroySpriteFrames(SpriteFrames& frames);
    float GetViewWidth() const;
    float GetViewHeight() const;
    float GetCameraX() const;
    float GetCameraY() const;
    void DrawLayerPart(SDL_Renderer* renderer, LayerPart part) const;
    void DrawSprite(SDL_Renderer* renderer) const;

    std::shared_ptr<Graphics> graphics;
    float scale;
    SDL_Palette* palette = nullptr;        // The room's
    SDL_Palette* sprite_palette = nullptr; // The sprite's
    // 8-bit textures, unless the renderer turns out not to manage them, or draws them slowly
    bool use_indexed = true;
    std::array<SDL_Texture*, LAYER_PART_COUNT> layer_parts{};
    std::array<bool, 2> layer_visible{true, true}; // Indexed by RoomLayer
    SpriteFrames sprite_frames;
    Sprite sprite;
    int darkness = 0; // See SetBrightness
    std::array<uint16_t, 16> room_palette{};   // Genesis colours, undarkened
    std::array<uint16_t, 16> sprite_palette_colours{};
    // With 32-bit textures, the images they were made from, to colour them again for a fade
    std::array<RoomLayerImage, LAYER_PART_COUNT> layer_images;
    std::vector<RoomLayerImage> sprite_images;
    int width = 0;
    int height = 0;
    // The point of the room's layer images in the middle of the view, in game pixels
    int centre_x = 0;
    int centre_y = 0;
};

#endif // _ROOM_VIEW_H_
