#ifndef _TESTS_HEADLESS_WINDOW_H_
#define _TESTS_HEADLESS_WINDOW_H_

// A window for a drawing test, of SDL's dummy video driver and with its software renderer, whatever the
// environment says: no window shows, and it needs no desktop. SDL is started for each one, as the Graphics
// before quit it as it went, and SDL forgets its hints then: the next would be a window on the desktop.

#include "Graphics.h"

#include <SDL3/SDL.h>

#include <memory>
#include <stdexcept>
#include <string>

inline std::shared_ptr<Graphics> HeadlessWindow(int width, int height, const std::string& title)
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, SDL_SOFTWARE_RENDERER, SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        throw std::runtime_error(std::string("SDL_Init: ") + SDL_GetError());
    }
    auto graphics = std::make_shared<Graphics>(static_cast<unsigned>(width), static_cast<unsigned>(height), title);
    const char* video = SDL_GetCurrentVideoDriver();
    const char* renderer = SDL_GetRendererName(graphics->GetRenderer());
    if (!video || std::string(video) != "dummy" || !renderer || std::string(renderer) != SDL_SOFTWARE_RENDERER)
    {
        throw std::runtime_error(std::string("SDL's drivers are ") + (video ? video : "none") + " and " + (renderer ? renderer : "none"));
    }
    return graphics;
}

#endif // _TESTS_HEADLESS_WINDOW_H_
