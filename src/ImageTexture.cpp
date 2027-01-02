#include "ImageTexture.h"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace
{
    std::size_t Index(int width, int x, int y)
    {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);
    }
}

ImageTexture::ImageTexture(SDL_Renderer* renderer, int width, int height, const std::vector<uint8_t>& values, const Limits& limits)
    : renderer(renderer), width(width), height(height)
{
    if (limits.indexed)
    {
        // 256 colours, all of them always set: part of a palette is a partial upload to WebGL, which warns
        palette = SDL_CreatePalette(static_cast<int>(Colours().size()));
        bool made = palette && CreateTiles(SDL_PIXELFORMAT_INDEX8, limits);
        for (std::size_t i = 0; made && i < tiles.size(); ++i)
        {
            const Tile& tile = tiles[i];
            made = SDL_SetTexturePalette(tile.texture, palette) &&
                   SDL_UpdateTexture(tile.texture, nullptr, &values[Index(width, tile.at.x, tile.at.y)], width);
        }
        if (made)
        {
            return;
        }
        // A renderer without 8-bit textures
        DestroyTiles();
        SDL_DestroyPalette(palette);
        palette = nullptr;
    }
    Create32Bit(limits);
}

ImageTexture::ImageTexture(SDL_Renderer* renderer, int width, int height, const Limits& limits)
    : renderer(renderer), width(width), height(height)
{
    Create32Bit(limits);
}

void ImageTexture::Create32Bit(const Limits& limits)
{
    if (!CreateTiles(SDL_PIXELFORMAT_RGBA8888, limits))
    {
        DestroyTiles(); // (The destructor won't run)
        Check(false, "create");
    }
}

ImageTexture::~ImageTexture()
{
    DestroyTiles();
    SDL_DestroyPalette(palette);
}

void ImageTexture::DestroyTiles()
{
    for (const Tile& tile : tiles)
    {
        SDL_DestroyTexture(tile.texture);
    }
    tiles.clear();
}

void ImageTexture::Check(bool ok, const char* what) const
{
    if (!ok)
    {
        throw std::runtime_error("Unable to " + std::string(what) + " a " + std::to_string(width) + "x" + std::to_string(height) + " picture's texture: " + SDL_GetError());
    }
}

bool ImageTexture::CreateTiles(SDL_PixelFormat format, const Limits& limits)
{
    // 0: no limit
    const Sint64 renderers = SDL_GetNumberProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0);
    int size = std::max(width, height);
    size = renderers > 0 ? static_cast<int>(std::min<Sint64>(size, renderers)) : size;
    size = limits.max_size > 0 ? std::min(size, limits.max_size) : size;
    if (size < std::max(width, height))
    {
        size -= size < limits.multiple ? 0 : size % limits.multiple; // (Pixels bigger than a texture can only be cut)
    }
    for (int y = 0; y < height; y += size)
    {
        for (int x = 0; x < width; x += size)
        {
            Tile tile{{x, y, std::min(size, width - x), std::min(size, height - y)}};
            tile.texture = SDL_CreateTexture(renderer, format, SDL_TEXTUREACCESS_STATIC, tile.at.w, tile.at.h);
            if (!tile.texture)
            {
                return false;
            }
            tiles.push_back(tile);
            SDL_SetTextureBlendMode(tile.texture, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(tile.texture, SDL_SCALEMODE_NEAREST);
        }
    }
    return true;
}

template <class At> void ImageTexture::Upload(At colour_at)
{
    std::vector<uint32_t> pixels;
    for (const Tile& tile : tiles)
    {
        pixels.resize(Index(tile.at.w, 0, tile.at.h));
        for (int y = 0; y < tile.at.h; ++y)
        {
            for (int x = 0; x < tile.at.w; ++x)
            {
                pixels[Index(tile.at.w, x, y)] = colour_at(Index(width, tile.at.x + x, tile.at.y + y));
            }
        }
        Check(SDL_UpdateTexture(tile.texture, nullptr, pixels.data(), tile.at.w * static_cast<int>(sizeof(uint32_t))), "fill");
    }
}

void ImageTexture::SetColours(const std::vector<uint8_t>& values, const Colours& colours)
{
    if (palette)
    {
        Check(SDL_SetPaletteColors(palette, colours.data(), 0, static_cast<int>(colours.size())), "colour");
        return;
    }
    std::array<uint32_t, std::tuple_size_v<Colours>> packed{};
    for (std::size_t i = 0; i < packed.size(); ++i)
    {
        const SDL_Color& c = colours[i];
        packed[i] = static_cast<uint32_t>(c.r) << 24 | static_cast<uint32_t>(c.g) << 16 | static_cast<uint32_t>(c.b) << 8 | c.a;
    }
    Upload([&](std::size_t i) { return packed[values[i]]; });
}

void ImageTexture::SetPixels(const std::vector<uint32_t>& pixels)
{
    Upload([&](std::size_t i) { return pixels[i]; });
}

void ImageTexture::Draw(const SDL_Rect& part, double x, double y, double scale) const
{
    for (const Tile& tile : tiles)
    {
        SDL_Rect shown;
        if (!SDL_GetRectIntersection(&tile.at, &part, &shown))
        {
            continue;
        }
        const SDL_FRect from{static_cast<float>(shown.x - tile.at.x), static_cast<float>(shown.y - tile.at.y), static_cast<float>(shown.w), static_cast<float>(shown.h)};
        const SDL_FRect to{static_cast<float>(x + (shown.x - part.x) * scale), static_cast<float>(y + (shown.y - part.y) * scale),
                           static_cast<float>(shown.w * scale), static_cast<float>(shown.h * scale)};
        SDL_RenderTexture(renderer, tile.texture, &from, &to);
    }
}
