// filepath: c:\PROJECTS\sdl3_ls_engine\Graphics.cpp
#include "Graphics.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

#ifdef __EMSCRIPTEN__
#include <emscripten/html5.h>

// On the web the window is the page's canvas, and the page lays it out (see src/web/shell.html).
// SDL only looks at the canvas's size when the browser window's changes, so the window is made to
// follow the canvas here: when the page first lays it out, when the controls beside it come and
// go, when the page goes full screen, and when the screen's pixel ratio changes (zooming the page).
static void FollowCanvas(SDL_Window* window)
{
    const char* canvas = SDL_GetStringProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_EMSCRIPTEN_CANVAS_ID_STRING, "#canvas");
    double css_width = 0.0;
    double css_height = 0.0;
    if (emscripten_get_element_css_size(canvas, &css_width, &css_height) != EMSCRIPTEN_RESULT_SUCCESS)
    {
        return;
    }
    const int new_width = static_cast<int>(std::lround(css_width));
    const int new_height = static_cast<int>(std::lround(css_height));
    int width = 0;
    int height = 0;
    SDL_GetWindowSize(window, &width, &height);
    // Nothing to follow while the canvas isn't laid out (e.g. the page is hidden)
    if (new_width <= 0 || new_height <= 0)
    {
        return;
    }
    // The pixels the canvas should hold, as SDL works them out from the window's size (its own
    // handler for the browser window's resizing uses the unrounded size, which can be one off).
    // SDL keeps the ratio as a float and rounds in single precision (Emscripten_SetWindowSize):
    // in double, a size whose product lands near .5 can round the other way, and the canvas would
    // then be set again every frame.
    static double last_ratio = 0.0;
    const double ratio = emscripten_get_device_pixel_ratio();
    const float sdl_ratio = static_cast<float>(ratio);
    int canvas_width = 0;
    int canvas_height = 0;
    emscripten_get_canvas_element_size(canvas, &canvas_width, &canvas_height);
    const bool canvas_wrong = canvas_width != SDL_lroundf(new_width * sdl_ratio) || canvas_height != SDL_lroundf(new_height * sdl_ratio);
    if (new_width != width || new_height != height || ratio != last_ratio || canvas_wrong)
    {
        // Sets the number of pixels the canvas holds, for its size on the page and the pixel ratio
        SDL_SetWindowSize(window, new_width, new_height);
        last_ratio = ratio;
    }
}
#endif

Graphics::Graphics(unsigned int width, unsigned int height, const std::string& title)
    : width(width), height(height), window(nullptr), renderer(nullptr)
{
    // Create the window: any size, and with all of a dense display's pixels to draw on
    if (!SDL_CreateWindowAndRenderer(title.c_str(), width, height, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY,
        &window, &renderer)) {
        SDL_Log("Couldn't create window and renderer: %s", SDL_GetError());
        throw std::runtime_error(SDL_GetError());
    }

#ifndef __EMSCRIPTEN__
    // Where windows are sized in the screen's pixels rather than the desktop's units (Windows and
    // X11), scale the window up for the desktop's scale, as the size is meant in its units; but no
    // bigger than fits on the screen
    const float content_scale = SDL_GetWindowDisplayScale(window);
    if (SDL_GetWindowPixelDensity(window) == 1.0f && content_scale > 1.0f)
    {
        float scale = content_scale;
        SDL_Rect usable{};
        if (SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window), &usable))
        {
            scale = std::min({scale, usable.w * 0.9f / width, usable.h * 0.9f / height});
        }
        if (scale > 1.0f)
        {
            SDL_SetWindowSize(window, static_cast<int>(width * scale), static_cast<int>(height * scale));
            SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        }
    }
#endif

    // Draw once per display refresh: without this, a native build draws as fast as it can (thousands
    // of frames a second), for no benefit. The game logic runs on its own timer either way.
    if (!SDL_SetRenderVSync(renderer, 1))
    {
        SDL_Log("Couldn't turn on vsync: %s", SDL_GetError());
    }

    UpdateView();

    const SDL_Rect textarea = {0, 0, 800, 600};
    SDL_SetTextInputArea(window, &textarea, 0);
    SDL_StartTextInput(window);
}

Graphics::~Graphics()
{
    if (renderer) {
        SDL_DestroyRenderer(renderer);
        renderer = nullptr;
    }
    if (window) {
        SDL_DestroyWindow(window);
        window = nullptr;
    }
    // Quit SDL subsystems initialized by this object
    SDL_Quit();
}

int Graphics::ChoosePixelSize(int output_width, int output_height, float display_scale)
{
    const int preferred = static_cast<int>(std::lround(UNITS_PER_GAME_PIXEL * display_scale));
    const int fits = std::min(output_width / MIN_VIEW_WIDTH, output_height / MIN_VIEW_HEIGHT);
    return std::max(std::min(preferred, fits), 1);
}

int Graphics::ScreenPixelSize(int output_width, int output_height, int rooms_pixel_size, int width, int height)
{
    const int fits = std::min(output_width / std::max(width, 1), output_height / std::max(height, 1));
    return std::max(std::min(rooms_pixel_size, fits), 1);
}

SDL_Rect Graphics::ScreenFrameOutputPixels(int output_width, int output_height, int pixel_size, int width, int height)
{
    const auto before = [pixel_size](int output, int size)
    {
        const int spare = output / pixel_size - size;
        return pixel_size * (spare >= 0 ? spare / 2 : -((1 - spare) / 2)); // Rounded down
    };
    return {before(output_width, width), before(output_height, height), width * pixel_size, height * pixel_size};
}

SDL_FRect Graphics::GetScreenFrame(int width, int height) const
{
    const int rooms = std::max(pixel_size, 1);
    const SDL_Rect pixels = ScreenFrameOutputPixels(output_width, output_height, ScreenPixelSize(output_width, output_height, rooms, width, height), width, height);
    const auto units = [rooms](int count) { return static_cast<float>(count) * UNITS_PER_GAME_PIXEL / static_cast<float>(rooms); };
    return {units(pixels.x), units(pixels.y), units(pixels.w), units(pixels.h)};
}

bool Graphics::UpdateView()
{
#ifdef __EMSCRIPTEN__
    if (window)
    {
        FollowCanvas(window);
    }
#endif
    int new_output_width = 0;
    int new_output_height = 0;
    if (!renderer || !SDL_GetRenderOutputSize(renderer, &new_output_width, &new_output_height) ||
        new_output_width <= 0 || new_output_height <= 0)
    {
        // No output to fit just now (e.g. the window is minimised): keep the view as it is
        return false;
    }
#ifdef __EMSCRIPTEN__
    // The page's pixel ratio: SDL works the scale out from whole numbers of pixels, which for a
    // ratio such as 1.25 can land either side of the half that ChoosePixelSize rounds
    float display_scale = static_cast<float>(emscripten_get_device_pixel_ratio());
#else
    // 0 if the display's scale isn't known
    float display_scale = SDL_GetWindowDisplayScale(window);
#endif
    if (given_scale > 0.0f)
    {
        display_scale = given_scale;
    }
    if (display_scale <= 0.0f)
    {
        display_scale = 1.0f;
    }
    const int new_pixel_size = ChoosePixelSize(new_output_width, new_output_height, display_scale);
    if (new_output_width == output_width && new_output_height == output_height && new_pixel_size == pixel_size)
    {
        return false;
    }
    output_width = new_output_width;
    output_height = new_output_height;
    pixel_size = new_pixel_size;
    // The view covers the whole output: a last unit may be partly off its edge
    const float units_per_pixel = static_cast<float>(UNITS_PER_GAME_PIXEL) / pixel_size;
    width = static_cast<unsigned int>(std::ceil(output_width * units_per_pixel));
    height = static_cast<unsigned int>(std::ceil(output_height * units_per_pixel));
    whole_width = static_cast<unsigned int>(std::floor(output_width * units_per_pixel));
    whole_height = static_cast<unsigned int>(std::floor(output_height * units_per_pixel));
    if (!SDL_SetRenderScale(renderer, 1.0f / units_per_pixel, 1.0f / units_per_pixel))
    {
        SDL_Log("Couldn't set the view's scale: %s", SDL_GetError());
    }
    return true;
}

void Graphics::Render(const std::vector<std::shared_ptr<IDrawable>> drawables)
{
    if (!renderer) return;

    // Clear to black and present (simple stub)
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);

    Draw(drawables);

    SDL_RenderPresent(renderer);
}

SDL_Renderer* Graphics::GetRenderer()
{
    return renderer;
}

SDL_Window* Graphics::GetWindow()
{
    return window;
}

void Graphics::Draw(const std::vector<std::shared_ptr<IDrawable>> drawables)
{
    for(const auto& drawable : drawables)
    {
        drawable->Draw(renderer);
    }
}