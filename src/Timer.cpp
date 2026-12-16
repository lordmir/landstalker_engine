#include "Timer.h"

bool Timer::init = false;
uint64_t Timer::last_timer = 0ULL;
uint64_t Timer::last_tick = 0ULL;
unsigned int Timer::total_ticks = 0U;

void Timer::Initialise()
{
    if(!init)
    {
        last_timer = SDL_GetPerformanceCounter();
        last_tick = last_timer;
        total_ticks = 0U;
        init = true;
    }
}

double Timer::GetDelta()
{
    Initialise();
    uint64_t current_timer = SDL_GetPerformanceCounter();
    double delta = (current_timer - last_timer) / static_cast<double>(SDL_GetPerformanceFrequency());
    last_timer = current_timer;
    return delta;
}

void Timer::ProcessTicks(std::function<void(unsigned int)> tick_handler)
{
    Initialise();
    const uint64_t current_timer = SDL_GetPerformanceCounter();
    const uint64_t frequency = SDL_GetPerformanceFrequency();
    const double tick_delta = (current_timer - last_tick) / static_cast<double>(frequency);
    const auto ticks_due = static_cast<uint64_t>(tick_delta / TARGET_TICK_DELTA);
    if (ticks_due <= total_ticks)
    {
        return;
    }
    uint64_t ticks_to_process = ticks_due - total_ticks;
    if (ticks_to_process > MAX_TICKS_PER_FRAME)
    {
        // Drop the backlog by moving the start of the clock on past it (rounding down, so no more
        // than the ticks dropped are lost)
        const uint64_t dropped = ticks_to_process - MAX_TICKS_PER_FRAME;
        last_tick += static_cast<uint64_t>(dropped * TARGET_TICK_DELTA * frequency);
        ticks_to_process = MAX_TICKS_PER_FRAME;
    }
    for (uint64_t i = 0; i < ticks_to_process; ++i)
    {
        tick_handler(total_ticks);
        ++total_ticks;
    }
}