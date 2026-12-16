#include "Texture.h"
#include "Utils.h"
#include <SDL3/SDL.h>
#include <iostream>
#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>

static const std::array<SDL_PixelFormat, 9> PIXEL_FORMATS = {
    SDL_PIXELFORMAT_UNKNOWN, // 0
    SDL_PIXELFORMAT_INDEX1MSB, // 1
    SDL_PIXELFORMAT_INDEX2MSB, // 2
    SDL_PIXELFORMAT_UNKNOWN, // 3
    SDL_PIXELFORMAT_INDEX4MSB, // 4
    SDL_PIXELFORMAT_UNKNOWN, // 5
    SDL_PIXELFORMAT_UNKNOWN, // 6
    SDL_PIXELFORMAT_UNKNOWN, // 7
    SDL_PIXELFORMAT_INDEX8, // 8
};

static const std::vector<SDL_Color> DEFAULT_PALETTE = {
    {0x00, 0x00, 0x00, 0xFF},
    {0xFF, 0xFF, 0xFF, 0x00}
};

Texture::Texture(std::shared_ptr<Graphics> graphics, const std::filesystem::path& path, unsigned int tile_w, unsigned int tile_h, unsigned int bitdepth)
    : Texture(graphics, read_bytes(path), tile_w, tile_h, bitdepth)
{
}

Texture::Texture(std::shared_ptr<Graphics> graphics, std::vector<uint8_t> pixels, unsigned int tile_w, unsigned int tile_h, unsigned int bitdepth)
	: tile_width(tile_w)
	, tile_height(tile_h)
	, bitdepth(bitdepth)
    , pixels_per_byte(8 / bitdepth)
    , bytes_per_tile(tile_w * tile_h / pixels_per_byte)
    , stride(tile_w / pixels_per_byte)
    , total_colours(1 << bitdepth)
	, tile_count(0)
    , graphics(graphics)
	, tex(nullptr)
	, surf(nullptr)
{
    bytes = std::make_unique<std::vector<uint8_t>>(std::move(pixels));

    total_h = bytes->size() / stride;
    tile_count = total_h / tile_h;

    surf = SDL_CreateSurfaceFrom(tile_w, total_h, PIXEL_FORMATS[bitdepth],
        bytes->data(), stride);
    SDL_SetSurfaceBlendMode(surf, SDL_BLENDMODE_BLEND);
    SetColours(DEFAULT_PALETTE);
}

Texture::Texture(const Texture &rhs)
    : tile_width(rhs.tile_width)
    , tile_height(rhs.tile_height)
    , bitdepth(rhs.bitdepth)
    , pixels_per_byte(8 / bitdepth)
    , bytes_per_tile(tile_width * tile_height / pixels_per_byte)
    , stride(tile_width / pixels_per_byte)
    , total_colours(1 << bitdepth)
	, tile_count(rhs.tile_count)
    , total_h(rhs.total_h)
    , graphics(rhs.graphics)
	, tex(nullptr)
	, surf(nullptr)
{
    bytes = std::make_unique<std::vector<uint8_t>>(*(rhs.bytes));
    surf = SDL_CreateSurfaceFrom(tile_width, total_h, PIXEL_FORMATS[bitdepth],
        bytes->data(), stride);
    SDL_SetSurfaceBlendMode(surf, SDL_BLENDMODE_BLEND);
    SetColours(DEFAULT_PALETTE);
}

Texture::~Texture()
{
	// Free SDL resources if they were allocated
	if (tex) {
		SDL_DestroyTexture(tex);
		tex = nullptr;
	}
	if (surf) {
		SDL_DestroySurface(surf);
		surf = nullptr;
	}
}

void Texture::SetColours(const std::vector<SDL_Color>& colours, const std::vector<int>& indices)
{
    std::vector<SDL_Color> effective(std::min<std::size_t>(colours.size(), total_colours));
    for (std::size_t i = 0; i < effective.size(); ++i)
    {
        effective[i] = colours.at(i < indices.size() ? static_cast<std::size_t>(indices.at(i)) : i);
    }
    const auto same_colour = [](const SDL_Color& a, const SDL_Color& b)
    {
        return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
    };
    if (tex && std::equal(effective.begin(), effective.end(), applied_colours.begin(), applied_colours.end(), same_colour))
    {
        return;
    }

    auto pal = SDL_CreatePalette(total_colours);
    if (!pal)
    {
        throw std::runtime_error(std::string("Unable to create palette: ") + SDL_GetError());
    }
    SDL_SetPaletteColors(pal, effective.data(), 0, static_cast<int>(effective.size()));
    const bool palette_set = SDL_SetSurfacePalette(surf, pal);
    SDL_DestroyPalette(pal); // The surface keeps its own reference
    if (!palette_set)
    {
        throw std::runtime_error(std::string("Unable to set palette: ") + SDL_GetError());
    }

    // Colour the pixels into the one texture, made once: some boxes change a colour every frame
    // (e.g. FpsBox's pulsing background), and making a new texture each time is slow
    SDL_Surface* rgba = SDL_ConvertSurface(surf, SDL_PIXELFORMAT_RGBA32);
    if (!rgba)
    {
        throw std::runtime_error(std::string("Unable to colour texture: ") + SDL_GetError());
    }
    if (!tex)
    {
        tex = SDL_CreateTexture(graphics->GetRenderer(), SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, rgba->w, rgba->h);
        if (!tex)
        {
            const std::string error = SDL_GetError();
            SDL_DestroySurface(rgba);
            throw std::runtime_error("Unable to create texture: " + error);
        }
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_PIXELART);
    }
    const bool updated = SDL_UpdateTexture(tex, nullptr, rgba->pixels, rgba->pitch);
    SDL_DestroySurface(rgba);
    if (!updated)
    {
        throw std::runtime_error(std::string("Unable to update texture: ") + SDL_GetError());
    }
    applied_colours = std::move(effective);
}

SDL_Texture* Texture::GetSdlTexture()
{
    return tex;
}

SDL_Surface* Texture::GetSdlSurface()
{
    return surf;
}

SDL_FRect Texture::GetSourceRect(int tile_index) const
{
    // Implementation for getting the source rectangle of a character
    if(tile_index >= 0 && static_cast<unsigned int>(tile_index) < tile_count)
    {
        return SDL_FRect{0.0f, static_cast<float>(tile_height * tile_index),
                         static_cast<float>(tile_width), static_cast<float>(tile_height)};
    }
    return SDL_FRect{};
}

SDL_FRect Texture::GetDestRect(int tile_index, float x, float y, float x_scale, float y_scale) const
{
    // Implementation for getting the destination rectangle of a character with scaling
    if(tile_index >= 0 && static_cast<unsigned int>(tile_index) < tile_count)
    {
        return SDL_FRect{x, y, static_cast<float>(tile_width) * x_scale,
            static_cast<float>(tile_height) * y_scale};
    }
    return SDL_FRect{};
}

void Texture::DrawTile(SDL_Renderer *renderer, const Tile &tile, float x, float y, float x_scale, float y_scale)
{
    auto src_rect = GetSourceRect(tile.index);
    auto dest_rect = GetDestRect(tile.index, x, y, x_scale, y_scale);
    if (!tile.hflip && !tile.vflip)
    {
        SDL_RenderTexture(renderer, tex, &src_rect, &dest_rect);
    }
    else
    {
        SDL_FlipMode flip_mode = static_cast<SDL_FlipMode>((tile.hflip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE) | (tile.vflip ? SDL_FLIP_VERTICAL : SDL_FLIP_NONE));
        SDL_RenderTextureRotated(renderer, tex, &src_rect, &dest_rect, 0.0, nullptr, flip_mode);
    }
}
