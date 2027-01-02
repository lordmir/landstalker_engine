#ifndef _TEXTURE_H_
#define _TEXTURE_H_

#include <SDL3/SDL.h>
#include <filesystem>
#include <functional>
#include <vector>
#include <memory>
#include "Graphics.h"
#include "Palette.h"
#include "TileImages.h"

class Texture
{
public:
    struct Tile
    {
        Tile(int index = 0, bool vflip = false, bool hflip = false) : index(index), vflip(vflip), hflip(hflip) {}
        int index;
        bool vflip;
        bool hflip;
    };

    Texture(std::shared_ptr<Graphics> graphics, const std::filesystem::path& path, unsigned int tile_w, unsigned int tile_h, unsigned int bitdepth);
    Texture(std::shared_ptr<Graphics> graphics, std::vector<uint8_t> pixels, unsigned int tile_w, unsigned int tile_h, unsigned int bitdepth);
    // The images, one after another: their values packed (TileImages::Pack), with the own colours they
    // use, or their rgb pixels
    Texture(std::shared_ptr<Graphics> graphics, const TileImages& images);
    Texture(const Texture& rhs);
    virtual ~Texture();

    // Draw it in these colours, by value (or, with indices, a value less than their number in colour
    // indices[value]). Nothing if it is rgb.
    void SetColours(const std::vector<SDL_Color>& colours, const std::vector<int>& indices = {});
    // Draw it in a palette line as shown now: the code's colours as SetColours, an own colour as the
    // line has it, or else the image's own shaded, an rgb pixel shaded
    void Show(const ShownLine& line, const std::vector<int>& indices = {});
    // Draw an rgb texture's pixels (0xRRGGBBAA) each as shade gives it (none: as they are)
    void SetShade(const std::function<uint32_t(uint32_t)>& shade);
    bool IsRgb() const { return bitdepth == RGB_BITS; }
    // The own colours its images use, as they give them
    const OwnColours& GetOwn() const { return own; }

    SDL_Texture* GetSdlTexture();
    SDL_Surface* GetSdlSurface();
    unsigned int GetTileWidth() const { return tile_width; }
    unsigned int GetTileHeight() const { return tile_height; }
    unsigned int GetTileCount() const { return tile_count; }
    unsigned int GetTileBitdepth() const { return bitdepth; }
    unsigned int GetRowStride() const { return stride; }
    
    SDL_FRect GetSourceRect(int tile_index) const;
    SDL_FRect GetDestRect(int tile_index, float x, float y, float x_scale = 1.0f, float y_scale = 1.0f) const;
    void DrawTile(SDL_Renderer* renderer, const Tile& tile, float x, float y, float x_scale = 1.0f, float y_scale = 1.0f);
    
private:
    static constexpr unsigned int RGB_BITS = 32; // An rgb texture's bitdepth

    // The rest of making one: its size, and its first pixels
    void Start();
    // The shown pixels into the one texture (made by the first)
    void Upload(const void* pixels, int pitch);

    const unsigned int tile_width;
    const unsigned int tile_height;
    const unsigned int bitdepth;
    const unsigned int stride;
    const unsigned int total_colours;
    
    unsigned int tile_count = 0;
    unsigned int total_h = 0;

    std::unique_ptr<std::vector<uint8_t>> bytes; // Empty for an rgb texture (surf null too)
    std::vector<uint32_t> rgba;                  // An rgb texture's pixels, unshaded
    OwnColours own;
    std::shared_ptr<Graphics> graphics;
    SDL_Texture* tex = nullptr;
    SDL_Surface* surf = nullptr;
    // The colours tex was last drawn with, so setting the same ones again costs nothing
    std::vector<SDL_Color> applied_colours;
    std::vector<uint32_t> applied_rgba; // Likewise an rgb texture's pixels as last drawn (shaded)
};

#endif // _TEXTURE_H_
