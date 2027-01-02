#ifndef _IMAGE_TEXTURE_H_
#define _IMAGE_TEXTURE_H_

#include <SDL3/SDL.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// An image of any size on the renderer: one texture, or as many as it takes where it is bigger than the
// renderer's largest. Either a byte a pixel, each a colour of 256 it is given (an 8-bit texture under a
// palette of its own, or a 32-bit one where the renderer does better with those), or a colour a pixel. Its
// colours can change; its pixels are its owner's, who gives the same ones each time. Drawn with its
// alpha, and scaled by whole pixels.
class ImageTexture
{
public:
    using Colours = std::array<SDL_Color, 256>;
    struct Limits
    {
        int max_size = 0;    // The largest texture to make, besides the renderer's own limit (0: that only)
        int multiple = 1;    // Each texture but the last a multiple of this across and down, so that the edges between them are on whole game pixels
                             // (but where the largest is smaller than it)
        bool indexed = true; // 8-bit textures, if the renderer has them
    };

    // Throws std::runtime_error if the renderer can't hold it. values, pixels: width x height, row-major;
    // pixels 0xRRGGBBAA. Nothing is drawn until the first SetColours or SetPixels.
    ImageTexture(SDL_Renderer* renderer, int width, int height, const std::vector<uint8_t>& values, const Limits& limits);
    ImageTexture(SDL_Renderer* renderer, int width, int height, const Limits& limits);
    ~ImageTexture();
    ImageTexture(const ImageTexture&) = delete;
    ImageTexture& operator=(const ImageTexture&) = delete;

    void SetColours(const std::vector<uint8_t>& values, const Colours& colours);
    void SetPixels(const std::vector<uint32_t>& pixels);

    // Draws the part of it with its corner at x, y (in the renderer's coordinates), each of its pixels
    // scale across
    void Draw(const SDL_Rect& part, double x, double y, double scale) const;

    // How many textures it is, for the tests
    std::size_t GetTextureCount() const { return tiles.size(); }

private:
    struct Tile
    {
        SDL_Rect at; // Its part of the image
        SDL_Texture* texture = nullptr;
    };
    bool CreateTiles(SDL_PixelFormat format, const Limits& limits);
    void Create32Bit(const Limits& limits);
    void DestroyTiles();
    template <class At> void Upload(At colour_at);
    void Check(bool ok, const char* what) const;

    SDL_Renderer* renderer;
    int width, height;
    std::vector<Tile> tiles;
    SDL_Palette* palette = nullptr; // The 8-bit textures'; else they are 32-bit
};

#endif // _IMAGE_TEXTURE_H_
