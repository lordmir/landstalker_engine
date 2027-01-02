#ifndef _GRAPHICS_H_
#define _GRAPHICS_H_

#include <SDL3/SDL.h>
#include "IDrawable.h"
#include <string>
#include <memory>
#include <vector>

class Texture;
class Font;

// The window, and the view of the game that fills it. Everything is drawn in view units, two to a
// game pixel (the scale the drawables are given). The window can be any size and shape: the view
// is as many units across and down as fill it, with a game pixel a whole number of the screen's
// pixels (see ChoosePixelSize), so a bigger window shows more of the room.
class Graphics
{
public:
    // A window of width by height, in the desktop's units (scaled up by the desktop's scale where
    // windows are sized in pixels, so far as the screen has room)
    Graphics(unsigned int width, unsigned int height, const std::string& title);
    ~Graphics();

    void Render(const std::vector<std::shared_ptr<IDrawable>> drawables);
    
    SDL_Renderer* GetRenderer();
    SDL_Window* GetWindow();

    // Fit the view to the window, which may have changed size or moved to another display, and
    // say whether the view changed. To be called before each frame is drawn.
    bool UpdateView();
    // The view's size, in view units, counting a last unit that's partly off the window's edge
    unsigned int GetWidth() const { return width; }
    unsigned int GetHeight() const { return height; }
    // The units wholly in the window: what to line things up against its right and bottom edges by
    unsigned int GetWholeWidth() const { return whole_width; }
    unsigned int GetWholeHeight() const { return whole_height; }

    // View units per game pixel
    static constexpr int UNITS_PER_GAME_PIXEL = 2;
    // The view always shows at least the Mega Drive's own screen, if the window has the pixels
    static constexpr int MIN_VIEW_WIDTH = 320;
    static constexpr int MIN_VIEW_HEIGHT = 224;
    // How many of the output's pixels across to draw a game pixel, for an output of this size (in
    // pixels) on a display with this scale (1 for an ordinary display, 2 for one with pixels half
    // the size, and so on): two for each of the desktop's units, as the engine was designed for,
    // but fewer when that wouldn't leave room for the smallest view (as on a phone), and never
    // less than one.
    static int ChoosePixelSize(int output_width, int output_height, float display_scale);

    // Where a static screen's frame of width by height game pixels goes, in view units: in the middle
    // of the window, each of its game pixels ScreenPixelSize across
    SDL_FRect GetScreenFrame(int width, int height) const;
    // How many of the output's pixels across to draw a game pixel of such a frame: as many as the
    // rooms', if the frame fits (the game's own always does), or else the most with which it does,
    // and never less than one
    static int ScreenPixelSize(int output_width, int output_height, int rooms_pixel_size, int width, int height);
    // The frame in the output's pixels: a whole number of game pixels from the output's corner, so up to
    // one left of or above the middle. One too big is cut off as much at either side.
    static SDL_Rect ScreenFrameOutputPixels(int output_width, int output_height, int pixel_size, int width, int height);

    // Fit the view as on a display of this scale, whatever the window's is (0: the window's), from the
    // next UpdateView. For the tests
    void SetDisplayScale(float scale) { given_scale = scale; }
private:
    void Draw(const std::vector<std::shared_ptr<IDrawable>> drawables);
    
    unsigned int width;
    unsigned int height;
    unsigned int whole_width = 0;
    unsigned int whole_height = 0;
    int output_width = 0;
    int output_height = 0;
    float given_scale = 0.0f;
    int pixel_size = 0; // Output pixels per game pixel; 0 until the view is first fitted
    SDL_Window *window = nullptr;
    SDL_Renderer *renderer = nullptr;
};

#endif // _GRAPHICS_H_
