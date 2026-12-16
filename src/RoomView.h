#ifndef _ROOM_VIEW_H_
#define _ROOM_VIEW_H_

#include "Drawable.h"
#include "EntityPlacement.h"
#include "RoomLayers.h"
#include "SpriteGraphics.h"

#include <SDL3/SDL.h>

#include <array>
#include <memory>

class Graphics;

// Draws a room's map layers, with a sprite (the player) among them, filling the window, with a
// camera the arrow keys scroll. As on the Mega Drive, each layer is split by its tiles' priority
// bit and the sprite goes between the low and high tiles, or over everything if its own priority
// is high (see TilePriority). Each part is drawn flat once, when it is set, into an 8-bit texture
// coloured by its palette, so a frame is a handful of draws.
class RoomView : public Drawable
{
public:
    explicit RoomView(std::shared_ptr<Graphics> graphics, float scale = 2.0f);
    ~RoomView() override;
    RoomView(const RoomView&) = delete;
    RoomView& operator=(const RoomView&) = delete;

    // Replace the room shown, removing any sprite, and centre the camera on it. Throws if its
    // textures can't be made, leaving the old room showing.
    void SetRoom(const RoomGraphics& room);
    // Show no room
    void Clear();

    // Show a sprite in the room: frame of sheet, mirrored if hflip, with its anchor at anchor (in
    // the room's layer image pixels, see GetEntityAnchor), coloured by palette (Genesis colours;
    // colour 0 is transparent). Throws if its texture can't be made, leaving the old one showing.
    void SetSprite(const SpriteSheet& sheet, std::size_t frame, bool hflip, const std::array<uint16_t, 16>& palette,
        PixelPosition anchor, bool high_priority);
    void ClearSprite();

    // Move the camera so this point of the room is in the middle of the view
    void CentreOn(int x, int y);

    void SetLayerVisible(RoomLayer layer, bool visible);
    bool IsLayerVisible(RoomLayer layer) const;

    void OnTick(unsigned int total_ticks) override;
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

    struct Sprite
    {
        SDL_Texture* texture = nullptr;
        int x = 0; // Top-left of its frame, in layer image pixels
        int y = 0;
        int width = 0;
        int height = 0;
        bool hflip = false;
        bool high_priority = true;
    };

    // Game pixels the arrow keys scroll the camera by each tick (1/60s)
    static constexpr float SCROLL_SPEED = 4.0f;

    static Colours ToColours(const std::array<uint16_t, 16>& palette);
    SDL_Texture* CreateImageTexture(const RoomLayerImage& image, SDL_Palette* image_palette, const Colours& image_colours);
    SDL_Texture* CreateRgbaTexture(const RoomLayerImage& image, const Colours& image_colours) const;
    void DestroyTextures();
    void ClampCamera();
    float GetViewWidth() const;
    float GetViewHeight() const;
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
    Sprite sprite;
    int width = 0;
    int height = 0;
    // Top-left of the view in the room's layer images, in game pixels
    float camera_x = 0.0f;
    float camera_y = 0.0f;
};

#endif // _ROOM_VIEW_H_
