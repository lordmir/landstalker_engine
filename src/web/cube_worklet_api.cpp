// The cube_worklet build's own entry point (see src/web/cube_processor.js): render into two float
// planes, the format Web Audio works in, rather than the interleaved 16-bit samples Cube_Render gives
#include <cube_audio_driver/Driver.h>
#include <emscripten/emscripten.h>

#include <cstdint>

extern "C" EMSCRIPTEN_KEEPALIVE int cube_render_planar(CubeDriver* driver, float* left, float* right, int frames)
{
    int16_t pcm[2 * 128];
    while (frames > 0)
    {
        const int count = frames < 128 ? frames : 128;
        if (Cube_Render(driver, pcm, static_cast<size_t>(count)) != CUBE_OK)
        {
            return 0;
        }
        for (int i = 0; i < count; ++i)
        {
            *left++ = pcm[2 * i] * (1.0f / 32768.0f);
            *right++ = pcm[2 * i + 1] * (1.0f / 32768.0f);
        }
        frames -= count;
    }
    return 1;
}
