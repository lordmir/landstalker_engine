#include "RoomView.h"
#include "Graphics.h"
#include "Palette.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

RoomView::RoomView(std::shared_ptr<Graphics> graphics, float scale)
    : graphics(std::move(graphics))
    , scale(scale)
{
    // 256 entries, though a room uses 16: SDL keeps a palette's colours in a 256-entry texture on
    // some renderers, and setting only part of it makes WebGL warn about a partial upload
    palette = SDL_CreatePalette(static_cast<int>(Colours().size()));
    sprite_palette = SDL_CreatePalette(static_cast<int>(Colours().size()));
    if (!palette || !sprite_palette)
    {
        const std::string error = SDL_GetError();
        SDL_DestroyPalette(palette);
        SDL_DestroyPalette(sprite_palette);
        throw std::runtime_error("Unable to create the room palettes: " + error);
    }
    // The software renderer scales and blends 8-bit textures pixel by pixel through the palette,
    // several times slower than 32-bit ones
    const char* renderer_name = SDL_GetRendererName(this->graphics->GetRenderer());
    if (renderer_name && std::string(renderer_name) == SDL_SOFTWARE_RENDERER)
    {
        use_indexed = false;
    }
}

RoomView::~RoomView()
{
    DestroyTextures();
    DestroySpriteFrames(sprite_frames);
    SDL_DestroyPalette(palette);
    SDL_DestroyPalette(sprite_palette);
}

void RoomView::DestroyTextures()
{
    for (auto& texture : layer_parts)
    {
        SDL_DestroyTexture(texture);
        texture = nullptr;
    }
}

void RoomView::DestroySpriteFrames(SpriteFrames& frames)
{
    for (auto* texture : frames.textures)
    {
        SDL_DestroyTexture(texture);
    }
    frames = SpriteFrames{};
}

RoomView::Colours RoomView::ToColours(const std::array<uint16_t, 16>& genesis, int level)
{
    // Colour 0 is transparent, as are the entries after the 16: what's behind shows through
    Colours colours{};
    for (std::size_t i = 0; i < genesis.size(); ++i)
    {
        // Each component is 3 bits (in bits 1-3 of its nibble): down by level, stopping at 0
        // (DarkenColour, palette.asm)
        uint16_t colour = genesis[i];
        if (level > 0)
        {
            colour = 0;
            for (int shift = 0; shift < 12; shift += 4)
            {
                const int component = (genesis[i] >> (shift + 1)) & 7;
                colour |= static_cast<uint16_t>(std::max(component - level, 0) << (shift + 1));
            }
        }
        colours[i] = Palette::GenesisToSdlColour(colour);
    }
    colours[0].a = 0;
    return colours;
}

SDL_Texture* RoomView::CreateImageTexture(const RoomLayerImage& image, SDL_Palette* image_palette, const Colours& image_colours)
{
    SDL_Renderer* renderer = graphics->GetRenderer();
    // Check the size first, so the error says why rather than just that it failed
    if (image.width <= 0 || image.height <= 0)
    {
        throw std::runtime_error("The image has no size (" + std::to_string(image.width) + "x" + std::to_string(image.height) + " pixels)");
    }
    // 0 means the renderer has no limit
    const auto max_size = SDL_GetNumberProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0);
    if (max_size > 0 && (image.width > max_size || image.height > max_size))
    {
        throw std::runtime_error("The image is " + std::to_string(image.width) + "x" + std::to_string(image.height) +
            " pixels: this renderer's textures can be up to " + std::to_string(max_size) + "x" + std::to_string(max_size));
    }
    if (use_indexed)
    {
        // 8-bit, coloured by a shared palette, so a palette change (e.g. a fade) needs no new upload
        SDL_Texture* texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_INDEX8, SDL_TEXTUREACCESS_STATIC, image.width, image.height);
        if (texture && SDL_SetTexturePalette(texture, image_palette) && SDL_UpdateTexture(texture, nullptr, image.pixels.data(), image.width))
        {
            SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
            return texture;
        }
        const std::string error = SDL_GetError();
        SDL_DestroyTexture(texture);
        // A renderer without 8-bit textures: colour the pixels here from now on
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "No 8-bit textures (%s): using 32-bit ones", error.c_str());
        use_indexed = false;
    }
    return CreateRgbaTexture(image, image_colours);
}

SDL_Texture* RoomView::CreateRgbaTexture(const RoomLayerImage& image, const Colours& image_colours) const
{
    SDL_Renderer* renderer = graphics->GetRenderer();
    std::vector<SDL_Color> rgba(image.pixels.size());
    for (std::size_t i = 0; i < image.pixels.size(); ++i)
    {
        rgba[i] = image_colours[image.pixels[i]];
    }
    SDL_Texture* texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, image.width, image.height);
    if (!texture || !SDL_UpdateTexture(texture, nullptr, rgba.data(), image.width * static_cast<int>(sizeof(SDL_Color))))
    {
        const std::string error = SDL_GetError();
        SDL_DestroyTexture(texture);
        throw std::runtime_error("Unable to create a " + std::to_string(image.width) + "x" + std::to_string(image.height) +
            " texture: " + error);
    }
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
    return texture;
}

void RoomView::SetRoom(const RoomGraphics& room)
{
    const Colours colours = ToColours(room.palette, darkness);

    // Make every part before replacing any, so a failure leaves the old room showing in its own
    // colours
    std::array<SDL_Texture*, LAYER_PART_COUNT> textures{};
    std::array<RoomLayerImage, LAYER_PART_COUNT> images;
    try
    {
        images[BACKGROUND_LOW] = ComposeRoomLayer(room, RoomLayer::BACKGROUND, TilePriority::LOW);
        images[FOREGROUND_LOW] = ComposeRoomLayer(room, RoomLayer::FOREGROUND, TilePriority::LOW);
        images[BACKGROUND_HIGH] = ComposeRoomLayer(room, RoomLayer::BACKGROUND, TilePriority::HIGH);
        images[FOREGROUND_HIGH] = ComposeRoomLayer(room, RoomLayer::FOREGROUND, TilePriority::HIGH);
        for (std::size_t i = 0; i < textures.size(); ++i)
        {
            textures[i] = CreateImageTexture(images[i], palette, colours);
        }
        // (Had making one turn 8-bit textures off, the ones before are coloured anyway: as now)
    }
    catch (...)
    {
        for (auto* texture : textures)
        {
            SDL_DestroyTexture(texture);
        }
        throw;
    }
    DestroyTextures();
    HideSprite();
    layer_parts = textures;
    room_palette = room.palette;
    layer_images = use_indexed ? std::array<RoomLayerImage, LAYER_PART_COUNT>{} : std::move(images);
    SDL_SetPaletteColors(palette, colours.data(), 0, static_cast<int>(colours.size()));
    width = GetRoomPixelWidth(room.map);
    height = GetRoomPixelHeight(room.map);
    CentreOn(width / 2, height / 2);
}

void RoomView::Clear()
{
    DestroyTextures();
    layer_images = {};
    HideSprite();
    width = 0;
    height = 0;
    centre_x = 0;
    centre_y = 0;
}

void RoomView::SetSpriteGraphics(const SpriteSheet& sheet, const std::array<uint16_t, 16>& genesis)
{
    const Colours colours = ToColours(genesis, darkness);
    std::vector<RoomLayerImage> images;
    // Make every frame before replacing any, so a failure leaves the old graphics
    SpriteFrames frames;
    frames.width = sheet.frame_width;
    frames.height = sheet.frame_height;
    frames.origin_x = sheet.origin_x;
    frames.origin_y = sheet.origin_y;
    try
    {
        for (std::size_t i = 0; i < sheet.frames.size(); ++i)
        {
            RoomLayerImage image;
            image.width = sheet.frame_width;
            image.height = sheet.frame_height;
            image.pixels = sheet.frames[i];
            if (image.pixels.size() != static_cast<std::size_t>(image.width) * image.height)
            {
                throw std::runtime_error("The sprite's frame " + std::to_string(i) + " isn't " + std::to_string(image.width) +
                    "x" + std::to_string(image.height) + " pixels");
            }
            for (auto& pixel : image.pixels)
            {
                pixel &= 0x0F;
            }
            frames.textures.push_back(CreateImageTexture(image, sprite_palette, colours));
            images.push_back(std::move(image));
        }
    }
    catch (...)
    {
        DestroySpriteFrames(frames);
        throw;
    }
    DestroySpriteFrames(sprite_frames);
    sprite_frames = std::move(frames);
    HideSprite();
    sprite_palette_colours = genesis;
    sprite_images = use_indexed ? std::vector<RoomLayerImage>{} : std::move(images);
    SDL_SetPaletteColors(sprite_palette, colours.data(), 0, static_cast<int>(colours.size()));
}

void RoomView::SetBrightness(int level)
{
    level = std::clamp(level, 0, BLACK);
    if (level == darkness)
    {
        return;
    }
    darkness = level;
    const Colours colours = ToColours(room_palette, darkness);
    const Colours sprite_colours = ToColours(sprite_palette_colours, darkness);
    // The 8-bit textures take their colours from the palettes as they're drawn
    SDL_SetPaletteColors(palette, colours.data(), 0, static_cast<int>(colours.size()));
    SDL_SetPaletteColors(sprite_palette, sprite_colours.data(), 0, static_cast<int>(sprite_colours.size()));
    if (!use_indexed)
    {
        RecolourTextures();
    }
}

void RoomView::RecolourTextures()
{
    try
    {
        const Colours colours = ToColours(room_palette, darkness);
        for (std::size_t i = 0; i < layer_parts.size(); ++i)
        {
            if (layer_parts[i] && layer_images[i].width > 0)
            {
                SDL_Texture* texture = CreateRgbaTexture(layer_images[i], colours);
                SDL_DestroyTexture(layer_parts[i]);
                layer_parts[i] = texture;
            }
        }
        const Colours sprite_colours = ToColours(sprite_palette_colours, darkness);
        for (std::size_t i = 0; i < sprite_frames.textures.size() && i < sprite_images.size(); ++i)
        {
            SDL_Texture* texture = CreateRgbaTexture(sprite_images[i], sprite_colours);
            SDL_DestroyTexture(sprite_frames.textures[i]);
            sprite_frames.textures[i] = texture;
        }
    }
    catch (const std::exception& e)
    {
        // The fade shows wrongly, but the game goes on
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Unable to recolour the room: %s", e.what());
    }
}

void RoomView::ShowSprite(std::size_t frame, PixelPosition anchor, bool hflip, bool high_priority)
{
    if (frame >= sprite_frames.textures.size())
    {
        throw std::out_of_range("The sprite has no frame " + std::to_string(frame) + " (it has " +
            std::to_string(sprite_frames.textures.size()) + ")");
    }
    sprite.shown = true;
    sprite.frame = frame;
    // Mirrored, the frame turns about the anchor's column, so its origin moves to the other side
    sprite.x = hflip ? anchor.x + sprite_frames.origin_x - sprite_frames.width : anchor.x - sprite_frames.origin_x;
    sprite.y = anchor.y - sprite_frames.origin_y;
    sprite.hflip = hflip;
    sprite.high_priority = high_priority;
}

void RoomView::HideSprite()
{
    sprite = Sprite{};
}

void RoomView::CentreOn(int x, int y)
{
    centre_x = x;
    centre_y = y;
}

void RoomView::SetLayerVisible(RoomLayer layer, bool visible)
{
    layer_visible[static_cast<std::size_t>(layer)] = visible;
}

bool RoomView::IsLayerVisible(RoomLayer layer) const
{
    return layer_visible[static_cast<std::size_t>(layer)];
}

float RoomView::GetViewWidth() const
{
    // Whole game pixels, to cover a view that isn't a whole number of them across
    return std::ceil(graphics->GetWidth() / scale);
}

float RoomView::GetViewHeight() const
{
    return std::ceil(graphics->GetHeight() / scale);
}

float RoomView::GetCameraX() const
{
    // A whole game pixel, so every pixel is drawn the same size; and worked out as it's drawn, so
    // the camera stays on its point when the view changes size
    // (Rounding halves up, not away from zero, so a half lands the same way either side of 0)
    return std::floor(centre_x - graphics->GetWidth() / scale / 2.0f + 0.5f);
}

float RoomView::GetCameraY() const
{
    return std::floor(centre_y - graphics->GetHeight() / scale / 2.0f + 0.5f);
}

void RoomView::DrawLayerPart(SDL_Renderer* renderer, LayerPart part) const
{
    const bool background = part == BACKGROUND_LOW || part == BACKGROUND_HIGH;
    SDL_Texture* texture = layer_parts[part];
    if (!texture || !layer_visible[static_cast<std::size_t>(background ? RoomLayer::BACKGROUND : RoomLayer::FOREGROUND)])
    {
        return;
    }
    // Clip to the texture: SDL would stretch a source rectangle that runs off its edge
    SDL_FRect s{GetCameraX(), GetCameraY(), GetViewWidth(), GetViewHeight()};
    SDL_FRect d{0.0f, 0.0f, s.w * scale, s.h * scale};
    if (s.x < 0)
    {
        d.x -= s.x * scale;
        d.w += s.x * scale;
        s.w += s.x;
        s.x = 0;
    }
    if (s.y < 0)
    {
        d.y -= s.y * scale;
        d.h += s.y * scale;
        s.h += s.y;
        s.y = 0;
    }
    if (s.x + s.w > width)
    {
        const float over = s.x + s.w - width;
        s.w -= over;
        d.w -= over * scale;
    }
    if (s.y + s.h > height)
    {
        const float over = s.y + s.h - height;
        s.h -= over;
        d.h -= over * scale;
    }
    if (s.w > 0 && s.h > 0)
    {
        SDL_RenderTexture(renderer, texture, &s, &d);
    }
}

void RoomView::DrawSprite(SDL_Renderer* renderer) const
{
    if (!sprite.shown)
    {
        return;
    }
    // The same whole-pixel camera as the layers, so the sprite stays put on the floor as it scrolls.
    // The renderer clips whatever is off screen.
    const SDL_FRect dst{(sprite.x - GetCameraX()) * scale, (sprite.y - GetCameraY()) * scale,
        sprite_frames.width * scale, sprite_frames.height * scale};
    SDL_RenderTextureRotated(renderer, sprite_frames.textures[sprite.frame], nullptr, &dst, 0.0, nullptr,
        sprite.hflip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
}

void RoomView::Draw(SDL_Renderer* renderer)
{
    // The Mega Drive's order, back to front
    DrawLayerPart(renderer, BACKGROUND_LOW);
    DrawLayerPart(renderer, FOREGROUND_LOW);
    if (!sprite.high_priority)
    {
        DrawSprite(renderer);
    }
    DrawLayerPart(renderer, BACKGROUND_HIGH);
    DrawLayerPart(renderer, FOREGROUND_HIGH);
    if (sprite.high_priority)
    {
        DrawSprite(renderer);
    }
}
