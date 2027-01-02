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
    , stride(tile_w * bitdepth / 8)
    , total_colours(1u << bitdepth)
    , bytes(std::make_unique<std::vector<uint8_t>>(std::move(pixels)))
    , graphics(graphics)
{
    Start();
}

namespace
{
    std::vector<uint32_t> Joined(const std::vector<std::vector<uint32_t>>& tiles)
    {
        std::vector<uint32_t> out;
        for (const auto& tile : tiles)
        {
            out.insert(out.end(), tile.begin(), tile.end());
        }
        return out;
    }
}

Texture::Texture(std::shared_ptr<Graphics> graphics, const TileImages& images)
    : tile_width(static_cast<unsigned int>(images.width))
    , tile_height(static_cast<unsigned int>(images.height))
    , bitdepth(images.colours == ImageColours::RGB ? RGB_BITS : static_cast<unsigned int>(images.PackedBpp()))
    , stride(tile_width * bitdepth / 8)
    , total_colours(bitdepth == RGB_BITS ? 0 : 1u << bitdepth)
    , bytes(std::make_unique<std::vector<uint8_t>>(bitdepth == RGB_BITS ? std::vector<uint8_t>{} : images.Pack()))
    , rgba(bitdepth == RGB_BITS ? Joined(images.rgba) : std::vector<uint32_t>{})
    , own(images.own)
    , graphics(graphics)
{
    Start();
}

Texture::Texture(const Texture& rhs)
    : tile_width(rhs.tile_width)
    , tile_height(rhs.tile_height)
    , bitdepth(rhs.bitdepth)
    , stride(rhs.stride)
    , total_colours(rhs.total_colours)
    , bytes(std::make_unique<std::vector<uint8_t>>(*rhs.bytes))
    , rgba(rhs.rgba)
    , own(rhs.own)
    , graphics(rhs.graphics)
{
    Start();
}

void Texture::Start()
{
    if (IsRgb())
    {
        total_h = static_cast<unsigned int>(rgba.size()) / tile_width;
        tile_count = total_h / tile_height;
        SetShade({});
        return;
    }
    total_h = static_cast<unsigned int>(bytes->size()) / stride;
    tile_count = total_h / tile_height;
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
    if (IsRgb())
    {
        return;
    }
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
    SDL_Surface* shown = SDL_ConvertSurface(surf, SDL_PIXELFORMAT_RGBA32);
    if (!shown)
    {
        throw std::runtime_error(std::string("Unable to colour texture: ") + SDL_GetError());
    }
    try
    {
        Upload(shown->pixels, shown->pitch);
    }
    catch (const std::runtime_error&)
    {
        SDL_DestroySurface(shown);
        throw;
    }
    SDL_DestroySurface(shown);
    applied_colours = std::move(effective);
}

void Texture::Show(const ShownLine& line, const std::vector<int>& indices)
{
    if (IsRgb())
    {
        SetShade(line.shade);
        return;
    }
    if (own.Empty())
    {
        SetColours(line.code, indices);
        return;
    }
    // (Its values from the code's up to 63, and 255, aren't used: AssetSource refuses them)
    std::vector<SDL_Color> colours(line.code.begin(), line.code.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(line.code.size(), OwnColours::FIRST)));
    colours.resize(total_colours, SDL_Color{0, 0, 0, 0});
    for (int value = OwnColours::FIRST; value <= OwnColours::LAST; ++value)
    {
        const auto v = static_cast<std::size_t>(value);
        if (own.Has(value))
        {
            colours[v] = Palette::RgbaToSdl(line.own.Has(value) ? line.own.rgba[v] : line.shade ? line.shade(own.rgba[v]) : own.rgba[v]);
        }
    }
    SetColours(colours, indices);
}

void Texture::SetShade(const std::function<uint32_t(uint32_t)>& shade)
{
    if (!IsRgb())
    {
        return;
    }
    std::vector<uint32_t> shown = rgba;
    if (shade)
    {
        std::transform(shown.begin(), shown.end(), shown.begin(), shade);
    }
    if (tex && shown == applied_rgba)
    {
        return;
    }
    std::vector<uint8_t> channels; // RGBA32: red first
    channels.reserve(shown.size() * 4);
    for (const uint32_t pixel : shown)
    {
        channels.insert(channels.end(), {RedOf(pixel), GreenOf(pixel), BlueOf(pixel), AlphaOf(pixel)});
    }
    Upload(channels.data(), static_cast<int>(tile_width * 4));
    applied_rgba = std::move(shown);
}

void Texture::Upload(const void* pixels, int pitch)
{
    if (!tex)
    {
        tex = SDL_CreateTexture(graphics->GetRenderer(), SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                static_cast<int>(tile_width), static_cast<int>(total_h));
        if (!tex)
        {
            throw std::runtime_error(std::string("Unable to create texture: ") + SDL_GetError());
        }
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_PIXELART);
    }
    if (!SDL_UpdateTexture(tex, nullptr, pixels, pitch))
    {
        throw std::runtime_error(std::string("Unable to update texture: ") + SDL_GetError());
    }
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
